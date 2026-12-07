#!/bin/sh
set -u
cd "$(dirname "$0")/.."
./build/regal_www_server > tmp/rw.out 2>&1 &
SRV=$!
sleep 0.5
printf 'c = tcp_connect("127.0.0.1", 8080)\ntcp_write(c, "GET /img0.bin HTTP/1.1\\r\\nHost: x\\r\\nConnection: close\\r\\n\\r\\n")\nr = tcp_read(c, 65536)\nputs(r.length)\ntcp_close(c)\n' > tmp/one.rb
./build/NINA-78 tmp/one.rb
kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
head -2 tmp/rw.out
