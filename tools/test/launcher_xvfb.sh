#!/usr/bin/env bash
# The start screen alone on a virtual X display: reproduces launcher bugs (a crash on resize, a key that does not
# bind) without the player's desktop. Without --launcher a dev build starts the game, and with WAYLAND_DISPLAY set SDL
# opens on the real desktop whatever DISPLAY says (#1099: the first try ran the game on the desktop for 60 s).
# Steps: Xvfb on a free display, mkw --launcher on it (x11 forced), then RESIZE window sizes 0.3 s apart (each
# settles long enough for a font rebuild) and the xdotool KEYS, and it says how the launcher ended: still running, its
# exit code, the assert or FATAL line. MKW_* in the environment pass through (MKW_SHELL=native for the new screen).
# Usage: tools/test/launcher_xvfb.sh [--mkw PATH] [--resize N] [--keys "Tab Return"] [--secs S] [--out LOG]
set -euo pipefail
cd "$(dirname "$0")/../.."
mkw=build/mkw resize=0 keys="" secs=60 out=scratchpad/launcher_xvfb.log
while [ $# -gt 0 ]; do
  case $1 in
    --mkw) mkw=$2; shift 2 ;;
    --resize) resize=$2; shift 2 ;;
    --keys) keys=$2; shift 2 ;;
    --secs) secs=$2; shift 2 ;;
    --out) out=$2; shift 2 ;;
    *) echo "usage: ${0##*/} [--mkw PATH] [--resize N] [--keys KEYS] [--secs S] [--out LOG]" >&2; exit 2 ;;
  esac
done
for t in Xvfb xdotool; do command -v $t >/dev/null || { echo "${0##*/}: needs $t" >&2; exit 2; }; done
[ -x "$mkw" ] || { echo "${0##*/}: no executable $mkw" >&2; exit 2; }
mkdir -p "$(dirname "$out")"

n=90   # a display no X server holds (its lock file)
while [ -e "/tmp/.X$n-lock" ] && [ $n -lt 199 ]; do n=$((n + 1)); done
D=:$n
Xvfb "$D" -screen 0 2560x1440x24 >/dev/null 2>&1 &
xp=$!
trap 'kill "$xp" 2>/dev/null || true' EXIT
for _ in $(seq 50); do DISPLAY=$D xdotool getdisplaygeometry >/dev/null 2>&1 && break; sleep 0.1; done

env -u WAYLAND_DISPLAY DISPLAY="$D" SDL_VIDEO_DRIVER=x11 timeout "$secs" "$mkw" --launcher >"$out" 2>&1 &
p=$!
w=""
for _ in $(seq 100); do   # the window by name: xdotool's --pid would look for timeout's
  w=$(DISPLAY=$D xdotool search --onlyvisible --name . 2>/dev/null | tail -1 || true)
  [ -n "$w" ] && break
  kill -0 "$p" 2>/dev/null || break
  sleep 0.1
done
[ -n "$w" ] || echo "no window appeared"
sleep 1
for i in $(seq "$resize"); do
  kill -0 "$p" 2>/dev/null || break
  DISPLAY=$D xdotool windowsize "$w" $((960 + (i * 137) % 1500)) $((540 + (i * 89) % 800)) 2>/dev/null || true
  sleep 0.3
done
for k in $keys; do
  kill -0 "$p" 2>/dev/null || break
  DISPLAY=$D xdotool key --window "$w" "$k" 2>/dev/null || true
  sleep 0.3
done
sleep 2
if kill -0 "$p" 2>/dev/null; then
  echo "still running after $resize resizes and $(wc -w <<<"$keys") keys"
  kill "$p"; wait "$p" 2>/dev/null || true
else
  wait "$p" && rc=0 || rc=$?
  echo "ended with code $rc"
fi
echo "font rebuilds: $(grep -c 'fonts at' "$out" || true)"
grep -E "Assertion|FATAL|No window can open" "$out" | head -5 || true
echo "log: $out"
