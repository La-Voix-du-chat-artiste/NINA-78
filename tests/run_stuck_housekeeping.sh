#!/bin/sh
# Stück M6 housekeeping/retention gate: snapshots keep-N + CURRENT/history,
# snippet revisions keep-N + live, sessions/rate/previews expiry, finished
# job retention, admin API auth/CSRF/Origin, idempotence, compiled CLI
# --contracts=all, contract probe all/off parity + precondition violation.
set -u
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
BIN="./${SP_BUILD:-build}/NINA-78"
WORK="tmp/stuck_housekeeping_test"
PORT="${STUECK_HOUSEKEEPING_PORT:-18160}"
HASH='pbkdf2$10000$0102030405060708$eb7bbb43ec4db7917b12f6953b674bbf7659e1fca493e4487223e183390e3d1b'
PASS='stuck-test-pass'
FAILS=0
PID=""

fail() { echo "FAIL: $*"; FAILS=$((FAILS + 1)); }
ok() { echo "OK   $*"; }

cleanup() {
    if [ -n "$PID" ]; then
        kill "$PID" 2>/dev/null || true
        wait "$PID" 2>/dev/null || true
    fi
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
expect_file() { if [ "$2" = "yes" ]; then if [ -e "$1" ]; then ok "$3"; else fail "$3 (missing $1)"; fi; else if [ -e "$1" ]; then fail "$3 (unexpected $1)"; else ok "$3"; fi; fi; }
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

rm -rf "$WORK"
mkdir -p "$WORK"
cp -R tests/stuck/site "$WORK/site"
NOW=$(date +%s)

echo "== start housekeeping server"
STUECK_DATA="$WORK/site" STUECK_PORT="$PORT" STUECK_ADMIN_USER=admin \
STUECK_ADMIN_PASSWORD_HASH="$HASH" STUECK_LOGIN_RATE_MAX=100 \
STUECK_STUDIO_DAILY_JOBS=50 \
STUECK_SNAPSHOT_KEEP=3 STUECK_SNIPPET_REV_KEEP=2 STUECK_JOB_KEEP_SEC=60 \
"$BIN" stuck/server.nina >"$WORK/server.out" 2>"$WORK/server.err" &
PID=$!
if ! wait_health "$PORT"; then
    fail "housekeeping server start"
    cat "$WORK/server.err"
    exit 1
fi
ok "server up on :$PORT"

echo "== login + seed 5 snapshot revisions and 4 snippet revisions"
request -c "$WORK/cookies.txt" -H 'Content-Type: application/json' \
    -d "{\"user\":\"admin\",\"password\":\"$PASS\"}" "http://127.0.0.1:$PORT/admin/login"
expect_eq "login 200" "$CODE" "200"
CSRF=$(json_get "$WORK/body" csrf)
if [ -n "$CSRF" ]; then ok "login CSRF"; else fail "login CSRF missing"; fi

i=1
while [ "$i" -le 4 ]; do
    printf '{"title":"Hello HK %s","content":"<h1>Hello HK %s</h1><p>rev</p>","description":"hk","template":"default"}' "$i" "$i" > "$WORK/draft.json"
    request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
        -d @"$WORK/draft.json" "http://127.0.0.1:$PORT/admin/api/pages/hello/draft"
    expect_eq "draft $i 200" "$CODE" "200"
    request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
        -d '{}' "http://127.0.0.1:$PORT/admin/api/pages/hello/publish"
    expect_eq "publish $i 200" "$CODE" "200"
    i=$((i + 1))
done
SNAP_BEFORE=$(find "$WORK/site/snapshots" -mindepth 1 -maxdepth 1 -type d | wc -l | tr -d ' ')
expect_eq "5 snapshots before housekeeping" "$SNAP_BEFORE" "5"

i=1
while [ "$i" -le 4 ]; do
    printf '{"slug":"hk-snip","title":"HK Snip","description":"r","kind":"html","placement":"content_after","priority":10,"active":true,"conditions":{},"code":"<p>snippet rev %s</p>"}' "$i" > "$WORK/snippet.json"
    request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
        -d @"$WORK/snippet.json" "http://127.0.0.1:$PORT/admin/api/snippets"
    expect_eq "snippet save $i 200" "$CODE" "200"
    i=$((i + 1))
done
if [ -d "$WORK/site/snippets/revisions/hk-snip/4" ]; then ok "snippet revisions 1..4 seeded"; else fail "snippet revisions missing"; fi

echo "== seed expired/valid state + old/recent jobs"
python3 - "$WORK/site" "$NOW" <<'PY'
import json, os, sys
root, now = sys.argv[1], int(sys.argv[2])
for d in ("state/sessions", "state/rate", "state/previews", "state/jobs"):
    os.makedirs(os.path.join(root, d), exist_ok=True)
def w(rel, obj):
    with open(os.path.join(root, rel), "w") as f:
        f.write(obj if isinstance(obj, str) else json.dumps(obj) + "\n")
w("state/sessions/expired.json", {"user": "admin", "csrf": "x", "created": 1, "expires": 1})
w("state/sessions/valid.json", {"user": "admin", "csrf": "x", "created": now, "expires": now + 3600})
w("state/rate/old.json", {"start": 1, "count": 9})
w("state/rate/new.json", {"start": now, "count": 1})
w("state/rate/bad.json", "not-json\n")
w("state/previews/old.json", {"slug": "hello", "expires": 1})
w("state/previews/new.json", {"slug": "hello", "expires": now + 3600})
w("state/previews/bad.json", "not-json\n")
w("state/jobs/job_00000000000000a1.done", {"ok": True, "job_id": "job_00000000000000a1", "finished_at": 1})
w("state/jobs/job_00000000000000a1.res", {"ok": True})
w("state/jobs/job_00000000000000a1.cancel", "")
w("state/jobs/job_00000000000000a2.err", {"ok": False, "error": "x", "detail": "y", "job_id": "job_00000000000000a2", "finished_at": 1})
w("state/jobs/job_00000000000000a3.req", {"id": "job_00000000000000a3", "prompt": "queued", "conversation": [], "created_at": 1, "author": "admin", "model": "m"})
w("state/jobs/job_00000000000000a4.done", {"ok": True, "job_id": "job_00000000000000a4", "finished_at": now})
w("state/jobs/job_00000000000000a4.res", {"ok": True})
w("state/jobs/job_00000000000000a5.run", {"id": "job_00000000000000a5", "claimed_at": now})
w("state/jobs/job_00000000000000a5.done", {"ok": True, "job_id": "job_00000000000000a5", "finished_at": 1})
w("state/jobs/job_00000000000000a5.res", {"ok": True})
w("state/jobs/bad.done", {"ok": True, "finished_at": 1})
PY
ok "state/jobs fixtures seeded"

echo "== admin API auth/CSRF/Origin/405"
request -X POST -H 'Content-Type: application/json' -d '{}' "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping unauth 401" "$CODE" "401"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping GET 405" "$CODE" "405"
request -b "$WORK/cookies.txt" -H 'Content-Type: application/json' -d '{}' "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping missing CSRF 403" "$CODE" "403"
expect_contains_csrf=$(grep -c 'csrf_invalid' "$WORK/body" 2>/dev/null || true)
if [ "$expect_contains_csrf" -ge 1 ]; then ok "housekeeping missing CSRF error"; else fail "housekeeping missing CSRF error"; fi
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Origin: https://evil.example' \
    -H 'Content-Type: application/json' -d '{}' "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping bad Origin 403" "$CODE" "403"

echo "== first housekeeping via admin API"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping POST 200" "$CODE" "200"
expect_eq "sessions cleaned" "$(json_get "$WORK/body" sessions)" "1"
expect_eq "rate cleaned" "$(json_get "$WORK/body" rate)" "2"
expect_eq "previews cleaned" "$(json_get "$WORK/body" previews)" "2"
expect_eq "jobs cleaned" "$(json_get "$WORK/body" jobs)" "2"
expect_eq "snapshots cleaned" "$(json_get "$WORK/body" snapshots)" "2"
expect_eq "snippet revisions cleaned" "$(json_get "$WORK/body" snippet_revisions)" "2"
expect_eq "summary snapshot_keep" "$(json_get "$WORK/body" snapshot_keep)" "3"
expect_eq "summary snippet_rev_keep" "$(json_get "$WORK/body" snippet_rev_keep)" "2"
expect_eq "summary job_keep_sec" "$(json_get "$WORK/body" job_keep_sec)" "60"
expect_eq "summary ok" "$(json_get "$WORK/body" ok)" "True"

SNAP_AFTER=$(find "$WORK/site/snapshots" -mindepth 1 -maxdepth 1 -type d | wc -l | tr -d ' ')
expect_eq "snapshot dirs kept 3" "$SNAP_AFTER" "3"
HIST_LINES=$(wc -l < "$WORK/site/state/history" | tr -d ' ')
expect_eq "history kept 3" "$HIST_LINES" "3"
CUR=$(tr -d '[:space:]' < "$WORK/site/CURRENT")
expect_file "$WORK/site/snapshots/$CUR" yes "CURRENT snapshot kept"
request "http://127.0.0.1:$PORT/hello"
expect_eq "live page still 200 after prune" "$CODE" "200"
expect_contains_hk=$(grep -c 'Hello HK 4' "$WORK/body" 2>/dev/null || true)
if [ "$expect_contains_hk" -ge 1 ]; then ok "current page content intact"; else fail "current page content altered"; fi
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/rollback"
expect_eq "rollback to previous kept rev 200" "$CODE" "200"
NEWCUR=$(tr -d '[:space:]' < "$WORK/site/CURRENT")
if [ "$NEWCUR" != "$CUR" ] && [ -d "$WORK/site/snapshots/$NEWCUR" ]; then ok "rollback target is a kept snapshot"; else fail "rollback target missing ($NEWCUR)"; fi
request "http://127.0.0.1:$PORT/hello"
if grep -q 'Hello HK 3' "$WORK/body"; then ok "rollback serves previous kept revision"; else fail "rollback content wrong"; fi

SREVS=$(ls -1 "$WORK/site/snippets/revisions/hk-snip" 2>/dev/null | tr '\n' ' ')
expect_eq "snippet revision dirs 3 4 kept" "$SREVS" "3 4 "
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hk-snip/revisions"
REVCOUNT=$(python3 - "$WORK/body" <<'PY'
import json, sys
d = json.load(open(sys.argv[1]))
print(len(d.get("revisions", [])))
PY
)
expect_eq "snippet revisions API count 2" "$REVCOUNT" "2"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/snippets/hk-snip"
if grep -q 'snippet rev 4' "$WORK/body"; then ok "live snippet revision kept"; else fail "live snippet content changed"; fi

expect_file "$WORK/site/state/sessions/expired.json" no "expired session removed"
expect_file "$WORK/site/state/sessions/valid.json" yes "valid session kept"
request -b "$WORK/cookies.txt" "http://127.0.0.1:$PORT/admin/api/session"
expect_eq "admin session still valid" "$CODE" "200"
expect_file "$WORK/site/state/rate/old.json" no "old rate counter removed"
expect_file "$WORK/site/state/rate/bad.json" no "corrupt rate counter removed"
expect_file "$WORK/site/state/rate/new.json" yes "recent rate counter kept"
expect_file "$WORK/site/state/previews/old.json" no "expired preview removed"
expect_file "$WORK/site/state/previews/bad.json" no "corrupt preview removed"
expect_file "$WORK/site/state/previews/new.json" yes "valid preview kept"

expect_file "$WORK/site/state/jobs/job_00000000000000a1.done" no "old done removed"
expect_file "$WORK/site/state/jobs/job_00000000000000a1.res" no "old res removed"
expect_file "$WORK/site/state/jobs/job_00000000000000a1.cancel" no "old cancel removed"
expect_file "$WORK/site/state/jobs/job_00000000000000a2.err" no "old err removed"
expect_file "$WORK/site/state/jobs/job_00000000000000a3.req" yes "queued req kept"
expect_file "$WORK/site/state/jobs/job_00000000000000a4.done" yes "recent done kept"
expect_file "$WORK/site/state/jobs/job_00000000000000a4.res" yes "recent res kept"
expect_file "$WORK/site/state/jobs/job_00000000000000a5.run" yes "running run kept"
expect_file "$WORK/site/state/jobs/job_00000000000000a5.done" yes "running done kept"
expect_file "$WORK/site/state/jobs/bad.done" yes "invalid job name kept"
if grep -q 'housekeeping sessions=1 rate=2 previews=2 jobs=2 snapshots=2 snippet_revisions=2' "$WORK/site/state/audit.log"; then
    ok "audit housekeeping line"
else
    fail "audit housekeeping line missing"
fi

echo "== second housekeeping is idempotent"
request -b "$WORK/cookies.txt" -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
    -d '{}' "http://127.0.0.1:$PORT/admin/api/housekeeping"
expect_eq "housekeeping second POST 200" "$CODE" "200"
for k in sessions rate previews jobs snapshots snippet_revisions; do
    expect_eq "idempotent $k" "$(json_get "$WORK/body" "$k")" "0"
done

echo "== compiled CLI --contracts=all"
mkdir -p "$WORK/cli_site"
cp -R tests/stuck/site/. "$WORK/cli_site/"
"$BIN" compile stuck/housekeeping.nina -o "$WORK/stueck-housekeeping" >"$WORK/compile.out" 2>"$WORK/compile.err"
if [ -x "$WORK/stueck-housekeeping" ]; then ok "housekeeping CLI compiled"; else fail "housekeeping CLI compile"; cat "$WORK/compile.err"; fi
STUECK_DATA="$WORK/cli_site" STUECK_SNAPSHOT_KEEP=2 STUECK_SNIPPET_REV_KEEP=3 STUECK_JOB_KEEP_SEC=0 \
"$WORK/stueck-housekeeping" --contracts=all >"$WORK/cli.out" 2>"$WORK/cli.err"
expect_eq "CLI exit 0" "$?" "0"
if grep -q '"ok":true' "$WORK/cli.out" && grep -q '"snapshot_keep":2' "$WORK/cli.out" && grep -q '"snippet_rev_keep":3' "$WORK/cli.out"; then
    ok "CLI JSON summary"
else
    fail "CLI JSON summary: $(cat "$WORK/cli.out") $(cat "$WORK/cli.err")"
fi
if [ -s "$WORK/cli.err" ]; then fail "CLI stderr non empty"; else ok "CLI stderr empty"; fi

echo "== contract probe all/off parity + precondition violation"
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
STUECK_SNAPSHOT_KEEP=4 STUECK_SNIPPET_REV_KEEP=3 STUECK_JOB_KEEP_SEC=30 \
"$BIN" --contracts=all tests/stuck/contracts/housekeeping_probe.nina >"$WORK/hk_all.out" 2>"$WORK/hk_all.err"
RC_ALL=$?
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
STUECK_SNAPSHOT_KEEP=4 STUECK_SNIPPET_REV_KEEP=3 STUECK_JOB_KEEP_SEC=30 \
"$BIN" --contracts=off tests/stuck/contracts/housekeeping_probe.nina >"$WORK/hk_off.out" 2>"$WORK/hk_off.err"
RC_OFF=$?
if [ "$RC_ALL" -eq 0 ] && [ "$RC_OFF" -eq 0 ]; then ok "probe all/off rc 0"; else fail "probe all/off rc=$RC_ALL/$RC_OFF"; fi
if cmp -s "$WORK/hk_all.out" "$WORK/hk_off.out"; then ok "probe all/off outputs identical"; else fail "probe all/off differ"; fi
"$BIN" compile tests/stuck/contracts/housekeeping_probe.nina -o "$WORK/hk_probe_bin" >"$WORK/hk_compile.out" 2>"$WORK/hk_compile.err"
if [ -x "$WORK/hk_probe_bin" ]; then
    rm -rf "$WORK/contracts_site"
    cp -R tests/stuck/site "$WORK/contracts_site"
    STUECK_SNAPSHOT_KEEP=4 STUECK_SNIPPET_REV_KEEP=3 STUECK_JOB_KEEP_SEC=30 \
    "$WORK/hk_probe_bin" --contracts=all >"$WORK/hk_c_all.out" 2>"$WORK/hk_c_all.err"
    CRC_ALL=$?
    rm -rf "$WORK/contracts_site"
    cp -R tests/stuck/site "$WORK/contracts_site"
    STUECK_SNAPSHOT_KEEP=4 STUECK_SNIPPET_REV_KEEP=3 STUECK_JOB_KEEP_SEC=30 \
    "$WORK/hk_probe_bin" --contracts=off >"$WORK/hk_c_off.out" 2>"$WORK/hk_c_off.err"
    CRC_OFF=$?
    if [ "$CRC_ALL" -eq 0 ] && [ "$CRC_OFF" -eq 0 ] && cmp -s "$WORK/hk_all.out" "$WORK/hk_c_all.out" && cmp -s "$WORK/hk_c_all.out" "$WORK/hk_c_off.out"; then
        ok "compiled probe all/off identical to interpreter"
    else
        fail "compiled probe mismatch rc=$CRC_ALL/$CRC_OFF"
    fi
else
    fail "probe compile failed"
fi
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=all tests/stuck/contracts/housekeeping_precondition.nina >"$WORK/hk_pre_all.out" 2>"$WORK/hk_pre_all.err"
PRE_ALL=$?
rm -rf "$WORK/contracts_site"
cp -R tests/stuck/site "$WORK/contracts_site"
"$BIN" --contracts=off tests/stuck/contracts/housekeeping_precondition.nina >"$WORK/hk_pre_off.out" 2>"$WORK/hk_pre_off.err"
PRE_OFF=$?
if [ "$PRE_ALL" -eq 13 ] && grep -q 'SP_ERR_PRECONDITION' "$WORK/hk_pre_all.err"; then ok "precondition all rc 13"; else fail "precondition all rc=$PRE_ALL"; fi
if [ "$PRE_OFF" -eq 0 ] && grep -q '^false$' "$WORK/hk_pre_off.out"; then ok "precondition off skipped"; else fail "precondition off rc=$PRE_OFF"; fi

echo "== server stderr empty"
if [ -s "$WORK/server.err" ]; then fail "server stderr non empty: $(head -1 "$WORK/server.err")"; else ok "server stderr empty"; fi

echo
if [ "$FAILS" -eq 0 ]; then
    echo "STUCK HOUSEKEEPING: TOUT OK"
    exit 0
else
    echo "STUCK HOUSEKEEPING: $FAILS FAILURE(S)"
    exit 1
fi
