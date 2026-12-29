#!/bin/sh
# NeXS31 v0.3 transport acceptance gate (host Mach-shaped port adapter).
# Runs the headless client/server probe and the C unit test when present.
set -u
cd "$(dirname "$0")/.."

BUILD_DIR="${SP_BUILD:-build-sdl}"
B="./$BUILD_DIR/NINA-78"
W="./tmp/nexs31"
mkdir -p "$W"
failures=0

if [ ! -x "$B" ]; then
    echo "ERROR: build missing: $B"
    echo "  make NINA78_GFX_SDL=1 BUILD=$BUILD_DIR SP_BUILD=$BUILD_DIR -j2 \\"
    echo "       $BUILD_DIR/NINA-78 $BUILD_DIR/native_gfx_sdl"
    exit 1
fi

cat >"$W/transport.expected" <<'EOF'
1
1
true
320
240
1
true
10
20
30
5
1
44
55
1
false
-1
1
true
10
5
false
0
1
409
hi
hi
true
true
true
true
3
2
404
true
2
true
true
nexs31-client
true
5
1
true
1
20
9
10
1
12
true
8
1
yo
hi
20
false
3
true
true
true
1
true
false
-1
false
false
true
0
-1
true
true
false
true
25
21
15
14
8
7
EOF

"$B" examples/nexs31_transport.nina >"$W/transport.out" 2>"$W/transport.err"
status=$?
if [ "$status" -ne 0 ] || ! cmp -s "$W/transport.expected" "$W/transport.out"; then
    echo "FAIL: NeXS31 transport probe (status $status)"
    diff "$W/transport.expected" "$W/transport.out" | head -20
    cat "$W/transport.err"
    failures=$((failures + 1))
fi

if [ -x "./$BUILD_DIR/mach_test" ]; then
    if ! "./$BUILD_DIR/mach_test" >"$W/mach_test.out" 2>&1; then
        echo "FAIL: mach_test"
        cat "$W/mach_test.out"
        failures=$((failures + 1))
    fi
fi

if [ "$failures" -ne 0 ]; then
    echo "NeXS31 transport checks: $failures failure(s)"
    exit 1
fi
echo "NeXS31 transport checks: OK (79 probe lines, host Mach adapter)"
exit 0
