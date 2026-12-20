# Android build script: NDK -> libphiturbo.so -> javac/d8 -> aapt2 -> zipalign -> apksigner
# Usage: powershell -ExecutionPolicy Bypass -File build_android.ps1 [-Abi arm64-v8a]

param(
    [string]$Abi = "arm64-v8a",
    [string]$ApiLevel = ""
)

$ErrorActionPreference = "Continue"
$root = $PSScriptRoot

# armeabi-v7a 用 API 21（覆盖更多 32 位老设备），其余 ABI 维持 24
if (-not $ApiLevel) {
    $ApiLevel = if ($Abi -eq "armeabi-v7a") { "21" } else { "24" }
}
Write-Host "ABI / API  : $Abi / $ApiLevel"

# ---------------- locate SDK / NDK / tools ----------------
$sdkCandidates = @(
    $env:ANDROID_HOME,
    $env:ANDROID_SDK_ROOT,
    "$env:LOCALAPPDATA\Android\Sdk",
    "F:\Android\android-sdk"
) | Where-Object { $_ -and (Test-Path "$_\platforms") }
$sdk = $sdkCandidates | Select-Object -First 1
if (-not $sdk) { throw "Android SDK not found (set ANDROID_HOME)" }

$ndkCandidates = @(
    $env:ANDROID_NDK_HOME,
    "F:\Android\android-ndk-r28b",
    "$sdk\ndk\28.1.13356709"
) | Where-Object { $_ -and (Test-Path "$_\build\cmake\android.toolchain.cmake") }
$ndk = $ndkCandidates | Select-Object -First 1
if (-not $ndk) { throw "Android NDK not found" }

$platforms = Get-ChildItem "$sdk\platforms" -Directory |
             Where-Object { Test-Path (Join-Path $_.FullName "android.jar") } |
             Sort-Object Name -Descending
if (-not $platforms) { throw "no platform with android.jar under $sdk\platforms" }
$androidJar = Join-Path $platforms[0].FullName "android.jar"
$bt = (Get-ChildItem "$sdk\build-tools" | Sort-Object Name -Descending | Select-Object -First 1).FullName

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vsRoot = & $vswhere -latest -products * -property installationPath
$cmake = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
$ninja = "$vsRoot\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"

Write-Host "SDK      : $sdk"
Write-Host "NDK      : $ndk"
Write-Host "build-tools: $bt"
Write-Host "android.jar: $androidJar"

$buildDir = "$root\build\android-$Abi"
$interm   = "$root\build\apk-$Abi"
$staging  = "$interm\assets-root"

# ---------------- 1) native ----------------
& $cmake -S $root -B $buildDir -G Ninja `
    -DCMAKE_BUILD_TYPE=Release `
    "-DCMAKE_MAKE_PROGRAM=$ninja" `
    -DCMAKE_TOOLCHAIN_FILE="$ndk\build\cmake\android.toolchain.cmake" `
    "-DANDROID_ABI=$Abi" `
    "-DANDROID_PLATFORM=android-$ApiLevel" `
    -DANDROID_STL=c++_static
if ($LASTEXITCODE -ne 0) { throw "CMake configure failed" }

& $cmake --build $buildDir --parallel
if ($LASTEXITCODE -ne 0) { throw "native build failed" }

$so = "$buildDir\libphiturbo.so"
if (-not (Test-Path $so)) { throw "libphiturbo.so not produced" }

# Strip debug symbols: ~21MB -> ~5MB
$strip = Get-ChildItem "$ndk\toolchains\llvm\prebuilt\*\bin" -Filter "llvm-strip.exe" -ErrorAction SilentlyContinue | Select-Object -First 1
if ($strip) {
    & $strip.FullName --strip-unneeded $so
    Write-Host "stripped: $([math]::Round((Get-Item $so).Length / 1MB, 1)) MB"
}

# ---------------- 2) assets staging ----------------
# The APK must keep both assets/ and res/ dirs; game reads paths like "assets/font.ttf"
New-Item -ItemType Directory -Force -Path $staging | Out-Null
foreach ($d in @("assets", "res")) {
    $dst = Join-Path $staging $d
    if (Test-Path $dst) { Remove-Item -Recurse -Force $dst }
    Copy-Item -Recurse -Force (Join-Path $root $d) $dst
}

# ---------------- 3) java -> dex ----------------
$classesDir = "$interm\classes"
$dexDir = "$interm\dex"
Remove-Item -Recurse -Force $classesDir, $dexDir, "$interm\base.apk", "$interm\packed.apk", "$interm\aligned.apk" -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force -Path $classesDir, $dexDir | Out-Null

$javaFiles = @(Get-ChildItem -Recurse "$root\android\java" -Filter *.java | ForEach-Object { $_.FullName })
$javacArgs = @("-encoding", "UTF-8", "-source", "8", "-target", "8", "-bootclasspath", $androidJar,
               "-classpath", $androidJar, "-d", $classesDir) + $javaFiles
& javac @javacArgs
if ($LASTEXITCODE -ne 0) { throw "javac failed" }

$classFiles = @(Get-ChildItem -Recurse $classesDir -Filter *.class | ForEach-Object { $_.FullName })
if ($classFiles.Count -eq 0) { throw "no .class produced" }
$d8Args = @("-cp", "$bt\lib\d8.jar", "com.android.tools.r8.D8",
            "--lib", $androidJar, "--min-api", $ApiLevel, "--output", $dexDir) + $classFiles
& java @d8Args
if ($LASTEXITCODE -ne 0) { throw "d8 failed" }

# ---------------- 4) resources + manifest ----------------
# Launcher icons are real Android resources (PNG in mipmap-*). They must be
# compiled by aapt2 into .flat and linked, otherwise @mipmap/ic_launcher
# in AndroidManifest.xml has no resource ID (-A only adds raw asset files).
$resZip = "$interm\res.zip"
& "$bt\aapt2.exe" compile --dir "$root\android\res" -o $resZip
if ($LASTEXITCODE -ne 0) { throw "aapt2 compile res failed" }

$aaptArgs = @("link", "-o", "$interm\base.apk", "-I", $androidJar,
              "--manifest", "$root\android\AndroidManifest.xml",
              "-A", $staging,
              "--min-sdk-version", $ApiLevel, "--target-sdk-version", "33",
              $resZip)
& "$bt\aapt2.exe" @aaptArgs
if ($LASTEXITCODE -ne 0) { throw "aapt2 link failed" }

# ---------------- 5) inject dex + so ----------------
& python "$root\android\pack_apk.py" "$interm\base.apk" "$interm\packed.apk" "$dexDir\classes.dex" $Abi $so
if ($LASTEXITCODE -ne 0) { throw "pack_apk failed" }

# ---------------- 6) align + sign ----------------
& "$bt\zipalign.exe" -f 4 "$interm\packed.apk" "$interm\aligned.apk"
if ($LASTEXITCODE -ne 0) { throw "zipalign failed" }

$ks = "$root\android\debug.keystore"
if (-not (Test-Path $ks)) {
    & keytool -genkeypair -keystore $ks -alias androiddebugkey -storepass android `
        -keypass android -dname "CN=Android Debug,O=Android,C=US" `
        -keyalg RSA -keysize 2048 -validity 10000 2>&1 | Out-Null
}

$outApk = "$root\build\PhiTurbo-$Abi.apk"
$signArgs = @("-jar", "$bt\lib\apksigner.jar", "sign",
              "--ks", $ks, "--ks-pass", "pass:android", "--key-pass", "pass:android",
              "--out", $outApk, "$interm\aligned.apk")
& java @signArgs
if ($LASTEXITCODE -ne 0) { throw "apksigner failed" }

Write-Host ""
Write-Host "APK: $outApk ($([math]::Round((Get-Item $outApk).Length / 1MB, 1)) MB)"
