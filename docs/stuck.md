# Stück — runtime, admin and operations (M2 Core + M3 Snippets + M4 Studio + M5 Hardening + M6 Housekeeping)

**Status:** M2 Stück Core, M3 Stück Snippets (front-end `html`/`css`/`js`),
M4 Stück Studio (jobs/worker/patch workspace/preview/publish/rollback),
M5 hardening/deployment templates/security gate and M6 housekeeping/
retention implemented on branch `Stück`; `nina` snippets remain gated (M3.4
non-claim). See `plans/STUCK_CODING_PLAN.md` and
`plans/STUCK_M6_HOUSEKEEPING_CODING_PLAN.md`. Screenshots:
`assets/stuck/*.png` (README).
**Reference model:** WordPress replacement on Regal/NINA-78, self-contained
(no WordPress/WPCode/Base44 dependency).

## 1. Quick start

Fixture site: `tests/stuck/site` (pages `home`, `hello`, `about`, default
template, CSS asset). Copy it to scratch and run:

```
mkdir -p tmp/stuck_test
cp -R tests/stuck/site tmp/stuck_test/site
HASH=$(cat tests/stuck/admin.hash.example)
STUECK_DATA=tmp/stuck_test/site STUECK_PORT=18081 \
STUECK_ADMIN_USER=admin STUECK_ADMIN_PASSWORD_HASH="$HASH" \
./build/NINA-78 stuck/server.nina
```

Compiled service (must pass `--contracts=all`, D13):

```
./build/NINA-78 compile stuck/server.nina -o tmp/stuck_test/stueck
STUECK_DATA=tmp/stuck_test/site STUECK_PORT=18081 \
STUECK_ADMIN_USER=admin STUECK_ADMIN_PASSWORD_HASH="$HASH" \
tmp/stuck_test/stueck --contracts=all
```

Compiled binaries read the top-level `require` files (`examples/regal.rb`,
`stuck/lib/*.nina`) from the working directory at runtime (Phase 0 E3);
start them from the repository/runtime root.

### Environment variables

| Variable | Default | Meaning |
|---|---|---|
| `STUECK_DATA` | `./site` | Site data root (site files, snapshots, state) |
| `STUECK_PORT` | `8080` | TCP listen port (1..65535) |
| `STUECK_ADMIN_USER` | `admin` | Single admin login |
| `STUECK_ADMIN_PASSWORD_HASH` | (empty = login disabled) | `pbkdf2$<iter>$<salt_hex>$<dk_hex>` produced by `hash_password`; fixture uses 10000 iterations for fast tests, production should use `hash_password` (600k iterations) |
| `STUECK_LOGIN_RATE_MAX` | `5` | Max failed logins per IP per window (approximate counters) |
| `STUECK_SESSION_TTL` | `3600` | Session lifetime seconds |
| `STUECK_COOKIE_SECURE` | `0`/unset | `1` adds `Secure` to `stueck_session` cookie (set behind HTTPS/proxy) |
| `STUECK_SAFE_MODE` | `0`/unset | `1` disables all snippet injection while site/admin stay up (also toggleable in admin API, persisted at `state/safe_mode`) |
| `STUECK_STUDIO_DAILY_JOBS` | `50` | Max Studio jobs created per UTC day (1..10000, `state/studio/quota/day-<n>.json`) |
| `STUECK_STUDIO_PREVIEW_TTL` | `900` | Studio draft preview token TTL seconds (1..86400) |
| `STUECK_SNAPSHOT_KEEP` | `50` | Housekeeping snapshot retention: keep CURRENT + newest N history snapshots (2..10000; invalid ignored) |
| `STUECK_SNIPPET_REV_KEEP` | `50` | Housekeeping snippet revision retention per slug, always keeping the live revision (1..10000) |
| `STUECK_JOB_KEEP_SEC` | `604800` | Housekeeping finished Studio job artifact retention seconds (`0` disables job cleanup; 0..31536000) |
| `STUECK_WORKER_TIMEOUT_MS` | `15000` | Worker wall-clock/provider timeout per job (1..3600000) |
| `STUECK_WORKER_STALE_SEC` | `300` | Stale `.run` recovery threshold seconds (clamped so `stale_sec * 1000 > timeout_ms`) |
| `STUECK_WORKER_ONCE` | `0`/unset | `1`: drain currently queued jobs then exit (tests/supervisor loops) |
| `STUECK_WORKER_MAX_JOBS` | `0` | `0` unlimited; stop after N processed jobs |
| `STUECK_WORKER_POLL_MS` | `100` | Idle worker poll sleep (0..60000) |
| `STUECK_AI_BASE_URL` | unset | Full OpenAI-compatible HTTP(S) endpoint for worker provider calls (`POST` JSON, non-streaming) |
| `STUECK_AI_MODEL` | `stueck-model` | Model name sent to provider |
| `STUECK_AI_API_KEY` | unset | Bearer token sent to provider; never logged or returned |
| `STUECK_AI_MOCK_FILE` / `STUECK_AI_MOCK` | unset | Path to deterministic provider fixture JSON (no network); mock mode |
| `STUECK_AI_MOCK_DELAY_MS` | `0` | Mock provider artificial delay (timeout tests) |
| `NINA78_HTTP_CA` | unset | CA file override for `http_request` HTTPS (worker provider adapter) |

Routes and admin API use `http://127.0.0.1:18081` in local tests. In
production put Stück behind a TLS reverse proxy (Caddy template in M5),
set `STUECK_COOKIE_SECURE=1`, and allowlist `/admin`.

## 2. Routes (M2)

| Route | Methods | Behaviour |
|---|---|---|
| `/health` | GET/HEAD | JSON `{"ok":true,"service":"stueck","rev":"…"}` |
| `/` | GET/HEAD | Home page (config `home`, default `home`) |
| `/<slug>` | GET/HEAD | Published page from current snapshot |
| `/sitemap.xml` | GET/HEAD | XML sitemap of current snapshot pages |
| `/robots.txt` | GET/HEAD | Config `robots` or default with `Sitemap:` |
| `/assets/<path>` | GET/HEAD | File in `site/assets/`, traversal/realpath checked, MIME + ETag |
| `/preview/<token>/<path>` | GET/HEAD | Read-only preview (page draft or Studio workspace), 256-bit token hashed with expiry (15 min, revocable), CSP sandbox, no-store, noindex, no admin cookie |
| `/admin/login` | GET/POST | Login form or JSON/form credentials, rate-limited |
| `/admin` | GET | Dashboard shell (auth cookie required, else 303 to login); links Pages/Snippets/Studio/Settings/Safe mode; CSP |
| `/admin/studio` | GET | Stück Studio UI (auth required, else 303 login); prompt/conversation, patch proposal, apply/preview iframe/publish/rollback, quota/errors; CSP `self` |
| `/admin/logout` | POST | CSRF + Origin checked; destroys session, clears cookie |
| `/admin/assets/admin.css`, `admin.js` | GET/HEAD | Local admin static assets (no CDN) |
| `/admin/api/…` | GET/POST/DELETE | JSON API, session cookie required; mutations require `X-CSRF-Token` and Origin check |

Status codes mapped: 200/201/204/301/302/303/304/400/401/403/404/405/
408/409/413/415/417/429/431/500/501. HTTP/1.1 keeps browsers working by
answering with `Connection: close` and one request per connection actor
(`@keep_alive_max = 1`): a browser reuses connections across admin assets and
API calls, and chaining several routes in one actor message exhausted the
Regal 100 000-step message budget, killing the server process. Request parsing uses `http_read_request`
(max head 16 KiB, max body 64 KiB, read timeout 5000 ms); malformed,
oversized, chunked (501) and `Expect` (417) inputs produce error responses
without crashing the actor/server.

### Page rendering and SEO

Page metadata `site/snapshots/<rev>/pages/<slug>.json`:
`{"slug","title","description","template","canonical","og_image",...}`.
Content is `pages/<slug>.html`. Layout slots replaced in
`templates/<template>.html` (fallback `templates/default.html`, then a
built-in minimal layout):

`{{title}}`, `{{meta}}`, `{{snippets_head}}`, `{{body_start}}`,
`{{content}}`, `{{content_before}}`, `{{content_after}}`,
`{{snippets_body_end}}`. Slot substitution is single-pass: snippet code
containing `{{...}}` placeholders is inserted verbatim and never rescanned
as layout template text.

`{{meta}}` contains escaped description, `<link rel="canonical">`,
OpenGraph `og:title`, `og:description`, `og:url`, `og:type`, optional
`og:image`. Pages get `ETag` (SHA-256 of HTML), `Cache-Control: public,
max-age=60`, and `304` on matching `If-None-Match`. 404 uses
`templates/404.html` or the default layout with `noindex`. Dynamic values
are escaped with `html_escape`.

## 2bis. Stück Snippets (M3)

Front-end snippets (`html`/`css`/`js`) are file-backed under
`STUECK_DATA/snippets/` and read live per request (an edit/toggle is visible
immediately on the next request; no publish snapshot needed).

### Model and validation

Live record `snippets/<slug>.json`:
`slug`, `title`, `description`, `kind` (`html`/`css`/`js`), `placement`
(`head`/`body_start`/`body_end`/`content_before`/`content_after`/
`shortcode`), `conditions`, `priority` (`-1000..1000`, default 10),
`active` (boolean), `author`, `revision`, `source_hash` (SHA-256 of code),
`created_at`, `updated_at`, `validation` (`{ok, errors, warnings}`). Code
lives in the sibling `<slug>.<html|css|js>` file; every save writes a full
copy under `snippets/revisions/<slug>/<rev>/meta.json` and
`<slug>.<ext>` (restore creates a new revision; it never mutates history).

Validation caps: slug `[a-z0-9-]{1,64}`, title ≤ 200, description ≤ 1000,
code ≤ 64 KiB, conditions ≤ 16 rules. CSS checks balanced braces
(quote/comment aware); JS checks balanced `()[]{}` (string/comment aware);
HTML warns on `<script>` tags. `kind: "nina"` is rejected with
`validation_failed` because gate M3.4 is not cleared. Failed saves leave
the live snippet untouched (last-known-good) and append the reason to
`state/snippet_errors.log`.

`conditions` object: `{"mode": "all"|"any", "match_all": bool,
"match_any": bool, "rules": [{"type": "...", "value": "..."}]}`. Modes are
equivalent spellings (default all); rules: `path_equals`, `path_prefix`,
`path_glob` (simple `*`/`?`), `page_slug`, `auth` (`admin`/`anonymous`),
`query_has` (raw query key, decoded, empty value matches). Empty/missing
rules match every request. Public requests are `anonymous`; an admin
session cookie upgrades the context to `auth: admin` on public pages.

### Rendering and safe mode

Matched snippets are active snippets whose conditions match the request
context, sorted by descending `priority` then ascending `slug`. Placement:
`head` → `{{snippets_head}}`, `body_start` → `{{body_start}}`,
`content_before`/`content_after` inside `<main>`, `body_end` →
`{{snippets_body_end}}`, `shortcode` registered for tokens
`[[stueck:<slug>]]` in page content and layout templates (single-pass
replacement, no recursive expansion). `html` is injected raw; `css` in
`<style data-stueck-snippet="<slug>">`; `js` in
`<script data-stueck-snippet="<slug>">`. With safe mode enabled
(`STUECK_SAFE_MODE=1` or `state/safe_mode` via admin API) no snippet is
matched/injected; pages, assets, preview and admin stay up.

### Admin API (M3 additions)

All endpoints require the admin session cookie; POST/DELETE require
`X-CSRF-Token` and an Origin check when `Origin` is present. Errors use
`{"ok":false,"error":"…"}`; validation errors include `errors`/`warnings`.

| Endpoint | Method | Description |
|---|---|---|
| `/admin/api/snippets` | GET | List live snippet metadata + `safe_mode` |
| `/admin/api/snippets` | POST | Validate + save (create/edit) `{slug,title,description,kind,placement,conditions,priority,active,code}`; returns `meta`, `validation` |
| `/admin/api/snippets/<slug>` | GET | Live metadata + code (`404 snippet_not_found`) |
| `/admin/api/snippets/<slug>` | DELETE | Delete live files; revisions kept |
| `/admin/api/snippets/<slug>/toggle` | POST | `{"active": bool}` |
| `/admin/api/snippets/<slug>/revisions` | GET | Revisions newest first |
| `/admin/api/snippets/<slug>/revisions/<rev>` | GET | One revision meta + code |
| `/admin/api/snippets/<slug>/diff?from=<a>&to=<b>` | GET | Text diff between two revisions |
| `/admin/api/snippets/<slug>/restore` | POST | `{"rev": n}` → new revision with restored content |
| `/admin/api/snippets/preview` | POST | Draft preview if `code` is supplied (validated, not saved), else live snippet by `slug`; returns standalone HTML |
| `/admin/api/snippets/export` | GET | JSON bundle `{ok,version,exported_at,snippets:[{meta,code}]}` |
| `/admin/api/snippets/import` | POST | Import bundle; validates each item, returns `imported`, `errors`, `imported_count` |
| `/admin/api/snippets/debug?path=&slug=&auth=&q=` | GET | Matched snippets for a synthetic request context |
| `/admin/api/snippets/errors` | GET | Contents of `state/snippet_errors.log` |
| `/admin/api/safe-mode` | GET/POST | Read / set `{"enabled": bool}` (persisted + audited) |

The admin dashboard (`/admin`) includes a local, CSP-safe snippets UI
(list/filter, create/edit textarea, toggle/delete, revisions/view/diff/
restore, draft preview, export/import textareas, error log, safe-mode
toggle). `stuck/admin/admin.js` uses only same-origin fetch with the CSRF
meta token.

## 2ter. Stück Studio (M4)

### Jobs and worker protocol

Jobs are files under `STUECK_DATA/state/jobs/`:

1. `POST /admin/api/studio/jobs` validates prompt (≤ 4000 bytes), optional
   bounded `conversation` (≤ 20 turns, role `user|assistant`, total ≤ 4×
   prompt cap), takes one per-day quota unit atomically, writes
   `<job_id>.req` JSON (`id`, `prompt`, `conversation`, `created_at`,
   `author`, `model`) and appends a line to `state/studio/history.jsonl`.
2. Worker (`stuck/worker.nina`, `StuckWorker`) claims with atomic
   `rename(<id>.req, <id>.run)` (single-winner; multi-worker safe), checks
   `<id>.cancel`, enforces `STUECK_WORKER_TIMEOUT_MS`, and writes
   `<id>.res` atomically (temp + rename) then `<id>.done` last. Failures
   write `<id>.err` JSON `{"ok":false,"error":...}`. `.req`/`.run` are
   removed after completion. Status derivation: `.done`+`.res` → `done`;
   `.err` → `error` or `cancelled` (if error `cancelled`); `.cancel` →
   `cancelled`; `.run` → `running`; `.req` → `queued`.
3. Stale `.run` recovery: on worker start, `.run` files without `.err`/
   `.done` are recovered to `.err` with `cancelled` (if `.cancel`) or
   `stale_run_recovered` when older than `STUECK_WORKER_STALE_SEC` (or
   unreadable). Worker logs `state/studio/worker.log`; jobs/usage counters
   are `state/studio/quota/day-<n>.json` and `state/studio/usage/day-<n>.json`.
4. `GET /admin/api/studio/jobs/<id>` returns `{"ok":true,"id","status",
   "result": <raw parsed .res/.err or null>}`. No auto-publish: a done job
   is only a proposal until explicitly applied/published.
5. `stuck/worker.nina` supports `STUECK_WORKER_ONCE=1` (drain then exit) and
   `STUECK_WORKER_MAX_JOBS=N`; production runs it under a supervisor
   (`Restart=always`, e.g. systemd) to restart after crashes.
6. Worker MVP hardening (`STUCK_WORKER_MVP_DISCOVERY.md`,
   `plans/STUCK_WORKER_MVP_CODING_PLAN.md`,
   `docs/stuck_worker_contracts.md`): after claim the worker rewrites `.run`
   with `claimed_at`; stale recovery prefers `claimed_at` over queue
   `created_at`; a valid `.res` without `.done` is promoted to `.done`
   (`recovered:true`, usage recorded) instead of being re-run or marked
   stale; `.done` without `.res` reports `error/missing_res`;
   `STUECK_WORKER_STALE_SEC * 1000 > STUECK_WORKER_TIMEOUT_MS` is enforced
   by invariant/clamp. Supervisor unit template:
   `stuck/deploy/stueck-worker.service` (`WorkingDirectory=/opt/stueck`,
   `EnvironmentFile=/etc/stueck/stueck-worker.env`, `ExecStart=...
   --contracts=all`, `Restart=always`, hardening); env template:
   `stuck/deploy/stueck-worker.env.example`. Worker contract failures exit
   the process and are contained/restarted by the supervisor; no streaming/
   SSE, no queue leases beyond atomic rename + stale recovery, no retries.

### Provider adapter

`StueckWorker` builds a bounded OpenAI-compatible request
(`{"model", "messages":[system,user], "stream":false}`) with a site context
(snapshot page slugs/titles/descriptions, template names, live snippet
metadata) capped at 12 KiB, previous conversation turns, and the user
prompt. Site context is explicitly delimited as untrusted data and never
includes `state/`, sessions, previews, password hashes or API keys. The
model is instructed to return only a JSON patch object.

- **Mock mode** (`STUECK_AI_MOCK_FILE`/`STUECK_AI_MOCK`): read a fixture JSON
  file (direct patch object, `{"patch":...}`, or OpenAI-like
  `choices[0].message.content` with optional markdown fences). No network;
  used by tests.
- **HTTP mode** (`STUECK_AI_BASE_URL`): non-streaming `POST` JSON via
  `http_request` with `Authorization: Bearer` when `STUECK_AI_API_KEY` is
  set, timeout bounded by the job deadline. `https://` needs the
  `NINA78_TLS=1` build and certificate verification (`NINA78_HTTP_CA`
  override available); real HTTPS provider calls therefore require the TLS
  build (W1 choice: no sidecar), while tests use mock fixture mode without
  network; without TLS the request returns a `provider_error`. Provider errors/status/non-JSON responses become `.err`
  codes (`provider_unconfigured`, `provider_error`, `provider_http`,
  `bad_provider_response`, `bad_patch_json`, `bad_patch_shape`).
- `.res` records `{ok, summary, operations, meta:{job_id, provider, model,
  usage, prompt_chars, response_chars, duration_ms}}`; provider `usage`
  tokens (or zeroes when absent) are accumulated in the daily usage file.
  API keys and full prompts are not written to worker logs/audit.

### Patch schema, workspace drafts, preview, publish/rollback

Patch: `{"summary": string, "operations": [{"op":
"create|update|delete", "path": "...", "content": string}]}`.

- Allowlisted roots only: `pages/<slug>.json|.html`,
  `templates/<name>.html`, `snippets/<slug>.json|.html|.css|.js`. Rejected:
  absolute paths, `..`, backslashes/NUL, extra path segments, `state/`,
  `config.json`, `snippets/*.nina` (`nina_snippet_rejected`), unknown roots/
  extensions, > 32 operations, duplicate paths, > 1 MiB per op, > 2 MiB
  total. Content body is still capped by the HTTP request limit (64 KiB).
- `POST /admin/api/studio/apply` accepts `{"job_id", "selected_paths"?,
  "draft_id"?}` (or explicit `{"summary","operations","selected_paths"?,
  "draft_id"?}` for direct patches/tests). It validates everything before
  writing, then creates/reuses a workspace `state/drafts/<ws_id>/` with
  `meta.json` (`files`, `deletes`, summary, job id, base rev, status) and
  `files/<allowlisted path>`; selected operations only mutate the draft.
  Failed validation returns 400/413 and leaves live and workspace untouched.
- Studio preview: `POST /admin/api/studio/preview {"draft_id","slug"?}`
  returns a 256-bit token (only SHA-256 stored in `state/previews/`), URL
  `/preview/<token>/` or `/preview/<token>/<slug>`, expiry (default 900 s).
  `GET /preview/<token>/<slug>` renders a read-only page with workspace
  overlay for pages/templates/snippets (only `/` or `/<valid-slug>`
  accepted; traversal/non-allowlisted paths 404), headers `Cache-Control:
  no-store`, `X-Robots-Tag: noindex`, CSP `sandbox` + `frame-ancestors
  'self'`, no admin cookie/context. `POST
  /admin/api/studio/preview/revoke {"token"}` revokes explicitly; expired
  tokens are deleted on lookup.
- `POST /admin/api/studio/publish {"draft_id"}` validates all workspace
  page meta/html, template HTML and snippet docs (code-only snippet edits
  reuse live metadata; `kind: nina` rejected), then under short
  `state/publish.lock`: creates one new snapshot (copies current, applies
  workspace page/template writes and deletes, writes manifest, atomically
  updates `CURRENT`/history), saves/deletes validated snippets live, audits
  `studio_publish`, marks workspace published. Any validation error returns
  400 with `errors` and writes nothing.
- Rollback: existing `POST /admin/api/rollback {}` atomically points
  `CURRENT` to the previous snapshot, restoring published pages/templates;
  snippet live files are reverted through snippet revision restore (a
  snapshot rollback does not undo snippet edits — documented limitation).

### Studio admin API additions (all admin-session protected; POST/DELETE need CSRF/Origin)

| Endpoint | Method | Description |
|---|---|---|
| `/admin/api/studio/quota` | GET | `{ok, quota:{day,used,limit,remaining}}` |
| `/admin/api/studio/jobs` | GET/POST | List jobs / create job `{prompt, conversation?}` (429 `quota_exceeded`) |
| `/admin/api/studio/jobs/<id>` | GET | Poll job status + pass-through result/error |
| `/admin/api/studio/jobs/<id>/cancel` | POST | Write `.cancel` marker; returns cancelled/finished status |
| `/admin/api/studio/apply` | POST | Validate + apply job/selected ops to workspace draft |
| `/admin/api/studio/drafts/<id>` | GET | Workspace metadata + files content |
| `/admin/api/studio/preview` | POST | Create Studio preview token/url |
| `/admin/api/studio/preview/revoke` | POST | Revoke preview token |
| `/admin/api/studio/publish` | POST | Validate + atomic publish workspace |
| `/admin/api/rollback` | POST | Existing snapshot rollback (previous or explicit `{rev}`) |

`/admin/studio` serves a local CSP-safe UI (`stuck/admin/studio.js`):
prompt textarea/chat display, job polling with CSRF header, proposed patch
list/content (rendered with `textContent`, never `innerHTML`), apply/new
draft, preview iframe (`sandbox="allow-same-origin"`), publish/rollback,
quota and error/status regions. Dashboard links to `/admin/studio`.

## 3. Admin API

All `/admin/api/*` require the `stueck_session` cookie (`HttpOnly;
SameSite=Lax; Path=/admin`; `Secure` if configured). Mutating methods
(POST) additionally require `X-CSRF-Token` equal to the session CSRF token
and, when `Origin` is present, an Origin matching `Host`. Errors use the
JSON envelope `{"ok":false,"error":"…"}`.

| Endpoint | Method | Description |
|---|---|---|
| `/admin/api/session` | GET | `{"ok":true,"user","csrf","expires","rev","safe_mode"}` |
| `/admin/api/housekeeping` | POST | Run M6 housekeeping/retention now (session + CSRF + Origin); returns summary JSON and appends `housekeeping` audit line; GET → 405 |
| `/admin/api/pages` | GET | List published pages + drafts (`has_draft`) |
| `/admin/api/pages/<slug>` | GET | Meta + content (`source` = `live` or `draft`) |
| `/admin/api/pages/<slug>/draft` | POST | Save draft JSON `{title, content, description?, template?, canonical?, og_image?}`; validates slug/title/content size (≤ 1 MiB) |
| `/admin/api/pages/<slug>/publish` | POST | Publish draft: short `file_lock`, new snapshot copied from current, page files atomic, manifest hashes, `CURRENT` atomic, history, audit |
| `/admin/api/rollback` | POST | Body `{}` → previous revision in history, or `{"rev":"…"}` explicit; rewrites `CURRENT` atomically |
| `/admin/api/preview` | POST | Body `{"slug":"…"}` → `{"ok":true,"token","url","expires"}` |
| `/admin/api/revisions/<slug>` | GET | History revisions with `current` and `has_page` flags |

Login (`POST /admin/login`) accepts form fields `user`/`password` or JSON
`{"user","password"}`. Form success → 303 `/admin` + `Set-Cookie`; JSON
success → `{"ok":true,"user","csrf","expires"}` + `Set-Cookie`. Wrong
credentials → 401; after `STUECK_LOGIN_RATE_MAX` failures in the 60 s
window → 429 (approximate per-IP counter files written atomically, no
`file_lock` in server path).

## 4. Data layout (`STUECK_DATA`)

```
site/
  config.json                  # title, home, base_url, description, robots
  pages/<slug>.json|.html      # seed pages used at first boot
  templates/*.html             # seed templates
  assets/...                   # served live, outside snapshots
  snippets/<slug>.json|<html|css|js>  # live M3 snippets (read per request)
  snippets/revisions/<slug>/<rev>/meta.json + code file # full history
  CURRENT                      # atomic pointer: current revision id
  snapshots/<rev>/
    pages/<slug>.json|.html    # published state (read by public routes)
    templates/*.html
    config.json
    manifest.json              # {"rev": "...", "files": {"pages/...": sha256}}
  state/
    history                    # revision ids, oldest -> newest
    publish.lock               # short file_lock critical section
    audit.log                  # append-only admin/Studio actions
    drafts/<slug>/meta.json|content.html
    sessions/<sha256(token)>.json     # user, csrf, created, expires (mode 0600)
    rate/<sha256(ip)>.json            # approximate counters (mode 0600)
    previews/<sha256(token)>.json     # slug, created, expires (mode 0600)
    safe_mode                         # "0\n" / "1\n" (admin toggle)
    snippet_errors.log                # rejected snippet saves (append-only)
    jobs/<job_id>.req|.run|.res|.done|.err|.cancel  # Studio job protocol
    studio/history.jsonl              # job prompt/conversation history lines
    studio/worker.log                 # worker start/recovery/done/error log
    studio/quota/day-<n>.json         # per-UTC-day job quota counter (mode 0600)
    studio/usage/day-<n>.json         # per-UTC-day jobs/requests/token usage
    studio/apply.lock, quota.lock, usage.lock # short file locks
    drafts/<ws_id>/meta.json          # Studio workspace metadata
    drafts/<ws_id>/files/<root>/...   # overlay pages/templates/snippets
```

On first boot (`CURRENT` missing), the server copies seed pages/templates/
config into a fresh snapshot, writes its manifest and `CURRENT`, and
records the revision in `state/history`. Public readers only read the
snapshot referenced by `CURRENT`; publish builds a complete new snapshot
then atomically rewrites `CURRENT`, so concurrent readers see the old or
new revision (never partial files). Rollback rewrites `CURRENT` (and
history is kept for stepping back). Draft previews read draft files,
otherwise live snapshot pages.

## 5. Manual `curl` smoke

```
curl -sS -i http://127.0.0.1:18081/health
curl -sS -i http://127.0.0.1:18081/ | head -30
curl -sS -i http://127.0.0.1:18081/hello
curl -sS -i http://127.0.0.1:18081/nope
curl -sS http://127.0.0.1:18081/sitemap.xml
curl -sS -i http://127.0.0.1:18081/assets/style.css

curl -sS -c tmp/cookies.txt -H 'Content-Type: application/json' \
  -d '{"user":"admin","password":"stuck-test-pass"}' \
  http://127.0.0.1:18081/admin/login > tmp/login.json
CSRF=$(python3 -c "import json;print(json.load(open('tmp/login.json'))['csrf'])")
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" \
  -H 'Content-Type: application/json' \
  -d '{"title":"Hello Edited","content":"<h1>Edited</h1>"}' \
  http://127.0.0.1:18081/admin/api/pages/hello/draft
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" -H 'Content-Type: application/json' \
  -d '{"slug":"hello"}' http://127.0.0.1:18081/admin/api/preview
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" -d '{}' \
  http://127.0.0.1:18081/admin/api/pages/hello/publish
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" -d '{}' \
  http://127.0.0.1:18081/admin/api/rollback
```

Snippet smoke (after login/CSRF):

```
curl -sS -b tmp/cookies.txt http://127.0.0.1:18081/admin/api/snippets
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" \
  -H 'Content-Type: application/json' \
  -d '{"slug":"hello-extra","title":"Hello extra","kind":"html","placement":"content_after","priority":20,"active":true,"code":"<p id=\"extra\">Extra</p>"}' \
  http://127.0.0.1:18081/admin/api/snippets
curl -sS http://127.0.0.1:18081/hello | grep extra
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" \
  -H 'Content-Type: application/json' -d '{"enabled":true}' \
  http://127.0.0.1:18081/admin/api/safe-mode
curl -sS http://127.0.0.1:18081/hello | grep -c data-stueck-snippet
curl -sS -b tmp/cookies.txt -H "X-CSRF-Token: $CSRF" \
  -H 'Content-Type: application/json' -d '{"enabled":false}' \
  http://127.0.0.1:18081/admin/api/safe-mode
```

`tests/stuck/admin.hash.example` is the fast fixture hash
(`pbkdf2$10000$…` for password `stuck-test-pass`, **test only**).

## 5bis. Deployment (M5)

Templates live in `stuck/deploy/`:

- `stuck/deploy/Caddyfile` — Caddy 2 TLS reverse proxy for `stuck.example.com`:
  HSTS/security headers, static `/assets/*` from `/var/lib/stueck/site/assets`,
  optional `/admin` IP allowlist (previews stay token-protected/public), loopback upstream `127.0.0.1:18081`,
  access log rotation. Set `STUECK_COOKIE_SECURE=1` in `stueck.env`.
- `stuck/deploy/stueck.service` — systemd server unit:
  `WorkingDirectory=/opt/stueck`, `EnvironmentFile=/etc/stueck/stueck.env`,
  `ExecStart=/opt/stueck/stueck --contracts=all` (D13), `Restart=always`,
  hardening, `MemoryMax=512M`, `ReadWritePaths=/var/lib/stueck`.
- `stuck/deploy/stueck.env.example` -> `/etc/stueck/stueck.env` (mode 0600):
  data root, loopback port, admin user + PBKDF2 hash, secure cookies,
  rate limit, Studio daily quota/preview TTL.
- `stuck/deploy/stueck-housekeeping.service` + `.timer` +
  `stueck-housekeeping.env.example` — daily oneshot housekeeping:
  `ExecStart=/opt/stueck/stueck-housekeeping --contracts=all`,
  `WorkingDirectory=/opt/stueck`, same data root/hardening, timer
  `OnCalendar=*-*-* 03:30:00` + `Persistent=true`; retention overrides
  `STUECK_SNAPSHOT_KEEP` / `STUECK_SNIPPET_REV_KEEP` / `STUECK_JOB_KEEP_SEC`
  can live in `/etc/stueck/stueck-housekeeping.env`. Manual run:
  `systemctl start stueck-housekeeping.service` or
  `STUECK_DATA=/var/lib/stueck/site /opt/stueck/stueck-housekeeping --contracts=all`.
- `stuck/deploy/stueck-worker.service` + `stueck-worker.env.example` — Studio
  worker unit (`/opt/stueck/stueck-worker --contracts=all`, `Restart=always`,
  same cwd requirement and data root; provider env, timeout/stale/poll units,
  optional `STUECK_WORKER_MAX_JOBS` clean exit). Real HTTPS provider calls
  require the TLS build (`NINA78_TLS=1 BUILD=build/tls all`), which the
  operator builds/deploys as `/opt/stueck/stueck-worker`; tests use mock
  fixtures without network.
- `stuck/deploy/backup.sh` / `restore.sh` — tar.gz of the data root
  (`config.json`, pages/templates/assets, snippets + revisions, snapshots,
  drafts/studio history/audit; excludes sessions, rate, in-flight jobs and
  locks). Stop services before restore into an empty target, verify
  `config.json`/`snapshots/CURRENT`, then start units.
- `stuck/deploy/stueck.logrotate` — optional file-log rotation (journald
  limits recommended: `SystemMaxUse=200M`, `MaxRetentionSec=14day`).
- Health: `GET /health` (use it from the proxy/uptime check); unit logs:
  `journalctl -u stueck -u stueck-worker -f`.

Deploy sketch (Linux host):

```
make -j4 && make NINA78_TLS=1 BUILD=build/tls all
mkdir -p /opt/stueck /var/lib/stueck/site /etc/stueck
cp -R examples stuck docs /opt/stueck/
./build/tls/NINA-78 compile stuck/server.nina -o /opt/stueck/stueck
./build/tls/NINA-78 compile stuck/worker.nina -o /opt/stueck/stueck-worker
./build/tls/NINA-78 compile stuck/housekeeping.nina -o /opt/stueck/stueck-housekeeping
# compile links the TLS build's own libNINA-78.a + -lssl/-lcrypto (no silent
# fallback to build/libNINA-78.a); the target host needs libssl/libcrypto.
cp stuck/deploy/stueck.service stuck/deploy/stueck-worker.service /etc/systemd/system/
cp stuck/deploy/stueck-housekeeping.service stuck/deploy/stueck-housekeeping.timer /etc/systemd/system/
cp stuck/deploy/stueck.env.example /etc/stueck/stueck.env
cp stuck/deploy/stueck-worker.env.example /etc/stueck/stueck-worker.env
cp stuck/deploy/stueck-housekeeping.env.example /etc/stueck/stueck-housekeeping.env
# edit env files (0600, real PBKDF2 hash, provider URL/key or mock fixture)
systemctl daemon-reload && systemctl enable --now stueck stueck-worker stueck-housekeeping.timer caddy
```

Restart/deploy rules: snippets (`html`/`css`/`js`) and pages are live data
(no restart); admin publishes are atomic. Compiled binaries read top-level
`require` files (`examples/regal.rb`, `stuck/lib/*.nina`) from the working
directory at runtime, so after updating runtime `.nina` libraries or
`stuck/admin/*`, recopy `/opt/stueck` and `systemctl restart stueck
stueck-worker`. No `nina` snippet runner is deployed (disabled). Upgrade
safety: take a backup before updating; restore follows the script prompt.

## 6. Tests and gates

- `sh tests/run_stuck_core.sh` — server, pages/SEO/assets/304, malformed/
  oversized/fragmented requests, login/wrong/rate-limit/CSRF/Origin/logout,
  drafts/preview/publish/rollback/revisions/audit, concurrent reader,
  compiled binary `--contracts=all` smoke.
- `sh tests/run_stuck_snippets.sh` — M3 gate: golden HTML (`tests/stuck/golden/`),
  placements/conditions/shortcode/priority, validation/error log, CRUD/
  revisions/diff/restore/toggle/preview, import/export, admin toggle and
  env safe mode, security (auth/CSRF/Origin/traversal), compiled
  `--contracts=all` smoke, `StueckSnippets` contract probe parity and
  precondition fixture.
- `sh tests/run_stuck_studio.sh` — M4 gate: Studio UI/static/auth, prompt/
  conversation/quota validation, cancel/queued, mock provider job flow,
  apply/workspace/preview tokens/expiry/revoke/publish/rollback, selected
  ops, malicious paths/oversize/nina rejection, failed validation keeps
  live untouched, worker provider errors/timeout/unconfigured/stale
  recovery, compiled worker `--contracts=all`, separate quota server,
  `StueckStudio`/`StueckWorker` contract probe parity + precondition;
  worker recovery regressions (`claimed_at`, `.res`-without-`.done`
  promotion, `.done`-without-`.res`, stale clamp) and API-key/context secret
  exclusion; see `docs/stuck_worker_contracts.md`.
- `sh tests/run_stuck_security.sh` — M5 security gate: asset/page path
  traversal + URL-encoding + symlink escape, malformed/oversized HTTP
  (431/413/501/417), keep-alive single-request regression, malformed JSON,
  login brute-force rate limit + hashed counters, CSRF/Origin, cookie
  flags/Secure, session fixation/expiry/hashing, XSS escaping + admin CSP +
  no `innerHTML`, large 8 KiB CSS snippet save inside actor step budget,
  Studio traversal/nina rejection/state path rejection, safe mode, secrets
  absent from responses/state/stdout, compiled `--contracts=all` malformed
  input containment.
- `sh tests/run_stuck_contracts.sh` — D13 coverage audit, interpreter and
  compiled `--contracts=all`/`--contracts=off` parity, precondition and
  invariant violation fixtures.
- `sh tests/run_stuck_housekeeping.sh` — M6 gate: snapshot keep-N +
  CURRENT/history, snippet revisions keep-N + live, expired sessions/rate/
  previews, finished job retention (queued/running/invalid kept), admin API
  auth/CSRF/Origin/405, idempotence, compiled CLI `--contracts=all`,
  `housekeeping_probe` all/off parity + compiled parity, precondition rc13.
- `make test-stuck` — M5/M6 aggregate target: contracts, core, snippets,
  studio, security and housekeeping shell gates (offline; binds loopback
  ports so kept out of default `make test`).
- `make test-stuck-tls` / `sh tests/run_stuck_tls.sh` — S5.4 TLS provider
  gate: builds `NINA78_TLS=1 BUILD=build/tls all` + default binaries,
  generates a self-signed cert with SAN localhost/127.0.0.1, compiles
  `stuck/worker.nina` with the TLS binary (`--contracts=all`), calls a local
  HTTPS OpenAI-compatible mock provider via `STUECK_AI_BASE_URL` and
  `NINA78_HTTP_CA`; verifies POST path, `Authorization: Bearer`, model,
  `stream:false`, delimited context, `.res` provider/usage, API key absent
  from state/logs, untrusted CA → `.err provider_error` with tls detail (no
  provider hit), non-TLS build → `.err provider_error` with no plaintext
  fallback. Also run Stück gates with `SP_BUILD=build/tls` (`STUECK_*_PORT`
  overrides available). Note: `compile` now links the calling build's own
  library/link flags (`SP_BUILD_LIB`/`SP_BUILD_LINK_LIBS` baked by the
  Makefile, overridable with `NINA78_LIB`/`NINA78_LINK_LIBS`), so binaries
  compiled with `build/tls/NINA-78` really include TLS.
- Existing gates: `make test`, `make test-asan`, `make check-alloc`,
  `sh tests/run_regal.sh`, `sh tests/run_regal_mvc.sh`,
  `sh tests/run_regal_ka.sh`.

## 7. Limits and non-claims (M2/M3/M4/M5)

- Login verification currently runs `verify_password` inside the
  connection actor. With the production 600k-iteration hash this blocks
  the single-threaded server for ~1 s per attempt (Phase 0 E5); tests use
  a 10k-iteration fixture. Moving auth verification to a dedicated
  worker/auth job remains required before production hardening (S5);
  reverse-proxy rate limiting is mandatory until then.
- Rate limits are best-effort approximate per-IP counters; no exact
  global quota.
- M6 housekeeping (`stuck/housekeeping.nina`, `POST
  /admin/api/housekeeping`, `stueck-housekeeping.timer`) prunes snapshots
  (CURRENT + newest N), snippet revisions (newest N + live), expired
  sessions/rate/previews and old finished job artifacts. Scheduling is
  operator-driven (timer/API/CLI — the server/worker do not auto-run it);
  drafts/workspaces, audit/usage/quota logs and deleted-snippet metadata are
  not pruned; snapshot rollback to a pruned rev id remains a no-op.
- Session verification reads one file per request; no shared mutable
  process state across connection actors.
- `http_read_request`/`http_request` are blocking and not cooperative
  under `--io=reactor`; Regal/Stück default blocking one-actor-per-
  connection model is used.
- `nina` server snippets remain **disabled**: M3.4 gate (real-actor crash/
  step-budget/contract tests + isolated runner) is not cleared, so
  `kind: "nina"` is rejected by validation and no `nina` snippet is ever
  executed (documented non-claim; see `docs/stuck_contracts.md`).
- Every public page request resolves snippets by scanning
  `snippets/*.json` + code files. NINA-78 caps each actor message at
  `SP_ACTOR_STEP_BUDGET` (100 000 steps); the fixture (14 snippets) uses
  ~60k render steps in the interpreter, so a few dozen active snippets is
  the practical ceiling per request until an aggregated snippet index/
  cache is added (M4/M5 optimization).
- CSS/JS validation is a bounded delimiter/balance smoke check, not a full
  parser; HTML `<script>` only warns (authoring trust: admin only). The
  balance scan is implemented in C (`str_css_balanced`/`str_js_balanced`
  builtins, M5) so large snippets/publish stay inside the 100k actor
  message budget; without it, a ~3 KiB CSS publish exhausted the budget and
  exited the server process.
- The HTTP server closes the connection after each response
  (`Connection: close`, one request per actor message) to keep browser
  admin sessions from accumulating steps across keep-alive requests; the
  trade-off is one TCP handshake per request on localhost/LAN, hidden by
  the TLS reverse proxy. Plain REGAL examples still demonstrate keep-alive.
- Import/export bundles embed code in the JSON (`{meta, code}`); no zip/
  multipart archive transport in M3.
- Studio worker is an MVP single-process loop (claim via atomic rename,
  per-job `.run`/`.err` state, no queue rebalancing/leases beyond stale
  recovery). Run it under a supervisor for crash restarts; tests use
  `STUECK_WORKER_ONCE=1`. `sleep_ms(ms)` was added as a bounded M4 builtin
  for worker backoff/mock delays. No provider retries: errors become `.err`
  and admin resubmits a job; crash recovery relies on supervisor
  `Restart=always` + stale recovery (see
  `docs/stuck_worker_contracts.md`).
- Provider adapter is non-streaming JSON only (OpenAI-compatible chat
  shape); no streaming/SSE, tool calls, image inputs or multi-provider
  routing. Mock fixtures cover tests without network; real HTTPS requires
  the TLS build. Prompt/site context is bounded (12 KiB context, 4k prompt,
  20 turns) and site content is treated as delimited untrusted data.
- Studio preview overlays workspace pages/templates/snippets onto the
  current snapshot; rollback restores snapshot pages/templates only,
  snippet edits are reverted via snippet revision restore. Studio publish
  validation of pages requires page JSON + HTML; templates are not
  independently preview-rendered beyond page overlay.
- Media upload, comments/accounts, multi-tenant, PHP/WordPress plugins are
  not part of M2/M3/M4/M5 (later milestones or non-goals). Migration from
  WordPress is manual: copy pages/templates/assets into the data root,
  recreate WPCode snippets as `html`/`css`/`js` snippets (no PHP, no
  WordPress shortcode engine beyond `[[stueck:<slug>]]`), recreate menus/
  widgets as templates/assets; no WordPress importer or `wp_*` table
  migration is included.
- M5 deploy templates are documented starting points, not tested on a live
  distro in this repository; Caddy/systemd syntax and backup/restore were
  smoke-checked locally (`sh -n`, scratch tar restore). `STUECK_ADMIN_PASSWORD_HASH`
  is mandatory (no default password). License: MIT + NO CLAUDE
  (`LICENSE`, MITNC-1.0).
- Contracts are runtime assertions under NINA-78's expressiveness limits
  and follow `docs/stuck_contracts.md`.
