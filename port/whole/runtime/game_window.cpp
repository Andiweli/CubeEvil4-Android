// The address window of the game on LP64 (milestone 12, way A: native 64 bit).
//
// The game keeps addresses in 32 bits (u32 fields, (u32) casts, 4-byte
// pointers of the fixed-form structures) and tells its own data from offsets by
// bit 31 (see re4_check_game_address). On ILP32 every address qualifies. On
// LP64 whatever the game can reach has to lie in 0x80000000..0xFFFFFFFF: MEM1
// at the start (mem1.cpp), above it the libraries, the stacks the game code
// runs on and memory the platform hands to the game. re4_window_map takes
// address space from 0x83000000 upwards; the Linux loader (host/loader.c)
// leaves only this window free, so the libraries land at its top.
#include "re4_runtime.h"

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>
#ifdef _WIN32
// Windows (desktop port): VirtualQuery instead of /proc/self/maps; address space is reserved in
// 64 KB steps (the allocation granularity), and the core libraries have fixed slots in
// RE4_WIN_MODULE_ZONE (CMakeLists.txt), which the window leaves to them.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#ifndef MAP_FIXED_NOREPLACE
#define MAP_FIXED_NOREPLACE 0x100000
#endif

#if __SIZEOF_POINTER__ != 4
namespace {

const uintptr_t kWindowStart = RE4_WINDOW_START;
#ifdef _WIN32
const uintptr_t kWindowEnd = RE4_WIN_MODULE_ZONE;
#else
const uintptr_t kWindowEnd = RE4_WINDOW_END;
#endif

pthread_mutex_t gWindowLock = PTHREAD_MUTEX_INITIALIZER;
uintptr_t gCursor = kWindowStart;

#ifdef _WIN32
uintptr_t findFree(uintptr_t from, uintptr_t size)
{
    uintptr_t at = (from + 0xFFFF) & ~(uintptr_t) 0xFFFF;
    while (at + size <= kWindowEnd) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void*) at, &mbi, sizeof(mbi))) {
            return 0;
        }
        uintptr_t end = (uintptr_t) mbi.BaseAddress + mbi.RegionSize;
        if (mbi.State == MEM_FREE && at + size <= end) {
            return at;
        }
        at = (end + 0xFFFF) & ~(uintptr_t) 0xFFFF;
    }
    return 0;
}
#else

// The first free range of `size` bytes in [from, kWindowEnd), 0 if none
// (from /proc/self/maps, sorted by address).
uintptr_t findFree(uintptr_t from, uintptr_t size)
{
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) {
        return 0;
    }
    unsigned long at = from;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        unsigned long a, b;
        if (sscanf(line, "%lx-%lx", &a, &b) != 2 || b <= at) {
            continue;
        }
        if (a >= at + size) {
            break;
        }
        at = b;  // overlaps: the range starts after this mapping at the earliest
        if (at + size > kWindowEnd) {
            break;
        }
    }
    fclose(f);
    return at + size <= kWindowEnd ? at : 0;
}
#endif

}  // namespace
#endif

extern "C" void* re4_window_map(unsigned long size, int prot)
{
#ifdef _WIN32
    const unsigned long page = 0x10000;  // allocation granularity
#else
    const unsigned long page = (unsigned long) sysconf(_SC_PAGESIZE);
#endif
    size = (size + page - 1) & ~(page - 1);
#if __SIZEOF_POINTER__ == 4
    void* p = mmap(0, size, prot, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    return p == MAP_FAILED ? 0 : p;
#else
    pthread_mutex_lock(&gWindowLock);
    void* result = 0;
    bool wrapped = false;
    for (int tries = 0; tries < 64 && !result; tries++) {
        uintptr_t at = findFree(gCursor, size);
        if (!at) {
            if (wrapped) {
                break;
            }
            // freed stacks below the cursor
            wrapped = true;
            gCursor = kWindowStart;
            continue;
        }
        void* want = (void*) at;
        void* p = mmap(want, size, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
        if (p == want) {
            result = p;
            gCursor = at + size;
        } else {
            // taken in the meantime (another thread), or an old kernel that
            // treats the address as a hint
            if (p != MAP_FAILED) {
                munmap(p, size);
            }
            gCursor = at + page;
        }
    }
    pthread_mutex_unlock(&gWindowLock);
    if (!result) {
        re4_log("window: no room for %lu KB below 4 GB", size >> 10);
    }
    return result;
#endif
}

// The window as the process has it now, into the log (once at the start of
// the core on LP64: on Android ART and the drivers may already hold parts of
// it, which the report of a first device run shows).
extern "C" void re4_window_report(void)
{
#if defined(_WIN32)
    uintptr_t used = 0, largest = 0, at = kWindowStart, a = kWindowStart;
    int ranges = 0;
    while (a < RE4_WINDOW_END) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void*) a, &mbi, sizeof(mbi))) {
            break;
        }
        uintptr_t b = (uintptr_t) mbi.BaseAddress + mbi.RegionSize;
        if (b > RE4_WINDOW_END) {
            b = RE4_WINDOW_END;
        }
        if (mbi.State != MEM_FREE) {
            if (a > at && a - at > largest) {
                largest = a - at;
            }
            at = b;
            used += b - a;
            ranges++;
        }
        a = b;
    }
    if (RE4_WINDOW_END - at > largest) {
        largest = RE4_WINDOW_END - at;
    }
    re4_log("window 0x%llx..0x%llx: %d ranges in use, %llu MB, largest free range %llu MB (module slots from 0x%llx)",
            (unsigned long long) kWindowStart, (unsigned long long) RE4_WINDOW_END, ranges,
            (unsigned long long) (used >> 20), (unsigned long long) (largest >> 20),
            (unsigned long long) RE4_WIN_MODULE_ZONE);
#elif __SIZEOF_POINTER__ != 4
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) {
        return;
    }
    unsigned long used = 0, largest = 0, at = kWindowStart;
    int ranges = 0;
    char line[512];
    while (fgets(line, sizeof(line), f)) {
        unsigned long a, b;
        if (sscanf(line, "%lx-%lx", &a, &b) != 2 || b <= kWindowStart || a >= kWindowEnd) {
            continue;
        }
        a = a < kWindowStart ? kWindowStart : a;
        b = b > kWindowEnd ? kWindowEnd : b;
        if (a > at && a - at > largest) {
            largest = a - at;
        }
        at = b > at ? b : at;
        used += b - a;
        ranges++;
    }
    fclose(f);
    if (kWindowEnd - at > largest) {
        largest = kWindowEnd - at;
    }
    re4_log("window 0x%lx..0x%lx: %d mappings, %lu MB in use, largest free range %lu MB", kWindowStart,
            kWindowEnd, ranges, used >> 20, largest >> 20);
#endif
}

extern "C" int re4_in_window(const void* p)
{
#if __SIZEOF_POINTER__ == 4
    (void) p;
    return 1;  // every address fits
#else
    uintptr_t a = (uintptr_t) p;
    return a >= RE4_MEM1_BASE && a < RE4_WINDOW_END;
#endif
}

extern "C" void re4_check_window(const char* what, const void* p)
{
    if (!re4_in_window(p)) {
        re4_log("%s at %p, outside 0x%08x..0xFFFFFFFF: the game keeps its addresses in 32 bits", what, p,
                RE4_MEM1_BASE);
        abort();
    }
}
