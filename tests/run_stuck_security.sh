#!/bin/sh
# Stück M5 security gate: traversal/URL-decode/symlink, malformed/oversized
# HTTP+JSON, rate limit, CSRF/Origin, cookies/session expiry/hashing, XSS
# escaping/admin JS, snippet/Studio path escapes, safe mode, no secrets in
# responses/logs, compiled --contracts=all malformed input containment.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_security_test"
PORT="${STUECK_SECURITY_PORT:-18100}"
SPORT="${STUECK_SECURITY_SPORT:-18101}"
CPORT="${STUECK_SECURITY_CPORT:-18102}"
HASH='pbkdf2$10000$0102030405060708$eb7bbb43ec4db7917b12f6953b674bbf7659e1fca493e4487223e183390e3d1b'
PASS='stuck-test-pass'
FAILS=0
PID=""
SPID=""
CPID=""

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

cleanup() {
    for p in "$PID" "$SPID" "$CPID"; do
        if [ -n "$p" ]; then kill "$p" 2>/dev/null || true; wait "$p" 2>/dev/null || true; fi
    done
}
trap cleanup EXIT INT TERM

wait_health() {
    p="$1"; i=0
    while [ "$i" -lt 80 ]; do
        code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$p/health" 2>/dev/null || true)
        if [ "$code" = "200" ]; then return 0; fi
        sleep 0.1; i=$((i + 1))
    done
    return 1
}
expect_eq() { if [ "$2" = "$3" ]; then ok "$1"; else fail "$1 (got '$2', want '$3')"; fi; }
expect_contains() { if grep -q -- "$3" "$2"; then ok "$1"; else fail "$1 (missing '$3' in $2)"; fi; }
expect_not_contains() { if grep -q -- "$3" "$2"; then fail "$1 (unexpected '$3' in $2)"; else ok "$1"; fi; }
request() {
    rm -f "$WORK/body" "$WORK/head"
    code=$(curl -sS -D "$WORK/head" -o "$WORK/body" -w '%{http_code}' "$@" 2>"$WORK/curl.err" || true)
    CODE="$code"
}
json_get() {
    python3 - "$1" "$2" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1])); v = d
    for k in sys.argv[2].split('.'):
        if k == '': continue
        v = v[int(k)] if isinstance(v, list) else v[k]
    print(v)
except Exception:
    print('')
PY
}
not200() { python3 -c 'import sys; c=sys.argv[1]; print("not200" if c not in ("200","301","302","303") else "leak")' "$1"; }
raw_http() {
    # raw_http <port> <payload-python-bytes-expr>
    python3 - "$1" "$2" <<'PY'
import socket, sys, time
port = int(sys.argv[1])
expr = sys.argv[2]
payload = eval(expr, {"__builtins__": {}})
s = socket.create_connection(("127.0.0.1", port), timeout=3)
s.sendall(payload)
try:
    out = b""
    while b"\r\n\r\n" not in out:
        x = s.recv(4096)
        if not x: break
        out += x
    print(out.split(b"\r\n", 1)[0].decode("latin1"))
except Exception as e:
    print("ERR:" + str(e))
s.close()
PY
}

rm -rf "$WORK"
mkdir -p "$WORK"
cp -R tests/stuck/site "$WORK/site"
printf 'OUTSIDE-SECRET-MARKER\n' > "$WORK/outside.txt"
ln -s "$WORK/outside.txt" "$WORK/site/assets/evil-link.txt"

echo "== start security server (rate_max=3)"
STUECK_DATA="$WORK/site" STUECK_PORT="$PORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=3 STUECK_STUDIO_DAILY_JOBS=50 \
"$BIN" stuck/server.nina >"$WORK/server.out" 2>"$WORK/server.err" &
PID=$!
if ! wait_health "$PORT"; then echo "FAIL: start"; cat "$WORK/server.err"; exit 1; fi
ok "server up on :$PORT"

echo "== path traversal / URL-decode / symlink escape"
for p in "/assets/../config.json" "/assets/..%2fconfig.json" "/assets/%2e%2e/config.json" \
         "/assets/%2e%2e%2f%2e%2e%2fconfig.json" "/assets/..%5cconfig.json" \
         "/assets/%00style.css" "/assets/evil-link.txt"; do
    request --path-as-is "http://127.0.0.1:$PORT$p"
    expect_eq "asset traversal blocked $p" "$CODE" "404"
    expect_not_contains "asset traversal no outside secret $p" "$WORK/body" 'OUTSIDE-SECRET-MARKER'
done
request "http://127.0.0.1:$PORT/assets/style.css"
expect_eq "legit asset still 200" "$CODE" "200"
request --path-as-is "http://127.0.0.1:$PORT/config.json"
expect_eq "root config not served" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/snapshots/anything"
expect_eq "snapshots path not served" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/state/audit.log"
expect_eq "state path not served" "$CODE" "404"
# URL-encoded slug/traversal on public page route
request --path-as-is "http://127.0.0.1:$PORT/%2e%2e%2fconfig.json"
expect_eq "encoded public path 404" "$CODE" "404"

echo "== malformed / oversized HTTP and JSON (server must survive)"
R=$(raw_http "$PORT" 'b"BADLINE\r\n\r\n"')
if echo "$R" | grep -q 'HTTP/1.1 400'; then ok "malformed request 400"; else fail "malformed request: $R"; fi
R=$(raw_http "$PORT" 'b"GET / HTTP/1.1\r\nX-Big: " + b"a"*20000 + b"\r\n\r\n"')
if echo "$R" | grep -q 'HTTP/1.1 431'; then ok "oversized headers 431"; else fail "oversized headers: $R"; fi
R=$(raw_http "$PORT" 'b"POST /admin/login HTTP/1.1\r\nHost: x\r\nContent-Length: 70000\r\n\r\n"')
if echo "$R" | grep -q 'HTTP/1.1 413'; then ok "oversized body 413"; else fail "oversized body: $R"; fi
R=$(raw_http "$PORT" 'b"POST / HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n"')
if echo "$R" | grep -q 'HTTP/1.1 501'; then ok "chunked unsupported 501"; else fail "chunked: $R"; fi
R=$(raw_http "$PORT" 'b"POST / HTTP/1.1\r\nHost: x\r\nExpect: 100-continue\r\nContent-Length: 0\r\n\r\n"')
if echo "$R" | grep -q 'HTTP/1.1 417'; then ok "expect 417"; else fail "expect: $R"; fi
request "http://127.0.0.1:$PORT/health"
expect_eq "alive after malformed HTTP" "$CODE" "200"
# Keep-alive browser burst regression: one connection must not accumulate
# SP_ACTOR_STEP_BUDGET; server closes after each response (cap=1) and lives.
KEEP=$(python3 - "$PORT" <<'PY'
import socket, sys
port = int(sys.argv[1])
s = socket.create_connection(("127.0.0.1", port), timeout=3)
s.sendall(b"GET /health HTTP/1.1\r\nHost: x\r\nConnection: keep-alive\r\n\r\n")
out = b""
try:
    while True:
        x = s.recv(4096)
        if not x:
            break
        out += x
        if b"\r\n\r\n" in out:
            break
except Exception:
    pass
s.close()
hdrs = out.split(b"\r\n\r\n", 1)[0]
print("ok" if b" 200 " in hdrs.split(b"\r\n", 1)[0] and b"Connection: close" in hdrs else "bad")
PY
)
expect_eq "keep-alive request gets 200 + Connection: close" "$KEEP" "ok"
request "http://127.0.0.1:$PORT/health"
expect_eq "alive after keep-alive burst" "$CODE" "200"

echo "== auth/session/cookies/CSRF/Origin/XSS/secrets"
request -c "$WORK/cookies.txt" -H 'Content-Type: application/json' \
    -d "{\"user\":\"admin\",\"password\":\"$PASS\"}" "http://127.0.0.1:$PORT/admin/login"
expect_eq "login 200" "$CODE" "200"
TOKEN=$(awk '$6=="stueck_session" {print $7}' "$WORK/cookies.txt" | tail -1)
CSRF=$(json_get "$WORK/body" csrf)
expect_contains "cookie HttpOnly" "$WORK/head" 'HttpOnly'
expect_contains "cookie SameSite=Lax" "$WORK/head" 'SameSite=Lax'
expect_contains "cookie Path=/admin" "$WORK/head" 'Path=/admin'
# Wide CSS snippet save (8 KiB) must stay inside the 100k actor step budget.
python3 - "$WORK/big_snippet.json" <<'PY'
import json, sys
css = "/* large snippet */\n" + "".join(".c%03d { color: #%03x; margin: %dpx; }\n" % (i, i % 4096, i % 24) for i in range(220))
doc = {"slug":"big-css","title":"Large CSS","description":"actor budget regression","kind":"css","placement":"head","priority":10,"active":True,"conditions":{},"code":css}
json.dump(doc, open(sys.argv[1], "w"))
PY
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/big_snippet.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "large 8KiB css snippet save 200" "$CODE" "200"
expect_contains "large css snippet saved ok" "$WORK/body" '"ok":true'
if [ ${#TOKEN} -eq 64 ]; then ok "session token 64 hex chars"; else fail "session token length ${#TOKEN}"; fi
# session file hashed, no raw token on disk
SHASH=$(printf '%s' "$TOKEN" | shasum -a 256 | awk '{print $1}')
if [ -f "$WORK/site/state/sessions/$SHASH.json" ]; then ok "session stored hashed"; else fail "session hash file missing"; fi
if grep -R -q "$TOKEN" "$WORK/site/state" 2>/dev/null; then fail "raw session token stored on disk"; else ok "raw session token not stored"; fi
# second login -> distinct token (no fixation)
request -c "$WORK/cookies2.txt" -H 'Content-Type: application/json' \
    -d "{\"user\":\"admin\",\"password\":\"$PASS\"}" "http://127.0.0.1:$PORT/admin/login"
TOKEN2=$(awk '$6=="stueck_session" {print $7}' "$WORK/cookies2.txt" | tail -1)
if [ -n "$TOKEN2" ] && [ "$TOKEN2" != "$TOKEN" ]; then ok "second login distinct token"; else fail "session fixation token reuse"; fi
# expire second session by editing stored expires -> 401 and file removed
H2=$(printf '%s' "$TOKEN2" | shasum -a 256 | awk '{print $1}')
python3 - "$WORK/site/state/sessions/$H2.json" <<'PY'
import json, sys
p = sys.argv[1]; d = json.load(open(p)); d["expires"] = 1; json.dump(d, open(p, "w"))
PY
request -b "$WORK/cookies2.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "expired session 401" "$CODE" "401"
if [ -f "$WORK/site/state/sessions/$H2.json" ]; then fail "expired session file not cleaned"; else ok "expired session file removed"; fi
# main session still valid
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "main session still valid" "$CODE" "200"
# CSRF/Origin on mutations
request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{}' \
    "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "mutation without CSRF 403" "$CODE" "403"
expect_contains "CSRF error" "$WORK/body" 'csrf_invalid'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Origin: https://evil.example' \
    -H 'Content-Type: application/json' -d '{}' "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "mutation bad Origin 403" "$CODE" "403"
expect_contains "Origin error" "$WORK/body" 'bad_origin'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "valid CSRF/Origin reaches validation 400" "$CODE" "400"
# Studio/snippet traversal and nina rejection
request --path-as-is -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/..%2f..%2fconfig.json"
expect_eq "snippet traversal get not 200" "$(not200 "$CODE")" "not200"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X DELETE \
    "http://127.0.0.1:$PORT/admin/api/snippets/..%2fconfig.json"
expect_eq "snippet traversal delete 400" "$CODE" "400"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"operations":[{"op":"update","path":"../config.json","content":"{}"},{"op":"update","path":"state/sessions/x.json","content":"{}"},{"op":"update","path":"snippets/evil.nina","content":"x"}]}' \
    "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "studio malicious apply 400" "$CODE" "400"
expect_contains "studio traversal rejected" "$WORK/body" 'bad_path'
expect_contains "studio state rejected" "$WORK/body" 'path_not_allowed'
expect_contains "studio nina rejected" "$WORK/body" 'nina_snippet_rejected'
# XSS: draft title escaped in preview; admin JS never uses innerHTML
cat > "$WORK/p_xss_draft.json" <<'JSON'
{"title":"<script>alert(1)</script>","content":"<p>safe body</p>","description":"<img src=x onerror=alert(2)>","template":"default"}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_xss_draft.json" "http://127.0.0.1:$PORT/admin/api/pages/about/draft"
expect_eq "xss draft save 200" "$CODE" "200"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"slug":"about"}' "http://127.0.0.1:$PORT/admin/api/preview"
expect_eq "xss preview token 200" "$CODE" "200"
XURL=$(json_get "$WORK/body" url)
request "http://127.0.0.1:$PORT$XURL"
expect_eq "xss preview fetch 200" "$CODE" "200"
expect_not_contains "draft title not raw script" "$WORK/body" '<script>alert(1)</script>'
expect_contains "draft title escaped" "$WORK/body" '&lt;script&gt;alert(1)&lt;/script&gt;'
expect_not_contains "draft description not raw onerror" "$WORK/body" '<img src=x onerror=alert(2)>'
if grep -q 'innerHTML' stuck/admin/admin.js stuck/admin/studio.js; then fail "admin JS uses innerHTML"; else ok "admin JS avoids innerHTML"; fi
expect_not_contains "admin JS avoids eval" stuck/admin/studio.js 'eval('
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/studio"
expect_eq "studio shell 200" "$CODE" "200"
expect_contains "admin CSP present" "$WORK/head" 'Content-Security-Policy:'
expect_contains "admin nosniff" "$WORK/head" 'X-Content-Type-Options: nosniff'
expect_contains "admin frame deny" "$WORK/head" 'X-Frame-Options: DENY'
# secrets: no password/hash in responses or logs/state
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_not_contains "session response no password" "$WORK/body" "$PASS"
expect_not_contains "session response no hash" "$WORK/body" "$HASH"
if grep -R -q "$PASS" "$WORK/site/state" 2>/dev/null; then fail "password leaked in state logs"; else ok "no password in state logs"; fi
if grep -R -q "$HASH" "$WORK/site/state" 2>/dev/null; then fail "password hash leaked in state logs"; else ok "no password hash in state logs"; fi
if grep -R -q "$PASS" "$WORK/server.out" "$WORK/server.err" 2>/dev/null; then fail "password in server stdio"; else ok "no password in server stdio"; fi
# invalid JSON responses generic
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d 'not-json' "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "invalid JSON 400" "$CODE" "400"
expect_not_contains "invalid JSON response no stack/secret" "$WORK/body" "$HASH"

echo "== auth brute force / rate limit (3 failures -> 429)"
# clearing earlier successful login rate already reset; do 3 bad then 4th (even correct) must 429
i=1
while [ "$i" -le 3 ]; do
    request -H 'Content-Type: application/json' -d '{"user":"admin","password":"wrong"}' \
        "http://127.0.0.1:$PORT/admin/login"
    expect_eq "bad login $i -> 401" "$CODE" "401"
    i=$((i + 1))
done
request -H 'Content-Type: application/json' -d "{\"user\":\"admin\",\"password\":\"$PASS\"}" \
    "http://127.0.0.1:$PORT/admin/login"
expect_eq "4th login rate limited 429" "$CODE" "429"
RATE_HASH=$(printf '%s' "rate:127.0.0.1" | shasum -a 256 | awk '{print $1}')
if [ -f "$WORK/site/state/rate/$RATE_HASH.json" ]; then ok "rate counter stored hashed key"; else fail "rate counter missing"; fi
if grep -R -q '127.0.0.1' "$WORK/site/state/rate" 2>/dev/null; then fail "raw IP stored in rate files"; else ok "raw IP not stored in rate files"; fi
# rate-limited login did not crash server
request "http://127.0.0.1:$PORT/health"
expect_eq "alive after rate limit" "$CODE" "200"

echo "== cookie Secure + env safe mode (separate server)"
cp -R tests/stuck/site "$WORK/site_safe"
STUECK_DATA="$WORK/site_safe" STUECK_PORT="$SPORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
STUECK_COOKIE_SECURE=1 STUECK_SAFE_MODE=1 \
"$BIN" stuck/server.nina >"$WORK/safe.out" 2>"$WORK/safe.err" &
SPID=$!
if wait_health "$SPORT"; then ok "secure/safe server up"; else fail "secure/safe server start"; fi
request -c "$WORK/scookies.txt" -H 'Content-Type: application/json' \
    -d "{\"user\":\"admin\",\"password\":\"$PASS\"}" "http://127.0.0.1:$SPORT/admin/login"
expect_eq "secure login 200" "$CODE" "200"
expect_contains "cookie Secure flag" "$WORK/head" 'Secure'
expect_contains "cookie HttpOnly flag" "$WORK/head" 'HttpOnly'
request "http://127.0.0.1:$SPORT/hello"
expect_eq "safe mode public 200" "$CODE" "200"
expect_not_contains "safe mode disables snippets" "$WORK/body" 'data-stueck-snippet'
request -b "$WORK/scookies.txt" "http://127.0.0.1:$SPORT/admin/api/session"
expect_eq "safe mode admin session 200" "$CODE" "200"
expect_eq "safe mode session flag true" "$(json_get "$WORK/body" safe_mode)" "True"
kill "$SPID" 2>/dev/null; wait "$SPID" 2>/dev/null; SPID=""
if [ -s "$WORK/safe.err" ]; then fail "safe server stderr non empty"; else ok "safe server stderr empty"; fi

echo "== compiled server --contracts=all malformed-input containment"
cp -R tests/stuck/site "$WORK/site_bin"
"$BIN" compile stuck/server.nina -o "$WORK/stueck_security_bin" >"$WORK/ccompile.out" 2>"$WORK/ccompile.err"
if [ ! -x "$WORK/stueck_security_bin" ]; then
    fail "compiled security server missing"
else
    STUECK_DATA="$WORK/site_bin" STUECK_PORT="$CPORT" STUECK_ADMIN_USER=admin \
    STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
    "$WORK/stueck_security_bin" --contracts=all >"$WORK/cserver.out" 2>"$WORK/cserver.err" &
    CPID=$!
    if wait_health "$CPORT"; then ok "compiled --contracts=all up"; else fail "compiled server start"; fi
    R=$(raw_http "$CPORT" 'b"BADLINE\r\n\r\n"')
    if echo "$R" | grep -q 'HTTP/1.1 400'; then ok "compiled malformed 400"; else fail "compiled malformed: $R"; fi
    R=$(raw_http "$CPORT" 'b"GET / HTTP/1.1\r\nX-Big: " + b"a"*20000 + b"\r\n\r\n"')
    if echo "$R" | grep -q 'HTTP/1.1 431'; then ok "compiled oversized headers 431"; else fail "compiled oversized: $R"; fi
    request --path-as-is "http://127.0.0.1:$CPORT/assets/..%2f..%2fconfig.json"
    expect_eq "compiled traversal 404" "$CODE" "404"
    request -H 'Content-Type: application/json' -d 'not-json' "http://127.0.0.1:$CPORT/admin/login"
    expect_eq "compiled malformed JSON login 401/400" "$(python3 -c 'import sys; print("ok" if sys.argv[1] in ("400","401") else "bad")' "$CODE")" "ok"
    request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{}' "http://127.0.0.1:$CPORT/admin/api/studio/jobs"
    expect_eq "compiled studio unauth 401" "$CODE" "401"
    request "http://127.0.0.1:$CPORT/health"
    expect_eq "compiled alive after malformed inputs" "$CODE" "200"
    kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=""
    if [ -s "$WORK/cserver.err" ]; then fail "compiled server stderr non empty: $(head -1 "$WORK/cserver.err")"; else ok "compiled server stderr empty"; fi
fi

if [ -s "$WORK/server.err" ]; then fail "main server stderr non empty: $(head -1 "$WORK/server.err")"; else ok "main server stderr empty"; fi

echo
if [ "$FAILS" -eq 0 ]; then
    echo "STUCK SECURITY: TOUT OK"
    exit 0
else
    echo "STUCK SECURITY: $FAILS FAILURE(S)"
    exit 1
fi
