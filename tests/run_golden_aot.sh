#!/bin/sh
# tests/run_golden_aot.sh — CP-79 : compile quelques goldens en
# `compile --aot=all` et compare sortie + exit code au .expect.
# Les goldens avec acteurs/IO/Property ne sont pas eligibles AOT (repli VM)
# mais doivent produire le même résultat.
set -u
cd "$(dirname "$0")/.."
B=./build/NINA-78
W=tmp/golden_aot
rm -rf "$W"
mkdir -p "$W"

pass=0
fail=0
for rb in tests/golden/core_arith.rb tests/golden/core_array.rb \
          tests/golden/arrays_basics.rb tests/golden/core_cond.rb \
          tests/golden/cls_methods.rb tests/golden/vector_basics.rb \
          tests/golden/str_index.rb tests/golden/array_swap.rb; do
    exp="${rb%.rb}.expect"
    [ -f "$exp" ] || continue
    name=$(basename "$rb" .rb)
    if ! $B compile --aot=all "$rb" -o "$W/$name" >/dev/null 2>&1; then
        echo "ECHEC compile $name"
        fail=$((fail + 1))
        continue
    fi
    out=$("$W/$name" 2>"$W/$name.err")
    rc=$?
    want_rc=$(head -1 "$exp")
    want_out=$(sed -n '/^stdout:$/,/^stderr-pattern:$/p' "$exp" | sed '1d;$d')
    if [ "$rc" = "$want_rc" ] && [ "$out" = "$want_out" ]; then
        pass=$((pass + 1))
    else
        echo "ECHEC $name (rc=$rc want=$want_rc)"
        fail=$((fail + 1))
    fi
done
echo "GOLDEN AOT : pass=$pass fail=$fail"
[ "$fail" = 0 ] && echo "GOLDEN AOT : TOUT OK"
