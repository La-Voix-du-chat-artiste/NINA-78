#!/bin/sh
# tests/run_ninaps_imap.sh — golden-transcript gate for the N0 IMAP read core.
# NINA-78: no require; examples/*.nina are concatenated, then run as one script
# (same pattern as tests/run_regal.sh). The transcript client replays C: lines
# byte-for-byte against the server (S: asserted, C: sent).
export NIMAPS_ALLOW_INSECURE=1
set -u
cd "$(dirname "$0")/.."

PORT=${NINAPS_TEST_PORT:-11531}
WORK=tmp/ninaps_n0
TRAP_PID=

fail=0
cleanup() {
  if [ -n "$TRAP_PID" ]; then
    kill "$TRAP_PID" 2>/dev/null
    wait "$TRAP_PID" 2>/dev/null
  fi
}
trap cleanup EXIT INT TERM

rm -rf "$WORK"
mkdir -p "$WORK"

# 1. seed the fixture (explicit concat: store + mime_parse + Fixture class)
cat examples/ninaps.DS41/store.nina examples/ninaps.DS41/mime_parse.nina examples/ninaps.DS41/fixture.nina > "$WORK/fixture.nina"
if ! ./build/NINA-78 "$WORK/fixture.nina" "$WORK/ninaps.ngb" "$WORK/ninaps.prp" > "$WORK/fixture.log" 2>&1; then
  echo "FAIL fixture seed:"; cat "$WORK/fixture.log"; exit 1
fi

# 2. build the server (concatenated, single scope — no require in NINA-78)
cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina \
    examples/ninaps.DS41/imap_session.nina \
    examples/ninaps.DS41/fetcher.nina \
    examples/ninaps.DS41/ninaps.nina > "$WORK/ninaps_server.nina"

# 3. start server
./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/ninaps.ngb" "$WORK/ninaps.prp" &
TRAP_PID=$!

# 4. give the server a moment to bind and print its banner
sleep 1.2

# 5. replay the transcript
out=$(./build/NINA-78 examples/ninaps.DS41/transcript_client.nina "$PORT" tests/transcripts/select_fetch.txt 2>&1)
rc=$?
echo "$out"
if [ "$rc" != "0" ] || echo "$out" | grep -q "^FAIL"; then
  echo "FAIL transcript replay"
  fail=1
fi

# 6. replay a synchronized literal ({n}) transcript (APPEND)
out=$(./build/NINA-78 examples/ninaps.DS41/transcript_client.nina "$PORT" tests/transcripts/append_literal.txt 2>&1)
rc=$?
echo "$out"
if [ "$rc" != "0" ] || echo "$out" | grep -q "^FAIL"; then
  echo "FAIL literal transcript replay"
  fail=1
fi

cleanup
trap - EXIT INT TERM
if [ "$fail" = "0" ]; then
  echo "NINAPS IMAP (N0): TOUT OK"
else
  echo "NINAPS IMAP (N0): ECHEC"
fi
exit $fail
