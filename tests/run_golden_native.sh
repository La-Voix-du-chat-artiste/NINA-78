#!/bin/sh
# tests/run_golden_native.sh — CP-68 : exécute les fixtures golden via
# --native-arm64 (natif quand le sous-ensemble le permet, sinon fallback
# VM bytecode) et compare le code de sortie attendu.
set -u
cd "$(dirname "$0")/.."
pass=0
fail=0
for f in tests/golden/*.rb; do
  exp="${f%.rb}.expect"
  [ -f "$exp" ] || continue
  case "$f" in *limit_max_steps*) continue ;; esac # nécessite --max-steps, testé à part
  want=$(head -1 "$exp")
  timeout 10 ./build/NINA-78 --native-arm64 "$f" > /dev/null 2>&1
  got=$?
  if [ "$got" -eq "$want" ]; then
    pass=$((pass + 1))
  else
    fail=$((fail + 1))
    echo "FAIL $f want=$want got=$got"
  fi
done
timeout 10 ./build/NINA-78 --native-arm64 --max-steps=500 tests/golden/limit_max_steps.rb > /dev/null 2>&1
[ $? -eq 16 ] && pass=$((pass + 1)) || { fail=$((fail + 1)); echo "FAIL max-steps native"; }
echo "GOLDEN NATIVE : pass=$pass fail=$fail"
[ "$fail" -eq 0 ] && echo "GOLDEN NATIVE : TOUT OK"
