#ifndef RE4_CORE_IPC_H
#define RE4_CORE_IPC_H

// The game core in a process of its own (port/docs/32bit-kernprozess.md):
// what the app (core_mode.cpp through re4_core_client.h) and the core process
// (host/coreproc.cpp) share. A 32-bit device whose Java heap lies on MEM1
// (ART's "dalvik-main space" at 0x80000000, Android 14) cannot hold the core
// in the app's process; the core then runs in a program without Java, and the
// app's table of core calls (core_mode.cpp CoreApi) goes to it:
//
//   shared memory   input (controller and vsync queues, gyro), mirrors the
//                   core process writes every game frame (rumble, frames),
//                   the state frames (three buffers), the sound ring, and
//                   three GX slots with a memory piece of their own each
//   the socket      commands and replies (start, state, pause, memory card,
//                   log), new GX memory pieces (their file descriptor), the
//                   end of either side (the socket closes)
//
// Both processes are the same program width (the app's ABI), so the
// structures below have the same layout on both sides. Plain C++ and the
// core's interface headers only: the app is compiled separately.
#include "re4_card_files.h"
#include "re4_core.h"
#include "re4_gx_frame.h"

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#include <string>
#include <vector>

namespace re4ipc {

const uint32_t kMagic = 0x43344552;  // "RE4C"
const uint32_t kVersion = 5;  // 5: GxInfo::coreCpuUs (0.99.12)
// the socket in the core process: file 3, inherited
const int kSocketFd = 3;

// --- messages ------------------------------------------------------------------
//
// A header, then `length` bytes. A file descriptor travels with the header
// (SCM_RIGHTS). Replies carry the request's id; requests without a reply have
// id 0. Reply payloads: `b` bytes of text (with its 0), then data.
enum MsgType : uint32_t {
    // core process -> app
    kHello = 1,    // a = pid, b = text length, c = control size; text: problem ("" = ready),
                   // then the address map; fd: the control block
    kSegment = 2,  // a = slot, b = generation, c = size; fd: the slot's new memory piece
    kReply = 3,    // a = result, b = text length; payload: text, data
    // app -> core process
    kStart = 10,       // payload: data folder, 0, module folder, 0 -> a = 1 running; text: message
    kState = 11,       // -> a = Re4CoreState; text: re4_core_message
    kPause = 12,       // a = on, b = wait ms -> a = stands
    kDebugMenu = 13,   // (no reply)
    kSetDof = 14,      // a = on (no reply)
    kLogTail = 15,     // a = size -> text
    kCardList = 16,    // a = max -> a = n or error; data: n Re4CardFile
    kCardFree = 17,    // -> a = blocks or error
    kCardName = 18,    // a = index, b = size -> a = result; text: name
    kCardExport = 19,  // a = index, b = capacity, c = note size -> a = bytes or error; text: note; data: .gci
    kCardImport = 20,  // a = replace, c = note size; payload: .gci -> a = result; text: note
    kHang = 21,        // a = seconds: where the game thread is, into the crash file (no reply)
    kCrashFile = 22,   // fd: the crash file (no reply)
    kSetLetterbox = 23,  // a = off (no reply)
    kTouch = 24,         // a, b = the tap's u, v as float bits (no reply)
    kSwipe = 25,         // a = 1 next tab, -1 the one before (no reply)
    kSlash = 26,         // a = the swipe's tilt as float bits (no reply)
    kInstant = 28, // a = operation -> result; data: Re4InstantInfo
    kSetFastCores = 27,  // a = on: Force Performance (no reply)
    kRestartGame = 29,   // a = the game's language with the European discs, 2..6 (0: as it is): restart (no reply)
    kDiscProblem = 30,   // -> text: re4_core_disc_problem
    kSetCheats = 31,     // a = the cheat switches (no reply)
    kCheatAction = 32,   // a = the cheat button -> a = result (re4_core_cheat_action)
    kAimTurn = 33,       // a, b = a swipe's yaw, pitch as float bits (no reply; re4_core_aim_turn)
    kSetPotato = 34,     // a = the Potato mode bits (no reply; re4_core_set_potato)
    kSetAim = 35,        // a = the aim settings (no reply; re4_core_set_aim)
    kSetSoundVolume = 36,  // a = music | effects << 8, percent (no reply; re4_core_set_sound_volume)
    kSetLaserColour = 38,  // a = the laser sight's colour 0..3 (no reply; re4_core_set_laser_colour)
    kRoomOutline = 37,     // a = max edges -> a = edges; data: 2 words info, then 5 floats an edge (re4_core_room_outline)
    kRoomPickups = 55,     // a = max pickups -> a = pickups; data: 2 words info, then 4 floats each (re4_core_room_pickups,
                           // 1.1.6; 54 is taken by the paused "move and aim" work)
    kSetViewAspect = 39,   // a = the 3D's aspect x 10000, 0 the game's (no reply; re4_core_set_view_aspect, "Native")
    kSetHudLayout = 40,    // a = rows, b = stretch x 10000, c = flags (no reply; re4_core_set_hud_layout)
    kSetViewDistance = 41, // a = percent of the room's view (no reply; re4_core_set_view_distance, patch 0223)
    kSetCpuSkip = 42,      // a = on: the game's own frame skip (no reply; re4_core_set_cpu_skip, patch 0227)
    kZoom = 43,            // a = notches of the mouse wheel, up positive (no reply; re4_core_zoom, 0.99.12)
    kSetEnemyRandom = 44,  // a = the seed of "Random enemies", 0 off (no reply; re4_core_set_enemy_random, 0.99.12)
    kSetGentleQte = 45,    // a = on: Professional's quick-time events as Normal's (no reply; re4_core_set_gentle_qte, 0.99.15)
    kRtShadows = 46,       // -> a = the real-time shadows the core knows (re4_core_rt_shadows; an older core process
                           // replies -1 "unknown command")
    kBodyTurn = 47,        // a = Leon's turn in radians as float bits (no reply; re4_core_body_turn, 1.0)
    kLeonJacket = 48,      // a = on: the cheat "Leon's jacket" (no reply; re4_core_set_leon_jacket, 1.0)
    kNeckBreak = 57,       // a = on: the cheat "HUNK's neck break" (no reply; re4_core_set_neck_break, 1.2.2)
    kAchievements = 59,    // a = op, b = arg, c = the text's size -> a = the result, text: the state (op 2)
                           // (re4_core_achievements, 1.3.0)
    kPhotoInput = 53,      // a, b, c = the free camera's input (no reply; re4_core_photo_input, 1.1.0)
    kPhotoMode = 52,       // a = op (1 on, 0 off, 2 mask), b = the mask (no reply; re4_core_photo_mode, 1.1.0)
    kSetMoreEnemies = 51,  // a = the seed of "More enemies", 0 off (no reply; re4_core_set_more_enemies, 1.1.0)
    kQuickReload = 50,     // one reload without the aim (no reply; re4_core_quick_reload, 1.1.0)
    kMoveAim = 54,         // a, b = the left stick x (right), y (forward) as float bits (no reply; re4_core_move_aim, 1.1.5)
    kQuickWeapon = 56,     // a = how -> a = switches done; data: 4 words (place, count | 0x10000 for the
                           // grenades' list since 1.2.8, the gauge's left and lowest row), then the name, 40 bytes
                           // (re4_core_quick_weapon, 1.1.7)
    kMouseMenu = 49,       // a, b = the pointer's u, v as float bits, c = a click (no reply; re4_core_mouse_menu, 1.1.0)
    kSetDrawless = 90,     // a = one chunk in a with its draws, 0 all (the OUYA app only; no reply; re4_gx_set_drawless);
                           // far above master's numbers, so the next ones there do not collide
};

struct MsgHeader {
    uint32_t type;
    uint32_t id;
    int32_t a, b, c;
    uint32_t length;
};

// --- shared memory ---------------------------------------------------------------

// 8 (the OUYA branch, 07.11.2026; master 3): the OUYA app holds the chunks it has not drawn yet in
// their slots instead of copying them out (2.5 MB a picture in r100)
const int kGxSlots = 8;
const uint32_t kPadQueue = 64;    // a tap between two game frames is not lost (re4_pad_live)
const uint32_t kVsyncQueue = 16;
const uint32_t kAudioFrames = 4096;  // the sound ring (a power of two)
const uint32_t kAudioMaxChannels = 8;  // the ring holds 6: the stereo, then the four channels (DPL2)
const uint32_t kSnapshotNew = 4;     // Control::snapshotMiddle: the buffer is newer than the reader's

// The GX slot's states. The core process fills a FREE slot (FILLING) and
// publishes it (READY); the app takes it (READING) and gives it back
// (RELEASED); the core process then releases the core's chunk (FREE).
enum SlotState : uint32_t { kSlotFree, kSlotFilling, kSlotReady, kSlotReading, kSlotReleased };

// Re4GxChunk without its pointers (offsets into the slot's memory piece instead)
struct GxInfo {
    uint32_t version, sequence, flags;
    uint32_t opWords, vertexBytes, indexCount, blobBytes;
    uint32_t xfbAddress, xfbWidth, xfbHeight;
    uint32_t draws, vertexCount, textureBytes;
    uint32_t coreCpuUs;  // Re4GxChunk::coreCpuUs (0.99.12)
};

struct alignas(64) GxSlot {
    std::atomic<uint32_t> state;
    uint32_t epoch;       // the app's detach count when the core process took the chunk
    uint32_t order;       // publication order
    uint32_t generation;  // of the memory piece holding the data (kSegment)
    uint32_t opOffset, vertexOffset, indexOffset, blobOffset;
    GxInfo info;
    uint32_t hashLo, hashHi;  // RE4_CORE_IPC_CHECK=1: of the core's chunk (checks)
};

// A futex word: the app rings, a thread of the core process waits.
struct alignas(64) Bell {
    std::atomic<uint32_t> seq;
};

struct Control {
    uint32_t magic, version, size;
    uint32_t pid;
    uint32_t snapshotOffset;  // three Re4CoreSnapshot from here
    uint32_t audioOffset;     // kAudioFrames * audioChannels int16 from here
    uint32_t depthOffset;     // RE4_GX_DEPTH_W * RE4_GX_DEPTH_H uint32 from here (the app writes)
    // 6 per frame: the stereo (re4_core_audio), then front left, front right, rear left, rear
    // right (re4_core_audio4, Dolby Pro Logic II): one read of the core for both, the app plays one
    uint32_t audioChannels, audioRate;
    uint32_t check;           // RE4_CORE_IPC_CHECK in the core process: hashes filled in

    Bell inputBell, gxBell, audioBell;
    Bell audioDone;  // the core process wrote sound (the app waits for it when the ring is short)

    // app -> core process (one producer each, the app holds a lock)
    alignas(64) std::atomic<uint32_t> padHead, padTail;
    Re4CorePad pads[kPadQueue];
    std::atomic<uint32_t> vsyncHead, vsyncTail;
    int64_t vsyncs[kVsyncQueue];
    std::atomic<uint32_t> gyroSeq, gyroYaw, gyroPitch;  // a sequence lock; the floats as bits

    // core process -> app, written once per game frame (its frame hook)
    alignas(64) std::atomic<uint32_t> rumble, frames;
    std::atomic<int32_t> freeAt;
    std::atomic<uint32_t> audioStats[5];
    std::atomic<uint32_t> audioSurround;  // re4_core_audio_surround: the game plays in Dolby Pro Logic II
    // the state frames: the index of the middle buffer | kSnapshotNew
    std::atomic<uint32_t> snapshotMiddle;
    uint32_t snapshotHashLo[3], snapshotHashHi[3];  // RE4_CORE_IPC_CHECK=1

    // the depth of the last picture for the game's GXPeekZ: the app's renderer writes the cells at
    // depthOffset, then the serial (re4_gx_frame.h, runtime/gx_fifo.cpp); the core process reads cells
    alignas(64) std::atomic<uint32_t> depthSerial;

    // GX: the app's detach count, and the count and time (ms) of its last poll
    alignas(64) std::atomic<uint32_t> appEpoch, pollEpoch, pollMs;
    GxSlot slots[kGxSlots];

    // the sound ring: the core process writes, the app reads. audioWant: the ring position the
    // app needs now (its read before last plus the frames of this read): an AudioTrack takes
    // its frames in bursts, several reads at once, more than the ring keeps ahead
    alignas(64) std::atomic<uint32_t> audioWrite, audioRead, audioWant;

    // what the core process passed on (the report, the checks)
    alignas(64) std::atomic<uint32_t> padsForwarded, vsyncsForwarded, gyroForwarded, snapshotsCopied;
    std::atomic<uint32_t> chunksCopied, chunksDropped, segmentsMade, audioForwarded;
    std::atomic<uint32_t> audioCoreSilence;  // frames the core filled with silence (its ring ran dry)
};

static_assert(std::atomic<uint32_t>::is_always_lock_free, "shared atomics must be lock-free");
static_assert(std::atomic<int32_t>::is_always_lock_free, "shared atomics must be lock-free");

// The bytes of the control block (header, three state frames, the sound ring).
size_t controlBytes();
void controlInit(Control* c, uint32_t pid);

// A shared memory piece of `size` bytes (memfd_create, on Android else
// ASharedMemory); -1 when there is none. Its pages are taken when touched.
int shmCreate(const char* name, size_t size);
void* shmMap(int fd, size_t size);

// The bell: ring wakes the waiter; wait returns when the bell rang since
// `seen` (the value read before looking for work) or after timeoutMs.
void ring(Bell& bell);
void waitBell(Bell& bell, uint32_t seen, int timeoutMs);

// Messages on a stream socket; `fd` >= 0 travels with the header. The caller
// holds the socket's write lock. False when the other side is gone.
bool sendMsg(int sock, const MsgHeader& header, const void* payload, int fd = -1);
// One message; *fd gets a file descriptor that came with it (else -1).
bool receiveMsg(int sock, MsgHeader& header, std::vector<char>& payload, int* fd);

// FNV-1a over a GX chunk's data and its fields (RE4_CORE_IPC_CHECK)
uint64_t hashChunk(const GxInfo& info, const void* ops, const void* vertices, const void* indices,
                   const void* blob);
// over the parts of a state frame the app reads (its counts)
uint64_t hashSnapshot(const Re4CoreSnapshot& s);
// copies those parts only (a state frame is 1.3 MB, a game frame uses a fraction)
void copySnapshot(Re4CoreSnapshot& to, const Re4CoreSnapshot& from);

void fillInfo(GxInfo& info, const Re4GxChunk& c);
uint32_t nowMs();

}  // namespace re4ipc

#endif
