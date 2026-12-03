// The GX FIFO of the port and the front end of the emulated graphics
// processor (GP). Plan: port/docs/gx-plan.md (steps G1, G2).
//
// The SDK's GX library (src/lib/GX*.c, compiled unchanged but for patches 0030
// and 0031) and the game's inline vertex functions store every command in the
// write-gather pipe; whole_prepare.py turns those stores into re4_gx_put_*.
// Where the bytes go depends on the CPU FIFO the library attached, which it
// tells the hardware through the register blocks kept here:
//   - linked to the GP (CP enable register bit 4, GXSetCPUFifo with the GP
//     FIFO): the command stream of the GP, decoded at once (gx_decode.cpp);
//   - not linked (a display list in the making, GXBeginDisplayList): memory at
//     the PI write pointer, as the pipe writes it on the GameCube; the
//     register keeps the 32-byte steps GXEndDisplayList reads the size from.
//
// What the GP reports back are the PE interrupts "draw done" (GXSetDrawDone,
// BP 0x45) and "token" (GXSetDrawSync, BP 0x48): pending until the CPU waits
// (OSSleepThread) or the next video retrace, the moments the GameCube's GP
// would have caught up.
#include "../include/re4_gx_fifo.h"
#include "gx_internal.h"
#include "re4_runtime.h"

#include <atomic>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace {

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;

// The register blocks (16-bit CP/PE/MEM, 32-bit PI), indexed as the SDK does.
u16 gCp[0x100];
u16 gPe[0x100];
u32 gPi[0x100];
u16 gMem[0x100];

bool linked()
{
    return (gCp[1] >> 4) & 1;  // __GXFifoLink: cpEnable bit 4
}

// --- memory as the GP sees it ---------------------------------------------------

// Port memory outside MEM1 (static data of the libraries: the game's sprite
// display list, the SDK's default texture) gets physical addresses in a window
// above MEM1, 1 MB at a time (two windows from each first use, for data that
// crosses a window border): the SDK's pointer-to-physical conversions call
// re4_gx_physical (patch 0031) instead of masking the pointer.
const u32 kAliasBase = 0x03000000;
const u32 kAliasWindow = 0x00100000;
const int kAliasSlots = 16;
// host address of each window, 0 = free: written by the game's thread, read also by the GP thread
// (gx_thread.cpp)
std::atomic<uintptr_t> gAlias[kAliasSlots];
bool gAliasFullLogged;
std::atomic<uint32_t> gAliasGeneration{0};  // windows given out (re4gx::aliasGeneration)

inline uintptr_t alias(int s)
{
    return gAlias[s].load(std::memory_order_acquire);
}

u32 aliasOf(uintptr_t pointer)
{
    uintptr_t window = pointer & ~(uintptr_t) (kAliasWindow - 1);
    for (int s = 0; s < kAliasSlots; s++) {
        if (alias(s) == window) {
            return kAliasBase + (u32) s * kAliasWindow + (u32) (pointer - window);
        }
    }
    for (int s = 0; s + 1 < kAliasSlots; s += 2) {
        if (alias(s) == 0 && alias(s + 1) == 0) {
            gAlias[s + 1].store(window + kAliasWindow, std::memory_order_release);
            gAlias[s].store(window, std::memory_order_release);
            gAliasGeneration.fetch_add(1);
            return kAliasBase + (u32) s * kAliasWindow + (u32) (pointer - window);
        }
    }
    if (!gAliasFullLogged) {
        gAliasFullLogged = true;
        re4_log("GX: no physical window left for port memory at %p", (void*) pointer);
    }
    return 0;
}

// --- display list recording (unlinked CPU FIFO) -----------------------------

u32 gPiSet = 0xFFFFFFFF;  // PI write pointer as this file last wrote it
u32 gWrite;               // byte-exact physical write position
bool gOverflow;

void toMemory(const u8* bytes, int n)
{
    if (gPi[5] != gPiSet) {
        // the library attached another FIFO (GXSetCPUFifo): start at its pointer (a list may be
        // recorded over one the vertex jobs still read; with the GP thread it catches up first)
        if (re4gx::gThreaded) {
            re4gx::sync();
        }
        re4gx::finishJobs();
        gWrite = gPi[5] & 0x03FFFFE0;
        gOverflow = false;
    }
    u32 end = (gPi[4] & 0x03FFFFFF) + 4;  // DisplayListFifo.top = list + size - 4
    for (int i = 0; i < n; i++) {
        u8* at = gWrite < end ? re4gx::memory(gWrite, 1) : nullptr;
        if (!at) {
            gOverflow = true;
            break;
        }
        *at = bytes[i];
        gWrite++;
    }
    // the pipe writes whole 32-byte bursts; GXEndDisplayList reads the size
    // from here after GXFlush has pushed 32 bytes of NOPs behind the list
    gPi[5] = (gWrite & 0x03FFFFE0) | (gOverflow ? 1u << 26 : 0);
    gPiSet = gPi[5];
}

void put(const u8* bytes, int n)
{
    if (linked()) {
        if (re4gx::gThreaded) {
            re4gx::ringPut(bytes, (size_t) n);
        } else {
            re4gx::feed(bytes, (size_t) n);
        }
    } else {
        toMemory(bytes, n);
    }
}

// --- the PE -------------------------------------------------------------------

// raised by the decoder (with the GP thread on that thread), delivered on the game's thread
std::atomic<bool> gPendingFinish{false};
std::atomic<bool> gPendingToken{false};
std::atomic<u16> gToken{0};
bool gDelivering;

}  // namespace

namespace re4gx {

uint8_t* memory(uint32_t physical, uint32_t size)
{
    if (physical < RE4_MEM1_SIZE) {
        if (size > RE4_MEM1_SIZE - physical) {
            return nullptr;
        }
        return (uint8_t*) (uintptr_t) (RE4_MEM1_BASE + physical);
    }
    if (physical >= kAliasBase && physical < kAliasBase + kAliasSlots * kAliasWindow) {
        u32 s = (physical - kAliasBase) / kAliasWindow;
        u32 offset = (physical - kAliasBase) % kAliasWindow;
        if (alias(s) == 0) {
            return nullptr;
        }
        u32 available = kAliasWindow - offset;
        if (s + 1 < kAliasSlots && alias(s + 1) == alias(s) + kAliasWindow) {
            available += kAliasWindow;
        }
        if (size > available) {
            return nullptr;
        }
        return (uint8_t*) (alias(s) + offset);
    }
    return nullptr;
}

uint32_t aliasGeneration()
{
    return gAliasGeneration.load();
}

uint8_t* memorySpan(uint32_t physical, uint32_t* available)
{
    *available = 0;
    if (physical < RE4_MEM1_SIZE) {
        *available = RE4_MEM1_SIZE - physical;
        return (uint8_t*) (uintptr_t) (RE4_MEM1_BASE + physical);
    }
    if (physical >= kAliasBase && physical < kAliasBase + kAliasSlots * kAliasWindow) {
        u32 s = (physical - kAliasBase) / kAliasWindow;
        u32 offset = (physical - kAliasBase) % kAliasWindow;
        if (alias(s) == 0) {
            return nullptr;
        }
        u32 span = kAliasWindow - offset;
        if (s + 1 < kAliasSlots && alias(s + 1) == alias(s) + kAliasWindow) {
            span += kAliasWindow;
        }
        *available = span;
        return (uint8_t*) (alias(s) + offset);
    }
    return nullptr;
}

uint8_t* listMemory(uint32_t address, uint32_t size)
{
    if (address >= RE4_MEM1_BASE && address - RE4_MEM1_BASE < RE4_MEM1_SIZE) {
        return memory(address - RE4_MEM1_BASE, size);
    }
    if (address < kAliasBase + kAliasSlots * kAliasWindow) {
        return memory(address, size);  // physical
    }
    // a pointer to port memory outside MEM1 (it fits the word: 32-bit hosts,
    // and LP64 hosts where the game's libraries and stacks lie below 4 GB,
    // milestone 12 way A; GXCallDisplayList writes the pointer itself, e.g.
    // the sprite quad g_EspCommonDisplayList): only the game's own; any other
    // value is a stream that lost its place, and reading there would crash
    if (size == 0) {
        return nullptr;
    }
    const uint8_t* list = (const uint8_t*) (uintptr_t) address;
    // on the GP thread (gx_thread.cpp) only the game's libraries: the check of the threads' stacks
    // belongs to the game's thread
    int (*valid)(const void*) = re4gx::gThreaded ? re4_game_library_ptr : re4_valid_port_ptr;
    if (!valid(list) || !valid(list + size - 1)) {
        return nullptr;
    }
    return (uint8_t*) list;
}

void peFinish()
{
    gPendingFinish.store(true);
}

void peToken(uint16_t token, bool interrupt)
{
    if (interrupt) {
        gToken.store(token);
        gPendingToken.store(true);
    } else {
        __atomic_store_n(&gPe[7], token, __ATOMIC_RELAXED);  // the GP thread: the game may read it meanwhile
    }
}

}  // namespace re4gx

extern "C" {

void re4_gx_put_u8(unsigned char v)
{
    put(&v, 1);
}

void re4_gx_put_u16(unsigned short v)
{
    const u8 b[2] = {(u8) (v >> 8), (u8) v};
    put(b, 2);
}

void re4_gx_put_u32(unsigned int v)
{
    const u8 b[4] = {(u8) (v >> 24), (u8) (v >> 16), (u8) (v >> 8), (u8) v};
    put(b, 4);
}

// The owner of the draws that follow (re4_gx_frame.h RE4_GX_OP_OWNER, patch 0137): a command of
// the port, byte 0x02 (the GameCube's command processor has none), and four words.
void re4_gx_put_owner(unsigned int object, unsigned int function, unsigned int table, unsigned int life)
{
    re4_gx_put_u8(0x02);
    re4_gx_put_u32(object);
    re4_gx_put_u32(function);
    re4_gx_put_u32(table);
    re4_gx_put_u32(life);
}

// The figures' real-time shadows (re4_gx_frame.h RE4_GX_OP_SHADOW, runtime/rt_shadow.cpp): a command of the port,
// byte 0x03, and four words.
void re4_gx_put_shadow(float x, float y, float z, unsigned int strength)
{
    re4_gx_put_u8(0x03);
    re4_gx_put_f32(x);
    re4_gx_put_f32(y);
    re4_gx_put_f32(z);
    re4_gx_put_u32(strength & 0xFF);
}

// Stage 6: byte 0x05, the count, the ambient, then 15 words a light (gx_decode.cpp makes RE4_GX_OP_SHADOW of 2 + 15 k
// words, the first 0x10 | k).
void re4_gx_put_shadow_lights2(int count, const float* data)
{
    if (count < 1 || !data) {
        return;
    }
    if (count > 3) {
        count = 3;
    }
    re4_gx_put_u8(0x05);
    re4_gx_put_u8((unsigned char) count);
    for (int i = 0; i < 1 + count * 15; i++) {
        re4_gx_put_f32(data[i]);
    }
}

// 1.2.2: byte 0x06, the count, the ambient, 15 words a light as stage 6, then the camera's view matrix (3 x 4
// words, pG->Camera.v_mat): the renderer anchors the parallel lights' maps to the world with it, so that their texels
// stay where they are on the ground while the camera turns (gx_decode.cpp: RE4_GX_OP_SHADOW of 2 + 15 k + 12 words, the
// first 0x20 | k).
void re4_gx_put_shadow_lights3(int count, const float* data, const float* view)
{
    if (count < 1 || !data || !view) {
        return;
    }
    if (count > 3) {
        count = 3;
    }
    re4_gx_put_u8(0x06);
    re4_gx_put_u8((unsigned char) count);
    for (int i = 0; i < 1 + count * 15; i++) {
        re4_gx_put_f32(data[i]);
    }
    for (int i = 0; i < 12; i++) {
        re4_gx_put_f32(view[i]);
    }
}

// Stage 5: byte 0x04, the count, then five words a light (gx_decode.cpp makes RE4_GX_OP_SHADOW of 1 + 5 k words).
void re4_gx_put_shadow_lights(int count, const float* lights)
{
    if (count < 1 || !lights) {
        return;
    }
    if (count > 3) {
        count = 3;
    }
    re4_gx_put_u8(0x04);
    re4_gx_put_u8((unsigned char) count);
    for (int i = 0; i < count * 5; i++) {
        re4_gx_put_f32(lights[i]);
    }
}

void re4_gx_put_s8(signed char v)
{
    re4_gx_put_u8((unsigned char) v);
}

void re4_gx_put_s16(short v)
{
    re4_gx_put_u16((unsigned short) v);
}

void re4_gx_put_s32(int v)
{
    re4_gx_put_u32((unsigned int) v);
}

void re4_gx_put_f32(float v)
{
    u32 bits;
    memcpy(&bits, &v, 4);
    re4_gx_put_u32(bits);
}

void* re4_gx_register_block(unsigned int paddr)
{
    switch (paddr) {
    case 0xC000000:
        return gCp;
    case 0xC001000:
        return gPe;
    case 0xC003000:
        return gPi;
    case 0xC004000:
        return gMem;
    }
    re4_log("GX: unknown register block 0x%08x", paddr);
    return gMem;
}

unsigned int re4_gx_physical(const void* pointer)
{
    uintptr_t p = (uintptr_t) pointer;
    if (p >= RE4_MEM1_BASE && p - RE4_MEM1_BASE < RE4_MEM1_SIZE) {
        return (unsigned int) (p - RE4_MEM1_BASE);
    }
    if (p < RE4_MEM1_SIZE) {
        return (unsigned int) p;  // a physical address already (or NULL)
    }
    return aliasOf(p);
}

void* re4_gx_cached(unsigned int physical)
{
    physical &= 0x03FFFFFF;
    if (physical >= kAliasBase) {
        return re4gx::memory(physical, 0);
    }
    return (void*) (uintptr_t) (RE4_MEM1_BASE + physical);
}

}  // extern "C"

namespace {
// The depth map GXPeekZ answers from (re4_gx_frame.h, BP 0x5B). The core thread reads single cells
// while the renderer's thread writes the next map over them: a cell is one word, a mix of two
// pictures' cells is harmless.
unsigned int gDepthOwn[RE4_GX_DEPTH_W * RE4_GX_DEPTH_H];
unsigned int gDepthOwnSerial;
const unsigned int* gDepthCells = gDepthOwn;
const unsigned int* gDepthSerial = &gDepthOwnSerial;
// The pictures by number (24 bits, never 0): the marker carries the number of the picture that peeked,
// and the renderer hands its map over with that number. Counting markers against maps instead drifted
// apart with every map the renderer left out (the GPU behind, a renderer made anew when the resolution
// changed): after 8 the answer stayed "far" for good, the glow shone through walls again (Retroid,
// 26.10.2026).
unsigned int gPeekPicture = 1;
bool gPeekMarked;           // this picture has its marker
bool gPeekStaleCounted;     // this picture counted in gPeekStaleRun
unsigned int gPeekStaleRun; // pictures in a row that peeked without a fresh map
unsigned int gPeekMarkers, gPeekAnswered, gPeekFar, gPeekHidden;
// a map at most this many pictures old answers (the renderer hands it over a picture or two later)
const unsigned int kPeekFresh = 8;
// a renderer that hands over no fresh map for this many peeking pictures in a row (2 s) does not
// deliver any more: "far" as without maps
const unsigned int kPeekGiveUp = 60;
// How old the maps are that answer (pictures between the one that peeks and the map's; 0.98.5, the glows
// that flash through a wall or Leon's head for a picture: on the GameCube the game reads this picture's depth,
// here an earlier picture's, and an edge that moved since lets a glow through). Counted per peeking picture;
// a log line every 900 pictures that peeked ("GXPeekZ: ...").
unsigned int gPeekAge[9];        // ages 0..7, [8]: 8 and the stale ones
unsigned int gPeekAgeCounted;    // the picture whose age is counted
unsigned int gPeekPictures;      // pictures that peeked since the last line
unsigned int gPeekLastAnswered, gPeekLastFar, gPeekLastHidden;
void peekAgeNote(unsigned int age)
{
    if (gPeekAgeCounted == gPeekPicture) {
        return;
    }
    gPeekAgeCounted = gPeekPicture;
    gPeekAge[age < 8 ? age : 8]++;
    if (++gPeekPictures < 900) {
        return;
    }
    re4_log("GXPeekZ: %u pictures peeked, map ages 1: %u, 2: %u, 3: %u, 4: %u, 5: %u, 6-7: %u, 8 or more: %u; "
            "%u answered, %u far (no map), %u hidden (map too old)",
            gPeekPictures, gPeekAge[1], gPeekAge[2], gPeekAge[3], gPeekAge[4], gPeekAge[5], gPeekAge[6] + gPeekAge[7],
            gPeekAge[8], gPeekAnswered - gPeekLastAnswered, gPeekFar - gPeekLastFar, gPeekHidden - gPeekLastHidden);
    memset(gPeekAge, 0, sizeof(gPeekAge));
    gPeekPictures = 0;
    gPeekLastAnswered = gPeekAnswered;
    gPeekLastFar = gPeekFar;
    gPeekLastHidden = gPeekHidden;
}
}  // namespace

extern "C" {

void re4_gx_depth_put(const unsigned int* cells, unsigned int serial)
{
    memcpy(gDepthOwn, cells, sizeof(gDepthOwn));
    __atomic_store_n(&gDepthOwnSerial, serial, __ATOMIC_RELEASE);
}

void re4_gx_depth_source(const unsigned int* cells, const unsigned int* serial)
{
    gDepthCells = cells ? cells : gDepthOwn;
    gDepthSerial = serial ? serial : &gDepthOwnSerial;
}

void re4_gx_peek_new_frame(void)
{
    gPeekMarked = false;
    gPeekStaleCounted = false;
    gPeekPicture = (gPeekPicture + 1) & 0x00FFFFFF;
    if (gPeekPicture == 0) {
        gPeekPicture = 1;
    }
}

unsigned int re4_gx_peek_picture(void)
{
    return gPeekPicture;
}

void re4_gx_peek_stats(unsigned int* answered, unsigned int* far, unsigned int* marked)
{
    *answered = gPeekAnswered;
    *far = gPeekFar;
    *marked = gPeekMarkers;
}

unsigned int re4_gx_peek_hidden(void)
{
    return gPeekHidden;
}

unsigned int re4_gx_efb_peek(unsigned short x, unsigned short y, int z)
{
    if (!z) {
        return 0;  // colour: black
    }
    // the first depth peek of a picture asks the renderer for the picture's depth: a marker in the
    // stream, a BP register the GameCube does not have (like 0x5A, the autofocus's), with the picture's
    // number
    if (!gPeekMarked) {
        gPeekMarked = true;
        gPeekMarkers++;
        re4_gx_put_u8(0x61);
        re4_gx_put_u32(0x5Bu << 24 | gPeekPicture);
    }
    const unsigned int serial = __atomic_load_n(gDepthSerial, __ATOMIC_ACQUIRE) & 0x00FFFFFF;
    if (serial == 0) {
        gPeekFar++;
        return 0x00FFFFFF;  // no map (a renderer without them): depth far, nothing in front, as before
    }
    const unsigned int age = (gPeekPicture - serial) & 0x00FFFFFF;
    peekAgeNote(age);
    if (age > kPeekFresh) {
        // the map is of an older view (the peeks start when a torch comes into view: the last map is
        // from when one was seen before): in front, the glow waits for the map of this view a picture
        // or two later instead of flashing through the wall
        if (!gPeekStaleCounted) {
            gPeekStaleCounted = true;
            gPeekStaleRun++;
        }
        if (gPeekStaleRun > kPeekGiveUp) {
            gPeekFar++;
            return 0x00FFFFFF;
        }
        gPeekHidden++;
        return 0;
    }
    gPeekStaleRun = 0;
    const unsigned cx = (x >= RE4_GX_DEPTH_W * 2 ? RE4_GX_DEPTH_W * 2 - 1 : x) >> 1;
    const unsigned cy = (y >= RE4_GX_DEPTH_H * 2 ? RE4_GX_DEPTH_H * 2 - 1 : y) >> 1;
    gPeekAnswered++;
    return gDepthCells[cy * RE4_GX_DEPTH_W + cx] & 0x00FFFFFF;
}

namespace {

// The PE's interrupts raised so far
void deliverRaised()
{
    if (gPendingToken.exchange(false)) {
        __atomic_store_n(&gPe[7], gToken.load(), __ATOMIC_RELAXED);
        re4_os_hw_interrupt(0x12);  // __OS_INTERRUPT_PI_PE_TOKEN
    }
    if (gPendingFinish.exchange(false)) {
        re4_os_hw_interrupt(0x13);  // __OS_INTERRUPT_PI_PE_FINISH
    }
}

}  // namespace

void re4_gx_deliver_interrupts(void)
{
    if (gDelivering) {
        return;
    }
    gDelivering = true;
    // the GP catches up first: on the game's thread what has arrived, on the GP thread
    // (gx_thread.cpp) everything sent so far
    re4gx::catchUp();
    deliverRaised();
    gDelivering = false;
}

// A thread starts waiting (OSSleepThread): without the GP thread as re4_gx_deliver_interrupts; with
// it (RE4_GX_THREAD=1) only what the GP finished so far, without waiting for the rest: the game's
// other threads go on meanwhile, as on the GameCube. A thread that waits for the GP (GXDrawDone) is
// woken once the OS has no thread to run: re4_gx_gp_idle_work (the OS's idle loop, vi.cpp) waits for
// the GP then (07.11.2026: catching up at every wait left the GP thread's work beside the game's
// thread only 11 of 28 ms a frame in r100)
void re4_gx_deliver_finished(void)
{
    if (!re4gx::gThreaded) {
        re4_gx_deliver_interrupts();
        return;
    }
    if (gDelivering) {
        return;
    }
    gDelivering = true;
    deliverRaised();
    gDelivering = false;
}

// The OS has no thread to run (re4_os_idle): 1 when the GP thread still works or raised interrupts
// not delivered yet: the caller waits for it then (re4_gx_deliver_interrupts) instead of sleeping
// until the next retrace
int re4_gx_gp_idle_work(void)
{
    return re4gx::gThreaded && (re4gx::busy() || gPendingToken.load() || gPendingFinish.load());
}

}  // extern "C"
