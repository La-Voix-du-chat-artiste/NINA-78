#!/bin/sh
# run_golden.sh — tests CLI CP-01 : help, version, refus d'usage.
# Sortie programme sur stdout, diagnostics sur stderr (docs/grammar.md §6).
set -u
cd "$(dirname "$0")/.."

failures=0

check() {
    desc="$1"; shift
    expected_status="$1"; shift
    stdout_pattern="$1"; shift
    stderr_pattern="$1"; shift

    stdout_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-out.XXXXXX")
    stderr_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-err.XXXXXX")
    sh -c "$*" >"$stdout_file" 2>"$stderr_file"
    status=$?

    ok=1
    [ "$status" -eq "$expected_status" ] || { echo "ECHEC [$desc] : statut $status != $expected_status"; ok=0; }
    if [ -n "$stdout_pattern" ]; then
        grep -q "$stdout_pattern" "$stdout_file" || { echo "ECHEC [$desc] : stdout sans '$stdout_pattern'"; ok=0; }
    else
        [ ! -s "$stdout_file" ] || { echo "ECHEC [$desc] : stdout non vide"; ok=0; }
    fi
    if [ -n "$stderr_pattern" ]; then
        grep -q "$stderr_pattern" "$stderr_file" || { echo "ECHEC [$desc] : stderr sans '$stderr_pattern'"; ok=0; }
    else
        [ ! -s "$stderr_file" ] || { echo "ECHEC [$desc] : stderr non vide : $(cat "$stderr_file")"; ok=0; }
    fi
    [ "$ok" -eq 1 ] || failures=$((failures + 1))
    rm -f "$stdout_file" "$stderr_file"
}

B="./${SP_BUILD:-build}/NINA-78"

check "help"                    0  "contracts" ""  "$B --help"
check "version"                 0  "NINA-78" ""  "$B --version"
check "pas de fichier"          2  "" "SP_ERR_USAGE"  "$B"
check "option inconnue"         2  "" "SP_ERR_USAGE"  "$B --nope script.rb"
check "fichier absent"          2  "" "SP_ERR_USAGE"  "$B does-not-exist.rb"
check "contracts invalide"      2  "" "SP_ERR_USAGE"  "$B --contracts=maybe examples/account.rb"
check "heap zero"               2  "" "SP_ERR_USAGE"  "$B --heap-bytes=0 examples/account.rb"
check "heap negatif"            2  "" "SP_ERR_USAGE"  "$B --heap-bytes=-1 examples/account.rb"
check "heap non numerique"      2  "" "SP_ERR_USAGE"  "$B --heap-bytes=abc examples/account.rb"
check "heap vide"               2  "" "SP_ERR_USAGE"  "$B --heap-bytes= examples/account.rb"
check "heap depassement"        2  "" "SP_ERR_USAGE"  "$B --heap-bytes=99999999999999999999999 examples/account.rb"
check "depth zero"              2  "" "SP_ERR_USAGE"  "$B --max-call-depth=0 examples/account.rb"
check "steps invalide"          2  "" "SP_ERR_USAGE"  "$B --max-steps=x examples/account.rb"
check "steps zero accepte"      0  "" ""              "$B --max-steps=0 tests/golden/core_silent.rb"
check "contracts off accepte"   0  "" ""              "$B --contracts=off tests/golden/core_silent.rb"
# env: nom construit dynamiquement (SpString sans NUL final garanti).
check "env nom dynamique"       0  "^ok$" ""        "NINA78_ENV_PROBE=ok $B tests/golden/env_probe.rb"
# CP-75 : les arguments après le script sont des args programme (args()),
# plus une erreur d'usage — un second fichier est un arg, pas un 2e script.
check "args après le script"    0  "" ""              "$B tests/golden/core_silent.rb extra-arg"
check "args --option après script" 0 "" ""            "$B tests/golden/core_silent.rb --bounded 16"
check "dump-ast account"       0  "class_def" ""  "$B --dump-ast examples/account.rb"
check "erreur syntaxe parser"  4  "" "SP_ERR_SYNTAX"  "$B tests/errors/syntax_missing_end.rb"
check "erreur litteral"        11 "" "SP_ERR_INTEGER_OVERFLOW" "$B tests/errors/int_literal_too_large.rb"
check "erreur classe inconnue" 8  "" "SP_ERR_NAME"       "$B tests/errors/classes_unknown_method.rb"
check "erreur arite methode"   9  "" "SP_ERR_ARITY"      "$B tests/errors/classes_bad_arity.rb"
check "erreur ordre string"    5  "" "SP_ERR_UNSUPPORTED" "$B tests/errors/strings_order.rb"
check "erreur ecriture oob"   10  "" "SP_ERR_INDEX"      "$B tests/errors/arrays_oob_write.rb"
check "erreur arite builtin"   9  "" "SP_ERR_ARITY"      "$B tests/errors/builtins_bad_arity.rb"
# CP-59 : write_file/append_file — erreur de type et chemin trop long.
check "erreur write_file type" 7  "" "SP_ERR_TYPE"       "$B tests/errors/io_write_bad_type.rb"
check "erreur write_file chemin" 16 "" "SP_ERR_LIMIT"     "$B tests/errors/io_write_bad_path.rb"
# CP-60 : littéral float invalide.
check "erreur float invalide"  4  "" "SP_ERR_SYNTAX"     "$B tests/errors/float_bad_literal.rb"
# CP-62 : Graph natif — id inconnu et fichier corrompu.
check "erreur graph id inconnu" 10 "" "SP_ERR_INDEX"     "$B tests/errors/graph_bad_id.rb"
check "erreur graph load corrompu" 3 "" "SP_ERR_IO"      "$B tests/errors/graph_load_corrupt.rb"
# CP-63 : MasgPack — buffer tronqué et type non sérialisable.
check "erreur masgpack tronque"  3 "" "SP_ERR_IO"         "$B tests/errors/masgpack_truncated.rb"
check "erreur masgpack type"     5 "" "SP_ERR_UNSUPPORTED" "$B tests/errors/masgpack_unsupported.rb"
# CP-64 : Property — fichier corrompu (en-tête invalide).
check "erreur property corrompu" 3 "" "SP_ERR_IO"         "$B tests/errors/property_corrupt.rb"
# CP-64 : Property#transaction — AST uniquement (LIM-065), sortie exacte.
tx_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-tx.XXXXXX")
tx_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-txerr.XXXXXX")
"$B" tests/property_transaction.rb >"$tx_out" 2>"$tx_err"
tx_status=$?
[ "$tx_status" -eq 0 ] || {
    echo "ECHEC [property transaction] : statut $tx_status != 0"
    failures=$((failures + 1))
}
if [ "$(cat "$tx_out")" != "99
1" ]; then
    echo "ECHEC [property transaction] : stdout attendu '99/1' :"
    cat "$tx_out"
    failures=$((failures + 1))
fi
[ ! -s "$tx_err" ] || {
    echo "ECHEC [property transaction] : stderr non vide : $(head -1 "$tx_err")"
    failures=$((failures + 1))
}
rm -f "$tx_out" "$tx_err"
# CP-64 : Property.update — 100 rounds en acteurs dédiés, sortie exacte.
up_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-up.XXXXXX")
up_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-uperr.XXXXXX")
"$B" tests/property_update.rb >"$up_out" 2>"$up_err"
up_status=$?
[ "$up_status" -eq 0 ] || {
    echo "ECHEC [property update] : statut $up_status != 0"
    failures=$((failures + 1))
}
if [ "$(cat "$up_out")" != "1
1
2" ]; then
    echo "ECHEC [property update] : stdout attendu '1/1/2' :"
    cat "$up_out"
    failures=$((failures + 1))
fi
[ ! -s "$up_err" ] || {
    echo "ECHEC [property update] : stderr non vide : $(head -1 "$up_err")"
    failures=$((failures + 1))
}
rm -f "$up_out" "$up_err"
# CP-26 : `each` existe mais exige un bloc attaché (acteur-par-élément).
check "erreur each sans bloc"   5  "" "Array#each exige un bloc" "$B tests/errors/arrays_each.rb"
check "erreur ordre string msg" 5  "" "comparaison d'ordre" "$B tests/errors/strings_order.rb"
# CP-11 : les contrats s'exécutent. `deposit(50)` réussit (require +
# ensure + old), `withdraw(110)` réussit (150 -> 40), puis
# `withdraw(200)` échoue avec la précondition `sufficient_funds`
# (comportement final documenté dans l'en-tête de l'exemple) ; le
# solde reste inchangé (40) car le corps n'est jamais exécuté.
# Sortie EXACTE de l'exemple (CP-12 : invariants actifs) : 150 puis
# 40 sur stdout, échec de précondition `sufficient_funds` sur stderr,
# aucune autre sortie (le corps de withdraw(200) n'est jamais exécuté).
acct_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-acct.XXXXXX")
acct_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-accterr.XXXXXX")
"$B" examples/account.rb >"$acct_out" 2>"$acct_err"
acct_status=$?
[ "$acct_status" -eq 13 ] || {
    echo "ECHEC [exemple account] : statut $acct_status != 13"
    failures=$((failures + 1))
}
if [ "$(cat "$acct_out")" != "150
40" ]; then
    echo "ECHEC [exemple account] : stdout exact attendu '150/40' :"
    cat "$acct_out"
    failures=$((failures + 1))
fi
grep -q "SP_ERR_PRECONDITION: precondition 'sufficient_funds'" \
    "$acct_err" || {
    echo "ECHEC [exemple account] : stderr sans sufficient_funds"
    failures=$((failures + 1))
}
rm -f "$acct_out" "$acct_err"

# CP-21 : démo Actor — chaîne de montage 3 acteurs, sortie verbatim.
demo_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demo.XXXXXX")
demo_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demoerr.XXXXXX")
"$B" examples/actor_demo.rb >"$demo_out" 2>"$demo_err"
demo_status=$?
[ "$demo_status" -eq 0 ] || {
    echo "ECHEC [exemple actor_demo] : statut $demo_status != 0"
    failures=$((failures + 1))
}
if [ "$(cat "$demo_out")" != "pizza+sauce+baked" ]; then
    echo "ECHEC [exemple actor_demo] : stdout attendu 'pizza+sauce+baked' :"
    cat "$demo_out"
    failures=$((failures + 1))
fi
[ ! -s "$demo_err" ] || {
    echo "ECHEC [exemple actor_demo] : stderr non vide : $(head -1 "$demo_err")"
    failures=$((failures + 1))
}
rm -f "$demo_out" "$demo_err"

# CP-27 : démo blocs — each acteur-par-élément + Block#call, verbatim.
demo2_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demo2.XXXXXX")
demo2_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demo2err.XXXXXX")
"$B" examples/each_demo.rb >"$demo2_out" 2>"$demo2_err"
demo2_status=$?
[ "$demo2_status" -eq 0 ] || {
    echo "ECHEC [exemple each_demo] : statut $demo2_status != 0"
    failures=$((failures + 1))
}
if [ "$(cat "$demo2_out")" != "1
2
3
42
7" ]; then
    echo "ECHEC [exemple each_demo] : stdout attendu '1/2/3/42/7' :"
    cat "$demo2_out"
    failures=$((failures + 1))
fi
[ ! -s "$demo2_err" ] || {
    echo "ECHEC [exemple each_demo] : stderr non vide : $(head -1 "$demo2_err")"
    failures=$((failures + 1))
}
rm -f "$demo2_out" "$demo2_err"

# CP-29 : démo serveur web sur acteurs — un RequestHandler spawned par
# requête via Array#each, sortie verbatim.
demo3_out=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demo3.XXXXXX")
demo3_err=$(mktemp "${TMPDIR:-/tmp}/NINA-78-demo3err.XXXXXX")
"$B" examples/webserver_demo.rb >"$demo3_out" 2>"$demo3_err"
demo3_status=$?
[ "$demo3_status" -eq 0 ] || {
    echo "ECHEC [exemple webserver_demo] : statut $demo3_status != 0"
    failures=$((failures + 1))
}
if [ "$(cat "$demo3_out")" != "HTTP/1.1 200 OK index
HTTP/1.1 200 OK about
HTTP/1.1 404 Not Found" ]; then
    echo "ECHEC [exemple webserver_demo] : stdout attendu :"
    cat "$demo3_out"
    failures=$((failures + 1))
fi
[ ! -s "$demo3_err" ] || {
    echo "ECHEC [exemple webserver_demo] : stderr non vide : $(head -1 "$demo3_err")"
    failures=$((failures + 1))
}
rm -f "$demo3_out" "$demo3_err"
# CP-50 : limite d'arène PAR ACTEUR — l'acteur dépasse, crash propre
# SP_ERR_OUT_OF_MEMORY (17), le superviseur rapporte le diagnostic.
check "acteur hors arene"      17 "" "SP_ERR_OUT_OF_MEMORY" \
    "$B --actor-heap-bytes=65536 tests/errors/actor_heap_exceeded.rb"
check "actor-heap-bytes invalide" 2 "" "SP_ERR_USAGE" \
    "$B --actor-heap-bytes=abc tests/golden/core_silent.rb"
check "actor-gc-bytes invalide" 2 "" "SP_ERR_USAGE" \
    "$B --actor-gc-bytes=abc tests/golden/core_silent.rb"
check "actor-gc-bytes accepte" 0 "" "" \
    "$B --actor-gc-bytes=65536 tests/golden/core_silent.rb"
check "steps zero accepte"     0  "" ""              "$B --max-steps=0 tests/golden/core_silent.rb"
check "contracts off accepte"  0  "" ""              "$B --contracts=off tests/golden/core_silent.rb"

# Fixtures golden CP-08 : programmes complets, sortie comparée verbatim.
# Format .expect (tests/README.md) : ligne 1 = code de sortie, section
# optionnelle `stdout:` (verbatim jusqu'a `stderr-pattern:`), puis
# `stderr-pattern: <motif>` (vide = stderr doit etre vide).
golden_fixture() {
    rb="$1"
    expect="${rb%.rb}.expect"
    expected_code=$(head -n 1 "$expect")
    stdout_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-out.XXXXXX")
    stderr_file=$(mktemp "${TMPDIR:-/tmp}/NINA-78-err.XXXXXX")
    expected_stdout=$(mktemp "${TMPDIR:-/tmp}/NINA-78-exp.XXXXXX")
    "$B" "$rb" >"$stdout_file" 2>"$stderr_file"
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
    stderr_pattern=$(sed -n 's/^stderr-pattern: //p' "$expect")
    if [ -n "$stderr_pattern" ]; then
        grep -q "$stderr_pattern" "$stderr_file" || { echo "ECHEC [$rb] : stderr sans '$stderr_pattern'"; ok=0; }
    else
        [ ! -s "$stderr_file" ] || { echo "ECHEC [$rb] : stderr non vide : $(head -1 "$stderr_file")"; ok=0; }
    fi
    [ "$ok" -eq 1 ] || failures=$((failures + 1))
    rm -f "$stdout_file" "$stderr_file" "$expected_stdout"
}

for rb in tests/golden/core_*.rb; do
    golden_fixture "$rb"
done

# Fixtures golden CP-09 : classes, objets, héritage.
for rb in tests/golden/cls_*.rb; do
    golden_fixture "$rb"
done

# Fixtures golden CP-10 : String/Array builtins.
for rb in tests/golden/strings_*.rb tests/golden/arrays_*.rb; do
    golden_fixture "$rb"
done

# Fixtures actor CP-20 : feature Actor (tests/actor/, sémantique CP-15).
for rb in tests/actor/*.rb; do
    golden_fixture "$rb"
done

# Fixtures blocs CP-23…CP-26 : blocs vivants + Array#each
# acteur-par-élément (tests/blocks/, sémantique DISCOVERY.md §16).
for rb in tests/blocks/*.rb; do
    golden_fixture "$rb"
done

# Fixtures contrats CP-11/CP-12 : préconditions, postconditions,
# old/result, héritage require-OR / ensure-AND, invariants de classe
# (AND parent -> enfant) et frontière dynamique.
for rb in tests/contracts/*.rb; do
    golden_fixture "$rb"
done

# --contracts=off : désactive les contrats (jamais les contrôles
# mémoire) ; le programme à précondition fausse s'exécute normalement.
check "contracts off execute"  0  "42" "" \
    "$B --contracts=off tests/errors/contracts_off.rb"

# Limite de pas : programme infini arrete (CP-08 porte de sortie).
check "max-steps arrete"       16 "" "SP_ERR_LIMIT"  \
    "$B --max-steps=500 tests/golden/limit_max_steps.rb"

# Fichier vide : accepte, sortie 0, rien execute (CP-03/vm.h).
: > "$(mktemp -d)/empty.rb" 2>/dev/null || true
empty_file=$(mktemp /tmp/NINA-78-empty.XXXXXX).rb
: > "$empty_file"
check "fichier vide"           0  "" ""              "$B $empty_file"
rm -f "${empty_file%.rb}"

if [ "$failures" -eq 0 ]; then
    echo "GOLDEN CLI : TOUT OK"
    exit 0
fi
echo "GOLDEN CLI : $failures ECHEC(S)"
exit 1
