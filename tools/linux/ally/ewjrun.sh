#!/usr/bin/env bash
# Ally (Bazzite) test runs of the Linux release. Everything lives in ~/earthworm-jim-hd-test; remove the folder afterwards.
#   ewjrun.sh rl-prepare            the tarball as RecompLauncher runs it: --prepare with the files in ~/earthworm-jim-hd-test/files
#   ewjrun.sh rl-play <seconds>     the same install: --play, muted, stopped after <seconds>
#   ewjrun.sh appimage <seconds>    the AppImage as a player starts it (portable folder beside it), launcher screenshot
#   ewjrun.sh damage                overwrite part of the shader store by hand (the next rl-play must rebuild it)
#   ewjrun.sh stop | status
# Bazzite ends processes started over ssh when the connection closes, so runs are a systemd user unit (earthworm-jim-hd-test)
# with the desktop session's environment (plasmashell's). No xdotool or ydotool (KWin would ask the player).
set -u
T=$HOME/earthworm-jim-hd-test
F=$T/files
cmd=${1:-status}; shift || true
desktop_env() {
  local pid; pid=$(pgrep -u "$(id -u)" -x plasmashell | head -1)
  [ -n "$pid" ] || { echo "no plasmashell: is the Ally in desktop mode?" >&2; return 1; }
  tr '\0' '\n' < /proc/$pid/environ | grep -E '^(WAYLAND_DISPLAY|DISPLAY|XDG_RUNTIME_DIR|XDG_SESSION_TYPE|XDG_CURRENT_DESKTOP|DBUS_SESSION_BUS_ADDRESS|XAUTHORITY|PULSE_SERVER)='
}
run_unit() {  # <working dir> <log> <env...> -- <program> <args...>
  local dir=$1 log=$2; shift 2
  local envs=(--setenv=XDG_CACHE_HOME=$T/xdg/cache --setenv=XDG_CONFIG_HOME=$T/xdg/config --setenv=XDG_DATA_HOME=$T/xdg/data)
  while IFS= read -r kv; do envs+=(--setenv="$kv"); done < <(desktop_env) || exit 1
  while [ "$1" != -- ]; do envs+=(--setenv="$1"); shift; done; shift
  systemctl --user reset-failed earthworm-jim-hd-test 2>/dev/null
  systemd-run --user --quiet --unit=earthworm-jim-hd-test --working-directory="$dir" "${envs[@]}" -p ExitType=cgroup \
    -p StandardOutput=append:"$log" -p StandardError=append:"$log" "$@"
}
wait_unit() {  # <max seconds>
  for i in $(seq 1 "$1"); do systemctl --user is-active --quiet earthworm-jim-hd-test || return 0; sleep 1; done; return 1
}
stop_unit() {
  pkill -TERM -x earthworm_jim_h 2>/dev/null; pkill -TERM -f 'usr/bin/earthworm_jim_hd(_game)?( |$)' 2>/dev/null
  wait_unit 15 || systemctl --user stop earthworm-jim-hd-test
}
mkdir -p "$T/xdg"
case $cmd in
rl-prepare)
  rm -rf "$T/rl"; mkdir -p "$T/rl"; tar -C "$T/rl" -xJf "$T"/EarthwormJimHD-*-linux-x86_64.tar.xz
  I=$T/rl/EarthwormJimHD; mkdir -p "$I/recompdata"; : > "$T/rl-prepare.txt"
  run_unit /tmp "$T/rl-prepare.txt" RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$I/recompdata" APPDIR="$I" -- \
    "$I/AppRun" --prepare "--game=$F/base"
  wait_unit 900 || echo "still running after 15 minutes"
  cat "$T/rl-prepare.txt"; systemctl --user status earthworm-jim-hd-test --no-pager 2>/dev/null | grep -i "status=" ;;
rl-play)
  I=$T/rl/EarthwormJimHD; : > "$T/rl-play.txt"
  run_unit /tmp "$T/rl-play.txt" RECOMPLAUNCHER=1 RECOMPLAUNCHER_DATA="$I/recompdata" APPDIR="$I" -- "$I/AppRun" --play --apu.mute=true
  sleep "${1:-30}"; stop_unit
  L=$(ls -t "$I"/recompdata/games/earthworm_jim_hd/logs/*.log | head -1)
  grep -E "EWJ:|Created|loaded from|VulkanPresenter|E core|E gpu" "$L" | grep -v "Vulkan Info" | tail -25 ;;
appimage)
  rm -rf "$T/ai"; mkdir -p "$T/ai"; cp "$T"/EarthwormJimHD-*-linux-x86_64.AppImage "$T/ai/"; chmod +x "$T"/ai/*.AppImage
  : > "$T/ai.txt"
  run_unit "$T/ai" "$T/ai.txt" -- "$T/ai/$(ls "$T/ai" | grep AppImage)" --screenshot "$T/ai/home.bmp" --frames 600 --view home
  wait_unit "${1:-60}" || stop_unit
  cat "$T/ai.txt" | tail -5; find "$T/ai" -maxdepth 3 | sed "s|$T/||" | head -20
  echo "xdg folders (should be empty):"; find "$T/xdg" -mindepth 1 | head ;;
damage)
  I=$T/rl/EarthwormJimHD; X=$(ls "$I"/recompdata/games/earthworm_jim_hd/cache/shaders/shareable/*.xsh | head -1)
  printf 'damaged by hand' | dd of="$X" bs=1 seek=100 conv=notrunc 2>/dev/null; echo "damaged $X" ;;
stop) stop_unit ;;
status) systemctl --user status earthworm-jim-hd-test --no-pager 2>&1 | head -5 ;;
esac
