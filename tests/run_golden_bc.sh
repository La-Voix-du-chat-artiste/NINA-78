#!/bin/sh
# tests/run_golden_bc.sh — CP-41 : rejoue les fixtures golden en mode
# --bytecode (codegen + bcvm). Périmètre LIM-047 : tests/golden
# uniquement (pas tests/actor, tests/contracts, each-acteur).
set -u
cd "$(dirname "$0")/.."

B="./${SP_BUILD:-build}/NINA-78"
failures=0

golden_fixture() {
    rb="$1"
    expect="${rb%.rb}.expect"
    expected_code=$(head -n 1 "$expect")
    stdout_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-out.XXXXXX")
    stderr_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-err.XXXXXX")
    expected_stdout=$(mktemp "${TMPDIR:-/tmp}/NINA-78-exp.XXXXXX")
    "$B" --bytecode "$rb" >"$stdout_file" 2>"$stderr_file"
    status=$?
    ok=1
    [ "$status" -eq "$expected_code" ] || { echo "ECHEC [$rb] : statut $status != $expected_code"; ok=0; }
    if grep -q '^stdout:$' "$expect"; then
        sed -n '/^stdout:$/,/^stderr-pattern:/p' "$expect" | sed '1d;$d' \
            >"$expected_stdout"
        if ! cmp -s "$expected_stdout" "$stdout_file"; then
            echo "ECHEC [$rb] : stdout attendu :"
            diff "$expected_stdout" "$stdout_file" | head -10
            ok=0
        fi
    else
        [ ! -s "$stdout_file" ] || { echo "ECHEC [$rb] : stdout non vide"; ok=0; }
    fi
    if grep -q '^stderr-pattern:' "$expect"; then
        pat=$(sed -n 's/^stderr-pattern: //p' "$expect")
        if [ -n "$pat" ]; then
            grep -q "$pat" "$stderr_file" || { echo "ECHEC [$rb] : stderr sans '$pat'"; ok=0; }
        else
            [ ! -s "$stderr_file" ] || { echo "ECHEC [$rb] : stderr non vide : $(cat "$stderr_file")"; ok=0; }
        fi
    else
        [ ! -s "$stderr_file" ] || { echo "ECHEC [$rb] : stderr non vide : $(cat "$stderr_file")"; ok=0; }
    fi
    [ "$ok" -eq 1 ] || failures=$((failures + 1))
    rm -f "$stdout_file" "$stderr_file" "$expected_stdout"
}

for rb in tests/golden/*.rb; do
    case "$rb" in
        *limit_max_steps*) continue ;; # nécessite --max-steps, testé à part
    esac
    golden_fixture "$rb"
done

# CP-43 : acteurs et blocs en mode bytecode.
for rb in tests/actor/*.rb tests/blocks/*.rb; do
    golden_fixture "$rb"
done

# Limite de pas en mode bytecode.
"$B" --bytecode --max-steps=500 tests/golden/limit_max_steps.rb \
    >/dev/null 2>&1
[ $? -eq 16 ] || { echo "ECHEC [max-steps bytecode]"; failures=$((failures + 1)); }

if [ "$failures" -eq 0 ]; then
    echo "GOLDEN BYTECODE : TOUT OK"
    exit 0
fi
echo "GOLDEN BYTECODE : $failures ECHEC(S)"
exit 1
