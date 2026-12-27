// The shooting gallery's rounds as the final game has them (patch 0288, src/st2/r22c.cpp; a user's report of 26.12.2026:
// "many figures appear one on top of another" once more than three caps are owned).
//
// The port runs the prototype's code, and the prototype's rounds (which target rises when and where) are not the final
// game's: all eight differ, and the second round of level A is unfinished (22 of 25 records used, 14 of them at the same
// time, up to four on one spot). Every retail disc (US, EU, JP and the Korean one) carries the finished rounds in its
// own Rel/st2_4.rel, section 6, at the same places. The game has that file in memory while the room runs (the port
// takes only its header and runs its own library instead, os_link.cpp), so the round is read from there: nothing of the
// disc is in the port.
//
// Layout: the records of a round lie one after the other in front of the round's table {number of records, end time,
// pointers}. The pointers are relocations (0 in the file), so the records are walked: {time, type >= 0x80} or {time, type,
// x, y, z, instructions...} up to the instruction 1 (end). Everything is checked (number and end time at the known place,
// the walk ends exactly at the table); when anything differs (the debug disc, an unknown one) nothing is taken.
// RE4_TEST_GALLERY=LR (PC): the round R (1, 2) of level L (1..4) whatever the game asks for.
#include "re4_runtime.h"

#include <stdlib.h>

namespace {

const int kSection = 6;

struct Round {
    unsigned table;  // offset of the table in the section
    int records;
    int end;
};

// level A round 1, 2, level B ...
const Round kRounds[8] = {
    {0x04AC, 26, 4800}, {0x0A70, 29, 6000}, {0x12AC, 31, 7500}, {0x1968, 27, 7500},
    {0x2208, 28, 7500}, {0x2B04, 31, 8400}, {0x36D8, 48, 7500}, {0x42E8, 64, 7500},
};

int word(const unsigned char* p)
{
    return (int) ((unsigned) p[0] << 24 | (unsigned) p[1] << 16 | (unsigned) p[2] << 8 | (unsigned) p[3]);
}

// The words of the record at `p` (at most `left` of them), 0 when it is none.
int recordWords(const unsigned char* p, int left)
{
    if (left < 2) {
        return 0;
    }
    const int type = word(p + 4);
    if (type >= 0x80) {
        return type <= 0xFF ? 2 : 0;
    }
    if (type < 0) {
        return 0;
    }
    int n = 5;
    while (n < left) {
        switch (word(p + 4 * n)) {
        case 0: n += 1; break;
        case 1: return n + 1;
        case 2: n += 2; break;
        case 3: n += 5; break;
        default: return 0;
        }
    }
    return 0;
}

}  // namespace

extern "C" {

// Reads round `state` (1, 2) of level `level` (1..4) from the section `data` of `size` bytes: table[0] = the number of
// records, table[1] = the end time (as the room's own tables hold them), then the records in `words`. The type numbers
// are the prototype's (its bonus target is 6, the final game's 5). Returns the number of records, 0 for none.
int re4_gallery_round(const void* data, unsigned size, int level, int state, int** table, int maxTable, int* words,
                      int maxWords)
{
    const unsigned char* d = (const unsigned char*) data;
    const int no = ((level >= 1 && level <= 4 ? level : 1) - 1) * 2 + (state == 2 ? 1 : 0);
    const Round& r = kRounds[no];
    if (!d || size < r.table + 8 || word(d + r.table) != r.records || word(d + r.table + 4) != r.end ||
        maxTable < r.records + 2) {
        return 0;
    }
    unsigned at = no ? kRounds[no - 1].table + 8 + 4 * (unsigned) kRounds[no - 1].records : 0;
    int used = 0, last = 0;
    for (int i = 0; i < r.records; i++) {
        const int n = recordWords(d + at, (int) (r.table - at) / 4);
        if (n == 0 || used + n > maxWords || word(d + at) < last) {
            return 0;
        }
        for (int k = 0; k < n; k++) {
            words[used + k] = word(d + at + 4 * (unsigned) k);
        }
        last = words[used];
        if (words[used + 1] == 5) {
            words[used + 1] = 6;
        }
        table[2 + i] = words + used;
        used += n;
        at += 4 * (unsigned) n;
        if (at > r.table) {
            return 0;
        }
    }
    if (at != r.table) {
        return 0;
    }
    table[0] = (int*) (long) r.records;
    table[1] = (int*) (long) r.end;
    return r.records;
}

// The same from the st2_4.rel in memory (room r22c, patch 0288).
int re4_gallery_script(int level, int state, int** table, int maxTable, int* words, int maxWords)
{
    const char* test = getenv("RE4_TEST_GALLERY");
    if (test && test[0] >= '1' && test[0] <= '4' && (test[1] == '1' || test[1] == '2')) {
        level = test[0] - '0';
        state = test[1] - '0';
    }
    unsigned size = 0;
    const void* data = re4_module_section("st2_4", kSection, &size);
    const int n = data ? re4_gallery_round(data, size, level, state, table, maxTable, words, maxWords) : 0;
    re4_log("shooting gallery: level %d round %d: %s, %d records", level, state,
            n ? "the disc's own" : "the prototype's (no finished rounds on this disc)", n);
    return n;
}

}  // extern "C"
