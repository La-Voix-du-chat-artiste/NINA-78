#!/bin/bash
# N4: FlagWrite writeback (PRD §8.4) — STORE enqueues a flags row (persisted);
# the next fetcher sync drains it upstream (UID STORE FLAGS.SILENT) and the
# row disappears. Fake upstream is the in-process mock.
export NIMAPS_ALLOW_INSECURE=1
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

UP_PORT=${UP_PORT:-11531}
SRV_PORT=${SRV_PORT:-11532}
UVID=${UVID:-1727702401}
COUNT=${COUNT:-3}
WORK=tmp/ninaps_writeback

rm -rf "$WORK"
mkdir -p "$WORK"

cat examples/ninaps.DS41/store.nina examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina examples/ninaps.DS41/imap_session.nina \
    examples/ninaps.DS41/fetcher.nina examples/ninaps.DS41/ninaps.nina > "$WORK/ninaps_server.nina"

cat examples/ninaps.DS41/imap_parser.nina examples/ninaps.DS41/fake_upstream.nina > "$WORK/fake_upstream.nina"

# standalone FIFO checker: store.nina + a tiny main
cat examples/ninaps.DS41/store.nina > "$WORK/flag_check.nina"
cat >> "$WORK/flag_check.nina" << 'NIA'
store = Store.new(args()[0], args()[1])
rows = store.flag_writes(args()[2], args()[3])
puts("flag_writes=" + to_s(rows.length))
NIA

FAIL=0
cleanup() {
  [ -n "${UV_PID:-}" ] && kill "$UV_PID" 2>/dev/null
  [ -n "${SRV_PID:-}" ] && kill "$SRV_PID" 2>/dev/null
}
trap cleanup EXIT

export NIMAPS_SECRET_KEY=000102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f

OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" mailbox add ada@example.net s3cret "$WORK/a.ngb" "$WORK/a.prp" s3cret 1)
echo "$OUT"
echo "$OUT" | grep -q "mailbox added\|mailbox updated" || { echo "FAIL: mailbox add"; FAIL=1; }

nohup ./build/NINA-78 "$WORK/fake_upstream.nina" "$UP_PORT" "$UVID" "$COUNT" > /tmp/writeback_upstream.log 2>&1 &
UV_PID=$!
sleep 0.8

OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" sync ada@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "$COUNT messages fetched" || { echo "FAIL: initial sync message count"; FAIL=1; }

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$SRV_PORT" "$WORK/a.ngb" "$WORK/a.prp" > /tmp/writeback_serve.log 2>&1 &
SRV_PID=$!
sleep 1.0

python3 - "$SRV_PORT" > "$WORK/checker_out.txt" << 'PYEOF'
import socket, sys
port = int(sys.argv[1])
s = socket.create_connection(("127.0.0.1", port), timeout=12)

def recv_line():
    buf = b""
    while True:
        chunk = s.recv(1)
        if not chunk:
            return b""
        if chunk == b"\n":
            return buf.rstrip(b"\r").decode()
        buf += chunk

print("greeting: " + str(recv_line()))

def cmd(tag, line):
    s.sendall((line + "\r\n").encode())
    collected = []
    while True:
        reply = recv_line()
        if not reply:
            return "|".join(collected)
        collected.append(reply)
        if reply.startswith(tag + " "):
            return "|".join(collected)

results = {}
results["login"] = cmd("a1", "a1 LOGIN \"ada@example.net\" \"s3cret\"")
results["select"] = cmd("a2", "a2 SELECT INBOX")
results["status_before"] = cmd("a3", "a3 STATUS INBOX (UNSEEN)")
results["store"] = cmd("a4", "a4 STORE 1 +FLAGS (\\Seen)")
results["status_after"] = cmd("a5", "a5 STATUS INBOX (UNSEEN)")
for k, v in results.items():
    print(k + ": " + (v or "<timeout>"))
PYEOF
cat "$WORK/checker_out.txt"

OUT=$(cat "$WORK/checker_out.txt")
echo "$OUT" | grep -E "store: .*a4 OK stored" || { echo "FAIL: STORE not OK"; FAIL=1; }
echo "$OUT" | grep -E "status_before:.*UNSEEN 2" || { echo "FAIL: expected UNSEEN 2 before STORE"; FAIL=1; }
echo "$OUT" | grep -E "status_after:.*UNSEEN 1" || { echo "FAIL: expected UNSEEN 1 after STORE"; FAIL=1; }

# the row must be persisted by the STORE (before any sync)
OUT=$(./build/NINA-78 "$WORK/flag_check.nina" "$WORK/a.ngb" "$WORK/a.prp" ada@example.net INBOX)
echo "$OUT"
echo "$OUT" | grep -q "flag_writes=1" || { echo "FAIL: expected 1 flag write queued"; FAIL=1; }

# second sync drains the FIFO upstream
OUT=$(./build/NINA-78 "$WORK/ninaps_server.nina" sync ada@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT")
echo "$OUT"
echo "$OUT" | grep -q "flag write drained for uid 1" || { echo "FAIL: FIFO not drained"; FAIL=1; }

OUT=$(./build/NINA-78 "$WORK/flag_check.nina" "$WORK/a.ngb" "$WORK/a.prp" ada@example.net INBOX)
echo "$OUT"
echo "$OUT" | grep -q "flag_writes=0" || { echo "FAIL: expected 0 flag writes after drain"; FAIL=1; }

kill "$SRV_PID" 2>/dev/null
sleep 0.3

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS WRITEBACK (N4): TOUT OK"
  exit 0
else
  echo "NINAPS WRITEBACK (N4): ECHEC"
  exit 1
fi
