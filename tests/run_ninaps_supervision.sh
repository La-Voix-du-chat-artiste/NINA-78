#!/bin/sh
# tests/run_ninaps_supervision.sh — N4 supervision gate.
# Fork-per-fetcher supervisor: a dead/unreachable upstream must NOT crash
# the serve loop; the fetcher child exits non-zero and is dropped.
export NIMAPS_ALLOW_INSECURE=1
set -u
cd "$(dirname "$0")/.."

PORT=${NINAPS_SUPERVISION_TEST_PORT:-11671}
UPSTREAM_PORT=${NINAPS_SUPERVISION_UPSTREAM_PORT:-11672}
WORK=tmp/ninaps_n4_supervision

cleanup() {
  [ -n "${SRV_PID:-}" ] && kill -TERM "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

fail=0

rm -rf "$WORK"
mkdir -p "$WORK"
cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina \
    examples/ninaps.DS41/imap_session.nina \
    examples/ninaps.DS41/fetcher.nina \
    examples/ninaps.DS41/ninaps.nina > "$WORK/ninaps_server.nina"

export NIMAPS_SECRET_KEY=000102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f
rm -f /tmp/supervision_test.log

echo "== seed mailbox (client PBKDF2 + encrypted upstream)"
./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$WORK/a.ngb" "$WORK/a.prp" s3cret

echo "== start serve with UNREACHABLE upstream (no fake upstream on $UPSTREAM_PORT)"
nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UPSTREAM_PORT" 1200 > /tmp/supervision_test.log 2>&1 &
SRV_PID=$!
sleep 3.2

echo "== serve must still be alive (dead upstream must not crash it)"
if kill -0 "$SRV_PID" 2>/dev/null; then
  echo "  ok"
else
  echo "  FAIL: serve process died (dead upstream crashed it)"
  cat /tmp/supervision_test.log
  fail=$((fail + 1))
fi

echo "== supervisor logged the fetcher exit"
if grep -q "fetcher exited" /tmp/supervision_test.log; then
  echo "  ok"
else
  echo "  FAIL: expected 'fetcher exited' line in serve log"
  cat /tmp/supervision_test.log
  fail=$((fail + 1))
fi

echo "== IMAP port still answers (greeting)"
greet=$(exec 3<>/dev/tcp/127.0.0.1/$PORT; head -c 40 <&3; exec 3<&-)
grep -q "OK" <<<"$greet" && echo "  ok" || { echo "  FAIL: no greeting on IMAP port, got: $greet"; fail=$((fail + 1)); }

echo "== graceful shutdown (SIGTERM) exits cleanly"
kill -TERM "$SRV_PID" 2>/dev/null
wait "$SRV_PID" 2>/dev/null
SRV_PID=
code=$?
[ "$code" = "0" ] && echo "  ok" || { echo "  FAIL: exit code was $code (expected 0)"; fail=$((fail + 1)); }
if grep -q "shutting down" /tmp/supervision_test.log; then
  echo "  ok (graceful message)"
else
  echo "  FAIL: expected 'shutting down' in serve log"
  fail=$((fail + 1))
fi

# --- second section: hung upstream -> deadline kill + backoff skip -----
HUNG_PORT=${NINAPS_HUNG_UPSTREAM_PORT:-11772}
PORT_HUNG=${NINAPS_HUNG_TEST_PORT:-11771}
HUNG_LOG=/tmp/supervision_hung.log
HUNG_PID=

cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina \
    examples/ninaps.DS41/imap_session.nina \
    examples/ninaps.DS41/fetcher.nina \
    examples/ninaps.DS41/ninaps.nina > "$WORK/ninaps_server.nina"

./build/NINA-78 tests/hung_upstream.nina "$HUNG_PORT" > /tmp/hung_upstream.log 2>&1 &
HUNG_PID=$!
sleep 0.5

HUNG_WORK=tmp/ninaps_n4_supervision_hung
rm -rf "$HUNG_WORK"
mkdir -p "$HUNG_WORK"
export NIMAPS_SECRET_KEY=000102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f
export NINAPS_DEADLINE_MS=1200
export NINAPS_BACKOFF_BASE_MS=3000
./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$HUNG_WORK/a.ngb" "$HUNG_WORK/a.prp" s3cret > /dev/null

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT_HUNG" "$HUNG_WORK/a.ngb" "$HUNG_WORK/a.prp" 127.0.0.1 "$HUNG_PORT" 700 0 > "$HUNG_LOG" 2>&1 &
SRV_PID=$!
sleep 4.5

echo "== hung upstream: serve still alive (deadline kill must not crash it)"
if kill -0 "$SRV_PID" 2>/dev/null; then
  echo "  ok"
else
  echo "  FAIL: serve died with hung upstream"
  cat "$HUNG_LOG"
  fail=$((fail + 1))
fi

echo "== hung upstream: IMAP port still answers (greeting)"
greet=$(exec 3<>/dev/tcp/127.0.0.1/$PORT_HUNG; head -c 40 <&3; exec 3<&-)
grep -q "OK" <<<"$greet" && echo "  ok" || { echo "  FAIL: no greeting, got: $greet"; fail=$((fail + 1)); }

echo "== hung upstream: graceful shutdown (SIGTERM)"
kill -TERM "$SRV_PID" 2>/dev/null
wait "$SRV_PID" 2>/dev/null
SRV_PID=
code=$?
[ "$code" = "0" ] && echo "  ok" || { echo "  FAIL: exit code was $code (expected 0)"; fail=$((fail + 1)); }

# stdout is block-buffered when redirected — the graceful exit flushes it,
# so log checks happen only after the wait.
echo "== hung upstream: deadline killed the hung child"
if grep -q "fetcher hung" "$HUNG_LOG"; then
  echo "  ok"
else
  echo "  FAIL: expected 'fetcher hung' line in serve log"
  cat "$HUNG_LOG"
  fail=$((fail + 1))
fi

echo "== hung upstream: backoff skip applied after a failure"
if grep -q "skipped this tick" "$HUNG_LOG"; then
  echo "  ok"
else
  echo "  FAIL: expected a backoff-skip line in serve log"
  cat "$HUNG_LOG"
  fail=$((fail + 1))
fi

kill "$HUNG_PID" 2>/dev/null
HUNG_PID=

# --- third section: hot restart (SIGHUP) ---------------------------------
# A generous deadline (the hung child must still be alive at SIGHUP time).
PORT_HOT=${NINAPS_HOT_TEST_PORT:-11773}
HOT_LOG=/tmp/supervision_hot.log
HUNG_PORT=${NINAPS_HUNG_UPSTREAM_PORT:-11772}
HUNG_PID=

./build/NINA-78 tests/hung_upstream.nina "$HUNG_PORT" > /tmp/hung_upstream_hot.log 2>&1 &
HUNG_PID=$!
sleep 0.5

HOT_WORK=tmp/ninaps_n4_supervision_hot
rm -rf "$HOT_WORK"
mkdir -p "$HOT_WORK"
export NIMAPS_DEADLINE_MS=60000
export NINAPS_BACKOFF_BASE_MS=500
./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$HOT_WORK/a.ngb" "$HOT_WORK/a.prp" s3cret > /dev/null

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT_HOT" "$HOT_WORK/a.ngb" "$HOT_WORK/a.prp" 127.0.0.1 "$HUNG_PORT" 700 0 > "$HOT_LOG" 2>&1 &
SRV_PID=$!
sleep 2.5

echo "== hot restart (SIGHUP) kills live fetchers (serve restarts them next tick)"
kill -HUP "$SRV_PID" 2>/dev/null
sleep 1.5

echo "== hot restart: serve still alive after SIGHUP"
if kill -0 "$SRV_PID" 2>/dev/null; then
  echo "  ok"
else
  echo "  FAIL: serve died on SIGHUP"
  cat "$HOT_LOG"
  fail=$((fail + 1))
fi

echo "== hot restart: graceful shutdown (SIGTERM)"
kill -TERM "$SRV_PID" 2>/dev/null
wait "$SRV_PID" 2>/dev/null
SRV_PID=
code=$?
[ "$code" = "0" ] && echo "  ok" || { echo "  FAIL: exit code was $code (expected 0)"; fail=$((fail + 1)); }

echo "== hot restart: restarted fetchers logged (flush on exit)"
if grep -q "fetcher restarted" "$HOT_LOG"; then
  echo "  ok"
else
  echo "  FAIL: expected 'fetcher restarted' lines in serve log"
  cat "$HOT_LOG"
  fail=$((fail + 1))
fi

kill "$HUNG_PID" 2>/dev/null
HUNG_PID=

echo
if [ "$fail" -gt 0 ]; then
  echo "NINAPS SUPERVISION (N4): FAIL ($fail)"
  exit 1
fi
echo "NINAPS SUPERVISION (N4): TOUT OK"
