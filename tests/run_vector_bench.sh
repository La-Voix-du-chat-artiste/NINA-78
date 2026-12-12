#!/bin/sh
# tests/run_vector_bench.sh — CP-78 : Vector vs Array-while vs CRuby (1M dot).
set -u
cd "$(dirname "$0")/.."
B=./build/NINA-78

echo "== CRuby 4.0.10"
ruby examples/vector_bench.rb
/usr/bin/time -l ruby examples/vector_bench.rb 2>&1 | grep "maximum resident" || true

echo "== NINA-78 AST"
$B examples/vector_bench.nina
/usr/bin/time -l $B examples/vector_bench.nina 2>&1 | grep "maximum resident" || true

echo "== NINA-78 --bytecode"
$B --bytecode examples/vector_bench.nina
/usr/bin/time -l $B --bytecode examples/vector_bench.nina 2>&1 | grep "maximum resident" || true

echo "== NINA-78 compile (C)"
$B compile examples/vector_bench.nina -o tmp/vector_bench_c 2>/dev/null && ./tmp/vector_bench_c
/usr/bin/time -l $B compile examples/vector_bench.nina -o tmp/vector_bench_c2 2>/dev/null; /usr/bin/time -l ./tmp/vector_bench_c2 2>&1 | grep "maximum resident" || true
