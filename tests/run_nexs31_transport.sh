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
90
70
0
4
0
6
1
422
4
1
true
1
0
1
1
1
0
0
320
240
0
true
2
2
30
40
90
70
1
true
1
true
false
-1
0
false
false
true
0
-1
true
true
false
true
32
28
15
14
15
14
EOF

"$B" examples/nexs31_transport.nina >"$W/transport.out" 2>"$W/transport.err"
status=$?
if [ "$status" -ne 0 ] || ! cmp -s "$W/transport.expected" "$W/transport.out"; then
    echo "FAIL: NeXS31 transport probe (status $status)"
    diff "$W/transport.expected" "$W/transport.out" | head -20
    cat "$W/transport.err"
    failures=$((failures + 1))
fi

cat >"$W/window_ops.expected" <<'EOF'
true
true
255
0
0
0
255
0
8
1
true
255
212
212
212
0
255
0
true
255
0
100
80
1
true
212
212
212
true
true
EOF

"$B" examples/nexs31_window_ops.nina >"$W/window_ops.out" 2>"$W/window_ops.err"
status=$?
if [ "$status" -ne 0 ] || ! cmp -s "$W/window_ops.expected" "$W/window_ops.out"; then
    echo "FAIL: NeXS31 window resize/scroll probe (status $status)"
    diff "$W/window_ops.expected" "$W/window_ops.out" | head -20
    cat "$W/window_ops.err"
    failures=$((failures + 1))
fi

cat >"$W/backing.expected" <<'EOF'
true
1
1
255
0
0
true
1
2
true
1
3
255
0
0
34
54
66
true
2
4
255
true
3
5
212
212
212
true
4
7
true
6
9
176
222
true
true
EOF

"$B" examples/nexs31_backing.nina >"$W/backing.out" 2>"$W/backing.err"
status=$?
if [ "$status" -ne 0 ] || ! cmp -s "$W/backing.expected" "$W/backing.out"; then
    echo "FAIL: NeXS31 window backing probe (status $status)"
    diff "$W/backing.expected" "$W/backing.out" | head -20
    cat "$W/backing.err"
    failures=$((failures + 1))
fi

# Cross-process Mach adapter: server and client are separate NINA-78
# processes sharing the mapped table through NINA78_MACH_SHM.
cat >"$W/mach_ipc_server.expected" <<'EOF'
0
1
true
4
112
105
110
103
true
EOF
cat >"$W/mach_ipc_client.expected" <<'EOF'
0
true
4
112
111
110
103
true
EOF

rm -f "$W/mach_ipc.shm"
NINA78_MACH_SHM="$W/mach_ipc.shm" "$B" examples/nexs31_mach_ipc.nina server \
    >"$W/mach_ipc_server.out" 2>"$W/mach_ipc_server.err" &
ipc_server_pid=$!
sleep 0.5
NINA78_MACH_SHM="$W/mach_ipc.shm" "$B" examples/nexs31_mach_ipc.nina client \
    >"$W/mach_ipc_client.out" 2>"$W/mach_ipc_client.err"
ipc_client_status=$?
wait "$ipc_server_pid"
ipc_server_status=$?
rm -f "$W/mach_ipc.shm"
if [ "$ipc_client_status" -ne 0 ] || [ "$ipc_server_status" -ne 0 ] || \
   ! cmp -s "$W/mach_ipc_server.expected" "$W/mach_ipc_server.out" || \
   ! cmp -s "$W/mach_ipc_client.expected" "$W/mach_ipc_client.out"; then
    echo "FAIL: NeXS31 cross-process Mach IPC probe (server $ipc_server_status, client $ipc_client_status)"
    diff "$W/mach_ipc_server.expected" "$W/mach_ipc_server.out" | head -20
    diff "$W/mach_ipc_client.expected" "$W/mach_ipc_client.out" | head -20
    cat "$W/mach_ipc_server.err" "$W/mach_ipc_client.err"
    failures=$((failures + 1))
fi

if [ -x "./$BUILD_DIR/mach_test" ]; then
    if ! "./$BUILD_DIR/mach_test" >"$W/mach_test.out" 2>&1; then
        echo "FAIL: mach_test"
        cat "$W/mach_test.out"
        failures=$((failures + 1))
    fi
fi

if [ -x "./$BUILD_DIR/mach_ipc_test" ]; then
    if ! "./$BUILD_DIR/mach_ipc_test" >"$W/mach_ipc_test.out" 2>&1; then
        echo "FAIL: mach_ipc_test"
        cat "$W/mach_ipc_test.out"
        failures=$((failures + 1))
    fi
fi

if [ "$failures" -ne 0 ]; then
    echo "NeXS31 transport checks: $failures failure(s)"
    exit 1
fi
echo "NeXS31 transport checks: OK (109 probe lines, window ops, backing store, cross-process ipc, host Mach adapter)"
exit 0
