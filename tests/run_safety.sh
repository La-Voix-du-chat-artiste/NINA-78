#!/bin/sh
# run_safety.sh — tests de sûreté : bornes extrêmes (oracle __int128),
# OOM, fichiers dégénérés. Exécute tous les binaires build/safety_*.
set -eu
cd "$(dirname "$0")/.."
B="./${SP_BUILD:-build}"
found=0
for safety_bin in "$B"/safety_*; do
    [ -f "$safety_bin" ] && [ -x "$safety_bin" ] || continue
    found=1
    "$safety_bin"
done
[ "$found" -eq 1 ] || {
    echo "run_safety.sh : aucun test de surete dans $B" >&2
    exit 1
}
