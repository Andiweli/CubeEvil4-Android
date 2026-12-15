// Own achievements (1.3.0; the project owner's decision of 11.12.2026: "Die Erfolge sehen klasse aus", the 20 of the
// proposal builds\workthread-1.2.12-proposals\PROPOSAL-1.2.12.md, its rules, one-time cheats mark the game; Steady aim
// first left out, then "Steady Aim soll auch sperren, sorry mein Fehler", the same day; nothing of other projects'
// code). 1.3.2 (the project owner's decision of 12.12.2026, "Ja, so bauen"): ten more, 50 enemies with each of ten
// weapons, 30 in all, counted exactly (patch 0280). 15.12.2026 (the project owner through the coordinator: "steady hands
// nimm raus stattdessen"): "Steady Hands" (13) retired, "Limited Healing" (31) in its place, still 30 (patch 0282).
// Compiled with the game's flags into libre4_main; patch 0279 calls re4_achv_event at the game's own places, the app
// asks re4_core_achievements (the overlay, the list page).
//
// What counts, read where the game itself does it (the same code with every disc: prototype, EU, US, JP, KR):
//   a chapter's end     SceChapterEnd (sce_com.cpp), the section just ended (CHAPTER_NO), before the game clears
//                       its chapter counters: 1-3 and later "Out of the Woods", 4-4 and later "Island Hopper",
//                       Berserker on "Seeing Red"; the healing items' count starts again (below). ("Steady Hands",
//                       30 shots or more with 80 % hits, is retired since 15.12.2026)
//   the story's end     r333 after the results (game_cnt + 1): "Mission Accomplished", the game's continue counter
//                       (g_continue_cnt) at 5 or less "Survivor's Pride", at most 2 healing items in every chapter
//                       "Limited Healing"
//   a healing item      cItemMgr::use (item.cpp, patch 0282: every item used, from the case, when picked up, for Leon
//                       or for Ashley; re4achv::healingItem: the spray, the green herb and its mixes, the eggs, the
//                       fish): the count of this chapter in the save (GLOBAL_WK pad_82ED[2], re4achv::heal*), so a
//                       continue, a retry or a load puts it back with the case; a 3rd in a chapter loses "Limited
//                       Healing" for this game, so does a chapter with a blocking cheat, and a save of an older
//                       version past chapter 1-1 cannot earn it (its chapters were never counted)
//   the play time       (OUYA only, 16.12.2026: "Couch Potato", 32) once a second while the room plays: the game's own
//                       play time of this game (GetGameTime, main_sub.cpp: the save's play_time and the running part,
//                       real seconds, what the save screen shows; a continue keeps it, a load brings the save's) at
//                       2:00:00 or more; as the events: not while a blocking cheat is on or was on since the
//                       chapter's start (gTaint: it waits for the next chapter), never in a marked game
//   an enemy's death    EmSetDieCnt (em_set.cpp): every enemy death the game counts for its results ("enemies
//                       killed"; the animals are never counted). The bosses by their id: the lake's 0x2F "Bigger
//                       Boat", a giant 0x2B "Giant Slayer", the sewer's creature 0x2C "Pest Control", the old army
//                       friend 0x39 in r31c "Old Comrade". The killing hit (the enemy's last registered damage,
//                       cDmgInfo: the game keeps its kind and hit box after the hit is handled): the knife (kind 0x10)
//                       "Clean Cut", a Ganado's head box (parts 5) by a bullet "Between the Eyes"; the weapons
//                       (1.3.2): the hit's kind with patch 0280's mark (Leon's own gun, 0x80 | the weapon; Luis's
//                       Red9 in r11c has none) counts for the weapon: Handgun "Standard Issue", Punisher "Straight
//                       Through", Red9 "Red Carpet", Blacktail "Black Belt", Matilda "Three's a Crowd", Killer7
//                       "Lucky Seven", Handcannon "Big Bang", Shotgun "Point Blank", Rifle "Long Shot", TMP "Spray
//                       and Pray", 50 each, every weapon only for itself (re4achv::weaponCounter)
//   a suplex            em10FSAction, Leon's branch "Ring Time"
//   the blue medallions stage.cpp, the count of the save's shot ones when it changes: 15 "Feeling Blue"
//   a treasure          sceAtGetItem (sce_at.cpp), item types 5 and 0xC (the treasure chime): "Magpie"
//   the merchant        Merchant::sell (the player buys) and a tune-up (ss_shop.cpp): the pesetas, "Big Spender"
//   the bottle caps     r22c getBonus, a set complete: "Fairground Ace"
//   the dog             em21, freed from the bear trap (SCF_R100_DOG_RUN): "Puppy Love"
//   Ashley's part       r20d, its end (SCF_R20D_END_OF_ASHLEY_PLAY): "Her Turn Now"
//
// The rules (the proposal's; the cheats as the project owner decided them on 11.12.2026 before the push):
//   - Leon's story only: nothing in Assignment Ada or The Mercenaries; the counters with Leon as the player (a
//     stand-in of the cheat "Player character" blocks anyway).
//   - While a cheat of the cheat page's sections PLAYER, WEAPONS or GENERAL & INVENTORY is on, nothing counts and
//     nothing unlocks (the project owner, 11.12.2026, before 1.3.0's push: "Alle darunter inkl. GEGNER UND UMGEBUNG
//     ... dürfen aktiv sein und die Erfolge werden dennoch gewertet"; "Steady Aim soll auch sperren"): infinite
//     health, infinite ammo, invisibility, one-hit kill, Steady aim, automatic QTEs, "Stack items", the merchant's
//     "All weapons" / "All tune-ups"; and a stand-in player character (Leon's story played as Leon). Not: the costumes
//     (a look only), and nothing of ENEMIES & ENVIRONMENT or under it (random items, Random enemies, More enemies, the
//     health bars, Bloody mode, HUNK's neck break, the mods), nor Berserker. The rule: re4achv::cheatsBlock (achievements_state.h, checked on the PC). What
//     spans a chapter (its end, the story's end, a boss, the caps, the dog, Ashley's part) also needs the chapter
//     without them: one seen on since the chapter's start (or the game's load) blocks those until the next chapter.
//   - A one-time cheat button (WEAPONS: "Into the case"; GENERAL & INVENTORY: the First Aid Spray, the herbs, the extra
//     games, the case, the pesetas, "Refill ammo"; no other section has one) used while a story game runs marks that
//     save for good, and a marked save earns nothing more; so do the prototype's debug menu (SELECT held) and a new
//     game started in another room than the opening by its debug start menu. The
//     mark: GLOBAL_WK 0x82ED (0xC4) and 0x82EE (what: 1 a cheat button, 2 the debug menu, 4 a debug start), two of the
//     three bytes the compiler leaves between ope_ow_type (a byte, sscrn.cpp stores it with stb) and ope_mdt_bits (a
//     word; the third, 0x82EF, holds "Limited Healing"'s count since 15.12.2026): inside the saved block
//     (0x4F80..0x8678), single bytes for the save's byte order (save_layout.inc),
//     cleared for a new game by SubScreenGameInit (gameInit, before a load puts the save's back). No code of the debug
//     build reads them; the retail binaries were not searched, but the bytes lie in the same alignment gap there.
//   - The state lives in the app's files (achievements.json in the data folder: what is unlocked with its time,
//     what the overlay has still to show, the counters), never in a save: a continue, a reload or an instant load
//     does not take anything back, and a kill made again after one counts again.
//
// The overlay (the app): shown when the player plays (re4_core_achievements 0: no event, film, sub screen, item pick-up,
// typewriter, death or door scene, options, title, loading, the opening's drive, photo mode) for a moment, and the app
// adds its own (its menu, the recording mode); its sound is the game's own treasure chime (SndCall(0, 0x13),
// sce_at.cpp), played here in the next game frame.
//
// The OUYA (coordinator, 11.12.2026): this file, achievements_state.h and patches 0279 and 0280 go there unchanged; they
// need only what both cores have (patches up to 0278 without 0277, health_bars.cpp, photo_mode.cpp, berserker.cpp,
// cheats.cpp; 0280 changes only em.cpp and pl_wep.cpp, 0282 only item.cpp, as the OUYA's core has them).
//
//   RE4_ACHV_LOG=1   (the PC checks) a line for every enemy death (id, the hit's kind, mark and box, counted or why
//                    not, the weapon's counter), every healing item used (the save's byte) and
//                    whenever the player starts or stops playing (when an overlay may show)
//   RE4_ACHV_TEST=1  (the PC checks) a debug start in another room (RE4_START_ROOM) does not mark the game, and the
//                    app's overlay is played here: the waiting ones taken one by one while the player plays
// the C++ library's headers before the game's (the NDK's libc++ with the game's flags: port/tools/whole_build.sh)
#include "achievements_state.h"

#include <atomic>
#include <errno.h>
#include <pthread.h>  // (1.3.0-OUYA) not <mutex>: the OUYA's NDK r23 libc++ fails with the game's flags
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "types.h"
#include "global.h"
#include "em.h"
#include "sce.h"
#include "item.h"
#include "snd.h"

extern GLOBAL_WK* pG;
u32 GetGameTime(u32* ret_time, u32* ret_min, u32* ret_sec);  // main_sub.cpp: the play time of this game in seconds

extern "C" {
void re4_log(const char* fmt, ...);
const char* re4_data_dir(void);
int re4_cheats_wanted(void);       // runtime/cheats.cpp
int re4_stack_items(void);         // runtime/cheats.cpp (patch 0254)
int re4_merchant_all(void);        // runtime/cheats.cpp (patch 0259)
int re4_berserker_on(void);        // runtime/berserker.cpp
int re4_hud_off_now(void);         // runtime/health_bars.cpp
int re4_photo_mode_on(void);       // runtime/photo_mode.cpp
}

namespace {

using re4achv::State;

const u8 kMark = 0xC4;
enum { kMarkButton = 1, kMarkDebugMenu = 2, kMarkDebugStart = 4 };

// (1.3.0-OUYA) a pthread lock as runtime/ai.cpp and core_api.cpp: <mutex> of NDK r23 does not build with the game's
// flags (the main app's newer NDK does)
pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
struct Locked {
    Locked() { pthread_mutex_lock(&gLock); }
    ~Locked() { pthread_mutex_unlock(&gLock); }
    Locked(const Locked&) = delete;
    Locked& operator=(const Locked&) = delete;
};
State gState;
bool gLoaded, gDirty;
std::atomic<bool> gTaint(false);  // a blocking cheat was on since the chapter's start (or the game's load)
std::atomic<int> gSound(0);  // the app showed one: the chime in the next game frame
std::atomic<long long> gFreeSince(0), gLastFree(0);  // ms: the player plays since, and the last such frame

bool logOn()
{
    static int on = -1;
    if (on < 0) {
        const char* v = getenv("RE4_ACHV_LOG");
        on = v && v[0] == '1';
    }
    return on != 0;
}

long long nowMs()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

const char* kNames[re4achv::kMaxId + 1] = {"",
    "Out of the Woods", "Her Turn Now", "Island Hopper", "Mission Accomplished", "Bigger Boat", "Giant Slayer",
    "Pest Control", "Old Comrade", "Hunting Season", "Between the Eyes", "Clean Cut", "Ring Time",
    "(retired: Steady Hands)", "Survivor's Pride", "Feeling Blue", "Magpie", "Big Spender", "Fairground Ace",
    "Puppy Love", "Seeing Red", "Standard Issue", "Straight Through", "Red Carpet", "Black Belt", "Three's a Crowd",
    "Lucky Seven", "Big Bang", "Point Blank", "Long Shot", "Spray and Pray", "Limited Healing",
    "Couch Potato"};

// "Limited Healing"'s byte in the save block (re4achv::heal*)
u8& healByte()
{
    return pG->pad_82ED[2];
}

void path(char* out, size_t size, const char* suffix)
{
    snprintf(out, size, "%s/achievements.json%s", re4_data_dir(), suffix);
}

void load()
{
    gLoaded = true;
    gDirty = false;
    gState.clear();
    char file[1100];
    path(file, sizeof(file), "");
    FILE* f = fopen(file, "rb");
    if (!f) {
        return;
    }
    static char text[16384];
    const size_t n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
    text[n] = 0;
    if (!re4achv::fromJson(text, n, &gState)) {
        char bad[1120];
        path(bad, sizeof(bad), ".bad");
        rename(file, bad);
        re4_log("achievements: %s unreadable, kept as achievements.json.bad; starting empty", file);
        return;
    }
    re4_log("achievements: %s: %d of %d unlocked, %d to show (kills %u, heads %u, knife %u, treasures %u, pesetas "
            "spent %u)", file, gState.unlockedCount(), (int) re4achv::kCount, gState.pendingCount,
            (unsigned) gState.counter[re4achv::kKills],
            (unsigned) gState.counter[re4achv::kHeads], (unsigned) gState.counter[re4achv::kKnife],
            (unsigned) gState.counter[re4achv::kTreasures], (unsigned) gState.counter[re4achv::kSpent]);
    re4_log("achievements: the weapons: handgun %u, punisher %u, red9 %u, blacktail %u, matilda %u, killer7 %u, "
            "handcannon %u, shotgun %u, rifle %u, tmp %u", (unsigned) gState.counter[re4achv::kWHandgun],
            (unsigned) gState.counter[re4achv::kWPunisher], (unsigned) gState.counter[re4achv::kWRed9],
            (unsigned) gState.counter[re4achv::kWBlacktail], (unsigned) gState.counter[re4achv::kWMatilda],
            (unsigned) gState.counter[re4achv::kWKiller7], (unsigned) gState.counter[re4achv::kWHandcannon],
            (unsigned) gState.counter[re4achv::kWShotgun], (unsigned) gState.counter[re4achv::kWRifle],
            (unsigned) gState.counter[re4achv::kWTmp]);
}

void loadOnce()
{
    if (!gLoaded) load();
}

// the file anew (a temporary one renamed over it: a failed write keeps the old)
void save()
{
    gDirty = false;
    char file[1100], tmp[1120];
    path(file, sizeof(file), "");
    path(tmp, sizeof(tmp), ".tmp");
    static char text[4096];
    int n = re4achv::toJson(gState, text, sizeof(text) - 1);
    if (n < 0 || n >= (int) sizeof(text) - 1) n = 0;  // (never: 30 ids, 32 to show, 17 counters fit in ~1300)
    text[n++] = '\n';
    FILE* f = fopen(tmp, "wb");
    bool ok = n > 1 && f && fwrite(text, 1, (size_t) n, f) == (size_t) n;
    if (f && fclose(f) != 0) ok = false;
    if (!ok || rename(tmp, file) != 0) {
        unlink(tmp);
        gDirty = true;
        re4_log("achievements: %s not written (%s)", file, strerror(errno));
    }
}

bool extraGame()
{
    return SysFlagChk(pG, SYS_OMAKE_ADA_GAME) || SysFlagChk(pG, SYS_OMAKE_ETC_GAME);
}

bool storyGame()
{
    return pG && !extraGame();
}

bool marked()
{
    return pG && pG->pad_82ED[0] == kMark;
}

// "Limited Healing"'s byte in words (the log)
const char* healWhy(u8 b)
{
    return (b & re4achv::kHealOver) ? "lost: a chapter with more than 2"
        : (b & re4achv::kHealCheat) ? "lost: a chapter with a cheat"
        : !(b & re4achv::kHealTracked) ? "not counted from chapter 1-1"
        : "still possible";
}

bool blockingCheats()
{
    return re4achv::cheatsBlock(re4_cheats_wanted(), re4_stack_items(), re4_merchant_all());
}

void unlocked(int id, const char* why)
{
    if (gState.unlock(id, (int64_t) time(nullptr))) {
        gDirty = true;
        re4_log("achievements: unlocked %d \"%s\" (%s) in r%03x at frame %u, %d of %d", id, kNames[id], why,
                (unsigned) pG->room_id, (unsigned) pG->Frame_cnt, gState.unlockedCount(), (int) re4achv::kCount);
        save();
    }
}

void counted(re4achv::Counter c, uint32_t n, bool best = false)
{
    int ids[re4achv::kCount];
    const int k = best ? gState.best(c, n, (int64_t) time(nullptr), ids) : gState.add(c, n, (int64_t) time(nullptr), ids);
    gDirty = true;
    for (int i = 0; i < k; i++) {
        re4_log("achievements: unlocked %d \"%s\" (%s %u) in r%03x at frame %u, %d of %d", ids[i], kNames[ids[i]],
                re4achv::kCounterNames[c], (unsigned) gState.counter[c], (unsigned) pG->room_id,
                (unsigned) pG->Frame_cnt, gState.unlockedCount(), (int) re4achv::kCount);
    }
    if (k) save();
}

bool ganado(int id)
{
    return id >= 0x10 && id <= 0x20 && id != 0x18;
}

// a bullet's hit (the guns' kinds; not the knife 0x10, the rocket 0x0D, the mine 0x0E, blasts, kicks, enemy weapons)
bool bullet(int kind)
{
    return (kind >= 1 && kind <= 0x11 && kind != 0x0D && kind != 0x0E && kind != 0x10) || kind == 0x21;
}

void kill(const cEm* em, bool blocked, bool clean)
{
    const int kind = em->dmg.m_Wep;
    const int mark = em->dmg.m_Padding03;  // patch 0280: 0x80 | the weapon, Leon's own gun made the hit
    const int weapon = re4achv::weaponCounter(kind, mark);
    const YARARE_INFO* box = em->dmg.m_pDamageYarare;
    const int part = box ? box->parts_no : -1;
    const bool leon = pG->pl_type == 0;
    const bool head = ganado(em->id) && part == 5 && bullet(kind);
    if (logOn()) {
        re4_log("achievements: enemy 0x%02x died in r%03x at frame %u: hit kind 0x%02x, mark 0x%02x, box %d, hit state "
                "%d/%d; %s%s%s", em->id, (unsigned) pG->room_id, (unsigned) pG->Frame_cnt, kind, mark, part,
                em->dmg.m_Flag, em->dmg.m_Timer,
                !leon ? "not Leon" : blocked ? (marked() ? "the save is marked" : "a cheat blocks")
                : kind == 0x10 ? "counted, the knife" : head ? "counted, a head shot" : "counted",
                !leon || blocked || weapon < 0 ? "" : ", weapon ", !leon || blocked || weapon < 0 ? ""
                : re4achv::kCounterNames[weapon]);
    }
    if (!leon || blocked) {
        return;
    }
    counted(re4achv::kKills, 1);
    if (weapon >= 0) {
        counted((re4achv::Counter) weapon, 1);
    }
    if (kind == 0x10) {
        counted(re4achv::kKnife, 1);
    }
    if (head) {
        counted(re4achv::kHeads, 1);
    }
    if (!clean) {
        return;
    }
    switch (em->id) {
    case 0x2F: unlocked(re4achv::kBiggerBoat, "the lake's monster"); break;
    case 0x2B: unlocked(re4achv::kGiantSlayer, "a giant"); break;
    case 0x2C: unlocked(re4achv::kPestControl, "the sewer's creature"); break;
    case 0x39:
        if (pG->room_id == 0x31C) unlocked(re4achv::kOldComrade, "the duel in r31c");
        break;
    }
}

bool testRoomStart()
{
    const char* v = getenv("RE4_ACHV_TEST");
    return v && v[0] == '1';
}

void markSave(int why, const char* what)
{
    if (!pG || !storyGame() || pG->Rno0 != 3) {
        return;
    }
    const bool before = marked();
    pG->pad_82ED[0] = kMark;
    pG->pad_82ED[1] |= (u8) why;
    if (!before) {
        re4_log("achievements: %s: this game is marked, it earns no achievements any more", what);
    }
}

}  // namespace

// Patch 0279: the game's events (the game thread; C++ linkage: the game's files declare it in the line of the call)
void re4_achv_event(int kind, int value, const void* p)
{
    if (!pG) {
        return;
    }
    Locked l;
    loadOnce();
    if (kind == 11) {
        // gameInit's end: a new game or a load; the chapter starts without the cheats seen before
        gTaint = blockingCheats();
        // the room it starts in (title.cpp: G_ROOM_ID, stage << 8 | room): the opening r120, or r100 (the debug
        // start menu's line "DEBUG GAME" with its preset, which the app takes without showing the menu)
        const unsigned room = (unsigned) pG->stage_no << 8 | pG->room_no;
        const bool fresh = SysFlagChk(pG, SYS_NEW_GAME) && !SysFlagChk(pG, SYS_LOAD_GAME);
        healByte() = re4achv::healGameStart(healByte(), pG->chapter);
        re4_log("achievements: %s in r%03x (jump point %d), %s%s; healing 0x%02x (%d this chapter, %s)",
                fresh ? "a new game" : "a game loaded", room, pG->JumpPoint, extraGame() ? "an extra game" : "Leon's story",
                marked() ? ", the save is marked (no achievements)" : "", (unsigned) healByte(),
                healByte() & re4achv::kHealCount, healWhy(healByte()));
        if (fresh && storyGame() && ((room != 0x120 && room != 0x100) || pG->JumpPoint != 0)) {
            if (testRoomStart()) {
                re4_log("achievements: started in another room, not marked (RE4_ACHV_TEST=1)");
            } else {
                pG->pad_82ED[0] = kMark;
                pG->pad_82ED[1] |= kMarkDebugStart;
                re4_log("achievements: a new game in r%03x (the debug start menu): it earns no achievements", room);
            }
        }
        return;
    }
    if (!storyGame()) {
        return;
    }
    const bool blocked = blockingCheats() || marked();
    const bool clean = !blocked && !gTaint;
    switch (kind) {
    case 1: {  // SceChapterEnd: `value` the section that ended (CHAPTER_NO)
        const unsigned shots = pG->c_shot_cnt, hits = pG->c_hit_cnt;
        re4_log("achievements: chapter end %d in r%03x: hits %u of %u shots, %d healing items%s%s", value,
                (unsigned) pG->room_id, hits, shots, healByte() & re4achv::kHealCount,
                re4_berserker_on() ? ", Berserker" : "",
                clean ? "" : blocked ? (marked() ? ", the save is marked" : ", a cheat blocks") : ", a cheat was on");
        if (clean) {
            if (value >= CHAPTER_1_3) unlocked(re4achv::kOutOfTheWoods, "chapter 1 finished");
            if (value >= CHAPTER_4_4) unlocked(re4achv::kIslandHopper, "chapter 5 reached");
            if (re4_berserker_on()) unlocked(re4achv::kSeeingRed, "a chapter in Berserker mode");
        }
        // before the game's chapter save (GameSave.save(pSaveData, 2)): the next chapter's continue point starts at 0
        healByte() = re4achv::healChapterEnd(healByte(), clean);
        re4_log("achievements: healing 0x%02x for the next chapter (%s)", (unsigned) healByte(), healWhy(healByte()));
        gTaint = blockingCheats();
        break;
    }
    case 2:  // r333: the story's end, after the results
        re4_log("achievements: the story's end, %u continues, healing 0x%02x (%s)%s", (unsigned) pG->g_continue_cnt,
                (unsigned) healByte(), healWhy(healByte()),
                clean ? "" : blocked ? ", blocked" : ", a cheat was on in the chapter");
        if (clean) {
            unlocked(re4achv::kMissionAccomplished, "the story's end");
            if (pG->g_continue_cnt <= 5) unlocked(re4achv::kSurvivorsPride, "the story with 5 continues or fewer");
            if (re4achv::healEarned(healByte())) {
                unlocked(re4achv::kLimitedHealing, "the story with at most 2 healing items a chapter");
            }
        }
        break;
    case 3:  // EmSetDieCnt
        if (p) kill((const cEm*) p, blocked, clean);
        break;
    case 4:  // em10FSAction, Leon's suplex
        if (pG->pl_type == 0 && !blocked) counted(re4achv::kSuplex, 1);
        break;
    case 5:  // stage.cpp: the save's count of shot blue medallions changed
        if (!blocked && value > 0) counted(re4achv::kMedals, (uint32_t) value, true);
        break;
    case 6:  // sceAtGetItem: a treasure picked up (`value` its item)
        if (pG->pl_type == 0 && !blocked) counted(re4achv::kTreasures, 1);
        break;
    case 7:  // the merchant: pesetas spent (bought, tuned up)
        if (pG->pl_type == 0 && !blocked && value > 0) counted(re4achv::kSpent, (uint32_t) value);
        break;
    case 8:  // r22c getBonus: a set of bottle caps complete
        if (clean) unlocked(re4achv::kFairgroundAce, "a set of bottle caps");
        break;
    case 9:  // em21: the dog freed from the trap
        if (clean) unlocked(re4achv::kPuppyLove, "the dog freed");
        break;
    case 10:  // r20d: the end of Ashley's part
        if (clean) unlocked(re4achv::kHerTurnNow, "Ashley's part");
        break;
    case 12:  // patch 0282, cItemMgr::use: `value` the item used (a heal that failed on a full life never comes here)
        if (re4achv::healingItem(value)) {
            healByte() = re4achv::healUsed(healByte());
            re4_log("achievements: healing item 0x%02x used for %s in r%03x at frame %u: %d this chapter, 0x%02x (%s)",
                    value, ItemMgr.getToWhom() == 0 ? "the player" : "the partner", (unsigned) pG->room_id,
                    (unsigned) pG->Frame_cnt, healByte() & re4achv::kHealCount, (unsigned) healByte(),
                    healWhy(healByte()));
        }
        break;
    }
}

// Patch 0279 (game.cpp gameMainLoop, every frame of the room's play): a blocking cheat seen, whether the player plays
// (for the overlay), the chime the app asked for (C++ linkage, as re4_achv_event)
void re4_achv_frame()
{
    if (!pG) {
        return;
    }
    if (blockingCheats()) {
        gTaint = true;
    }
    const long long ms = nowMs();
    // the HUD's rule (health_bars.cpp), not the opening's drive (r120: no event, no status bit tells it from play; PC
    // check of 11.12.2026), no photo mode. The recording mode (1.2.9) is the app's to check (CoreActivity
    // achievementMayShow): the OUYA's core has none, and this file is the same there (coordinator, 11.12.2026)
    const bool plays = !re4_hud_off_now() && pG->room_id != 0x120 && !re4_photo_mode_on();
    if (plays) {
        long long none = 0;
        gFreeSince.compare_exchange_strong(none, ms);
        gLastFree.store(ms);
    } else {
        gFreeSince.store(0);
    }
    if (gSound.exchange(0) && plays) {
        SndCall(0, 0x13, 0, 0, 0, 0);
    }
    // (OUYA) "Couch Potato": the game's play time of this game, once a second (the game's frames: 60 a second)
    if ((pG->Frame_cnt % 60) == 0 && storyGame() && pG->Rno0 == 3) {
        u32 h, m, sec;
        const u32 played = GetGameTime(&h, &m, &sec);
        if (played >= (u32) re4achv::kCouchSeconds && !marked() && !gTaint) {
            Locked l;
            loadOnce();
            unlocked(re4achv::kCouchPotato, "2 hours of play time in this game");  // once: unlock() is false after
        }
    }
    if (logOn() || testRoomStart()) {
        // the PC checks: when the overlay could show one (the app asks for a second of play), and with
        // RE4_ACHV_TEST=1 the app's part played here: one taken after 30 frames of play, the next 261 frames
        // (8.7 seconds of the overlay) later, each while the player plays
        static int lastPlays = -1;
        static unsigned since, nextAt;
        const unsigned frame = (unsigned) pG->Frame_cnt;
        if ((int) plays != lastPlays) {
            re4_log("achievements: the player %s in r%03x at frame %u (status %08x %08x %08x %08x, player type %d)",
                    plays ? "plays (an overlay may show)" : "does not play (overlays wait)", (unsigned) pG->room_id,
                    frame, (unsigned) pG->Status_flg[0], (unsigned) pG->Status_flg[1], (unsigned) pG->Status_flg[2],
                    (unsigned) pG->Status_flg[3], pG->pl_type);
            lastPlays = plays;
            since = frame;
        }
        if (testRoomStart() && plays && frame - since >= 30 && frame >= nextAt) {
            Locked l;
            if (const int id = gState.take()) {
                save();
                re4_log("achievements: (RE4_ACHV_TEST) the overlay shows %d \"%s\" at frame %u, %d more wait", id,
                        kNames[id], frame, gState.pendingCount);
                nextAt = frame + 261;
            }
        }
    }
}

extern "C" {

// runtime/cheats.cpp (a one-time cheat button done) and core_api.cpp (the debug menu opened)
void re4_achv_cheat_used(int what)
{
    if (what >= 100) {
        markSave(kMarkDebugMenu, "the debug menu");
    } else {
        markSave(kMarkButton, "a one-time cheat button");
    }
}

// The app (CoreBridge.achievements*; any thread). op 0: the state for the overlay, saving the counters when they
// changed: bit 0 the player plays (a second at least, no film, menu or photo mode), bit 1 a cheat blocks,
// bit 2 the game is marked, bits 8..15 how many wait to be shown. 1: the next one to show (its number, 0 none) taken
// off the list; `arg` 1 plays the game's chime with it. 2: the state as the file's text into `text` (`size` bytes;
// with ,"paused":0|1,"marked":0|1), returns its length (more than `size`: too small). 3: everything reset (the
// unlocked, the counters, the list), returns 1. 4: the file read again (after "Import Player Data"), returns 1.
int re4_core_achievements(int op, int arg, char* text, int size)
{
    Locked l;
    loadOnce();
    switch (op) {
    case 0: {
        if (gDirty) save();
        const long long ms = nowMs(), since = gFreeSince.load(), last = gLastFree.load();
        const bool plays = since && last && ms - last < 300 && ms - since >= 1000 && !re4_photo_mode_on();
        const int waiting = gState.pendingCount > 255 ? 255 : gState.pendingCount;
        return (plays ? 1 : 0) | (blockingCheats() ? 2 : 0) | (marked() ? 4 : 0) | waiting << 8;
    }
    case 1: {
        const int id = gState.take();
        if (id) {
            save();
            if (arg & 1) gSound.store(1);
            re4_log("achievements: the app shows %d \"%s\"", id, kNames[id]);
        }
        return id;
    }
    case 2: {
        char extra[64];
        snprintf(extra, sizeof(extra), ",\"paused\":%d,\"marked\":%d", blockingCheats() ? 1 : 0, marked() ? 1 : 0);
        char none[1];
        return re4achv::toJson(gState, text && size > 0 ? text : none, text && size > 0 ? (size_t) size : 0, extra);
    }
    case 3:
        gState.clear();
        gTaint = blockingCheats();
        save();
        re4_log("achievements: reset (the app)");
        return 1;
    case 4:
        load();
        return 1;
    }
    return 0;
}

}  // extern "C"
