// The achievements' state without the game (1.3.0, runtime/achievements_state.h): the counters' goals, the list the
// overlay shows (in order, each once), the file's text both ways, what a damaged or foreign file gives, and which cheats
// pause them.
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
        check(!s.unlock(0, 1) && !s.unlock(21, 1), "ids outside 1..20");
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
                   "\"kills\":42,\"heads\":0,\"knife\":0,\"suplex\":0,\"treasures\":0,\"spent\":123456,\"medals\":0},"
                   "\"paused\":1}",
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
        check(r.unlocked(kCleanCut) && r.unlockedCount() == 1, "ids outside 1..20 and times of 0 dropped");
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
