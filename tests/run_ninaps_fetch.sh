#!/bin/bash
# N1 — Fetcher : sync initial / incrémental / reset UIDVALIDITY.
# fake_upstream = scripted deterministic upstream (test-only).
export NIMAPS_ALLOW_INSECURE=1
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

UP_PORT=${UP_PORT:-11551}
SRV_PORT=${SRV_PORT:-11552}
UVID=${UVID:-1727702401}
COUNT=${COUNT:-12}
WORK=tmp/ninaps_n1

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

cat examples/ninaps.DS41/imap_parser.nina examples/ninaps.DS41/fake_upstream.nina > "$WORK/fake_upstream.nina"

FAIL=0
cleanup() {
  [ -n "${UV_PID:-}" ] && kill "$UV_PID" 2>/dev/null
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

run() {
  echo "== $*"
  "$@"
}

# N4: client password hashed (PBKDF2), upstream password AES-256-GCM encrypted
# with NIMAPS_SECRET_KEY (test fixture key — not a production secret).
export NIMAPS_SECRET_KEY=000102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f
run ./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$WORK/a.ngb" "$WORK/a.prp" s3cret

# --- fake upstream, initial sync -------------------------------------------
rm -f /tmp/fake_upstream.log
nohup ./build/NINA-78 "$WORK/fake_upstream.nina" "$UP_PORT" "$UVID" "$COUNT" > /tmp/fake_upstream.log 2>&1 &
UV_PID=$!
sleep 0.8

OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" sync ada@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "$COUNT messages fetched" || { echo "FAIL: initial sync message count"; FAIL=1; }
echo "$OUT" | grep -q "uidnext=13" || { echo "FAIL: uidnext=13"; FAIL=1; }

# --- incremental sync (no new messages upstream) ----------------------------
OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" sync ada@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "0 messages fetched" || { echo "FAIL: incremental sync should be a no-op"; FAIL=1; }

# --- serve + checker --------------------------------------------------------
nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$SRV_PORT" "$WORK/a.ngb" "$WORK/a.prp" > /tmp/ninaps_n1_serve.log 2>&1 &
SRV_PID=$!
sleep 1.0
OUT=$(./build/NINA-78 examples/ninaps.DS41/checker.nina "$SRV_PORT" 12 0 13 1 8 3 "Weekly status 3")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

# --- UIDVALIDITY reset -------------------------------------------------------
kill "$UV_PID" 2>/dev/null
for i in $(seq 1 50); do
  lsof -nP -iTCP:$UP_PORT -sTCP:LISTEN >/dev/null 2>&1 || break
  sleep 0.1
done
sleep 0.3
NEW_UVID=8888888888
nohup ./build/NINA-78 "$WORK/fake_upstream.nina" "$UP_PORT" "$NEW_UVID" "$COUNT" > /tmp/fake_upstream.log 2>&1 &
UV_PID=$!
sleep 0.8
OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" sync ada@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "resetting INBOX" || { echo "FAIL: UIDVALIDITY reset not triggered"; FAIL=1; }
echo "$OUT" | grep -q "$COUNT messages fetched" || { echo "FAIL: re-fetch after reset"; FAIL=1; }

kill "$SRV_PID" 2>/dev/null
sleep 0.3

SRV_PID=""
nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$SRV_PORT" "$WORK/a.ngb" "$WORK/a.prp" > /tmp/ninaps_n1_serve2.log 2>&1 &
SRV_PID=$!
sleep 1.0
OUT=$(./build/NINA-78 examples/ninaps.DS41/checker.nina "$SRV_PORT" 12 "$NEW_UVID" 13 1 8 3 "Weekly status 3")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS FETCH (N1): TOUT OK"
  exit 0
else
  echo "NINAPS FETCH (N1): ECHEC"
  exit 1
fi
