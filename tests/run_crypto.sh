#!/bin/sh
# run_crypto.sh — CP-76 : builtins crypto vendored (DISCOVERY.md §44).
# rejoue les golden crypto en mode AST + bytecode + natif.
set -u
cd "$(dirname "$0")/.."

fail=0
for t in crypto_sha256 crypto_pbkdf2 crypto_aesgcm crypto_password; do
    rb="tests/golden/$t.rb"
    exp="tests/golden/$t.expect"
    want_code=$(head -n 1 "$exp")
    want_out=$(sed -n '/^stdout:$/,/^stderr-pattern:$/p' "$exp" | sed '1d;$d')
    for mode in "" "--bytecode" "--native-arm64"; do
        out=$(./build/NINA-78 $mode "$rb" 2>/dev/null)
        rc=$?
        if [ "$rc" != "$want_code" ] || [ "$out" != "$want_out" ]; then
            echo "ECHEC [$t mode='$mode'] rc=$rc"
            fail=1
        fi
    done
done
if [ "$fail" = "0" ]; then
    echo "CRYPTO (CP-76): TOUT OK"
else
    echo "CRYPTO (CP-76): ECHEC"
fi
exit $fail
