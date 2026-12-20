#!/bin/sh
# tests/run_ninaps_admin.sh — N4 admin server gate (REGAL, token auth, CRUD).
# NINA-78: no require in entry-point files (NINA-78 forbids `class` after
# executable code) — the server is concatenated like the other gates.
set -u
cd "$(dirname "$0")/.."

PORT=${NINAPS_ADMIN_TEST_PORT:-11655}
WORK=tmp/ninaps_n4_admin_gate
TOKEN="gate-token-$RANDOM$RANDOM"

cleanup() {
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

fail=0
run() {
  desc="$1"; shift
  echo "== $desc"
  if "$@"; then
    echo "  ok"
  else
    echo "  FAIL: $desc"
    fail=$((fail + 1))
  fi
}

rm -rf "$WORK"
mkdir -p "$WORK"
cat examples/regal.rb \
    examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/admin_server.nina > "$WORK/admin.nina"

echo "== refuse to start without ADMIN_TOKEN"
if ./build/NINA-78 "$WORK/admin.nina" "$PORT" "$WORK/a.ngb" "$WORK/a.prp" > /tmp/admin_gate_notoken.log 2>&1; then
  echo "  FAIL: should refuse without token"; fail=$((fail + 1))
else
  grep -qi "ADMIN_TOKEN" /tmp/admin_gate_notoken.log && echo "  ok (refused)" || { echo "  FAIL: missing ADMIN_TOKEN refusal message"; fail=$((fail + 1)); }
fi

# start the admin (token set)
export ADMIN_TOKEN="$TOKEN"
nohup ./build/NINA-78 "$WORK/admin.nina" "$PORT" "$WORK/a.ngb" "$WORK/a.prp" > /tmp/admin_gate.log 2>&1 &
SRV_PID=$!
sleep 1.2

echo "== /health without token -> 401"
code=$(curl -s -o /dev/null -w "%{http_code}" "http://127.0.0.1:${PORT}/health")
[ "$code" = "401" ] && echo "  ok" || { echo "  FAIL: expected 401, got $code"; fail=$((fail + 1)); }

echo "== POST /mailboxes -> 201 (hashed client password)"
code=$(curl -s -o /tmp/admin_gate_post.log -w "%{http_code}" -X POST \
  -H "X-Admin-Token: ${TOKEN}" \
  --data-binary "s3cret" \
  "http://127.0.0.1:${PORT}/mailboxes?email=ada@example.net")
[ "$code" = "201" ] && echo "  ok" || { echo "  FAIL: expected 201, got $code"; cat /tmp/admin_gate_post.log; fail=$((fail + 1)); }

echo "== /health with token -> 200 (graph+mailbox now exist)"
code=$(curl -s -o /dev/null -w "%{http_code}" -H "X-Admin-Token: ${TOKEN}" "http://127.0.0.1:${PORT}/health")
[ "$code" = "200" ] && echo "  ok" || { echo "  FAIL: expected 200, got $code"; fail=$((fail + 1)); }

echo "== stored password is PBKDF2 hash (never plaintext)"
grep -q -F "pbkdf2\$600000\$" "$WORK/a.prp" && echo "  ok" || { echo "  FAIL: no PBKDF2 hash in property file"; cat "$WORK/a.prp"; fail=$((fail + 1)); }
if grep -q "s3cret" "$WORK/a.prp"; then
  echo "  FAIL: plaintext password found in property file"; fail=$((fail + 1))
else
  echo "  ok (no plaintext)"
fi

echo "== GET /mailboxes lists ada@example.net"
out=$(curl -s -H "X-Admin-Token: ${TOKEN}" "http://127.0.0.1:${PORT}/mailboxes")
echo "$out" | grep -q "ada@example.net" && echo "  ok" || { echo "  FAIL: expected ada@example.net, got: $out"; fail=$((fail + 1)); }

echo "== DELETE /mailboxes -> 204 (empty mailbox)"
code=$(curl -s -o /dev/null -w "%{http_code}" -X DELETE -H "X-Admin-Token: ${TOKEN}" "http://127.0.0.1:${PORT}/mailboxes?email=ada@example.net")
[ "$code" = "204" ] && echo "  ok" || { echo "  FAIL: expected 204, got $code"; fail=$((fail + 1)); }

echo "== GET /mailboxes after DELETE -> empty"
out=$(curl -s -H "X-Admin-Token: ${TOKEN}" "http://127.0.0.1:${PORT}/mailboxes")
[ -z "$out" ] && echo "  ok" || { echo "  FAIL: expected empty list, got: $out"; fail=$((fail + 1)); }

echo "== GET /health after delete -> 200"
code=$(curl -s -o /dev/null -w "%{http_code}" -H "X-Admin-Token: ${TOKEN}" "http://127.0.0.1:${PORT}/health")
[ "$code" = "200" ] && echo "  ok" || { echo "  FAIL: expected 200, got $code"; fail=$((fail + 1)); }

kill "$SRV_PID" 2>/dev/null
SRV_PID=

echo
if [ "$fail" -gt 0 ]; then
  echo "NINAPS ADMIN (N4): FAIL ($fail)"
  exit 1
fi
echo "NINAPS ADMIN (N4): TOUT OK"
