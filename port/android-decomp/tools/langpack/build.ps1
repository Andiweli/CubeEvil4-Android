# Builds the CubeEvil4 Language Pack Tool for Windows with Visual Studio (C++ workload) and CMake.
# Result: build\Release\CubeEvil4-LanguagePackTool.exe (one file, no DLLs; langpack_tool's commands).
# Optional: -Out <folder> copies the .exe there, with langpack_cyrillic.bin and langpack_arabic.bin (the Russian and Arabic packs' letters) next to it.
param([string]$Out = "")
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$build = Join-Path $here "build"
cmake -S $here -B $build -A x64
if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
cmake --build $build --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "build failed" }
$exe = Join-Path $build "Release\CubeEvil4-LanguagePackTool.exe"
if ($Out -ne "") {
  New-Item -ItemType Directory -Force $Out | Out-Null
  Copy-Item $exe $Out -Force
  Copy-Item (Join-Path $here "..\langpack_cyrillic.bin") $Out -Force
  Copy-Item (Join-Path $here "..\langpack_arabic.bin") $Out -Force
  Write-Host "Copied to $Out"
}
Write-Host "Built $exe"
