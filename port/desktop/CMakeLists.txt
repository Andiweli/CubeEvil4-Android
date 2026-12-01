# CubeEvil4 for the desktop (Windows 10/11 x64 first; port/docs/windows-port.md): the shell around the game core
# (port/whole, built for Windows in port/build/whole-win64) with SDL3 (window, sound, controllers, keyboard and mouse)
# and the app's Vulkan renderer (port/android-decomp/app/src/main/cpp: gx_vk.cpp and what it needs). Cross-built in
# WSL with llvm-mingw:
#
#   cmake -S port/desktop -B port/build/desktop-win64 -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=$PWD/port/whole/cmake/windows-x86_64.cmake -DRE4_CORE_BUILD=$PWD/port/build/whole-win64
#   ninja -C port/build/desktop-win64
#
# Third-party parts, from their official releases, never in the repository:
#   SDL3 (zlib licence)          RE4_SDL3: the x86_64-w64-mingw32 folder of SDL3-devel-<v>-mingw (github.com/libsdl-org/SDL)
#   Vulkan headers (Apache-2.0)  RE4_VULKAN_HEADERS: a folder with vulkan/vulkan.h (Khronos Vulkan-Headers)
#   Khronos GLES / KHR headers   RE4_KHR_HEADERS: GLES3/, GLES2/, KHR/ (only the renderer's GL types; nothing of GL runs)
#   glslang (BSD/Apache, see the app's cmake/glslang.cmake): the Android NDK's copy (RE4_GLSLANG_DIR)
#   Dear ImGui (MIT)             RE4_IMGUI: the source release imgui-<v> (github.com/ocornut/imgui), the menus
cmake_minimum_required(VERSION 3.20)
project(cubeevil4_desktop C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
get_filename_component(RE4_PORT "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
set(RE4_APP_CPP "${RE4_PORT}/android-decomp/app/src/main/cpp")
set(RE4_CORE_RUNTIME "${RE4_PORT}/whole/runtime")

set(RE4_CORE_BUILD "" CACHE PATH "the core's Windows build folder (port/build/whole-win64)")
set(RE4_SDL3 "$ENV{HOME}/win-tools/SDL3-3.4.20/x86_64-w64-mingw32" CACHE PATH "SDL3 for mingw (x86_64-w64-mingw32 folder)")
set(RE4_VULKAN_HEADERS "$ENV{HOME}/vk-tools/root/usr/include" CACHE PATH "Vulkan headers (vulkan/vulkan.h)")
set(RE4_KHR_HEADERS "$ENV{HOME}/win-tools/khr-headers" CACHE PATH "Khronos GLES3/KHR headers")
set(RE4_IMGUI "$ENV{HOME}/win-tools/imgui-1.93.0" CACHE PATH "Dear ImGui's source release")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
if(NOT RE4_GLSLANG_DIR)
    set(RE4_GLSLANG_DIR "$ENV{HOME}/Android/android-ndk-r28c/sources/third_party/shaderc/third_party/glslang")
endif()
foreach(need RE4_CORE_BUILD RE4_SDL3 RE4_VULKAN_HEADERS RE4_KHR_HEADERS RE4_IMGUI)
    if(NOT ${need} OR NOT EXISTS "${${need}}")
        message(FATAL_ERROR "${need} not found (${${need}})")
    endif()
endforeach()

# glslang: the app's recipe (GLSL to SPIR-V at run time)
include_directories(BEFORE SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/win")
include("${RE4_APP_CPP}/cmake/glslang.cmake")
if(NOT RE4_HAVE_GLSLANG)
    message(FATAL_ERROR "glslang not found (RE4_GLSLANG_DIR=${RE4_GLSLANG_DIR})")
endif()
target_compile_options(re4_glslang PRIVATE -w)

# the upscalers' shader texts (as the app's CMakeLists.txt embeds them)
foreach(embed "ffx_a=third_party/fidelityfx-fsr/ffx_a.h" "ffx_fsr1=third_party/fidelityfx-fsr/ffx_fsr1.h"
        "sgsr1=third_party/snapdragon-gsr/sgsr1_shader_mobile.frag")
    string(FIND "${embed}" "=" at)
    string(SUBSTRING "${embed}" 0 ${at} embed_name)
    math(EXPR at "${at} + 1")
    string(SUBSTRING "${embed}" ${at} -1 embed_file)
    file(READ "${RE4_APP_CPP}/${embed_file}" embed_text)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/embed/${embed_name}.inc" "R\"EMBED(${embed_text})EMBED\"")
endforeach()

# the renderer: Vulkan only (GLES stays an Android renderer; RE4_VK_DESKTOP: the window's surface comes from the shell)
add_library(re4_desktop_gx STATIC
    "${RE4_APP_CPP}/vk_api.cpp" "${RE4_APP_CPP}/vk_context.cpp" "${RE4_APP_CPP}/vk_memory.cpp"
    "${RE4_APP_CPP}/vk_shader.cpp" "${RE4_APP_CPP}/gx_vk_shader.cpp" "${RE4_APP_CPP}/gx_vk.cpp"
    "${RE4_APP_CPP}/gx_core.cpp" "${RE4_APP_CPP}/gx_renderer.cpp" "${RE4_APP_CPP}/gx_gl_shader.cpp"
    "${RE4_APP_CPP}/gx_texture.cpp" "${RE4_APP_CPP}/gx_upscale.cpp" "${RE4_APP_CPP}/tex_pack.cpp"
    "${RE4_APP_CPP}/word_sharpen.cpp" "${RE4_PORT}/tools/texpack/etc2.cpp"
    src/gx_desktop.cpp src/vk_surface_win32.cpp src/posix_desktop.cpp)
target_include_directories(re4_desktop_gx PUBLIC "${RE4_APP_CPP}" "${RE4_CORE_RUNTIME}" "${CMAKE_CURRENT_BINARY_DIR}/embed"
    "${RE4_PORT}/tools/texpack")
# what mingw-w64 lacks of POSIX for the renderer's helpers: the core's own stand-ins (port/whole/runtime/win, their
# functions in libre4_platform.dll) and win/sys/resource.h
target_include_directories(re4_desktop_gx SYSTEM BEFORE PRIVATE "${RE4_CORE_RUNTIME}/win")
target_compile_options(re4_desktop_gx PRIVATE "SHELL:-include ${RE4_CORE_RUNTIME}/win/re4_posix_compat.h")
target_link_libraries(re4_desktop_gx PUBLIC "${RE4_CORE_BUILD}/libre4_platform.dll.a")
target_include_directories(re4_desktop_gx SYSTEM PUBLIC "${RE4_VULKAN_HEADERS}" "${RE4_KHR_HEADERS}")
target_compile_definitions(re4_desktop_gx PUBLIC RE4_VK_DESKTOP=1 RE4_GX_VULKAN=1)
target_compile_options(re4_desktop_gx PRIVATE -O2 -Wno-unused-parameter)
target_link_libraries(re4_desktop_gx PUBLIC re4_glslang pthread)

# the disc import (the app's GameCubeDisc / DiscInstaller / RVZ reader)
add_library(re4_desktop_disc STATIC src/disc_import.cpp "${RE4_APP_CPP}/disc_rvz.cpp"
    "${RE4_APP_CPP}/language_pack.cpp" "${RE4_APP_CPP}/language_pack_zip.cpp" "${RE4_APP_CPP}/ports/yz2.cpp"
    "${RE4_APP_CPP}/third_party/zstd/zstddeclib.c" "${RE4_PORT}/src/sha256.cpp")
target_include_directories(re4_desktop_disc PUBLIC src "${RE4_APP_CPP}" "${RE4_PORT}/include")
# (disc_rvz.cpp brings its own Windows stand-ins, ports/win_posix.h, as for the language pack tool)
target_compile_options(re4_desktop_disc PRIVATE -O2)

# Dear ImGui with its SDL3 and Vulkan backends (Vulkan's functions through the loader at run time, as the renderer)
add_library(re4_imgui STATIC "${RE4_IMGUI}/imgui.cpp" "${RE4_IMGUI}/imgui_draw.cpp" "${RE4_IMGUI}/imgui_tables.cpp"
    "${RE4_IMGUI}/imgui_widgets.cpp" "${RE4_IMGUI}/backends/imgui_impl_sdl3.cpp"
    "${RE4_IMGUI}/backends/imgui_impl_vulkan.cpp")
target_include_directories(re4_imgui PUBLIC "${RE4_IMGUI}" "${RE4_IMGUI}/backends")
target_include_directories(re4_imgui SYSTEM PUBLIC "${RE4_SDL3}/include" "${RE4_VULKAN_HEADERS}")
target_compile_definitions(re4_imgui PUBLIC IMGUI_IMPL_VULKAN_NO_PROTOTYPES IMGUI_DISABLE_OBSOLETE_FUNCTIONS)
target_compile_options(re4_imgui PRIVATE -O2 -w)

# the texts in the app's 11 languages: the Android app's strings_ingame.xml and the desktop's strings_desktop.xml
file(GLOB re4_string_files "${RE4_PORT}/android-decomp/app/src/main/res/values*/strings_ingame.xml"
    "${CMAKE_CURRENT_SOURCE_DIR}/res/strings/values*/strings_desktop.xml")
add_custom_command(OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/strings/strings_gen.h" "${CMAKE_CURRENT_BINARY_DIR}/strings/strings_gen.inc"
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_strings.py"
        "${RE4_PORT}/android-decomp/app/src/main/res" "${CMAKE_CURRENT_SOURCE_DIR}/res/strings"
        "${CMAKE_CURRENT_BINARY_DIR}/strings"
    DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tools/gen_strings.py" ${re4_string_files}
    COMMENT "the menus' texts (11 languages)")
add_custom_target(re4_strings DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/strings/strings_gen.h")

# the shell
enable_language(RC)
# the version of the Android app this build goes with (app/build.gradle versionName)
file(STRINGS "${RE4_PORT}/android-decomp/app/build.gradle" re4_version_line REGEX "versionName[ ]+['\"][0-9.]+")
string(REGEX MATCH "[0-9]+[.][0-9]+[.][0-9]+" RE4_DESKTOP_VERSION "${re4_version_line}")
if(NOT RE4_DESKTOP_VERSION)
    set(RE4_DESKTOP_VERSION "0.0.0")
endif()
string(REPLACE "." "," re4_version_commas "${RE4_DESKTOP_VERSION},0")
file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/res/re4_version.h"
    "#define RE4_VERSION ${re4_version_commas}
#define RE4_VERSION_TEXT \"${RE4_DESKTOP_VERSION}\"
")
add_executable(CubeEvil4 WIN32 src/main.cpp src/hud_sensors.cpp src/input.cpp src/langpacks.cpp src/minimap.cpp src/photo.cpp src/settings.cpp src/text.cpp src/text_shape.cpp src/ui.cpp
    src/vblank.cpp
    res/cubeevil4.rc)
add_dependencies(CubeEvil4 re4_strings)
set_source_files_properties(res/cubeevil4.rc PROPERTIES INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/res")
target_compile_definitions(CubeEvil4 PRIVATE RE4_DESKTOP_VERSION="${RE4_DESKTOP_VERSION}")
target_include_directories(CubeEvil4 PRIVATE "${RE4_SDL3}/include" "${RE4_CORE_RUNTIME}" "${CMAKE_CURRENT_BINARY_DIR}/strings")
target_compile_options(CubeEvil4 PRIVATE -O2)
target_link_libraries(CubeEvil4 PRIVATE re4_desktop_gx re4_desktop_disc re4_imgui "${RE4_SDL3}/lib/libSDL3.dll.a"
    "${RE4_CORE_BUILD}/libre4_main.dll.a" "${RE4_CORE_BUILD}/libre4_platform.dll.a" shell32 ole32 uuid dxgi)
target_link_options(CubeEvil4 PRIVATE -fuse-ld=lld)

# the button mapping against the app's rules (tests/input_test.cpp)
add_executable(input_test tests/input_test.cpp src/input.cpp)
target_include_directories(input_test PRIVATE src "${RE4_SDL3}/include" "${RE4_CORE_RUNTIME}")
target_link_libraries(input_test PRIVATE "${RE4_SDL3}/lib/libSDL3.dll.a" "${RE4_CORE_BUILD}/libre4_main.dll.a"
    "${RE4_CORE_BUILD}/libre4_platform.dll.a")
target_link_options(input_test PRIVATE -fuse-ld=lld)

# (1.2.3) 60 FPS on monitors faster than 60 Hz in a model of the swapchain (tests/pacing_test.cpp)
add_executable(pacing_test tests/pacing_test.cpp)
target_include_directories(pacing_test PRIVATE src)
target_link_options(pacing_test PRIVATE -fuse-ld=lld)
