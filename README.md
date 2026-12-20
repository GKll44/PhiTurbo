# PhiTurbo

A cross-platform Phigros simulator made with C++20. It doesn't come with commercial songs, players have to provide their own charts.

## build

### Windows(x64 / ARM64)

Prerequisites:

- Visual Studio (including MSVC, CMake, Ninja, and Windows SDK)
- For ARM64, you also need 'MSVC v145 - C++ ARM64 build tools' and the Windows SDK ARM64 components, and you should first build the ARM64 version of the GLFW static library

Run it in the project's root directory:

```powershell
cd PhiTurbo
powershell -ExecutionPolicy Bypass -File build_win.ps1

# windows-aarch64
powershell -ExecutionPolicy Bypass -File build_glfw_arm64.ps1
powershell -ExecutionPolicy Bypass -File build_win.ps1 -Arch arm64
```

When running the executable, make sure your working directory is the source folder that has `assets/`.

### Android

Prerequisites: Android SDK/NDK, JDK, Python, and build-tools (`aapt2`, `d8`, `zipalign`, `apksigner`)

Windows(PowerShell)：

```powershell
cd PhiTurbo
powershell -ExecutionPolicy Bypass -File build_android.ps1 -Abi arm64-v8a
```

Git Bash / MSYS：

```bash
cd PhiTurbo
./build_android.sh arm64-v8a
```

The build output is located at `build/PhiTurbo-<ABI>.apk`. By default, `arm64-v8a` uses API 24, and `armeabi-v7a` uses API 21; the target SDK is 33.

### iOS

`CMakeLists.txt` sets up the `IOS` branch, builds it as a dynamic library, and links it with frameworks like OpenGLES, UIKit, Foundation, etc. The platform code is in `platform/platform_ios.mm`. The repo doesn't have a one-click iOS build script right now, so you'll have to use the Xcode toolchain to set up the CMake generator and signing yourself.

This project is released under the GNU Affero General Public License v3.0. Check out [LICENSE.txt](LICENSE.txt) for details. It includes third-party stuff like GLFW, glad, miniz, miniaudio, stb, and more, with licenses in their respective source folders. PhiTurbo isn’t officially linked to Phigros / YuanJiao Network; it’s just an independently made chart player.