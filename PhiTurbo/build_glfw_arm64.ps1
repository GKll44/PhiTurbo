# 为 Windows ARM64 交叉编译 GLFW 3.4 静态库 (glfw3.lib)，供 PhiTurbo 链接。
# 产物写入 NuGet 包目录 .../glfw.3.5.1/build/native/lib/static/v145/ARM64/glfw3.lib，
# 这样 CMakeLists.txt 与 .vcxproj 的 ARM64 配置都能自动找到。
#
# 前置条件：
#   1. VS Installer 勾选 "MSVC v145 - C++ ARM64 build tools (Latest)"
#   2. VS Installer 勾选 "Windows 11 SDK (ARM64)"（或对应版本的 ARM64 组件）
#
# Usage: powershell -ExecutionPolicy Bypass -File build_glfw_arm64.ps1

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsRoot = & $vswhere -latest -products * -property installationPath
if (-not $vsRoot) { throw "Visual Studio not found" }

$msvcRoot = Get-ChildItem "$vsRoot\VC\Tools\MSVC" | Sort-Object Name -Descending | Select-Object -First 1
$msvcDir = $msvcRoot.FullName
$armBin = "$msvcDir\bin\Hostx64\arm64"
if (-not (Test-Path "$armBin\cl.exe")) {
    throw "缺少 ARM64 交叉编译工具: $armBin\cl.exe`n请在 VS Installer 勾选 'MSVC v145 - C++ ARM64 build tools (Latest)' 后重试。"
}

$cmake = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$vsVer = & $vswhere -latest -products * -property installationVersion
$vsMajor = ($vsVer -split '\.')[0]
$generator = "Visual Studio $vsMajor 2026"
if ($vsMajor -eq "17") { $generator = "Visual Studio 17 2022" }

# 1) 解压 GLFW 源码
$srcRoot = "$root\build\glfw-arm64-src"
$srcZip = "$root\third_party\glfw\glfw-3.4.zip"
if (-not (Test-Path $srcZip)) { throw "GLFW 源码归档缺失: $srcZip" }
if (-not (Test-Path "$srcRoot\CMakeLists.txt")) {
    Write-Host "解压 GLFW 源码 -> $srcRoot"
    Expand-Archive -Force -Path $srcZip -DestinationPath $root\build
    Move-Item -Force "$root\build\glfw-3.4" $srcRoot
}

# 2) 用 ARM64 交叉工具编译静态库（关闭 examples/tests/docs 加速）
$buildDir = "$root\build\glfw-arm64-build"
& $cmake -S $srcRoot -B $buildDir -G $generator -A "ARM64" `
    "-DBUILD_SHARED_LIBS=OFF" `
    "-DGLFW_BUILD_EXAMPLES=OFF" `
    "-DGLFW_BUILD_TESTS=OFF" `
    "-DGLFW_BUILD_DOCS=OFF" `
    "-DGLFW_INSTALL=OFF"
if ($LASTEXITCODE -ne 0) { throw "GLFW configure failed" }
& $cmake --build $buildDir --config Release --parallel
if ($LASTEXITCODE -ne 0) { throw "GLFW build failed" }

# 3) 拷到 NuGet 包约定路径
$lib = Get-ChildItem -Recurse "$buildDir" -Filter "glfw3.lib" | Select-Object -First 1
if (-not $lib) { throw "glfw3.lib not produced" }
$dstDir = "$root\..\packages\glfw.3.5.1\build\native\lib\static\v145\ARM64"
New-Item -ItemType Directory -Force -Path $dstDir | Out-Null
Copy-Item -Force $lib.FullName "$dstDir\glfw3.lib"

Write-Host ""
Write-Host "GLFW ARM64 lib: $dstDir\glfw3.lib ($([math]::Round((Get-Item "$dstDir\glfw3.lib").Length / 1KB, 0)) KB)"
Write-Host "现在可以运行: build_win.ps1 -Arch arm64"
