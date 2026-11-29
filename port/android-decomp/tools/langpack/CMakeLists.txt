# CubeEvil4 Language Pack Tool for Windows (port/docs/sprachpakete.md): langpack_tool (tools/langpack_tool.cpp,
# langpack_build.cpp, langpack_lfs.cpp) with the app's import code, as one .exe without DLLs. Build with build.ps1 (Visual Studio).
# On Linux/WSL the tool is built with one g++ line (see langpack_tool.cpp); this file is for Windows.
cmake_minimum_required(VERSION 3.16)
project(langpack C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()

set(TOOLS ${CMAKE_CURRENT_SOURCE_DIR}/..)
set(APP ${CMAKE_CURRENT_SOURCE_DIR}/../../app/src/main/cpp)

if(MSVC)
  # one .exe without the Visual C++ runtime DLLs
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
  add_compile_options("$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W3;/O2;/D_CRT_SECURE_NO_WARNINGS;/D_CRT_NONSTDC_NO_DEPRECATE>")
  add_compile_options("$<$<COMPILE_LANGUAGE:C>:/O2;/D_CRT_SECURE_NO_WARNINGS>")
else()
  add_compile_options(-O2 -Wall -Wextra)
endif()

add_executable(langpack_tool
  ${TOOLS}/langpack_tool.cpp
  ${TOOLS}/langpack_build.cpp
  ${TOOLS}/langpack_lfs.cpp
  ${APP}/language_pack.cpp
  ${APP}/language_pack_zip.cpp
  ${APP}/ports/yz2.cpp
  ${APP}/disc_rvz.cpp
  ${APP}/third_party/zstd/zstddeclib.c)
target_include_directories(langpack_tool PRIVATE ${APP})
set_target_properties(langpack_tool PROPERTIES OUTPUT_NAME CubeEvil4-LanguagePackTool)
if(WIN32)
  # the UTF-8 code page (paths and names like "Русский" as UTF-8)
  target_sources(langpack_tool PRIVATE langpack_tool.manifest)  # merged into the linker's manifest
endif()
