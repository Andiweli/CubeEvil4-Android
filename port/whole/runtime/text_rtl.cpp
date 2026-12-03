// Right-to-left text for a language pack written that way (the Arabic pack, 1.2.x; pack.properties
// "direction=rtl", overlay.tsv "R\t1", runtime/dvd.cpp re4_language_pack_rtl), with patch 0267 in mes.cpp.
//
// Such a pack stores every line in reading order with the letters already in their joined forms (the pack tool
// shapes them; numbers and Latin words come reversed, so they read left to right once drawn): the game's pen only
// has to go leftwards. A line of a page (WidthCk, the pre-pass of a message page) is right to left when the pack is
// on, the game plays a Western language and one of its glyphs is in the pack's Arabic cells (0xC0..0x13F: the Western
// font has 192, the pack's font rows follow them). Such a line starts at its right edge: centred and right-aligned
// lines where they are, the lines of a left-aligned box (the merchant, the files, item texts) against the widest one;
// a line of that page without such cells (an English line of the pack, under an Arabic item name) is drawn left to
// right and ends at the same edge. The glyphs appear one after another from the right as the game types them. A
// number (code 0A) reads left to right: the pen jumps to its left end, draws the digits as the game does and leaves
// at their left end. Pages without the pack's cells (every other language) are drawn as before. A message without a
// page start (item names) is measured before its first glyph; a new message forgets the slot's last page.
#include <stddef.h>

extern "C" int re4_language_pack_rtl(void);  // runtime/dvd.cpp

namespace {

struct Page {
    const void* msg = nullptr;  // the game's Message (the slots of MessageControl, the card screen's own)
    unsigned rtl = 0;           // its page's right-to-left lines (bit n: line n)
    int island = 0;             // a number being drawn left to right: its width (0 none)
    int fresh = 0;              // a new message (Message::init) not measured yet
    unsigned short shift[16] = {};  // per line: where it starts from the game's start (a right-to-left line: its right
                                    // edge; another line of that page: its left end)
    unsigned used = 0;
};

const int kPages = 48;
Page gPages[kPages];
unsigned gTick;

Page* find(const void* msg, bool make)
{
    Page* oldest = &gPages[0];
    for (Page& p : gPages) {
        if (p.msg == msg) {
            return &p;
        }
        if (p.used < oldest->used) {
            oldest = &p;
        }
    }
    if (!make) {
        return nullptr;
    }
    *oldest = Page();
    oldest->msg = msg;
    return oldest;
}

}  // namespace

extern "C" {

// Patch 0267 (WidthCk): glyph `cell` (code - 0x80) of the page is one of the right-to-left pack's cells
int re4_text_rtl_cell(int cell)
{
    return cell >= 0xC0 && cell < 0x140 && re4_language_pack_rtl();
}

// Patch 0267 (WidthCk, at its end): the right-to-left lines of the page of `msg` (bit n: line n; 0 none) and where its
// lines start
void re4_text_rtl_page(const void* msg, unsigned rtl, const unsigned short* shift)
{
    Page* p = find(msg, rtl != 0);
    if (!p) {
        return;
    }
    p->rtl = rtl;
    p->island = 0;
    p->fresh = 0;
    p->used = ++gTick;
    for (int i = 0; i < 16; i++) {
        p->shift[i] = rtl ? shift[i] : 0;
    }
}

// Patch 0267 (Message::init): a new message in the slot `msg`: no page of it measured yet (a slot is used again
// and again: what its last page was does not count)
void re4_text_rtl_reset(const void* msg)
{
    Page* p = find(msg, re4_language_pack_rtl() != 0);
    if (!p) {
        return;
    }
    p->rtl = 0;
    p->island = 0;
    p->fresh = 1;
    p->used = ++gTick;
}

// Patch 0267 (Message::move, its first step): a new message without a page start (code 00, which measures the page
// itself; item names have none) that holds the right-to-left pack's cells: 1, WidthCk measures it now
int re4_text_rtl_fresh(const void* msg, const unsigned short* mes)
{
    static const int kArgs[19] = {0, 0, 1, 0, 0, 1, 1, 0, 0, 1, 0, 1, 1, 1, 0, 1, 0, 1, 1};  // mes.cpp CommandArg
    Page* p = find(msg, false);
    if (!p || !p->fresh) {
        return 0;
    }
    p->fresh = 0;
    if (!mes || mes[0] == 0) {
        return 0;
    }
    for (int i = 0; i < 4096;) {
        unsigned w = mes[i];
        if (w < 19) {
            if (w == 1) {
                break;
            }
            i += 1 + kArgs[w];
            continue;
        }
        if (w >= 0x80 && re4_text_rtl_cell(int(w - 0x80))) {
            return 1;
        }
        i++;
    }
    return 0;
}

// Patch 0267 (QueSet, move, code0a): line `line` of the page of `msg` is right to left (and no number is being drawn
// left to right)
int re4_text_rtl_line(const void* msg, int line)
{
    Page* p = find(msg, false);
    return p && line >= 0 && line < 16 && (p->rtl >> line & 1) && !p->island;
}

// Patch 0267 (code00, code03, move): where line `line` starts from the game's start
int re4_text_rtl_shift(const void* msg, int line)
{
    Page* p = find(msg, false);
    return p && p->rtl && line >= 0 && line < 16 ? p->shift[line] : 0;
}

// Patch 0267 (code0a): a number of `width` begins (left to right inside the right-to-left page; returns 1 when it
// does) or, with width 0, ends (returns its width)
int re4_text_rtl_number(const void* msg, int width)
{
    Page* p = find(msg, false);
    if (!p || !p->rtl) {
        return 0;
    }
    if (width > 0) {
        if (p->island) {
            return 0;
        }
        p->island = width;
        return 1;
    }
    int w = p->island;
    p->island = 0;
    return w;
}

}  // extern "C"
