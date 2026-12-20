#!/bin/bash
# CP-82 — TLS gate : build optionnel NINA78_TLS=1, handshake reel
# (OpenSSL), STARTTLS IMAP/SMTP, refus avant TLS puis login apres upgrade,
# TLS client (CA valide / CA refusee) et fetcher upstream STARTTLS + TLS
# implicite.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

IMAP_PORT=${TLS_IMAP_PORT:-11691}
SMTP_PORT=${TLS_SMTP_PORT:-11692}
UP_PORT=${TLS_UP_PORT:-11693}
UP_TLS_PORT=${TLS_UP_TLS_PORT:-11694}
IMAP_TLS_PORT=${TLS_IMAP_TLS_PORT:-11695}
SMTP_TLS_PORT=${TLS_SMTP_TLS_PORT:-11696}
WORK=tmp/ninaps_tls
BIN=build/tls/NINA-78

unset NIMAPS_ALLOW_INSECURE NINAPS_ALLOW_INSECURE
unset TLS_CERT_FILE TLS_KEY_FILE
unset NINAPS_UPSTREAM_TLS NINAPS_UPSTREAM_CA_FILE

rm -rf "$WORK"
mkdir -p "$WORK"

echo "== build TLS binary (NINA78_TLS=1)"
if ! make NINA78_TLS=1 BUILD=build/tls all >"$WORK/build.log" 2>&1; then
  echo "FAIL build TLS"
  tail -40 "$WORK/build.log"
  exit 1
fi
[ -x "$BIN" ] || { echo "FAIL missing $BIN"; exit 1; }

echo "== generate self-signed test certificate"
cat > "$WORK/openssl.cnf" <<'EOF'
[req]
distinguished_name=dn
x509_extensions=v3
prompt=no
[dn]
CN=localhost
[v3]
subjectAltName=DNS:localhost,IP:127.0.0.1
EOF
if ! openssl req -x509 -newkey rsa:2048 -nodes \
     -keyout "$WORK/key.pem" -out "$WORK/cert.pem" -days 2 \
     -config "$WORK/openssl.cnf" >"$WORK/openssl.log" 2>&1; then
  echo "FAIL openssl cert generation"
  cat "$WORK/openssl.log"
  exit 1
fi
# Second CA for the negative client check.
sed 's/CN=localhost/CN=other.invalid/' "$WORK/openssl.cnf" > "$WORK/other.cnf"
openssl req -x509 -newkey rsa:2048 -nodes \
  -keyout "$WORK/other.key" -out "$WORK/other.pem" -days 2 \
  -config "$WORK/other.cnf" >"$WORK/openssl_other.log" 2>&1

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

cat examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/fake_upstream.nina > "$WORK/fake_upstream.nina"

cat examples/ninaps.DS41/store.nina \
    examples/ninaps.DS41/mime_parse.nina \
    examples/ninaps.DS41/imap_parser.nina \
    examples/ninaps.DS41/imap_respond.nina \
    examples/ninaps.DS41/imap_client.nina > "$WORK/client.nina"
cat >> "$WORK/client.nina" <<'NIA'
c = ImapClient.new("127.0.0.1", args()[0].to_i)
if !c.connect()
  puts("FAIL connect")
  exit(1)
end
ok = c.starttls(args()[1])
if args()[2] == "ok"
  if !ok
    puts("FAIL starttls: " + tls_last_error())
    exit(1)
  end
  if !c.login("ada@example.net", "s3cret")
    puts("FAIL login after starttls")
    exit(1)
  end
  puts("PASS client starttls")
  c.logout()
else
  if ok
    puts("FAIL starttls accepted untrusted CA")
    exit(1)
  end
  puts("PASS client rejected untrusted CA")
end
NIA

PIDS=""
cleanup() {
  for p in $PIDS; do kill "$p" 2>/dev/null; done
}
trap cleanup EXIT

FAIL=0

"$BIN" "$WORK/fixture.nina" "$WORK/a.ngb" "$WORK/a.prp" > "$WORK/fixture.log" 2>&1 || {
  echo "FAIL fixture seed"; cat "$WORK/fixture.log"; exit 1
}

# fake upstream #1 : STARTTLS
TLS_CERT_FILE="$WORK/cert.pem" TLS_KEY_FILE="$WORK/key.pem" \
  nohup "$BIN" "$WORK/fake_upstream.nina" "$UP_PORT" 1727702401 2 \
  > "$WORK/fake_upstream.log" 2>&1 &
PIDS="$PIDS $!"
# fake upstream #2 : TLS implicite
TLS_CERT_FILE="$WORK/cert.pem" TLS_KEY_FILE="$WORK/key.pem" FAKE_UPSTREAM_IMPLICIT_TLS=1 \
  nohup "$BIN" "$WORK/fake_upstream.nina" "$UP_TLS_PORT" 1727702402 2 \
  > "$WORK/fake_upstream_tls.log" 2>&1 &
PIDS="$PIDS $!"

# serveur strict (pas de NIMAPS_ALLOW_INSECURE) avec cert configure
TLS_CERT_FILE="$WORK/cert.pem" TLS_KEY_FILE="$WORK/key.pem" \
  nohup "$BIN" "$WORK/ninaps_server.nina" serve "$IMAP_PORT" "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT" 999999 "$SMTP_PORT" "$IMAP_TLS_PORT" "$SMTP_TLS_PORT" \
  > "$WORK/serve.log" 2>&1 &
SRV_PID=$!
PIDS="$PIDS $SRV_PID"
sleep 1.2

if ! kill -0 "$SRV_PID" 2>/dev/null; then
  echo "FAIL serve exited"
  cat "$WORK/serve.log"
  exit 1
fi

# Ajoute bob apres le demarrage pour que la boucle serve (scan unique)
# ne lance pas de fetcher concurrent avec le test CLI de sync.
export NIMAPS_SECRET_KEY=000102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f
"$BIN" "$WORK/ninaps_server.nina" mailbox add bob@example.net s3cret "$WORK/a.ngb" "$WORK/a.prp" s3cret > "$WORK/mailbox.log" 2>&1 || {
  echo "FAIL mailbox add"; cat "$WORK/mailbox.log"; exit 1
}

echo "== IMAP STARTTLS + SMTP STARTTLS (Python ssl client)"
python3 - "$IMAP_PORT" "$SMTP_PORT" "$IMAP_TLS_PORT" "$SMTP_TLS_PORT" "$WORK/cert.pem" <<'PYEOF'
import socket, ssl, sys
imap_port, smtp_port = int(sys.argv[1]), int(sys.argv[2])
imap_tls_port, smtp_tls_port = int(sys.argv[3]), int(sys.argv[4])
cert = sys.argv[5]
fails = []
ctx = ssl.create_default_context(cafile=cert)

def conn(port):
    s = socket.create_connection(("127.0.0.1", port), timeout=8)
    s.settimeout(8)
    f = s.makefile("rb")
    return s, f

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

# --- IMAP strict ---
s, f = conn(imap_port)
greet = rl(f)
if "STARTTLS" not in greet or "LOGINDISABLED" not in greet:
    fails.append("imap greeting capability: " + greet)
r = cmd(s, f, "t1", "CAPABILITY")
if not any("STARTTLS" in x and "LOGINDISABLED" in x for x in r):
    fails.append("imap capability pre-tls")
r = cmd(s, f, "t2", 'LOGIN "ada@example.net" "s3cret"')
if not (r[-1].startswith("t2 NO") and "PRIVACYREQUIRED" in r[-1]):
    fails.append("imap login not refused pre-tls: " + r[-1])
r = cmd(s, f, "t3", "STARTTLS")
if not r[-1].startswith("t3 OK"):
    fails.append("imap starttls: " + r[-1])
ss = ctx.wrap_socket(s, server_hostname="localhost")
f = ss.makefile("rb")
version = ss.version()
if version not in ("TLSv1.2", "TLSv1.3"):
    fails.append("imap tls version: " + str(version))
r = cmd(ss, f, "t4", "CAPABILITY")
if any("STARTTLS" in x or "LOGINDISABLED" in x for x in r):
    fails.append("imap capability post-tls: " + str(r))
r = cmd(ss, f, "t5", "STARTTLS")
if not r[-1].startswith("t5 BAD"):
    fails.append("imap nested starttls: " + r[-1])
r = cmd(ss, f, "t6", 'LOGIN "ada@example.net" "s3cret"')
if not r[-1].startswith("t6 OK"):
    fails.append("imap login post-tls: " + r[-1])
r = cmd(ss, f, "t7", "SELECT INBOX")
if not any("12 EXISTS" in x for x in r):
    fails.append("imap select post-tls")

# --- SMTP STARTTLS ---
s, f = conn(smtp_port)
if not rl(f).startswith("220 "):
    fails.append("smtp greeting")
s.sendall(b"EHLO tester.example\r\n")
lines = []
while True:
    l = rl(f)
    lines.append(l)
    if l.startswith("250 "):
        break
if not any("STARTTLS" in x for x in lines):
    fails.append("smtp ehlo lacks STARTTLS: " + str(lines))
s.sendall(b"STARTTLS\r\n")
if not rl(f).startswith("220 "):
    fails.append("smtp starttls reply")
ss = ctx.wrap_socket(s, server_hostname="localhost")
f = ss.makefile("rb")
ss.sendall(b"EHLO tester.example\r\n")
lines = []
while True:
    l = rl(f)
    lines.append(l)
    if l.startswith("250 "):
        break
if any("STARTTLS" in x for x in lines):
    fails.append("smtp post-tls EHLO advertises STARTTLS")
ss.sendall(b"STARTTLS\r\n")
if not rl(f).startswith("503 "):
    fails.append("smtp nested starttls")
ss.sendall(b"MAIL FROM:<ada@example.net>\r\n")
if not rl(f).startswith("250"):
    fails.append("smtp mail post-tls")
ss.sendall(b"RCPT TO:<ada@example.net>\r\n")
if not rl(f).startswith("250"):
    fails.append("smtp rcpt post-tls")
ss.sendall(b"DATA\r\n")
if not rl(f).startswith("354"):
    fails.append("smtp data post-tls")
ss.sendall(b"Subject: TLS mail\r\n\r\nHello over TLS.\r\n.\r\n")
if not rl(f).startswith("250"):
    fails.append("smtp commit post-tls")
ss.sendall(b"QUIT\r\n")
if not rl(f).startswith("221"):
    fails.append("smtp quit post-tls")

# Verify SMTP over TLS was persisted: select over IMAP TLS sees 13.
s2, f2 = conn(imap_port)
rl(f2)
cmd(s2, f2, "v1", "STARTTLS")
ss2 = ctx.wrap_socket(s2, server_hostname="localhost")
f2 = ss2.makefile("rb")
cmd(ss2, f2, "v2", 'LOGIN "ada@example.net" "s3cret"')
r = cmd(ss2, f2, "v3", "SELECT INBOX")
if not any("13 EXISTS" in x for x in r):
    fails.append("smtp tls message not persisted: " + str(r))
cmd(ss2, f2, "v4", "LOGOUT")

# --- IMAP implicit TLS listener ---
s3 = socket.create_connection(("127.0.0.1", imap_tls_port), timeout=8)
s3.settimeout(8)
ss3 = ctx.wrap_socket(s3, server_hostname="localhost")
f3 = ss3.makefile("rb")
g3 = rl(f3)
if not g3.startswith("* OK") or "STARTTLS" in g3 or "LOGINDISABLED" in g3:
    fails.append("imap implicit greeting: " + g3)
r = cmd(ss3, f3, "i1", 'LOGIN "ada@example.net" "s3cret"')
if not r[-1].startswith("i1 OK"):
    fails.append("imap implicit login: " + r[-1])
r = cmd(ss3, f3, "i2", "SELECT INBOX")
if not any("13 EXISTS" in x for x in r):
    fails.append("imap implicit select: " + str(r))
cmd(ss3, f3, "i3", "LOGOUT")

# --- SMTP implicit TLS listener ---
s4 = socket.create_connection(("127.0.0.1", smtp_tls_port), timeout=8)
s4.settimeout(8)
ss4 = ctx.wrap_socket(s4, server_hostname="localhost")
f4 = ss4.makefile("rb")
if not rl(f4).startswith("220 "):
    fails.append("smtp implicit greeting")
ss4.sendall(b"EHLO tester.example\r\n")
lines = []
while True:
    l = rl(f4)
    lines.append(l)
    if l.startswith("250 "):
        break
if any("STARTTLS" in x for x in lines):
    fails.append("smtp implicit EHLO advertises STARTTLS: " + str(lines))
ss4.sendall(b"QUIT\r\n")
if not rl(f4).startswith("221"):
    fails.append("smtp implicit quit")

if fails:
    print("FAIL tls python: " + ", ".join(fails))
    sys.exit(1)
print("PASS tls python: IMAP/SMTP STARTTLS + implicit TLS listeners")
PYEOF
[ $? -eq 0 ] || FAIL=1

echo "== Nina TLS client (good CA, then untrusted CA)"
OUT=$("$BIN" "$WORK/client.nina" "$IMAP_PORT" "$WORK/cert.pem" ok 2>&1)
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1
OUT=$("$BIN" "$WORK/client.nina" "$IMAP_PORT" "$WORK/other.pem" bad 2>&1)
echo "$OUT"
echo "$OUT" | grep -q "^PASS" || FAIL=1

echo "== fetcher upstream: STARTTLS then implicit TLS"
OUT=$(NINAPS_UPSTREAM_TLS=starttls NINAPS_UPSTREAM_CA_FILE="$WORK/cert.pem" \
  "$BIN" "$WORK/ninaps_server.nina" sync bob@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_PORT" 2>&1)
echo "$OUT"
echo "$OUT" | grep -q "2 messages fetched" || FAIL=1
OUT=$(NINAPS_UPSTREAM_TLS=tls NINAPS_UPSTREAM_CA_FILE="$WORK/cert.pem" \
  "$BIN" "$WORK/ninaps_server.nina" sync bob@example.net "$WORK/a.ngb" "$WORK/a.prp" 127.0.0.1 "$UP_TLS_PORT" 2>&1)
echo "$OUT"
echo "$OUT" | grep -q "resetting INBOX" || FAIL=1
echo "$OUT" | grep -q "2 messages fetched" || FAIL=1

if [ "$FAIL" -eq 0 ]; then
  echo "NINAPS TLS (CP-82): TOUT OK"
  exit 0
else
  echo "NINAPS TLS (CP-82): ECHEC"
  exit 1
fi
