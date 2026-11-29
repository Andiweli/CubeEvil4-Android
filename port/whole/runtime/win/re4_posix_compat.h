/* Windows build (llvm-mingw): POSIX names the port's own code (not the game's) uses that mingw-w64
 * spells differently or lacks. Included first into every unit of the platform layer, the glue and
 * the PC checks on Windows (CMakeLists.txt RE4_WIN_COMPAT); runtime/win_posix.cpp has the functions.
 * Files are binary everywhere (win_posix.cpp sets the C runtime's default mode), paths are UTF-8
 * (the programs' manifests set the process code page to UTF-8). */
#ifndef RE4_POSIX_COMPAT_H
#define RE4_POSIX_COMPAT_H
#ifdef _WIN32

#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <string.h>
#include <time.h>

#ifndef O_CLOEXEC
#define O_CLOEXEC _O_NOINHERIT
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0 /* open() of a folder fails on Windows; the callers skip that sync then */
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* pread / pwrite at an offset (ReadFile / WriteFile with an OVERLAPPED offset) */
ssize_t pread(int fd, void* data, size_t length, off_t offset);
ssize_t pwrite(int fd, const void* data, size_t length, off_t offset);
/* rename that replaces an existing target, as POSIX does (MoveFileExW); the port's callers use it
 * through RE4_RENAME (a macro named rename would break std::filesystem) */
int re4_win_rename(const char* from, const char* to);

static inline int fsync(int fd)
{
    return _commit(fd);
}

static inline int setenv(const char* name, const char* value, int overwrite)
{
    if (!overwrite && getenv(name)) {
        return 0;
    }
    return _putenv_s(name, value) == 0 ? 0 : -1;
}

static inline int unsetenv(const char* name)
{
    return _putenv_s(name, "") == 0 ? 0 : -1;
}

static inline struct tm* localtime_r(const time_t* t, struct tm* out)
{
    return localtime_s(out, t) == 0 ? out : 0;
}

static inline struct tm* gmtime_r(const time_t* t, struct tm* out)
{
    return gmtime_s(out, t) == 0 ? out : 0;
}

static inline time_t timegm(struct tm* tm)
{
    return _mkgmtime(tm);
}

#ifdef __cplusplus
}
#endif

/* Thread and processor queries (re4_cpu_info.h): affinity is not set on Windows (sched_*affinity
 * fail, the callers keep the default), the id of the calling thread, the processor it runs on. */
typedef struct {
    unsigned long long bits[16];
} cpu_set_t;
#define CPU_SETSIZE 1024
#define CPU_ZERO(s) memset((s), 0, sizeof(cpu_set_t))
#define CPU_SET(c, s) ((s)->bits[(c) / 64] |= 1ull << ((c) % 64))
#define CPU_CLR(c, s) ((s)->bits[(c) / 64] &= ~(1ull << ((c) % 64)))
#define CPU_ISSET(c, s) (((s)->bits[(c) / 64] >> ((c) % 64)) & 1)
#define CPU_EQUAL(a, b) (memcmp((a), (b), sizeof(cpu_set_t)) == 0)
#define CPU_COUNT(s) re4_win_cpu_count(s)
#define CPU_OR(d, a, b) re4_win_cpu_op((d), (a), (b), 0)
#define CPU_AND(d, a, b) re4_win_cpu_op((d), (a), (b), 1)
/* sysconf: processor count and page size only */
#define _SC_PAGESIZE 30
#define _SC_PAGE_SIZE _SC_PAGESIZE
#define _SC_NPROCESSORS_CONF 83
#define _SC_NPROCESSORS_ONLN 84

#ifdef __cplusplus
extern "C" {
#endif
int re4_win_thread_id(void);
int re4_win_cpu_count(const cpu_set_t* set);
void re4_win_cpu_op(cpu_set_t* out, const cpu_set_t* a, const cpu_set_t* b, int both);
long sysconf(int name);
int sched_getaffinity(int pid, size_t size, cpu_set_t* set);
int sched_setaffinity(int pid, size_t size, const cpu_set_t* set);
int sched_getcpu(void);
/* the readable region of the library `prefix`* (UTF-8 file name) that `address` lies in, else 0..0 */
void re4_win_library_region(uintptr_t address, uintptr_t* begin, uintptr_t* end, const char* prefix);
/* the game's host thread: `entry` through re4_os_run on a stack from the window below 4 GB */
int re4_win_run_game(int (*entry)(void));
/* a sleep of `ns` with sub-millisecond precision (winpthreads' nanosleep has 1-15.6 ms steps) */
void re4_win_sleep_ns(long long ns);
/* the region `address` lies in ([*begin, *end), *readable): 0 when the address space there is free */
int re4_win_region(uintptr_t address, uintptr_t* begin, uintptr_t* end, int* readable);
#ifdef __cplusplus
}
#endif

#define RE4_RENAME re4_win_rename
/* mkdir(path, mode): Windows has no permission bits */
#define mkdir(path, mode) _mkdir(path)

#endif
#endif
