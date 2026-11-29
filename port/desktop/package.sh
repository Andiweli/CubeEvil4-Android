#!/usr/bin/env bash
# The Windows test package of CubeEvil4 (port/docs/windows-port.md): runs in WSL after the core
# (port/build/whole-win64) and the shell (port/build/desktop-win64) are built; writes the folder
# OUT/CubeEvil4-<version>-windows-x64 (default OUT: builds/windows beside the repository on E:). The ZIP is made
# from it on Windows (Compress-Archive), the folder can be started as it is.
#
#   port/desktop/package.sh [OUT]
set -eu
root="$(cd "$(dirname "$0")/../.." && pwd)"
core="${RE4_CORE:-$root/port/build/whole-win64-O2}"  # the optimised core (as the Android release)
[ -d "$core" ] || core="$root/port/build/whole-win64"
shell="$root/port/build/desktop-win64"
tools="${RE4_LLVM_MINGW:-$(ls -d "$HOME"/win-tools/llvm-mingw-*-ucrt-ubuntu-*-x86_64 | sort | tail -1)}"
sdl="${RE4_SDL3:-$HOME/win-tools/SDL3-3.4.20}"
out="${1:-/mnt/e/Development/Android/builds/windows}"
version="$(grep -oE "versionName[ ]+['\"][0-9.]+" "$root/port/android-decomp/app/build.gradle" | grep -oE "[0-9.]+$")"
name="CubeEvil4-$version-windows-x64"
dest="$out/$name"
# never over a folder someone played from (portable: settings.ini and data\ beside the exe)
if [ -e "$dest/settings.ini" ] || [ -e "$dest/data" ]; then
    echo "$dest holds a player's data (settings.ini or data); not replaced" >&2
    exit 1
fi
rm -rf "$dest"
mkdir -p "$dest/modules" "$dest/assets" "$dest/licences"

# the program, the game core and its module libraries (not the checks' test libraries)
cp "$shell/CubeEvil4.exe" "$dest/"
cp "$core/libre4_main.dll" "$core/libre4_platform.dll" "$dest/"
for f in "$core"/modules/libre4_*.dll; do
    case "$(basename "$f")" in libre4_re4test*) continue ;; esac
    cp "$f" "$dest/modules/"
done
# the C++ runtime and threads of llvm-mingw, SDL3
cp "$tools/x86_64-w64-mingw32/bin/libc++.dll" "$tools/x86_64-w64-mingw32/bin/libunwind.dll" \
   "$tools/x86_64-w64-mingw32/bin/libwinpthread-1.dll" "$dest/"
cp "$sdl/x86_64-w64-mingw32/bin/SDL3.dll" "$dest/"
# the app's lists the disc import checks the discs by
cp "$root"/port/android-decomp/app/src/main/assets/references*.tsv "$dest/assets/"

# licences: CubeEvil4 (GPL), the third parties in the package
cp "$root/LICENSE" "$dest/licences/CubeEvil4-LICENSE.txt"
[ -f "$root/LICENSE-GPL" ] && cp "$root/LICENSE-GPL" "$dest/licences/GPL-3.0.txt"
cp "$sdl/LICENSE.txt" "$dest/licences/SDL3-zlib.txt"
cp "${RE4_IMGUI:-$HOME/win-tools/imgui-1.93.0}/LICENSE.txt" "$dest/licences/Dear-ImGui-MIT.txt"
cp "$tools/LICENSE.TXT" "$dest/licences/llvm-mingw-libc++-libunwind-winpthreads.txt"
tp="$root/port/android-decomp/app/src/main/cpp/third_party"
cp "$tp/glslang/LICENSE.txt" "$dest/licences/glslang.txt"
cp "$tp/zstd/LICENSE" "$dest/licences/zstd-BSD.txt"
cp "$tp/fidelityfx-fsr/license.txt" "$dest/licences/AMD-FidelityFX-FSR1-MIT.txt"
cp "$tp/snapdragon-gsr/LICENSE" "$dest/licences/Qualcomm-Snapdragon-GSR-BSD3.txt"

cat > "$dest/README.txt" <<EOF
CubeEvil4 $version for Windows 10/11 (64-bit) - TEST BUILD
===========================================================

CubeEvil4 runs the GameCube version of the game natively. It contains no game data:
you need your own two game discs as images (ISO, GCM or RVZ).

Needs: Windows 10 or 11, 64-bit; a graphics card with Vulkan (practically every card
since 2016); a controller or keyboard and mouse.

Windows may show "Windows protected your PC" (SmartScreen), because this test build is
not signed: click "More info", then "Run anyway".

First start: CubeEvil4.exe asks for your two disc images (or drop them onto the window)
and where the data goes: your user folder (%APPDATA%\CubeEvil4, recommended), this
folder (portable) or another one. It extracts the discs once (about 2.5 GB), then the
game starts. The menu language follows Windows (11 languages).

Options at any time in the game: F1, or SELECT (BACK / VIEW) on the controller.
Alt+Enter or F11: full screen.

Controller: A action, B run, RT aim, RT+A fire, RT+B reload, LT knife, X Ashley, Y case,
RB map, START the game's pause and options. Keyboard and mouse: WASD move, E action,
Shift run, right mouse aim, + left mouse fire, + R reload, C knife, Q Ashley, Tab case,
M map, Esc the game's pause and options, arrows / Enter / Backspace in the game's menus;
the mouse looks around and aims, the wheel zooms the scope. Change the keys in the
options (Controls).

Error reports: options, "Save report" (a text file in the data folder's "reports").
Logs: CubeEvil4.log and CubeEvil4-core.log in %APPDATA%\CubeEvil4 (or in this folder
when portable).
EOF
# Windows line ends for the text files
for f in "$dest/README.txt" "$dest"/licences/*.txt; do sed -i 's/\r\?$/\r/' "$f"; done
echo "$dest"
du -sh "$dest" | cut -f1
