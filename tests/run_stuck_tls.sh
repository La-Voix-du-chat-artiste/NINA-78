#!/bin/sh
# Stück TLS provider gate (S5.4): compiled worker --contracts=all talks to a
# local HTTPS OpenAI-compatible mock provider using NINA78_TLS=1 and
# NINA78_HTTP_CA; verifies Authorization/stream:false/context, result/usage,
# API-key non-leakage, untrusted-CA rejection, and non-TLS build failure
# (no plaintext fallback). Offline, loopback only.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN_TLS="./${SP_BUILD_TLS:-build/tls}/NINA-78"
BIN_PLAIN="./${SP_BUILD:-build}/NINA-78"
PORT="${STUECK_TLS_PORT:-18145}"
WORK="tmp/stuck_tls_test"
FAILS=0
SPID=""

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

cleanup() {
    if [ -n "$SPID" ]; then
        kill "$SPID" 2>/dev/null || true
        wait "$SPID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

rm -rf "$WORK"
mkdir -p "$WORK"

echo "== build TLS + default binaries"
if ! make NINA78_TLS=1 BUILD=build/tls all >"$WORK/build_tls.log" 2>&1; then
    fail "TLS build"
    tail -30 "$WORK/build_tls.log"
    exit 1
fi
if [ ! -x "$BIN_TLS" ]; then
    fail "missing $BIN_TLS"
    exit 1
fi
if [ ! -x "$BIN_PLAIN" ]; then
    if ! make -j4 >"$WORK/build_plain.log" 2>&1; then
        fail "default build"
        tail -30 "$WORK/build_plain.log"
        exit 1
    fi
fi
ok "TLS build ready ($BIN_TLS)"

echo "== self-signed test certificate + CA mismatch certificate"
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
    fail "openssl cert generation"
    cat "$WORK/openssl.log"
    exit 1
fi
sed 's/CN=localhost/CN=other.invalid/' "$WORK/openssl.cnf" > "$WORK/other.cnf"
openssl req -x509 -newkey rsa:2048 -nodes \
    -keyout "$WORK/other.key" -out "$WORK/other.pem" -days 2 \
    -config "$WORK/other.cnf" >"$WORK/openssl_other.log" 2>&1
ok "certificates generated"

cat > "$WORK/https_mock.py" <<'PY'
import base64, json, ssl, sys
from http.server import BaseHTTPRequestHandler, HTTPServer

port = int(sys.argv[1])
cert = sys.argv[2]
key = sys.argv[3]
reqlog = sys.argv[4]
ready = sys.argv[5]
patch = json.dumps({
    "summary": "TLS provider patch",
    "operations": [{"op": "update", "path": "pages/hello.html",
                    "content": "<h1>TLS Hello</h1>\n<p>From HTTPS mock provider.</p>\n"}],
})
response = json.dumps({
    "id": "tls-mock",
    "choices": [{"message": {"role": "assistant", "content": patch}}],
    "usage": {"prompt_tokens": 120, "completion_tokens": 45, "total_tokens": 165},
}).encode("utf-8")

class Handler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    def log_message(self, fmt, *args):
        pass
    def do_POST(self):
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n).decode("utf-8", "replace")
        rec = {
            "method": "POST",
            "path": self.path,
            "authorization": self.headers.get("Authorization", ""),
            "content_type": self.headers.get("Content-Type", ""),
            "body": body,
        }
        with open(reqlog, "a") as f:
            f.write(json.dumps(rec) + "\n")
        out = response
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(out)))
        self.end_headers()
        self.wfile.write(out)
    def do_GET(self):
        self.send_response(404)
        self.send_header("Content-Length", "0")
        self.end_headers()

srv = HTTPServer(("127.0.0.1", port), Handler)
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(certfile=cert, keyfile=key)
srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
open(ready, "w").write("ready\n")
srv.serve_forever()
PY

python3 "$WORK/https_mock.py" "$PORT" "$WORK/cert.pem" "$WORK/key.pem" \
    "$WORK/reqlog.jsonl" "$WORK/ready" >"$WORK/https.out" 2>"$WORK/https.err" &
SPID=$!
i=0
while [ "$i" -lt 50 ]; do
    if [ -f "$WORK/ready" ]; then break; fi
    sleep 0.1
    i=$((i + 1))
done
if [ ! -f "$WORK/ready" ]; then
    fail "HTTPS mock provider start"
    cat "$WORK/https.err"
    exit 1
fi
ok "HTTPS mock provider on 127.0.0.1:$PORT"

echo "== compile worker with TLS binary (--contracts=all)"
if ! "$BIN_TLS" compile stuck/worker.nina -o "$WORK/stueck-worker" >"$WORK/compile.out" 2>"$WORK/compile.err"; then
    fail "worker compile"
    cat "$WORK/compile.err"
    exit 1
fi
ok "worker compiled"

cp -R tests/stuck/site "$WORK/site"
mkdir -p "$WORK/site/state/jobs"
NOW=$(date +%s)
JOB_OK="job_00000000000000a1"
cat > "$WORK/site/state/jobs/$JOB_OK.req" <<EOF
{"id":"$JOB_OK","prompt":"Update the hello page through TLS provider","conversation":[],"created_at":$NOW,"author":"admin","model":"tls-model"}
EOF

echo "== HTTPS provider success (compiled worker --contracts=all)"
STUECK_DATA="$WORK/site" STUECK_WORKER_ONCE=1 \
STUECK_AI_BASE_URL="https://localhost:$PORT/v1/chat/completions" \
STUECK_AI_MODEL="tls-model" STUECK_AI_API_KEY="tls-secret-key-123" \
NINA78_HTTP_CA="$WORK/cert.pem" \
"$WORK/stueck-worker" --contracts=all >"$WORK/w_ok.out" 2>"$WORK/w_ok.err"
WRC=$?
if [ "$WRC" -eq 0 ]; then ok "worker exit 0"; else fail "worker exit $WRC ($(head -2 "$WORK/w_ok.err"))"; fi
if [ -f "$WORK/site/state/jobs/$JOB_OK.done" ] && [ -f "$WORK/site/state/jobs/$JOB_OK.res" ]; then
    ok "job done + res written"
else
    fail "job done/res missing"
fi
if [ -f "$WORK/site/state/jobs/$JOB_OK.err" ]; then
    fail "unexpected error file: $(cat "$WORK/site/state/jobs/$JOB_OK.err")"
else
    ok "no .err on success"
fi
python3 - "$WORK/site/state/jobs/$JOB_OK.res" "$WORK/site/state/jobs/$JOB_OK/req" <<'PY'
import json, sys
res = json.load(open(sys.argv[1]))
assert res["ok"] is True, res
assert res["summary"] == "TLS provider patch", res
assert res["operations"][0]["path"] == "pages/hello.html", res
meta = res["meta"]
assert meta["provider"] == "http", meta
assert meta["model"] == "tls-model", meta
assert meta["usage"]["total_tokens"] == 165, meta
blob = json.dumps(res)
assert "tls-secret-key-123" not in blob, "API key leaked into .res"
print("res-ok")
PY
if [ $? -eq 0 ]; then ok ".res shape/provider/usage and no API key"; else fail ".res validation"; fi

if [ -f "$WORK/reqlog.jsonl" ]; then
    python3 - "$WORK/reqlog.jsonl" <<'PY'
import json, sys
lines = [json.loads(x) for x in open(sys.argv[1]) if x.strip()]
assert len(lines) == 1, len(lines)
req = lines[0]
assert req["method"] == "POST" and req["path"] == "/v1/chat/completions", req
assert req["authorization"] == "Bearer tls-secret-key-123", req["authorization"]
assert req["content_type"].lower().startswith("application/json"), req["content_type"]
body = json.loads(req["body"])
assert body["model"] == "tls-model", body
assert body["stream"] is False, body.get("stream")
msgs = body["messages"]
assert isinstance(msgs, list) and len(msgs) >= 2, msgs
blob = json.dumps(msgs)
assert "<site_context>" in blob, "site context delimiter missing"
assert "Update the hello page through TLS provider" in blob, "prompt missing"
print("req-ok")
PY
    if [ $? -eq 0 ]; then ok "HTTPS request: path/Bearer/stream:false/context/prompt"; else fail "HTTPS request validation"; fi
else
    fail "HTTPS mock provider received no request"
fi

if grep -R -q "tls-secret-key-123" "$WORK/site/state" "$WORK/w_ok.out" "$WORK/w_ok.err" 2>/dev/null; then
    fail "API key leaked in state/logs"
else
    ok "API key absent from state/logs"
fi

echo "== untrusted CA rejected (no TLS downgrade)"
JOB_BADCA="job_00000000000000a2"
cat > "$WORK/site/state/jobs/$JOB_BADCA.req" <<EOF
{"id":"$JOB_BADCA","prompt":"Should fail with untrusted CA","conversation":[],"created_at":$NOW,"author":"admin","model":"tls-model"}
EOF
STUECK_DATA="$WORK/site" STUECK_WORKER_ONCE=1 \
STUECK_AI_BASE_URL="https://localhost:$PORT/v1/chat/completions" \
STUECK_AI_MODEL="tls-model" STUECK_AI_API_KEY="tls-secret-key-123" \
NINA78_HTTP_CA="$WORK/other.pem" \
"$WORK/stueck-worker" --contracts=all >"$WORK/w_badca.out" 2>"$WORK/w_badca.err"
if [ -f "$WORK/site/state/jobs/$JOB_BADCA.err" ] && [ ! -f "$WORK/site/state/jobs/$JOB_BADCA.done" ]; then
    if grep -q '"error":"provider_error"' "$WORK/site/state/jobs/$JOB_BADCA.err" && grep -q -E '"detail":"(tls|TLS)' "$WORK/site/state/jobs/$JOB_BADCA.err"; then
        ok "untrusted CA -> provider_error (tls detail), no done"
    else
        fail "untrusted CA unexpected err: $(cat "$WORK/site/state/jobs/$JOB_BADCA.err")"
    fi
else
    fail "untrusted CA did not produce .err/no .done"
fi
if [ "$(wc -l < "$WORK/reqlog.jsonl" | tr -d ' ')" = "1" ]; then
    ok "untrusted CA never reached HTTPS provider"
else
    fail "untrusted CA reached provider"
fi

echo "== non-TLS build cannot call https (no plaintext fallback)"
JOB_NOTLS="job_00000000000000a3"
cat > "$WORK/site/state/jobs/$JOB_NOTLS.req" <<EOF
{"id":"$JOB_NOTLS","prompt":"Should fail without TLS build","conversation":[],"created_at":$NOW,"author":"admin","model":"tls-model"}
EOF
STUECK_DATA="$WORK/site" STUECK_WORKER_ONCE=1 \
STUECK_AI_BASE_URL="https://localhost:$PORT/v1/chat/completions" \
STUECK_AI_MODEL="tls-model" STUECK_AI_API_KEY="tls-secret-key-123" \
NINA78_HTTP_CA="$WORK/cert.pem" \
"$BIN_PLAIN" stuck/worker.nina >"$WORK/w_notls.out" 2>"$WORK/w_notls.err"
if [ -f "$WORK/site/state/jobs/$JOB_NOTLS.err" ] && [ ! -f "$WORK/site/state/jobs/$JOB_NOTLS.done" ]; then
    if grep -q '"error":"provider_error"' "$WORK/site/state/jobs/$JOB_NOTLS.err"; then
        ok "non-TLS build -> provider_error, no done"
    else
        fail "non-TLS unexpected err: $(cat "$WORK/site/state/jobs/$JOB_NOTLS.err")"
    fi
else
    fail "non-TLS build did not fail https job"
fi
if [ "$(wc -l < "$WORK/reqlog.jsonl" | tr -d ' ')" = "1" ]; then
    ok "non-TLS build never reached HTTPS provider"
else
    fail "non-TLS build reached provider"
fi

echo
if [ "$FAILS" -eq 0 ]; then
    echo "STUCK TLS: TOUT OK"
    exit 0
else
    echo "STUCK TLS: $FAILS FAILURE(S)"
    exit 1
fi
