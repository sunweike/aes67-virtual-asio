# Build standalone AES67 Virtual Soundcard Studio v3.9.2 (Windows x64 + x86 WOW64 ASIO / Windows ARM64)
# Zero third-party runtime DLL dependencies (100% static link).
param(
    [ValidateSet('x64', 'arm64')]
    [string]$Arch = 'x64',
    [string]$Version = '3.9.2'
)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$msys = $env:VISION_MSYS2_ROOT
if (-not $msys) {
    if ($env:RUNNER_TEMP -and (Test-Path (Join-Path $env:RUNNER_TEMP 'msys64'))) {
        $msys = Join-Path $env:RUNNER_TEMP 'msys64'
    } elseif (Test-Path 'C:\msys64') {
        $msys = 'C:\msys64'
    } else {
        $msys = 'F:\huanjing\msys64'
    }
}

$hostBin = Join-Path $msys 'ucrt64\bin'
if ($Arch -eq 'arm64') {
    $sysroot = (Join-Path $msys 'clangarm64') -replace '\\','/'
    if ($env:PROCESSOR_ARCHITECTURE -eq 'ARM64') {
        $bin     = Join-Path $msys 'clangarm64\bin'
        $tgtArgs = @()
        $rcArgs  = @()
    } else {
        # Cross-compile ARM64 from x64 Windows host using CLANG64 host LLVM + CLANGARM64 sysroot & resource-dir
        $bin     = Join-Path $msys 'clang64\bin'
        $resBase = Join-Path $msys 'clangarm64\lib\clang'
        $resDir  = if (Test-Path $resBase) { (Get-ChildItem $resBase -Directory | Select-Object -First 1).FullName -replace '\\','/' } else { '' }
        $tgtArgs = @('--target=aarch64-w64-windows-gnu', "--sysroot=$sysroot", '-fuse-ld=lld')
        if ($resDir) { $tgtArgs += "-resource-dir=$resDir" }
        $rcArgs  = @('--target=aarch64-w64-mingw32')
    }
    $cc      = Join-Path $bin 'clang.exe'
    $cxx     = Join-Path $bin 'clang++.exe'
    $windres = Join-Path $bin 'llvm-windres.exe'
    if (-not (Test-Path $windres)) { $windres = Join-Path $bin 'windres.exe' }
    $cflags   = $tgtArgs + @('-O3', '-fno-math-errno', '-Wall', '-Wextra', '-Wno-unused-command-line-argument', '-DUNICODE', '-D_UNICODE')
    $cxxflags = $tgtArgs + @('-O3', '-fno-math-errno', '-std=c++17', '-Wall', '-Wextra', '-Wno-unused-command-line-argument', '-DUNICODE', '-D_UNICODE')
    $staticFlags = @('-static')
    $asioDllName = 'aes67_asio_arm64.dll'
} else {
    $bin     = $hostBin
    $rcArgs  = @()
    $cc      = Join-Path $bin 'gcc.exe'
    $cxx     = Join-Path $bin 'g++.exe'
    $windres = Join-Path $bin 'windres.exe'
    if (-not (Test-Path $windres)) { $windres = Join-Path $bin 'llvm-windres.exe' }
    $cflags   = @('-O3', '-march=x86-64-v2', '-fno-math-errno', '-Wall', '-Wextra', '-DUNICODE', '-D_UNICODE')
    $cxxflags = @('-O3', '-march=x86-64-v2', '-fno-math-errno', '-std=c++17', '-Wall', '-Wextra', '-DUNICODE', '-D_UNICODE')
    $staticFlags = @('-static', '-static-libgcc', '-static-libstdc++')
    $asioDllName = 'aes67_asio_x64.dll'
}

$env:PATH = "$bin;$hostBin;$env:PATH"

# Build-time host tools (gen_icon.exe & pack_payload.exe) must execute on the build host (x64 runner)
$hostGpp = if (Test-Path (Join-Path $hostBin 'g++.exe')) { Join-Path $hostBin 'g++.exe' } else { $cxx }
$hostStatic = if ($hostGpp -like '*g++.exe') { @('-static', '-static-libgcc', '-static-libstdc++') } else { @('-static') }

$build = Join-Path $root 'build'
$dist  = Join-Path $root "dist\win-$Arch"
$legacyDist = Join-Path $root 'dist'
New-Item -ItemType Directory -Force -Path $build, $dist, $legacyDist | Out-Null

Write-Host "[1/8] Generating multi-DPI 256x256 Studio icon + Win32 resources ($Arch)..."
& $hostGpp -O2 -std=c++17 -DUNICODE -D_UNICODE (Join-Path $root 'tools\gen_icon.cpp') -o (Join-Path $build 'gen_icon.exe') @hostStatic -lole32 -lgdiplus -lgdi32
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling gen_icon.cpp' }
& (Join-Path $build 'gen_icon.exe') (Join-Path $build 'studio.ico')
if ($LASTEXITCODE -ne 0) { throw 'Failed generating studio.ico' }

& $windres @rcArgs -I (Join-Path $root 'app') (Join-Path $root 'app\app.rc') -O coff -o (Join-Path $build "app.$Arch.res.o")
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling app.rc' }

Write-Host "[2/8] Compiling core C modules ($Arch)..."
$coreObjs = @()
foreach ($src in @('aes67_config.c', 'aes67_ptp.c', 'aes67_sap.c', 'aes67_dante_arc.c', 'aes67_engine.c', 'aes67_api.c')) {
    $obj = Join-Path $build "$src.$Arch.o"
    & $cc @cflags -c (Join-Path $root "core\$src") -o $obj
    if ($LASTEXITCODE -ne 0) { throw "Failed compiling $src ($Arch)" }
    $coreObjs += $obj
}

Write-Host "[3/8] Building AES67VirtualSoundcard.exe ($Arch)..."
& $cxx @cxxflags -municode -mwindows `
    (Join-Path $root 'app\main_gui.cpp') `
    (Join-Path $root 'app\route_matrix_ui.cpp') `
    (Join-Path $build "app.$Arch.res.o") @coreObjs `
    -o (Join-Path $dist 'AES67VirtualSoundcard.exe') `
    @staticFlags `
    -lws2_32 -liphlpapi -lavrt -lwinmm -lcomctl32 -lshell32 -lole32 -luuid `
    -lgdi32 -lgdiplus -ldwmapi -luxtheme -lm
if ($LASTEXITCODE -ne 0) { throw "Failed linking AES67VirtualSoundcard.exe ($Arch)" }

Write-Host "[4/8] Building $asioDllName ($Arch ASIO COM Driver)..."
& $cxx @cxxflags -shared `
    (Join-Path $root 'driver\aes67_asio.cpp') `
    (Join-Path $root 'driver\aes67_asio.def') `
    -o (Join-Path $dist $asioDllName) `
    @staticFlags `
    -lole32 -luuid -lavrt -lwinmm -ladvapi32
if ($LASTEXITCODE -ne 0) { throw "Failed linking $asioDllName" }

# Optional 32-bit WOW64 ASIO COM driver on x64 builds (for 32-bit Foobar2000 / legacy DAWs)
$hasX86Asio = $false
$gpp32 = Join-Path $msys 'mingw32\bin\g++.exe'
if ($Arch -eq 'x64' -and (Test-Path $gpp32)) {
    Write-Host '[5/8] Building aes67_asio_x86.dll (32-bit WOW64 ASIO COM Driver)...'
    $oldPath = $env:PATH
    $env:PATH = "$(Join-Path $msys 'mingw32\bin');$env:PATH"
    & $gpp32 -O3 -msse2 -mfpmath=sse -fno-math-errno -std=c++17 -Wall -Wextra -DUNICODE -D_UNICODE -shared `
        '-Wl,--kill-at' `
        (Join-Path $root 'driver\aes67_asio.cpp') `
        (Join-Path $root 'driver\aes67_asio.def') `
        -o (Join-Path $dist 'aes67_asio_x86.dll') `
        -static -static-libgcc -static-libstdc++ `
        -lole32 -luuid -lavrt -lwinmm -ladvapi32
    $env:PATH = $oldPath
    if ($LASTEXITCODE -ne 0) { throw 'Failed linking aes67_asio_x86.dll' }
    $hasX86Asio = $true
} elseif ($Arch -eq 'x64') {
    Write-Host '[5/8] Building automated ASIO host test harness...'
    & $cxx @cxxflags `
        (Join-Path $root 'tools\test_asio_host.cpp') @coreObjs `
        -o (Join-Path $build 'test_asio_host.exe') `
        @staticFlags `
        -lws2_32 -liphlpapi -lavrt -lwinmm -lole32 -luuid -lm
    if ($LASTEXITCODE -ne 0) { throw 'Failed linking test_asio_host.exe' }
} else {
    Write-Host '[5/8] Skipping host-only test harness on ARM64 cross-compile...'
}

# Generate helper register/unregister batch scripts for portable zip users
$regBat = @"
@echo off
cd /d "%~dp0"
regsvr32.exe "%~dp0$asioDllName"
if exist "%~dp0aes67_asio_x86.dll" if exist "%SystemRoot%\SysWOW64\regsvr32.exe" "%SystemRoot%\SysWOW64\regsvr32.exe" "%~dp0aes67_asio_x86.dll"
"@
$unregBat = @"
@echo off
cd /d "%~dp0"
regsvr32.exe /u "%~dp0$asioDllName"
if exist "%~dp0aes67_asio_x86.dll" if exist "%SystemRoot%\SysWOW64\regsvr32.exe" "%SystemRoot%\SysWOW64\regsvr32.exe" /u "%~dp0aes67_asio_x86.dll"
"@
Set-Content -Path (Join-Path $dist 'register_asio_admin.bat') -Value $regBat -Encoding ASCII
Set-Content -Path (Join-Path $dist 'unregister_asio_admin.bat') -Value $unregBat -Encoding ASCII
Copy-Item (Join-Path $root 'README.md') (Join-Path $dist 'README.md') -Force
Copy-Item (Join-Path $root 'docs\VISION_MPV_API.md') (Join-Path $dist 'VISION_MPV_API.md') -Force
Copy-Item (Join-Path $root 'LICENSE') (Join-Path $dist 'LICENSE') -Force

Write-Host "[6/8] Building Uninstall.exe & compressing LZNT1 single-file installer payload ($Arch)..."
& $windres @rcArgs -I (Join-Path $root 'installer') (Join-Path $root 'installer\uninstall.rc') -O coff -o (Join-Path $build "uninstall.$Arch.res.o")
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling uninstall.rc' }
& $cxx @cxxflags -municode -mwindows `
    (Join-Path $root 'installer\uninstall.cpp') `
    (Join-Path $build "uninstall.$Arch.res.o") `
    -o (Join-Path $build "Uninstall.$Arch.exe") `
    @staticFlags `
    -lshell32 -lole32 -ladvapi32
if ($LASTEXITCODE -ne 0) { throw 'Failed linking Uninstall.exe' }

& $hostGpp -O2 -std=c++17 -DUNICODE -D_UNICODE (Join-Path $root 'tools\pack_payload.cpp') -o (Join-Path $build 'pack_payload.exe') @hostStatic
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling pack_payload.cpp' }

$payloadArgs = @(
    (Join-Path $build 'payload.bin'),
    "AES67VirtualSoundcard.exe=$(Join-Path $dist 'AES67VirtualSoundcard.exe')",
    "$asioDllName=$(Join-Path $dist $asioDllName)",
    "Uninstall.exe=$(Join-Path $build "Uninstall.$Arch.exe")",
    "register_asio_admin.bat=$(Join-Path $dist 'register_asio_admin.bat')",
    "unregister_asio_admin.bat=$(Join-Path $dist 'unregister_asio_admin.bat')",
    "README.md=$(Join-Path $root 'README.md')",
    "VISION_MPV_API.md=$(Join-Path $root 'docs\VISION_MPV_API.md')",
    "LICENSE=$(Join-Path $root 'LICENSE')"
)
if ($hasX86Asio) {
    $payloadArgs += "aes67_asio_x86.dll=$(Join-Path $dist 'aes67_asio_x86.dll')"
}
& (Join-Path $build 'pack_payload.exe') @payloadArgs
if ($LASTEXITCODE -ne 0) { throw 'Failed packing payload.bin' }

$setupName = "AES67-Virtual-Soundcard-Studio-Setup-v$Version-win-$Arch.exe"
$setupOut  = Join-Path $legacyDist $setupName
Write-Host "[7/8] Building single-file Dark Studio Setup EXE ($setupName)..."
& $windres @rcArgs -I (Join-Path $root 'installer') (Join-Path $root 'installer\setup.rc') -O coff -o (Join-Path $build "setup.$Arch.res.o")
if ($LASTEXITCODE -ne 0) { throw 'Failed compiling setup.rc' }
& $cxx @cxxflags -municode -mwindows `
    (Join-Path $root 'installer\setup.cpp') `
    (Join-Path $build "setup.$Arch.res.o") `
    -o $setupOut `
    @staticFlags `
    -lshell32 -lole32 -luuid -ladvapi32 -lgdi32 -lgdiplus -ldwmapi
if ($LASTEXITCODE -ne 0) { throw "Failed linking $setupName" }

if ($Arch -eq 'x64') {
    Copy-Item $setupOut (Join-Path $legacyDist 'AES67-Virtual-Soundcard-Studio-Setup-x64.exe') -Force
    Copy-Item (Join-Path $dist 'AES67VirtualSoundcard.exe') (Join-Path $legacyDist 'AES67VirtualSoundcard.exe') -Force
    Copy-Item (Join-Path $dist 'aes67_asio_x64.dll') (Join-Path $legacyDist 'aes67_asio_x64.dll') -Force
    if ($hasX86Asio) {
        Copy-Item (Join-Path $dist 'aes67_asio_x86.dll') (Join-Path $legacyDist 'aes67_asio_x86.dll') -Force
    }
}

$zipName = "AES67-Virtual-Soundcard-Studio-Portable-v$Version-win-$Arch.zip"
$zipOut  = Join-Path $legacyDist $zipName
Write-Host "[8/8] Packaging portable archive ($zipName)..."
if (Test-Path $zipOut) { Remove-Item $zipOut -Force }
Compress-Archive -Path (Join-Path $dist '*') -DestinationPath $zipOut -Force

Write-Host ''
Write-Host "Build ($Arch) succeeded! Artifacts in: $legacyDist"
Get-ChildItem $legacyDist -File | Format-Table Name, Length -AutoSize
