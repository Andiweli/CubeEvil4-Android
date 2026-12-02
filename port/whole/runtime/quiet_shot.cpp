// The silencer made quiet (1.2.4, the project owner, 02.12.2026: "Schalldämpfer bitte so einbauen, dass nur Gegner und
// Vögel in unmittelbarer Nähe den Schuss hören"; our own addition, not a bug of the prototype; patch 0273). Compiled
// with the game's flags into libre4_main.
//
// The game's hearing: a shot of the player's weapon sets STA_PL_FIRE (the weapons' moveFire, after the enemies moved;
// cPlayer::move clears it the next frame, after the enemies heard it), and every enemy that listens checks it in its
// own move with its own distance (the Ganados: 25 m by the route to Leon; the crows 10 m; the dogs, chickens, fish,
// the insects, the regenerators, the helicopter; the room script of r204). A bullet hitting the scenery sets
// STA_SE_BURST at the hit (PlWepHitCheck2), heard within 25 m of it. The prototype gives the silencer nothing for
// that: the Punisher (wep01) and the Blacktail (wep04) set the flag with or without it, the handgun's object
// (wep/objRuger.cpp, also Wesker's) plays its silenced sound 0x18 and sets no flag at all, so nobody heard it, not
// even right beside Leon.
//
// Now a shot with a silencer on the weapon (weapon 1, 2 or 4 of type 1: 0x22, 0x24, 0x28; the TMP's types 1..3 are its
// stock and variants, it takes no silencer) sets neither flag. It is noted with the frame and Leon's place (re4_quiet_shot), its hit on the scenery with the hit
// (re4_quiet_shot_impact), and the next frame, while each enemy moves (emMove, re4_quiet_shot_listen), STA_PL_FIRE
// is on for exactly those listening enemies within kHearRange of Leon or of the hit, and off again after them: they
// react as the game lets them react to a shot, with their own distances on top; everyone farther away does not hear
// it. Only for the enemies that listen to the flag (kind 1); none of them sets it in its own move (the truck em3b, the
// barrels, mines and the enemies' bombs, which make their own noise, are other works), so turning it off after them
// takes nothing away. The two whose scripts wait for the player's fire, not for a sound (the lake monster em2f's death
// scene, Krauser em39's taunt when Leon has not fired for a while) hear it as before (kind 2). r204's alarm counts the
// shot when one of the room's enemies is near it (re4_quiet_shot_heard_room); being seen and the room's timer stay its
// other ways. Unsilenced shots, explosions, grenades, the whistle and the call to Ashley are as before.
//
// RE4_QUIET_SHOT_OFF=1: everything as until 1.2.4 (the PC comparison).
#include "types.h"
#include "global.h"
#include "em.h"
#include "player.h"

#include <math.h>
#include <stdlib.h>

extern GLOBAL_WK* pG;
extern cPlayer* pPL;
extern cEmMgr EmMgr;

extern "C" void re4_log(const char* fmt, ...);

namespace {

// 4 m (1 unit = 1 mm: Leon walks about 52 units a frame, 1.5 m a second): within this a silenced shot is heard
const f32 kHearRange = 4000.0f;
// the log names the listening enemies out to this distance (the Ganados hear a loud shot within 25 m)
const f32 kLogRange = 30000.0f;

bool off()
{
    static const bool o = getenv("RE4_QUIET_SHOT_OFF") && *getenv("RE4_QUIET_SHOT_OFF") == '1';
    return o;
}

// the frame of the last quiet shot and of its hit on the scenery (pG->Frame_cnt; heard the frame after, as the flags)
u32 gShotFrame = 0xFFFFFFFFu, gImpactFrame = 0xFFFFFFFFu;
Vec gShotAt, gImpactAt;
bool gRaised;    // listen turned STA_PL_FIRE on for the enemy that moves now
unsigned gLines;  // the log's lines (at most kLines)
const unsigned kLines = 200;

// The player's weapon has a silencer on it: the handguns 1 (Punisher 0x22), 2 (handgun 0x24, Wesker's too) and 4
// (Blacktail 0x28) of type 1 (item.cpp wep_info; combination_info puts 0x3F on 0x21, 0x23 and 0x27 only)
bool silenced()
{
    if (!pG) {
        return false;
    }
    const int no = pG->weapon_no;
    return (no == 1 || no == 2 || no == 4) && pG->weapon_type == 1;
}

bool fresh(u32 frame)
{
    return frame != 0xFFFFFFFFu && pG && pG->Frame_cnt == frame + 1;
}

// 1 the enemy listens to the player's fire within its own distance (silenced: only within kHearRange), 2 its script
// waits for the fire itself (as before), 0 it does not listen to the flag at all
int kind(int id)
{
    if (id >= 0x10 && id <= 0x20) {
        return 1;  // the Ganados (em10 and its sixteen modules)
    }
    switch (id) {
    case 0x21:  // the village dog
    case 0x22:  // the dog
    case 0x23:  // the crow
    case 0x27:  // the lake fish
    case 0x28:  // the chicken
    case 0x2D:  // the camouflaged insect
    case 0x36:  // the regenerating enemy
    case 0x3A:  // the helicopter
    case 0x3C:  // the enemy that grabs and kicks
        return 1;
    case 0x2F:  // the lake monster's death scene
    case 0x39:  // Krauser's taunt
        return 2;
    default:
        return 0;
    }
}

f32 dist(const Vec& a, const Vec& b)
{
    const f32 x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return sqrtf(x * x + y * y + z * z);
}

// how far `at` is from the quiet shot of the last frame: from Leon's place or from the hit, the nearer
f32 away(const Vec& at)
{
    f32 d = 1e30f;
    if (fresh(gShotFrame)) {
        d = dist(at, gShotAt);
    }
    if (fresh(gImpactFrame)) {
        const f32 i = dist(at, gImpactAt);
        d = i < d ? i : d;
    }
    return d;
}

void line(const char* what, const cEm* em, f32 d)
{
    if (gLines < kLines) {
        gLines++;
        re4_log("quiet shot: %s em 0x%02x/%u at %.1f m (frame %u, range %.0f m)", what, (unsigned) em->id,
                (unsigned) em->emset_no, (double) (d / 1000.0f), (unsigned) pG->Frame_cnt,
                (double) (kHearRange / 1000.0f));
    }
}

}  // namespace

extern "C" {

// Patch 0273, the handguns' moveFire where the game sets STA_PL_FIRE (wep01's objFn57, wep04's cObjXd9) and the
// silenced branch of wep/objRuger.cpp (the handgun in wep02, Wesker's wep43, Ada's wep38): 1 when the shot was quiet (noted here; the caller sets no flag), 0 when
// the caller makes its noise as before.
int re4_quiet_shot(void)
{
    if (off() || !silenced() || !pPL) {
        return 0;
    }
    gShotFrame = pG->Frame_cnt;
    gShotAt = pPL->pos;
    if (gLines < kLines) {
        gLines++;
        re4_log("quiet shot: weapon %u type %u at (%.0f %.0f %.0f), frame %u, r%03x", (unsigned) pG->weapon_no,
                (unsigned) pG->weapon_type, (double) gShotAt.x, (double) gShotAt.y, (double) gShotAt.z,
                (unsigned) gShotFrame, (unsigned) pG->room_id);
    }
    return 1;
}

// Patch 0273, PlWepHitCheck2's hit on the scenery (STA_SE_BURST at the hit): 1 when it was the player's silenced shot
// (noted here as a second place it is heard from; the caller sets no flag), 0 for every other shot and blast.
int re4_quiet_shot_impact(const void* player, int weaponNo, const Vec* hit)
{
    if (off() || !player || !hit || !pG || weaponNo != pG->weapon_no || !silenced()) {
        return 0;
    }
    gImpactFrame = pG->Frame_cnt;
    gImpactAt = *hit;
    return 1;
}

// Patch 0273, emMove around the enemy's move(): `before` 1 turns STA_PL_FIRE on for a listening enemy that hears the
// last frame's quiet shot, 0 (after its move) turns it off again.
void re4_quiet_shot_listen(cEm* em, int before)
{
    if (!before) {
        if (gRaised) {
            gRaised = false;
            StaFlagOff(pG, STA_PL_FIRE);
        }
        return;
    }
    if (!em || !pG || (!fresh(gShotFrame) && !fresh(gImpactFrame)) || StaFlagChk(pG, STA_PL_FIRE)) {
        return;  // no quiet shot, or a loud noise as well: everyone hears that as before
    }
    const int k = kind(em->id);
    if (!k) {
        return;
    }
    const f32 d = away(em->pos);
    const bool hears = k == 2 || d < kHearRange;
    if (d < kLogRange || k == 2) {
        line(hears ? (k == 2 ? "heard (its script) by" : "heard by") : "not heard by", em, d);
    }
    if (hears) {
        StaFlagOn(pG, STA_PL_FIRE);
        gRaised = true;
    }
}

// Patch 0273, r204's alarm (the Ganados run to the door): the last frame's quiet shot counts when one of the room's
// listening enemies is within kHearRange of it
int re4_quiet_shot_heard_room(void)
{
    if (!pG || (!fresh(gShotFrame) && !fresh(gImpactFrame))) {
        return 0;
    }
    for (u32 i = 0; i < EmMgr.getArrayNum(); i++) {
        cEm* e = EmMgr.fastAt(i);
        if (!e->isAlive() || kind(e->id) != 1) {
            continue;
        }
        const f32 d = away(e->pos);
        if (d < kHearRange) {
            line("heard (the room's alarm) by", e, d);
            return 1;
        }
    }
    if (gLines < kLines) {
        gLines++;
        re4_log("quiet shot: the room's alarm did not hear it (no enemy within %.0f m, frame %u)",
                (double) (kHearRange / 1000.0f), (unsigned) pG->Frame_cnt);
    }
    return 0;
}

}  // extern "C"
