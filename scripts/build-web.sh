#!/bin/sh
# Builds one of the browser apps here into a folder any static server can serve: scripts/build-web.sh gallery-web build/gallery
set -e
cd "$(dirname "$0")/.."
BLOOD=${BLOOD:-$HOME/.blood/bin/blood}
OUT=${2:?usage: build-web.sh FOLDER OUT}
mkdir -p "$OUT"
"$BLOOD" build "$1" --target wasm32-unknown-unknown --emit cdylib -o "$OUT/app.wasm"
cp kit/web/js/abi.js kit/web/js/editor.js kit/web/js/host.js kit/web/js/trap.js web/js/*.js web/page/* "$OUT/"
cp kit/web/js/render.js "$OUT/blood-render.js"
cp kit/web/js/window.js "$OUT/blood-window.js"
