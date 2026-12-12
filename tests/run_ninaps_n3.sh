#!/bin/bash
# N3 — write verbs + query + UID prefix (STORE/SEARCH/EXPUNGE).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

PORT=${PORT:-11563}
WORK=tmp/ninaps_n3

rm -rf "$WORK"
mkdir -p "$WORK"

cat examples/ninaps/store.nina \
    examples/ninaps/mime_parse.nina \
    examples/ninaps/imap_parser.nina \
    examples/ninaps/imap_respond.nina \
    examples/ninaps/imap_client.nina \
    examples/ninaps/imap_session.nina \
    examples/ninaps/fetcher.nina \
    examples/ninaps/smtp_server.nina \
    examples/ninaps/ninaps.nina > "$WORK/ninaps_server.nina"

FAIL=0
cleanup() {
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

run() {
  echo "== $*"
  "$@"
}

run ./build/NINA-78 examples/ninaps/fixture.nina "$WORK/fixture.ngb" "$WORK/fixture.prp"

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/fixture.ngb" "$WORK/fixture.prp" 127.0.0.1 11550 999999 > /tmp/ninaps_n3_serve.log 2>&1 &
SRV_PID=$!
sleep 1.2

OUT=$(./build/NINA-78 examples/ninaps/writer_checker.nina "$PORT")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS WRITE (N3): TOUT OK"
  exit 0
else
  echo "NINAPS WRITE (N3): ECHEC"
  exit 1
fi
