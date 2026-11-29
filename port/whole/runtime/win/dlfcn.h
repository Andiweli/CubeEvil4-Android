/* Windows build (llvm-mingw): <dlfcn.h> over LoadLibraryExW / GetProcAddress / FreeLibrary
 * (runtime/win_posix.cpp). Paths are UTF-8. A library is always "local" on Windows (each DLL binds
 * its own references at link time), which is what the module loader asks for anyway (RTLD_LOCAL).
 * dladdr names the library and, from its export table, the nearest exported symbol. */
#ifndef RE4_WIN_DLFCN_H
#define RE4_WIN_DLFCN_H

#ifdef __cplusplus
extern "C" {
#endif

#define RTLD_LAZY 0x001
#define RTLD_NOW 0x002
#define RTLD_GLOBAL 0x100
#define RTLD_LOCAL 0x000
#define RTLD_NOLOAD 0x004
#define RTLD_DEFAULT ((void*) 0)

typedef struct {
    const char* dli_fname; /* path of the library (UTF-8; valid until the next dladdr of this thread) */
    void* dli_fbase;       /* its image base */
    const char* dli_sname; /* nearest exported symbol at or below the address, or 0 */
    void* dli_saddr;       /* its address */
} Dl_info;

void* dlopen(const char* path, int flags);
void* dlsym(void* handle, const char* name);
int dlclose(void* handle);
char* dlerror(void);
int dladdr(const void* address, Dl_info* info);

#ifdef __cplusplus
}
#endif

#endif
