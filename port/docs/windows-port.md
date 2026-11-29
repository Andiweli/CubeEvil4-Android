# Windows port (desktop, Windows 10/11 x64)

Branch `windows` (worktree `E:\Development\Android\RE4-winport`), since 29.11.2026. Owner's decisions (29.11.2026):
Windows before macOS; the core cross-built from WSL with llvm-mingw; one SDL3 + Dear ImGui desktop shell with the
Vulkan renderer, reusable for a later macOS version; an unsigned ZIP to start. Feasibility study:
`E:\Development\Android\reports\ports-2026-11-29\windows.md`.

## The core on Windows

Built like the Linux x86_64 core (64 bit, way A), with `port/whole/cmake/windows-x86_64.cmake`:

```
cmake -S port/whole -B port/build/whole-win64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=$PWD/port/whole/cmake/windows-x86_64.cmake
ninja -C port/build/whole-win64
```

llvm-mingw (github.com/mstorsjo/llvm-mingw, ucrt, ubuntu x86_64; Apache-2.0 with LLVM exception, mingw-w64 runtime
ZPL/public domain) unpacked in `~/win-tools` (or `RE4_LLVM_MINGW`). Output: `re4_host.exe`, `libre4_hostlib.dll`,
`libre4_main.dll`, `libre4_platform.dll`, `modules\libre4_<mod>.dll` (114 + 3 test libraries). They need
`libc++.dll`, `libunwind.dll` and `libwinpthread-1.dll` from llvm-mingw next to the exe.

| Linux / Android | Windows |
|---|---|
| ELF, Itanium C++ ABI | PE/COFF, Itanium C++ ABI (MinGW), `-mno-ms-bitfields` (GCC's bitfield layout); `long` is 4 bytes (LLP64): of 1324 game structures only `DbModState` differs from Linux x86_64 (patch 0072 tests `sizeof(long)`) |
| the loader keeps the window free (host/loader.c), Android places libraries with `android_dlopen_ext` | Windows keeps its own memory above 4 GB; MEM1 and `re4_window_map` (0x83000000..0xC0000000, VirtualQuery/VirtualAlloc) as on Android; the core libraries at fixed bases 0xC0000000+ (`re4_win_base` in CMakeLists.txt, `--disable-dynamicbase`), `libre4_hostlib.dll` at 0xE8000000 |
| stack switch: ucontext / Boost.Context | `runtime/win_context.S` (`RE4_WIN_STACKS`): the game's stacks from the window, the TEB's stack bounds follow each switch (Windows fibers put their stacks above 4 GB) |
| trampolines, `nm`/`readelf` in `whole_link_plan.py` | `--arch win64`: Microsoft x64 trampolines, `llvm-nm`/`llvm-objdump`, `-exclude-symbols` instead of `.hidden` |
| `-Bsymbolic`, version script | `--export-all-symbols`; the libraries link **data import libraries** (`port/tools/win_data_implib.py`): every cross-library reference is patched to the real address at load (runtime pseudo-relocations), so a function has one address in the process as on ELF (else the game's function pointer comparisons across libraries fail, e.g. potato.cpp) |
| `__cxa_finalize` runs a module's static destructors at OSUnlink | module units built with `-fuse-cxa-atexit`, `runtime/module_crt.cpp` has each module's own `__cxa_atexit` / finalize |
| POSIX | mingw-w64 brings pthreads, `clock_gettime`, `unistd.h`, `dirent.h`; the rest: `runtime/win/` (`sys/mman.h`, `dlfcn.h`, `execinfo.h`, `fnmatch.h`, `sys/syscall.h`, `re4_posix_compat.h` force-included into the port's own code) and `runtime/win_posix.cpp`; files binary by default, the memory card file shared for deleting (`host_file.cpp`), sub-millisecond sleeps for the retrace (`re4_win_sleep_ns`, high-resolution waitable timer), thread processor time from the cycle counter |
| crash handler: signals | vectored exception handler (host/main.cpp); `TerminateProcess` at the end (the game's static destructors must not run) |
| the checks' temp files in `/tmp` | `tmp\` beside the run (`RE4_TEST_TMP`) |

## Checks (29.11.2026, Windows 11, Ryzen 7 5700X)

In `E:\Development\Android\builds\windows\core`: `re4_host.exe --self-test` (trampolines ok), `--check-modules`
(114 modules, 0 unresolved imports, 48 stubs), `--runtime-test` (0 failed; "library gaps" not on Windows),
`--core-test` (0 failed). Game run with the debug discs (`--data \\wsl.localhost\Ubuntu\home\astuermer\re4-kern\disc`,
the r100 check's environment): title, debug start, r100, opening events, map, room module swap, 3000 frames, no
crash; logic 1.8 ms, drawing 9.4 ms per frame (GX decode, no renderer yet).

## Next

SDL3 + Vulkan shell (pictures of the window and menus for the owner first), audio, input, disc import, menus.
