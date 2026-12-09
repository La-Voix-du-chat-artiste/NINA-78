#!/bin/sh
# tests/run_camping_home.sh — page de lancement façon rubycamping.org
# servie par REGAL (CP-58), avec la date 25/12 0:00.
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/camping_home.rb > tmp/camping_home_server.rb
./build/NINA-78 tmp/camping_home_server.rb &
SRV=$!
sleep 0.3

fail=0
body=$(curl -s "http://127.0.0.1:8080/")
for want in "Camping" "25/12 0:00" "REGAL"; do
  case "$body" in
    *"$want"*) echo "OK   / contient '$want'" ;;
    *) echo "FAIL / ne contient pas '$want' : '$body'"; fail=1 ;;
  esac
done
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
  echo "CAMPING HOME: TOUT OK"
else
  echo "CAMPING HOME: ECHEC"
fi
exit $fail
