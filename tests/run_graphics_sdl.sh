#!/bin/sh
# SDL3 backend automated acceptance gate (host: macOS/Linux).
# Uses the SDL "dummy" video driver by default so it can run headless/CI.
# Set NINA_SDL_DRIVER=cocoa (macOS) or NINA_SDL_DRIVER=x11 (Linux) to run
# the same checks against a real visible window.
# Exit 77 is an explicit skip, never a passing test.
set -u
cd "$(dirname "$0")/.."

if [ "$(uname -s)" != "Darwin" ] && [ "$(uname -s)" != "Linux" ]; then
    echo "SKIP: SDL3 host gate targets macOS/Linux"
    exit 77
fi

BUILD_DIR="${SP_BUILD:-build-sdl}"
B="./$BUILD_DIR/NINA-78"
T="./$BUILD_DIR/native_gfx_sdl"
W="./tmp/graphics-sdl"
mkdir -p "$W"
failures=0
SDL_DRIVER="${NINA_SDL_DRIVER:-dummy}"

if [ ! -x "$B" ] || [ ! -x "$T" ]; then
    echo "ERROR: SDL3 build missing; run:"
    echo "  make NINA78_GFX_SDL=1 BUILD=$BUILD_DIR SP_BUILD=$BUILD_DIR -j2 \\"
    echo "       $BUILD_DIR/NINA-78 $BUILD_DIR/native_gfx_sdl"
    exit 1
fi

# Private synthetic lifecycle harness: open/present, key/text/pointer/resize/
# quit/close events, RGB565 session, monotonic sleep, and close rejection.
SDL_VIDEODRIVER="$SDL_DRIVER" "$T" >"$W/native_harness.out" 2>"$W/native_harness.err"
status=$?
if [ "$status" -ne 0 ] || ! grep -q '^sdl synthetic GFX lifecycle: OK$' "$W/native_harness.out"; then
    echo "FAIL: SDL synthetic lifecycle (status $status)"
    cat "$W/native_harness.out"
    cat "$W/native_harness.err"
    failures=$((failures + 1))
fi

# Real NINA program through the SDL backend and the NINA adapter.
SDL_VIDEODRIVER="$SDL_DRIVER" "$B" examples/gfx_native.nina >"$W/gfx_native.out" 2>"$W/gfx_native.err"
status=$?
printf 'true\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\ntrue\n' >"$W/gfx_native.expected"
if [ "$status" -ne 0 ] || ! cmp -s "$W/gfx_native.expected" "$W/gfx_native.out"; then
    echo "FAIL: SDL GFX smoke (status $status)"
    diff "$W/gfx_native.expected" "$W/gfx_native.out" | head -20
    cat "$W/gfx_native.err"
    failures=$((failures + 1))
fi

# Bounded SDL Pong through the same event queue and pacer.
if command -v timeout >/dev/null 2>&1; then
    SDL_VIDEODRIVER="$SDL_DRIVER" timeout 30 "$B" examples/pong_native.nina --bounded 16 >"$W/pong_bounded.out" 2>"$W/pong_bounded.err"
    status=$?
else
    SDL_VIDEODRIVER="$SDL_DRIVER" "$B" examples/pong_native.nina --bounded 16 >"$W/pong_bounded.out" 2>"$W/pong_bounded.err"
    status=$?
fi
if [ "$status" -ne 0 ]; then
    echo "FAIL: SDL bounded Pong (status $status)"
    cat "$W/pong_bounded.err"
    failures=$((failures + 1))
else
    frames=$(sed -n '1p' "$W/pong_bounded.out")
    input_error=$(sed -n '2p' "$W/pong_bounded.out")
    state=$(sed -n '3p' "$W/pong_bounded.out")
    quit_requested=$(sed -n '4p' "$W/pong_bounded.out")
    closed=$(sed -n '5p' "$W/pong_bounded.out")
    case "$frames" in
        ''|*[!0-9]*) echo "FAIL: invalid SDL frame count: $frames"; failures=$((failures + 1));;
    esac
    [ "$input_error" = "false" ] || { echo "FAIL: SDL Pong input error: $input_error"; failures=$((failures + 1)); }
    [ "$state" = "1" ] || { echo "FAIL: SDL Pong state: $state"; failures=$((failures + 1)); }
    [ "$quit_requested" = "true" ] || { echo "FAIL: SDL quit not observed: $quit_requested"; failures=$((failures + 1)); }
    [ "$closed" = "true" ] || { echo "FAIL: SDL close failed: $closed"; failures=$((failures + 1)); }
fi

if [ "$failures" -ne 0 ]; then
    echo "SDL automated GFX checks: $failures failure(s)"
    exit 1
fi

echo "SDL automated GFX checks: OK (driver: $SDL_DRIVER)"
echo "MANUAL EVIDENCE STILL REQUIRED: visible SDL window frame, physical key/text/pointer input, resize, close, and cleanup observation."
exit 0
