#!/bin/sh
# Hosted GFX acceptance gate. All captured output stays under ./tmp/.
set -u
cd "$(dirname "$0")/.."

B="./${SP_BUILD:-build}/NINA-78"
W="./tmp/graphics"
mkdir -p "$W"
failures=0

check_case() {
    label=$1
    fixture=$2
    expect=$3
    shift 3
    out="$W/$label.out"
    err="$W/$label.err"
    wanted="$W/$label.expected"
    "$B" "$@" "$fixture" >"$out" 2>"$err"
    status=$?
    want_status=$(head -n 1 "$expect")
    ok=1
    [ "$status" -eq "$want_status" ] || {
        echo "ECHEC [$label]: statut $status != $want_status"
        ok=0
    }
    if grep -q '^stdout:$' "$expect"; then
        sed -n '/^stdout:$/,/^stderr-pattern:/p' "$expect" | sed '1d;$d' >"$wanted"
        if ! cmp -s "$wanted" "$out"; then
            echo "ECHEC [$label]: stdout different"
            diff "$wanted" "$out" | head -12
            ok=0
        fi
    else
        [ ! -s "$out" ] || { echo "ECHEC [$label]: stdout non vide"; ok=0; }
    fi
    if grep -q '^stderr-pattern:' "$expect"; then
        pattern=$(sed -n 's/^stderr-pattern: //p' "$expect")
        if [ -n "$pattern" ]; then
            grep -q -- "$pattern" "$err" || {
                echo "ECHEC [$label]: stderr sans '$pattern'"
                ok=0
            }
        else
            [ ! -s "$err" ] || { echo "ECHEC [$label]: stderr non vide"; ok=0; }
        fi
    else
        [ ! -s "$err" ] || { echo "ECHEC [$label]: stderr non vide"; ok=0; }
    fi
    [ "$ok" -eq 1 ] || failures=$((failures + 1))
}

check_serialized() {
    label=$1
    fixture=$2
    expect=$3
    nbc="$W/$label.nbc"
    out="$W/$label.out"
    err="$W/$label.err"
    wanted="$W/$label.expected"
    "$B" compile --bytecode "$fixture" -o "$nbc" \
        >"$W/$label.compile.out" 2>"$W/$label.compile.err"
    status=$?
    if [ "$status" -ne 0 ]; then
        echo "ECHEC [$label]: compilation serializee $status"
        failures=$((failures + 1))
        return 0
    fi
    "$B" run "$nbc" >"$out" 2>"$err"
    status=$?
    want_status=$(head -n 1 "$expect")
    ok=1
    [ "$status" -eq "$want_status" ] || {
        echo "ECHEC [$label]: statut $status != $want_status"
        ok=0
    }
    if grep -q '^stdout:$' "$expect"; then
        sed -n '/^stdout:$/,/^stderr-pattern:/p' "$expect" | sed '1d;$d' >"$wanted"
        if ! cmp -s "$wanted" "$out"; then
            echo "ECHEC [$label]: stdout different"
            diff "$wanted" "$out" | head -12
            ok=0
        fi
    else
        [ ! -s "$out" ] || { echo "ECHEC [$label]: stdout non vide"; ok=0; }
    fi
    if grep -q '^stderr-pattern:' "$expect"; then
        pattern=$(sed -n 's/^stderr-pattern: //p' "$expect")
        if [ -n "$pattern" ]; then
            grep -q -- "$pattern" "$err" || {
                echo "ECHEC [$label]: stderr sans '$pattern'"
                ok=0
            }
        else
            [ ! -s "$err" ] || { echo "ECHEC [$label]: stderr non vide"; ok=0; }
        fi
    else
        [ ! -s "$err" ] || { echo "ECHEC [$label]: stderr non vide"; ok=0; }
    fi
    [ "$ok" -eq 1 ] || failures=$((failures + 1))
}

# Pure algorithms and the seven-call adapter.
check_case core_ast tests/golden/gfx_core.rb tests/golden/gfx_core.expect
check_case core_bc tests/golden/gfx_core.rb tests/golden/gfx_core.expect --bytecode --contracts=off
check_case core_native tests/golden/gfx_core.rb tests/golden/gfx_core.expect --native-arm64 --contracts=off
check_case event_validation_ast tests/golden/gfx_event_validation.rb tests/golden/gfx_event_validation.expect
check_case event_validation_bc tests/golden/gfx_event_validation.rb tests/golden/gfx_event_validation.expect --bytecode --contracts=off
check_case event_validation_native tests/golden/gfx_event_validation.rb tests/golden/gfx_event_validation.expect --native-arm64 --contracts=off
check_case queue_ast tests/golden/gfx_queue.rb tests/golden/gfx_queue.expect
check_case queue_bc tests/golden/gfx_queue.rb tests/golden/gfx_queue.expect --bytecode --contracts=off
check_case queue_native tests/golden/gfx_queue.rb tests/golden/gfx_queue.expect --native-arm64 --contracts=off
check_serialized queue_serialized tests/golden/gfx_queue.rb tests/golden/gfx_queue.expect
check_case blit_ast tests/golden/gfx_blit.rb tests/golden/gfx_blit.expect
check_case blit_bc tests/golden/gfx_blit.rb tests/golden/gfx_blit.expect --bytecode --contracts=off
check_case blit_native tests/golden/gfx_blit.rb tests/golden/gfx_blit.expect --native-arm64 --contracts=off
check_serialized core_serialized tests/golden/gfx_core.rb tests/golden/gfx_core.expect
check_serialized event_validation_serialized tests/golden/gfx_event_validation.rb tests/golden/gfx_event_validation.expect
check_serialized blit_serialized tests/golden/gfx_blit.rb tests/golden/gfx_blit.expect
check_serialized load_serialized tests/golden/gfx_load.rb tests/golden/gfx_load.expect
check_serialized contract_load_serialized tests/golden/gfx_contract_load.rb tests/golden/gfx_contract_load.expect
check_case adapter_ast tests/golden/gfx_adapter.rb tests/golden/gfx_adapter.expect
check_case adapter_bc tests/golden/gfx_adapter.rb tests/golden/gfx_adapter.expect --bytecode

# High-level session wrapper: draw -> present -> event -> clock -> close.
check_case example_ast examples/gfx_headless.nina tests/graphics/gfx_headless.expect
check_case example_bc examples/gfx_headless.nina tests/graphics/gfx_headless.expect --bytecode

# Contract and body-safety negative gates.
check_case precondition_ast tests/golden/gfx_precondition.rb tests/golden/gfx_precondition.expect
check_case precondition_bc tests/golden/gfx_precondition.rb tests/golden/gfx_precondition.expect --bytecode
check_case queue_overflow_bc tests/golden/gfx_queue_overflow.rb tests/golden/gfx_queue_overflow.expect --bytecode
check_case short_buffer_bc tests/golden/gfx_limit.rb tests/golden/gfx_limit.expect --bytecode
check_case closed_handle_bc tests/golden/gfx_closed.rb tests/golden/gfx_closed.expect --bytecode
check_case serialization_bc tests/golden/gfx_serialization.rb tests/golden/gfx_serialization.expect --bytecode
check_case body_off_ast tests/graphics/body_off.rb tests/graphics/body_off.expect --contracts=off
check_case body_off_bc tests/graphics/body_off.rb tests/graphics/body_off.expect --bytecode --contracts=off

if [ "$failures" -eq 0 ]; then
    echo "GFX ACCEPTANCE: TOUT OK"
    exit 0
fi
echo "GFX ACCEPTANCE: $failures ECHEC(S)"
exit 1
