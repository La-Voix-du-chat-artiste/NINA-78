#!/bin/bash
# N3 — write verbs + query + UID prefix (STORE/SEARCH/EXPUNGE).
export NIMAPS_ALLOW_INSECURE=1
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

PORT=${PORT:-11563}
WORK=tmp/ninaps_n3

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

run() {
  echo "== $*"
  "$@"
}

cat examples/ninaps.DS41/store.nina examples/ninaps.DS41/mime_parse.nina examples/ninaps.DS41/fixture.nina > "$WORK/fixture.nina"
run ./build/NINA-78 "$WORK/fixture.nina" "$WORK/fixture.ngb" "$WORK/fixture.prp"

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/fixture.ngb" "$WORK/fixture.prp" 127.0.0.1 11550 999999 > /tmp/ninaps_n3_serve.log 2>&1 &
SRV_PID=$!
sleep 1.2

OUT=$(./build/NINA-78 examples/ninaps.DS41/writer_checker.nina "$PORT")
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

# APPEND / COPY / oversized literal drain / IDLE flag fan-out (pass-4 gaps)
python3 - "$PORT" << 'PYEOF'
import socket, sys, time
port = int(sys.argv[1])
fails = []
def conn():
    s = socket.create_connection(("127.0.0.1", port), timeout=8)
    s.settimeout(8)
    f = s.makefile("rb")
    greet = f.readline().decode().strip()
    return s, f, greet
def rl(f):
    return f.readline().decode().rstrip("\r\n")
def cmd(s, f, tag, line, literal=None):
    s.sendall((tag + " " + line + "\r\n").encode())
    out = []
    if literal is not None:
        while True:
            l = rl(f)
            out.append(l)
            if l.startswith("+ "):
                break
        s.sendall(literal + b"\r\n")
    while True:
        l = rl(f)
        out.append(l)
        if l.startswith(tag + " "):
            return out
    return out

s, f, greet = conn()
if "OK" not in greet: fails.append("greeting")
r = cmd(s, f, "x1", 'LOGIN "ada@example.net" "s3cret"')
if not r[-1].startswith("x1 OK"): fails.append("login")
r = cmd(s, f, "x2", "SELECT INBOX")
if not r[-1].startswith("x2 OK"): fails.append("select")
r = cmd(s, f, "x3", "CREATE GateBox")
if not r[-1].startswith("x3 OK"): fails.append("create")
r = cmd(s, f, "x4", 'APPEND GateBox (\\Seen) "17-Dec-2026 10:00:00 +0000" {5}', b"hello")
if not r[-1].startswith("x4 OK") or not any("APPENDUID" in x for x in r): fails.append("append")
r = cmd(s, f, "x5", "COPY 1 GateBox")
if not r[-1].startswith("x5 OK") or not any("COPYUID" in x for x in r): fails.append("copy")
r = cmd(s, f, "x6", "STATUS GateBox (MESSAGES UNSEEN)")
if not any("MESSAGES 2 UNSEEN 0" in x for x in r): fails.append("status gatebox")
r = cmd(s, f, "x7", "APPEND INBOX {30000000}")
if not (r[-1].startswith("x7 NO") and "LIMIT" in r[-1]): fails.append("oversize limit")
r = cmd(s, f, "x8", "NOOP")
if not r[-1].startswith("x8 OK"): fails.append("noop after oversize")

# IDLE fan-out: a second (forked) session flags a message; idling session
# must receive an untagged FETCH echo. Open/login the second connection
# before entering IDLE so the fan-out assertion does not race the second
# session's PBKDF2 login under a loaded machine.
s2, f2, g2 = conn()
r = cmd(s2, f2, "y1", 'LOGIN "ada@example.net" "s3cret"')
if not r[-1].startswith("y1 OK"): fails.append("second login")
r = cmd(s2, f2, "y2", "SELECT INBOX")
if not r[-1].startswith("y2 OK"): fails.append("second select")
s.sendall(b"x9 IDLE\r\n")
if not rl(f).startswith("+ "): fails.append("idle continuation")
r = cmd(s2, f2, "y3", "STORE 2 +FLAGS (\\Flagged)")
if not r[-1].startswith("y3 OK"): fails.append("second store")
got = None
t0 = time.time()
while time.time() - t0 < 12:
    l = rl(f)
    if l.startswith("* 2 FETCH (FLAGS") and "\\Flagged" in l:
        got = l
        break
    if l.startswith("x9 "):
        break
if got is None: fails.append("idle flag fanout")
s.sendall(b"DONE\r\n")
if not rl(f).startswith("x9 OK"): fails.append("idle done")
cmd(s, f, "x10", "LOGOUT")
cmd(s2, f2, "y4", "LOGOUT")
if fails:
    print("FAIL gate extras: " + ", ".join(fails))
    sys.exit(1)
print("PASS append/copy/oversized/idle checks")
PYEOF
[ $? -eq 0 ] || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS WRITE (N3): TOUT OK"
  exit 0
else
  echo "NINAPS WRITE (N3): ECHEC"
  exit 1
fi
