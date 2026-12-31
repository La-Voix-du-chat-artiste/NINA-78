# Stück — runtime, admin and operations (M2 Core MVP)

**Status:** M2 Stück Core implemented on branch `Stück` (M3 Snippets and
M4 Studio are later milestones; see `plans/STUCK_CODING_PLAN.md`).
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
| `NINA78_HTTP_CA` | unset | CA file override for `http_request` HTTPS (worker, M4) |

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
| `/preview/<token>/<path>` | GET/HEAD | Read-only draft preview, 256-bit token hashed with expiry (15 min), CSP sandbox, no-store, noindex, no admin cookie |
| `/admin/login` | GET/POST | Login form or JSON/form credentials, rate-limited |
| `/admin` | GET | Dashboard shell (auth cookie required, else 303 to login); links Pages/Snippets/Studio/Settings/Safe mode; CSP |
| `/admin/logout` | POST | CSRF + Origin checked; destroys session, clears cookie |
| `/admin/assets/admin.css`, `admin.js` | GET/HEAD | Local admin static assets (no CDN) |
| `/admin/api/…` | GET/POST | JSON API, session cookie required; mutations require `X-CSRF-Token` and Origin check |

Status codes mapped: 200/201/204/301/302/303/304/400/401/403/404/405/
408/409/413/415/417/429/431/500/501. HTTP/1.1 keep-alive with cap 100
requests per connection. Request parsing uses `http_read_request`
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
`{{snippets_body_end}}` (snippet slots empty until M3).

`{{meta}}` contains escaped description, `<link rel="canonical">`,
OpenGraph `og:title`, `og:description`, `og:url`, `og:type`, optional
`og:image`. Pages get `ETag` (SHA-256 of HTML), `Cache-Control: public,
max-age=60`, and `304` on matching `If-None-Match`. 404 uses
`templates/404.html` or the default layout with `noindex`. Dynamic values
are escaped with `html_escape`.

## 3. Admin API

All `/admin/api/*` require the `stueck_session` cookie (`HttpOnly;
SameSite=Lax; Path=/admin`; `Secure` if configured). Mutating methods
(POST) additionally require `X-CSRF-Token` equal to the session CSRF token
and, when `Origin` is present, an Origin matching `Host`. Errors use the
JSON envelope `{"ok":false,"error":"…"}`.

| Endpoint | Method | Description |
|---|---|---|
| `/admin/api/session` | GET | `{"ok":true,"user","csrf","expires","rev"}` |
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

`tests/stuck/admin.hash.example` is the fast fixture hash
(`pbkdf2$10000$…` for password `stuck-test-pass`, **test only**).

## 6. Tests and gates

- `sh tests/run_stuck_core.sh` — server, pages/SEO/assets/304, malformed/
  oversized/fragmented requests, login/wrong/rate-limit/CSRF/Origin/logout,
  drafts/preview/publish/rollback/revisions/audit, concurrent reader,
  compiled binary `--contracts=all` smoke.
- `sh tests/run_stuck_contracts.sh` — D13 coverage audit, interpreter and
  compiled `--contracts=all`/`--contracts=off` parity, precondition and
  invariant violation fixtures.
- Existing gates: `make test`, `make test-asan`, `sh tests/run_regal.sh`,
  `sh tests/run_regal_mvc.sh`, `sh tests/run_regal_ka.sh`.

## 7. Limits and non-claims (M2)

- Login verification currently runs `verify_password` inside the
  connection actor. With the production 600k-iteration hash this blocks
  the single-threaded server for ~1 s per attempt (Phase 0 E5); tests use
  a 10k-iteration fixture. Moving auth verification to a dedicated
  worker/auth job remains required before production hardening (M4/S5);
  reverse-proxy rate limiting is mandatory until then.
- Rate limits are best-effort approximate per-IP counters; no exact
  global quota.
- Snapshot retention (keep-N pruning) and session cleanup (`cleanup_expired`
  exists) are not scheduled automatically yet; no GC of old snapshots.
- Session verification reads one file per request; no shared mutable
  process state across connection actors.
- `http_read_request`/`http_request` are blocking and not cooperative
  under `--io=reactor`; Regal/Stück default blocking one-actor-per-
  connection model is used.
- Snippets (`html`/`css`/`js`/`nina`), Studio chat/worker, media upload,
  comments/accounts, multi-tenant, PHP/WordPress plugins are not part of
  M2 (later milestones or non-goals).
- Safe mode link is a shell placeholder in M2; safe mode behaviour arrives
  with snippets (M3).
- Contracts are runtime assertions under NINA-78's expressiveness limits
  and follow `docs/stuck_contracts.md`.
