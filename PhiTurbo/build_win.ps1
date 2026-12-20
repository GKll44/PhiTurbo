# Windows build script: x64 uses Ninja + manual MSVC env; arm64 uses VS generator -A ARM64.
# Usage: powershell -ExecutionPolicy Bypass -File build_win.ps1 [-Arch x64|arm64|Win32]

param(
    [string]$Config = "Release",
    [ValidateSet("x64", "arm64")]
    [string]$Arch = "x64",
    [string]$BuildDir = ""
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
if (-not $BuildDir) {
    $BuildDir = if ($Arch -eq "x64") { "$root\build\win" } else { "$root\build\win-$Arch" }
}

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

# ---------------- arm64: 交叉编译，用 VS 生成器 + -A ARM64 ----------------
# 依赖 VS 组件 "MSVC v145 - C++ ARM64 build tools"（在 VS Installer 勾选）
if ($Arch -eq "arm64") {
    $armBin = "$msvcDir\bin\Hostx64\arm64"
    if (-not (Test-Path "$armBin\cl.exe")) {
        throw "缺少 ARM64 交叉编译工具: $armBin\cl.exe`n请在 VS Installer 勾选组件 'MSVC v145 - C++ ARM64 build tools (Latest)' 后重试。"
    }
    $vsVer = & $vswhere -latest -products * -property installationVersion
    $vsMajor = ($vsVer -split '\.')[0]
    $generator = "Visual Studio $vsMajor 2026"
    if ($vsMajor -eq "17") { $generator = "Visual Studio 17 2022" }
    Write-Host "MSVC    : $msvcDir (Hostx64\arm64)"
    Write-Host "SDK     : $sdkVer"
    Write-Host "Generator: $generator -A ARM64"

    & $cmake -S $root -B $BuildDir -G $generator -A "ARM64" `
        "-DCMAKE_EXPORT_COMPILE_COMMANDS=ON"
    if ($LASTEXITCODE -ne 0) { throw "CMake configure (ARM64) failed" }
    & $cmake --build $BuildDir --config $Config --parallel
    if ($LASTEXITCODE -ne 0) { throw "Build (ARM64) failed" }
    $exe = "$BuildDir\$Config\PhiTurbo.exe"
    Write-Host ""
    Write-Host "Done: $exe"
    return
}

# ---------------- x64: 原有 Ninja 流程 ----------------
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
