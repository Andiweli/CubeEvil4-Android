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

## The desktop shell (port/desktop)

`CubeEvil4.exe`, cross-built in WSL as well (`port/desktop/CMakeLists.txt`; SDL3 3.4.20 from its mingw release,
Vulkan headers, Khronos GLES/KHR headers for the renderer's types, glslang from the NDK sources):

- the app's Vulkan renderer unchanged but for `RE4_VK_DESKTOP` (the window's surface from `src/vk_surface_win32.cpp`,
  `vulkan-1.dll`); GLES stays an Android renderer (`src/gx_desktop.cpp`)
- the core in the same process (`re4_core_reserve`, `re4_core_start`, GX chunks, sound into an SDL audio stream), the
  app's defaults (`RE4_DEBUG_HUD=0`, `RE4_ROOM_MENU=0`), shader/pipeline cache beside the exe, the depth map
- `src/input.cpp`: the app's ActionMap, CoreInput's triggers and sticks, the captured mouse (aim, camera, wheel zoom,
  pointer in the game's menus); `tests/input_test.cpp` checks the mapping rules
- `src/disc_import.cpp`: the app's GameCubeDisc / DiscInstaller / RVZ import (`--import-disc N IMAGE`)
- `res/`: icon, version, manifest (UTF-8 code page, per-monitor DPI, long paths)
- `package.sh`: the test folder `builds/windows/CubeEvil4-<version>-windows-x64` with licences and README (it
  refuses a folder that holds `settings.ini` or `data\`: someone played from it)

### Menus (29.11.2026, pictures approved by the owner: `builds/windows/design`, "Ja passt alles")

Dear ImGui 1.93.0 (MIT, source release in `~/win-tools/imgui-1.93.0`, `RE4_IMGUI`) with its SDL3 and Vulkan
backends, drawn into the renderer's screen pass: `GxRenderer::SetUiHook` / `GetVkHandles` (gx_gl.h; Vulkan only,
Android draws no hook and is unchanged). `src/ui.cpp`:

- **setup** at the first start (or after "Import other discs at the next start"): the two images (file dialog, drag
  and drop of images or a folder, `InspectDisc`), the data folder (the user folder `%APPDATA%\CubeEvil4` by default,
  portable beside the exe, another one), a new memory card or `.gci` files to take over (imported once the game has
  its card), then the import on a thread of its own and the ready list
- **options** over the paused game (`re4_core_pause`): F1 or SELECT (BACK/VIEW/SHARE); a sidebar (Continue, Graphics,
  Picture and window, Controls, Audio, Cheats & Mods, Discs and data, Language, Source and updates, Save report,
  Quit); arrow cells, switches and sliders as in the app; up/down choose, left/right change, Enter/A switch, Esc/B
  back, LB/RB or Page Up/Down the page. The settings go to the renderer and the core with the app's setters
  (`ApplySettings`); MSAA and the texture filter at the next start (`GxOptions` before Init); the internal resolution
  with `RescaleHalves`; the picture formats 16:9, 4:3 (GC), 4:3, Stretched, Native as the app's `drawGx`
  (`minimap_view.h`)
- **button mapping**: the app's ActionMap for controller (X, Y, LB, RB, L3, R3 free) and keyboard/mouse (every key
  but the arrows, Enter, Backspace, F1, F11); a key taken from another action swaps; Fire/Reload/Slash change their
  second key
- **error report**: the shell's and the core's log tails and the settings into `<data>\reports\CubeEvil4-report-<time>.txt`

Esc stays the game's START (pause, skip) as in the app; F1/SELECT open the options (the approved picture showed
"F1 / Esc", the app's behaviour kept).

`src/settings.cpp`: `settings.ini` (key=value) in the user folder, or beside the exe when portable (its presence
there makes the run portable). `CubeEvil4.log`, `CubeEvil4-core.log` beside it; the shader cache in the data folder,
saved at Quit (`GxRenderer::Release`).

**Texts** (`src/text.cpp`): English the source, the language follows Windows (or the options), English fallback.
`tools/gen_strings.py` makes a C++ table at build time from the app's `strings_ingame.xml` (reused as they are) and
`res/strings/values*/strings_desktop.xml` (the PC's own `desk_*` texts, all 11 languages) and checks them like
`check_translations.py` (`gen_strings.py --check`). Dear ImGui shapes no scripts: `src/text_shape.cpp` joins Arabic
(presentation forms B, lam-alef) and orders it right to left (the sidebar moves to the right), and puts Devanagari's
short i before its consonant (conjuncts are drawn with a visible virama: not shaped). Fonts: Segoe UI with Segoe UI
Symbol, Nirmala UI, Microsoft YaHei, Arial merged (Windows' own fonts, glyphs loaded as needed).

Checks (29.11.2026, RTX 4060, portable test folder `builds/windows/uitest`): setup with the EU ISOs (dropped
folder via `RE4_SETUP_DISC1`), import of both discs, "Start game" to the title (German from Windows), options open
and close with F1/Esc, a key changed (saved), Arabic shown, 4:3 (GC) applied, report saved, Quit with the pipeline
cache saved (219 KB at the next start), new game to r100 and Leon walking with the keyboard; `input_test` 23/23.
Not checked: a controller in the menus, Hindi and Chinese on screen, the `.gci` import/export, full screen.

Setup fix (owner's test of b1574593: whatever was chosen, only Disc 1 got filled): an RVZ said no disc number (its
header was read only after the unpacking), so every RVZ went to the Disc 1 row, and the RVZ reader's `open()` read in
text mode on Windows ("The RVZ file is damaged (tables)"). Now the disc number comes from the RVZ header (the disc's
first 0x80 bytes), an image without a number goes to the row it was chosen in, files open binary (`_set_fmode`).
PC checks of the setup: `RE4_SETUP_DISC1` / `RE4_SETUP_DISC2` (images given beforehand), `RE4_SETUP_DIALOGS=21`
(the real file dialog of row 2, then row 1, opens by itself; filled from outside), `RE4_SETUP_AUTO=1` (Next, Set up,
Start game pressed after 3 s on their page).
The RVZ reader (`android-decomp/.../disc_rvz.cpp`, the same source as the app, zstd and stored groups as there;
bzip2/LZMA refused with their own message) now names what failed in "The RVZ file is damaged (...)": the table or
group, and a read past the file end, a short read, or zstd's own error. Checked 29.11.2026: `rvz_check` 0 failed
(Linux), NDK syntax check both ABIs; on the PC both US RVZ from a folder with umlauts (`Prüfung Ä ö`) through the real
dialogs (Disc 2 first), unpacked, imported, game started; a cut RVZ names "group 237: lies past the end of the file".

## Feature parity with the Android app (30.11.2026, owner: "alle fehlenden Funktionen")

Inventory of the app's in-game menu (CoreMenu.java) against the Windows options; the same core setters as the app
(`core_mode.cpp` drawGx, `CoreBridge`), no own game logic.

Already on Windows: picture format, internal resolution (fixed), upscaler, MSAA/FXAA, texture filter, sharper menu
text, depth of field + focus, lens flares, bloom, sharpen, CRT, colour, TV filter, music/effects volume, button mapping,
mouse sensitivity, invert, aim speed, auto aim, always run, vibration on/off, infinite health/ammo, one-hit kill,
automatic QTEs, game language (EU), .gci import/export, discs again, save report.

Bugs found by the inventory (fixed with the parity work): the aim word (`re4_core_set_aim`) was sent without far
camera, FoV, health bars, stack items, bloody mode, rapid fire, parry and the merchant bits (each apply switched them
off); the cheat word masked to `& 15`; real-time shadows only on the renderer side (the core's Potato bits 5/6 missing);
the view-distance table (35/50/75/100/150 instead of the app's Normal 100, Medium 65, Short 50, None 35, Far 160);
bloom not held off with Potato switches.

Missing, to build (Android item → core call):
- Home: instant save Save/Load (`re4_core_instant`).
- Display/view: minimap + treasures (`room_outline`/`room_pickups`, overlay), information HUD (FPS, Hz, time), skip
  intro (`RE4_SKIP_INTRO`), photo mode (`photo_mode`/`photo_input`), retro pixel filter (`SetPsx`), field of view and
  far camera (aim word), laser colour (setter there, no widget).
- Controls: gentler QTEs, rapid fire, knife parry, move and aim, quick weapon switch (+ grenades, number keys / next),
  reload without aiming, turn Leon with the mouse + turn speed, stick dead zone and range, controller aim with the
  right stick, alternate controls, latch L/R and B.
- Performance: Potato switches (weather, special effects, particles, shadows & light), frame skip Off/Auto/Normal/
  Aggressive, 60 FPS, even frame pacing.
- Audio: mute switches.
- Cheats & Mods: player character (Ada, HUNK, Krauser, Wesker, with the warning), costumes (Leon's jacket, special),
  invisibility, steady aim, random items, random enemies, more enemies, enemy health bars, bloody mode, stack items,
  all weapons / tune-ups at the merchant, one-shot buttons (Killer7, Handcannon, Chicago Typewriter, Rocket Launcher,
  Mine Thrower, Matilda, attaché case XL, +1,000,000 PTAS, unlock extra games, refill ammo); HD texture packs and
  language packs.
- Management: player data .zip export, delete all data, clear shader cache.

Left out on Windows (no sense on a PC): touch controls, button style, touch aim, knife by swipe, gyro, the vibration
target (device/controller), RetroTouch, force controller detection, renderer GLES/Vulkan choice, merge draws and vertex
ring (GLES only), display resolution (Android surface size), performance cores, save bandwidth (tile GPUs), the APK
update button, share/send report, R3 capture, performance profiles and benchmark (the internal resolution is chosen
directly; "Dynamic" resolution needs the benchmark's caps).

Round 1 (30.11.2026, owner "Ja passen" to the pictures in builds/windows/ui-built/parity): instant save page, the
Performance page (Potato switches, frame skip Off/Auto/Normal/Aggressive, 60 FPS with `GxRenderer::Interpolate` and
the app's `ChunkRate`/`AutoSkip`), the controls (alternate controls, latches, parry, rapid fire, quick weapon with
1..9 and next/previous weapon, gentler QTEs, reload without aiming, Leon turned by the mouse, right-stick aim, stick
dead zone and range, move and aim, far camera, FoV, laser colour), retro pixel filter, Information HUD, skip intro,
mute switches and the whole cheat page; the bugs above fixed. Checked on the PC (US RVZ data, a new game by the core's
`RE4_PAD_SCRIPT`): instant save and load (the HUD's play time back to the saved 5:13), +1,000,000 PTAS done, 60 FPS
("30 FPS (Spiel) · 60 FPS (Bild)"). PC checks: `RE4_TEST_OPTIONS=PAGE@SECONDS`, `RE4_TEST_SCROLL`,
`RE4_TEST_INSTANT_UI=save|load`, `RE4_TEST_CHEAT_UI=N`. Not checked: a controller, the mouse's turn, frame skip at work.

Round 2 (30.11.2026, owner "Ja, passt" to the pictures): the minimap with treasures and items (`src/minimap.cpp`,
the app's `minimap_view.h`, the renderer's overlay), photo mode (`src/photo.cpp`: P / L3 / the options' button, the
app's keys and overlay), HD texture packs (one pack copied into `data\textures\pack.c4tex`, the app's `tex_pack.cpp`),
language packs (`src/langpacks.cpp` with the app's `language_pack.cpp`/`language_pack_zip.cpp`: ZIP or folder into
`data\language\packs\<id>`, chosen as a game language: `RE4_LANGUAGE_PACK*` at the start, `re4_core_restart_game`
with 0x200 | 0x100 | id << 12), the player data ZIP in the app's PlayerBackup form (manifest, memory-card/*.gci, the
instant save; no RetroTouch, no settings: `desk_card_help`), its import with the .gci files, Delete All Data and
Clear shader cache (each at the next start, the program restarts itself). Checked on the PC: the minimap in r100,
photo mode on with its overlay, the 256 texture pack imported and on, the PortugueseBR pack with the EU discs (the
title "COMEÇAR / CARREGAR / OPÇÕES"), the ZIP export (valid, the system file and the instant save), Delete All Data
(a new formatted card), Clear shader cache. PC checks: `RE4_TEST_PHOTO=SECONDS`,
`RE4_TEST_UI_ACTION=texpack:FILE|langpack:FILE|langchoose:ID|exportzip:FOLDER|wipe|shaders`. Not checked: the ZIP
import back, a language pack's refusal on screen, the free photo camera moving, the texture pack seen in a room.

Crash at the door r100 -> r101 (owner's report 30.11.2026, 1.2.1 ZIP): `captureModel` (runtime/core_bridge.cpp, the
snapshot of every game frame) read a model's parts list while r100 was torn down. The pointer checks of the runtime
(`inMem1`, `word`, `objSlot` in core_bridge.cpp, `inMem1` in dof.cpp, `live` in instant_game.cpp, minimap.cpp and
state_trace.cpp, `inArray`, module_loader.cpp's window check) cast pointers to `unsigned long`: 32 bits on Windows
(LLP64), so a stale pointer with high bits (0x1_8000xxxx) passed as MEM1 (WER: libre4_main.dll +0x1b66d6 / +0x1b6a26,
both in captureModel). Now `uintptr_t` (the same type on Linux and Android, where `unsigned long` is pointer-wide:
armeabi-v7a 32/32, arm64 64/64 - no bug there). Also: the shell set `RE4_LOG_FILE`, which the core never reads, so no
core log was written; now `re4_log_file` (CubeEvil4-core.log beside CubeEvil4.log). `RE4_TEST_DOORS` also lists a
room's door areas ("door area: r100 area 0 -> r101"; for `RE4_TEST_PLACE` "area=N"). Checked on the PC (debug discs,
the owner's settings: minimap, 60 FPS, shadows): the 1.2.1 ZIP crashes at r100's door area 0 (WER the same function),
the fixed build goes r100 -> r101 -> r103 (r101's door to r102 is locked in the game until its key); Windows checks
0 failed; the Android core builds on both ABIs (stubs as expected).

1.2.2 (30.11.2026; workthread-122 at 71e081f1 merged, aa90f86c; owner "Ja passt" to the pictures in
`builds\windows\ui-built\hud-temp-battery`): the Information HUD's temperature and battery as in the app
(`src/hud_sensors.cpp`, `Ui::Hud`'s extra parts; both off until ticked, settings `hudTemperature` / `hudBattery`). What a
normal program reads on Windows: the graphics card's temperature through NVIDIA's NVML (`nvml.dll` from the driver,
System32 or NVIDIA Corporation\NVSMI, loaded at run time; yellow 10 degrees before the card's slowdown threshold, red
at it; 78 / 88 when the driver gives none), else the ACPI thermal zones Windows reports as a performance counter
("Thermal Zone Information", pdh.dll; shown as "CPU", yellow from 85, red from 95 or while "% Passive Limit" is under
100); neither: left out, one log line. AMD (ADLX) and Intel (IGCL) are not read (no such card to test here). The
battery: GetSystemPowerStatus (none: left out); °F where Windows' measurement system is the US one. Read on a thread
of its own every 2 s while shown. PC checks: `RE4_TEST_BATTERY=PERCENT[,plugged]`. Help text `desk_hud_temperature_help`
(11 languages). Also from 1.2.2 for the shell: the controller's right stick turns Leon with "Turn Leon with mouse"
(no weapon ready, `Input::StickTurn`, 3 radians a second times the turn speed), the next / previous weapon's key is
not taken while it is the second key of a held combination (`ActionMap::SecondOfHeld`, tests/input_test.cpp), a
combination does not follow its first action onto its own second key, and 60 FPS on monitors faster than 60 Hz: the
in-between picture presented round(Hz / 60) times (FIFO: each present one refresh; 2 at 120 / 144 Hz, 3 at 165,
4 at 240), at 85..95 / 150 Hz an even 30 (the app's "Even frame pacing"), a log line per rate ("60 FPS pacing").
Checked on the PC (RTX 4060, 60 Hz monitor): GPU temperature and the test battery in the HUD, DE / EN; Windows checks 0
failed, Android core both ABIs. Not checked: the pacing at 90 / 120 / 144 Hz, a real battery, the ACPI zones, a
controller's right stick.

1.2.2, shadow hair (30.11.2026; master 6f5f074e merged): the figures' hair, fur and lashes cast real-time shadows,
cut to their texture's alpha (gx_core / gx_vk, the same files as Android; nothing of the shell changed). Checked on the
PC: `gx_gl_check` GLES and Vulkan (lavapipe, WSL `~/re4-win/port/build/app-host-vk`) 0 failed, Windows checks 0
failed; from the extracted ZIP (debug discs, r100, RTX 4060) `RE4_GX_SHADOW_TIME=1`: "14 cut parts (6222 corners, 28
drawn), 2 light(s)", no crash. Not checked: the shadow's look on Windows (no picture with Leon's shadow in view).

1.2.2, neck break (01.12.2026; master 22264894 merged as 77093364, GitHub issue 401): the cheat "Neck break (HUNK)"
on the Cheats & Mods page under ENEMIES AND WORLD beside "Bloody mode" (the app's texts and help line, 11 languages),
settings key `neckBreak`, off by default, sent with every settings apply (`re4_core_set_neck_break`; a test's
`RE4_NECK_BREAK` wins, as in CoreActivity). Checked on the PC from the extracted ZIP (debug discs, r103, switch on in
settings.ini, `RE4_TEST_STUN="free+90:12"` (r103's Ganados are 0x12), A pressed): HUNK's three entries read from
em/em60.drs, the Ganado 1200 -> 0 in 2/0x15, dead after 130 frames, Leon free after 77 frames, 0 "Invalid Seq" /
"Illegal SE"; the menu entry in German (builds\windows\ui-built\neck-break). Windows checks 0 failed (runtime-test's
real-clock vsync check failed once under load, passed twice after), Android core both ABIs 0 failed. Not checked: the
sounds heard, a real controller's A, the help line shown.

## 1.2.3: 60 FPS even on monitors faster than 60 Hz

A user's report (1.2.2, RTX 4080, 180 Hz, 2560 x 1440 fullscreen): the camera choppy at 60 FPS, also with V-Sync
forced in the NVIDIA control panel; the log "each in-between picture 3 refreshes". The cause: each chunk went out 4
times (the in-between picture 3, the game's picture once) for its 6 refreshes, so the queue was empty before the next
chunk and the game's picture stayed until that chunk came: 2, 3 or 4 refreshes by turns as the chunks' arrival varied
by a few ms (a refresh at 180 Hz is 5.6 ms). Besides, the shell never handed the core the monitor's vblanks (the app
does, Choreographer), so the core ran on the NTSC clock (29.97 a second) against the monitor's 30.

- `src/vblank.cpp` (`VBlankFeed`): a thread waits for each vblank of the window's monitor (DXGI
  `IDXGIOutput::WaitForVBlank`, part of Windows, `dxgi` linked) and hands its CLOCK_MONOTONIC time to
  `re4_core_vsync`; the core's fields then lock to the monitor where a field is 1..4 refreshes (60, 120, 180, 240 Hz)
  or two fields an odd number (90, 150 Hz), as on Android. Log: "vblanks of \.\DISPLAYn for the game's fields
  (DXGI)". `RE4_VBLANKS=0` leaves it out (A/B).
- `src/display_pacing.h` (`DisplayPacing`, replaces 1.2.2's SixtyPacing): with 60 FPS each chunk's presents fill its
  time on the screen (`Refreshes(fields)`: 6 at 180 Hz), half the in-between picture, the rest the game's picture; the
  FIFO queue stays ahead and the monitor sets the rhythm. 90 / 150 Hz: an even 30 (60 FPS paused there, as 1.2.2).
  144 / 165 Hz (2.4 / 2.75 refreshes a field, not lockable): the fractions carried, a regular 2 / 3 pattern; 60 a
  second cannot be even there on a fixed rate (120 or 240 Hz can). Without 60 FPS each picture once, as before.
- `ChunkPhase`: "60 FPS pacing check" every 10 s while 60 FPS is on: the chunks' mean interval and their place after a
  vblank (circular mean, spread).
- `tests/pacing_test.cpp`: the counts per rate, and a model of the swapchain (FIFO, 3 images, arrival +-3 / 8 ms):
  1.2.2 at 180 Hz shows the game's pictures 2 / 3 / 4 refreshes (100 / 335 / 104 of 539, the report), 1.2.3 each 3;
  120 / 240 Hz 2 + 2 / 4 + 4, 60 Hz 1 + 1.

Checked on the PC (RTX 4060, 60 Hz monitor, debug discs, r100, portable `builds\windows\pacetest`): vblanks from
DXGI, the chunks 33.33 ms apart (2 x 16.67) with them against 33.37 ms without (`RE4_VBLANKS=0`, the NTSC clock),
their place after the vblank steady once locked; the HUD "30 FPS (Spiel) · 60 FPS (Bild) · 60 Hz"; pacing_test
passed (Windows and WSL). Not checked: a monitor above 60 Hz (none here), G-Sync / FreeSync, the 144 / 165 Hz
pattern on a real monitor. With G-Sync the filled queue keeps the monitor at its top rate (an even 180 there); on a
144 / 165 Hz G-Sync monitor presents timed to the game's clock would be even, not done.

## 1.2.3: Android 1.2.3 merged (aim sight, "Into the case")

Master 8b5a3481 (Android 1.2.3, vc 136) merged into `windows` on top of the pacing fix 7c684863; the version comes
from build.gradle (1.2.3).

- Controls, PLAYER VIEW: "Aim sight" beside the laser's colour (Laser beam / Laser dot / Crosshair / Off), help line
  as the app, key `aimSight` (0), sent with the colour as `colour | sight << 4` (`re4_core_set_laser_colour`, patch
  0272); a test's `RE4_LASER_MODE` wins.
- Cheats, WEAPONS: the six weapon buttons replaced by "Into the case": four selectors (Weapon, Special weapon,
  Upgrade, Grenade), the lists and their order as CoreMenu.PICK_*; the arrows (and left / right) only choose, a click
  in the middle (Enter, A) puts the item shown in once (the core's action 0x100 + the item) and lights the cell for
  0.6 s. The answers as the app: done, "already" (a weapon in the case), "raised" (a special weapon owned), no room.
  The selectors' items are not saved (the app's neither). `RE4_TEST_PICK="W:I,..."` presses them for the PC checks;
  the answer goes to the log ("cheat note: ...").
- Texts: the app's strings_ingame.xml (all 11 languages through gen_strings), no new desktop texts.
- Vulkan "Save bandwidth" (92aecee6, part clears no longer folded into a load-op CLEAR): only with `bwSave`, which the
  Windows shell never sets (no menu switch, desktop GPUs do not tile); the shared gx_vk.cpp has the fix all the same.

## 1.2.4: Android 1.2.4 merged (Health row, aim curve)

Master 39a52b73 (Android 1.2.4, vc 137) merged into `windows` on top of 1.2.3 (14c0f67f).

- The silencer fix and the "Move and aim" boat fix are the core's (`cheats.cpp`, `move_aim.cpp`). The instant slot's
  new silencer record (0xFF40, "WSIL") lies in the core's 0x12000-byte payload, which the Windows shell stores through
  the core as it is (`instant_store.cpp`), so the Windows slots carry it without a change of their own.
- Cheats, GENERAL & INVENTORY: "Health" first: the button "First Aid Spray" (one spray each press, the core's action
  0x100 + 0x05, lit 0.6 s) and the selector "Herb" (Green / Red / Yellow Herb, 0x06 / 0x19 / 0x1C) as the "Into the
  case" selectors. `RE4_TEST_PICK` "4:I" the herb, "5:0" the spray.
- Controls, stick options: "Aim curve" beside "Move and aim", off (key `aimCurve`). `Input::AimCurve` is CoreInput's
  curve on the game's own scale (PADClamp: 15 off each axis, octagon 72 / 40): the push past the dead zone as a share u
  of the way to the edge becomes edge * u^2 (at least 1); half way (raw 51) gives 33, a quarter of the turn; the dead
  zone and the full push stay. Only the main stick while L or R holds a weapon or the knife and no menu shows (the
  controller's left stick, or the right one with "Controller aim: Right Stick" / "Move and aim"); the mouse turns by
  angles (`re4_core_aim_turn`), the move stick and the C stick are not touched. `RE4_TEST_AIM_STICK="X,Y,FROM,TO"`
  holds a controller stick and R for the PC checks; input_test checks the curve's values.
- The quiet silencer (ce6bf171, patch 0273, `runtime/quiet_shot.cpp`) is core only; the Windows core builds it from
  port/whole/CMakeLists.txt as Android. Checked on the PC (debug, r101, Leon placed south of the chopping Ganado as the
  1.2.x thread's runs; `RE4_PAD_ROOM_SCRIPT="B@300-900/30"` closes the debug start's "Playing Manual"): 3.5 m "heard by
  em 0x15/25 at 3.5 m", 10 m "not heard by em 0x15/25 at 10.0 m" (no one within 4 m), `RE4_QUIET_SHOT_OFF=1` no
  "quiet shot" lines (as until 1.2.4).
- Patch 0274 (2d903422, the Punisher and the Blacktail with a silencer play the game's silenced shot 0x18 at the
  Handgun's volume 107) is core only, in the Windows core as Android. Checked on the PC (r101, as above, the weapon 0x21
  / 0x27 with the silencer): "quiet shot: weapon 1 type 1 ... the silenced sound 0x18 at volume 107", the same for
  weapon 4; the Ganado at 3.5 m hears it. The fast pool (3c7beaea) and "Hold higher clocks" (d2a6f8ac) are Android's
  only: compiled along, no change on Windows.

## First Windows user reports (03.12.2026, 1.2.4)

- **"Sharper menu text" while playing turned the loaded textures white** (GTX 1050 Ti, Vulkan, log in
  `builds/windows/user-reports/2026-12-03-fog-sharper-text`). Cause: the switch (as HD textures on/off, their
  Costumes/Weapons groups, the PSone demake) drops every texture in the shared renderer (`GxCore::UpdateWordSharpener`
  -> `DropTextures`, `texturesDropped`), and the game core must send them again. The app does that in core_mode.cpp
  drawGx (`TakeTexturesDropped` -> `gxDetach`); the Windows shell never asked, so the core kept sending only new
  textures and everything drawn with an old one sampled the empty slot (white). Fix in `main.cpp`: after the options
  apply a change, `TakeTexturesDropped` -> the held chunks back, `re4_core_gx_detach()`; the core's next chunk is a
  reset with every texture ("the game's textures are sent again (a setting dropped them)" in CubeEvil4.log). Android
  had it right all along (shared renderer unchanged). New PC check: `RE4_TEST_UI_ACTION="set:KEY=VALUE"` changes a
  setting as its switch does and closes the options (with `RE4_TEST_OPTIONS`). Checked on the PC (debug, r103,
  options at 25 s, `set:wordSharpen=1`): with the fix the village as before; the same build without the call: the
  whole picture white and grey, the user's report.
- **Fog "slightly desaturated" against Dolphin**: the user's core log shows View distance "Far" (160 %: the fog's end
  times 1.6, "view: fog type 7 ... -> ..."). Our fog (`gx_gl_shader.cpp`, both renderers) is Dolphin's formula line by
  line (perspective/orthographic z, A/B/C from BP 0xEE-0xF2, the four exp kinds, `(prev * (256 - ifog) + colour * ifog)
  >> 8`); the game never turns on the fog range adjustment (GXSetFogRangeAdj only off, GXInit). No change: at Normal
  the fog is as on the GameCube.
- **Chapter 1-3 crash "after passing the stone"** (no log): the boulder of chapter 1-3 is r10a (the gorge; chapter 1-2
  ends in r105), the way on its door 1 to r10b. Checked on the PC (debug discs): r10a by the debug start, Leon walks
  down, the boulder rolls (automatic QTEs: A, then L+R), it ends at (9114 -2394 71351), Leon placed further down
  (`RE4_TEST_PLACE`) and the door to r10b (`RE4_TEST_AT_EXEC="free+1500:1"`): r10b runs, no crash; also the door with
  the room flag "boulder down" set and without the boulder. The retail discs cannot jump to r10a (no
  debug/roomInfo.dat). Not reproduced: the user is asked for the logs.

## 1.2.5: every controller button can be mapped (03.12.2026, owner: "alle Controller Tasten frei belegbar")

Owner's wish for Android and Windows: every controller button but the D-pad can be mapped; A and B confirm and go
back in the menus as before, while playing they can do other things. Keyboard and mouse unchanged; "Default Layout" and
"Alternate Controls" as before. Pictures in `builds/windows/1.2.5-pictures`.

- Options, Controls, button mapping: the controller column of every action but the moves and the C stick can be
  changed now (gold as the free cells before), "App menu" too. Any button but the D-pad (A, B, X, Y, LB, RB, LT, RT,
  START, BACK, L3, R3) can be pressed; the triggers count past half way (`bindTrigL` / `bindTrigR`, an edge from the
  state read when the cell was pressed). The swap rule stays: the action that had the key gets the old one; combos
  (fire, reload, slash) follow aim's / knife's first key.
- Waiting for a key can no longer be cancelled with B (B is a key to map now): it ends on Esc, on the action's own key (no change), or after 5 s
  ("Press a button (5)" counts down) with the cell unchanged.
- In the game's own menus (the core's menu bit, `rumble & 0x10`) the controller keeps the defaults (`padDefault_`), as
  the app's ActionMap.java does: A confirms, B goes back, whatever A and B do while playing. The options (ImGui) use
  A / B as before. The app menu opens on the player's "App menu" key while playing (`TakeAppMenu`, an edge) and on BACK
  in the game's menus; the options close on BACK, on B, or on the player's "App menu" key when it is not a key the
  options move with (A, B, LB, RB, D-pad).
- QTEs read the game's buttons, so they follow the mapping (the "A" prompt is the key that has "Action"). The prompts
  still show the GameCube letters.
- PC checks with a virtual controller: `RE4_TEST_VPAD="NAME@FROM-TO,..."` (seconds since start; A B X Y LB RB LT RT
  START BACK L3 R3 UP DOWN LEFT RIGHT, LSUP LSDOWN LSLEFT LSRIGHT) attaches an SDL virtual gamepad and holds its keys
  (background events on, the window need not have the focus); `RE4_TEST_UI_ACTION="bind:N"` waits for a key for action
  N's controller cell. Checked on the PC (debug discs):
  - `bind:4` + X: map.pad Action = X, Ashley = A (the swap); in r103 X gave GameCube A, A gave X, Y opened the
    inventory, and in the inventory A gave A (confirm) and B gave B.
  - The 5 s wait ended with the cell unchanged.
  - r10a boulder (no cheats): A mashed every 4 frames, then A and L+R in turn: Leon escapes with the defaults and with
    Action on X (the same frames, X arriving as GameCube A); with too slow presses he dies at the same frame both ways.
  - App menu on R3: R3 opens and closes the options, B closes them, BACK does nothing while playing.
  - input_test: the defaults as before, the mapped layout (X = A, A = X, R2 + A still fires), defaults saved and
    loaded give the same text.
  - Not checked: a real controller, the retail discs.

### 1.2.5: Android 1.2.5 merged (ffb5dd3e), the rules as Android's

Master ffb5dd3e (version 1.2.5, vc 138; the core's menu bit and `re4_core_qte_buttons`; the texts) merged into
`windows` (fefb852a). The Windows controller follows the Android thread's rules (CoreInput.java), the owner's wish that
both behave alike:

- The core's menu bit (0x10) now also covers the typewriter's memory card screens, the result tables, the debug tool
  menu and a room's message (core only).
- Quick-time prompts (`rumble & 0x20` and `re4_core_qte_buttons()`: A 0x100, B 0x200, X, Y, Z, L, R; 0 for the plain
  "A" of doors and ladders): with the player's mapping a controller key whose DEFAULT button the prompt shows gives
  that button alone (`Input::padButtons`), every other key keeps the mapping, so the mapped action key works as well;
  keys held when the prompt came up keep their mapped meaning until let go (`qteOld_`); such a key is never the app
  menu or a weapon switch during the prompt. Not with the alternate controls. CubeEvil4.log: "quick-time prompt
  0x....".
- A key held across the switch to or from a game menu: the buttons only the new layout gives wait until it is let go
  (`carried_`, CoreInput.setMenu; into the game A, B, L, R go on).
- The app menu in the game's menus: BACK, and the player's "App menu" key when its default gives no game button.
- New (Windows only): the controller keys held when the options open or close are not the game's until let go (B that
  closed the options went back in the game's inventory as well).
- Mapping page: "The D-pad stays fixed." (`ingame_map_fixed_dpad`) when the D-pad is pressed while waiting, and the
  note `ingame_map_controller_menus` under the page's help.
- Checked on the PC (debug discs, virtual controller, O2 core):
  - r10a boulder, Action on X: A mashed (its default shows the prompt) and X mashed (the mapping) both escape; the dodge
    came as L+R and as A+B (X + B held); the default layout escapes twice. The log names the prompts 0x0100, 0x0060,
    0x0300.
  - r103, Action on X, App menu on R3: A held across opening the inventory gave no A there (0x0800 only) until a new
    press (Equip); R3 opened the options over the inventory, B closed them and the inventory's Equip stayed.
  - Default layout: A 0x0100, B 0x0200, X 0x0400, RT 0x0020, RB 0x0010 (map), BACK opened and closed the options over
    the map; input_test all passed.
  - Not checked: a real controller, the retail discs, the stick prompts.

### 1.2.5: every button of the options as high (owner: "es sollen alle gleich hoch sein")

The plain buttons (48) and the sliders (52) were lower than the toggles and selectors (56); now every cell of the
options is 56 high (`Ui::Impl::button`, `Ui::Impl::slider`), the text stays centred, the dots and arrows inside. The
instant page's Save/Load use the default height (their own 48 gone) and sit 4 higher to stay centred in their row.
Pictures (before/after, German 1280x720, Russian 1920x1080, all pages) in `builds/windows/1.2.5-pictures/equal-buttons`;
owner: "Ja, passt". Not checked: Arabic (right to left), other window sizes.

## 1.2.6: quick weapon switch not in the boat or crouched (04.12.2026, owner OK)

Only the `port/whole/runtime/quick_weapon.cpp` part of master 2fdcb73d (Android 1.2.6, a user's report on 1.2.5): the
D-pad quick switch put Leon's routine back to its start, which stood him up in the lake's boat (he walked off over the
water and could not board again) and while crouched in low passages. `allowed()` now refuses with STA_PL_BOAT or the
routine 0xF (boat) or 0x11 (crouch); there the D-pad stays the game's. The rest of master 1.2.6 (30 FPS pacing, Adreno
fixes) is not taken in yet; the version commit b4d6219e is (1.2.6, vc 139).
- Checked on the PC (debug discs, O2 core, the shell with "Quick weapon switch" on, virtual controller, CubeEvil4-core.log
  with RE4_TRACE_QUICK_DPAD and RE4_TRACE_POS; pictures `builds/windows/1.2.6-pictures`):
  - On foot (r103, shotgun and rifle put in the case): 5 D-pad presses, 5 switches (Shotgun, Rifle, Handgun, Rifle,
    Shotgun), as before.
  - Boat (r10b, Leon placed beside the boat as in the Android check, A boards: routine 0/15): right, right, left all
    "to the game (in the boat or crouched in a low passage)"; Leon stays 0/15 and the stick drives the boat with him.
  - Crouched (r107, the low passage's area 2 run: routine 0/17): right, right, left refused the same way, he stays
    0/17, the D-pad turns him as the game does.
  - Not checked: a real controller, the retail discs, r10b after Del Lago, the keyboard's 1..9 and the mouse wheel in
    the boat (the same allowed() check).

## 1.2.6: no "Player character" cheat on Windows (owner 04.12.2026: "Ganz raus")

Leon is the only player of the main game on Windows. The cheats page's PLAYER CHARACTER section (Leon / Ada, HUNK /
Krauser, Wesker and its warning) is gone; after "Neck break (HUNK)" the page goes on with its help text and MODS.
The character bits of the cheat word (7 << 5) are taken out of the settings at the start (a game set to another
character starts as Leon again, CubeEvil4.log: "the player character of the settings ... taken out: Leon"), out of a
test's RE4_CHEATS, and `ApplySettings` never sends them (`re4_core_set_cheats(cheats & ~kCharacterBits)`, the only
way the shell gives the core its cheat word). The core and Android are unchanged (the cheat stays there); the texts
`ingame_cheat_character*` stay in the shared string table for Android. The Mercenaries and Assignment Ada with their
own characters and "Unlock extra games" are untouched; the core's debug start (RE4_TEST_PLAYER) is a test path only.
- Checked on the PC (debug discs, pictures `builds/windows/1.2.6-pictures`):
  - settings.ini with cheats = steady aim + Ada + health (0x80000041): the log line, the file afterwards 0x80000001
    (steady aim and health kept), the core got "cheats 1", Leon in r103.
  - RE4_CHEATS=64 (Ada): Leon in r103.
  - The cheats page in English (top, middle, bottom) and German (bottom): no character section, no gap.
  - The Mercenaries by the debug start (r400, RE4_TEST_MERC, HUNK): HUNK plays, the mission text shows.
  - Not checked: The Mercenaries started from the title menu itself (the same game flag), Assignment Ada.

## 1.2.7: Android 1.2.7's version, its 30 FPS fix not needed (04.12.2026, owner: Windows 1.2.7 too)

The version commit d98dc354 (versionName 1.2.7, versionCode 140, `docs/releases/v1.2.7.md`) is taken as at 1.2.6; the
window title, the log and the ZIP's name come from it (CMake at configure, `package.sh`).
Android's third 30 FPS round aeafed6c ("Even frame pacing: never slower than off") is not taken, as nothing of it runs
on Windows: it changes `core_mode.cpp` (the app's render thread, not built here) and, in `picture_cadence.h`,
`PictureHold`, `PresentPacer::FitsThirty` and `SteadyThirtyGuard`, which only `core_mode.cpp` uses. The Windows shell
includes that header for `AutoSkip` only, which the commit leaves as it was; it has no "Even frame
pacing" switch and no steady 30 (its own `display_pacing.h` paces 60 FPS on fast monitors). The core (`port/whole`) is
unchanged by it. A later merge of master brings the header's new lines in without effect on Windows.

## 1.2.7: the subtler aim sight crosshair (owner's choice A, 04.12.2026)

Android's c7ee150d (`runtime/laser_colour.cpp` `drawCross`: four short ticks with an open centre and a dot, slightly
see-through, in the laser's colour) taken as e5777cac; `laser_colour.cpp` is the same as master's. The two doc files
(`v1.2.7.md`, `whole-program-status.md`) had conflicts as aeafed6c is not on windows: only the crosshair's lines taken.
- Checked on the PC from the unpacked ZIPs 1.2.6 and 1.2.7 (portable, 1600x900, debug discs, aimSight=2), the scenes of
  the Android pictures (r10b bright sky, r10c dark rock; core RE4_PAD_*_SCRIPT, R held): red at 1x and 3x, yellow at
  1x, `builds/windows/1.2.7-pictures` (crosshair-compare-windows.png): 1.2.7 draws the new shape, 1.2.6 the old plus,
  both in the chosen colour, the core log "aim sight: crosshair".
- Not checked: a real controller, the retail discs, moving aim, 1.5x/2.5x steps, other renderers (Windows has only
  Vulkan).
