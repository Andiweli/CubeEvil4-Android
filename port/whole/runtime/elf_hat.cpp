// The enemies' Christmas hats (after 1.3.8, wish of the project owner, 22.12.2026: "kann man den gegnern auch kleine
// wichtelmützen aufsetzen?"), compiled with the game's flags into libre4_main. Same days and same way as Leon's hat
// (santa_hat.cpp): one more model info that commonModelTrans draws after the enemy's own ones (patch 0285), no object,
// nothing the game sees. The model and its texture are the port's own (elf_hat.inc, port/tools/elf_hat.py).
//
// Who wears one: the human Ganados (the modules 0x10..0x20 without the merchant, all with em10.cpp's work and skeleton)
// whose head is drawn. The game keeps the head and all that sits on it apart, so each is asked every frame: not under
// the chainsaw man's sack or a helmet (the head is not drawn then), not the kinds whose head is part of the body (the
// gatling man, the claw man), not the merchant's Ganado form; and the hat goes with the head when it bursts, and before
// the parasite comes out.
//
// The heads differ, so the hat is stretched over each head once (fit): the drawn vertices of the head and of all that sits
// on it, seen from the head's joint, give the top, the middle and the half widths where the brim sits. What lies close
// goes under the hat (a knitted cap, a cloth before the mouth); with a hood, a scarf or a hat with a brim, which stand
// off, and with a head the hat would have to be stretched too much for, there is none. The fits are kept by the models
// and forgotten with the room.
//
//   RE4_ELF_HAT_LOG=1 (the PC checks) a line per fitted head
#include "types.h"
#include "global.h"
#include "em.h"
#include "em10.h"
#include "model.h"
#include "re4_mem1_map.h"
#include "christmas_hat.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

extern "C" void re4_log(const char* fmt, ...);
extern "C" void PSMTXConcat(const Mtx, const Mtx, Mtx);
extern "C" u32 PSMTXInverse(const Mtx, Mtx);

namespace {

#include "elf_hat.inc"

const HatModel kHat = {
    "elf hat", RE4_MEM1_CHEAT_ADDR + 0x130000u, RE4_MEM1_CHEAT_ADDR + 0x140000u, kElfShift, kElfVtx,
    kElfPos, kElfNrm, kElfTex, kElfDl, sizeof(kElfPos), sizeof(kElfNrm), sizeof(kElfTex),
    kElfPart, 1, {{kElfTexW, kElfTexH, 14, kElfTexA, sizeof(kElfTexA)}, {0, 0, 0, 0, 0}}, 1};

const f32 kBrimBelowTop = 66.0f;  // mm: over the eyebrows and the ears
const f32 kCapUp = 5.0f;          // the knitted cap's place over the head's joint (em10SetAccesory)
const f32 kClose = 24.0f;         // mm: what stands off the head less than this goes under the hat

// The head and what sits on it. A cap is a model of its own that follows the head a little late: its place on the
// head's joint is the one em10SetAccesory gives it.
struct Piece {
    const cModelInfo* info;
    bool cap;
};
const int kPieces = 8;

struct Fit {
    int n;
    const cModelData* data[kPieces];
    bool worn;
    Vec at;     // the brim's middle, seen from the head's joint
    Vec scale;
};
const int kFits = 24;
Fit gFit[kFits];
int gFits;
int gRoom = -1;

f32 radiusAt(f32 y)
{
    const int n = (int) (sizeof(kElfRadius) / sizeof(kElfRadius[0]));
    for (int i = 1; i < n; i++) {
        if (y < kElfRadius[i][0]) {
            const f32 t = (y - kElfRadius[i - 1][0]) / (kElfRadius[i][0] - kElfRadius[i - 1][0]);
            return kElfRadius[i - 1][1] + (kElfRadius[i][1] - kElfRadius[i - 1][1]) * (t < 0.0f ? 0.0f : t);
        }
    }
    return kElfRadius[n - 1][1];
}

// A model's vertices as they are drawn now, seen from the head's joint
struct Shape {
    const s16* v;
    int stride, n;
    f32 unit;
    Mtx m;

    bool open(cModel* e, const Piece& piece)
    {
        const cModelInfo* info = piece.info;
        const cModelData* d = info->model_addr;
        const bool rigid = d->weight_palette_num <= 1 && d->weight_ext_num <= 0xFF && !(info->be_flag & 2) && d->nParts == 1;
        Mtx inv, a;

        v = rigid ? (const s16*) (const void*) d->vtxOrig : (const s16*) info->pPosBuf[pG->DblBufIdx];
        if (!VALID_PTR(v) || d->nVtx < 4) {
            return false;
        }
        stride = rigid ? 4 : 3;
        n = (int) d->nVtx;
        unit = 1.0f / (f32) (1 << d->shift);
        if (piece.cap) {
            if (!rigid) {
                return false;
            }
            for (int r = 0; r < 3; r++) {
                for (int c = 0; c < 4; c++) {
                    m[r][c] = r == c ? 1.0f : 0.0f;
                }
            }
            m[1][3] = kCapUp;
            return true;
        }
        if (PSMTXInverse(e->getPartsPtr(kHeadPart)->mat, inv) == 0) {
            return false;
        }
        PSMTXConcat(rigid ? e->getPartsPtr(d->pHead->partsNo)->mat : e->pList->mat, info->mat, a);
        PSMTXConcat(inv, a, m);
        return true;
    }

    Vec at(int i) const
    {
        const s16* s = v + i * stride;
        const f32 x = (f32) s[0] * unit, y = (f32) s[1] * unit, z = (f32) s[2] * unit;
        Vec r;
        r.x = m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3];
        r.y = m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3];
        r.z = m[2][0] * x + m[2][1] * y + m[2][2] * z + m[2][3];
        return r;
    }
};

struct Box {
    f32 x0, x1, z0, z1;
    void clear()
    {
        x0 = z0 = 1e9f;
        x1 = z1 = -1e9f;
    }
    void add(const Vec& p)
    {
        x0 = p.x < x0 ? p.x : x0;
        x1 = p.x > x1 ? p.x : x1;
        z0 = p.z < z0 ? p.z : z0;
        z1 = p.z > z1 ? p.z : z1;
    }
};

bool fit(Fit& f, cModel* e, const Piece* piece, int n)
{
    Shape shape[kPieces];
    f32 top[kPieces];

    for (int k = 0; k < n; k++) {
        if (!shape[k].open(e, piece[k])) {
            return false;
        }
        top[k] = -1e9f;
        for (int i = 0; i < shape[k].n; i++) {
            const Vec p = shape[k].at(i);
            top[k] = p.y > top[k] ? p.y : top[k];
        }
    }
    f.n = n;
    for (int k = 0; k < n; k++) {
        f.data[k] = piece[k].info->model_addr;
    }
    f32 high = top[0];
    bool standsOff = false;
    for (int k = 1; k < n; k++) {
        standsOff = standsOff || (!piece[k].cap && top[k] - top[0] > kClose);
        high = top[k] > high ? top[k] : high;
    }
    const f32 brim = high - kBrimBelowTop;
    Box all, head;
    for (int k = 0; k < n; k++) {
        Box b;
        b.clear();
        for (int i = 0; i < shape[k].n; i++) {
            const Vec p = shape[k].at(i);
            if (p.y > brim - 14.0f && p.y < brim + 24.0f) {
                b.add(p);
            }
        }
        if (k == 0) {
            all = head = b;
        } else if (b.x0 < b.x1) {
            standsOff = standsOff || (!piece[k].cap && (head.x0 - b.x0 > kClose || b.x1 - head.x1 > kClose ||
                                                        head.z0 - b.z0 > kClose || b.z1 - head.z1 > kClose));
            Vec lo = {b.x0, 0.0f, b.z0}, hi = {b.x1, 0.0f, b.z1};
            all.add(lo);
            all.add(hi);
        }
    }
    const f32 hx = (all.x1 - all.x0) * 0.5f, hz = (all.z1 - all.z0) * 0.5f;
    f.at.x = (all.x0 + all.x1) * 0.5f;
    f.at.y = brim;
    f.at.z = (all.z0 + all.z1) * 0.5f;
    f.worn = top[0] > 90.0f && top[0] < 320.0f && hx > 50.0f && hx < 135.0f && hz > 60.0f && hz < 160.0f &&
             __builtin_fabsf(f.at.x) < 30.0f && __builtin_fabsf(f.at.z) < 70.0f && !standsOff;
    // wide enough for all that is over the brim
    f32 grow = 1.0f, growAt = 0.0f;
    if (f.worn) {
        for (int k = 0; k < n; k++) {
            for (int i = 0; i < shape[k].n; i++) {
                const Vec p = shape[k].at(i);
                const f32 x = __builtin_fabsf(p.x - f.at.x) / hx, z = __builtin_fabsf(p.z - f.at.z) / hz;
                const f32 y = p.y - brim - kElfTilt * (p.z - f.at.z);
                if (y > 0.0f) {
                    const f32 g = powf(powf(x, kElfSquare) + powf(z, kElfSquare), 1.0f / kElfSquare) * 100.0f / radiusAt(y);
                    if (g > grow) {
                        grow = g;
                        growAt = y;
                    }
                }
            }
        }
    }
    grow = grow > 1.22f ? 1.22f : grow;
    f.scale.x = (hx + 2.0f) * grow / 100.0f;
    f.scale.z = (hz + 2.0f) * grow / 100.0f;
    f.scale.y = 1.0f;
    static const bool log = getenv("RE4_ELF_HAT_LOG") != 0;
    if (log) {
        re4_log("elf hat: id %02x type %d cap %d, %d models, head %08x (%d vertices): top %.0f (%+.0f), middle "
                "%.0f %.0f, half widths %.0f %.0f, grown %.2f at %.0f%s", e->id, ((cEm*) e)->type, EM10_WK((cEm*) e)->Cap_type,
                n, (unsigned) (uintptr_t) f.data[0], shape[0].n, top[0], high - top[0], f.at.x, f.at.z, hx, hz, grow,
                growAt, f.worn ? "" : ", no hat");
    }
    return true;
}

bool shown(const void* info)
{
    return VALID_PTR(info) && (((const cModelInfo*) info)->be_flag & 8) != 0 && VALID_PTR(((const cModelInfo*) info)->model_addr);
}

// The head of a Ganado who can wear one and what sits on it; returns the number, 0: none
int pieces(cModel* m, Piece* out)
{
    const uintptr_t a = (uintptr_t) m, first = (uintptr_t) EmMgr.pArray;

    if (first == 0 || a < first || a >= first + (uintptr_t) EmMgr.nArray * EmMgr.size) {
        return 0;
    }
    cEm* e = (cEm*) m;
    if (e->id < 0x10 || e->id > 0x20 || e->id == 0x18 || e->type == 6) {
        return 0;
    }
    const FREE_EM10* w = EM10_WK(e);
    if (!shown(w->pHead) || w->pHead->model_addr != w->mot[2] || shown(w->pSack)) {
        return 0;
    }
    if ((w->Be_flg & 0x80) != 0 || w->Parasite_on != 0 || w->pCore != 0 || w->pParasite != 0) {
        return 0;
    }
    int n = 0;
    memset(out, 0, sizeof(Piece) * kPieces);
    out[n++].info = w->pHead;
    if (w->pCap != 0) {
        // 3 and 4: the knitted cap; the others have a brim or are helmets
        if ((w->Cap_type != 3 && w->Cap_type != 4) || !VALID_PTR(w->pCap) || !shown(w->pCap->pModelInfo)) {
            return 0;
        }
        out[n].cap = true;
        out[n++].info = w->pCap->pModelInfo;
    }
    // [2] and [6] sit on the body, the others on the head (em10LostHead takes them away with it)
    const void* const on[] = {w->pHood, w->pWhood, w->pAccesory[0], w->pAccesory[1], w->pAccesory[3], w->pAccesory[4],
                              w->pAccesory[5]};
    for (const void* info : on) {
        if (shown(info)) {
            if (n == kPieces) {
                return 0;
            }
            out[n++].info = (const cModelInfo*) info;
        }
    }
    return n;
}

bool same(const Fit& f, const Piece* piece, int n)
{
    if (f.n != n) {
        return false;
    }
    for (int k = 0; k < n; k++) {
        if (f.data[k] != piece[k].info->model_addr) {
            return false;
        }
    }
    return true;
}

}  // namespace

cModelInfo* re4_elf_hat(cModel* m)
{
    Piece piece[kPieces];
    const int n = pieces(m, piece);

    if (n == 0) {
        return 0;
    }
    const int room = pG->stage_no << 8 | pG->room_no;
    if (room != gRoom) {
        gRoom = room;
        gFits = 0;
    }
    Fit* f = 0;
    for (int i = 0; i < gFits && f == 0; i++) {
        f = same(gFit[i], piece, n) ? &gFit[i] : 0;
    }
    if (f == 0) {
        if (gFits == kFits) {
            gFits = 0;
        }
        if (!fit(gFit[gFits], m, piece, n)) {
            return 0;
        }
        f = &gFit[gFits++];
    }
    if (!f->worn) {
        return 0;
    }
    cModelInfo* info = re4_hat_build(kHat);
    if (info == 0) {
        return 0;
    }
    // drawn at once, so the one info serves them all
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            info->mat[r][c] = 0.0f;
        }
    }
    info->mat[0][0] = f->scale.x;
    info->mat[1][1] = f->scale.y;
    info->mat[2][2] = f->scale.z;
    info->mat[0][3] = f->at.x;
    info->mat[1][3] = f->at.y;
    info->mat[2][3] = f->at.z;
    // it fades with the head
    info->blend_mode = piece[0].info->blend_mode;
    info->invisible_factor = piece[0].info->invisible_factor;
    info->colorWord = piece[0].info->colorWord;
    // the dissolving body (em10.cpp Die_Lost) is squashed at its joints under the dust: the green would shine through it
    if (m->r_no_0 == 3 && m->r_no_1 == 3) {
        const f32 k = (EM10_WK((cEm*) m)->Compress_y - 0.4f) / 0.6f;
        if (k <= 0.0f) {
            return 0;
        }
        info->invisible_factor *= k > 1.0f ? 1.0f : k;
    }
    return info;
}
