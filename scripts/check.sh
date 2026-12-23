#!/bin/sh
# Checks the packages, runs the tests, and fails when the components depend on one target.
set -e
cd "$(dirname "$0")/.."
if grep -rnE '\b(ui\.(web|app|desktop|ios|android|terminal|inbox)|nako\.(web|desktop))\b|WindowHost|extern service|@export' ui --include='*.blood'; then
  echo "The component package must not use a host package. Put this in that target's own package." >&2
  exit 1
fi
BLOOD=${BLOOD:-$HOME/.blood/bin/blood}
"$BLOOD" check . --all-errors
"$BLOOD" test nako.ui
