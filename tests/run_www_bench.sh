#!/bin/sh
# CP-56 : benchmark ensemble { page HTML 100 Ko + 16 images 500 Ko } —
# REGAL compilé vs puma, client NINA-78 (17 requêtes x 20 iters).
# Hors `make test`, bind :8080.
set -u
cd "$(dirname "$0")/.."

sh tests/gen_www_page.sh > /dev/null || exit 1

cat examples/regal.rb tmp/regal_www_app.rb > tmp/regal_www_server.rb
./build/NINA-78 compile tmp/regal_www_server.rb -o build/regal_www_server || exit 1

./build/regal_www_server > tmp/regal_www.out 2>&1 &
SRV=$!
sleep 0.5
echo "== REGAL compilé, ensemble page+16 images x20 =="
./build/NINA-78 --heap-bytes=536870912 tests/www_client.rb
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null

puma tmp/puma_www_app.ru -b tcp://127.0.0.1:8080 > tmp/puma_www.out 2> tmp/puma_www.err &
SRV=$!
sleep 2.5
echo "== puma, ensemble page+16 images x20 =="
./build/NINA-78 --heap-bytes=536870912 tests/www_client.rb
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "WWW BENCH: TOUT OK"
