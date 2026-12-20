#!/bin/sh
# GFX-05 native macOS acceptance gate.
# Exit 77 is an explicit skip, never a passing native test.
set -u
cd "$(dirname "$0")/.."

if [ "$(uname -s)" != "Darwin" ]; then
    echo "SKIP: GFX-05 requires macOS/AppKit"
    exit 77
fi
if [ "${NINA_MACOS_SKIP:-0}" = "1" ]; then
    echo "SKIP: NINA_MACOS_SKIP=1 (headless host or no window server)"
    exit 77
fi

BUILD_DIR="${SP_BUILD:-build-macos}"
B="./$BUILD_DIR/NINA-78"
T="./$BUILD_DIR/native_gfx_macos"
W="./tmp/graphics-macos"
mkdir -p "$W"
failures=0

if [ ! -x "$B" ] || [ ! -x "$T" ]; then
    echo "ERROR: native build missing; run:"
    echo "  make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos build-macos/NINA-78 build-macos/native_gfx_macos"
    exit 1
fi

# Private synthetic lifecycle harness: open/present, key/text/resize/quit/
# close events, resize geometry, monotonic sleep, and close rejection.
"$T" >"$W/native_harness.out" 2>"$W/native_harness.err"
status=$?
if [ "$status" -ne 0 ] || ! grep -q '^native synthetic GFX lifecycle: OK$' "$W/native_harness.out"; then
    echo "FAIL: native synthetic lifecycle (status $status)"
    cat "$W/native_harness.err"
    failures=$((failures + 1))
fi

# Real native window smoke. The expected output is intentionally separate
# from the synthetic harness: this checks the NINA adapter and presentation.
"$B" examples/gfx_native.nina >"$W/gfx_native.out" 2>"$W/gfx_native.err"
status=$?
printf 'true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n' >"$W/gfx_native.expected"
if [ "$status" -ne 0 ] || ! cmp -s "$W/gfx_native.expected" "$W/gfx_native.out"; then
    echo "FAIL: native GFX smoke (status $status)"
    diff "$W/gfx_native.expected" "$W/gfx_native.out" | head -20
    cat "$W/gfx_native.err"
    failures=$((failures + 1))
fi

if [ "$failures" -ne 0 ]; then
    echo "GFX-05 automated native checks: $failures failure(s)"
    exit 1
fi

echo "GFX-05 automated native checks: OK"
echo "MANUAL EVIDENCE STILL REQUIRED: visible RGBA frame, physical key/text input, resize, close, and cleanup observation."
exit 0
