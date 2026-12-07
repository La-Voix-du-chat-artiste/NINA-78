#!/bin/sh
set -u
cd "$(dirname "$0")/.."
cat examples/regal.rb tmp/regal_www_app.rb > tmp/regal_www_server.rb
./build/NINA-78 compile tmp/regal_www_server.rb -o build/regal_www_server || exit 1
./build/regal_www_server > tmp/regal_www.out 2>&1 &
SRV=$!
sleep 0.5
ab -n 50 -c 1 http://127.0.0.1:8080/ 2>&1 | tail -8
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
