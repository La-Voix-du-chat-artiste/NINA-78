#!/bin/sh
# tests/run_big_bench.sh — CP-45 : gros payloads (100 Ko HTML, 500 Ko
# image) servis par REGAL en bytecode (.nbc) ; comparer avec puma via
# tests/run_puma_big_bench.sh. (hors `make test`, il bind :8080)
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb tmp/regal_big_app.rb > tmp/regal_big_server.rb
./build/NINA-78 compile --bytecode tmp/regal_big_server.rb -o tmp/regal_big.nbc || exit 1

./build/NINA-78 run tmp/regal_big.nbc > tmp/regal_big_srv.out 2>&1 &
SRV=$!
sleep 1

echo "== REGAL bytecode, page HTML 100 Ko, ab -c 10 =="
ab -n 200 -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"
echo "== REGAL bytecode, image 500 Ko (img0), ab -c 10 =="
ab -n 100 -c 10 http://127.0.0.1:8080/img0 2>&1 | grep -E "Requests per second|Failed requests|Transfer rate|apr_socket_recv|Error"
echo "== REGAL bytecode, image 500 Ko (img15), ab -c 10 =="
ab -n 100 -c 10 http://127.0.0.1:8080/img15 2>&1 | grep -E "Requests per second|Failed requests|Transfer rate|apr_socket_recv|Error"

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "BIG BENCH REGAL: TOUT OK"
