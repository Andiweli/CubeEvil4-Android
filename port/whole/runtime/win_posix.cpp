// Windows build (llvm-mingw, desktop port): the POSIX calls of the platform layer that mingw-w64
// does not have, over Win32 (headers in runtime/win/). mingw-w64 itself brings pthreads
// (winpthreads), clock_gettime, unistd.h, dirent.h and strings.h.
//
// mmap: anonymous private memory only, as the platform layer uses it (MEM1, the game's window,
// stacks, module ranges). VirtualAlloc reserves in 64 KB steps; the window allocator
// (game_window.cpp) asks for aligned addresses. munmap of a whole allocation releases it, of a part
// decommits it (the range stays reserved by the process: Windows cannot split an allocation).
#ifdef _WIN32

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <errno.h>
#include <io.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "win/dlfcn.h"
#include "win/execinfo.h"
#include "win/fnmatch.h"
#include "win/sys/mman.h"
#include "re4_runtime.h"

namespace {

DWORD winProtect(int prot)
{
    if (prot & PROT_EXEC) {
        return (prot & PROT_WRITE) ? PAGE_EXECUTE_READWRITE : PAGE_EXECUTE_READ;
    }
    if (prot & PROT_WRITE) {
        return PAGE_READWRITE;
    }
    if (prot & PROT_READ) {
        return PAGE_READONLY;
    }
    return PAGE_NOACCESS;
}

// whether [a, a + n) is entirely free address space
bool rangeFree(uintptr_t a, size_t n)
{
    uintptr_t end = a + n;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void*) a, &mbi, sizeof(mbi)) || mbi.State != MEM_FREE) {
            return false;
        }
        a = (uintptr_t) mbi.BaseAddress + mbi.RegionSize;
    }
    return true;
}

// Commits (prot != NONE) or decommits [a, a + n) inside ranges the process already holds.
bool recommit(uintptr_t a, size_t n, int prot, bool fresh)
{
    uintptr_t end = a + n;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void*) a, &mbi, sizeof(mbi))) {
            return false;
        }
        uintptr_t regionEnd = (uintptr_t) mbi.BaseAddress + mbi.RegionSize;
        size_t len = (size_t) ((regionEnd < end ? regionEnd : end) - a);
        if (mbi.State == MEM_FREE) {
            // a hole in the middle: reserve it as its own allocation
            if (!VirtualAlloc((void*) a, len, MEM_RESERVE, PAGE_NOACCESS)) {
                return false;
            }
        }
        if (fresh && mbi.State == MEM_COMMIT) {
            VirtualFree((void*) a, len, MEM_DECOMMIT);  // MAP_FIXED: zero pages as from a new mapping
        }
        if (prot != PROT_NONE) {
            if (!VirtualAlloc((void*) a, len, MEM_COMMIT, winProtect(prot))) {
                return false;
            }
        } else if (!fresh && mbi.State == MEM_COMMIT) {
            DWORD old;
            VirtualProtect((void*) a, len, PAGE_NOACCESS, &old);
        }
        a += len;
    }
    return true;
}

thread_local char gDlError[512];
thread_local char gDlName[MAX_PATH * 3];

void setDlError(const char* what, const char* name)
{
    DWORD code = GetLastError();
    char text[256] = "";
    FormatMessageA(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, 0, code, 0, text, sizeof(text), 0);
    for (char* p = text; *p; p++) {
        if (*p == '\r' || *p == '\n') {
            *p = ' ';
        }
    }
    snprintf(gDlError, sizeof(gDlError), "%s %s: error %lu %s", what, name ? name : "", (unsigned long) code, text);
}

bool widen(const char* utf8, wchar_t* out, int max)
{
    return MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, max) > 0;
}

// The nearest export of `module` at or below `address` (dladdr's dli_sname).
const char* nearestExport(HMODULE module, uintptr_t address, void** at)
{
    const unsigned char* base = (const unsigned char*) module;
    const IMAGE_DOS_HEADER* dos = (const IMAGE_DOS_HEADER*) base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        return 0;
    }
    const IMAGE_NT_HEADERS* nt = (const IMAGE_NT_HEADERS*) (base + dos->e_lfanew);
    const IMAGE_DATA_DIRECTORY& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dir.VirtualAddress || !dir.Size) {
        return 0;
    }
    const IMAGE_EXPORT_DIRECTORY* exp = (const IMAGE_EXPORT_DIRECTORY*) (base + dir.VirtualAddress);
    const DWORD* names = (const DWORD*) (base + exp->AddressOfNames);
    const WORD* ordinals = (const WORD*) (base + exp->AddressOfNameOrdinals);
    const DWORD* functions = (const DWORD*) (base + exp->AddressOfFunctions);
    const char* best = 0;
    uintptr_t bestAt = 0;
    for (DWORD i = 0; i < exp->NumberOfNames; i++) {
        DWORD rva = functions[ordinals[i]];
        if (rva >= dir.VirtualAddress && rva < dir.VirtualAddress + dir.Size) {
            continue;  // a forwarder
        }
        uintptr_t a = (uintptr_t) base + rva;
        if (a <= address && a >= bestAt) {
            best = (const char*) (base + names[i]);
            bestAt = a;
        }
    }
    *at = (void*) bestAt;
    return best;
}

bool matchClass(const char*& p, char c)
{
    // p at the character after '['
    bool negate = *p == '!' || *p == '^';
    if (negate) {
        p++;
    }
    bool hit = false;
    bool first = true;
    while (*p && (first || *p != ']')) {
        char lo = *p++;
        char hi = lo;
        if (*p == '-' && p[1] && p[1] != ']') {
            hi = p[1];
            p += 2;
        }
        if (c >= lo && c <= hi) {
            hit = true;
        }
        first = false;
    }
    if (*p == ']') {
        p++;
    }
    return hit != negate;
}

bool globMatch(const char* p, const char* s)
{
    while (*p) {
        if (*p == '*') {
            while (*p == '*') {
                p++;
            }
            if (!*p) {
                return true;
            }
            for (; *s; s++) {
                if (globMatch(p, s)) {
                    return true;
                }
            }
            return globMatch(p, s);
        }
        if (!*s) {
            return false;
        }
        if (*p == '?') {
            p++;
            s++;
        } else if (*p == '[') {
            p++;
            if (!matchClass(p, *s)) {
                return false;
            }
            s++;
        } else {
            if (*p == '\\' && p[1]) {
                p++;
            }
            if (*p != *s) {
                return false;
            }
            p++;
            s++;
        }
    }
    return !*s;
}

}  // namespace

extern "C" {

void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset)
{
    (void) offset;
    if (fd != -1 || !(flags & MAP_ANONYMOUS) || !length) {
        errno = fd != -1 ? ENOSYS : EINVAL;
        return MAP_FAILED;
    }
    DWORD type = MEM_RESERVE | (prot != PROT_NONE ? MEM_COMMIT : 0);
    if (flags & MAP_FIXED) {
        // over a range the process may hold already (a placeholder, an earlier mapping)
        if (rangeFree((uintptr_t) addr, length)) {
            void* p = VirtualAlloc(addr, length, type, winProtect(prot));
            if (p) {
                return p;
            }
        }
        if (recommit((uintptr_t) addr, length, prot, true)) {
            return addr;
        }
        errno = ENOMEM;
        return MAP_FAILED;
    }
    if (addr) {
        void* p = VirtualAlloc(addr, length, type, winProtect(prot));
        if (p) {
            return p;
        }
        if (flags & MAP_FIXED_NOREPLACE) {
            errno = EEXIST;
            return MAP_FAILED;
        }
    }
    void* p = VirtualAlloc(0, length, type, winProtect(prot));
    if (!p) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return p;
}

int munmap(void* addr, size_t length)
{
    uintptr_t a = (uintptr_t) addr, end = a + length;
    while (a < end) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery((void*) a, &mbi, sizeof(mbi))) {
            break;
        }
        uintptr_t regionEnd = (uintptr_t) mbi.BaseAddress + mbi.RegionSize;
        if (mbi.State != MEM_FREE) {
            // the whole allocation when the range covers it from its base to its end
            uintptr_t base = (uintptr_t) mbi.AllocationBase;
            uintptr_t allocEnd = base;
            for (;;) {
                MEMORY_BASIC_INFORMATION m;
                if (!VirtualQuery((void*) allocEnd, &m, sizeof(m)) || m.AllocationBase != mbi.AllocationBase) {
                    break;
                }
                allocEnd = (uintptr_t) m.BaseAddress + m.RegionSize;
            }
            if (base >= (uintptr_t) addr && allocEnd <= end) {
                VirtualFree((void*) base, 0, MEM_RELEASE);
                a = allocEnd;
                continue;
            }
            if (mbi.State == MEM_COMMIT) {
                size_t len = (size_t) ((regionEnd < end ? regionEnd : end) - a);
                VirtualFree((void*) a, len, MEM_DECOMMIT);
            }
        }
        a = regionEnd;
    }
    return 0;
}

int mprotect(void* addr, size_t length, int prot)
{
    if (!recommit((uintptr_t) addr, length, prot, false)) {
        errno = ENOMEM;
        return -1;
    }
    return 0;
}

int madvise(void* addr, size_t length, int advice)
{
    (void) addr;
    (void) length;
    (void) advice;
    return 0;
}

void* dlopen(const char* path, int flags)
{
    (void) flags;
    if (!path) {
        return GetModuleHandleW(0);
    }
    wchar_t wide[MAX_PATH * 2];
    if (!widen(path, wide, MAX_PATH * 2)) {
        setDlError("dlopen", path);
        return 0;
    }
    for (wchar_t* p = wide; *p; p++) {
        if (*p == L'/') {
            *p = L'\\';
        }
    }
    bool absolute = wide[0] && wide[1] == L':';
    HMODULE h;
    if (flags & RTLD_NOLOAD) {
        h = GetModuleHandleW(wide);
    } else {
        h = LoadLibraryExW(wide, 0, absolute ? LOAD_WITH_ALTERED_SEARCH_PATH : 0);
    }
    if (!h) {
        setDlError("dlopen", path);
    }
    return h;
}

void* dlsym(void* handle, const char* name)
{
    if (!handle) {
        handle = GetModuleHandleW(0);
    }
    void* p = (void*) GetProcAddress((HMODULE) handle, name);
    if (!p) {
        setDlError("dlsym", name);
    }
    return p;
}

int dlclose(void* handle)
{
    return FreeLibrary((HMODULE) handle) ? 0 : -1;
}

char* dlerror(void)
{
    if (!gDlError[0]) {
        return 0;
    }
    static thread_local char out[sizeof(gDlError)];
    memcpy(out, gDlError, sizeof(out));
    gDlError[0] = 0;
    return out;
}

int dladdr(const void* address, Dl_info* info)
{
    HMODULE module = 0;
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCWSTR) address, &module) ||
        !module) {
        return 0;
    }
    wchar_t wide[MAX_PATH];
    DWORD n = GetModuleFileNameW(module, wide, MAX_PATH);
    gDlName[0] = 0;
    if (n) {
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, gDlName, sizeof(gDlName), 0, 0);
    }
    info->dli_fname = gDlName;
    info->dli_fbase = (void*) module;
    info->dli_saddr = 0;
    info->dli_sname = nearestExport(module, (uintptr_t) address, &info->dli_saddr);
    if (!info->dli_sname) {
        info->dli_saddr = 0;
    }
    return 1;
}

int backtrace(void** buffer, int size)
{
    if (size <= 0) {
        return 0;
    }
    return RtlCaptureStackBackTrace(1, size > 62 ? 62 : (DWORD) size, buffer, 0);
}

static void frameName(void* frame, char* out, size_t max)
{
    Dl_info info;
    if (dladdr(frame, &info)) {
        const char* slash = strrchr(info.dli_fname, '\\');
        const char* file = slash ? slash + 1 : info.dli_fname;
        if (info.dli_sname) {
            snprintf(out, max, "%s+0x%llx (%s+0x%llx)", file,
                     (unsigned long long) ((uintptr_t) frame - (uintptr_t) info.dli_fbase), info.dli_sname,
                     (unsigned long long) ((uintptr_t) frame - (uintptr_t) info.dli_saddr));
        } else {
            snprintf(out, max, "%s+0x%llx", file, (unsigned long long) ((uintptr_t) frame - (uintptr_t) info.dli_fbase));
        }
    } else {
        snprintf(out, max, "%p", frame);
    }
}

char** backtrace_symbols(void* const* buffer, int size)
{
    if (size <= 0) {
        return 0;
    }
    const size_t each = 320;
    char** out = (char**) malloc(size * (sizeof(char*) + each));
    if (!out) {
        return 0;
    }
    char* text = (char*) (out + size);
    for (int i = 0; i < size; i++) {
        out[i] = text + i * each;
        frameName(buffer[i], out[i], each);
    }
    return out;
}

void backtrace_symbols_fd(void* const* buffer, int size, int fd)
{
    for (int i = 0; i < size; i++) {
        char line[340];
        frameName(buffer[i], line, sizeof(line) - 1);
        size_t n = strlen(line);
        line[n++] = '\n';
        _write(fd, line, (unsigned) n);
    }
}

int fnmatch(const char* pattern, const char* string, int flags)
{
    (void) flags;
    return globMatch(pattern, string) ? 0 : FNM_NOMATCH;
}

ssize_t pread(int fd, void* data, size_t length, off_t offset)
{
    HANDLE h = (HANDLE) _get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    OVERLAPPED at = {};
    at.Offset = (DWORD) ((unsigned long long) offset & 0xFFFFFFFFu);
    at.OffsetHigh = (DWORD) ((unsigned long long) offset >> 32);
    DWORD done = 0;
    if (!ReadFile(h, data, (DWORD) length, &done, &at) && GetLastError() != ERROR_HANDLE_EOF) {
        errno = EIO;
        return -1;
    }
    return (ssize_t) done;
}

ssize_t pwrite(int fd, const void* data, size_t length, off_t offset)
{
    HANDLE h = (HANDLE) _get_osfhandle(fd);
    if (h == INVALID_HANDLE_VALUE) {
        errno = EBADF;
        return -1;
    }
    OVERLAPPED at = {};
    at.Offset = (DWORD) ((unsigned long long) offset & 0xFFFFFFFFu);
    at.OffsetHigh = (DWORD) ((unsigned long long) offset >> 32);
    DWORD done = 0;
    if (!WriteFile(h, data, (DWORD) length, &done, &at)) {
        errno = EIO;
        return -1;
    }
    return (ssize_t) done;
}

int re4_win_rename(const char* from, const char* to)
{
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    if (!widen(from, a, MAX_PATH * 2) || !widen(to, b, MAX_PATH * 2)) {
        errno = EINVAL;
        return -1;
    }
    if (!MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        errno = GetLastError() == ERROR_FILE_NOT_FOUND ? ENOENT : EACCES;
        return -1;
    }
    return 0;
}

int re4_win_thread_id(void)
{
    return (int) GetCurrentThreadId();
}

long syscall(long number, ...)
{
    if (number == 186) {  // SYS_gettid (win/sys/syscall.h)
        return (long) GetCurrentThreadId();
    }
    errno = ENOSYS;
    return -1;
}

int re4_win_cpu_count(const cpu_set_t* set)
{
    int n = 0;
    for (unsigned i = 0; i < sizeof(set->bits) / sizeof(set->bits[0]); i++) {
        n += __builtin_popcountll(set->bits[i]);
    }
    return n;
}

void re4_win_cpu_op(cpu_set_t* out, const cpu_set_t* a, const cpu_set_t* b, int both)
{
    for (unsigned i = 0; i < sizeof(out->bits) / sizeof(out->bits[0]); i++) {
        out->bits[i] = both ? (a->bits[i] & b->bits[i]) : (a->bits[i] | b->bits[i]);
    }
}

long sysconf(int name)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    switch (name) {
    case _SC_PAGESIZE:
        return (long) si.dwPageSize;
    case _SC_NPROCESSORS_CONF:
    case _SC_NPROCESSORS_ONLN:
        return (long) si.dwNumberOfProcessors;
    default:
        errno = EINVAL;
        return -1;
    }
}

// Thread affinity (re4_cpu_info.h): `pid` 0 or the process id is the calling thread, another number a
// thread id (re4_win_thread_id); the processors of the first processor group (up to 64).
static HANDLE affinityThread(int pid, bool* own)
{
    *own = pid == 0 || (DWORD) pid == GetCurrentProcessId() || (DWORD) pid == GetCurrentThreadId();
    if (*own) {
        return GetCurrentThread();
    }
    return OpenThread(THREAD_SET_INFORMATION | THREAD_QUERY_INFORMATION, FALSE, (DWORD) pid);
}

int sched_getaffinity(int pid, size_t size, cpu_set_t* set)
{
    (void) size;
    bool own;
    HANDLE h = affinityThread(pid, &own);
    DWORD_PTR process = 0, system = 0;
    if (!h || !GetProcessAffinityMask(GetCurrentProcess(), &process, &system)) {
        errno = ESRCH;
        return -1;
    }
    // the thread's mask: set it to the process's and back (Windows has no plain query)
    DWORD_PTR mask = SetThreadAffinityMask(h, process);
    if (mask) {
        SetThreadAffinityMask(h, mask);
    }
    if (!own) {
        CloseHandle(h);
    }
    if (!mask) {
        errno = EINVAL;
        return -1;
    }
    memset(set, 0, sizeof(*set));
    set->bits[0] = (unsigned long long) mask;
    return 0;
}

int sched_setaffinity(int pid, size_t size, const cpu_set_t* set)
{
    (void) size;
    bool own;
    HANDLE h = affinityThread(pid, &own);
    if (!h) {
        errno = ESRCH;
        return -1;
    }
    DWORD_PTR done = set->bits[0] ? SetThreadAffinityMask(h, (DWORD_PTR) set->bits[0]) : 0;
    if (!own) {
        CloseHandle(h);
    }
    if (!done) {
        errno = EINVAL;
        return -1;
    }
    return 0;
}

int sched_getcpu(void)
{
    return (int) GetCurrentProcessorNumber();
}

void re4_win_library_region(uintptr_t address, uintptr_t* begin, uintptr_t* end, const char* prefix)
{
    *begin = *end = 0;
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void*) address, &mbi, sizeof(mbi)) || mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE ||
        (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {
        return;
    }
    wchar_t wide[MAX_PATH];
    char name[MAX_PATH * 3];
    if (!GetModuleFileNameW((HMODULE) mbi.AllocationBase, wide, MAX_PATH) ||
        !WideCharToMultiByte(CP_UTF8, 0, wide, -1, name, sizeof(name), 0, 0)) {
        return;
    }
    const char* file = strrchr(name, '\\');
    file = file ? file + 1 : name;
    if (strncmp(file, prefix, strlen(prefix)) != 0) {
        return;
    }
    *begin = (uintptr_t) mbi.BaseAddress;
    *end = *begin + mbi.RegionSize;
}

}  // extern "C"

// Sleeps with sub-millisecond precision for the platform layer (vi.cpp waits for the next retrace
// with nanosleep): winpthreads sleeps with Sleep(), whose steps are 1 to 15.6 ms. A high-resolution
// waitable timer (Windows 10 1803+) brings the thread back close to the time, the rest is waited out
// on the performance counter (re4_win_sleep_ns).
namespace {
long long perfNow()
{
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (long long) ((double) t.QuadPart * 1e9 / (double) freq.QuadPart);
}
void sleepNs(long long ns)
{
    if (ns <= 0) {
        return;
    }
    const long long until = perfNow() + ns;
    static thread_local HANDLE timer = [] {
        HANDLE h = CreateWaitableTimerExW(0, 0, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                          TIMER_ALL_ACCESS);
        return h ? h : CreateWaitableTimerExW(0, 0, 0, TIMER_ALL_ACCESS);
    }();
    const long long spin = 300000;  // the last 0.3 ms on the counter
    if (ns > spin && timer) {
        LARGE_INTEGER due;
        due.QuadPart = -(ns - spin) / 100;  // relative, in 100 ns
        if (SetWaitableTimer(timer, &due, 0, 0, 0, FALSE)) {
            WaitForSingleObject(timer, INFINITE);
        }
    }
    while (perfNow() < until) {
        YieldProcessor();
    }
}
}  // namespace

extern "C" void re4_win_sleep_ns(long long ns)
{
    sleepNs(ns);
}

// The calling thread's processor time in ns, from its cycle count (QueryThreadCycleTime) and the
// cycles per ns measured once against the performance counter.
extern "C" long long re4_win_thread_cpu_ns(void)
{
    static double cyclesPerNs = [] {
        ULONG64 c0 = 0, c1 = 0;
        long long t0 = perfNow();
        QueryThreadCycleTime(GetCurrentThread(), &c0);
        while (perfNow() - t0 < 20000000LL) {  // 20 ms of work
            YieldProcessor();
        }
        QueryThreadCycleTime(GetCurrentThread(), &c1);
        long long t1 = perfNow();
        double r = (double) (c1 - c0) / (double) (t1 - t0);
        return r > 0.1 ? r : 1.0;
    }();
    ULONG64 cycles = 0;
    QueryThreadCycleTime(GetCurrentThread(), &cycles);
    return (long long) ((double) cycles / cyclesPerNs);
}

extern "C" int re4_win_region(uintptr_t address, uintptr_t* begin, uintptr_t* end, int* readable)
{
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery((void*) address, &mbi, sizeof(mbi)) || mbi.State == MEM_FREE) {
        return 0;
    }
    *begin = (uintptr_t) mbi.BaseAddress;
    *end = *begin + mbi.RegionSize;
    *readable = mbi.State == MEM_COMMIT && !(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD));
    return 1;
}

// The game's host thread on a stack from the window (core_api.cpp gameThread): the thread's own
// stack lies above 4 GB on Windows, and the game keeps addresses of its locals in 32 bits.
extern "C" void re4_win_run_on_stack(void* top, void* bottom, void (*fn)(void*), void* arg);

namespace {
struct GameRun {
    int (*entry)(void);
    int result;
};
void runGame(void* arg)
{
    GameRun* run = (GameRun*) arg;
    run->result = re4_os_run(run->entry);
}

// Files are binary (no CR/LF translation), as on POSIX: the memory card, the saves, the logs.
struct BinaryFiles {
    BinaryFiles()
    {
        _set_fmode(_O_BINARY);
    }
} gBinaryFiles;
}  // namespace

extern "C" int re4_win_run_game(int (*entry)(void))
{
    const unsigned long size = 8u << 20;
    char* stack = (char*) re4_window_map(size, PROT_READ | PROT_WRITE);
    GameRun run = {entry, 1};
    if (!stack) {
        re4_log("core: no room for the game thread's stack below 4 GB");
        return 1;
    }
    re4_win_run_on_stack(stack + size, stack, runGame, &run);
    munmap(stack, size);
    return run.result;
}

#endif  // _WIN32
