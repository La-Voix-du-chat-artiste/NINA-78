#!/bin/bash
# N2 — SMTP receive (RFC 5321) via `serve`.
export NIMAPS_ALLOW_INSECURE=1
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

IMAP_PORT=${IMAP_PORT:-11561}
SMTP_PORT=${SMTP_PORT:-2525}
WORK=tmp/ninaps_n2

rm -rf "$WORK"
mkdir -p "$WORK"

cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina \
    examples/ninaps.DS41/imap_session.nina \
    examples/ninaps.DS41/fetcher.nina \
    examples/ninaps.DS41/smtp_server.nina \
    examples/ninaps.DS41/ninaps.nina > "$WORK/ninaps_server.nina"

FAIL=0
cleanup() {
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$WORK/a.ngb" "$WORK/a.prp"

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$IMAP_PORT" "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 11550 999999 "$SMTP_PORT" > /tmp/ninaps_n2_serve.log 2>&1 &
SRV_PID=$!
sleep 1.2

OUT=$(./build/NINA-78 examples/ninaps.DS41/smtp_client.nina "$SMTP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

# IMAP view of the inserted message
OUT=$(./build/NINA-78 examples/ninaps.DS41/checker.nina "$IMAP_PORT" 1 0 2 1 1 1 "Weekly status")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS SMTP (N2): TOUT OK"
  exit 0
else
  echo "NINAPS SMTP (N2): ECHEC"
  exit 1
fi
