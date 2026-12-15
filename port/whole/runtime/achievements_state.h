// Own achievements (1.3.0; the project owner's decision of 11.12.2026: 20 own achievements with an overlay and a list in
// the app menu, the rules of the proposal; the cheats' rule of the same day below; 1.3.2, the decision of 12.12.2026:
// ten more, 50 enemies with each of ten weapons, 30 in all; 15.12.2026: "Steady Hands" (13) out, "Limited Healing" (31)
// in its place, still 30; OUYA only, 16.12.2026: "Couch Potato" (32), 2 hours of the game's play time, so the OUYA
// has 30 too (it never shows "Seeing Red", 20); the main app has no 32): what is unlocked (with the time),
// what is still to be shown, the counters and which cheats pause them, without the game. runtime/achievements.cpp
// feeds it the game's events and keeps it in the app's files (achievements.json in the data folder, never inside a
// save); tests/achievements_test.cpp checks it on the PC. The app reads the same text (CoreBridge.achievementsState, PlayerBackup) and shows the names and texts itself.
//
// The file (format 1), one line:
//   {"format":1,"unlocked":[[id,seconds],...],"pending":[id,...],"counters":{"kills":n,"heads":n,"knife":n,
//    "suplex":n,"treasures":n,"spent":n,"medals":n,"w_handgun":n,"w_punisher":n,"w_red9":n,"w_blacktail":n,
//    "w_matilda":n,"w_killer7":n,"w_handcannon":n,"w_shotgun":n,"w_rifle":n,"w_tmp":n}}
// `seconds` the unlock's time since 1970 (UTC), `pending` the unlocked ones the overlay has not shown yet, in order.
// Unknown keys are left out, a missing one is 0 (a file of 1.3.0/1.3.1 reads with the weapons' counters at 0); ids
// outside 1..32, the retired 13 (an old "Steady Hands": ignored, never shown, gone at the next write) and repeated
// ones are dropped.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace re4achv {

// kCount: how many the core knows (1..32 without 13; the OUYA app shows 30 of them, without 20); kMaxId: the highest
// number (13 is retired, 31 took its place; 32 the OUYA's own)
enum { kCount = 31, kMaxId = 32, kMaxPending = 32 };

enum Id {
    kOutOfTheWoods = 1, kHerTurnNow, kIslandHopper, kMissionAccomplished, kBiggerBoat, kGiantSlayer, kPestControl,
    kOldComrade, kHuntingSeason, kBetweenTheEyes, kCleanCut, kRingTime,
    kRetiredSteadyHands,  // 13: "Steady Hands" (80 % hits in a chapter), out since 15.12.2026; never unlocked again
    kSurvivorsPride, kFeelingBlue, kMagpie, kBigSpender, kFairgroundAce, kPuppyLove, kSeeingRed,
    // 1.3.2: 50 enemies with one weapon (its own counter)
    kStandardIssue, kStraightThrough, kRedCarpet, kBlackBelt, kThreesACrowd, kLuckySeven, kBigBang, kPointBlank,
    kLongShot, kSprayAndPray,
    // 15.12.2026, in Steady Hands' place: the story with at most 2 healing items a chapter (heal* below)
    kLimitedHealing,
    // OUYA only (16.12.2026): the game's play time of one game (GetGameTime) at 2 hours, kCouchSeconds
    kCouchPotato
};
enum { kCouchSeconds = 2 * 60 * 60 };

// An achievement that exists (1..32 without the retired 13)
inline bool known(int id) { return id >= 1 && id <= kMaxId && id != kRetiredSteadyHands; }

enum Counter {
    kKills, kHeads, kKnife, kSuplex, kTreasures, kSpent, kMedals,
    kWHandgun, kWPunisher, kWRed9, kWBlacktail, kWMatilda, kWKiller7, kWHandcannon, kWShotgun, kWRifle, kWTmp,
    kCounters
};

static const char* const kCounterNames[kCounters] = {"kills", "heads", "knife", "suplex", "treasures", "spent", "medals",
    "w_handgun", "w_punisher", "w_red9", "w_blacktail", "w_matilda", "w_killer7", "w_handcannon", "w_shotgun", "w_rifle",
    "w_tmp"};

// The achievements a counter unlocks and their goals (the app shows "n / goal" under them)
struct Goal {
    Counter counter;
    int id;
    uint32_t goal;
};
static const Goal kGoals[] = {
    {kKills, kHuntingSeason, 100}, {kHeads, kBetweenTheEyes, 50}, {kKnife, kCleanCut, 25}, {kSuplex, kRingTime, 10},
    {kTreasures, kMagpie, 30},     {kSpent, kBigSpender, 500000}, {kMedals, kFeelingBlue, 15},
    {kWHandgun, kStandardIssue, 50}, {kWPunisher, kStraightThrough, 50}, {kWRed9, kRedCarpet, 50},
    {kWBlacktail, kBlackBelt, 50},   {kWMatilda, kThreesACrowd, 50},     {kWKiller7, kLuckySeven, 50},
    {kWHandcannon, kBigBang, 50},    {kWShotgun, kPointBlank, 50},       {kWRifle, kLongShot, 50},
    {kWTmp, kSprayAndPray, 50},
};

// The weapon a kill counts for (1.3.2), -1: none. `kind` the enemy's last hit (cDmgInfo m_Wep, the game's weapon
// number), `mark` its fourth byte (patch 0280: 0x80 | the weapon when Leon's own gun made that hit, 0 otherwise). Both
// must agree: Luis's Red9 kind 3 in r11c carries no mark, and a later hit of another kind replaces the mark. The ten
// weapons of the project owner (12.12.2026), each only for itself: their variants share the number (Punisher 0x21/0x22
// and the medallions' free one 0x40: 1; Killer7 0x2A/0x2B: 6; the TMP with its stock: 0xB; the rifle with its scope: 9;
// item.cpp wep_info). Not: the knife 0x10 (the owner: "Das Messer nimm nicht dazu"), the Broken Butterfly 5, the
// Striker 8, the semi-auto rifle 0xA, the Chicago Typewriter 0xC, the Riot gun 0x21, the rocket 0xD, the mine 0xE,
// the grenades.
inline int weaponCounter(int kind, int mark)
{
    if (!(mark & 0x80) || (mark & 0x7F) != kind) return -1;
    switch (kind) {
    case 0x02: return kWHandgun;
    case 0x01: return kWPunisher;
    case 0x03: return kWRed9;
    case 0x04: return kWBlacktail;
    case 0x11: return kWMatilda;
    case 0x06: return kWKiller7;
    case 0x0F: return kWHandcannon;
    case 0x07: return kWShotgun;
    case 0x09: return kWRifle;
    case 0x0B: return kWTmp;
    }
    return -1;
}

// The cheats that pause the achievements (the project owner, 11.12.2026: those of the cheat page's sections PLAYER,
// WEAPONS and GENERAL & INVENTORY; ENEMIES & ENVIRONMENT and everything under it never do; then "Steady Aim soll auch
// sperren, sorry mein Fehler": no exception in PLAYER any more). runtime/cheats.cpp's switches: 1 infinite health,
// 2 infinite ammo, 4 one-hit kill, 8 automatic QTEs, 512 invisibility, bit 31 Steady aim, and the story's stand-in
// player character (7 << 5; its own section, kept: Leon's story counts played as Leon). Not: 256 the costumes (a look
// only), 1024 random items with its seed (bits 11..30). "Stack items" (its step, 0: Standard) and the merchant's
// "All weapons" / "All tune-ups" (bits 1, 2) come on their own. The weapons' and the case's one-time buttons mark the
// game instead (runtime/cheats.cpp re4CheatPerform). Random enemies, More enemies, the health bars, Bloody mode and
// HUNK's neck break are no cheat switches of these and never pause them. Unsigned: bit 31 is the int's sign.
static const uint32_t kBlockingCheatBits = 1u | 2u | 4u | 8u | 512u | (7u << 5) | 0x80000000u;

inline bool cheatsBlock(int cheatBits, int stackItems, int merchantAll)
{
    return ((uint32_t) cheatBits & kBlockingCheatBits) != 0 || stackItems != 0 || merchantAll != 0;
}

// "Limited Healing" (the project owner, 15.12.2026: "Complete the game using no more than 2 healing items per
// chapter"). Its state is one byte of the game's save block (runtime/achievements.cpp: GLOBAL_WK pad_82ED[2], the
// alignment byte after the achievements' mark in [0] and [1]), so it goes with the game: a continue or a retry takes
// it back with the case, a load takes the save's, a new game (and a new round) starts it at 0.
//   bits 0-1  the healing items used in this chapter (stops at 3)
//   0x20      a chapter ended with a blocking cheat seen (or the save marked): this game cannot earn it
//   0x40      counted from the first chapter on (set while no chapter has ended: a new game, a new round, a save in
//             1-1); a save of an older version past 1-1 never had its chapters counted
//   0x80      a chapter with more than 2: this game cannot earn it
enum : uint8_t { kHealCount = 0x03, kHealCheat = 0x20, kHealTracked = 0x40, kHealOver = 0x80 };
enum { kHealLimit = 2 };

// The items cItemMgr::use heals with (item.cpp; patch 0282 reports every item used): the First Aid Spray 0x05, the
// Green Herb 0x06, the eggs 0x08/0x09/0x0A, the mixes with green G+G 0x12, G+G+G 0x13, G+R 0x14, G+R+Y 0x15, G+Y 0x16,
// the Black Bass 0x95 and 0x97 (L). Not: combining, the red and the yellow herb alone (not usable), keys, grenades.
inline bool healingItem(int id)
{
    switch (id) {
    case 0x05: case 0x06: case 0x08: case 0x09: case 0x0A: case 0x12: case 0x13: case 0x14: case 0x15: case 0x16:
    case 0x95: case 0x97:
        return true;
    }
    return false;
}

// One healing item used (Leon's or Ashley's life, from the case or when picked up)
inline uint8_t healUsed(uint8_t b)
{
    const int n = (b & kHealCount) < 3 ? (b & kHealCount) + 1 : 3;
    b = (uint8_t) ((b & ~kHealCount) | n);
    return n > kHealLimit ? (uint8_t) (b | kHealOver) : b;
}

// A chapter's end (SceChapterEnd): the next one starts at 0; `clean`: no blocking cheat seen in it, not marked
inline uint8_t healChapterEnd(uint8_t b, bool clean)
{
    b = (uint8_t) (b & ~kHealCount);
    return clean ? b : (uint8_t) (b | kHealCheat);
}

// The game started or loaded (gameInit): `chaptersEnded` GLOBAL_WK chapter (0 in 1-1)
inline uint8_t healGameStart(uint8_t b, int chaptersEnded)
{
    return chaptersEnded == 0 ? (uint8_t) (b | kHealTracked) : b;
}

// At the story's end: earned
inline bool healEarned(uint8_t b) { return (b & (kHealTracked | kHealOver | kHealCheat)) == kHealTracked; }

struct State {
    int64_t when[kMaxId + 1] = {};  // the unlock's time (seconds since 1970), 0: locked
    uint32_t counter[kCounters] = {};
    int pending[kMaxPending] = {};
    int pendingCount = 0;

    bool unlocked(int id) const { return known(id) && when[id] != 0; }
    int unlockedCount() const
    {
        int n = 0;
        for (int id = 1; id <= kMaxId; id++) n += unlocked(id) ? 1 : 0;
        return n;
    }

    // Unlocks `id` at `now` (seconds; at least 1): true when it was locked. The overlay shows it later (pending).
    bool unlock(int id, int64_t now)
    {
        if (!known(id) || when[id] != 0) return false;
        when[id] = now > 0 ? now : 1;
        if (pendingCount < kMaxPending) pending[pendingCount++] = id;
        return true;
    }

    // The counters' goals reached: unlocks them (the ids into `out`, at most kCount). Returns how many.
    int checkGoals(int64_t now, int* out = nullptr)
    {
        int n = 0;
        for (const Goal& g : kGoals) {
            if (counter[g.counter] >= g.goal && unlock(g.id, now)) {
                if (out) out[n] = g.id;
                n++;
            }
        }
        return n;
    }

    // Adds `n` to a counter (it stops at 4 000 000 000) and unlocks what it reaches
    int add(Counter c, uint32_t n, int64_t now, int* out = nullptr)
    {
        const uint64_t v = (uint64_t) counter[c] + n;
        counter[c] = v > 4000000000u ? 4000000000u : (uint32_t) v;
        return checkGoals(now, out);
    }

    // A counter that keeps its best value (the blue medallions shot in one save)
    int best(Counter c, uint32_t v, int64_t now, int* out = nullptr)
    {
        if (v > counter[c]) counter[c] = v;
        return checkGoals(now, out);
    }

    // The next one for the overlay (0: none)
    int take()
    {
        if (pendingCount <= 0) return 0;
        const int id = pending[0];
        memmove(pending, pending + 1, sizeof(int) * (size_t) (pendingCount - 1));
        pendingCount--;
        return id;
    }

    void clear() { *this = State(); }
};

// The file's text into `out` (`size` bytes, always closed with a 0 when size > 0); `extra` (",\"key\":value...") goes in
// before the closing brace (the app's state: paused, marked). Returns the text's whole length, as snprintf: at `size`
// or more it was cut. No std::string: the game's flags (runtime/achievements.cpp) do not take the C++ library's strings.
// (C++11: the game's flags, gnu++11)
struct Writer {
    char* out;
    size_t size, n;
    template <typename... T>
    void operator()(const char* fmt, T... v)
    {
        const int k = snprintf(n < size ? out + n : nullptr, n < size ? size - n : 0, fmt, v...);
        if (k > 0) n += (size_t) k;
    }
};

inline int toJson(const State& s, char* out, size_t size, const char* extra = "")
{
    Writer put = {out, size, 0};
    put("%s", "{\"format\":1,\"unlocked\":[");
    bool first = true;
    for (int id = 1; id <= kMaxId; id++) {
        if (!known(id) || !s.when[id]) continue;
        put("%s[%d,%lld]", first ? "" : ",", id, (long long) s.when[id]);
        first = false;
    }
    put("%s", "],\"pending\":[");
    for (int k = 0; k < s.pendingCount; k++) put("%s%d", k ? "," : "", s.pending[k]);
    put("%s", "],\"counters\":{");
    for (int c = 0; c < kCounters; c++) put("%s\"%s\":%u", c ? "," : "", kCounterNames[c], (unsigned) s.counter[c]);
    put("}%s}", extra ? extra : "");
    if (size > 0 && put.n >= size) out[size - 1] = 0;
    return (int) put.n;
}

namespace detail {

inline const char* ws(const char* p, const char* end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

// a whole number (no sign but '-', no fraction): false when there is none
inline bool number(const char*& p, const char* end, long long* out)
{
    p = ws(p, end);
    bool neg = false;
    if (p < end && *p == '-') {
        neg = true;
        p++;
    }
    if (p >= end || *p < '0' || *p > '9') return false;
    long long v = 0;
    while (p < end && *p >= '0' && *p <= '9') {
        if (v < 100000000000000LL) v = v * 10 + (*p - '0');
        p++;
    }
    *out = neg ? -v : v;
    return true;
}

inline bool expect(const char*& p, const char* end, char c)
{
    p = ws(p, end);
    if (p < end && *p == c) {
        p++;
        return true;
    }
    return false;
}

// where the value of "key" starts (after its colon), 0 when it is not there
inline const char* valueOf(const char* text, const char* end, const char* key)
{
    const size_t k = strlen(key);
    for (const char* f = text; f + k + 2 <= end; f++) {
        if (f[0] != '"' || memcmp(f + 1, key, k) != 0 || f[k + 1] != '"') continue;
        const char* q = f + k + 2;
        if (expect(q, end, ':')) return q;
    }
    return nullptr;
}

}  // namespace detail

// Reads the file's text into `s` (cleared first). False when it is not this format (s stays empty then).
inline bool fromJson(const char* text, size_t size, State* s)
{
    using namespace detail;
    s->clear();
    const char* end = text + size;
    const char* p = valueOf(text, end, "format");
    long long v = 0;
    if (!p || !number(p, end, &v) || v != 1) return false;
    if ((p = valueOf(text, end, "unlocked")) && expect(p, end, '[')) {
        while (!expect(p, end, ']')) {
            long long id = 0, when = 0;
            if (!expect(p, end, '[') || !number(p, end, &id) || !expect(p, end, ',') || !number(p, end, &when) ||
                !expect(p, end, ']')) {
                s->clear();
                return false;
            }
            if (known((int) id) && when > 0) s->when[id] = when;
            expect(p, end, ',');
        }
    }
    if ((p = valueOf(text, end, "pending")) && expect(p, end, '[')) {
        while (!expect(p, end, ']')) {
            long long id = 0;
            if (!number(p, end, &id)) {
                s->clear();
                return false;
            }
            bool seen = false;
            for (int k = 0; k < s->pendingCount; k++) seen = seen || s->pending[k] == id;
            if (known((int) id) && s->when[id] && !seen && s->pendingCount < kMaxPending) {
                s->pending[s->pendingCount++] = (int) id;
            }
            expect(p, end, ',');
        }
    }
    const char* counters = valueOf(text, end, "counters");
    if (counters) {
        const char* close = (const char*) memchr(counters, '}', (size_t) (end - counters));
        const char* cend = close ? close : end;
        for (int c = 0; c < kCounters; c++) {
            const char* q = valueOf(counters, cend, kCounterNames[c]);
            if (q && number(q, cend, &v) && v >= 0) s->counter[c] = v > 4000000000LL ? 4000000000u : (uint32_t) v;
        }
    }
    return true;
}

}  // namespace re4achv
