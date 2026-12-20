#!/bin/bash
# PRIVACYREQUIRED gate (CP-82 phase 0) — LOGIN/AUTHENTICATE refusés en clair
# sans TLS, LOGINDISABLED dans CAPABILITY. A/B : sans override -> refus ;
# avec NIMAPS_ALLOW_INSECURE=1 -> login OK (posture lab des autres gates).
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
unset NIMAPS_ALLOW_INSECURE NINAPS_ALLOW_INSECURE

PORT=11579
PORT_LAB=11580
WORK=tmp/ninaps_privacy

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

cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/fixture.nina > "$WORK/fixture.nina"

FAIL=0
PIDS=""
cleanup() {
  for p in $PIDS; do kill "$p" 2>/dev/null; done
}
trap cleanup EXIT

./build/NINA-78 "$WORK/fixture.nina" "$WORK/fixture.ngb" "$WORK/fixture.prp" || exit 1

nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT" "$WORK/fixture.ngb" "$WORK/fixture.prp" 127.0.0.1 11552 999999 > "$WORK/serve.log" 2>&1 &
PIDS="$PIDS $!"
NIMAPS_ALLOW_INSECURE=1 nohup ./build/NINA-78 "$WORK/ninaps_server.nina" serve "$PORT_LAB" "$WORK/fixture.ngb" "$WORK/fixture.prp" 127.0.0.1 11553 999999 > "$WORK/serve_lab.log" 2>&1 &
PIDS="$PIDS $!"
sleep 1.2

python3 - "$PORT" "$PORT_LAB" << 'PYEOF'
import socket, sys
strict, lab = int(sys.argv[1]), int(sys.argv[2])
fails = []

def conn(port):
    s = socket.create_connection(("127.0.0.1", port), timeout=8)
    s.settimeout(8)
    f = s.makefile("rb")
    return s, f, f.readline().decode().strip()

def rl(f):
    return f.readline().decode().rstrip("\r\n")

def cmd(s, f, tag, line):
    s.sendall((tag + " " + line + "\r\n").encode())
    out = []
    while True:
        l = rl(f)
        out.append(l)
        if l.startswith(tag + " "):
            return out

# --- serveur strict (pas de TLS, pas d'override) ---
s, f, greet = conn(strict)
if "OK" not in greet:
    fails.append("greeting strict")
r = cmd(s, f, "p1", "CAPABILITY")
if not any("LOGINDISABLED" in x for x in r):
    fails.append("logindisabled absent")
r = cmd(s, f, "p2", 'LOGIN "ada@example.net" "s3cret"')
if not (r[-1].startswith("p2 NO") and "PRIVACYREQUIRED" in r[-1]):
    fails.append("login non refuse")
r = cmd(s, f, "p3", "AUTHENTICATE PLAIN")
if not (r[-1].startswith("p3 NO") and "PRIVACYREQUIRED" in r[-1]):
    fails.append("authenticate non refuse")
cmd(s, f, "p4", "LOGOUT")

# --- serveur lab (override) : le login doit passer ---
s, f, greet = conn(lab)
r = cmd(s, f, "l1", 'LOGIN "ada@example.net" "s3cret"')
if not r[-1].startswith("l1 OK"):
    fails.append("lab login refuse")
r = cmd(s, f, "l2", "CAPABILITY")
if any("LOGINDISABLED" in x for x in r):
    fails.append("lab logindisabled present")
cmd(s, f, "l3", "LOGOUT")

if fails:
    print("FAIL privacy: " + ", ".join(fails))
    sys.exit(1)
print("PASS privacy: PRIVACYREQUIRED + LOGINDISABLED + lab override")
PYEOF
[ $? -eq 0 ] || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS PRIVACY (CP-82 phase 0): TOUT OK"
  exit 0
else
  echo "NINAPS PRIVACY (CP-82 phase 0): ECHEC"
  exit 1
fi
