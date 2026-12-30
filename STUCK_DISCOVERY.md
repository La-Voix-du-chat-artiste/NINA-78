# Discovery — Stück: Regal + WordPress + Base44 around NINA-78 snippets

**Status:** v0.1 (first discovery) · 2026-12-30
**Branch:** `Stück` (created from `NeXS31` @ `002f3bd`) · **Owner:** ChatArtiste
**Input:** "using Regal to create Stück : WP + base44 composition with NiNa/78 being
the base for the snippets"
**Purpose:** framing document. It defines what Stück could be, how WordPress
(WP), Base44 and NINA-78/Regal can compose without stepping on each other, and
which decisions must be taken before code is written. It is not a specification.

> **Working hypothesis (to confirm).** Stück (German *piece*, plural *Stücke*)
> is a public, snippet-centric product: each Stück is a small, self-contained
> piece of NINA-78 source, authored in NINA-78, served by Regal, presented and
> indexed by WordPress, and surrounded by user-facing app flows (accounts,
> favourites, proposals, moderation, admin) built with Base44. NINA-78 is the
> base for the snippets; WP and Base44 never become a second copy of the code.
>
> **Naming:** brand/display `Stück`; ASCII `stueck` for directories, URLs,
> domains, package names and identifiers (macOS NFD vs Linux NFC normalisation
> and DNS make the umlaut a trap outside the git branch name). The branch name
> is literally `Stück`.

---

## 0. TL;DR

- **Three layers, three jobs, one source of truth:**
  - **NINA-78 repository** is the canonical home of the snippets (source,
    manifest, tests, examples). **Regal** is the read-only snippet service:
    a small NINA-78 TCP server that serves pre-built JSON metadata, raw source
    and optional pre-rendered demo output from files. It does not parse JSON,
    does not query a database and does not execute user-submitted code.
  - **WordPress** is the public web face: landing page, docs/blog, snippet
    catalogue, SEO metadata, editorial workflow, and the dynamic block/shortcode
    that embeds a Stück fetched from Regal with a local cache and graceful
    fallback.
  - **Base44** is the app backend and admin layer: built-in auth/users,
    entities (favourites, collections, submissions, moderation/audit), server
    functions, workflows, admin dashboard and optional AI-assisted metadata.
    It is *not* the content system of record and *not* a code execution host.
- **Recommended MVP topology (Pattern A, WordPress-centric):** WP owns public
  pages; a small WP plugin calls Regal over a private/local HTTP link and caches
  responses; Regal exposes read-only public API routes behind the same TLS
  reverse proxy as WP; Base44 hosts the logged-in workbench (or SDK widgets) and
  reads snippets through a Custom Integration imported from a generated OpenAPI
  file, or through a mirrored `Snippet` entity refreshed by a scheduled function.
- **Do not execute untrusted snippets in Regal** in the MVP. Proposals from users
  are stored as text, moderated, and only become runnable after a human merges
  them into the NINA-78 repository and CI validates them. Interactive execution,
  if required later, is a separate sandboxed runner.
- **Hard limits discovered so far:** Regal is single-threaded, has no JSON
  parser/emitter in NINA-78, no Hash, no `require`, one `tcp_read(fd, 65536)`
  per request, no TLS inside `RegalApp` (terminate at the reverse proxy), no
  path-parameter router and no static-file server. Base44 hosting is documented
  as SPA-only (no SSR/server components), GitHub 2-way sync requires the Builder
  plan or higher, backend functions have 5-minute / 128 MB / 10 000-request
  limits, and a Custom Integration exposes at most 30 selected OpenAPI
  endpoints. WordPress needs a self-hosted (or Business-plan) site if we want
  our own plugin/block.
- **Product definition is the first decision.** Stück can mean curated NINA-78
  examples, a community snippet library, a paid marketplace, or an internal
  piece library. This document assumes the *curated + user proposals* variant
  and lists the open questions in §10.

---

## 1. What Stück is (working definition)

### 1.1 Definition

A **Stück** is a versioned code piece with:

| Field | Source | Example |
|---|---|---|
| `slug` | NINA-78 repo (ASCII, URL-safe) | `hello-actor` |
| `title`, `summary` | NINA-78 repo (`manifest.toml`/YAML/JSON or generated file) | "Hello from a REGAL actor" |
| `source` | NINA-78 repo, e.g. `snippets/hello-actor.nina` | small runnable file |
| `tags`, `difficulty`, `language` | manifest | `["regal", "actor"]`, `nina-78` |
| `version` / `source_hash` | build script (sha256 of source + manifest row) | `sha256:…` |
| `demo` (optional) | captured at build/test time by CI | text or PNG/HTML fragment |
| public page | WordPress post of type `stueck_snippet` referencing `slug` | `/snippets/hello-actor/` |
| user state | Base44 entities keyed by `slug` (+ `source_hash` when needed) | favourite, collection, submission |

**NINA-78 is the base:** snippets are ordinary NINA-78 files living in the
NINA-78 repository (or in a curated subtree of it), validated by the same
`NINA-78` interpreter/compiler and test runners. Stück does not introduce a
new language or a second syntax. If a snippet needs a helper, it is a NINA-78
library/class already tested in-repo.

**Regal is the serving mechanism:** a thin NINA-78 `RegalApp < RegalApp`
(Rack-like `call(env) -> [status, headers, body]`, one actor per connection,
keep-alive HTTP/1.1 up to 100 requests). It reads generated artifacts from disk
and returns them with correct headers. It is stateless.

**WordPress is the editorial/public surface:** SEO-friendly snippet pages,
blog/docs, tags, search, sitemap, newsletter/social cards, editorial control.
The code itself is rendered from Regal's canonical response (escaped), never
pasted into the WP database.

**Base44 is the application layer:** accounts, favourites, collections,
proposals, moderation queue, audit trail, admin UI and optional automations.
Base44 owns *user data*, not snippet source or public pages.

### 1.2 What Stück is not (MVP non-goals)

- Not a hosted multi-tenant code execution service. No arbitrary `eval`,
  no running client-supplied snippets in Regal, WP or Base44 functions.
- Not a replacement for WordPress editorial workflow or for Base44 auth.
- Not a new language, package registry or build system; NINA-78 stays the base.
- Not an RV32/NeXS31 target deliverable: Stück runs on the host (macOS/Linux);
  the RV32 target profile is independent and untouched by this branch.
- Not a merge of three databases: no duplicated snippet source, no
  WordPress↔Base44 user sync in v1.

### 1.3 Why compose WP + Base44 + Regal instead of choosing one?

| Need | Best fit | Why not the others |
|---|---|---|
| Public pages, blog, SEO, sitemap, editorial roles, caching plugins | WordPress | Base44 SPA-only hosting is weak for indexable content; Regal is a minimal HTTP server |
| Auth, user entities, RLS, admin, server functions, workflows, managed hosting | Base44 | WP user model/plugins are heavy to build app features; Regal has no DB/JSON layer |
| Canonical NINA-78 source, deterministic rendering, tiny dependency-free runtime | NINA-78 + Regal | WP is PHP-heavy and not a NINA runtime; Base44 is a proprietary managed JS/Deno stack |

The composition is justified only if each layer keeps a single clear job. The
anti-pattern is **three-way content duplication** (snippet copied into a WP
post, a Base44 entity and a Regal file) with no hash/id to detect drift.

---

## 2. Layer inventory and hard constraints

### 2.1 NINA-78 / Regal (the snippet base)

Verified in this repo:

- Regal app contract: `class MonApp < RegalApp`, `call(env) -> [status, headers, body]`;
  `env` is a `Request` object (`method`, `path`, `query`, `version`, `raw`,
  `header(name)`); headers are an `Array` of `[name, value]` pairs; no Hash.
  Source: `examples/regal.rb`, `docs/regal_spec.md`.
- `RegalServer.new(app_class, port).serve` does non-blocking accept polling and
  spawns one actor per TCP connection; `RegalApp#handle` reads up to 65 536
  bytes once per request, parses `\r\n` lines, calls `call(env)`, writes
  `HTTP/1.1 <status> <reason>`, `Content-Length`, `Connection: keep-alive` (or
  `close`), user headers, blank line, body; loops up to 100 requests per
  connection (CP-55).
- No `require`: test scripts concatenate `examples/regal.rb` + the app file
  (LIM-043); `NINA-78 compile` embeds source into a standalone executable
  (CP-32; ~148 KB in CP-33 measurements), which fits a small sidecar service.
- Builtins available and relevant: `tcp_listen`, `tcp_poll`, `tcp_accept`,
  `tcp_read`, `tcp_write`, `tcp_close`, `actor_spawn/send/receive/drain`,
  `String#split`, `String#to_upper`, `String#html_escape`, `sha256_hex`,
  `base64_decode`, `read_file`, `write_file`, `list_dir`, `Graph`, `Property`,
  `time_now`, `clock_ms`. There is **no JSON parser/serializer builtin**.
- Regal has **no TLS layer** in `RegalApp` (optional `NINA78_TLS=1` TLS builtins
  exist for other apps; Regal itself calls `tcp_*`). Terminate TLS at a reverse
  proxy (Caddy/nginx) and bind Regal to localhost / private network.
- Request parsing limits: one `tcp_read` of 65 536 max; header value truncates
  at the first `:` after the name and keeps the leading space (`" close"`);
  no body framing/chunked/multipart helpers; exact-match `dispatch()` routes
  (path parameters need a custom `call` parser). Keep the public API
  **GET-only with small responses**; avoid streaming or large uploads.
- Other constraints from NINA-78: strict grammar (no `for`/`case`/`unless`,
  no ternary, no string interpolation, no Hash, no leading-zero literals);
  contracts at method top; single-threaded cooperative actor scheduler;
  arenas with bounded budgets; compile embeds source, so each code change
  rebuilds the binary.

**Design consequence:** generate `manifest.json`, per-snippet JSON metadata,
escaping/sanitising HTML fragments, and `openapi.json` at build/CI time (Python
tools, deterministic); Regal serves those files with `read_file` and a tiny
slug router, or a reverse proxy serves static artifacts directly. Regal remains
a proof that the snippet service can itself be written in NINA-78.

### 2.2 WordPress (public + editorial)

- Self-hosted WordPress (PHP) gives us plugins/themes/custom post types
  (`register_post_type` with `show_in_rest`), the block editor, dynamic blocks
  and shortcodes (`add_shortcode`), REST routes (`register_rest_route`),
  WP-CLI, WP Cron, transients/object cache, and the HTTP API
  (`wp_remote_get`/`wp_remote_post`).
- REST API is under `/wp-json/` (or `?rest_route=`); public content is public;
  protected content requires auth. Application Passwords (since WP 5.6) provide
  revocable per-integration credentials over HTTPS Basic Auth and can be
  managed/revoked with WP-CLI (`wp user application-password ...`). Cookie +
  nonce remains the standard for admin-ajax/forms inside WP.
- WordPress is GPL; our plugin/theme code must be GPL-compatible. PHP updates
  and plugin security are an ongoing operational cost.
- **WordPress.com vs self-hosted:** a custom plugin requires a WordPress.com
  Business plan (or better) on WP.com; self-hosted is assumed for the MVP
  because we need a custom block/shortcode + REST revalidate route + server-side
  HTTP call to Regal.
- Caching plugins can cache snippet pages; we need explicit purge hooks on
  deploy/Regal change (or short TTL on the Regal fragment + page cache purge).

### 2.3 Base44 (app backend / admin)

From Base44 developer documentation (see §11):

- Managed backend: NoSQL entities (JSON Schema, MongoDB-compatible queries,
  row/field-level security, realtime subscriptions), built-in auth
  (email/password, social providers, SSO), Deno-based backend functions,
  connectors/OAuth, built-in integrations, actors (realtime WebSocket backend
  processes), workflows/automations, hosting with HTTPS + custom domains.
- Backend functions: TypeScript/JavaScript in `base44/functions/<name>/entry.ts`,
  default export `(req: Request) => Response`; callable via SDK
  `base44.functions.invoke()` (user context) or HTTP
  `https://<app-domain>/functions/<name>` (no user context → use service role);
  secrets via `secrets.get()` from `base44:runtime`; limits: 5 min runtime/CPU,
  128 MB memory, 10 000 outgoing requests per call, function-chain limit 7;
  up to 50 functions in a single deploy request (not a total cap).
- Custom integrations: workspace admin imports an OpenAPI/Swagger spec, selects
  up to 30 endpoints, credentials are stored in Base44 and calls are proxied
  through Base44's backend. Frontend/backend call
  `base44.integrations.custom.call(slug, "method:path", {...})`.
  **Implication:** if Base44 calls Regal through a custom integration, Regal's
  read API must be reachable from Base44's cloud over public HTTPS (behind the
  reverse proxy, read-only, rate-limited).
- App API page: each app exposes API reference/OpenAPI spec, entity endpoints,
  function endpoints; useful to generate the mirror/sync.
- Project structure: default framework TanStack Start (`src/routes`,
  `src/routes/api/public-routes/`, `base44/entities`, `base44/functions`,
  `base44/auth/config.jsonc`, ...); older apps use React Router. Docs also
  state Base44 site hosting currently supports **SPAs only** (static export,
  no SSR/server components); server-side features live in backend
  functions/routes or external hosting. Verify the chosen project type in the
  spike.
- GitHub 2-way sync and ZIP export require Builder plan or higher (only app
  owners connect GitHub; Base44 pushes full history; files >100 MB fail).
- Auth/users live in Base44's built-in User entity; roles such as admin are
  available on the user object; security rules can reference user fields.
  WP users are separate. Do not attempt bidirectional user sync in v1.

**Design consequence:** Base44 is ideal for the logged-in app surface and
admin, but it is a separate identity/cloud boundary. Budget/plan, export
policy, and public reachability of Regal must be decided before building on it.

---

## 3. Composition patterns

```
                         Internet
                            |
                    TLS reverse proxy (Caddy/nginx)
             ______________________|______________________
            |                      |                      |
   https://stueck.example    https://api.stueck...   https://app.stueck...
   (public pages, WP)        (read-only snippet API)  (Base44 SPA / custom domain)
            |                      |                      |
      WordPress + plugin      Regal (NINA-78)        Base44 backend
      - CPT/block/shortcode   - manifest/raw/demo     - auth/users
      - transient cache       - static artifacts      - entities/RLS
      - purge REST route      - GET only              - functions/workflows
            \________ localhost / private ________/        |
                     (WP PHP -> Regal :8080)              |
                                                          |
   NINA-78 repo (Git) -- CI build/tests --> artifacts --> Regal
   snippets/*.nina + manifest --> manifest.json / *.json / openapi.json
```

### Pattern A — WordPress-centric public site, Base44 app/workbench (recommended)

- Public visitor hits WP pages. WP plugin renders a dynamic block/shortcode
  by calling Regal internally (localhost/private network) with a short timeout
  (e.g. 1 s), caches the fragment in a transient keyed by `slug + source_hash`,
  and falls back to last good cached copy if Regal is unavailable.
- User actions (login, favourite, propose a snippet, collections) happen in the
  Base44-hosted app at `app.stueck.example` (or via Base44 SDK widgets embedded
  in WP pages) and write Base44 entities. The app uses a read-only Regal API
  through Base44's custom integration or a synced `SnippetMirror` entity for
  catalogue metadata.
- Snippet publication remains a Git operation in NINA-78 (CI validates, then
  deploy updates artifacts/Regal and purges WP caches; optional Base44 function
  refreshes the mirror).
- **Pros:** SEO stays in WP; user data stays in Base44; snippets stay in Git;
  each layer fails independently for most read paths.
- **Cons:** two user surfaces (public WP + app Base44), two auth systems
  (WP staff vs Base44 end users), reverse proxy routing, more moving parts than
  a single app.

### Pattern B — Base44-primary app, WordPress as content/blog only

- Base44 builds the entire snippet browser/workbench (TanStack/React SPA),
  WordPress only hosts marketing/blog/docs with links to the app.
- **Pros:** one app UX/auth; fastest to assemble via Base44 AI builder.
- **Cons:** public snippet pages live in an SPA → weak SEO without extra
  pre-render/static generation; WP and app domains diverge; duplicates the
  catalogue UI if WP still lists snippets. Acceptable if Stück is app-first
  and SEO is not a launch requirement.

### Pattern C — WordPress plugin as the whole app (Base44 optional)

- WP plugin + custom post types handle everything; Base44 only used later for
  AI features or workflows.
- **Pros:** fewer vendors; one public surface.
- **Cons:** rebuilding auth/entities/admin in PHP defeats the purpose of
  involving Base44; not the brief.

**Recommendation:** start with Pattern A but keep the WP plugin thin and the
Base44 app optional for anonymous visitors; if the spike shows Base44 SPA
hosting/SEO or auth integration is a blocker, fall back to Pattern B for the
MVP while keeping WP for the public catalogue.

---

## 4. Ownership, identifiers and data model

### 4.1 Single source of truth rules

1. **Snippet source text and manifest live only in the NINA-78 repo.** WP and
   Base44 store at most `slug`, `source_hash`, and cached renderings; they never
   accept edits to canonical source.
2. **Every snippet has an immutable ASCII `slug`** plus a `source_hash`
   (`sha256` of source bytes + manifest fields). Responses/entities carry both,
   so stale caches and mirror rows are detectable.
3. **Regal is read-only.** Deploys replace artifacts atomically; no runtime
   mutation via HTTP.
4. **User proposals are separate from published snippets.** A `Submission`
   becomes a Git commit/PR only after human approval; it is never served as a
   canonical snippet until merged and deployed.
5. **WordPress page content** (title, editorial intro, hero image, SEO) is owned
   by WP; the embedded code block is owned by Regal. The page references the
   snippet by slug; the plugin renders the canonical code.
6. **Base44 user data** is owned by Base44. WP does not query Base44 tables
   directly in the MVP; if a WP page needs user state, it uses the Base44 SDK
   client-side or a Base44 function via a small server-side proxy with a
   scoped token.

### 4.2 Draft Base44 entities

| Entity | Key fields | Security (draft) |
|---|---|---|
| `Submission` | `title`, `slug_proposed`, `summary`, `source_text`, `tags[]`, `author` (user id/email), `status` (`pending`/`approved`/`rejected`), `review_notes`, `merged_commit`, timestamps | create: authenticated via function (status forced `pending`); read: owner or admin; update/delete: admin/service only |
| `Favorite` | `user`, `snippet_slug`, `source_hash`, `created_at` | owner CRUD only |
| `Collection` | `owner`, `name`, `description`, `visibility` (`private`/`public`), timestamps | owner write; public read only when `visibility == "public"` |
| `CollectionItem` | `collection`, `snippet_slug`, `position` | owner write via function/RLS; public read if parent collection public |
| `SnippetMirror` (optional read model) | `slug`, `title`, `summary`, `tags[]`, `source_hash`, `version`, `demo_url`, `updated_at` | read: public; write: service role only (scheduled sync function) |
| `AuditEvent` (optional) | `actor`, `action`, `subject`, `detail`, `created_at` | admin read; service-role append |

Notes:
- Base44 entities are schemaless-ish JSON documents; still define explicit JSON
  Schemas under `base44/entities/` for validation/types.
- Prefer backend functions for state transitions (`submit`, `approve`,
  `reject`, collection mutations) so RLS + service role checks are consistent;
  never trust a client-supplied `status`.
- Rate-limit submissions per user/IP in a function or via a `RateLimit` entity
  (Base44 may also offer platform limits; verify in the spike).

### 4.3 Draft WordPress data

- Custom post type `stueck_snippet` (`public`, `show_in_rest`, archive
  `/snippets/`, rewrite slug `snippets`).
- Post meta: `_stueck_slug` (string, sanitised `[a-z0-9-]+`), optional
  `_stueck_layout` (`code`/`code+demo`), optional `_stueck_pinned_hash`.
- Taxonomies: `stueck_tag`, `stueck_category` (or shared `post_tag`).
- Dynamic block `stueck/snippet` + shortcode `[stueck slug="hello-actor"]`.
- REST namespace `stueck/v1`:
  - `POST /purge` (header `X-Stueck-Secret` or HMAC-SHA256 of body; purge
    transients for a slug or all) — called by deploy/CI or a Base44 function.
  - `GET /snippets/<slug>` (optional cached JSON proxy for JS consumers; same
    data as Regal but cached in WP).
- Plugin options: `regal_base_url` (default `http://127.0.0.1:8080`),
  `cache_ttl`, `timeout_ms`; no secrets in the database except the purge shared
  secret stored via `wp-config.php` constant or environment variable.

---

## 5. Interface contracts (draft)

### 5.1 Regal endpoints (GET/HEAD only, read-only)

Artifacts are generated at build time from the NINA-78 repo:

```
snippets/<slug>.nina           # canonical source (in repo)
stuck/manifest.json            # generated: [{slug,title,summary,tags,source_hash,...}]
stuck/api/<slug>.json          # generated metadata + rendered HTML fragment
stuck/api/<slug>.raw.txt       # or read snippets/<slug>.nina directly
stuck/api/<slug>.demo.html     # optional CI-captured output
stuck/openapi.json             # generated OpenAPI 3.1 for Base44 custom integration
```

Routes:

| Route | Response | Notes |
|---|---|---|
| `GET /health` | `200 text/plain` `ok` | liveness probe; no info leak |
| `GET /api/snippets` | `200 application/json` manifest | served from generated `manifest.json`; `Cache-Control: public, max-age=60` |
| `GET /api/snippets/<slug>` | `200 application/json` metadata + HTML | slug validated `[a-z0-9-]+`; `404` for unknown |
| `GET /api/snippets/<slug>/raw` | `200 text/plain; charset=utf-8` | canonical source; `X-Content-Type-Options: nosniff` |
| `GET /api/snippets/<slug>/demo` | `200 text/html; charset=utf-8` | optional pre-rendered demo; sandboxed iframe on WP side |
| `GET /openapi.json` | `200 application/json` | may be served by reverse proxy instead of Regal |
| anything else | `404` small text/JSON | no directory listing, no path traversal, no POST |

Implementation notes for Regal:

- Because `RegalApp#dispatch` is exact-match, the Stück app overrides `call(env)`
  and parses `/api/snippets/<slug>[/raw|/demo]` with `String#split` + explicit
  character checks (no `..`, `/`, `%`, NUL), or generates a fixed route table
  at build time for the curated catalogue (exact match works then).
- JSON bodies come from generated files (`read_file`), so NINA-78 needs **no
  JSON parser**. If hand-built JSON is ever emitted from NINA strings, add a
  tested `json_escape` builtin first (do not ad-hoc escape).
- Add `Cache-Control`, `X-Content-Type-Options: nosniff`, and optionally
  `Access-Control-Allow-Origin` only for the exact app origin if Base44's
  frontend calls Regal directly (prefer proxy/BFF over direct CORS).
- Regal has no TLS: reverse proxy terminates TLS, rate-limits, caps response
  size, and only exposes the read-only prefixes listed above. The raw listen
  port is bound to `127.0.0.1`/private Docker network.
- Keep the service stateless and artifact-immutable; deploy = replace binary +
  artifact directory, run smoke tests, purge WP cache.

### 5.2 WordPress ↔ Regal

- WP plugin server-side `wp_remote_get(regal_base_url . "/api/snippets/" . $slug, ['timeout' => 1])`.
- Cache: transient `stueck_snippet_<slug>_<hash?>`; TTL configurable (e.g.
  1 h) + explicit purge; stale copy retained in a long-lived transient/option
  for fallback when Regal is down.
- Rendering: only trusted generated HTML from Regal or, preferably, WP formats
  the source itself: fetch `/raw` and `esc_html()` inside
  `<pre><code class="language-nina">`; syntax highlighting locally (no CDN) or
  none in v1. Never `eval`/`wp_kses_post` raw user code without escaping.
- Dynamic block/shortcode attributes: `slug`, show/hide demo, code theme;
  unknown slug → friendly error + admin log, HTTP page still 200/404 as
  appropriate (prefer 404 for a missing snippet page when editorial slug is
  unknown).
- Purge endpoint authenticated with shared secret over HTTPS; deploy script
  and/or Base44 function sends it after Regal artifact update.

### 5.3 Base44 ↔ Regal / WP

- **Base44 → Regal (read):** import `stuck/openapi.json` as a workspace Custom
  Integration (select only the 3–5 read endpoints; max 30 per integration).
  Calls go through Base44's backend; Regal's public HTTPS read endpoint must be
  reachable by Base44 cloud. Never put write/admin endpoints in the spec.
- **Base44 → WP (purge/notify):** optional backend function calls WP
  `stueck/v1/purge` (or a WP webhook plugin) with the shared secret; or WP
  calls a Base44 function endpoint with a signature when publishing.
- **Base44 → NINA-78 repo (proposals):** on `Submission` approval, an admin
  function may create a GitHub issue/PR via GitHub API token stored in Base44
  secrets; the actual merge + CI remains the security gate. In the spike, just
  record `merged_commit` manually.
- **Auth boundary:** Base44 auth for end users; WP auth for staff/editors.
  Anonymous Regal reads need no auth (snippets are public); all writes go
  through Base44 (or Git for canonical snippets). If WP embeds Base44 SDK
  widgets, restrict allowed origins and never ship service-role credentials to
  the browser.

---

## 6. Security, failure modes, operations

### 6.1 Threats / mitigations

| Threat | Mitigation |
|---|---|
| Path traversal / arbitrary file read in Regal `read_file(slug)` | Strict slug whitelist `[a-z0-9-]{1,64}`; generated route table; no `..`; serve only under `stuck/api/` |
| Regal exposed publicly with no TLS/limits | Bind localhost; reverse proxy TLS + GET-only allowlist + rate limit + body/response caps; firewall direct port |
| XSS via snippet text / metadata / demo HTML | Escape source in WP (`esc_html`), sanitise metadata, serve raw as `text/plain` + `nosniff`, sandbox demo iframe without same-origin privileges, CSP |
| User submits malicious NINA code and it runs | Never execute submissions in Regal/WP/Base44; human review + Git merge + CI only; future runner must be isolated (separate container/process, no network/secrets, CPU/RAM/time caps) |
| Secret leakage (WP purge secret, Base44 service role, GitHub token) | Store in `wp-config.php`/env/Base44 secrets; never in repo; rotate; HTTPS only; minimum scopes |
| Base44 RLS misconfiguration exposes submissions/user data | Test with two users + anonymous; force state transitions in backend functions; default-deny entity rules; admin-only review |
| WordPress plugin vulnerability (SSRF, SQLi, CSRF) | No arbitrary URL proxying; whitelist Regal base URL; sanitise/validate all input; nonce/capability checks; prepared queries; keep dependencies minimal |
| Cache poisoning / stale data | Cache key includes slug + source hash; purge on deploy; validate response hashes; no user-controlled headers in cache key |
| Vendor outage (Base44/Regal/WP) | Read path: WP serves cached snippet HTML if Regal down; WP site independent of Base44; Base44 app can read Regal/static mirror; define graceful error states |

### 6.2 Failure modes

- **Regal down:** WP serves last good transient; uncached snippet shows a
  neutral "snippet unavailable" message and emits a 5xx-free page; deploy
  blocked if smoke test fails; `/health` monitored.
- **Base44 down or plan suspended:** public WP site and snippet pages keep
  working; login/favourites/submissions show an unavailable state; export
  entities regularly; keep an exit plan.
- **WordPress down:** public site down; Base44 app + Regal public API can still
  serve the workbench/catalogue if built to fetch Regal directly; consider
  static fallback for landing pages later.
- **Partial write/race:** no cross-system transaction; use idempotent sync
  (hash compare), a `sync_state`/`updated_at`, and manual admin retry. Never
  assume WP↔Base44 exactly-once delivery.

### 6.3 Observability (minimal)

- Regal: `/health`, structured access log via reverse proxy (not NINA stdout
  flood), artifact hash at boot/health.
- WP: plugin error log + admin notice when last fetch failed; purge endpoint
  log; uptime monitor on homepage + one snippet page.
- Base44: function logs (`base44 logs`), workflow failures, entity counts;
  alert on auth errors/submission spikes.

---

## 7. Deployment and local development

### 7.1 Hosting layout (proposed)

- `https://stueck.example` → WordPress (public theme + `stueck` plugin).
- `https://stueck.example/api/snippets/...` → reverse proxy to Regal read-only
  (or static generated artifacts; same URLs).
- `https://app.stueck.example` → Base44 SPA/hosting custom domain (if Pattern A
  app surface), `noindex`, or Base44's `*.base44.app` domain initially.
- Reverse proxy (Caddy/nginx) with automatic HTTPS, security headers, rate
  limiting, gzip/brotli, request logging; no other Regal routes exposed.
- Regal sidecar: compiled standalone NINA-78 binary (`NINA-78 compile`) + read-only
  artifact directory, systemd or container, `Restart=always`, memory/CPU caps,
  non-root user.
- Domains: decide `stueck.example` vs `stueck.de`/`.com` later; ASCII punycode
  fallback if a real umlaut domain is ever wanted (not recommended).

### 7.2 Local dev (no writes to `~` or system temp)

- NINA-78 Regal app: files under branch `Stück`, generated artifacts under
  `./tmp` or `./build` (gitignored); test shell script in `tests/` following
  `run_regal*.sh` style (start server, curl endpoints, kill, assert).
- WordPress: `wp-env`/Docker Compose (or WordPress Playground) with a mounted
  plugin directory; PHP built-in server or Apache container; no global installs
  required for CI where possible.
- Base44: `base44 dev` (requires Node.js ≥ 20.19.0 per docs) with project files
  under `stuck/base44/` if kept in this branch; or a separate repo connected
  via GitHub 2-way sync (Builder plan+). Keep Base44 secrets in `.env`/dashboard,
  never committed.
- Contract tests: fixture manifest → Regal responses → WP block rendering;
  golden HTML/JSON snapshots; stop Regal mid-test to assert cache fallback.

### 7.3 CI/CD flow

1. PR to NINA-78 branch changes snippet source/manifest → `make test` (plus
   `check-alloc` if C code touched) + Stück Regal tests + manifest generation
   reproducibility check.
2. Merge → build artifacts + compile Regal binary → smoke test locally/QEMU not
   needed (host) → deploy atomic directory/symlink swap.
3. Post-deploy: purge WP transient cache via `stueck/v1/purge`; optional Base44
   `syncSnippets` workflow call to refresh `SnippetMirror`.
4. WordPress plugin/theme and Base44 app deploy independently; pinned versions
   documented in this repo.

---

## 8. Costs, lock-in, licensing

- **Licensing:** NINA-78 MIT; our WP plugin/theme GPL-compatible; WordPress
  core GPL; Base44 is a proprietary SaaS (its generated code export/GitHub sync
  terms and plan apply); user-submitted snippets need an explicit licence grant
  (e.g. CC-BY-4.0 or MIT) in the submission form/ToS before publication.
- **Costs/plans:** WordPress hosting + domain; Base44 plan tier (Builder+
  required for GitHub 2-way sync/export per docs; verify current pricing and
  usage limits/credits); TLS reverse proxy can run on the same VPS; ops time
  for WP updates, backups, monitoring. No self-hosted Base44 alternative in
  scope.
- **Lock-in:** Base44 entities/functions/auth are the main lock-in; mitigate
  with regular entity exports, keep business rules small/testable, and never
  store canonical snippet content only in Base44. WordPress lock-in is low
  (standard CPT/plugin/REST). Regal/NINA-78 lock-in is near zero (MIT, local).
- **Data protection:** if EU visitors/users, GDPR applies to Base44 accounts,
  WP comments/newsletter, analytics; add privacy policy, cookie consent if
  tracking, data export/delete path (Base44 entity export + WP tools), DPA with
  vendors. German brand name does not itself trigger GDPR, but EU launch likely
  does.

---

## 9. Phased roadmap (discovery-level)

### Phase 0 — Spike (go/no-go, ~1–2 days)

- Confirm product definition and answers in §10.
- Local WordPress instance (Docker/Playground) + minimal `stueck` plugin:
  dynamic block/shortcode fetches one generated snippet JSON/raw from local
  Regal; cache + fallback tested by stopping Regal.
- Local Regal `StuckApp` (concatenated `examples/regal.rb` + `stuck/regal.nina`):
  `/health`, `/api/snippets`, `/api/snippets/<slug>`, `/raw`, generated
  `openapi.json`; shell test passing; measure response size/latency.
- Base44 dev project: `Submission`/`Favorite` entities + RLS + one
  `submitSnippet` function + built-in auth; verify external SDK/widget call and
  custom integration reachability of Regal through a tunnel/reverse proxy.
- Decision note: Pattern A vs B; hosting/domain plan; Base44 plan.

### Phase 1 — MVP (curated catalogue + user proposals)

- Snippet manifest + generator tool (`tools/` Python) + CI reproducibility
  test; curated snippets in NINA-78 repo (with tests/demo capture).
- Regal read-only service behind TLS reverse proxy; deploy + purge script.
- WP plugin: CPT, block/shortcode, escaping, transient cache + fallback,
  `stueck/v1/purge`, SEO metadata; snippet page template.
- Base44 app: auth, favourites, collections (basic), submissions (text only,
  pending), admin review queue; `SnippetMirror` sync or custom integration;
  entity export script.
- Optional: GitHub issue creation from approved submission (no auto-merge).
- Security pass: RLS tests, XSS/path traversal tests, rate limits, backup/restore.

### Phase 2 — Hardening & growth

- Search/filter/tags, related snippets, newsletter/social cards, analytics.
- GitHub PR automation for approved proposals (CI gate + human merge).
- Observability dashboards/alerts, performance budget (page TTFB, Regal p99),
  accessibility (code contrast, keyboard, screen reader), i18n (FR/EN/DE?).
- Backups: WP DB/files, Base44 export, Git tags; incident runbook.

### Phase 3 — Optional interactive runner (separate project)

- Only if users must execute snippets live: isolated sandbox runner (separate
  service/container, no network/secrets, read-only FS, CPU/RAM/wall-clock cap,
  queue, rate limits, no sharing Regal actor loop); Regal stays read-only.
- NeXS31/RV32 exhibit (e.g. rendering a snippet demo in a virtual display) is
  an optional demo, not an MVP dependency.

---

## 10. Open questions / decisions requested

1. **What is a Stück, precisely?** Curated NINA-78 examples, a community
   snippet library with proposals, a paid marketplace, or an internal piece
   library? This document assumes curated + user proposals (no live execution).
2. **Is WordPress self-hosted (custom plugin allowed) or WordPress.com**
   (Business+ required for plugins)? Any existing WP site/theme to integrate
   with, or greenfield?
3. **Who owns the logged-in experience:** Base44-hosted app at `app.*`
   (Pattern A), Base44 SDK widgets embedded in WP, or Base44 as the primary
   app (Pattern B)?
4. **Must users run snippets live?** If yes, accept a separate sandboxed runner
   workstream; if no, demos are CI-captured artifacts.
5. **Base44 account/plan/budget** and willingness to use a proprietary managed
   backend; is custom integration via OpenAPI acceptable (requires Regal read
   API on public HTTPS behind the proxy)?
6. **Domain/name:** keep `stueck.example` ASCII for URLs, or pursue a real
   umlaut domain? Where is the canonical repo for Base44 project files/GitHub
   sync?
7. **Snippet metadata source:** confirm the NINA-78 repo manifest as the single
   source of truth (recommended); should WP be able to override titles/summaries
   for SEO, and if so, how do we avoid drift?
8. **Auth/community:** do WP comments/logins exist at all, or is Base44 the only
   end-user identity? Any need for SSO between staff WP and Base44 admin?
9. **Compliance:** EU/GDPR scope, analytics/cookies, privacy contact, snippet
   licence, moderation policy.

---

## 11. Sources and verified facts (accessed 2026-12-30)

### Local NINA-78 sources

- `examples/regal.rb` (RegalApp/Request/RegalServer, keep-alive, request parsing)
- `docs/regal_spec.md` (contract, limits: no Hash, header truncation at `:`,
  no `require`, blocking sockets, keep-alive CP-55, MVC CP-58)
- `DISCOVERY.md` §17 (REGAL), §18 (`NINA-78 compile` standalone binary), §19
  (compiled Regal ~148 KB; benchmarks), §27 (Regal MVC)
- `docs/grammar.md` (strict grammar: no Hash/for/case/unless/ternary/interpolation,
  contracts, `require "file"` unsupported)
- `src/builtins.c` and `src/resolve.c` (builtin inventory: tcp_*, tls_* optional,
  html_escape, split, sha256_hex, read_file, Property, Graph, actors; no JSON)

### Base44 documentation

- Features (managed backend: entities/NoSQL, auth, Deno functions, connectors,
  custom integrations, hosting SPA-only, custom domains/HTTPS):
  https://docs.base44.com/developers/backend/overview/features
- Entities overview (JSON Schema, MongoDB-compatible, RLS/field security,
  realtime): https://docs.base44.com/developers/backend/resources/entities/overview
- Backend functions overview (Deno `entry.ts`, HTTP `/functions/<name>`,
  service role, limits 5 min / 128 MB / 10 000 requests, chain limit 7):
  https://docs.base44.com/developers/backend/resources/backend-functions/overview
- Project structure (TanStack Start default, React Router older, `base44/`
  directories, public routes):
  https://docs.base44.com/developers/app-code/overview/project-structure
- Connect to third-party APIs (custom integrations via OpenAPI, backend
  functions, secrets):
  https://docs.base44.com/developers/references/sdk/getting-started/third-party-apis
- Custom integrations (OpenAPI import, select up to 30 endpoints, proxied
  calls): https://docs.base44.com/documentation/integrations/using-custom-integrations
- GitHub integration (2-way sync, Builder plan+, 100 MB file limit):
  https://docs.base44.com/developers/app-code/local-development/github
- App API page (OpenAPI spec/entity/function endpoints):
  https://docs.base44.com/Building-your-app/your-apps-api-page

### WordPress documentation

- REST API Handbook: https://developer.wordpress.org/rest-api/
- Plugin REST API: https://developer.wordpress.org/plugins/rest-api/
- Application Passwords (since WP 5.6, HTTPS Basic Auth, revocable, WP-CLI):
  https://developer.wordpress.org/advanced-administration/security/application-passwords/

---

## 12. Non-claims

This first discovery does **not** provision WordPress, Base44, domains, TLS, or
secrets; does **not** add snippet runtime code; does **not** run untrusted code;
and does **not** change any NeXS31/RV32 behavior. It records the composition
options, constraints and decisions needed before a coding plan and Phase 0
spike.
