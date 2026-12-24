#!/usr/bin/env bash
set -euo pipefail

ABI="${1:-arm64-v8a}"
API="${2:-}"
ROOT="$(cd "$(dirname "$0")" && pwd)"

# armeabi-v7a 用 API 21（覆盖更多 32 位老设备），其余 ABI 维持 24
if [ -z "$API" ]; then
    if [ "$ABI" = "armeabi-v7a" ]; then API=21; else API=24; fi
fi

w() {
    if command -v cygpath >/dev/null 2>&1; then cygpath -w "$1"; else printf '%s' "$1"; fi
}

SDK_CANDIDATES=("${ANDROID_HOME:-}" "${ANDROID_SDK_ROOT:-}" "$(w "$LOCALAPPDATA")/Android/Sdk" "F:/Android/android-sdk")
SDK=""
for c in "${SDK_CANDIDATES[@]}"; do
    [ -n "$c" ] && [ -d "$c/platforms" ] && { SDK="$c"; break; }
done
[ -n "$SDK" ] || { echo "Android SDK not found (set ANDROID_HOME)" >&2; exit 1; }

NDK_CANDIDATES=("${ANDROID_NDK_HOME:-}" "F:/Android/android-ndk-r28b" "$SDK/ndk/28.1.13356709")
NDK=""
for c in "${NDK_CANDIDATES[@]}"; do
    [ -n "$c" ] && [ -f "$c/build/cmake/android.toolchain.cmake" ] && { NDK="$c"; break; }
done
[ -n "$NDK" ] || { echo "Android NDK not found" >&2; exit 1; }

# 平台：取编号最大的含 android.jar 的目录
ANDROID_JAR=""
for d in $(ls -1 "$SDK/platforms" 2>/dev/null | sort -r); do
    if [ -f "$SDK/platforms/$d/android.jar" ]; then ANDROID_JAR="$SDK/platforms/$d/android.jar"; break; fi
done
[ -n "$ANDROID_JAR" ] || { echo "no platform with android.jar under $SDK/platforms" >&2; exit 1; }

BT_DIR="$(ls -1 "$SDK/build-tools" 2>/dev/null | sort -r | head -1)"
BT="$SDK/build-tools/$BT_DIR"
[ -x "$BT/aapt2.exe" ] || [ -x "$BT/aapt2" ] || { echo "build-tools not found" >&2; exit 1; }
AAPT2="$BT/aapt2"; [ -x "$AAPT2.exe" ] && AAPT2="$AAPT2.exe"
ZIPALIGN="$BT/zipalign"; [ -x "$ZIPALIGN.exe" ] && ZIPALIGN="$ZIPALIGN.exe"

# CMake / Ninja：优先 VS 自带（Windows），否则用 PATH 里的
CMAKE="${CMAKE:-}"
NINJA="${NINJA:-}"
if [ -z "$CMAKE" ]; then
    VS_CMAKE="/f/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe"
    if [ -x "$VS_CMAKE" ]; then
        CMAKE="$VS_CMAKE"
        NINJA="${NINJA:-/f/Microsoft Visual Studio/18/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe}"
    else
        CMAKE="cmake"; NINJA="${NINJA:-ninja}"
    fi
fi

BUILD_DIR="$ROOT/build/android-$ABI"
INTERM="$ROOT/build/apk-$ABI"
STAGING="$INTERM/assets-root"

echo "SDK        : $SDK"
echo "NDK        : $NDK"
echo "build-tools: $BT_DIR"
echo "android.jar: $ANDROID_JAR"
echo "ABI / API  : $ABI / $API"

# ---------- 1) native ----------
"$CMAKE" -S "$(w "$ROOT")" -B "$(w "$BUILD_DIR")" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    "-DCMAKE_MAKE_PROGRAM=$(w "$NINJA")" \
    "-DCMAKE_TOOLCHAIN_FILE=$(w "$NDK/build/cmake/android.toolchain.cmake")" \
    "-DANDROID_ABI=$ABI" \
    "-DANDROID_PLATFORM=android-$API" \
    -DANDROID_STL=c++_static

"$CMAKE" --build "$(w "$BUILD_DIR")" --parallel

SO="$BUILD_DIR/libphiturbo.so"
[ -f "$SO" ] || { echo "libphiturbo.so not produced" >&2; exit 1; }

STRIP="$(ls -1 "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip.exe 2>/dev/null | head -1 || true)"
[ -n "$STRIP" ] || STRIP="$(ls -1 "$NDK"/toolchains/llvm/prebuilt/*/bin/llvm-strip 2>/dev/null | head -1 || true)"
if [ -n "$STRIP" ]; then
    "$STRIP" --strip-unneeded "$SO"
    echo "stripped: $(du -h "$SO" | cut -f1)"
fi

# ---------- 2) assets staging ----------
mkdir -p "$STAGING"
for d in assets res; do
    [ -d "$ROOT/$d" ] && mkdir -p "$STAGING/$d" && cp -r "$ROOT/$d/." "$STAGING/$d/"
done

# ---------- 3) java -> dex ----------
RUN_TAG="$ABI-$(date +%s)"
CLASSES="$INTERM/classes-$RUN_TAG"
DEX="$INTERM/dex-$RUN_TAG"
mkdir -p "$CLASSES" "$DEX"

JAVA_FILES=$(find "$ROOT/android/java" -name '*.java')
javac -encoding UTF-8 -source 8 -target 8 \
    -bootclasspath "$ANDROID_JAR" -classpath "$ANDROID_JAR" \
    -d "$CLASSES" $JAVA_FILES

CLASS_FILES=$(find "$CLASSES" -name '*.class')
[ -n "$CLASS_FILES" ] || { echo "no .class produced" >&2; exit 1; }
java -cp "$BT/lib/d8.jar" com.android.tools.r8.D8 \
    --lib "$ANDROID_JAR" --min-api "$API" --output "$DEX" $CLASS_FILES

# ---------- 4) 资源 + 清单 ----------
# 主题与 drawable 是真正的 Android 资源，必须先 compile 再 link，否则 @style/@drawable 找不到
RES_ZIP="$INTERM/res-$RUN_TAG.zip"
"$AAPT2" compile --dir "$ROOT/android/res" -o "$RES_ZIP"
"$AAPT2" link -o "$INTERM/base-$RUN_TAG.apk" -I "$ANDROID_JAR" \
    --manifest "$ROOT/android/AndroidManifest.xml" \
    -A "$STAGING" \
    --min-sdk-version "$API" --target-sdk-version 33 \
    "$RES_ZIP"

# ---------- 5) 塞入 dex + so ----------
python "$ROOT/android/pack_apk.py" "$INTERM/base-$RUN_TAG.apk" "$INTERM/packed-$RUN_TAG.apk" "$DEX/classes.dex" "$ABI" "$SO"

# ---------- 6) align + sign ----------
"$ZIPALIGN" -f 4 "$INTERM/packed-$RUN_TAG.apk" "$INTERM/aligned-$RUN_TAG.apk"

KS="$ROOT/android/debug.keystore"
if [ ! -f "$KS" ]; then
    keytool -genkeypair -keystore "$KS" -alias androiddebugkey -storepass android \
        -keypass android -dname "CN=Android Debug,O=Android,C=US" \
        -keyalg RSA -keysize 2048 -validity 10000 >/dev/null 2>&1
fi

OUT_APK="$ROOT/build/PhiTurbo-$ABI.apk"
java -jar "$BT/lib/apksigner.jar" sign \
    --ks "$KS" --ks-pass pass:android --key-pass pass:android \
    --out "$OUT_APK" "$INTERM/aligned-$RUN_TAG.apk"

echo ""
echo "APK: $OUT_APK ($(du -h "$OUT_APK" | cut -f1))"
