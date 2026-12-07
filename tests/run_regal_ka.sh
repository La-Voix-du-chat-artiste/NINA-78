#!/bin/sh
# CP-55 : test keep-alive REGAL — serveur compilé + client NINA-78
# (3 requêtes sur une même connexion, puis Connection: close).
# Hors `make test`, il bind :8080.
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/regal_app.rb > tmp/regal_server.rb
./build/NINA-78 compile tmp/regal_server.rb -o build/regal_server || exit 1

./build/regal_server > tmp/regal_srv.out 2>&1 &
SRV=$!
sleep 0.5

./build/NINA-78 tests/regal_keepalive.rb > tmp/regal_ka.out 2>&1
RC=$?

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
echo "--- sortie client ---"
cat tmp/regal_ka.out
echo "--- serveur ---"
head -3 tmp/regal_srv.out
if [ $RC -eq 0 ] && grep -q "keep-alive" tmp/regal_ka.out && grep -q "Connection: close" tmp/regal_ka.out; then
  echo "REGAL KEEP-ALIVE: TOUT OK"
else
  echo "REGAL KEEP-ALIVE: ECHEC"
  exit 1
fi
