/* re4_host.exe: Windows launcher of the whole-program port (desktop port), the counterpart of
 * host/loader.c. Windows keeps its own memory (heaps, stacks, system libraries) above 4 GB, so the
 * window 0x80000000..0xFFFFFFFF is free at the start and nothing has to be reserved first; MEM1 is
 * mapped by the platform (re4_mem1_init), the core libraries load at their fixed bases
 * (CMakeLists.txt re4_win_base). This program loads the launcher library libre4_hostlib.dll (host/
 * main.cpp: the checks and the PC test runs) from its own folder, with the module libraries in
 * modules\, and passes the arguments as UTF-8. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>

typedef int (*HostMain)(int, char**);

int wmain(int argc, wchar_t** wargv)
{
    wchar_t exe[MAX_PATH];
    DWORD n = GetModuleFileNameW(0, exe, MAX_PATH);
    if (!n || n >= MAX_PATH) {
        fprintf(stderr, "re4_host: cannot find its own path\n");
        return 1;
    }
    wchar_t* slash = wcsrchr(exe, L'\\');
    if (slash) {
        *slash = 0;
    }
    /* the core libraries next to the exe and in modules\ (the module loader opens those by path) */
    SetDllDirectoryW(exe);
    wchar_t lib[MAX_PATH + 32];
    swprintf(lib, MAX_PATH + 32, L"%ls\\libre4_hostlib.dll", exe);
    HMODULE handle = LoadLibraryExW(lib, 0, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!handle) {
        fprintf(stderr, "re4_host: cannot load %ls (error %lu)\n", lib, (unsigned long) GetLastError());
        return 1;
    }
    HostMain hostMain = (HostMain) GetProcAddress(handle, "re4_host_main");
    if (!hostMain) {
        fprintf(stderr, "re4_host: re4_host_main missing in libre4_hostlib.dll\n");
        return 1;
    }
    char** argv = (char**) calloc((size_t) argc + 1, sizeof(char*));
    for (int i = 0; i < argc; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, 0, 0, 0, 0);
        argv[i] = (char*) malloc((size_t) len);
        WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, argv[i], len, 0, 0);
    }
    return hostMain(argc, argv);
}
