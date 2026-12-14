#!/bin/sh
# tests/run_ninaps_imap.sh — golden-transcript gate for the N0 IMAP read core.
# NINA-78: no require; examples/*.nina are concatenated, then run as one script
# (same pattern as tests/run_regal.sh). The transcript client replays C: lines
# byte-for-byte against the server (S: asserted, C: sent).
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

# 1. seed the fixture
if ! ./build/NINA-78 examples/ninaps/fixture.nina "$WORK/ninaps.ngb" "$WORK/ninaps.prp" > "$WORK/fixture.log" 2>&1; then
  echo "FAIL fixture seed:"; cat "$WORK/fixture.log"; exit 1
fi

# 2. build the server (concatenated, single scope — no require in NINA-78)
cat examples/ninaps/store.nina \
    examples/ninaps/mime_parse.nina \
    examples/ninaps/imap_parser.nina \
    examples/ninaps/imap_respond.nina \
    examples/ninaps/imap_client.nina \
    examples/ninaps/imap_session.nina \
    examples/ninaps/fetcher.nina \
    examples/ninaps/ninaps.nina > "$WORK/ninaps_server.nina"

# 3. start server
./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/ninaps.ngb" "$WORK/ninaps.prp" &
TRAP_PID=$!

# 4. give the server a moment to bind and print its banner
sleep 1.2

# 5. replay the transcript
out=$(./build/NINA-78 examples/ninaps/transcript_client.nina "$PORT" tests/transcripts/select_fetch.txt 2>&1)
rc=$?
echo "$out"
if [ "$rc" != "0" ] || echo "$out" | grep -q "^FAIL"; then
  echo "FAIL transcript replay"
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
