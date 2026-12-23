// The Christmas snow (1.3.8, wish of the project owner, 22.12.2026: "und durchgehend im freien schnee fallen lassen?",
// 23.12.2026: "rieselnder Schnee im Freien"), one of the Christmas effects: comes and goes with the hats (potato.cpp
// bit 7, ChristmasEffects.java). Compiled with the game's flags into libre4_main. Only calmly falling flakes; the
// ground, the enemies and the player do not notice them.
//
// Where it snows: in the rooms of kRooms (looked at one by one), and there only under the open sky. The game does not
// mark that, so the room's own scenery answers it: every triangle of the static models goes into a map from above, the
// highest thing over each half metre, without the sky's dome (roof() says what counts). A flake is drawn only above
// that height: it falls onto roofs, trees and the ground, never through them, and in a house, a cave or under a bridge
// there is none. The map is made in slices of kSlice while the game runs (no stutter), then the snow fades in.
//
// The flakes are no objects: each is a number whose place follows from the time (its start, its fall, its sway), wrapped
// into a box around the camera; it stands in the world, not on the screen. They fade towards the box's sides (so nothing
// pops), near the camera (nothing large before the eyes) and just above what they fall on. The game's random numbers are
// not used: with the snow or without it the game plays the same.
//
// Drawn as one entry of the ordering table 0x12 (the game's own weather filter's table, filter06.cpp), with the depth
// test, in groups of kGroup flakes with always the same number of vertices: the app's 60 FPS then finds each group again
// and moves its flakes halfway.
//
// In the rooms where it rains the snow falls instead of the rain (potato.cpp re4_esp_skip leaves the rain's sprites
// out); its sound and the lightning stay. Not in the scope and the binoculars (they would magnify the flakes), and less
// with Potato mode: "Weather effects" off none, effects less half, none a quarter.
//
//   RE4_SNOW=0 / 1   (PC checks) without / with the snow, whatever the Christmas switch says; 2: in every room
//   RE4_SNOW_LOG=1   a line for each room's map; 2 also its large models
#include "types.h"
#include "global.h"
#include "player.h"
#include "model.h"
#include "obj.h"
#include "atari.h"
#include "light.h"
#include "camera.h"
#include "gx.h"
#include "trans_ot.h"
#include "scroll.h"
#include "main_sub.h"
#include "re4_mem1_map.h"

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern "C" void re4_log(const char* fmt, ...);
extern "C" int re4_potato_mask(void);          // runtime/potato.cpp
extern "C" int re4_valid_port_ptr(const void*);  // runtime/os_thread.cpp
extern "C" int re4_christmas_on(void);         // runtime/santa_hat.cpp

namespace {

// ---- the map from above

const f32 kCell = 500.0f;       // half a metre
const int kMaxSide = 420;       // cells a side at most; a larger room gets larger cells
const f32 kNothing = -1.0e9f;

const double kSlice = 0.0012;   // seconds a frame for the map

// The rooms with something under the open sky
const u16 kRooms[] = {
    0x100, 0x101, 0x103, 0x104, 0x105, 0x106, 0x107, 0x108, 0x109, 0x10A, 0x10B, 0x10C, 0x10F, 0x111, 0x113, 0x118,
    0x119, 0x11A, 0x11B, 0x11C, 0x11D, 0x11E, 0x11F,                               // the village, the lake, the valley
    0x200, 0x202, 0x20B, 0x225, 0x22A,                                             // the castle's outside, the maze
    0x300, 0x301, 0x30A, 0x31C, 0x31D, 0x320, 0x321, 0x325, 0x331, 0x332,          // the island
    0x400, 0x402, 0x403, 0x404, 0x405, 0x406, 0x40E,                               // the extra games
};

struct Map {
    f32* top;       // the highest thing in each cell
    int size;       // cells allocated
    int w, d;
    f32 x0, z0, cell;
};
Map gMaps[2];
int gUsed;              // the map in use; the other one is being made
bool gHave;             // ... and there is one for this room
int gRoom = -1;
unsigned gSignature;    // the scenery the newest map is of
int gNext = -1;         // the next object of the map being made, -1: none is
unsigned gModels, gTris, gSkies, gSlices;
double gSpent;
f32 gShow;              // 0..1
bool gSnows;            // it snows in this room

int logLevel()
{
    static const int level = getenv("RE4_SNOW_LOG") ? atoi(getenv("RE4_SNOW_LOG")) : 0;
    return level;
}

bool live(const void* p)
{
    const unsigned long a = (unsigned long) p;
    return p && ((a >= 0x80000000ul && a < 0x83000000ul) || re4_valid_port_ptr(p));
}

inline unsigned be16(const u8* p)
{
    return (unsigned) p[0] << 8 | p[1];
}

double seconds()
{
    timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec + t.tv_nsec * 1e-9;
}

// A static model of the room, drawn now or not (the game hides what the camera's area does not need)
bool scenery(cObj* o)
{
    return o->isAlive() && o->kindid == 2 && live(o->pModelInfo) && live(o->pModelInfo->model_addr);
}

unsigned sceneSignature()
{
    unsigned h = 2166136261u;
    for (u32 i = 0; i < ObjMgr.getArrayNum(); i++) {
        cObj* o = ObjMgr.fastAt(i);
        if (!o || !scenery(o)) {
            continue;
        }
        h = (h ^ i) * 16777619u;
        h = (h ^ (unsigned) (uintptr_t) o->pModelInfo->model_addr) * 16777619u;
    }
    return h;
}

struct Box {
    f32 x0, x1, y0, y1, z0, z1;
};

// A model's vertices in the world: calls f(a, b, c) for each triangle.
template <class F>
void triangles(cObj* o, const F& f)
{
    for (cModelInfo* info = o->pModelInfo; live(info); info = info->pList) {
        cModelData* d = info->model_addr;
        if (!(info->be_flag & 8) || !live(d) || !live(d->vtxOrig) || !live(d->pParts)) {
            continue;
        }
        Mtx m;  // as commonModelTrans places it
        if (o->be_flag & 0x4000) {
            PSMTXConcat(o->mat, info->mat, m);
        } else if (d->weight_palette_num <= 1 && d->weight_ext_num <= 0xFF && !(info->be_flag & 2) && d->nParts == 1) {
            PSMTXConcat(o->getPartsPtr(d->pHead->partsNo)->mat, info->mat, m);
        } else {
            continue;  // skinned: none of the static scenery
        }
        const f32 scale = 1.0f / (f32) (1 << d->shift);
        const s16* v = (const s16*) d->vtxOrig;
        const unsigned stride = d->flags & 0x80000000 ? 8 : 6;  // position, normal, (colour,) texture coordinate
        const auto at = [&](const u8* p) {
            const unsigned n = be16(p);
            Vec r = {0, 0, 0};
            if (n < d->nVtx) {
                const Vec q = {v[n * 4] * scale, v[n * 4 + 1] * scale, v[n * 4 + 2] * scale};
                PSMTXMultVec(m, &q, &r);
            }
            return r;
        };
        cPolyHeader* part = d->pParts;
        for (int k = 0; k < d->displist_num; k++) {
            const u8* p = (const u8*) part + 0x20;
            const u8* const end = p + part->buff_size;
            while (p + 3 <= end) {
                const u8 op = *p++;
                if (op == 0) {
                    continue;
                }
                const unsigned n = be16(p);
                p += 2;
                if (p + n * stride > end) {
                    break;
                }
                switch (op & 0xF8) {
                case 0x80:  // quads
                    for (unsigned i = 0; i + 4 <= n; i += 4) {
                        const Vec a = at(p + i * stride), b = at(p + (i + 1) * stride), c = at(p + (i + 2) * stride),
                                  e = at(p + (i + 3) * stride);
                        f(a, b, c);
                        f(a, c, e);
                    }
                    break;
                case 0x90:  // triangles
                    for (unsigned i = 0; i + 3 <= n; i += 3) {
                        f(at(p + i * stride), at(p + (i + 1) * stride), at(p + (i + 2) * stride));
                    }
                    break;
                case 0x98:  // strip
                case 0xA0:  // fan
                    if (n >= 3) {
                        Vec a = at(p), b = at(p + stride);
                        for (unsigned i = 2; i < n; i++) {
                            const Vec c = at(p + i * stride);
                            f(a, b, c);
                            if ((op & 0xF8) == 0x98) {
                                a = b;
                            }
                            b = c;
                        }
                    }
                    break;
                default:
                    p = end;  // nothing else in the game's models
                    continue;
                }
                p += n * stride;
            }
            part = (cPolyHeader*) end;
        }
    }
}

Box boxOf(cObj* o, unsigned* count)
{
    Box b = {1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f};
    unsigned n = 0;
    triangles(o, [&](const Vec& p, const Vec& q, const Vec& r) {
        n++;
        const Vec* const corner[3] = {&p, &q, &r};
        for (int c = 0; c < 3; c++) {
            const Vec* const v = corner[c];
            b.x0 = fminf(b.x0, v->x), b.x1 = fmaxf(b.x1, v->x);
            b.y0 = fminf(b.y0, v->y), b.y1 = fmaxf(b.y1, v->y);
            b.z0 = fminf(b.z0, v->z), b.z1 = fmaxf(b.z1, v->z);
        }
    });
    *count = n;
    return b;
}

// Marks the cells a triangle lies over (each cell its outline touches too) with its height there
void cover(const Map& m, const Vec& a, const Vec& b, const Vec& c)
{
    const f32 k = 1.0f / m.cell;
    const f32 ax = (a.x - m.x0) * k, az = (a.z - m.z0) * k, bx = (b.x - m.x0) * k, bz = (b.z - m.z0) * k,
              cx = (c.x - m.x0) * k, cz = (c.z - m.z0) * k;
    const int x0 = (int) floorf(fminf(ax, fminf(bx, cx))), x1 = (int) floorf(fmaxf(ax, fmaxf(bx, cx)));
    const int z0 = (int) floorf(fminf(az, fminf(bz, cz))), z1 = (int) floorf(fmaxf(az, fmaxf(bz, cz)));
    const f32 low = fminf(a.y, fminf(b.y, c.y)), high = fmaxf(a.y, fmaxf(b.y, c.y));
    f32 area = (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
    const bool flat = fabsf(area) > 1e-4f;
    const f32 inv = flat ? 1.0f / area : 0.0f;
    // the edge functions' slack for half a cell to each side
    const f32 sa = 0.5f * (fabsf(bz - cz) + fabsf(cx - bx)), sb = 0.5f * (fabsf(cz - az) + fabsf(ax - cx)),
              sc = 0.5f * (fabsf(az - bz) + fabsf(bx - ax));
    const f32 side = area < 0 ? -1.0f : 1.0f;
    for (int z = z0 < 0 ? 0 : z0; z <= z1 && z < m.d; z++) {
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < m.w; x++) {
            const f32 px = x + 0.5f, pz = z + 0.5f;
            const f32 wa = (bx - px) * (cz - pz) - (bz - pz) * (cx - px), wb = (cx - px) * (az - pz) - (cz - pz) * (ax - px),
                      wc = (ax - px) * (bz - pz) - (az - pz) * (bx - px);
            if (wa * side < -sa || wb * side < -sb || wc * side < -sc) {
                continue;
            }
            f32 y = flat ? (wa * a.y + wb * b.y + wc * c.y) * inv : high;
            y = y < low ? low : y > high ? high : y;
            f32& t = m.top[z * m.w + x];
            if (y > t) {
                t = y;
            }
        }
    }
}

// The height above which it is open, a large number outside the map
f32 topAt(f32 x, f32 z)
{
    const Map& m = gMaps[gUsed];
    const int cx = (int) floorf((x - m.x0) / m.cell), cz = (int) floorf((z - m.z0) / m.cell);
    if (cx < 0 || cz < 0 || cx >= m.w || cz >= m.d) {
        return -kNothing;
    }
    return m.top[cz * m.w + cx];
}

// Whether a model is something to stand under: not the sky (a dome of few triangles, wider than any building) and not
// foliage and wire (drawn with an alpha test) or glass, haze and light (blended)
bool roof(cObj* o, bool* sky)
{
    *sky = false;
    if (o->alpha_omit != 0xFF || o->pModelInfo->blend_mode != 0) {
        return false;
    }
    int vertices = 0;
    for (cModelInfo* i = o->pModelInfo; live(i); i = i->pList) {
        vertices += live(i->model_addr) ? i->model_addr->nVtx : 0;
    }
    if (vertices > 3000) {
        return true;
    }
    unsigned n = 0;
    const Box b = boxOf(o, &n);
    const f32 w = fminf(b.x1 - b.x0, b.z1 - b.z0);
    *sky = (n <= 520 && w > 90000.0f) || (w > 500000.0f && b.y1 - b.y0 > 200000.0f);
    return !*sky;
}

// How far the walkable floor reaches, with some room around it
bool startMap(Map& m)
{
    Box floor = {1e9f, -1e9f, 1e9f, -1e9f, 1e9f, -1e9f};
    for (u32 i = 0; i < SatMgr.getArrayNum(); i++) {
        cSat* s = SatMgr.fastAt(i);
        if (!s->isAlive() || !live(s->poly_p) || !live(s->vtx)) {
            continue;
        }
        for (int p = 0; p < s->floor_num + s->slope_num; p++) {
            for (int c = 0; c < 3; c++) {
                Vec v;
                PSMTXMultVec(s->mat, &s->vtx[s->poly_p[p].v[c]], &v);
                floor.x0 = fminf(floor.x0, v.x), floor.x1 = fmaxf(floor.x1, v.x);
                floor.z0 = fminf(floor.z0, v.z), floor.z1 = fmaxf(floor.z1, v.z);
            }
        }
    }
    if (floor.x1 < floor.x0) {
        return false;
    }
    const f32 edge = 20000.0f, w = floor.x1 - floor.x0 + 2 * edge, d = floor.z1 - floor.z0 + 2 * edge;
    m.x0 = floor.x0 - edge;
    m.z0 = floor.z0 - edge;
    m.cell = fmaxf(kCell, fmaxf(w, d) / kMaxSide);
    m.w = (int) (w / m.cell) + 1;
    m.d = (int) (d / m.cell) + 1;
    if (m.w * m.d > m.size) {
        free(m.top);
        m.size = m.w * m.d;
        m.top = (f32*) malloc(m.size * sizeof(f32));
        if (!m.top) {
            m.size = 0;
            return false;
        }
    }
    for (int i = 0; i < m.w * m.d; i++) {
        m.top[i] = kNothing;
    }
    gModels = gTris = gSkies = gSlices = 0;
    gSpent = 0;
    return true;
}

// A slice of the map being made; true when it is complete
bool sliceMap(Map& m)
{
    const double start = seconds();
    for (; gNext < (int) ObjMgr.getArrayNum(); gNext++) {
        cObj* o = ObjMgr.fastAt(gNext);
        if (!o || !scenery(o)) {
            continue;
        }
        if (seconds() - start > kSlice) {
            gSpent += seconds() - start;
            gSlices++;
            return false;
        }
        bool sky;
        const bool counts = roof(o, &sky);
        if (logLevel() > 1) {
            unsigned n = 0;
            const Box b = boxOf(o, &n);
            if (b.x1 - b.x0 > 40000.0f || b.z1 - b.z0 > 40000.0f || sky) {
                re4_log("snow: model %d ot %d type %d be %08x omit %02x blend %d cull %d tris %u box %.0f %.0f %.0f at %.0f "
                        "%.0f %.0f%s", SmdGetWorkId(o), o->ot_type, o->type, (unsigned) o->be_flag, o->alpha_omit,
                        o->pModelInfo->blend_mode, o->CullMode, n, (double) (b.x1 - b.x0), (double) (b.y1 - b.y0),
                        (double) (b.z1 - b.z0), (double) b.x0, (double) b.y0, (double) b.z0, sky ? " SKY" : counts ? "" : " NO");
            }
        }
        gSkies += sky;
        if (counts) {
            gModels++;
            triangles(o, [&](const Vec& a, const Vec& b, const Vec& c) {
                gTris++;
                cover(m, a, b, c);
            });
        }
    }
    gSpent += seconds() - start;
    gSlices++;
    return true;
}

// The share of the floor under the open sky (the log)
void logMap()
{
    f32 open = 0, all = 0;
    for (u32 i = 0; i < SatMgr.getArrayNum(); i++) {
        cSat* s = SatMgr.fastAt(i);
        if (!s->isAlive() || !live(s->poly_p) || !live(s->vtx)) {
            continue;
        }
        for (int p = 0; p < s->floor_num + s->slope_num; p++) {
            Vec v[3];
            for (int c = 0; c < 3; c++) {
                PSMTXMultVec(s->mat, &s->vtx[s->poly_p[p].v[c]], &v[c]);
            }
            const Vec m = {(v[0].x + v[1].x + v[2].x) / 3, (v[0].y + v[1].y + v[2].y) / 3, (v[0].z + v[1].z + v[2].z) / 3};
            const f32 area = fabsf((v[1].x - v[0].x) * (v[2].z - v[0].z) - (v[1].z - v[0].z) * (v[2].x - v[0].x)) * 0.5e-6f;
            all += area;
            if (topAt(m.x, m.z) < m.y + 2000.0f) {
                open += area;
            }
        }
    }
    const Map& m = gMaps[gUsed];
    re4_log("snow: r%03x %dx%d cells of %.0f, %u models %u triangles %u skies, floor %.0f m2, open %.0f m2 (%d%%), over "
            "the player %.0f, %.1f ms in %u frames", (unsigned) pG->room_id, m.w, m.d, (double) m.cell, gModels, gTris, gSkies,
            (double) all, (double) open, all > 0 ? (int) (open / all * 100) : 0,
            (double) (topAt(pPL->pos.x, pPL->pos.z) - pPL->pos.y), gSpent * 1e3, gSlices);
}

// Keeps the room's map: a new one for a new room, and when its scenery was exchanged
void keepMap()
{
    static unsigned asked;
    if (gRoom != (int) pG->room_id) {
        gRoom = pG->room_id;
        gHave = false;
        gNext = -1;
        gShow = 0;
        gSignature = 0;
        asked = pG->Frame_cnt - 300;
    }
    if (gNext < 0 && pG->Frame_cnt - asked >= 300) {
        asked = pG->Frame_cnt;
        const unsigned s = sceneSignature();
        if (s != gSignature && startMap(gMaps[gUsed ^ 1])) {
            gSignature = s;
            gNext = 0;
        }
    }
    if (gNext >= 0 && sliceMap(gMaps[gUsed ^ 1])) {
        gNext = -1;
        gUsed ^= 1;
        gHave = true;
        if (logLevel()) {
            logMap();
        }
    }
}

// ---- the flakes

const int kGroup = 64;
struct Layer {
    f32 box;        // the box's side
    f32 size0, size1;
    int groups;
    f32 ahead;      // how far before the camera its middle lies, in sides
};
const Layer kLayers[2] = {{10000.0f, 11.0f, 21.0f, 11, 0.32f}, {27000.0f, 22.0f, 42.0f, 21, 0.38f}};
const int kGroups = 32, kFlakes = kGroups * kGroup;

const int kSine = 1024;
f32 gSine[kSine + kSine / 4];

struct Flake {
    f32 x, y, z;       // its place in the box, 0..1
    f32 size, sway;
    int phase;         // of the sway, 0..kSine-1
};
Flake gFlakes[kFlakes];
f32 gFall[kGroups];     // each group's own fall, units a frame
bool gReady;
double gTime;           // frames the snow fell
Vec gMid;               // where the camera's box was
const f32 kStep = 1200.0f;  // no vertex moves further in a frame (the app's 60 FPS moves a group only below 1500)
struct Frame {
    Vec at[kFlakes];
    f32 size[kFlakes];
    u8 alpha[kFlakes];
    Vec right, up;
    GXColor colour;
    int groups[2];
} gFrame;

// GX reads its texture from MEM1; the place lies behind the elf hat's (elf_hat.cpp)
const unsigned kTexAddr = RE4_MEM1_CHEAT_ADDR + 0x140000u;
const int kTexSize = 16;

f32 number(unsigned* seed)
{
    *seed = *seed * 1664525u + 1013904223u;
    return (f32) (*seed >> 8) / 16777216.0f;
}

void makeFlakes()
{
    unsigned seed = 20261224;
    int at = 0;
    for (int l = 0; l < 2; l++) {
        const Layer& y = kLayers[l];
        for (int i = 0; i < y.groups * kGroup; i++, at++) {
            Flake& f = gFlakes[at];
            f.x = number(&seed);
            f.y = number(&seed);
            f.z = number(&seed);
            const f32 s = number(&seed);
            f.size = y.size0 + (y.size1 - y.size0) * s * s;
            f.sway = 60.0f + 160.0f * number(&seed);
            f.phase = (int) (number(&seed) * kSine);
        }
    }
    for (int g = 0; g < kGroups; g++) {
        gFall[g] = 20.0f + 12.0f * number(&seed);  // 0.6 to 1 m a second
    }
    for (int i = 0; i < kSine + kSine / 4; i++) {
        gSine[i] = sinf(i * 6.2831853f / kSine);
    }
    gReady = true;
}

// A soft round dot, IA8 (4x4 tiles, alpha and intensity)
void makeTexture()
{
    u8* const t = (u8*) (uintptr_t) kTexAddr;
    for (int i = 0; i < kTexSize * kTexSize; i++) {
        const int tile = i / 16, in = i % 16;
        const f32 x = (tile % (kTexSize / 4)) * 4 + in % 4 + 0.5f - kTexSize / 2, y = (tile / (kTexSize / 4)) * 4 + in / 4 + 0.5f - kTexSize / 2;
        f32 a = 1.15f - sqrtf(x * x + y * y) / (kTexSize / 2 - 1.0f);
        a = a < 0 ? 0 : a > 0.7f ? 1.0f : a / 0.7f;
        t[i * 2] = (u8) (a * a * (3 - 2 * a) * 255.0f + 0.5f);
        t[i * 2 + 1] = 0xFF;
    }
}

f32 wrap(double v, f32 side)
{
    const double r = v - floor(v / side) * side;
    return (f32) r;
}

// The same for a value at most a side and a sway off
f32 once(f32 v, f32 side)
{
    return v < 0 ? v + side : v < side ? v : v < 2 * side ? v - side : v - 2 * side;
}

f32 step(f32 a, f32 b, f32 v)
{
    v = (v - a) / (b - a);
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    return v * v * (3 - 2 * v);
}

void draw(void*)
{
    const Frame& f = gFrame;
    GXTexObj tex;
    GXInitTexObj(&tex, (void*) (uintptr_t) kTexAddr, kTexSize, kTexSize, 3, 0, 0, 0);  // GX_TF_IA8, GX_CLAMP
    GXLoadTexObj(&tex, 0);
    CameraCurrentProjection();
    GXLoadPosMtxImm(pG->Camera.v_mat, 0);
    GXSetCurrentMtx(0);
    GXSetCullMode(0);
    GXSetBlendMode(1, 4, 5, 0);                  // by its alpha
    GXSetAlphaCompare(7, 0, 1, 7, 0);
    GXSetZMode(1, 3, 0);                         // tested, not written
    GXSetNumChans(1);
    GXSetChanCtrl(4, 0, 0, 1, 0, 0, 2);          // the vertex colour
    GXSetNumTexGens(1);
    GXSetTexCoordGen2(0, 1, 4, 0x3C, 0, 0x7D);   // the texture coordinate as it is
    GXSetNumIndStages(0);
    GXSetTevDirect(0);
    GXSetNumTevStages(1);
    GXSetTevOrder(0, 0, 0, 4);
    GXSetTevOp(0, 0);                            // GX_MODULATE
    GXClearVtxDesc();
    GXSetVtxDesc(9, 1);
    GXSetVtxDesc(0xB, 1);
    GXSetVtxDesc(0xD, 1);
    GXSetVtxAttrFmt(0, 9, 1, 4, 0);
    GXSetVtxAttrFmt(0, 0xB, 1, 5, 0);
    GXSetVtxAttrFmt(0, 0xD, 1, 4, 0);
    // one triangle a flake: the dot is its inscribed circle
    static const f32 kX[3] = {-1.7320508f, 1.7320508f, 0.0f}, kY[3] = {-1.0f, -1.0f, 2.0f};
    int first = 0;
    for (int l = 0; l < 2; l++) {
        for (int g = 0; g < f.groups[l]; g++) {
            GXBegin(0x90, 0, kGroup * 3);
            for (int i = first + g * kGroup, n = 0; n < kGroup; n++, i++) {
                const f32 s = f.alpha[i] ? f.size[i] : 0.0f;
                for (int c = 0; c < 3; c++) {
                    const f32 x = kX[c] * s, y = kY[c] * s;
                    GXPosition3f32(f.at[i].x + f.right.x * x + f.up.x * y, f.at[i].y + f.right.y * x + f.up.y * y,
                                   f.at[i].z + f.right.z * x + f.up.z * y);
                    GXColor4u8(f.colour.r, f.colour.g, f.colour.b, f.alpha[i]);
                    GXTexCoord2f32(0.5f + 0.5f * kX[c], 0.5f - 0.5f * kY[c]);
                }
            }
        }
        first += kLayers[l].groups * kGroup;
    }
}

// RE4_SNOW, -1: not set
int forced()
{
    static const int force = getenv("RE4_SNOW") ? atoi(getenv("RE4_SNOW")) : -1;
    return force;
}

bool snows()
{
    if (forced() == 0 || (forced() < 0 && !re4_christmas_on()) || (re4_potato_mask() & 1)) {
        return false;
    }
    for (unsigned i = 0; i < sizeof(kRooms) / sizeof(kRooms[0]); i++) {
        if (kRooms[i] == pG->room_id) {
            return true;
        }
    }
    return forced() == 2;
}

}  // namespace

// Once a game frame, when the frame's ordering tables are filled (health_bars.cpp re4_health_bars_call, patch 0238)
extern "C" void re4_snow_frame(void)
{
    if (!pG || !pPL || pG->Rno0 != 3) {
        return;
    }
    gSnows = snows();
    if (gSnows) {
        keepMap();
        gShow = gHave ? fminf(gShow + 1.0f / 40.0f, 1.0f) : 0.0f;
    } else {
        gShow = gRoom == (int) pG->room_id ? fmaxf(gShow - 1.0f / 12.0f, 0.0f) : 0.0f;  // the map is of the room before
    }
    if (gShow <= 0 || !gHave || StaFlagChk(pG, STA_SCOPE_CAMERA) || StaFlagChk(pG, STA_BINOCULAR)) {
        return;
    }
    if (!gReady) {
        makeFlakes();
    }
    makeTexture();
    if (!SpfFlagChk(pG, SPF_ESP)) {
        gTime += 1.0;  // stands with the game's own effects
    }
    const CAMERA& cam = pG->Camera;
    Frame& f = gFrame;
    Mtx inv;
    PSMTXInverse(cam.v_mat, inv);
    f.right.x = inv[0][0], f.right.y = inv[1][0], f.right.z = inv[2][0];
    f.up.x = inv[0][1], f.up.y = inv[1][1], f.up.z = inv[2][1];
    const Vec eye = {inv[0][3], inv[1][3], inv[2][3]};
    const Vec ahead = {-inv[0][2], -inv[1][2], -inv[2][2]};
    // the room's light: its fog's colour stands for the sky's
    const cLightEnv* env = LightMgr.getEnvPtr();
    const GXColor fog = env->Fog.Color;
    const f32 lum = (0.3f * fog.r + 0.59f * fog.g + 0.11f * fog.b) / 255.0f;
    const f32 light = 0.50f + 0.50f * step(0.0f, 0.5f, lum);
    f.colour.r = (u8) (232 * light);
    f.colour.g = (u8) (238 * light);
    f.colour.b = (u8) (248 * light);
    f.colour.a = 255;
    const double begun = logLevel() ? seconds() : 0;
    const int less = (re4_potato_mask() >> 2) & 3;
    // in the cut scenes further off: the camera sits in the car (r100) or the boat, no scenery of the map
    const bool event = StaFlagChk(pG, STA_EVENT);
    const f32 near0 = event ? 2500.0f : 700.0f, near1 = event ? 4500.0f : 2200.0f;
    const bool cut = fabsf(eye.x - gMid.x) + fabsf(eye.y - gMid.y) + fabsf(eye.z - gMid.z) > 3000.0f;
    gMid = eye;
    int first = 0, group = 0;
    for (int l = 0; l < 2; l++) {
        const Layer& y = kLayers[l];
        f.groups[l] = less == 0 ? y.groups : less == 1 ? (y.groups + 1) / 2 : (y.groups + 3) / 4;
        const f32 half = y.box / 2;
        const Vec mid = {eye.x + ahead.x * y.ahead * y.box, eye.y + ahead.y * y.ahead * y.box, eye.z + ahead.z * y.ahead * y.box};
        const Vec low = {mid.x - half, mid.y - half, mid.z - half};
        for (int g = 0; g < y.groups; g++, group++) {
            if (g >= f.groups[l]) {
                continue;
            }
            const f32 ox = wrap(gTime * 9.0 - low.x, y.box), oy = wrap(-gTime * gFall[group] - low.y, y.box),
                      oz = wrap(gTime * 4.0 - low.z, y.box);
            int turn[8];
            for (int i = 0; i < 8; i++) {
                turn[i] = (int) wrap(gTime * (3.4 + 0.65 * i), kSine);  // a sway takes 4 to 10 seconds
            }
            for (int i = first + g * kGroup, n = 0; n < kGroup; n++, i++) {
                const Flake& k = gFlakes[i];
                const int t = (turn[n & 7] + k.phase) & (kSine - 1);
                Vec p;
                p.x = low.x + once(k.x * y.box + ox + k.sway * gSine[t], y.box);
                p.y = low.y + once(k.y * y.box + oy, y.box);
                p.z = low.z + once(k.z * y.box + oz + k.sway * gSine[t + kSine / 4], y.box);
                f.size[i] = k.size;
                const f32 side = fmaxf(fabsf(p.x - mid.x), fmaxf(fabsf(p.y - mid.y), fabsf(p.z - mid.z))) / half;
                const f32 dx = p.x - eye.x, dy = p.y - eye.y, dz = p.z - eye.z;
                const f32 far = dx * ahead.x + dy * ahead.y + dz * ahead.z;
                f32 a = far <= near0 || side >= 0.98f ? 0.0f
                                                      : 0.85f * (1.0f - step(0.80f, 0.98f, side)) * step(near0, near1, far);
                if (l == 1 && a > 0) {
                    a *= step(4000.0f, 8000.0f, far);  // the near ones are the other layer's
                }
                if (a > 0.004f) {
                    a *= gShow * step(0.0f, 350.0f, p.y - k.size - topAt(p.x, p.z));
                }
                // from one side of the box to the other, unseen, in several steps
                Vec& q = f.at[i];
                const f32 mx = p.x - q.x, my = p.y - q.y, mz = p.z - q.z, move = sqrtf(mx * mx + my * my + mz * mz);
                if (move > kStep && !cut) {
                    q.x += mx * kStep / move, q.y += my * kStep / move, q.z += mz * kStep / move;
                    a = 0;
                } else {
                    q = p;
                }
                f.alpha[i] = (u8) (a * 255.0f);
            }
        }
        first += y.groups * kGroup;
    }
    if (logLevel()) {
        static double sum;
        static int frames, visible;
        sum += seconds() - begun;
        for (int i = 0; i < kFlakes; i++) {
            visible += f.alpha[i] != 0;
        }
        if (++frames == 300) {
            re4_log("snow: %.3f ms a frame, %d flakes of %d", sum / frames * 1e3, visible / frames, kFlakes);
            sum = 0;
            frames = visible = 0;
        }
    }
    if (Render_checkBlurPermission()) {
        AddOtDirect(0x12, (void*) (uintptr_t) kTexAddr, (void (*)()) draw, 8, 0x400, 0, 0.0f);
    }
}

// potato.cpp re4_esp_skip: the snow falls here instead of the rain
extern "C" int re4_snow_for_rain(void)
{
    return gSnows && StaFlagChk(pG, STA_ROOM_RAIN);
}
