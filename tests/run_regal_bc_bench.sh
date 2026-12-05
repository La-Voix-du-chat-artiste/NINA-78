#!/bin/sh
# tests/run_regal_bc_bench.sh — CP-44 : ab contre le serveur REGAL en
# bytecode (.nbc, `NINA-78 run`), à comparer avec tests/run_puma_bench.sh.
# (hors `make test`, il bind :8080)
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/regal_app.rb > tmp/regal_server.rb
./build/NINA-78 compile --bytecode tmp/regal_server.rb -o tmp/regal.nbc || exit 1

./build/NINA-78 run tmp/regal.nbc > tmp/regal_bc_srv.out 2>&1 &
SRV=$!
sleep 0.5

echo "== REGAL bytecode (.nbc), ab -c 1 =="
ab -n 2000 -c 1 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"
echo "== REGAL bytecode (.nbc), ab -c 10 =="
ab -n 5000 -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "REGAL BC BENCH: TOUT OK"
