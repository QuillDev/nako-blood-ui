#!/bin/sh
# Runs the desktop gallery on a spare X display, clicks through it and saves pictures in build/.
cd "$(dirname "$0")/.."
D=:${1:-377}
[ -e "/tmp/.X11-unix/X${D#:}" ] && { echo "display $D is taken" >&2; exit 1; }
Xvfb $D -screen 0 1200x900x24 >build/xvfb.log 2>&1 & XP=$!
sleep 2
export DISPLAY=$D
env -u WAYLAND_DISPLAY build/gallery-desktop >build/run.log 2>&1 & DP=$!
trap 'kill $DP $XP 2>/dev/null' EXIT
sleep 6
shot() { sleep 1; import -window root "build/gd-$1.png"; }
click() { xdotool mousemove "$1" "$2"; sleep 0.3; xdotool click 1; }
shot 0start
click 79 126; shot 1pressed
click 541 126; shot 2segment
click 860 126; shot 3dialog
click 60 860; shot 4closed
click 790 216; shot 5list
click 60 860; click 95 216; xdotool type 7; shot 7typed
click 60 860; click 452 34; shot 6loading
