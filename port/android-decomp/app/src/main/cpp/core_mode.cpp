// Core mode (armeabi-v7a): JNI of com.ast.re4decomp.CoreBridge. Loads the
// game core (libre4_main.so with libre4_platform.so and the module libraries,
// built by port/tools/whole_build_android.sh), reserves the GameCube main
// memory at 0x80000000 as early as the process allows (JNI_OnLoad, before any
// GL work), starts the game in its own thread, passes the controller and draws
// what the game draws: the GX chunks of the core's emulated graphics processor
// with the GX renderer (gx_gl.cpp, port/docs/gx-plan.md step G4), and until
// the first display copy (or with the setting RE4_VIEW=bridge) the published
// state frames with CoreScene.
//
// On 32 bit with MEM1 taken in this process (ART's Java heap at 0x80000000 on
// Android 14 devices) the core runs in a process of its own instead
// (libre4_coreproc.so, port/docs/32bit-kernprozess.md): the table of core
// calls below then goes to it (runtime/re4_core_client.h), the rest of this
// file stays the same. RE4_CORE_PROCESS=1 asks for that on any 32-bit device
// (tests).
#include "core_scene.h"
#include "language_pack_files.h"
#include "gx_auto_level.h"
#include "gx_bench_steps.h"
#include "gx_core.h"
#include "gx_gl.h"
#include "gx_selfcheck.h"
#include "minimap_view.h"
#include "picture_cadence.h"
#include "potato_bits.h"
#include "re4_card_files.h"
#include "re4_core_client.h"
#include "re4_cpu_info.h"
#include "re4_gx_frame.h"
#include "re4_gx_frame_io.h"
#include "tex_pack.h"

#include <EGL/egl.h>
#include <android/log.h>
#ifdef __ANDROID__
#include <android/native_window_jni.h>
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <sys/utsname.h>
#include <ucontext.h>
#include <unistd.h>
#include <jni.h>
#if defined(__aarch64__)
#include <android/dlext.h>
#endif

#include <algorithm>
#include <atomic>
#include <cstdarg>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

#define LOG(...) re4gx::LogTo("RE4Core", __VA_ARGS__)

struct CoreApi {
  void *main{};
  std::string error;
  int (*mem1Init)(void){};
  int (*reserve)(const char *, const char *){};
  int (*start)(void){};
  int (*state)(void){};
  const char *(*message)(void){};
  void (*pad)(const Re4CorePad *){};
  unsigned (*rumble)(void){};
  unsigned (*qteButtons)(void){};  // optional (1.2.5): the quick-time prompt's buttons
  int (*audio)(int16_t *, int){};
  void (*audioStats)(unsigned *){};
  // optional (cores since 20.10.2026): the four channels (Dolby Pro Logic II) and whether the game uses them
  int (*audio4)(int16_t *, int){};
  int (*audioSurround)(void){};
  // optional: a line of the app into the core's log file (the error log's core-log.txt, also without logcat)
  void (*logFileLine)(const char *){};
  const Re4CoreSnapshot *(*acquire)(void){};
  void (*release)(const Re4CoreSnapshot *){};
  int (*logTail)(char *, int){};
  const Re4GxChunk *(*gxAcquire)(void){};
  void (*gxRelease)(const Re4GxChunk *){};
  void (*gxDetach)(void){};
  void (*vsync)(int64_t){};  // optional (cores since M9)
  // optional (cores since M11): the app's menu
  int (*pause)(int, int){};
  void (*debugMenu)(void){};
  void (*setDof)(int){};
  void (*gyro)(float, float){};  // optional (cores since 19.10.2026): gyro aiming
  void (*depth)(const unsigned *, unsigned){};  // optional (cores since 26.10.2026): the depth for the game's GXPeekZ
  void (*setLetterbox)(int){};  // optional (cores since 22.10.2026): 4:3 without the bars
  void (*setFastCores)(int){};  // optional (cores since 24.10.2026): Force Performance
  void (*setPotato)(int){};     // optional (cores since 30.10.2026): Potato mode (bit 0 weather, bit 1 special effects off)
  void (*setSoundVolume)(int){};  // optional (cores since 30.10.2026): music | effects << 8, percent
  void (*setAim)(int){};        // optional (cores since 30.10.2026): bit 0 invert vertical, bit 1 auto aim, bit 2 always run, bits 8.. aim speed in percent
  int (*aimFromGame)(void){};   // optional (cores since 03.11.2026, patch 0188): the game's own "reverse" changed
  int (*vibrationFromGame)(void){};  // optional (cores since 1.1.0): the game's own "vibration" changed
  void (*restartGame)(int){};   // optional (cores since 27.10.2026): new game language, restart (European discs)
  const char *(*discProblem)(void){};  // optional (cores since 27.10.2026): the first unreadable disc file
  void (*setCheats)(int){};      // optional (cores since 27.10.2026): the cheat menu's switches
  int (*cheatAction)(int){};     // optional (cores since 27.10.2026): a cheat menu button
  int (*roomOutline)(float *, int, unsigned *){};  // optional (cores since 04.11.2026): the minimap's room outline
  int (*roomPickups)(float *, int, unsigned *){};  // optional (cores since 1.1.6): the minimap's items and treasures
  void (*setLaserColour)(int){};  // optional (cores since 04.11.2026, patch 0198): the laser sight's colour
  void (*setViewDistance)(int){};  // optional (cores since 09.11.2026, patch 0223): the view distance in percent
  void (*setCpuSkip)(int){};       // optional (cores since 10.11.2026, patch 0227): "Aggressive frame skip"
  void (*setViewAspect)(int){};   // optional (cores since 07.11.2026, patch 0214): "Native", the 3D's aspect x 10000
  void (*setHudLayout)(int, int, int){};  // optional (cores since 07.11.2026, patch 0215): the life gauge's corner
  void (*touch)(float, float){};  // optional (cores since 22.10.2026): a tap on the picture
  void (*aimTurn)(float, float){};  // optional (cores since 29.10.2026): swipe aiming
  void (*moveAim)(float, float){};  // optional (cores since 1.1.5): "Move and aim"
  void (*bodyTurn)(float){};  // optional (cores since 16.11.2026, 1.0): "Turn Leon with mouse / look area"
  void (*zoom)(int){};            // optional (cores since 12.11.2026, 0.99.12): the mouse wheel zooms
  void (*setEnemyRandom)(int){};  // optional (cores since 12.11.2026, 0.99.12): the cheat "Random enemies"
  void (*setMoreEnemies)(int){};  // optional (cores since 1.1.0): the cheat "More enemies"
  void (*setGentleQte)(int){};    // optional (cores since 14.11.2026, 0.99.15): "Gentler QTEs"
  void (*setLeonJacket)(int){};   // optional (cores since 17.11.2026, 1.0): the cheat "Leon's jacket"
  void (*setNeckBreak)(int){};    // optional (cores since 1.2.2): the cheat "HUNK's neck break"
  void (*setRecordingMode)(int){};  // optional (cores since 1.2.9): "Recording mode"
  void (*mouseMenu)(float, float, int){};  // optional (cores since 1.1.0): the mouse in the game's menus
  void (*quickReload)(void){};    // optional (cores since 1.1.0): one reload without the aim
  int (*quickWeapon)(int, char *, int, int *){};  // optional (cores since 1.1.7): "Quick weapon switch"
  int (*achievements)(int, int, char *, int){};  // optional (cores since 1.3.0): the own achievements
  void (*photoMode)(int, int){};  // optional (cores since 1.1.0): photo mode
  void (*photoInput)(int, int, int){};
  int (*rtShadows)(void){};       // optional (cores since 16.11.2026): the real-time shadows the core knows
  void (*swipe)(int){};           // optional (cores since 22.10.2026): a swipe across it
  void (*slash)(float){};         // optional (cores since 22.10.2026): the knife by a swipe
  int (*instant)(int, Re4InstantInfo *){};
  int (*cardList)(Re4CardFile *, int){};
  int (*cardFree)(void){};
  int (*cardName)(int, char *, int){};
  int (*cardExport)(int, unsigned char *, unsigned, char *, int){};
  int (*cardImport)(const unsigned char *, unsigned, int, char *, int){};
  unsigned (*frameCount)(void){};
  int (*gameThread)(void){};
  long (*freeAt)(void){};  // optional: the frame the player became free in the room (state_trace.cpp), -1 not yet
  void (*logFile)(const char *){};  // optional (cores since 21.10.2026): the core's lines into a file
} api;

// The core in a process of its own (useCoreProcess): why, for the report; "" in this process.
std::string coreProcessWhy;
void useCoreProcess(const std::string &why);

template <class F> bool bind(F &slot, const char *name) {
  slot = reinterpret_cast<F>(dlsym(api.main, name));
  if (!slot && api.error.empty()) api.error = std::string("missing in libre4_main.so: ") + name;
  return slot != nullptr;
}

// MEM1 (0x80000000..0x83000000) is held with an inaccessible placeholder
// before the core's libraries load (re4_mem1_init maps over it,
// RE4_MEM1_PLACEHOLDER): on 32 bit as well, since a tester's device (19.10.2026)
// found MEM1 taken when the core reserved it after loading its libraries.
#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif
constexpr unsigned long kMem1Start = 0x80000000ul, kMem1Size = 0x3000000ul;
// the top of the 32-bit address space (the window's end on 64 bit)
constexpr uint64_t kTop32 = 0x100000000ull;

void *reserveFixed(unsigned long at, unsigned long size) {
  void *want = reinterpret_cast<void *>(at);
  void *p = mmap(want, size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED_NOREPLACE, -1, 0);
  if (p == want) return p;
  if (p != MAP_FAILED) munmap(p, size);  // an old kernel took the address as a hint
  return nullptr;
}

// What lies below 4 GB when the core loads, for the error report (address-map.txt):
// MEM1 (and on 64 bit the window above it) has to be free; ART, the zygote and
// the drivers decide what is there before the app runs
std::string gAddressMap;
std::string gMem1Owner;  // the first mapping in MEM1 (the reason when it is taken)

// "start-end perms name" of a /proc/self/maps line
std::string shortMapping(const char *line) {
  char range[64] = "", perms[8] = "";
  int name = 0;
  if (sscanf(line, "%63s %7s %*s %*s %*s %n", range, perms, &name) < 2) return line;
  std::string text = std::string(range) + ' ' + perms;
  if (name > 0 && line[name]) text += std::string(" ") + (line + name);
  while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) text.pop_back();
  return text;
}

void recordLowMappings(const char *when) {
  const uint64_t mem1End = kMem1Start + kMem1Size;
  struct utsname u;
  if (uname(&u) != 0) std::memset(&u, 0, sizeof(u));
  char head[320];
  snprintf(head, sizeof(head), "--- %s (%d-bit process, kernel %s %s; mappings below 4 GB; MEM1 0x80000000..0x83000000%s)\n",
           when, (int)(sizeof(void *) * 8), u.machine, u.release, sizeof(void *) == 8 ? ", window up to 4 GB" : "");
  gAddressMap += head;
  FILE *f = fopen("/proc/self/maps", "re");
  if (!f) {
    gAddressMap += "(cannot read /proc/self/maps)\n";
    return;
  }
  char line[512];
  int lines = 0;
  uint64_t at = kMem1Start, largest = 0, top = 0;
  while (fgets(line, sizeof(line), f)) {
    unsigned long long a, b;
    if (sscanf(line, "%llx-%llx", &a, &b) != 2 || a >= kTop32) continue;
    std::string text = shortMapping(line);
    bool mem1 = a < mem1End && b > kMem1Start;
    if (mem1) {
      text += "   <- MEM1";
      if (gMem1Owner.empty()) gMem1Owner = shortMapping(line);
    } else if (sizeof(void *) == 8 && b > mem1End) {
      text += "   <- window";
    }
    // the vector pages lie in the kernel's part on a 32-bit kernel: no end of a free range
    bool vectors = text.find("[vectors]") != std::string::npos || text.find("[sigpage]") != std::string::npos;
    if (b > at && !vectors) {
      if (a > at && a - at > largest) largest = a - at;
      at = b;
    }
    if (!vectors && b > top) top = b;  // the highest mapping: about where the address space ends
    if (++lines <= 2000) gAddressMap += text + '\n';
    if (mem1 || (sizeof(void *) == 8 && b > kMem1Start)) LOG("below 4 GB: %s", text.c_str());
  }
  fclose(f);
  // above the highest mapping: free on 64 bit; on 32 bit the kernel's part may begin there
  if (sizeof(void *) == 8 && kTop32 > at && kTop32 - at > largest) largest = kTop32 - at;
  char sum[224];
  snprintf(sum, sizeof(sum), "%d mappings below 4 GB; highest ends at 0x%llx; largest free range from 0x80000000 on: %llu MB\n",
           lines, (unsigned long long)top, (unsigned long long)(largest >> 20));
  gAddressMap += sum;
  LOG("%s", sum);
}

#if defined(__aarch64__)
// 64 bit (milestone 12): the game keeps its addresses in 32 bits and tells
// its own from others by bit 31, so everything it reaches lies in the window
// 0x80000000..0xFFFFFFFF. The linker loads the two core libraries into
// ranges reserved at the top of the window. The core puts its module
// libraries and stacks there itself (module_loader.cpp, game_window.cpp).
constexpr unsigned long kWindowStart = 0x83000000ul;
constexpr unsigned long kWindowEnd = 0x100000000ul;

// from the top of the window down, in 16 MB steps (ART and the drivers may
// hold parts of it)
void *reserveInWindow(unsigned long size) {
  for (unsigned long at = kWindowEnd - size; at >= kWindowStart; at -= 16ul << 20) {
    if (void *p = reserveFixed(at, size)) return p;
  }
  return nullptr;
}

// The mapping that holds `addr` (start, end, name), false when none does.
bool mappingAt(unsigned long addr, unsigned long &start, unsigned long &end, std::string &name) {
  FILE *f = fopen("/proc/self/maps", "re");
  if (!f) return false;
  char line[512];
  bool found = false;
  while (!found && fgets(line, sizeof(line), f)) {
    unsigned long a, b;
    int at = 0;
    if (sscanf(line, "%lx-%lx %*s %*s %*s %*s %n", &a, &b, &at) < 2 || addr < a || addr >= b) continue;
    start = a;
    end = b;
    name = at > 0 ? line + at : "";
    while (!name.empty() && (name.back() == '\n' || name.back() == ' ')) name.pop_back();
    found = true;
  }
  fclose(f);
  return found;
}

// ART on arm64 keeps every Java object below 4 GB. Its area for large objects
// ("free list large object space", as large as dalvik.vm.heapsize) comes from
// the 64-bit zygote and lies in the first gap behind the boot image; on the
// Retroid (heapsize 512m) 0x73f8a000..0x93f8a000, over MEM1 (first 64-bit run,
// 17.10.2026). ART fills it from the bottom, objects there never move, and it
// never touches the data of a live byte[]. So the app takes MEM1 from it as the
// data of one array that it holds for the life of the process: arrays are put
// below it until the next one starts at the page before 0x80000000, that one
// reaches to 0x83000000, and the arrays below are let go (ART gets them back as
// free space). Needs the large heap (android:largeHeap): for a moment the
// arrays from the area's fill level up to 0x83000000 count as Java memory.
jobject gMem1Holder;

bool holdMem1InLargeObjectSpace(JNIEnv *env) {
  unsigned long a = 0, b = 0;
  std::string name;
  if (!env || !mappingAt(0x80000000ul, a, b, name) || name.find("large object space") == std::string::npos ||
      b < kWindowStart) {
    return false;
  }
  const unsigned long page = (unsigned long)sysconf(_SC_PAGESIZE);
  const unsigned long holderStart = 0x80000000ul - page;  // the array's own header in the page before MEM1
  // a byte[] taking `bytes` of the area (whole pages: its header is smaller than 64 bytes); its start
  auto take = [&](unsigned long bytes, unsigned long &at) -> jbyteArray {
    jbyteArray array = env->NewByteArray((jsize)(bytes - 64));
    if (env->ExceptionCheck()) {
      env->ExceptionClear();
      return nullptr;
    }
    if (!array) return nullptr;
    void *data = env->GetPrimitiveArrayCritical(array, nullptr);
    at = (unsigned long)data & ~(page - 1);
    if (data) env->ReleasePrimitiveArrayCritical(array, data, JNI_ABORT);
    return data ? array : nullptr;
  };
  std::vector<jbyteArray> below;
  jbyteArray holder = nullptr;
  unsigned long size = 32ul << 20, at = 0;  // first a probe: where the area is filled up to
  char note[256];
  const char *problem = nullptr;
  jbyteArray array = take(size, at);
  for (int step = 0; step < 8 && array && !holder && !problem; step++) {
    unsigned long end = at + size;
    if (at >= a && end <= b && at <= holderStart && end >= kWindowStart) {
      holder = array;
    } else if (at < a || at > holderStart || end > holderStart) {
      problem = "the large object space is filled beyond MEM1's start";
      below.push_back(array);
    } else {
      below.push_back(array);
      unsigned long gap = holderStart - end;
      // up to the holder's page, or for a small gap the holder at once from here
      size = gap >= (1ul << 20) ? gap : kWindowStart - end;
      array = take(size, at);
    }
  }
  if (!holder && !problem) problem = array ? "no array landed at MEM1" : "the Java heap refused the arrays";
  unsigned long filler = 0;
  for (jbyteArray x : below) {
    jsize n = env->GetArrayLength(x);
    filler += (unsigned long)n;
    env->DeleteLocalRef(x);
  }
  if (!holder) {
    snprintf(note, sizeof(note), "MEM1 in ART's large object space %lx-%lx: not possible (%s)\n", a, b, problem);
    gAddressMap += note;
    LOG("%s", note);
    return false;
  }
  gMem1Holder = env->NewGlobalRef(holder);
  env->DeleteLocalRef(holder);
  snprintf(note, sizeof(note),
           "MEM1 held in ART's large object space %lx-%lx: the data of a byte[] at 0x%lx..0x%lx (%lu MB below "
           "let go)\n",
           a, b, at, at + size, filler >> 20);
  gAddressMap += note;
  LOG("%s", note);
  // the placeholder over the array's data, which MEM1 then replaces (re4_mem1_init)
  void *want = reinterpret_cast<void *>(0x80000000ul);
  return mmap(want, kWindowStart - 0x80000000ul, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE | MAP_FIXED,
              -1, 0) == want;
}

void *openInWindow(const char *name, unsigned long size) {
  void *range = reserveInWindow(size);
  if (!range) {
    LOG("no %lu MB below 4 GB for %s", size >> 20, name);
    return nullptr;
  }
  android_dlextinfo info;
  std::memset(&info, 0, sizeof(info));
  info.flags = ANDROID_DLEXT_RESERVED_ADDRESS;
  info.reserved_addr = range;
  info.reserved_size = size;
  void *handle = android_dlopen_ext(name, RTLD_NOW | RTLD_LOCAL, &info);
  if (!handle) {
    munmap(range, size);
  } else {
    LOG("%s at %p", name, range);
  }
  char note[192];
  snprintf(note, sizeof(note), "%s: %s at %p (%lu MB reserved)\n", name, handle ? "loaded" : "NOT loaded", range,
           size >> 20);
  gAddressMap += note;
  return handle;
}
#endif

void loadCore(JNIEnv *env) {
  // libre4_main.so brings libre4_platform.so and libc++_shared.so (DT_NEEDED);
  // the module libraries are loaded by name later (re4_module_load).
  // RTLD_LOCAL: the game's symbols must not serve libraries loaded later
#if defined(__aarch64__)
  recordLowMappings("when the core loads");
  if (reserveFixed(0x80000000ul, kWindowStart - 0x80000000ul)) {
    setenv("RE4_MEM1_PLACEHOLDER", "1", 1);
    gAddressMap += "MEM1 placeholder: reserved\n";
  } else if (holdMem1InLargeObjectSpace(env)) {
    setenv("RE4_MEM1_PLACEHOLDER", "1", 1);
    gAddressMap += "MEM1 placeholder: reserved inside the large object space\n";
  } else if (!gMem1Owner.empty()) {
    // ART's moving heap ("dalvik-main space (region space)", Xiaomi 22081212C, Android 15,
    // 31.10.2026): nothing of it can be held; the core runs in a process of its own as on 32 bit
    // (wish of the project owner, 31.10.2026)
    gAddressMap += "MEM1 placeholder: NOT reserved: the core runs in a process of its own\n";
    useCoreProcess("MEM1 is taken in the app's process (by " + gMem1Owner + ")");
    return;
  } else {
    gAddressMap += "MEM1 placeholder: NOT reserved\n";
  }
  // the platform first, each in a range of its own (its size on x86_64 -O0:
  // libre4_platform 8 MB, libre4_main 10 MB)
  if (openInWindow("libre4_platform.so", 32ul << 20)) {
    api.main = openInWindow("libre4_main.so", 64ul << 20);
  }
#else
  (void)env;
  recordLowMappings("when the core loads");
  // the core's libraries load above it (the game tells its own addresses by bit 31, re4_check_game_address)
  if (reserveFixed(kMem1Start, kMem1Size)) {
    setenv("RE4_MEM1_PLACEHOLDER", "1", 1);
    gAddressMap += "MEM1 placeholder: reserved\n";
  } else if (!gMem1Owner.empty()) {
    // something of this process lies there (ART's Java heap, "dalvik-main space", on Android 14
    // devices: it comes from the zygote): the core runs in a process of its own (decision of the
    // project owner, 20.10.2026: only then). Without a mapping there the system refuses the
    // address, in any process: then the message below says so.
    gAddressMap += "MEM1 placeholder: NOT reserved: the core runs in a process of its own\n";
    useCoreProcess("MEM1 is taken in the app's process (by " + gMem1Owner + ")");
    return;
  } else {
    gAddressMap += "MEM1 placeholder: NOT reserved\n";
  }
  api.main = dlopen("libre4_main.so", RTLD_NOW | RTLD_LOCAL);
#endif
  if (!api.main) {
    const char *e = dlerror();
    api.error = std::string("core libraries missing (port/tools/whole_build_android.sh): ") +
                (e ? e : "?");
    LOG("%s", api.error.c_str());
    return;
  }
  bool ok = bind(api.mem1Init, "re4_mem1_init");
  ok = bind(api.reserve, "re4_core_reserve") && ok;
  ok = bind(api.start, "re4_core_start") && ok;
  ok = bind(api.state, "re4_core_state") && ok;
  ok = bind(api.message, "re4_core_message") && ok;
  ok = bind(api.pad, "re4_core_pad") && ok;
  ok = bind(api.rumble, "re4_core_rumble") && ok;
  ok = bind(api.audio, "re4_core_audio") && ok;
  ok = bind(api.audioStats, "re4_core_audio_stats") && ok;
  ok = bind(api.acquire, "re4_core_acquire") && ok;
  ok = bind(api.release, "re4_core_release") && ok;
  ok = bind(api.logTail, "re4_core_log_tail") && ok;
  ok = bind(api.gxAcquire, "re4_core_gx_acquire") && ok;
  ok = bind(api.gxRelease, "re4_core_gx_release") && ok;
  ok = bind(api.gxDetach, "re4_core_gx_detach") && ok;
  api.vsync = reinterpret_cast<void (*)(int64_t)>(dlsym(api.main, "re4_core_vsync"));
  api.qteButtons = reinterpret_cast<unsigned (*)(void)>(dlsym(api.main, "re4_core_qte_buttons"));
  api.audio4 = reinterpret_cast<int (*)(int16_t *, int)>(dlsym(api.main, "re4_core_audio4"));
  api.audioSurround = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_audio_surround"));
  api.logFileLine = reinterpret_cast<void (*)(const char *)>(dlsym(api.main, "re4_log_file_line"));
  api.pause =reinterpret_cast<int (*)(int, int)>(dlsym(api.main, "re4_core_pause"));
  api.debugMenu = reinterpret_cast<void (*)(void)>(dlsym(api.main, "re4_core_debug_menu"));
  api.setDof = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_dof"));
  api.gyro = reinterpret_cast<void (*)(float, float)>(dlsym(api.main, "re4_core_gyro"));
  api.depth = reinterpret_cast<void (*)(const unsigned *, unsigned)>(dlsym(api.main, "re4_core_gx_depth"));
  api.setLetterbox = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_letterbox"));
  api.setFastCores = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_fast_cores"));
  api.setPotato = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_potato"));
  api.setAim = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_aim"));
  api.aimFromGame = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_aim_from_game"));
  api.vibrationFromGame = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_vibration_from_game"));
  api.setSoundVolume = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_sound_volume"));
  api.restartGame = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_restart_game"));
  api.discProblem = reinterpret_cast<const char *(*)(void)>(dlsym(api.main, "re4_core_disc_problem"));
  api.setCheats = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_cheats"));
  api.cheatAction = reinterpret_cast<int (*)(int)>(dlsym(api.main, "re4_core_cheat_action"));
  api.roomOutline = reinterpret_cast<int (*)(float *, int, unsigned *)>(dlsym(api.main, "re4_core_room_outline"));
  api.roomPickups = reinterpret_cast<int (*)(float *, int, unsigned *)>(dlsym(api.main, "re4_core_room_pickups"));
  api.setLaserColour = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_laser_colour"));
  api.setViewDistance = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_view_distance"));
  api.setCpuSkip = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_cpu_skip"));
  api.setViewAspect = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_view_aspect"));
  api.setHudLayout = reinterpret_cast<void (*)(int, int, int)>(dlsym(api.main, "re4_core_set_hud_layout"));
  api.touch = reinterpret_cast<void (*)(float, float)>(dlsym(api.main, "re4_core_touch"));
  api.aimTurn = reinterpret_cast<void (*)(float, float)>(dlsym(api.main, "re4_core_aim_turn"));
  api.bodyTurn = reinterpret_cast<void (*)(float)>(dlsym(api.main, "re4_core_body_turn"));
  api.moveAim = reinterpret_cast<void (*)(float, float)>(dlsym(api.main, "re4_core_move_aim"));
  api.zoom = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_zoom"));
  api.setEnemyRandom = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_enemy_random"));
  api.setMoreEnemies = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_more_enemies"));
  api.setGentleQte = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_gentle_qte"));
  api.setLeonJacket = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_leon_jacket"));
  api.setNeckBreak = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_neck_break"));
  api.setRecordingMode = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_set_recording_mode"));
  api.mouseMenu = reinterpret_cast<void (*)(float, float, int)>(dlsym(api.main, "re4_core_mouse_menu"));
  api.quickReload = reinterpret_cast<void (*)(void)>(dlsym(api.main, "re4_core_quick_reload"));
  api.quickWeapon = reinterpret_cast<int (*)(int, char *, int, int *)>(dlsym(api.main, "re4_core_quick_weapon"));
  api.achievements = reinterpret_cast<int (*)(int, int, char *, int)>(dlsym(api.main, "re4_core_achievements"));
  api.photoMode = reinterpret_cast<void (*)(int, int)>(dlsym(api.main, "re4_core_photo_mode"));
  api.photoInput = reinterpret_cast<void (*)(int, int, int)>(dlsym(api.main, "re4_core_photo_input"));
  api.rtShadows = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_rt_shadows"));
  api.swipe = reinterpret_cast<void (*)(int)>(dlsym(api.main, "re4_core_swipe"));
  api.slash = reinterpret_cast<void (*)(float)>(dlsym(api.main, "re4_core_slash"));
  api.instant = reinterpret_cast<int (*)(int, Re4InstantInfo *)>(dlsym(api.main, "re4_core_instant"));
  api.cardList = reinterpret_cast<int (*)(Re4CardFile *, int)>(dlsym(api.main, "re4_core_card_list"));
  api.cardFree = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_card_free_blocks"));
  api.cardName = reinterpret_cast<int (*)(int, char *, int)>(dlsym(api.main, "re4_core_card_file_name"));
  api.cardExport =
      reinterpret_cast<int (*)(int, unsigned char *, unsigned, char *, int)>(dlsym(api.main, "re4_core_card_export"));
  api.cardImport = reinterpret_cast<int (*)(const unsigned char *, unsigned, int, char *, int)>(
      dlsym(api.main, "re4_core_card_import"));
  api.frameCount = reinterpret_cast<unsigned (*)(void)>(dlsym(api.main, "re4_core_frame_count"));
  api.gameThread = reinterpret_cast<int (*)(void)>(dlsym(api.main, "re4_core_game_thread"));
  api.freeAt = reinterpret_cast<long (*)(void)>(dlsym(api.main, "re4_trace_free_at"));
  api.logFile = reinterpret_cast<void (*)(const char *)>(dlsym(api.main, "re4_log_file"));
  // the app's lines (renderer, core mode) also into the core's log file (cores since 22.10.2026)
  re4gx::SetLogCopy(reinterpret_cast<void (*)(const char *)>(dlsym(api.main, "re4_log_file_line")));
  if (!ok) {
    LOG("%s", api.error.c_str());
    api.main = nullptr;
    return;
  }
#if !defined(__aarch64__)
  {
    Dl_info info;
    char note[160];
    snprintf(note, sizeof(note), "libre4_main.so at %p\n",
             dladdr(reinterpret_cast<void *>(api.mem1Init), &info) ? info.dli_fbase : nullptr);
    gAddressMap += note;
  }
#endif
  // MEM1 before anything else maps memory there (GL drivers, ART growth)
  if (!api.mem1Init()) {
    api.error = "MEM1 0x80000000..0x83000000 is taken in this process";
    // nothing mapped there: the kernel does not give the address to apps (a 32-bit kernel whose
    // apps' part of the address space ends below 0x80000000)
    api.error += gMem1Owner.empty() ? std::string(" (no mapping there: the system refused the address)")
                                    : " (by " + gMem1Owner + ")";
    LOG("%s", api.error.c_str());
  } else {
    LOG("core loaded, MEM1 reserved");
  }
}

std::string text(JNIEnv *env, jstring value) {
  if (!value) return {};
  const char *chars = env->GetStringUTFChars(value, nullptr);
  std::string result = chars ? chars : "";
  if (chars) env->ReleaseStringUTFChars(value, chars);
  return result;
}

std::mutex sceneLock;  // scene creation (UI thread) against GL/worker threads
std::unique_ptr<re4::CoreScene> scene;
re4::CoreFrame frame;  // GL thread
int width = 1, height = 1;
std::chrono::steady_clock::time_point lastDraw;

// GX view (GL thread): on unless RE4_VIEW=bridge; EFB scale from the menu
// (CoreBridge.setGraphics; automatic: from the screen's height, one level below the closest, at
// most 2),
// else RE4_GX_SCALE
std::unique_ptr<re4gx::GxRenderer> gx;
int gxMode = -1;  // -1 undecided, 0 bridge, 1 GX
// The GX renderer's graphics API (port/docs/vulkan-bauplan.md): Vulkan when CoreActivity made a Vulkan surface (it then
// passes RE4_GX_API=vulkan) and its window came (CoreBridge.vkWindow, on the render thread); else GLES. A Vulkan
// renderer that could not start leaves its reason in vulkanProblem: CoreActivity asks for it (CoreBridge.rendererProblem)
// and goes over to GLES.
bool gxVulkan() {
  static const bool vulkan = getenv("RE4_GX_API") && std::string(getenv("RE4_GX_API")) == "vulkan";
  return vulkan;
}
void *vkWindow = nullptr;  // ANativeWindow of the Vulkan surface (one reference held here)
bool glContextLive = false;  // a GL context is current on the render thread (GLSurfaceView; not the Vulkan surface)
std::mutex vulkanProblemLock;
std::string vulkanProblem;
std::string rendererInfoText;  // the renderer's API, device and driver (GxRenderer::ApiInfo; the report's renderer.txt)
bool vulkanFailed = false;
// the menu's picture options (M11, any thread -> GL thread): a change builds
// the renderer anew at the next picture while the game runs (the core then
// starts over with the full state); 0 scale: automatic
// optScale: the EFB scale in halves (0: dynamic; 2: 1x, 3: 1.5x ... 8: 4x; the menu's in-between levels)
std::atomic<int> optScale{0}, optSamples{1}, optAnisotropy{1}, optAspect{-1};
int letterboxSent = -1;  // what the core was told last (drawGx; -1: nothing yet)
int viewAspectSent = -1;  // "Native": the 3D's aspect the core was told last (drawGx; -1: nothing yet)
re4mm::HudLayout hudSent{-1, -1, -1, -1};  // the life gauge's corner the core was told last (drawGx)
// Where drawGx showed the last picture, for taps (CoreBridge.tap): left and top on the surface (y
// down), size in pixels, and the part of the XFB's rows it shows (first and count, 0..1).
std::atomic<int> picX{0}, picY{0}, picW{0}, picH{0};
std::atomic<float> picTop{0.f}, picRows{1.f};

void notePicture(int x, int y, int w, int h, float top, float rows) {
  picX = x;
  picY = y;
  picW = w;
  picH = h;
  picTop = top;
  picRows = rows;
}
// GPU step b (GxOptions::invalidate): off (it saved nothing on the Retroid) unless
// RE4_GX_INVALIDATE=1; GPU step d2 (GxOptions::tiledMsaa, MSAA on the tiles with the EFB drawn
// back after every pass): off (the Retroid lost Leon's hair and textures with it; decision of the
// project owner, 19.10.2026: MSAA in own buffers), unless RE4_GX_MSAA_TILES=1 in the renderer
// (test-core-app.ps1 -MsaaTiles, experiments); GPU step e
// (GxOptions::halfDof): the depth of field's blur at half the resolution, on unless
// RE4_GX_DOF_HALF=0 in the renderer; the GPU measurement switches all three
std::atomic<int> optInvalidate{-1}, optTiled{0}, optHalfDof{1};
std::atomic<unsigned> optSerial{0};
unsigned optApplied = ~0u;
std::atomic<bool> corePaused{false};
// photo mode (1.1.0) as the chunks say: on, and a request refused (CoreBridge.photoState takes it)
std::atomic<bool> photoOn{false}, photoRefused{false};
// what photo mode hides (CoreBridge.photoMode's mask; 1 the HUD: the minimap goes with it, not with Leon)
std::atomic<int> photoMask{0};
// Android's thermal status and headroom (ThermalWatch, 0.99.15; set by CoreBridge.setThermal from the app's main thread,
// read by the render thread): Dynamic's lines name them, so a report shows whether a step down came with heat
std::atomic<int> thermalStatus{-2};
std::atomic<int> thermalHeadroom{-1};  // headroom x 100, -1 unknown

// "; heat: moderate, headroom 0.71" for a line of Dynamic ("" while the app said nothing)
std::string heatText() {
  static const char *const names[] = {"none", "light", "moderate", "severe", "critical", "emergency", "shutdown"};
  const int s = thermalStatus.load(), h = thermalHeadroom.load();
  if (s < 0 && h < 0) return "";
  char text[64];
  std::snprintf(text, sizeof(text), "; heat: %s", s >= 0 && s <= 6 ? names[s] : "unknown");
  std::string out = text;
  if (h >= 0) {
    std::snprintf(text, sizeof(text), ", headroom %d.%02d", h / 100, h % 100);
    out += text;
  }
  return out;
}
// what the device can do and what the renderer uses (CoreBridge.graphicsInfo)
std::atomic<int> infoMaxSamples{0}, infoMaxAnisotropy{0}, infoScale{0}, infoSamples{0}, infoAnisotropy{0};  // infoScale in halves

// an EFB scale in halves as the log writes it: "2" or "1.5"
std::string ScaleName(int halves) {
  char s[16];
  std::snprintf(s, sizeof(s), halves % 2 ? "%d.5" : "%d", halves / 2);
  return s;
}
// the Potato mode bits (not 0) as the GPU bench's log writes them: ", weather effects off, particle effects less"
std::string PotatoName(int bits) {
  std::string s;
  if (bits & 1) s += ", weather effects off";
  if (bits & 2) s += ", special effects off";
  if ((bits >> 2) & 3) s += ((bits >> 2) & 3) == 1 ? ", particle effects less" : ", particle effects none";
  if (bits & 16) s += ", shadows and light effects off";
  return s;
}
unsigned gxChunks = 0;
// timing of the GX view since the last log line
std::chrono::steady_clock::time_point gxSince;
double gxRunMs = 0, gxRunMax = 0;
long long gxRunCpuNs = 0;        // the render thread's processor time in Run since the last line
double gxRunWaitMs = 0.0;        // the render thread's waiting in Run (run time minus processor time), all along
unsigned gxRunOnKind[3] = {};    // where Run ended: slow, middle, fast cores (re4_cpu_info.h)
unsigned gxRunCount = 0, gxFrames = 0, gxDraws = 0;
re4gx::GxStats gxWork;  // the counters at the last log line
// GX dumps for the diagnosis (RE4_GX_DUMP_DIR); -1: settings not read yet
int gxDumpEvery = -1;
std::string gxDumpDir;
std::chrono::steady_clock::time_point gxDumpNext;
bool gxDumpWanted = false;
unsigned gxDumpCount = 0;
// dumps asked for with the controller (R3, CoreBridge.gxDump), any time, at
// most 40 in all; the folder comes with the request when no test set one
std::mutex gxDumpLock;
std::string gxDumpAskedDir;
unsigned gxDumpAsked = 0;
// a controller dump is a series: the chunk that starts over and the ones right
// after it (gx-geraet-NN-KK.bin), drawn one after another in the cloud, so
// flicker over several pictures shows
constexpr unsigned kGxDumpSeries = 12;
bool gxDumpSeriesWanted = false;
unsigned gxDumpSeriesLeft = 0, gxDumpSeriesIndex = 0, gxDumpSeriesPart = 0;
uint32_t gxDumpSeriesSequence = 0;
// a hit on the player (a dark bar at the bottom showed only then, too briefly
// for R3): the core marks the chunk of that moment (RE4_GX_CHUNK_MARK,
// state_trace.cpp, RE4_GX_SHOTS_ON_HIT hits); it starts over. The app keeps it
// and the 3 after it as GX data (RE4_GX_DUMP_ON_HIT hits) and the next 24
// pictures as shown (treffer-NN-KK.bmp), into RE4_GX_DUMP_FOLDER
constexpr unsigned kGxHitSeries = 4, kGxHitShots = 24;
// shader programs ahead of their first draw on a refresh without a chunk: until this much time is
// spent (at least one; linking one anew took about 16 ms on the Retroid, one from the cache 1-2 ms)
constexpr double kPrewarmMs = 4.0;
// in the game's menus, the title and its loading (the core's rumble bit 4, re4_core.h) up to this much of
// a refresh, also after a chunk with what it left (owner's Retroid reports 30.10.2026: 13 s after loading
// a save the programs were not all made, r104 and its Ganados made theirs at the first draw, 780 / 519 ms)
constexpr double kPrewarmMenuMs = 10.0;
bool gameMenuNow() { return api.rumble && (api.rumble() & 0x10) != 0; }
int gxHitDumps = -1;  // hits still to record as GX data; -1: settings not read yet
unsigned gxHitShotsLeft = 0, gxHitShotPart = 0, gxHitCount = 0;
bool gxHitSeriesPending = false;  // the chunk after a marked one starts over: a series from there
GLuint gxShotFbo = 0, gxShotColor = 0;
unsigned gxShotW = 0, gxShotH = 0;

// The GPU measurement (RE4_GPU_BENCH, test-core-app.ps1 -GpuBench; GPU step (a), 19.10.2026):
// one run steps through picture options at the same place of the game (the test's start in r100,
// Leon standing) and logs for each the GPU time of a picture and of a present on the screen
// ("GPU bench N/M: ..."): what resolution, multisampling, anisotropic filtering and depth of field
// cost on this device. RE4_GPU_BENCH=1 takes the steps below, "S/M/A/D,..." (scale, samples,
// anisotropy, depth of field 0/1) names them. The first step comes RE4_GPU_BENCH_DELAY seconds
// (default 10) after the player is free in the room (the core's re4_trace_free_at: the arrival's
// event and the radio call are over); a core without it: that many seconds (default 60) after the
// first picture. Each step: 5 s to settle (the renderer starts over), then 10 s measured.
// Afterwards the options from before the run come back.
//
// Each step's line also has what lies in the picture (draws per picture: the same place for every
// step?), the GPU's load times its clock (the work, independent of the GPU timer) and how many
// pictures the GPU was behind (fences, GxStats::behind*). The first run on the Retroid
// (19.10.2026) began 60 s after the first picture, during the arrival, and its timer read 110 to
// 490 ms per picture with 2x MSAA and the autofocus while 30 pictures/s came: the timer alone does
// not tell there.
struct BenchStep {
  int scale, samples, anisotropy, dof;  // scale in halves ("2.5" in RE4_GPU_BENCH: 5)
  int invalidate = 0;  // GPU step b: copy targets forgotten before they are drawn over
  int tiled = 0;       // GPU step d: MSAA on the tiles
  int halfDof = 1;     // GPU step e: the depth of field's blur at half the resolution
  int potato = -1;     // the Potato mode bits for the step (-1: as the menu has them; r21d, 30.10.2026)
};
struct Bench {
  std::vector<BenchStep> steps;
  int index = -2;  // -2 settings not read, -3 off or done, -1 waiting for the start, else the step
  bool measuring = false;
  std::chrono::steady_clock::time_point next;  // the next change of phase
  std::chrono::steady_clock::time_point since, nextSample;
  re4gx::GxStats at;  // the renderer's counters when the step's measurement began
  double runMs = 0;   // the renderer's CPU time of the step's pictures
  unsigned runCount = 0;
  double clockSum = 0, busySum = 0, workSum = 0;
  unsigned clockCount = 0, busyCount = 0, workCount = 0;
  bool waitFree = false;  // waiting for the player to be free (api.freeAt)
  int delay = 0;          // seconds from then to the first step
  int keepScale = 0, keepSamples = 1, keepAnisotropy = 1, keepInvalidate = 0, keepTiled = 0, keepHalfDof = 1;
};
Bench bench;
std::atomic<int> optDof{-1};  // the menu's depth of field (CoreBridge.setDof: 0 off, 1 light, 2 strong); -1 not set yet
std::atomic<int> optDofStatic{0};  // its focus (CoreBridge.setDofStatic, 1.1.8): 0 "Dynamic" (the autofocus), 1 "Static"
std::atomic<int> optFxaa{0};   // the menu's FXAA (CoreBridge.setFxaa)
// (1.3.3) the menu's "Side edges" of "Native" (CoreBridge.setSideEdges): 1 Mirrored (the default), 0 Black
std::atomic<int> optSideEdges{1};
std::atomic<int> optSharpen{0};  // the menu's sharpening (CoreBridge.setSharpen: 0 off, 1 light, 2 strong)
std::atomic<int> optUpscaler{0};  // the menu's upscaler (CoreBridge.setUpscaler: 0 off, 1 SGSR, 2 FSR; 1.1.0)
std::atomic<int> optSharperText{1};  // "Sharper menu text" (CoreBridge.setSharperText; on by default)
std::atomic<int> optLaserColour{0};  // the menu's laser sight colour (CoreBridge.setLaserColour), sent at the start
std::atomic<int> optMinimap{0};   // the menu's minimap (CoreBridge.setMinimap)
// (1.2.9) "Recording mode" (CoreBridge.setRecordingMode, off at every start): the minimap stays out while it is on
std::atomic<int> optRecording{0};
// 1.1.6: the minimap's "Treasures and items" (CoreBridge.setMinimapPickups): 0 off, 1 shown, 2 hidden ones too
std::atomic<int> optMinimapPickups{0};
std::atomic<int> optMinimapEnemies{0};  // 1.3.8: the minimap's "Enemies" (CoreBridge.setMinimapEnemies): 0 off, 1 on
// (1.3.0) the minimap's place and size (CoreBridge.setMinimapPlace, re4mm::Place): bottom left and medium as always
std::atomic<int> optMinimapPlace{re4mm::kPlaceBottomLeft}, optMinimapSize{re4mm::kSizeMedium};
// (1.3.0) the Information HUD's box on the screen while it shows (CoreBridge.setMinimapAvoid): its edges as parts of
// the screen's width and height from the top left; a map at a top place moves below it (re4mm::Below)
std::atomic<float> hudBoxLeft{0.0f}, hudBoxTop{0.0f}, hudBoxRight{0.0f}, hudBoxBottom{0.0f};
std::atomic<int> optFlares{0};    // the menu's lens flares: 0 off, 1 lens flares, 2 halos + lens flares (CoreBridge.setFlares; or RE4_GX_FLARES=1)
std::atomic<int> optCrt{0};       // the menu's CRT (CoreBridge.setCrt: 0 off, 1 light, 2 strong; or RE4_GX_CRT)
std::atomic<int> optShadows{0};  // real-time shadows (CoreBridge.setShadows, RealtimeShadows.java)
std::atomic<int> optBloom{0};     // the menu's bloom (CoreBridge.setBloom, 0.99.13: 0 off, 1 light, 2 strong; or RE4_GX_BLOOM)
std::atomic<int> optColour{0};    // the menu's colour (CoreBridge.setColour: mode * 4 + level; or RE4_GX_COLOUR=M,L)
std::atomic<int> optBloodMist{0}; // the menu's Blood Mist (CoreBridge.setBloodMist, 1.3.0: 0 off, 1 light, 2 strong; or RE4_GX_FOG_TINT)
std::atomic<int> optGrimMist{0};  // the menu's Grim Mist (CoreBridge.setGrimMist, 1.3.9: 0 off, 1 light, 2 strong; or RE4_GX_GRIM_MIST)
std::atomic<int> optPsx{0};       // the menu's PSone demake (CoreBridge.setPsx; or RE4_GX_PSX=1)
// HD textures of the player's pack (CoreBridge.setTexturePack, port/docs/textur-lader-plan.md): the open pack (null:
// off), its first level (1: "Sharpness: Half"), the replacements' budget; what the renderer did with it (texturePackUse)
std::mutex texPackLock;
std::shared_ptr<re4gx::TexPack> texPack;
unsigned texPackLevel = 0;
std::size_t texPackBudget = 256u << 20;
std::atomic<unsigned> texPackReplaced{0}, texPackLooked{0};
std::atomic<std::uint64_t> texPackBytes{0};
// the Mods page's "Costumes" / "Weapons" at "Original" (CoreBridge.setTextureGroups; re4gx::TextureGroup bits)
std::atomic<unsigned> texPackKeep{0};
std::atomic<int> optTvFilter{0};  // the menu's original TV filter (CoreBridge.setTvFilter; or RE4_GX_TV_FILTER=1)
std::atomic<int> optSmooth{0};  // the menu's 60 FPS from in-between pictures (CoreBridge.setSmooth)
std::atomic<int> optMerge{0};   // the menu's merged draw calls (CoreBridge.setMerge; or RE4_GX_MERGE=1)
std::atomic<int> optVertexRing{0};  // the menu's vertex ring (CoreBridge.setVertexRing; or RE4_GX_VERTEX_RING=1)
// pictures put on the screen so far, each once: the game's and the in-between ones (the FPS display)
std::atomic<long long> picturesMade{0};
// the pictures' cadence on the screen (0.99.9; picture_cadence.h): the display's vsyncs (CoreBridge.vsync: the
// latest, the period smoothed, a late callback not counted) and the render thread's record of the new pictures
std::atomic<long long> displayVsyncAt{0}, displayVsyncPeriod{0};
re4gx::PictureCadence pictureCadence;
// 0.99.12: a steady rhythm at 30 pictures a second (picture_cadence.h PictureHold)
re4gx::PictureHold pictureHold;
// The menu's "Even frame pacing" (CoreBridge.setEvenPacing, 1.1.0; the project owner, 20.11.2026, after a user's
// "0.97.0 felt like 120 fps"): on (the default) the steady rhythms as since 0.99.12/0.99.13 (PictureHold at 30, the
// present times of PresentPacer at 60 on screens faster than 60 Hz); off each picture goes to the next free vsync as
// in 0.97.0: shown sooner (up to two vsyncs), less even.
std::atomic<int> optEvenPacing{1};
namespace present {
std::string Summary();  // 0.99.13: the present times of the last window (below)
}
// a new picture drawn at this refresh: noted at its vsync, every 10 s a line for the log. `drawnNs`: when its drawing
// began (the steady clock; drawGx's `now`, as PictureHold's Due takes it). (1.2.6, third round) Until then the time
// after the drawing: a render thread that took more than half a vsync (the S10e at scale 3: 12 ms) noted its pictures
// a vsync late, and PictureHold held every second one: one and three vsyncs by turns instead of two.
void NotePicture(long long drawnNs) {
  const long long at = displayVsyncAt.load(), period = displayVsyncPeriod.load();
  const long long vsync = re4gx::PictureCadence::Snap(drawnNs, at, period);
  pictureHold.Shown(vsync);
  std::string line;
  if (pictureCadence.Note(vsync, period, period > 0 ? 1e9 / period : 0.0, &line))
    LOG("%s%s", line.c_str(), present::Summary().c_str());
}
// 0.99.13: a steady rhythm on a screen that stays faster than 60 Hz (picture_cadence.h PresentPacer): each picture of
// OpenGL ES asked for a vsync of its own (EGL_ANDROID_presentation_time) and, where Android tells (EGL_ANDROID_get_
// frame_timestamps), the time the GPU was done and the screen showed it: the latency follows that, and every 10 s
// a line "screen pacing" with the intervals as the screen showed them (the "picture pacing" line has the render
// thread's). The picture's grid of vsyncs comes from the app (FramePacing, CoreBridge.setPictureEvery). Off with
// RE4_GX_PRESENT_TIME=0 (a device test's comparison).
#ifndef EGL_TIMESTAMPS_ANDROID
#define EGL_TIMESTAMPS_ANDROID 0x3430
#endif
#ifndef EGL_RENDERING_COMPLETE_TIME_ANDROID
#define EGL_RENDERING_COMPLETE_TIME_ANDROID 0x3435
#endif
#ifndef EGL_DISPLAY_PRESENT_TIME_ANDROID
#define EGL_DISPLAY_PRESENT_TIME_ANDROID 0x343A
#endif
namespace present {
using PresentationTime = EGLBoolean (*)(EGLDisplay, EGLSurface, std::int64_t);
using NextFrameId = EGLBoolean (*)(EGLDisplay, EGLSurface, std::uint64_t *);
using FrameTimestamps = EGLBoolean (*)(EGLDisplay, EGLSurface, std::uint64_t, EGLint, const EGLint *, std::int64_t *);
using TimestampSupported = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint);
constexpr std::int64_t kPending = -2;  // EGL_TIMESTAMP_PENDING_ANDROID
std::atomic<int> every{1};             // the app's: the picture drawn at every n-th vsync
// (1.2.6) the steady 30 (drawGx: thirtyMode): what the picture presented now is: 0 as before, kThirtyNew a new game
// picture asked for its vsync on the two-vsync grid (PresentPacer::Target's `thirty`), kThirtyAgain the last one again
// (OpenGL ES after 2.5 vsyncs without a game picture: GLSurfaceView swaps after every drawing; no time asked for it;
// Vulkan presents nothing again then)
constexpr int kThirtyNew = 1, kThirtyAgain = 2;
std::atomic<int> thirty{0};
unsigned vkOnChain = 0;  // Vulkan: presents on the swapchain so far (the first of a new one is never left out)
// (1.2.8) the window's present time: the first picture without a time after timed ones sets "none" again
// (picture_cadence.h PresentStamp; OpenGL ES's surface and Vulkan's window, one each)
re4gx::PresentStamp glStamp, vkStamp;
void stampLine(const char *api, const re4gx::PresentStamp &s) {
  if (s.resets <= 20 || s.resets % 100 == 0)
    LOG("screen pacing (%s): a picture without a time after timed ones: the window's time set to none again (%u times "
        "so far; until 1.2.7 the last time asked stayed for every picture after it)", api, s.resets);
}
re4gx::PresentPacer pacer;
re4gx::PictureCadence shownCadence;
bool probed = false;
PresentationTime presentationTime = nullptr;
NextFrameId nextFrameId = nullptr;
FrameTimestamps frameTimestamps = nullptr;
EGLSurface stampsSurface = EGL_NO_SURFACE;  // the surface whose timestamps are on
bool stamps = false;
struct Pending {
  std::uint64_t id;
  long long target;
  int age;
};
constexpr int kRing = 24;
Pending ring[kRing];
int pending = 0;
long long lastShown = 0;
unsigned shownSeen = 0;

// The functions once, on the GL thread with the app's context current.
void probe(EGLDisplay display) {
  probed = true;
  const char *off = getenv("RE4_GX_PRESENT_TIME");
  const char *ext = eglQueryString(display, EGL_EXTENSIONS);
  const std::string list = ext ? ext : "";
  const bool time = list.find("EGL_ANDROID_presentation_time") != std::string::npos;
  const bool frames = list.find("EGL_ANDROID_get_frame_timestamps") != std::string::npos;
  if (off && *off == '0') {
    LOG("screen pacing: present times off (RE4_GX_PRESENT_TIME=0)");
    return;
  }
  if (time)
    presentationTime = reinterpret_cast<PresentationTime>(eglGetProcAddress("eglPresentationTimeANDROID"));
  if (frames) {
    nextFrameId = reinterpret_cast<NextFrameId>(eglGetProcAddress("eglGetNextFrameIdANDROID"));
    frameTimestamps = reinterpret_cast<FrameTimestamps>(eglGetProcAddress("eglGetFrameTimestampsANDROID"));
  }
  LOG("screen pacing: present times %s, frame timestamps %s", presentationTime ? "there" : "not there",
      nextFrameId && frameTimestamps ? "there" : "not there");
}

// A picture the screen showed at `shown` (ns): every 10 s the line "screen pacing (as shown)" with the intervals as
// the screen showed them (OpenGL ES: EGL_ANDROID_get_frame_timestamps; Vulkan: VK_GOOGLE_display_timing).
void noteShown(long long shown) {
  shownSeen++;
  std::string line;
  const long long period = displayVsyncPeriod.load();
  if (shown != lastShown && shownCadence.Note(shown, period, period > 0 ? 1e9 / period : 0.0, &line)) {
    line.replace(0, std::strlen("picture pacing"), "screen pacing (as shown)");
    char tail[160];
    std::snprintf(tail, sizeof(tail), "; asked %d vsyncs after the drawing's (%u asked, %u judged, %u late, %u "
                  "up, %u down)", pacer.latency, pacer.asked, pacer.judged, pacer.lateAll, pacer.ups, pacer.downs);
    LOG("%s%s", line.c_str(), pacer.latency ? tail : "");
  }
  lastShown = shown;
}

// The render thread behind the game: a picture left out (60 FPS, `dropped` counts them); three within 2 s and the
// times step aside for 30 s (OpenGL ES and Vulkan).
void noteBehind(long long began, unsigned dropped) {
  static unsigned droppedSeen = 0;
  if (dropped != droppedSeen) {
    if (dropped > droppedSeen)
      pacer.Behind(began);
    droppedSeen = dropped;
  }
  static unsigned asidesLogged = 0;
  if (pacer.asides != asidesLogged) {
    asidesLogged = pacer.asides;
    LOG("screen pacing: present times set aside for 30 s (the GPU or the render thread behind; %u so far)",
        pacer.asides);
  }
}

// The results of the pictures shown some swaps ago (each picture's times come after the screen showed it).
void collect(EGLDisplay display, EGLSurface surface) {
  if (!stamps || !pending)
    return;
  const EGLint names[] = {EGL_RENDERING_COMPLETE_TIME_ANDROID, EGL_DISPLAY_PRESENT_TIME_ANDROID};
  int kept = 0;
  for (int i = 0; i < pending; i++) {
    Pending p = ring[i];
    p.age++;
    if (p.age < 3) {
      ring[kept++] = p;
      continue;
    }
    std::int64_t values[2] = {kPending, kPending};
    const bool got = frameTimestamps(display, surface, p.id, 2, names, values) == EGL_TRUE;
    if (got && (values[0] == kPending || values[1] == kPending) && p.age < 12) {
      ring[kept++] = p;  // not yet
      continue;
    }
    if (!got)
      continue;  // (too old for the surface's history, or another surface)
    const long long done = values[0] > 0 ? values[0] : 0, shown = values[1] > 0 ? values[1] : 0;
    if (p.target > 0)
      pacer.Outcome(p.target, done, shown);
    if (shown > 0)
      noteShown(shown);
  }
  pending = kept;
}

// For the "picture pacing" line (every 10 s): what the present times did in its window ("" while never asked).
unsigned summaryAsked = 0, summaryAsides = 0;
std::string Summary() {
  if (!pacer.asked && !pacer.asides)
    return "";
  char text[200];
  const unsigned asked = pacer.asked - summaryAsked, asides = pacer.asides - summaryAsides;
  summaryAsked = pacer.asked;
  summaryAsides = pacer.asides;
  if (pacer.Aside() || asides)
    std::snprintf(text, sizeof(text), "; present times set aside (the device behind), %u pictures asked for their vsync",
                  asked);
  else if (asked)
    std::snprintf(text, sizeof(text), "; present times: %u pictures asked for their vsync, %d after their drawing's",
                  asked, pacer.latency);
  else
    std::snprintf(text, sizeof(text), "; present times: none asked");
  return text;
}

// Before the swap of a picture whose drawing began at the vsync `began` (GLSurfaceView swaps after onDrawFrame);
// `active`: 60 FPS makes in-between pictures (the menu's 30 FPS stays as it was); `dropped`: the in-between pictures
// left out so far because the render thread was behind (gxBetweenDropped).
void beforeSwap(long long began, bool active, unsigned dropped) {
  EGLDisplay display = eglGetCurrentDisplay();
  EGLSurface surface = eglGetCurrentSurface(EGL_DRAW);
  if (display == EGL_NO_DISPLAY || surface == EGL_NO_SURFACE)
    return;
  if (!probed)
    probe(display);
  // only on a screen faster than 60 Hz (the app draws at every n-th vsync): a 60 Hz screen stays as it was
  const int n = every.load();
  if (surface != stampsSurface) {
    stampsSurface = surface;
    pending = 0;
    stamps = false;
    lastShown = 0;
    shownCadence = re4gx::PictureCadence();
    pacer.Reset();
  }
  const int kind = thirty.load();
  if (!stamps && (n >= 2 || kind != 0) && nextFrameId && frameTimestamps && stampsSurface == surface) {
    stamps = eglSurfaceAttrib(display, surface, EGL_TIMESTAMPS_ANDROID, EGL_TRUE) == EGL_TRUE;
    if (!stamps) {
      nextFrameId = nullptr;  // (not for this surface: no further tries)
      LOG("screen pacing: frame timestamps not taken by the surface (EGL error 0x%x)", eglGetError());
    }
  }
  collect(display, surface);
  noteBehind(began, dropped);
  long long target = 0;
  if (presentationTime && optEvenPacing.load() && kind != kThirtyAgain) {
    const long long asked = kind == kThirtyNew ? pacer.Target(began, displayVsyncPeriod.load(), 2, true)
                                               : pacer.Target(began, displayVsyncPeriod.load(), active ? n : 1);
    if (asked > 0 && presentationTime(display, surface, asked) == EGL_TRUE) {
      target = asked + pacer.period / 2;
      glStamp.Next(asked);
    }
    if (asked > 0 && pacer.asked == 1)
      LOG("screen pacing: each picture asked for its vsync, %d after its drawing's (every %d vsyncs at %.1f Hz%s)",
          pacer.latency, pacer.every, pacer.period > 0 ? 1e9 / pacer.period : 0.0,
          kind == kThirtyNew ? ", the game's 30 a second" : "");
  }
  // (1.2.8) no time for this picture (fast pacing, a 60 Hz screen's 60 FPS, the steady 30 off, times set aside): after
  // timed ones the window's time is set to none again, else the last time asked stays for it (PresentStamp). Not for
  // the steady 30's picture again (it keeps the time of the picture it repeats, as since 1.2.6).
  if (presentationTime && target == 0 && kind != kThirtyAgain && glStamp.timed &&
      presentationTime(display, surface, glStamp.Next(0)) == EGL_TRUE)
    stampLine("OpenGL ES", glStamp);
  if (stamps && pending < kRing && kind != kThirtyAgain) {  // (1.2.6: a picture again is no picture for the line)
    std::uint64_t id = 0;
    if (nextFrameId(display, surface, &id) == EGL_TRUE)
      ring[pending++] = {id, target, 0};
  }
}

// Vulkan (1.1.0, the project owner's decision of 20.11.2026 after a user's 120 Hz phone: "a lot of frame rate drops"
// at 60 pictures a second, 41 % of them a vsync early or late): the same present times through
// VK_GOOGLE_display_timing. The drawing's vsync and the 60 FPS state before the drawing (vkBefore, the render
// thread's CoreBridge.draw), then the renderer's hook right before its present: the pictures shown since (their
// outcome, the "screen pacing (as shown)" line) and the time for this one, under "Even frame pacing" as OpenGL ES's.
// Without the extension the hook is never called: each picture at the next free vsync, as before.
long long vkBegan = 0;
bool vkActive = false;
unsigned vkDropped = 0;
bool vkProbed = false, vkOff = false;
unsigned vkSwapchain = ~0u;
struct VkPending {
  std::uint32_t id;
  long long target;
  int age;
};
VkPending vkRing[kRing];
int vkPending = 0;

void vkBefore(long long began, bool active, unsigned dropped) {
  vkBegan = began;
  vkActive = active;
  vkDropped = dropped;
}

long long vkHook(void *, std::uint32_t id, const re4gx::GxShownPicture *shown, int count, long long refresh,
                 unsigned swapchain) {
  if (!vkProbed) {
    vkProbed = true;
    const char *off = getenv("RE4_GX_PRESENT_TIME");
    vkOff = off && *off == '0';
    LOG("screen pacing (Vulkan): present times there (VK_GOOGLE_display_timing, the screen's refresh %.2f ms)%s",
        refresh > 0 ? refresh / 1e6 : 0.0, vkOff ? ", not asked (RE4_GX_PRESENT_TIME=0)" : "");
  }
  if (swapchain != vkSwapchain) {
    // a new swapchain: the numbers of the old one are gone, the rhythm anew (as GLES at a new surface)
    vkSwapchain = swapchain;
    vkPending = 0;
    vkOnChain = 0;
    lastShown = 0;
    shownCadence = re4gx::PictureCadence();
    pacer.Reset();
  }
  const int n = every.load();
  const long long period = displayVsyncPeriod.load();
  for (int i = 0; i < count; i++) {
    long long target = 0;
    bool found = false;
    for (int k = 0; k < vkPending; k++)
      if (vkRing[k].id == shown[i].id) {
        target = vkRing[k].target;
        vkRing[k] = vkRing[--vkPending];
        found = true;
        break;
      }
    if (!found)
      continue;  // (an older swapchain's, or already gone)
    const long long done = re4gx::VkReadyFor(target, shown[i].actual, shown[i].earliest, shown[i].margin);
    if (target > 0)
      pacer.Outcome(target, done, shown[i].actual);
    // the screen's own intervals, as OpenGL ES's (only on a screen faster than 60 Hz, where the app draws at every
    // n-th vsync)
    if ((n >= 2 || thirty.load() != 0) && shown[i].actual > 0)
      noteShown(shown[i].actual);
  }
  // (a present whose time never comes back: gone after 40 presents)
  int kept = 0;
  for (int k = 0; k < vkPending; k++)
    if (++vkRing[k].age <= 40)
      vkRing[kept++] = vkRing[k];
  vkPending = kept;
  noteBehind(vkBegan, vkDropped);
  long long want = 0, target = 0;
  const int kind = thirty.load();
  vkOnChain++;
  if (!vkOff && optEvenPacing.load() && kind != kThirtyAgain) {
    const long long asked = kind == kThirtyNew ? pacer.Target(vkBegan, period, 2, true)
                                               : pacer.Target(vkBegan, period, vkActive ? n : 1);
    if (asked > 0) {
      want = asked;
      target = asked + pacer.period / 2;
      if (pacer.asked == 1)
        LOG("screen pacing: each picture asked for its vsync, %d after its drawing's (every %d vsyncs at %.1f Hz, "
            "Vulkan%s)", pacer.latency, pacer.every, pacer.period > 0 ? 1e9 / pacer.period : 0.0,
            kind == kThirtyNew ? ", the game's 30 a second" : "");
    }
  }
  if (vkPending == kRing)
    vkRing[0] = vkRing[--vkPending];  // (full: the oldest out)
  vkRing[vkPending++] = {id, target, 0};
  // (1.2.8) the first picture without a time after timed ones: the window's time set to none again (PresentStamp;
  // desiredPresentTime 0 would leave the last one asked for this and every later picture)
  const long long given = vkStamp.Next(want);
  if (given == re4gx::PresentStamp::kAuto)
    stampLine("Vulkan", vkStamp);
  return given;
}
}  // namespace present
// 60 FPS (experimental): the chunk run last, kept for the in-between picture after it (its
// vertices), and the next one, whose in-between picture is on the screen and which runs at the
// next refresh; off for this renderer when the GPU does not keep up
const Re4GxChunk *smoothPrev = nullptr, *smoothNext = nullptr;
// Frame skip: the chunk after the one that was skipped or drawn (taken to look at it, drawn next)
const Re4GxChunk *skipNext = nullptr;
std::atomic<int> optFrameSkip{0};  // the menu's Frame skip (CoreBridge.setFrameSkip)
// Frame skip "Auto" (CoreBridge.setFrameSkipAuto, 1.1.0, the project owner's decision of 20.11.2026): both frame skips
// (the renderer's and the game's own, as "Aggressive") only while the game stays under 30 (picture_cadence.h AutoSkip);
// off while 60 FPS is on
std::atomic<int> optSkipAuto{0};
re4gx::AutoSkip autoSkip;
// Frame skip now: the menu's Normal, or Auto while the game is behind
bool skipNow() { return optFrameSkip.load() != 0 || (optSkipAuto.load() != 0 && autoSkip.on); }
// Auto: a chunk the render thread took from the core (its number, the time)
void autoNote(const Re4GxChunk *c, bool smoothOn) {
  if (!c)
    return;
  if (!optSkipAuto.load() || smoothOn) {
    if (autoSkip.on || !autoSkip.marks.empty()) {
      autoSkip.on = false;
      autoSkip.Reset();
    }
    return;
  }
  const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (autoSkip.Note(t, c->sequence)) {
    const unsigned n = autoSkip.ons + autoSkip.offs;
    if (n <= 20 || n % 50 == 0)
      LOG("auto frame skip: %s (%.1f game pictures a second, %.0f %% of them left out; %u times on so far, %u with the "
          "game's own)",
          autoSkip.cpu ? "the game's own frame skip too (as needed), the game under 24 for two seconds"
          : autoSkip.on ? "on (the renderer's), the game under 30 for half a second" : "off, two seconds at full pace",
          autoSkip.rate, autoSkip.leftOut * 100.0, autoSkip.ons, autoSkip.cpuOns);
  }
}
re4gx::SmoothPacer smoothPacer;
// when the last chunks came: 60 a second is the game's own pace (movies, title)
re4gx::ChunkRate chunkRate;  // 60 FPS: the in-between pictures pause when the renderer is behind again and again
unsigned gxBetweenDropped = 0;      // in-between pictures left out because the renderer was behind
unsigned gxSkipped = 0;             // chunks left out since the start of this renderer
bool smoothTooSlow = false;
// (1.2.2) 60 FPS paused while the screen runs at 85..95 Hz with "Even frame pacing" (picture_cadence.h SixtyScreen):
// an even 30 there, three vsyncs a picture; the render thread's
re4gx::SixtyScreen sixtyScreen;
bool smoothScreenOff = false;
// "Dynamic" in the menu's resolution: the EFB level follows the GPU (gx_auto_level.h); on for a renderer
// that started at the screen's level
re4gx::AutoLevel autoLevel;
bool autoLevelOn = false;
int fixedAbove60 = 0;          // (1.2.2) a fixed scale above the benchmark's level for 60 FPS: that level (halves), 0 none
bool fixedAbove60Said = false; // its hint logged for this renderer
// The render thread off the slowest cores and Android's performance hint for it (decision of the
// project owner, 23.10.2026; re4_cpu_info.h; the core does the same for the game thread): set up
// with the first renderer of each render thread (Android starts a new one after the app was in
// the background), then each chunk's Run against 33.3 ms
re4cpu::PerfHint renderHint;
// The render thread's target per picture (1.1.0, the project owner, 20.11.2026; the idea from a fork): 16.7 ms while
// 60 FPS is on (two pictures in a game frame), else 33.3 ms. With 33.3 ms at 60 FPS Android saw half the time spare
// and lowered the render core's clock, the pictures then came late on 120 Hz phones (user report 20.11.2026: the
// render core at 0.8-1.8 GHz instead of 3.2, the steady rhythm set aside).
long long renderHintTarget = 0;
int renderPlaced = 0;  // the render thread set up
// The menu's "Force Performance" (CoreBridge.setFastCores, wish of the project owner, 24.10.2026):
// 1 "Use performance cores" (the render thread and, through the core, the game thread on the fast
// cores with Android's performance hint), 0 "Default" (the default: Android decides).
std::atomic<int> optFastCores{0};
// (1.2.2) With "Use performance cores" and 60 FPS: two thirds of the picture's time, 11.1 ms. Android sets the core's
// clock so that the reported work just fills the target: with 16.7 ms a picture of 14-15 ms work left no room at all,
// a heavy chunk then ran at the low clock (a user's POCO X6 Pro, Dimensity 8300, HyperOS, r10f with three shadow
// lights: the render thread at 1.2 of 3.2 GHz, 140 "GX long run"s of 25-54 ms at 500-600 MHz, 60 FPS falling to 30
// 22 times in 18 minutes; with a tighter target his clocks held about 2.6 GHz). "Default" keeps 16.7 / 33.3 ms
// The menu's "Hold higher clocks" (CoreBridge.setHoldClocks; 1.2.4, the project owner's choice from GitHub issue 419, the
// same POCO X6 Pro with HyperOS: with 6-9 ms of work against the 11.1 ms target Android let the cores fall to 400-900 MHz
// between pictures, heavy chunks then took 25-50 ms; with his tighter targets the clocks held about 2.6 GHz and one long
// run was left). Off (the default): the targets as above. On: a quarter of the picture's time with "Use performance
// cores" (4.2 ms at 60 FPS, 8.3 ms at 30) and a third with "Default" (5.6 / 11.1 ms). Android sets the clock so that the
// reported work fills the target: his render work was 4.7-6.1 ms a picture at 2.6 GHz, so a quarter keeps it near there
// instead of stretching the work to 11.1 ms at a low clock; the same share at 60 and at 30 FPS (his 3.5 / 10 ms were 21
// and 30 %); a little more room on "Default", where the thread may also run on the middle cores. Android's own thermal
// throttling stays as it is (it lowers the allowed clocks whatever the target).
std::atomic<int> optHoldClocks{0};
long long renderTargetFor(bool sixty) {
  if (optHoldClocks.load()) {
    const bool fast = optFastCores.load() == 1;
    if (sixty) return fast ? 4166667LL : 5555556LL;
    return fast ? 8333333LL : 11111111LL;
  }
  if (sixty) return optFastCores.load() == 1 ? 11111111LL : 16666667LL;
  return 33333333LL;
}
int fastSent = -1;    // what the core was told last (-1: nothing yet)
// The menu's Potato mode (CoreBridge.setPotato, decision of the project owner, 30.10.2026): bit 0 the weather
// effects off, bit 1 the special effects off, since 0.99.3 bits 2..3 the particle effects (1 less, 2 none) and bit 4
// shadows and light effects off (the core's runtime/potato.cpp); 0 the default.
std::atomic<int> optPotato{0};
int potatoSent = -1;  // what the core was told last (-1: nothing yet; the GPU bench sets its own)
// The menu's "View distance" (CoreBridge.setViewDistance, wish of the project owner, 09.11.2026; patch 0223): percent of
// the room's distance fog and far plane, 100 Normal, 75 Medium, 50 Short; since 0.99.18 also 35 Very short and above
// 100 Far (the core: the far plane out into the room's own fog)
std::atomic<int> optViewDistance{100};
int viewDistanceSent = -1;  // what the core was told last (-1: nothing yet)
// The menu's "Aggressive frame skip" (CoreBridge.setCpuSkip, wish of the project owner, 10.11.2026; patch 0227): the
// game leaves a picture out itself while its frames run late (saves the processor's time, the renderer's Frame
// skip only the GPU's); the core is told "off" while 60 FPS is on
std::atomic<int> optCpuSkip{0};
// The menu's "Save bandwidth (Vulkan)" (CoreBridge.setVkBandwidth, 0.99.8): GxRenderer::SetBandwidthSave
std::atomic<int> optVkBandwidth{0};
int cpuSkipSent = -1;  // what the core was told last (-1: nothing yet)
// The menu's "Invert vertical" and "Aim speed" for touch and controllers (CoreBridge.setAim, wish of the
// project owner, 30.10.2026): bit 0 inverted, bits 8.. the speed in percent (the core's runtime/aim_options.cpp).
std::atomic<int> optAim{100 << 8};
std::atomic<int> optFarCamera{0};  // the menu's "Far camera" (CoreBridge.setFarCamera), bit 3 of the aim bits
// the menu's "Vibration" not Off (CoreBridge.setGameVibration, 1.1.0): bits 4/5 of the aim bits, the game's own
// vibration switch follows it (runtime/aim_options.cpp); -1 before the app sent it (bit 5 clear)
std::atomic<int> optGameVibration{-1};
// the menu's "Enemy health bars" (CoreBridge.setHealthBars, 1.1.0): bit 20 of the aim bits (runtime/health_bars.cpp)
std::atomic<int> optHealthBars{0};
// the cheat "Stack items" (CoreBridge.setStackItems, 1.1.0): its step in bits 21..22 of the aim bits (0 Standard, 1 250,
// 2 500, 3 999; runtime/cheats.cpp, patch 0254)
std::atomic<int> optStackItems{0};
// the cheat "Bloody mode" (CoreBridge.setBloody, 1.1.3): bit 23 of the aim bits (runtime/bloody.cpp, patch 0258)
std::atomic<int> optBloody{0};
// the cheat "Drops stay" (CoreBridge.setKeepDrops, 1.3.9): bit 18 of the aim bits (runtime/keep_drops.cpp, patch 0287)
std::atomic<int> optKeepDrops{0};
// "Rapid fire" (CoreBridge.setRapidFire, 1.1.6, Controls): bit 30 of the aim bits (runtime/rapid_fire.cpp, patch 0263);
// since 1.1.8 a mode, bit 0 the guns (aim bit 30), bit 1 the knife (aim bit 19, patch 0265)
std::atomic<int> optRapidFire{0};
// "Knife parry" (CoreBridge.setKnifeParry, 1.1.8, Controls): bit 31 of the aim bits (runtime/parry.cpp, patch 0264)
std::atomic<int> optKnifeParry{0};
// the cheats "All weapons" / "All tune-ups at the merchant" (CoreBridge.setMerchantAll, 1.1.3): bits 6/7 of the aim bits
// (runtime/cheats.cpp re4_merchant_all, patch 0259)
std::atomic<int> optMerchant{0};
// the menu's "Field of view" (CoreBridge.setFov, -15 .. +15 degrees, patch 0205): bits 24..29 of the aim bits as
// degrees + 32 (0: as the game; the core's runtime/aim_options.cpp)
std::atomic<int> optFov{0};
// "Dynamic" up to the benchmark's levels (CoreBridge.setDynamicCaps, the app keeps them per device): with 30 FPS,
// with 60 FPS; in halves, 0: none measured (the screen's level as before)
std::atomic<int> optCap30{0}, optCap60{0};

// The benchmark (wish of the project owner, 05.11.2026; the app menu Display -> GRAPHICS -> Benchmark). The game
// goes to the lake's dock in r11b (runtime/benchmark.cpp through the cheat channel: 20 the place, 22 back, 23 the
// state; since 06.11.2026 the project owner's instant save of the place, from the title or any chapter),
// where the enemies stand still, Leon stands and the view goes round him; here, on the render thread, the steps of
// gx_bench_steps.h: a 30 and a 60 FPS pass, each from 4x down half a level every 10 s until a level holds. While it
// runs the level is the benchmark's alone: "Dynamic" does not change it (it set its own over it on every chunk, the
// project owner's device test 06.11.2026), a new renderer (new picture options) starts at it, and the pictures are
// counted here, not in the renderer's statistics, which start over with a new renderer. It is fed on every refresh,
// with or without a chunk, so its clock goes on when the game stalls; at most kBenchLimit seconds in all.
// Since 0.99.10 (the first start's benchmark and the performance profiles, port/docs/leistungsprofil-plan.md) two
// kinds: mode 0 the level search above (the app gives the 30 pass's first level and a warm-up), mode 1 the check of a
// profile: at the place with the app's own options, "Dynamic" and the 60 FPS pacer as when playing, the app reads the
// seconds in windows (CoreBridge.benchmarkMeasure) while it changes the options, and ends it (ask 3).
struct LevelBench {
  std::atomic<int> ask{0};    // 1 start, 2 cancel, 3 end the check (mode 1) (CoreBridge)
  std::atomic<int> mode{0}, top{8}, cpuSign{0};
  // 0.99.12: the core thread's processor time a game picture at the 30 pass's result, % of 33.37 ms (-1 not known)
  std::atomic<int> cpuLoad{-1};
  std::atomic<double> warmup{0.0};
  // mode 1: the seconds since the app's last read: count, game pictures, pictures shown, weak seconds (game below 27,
  // with 60 FPS shown below 54), the level (halves) summed
  std::atomic<int> mSeconds{0}, mChunks{0}, mShown{0}, mWeak{0}, mLevels{0};
  // 0 idle, 1 going to the place, 2 measuring, 3 going back, 4 done (results), 5 cancelled, 6 going back
  // after a cancel or a stop; -1 refused (neither free play nor the title's menu), -2 failed (the game could not be
  // kept, or the time limit), -3 no place reached, -4 the place's save does not fit these discs
  std::atomic<int> phase{0}, run{0}, level{0}, res30{0}, res60{0}, rate10{0};
  std::atomic<int> held{0};   // bit 0: the 30 result held, bit 1: the 60 result held (1x not held: the result is 1x)
  bool active = false, failed = false;
  bool touched = false;       // the benchmark set levels or 60 FPS: the renderer anew with the menu's at the end
  int keepSmooth = 0;
  re4gx::BenchSteps steps;
  std::chrono::steady_clock::time_point since, start, secondAt;
  unsigned long long chunks = 0, chunksAt = 0, shownAt = 0;
  unsigned droppedAt = 0, polls = 0;
  // the core thread's processor time of the chunks (Re4GxChunk::coreCpuUs, cores since 0.99.12), and their count
  unsigned long long cpuUs = 0, cpuUsAt = 0, cpuChunks = 0, cpuChunksAt = 0;
  // the GPU's time of the pictures (GxStats::gpuMicros / gpuTimed) at the last second's start (0.99.14: the reserve)
  unsigned long long gpuUsAt = 0;
  unsigned gpuPicturesAt = 0;
};
LevelBench levelBench;
constexpr double kBenchLimit = 360.0;  // seconds for the whole benchmark at most (the way there and back included)
// The benchmark sets the level and the 60 FPS itself (mode 0 measuring); the check (mode 1) leaves them to Dynamic
bool benchForcing() { return levelBench.active && levelBench.mode.load() == 0; }
int aimSent = -1;  // what the core was told last (-1: nothing yet)
// The menu's AUDIO page (CoreBridge.setSoundVolume, wish of the project owner, 30.10.2026): music | effects << 8 in
// percent (the core's runtime/sound_volume.cpp).
std::atomic<int> optSound{100 | 100 << 8};
int soundSent = -1;  // what the core was told last (-1: nothing yet)
int renderFast = -1;  // the setting the render thread runs with (-1: none yet)

// Shader programs made ahead on a thread of its own (decision of the project owner, 23.10.2026):
// the cache's keys and the app's list (gx-programs.keys, CoreActivity) that lack a binary are
// linked with a GL context of its own (a 1x1 pbuffer), below the game's priority and on any core;
// the renderer's Prewarm then only loads binaries. Again when the MSAA setting changed;
// RE4_GX_WARM=0 leaves it out.
std::atomic<bool> warmBusy{false};
int warmCentroid = -1;  // the MSAA setting the last one was for

void startWarm(const std::string &cache, const std::string &list, std::uint32_t centroid) {
  if (warmBusy.load() || warmCentroid == static_cast<int>(centroid)) return;
  const char *off = getenv("RE4_GX_WARM");
  if (off && *off == '0') {
    if (warmCentroid < 0) LOG("GX programs made ahead: off (RE4_GX_WARM=0)");
    re4gx::ShaderPrep().state = 2;
    warmCentroid = static_cast<int>(centroid);
    return;
  }
  warmCentroid = static_cast<int>(centroid);
  warmBusy = true;
  std::thread([cache, list, centroid] {
    pthread_setname_np(pthread_self(), "re4-gx-warm");
    // any core (the render thread that started it keeps off the slow ones), below the game
    cpu_set_t all;
    CPU_ZERO(&all);
    if (sched_getaffinity(getpid(), sizeof(all), &all) == 0) sched_setaffinity(0, sizeof(all), &all);
    setpriority(PRIO_PROCESS, 0, 10);
    const char *problem = nullptr;
    EGLDisplay display = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    EGLContext context = EGL_NO_CONTEXT;
    EGLSurface surface = EGL_NO_SURFACE;
    EGLConfig config{};
    EGLint count = 0;
    const EGLint attributes[] = {EGL_RENDERABLE_TYPE, 0x40 /* EGL_OPENGL_ES3_BIT */, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                 EGL_NONE};
    const EGLint contextAttributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    const EGLint size[] = {EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE};
    if (display == EGL_NO_DISPLAY || !eglInitialize(display, nullptr, nullptr)) {
      problem = "no EGL display";
    } else if (!eglChooseConfig(display, attributes, &config, 1, &count) || count < 1) {
      problem = "no GLES 3 pbuffer configuration";
    } else if ((context = eglCreateContext(display, config, EGL_NO_CONTEXT, contextAttributes)) == EGL_NO_CONTEXT) {
      problem = "no context";
    } else if ((surface = eglCreatePbufferSurface(display, config, size)) == EGL_NO_SURFACE) {
      problem = "no pbuffer";
    } else if (!eglMakeCurrent(display, surface, surface, context)) {
      problem = "the context not current";
    }
    if (problem) {
      LOG("GX programs made ahead: not possible (%s, EGL error 0x%x); each at its first draw", problem, eglGetError());
    } else {
      const re4gx::GxWarmResult r = re4gx::WarmProgramCache(cache, list, centroid, nullptr);
      LOG("GX programs made ahead on a thread of its own: %u keys (%u from the app's list), %u linked, %u had a "
          "binary, %u failed, %u old files removed, %.0f ms",
          r.keys, r.listed, r.linked, r.had, r.failed, r.stale, r.ms);
      eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    // (not eglTerminate: the app's own context lives on the same display)
    if (surface != EGL_NO_SURFACE) eglDestroySurface(display, surface);
    if (context != EGL_NO_CONTEXT) eglDestroyContext(display, context);
    re4gx::ShaderPrep().state = 2;  // ("Prepare shaders at start": through, or not possible)
    warmBusy = false;
  }).detach();
}
// The chunks the in-between pictures hold, back to the core (a new renderer, the switch off).
void smoothDrop() {
  if (smoothNext && api.gxRelease)
    api.gxRelease(smoothNext);
  if (smoothPrev && api.gxRelease)
    api.gxRelease(smoothPrev);
  if (skipNext && api.gxRelease)
    api.gxRelease(skipNext);
  smoothNext = smoothPrev = skipNext = nullptr;
}

// A number from a file of the kernel (the GPU's clock and load, where the device lets an app read
// them); -1 when it cannot.
double readNumber(const char *path) {
  FILE *f = std::fopen(path, "r");
  if (!f) return -1;
  double v = -1;
  if (std::fscanf(f, "%lf", &v) != 1) v = -1;
  std::fclose(f);
  return v;
}

// The GPU clock in MHz (Adreno: kgsl in Hz; others in MHz), -1 when no file can be read.
double gpuClockMhz() {
  for (const char *path : {"/sys/class/kgsl/kgsl-3d0/gpuclk", "/sys/class/kgsl/kgsl-3d0/devfreq/cur_freq",
                           "/sys/kernel/gpu/gpu_clock"}) {
    const double v = readNumber(path);
    if (v > 0) return v > 100000 ? v / 1e6 : v;
  }
  return -1;
}

// The GPU's load in percent as the kernel reports it, -1 when no file can be read.
double gpuBusyPercent() {
  for (const char *path : {"/sys/class/kgsl/kgsl-3d0/gpu_busy_percentage", "/sys/kernel/gpu/gpu_busy"}) {
    const double v = readNumber(path);
    if (v >= 0) return v;
  }
  return -1;
}

void benchApply(const BenchStep &step) {
  optScale = step.scale;
  optSamples = step.samples;
  optAnisotropy = step.anisotropy;
  optInvalidate = step.invalidate;
  optTiled = step.tiled;
  optHalfDof = step.halfDof;
  optSerial++;
  if (api.setDof) api.setDof(step.dof);
  // (the benchmark measures without the real-time shadows, as before 16.11.2026: the menu's switches only)
  if (api.setPotato) api.setPotato(step.potato >= 0 ? step.potato : re4::PotatoSwitches(optPotato.load()));
}

// Once per displayed frame (GL thread), after the chunk.
void benchTick(std::chrono::steady_clock::time_point now) {
  using std::chrono::seconds;
  if (bench.index == -2) {
    bench.index = -3;
    const char *spec = getenv("RE4_GPU_BENCH");
    if (!spec || !*spec || std::string(spec) == "0") return;
    if (std::string(spec) == "1") {
      // at scale 3: nothing extra; the depth of field; the tester's options (2x MSAA, 8x
      // anisotropy, depth of field; POCO X7 Pro, 18.10.2026); the same with 4x MSAA; 4x at
      // scale 2; nothing extra again. MSAA in own buffers (decision of the project owner,
      // 19.10.2026: on the Retroid MSAA on the tiles, d and d2, lost Leon's hair and textures).
      // The runs before (Retroid, 19.10.2026): MSAA 2x +74 % work, the depth of field +19 %
      // (at the half resolution the same), 8x anisotropy and step b nothing measurable, the same
      // setting twice up to 5 % apart; 4x at scale 3: 24 pictures/s.
      // "S/M/A/D/I/T/H,..." names other steps (I: copy targets forgotten, T: MSAA on the tiles,
      // H: the depth of field at half the resolution, 1 when left out)
      bench.steps = {{6, 1, 1, 0}, {6, 1, 1, 1}, {6, 2, 8, 1}, {6, 4, 8, 1}, {4, 4, 8, 1}, {6, 1, 1, 0}};
    } else {
      for (const char *at = spec; *at;) {
        BenchStep step{};
        int used = 0;
        float scale = 0;  // whole or half levels ("2.5")
        if (std::sscanf(at, "%f/%d/%d/%d%n", &scale, &step.samples, &step.anisotropy, &step.dof, &used) != 4)
          break;
        step.scale = static_cast<int>(scale * 2 + 0.5f);
        int more = 0;
        if (at[used] == '/' && std::sscanf(at + used, "/%d%n", &step.invalidate, &more) == 1) used += more;
        if (at[used] == '/' && std::sscanf(at + used, "/%d%n", &step.tiled, &more) == 1) used += more;
        if (at[used] == '/' && std::sscanf(at + used, "/%d%n", &step.halfDof, &more) == 1) used += more;
        if (at[used] == '/' && std::sscanf(at + used, "/%d%n", &step.potato, &more) == 1) used += more;
        bench.steps.push_back(step);
        at += used;
        if (*at == ',') at++;
      }
    }
    if (bench.steps.empty()) {
      LOG("GPU bench: no steps in RE4_GPU_BENCH=%s", spec);
      return;
    }
    const char *delay = getenv("RE4_GPU_BENCH_DELAY");
    bench.waitFree = api.freeAt != nullptr;
    bench.delay = delay ? std::max(1, std::atoi(delay)) : bench.waitFree ? 10 : 60;
    // waiting for the player: at most 5 minutes, then measured anyway
    bench.next = now + seconds(bench.waitFree ? 300 : bench.delay);
    bench.index = -1;
    const double clock = gpuClockMhz(), busy = gpuBusyPercent();
    LOG("GPU bench: %zu steps, the first %d s after %s (5 s to settle, 10 s measured each); GPU clock %s, load %s",
        bench.steps.size(), bench.delay, bench.waitFree ? "the player is free" : "the first picture",
        clock > 0 ? "readable" : "not readable", busy >= 0 ? "readable" : "not readable");
    return;
  }
  if (bench.index < -1 || !gx) return;
  if (bench.index == -1 && bench.waitFree) {
    const long freeAt = api.freeAt();
    if (freeAt >= 0) {
      bench.waitFree = false;
      bench.next = now + seconds(bench.delay);
      LOG("GPU bench: the player is free (frame %ld), the first step in %d s", freeAt, bench.delay);
    } else if (now >= bench.next) {
      bench.waitFree = false;
      LOG("GPU bench: the player did not get free in 300 s; measured anyway");
    }
  }
  if (bench.measuring && now >= bench.nextSample) {
    bench.nextSample = now + seconds(1);
    const double clock = gpuClockMhz(), busy = gpuBusyPercent();
    if (clock > 0) {
      bench.clockSum += clock;
      bench.clockCount++;
    }
    if (busy >= 0) {
      bench.busySum += busy;
      bench.busyCount++;
    }
    // the work: load times clock of the same moment (MHz the GPU was busy)
    if (clock > 0 && busy >= 0) {
      bench.workSum += clock * busy / 100.0;
      bench.workCount++;
    }
  }
  if (bench.waitFree || now < bench.next) return;
  if (bench.index == -1) {
    bench.keepScale = optScale.load();
    bench.keepSamples = optSamples.load();
    bench.keepAnisotropy = optAnisotropy.load();
    bench.keepInvalidate = optInvalidate.load();
    bench.keepTiled = optTiled.load();
    bench.keepHalfDof = optHalfDof.load();
    bench.index = 0;
    benchApply(bench.steps[0]);
    bench.next = now + seconds(5);
    return;
  }
  if (!bench.measuring) {
    bench.at = gx->Stats();
    bench.since = now;
    bench.runMs = 0;
    bench.runCount = 0;
    bench.clockSum = bench.busySum = bench.workSum = 0;
    bench.clockCount = bench.busyCount = bench.workCount = 0;
    bench.nextSample = now;
    bench.measuring = true;
    bench.next = now + seconds(10);
    return;
  }
  const re4gx::GxStats &s = gx->Stats();
  const BenchStep &step = bench.steps[static_cast<size_t>(bench.index)];
  const double secs = std::chrono::duration<double>(now - bench.since).count();
  const unsigned timed = s.gpuTimed - bench.at.gpuTimed, presentTimed = s.presentTimed - bench.at.presentTimed;
  const unsigned chunks = s.chunks - bench.at.chunks, checks = s.behindChecks - bench.at.behindChecks;
  const double pictures = secs > 0 ? chunks / secs : 0.0;
  char gpu[96] = "not measured", present[48] = "not measured", clock[24] = "-", busy[24] = "-", work[24] = "-";
  char behind[64] = "not checked";
  if (timed) {
    const double ms = (s.gpuMicros - bench.at.gpuMicros) / 1000.0 / timed;
    // longer than a picture's interval while the pictures keep coming: not the GPU's real time
    const bool plausible = pictures <= 0 || ms <= 1000.0 / pictures * 1.05;
    std::snprintf(gpu, sizeof(gpu), "%.1f ms (%u timed%s)", ms, timed,
                  plausible ? "" : ", NOT plausible: longer than a picture's interval");
  }
  if (presentTimed)
    std::snprintf(present, sizeof(present), "%.2f ms (%u timed)",
                  (s.presentMicros - bench.at.presentMicros) / 1000.0 / presentTimed, presentTimed);
  if (bench.clockCount) std::snprintf(clock, sizeof(clock), "%.0f MHz", bench.clockSum / bench.clockCount);
  if (bench.busyCount) std::snprintf(busy, sizeof(busy), "%.0f %%", bench.busySum / bench.busyCount);
  if (bench.workCount) std::snprintf(work, sizeof(work), "%.0f MHz", bench.workSum / bench.workCount);
  if (checks) {
    unsigned most = 0;
    for (unsigned n = 0; n < 9; n++)
      if (s.behindCount[n] != bench.at.behindCount[n]) most = n;
    std::snprintf(behind, sizeof(behind), "%.2f pictures on average, at most %u%s",
                  static_cast<double>(s.behindSum - bench.at.behindSum) / checks, most, most == 8 ? " or more" : "");
  }
  char tiles[64] = "";
  if (gx->TiledMsaa())
    std::snprintf(tiles, sizeof(tiles), " on the tiles (EFB drawn back %.1fx per picture)",
                  chunks ? static_cast<double>(s.efbRestores - bench.at.efbRestores) / chunks : 0.0);
  LOG("GPU bench %d/%zu: scale %s, %d samples%s, anisotropy %.0f, depth of field %s%s, copy targets forgotten %s%s: "
      "GPU %s per picture, "
      "present %s, %.1f pictures/s, %.1f presents/s, renderer CPU %.1f ms, GPU clock %s, load %s, "
      "work (load x clock) %s, GPU behind %s, %.0f draws per picture",
      bench.index + 1, bench.steps.size(), ScaleName(infoScale.load()).c_str(), gx->Samples(),
      gx->Samples() > 1 ? (gx->TiledMsaa() ? tiles : " in own buffers") : "", gx->Anisotropy(),
      step.dof ? "on" : "off",
      step.dof ? (gx->HalfDof() ? " (blur at half resolution)" : " (blur at full resolution)") : "",
      gx->Invalidates() ? "yes" : "no",
      step.potato < 0 ? "" : step.potato == 0 ? ", Potato mode off" : PotatoName(step.potato).c_str(),
      gpu, present, pictures, secs > 0 ? (s.presents - bench.at.presents) / secs : 0.0,
      bench.runCount ? bench.runMs / bench.runCount : 0.0, clock, busy, work, behind,
      chunks ? static_cast<double>(s.draws - bench.at.draws) / chunks : 0.0);
  bench.measuring = false;
  bench.index++;
  if (bench.index >= static_cast<int>(bench.steps.size())) {
    optScale = bench.keepScale;
    optSamples = bench.keepSamples;
    optAnisotropy = bench.keepAnisotropy;
    optInvalidate = bench.keepInvalidate;
    optTiled = bench.keepTiled;
    optHalfDof = bench.keepHalfDof;
    optSerial++;
    if (optDof.load() >= 0 && api.setDof) api.setDof(optDof.load());
    if (api.setLaserColour) api.setLaserColour(optLaserColour.load());
    potatoSent = -1;
    LOG("GPU bench done; the options from before the run are back");
    bench.index = -3;
    return;
  }
  benchApply(bench.steps[static_cast<size_t>(bench.index)]);
  bench.next = now + seconds(5);
}

// The picture as the screen shows it (the XFB, the game's own size) into a 24-bit BMP.
void SaveShot(re4gx::GxRenderer &renderer, const char *path) {
  unsigned w = 0, h = 0;
  if (!renderer.Xfb(&w, &h) || !w || !h)
    return;
  std::vector<unsigned char> rgba(static_cast<size_t>(w) * h * 4);
  if (renderer.Api() == re4gx::GxApi::kVulkan) {
    // Vulkan: the same picture read back (rows from the top: turned to GL's order, bottom up, for the BMP), without
    // the minimap: its square counts in screen pixels (291 at 43, 43 on 1920 x 1080) and covered most of the XFB's
    // 512 x 448 (the project owner's dumps 11.11.2026; GL draws it after Present, so its shots never had it). The
    // next picture's present sets it again (drawGx: SetOverlay before every Present)
    renderer.SetOverlay(re4gx::GxOverlay());
    std::vector<std::uint8_t> top;
    if (!renderer.ReadPresented(static_cast<int>(w), static_cast<int>(h), 0, 0, static_cast<int>(w),
                                static_cast<int>(h), 0, 0, &top) || top.size() != rgba.size())
      return;
    const size_t row = static_cast<size_t>(w) * 4;
    for (unsigned y = 0; y < h; y++)
      std::memcpy(rgba.data() + (h - 1 - y) * row, top.data() + y * row, row);
  } else {
  if (!gxShotFbo || gxShotW != w || gxShotH != h) {
    if (!gxShotFbo)
      glGenFramebuffers(1, &gxShotFbo);
    if (gxShotColor)
      glDeleteTextures(1, &gxShotColor);
    glGenTextures(1, &gxShotColor);
    glBindTexture(GL_TEXTURE_2D, gxShotColor);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, static_cast<GLsizei>(w), static_cast<GLsizei>(h), 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glBindFramebuffer(GL_FRAMEBUFFER, gxShotFbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, gxShotColor, 0);
    gxShotW = w;
    gxShotH = h;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, gxShotFbo);
  glDisable(GL_SCISSOR_TEST);
  renderer.Present(0, 0, static_cast<int>(w), static_cast<int>(h));
  glReadPixels(0, 0, static_cast<GLsizei>(w), static_cast<GLsizei>(h), GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  }
  // BMP rows go bottom up, as glReadPixels returns them
  const unsigned rowBytes = (w * 3 + 3) & ~3u;
  const uint32_t dataBytes = rowBytes * h, fileBytes = 54 + dataBytes;
  unsigned char head[54] = {'B', 'M'};
  auto put32 = [&](int at, uint32_t v) {
    for (int i = 0; i < 4; i++)
      head[at + i] = static_cast<unsigned char>(v >> (8 * i));
  };
  put32(2, fileBytes);
  put32(10, 54);
  put32(14, 40);
  put32(18, w);
  put32(22, h);
  head[26] = 1;
  head[28] = 24;
  put32(34, dataBytes);
  if (FILE *f = std::fopen(path, "wb")) {
    std::fwrite(head, 1, sizeof(head), f);
    std::vector<unsigned char> row(rowBytes, 0);
    for (unsigned y = 0; y < h; y++) {
      for (unsigned x = 0; x < w; x++) {
        const unsigned char *p = &rgba[(static_cast<size_t>(y) * w + x) * 4];
        row[x * 3] = p[2];
        row[x * 3 + 1] = p[1];
        row[x * 3 + 2] = p[0];
      }
      std::fwrite(row.data(), 1, rowBytes, f);
    }
    std::fclose(f);
  }
}

void SaveShot(const char *path) { SaveShot(*gx, path); }

// Diagnosis (RE4_GX_REPLAY: a folder with R3 series, gx-geraet-NN-KK.bin; the test script's
// -GxReplay): the series drawn again on this device before the game's first picture, with the
// options of each variant, the first one three times, each picture kept as this GPU drew it
// (replay-VARIANT-ROUND-NN-KK.bmp in that folder; the anisotropy of the menu). The cloud then sees
// whether this GPU draws the same chunks the same every time and with which options a picture
// differs (thin branches went paler for one picture with 2x MSAA on the Retroid only,
// 20.10.2026). Once per process; the game waits meanwhile.
// Measurement (RE4_GX_REPLAY_WORK=1 with RE4_GX_REPLAY; a user's ideas on EFB copies and merged draw calls,
// 31.10.2026): every series at 1x and 1.5x, at 1.5x also with merged draw calls, each picture finished
// (glFinish) and timed with the menu's MSAA, anisotropy and depth of field; then twice more with the EFB
// copies, the display copy and the autofocus timed one by one (RE4_GX_COPY_TIME, glFinish around each). The
// first 5 pictures of a series (programs, uploads) are not counted. One "GX work" line per series and variant;
// no pictures kept, the game waits meanwhile.
static void replayWork(const std::vector<std::unique_ptr<re4gxio::Loaded>> &chunks,
                       const std::vector<std::string> &stems) {
  struct Work {
    const char *name;
    int halves;
    bool merge, copyTime;
  };
  static const Work kWork[] = {{"1x", 2, false, false},        {"1.5x", 3, false, false},
                               {"1.5x-merge", 3, true, false}, {"1x-copies", 2, false, true},
                               {"1.5x-copies", 3, false, true}};
  static const char *kKinds[re4gx::GxStats::kCopyKinds] = {"whole", "half", "depth", "small", "display", "focus"};
  for (const Work &v : kWork) {
    if (v.copyTime)
      setenv("RE4_GX_COPY_TIME", "1", 1);
    else
      unsetenv("RE4_GX_COPY_TIME");
    std::unique_ptr<re4gx::GxRenderer> r;
    uint32_t lastSequence = 0, lastFrame = 0;
    std::string series;
    re4gx::GxStats at;
    double ms = 0.0;
    unsigned timed = 0, run = 0;
    const auto report = [&]() {
      if (!r || !timed) return;
      const re4gx::GxStats &s = r->Stats();
      char copies[512];
      int o = 0;
      for (int k = 0; k < re4gx::GxStats::kCopyKinds && o < static_cast<int>(sizeof(copies)); k++)
        o += std::snprintf(copies + o, sizeof(copies) - o, "%s %s %.1f (%.2f ms)", k ? "," : "", kKinds[k],
                           (s.copyCount[k] - at.copyCount[k]) / static_cast<double>(timed),
                           (s.copyNs[k] - at.copyNs[k]) / 1e6 / timed);
      const unsigned draws = s.draws - at.draws;
      const unsigned calls = draws - (s.mergeTaken - at.mergeTaken) + (s.mergeBatches - at.mergeBatches);
      LOG("GX work %s series %s: %u pictures, %.2f ms each (Run + glFinish), %.0f draws in %.0f GL calls; "
          "copies%s; read %.1f, drawn over unread %.1f",
          v.name, series.c_str(), timed, ms / timed, draws / static_cast<double>(timed),
          calls / static_cast<double>(timed), copies, (s.copyRead - at.copyRead) / static_cast<double>(timed),
          (s.copyOverwrittenUnread - at.copyOverwrittenUnread) / static_cast<double>(timed));
    };
    for (size_t i = 0; i < chunks.size(); i++) {
      Re4GxChunk chunk = chunks[i]->chunk;
      const bool follows = r && chunk.sequence == lastSequence + 1 && chunks[i]->frame == lastFrame + 1;
      if (!follows) {
        if (!(chunk.flags & RE4_GX_CHUNK_RESET)) continue;
        report();
        if (r) r->Release();
        r = std::make_unique<re4gx::GxRenderer>();
        re4gx::GxOptions options;
        options.samples = std::max(1, optSamples.load());
        options.anisotropy = static_cast<float>(std::max(1, optAnisotropy.load()));
        options.halfDof = optHalfDof.load() != 0;
        r->SetOptions(options);
        std::string error;
        if (!r->InitHalves(v.halves, &error)) {
          LOG("GX work %s: renderer: %s", v.name, error.c_str());
          r.reset();
          continue;
        }
        r->SetMerge(v.merge);
        chunk.flags &= ~RE4_GX_CHUNK_HOLD;
        series = stems[i].substr(0, 2);
        ms = 0.0;
        timed = run = 0;
      }
      lastSequence = chunk.sequence;
      lastFrame = chunks[i]->frame;
      if (run == 5) at = r->Stats();
      glFinish();
      const auto start = std::chrono::steady_clock::now();
      r->Run(chunk);
      glFinish();
      const double took = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
      if (run++ >= 5) {
        ms += took;
        timed++;
      }
    }
    report();
    if (r) r->Release();
  }
  unsetenv("RE4_GX_COPY_TIME");
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool gxReplayDone = false;

void replayGx(int halves) {
  if (gxReplayDone) return;
  gxReplayDone = true;
  const char *dir = getenv("RE4_GX_REPLAY");
  if (!dir || !*dir) return;
  if (gxVulkan() && !vulkanFailed) {
    LOG("GX replay: GLES only (the app draws with Vulkan)");
    return;
  }
  std::vector<std::string> names;
  if (DIR *d = opendir(dir)) {
    while (const dirent *e = readdir(d)) {
      const std::string n = e->d_name;
      if (n.rfind("gx-geraet-", 0) == 0 && n.size() > 14 && n.compare(n.size() - 4, 4, ".bin") == 0) names.push_back(n);
    }
    closedir(d);
  }
  std::sort(names.begin(), names.end());
  std::vector<std::unique_ptr<re4gxio::Loaded>> chunks;
  std::vector<std::string> stems;  // "NN-KK"
  for (const std::string &n : names) {
    auto loaded = std::make_unique<re4gxio::Loaded>();
    FILE *f = std::fopen((std::string(dir) + "/" + n).c_str(), "rb");
    const bool ok = f && re4gxio::Read(f, *loaded);
    if (f) std::fclose(f);
    if (!ok) {
      LOG("GX replay: %s not readable", n.c_str());
      continue;
    }
    chunks.push_back(std::move(loaded));
    stems.push_back(n.substr(10, n.size() - 14));
  }
  struct Variant {
    const char *name;
    int samples;
    bool centroid, fullResolve;
    int rounds;
  };
  // as the R3 series of the flicker was made (2x MSAA, without centroid: before 20.10.2026), then
  // with centroid (since), with the whole EFB resolved each time, without MSAA, 4x with centroid
  static const Variant kVariants[] = {{"s2old", 2, false, false, 3}, {"s2cen", 2, true, false, 2},
                                      {"s2full", 2, false, true, 1}, {"s1", 1, true, false, 1},
                                      {"s4cen", 4, true, false, 1}};
  LOG("GX replay: %zu chunks from %s, EFB scale %s", chunks.size(), dir, ScaleName(halves).c_str());
  if (const char *work = getenv("RE4_GX_REPLAY_WORK")) {
    if (*work == '1') {
      replayWork(chunks, stems);
      LOG("GX replay: measurement done");
      return;
    }
  }
  const char *cache = getenv("RE4_GX_PROGRAM_CACHE");
  unsigned pictures = 0;
  for (const Variant &v : kVariants) {
    for (int round = 1; round <= v.rounds; round++) {
      std::unique_ptr<re4gx::GxRenderer> r;
      uint32_t lastSequence = 0, lastFrame = 0;
      for (size_t i = 0; i < chunks.size(); i++) {
        Re4GxChunk chunk = chunks[i]->chunk;
        const bool follows = r && chunk.sequence == lastSequence + 1 && chunks[i]->frame == lastFrame + 1;
        if (!follows) {
          if (!(chunk.flags & RE4_GX_CHUNK_RESET)) {
            LOG("GX replay: %s follows no picture before it, left out", stems[i].c_str());
            continue;
          }
          // each series on a renderer of its own, as after R3 in the game
          if (r) r->Release();
          r = std::make_unique<re4gx::GxRenderer>();
          re4gx::GxOptions options;
          options.samples = v.samples;
          options.anisotropy = static_cast<float>(std::max(1, optAnisotropy.load()));
          options.centroid = v.centroid;
          options.fullResolve = v.fullResolve;
          options.halfDof = optHalfDof.load() != 0;
          r->SetOptions(options);
          std::string error;
          if (!r->InitHalves(halves, &error)) {
            LOG("GX replay %s: renderer: %s", v.name, error.c_str());
            r.reset();
            continue;
          }
          if (cache && *cache) r->SetProgramCache(cache);
          chunk.flags &= ~RE4_GX_CHUNK_HOLD;
        }
        lastSequence = chunk.sequence;
        lastFrame = chunks[i]->frame;
        r->Run(chunk);
        char path[512];
        std::snprintf(path, sizeof(path), "%s/replay-%s-%d-%s.bmp", dir, v.name, round, stems[i].c_str());
        SaveShot(*r, path);
        pictures++;
      }
      if (r) {
        LOG("GX replay %s round %d: %d samples%s, anisotropy %.0f", v.name, round, r->Samples(),
            r->Samples() > 1 ? (r->TiledMsaa() ? " on the tiles" : " in own buffers") : "", r->Anisotropy());
        r->Release();
      }
    }
  }
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  LOG("GX replay: done, %u pictures", pictures);
}

// --- the minimap (CoreBridge.setMinimap; wish of the project owner, 04.11.2026: optional, the current room's
// outline only, turning with the player) --------------------------------------------------------------------
// The outline comes from the core (re4_core_room_outline: the room's floor collision, asked again when the room
// changes and once a second), the player from the frame (the player model's matrix). Drawn after the picture,
// at its bottom left (the game's HUD is at the bottom right), only while the player plays: the main loop, no
// event, no sub screen. A dark disc, the outline (other storeys fainter), a ring and the player's arrow.
struct MinimapState {
  bool failed = false;
  GLuint program = 0, vbo = 0, vao = 0;
  GLint scaleLoc = -1;
  std::vector<float> edges;  // x0 z0 x1 z1 height
  std::vector<float> lines;  // the projected segments (re4mm::Project)
  std::vector<float> verts;  // x y r g b a
  unsigned serial = ~0u, room = 0xFFFF, askedRoom = 0xFFFF;
  float radius = 10000.0f;  // world units to the map's edge (re4mm::RoomRadius)
  std::chrono::steady_clock::time_point asked;
  // 1.1.6: the room's pickups (x z height kind), asked five times a second while "Treasures and items" is on
  std::vector<float> picks;
  unsigned pickRoom = 0xFFFF;
  std::chrono::steady_clock::time_point pickAsked;
  bool logged = false;
  long long placeLogged = -1;  // the place last logged (minimapDraw)
} minimap;

bool minimapProgram() {
  static const char kVs[] = "#version 300 es\n"
                            "layout(location = 0) in vec2 aPos;\nlayout(location = 1) in vec4 aCol;\n"
                            "out vec4 vCol;\n"
                            "void main() { vCol = aCol; gl_Position = vec4(aPos, 0.0, 1.0); }\n";
  static const char kFs[] = "#version 300 es\nprecision mediump float;\n"
                            "in vec4 vCol;\nout vec4 o;\n"
                            "void main() { o = vCol; }\n";
  auto compile = [](GLenum type, const char *src) {
    GLuint s = glCreateShader(type);
    glShaderSource(s, 1, &src, nullptr);
    glCompileShader(s);
    GLint ok = 0;
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      glDeleteShader(s);
      return 0u;
    }
    return s;
  };
  const GLuint vs = compile(GL_VERTEX_SHADER, kVs), fs = compile(GL_FRAGMENT_SHADER, kFs);
  if (!vs || !fs)
    return false;
  minimap.program = glCreateProgram();
  glAttachShader(minimap.program, vs);
  glAttachShader(minimap.program, fs);
  glLinkProgram(minimap.program);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(minimap.program, GL_LINK_STATUS, &ok);
  if (!ok)
    return false;
  glGenBuffers(1, &minimap.vbo);
  glGenVertexArrays(1, &minimap.vao);
  glBindVertexArray(minimap.vao);
  glBindBuffer(GL_ARRAY_BUFFER, minimap.vbo);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float), nullptr);
  glEnableVertexAttribArray(1);
  glVertexAttribPointer(1, 4, GL_FLOAT, GL_FALSE, 6 * sizeof(float), reinterpret_cast<const void *>(2 * sizeof(float)));
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  return true;
}

// The map in the picture: the menu's picture format and the XFB's lines (re4mm::PictureRects / Place, where the
// game's own gauge sits; owner's report 05.11.2026)
// The minimap of this picture: its vertices and its place (false: none now); minimapDraw draws it with GLES, the
// Vulkan renderer over its picture (GxRenderer::SetOverlay)
bool minimapBuild(int format, unsigned xh, bool wide, re4gx::GxOverlay *out) {
  if (!optMinimap.load() || optRecording.load() || minimap.failed || !api.roomOutline || !frame.valid ||
      frame.step[0] != 3 ||
      (frame.screen & (RE4_CORE_SCREEN_SUB | RE4_CORE_SCREEN_EVENT | RE4_CORE_SCREEN_NOHUD)))
    return false;
  // photo mode (1.1.0, the owner's device test of 19.11.2026): the minimap belongs to the HUD and goes with its switch;
  // Leon hidden (his be_flag bit 1 cleared) keeps it, his matrix still places it
  const bool photo = photoOn.load();
  if (!re4mm::MinimapShown(photo, photoMask.load()))
    return false;
  const Re4CoreModel *player = nullptr;
  for (const Re4CoreModel &mdl : frame.models)
    if (mdl.manager == 0 && mdl.id == 0 && re4mm::PlayerModel(mdl.beFlag, photo)) {
      player = &mdl;
      break;
    }
  re4mm::Pose pose;
  if (!player || !re4mm::PoseFromMatrix(player->matrix, &pose))
    return false;
  // the outline: again when the room changed, else once a second (the room's pieces may change)
  const auto now = std::chrono::steady_clock::now();
  if (frame.room != minimap.askedRoom || now - minimap.asked > std::chrono::seconds(1)) {
    minimap.askedRoom = frame.room;
    minimap.asked = now;
    static std::vector<float> buffer(12000 * 5);
    unsigned info[2] = {0, 0xFFFF};
    const int n = api.roomOutline(buffer.data(), 12000, info);
    if (info[0] != minimap.serial) {
      minimap.serial = info[0];
      minimap.room = info[1];
      minimap.edges.assign(buffer.begin(), buffer.begin() + std::max(0, n) * 5);
      minimap.radius = re4mm::RoomRadius(minimap.edges.data(), std::max(0, n));
      LOG("minimap: r%03x, %d edges, %.0f m around the player", info[1], n, minimap.radius / 1000.0f);
    }
  }
  if (minimap.room != frame.room || minimap.edges.empty())
    return false;
  // around the player as far as the room's size asks (re4mm::RoomRadius: 10 to 24 m)
  re4mm::Project(minimap.edges.data(), static_cast<int>(minimap.edges.size() / 5), pose, minimap.radius, minimap.lines);
  std::vector<float> &v = minimap.verts;
  v.clear();
  auto put = [&](float x, float y, float r, float g, float b, float a) {
    v.insert(v.end(), {x, y, r, g, b, a});
  };
  // the disc (a fan as triangles) and the ring
  const int kSides = 48;
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(0, 0, 0.0f, 0.0f, 0.0f, 0.45f);
    put(std::cos(a0), std::sin(a0), 0.0f, 0.0f, 0.0f, 0.45f);
    put(std::cos(a1), std::sin(a1), 0.0f, 0.0f, 0.0f, 0.45f);
  }
  const int discVerts = static_cast<int>(v.size() / 6);
  // the player: an arrow pointing up
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(-0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, 0.13f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.0f, -0.04f, 1.0f, 0.78f, 0.25f, 0.95f);
  put(0.08f, -0.09f, 1.0f, 0.78f, 0.25f, 0.95f);
  const int triVerts = static_cast<int>(v.size() / 6);
  // 1.1.6: the treasures and items (re4mm::PickupDots), asked again five times a second (they fall, are taken)
  const int pickMode = optMinimapPickups.load();
  static std::vector<float> dotTris, dotLines;
  dotTris.clear();
  dotLines.clear();
  if (pickMode > 0 && api.roomPickups) {
    if (now - minimap.pickAsked > std::chrono::milliseconds(200) || minimap.pickRoom != frame.room) {
      minimap.pickAsked = now;
      static std::vector<float> got(160 * 4);
      unsigned info[2] = {0, 0xFFFF};
      const int n = api.roomPickups(got.data(), 160, info);
      minimap.picks.assign(got.begin(), got.begin() + std::max(0, n) * 4);
      minimap.pickRoom = info[1];
    }
    if (minimap.pickRoom == frame.room)
      re4mm::PickupDots(minimap.picks.data(), static_cast<int>(minimap.picks.size() / 4), pose, minimap.radius,
                        pickMode, dotTris, dotLines);
  }
  // 1.3.8: the living enemies over them (re4mm::EnemyArrows), from this picture's models: no question to the core
  if (optMinimapEnemies.load()) {
    static std::vector<float> enemies;
    enemies.clear();
    for (const Re4CoreModel &mdl : frame.models)
      if (mdl.flags & RE4_CORE_MODEL_ENEMY)
        enemies.insert(enemies.end(), {mdl.matrix[3], mdl.matrix[11], mdl.matrix[7], mdl.matrix[2], mdl.matrix[10]});
    re4mm::EnemyArrows(enemies.data(), static_cast<int>(enemies.size() / 5), pose, minimap.radius, dotTris);
  }
  for (size_t i = 0; i + 4 < minimap.lines.size(); i += 5) {
    const float a = 0.85f * minimap.lines[i + 4];
    put(minimap.lines[i], minimap.lines[i + 1], 0.86f, 0.92f, 0.86f, a);
    put(minimap.lines[i + 2], minimap.lines[i + 3], 0.86f, 0.92f, 0.86f, a);
  }
  for (int i = 0; i < kSides; i++) {
    const float a0 = 6.2831853f * i / kSides, a1 = 6.2831853f * (i + 1) / kSides;
    put(std::cos(a0) * 0.99f, std::sin(a0) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
    put(std::cos(a1) * 0.99f, std::sin(a1) * 0.99f, 0.86f, 0.92f, 0.86f, 0.5f);
  }
  const int lineVerts = static_cast<int>(v.size() / 6) - triVerts;
  const int dotFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), dotTris.begin(), dotTris.end());
  const int dotLineFirst = static_cast<int>(v.size() / 6);
  v.insert(v.end(), dotLines.begin(), dotLines.end());
  const int dotTriVerts = dotLineFirst - dotFirst, dotLineVerts = static_cast<int>(v.size() / 6) - dotLineFirst;
  // its square at the bottom left of the game's HUD, mirroring the gauge at the bottom right in every format; since
  // 1.3.0 at the top left or right too, in three sizes (the menu), there below the Information HUD where they meet
  re4mm::Rect hud, pic;
  re4mm::PictureRects(format, width, height, static_cast<int>(xh), &hud, &pic, wide);
  const re4mm::Rect shown = re4mm::Shown(format, hud, pic);
  const int place = optMinimapPlace.load();
  re4mm::Rect at = re4mm::Place(hud, shown, place, optMinimapSize.load());
  const float boxL = hudBoxLeft.load(), boxT = hudBoxTop.load(), boxR = hudBoxRight.load(), boxB = hudBoxBottom.load();
  if (boxR > boxL && boxB > boxT) {
    const int x0 = static_cast<int>(boxL * width), x1 = static_cast<int>(boxR * width + 0.999f);
    const int y0 = static_cast<int>((1.0f - boxB) * height), y1 = static_cast<int>((1.0f - boxT) * height + 0.999f);
    at = re4mm::Below(at, {x0, y0, x1 - x0, y1 - y0}, shown, place);
  }
  const int size = at.w;
  out->verts = v;
  // the disc, the outline and the ring, the dots and their rings (1.1.6), the arrow on top
  out->parts = {{false, 0, discVerts}, {true, triVerts, lineVerts}};
  if (dotTriVerts > 0) out->parts.push_back({false, dotFirst, dotTriVerts});
  if (dotLineVerts > 0) out->parts.push_back({true, dotLineFirst, dotLineVerts});
  out->parts.push_back({false, discVerts, triVerts - discVerts});
  out->x = at.x;
  out->y = at.y;
  out->size = size;
  out->lineWidth = std::max(1.0f, static_cast<float>(size) / 160.0f);
  // once, and again when the place changes (another picture format, the screen turned or resized)
  const long long key = (static_cast<long long>(format + 1) << 48) ^ (static_cast<long long>(at.x) << 32) ^
                        (static_cast<long long>(at.y) << 16) ^ size;
  if (!minimap.logged || key != minimap.placeLogged) {
    minimap.logged = true;
    minimap.placeLogged = key;
    LOG("minimap: drawn (%d x %d at %d %d, picture format %d, place %d)", size, size, at.x, at.y, format, place);
  }
  return true;
}

// The minimap with GLES (after the picture, at its bottom left)
void minimapDraw(int format, unsigned xh, bool wide) {
  re4gx::GxOverlay o;
  if (!minimapBuild(format, xh, wide, &o))
    return;
  if (!minimap.program && !minimapProgram()) {
    minimap.failed = true;
    LOG("minimap: no shader; left out");
    return;
  }
  const std::vector<float> &v = o.verts;
  const int size = o.size;
  const re4mm::Rect at{o.x, o.y, o.size, o.size};
  glViewport(at.x, at.y, size, size);
  glEnable(GL_BLEND);
  glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_CULL_FACE);
  glUseProgram(minimap.program);
  glBindVertexArray(minimap.vao);
  glBindBuffer(GL_ARRAY_BUFFER, minimap.vbo);
  glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(v.size() * sizeof(float)), v.data(), GL_STREAM_DRAW);
  // the parts in their order (minimapBuild: disc, outline, dots, the dots' rings, arrow)
  glLineWidth(std::max(1.0f, static_cast<float>(size) / 160.0f));
  for (const re4gx::GxOverlay::Part &part : o.parts)
    glDrawArrays(part.lines ? GL_LINES : GL_TRIANGLES, part.first, part.count);
  glLineWidth(1.0f);
  glBindVertexArray(0);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  glUseProgram(0);
  glDisable(GL_BLEND);
  glViewport(0, 0, width, height);
}

// 1.1.6 (a user's Poco F5 with drops in fights since 1.1.5): one line for a long Run of the renderer (over 25 ms while
// playing, the first 40, then every 25th): its draws, the textures decoded in it and their time (mipmaps, HD), the
// programs or pipelines made, the EFB copies, the render thread's processor time beside the wall time (much less:
// it waited, for the GPU or the driver; about the same: it computed), the GPU's time when the driver measures it, and
// its core's clock now and the clock it may reach. Which of them grows with the run says what to look at next.
void longRunLine(double ms, long long cpuNs, const re4gx::GxStats &a, const re4gx::GxStats &b) {
  static unsigned count = 0;
  count++;
  if (count > 40 && count % 25 != 0) return;
  const int cpu = sched_getcpu();
  const unsigned now = cpu >= 0 ? re4cpu::CurrentKHz(cpu) / 1000 : 0, allowed = cpu >= 0 ? re4cpu::AllowedKHz(cpu) / 1000 : 0;
  char gpu[40] = "not measured";
  if (b.gpuTimed > a.gpuTimed)
    std::snprintf(gpu, sizeof(gpu), "%.1f ms", (b.gpuMicros - a.gpuMicros) / 1000.0 / (b.gpuTimed - a.gpuTimed));
  LOG("GX long run %u: %.1f ms (the render thread computed %.1f ms of it) in r%03x, %u draws, %u textures decoded "
      "(mipmaps %.1f ms, HD %.1f ms), %u programs made (%u from the cache), %.1f ms loading, %u EFB copies, GPU %s; "
      "core %d at %u of %u MHz",
      count, ms, cpuNs / 1e6, frame.room, b.draws - a.draws, b.textures - a.textures, (b.mipUs - a.mipUs) / 1000.0,
      (b.hdUploadUs + b.hdReadUs + b.hdKeyUs - a.hdUploadUs - a.hdReadUs - a.hdKeyUs) / 1000.0, b.programs - a.programs,
      b.programsLoaded - a.programsLoaded, (b.loadUs - a.loadUs) / 1000.0, b.textureCopies - a.textureCopies, gpu, cpu,
      now, allowed);
}

// Runs the chunks the core has finished and shows the latest display copy.
// False while there is nothing to show yet (the caller draws the bridge).
// The benchmark's level on the renderer (no in-between picture across the change); each level gets its own chance
// with in-between pictures (a GPU too slow at 4x may keep up at 2x).
void levelBenchSet(int halves) {
  if (smoothPrev) {
    api.gxRelease(smoothPrev);
    smoothPrev = nullptr;
  }
  if (gx) gx->RescaleHalves(halves);
  infoScale = halves;
  levelBench.level = halves;
  smoothTooSlow = false;
  // a pause of the in-between pictures from the level before does not carry over (60 FPS pass)
  smoothPacer.Restart(std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

// The benchmark's results and the way back.
void levelBenchResults(std::chrono::steady_clock::time_point now) {
  LevelBench &b = levelBench;
  const re4gx::BenchSteps &s = b.steps;
  b.res30 = s.Result(0);
  b.res60 = s.Result(1);
  b.held = (s.Held(0) ? 1 : 0) | (s.Held(1) ? 2 : 0);
  b.cpuSign = s.CpuSign() ? 1 : 0;
  b.cpuLoad = s.CpuLoad();
  api.cheatAction(22);
  b.phase = 3;
  b.since = now;
  char load[96] = "";
  if (s.CpuLoad() >= 0)
    std::snprintf(load, sizeof(load), "; the game's thread needs %d %% of a picture's time", s.CpuLoad());
  LOG("benchmark: result %s with 30 pictures a second (%s), %s with 60 (%s)%s%s", re4gx::BenchSteps::Name(s.Result(0)).c_str(),
      s.Held(0) ? "stable" : "not stable even there", re4gx::BenchSteps::Name(s.Result(1)).c_str(),
      s.Held(1) ? "stable" : "not stable even there",
      s.CpuSign() ? "; lower levels hardly helped: the processor holds it back" : "", load);
}

// The benchmark's next step, at every refresh (`chunk`: a real chunk of the game ran in it; `cpuUs`: the core thread's
// processor time for it, 0 not known).
void levelBenchTick(std::chrono::steady_clock::time_point now, bool chunk, unsigned cpuUs = 0) {
  LevelBench &b = levelBench;
  const int ask = b.ask.exchange(0);
  auto finish = [&](int phase) {
    b.phase = phase;
    b.active = false;
    if (b.mode.load() == 0) optSmooth = b.keepSmooth;  // the check (mode 1): the app's 60 FPS as it set it
    // the renderer anew with the menu's level, only when the benchmark changed it: a refused start (the title's logos,
    // an event) made a new renderer for nothing, which lost the title's EFB copies ("3 missing", the project owner's
    // log 06.11.2026)
    if (b.touched) optSerial++;
    LOG("benchmark: %s", phase == 4 ? "done" : phase == 5 ? "cancelled" : "stopped");
  };
  auto goBack = [&](const char *why) {
    api.cheatAction(22);
    b.phase = 6;
    b.since = now;
    LOG("benchmark: %s, back without a result", why);
  };
  if (ask == 1 && !b.active) {
    if (!api.cheatAction) {
      b.phase = -2;
      return;
    }
    b.run = 0;
    b.level = 0;
    b.res30 = b.res60 = b.rate10 = b.held = 0;
    b.chunks = 0;
    b.cpuUs = b.cpuUsAt = b.cpuChunks = b.cpuChunksAt = 0;
    b.gpuUsAt = 0;
    b.gpuPicturesAt = 0;
    b.cpuLoad = -1;
    b.polls = 0;
    b.failed = false;
    b.touched = false;
    b.active = true;
    b.keepSmooth = optSmooth.load();
    b.phase = 1;
    b.since = b.start = now;
    b.cpuSign = 0;
    b.mSeconds = b.mChunks = b.mShown = b.mWeak = b.mLevels = 0;
    api.cheatAction(20);
    if (b.mode.load() == 1)
      LOG("benchmark: the check started (the lake's dock with the app's options; the app reads the seconds)");
    else
      LOG("benchmark: started (the lake's dock; %.0f s warm-up, a 30 FPS pass from %s and a 60 FPS pass from its result, "
          "down half a level every %.0f s)", b.warmup.load(), re4gx::BenchSteps::Name(b.top.load()).c_str(),
          re4gx::BenchSteps::kHold);
    return;
  }
  if (!b.active) return;
  if (chunk) {
    b.chunks++;
    if (cpuUs) {
      b.cpuUs += cpuUs;
      b.cpuChunks++;
    }
  }
  if (ask == 2 && b.phase.load() != 6 && b.phase.load() != 3) {
    goBack("cancelled");
    return;
  }
  if (ask == 3 && b.mode.load() == 1 && b.phase.load() == 2) {
    // the check's end: back, its figures are the app's
    api.cheatAction(22);
    b.phase = 3;
    b.since = now;
    LOG("benchmark: the check ended by the app, back");
    return;
  }
  const double inPhase = std::chrono::duration<double>(now - b.since).count();
  const double inAll = std::chrono::duration<double>(now - b.start).count();
  if ((b.phase.load() == 1 || b.phase.load() == 2) && inAll > kBenchLimit) {
    b.failed = true;
    goBack("the time limit is up");
    return;
  }
  // the game's state (a call to the core; not every refresh)
  int state = 0;
  if (b.phase.load() != 2 || (++b.polls % 30) == 0) state = api.cheatAction(23);
  switch (b.phase.load()) {
  case 1: {  // going to the place
    if (state < 0) {
      finish(state == -1 || state == -4 ? state : -2);
      return;
    }
    if ((state & 15) == 2 && b.mode.load() == 1) {
      // the check: nothing set here, the seconds counted from now on
      b.phase = 2;
      b.secondAt = now;
      b.chunksAt = b.chunks;
      b.cpuUsAt = b.cpuUs;
      b.cpuChunksAt = b.cpuChunks;
      b.shownAt = picturesMade.load();
      b.droppedAt = gxBetweenDropped;
      LOG("benchmark: at the place; the check counts the seconds");
    } else if ((state & 15) == 2) {
      b.run = 0;
      b.touched = true;
      optSmooth = 0;
      b.steps.Start(std::chrono::duration<double>(now - b.start).count(), b.top.load(), b.warmup.load());
      levelBenchSet(b.steps.Level());
      b.phase = 2;
      b.secondAt = now;
      b.chunksAt = b.chunks;
      b.cpuUsAt = b.cpuUs;
      b.cpuChunksAt = b.cpuChunks;
      b.shownAt = picturesMade.load();
      b.droppedAt = gxBetweenDropped;
      LOG("benchmark: at the place; the 30 FPS pass from %s after %.0f s warm-up",
          re4gx::BenchSteps::Name(b.steps.Level()).c_str(), b.warmup.load());
    } else if (inPhase > 60.0) {
      b.failed = true;
      goBack("the place was not ready in 60 s");
    }
    return;
  }
  case 2: {  // measuring
    if (state < 0 || (b.polls % 30 == 0 && (state & 15) != 2)) {
      b.failed = true;
      goBack("the place was left");
      return;
    }
    const double sec = std::chrono::duration<double>(now - b.secondAt).count();
    if (sec < 1.0) return;
    const int c = static_cast<int>(std::lround((b.chunks - b.chunksAt) / sec));
    const int sh = static_cast<int>(std::lround((picturesMade.load() - b.shownAt) / sec));
    const unsigned dropped = gxBetweenDropped - b.droppedAt;
    // the core thread's processor time a game picture in this second (ms; negative: an older core, not known)
    const unsigned long long cpuChunks = b.cpuChunks - b.cpuChunksAt;
    const double cpuMs = cpuChunks ? static_cast<double>(b.cpuUs - b.cpuUsAt) / 1000.0 / static_cast<double>(cpuChunks)
                                   : -1.0;
    b.cpuUsAt = b.cpuUs;
    b.cpuChunksAt = b.cpuChunks;
    // the GPU's time a picture in this second (ms; negative: not measured, or a new renderer's counters began anew)
    double gpuMs = -1.0;
    if (gx) {
      const re4gx::GxStats &gs = gx->Stats();
      if (gs.gpuTimed >= b.gpuPicturesAt + 10 && gs.gpuMicros >= b.gpuUsAt)
        gpuMs = static_cast<double>(gs.gpuMicros - b.gpuUsAt) / 1000.0 / (gs.gpuTimed - b.gpuPicturesAt);
      // (a timer busier than the clock: not trusted, as Dynamic)
      if (gpuMs >= 0.0 && gpuMs * (gs.gpuTimed - b.gpuPicturesAt) > sec * 1000.0 * 1.25) gpuMs = -1.0;
      b.gpuUsAt = gs.gpuMicros;
      b.gpuPicturesAt = gs.gpuTimed;
    }
    b.chunksAt = b.chunks;
    b.shownAt = picturesMade.load();
    b.droppedAt = gxBetweenDropped;
    b.secondAt = now;
    if (b.mode.load() == 1) {
      // the check: the second counted for the app's window (the level the renderer draws at, Dynamic's)
      const bool sixty = optSmooth.load() != 0;
      b.mSeconds++;
      b.mChunks += c;
      b.mShown += sh;
      if (c < re4gx::BenchSteps::kWeakChunks || (sixty && sh < re4gx::BenchSteps::kWeakShown)) b.mWeak++;
      b.mLevels += infoScale.load();
      b.level = infoScale.load();
      b.rate10 = (sixty ? sh : c) * 10;
      return;
    }
    std::string line;
    const re4gx::BenchSteps::Step step =
        b.steps.Second(std::chrono::duration<double>(now - b.start).count(), c, sh, dropped, &line, cpuMs, gpuMs);
    b.rate10 = b.steps.Rate10();
    if (step != re4gx::BenchSteps::kNone) {
      LOG("%s", line.c_str());
      // the cores' clocks at each step: a device that grows hot (the clock it may reach falls) or switches its
      // fastest core off shows in the report (the project owner's log 06.11.2026: the render thread at 1286 MHz)
      char clocks[320];
      re4cpu::DescribeClocks(re4cpu::GetLayout(), clocks, sizeof(clocks));
      char may[96];
      re4cpu::AffinityText(may, sizeof(may));
      LOG("benchmark: %s; the render thread on core %d, may use %s", clocks, sched_getcpu(), may);
    }
    switch (step) {
    case re4gx::BenchSteps::kLevel:
      levelBenchSet(b.steps.Level());
      LOG("benchmark: %d FPS pass, now %s", b.steps.Pass() ? 60 : 30, re4gx::BenchSteps::Name(b.steps.Level()).c_str());
      break;
    case re4gx::BenchSteps::kPassDone:
      b.run = 1;
      optSmooth = 1;
      levelBenchSet(b.steps.Level());
      LOG("benchmark: 30 FPS pass: %s (%s); the 60 FPS pass from %s", re4gx::BenchSteps::Name(b.steps.Result(0)).c_str(),
          b.steps.Held(0) ? "stable" : "not stable even there", re4gx::BenchSteps::Name(b.steps.Level()).c_str());
      break;
    case re4gx::BenchSteps::kDone:
      levelBenchResults(now);
      break;
    default:
      break;
    }
    return;
  }
  case 3:
  case 6:  // going back
    if ((state & 15) == 4 || state < 0 || inPhase > 90.0)
      finish(b.phase.load() == 3 ? 4 : b.failed ? -3 : 5);
    return;
  }
}

// (1.2.6, the steady 30; a user's Galaxy S10e, Exynos 9820, 30 FPS on its 60 Hz screen: "feels like 15-25 FPS", 30-43 %
// of the new pictures one or three vsyncs long while the core's came evenly; the PC model
// reports/30fps-pacing-2026-12-04/pace30.py) At 30 game pictures a second the render loop showed the last picture again
// at every free vsync; Vulkan's queue held such a repeat (vkQueuePresent blocked 13-14 ms), and a new picture ready then
// went a vsync later, the next one a vsync early. Now, at 30 game pictures a second (60 FPS off) on a screen near 60 Hz
// with "Even frame pacing" and the screen's present times there (Vulkan VK_GOOGLE_display_timing, OpenGL ES
// EGL_ANDROID_presentation_time): each new game picture asks for its vsync on a grid of two (PresentPacer's `thirty`: 3
// vsyncs after its drawing's, 2 to 4 as the pictures come), and no picture is shown again in between: Vulkan presents
// nothing then (the screen keeps the last picture), OpenGL ES (GLSurfaceView swaps after every drawing) waits for the
// game's next picture before it draws (CoreBridge.draw; a picture again only when none came for 2.5 vsyncs, without a
// time: an untimed one queued behind a timed picture would have Android drop the timed one and show its copy early).
// PictureHold (it only held a picture that came a vsync early) rests meanwhile. Only while the game sends its pictures
// (not while the app's menu pauses it, nor 0.1 s after its last one: loading, its own pauses; there every vsync shows
// the picture as before, so the menu's changes show at once), not in photo mode, not while the present times stand
// aside (a device behind). RE4_GX_THIRTY=0: as until 1.2.5 (the comparison).
// (1.2.6, second round: the same S10e user, "Even frame pacing" on and Frame skip off: 22-26 game pictures a second, the
// game slower) Not while its guard rests (re4gx::SteadyThirtyGuard, thirtyRest): the renderer behind the game (drawGx:
// the next chunk there already at a new picture) or PresentPacer stepped aside while it ran; each picture then comes as
// soon as possible, as without it, so the steady 30 never leaves the game slower than without it.
// (1.2.6, third round: his second report, the screen measured at 16.70-16.72 ms a vsync, 59.8-59.9 Hz) On a screen
// within 1 % of 59.94 Hz (PresentPacer::FitsThirty, where the game's retraces follow the screen; before 59.9 .. 60.5
// Hz, and on its edge the steady 30 went on and off many times a second), and on only after its conditions held half
// a second (SteadyThirtyGuard::Settled). The log's "off" line says why (thirtyWhy).
re4gx::SteadyThirtyGuard thirtyGuard;

// (1.2.6, second round) The steady 30 rests (thirtyGuard) from `nowNs` (the steady clock) on; `why` for the log.
void thirtyRest(long long nowNs, bool late, const char *why) {
  const long long rest = thirtyGuard.StepAside(nowNs, late);
  static unsigned lines;
  if (++lines <= 40 || thirtyGuard.asides % 100 == 0)
    LOG("picture pacing: the steady 30 rests for %lld s (%s); each picture at the next free vsync meanwhile (%u times "
        "so far: %u behind the game, %u late)",
        rest / 1000000000LL, why, thirtyGuard.asides, thirtyGuard.behind, thirtyGuard.late);
}

// (1.2.6, third round) Why the steady 30 is off at this drawing (the log's "off" line); nullptr while it is on.
const char *thirtyWhy = nullptr;

bool thirtyMode(bool smoothOn, double nowSec) {
  static const bool off = std::getenv("RE4_GX_THIRTY") && *std::getenv("RE4_GX_THIRTY") == '0';
  static bool wasOn = false;
  static unsigned pacerAsides = 0;
  static char screen[96];
  const long long nowNs = static_cast<long long>(nowSec * 1e9);
  // PresentPacer stepped aside while the steady 30 ran (pictures late even 4 vsyncs after their drawing, or chunks Frame
  // skip left out): its own rest would end at the next picture shown the usual way (Target's Reset), the guard's stays
  if (present::pacer.asides != pacerAsides) {
    pacerAsides = present::pacer.asides;
    if (wasOn)
      thirtyRest(nowNs, true, "pictures late against the times asked, or chunks left out");
  }
  const long long period = displayVsyncPeriod.load();
  const char *why = nullptr;
  if (off)
    why = "RE4_GX_THIRTY=0";
  else if (!gx)
    why = "no renderer";
  else if (!optEvenPacing.load())
    why = "Even frame pacing off";
  else if (smoothOn)
    why = "60 FPS on";
  else if (chunkRate.Sixty(nowSec))
    why = "the game at 60 pictures a second";
  else if (present::every.load() != 1)
    why = "a picture every few vsyncs of a faster screen";
  else if (photoOn.load())
    why = "photo mode";
  else if (corePaused.load())
    why = "the game paused";
  else if (nowSec - chunkRate.Last() > 0.1)
    why = "no game picture for 0.1 s";
  else if (present::pacer.Aside())
    why = "present times set aside";
  else if (thirtyGuard.Aside(nowNs))
    why = "resting";
  else if (!re4gx::PresentPacer::FitsThirty(period)) {
    std::snprintf(screen, sizeof(screen), "the screen at %.2f ms a vsync, not within 1 %% of 59.94 Hz",
                  period / 1e6);
    why = screen;
  } else if (gx->Api() == re4gx::GxApi::kVulkan ? !gx->PresentTimes() || present::vkOff
                                                : present::presentationTime == nullptr)
    why = "no present times";
  // (third round) on once its conditions held half a second: a condition on its edge (the S10e's screen period)
  // switched it on and off many times a second
  const bool on = thirtyGuard.Settled(!why, wasOn, nowNs);
  thirtyWhy = on ? nullptr : why ? why : "settling";
  wasOn = on;
  if (on)
    thirtyGuard.Running(nowNs);
  return on;
}

// (1.2.6) The steady 30 and no new picture yet: wait for the core's next one (taken ahead, drawn at once as skipNext),
// at most `vsyncs` vsync periods; Vulkan 1 (up to the next vsync: its loop presents nothing meanwhile, so nothing else
// paces it), OpenGL ES 2.5 before its drawing (CoreBridge.draw).
void waitForPicture(double vsyncs) {
  if (!api.gxAcquire)
    return;
  const long long period = displayVsyncPeriod.load(), at = displayVsyncAt.load();
  const auto start = std::chrono::steady_clock::now();
  const long long nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(start.time_since_epoch()).count();
  long long wait = period > 0 ? static_cast<long long>(vsyncs * period) : 4000000LL;
  if (vsyncs <= 1.0 && period > 0 && at > 0 && nowNs >= at)
    wait = std::min(wait, at + ((nowNs - at) / period + 1) * period - nowNs);
  const auto until = start + std::chrono::nanoseconds(std::min(wait, 50000000LL));
  while (!skipNext && std::chrono::steady_clock::now() < until) {
    if (const Re4GxChunk *c = api.gxAcquire()) {
      skipNext = c;
      autoNote(c, false);
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

bool drawGx() {
  present::thirty.store(0);  // (1.2.6: set again below when this drawing reaches its present; an early return: none)
  if (gxMode < 0) {
    const char *view = getenv("RE4_VIEW");
    gxMode = (view && std::string(view) == "bridge") || !api.gxAcquire ? 0 : 1;
    LOG("view: %s", gxMode ? "GX" : "bridge");
  }
  if (gxMode == 0) return false;
  // the renderer before new picture options: it hands its EFB copies to the new one, then goes
  std::unique_ptr<re4gx::GxRenderer> previous;
  if (gx && optSerial.load() != optApplied && !corePaused.load()) {
    // new picture options: the renderer anew, the core sends everything again (not the EFB copies:
    // those the game made once, at a room's start, come from the renderer before)
    previous = std::move(gx);
    smoothDrop();
    if (api.gxDetach) api.gxDetach();
  }
  if (!gx) {
    optApplied = optSerial.load();
    smoothTooSlow = false;
    // a new renderer counts from 0: the log's figures per chunk start over too
    gxWork = re4gx::GxStats();
    gxDraws = 0;
    gxRunMs = gxRunMax = 0;
    gxRunCount = gxFrames = 0;
    gxRunCpuNs = 0;
    gxRunOnKind[0] = gxRunOnKind[1] = gxRunOnKind[2] = 0;
    gxSince = std::chrono::steady_clock::now();
    // in halves (2: 1x, 3: 1.5x ... 8: 4x); RE4_GX_SCALE (tests) as a multiple, "1.5" too
    int scale = optScale.load();
    if (scale < 2 || scale > 8) {
      const char *scaleText = getenv("RE4_GX_SCALE");
      scale = scaleText ? static_cast<int>(std::lround(std::atof(scaleText) * 2.0)) : 0;
    }
    autoLevelOn = scale < 2 || scale > 8;
    int proven = 0;  // the benchmark's level (AutoLevel: up to it a step up needs the GPU only not clearly behind)
    if (scale < 2 || scale > 8) {
      // automatic: one level below the one whose 336 picture rows come closest to the screen's
      // rows (wish of the project owner, 19.10.2026: the Retroid's 1080 rows take 2, not 3;
      // CoreMenu.autoScale is the same)
      const int rows = std::min(height, width * 9 / 16);
      scale = 2 * std::max(1, std::min(3, (rows + 168) / 336) - 1);
      // measured by the benchmark on this device: its level for 30 or 60 pictures a second (the rainy dock is one of
      // the heaviest places of the game; since 0.99.14 a level holds there only with a reserve, gx_bench_steps.h).
      // Until 0.99.13 half a level more (wish of the project owner, 06.11.2026): his Retroid measured 3x with 60 FPS
      // and went to 3.5x again and again, back down within seconds (report 09914-benchmark-dynres). Decision of the
      // project owner, 13.11.2026: up to the measured level, nothing above it
      const int cap = optSmooth.load() ? optCap60.load() : optCap30.load();
      if (cap >= 2 && cap <= 8) {
        scale = cap;
        proven = cap;
        LOG("dynamic resolution: up to %sx, the benchmark's level for %d pictures a second (nothing above it)",
            ScaleName(scale).c_str(), optSmooth.load() ? 60 : 30);
      }
    }
    const int dynTop = scale;  // Dynamic's highest level (the benchmark's check, mode 1, starts there too)
    // (1.2.2) a fixed scale: no Dynamic (it neither lowers it under load nor caps it at the benchmark's level for 60
    // pictures a second); said so, with that level when it is lower (a user's Infinix X6880: fixed 1.5x with 60 FPS, its
    // GPU at 13-17 ms a picture, 60 FPS fell to 30 again and again, and the start's "up to 3 / 2 halves" line read as if
    // Dynamic were on)
    fixedAbove60 = 0;
    fixedAbove60Said = false;
    if (!autoLevelOn) {
      const int cap60 = optCap60.load();
      fixedAbove60 = optSmooth.load() && cap60 >= 2 && cap60 < scale ? cap60 : 0;
      if (fixedAbove60)
        LOG("dynamic resolution: off (the menu's fixed %sx); with 60 FPS the benchmark measured %sx here: Dynamic would "
            "draw at that", ScaleName(scale).c_str(), ScaleName(cap60).c_str());
      else
        LOG("dynamic resolution: off (the menu's fixed %sx)", ScaleName(scale).c_str());
    }
    // once per run: does this GPU compute the movie colours like the GameCube (gx_selfcheck.cpp;
    // the Galaxy A36 showed them green and brown)? Before any renderer, on a renderer of its own;
    // on wrong pixels it picks a way of writing the TEV's lerp that this GPU computes right.
    // Vulkan's check runs below, after its renderer started (the same device).
    static bool gpuCheckedGl = false;
    if (!gpuCheckedGl && !(gxVulkan() && !vulkanFailed)) {
      gpuCheckedGl = true;
      LOG("%s", re4gx::MovieColourCheck(nullptr).c_str());
    }
    if (benchForcing() && levelBench.phase.load() == 2) {
      scale = levelBench.level.load();
      autoLevelOn = false;
      LOG("benchmark: the new renderer at the benchmark's level %s", re4gx::BenchSteps::Name(scale).c_str());
    }
    // (0.99.14) Dynamic: not at a level that did not hold in this room in the last minutes (a renderer made anew after
    // the app menu or a benchmark began at the top again, also where the top had just failed)
    if (autoLevelOn) {
      const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      const int safe = autoLevel.StartLevel(dynTop, scale, t, static_cast<int>(frame.room), 2);
      if (safe != scale) {
        LOG("dynamic resolution: %sx did not hold in r%03x in the last %.0f min: the new renderer starts at %sx",
            ScaleName(scale).c_str(), static_cast<unsigned>(frame.room), re4gx::AutoLevel::kRoomForget / 60.0,
            ScaleName(safe).c_str());
        scale = safe;
      }
    }
    replayGx(scale);
    const bool vulkan = gxVulkan() && !vulkanFailed;
    if (vulkan && !vkWindow)
      return false;  // the Vulkan surface's window has not come yet
    gx = std::make_unique<re4gx::GxRenderer>(vulkan ? re4gx::GxApi::kVulkan : re4gx::GxApi::kGl);
    if (vulkan && gx->Api() != re4gx::GxApi::kVulkan) {
      // a build without the Vulkan renderer: the surface has no GL context, CoreActivity goes over to GLES
      LOG("GX renderer (Vulkan): not in this build; over to OpenGL ES");
      {
        std::lock_guard<std::mutex> lock(vulkanProblemLock);
        vulkanProblem = "this build has no Vulkan renderer";
      }
      vulkanFailed = true;
      gx.reset();
      if (previous) previous->Release();
      return false;
    }
    if (vulkan)
      gx->SetWindow(vkWindow, width, height);
    re4gx::GxOptions options;
    options.samples = std::max(1, optSamples.load());
    options.anisotropy = static_cast<float>(std::max(1, optAnisotropy.load()));
    if (optInvalidate.load() < 0) {
      const char *invalidate = getenv("RE4_GX_INVALIDATE");
      optInvalidate = invalidate && *invalidate == '1' ? 1 : 0;
    }
    options.invalidate = optInvalidate.load() != 0;
    options.tiledMsaa = optTiled.load() != 0;
    options.halfDof = optHalfDof.load() != 0;
    const char *ringEnv = getenv("RE4_GX_VERTEX_RING");
    options.vertexRing = optVertexRing.load() != 0 || (ringEnv && *ringEnv == '1');
    gx->SetOptions(options);
    // the depth of the pictures whose chunks peeked (GXPeekZ), to the core: the glow of torches stays
    // behind walls (a GameCube; before 26.10.2026 it shone through them)
    if (api.depth && !getenv("RE4_GX_NO_DEPTH_MAP"))
      gx->SetDepthSink([](const std::uint32_t *cells, std::uint32_t serial) { api.depth(cells, serial); });
    std::string error;
    if (!gx->InitHalves(scale, &error)) {
      if (vulkan) {
        // Vulkan could not start: CoreActivity hears it (rendererProblem) and goes over to GLES
        LOG("GX renderer (Vulkan): %s; over to OpenGL ES", error.c_str());
        {
          std::lock_guard<std::mutex> lock(vulkanProblemLock);
          vulkanProblem = error.empty() ? "Vulkan could not start" : error;
        }
        vulkanFailed = true;
        gx.reset();
        if (previous) previous->Release();
        return false;
      }
      LOG("GX renderer: %s; the bridge draws", error.c_str());
      gx.reset();
      if (previous) previous->Release();
      gxMode = 0;
      return false;
    }
    // the movie colours under Vulkan, once per run (gx_selfcheck.cpp): its driver compiles the shaders on a way of
    // its own (an Adreno 840 showed the movies green under Vulkan only, report 13.11.2026). On a renderer of its own
    // on the device the new one holds (not made and dropped again), before the new one made any GX shader: the way
    // of writing the lerp it picks holds for every shader after it (and the pipelines made ahead, gx_vk.cpp).
    static bool gpuCheckedVk = false;
    if (vulkan && !gpuCheckedVk) {
      gpuCheckedVk = true;
      LOG("%s", re4gx::MovieColourCheck(nullptr, re4gx::GxApi::kVulkan).c_str());
    }
    if (previous) {
      previous->HandOverCopies(*gx);
      previous->Release();
      previous.reset();
      if (gx->Stats().handedCopies) LOG("GX: %u EFB copies taken over from the renderer before", gx->Stats().handedCopies);
    }
    // linked shader programs from earlier runs (RE4_GX_PROGRAM_CACHE, set by CoreActivity)
    const char *cache = getenv("RE4_GX_PROGRAM_CACHE");
    bool cached = false;
    if (cache && *cache) {
      mkdir(cache, 0775);
      cached = gx->SetProgramCache(cache);
    }
    // the app's list of programs (its asset gx-programs.keys, CoreActivity)
    const char *programList = getenv("RE4_GX_PROGRAM_LIST");
    if (cached && programList && *programList) gx->SetProgramList(programList);
    // (GL's programs on a thread of its own; the Vulkan renderer keeps its SPIR-V and pipelines itself)
    if (cached && !vulkan)
      startWarm(cache, programList ? programList : "", gx->Samples() > 1 && options.centroid ? 1u : 0u);
    int maxSamples = 1;
    float maxAnisotropy = 1.0f;
    if (vulkan) {
      maxSamples = 4;  // every Vulkan device draws and samples 4 (the renderer takes fewer where it must)
      // the device's strongest filtering (1.1.3: until 1.1.2 the level in use, so the menu offered nothing above the
      // level chosen last; a user's nubia with Adreno 730 went from 16 down to 4 and stayed there after restarts)
      maxAnisotropy = gx->MaxAnisotropy();
    } else
      re4gx::GxRenderer::Limits(&maxSamples, &maxAnisotropy);
    LOG("GX renderer: %s", gx->ApiInfo().c_str());
    {
      std::lock_guard<std::mutex> lock(vulkanProblemLock);
      rendererInfoText = gx->ApiInfo();
    }
    infoMaxSamples = maxSamples;
    infoMaxAnisotropy = static_cast<int>(maxAnisotropy);
    infoScale = scale;
    infoSamples = gx->Samples();
    infoAnisotropy = static_cast<int>(gx->Anisotropy());
    LOG("GX renderer ready, EFB scale %s, %d samples (of %d)%s, anisotropy %.0f (of %.0f), depth of field's blur "
        "at %s resolution, program cache %s",
        ScaleName(scale).c_str(), gx->Samples(), maxSamples,
        gx->Samples() > 1 ? (gx->TiledMsaa() ? " on the tiles" : " in own buffers") : "", gx->Anisotropy(),
        maxAnisotropy, gx->HalfDof() ? "half" : "full", cached ? cache : "off");
    char layout[256];
    re4cpu::GetLayout().Describe(layout, sizeof(layout));
    LOG("processor: %s", layout);
    const int tid = re4cpu::ThreadId();
    if (renderPlaced != tid) {
      // a new render thread: placed by the menu's setting at its next run
      renderPlaced = tid;
      renderFast = -1;
    }
    if (autoLevelOn) {
      // in half steps down to 1x (wish of the project owner, 27.10.2026: 2x straight to 1x lost too much)
      autoLevel.Start(dynTop, std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(),
                      2, true, proven, scale);
      LOG("dynamic resolution: from level %sx (the top %sx, %s), half a level lower where the GPU falls behind, up "
          "again only with room for the next level; a level that did not hold in a room is not tried there for %.0f min",
          ScaleName(scale).c_str(), ScaleName(dynTop).c_str(), proven ? "the benchmark's" : "the screen's",
          re4gx::AutoLevel::kRoomForget / 60.0);
    }
  }
  // one chunk per displayed frame: every picture the game makes is shown (a
  // renderer slower than the game slows the game down, the core waits for it,
  // instead of skipping pictures)
  const auto now = std::chrono::steady_clock::now();
  const long long cpuNow = re4cpu::ThreadNs();
  // 1.1.6: the renderer's counters before this chunk, for the line of a long Run (longRunLine)
  const re4gx::GxStats statsBefore = gx ? gx->Stats() : re4gx::GxStats{};
  if (gxSince.time_since_epoch().count() == 0) gxSince = now;
  gxFrames++;
  // diagnosis (RE4_GX_DUMP_DIR, RE4_GX_DUMP_EVERY seconds, at most 6): the
  // renderer detaches, so the next chunk starts over with the full state and
  // every texture, and that chunk goes to a file (re4_gx_frame_io.h, drawn in
  // the cloud with gx_chunk_render)
  if (gxDumpEvery < 0) {
    const char *dir = getenv("RE4_GX_DUMP_DIR");
    const char *every = getenv("RE4_GX_DUMP_EVERY");
    gxDumpDir = dir ? dir : "";
    gxDumpEvery = gxDumpDir.empty() ? 0 : (every ? std::max(5, std::atoi(every)) : 20);
    if (gxDumpEvery) {
      mkdir(gxDumpDir.c_str(), 0775);
      gxDumpNext = now + std::chrono::seconds(gxDumpEvery);
      LOG("GX dumps every %d s into %s", gxDumpEvery, gxDumpDir.c_str());
    }
  }
  if (gxDumpEvery && !gxDumpWanted && !gxDumpSeriesLeft && gxDumpCount < 6 && now >= gxDumpNext) {
    smoothDrop();
    api.gxDetach();
    gxDumpWanted = true;
    gxDumpNext = now + std::chrono::seconds(gxDumpEvery);
  }
  if (!gxDumpWanted && !gxDumpSeriesLeft && gxDumpCount < 40) {
    std::lock_guard<std::mutex> lock(gxDumpLock);
    if (gxDumpAsked) {
      gxDumpAsked--;
      if (gxDumpDir.empty()) {
        gxDumpDir = gxDumpAskedDir;
        mkdir(gxDumpDir.c_str(), 0775);
      }
      if (!gxDumpDir.empty()) {
        smoothDrop();
        api.gxDetach();
        gxDumpWanted = true;
        gxDumpSeriesWanted = true;
        LOG("GX dump asked for (controller)");
        // where the player stands, for checks on the PC (RE4_TEST_PLACE)
        for (const Re4CoreModel &mdl : frame.models) {
          if (mdl.manager == 0 && mdl.id == 0) {
            LOG("R3: room 0x%03x, player at %.0f %.0f %.0f, camera %.0f %.0f %.0f -> %.0f %.0f %.0f", frame.room,
                mdl.matrix[3], mdl.matrix[7], mdl.matrix[11], frame.eye[0], frame.eye[1], frame.eye[2],
                frame.target[0], frame.target[1], frame.target[2]);
            break;
          }
        }
      }
    }
  }
  // a hit on the player: the settings
  if (gxHitDumps < 0) {
    const char *hits = getenv("RE4_GX_DUMP_ON_HIT");
    const char *folder = getenv("RE4_GX_DUMP_FOLDER");
    gxHitDumps = hits && folder && *folder ? std::max(0, std::atoi(hits)) : 0;
    if (folder && *folder && gxDumpDir.empty()) {
      gxDumpDir = folder;
      mkdir(gxDumpDir.c_str(), 0775);
    }
  }
  // 60 FPS (experimental): records the draws while on; a chunk whose in-between picture is on
  // the screen runs now (it was taken, dumped and counted at the refresh before)
  // (1.2.2) a screen of 85..95 Hz (a game mode holding 90 Hz): an even 30 instead of 60 alternating one and two vsyncs,
  // with "Even frame pacing"; back when the screen runs at 60 or 120 Hz again (a line each time)
  {
    const long long period = displayVsyncPeriod.load();
    const double t = std::chrono::duration<double>(now.time_since_epoch()).count();
    if (sixtyScreen.Note(period, t) || smoothScreenOff != (sixtyScreen.uneven && optEvenPacing.load())) {
      const bool off = sixtyScreen.uneven && optEvenPacing.load();
      if (off != smoothScreenOff && optSmooth.load())
        LOG(off ? "60 FPS: the screen runs at %.1f Hz, where 60 pictures a second alternate one and two vsyncs: an even "
                  "30 (three vsyncs a picture) while it stays there (\"Even frame pacing\")"
                : "60 FPS: the screen at %.1f Hz again: in-between pictures on",
            period > 0 ? 1e9 / period : 0.0);
      smoothScreenOff = off;
    }
  }
  const bool smoothOn = optSmooth.load() != 0 && !smoothTooSlow && !smoothScreenOff;
  gx->SetRecording(smoothOn);
  gx->SetFxaa(optFxaa.load() != 0);
  static const int sharpenEnv = getenv("RE4_GX_SHARPEN") ? atoi(getenv("RE4_GX_SHARPEN")) : 0;
  gx->SetSharpen(sharpenEnv > 0 ? sharpenEnv : optSharpen.load());
  static const char *upscalerEnv = getenv("RE4_GX_UPSCALER");
  gx->SetUpscaler(upscalerEnv && *upscalerEnv ? atoi(upscalerEnv) : optUpscaler.load());
  // "Sharper menu text" (1.0.0): RE4_WORD_SHARPEN=0/1 wins over the menu
  static const char *wordsEnv = getenv("RE4_WORD_SHARPEN");
  gx->SetWordSharpen(wordsEnv && *wordsEnv ? *wordsEnv == '1' : optSharperText.load() != 0);
  static const bool tvEnv = getenv("RE4_GX_TV_FILTER") && *getenv("RE4_GX_TV_FILTER") == '1';
  gx->SetTvFilter(optTvFilter.load() != 0 || tvEnv);
  gx->SetBandwidthSave(optVkBandwidth.load() != 0);
  static const bool psxEnv = getenv("RE4_GX_PSX") && *getenv("RE4_GX_PSX") == '1';
  gx->SetPsx(optPsx.load() != 0 || psxEnv);
  {
    // RE4_TEX_PACK_KEEP=<bits> wins over the Mods page (1 costumes, 2 weapons original)
    static const char *keepEnv = getenv("RE4_TEX_PACK_KEEP");
    gx->SetTexturePackKeep(keepEnv && *keepEnv ? static_cast<unsigned>(atoi(keepEnv)) : texPackKeep.load());
    std::lock_guard<std::mutex> lock(texPackLock);
    gx->SetTexturePack(texPack, texPackLevel, texPackBudget);
  }
  if (gx->TakeTexturesDropped()) {
    // another pack, level or the PSone demake (1.1.7: or the GL driver out of memory, gx_gl.cpp WatchErrors): the
    // textures went, the game core sends them all again
    smoothDrop();
    api.gxDetach();
    LOG("GX: the game's textures are sent again");
  }
  {
    const re4gx::GxStats &st = gx->Stats();
    texPackReplaced.store(st.hdTextures);
    texPackLooked.store(st.hdLookups);
    texPackBytes.store(st.hdBytesNow);
    // the error report and the device tests: what the HD textures cost so far, at most every 5 seconds
    static unsigned loggedLookups = 0;
    static std::chrono::steady_clock::time_point loggedAt;
    const auto at = std::chrono::steady_clock::now();
    // (the replacements read in the background count too: they come after their lookups)
    if (st.hdLookups + st.hdSwapped != loggedLookups && at - loggedAt > std::chrono::seconds(5)) {
      loggedLookups = st.hdLookups + st.hdSwapped;
      loggedAt = at;
      LOG("HD textures so far: %u of %u replaced, %u over the budget, %u not readable, %.1f MB on the GPU; key %.0f ms, "
          "reading %.0f ms, GPU upload %.0f ms; in the background (0.99.18): %u read, %zu waiting, %u dropped, the "
          "loader read %.0f ms, longest wait %.0f ms",
          st.hdTextures, st.hdLookups, st.hdOverBudget, st.hdReadErrors, st.hdBytesNow / 1048576.0, st.hdKeyUs / 1000.0,
          st.hdReadUs / 1000.0, st.hdUploadUs / 1000.0, st.hdSwapped, st.hdWaitingNow, st.hdStale,
          st.hdLoaderReadUs / 1000.0, st.hdWaitMaxUs / 1000.0);
    }
  }
  static const int crtEnv = getenv("RE4_GX_CRT") ? atoi(getenv("RE4_GX_CRT")) : 0;
  gx->SetCrt(crtEnv > 0 ? crtEnv : optCrt.load());
  static const int bloomEnv = getenv("RE4_GX_BLOOM") ? atoi(getenv("RE4_GX_BLOOM")) : 0;
  gx->SetBloom(bloomEnv > 0 ? bloomEnv : optBloom.load());
  // real-time shadows (every build since 16.11.2026; Off: 0, nothing of them runs)
  static const int shadowsEnv = getenv("RE4_GX_SHADOWS") ? atoi(getenv("RE4_GX_SHADOWS")) : -1;
  const int shadowsWanted = shadowsEnv >= 0 ? shadowsEnv : optShadows.load();
  gx->SetShadows(shadowsWanted);
  // the core's part of them, asked once while they are wanted and the core runs (16.11.2026: on the device the menu
  // said "on" and nothing changed, and nothing in the log said why): a core built before them, or one that knows
  // only the figures, is named in the log
  static int coreShadows = -1;  // -1: not asked yet
  if (shadowsWanted > 0 && coreShadows < 0 && api.state && api.state() == RE4_CORE_RUNNING) {
    coreShadows = api.rtShadows ? std::max(0, api.rtShadows()) : 0;
    if (coreShadows == 0)
      LOG("real-time shadows: a core without real-time shadows (rebuild the core: port/docs/lokal-bauen.md); the "
          "renderer waits for the core's marks in vain");
    else if (coreShadows < shadowsWanted)
      LOG("real-time shadows: the core knows only the figures' (rebuild the core for the objects')");
    else
      LOG("real-time shadows: the core knows them (%s)", coreShadows >= 2 ? "characters and objects" : "characters");
  }
  static int colourEnvMode = -1, colourEnvLevel = 1;
  if (colourEnvMode < 0) {
    colourEnvMode = 0;
    if (const char *e = getenv("RE4_GX_COLOUR"))
      std::sscanf(e, "%d,%d", &colourEnvMode, &colourEnvLevel);
  }
  const int colour = optColour.load();
  if (colourEnvMode > 0)
    gx->SetColour(colourEnvMode, colourEnvLevel);
  else
    gx->SetColour(colour / 4, colour % 4);
  static const int bloodMistEnv = getenv("RE4_GX_FOG_TINT") ? atoi(getenv("RE4_GX_FOG_TINT")) : 0;
  gx->SetFogTint(bloodMistEnv > 0 ? bloodMistEnv : optBloodMist.load());
  static const int grimMistEnv = getenv("RE4_GX_GRIM_MIST") ? atoi(getenv("RE4_GX_GRIM_MIST")) : 0;
  gx->SetGrimMist(grimMistEnv > 0 ? grimMistEnv : optGrimMist.load());
  static const bool flaresEnv = getenv("RE4_GX_FLARES") && *getenv("RE4_GX_FLARES") == '1';
  gx->SetFlares(optFlares.load() != 0 || flaresEnv);
  gx->SetFlareHalos(optFlares.load() != 1);
  gx->SetDofStrong(optDof.load() == 2);
  gx->SetDofStatic(optDofStatic.load() != 0);
  static const bool mergeEnv = getenv("RE4_GX_MERGE") && *getenv("RE4_GX_MERGE") == '1';
  // not with Vulkan (question of the project owner, 09.11.2026): its draw calls are cheap, merging only adds pipelines
  // to build (the menu greys the switch out); the test switch RE4_GX_MERGE=1 still merges there
  gx->SetMerge((optMerge.load() != 0 && gx->Api() != re4gx::GxApi::kVulkan) || mergeEnv);
  if (!smoothOn && smoothPrev) {
    api.gxRelease(smoothPrev);
    smoothPrev = nullptr;
  }
  // the room the game is in: Prewarm takes the programs this room drew with before (01.11.2026)
  gx->SetRoom(frame.room);
  // a break for Dynamic and the 60 FPS pacer: a room starts (its loading, its programs made ahead) or the core ran
  // again after a pause (the app menu); their windows start anew after a few quiet seconds (the project owner's log
  // 06.11.2026: 2x -> 1.5x 1.6 s after r11b started, the window before had spanned the menu)
  {
    static int breakRoom = -1;
    static bool breakPaused = false;
    const bool paused = corePaused.load();
    const bool roomStart = breakRoom >= 0 && static_cast<int>(frame.room) != breakRoom;
    if (roomStart || (breakPaused && !paused)) {
      const double t = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
      autoLevel.Restart(t);
      // (1.0.0) a room's start ends a pause of the in-between pictures at once, the app menu closing only one of 5 s
      if (!benchForcing()) {
        std::string why;
        smoothPacer.Break(t, re4gx::AutoLevel::kQuiet,
                          roomStart ? re4gx::SmoothPacer::BreakKind::kRoom : re4gx::SmoothPacer::BreakKind::kMenu, &why);
        if (!why.empty() && smoothOn)
          LOG("%s", why.c_str());
      }
      // (0.99.14) where Dynamic stands at each room's start: the level, its steps, the rooms remembered
      if (roomStart && autoLevelOn && !benchForcing())
        LOG("%s; now r%03x", autoLevel.Summary(t).c_str(), static_cast<unsigned>(frame.room));
    }
    breakRoom = static_cast<int>(frame.room);
    breakPaused = paused;
  }
  const Re4GxChunk *deferred = smoothNext;
  smoothNext = nullptr;
  const bool fresh = !deferred && !skipNext;  // (a chunk taken ahead or held already is never held again)
  const Re4GxChunk *chunk = deferred ? deferred : skipNext ? skipNext : api.gxAcquire();
  if (chunk == skipNext)
    skipNext = nullptr;
  else if (chunk && !deferred)
    autoNote(chunk, smoothOn);  // (each chunk once: a held one comes back as skipNext)
  // A steady rhythm (0.99.12, a user's Helio G85 phone at 30 FPS on 60 Hz: 46 % of the new pictures two vsyncs apart,
  // the others 1 and 3 in turn, felt as small frame drops): a new game picture that is ready one vsync after the last
  // one (that one came late) waits for the next vsync, so every picture shows for two. Only at 30 game pictures a
  // second without 60 FPS on a screen near 60 Hz (since 1.0.0 also near 90 Hz: three vsyncs a picture, one ready after
  // one or two waits one), and only while the render thread keeps up; never twice for a chunk (skipNext draws it at
  // the next refresh). (1.2.6: not in the steady 30, thirtyMode: there each picture asks for its vsync)
  bool thirtyNow = thirtyMode(smoothOn, std::chrono::duration<double>(now.time_since_epoch()).count());
  {
    static int thirtyWas = -1;
    if (thirtyNow != (thirtyWas == 1)) {
      static unsigned lines;
      if (thirtyWas >= 0 && (++lines <= 40 || lines % 100 == 0)) {
        if (thirtyNow)
          LOG("picture pacing: the steady 30 on (each new picture asked for its vsync on a grid of two, no picture "
              "again in between; %u switches so far)", lines);
        else
          LOG("picture pacing: the steady 30 off (%s; each picture at the next free vsync as before; %u switches so "
              "far)", thirtyWhy ? thirtyWhy : "?", lines);
      }
      thirtyWas = thirtyNow ? 1 : 0;
    }
  }
  bool drewNew = false;  // (1.2.6) this drawing made a new picture
  // (1.2.6, third round) the core's next chunk, taken when a picture would have been held: the renderer behind
  const Re4GxChunk *ahead = nullptr;
  const bool capturing = gxDumpWanted || gxDumpSeriesLeft || gxHitShotsLeft || gxHitSeriesPending;
  if (chunk && fresh && !smoothOn && !thirtyNow) {
    const long long nowNs = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    const long long at = displayVsyncAt.load(), period = displayVsyncPeriod.load();
    const double nowSec = std::chrono::duration<double>(now.time_since_epoch()).count();
    if (optEvenPacing.load() && !chunkRate.Sixty(nowSec) &&
        pictureHold.Due(re4gx::PictureCadence::Snap(nowNs, at, period), period)) {
      // (third round, the S10e: with only this hold on, the game waited 9.9 ms a picture for the renderer) held only
      // while the renderer keeps up; the game's next picture there already: this one now, the next at the next refresh
      if (!capturing && (ahead = api.gxAcquire()) != nullptr) {
        autoNote(ahead, smoothOn);
        pictureHold.behind++;
        if (pictureHold.behind == 1 || pictureHold.behind % 600 == 0)
          LOG("picture pacing: %u new pictures not held back so far (the renderer behind the game: its next picture "
              "there already; %u held)", pictureHold.behind, pictureHold.held);
      } else {
        pictureHold.held++;
        skipNext = chunk;
        chunk = nullptr;
        if (pictureHold.held == 1 || pictureHold.held % 600 == 0)
          LOG("picture pacing: %u new pictures held back one vsync so far (a steady rhythm at 30 a second: %d vsyncs a "
              "picture; %u not held, the renderer behind)", pictureHold.held, re4gx::PictureHold::Target(period),
              pictureHold.behind);
      }
    }
  }
  // Behind: the core has finished the next chunk already. Then the in-between picture (60 FPS) is
  // left out first: it is a picture more for the screen, and drawing it while behind made the game
  // wait for the renderer (Retroid 26.10.2026: 17-19, with the stalls of the blended vertices 3-5
  // game pictures a second). With Frame skip the chunk is also not drawn (its state and textures are
  // applied, GxRenderer::Skip) and the next one drawn at once: the game keeps its pace instead of
  // waiting for a slow GPU. Not while a graphics capture is on its way. (1.2.6, second round) In the steady 30 too: there
  // a new picture comes two vsyncs after the last at the soonest, so a renderer behind never catches up and the game
  // would wait for it (the S10e: 22-26 game pictures a second); behind, it rests (thirtyRest), this picture and the
  // next come as soon as possible.
  // (1.2.6, third round) A picture PictureHold did not hold (`ahead`, the renderer behind): as here, Frame skip leaves
  // it out or the next one comes at the next refresh.
  bool behind = false;
  if (chunk && !deferred && (ahead || ((skipNow() || smoothOn || thirtyNow) && !capturing))) {
    if (const Re4GxChunk *next = ahead ? ahead : api.gxAcquire()) {
      behind = true;
      if (!ahead)
        autoNote(next, smoothOn);
      if (thirtyNow) {
        thirtyRest(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count(), false,
                   "the renderer behind the game: its next picture was there already");
        thirtyNow = false;
      }
      // (Frame skip and 60 FPS are one or the other, CoreMenu; with both set, 60 FPS wins)
      if (skipNow() && !smoothOn && gx->CanSkip(*chunk, *next)) {
        gx->Skip(*chunk);
        api.gxRelease(chunk);
        chunk = next;
        gxSkipped++;
        if (smoothPrev) {
          api.gxRelease(smoothPrev);  // no in-between picture across the chunk left out
          smoothPrev = nullptr;
        }
        if (gxSkipped == 1 || gxSkipped % 500 == 0)
          LOG("frame skip: %u chunks left out so far (the renderer was behind)", gxSkipped);
      } else {
        skipNext = next;  // drawn at the next refresh
      }
    }
  }
  if (chunk) {
    char path[512];
    path[0] = 0;
    char seriesShot[512];
    seriesShot[0] = 0;
    if (!deferred) {
      if (chunk->flags & RE4_GX_CHUNK_MARK) {
        LOG("GX: a hit on the player marked (chunk %u)", gxChunks);
        gxHitCount++;
        if (gxHitDumps > 0) {
          gxHitDumps--;
          gxHitSeriesPending = true;
        }
        if (!gxDumpDir.empty()) {
          gxHitShotsLeft = kGxHitShots;  // from this picture on
          gxHitShotPart = 0;
        }
      } else if (gxHitSeriesPending && (chunk->flags & RE4_GX_CHUNK_RESET)) {
        gxHitSeriesPending = false;
        if (!gxDumpSeriesLeft && !gxDumpWanted && !gxDumpDir.empty() && gxDumpCount < 40) {
          // this chunk starts over: a series from here (continued below)
          gxDumpSeriesIndex = gxDumpCount++;
          gxDumpSeriesPart = 0;
          gxDumpSeriesLeft = kGxHitSeries;
          gxDumpSeriesSequence = chunk->sequence - 1;
        }
      }
      if (gxDumpWanted && (chunk->flags & RE4_GX_CHUNK_RESET)) {
        gxDumpWanted = false;
        if (gxDumpSeriesWanted) {
          gxDumpSeriesWanted = false;
          gxDumpSeriesIndex = gxDumpCount++;
          gxDumpSeriesPart = 0;
          gxDumpSeriesLeft = kGxDumpSeries;
        } else {
          std::snprintf(path, sizeof(path), "%s/gx-geraet-%02u.bin", gxDumpDir.c_str(), gxDumpCount++);
        }
      } else if (gxDumpSeriesLeft && chunk->sequence != gxDumpSeriesSequence + 1) {
        LOG("GX dump series %02u ends after %u chunks (chunk sequence %u after %u)", gxDumpSeriesIndex,
            gxDumpSeriesPart, chunk->sequence, gxDumpSeriesSequence);
        gxDumpSeriesLeft = 0;
      }
      // a series also keeps each picture as this GPU drew it (gx-geraet-NN-KK.bmp):
      // flicker the cloud renderer does not show is then this device's (FILES, M9)
      if (gxDumpSeriesLeft) {
        std::snprintf(seriesShot, sizeof(seriesShot), "%s/gx-geraet-%02u-%02u.bmp", gxDumpDir.c_str(),
                      gxDumpSeriesIndex, gxDumpSeriesPart);
        std::snprintf(path, sizeof(path), "%s/gx-geraet-%02u-%02u.bin", gxDumpDir.c_str(), gxDumpSeriesIndex,
                      gxDumpSeriesPart++);
        gxDumpSeriesSequence = chunk->sequence;
        gxDumpSeriesLeft--;
      }
      if (path[0]) {
        if (FILE *f = std::fopen(path, "wb")) {
          const bool ok = re4gxio::Write(f, *chunk, gxChunks);
          std::fclose(f);
          LOG("GX dump %s (%u draws, chunk %u)%s", path, chunk->draws, gxChunks, ok ? "" : ": write failed");
        }
      }
    }
    // the core thread's processor time for this chunk (the benchmark; the chunk may go back to the core below), and
    // whether it is a menu picture of the game (Dynamic does not judge those)
    const unsigned chunkCpuUs = chunk->coreCpuUs;
    const bool chunkStill = (chunk->flags & RE4_GX_CHUNK_STILL) != 0;
    photoOn.store((chunk->flags & RE4_GX_CHUNK_PHOTO) != 0);
    if (chunk->flags & RE4_GX_CHUNK_PHOTO_REFUSED)
      photoRefused.store(true);
    // the in-between picture first when the switch is on and nothing records this chunk's picture;
    // Run(chunk) then at the next refresh
    bool between = false;
    // the game's own pace: 60 chunks a second (its movies and the title follow the screen, 60 Hz)
    // leave no room for in-between pictures; the next chunk is always there already, which is not
    // the renderer behind (Retroid 28.10.2026: in the opening movie every chunk counted as left out,
    // 60 FPS paused again and again and the dynamic resolution went from 2x to 1x)
    // (each chunk once: one with an in-between picture comes here again for its own picture at the
    // next refresh, `deferred`; counted twice, 30 game pictures a second looked like 60 and every
    // second in-between picture was left out: Retroid 28.10.2026, 45 pictures a second)
    const double chunkAt = std::chrono::duration<double>(now.time_since_epoch()).count();
    if (!deferred)
      chunkRate.Note(chunkAt);
    const bool stream60 = chunkRate.Sixty(chunkAt);
    if (smoothOn && !deferred && smoothPrev && behind && !stream60)
      gxBetweenDropped++;  // behind: this chunk at once, without the picture between
    // an even pace (60fps-plan.md S4): behind again and again, the in-between pictures pause
    bool paced = !stream60;
    // (not while the benchmark measures: its 5 s pause ate half of a level's window, the project owner's log
    // 06.11.2026; there every in-between picture the renderer manages counts, the left-out ones too)
    if (smoothOn && !deferred && smoothPrev && !stream60 && !benchForcing()) {
      std::string why;
      paced = smoothPacer.Chunk(std::chrono::duration<double>(now.time_since_epoch()).count(), behind, &why);
      if (!why.empty())
        LOG("%s", why.c_str());
      // (1.2.2) gone to an even 30 with a fixed scale above the benchmark's level for 60 pictures: once per renderer
      if (!paced && smoothPacer.Off() && fixedAbove60 && !fixedAbove60Said) {
        fixedAbove60Said = true;
        LOG("60 FPS: the menu's fixed %sx is above the benchmark's %sx for 60 pictures a second on this device "
            "(\"Dynamic\" would draw at %sx and keep 60 FPS longer)", ScaleName(gx->Halves()).c_str(),
            ScaleName(fixedAbove60).c_str(), ScaleName(fixedAbove60).c_str());
      }
    }
    if (smoothOn && !deferred && smoothPrev && !behind && paced && !path[0] && !seriesShot[0] && !gxHitShotsLeft) {
      between = gx->Interpolate(*smoothPrev, *chunk, 0.5f);
      if (between) {
        api.gxRelease(smoothPrev);
        smoothPrev = nullptr;
        smoothNext = chunk;
        picturesMade++;
        drewNew = true;
        NotePicture(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
      }
    }
    if (!between) {
      gx->Run(*chunk);
      picturesMade++;
      drewNew = true;
      NotePicture(std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count());
      if (smoothPrev) {
        api.gxRelease(smoothPrev);
        smoothPrev = nullptr;
      }
      // kept while the switch is on: the in-between picture after it reads its vertices
      if (smoothOn)
        smoothPrev = chunk;
      else
        api.gxRelease(chunk);
    }
    if (seriesShot[0]) {
      SaveShot(seriesShot);
    }
    if (gxHitShotsLeft) {
      char shot[512];
      std::snprintf(shot, sizeof(shot), "%s/treffer-%02u-%02u.bmp", gxDumpDir.c_str(), gxHitCount,
                    gxHitShotPart++);
      SaveShot(shot);
      gxHitShotsLeft--;
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - now).count();
    // 60 FPS switched (or given up for a while): the target follows
    if (renderHint.On() && renderHintTarget != renderTargetFor(smoothOn)) {
      renderHintTarget = renderTargetFor(smoothOn);
      const bool done = renderHint.Retarget(renderHintTarget);
      static unsigned retargets;
      if (++retargets <= 10 || retargets % 100 == 0)
        LOG("performance hint: the render thread's target %.1f ms a picture (60 FPS %s, hold higher clocks %s)%s",
            renderHintTarget / 1e6, smoothOn ? "on" : "off", optHoldClocks.load() ? "on" : "off",
            done ? "" : "; not taken by this Android");
    }
    renderHint.Report(static_cast<long long>(ms * 1e6));
    // (1.0.0) the pictures' times for the line when 60 FPS gives up (SmoothPacer)
    if (smoothOn && !benchForcing())
      smoothPacer.Picture(std::chrono::duration<double>(now.time_since_epoch()).count(), ms);
    // the menu's "Force Performance": to the core (the game thread) and for this thread
    const int fast = optFastCores.load();
    if (api.setFastCores && fast != fastSent) {
      api.setFastCores(fast);
      fastSent = fast;
    }
    const int potato = optPotato.load();
    // (while the GPU bench runs its steps set the Potato mode; afterwards the menu's again)
    if (api.setPotato && potato != potatoSent && bench.index < 0) {
      api.setPotato(potato);
      potatoSent = potato;
    }
    const int viewDistance = optViewDistance.load();
    if (api.setViewDistance && viewDistance != viewDistanceSent) {
      api.setViewDistance(viewDistance);
      viewDistanceSent = viewDistance;
      // (the reports: what the core was told; the core logs each fog it shortens, "view: fog type ...")
      LOG("view distance to the core: %s (%d %% of each room's distance fog and far plane)",
          viewDistance > 100 ? "Far" : viewDistance == 100 ? "Normal" : viewDistance >= 75 ? "Medium"
          : viewDistance >= 50 ? "Short" : "Very short", viewDistance);
    }
    // (60 FPS and the game's frame skip exclude each other: the in-between pictures need every picture)
    // (Auto: while the game is under 30, the game's frame skip "as needed" (2, runtime/cpu_skip.cpp: a picture left out
    // only once the game is a whole frame behind, not after every late frame as "Aggressive"; 1.1.0, a user's
    // Snapdragon 460: Auto felt as choppy as Aggressive); its own line says when, so no line here for it)
    const bool autoOn = optSkipAuto.load() != 0 && autoSkip.on;
    const int cpuSkip = smoothOn ? 0 : optCpuSkip.load() != 0 ? 1 : autoOn && autoSkip.cpu ? 2 : 0;
    if (api.setCpuSkip && cpuSkip != cpuSkipSent) {
      api.setCpuSkip(cpuSkip);
      cpuSkipSent = cpuSkip;
      if (optCpuSkip.load() || !optSkipAuto.load())
        LOG("aggressive frame skip to the core: %s", cpuSkip ? "on (the game leaves a picture out while it is behind)"
                                                             : optCpuSkip.load() ? "off (60 FPS is on)" : "off");
    }
    const int vibration = optGameVibration.load();
    const int aim = optAim.load() | (optFarCamera.load() ? 8 : 0)  // bit 3 "Far camera" (patch 0171)
                    | (vibration < 0 ? 0 : vibration ? 0x30 : 0x20)  // bits 4/5 the game's vibration (1.1.0)
                    | (optHealthBars.load() ? 1 << 20 : 0)            // bit 20 the enemy health bars (1.1.0)
                    | (optStackItems.load() & 3) << 21                 // bits 21..22 the cheat "Stack items" (1.1.0)
                    | (optBloody.load() ? 1 << 23 : 0)                 // bit 23 the cheat "Bloody mode" (1.1.3)
                    | (optKeepDrops.load() ? 1 << 18 : 0)              // bit 18 the cheat "Drops stay" (1.3.9)
                    | ((optRapidFire.load() & 1) ? 1 << 30 : 0)        // bit 30 "Rapid fire" for the guns (1.1.6)
                    | ((optRapidFire.load() & 2) ? 1 << 19 : 0)        // bit 19 ... for the knife (1.1.8)
                    | (optKnifeParry.load() ? static_cast<int>(0x80000000u) : 0)  // bit 31 "Knife parry" (1.1.8)
                    | (optMerchant.load() & 3) << 6                    // bits 6/7 the merchant cheats (1.1.3)
                    | (optFov.load() + 32) << 24;                     // bits 24.. "Field of view" (patch 0205)
    if (api.setAim && aim != aimSent) {
      api.setAim(aim);
      aimSent = aim;
    }
    const int sound = optSound.load();
    if (api.setSoundVolume && sound != soundSent) {
      api.setSoundVolume(sound);
      soundSent = sound;
    }
    if (fast != renderFast) {
      const bool first = renderFast < 0;
      renderFast = fast;
      if (fast) {
        char cores[160];
        re4cpu::TheRenderPick() = re4cpu::RenderPick();  // (its cores anew: from KeepOffSlowCores' on)
        re4cpu::KeepOffSlowCores(cores, sizeof(cores), re4cpu::kRenderThread);
        LOG("cores: the render thread %s", cores);
        // (1.2.4, issue 419) Android fought its cores earlier in this run: the fast pool at once
        if (re4cpu::RenderPoolLearned()) {
          char pool[240];
          if (re4cpu::RenderPoolNow(pool, sizeof(pool)))
            LOG("cores: the render thread on the fast pool at once (Android fought its cores earlier in this run): %s",
                pool);
        }
        const int tid = re4cpu::ThreadId();
        const char *why = "";
        renderHintTarget = renderTargetFor(smoothOn);
        renderHint.Open(&tid, 1, renderHintTarget, &why);
        LOG("performance hint: %s (the render thread, %.1f ms a picture)", why, renderHintTarget / 1e6);
      } else {
        renderHint.Close();
        if (!first) re4cpu::ReleaseCores();
        // (1.1.1, a user's vivo with a Dimensity 9200, 60 FPS, "Standard": "jitter and stuttering", the render thread
        // on the middle cores at 900-1500 MHz of their 3000, 11 ms of processor time a picture, 20-60 % of the pictures
        // two or three vsyncs long, no heat) the cores stay Android's, but Android hears the picture's deadline and how
        // long each took (the performance hint, as with "Performance cores"): it may then raise the clock it chose
        const int tid = re4cpu::ThreadId();
        const char *why = "";
        renderHintTarget = renderTargetFor(smoothOn);
        renderHint.Open(&tid, 1, renderHintTarget, &why);
        LOG("cores: the render thread left to Android (Force Performance: Default); performance hint: %s (%.1f ms a "
            "picture)", why, renderHintTarget / 1e6);
      }
    }
    // about once a second: back on the fast cores if Android moved the thread off them, and (1.1.0) on other cores
    // when the maker holds its cores back far below others (re4_cpu_info.h RenderPick)
    static unsigned coreChecks, coreMoves, coreKept;
    // (1.1.1) every picture: back on its cores at once when the system gave it others (KeepOnWantedCores)
    // (1.2.4, GitHub issue 419: a user's POCO X6 Pro with HyperOS took the render thread off core 7 again and again, put
    // back 2288 times in a minute, the pictures stuttered) when the system keeps doing that (FightWatch: 30 times within
    // 10 s) the render thread uses the fast pool from then on (re4_cpu_info.h RenderPick::UsePool)
    static re4cpu::FightWatch coreFights;
    if (fast && re4cpu::KeepOnWantedCores()) {
      coreKept++;
      const double t = std::chrono::duration<double>(now.time_since_epoch()).count();
      if (!re4cpu::TheRenderPick().pool && coreFights.Note(t)) {
        char pool[240];
        const bool moved = re4cpu::RenderPoolNow(pool, sizeof(pool));
        LOG("cores: Android keeps moving the render thread off its cores (%u times within %.0f s): %s %s",
            re4cpu::FightWatch::kFights, re4cpu::FightWatch::kSeconds,
            moved ? "from now on the fast pool," : "nothing to widen:", pool);
      }
    }
    if (fast && ++coreChecks % 30 == 0) {
      const unsigned picks = re4cpu::TheRenderPick().moves;
      const bool moved = re4cpu::KeepOnFastCores();
      const unsigned picked = re4cpu::TheRenderPick().moves;
      if (picked != picks) {
        if (picked <= 20 || picked % 50 == 0)
          LOG("cores: the render thread moved for the clocks %s (%u times so far)", re4cpu::TheRenderPick().last,
              picked);
      } else if (moved && ++coreMoves <= 4) {
        LOG("cores: the render thread put back on its cores (Android had moved it, %u times so far)", coreMoves);
      }
    }
    // (1.1.0) once a minute every core's clock now, the clock it may reach now and its highest: a maker that holds
    // cores back while Android says no heat shows here (the user's Xiaomi, 19.11.2026)
    {
      static double clocksAt = -1.0;
      const double t = std::chrono::duration<double>(now.time_since_epoch()).count();
      if (clocksAt < 0.0)
        clocksAt = t;
      if (t - clocksAt >= 60.0) {
        clocksAt = t;
        char clocks[512], cores[96];
        re4cpu::DescribeAllClocks(re4cpu::GetLayout(), clocks, sizeof(clocks));
        re4cpu::AffinityText(cores, sizeof(cores));
        LOG("cores: %s; the render thread on %s%s, now on core %d (moved for the clocks %u times; put back on its cores "
            "%u times in the last minute)", clocks, cores, re4cpu::TheRenderPick().pool ? " (the fast pool)" : "",
            sched_getcpu(), re4cpu::TheRenderPick().moves, coreKept);
        coreKept = 0;
      }
    }
    gxRunMs += ms;
    // a Run this long is a stall (programs made, textures in), not a GPU too slow: a break as above
    if (ms > 250.0) {
      const double t = std::chrono::duration<double>(now.time_since_epoch()).count();
      autoLevel.Restart(t);
      if (!benchForcing()) {
        std::string why;
        smoothPacer.Break(t, re4gx::AutoLevel::kQuiet, re4gx::SmoothPacer::BreakKind::kStall, &why);
        if (!why.empty() && smoothOn)
          LOG("%s", why.c_str());
      }
    }
    // (1.0.0) 60 FPS once a minute: the seconds with in-between pictures and at an even 30, the switches to 30, and the
    // render thread's core: its highest clock in the minute (a look a second) and the clock it may reach now. A phone
    // that slows down when warm lowers that limit while Android still says no heat (reports/fps-drops-2026-11-18).
    static double minuteAt = -1.0, clockAt = -1.0;
    static unsigned clockMaxKHz = 0;
    if (!smoothOn || benchForcing()) {
      minuteAt = -1.0;  // (a minute anew when 60 FPS is on again)
    } else {
      const double t = std::chrono::duration<double>(now.time_since_epoch()).count();
      if (minuteAt < 0.0) {
        minuteAt = t;
        smoothPacer.TakeMinute();
        clockMaxKHz = 0;
      }
      if (t - clockAt >= 1.0) {
        clockAt = t;
        const int cpu = sched_getcpu();
        if (cpu >= 0)
          clockMaxKHz = std::max(clockMaxKHz, re4cpu::CurrentKHz(cpu));
      }
      if (t - minuteAt >= 60.0) {
        const re4gx::SmoothPacer::Minute m = smoothPacer.TakeMinute();
        if (m.sixty + m.even > 0.0) {
          const int cpu = sched_getcpu();
          const unsigned allowed = cpu >= 0 ? re4cpu::AllowedKHz(cpu) : 0;
          const unsigned top = cpu >= 0 && cpu < re4cpu::Layout::kMax ? re4cpu::GetLayout().maxKHz[cpu] : 0;
          char limit[96];
          if (allowed && top)
            std::snprintf(limit, sizeof(limit), "its limit now %u of %u MHz", allowed / 1000, top / 1000);
          else if (allowed)
            std::snprintf(limit, sizeof(limit), "its limit now %u MHz", allowed / 1000);
          else
            std::snprintf(limit, sizeof(limit), "its limit not readable");
          LOG("60 FPS in the last %.0f s: %.0f s with in-between pictures, %.0f s at an even 30, switches to 30: %u "
              "(step %d of %d now); the render thread's core %d at up to %u MHz, %s",
              t - minuteAt, m.sixty, m.even, m.switches, smoothPacer.Step(), re4gx::SmoothPacer::kSteps, cpu,
              clockMaxKHz / 1000, limit);
        }
        minuteAt = t;
        clockMaxKHz = 0;
      }
    }
    gxRunMax = std::max(gxRunMax, ms);
    gxRunCount++;
    // the title runs 60 chunks a second, so no refresh comes without one: the programs ahead after it
    if (ms + 1.0 < kPrewarmMenuMs && gameMenuNow()) gx->Prewarm(kPrewarmMenuMs - ms);
    const long long cpuNs = re4cpu::ThreadNs() - cpuNow;
    gxRunCpuNs += cpuNs;
    // 1.1.6 (a user's Poco F5, 1.1.5: drops in fights; the summary every 300 chunks showed runs of 30 to 40 ms between
    // 6 ms ones, no new programs): a Run over 25 ms while playing gets a line of its own with what was in it
    if (ms > 25.0 && ms <= 250.0 && !gameMenuNow() && !benchForcing() && !chunkStill)
      longRunLine(ms, cpuNs, statsBefore, gx->Stats());
    if (cpuNow)  // (0: no thread clock on this device, no waiting known)
      gxRunWaitMs += std::max(0.0, ms - cpuNs / 1e6);
    gxRunOnKind[re4cpu::GetLayout().Kind(sched_getcpu())]++;
    if (bench.measuring) {
      bench.runMs += ms;
      bench.runCount++;
    }
    levelBenchTick(now, !between, between ? 0u : chunkCpuUs);
    // the FPS display's level: the one the renderer really draws at (the benchmark's or Dynamic's steps, a new renderer)
    infoScale = gx->Halves();
    // Dynamic: another level from the next chunk on (not while an R3 series or the hit pictures are
    // recorded, the app's menu is open or the GPU measurement runs; never while the benchmark runs: it would set
    // its own level over the benchmark's)
    if (autoLevelOn && !between && !benchForcing()) {
      const auto &st = gx->Stats();
      std::string why, status;
      re4gx::AutoLevel::Sample sample;
      sample.t = std::chrono::duration<double>(now.time_since_epoch()).count();
      sample.behindSum = st.behindSum;
      sample.behindChecks = st.behindChecks;
      sample.dropped = gxBetweenDropped;  // (counts only while 60 FPS is on; never falls back)
      sample.waitMs = gxRunWaitMs;
      sample.gpuUs = st.gpuMicros;  // (0.99.14) the GPU's time a picture: Vulkan's timestamps, GL's timer queries
      sample.gpuPictures = st.gpuTimed;
      sample.loadUs = st.loadUs;    // HD textures, shaders and pipelines made on this thread
      sample.pauses = smoothPacer.Offs();
      // (60 FPS given up for this renderer, smoothTooSlow: judged as 30 a second, as it then runs)
      sample.sixty = optSmooth.load() != 0 && !smoothTooSlow && !smoothScreenOff;
      // 60 FPS making in-between pictures now: a step up by them, not the fences
      sample.smooth = sample.sixty && !smoothPacer.Off();
      // a game menu (no in-between pictures by design), the game's own 60 a second (movies, the title)
      sample.calm = chunkStill || stream60 || gameMenuNow();
      sample.room = static_cast<int>(frame.room);
      const int level = autoLevel.Chunk(sample,
                                        !corePaused.load() && !gxDumpSeriesLeft && !gxHitShotsLeft && !bench.measuring &&
                                            !benchForcing(),
                                        &why, &status);
      // (each with the device's heat, ThermalWatch: whether a step down came with heat)
      if (!status.empty())
        LOG("%s%s", status.c_str(), heatText().c_str());  // why it stays below the top, or late not by the GPU (10 s)
      if (level != gx->Halves()) {
        LOG("%s%s", why.c_str(), heatText().c_str());
        // no in-between picture across the change (a chunk taken ahead, skipNext, is not run yet:
        // it stays and is drawn at the next refresh; the core sends only what changed)
        if (smoothPrev) {
          api.gxRelease(smoothPrev);
          smoothPrev = nullptr;
        }
        gx->RescaleHalves(level);
        infoScale = level;
      }
    }
    if ((++gxChunks % 300) == 1) {
      const auto &s = gx->Stats();
      const double seconds = std::chrono::duration<double>(now - gxSince).count();
      LOG("GX: %u chunks, %u draws (%u per chunk), run %.1f ms (max %.1f), shown %.1f/s, %u programs, %u textures, "
          "%u copies, %u held pictures, %u missing, %u shader errors, %u inexact dst alpha, %u programs from the cache, "
          "%u ahead of their first draw, %u kept, %u deleted unused, base vertex %s, %u autofocus passes, %u EFB "
          "restores (MSAA on the tiles), %u skipped",
          s.chunks, s.draws, gxRunCount ? (s.draws - gxDraws) / gxRunCount : 0, gxRunCount ? gxRunMs / gxRunCount : 0.0,
          gxRunMax, seconds > 0 ? gxFrames / seconds : 0.0, s.programs, s.textures, s.textureCopies, s.heldCopies,
          s.missingTextures, s.shaderErrors, s.dstAlphaApprox, s.programsLoaded, s.programsAhead,
          s.programsLive, s.programsDeleted,
          gx->BaseVertex() ? "yes" : "no",
          s.autofocus, s.efbRestores, s.skippedChunks);
      // the GL work per chunk since the last line, and the GPU time when the driver measures it
      if (gxRunCount) {
        const double n = gxRunCount;
        const unsigned timed = s.gpuTimed - gxWork.gpuTimed;
        char gpu[32] = "not measured";
        if (timed)
          std::snprintf(gpu, sizeof(gpu), "%.1f ms", (s.gpuMicros - gxWork.gpuMicros) / 1000.0 / timed);
        LOG("GX work per chunk: %.0f uniform uploads (%.0f KB, %.0f the same not sent), %.0f program switches, %.0f texture binds, "
            "%.0f state changes, %u stream waits, %u stream switches (%u inside a chunk), %u vertex ring waits, GPU %s",
            (s.uniformUploads - gxWork.uniformUploads) / n, (s.uniformBytes - gxWork.uniformBytes) / n / 1024.0,
            (s.uniformSame - gxWork.uniformSame) / n,
            (s.programSwitches - gxWork.programSwitches) / n, (s.textureBinds - gxWork.textureBinds) / n,
            (s.stateChanges - gxWork.stateChanges) / n, s.streamWaits - gxWork.streamWaits,
            s.streamSwitches - gxWork.streamSwitches, s.streamSplits - gxWork.streamSplits,
            s.ringWaits - gxWork.ringWaits, gpu);
        // the render thread's processor time in Run: about the run time when the thread computes
        // (driver calls), less when it waits for the GPU; and the kind of core it got
        const int cpu = sched_getcpu();
        const unsigned khz = cpu >= 0 ? re4cpu::CurrentKHz(cpu) : 0;
        LOG("GX render thread: %.1f ms of processor time per chunk of %.1f ms run, on fast/middle/slow cores "
            "%.0f/%.0f/%.0f %%, now on core %d at %u MHz",
            gxRunCpuNs / 1e6 / n, gxRunMs / n, gxRunOnKind[2] * 100.0 / n, gxRunOnKind[1] * 100.0 / n,
            gxRunOnKind[0] * 100.0 / n, cpu, khz / 1000);
        // where the run time went (GxStats::splitNs): the driver's calls first, the renderer's own work after
        // (per real chunk; the in-between pictures' Runs of 60 FPS are in it as well)
        using re4gx::GxStats;
        double split[GxStats::kSplitKinds];
        for (int k = 0; k < GxStats::kSplitKinds; k++)
          split[k] = (s.splitNs[k] - gxWork.splitNs[k]) / 1e6 / n;
        LOG("GX render thread split per chunk: draw calls %.1f ms, uniform blocks %.1f, binds (programs, textures, "
            "vertex setup) %.1f, render state %.1f, vertex buffers %.1f; shader keys and programs %.1f, textures in "
            "(decode, upload) %.1f, BP (EFB copies, clears, effects) %.1f, XF %.1f, the rest %.1f",
            split[GxStats::kSplitDraw], split[GxStats::kSplitUniform], split[GxStats::kSplitBind],
            split[GxStats::kSplitState], split[GxStats::kSplitVertices], split[GxStats::kSplitProgram],
            split[GxStats::kSplitTexture], split[GxStats::kSplitBp], split[GxStats::kSplitXf],
            split[GxStats::kSplitRest]);
        // Vulkan: its waits, submits and presents per picture, the shaders and pipelines it made (vulkan-bauplan E8)
        const std::string vkLine = gx->TimingLine();
        if (!vkLine.empty())
          LOG("%s", vkLine.c_str());
        // merged draw calls (RE4_GX_MERGE=1, an experiment for low-end phones)
        if (gx->Merging())
          LOG("GX merged draw calls per chunk: %.0f GL draw calls for %.0f draws, %.0f of them in %.0f merged calls",
              (s.draws - gxWork.draws - (s.mergeTaken - gxWork.mergeTaken) + (s.mergeBatches - gxWork.mergeBatches)) / n,
              (s.draws - gxWork.draws) / n, (s.mergeTaken - gxWork.mergeTaken) / n,
              (s.mergeBatches - gxWork.mergeBatches) / n);
      }
      // 60 FPS: how far the GPU lags behind (fences after every Run, the in-between ones too); more
      // than 2.5 Runs on average: off for this renderer, the menu's switch stays (a lower
      // resolution helps)
      if (optSmooth.load() && !smoothTooSlow) {
        const unsigned checks = s.behindChecks - gxWork.behindChecks;
        const double behind = checks ? static_cast<double>(s.behindSum - gxWork.behindSum) / checks : 0.0;
        LOG("60 FPS: %u in-between pictures, %u cuts, %u of %u 3D draws matched so far, %u left out (the renderer "
            "behind), %u pauses; the GPU %.1f Runs behind",
            s.interpPictures, s.interpCuts, s.interpMatched, s.interpDraws, gxBetweenDropped, smoothPacer.Offs(), behind);
        // (60fps-plan.md S0) without a counterpart, by kind; found by their object, slots used anew;
        // texture matrices blended / left out at their edge, TEV and light colours blended
        LOG("60 FPS draws without a counterpart: particles %u of %u, figures %u of %u, room %u of %u, 2D %u of %u "
            "(%u moved with the camera); by their object %u (%u new in an old slot, %u particles jumped); texture "
            "matrices %u (%u over the edge), TEV colours %u, light colours %u",
            s.interpKindUnmatched[0], s.interpKind[0], s.interpKindUnmatched[1], s.interpKind[1],
            s.interpKindUnmatched[2], s.interpKind[2], s.interpKindUnmatched[3], s.interpKind[3], s.interpCameraMoved,
            s.interpOwned, s.interpOwnedNew, s.interpOwnedJumps, s.interpTexBlends, s.interpTexWraps,
            s.interpTevBlends, s.interpLightBlends);
        if (behind > 2.5 && !benchForcing()) {
          smoothTooSlow = true;
          LOG("60 FPS: the GPU does not keep up, in-between pictures off until the renderer starts anew");
        }
      }
      gxWork = s;
      gxDraws = s.draws;
      gxRunMs = gxRunMax = 0;
      gxRunCount = gxFrames = 0;
      gxRunCpuNs = 0;
      gxRunOnKind[0] = gxRunOnKind[1] = gxRunOnKind[2] = 0;
      gxSince = now;
    }
  } else {
    // a refresh without a new chunk (the game draws 30 pictures a second): the shader programs
    // this device made before, ahead of their first draw, a few milliseconds' worth at a time
    // (Retroid report 22.10.2026 23:42: chunks of up to 435 ms while r10b's effects made theirs)
    gx->Prewarm(gameMenuNow() ? kPrewarmMenuMs : kPrewarmMs);
    levelBenchTick(now, false);  // the benchmark's clock goes on without a chunk too
  }
  benchTick(now);
  unsigned xw = 0, xh = 0;
  if (!gx->Xfb(&xw, &xh)) return false;
  if (gx->Api() == re4gx::GxApi::kVulkan) {
    gx->SetWindow(vkWindow, width, height);  // (Present clears the screen itself)
  } else {
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, width, height);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
  }
  // the menu's picture format (1: 4:3, 0: 16:9, 2: stretched, 3: 4:3 without the game's
  // letterbox bars while playing, Anbernic RG 477V report 22.10.2026, in an exact 4:3 box since
  // 29.10.2026; 4, the exact box's first own number, is 3; 5: "Native", the screen's own aspect,
  // 07.11.2026), else RE4_GX_ASPECT
  const char *aspect = getenv("RE4_GX_ASPECT");
  const int format = optAspect.load() == 4 ? 3 : optAspect.load();
  // "Native": the screen's aspect decides (re4mm::Native, minimap_view.h); a picture whose 3D the core drew wider
  // (GxRenderer::XfbWide) fills a screen wider than 16:9, any other goes into the 16:9 box
  const bool xfbWide = gx->XfbWide();
  const re4mm::NativeView native = re4mm::Native(width, height, xfbWide);
  const int noBars = format == 3 || (format == 5 && native.mode == -1) ? 1 : 0;
  if (api.setLetterbox && noBars != letterboxSent) {
    api.setLetterbox(noBars);
    letterboxSent = noBars;
  }
  const int aspect3d = format == 5 ? re4mm::NativeAspect3d(width, height) : 0;
  if (api.setViewAspect && aspect3d != viewAspectSent) {
    api.setViewAspect(aspect3d);
    viewAspectSent = aspect3d;
    if (format == 5)
      LOG("picture format Native: screen %dx%d (%.3f:1), %s", width, height,
          height ? static_cast<double>(width) / height : 0.0,
          native.mode == 1    ? "the 3D wider while playing, menus in the 16:9 box"
          : native.mode == -1 ? "no letterbox while playing, more rows above and below"
                              : "as 16:9");
  }
  // the game's life gauge in the bottom right corner of the shown part (patch 0215; the map in the bottom left
  // corner, minimapDraw): its rows and how the screen shows them, for every format
  {
    const re4mm::HudLayout hud =
        re4mm::Hud(format < 0 && aspect && std::string(aspect) == "4:3" ? 1 : format, width, height, native);
    if (api.setHudLayout && (hud.top != hudSent.top || hud.bottom != hudSent.bottom ||
                             hud.stretch != hudSent.stretch || hud.flags != hudSent.flags)) {
      api.setHudLayout(hud.top | hud.bottom << 16, hud.stretch, hud.flags);
      hudSent = hud;
      LOG("life gauge: bottom right corner of the rows %d..%d, %.4f wider across%s", hud.top, hud.bottom,
          hud.stretch / 10000.0, hud.flags & 1 ? ", drawn narrower" : "");
    }
  }
  // the rows shown: in the 16:9 formats (0, 2) the crop below leaves the game's letterbox bars out,
  // and texture copies repeat the shown edge rows instead of reading the bars (GxRenderer::SetShownRows)
  const bool crop = !(format == 3 || format == 1 || (format < 0 && aspect && std::string(aspect) == "4:3"));
  if (format == 5)
    gx->SetShownRows(native.top, native.top + native.rows);
  else
    gx->SetShownRows(crop ? 56 : 0, crop ? 392 : 1 << 16);
  // (1.3.3, the project owner's choice of 13.12.2026) "Side edges: Mirrored": with "Native" the strips beside the 16:9
  // box (a menu screen, a radio call, a movie, the scope on a screen wider than 16:9) from the picture's own edge,
  // mirrored, soft, darker outwards; a picture over the whole screen has none (GxRenderer::SetSideEdges). Black in every
  // other format, as before
  gx->SetSideEdges(format == 5 && optSideEdges.load() != 0);
  // the game computes its 3D for 4:3 (camera.cpp) into 512 x 448 pixels that a television showed
  // as 10:7; in the exact 4:3 box of "4:3" the 3D is right. From 0.95 to 0.99.9 the flat draws were
  // drawn 15/14 wider there (GxRenderer::SetWiden) to keep the television's shape; but the boxes,
  // frames and gauges of the game's id system are drawn in front of the camera with its projection
  // and stayed narrower, so the texts in them reached over their left edges (user reports 08.11. and
  // 11.11.2026: the files' list, the merchant's descriptions). Since 0.99.10 every draw keeps the
  // picture's own shape in that box: the texts sit in their boxes, nothing reaches past the box's
  // sides; "4:3 (GC)" shows the television's shape
  gx->SetWiden(1.0f);
  // the minimap: the Vulkan renderer draws it over the picture in Present (GLES: minimapDraw after it)
  const int mapFormat = format < 0 && aspect && std::string(aspect) == "4:3" ? 1 : format;
  if (gx->Api() == re4gx::GxApi::kVulkan) {
    re4gx::GxOverlay map;
    if (!minimapBuild(mapFormat, xh, xfbWide, &map))
      map = re4gx::GxOverlay();  // (none this picture)
    gx->SetOverlay(map);
  }
  // (1.2.6) the steady 30 (thirtyMode): a new picture asks for its vsync on the grid; without one Vulkan presents
  // nothing (the screen keeps the last picture; the first on a new swapchain always), OpenGL ES (no game picture for
  // 2.5 vsyncs) swaps it again without a time
  present::thirty.store(!thirtyNow ? 0 : drewNew ? present::kThirtyNew : present::kThirtyAgain);
  if (thirtyNow && !drewNew && gx->Api() == re4gx::GxApi::kVulkan && present::vkOnChain > 0) {
    waitForPicture(1.0);
    return true;
  }
  if (format == 5) {
    // "Native": the shown rows over the box (whole screen, or the 16:9 box for a menu, the scope, a movie)
    const unsigned top = xh * static_cast<unsigned>(native.top) / 448,
                   rows = xh * static_cast<unsigned>(native.rows) / 448;
    gx->Present(native.pic.x, native.pic.y, native.pic.w, native.pic.h, top, rows);
    notePicture(native.pic.x, native.pic.y, native.pic.w, native.pic.h, xh ? float(top) / float(xh) : 0.f,
                xh ? float(rows) / float(xh) : 1.f);
  } else if (format == 3) {
    // 4:3 without the bars: the picture's lines fill the height of an exact 4:3 box (wish of the
    // project owner, 29.10.2026: no bars, nothing cut off; before, a 10:7 box in the lines' own
    // shape); a 4:3 screen is full. Everything in the picture's shape (0.99.10, see SetWiden above)
    int boxW = width, boxH = static_cast<int>(width * 3.0 / 4.0 + 0.5);
    if (boxH > height) {
      boxH = height;
      boxW = static_cast<int>(height * 4.0 / 3.0 + 0.5);
    }
    gx->Present((width - boxW) / 2, (height - boxH) / 2, boxW, boxH);
    // taps go by the flat layer (the sub screens): its 512 pixels span the box (since 0.99.10)
    notePicture((width - boxW) / 2, (height - boxH) / 2, boxW, boxH, 0.f, 1.f);
  } else if (format == 1 || (format < 0 && aspect && std::string(aspect) == "4:3")) {
    // the whole picture: 640 wide in a 4:3 frame of 480 lines (the XFB holds xh of them)
    int boxW = width, boxH = width * 3 / 4;
    if (boxH > height) {
      boxH = height;
      boxW = height * 4 / 3;
    }
    const int picH = boxH * static_cast<int>(xh) / 480;
    gx->Present((width - boxW) / 2, (height - picH) / 2, boxW, picH);
    notePicture((width - boxW) / 2, (height - picH) / 2, boxW, picH, 0.f, 1.f);
  } else {
    // full screen: the game letterboxes everything (rows 56..391 of its 448,
    // on a 4:3 television exactly 16:9); those rows fill a 16:9 box, or with
    // "Stretched" (2, wish of the project owner, 22.10.2026) the whole screen
    const unsigned top = xh * 56 / 448, rows = xh * 336 / 448;
    int boxW = width, boxH = width * 9 / 16;
    if (format == 2) {
      boxH = height;
    } else if (boxH > height) {
      boxH = height;
      boxW = height * 16 / 9;
    }
    gx->Present((width - boxW) / 2, (height - boxH) / 2, boxW, boxH, top, rows);
    notePicture((width - boxW) / 2, (height - boxH) / 2, boxW, boxH, xh ? float(top) / float(xh) : 0.f,
                xh ? float(rows) / float(xh) : 1.f);
  }
  // the map: "4:3 (GC)" also when RE4_GX_ASPECT asks for 4:3 (as above); the Vulkan renderer drew it in Present
  if (gx->Api() != re4gx::GxApi::kVulkan)
    minimapDraw(mapFormat, xh, xfbWide);
  return true;
}

re4::CoreScene *currentScene() {
  std::lock_guard<std::mutex> lock(sceneLock);
  return scene.get();
}

// A crash (M11, the testers' error log): where it happened into the log and
// into the crash file of the log folder (CoreBridge.setCrashFile), then the
// system's handler as before (its crash report). Signal-safe as far as it
// goes: write() into the file opened in advance; the log call and dladdr are
// what crash handlers of Android apps commonly use.
int crashFd = -1;
struct sigaction oldActions[NSIG];
const int kCrashSignals[] = {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGABRT};

void crashLine(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void crashLine(const char *fmt, ...) {
  char line[320];
  va_list ap;
  va_start(ap, fmt);
  const int n = std::vsnprintf(line, sizeof(line) - 1, fmt, ap);
  va_end(ap);
  __android_log_print(ANDROID_LOG_ERROR, "RE4Crash", "%s", line);
  if (crashFd >= 0 && n > 0) {
    line[std::min<int>(n, sizeof(line) - 2)] = '\n';
    (void)!write(crashFd, line, static_cast<size_t>(std::min<int>(n, sizeof(line) - 2) + 1));
  }
}

void crashWhere(const char *what, uintptr_t address) {
  Dl_info info{};
  if (address && dladdr(reinterpret_cast<void *>(address), &info) && info.dli_fname) {
    const char *file = std::strrchr(info.dli_fname, '/');
    crashLine("  %s 0x%08lx  %s+0x%lx  %s", what, static_cast<unsigned long>(address), file ? file + 1 : info.dli_fname,
              static_cast<unsigned long>(address - reinterpret_cast<uintptr_t>(info.dli_fbase)),
              info.dli_sname ? info.dli_sname : "");
  } else {
    crashLine("  %s 0x%08lx", what, static_cast<unsigned long>(address));
  }
}

// pc, lr and the words on the stack that point into a library (a guess at
// the return addresses), from a signal's context
void crashContext(void *context) {
#if defined(__arm__) || defined(__aarch64__)
  const auto *uc = static_cast<const ucontext_t *>(context);
#if defined(__arm__)
  const uintptr_t pc = uc->uc_mcontext.arm_pc, lr = uc->uc_mcontext.arm_lr, sp = uc->uc_mcontext.arm_sp;
#else
  // 64 bit (milestone 12): x30 is the link register
  const uintptr_t pc = uc->uc_mcontext.pc, lr = uc->uc_mcontext.regs[30], sp = uc->uc_mcontext.sp;
#endif
  crashWhere("pc", pc);
  crashWhere("lr", lr);
  // the words above sp as far as they can be read: the game's stacks end at their mapping, and on
  // 64 bit nothing readable follows (a read past the end crashed the handler itself, 18.10.2026);
  // process_vm_readv stops at the first chunk it cannot read instead of faulting
  static uintptr_t word[512];
  struct iovec local {word, sizeof(word)};
  struct iovec remote[16];
  for (int c = 0; c < 16; c++) {
    remote[c].iov_base = reinterpret_cast<void *>(sp + c * sizeof(word) / 16);
    remote[c].iov_len = sizeof(word) / 16;
  }
  const ssize_t got = process_vm_readv(getpid(), &local, 1, remote, 16, 0);
  const int words = got > 0 ? static_cast<int>(got / sizeof(uintptr_t)) : 0;
  int found = 0;
  for (int i = 0; i < words && found < 24; i++) {
    Dl_info d{};
    if (word[i] > 0x10000 && dladdr(reinterpret_cast<void *>(word[i]), &d) && d.dli_fname &&
        std::strstr(d.dli_fname, ".so")) {
      char what[24];
      std::snprintf(what, sizeof(what), "sp+%03x", static_cast<unsigned>(i * sizeof(uintptr_t)));
      crashWhere(what, word[i]);
      found++;
    }
  }
#else
  (void)context;
#endif
}

void onCrash(int sig, siginfo_t *info, void *context) {
  static volatile sig_atomic_t inside = 0;
  if (!inside) {
    inside = 1;
    crashLine("crash: signal %d (%s), fault address %p, thread %d", sig, strsignal(sig), info ? info->si_addr : nullptr,
              static_cast<int>(gettid()));
    crashContext(context);
    if (crashFd >= 0) fsync(crashFd);
  }
  // the handler before (the system's crash report), with the signal again
  for (std::size_t i = 0; i < sizeof(kCrashSignals) / sizeof(kCrashSignals[0]); i++)
    sigaction(kCrashSignals[i], &oldActions[kCrashSignals[i]], nullptr);
  if (sig == SIGABRT) raise(sig);
}

// The game stands without a pause (CoreBridge.reportHang): the game thread
// says where it is (SIGUSR2 to that thread), the game runs on.
void onHangSample(int, siginfo_t *, void *context) {
  crashLine("hang: the game thread (%d) is at", static_cast<int>(gettid()));
  crashContext(context);
}

// The table's calls to the core process (runtime/re4_core_client.h); it starts with the first
// re4ipc_reserve (CoreBridge.start). Its program lies in this library's folder: the libraries
// are extracted at installation (build.gradle useLegacyPackaging, decision of the project owner,
// 20.10.2026); Android runs programs only from there.
void useCoreProcess(const std::string &why) {
  coreProcessWhy = why;
  re4ipc::Spawn spawn;
  Dl_info info{};
  const std::string lib =
      dladdr(reinterpret_cast<void *>(&useCoreProcess), &info) && info.dli_fname ? info.dli_fname : "";
  const auto slash = lib.rfind('/');
  spawn.libraryDir = slash == std::string::npos ? std::string() : lib.substr(0, slash);
  spawn.program = spawn.libraryDir + "/libre4_coreproc.so";
  // its name in the process list: this process's (the package) with ":core"
  if (FILE *f = std::fopen("/proc/self/cmdline", "re")) {
    char name[160] = "";
    if (std::fgets(name, sizeof(name), f) && name[0]) spawn.name = std::string(name) + ":core";
    std::fclose(f);
  }
  re4ipc::configure(spawn);
  if (crashFd >= 0) re4ipc::setCrashFd(crashFd);
  // the core process writes the core's log file (RE4_LOG_FILE from this process's environment)
  if (api.logFile) {
    api.logFile(nullptr);
    api.logFile = nullptr;
  }
  re4gx::SetLogCopy(nullptr);
  api.error.clear();
  if (lib.find("!/") != std::string::npos) {
    api.error = "the core process needs the app's libraries extracted (this APK keeps them packed)";
  }
  api.mem1Init = re4ipc_mem1_init;
  api.reserve = re4ipc_reserve;
  api.start = re4ipc_start;
  api.state = re4ipc_state;
  api.message = re4ipc_message;
  api.pad = re4ipc_pad;
  api.rumble = re4ipc_rumble;
  api.qteButtons = re4ipc_qte_buttons;
  api.audio = re4ipc_audio;
  api.audio4 = re4ipc_audio4;
  api.audioSurround = re4ipc_audio_surround;
  api.audioStats = re4ipc_audio_stats;
  api.acquire = re4ipc_acquire;
  api.release = re4ipc_release;
  api.logTail = re4ipc_log_tail;
  api.gxAcquire = re4ipc_gx_acquire;
  api.gxRelease = re4ipc_gx_release;
  api.gxDetach = re4ipc_gx_detach;
  api.vsync = re4ipc_vsync;
  api.pause = re4ipc_pause;
  api.debugMenu = re4ipc_debug_menu;
  api.setDof = re4ipc_set_dof;
  api.gyro = re4ipc_gyro;
  api.depth = re4ipc_gx_depth;
  api.setLetterbox = re4ipc_set_letterbox;
  api.setFastCores = re4ipc_set_fast_cores;
  api.setPotato = re4ipc_set_potato;
  api.setAim = re4ipc_set_aim;
  api.setSoundVolume = re4ipc_set_sound_volume;
  api.restartGame = re4ipc_restart_game;
  api.discProblem = re4ipc_disc_problem;
  api.setCheats = re4ipc_set_cheats;
  api.cheatAction = re4ipc_cheat_action;
  api.roomOutline = re4ipc_room_outline;
  api.roomPickups = re4ipc_room_pickups;
  api.setLaserColour = re4ipc_set_laser_colour;
  api.setViewDistance = re4ipc_set_view_distance;
  api.setCpuSkip = re4ipc_set_cpu_skip;
  api.setViewAspect = re4ipc_set_view_aspect;
  api.setHudLayout = re4ipc_set_hud_layout;
  api.touch = re4ipc_touch;
  api.aimTurn = re4ipc_aim_turn;
  api.bodyTurn = re4ipc_body_turn;
  api.moveAim = re4ipc_move_aim;
  api.zoom = re4ipc_zoom;
  api.setEnemyRandom = re4ipc_set_enemy_random;
  api.setMoreEnemies = re4ipc_set_more_enemies;
  api.setGentleQte = re4ipc_set_gentle_qte;
  api.setLeonJacket = re4ipc_set_leon_jacket;
  api.setNeckBreak = re4ipc_set_neck_break;
  api.setRecordingMode = re4ipc_set_recording_mode;
  api.mouseMenu = re4ipc_mouse_menu;
  api.quickReload = re4ipc_quick_reload;
  api.quickWeapon = re4ipc_quick_weapon;
  api.achievements = re4ipc_achievements;
  api.photoMode = re4ipc_photo_mode;
  api.photoInput = re4ipc_photo_input;
  api.rtShadows = re4ipc_rt_shadows;
  api.swipe = re4ipc_swipe;
  api.slash = re4ipc_slash;
  api.instant = re4ipc_instant;
  api.cardList = re4ipc_card_list;
  api.cardFree = re4ipc_card_free_blocks;
  api.cardName = re4ipc_card_file_name;
  api.cardExport = re4ipc_card_export;
  api.cardImport = re4ipc_card_import;
  api.frameCount = re4ipc_frame_count;
  api.gameThread = re4ipc_game_thread;
  api.freeAt = re4ipc_free_at;
  char note[512];
  snprintf(note, sizeof(note), "core: in a process of its own (%s): %s\n", why.c_str(), spawn.program.c_str());
  gAddressMap += note;
  LOG("%s", note);
}

void installCrashHandler() {
  struct sigaction action {};
  action.sa_sigaction = onCrash;
  action.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigemptyset(&action.sa_mask);
  for (int sig : kCrashSignals) sigaction(sig, &action, &oldActions[sig]);
  struct sigaction sample {};
  sample.sa_sigaction = onHangSample;
  sample.sa_flags = SA_SIGINFO | SA_RESTART;
  sigemptyset(&sample.sa_mask);
  sigaction(SIGUSR2, &sample, nullptr);
}

}  // namespace

// The mappings below 4 GB when the core loaded
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_addressMap(JNIEnv *env, jclass) {
  std::string map = gAddressMap;
  if (!coreProcessWhy.empty()) map += "core process: " + re4ipc::describe() + "\n" + re4ipc::addressMap();
  return env->NewStringUTF(map.c_str());
}

// The core in a process of its own: why and how it is ("" when the core runs in this process).
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_coreProcess(JNIEnv *env, jclass) {
  std::string text;
  if (!coreProcessWhy.empty()) {
    const std::string state = re4ipc::describe();
    text = coreProcessWhy + (state.empty() ? std::string("; not started yet") : "; " + state);
  }
  return env->NewStringUTF(text.c_str());
}

// Why the core process ended while the app runs ("" while it runs, or the core runs in this process).
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_coreProblem(JNIEnv *env, jclass) {
  return env->NewStringUTF(coreProcessWhy.empty() ? "" : re4ipc::ended().c_str());
}

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *) {
  JNIEnv *env = nullptr;
  if (vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) != JNI_OK) env = nullptr;
  loadCore(env);
  installCrashHandler();
  return JNI_VERSION_1_6;
}

// Starts the game once per process (the core cannot be restarted). Returns ""
// when it runs, else the reason.
extern "C" JNIEXPORT jstring JNICALL
Java_com_ast_re4decomp_CoreBridge_start(JNIEnv *env, jclass, jstring gameRoot, jstring settings) {
  const auto root = text(env, gameRoot);
  // the core's test switches: environment variables read when the game uses them
  if (api.state && api.state() == RE4_CORE_IDLE) {
    // defaults of the app: no debug displays of the debug build (RE4_DEBUG_HUD=1 shows them);
    // "New Game" starts the game without the debug build's start menu (room selection,
    // patch 0043; wish of the project owner, 17.10.2026: rooms are chosen in the debug
    // menu, SELECT held). RE4_ROOM_MENU=1 shows it (test-core-app.ps1 -StartRoom).
    setenv("RE4_DEBUG_HUD", "0", 0);
    setenv("RE4_ROOM_MENU", "0", 0);
    std::string list = text(env, settings);
    std::size_t pos = 0;
    while (pos < list.size()) {
      auto end = list.find(';', pos);
      if (end == std::string::npos) end = list.size();
      const auto item = list.substr(pos, end - pos);
      const auto eq = item.find('=');
      if (eq != std::string::npos && eq > 0 && item.compare(0, 4, "RE4_") == 0) {
        setenv(item.substr(0, eq).c_str(), item.substr(eq + 1).c_str(), 1);
        LOG("setting %s", item.c_str());
      }
      pos = end + 1;
    }
    // the core in a process of its own also with MEM1 free (tests; test-core-app.ps1 -CoreProcess)
    const char *own = getenv("RE4_CORE_PROCESS");
    if (own && std::string(own) == "1" && coreProcessWhy.empty()) {
      useCoreProcess("RE4_CORE_PROCESS=1");
    }
  }
  {
    std::lock_guard<std::mutex> lock(sceneLock);
    if (!scene) scene = std::make_unique<re4::CoreScene>(root);
  }
  std::string problem = api.error;
  if (problem.empty() && api.state() == RE4_CORE_IDLE) {
    // the disc folders of the import: <root>/disc1, <root>/disc2
    if (!api.reserve(root.c_str(), "") || !api.start()) problem = api.message();
  }
  if (problem.empty() && api.state() == RE4_CORE_FAILED) problem = api.message();
  return env->NewStringUTF(problem.c_str());
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_pad(
    JNIEnv *, jclass, jint buttons, jint stickX, jint stickY, jint substickX, jint substickY,
    jint triggerL, jint triggerR) {
  if (!api.pad) return;
  auto clampS = [](jint v) { return static_cast<std::int8_t>(v < -127 ? -127 : v > 127 ? 127 : v); };
  auto clampU = [](jint v) { return static_cast<std::uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); };
  Re4CorePad pad{static_cast<std::uint16_t>(buttons), clampS(stickX), clampS(stickY),
                 clampS(substickX), clampS(substickY), clampU(triggerL), clampU(triggerR)};
  if (levelBench.active) pad = Re4CorePad{};  // the benchmark: no player's input (Leon just stands)
  api.pad(&pad);
}

// A tap at (x, y) pixels of the surface (CoreActivity.watchTap): as a place in the game's picture
// (0..1 across its width and down its 448 rows) to the core, which uses it in the sub screens.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_tap(JNIEnv *, jclass, jfloat x, jfloat y) {
  const int w = picW.load(), h = picH.load();
  if (!api.touch || w <= 0 || h <= 0) return;
  const float u = (x - static_cast<float>(picX.load())) / static_cast<float>(w);
  const float inBox = (y - static_cast<float>(picY.load())) / static_cast<float>(h);
  if (u < 0.f || u > 1.f || inBox < 0.f || inBox > 1.f) return;
  // (u + 2: the sub screens only; the quick-time prompts had the finger at its touch down, touchDown)
  api.touch(u + 2.f, picTop.load() + inBox * picRows.load());
}

// Android's thermal status (-1 unknown) and headroom (NaN unknown) from ThermalWatch (0.99.15): for Dynamic's lines
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setThermal(JNIEnv *, jclass, jint status,
                                                                             jfloat headroom) {
  thermalStatus.store(status);
  thermalHeadroom.store(headroom == headroom && headroom >= 0.f ? static_cast<int>(headroom * 100.f + 0.5f) : -1);
}

// The finger beside the touch controls as it moves (CoreActivity.watchTap, 1.1.2: dragging an item of the attache case):
// phase 0 down, 1 moved, 2 lifted, 3 cancelled, as u + 4 + 2 * phase (10 for a cancel) to the core's touch, which an older
// core ignores (runtime/menu_touch.cpp re4_core_touch); the place clamped to the game's picture
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_drag(JNIEnv *, jclass, jint phase, jfloat x,
                                                                       jfloat y) {
  const int w = picW.load(), h = picH.load();
  if (!api.touch || w <= 0 || h <= 0 || phase < 0 || phase > 3) return;
  float u = (x - static_cast<float>(picX.load())) / static_cast<float>(w);
  float inBox = (y - static_cast<float>(picY.load())) / static_cast<float>(h);
  u = u < 0.f ? 0.f : u > 0.999f ? 0.999f : u;
  inBox = inBox < 0.f ? 0.f : inBox > 1.f ? 1.f : inBox;
  api.touch(phase == 3 ? 10.f : u + 4.f + 2.f * static_cast<float>(phase), picTop.load() + inBox * picRows.load());
}

// A finger touching down beside the touch controls (CoreActivity.watchTap, 0.99.15): a quick-time prompt's press at
// once, also a second finger and outside the picture's box (runtime/menu_touch.cpp re4_core_touch, u -2)
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_touchDown(JNIEnv *, jclass) {
  if (api.touch) api.touch(-2.f, -2.f);
}

// A swipe across the picture (CoreActivity.watchTap): 1 to the left (the next tab of a sub
// screen), -1 to the right.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_swipe(JNIEnv *, jclass, jint dir) {
  if (api.swipe) api.swipe(dir > 0 ? 1 : -1);
}

// A swipe while playing (CoreActivity.watchTap, the menu's switch "Knife by Swipe"): the knife
// draws and slashes, tilt 1 straight up .. -1 straight down (runtime/knife_swipe.cpp).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_slash(JNIEnv *, jclass, jfloat tilt) {
  if (!api.slash || !(tilt == tilt)) return;
  api.slash(tilt < -1.f ? -1.f : tilt > 1.f ? 1.f : tilt);
}

// The game's rumble motor (re4_core_rumble) for the vibrator (CoreActivity).
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_rumble(JNIEnv *, jclass) {
  return api.rumble ? static_cast<jint>(api.rumble()) : 0;
}

// (1.2.5) The GameCube buttons of the quick-time prompt shown now (re4_core_qte_buttons), 0 for none: CoreActivity
// asks while the rumble word's bit 5 says a prompt shows, for the button mapping (CoreInput.setQtePrompt).
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_qtePrompt(JNIEnv *, jclass) {
  return api.qteButtons ? static_cast<jint>(api.qteButtons()) : 0;
}

// The game's sound for the app's audio thread (CoreAudio): `frames` stereo
// frames at 32 kHz into `pcm`; the frames that came from the game.
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_audio(JNIEnv *env, jclass,
                                                                          jshortArray pcm, jint frames) {
  const jsize length = env->GetArrayLength(pcm);
  if (frames <= 0 || frames * 2 > length) return 0;
  auto *out = static_cast<jshort *>(env->GetPrimitiveArrayCritical(pcm, nullptr));
  if (!out) return 0;
  int got = 0;
  if (api.audio) {
    got = api.audio(reinterpret_cast<int16_t *>(out), frames);
  } else {
    std::fill(out, out + frames * 2, 0);
  }
  env->ReleasePrimitiveArrayCritical(pcm, out, 0);
  return got;
}

// The same sound as four channels (front left, front right, rear left, rear right): the game's
// own rear in its Dolby Pro Logic II mode (CoreAudio, for Android's spatializer). A core without
// it gives the stereo with a silent rear.
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_audio4(JNIEnv *env, jclass,
                                                                           jshortArray pcm, jint frames) {
  const jsize length = env->GetArrayLength(pcm);
  if (frames <= 0 || frames * 4 > length) return 0;
  auto *out = static_cast<jshort *>(env->GetPrimitiveArrayCritical(pcm, nullptr));
  if (!out) return 0;
  int got = 0;
  if (api.audio4) {
    got = api.audio4(reinterpret_cast<int16_t *>(out), frames);
  } else if (api.audio) {
    // stereo into the front, the rear silent (spread from the end so nothing is overwritten)
    got = api.audio(reinterpret_cast<int16_t *>(out), frames);
    for (int i = frames - 1; i >= 0; i--) {
      out[i * 4 + 1] = out[i * 2 + 1];
      out[i * 4] = out[i * 2];
      out[i * 4 + 2] = out[i * 4 + 3] = 0;
    }
  } else {
    std::fill(out, out + frames * 4, 0);
  }
  env->ReleasePrimitiveArrayCritical(pcm, out, 0);
  return got;
}

// A line of the sound output (CoreAudio: the AudioTrack ran out) into the core's log file, with the
// game frame: core-log.txt is in every error log, logcat not on every device. The core in a process
// of its own (32 bit fallback) writes its file there: only logcat then.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_audioNote(JNIEnv *env, jclass, jstring line) {
  if (!api.logFileLine || !coreProcessWhy.empty() || !line) return;
  const char *text = env->GetStringUTFChars(line, nullptr);
  if (!text) return;
  char buf[256];
  std::snprintf(buf, sizeof(buf), "%s (game frame %u)", text, api.frameCount ? api.frameCount() : 0u);
  env->ReleaseStringUTFChars(line, text);
  api.logFileLine(buf);
}

// 1 while the game plays in Dolby Pro Logic II (its rear in the four channels).
extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_re4decomp_CoreBridge_audioSurround(JNIEnv *, jclass) {
  return api.audioSurround && api.audioSurround() ? JNI_TRUE : JNI_FALSE;
}

// A vsync of the display (CoreActivity, the Choreographer's frame time in ns of
// System.nanoTime = CLOCK_MONOTONIC): the core's retraces follow the display.
// The app's beat (FramePacing): the picture drawn at every `n`-th vsync (1 at 60 Hz, 2 on a screen that stays at 120
// Hz); the present times of 0.99.13 (present::beforeSwap) keep that grid.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setPictureEvery(JNIEnv *, jclass, jint n) {
  present::every.store(n >= 1 && n <= 8 ? static_cast<int>(n) : 1);
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_vsync(JNIEnv *, jclass, jlong ns) {
  if (api.vsync) api.vsync(static_cast<int64_t>(ns));
  // the display's vsyncs for the pictures' cadence (NotePicture), the 120 Hz rhythm (present::pacer) and the 30 FPS
  // one (pictureHold): the latest and the period, the median of the last intervals (picture_cadence.h VsyncPeriod,
  // 1.0.0; only this thread, the app's beat, calls it)
  static re4gx::VsyncPeriod vsyncPeriod;
  displayVsyncAt.store(ns);
  const long long period = vsyncPeriod.Note(ns);
  if (period > 0)
    displayVsyncPeriod.store(period);
}

// The room the game is in (for the Java room loader), -1 outside a room.
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_wantedRoom(JNIEnv *, jclass) {
  auto *s = currentScene();
  return s ? s->wantedRoom() : -1;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_roomPrepared(
    JNIEnv *env, jclass, jint room, jstring decodedPath, jstring error) {
  if (auto *s = currentScene())
    s->roomPrepared(static_cast<std::uint16_t>(room), text(env, decodedPath), text(env, error));
}

extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_status(JNIEnv *env, jclass) {
  std::string result;
  if (!api.error.empty()) {
    result = api.error;
  } else {
    static const char *states[] = {"not started", "running", "ended", "failed"};
    const int st = api.state();
    result = std::string("core ") + (st >= 0 && st <= 3 ? states[st] : "?") + ": " + api.message();
    if (auto *s = currentScene()) result += "\n" + s->status();
    if (api.audioStats) {
      unsigned a[5] = {};
      api.audioStats(a);
      char line[160];
      std::snprintf(line, sizeof(line), "\nsound: %u blocks, %u ms waiting, %u lost, %u ran dry, %u skips",
                    a[0], a[1] / 32, a[2], a[3], a[4]);
      result += line;
    }
    char tail[2048];
    api.logTail(tail, sizeof(tail));
    // the last few log lines
    std::string lines(tail);
    std::size_t pos = lines.size();
    for (int n = 0; n < 7 && pos > 0; ++n) {
      const auto nl = lines.rfind('\n', pos - 1);
      pos = nl == std::string::npos ? 0 : nl;
    }
    result += "\n" + lines.substr(pos == 0 ? 0 : pos + 1);
  }
  return env->NewStringUTF(result.c_str());
}

// One GX dump of the next picture (diagnosis, see drawGx); `folder` is used
// when no test switch named one.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_gxDump(JNIEnv *env, jclass, jstring folder) {
  std::lock_guard<std::mutex> lock(gxDumpLock);
  gxDumpAskedDir = text(env, folder);
  gxDumpAsked++;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_surfaceCreated(JNIEnv *, jclass) {
  glContextLive = true;
  if (auto *s = currentScene()) s->contextCreated();
  lastDraw = {};
  letterboxSent = -1;
  viewAspectSent = -1;
  hudSent = {-1, -1, -1, -1};
  fastSent = -1;
  potatoSent = -1;
  viewDistanceSent = -1;
  cpuSkipSent = -1;
  aimSent = -1;
  soundSent = -1;
  // a new GL context: the renderer's objects are gone; the core starts over
  // (full state, every texture again) once chunks are taken again
  gx.reset();
  smoothDrop();
  if (api.gxDetach) api.gxDetach();
}

// The Vulkan surface's window (CoreActivity's VulkanSurface, on its render thread; null when it went): the renderer
// presents to it. The renderer and its textures stay while the window is away (no new start of the core).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_vkWindow(JNIEnv *env, jclass, jobject surface) {
#ifdef __ANDROID__
  ANativeWindow *w = surface ? ANativeWindow_fromSurface(env, surface) : nullptr;
#else
  void *w = nullptr;  // (the host's link check: no windows)
  (void)env;
  (void)surface;
#endif
  if (gx && gx->Api() == re4gx::GxApi::kVulkan)
    gx->SetWindow(w, width, height);  // (it holds a reference of its own)
#ifdef __ANDROID__
  if (vkWindow)
    ANativeWindow_release(static_cast<ANativeWindow *>(vkWindow));
#endif
  vkWindow = w;
  glContextLive = false;
  LOG("Vulkan surface: %s", w ? "window came" : "window went");
}

// Why the Vulkan renderer could not start ("" when it runs or GLES was chosen); CoreActivity then goes over to GLES.
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_rendererProblem(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(vulkanProblemLock);
  return env->NewStringUTF(vulkanProblem.c_str());
}

// The renderer's API, device and driver ("" before the first one; the report's renderer.txt).
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_rendererInfo(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(vulkanProblemLock);
  return env->NewStringUTF(rendererInfoText.c_str());
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_resize(JNIEnv *, jclass, jint w,
                                                                          jint h) {
  width = w > 0 ? w : 1;
  height = h > 0 ? h : 1;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_draw(JNIEnv *, jclass) {
  auto *s = currentScene();
  if (!s) return;
  if (api.acquire) {
    if (const Re4CoreSnapshot *snapshot = api.acquire()) {
      re4::CopyCoreFrame(*snapshot, frame);
      api.release(snapshot);
    }
  }
  const auto now = std::chrono::steady_clock::now();
  const double seconds = lastDraw.time_since_epoch().count() == 0
                             ? 0.0
                             : std::chrono::duration<double>(now - lastDraw).count();
  lastDraw = now;
  // (1.2.6) OpenGL ES in the steady 30 (the last drawing's, drawGx thirtyMode): no picture again behind the timed new
  // one; wait for the game's next picture first (2.5 vsyncs at most)
  if (!gxVulkan() && present::thirty.load() != 0 && !skipNext)
    waitForPicture(2.5);
  // the vsync this drawing began at (the beat asked for it there; PresentPacer keeps it on the beat's grid)
  const long long began = displayVsyncAt.load();
  if (gxVulkan()) {
    // Vulkan presents itself in drawGx: the drawing's vsync before, its present times in the renderer's hook (1.1.0)
    present::vkBefore(began, optSmooth.load() != 0 && !smoothTooSlow && !smoothScreenOff, gxBetweenDropped);
    static const void *hooked = nullptr;
    static bool told = false;
    if (gx && gx.get() != hooked) {
      hooked = gx.get();  // (each new renderer: the hook again)
      gx->SetPresentHook(present::vkHook, nullptr);
      if (!gx->PresentTimes() && !told && (told = true))
        LOG("screen pacing (Vulkan): present times not there (the driver has no VK_GOOGLE_display_timing): each "
            "picture at the next free vsync");
    }
  }
  if (drawGx()) {
    // OpenGL ES: the swap comes after this (GLSurfaceView); Vulkan presents itself
    if (!gxVulkan())
      present::beforeSwap(began, optSmooth.load() != 0 && !smoothTooSlow && !smoothScreenOff, gxBetweenDropped);
    return;
  }
  if (gxVulkan() && !glContextLive) return;  // the Vulkan surface: no GL context for the bridge
  try {
    s->draw(frame, width, height, seconds);
  } catch (const std::exception &e) {
    LOG("draw: %s", e.what());
  }
}

// --- the app's menu (M11) ----------------------------------------------------

extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_re4decomp_CoreBridge_hasMenu(JNIEnv *, jclass) {
  return api.pause && api.cardList ? JNI_TRUE : JNI_FALSE;
}

// Result, present, canSave, canLoad, room, chapter, playTime, Unix save time (seconds), saving refused here (1).
extern "C" JNIEXPORT jlongArray JNICALL Java_com_ast_re4decomp_CoreBridge_instant(JNIEnv *env, jclass, jint operation) {
  Re4InstantInfo info = {};
  const int result = api.instant ? api.instant(operation, &info) : RE4_INSTANT_UNSUPPORTED;
  const jlong fields[] = {result, info.present, info.canSave, info.canLoad, info.room, info.chapter,
                         info.playTime, info.savedAt, info.reserved};
  jlongArray out = env->NewLongArray(9);
  if (out) env->SetLongArrayRegion(out, 0, 9, fields);
  return out;
}

// The game stops at its next frame (on) or runs on; true when it stands.
extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_re4decomp_CoreBridge_pause(JNIEnv *, jclass, jboolean on,
                                                                             jint waitMs) {
  corePaused = on == JNI_TRUE;
  if (!api.pause) return JNI_FALSE;
  return api.pause(on ? 1 : 0, waitMs) ? JNI_TRUE : JNI_FALSE;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_debugMenu(JNIEnv *, jclass) {
  if (api.debugMenu) api.debugMenu();
}

// The depth of field of the menu (cores since 17.10.2026; older ones keep it on): 0 off, 1 light, 2 strong (since
// 0.98.4: the app's gameplay autofocus blurs more and wider, GxRenderer::SetDofStrong; the core only hears on/off).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setDof(JNIEnv *, jclass, jint level) {
  const int want = level >= 0 && level <= 2 ? static_cast<int>(level) : 1;
  if (optDof.exchange(want) != want) LOG("depth of field: %s", want == 0 ? "off" : want == 1 ? "light" : "strong");
  if (api.setDof) api.setDof(want != 0 ? 1 : 0);
}

// The depth of field's focus (1.1.8, wish of the project owner, 28.11.2026): "Dynamic" (the autofocus, as before) or
// "Static" (everything beyond a fixed distance soft; GxRenderer::SetDofStatic). Only the renderer hears it; the game's
// own depth of field (events, a room's light cut) stays as it is with both.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setDofStatic(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optDofStatic.exchange(want) != want) LOG("depth of field focus: %s", want ? "static" : "dynamic");
}

// "Field of view" (the menu, CONTROLS, PLAYER VIEW; wish of the project owner, 05.11.2026): degrees added to the
// shoulder camera's vertical field of view (patch 0205), sent with the aim settings (bits 24..29).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFov(JNIEnv *, jclass, jint degrees) {
  const int want = std::clamp(static_cast<int>(degrees), -15, 15);
  if (optFov.exchange(want) != want) LOG("field of view: %+d degrees", want);
}

// The menu's "Force Performance" (drawGx tells the core and places the render thread).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFastCores(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optFastCores.exchange(want) != want) LOG("Force Performance: %s", want ? "use performance cores" : "default");
}

// The menu's Potato mode (drawGx tells the core): bit 0 weather effects off, bit 1 special effects off, bits 2..3 particle
// effects (1 less, 2 none), bit 4 shadows and light effects off. (Until 0.99.6 this kept only bits 0 and 1: the menu's
// "Particle effects" and "Shadows & light" of 0.99.3 never reached the core; found 09.11.2026.)
// Bits 5 and 6 are no Potato switches: the real-time shadows (RealtimeShadows.java, CoreBridge.potatoSent),
// kept for the core (re4::PotatoForCore; until 16.11.2026 this cut them off and the core never got them); bit 7 the
// Christmas effects (ChristmasEffects.java).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setPotato(JNIEnv *, jclass, jint mask) {
  const int want = re4::PotatoForCore(static_cast<int>(mask));
  if (optPotato.exchange(want) != want) {
    const int switches = re4::PotatoSwitches(want), shadows = want & re4::kPotatoShadows;
    LOG("Potato mode: %s%s", switches ? PotatoName(switches).c_str() + 2 : "everything drawn",
        !shadows ? "" : (shadows & 0x40) ? " (real-time shadows for the core: characters and objects)"
                                       : " (real-time shadows for the core: characters)");
  }
}

// The menu's "View distance" (PERFORMANCE, Potato mode; drawGx tells the core): 100 Normal, 75 Medium, 50 Short, 35 Very
// short, 150 Far (0.99.18).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setViewDistance(JNIEnv *, jclass, jint percent) {
  const int want = percent < 20 ? 20 : percent > 300 ? 300 : static_cast<int>(percent);
  if (optViewDistance.exchange(want) != want) LOG("view distance: %d %%", want);
}

// The menu's "Invert vertical" and "Aim speed" (drawGx tells the core): stick aiming with touch and controllers.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setAim(JNIEnv *, jclass, jboolean invert, jfloat speed,
                                                                         jboolean autoAim, jboolean alwaysRun) {
  int percent = static_cast<int>(speed * 100.0f + 0.5f);
  if (!(speed == speed) || percent < 50 || percent > 300) percent = 100;
  // bit 1 "Auto aim", bit 2 "Always run" (wish of the project owner, 30.10.2026; runtime/aim_options.cpp)
  const int want = percent << 8 | (invert == JNI_TRUE ? 1 : 0) | (autoAim == JNI_TRUE ? 2 : 0) |
                   (alwaysRun == JNI_TRUE ? 4 : 0);
  if (optAim.exchange(want) != want)
    LOG("aim: stick aiming %s, speed %d %%, auto aim %s, always run %s", invert == JNI_TRUE ? "inverted" : "normal",
        percent, autoAim == JNI_TRUE ? "on" : "off", alwaysRun == JNI_TRUE ? "on" : "off");
}

// The menu's "Vibration" not Off (1.1.0): the game's own vibration switch follows it (drawGx tells the core).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setGameVibration(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optGameVibration.exchange(want) != want) LOG("rumble: the game's vibration switch %s", want ? "on" : "off");
}

// Patch 0188: "reverse" changed in the game's own options since the last call (-1: no; with the core in its own
// process always -1).
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_aimFromGame(JNIEnv *, jclass) {
  return api.aimFromGame ? api.aimFromGame() : -1;
}

// The mouse in the game's title and options menus (1.1.0, runtime/mouse_menu.cpp): the app's pointer, a left click.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_mouseMenu(JNIEnv *, jclass, jfloat u, jfloat v,
                                                                            jboolean click) {
  if (api.mouseMenu) api.mouseMenu(u, v, click == JNI_TRUE ? 1 : 0);
}

// "Reload without aiming" (1.1.0): the keyboard's reload key without the aim (runtime/aim_options.cpp, patch 0241).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_quickReload(JNIEnv *, jclass) {
  if (api.quickReload) api.quickReload();
}

// "Quick weapon switch" (1.1.7, runtime/quick_weapon.cpp): how 0x40000000 | on | grenades << 1 the menu's switches,
// +1 / -1 the next / previous weapon of the case, 101..109 its 1st..9th (the keyboard's 1..9), +2 / -2 the next /
// previous grenade (1.2.8, the grenades and the Mine Thrower)
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_quickWeapon(JNIEnv *, jclass, jint how) {
  if (api.quickWeapon) api.quickWeapon(how, nullptr, 0, nullptr);
}

// The quick weapon switch's state for the app's label (CoreActivity): out[0] the switches done, out[1] the last one's
// place, out[2] the count (| 0x10000: a switch in the grenades' list, 1.2.8); out[3..6] the picture's box on the surface (x, y down, width, height, buffer pixels);
// out[7], out[8] the life gauge's left end and its lowest line on the surface (the label goes to its left on that
// line; -1 when the core does not know it). Returns the last weapon's name, null with a core without it.
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_quickWeaponState(JNIEnv *env, jclass,
                                                                                      jintArray out) {
  if (!api.quickWeapon || !out || env->GetArrayLength(out) < 9) return nullptr;
  char name[48] = {};
  int info[4] = {0, 0, -1, -1};
  const int serial = api.quickWeapon(0, name, sizeof(name), info);
  const int x = picX.load(), y = picY.load(), w = picW.load(), h = picH.load();
  const float top = picTop.load(), rows = picRows.load();
  int gaugeLeft = -1, gaugeBottom = -1;
  if (info[2] >= 0 && info[3] >= 0 && w > 0 && h > 0 && rows > 0.f) {
    gaugeLeft = x + static_cast<int>(static_cast<float>(info[2]) / 10000.f * static_cast<float>(w) + 0.5f);
    gaugeBottom = y + static_cast<int>((static_cast<float>(info[3]) / 4480.f - top) / rows * static_cast<float>(h) + 0.5f);
  }
  const jint state[9] = {serial, info[0], info[1], x, y, w, h, gaugeLeft, gaugeBottom};
  env->SetIntArrayRegion(out, 0, 9, state);
  return env->NewStringUTF(name);
}

// (1.3.0) The game's last picture on the surface (drawGx: left, top, width, height in buffer pixels, y down): where the
// achievements' overlay goes; false before the first picture
extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_re4decomp_CoreBridge_pictureBox(JNIEnv *env, jclass, jintArray out) {
  if (!out || env->GetArrayLength(out) < 4) return JNI_FALSE;
  const jint box[4] = {picX.load(), picY.load(), picW.load(), picH.load()};
  if (box[2] <= 0 || box[3] <= 0) return JNI_FALSE;
  env->SetIntArrayRegion(out, 0, 4, box);
  return JNI_TRUE;
}

// The own achievements (1.3.0, runtime/achievements.cpp, re4_core_achievements): op 0 the state for the overlay (bit 0
// the player plays, bit 1 a cheat blocks, bit 2 the game is marked, bits 8..15 how many wait), 1 the next one to show
// (arg 1: with the game's chime), 3 reset, 4 the file read again; -1 with a core without them
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_achievements(JNIEnv *, jclass, jint op, jint arg) {
  if (!api.achievements || op == 2) return -1;
  return api.achievements(op, arg, nullptr, 0);
}

// The achievements' state for the list page: achievements.json's text with "paused" and "marked"; null with a core
// without them
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_achievementsState(JNIEnv *env, jclass) {
  if (!api.achievements) return nullptr;
  std::vector<char> text(16384, 0);
  const int n = api.achievements(2, 0, text.data(), static_cast<int>(text.size()));
  if (n <= 0 || n >= static_cast<int>(text.size())) return nullptr;
  return env->NewStringUTF(text.data());
}

// Photo mode (1.1.0, runtime/photo_mode.cpp): op 1 on with the mask, 0 off, 2 the mask; false: a core without it.
extern "C" JNIEXPORT jboolean JNICALL Java_com_ast_re4decomp_CoreBridge_photoMode(JNIEnv *, jclass, jint op, jint mask) {
  if (!api.photoMode) return JNI_FALSE;
  if (op == 1) photoRefused.store(false);
  photoMask.store(op == 0 ? 0 : mask);
  api.photoMode(op, mask);
  return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_photoInput(JNIEnv *, jclass, jint a, jint b, jint c) {
  if (api.photoInput) api.photoInput(a, b, c);
}

// "Prepare shaders at start" (1.1.0): {state (0 not started, 1 running, 2 through), done, total} of the programs (GLES)
// or the app's pipeline list (Vulkan) made ahead
extern "C" JNIEXPORT jintArray JNICALL Java_com_ast_re4decomp_CoreBridge_shaderPrep(JNIEnv *env, jclass) {
  re4gx::ShaderPrepProgress &p = re4gx::ShaderPrep();
  const jint v[3] = {p.state.load(), static_cast<jint>(p.done.load()), static_cast<jint>(p.total.load())};
  jintArray out = env->NewIntArray(3);
  if (out) env->SetIntArrayRegion(out, 0, 3, v);
  return out;
}

// What the pictures say (the render thread, RE4_GX_CHUNK_PHOTO / _REFUSED): 1 photo mode is on, 2 a request was refused
// since the last ask (taken)
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_photoState(JNIEnv *, jclass) {
  return (photoOn.load() ? 1 : 0) | (photoRefused.exchange(false) ? 2 : 0);
}

// The menu's "Enemy health bars" (1.1.0, Cheats & Mods): drawGx tells the core (bit 20 of the aim bits).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setHealthBars(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optHealthBars.exchange(want) != want) LOG("health bars: %s (the menu)", want ? "on" : "off");
}

// The cheat "Stack items" (1.1.0, Cheats & Mods): drawGx tells the core (bit 21 of the aim bits, patch 0254).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setStackItems(JNIEnv *, jclass, jint max) {
  const int want = max >= 999 ? 3 : max >= 500 ? 2 : max >= 250 ? 1 : 0;
  if (optStackItems.exchange(want) != want) LOG("stack items: step %d (the menu, %d a slot)", want, (int) max);
}

// The cheats "All weapons" / "All tune-ups at the merchant" (1.1.3): drawGx tells the core (bits 6/7, patch 0259).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMerchantAll(JNIEnv *, jclass, jint bits) {
  const int want = bits & 3;
  if (optMerchant.exchange(want) != want) LOG("merchant cheats: weapons %s, tune-ups %s (the menu)", want & 1 ? "on" : "off",
                                              want & 2 ? "on" : "off");
}

// The cheat "Bloody mode" (1.1.3, Cheats & Mods): drawGx tells the core (bit 23 of the aim bits, patch 0258).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setBloody(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optBloody.exchange(want) != want) LOG("bloody mode: %s (the menu)", want ? "on" : "off");
}

// The cheat "Drops stay" (1.3.9, Cheats & Mods): drawGx tells the core (bit 18 of the aim bits, patch 0287).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setKeepDrops(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optKeepDrops.exchange(want) != want) LOG("drops stay: %s (the menu)", want ? "on" : "off");
}

// The minimap's "Treasures and items" (1.1.6, Display): 0 off, 1 shown, 2 the hidden ones too (re4mm::PickupDots).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMinimapPickups(JNIEnv *, jclass, jint mode) {
  const int want = mode < 0 || mode > 2 ? 0 : static_cast<int>(mode);
  if (optMinimapPickups.exchange(want) != want)
    LOG("minimap: treasures and items %s (the menu)", want == 0 ? "off" : want == 1 ? "shown" : "shown, hidden ones too");
}

// "Rapid fire" (1.1.6, Controls): drawGx tells the core (bit 30 of the aim bits, patch 0263); since 1.1.8 a mode: bit 0
// the guns, bit 1 the knife (bit 19 of the aim bits, patch 0265).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setRapidFire(JNIEnv *, jclass, jint mode) {
  const int want = static_cast<int>(mode) & 3;
  if (optRapidFire.exchange(want) != want)
    LOG("rapid fire: %s (the menu)", want == 0 ? "off" : want == 1 ? "the guns" : want == 2 ? "the knife" : "guns and knife");
}

// "Knife parry" (1.1.8, Controls): drawGx tells the core (bit 31 of the aim bits, patch 0264).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setKnifeParry(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optKnifeParry.exchange(want) != want) LOG("knife parry: %s (the menu)", want ? "on" : "off");
}

// 1.1.0: "vibration" changed in the game's own options since the last call (-1: no; with the core in its own
// process always -1).
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_vibrationFromGame(JNIEnv *, jclass) {
  return api.vibrationFromGame ? api.vibrationFromGame() : -1;
}

// "Far camera" (the menu, Controls): the shoulder camera further back while walking and standing (patch 0171),
// sent with the aim settings (bit 3).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFarCamera(JNIEnv *, jclass, jboolean on) {
  const int want = on == JNI_TRUE ? 1 : 0;
  if (optFarCamera.exchange(want) != want) LOG("far camera: %s", want ? "on" : "off");
}

// The menu's AUDIO page (drawGx tells the core): music and sound effects volume in percent.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setSoundVolume(JNIEnv *, jclass, jint music, jint effects) {
  const int m = std::clamp(static_cast<int>(music), 0, 100), e = std::clamp(static_cast<int>(effects), 0, 100);
  const int want = m | e << 8;
  if (optSound.exchange(want) != want) LOG("sound: music %d %%, sound effects %d %%", m, e);
}

// The menu's "Game language" with the European discs (decisions of the project owner, 26./27.10.2026;
// port/docs/retail-eu-plan.md R7): the core takes the language and restarts the game (its soft reset).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_restartGame(JNIEnv *, jclass, jint language) {
  LOG("game language %d: restart", static_cast<int>(language));
  if (api.restartGame) api.restartGame(language);
}

// The language pack in use for the app's own readers of disc files (save artwork, start-up pictures; the core reads
// the pack itself: RE4_LANGUAGE_PACK, port/docs/sprachpakete.md); "" none.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setLanguagePack(JNIEnv *env, jclass, jstring dir) {
  const auto pack = text(env, dir);
  LOG("language pack for the app's readers: %s", pack.empty() ? "none" : pack.c_str());
  re4lang::SetActivePack(pack);
}

// The first disc file the game could not read: "<disc>\t<path>\t<why>", "" while all went well.
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_discProblem(JNIEnv *env, jclass) {
  const char *problem = api.discProblem ? api.discProblem() : "";
  return env->NewStringUTF(problem ? problem : "");
}

// The cheat menu (port/docs/cheat-menu-plan.md): the switches (1 health, 2 ammo, 4 one-hit kill) and a
// button (1 Killer7, 2 case L, 3 money -> 1 done, 2 already, 0 not now, -1 no room, 3 queued; -2 without
// a core that has it).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setCheats(JNIEnv *, jclass, jint bits) {
  if (api.setCheats) api.setCheats(bits);
}

extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_cheatAction(JNIEnv *, jclass, jint what) {
  return api.cheatAction ? api.cheatAction(what) : -2;
}

// Frame skip (the menu): while the renderer is behind, chunks are left out (GxRenderer::Skip).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFrameSkip(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optFrameSkip.exchange(want) != want) LOG("frame skip: %s", want ? "on (chunks are left out while the renderer is behind)" : "off");
}

// Frame skip "Auto" (the menu, 1.1.0): both frame skips only while the game stays under 30 (picture_cadence.h AutoSkip).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFrameSkipAuto(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optSkipAuto.exchange(want) != want)
    LOG("frame skip Auto: %s", want ? "on (both frame skips while the game stays under 30 a second)" : "off");
}

// "Hold higher clocks" (the menu's Experimental, 1.2.4; GitHub issue 419): the render thread's performance hint target
// tighter (renderTargetFor); the render loop retargets the session at its next picture.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setHoldClocks(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optHoldClocks.exchange(want) != want)
    LOG("performance hint: hold higher clocks %s", want ? "on (the render thread's target a quarter of the picture's "
                                                          "time with the performance cores, a third without)"
                                                        : "off (the targets as before)");
}

// "Even frame pacing" (the menu, 1.1.0): the steady rhythms (on) or each picture at the next free vsync (off).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setEvenPacing(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optEvenPacing.exchange(want) != want)
    LOG("frame pacing: %s", want ? "even (pictures held for a steady rhythm, present times on fast screens)"
                                 : "fast (each picture at the next free vsync)");
}

// Aggressive frame skip (the menu, patch 0227): the game leaves a picture out while it is behind (drawGx tells the core).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setCpuSkip(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optCpuSkip.exchange(want) != want) LOG("aggressive frame skip: %s", want ? "on" : "off");
}

// Save bandwidth (the menu, Vulkan): the clear after a copy folded into the next pass (GxRenderer::SetBandwidthSave).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setVkBandwidth(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optVkBandwidth.exchange(want) != want)
    LOG("save bandwidth (Vulkan): %s", want ? "on (the clear after a copy goes with the next pass)" : "off");
}

// Original TV filter (the menu): the game's vertical copy filter on the picture (GxRenderer::SetTvFilter).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setTvFilter(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optTvFilter.exchange(want) != want) LOG("original TV filter: %s", want ? "on" : "off");
}

// HD textures (the menu, Cheats & Mods; port/docs/textur-lader-plan.md): the player's pack file (.c4tex; "" off), its
// first level (Sharpness Half), the replacements' budget in MB. "" when it is open (or off), else why not.
extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_setTexturePack(JNIEnv *env, jclass, jstring path,
                                                                                      jboolean half, jint budgetMb) {
  std::string file;
  if (path) {
    const char *chars = env->GetStringUTFChars(path, nullptr);
    if (chars) {
      file = chars;
      env->ReleaseStringUTFChars(path, chars);
    }
  }
  std::string error;
  std::shared_ptr<re4gx::TexPack> pack;
  {
    std::lock_guard<std::mutex> lock(texPackLock);
    pack = texPack;
  }
  if (file.empty()) {
    pack.reset();
  } else if (!pack || pack->Path() != file) {
    // opened here (the header, the index's checksum, every entry: a few hundred KB), handed to the renderer at its next
    // picture; the old one stays open until the renderer let go of it
    auto opened = std::make_shared<re4gx::TexPack>();
    if (opened->Open(file, &error)) {
      LOG("HD textures: %s, %zu images (%zu dropped), size %u, %s", opened->Info("name").c_str(), opened->Count(),
          opened->Dropped(), opened->MaxSide(), file.c_str());
      pack = std::move(opened);
    } else {
      LOG("HD textures: %s cannot be used: %s", file.c_str(), error.c_str());
      pack.reset();
    }
  }
  {
    std::lock_guard<std::mutex> lock(texPackLock);
    if (pack != texPack || texPackLevel != (half ? 1u : 0u))
      LOG("HD textures: %s%s, budget %d MB", pack ? "on" : "off", pack && half ? ", sharpness half" : "", budgetMb);
    texPack = std::move(pack);
    texPackLevel = half ? 1u : 0u;
    texPackBudget = static_cast<std::size_t>(std::max(16, std::min(4096, static_cast<int>(budgetMb)))) << 20;
  }
  return env->NewStringUTF(error.c_str());
}

// The Mods page's "Costumes" and "Weapons" (1.0.0, decision of the project owner, 17.11.2026): false keeps that
// group's textures the game's own while a pack is on (GxRenderer::SetTexturePackKeep; at once, the textures are sent
// again).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setTextureGroups(JNIEnv *, jclass,
                                                                                    jboolean costumesPack,
                                                                                    jboolean weaponsPack) {
  const unsigned keep = (costumesPack ? 0u : re4gx::kGroupCostumes) | (weaponsPack ? 0u : re4gx::kGroupWeapons);
  if (texPackKeep.exchange(keep) != keep)
    LOG("HD textures: costumes %s, weapons %s", costumesPack ? "texture pack" : "original",
        weaponsPack ? "texture pack" : "original");
}

// what the renderer did with the HD textures so far: replaced, looked up, the replacements' bytes on the GPU now
extern "C" JNIEXPORT jlongArray JNICALL Java_com_ast_re4decomp_CoreBridge_texturePackUse(JNIEnv *env, jclass) {
  const jlong v[3] = {static_cast<jlong>(texPackReplaced.load()), static_cast<jlong>(texPackLooked.load()),
                      static_cast<jlong>(texPackBytes.load())};
  jlongArray out = env->NewLongArray(3);
  if (out) env->SetLongArrayRegion(out, 0, 3, v);
  return out;
}

// PSone demake (the menu): the 3D as the PlayStation drew it and a 320-wide, 15-bit picture (GxRenderer::SetPsx).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setPsx(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optPsx.exchange(want) != want) LOG("PSone demake: %s", want ? "on" : "off");
}

// The laser sight's colour (the menu, CONTROLS, LASER SIGHT; wish of the project owner, 04.11.2026): 0 red .. 3 yellow
// in bits 0..3; (1.2.3) the aim sight in bits 4..7: 0 laser beam, 1 laser dot, 2 crosshair, 3 off (laser_colour.cpp);
// (1.3.6) the visibility in bits 8..11: 0 normal, 1 strong (patch 0284; a core before 1.3.6 takes no notice of it).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setLaserColour(JNIEnv *, jclass, jint value) {
  const int colour = value & 15, sight = (value >> 4) & 15, strong = (value >> 8) & 15;
  const int want = (colour <= 3 ? colour : 0) | (sight <= 3 ? sight : 0) << 4 | (strong == 1 ? 1 : 0) << 8;
  if (optLaserColour.exchange(want) != want)
    LOG("laser sight colour: %d, aim sight %d, visibility %s", want & 15, (want >> 4) & 15,
        want >> 8 ? "strong" : "normal");
  if (api.setLaserColour) api.setLaserColour(want);
}

// The benchmark (the menu, Display -> GRAPHICS; LevelBench): start and cancel; the state as {phase, run (0: the 30,
// 1: the 60 FPS pass), level in halves, result with 30, result with 60, pictures a second * 10, held bits, the
// processor sign (0.99.10), mode}. Since 0.99.10 `mode` 0 the level search from `top` (halves) after `warmup`
// seconds, 1 the check of a profile (benchmarkMeasure, finishBenchmark).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_startBenchmark(JNIEnv *, jclass, jint mode, jint top,
                                                                                  jint warmup) {
  if (levelBench.active) return;
  levelBench.mode = mode == 1 ? 1 : 0;
  levelBench.top = top >= 2 && top <= 8 ? top : 8;
  levelBench.warmup = warmup > 0 && warmup <= 60 ? static_cast<double>(warmup) : 0.0;
  levelBench.ask = 1;
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_cancelBenchmark(JNIEnv *, jclass) {
  levelBench.ask = 2;
}

// The check's end (mode 1): back to where the game was.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_finishBenchmark(JNIEnv *, jclass) {
  levelBench.ask = 3;
}

extern "C" JNIEXPORT jintArray JNICALL Java_com_ast_re4decomp_CoreBridge_benchmarkState(JNIEnv *env, jclass) {
  const LevelBench &b = levelBench;
  const jint v[10] = {b.phase.load(), b.run.load(), b.level.load(), b.res30.load(), b.res60.load(), b.rate10.load(),
                      b.held.load(), b.cpuSign.load(), b.mode.load(), b.cpuLoad.load()};
  jintArray out = env->NewIntArray(10);
  if (out) env->SetIntArrayRegion(out, 0, 10, v);
  return out;
}

// The check's seconds since the last call (and from now on anew): {seconds, game pictures, pictures shown, weak
// seconds, the levels in halves summed}.
extern "C" JNIEXPORT jintArray JNICALL Java_com_ast_re4decomp_CoreBridge_benchmarkMeasure(JNIEnv *env, jclass) {
  LevelBench &b = levelBench;
  const jint v[5] = {b.mSeconds.exchange(0), b.mChunks.exchange(0), b.mShown.exchange(0), b.mWeak.exchange(0),
                     b.mLevels.exchange(0)};
  jintArray out = env->NewIntArray(5);
  if (out) env->SetIntArrayRegion(out, 0, 5, v);
  return out;
}

// The benchmark's levels kept by the app (per device): "Dynamic" goes up to them (halves, 0: none).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setDynamicCaps(JNIEnv *, jclass, jint cap30, jint cap60) {
  const int a = cap30 >= 2 && cap30 <= 8 ? cap30 : 0, b = cap60 >= 2 && cap60 <= 8 ? cap60 : 0;
  const bool changed = optCap30.exchange(a) != a;
  if ((optCap60.exchange(b) != b || changed) && optScale.load() == 0) optSerial++;  // Dynamic starts anew
  if (changed || a || b)
    LOG("dynamic resolution: up to %d / %d halves with 30 / 60 pictures a second (benchmark; for the scale \"Dynamic\")",
        a, b);
}

// The minimap's "Enemies" (1.3.8, Display): the living enemies as red arrows (re4mm::EnemyArrows); a core before 1.3.8 marks none.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMinimapEnemies(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optMinimapEnemies.exchange(want) != want) LOG("minimap: enemies %s (the menu)", want ? "shown" : "off");
}

// Minimap (the menu, wish of the project owner, 04.11.2026): the current room's outline at the picture's bottom left.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMinimap(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optMinimap.exchange(want) != want) LOG("minimap: %s", want ? "on" : "off");
}

// The minimap's place and size (1.3.0, the project owner's decision 11.12.2026; re4mm::Place): place 0 bottom left,
// 1 top left, 2 top right; size 0 small, 1 medium, 2 large. Others: bottom left, medium.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMinimapPlace(JNIEnv *, jclass, jint place,
                                                                                    jint size) {
  const int p = place < 0 || place >= re4mm::kPlaces ? re4mm::kPlaceBottomLeft : static_cast<int>(place);
  const int z = size < 0 || size >= re4mm::kSizes ? re4mm::kSizeMedium : static_cast<int>(size);
  static const char *const kPlaceNames[] = {"bottom left", "top left", "top right"};
  static const char *const kSizeNames[] = {"small", "medium", "large"};
  if (optMinimapPlace.exchange(p) != p || optMinimapSize.exchange(z) != z)
    LOG("minimap: %s, %s (the menu)", kPlaceNames[p], kSizeNames[z]);
}

// (1.3.0) The Information HUD's box (CoreActivity): its edges as parts of the screen from the top left; all 0 while it
// is hidden. A map at a top place keeps below it.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMinimapAvoid(JNIEnv *, jclass, jfloat left,
                                                                                    jfloat top, jfloat right,
                                                                                    jfloat bottom) {
  const bool box = right > left && bottom > top;
  hudBoxLeft.store(box ? left : 0.0f);
  hudBoxTop.store(box ? top : 0.0f);
  hudBoxRight.store(box ? right : 0.0f);
  hudBoxBottom.store(box ? bottom : 0.0f);
}

// Lens flares (the menu, wish of the project owner, 04.11.2026): a faint glow at the game's lights (GxRenderer::SetFlares);
// since 0.99.6 three steps (wish of the project owner, 09.11.2026): 0 off, 1 the lens flares' ghosts only, 2 halos + lens
// flares (the glow and star at each light too, as before)
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFlares(JNIEnv *, jclass, jint mode) {
  const int want = mode < 0 ? 0 : mode > 2 ? 2 : static_cast<int>(mode);
  static const char *const kName[3] = {"off", "lens flares", "halos + lens flares"};
  if (optFlares.exchange(want) != want) LOG("lens flares: %s", kName[want]);
}

// (1.3.3) "Side edges" (the menu's display page, with "Native"): Mirrored (on, the default) or Black (off).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setSideEdges(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optSideEdges.exchange(want) != want) LOG("side edges of Native: %s", want ? "mirrored" : "black");
}

// FXAA (the menu): an edge smoothing pass over every picture (GxRenderer::SetFxaa).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setFxaa(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optFxaa.exchange(want) != want) LOG("FXAA: %s", want ? "on" : "off");
}

// CRT (the menu, 0.99.9): the picture as a tube TV showed it (GxRenderer::SetCrt); 0 off, 1 light, 2 strong.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setCrt(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : level;
  if (optCrt.exchange(want) != want)
    LOG("CRT: %s", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// Bloom (the menu, 0.99.13; GxRenderer::SetBloom): 0 off, 1 light, 2 strong (the app sends 0 while a Potato mode
// switch is on: CoreBridge.bloomSent).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setBloom(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : level;
  if (optBloom.exchange(want) != want)
    LOG("bloom: %s", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// Real-time shadows (RealtimeShadows.java; GxRenderer::SetShadows; every build since 16.11.2026): 0 off, 1 the
// figures, 2 the figures and the objects. The game core gets its part with the Potato mask (bits 5 and 6).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setShadows(JNIEnv *, jclass, jint level) {
  const int want = level <= 0 ? 0 : level >= 2 ? 2 : 1;
  if (optShadows.exchange(want) != want)
    LOG("real-time shadows: %s", want == 2 ? "the figures and the objects" : want ? "the figures" : "off");
}

// Colour (the menu, 0.99.9; GxRenderer::SetColour): mode 0 off, 1 warm film, 2 survival horror; level 1 light,
// 2 strong.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setColour(JNIEnv *, jclass, jint mode, jint level) {
  const int m = mode < 0 || mode > 2 ? 0 : mode, l = level >= 2 ? 2 : 1;
  if (optColour.exchange(m * 4 + l) != m * 4 + l)
    LOG("colour: %s, %s", m == 1 ? "warm film" : m == 2 ? "survival horror" : "off", l == 2 ? "strong" : "light");
}

// Blood Mist (the menu, 1.3.0, the project owner: "Ja, Blood Mist"; GxRenderer::SetFogTint): the game's fog turned
// blood red; 0 off, 1 light, 2 strong.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setBloodMist(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : level;
  if (optBloodMist.exchange(want) != want)
    LOG("Blood Mist: %s", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// Grim Mist (the menu, 1.3.9, the project owner: "Grim Mist"; GxRenderer::SetGrimMist): the room and its fog grey and
// dark; 0 off, 1 light, 2 strong.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setGrimMist(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : level;
  if (optGrimMist.exchange(want) != want)
    LOG("Grim Mist: %s", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// Sharpen (the menu, 0.99.2): a contrast-adaptive sharpening of every picture after FXAA, movies left out
// (GxRenderer::SetSharpen); 0 off, 1 light, 2 strong.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setSharpen(JNIEnv *, jclass, jint level) {
  const int want = level < 0 ? 0 : level > 2 ? 2 : level;
  if (optSharpen.exchange(want) != want)
    LOG("sharpen: %s", want == 2 ? "strong" : want == 1 ? "light" : "off");
}

// The upscaler (1.1.0, gx_upscale.h): SGSR or FSR 1 instead of the plain stretch when the picture is smaller than its
// box on the screen (GxRenderer::SetUpscaler); 0 off, 1 SGSR, 2 FSR.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setUpscaler(JNIEnv *, jclass, jint kind) {
  const int want = kind < 0 || kind > 2 ? 0 : kind;
  if (optUpscaler.exchange(want) != want)
    LOG("upscaler: %s", want == 2 ? "FSR" : want == 1 ? "SGSR" : "off");
}

// "Sharper menu text" (1.0.0, decision of the project owner, 16.11.2026): the game's own menu words drawn sharper at
// high resolutions (GxRenderer::SetWordSharpen, word_sharpen.h); on by default.
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setSharperText(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optSharperText.exchange(want) != want)
    LOG("sharper menu text: %s", want ? "on" : "off");
}

// 60 FPS (experimental): in-between pictures of the renderer (drawGx).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setSmooth(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optSmooth.exchange(want) != want) {
    LOG("60 FPS from in-between pictures: %s", want ? "on" : "off");
    // Dynamic with the benchmark's levels: the other one applies now
    if (optScale.load() == 0 && optCap30.load() != optCap60.load()) optSerial++;
  }
}

// Merged draw calls (experimental): draws that differ only in their matrices in one call (drawGx).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMerge(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optMerge.exchange(want) != want) LOG("merged draw calls: %s", want ? "on" : "off");
}

// Vertex ring (experimental, for Mali): every chunk's vertices into buffers mapped for good; a new
// renderer takes it (GxOptions::vertexRing, wish of the project owner, 01.11.2026).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setVertexRing(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optVertexRing.exchange(want) != want) {
    LOG("vertex ring: %s", want ? "on" : "off");
    optSerial++;
  }
}

// Swipe aiming (CoreInput.takeAimSwipe): the touch area's finger as angles (cores since 29.10.2026).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_aimTurn(JNIEnv *, jclass, jfloat yaw, jfloat pitch) {
  if (api.aimTurn) api.aimTurn(yaw, pitch);
}

// "Turn Leon with mouse / look area" (CoreActivity, 1.0): the movement sideways as Leon's turn in radians, positive
// left (cores since 16.11.2026; older ones: nothing).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_moveAim(JNIEnv *, jclass, jfloat x, jfloat y) {
  if (api.moveAim) api.moveAim(x, y);
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_bodyTurn(JNIEnv *, jclass, jfloat yaw) {
  if (api.bodyTurn) api.bodyTurn(yaw);
}

// The mouse wheel (CoreActivity): notches, up positive; the core zooms the scope and the binoculars by them (cores
// since 12.11.2026, 0.99.12; older ones: nothing).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_zoom(JNIEnv *, jclass, jint notches) {
  if (api.zoom) api.zoom(notches);
}

// The cheat "Random enemies" (CoreMenu): its seed, 0 off (cores since 12.11.2026, 0.99.12; older ones: nothing).
// The cheat "Leon's jacket" (1.0, CoreMenu's "Costumes"; runtime/cheats.cpp)
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setLeonJacket(JNIEnv *, jclass, jboolean on) {
  if (api.setLeonJacket) api.setLeonJacket(on ? 1 : 0);
}

// The cheat "HUNK's neck break" (1.2.2, GitHub issue 401; runtime/cheats.cpp, patch 0271): older cores leave it out
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setNeckBreak(JNIEnv *, jclass, jboolean on) {
  if (api.setNeckBreak) api.setNeckBreak(on ? 1 : 0);
}

// "Recording mode" (1.2.9; runtime/photo_mode.cpp, patch 0277): the core leaves out its HUD parts (older cores keep
// them), the app's minimap goes here
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setRecordingMode(JNIEnv *, jclass, jboolean on) {
  const int want = on ? 1 : 0;
  if (optRecording.exchange(want) != want) LOG("recording mode: %s", want ? "on" : "off");
  if (api.setRecordingMode) api.setRecordingMode(want);
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setGentleQte(JNIEnv *, jclass, jboolean on) {
  if (api.setGentleQte) api.setGentleQte(on ? 1 : 0);
}

// "More enemies" (1.1.0): its seed, 0 off (runtime/enemy_random.cpp).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setMoreEnemies(JNIEnv *, jclass, jint seed) {
  if (api.setMoreEnemies) api.setMoreEnemies(seed);
}

extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setEnemyRandom(JNIEnv *, jclass, jint seed) {
  if (api.setEnemyRandom) api.setEnemyRandom(seed);
}

// Gyro aiming (GyroAim.java): the turn rates to the core (cores since 19.10.2026; older ones: none).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_gyro(JNIEnv *, jclass, jfloat yaw, jfloat pitch) {
  if (api.gyro) api.gyro(yaw, pitch);
}

std::mutex cardLock;
std::string cardNote;

// The card's files, one row each: index, name, blocks, save, intact, room,
// chapter, times saved, play time, year, month, day, hour, minute, the two
// comment lines (tab-separated); null when the game uses the card or there is
// none (cardNote says which).
extern "C" JNIEXPORT jobjectArray JNICALL Java_com_ast_re4decomp_CoreBridge_cardList(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(cardLock);
  static Re4CardFile files[127];
  const int n = api.cardList ? api.cardList(files, 127) : RE4_CARD_NOCARD;
  if (n < 0) {
    cardNote = n == RE4_CARD_BUSY ? "busy" : "nocard";
    return nullptr;
  }
  jobjectArray rows = env->NewObjectArray(n, env->FindClass("java/lang/String"), nullptr);
  for (int i = 0; i < n; i++) {
    const Re4CardFile &f = files[i];
    char row[256];
    std::snprintf(row, sizeof(row), "%d\t%s\t%u\t%d\t%d\t%u\t%u\t%u\t%u\t%d\t%d\t%d\t%d\t%d\t%s\t%s", f.index,
                  f.name, f.blocks, f.save, f.intact, f.room, f.chapter, f.saveCount, f.playTime, f.year, f.month,
                  f.day, f.hour, f.minute, f.comment[0], f.comment[1]);
    for (char *c = row; *c; c++)  // the comments of other games may hold anything
      if (static_cast<unsigned char>(*c) >= 0x80 || (*c < 0x20 && *c != '\t')) *c = '?';
    jstring s = env->NewStringUTF(row);
    env->SetObjectArrayElement(rows, i, s);
    env->DeleteLocalRef(s);
  }
  return rows;
}

extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_cardFreeBlocks(JNIEnv *, jclass) {
  std::lock_guard<std::mutex> lock(cardLock);
  return api.cardFree ? api.cardFree() : RE4_CARD_NOCARD;
}

extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_cardFileName(JNIEnv *env, jclass,
                                                                                   jint index) {
  std::lock_guard<std::mutex> lock(cardLock);
  char name[80] = "";
  if (!api.cardName || api.cardName(index, name, sizeof(name)) != RE4_CARD_OK) return nullptr;
  return env->NewStringUTF(name);
}

// The .gci of file `index` (GameCube byte order), null on an error (cardNote).
extern "C" JNIEXPORT jbyteArray JNICALL Java_com_ast_re4decomp_CoreBridge_cardExport(JNIEnv *env, jclass,
                                                                                    jint index) {
  std::lock_guard<std::mutex> lock(cardLock);
  if (!api.cardExport) return nullptr;
  std::vector<unsigned char> out(RE4_GCI_HEADER + 251 * RE4_CARD_BLOCK);
  char note[256] = "";
  const int bytes = api.cardExport(index, out.data(), static_cast<unsigned>(out.size()), note, sizeof(note));
  cardNote = note;
  if (bytes <= 0) return nullptr;
  jbyteArray result = env->NewByteArray(bytes);
  env->SetByteArrayRegion(result, 0, bytes, reinterpret_cast<const jbyte *>(out.data()));
  return result;
}

// A .gci onto the card: RE4_CARD_OK (0) or an error (re4_card_files.h; cardNote).
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_cardImport(JNIEnv *env, jclass, jbyteArray gci,
                                                                              jboolean replace) {
  std::lock_guard<std::mutex> lock(cardLock);
  if (!api.cardImport) return RE4_CARD_NOCARD;
  const jsize size = env->GetArrayLength(gci);
  std::vector<unsigned char> in(static_cast<size_t>(size));
  env->GetByteArrayRegion(gci, 0, size, reinterpret_cast<jbyte *>(in.data()));
  char note[256] = "";
  const int r = api.cardImport(in.data(), static_cast<unsigned>(size), replace ? 1 : 0, note, sizeof(note));
  cardNote = note;
  return r;
}

extern "C" JNIEXPORT jstring JNICALL Java_com_ast_re4decomp_CoreBridge_cardNote(JNIEnv *env, jclass) {
  std::lock_guard<std::mutex> lock(cardLock);
  return env->NewStringUTF(cardNote.c_str());
}

// The picture options: scale 0 (automatic) or 1-4, samples 1/2/4, anisotropy
// 1-16, aspect 0 (16:9), 1 (4:3), 2 (stretched), 3 (4:3 without the bars while playing, in an exact
// 4:3 box; 4 is the same) or 5 (Native: the screen's own aspect, re4mm::Native).
// Applied at the next picture while the game runs.
// scale: in halves (0: dynamic; 2: 1x, 3: 1.5x ... 8: 4x)
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setGraphics(JNIEnv *, jclass, jint scale,
                                                                               jint samples, jint anisotropy,
                                                                               jint aspect) {
  const bool rebuild = optScale.load() != scale || optSamples.load() != samples || optAnisotropy.load() != anisotropy;
  optScale = scale;
  optSamples = samples;
  optAnisotropy = anisotropy;
  optAspect = aspect;
  if (rebuild) optSerial++;
  LOG("picture options: scale %s, %d samples, anisotropy %d, %s", scale ? ScaleName(scale).c_str() : "dynamic",
      samples, anisotropy,
      aspect == 1   ? "4:3"
      : aspect == 2 ? "stretched"
      : aspect == 3 || aspect == 4 ? "4:3 without the bars"
      : aspect == 5                ? "Native"
                                   : "16:9");
}

// {most samples, strongest anisotropy, scale (in halves), samples, anisotropy in use}; null before the renderer started.
extern "C" JNIEXPORT jintArray JNICALL Java_com_ast_re4decomp_CoreBridge_graphicsInfo(JNIEnv *env, jclass) {
  if (!infoMaxSamples.load()) return nullptr;
  const jint v[5] = {infoMaxSamples.load(), infoMaxAnisotropy.load(), infoScale.load(), infoSamples.load(),
                     infoAnisotropy.load()};
  jintArray result = env->NewIntArray(5);
  env->SetIntArrayRegion(result, 0, 5, v);
  return result;
}

// The file a crash writes where it happened (the error log's folder).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setCrashFile(JNIEnv *env, jclass,
                                                                                jstring path) {
  const auto file = text(env, path);
  const int fd = file.empty() ? -1 : open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
  const int old = crashFd;
  crashFd = fd;
  // the core process writes its crashes there as well (it gets its own copy of the file)
  if (!coreProcessWhy.empty()) re4ipc::setCrashFd(fd);
  if (old >= 0) close(old);
}

// The core's own log file (CoreLog, "Record the error log"): its lines straight into the file,
// without logcat (a tester's Samsung recorded nothing through logcat, 21.10.2026); "" stops it.
// The core process takes the file from the environment when it starts (RE4_LOG_FILE).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_setLogFile(JNIEnv *env, jclass, jstring path) {
  const auto file = text(env, path);
  if (file.empty()) {
    unsetenv("RE4_LOG_FILE");
  } else {
    setenv("RE4_LOG_FILE", file.c_str(), 1);
  }
  if (coreProcessWhy.empty() && api.logFile) api.logFile(file.empty() ? nullptr : file.c_str());
}

// The keys of the shader programs this device made, into one file (the error report: they go into
// the app's list, port/tools/gx_program_list.py); how many.
extern "C" JNIEXPORT jint JNICALL Java_com_ast_re4decomp_CoreBridge_writeProgramKeys(JNIEnv *env, jclass,
                                                                                    jstring path) {
  const char *cache = getenv("RE4_GX_PROGRAM_CACHE");
  if (!cache || !*cache) return 0;
  return static_cast<jint>(re4gx::WriteProgramKeyList(cache, text(env, path)));
}

// Pictures made for the screen so far: each game picture once, with "60 FPS" also the in-between
// ones (the FPS display, CoreActivity.updateFps).
extern "C" JNIEXPORT jlong JNICALL Java_com_ast_re4decomp_CoreBridge_pictures(JNIEnv *, jclass) {
  return picturesMade.load();
}

// Game frames so far (one per PADRead), -1 without the core's counter.
extern "C" JNIEXPORT jlong JNICALL Java_com_ast_re4decomp_CoreBridge_gameFrames(JNIEnv *, jclass) {
  return api.frameCount ? static_cast<jlong>(api.frameCount()) : -1;
}

// The game stands without a pause: three samples of where its thread is, 200 ms apart
// (a loop shows as places in one function, a wait as the same place).
extern "C" JNIEXPORT void JNICALL Java_com_ast_re4decomp_CoreBridge_reportHang(JNIEnv *, jclass, jint seconds) {
  if (!coreProcessWhy.empty()) {
    re4ipc::reportHang(static_cast<int>(seconds));  // the core process samples its game thread itself
    return;
  }
  const int tid = api.gameThread ? api.gameThread() : 0;
  crashLine("hang: no game frame for %d s (frame %u)", static_cast<int>(seconds),
            api.frameCount ? api.frameCount() : 0u);
  if (tid <= 0) return;
  for (int i = 0; i < 3; i++) {
    syscall(SYS_tgkill, getpid(), tid, SIGUSR2);
    usleep(200000);
  }
  if (crashFd >= 0) fsync(crashFd);
}
