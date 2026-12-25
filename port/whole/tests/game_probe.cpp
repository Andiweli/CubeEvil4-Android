// Compiled with the game's flags and headers (re4_game_flags) for the runtime
// test "math": checks of what only exists inside game units -- the inline
// fabsf of math_sub.h, the EmRoutineSetW macro of em.h (patch 0023), the
// big-endian views of re4_whole_prelude.h and the length of __FILE__; for the
// test "partner" SetSubDamage on Luis (patch 0087); for the test "route"
// getNearPoint from a position far outside the room (patch 0088); for the test
// "enemylog" the enemy and menu lines of the error log (state_trace.cpp).
#include "types.h"
#include "math_sub.h"
#include "em.h"
#include "em_sub.h"
#include "dolphin/gx/GXStruct.h"
#include "dolphin/gx/GXFifo.h"
#include "global.h"
#include "main_mem.h"
#include "esp.h"
#include "rnd.h"
#include "path.h"
#include "at_sub.h"
#include "at_mod.h"
#include "cam_extra.h"
#include "obj.h"
#include "light.h"
#include "pl14.h"
#include "pl_sub.h"
#include "pl_npc.h"
#include "route_ck.h"
#include "em10.h"
#include "emwep.h"
#include "joy.h"
#include "player.h"
#include "sce_at.h"
#include "area.h"
#include "puzzle.h"
#include "item.h"
#include "main.h"
#include "camera.h"
#include "view.h"
#include "id_sys.h"
#include "sscrn.h"
#include "ss_main.h"
#include "ss_pzzl.h"
#include "db_log.h"
#include "pad.h"
#include "pl_wep.h"
#include "snd_drv.h"
#include "act_btn.h"
#include "cockpit.h"

#include <new>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <math.h>

// The SDK casts GXFifoObj (a byte array) to a struct of words (patch 0038).
static_assert(__alignof__(GXFifoObj) >= 4, "GXFifoObj must be word aligned for ARM");
// A subclass's work starts at the end of cEsp, 0xF8 as on the GameCube, with
// the vptr first here and last there (patch 0040 finds it by this size).
static_assert(sizeof(void*) != 4 || sizeof(cEsp) == 0xF8, "cEsp must keep the GameCube size (ILP32)");

struct ProbeRoutine {  // the four routine bytes of cModel (r_no_0..3)
    u8 r_no_0;
    u8 r_no_1;
    u8 r_no_2;
    u8 r_no_3;
};

struct ProbeAxAddr {  // the AX address pair the sound driver reads as one word
    u16 currentAddressHi;
    u16 currentAddressLo;
};

extern "C" float re4probe_fabsf(float x)
{
    return fabsf(x);
}

extern "C" void re4probe_routine(unsigned char out[4])
{
    ProbeRoutine r = {9, 9, 9, 9};
    ProbeRoutine* em = &r;
    EmRoutineSetW(em, 1, 0x2E, 3, 4);
    out[0] = r.r_no_0;
    out[1] = r.r_no_1;
    out[2] = r.r_no_2;
    out[3] = r.r_no_3;
}

// Returns a bit mask of failed checks (0 = all passed).
// The attribute word of a collision polygon as the hit checks see it (patch
// 0041): the stored word, in either byte order of the host.
extern "C" unsigned re4probe_poly_attr(unsigned status)
{
    SAT_POLY poly = {};
    poly.m_Status = status;
    return Get_poly_attr(&poly);
}

// Float to a small integer type in game code (-fno-strict-float-cast-overflow):
// clamped to the type's range as ProDG's -mfast-cast psq_st conversion does
// (the title logo's alpha went 300 -> 44 when it wrapped).
extern "C" unsigned re4probe_cast_u8(float f)
{
    return (u8) f;
}

extern "C" int re4probe_cast_s16(float f)
{
    return (s16) f;
}

// A finished special camera deleted twice, as CameraControl does (m_pProc stays
// set after `delete m_pProc`): the subclass destructor poisons the object with
// 9s, cCamera's destructor must leave a usable vtable pointer (patch 0046).
// 1 when the pointer is the poison (the second delete would crash).
extern "C" int re4probe_camera_double_delete(void)
{
    static u64 store[0x200 / 8];
    cCamera* c = new (store) CameraPushObject();
    delete c;
    u32 first;
    memcpy(&first, store, 4);  // the vtable pointer of the port's layout
    if (first == 0x09090909u) {
        return 1;
    }
    delete c;
    return 0;
}

// The debug page (state_trace.cpp: RE4_DEBUG_HUD=0, patch 0043); set < 0 only reads.
extern "C" int re4probe_debug_mode(int set)
{
    if (set >= 0) {
        pG->debug_mode = (s8) set;
    }
    return pG->debug_mode;
}

// The state trace after a soft reset (state_trace.cpp inArray): ObjMgr's alive list as the
// title found it there, two works of the manager's array and then a next pointer into memory the
// title used again (PC check 18.10.2026: the trace followed it and crashed). set 1 puts the list
// in place (step 3, so the trace counts the works), 0 puts ObjMgr and the step back.
extern "C" void re4probe_stale_list(int set)
{
    static u8 works[2 * 0x400] __attribute__((aligned(16)));
    static cObj* array;
    static u32 n, size;
    static cObj* alive;
    static u8 step;
    static_assert(sizeof(cUnit) <= 0x400, "the fake works hold a cUnit each");
    if (set) {
        array = ObjMgr.pArray;
        n = ObjMgr.nArray;
        size = ObjMgr.size;
        alive = ObjMgr.pAlive;
        step = pG->Rno0;
        memset(works, 0, sizeof(works));
        ((cUnit*) works)->setNext((cUnit*) (works + 0x400));
        ((cUnit*) (works + 0x400))->setNext((cUnit*) (unsigned long) 0xC7D14C2Bul);
        ObjMgr.pArray = (cObj*) works;
        ObjMgr.nArray = 2;
        ObjMgr.size = 0x400;
        ObjMgr.pAlive = (cObj*) works;
        pG->Rno0 = 3;
    } else {
        ObjMgr.pArray = array;
        ObjMgr.nArray = n;
        ObjMgr.size = size;
        ObjMgr.pAlive = alive;
        pG->Rno0 = step;
    }
}

// Light type 5 (light05.cpp) over the work bytes of a room light record, which keep the GameCube
// form: the path number Id at 0xC and Flag at 0xD, the path follower cLightPath before them (fixed
// form since 19.10.2026; on LP64 its two pointers had moved Id to 0x18, compare run r107). A light
// path file in MEM1 with two paths, 0: 200 and 1: 50, 100; the light asks for path 1. Returns
// DispCol.r after two frames with Col.r 200: 100 (0.5 * 200) when path 1 plays, 200 for path 0.
extern "C" int re4probe_light05(void)
{
    static_assert(__builtin_offsetof(LIT05_MOVE_FREE, Id) == 0xC, "LIT05 path number at its GameCube offset");
    static u8 buf[sizeof(cLight)] __attribute__((aligned(16)));
    u8* file = (u8*) (unsigned long) 0x82E00000ul;
    memset(file, 0, 0x20);
    file[0] = 2;
    *(u32*) (file + 4) = 0x10;
    *(u32*) (file + 8) = 0x14;
    file[0x10] = 200;
    file[0x11] = 0xFF;
    file[0x14] = 50;
    file[0x15] = 100;
    file[0x16] = 0xFF;
    if (!LightMgr.initPath((LightPathHeader*) file)) {
        return -1;
    }
    cLight* l = new (buf) cLight;
    l->Rno0 = 0;
    l->Col.r = l->Col.g = l->Col.b = 200;
    l->Col.a = 255;
    memset(l->work, 0, sizeof(l->work));
    l->work[0xC] = 1;
    l->work[0xD] = 0;
    Light05_Move(l);
    Light05_Move(l);
    return l->DispCol.r;
}

extern "C" int re4probe_byte_views(void)
{
    int failed = 0;
    GXColor c = {0, 0, 0, 0};
    // fade.h: `*(u32*) &col.start = 0xFF` is black with full alpha on the GameCube
    RE4_BE(u32, 1, &c) = 0xFF;
    if (c.r != 0 || c.g != 0 || c.b != 0 || c.a != 0xFF) {
        failed |= 1;
    }
    RE4_BE(u32, 1, &c) = 0x11223344;
    if (c.r != 0x11 || c.g != 0x22 || c.b != 0x33 || c.a != 0x44 || RE4_BE(u32, 1, &c) != 0x11223344) {
        failed |= 2;
    }
    // light.cpp: `(*(u32*) &l->DispCol & 0xFFFFFF00) == 0` tests r, g, b
    c.r = c.g = c.b = 0;
    if ((RE4_BE(u32, 1, &c) & 0xFFFFFF00) != 0) {
        failed |= 4;
    }
    // event.cpp: the EVD tag "event" read as a word
    char tag[8] = {'e', 'v', 'e', 'n', 't', 0, 0, 0};
    if (RE4_BE(u32, 1, tag) != 0x6576656E) {
        failed |= 8;
    }
    // snd_iss2.cpp: the AX Hi/Lo halfwords as one address
    ProbeAxAddr a = {0x0012, 0x3456};
    if (RE4_BE(u32, 2, &a.currentAddressHi) != 0x00123456) {
        failed |= 16;
    }
    // copy through two views keeps the bytes; compound assignment
    GXColor d = {1, 2, 3, 4};
    RE4_BE(u32, 1, &c) = RE4_BE(u32, 1, &d);
    RE4_BE(u32, 1, &c) |= 0xFF;
    if (c.r != 1 || c.g != 2 || c.b != 3 || c.a != 0xFF) {
        failed |= 32;
    }
    // motion.cpp: an s16 in a big-endian byte stream
    u8 stream[2] = {0xFF, 0x38};
    if ((s16) RE4_BE(s16, 1, stream) != -200) {
        failed |= 64;
    }
    // parts counted from the most significant end of a host value
    s16 parts = 0x0107;
    int fno = 0x00020005;
    f32 one = 1.0f;
    if (RE4_BE_AT(u8, &parts, 1) != 7 || RE4_BE_AT(u8, &parts, 0) != 1 || RE4_BE_AT(u16, &fno, 1) != 5 ||
        RE4_BE_AT(s8, &fno, 3) != 5 || RE4_BE_AT(u8, &one, 0) != 0x3F || RE4_BE_AT(u8, &one, 1) != 0x80) {
        failed |= 128;
    }
    return failed;
}

extern "C" const char* re4probe_file(void)
{
    return __FILE__;
}

// VALID_PTR (patch 0037): a stack variable of an OS thread (onThread: called
// on one), the game's static data, MEM1 and what stays invalid. Returns a bit
// mask of failed checks (0 = all passed).
extern "C" int re4probe_valid_ptr(int onThread)
{
    int failed = 0;
    volatile float local[3] = {1.0f, 2.0f, 3.0f};
    if (onThread && !VALID_PTR(&local[1])) {
        failed |= 0x1;
    }
    if (!VALID_PTR(&Global)) {
        failed |= 0x2;
    }
    if (!VALID_PTR((void*) 0x80001000)) {
        failed |= 0x4;
    }
    // host heap memory belongs to no game library and no stack
    void* heap = malloc(64);
    if (VALID_PTR((void*) 0) || VALID_PTR((void*) 0x1000) || VALID_PTR(heap)) {
        failed |= 0x8;
    }
    free(heap);
    return failed;
}

// The partner damage routine on Luis (pl_sub SetSubDamage, patch 0087): Luis (cSubLuis) is a cEm,
// not a cSubChar; the original stores the routine 4 function and his F_KARAMI status through
// cSubChar members that only on the GameCube lie on his m_pFunc and status. On zeroed Luis bytes
// (no constructor: SetSubDamage touches only plain members) as pSUB, id 4. Returns 0 when his
// m_pFunc, status, routine and catcher are set and his analysis work is untouched, else a bit
// for each fault.
static void probeLuisFunc() {}

extern "C" int re4probe_luis_damage(void)
{
    static u8 buf[sizeof(cSubLuis)] __attribute__((aligned(16)));
    static u8 catcher[sizeof(cEm)] __attribute__((aligned(16)));
    u8 analysis[sizeof(cAnalysis)];
    cSubLuis* luis = (cSubLuis*) buf;
    cEm* keep = pSUB;
    int bad = 0;

    memset(buf, 0, sizeof(buf));
    luis->id = 4;
    memset(&luis->analysis, 0x5A, sizeof(cAnalysis));
    memcpy(analysis, &luis->analysis, sizeof(cAnalysis));
    pSUB = (cEm*) luis;
    SetSubDamage((cEm*) catcher, probeLuisFunc);
    pSUB = keep;
    if (luis->m_pFunc != probeLuisFunc) bad |= 1;
    if (!luis->status.check(cSubLuis::F_KARAMI)) bad |= 2;
    if (luis->r_no_0 != 4) bad |= 4;
    if (luis->pEmCatch != (cEm*) catcher) bad |= 8;
    if (memcmp(analysis, &luis->analysis, sizeof(cAnalysis)) != 0) bad |= 0x10;
    return bad;
}

// Stack garbage where the next call keeps its locals (route test): a float-like pattern, as the
// tester's report had in getNearPoint's idx[].
__attribute__((noinline)) static void probeDirtyStack(void)
{
    volatile int fill[256];
    for (int i = 0; i < 256; i++) {
        fill[i] = 0x46464646;
    }
}

// The jet ski's rail in r333 (a PTH entry of the room archive; formats_eff.cpp convertPathEntry,
// SCV40 report 23.10.2026): a big-endian archive with one PTH entry of three vertices goes
// through the loader's converter, then the game's own path functions (path.cpp) read it. Returns
// a bit mask of faults: 1 the vertex count, 2 the length, 4 the point at 150, 8 a point beyond
// the end not (0 0 0), 16 the second vertex's normal.
extern "C" void re4_formats_part_loaded(const char* rawName, int nest, int index, const void* header, unsigned addr);

extern "C" int re4probe_path_entry(void)
{
    u8* arc = (u8*) (unsigned long) 0x82E60000ul;
    memset(arc, 0, 0x200);
    auto put32 = [](u8* p, u32 v) {
        p[0] = (u8) (v >> 24);
        p[1] = (u8) (v >> 16);
        p[2] = (u8) (v >> 8);
        p[3] = (u8) v;
    };
    auto putf = [&](u8* p, f32 f) {
        u32 v;
        memcpy(&v, &f, 4);
        put32(p, v);
    };
    put32(arc + 0x00, 1);     // entries
    put32(arc + 0x10, 0x20);  // the entry
    memcpy(arc + 0x14, "PTH\0", 4);
    u8* path = arc + 0x20;
    path[1] = 3;  // u16 num, big-endian
    for (int i = 0; i < 3; i++) {
        u8* v = path + 4 + i * 0x28;
        putf(v + 0x00, 100.0f * i);  // pos
        putf(v + 0x04, 5.0f);
        putf(v + 0x08, -50.0f * i);
        putf(v + 0x10, 1.0f);        // normal (0 1 0)
        putf(v + 0x18, 100.0f * i);  // Length
    }
    const u32 header[8] = {0, 0x20 + 4 + 3 * 0x28, 0, 0x400, 0, 0, 0, 0};  // DvdHeader
    re4_formats_part_loaded("em/em98.drs", 0, 0, header, 0x82E60000u);
    int bad = 0;
    const Path* p = (const Path*) path;
    if (p->num != 3) bad |= 1;
    if (PathGetLength(path) != 200.0f) bad |= 2;
    u16 seg = 0;
    Vec pos = {1, 1, 1};
    if (!PathGetPos(path, 150.0f, &seg, &pos) || pos.x != 150.0f || pos.y != 5.0f || pos.z != -75.0f) bad |= 4;
    seg = 0;
    if (PathGetPos(path, 250.0f, &seg, &pos) || pos.x != 0.0f || pos.y != 0.0f || pos.z != 0.0f) bad |= 8;
    if (p->vtx[1].normal.y != 1.0f || p->vtx[1].normal.x != 0.0f) bad |= 16;
    return bad;
}

// getNearPoint (patch 0088) over route data with three points in MEM1 (host order, as the port
// loads it): a position near point 1 finds it; a position 2e8 away is out of reach of all three,
// which leaves the sorted list empty (the original then reads pt[garbage]). Returns a bit mask of
// faults: 1 near (mode 1) not point 1, 2 far (mode 1) not -1, 4 far (mode 0, the clear-line
// search) not -1.
extern "C" int re4probe_route_far(void)
{
    RTP* rtp = (RTP*) (unsigned long) 0x82E10000ul;
    RTP_POINT* pt = (RTP_POINT*) ((u8*) rtp + 0x20);
    auto keep = pG->Rtp;
    Vec near = {900.0f, 0.0f, 0.0f};
    Vec far = {0.0f, 2.0e8f, 0.0f};
    int bad = 0;

    memset(rtp, 0, 0x80);
    rtp->ID = 0x32525450;
    rtp->nPoint = 3;
    rtp->pPoint = 0x20;
    pt[1].pos.x = 1000.0f;
    pt[2].pos.x = 5000.0f;
    pG->Rtp = rtp;
    if (getNearPoint(&near, 1, 0) != 1) bad |= 1;
    probeDirtyStack();
    if (getNearPoint(&far, 1, 0) != -1) bad |= 2;
    probeDirtyStack();
    if (getNearPoint(&far, 0, 0) != -1) bad |= 4;
    pG->Rtp = keep;
    return bad;
}

extern "C" void re4_state_trace_enemy_frame(unsigned n);

// The error log's enemy and menu lines (state_trace.cpp enemyLog / menuLog) over two fake works
// of EmMgr in MEM1: slot 1 becomes a Ganado (0x1a type 3) of room r209, is hit on the head (part
// 5, weapon 0x10), changes its routine, loses its head, is hidden, jumps, holds back and follows
// again, and goes; then the C
// stick moves the cursor of a sub screen; slot 0 is a weapon work (0x42) the Ganado throws as
// dynamite and that explodes. The test reads the lines from the log's tail.
extern "C" void re4probe_enemy_log(void)
{
    u8* works = (u8*) (unsigned long) 0x82E20000ul;
    const u32 stride = (u32) (sizeof(cEm10) > sizeof(cEmWep) ? sizeof(cEm10) : sizeof(cEmWep));
    cEm* keepArray = EmMgr.pArray;
    u32 keepCount = EmMgr.nArray, keepSize = EmMgr.size;
    u8 keepStep = pG->Rno0;
    u16 keepRoom = pG->room_id;
    JOY keepJoy = Joy[0];
    int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0;

    memset(works, 0, 2 * stride);
    EmMgr.pArray = (cEm*) works;
    EmMgr.nArray = 2;
    EmMgr.size = stride;
    pG->Rno0 = 3;
    pG->room_id = 0x209;
    StaFlagOff(pG, STA_SUB_SCRN);
    cEm* e = (cEm*) (works + stride);
    re4_state_trace_enemy_frame(1000);  // the new array: no line
    e->be_flag = 1 | 2;
    e->id = 0x1A;
    e->type = 3;
    e->emset_no = 5;
    e->set = 0x24;
    e->flag = 0x00020000;
    e->hp = 300;
    e->pos.x = 100.0f;
    e->pos.z = 200.0f;
    e->r_no_0 = 1;
    re4_state_trace_enemy_frame(1001);  // em: + s1
    e->hp = 100;
    e->hitInfo.parts_no = 5;
    e->dmg.m_pDamageYarare = &e->hitInfo;
    e->dmg.m_Wep = 0x10;
    e->r_no_0 = 2;
    e->r_no_1 = 4;
    EM10_WK(e)->Be_flg = 0x4000;
    re4_state_trace_enemy_frame(1002);  // em: hit s1
    cEm* bomb = (cEm*) works;
    bomb->be_flag = 1 | 2;
    bomb->id = 0x42;
    bomb->r_no_0 = 1;
    bomb->r_no_1 = 3;
    e->r_no_1 = 9;
    re4_state_trace_enemy_frame(1003);  // em: s1 r 2/9/0/0, em: + s0 0x42/0
    bomb->r_no_1 = 9;
    bomb->hp = 1;
    bomb->pos.x = 120.0f;
    bomb->pos.y = 1500.0f;
    bomb->pos.z = 210.0f;
    EMWEP_WK(bomb)->pEm_old = e;
    EM10_WK(e)->Be_flg |= 0x80;
    re4_state_trace_enemy_frame(1004);  // em: s0 dynamite thrown by s1, em: s1 head lost
    bomb->r_no_1 = 2;
    bomb->hp = 0;
    bomb->pos.x = 900.0f;
    bomb->pos.y = 0.0f;
    e->be_flag &= ~2u;
    re4_state_trace_enemy_frame(1005);  // em: s0 dynamite exploded, em: s1 hidden
    e->pos.x = 5000.0f;
    re4_state_trace_enemy_frame(1006);  // em: s1 jumps
    e->r_no_0 = 1;
    e->r_no_1 = 0x50;
    e->r_no_2 = 0;
    re4_state_trace_enemy_frame(1006);  // em: s1 at the dynamite post
    e->r_no_2 = 4;
    re4_state_trace_enemy_frame(1006);  // em: s1 lights a dynamite stick
    // it holds back (R1 0x1B Stay) 6 m from Leon, then follows again 4 s later
    e->r_no_1 = 0x1B;
    e->r_no_2 = 0;
    e->l_pl = 6000.0f * 6000.0f;
    e->Guard_r = 10000.0f;
    EM10_WK(e)->L_pl_route = 7500.0f;
    EM10_WK(e)->L_pl_guard = 3000.0f;
    re4_state_trace_enemy_frame(1010);  // em: s1 leaves the dynamite post, em: s1 stays back (Stay)
    e->r_no_1 = 0x10;
    re4_state_trace_enemy_frame(1130);  // em: s1 follows again after 4.0 s
    e->be_flag = 0;
    re4_state_trace_enemy_frame(1131);  // em: - s1
    StaFlagOn(pG, STA_SUB_SCRN);
    Joy[0].rep = 0x00100000;
    Joy[0].substickX = 12;
    re4_state_trace_enemy_frame(1008);  // pad: menu frame 1008
    Joy[0] = keepJoy;
    if (!keepSub) {
        StaFlagOff(pG, STA_SUB_SCRN);
    }
    pG->Rno0 = keepStep;
    pG->room_id = keepRoom;
    EmMgr.pArray = keepArray;
    EmMgr.nArray = keepCount;
    EmMgr.size = keepSize;
    re4_state_trace_enemy_frame(1009);  // the old array again: starts over without a line
}

// Patch 0115 (at_mod.cpp EmAtCheck) over two fake works of EmMgr in MEM1: a door (0x41, box,
// priority 3) at the origin and one body overlapping it. A Ganado in the air (0x10, priority 3)
// is pushed out of the door like one on its feet, and EmAtCheck gives every body its m_flag back
// whole: the high bits too (0x100 scenery, 0x200 bodies, 0xC000), whose loss let Leon walk through
// doors and on in the air (0.91.0 test of 26.10.2026). Bits of the faults: 1 the flying Ganado not
// pushed, 2 its flag changed, 4 the Ganado on its feet not pushed, 8 its flag changed, 16 another
// body's flag changed (far from the door), 32 a flying Ganado of another id (0x16, 0x1D, 0x20: The
// Mercenaries, castle) not pushed.
extern "C" int re4probe_em_at_flags(void)
{
    u8* works = (u8*) (unsigned long) 0x82E20000ul;
    const u32 stride = (u32) sizeof(cEm10);
    cEm* keepArray = EmMgr.pArray;
    u32 keepCount = EmMgr.nArray, keepSize = EmMgr.size;
    cEm* keepAlive = EmMgr.pAlive;
    cObj* keepObj = ObjMgr.pAlive;
    static const struct {
        u8 id;
        u16 flag;
        f32 z;
        int notPushed, flagChanged;
    } cases[] = {
        {0x10, 0x0318, 30.0f, 1, 2},
        {0x10, 0x0310, 30.0f, 4, 8},
        {0x00, 0xC308, 5000.0f, 0, 16},
        // the other Ganados (31.10.2026: r400 0x16, r403 0x1D, the last one 0x20) as 0x10
        {0x16, 0x0318, 30.0f, 32, 2},
        {0x1D, 0x0318, 30.0f, 32, 2},
        {0x20, 0x0318, 30.0f, 32, 2},
    };
    int bad = 0;

    for (const auto& c : cases) {
        memset(works, 0, 2 * stride);
        EmMgr.pArray = (cEm*) works;
        EmMgr.nArray = 2;
        EmMgr.size = stride;
        ObjMgr.pAlive = 0;
        cEm* door = (cEm*) works;
        cEm* body = (cEm*) (works + stride);
        door->be_flag = 1;
        door->id = 0x41;
        door->atari.m_flag = 0x0200 | 0x18 | 2;
        door->atari.m_radius = 100.0f;
        door->atari.m_radius2 = 20.0f;
        door->atari.m_height = 200.0f;
        door->setNext(body);
        body->be_flag = 1;
        body->id = c.id;
        body->atari.m_flag = c.flag;
        body->atari.m_radius = 50.0f;
        body->atari.m_radius2 = 50.0f;
        body->atari.m_height = 100.0f;
        body->atari.m_stat = 1;
        body->pos.z = c.z;
        body->setNext(0);
        EmMgr.pAlive = door;
        EmAtCheck(body);
        if (c.notPushed && body->pos.z < 69.0f) {
            bad |= c.notPushed;
        }
        if (body->atari.m_flag != c.flag || door->atari.m_flag != (0x0200 | 0x18 | 2)) {
            bad |= c.flagChanged;
        }
    }
    EmMgr.pArray = keepArray;
    EmMgr.nArray = keepCount;
    EmMgr.size = keepSize;
    EmMgr.pAlive = keepAlive;
    ObjMgr.pAlive = keepObj;
    return bad;
}

extern cPlayer* pPL;

// The head of an AEV file as SceAtInit reads it (sce_at.cpp SceAtFileHead).
struct SceAtProbeHead {
    char magic[4];
    u16 version;
    u16 num;
    u8 pad[8];
};
static_assert(sizeof(cPlayer) <= 0x10000, "the fake player must fit below the fake scene areas");

// Leon's side of a death in the error log (state_trace.cpp playerLog) with a fake player and
// one scene area in MEM1: r21d starts running, the death demo starts with the areas 0x05 (a
// quadrilateral for the player) and 0x13 hit, Leon's position stops being a number, the room
// runs again (the continue); then an enemy of a fake EmMgr array goes to NaN (enemyLog).
extern "C" void re4probe_death_log(void)
{
    cPlayer* keepPl = pPL;
    cEm* keepSub = pSUB;
    u8 keepStep = pG->Rno0;
    u16 keepRoom = pG->room_id;
    u16 keepLife = pG->pl_life, keepMax = pG->pl_life_max;
    u8 keepWeapon = pG->weapon_no;
    int keepDying = StaFlagChk(pG, STA_DIEDEMO) != 0;
    cEm* keepArray = EmMgr.pArray;
    u32 keepCount = EmMgr.nArray, keepSize = EmMgr.size;

    u8* aev = (u8*) (unsigned long) 0x82E50000ul;
    memset(aev, 0, 0x10 + sizeof(SCE_AT_DATA));
    memcpy(aev, "AEV", 4);
    ((SceAtProbeHead*) aev)->version = 0x104;
    ((SceAtProbeHead*) aev)->num = 1;
    SCE_AT_DATA* w = (SCE_AT_DATA*) (aev + 0x10);
    w->no = 5;
    w->be_flg = 1;
    w->trg_type = 1;
    w->target_type = 1;
    w->parts_no = -1;
    w->area.type = AREA_TYPE_XZ4;
    w->area.xz4.height = 2000.0f;
    w->area.xz4.p[1].x = 1000.0f;
    w->area.xz4.p[2].x = 1000.0f;
    w->area.xz4.p[2].z = 1000.0f;
    w->area.xz4.p[3].z = 1000.0f;
    SceAtInit(aev, 0);

    cPlayer* pl = (cPlayer*) (unsigned long) 0x82E40000ul;
    memset((void*) pl, 0, sizeof(cPlayer));
    pPL = pl;
    pSUB = 0;
    pl->pos.x = 100.0f;
    pl->pos.z = 200.0f;
    pl->ang.y = 0.5f;
    pG->room_id = 0x21D;
    pG->pl_life = 1200;
    pG->pl_life_max = 1200;
    pG->weapon_no = 2;
    StaFlagOff(pG, STA_DIEDEMO);
    EmMgr.pArray = 0;  // no enemy lines yet
    pG->Rno0 = 4;
    re4_state_trace_enemy_frame(2000);
    pG->Rno0 = 3;
    re4_state_trace_enemy_frame(2001);  // room: r21d runs
    SceAtSetHitFlg(5);
    SceAtSetHitFlg(0x13);
    StaFlagOn(pG, STA_DIEDEMO);
    re4_state_trace_enemy_frame(2003);  // die: r21d after 2 frames, die: area 0x05
    pl->pos.x = __builtin_nanf("");
    re4_state_trace_enemy_frame(2004);  // pl: not a number
    pG->Rno0 = 4;
    re4_state_trace_enemy_frame(2005);
    StaFlagOff(pG, STA_DIEDEMO);
    pl->pos.x = 100.0f;
    pG->Rno0 = 3;
    re4_state_trace_enemy_frame(2006);  // room: r21d runs ..., continue after a death

    u8* works = (u8*) (unsigned long) 0x82E20000ul;
    const u32 stride = (u32) sizeof(cEm10);
    memset(works, 0, 2 * stride);
    EmMgr.pArray = (cEm*) works;
    EmMgr.nArray = 2;
    EmMgr.size = stride;
    cEm* e = (cEm*) (works + stride);
    e->be_flag = 1 | 2;
    e->id = 0x2D;
    e->hp = 100;
    re4_state_trace_enemy_frame(2007);  // em: + s1 0x2d/0
    e->pos.y = __builtin_nanf("");
    re4_state_trace_enemy_frame(2008);  // em: s1 position is not a number

    EmMgr.pArray = keepArray;
    EmMgr.nArray = keepCount;
    EmMgr.size = keepSize;
    SceAtInit(0, 0);
    pPL = keepPl;
    pSUB = keepSub;
    pG->Rno0 = keepStep;
    pG->room_id = keepRoom;
    pG->pl_life = keepLife;
    pG->pl_life_max = keepMax;
    pG->weapon_no = keepWeapon;
    if (keepDying) {
        StaFlagOn(pG, STA_DIEDEMO);
    }
}

extern "C" unsigned re4_arc_clamp_count(void);

// acosf / asinf of the game code (re4_whole_prelude.h re4_acosf, whole_prepare.py ARC_CALL): the
// insects' wall step (em2d/em2c em2dSetWallMatrix2: sinf(acosf(dot(nrm, wallNrm))) * 700 added
// to the position) on a slope with the normal (0.1, 1, -0.05), all four probes on that face, with
// the port's own PSVECNormalize / PSVECAdd / PSVECDotProduct: the dot product comes out above 1,
// which made the insect's position NaN. Bits: 1 the dot product is not above 1 here (the case
// is not reproduced), 2 the step is not a number, 4 a rounding step beyond 1 is not 0 / pi /
// pi/2, 8 further out is not NaN (as on the GameCube), 16 an ordinary value changed, 32 the
// clamps were not counted.
extern "C" int re4probe_arc(void)
{
    int bad = 0;
    unsigned before = re4_arc_clamp_count();
    Vec raw = {0.1f, 1.0f, -0.05f};
    Vec nrm, sum, wall;
    PSVECNormalize(&raw, &nrm);
    PSVECAdd(&nrm, &nrm, &sum);
    PSVECAdd(&nrm, &sum, &sum);
    PSVECAdd(&nrm, &sum, &sum);
    PSVECNormalize(&sum, &wall);
    f32 dot = PSVECDotProduct(&nrm, &wall);
    if (!(dot > 1.0f)) bad |= 1;
    f32 step = sinf(re4_acosf(dot)) * 700.0f;
    if (step - step != 0.0f) bad |= 2;
    volatile f32 up = 1.00000012f, down = -1.00000012f, far = 1.001f, half = 0.5f;
    if (re4_acosf(up) != 0.0f || re4_acosf(down) != acosf(-1.0f) || re4_asinf(up) != asinf(1.0f)) bad |= 4;
    f32 out = re4_acosf(far);
    if (out == out) bad |= 8;
    if (re4_acosf(half) != acosf(half) || re4_asinf(half) != asinf(half)) bad |= 16;
    if (re4_arc_clamp_count() - before != (dot > 1.0f ? 4u : 3u)) bad |= 32;
    return bad;
}

// Patch 0134 (re4_whole_prelude.h re4_arc_entry): an archive index past the table reads its word
// as the GameCube does. A table of two entries and their tags ("FCV\0", "SEQ\0"): bits 1 an entry
// inside the table moved, 2 the tags past it are not read big-endian, 4 a header that is not
// table-shaped (a nonzero pad word) was changed, 8 index 0..3 (the header words) changed.
extern "C" int re4probe_arc_table(void)
{
    static PlArc arc;
    static PlArc other;
    int bad = 0;
    memset(&arc, 0, sizeof(arc));
    arc.ofs[0] = 2;
    arc.ofs[4] = 0x20;
    arc.ofs[5] = 0x30;
    memcpy(&arc.ofs[6], "FCV\0SEQ\0", 8);
    u32 base = (u32) (size_t) &arc;
    if ((u32) (size_t) PL_ARC_PTR(&arc, 4) != base + 0x20 || (u32) (size_t) PL_ARC_PTR(&arc, 5) != base + 0x30) bad |= 1;
    if ((u32) (size_t) PL_ARC_PTR(&arc, 6) != base + 0x46435600u || (u32) (size_t) PL_ARC_PTR(&arc, 7) != base + 0x53455100u) bad |= 2;
    memcpy(&other, &arc, sizeof(other));
    other.ofs[2] = 1;
    u32 obase = (u32) (size_t) &other;
    if ((u32) (size_t) PL_ARC_PTR(&other, 6) != obase + other.ofs[6]) bad |= 4;
    if ((u32) (size_t) PL_ARC_PTR(&arc, 0) != base + 2 || (u32) (size_t) PL_ARC_PTR(&arc, 3) != base) bad |= 8;
    return bad;
}

// Patch 0098: the partner's damage handler (pAuxDm, the bulldozer's Sub_dm_bull while Ashley drives)
// gets the partner as its argument, as on the GameCube (r3 = this). A partner in plain memory:
// moveDamage reads only pAuxDm before the call.
static cEm* gPartnerDamageArg;

static void probePartnerDamage(cEm* em)
{
    gPartnerDamageArg = em;
}

extern "C" int re4probe_partner_damage(void)
{
    alignas(16) static unsigned char mem[sizeof(cSubChar)];
    memset(mem, 0, sizeof(mem));
    cSubChar* sub = (cSubChar*) mem;
    sub->pAuxDm = probePartnerDamage;
    gPartnerDamageArg = 0;
    sub->moveDamage();
    return gPartnerDamageArg == (cEm*) sub ? 0 : 1;
}

// Patch 0255 (Berserker, runtime/berserker.cpp): the game's own LifeDownSet2 on Professional (rank 10: the game takes
// 0.85 of an enemy's damage) and Berserker (that and 0.8): the hits an enemy of `id` with `hp` life needs against a
// weapon's `dm` per hit (no random spread). Rows: a Ganado and the handgun (Ganado life 400 here, dm 100), a Plaga dog,
// a boss (Del Lago 0x2F) and the rifle, a cow (an animal: as Professional), one-hit kill. Returns the bits of the failed
// checks; `out` the line of numbers.
extern "C" int re4_berserker_on(void);
extern "C" int re4probe_berserker(char* out, int size)
{
    struct Row {
        u8 id;
        int hp, dm, pro, bz;
    } rows[] = {{0x10, 400, 100, 5, 6}, {0x22, 600, 100, 8, 9}, {0x2F, 30000, 1000, 36, 45}, {0x26, 300, 100, 4, 4}};
    if (pLog == 0) {
        LogInit();
    }
    alignas(16) static unsigned char mem[sizeof(cEm)];
    cEm* em = (cEm*) mem;
    const u8 keepMode = pG->game_mode, keepLevel = pG->Game_level;
    u8 keepMark[3];
    memcpy(keepMark, pG->pad_8355, 3);
    const u32 keepSys = pG->System_flg;
    const s32 keepPoint = pG->point;
    pG->game_mode = 6;
    pG->Game_level = 10;
    SysFlagOff(pG, SYS_OMAKE_ADA_GAME);
    SysFlagOff(pG, SYS_OMAKE_ETC_GAME);
    int bad = 0, len = 0;
    for (int bz = 0; bz < 2; bz++) {
        pG->pad_8355[0] = bz ? 0xB5 : 0;
        pG->pad_8355[1] = 0x12;
        pG->pad_8355[2] = 0x34;
        if (re4_berserker_on() != bz) {
            bad |= 1;
        }
        for (unsigned r = 0; r < sizeof(rows) / sizeof(rows[0]); r++) {
            memset(mem, 0, sizeof(mem));
            em->id = rows[r].id;
            em->hp = rows[r].hp;
            int hits = 0;
            while (em->hp > 0 && hits < 1000) {
                LifeDownSet2(em, rows[r].dm, 0, 0);
                pG->Game_level = 10;  // GameAddPoint keeps it at 10 on Professional anyway
                hits++;
            }
            if (hits != (bz ? rows[r].bz : rows[r].pro)) {
                bad |= 2 << r;
            }
            len += snprintf(out + len, size - len, "%s0x%02x %d/%d: %d", r ? ", " : (bz ? "; berserker " : "professional "),
                            rows[r].id, rows[r].hp, rows[r].dm, hits);
        }
    }
    // one-hit kill still wins
    DbgFlagOn(pG, DBG_EM_WEAK);
    memset(mem, 0, sizeof(mem));
    em->id = 0x2F;
    em->hp = 30000;
    LifeDownSet2(em, 10, 0, 0);
    if (em->hp != 0) {
        bad |= 0x40;
    }
    DbgFlagOff(pG, DBG_EM_WEAK);
    snprintf(out + len, size - len, "; one-hit kill: %d left", (int) em->hp);
    pG->game_mode = keepMode;
    pG->Game_level = keepLevel;
    memcpy(pG->pad_8355, keepMark, 3);
    pG->System_flg = keepSys;
    pG->point = keepPoint;
    return bad;
}

// Patch 0100: items whose saved place in the case is taken or outside the case get the first free
// place (pzlPlayer::init). A small case with the handgun and a spray where a new game puts them,
// a Killer7 saved on the handgun's place and handgun ammo saved outside the case (as the debug
// build's case maker left them, tester 22.10.2026). Returns the bits of the failed checks.
extern "C" int re4probe_case_free_place(void)
{
    static cItem items[4];
    const struct {
        u16 id;
        s8 x;
        s8 y;
    } set[] = {{0x23, 2, 1}, {0x2A, 2, 1}, {0x05, 6, 3}, {0x04, 40, 2}};
    memset(items, 0, sizeof(items));
    for (int i = 0; i < 4; i++) {
        items[i].id = set[i].id;
        items[i].num = 1;
        items[i].flags = 1;
        items[i].x = set[i].x;
        items[i].y = set[i].y;
        items[i].board = 1;
    }
    cItem* keepItems = ItemMgr.m_pItem;
    s32 keepNum = ItemMgr.m_array_num;
    u8 keepType = pG->pl_type;
    ItemMgr.m_pItem = items;
    ItemMgr.m_array_num = 4;
    pG->pl_type = 0;
    if (pLog == 0) {
        LogInit();
    }
    alignas(16) static unsigned char mem[sizeof(pzlPlayer)];
    memset(mem, 0, sizeof(mem));
    pzlPlayer* pl = (pzlPlayer*) mem;
    int bad = 0;
    if (!pl->init(0)) {
        bad |= 1;
    } else {
        for (int i = 0; i < 4; i++) {
            pzlPiece* p = pl->piecePtr(&items[i]);
            if (p == 0 || !p->isOnBoard() || !pl->boardPtr()->search(p)) {
                bad |= 2 << i;
            }
        }
        pl->save();
        // the handgun and the spray keep their places; the Killer7 and the ammo take the first
        // free ones in reading order (half cells: Killer7 at cells 4..7 x 0..1, ammo 8..9 x 0)
        const s8 want[4][2] = {{2, 1}, {11, 1}, {6, 3}, {17, 0}};
        for (int i = 0; i < 4; i++) {
            if (items[i].x != want[i][0] || items[i].y != want[i][1] || items[i].board != 1) {
                re4_log("  casefree: item 0x%02x at (%d %d) board %d, want (%d %d) board 1", items[i].id,
                        items[i].x, items[i].y, items[i].board, want[i][0], want[i][1]);
                bad |= 0x20 << i;
            }
        }
        pl->quit();
    }
    ItemMgr.m_pItem = keepItems;
    ItemMgr.m_array_num = keepNum;
    pG->pl_type = keepType;
    return bad;
}

// Touch in the attache case (runtime/menu_touch.cpp, patch 0106): the camera of sscrnCameraInit,
// IDSystem's screen matrix as IDSystem::move sets it, a case board of 10 x 6 with the handgun
// and the spray at (-500 300 0), and fake widgets of the case screen
// (open as for an item pick-up, so without the tab row). The taps: a cell moves the cursor, the
// same piece again is A; an entry of the command menu is selected, again A; a tap on the case
// closes the menu (B); the question: the other option is left/right, the selected one A; an id
// unit's quad. Bits of the result: each failed step.
extern "C" int re4_touch_board_cell(pzlBoard* b, f32 u, f32 v, int* x, int* y);
extern "C" int re4_touch_unit_hit(const ID_UNIT* unit, f32 u, f32 v);
extern "C" void re4_touch_sscrn(SUB_SCREEN* wk, Widget<SUB_SCREEN>* cur, SsPzzlMain* pzzl, SsItemMain* item,
                                SsMapMain* map, SsFileMain* file);
extern "C" void re4_core_touch(float u, float v);
extern "C" int re4_log_tail(char* out, int size);
extern "C" int re4_touch_case_swallow(void);
extern "C" void re4_core_swipe(int dir);
extern "C" void re4_touch_item_keys(int curCol, int col, int n, int combine, u64* keys, int* count);
extern "C" void re4_touch_file_keys(int mode, int cursor, int target, u64* keys, int* count);
extern "C" void re4_touch_sscrn_moved(SUB_SCREEN* wk, Widget<SUB_SCREEN>* cur, SsPzzlMain* pzzl, SsItemMain* item,
                                      SsMapMain* map, SsFileMain* file);
extern "C" void re4_core_set_letterbox(int off);
extern "C" int re4_letterbox_open(void);
extern "C" int re4_picture_still(void);
extern "C" int re4_letterbox_frame(void);

namespace {

const f32 kTan10 = 0.17632698f;  // tan(10 degrees): half the sub screen's 20 degree fov

// the place of a world point (z 0) in the picture as the sub screen camera shows it
void worldUv(f32 x, f32 y, f32* u, f32* v)
{
    *u = 0.5f + 0.5f * x / (5000.0f * kTan10 * 4.0f / 3.0f);
    *v = 0.5f - 0.5f * y / (5000.0f * kTan10);
}

// an id unit (anchor in the middle) at (x, y) of the id space (+-320 x +-240, y up)
void probeUnit(ID_UNIT* u, f32 x, f32 y, f32 w, f32 h)
{
    memset(u, 0, sizeof(*u));
    u->be_flag = 0x0D;
    PSMTXIdentity(u->mat);
    u->mat[0][3] = x;
    u->mat[1][3] = y;
    u->ver[0].x = -w / 2;
    u->ver[0].y = h / 2;
    u->ver[1].x = w / 2;
    u->ver[1].y = h / 2;
    u->ver[2].x = w / 2;
    u->ver[2].y = -h / 2;
    u->ver[3].x = -w / 2;
    u->ver[3].y = -h / 2;
}

f32 unitU(f32 x) { return 0.5f + x / 640.0f; }
f32 unitV(f32 y) { return 0.5f - y / 480.0f; }

// one tap, one frame of the sub screen task: Key.trg afterwards
const u64 kCrossKeys = 0x0F000000ull;
char gMenuTouchTail[64 * 160];

unsigned itemId(pzlPiece* p)
{
    return p && p->item ? p->item->id : 0;
}

u64 tapFrame(SsPzzlMain* main, f32 u, f32 v)
{
    Key.trg = 0;
    re4_core_touch(u, v);
    re4_touch_sscrn(&SubScreenWk, main, main, 0, 0, 0);
    return Key.trg;
}

} // namespace

// the log of the taps and swipes, kept before the drag tests
extern "C" const char* re4probe_menu_touch_tail(void)
{
    return gMenuTouchTail;
}

extern "C" int re4probe_menu_touch(void)
{
    const u64 kA = 0x80000000ull, kB = 0x40000000ull, kLeft = 0x08000000ull;
    // (1.1.2: the ammo too, a third item for the drag's place over two items)
    static cItem items[3];
    memset(items, 0, sizeof(items));
    items[0].id = 0x23;
    items[0].x = 2;
    items[0].y = 1;
    items[1].id = 0x05;
    items[1].x = 6;
    items[1].y = 3;
    items[2].id = 0x20;
    for (int i = 0; i < 3; i++) {
        items[i].num = 1;
        items[i].flags = 1;
        items[i].board = 1;
    }
    cItem* keepItems = ItemMgr.m_pItem;
    s32 keepNum = ItemMgr.m_array_num;
    u8 keepType = pG->pl_type;
    CAMERA keepCam = pG->Camera;
    SUB_SCREEN keepWk = SubScreenWk;
    KEY keepKey = Key;
    Mtx keepScrn;
    PSMTXCopy(IDSystem::m_scrn_mat, keepScrn);
    const int keepSeStop = DbgFlagChk(pG, DBG_SE_STOP) != 0;
    DbgFlagOn(pG, DBG_SE_STOP);  // no sound system here: SndCall returns at once
    ItemMgr.m_pItem = items;
    ItemMgr.m_array_num = 3;
    pG->pl_type = 0;
    if (pLog == 0) {
        LogInit();
    }

    Vec eye = {0.0f, 0.0f, 5000.0f}, up = {0.0f, 1.0f, 0.0f}, at = {0.0f, 0.0f, 0.0f};
    C_MTXPerspective(pG->Camera.ProjMat, 20.0f, 1.3333334f, ZNEAR, ZFAR);
    C_MTXLookAt(pG->Camera.v_mat, &eye, &up, &at);
    PSMTXIdentity(IDSystem::m_scrn_mat);
    IDSystem::m_scrn_mat[2][3] = -240.0f / kTan10;

    int bad = 0;
    alignas(16) static unsigned char playerMem[sizeof(pzlPlayer)];
    memset(playerMem, 0, sizeof(playerMem));
    pzlPlayer* pl = (pzlPlayer*) playerMem;
    if (!pl->init(0)) {
        bad |= 1;
    } else {
        pzlBoard* b = pl->boardPtr();
        PSMTXIdentity(*b->orientation());
        (*b->orientation())[0][3] = -500.0f;
        (*b->orientation())[1][3] = 300.0f;
        pl->m_p_active_board = b;
        b->m_cur_x = 0;
        b->m_cur_y = 0;
        // a cell of the spray (its piece's place, as pzlPlayer::init put it)
        int sx = -1, sy = -1;
        for (int cy = 0; cy < b->size_y() && sx < 0; cy++) {
            for (int cx = 0; cx < b->size_x() && sx < 0; cx++) {
                pzlPiece* p = b->getPiece(cx, cy);
                if (p && p->item && p->item->id == 0x05) {
                    sx = cx;
                    sy = cy;
                }
            }
        }
        if (sx < 0) {
            bad |= 1;
            sx = 6;
            sy = 3;
        }
        re4_log("menutouch: the spray at (%d %d)", sx, sy);
        // its cell's middle: local (100 sx + 50, -(100 sy + 50)), the board at (-500 300 0)
        const f32 sprayX = -500.0f + 100.0f * sx + 50.0f, sprayY = 300.0f - 100.0f * sy - 50.0f;
        f32 u, v;
        int x = -1, y = -1;
        worldUv(sprayX, sprayY, &u, &v);
        if (!re4_touch_board_cell(b, u, v, &x, &y) || x != sx || y != sy) {
            re4_log("  menutouch: cell (%d %d), want (%d %d)", x, y, sx, sy);
            bad |= 2;
        }
        // id unit quad
        ID_UNIT unit;
        probeUnit(&unit, 100.0f, 50.0f, 40.0f, 20.0f);
        if (!re4_touch_unit_hit(&unit, unitU(110.0f), unitV(45.0f)) || re4_touch_unit_hit(&unit, unitU(130.0f), unitV(50.0f))) {
            bad |= 4;
        }

        // the case screen's widgets, never constructed (their code lives in the Sscrn module)
        alignas(16) static unsigned char mainMem[sizeof(SsPzzlMain)], selMem[sizeof(PieceSelect)],
            cmdMem[sizeof(PieceCommand)], combMem[sizeof(PieceCombine)];
        memset(mainMem, 0, sizeof(mainMem));
        memset(selMem, 0, sizeof(selMem));
        memset(cmdMem, 0, sizeof(cmdMem));
        memset(combMem, 0, sizeof(combMem));
        SsPzzlMain* main = (SsPzzlMain*) mainMem;
        PieceSelect* sel = (PieceSelect*) selMem;
        PieceCommand* cmd = (PieceCommand*) cmdMem;
        main->select = sel;
        main->command = cmd;
        main->combine = (PieceCombine*) combMem;
        main->cur = sel;
        SUB_SCREEN* wk = &SubScreenWk;
        wk->Loop = 1;
        wk->open_flag = SS_OPEN_PZZL;
        wk->puzzlePlayer = pl;
        wk->board_size = wk->board_next = 0;
        wk->pzzl_debug_open = 0;
        wk->item_make_open = 0;
        wk->cursor_flag = 0;

        // a cell: the cursor moves; the same piece again: A
        if (tapFrame(main, u, v) != 0 || b->m_cur_x != sx || b->m_cur_y != sy || !(wk->cursor_flag & 1)) {
            bad |= 8;
        }
        if (tapFrame(main, u, v) != kA) {
            bad |= 0x10;
        }
        // no tap: nothing
        Key.trg = 0;
        re4_touch_sscrn(wk, main, main, 0, 0, 0);
        if (Key.trg != 0) {
            bad |= 0x20;
        }
        // an empty cell (0 5): the cursor moves, no A
        worldUv(-500.0f + 50.0f, 300.0f - 550.0f, &u, &v);
        if (b->getPiece(0, 5) || tapFrame(main, u, v) != 0 || b->m_cur_x != 0 || b->m_cur_y != 5) {
            bad |= 0x40;
        }

        // the command menu: three entries at y 40, 0, -40 of the id space
        ID_UNIT entries[6], sub[11];
        for (int i = 0; i < 3; i++) {
            probeUnit(&entries[2 * i], 200.0f, 40.0f - 40.0f * i, 80.0f, 30.0f);
            probeUnit(&entries[2 * i + 1], 200.0f, 40.0f - 40.0f * i, 60.0f, 20.0f);
            cmd->id[6 + 2 * i] = &entries[2 * i];
            cmd->id[7 + 2 * i] = &entries[2 * i + 1];
        }
        cmd->num = 3;
        cmd->mode = 0;
        wk->cmd_menu_no = 0;
        main->cur = cmd;
        if (tapFrame(main, unitU(200.0f), unitV(0.0f)) != 0 || wk->cmd_menu_no != 1) {
            bad |= 0x80;
        }
        if (tapFrame(main, unitU(205.0f), unitV(-5.0f)) != kA || wk->cmd_menu_no != 1) {
            bad |= 0x100;
        }
        // a tap on the case closes the menu
        worldUv(sprayX, sprayY, &u, &v);
        if (tapFrame(main, u, v) != kB) {
            bad |= 0x200;
        }
        // the question (discard: option 0 yes, 1 no, 1 selected)
        for (int i = 0; i < 11; i++) {
            probeUnit(&sub[i], -1000.0f, -1000.0f, 1.0f, 1.0f);
            cmd->sub[i] = &sub[i];
        }
        probeUnit(&sub[5], 150.0f, -100.0f, 60.0f, 30.0f);
        probeUnit(&sub[7], 250.0f, -100.0f, 60.0f, 30.0f);
        cmd->mode = 2;
        cmd->subSel = 1;
        if (tapFrame(main, unitU(150.0f), unitV(-100.0f)) != kLeft) {
            bad |= 0x400;
        }
        cmd->subSel = 0;
        if (tapFrame(main, unitU(150.0f), unitV(-100.0f)) != kA) {
            bad |= 0x800;
        }
        if (tapFrame(main, unitU(0.0f), unitV(200.0f)) != 0) {
            bad |= 0x1000;
        }
        // the normal inventory: a tap on the tab row gives no keys (taps on the tabs were taken
        // out, decision of the project owner, 22.10.2026)
        wk->open_flag = SS_OPEN_NORMAL;
        main->cur = sel;
        main->state = 0;
        sel->state = 0;
        pl->m_p_active_board = b;
        if (tapFrame(main, unitU(-200.0f), unitV(215.0f)) != 0) {
            bad |= 0x2000;
        }
        // swipes (the tabs in the game's order: 0 key items, 1 case, 2 map, 3 files): to the left
        // the map; B gives the row the focus, A then in the frame the row has it
        alignas(8) static u8 mapMem[sizeof(SsMapMain)], itemMem[sizeof(SsItemMain)];
        memset(mapMem, 0, sizeof mapMem);
        memset(itemMem, 0, sizeof itemMem);
        SsMapMain* fmap = (SsMapMain*) mapMem;
        SsItemMain* fitem = (SsItemMain*) itemMem;
        auto frame = [&](Widget<SUB_SCREEN>* cur) -> u64 {
            Key.trg = 0;
            re4_touch_sscrn(wk, cur, main, fitem, fmap, 0);
            return Key.trg;
        };
        Widget<SUB_SCREEN>* mapW = (Widget<SUB_SCREEN>*) fmap;
        Widget<SUB_SCREEN>* itemW = (Widget<SUB_SCREEN>*) fitem;
        static int wholeView;  // the map's whole view (MapEntire): swipes change the tab there
        fmap->entire = (MapEntire*) (void*) &wholeView;
        fmap->cur = (Widget<SUB_SCREEN>*) (void*) &wholeView;
        // on the row: the chosen tab highlighted 6 frames, A in the 7th
        auto rowA = [&](Widget<SUB_SCREEN>* cur) -> int {
            for (int i = 1; i <= 12; i++) {
                if (frame(cur) == kA) {
                    return i;
                }
            }
            return 0;
        };
        re4_core_swipe(1);
        bad |= frame(main) != kB ? 0x4000 : 0;
        main->state = 1;  // the row has the focus (SsPzzlMain after PieceSelect mode 2)
        bad |= rowA(main) != 7 || wk->menu_next != 2 ? 0x8000 : 0;
        main->state = 0;
        // the map shows; to the right: the case again, counted from the map (B: the map's view)
        bad |= frame(mapW) != 0 ? 0x10000 : 0;
        re4_core_swipe(-1);
        bad |= frame(mapW) != kB ? 0x10000 : 0;
        fmap->state = 1;
        bad |= rowA(mapW) != 7 || wk->menu_next != 1 ? 0x20000 : 0;
        fmap->state = 0;
        // the case shows; two quick swipes to the left: the files, not the map (the second counts
        // from the tab the first goes to, and keeps its B)
        bad |= frame(main) != 0 ? 0x40000 : 0;
        re4_core_swipe(1);
        bad |= frame(main) != kB ? 0x40000 : 0;
        re4_core_swipe(1);
        bad |= frame(main) != 0 ? 0x40000 : 0;
        main->state = 1;
        bad |= rowA(main) != 7 || wk->menu_next != 3 ? 0x80000 : 0;
        main->state = 0;
        // the files never show here: after 90 frames the case counts again; to the right the key
        // items, and a swipe to the right on the way there or from them: nothing beyond them
        for (int i = 0; i < 91; i++) {
            frame(main);
        }
        re4_core_swipe(-1);
        bad |= frame(main) != kB ? 0x100000 : 0;
        main->state = 1;
        bad |= rowA(main) != 7 || wk->menu_next != 0 ? 0x100000 : 0;
        main->state = 0;
        re4_core_swipe(-1);
        bad |= frame(main) != 0 ? 0x200000 : 0;
        bad |= frame(itemW) != 0 ? 0x200000 : 0;
        re4_core_swipe(-1);
        bad |= frame(itemW) != 0 ? 0x200000 : 0;
        // the zoomed map (MapRead): a swipe changes the tab there too (dragging the map was taken
        // out, device test 22.10.2026 21:22): B to the row, A with the files
        static int zoomedView;
        fmap->read = (MapRead*) (void*) &zoomedView;
        fmap->cur = (Widget<SUB_SCREEN>*) (void*) &zoomedView;
        for (int i = 0; i < 91; i++) {
            frame(mapW);
        }
        re4_core_swipe(1);
        bad |= frame(mapW) != kB ? 0x800000 : 0;
        fmap->state = 1;
        bad |= rowA(mapW) != 7 || wk->menu_next != 3 ? 0x800000 : 0;
        fmap->state = 0;
        for (int i = 0; i < 91; i++) {
            frame(main);
        }
        // from the case to the map: the case's B puts the highlight on the exit (PieceSelect,
        // menu_next 4); after cur->move, in that same frame, the map's tab gets it, A 6 frames on
        re4_core_swipe(1);
        bad |= frame(main) != kB ? 0x2000000 : 0;
        wk->menu_next = 4;
        main->state = 1;
        re4_touch_sscrn_moved(wk, main, main, fitem, fmap, 0);
        bad |= wk->menu_next != 2 ? 0x2000000 : 0;
        bad |= rowA(main) != 6 || wk->menu_next != 2 ? 0x2000000 : 0;
        main->state = 0;
        // after cur->move without a change on its way, or off the row: nothing
        wk->menu_next = 4;
        re4_touch_sscrn_moved(wk, main, main, fitem, fmap, 0);
        bad |= wk->menu_next != 4 ? 0x2000000 : 0;
        // a swipe while the chosen screen loads long (its init widget, 60 frames): the change goes
        // on from the tab chosen, its frames wait for the screen (logcat 20:48: a tab dropped
        // while the map loaded); B and A on the map
        static int initWidget;
        Widget<SUB_SCREEN>* loading = (Widget<SUB_SCREEN>*) (void*) &initWidget;
        for (int i = 0; i < 60; i++) {
            bad |= frame(loading) != 0 ? 0x4000000 : 0;
        }
        re4_core_swipe(-1);
        for (int i = 0; i < 60; i++) {
            bad |= frame(loading) != 0 ? 0x4000000 : 0;
        }
        bad |= frame(mapW) != kB ? 0x4000000 : 0;
        fmap->state = 1;
        bad |= rowA(mapW) != 7 || wk->menu_next != 1 ? 0x4000000 : 0;
        fmap->state = 0;
        // a swipe while a screen loads with nothing on its way (the cross chose it): kept, then
        // counted from that screen (the case): the map
        bad |= frame(main) != 0 ? 0x8000000 : 0;
        bad |= frame(loading) != 0 ? 0x8000000 : 0;
        re4_core_swipe(1);
        bad |= frame(loading) != 0 ? 0x8000000 : 0;
        bad |= frame(main) != kB ? 0x8000000 : 0;
        main->state = 1;
        bad |= rowA(main) != 7 || wk->menu_next != 2 ? 0x8000000 : 0;
        main->state = 0;
        for (int i = 0; i < 91; i++) {
            frame(main);
        }
        // a swipe while the sub screen closes (Loop 0): no keys, the tab forgotten; a tap neither
        re4_core_swipe(1);
        wk->Loop = 0;
        bad |= frame(main) != 0 ? 0x400000 : 0;
        wk->Loop = 1;
        bad |= frame(main) != 0 ? 0x400000 : 0;
        wk->Loop = 0;
        worldUv(sprayX, sprayY, &u, &v);
        if (tapFrame(main, u, v) != 0) {
            bad |= 0x400000;
        }
        wk->Loop = 1;
        // the presses for the key items and the files
        {
            u64 keys[16];
            int n = 0;
            re4_touch_item_keys(0, 0, 0, 0, keys, &n);
            bool ok = n == 1 && keys[0] == kA;
            re4_touch_item_keys(0, 1, -2, 0, keys, &n);
            ok = ok && n == 3 && keys[0] == 0x02000000ull && keys[1] == kLeft && keys[2] == kLeft;
            re4_touch_item_keys(1, 0, 3, 0, keys, &n);
            ok = ok && n == 4 && keys[0] == 0x01000000ull && keys[3] == 0x04000000ull;
            re4_touch_item_keys(0, 1, 1, 1, keys, &n);  // combining: only within the row
            ok = ok && n == 0;
            re4_touch_file_keys(0, 2, 4, keys, &n);  // category row: down into the list, 2 down, A
            ok = ok && n == 4 && keys[0] == 0x02000000ull && keys[2] == 0x02000000ull && keys[3] == kA;
            re4_touch_file_keys(1, 3, 1, keys, &n);  // the list: 2 up, A
            ok = ok && n == 3 && keys[0] == 0x01000000ull && keys[1] == 0x01000000ull && keys[2] == kA;
            bad |= ok ? 0 : 0x1000000;
        }
        // 1.1.2: an item dragged with a finger (runtime/menu_touch.cpp re4_touch_case_drag). The case's widgets never
        // run here (their code is in the Sscrn module): the game's answers are done by hand: X in PieceSelect picks the
        // item up (getPiece, PzzlThinking), the cross moves it (movePiece reads Key.rep), X in PzzlThinking puts it
        // down, combines or swaps (putPiece / cmbPiece / chgPiece, as PzzlThinking::move)
        {
            // the log of the taps and swipes above for runtime_tests.cpp (the log keeps only its last lines)
            re4_log_tail(gMenuTouchTail, (int) sizeof(gMenuTouchTail));
            alignas(16) static unsigned char thinkMem[sizeof(PzzlThinking)];
            memset(thinkMem, 0, sizeof(thinkMem));
            main->thinking = (PzzlThinking*) thinkMem;
            Widget<SUB_SCREEN>* thinkW = (Widget<SUB_SCREEN>*) thinkMem;
            const u64 kX = 0x00020000ull, kY = 0x00100000ull;
            u64 seen = 0;  // every key the drag gave
            u32 joyNext = 0;  // 1.1.4: the player's R / L / C stick (Joy trg) in the next frame
            u64 keyNext = 0;  // ... and his keys (Key trg, rep)
            auto cellUv = [&](int cx, int cy, f32* cu, f32* cv) {
                worldUv(-500.0f + 100.0f * cx + 50.0f, 300.0f - 100.0f * cy - 50.0f, cu, cv);
            };
            auto finger = [&](int phase, f32 fu, f32 fv) {
                re4_core_touch(phase == 3 ? 10.0f : fu + 4.0f + 2.0f * (f32) phase, fv);
            };
            // one frame of the sub screen and the game's answer to its keys
            auto gameFrame = [&]() -> u64 {
                Key.trg = Key.on = Key.rep = keyNext;
                Joy[0].trg = joyNext;
                keyNext = 0;
                joyNext = 0;
                re4_touch_sscrn(wk, main, main, 0, 0, 0);
                const u64 k = Key.trg | Key.rep;
                seen |= k;
                if (main->cur == sel && (k & kX) && pl->ptrPiece()) {
                    pl->getPiece();
                    main->cur = thinkW;
                } else if (main->cur == thinkW && (k & kX)) {
                    if (pl->putPiece()) {
                        main->cur = sel;
                    } else if (pl->cmbPiece(pl->m_p_active_board)) {
                        pl->rehash();
                        if (!pl->pieceInHand()) {
                            main->cur = sel;
                        }
                    } else {
                        pl->chgPiece(pl->m_p_active_board);
                    }
                } else if (main->cur == thinkW && ((k & kCrossKeys) || (Joy[0].trg & 0x00F00060u))) {
                    pl->movePiece();
                }
                return k;
            };
            auto sleepMs = [](int ms) {
                timespec t = {0, ms * 1000000L};
                nanosleep(&t, 0);
            };
            wk->open_flag = SS_OPEN_NORMAL;
            main->state = 0;
            main->cur = sel;
            sel->state = 0;
            pl->m_p_active_board = b;
            b->m_cur_x = 0;
            b->m_cur_y = 0;
            for (int i = 0; i < 91; i++) {
                gameFrame();  // the swipes' and taps' leftovers of the tests above
            }
            sleepMs(800);
            // a long press on the spray: nothing until the time is up, then the cursor on it and X
            f32 fu, fv;
            cellUv(sx, sy, &fu, &fv);
            finger(0, fu, fv);
            u64 k = gameFrame();
            bool held = false;
            if (k != 0) {
                bad |= 0x10000000;
            }
            for (int i = 0; i < 60 && !held; i++) {
                sleepMs(20);
                k = gameFrame();
                held = pl->pieceInHand() != 0;
            }
            if (!held || b->m_cur_x != sx || b->m_cur_y != sy || itemId(pl->pieceInHand()) != 0x05) {
                re4_log("  menutouch: drag: long press, held %d, cursor (%d %d)", held ? 1 : 0, (int) b->m_cur_x,
                        (int) b->m_cur_y);
                bad |= 0x10000000;
            }
            // the finger moves to (0 5): the item follows, one press a frame
            int tx = 0, ty = 5;
            cellUv(tx, ty, &fu, &fv);
            finger(1, fu, fv);
            for (int i = 0; i < 30; i++) {
                gameFrame();
            }
            pzlPiece* sp = pl->pieceInHand();
            int x0 = -1, y0 = -1, x1 = -1, y1 = -1;
            if (sp) {
                const int vx = (int) floorf(sp->ver0_x() + 0.01f), vy = (int) floorf(sp->ver0_y() + 0.01f);
                x0 = sp->size_x() > 0 ? vx : vx + sp->size_x() + 1;
                y0 = sp->size_y() > 0 ? vy : vy + sp->size_y() + 1;
                x1 = sp->size_x() > 0 ? vx + sp->size_x() : vx + 1;
                y1 = sp->size_y() > 0 ? vy + sp->size_y() : vy + 1;
            }
            if (!sp || !(tx >= x0 && tx < x1 && ty >= y0 && ty < y1)) {
                re4_log("  menutouch: drag: the spray covers (%d..%d %d..%d), want (%d %d)", x0, x1 - 1, y0, y1 - 1, tx, ty);
                bad |= 0x20000000;
            }
            // lifted on an empty place: X puts it down there
            finger(2, fu, fv);
            for (int i = 0; i < 6; i++) {
                gameFrame();
            }
            if (pl->pieceInHand() || main->cur != sel || itemId(b->getPiece(tx, ty)) != 0x05) {
                re4_log("  menutouch: drag: after the drop in hand 0x%02x, (%d %d) holds 0x%02x", itemId(pl->pieceInHand()),
                        tx, ty, itemId(b->getPiece(tx, ty)));
                bad |= 0x40000000;
            }
            {
                static char tail[24 * 130];
                re4_log_tail(tail, (int) sizeof(tail));
                const char* want[] = {"touch: case: long press on item 0x05 at (", "): X picks it up",
                                      "touch: case: finger lifted on (0 5) of the case: X puts item 0x05 down",
                                      "touch: case: item placed"};
                for (const char* w : want) {
                    if (!strstr(tail, w)) {
                        re4_log("  menutouch: drag: missing \"%s\"", w);
                        bad |= 0x40000000;
                    }
                }
            }
            // the handgun long-pressed and dropped onto the spray: swapped as with a controller (the spray in hand)
            int hx = -1, hy = -1;
            for (int cy = 0; cy < b->size_y() && hx < 0; cy++) {
                for (int cx = 0; cx < b->size_x() && hx < 0; cx++) {
                    if (itemId(b->getPiece(cx, cy)) == 0x23) {
                        hx = cx;
                        hy = cy;
                    }
                }
            }
            sleepMs(800);
            cellUv(hx, hy, &fu, &fv);
            finger(0, fu, fv);
            held = false;
            for (int i = 0; i < 60 && !held; i++) {
                sleepMs(20);
                gameFrame();
                held = pl->pieceInHand() != 0;
            }
            cellUv(tx, ty, &fu, &fv);
            finger(1, fu, fv);
            for (int i = 0; i < 30; i++) {
                gameFrame();
            }
            finger(2, fu, fv);
            for (int i = 0; i < 6; i++) {
                gameFrame();
            }
            const bool swapped = held && itemId(pl->pieceInHand()) == 0x05;
            if (!swapped) {
                re4_log("  menutouch: drag: swap, held %d, in hand 0x%02x", held ? 1 : 0, itemId(pl->pieceInHand()));
                bad |= 0x80000000;
            }
            // the spray in hand (as after the swap): a finger on it drags it at once (no long press), to the far
            // corner (8 6): a place it does not fit there stays in hand, nothing forced
            sleepMs(800);
            if (pl->pieceInHand()) {
                int ix0, iy0, ix1, iy1;
                pzlPiece* ip = pl->pieceInHand();
                const int vx = (int) floorf(ip->ver0_x() + 0.01f), vy = (int) floorf(ip->ver0_y() + 0.01f);
                ix0 = ip->size_x() > 0 ? vx : vx + ip->size_x() + 1;
                iy0 = ip->size_y() > 0 ? vy : vy + ip->size_y() + 1;
                (void) ix1;
                (void) iy1;
                cellUv(ix0, iy0, &fu, &fv);
                finger(0, fu, fv);
                const u64 first = gameFrame();
                cellUv(b->size_x() - 1, b->size_y() - 1, &fu, &fv);
                finger(1, fu, fv);
                u64 moved = first;
                for (int i = 0; i < 30; i++) {
                    moved |= gameFrame();
                }
                finger(2, fu, fv);
                for (int i = 0; i < 6; i++) {
                    gameFrame();
                }
                if (!(moved & kCrossKeys)) {
                    re4_log("  menutouch: drag: the item in hand did not move at once");
                    bad |= 0x08000000;
                }
            }
            // the cells of an item: [x0, x1) x [y0, y1)
            auto boxOf = [](pzlPiece* ip, int* x0, int* y0, int* x1, int* y1) {
                const int vx = (int) floorf(ip->ver0_x() + 0.01f), vy = (int) floorf(ip->ver0_y() + 0.01f);
                *x0 = ip->size_x() > 0 ? vx : vx + ip->size_x() + 1;
                *x1 = ip->size_x() > 0 ? vx + ip->size_x() : vx + 1;
                *y0 = ip->size_y() > 0 ? vy : vy + ip->size_y() + 1;
                *y1 = ip->size_y() > 0 ? vy + ip->size_y() : vy + 1;
            };
            // a finger from (fx fy) to (tx2 ty2), held and lifted: frames until it is done
            auto fingerDrag = [&](int fx, int fy, int tx2, int ty2, bool longPress) {
                sleepMs(800);
                for (int i = 0; i < 3; i++) {
                    gameFrame();
                }
                cellUv(fx, fy, &fu, &fv);
                finger(0, fu, fv);
                gameFrame();
                for (int i = 0; longPress && i < 60 && !pl->pieceInHand(); i++) {
                    sleepMs(20);
                    gameFrame();
                }
                cellUv(tx2, ty2, &fu, &fv);
                finger(1, fu, fv);
                for (int i = 0; i < 30; i++) {
                    gameFrame();
                }
                finger(2, fu, fv);
                for (int i = 0; i < 50; i++) {
                    gameFrame();
                }
            };
            // a place the game refuses (the handgun over the ammo and the spray): it stays in hand, nothing forced
            auto findItem = [&](unsigned id) -> pzlPiece* {
                for (int cy = 0; cy < b->size_y(); cy++) {
                    for (int cx = 0; cx < b->size_x(); cx++) {
                        if (itemId(b->getPiece(cx, cy)) == id) {
                            return b->getPiece(cx, cy);
                        }
                    }
                }
                return 0;
            };
            {
                pzlPiece* ammo = findItem(0x20);
                pzlPiece* spray = findItem(0x05);
                pzlPiece* gun = findItem(0x23);
                if (!ammo || !spray || !gun) {
                    re4_log("  menutouch: drag: ammo %d spray %d handgun %d", ammo ? 1 : 0, spray ? 1 : 0, gun ? 1 : 0);
                    bad |= 0x02000000;
                } else {
                    int ax0, ay0, ax1, ay1, x0, y0, x1, y1;
                    boxOf(ammo, &ax0, &ay0, &ax1, &ay1);
                    // the spray (upright, two high) under the ammo's left cell first: a place the game takes
                    boxOf(spray, &x0, &y0, &x1, &y1);
                    const int sy = ay1 + 2 <= b->size_y() ? ay1 : ay0 - 2;
                    fingerDrag(x0, y0, ax0, sy, true);
                    if (itemId(b->getPiece(ax0, sy)) != 0x05 || pl->pieceInHand()) {
                        re4_log("  menutouch: drag: the spray not under the ammo at (%d %d)", ax0, sy);
                        bad |= 0x02000000;
                    }
                    // the handgun (three by two) over both, held by its top left cell
                    boxOf(gun, &x0, &y0, &x1, &y1);
                    const int gw = x1 - x0, gh = y1 - y0;
                    int gx = ax0 + gw > b->size_x() ? b->size_x() - gw : ax0;
                    int gy = sy < ay0 ? sy : ay0;
                    gy = gy + gh > b->size_y() ? b->size_y() - gh : gy;
                    fingerDrag(x0, y0, gx, gy, true);
                    if (itemId(pl->pieceInHand()) != 0x23 || main->cur != thinkW) {
                        re4_log("  menutouch: drag: handgun over (%d %d) (ammo at (%d %d), spray at (%d %d)): in hand 0x%02x, "
                                "want the handgun still held", gx, gy, ax0, ay0, ax0, sy, itemId(pl->pieceInHand()));
                        bad |= 0x02000000;
                    }
                }
            }
            // the placement screen (an item just picked up, open_flag PZZL): the item in hand follows the finger and
            // goes down with X; never B or Y (they would leave it lying), never let go of
            if (pl->pieceInHand()) {
                wk->open_flag = SS_OPEN_PZZL;
                const u64 seenBefore = seen;
                seen = 0;
                int x0, y0, x1, y1;
                boxOf(pl->pieceInHand(), &x0, &y0, &x1, &y1);
                const unsigned held = itemId(pl->pieceInHand());
                int ex = -1, ey = -1;  // an empty place of the item's size
                for (int cy = 0; cy + (y1 - y0) <= b->size_y() && ex < 0; cy++) {
                    for (int cx = 0; cx + (x1 - x0) <= b->size_x() && ex < 0; cx++) {
                        bool empty = true;
                        for (int yy = cy; yy < cy + (y1 - y0); yy++) {
                            for (int xx = cx; xx < cx + (x1 - x0); xx++) {
                                empty = empty && !b->getPiece(xx, yy);
                            }
                        }
                        if (empty) {
                            ex = cx;
                            ey = cy;
                        }
                    }
                }
                fingerDrag(x0, y0, ex, ey, false);
                pzlPiece* there = b->getPiece(ex, ey);
                if ((seen & (kB | kY)) || itemId(there) != held || pl->pieceInHand()) {
                    re4_log("  menutouch: drag: placement screen: keys 0x%llx, (%d %d) holds 0x%02x, in hand 0x%02x",
                            (unsigned long long) seen, ex, ey, itemId(there), itemId(pl->pieceInHand()));
                    bad |= 0x01000000;
                }
                seen |= seenBefore;
                wk->open_flag = SS_OPEN_NORMAL;
            } else {
                re4_log("  menutouch: drag: placement screen: nothing in hand to test with");
                bad |= 0x01000000;
            }
            // 1.1.4 (a user's report: dragging with a finger and pressing L at once): the handgun (three by two, its
            // centre moves half a cell when it turns) long-pressed and held
            for (int i = 0; i < 4 && pl->pieceInHand(); i++) {
                pl->relPiece();
            }
            if (pzlPiece* gun = findItem(0x23)) {
                int x0, y0, x1, y1;
                boxOf(gun, &x0, &y0, &x1, &y1);
                sleepMs(800);
                for (int i = 0; i < 3; i++) {
                    gameFrame();
                }
                cellUv(x0, y0, &fu, &fv);
                finger(0, fu, fv);
                gameFrame();
                for (int i = 0; i < 60 && !pl->pieceInHand(); i++) {
                    sleepMs(20);
                    gameFrame();
                }
                for (int i = 0; i < 5; i++) {
                    gameFrame();
                }
                pzlPiece* g = pl->pieceInHand();
                if (itemId(g) != 0x23) {
                    re4_log("  menutouch: turn: the handgun not in hand (0x%02x)", itemId(g));
                    bad |= 0x00800000;
                } else {
                    // a. R with the finger still, the handgun at the case's corner: the item turns once; the game's grid
                    // and the case's edge may want it back by up to a cell (half a cell when its width and height swap),
                    // then it stays: never to and fro (before: left, right, left ... every frame), inside the case
                    const int o0 = g->m_orientation;
                    joyNext = 0x20;
                    u64 k = gameFrame();
                    const f32 px = g->m_pos_x, py = g->m_pos_y;
                    u64 last = 0, settle = 0;
                    int presses = 0, flips = 0;
                    for (int i = 0; i < 10; i++) {
                        const u64 fk = gameFrame() & kCrossKeys;
                        presses += fk ? 1 : 0;
                        flips += ((fk | last) & 0x0C000000ull) == 0x0C000000ull ||
                                         ((fk | last) & 0x03000000ull) == 0x03000000ull
                                     ? 1
                                     : 0;
                        if (i >= 3) {
                            settle |= fk;
                        }
                        last = fk;
                    }
                    int a0, b0, a1, b1;
                    boxOf(g, &a0, &b0, &a1, &b1);
                    const bool inside = a0 >= 0 && b0 >= 0 && a1 <= b->size_x() && b1 <= b->size_y();
                    if (g->m_orientation == o0 || (k & kCrossKeys) || presses > 2 || flips || settle || !inside ||
                        fabsf(g->m_pos_x - px) > 1.0f || fabsf(g->m_pos_y - py) > 1.0f) {
                        re4_log("  menutouch: turn: still finger: orientation %d -> %d, keys 0x%llx, %d presses, %d to and "
                                "fro, after frame 3 0x%llx, centre (%.1f %.1f) -> (%.1f %.1f), cells (%d..%d %d..%d)", o0,
                                g->m_orientation, (unsigned long long) k, presses, flips, (unsigned long long) settle,
                                (double) px, (double) py, (double) g->m_pos_x, (double) g->m_pos_y, a0, a1 - 1, b0, b1 - 1);
                        bad |= 0x00800000;
                    }
                    // b. the finger a cell on and L in the same frame: the turn is not lost, then the item follows
                    int fx = -1, fy = -1;
                    {
                        boxOf(g, &a0, &b0, &a1, &b1);
                        fx = a1 < b->size_x() ? a1 : a0 - 1;
                        fy = b0;
                    }
                    const int o1 = g->m_orientation;
                    cellUv(fx, fy, &fu, &fv);
                    finger(1, fu, fv);
                    joyNext = 0x40;
                    gameFrame();
                    const int o2 = g->m_orientation;
                    for (int i = 0; i < 30; i++) {
                        gameFrame();
                    }
                    boxOf(g, &a0, &b0, &a1, &b1);
                    if (o2 == o1 || !(fx >= a0 && fx < a1 && fy >= b0 && fy < b1)) {
                        re4_log("  menutouch: turn: with a move: orientation %d -> %d, item (%d..%d %d..%d), finger (%d %d)",
                                o1, o2, a0, a1 - 1, b0, b1 - 1, fx, fy);
                        bad |= 0x00800000;
                    }
                    // c. the C stick (the look zone under the finger) while it drags: no mirror, no C stick press
                    const int o3 = g->m_orientation;
                    seen = 0;
                    for (int i = 0; i < 4; i++) {
                        joyNext = 0x00C00000u;
                        keyNext = 0x00400000ull;
                        gameFrame();
                    }
                    if (g->m_orientation != o3 || (seen & 0x00F00000ull)) {
                        re4_log("  menutouch: turn: C stick while dragged: orientation %d -> %d, keys 0x%llx", o3,
                                g->m_orientation, (unsigned long long) seen);
                        bad |= 0x00800000;
                    }
                    // d. lifted, R right after: no turn before the X (the item goes down as it was, or stays in hand
                    // unturned)
                    const int o4 = g->m_orientation;
                    finger(2, fu, fv);
                    pzlPiece* down = g;
                    for (int i = 0; i < 6; i++) {
                        joyNext = 0x20;
                        keyNext = 0x00400000ull;
                        gameFrame();
                    }
                    if (down->m_orientation != o4) {
                        re4_log("  menutouch: turn: R after the lift: orientation %d -> %d", o4, down->m_orientation);
                        bad |= 0x00800000;
                    }
                    static char tail[24 * 130];
                    re4_log_tail(tail, (int) sizeof(tail));
                    if (!strstr(tail, "touch: case: item 0x23 turned while dragged")) {
                        re4_log("  menutouch: turn: missing \"item 0x23 turned while dragged\"");
                        bad |= 0x00800000;
                    }
                }
            } else {
                re4_log("  menutouch: turn: no handgun in the case");
                bad |= 0x00800000;
            }
            // never B or Y
            if (seen & (kB | kY)) {
                re4_log("  menutouch: drag: B or Y given (keys 0x%llx)", (unsigned long long) seen);
                bad |= 0x08000000;
            }
            // a short tap still the old tap (the cursor moves), and a swipe still changes the tab
            // the item in hand back into the case (the controller's B), or else put down on the first place it fits
            for (int i = 0; i < 4 && pl->pieceInHand(); i++) {
                pl->relPiece();
            }
            for (int cy = 0; cy < b->size_y() && pl->pieceInHand(); cy++) {
                for (int cx = 0; cx < b->size_x() && pl->pieceInHand(); cx++) {
                    pzlPiece* ip = pl->pieceInHand();
                    ip->m_pos_x = cx + 0.5f * (f32) (ip->size_x() < 0 ? -ip->size_x() : ip->size_x());
                    ip->m_pos_y = cy + 0.5f * (f32) (ip->size_y() < 0 ? -ip->size_y() : ip->size_y());
                    pl->putPiece();
                }
            }
            if (pl->pieceInHand()) {
                re4_log("  menutouch: drag: item 0x%02x still in hand at the end", itemId(pl->pieceInHand()));
                bad |= 0x04000000;
                main->thinking = 0;
                pl->quit();
                return bad;
            }
            main->cur = sel;
            sleepMs(800);
            for (int i = 0; i < 5; i++) {
                gameFrame();
            }
            // an empty cell away from the cursor: the finger's down and lift there, then its tap
            int ex = -1, ey = -1;
            for (int cy = b->size_y() - 1; cy >= 0 && ex < 0; cy--) {
                for (int cx = 0; cx < b->size_x() && ex < 0; cx++) {
                    if (!b->getPiece(cx, cy) && (cx != b->m_cur_x || cy != b->m_cur_y)) {
                        ex = cx;
                        ey = cy;
                    }
                }
            }
            cellUv(ex, ey, &fu, &fv);
            finger(0, fu, fv);
            finger(2, fu, fv);
            if (re4_touch_case_swallow() || tapFrame(main, fu + 2.0f, fv) != 0 || b->m_cur_x != ex || b->m_cur_y != ey) {
                re4_log("  menutouch: drag: the short tap did not move the cursor to (%d %d): (%d %d)", ex, ey,
                        (int) b->m_cur_x, (int) b->m_cur_y);
                bad |= 0x04000000;
            }
            re4_core_swipe(1);
            if (gameFrame() != kB) {
                re4_log("  menutouch: drag: the swipe gave no B");
                bad |= 0x04000000;
            }
            for (int i = 0; i < 91; i++) {
                gameFrame();
            }
            main->thinking = 0;
        }
        pl->quit();
    }
    SubScreenWk = keepWk;
    Key = keepKey;
    pG->Camera = keepCam;
    PSMTXCopy(keepScrn, IDSystem::m_scrn_mat);
    if (!keepSeStop) {
        DbgFlagOff(pG, DBG_SE_STOP);
    }
    ItemMgr.m_pItem = keepItems;
    ItemMgr.m_array_num = keepNum;
    pG->pl_type = keepType;
    return bad;
}

extern "C" void re4_trace_snd_look(int reset, unsigned out[3]);
extern "C" void re4_trace_sections(unsigned n);
extern u32 proc_tick[32];
extern const char* proc_name[32];
extern int proc_tick_idx_bak;

// The frame's sections (patch 0108, state_trace.cpp): 600 frames of 1 ms setup, 2 ms logic, 5 ms
// drawing, 3 ms rest, 1 ms frame end and 21.3 ms waiting give one line with those averages; a
// frame outside a room or without the scheduler's marks counts not. Bits: each failed case.
extern "C" int re4probe_frame_sections(void)
{
    u32 keepTick[32];
    const char* keepName[32];
    memcpy(keepTick, proc_tick, sizeof keepTick);
    memcpy(keepName, proc_name, sizeof keepName);
    const int keepIdx = proc_tick_idx_bak;
    const u8 keepStep = pG->Rno0;
    const u16 keepRoom = pG->room_id;
    const u32 ms = 40500;  // OSGetTick per millisecond
    proc_tick[4] = 1 * ms;
    proc_tick[5] = 3 * ms;
    proc_tick[6] = 8 * ms;
    proc_tick[2] = 11 * ms;
    proc_tick[3] = 12 * ms;
    proc_tick[0] = 33 * ms + ms / 3;
    proc_name[5] = "TaskScheduler";
    proc_name[6] = "SndWatcher";
    proc_tick_idx_bak = 2;
    pG->room_id = 0x105;
    pG->Rno0 = 2;  // not in a room: not counted
    for (unsigned i = 0; i < 700; i++) {
        re4_trace_sections(i);
    }
    pG->Rno0 = 3;
    for (unsigned i = 0; i < 600; i++) {
        re4_trace_sections(1000 + i);
    }
    // play's marks (0.99.8: the line never came with them): EmMgr.move inside the scheduler, objTrans in Trans
    proc_tick[5] = 2 * ms;
    proc_tick[6] = 3 * ms;
    proc_tick[7] = 6 * ms;
    proc_tick[8] = 8 * ms;
    proc_name[5] = "EmMgr.move";
    proc_name[6] = "TaskScheduler";
    proc_name[7] = "objTrans";
    proc_name[8] = "SndWatcher";
    proc_tick_idx_bak = 4;
    pG->room_id = 0x106;
    for (unsigned i = 0; i < 600; i++) {
        re4_trace_sections(2000 + i);
    }
    memcpy(proc_tick, keepTick, sizeof keepTick);
    memcpy(proc_name, keepName, sizeof keepName);
    proc_tick_idx_bak = keepIdx;
    pG->Rno0 = keepStep;
    pG->room_id = keepRoom;
    return 0;
}

// The sound driver's request bank (patch 0107: 256 slots) and its count before an audio frame
// (state_trace.cpp): 70 requests are over the GameCube's 64, a full bank counts as full; the
// game refuses the 257th. Bits: each failed case.
extern "C" int re4probe_snd_bank(void)
{
    int bad = 0;
    static SND_REQ keep[SND_REQ_BANK_MAX][SND_REQ_MAX];
    memcpy(keep, Snd_req_work, sizeof keep);
    const s32 keepPush = Snd_ctrl_work.req_push_idx;
    const s32 keepReset = Snd_ctrl_work.reset_flag;
    bad |= SND_REQ_MAX == 256 ? 0 : 1;
    memset(Snd_req_work, 0, sizeof Snd_req_work);
    Snd_ctrl_work.req_push_idx = 1;
    Snd_ctrl_work.reset_flag = 0;
    unsigned c[3];
    for (int i = 0; i < 70; i++) {
        Snd_req_work[1][i].be_flag = 1;
    }
    Snd_req_work[0][0].be_flag = 1;  // the other bank does not count
    re4_trace_snd_look(1, c);
    bad |= c[0] == 70 && c[1] == 1 && c[2] == 0 ? 0 : 2;
    int opened = 0;
    while (SND_REQ* r = Snd_open_req_work()) {
        r->be_flag = 1;
        opened++;
    }
    bad |= opened == SND_REQ_MAX - 70 ? 0 : 4;
    re4_trace_snd_look(0, c);
    bad |= c[0] == SND_REQ_MAX && c[1] == 2 && c[2] == 1 ? 0 : 8;
    memcpy(Snd_req_work, keep, sizeof keep);
    Snd_ctrl_work.req_push_idx = keepPush;
    Snd_ctrl_work.reset_flag = keepReset;
    return bad;
}

// The menu screens without in-between pictures (runtime/picture.cpp re4_picture_still): a sub
// screen, a memory card screen, the tool menu or a result screen (an id table of class IDC_TITLE in
// the main loop; here an empty one: the flag only, no units). Bits: each failed case.
extern "C" int re4probe_picture_still(void)
{
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0, keepCard = SysFlagChk(pG, SYS_TYPEWRITER) != 0;
    const int keepTool = DbgFlagChk(pG, DBG_TEST_MODE) != 0;
    const u8 keepStep = pG->Rno0;
    int bad = 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    SysFlagOff(pG, SYS_TYPEWRITER);
    DbgFlagOff(pG, DBG_TEST_MODE);
    bad |= re4_picture_still() ? 1 : 0;
    StaFlagOn(pG, STA_SUB_SCRN);
    bad |= re4_picture_still() ? 0 : 2;
    StaFlagOff(pG, STA_SUB_SCRN);
    SysFlagOn(pG, SYS_TYPEWRITER);
    bad |= re4_picture_still() ? 0 : 4;
    SysFlagOff(pG, SYS_TYPEWRITER);
    DbgFlagOn(pG, DBG_TEST_MODE);
    bad |= re4_picture_still() ? 0 : 8;
    DbgFlagOff(pG, DBG_TEST_MODE);
    // a result screen: only in the main loop; a result table the game holds now is left as it is
    if (!IdSys.setCk(IDC_TITLE)) {
        static const ID_FILE_HEADER empty = { { '2', '.', '0', '0' }, 0, 0, { 0, 0 } };
        pG->Rno0 = 3;
        bad |= re4_picture_still() ? 0x10 : 0;
        IdSys.set((ID_FILE_HEADER*) &empty, 0xFF, IDC_TITLE, 0x13, 6, 0);
        bad |= re4_picture_still() ? 0 : 0x20;
        pG->Rno0 = 2;
        bad |= re4_picture_still() ? 0x40 : 0;
        IdSys.kill(0xFF, IDC_TITLE);
        pG->Rno0 = 3;
        bad |= re4_picture_still() ? 0x80 : 0;
        // the option screen of START (gameOption)
        pG->Rno0 = 6;
        bad |= re4_picture_still() ? 0 : 0x100;
        pG->Rno0 = keepStep;
    }
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    if (keepCard) {
        SysFlagOn(pG, SYS_TYPEWRITER);
    }
    if (keepTool) {
        DbgFlagOn(pG, DBG_TEST_MODE);
    }
    return bad;
}

// The picture format "4:3 without bars" (patch 0105, runtime/picture.cpp): open only with the
// switch on, in the main loop, without sub screen and event. Bits: each failed case.
extern "C" int re4probe_letterbox(void)
{
    const u8 keepStep = pG->Rno0;
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0, keepEvent = StaFlagChk(pG, STA_EVENT) != 0;
    int bad = 0;
    pG->Rno0 = 3;
    StaFlagOff(pG, STA_SUB_SCRN);
    StaFlagOff(pG, STA_EVENT);
    re4_core_set_letterbox(0);
    bad |= re4_letterbox_open() ? 1 : 0;
    re4_core_set_letterbox(1);
    bad |= re4_letterbox_open() ? 0 : 2;
    StaFlagOn(pG, STA_EVENT);
    bad |= re4_letterbox_open() ? 4 : 0;
    StaFlagOff(pG, STA_EVENT);
    StaFlagOn(pG, STA_SUB_SCRN);
    bad |= re4_letterbox_open() ? 8 : 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    pG->Rno0 = 2;
    bad |= re4_letterbox_open() ? 0x10 : 0;
    // the HUD's letterbox units (IDC_CINESCO, Cockpit::roomInit): hidden while open, back after
    if (!IdSys.setCk(IDC_CINESCO)) {
        static const ID_FILE_HEADER empty = { { '2', '.', '0', '0' }, 0, 0, { 0, 0 } };
        IdSys.set((ID_FILE_HEADER*) &empty, 0xFF, IDC_CINESCO, 0x13, 0, 0);
        pG->Rno0 = 3;
        bad |= re4_letterbox_frame() ? 0 : 0x20;
        pG->Rno0 = 2;
        bad |= re4_letterbox_frame() ? 0x40 : 0;
        IdSys.kill(0xFF, IDC_CINESCO);
    }
    re4_core_set_letterbox(0);
    pG->Rno0 = keepStep;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    if (keepEvent) {
        StaFlagOn(pG, STA_EVENT);
    }
    return bad;
}

extern "C" void re4_core_gyro(float yaw, float pitch);
extern "C" void re4_core_aim_turn(float yaw, float pitch);

// Gyro aiming with the harpoon in the boat of the Del Lago fight (runtime/gyro.cpp): a fake Leon
// aiming it (pl0f routine 0/0xF/3, step 3) on a fake boat; the yaw moves the sight across
// (m_BoatPlDir, positive left), the pitch up (m_Blend), the boat turns at the sight's limit; not
// while he only stands up to aim (step 1), in the mouth chance's aim (0xA, step 3) again. Bits:
// each failed case.
extern "C" int re4probe_gyro_boat(void)
{
    cPlayer* keepPl = pPL;
    const u8 keepStep = pG->Rno0;
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0, keepEvent = StaFlagChk(pG, STA_EVENT) != 0;

    cPlayer* pl = (cPlayer*) (unsigned long) 0x82E40000ul;
    memset((void*) pl, 0, sizeof(cPlayer));
    cEm* boat = (cEm*) (unsigned long) 0x82E20000ul;
    memset((void*) boat, 0, sizeof(cEm));
    pl->m_pBoat = boat;
    pl->r_no_0 = 0;
    pl->r_no_1 = 0xF;
    pl->r_no_2 = 3;
    pl->r_no_3 = 3;
    pPL = pl;
    pG->Rno0 = 3;
    StaFlagOff(pG, STA_SUB_SCRN);
    StaFlagOff(pG, STA_EVENT);

    PADStatus pads[4];
    int bad = 0;
    auto near = [](float a, float b) { return a - b < 1e-4f && b - a < 1e-4f; };
    const float step = 0.35f / 30.0f;  // the gain per frame and rad/s

    // turned 1 rad/s left and 0.5 rad/s up for one frame
    re4_core_gyro(1.0f, 0.5f);
    PADRead(pads);
    bad |= !near(pl->m_BoatPlDir, step) ? 1 : 0;
    bad |= !near(pl->m_Blend / 1251.6454f, 0.5f * step) ? 2 : 0;
    bad |= boat->ang.y != 0.0f ? 4 : 0;
    // far to the right: the sight stops at its limit, the boat turns on
    for (int i = 0; i < 60; i++) {
        re4_core_gyro(-3.0f, 0.0f);
        PADRead(pads);
    }
    bad |= !near(pl->m_BoatPlDir, -0.3926991f) ? 8 : 0;
    bad |= !(boat->ang.y < -0.5f) ? 0x10 : 0;
    // far up: m_Blend at 255
    for (int i = 0; i < 60; i++) {
        re4_core_gyro(0.0f, 3.0f);
        PADRead(pads);
    }
    bad |= pl->m_Blend != 255.0f ? 0x20 : 0;
    // standing up to aim (step 1): nothing moves
    pl->r_no_3 = 1;
    const float dir = pl->m_BoatPlDir, blend = pl->m_Blend;
    re4_core_gyro(1.0f, -1.0f);
    PADRead(pads);
    bad |= pl->m_BoatPlDir != dir || pl->m_Blend != blend ? 0x40 : 0;
    // the mouth chance's aim (0xA, step 3): moves again
    pl->r_no_2 = 0xA;
    pl->r_no_3 = 3;
    re4_core_gyro(1.0f, -1.0f);
    PADRead(pads);
    bad |= !(pl->m_BoatPlDir > dir) || !(pl->m_Blend < blend) ? 0x80 : 0;
    // a sub screen open: nothing
    StaFlagOn(pG, STA_SUB_SCRN);
    const float dir2 = pl->m_BoatPlDir;
    re4_core_gyro(1.0f, 0.0f);
    PADRead(pads);
    bad |= pl->m_BoatPlDir != dir2 ? 0x100 : 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    re4_core_gyro(0.0f, 0.0f);
    // swipe aiming (re4_core_aim_turn): the angles of two swipes added up, turned at the next frame as
    // they are (no gain), then nothing more while the finger stands
    pl->m_BoatPlDir = 0.0f;
    pl->m_Blend = 0.0f;
    re4_core_aim_turn(0.05f, 0.01f);
    re4_core_aim_turn(0.05f, 0.01f);
    PADRead(pads);
    bad |= !near(pl->m_BoatPlDir, 0.1f) || !near(pl->m_Blend / 1251.6454f, 0.02f) ? 0x200 : 0;
    PADRead(pads);
    bad |= !near(pl->m_BoatPlDir, 0.1f) ? 0x400 : 0;
    // a swipe while a sub screen is open is gone, not turned later
    StaFlagOn(pG, STA_SUB_SCRN);
    re4_core_aim_turn(0.05f, 0.0f);
    PADRead(pads);
    StaFlagOff(pG, STA_SUB_SCRN);
    PADRead(pads);
    bad |= !near(pl->m_BoatPlDir, 0.1f) ? 0x800 : 0;

    pPL = keepPl;
    pG->Rno0 = keepStep;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    if (keepEvent) {
        StaFlagOn(pG, STA_EVENT);
    }
    return bad;
}

// Swipe aiming in the knife stance (runtime/gyro.cpp, 0.99.9): a fake Leon holding the knife (routine 0/0xB/1)
// turns by a swipe as the gun does (the body's yaw, m3r with the sway's centre cPlWep::pitch), slashing (0/0xB/2)
// too; not while he puts it away (0/0xB/3), not by the gyro, not in a sub screen. Bits: each failed case.
extern "C" int re4probe_aim_knife(void)
{
    cPlayer* keepPl = pPL;
    const u8 keepStep = pG->Rno0;
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0, keepEvent = StaFlagChk(pG, STA_EVENT) != 0;
    const f32 keepM3r = m3r;

    cPlayer* pl = (cPlayer*) (unsigned long) 0x82E40000ul;
    memset((void*) pl, 0, sizeof(cPlayer));
    cPlWep* wep = (cPlWep*) (unsigned long) 0x82E30000ul;
    memset((void*) wep, 0, sizeof(cPlWep));
    pl->Wep = wep;
    pl->r_no_0 = 0;
    pl->r_no_1 = 0xB;
    pl->r_no_2 = 1;
    pl->r_no_3 = 1;
    pPL = pl;
    pG->Rno0 = 3;
    StaFlagOff(pG, STA_SUB_SCRN);
    StaFlagOff(pG, STA_EVENT);
    m3r = 0.0f;

    PADStatus pads[4];
    int bad = 0;
    auto near = [](float a, float b) { return a - b < 1e-4f && b - a < 1e-4f; };
    const float kPi = 3.14159265f;

    // holding the knife: two swipes added up, turned at the next frame
    re4_core_aim_turn(0.05f, 0.05f);
    re4_core_aim_turn(0.05f, 0.05f);
    PADRead(pads);
    bad |= !near(pl->ang.y, 0.1f) ? 1 : 0;
    bad |= !near((f32) m3r, 0.1f / (kPi / 4.0f)) ? 2 : 0;
    bad |= !near(wep->pitch, 0.1f / (kPi / 4.0f) * (kPi / 2.0f)) ? 4 : 0;
    // slashing: turns too
    pl->r_no_2 = 2;
    re4_core_aim_turn(-0.2f, 0.0f);
    PADRead(pads);
    bad |= !near(pl->ang.y, -0.1f) ? 8 : 0;
    // putting it away: nothing
    pl->r_no_2 = 3;
    re4_core_aim_turn(0.3f, 0.3f);
    PADRead(pads);
    bad |= !near(pl->ang.y, -0.1f) || !near((f32) m3r, 0.1f / (kPi / 4.0f)) ? 0x10 : 0;
    // the gyro leaves the knife alone
    pl->r_no_2 = 1;
    re4_core_gyro(3.0f, 3.0f);
    PADRead(pads);
    re4_core_gyro(0.0f, 0.0f);
    bad |= !near(pl->ang.y, -0.1f) ? 0x20 : 0;
    // a sub screen: the swipe is gone
    StaFlagOn(pG, STA_SUB_SCRN);
    re4_core_aim_turn(0.3f, 0.0f);
    PADRead(pads);
    StaFlagOff(pG, STA_SUB_SCRN);
    PADRead(pads);
    bad |= !near(pl->ang.y, -0.1f) ? 0x40 : 0;
    // pitch at its limit (m3r -1 .. 1)
    re4_core_aim_turn(0.0f, 5.0f);
    PADRead(pads);
    bad |= !near((f32) m3r, 1.0f) ? 0x80 : 0;

    m3r = keepM3r;
    pPL = keepPl;
    pG->Rno0 = keepStep;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    if (keepEvent) {
        StaFlagOn(pG, STA_EVENT);
    }
    return bad;
}

extern "C" void re4_core_slash(float tilt);
extern "C" void re4_core_slash(float tilt);

// The knife by a swipe (runtime/knife_swipe.cpp): the buttons it adds to the pad (pad.cpp
// re4_pad_add) frame by frame, while the probe moves a fake Leon through the knife routine the way
// pl_knife.cpp would. Bits: each failed case.
extern "C" int re4probe_knife_swipe(void)
{
    const u16 kL = 0x0040, kLA = 0x0140;
    cPlayer* keepPl = pPL;
    const u8 keepStep = pG->Rno0, keepType = pG->pl_type;
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0, keepEvent = StaFlagChk(pG, STA_EVENT) != 0;
    const int keepKnifeKey = pSys && CfgFlagChk(pSys, CFG_KNIFE_MODE);
    const f32 keepM3r = m3r;

    cPlayer* pl = (cPlayer*) (unsigned long) 0x82E40000ul;
    memset((void*) pl, 0, sizeof(cPlayer));
    cPlWep* wep = (cPlWep*) (unsigned long) 0x82E30000ul;
    memset((void*) wep, 0, sizeof(cPlWep));
    pl->Wep = wep;
    pPL = pl;
    pG->Rno0 = 3;
    pG->pl_type = 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    StaFlagOff(pG, STA_EVENT);
    if (pSys) {
        CfgFlagOff(pSys, CFG_KNIFE_MODE);
    }
    m3r.setDelay(0.0f);
    m3r.reset(0.0f);

    PADStatus pads[4];
    int bad = 0;
    auto frame = [&]() -> u16 {
        PADRead(pads);
        return pads[0].button;
    };

    // a swipe in a sub screen: dropped, not kept for later
    StaFlagOn(pG, STA_SUB_SCRN);
    re4_core_slash(0.0f);
    bad |= frame() != 0 ? 1 : 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    bad |= frame() != 0 ? 1 : 0;

    // standing (0/0), a swipe straight down: L until the knife is out (the trigger pressed fully)
    re4_core_slash(-1.0f);
    bad |= frame() != kL || pads[0].triggerLeft != 0xFF ? 2 : 0;
    pl->r_no_1 = 0xB;  // the game draws the knife
    bad |= frame() != kL ? 2 : 0;
    // set: L and A, the slash aimed 45 degrees down
    pl->r_no_2 = 1;
    pl->r_no_3 = 4;
    bad |= frame() != kLA ? 4 : 0;
    bad |= (f32) m3r > -0.99f || wep->pitch > -1.5f ? 8 : 0;
    // the slash swings: L alone
    pl->r_no_2 = 2;
    bad |= frame() != kL ? 0x10 : 0;
    bad |= frame() != kL ? 0x10 : 0;
    // a second, almost level swipe while it swings: slashes again once it ends, level
    re4_core_slash(0.2f);
    bad |= frame() != kL ? 0x20 : 0;
    m3r.reset(0.0f);
    wep->pitch = 0.0f;
    pl->r_no_2 = 1;
    bad |= frame() != kLA || (f32) m3r != 0.0f ? 0x20 : 0;
    pl->r_no_2 = 2;
    bad |= frame() != kL ? 0x20 : 0;
    // the swing ends: L ten frames more, then nothing (the game puts the knife away)
    pl->r_no_2 = 1;
    for (int i = 0; i < 10; i++) {
        bad |= frame() != kL ? 0x40 : 0;
    }
    bad |= frame() != 0 ? 0x40 : 0;

    // the knife already out and set (L held on the controller): L and A at once; the player hurt
    // (routine 1): the buttons stop at once
    re4_core_slash(0.0f);
    bad |= frame() != kLA ? 0x80 : 0;
    pl->r_no_0 = 1;
    bad |= frame() != 0 ? 0x80 : 0;

    // aiming a gun (0/6): ignored
    pl->r_no_0 = 0;
    pl->r_no_1 = 6;
    pl->r_no_2 = 0;
    re4_core_slash(0.0f);
    bad |= frame() != 0 ? 0x100 : 0;
    // Ashley, the game's knife key option: ignored
    pl->r_no_1 = 0;
    pG->pl_type = 1;
    re4_core_slash(0.0f);
    bad |= frame() != 0 ? 0x200 : 0;
    pG->pl_type = 0;
    if (pSys) {
        CfgFlagOn(pSys, CFG_KNIFE_MODE);
        re4_core_slash(0.0f);
        bad |= frame() != 0 ? 0x200 : 0;
        CfgFlagOff(pSys, CFG_KNIFE_MODE);
    }

    // the game never draws the knife: L for 45 frames, then nothing
    re4_core_slash(0.0f);
    int held = 0;
    for (int i = 0; i < 60; i++) {
        held += frame() == kL;
    }
    bad |= held != 45 ? 0x400 : 0;

    pPL = keepPl;
    pG->Rno0 = keepStep;
    pG->pl_type = keepType;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    if (keepEvent) {
        StaFlagOn(pG, STA_EVENT);
    }
    if (keepKnifeKey) {
        CfgFlagOn(pSys, CFG_KNIFE_MODE);
    }
    m3r.reset(keepM3r);
    return bad;
}

extern "C" void re4_qte_tap(void);
extern "C" unsigned short re4_qte_buttons(int disp);
extern "C" unsigned re4_core_qte_buttons(void);  // (1.2.5) for the button mapping

// Quick-time events by a tap (runtime/qte_touch.cpp): the buttons a tap adds to the pad while the
// cockpit shows a prompt, for two frames; nothing for the plain A prompt, in a sub screen or with no
// prompt active. Bits: each failed case.
extern "C" int re4probe_qte_touch(void)
{
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0;
    const int keepActive = ActBtn.isActive();
    const u8 keepShown = *reinterpret_cast<const u8*>(&Cckpt.m_ActBttn);
    const u8 keepRno0 = pG->Rno0;
    pG->Rno0 = 3;  // the game plays (gameMainLoop): qte_touch.cpp answers prompts only then
    PADStatus pads[4];
    int bad = 0;
    auto frame = [&]() -> u16 {
        PADRead(pads);
        return pads[0].button;
    };
    StaFlagOff(pG, STA_SUB_SCRN);
    ActBtn.setActive(1);

    // the dodge (L+R): both for two frames, then nothing
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    re4_qte_tap();
    bad |= frame() != 0x0060 ? 1 : 0;
    bad |= frame() != 0x0060 ? 1 : 0;
    bad |= frame() != 0 ? 1 : 0;
    // A+B, and a mash: each tap one press of A
    Cckpt.m_ActBttn.setDispFlag(DISP_A_B);
    re4_qte_tap();
    bad |= frame() != 0x0300 ? 2 : 0;
    frame();
    Cckpt.m_ActBttn.setDispFlag(DISP_A_RAPID);
    int presses = 0;
    for (int i = 0; i < 3; i++) {
        re4_qte_tap();
        u16 last = 0;
        for (int f = 0; f < 3; f++) {
            const u16 b = frame();
            presses += b == 0x0100 && last != 0x0100;
            last = b;
        }
    }
    bad |= presses != 3 ? 4 : 0;
    // a fast mash: a tap in every frame (and two in one) still gives one press each, one frame
    // pressed and one released, instead of one long press (r226, 25.10.2026)
    presses = 0;
    {
        u16 last = 0;
        for (int f = 0; f < 12; f++) {
            if (f < 3) {
                re4_qte_tap();
            }
            if (f == 1) {
                re4_qte_tap();  // two taps before one frame
            }
            const u16 b = frame();
            presses += b == 0x0100 && last != 0x0100;
            last = b;
        }
    }
    bad |= presses != 4 ? 0x80 : 0;
    // 0.99.15: the app hands a finger over as it touches down (u -2): the press at once; the tap at its lift (u + 2)
    // only goes to the sub screens, no second press
    frame();
    frame();
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    re4_core_touch(-2.0f, -2.0f);
    bad |= frame() != 0x0060 ? 0x100 : 0;
    bad |= frame() != 0x0060 ? 0x100 : 0;
    bad |= frame() != 0 ? 0x100 : 0;
    re4_core_touch(2.5f, 0.5f);
    bad |= frame() != 0 ? 0x200 : 0;
    // an older app's tap (u 0..1) still presses
    re4_core_touch(0.5f, 0.5f);
    bad |= frame() != 0x0060 ? 0x400 : 0;
    frame();
    frame();
    // (1.2.5) the app's question (the button mapping): L+R's buttons
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    bad |= re4_core_qte_buttons() != 0x0060 ? 0x80 : 0;
    // the plain A prompt (a door): nothing
    Cckpt.m_ActBttn.setDispFlag(DISP_A_NORMAL);
    re4_qte_tap();
    bad |= frame() != 0 ? 8 : 0;
    bad |= re4_core_qte_buttons() != 0 ? 0x80 : 0;
    // a sub screen, no prompt: nothing
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    StaFlagOn(pG, STA_SUB_SCRN);
    re4_qte_tap();
    bad |= frame() != 0 ? 0x10 : 0;
    bad |= re4_core_qte_buttons() != 0 ? 0x80 : 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    ActBtn.setActive(0);
    re4_qte_tap();
    bad |= frame() != 0 ? 0x20 : 0;
    bad |= re4_core_qte_buttons() != 0 ? 0x80 : 0;
    // the table
    bad |= re4_qte_buttons(DISP_B_RAPID) != 0x0200 || re4_qte_buttons(DISP_X) != 0x0400 ||
                   re4_qte_buttons(DISP_GACHA) != 0x0100 || re4_qte_buttons(DISP_STICK_UP) != 0 ||
                   re4_qte_buttons(DISP_OFF) != 0
               ? 0x40
               : 0;

    Cckpt.m_ActBttn.setDispFlag(keepShown);
    ActBtn.setActive(keepActive);
    pG->Rno0 = keepRno0;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    return bad;
}

extern "C" int re4_struggle_prompt(void);

// Shaking an enemy off with the mouse (1.4.0, runtime/struggle.cpp): while the struggle prompt shows, every stroke of
// the mouse pushes the main stick to the other side; nothing without the prompt. Bits: each failed case.
extern "C" int re4probe_struggle(void)
{
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0;
    const int keepActive = ActBtn.isActive();
    const u8 keepShown = *reinterpret_cast<const u8*>(&Cckpt.m_ActBttn);
    const u8 keepRno0 = pG->Rno0;
    pG->Rno0 = 3;
    PADStatus pads[4];
    int bad = 0;
    int last = 0, pushes = 0;
    // a frame with the mouse moved by yaw, pitch: the main stick; counts the new sides
    auto frame = [&](float yaw, float pitch) -> int {
        if (yaw != 0.0f || pitch != 0.0f) {
            re4_core_aim_turn(yaw, pitch);
        }
        PADRead(pads);
        const int x = pads[0].stickX;
        const int side = x > 45 ? 1 : x < -45 ? -1 : 0;
        pushes += side != 0 && side != last;
        last = side;
        return x;
    };
    auto rest = [&]() {
        for (int f = 0; f < 6; f++) {
            frame(0.0f, 0.0f);
        }
        pushes = 0;
        last = 0;
    };
    StaFlagOff(pG, STA_SUB_SCRN);
    ActBtn.setActive(1);

    // another prompt (a mash of A) and none: the mouse pushes nothing
    Cckpt.m_ActBttn.setDispFlag(DISP_A_RAPID);
    bad |= re4_struggle_prompt() || re4_core_qte_buttons() != 0x0100 ? 1 : 0;
    for (int f = 0; f < 12; f++) {
        frame(f / 3 % 2 ? 0.2f : -0.2f, 0.0f);
    }
    bad |= pushes != 0 ? 1 : 0;
    Cckpt.m_ActBttn.setDispFlag(DISP_GACHA);
    ActBtn.setActive(0);
    for (int f = 0; f < 12; f++) {
        frame(f / 3 % 2 ? 0.2f : -0.2f, 0.0f);
    }
    bad |= pushes != 0 || re4_struggle_prompt() ? 2 : 0;
    ActBtn.setActive(1);
    // the app's question: A and the struggle
    bad |= !re4_struggle_prompt() || re4_core_qte_buttons() != 0x10100 ? 4 : 0;
    // shaken sideways, three frames a stroke, eight strokes: eight pushes, the first to the right (yaw negative)
    rest();
    int first = 0;
    for (int f = 0; f < 24; f++) {
        const int x = frame(f / 3 % 2 ? 0.2f : -0.2f, 0.0f);
        if (!first) first = x;
    }
    bad |= pushes != 8 || first < 80 ? 8 : 0;
    // up and down the same
    rest();
    for (int f = 0; f < 24; f++) {
        frame(0.0f, f / 3 % 2 ? 0.2f : -0.2f);
    }
    bad |= pushes != 8 ? 0x10 : 0;
    // one long pull, with frames without a report of the mouse in it: one push; then let go
    rest();
    for (int f = 0; f < 24; f++) {
        frame(f % 3 ? 0.1f : 0.0f, 0.0f);
    }
    bad |= pushes != 1 ? 0x20 : 0;
    int x = 1;
    for (int f = 0; f < 6; f++) {
        x = frame(0.0f, 0.0f);
    }
    bad |= x != 0 ? 0x40 : 0;
    // a trembling hand (a few counts back and forth): nothing
    rest();
    for (int f = 0; f < 24; f++) {
        frame(f % 2 ? 0.01f : -0.01f, 0.0f);
    }
    bad |= pushes != 0 ? 0x80 : 0;
    // turned round in every frame: a side stays two frames at least
    rest();
    for (int f = 0; f < 24; f++) {
        frame(f % 2 ? 0.2f : -0.2f, 0.0f);
    }
    bad |= pushes < 6 || pushes > 12 ? 0x100 : 0;

    ActBtn.setActive(0);
    rest();
    Cckpt.m_ActBttn.setDispFlag(keepShown);
    ActBtn.setActive(keepActive);
    pG->Rno0 = keepRno0;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    return bad;
}

extern "C" int re4_qte_level(void);
extern "C" void re4_core_set_gentle_qte(int on);

// "Gentler QTEs" (0.99.15, runtime/qte_touch.cpp re4_qte_level, patch 0232): the rank the quick-time events read.
// Bits: 1 Professional with the switch not 5, 2 Professional without it not 10, 4 Normal changed by it, 8 Normal's low
// rank raised, 0x10 Easy changed.
extern "C" int re4probe_qte_level(void)
{
    const u8 keepMode = pG->game_mode, keepLevel = pG->Game_level;
    int bad = 0;
    pG->game_mode = 6;
    pG->Game_level = 10;
    re4_core_set_gentle_qte(1);
    bad |= re4_qte_level() != 5 ? 1 : 0;
    re4_core_set_gentle_qte(0);
    bad |= re4_qte_level() != 10 ? 2 : 0;
    re4_core_set_gentle_qte(1);
    pG->game_mode = 5;
    pG->Game_level = 9;
    bad |= re4_qte_level() != 9 ? 4 : 0;
    pG->Game_level = 2;
    bad |= re4_qte_level() != 2 ? 8 : 0;
    pG->game_mode = 3;
    pG->Game_level = 7;
    bad |= re4_qte_level() != 7 ? 0x10 : 0;
    re4_core_set_gentle_qte(0);
    pG->game_mode = keepMode;
    pG->Game_level = keepLevel;
    return bad;
}

extern "C" void re4_qte_auto(int on);

// Automatic QTEs (the cheat switch, runtime/qte_touch.cpp re4_qte_auto): with a prompt the buttons go
// in by themselves, two frames pressed and two released while it stays; a mash every second frame;
// nothing for the plain A, X (hide), in a sub screen or when off. Bits: each failed case.
extern "C" int re4probe_qte_auto(void)
{
    const int keepSub = StaFlagChk(pG, STA_SUB_SCRN) != 0;
    const int keepActive = ActBtn.isActive();
    const u8 keepShown = *reinterpret_cast<const u8*>(&Cckpt.m_ActBttn);
    const u8 keepRno0 = pG->Rno0;
    pG->Rno0 = 3;  // the game plays (gameMainLoop): qte_touch.cpp answers prompts only then
    PADStatus pads[4];
    int bad = 0;
    auto frame = [&]() -> u16 {
        PADRead(pads);
        return pads[0].button;
    };
    auto settle = [&]() {
        Cckpt.m_ActBttn.setDispFlag(DISP_OFF);
        for (int i = 0; i < 4; i++) {
            frame();
        }
    };
    StaFlagOff(pG, STA_SUB_SCRN);
    ActBtn.setActive(1);
    re4_qte_auto(1);
    settle();

    // a mash (A) while the option screen (START, Rno0 6) is open: nothing (user report 08.11.2026, the Retry
    // question opened and closed by itself); back in the game the mash goes on (first here: the test reads the
    // dodge's log line from the log's last 24 lines)
    Cckpt.m_ActBttn.setDispFlag(DISP_A_RAPID);
    pG->Rno0 = 6;
    bad |= (frame() | frame() | frame() | frame()) != 0 ? 0x80 : 0;
    pG->Rno0 = 3;
    {
        u16 last = 0;
        int resumed = 0;
        for (int f = 0; f < 4; f++) {
            const u16 b = frame();
            resumed += b == 0x0100 && last != 0x0100;
            last = b;
        }
        bad |= resumed != 2 ? 0x100 : 0;
    }
    settle();

    // the dodge: L+R two frames, two not, then again while the prompt stays
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    const u16 want[6] = {0x0060, 0x0060, 0, 0, 0x0060, 0x0060};
    for (int i = 0; i < 6; i++) {
        bad |= frame() != want[i] ? 1 : 0;
    }
    settle();
    // a mash (A): pressed every second frame
    Cckpt.m_ActBttn.setDispFlag(DISP_A_RAPID);
    int presses = 0;
    {
        u16 last = 0;
        for (int f = 0; f < 8; f++) {
            const u16 b = frame();
            presses += b == 0x0100 && last != 0x0100;
            last = b;
        }
    }
    bad |= presses != 4 ? 2 : 0;
    settle();
    // the plain A (a door) and X (Ashley: hide): the player's
    Cckpt.m_ActBttn.setDispFlag(DISP_A_NORMAL);
    bad |= (frame() | frame() | frame()) != 0 ? 4 : 0;
    Cckpt.m_ActBttn.setDispFlag(DISP_X);
    bad |= (frame() | frame() | frame()) != 0 ? 8 : 0;
    // a sub screen, an inactive button: nothing
    Cckpt.m_ActBttn.setDispFlag(DISP_A_B);
    StaFlagOn(pG, STA_SUB_SCRN);
    bad |= (frame() | frame()) != 0 ? 0x10 : 0;
    StaFlagOff(pG, STA_SUB_SCRN);
    ActBtn.setActive(0);
    bad |= (frame() | frame()) != 0 ? 0x20 : 0;
    ActBtn.setActive(1);
    // off: nothing
    re4_qte_auto(0);
    settle();
    Cckpt.m_ActBttn.setDispFlag(DISP_L_R);
    bad |= (frame() | frame() | frame()) != 0 ? 0x40 : 0;

    Cckpt.m_ActBttn.setDispFlag(keepShown);
    ActBtn.setActive(keepActive);
    pG->Rno0 = keepRno0;
    if (keepSub) {
        StaFlagOn(pG, STA_SUB_SCRN);
    }
    return bad;
}

extern "C" int re4_cheat_perform(int what);
extern "C" void re4_cheats_set(int bits);
extern "C" void re4_cheats_install(void);

// The cheat button "unlock the extra games" (runtime/cheats.cpp, 4): what clearing the game sets for
// Assignment Ada and The Mercenaries (r333.cpp), not the costume, the Mercenaries' records cleared the
// first time; then "already"; kept by switch 16 when a system file without it was read. Bits: each
// failed case.
extern "C" int re4probe_cheat_extras(void)
{
    const SYSTEM_SAVE_WORK keep = *pSys;
    PADStatus pads[4];
    int bad = 0;
    // (the game's flag words count from the top bit: FlagOn)
    const u32 extras = (0x80000000u >> EXT_HARD_MODE) | (0x80000000u >> EXT_GET_OMAKE_ADA_GAME) |
                       (0x80000000u >> EXT_GET_OMAKE_ETC_GAME);
    auto has = [&](int f) { return ExtFlagChk(pSys, f) != 0; };
    ExtFlagOff(pSys, EXT_COSTUME);
    ExtFlagOff(pSys, EXT_HARD_MODE);
    ExtFlagOff(pSys, EXT_GET_OMAKE_ADA_GAME);
    ExtFlagOff(pSys, EXT_GET_OMAKE_ETC_GAME);
    pSys->MercSysRoom[0] = 1234;
    pSys->MercSysRank[0] = 0x80000000u;
    bad |= re4_cheat_perform(4) != 1 ? 1 : 0;
    bad |= !has(EXT_HARD_MODE) || !has(EXT_GET_OMAKE_ADA_GAME) || !has(EXT_GET_OMAKE_ETC_GAME) ? 2 : 0;
    bad |= has(EXT_COSTUME) ? 4 : 0;
    bad |= pSys->MercSysRoom[0] != 0 || pSys->MercSysRank[0] != 0 ? 8 : 0;
    bad |= re4_cheat_perform(4) != 2 ? 0x10 : 0;
    // records made after the unlock stay when it is set again
    pSys->MercSysRoom[1] = 77;
    bad |= re4_cheat_perform(4) != 2 || pSys->MercSysRoom[1] != 77 ? 0x20 : 0;
    // kept: a system file without it (read from the card) gets it back at the next game frame
    re4_cheats_install();
    re4_cheats_set(16);
    PADRead(pads);
    pSys->Extra_flg &= ~extras;
    PADRead(pads);
    bad |= (pSys->Extra_flg & extras) != extras ? 0x40 : 0;
    re4_cheats_set(0);
    PADRead(pads);
    pSys->Extra_flg &= ~extras;
    PADRead(pads);
    bad |= (pSys->Extra_flg & extras) != 0 ? 0x80 : 0;

    *pSys = keep;
    return bad;
}

// Patch 0146 (a bug of the prototype): the handcannon's firepower as the merchant shows it (x10, European
// WeaponLevelTbl row 0x0F), capacity level 7 = endless ammo (0x8000): a shot uses no round, the slot
// counts one round, reloadable answers 1, reload loads nothing; level 6 still uses rounds. Patch 0162: the
// Chicago Typewriter is built with the same endless capacity. Bits: each failed check.
extern "C" int re4probe_handcannon(void)
{
    static const int fire[7] = {300, 350, 400, 450, 500, 600, 999};
    const u32 keepDbg[4] = {pG->Debug_flg[0], pG->Debug_flg[1], pG->Debug_flg[2], pG->Debug_flg[3]};
    int bad = 0;
    DbgFlagOff(pG, DBG_INF_BULLET);
    DbgFlagOff(pG, DBG_INF_BULLET2);
    for (int lv = 1; lv <= 7; lv++) {
        if ((int) (getPowerRatio(0x37, lv) * 10.0f + 0.5f) != fire[lv - 1]) {
            bad |= 1;
            re4_log("  handcannon: firepower level %d is %d, not %d", lv,
                    (int) (getPowerRatio(0x37, lv) * 10.0f + 0.5f), fire[lv - 1]);
        }
    }
    bad |= WeaponId2ChargeNum(0x37, 6) != 10 || WeaponId2ChargeNum(0x37, 7) != 0x8000 ? 2 : 0;
    bad |= WeaponId2ChargeNum(0x34, 7) != 0x8000 || (int) getBulletRatio(0x37, 7) != 0x8000 ? 4 : 0;
    static cItem it;
    memset(&it, 0, sizeof(it));
    it.id = 0x37;
    it.num = 1;
    it.flags = 1;
    it.setPowerLevel(6);
    it.setBulletLevel(6);
    it.bullet = 0;
    bad |= ItemMgr.trigger(&it) != 1 || (it.bullet & 0x1FFF) != 0 ? 8 : 0;
    bad |= ItemMgr.bulletNum(&it) != 1 ? 0x10 : 0;
    bad |= ItemMgr.reloadable(&it, 0) != 1 || ItemMgr.reload(&it, 0) != 1 ? 0x20 : 0;
    // level 6: ten rounds, a shot uses one
    it.setBulletLevel(5);
    it.bullet = 10;
    bad |= ItemMgr.trigger(&it) != 1 || (it.bullet & 0x1FFF) != 9 || ItemMgr.bulletNum(&it) != 9 ? 0x40 : 0;
    // patch 0162: the Chicago Typewriter comes endless (European lv 0x6006), a shot uses no round, reload max 1
    memset(&it, 0, sizeof(it));
    ItemMgr.construct(&it, 0x34);
    it.num = 1;
    bad |= it.lv != 0x6006 || WeaponId2MaxLevel(0x34, 2) != 1 ? 0x80 : 0;
    {
        const int loaded = it.bullet & 0x1FFF;
        bad |= ItemMgr.trigger(&it) != 1 || (it.bullet & 0x1FFF) != loaded || ItemMgr.bulletNum(&it) != 1 ? 0x100 : 0;
    }
    for (int i = 0; i < 4; i++) {
        pG->Debug_flg[i] = keepDbg[i];
    }
    return bad;
}

extern "C" int re4_esp_skip(cEsp* esp);
extern "C" void re4_potato_set(int mask);
extern "C" int re4_potato_mask(void);
extern "C" int re4_potato_no_shadows(void);
void EspCommonTrans(cEsp* esp);
extern EspTransFunc EspTransTbl[0xFF];

// The app menu's Potato mode (runtime/potato.cpp, patch 0149): which sprites the two switches leave out; since
// 0.99.3 the particle effects (less: every second, none: all but glowing ones, which stay at half) and shadows and
// light effects (glows, shafts, blooms; re4_potato_no_shadows for patch 0219). Bits: each failed check.
// The cheat "Stack items" (1.1.0, patch 0254; runtime/cheats.cpp): Standard the game's own limits a slot, the steps 250,
// 500 and 999 for the ammo, the grenades and the recovery items; weapons and treasures as they are. 0: all as expected.
extern "C" int re4_stack_items(void);
extern "C" void re4_stack_items_set(int step);
extern "C" int re4_item_game_max(int id);
extern "C" pzlPiece* re4_stack_case_placed(void);
extern "C" int re4_stack_merge_offer(int id);  // runtime/cheats.cpp (patch 0260)
struct Re4StackCase {  // runtime/cheats.cpp (patch 0254)
    Re4StackCase(pzlPlayer* pl);
    ~Re4StackCase();
};

// 1.1.3, patch 0257: herbs mixed from stacks in an open case (the mix into a free place, none: not mixed), a single herb
// mixed as the game, a stack above the limit takes nothing (combine) and keeps its count (PutInCase). Bits: failed checks.
extern "C" void re4_stack_items_set(int step);
extern "C" int re4_stack_items(void);
extern "C" int re4probe_stack_combine(void)
{
    const int keepMost = re4_stack_items();
    re4_stack_items_set(3);
    static cItem items[12];
    static ITEM_ORDER order[12];
    cItem* keepItems = ItemMgr.m_pItem;
    s32 keepNum = ItemMgr.m_array_num;
    ITEM_ORDER* keepOrder = ItemMgr.m_p_order_tbl;
    u8 keepType = pG->pl_type;
    if (pLog == 0) {
        LogInit();
    }
    alignas(16) static unsigned char mem[sizeof(pzlPlayer)];
    pzlPlayer* pl = (pzlPlayer*) mem;
    int bad = 0;
    auto setUp = [&](const u16 (*set)[4], int n) {
        memset(items, 0, sizeof(items));
        for (int i = 0; i < n; i++) {
            items[i].id = set[i][0];
            items[i].num = set[i][1];
            items[i].flags = 1;
            items[i].x = (s8) set[i][2];
            items[i].y = (s8) set[i][3];
            items[i].board = 1;
        }
        memset(mem, 0, sizeof(mem));
        return pl->init(0);
    };
    ItemMgr.m_pItem = items;
    ItemMgr.m_array_num = 12;
    ItemMgr.m_p_order_tbl = order;
    pG->pl_type = 0;
    // (half cells) five green herbs at (0 0), three red at (2 0)
    static const u16 herbs[][4] = {{0x06, 5, 0, 0}, {0x19, 3, 2, 0}};
    if (!setUp(herbs, 2)) {
        bad |= 1;
    } else {
        int ok;
        {
            Re4StackCase stack(pl);
            ok = ItemMgr.combine(&items[0], &items[1], 0);
        }
        pzlPiece* mix = re4_stack_case_placed();
        cItem* gr = ItemMgr.search(0x14);
        if (!ok || items[0].num != 4 || items[1].num != 2 || !gr || gr->num != 1 || !mix || mix->item != gr ||
            !mix->isOnBoard()) {
            re4_log("  stack items: mix from stacks: ok %d, G %u, R %u, G+R %s, piece %s", ok, items[0].num,
                    items[1].num, gr ? "yes" : "no", mix ? "yes" : "no");
            bad |= 2;
        }
        // again: the mix goes onto the stack of that mix now there (no new slot, no new piece)
        {
            Re4StackCase stack(pl);
            ok = ItemMgr.combine(&items[0], &items[1], 0);
        }
        if (!ok || items[0].num != 3 || items[1].num != 1 || !gr || gr->num != 2 || ItemMgr.num(0x14) != 2 ||
            re4_stack_case_placed()) {
            re4_log("  stack items: onto the mix's stack: ok %d, G %u, R %u, G+R %u", ok, items[0].num, items[1].num,
                    ItemMgr.num(0x14));
            bad |= 0x80;
        }
        items[1].num = 2;
        // a single green herb on the stack of red ones: the herb becomes the mix (as the game), no new slot
        items[0].num = 1;
        if (gr) gr->flags = 0;
        {
            Re4StackCase stack(pl);
            ok = ItemMgr.combine(&items[0], &items[1], 0);
        }
        if (!ok || items[0].id != 0x14 || items[0].num != 1 || items[1].num != 1 || ItemMgr.num(0x14) != 1 ||
            re4_stack_case_placed()) {
            bad |= 4;
        }
        pl->quit();
    }
    // a full case (6 x 10 cells): no place for the mix, nothing mixed, nothing lost
    {
        static const u16 full[][4] = {{0x06, 5, 0, 0}, {0x19, 3, 2, 0}};
        if (!setUp(full, 2)) {
            bad |= 1;
        } else {
            pzlBoard* b = pl->boardPtr();
            for (int y = 0; y < b->size_y(); y++) {
                for (int x = 0; x < b->size_x(); x++) {
                    *b->cell(x, y) |= 1;
                }
            }
            int ok;
            {
                Re4StackCase stack(pl);
                ok = ItemMgr.combine(&items[0], &items[1], 0);
            }
            if (ok || items[0].num != 5 || items[1].num != 3 || ItemMgr.num(0x14) != 0 || re4_stack_case_placed()) {
                re4_log("  stack items: full case: ok %d, G %u, R %u, G+R %u", ok, items[0].num, items[1].num,
                        ItemMgr.num(0x14));
                bad |= 8;
            }
            pl->quit();
        }
    }
    // 1.1.5 (patch 0260): two slots of one mix stack (the table has no mix of the two); the Combine command is offered
    // for G+R+Y then; green + green still mixes; at the limit the rest stays; a treasure pair as the game
    {
        static const u16 mixes[][4] = {{0x15, 3, 0, 0}, {0x15, 2, 2, 0}, {0x13, 998, 4, 0}, {0x13, 5, 0, 4},
                                       {0x19, 2, 2, 4}, {0x19, 1, 4, 4}};
        if (!setUp(mixes, 6)) {
            bad |= 1;
        } else {
            const int offered = re4_stack_merge_offer(0x15);
            int ok;
            {
                Re4StackCase stack(pl);
                ok = ItemMgr.combine(&items[0], &items[1], 0);
            }
            if (!ok || !offered || items[0].id != 0x15 || items[0].num != 5 || ItemMgr.num(0x15) != 5 ||
                re4_stack_merge_offer(0x15) || re4_stack_case_placed()) {
                re4_log("  stack items: G+R+Y onto G+R+Y: ok %d, offered %d, %u, all %u, offered after %d", ok, offered,
                        items[0].num, ItemMgr.num(0x15), re4_stack_merge_offer(0x15));
                bad |= 0x100;
            }
            {
                Re4StackCase stack(pl);
                ok = ItemMgr.combine(&items[2], &items[3], 0);
            }
            if (!ok || items[2].num != 999 || items[3].num != 4 || ItemMgr.num(0x13) != 1003) {
                re4_log("  stack items: G+G+G at the limit: ok %d, %u + %u", ok, items[2].num, items[3].num);
                bad |= 0x200;
            }
            {
                Re4StackCase stack(pl);
                ok = ItemMgr.combine(&items[4], &items[5], 0);
            }
            if (!ok || items[4].num != 3 || ItemMgr.num(0x19) != 3) {
                bad |= 0x400;
            }
            pl->quit();
        }
        // green + green: mixed as the game (one of each into a G+G), never stacked
        static const u16 greens[][4] = {{0x06, 4, 0, 0}, {0x06, 2, 2, 0}};
        if (!setUp(greens, 2)) {
            bad |= 1;
        } else {
            int ok;
            {
                Re4StackCase stack(pl);
                ok = ItemMgr.combine(&items[0], &items[1], 0);
            }
            if (!ok || items[0].num != 3 || items[1].num != 1 || ItemMgr.num(0x06) != 4 || ItemMgr.num(0x12) != 1) {
                re4_log("  stack items: G onto G: ok %d, G %u + %u, G+G %u", ok, items[0].num, items[1].num,
                        ItemMgr.num(0x12));
                bad |= 0x800;
            }
            re4_stack_case_placed();
            pl->quit();
        }
        // two treasures of one kind (type 12): as the game (not this arm)
        static const u16 gems[][4] = {{0x56, 1, 0, 0}, {0x56, 1, 2, 0}};
        setUp(gems, 2);
        pl->quit();
        if (ItemMgr.combine(&items[0], &items[1], 0) || items[0].num != 1 || items[1].num != 1) {
            bad |= 0x1000;
        }
        // the cheat off: two single G+R+Y stay two (no room), no Combine offered
        re4_stack_items_set(0);
        static const u16 two[][4] = {{0x15, 1, 0, 0}, {0x15, 1, 2, 0}};
        setUp(two, 2);
        pl->quit();
        if (re4_stack_merge_offer(0x15) || ItemMgr.combine(&items[0], &items[1], 0) || items[0].num != 1 ||
            items[1].num != 1) {
            bad |= 0x2000;
        }
        re4_stack_items_set(3);
    }
    // the cheat switched off with larger stacks: two handgun ammo stacks above 50 take nothing from each other; a
    // pick-up keeps the 999 and goes into a new slot
    re4_stack_items_set(0);
    static const u16 ammo[][4] = {{0x04, 999, 0, 0}, {0x04, 120, 4, 0}};
    setUp(ammo, 2);
    pl->quit();
    if (ItemMgr.combine(&items[0], &items[1], 0) || items[0].num != 999 || items[1].num != 120) {
        bad |= 0x10;
    }
    if (PutInCase(0x04, 10, 0) != 1 || items[0].num != 999 || items[1].num != 120 || ItemMgr.num(0x04) != 999 + 120 + 10) {
        re4_log("  stack items: pick-up with larger stacks: %u, %u, all %u", items[0].num, items[1].num, ItemMgr.num(0x04));
        bad |= 0x20;
    }
    // ... and below the limit the pick-up fills it as the game does
    static const u16 some[][4] = {{0x04, 45, 0, 0}};
    setUp(some, 1);
    pl->quit();
    if (PutInCase(0x04, 10, 0) != 1 || items[0].num != 50 || ItemMgr.num(0x04) != 55) {
        bad |= 0x40;
    }
    ItemMgr.m_pItem = keepItems;
    ItemMgr.m_array_num = keepNum;
    ItemMgr.m_p_order_tbl = keepOrder;
    pG->pl_type = keepType;
    re4_stack_items_set(keepMost >= 999 ? 3 : keepMost >= 500 ? 2 : keepMost >= 250 ? 1 : 0);
    return bad;
}

extern "C" int re4probe_stack_items(void)
{
    int bad = 0;
    const int keepMost = re4_stack_items();
    const int keep = keepMost >= 999 ? 3 : keepMost >= 500 ? 2 : keepMost >= 250 ? 1 : 0;
    re4_stack_items_set(0);
    bad |= itemMaxNum(0x04) != 50 ? 0x1 : 0;    // handgun ammo
    bad |= itemMaxNum(0x18) != 15 ? 0x2 : 0;    // shotgun shells
    bad |= itemMaxNum(0x01) != 1 ? 0x4 : 0;     // hand grenade
    bad |= itemMaxNum(0x06) != 1 ? 0x8 : 0;     // green herb
    bad |= itemMaxNum(0x05) != 1 ? 0x10 : 0;    // first aid spray
    re4_stack_items_set(1);  // 250
    bad |= itemMaxNum(0x04) != 250 || itemMaxNum(0x20) != 250 || itemMaxNum(0x01) != 250 ? 0x2000 : 0;
    re4_stack_items_set(2);  // 500
    bad |= itemMaxNum(0x18) != 500 || itemMaxNum(0x06) != 500 ? 0x4000 : 0;
    re4_stack_items_set(3);  // 999
    bad |= itemMaxNum(0x04) != 999 ? 0x20 : 0;
    bad |= itemMaxNum(0x18) != 999 ? 0x40 : 0;
    // 1.1.3 (the project owner): the grenades, herbs and mixes, the spray, the eggs and the fish too
    static const u16 kStack[] = {0x01, 0x02, 0x0E, 0x05, 0x06, 0x19, 0x1C, 0x12, 0x13, 0x14, 0x15, 0x16, 0xA8,
                                 0x08, 0x09, 0x0A, 0x95, 0x97};
    for (u16 id : kStack) {
        if (itemMaxNum(id) != 999 || re4_item_game_max(id) != 1) {
            re4_log("  stack items: 0x%02x most %d, game %d", id, itemMaxNum(id), re4_item_game_max(id));
            bad |= 0x80;
        }
    }
    // the rocket launchers (type 3 like the grenades), weapons, key items and treasures as the game
    bad |= itemMaxNum(0x17) != 1 || itemMaxNum(0x35) != 1 || itemMaxNum(0x6D) != 1 || itemMaxNum(0x38) != 1 ? 0x100 : 0;
    bad |= itemMaxNum(0x54) != 1 ? 0x200 : 0;   // a key item (type 11)
    bad |= itemMaxNum(0x03) != 0 ? 0x400 : 0;   // a weapon (type 1) stays
    bad |= itemMaxNum(0x56) != 999 ? 0x800 : 0; // a treasure (type 12) as before
    bad |= itemType(0x04) != 2 || itemType(0x01) != 3 || itemType(0x06) != 6 ? 0x1000 : 0;
    bad |= re4_item_game_max(0x04) != 50 || re4_stack_items() != 999 ? 0x8000 : 0;
    re4_stack_items_set(keep);
    return bad;
}

extern "C" int re4probe_potato(void)
{
    static cEsp e;
    const EspTransFunc keepTrans = EspTransTbl[0];
    const int keepMask = re4_potato_mask();
    u32 keepSta[4];
    memcpy(keepSta, pG->Status_flg, sizeof(keepSta));
    int bad = 0;
    EspTransTbl[0] = EspCommonTrans;
    StaFlagOff(pG, STA_EVENT);
    auto sprite = [](u8 owner, u16 core, u8 id, u8 blend, float rise) {
        memset(&e, 0, sizeof(e));
        e.m_Be_flg = 1;
        e.info.owner = owner;
        e.info.Core_flg = core;
        e.m_Id = id;
        e.m_Blend_type = blend;
        e.m_Speed.y = rise;
        return &e;
    };
    re4_potato_set(0);
    bad |= re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 0.0f)) ? 1 : 0;              // off: all drawn
    re4_potato_set(1);
    bad |= !re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 0.0f)) ? 2 : 0;             // fog bank: weather
    bad |= !re4_esp_skip(sprite(EFF_PL00, 0, 0x15, 0, 0.0f)) ? 4 : 0;               // rain particles
    bad |= re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 2.0f)) ? 8 : 0;               // steam is special
    bad |= re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 1, 0.0f)) ? 0x10 : 0;            // fire (additive) stays
    re4_potato_set(2);
    bad |= !re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 2.0f)) ? 0x20 : 0;          // steam
    bad |= re4_esp_skip(sprite(EFF_ROOM, 0, 0, 0, 0.0f)) ? 0x40 : 0;               // room code smoke stays
    bad |= !re4_esp_skip(sprite(EFF_EM10, 0, 0x18, 0, 0.0f)) ? 0x80 : 0;           // heat shimmer
    bad |= re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 0.0f)) ? 0x100 : 0;          // fog is weather
    re4_potato_set(3);
    bad |= re4_esp_skip(sprite(EFF_EM10, 0, 0, 0, 0.0f)) ? 0x200 : 0;              // blood / enemy effects stay
    bad |= re4_esp_skip(sprite(EFF_SST, 0x5001, 0, 0, 0.0f)) ? 0x400 : 0;          // event cut effects stay
    StaFlagOn(pG, STA_EVENT);
    bad |= re4_esp_skip(sprite(EFF_SST, 0x4001, 0, 0, 0.0f)) ? 0x800 : 0;          // all stay in events
    StaFlagOff(pG, STA_EVENT);
    // 0.99.3: two sprites side by side in a pool, so that "every second" takes exactly one of them
    static cEsp pair[2];
    static u32 model[4];  // only its address counts (re4_esp_skip reads m_pMod != 0)
    auto fx = [](int i, u8 owner, u16 core, u8 id, u8 dst, bool onModel) {
        cEsp& s = pair[i];
        memset(&s, 0, sizeof(s));
        s.m_Be_flg = 1;
        s.info.owner = owner;
        s.info.Core_flg = core;
        s.m_Id = id;
        s.m_Blend_type = dst == 1 ? 1 : 0;
        s.m_Src_factor = 4;
        s.m_Dst_factor = dst;
        s.m_pMod = onModel ? (cModel*) model : 0;
        return &s;
    };
    auto both = [&](u8 owner, u16 core, u8 id, u8 dst, bool onModel) {  // how many of the two are left out
        return re4_esp_skip(fx(0, owner, core, id, dst, onModel)) + re4_esp_skip(fx(1, owner, core, id, dst, onModel));
    };
    re4_potato_set(4);  // particle effects less
    bad |= both(EFF_EM10, 0, 0x1A, 5, false) != 1 ? 0x1000 : 0;                    // blood spray: half
    bad |= both(EFF_EM10, 0, 0x00, 1, false) != 1 ? 0x2000 : 0;                    // free glowing particles: half
    bad |= both(EFF_CORE, 0, 0x0B, 5, false) != 0 ? 0x4000 : 0;                    // the hit at its point stays
    re4_potato_set(8);  // particle effects none
    bad |= both(EFF_EM10, 0, 0x1A, 5, false) != 2 ? 0x8000 : 0;                    // blood spray: gone
    bad |= both(EFF_EM10, 0, 0x10, 5, false) != 2 ? 0x10000 : 0;                   // blood pool (decal): gone
    bad |= both(EFF_EM10, 0, 0x00, 1, false) != 1 ? 0x20000 : 0;                   // fire, explosions: half
    bad |= both(EFF_EM10, 0, 0x00, 1, true) != 0 ? 0x40000 : 0;                    // a fuse / torch on a model stays
    bad |= both(EFF_WEP02, 0, 0x00, 1, true) != 2 ? 0x80000 : 0;                   // flash at the player's gun: gone
    bad |= both(EFF_WEP02, 0, 0x19, 1, false) != 0 ? 0x100000 : 0;                 // the laser stays
    bad |= both(EFF_ROOM, 0, 0x00, 5, false) != 0 ? 0x200000 : 0;                  // the room code's smoke stays
    bad |= both(EFF_EM10, 0, 0x46, 5, false) != 0 ? 0x400000 : 0;                  // the screen filter stays
    bad |= both(EFF_EM10, 0x1000, 0x1A, 5, false) != 0 ? 0x800000 : 0;             // event effects stay
    // a left out jitter (esp 0x0B, Core_flg 0x8000) takes the two random numbers its trans takes
    RndInit(0x1234);
    const bool jitterOut = re4_esp_skip(fx(0, EFF_EM10, 0x8000, 0x0B, 5, false)) != 0;
    const u8 after = Rnd();
    RndInit(0x1234);
    fRand1_1();
    fRand1_1();
    bad |= !jitterOut || after != Rnd() ? 0x1000000 : 0;
    bad |= re4_potato_no_shadows() ? 0x2000000 : 0;                                 // shadows stay
    re4_potato_set(16);  // shadows and light effects off
    bad |= both(EFF_EM10, 0, 0x1A, 5, false) != 0 ? 0x4000000 : 0;                 // particles as they are
    bad |= both(EFF_SST, 0x4001, 0x0E, 1, false) != 2 ? 0x8000000 : 0;             // lens glow
    bad |= (both(EFF_SST, 0x4001, 0x14, 1, false) != 2 || both(EFF_ROOM, 0, 0x45, 1, false) != 2) ? 0x10000000 : 0;
    bad |= !re4_potato_no_shadows() ? 0x20000000 : 0;                               // no shadows
    StaFlagOn(pG, STA_EVENT);  // events: no shadows either, their glows stay
    bad |= (!re4_potato_no_shadows() || both(EFF_SST, 0x4001, 0x0E, 1, false) != 0) ? 0x40000000 : 0;
    memcpy(pG->Status_flg, keepSta, sizeof(keepSta));
    EspTransTbl[0] = keepTrans;
    re4_potato_set(keepMask < 0 ? 0 : keepMask);
    return bad;
}

extern "C" unsigned short re4_quick_weapon_arm(cItem* p);

// Quick weapon switch (1.2.1, runtime/quick_weapon.cpp re4_quick_weapon_arm): the weapon it loads keeps the parts the
// case put on it, as the case's own equip (cItemMgr::weaponId): the Red9's and the TMP's stock, the rifle's and the
// semi-auto rifle's scope, the rifle's infrared scope; a second Red9 without a stock and a stock that lies loose in the
// case stay bare; switching back and forth keeps them. Bits: each failed case.
extern "C" int re4probe_quick_weapon_parts(void)
{
    static cItem items[12];
    // id, the slot the part is attached to (-1: a weapon, -2: a part attached to none)
    const struct {
        u16 id;
        s16 on;
    } set[] = {{0x25, -1}, {0x42, 0}, {0x30, -1}, {0x43, 2},  {0x2E, -1}, {0x44, 4},
               {0x2F, -1}, {0x45, 6}, {0x25, -1}, {0x42, -2}, {0x2E, -1}, {0xC5, 10}};
    memset(items, 0, sizeof(items));
    for (int i = 0; i < 12; i++) {
        items[i].id = set[i].id;
        items[i].num = 1;
        items[i].flags = 1;
        items[i].board = 1;
        items[i].x = (s8) (i * 2);
        if (set[i].on != -1) {
            items[i].lv = set[i].on >= 0 ? 1 : 0;
            items[i].bullet = set[i].on >= 0 ? (u16) set[i].on : 0xFFFF;
        }
    }
    cItem* keepItems = ItemMgr.m_pItem;
    s32 keepNum = ItemMgr.m_array_num;
    cItem* keepWep = ItemMgr.weapon();
    const u8 keepType = pG->pl_type, keepLv[4] = {pG->weapon_lv_power, pG->weapon_lv_speed, pG->weapon_lv_reload,
                                                  pG->weapon_lv_blt};
    ItemMgr.m_pItem = items;
    ItemMgr.m_array_num = 12;
    pG->pl_type = 0;
    // weapon slot, the id with its parts, the weapon number and type the game loads for it
    const struct {
        int slot;
        u16 id;
        u8 no, type;
    } want[] = {{0, 0x26, 0x03, 2}, {2, 0x32, 0x0B, 2}, {4, 0x6B, 0x09, 1}, {6, 0x6C, 0x0A, 1}, {8, 0x25, 0x03, 0},
                {10, 0x99, 0x09, 2}, {0, 0x26, 0x03, 2}, {2, 0x32, 0x0B, 2}, {0, 0x26, 0x03, 2}};
    int bad = 0;
    for (int k = 0; k < (int) (sizeof want / sizeof want[0]); k++) {
        const u16 id = re4_quick_weapon_arm(&items[want[k].slot]);
        const u8 no = WeaponId2WeaponNo((ITEM_ID) id), type = WeaponId2WeaponType((ITEM_ID) id);
        if (id != want[k].id || no != want[k].no || type != want[k].type || ItemMgr.weapon() != &items[want[k].slot]) {
            re4_log("  quickparts: item 0x%02x in slot %d armed as 0x%02x (weapon %d type %d), want 0x%02x (%d %d)",
                    items[want[k].slot].id, want[k].slot, id, no, type, want[k].id, want[k].no, want[k].type);
            bad |= 1 << k;
        }
    }
    ItemMgr.m_pItem = keepItems;
    ItemMgr.m_array_num = keepNum;
    ItemMgr.arm(keepWep);
    pG->pl_type = keepType;
    pG->weapon_lv_power = keepLv[0];
    pG->weapon_lv_speed = keepLv[1];
    pG->weapon_lv_reload = keepLv[2];
    pG->weapon_lv_blt = keepLv[3];
    return bad;
}
