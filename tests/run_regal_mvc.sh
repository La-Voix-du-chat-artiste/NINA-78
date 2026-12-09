#!/bin/sh
# tests/run_regal_mvc.sh — test de bout en bout du MVC REGAL (CP-58).
# Concatène examples/regal.rb + examples/regal_mvc_app.rb, démarre le
# serveur sur :8080, vérifie les routes MVC et la 404.
set -u
cd "$(dirname "$0")/.."

cat examples/regal.rb examples/regal_mvc_app.rb > tmp/regal_mvc_server.rb
./build/NINA-78 tmp/regal_mvc_server.rb &
SRV=$!
sleep 0.3

fail=0
check() {
  got=$(curl -s "http://127.0.0.1:8080$1")
  case "$got" in
    *"$2"*) echo "OK   $1 contient '$2'" ;;
    *) echo "FAIL $1 -> '$got' (attendu '$2')"; fail=1 ;;
  esac
}

check "/" "REGAL MVC"
check "/posts" "first post &lt;b&gt;bold&lt;/b&gt;"
check "/hello" "hello mvc"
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
  echo "REGAL MVC: TOUT OK"
else
  echo "REGAL MVC: ECHEC"
fi
exit $fail
