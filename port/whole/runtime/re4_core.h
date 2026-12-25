#ifndef RE4_CORE_H
#define RE4_CORE_H
#include "re4_instant.h"

/* Embedding interface of the game core (libre4_main): what the Android app
 * (RE4-Android-Decomp, core mode) calls through dlsym, and what the Linux
 * checks (re4_host --core-test) call directly. Plain C and fixed-width types
 * only: the app is compiled separately and must not see game headers.
 *
 * Startup order (the app's JNI_OnLoad, before any GL work):
 *   re4_core_reserve(data, modules)   MEM1 at 0x80000000, folders, address check
 *   re4_core_start()                  the game in its own thread
 * Every frame (any thread):
 *   re4_core_pad(&pad)                controller channel 0
 *   re4_core_rumble()                 its rumble motor
 * The app's audio thread:
 *   re4_core_audio(out, frames)       the sound, 32 kHz stereo
 *   re4_core_audio4(out, frames)      or as four channels (Dolby Pro Logic II)
 *   s = re4_core_acquire() ... re4_core_release(s)
 *                                     the newest published game frame
 * The game publishes one snapshot per game frame (PADRead), so a reader never
 * sees a half-written frame; the matrices are the parts' world matrices
 * (cParts::mat after partsWorldCalc), the camera is pG->Camera.param. */

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RE4_CORE_API_VERSION 10

enum Re4CoreState {
    RE4_CORE_IDLE = 0,     /* not started */
    RE4_CORE_RUNNING = 1,  /* the game thread runs */
    RE4_CORE_ENDED = 2,    /* re4_game_main returned (never on the GameCube) */
    RE4_CORE_FAILED = 3    /* could not start; re4_core_message says why */
};

/* GameCube controller state (PADStatus without the error byte); buttons as
 * the SDK defines them: LEFT 0x0001 RIGHT 0x0002 DOWN 0x0004 UP 0x0008 Z 0x0010
 * R 0x0020 L 0x0040 A 0x0100 B 0x0200 X 0x0400 Y 0x0800 START 0x1000.
 * Raw values like the hardware delivers them: the game's PadRead applies the
 * SDK's PADClamp (src/lib/Padclamp.c) itself, dead zones included (sticks 15,
 * triggers 30; main stick at most 72, C stick 59, triggers 150 afterwards). */
typedef struct Re4CorePad {
    uint16_t buttons;
    int8_t stickX, stickY;        /* main stick, about -100..100 like a real pad */
    int8_t substickX, substickY;  /* C stick, about -90..90 */
    uint8_t triggerL, triggerR;   /* analog triggers 0..255 */
} Re4CorePad;

/* Where a model's data lies on the disc: `innerOffset` bytes into archive
 * entry `entry` of the archive that starts `fileOffset` bytes into
 * files/<file> (a DVD container part or a plain archive file) and is
 * `archiveSize` bytes long. innerOffset > 0: nested data (a BIN inside an SMD
 * entry, a model inside a room block). fileOffset 0xFFFFFFFF: the archive is
 * Yz2-packed on the disc (room archives; the app reads its decoded copy).
 * file[0] == 0: unknown (not loaded from an archive the converter saw). */
typedef struct Re4CoreSource {
    char file[52];
    uint32_t fileOffset;
    uint32_t archiveSize;
    int32_t entry;
    uint32_t innerOffset;
} Re4CoreSource;

/* One cModelInfo of a model: its BIN (cModelData) and TPL. The addresses
 * identify the loaded data across frames. How the game places it
 * (trans.cpp commonModelTrans): drawn only with flags & 8; a rigid model
 * (one part, no weights) hangs on parts[rigidPart] with its vertices in that
 * part's space; a skinned one is posed by all parts; both times the info's
 * own matrix comes on top (identity, unless the game moves or hides it, like
 * the knife: cPlBody::setKnife scales it to 0). */
typedef struct Re4CoreModelInfo {
    uint32_t binAddress, tplAddress;
    Re4CoreSource bin, tpl;
    uint32_t flags;      /* cModelInfo::be_flag */
    int16_t rigidPart;   /* >= 0 rigid on that part, -1 skinned, -2 placed by the model matrix */
    uint16_t nMorph;     /* > 0: the vertex positions are Re4CoreSnapshot::morph[firstMorph ..] */
    float matrix[12];    /* cModelInfo::mat, row-major 3x4 */
    uint32_t firstMorph;
    /* How the game blends it (trans.cpp commonModelTrans): blendMode =
     * cModelInfo::blend_mode, the row of GXSetBlendMode it uses (0 alpha
     * blend, 1 add with source alpha, 2 add, 3 add times the destination
     * colour, 4 none: glass, light glows and beams use 1..3); color =
     * cModelInfo::color, whose alpha a fade scales; opacity =
     * cModelInfo::invisible_factor, the info's share of the fade. */
    uint8_t color[4];
    float opacity;
    uint8_t blendMode;
    uint8_t pad[3];
} Re4CoreModelInfo;

/* Shape (morph) animation: faces talk and blink by moving their vertices
 * (shape.cpp, applied in trans.cpp before skinning). For an info with a
 * running shape the bridge runs the game's ResetShape / CalculateShape_new and
 * passes the resulting positions: per vertex x y z and a pad, int16 in the
 * BIN's fixed point (cModelData::shift), host order, BIN vertex order. */
#define RE4_CORE_MAX_MORPH 32768

/* All infos of all models, in the game's list order (cModel::pModelInfo):
 * Leon alone has nine (body, costume, knife, face, head, hair, hands ...). */
#define RE4_CORE_MAX_INFOS 2048

/* A drawable model of the game (cModel): every live work of the enemy and
 * object managers, the player included. */
typedef struct Re4CoreModel {
    uint32_t address;      /* the cModel, stable while the work lives */
    uint32_t beFlag;       /* cUnit::be_flag; drawn when (beFlag & 6) == 6, unless HIDDEN (flags) */
    uint8_t manager;       /* 0 EmMgr (player, partner, enemies), 1 ObjMgr */
    uint8_t id, type;      /* cModel::id / type */
    uint8_t nInfos;        /* Re4CoreSnapshot::infos[firstInfo ..] */
    uint16_t firstMatrix;  /* into Re4CoreSnapshot::parts */
    uint16_t nParts;
    uint16_t firstInfo;    /* into Re4CoreSnapshot::infos */
    /* Scenery (ObjMgr id 2, cObjScr) made from an SMD work: which one,
     * scrollIndex = the work's index in the SMD, scrollBlock = -1 the room's
     * SMD, 0.. that scroll block's (cObj::blk). RE4_CORE_NO_SCROLL: not an SMD
     * work (an other model, or scenery a room script made, like r100's police
     * car: SetObjSmd). */
    uint16_t scrollIndex;
    int16_t scrollBlock;
    uint16_t flags;        /* RE4_CORE_MODEL_* */
    float matrix[12];      /* cModel::mat, row-major 3x4 (world placement) */
    /* How the game draws it (trans.cpp ModelRender / commonModelTrans):
     * opacity = invisible_factor * invisible_factor2 (0: not drawn at all,
     * HIDDEN; below 1: faded, each info's colour alpha times this); zMode =
     * cModel::z_mode (0 depth test and write, 1 test only, 2 neither);
     * cullMode = cModel::CullMode (0 the usual single side, 1 the other side,
     * 2 both sides); otType = cModel::ot_type (its ordering-table class). */
    float opacity;
    uint8_t zMode, cullMode, otType, pad;
} Re4CoreModel;
#define RE4_CORE_NO_SCROLL 0xFFFF
/* Re4CoreModel::flags. HIDDEN: the game does not draw the model this frame
 * although its be_flag would allow it (trans.cpp emTrans / objTrans /
 * ModelTrans): hidden by a display switch (pG->Disp_flg: DPF_PL the player,
 * DPF_SUBCHAR the partner, DPF_EM the other enemies, DPF_SCR scenery, DPF_OBJ
 * the other objects), held while an event or close-up runs (STA_SUSPEND)
 * without be_flag 0x800 (setNoSuspend), or faded out completely (opacity 0). In r100's opening event that is the
 * player, the parked police car and the two officers of the room: the event
 * shows its own models instead. Drawn = (beFlag & 6) == 6 and not HIDDEN. */
#define RE4_CORE_MODEL_HIDDEN 1
/* ENEMY (cores since 1.3.8, for the app's minimap): a living enemy that fights the player, as the enemy health bars
 * choose them (runtime/health_bars.cpp re4_hb_enemy: Ganados, Plaga dogs, parasites, bosses ...; not the merchant, the
 * partners, animals, traps, vehicles), with life left and switched visible (be_flag bit 1). An older core never sets
 * it. */
#define RE4_CORE_MODEL_ENEMY 2

/* Pose of one cParts: world matrix and bind position (the translation that
 * cParts::lt_inv_mat removes: palette = mat * lt_inv_mat). */
typedef struct Re4CorePart {
    float matrix[12];  /* row-major 3x4 */
    float bind[3];
} Re4CorePart;

#define RE4_CORE_MAX_MODELS 1024

/* Re4CoreSnapshot::screen */
#define RE4_CORE_SCREEN_SUB 1       /* a sub screen is open (inventory, map, radio ...): drawn by
                                       the game in 2D; the camera fields hold the world camera
                                       (CamCtrl) instead of the sub screen's own */
#define RE4_CORE_SCREEN_EVENT 2     /* an event (cutscene) runs */
#define RE4_CORE_SCREEN_DEBUGCAM 4  /* the debug camera (pad 2) is on */
#define RE4_CORE_SCREEN_NOHUD 8     /* 1.1.0: no HUD of ours now (re4_hud_off_now, health_bars.cpp: a cutscene, a
                                       film, the title and its movies, a menu, a door scene ...): no minimap */
#define RE4_CORE_MAX_PARTS 8192

typedef struct Re4CoreSnapshot {
    uint32_t apiVersion;   /* RE4_CORE_API_VERSION */
    uint32_t serial;       /* +1 per published frame */
    uint32_t frame;        /* PADRead calls so far */
    uint8_t rno[4];        /* pG->Rno0..3: game task step (2 room init, 3 main loop) */
    uint16_t room;         /* pG->room_id (stage << 8 | room) */
    int8_t disc;           /* inserted disc 0/1, -1 none */
    uint8_t cameraValid;
    float cameraEye[3];    /* pG->Camera.param.Campos */
    float cameraTarget[3]; /* .Target */
    float cameraRoll;      /* .Roll, radians */
    float cameraFovy;      /* .Fovy, degrees (C_MTXPerspective) */
    uint16_t nModels;
    uint16_t nParts;
    uint32_t droppedModels;  /* models beyond the budget */
    uint32_t screen;         /* RE4_CORE_SCREEN_* */
    uint16_t nInfos;
    uint16_t reserved;
    uint32_t droppedInfos;   /* infos beyond the budget (or beyond 255 of one model) */
    uint32_t nMorph;
    uint32_t droppedMorph;   /* morphed infos beyond the budget (drawn unmorphed) */
    Re4CoreModel models[RE4_CORE_MAX_MODELS];
    Re4CoreModelInfo infos[RE4_CORE_MAX_INFOS];
    Re4CorePart parts[RE4_CORE_MAX_PARTS];
    int16_t morph[RE4_CORE_MAX_MORPH][4];
} Re4CoreSnapshot;

/* Reserves MEM1 (call as early as possible), sets the disc folder (layout:
 * runtime/dvd.cpp) and the module library folder ("" = load by library name,
 * as an APK with uncompressed libraries needs) and checks that the game
 * library lies above 0x80000000. 1 = ready, 0 = not (see re4_core_message). */
int re4_core_reserve(const char* dataDir, const char* moduleDir);
/* Starts re4_game_main in a thread of its own (8 MB stack). 1 = started. */
int re4_core_start(void);
int re4_core_state(void);
/* Last start problem or state, for the screen. */
const char* re4_core_message(void);
/* Controller channel 0 from now on (replaces the test script). */
void re4_core_pad(const Re4CorePad* pad);
/* The rumble motor of channel 0 as the game drives it: bits 0-3 = motor on in
 * the last four frames (bit 0 the newest), bits 8-31 = frames so far (the app
 * stops vibrating when they stand still). Bit 4: the game shows a menu in the
 * last frame (the title and its menus, loading, a sub screen: inventory, map,
 * files, merchant, options, radio, typewriter); there the app's button mapping
 * gives way to the device's default (29.10.2026). Bit 5: a button prompt ("A
 * Open", the quick-time events; noted only). Bit 6: the scope or the
 * binoculars are up, where the C stick zooms (cores since 12.11.2026,
 * runtime/wheel_zoom.cpp; the app keeps the mouse off the C stick there).
 * Since 1.2.5 bit 4 also covers the memory card screens (the typewriter), the
 * result tables, the debug tool menu and a room's message while the game stands
 * for it (examining, a locked door, a question). */
unsigned re4_core_rumble(void);
/* (1.2.5) The GameCube buttons (Re4CorePad bits: A 0x100, B 0x200, X 0x400,
 * Y 0x800, Z 0x10, L 0x40, R 0x20) of the quick-time prompt shown now: "A+B",
 * "L+R", a mash of A or B, a single button; 0 without one, for the plain "A" of
 * doors and ladders, the stick prompts, a sub screen or no play
 * (runtime/qte_touch.cpp). A button mapping lets the keys that show these
 * buttons press them while the prompt stays (CoreInput.setQtePrompt; the
 * Windows shell the same). Optional for the app (cores since 03.12.2026).
 * (1.4.0) RE4_QTE_STRUGGLE on top of A: the struggle prompt, an enemy holds the
 * player (runtime/struggle.cpp); the game counts the main stick's pushes there. */
#define RE4_QTE_STRUGGLE 0x10000u
unsigned re4_core_qte_buttons(void);
/* A vsync of the device's display at `ns` (CLOCK_MONOTONIC, e.g. the
 * Choreographer's frame time), any thread, every vsync while the game is
 * shown: the game's retraces follow a display near 60 Hz (runtime/vi.cpp).
 * Optional for the app (an older core does not have it). */
void re4_core_vsync(int64_t ns);
/* The game's sound for the device: `frames` stereo frames (left, right) at
 * 32 kHz, 16 bit; always fills `out` (silence while the game has none) and
 * returns how many came from the game. Any thread (the app's audio thread);
 * the core keeps about 60 ms ahead and matches the device's clock. */
int re4_core_audio(int16_t* out, int frames);
/* The same sound as four channels: front left, front right, rear left, rear
 * right per frame. In the game's Dolby Pro Logic II mode (AUDIO SETUP) the rear
 * is the game's own; otherwise it is silent and the front is the stereo. The
 * same ring position and clock matching as re4_core_audio: use one of the two.
 * Optional for the app (cores since 20.10.2026). */
int re4_core_audio4(int16_t* out, int frames);
/* Both in one read, 6 values per frame: the stereo of re4_core_audio, then the
 * four channels of re4_core_audio4 (the core in a process of its own hands
 * both to the app, which plays one of them; host/coreproc.cpp). */
int re4_core_audio6(int16_t* out, int frames);
/* 1 while the game plays in Dolby Pro Logic II (the four channels carry a
 * rear), else 0. */
int re4_core_audio_surround(void);
/* Sound counters: [0] AI blocks so far (5 ms each), [1] frames waiting,
 * [2] blocks lost while the app did not read, [3] reads that ran dry,
 * [4] skips after a pause of the app. */
void re4_core_audio_stats(unsigned counters[5]);
/* The newest snapshot (0 before the first frame); stays valid and unchanged
 * until re4_core_release. One reader at a time. */
const Re4CoreSnapshot* re4_core_acquire(void);
void re4_core_release(const Re4CoreSnapshot* snapshot);
/* The last log lines, newest last, '\n'-separated (diagnostic overlay). */
int re4_core_log_tail(char* out, int size);
/* How often the player lost life so far (runtime/state_trace.cpp): the app
 * records the pictures after a hit for the analysis (RE4_GX_DUMP_ON_HIT). */
unsigned re4_core_player_hits(void);

/* The app's menu (M11). on = 1: the game stops at its next frame (it waits
 * in PADRead until on = 0); waits up to waitMs for that. 1 when the game
 * stands. Optional for the app (cores since M11), like those below. */
int re4_core_pause(int on, int waitMs);
/* The game's debug menu at its next frame (SELECT held, patch 0061). */
void re4_core_debug_menu(void);
/* The depth of field (filter01.cpp, patch 0065): on = 0 draws no blur in
 * front of / behind the focus, as the app's menu switch asks; on by
 * default. With it on, frames without a focus of the game get the app's
 * gameplay autofocus while the player is free (runtime/dof.cpp, BP 0x5A in
 * the GX stream). re4_dof_enabled is what the patched game code reads. */
void re4_core_set_dof(int on);
int re4_dof_enabled(void);
/* The picture format "4:3 without bars" (cores since 22.10.2026): off = 1
 * leaves out the game's letterbox (the scissor of Render to rows 56..392 and the
 * bars of cinesco.cpp Draw_cinesco, patch 0105) while the player plays: not in
 * events or sub screens. re4_letterbox_off is the switch, re4_letterbox_open
 * (runtime/picture.cpp) what the patched game code reads. */
void re4_core_set_letterbox(int off);
/* The app menu's "Force Performance" (cores since 24.10.2026): on = 1 keeps
 * the game thread and the vertex threads on the fast cores with Android's
 * performance hint (re4_cpu_info.h), 0 (the default) leaves them to Android.
 * Takes effect at the next picture. Any thread. */
void re4_core_set_fast_cores(int on);
/* The app menu's Potato mode (cores since 30.10.2026, runtime/potato.cpp): bit 0 leaves the weather
 * effects out (fog banks, rain, water spray), bit 1 the special effects (steam, heat shimmer,
 * water); since 0.99.3 bits 2..3 the particle effects (1 less, 2 none: blood, dust, smoke, splashes,
 * the flash at the gun; fire and explosions stay at half) and bit 4 shadows and light effects (lens
 * glows, light shafts, light blooms; the shadows also in cut scenes); 0 (the default) draws everything.
 * Effects in events and cut scenes always stay.
 * Takes effect at the next picture. Any thread. */
void re4_core_set_potato(int mask);
/* The app menu's aim settings for touch and controllers (cores since 30.10.2026, runtime/aim_options.cpp):
 * bit 0 "Invert vertical" (the game's own option CFG_AIM_REVERSE, set at the next game frame and again
 * after the system file was read), bit 1 "Auto aim" (the game's own lock-on, CFG_LOCK_ON, set the same way),
 * bit 2 "Always run" (patch 0156: the run key walks), bits 8 and up "Aim speed" in percent (50..300, 100 as
 * the game: the stick's turn while aiming the guns and the knife, patch 0151). Any thread. */
void re4_core_set_aim(int bits);
int re4_core_aim_from_game(void);  // patch 0188: -1, or the game's own "reverse" (0 / 1)
/* 1.1.0: bits 4/5 of re4_core_set_aim: with bit 5 the game's own vibration switch (CFG_VIBRATION) follows bit 4
 * (the app's "Vibration" not Off); re4_core_vibration_from_game: -1, or the game's own options' "vibration". */
int re4_core_vibration_from_game(void);
/* 1.1.0 (runtime/mouse_menu.cpp): the mouse in the game's title and options menus: the app's own pointer over the
 * game's picture (u across, v down, 0..1) at each move, `click` 1 for a left click. Any thread. */
void re4_core_mouse_menu(float u, float v, int click);
/* 1.1.0 (runtime/aim_options.cpp, patch 0241): one reload without the aim (the keyboard's reload key). Any thread. */
void re4_core_quick_reload(void);
/* 1.1.0 (runtime/photo_mode.cpp, patch 0243): photo mode. op 1 enter with `mask` (1 HUD, 2 Leon, 4 the partner,
 * 8 the enemies hidden), 0 leave, 2 the mask alone; the chunks say whether it is on (RE4_GX_CHUNK_PHOTO) or was
 * refused (RE4_GX_CHUNK_PHOTO_REFUSED). re4_core_photo_input: the free camera's input while it is on (a: move x,
 * move z, rise, turn as s8 from the low byte; b: tilt s8, speed byte 0 normal 1 slow 2 fast, bits 17-20 the camera effect (0 normal, 1 wide, 2 tele, 3 dolly zoom, 4 Dutch angle, 5 orbit), bit 16 back to the
 * start; c: turn and tilt deltas, s16 each in 1/8192 rad, added once). Any thread. */
void re4_core_photo_mode(int op, int mask);
void re4_core_photo_input(int a, int b, int c);
/* The app menu's AUDIO page (cores since 30.10.2026, runtime/sound_volume.cpp): bits 0..7 the music, bits
 * 8..15 the sound effects volume in percent (0..100; 100 as the game). Any thread. */
void re4_core_set_sound_volume(int bits);
/* The game's language with the European discs (cores since 26.10.2026, port/docs/retail-eu-plan.md
 * R7): 2 English, 3 German, 4 French, 5 Spanish, 6 Italian (pSys->language of the European release).
 * The app menu's choice: the game takes it and restarts (its own soft reset at the next game frame,
 * once no memory card access holds it; runtime/game_language.cpp). At the start the environment
 * variable RE4_GAME_LANGUAGE gives it (eng, ger, fra, esp, ita or the number). The language is
 * ignored with the debug build's discs; 0 restarts with the language as it is (the cheat menu's extra
 * games, 29.10.2026). Any thread. */
void re4_core_restart_game(int language);
/* The first disc file the game could not read (cores since 27.10.2026, runtime/dvd.cpp): "" while
 * every read went well, else "<disc>\t<path on the disc>\t<why>" (disc 1 or 2, the path as in the
 * disc's file table, e.g. "St2/r222.das"). The game stands at such a file; the app says which file
 * and what to do. Any thread. */
const char* re4_core_disc_problem(void);
/* The cheat menu (cores since 27.10.2026, runtime/cheats.cpp, port/docs/cheat-menu-plan.md), with
 * both kinds of discs. The switches, kept by the app like its other settings (at the start also the
 * environment variable RE4_CHEATS): bit 1 infinite health, 2 infinite ammo, 4 one-hit kill, 8 automatic
 * QTEs, 16 the extra games kept unlocked (after button 4); set in every game frame while on; 1024 random items
 * (0.99.2, the rooms loaded from then on) with its seed in bits 11..30. Any thread. */
void re4_core_set_cheats(int bits);
/* A button: 1 Killer7 with the highest levels, 2 attache case L, 3 +1 000 000 pesetas, 4 unlock the
 * extra games (Assignment Ada, The Mercenaries; at any time). While the app's menu holds the game it is
 * done right away: 1 done, 2 already so (Killer7 owned: raised to the highest levels; case L or XL; the
 * extra games unlocked), 0 not now (1-3: not Leon, not in a room's play, a sub screen or a movie),
 * -1 no free room in the case. Else the next game frame does it: 3. */
int re4_core_cheat_action(int what);
/* The app's minimap (cores since 04.11.2026, runtime/minimap.cpp): the current room's outline, the edges of
 * its floor collision that only one floor triangle has, in world units: up to maxEdges edges of 5 floats into
 * `out` (x0, z0, x1, z1, height); info[0] rises with every new outline, info[1] is its room. Returns the
 * edges (0 before the first). The first call makes the game build it (anew when the room changes). */
int re4_core_room_outline(float* out, int maxEdges, unsigned* info);
/* The minimap's pickups (cores since 1.1.6, runtime/minimap.cpp): the current room's items, treasures and blue
 * medallions, up to `max` of 4 floats into `out` (x, z, height, kind: kind & 7 1 item, 2 treasure, 3 medallion;
 * | 8 hidden in a closed chest, a crate or (| 16) an enemy); info[0] rises with every new list (every 5th frame),
 * info[1] is its room. Returns the count. The first call makes the game list them. */
int re4_core_room_pickups(float* out, int max, unsigned* info);
/* "Quick weapon switch" (cores since 1.1.7, runtime/quick_weapon.cpp): how 0x40000000 | on | grenades << 1 the menu's
 * switches (| 4 without the D-pad, | 8 without the life gauge, 1.2.1; | 16 the grenades on the D-pad's up and down,
 * 1.2.8); +1 / -1 the next / previous weapon of the case, 101..109 its 1st..9th, +2 / -2 the next / previous of the
 * grenades (1.2.8; until 1.2.8 with the Mine Thrower); 0 asks only. Returns the switches done so far; the last one's English weapon
 * name into `name` (`size` bytes) and info[0] its place, info[1] the count of its list (| 0x10000: the grenades' list,
 * 1.2.8), info[2] / info[3] the life gauge's left end across the picture x 10000 / lowest row of the 448
 * x 10 (-1 without the app's layout; the label goes to its left); `info` holds 4. The D-pad, the wheel and a finger on the life gauge go in the core. Any thread. */
int re4_core_quick_weapon(int how, char* name, int size, int* info);
/* The laser sight's colour (cores since 04.11.2026, patch 0198, runtime/laser_colour.cpp): 0 the game's red,
 * 1 blue, 2 green, 3 yellow; the beam and the dot. Any thread. */
void re4_core_set_laser_colour(int colour);
/* The app menu's "View distance" (cores since 09.11.2026, patch 0223, runtime/view_distance.cpp): the distance fog and
 * the far plane of the view at `percent` of the room's (20..100; the menu: 100 Normal, 75 Medium, 50 Short, since
 * 0.99.18 35 Very short); what lies beyond is not drawn. Above 100 (cores since 0.99.18, the menu's 150 "Far"): the
 * room's fog stays, the far plane moves out to where it is 95 % dense. Rooms without fog keep their view. Takes
 * effect at the next game frame. Any thread. */
void re4_core_set_view_distance(int percent);
/* The app menu's "Aggressive frame skip" (saves CPU; cores since 10.11.2026, patch 0227, runtime/cpu_skip.cpp): while
 * the game's frames run late (longer than two fields) it leaves a picture out itself (at most one in a row), the logic runs on.
 * The app sends 0 while 60 FPS is on. Takes effect at the next game frame. Any thread. */
void re4_core_set_cpu_skip(int on);
/* The picture format "Native" (cores since 07.11.2026, patch 0214, runtime/picture.cpp): the aspect of the game's 3D
 * while the player plays, x 10000 (the app: 4/3 x the screen's aspect / (16/9), for a screen wider than 16:9);
 * 0 (or up to 13334) the game's 4:3. The pictures drawn so carry RE4_GX_CHUNK_WIDE. Any thread. */
void re4_core_set_view_aspect(int aspect_e4);
/* The life gauge in the corner (cores since 07.11.2026, patch 0215, runtime/picture.cpp): the game's rows the screen
 * shows (`rows`: top | bottom << 16, of 448), how much wider one unit shows across than down (x 10000: 15/14 with
 * "4:3 (GC)", the screen's aspect / (16/9) with "Stretched", else 1) and flags (bit 0: draw the ring that much
 * narrower, it keeps its shape). The ring goes to the bottom right corner of those rows, 4 % of their height from
 * the side and from the bottom. rows -1: where the game puts it. Any thread. */
void re4_core_set_hud_layout(int rows, int stretch_e4, int flags);
/* The depth of the last pictures for the game's GXPeekZ (cores since 26.10.2026; the torches' and the
 * merchant's glow hide themselves behind walls by it, runtime/gx_fifo.cpp). The renderer, once a
 * picture's display copy is done: RE4_GX_DEPTH_W x RE4_GX_DEPTH_H cells of 24-bit GX depth at half the
 * EFB's resolution, row 0 = the EFB's row 0; `serial` rises with every map. Any thread. */
void re4_core_gx_depth(const unsigned* cells, unsigned serial);
/* The core process (host/coreproc.cpp): the map is in shared memory the app writes. */
void re4_core_gx_depth_source(const unsigned* cells, const unsigned* serial);
int re4_letterbox_off(void);
/* A tap on the picture (cores since 22.10.2026; runtime/menu_touch.cpp): u
 * across the game's 512 x 448 picture, v down it, both 0..1. Used at the next
 * game frame while a sub screen is open (tabs, the attache case and its
 * command menu), ignored elsewhere. Any thread. */
void re4_core_touch(float u, float v);
/* Swipe aiming (cores since 29.10.2026; runtime/gyro.cpp): the touch area's finger moved while the player
 * aims, as angles in radians (yaw positive left, pitch positive up), added up to the next game frame and
 * turned there as the gyro turns the aim (the scope's zoom too). Any thread. */
void re4_core_aim_turn(float yaw, float pitch);
/* Turning Leon (cores since 16.11.2026, 1.0; runtime/gyro.cpp): the app's option "Turn Leon with mouse / look
 * area", the mouse's or the look zone's movement sideways in radians (positive left), added up to the next game
 * frame and added to Leon's yaw there while he stands, walks or runs (not while he aims, nor on a ladder, in an
 * event ...). Any thread. */
void re4_core_body_turn(float yaw);

// "Move and aim" (1.1.5, runtime/move_aim.cpp): the left stick while L or R is held with the option on, x right and
// y forward (-1 .. 1), when it changes (0, 0 when it rests); it walks Leon while he aims. Any thread.
void re4_core_move_aim(float x, float y);
/* The cheat "Leon's jacket" (1.0, runtime/cheats.cpp, patch 0235): 1 Leon keeps the brown jacket of chapter 1 for
 * the whole story (the cheat page's "Costumes"; the special costume is the cheats' bit 256). Any thread. */
void re4_core_set_leon_jacket(int on);
/* (1.2.2, GitHub issue 401) the cheat "HUNK's neck break": Leon finishes a staggered Ganado with HUNK's neck break
   (runtime/cheats.cpp, patch 0271); any thread */
void re4_core_set_neck_break(int on);
/* (1.2.9, runtime/photo_mode.cpp, patch 0277) "Recording mode": 1 leaves out the life gauge with the ammo, the plain
   action prompts and the enemies' health bars (the quick-time prompts and the subtitles stay); any thread */
void re4_core_set_recording_mode(int on);
/* (1.3.0, runtime/achievements.cpp, patch 0279) the own achievements, kept in the data folder (achievements.json, never
   in a save); any thread. op 0: bit 0 the player plays (the overlay may show one now), bit 1 a cheat blocks them,
   bit 2 the game is marked (a one-time cheat button, the debug menu or a debug start), bits 8..15 how many wait to
   be shown. op 1: the next one to show (1..20) taken off that list, 0 none; arg 1 plays the game's treasure chime.
   op 2: the state as the file's text (with "paused" and "marked") into text (size bytes), returns its length.
   op 3: all reset, op 4: the file read again (after an import of the player data); both return 1. */
int re4_core_achievements(int op, int arg, char* text, int size);
/* The mouse wheel (cores since 12.11.2026, 0.99.12; runtime/wheel_zoom.cpp): `notches` up (positive, zooms in) or
 * down, an eighth of the zoom each, handed to the game as a short push of the C stick while the scope or the
 * binoculars are up; dropped anywhere else. Any thread. */
void re4_core_zoom(int notches);
/* The cheat "Random enemies" (cores since 12.11.2026, 0.99.12; runtime/enemy_random.cpp, patch 0231): its seed
 * (20 bits), 0 off; from the next room on. Any thread. */
void re4_core_set_enemy_random(int seed);
/* 1.1.0: the cheat "More enemies" (runtime/enemy_random.cpp): its seed, 0 off; from the next room. Any thread. */
void re4_core_set_more_enemies(int seed);
/* "Gentler QTEs" (cores since 14.11.2026, 0.99.15; runtime/qte_touch.cpp re4_qte_level, patch 0232): on, the quick-time
 * events of Professional take the time windows and press counts of Normal; damage, enemies and the rest stay
 * Professional's. Any thread. */
void re4_core_set_gentle_qte(int on);
/* The app's real-time shadows (runtime/rt_shadow.cpp, runtime/gx_owner.cpp): what this
 * core knows of them, 1 the figures, 2 also the objects (bits 5 and 6 of re4_core_set_potato). A core without the
 * function knows none: the app logs "a core without real-time shadows (rebuild the core)". Any thread. */
int re4_core_rt_shadows(void);
/* A swipe across the picture (cores since 22.10.2026): dir 1 the next tab of
 * the sub screen (a swipe to the left), -1 the one before, nothing beyond the
 * first and the last; ignored outside the normal inventory. Any thread. */
void re4_core_swipe(int dir);
/* A swipe while playing (cores since 22.10.2026, knife_swipe.cpp): Leon draws
 * the knife and slashes; tilt -1..1 how steep the swipe went (1 straight up,
 * -1 straight down) moves the slash up or down. Ignored in sub screens, events
 * and where L would not draw the knife. Any thread. */
void re4_core_slash(float tilt);
/* Game frames so far (one per PADRead) and the game's host thread id: the
 * app notices a game that stands without a pause and samples where it is. */
unsigned re4_core_frame_count(void);
int re4_core_game_thread(void);
/* The memory card for the menu (runtime/re4_card_files.h, Re4CardFile):
 * only while the game stands and does not use the card, RE4_CARD_BUSY
 * otherwise. List, free blocks, the .gci name Dolphin gives a file, export
 * (into `out`, its size) and import (replace: over a file of that name). */
struct Re4CardFile;
int re4_core_card_list(struct Re4CardFile* out, int max);
int re4_core_card_free_blocks(void);
int re4_core_card_file_name(int index, char* out, int size);
int re4_core_card_export(int index, unsigned char* out, unsigned capacity, char* note, int noteSize);
int re4_core_card_import(const unsigned char* gci, unsigned size, int replace, char* note, int noteSize);

/* Tests: like re4_core_start with another boot thread entry. */
int re4_core_start_entry(int (*entry)(void));

/* Internal: fills `out` from the game state (runtime/core_bridge.cpp, game
 * flags); called once per game frame by the core's frame hook. */
void re4_bridge_capture(Re4CoreSnapshot* out);
/* Internal: the faces' shapes in the snapshot (morph) on or off; off unless RE4_VIEW=bridge or
 * RE4_BRIDGE_SHAPES=1 (only the bridge view draws them). */
void re4_bridge_shapes(int on);
/* Internal (formats.cpp): the disc source of a converted archive entry that
 * starts at `addr`; 0 when no archive the converter saw holds it. */
int re4_formats_locate(const void* addr, Re4CoreSource* out);

#ifdef __cplusplus
}
#endif

#endif
