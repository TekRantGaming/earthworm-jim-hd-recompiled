#!/usr/bin/env bash
# Tests the Linux release in WSL as RecompLauncher runs it: the tarball unpacked, APPIMAGE unset, APPDIR set,
# RECOMPLAUNCHER=1 and RECOMPLAUNCHER_DATA in the folder. Everything stays in <work>/linux-test.
#   bash test_wsl.sh <version> <work folder> <the game's package file>
set -uo pipefail
VERSION="$1"; WORK="$2"; PACKAGE="$3"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
T="$WORK/linux-test"
rm -rf "$T"; mkdir -p "$T"
tar -C "$T" -xJf "$ROOT/dist/linux/EarthwormJimHD-v$VERSION-linux-x86_64.tar.xz"
I="$T/EarthwormJimHD"
export RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$I/recompdata" APPDIR="$I"
export XDG_DATA_HOME="$T/xdg/data" XDG_CACHE_HOME="$T/xdg/cache" XDG_CONFIG_HOME="$T/xdg/config"
unset APPIMAGE
mkdir -p "$RECOMPLAUNCHER_DATA" "$XDG_DATA_HOME" "$XDG_CACHE_HOME" "$XDG_CONFIG_HOME"
cd "$T"
echo "== prepare"
"$I/AppRun" --prepare "--game=$PACKAGE" | sed -n '1,3p;$p'
echo "prepare exit ${PIPESTATUS[0]}"
echo "== prepare again (after an update RecompLauncher passes no game file)"
"$I/AppRun" --prepare | tail -2
echo "prepare exit ${PIPESTATUS[0]}"
echo "== play (20 s, muted)"
timeout -s INT 20 "$I/AppRun" --play --apu.mute=true; echo "play exit $?"
L=$(ls -t "$RECOMPLAUNCHER_DATA/games/earthworm_jim_hd/logs/"*.log 2>/dev/null | head -1)
[ -n "$L" ] && grep -E "EWJ:|Created|vulkan|Vulkan|E core|E gpu" "$L" | grep -v "Vulkan Info" | head -15
echo "== XDG folders (should be empty)"
find "$T/xdg" -mindepth 2 | head
echo "== written under the release's own files (should be nothing):"
find "$I" -newer "$I/AppRun" -not -path "$I/recompdata*" | head
