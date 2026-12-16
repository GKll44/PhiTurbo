# Windows build script: sets up MSVC + Windows SDK env, then runs CMake/Ninja.
# Usage: powershell -ExecutionPolicy Bypass -File build_win.ps1

param(
    [string]$Config = "Release",
    [string]$BuildDir = "$PSScriptRoot\build\win"
)

$ErrorActionPreference = "Stop"

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsRoot = & $vswhere -latest -products * -property installationPath
if (-not $vsRoot) { throw "Visual Studio not found" }

$msvcRoot = Get-ChildItem "$vsRoot\VC\Tools\MSVC" | Sort-Object Name -Descending | Select-Object -First 1
if (-not $msvcRoot) { throw "MSVC toolset not found" }
$msvcDir = $msvcRoot.FullName

$sdkCandidates = @("$env:ProgramFiles\Windows Kits\10", "F:\Windows Kits\10", "D:\Windows Kits\10")
$sdkRoot = $sdkCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $sdkRoot) { throw "Windows SDK not found" }

$sdkVer = (Get-ChildItem "$sdkRoot\Include" | Where-Object { $_.Name -match '^[0-9]+\.' } |
           Sort-Object Name -Descending | Select-Object -First 1).Name

$cmake = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

$env:PATH = "$msvcDir\bin\Hostx64\x64;$sdkRoot\bin\$sdkVer\x64;$env:PATH"
$env:INCLUDE = "$msvcDir\include;$sdkRoot\Include\$sdkVer\ucrt;$sdkRoot\Include\$sdkVer\um;$sdkRoot\Include\$sdkVer\shared;$sdkRoot\Include\$sdkVer\winrt;$sdkRoot\Include\$sdkVer\cppwinrt"
$env:LIB = "$msvcDir\lib\x64;$sdkRoot\Lib\$sdkVer\ucrt\x64;$sdkRoot\Lib\$sdkVer\um\x64"
$env:VSLANG = "1033"

Write-Host "MSVC   : $msvcDir"
Write-Host "SDK    : $sdkVer"
Write-Host "CMake  : $cmake"

$cmakeArgs = @(
    "-S", $PSScriptRoot,
    "-B", $BuildDir,
    "-G", "Ninja",
    "-DCMAKE_BUILD_TYPE=$Config",
    "-DCMAKE_MAKE_PROGRAM=$ninja",
    "-DCMAKE_C_COMPILER=cl",
    "-DCMAKE_CXX_COMPILER=cl",
    "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
)
& $cmake @cmakeArgs
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

& $cmake --build $BuildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "Build failed" }

Write-Host ""
Write-Host "Done: $BuildDir\PhiTurbo.exe"
