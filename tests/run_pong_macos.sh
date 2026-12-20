#!/bin/sh
# PONG-04 native macOS acceptance gate.
# Exit 77 is an explicit skip, never a passing native test.
set -u
cd "$(dirname "$0")/.."

if [ "$(uname -s)" != "Darwin" ]; then
    echo "SKIP: PONG-04 requires macOS/AppKit"
    exit 77
fi
if [ "${NINA_MACOS_SKIP:-0}" = "1" ]; then
    echo "SKIP: NINA_MACOS_SKIP=1 (headless host or no window server)"
    exit 77
fi

BUILD_DIR="${SP_BUILD:-build-macos}"
B="./$BUILD_DIR/NINA-78"
W="./tmp/pong-macos"
mkdir -p "$W"
failures=0

if [ ! -x "$B" ]; then
    echo "ERROR: native runtime missing; run:"
    echo "  make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos -j2"
    exit 1
fi

# Parse and serialize the new entrypoint before opening a window.
"$B" --dump-ast examples/pong_native.nina >"$W/ast.out" 2>"$W/ast.err"
status=$?
if [ "$status" -ne 0 ]; then
    echo "FAIL: native Pong AST parse (status $status)"
    cat "$W/ast.err"
    failures=$((failures + 1))
fi
"$B" compile --bytecode examples/pong_native.nina -o "$W/pong_native.nbc" >"$W/compile.out" 2>"$W/compile.err"
status=$?
if [ "$status" -ne 0 ]; then
    echo "FAIL: native Pong bytecode compilation (status $status)"
    cat "$W/compile.err"
    failures=$((failures + 1))
fi

# Bounded application-level automation. The script injects start, movement,
# pause/resume, and quit through the ordinary NINA event queue.
timeout 30 "$B" examples/pong_native.nina --bounded 16 >"$W/bounded.out" 2>"$W/bounded.err"
status=$?
if [ "$status" -ne 0 ]; then
    echo "FAIL: bounded native Pong (status $status)"
    cat "$W/bounded.err"
    failures=$((failures + 1))
else
    frames=$(sed -n '1p' "$W/bounded.out")
    input_error=$(sed -n '2p' "$W/bounded.out")
    state=$(sed -n '3p' "$W/bounded.out")
    quit_requested=$(sed -n '4p' "$W/bounded.out")
    closed=$(sed -n '5p' "$W/bounded.out")
    case "$frames" in
        ''|*[!0-9]*) echo "FAIL: invalid native frame count: $frames"; failures=$((failures + 1));;
    esac
    [ "$input_error" = "false" ] || { echo "FAIL: native input error: $input_error"; failures=$((failures + 1)); }
    [ "$state" = "1" ] || { echo "FAIL: native Pong state: $state"; failures=$((failures + 1)); }
    [ "$quit_requested" = "true" ] || { echo "FAIL: native quit not observed: $quit_requested"; failures=$((failures + 1)); }
    [ "$closed" = "true" ] || { echo "FAIL: native close failed: $closed"; failures=$((failures + 1)); }
fi

if [ "$failures" -ne 0 ]; then
    echo "PONG-04 automated native checks: $failures failure(s)"
    exit 1
fi

echo "PONG-04 automated native checks: OK"
echo "MANUAL EVIDENCE STILL REQUIRED: visible Pong, physical w/s/space/p/q keys, resize, close, and cleanup observation."
exit 0
