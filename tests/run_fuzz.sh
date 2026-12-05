#!/bin/sh
# run_fuzz.sh — CP-13 : fuzzing libFuzzer (E-012) avec repli déterministe.
#
# Mode 1 (préféré) : si clang et -fsanitize=fuzzer sont disponibles,
# compile les trois harnais en mode libFuzzer (-DSP_LIBFUZZER) avec
# ASan/UBSan, puis fuzz chaque étape (lexer, parser, éval) pendant
# FUZZ_SECS secondes par harnais, en partant du corpus tests/fuzz/corpus.
#
# Mode 2 (repli) : compile les harnais déterministes (même sanitizer)
# et rejoue chaque fichier du corpus via leur mode argv — regression
# sur les graines, sans exploration aléatoire.
#
# Porte de sortie : aucun crash, aucun OOB, aucune fuite détectée.
set -u
cd "$(dirname "$0")/.."

FUZZ_SECS="${FUZZ_SECS:-15}"
CORPUS="tests/fuzz/corpus"
BUILD="${SP_FUZZ_BUILD:-build-fuzz}"
CC_TRY="${FUZZ_CC:-clang}"
CFLAGS="-std=c17 -O1 -g -Wall -Wextra -Werror -Isrc -Itests \
  -fsanitize=fuzzer,address,undefined -fno-omit-frame-pointer"
# Liste dérivée du Makefile : jamais de copie manuelle à maintenir.
LIB_SRC="$(make -s print-lib-src)"

rm -rf "$BUILD"
mkdir -p "$BUILD"

failures=0

have_libfuzzer() {
    command -v "$CC_TRY" >/dev/null 2>&1 || return 1
    # Sonde SANS main utilisateur : -fsanitize=fuzzer fournit le main
    # de libFuzzer ; un main en double ferait échouer le link même
    # quand le runtime est présent (faux négatif).
    cat > "$BUILD/probe.c" <<'EOF'
#include <stddef.h>
int LLVMFuzzerTestOneInput(const unsigned char *d, size_t s);
int LLVMFuzzerTestOneInput(const unsigned char *d, size_t s) {
    (void)d; (void)s; return 0;
}
EOF
    "$CC_TRY" $CFLAGS -o "$BUILD/probe" "$BUILD/probe.c" 2>/dev/null || return 1
    return 0
}

if have_libfuzzer; then
    echo "run_fuzz : mode libFuzzer ($CC_TRY, ${FUZZ_SECS}s par harnais)"
    for h in lexer parser eval; do
        "$CC_TRY" $CFLAGS -DSP_LIBFUZZER \
            -o "$BUILD/fuzz_$h" "tests/fuzz/fuzz_$h.c" $LIB_SRC || {
            echo "ECHEC : compilation fuzz_$h"
            failures=$((failures + 1))
            continue
        }
        mkdir -p "$BUILD/corpus_$h" "$BUILD/artifacts"
        cp "$CORPUS"/* "$BUILD/corpus_$h"/ 2>/dev/null
        perl -e "alarm $((FUZZ_SECS + 120)); exec @ARGV" \
            "$BUILD/fuzz_$h" "$BUILD/corpus_$h" \
            -max_total_time="$FUZZ_SECS" \
            -max_len=4096 -rss_limit_mb=2048 -timeout=25 \
            -artifact_prefix="$BUILD/artifacts/" \
            -print_final_stats=1
        status=$?
        if [ "$status" -ne 0 ]; then
            echo "ECHEC : fuzz_$h (statut $status)"
            failures=$((failures + 1))
        fi
    done
else
    echo "run_fuzz : libFuzzer indisponible, repli déterministe (replay corpus)"
    for h in lexer parser eval; do
        case "$h" in
        lexer) SRC="tests/fuzz/fuzz_lexer.c" ;;
        parser) SRC="tests/fuzz/fuzz_parser.c" ;;
        eval) SRC="tests/fuzz/fuzz_eval.c" ;;
        esac
        "$CC_TRY" -std=c17 -O1 -g -Wall -Wextra -Werror -Isrc -Itests \
            -fsanitize=address,undefined -fno-omit-frame-pointer \
            -o "$BUILD/replay_$h" "$SRC" $LIB_SRC || {
            echo "ECHEC : compilation replay_$h"
            failures=$((failures + 1))
            continue
        }
        perl -e 'alarm 300; exec @ARGV' \
            "$BUILD/replay_$h" "$CORPUS"/* >/dev/null || {
            echo "ECHEC : replay_$h sur le corpus"
            failures=$((failures + 1))
        }
    done
fi

rm -rf "$BUILD"
if [ "$failures" -ne 0 ]; then
    echo "RUN FUZZ : ECHEC ($failures)"
    exit 1
fi
echo "RUN FUZZ : TOUT OK"
