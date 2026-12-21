#!/usr/bin/env bash
# Builds the experimental Android APK (arm64-v8a, or x86_64 for the emulator) on Linux or WSL.
#
# Needs:
#   - setup.ps1 -Linux done (the generated code and tools/rexglue/linux-amd64, the code generator).
#   - A ReXGlue SDK v0.12.0 checkout with its submodules, in REXGLUE_SRC. This script applies
#     android/rexglue-0.12.0-android.patch to it once (Android support and two fixes).
#   - The Android SDK in ANDROID_HOME with an NDK (30 tested), build-tools and platforms/android-36.
#   - A JDK 17 or newer (javac on PATH), CMake 3.28 or newer, Ninja and python3.
#
#   REXGLUE_SRC=~/rexglue-sdk ANDROID_HOME=~/android-sdk android/build.sh [version]
#
# Signing: set KEYSTORE, KEY_ALIAS and KEYSTORE_PASS for a release key. Without them the APK is signed
# with a debug key made in the build folder. ABI=x86_64 builds for the Android emulator.
# Everything is built in android/build. The APK lands in android/build/.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
VERSION="${1:-2.1.0}"
ABI="${ABI:-arm64-v8a}"
JOBS="${JOBS:-$(nproc)}"
: "${REXGLUE_SRC:?set REXGLUE_SRC to a ReXGlue SDK v0.12.0 checkout}"
: "${ANDROID_HOME:?set ANDROID_HOME to the Android SDK}"
case "$ABI" in
  arm64-v8a) ARCH=arm64; TRIPLE=aarch64-linux-android ;;
  x86_64) ARCH=x86_64; TRIPLE=x86_64-linux-android ;;
  *) echo "ABI must be arm64-v8a or x86_64"; exit 1 ;;
esac
B="$ROOT/android/build"; mkdir -p "$B"
NDK=$(ls -d "$ANDROID_HOME"/ndk/* | sort -V | tail -1); TC="$NDK/toolchains/llvm/prebuilt/linux-x86_64"
BT=$(ls -d "$ANDROID_HOME"/build-tools/* | sort -V | tail -1)
JAR="$ANDROID_HOME/platforms/android-36/android.jar"
SDK="$B/rexglue-android-$ARCH"
NDK_ARGS=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" -DANDROID_ABI="$ABI"
  -DANDROID_PLATFORM=android-29 -DANDROID_STL=c++_shared -DCMAKE_BUILD_TYPE=Release -DREXGLUE_ENABLE_TRACY=OFF)

echo "== ReXGlue SDK for Android ($ABI)"
PATCH="$ROOT/android/rexglue-0.12.0-android.patch"
if git -C "$REXGLUE_SRC" apply --ignore-whitespace --check "$PATCH" 2>/dev/null; then
  git -C "$REXGLUE_SRC" apply --ignore-whitespace "$PATCH"
elif ! git -C "$REXGLUE_SRC" apply --ignore-whitespace --check --reverse "$PATCH" 2>/dev/null; then
  echo "the Android patch neither applies to $REXGLUE_SRC nor is applied there: is it v0.12.0?"; exit 1
fi
cmake -S "$REXGLUE_SRC" -B "$B/sdk-$ARCH" "${NDK_ARGS[@]}" -DCMAKE_CXX_STANDARD=23 -DREXGLUE_BUILD_TESTS=OFF \
  -DCMAKE_INSTALL_PREFIX="$SDK" > "$B/sdk-configure-$ARCH.log" 2>&1 || { tail -30 "$B/sdk-configure-$ARCH.log"; exit 1; }
cmake --build "$B/sdk-$ARCH" -j "$JOBS" 2>&1 | tail -3
cmake --install "$B/sdk-$ARCH" > /dev/null
# The installed code generator is an Android program; the build runs the PC one of the same version.
if [ ! -f "$SDK/bin/rexglue.android" ]; then mv "$SDK/bin/rexglue" "$SDK/bin/rexglue.android"; fi
printf '#!/usr/bin/env bash\nexec "%s" "$@"\n' "$ROOT/tools/rexglue/linux-amd64/bin/rexglue" > "$SDK/bin/rexglue"
chmod +x "$SDK/bin/rexglue"

echo "== game ($ABI)"
cmake -S "$ROOT/ewj" -B "$B/game-$ARCH" "${NDK_ARGS[@]}" -DCMAKE_PREFIX_PATH="$SDK" -DCMAKE_FIND_ROOT_PATH="$SDK" \
  > "$B/game-configure-$ARCH.log" 2>&1 || { tail -30 "$B/game-configure-$ARCH.log"; exit 1; }
cmake --build "$B/game-$ARCH" -j "$JOBS" 2>&1 | tail -3

echo "== APK"
S="$B/stage-$ARCH"; rm -rf "$S"; mkdir -p "$S/classes" "$S/dex" "$S/lib/$ABI" "$S/assets/licenses"
# SDL's Java activity, which loads libmain.so and calls its SDL_main (ewj/src/android_main.cpp).
find "$REXGLUE_SRC/thirdparty/sdl3/android-project/app/src/main/java" -name '*.java' | sed 's/.*/"&"/' > "$S/sources.txt"
javac -nowarn -source 11 -target 11 -classpath "$JAR" -d "$S/classes" @"$S/sources.txt"
mapfile -t classes < <(find "$S/classes" -name '*.class')
"$BT/d8" --release --min-api 29 --lib "$JAR" --output "$S/dex" "${classes[@]}"
cp -r "$SDK/licenses/." "$S/assets/licenses/"
mv "$S/assets/licenses/LICENSE" "$S/assets/licenses/ReXGlue-LICENSE"
cp "$ROOT/LICENSE" "$S/assets/licenses/EarthwormJimHD-Recompiled-LICENSE"
"$BT/aapt2" compile -o "$S/res.zip" --dir "$ROOT/android/res"
IFS=. read -r MA MI PA <<< "$VERSION"
"$BT/aapt2" link -o "$S/base.apk" -I "$JAR" --manifest "$ROOT/android/AndroidManifest.xml" -R "$S/res.zip" \
  -A "$S/assets" --version-code $((MA * 10000 + MI * 100 + PA)) --version-name "$VERSION-experimental" --auto-add-overlay
cp "$B/game-$ARCH/libmain.so" "$SDK/lib/"*.so "$TC/sysroot/usr/lib/$TRIPLE/libc++_shared.so" "$S/lib/$ABI/"
"$TC/bin/llvm-strip" --strip-unneeded "$S/lib/$ABI/"*.so
# The SDK finds its modules beside librexbase.so, so the libraries are extracted at install (extractNativeLibs).
python3 - "$S" "$ABI" <<'PY'
import os, sys, zipfile
s, abi = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(os.path.join(s, "base.apk"), "a") as z:
    z.write(os.path.join(s, "dex", "classes.dex"), "classes.dex", zipfile.ZIP_DEFLATED)
    for name in sorted(os.listdir(os.path.join(s, "lib", abi))):
        z.write(os.path.join(s, "lib", abi, name), f"lib/{abi}/{name}", zipfile.ZIP_DEFLATED, compresslevel=9)
PY
"$BT/zipalign" -f -P 16 4 "$S/base.apk" "$S/aligned.apk"
OUT="$B/EarthwormJimHD-v$VERSION-android-$ARCH-experimental.apk"
if [ -n "${KEYSTORE:-}" ]; then
  : "${KEY_ALIAS:?set KEY_ALIAS}" "${KEYSTORE_PASS:?set KEYSTORE_PASS}"
  export KEYSTORE_PASS
  "$BT/apksigner" sign --ks "$KEYSTORE" --ks-key-alias "$KEY_ALIAS" --ks-pass env:KEYSTORE_PASS \
    --key-pass env:KEYSTORE_PASS --out "$OUT" "$S/aligned.apk"
else
  [ -f "$B/debug.keystore" ] || keytool -genkeypair -keystore "$B/debug.keystore" -storepass android \
    -keypass android -alias debug -keyalg RSA -keysize 2048 -validity 3650 -dname "CN=Android Debug" > /dev/null
  "$BT/apksigner" sign --ks "$B/debug.keystore" --ks-key-alias debug --ks-pass pass:android \
    --key-pass pass:android --out "$OUT" "$S/aligned.apk"
fi
rm -f "$OUT.idsig"
"$BT/apksigner" verify "$OUT"
ls -la "$OUT"
