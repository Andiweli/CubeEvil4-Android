/* Windows build (llvm-mingw): the one system call the port asks for by number, the thread id
 * (re4_cpu_info.h ThreadId, watch.cpp), over GetCurrentThreadId (runtime/win_posix.cpp). */
#ifndef RE4_WIN_SYS_SYSCALL_H
#define RE4_WIN_SYS_SYSCALL_H

#define SYS_gettid 186
#define __NR_gettid SYS_gettid

#ifdef __cplusplus
extern "C" {
#endif

long syscall(long number, ...);

#ifdef __cplusplus
}
#endif

#endif
