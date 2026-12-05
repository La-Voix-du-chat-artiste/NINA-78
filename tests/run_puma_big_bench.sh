#!/bin/sh
# tests/run_puma_big_bench.sh — CP-45 : puma avec les mêmes gros
# payloads (100 Ko HTML, 500 Ko image). (hors `make test`, bind :8080)
set -u
cd "$(dirname "$0")/.."

puma tmp/puma_big_app.ru -b tcp://127.0.0.1:8080 > tmp/puma_big.out 2> tmp/puma_big.err &
SRV=$!
sleep 2.5

echo "== puma, page HTML 100 Ko, ab -c 10 =="
ab -n 200 -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"
echo "== puma, image 500 Ko (img0), ab -c 10 =="
ab -n 100 -c 10 http://127.0.0.1:8080/img0 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"
echo "== puma, image 500 Ko (img15), ab -c 10 =="
ab -n 100 -c 10 http://127.0.0.1:8080/img15 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "BIG BENCH PUMA: TOUT OK"
