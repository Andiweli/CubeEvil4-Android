/* Windows build (llvm-mingw): the part of <sys/mman.h> the platform layer uses, over VirtualAlloc /
 * VirtualFree / VirtualProtect (runtime/win_posix.cpp). Anonymous private memory only. Windows reserves
 * address space in 64 KB steps: fixed addresses must be 64 KB aligned; a partial munmap decommits and
 * keeps the range reserved. */
#ifndef RE4_WIN_SYS_MMAN_H
#define RE4_WIN_SYS_MMAN_H

#include <stddef.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PROT_NONE 0
#define PROT_READ 1
#define PROT_WRITE 2
#define PROT_EXEC 4

#define MAP_SHARED 0x01
#define MAP_PRIVATE 0x02
#define MAP_FIXED 0x10
#define MAP_ANONYMOUS 0x20
#define MAP_ANON MAP_ANONYMOUS
#define MAP_NORESERVE 0x4000
#define MAP_FIXED_NOREPLACE 0x100000

#define MAP_FAILED ((void*) -1)

#define MADV_DONTNEED 4

void* mmap(void* addr, size_t length, int prot, int flags, int fd, off_t offset);
int munmap(void* addr, size_t length);
int mprotect(void* addr, size_t length, int prot);
int madvise(void* addr, size_t length, int advice);

#ifdef __cplusplus
}
#endif

#endif
