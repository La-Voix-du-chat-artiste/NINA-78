#!/bin/sh
# CP-56 : comparaison classique req/sec, ab -n 50 puis -n 300,
# REGAL compilé vs puma, sur :8080. Hors `make test`.
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb tmp/regal_www_app.rb > tmp/regal_www_server.rb
./build/NINA-78 compile tmp/regal_www_server.rb -o build/regal_www_server || exit 1

./build/regal_www_server > tmp/regal_www.out 2>&1 &
SRV=$!
sleep 0.5
for n in 50 300; do
  echo "== REGAL compilé, ab -n $n -c 10 (page /) =="
  ab -n $n -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"
done
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null

puma tmp/puma_www_app.ru -b tcp://127.0.0.1:8080 > tmp/puma_www.out 2> tmp/puma_www.err &
SRV=$!
sleep 2.5
for n in 50 300; do
  echo "== puma, ab -n $n -c 10 (page /) =="
  ab -n $n -c 10 http://127.0.0.1:8080/ 2>/dev/null | grep -E "Requests per second|Failed requests|Transfer rate"
done
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "REQ/SEC BENCH: TOUT OK"
