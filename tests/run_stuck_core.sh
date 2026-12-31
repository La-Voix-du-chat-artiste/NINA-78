#!/bin/sh
# Stück Core M2 gate: server, pages/store/templates/SEO, auth/session/
# CSRF/rate-limit, admin drafts/publish/rollback/preview, malformed
# requests, compiled --contracts=all smoke.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_test"
PORT="${STUECK_TEST_PORT:-18081}"
CPORT="${STUECK_TEST_CPORT:-18082}"
HASH='pbkdf2$10000$0102030405060708$eb7bbb43ec4db7917b12f6953b674bbf7659e1fca493e4487223e183390e3d1b'
FAILS=0
PID=""
CPID=""
READER_PID=""

fail() {
    echo "FAIL: $*"
    FAILS=$((FAILS + 1))
}

ok() {
    echo "OK   $*"
}

cleanup() {
    if [ -n "$READER_PID" ]; then
        kill "$READER_PID" 2>/dev/null || true
    fi
    if [ -n "$PID" ]; then
        kill "$PID" 2>/dev/null || true
        wait "$PID" 2>/dev/null || true
    fi
    if [ -n "$CPID" ]; then
        kill "$CPID" 2>/dev/null || true
        wait "$CPID" 2>/dev/null || true
    fi
}
trap cleanup EXIT INT TERM

wait_health() {
    p="$1"
    i=0
    while [ "$i" -lt 80 ]; do
        code=$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:$p/health" 2>/dev/null || true)
        if [ "$code" = "200" ]; then
            return 0
        fi
        sleep 0.1
        i=$((i + 1))
    done
    return 1
}

expect_eq() {
    desc="$1"; got="$2"; want="$3"
    if [ "$got" = "$want" ]; then
        ok "$desc"
    else
        fail "$desc (got '$got', want '$want')"
    fi
}

expect_contains() {
    desc="$1"; file="$2"; needle="$3"
    if grep -q -- "$needle" "$file"; then
        ok "$desc"
    else
        fail "$desc (missing '$needle' in $file)"
    fi
}

request() {
    # request <curl args...> ; sets CODE, writes body to $WORK/body, headers to $WORK/head
    rm -f "$WORK/body" "$WORK/head"
    code=$(curl -sS -D "$WORK/head" -o "$WORK/body" -w '%{http_code}' "$@" 2>"$WORK/curl.err" || true)
    CODE="$code"
}

json_get() {
    python3 - "$1" "$2" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1]))
    v = d
    for k in sys.argv[2].split('.'):
        if k == '':
            continue
        if isinstance(v, list):
            v = v[int(k)]
        else:
            v = v[k]
    print(v)
except Exception:
    print('')
PY
}

rm -rf "$WORK"
mkdir -p "$WORK"
cp -R tests/stuck/site "$WORK/site"

echo "== str_css_balanced / str_js_balanced builtins"
cat > "$WORK/balance_probe.nina" <<'NINA'
p(str_css_balanced("a { color: red; }"))
p(str_css_balanced("a { /* } */ color: \"}\"; }"))
p(str_css_balanced("a { } }"))
p(str_css_balanced("a { /* x"))
p(str_js_balanced("function f(){ return [1,2]; }"))
p(str_js_balanced("// }\nlet s = \"{\"; ({})"))
p(str_js_balanced("function f( {"))
p(str_js_balanced("/* ) x"))
NINA
"$BIN" "$WORK/balance_probe.nina" > "$WORK/balance.out" 2> "$WORK/balance.err"
if [ $? -eq 0 ] && printf 'true\ntrue\nfalse\nfalse\ntrue\ntrue\nfalse\nfalse\n' | cmp -s - "$WORK/balance.out"; then ok "str_*_balanced builtins"; else fail "str_*_balanced builtins"; cat "$WORK/balance.out" "$WORK/balance.err"; fi

echo "== start Stück Core server"
STUECK_DATA="$WORK/site" STUECK_PORT="$PORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=5 \
"$BIN" stuck/server.nina >"$WORK/server.out" 2>"$WORK/server.err" &
PID=$!
if ! wait_health "$PORT"; then
    echo "FAIL: server did not start"
    cat "$WORK/server.err"
    exit 1
fi
ok "server up on :$PORT"

echo "== S2.1/S2.2 public routes, SEO, cache, assets"
request "http://127.0.0.1:$PORT/health"
expect_eq "health status" "$CODE" "200"
expect_eq "health service" "$(json_get "$WORK/body" service)" "stueck"
expect_contains "health rev" "$WORK/body" '"rev"'

request "http://127.0.0.1:$PORT/"
expect_eq "home status" "$CODE" "200"
expect_contains "home title" "$WORK/body" "<title>Home — Stück</title>"
expect_contains "home content" "$WORK/body" "Hello Stück"
expect_contains "home meta description" "$WORK/body" 'name="description" content="Welcome home"'
expect_contains "home canonical" "$WORK/body" 'rel="canonical" href="https://stuck.test/"'
expect_contains "home og title" "$WORK/body" 'property="og:title"'
expect_contains "home og image" "$WORK/body" 'property="og:image"'
expect_contains "home content-type" "$WORK/head" "Content-Type: text/html; charset=utf-8"
expect_contains "home cache-control" "$WORK/head" "Cache-Control: public, max-age=60"
ETAG=$(grep -i '^ETag:' "$WORK/head" | tr -d '\r' | sed 's/^[Ee][Tt]ag: //')
if [ -n "$ETAG" ]; then ok "home etag present"; else fail "home etag missing"; fi
request -H "If-None-Match: $ETAG" "http://127.0.0.1:$PORT/"
expect_eq "home 304 on ETag" "$CODE" "304"
if [ -s "$WORK/body" ]; then fail "304 body not empty"; else ok "304 empty body"; fi

request "http://127.0.0.1:$PORT/hello"
expect_eq "hello status" "$CODE" "200"
expect_contains "hello content" "$WORK/body" "Hello World"
request "http://127.0.0.1:$PORT/about"
expect_eq "missing template fallback status" "$CODE" "200"
expect_contains "missing template fallback layout" "$WORK/body" "<!doctype html>"
expect_contains "about content" "$WORK/body" "About page with fallback template."

request "http://127.0.0.1:$PORT/nope"
expect_eq "unknown slug 404" "$CODE" "404"
expect_contains "404 page body" "$WORK/body" "Page not found."

python3 - "$PORT" <<'PY'
import socket, sys
port = int(sys.argv[1])
s = socket.create_connection(('127.0.0.1', port), timeout=2)
s.sendall(b'HEAD /hello HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n')
out = b''
while True:
    x = s.recv(4096)
    if not x:
        break
    out += x
s.close()
head, sep, rest = out.partition(b'\r\n\r\n')
assert sep and head.startswith(b'HTTP/1.1 200'), out[:100]
assert rest == b'', rest[:100]
print('OK   HEAD status 200 and empty body')
PY
if [ $? -ne 0 ]; then fail "HEAD returned body or bad status"; fi

request "http://127.0.0.1:$PORT/sitemap.xml"
expect_eq "sitemap status" "$CODE" "200"
expect_contains "sitemap xml" "$WORK/body" "<urlset"
expect_contains "sitemap hello loc" "$WORK/body" "https://stuck.test/hello"
request "http://127.0.0.1:$PORT/robots.txt"
expect_eq "robots status" "$CODE" "200"
expect_contains "robots sitemap" "$WORK/body" "Sitemap: https://stuck.test/sitemap.xml"

request "http://127.0.0.1:$PORT/assets/style.css"
expect_eq "asset status" "$CODE" "200"
expect_contains "asset css" "$WORK/body" "font-family"
expect_contains "asset content-type" "$WORK/head" "Content-Type: text/css; charset=utf-8"
request "http://127.0.0.1:$PORT/assets/missing.css"
expect_eq "missing asset 404" "$CODE" "404"
request "http://127.0.0.1:$PORT/config.json"
expect_eq "config not served" "$CODE" "404"
request "http://127.0.0.1:$PORT/CURRENT"
expect_eq "CURRENT not served" "$CODE" "404"
request "http://127.0.0.1:$PORT/state/audit.log"
expect_eq "state not served" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/assets/../config.json"
expect_eq "asset traversal 404" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/assets/%2e%2e%2fconfig.json"
expect_eq "asset encoded traversal 404" "$CODE" "404"

request -X POST "http://127.0.0.1:$PORT/hello"
expect_eq "POST page 405" "$CODE" "405"
expect_contains "405 Allow" "$WORK/head" "Allow: GET"
request -X POST "http://127.0.0.1:$PORT/health"
expect_eq "POST health 405" "$CODE" "405"

echo "== S2.1 malformed/oversized/fragmented requests"
python3 - "$PORT" <<'PY'
import socket, sys, time
port = int(sys.argv[1])
def send_raw(data, read_all=True):
    s = socket.create_connection(('127.0.0.1', port), timeout=2)
    s.sendall(data)
    out = b''
    try:
        while True:
            x = s.recv(4096)
            if not x:
                break
            out += x
            if not read_all and b'\r\n\r\n' in out:
                break
    except Exception:
        pass
    s.close()
    return out
r = send_raw(b'BADLINE\r\n\r\n')
assert r.startswith(b'HTTP/1.1 400'), r[:80]
print('OK   malformed request 400')
r = send_raw(b'GET / HTTP/1.1\r\nX-Big: ' + b'a' * 20000 + b'\r\n\r\n')
assert r.startswith(b'HTTP/1.1 431'), r[:80]
print('OK   oversized headers 431')
r = send_raw(b'POST /admin/login HTTP/1.1\r\nHost: x\r\nContent-Length: 70000\r\n\r\n')
assert r.startswith(b'HTTP/1.1 413'), r[:80]
print('OK   oversized body 413')
# fragmented POST login JSON
body = b'{"user":"admin","password":"stuck-test-pass"}'
req = b'POST /admin/login HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nContent-Type: application/json\r\nContent-Length: %d\r\n\r\n' % (port, len(body))
s = socket.create_connection(('127.0.0.1', port), timeout=3)
for i in range(0, len(req), 11):
    s.sendall(req[i:i+11]); time.sleep(0.002)
for i in range(0, len(body), 7):
    s.sendall(body[i:i+7]); time.sleep(0.002)
out = b''
while b'\r\n\r\n' not in out:
    out += s.recv(4096)
head, _, rest = out.partition(b'\r\n\r\n')
assert head.startswith(b'HTTP/1.1 200'), head[:120]
assert b'"ok":true' in rest, rest[:200]
s.close()
print('OK   fragmented POST login 200')
PY

request "http://127.0.0.1:$PORT/health"
expect_eq "server alive after malformed requests" "$CODE" "200"

echo "== S2.3 auth, session, CSRF, admin shell"
request -H 'Content-Type: application/json' -d '{"user":"admin","password":"wrong"}' "http://127.0.0.1:$PORT/admin/login"
expect_eq "wrong password 401" "$CODE" "401"
request -c "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$PORT/admin/login"
expect_eq "JSON login 200" "$CODE" "200"
expect_eq "login cookie user" "$(json_get "$WORK/body" user)" "admin"
CSRF=$(json_get "$WORK/body" csrf)
if [ -n "$CSRF" ]; then ok "login returned csrf"; else fail "no csrf in login"; fi
expect_contains "Set-Cookie HttpOnly" "$WORK/head" "HttpOnly"
expect_contains "Set-Cookie SameSite=Lax" "$WORK/head" "SameSite=Lax"
expect_contains "Set-Cookie Path=/admin" "$WORK/head" "Path=/admin"

request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin"
expect_eq "admin shell 200" "$CODE" "200"
expect_contains "admin shell pages link" "$WORK/body" "Pages"
expect_contains "admin shell snippets link" "$WORK/body" "Snippets"
expect_contains "admin shell studio link" "$WORK/body" "Studio"
expect_contains "admin shell settings link" "$WORK/body" "Settings"
expect_contains "admin shell safe mode link" "$WORK/body" "Safe mode"
expect_contains "admin CSP" "$WORK/head" "Content-Security-Policy:"
expect_contains "admin csrf meta" "$WORK/body" 'name="csrf-token"'
if grep -q 'stuck-test-pass\|pbkdf2' "$WORK/body"; then fail "secret leaked in admin HTML"; else ok "no secret in admin HTML"; fi
request "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "API unauth 401" "$CODE" "401"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "API session 200" "$CODE" "200"
expect_eq "API session csrf" "$(json_get "$WORK/body" csrf)" "$CSRF"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/pages"
expect_eq "API pages 200" "$CODE" "200"
expect_contains "API pages hello" "$WORK/body" '"slug":"hello"'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/assets/admin.css"
expect_eq "admin static css 200" "$CODE" "200"
expect_contains "admin css body" "$WORK/body" "font-family"

echo "== S2.4/S2.5 admin drafts, preview, publish, rollback, audit"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/pages/hello"
expect_eq "page get 200" "$CODE" "200"
expect_eq "page get live source" "$(json_get "$WORK/body" source)" "live"
request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{"title":"X","content":"<p>x</p>"}' "http://127.0.0.1:$PORT/admin/api/pages/hello/draft"
expect_eq "draft without CSRF 403" "$CODE" "403"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Origin: http://evil.test' -H 'Content-Type: application/json' -d '{"title":"X","content":"<p>x</p>"}' "http://127.0.0.1:$PORT/admin/api/pages/hello/draft"
expect_eq "draft bad Origin 403" "$CODE" "403"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' -d '{"title":"Hello Edited","content":"<h1>Edited</h1><p>Draft body</p>","description":"Edited description","template":"default"}' "http://127.0.0.1:$PORT/admin/api/pages/hello/draft"
expect_eq "save draft 200" "$CODE" "200"
expect_contains "save draft json ok" "$WORK/body" '"ok":true'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' -d '{"title":"Bad","content":"x"}' "http://127.0.0.1:$PORT/admin/api/pages/Bad_Slug/draft"
expect_eq "bad slug draft 400" "$CODE" "400"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/pages/hello"
expect_eq "page get draft source" "$(json_get "$WORK/body" source)" "draft"
expect_contains "page get draft content" "$WORK/body" "Draft body"

request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' -d '{"slug":"hello"}' "http://127.0.0.1:$PORT/admin/api/preview"
expect_eq "create preview 200" "$CODE" "200"
PURL=$(json_get "$WORK/body" url)
if [ -n "$PURL" ]; then ok "preview url returned"; else fail "no preview url"; fi
request "http://127.0.0.1:$PORT$PURL"
expect_eq "preview fetch 200" "$CODE" "200"
expect_contains "preview draft title" "$WORK/body" "<title>Hello Edited</title>"
expect_contains "preview draft body" "$WORK/body" "Draft body"
expect_contains "preview no-store" "$WORK/head" "Cache-Control: no-store"
expect_contains "preview noindex" "$WORK/head" "X-Robots-Tag: noindex"
expect_contains "preview CSP sandbox" "$WORK/head" "sandbox"
if grep -qi '^Set-Cookie:' "$WORK/head"; then fail "preview leaked Set-Cookie"; else ok "preview no Set-Cookie"; fi
request "http://127.0.0.1:$PORT/preview/0000000000000000000000000000000000000000000000000000000000000000/hello"
expect_eq "bad preview token 404" "$CODE" "404"
request "http://127.0.0.1:$PORT/preview${PURL#/preview}/../../config.json"
expect_eq "preview path escape 404" "$CODE" "404"
request "http://127.0.0.1:$PORT/hello"
expect_eq "live unchanged before publish" "$CODE" "200"
expect_contains "live old content before publish" "$WORK/body" "Hello World"
if grep -q 'Edited' "$WORK/body"; then fail "draft leaked live"; else ok "draft not live before publish"; fi

request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -d '{}' "http://127.0.0.1:$PORT/admin/api/pages/hello/publish"
expect_eq "publish 200" "$CODE" "200"
NEWREV=$(json_get "$WORK/body" rev)
if [ -n "$NEWREV" ]; then ok "publish rev returned"; else fail "no publish rev"; fi
if [ -f "$WORK/site/snapshots/$NEWREV/manifest.json" ]; then ok "snapshot manifest exists"; else fail "manifest missing"; fi
if grep -q "$NEWREV" "$WORK/site/CURRENT"; then ok "CURRENT updated"; else fail "CURRENT not updated"; fi
expect_contains "manifest rev" "$WORK/site/snapshots/$NEWREV/manifest.json" "$NEWREV"
expect_contains "manifest hashes" "$WORK/site/snapshots/$NEWREV/manifest.json" '"pages/hello.html"'
if [ -f "$WORK/site/snapshots/$NEWREV/pages/hello.html" ]; then ok "snapshot page file"; else fail "snapshot page missing"; fi
expect_contains "audit publish" "$WORK/site/state/audit.log" "publish hello $NEWREV"
request "http://127.0.0.1:$PORT/hello"
expect_eq "live after publish 200" "$CODE" "200"
expect_contains "live new content" "$WORK/body" "Hello Edited"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/revisions/hello"
expect_eq "revisions API 200" "$CODE" "200"
expect_contains "revisions new rev current" "$WORK/body" "\"current\":true"

# concurrent reader during a second publish: reader must always see 200
( i=0; bad=0; : > "$WORK/reader.badcodes"; while [ $i -lt 30 ]; do
    c=$(curl -s -o "$WORK/read.$i" -w '%{http_code}' "http://127.0.0.1:$PORT/hello" 2>"$WORK/read.$i.err" || true)
    if [ "$c" != "200" ]; then bad=1; echo "$i:$c" >> "$WORK/reader.badcodes"; fi
    i=$((i + 1))
  done; echo "$bad" > "$WORK/reader.bad" ) &
READER_PID=$!
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' -d '{"title":"Hello Edited 2","content":"<h1>Edited 2</h1><p>Second publish</p>","description":"Edited description","template":"default"}' "http://127.0.0.1:$PORT/admin/api/pages/hello/draft"
expect_eq "save draft 2 200" "$CODE" "200"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -d '{}' "http://127.0.0.1:$PORT/admin/api/pages/hello/publish"
expect_eq "publish 2 200" "$CODE" "200"
wait "$READER_PID" 2>/dev/null || true
READER_PID=""
if [ "$(cat "$WORK/reader.bad" 2>/dev/null)" = "0" ]; then ok "concurrent reader saw only 200s"; else fail "concurrent reader saw non-200 or missing: $(cat "$WORK/reader.badcodes" 2>/dev/null)"; fi
request "http://127.0.0.1:$PORT/hello"
expect_contains "live second publish content" "$WORK/body" "Edited 2"

request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
expect_eq "rollback 200" "$CODE" "200"
expect_eq "rollback rev" "$(json_get "$WORK/body" rev)" "$NEWREV"
request "http://127.0.0.1:$PORT/hello"
expect_contains "rolled back to Edited 1" "$WORK/body" "Hello Edited"
if grep -q 'Edited 2' "$WORK/body"; then fail "rollback did not revert"; else ok "rollback reverted live"; fi
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
expect_eq "second rollback 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/hello"
expect_contains "second rollback to original" "$WORK/body" "Hello World"
expect_contains "audit rollback" "$WORK/site/state/audit.log" "rollback "

request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X POST "http://127.0.0.1:$PORT/admin/logout"
expect_eq "logout 303" "$CODE" "303"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "session destroyed after logout" "$CODE" "401"

echo "== rate limit (approximate per-IP counters)"
i=1
while [ "$i" -le 5 ]; do
    request -H 'Content-Type: application/json' -d '{"user":"admin","password":"wrong"}' "http://127.0.0.1:$PORT/admin/login"
    expect_eq "rate failure $i -> 401" "$CODE" "401"
    i=$((i + 1))
done
request -H 'Content-Type: application/json' -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$PORT/admin/login"
expect_eq "rate limited 6th -> 429" "$CODE" "429"

echo "== compiled binary smoke (--contracts=all)"
cp -R tests/stuck/site "$WORK/site_bin"
"$BIN" compile stuck/server.nina -o "$WORK/stueck_bin" >"$WORK/compile.out" 2>"$WORK/compile.err"
if [ ! -x "$WORK/stueck_bin" ]; then
    fail "compiled binary missing"
    cat "$WORK/compile.err"
else
    STUECK_DATA="$WORK/site_bin" STUECK_PORT="$CPORT" STUECK_ADMIN_USER=admin \
    STUECK_ADMIN_PASSWORD_HASH="$HASH" "$WORK/stueck_bin" --contracts=all \
        >"$WORK/cserver.out" 2>"$WORK/cserver.err" &
    CPID=$!
    if wait_health "$CPORT"; then
        ok "compiled server up (--contracts=all)"
        request "http://127.0.0.1:$CPORT/health"
        expect_eq "compiled health 200" "$CODE" "200"
        request "http://127.0.0.1:$CPORT/"
        expect_eq "compiled home 200" "$CODE" "200"
        expect_contains "compiled home content" "$WORK/body" "Hello Stück"
        request "http://127.0.0.1:$CPORT/nope"
        expect_eq "compiled 404" "$CODE" "404"
        kill "$CPID" 2>/dev/null || true
        wait "$CPID" 2>/dev/null || true
        CPID=""
    else
        fail "compiled server did not start"
        cat "$WORK/cserver.err"
    fi
fi

echo "== server stderr must be empty"
if [ -s "$WORK/server.err" ]; then
    fail "server stderr not empty"
    head -20 "$WORK/server.err"
else
    ok "server stderr empty"
fi

if [ "$FAILS" -ne 0 ]; then
    echo "STUCK CORE: $FAILS FAILURE(S)"
    exit 1
fi
echo "STUCK CORE: TOUT OK"
