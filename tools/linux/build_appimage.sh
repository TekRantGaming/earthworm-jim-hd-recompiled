#!/usr/bin/env bash
# Packs the Linux release from the builds tools/linux/build_linux.sh made: one folder, shipped two ways.
#
#   wsl -d Ubuntu-24.04 -- bash ".../repo/tools/linux/build_appimage.sh" <version> [appimagetool]
#
# Output in <repo>/dist/linux:
#   EarthwormJimHD-v<version>-linux-x86_64.AppImage   the launcher and the game in one file (the TRG updater replaces
#                                                      it whole; RecompLauncher unpacks it and starts AppRun)
#   EarthwormJimHD-v<version>-linux-x86_64.tar.xz     the same folder as a tarball (RecompLauncher's standard)
#
# Portable: everything the launcher and the game write goes in an EarthwormJimHD folder beside the AppImage (or
# inside the unpacked folder), or in RECOMPLAUNCHER_DATA under RecompLauncher. Nothing goes in ~/.local, ~/.config
# or ~/.cache.
set -euo pipefail
VERSION="${1:?version}"
TOOL="${2:-${APPIMAGETOOL:-}}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
GAME="$ROOT/ewj/out/build/ewj-linux-release"
LAUNCHER="$ROOT/launcher/build-linux"
SDK="$ROOT/tools/rexglue/linux-amd64/lib"
OUTDIR="$ROOT/dist/linux"
WORK="$ROOT/dist/linux-work"
APPDIR="$WORK/EarthwormJimHD"
NAME="EarthwormJimHD-v$VERSION-linux-x86_64"

echo "== AppDir"
rm -rf "$WORK"
mkdir -p "$APPDIR/usr/bin" "$APPDIR/usr/lib" "$OUTDIR"
cp "$LAUNCHER/earthworm_jim_hd" "$GAME/earthworm_jim_hd_game" "$APPDIR/usr/bin/"
# The SDK's libraries the game loads beside itself (rpath $ORIGIN), and theirs: the release ones only. Paths may
# have spaces, so ldd's output is read line by line.
sdk_deps() {
  LD_LIBRARY_PATH="$SDK" ldd "$1" | sed -n 's/^[[:space:]]*[^ ]* => \(.*\) (0x[0-9a-f]*)$/\1/p' | while IFS= read -r dep; do
    case "$dep" in "$SDK"/*) printf '%s\n' "$dep" ;; esac
  done
}
copy_deps() {
  sdk_deps "$1" | while IFS= read -r dep; do
    target="$APPDIR/usr/bin/$(basename "$dep")"
    [ -e "$target" ] && continue
    cp -L "$dep" "$target"
    copy_deps "$target"
  done
}
# The SDK's modules are loaded at run time from beside the program, not linked: every release module.
for m in app apu apu-sdl3 base filesystem gpu gpu-xenos-null gpu-xenos-vulkan hid hid-sdl3 kernel ppc ui ui-sdl3 xam xbdm; do
  cp -L "$SDK/librex$m.so" "$APPDIR/usr/bin/"
done
cp -L "$SDK/libSDL3.so.0" "$APPDIR/usr/bin/"
copy_deps "$APPDIR/usr/bin/earthworm_jim_hd_game"
for f in "$APPDIR/usr/bin/"lib*.so*; do copy_deps "$f"; done
strip --strip-unneeded "$APPDIR/usr/bin/earthworm_jim_hd" "$APPDIR/usr/bin/earthworm_jim_hd_game" "$APPDIR/usr/bin/"*.so* 2>/dev/null || true
# Steam's own library, for online co-op over Steam (loaded at run time from beside the game), as Valve ships it.
cp "$GAME/libsteam_api.so" "$APPDIR/usr/bin/"
chmod 755 "$APPDIR/usr/bin/"*
# The SDK needs a recent C++ runtime (GLIBCXX_3.4.32); bundled for older systems, used only there (AppRun).
for lib in libstdc++.so.6 libgcc_s.so.1; do cp -L "/usr/lib/x86_64-linux-gnu/$lib" "$APPDIR/usr/lib/"; done
# The launcher's font (Noto Sans, OFL), which it looks for in usr/share/fonts.
FONTS="$ROOT/third_party/trg-launcher/launcher2/linux/fonts"
mkdir -p "$APPDIR/usr/share/fonts" "$APPDIR/usr/share/licenses/noto-sans"
cp "$FONTS/"NotoSans-*.ttf "$APPDIR/usr/share/fonts/"
cp "$FONTS/OFL.txt" "$APPDIR/usr/share/licenses/noto-sans/"
# The notices of what the launcher and the game are built from.
cp -r "$ROOT/tools/rexglue/linux-amd64/licenses" "$APPDIR/usr/share/licenses/rexglue"
mkdir -p "$APPDIR/usr/share/licenses/trg-launcher"
cp "$ROOT/third_party/trg-launcher/LICENSE" "$APPDIR/usr/share/licenses/trg-launcher/"
for d in imgui_src sdl2_src stb; do
  f=$(ls "$LAUNCHER/_deps/trg_${d}-src/"LICENSE* 2>/dev/null | head -1)
  [ -n "$f" ] && cp "$f" "$APPDIR/usr/share/licenses/trg-launcher/${d%_src}-$(basename "$f")"
done
cp "$ROOT/recomplauncher.json" "$APPDIR/recomplauncher.json"
cp "$ROOT/docs/images/icon.png" "$APPDIR/earthworm_jim_hd.png"
cat > "$APPDIR/earthworm_jim_hd.desktop" <<'EOF'
[Desktop Entry]
Type=Application
Name=Earthworm Jim HD Recompiled
Comment=Native PC port of the Xbox Live Arcade game
Exec=earthworm_jim_hd
Icon=earthworm_jim_hd
Categories=Game;
Terminal=false
EOF
cat > "$APPDIR/AppRun" <<'EOF'
#!/bin/sh
HERE="$(dirname "$(readlink -f "$0")")"
# Run from a copy beside the AppImage, not from its mount: the mount's helper ends as soon as it gets a signal, and
# Steam signals every process of a game at once when it stops it, so a game still quitting could lose its own code.
# The copy is made once per AppImage file (size and time: an update gets a new one) in the portable folder beside
# it, EarthwormJimHD/appimage; older copies are removed. EWJ_APPIMAGE_COPY=0 runs from the mount.
if [ -n "$APPIMAGE" ] && [ "${EWJ_APPIMAGE_COPY:-1}" != 0 ] && [ -z "$RECOMPLAUNCHER" ]; then
  ID="$(stat -c '%s-%Y' "$APPIMAGE" 2>/dev/null)"
  BASE="$(dirname "$APPIMAGE")/EarthwormJimHD/appimage"
  if [ -n "$ID" ] && [ ! -f "$BASE/$ID/.complete" ]; then
    for old in "$BASE"/*; do [ "$old" = "$BASE/$ID" ] || rm -rf "$old"; done
    PART="$BASE/.part-$$"
    rm -rf "$BASE/$ID"
    if mkdir -p "$PART" && cp -a "$HERE/." "$PART/" && touch "$PART/.complete"; then
      mv -T "$PART" "$BASE/$ID" 2>/dev/null || rm -rf "$PART"
    else
      rm -rf "$PART"
    fi
  fi
  if [ -n "$ID" ] && [ -f "$BASE/$ID/.complete" ]; then HERE="$BASE/$ID"; fi
fi
# Unpacked (the tarball, or RecompLauncher's install), the folder itself is the AppDir: the portable data goes in it.
[ -n "$APPDIR" ] || export APPDIR="$HERE"
# The graphics driver's own shader cache (Mesa, NVIDIA) goes in the portable folder too, not ~/.cache.
if [ -n "$RECOMPLAUNCHER_DATA" ]; then DATA="$RECOMPLAUNCHER_DATA"
elif [ -n "$APPIMAGE" ]; then DATA="$(dirname "$APPIMAGE")/EarthwormJimHD"
else DATA="$APPDIR/EarthwormJimHD"; fi
[ -n "$MESA_SHADER_CACHE_DIR" ] || export MESA_SHADER_CACHE_DIR="$DATA/cache/driver"
[ -n "$__GL_SHADER_DISK_CACHE_PATH" ] || export __GL_SHADER_DISK_CACHE_PATH="$DATA/cache/driver"
LIBS="$HERE/usr/bin"
# The bundled C++ runtime only when the system's is older than the one the game needs; a newer system copy is kept
# for the graphics drivers.
SYS_CXX="$(ldconfig -p 2>/dev/null | awk '/libstdc\+\+\.so\.6 .*x86-64/ {print $NF; exit}')"
if [ -z "$SYS_CXX" ] || ! grep -q GLIBCXX_3.4.32 "$SYS_CXX" 2>/dev/null; then LIBS="$LIBS:$HERE/usr/lib"; fi
export LD_LIBRARY_PATH="$LIBS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$HERE/usr/bin/earthworm_jim_hd" "$@"
EOF
chmod +x "$APPDIR/AppRun" "$APPDIR/usr/bin/earthworm_jim_hd" "$APPDIR/usr/bin/earthworm_jim_hd_game"

echo "== Game data check"
# Nothing from the game may ship: the player's own copy provides it.
if find "$APPDIR" \( -iname '*.xex' -o -iname '*.xexp' -o -iname '*.dat' -o -iname '*.xwb' -o -iname '*.xsb' \) | grep .; then
  echo "error: files from the game are in the AppDir (above)" >&2
  exit 1
fi
if grep -qaE 'EWJ_DEV_INPUT|EWJ_DUMP_IMAGE' "$APPDIR/usr/bin/earthworm_jim_hd_game"; then
  echo "error: the game has the test aids: build the release preset" >&2
  exit 1
fi

echo "== Missing libraries check"
for f in "$APPDIR/usr/bin/earthworm_jim_hd" "$APPDIR/usr/bin/earthworm_jim_hd_game" "$APPDIR/usr/bin/"*.so*; do
  if LD_LIBRARY_PATH="$APPDIR/usr/bin:$APPDIR/usr/lib" ldd "$f" | grep 'not found'; then
    echo "error: $f needs a library that is not there" >&2
    exit 1
  fi
done
echo "glibc needed: $(objdump -T "$APPDIR/usr/bin/"* 2>/dev/null | grep -o 'GLIBC_[0-9.]*' | sort -uV | tail -1)"

echo "== Tarball"
rm -f "$OUTDIR/$NAME.tar.xz"
tar -C "$WORK" -cJf "$OUTDIR/$NAME.tar.xz" EarthwormJimHD
ls -la "$OUTDIR/$NAME.tar.xz"

if [ -n "$TOOL" ]; then
  echo "== AppImage"
  rm -f "$OUTDIR/$NAME.AppImage"
  ARCH=x86_64 "$TOOL" --appimage-extract-and-run "$APPDIR" "$OUTDIR/$NAME.AppImage" > "$WORK/appimagetool.log" 2>&1 ||
    { tail -20 "$WORK/appimagetool.log"; exit 1; }
  ls -la "$OUTDIR/$NAME.AppImage"
fi
(cd "$OUTDIR" && sha256sum "$NAME".*)
