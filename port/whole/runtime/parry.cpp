// "Knife parry" (1.1.8, the project owner's "Ja einbauen" of 28.11.2026 after the feasibility study
// reports\parry-mod-2026-11-28\feasibility.md; the idea from the RE4 remake and a PC mod's "Remake Counterattack", our own
// code, nothing of the mod): when a Ganado's melee swing reaches Leon and the player started the knife slash (or the knife
// draw) a few frames before, the swing does no damage, the knife slash plays (a draw goes straight into it) and the Ganado
// staggers as after a head shot (em10 R0 2 / R1 1 Dm_Head), which offers the game's own kick prompt. The app menu's
// Controls → Assists, off by default (bit 31 of the aim bits, runtime/aim_options.cpp). Compiled with the game's flags
// into libre4_main; patch 0264 asks it from em10AtkCk, the one hit test of every Ganado melee swing (the modules em10..em17,
// em19..em1f, em20: village, castle and island Ganados, shields, pitchforks, scythes, the claw Ganados), before the game's
// EmAtkHitCk would hurt the player.
//
//  - The window: the knife routine (r_no_0 0, r_no_1 0xB) in the slash (r_no_2 2) or the draw (r_no_2 0), its motion frame
//    (Seq_frame, one a game frame) at most the window: the press came at most that long before the swing reached him.
//    (1.1.8: a slash at double speed, "Rapid fire" for the knife, counts its motion frame halved: the same window in
//    game frames, knifeFrames.)
//    10 frames on Amateur and Easy, 8 on Normal, 6 on Professional (and Berserker): game_mode 1/3, 5, 6.
//  - Leon faces the Ganado (within 60 degrees of his front, as the kick prompt asks), alive, not hurt.
//  - Not parried: the chainsaw (Wep_type 4, attack 0xC; its overhead kill goes another way, em10CsawHitCk), the Ganado
//    types 2 and 6 (their own damage rules, never the head-shot stagger), the grabs (em10CatchCk), the torch
//    (em10TorchFrameAtkCk), thrown weapons (emwep.cpp), every other enemy and the bosses. A swing that reaches Ashley or
//    Luis only is not parried.
//  - No spamming: a slash started while a Ganado within 4 m was swinging (an attempt) whose window closed without a
//    parry blocks parries for 30 frames (1 s); a slash or draw that started in that time cannot parry. Plain knife
//    attacks (no swing near) never bring the lockout.
//  - The stagger is set at the next game frame (the frame hook, before anyone moves), when the Ganado is still there,
//    alive and still in its attack routine (r_no_0 1): the swing's routine runs on to the end of its frame after
//    em10AtkCk and could set its own next routine over ours.
//  - After a parry the knife is put away as soon as the blade has passed (slash frame 8) if L is no longer held, as the
//    game does when L is let go during the draw (knife_r2_ready): else the slash and the sheathing (about 45 frames)
//    outlast the stagger and its kick prompt.
// The swing counts as connected for the Ganado (Atk_ck: its rest after a hit, no dodge points for the hidden rank).
//
//   RE4_TEST_AIM bit 31   (PC) the switch on from the start, as the app's (runtime/aim_options.cpp)
//   RE4_TEST_PARRY=1      (PC) the switch on
//   RE4_PARRY_WINDOW=N    (PC) the window in frames for every difficulty
//   RE4_TEST_PARRY_TURN=1 (PC pictures) Leon with the knife turns to the nearest Ganado, as a player would
//   RE4_TEST_PARRY_AUTO=D[,L] (PC) a test player: A (or L: the draw) D frames after a Ganado near him starts a swing
//   RE4_PARRY_LOG=1       (PC) one line for every swing that reached Leon in the knife routine, parried or not
#include "types.h"
#include "global.h"
#include "main.h"
#include "player.h"
#include "pl_body.h"
#include "em.h"
#include "emhit.h"
#include "em_sub.h"
#include "math_sub_decl.h"

#include <atomic>
#include <math.h>
#include <stdlib.h>
#include <string.h>

extern "C" void re4_log(const char* fmt, ...);
extern "C" int re4_rapid_knife_scale(void);  // runtime/rapid_fire.cpp (1.1.8)
extern "C" void re4_add_frame_hook(void (*hook)(unsigned));  // runtime/pad.cpp
extern "C" void re4_pad_add(unsigned short buttons);         // runtime/pad.cpp (the PC test player)
extern GLOBAL_WK* pG;
extern cPlayer* pPL;

namespace {

std::atomic<int> gOn(0);   // the app's switch (any thread)
bool gEnvRead;
bool gEnvOn;               // RE4_TEST_PARRY
int gWindowEnv = -1;       // RE4_PARRY_WINDOW
bool gLog;
bool gTurn;                // RE4_TEST_PARRY_TURN (PC pictures)
bool gHooked;
const int kLockout = 30;   // frames after a slash that missed its window
const f32 kFacing = 1.0471976f;  // 60 degrees
unsigned gFrame;           // counted by the hook
unsigned gLockUntil;       // a slash or draw started before this frame cannot parry
unsigned gSlashStart;
bool gSlashOpen;           // the current slash is still inside its window
bool gSlashParried;
f32 gLastSlashFrame = 1e9f;
cEm* gPendEm;              // to stagger at the next frame
unsigned gPendAt;
bool gPendSlash;           // the player was in the draw: into the slash at the next frame
unsigned gRecoverUntil;    // after a parry: the knife may go away early (L released)
unsigned gParries, gMisses;
// (PC) RE4_TEST_PARRY_AUTO="D[,L]": a test player who presses A (or, with ",L", L for 30 frames: the draw) D frames
// after a Ganado within 4 m starts a swing; the log tells how long each swing took from its start to the hit
int gAutoDelay = -1;
bool gAutoDraw;
struct Swing {
    cEm* em;
    unsigned start;
    unsigned char r1;
};
Swing gSwings[8];
unsigned gAutoPressUntil, gAutoPressAt;

void readEnv()
{
    if (gEnvRead) {
        return;
    }
    gEnvRead = true;
    const char* v = getenv("RE4_TEST_PARRY");
    gEnvOn = v && *v && *v != '0';
    if ((v = getenv("RE4_PARRY_WINDOW")) && *v) {
        gWindowEnv = atoi(v);
    }
    gLog = (v = getenv("RE4_PARRY_LOG")) && *v && *v != '0';
    gTurn = (v = getenv("RE4_TEST_PARRY_TURN")) && *v && *v != '0';
    if ((v = getenv("RE4_TEST_PARRY_AUTO")) && *v) {
        gAutoDelay = atoi(v);
        gAutoDraw = strchr(v, 'L') != 0;
    }
}

bool isSwing(const cEm* e)
{
    return e->r_no_0 == 1 && e->r_no_1 >= 0x26 && e->r_no_1 <= 0x2D && e->r_no_1 != 0x28;
}

// the frames from the start of `em`'s swing (the test player's table), -1 when not seen
int swingAge(cEm* em)
{
    for (Swing& w : gSwings) {
        if (w.em == em) {
            return (int) (gFrame - w.start);
        }
    }
    return -1;
}

void autoPlayer()
{
    // forget swings that ended, note new ones
    for (Swing& w : gSwings) {
        if (w.em && !(w.em->isAlive() && isSwing(w.em) && w.em->r_no_1 == w.r1)) {
            w.em = 0;
        }
    }
    for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
        cEm* e = EmMgr.fastAt(i);
        if (!e || !e->isAlive() || e->hp <= 0 || e->id < 0x10 || e->id > 0x20 || e->id == 0x18 || !isSwing(e) ||
            e->l_pl > 3500.0f * 3500.0f || swingAge(e) >= 0) {
            continue;
        }
        for (Swing& w : gSwings) {
            if (!w.em) {
                w.em = e;
                w.start = gFrame;
                w.r1 = e->r_no_1;
                if (gAutoDelay >= 0 && gFrame >= gAutoPressUntil + 20) {
                    gAutoPressAt = gFrame + gAutoDelay;
                    gAutoPressUntil = gAutoPressAt + (gAutoDraw ? 30 : 1);
                }
                break;
            }
        }
    }
    if (gAutoDelay >= 0 && gFrame >= gAutoPressAt && gFrame < gAutoPressUntil) {
        re4_pad_add(gAutoDraw ? 0x0040 : 0x0100);
        if (gLog && gFrame == gAutoPressAt) {
            re4_log("parry: test player presses %s at frame %u", gAutoDraw ? "L (draw)" : "A (slash)", gFrame);
        }
    }
}

bool on()
{
    return gEnvOn || gOn.load(std::memory_order_relaxed) != 0;
}

// The window by the difficulty: Amateur and Easy 10, Normal 8, Professional (Berserker too) 6 frames.
int window()
{
    if (gWindowEnv >= 0) {
        return gWindowEnv;
    }
    return pG->game_mode >= 6 ? 6 : pG->game_mode >= 5 ? 8 : 10;
}

bool inKnife(const cPlayer* pl)
{
    return pl && pl->r_no_0 == 0 && pl->r_no_1 == 0xB;
}

// (1.1.8) The game frames the knife is into its slash (r_no_2 2) or draw at its motion frame f: the same, but for a
// slash at double speed ("Rapid fire" for the knife, runtime/rapid_fire.cpp) half of it, so the window and the lockout
// stay as long in time.
f32 knifeFrames(const cPlayer* pl, f32 f)
{
    return pl->r_no_2 == 2 ? f / (f32) re4_rapid_knife_scale() : f;
}

bool emStillThere(cEm* em)
{
    for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
        if (EmMgr.fastAt(i) == em) {
            return em->isAlive() && em->hp > 0;
        }
    }
    return false;
}

// A Ganado within 4 m in one of its melee swings (em10 R1 0x26 AxeAtk, 0x27 ShieldAtk, 0x29 SukiAtk, 0x2A ScytheAtk,
// 0x2B ClawAtk, 0x2C ClawWalkAtk, 0x2D ClawCriAtk): a slash now is a parry attempt; a plain knife attack is not and
// never brings the lockout.
bool swingNear()
{
    for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
        cEm* e = EmMgr.fastAt(i);
        if (!e || !e->isAlive() || e->hp <= 0 || e->id < 0x10 || e->id > 0x20 || e->id == 0x18 || e->l_pl > 4000.0f * 4000.0f) {
            continue;
        }
        if (e->r_no_0 == 1 && ((e->r_no_1 >= 0x26 && e->r_no_1 <= 0x2D && e->r_no_1 != 0x28))) {
            return true;
        }
    }
    return false;
}

void hook(unsigned)
{
    gFrame++;
    cPlayer* pl = pPL;
    if (!pl || !pG) {
        return;
    }
    if (gLog || gAutoDelay >= 0) {
        autoPlayer();
    }
    // (PC pictures only) Leon in the knife routine turns to the nearest Ganado within 4 m
    if (gTurn && (inKnife(pl) || (gAutoDraw && pl->r_no_0 == 0 && pl->r_no_1 == 0))) {
        cEm* best = 0;
        f32 bestD = 4000.0f * 4000.0f;
        for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
            cEm* e = EmMgr.fastAt(i);
            if (e && e->isAlive() && e->hp > 0 && e->id >= 0x10 && e->id <= 0x20 && e->id != 0x18 && e->l_pl < bestD) {
                best = e;
                bestD = e->l_pl;
            }
        }
        if (best) {
            pl->ang.y += Muku(&pl->pos, &best->pos, pl->ang.y, 0.12f);
            pl->ang.y = LIMIT_ANGLE(pl->ang.y);
        }
    }
    // the slash's window and the lockout after a whiff
    if (inKnife(pl) && pl->r_no_2 == 2) {
        const f32 f = pl->Motion.Seq_frame;
        if (f < gLastSlashFrame) {  // a new slash: an attempt when a Ganado near him is swinging
            gSlashStart = gFrame - (unsigned) knifeFrames(pl, f);
            gSlashOpen = swingNear();
            gSlashParried = false;
        }
        gLastSlashFrame = f;
        if (gSlashOpen && knifeFrames(pl, f) > (f32) window()) {
            gSlashOpen = false;
            if (!gSlashParried) {
                gLockUntil = gFrame + kLockout;
            }
        }
    } else {
        gLastSlashFrame = 1e9f;
        gSlashOpen = false;
    }
    // after a parry: the knife away at once once the blade has passed, when L is let go
    if (gFrame < gRecoverUntil && inKnife(pl) && pl->r_no_2 == 2 && pl->Motion.Seq_frame >= 8.0f && !joyLKamae()) {
        gRecoverUntil = 0;
        setWepTrans(pl, 1);
        pl->Body->setKnife(false);
        pl->setRno(0, 0, 0, 0);
        if (gLog) {
            re4_log("parry: knife put away at once (L released after the parry)");
        }
    }
    // a parry during the draw: straight into the slash (the knife shown, as the draw's frame 4 does)
    if (gPendSlash) {
        gPendSlash = false;
        if (inKnife(pl) && pl->r_no_2 == 0) {
            setWepTrans(pl, 0);
            pl->Body->setKnife(true);
            pl->r_no_2 = 2;
            pl->r_no_3 = 0;
            gLastSlashFrame = 0.0f;
            gSlashStart = gFrame;
            gSlashOpen = false;
            gSlashParried = true;
            if (gLog) {
                re4_log("parry: from the draw straight into the slash");
            }
        }
    }
    if (gPendEm) {
        cEm* em = gPendEm;
        gPendEm = 0;
        if (gFrame - gPendAt <= 2 && emStillThere(em) && em->r_no_0 == 1) {
            em->dmg.m_PosFrom = pl->pos;
            em->setRno(2, 1, 0, 0);
            if (gLog) {
                re4_log("parry: em %p id 0x%02X staggers (head-shot reaction)", (void*) em, em->id);
            }
        } else if (gLog) {
            re4_log("parry: em %p gone or busy, no stagger", (void*) em);
        }
    }
}

// (PC) with a test switch the hook runs from the start (the test player follows the swings before the first hit)
struct EnvStart {
    EnvStart()
    {
        readEnv();
        if (gEnvOn || gTurn || gAutoDelay >= 0) {
            gHooked = true;
            re4_add_frame_hook(hook);
        }
    }
} gEnvStart;

}  // namespace

extern "C" {

// The app (CoreBridge.setAim bit 31 via runtime/aim_options.cpp): the switch; any thread.
void re4_parry_set(int on)
{
    const int want = on ? 1 : 0;
    if (gOn.exchange(want) != want) {
        re4_log("knife parry: %s", want ? "on (a knife slash just before a Ganado's swing parries it)" : "off (as the game)");
    }
    static std::atomic<bool> hooked(false);
    if (want && !hooked.exchange(true)) {
        re4_add_frame_hook(hook);  // the window and the lockout follow every slash from now on
    }
}

// Patch 0264 (em10AtkCk, before EmAtkHitCk; the game thread): 1 = the player parried this swing (no damage; the caller
// marks the swing as done and plays the clank). `no` the attack kind (Em10AtkTbl), `wepType` the Ganado's weapon,
// `emType` its cModel::type.
int re4_parry_em10(cEm* em, ATK_INFO* info, Vec* a, Vec* b, int no, int wepType, int emType)
{
    readEnv();
    if (!on()) {
        if (gTurn && !gHooked) {  // the PC pictures without the parry: Leon turns the same
            gHooked = true;
            re4_add_frame_hook(hook);
        }
        return 0;
    }
    if (!gHooked) {
        gHooked = true;
        re4_add_frame_hook(hook);
    }
    cPlayer* pl = pPL;
    if (!inKnife(pl) || (s16) pG->pl_life <= 0 || pl->dmg.isDamage()) {
        return 0;
    }
    if (wepType == 4 || no == 0xC || emType == 2 || emType == 6) {
        return 0;
    }
    // would the swing reach him? (the game's own test; it only notes the hit part on the player)
    if (!EmAtkHitCk2(info, a, b)) {
        return 0;
    }
    const f32 face = fabsf(Muku(&pl->pos, &em->pos, pl->ang.y, 3.1415927f));
    const f32 f = pl->Motion.Seq_frame;
    const bool slash = pl->r_no_2 == 2, draw = pl->r_no_2 == 0;
    const int win = window();
    const f32 g = knifeFrames(pl, f > 0.0f ? f : 0.0f);  // (1.1.8) in game frames
    const unsigned started = gFrame - (unsigned) g;
    const char* why = 0;
    if (!slash && !draw) {
        why = "knife held, no slash";
    } else if (g > (f32) win) {
        why = "too early";
    } else if (face > kFacing) {
        why = "not facing";
    } else if (gLockUntil != 0 && (int) (started - gLockUntil) < 0) {
        why = "lockout after a missed slash";
    }
    if (gLog) {
        re4_log("parry: frame %u swing kind %d of em 0x%02X (type %d, weapon %d) reached Leon in the knife %s at its frame "
                "%.1f (window %d), angle %.0f, %d frames after the swing began: %s",
                gFrame, no, em->id, emType, wepType, slash ? "slash" : draw ? "draw" : "stance", f, win,
                face * 57.29578f, swingAge(em), why ? why : "PARRIED");
    }
    if (why) {
        gMisses++;
        return 0;
    }
    gParries++;
    gSlashParried = true;
    gPendEm = em;
    gPendAt = gFrame;
    gPendSlash = draw;
    gRecoverUntil = gFrame + 40;
    pl->dmg.m_pDamageYarare = 0;
    re4_log("knife parry: %u (not parried %u)", gParries, gMisses);
    return 1;
}

}  // extern "C"
