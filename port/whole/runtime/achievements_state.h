// Own achievements (1.3.0; the project owner's decision of 11.12.2026: 20 own achievements with an overlay and a list in
// the app menu, the rules of the proposal; the cheats' rule of the same day below; 1.3.2, the decision of 12.12.2026:
// ten more, 50 enemies with each of ten weapons, 30 in all): what is unlocked (with the time),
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
// outside 1..30 and repeated ones are dropped.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace re4achv {

enum { kCount = 30, kMaxPending = 32 };

enum Id {
    kOutOfTheWoods = 1, kHerTurnNow, kIslandHopper, kMissionAccomplished, kBiggerBoat, kGiantSlayer, kPestControl,
    kOldComrade, kHuntingSeason, kBetweenTheEyes, kCleanCut, kRingTime, kSteadyHands, kSurvivorsPride, kFeelingBlue,
    kMagpie, kBigSpender, kFairgroundAce, kPuppyLove, kSeeingRed,
    // 1.3.2: 50 enemies with one weapon (its own counter)
    kStandardIssue, kStraightThrough, kRedCarpet, kBlackBelt, kThreesACrowd, kLuckySeven, kBigBang, kPointBlank,
    kLongShot, kSprayAndPray
};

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

struct State {
    int64_t when[kCount + 1] = {};  // the unlock's time (seconds since 1970), 0: locked
    uint32_t counter[kCounters] = {};
    int pending[kMaxPending] = {};
    int pendingCount = 0;

    bool unlocked(int id) const { return id >= 1 && id <= kCount && when[id] != 0; }
    int unlockedCount() const
    {
        int n = 0;
        for (int id = 1; id <= kCount; id++) n += unlocked(id) ? 1 : 0;
        return n;
    }

    // Unlocks `id` at `now` (seconds; at least 1): true when it was locked. The overlay shows it later (pending).
    bool unlock(int id, int64_t now)
    {
        if (id < 1 || id > kCount || when[id] != 0) return false;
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
    for (int id = 1; id <= kCount; id++) {
        if (!s.when[id]) continue;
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
            if (id >= 1 && id <= kCount && when > 0) s->when[id] = when;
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
            if (id >= 1 && id <= kCount && s->when[id] && !seen && s->pendingCount < kMaxPending) {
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
