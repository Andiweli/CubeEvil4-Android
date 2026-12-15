// The achievements' state without the game (1.3.0, runtime/achievements_state.h): the counters' goals, the list the
// overlay shows (in order, each once), the file's text both ways, what a damaged or foreign file gives, and which cheats
// pause them; 1.3.2: the ten weapons' achievements (which hit counts for which weapon, patch 0280's mark), a file of
// 1.3.0/1.3.1 read; (OUYA, 16.12.2026) "Couch Potato" (32), the core knows 31; 15.12.2026: "Steady Hands" (13) retired,
// "Limited Healing" (31): the healing items, the save's byte
// through chapters, continues, loads and cheats.
// port/tools/whole_build.sh runs it with the host tests.
#include "achievements_state.h"

#include <stdio.h>
#include <string.h>

#include <string>

using namespace re4achv;

static int gFailed, gChecks;

static void check(bool ok, const char* what)
{
    gChecks++;
    if (!ok) {
        gFailed++;
        printf("achievements-test: FAILED: %s\n", what);
    }
}

int main()
{
    // a counter reaches its goal once
    {
        State s;
        int ids[kCount];
        check(s.add(kKills, 99, 1000, ids) == 0 && !s.unlocked(kHuntingSeason), "99 kills unlock nothing");
        check(s.add(kKills, 1, 1001, ids) == 1 && ids[0] == kHuntingSeason, "the 100th kill unlocks Hunting Season");
        check(s.when[kHuntingSeason] == 1001, "with its time");
        check(s.add(kKills, 5, 1002, ids) == 0 && s.when[kHuntingSeason] == 1001, "later kills keep the first time");
        check(s.add(kSpent, 499999, 1003) == 0 && s.add(kSpent, 1, 1004) == 1, "500 000 pesetas spent");
        check(s.best(kMedals, 14, 1005) == 0 && s.best(kMedals, 3, 1006) == 0 && s.counter[kMedals] == 14,
              "the medallions keep their best count");
        check(s.best(kMedals, 15, 1007) == 1 && s.unlocked(kFeelingBlue), "15 medallions");
        check(s.add(kTreasures, 4000000000u, 1008) == 1 && s.add(kTreasures, 4000000000u, 1009) == 0 &&
                  s.counter[kTreasures] == 4000000000u, "a counter stops at 4 000 000 000");
    }
    // the overlay's list: in order, each once
    {
        State s;
        check(s.unlock(kBiggerBoat, 10) && s.unlock(kOutOfTheWoods, 11) && !s.unlock(kBiggerBoat, 12),
              "an unlocked one does not unlock again");
        check(!s.unlock(0, 1) && !s.unlock(33, 1), "ids outside 1..32");
        check(!s.unlock(kRetiredSteadyHands, 1) && !s.unlocked(13) && kRetiredSteadyHands == 13 && !known(13),
              "the retired 13 never unlocks");
        check(s.pendingCount == 2 && s.take() == kBiggerBoat && s.take() == kOutOfTheWoods && s.take() == 0,
              "two at once are shown one after the other");
        check(s.unlockedCount() == 2, "taken off the list, still unlocked");
        check(s.unlock(kHerTurnNow, 0) && s.when[kHerTurnNow] == 1, "a time of 0 is kept as 1 (unlocked)");
    }
    // the file both ways
    {
        State s;
        s.unlock(kMagpie, 1765400000);
        s.unlock(kSeeingRed, 1765400100);
        s.take();
        s.counter[kKills] = 42;
        s.counter[kSpent] = 123456;
        char buf[1024];
        const int len = toJson(s, buf, sizeof(buf), ",\"paused\":1");
        const std::string t(buf);
        check(len == (int) t.size(), "the length");
        char small[20];
        check(toJson(s, small, sizeof(small)) == len - 11 && strlen(small) == sizeof(small) - 1, "cut, closed, length");
        check(t == "{\"format\":1,\"unlocked\":[[16,1765400000],[20,1765400100]],\"pending\":[20],\"counters\":{"
                   "\"kills\":42,\"heads\":0,\"knife\":0,\"suplex\":0,\"treasures\":0,\"spent\":123456,\"medals\":0,"
                   "\"w_handgun\":0,\"w_punisher\":0,\"w_red9\":0,\"w_blacktail\":0,\"w_matilda\":0,\"w_killer7\":0,"
                   "\"w_handcannon\":0,\"w_shotgun\":0,\"w_rifle\":0,\"w_tmp\":0},\"paused\":1}",
              "the file's text");
        State r;
        check(fromJson(t.data(), t.size(), &r), "read back");
        check(r.when[kMagpie] == 1765400000 && r.when[kSeeingRed] == 1765400100 && r.unlockedCount() == 2,
              "the unlocked with their times");
        check(r.pendingCount == 1 && r.pending[0] == kSeeingRed, "the list to show");
        check(r.counter[kKills] == 42 && r.counter[kSpent] == 123456 && r.counter[kMedals] == 0, "the counters");
    }
    // other files
    {
        State r;
        const char* spaced = " { \"counters\" : { \"knife\" : 7 } , \"format\" : 1 ,\n \"unlocked\" : [ [ 11 , 5 ] ,"
                             " [ 99 , 5 ], [ 3 , 0 ] ] , \"pending\" : [ 11 , 11 , 4 ] , \"other\" : \"x\" } ";
        check(fromJson(spaced, strlen(spaced), &r), "spaces, another order, unknown keys");
        check(r.unlocked(kCleanCut) && r.unlockedCount() == 1, "ids outside 1..30 and times of 0 dropped");
        check(r.pendingCount == 1 && r.pending[0] == kCleanCut, "repeated and locked ones left off the list");
        check(r.counter[kKnife] == 7, "a counter");
        const char* other = "{\"format\":2,\"unlocked\":[[1,5]]}";
        const char* cut = "{\"format\":1,\"unlocked\":[[1,5]";
        check(!fromJson(other, strlen(other), &r) && r.unlockedCount() == 0, "another format");
        check(!fromJson(cut, strlen(cut), &r) && r.unlockedCount() == 0, "a cut file");
        check(!fromJson("", 0, &r) && !fromJson("garbage", 7, &r), "not this file at all");
        const char* big = "{\"format\":1,\"counters\":{\"kills\":99999999999999999}}";
        check(fromJson(big, strlen(big), &r) && r.counter[kKills] == 4000000000u, "a huge counter");
    }
    // the weapons (1.3.2, the project owner's ten, 12.12.2026): the hit's kind with patch 0280's mark
    {
        const int kinds[10] = {0x02, 0x01, 0x03, 0x04, 0x11, 0x06, 0x0F, 0x07, 0x09, 0x0B};
        const Counter counters[10] = {kWHandgun, kWPunisher, kWRed9, kWBlacktail, kWMatilda, kWKiller7, kWHandcannon,
                                      kWShotgun, kWRifle, kWTmp};
        const int ids[10] = {kStandardIssue, kStraightThrough, kRedCarpet, kBlackBelt, kThreesACrowd, kLuckySeven,
                             kBigBang, kPointBlank, kLongShot, kSprayAndPray};
        bool all = true;
        for (int k = 0; k < 10; k++) all = all && weaponCounter(kinds[k], 0x80 | kinds[k]) == counters[k];
        check(all, "Leon's own hit with each of the ten counts for its weapon");
        all = true;
        for (int k = 0; k < 10; k++) all = all && weaponCounter(kinds[k], 0) == -1;
        check(all, "the same kinds without the mark (Luis's Red9, kind 3, in r11c) count for none");
        check(weaponCounter(0x10, 0x83) == -1 && weaponCounter(0x03, 0x90) == -1 && weaponCounter(0x07, 0x89) == -1,
              "a mark of another weapon (a later hit's kind) counts for none");
        check(weaponCounter(0x10, 0x90) == -1, "the knife is not one of them");
        check(weaponCounter(0x08, 0x88) == -1 && weaponCounter(0x21, 0xA1) == -1, "the Striker and the Riot gun are not the "
              "shotgun");
        check(weaponCounter(0x0A, 0x8A) == -1 && weaponCounter(0x0C, 0x8C) == -1 && weaponCounter(0x05, 0x85) == -1,
              "the semi-auto rifle, the Chicago Typewriter and the Broken Butterfly are none");
        check(weaponCounter(0x0D, 0x8D) == -1 && weaponCounter(0x0E, 0x8E) == -1 && weaponCounter(0x13, 0x93) == -1,
              "the rocket, the mine, a grenade are none");
        State s;
        int got[kCount];
        all = true;
        for (int k = 0; k < 10; k++) {
            all = all && s.add(counters[k], 49, 2000 + k, got) == 0 && !s.unlocked(ids[k]);
            all = all && s.add(counters[k], 1, 3000 + k, got) == 1 && got[0] == ids[k] && s.when[ids[k]] == 3000 + k;
        }
        check(all, "the 50th kill with a weapon unlocks its own, the 49th nothing");
        check(s.unlockedCount() == 10 && !s.unlocked(kHuntingSeason) && s.counter[kKills] == 0,
              "the weapons' counters unlock only their own");
        check(s.unlocked(kBigBang) && kBigBang == 27 && kStandardIssue == 21 && kSprayAndPray == 30, "the numbers 21..30");
        // a full file still fits the core's buffer (runtime/achievements.cpp save: 4096)
        State f;
        for (int id = 1; id <= kMaxId; id++) f.unlock(id, 1797100000 + id);
        for (int c = 0; c < kCounters; c++) f.counter[c] = 4000000000u;
        char buf[4096];
        const int len = toJson(f, buf, sizeof(buf), ",\"paused\":0,\"marked\":0");
        check(len > 0 && len < 2000 && f.pendingCount == kCount && f.unlockedCount() == kCount,
              "31 unlocked (1..32 without 13), 31 to show, every counter full: fits");
        State r;
        check(fromJson(buf, (size_t) len, &r) && r.unlockedCount() == kCount && r.counter[kWTmp] == 4000000000u &&
                  r.pendingCount == kCount && r.pending[29] == kLimitedHealing && r.pending[12] == kSurvivorsPride &&
                  r.pending[30] == kCouchPotato,
              "and reads back");
        // a file of 1.3.0/1.3.1: no weapons' counters, read with them at 0; one of 1.3.2 keeps 21..30
        const char* old = "{\"format\":1,\"unlocked\":[[9,5]],\"pending\":[],\"counters\":{\"kills\":120,\"heads\":3,"
                          "\"knife\":1,\"suplex\":0,\"treasures\":0,\"spent\":0,\"medals\":2}}";
        check(fromJson(old, strlen(old), &r) && r.unlocked(kHuntingSeason) && r.counter[kKills] == 120 &&
                  r.counter[kWHandgun] == 0 && r.counter[kWTmp] == 0,
              "a file of 1.3.1 reads, the weapons at 0");
        const char* now = "{\"format\":1,\"unlocked\":[[27,5],[21,6]],\"pending\":[27],\"counters\":{\"w_red9\":3,"
                          "\"w_handcannon\":50,\"kills\":2}}";
        check(fromJson(now, strlen(now), &r) && r.unlocked(kBigBang) && r.unlocked(kStandardIssue) &&
                  r.pendingCount == 1 && r.counter[kWRed9] == 3 && r.counter[kWHandcannon] == 50 && r.counter[kKills] == 2,
              "a file of 1.3.2");
    }
    // 15.12.2026: "Steady Hands" retired. An old file's unlock of 13 (and 13 waiting to be shown) is dropped when read
    // and gone when written; 31 reads and writes; the count stays 30
    {
        const char* old = "{\"format\":1,\"unlocked\":[[13,5],[14,6],[31,7]],\"pending\":[13,31],\"counters\":{\"kills\":1}}";
        State r;
        check(fromJson(old, strlen(old), &r) && !r.unlocked(13) && r.when[13] == 0 && r.unlocked(kSurvivorsPride) &&
                  r.unlocked(kLimitedHealing) && r.unlockedCount() == 2,
              "an old unlock of 13 is ignored, 31 kept");
        check(r.pendingCount == 1 && r.pending[0] == kLimitedHealing, "13 never waits to be shown");
        char buf[4096];
        toJson(r, buf, sizeof(buf));
        check(strstr(buf, "[13,") == nullptr && strstr(buf, "[31,7]") != nullptr && strstr(buf, "\"pending\":[31]"),
              "written without 13");
        check(kLimitedHealing == 31 && kCouchPotato == 32 && kCount == 31 && kMaxId == 32,
              "31 in 13's place, (OUYA) 32 \"Couch Potato\", 31 known to the core");
        check(kCouchSeconds == 7200, "\"Couch Potato\" at 2 hours");
        const char* ouya = "{\"format\":1,\"unlocked\":[[32,9]],\"pending\":[32],\"counters\":{}}";
        State c;
        check(fromJson(ouya, strlen(ouya), &c) && c.unlocked(kCouchPotato) && c.pendingCount == 1 &&
                  c.take() == kCouchPotato,
              "32 reads and waits to be shown");
    }
    // "Limited Healing": the healing items (cItemMgr::use's: the spray, the green herb and its mixes, the eggs, the fish)
    {
        const int heal[] = {0x05, 0x06, 0x08, 0x09, 0x0A, 0x12, 0x13, 0x14, 0x15, 0x16, 0x95, 0x97};
        bool all = true;
        for (int id : heal) all = all && healingItem(id);
        check(all, "the spray, the green herb, the five mixes with green, the three eggs, the two fish");
        // the red herb 0x19, the yellow 0x1C (not usable alone), the grenades 0x01/0x02/0x0E, a key 0x3B, ammo 0x04,
        // a treasure 0x60, the Handcannon's ammo 0x1A, item 0
        const int not_[] = {0x19, 0x1C, 0x01, 0x02, 0x0E, 0x3B, 0x04, 0x60, 0x1A, 0x00, 0x96, 0x07};
        all = true;
        for (int id : not_) all = all && !healingItem(id);
        check(all, "red and yellow herb alone, grenades, keys, ammo, treasures are not");
    }
    // the save's byte through a game
    {
        uint8_t b = 0;  // a new game: the block is cleared
        b = healGameStart(b, 0);
        check(b == kHealTracked && healEarned(b), "a new game in 1-1: counted from the start, nothing used");
        b = healUsed(b);
        b = healUsed(b);
        check((b & kHealCount) == 2 && healEarned(b), "two in a chapter: still possible");
        const uint8_t continuePoint = b;  // the game's continue save (room entry) keeps the byte with the case
        b = healUsed(b);
        check((b & kHealCount) == 3 && (b & kHealOver) && !healEarned(b), "a 3rd in the chapter loses it");
        b = continuePoint;  // death and continue (GameContinue reloads the save block)
        check(healEarned(b) && (b & kHealCount) == 2, "a continue takes the 3rd back with the case");
        b = healChapterEnd(b, true);
        check(b == kHealTracked && healEarned(b), "the chapter's end: the next starts at 0");
        b = healUsed(healUsed(b));
        b = healChapterEnd(b, true);
        b = healUsed(healUsed(healUsed(healUsed(b))));
        check((b & kHealCount) == 3 && !healEarned(b), "4 in a chapter: lost, the count stops at 3");
        b = healChapterEnd(b, true);
        check((b & kHealOver) && !healEarned(b) && (b & kHealCount) == 0, "lost for good, also in later chapters");
        b = healGameStart(b, 5);
        check(!healEarned(b), "a load of that save: still lost");
    }
    {
        uint8_t b = healGameStart(0, 0);
        b = healChapterEnd(healUsed(b), false);
        check((b & kHealCheat) && !healEarned(b), "a chapter with a blocking cheat loses it");
        check(!healEarned(healGameStart(0, 3)), "a save of an older version past 1-1 (byte 0): not counted, never earned");
        check(healEarned(healGameStart(0, 0)), "a save of an older version in 1-1: counted from there");
        check(healEarned(healGameStart(kHealTracked | 1, 7)), "a save of this version later on keeps its count");
        check(healUsed(kHealTracked | 3) == (kHealTracked | kHealOver | 3), "the count stops at 3");
    }
    // which cheats pause them (the project owner, 11.12.2026): PLAYER (Steady aim too: "Steady Aim soll auch sperren"),
    // WEAPONS, GENERAL & INVENTORY do, the costumes not, ENEMIES & ENVIRONMENT and below never (runtime/cheats.cpp's
    // switch bits; Steady aim is bit 31, the int's sign)
    {
        const int health = 1, ammo = 2, oneHit = 4, autoQte = 8, extras = 16, costume = 256, invisible = 512,
                  randomItems = 1024, seed = 0x12345 << 11, seedMax = 0xFFFFF << 11, steady = (int) 0x80000000u,
                  standIn = 2 << 5;
        check(!cheatsBlock(0, 0, 0), "no cheat");
        check(cheatsBlock(health, 0, 0) && cheatsBlock(ammo, 0, 0) && cheatsBlock(oneHit, 0, 0) &&
                  cheatsBlock(invisible, 0, 0), "PLAYER: health, ammo, one-hit kill, invisibility pause");
        check(cheatsBlock(steady, 0, 0) && cheatsBlock(steady | costume, 0, 0), "PLAYER: Steady aim pauses (bit 31)");
        check(!cheatsBlock(costume, 0, 0), "PLAYER: the costumes do not");
        check(cheatsBlock(autoQte, 0, 0), "GENERAL & INVENTORY: automatic QTEs pause");
        check(cheatsBlock(0, 250, 0) && cheatsBlock(0, 999, 0), "GENERAL & INVENTORY: Stack items pauses");
        check(cheatsBlock(0, 0, 1) && cheatsBlock(0, 0, 2) && cheatsBlock(0, 0, 3), "the merchant's All weapons / tune-ups");
        check(!cheatsBlock(randomItems, 0, 0) && !cheatsBlock(randomItems | seed, 0, 0) &&
                  !cheatsBlock(randomItems | seedMax, 0, 0),
              "ENEMIES & ENVIRONMENT: random items (with any seed: bits 11..30, never 31) do not");
        check(!cheatsBlock(extras, 0, 0), "bit 16 (the extra games are a button) does not");
        check(cheatsBlock(standIn, 0, 0), "a stand-in player character pauses (Leon's story played as Leon)");
        check(cheatsBlock(randomItems | seed | costume | health, 0, 0), "one pausing among allowed ones");
        check(cheatsBlock(randomItems | seedMax | costume | steady, 0, 0), "Steady aim among allowed ones");
        check(!cheatsBlock(randomItems | seedMax | costume | extras, 0, 0), "only allowed ones");
    }
    printf("achievements-test: %d checks, %d failed\n", gChecks, gFailed);
    return gFailed ? 1 : 0;
}
