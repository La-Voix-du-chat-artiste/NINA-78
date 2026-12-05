#!/bin/sh
# tests/run_puma_bench.sh — CP-33 : benchmark ab de puma (référence
# real-world) sur :8080 avec le même corps que REGAL.
# Usage : sh tests/run_puma_bench.sh   (hors `make test`, il bind :8080)
set -u
cd "$(dirname "$0")/.."

puma tmp/puma_app.ru -b tcp://127.0.0.1:8080 > tmp/puma.out 2> tmp/puma.err &
SRV=$!
sleep 2.5

echo "== puma $(puma --version 2>/dev/null), ab -c 1 =="
ab -n 2000 -c 1 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"
echo "== puma, ab -c 10 =="
ab -n 5000 -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests"

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "PUMA BENCH: TOUT OK"
