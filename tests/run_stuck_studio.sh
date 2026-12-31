#!/bin/sh
# Stück Studio M4 gate: jobs/quota, worker mock provider, patch allowlist/
# apply/preview/publish/rollback, safe preview tokens, admin UI/API security,
# worker errors/timeout/cancel/stale recovery, compiled worker, contract probe.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_studio_test"
PORT="${STUECK_STUDIO_PORT:-18090}"
CPORT="${STUECK_STUDIO_CPORT:-18091}"
QPORT="${STUECK_STUDIO_QPORT:-18092}"
HASH='pbkdf2$10000$0102030405060708$eb7bbb43ec4db7917b12f6953b674bbf7659e1fca493e4487223e183390e3d1b'
MOCK="tests/stuck/mock_provider"
FAILS=0
PID=""
QPID=""
CPID=""

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

cleanup() {
    for p in "$PID" "$QPID" "$CPID"; do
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
    d = json.load(open(sys.argv[1])); v = d
    for k in sys.argv[2].split('.'):
        if k == '': continue
        v = v[int(k)] if isinstance(v, list) else v[k]
    print(v)
except Exception:
    print('')
PY
}
json_field() {
    python3 - "$1" "$2" <<'PY'
import json, sys
try:
    d = json.load(open(sys.argv[1]))
    print(eval(sys.argv[2], {"__builtins__": {}}, {"d": d, "len": len, "sorted": sorted, "isinstance": isinstance, "list": list, "str": str, "any": any, "all": all}))
except Exception:
    print('')
PY
}
post_json() {
    # post_json <cookiefile> <csrf> <url> <payload-file>
    request -b "$1" -H "X-CSRF-Token: $2" -H 'Content-Type: application/json' \
        -d @"$4" "$3"
}
run_worker() {
    # run_worker <mockfile> [extra env assignments via env args already exported?]
    STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$1" STUECK_WORKER_ONCE=1 \
        "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
    WRC=$?
    if [ "$WRC" != "0" ]; then fail "worker rc=$WRC: $(head -1 "$WORK/worker.err")"; fi
    if [ -s "$WORK/worker.err" ]; then fail "worker stderr non empty: $(head -1 "$WORK/worker.err")"; fi
}

rm -rf "$WORK"
mkdir -p "$WORK"
cp -R tests/stuck/site "$WORK/site"

echo "== start Stück Studio server"
STUECK_DATA="$WORK/site" STUECK_PORT="$PORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
STUECK_STUDIO_DAILY_JOBS=50 \
"$BIN" stuck/server.nina >"$WORK/server.out" 2>"$WORK/server.err" &
PID=$!
if ! wait_health "$PORT"; then echo "FAIL: server start"; cat "$WORK/server.err"; exit 1; fi
ok "server up on :$PORT"

request -c "$WORK/cookies.txt" -H 'Content-Type: application/json' \
    -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$PORT/admin/login"
expect_eq "admin login 200" "$CODE" "200"
CSRF=$(json_get "$WORK/body" csrf)
if [ -n "$CSRF" ]; then ok "csrf obtained"; else fail "no csrf"; fi

echo "== S4.4 admin UI / static assets / auth"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin"
expect_eq "admin dashboard 200" "$CODE" "200"
expect_contains "dashboard links studio page" "$WORK/body" 'href="/admin/studio"'
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/studio"
expect_eq "studio page 200" "$CODE" "200"
expect_contains "studio prompt textarea" "$WORK/body" 'id="studio-prompt"'
expect_contains "studio conversation area" "$WORK/body" 'id="studio-conversation"'
expect_contains "studio operations view" "$WORK/body" 'id="studio-operations"'
expect_contains "studio preview iframe sandbox" "$WORK/body" 'iframe id="studio-preview-frame" title="Draft preview" sandbox="allow-same-origin"'
expect_contains "studio publish button" "$WORK/body" 'id="studio-publish-btn"'
expect_contains "studio rollback button" "$WORK/body" 'id="studio-rollback-btn"'
expect_contains "studio quota display" "$WORK/body" 'id="studio-quota"'
expect_contains "studio page CSP" "$WORK/head" 'Content-Security-Policy:'
expect_contains "studio page CSP self scripts" "$WORK/head" "script-src 'self'"
expect_contains "studio page csrf meta" "$WORK/body" 'name="csrf-token"'
request "http://127.0.0.1:$PORT/admin/studio"
expect_eq "studio page unauth 303" "$CODE" "303"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/assets/studio.js"
expect_eq "studio.js 200" "$CODE" "200"
expect_contains "studio.js content type" "$WORK/head" 'application/javascript'
expect_contains "studio.js fetch jobs" "$WORK/body" '/admin/api/studio/jobs'
expect_contains "studio.js textContent usage" "$WORK/body" 'textContent'

echo "== S4.1/S4.5 prompt/job validation, quota API, graceful unavailable"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/quota"
expect_eq "quota API 200" "$CODE" "200"
expect_eq "quota initial used 0" "$(json_get "$WORK/body" quota.used)" "0"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":""}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "empty prompt 400" "$CODE" "400"
expect_contains "empty prompt error" "$WORK/body" 'prompt_required'
python3 - "$WORK/p_long.json" <<'PY'
import json, sys
json.dump({"prompt": "x" * 4001}, open(sys.argv[1], "w"))
PY
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_long.json"
expect_eq "too long prompt 400" "$CODE" "400"
expect_contains "prompt too long error" "$WORK/body" 'prompt_too_long'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"x","conversation":"bad"}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "bad conversation 400" "$CODE" "400"
expect_contains "bad conversation error" "$WORK/body" 'bad_conversation'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d 'not-json' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio job bad json 400" "$CODE" "400"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"job_id":"job_0000000000000000"}' "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "apply missing job 404" "$CODE" "404"
expect_contains "apply missing job error" "$WORK/body" 'job_not_found'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"draft_id":"ws_0000000000000000","slug":"hello"}' "http://127.0.0.1:$PORT/admin/api/studio/preview"
expect_eq "preview missing draft 404" "$CODE" "404"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/drafts/..%2fconfig.json"
expect_eq "draft traversal rejected" "$(python3 -c 'import sys; print("not200" if sys.argv[1] != "200" else "leak")' "$CODE")" "not200"
request -b "$WORK/cookies.txt" -X POST -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"hi"}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
# method POST with valid csrf/cookie above is allowed; this duplicated call adds a job (cleaned later)
if [ "$CODE" = "200" ]; then ok "job creation with valid csrf"; else fail "job creation with valid csrf got $CODE"; fi

echo "== S4.1 cancel/queued graceful + worker run on cancelled job"
JOB_EXTRA=$(json_get "$WORK/body" id)
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"Cancel me"}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "cancel-target job created" "$CODE" "200"
JC=$(json_get "$WORK/body" id)
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JC"
expect_eq "job queued poll 200" "$CODE" "200"
expect_eq "job queued status" "$(json_get "$WORK/body" status)" "queued"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d "{\"job_id\":\"$JC\"}" "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "apply queued job 409" "$CODE" "409"
expect_contains "apply queued error" "$WORK/body" 'job_not_ready'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JC/cancel"
expect_eq "job cancel 200" "$CODE" "200"
expect_eq "job cancel status" "$(json_get "$WORK/body" status)" "cancelled"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JC"
expect_eq "cancelled poll status" "$(json_get "$WORK/body" status)" "cancelled"
# worker must process JC (err cancelled) and JOB_EXTRA with patch_hello; run with patch_hello
run_worker "$MOCK/patch_hello.json"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JC"
expect_eq "cancelled job finalized error status" "$(json_get "$WORK/body" status)" "cancelled"
expect_eq "cancelled job error code" "$(json_get "$WORK/body" result.error)" "cancelled"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOB_EXTRA"
expect_eq "extra job done status" "$(json_get "$WORK/body" status)" "done"

echo "== S4.1/S4.2 job -> mock provider -> poll done (metadata/usage)"
cat > "$WORK/p_hello.json" <<'JSON'
{"prompt":"Update hello page","conversation":[{"role":"user","content":"previous hello"},{"role":"assistant","content":"ok"}]}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_hello.json"
expect_eq "hello job created 200" "$CODE" "200"
JOB=$(json_get "$WORK/body" id)
if [ -n "$JOB" ]; then ok "job id returned"; else fail "missing job id"; fi
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOB"
expect_eq "hello job queued" "$(json_get "$WORK/body" status)" "queued"
run_worker "$MOCK/patch_hello.json"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOB"
expect_eq "hello job done status" "$(json_get "$WORK/body" status)" "done"
cp "$WORK/body" "$WORK/job_done.json"
expect_eq "job result summary" "$(json_field "$WORK/job_done.json" "d['result']['summary']")" "Update hello page and site CSS"
expect_eq "job result operations count" "$(json_field "$WORK/job_done.json" "len(d['result']['operations'])")" "2"
expect_eq "job result provider mock" "$(json_field "$WORK/job_done.json" "d['result']['meta']['provider']")" "mock"
expect_eq "job result usage recorded" "$(json_field "$WORK/job_done.json" "d['result']['meta']['usage']['total_tokens']")" "150"
if [ -f "$WORK/site/state/jobs/$JOB.res" ]; then ok "job .res file written"; else fail "missing .res"; fi
if [ -f "$WORK/site/state/jobs/$JOB.done" ]; then ok "job .done file written"; else fail "missing .done"; fi
if [ -f "$WORK/site/state/jobs/$JOB.run" ] || [ -f "$WORK/site/state/jobs/$JOB.req" ]; then fail "job req/run left behind"; else ok "job req/run cleaned"; fi
if [ -f "$WORK/site/state/studio/history.jsonl" ]; then ok "studio history file exists"; else fail "history missing"; fi
expect_contains "history contains job id" "$WORK/site/state/studio/history.jsonl" "$JOB"
if ls "$WORK/site/state/studio/usage"/day-*.json >/dev/null 2>&1; then ok "usage counter file exists"; else fail "usage counter missing"; fi
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "jobs list 200" "$CODE" "200"
expect_eq "jobs list includes job" "$(json_field "$WORK/body" "'$JOB' in [j['id'] for j in d['jobs']]")" "True"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/bad"
expect_eq "bad job id 404" "$CODE" "404"

echo "== S4.1/S4.3 apply, workspace, preview, tokens, publish, rollback"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d "{\"job_id\":\"$JOB\"}" "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "apply hello patch 200" "$CODE" "200"
DRAFT=$(json_get "$WORK/body" draft_id)
if [ -n "$DRAFT" ]; then ok "draft id returned"; else fail "missing draft id"; fi
expect_eq "apply result applied count" "$(json_field "$WORK/body" "len(d['applied'])")" "2"
if [ -f "$WORK/site/state/drafts/$DRAFT/meta.json" ] && [ -f "$WORK/site/state/drafts/$DRAFT/files/pages/hello.html" ]; then ok "workspace draft files written"; else fail "workspace files missing"; fi
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/drafts/$DRAFT"
expect_eq "draft get 200" "$CODE" "200"
expect_eq "draft get files count" "$(json_field "$WORK/body" "len(d['files'])")" "2"
request "http://127.0.0.1:$PORT/hello"
expect_eq "live unchanged after apply" "$CODE" "200"
expect_contains "live still old after apply" "$WORK/body" 'Hello World'
expect_not_contains "workspace edit not live" "$WORK/body" 'Hello Studio'

cat > "$WORK/p_preview.json" <<JSON
{"draft_id":"$DRAFT","slug":"hello"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/preview" "$WORK/p_preview.json"
expect_eq "studio preview create 200" "$CODE" "200"
cp "$WORK/body" "$WORK/preview.json"
PTOK=$(json_get "$WORK/preview.json" token)
PURL=$(json_get "$WORK/preview.json" url)
expect_eq "preview token 64 hex" "$(python3 -c 'import sys; t=sys.argv[1]; print(len(t)==64 and all(c in "0123456789abcdef" for c in t))' "$PTOK")" "True"
request "http://127.0.0.1:$PORT$PURL"
expect_eq "studio preview fetch 200" "$CODE" "200"
expect_contains "preview shows workspace page edit" "$WORK/body" 'Hello Studio'
expect_contains "preview shows workspace snippet overlay" "$WORK/body" 'background: #eeeeee'
expect_contains "preview keeps fixture shortcode overlay" "$WORK/body" 'Shortcode OK'
expect_contains "preview no-store" "$WORK/head" 'Cache-Control: no-store'
expect_contains "preview noindex" "$WORK/head" 'X-Robots-Tag: noindex'
expect_contains "preview CSP sandbox" "$WORK/head" 'sandbox'
if grep -qi '^Set-Cookie:' "$WORK/head"; then fail "studio preview leaked Set-Cookie"; else ok "studio preview no Set-Cookie"; fi
request -H "Cookie: stueck_session=invalid" "http://127.0.0.1:$PORT$PURL"
expect_eq "studio preview ignores admin cookie" "$CODE" "200"
expect_not_contains "studio preview anonymous context" "$WORK/body" 'admin-banner'
request "http://127.0.0.1:$PORT/preview/0000000000000000000000000000000000000000000000000000000000000000/hello"
expect_eq "guessed preview token 404" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/preview/$PTOK/../config.json"
expect_eq "preview escape 404" "$CODE" "404"
request --path-as-is "http://127.0.0.1:$PORT/preview/$PTOK/pages/hello.html"
expect_eq "preview non allowlisted path 404" "$CODE" "404"
PHASH=$(printf '%s' "$PTOK" | shasum -a 256 | awk '{print $1}')
if [ -f "$WORK/site/state/previews/$PHASH.json" ]; then ok "preview token stored hashed"; else fail "preview hash file missing"; fi
if grep -q "$PTOK" "$WORK/site/state/previews/$PHASH.json"; then fail "raw preview token stored"; else ok "raw preview token not stored"; fi
# revoke
cat > "$WORK/p_revoke.json" <<JSON
{"token":"$PTOK"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/preview/revoke" "$WORK/p_revoke.json"
expect_eq "preview revoke 200" "$CODE" "200"
expect_eq "preview revoke value" "$(json_get "$WORK/body" revoked)" "True"
request "http://127.0.0.1:$PORT$PURL"
expect_eq "revoked preview 404" "$CODE" "404"
# expiry: create new token then mutate expires
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/preview" "$WORK/p_preview.json"
PURL2=$(json_get "$WORK/body" url)
PTOK2=$(json_get "$WORK/body" token)
PHASH2=$(printf '%s' "$PTOK2" | shasum -a 256 | awk '{print $1}')
python3 - "$WORK/site/state/previews/$PHASH2.json" <<'PY'
import json, sys
p = sys.argv[1]
d = json.load(open(p))
d["expires"] = 1
json.dump(d, open(p, "w"))
PY
request "http://127.0.0.1:$PORT$PURL2"
expect_eq "expired preview 404" "$CODE" "404"
if [ -f "$WORK/site/state/previews/$PHASH2.json" ]; then fail "expired preview not cleaned"; else ok "expired preview removed"; fi

# publish + live + rollback
cat > "$WORK/p_publish.json" <<JSON
{"draft_id":"$DRAFT"}
JSON
CUR_BEFORE=$(cat "$WORK/site/CURRENT")
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/publish" "$WORK/p_publish.json"
expect_eq "studio publish 200" "$CODE" "200"
REV=$(json_get "$WORK/body" rev)
if [ -n "$REV" ]; then ok "publish returns new rev"; else fail "publish rev missing"; fi
expect_eq "publish pages list" "$(json_field "$WORK/body" "'pages/hello.html' in d['pages']")" "True"
expect_eq "publish snippets saved" "$(json_field "$WORK/body" "'site-css' in d['snippets_saved']")" "True"
if [ "$REV" != "$CUR_BEFORE" ]; then ok "CURRENT moved after publish"; else fail "CURRENT unchanged"; fi
request "http://127.0.0.1:$PORT/hello"
expect_eq "published hello 200" "$CODE" "200"
expect_contains "published page content live" "$WORK/body" 'Hello Studio'
expect_contains "published snippet code live" "$WORK/body" 'background: #eeeeee'
request "http://127.0.0.1:$PORT/"
expect_eq "home still 200 after publish" "$CODE" "200"
# direct rollback endpoint (previous snapshot)
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
expect_eq "rollback after publish 200" "$CODE" "200"
expect_eq "rollback returns previous rev" "$(json_get "$WORK/body" rev)" "$CUR_BEFORE"
request "http://127.0.0.1:$PORT/hello"
expect_contains "rollback restores previous page" "$WORK/body" 'Hello World'
expect_not_contains "rollback removes studio page edit" "$WORK/body" 'Hello Studio'
expect_contains "audit job create" "$WORK/site/state/audit.log" 'studio_job_create'
expect_contains "audit apply" "$WORK/site/state/audit.log" 'studio_apply'
expect_contains "audit preview" "$WORK/site/state/audit.log" 'studio_preview'
expect_contains "audit publish" "$WORK/site/state/audit.log" 'studio_publish'
expect_contains "audit rollback" "$WORK/site/state/audit.log" 'rollback '

echo "== S4.3 create page job (fenced mock JSON), preview new page, publish, rollback"
cat > "$WORK/p_create.json" <<'JSON'
{"prompt":"Create a studio page"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOB2=$(json_get "$WORK/body" id)
run_worker "$MOCK/patch_create_page.json"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOB2"
expect_eq "create-page job done" "$(json_get "$WORK/body" status)" "done"
expect_eq "fenced provider JSON parsed" "$(json_get "$WORK/body" result.summary)" "Create studio page"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d "{\"job_id\":\"$JOB2\"}" "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "create-page apply 200" "$CODE" "200"
DRAFT2=$(json_get "$WORK/body" draft_id)
cat > "$WORK/p_prev2.json" <<JSON
{"draft_id":"$DRAFT2","slug":"studio"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/preview" "$WORK/p_prev2.json"
expect_eq "create-page preview create 200" "$CODE" "200"
PURL3=$(json_get "$WORK/body" url)
request "http://127.0.0.1:$PORT$PURL3"
expect_eq "create-page draft preview 200" "$CODE" "200"
expect_contains "preview new page content" "$WORK/body" 'Studio Created'
request "http://127.0.0.1:$PORT/studio"
expect_eq "studio page not live before publish" "$CODE" "404"
cat > "$WORK/p_publish2.json" <<JSON
{"draft_id":"$DRAFT2"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/publish" "$WORK/p_publish2.json"
expect_eq "create-page publish 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/studio"
expect_eq "created page live 200" "$CODE" "200"
expect_contains "created page live content" "$WORK/body" 'Studio Created'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
expect_eq "rollback create-page 200" "$CODE" "200"
request "http://127.0.0.1:$PORT/studio"
expect_eq "created page removed by rollback" "$CODE" "404"

echo "== S4.3 selected operations, malicious paths/oversize/nina rejection, failed validation left live untouched"
# selected_paths subset on explicit patch
cat > "$WORK/p_sel.json" <<'JSON'
{"summary":"Selected only","operations":[
 {"op":"update","path":"pages/about.html","content":"<h1>About Selected</h1>\n"},
 {"op":"update","path":"snippets/site-css.css","content":"body { background: #123456; }\n"}
],"selected_paths":["pages/about.html"]}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_sel.json"
expect_eq "selected apply 200" "$CODE" "200"
DRAFT3=$(json_get "$WORK/body" draft_id)
expect_eq "selected applied only one" "$(json_field "$WORK/body" "len(d['applied'])")" "1"
expect_eq "selected files only about" "$(json_field "$WORK/body" "d['files'] == ['pages/about.html']")" "True"
cat > "$WORK/p_prev3.json" <<JSON
{"draft_id":"$DRAFT3","slug":"about"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/preview" "$WORK/p_prev3.json"
PURL4=$(json_get "$WORK/body" url)
request "http://127.0.0.1:$PORT$PURL4"
expect_contains "selected preview shows about edit" "$WORK/body" 'About Selected'
expect_not_contains "selected preview excludes unselected snippet" "$WORK/body" '#123456'

# malicious explicit patch
cat > "$WORK/p_mal.json" <<'JSON'
{"summary":"mal","operations":[
 {"op":"update","path":"../config.json","content":"{}"},
 {"op":"update","path":"/etc/passwd","content":"x"},
 {"op":"update","path":"state/sessions/x.json","content":"{}"},
 {"op":"update","path":"snippets/evil.nina","content":"x"},
 {"op":"update","path":"pages/foo/bar.html","content":"x"}
]}
JSON
DRAFTS_BEFORE=$(ls "$WORK/site/state/drafts" | grep -c '^ws_' || true)
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_mal.json"
expect_eq "malicious patch 400" "$CODE" "400"
expect_contains "malicious patch invalid_patch" "$WORK/body" 'invalid_patch'
expect_contains "malicious path traversal error" "$WORK/body" 'bad_path'
expect_contains "malicious state path error" "$WORK/body" 'path_not_allowed'
expect_contains "nina snippet rejected" "$WORK/body" 'nina_snippet_rejected'
DRAFTS_AFTER=$(ls "$WORK/site/state/drafts" | grep -c '^ws_' || true)
expect_eq "malicious apply created no draft" "$DRAFTS_AFTER" "$DRAFTS_BEFORE"
# job with malicious provider patch
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOB3=$(json_get "$WORK/body" id)
run_worker "$MOCK/patch_malicious.json"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOB3"
expect_eq "malicious provider job done shape" "$(json_get "$WORK/body" status)" "done"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d "{\"job_id\":\"$JOB3\"}" "http://127.0.0.1:$PORT/admin/api/studio/apply"
expect_eq "malicious provider apply rejected 400" "$CODE" "400"
expect_contains "malicious provider apply invalid_patch" "$WORK/body" 'invalid_patch'
# too many ops
python3 - "$WORK/p_toomany.json" <<'PY'
import json, sys
ops = [{"op":"update","path":"pages/about.html","content":"x%d" % i} for i in range(33)]
json.dump({"operations": ops}, open(sys.argv[1], "w"))
PY
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_toomany.json"
expect_eq "33 operations rejected 400" "$CODE" "400"
expect_contains "max operations error" "$WORK/body" 'max 32'
# oversize body (>64KiB request cap) -> 413, not crash
python3 - "$WORK/p_huge.json" <<'PY'
import json, sys
json.dump({"operations":[{"op":"update","path":"pages/about.html","content":"a"*70000}]}, open(sys.argv[1], "w"))
PY
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_huge.json"
expect_eq "oversize patch request 413" "$CODE" "413"

# failed publish validation (bad snippet) leaves CURRENT/live untouched
cat > "$WORK/p_badsnip.json" <<'JSON'
{"operations":[{"op":"update","path":"snippets/bad-studio.json","content":"{\"slug\":\"bad-studio\",\"title\":\"Bad\",\"description\":\"\",\"kind\":\"css\",\"placement\":\"head\",\"priority\":1,\"active\":true}"},{"op":"update","path":"snippets/bad-studio.css","content":"a { color: red; "}]}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_badsnip.json"
expect_eq "bad snippet workspace apply 200" "$CODE" "200"
DRAFT4=$(json_get "$WORK/body" draft_id)
CUR_FAIL=$(cat "$WORK/site/CURRENT")
cat > "$WORK/p_pub4.json" <<JSON
{"draft_id":"$DRAFT4"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/publish" "$WORK/p_pub4.json"
expect_eq "failed publish validation 400" "$CODE" "400"
expect_contains "failed publish validation_failed" "$WORK/body" 'validation_failed'
expect_contains "failed publish css error" "$WORK/body" 'accolades'
expect_eq "failed publish leaves CURRENT untouched" "$(cat "$WORK/site/CURRENT")" "$CUR_FAIL"
if [ -f "$WORK/site/snippets/bad-studio.json" ]; then fail "failed publish wrote bad snippet"; else ok "failed publish leaves snippets untouched"; fi
# missing page html case
cat > "$WORK/p_nohtml.json" <<'JSON'
{"operations":[{"op":"update","path":"pages/missing-html.json","content":"{\"slug\":\"missing-html\",\"title\":\"No HTML\",\"template\":\"default\"}"}]}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/apply" "$WORK/p_nohtml.json"
DRAFT5=$(json_get "$WORK/body" draft_id)
cat > "$WORK/p_pub5.json" <<JSON
{"draft_id":"$DRAFT5"}
JSON
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/publish" "$WORK/p_pub5.json"
expect_eq "missing html publish 400" "$CODE" "400"
expect_contains "missing html error" "$WORK/body" 'page html manquant'
request "http://127.0.0.1:$PORT/hello"
expect_contains "live still intact after failed publish" "$WORK/body" 'Hello World'

echo "== S4.1/S4.5 worker errors: provider error, timeout, unconfigured, stale recovery"
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOBE=$(json_get "$WORK/body" id)
run_worker "$MOCK/provider_error.json"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOBE"
expect_eq "provider error job status error" "$(json_get "$WORK/body" status)" "error"
expect_contains "provider error code" "$WORK/body" 'bad_provider_response'
# timeout with delay
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOBT=$(json_get "$WORK/body" id)
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_AI_MOCK_DELAY_MS=300 STUECK_WORKER_TIMEOUT_MS=20 STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
expect_eq "timeout worker rc 0" "$?" "0"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOBT"
expect_eq "timeout job status error" "$(json_get "$WORK/body" status)" "error"
expect_eq "timeout job error code" "$(json_get "$WORK/body" result.error)" "timeout"
# unconfigured provider (no mock, no base url)
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOBU=$(json_get "$WORK/body" id)
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="" STUECK_AI_MOCK="" STUECK_AI_BASE_URL="" STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
expect_eq "unconfigured worker rc 0" "$?" "0"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOBU"
expect_eq "unconfigured provider error status" "$(json_get "$WORK/body" status)" "error"
expect_eq "unconfigured provider error code" "$(json_get "$WORK/body" result.error)" "provider_unconfigured"
# stale .run recovery
STALE_ID="job_00000000000000aa"
printf '{"id":"%s","prompt":"stale","created_at":1}\n' "$STALE_ID" > "$WORK/site/state/jobs/$STALE_ID.run"
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
expect_eq "stale recovery worker rc 0" "$?" "0"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$STALE_ID"
expect_eq "stale job recovered error" "$(json_get "$WORK/body" status)" "error"
expect_eq "stale recovery code" "$(json_get "$WORK/body" result.error)" "stale_run_recovered"
if [ -f "$WORK/site/state/jobs/$STALE_ID.run" ]; then fail "stale .run not cleaned"; else ok "stale .run cleaned"; fi

echo "== Worker MVP recovery: res-without-done promotion, claimed_at, done-without-res, stale clamp, secret exclusion"
# .res present without .done -> promoted to done
RES_ID="job_00000000000000bb"
printf '{"id":"%s","prompt":"recovered","created_at":1,"claimed_at":1}\n' "$RES_ID" > "$WORK/site/state/jobs/$RES_ID.run"
printf '{"ok":true,"summary":"recovered result","operations":[],"meta":{"provider":"mock","usage":{"prompt_tokens":0,"completion_tokens":0,"total_tokens":0}}}\n' > "$WORK/site/state/jobs/$RES_ID.res"
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$RES_ID"
expect_eq "res-without-done promoted done" "$(json_get "$WORK/body" status)" "done"
expect_eq "res-without-done result preserved" "$(json_get "$WORK/body" result.summary)" "recovered result"
if [ -f "$WORK/site/state/jobs/$RES_ID.run" ]; then fail "recovered res .run not cleaned"; else ok "recovered res .run cleaned"; fi
if grep -q "job_res_recovered $RES_ID" "$WORK/site/state/studio/worker.log"; then ok "res recovery logged"; else fail "res recovery not logged"; fi
# fresh claimed_at must protect against old created_at
FRESH_ID="job_00000000000000cc"
NOW=$(date +%s)
printf '{"id":"%s","prompt":"active","created_at":1,"claimed_at":%s}\n' "$FRESH_ID" "$NOW" > "$WORK/site/state/jobs/$FRESH_ID.run"
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$FRESH_ID"
expect_eq "fresh claimed_at run stays running" "$(json_get "$WORK/body" status)" "running"
if [ -f "$WORK/site/state/jobs/$FRESH_ID.run" ]; then ok "fresh run not recovered"; else fail "fresh run wrongly cleaned"; fi
rm -f "$WORK/site/state/jobs/$FRESH_ID.run"
# done without res -> error missing_res
DONE_ID="job_00000000000000dd"
printf '{"ok":true,"job_id":"%s"}\n' "$DONE_ID" > "$WORK/site/state/jobs/$DONE_ID.done"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$DONE_ID"
expect_eq "done without res status error" "$(json_get "$WORK/body" status)" "error"
expect_eq "done without res error code" "$(json_get "$WORK/body" result.error)" "missing_res"
# stale < timeout is clamped so stale window always exceeds timeout
STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_WORKER_TIMEOUT_MS=1000 STUECK_WORKER_STALE_SEC=1 STUECK_WORKER_ONCE=1 \
    "$BIN" stuck/worker.nina >"$WORK/worker.out" 2>"$WORK/worker.err"
expect_eq "stale clamp worker rc 0" "$?" "0"
if grep -q "worker_start stale_sec=3 timeout_ms=1000" "$WORK/site/state/studio/worker.log"; then ok "stale_sec clamped above timeout"; else fail "stale_sec clamp missing"; tail -5 "$WORK/site/state/studio/worker.log"; fi

echo "== S4.2 compiled worker --contracts=all with mock provider"
post_json "$WORK/cookies.txt" "$CSRF" "http://127.0.0.1:$PORT/admin/api/studio/jobs" "$WORK/p_create.json"
JOBC=$(json_get "$WORK/body" id)
"$BIN" compile stuck/worker.nina -o "$WORK/stueck_worker_bin" >"$WORK/wcompile.out" 2>"$WORK/wcompile.err"
if [ ! -x "$WORK/stueck_worker_bin" ]; then
    fail "compiled worker missing"; cat "$WORK/wcompile.err"
else
    STUECK_DATA="$WORK/site" STUECK_AI_MOCK_FILE="$MOCK/patch_hello.json" STUECK_WORKER_ONCE=1 \
        STUECK_AI_API_KEY="super-secret-key-XYZ" \
        "$WORK/stueck_worker_bin" --contracts=all >"$WORK/cworker.out" 2>"$WORK/cworker.err"
    expect_eq "compiled worker rc 0" "$?" "0"
    if [ -s "$WORK/cworker.err" ]; then fail "compiled worker stderr: $(head -1 "$WORK/cworker.err")"; else ok "compiled worker stderr empty"; fi
    request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs/$JOBC"
    expect_eq "compiled worker job done" "$(json_get "$WORK/body" status)" "done"
    if grep -q "super-secret-key-XYZ" "$WORK/body" "$WORK/site/state/jobs/$JOBC.res" "$WORK/site/state/studio/worker.log"; then fail "API key leaked in result/log"; else ok "API key not leaked in result/log"; fi
fi

echo "== S4.5 admin API security (auth/CSRF/Origin/logout)"
request "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio jobs unauth 401" "$CODE" "401"
request "http://127.0.0.1:$PORT/admin/api/studio/quota"
expect_eq "studio quota unauth 401" "$CODE" "401"
request -H 'Content-Type: application/json' -d '{"prompt":"x"}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio job create unauth 401" "$CODE" "401"
request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{"prompt":"x"}' \
    "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio job create no CSRF 403" "$CODE" "403"
expect_contains "studio no CSRF message" "$WORK/body" 'csrf_invalid'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Origin: https://evil.example' \
    -H 'Content-Type: application/json' -d '{"prompt":"x"}' \
    "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio job create bad Origin 403" "$CODE" "403"
expect_contains "studio bad origin message" "$WORK/body" 'bad_origin'
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"logout check"}' "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio job before logout 200" "$CODE" "200"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
# rollback may 409 depending history; ignored, just ensure CSRF accepted
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -X POST "http://127.0.0.1:$PORT/admin/logout"
expect_eq "logout 303" "$CODE" "303"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/studio/jobs"
expect_eq "studio jobs after logout 401" "$CODE" "401"

echo "== S4.5 per-day quota separate server (limit 1)"
cp -R tests/stuck/site "$WORK/site_quota"
STUECK_DATA="$WORK/site_quota" STUECK_PORT="$QPORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 STUECK_STUDIO_DAILY_JOBS=1 \
"$BIN" stuck/server.nina >"$WORK/qserver.out" 2>"$WORK/qserver.err" &
QPID=$!
if wait_health "$QPORT"; then ok "quota server up"; else fail "quota server start"; fi
request -c "$WORK/qcookies.txt" -H 'Content-Type: application/json' \
    -d '{"user":"admin","password":"stuck-test-pass"}' "http://127.0.0.1:$QPORT/admin/login"
QCSRF=$(json_get "$WORK/body" csrf)
request -b "$WORK/qcookies.txt" -H "X-CSRF-Token: $QCSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"quota one"}' "http://127.0.0.1:$QPORT/admin/api/studio/jobs"
expect_eq "quota first job 200" "$CODE" "200"
request -b "$WORK/qcookies.txt" -H "X-CSRF-Token: $QCSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":"quota two"}' "http://127.0.0.1:$QPORT/admin/api/studio/jobs"
expect_eq "quota second job 429" "$CODE" "429"
expect_contains "quota exceeded error" "$WORK/body" 'quota_exceeded'
request -b "$WORK/qcookies.txt" -H "X-CSRF-Token: $QCSRF" -H 'Content-Type: application/json' \
    -d '{"prompt":""}' "http://127.0.0.1:$QPORT/admin/api/studio/jobs"
expect_eq "quota invalid prompt does not count 400" "$CODE" "400"
request -b "$WORK/qcookies.txt" "http://127.0.0.1:$QPORT/admin/api/studio/quota"
expect_eq "quota used 1 limit 1" "$(json_field "$WORK/body" "(d['quota']['used'], d['quota']['limit'], d['quota']['remaining'])")" "(1, 1, 0)"
kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null; QPID=""
if [ -s "$WORK/qserver.err" ]; then fail "quota server stderr non empty"; else ok "quota server stderr empty"; fi

echo "== contract probe parity + precondition probe (StueckStudio/Worker)"
rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
mkdir -p "$WORK/contracts_site/state/sessions"
printf 'SECRET_SESSION_MARKER\n' > "$WORK/contracts_site/state/sessions/SECRET_SESSION_MARKER"
STUECK_ADMIN_PASSWORD_HASH="SECRET_HASH_MARKER" "$BIN" --contracts=all tests/stuck/contracts/studio_probe.nina >"$WORK/sprobe_all.out" 2>"$WORK/sprobe_all.err"; RC_ALL=$?
rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
mkdir -p "$WORK/contracts_site/state/sessions"
printf 'SECRET_SESSION_MARKER\n' > "$WORK/contracts_site/state/sessions/SECRET_SESSION_MARKER"
STUECK_ADMIN_PASSWORD_HASH="SECRET_HASH_MARKER" "$BIN" --contracts=off tests/stuck/contracts/studio_probe.nina >"$WORK/sprobe_off.out" 2>"$WORK/sprobe_off.err"; RC_OFF=$?
expect_eq "studio probe all rc 0" "$RC_ALL" "0"
expect_eq "studio probe off rc 0" "$RC_OFF" "0"
if cmp -s "$WORK/sprobe_all.out" "$WORK/sprobe_off.out"; then ok "studio probe all/off identical"; else fail "studio probe outputs differ"; fi
rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=all tests/stuck/contracts/studio_precondition.nina >"$WORK/spre_all.out" 2>"$WORK/spre_all.err"; RC_PRE=$?
expect_eq "studio precondition fails 13 under all" "$RC_PRE" "13"
"$BIN" --contracts=off tests/stuck/contracts/studio_precondition.nina >"$WORK/spre_off.out" 2>"$WORK/spre_off.err"; RC_PRE_OFF=$?
if [ "$RC_PRE_OFF" != "13" ]; then ok "studio precondition skipped under off (rc $RC_PRE_OFF)"; else fail "studio precondition still 13 under off"; fi
rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=all tests/stuck/contracts/worker_precondition.nina >"$WORK/wpre_all.out" 2>"$WORK/wpre_all.err"; RC_WPRE=$?
expect_eq "worker precondition fails 13 under all" "$RC_WPRE" "13"
"$BIN" --contracts=off tests/stuck/contracts/worker_precondition.nina >"$WORK/wpre_off.out" 2>"$WORK/wpre_off.err"; RC_WPRE_OFF=$?
if [ "$RC_WPRE_OFF" != "13" ]; then ok "worker precondition skipped under off (rc $RC_WPRE_OFF)"; else fail "worker precondition still 13 under off"; fi
"$BIN" compile tests/stuck/contracts/studio_probe.nina -o "$WORK/studio_probe_bin" >"$WORK/spcompile.out" 2>"$WORK/spcompile.err"
if [ -x "$WORK/studio_probe_bin" ]; then
    rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
    mkdir -p "$WORK/contracts_site/state/sessions"
    printf 'SECRET_SESSION_MARKER\n' > "$WORK/contracts_site/state/sessions/SECRET_SESSION_MARKER"
    STUECK_ADMIN_PASSWORD_HASH="SECRET_HASH_MARKER" "$WORK/studio_probe_bin" --contracts=all >"$WORK/csp_all.out" 2>"$WORK/csp_all.err"; CRC_ALL=$?
    rm -rf "$WORK/contracts_site"; cp -R tests/stuck/site "$WORK/contracts_site"
    mkdir -p "$WORK/contracts_site/state/sessions"
    printf 'SECRET_SESSION_MARKER\n' > "$WORK/contracts_site/state/sessions/SECRET_SESSION_MARKER"
    STUECK_ADMIN_PASSWORD_HASH="SECRET_HASH_MARKER" "$WORK/studio_probe_bin" --contracts=off >"$WORK/csp_off.out" 2>"$WORK/csp_off.err"; CRC_OFF=$?
    expect_eq "compiled studio probe all rc 0" "$CRC_ALL" "0"
    expect_eq "compiled studio probe off rc 0" "$CRC_OFF" "0"
    if cmp -s "$WORK/csp_all.out" "$WORK/csp_off.out"; then ok "compiled studio probe all/off identical"; else fail "compiled studio probe outputs differ"; fi
    if cmp -s "$WORK/sprobe_all.out" "$WORK/csp_all.out"; then ok "compiled studio probe matches interpreter"; else fail "compiled studio probe differs"; fi
else
    fail "studio probe compile failed"; cat "$WORK/spcompile.err"
fi

if [ -s "$WORK/server.err" ]; then fail "main server stderr non empty: $(head -1 "$WORK/server.err")"; else ok "main server stderr empty"; fi

echo
if [ "$FAILS" -eq 0 ]; then
    echo "STUCK STUDIO: TOUT OK"
    exit 0
else
    echo "STUCK STUDIO: $FAILS FAILURE(S)"
    exit 1
fi
