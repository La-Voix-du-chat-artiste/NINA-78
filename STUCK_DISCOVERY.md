# Discovery — Stück: a WordPress replacement on Regal, with WPCode-style snippets and a Base44-style frontend chat

**Status:** v0.3 (first discovery + dedicated gaps companion) · 2026-12-30
**Branch:** `Stück` (created from `NeXS31` @ `002f3bd`) · **Owner:** ChatArtiste
**Input:** "What exactly is a Stück: a WP replacement on top of Regal, using
NiNA/78 to create WPCode like interaction and a chat for building the front
part, like base44 will do"
**Purpose:** framing document. It establishes what Stück is now that the
definition is clarified, maps the WordPress/WPCode and Base44 reference models
to a Stück-specific design on NINA-78/Regal, and lists the gaps and decisions
before any code is written. It is not a specification.
**Companion:** `STUCK_GAPS_DISCOVERY.md` (v0.1) is the dedicated discovery on
the NINA-78/Regal gaps summarized in §7 (verified source behavior, options,
proposed builtin increments, Phase 0 experiments, decisions).
**Coding plan:** `plans/STUCK_CODING_PLAN.md` (v2) locks decisions D1–D13
(incl. Eiffel/DbC contracts) and breaks implementation into milestones M0–M5
(Phase 0 spikes → runtime builtins → Stück Core → Stück Snippets → Stück
Studio → hardening); `plans/STUCK_CODING_PLAN_REVIEW.md` (v1) records the plan
review findings R1–R15 and contract plan.

> **v0.2 revision note.** v0.1 misread "WP + base44 composition" as an
> integration of the actual WordPress and Base44 services. The clarification
> supersedes that: **Stück is a WordPress replacement built on top of Regal
> (NINA-78).** WordPress and Base44 are **reference models**, not runtime
> dependencies:
> - **WordPress + WPCode** are the reference for a site/CMS engine with a
>   snippet manager (create/toggle/inject code snippets with locations,
>   conditions, revisions, safe mode).
> - **Base44** is the reference for a chat-driven builder that generates and
>   iterates on the front end (preview, apply, publish), scoped here to
>   Stück's front-end site artifacts.
> - **NINA-78 is the base for the snippets**: snippets are NINA-78-code or
>   front-end artifacts managed, validated, stored and served by Stück on
>   NINA-78/Regal. There is no PHP plugin layer, no WordPress database and no
>   Base44 account required by Stück itself.
>
> **v0.3 revision note.** Added `STUCK_GAPS_DISCOVERY.md` with the deep dive
> on the gaps and two capability corrections to v0.2 wording: current NINA-78
> **has Hash** (CP-49, `docs/grammar.md` §9bis) and **has `require`**
> (CP-74 top-level `require "path"` / runtime builtin; method-prologue clause
> still refused). Regal's old spec/docs still mention "no Hash/no require"
> because they predate those CPs; legacy Regal behavior/tests stay unchanged.
>
> **Naming:** brand/display `Stück`; ASCII `stueck` for directories, URLs,
> package names and identifiers (macOS NFD vs Linux NFC normalisation and DNS
> make the umlaut a trap outside the git branch name). The branch name is
> literally `Stück`.

---

## 0. TL;DR

- **Stück = one self-hosted product on top of Regal/NINA-78**, composed of
  three tightly integrated parts:
  1. **Stück Core** — the WordPress replacement: pages, templates/layouts,
     routing, static assets, admin panel, auth/roles, preview/publish,
     revisions, SEO basics. No PHP, no WP plugins/themes.
  2. **Stück Snippets** — the WPCode-like interaction: a library of named code
     snippets with types (`html`, `css`, `js`, and `nina` server-side pieces),
     placements/auto-insert locations (head, body start/end, before/after
     content, shortcode/block), declarative conditions (path, page, role,
     query), priority, active toggle, revisions with author/options, import/
     export, preview, validation, and a global safe mode.
  3. **Stück Studio** — the Base44-like chat that builds the front part:
     conversational generation/editing of front-end artifacts (pages,
     layouts/templates, sections, CSS/JS/HTML snippets, optional NINA-78
     partials), with draft preview, diff/apply, publish and rollback.
- **Regal is the server substrate**: `StueckApp < RegalApp` serves public
  pages, admin UI/API, snippet injection and static assets; one actor per
  connection, HTTP/1.1 keep-alive, NINA-78 rendering. In production it sits
  behind a TLS reverse proxy (Caddy/nginx); optionally the `NINA78_TLS=1`
  `tls_*` builtins can be used later.
- **NINA-78 is the snippet base**: snippet source/manifest/tests live in the
  NINA-78 tree (or a Stück site tree managed by NINA-78), validated by the same
  NINA-78 parser/compiler/interpreter. Front-end snippets are injected as
  assets/markup; server-side NINA snippets use dynamic `require(path)` or
  compiled/restarted loading. Trusted admin snippets may run with NINA-78
  powers; **untrusted public input is never executed as code**.
- **Critical gaps found before building**: Regal's request parser reads once
  (65 536 max), has no body looping/Content-Length/chunked/multipart parsing,
  truncates header values at the first `:`, has no cookie/query/url decoding
  helpers, exact-match routes, no JSON parser/serializer, no session/auth layer,
  no streaming/SSE, no sandbox for untrusted NINA snippets, and no dynamic
  class unload after `require`. A separate worker process (ideally NINA-78 or a
  small sidecar) is recommended for long LLM/chat jobs and snippet validation;
  job polling avoids needing SSE/WebSockets on Regal.
- **Recommended build order**: Phase 0 spike (Regal static site + dynamic NINA
  snippet load/restart + POST body limitation + mock chat worker + admin auth),
  Phase 1 Stück Core, Phase 2 Stück Snippets, Phase 3 Stück Studio, Phase 4
  hardening/later. Details and open decisions are in §11–§13.

---

## 1. What Stück is (clarified definition)

### 1.1 One product, three capability pillars

| Pillar | Reference model | What Stück builds | Runs on |
|---|---|---|---|
| **Stück Core** | WordPress (site/CMS/admin) | pages, layouts/templates, routing, assets, admin, auth/roles, preview/publish, revisions, basic SEO | Regal + NINA-78 |
| **Stück Snippets** | WPCode (code snippet manager) | snippet library, types/placements/conditions, activate/deactivate, revisions, safe mode, preview, import/export | Regal + NINA-78 + files/site store |
| **Stück Studio** | Base44 (AI app builder chat) | conversational front-end builder: generate/edit pages/templates/sections/CSS/JS/HTML (and optionally NINA-78 partials), draft preview, apply/publish/rollback | Regal admin UI + worker/LLM adapter |

"WP + base44 composition" therefore means **Stück composes the roles those
products play** (WordPress/WPCode for the public site + snippets; Base44 for
the conversational front-end builder) into **one NINA-78/Regal-based
replacement**. It does not mean running WordPress inside/next to Stück and it
does not mean calling Base44's cloud as a required backend/editor. (A future
optional “Base44 export/bridge” provider could exist in the Studio worker
adapter, but it is not an architectural dependency.)

### 1.2 What is a Stück snippet?

A **snippet** is a named, versioned piece of code or markup stored in the Stück
site tree and managed through the Stück admin, with:

- `slug` (ASCII `[a-z0-9-]+`), `title`, optional `description`, `tags`;
- `kind`: `html` | `css` | `js` | `nina`;
  - `html` / `css` / `js` are front-end artifacts (injected into slots or
    templates; JS/CSS as inline or linked assets);
  - `nina` is a server-side NINA-78 snippet (a class/view/partial loaded by
    NINA-78 and invoked while rendering a page or route) — the equivalent of
    WPCode's PHP snippets, but written in NINA-78 (strict grammar, contracts;
    no `for`/`case`/`unless`; Hash and top-level `require` exist since
    CP-49/CP-74);
- `placement` / auto-insert location (see §5.2);
- `conditions` (declarative rules, see §5.3);
- `priority` (integer order), `active` (`0`/`1`), `author`, timestamps,
  `revision`, `source_hash`;
- optional `locked`/`system` flag (built-in snippets cannot be deleted).

"NiNa/78 being the base for the snippets" means:
- the NINA-78 repository/language/runtime defines what a snippet is and how it
  is parsed/validated/executed;
- `nina` snippets are ordinary NINA-78 source files validated by the same
  interpreter/compiler/tests;
- Stück does not invent a second server language or copy snippet source into a
  foreign database (files/site store are canonical, with hashes/revisions).

### 1.3 What Stück is not (MVP non-goals)

- Not a PHP host: no WordPress plugin/theme compatibility, no PHP execution,
  no WP database schema, no WooCommerce.
- Not a Base44 clone: Studio builds the **front part** of Stück sites
  (pages/templates/sections/front-end snippets); it does not generate arbitrary
  full-stack apps, databases, auth systems or backend functions in MVP.
- Not a public code-execution service: visitors cannot submit or execute code;
  chat-generated artifacts are draft/validated/previewed/published by an
  admin; `nina` server snippets are privileged admin code.
- Not an integration project for WordPress/Base44/Base64: those are reference
  models only (Base44, not base64).
- Not an RV32/NeXS31 target deliverable: Stück runs on the host; RV32 profile
  is independent and untouched by this branch.

---

## 2. Reference model analysis

### 2.1 WordPress — what "WP replacement" covers

| WordPress capability | Stück Core equivalent | MVP? | Notes |
|---|---|---|---|
| Pages/posts, slugs, permalinks | Pages (and optional Notes/blog posts), draft/published, preview, revisions | MVP: pages + basic posts | file-backed site tree; no WP loop/taxonomy complexity in MVP |
| Themes/templates | HTML layout/templates with slots + CSS/JS assets; page template selection | MVP: one theme/layout + templates | no PHP theme ecosystem; Studio can generate/edit layouts |
| Plugins | Builtin Stück modules + snippets (front-end and NINA-78) | snippets replace small plugins | no third-party PHP plugin install |
| Admin panel | `/admin`: pages, snippets, Studio, settings, safe mode, revisions | MVP | server-rendered HTML + small local JS; same auth as admin API |
| Users/roles | Admin/editor roles, sessions, password hashing | MVP: admin login + 1–2 roles | multi-user/registration/comments later or drop |
| Media library | `site/assets` files; local/CLI management; upload endpoint later | partial | upload needs multipart/body-read extensions (v0.2 gap) |
| SEO | title/meta description/canonical/OpenGraph/sitemap.xml/robots.txt | MVP basics | no SEO plugin suite |
| REST/JSON API | internal admin JSON API; optional read-only public API | MVP internal | needs JSON support (see §7/§8) |
| Comments/search/forms/e-commerce/i18n | — | later/drop | explicit non-goals for v1 |
| WPCode snippets | Stück Snippets (see §2.2/§5) | MVP | key differentiator |
| Base44-style chat | Stück Studio (see §2.3/§6) | MVP | key differentiator |

**Scope warning:** "WordPress replacement" can absorb unbounded scope. Stück
v1 must target the subset needed to publish a Stück site (pages, layout,
snippets, admin, Studio), not full WP parity.

### 2.2 WPCode — what "WPCode-like interaction" maps to

Verified from WPCode's public feature/docs pages (accessed 2026-12-30):

| WPCode feature | Stück Snippets equivalent |
|---|---|
| Custom snippets: PHP, JS, CSS, HTML, Text and other code types | types `nina` (server-side NINA-78, PHP analogue), `html`, `css`, `js`; `text` can be `html` or later type |
| Enable/disable snippets, manage all in one place | list + active toggle (`0`/`1`), filters by kind/placement/tag/active; admin only |
| Auto-insert locations (sitewide header/footer, body, before post content, page-specific, etc.) | placements `head`, `body_start`, `body_end`, `content_before`, `content_after`, `shortcode`, `block` (see §5.2) |
| Smart conditional logic (logged-in, specific URL, page, etc.) | declarative condition rules: path equals/prefix/glob, page slug, auth/role, query has key, AND/OR lists (bounded; see §5.3) |
| Global header/footer scripts, meta tags, pixels | `head`/`body_end` snippets with `all` conditions; no hard-coded pixel integrations in MVP |
| Shortcodes / dynamic content elements | `[[stueck:slug]]` (or `[[snippet:slug]]`) placeholder in page/template content rendered by Stück Core |
| Advanced code revisions (code + all options, who changed it, restore) | full-record snapshot per save (code, kind, placement, conditions, priority, active, title/tags), author, timestamp, diff/restore |
| Safe error handling / safe mode | pre-save validation, last-known-good, per-snippet error log, global **safe mode** disabling all snippets while admin/site stay up, one-click disable offending snippet |
| Code snippets library / cloud / generators | local snippet library + import/export bundle; later shared library/export; no cloud dependency in MVP |
| Gutenberg/block integration | Stück page editor supports snippet block placeholder/token and Studio; no Gutenberg compatibility |

**Important difference:** WPCode's PHP snippets are privileged code running
inside WordPress with full PHP powers (that is also their risk). Stück's `nina`
snippets are the analogous privileged server-side code, with two additional
concerns due to the NINA-78/Regal substrate: (a) NINA-78 has no sandbox, and
(b) Regal is a single-threaded cooperative actor server where a bad snippet
can hang or crash the process. Mitigations: admin-only authoring, validation,
worker-based pre-publish checks, safe mode, restart-on-publish, and later an
isolated snippet worker (see §7–§9). Front-end snippets (`html`/`css`/`js`) do
not execute in the server process and are the safest MVP scope.

### 2.3 Base44 — what "chat for building the front part" maps to

Verified from Base44 developer docs (accessed 2026-12-30): Base44 is an AI app
builder that generates an app (frontend + backend: data entities, auth,
functions) from a chat prompt, with live preview/iteration, publish, custom
domains, GitHub sync, and AI agents/automations.

| Base44 capability | Stück Studio equivalent (MVP) |
|---|---|
| Chat prompt → generated frontend + backend app | Chat prompt → generated/edited **front-end artifacts** for the Stück site: pages, layouts/templates, sections/components, CSS, JS, HTML snippets, page metadata; backend/auth/storage remain Stück Core |
| Live preview of generated app | Draft site preview URL with admin token/cookie + iframe; render draft artifacts |
| Iterate via follow-up prompts | Maintain conversation/project context; each turn proposes a patch set (diff) against the draft workspace |
| Apply/publish/deploy | Apply selected patch to draft, preview, then publish draft snapshot atomically to live; rollback to previous snapshot |
| Custom domains/HTTPS/hosting | Stück Core + reverse proxy; Studio doesn't manage hosting in MVP |
| Data entities, auth, backend functions | Provided by Stück Core (pages, snippets, admin auth), not generated by chat in MVP |
| AI agents/automations/workflows | Later (e.g., scheduled content refresh, image generation); not MVP |
| Plan/credits/quotas | Provider-level quotas + Stück-side per-job token/request budget + audit log |
| GitHub 2-way sync / export | Later: Stück site tree is files and can be git-versioned externally |

**Scope decision:** Studio is a **front-end builder**, not a full-stack app
generator. It should output declarative/front-end artifacts (HTML/CSS/JS,
layout/page definitions, snippet records) in the MVP. Generating executable
`nina` server snippets from chat is possible later only with validation,
review, and an execution boundary; otherwise keep `nina` snippets
admin-authored.

---

## 3. Architecture on Regal / NINA-78

### 3.1 Component diagram

```
                       Internet
                          |
             TLS reverse proxy (Caddy/nginx)  [optional NINA78_TLS=1 later]
                          |
            +-------------+-----------------------------+
            |                                           |
      public :80/443 side                       admin side (/admin)
      StueckApp < RegalApp (NINA-78)             StueckApp routes
      - route parser/public renderer            - admin HTML/JS UI
      - page/template loader                    - admin JSON API
      - snippet resolver + injector             - Studio chat endpoints
      - static assets via read_file             - snippet CRUD/revisions
            |         ^                                  |
            |         |                                  v
      site/ (files, canonical)                   job queue (file/Graph/Property)
      site/pages/*                               +--------------------+
      site/templates/*                           | stueck-worker      |
      site/snippets/*                            | (separate process: |
      site/assets/*                              |  chat/LLM jobs,    |
      site/snapshots/*                           |  validation,       |
            |                                    |  preview builds)   |
            |                                    +---------+----------+
            |                                              |
            +---------------- NINA-78 runtime ------------+--> LLM provider
                                                               (HTTPS API, optional)
   NINA-78 repo: language/runtime/builtins/tests + Stück sources/snippets
```

### 3.2 Why a separate worker process?

- Regal's `RegalApp#handle` handles one HTTP request at a time per connection
  actor; NINA-78's actor scheduler is cooperative on **one OS thread** (with
  I/O yields in actors). Outbound LLM calls can take seconds/tens of seconds,
  streaming, retries; blocking `tcp_connect`/`getaddrinfo` or TLS handshake
  would stall other requests. Long jobs do not belong in the request actor.
- Job-based polling fits Regal's request/response model: admin UI `POST`s a
  prompt → gets `job_id` → polls `GET /admin/api/studio/jobs/<id>` (no SSE or
  WebSocket needed); worker advances the job and writes results/patches.
- Snippet validation (NINA-78 parse/compile/smoke run), HTML/CSS/JS checks and
  draft preview builds also run in the worker, so a crash or hang in
  validation never takes down the public server.
- The worker can be:
  - **Option W1 — NINA-78 worker** (preferred long-term for the "all NINA"
    stack): a standalone compiled/interpreted NINA-78 process using the
    existing `tls_connect`/`tls_read`/`tls_write` builtins (with
    `NINA78_TLS=1`) plus new JSON/HTTP client helpers; or
  - **Option W2 — small sidecar adapter** (fast MVP path): a minimal worker
    that calls the LLM API and exposes a tiny file/property protocol to Regal;
    Stück Core remains NINA-78. Choose after Phase 0 measures how much JSON/SSE
    work W1 needs (see §7–§8).

### 3.3 Request/render flow (public site)

1. Client sends `GET /snippets/hello-actor` (or any page path) to Regal.
2. `StueckApp#call(env)` parses path (custom parser; exact-match `dispatch`
   is too limited), maps `/`/`<slug>`/`/snippets/<slug>`/`/admin/...` routes.
3. For a page: load `site/pages/<slug>` (or index/template) from the site
   store; load the chosen layout `site/templates/<name>.html` or NINA-78 view;
   resolve the page's ordered blocks/tokens.
4. Snippet resolver selects active snippets matching:
   - placement slots (`head`, `body_start`, `body_end`, `content_before`,
     `content_after`, shortcode token in content);
   - declarative conditions against request/page/auth context;
   - sorted by priority, deterministic tie-break by slug.
5. For each snippet:
   - `html`/`css`/`js`: inject text/markup into the correct slot (head CSS/JS
     wrappers, body HTML, shortcode position); no server execution;
   - `nina`: call the NINA-78 snippet class/method (loaded via `require(path)`
     or compiled into the server) to produce HTML; errors are caught/logged
     and the page can fall back depending on safe-mode policy.
6. Assemble `<!doctype html>` with `<head>` slots, body slots, content and
   page meta; return `200 text/html; charset=utf-8` with `Cache-Control`/`ETag`
   derived from page/snippet snapshot hash.
7. 404/500 pages are rendered by the same layout with safe-mode/fallback
   content; unknown slugs never leak filesystem paths.

Static assets `/assets/<path>` are served by a strict path validator
(`[A-Za-z0-9._/-]`, no `..`, resolved under `site/assets/`), `read_file`, and
proper `Content-Type`/`nosniff`; `site/` data files are never directly
reachable by URL.

### 3.4 Site tree and canonical storage

Proposed on-disk layout (files are inspectable/git-versionable; no DB server):

```
site/
  config                       # site title, base_url, theme, safe_mode default...
  pages/
    <slug>.meta                # title, template, status, seo, timestamps, author
    <slug>.html                # page content (HTML/blocks/shortcode tokens)
  templates/
    layout.html                # {{title}} {{meta}} {{snippets_head}} {{content}} ...
    page.html, snippet.html    # optional alternative templates
  snippets/
    <slug>.meta                # kind, placement, conditions, priority, active,
                               # author, revision, source_hash, timestamps
    <slug>.html|.css|.js|.nina # snippet source (one file based on kind)
    revisions/<slug>/<rev>.*   # full snapshot record + source (or diff+meta)
  assets/                      # images/fonts/downloads (served via /assets)
  snapshots/
    <rev>/...                  # published/draft snapshots for Studio publish/rollback
  sessions/ or auth store      # admin users/sessions (or Property/Graph)
draft/                         # Studio workspace (or site/.draft) before publish
```

Notes:
- Metadata files should be simple, parseable by NINA-78 without JSON in MVP
  (e.g., `key=value` lines / Property format); if JSON builtin is added,
  `.json` metadata is fine. MasgPack/`Property`/`Graph` are alternatives for
  metadata/sessions/jobs, but **code and page content should stay plain files**
  (easy diff, export, git).
- Published vs draft: simplest atomic publish is a directory swap/symlink or
  snapshot copy at `site/` vs `site.draft/`; snippet saves can apply live after
  validation or stage for preview depending on admin action. Revisions are
  per snippet + global Studio page snapshots.
- Publishing/updating a `nina` snippet may require a server restart if dynamic
  `require` cannot redefine classes/unload old ones (see §7); front-end
  snippets can take effect without restart if read per request or cache-busted.

### 3.5 Route sketch (Stück on Regal)

| Route | Method | Purpose |
|---|---|---|
| `/` | GET | home page |
| `/<slug>` | GET | page by slug (and `/snippets/<slug>` catalogue/detail if used) |
| `/assets/<path>` | GET | static asset with strict validation |
| `/sitemap.xml`, `/robots.txt` | GET | SEO basics (generated) |
| `/admin` | GET | admin UI shell (login redirect/session) |
| `/admin/login` | GET/POST | admin auth |
| `/admin/api/pages...` | GET/POST | page CRUD/preview/publish |
| `/admin/api/snippets...` | GET/POST | snippet CRUD, toggle, revisions, import/export |
| `/admin/api/studio/jobs` | POST | start chat/generation job |
| `/admin/api/studio/jobs/<id>` | GET | poll job status/plan/diff/preview |
| `/admin/api/studio/apply` | POST | apply patch set to draft |
| `/admin/api/studio/publish` | POST | publish/rollback snapshot |
| `/admin/api/safe-mode` | POST | toggle global safe mode |
| `/health` | GET | liveness/version/snapshot hash |

All admin routes require session auth + CSRF token for mutations; JSON request
/response bodies require the JSON gap in §7 to be solved (or a minimal
line-based protocol for Phase 0). Regal exact routes can be generated for known
paths; dynamic slugs need a custom `call` parser.

---

## 4. Stück Core (WordPress replacement) — functional scope

### 4.1 Pages, templates, assets

- Page = metadata (`title`, `slug`, `template`, `status` draft/published,
  `seo_title`, `seo_description`, `canonical`, `updated_at`, `author`) +
  content HTML/blocks with snippet placeholders.
- Layout template = HTML with slots: `{{title}}`, `{{meta}}`, `{{snippets_head}}`,
  `{{body_start}}`, `{{content}}`, `{{content_before}}`, `{{content_after}}`,
  `{{snippets_body_end}}`, `{{nav}}`, `{{footer}}` (exact syntax to freeze in
  coding plan; NINA-78 does the substitution without a new template language).
- Templates are plain HTML files (Studio-friendly, no PHP); dynamic parts are
  `nina` snippets or NINA-78 renderer code. Optional multiple templates per
  page (e.g., `page`, `snippet-detail`, `blog`).
- Preview: `draft` pages/snippets render only for logged-in admin via preview
  token/URL; live pages render published snapshot only.
- Publish: atomic snapshot promotion; previous snapshots retained for rollback.
- Navigation/menu: simple `site/nav` structure or snippet; no WP menus/plugins.
- Media: `site/assets/` served read-only; admin upload deferred (needs request
  body/multipart support); local/CLI insertion is enough for Phase 1.

### 4.2 Admin and auth

- Admin UI at `/admin`: login, pages list/edit, snippets list/edit, Studio
  chat, snapshots/revisions, settings, safe mode.
- Auth MVP: password login for one admin (config/env or hashed credential in
  site store) using existing builtins `hash_password`/`verify_password`
  (PBKDF2-HMAC-SHA256, 600k iterations — note CPU cost per login is intentional
  and blocks the single-threaded server; run auth in worker or accept rare
  login pauses) + random session tokens (`random_bytes_hex`) +
  `token_compare` constant-time comparison + cookie session table. Add
  CSRF tokens for mutations, SameSite=Strict/Lax, HttpOnly, Secure behind TLS.
- Roles: MVP `admin` only, optionally `editor` (pages/front-end snippets, not
  `nina` snippets or settings) later. Multi-user registration/public accounts
  are not in MVP (defer until needed; avoids Base44-style auth scope).
- Admin API is JSON (see §7 gap); sessions stored in files/Property with
  expiry; logout invalidates.

### 4.3 SEO and public behavior

- Per-page title/description/canonical/OG tags in `<head>`; `sitemap.xml` from
  published pages; `robots.txt`; clean ASCII slugs; 404 page; redirects map
  (later).
- Server-rendered HTML means no SPA SEO problem (unlike Base44's SPA hosting
  constraint); keep HTML readable with snippets injected in deterministic
  order.
- Caching: rendered HTML can be cached by snapshot hash/revision; `ETag`;
  reverse proxy cache with purge on publish; admin/preview bypass.

---

## 5. Stück Snippets (WPCode-like interaction)

### 5.1 Snippet record (draft schema)

```
slug        string  [a-z0-9-]{1,64}
title       string
description string (optional)
kind        "html" | "css" | "js" | "nina"
placement   "head" | "body_start" | "body_end" | "content_before"
            | "content_after" | "shortcode" | "block"        (MVP: first six)
conditions  list of declarative rules (see §5.3)
priority    integer (lower first; stable tie-break by slug)
active      0 | 1
code        text (source file; .html/.css/.js/.nina)
author      string
created_at / updated_at
revision    integer
source_hash sha256(code + canonical metadata)
```

Storage: `<slug>.meta` + `<slug>.<ext>` + `revisions/<slug>/<rev>` snapshots;
import/export is a bundle of these records (zip/tar or directory + manifest).

### 5.2 Placements / auto-insert locations

| Placement | Injection |
|---|---|
| `head` | inside `<head>` before `</head>`: CSS in `<style data-stueck-snippet="slug">`, meta/script/HTML as given |
| `body_start` | immediately after `<body>` |
| `body_end` | before `</body>` |
| `content_before` | before page content container |
| `content_after` | after page content container |
| `shortcode` | wherever `[[stueck:slug]]` (exact token syntax TBD) appears in page/template content; if both placement=shortcode and inline token? explicit shortcode placement/token only |
| `block` (later) | page block/region registry, e.g. `{{block:hero}}` or page JSON blocks |

Ordering: snippets for a slot sorted by `priority` ascending then `slug`;
`data-stueck-snippet` attributes allow debugging/testing without leaking
source paths. CSS/JS snippets are emitted as inline blocks in MVP (no bundler);
later an asset pipeline can aggregate/minify with cache keys by source hash.

### 5.3 Conditions (declarative, no code)

MVP rule object (stored in `.meta`; parser in NINA-78):

- `all` (always true);
- `path_equals "<path>"`, `path_prefix "<prefix>"`, `path_glob "<pattern>"`
  (simple `*`/`?` implementation in NINA-78 or builtin; no regex);
- `page_slug "<slug>"`, `page_id "<slug>"` (same until IDs exist);
- `auth "anonymous" | "admin" | "editor"` (or `logged_in` bool);
- `query_has "<key>"` (query string parsed to key/value pairs);
- conditions combine as `match_all` (AND) or `match_any` (OR) over a bounded
  list (e.g., max 16 rules); no user-defined expressions.

Evaluation happens when resolving snippets for a request/page; preview mode
shows which snippets matched (admin debug panel). Site-wide header/footer
scripts = `placement=head/body_end` + condition `all`.

### 5.4 Lifecycle, revisions, safe mode, validation

- **Create/edit:** admin form (title, slug, kind, placement, conditions,
  priority, active, code editor textarea with optional local syntax
  highlighting). Saving validates slug/kind/placement/conditions/size caps;
  increments revision; stores full snapshot with author/options.
- **Toggle active:** one click; active=0 snippets are never injected/executed
  (but retained/revisable). Safe mode global override disables all snippets
  while site/admin stay up; admin shows notice with link to disable offending
  snippets. Safe mode stored as a config flag/env `STUECK_SAFE_MODE=1`.
- **Revisions:** list/diff/restore full record; restore creates a new revision
  (like WPCode revisions preserve all options, not only code).
- **Preview:** admin preview renders a page in draft mode with draft/active
  snippets; for `nina` snippets validation runs before save, and a preview
  render can run in the worker with timeout.
- **Validation:**
  - `html`: balanced/size checks + escaping policy (raw HTML allowed for
    admin; script tags allowed like WPCode but warn; CSP note);
  - `css`: size cap, basic syntax sanity (brace balance), no server eval;
  - `js`: size cap, optional lint if worker has a JS parser? MVP syntax smoke
    only (no browser execution in server);
  - `nina`: parse/resolve/compile-or-run smoke test in worker; contracts
    enforced; must render sample page without error; no network/secrets in
    smoke harness; reject if it exceeds step/time/memory budget.
- **Error handling:** each request records snippet render errors in a log
  (file) with slug/revision/error without crashing page (for `nina`, if caught;
  process crashes require supervisor restart + safe mode auto-enable flag
  file); admin error panel lists last errors; last-known-good revision can be
  restored.
- **Import/export:** export selected/all snippets as a bundle with metadata +
  revisions (or current snapshot + history optional); import validates and
  stages for review; no cloud library in MVP.

### 5.5 `nina` snippets — execution model and constraints

This is the riskiest part of the WPCode equivalence; Phase 0 must test it.

- NINA-78 has a `require(path)` builtin that loads a `.nina` file at runtime
  into the program/class table (documented for `lib/gfx.nina`); a
  method-prologue `require "file"` clause is rejected by the resolver, so
  runtime loading uses the builtin call (or files are concatenated/compiled at
  build time).
- Dynamic `require` adds classes to the interpreter program; there is no
  unload/replace/GC for class definitions, and compiled/bytecode/rv32 modes
  embed source at compile time (no arbitrary new source execution assumed).
  Therefore:
  - loading a new/edited `nina` snippet may require restarting the Stück
    server (supervisor restart, or publish endpoint sets restart flag/safe
    mode and exits cleanly for systemd to restart); Snippet active toggle for
    `nina` snippets also needs restart/recompile unless preloaded at boot;
  - class names must be unique/namespaced per snippet+revision to avoid
    collisions if loading multiple revisions without restart (memory growth);
  - best MVP approach: treat `nina` snippets as privileged admin extensions
    loaded at boot (or via a controlled restart on publish), not hot-reloaded
    per request; front-end snippets hot-reload from files.
- Security/robustness: NINA-78 snippets run with NINA-78 builtins (file, TCP,
  TLS, actors, etc.) — same trust level as WPCode PHP snippets. Do not allow
  unauthenticated snippet creation, and do not execute chat-generated `nina`
  code without explicit admin approval. A future isolated worker could render
  `nina` snippets in a separate process with timeouts/limits; in-process
  admin-trusted snippets plus safe mode are acceptable for a single-operator
  self-hosted MVP if documented.
- If Phase 0 shows dynamic `require` is too fragile in server mode (memory,
  class reload, interpreter-only feature), fallback: `nina` snippets are
  selected from a precompiled registry built at startup/restart from
  `site/snippets/*.nina`; publishing stages files then triggers restart.

---

## 6. Stück Studio (Base44-like chat for the front part)

### 6.1 What the chat does

- Admin opens `/admin/studio`: chat panel + preview iframe + files/diff panel.
- Admin asks in natural language: "build a landing page with a hero, snippet
  cards, dark header, and a contact CTA"; follow-ups iterate.
- Studio proposes a **patch set** against the draft workspace:
  - create/update/delete front-end files under `site/` allowlist:
    pages, templates/layouts, `html`/`css`/`js` snippets, assets references,
    page metadata;
  - optionally create/edit `nina` snippet drafts only behind an explicit
    "generate server snippet code" permission and validation/review gate.
- Admin sees diff, applies to draft, previews rendered draft pages, then
  publishes/rolls back. Conversation history/audit records prompt, model,
  patch set, apply/publish events.

### 6.2 Generation contract (structured patches)

The LLM adapter must return structured output, not shell commands:

```
{
  "summary": "short explanation",
  "operations": [
    {"op": "create|update|delete", "path": "site/pages/home.html", "content": "..."}
  ],
  "notes": "..."
}
```

Rules enforced by Stück (worker/validator, not trusted to the model):
- paths restricted to allowlisted roots (`site/pages/`, `site/templates/`,
  `site/snippets/` for front-end kinds, maybe `site/assets/` metadata only);
  reject `..`, absolute paths, symlinks, `.meta`/config unless explicitly
  allowed; size caps per file/patch;
- content of `nina` snippets rejected in MVP unless permission flag; front-end
  snippets/HTML sanitized only by policy (admin preview), not executed server-side;
- apply patch only to draft; never auto-publish; no arbitrary host writes/no
  shell/no network except configured LLM provider;
- preview build/validate before admin sees success; errors returned as
  diagnostics to chat for retry.

### 6.3 Job flow and worker protocol

1. `POST /admin/api/studio/jobs` `{conversation_id, prompt, context?}` →
   create job record (queued), return `job_id`.
2. Worker polls/claims job (file/Graph/Property queue), builds bounded prompt
   context (site map, relevant current page/snippet source, instructions,
   previous turns), calls LLM provider over HTTPS (TLS optional build), parses
   JSON, stores response/patch set/errors, marks job done/failed with token/
   cost metadata.
3. Admin UI polls `GET /admin/api/studio/jobs/<id>` (e.g., 1 s backoff);
   displays assistant message + diff; admin clicks Apply → `POST .../apply`
   applies selected ops to draft workspace (re-validated); Preview opens draft
   URL; Publish promotes snapshot; Rollback restores previous snapshot.
4. No SSE/WebSocket required; timeout/retry handled by worker. Regal stays
   responsive for public pages.

Secrets/provider config live in environment/file outside repo
(`STUECK_AI_API_KEY`, `STUECK_AI_BASE_URL`, `STUECK_AI_MODEL`); never exposed to
browser; mock provider (deterministic fixture responses) is required for
offline tests/golden snapshots.

### 6.4 Prompt/context policy and safety

- Include only relevant site files (not secrets, not `.meta` with sessions);
  cap total context size; treat existing page/user content as untrusted data
  (delimit/escape; warn against prompt injection).
- Per-site/per-day quotas (jobs, tokens, bytes), rate limits, admin-only
  access; log prompts/patches/apply events; allow disabling chat via config.
- Preview served on a separate origin/port or sandboxed iframe with CSP;
  admin session cookie not accessible to preview content? (draft preview by
  same admin; still avoid running injected JS with admin cookie if possible —
  use tokenized preview URL and SameSite isolation; decide in coding plan).
- Rollback and backups mean a bad generation never destroys the live site.

### 6.5 Provider options (discovery)

| Option | Pros | Cons |
|---|---|---|
| **W1 — NINA-78 worker** | Same language/runtime as Stück; `tls_*` builtins exist with `NINA78_TLS=1`; no extra runtime | NINA-78 lacks JSON parser/SSE/HTTP client framing; needs new builtins (`json_*`, HTTP response/body helpers, SSE/line parsing or non-streaming JSON responses); `getaddrinfo`/TLS blocking okay in worker process |
| **W2 — small sidecar worker** (e.g. script/python/node) | Fast MVP; battle-tested HTTP/JSON/SSE clients; worker is isolated from Regal | Adds non-NINA runtime/dependency/deploy unit; still Stück Core/Regal/snippets are NINA-78; keep protocol trivial (files/Property lines or small JSON over localhost) |
| **W3 — optional external provider/bridge** | e.g. later route generation to Base44/other builder API or import generated artifacts | Not required; vendor dependency/lock-in; only as optional adapter after MVP |

Recommendation: Phase 0 builds the job queue + mock provider + worker protocol;
test W1 feasibility (what minimal JSON/HTTP builtins are needed). Use W2 only
if W1 would delay the MVP substantially; preserve a provider interface so the
worker can be swapped for NINA-78 later. In all cases, Stück itself stays
NINA-78/Regal.

---

## 7. NINA-78 / Regal capability gaps and proposed increments

These are real gaps found in this repo; most need new builtins/tests following
the project rules (add to `src/builtins.c` table + `src/resolve.c` whitelist;
no allocation in `src/*.c` outside `arena.c`/`main.c` for `make check-alloc`;
tests/golden/CLI; strict NINA grammar). **Deep dive:** see
`STUCK_GAPS_DISCOVERY.md` for verified source behavior, options, builtin API
sketches and Phase 0 experiments for every row below.

| # | Gap | Why Stück needs it | Proposed increment / decision |
|---|---|---|---|
| G1 | Regal request parser reads once (65 536 max), ignores `Content-Length`/chunked/multipart; header value truncates at `:` and keeps leading space; no query/cookie decode | admin POST/JSON API, auth forms, snippet save, Studio job POST, future uploads | extend Regal/Stück request parser or add builtins: read headers+body loop capped (e.g. 64 KiB MVP / larger later), trim header values, URL-decode query, cookie parser; keep `RegalApp` compatible; tests |
| G2 | No JSON parser/serializer in NINA-78 (Hash exists CP-49; can represent JSON objects with String keys) | admin API responses/requests, Studio patch JSON, LLM API, manifest/export | add `json_parse`/`json_stringify` builtins mapping objects to Hash/arrays/scalars; or keep JSON inside W2 worker and use line/Property protocol to Regal in Phase 0; design + C tests (see GAPS §4) |
| G3 | Sessions/auth/CSRF/cookies | admin login, roles, Studio/snippet auth | pure NINA + property store using existing `hash_password`/`verify_password`, `random_bytes_hex`, `token_compare`; cookie parsing from G1; CSRF token; PBKDF2 login blocks single thread (worker or accept) |
| G4 | Outbound HTTP/TLS/SSE for LLM | Studio provider calls | `NINA78_TLS=1` has `tls_connect/read/write`; add HTTP/JSON helpers for W1, or use W2 sidecar/worker; separate process avoids blocking Regal; keep provider abstraction |
| G5 | Dynamic `nina` snippet loading/reload (`require` exists CP-74 but no class unload/replace; require-once keyed by path; actor-per-connection state) | WPCode-like server snippets | Phase 0 `require` lifecycle/live-reload experiments; boot-load + restart-on-publish (or precompiled registry); unique class names; validation worker; safe mode (see GAPS §7/§13) |
| G6 | Template/substitution helpers | layout slots/render pages without new template language | use NINA-78 string concat/split or small helper builtins (`replace`/`join` if missing); freeze placeholder syntax; no external template engine |
| G7 | Static file serving/security | assets/pages/snippets read from disk | `read_file` + strict path allowlist/`..` rejection; no serving `.meta`; MIME map; size cap; tests for traversal |
| G8 | Media upload (multipart) | admin image uploads | defer; local/CLI assets in MVP; later add body loop + multipart/binary upload (G1) |
| G9 | Caching/ETag/atomic publish | performance/safe publish | snapshot hash/cache map in NINA/worker; atomic dir swap; reverse proxy cache; invalidation on publish |
| G10 | Jobs/queue | Studio/validation async | file/Property/Graph job records + worker process; polling API; lock/claim/retry; mock provider |
| G11 | Validation tooling & isolation | snippet safety (actor crash through `actor_drain()`, 100k-step budget, no try/catch, no sandbox) | front-end snippets first; NINA parse/compile smoke in worker; runner process or admin-trusted + restart/safe mode; step/time/memory budgets; safe mode + error log (see GAPS §13) |
| G12 | Admin UI assets | WPCode-like editor/Studio | server-rendered HTML + small local vanilla JS/CSS under `site/admin/` (or `stuck/admin/` static); no CDN; optional local syntax highlighter; test via curl/headless? |

Also note existing NINA-78 constraints that shape Stück:
- no `for`/`case`/`unless`/ternary/interpolation; strict grammar/contracts;
  regex absent; method-prologue `require` clause unsupported (top-level
  `require`/builtin `require(path)` exist CP-74); Hash exists CP-49;
  leading-zero literals rejected;
- `make check-alloc`; library files classes only; new builtins in both tables;
- Regal `RegalApp#handle` keep-alive cap 100 requests/connection; 64 KiB
  `SP_TCP_READ_MAX`; `tcp_write` loops; blocking connect/getaddrinfo;
- `NINA-78 compile` embeds source in standalone binary (~148 KB measured
  CP-33) — good for deployment of Stück server/worker; dynamic changes to
  NINA source not compiled in require interpreter mode or restart/rebuild.

---

## 8. Security, trust and failure modes

### 8.1 Trust tiers

1. **Admin-authored `nina` snippets** — privileged server code, same trust as
   WPCode PHP snippets; admin-only; validated/previewed; safe mode; restart
   policy.
2. **Chat-generated front-end artifacts** — untrusted model output staged in
   draft; validated (paths/sizes/kinds), reviewed via diff/preview, never
   auto-published; `nina` generation disabled by default.
3. **Admin-authored front-end snippets/pages** — raw HTML/CSS/JS as intended
   (XSS possible by design like WPCode); admin trusted; preview isolated.
4. **Public visitors** — anonymous read-only; never execute code; no snippet/
   page authoring; public forms/comments not in MVP (if added, input escaped
   and never becomes code).

### 8.2 Threat checklist

| Threat | Mitigation |
|---|---|
| Path traversal via slugs/assets/snippet/Studio paths | strict slug regex; allowlisted roots; reject `..`, NUL, absolute/symlink escape; resolved-path prefix check; tests |
| XSS via snippets/pages/Studio output | admin trust for raw HTML/CSS/JS; escape dynamic values (title/meta/query); CSP header; preview in sandboxed iframe/separate token; no admin cookie in preview if feasible |
| Auth bypass/CSRF/session fixation | PBKDF2 hashes, random session tokens, HttpOnly/Secure/SameSite cookies, CSRF tokens on mutations, constant-time compares, session expiry, rate-limit login |
| LLM prompt injection / malicious patch | treat site content as data; structured patch JSON; allowlisted paths/ops/size caps; draft only; human apply/publish; no shell; no secrets in prompts; audit log |
| LLM cost abuse / DoS | admin-only, per-job/per-day quotas, timeouts, worker isolation, job size caps, provider key server-side only |
| `nina` snippet crash/hang/infinite loop | worker validation with budgets; safe mode; supervisor restart; later isolated snippet worker/timeouts; limit admin trust |
| Secrets exposure | env/files outside repo; never in site/ or git; redact logs/prompts; separate preview token; TLS at proxy |
| Static/site data leak | only `/assets` and rendered pages served; never raw `site/pages|snippets|config`; `nosniff`; no directory listing |
| Cache poisoning/stale publish | cache key includes snapshot hash/revision; purge on publish; draft bypasses cache; deterministic render |
| Dependency/vendor risk | reverse proxy only infra; LLM provider optional; mock provider tests; site files portable/git-versionable |

### 8.3 Failure and recovery

- **Regal crash/restart:** supervisor auto-restart; safe mode flag prevents
  bad snippet from breaking loop; last snapshot still on disk; health check.
- **Bad snippet publish:** one-click deactivate/restore revision; safe mode
  disables all snippets without losing admin; error log points to slug.
- **Worker/LLM outage:** chat jobs fail gracefully with retry/cancel; public
  site and snippets unaffected; mock/offline mode for development.
- **Publish interrupted:** stage snapshot in temp dir, fsync/rename atomically;
  keep previous snapshot; recover on boot.
- **Backups:** `site/` directory + snapshots are plain files; tar/git backup;
  restore = replace site dir and restart if `nina` snippets changed.

---

## 9. Local development, deployment, observability

### 9.1 Local dev (repo rules)

- All scratch/generated under `./tmp` or `./build*`; no writes to `~`/system
  temp by project scripts.
- Fixture site under `tmp/stueck_site/` or repo `examples/stuck/` (choose in
  coding plan); test shell scripts like `tests/run_regal.sh` (start Regal app
  on localhost, curl pages/admin API, kill, assert); deterministic fixture
  snippets/pages; mock LLM provider script for Studio tests (no network).
- Build/run: `cat examples/regal.rb stuck/stueck.nina > tmp/stueck_server.rb`
  or runtime `require`/compiled standalone `./build/NINA-78 compile ...` once
  architecture fixed; optional `NINA78_TLS=1` build for TLS/TLS-LLM work.
- No C changes required for Phase 0 doc/spike unless adding G1/G2 builtins in
  a later increment; any new builtin gets `src/builtins.c` + `src/resolve.c` +
  unit/golden tests + `make check-alloc` + full gates before commit.
- Branch `Stück` stays in NINA-78 repo during discovery; if Stück becomes a
  separate repo, keep NINA-78 language/snippets source here and extract
  `stuck/` later (branch naming/ASCII decision in §12).

### 9.2 Production layout (proposed)

- Reverse proxy Caddy/nginx: TLS, HTTP→HTTPS, security headers (CSP/HSTS/
  nosniff/frame), request size/time limits, rate limit admin/login/Studio,
  optional cache; proxy `/` to Regal `127.0.0.1:8080`; `/admin` IP allowlist/
  VPN optional; never expose Regal/Firewall port directly.
- Supervisor/systemd runs `stueck` (Regal) and `stueck-worker`; restart
  policies; read-only code/install dirs, writable `site/`, logs, job dir.
- Backups/snapshots; monitoring `/health` + external uptime; log rotation.
- If using NINA78_TLS=1 directly, still put security/rate limits at proxy or
  verify NINA TLS maturity first.

### 9.3 Observability (minimal)

- Regal/proxy access logs with status/latency; snippet error log (file) with
  slug/revision/message; Studio job log (prompt hash, model, tokens, apply/
  publish/rollback events, errors); `/health` returns snapshot/revision/hash
  and safe-mode flag; admin dashboard shows snippet errors/Studio job status.

---

## 10. Costs, licensing, portability

- **Licensing:** NINA-78 MIT; Stück code in this repo MIT; no WordPress/Base44
  dependency/licence needed. If importers for WordPress/WPCode content are
  added later, respect their licences (WP GPL, WPCode proprietary — don't
  copy code, only read exported data the user owns). LLM provider terms apply
  to chat usage; user content licence/ToS if public site later.
- **Costs:** self-hosted VPS + domain + TLS (free) + optional LLM API usage
  (the only variable cost; keep quotas/mock tests); no Base44/WP hosting
  subscriptions required.
- **Portability:** site tree is plain files/snapshots + NINA-78 source; easy
  backup/export; no proprietary cloud database; Studio provider abstracted so
  local/other LLM can replace cloud provider.

---

## 11. Phased roadmap (discovery-level)

### Phase 0 — Spike (1–2 days, go/no-go)

1. Serve a tiny Stück-like site from `StuckApp < RegalApp`: pages from
   `site/`, layout slots, static asset, 404; shell test like `run_regal.sh`.
2. Snippet injection test for `html`/`css`/`js` placements + conditions
   (hardcoded/fixture data without full admin API) — proves WPCode-like
   injection on Regal.
3. Test `nina` snippet dynamic `require` in interpreter server: load file,
   render, edit/reload behavior, class collision/memory/restart behavior;
   decide precompiled-at-boot vs restart-on-publish vs worker.
4. Test Regal POST body limitation (send >1 chunk/small body), confirm need for
   G1 request parser; test JSON gap (decide G2 builtin vs worker sidecar).
5. Prototype admin auth with `hash_password`/`verify_password` + cookie
   session (optional tiny fixture) and Studio job queue with mock provider +
   polling; no real LLM/network needed.
6. Write short findings/decision note (root-level or DEVLOG) before coding plan.

### Phase 1 — Stück Core MVP

- Site tree + page CRUD/preview/publish/snapshots + templates/layout slots +
  static assets + routing/404 + SEO basics + `/health`.
- Admin UI/login/sessions/CSRF; safe mode toggle; validation/error log.
- Request parser/JSON/auth increments (G1/G2/G3 as needed) with C tests and
  project gates; ASCII `stueck` paths.

### Phase 2 — Stück Snippets (WPCode-like)

- Snippet CRUD/list/filter/toggle, revisions/diff/restore, import/export,
  conditions/placements resolution, shortcode token, preview/debug matched
  snippets, safe mode integration, validation, error panel.
- `html`/`css`/`js` full MVP; `nina` snippets according to Phase 0 decision
  (admin-only, preload/restart, validation worker).

### Phase 3 — Stück Studio (Base44-like chat)

- Job queue/worker + mock provider tests; provider adapter (W1 or W2 chosen);
  chat UI with conversation history/diff/apply/preview/publish/rollback;
  patch path/size/kind validation; quotas/audit; front-end artifacts first,
  optional `nina` draft generation gated.

### Phase 4 — Later / hardening

- Media uploads/multipart, multi-user roles, search/comments/forms optional,
  static export/cache pipeline, RSS/i18n, WordPress WXR import / WPCode
  snippet import, git integration/export, native TLS, isolated snippet
  worker, Studio agents/workflows/images, optional external-provider bridge.

---

## 12. Open questions / decisions requested

1. **Confirm the corrected definition:** Stück is a self-contained WordPress
   replacement on Regal/NINA-78; WordPress/WPCode and Base44 are reference
   models only, not services to integrate. (Assumed from your clarification.)
2. **MVP snippet kinds:** start with front-end `html`/`css`/`js` snippets and
   add `nina` server snippets in Phase 2 after the Phase 0 reload test, or must
   `nina` snippets ship in the first MVP?
3. **`nina` snippet trust/execution:** admin-trusted in-process (WPCode PHP
   analogue) with restart/safe mode acceptable, or require isolated worker/
   sandbox from day one?
4. **Studio provider/worker:** which LLM provider/API and quota/budget? Is a
   small non-NINA sidecar worker acceptable for the chat MVP (W2), or should we
   first build NINA-78 JSON/HTTP/TLS builtins and keep the worker in NINA-78
   (W1, more C work)?
5. **Chat scope:** front-end artifacts only (pages/templates/sections/HTML/CSS/
   JS snippets) in MVP, with `nina` server-code generation disabled by default?
6. **Content scope:** pages + snippet catalogue only, or also blog posts,
   navigation menus, search, comments, forms, media uploads in v1?
7. **Storage/versioning:** plain file tree + snapshots (recommended) vs
   Property/Graph store for metadata/jobs/sessions; admin Git integration?
8. **Auth model:** single admin (env/credential file) vs multi-user
   sessions/roles; public user accounts out of scope?
9. **Naming/paths:** ASCII `stueck` for URLs/dirs/package (branch remains
   `Stück`); keep Stück work in NINA-78 branch `Stück` or split to its own repo
   later?
10. **Phase 0 priority:** which spike first — request parser/JSON builtins,
    `nina` snippet reload semantics, or Studio mock job pipeline?

---

## 13. Sources and verified facts (accessed 2026-12-30)

### Local NINA-78 sources

- `examples/regal.rb` — `Request`/`RegalApp`/`RegalServer`: `call(env) ->
  [status, headers, body]`; one actor per connection; single `tcp_read(fd,
  65536)` per request; header split on `:` truncates value and keeps leading
  space; keep-alive up to 100 requests; `dispatch` exact-match routes;
  `write_response` writes status/reason/Content-Length/headers/body.
- `docs/regal_spec.md` — Regal contract/limits (predates CP-49/CP-74: still
  says no Hash/no `require`; blocking sockets, keep-alive CP-55, MVC CP-58).
  Current Hash/`require` support verified in `docs/grammar.md` §9bis/CP-74
  and `src/hash.c`/`src/eval.c`; see `STUCK_GAPS_DISCOVERY.md` §1.
- `DISCOVERY.md` §17–19, §27 — REGAL, `NINA-78 compile` standalone binary
  (CP-32, ~148 KB measured CP-33), Regal performance/MVC.
- `docs/grammar.md` — strict grammar (no `for`/`case`/`unless`/ternary/
  interpolation; Hash §9bis CP-49; top-level `require "path"` CP-74;
  method-prologue `require "file"` refused), contracts, `lib/gfx.nina` loaded
  with `require "lib/gfx.nina"`, Property/Graph APIs.
- `src/builtins.c` / `src/resolve.c` — builtin inventory: tcp_*, optional
  tls_* (`NINA78_TLS=1`), hash_password/verify_password (PBKDF2 600k),
  random_bytes_hex, token_compare, base64_decode, sha256, read_file/write_file/
  list_dir, Property, Graph, actors/actor_fork, hot_restart, shutdown, require
  builtin, Hash; no JSON builtin, no base64_encode/url_decode, no
  multipart/cookie helpers, no mkdir/rename/remove/atomic-write builtins.
- `STUCK_GAPS_DISCOVERY.md` — dedicated gap discovery (verified behaviors,
  options, proposed builtins I1–I8, Phase 0 experiments E1–E10).
- `docs/nexs31.md` / `docs/rv32_target.md` — independent RV32/NeXS31 profile;
  not touched by Stück.

### Reference models (web, accessed 2026-12-30)

- WPCode features: https://wpcode.com/features/ (custom PHP/JS/CSS/HTML/Text
  snippets, smart conditional logic, auto-insert locations, global header/
  footer scripts, safe error handling, advanced revisions, shortcodes,
  library/cloud)
- WPCode docs: https://wpcode.com/docs/ (getting started, auto-insert
  locations, conditional logic, PHP error handling & safe mode)
- WordPress REST API Handbook: https://developer.wordpress.org/rest-api/
- WordPress Application Passwords:
  https://developer.wordpress.org/advanced-administration/security/application-passwords/
- Base44 features (AI app builder: generated frontend+backend, preview/
  publish; managed backend entities/auth/functions; SPA hosting notes;
  custom domains):
  https://docs.base44.com/developers/backend/overview/features
- Base44 project structure (TanStack Start default, `base44/` config/
  entities/functions, public routes):
  https://docs.base44.com/developers/app-code/overview/project-structure
- Base44 backend functions (Deno, HTTP endpoints, service role, limits):
  https://docs.base44.com/developers/backend/resources/backend-functions/overview
- Base44 entities (JSON schema, MongoDB-compatible, RLS, realtime):
  https://docs.base44.com/developers/backend/resources/entities/overview
- Base44 GitHub integration (2-way sync, Builder plan+):
  https://docs.base44.com/developers/app-code/local-development/github
- Base44 app API page:
  https://docs.base44.com/Building-your-app/your-apps-api-page

---

## 14. Non-claims

This corrected first discovery (and its `STUCK_GAPS_DISCOVERY.md` companion)
does **not** add Stück code, admin UI, snippet runtime, Studio worker,
WordPress/PHP integration, Base44 dependency, JSON/HTTP builtins or LLM
provider calls. It records the clarified product definition (WordPress
replacement on Regal + WPCode-style snippets + Base44-style frontend chat,
with NINA-78 as snippet base), the reference-model mapping, architectural
constraints, gaps and the decisions/Phase 0 spike needed before a coding plan.
