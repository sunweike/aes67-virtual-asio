# Build standalone AES67 Virtual Soundcard Studio v3.0 (EXE + 64-bit ASIO COM DLL + test harness)
# Zero third-party runtime DLL dependencies (static libgcc/libstdc++/libwinpthread).
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$msys = $env:VISION_MSYS2_ROOT
if (-not $msys) { $msys = 'F:\huanjing\msys64' }
$bin  = Join-Path $msys 'ucrt64\bin'
$env:PATH = "$bin;$env:PATH"

$gcc     = Join-Path $bin 'gcc.exe'
$gpp     = Join-Path $bin 'g++.exe'
$windres = Join-Path $bin 'windres.exe'

$build = Join-Path $root 'build'
$dist  = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $build, $dist | Out-Null

$cflags   = @('-O3', '-march=x86-64-v2', '-fno-math-errno', '-Wall', '-Wextra', '-DUNICODE', '-D_UNICODE')
$cxxflags = @('-O3', '-march=x86-64-v2', '-fno-math-errno', '-std=c++17', '-Wall', '-Wextra', '-DUNICODE', '-D_UNICODE')

Write-Host '[1/5] Compiling Win32 Visual Styles + PerMonitorV2 DPI manifest...'
& $windres -I (Join-Path $root 'app') (Join-Path $root 'app\app.rc') -O coff -o (Join-Path $build 'app.res.o')
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling app.rc' }

Write-Host '[2/5] Compiling core C modules (-O3 -march=x86-64-v2 -fno-math-errno)...'
foreach ($src in @('aes67_config.c', 'aes67_ptp.c', 'aes67_sap.c', 'aes67_dante_arc.c', 'aes67_engine.c', 'aes67_api.c')) {
    & $gcc @cflags -c (Join-Path $root "core\$src") -o (Join-Path $build "$src.o")
    if ($LASTEXITCODE -ne 0) { throw "Failed compiling $src" }
}

$coreObjs = @(
    (Join-Path $build 'aes67_config.c.o'),
    (Join-Path $build 'aes67_ptp.c.o'),
    (Join-Path $build 'aes67_sap.c.o'),
    (Join-Path $build 'aes67_dante_arc.c.o'),
    (Join-Path $build 'aes67_engine.c.o'),
    (Join-Path $build 'aes67_api.c.o')
)

Write-Host '[3/5] Building AES67VirtualSoundcard.exe (Dark Studio GUI + Built-in Router + Engine)...'
& $gpp @cxxflags -municode -mwindows `
    (Join-Path $root 'app\main_gui.cpp') `
    (Join-Path $root 'app\route_matrix_ui.cpp') `
    (Join-Path $build 'app.res.o') @coreObjs `
    -o (Join-Path $dist 'AES67VirtualSoundcard.exe') `
    -static -static-libgcc -static-libstdc++ `
    -lws2_32 -liphlpapi -lavrt -lwinmm -lcomctl32 -lshell32 -lole32 -luuid `
    -lgdi32 -lgdiplus -ldwmapi -luxtheme -lm
if ($LASTEXITCODE -ne 0) { throw 'Failed linking AES67VirtualSoundcard.exe' }

Write-Host '[4/5] Building aes67_asio_x64.dll (64-bit ASIO COM Driver)...'
& $gpp @cxxflags -shared `
    (Join-Path $root 'driver\aes67_asio.cpp') `
    (Join-Path $root 'driver\aes67_asio.def') `
    -o (Join-Path $dist 'aes67_asio_x64.dll') `
    -static -static-libgcc -static-libstdc++ `
    -lole32 -luuid -lavrt -lwinmm -ladvapi32
if ($LASTEXITCODE -ne 0) { throw 'Failed linking aes67_asio_x64.dll' }

Write-Host '[5/5] Building automated ASIO host test harness...'
& $gpp @cxxflags `
    (Join-Path $root 'tools\test_asio_host.cpp') @coreObjs `
    -o (Join-Path $build 'test_asio_host.exe') `
    -static -static-libgcc -static-libstdc++ `
    -lws2_32 -liphlpapi -lavrt -lwinmm -lole32 -luuid -lm
if ($LASTEXITCODE -ne 0) { throw 'Failed linking test_asio_host.exe' }

Write-Host ''
Write-Host 'Build succeeded! Output in:' $dist
Get-ChildItem $dist | Format-Table Name, Length -AutoSize
