#!/bin/sh
# tests/run_regal_bench.sh — CP-33 : benchmark ab du serveur REGAL
# COMPILÉ (build/regal_server, produit par `NINA-78 compile`) sur :8080.
# Usage : sh tests/run_regal_bench.sh   (hors `make test`, il bind :8080)
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/regal_app.rb > tmp/regal_server.rb
./build/NINA-78 compile tmp/regal_server.rb -o build/regal_server || exit 1

./build/regal_server > tmp/regal_srv.out 2>&1 &
SRV=$!
sleep 0.5

echo "== REGAL compilé, ab -c 1 =="
ab -n 2000 -c 1 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"
echo "== REGAL compilé, ab -c 10 =="
ab -n 5000 -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "REGAL BENCH: TOUT OK"
