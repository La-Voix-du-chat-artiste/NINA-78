# STUCK_CODING_PLAN — Stück: WordPress replacement on Regal (v2)

**Status:** v2 · 2026-12-31 · **Owner:** ChatArtiste
**Branch:** `Stück` · **Inputs:** `STUCK_DISCOVERY.md` (v0.3),
`STUCK_GAPS_DISCOVERY.md` (v0.1),
`plans/STUCK_CODING_PLAN_REVIEW.md` (v1)
**Scope:** implement Stück on NINA-78/Regal in milestones M0–M5:
runtime gaps/builtins first, then Stück Core, Stück Snippets, Stück Studio,
hardening. WordPress/WPCode and Base44 remain **reference models**, not
dependencies. RV32/NeXS31 is untouched.

> **v2 revision note.** Incorporates review findings R1–R15 from
> `plans/STUCK_CODING_PLAN_REVIEW.md` and adds **Eiffel-style Design by
> Contract (DbC)** as decision **D13** and §1.1: contract policy/coverage for
> Stück NINA classes and `nina` snippets, contract failure vs actor crash
> rules, compiled `--contracts=all` launch policy, S0.7/E11 contract spike,
> `docs/stuck_contracts.md`, `tests/run_stuck_contracts.sh`, and contract
> audits at every milestone exit. Also tightens HTTP/JSON/filesystem/auth/
> job/preview edge cases and adds the per-milestone review checklist (§7).

---

## 0. Ground rules (enforce in every increment)

1. **NINA-78 rules:** strict Ruby subset — no `for`/`case`/`unless`/ternary/
   interpolation; no leading-zero integer literals; contracts at method top;
   no receiver-less calls in contracts; avoid per-byte NINA loops in hot
   rendering; explicit `return` where conditional returns a value.
2. **Builtins:** any new builtin is added to both `src/builtins.c` table and
   `src/resolve.c` `is_builtin_name` whitelist; no allocation (`malloc`/`free`/
   etc.) in `src/*.c` outside `arena.c`/`main.c` (`make check-alloc`); use
   arena allocation; document in `docs/grammar.md`; unit + golden tests.
3. **Repo layout:** library files contain classes only; main scripts `require`
   flatly in dependency order; scratch/generated files under `./tmp` /
   `./build*`; no project script writes to `~` or system temp.
4. **Failure safety:** untrusted request/JSON inputs must **not** crash a
   Regal actor (no exceptions/try-catch in NINA-78; actor crash propagates via
   `actor_drain()` and can abort `RegalServer#serve`). Parsing builtins for
   untrusted input return result Hashes rather than raising; check `path_kind`
   before `read_file` (or add optional read); all snippet errors contained.
5. **Gates per increment:** `make test` (unit + safety + golden),
   `make check-alloc`, `make test-asan` for C builtins, existing Regal gates
   (`sh tests/run_regal.sh`, `sh tests/run_regal_mvc.sh`,
   `sh tests/run_regal_ka.sh`) must stay green; restore
   `tests/golden/tmp_ghist.ngb.ghist` after `make test` before committing.
6. **Commits:** one tested increment per commit, message `feat(Stück): …`,
   pushed to `origin/Stück`; update `DEVLOG.md` and relevant docs per
   increment; working tree clean after each.
7. **Eiffel/DbC contracts:** every Stück NINA class/method follows **D13/§1.1**:
   invariants on scalar state, `require`/`ensure` on stable internal/public
   methods where expressible under the pure whitelist, explicit truthiness
   (`0`/`""`/`[]` are truthy), untrusted input never contract-checked;
   compiled `stueck`/`stueck-worker` run with `--contracts=all` in
   dev/tests/staging and recommended production; a contract violation is a
   bug (`SP_ERR_PRECONDITION`/`POSTCONDITION`/`INVARIANT`), never a user error.

---

## 1. Decisions locked for v2

These resolve `STUCK_GAPS_DISCOVERY.md` §17; each has a fallback gate in M0.

| ID | Decision |
|---|---|
| **D1 Product** | Stück is a self-contained WordPress replacement on Regal/NINA-78: Stück Core (pages/templates/routing/assets/admin/auth/SEO), Stück Snippets (WPCode-like: `html`/`css`/`js`/`nina`, placements, declarative conditions, revisions, safe mode), Stück Studio (Base44-like chat building front-end artifacts). No PHP/WP plugin layer, no Base44 account. |
| **D2 Docs correction** | May correct stale "no Hash / no require" wording in `docs/regal_spec.md` / `docs/grammar.md` as part of M1 while keeping legacy Regal behavior/tests unchanged. Current verified: Hash CP-49, top-level/builtin `require` CP-74 (method-prologue clause still refused), TLS CP-82. |
| **D3 Request parser** | Phase 0 prototypes pure-NINA looping reader and measures steps. M1 adds C builtin `http_read_request(fd, max_head, max_body, timeout_ms)` returning a result Hash (never raises for bad/oversized input); app maps errors to 400/408/413/431/501. Edge cases specified: conflicting/negative/non-numeric/overflow `Content-Length` → 400; `Transfer-Encoding: chunked` → 501 (MVP); invalid header names/obs-fold/absolute-form target → 400; `Expect: 100-continue` → 417 or documented ignore; duplicate non-cookie headers last-wins, `cookie` raw string kept; keep-alive cap 100 requests/connection; caps max_head 16 KiB / max_body 64 KiB caller-provided. `RegalApp` legacy stays compatible; `StueckApp` uses the new reader. |
| **D4 JSON** | C builtins `json_parse(s) -> Hash` result (`{"ok": true, "value": …}` or `{"ok": false, "error": "…"}`) and `json_stringify(value) -> String`. Objects ↔ Hash (String keys, insertion order, duplicate keys rejected on parse), arrays ↔ Array, integers ↔ Integer int64 (overflow error), fraction/exponent ↔ Float (binary64), `true/false`/`null` ↔ bool/`nil`. Limits: 1 MiB input default, depth 64, max values/string bytes; reject trailing garbage/invalid escapes/control bytes/duplicate keys/lone surrogates and **invalid UTF-8** (validate string bytes on parse); `\uXXXX`/surrogate pairs escape to UTF-8; stringify escapes `"`/`\`/control chars, keeps insertion order, enforces depth/size caps (documented error/result policy; internal trusted calls may diag); unsupported stringify types `SP_ERR_UNSUPPORTED`. |
| **D5 Auth** | Single admin MVP: `STUECK_ADMIN_USER` + `STUECK_ADMIN_PASSWORD_HASH` from env (or a 0600 file outside `site/` if env too awkward); `POST /admin/login` verifies with existing `verify_password` (PBKDF2 600k), rate-limited per IP (`tcp_peer_addr`) + proxy limit; session tokens `random_bytes_hex(32)` stored hashed in per-token session files written via `atomic_write_file` (no shared mutable Property across actors; no server `file_lock` in public/actor paths); rate-limit counters are per-IP hashed files written atomically, **best-effort approximate** semantics (primary protection at reverse proxy + login-cost gate), exact counters belong in worker if ever required. Cookie `stueck_session` `HttpOnly; Secure (configurable localhost); SameSite=Lax; Path=/admin`; CSRF token per session checked via `token_compare` + Origin/Referer check. Session expiry/cleanup owned by worker/cron; if Phase 0 E5 shows login cost > ~100 ms or spam risk, move verification into the worker (auth job) in M2. |
| **D6 Site store** | File-backed site under configurable `STUECK_DATA` (default `./site`, tests under `./tmp/stuck_test/site`): `site/config`, `site/pages/<slug>.json` + `<slug>.html`, `site/templates/*.html`, `site/snippets/<slug>.json` + `<slug>.<ext>`, `site/snippets/revisions/<slug>/<rev>/meta.json` + code file, `site/assets/`, `site/state/sessions/`, `site/state/jobs/`, `site/state/previews/`, `site/state/publish.lock`, `site/snapshots/<rev>/`, `site/CURRENT` (text pointer manifest: revision id + file hashes). Metadata is JSON (after D4); code/content are plain files; JSON schemas + max sizes defined for config/page/snippet meta; revision retention keep last N (default 50, documented) with no automatic GC v1. Publish/mutations serialize with single-admin short critical section via `file_lock(site/state/publish.lock)` (never in public GET path; documented blocking trade-off; future worker single-writer). Publish writes snapshot files + manifest + `CURRENT` via `atomic_write_file`; rollback rewrites `CURRENT` to previous snapshot; assets are shared outside snapshots in v1. Service names standardized: `stueck`, `stueck-worker`. |
| **D7 Filesystem builtins** | M1 adds minimal C builtins: `atomic_write_file(path, data)`, `mkdir(path)`, `remove(path)`, `rename(old, new)`, `realpath(path)` (plus `read_file_optional(path)` recommended to avoid `path_kind` races). Keep `read_file`/`write_file`/`append_file` semantics unchanged. Semantics: atomic_write temp sibling with CSPRNG random suffix in same directory (not `<path>.tmp` fixed), write + fsync + rename + best-effort fsync parent dir; mode site files 0644, state/secrets 0600 (API or umask documented; `mkdir` mode 0755 site / 0700 state); `remove` non-recursive: file or empty dir only (refuse non-empty dir); `rename` same-filesystem, refuse symlink targets unless explicit; `realpath` requires existing path, resolves symlinks/`..`, fails otherwise; all paths < 4096, errors `SP_ERR_IO`/`SP_ERR_LIMIT`. Stück layers still root-prefix/allowlist check and document residual TOCTOU between realpath and open; tests for each + traversal/symlink escape. |
| **D8 Snippets** | M3 ships `html`/`css`/`js` snippets fully (CRUD, placements, conditions, priority, revisions, preview, import/export, safe mode, validation, errors). `nina` server snippets are added as **M3.4** after Phase 0 gates E3/E4/E9/S0.7: default **boot-loaded registry + restart-on-publish**, admin-trusted, validated in worker, never generated by Studio chat. Invocation contract frozen: class `StueckSnippet_<slug>_<rev>` with instance method `render(ctx) -> String`; `ctx` is a Hash (page slug/path/query/auth/params, no objects across actors); contract convention `require ctx_not_nil: ctx != nil`, `ensure result_not_nil: result != nil`; generated top-level require registry + restart marker; server loop checks `shutdown()`/SIGHUP/restart flag each iteration and exits cleanly for supervisor restart; validation worker compiles/resolves/renders with fixture ctx under timeout/memory cap; runtime/contract failures logged + auto-disable + safe mode; M3.4 gate requires crash/step-budget/contract-failure tests in a real actor before enabling. If E3/E9/S0.7 fails (in-process crash/reload too fragile), implement isolated runner process or defer `nina` snippets with documented non-claim. |
| **D9 Studio worker** | Default **W1 NINA-78 worker** (`stuck/worker.nina`, compiled with `NINA78_TLS=1`): file job protocol, non-streaming JSON LLM calls, new `http_request` builtin if needed. **Fallback W2** small Python-stdlib sidecar (same file protocol, JSON/HTTP/SSE in sidecar, raw JSON pass-through in Regal) only if Phase 0 E8 estimates W1 > ~3 days of extra C work. Job state machine frozen: `req → run → res → done` (or `err`/`cancel`); single worker MVP; result visibility via temp+rename or `.done` marker written last; multi-worker claim only via `rename(req, run)`; worker checks `.cancel` and enforces wall-clock timeout; stale `.run` recovery documented. Mock provider mandatory for offline tests. |
| **D10 Studio scope** | Chat builds front-end artifacts only: pages, templates/layouts, sections, `html`/`css`/`js` snippets, page metadata; structured patch JSON with allowlisted paths/ops/size caps; apply to draft only, human preview/publish/rollback; `nina` code generation disabled by default; quotas/audit logs. |
| **D11 Assets/upload** | v1 defers media upload. Assets live in `site/assets/` managed by filesystem/CLI/Git; production reverse proxy serves `/assets` directly (read-only) and TLS; Regal serves small templates/snippets/pages plus `/admin` static assets. Raw-body upload (PUT with cap) is M5+/later. |
| **D12 Preview isolation** | Draft preview uses 256-bit random token (`random_bytes_hex(32)`), stored hashed + expiry in `site/state/previews/`, URL `/preview/<token>/<path>` (read-only draft render, allowlisted paths only), CSP `sandbox`/`frame-ancestors 'self'`, no admin cookie required or leaked; tokens expire (default 15 min, configurable) and are revocable on publish/discard; Studio-generated scripts never share admin origin privileges in production (separate preview port/subdomain recommended in deploy docs); tests for token guessing/expiry/escape/cookie separation. |
| **D13 Eiffel contracts** | NINA-78 DbC (`require`/`ensure`/`invariant`/`old`/`result`) is mandatory for Stück NINA classes per §1.1: scalar invariants, pure-whitelist contracts, explicit truthiness, contracts guard **internal/programmer invariants only** (never untrusted request/JSON/session/patch input), public-method contract coverage or `# contract: not expressible (<reason>)` comment + body check, `nina` snippets follow the `render(ctx)` contract convention, compiled services run with `--contracts=all` in dev/tests/staging and recommended production, contract failure tests + on/off golden parity + contract audit each milestone. |


### 1.1 Eiffel/DbC contracts (D13) — mandatory policy

Stück uses NINA-78's Eiffel-style contracts as specified in `docs/contracts.md`
and `docs/contracts-for-llm.md` (see also review `R1–R4`, `R15`).

**Semantics (verified in NINA-78):**
- `require [label:] expr` precondition (failure `SP_ERR_PRECONDITION`, body not
  executed); `ensure [label:] expr` postcondition (failure
  `SP_ERR_POSTCONDITION`), `invariant [label:] expr` in class body (failure
  `SP_ERR_INVARIANT` at external boundaries after `new` and before/after
  external calls); `old(expr)` and `result` only in `ensure`; labels optional.
- **Purity whitelist:** literals, `self`, params, `@ivars`, `result`, `old(...)`,
  operators `! - + - * / % == != < <= > >= && ||`, and `length`/`size`
  (zero args) on String/Array only. Forbidden: user method calls, locals,
  assignments, array/Hash literals, `String#+`, other calls, `break`/`next`/
  `return`. Contracts allocate nothing, cannot OOM.
- **Truthiness:** only `false`/`nil` are false; `0`, `""`, `[]` are true.
  Always write explicit comparisons (`active == 1`, `slug != nil`,
  `count >= 0`, `result == true || result == false`).
- **`old` is shallow:** capture scalar expressions (`old(@count)`,
  `old(@items.length)`); mutating captured arrays remains visible.
- **No Eiffel extras:** no `require else`/`ensure then`, no exception
  handling/postconditions on error exits; contracts are runtime assertions,
  not static proofs.
- **Actors:** contract failure inside an actor destroys that actor and notifies
  the supervisor; in Regal `actor_drain()` propagates it and can abort the
  server loop. Therefore **entry points (`handle`, `call`, public request
  handlers) must never carry preconditions on client-controlled values**; bad
  request/JSON data is handled via result Hashes/validation in the body.
- **Compiled binaries:** `NINA-78 compile` starts with `--contracts=off`
  (LIM-046). Dev/tests use interpreter default `all`; compiled `stueck` and
  `stueck-worker` service commands must pass `--contracts=all` (systemd/env
  template in S5.2). Any production decision to disable contracts for a
  benchmark must be documented and never used in tests/gates.

**Coverage rule:**
- Every class with mutable scalar state gets an `invariant` where meaningful
  (counters/flags/lengths/bounds), e.g. `@max_priority >= 0`,
  `@session_ttl > 0`, `@rules_len >= 0`.
- Every public method of a Stück NINA class has at least one `require` or
  `ensure` **unless** the pure whitelist cannot express the check; then a
  comment `# contract: not expressible (<reason>)` plus body check is
  mandatory.
- Preconditions guard **internal call contracts** (validated slugs/ids/ints,
  non-nil internal arrays/objects, bounded indices), not raw user strings.
  Untrusted parsing/validation returns result Hashes in the body.
- Postconditions use what the whitelist permits: `result != nil`, scalar
  bounds (`result >= 0`), `result.length` on Array/String returns,
  `result == true || result == false` for boolean helpers; deep content checks
  stay in body/tests.
- `nina` snippets: class `StueckSnippet_<slug>_<rev>` method `render(ctx)`
  includes `require ctx_not_nil: ctx != nil` and
  `ensure result_not_nil: result != nil`; validation worker renders with
  fixture ctx and treats contract failure as validation error; runtime runner/
  containment prevents actor/server crash.
- Contract coverage table per class lives in `docs/stuck_contracts.md`
  (created in S0.7/S1.7 and updated each milestone).

**Minimal legal example (NINA-78 syntax):**

```
class StueckSnippets
  invariant max_priority_non_negative: @max_priority >= 0
  invariant rules_bound_positive: @max_rules > 0

  def initialize()
    @max_priority = 100
    @max_rules = 16
  end

  def clamp_priority(raw)
    require priority_not_nil: raw != nil
    require priority_bounded: raw >= -1000 && raw <= 1000
    if raw < 0
      return 0
    end
    if raw > @max_priority
      return @max_priority
    end
    return raw
  ensure
    result >= 0 && result <= @max_priority
  end
end
```

**Contract tasks:** S0.7/E11 spike (actor crash, compiled on/off, cost,
whitelist limits), S1.7 `docs/stuck_contracts.md`, contracts implemented with
every M2–M4 class/task, `tests/run_stuck_contracts.sh`, contract audit in §7
milestone checklists, `make test-stuck` in S5.4.

---

## 2. Repository additions (target)

```
stuck/
  server.nina                 # main: requires libs in dependency order, starts Regal server
  worker.nina                 # W1 worker main (or worker.py fallback W2)
  lib/
    stueck_request.nina       # Request parsing/response helpers (http_read_request, status map)
    stueck_store.nina         # site paths, metadata JSON, revisions, snapshots, CURRENT pointer
    stueck_auth.nina          # login, sessions, cookies, CSRF, rate limit
    stueck_pages.nina         # pages/templates/slots/SEO/404
    stueck_snippets.nina      # snippet model, conditions, placement resolver, shortcode injection
    stueck_studio.nina        # job protocol client, patch validation, draft/apply/publish/rollback
    stueck_app.nina           # StueckApp < RegalApp routes (public + admin + preview)
    stueck_admin.nina         # admin HTML rendering (or static HTML+JS assets)
  admin/                      # local CSS/JS/HTML assets (no CDN), served via /admin/assets/
  deploy/                     # Caddyfile, stueck.service, stueck-worker.service, backup script
  examples/site/ or tests fixture # fixture site committed for tests/golden
plans/STUCK_CODING_PLAN.md    # this file
plans/STUCK_CODING_PLAN_REVIEW.md # review R1-R15 + contract plan
tests/run_stuck_core.sh
tests/run_stuck_snippets.sh
tests/run_stuck_studio.sh
tests/run_stuck_security.sh
tests/run_stuck_contracts.sh  # Eiffel/DbC coverage + on/off + compiled tests
tests/contracts/stuck_*       # per-class contract fixtures/expectations (or in run_stuck_contracts.sh)
tests/stuck/…                 # fixture configs, mock provider, expected outputs
docs/stuck.md                 # runtime/admin/deploy/operations guide (M5, updated per milestone)
docs/stuck_contracts.md       # D13 policy, per-class coverage table, examples (S0.7/S1.7)
```

Runtime data layout (never committed; under `./tmp` in tests):

```
site/
  config                      # key=value: title, base_url, theme/layout, session_ttl...
  CURRENT                     # snapshot/revision pointer text (written atomically)
  pages/<slug>.json + <slug>.html
  templates/layout.html, page.html, snippet.html
  snippets/<slug>.json + <slug>.(html|css|js|nina)
  snippets/revisions/<slug>/<rev>/meta.json + code file
  snapshots/<rev>/...         # published snapshot artifacts (pages/templates/snippets)
  assets/...                  # shared static files (served by proxy or validated route)
  state/sessions/<token_hash> # session record JSON
  state/jobs/<id>.req/.run/.res/.done/.err  # Studio/validation job queue
  state/audit.log             # append-only admin/Studio action log
  state/publish.lock          # short publish/mutation critical-section lock
  state/previews/<token_hash>.json # preview token hash/expiry/draft id
  state/drafts/<draft_id>/... # Studio draft overlay/files
```

---

## 3. Milestones and increments

### M0 — Phase 0 spikes (docs + tests only; go/no-go)

Time-box: 1–2 days. Deliverable: `docs/stuck_phase0_findings.md` (or section
in `docs/stuck.md`) recording measurements/decisions; no production code
required. Each spike is a small script/fixture under `tmp/` or `tests/stuck/`
that is either promoted to a regression test or discarded.

| Task | Experiment | Gate / decision |
|---|---|---|
| **S0.1** | E1/E2: current Regal POST split/oversize/malformed request behavior; pure-NINA looping reader prototype measured for 1/8/64 KiB bodies vs `SP_ACTOR_STEP_BUDGET` 100 000; actor crash / `actor_drain()` server abort observation | Confirm need for `http_read_request` (D3) and result-Hash error design; record numbers |
| **S0.2** | E3/E4: `require` same-path edit, duplicate class names, dynamic require inside connection actor, `NINA-78 compile` and `.nbc` top-level require defs vs statements from another cwd; realistic page render steps/arena | Freeze `nina` snippet loading model (boot-load + restart-on-publish vs runner/defer); confirm page render budget/caching needs |
| **S0.3** | E5/E6: `hash_password`/`verify_password` wall time; pure-NINA cookie/session/CSRF file prototype under two concurrent connections | Confirm login in actor vs worker; confirm session file/store design |
| **S0.4** | E7: JSON mapping sketch and pure-NINA vs C builtin trade-off; verify limits/number mapping with Hash | Confirm D4 JSON API/semantics |
| **S0.5** | E8: Studio file-job mock provider protocol through Regal POST/poll raw JSON pass-through; timing/crash isolation; W1 vs W2 effort estimate | Confirm W1 default or W2 fallback (D9) |
| **S0.6** | E9/E10: fork/separate-process `nina` runner containment and latency; pointer snapshot + `write_file`/atomic prototype, ETag/304 response with Regal headers | Confirm M3.4 model and M1 filesystem builtin set |
| **S0.7** | E11/E12 (D13): contracts in a Regal connection actor — verify precondition/postcondition/invariant failure crashes actor and propagates through `actor_drain()`; compiled binary default `--contracts=off` vs `--contracts=all`; measure contract cost on a page-render-like loop (`--contracts=all` vs off); verify purity whitelist/truthiness/`old` behavior with a Stück-like class | Write `docs/stuck_contracts.md` skeleton + launch policy; confirm D13 rules; announce risk of client-triggered contracts |

**M0 exit:** findings committed to `docs/stuck_phase0_findings.md` (decision
sign-off for D3/D4/D8/D9/D13) and DEVLOG; open decisions from
`STUCK_GAPS_DISCOVERY.md` §17 closed or explicitly deferred; proceed to M1.

---

### M1 — NINA-78 runtime increments (builtins + docs + tests)

Each task is a standalone commit with full gates. New builtins go in
`src/builtins.c`, `src/resolve.c`, `docs/grammar.md`, `tests/unit/builtins_test.c`
and relevant golden/shell tests. Read `STUCK_GAPS_DISCOVERY.md` §15 for
details; implement only what M2–M4 need.

| Task | Builtins / changes | Semantics, limits, errors | Tests |
|---|---|---|---|
| **S1.1 — G1 request reader** | `http_read_request(fd, max_head, max_body, timeout_ms) -> Hash` | Loop reads (poll/timeout), parse request line/headers/body via `Content-Length`; headers Hash with lowercase names, trimmed values, duplicates last-wins (`cookie` raw string kept), `query` raw; returns `{"ok": false, "error": "eof"|"bad_request"|"timeout"|"too_large", "status": 400|408|413|431}` on client errors (no diag); `SP_ERR_TYPE` only for bad argument types; reject `Transfer-Encoding: chunked` with 501 result (MVP); TLS-aware (`sp_tls_*`, `sp_tls_pending`); caps max_head 16 KiB/max_body 64 KiB default caller-provided. | Unit: fragmented reads, split headers/body, colon in value, duplicates, oversized head/body, timeout, EOF, binary body, TLS fd if build; edge cases: conflicting/negative/non-numeric/overflow `Content-Length` → 400, obs-fold/invalid header name/absolute-form target → 400, `Expect: 100-continue` → 417/ignore per spec, chunked → 501, 100-request keep-alive cap; shell integration with real socket |
| **S1.2 — G2 JSON** | `json_parse(s) -> Hash`, `json_stringify(value) -> String` | Result Hash `{"ok": true, "value": …}` / `{"ok": false, "error": "…"}`; object→Hash, array→Array, int→Integer int64 (overflow error), fraction/exponent→Float, true/false/null→bool/nil; limit input 1 MiB, depth 64, max values/string bytes; reject duplicates/trailing garbage/invalid escapes/control bytes; `\uXXXX`+surrogates→UTF-8, reject lone surrogates; stringify escapes `"`/`\`/controls, deterministic insertion order; `SP_ERR_UNSUPPORTED` for Graph/Property/Bytes/object/class/block. | Unit: primitives, nesting, escapes/UTF-8/surrogate pair/lone surrogate, invalid UTF-8 bytes → error result, duplicate keys → error, trailing garbage/control escapes, depth/size/string caps, round-trips, key order, numbers edge cases (int64 min/max/overflow, float/exponent formatting); golden CLI fixture |
| **S1.3 — G3 small helpers** | `base64_encode(s)`, `url_decode(s)`, `url_encode(s)`; optional `hmac_sha256_hex(key, msg)` only if webhook/signing needed | Byte-safe; URL decode `%XX` + `+` policy defined/documented; no allocation outside arena. | Unit tests: vectors, malformed percent, binary bytes, empty, limits |
| **S1.4 — G7/G9 filesystem** | `atomic_write_file(path, data) -> int`, `mkdir(path) -> bool`, `remove(path) -> bool`, `rename(old, new) -> bool`, `realpath(path) -> String`; optional `read_file_optional(path) -> String|nil` | Paths < 4096, arena-only/no malloc; atomic_write: temp sibling + fsync + rename; mkdir single or recursive (documented), remove file/empty dir, rename same-fs, realpath resolves `..`/symlinks or fails; errors `SP_ERR_IO`/`SP_ERR_LIMIT`; keep existing file builtins semantics. | Unit: atomic visibility (temp sibling random suffix, mode 0644/0600 where documented), temp cleanup on failure if possible, fsync called/best-effort dir fsync, rename same-fs/symlink refusal, remove file/empty-dir/refuse non-empty, mkdir mode/recursive policy, realpath missing/symlink/`..`, traversal/symlink escape, binary data, check-alloc |
| **S1.5 — G6 string helpers** | `str_replace(s, old, new)`, `str_index_of(s, needle)`, `str_join(array, sep)`, `str_trim(s)`, `str_starts_with(s, p)`, `str_ends_with(s, s2)` (only as needed) | Byte-safe, literal (no regex), empty-old policy defined; arena-only; documented limits. | Unit: basic, empty, binary, missing, array join non-strings error |
| **S1.6 — G4 HTTP client (W1 only)** | If D9=W1: `http_request(method, url, headers, body, timeout_ms) -> Hash` (or `http_read_response` + pure NINA request writer) | Result Hash `{"ok": true, "status": int, "headers": Hash, "body": String}` / `{"ok": false, "error": "…", "status": optional}`; http/https (TLS with `NINA78_TLS=1`, verification on, env CA path override documented, IPv4 first; IPv6 later), Content-Length + chunked decoding, header/body caps, timeout via poll/read deadline, redirects policy none for MVP; no SSE; errors as result Hash. If D9=W2, skip S1.6 (sidecar owns HTTP). | Unit/mock local HTTP server (plain + TLS with test cert like `run_ninaps_tls.sh`): status/headers/body/chunked/limits/timeout/refused/bad cert; `NINA78_TLS=1` build test |
| **S1.7 — docs cleanup + contract policy** | Update `docs/grammar.md` §10/§10.1/§9bis/§12.1; `docs/regal_spec.md` stale Hash/require wording; create/complete `docs/stuck_contracts.md` (D13 policy, coverage table, compiled `--contracts=all` launch rule, examples); README docs list; DEVLOG entry | Keep legacy Regal code/tests unchanged; document new builtins, Stück usage and Eiffel contract rules. | Docs-only; run `make test` / `check-alloc` sanity |

**M1 exit:** all builtins needed by M2–M4 merged and green on branch `Stück`;
`make test`, `make check-alloc`, `make test-asan`, existing Regal shell gates
pass; builtin semantics frozen in `docs/grammar.md`; `docs/stuck_contracts.md`
policy/coverage skeleton ready for M2. Contract audit: D13 rules documented,
compiled `--contracts=all` launch policy fixed.

---

### M2 — Stück Core MVP (WordPress replacement subset)

| Task | Files | Content / acceptance |
|---|---|---|
| **S2.1 Bootstrap & server** | `stuck/server.nina`, `stuck/lib/stueck_request.nina`, `stuck/lib/stueck_app.nina` | `StueckApp < RegalApp` using `http_read_request`; `STUECK_DATA`/`STUECK_PORT` env config; custom serve loop checks `shutdown()`/SIGHUP/restart flag each iteration and exits cleanly for supervisor restart; routes `/`, `/<slug>`, `/admin`, `/admin/login`, `/admin/api/…`, `/health`, `/sitemap.xml`, `/robots.txt`, `/assets/…`; status map incl. 204/301/302/303/304/400/401/403/404/409/413/415/429/431/500; HTML escape dynamic values; response headers `Content-Type` default `text/html; charset=utf-8`; keep-alive sane cap; `handle` catches no exceptions (all code paths avoid crash; parse result errors mapped); no preconditions on client-controlled values in `handle`/`call` (D13); class invariants on scalar config state (`@port > 0`, `@data_root_len > 0`). Test: `tests/run_stuck_core.sh` starts server on test port with fixture site, curls `/health`, `/`, 404, malformed/oversized request (server stays alive), fragmented POST; compiled binary with `--contracts=all` smoke. |
| **S2.2 Site store, pages, templates, SEO** | `stuck/lib/stueck_store.nina`, `stuck/lib/stueck_pages.nina`, fixture site | Metadata JSON parse/stringify via D4 with documented schemas/max sizes; layout slots (`{{title}}`, `{{meta}}`, `{{snippets_head}}`, `{{body_start}}`, `{{content}}`, `{{content_before}}`, `{{content_after}}`, `{{snippets_body_end}}`); template substitution via string helpers; 404 page; page title/meta description/canonical/OpenGraph; `sitemap.xml` from published pages; robots.txt; `/assets/<path>` validated `realpath`/prefix; no serving `state/`/meta/config; `Cache-Control`/`ETag` headers from snapshot hash, 304 on `If-None-Match`. Contracts: `StueckStore`/`StueckPages` invariants + method clauses (`# contract: not expressible` comments where whitelist limits apply). Test: golden fixture HTML/headers, traversal rejection, missing template fallback; contract fixtures for store/page classes. |
| **S2.3 Auth, sessions, CSRF, admin shell** | `stuck/lib/stueck_auth.nina`, `stuck/lib/stueck_admin.nina`, `stuck/admin/*` | Login page + `POST /admin/login` form/JSON; env admin credentials (or hashed file); `verify_password`; per-IP rate limit **approximate per-IP counter files written atomically** + 429 + proxy limit (D5; no server `file_lock`); session token hashed per-token file under `state/sessions/` written atomically with expiry/CSRF; worker/cron cleanup for expired sessions; `Set-Cookie` flags; logout; CSRF validation on mutations; `/admin` dashboard shell links (Pages, Snippets, Studio, Settings, Safe mode); static admin assets local, CSP. Contracts: `StueckAuth` invariants (`@session_ttl > 0`, `@pbkdf2_iterations >= 1`), internal method clauses, no contract on raw cookie/session input. Test: curl cookie jar login/wrong/rate limit/CSRF missing/logout/session expiry; no secret in HTML/logs; contract tests. |
| **S2.4 Pages admin, revisions, publish/rollback** | `stuck/lib/stueck_pages.nina`, `stueck_store.nina` | Admin list/edit pages (title/slug/template/content/meta); create/update writes draft/snapshot; preview URL; publish serialized by `file_lock(site/state/publish.lock)` short critical section (single admin; never in GET path) updates `CURRENT` atomically + snapshot manifest (revision + file hashes); revision history per page keep-N retention; rollback rewrites `CURRENT`; slug validation `[a-z0-9-]{1,64}`; duplicate slug/conflict; safe handling of read/write errors (no actor crash); audit log `state/audit.log` (append). Contracts: `StueckStore`/`StueckPages` coverage audit. Test: create/edit/preview/publish/rollback via shell, snapshot pointer/manifest, concurrent reader during publish sees old/new only, concurrent publish serialization, contract tests. |
| **S2.5 Admin API conventions** | `stueck_app.nina` | JSON response helper `json_response(status, value)` using `json_stringify`; error envelope `{"ok":false,"error":"…"}`; body limit mapping 413; consistent CSRF/auth checks; content-type validation; 405 for wrong method. Test: API matrix. |

**M2 exit:** `sh tests/run_stuck_core.sh` OK; manual smoke `curl` documented
in `docs/stuck.md`; server survives malformed/oversized requests; existing
Regal gates unchanged. **Contract audit:** every Stück Core class public method
has contract or documented not-expressible comment; contract fixtures added;
compiled server smoke runs with `--contracts=all`; `--contracts=all` vs off
goldens identical.

---

### M3 — Stück Snippets (WPCode-like interaction)

| Task | Files | Content / acceptance |
|---|---|---|
| **S3.1 Snippet store & model** | `stuck/lib/stueck_snippets.nina`, `stueck_store.nina` | Snippet JSON schema `<slug>.json`: `slug`, `title`, `description`, `kind` (`html`/`css`/`js`; `nina` if enabled), `placement` (`head`/`body_start`/`body_end`/`content_before`/`content_after`/`shortcode`), `conditions` (declarative rules array + `match_all`/`match_any`, max 16 rules, documented glob/query/auth semantics), `priority`, `active`, `author`, `revision`, `source_hash`, timestamps, max code size; code file `<slug>.<ext>`; revisions under `snippets/revisions/<slug>/<rev>/meta.json` + code file (full record + code); validation of slug/kind/placement/rule bounds; import/export bundle (JSON manifest + code files) via admin API. Contracts: `StueckSnippets` invariants + clauses (`priority_for`/resolve/render), no contract on untrusted raw fields before validation. |
| **S3.2 Resolver, placements, conditions, injection** | `stueck_snippets.nina`, `stueck_pages.nina` | Evaluate active snippets per request/page: placement slots, `shortcode` token `[[stueck:<slug>]]` in page/template content, conditions (`all`, `path_equals`, `path_prefix`, `path_glob` simple `*`/`?`, `page_slug`, `auth` anonymous/admin, `query_has`, bounded list), priority sort + slug tie-break; inject `html` raw, `css` in `<style data-stueck-snippet>`, `js` in `<script data-stueck-snippet>`; admin debug view lists matched snippets; global `STUECK_SAFE_MODE=1` or admin toggle disables all snippets while site/admin stay up. Test fixture/golden: placements, conditions matching/non-matching, priority order, shortcode, safe mode, escaping not breaking layout. |
| **S3.3 Snippets admin UI/API** | `stuck_snippets.nina`, `stueck_admin.nina`, `stuck/admin/*` | List/filter/create/edit/toggle/delete/restore; code editor textarea + optional local highlighter; preview page with draft/active snippet; revisions list/diff text/restore (restore creates new revision); import/export endpoints; error log `state/snippet_errors.log`; last-known-good; admin only (role check); `active` toggle for `html`/`css`/`js` live immediately (files read per request or snapshot invalidation); tests via curl. |
| **S3.4 `nina` server snippets (gate S0.2/S0.6)** | `stuck_snippets.nina`, `stuck/server.nina`, `stuck/worker.nina` or runner | Default if gate passes: boot-loaded registry generated from active `nina` snippets (class `StueckSnippet_<slug>_<rev>`, method `render(ctx) -> String`, `ctx` Hash: page slug/path/query/auth/params); generated top-level require registry; server loads at boot; publishing/editing/activating `nina` snippet stages files + updates registry pointer + sets restart marker/controlled exit for supervisor restart (`stueck.service Restart=always`, safe mode prevents restart loop); worker validation runs NINA parse/resolve/smoke render with fixture ctx in a separate process under timeout/memory cap, stores validation result; snippet contract convention `require ctx_not_nil: ctx != nil`, `ensure result_not_nil: result != nil`; runtime/contract failures logged, auto-disable + safe mode; **gate requires real-actor tests for crash/step-budget/contract failure + safe mode before enabling**. If gate fails: implement separate NINA runner process (fork/worker) OR ship front-end-only MVP and record non-claim; never execute chat-generated `nina`. |
| **S3.5 Snippet validation (front-end)** | `stuck/worker.nina`/`stueck_snippets.nina` | Size caps, kind/placement/condition validation, CSS brace smoke, JS basic syntax smoke (document limits; optional sidecar/Node only if available, not required), HTML warnings for scripts; validation result in revision record; error messages surfaced to admin. |
| **S3.6 Tests/gate** | `tests/run_stuck_snippets.sh`, fixture site | Covers S3.1–S3.5: CRUD, placements/conditions, shortcode, precedence, revisions/diff/restore, import/export, safe mode, error log, `nina` snippet render/restart/validation (if enabled), contract tests for snippet classes and `nina` snippet contract failure handling, security (snippet slug traversal, unauthorized access, CSRF). |

**M3 exit:** `sh tests/run_stuck_snippets.sh` OK; fixture site golden HTML
captured; `nina` snippet gate decision recorded and tested (or documented
non-claim); safe mode verified; legacy Regal gates unchanged. **Contract
audit:** snippet/`nina` classes covered, contract failures contained/logged,
on/off goldens identical.

---

### M4 — Stück Studio (Base44-like chat for the front part)

| Task | Files | Content / acceptance |
|---|---|---|
| **S4.1 Job protocol & worker skeleton** | `stuck/lib/stueck_studio.nina`, `stuck/worker.nina` (or `worker.py`), `tests/stuck/mock_provider` | File job dirs under `site/state/jobs/`; state machine `req → run → res → done` (or `err`/`cancel`); admin server `POST /admin/api/studio/jobs` writes unique `<id>.req` (random id, JSON prompt/conversation/draft ref), returns id; poll `GET .../jobs/<id>` returns status/result raw JSON pass-through from `.res`/`.done`/`.err` (`.done` marker last or atomic rename); single worker MVP claims; multi-worker claim via `rename(req, run)`; worker checks `.cancel` and enforces wall-clock timeout; stale `.run` recovery documented; result temp+rename; mock provider deterministic fixtures; no external network in tests. |
| **S4.2 Provider adapter** | worker main + config | Env `STUECK_AI_BASE_URL`, `STUECK_AI_MODEL`, `STUECK_AI_API_KEY`; non-streaming JSON request/response over TLS (W1 `http_request`/TLS build or W2 sidecar); prompt context bounded (site map/current pages/templates/snippets, previous turns; exclude sessions/secrets); response parsed to structured patch JSON; token/request budget metadata recorded; worker restarts on crash; local mock HTTP server test optional for TLS build; no secrets in logs/repo. |
| **S4.3 Patch schema, validation, apply/preview/publish/rollback** | `stueck_studio.nina`, `stueck_store.nina`, `stueck_pages.nina` | Patch schema `{"summary", "operations": [{"op": "create|update|delete", "path", "content"}]}`; allowlisted roots (`pages/`, `templates/`, front-end snippets; no `state/`, config, sessions; `nina` snippet paths rejected by default), reject `..`/absolute/symlink/size caps; apply selected operations to draft dir (`state/drafts/<id>/`) only; draft preview token = 256-bit random, hashed+expiry in `state/previews/`, URL `/preview/<token>/<path>` read-only draft allowlisted paths, CSP sandbox/frame-ancestors, no admin cookie; tokens expire/revoke; publish = validate + snapshot/live update atomically (publish lock); rollback previous snapshot; audit log; conversation state stored in job/history files; no auto-publish; contracts on `StueckStudio` invariants/quota/patch helpers (trusted internal args only). Tests: valid patch apply/preview/publish/rollback, malicious paths/oversize/`nina` rejection, preview token expiry/guess/escape/cookie separation, failed validation leaves live untouched, contract tests. |
| **S4.4 Studio admin UI** | `stuck/admin/*`, `stueck_admin.nina` | `/admin/studio`: chat prompt/textarea, conversation display, job polling (fetch with CSRF header), proposed diff/files view, apply/preview/publish/rollback buttons, quota/error display; local JS/CSS only; HTML escaping of model output; preview iframe sandbox/token; basic accessibility/error states. |
| **S4.5 Limits, audit, security tests** | worker, studio lib, `tests/run_stuck_studio.sh` | Per-day/job quota counters; prompt/response size caps; prompt injection treated as data (site content delimited); admin-only + CSRF; audit log for jobs/apply/publish/rollback; worker unavailable graceful error; `tests/run_stuck_studio.sh` with mock provider end-to-end (login → prompt job → poll → apply → preview → publish → rollback), no network. |

**M4 exit:** `sh tests/run_stuck_studio.sh` OK with mock provider; provider
adapter documented; no secrets/paths escaped; publishing/rollback tested.
**Contract audit:** `StueckStudio`/worker classes covered; job/patch contract
violations contained; on/off parity verified.

---

### M5 — Hardening, deployment, docs, release

| Task | Files | Content / acceptance |
|---|---|---|
| **S5.1 Security pass** | tests + fixes | `tests/run_stuck_security.sh`: path traversal/URL decode bypass, symlink escape, oversized headers/body, malformed HTTP/JSON, auth brute force/rate limit, CSRF/origin, session fixation/expiry, XSS in admin/diff/preview, snippet/Studio path escapes, safe-mode operation, **malformed input never triggers a contract failure/crash**, contract failure containment tests, no secrets in responses/logs. |
| **S5.2 Deployment templates & docs** | `stuck/deploy/Caddyfile`, `stuck/deploy/stueck.service`, `stuck/deploy/stueck-worker.service`, `docs/stuck.md` | Reverse proxy TLS + `/assets` static + `/admin` allowlist/rate limits; systemd units/env file template with `ExecStart=... --contracts=all` (D13) and `Restart=always`; backup/restore (`site/` tar, snapshots/revisions), deploy/restart for `nina` snippets; health/log rotation; local dev quickstart; non-claims. |
| **S5.3 Docs/DEVLOG/README** | `docs/stuck.md`, `docs/stuck_contracts.md`, `STUCK_DISCOVERY.md`/`STUCK_GAPS_DISCOVERY.md` status links, `README.md`, `DEVLOG.md` | Update statuses (how far implemented vs non-claims), builtins list in grammar/README, contract coverage report, test commands/results, migration notes (WordPress/WPCode not included), license note. |
| **S5.4 Full gates** | `Makefile`, tests | Add `make test-stuck` aggregate target (offline shell tests: core, snippets, studio, security, contracts; not part of default `make test` because ports). Run `make test`, `make check-alloc`, `make test-asan`, `make test-stuck`, `sh tests/run_regal.sh`, `sh tests/run_regal_mvc.sh`, `sh tests/run_regal_ka.sh`, `sh tests/run_stuck_contracts.sh` (including compiled `--contracts=all` vs off parity/failure tests), TLS build test (`NINA78_TLS=1 BUILD=build/tls all` + mock TLS test), optionally full NeXS31/RV32 regression if touched (should not be). Restore `tests/golden/tmp_ghist.ngb.ghist` before commit. |

**M5 exit:** release notes in `docs/stuck.md`/`docs/stuck_contracts.md`/README/
DEVLOG; branch pushed; working tree clean; residual non-claims explicit (no
media upload, no PHP/WP plugins, no public accounts/comments, no multi-tenant,
`nina` snippets trust model/runners as documented, W1/W2 actual choice
recorded). **Contract audit:** full coverage report committed; compiled
services launched with `--contracts=all` in deploy templates; contract tests
and on/off parity green.

---

## 4. Traceability matrix (discovery gaps → plan tasks)

| Discovery gap / increment | Plan tasks | Builtins / files |
|---|---|---|
| G1 / I1 request reader | S0.1, S1.1, S2.1 | `http_read_request`; `stueck_request.nina`, `stueck_app.nina` |
| G2 / I2 JSON | S0.4, S1.2, S2.2, S2.5 | `json_parse`, `json_stringify`; store/admin API |
| G3 / I3 sessions/cookies/CSRF | S0.3, S1.3, S2.3 | `base64_encode`, `url_decode`, `url_encode`; `stueck_auth.nina` |
| G4 / I6 HTTP/TLS LLM | S0.5, S1.6, S4.2 | `http_request` (W1) or sidecar (W2); worker |
| G5 / I7 `require` lifecycle | S0.2, S3.4 | `stuck/server.nina`, `stuck_snippets.nina`, validation tests |
| G6 / I5 string/template helpers | S1.5, S2.2, S3.2 | `str_*` helpers |
| G7 / I4 filesystem/static | S1.4, S2.2, S5.1 | `atomic_write_file`, `mkdir`, `remove`, `rename`, `realpath` |
| G8 media upload | S5.2/S5.3 (deferred) | assets via proxy/CLI; upload future non-claim |
| G9 cache/ETag/publish/snapshots | S0.6, S1.4, S2.2, S2.4, S4.3 | pointer `CURRENT`, snapshots/revisions, headers/304 |
| G10 jobs/worker/queue | S0.5, S4.1, S4.2, S4.5 | job files + `stuck/worker.nina`/sidecar |
| G11 validation/isolation/sandbox | S0.2, S0.6, S3.4, S3.5 | worker validation, safe mode, boot-load/restart/runner |
| G12 admin UI/preview | S2.3, S3.3, S4.4 | `stuck/admin/*`, preview token/CSP |
| Eiffel/DbC contracts (review R1–R15, D13) | S0.7, S1.7, M2–M4 tasks, S5.1–S5.4, §7 checklist | `docs/stuck_contracts.md`, `tests/run_stuck_contracts.sh`, contract clauses in `stuck/lib/*.nina` and `StueckSnippet_*`, `--contracts=all` deploy flags |

---

## 5. Verification commands (reference)

```sh
# per builtin / core increment
make test
make check-alloc
make test-asan
sh tests/run_regal.sh
sh tests/run_regal_mvc.sh
sh tests/run_regal_ka.sh
sh tests/run_stuck_core.sh
sh tests/run_stuck_snippets.sh
sh tests/run_stuck_studio.sh
sh tests/run_stuck_security.sh
sh tests/run_stuck_contracts.sh
make test-stuck              # M5 aggregate shell target

# contracts on/off compiled check (interpreter defaults all; compiled defaults off)
./build/NINA-78 --contracts=all stuck/server.nina   # interpreter
# compiled service must be launched with --contracts=all per D13/systemd
# (tests/run_stuck_contracts.sh covers failure with/without flag + parity)

# TLS worker/HTTP client checks (when S1.6/S4.2 land)
make NINA78_TLS=1 BUILD=build/tls all
sh tests/run_ninaps_tls.sh   # existing TLS gate; keep green if TLS touched
# new TLS-specific mock test per S1.6/S4.2

# before commit after make test
git checkout -- tests/golden/tmp_ghist.ngb.ghist  # if rewritten by make test
```

Test scripts must use `./tmp/stuck_test` (or unique subdir) and configurable
ports (e.g. `STUECK_PORT=18080`), clean up processes with `trap`, and never
bind default `:8080` in `make test`/CI-less runs; `make test` itself remains
offline/no-network. Contract tests run CLI cases with both `--contracts=all`
and `--contracts=off` (successful output identical; violations fail under
`all`, skipped under `off`; we never use `off` to hide a contract failure).

---

## 6. Risks and mitigations

| Risk | Mitigation |
|---|---|
| Actor crash/step budget takes down server (G11) | Result-Hash parsers (no diag for bad input), validation, safe mode, boot-load/restart or runner for `nina`, phase gates E1/E2/E3/E4/E9, supervisor restarts |
| NINA per-byte loops too slow / exceed 100k steps | C builtins for request/JSON/filesystem; fixed-slot renderer; measure page/render steps in M0; pre-render/cache if needed |
| `require` semantics in actors/bytecode differ | S0.2 tests before S3.4; default boot-load + restart; defer/runner fallback |
| Login PBKDF2 DoS | Rate limit per IP + proxy; measure E5; worker auth fallback |
| LLM sidecar/provider scope/lock-in | W1 default with W2 fallback; provider env abstraction; mock provider; non-streaming JSON first; audit/quotas |
| Publish partial/corruption | atomic_write_file temp+fsync+rename, `CURRENT` pointer, snapshots/reversions, rollback tests |
| Path traversal/XSS/CSRF/prompt injection | allowlist slugs/patch roots/realpath, escaping, CSRF/Origin, CSP/token preview, security gate S5.1 |
| Scope creep (full WP parity) | D1/D10 non-goals; M2–M4 acceptance limited to pages/snippets/studio; later features listed as non-claims |
| Contract failure crashes actor/server (D13/R2) | Contracts never validate untrusted input; result-Hash parsing; contract tests + real-actor failure tests; safe mode/runner for `nina`; malformed input never triggers contract |
| Contracts silently off in compiled binaries (LIM-046) | `--contracts=all` in systemd/deploy/tests; S0.7/S1.7/S5.4 compiled on/off tests; documented production policy |
| Contract expressiveness too limited / churn | Purity whitelist style rules (`docs/stuck_contracts.md`); scalar invariants; `# contract: not expressible` + body check; contracts written when interface stable |

---

## 7. Review & acceptance checklist (per milestone)

Before marking a milestone/increment done (and before committing):

1. **Achievements & tests:** all task acceptance items checked; new tests
   pass; existing gates pass (`make test`, `check-alloc`, `test-asan` for C,
   `tests/run_regal*.sh`, relevant `tests/run_stuck_*.sh`); outputs recorded
   in DEVLOG/commit message.
2. **Eiffel/DbC contract audit:** every new/updated Stück NINA class has
   invariants where scalar state exists; every public method has a contract
   or `# contract: not expressible (<reason>)` + body check; `docs/stuck_contracts.md`
   coverage table updated; contract fixtures/tests added; `--contracts=all`
   vs `--contracts=off` successful goldens identical; compiled service tested
   with `--contracts=all`; no client-input path can trip a contract.
3. **Failure safety:** untrusted/malformed/oversized input cannot crash a
   Regal actor; parse results/validation errors mapped to HTTP codes; actor
   crash/step-budget containment verified for `nina` snippets (or feature
   gated); snippet/Studio errors logged/safe mode.
4. **Security:** auth/CSRF/session/rate-limit, path allowlists/realpath,
   escaping/XSS, prompt patch allowlist, preview token/CSP, secrets/log
   hygiene checked for new surface; no new secrets in repo/site.
5. **Docs:** `docs/stuck_contracts.md`, `docs/stuck.md` (if touched), README,
   DEVLOG updated; non-claims explicit; stale docs corrected (Hash/require).
6. **Review:** self-review against `plans/STUCK_CODING_PLAN_REVIEW.md`
   findings R1–R15; any deviation from D1–D13 recorded with rationale and
   test evidence; commit pushed to `origin/Stück`; working tree clean.

---

## 8. Non-claims of this plan

- No code was written by this plan; M0–M5 are planned increments. Until a
  task is implemented and tested, it is not claimed as existing.
- Not in v1: PHP/WordPress plugin compatibility, WordPress DB/WXR import,
  public user accounts/comments/registration, e-commerce, i18n, search engine,
  multipart media upload, multi-tenant hosting, chat-generated `nina` code,
  security sandbox inside NINA-78 (runner/container later), RV32/NeXS31 changes.
- Contracts are runtime assertions under NINA-78's expressiveness limits (no
  `require else`/`ensure then`, no exception handling, pure whitelist, shallow
  `old`); they are not proofs and do not replace input validation/tests.
- Any deviation from D3/D4/D6/D8/D9/D13 must be recorded in `DEVLOG.md` and the
  discovery/plan docs with rationale and test evidence.
