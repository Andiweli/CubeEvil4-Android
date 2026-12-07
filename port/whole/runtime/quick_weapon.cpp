// "Quick weapon switch" (1.1.7, wish of the project owner, 28.11.2026: "zwischen den Waffen im Koffer schnell wechseln,
// ohne den Koffer zu öffnen"), compiled with the game's flags into libre4_main.
//
// The case's weapons in its reading order (the cells top left to bottom right: cItem::y, then x; only what lies in the
// case, cItem::board 1, not the spare board), the guns and launchers of the game's weapon table (item.cpp wep_info)
// with the grenades only when the player wants them (the eggs, the knife and the empty hands never). The app asks for
// the next or the previous one or the case's n-th (re4_core_quick_weapon: the menu's switch on, the mapped "Next weapon"
// / "Previous weapon", the keyboard's 1..9, its wheel); in the core: the D-pad's left and right (a filter on PADRead's
// buttons: while the switch is on and the player plays without aiming, left and right are taken from the game, a press
// asks for the previous / next weapon; while he aims they stay the game's, its fine aim), the mouse wheel outside the
// scope and the binoculars (runtime/wheel_zoom.cpp) and a finger on the life gauge (runtime/menu_touch.cpp hands the
// app's drag events over: a tap the next weapon, a swipe to the left the next, to the right the previous; the bottom
// right corner of the picture the screen shows, where the gauge lies, picture.cpp).
//
// The switch is the game's own, as SubScreenExit does it after the case under its fade (sscrn.cpp step 4): the item
// armed (ItemMgr.arm), the weapon sounds stopped (SndBlkStop 2), the weapon released, its file and module read from
// the disc (weaponLoad: ReadWepData waits with TaskSleep, so a task of its own, priority 2 as the debug tool's weapon
// change), the bullet type, weaponInit, the player's routine back to its start. Only where the game would open the
// case (SubScreenCall: the player and Ashley alive, the sub screen enabled and no request, cPlayer::subScrCheck), in
// play (no event, no sub screen; since 1.2.0 also no memory card screen, menu, result table, scene stop, message,
// ladder, item taken, quick-time prompt or photo mode; since 1.2.6 not in the boat or crouched in a low passage:
// allowed; the shop is a sub screen), not as Ashley, not while he aims or holds the knife, and one at a time; the D-pad's left and right stay
// the game's wherever it may not switch. The new weapon's English name and its place in the order for the app's
// label (re4_core_quick_weapon's reply).
//
// (1.2.8, the project owner's decision of 06.12.2026, a player's wish) The menu's "Grenades": Off, In the cycle (with
// the weapons, as the switch "Grenades in the cycle" until 1.2.7) or On D-pad up/down: the grenades and the Mine
// Thrower a second list, in their own order (hand, incendiary, flash grenade, Mine Thrower; each kind once, only what
// lies in the case), on the D-pad's up and down (in play only, as left and right: in the game's menus they stay the
// game's) and the mapped "Next grenade" / "Previous grenade" (requests +2 / -2, with every setting of "Grenades"); left
// and right then go through the other weapons, the Rocket Launcher stays with them. The game uses up and down only in
// its menus (the memory card screens, the options, the title). The label shows such a switch with up and down marks.
// (1.2.9, the project owner's wish of 07.12.2026) The Mine Thrower left the grenades' list: with "On D-pad up/down" left
// and right go through all the weapons, the Mine Thrower and the Rocket Launcher too, up and down (and "Next grenade" /
// "Previous grenade") only through the hand, incendiary and flash grenades. "In the cycle" and "Off" are unchanged.
#include "types.h"
#include "global.h"
#include "item.h"
#include "em.h"
#include "player.h"
#include "scheduler.h"
#include "snd.h"

#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern GLOBAL_WK* pG;
extern cPlayer* pPL;

extern "C" void re4_log(const char* fmt, ...);
extern "C" void re4_add_frame_hook(void (*hook)(unsigned));          // runtime/pad.cpp
extern "C" void re4_pad_button_filter(unsigned short (*f)(unsigned short));  // runtime/pad.cpp (1.1.7)
extern "C" long re4_trace_free_at(void);                               // runtime/state_trace.cpp
extern "C" int re4_hud_corner_rows(int* top, int* bottom);             // runtime/picture.cpp (1.1.7)
extern "C" int re4_hud_gauge_box(int* left_e4, int* bottom_e1);       // runtime/picture.cpp (1.1.7)
extern "C" void re4_quick_weapon_touch(int phase, float u, float v);   // below
extern "C" int re4_core_quick_weapon(int how, char* name, int size, int* info);  // below
extern "C" int re4_picture_still(void);                                 // runtime/picture.cpp (menu screens)
extern "C" int re4_qte_prompt(void);                                    // runtime/qte_touch.cpp (1.2.0)
extern "C" int re4_photo_mode_on(void);                                 // runtime/photo_mode.cpp

namespace {

struct Weapon {
    u16 id;
    const char* name;
    int grenade;  // (1.2.8) its place in the grenades' list: 1 hand, 2 incendiary, 3 flash grenade (with the weapons
                  // only "In the cycle"); 0 none, a weapon (since 1.2.9 the Mine Thrower too, 4 until 1.2.8)
};
// the game's weapon table (item.cpp wep_info) without the knife (0x38), the empty hands (0x800), the eggs (0x08..0x0A)
// and 0x52's twin entries; the names as the game's English item names
const Weapon kWeapons[] = {
    {0x23, "Handgun", 0}, {0x24, "Handgun", 0}, {0x25, "Red9", 0}, {0x26, "Red9", 0},
    {0x21, "Punisher", 0}, {0x22, "Punisher", 0}, {0x40, "Handgun", 0}, {0x27, "Blacktail", 0},
    {0x28, "Blacktail", 0}, {0x03, "Matilda", 0}, {0x29, "Broken Butterfly", 0},
    {0x2A, "Killer7", 0}, {0x2B, "Killer7", 0}, {0x37, "Handcannon", 0}, {0x2C, "Shotgun", 0},
    {0x94, "Riot Gun", 0}, {0x2D, "Striker", 0}, {0x2E, "Rifle", 0}, {0x6B, "Rifle", 0},
    {0x99, "Rifle", 0}, {0x2F, "Rifle (semi-auto)", 0}, {0x6C, "Rifle (semi-auto)", 0},
    {0x51, "Rifle (semi-auto)", 0}, {0x30, "TMP", 0}, {0x31, "TMP", 0}, {0x32, "TMP", 0},
    {0x33, "TMP", 0}, {0x3E, "TMP", 0}, {0x34, "Chicago Typewriter", 0}, {0x36, "Mine Thrower", 0},
    {0xAB, "Mine Thrower", 0}, {0x35, "Rocket Launcher", 0}, {0x17, "Rocket Launcher", 0},
    {0x6D, "Infinite Launcher", 0}, {0x52, "Bow", 0}, {0x01, "Hand Grenade", 1},
    {0x02, "Incendiary Grenade", 2}, {0x0E, "Flash Grenade", 3},
};

const Weapon* weaponOf(u16 id)
{
    for (const Weapon& w : kWeapons) {
        if (w.id == id) {
            return &w;
        }
    }
    return 0;
}

int gOn, gGrenades;            // the menu's switches (re4_core_quick_weapon 0x40000000 | on | grenades << 1)
int gUpDown;                   // (1.2.8) "Grenades: On D-pad up/down" (| 16): the grenades' list on up and down
int gNoDpad, gNoTouch;         // (1.2.1) the menu's "D-pad only" / "Swipe only": | 4 without the D-pad, | 8 without
                               // a finger on the life gauge
volatile int gWant;            // a request: +1 / -1, 100 + n (the case's n-th), +2 / -2 the grenades' list, 0 none
volatile int gBusy;            // the switch task runs
cItem* gTarget;                // its weapon
int gTargetIndex, gTargetCount, gTargetList;
pthread_mutex_t gLock = PTHREAD_MUTEX_INITIALIZER;
char gName[40];                // the last switch's weapon (the app's label)
int gIndex, gCount, gList;     // the last switch's place, count and list (1: the grenades')
unsigned gSerial;              // switches done
bool gHooked;
unsigned gRefused;             // requests the state refused (the log's first lines)

// a finger on the life gauge (the app's drag: down, moves, lifted), the app's thread writes
volatile int gFinger;          // 1 while a finger that touched down on the gauge is on the picture
float gDownU, gDownV, gLastU, gLastV;
long long gDownMs;
volatile long long gTookMs;    // when a gesture on the gauge asked for a switch (the knife's swipe ignores it)

long long nowMs()
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

// In play, the player free to act as the case would open (SubScreenCall's checks); `why` the refusal. The same for
// every way to switch (a request of the app, the D-pad, the wheel, the gauge) and for the D-pad's filter, which leaves
// left and right to the game whenever this says no (1.2.0, a user's report through the project owner: in the
// typewriter's save screen the D-pad switched weapons instead of moving the choice; the owner: "DPAD links rechts soll
// nur im Spiel zum Waffenwechsel sein, nicht in anderen Screens oder beim Speichern"). The memory card screens run as
// a task of their own over the game's main loop (card.cpp CardSave: Rno0 stays 3, no sub screen flag), hence the
// checks below the first: the game's own "no play" states.
bool allowed(const char** why)
{
    GLOBAL_WK* g = pG;
    cPlayer* pl = pPL;
    if (!g || !pl || g->Rno0 != 3) {
        *why = "not in play";
        return false;
    }
    if (SysFlagChk(g, SYS_TYPEWRITER) || SysFlagChk(g, SYS_CARD_ACCESS) || StaFlagChk(g, STA_CARD_ACCESS)) {
        *why = "a memory card screen (the typewriter)";
        return false;
    }
    if (re4_picture_still() || StaFlagChk(g, STA_TITLE) || re4_photo_mode_on()) {
        *why = "a menu, a result table or the photo mode";
        return false;
    }
    // the game holds the keys or the player (scene stops, messages, the pause: SPF_KEY, SPF_PL), allows no sub
    // screen (SPF_NOTSUBSCR), or plays a scene of its own (STA_SUSPEND)
    if (SpfFlagChk(g, SPF_KEY) || SpfFlagChk(g, SPF_PL) || SpfFlagChk(g, SPF_NOTSUBSCR) ||
        StaFlagChk(g, STA_SUSPEND)) {
        *why = "the game holds the keys or the player";
        return false;
    }
    // (1.2.9) Not STA_INTO_SHOP: the merchant's greeting sets it (ss_shop.cpp getGreetMsg: he greets once per room)
    // and only the next room clears it (game.cpp, the room's start clears Status_flg), so from 1.2.0 to 1.2.8 nothing
    // switched after the merchant until a door or a checkpoint (a user's report through the project owner, 07.12.2026:
    // "weapon switching both grenades and weapons disables after interacting with merchant"). The shop itself is a
    // sub screen (STA_SUB_SCRN below, and a still picture above).
    if (StaFlagChk(g, STA_DIEDEMO) || StaFlagChk(g, STA_ITEM_GET) || StaFlagChk(g, STA_PL_LADDER) || re4_qte_prompt()) {
        *why = "dying, an item taken, a ladder or a quick-time prompt";
        return false;
    }
    if (g->pl_type == 1) {
        *why = "Ashley has no weapons";
        return false;
    }
    if (StaFlagChk(g, STA_SUB_SCRN) || StaFlagChk(g, STA_EVENT) || StaFlagChk(g, STA_SSCRN_REQUEST)) {
        *why = "an event or a sub screen";
        return false;
    }
    if (!StaFlagChk(g, STA_SSCRN_ENABLE) || (s16) g->pl_life <= 0 ||
        (pSUB && pSUB->id == 3 && (s16) g->ashley_life <= 0)) {
        *why = "the case could not open now";
        return false;
    }
    if (StaFlagChk(g, STA_SCOPE_CAMERA) || StaFlagChk(g, STA_BINOCULAR)) {
        *why = "the scope or the binoculars";
        return false;
    }
    if (pl->r_no_0 != 0 || pl->r_no_1 == 6 || pl->r_no_1 == 0xB) {
        *why = "aiming, the knife or a move of his own";
        return false;
    }
    // (1.2.6) Not in a boat (the lake's, the jet ski's: STA_PL_BOAT, routine 0xF pl_R1_Boat) and not crouched in a low
    // passage (routine 0x11 pl_R1_Crouch, PlSetCrouch), where the case opens too (subScrCheck). The switch puts the
    // routine back to its start (switchTask), which stood him up there: in the lake's boat he walked off over the
    // water and could not board again (the boat stayed in its ride state 1/1, only its wait state 1/0 offers to board:
    // pl0fRideActEvtCk), a user's report through the project owner, 04.12.2026. The game's own case does not restart
    // the routine, and in the boat it puts the weapon away (SubScreenExit: ItemMgr.arm(0)), so a switch would change
    // nothing there; the D-pad stays the game's.
    if (StaFlagChk(g, STA_PL_BOAT) || pl->r_no_1 == 0xF || pl->r_no_1 == 0x11) {
        *why = "in the boat or crouched in a low passage";
        return false;
    }
    if (pl->subScrCheck() != 1) {
        *why = "the player is busy";
        return false;
    }
    return true;
}

struct Slot {
    cItem* p;
    int key;
};

// The weapons in the case's reading order, one stop for each kind; returns how many. (1.2.8) Several cells of one kind
// (the grenades in two or more stacks, likelier with the cheat "Stack items") were a stop each until 1.2.7, so a switch
// could go from a stack of hand grenades to the next stack of hand grenades and change nothing (a player's report,
// 05.12.2026: "it switches by stack instead of by kind"). Now the kind keeps the place of its first cell in the order,
// with the cell in hand when that is one of them, else its first cell.
// `grenades` (1.2.8): the grenades' list instead, the grenades in their own order (Weapon::grenade), each kind once
// (until 1.2.8 with the Mine Thrower, its two ids one kind).
bool inList(const Weapon* w, bool grenades)
{
    if (grenades) {
        return w->grenade != 0;
    }
    if (w->grenade == 0) {
        return true;
    }
    return !gUpDown && gGrenades;  // (thrown ones "In the cycle" only)
}

int caseWeapons(Slot* out, int max, bool grenades = false)
{
    const int chr = pG->pl_type == 1;
    cItem* const cur = ItemMgr.weapon();
    int n = 0;
    for (int i = 0; i < ItemMgr.m_array_num && n < max; i++) {
        cItem* p = ItemMgr.at(i);
        if (!p || !p->isAlive(chr) || p->board != 1) {
            continue;
        }
        const Weapon* w = weaponOf(p->id);
        if (!w || !inList(w, grenades)) {
            continue;
        }
        out[n].p = p;
        out[n].key = (grenades ? w->grenade * 65536 : 0) + (int) p->y * 256 + (int) p->x;
        n++;
    }
    for (int i = 1; i < n; i++) {  // (a handful: insertion sort)
        Slot s = out[i];
        int j = i - 1;
        while (j >= 0 && out[j].key > s.key) {
            out[j + 1] = out[j];
            j--;
        }
        out[j + 1] = s;
    }
    int kinds = 0;
    for (int i = 0; i < n; i++) {
        int k = 0;
        while (k < kinds && (grenades ? out[k].key >> 16 != out[i].key >> 16 : out[k].p->id != out[i].p->id)) {
            k++;
        }
        if (k == kinds) {
            out[kinds++] = out[i];
        } else if (out[i].p == cur) {
            out[k].p = cur;  // (the place stays the kind's first)
        }
    }
    return kinds;
}

} // namespace

// (1.2.1) The case's weapon armed, and the weapon id the game loads for it: with the parts on it (a stock, a scope:
// cItemMgr::weaponId, the item's own id combined with every part whose cItem::bullet names its slot), as SubScreenExit
// reads ItemMgr.weaponId() after the case. 1.1.7 .. 1.2.0 loaded the item's own id, the bare weapon: the Red9's or the
// TMP's stock and the rifles' scopes were gone after a quick switch (a user's report through the project owner,
// 29.11.2026) until the case was opened and closed again. The core tests (game_probe.cpp) call it as well.
extern "C" unsigned short re4_quick_weapon_arm(cItem* p)
{
    ItemMgr.arm(p);
    return ItemMgr.weaponId();
}

namespace {

// The switch, the game's own steps after the case (sscrn.cpp SubScreenExit step 4), as a task: weaponLoad waits
void switchTask()
{
    cPlayer* pl = pPL;
    cItem* p = gTarget;
    const Weapon* w = p ? weaponOf(p->id) : 0;
    if (pl && p && w) {
        const ITEM_ID id = (ITEM_ID) re4_quick_weapon_arm(p);
        const int no = WeaponId2WeaponNo(id), type = WeaponId2WeaponType(id);
        SndBlkStop(2);
        pl->weaponRelease();
        pl->weaponLoad(no, type);
        pG->bullet_type = p->getBulletType();
        pl->weaponInit();
        pl->r_no_1 = 0;
        pl->r_no_2 = 0;
        pl->r_no_3 = 0;
        pthread_mutex_lock(&gLock);
        strncpy(gName, w->name, sizeof(gName) - 1);
        gIndex = gTargetIndex;
        gCount = gTargetCount;
        gList = gTargetList;
        gSerial++;
        pthread_mutex_unlock(&gLock);
        int boxLeft = -1, boxBottom = -1;
        re4_hud_gauge_box(&boxLeft, &boxBottom);
        re4_log("quick weapon: %s (item 0x%02x, with its parts 0x%02x, weapon %d type %d), %d of %d in the case%s at "
                "frame %u (the gauge from %d/10000 across, its lowest row %d/10)", w->name, (unsigned) p->id,
                (unsigned) id, no, type, gTargetIndex, gTargetCount, gTargetList ? " (the grenades' list)" : "",
                (unsigned) pG->Frame_cnt, boxLeft, boxBottom);
    }
    gTarget = 0;
    gBusy = 0;
    TaskExit();
}

// A request in the game's thread (the frame hook): the weapon it means, the task started
void serve(int want)
{
    const char* why = "";
    if (!gOn) {
        return;
    }
    if (gBusy || TaskStatus(2) != 0) {
        why = "a switch is on its way";
    } else if (allowed(&why)) {
        Slot list[48];
        const bool grenades = want == 2 || want == -2;  // (1.2.8) the grenades' list
        if (grenades) {
            want /= 2;
        }
        const int n = caseWeapons(list, 48, grenades);
        cItem* cur = ItemMgr.weapon();
        int at = -1;
        for (int i = 0; i < n; i++) {
            if (list[i].p == cur) {
                at = i;
            }
        }
        int to = -1;
        if (n > 0 && (want == 1 || want == -1)) {
            to = at < 0 ? (want > 0 ? 0 : n - 1) : (at + want + n) % n;
        } else if (want >= 101 && want - 101 < n) {
            to = want - 101;
        }
        if (n == 0) {
            why = grenades ? "no grenade in the case" : "no weapon in the case";
        } else if (to < 0) {
            why = "no such place in the order";
        } else if (to == at) {
            why = "the weapon in hand already";
        } else {
            gTarget = list[to].p;
            gTargetIndex = to + 1;
            gTargetCount = n;
            gTargetList = grenades;
            gBusy = 1;
            if (TaskExec(2, (TaskFunc) switchTask, 0)) {
                return;
            }
            gBusy = 0;
            gTarget = 0;
            why = "no task free";
        }
    }
    if (gRefused++ < 12) {
        re4_log("quick weapon: not now (%s)", why);
    }
}

// PC tests: RE4_TEST_QUICK_WEAPON="free+N:H[;free+M:H...]" (H +1, -1 or nK for the case's K-th, g+1 / g-1 the grenades'
// list; frames after the player is free), RE4_QUICK_WEAPON="1[,G[,M]]" the switch (and the grenades, G 1 in the cycle,
// 2 on the D-pad's up and down; M the menu's mode, 1 D-pad only, 2 Swipe only, 3 both) on from the start;
// RE4_TEST_QUICK_TOUCH="free+N:G[;...]" a finger on the gauge (G tap, left, right), as the app's drag events
struct Test {
    long at;
    int want;   // a request, or 1000 + 0/1/2 a gesture (tap, left, right)
};
Test gTests[16];
int gTestCount;

// A gesture on the gauge as the app's drag events bring it (PC tests): a tap, a swipe to the left or to the right
void touchGesture(int kind)
{
    const float u = 0.85f, v = 0.80f;
    re4_quick_weapon_touch(0, u, v);
    re4_quick_weapon_touch(2, kind == 1 ? u - 0.12f : kind == 2 ? u + 0.12f : u, v);
}

void hook(unsigned frame)
{
    const long freeAt = re4_trace_free_at();
    for (int i = 0; freeAt >= 0 && i < gTestCount; i++) {
        if (gTests[i].at >= 0 && (long) frame == freeAt + gTests[i].at) {
            const int w = gTests[i].want;
            re4_log("quick weapon: test %s at frame %u", w >= 1000 ? "touch" : "request", frame);
            if (w >= 1000) {
                touchGesture(w - 1000);
            } else {
                re4_core_quick_weapon(w, 0, 0, 0);  // (1.2.8) the app's way, as its mapped keys and 1..9 ask
            }
        }
    }
    const int want = __atomic_exchange_n(&gWant, 0, __ATOMIC_ACQ_REL);
    if (want) {
        serve(want);
    }
}

void ensureHook();

// PADRead's buttons (the game thread): the D-pad's left and right while the switch is on and the player plays (allowed:
// free, not aiming): taken from the game, a press a request. Anywhere else (menus, the memory card screens, events,
// aiming: its fine aim) they stay the game's. (1.2.8) Up and down alike with "Grenades: On D-pad up/down", the
// grenades' list (down the next, up the previous), also with "Swipe only" (the menu's choice for up and down).
unsigned short dpadFilter(unsigned short buttons)
{
    static unsigned short last;
    const unsigned short pad = buttons & 15;  // PAD_BUTTON_LEFT 1, RIGHT 2, DOWN 4, UP 8
    const unsigned short pressed = pad & ~last;
    last = pad;
    const char* why = "";
    const bool play = gOn && (!gNoDpad || gUpDown) && allowed(&why);
    const bool take = play && !gNoDpad, takeUpDown = play && gUpDown;
    // RE4_TRACE_QUICK_DPAD=1 (PC): a line for each press of left or right, whether the game got it or the switch took it
    static int trace = -1;
    if (trace < 0) {
        const char* v = getenv("RE4_TRACE_QUICK_DPAD");
        trace = v && *v == '1';
    }
    if (trace && (pressed & 3) && pG) {
        re4_log("quick weapon: D-pad %s at frame %u: %s (%s)", pressed & 1 ? "left" : "right", (unsigned) pG->Frame_cnt,
                take ? "taken: switch" : "to the game", take ? "in play" : !gOn ? "the switch is off" : gNoDpad ? "the switch leaves the D-pad (Swipe only)" : why);
    }
    if (trace && (pressed & 12) && pG) {
        re4_log("quick weapon: D-pad %s at frame %u: %s (%s)", pressed & 8 ? "up" : "down", (unsigned) pG->Frame_cnt,
                takeUpDown ? "taken: grenades" : "to the game", takeUpDown ? "in play" : !gOn ? "the switch is off"
                : !gUpDown ? "grenades not on up and down" : why);
    }
    unsigned short out = buttons;
    if (take) {
        if (pressed & 1) {
            gWant = -1;
        } else if (pressed & 2) {
            gWant = 1;
        }
        out &= (unsigned short) ~3;
    }
    if (takeUpDown) {
        if (pressed & 8) {
            gWant = -2;
        } else if (pressed & 4) {
            gWant = 2;
        }
        out &= (unsigned short) ~12;
    }
    return out;
}

void ensureHook()
{
    if (!__atomic_exchange_n(&gHooked, true, __ATOMIC_ACQ_REL)) {
        re4_add_frame_hook(hook);
        re4_pad_button_filter(dpadFilter);
    }
}

// The life gauge's corner of the picture the screen shows (u across the picture, v down the game's 448 rows): the
// right 30 % of the width, the lowest 38 % of the shown rows
bool onGauge(float u, float v)
{
    int top = 0, bottom = 448;
    re4_hud_corner_rows(&top, &bottom);
    const float vt = (float) top / 448.0f, vb = (float) bottom / 448.0f;
    return u >= 0.70f && u <= 1.0f && v <= vb && v >= vb - 0.38f * (vb - vt);
}

struct Init {
    Init()
    {
        const char* on = getenv("RE4_QUICK_WEAPON");
        if (on && *on) {
            gOn = atoi(on) != 0;
            const char* c = strchr(on, ',');
            gGrenades = c && atoi(c + 1) == 1;
            gUpDown = c && atoi(c + 1) == 2;
            // (1.2.1) a third value: the app's mode, 1 the D-pad only, 2 a finger on the life gauge only, 3 both (the default)
            const char* m = c ? strchr(c + 1, ',') : 0;
            const int mode = m ? atoi(m + 1) : 3;
            gNoDpad = !(mode & 1);
            gNoTouch = !(mode & 2);
            ensureHook();
            re4_log("quick weapon: %s%s%s (RE4_QUICK_WEAPON)", gOn ? "on" : "off", gGrenades ? ", grenades too"
                    : gUpDown ? ", the grenades on the D-pad's up and down" : "",
                    !gOn ? "" : gNoDpad ? ", Swipe only" : gNoTouch ? ", D-pad only" : "");
        }
        for (int k = 0; k < 2; k++) {
            const char* t = getenv(k ? "RE4_TEST_QUICK_TOUCH" : "RE4_TEST_QUICK_WEAPON");
            for (const char* s = t; s && *s && gTestCount < 16;) {
                Test x = {-1, 0};
                char* e;
                if (strncmp(s, "free+", 5) != 0) {
                    break;
                }
                x.at = strtol(s + 5, &e, 10);
                if (*e != ':') {
                    break;
                }
                e++;
                if (k) {
                    x.want = 1000 + (*e == 'l' ? 1 : *e == 'r' ? 2 : 0);
                } else if (*e == 'n') {
                    x.want = 100 + (int) strtol(e + 1, &e, 10);
                } else if (*e == 'g') {
                    x.want = (int) strtol(e + 1, &e, 10) >= 0 ? 2 : -2;
                } else {
                    x.want = (int) strtol(e, &e, 10) >= 0 ? 1 : -1;
                }
                gTests[gTestCount++] = x;
                const char* next = strchr(e, ';');
                s = next ? next + 1 : 0;
            }
        }
        if (gTestCount) {
            ensureHook();
        }
    }
} gInit;

}  // namespace

extern "C" {

// The app: how 0x40000000 | on | grenades << 1 (since 1.2.1 | 4 without the D-pad, | 8 without a finger on the life
// gauge: the menu's "D-pad only" / "Swipe only"; the mapped keys, 1..9 and the wheel whenever on; since 1.2.8 | 16 the
// grenades on the D-pad's up and down) the menu's switches; +1 / -1 the next / previous weapon; 100 + n the case's n-th
// (the keyboard's 1..9); (1.2.8) +2 / -2 the next / previous of the grenades' list; 0 asks only. The reply: the switches
// done so far (the app's label shows a new one), the last one's weapon name into `name` (`size` bytes) and info[0] its
// place, info[1] the count of its list (| 0x10000 for the grenades' list, 1.2.8); info[2] and info[3] where the life
// gauge lies for the label to its left (its left end across the picture x 10000, its lowest row of the game's 448 x 10;
// -1 without the app's layout). `info` holds 4. Any thread.
int re4_core_quick_weapon(int how, char* name, int size, int* info)
{
    // (1.2.8) The requests first: -1, the mapped "Previous weapon", has every bit set, bit 30 too, and until 1.2.7 it was
    // taken for the menu's switches (grenades on, neither the D-pad nor the gauge) and switched nothing (a player's
    // report, 05.12.2026: "prev weapon won't function no matter which button i map it to"); the switches are positive
    if (how == 1 || how == -1 || how == 2 || how == -2 || (how >= 101 && how <= 109)) {
        if (gOn) {
            ensureHook();
            gWant = how;
        }
    } else if (how > 0 && (how & 0x40000000)) {
        const int on = how & 1, grenades = (how >> 1) & 1, noDpad = (how >> 2) & 1, noTouch = (how >> 3) & 1;
        const int upDown = (how >> 4) & 1;
        if (on != gOn || grenades != gGrenades || noDpad != gNoDpad || noTouch != gNoTouch || upDown != gUpDown) {
            re4_log("quick weapon: %s%s%s (the menu)", on ? "on" : "off",
                    !on ? "" : noDpad && noTouch ? ", neither the D-pad nor the life gauge" : noDpad
                    ? ", a finger on the life gauge (Swipe only)" : noTouch ? ", the D-pad (D-pad only)"
                    : ", the D-pad and the life gauge", !on ? "" : upDown
                    ? ", the grenades on the D-pad's up and down" : grenades ? ", grenades too" : "");
        }
        gOn = on;
        gGrenades = grenades;
        gUpDown = upDown;
        gNoDpad = noDpad;
        gNoTouch = noTouch;
        if (on) {
            ensureHook();
        }
    }
    pthread_mutex_lock(&gLock);
    const unsigned serial = gSerial;
    if (name && size > 0) {
        strncpy(name, gName, (size_t) size - 1);
        name[size - 1] = 0;
    }
    if (info) {
        info[0] = gIndex;
        info[1] = gCount | (gList ? 0x10000 : 0);
    }
    pthread_mutex_unlock(&gLock);
    if (info) {
        re4_hud_gauge_box(&info[2], &info[3]);
    }
    return (int) serial;
}

// The mouse wheel outside the scope and the binoculars (runtime/wheel_zoom.cpp): a notch down the next weapon, up the
// previous; 1 when taken
int re4_quick_weapon_wheel(int notches)
{
    if (!gOn || notches == 0) {
        return 0;
    }
    gWant = notches < 0 ? 1 : -1;
    return 1;
}

// The app's finger beside the touch controls (runtime/menu_touch.cpp re4_core_touch's drag: phase 0 down, 1 moved, 2
// lifted, 3 cancelled; u across the picture, v down the game's rows, both 0..1): on the life gauge while the player
// plays, a tap the next weapon, a swipe to the left the next, to the right the previous. Any thread.
void re4_quick_weapon_touch(int phase, float u, float v)
{
    GLOBAL_WK* g = pG;
    if (!gOn || gNoTouch || !g || g->Rno0 != 3 || StaFlagChk(g, STA_SUB_SCRN)) {
        gFinger = 0;
        return;
    }
    if (phase == 0) {
        gFinger = onGauge(u, v);
        gDownU = gLastU = u;
        gDownV = gLastV = v;
        gDownMs = nowMs();
        return;
    }
    if (!gFinger) {
        return;
    }
    if (phase == 1) {
        gLastU = u;
        gLastV = v;
        return;
    }
    gFinger = 0;
    if (phase != 2) {
        return;
    }
    const float du = u - gDownU, dv = v - gDownV;
    const long long ms = nowMs() - gDownMs;
    int want = 0;
    if (du * du + dv * dv < 0.03f * 0.03f && ms <= 400) {
        want = 1;  // a tap
    } else if (ms <= 600 && (du > 0.06f || du < -0.06f) && (du > 0 ? du : -du) >= 2.0f * (dv > 0 ? dv : -dv)) {
        want = du < 0 ? 1 : -1;  // a swipe to the left: the next (as the sub screens' tabs)
    }
    if (want) {
        __atomic_store_n(&gTookMs, nowMs(), __ATOMIC_RELAXED);
        ensureHook();
        gWant = want;
    }
}

// The knife's swipe (runtime/knife_swipe.cpp): 1 when the swipe was one on the gauge just now (no slash)
int re4_quick_weapon_took_swipe(void)
{
    const long long took = __atomic_load_n(&gTookMs, __ATOMIC_RELAXED);
    return took && nowMs() - took < 300;
}

}  // extern "C"
