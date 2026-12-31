#!/bin/sh
# Stück Snippets M3 gate: store/model/validation, placements/conditions/
# shortcode/priority, safe mode, revisions/diff/restore, import/export,
# error log, admin API security, compiled --contracts=all, contracts probe.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_snippets_test"
PORT="${STUECK_SNIPPETS_PORT:-18085}"
CPORT="${STUECK_SNIPPETS_CPORT:-18086}"
SPORT="${STUECK_SNIPPETS_SPORT:-18087}"
HASH='pbkdf2$10000$0102030405060708$eb7bbb43ec4db7917b12f6953b674bbf7659e1fca493e4487223e183390e3d1b'
FAILS=0
PID=""
CPID=""
SPID=""

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

cleanup() {
    for p in "$PID" "$CPID" "$SPID"; do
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

expect_eq() {
    d="$1"; g="$2"; w="$3"
    if [ "$g" = "$w" ]; then ok "$d"; else fail "$d (got '$g', want '$w')"; fi
}

expect_contains() {
    d="$1"; f="$2"; n="$3"
    if grep -q -- "$n" "$f"; then ok "$d"; else fail "$d (missing '$n' in $f)"; fi
}

expect_not_contains() {
    d="$1"; f="$2"; n="$3"
    if grep -q -- "$n" "$f"; then fail "$d (unexpected '$n' in $f)"; else ok "$d"; fi
}

request() {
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

json_field() {
    # json_field <file> <expr> : python expression using d
    python3 - "$1" "$2" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1]))
    print(eval(sys.argv[2], {"__builtins__": {}}, {"d": d, "len": len, "sorted": sorted, "isinstance": isinstance, "list": list, "str": str, "any": any, "all": all}))
except Exception:
    print('')
PY
}

rm -rf "$WORK"
mkdir -p "$WORK"
cp -R tests/stuck/site "$WORK/site"

echo "== start Stück Snippets server"
STUECK_DATA="$WORK/site" STUECK_PORT="$PORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
"$BIN" stuck/server.nina >"$WORK/server.out" 2>"$WORK/server.err" &
PID=$!
if ! wait_health "$PORT"; then
    echo "FAIL: server did not start"
    cat "$WORK/server.err"
    exit 1
fi
ok "server up on :$PORT"

echo "== S3.2 fixtures golden HTML, placements, conditions, shortcode"
request "http://127.0.0.1:$PORT/hello"
expect_eq "golden hello status" "$CODE" "200"
if cmp -s "$WORK/body" tests/stuck/golden/hello.expected.html; then
    ok "golden hello HTML identical"
else
    fail "golden hello HTML differs"
    diff -u tests/stuck/golden/hello.expected.html "$WORK/body" | head -20
fi
request "http://127.0.0.1:$PORT/"
expect_eq "golden home status" "$CODE" "200"
if cmp -s "$WORK/body" tests/stuck/golden/home.expected.html; then
    ok "golden home HTML identical"
else
    fail "golden home HTML differs"
    diff -u tests/stuck/golden/home.expected.html "$WORK/body" | head -20
fi
request "http://127.0.0.1:$PORT/hello"
expect_contains "hello head css snippet" "$WORK/body" 'data-stueck-snippet="site-css"'
expect_contains "hello css in style tag" "$WORK/body" '<style data-stueck-snippet="site-css">'
expect_contains "hello body_end cta" "$WORK/body" '<div id="hello-cta">CTA</div>'
expect_contains "hello shortcode expanded" "$WORK/body" '<span class="badge">Shortcode OK</span>'
expect_not_contains "hello shortcode token consumed" "$WORK/body" '\[\[stueck:shortcode-badge\]\]'
expect_not_contains "hello excludes home-note" "$WORK/body" 'home-note'
expect_not_contains "hello excludes debug-js" "$WORK/body" 'debug-js'
expect_not_contains "hello excludes admin-only anon" "$WORK/body" 'admin-banner'
request "http://127.0.0.1:$PORT/"
expect_contains "home includes home-note" "$WORK/body" 'home-note'
expect_not_contains "home excludes hello-cta" "$WORK/body" 'hello-cta'
request "http://127.0.0.1:$PORT/hello?debug=1"
expect_contains "query_has debug matches js" "$WORK/body" 'data-stueck-snippet="debug-js"'
expect_contains "debug js body" "$WORK/body" 'stueck-debug'
expect_contains "debug js in script tag" "$WORK/body" '<script data-stueck-snippet="debug-js">'
request "http://127.0.0.1:$PORT/hello?debug"
expect_contains "query_has empty value matches" "$WORK/body" 'stueck-debug'
request "http://127.0.0.1:$PORT/hello?nodebug=1"
expect_not_contains "non matching query excludes debug-js" "$WORK/body" 'debug-js'
request "http://127.0.0.1:$PORT/nope"
expect_eq "404 still 404 with snippets" "$CODE" "404"
expect_contains "404 layout includes head snippet" "$WORK/body" 'data-stueck-snippet="site-css"'
expect_not_contains "404 excludes hello-cta" "$WORK/body" 'hello-cta'

echo "== S3.3 auth/admin session and admin-only condition"
request -c "$WORK/cookies.txt" -H 'Content-Type: application/json' \
    -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$PORT/admin/login"
expect_eq "admin login 200" "$CODE" "200"
CSRF=$(json_get "$WORK/body" csrf)
if [ -n "$CSRF" ]; then ok "csrf token obtained"; else fail "missing csrf"; fi
TOKEN=$(awk '$6=="stueck_session" {print $7}' "$WORK/cookies.txt" | tail -1)
if [ -n "$TOKEN" ]; then ok "session cookie token present"; else fail "session cookie missing"; fi
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin"
expect_eq "admin shell 200" "$CODE" "200"
expect_contains "admin shell snippets UI" "$WORK/body" 'id="snippet-form"'
expect_contains "admin shell safe mode toggle" "$WORK/body" 'id="safe-mode-toggle"'
expect_contains "admin shell code textarea" "$WORK/body" 'name="code"'
expect_contains "admin shell revisions" "$WORK/body" 'id="snippet-revisions"'
expect_contains "admin shell import/export" "$WORK/body" 'id="snippets-export-btn"'
request -H "Cookie: stueck_session=$TOKEN" "http://127.0.0.1:$PORT/hello"
expect_eq "hello with admin session 200" "$CODE" "200"
expect_contains "auth condition admin matches with session" "$WORK/body" 'id="admin-banner"'
expect_contains "hello-extra absent before create" "$WORK/body" '<h1>Hello World</h1>'

echo "== S3.5 validation errors, warnings, error log"
cat > "$WORK/p_bad_css.json" <<'JSON'
{"slug":"bad-css","title":"Bad CSS","kind":"css","placement":"head","code":"body { color: red; ","priority":1,"active":true}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_bad_css.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "bad css 400" "$CODE" "400"
expect_contains "bad css validation_failed" "$WORK/body" 'validation_failed'
expect_contains "bad css message" "$WORK/body" 'css: accolades non equilibrees'
cat > "$WORK/p_bad_js.json" <<'JSON'
{"slug":"bad-js","title":"Bad JS","kind":"js","placement":"body_end","code":"function f() { return 1;","priority":1,"active":true}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_bad_js.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "bad js 400" "$CODE" "400"
expect_contains "bad js message" "$WORK/body" 'js: delimiteurs non equilibres'
cat > "$WORK/p_nina.json" <<'JSON'
{"slug":"nina-snip","title":"Nina","kind":"nina","placement":"head","code":"x","priority":1,"active":true}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_nina.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "nina kind disabled 400" "$CODE" "400"
expect_contains "nina disabled message" "$WORK/body" 'nina snippets desactives'
python3 - "$WORK/p_many_rules.json" <<'PY'
import json, sys
rules = [{"type": "path_equals", "value": "/x%d" % i} for i in range(17)]
json.dump({"slug":"many-rules","title":"Many","kind":"html","placement":"head","code":"x","priority":1,"active":True,"conditions":{"rules":rules}}, open(sys.argv[1],"w"))
PY
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_many_rules.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "17 rules rejected 400" "$CODE" "400"
expect_contains "max rules message" "$WORK/body" 'max 16 regles'
cat > "$WORK/p_bad_fields.json" <<'JSON'
{"slug":"Bad_Slug","title":"Bad","kind":"html","placement":"nope","code":"x","priority":2000,"active":"yes"}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_bad_fields.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "bad slug/placement/priority/active 400" "$CODE" "400"
expect_contains "bad slug message" "$WORK/body" 'slug invalide'
expect_contains "bad placement message" "$WORK/body" 'placement invalide'
expect_contains "bad priority message" "$WORK/body" 'priority doit etre un entier'
expect_contains "bad active message" "$WORK/body" 'active doit etre un booleen'
cat > "$WORK/p_bad_mode.json" <<'JSON'
{"slug":"bad-mode","title":"Bad mode","kind":"html","placement":"head","code":"x","priority":1,"active":true,"conditions":{"mode":"xor","rules":[{"type":"path_equals","value":"/x"}]}}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_bad_mode.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "bad conditions mode 400" "$CODE" "400"
expect_contains "bad mode message" "$WORK/body" 'conditions.mode'
cat > "$WORK/p_warn_html.json" <<'JSON'
{"slug":"warn-html","title":"Warn HTML","kind":"html","placement":"content_after","code":"<script>/* noop */</script>","priority":1,"active":true}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_warn_html.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "html script accepted with warning 200" "$CODE" "200"
expect_contains "html script warning surfaced" "$WORK/body" 'preferer kind js'
if [ -f "$WORK/site/state/snippet_errors.log" ]; then ok "snippet_errors.log exists"; else fail "snippet_errors.log missing"; fi
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/errors"
expect_eq "errors API 200" "$CODE" "200"
expect_contains "errors log contains rejected save" "$WORK/body" 'save rejected'
expect_contains "errors log contains css error" "$WORK/body" 'accolades'

echo "== S3.1/S3.3 CRUD, source_hash, revisions, diff, restore, toggle, preview"
cat > "$WORK/p_extra_v1.json" <<'JSON'
{"slug":"hello-extra","title":"Hello extra","description":"v1","kind":"html","placement":"content_after","conditions":{"mode":"all","rules":[{"type":"path_glob","value":"/hello*"}]},"priority":50,"active":true,"code":"<p id=\"extra\">Extra v1</p>"}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_extra_v1.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "create snippet 200" "$CODE" "200"
expect_eq "create rev 1" "$(json_get "$WORK/body" meta.revision)" "1"
expect_eq "create source_hash" "$(json_get "$WORK/body" meta.source_hash)" "$(printf '%s' '<p id="extra">Extra v1</p>' | shasum -a 256 | awk '{print $1}')"
expect_eq "create validation ok" "$(json_get "$WORK/body" validation.ok)" "True"
if [ -f "$WORK/site/snippets/hello-extra.json" ] && [ -f "$WORK/site/snippets/hello-extra.html" ]; then ok "live snippet files written"; else fail "live snippet files missing"; fi
if [ -f "$WORK/site/snippets/revisions/hello-extra/1/meta.json" ] && [ -f "$WORK/site/snippets/revisions/hello-extra/1/hello-extra.html" ]; then ok "revision files written"; else fail "revision files missing"; fi
request "http://127.0.0.1:$PORT/hello"
expect_contains "created snippet live immediately" "$WORK/body" 'Extra v1'
cat > "$WORK/p_extra_v2.json" <<'JSON'
{"slug":"hello-extra","title":"Hello extra","description":"v2","kind":"html","placement":"content_after","conditions":{"mode":"all","rules":[{"type":"path_glob","value":"/hello*"}]},"priority":50,"active":true,"code":"<p id=\"extra\">Extra v2</p>"}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_extra_v2.json" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "edit snippet 200" "$CODE" "200"
expect_eq "edit rev 2" "$(json_get "$WORK/body" meta.revision)" "2"
request "http://127.0.0.1:$PORT/hello"
expect_contains "edited snippet live v2" "$WORK/body" 'Extra v2'
expect_not_contains "old snippet code replaced" "$WORK/body" 'Extra v1'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/revisions"
expect_eq "revisions list 200" "$CODE" "200"
expect_eq "revisions descending [2,1]" "$(json_field "$WORK/body" "[r['revision'] for r in d['revisions']]")" "[2, 1]"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/revisions/1"
expect_eq "revision 1 get 200" "$CODE" "200"
expect_contains "revision 1 code" "$WORK/body" 'Extra v1'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/diff?from=1&to=2"
expect_eq "diff 200" "$CODE" "200"
expect_eq "diff has minus/plus" "$(json_field "$WORK/body" "('-<p id=\"extra\">Extra v1</p>' in d['diff']) and ('+<p id=\"extra\">Extra v2</p>' in d['diff'])")" "True"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"rev":1}' "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/restore"
expect_eq "restore 200" "$CODE" "200"
expect_eq "restore creates rev 3" "$(json_get "$WORK/body" meta.revision)" "3"
request "http://127.0.0.1:$PORT/hello"
expect_contains "restore content reverted" "$WORK/body" 'Extra v1'
if [ -f "$WORK/site/snippets/revisions/hello-extra/3/meta.json" ]; then ok "restore revision persisted"; else fail "restore rev 3 missing"; fi
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"active":false}' "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/toggle"
expect_eq "toggle off 200" "$CODE" "200"
expect_eq "toggle off active false" "$(json_get "$WORK/body" meta.active)" "False"
request "http://127.0.0.1:$PORT/hello"
expect_not_contains "toggled off not rendered" "$WORK/body" 'Extra v1'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"active":true}' "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/toggle"
expect_eq "toggle on 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/hello"
expect_contains "toggled on rendered" "$WORK/body" 'Extra v1'
cat > "$WORK/p_preview.json" <<'JSON'
{"slug":"hello-extra","title":"Preview","kind":"html","placement":"content_after","priority":1,"active":true,"code":"<b>PREVIEW-ONLY</b>"}
JSON
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_preview.json" "http://127.0.0.1:$PORT/admin/api/snippets/preview"
expect_eq "snippet draft preview 200" "$CODE" "200"
expect_contains "preview contains draft code" "$WORK/body" 'PREVIEW-ONLY'
request "http://127.0.0.1:$PORT/hello"
expect_not_contains "preview not live" "$WORK/body" 'PREVIEW-ONLY'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"slug":"hello-extra"}' "http://127.0.0.1:$PORT/admin/api/snippets/preview"
expect_eq "saved snippet preview 200" "$CODE" "200"
expect_contains "saved preview contains live code" "$WORK/body" 'Extra v1'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/p_bad_css.json" "http://127.0.0.1:$PORT/admin/api/snippets/preview"
expect_eq "bad draft preview rejected 400" "$CODE" "400"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X DELETE "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra"
expect_eq "delete snippet 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/hello"
expect_not_contains "deleted snippet not rendered" "$WORK/body" 'Extra v1'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra"
expect_eq "deleted snippet get 404" "$CODE" "404"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/revisions"
expect_eq "deleted snippet revisions kept 200" "$CODE" "200"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"rev":1}' "http://127.0.0.1:$PORT/admin/api/snippets/hello-extra/restore"
expect_eq "restore deleted snippet 200" "$CODE" "200"
expect_eq "restore deleted creates rev 4" "$(json_get "$WORK/body" meta.revision)" "4"
request "http://127.0.0.1:$PORT/hello"
expect_contains "restored deleted snippet live" "$WORK/body" 'Extra v1'

echo "== S3.2 priority, slug tie-break, more conditions, layout escaping"
cat > "$WORK/p_order_b.json" <<'JSON'
{"slug":"order-b","title":"Order B","kind":"html","placement":"body_end","priority":30,"active":true,"code":"<span id=\"order-b\">B</span>"}
JSON
cat > "$WORK/p_order_a.json" <<'JSON'
{"slug":"order-a","title":"Order A","kind":"html","placement":"body_end","priority":30,"active":true,"code":"<span id=\"order-a\">A</span>"}
JSON
cat > "$WORK/p_top.json" <<'JSON'
{"slug":"top","title":"Top","kind":"html","placement":"body_end","priority":40,"active":true,"code":"<span id=\"top\">T</span>"}
JSON
for f in p_order_b p_order_a p_top; do
    request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
        -d @"$WORK/$f.json" "http://127.0.0.1:$PORT/admin/api/snippets"
    expect_eq "create $f 200" "$CODE" "200"
done
request "http://127.0.0.1:$PORT/hello"
expect_eq "priority and slug tie-break order" "$(python3 - "$WORK/body" <<'PY'
import sys
s=open(sys.argv[1]).read()
idx=[s.find(x) for x in ['id="top"','id="order-a"','id="order-b"','id="hello-cta"']]
print('ok' if all(i>=0 for i in idx) and idx==sorted(idx) else 'bad:'+str(idx))
PY
)" "ok"
cat > "$WORK/p_glob.json" <<'JSON'
{"slug":"glob-test","title":"Glob","kind":"html","placement":"content_before","priority":5,"active":true,"conditions":{"rules":[{"type":"path_glob","value":"/hel*"}]},"code":"<span id=\"glob-test\">G</span>"}
JSON
cat > "$WORK/p_any.json" <<'JSON'
{"slug":"any-cond","title":"Any","kind":"html","placement":"content_after","priority":5,"active":true,"conditions":{"match_any":true,"rules":[{"type":"path_equals","value":"/none"},{"type":"page_slug","value":"hello"}]},"code":"<span id=\"any-cond\">ANY</span>"}
JSON
cat > "$WORK/p_tricky.json" <<'JSON'
{"slug":"tricky-layout","title":"Tricky","kind":"html","placement":"content_after","priority":5,"active":true,"code":"<p id=\"tricky\">{{content}}|{{snippets_body_end}}|{{title}}</p>"}
JSON
for f in p_glob p_any p_tricky; do
    request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
        -d @"$WORK/$f.json" "http://127.0.0.1:$PORT/admin/api/snippets"
    expect_eq "create $f 200" "$CODE" "200"
done
request "http://127.0.0.1:$PORT/hello"
expect_contains "path_glob matches hello" "$WORK/body" 'id="glob-test"'
expect_contains "match_any true matches hello" "$WORK/body" 'id="any-cond"'
expect_contains "snippet placeholders not substituted" "$WORK/body" '{{content}}|{{snippets_body_end}}|{{title}}'
expect_contains "layout main content preserved" "$WORK/body" '<h1>Hello World</h1>'
request "http://127.0.0.1:$PORT/about"
expect_not_contains "path_glob not match about" "$WORK/body" 'id="glob-test"'
request "http://127.0.0.1:$PORT/"
expect_not_contains "match_any false on home" "$WORK/body" 'id="any-cond"'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/debug?path=/hello&slug=hello&auth=admin"
expect_eq "debug API 200" "$CODE" "200"
expect_eq "debug includes admin-only with auth admin" "$(json_field "$WORK/body" "'admin-only' in [m['slug'] for m in d['matched']]")" "True"
expect_eq "debug includes hello-extra" "$(json_field "$WORK/body" "'hello-extra' in [m['slug'] for m in d['matched']]")" "True"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/debug?path=/hello&slug=hello&auth=anonymous"
expect_eq "debug anonymous excludes admin-only" "$(json_field "$WORK/body" "'admin-only' in [m['slug'] for m in d['matched']]")" "False"

echo "== S3.2/S3.3 safe mode admin toggle + env"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"enabled":true}' "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "safe mode on 200" "$CODE" "200"
expect_eq "safe mode on value" "$(json_get "$WORK/body" enabled)" "True"
request "http://127.0.0.1:$PORT/hello"
expect_eq "safe mode hello 200" "$CODE" "200"
expect_contains "safe mode keeps page content" "$WORK/body" '<h1>Hello World</h1>'
expect_not_contains "safe mode disables all snippets" "$WORK/body" 'data-stueck-snippet'
expect_not_contains "safe mode disables shortcode" "$WORK/body" 'Shortcode OK'
request "http://127.0.0.1:$PORT/"
expect_eq "safe mode home 200" "$CODE" "200"
expect_not_contains "safe mode home no home-note" "$WORK/body" 'home-note'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "safe mode status API 200" "$CODE" "200"
expect_eq "safe mode status API true" "$(json_get "$WORK/body" enabled)" "True"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "snippets list works in safe mode" "$(json_get "$WORK/body" safe_mode)" "True"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"enabled":false}' "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "safe mode off 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/hello"
expect_contains "safe mode off restores snippets" "$WORK/body" 'data-stueck-snippet="site-css"'

cp -R tests/stuck/site "$WORK/site_safe"
STUECK_DATA="$WORK/site_safe" STUECK_PORT="$SPORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_SAFE_MODE=1 \
"$BIN" stuck/server.nina >"$WORK/safe.out" 2>"$WORK/safe.err" &
SPID=$!
if wait_health "$SPORT"; then ok "env safe mode server up"; else fail "env safe mode server start"; fi
request "http://127.0.0.1:$SPORT/hello"
expect_eq "env safe mode hello 200" "$CODE" "200"
expect_contains "env safe mode keeps content" "$WORK/body" '<h1>Hello World</h1>'
expect_not_contains "env safe mode disables snippets" "$WORK/body" 'data-stueck-snippet'
request -c "$WORK/safe_cookies.txt" -H 'Content-Type: application/json' \
    -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$SPORT/admin/login"
expect_eq "env safe mode admin login 200" "$CODE" "200"
request -b "$WORK/safe_cookies.txt" "http://127.0.0.1:$SPORT/admin/api/session"
expect_eq "env safe mode session safe_mode true" "$(json_get "$WORK/body" safe_mode)" "True"
kill "$SPID" 2>/dev/null; wait "$SPID" 2>/dev/null; SPID=""
if [ -s "$WORK/safe.err" ]; then fail "env safe mode stderr non empty: $(head -1 "$WORK/safe.err")"; else ok "env safe mode stderr empty"; fi

echo "== S3.1/S3.3 import / export"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/export"
expect_eq "export 200" "$CODE" "200"
cp "$WORK/body" "$WORK/export.json"
expect_eq "export ok/version" "$(json_field "$WORK/export.json" "(d['ok'], d['version'])")" "(True, 1)"
expect_eq "export includes fixture snippet" "$(json_field "$WORK/export.json" "'site-css' in [x['meta']['slug'] for x in d['snippets']]")" "True"
expect_eq "export includes code" "$(json_field "$WORK/export.json" "any(x['meta']['slug']=='site-css' and 'background' in x['code'] for x in d['snippets'])")" "True"
python3 - "$WORK/import_bundle.json" <<'PY'
import json, sys
bundle = {"version": 1, "snippets": [
  {"meta": {"slug": "imported-one", "title": "Imported", "description": "via bundle", "kind": "html", "placement": "content_after", "conditions": {}, "priority": 60, "active": True}, "code": "<p id=\"imported-one\">IMPORTED</p>"},
  {"meta": {"slug": "bad-import", "title": "Bad", "description": "", "kind": "css", "placement": "head", "conditions": {}, "priority": 1, "active": True}, "code": "a { color: red; "}
]}
json.dump(bundle, open(sys.argv[1], "w"))
PY
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d @"$WORK/import_bundle.json" "http://127.0.0.1:$PORT/admin/api/snippets/import"
expect_eq "import partial 200" "$CODE" "200"
expect_eq "imported_count 1" "$(json_get "$WORK/body" imported_count)" "1"
expect_eq "import errors surfaced" "$(json_field "$WORK/body" "len(d['errors']) == 1 and 'bad-import' in d['errors'][0]")" "True"
request "http://127.0.0.1:$PORT/hello"
expect_contains "imported snippet live" "$WORK/body" 'id="imported-one"'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"snippets":"nope"}' "http://127.0.0.1:$PORT/admin/api/snippets/import"
expect_eq "bad bundle 400" "$CODE" "400"
expect_contains "bad bundle error" "$WORK/body" 'bad_bundle'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d 'not-json' "http://127.0.0.1:$PORT/admin/api/snippets/import"
expect_eq "invalid import JSON 400" "$CODE" "400"

echo "== S3.6 security: auth, CSRF, traversal, logout"
request "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "snippets list unauth 401" "$CODE" "401"
request "http://127.0.0.1:$PORT/admin/api/snippets/export"
expect_eq "snippets export unauth 401" "$CODE" "401"
request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' \
    -d '{"slug":"x","title":"X","kind":"html","placement":"head","code":"x"}' "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "snippet save without CSRF 403" "$CODE" "403"
expect_contains "snippet save CSRF message" "$WORK/body" 'csrf_invalid'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Origin: https://evil.example' \
    -H 'Content-Type: application/json' -d '{"enabled":false}' "http://127.0.0.1:$PORT/admin/api/safe-mode"
expect_eq "snippet safe-mode bad origin 403" "$CODE" "403"
expect_contains "bad origin message" "$WORK/body" 'bad_origin'
request --path-as-is -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/../../config.json"
expect_eq "snippet traversal path not served" "$(python3 -c 'import sys; c=sys.argv[1]; print("not200" if c not in ("200","301","302") else "leak")' "$CODE")" "not200"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/Bad_Slug"
expect_eq "bad slug get 404" "$CODE" "404"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X DELETE "http://127.0.0.1:$PORT/admin/api/snippets/Bad_Slug"
expect_eq "bad slug delete 400" "$CODE" "400"
expect_contains "bad slug delete message" "$WORK/body" 'bad_slug'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X DELETE "http://127.0.0.1:$PORT/admin/api/snippets/..%2f..%2fconfig.json"
expect_eq "encoded traversal delete rejected 400" "$CODE" "400"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X POST "http://127.0.0.1:$PORT/admin/logout"
expect_eq "logout 303" "$CODE" "303"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets"
expect_eq "snippets list after logout 401" "$CODE" "401"

echo "== compiled binary --contracts=all smoke with snippets"
cp -R tests/stuck/site "$WORK/site_bin"
"$BIN" compile stuck/server.nina -o "$WORK/stueck_bin" >"$WORK/compile.out" 2>"$WORK/compile.err"
if [ ! -x "$WORK/stueck_bin" ]; then
    fail "compiled binary missing"
    cat "$WORK/compile.err"
else
    STUECK_DATA="$WORK/site_bin" STUECK_PORT="$CPORT" STUECK_ADMIN_USER=admin \
    STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
    "$WORK/stueck_bin" --contracts=all >"$WORK/cserver.out" 2>"$WORK/cserver.err" &
    CPID=$!
    if wait_health "$CPORT"; then ok "compiled server up (--contracts=all)"; else fail "compiled server start"; fi
    request "http://127.0.0.1:$CPORT/hello"
    expect_eq "compiled hello 200" "$CODE" "200"
    expect_contains "compiled snippet injected" "$WORK/body" 'data-stueck-snippet="site-css"'
    expect_contains "compiled shortcode injected" "$WORK/body" 'Shortcode OK'
    request -c "$WORK/ccookies.txt" -H 'Content-Type: application/json' \
        -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$CPORT/admin/login"
    expect_eq "compiled admin login 200" "$CODE" "200"
    CCSRF=$(json_get "$WORK/body" csrf)
    cat > "$WORK/p_compiled.json" <<'JSON'
{"slug":"compiled-snip","title":"Compiled","kind":"html","placement":"content_after","priority":70,"active":true,"code":"<p id=\"compiled-snip\">COMPILED</p>"}
JSON
    request -b "$WORK/ccookies.txt" -H "X-CSRF-Token: $CCSRF" -H 'Content-Type: application/json' \
        -d @"$WORK/p_compiled.json" "http://127.0.0.1:$CPORT/admin/api/snippets"
    expect_eq "compiled snippet create 200" "$CODE" "200"
    request "http://127.0.0.1:$CPORT/hello"
    expect_contains "compiled snippet live" "$WORK/body" 'id="compiled-snip"'
    request -b "$WORK/ccookies.txt" -H "X-CSRF-Token: $CCSRF" -H 'Content-Type: application/json' \
        -d '{"enabled":true}' "http://127.0.0.1:$CPORT/admin/api/safe-mode"
    expect_eq "compiled safe mode on 200" "$CODE" "200"
    request "http://127.0.0.1:$CPORT/hello"
    expect_not_contains "compiled safe mode disables snippets" "$WORK/body" 'data-stueck-snippet'
    kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=""
    if [ -s "$WORK/cserver.err" ]; then fail "compiled server stderr non empty: $(head -1 "$WORK/cserver.err")"; else ok "compiled server stderr empty"; fi
fi

echo "== contract probe parity + precondition probe (StueckSnippets)"
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=all tests/stuck/contracts/snippets_probe.nina >"$WORK/probe_all.out" 2>"$WORK/probe_all.err"
RC_ALL=$?
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=off tests/stuck/contracts/snippets_probe.nina >"$WORK/probe_off.out" 2>"$WORK/probe_off.err"
RC_OFF=$?
expect_eq "interpreter probe all rc 0" "$RC_ALL" "0"
expect_eq "interpreter probe off rc 0" "$RC_OFF" "0"
if cmp -s "$WORK/probe_all.out" "$WORK/probe_off.out"; then ok "interpreter all/off outputs identical"; else fail "probe outputs differ"; fi
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=all tests/stuck/contracts/snippets_precondition.nina >"$WORK/pre_all.out" 2>"$WORK/pre_all.err"
RC_PRE=$?
expect_eq "snippet precondition fails 13 under all" "$RC_PRE" "13"
"$BIN" --contracts=off tests/stuck/contracts/snippets_precondition.nina >"$WORK/pre_off.out" 2>"$WORK/pre_off.err"
RC_PRE_OFF=$?
if [ "$RC_PRE_OFF" != "13" ]; then ok "snippet precondition skipped under off (rc $RC_PRE_OFF)"; else fail "precondition still 13 under off"; fi
"$BIN" compile tests/stuck/contracts/snippets_probe.nina -o "$WORK/snippets_probe_bin" >"$WORK/pcompile.out" 2>"$WORK/pcompile.err"
if [ -x "$WORK/snippets_probe_bin" ]; then
    rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
    "$WORK/snippets_probe_bin" --contracts=all >"$WORK/cprobe_all.out" 2>"$WORK/cprobe_all.err"; CRC_ALL=$?
    rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
    "$WORK/snippets_probe_bin" --contracts=off >"$WORK/cprobe_off.out" 2>"$WORK/cprobe_off.err"; CRC_OFF=$?
    expect_eq "compiled probe all rc 0" "$CRC_ALL" "0"
    expect_eq "compiled probe off rc 0" "$CRC_OFF" "0"
    if cmp -s "$WORK/cprobe_all.out" "$WORK/cprobe_off.out"; then ok "compiled all/off outputs identical"; else fail "compiled probe outputs differ"; fi
    if cmp -s "$WORK/probe_all.out" "$WORK/cprobe_all.out"; then ok "compiled matches interpreter"; else fail "compiled probe differs from interpreter"; fi
else
    fail "snippets probe compile failed"
    cat "$WORK/pcompile.err"
fi

if [ -s "$WORK/server.err" ]; then fail "main server stderr non empty: $(head -1 "$WORK/server.err")"; else ok "main server stderr empty"; fi

echo
if [ "$FAILS" -eq 0 ]; then
    echo "STUCK SNIPPETS: TOUT OK"
    exit 0
else
    echo "STUCK SNIPPETS: $FAILS FAILURE(S)"
    exit 1
fi
