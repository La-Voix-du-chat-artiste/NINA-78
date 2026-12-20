#!/bin/sh
# Hosted Pong acceptance gate. Captured output stays under ./tmp/.
# Optional PONG_STAGE=01|02|03 selects one stage-exit acceptance gate.
set -u
cd "$(dirname "$0")/.."

B="./${SP_BUILD:-build}/NINA-78"
W="./tmp/pong"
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

stage=${PONG_STAGE:-all}
case "$stage" in
    all|01|02|03) ;;
    *) echo "PONG STAGE inconnu: $stage (attendu: all, 01, 02, 03)"; exit 2 ;;
esac
stage_is() {
    [ "$stage" = all ] || [ "$stage" = "$1" ]
}

if stage_is 01; then
    # Pure model and deterministic physics.
    check_case model_ast tests/golden/pong_model.rb tests/golden/pong_model.expect
    check_case model_bc tests/golden/pong_model.rb tests/golden/pong_model.expect --bytecode --contracts=off
    check_case model_native tests/golden/pong_model.rb tests/golden/pong_model.expect --native-arm64 --contracts=off
    check_serialized model_serialized tests/golden/pong_model.rb tests/golden/pong_model.expect
    check_case physics_ast tests/golden/pong_physics.rb tests/golden/pong_physics.expect
    check_case physics_bc tests/golden/pong_physics.rb tests/golden/pong_physics.expect --bytecode --contracts=off
    check_case physics_native tests/golden/pong_physics.rb tests/golden/pong_physics.expect --native-arm64 --contracts=off
    check_case game_over_ast tests/golden/pong_game_over.rb tests/golden/pong_game_over.expect
    check_case game_over_bc tests/golden/pong_game_over.rb tests/golden/pong_game_over.expect --bytecode --contracts=off
    check_case game_over_native tests/golden/pong_game_over.rb tests/golden/pong_game_over.expect --native-arm64 --contracts=off
    check_case precondition_ast tests/golden/pong_precondition.rb tests/golden/pong_precondition.expect
    check_case precondition_bc tests/golden/pong_precondition.rb tests/golden/pong_precondition.expect --bytecode
fi

if stage_is 02; then
    # Input validation and rendering.
    check_case input_ast tests/golden/pong_input.rb tests/golden/pong_input.expect
    check_case input_bc tests/golden/pong_input.rb tests/golden/pong_input.expect --bytecode --contracts=off
    check_case input_native tests/golden/pong_input.rb tests/golden/pong_input.expect --native-arm64 --contracts=off
    check_serialized input_serialized tests/golden/pong_input.rb tests/golden/pong_input.expect
    check_case render_ast tests/golden/pong_render.rb tests/golden/pong_render.expect
    check_case render_bc tests/golden/pong_render.rb tests/golden/pong_render.expect --bytecode --contracts=off
    check_case render_native tests/golden/pong_render.rb tests/golden/pong_render.expect --native-arm64 --contracts=off
    check_serialized render_serialized tests/golden/pong_render.rb tests/golden/pong_render.expect
    check_case queue_overflow_ast tests/golden/pong_queue_overflow.rb tests/golden/pong_queue_overflow.expect
    check_case queue_overflow_bc tests/golden/pong_queue_overflow.rb tests/golden/pong_queue_overflow.expect --bytecode
    check_case body_off_ast tests/graphics/pong_body_off.rb tests/graphics/pong_body_off.expect --contracts=off
    check_case body_off_bc tests/graphics/pong_body_off.rb tests/graphics/pong_body_off.expect --bytecode --contracts=off
    check_case queue_body_off_ast tests/graphics/pong_queue_body_off.rb tests/graphics/pong_queue_body_off.expect --contracts=off
    check_case queue_body_off_bc tests/graphics/pong_queue_body_off.rb tests/graphics/pong_queue_body_off.expect --bytecode --contracts=off
fi

if stage_is 03; then
    # Bounded headless application, including its scripted quit.
    check_case headless_ast examples/pong.nina tests/graphics/pong_headless.expect
    check_case headless_bc examples/pong.nina tests/graphics/pong_headless.expect --bytecode --contracts=off
    check_case headless_native examples/pong.nina tests/graphics/pong_headless.expect --native-arm64 --contracts=off
    check_serialized headless_serialized examples/pong.nina tests/graphics/pong_headless.expect
fi

if [ "$failures" -eq 0 ]; then
    if [ "$stage" = all ]; then
        echo "PONG ACCEPTANCE: TOUT OK"
    else
        echo "PONG ACCEPTANCE ($stage): TOUT OK"
    fi
    exit 0
fi
if [ "$stage" = all ]; then
    echo "PONG ACCEPTANCE: $failures ECHEC(S)"
else
    echo "PONG ACCEPTANCE ($stage): $failures ECHEC(S)"
fi
exit 1
