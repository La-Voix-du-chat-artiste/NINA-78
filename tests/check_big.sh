#!/bin/sh
# tests/check_big.sh — CP-45 : vérifie les gros payloads servis par
# REGAL bytecode depuis ./www (index.html 100 Ko, img 500 Ko).
set -u
cd "$(dirname "$0")/.."
cat examples/regal.rb tmp/regal_big_app.rb > tmp/regal_big_server.rb
./build/NINA-78 compile --bytecode tmp/regal_big_server.rb -o tmp/regal_big.nbc || exit 1
./build/NINA-78 run tmp/regal_big.nbc > tmp/srv.out 2>&1 &
SRV=$!
sleep 1
for p in / /img0 /img15; do
  curl -s -o /dev/null -w "$p -> %{http_code} %{size_download} octets\n" "http://127.0.0.1:8080$p"
done
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
head -3 tmp/srv.out
