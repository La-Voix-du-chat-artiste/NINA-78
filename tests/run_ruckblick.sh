#!/bin/sh
# tests/run_ruckblick.sh — CP-72 : Ruckblick actor-first (Writer/Follower)
# + commandes add/commit/log/diff. CP-74 : la lib est chargée par require.
set -u
cd "$(dirname "$0")/.."
mkdir -p tmp

cat > tmp/ruckblick_basic.rb << 'EOF'
require "lib/ruckblick.nina"
EOF
cat tests/ruckblick_driver.rb >> tmp/ruckblick_basic.rb

B="./${SP_BUILD:-build}/NINA-78"
out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-ruck.XXXXXX")
err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-ruckerr.XXXXXX")
"$B" tmp/ruckblick_basic.rb >"$out" 2>"$err"
status=$?

expected="1
2
2
1
2
2
commit
1
2
2"

fail=0
[ "$status" -eq 0 ] || { echo "ECHEC : statut $status != 0"; fail=1; }
[ "$(cat "$out")" = "$expected" ] || {
    echo "ECHEC : stdout attendu :"
    echo "$expected"
    echo "--- obtenu :"
    cat "$out"
    fail=1
}
[ -s "$err" ] && { echo "ECHEC : stderr non vide :"; cat "$err"; fail=1; }

# le .ghist existe et le checkpoint auto (dernier acteur mort) ne l'a pas tronqué
[ -s tests/tmp_ruck.ngb.ghist ] || { echo "ECHEC : .ghist absent ou vide"; fail=1; }

rm -f "$out" "$err"
[ "$fail" -eq 0 ] && echo "RUCKBICK CP-72 : TOUT OK" || exit 1
