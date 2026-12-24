// The cheat "Drops stay" (1.3.9, a player's wish through the project owner, 24.12.2026: "a cheat so that items from
// enemies never disappear"; patch 0287, sce_at.cpp). In the game an item an enemy drops (or a crate, a barrel) lies for
// 61 half seconds and is gone, also at once when the player leaves the room; only pesetas, treasures and keys (item
// types 7 and 5) get a record of the save (pG->item_save, 256 of them) and lie there until they are taken.
// With the switch on
//  - a drop gets such a record as well (re4_keep_drop_record), in the story and in Assignment Ada: it lies there after
//    leaving the room and after loading the save too, as pesetas do. At most kRoomRecords of them in one room, and only
//    while kFreeRecords records are left, so that the game's own (keys!) never go short;
//  - every other drop (The Mercenaries, beyond those numbers, an item on a trolley: its place is the trolley's) stays as
//    long as the player is in the room: its time runs to the last four seconds and stands there (re4_keep_drop), also
//    that of the items lying there when the switch goes on. When it goes off they have those four seconds;
//  - an item of the room's own data that comes free with its enemy's death stays as every item of the room does
//    (re4_keep_drops).
// So that the room never runs out of objects, effects or trigger areas (each item takes some of all three), the oldest
// drops whose time stands go as in the game while less than the reserve is left or more than kHeld lie there; no drop
// ever has less time than in the game. (The game leaves one hidden object behind for every item gone or taken, until the
// room is left: after a hundred or so in one room the reserve stays short and the drops go in the game's time again.)
// RE4_KEEP_DROPS=1 (PC): the switch on from the start.
#include "types.h"
#include "global.h"
#include "esp.h"
#include "espgen.h"
#include "item.h"
#include "model.h"
#include "obj.h"
#include "sce_at.h"

#include <atomic>
#include <stdlib.h>

extern "C" void re4_log(const char* fmt, ...);
extern GLOBAL_WK* pG;

namespace {
const int kFreeRecords = 112;  // of 256: left for the game's own lasting items
const int kRoomRecords = 24;   // lasting drops of the cheat in one room
const int kHeld = 40;          // drops whose time stands, in one room
const u32 kFreeWorks = 16;     // objects, models, model parts left free (or an eighth of the room's)
const int kFreeAreas = 48;     // of the room's 256 area numbers
const u8 kHold = 8;            // half seconds left where a drop's time stands (the game fades it out from 6 on)
const int kGoingAtOnce = 3;    // that many are on their way while the room is short: more would be too many afterwards

std::atomic<int> gOn(-1);
unsigned gLines;

bool on()
{
    int v = gOn.load(std::memory_order_relaxed);
    if (v < 0) {
        const char* t = getenv("RE4_KEEP_DROPS");
        v = t && *t == '1' ? 1 : 0;
        int expected = -1;
        gOn.compare_exchange_strong(expected, v);
        v = gOn.load(std::memory_order_relaxed);
    }
    return v > 0;
}

// the shooting range's prizes and The Mercenaries keep to the game's time or to the room
bool lastingGame()
{
    return !SysFlagChk(pG, SYS_OMAKE_ETC_GAME) && (s8) pG->shooting_mode == 0;
}

template <class M>
bool worksLeft(M& m)
{
    u32 used = 0;
    for (u32 i = 0; i < m.getArrayNum(); i++) {
        used += m.fastAt(i)->isEmpty() ? 0 : 1;
    }
    const u32 all = m.getArrayNum(), want = all / 8 > kFreeWorks ? all / 8 : kFreeWorks;
    return all - used >= want;
}

// the room can hold another item: objects, models and their parts, effect sprites (a third) and area numbers
bool roomLeft()
{
    if (!worksLeft(ObjMgr) || !worksLeft(ModInfoMgr) || !worksLeft(PartsMgr)) {
        return false;
    }
    if (!g_pEspSys || g_pEspSys->nEsp - g_pEspSys->ActiveEspNum < g_pEspSys->nEsp / 3) {
        return false;
    }
    int areas = 0;
    SCE_AT_DATA* w = sceAtSetOtStart();
    while ((w = sceAtGetOtAddr(w)) != 0) {
        areas++;
    }
    return areas <= 256 - kFreeAreas;
}

bool timed(SCE_AT_DATA* w)
{
    const SCE_AT_DATA_ITEM& it = ((SCE_AT_ITEM*) w)->item;
    return (w->be_flg & 1) && w->id == SCEAT_ID_ITEM && (it.ctrl_flag & 0x20) && it.disappear_timer != 0;
}
}  // namespace

extern "C" {

// Patch 0287 (sceAtItemFindCheck): 1 while the time of the drop `at` stands, which it does with kHold left. The areas'
// list has the newest first (AddPrim), so the ones after kHeld and, while the room is short, the last one are the oldest.
int re4_keep_drop(void* at)
{
    SCE_AT_ITEM* mine = (SCE_AT_ITEM*) at;
    if (!on() || !pG || (s8) pG->shooting_mode != 0 || mine->item.disappear_timer != kHold) {
        return 0;
    }
    if (pG->Frame_cnt % 30 != 0) {
        return 1;  // the game counts at these frames only
    }
    int newer = 0, older = 0, going = 0;
    bool seen = false;
    SCE_AT_DATA* w = sceAtSetOtStart();
    while ((w = sceAtGetOtAddr(w)) != 0) {
        if (w == (SCE_AT_DATA*) at) {
            seen = true;
        } else if (timed(w)) {
            if (((SCE_AT_ITEM*) w)->item.disappear_timer < kHold) {
                going++;
            } else {
                seen ? older++ : newer++;
            }
        }
    }
    if (newer < kHeld && (older > 0 || going >= kGoingAtOnce || roomLeft())) {
        return 1;
    }
    if (gLines < 60) {
        gLines++;
        re4_log("cheat: drops stay: the oldest one goes (item 0x%02x, r%03x, %d others lie there)",
                (unsigned) mine->item.item_id, (unsigned) pG->room_id, newer + older + going);
    }
    return 0;
}

// Patch 0287 (SceAtCreateItemAt): 1 when the drop `id` gets a record of the save, as pesetas have; `parent` the object
// it lies on (a trolley: no record, its place is not the room's)
int re4_keep_drop_record(int id, void* parent)
{
    if (!on() || !pG || parent || !lastingGame()) {
        return 0;
    }
    int left = 0, here = 0;
    for (int i = 0; i < 256; i++) {
        const ITEM_SAVE_WORK& r = pG->item_save[i];
        if (r.room_no == 0) {
            left++;
        } else if (r.room_no == pG->room_id && r.item_type == 0 && !sceAtCheckSaveItem(r.item_id)) {
            here++;
        }
    }
    if (left <= kFreeRecords || here >= kRoomRecords || !roomLeft()) {
        return 0;
    }
    if (gLines < 60) {
        gLines++;
        re4_log("cheat: drops stay: item 0x%02x in r%03x kept as pesetas are (%d there, %d records left)",
                (unsigned) id, (unsigned) pG->room_id, here + 1, left - 1);
    }
    return 1;
}

// Patch 0287 (sceAtLink_check): an item of the room's data that comes free with its enemy's death has no time then
int re4_keep_drops(void)
{
    return on() && pG && lastingGame() ? 1 : 0;
}

// The app's switch (runtime/aim_options.cpp, bit 18 of the options' word). Any thread.
void re4_keep_drops_set(int v)
{
    v = v ? 1 : 0;
    if (gOn.exchange(v) != v) {
        re4_log("cheat: drops stay %s", v ? "on" : "off");
    }
}

}  // extern "C"
