#!/bin/sh
# tests/run_ruckblick_pushpull.sh — CP-73 : push de frames .ghist entre
# deux bases via TCP loopback (serveur :8091, client pousse 2 commits).
set -u
cd "$(dirname "$0")/.."

B="./${SP_BUILD:-build}/NINA-78"
srv_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-rucksrv.XXXXXX")
cli_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-ruckcli.XXXXXX")

"$B" tests/ruckblick_server.rb >"$srv_out" 2>&1 &
SRV=$!
sleep 0.5
"$B" tests/ruckblick_client.rb >"$cli_out" 2>&1
CLI=$?
wait $SRV
SRV_RC=$?

fail=0
[ "$CLI" -eq 0 ] || { echo "ECHEC : client statut $CLI"; cat "$cli_out"; fail=1; }
[ "$SRV_RC" -eq 0 ] || { echo "ECHEC : serveur statut $SRV_RC"; cat "$srv_out"; fail=1; }
[ "$(cat "$cli_out")" = "ok
2" ] || { echo "ECHEC : stdout client attendu 'ok/2' :"; cat "$cli_out"; fail=1; }
[ "$(cat "$srv_out")" = "2" ] || { echo "ECHEC : stdout serveur attendu '2' :"; cat "$srv_out"; fail=1; }
# la base serveur a bien reçu les 2 commits (watermark persisté)
[ -s tests/tmp_ruck_srv.ngb.ghist ] || { echo "ECHEC : .ghist serveur absent"; fail=1; }

rm -f "$srv_out" "$cli_out"
[ "$fail" -eq 0 ] && echo "RUCKBICK CP-73 push/pull : TOUT OK" || exit 1
