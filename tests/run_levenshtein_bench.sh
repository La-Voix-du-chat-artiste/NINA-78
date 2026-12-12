#!/bin/sh
# run_levenshtein_bench.sh — bench Levenshtein : CRuby vs NINA-78 (AST /
# bytecode / compile C), wall clock (clock_ms interne) + RSS peak
# (/usr/bin/time -l, macOS). NON déterministe : jamais en golden.
set -u
cd "$(dirname "$0")/.."

WORK=tmp/lev_bench
rm -rf "$WORK"
mkdir -p "$WORK"

run_one() {
    desc="$1"; shift
    out=$(/usr/bin/time -l "$@" 2>"$WORK/time.txt")
    rss=$(grep "maximum resident set size" "$WORK/time.txt" | awk '{print $1}')
    echo "== $desc"
    echo "$out"
    echo "   peak RSS: $rss bytes"
}

# compile C (CP-32) + AOT hot methods (CP-79) + Rust + Spinel
./build/NINA-78 compile examples/levenshtein.nina -o "$WORK/lev_nina" || exit 1
./build/NINA-78 compile --aot=hot examples/levenshtein.nina -o "$WORK/lev_aot" || exit 1
if [ -x ./build/NINA-78 ] && ./build/NINA-78 compile --llvm examples/levenshtein.nina -o "$WORK/lev_llvm" 2>/dev/null; then
    :
else
    echo "(llvm absent du build — ligne --llvm sautée)"
fi
rustc -O examples/levenshtein.rs -o "$WORK/lev_rs" 2>/dev/null || echo "rustc indisponible"
if [ ! -x tmp/spinel/spinel ]; then
    git clone --depth 1 https://github.com/matz/spinel tmp/spinel >/dev/null 2>&1 \
      && (cd tmp/spinel && make deps >/dev/null 2>&1 && make -j4 >/dev/null 2>&1)
fi
if [ -x tmp/spinel/spinel ]; then
    tmp/spinel/spinel examples/levenshtein.rb -o "$WORK/lev_spinel" >/dev/null 2>&1
else
    echo "spinel indisponible (clone/build dans tmp/spinel)"
fi

run_one "CRuby 4.0.10 (AST)"        ruby examples/levenshtein.rb
run_one "Spinel (matz, AOT C)"       "$WORK/lev_spinel"
run_one "Rust (rustc -O)"            "$WORK/lev_rs"
run_one "NINA-78 AST"               ./build/NINA-78 examples/levenshtein.nina
run_one "NINA-78 --bytecode"        ./build/NINA-78 --bytecode examples/levenshtein.nina
run_one "NINA-78 compile (C)"       "$WORK/lev_nina"
run_one "NINA-78 compile --aot=hot"  "$WORK/lev_aot"
[ -x "$WORK/lev_llvm" ] && run_one "NINA-78 compile --llvm" "$WORK/lev_llvm"
