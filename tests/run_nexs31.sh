#!/bin/sh
# NeXS31 v0 desktop acceptance gate (NINA-78 + GFX SDL3 backend).
# Uses the SDL dummy driver by default; NINA_SDL_DRIVER=cocoa runs a real window.
set -u
cd "$(dirname "$0")/.."

BUILD_DIR="${SP_BUILD:-build-sdl}"
B="./$BUILD_DIR/NINA-78"
W="./tmp/nexs31"
mkdir -p "$W"
failures=0
SDL_DRIVER="${NINA_SDL_DRIVER:-dummy}"

if [ ! -x "$B" ]; then
    echo "ERROR: SDL3 build missing; run:"
    echo "  make NINA78_GFX_SDL=1 BUILD=$BUILD_DIR SP_BUILD=$BUILD_DIR -j2 \\"
    echo "       $BUILD_DIR/NINA-78 $BUILD_DIR/native_gfx_sdl"
    exit 1
fi

cat >"$W/expected.out" <<'EOF'
13
8
false
0
1
140
88
false
ok
true
true
EOF

# Asset pipeline check: assets/nxv must be reproducible from assets/svg.
if command -v python3 >/dev/null 2>&1; then
    rm -rf "$W/nxv-regen"
    if python3 tools/svg2nxv.py --batch assets/svg "$W/nxv-regen" >"$W/svg2nxv.out" 2>"$W/svg2nxv.err"; then
        if ! diff -r assets/nxv "$W/nxv-regen" >"$W/nxv.diff"; then
            echo "FAIL: assets/nxv is stale relative to assets/svg"
            head -20 "$W/nxv.diff"
            failures=$((failures + 1))
        fi
    else
        echo "FAIL: tools/svg2nxv.py --batch"
        cat "$W/svg2nxv.err"
        failures=$((failures + 1))
    fi
else
    echo "NOTE: python3 not found; skipped svg2nxv regeneration check"
fi

rm -f "$W"/frame-*.ppm
SDL_VIDEODRIVER="$SDL_DRIVER" NINA_SDL_DUMP_PREFIX="$W/frame" \
    "$B" examples/nexs31_desktop.nina --bounded 14 >"$W/nexs31.out" 2>"$W/nexs31.err"
status=$?
if [ "$status" -ne 0 ] || ! cmp -s "$W/expected.out" "$W/nexs31.out"; then
    echo "FAIL: bounded NeXS31 desktop (status $status)"
    diff "$W/expected.out" "$W/nexs31.out" | head -20
    cat "$W/nexs31.err"
    failures=$((failures + 1))
fi

# The presenter must have dumped 8 frames (initial + 7 damage-clipped updates).
frames=$(ls "$W"/frame-*.ppm 2>/dev/null | wc -l | tr -d ' ')
if [ "$frames" -ne 8 ]; then
    echo "FAIL: expected 8 dumped frames, got $frames"
    failures=$((failures + 1))
else
    bad=0
    for f in "$W"/frame-*.ppm; do
        size=$(wc -c <"$f" | tr -d ' ')
        [ "$size" -eq 230415 ] || bad=1
    done
    if [ "$bad" -ne 0 ]; then
        echo "FAIL: unexpected PPM frame size (want 230415 = 15-byte header + 320x240 RGB)"
        failures=$((failures + 1))
    fi
    # Golden frame CRCs (POSIX cksum): initial desktop and final Workspace-raised
    # frame with vector assets, dragged/closed Pong window and typed echo.
    for pair in "0000:3165068560" "0007:27881232"; do
        idx=${pair%%:*}
        want=${pair##*:}
        set -- $(cksum "$W/frame-$idx.ppm")
        if [ "$1" != "$want" ] || [ "$2" != "230415" ]; then
            echo "FAIL: frame-$idx.ppm checksum $1/$2 != $want/230415"
            failures=$((failures + 1))
        fi
    done
fi

if [ "$failures" -ne 0 ]; then
    echo "NeXS31 automated checks: $failures failure(s)"
    exit 1
fi
echo "NeXS31 automated checks: OK (driver: $SDL_DRIVER)"
echo "MANUAL EVIDENCE STILL REQUIRED: visible SDL desktop, interactive icon click/drag/close/typing, q quit."
exit 0
