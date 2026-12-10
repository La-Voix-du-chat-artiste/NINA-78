#!/bin/sh
# tests/run_boot_bench.sh — mesure séparée boot vs exécution in-process.
# wall (date +%s%N autour du process) = boot + run ; le script affiche
# aussi son clock_ms() interne -> boot = wall - in-process.
# Usage : sh tests/run_boot_bench.sh [script.rb] [runs]
set -u
cd "$(dirname "$0")/.."

SRC=${1:-tmp/bench100k.rb}
RUNS=${2:-3}

cat > "$SRC" << 'RBEOF'
t0 = clock_ms()
s = 0
i = 0
while i < 100000
  s = s + i
  i = i + 1
end
t1 = clock_ms()
puts(s)
puts(t1 - t0)
RBEOF

./build/NINA-78 compile "$SRC" -o tmp/bench_native || exit 1

run_mode() {
  label=$1; shift
  r=1
  while [ "$r" -le "$RUNS" ]; do
    w0=$(date +%s%N); out=$("$@"); w1=$(date +%s%N)
    wall=$(( (w1 - w0) / 1000000 ))
    proc=$(echo "$out" | tail -1)
    echo "$label run$r: wall=${wall} ms  in-process=${proc} ms  boot=$((wall - proc)) ms"
    r=$((r + 1))
  done
}

run_mode AST  ./build/NINA-78 "$SRC"
run_mode BC   ./build/NINA-78 --bytecode "$SRC"
run_mode NAT  ./tmp/bench_native
echo "BOOT BENCH: TOUT OK"
