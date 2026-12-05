#!/bin/sh
# run_network.sh — smoke test réseau CP-30 (NON câblé dans `make test` :
# il bind un port localhost). Lance le serveur réel :18080, fait une
# requête avec le client NINA-78, compare la réponse, tue le serveur.
#
#   sh tests/run_network.sh
set -u
cd "$(dirname "$0")/.."
B="./${SP_BUILD:-build}/NINA-78"
PORT=18080

sed "s/8080/$PORT/" examples/webserver_real.rb > tmp/webserver_test.rb
sed "s/8080/$PORT/" examples/webclient_demo.rb > tmp/webclient_test.rb

"$B" tmp/webserver_test.rb > tmp/net_srv.out 2> tmp/net_srv.err &
SRV=$!
trap 'kill $SRV 2>/dev/null' EXIT
sleep 1

"$B" tmp/webclient_test.rb > tmp/net_cli.out 2> tmp/net_cli.err
STATUS=$?

kill $SRV 2>/dev/null
wait $SRV 2>/dev/null
trap - EXIT

failures=0
[ "$STATUS" -eq 0 ] || { echo "ECHEC [client] : statut $STATUS != 0"; failures=$((failures + 1)); }
grep -q "HTTP/1.1 200 OK" tmp/net_cli.out || { echo "ECHEC [client] : pas de 'HTTP/1.1 200 OK'"; failures=$((failures + 1)); }
grep -q "hello from NINA-78 actor" tmp/net_cli.out || { echo "ECHEC [client] : pas de corps attendu"; failures=$((failures + 1)); }
[ ! -s tmp/net_srv.err ] || { echo "ECHEC [serveur] : stderr non vide : $(head -1 tmp/net_srv.err)"; failures=$((failures + 1)); }

rm -f tmp/webserver_test.rb tmp/webclient_test.rb tmp/net_srv.out tmp/net_srv.err tmp/net_cli.out tmp/net_cli.err

if [ "$failures" -eq 0 ]; then
    echo "NETWORK SMOKE : TOUT OK"
    exit 0
fi
echo "NETWORK SMOKE : $failures ECHEC(S)"
exit 1
