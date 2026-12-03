#!/usr/bin/env bash
# Builds the game and the launcher for Linux (in WSL Ubuntu 24.04, or any Linux with clang-20, cmake and ninja).
# Everything stays inside the repository: ewj/out/build/ewj-linux-release and launcher/build-linux.
#
#   wsl -d Ubuntu-24.04 -- bash "/mnt/d/.../repo/tools/linux/build_linux.sh"
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
JOBS="${JOBS:-$(nproc)}"

echo "== game"
cd "$ROOT/ewj"
cmake --preset ewj-linux-release > "$ROOT/ewj/out/linux-configure.log" 2>&1 || { tail -30 "$ROOT/ewj/out/linux-configure.log"; exit 1; }
cmake --build out/build/ewj-linux-release -j "$JOBS" 2>&1 | tail -5

echo "== launcher"
cmake -S "$ROOT/launcher" -B "$ROOT/launcher/build-linux" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_C_COMPILER=clang-20 -DCMAKE_CXX_COMPILER=clang++-20 > "$ROOT/launcher/linux-configure.log" 2>&1 ||
  { tail -30 "$ROOT/launcher/linux-configure.log"; exit 1; }
cmake --build "$ROOT/launcher/build-linux" -j "$JOBS" 2>&1 | tail -5

ls -la "$ROOT/ewj/out/build/ewj-linux-release/earthworm_jim_hd_game" "$ROOT/launcher/build-linux/earthworm_jim_hd"
