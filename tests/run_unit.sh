#!/bin/sh
# run_unit.sh — exécute tous les binaires unitaires compilés par `make`.
set -eu
cd "$(dirname "$0")/.."
B="./${SP_BUILD:-build}"
found=0
for test_bin in "$B"/*_test; do
    [ -f "$test_bin" ] && [ -x "$test_bin" ] || continue
    found=1
    "$test_bin"
done
[ "$found" -eq 1 ] || {
    echo "run_unit.sh : aucun test unitaire dans $B" >&2
    exit 1
}
