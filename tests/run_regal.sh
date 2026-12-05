#!/bin/sh
# tests/run_regal.sh — test de bout en bout du framework REGAL (CP-31).
# NINA-78 n'a pas de `require` : on concatène examples/regal.rb +
# examples/regal_app.rb, on démarre le serveur sur :8080, on vérifie
# /, /echo et une 404 avec curl, puis on tue le serveur.
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/regal_app.rb > tmp/regal_server.rb
./build/NINA-78 tmp/regal_server.rb &
SRV=$!
sleep 0.3

fail=0
check() {
  got=$(curl -s "http://127.0.0.1:8080$1")
  if [ "$got" = "$2" ]; then
    echo "OK   $1 -> $got"
  else
    echo "FAIL $1 -> '$got' (attendu '$2')"
    fail=1
  fi
}

check "/" "hello from REGAL (NINA-78 actor)"
check "/echo?x=1" "method=GET query=x=1"
code=$(curl -s -o /dev/null -w "%{http_code}" "http://127.0.0.1:8080/nope")
if [ "$code" = "404" ]; then
  echo "OK   /nope -> 404"
else
  echo "FAIL /nope -> $code (attendu 404)"
  fail=1
fi

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
if [ "$fail" = "0" ]; then
  echo "REGAL: TOUT OK"
else
  echo "REGAL: ECHEC"
fi
exit $fail
