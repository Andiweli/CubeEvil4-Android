// Linked into every module library. The SN REL entry points (_prolog in
// st2.cpp, ...) run the constructors listed between the linker-script symbols
// _ctors/_dtors. On ELF the dynamic loader already runs a library's static
// constructors in dlopen, so the module-private lists are empty.
extern "C" {
__attribute__((visibility("hidden"))) void (*_ctors[1])(void) = {0};
__attribute__((visibility("hidden"))) void (*_dtors[1])(void) = {0};

// The static destructors of the module, which the GameCube ran from _epilog
// (_dtors); OSUnlink calls this right after the epilog. Destructors registered
// here do not run again when the library is unloaded later.
#ifdef _WIN32
// Windows: MinGW registers static destructors with atexit, which a DLL's CRT runs only when the DLL
// is unloaded. The module units are built with -fuse-cxa-atexit (CMakeLists.txt), and this file
// gives each module library its own __cxa_atexit / __cxa_finalize, as the C library does on ELF:
// re4_module_finalize runs them right after the epilog, and whatever is left runs when the library
// is unloaded.
void* realloc(void* p, __SIZE_TYPE__ size);
struct Re4AtExit {
    void (*fn)(void*);
    void* arg;
};
__attribute__((visibility("hidden"))) void* __dso_handle = &__dso_handle;
static Re4AtExit* gAtExit;
static int gAtExitCount, gAtExitMax;
__attribute__((visibility("hidden"))) int __cxa_atexit(void (*fn)(void*), void* arg, void* dso)
{
    (void) dso;
    if (gAtExitCount == gAtExitMax) {
        int max = gAtExitMax ? gAtExitMax * 2 : 64;
        Re4AtExit* grown = (Re4AtExit*) realloc(gAtExit, max * sizeof(Re4AtExit));
        if (!grown) {
            return -1;
        }
        gAtExit = grown;
        gAtExitMax = max;
    }
    gAtExit[gAtExitCount].fn = fn;
    gAtExit[gAtExitCount].arg = arg;
    gAtExitCount++;
    return 0;
}
void re4_module_finalize(void)
{
    while (gAtExitCount > 0) {
        gAtExitCount--;
        gAtExit[gAtExitCount].fn(gAtExit[gAtExitCount].arg);
    }
}
__attribute__((destructor)) static void re4ModuleUnload(void)
{
    re4_module_finalize();
}
#else
extern void* __dso_handle;
int __cxa_finalize(void* dso);
void re4_module_finalize(void)
{
    __cxa_finalize(&__dso_handle);
}
#endif
}
