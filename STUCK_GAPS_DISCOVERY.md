# Discovery — NINA-78 / Regal gaps for Stück

**Status:** v0.1 (dedicated gap discovery) · 2026-12-30
**Branch:** `Stück` · **Companion to:** `STUCK_DISCOVERY.md` (v0.3, same branch)
**Coding plan:** `plans/STUCK_CODING_PLAN.md` (v2) turns these gaps into tasks
S0.1–S5.4 / builtins S1.1–S1.7 with locked decisions D1–D13 (incl. Eiffel/DbC
contracts); review/findings R1–R15 + contract plan are in
`plans/STUCK_CODING_PLAN_REVIEW.md` (v1).
**Scope:** deep dive on the gaps listed in `STUCK_DISCOVERY.md` §7:
Regal's single 65 536-byte read and header/body parsing limits, missing JSON
support, sessions/cookies/CSRF, HTTP/LLM client, `require(path)` reload/
class-unload limits for `nina` snippets, no snippet sandbox, no media upload,
and caching/publish needs. It also records capability corrections (Hash and
`require` already exist in current NINA-78) and concrete Phase 0 experiments /
proposed increments before any Stück coding plan.

> This is a discovery, not an implementation plan or a claim that code was
> added. All "verified" statements below come from the files in this repo at
> branch `Stück` (`90257a8` + this doc) or from the cited docs; "Phase 0" marks
> items that must be measured before choosing an implementation.

---

## 0. TL;DR

- **Stück's biggest structural constraint is not any single missing builtin:**
  Regal spawns **one actor per TCP connection**, each with its own VM/arena/
  objects. There is no shared mutable app state across connections, no
  exceptions/try-catch, and a crash or `SP_ACTOR_STEP_BUDGET` (100 000 steps)
  overflow in a connection actor propagates through `actor_drain()` and can
  abort `RegalServer#serve`. Sessions, snippet cache, jobs and chat state must
  therefore live in **external files/stores** or a **separate worker process**;
  `nina` snippets must not be able to crash the public server (run them in a
  worker/child, or restrict MVP to front-end snippets).
- **Regal's HTTP layer is a demo parser, not a production HTTP server.** It
  does one `tcp_read(fd, 65536)` per request, splits on `\r\n` and `:` (header
  value keeps leading space, truncated at second `:`), does not honor
  `Content-Length`/chunked/multipart, and only knows 200/404/500 reasons. It
  needs a real request reader (looped reads + caps) and response status/header
  helpers for Stück admin API/forms.
- **NINA-78 already has more than expected:** `Hash` (CP-49), `require` at
  top-level and as a runtime builtin (CP-74), optional TLS client/server with
  certificate/hostname verification (`NINA78_TLS=1`, CP-82), PBKDF2 password
  hashing, CSPRNG hex tokens, constant-time token compare, `html_escape`,
  binary-safe `read_file`/`write_file`, `Property` (atomic tmp+rename save) and
  `Graph` (WAL/checkpoint/history). Some old docs (`docs/regal_spec.md`,
  grammar notes) are stale and still say "no Hash/no require".
- **Real missing pieces:** JSON parse/serialize, cookie/URL helpers, base64
  encode, HTTP client framing + timeouts/SSE (or a sidecar worker), dynamic
  class reload/unload, exception-free error containment for snippets, a
  security sandbox, filesystem directory/atomic-rename/fsync operations
  (`write_file` is in-place `wb`), multipart/large-body upload (plus step-budget
  limits on per-byte NINA loops), and shared caching/revalidation.
- **Recommended path:** Phase 0 spikes to measure (request/body -> builtin vs
  pure NINA; `require` reload + actor crash/step budget; PBKDF2 login cost; mock
  Studio job worker) then Phase 1 add **G1 request reader + G2 JSON + minimal
  filesystem/atomic builtins + pure-NINA sessions/cookies/CSRF**; keep `nina`
  snippets admin-trusted/restart-on-publish or deferred (front-end snippets
  first); choose **W1 NINA worker vs W2 small sidecar** for Studio/LLM based on
  measured effort; public static assets served by reverse proxy, not Regal.

---

## 1. Method and capability corrections

### 1.1 Verified facts vs stale docs

| Claim often repeated | Verified reality at `90257a8` | Consequence for Stück |
|---|---|---|
| "NINA-78 has no Hash" | **False now.** Hash implemented CP-49 (`src/hash.c`, `SP_VAL_HASH`, `SP_RECV_HASH`; literal `{ "k" => v }`, `h["k"]`, `h["k"] = v`, `length/size/has_key/keys/values/each`; `docs/grammar.md` §9bis; LIM-051 says keys String only, no `delete`, insertion order). Regal's `docs/regal_spec.md` and some grammar prose still say no Hash (they predate CP-49). | JSON objects can map naturally to Hash; Stück code can use Hash; keep Regal legacy Array-of-pairs API for backward compatibility, or update Stück Request wrapper. |
| "NINA-78 has no `require`" | **Partially false now.** CP-74 added top-level `require "path"` and runtime builtin `require(path)` (require-once parse/resolve; `src/eval.c` `sp_eval_require`, `sp_require_resolve`; `src/codegen.c` static-def emit; tests/docs/issues CP-74). The method-prologue contract clause `require "file"` is still refused (`docs/grammar.md` line ~267, `SP_ERR_UNSUPPORTED`); Regal's old spec/LIM-043 still says concatenate because it predates CP-74. | Stück can use top-level/builtin `require`; dynamic snippet loading is possible in interpreter mode with caveats (G5), not a missing feature entirely. |
| "No TLS in NINA-78" | **Optional TLS exists** (`NINA78_TLS=1`, OpenSSL, CP-82): `tls_connect(host, port, ca_file)`, `tls_server_new`, `tls_accept`, `tls_starttls`, `tls_is_active`, `tls_last_error`; TLS 1.2+, peer+hostname verification, system CA or ca_file, SNI/IP check, 15 s blocking handshake, tables 16 CTX / 128 conns; stubs return false/-1 without flag. Regal itself still uses `tcp_*` (reverse proxy recommended). | Outbound LLM HTTPS and optional native TLS server are build-flag options; missing pieces are HTTP framing/timeouts/streaming/JSON and worker separation (G4), not TLS itself. |
| "No binary/file I/O" | `read_file`/`write_file`/`append_file` are binary-safe (`rb`/`wb`/`ab`), whole-file in arena, path < 4096; `read_file` grows in arena; `list_dir`, `path_kind`, `file_lock`/`file_unlock` exist. | Media bytes can be stored/read, but no streaming, no atomic write, no directory ops/rename/unlink/fsync (G7/G9), and one `tcp_read` cap (G1/G8). |
| "No crypto/auth primitives" | `hash_password`/`verify_password` (PBKDF2-HMAC-SHA256, fixed 600 000 iterations, CSPRNG salt), `pbkdf2_sha256_hex`, `random_bytes_hex`, `sha256_hex`, `aes256gcm_*`, `token_compare` (constant-time), `base64_decode`, `html_escape`, `to_upper`, `ord`/`char_by_code`, `time_now`/`clock_ms`, `tcp_peer_addr`, `env(name)` (getenv only). Missing: `base64_encode`, URL decode/encode, HMAC helper, cookie/session/CSRF helpers, configurable KDF cost. | Auth is buildable in pure NINA + existing crypto, but login CPU cost and missing cookie/URL helpers need handling (G3). |

### 1.2 Documentation drift to fix in the coding plan

- `docs/regal_spec.md` and `docs/grammar.md` §11/LIM-043 still state "pas de
  Hash, pas de `require`" for Regal. Current grammar has Hash (§9bis) and
  `require` (CP-74), but old Regal code/tests (`examples/regal.rb`,
  `tests/run_regal*.sh`) still concatenate files and use Array headers; keep
  them passing (backward compatibility) and document the new capabilities for
  Stück.
- `docs/grammar.md` line ~277 still says "il n'existe pas de Hash" while §9bis
  documents Hash; clean this up when adding G2 JSON.
- `docs/limitations.md` LIM-041 still says "pas de keep-alive" although Regal
  CP-55 implements keep-alive at app level (transport itself unlimited); clarify
  transport vs framework.

---

## 2. Gap matrix (priority and blocking impact)

| ID | Gap | Blocks | Recommended resolution | Phase |
|---|---|---|---|---|
| G1 | Regal HTTP request/response layer (single read, header/body parsing, statuses, query/cookies) | admin forms/API, auth, snippet save, Studio POST | Phase 0 pure-NINA fix/measure; Phase 1 C builtin request reader + response helper/status map | P0/P1 |
| G2 | JSON parse/serialize | admin JSON API, Studio patches/LLM, import/export | C builtins `json_parse`/`json_stringify` mapped to Hash/Array/scalars (after Phase 0 design) | P1 |
| G3 | Sessions/cookies/CSRF/auth glue, KDF cost/rate limits | admin login, CSRF, roles, Studio auth | pure-NINA session/cookie/CSRF on existing crypto + files/Property; add base64_encode/url_decode/hmac helpers, login rate-limit/worker | P1 |
| G4 | Outbound HTTP/TLS/streaming LLM client | Studio provider calls | W1 NINA worker (needs JSON/HTTP helpers) or W2 small sidecar; non-streaming JSON first; separate process | P0/P3 |
| G5 | `require(path)` reload/class-unload/require-once lifecycle | WPCode-like `nina` snippets hot edit/reload | Phase 0 experiment; restart-on-publish or precompiled-at-boot; unique class names; no hot class replace | P0/P2 |
| G6 | Template/string helpers (replace/join/index_of etc.) | layout slots, shortcode tokens, page render | pure-NINA assembly for fixed slots; small string builtins if measurements/step budget require | P1/P2 |
| G7 | Filesystem ops beyond read/write (mkdir/rename/remove/realpath/atomic write/fsync) | snapshots/atomic publish, sessions/jobs dirs, safe paths | C builtins or flat-file layout without mkdir; reverse proxy for assets; tests | P1/P2 |
| G8 | Media upload / large bodies / multipart / binary body | admin media uploads | defer MVP (CLI/assets dir); later raw-body PUT with cap or multipart builtin; reverse proxy body cap | P4 |
| G9 | Shared cache/ETag/publish snapshots (no shared app ivars across actors!) | performance, atomic publish/rollback, cache invalidation | file-based snapshots + pointer, atomic_write/rename; reverse proxy cache; app ETag/304 support | P1/P2 |
| G10 | Job queue/worker state (no shared state across actors) | Studio jobs, validation, chat history | file/Property job dir + dedicated worker process; unique file names + atomic rename/marker; polling API | P0/P3 |
| G11 | Snippet validation/isolation/sandbox (actor crash & 100k-step budget) | safe `nina` snippets / WPCode parity | front-end snippets first; validation in worker; `nina` runner process or admin-trusted + restart/safe mode; OS sandbox later | P0/P2 |
| G12 | Admin UI/preview assets & isolation | `/admin` UI, code editor, preview iframe | local static HTML/CSS/JS served via proxy/read_file; tokenized preview origin; no CDN | P1 |

---

## 3. G1 — Regal HTTP request/response layer

### 3.1 Verified current behavior

From `examples/regal.rb`:

- `RegalServer#serve` loops `tcp_poll(listen, 1)` → `tcp_accept` → spawns a
  fresh actor `RegalApp` instance per TCP connection (`actor_spawn(app_class,
  "handle")`) → `actor_send(handle, fd)` → `actor_drain()`.
- `RegalApp#handle`:
  - loops at most 100 requests per connection (CP-55 keep-alive);
  - calls `raw = tcp_read(fd, 65536)` **once** per request; if empty closes;
  - `parse_request(raw, fd)`:
    - `lines = raw.split("\r\n")`, request line `parts = lines[0].split(" ")`;
    - `parts[1].split("?")` → path/query (raw, no percent-decoding);
    - headers: each line `line.split(":")`, value = `kv[1]` — **keeps the
      leading space** (`" close"`, `" keep-alive"`), **truncates at the first
      `:` inside the value** (LIM-042); header folding/duplicates not handled
      beyond linear search in `Request#header` (case-insensitive via
      `to_upper`);
    - body is not separated: any body bytes after `\r\n\r\n` sit in `env.raw`
      (and only if they arrived in that single 65 536-byte read);
  - `do_close = req.header("Connection") == " close" || req.version != "HTTP/1.1"`;
  - `write_response` sends `HTTP/1.1 <status> <reason>` where `reason()` only
    knows 200/404/500 and otherwise returns literal `"Status"`; sends
    `Content-Length` (sum of body string lengths), `Connection`, app headers,
    then body strings; **no chunked/streaming**, no default Content-Type, no
    gzip, no ETag/cache logic (app can add headers via headers array);
  - errors in request/parse/action abort the actor; `actor_drain()` propagates
    the first crash diagnostic to the supervisor main loop (see G11).
- Transport limits (`src/builtins.c`, `src/config.h`):
  - `SP_TCP_READ_MAX = 65536`; `tcp_read(fd, max)` max 65 536 and stack buffer
    per call; returns whatever `read()` returns (may be a partial HTTP request
    or just headers);
  - `tcp_write` loops until all bytes written; `tcp_poll(fd, timeout_ms)` polls
    readability (also checks `sp_tls_pending`); `tcp_peer_addr(fd)` returns IP
    string; `tcp_listen` binds `0.0.0.0` (no bind-address option; firewall/proxy
    needed); `tcp_connect` is IPv4-only (`getaddrinfo` with `AF_INET`).

Consequences for Stück:

1. Any admin POST/JSON body can be split across TCP reads, exceed 65 536 total
   (headers included), use `Content-Length`/chunked, or use forms/multipart;
   current Regal parser cannot reliably read it.
2. Header parsing corrupts `Connection`/`Content-Type` values if they contain
   `:` and keeps leading spaces; request line/path parsing is naive; malformed
   requests can produce nil/empty parts errors -> actor crash → server loop
   abort (G11).
3. `RegalApp` has no shared state across connections: `@ivars` are per
   connection actor (see G9/G10), so even rate counters/session cache cannot
   live in app memory.
4. Response statuses needed by Stück (204, 301/302/303, 304, 400, 401, 403,
   404, 409, 413, 415, 429, 431, 500) are not in `reason()`; app can return
   headers/body but status line reason will say `"Status"` unless extended.

### 3.2 Options

**A. Pure-NINA Stück request reader (no C change first).**
Override `RegalApp#handle` in `StueckApp` (or a `StueckRequest` base):
loop `tcp_read(fd, 4096/8192)` until `\r\n\r\n`, parse headers with trimming,
read `Content-Length` bytes, cap sizes, parse query/cookies; build response
with extended reason map and headers. Pros: all in NINA-78, no C gates.
Cons: per-byte/line NINA loops cost interpreter steps; actor step budget is
100 000 per message (`SP_ACTOR_STEP_BUDGET`), so a large body/header or
pathological request can crash the actor/server; string search lacks
`index_of`/`replace`; GET performance likely worse; no timeout on blocking
`tcp_read` unless reactor mode/sockets nonblocking; TLS pending-buffer
handling would be reimplemented.

**B. C builtin request reader (Phase 1, recommended for production).**
Add `http_read_request(fd, max_head, max_body, timeout_ms)` in
`src/builtins.c` (+ `src/resolve.c` whitelist) returning a Hash/Array (Hash
exists) with method/target/path/query/version/headers/body; loop reads with
`poll`/timeout, support `Content-Length` (cap, 413/431 semantics signalled via
diag or a result field), reject chunked/multipart in MVP with clear 400/501,
trim header values, parse cookies/query into raw strings (URL decode can be a
small separate helper). Must be arena-only (no malloc; `make check-alloc`),
TLS-aware (use `sp_tls_is_active`/`sp_tls_read`/`sp_tls_pending`), reuse
`SP_TCP_READ_MAX` or configurable stack buffer, and add unit/integration tests
with fragmented TCP writes. Keep `RegalApp` legacy behavior intact (new base
class `StueckApp`/`HttpApp` or opt-in method), or add `http_read_request` as a
standalone builtin so `examples/regal.rb` tests remain unchanged.
Cons: new C builtin, tests, docs, grammar §10 update; still no chunked/SSE
unless implemented (can add later, or terminate at proxy/worker).

**C. Put a real HTTP server in front (reverse proxy / sidecar) and keep Regal
for app logic over a simpler protocol.** Rejected for core Stück (defeats
"Regal server" requirement), but reverse proxy still useful for TLS/static
assets/rate limits.

### 3.3 Recommended increment (G1)

- **Phase 0 experiment:** test current Regal with a POST body split into two
  `send()` writes / >65 536 bytes / header containing `:`; record failure
  modes; implement a minimal pure-NINA looping reader prototype and measure
  steps for 8 KiB/64 KiB bodies against the 100 000 actor step budget.
- **Phase 1:** add `http_read_request` builtin (or `tcp_read_http` helper)
  returning a Hash; define caps/config: `max_head` 16 KiB, `max_body` 64 KiB
  MVP admin JSON/forms, later configurable 1 MiB staging; reject unsupported
  `Transfer-Encoding: chunked` with 501/400 for MVP (Studio/LLM worker uses
  its own HTTP client); parse `Cookie` header raw and URL-decode via helper;
  add `http_reason(status)`/response helper or just extend `StueckApp` reason
  map in NINA (simpler: pure NINA map, no builtin needed); support `304` when
  ETag matches.
- Tests: fragmented request, oversized header/body, duplicate headers, colon
  in value, keep-alive multiple requests, malformed request doesn't kill actor,
  binary body round-trip, TLS socket if `NINA78_TLS=1`.

---

## 4. G2 — JSON support

### 4.1 Verified current behavior

- `grep json` across `src/` and docs: **no JSON parser/serializer builtin**
  (only docs roadmap mention `--error-format=json` not implemented).
- `Hash` exists (CP-49) with String keys, literal syntax, indexing, `has_key`,
  `keys`, `values`, `each` (actor-per-entry block), insertion order, no
  `delete` (LIM-051), deep-copyable across actors.
- `MasgPack` (`pack`/`unpack`) exists as binary serialization for NINA values
  (nil/bool/int64/float/decimal/string/array/hash; no objects/graphs/property/
  classes/blocks; LIM-064); `Property` files = `PRP1` + MasgPack, `Graph` uses
  `NGB1` + WAL; neither is JSON.
- Existing text helpers: `html_escape`, `split`, `to_upper`, `ord`,
  `char_by_code`, `base64_decode`; no `json_escape`, no `base64_encode`, no
  generic `replace`.
- JSON is needed for: admin API request/response bodies, Studio chat job
  payloads/patch sets (LLM APIs are JSON), import/export manifests, optional
  config/tooling; `Hash` gives a natural object representation but NINA has no
  UTF-8 validation or JSON number semantics predefined.

### 4.2 Proposed builtin design (decision needed before code)

- `json_parse(text) -> value`
  - JSON object → `Hash` (String keys; duplicate-key policy: reject or
    last-wins — recommend reject for untrusted input or last-wins documented;
    prefer reject to avoid ambiguity);
  - JSON array → `Array`; string → `String` (bytes; `\uXXXX` escaped to UTF-8,
    surrogate pairs handled, lone surrogates rejected or replacement policy);
    integer → `Integer` if fits int64 else error or Float (choose: int64 only,
    overflow `SP_ERR_TYPE`/`SP_ERR_LIMIT`); fractional/exponent → `Float`
    (binary64; document precision; decimal not used for JSON input to keep
    predictable LLM/JS compatibility) or decimal if scale ≤ 9? Recommend Float
    for JSON numbers with `.`/`e`, integer for no fraction; `true/false` bool;
    `null` → `nil`.
  - Limits: max input bytes (e.g. 1 MiB default, configurable), max depth
    (e.g. 64), max total values/keys/string length, reject trailing garbage,
    reject invalid escapes/control bytes, avoid recursion stack overflow
    (iterative or depth-checked); errors with clear `SP_ERR_*` code.
  - Arena-only allocation; `make check-alloc`; add to `builtins.c` table +
    `resolve.c` whitelist + docs/grammar + unit/golden tests.
- `json_stringify(value) -> String`
  - Hash → object (insertion order deterministic; keys must be String,
    escape `"`/`\`/control chars with `\u00XX` or short escapes, output UTF-8
    bytes as-is), Array → array, String/Integer/Float/DECIMAL?/bool/nil;
    decide decimal/float formatting (same as `to_s`? `to_s` for float is
    shortest round-trip; decimal fixed COBOL with scale? document); reject
    unsupported types (Graph/Property/Bytes/object/class/block) with
    `SP_ERR_UNSUPPORTED`; no pretty-printing MVP (add `json_pretty` later if
    diff/LLM prompts need).
- Optional convenience builtins if needed: `json_parse`/`json_stringify`
  sufficient; no JSON path library in MVP.
- Tests: primitives, escapes/control/UTF-8/surrogate, nested objects/arrays,
  depth/size limits, invalid JSON errors, round-trips, Hash order stability,
  numbers edge cases (int64 min/max, floats, exponents), no allocation
  outside arena, `resolve` whitelist test.

### 4.3 Alternatives

- **Pure NINA JSON library** over Hash/Array/String: possible but slow
  (NINA string indexing is 1-byte strings), risks bugs, consumes step budget
  for LLM-size payloads; acceptable only for tiny fixtures/mock server.
- **Sidecar-only JSON (W2 worker):** LLM calls parse JSON in sidecar; admin
  API still needs JSON to browser (could return Property/MasgPack or
  line-based and let admin JS parse? browser cannot parse MasgPack easily);
  recommended to add G2 early regardless for admin API and Studio.

---

## 5. G3 — Sessions, cookies, CSRF, authentication

### 5.1 What exists / what is missing

Exists:
- `hash_password(pwd)` → `"pbkdf2$600000$<salt_hex>$<dk_hex>"` using CSPRNG
  salt and PBKDF2-HMAC-SHA256 with **fixed 600 000 iterations**
  (`SP_PBKDF2_ITER_DEFAULT`); `verify_password(pwd, stored)` constant-time
  compare; `pbkdf2_sha256_hex(pwd, salt, iterations, dklen)` flexible low-level
  (iterations 1..10 000 000, dklen 1..64);
- `random_bytes_hex(n)` (CSPRNG hex; n bound? check builtin limits), `sha256_hex`,
  `aes256gcm_encrypt/decrypt`, `token_compare(a,b)` constant-time (loops max
  len XOR; bool), `time_now()` epoch seconds, `clock_ms()` monotonic ms,
  `tcp_peer_addr(fd)` client IP string for rate limiting;
- `env(name)` read-only `getenv` (admin username/password hash/session secret
  can come from environment; no `setenv`).

Missing / problematic:
- No cookie parse/serialize builtin (pure NINA can split `Cookie` header on
  `;`/`=` with `split`; `Set-Cookie` is just a response header array entry, so
  serialization is easy; parsing quoted values/attributes needs care).
- No URL decode/encode, no `base64_encode` (only decode); no HMAC builtin
  (could use `sha256_hex(secret + body)` but HMAC is preferable for signatures;
  P0 not blocking).
- No session storage primitive shared across actor connections: each
  connection actor has its own VM/arena; `Property` is a mutable pointer in one
  arena and **cannot be copied between actors** (`SP_COPY_UNSUPPORTED`,
  LIM-065); `Property#save` is tmp+rename crash-safe but has no inter-actor
  lock / lost-update protection ("un seul acteur propriétaire par fichier",
  LIM-065). `file_lock` uses blocking `flock(LOCK_EX)` and could stall the
  single OS thread if used in a server actor; locking belongs in worker or
  avoid shared mutable files (per-session files, unique resource names).
- No CSRF framework; need random token per session, hidden field/header,
  `token_compare`, SameSite/Origin checks.
- **PBKDF2 cost blocks the process:** 600 000 HMAC-SHA256 iterations in C on
  login/verify; a login attempt occupies the single OS thread (all actors) for
  its duration. An attacker spamming `POST /admin/login` can DoS the public
  site; need rate limiting (per-IP counter via `tcp_peer_addr`), reverse proxy
  rate limit, and/or auth verification in a worker process; measure actual
  millisecond cost in Phase 0. `hash_password` also blocks at admin setup.
- No password-change/bootstrap flow; admin credentials likely provided via
  env (`STUECK_ADMIN_USER`, `STUECK_ADMIN_PASSWORD_HASH`) or initial CLI tool;
  no secret store beyond env/files (ensure `site/`/logs never leak).

### 5.2 Proposed design

- **MVP auth:** single admin credential from env or hashed credential file
  outside `site/` (`STUECK_ADMIN_USER`, `STUECK_ADMIN_PASSWORD_HASH`), login
  form `POST /admin/login` with rate limit per IP + global lockout/backoff,
  session token = `random_bytes_hex(32)` stored hashed (sha256) in
  `sessions/<token_hash>` file with expiry/ip/user-agent hash/CSRF token;
  cookie `stueck_session=<token>; HttpOnly; Secure; SameSite=Lax; Path=/admin`
  (SameSite Strict if no external return links; Secure only behind TLS or
  configurable for localhost). Logout deletes/expires session; scheduled/worker
  cleanup; session reads/writes are per-token files (no shared Property race);
  use `read_file` + `write_file` or new `atomic_write_file` (G7/G9); no
  `mkdir` needed if `site/sessions/` pre-created or flat path — need directory
  ops for cleanup (G7).
- **CSRF:** per-session random token embedded in admin HTML `<meta>`/hidden
  input or JS header `X-Stueck-CSRF` for POST/PUT/DELETE; compare with
  `token_compare`; verify `Origin`/`Referer` host when present; reject
  cross-origin mutations; SameSite=Lax cookie defense-in-depth.
- **Roles:** MVP admin only; if editor role added, session record carries role;
  `nina` snippet/settings require admin.
- **Helper builtins to add (small, Phase 1):**
  - `base64_encode(string) -> String` (mirror of existing decode; useful for
    Basic auth/binary temp tokens/LLM images later);
  - `url_decode(string) -> String` / `url_encode(string) -> String` (query
    parameters, redirect targets, filenames);
  - optional `hmac_sha256_hex(key, msg)` for webhook/CSRF signing; can defer if
    no external webhooks in MVP;
  - optional `const_time_eq` already covered by `token_compare`.
- **Login CPU:** Phase 0 measure `verify_password` latency; if >~100 ms or
  spammable, either run login verification in worker (`stueck-worker` auth
  job or dedicated auth endpoint with queue) or accept with strict rate limit +
  reverse proxy limit (document trade-off); do not lower PBKDF2 iterations
  silently; if configurable KDF is added, keep 600k default and tests.
- **Test cases:** wrong password/unknown user, rate limit, session expiry,
  cookie flags/parse, CSRF missing/wrong/origin cross-site, logout, session
  fixation (new token on login), no session fixation on failed login,
  `Set-Cookie` headers, `tcp_peer_addr` behind proxy trust caveat (X-Forwarded-For
  not trusted unless proxy sets/overwrites; use proxy remote addr or configured
  trust).

---

## 6. G4 — Outbound HTTP/TLS/streaming for LLM provider

### 6.1 Verified current behavior

- Optional TLS (`make NINA78_TLS=1`, `src/tls.c`): `tls_connect(host, port,
  ca_file)` uses `tcp_connect_raw` (IPv4 only via `getaddrinfo` `AF_INET`),
  then `sp_tls_client_start`: TLS 1.2 min, `SSL_VERIFY_PEER`, CA from ca_file
  or system default paths, SNI + hostname or IP verification,
  `SSL_set_connect_state`, blocking handshake with 15 s SO_RCVTIMEO/SO_SNDTIMEO
  (`SP_TLS_HANDSHAKE_TIMEOUT_S 15`, temporarily switching fd to blocking even
  under reactor), returns fd or -1; `tls_server_new(cert, key)` +
  `tls_accept(ctx, fd)` also blocking 15 s handshake; `tls_starttls(fd, host,
  ca_file)` upgrades existing fd; `tcp_read`/`tcp_write`/`tcp_close`/`tcp_poll`
  are transparent when fd is TLS (`sp_tls_is_active`, + `sp_tls_pending` for
  buffered bytes); without `NINA78_TLS=1` all `tls_*` are stubs
  (`tls_available()` false, connect returns -1).
- No HTTP client framing: no request builder, no status/header parser, no
  `Content-Length`/chunked body reader, no redirects, no retry/backoff, no
  configurable connect/read timeouts, no connection reuse/keep-alive management,
  no proxy support, no SSE/event-stream parser; `tcp_read` returns up to 65 536
  per call and does not raise timeout.
- `tcp_connect_raw`/`getaddrinfo` blocking; default server scheduler is
  blocking IO (`--io=blocking`), actor per connection; calling `tls_connect`
  from a Regal connection actor blocks the whole process for DNS/connect/15 s
  handshake (and TLS handshake temporarily blocks even with `--io=reactor`).
- `env(name)` reads API key from process env; no secret file builtin beyond
  `read_file`; no TLS cert verification bypass needed (good, keep verification).
- `NINA-78 compile` embeds source into standalone binary linked with
  `NINA78_LIB`; a TLS-enabled worker must be compiled with `NINA78_TLS=1`.

### 6.2 Options (revisit from STUCK_DISCOVERY §6.5)

| Option | What | Pros | Cons |
|---|---|---|---|
| **W1 — NINA-78 worker** | Separate compiled/interpreter NINA-78 process (`stueck-worker`, built `NINA78_TLS=1`), polls job files, calls provider with `tls_connect` + new HTTP/JSON helpers | Same language/runtime; TLS client verified; no extra runtime; isolated from Regal so blocking DNS/TLS doesn't stall public server; can be supervised/restarted | Needs G2 JSON + HTTP client helper (or robust NINA HTTP client) + chunked/Content-Length parsing + timeouts/SSE-or-nonstream + job queue (G10); C work maybe 2–4 days + tests |
| **W2 — small sidecar worker** | Tiny Python/Node/Go worker (or shell+curl?) that owns LLM HTTP, JSON, SSE, retries; reads/writes job files or localhost protocol; Stück Core remains NINA-78 | Fast MVP; reliable HTTP/JSON/streaming/timeouts; easy provider swap; mock test easy | Adds non-NINA runtime/deploy unit; must keep protocol simple (file jobs/JSON); still need G2 JSON for admin API/Studio patches in Regal unless sidecar returns HTML/diff/status and Regal stores/returns raw JSON strings (can pass through verbatim without parsing? Regal needs job metadata maybe Property/line format) |
| **W3 — optional external builder bridge** | Later route generation to Base44/other builder API | Optional ecosystem | Vendor lock-in, not MVP |

### 6.3 Recommended approach

- **MVP protocol: non-streaming JSON** (`stream: false` / regular response) to
  avoid SSE complexity in Regal/worker; job flow: admin POST prompt → Regal
  writes `jobs/<id>.req` (unique id via `random_bytes_hex`; no mkdir? precreate
  dirs) → worker claims/reads, calls provider, validates/transforms response to
  patch set, writes `jobs/<id>.json` + `jobs/<id>.done` marker → admin polls
  `GET /admin/api/studio/jobs/<id>` which checks marker/result and returns raw
  JSON string (Regal can return file contents verbatim as application/json
  without parsing! This lets Regal avoid JSON parsing in the Studio pass-through
  path; but G2 still needed for admin API/snippet meta/import-export).
- **Worker choice:** Phase 0 builds the file job protocol + mock provider so
  both W1/W2 are testable; decide W1 vs W2 based on G2+HTTP helper effort and
  whether SSE/local provider support is required. If W1: implement minimal
  `http_request` C builtin (TLS-aware, timeouts via poll, Content-Length +
  chunked decode) or pure-NINA HTTP over `tls_*` with strict caps/measured
  steps; non-streaming only first. If W2: keep JSON response pass-through in
  Regal; use G2 later for admin API.
- **Never call LLM from Regal connection actor synchronously** (blocking DNS/
  TLS for seconds stalls all requests); worker process only; supervisor restarts
  crashed worker; worker job timeout (wall-clock enforced by worker/sidecar or
  parent polling `actor_fork_check`/kill if using fork).
- **Security:** API key only in worker env/file (0600), never in `site/`,
  prompts/logs redacted; provider requests over TLS with cert verification;
  quotas/tokens budget recorded in job files; rate limit admin job creation;
  mock provider deterministic for tests/golden.

---

## 7. G5 — `require(path)` loading, reload and class-unload limits

### 7.1 Verified current behavior

- CP-74 (`src/eval.c`, `src/resolve.c`, `src/codegen.c`, `src/builtins.c`):
  - Parser accepts top-level `require "path"` (statement); codegen translates
    it to builtin `require(path)` (or `OP_PUSH_TRUE` when the required file is
    a "static" definition-only file already emitted into bytecode); resolver
    scans top-level requires before main resolve; runtime builtin `require`
    calls `sp_eval_require`.
  - `sp_require_resolve` reads file (`fopen`/`fseek`/`fread` whole file),
    parses, recursively resolves nested top-level requires, resolves classes
    into the `SpProgram` in append mode, registers in a require registry
    (`SpRequiredFile` list keyed by path). If already registered, parse/resolve
    is skipped (`require_once` at parse level) but `require_exec_top` still
    executes the file's top-level non-class/method statements each call; files
    containing only class/method definitions are effectively no-ops after first
    load.
  - `sp_eval_require` if not yet resolved (dynamic call in a method): calls
    `sp_require_resolve` now, then grows the runtime `klasses` pointer array if
    `prog->class_count > prog->klasses_built`; classes are created with
    `sp_class_new` and parent pointers from `prog->classes`.
  - Class table/`prog` grows append-only; there is **no unload/remove/replace**
    of classes or required-file entries; class reopening/redefinition is not
    supported (resolver duplicate checks; `class_reopen` fixture); old class
    objects remain in the program/class array; arenas are monotone (GC only
    actor young/main conservative sweep, not a module unloader).
  - `require_read_all` reads whole file into arena (`fseek/ftell`; no size cap
    beyond arena/config limits; path relative to process cwd or absolute);
    errors `SP_ERR_IO` "require: fichier introuvable ou illisible".
  - `NINA-78 compile` embeds the **main source** into C (`src/embed.c` calls
    same `sp_run_source` pipeline); top-level `require` files are read from
    disk at startup by `sp_require_scan_toplevel`, so a compiled binary still
    needs required files present on disk at runtime (unless static defs in
    bytecode). `.nbc` bytecode static defs: codegen emits classes statically
    and skips runtime require for definition-only files (`cg_required_file_is_static`);
    non-static/runtime require path in bytecode needs Phase 0 verification
    (bcvm sets prog context at `src/bcvm.c:1689` but AST registry semantics
    differ).
  - Grammar note: method-prologue contract clause `require "file"` (before
    statements) is still rejected (`SP_ERR_UNSUPPORTED`); use top-level
    `require` or builtin call `require("path")` inside method/expression.
    Old Regal examples/tests concatenate with `cat` and `docs/regal_spec.md`
    still says no require (predates CP-74).

### 7.2 Impact on Stück `nina` snippets

- A `nina` snippet stored at `site/snippets/<slug>.nina` can be loaded with
  `require(path)` dynamically in interpreter mode, but:
  1. **Editing the same path/revision:** registry keyed by path returns the
     old AST/program; new source is not re-read (only top-level statements
     re-execute). Changed class definitions won't take effect and could collide;
     require-once parse means app process restart (or a fresh process) is
     required to load new source.
  2. **New revision at new path** (`<slug>.<rev>.nina`) can be required and
     loaded if class names are unique (e.g., include slug+revision in class
     name); old revision classes stay in memory/program table → arena/class
     table growth; many edits leak until restart; class name length/limits
     (`SP_MAX_INTERNED_NAMES` 65536, class array growth).
  3. **Restart-on-publish** is the simple reliable model: stage files, validate
     in worker, then set publish pointer/revision and restart `stueck` process
     (systemd/supervisor; `hot_restart()`/`shutdown()` builtins only read
     SIGHUP/SIGTERM flags — server loop must check them and exit/exec itself;
     no builtin self-exec/restart).
  4. **Precompiled-at-boot registry:** build a generated NINA file listing
     top-level requires for all active `nina` snippets; start server; publish
     triggers restart. Activation/deactivation of `nina` snippets takes effect
     after restart; front-end snippets can hot-read from files per request.
  5. **Bytecode/compiled nuance:** dynamic `require` of new files in `.nbc`
     must be tested; compiling the Stück server plus active NINA snippets could
     embed static classes (no runtime require for defs) but then edits require
     recompiling binary, whereas interpreter + top-level require needs files on
     disk and restart. Recommend interpreter server in MVP (or compile with
     static snippet files? decide in coding plan); test both in Phase 0.
  6. **Multiple connection actors:** each actor has its own VM/arena but shares
     the read-only AST/program resolved by supervisor (CP-51); dynamic
     `require` inside a connection actor mutates that actor's `klasses`/
     program? `sp_eval_require` receives `prog`/`klasses` context set by
     `sp_eval_set_prog_context`; in AST mode actors share supervisor
     `prog`/AST (read-only after resolve!) — calling `require` dynamically from
     an actor after server start may mutate shared program/class table
     concurrently/without sync (single-threaded scheduler so no data race, but
     semantics/memory across actors uncertain). **Phase 0 must test dynamic
     require inside a Regal connection actor, not just standalone script.**
     Safer: load all `nina` snippets at startup in supervisor before server
     loop / restart-on-publish, not lazily per connection actor.

### 7.3 Recommendation

- **MVP:** treat `nina` snippets as boot-time loaded (explicit top-level
  requires generated or fixed list) and restart server on publish/activation
  changes; front-end snippets (`html/css/js`) hot-read per request from site
  files (no restart).
- **Phase 0 experiments:** (a) interpreter script loads `snippets/a.nina` via
  `require`, then edits same file and re-requires; record stale/duplicate
  behavior; (b) require two files with same class name; (c) dynamic require
  inside spawned actor; (d) `NINA-78 compile` and `.nbc` with top-level
  require of definition-only file vs non-static file, run from different cwd;
  (e) restart via `shutdown()`/SIGHUP prototype. Record findings and freeze
  snippet loading model in coding plan.

---

## 8. G6 — Template substitution and string helpers

### 8.1 Current capabilities

- String builtins: `length`/`size`, `split(sep)` (literal separator, empty
  fields kept, empty separator `SP_ERR_UNSUPPORTED`), `to_i`, `[]` single-byte
  string index, `html_escape` (`& < > "`), `to_upper`, `ord`, `char_by_code`,
  `+` concatenation, `==`; no `replace`, `join`, `index_of`, `substr`/
  slice-range, `trim`/`strip`, `starts_with`/`ends_with`, `find`, `utf8`
  helpers. Hash/Array have `each` spawning actors (be careful in hot render
  path: each element = actor spawn, costly and step-budgeted).
- String indexing returns a one-byte string; comparisons/loops per byte are
  possible but tree-walking interpreter costs ~4× CRuby on loops (DEVLOG
  measurements); actor step budget 100 000 per message limits large template
  jobs.

### 8.2 Impact and options

- Fixed layout slots (`{{title}}`, `{{content}}`, `{{snippets_head}}`, etc.)
  can be rendered by NINA-78 concatenation in the page renderer without a
  generic template engine: build `head + body` directly or split template on
  literal markers once and concatenate slots. Avoid a mini-language.
- Page content `[[stueck:slug]]` token substitution needs scanning/replacing;
  pure NINA can implement with `split`/loop but per-char loops risk step
  budget on large pages; options: split content on `[[stueck:` and `]]` (single
  pass with `split` pieces), or add small C string builtins.
- **Proposed string builtins (small, Phase 1/2 as needed):**
  `str_replace(s, old, new)`, `str_index_of(s, needle)` (or `find`),
  `str_join(array, sep)`, `str_trim(s)`, `str_starts_with(s, prefix)` /
  `str_ends_with(s, suffix)`; arena-only, byte-safe, tests; add to
  `builtins.c` + `resolve.c`. Not strictly blockers: decide after Phase 0
  measuring page render steps; keep minimal and avoid a template language.

---

## 9. G7 — Static/file serving and filesystem operations

### 9.1 Verified current behavior

- `read_file(path)`: whole file into arena, binary-safe, path < 4096, no size
  cap beyond arena (SP_MAX_STRING_BYTES = 16 MiB; arena default 64 MiB growing
  to 256 MiB; per-actor heap cap configurable `--actor-heap-bytes`), errors
  `SP_ERR_IO` / `SP_ERR_LIMIT`; no path canonicalisation.
- `write_file(path, data)`: `fopen(path, "wb")` truncates in place; **not
  atomic**, no fsync, no temp/rename; `append_file` `ab`; both binary-safe,
  whole String write, path < 4096.
- `path_kind(path)` → `"file"` / `"dir"` / `"none"` via stat; `list_dir(path)`
  → Array of names without `.`/`..` (order not guaranteed sorted — sort in
  NINA or add builtin if deterministic needed); `file_lock(path)` blocking
  `flock(LOCK_EX)` (creates 0600 file), `file_unlock(fd)` unlock+close.
- **Missing builtins:** `mkdir`/`mkdir -p`, `rename`, `unlink`/`rmdir`,
  `realpath`, `readlink`/`symlink`, `fsync`, `stat` size/mtime, `O_EXCL`
  create, `getcwd`/chdir; no directory creation for snapshots/sessions/jobs
  unless pre-created externally; no atomic file write helper.
- `Property` save is tmp+rename crash-safe (`src/property.c` writes
  `<path>.tmp` then `rename`), but no fsync; Property is a single-owner mutable
  object (not shareable across actors, no lock, whole file in arena).
- `Graph` persistence: WAL append (`<path>.wal`) + checkpoint rewrites snapshot
  in place (`fopen(g->path, "wb")`) and truncates WAL; not tmp+rename; Graph
  registered global up to 64, `checkpoint`/`checkpoint_all`; `.ghist` history
  exists CP-71 with commit/diff/watermark/history methods (used by Ruckblick).
- Regal/Stück static serving: no built-in static server; can serve
  `/assets/<path>` via `read_file` after strict validation, but each asset read
  loads whole file into actor arena and writes whole string; no Range/streaming,
  no cache headers automatically; reverse proxy static serving is better for
  media.

### 9.2 Recommendations

- **Serve `/assets` with reverse proxy directly from disk** (read-only site
  directory) in production, or a dedicated static route with strict slug/path
  validation; keep Regal read_file for small HTML/CSS/JS snippet/template
  files. For MVP local, simple validated `read_file` route.
- **Path security helper:** validate slugs `[a-z0-9-]{1,64}`, reject `..`,
  leading `/`, NUL, backslash; for asset paths allowlist characters and reject
  components starting with `.`; ensure resolved path under root (ideally
  `realpath` builtin or check `path_kind` + no symlinks; no symlink-follow
  control currently). Add tests for traversal/encoded traversal after G3 URL
  decode.
- **New filesystem builtins (Phase 1, small C, arena/static-no-malloc):**
  `mkdir(path)` (single or recursive flag), `remove(path)` / `rmdir`, `rename(old,
  new)`, `realpath(path)` or `path_safe_join(base, rel)`, `atomic_write_file(path,
  data)` (write `<path>.tmp.<rand>`? need uniqueness; `open` temp, write, fsync,
  rename), `fsync` optional; maybe `file_size`/`stat`. Keep `write_file`
  semantics unchanged for existing tests; new builtins added to both tables +
  docs/grammar + tests + `make check-alloc`. Security: no symlink escape if
  realpath; tests.
- Alternatively avoid mkdir for snapshots using flat revision-prefixed files in
  existing directories and a `current` pointer file written via
  `atomic_write_file`; cleanup later with `remove`. Sessions/jobs can use
  pre-created `state/` dirs (external setup) + unique flat files. Coding plan
  decides minimal builtin set.

---

## 10. G8 — Media upload / large bodies / multipart

### 10.1 Verified current gaps

- Request body limit = one `tcp_read(fd, 65536)` including headers; no body
  loop, no `Content-Length`/chunked/multipart parsing (G1).
- No multipart/form-data parser, no `base64_encode`, no file upload staging,
  no MIME sniffing builtin, no image processing/resize (not required for MVP).
- `base64_decode` exists (decodes arbitrary bytes; ignores whitespace/invalid
  chars silently per implementation? it skips invalid chars) — useful for
  JSON/base64 upload alternative.
- `write_file` binary-safe but non-atomic; `Bytes` mutable buffer exists
  (fixed length, byte read/write) but file I/O takes String; no streaming to
  disk.
- Per-byte NINA read loop for large bodies would explode actor step budget
  (100k steps) and memory (whole string in arena); C builtin/worker needed for
  any large body.

### 10.2 Options and recommendation

- **MVP (recommended): defer admin media upload.** Site assets are managed by
  filesystem/CLI/Git: put files in `site/assets/` and reference them; admin UI
  can optionally list assets and insert paths. This avoids G1-body/G8 scope for
  Phase 1–2.
- **Later Phase 4:** add raw-body upload endpoint (`PUT /admin/api/assets/<slug>`
  with `Content-Type` allowlist + max size e.g. 8 MiB, `http_read_request` or
  dedicated streaming C builtin `http_read_body_to_file(fd, path, max)` writing
  chunks without holding whole file in arena), stage under `site/assets/tmp`,
  validate magic bytes in NINA/worker, `rename` atomically, CSRF/auth, quotas,
  reverse proxy `client_max_body_size`; avoid multipart by using raw fetch body
  or base64 JSON for tiny files. Multipart parser only if form uploads/drag-drop
  UX requires it (more C work).
- Note reverse proxy can handle TLS/body-size/timeouts for large uploads; don't
  put huge upload parsing in Regal actors without C/worker.

---

## 11. G9 — Shared cache, ETag, publish/snapshots, atomicity

### 11.1 The hidden structural gap: no shared app state

- Regal spawns a fresh `StueckApp` actor **per connection**; each actor has its
  own VM, arena, ivars. A snippet list/page cache loaded into `@ivars` in one
  connection is invisible to other connections (and gone when connection
  closes); concurrent connections doing read-modify-write on files can lose
  updates (no shared mutable objects; `Property` non-copyable and single-owner
  per LIM-065; `Graph` non-copyable, supervisor-owned read-only to actors;
  static class state not available in NINA grammar).
- Therefore:
  - **Sessions/auth:** per-session files (hash token) or auth worker; no shared
    Property map in server actors (G3).
  - **Snippet/page config:** files on disk; each request reads small meta/code
    files via `read_file` (or pre-rendered cache files); reading files per
    request is simple and consistent if publish is atomic; avoid caching in
    ivars unless per-connection + invalidation by snapshot id.
  - **Site-wide mutable indexes/search:** generated files by worker/publish,
    replaced atomically; or worker service.
  - **Jobs/Studio:** files/job dir owned by worker; admin request actor only
    creates unique job file and polls result files (G10).
  - **Rate limits/login counters:** per-IP files updated under `file_lock`
    would block server; better reverse proxy limit + in-worker auth or
    approximate in-memory per connection (ineffective) — decide in coding plan.

### 11.2 Cache/ETag/response behavior

- Regal `write_response` supports arbitrary headers array, so Stück can emit
  `Cache-Control: public, max-age=...`, `ETag: "<snapshot-hash>"`,
  `Last-Modified`, `Vary`; but `reason()` lacks 304 -> status line would be
  `HTTP/1.1 304 Status` unless extended; add status reason map in Stück
  (`304 Not Modified`, `301/302`, etc.) or extend `RegalApp#reason` (keep old
  behavior compatible).
- No gzip/streaming in Regal; reverse proxy can compress/cache and serve
  `/assets`. App-level page cache: worker/publish can pre-render pages into
  `cache/pages/<revision>/<slug>.html` and Regal returns them; or Regal
  renders per request (NINA tree-walk cost; measure page latency/steps in
  Phase 0; actor 100k step budget per request includes rendering—complex pages
  may exceed it and crash actor! Pre-render/worker or split render needed).
- ETag/invalidation: derive `snapshot_id`/hash from published revision; include
  in rendered HTML/headers; cache key includes revision; `If-None-Match` check
  needs header parsing (G1) and 304 support.
- Reverse proxy cache purge on publish (via admin endpoint/worker calling proxy
  API or cache short TTL + ETag revalidation).

### 11.3 Publish/snapshots/atomicity

- Current `write_file` truncates in place; a reader during publish can see
  partial files; `Property` tmp+rename is atomic-ish but no fsync and unsuitable
  for whole site/large data; Graph checkpoint not atomic tmp+rename.
- **Design options for atomic publish:**
  1. **Snapshot dirs + pointer file:** worker writes complete snapshot files
     under `site/snapshots/<rev>/...` (unique paths, no overwrite of live
     files), then writes `site/CURRENT` (`<rev>`) atomically via new
     `atomic_write_file` (tmp+fsync+rename). Readers read `CURRENT`, then load
     snapshot paths; previous snapshot retained for rollback; old snapshots
     cleanup later. Requires mkdir for snapshots (or pre-created dirs/flat
     names) + atomic write builtin.
  2. **Flat revision-prefixed files + pointer:** `site/pages/<rev>--<slug>.meta`
     etc. in existing directories; publish = atomic pointer write; no mkdir;
     cleanup needs remove builtin; simpler MVP if writing snapshots with
     existing write_file (unique paths safe).
  3. **Directory symlink swap:** `site/current -> snapshots/<rev>`; atomic
     `rename` of new symlink over old; needs `symlink`/`rename`/`readlink`
     builtins or external worker; Regal reads through `site/current/...`.
  - Recommendation: pointer file + unique snapshot files (option 2/1 hybrid)
    with `atomic_write_file` builtin; pages/snippets readable while publish
    runs; rollback = rewrite pointer to previous rev; no need to atomically
    rename directories; add `remove` later for GC.
- Tests: publish while concurrent reads, crash simulation (tmp file left, live
  pointer intact), rollback, cache header/ETag/304, flash-safe fsync semantics
  documented (fsync file + directory if possible).

---

## 12. G10 — Jobs / async worker / queue

### 12.1 Verified constraints

- No shared state across Regal connection actors; no threads/async in NINA
  language (actors cooperative single thread; `--threads=N` scheduler pool is
  nondeterministic and not a general thread API, LIM-058; interning not
  thread-safe); `actor_fork*` PoC: forks child, serializes only nil/int/string
  over socketpair, ~0.7 ms per fork/round-trip, table 64 workers max, no
  supervision/heartbeat/backoff, inherited state/SSL reset on fork (LIM-057,
  LIM-059; `tls_sync_fork` resets connection table in child); `actor_fork_wait`/
  `check`/`kill`/`exit` exist.
- `file_lock` blocking; no `rename`/`mkdir`/atomic_write currently; `list_dir`
  exists; `path_kind`; `time_now`/`clock_ms`; `random_bytes_hex` for ids.
- `shutdown()`/`hot_restart()` only read signals if handlers installed;
  server loop must call them to notice; no daemonization/supervisor builtin.

### 12.2 Recommended job protocol (file-based, worker-agnostic)

```
state/jobs/<id>.req      # JSON (or line/property) request: kind, payload, ts, ...
state/jobs/<id>.run      # claim marker (worker writes after reading req)
state/jobs/<id>.res      # result JSON/text
state/jobs/<id>.done     # optional marker written after res complete (or use atomic rename tmp->res)
state/jobs/<id>.err      # error text/expiry/cancel
```

- Admin/server: on POST, generate id via `random_bytes_hex(8)` (or counter+
  random), write `.req` (unique new path, no overwrite race), return id; poll
  endpoint checks `.done`/`.res`/`.err` via `read_file`/`path_kind`, returns raw
  JSON string with `application/json` (no JSON parse in Regal needed for
  pass-through). Need `atomic_write_file`/`rename` for result visibility
  (write `.res.tmp` then rename); without rename, marker file written last
  after `.res` closed works if marker write atomic enough; better add rename.
- Worker: separate process (`stueck-worker`, NINA-78 W1 or W2 sidecar) polls
  `list_dir("state/jobs")` for `.req` without `.run`/`.done`; claims by
  writing `.run`? Race if multiple workers; single worker MVP simpler; for
  multiple workers use atomic rename `req -> run` (needs rename builtin) or
  `O_EXCL` lock; no shared state; worker writes results atomically; cleans
  expired jobs; restarts on crash via systemd.
- Timeouts/cancel: worker enforces provider timeout; server can write `.cancel`
  flag; worker checks between stages; kill hung worker via supervisor/lock
  timeout? (worker owns process; systemd `RuntimeMaxSec` or sidecar timeout).
- `actor_fork` alternative: server forks NINA child worker and talks nil/int/
  string; but single OS thread parent must poll/check/wait/kill, fork inherits
  all state, no security isolation; good enough for Phase 0 snippet validation
  prototype but not preferred for LLM/long jobs. Sidecar/W1 separate service
  cleaner.

---

## 13. G11 — Snippet validation, isolation, sandbox

### 13.1 Verified fatal constraints

- **No exceptions/try-catch in NINA-78:** runtime errors are fatal to the
  current eval/actor; contracts `ensure`/`require`/`invariant` are assertions,
  not handlers; no `rescue`, no pcall; `sp_actor_crash` destroys actor VM/arena
  and records first crash.
- **Actor crash propagates through `actor_drain()`:** builtin returns false and
  copies `first_crash_diag` to caller (supervisor). `RegalServer#serve` calls
  `actor_drain()` with no recovery path; a connection actor crash (e.g. NINA
  snippet raises error, malformed request parse error, out-of-memory, step
  limit) aborts the serve loop/script. One bad snippet request can take down
  the whole Stück server.
- **Per-message actor step budget = `SP_ACTOR_STEP_BUDGET` 100 000**
  (`src/config.h`, `src/actor.c`), even with `--max-steps=0`; a heavy or
  infinite-loop snippet/page render crashes actor with `SP_ERR_LIMIT`.
- **Actor pools/limits:** `SP_ACTOR_MAX` 256, mailbox cap `SP_MAILBOX_CAP`
  1024; per-actor heap cap optional `--actor-heap-bytes` (crash
  `SP_ERR_OUT_OF_MEMORY`); arenas monotone/GC phases; memory/step budget counts
  all code including snippet/page rendering.
- **No security sandbox:** NINA-78 snippets run with full builtins `read_file`,
  `write_file`, `tcp_connect`, `tls_connect`, `env`, actor/fork, etc., same OS
  user/process privileges; no seccomp/chroot/namespaces/rlimits builtins;
  `actor_fork` inherits process state (COW) and is not a sandbox (same user,
  same fds/filesystem/network); `--threads=N` is nondeterministic scheduler,
  not isolation. So `nina` snippets are **trusted admin code**, like WPCode
  PHP snippets, but even a trusted bug (or infinite loop) can kill the server
  due to the points above.
- Validation CLI (`build/NINA-78 file.nina` / `compile`) reports parse/resolve/
  runtime errors via diagnostics/exit codes; can run snippet in separate
  process with timeout/memory limits; `compile` embeds main source and links
  `libNINA-78.a` (needs `cc`, `NINA78_LIB` env); no sandbox flags built in.

### 13.2 Options for Stück

1. **MVP safest: front-end snippets only (`html`/`css`/`js`)** — no server
   code execution at all; `nina` snippets deferred until runner exists. This
   still fulfills most WPCode-like interaction (snippet CRUD, placements,
   conditions, revisions, safe mode, preview) for Stück sites; `nina` server
   snippets can be added later. Recommended default unless `nina` snippets are
   required in v1.
2. **Admin-trusted in-process `nina` snippets + restart/safe mode (WPCode PHP
   analogue):** load at boot/restart, validate in separate CLI/worker batch,
   rare admin edits only, safe mode disables all snippets, supervisor auto-
   restarts crashed server, publish triggers controlled restart; accept that a
   runtime snippet error/infinite loop can briefly take site down and crash
   other requests. Simple, no per-request IPC; acceptable for single-operator
   self-hosted.
3. **Isolated snippet runner process (recommended if `nina` snippets are
   served):** worker/child executes snippet code for a render request and
   returns HTML (or error) to Regal; parent actor stays alive on child crash/
   timeout; timeouts enforced by parent/worker supervisor; per-render IPC cost
   (file/socket/fork) measured in Phase 0; could reuse `actor_fork` for
   crash containment (not security sandbox) or separate compiled NINA worker
   process. For security against malicious admin/chat code, OS sandbox
   (container/unprivileged user/read-only FS/no network/seccomp/rlimits) is a
   separate deployment workstream; not achievable inside NINA today.
4. **Chat-generated `nina` code:** disabled by default; only front-end
   artifacts generated; if ever allowed, require explicit review + validation +
   runner/sandbox.

### 13.3 Validation pipeline (draft)

- Static validation (worker): file size cap, grammar parse (`NINA-78 --dump-ast`
  or interpreter run), resolver/builtin whitelist check (reject forbidden
  builtins for restricted snippets? no existing static import checker; could
  grep/AST inspect; admin-trusted may allow all), class naming convention
  (`Snippet_<slug>_<rev>`), required render method signature/contract; no
  network/file calls in smoke test? test fixture cwd/isolated dir, timeout
  (e.g. 2 s), memory cap via `ulimit`/container; capture diagnostics; store
  as validation result/revision metadata.
- Runtime: safe mode disables all snippets (config/env check before resolving);
  error log file records slug/revision/error; admin panel shows errors; last-
  known-good restore; auto-disable snippet after N failures (flag in `.meta`);
  supervisor restart policy; startup smoke test loads all active `nina`
  snippets or refuses to start in safe mode.
- Front-end validation: size caps, basic CSS brace balance, JS syntax smoke
  (sidecar/Node optional; otherwise save allowed with warning + browser preview),
  HTML no server-side templating injection beyond page slots, CSP preview.

---

## 14. G12 — Admin UI, preview isolation, assets

- Admin UI can be server-rendered HTML + small local JS/CSS files stored in
  repo/site (`/admin/assets/*`), served via `read_file` or reverse proxy; no
  CDN/framework needed for Phase 1. Needs G1 (forms/POST/body), G2 (JSON API
  if using fetch), G3 (login/CSRF), G7 (static serving).
- Studio chat UI: textarea + fetch POST + polling job status + diff display;
  preview iframe of draft URL. Preview isolation: admin session cookie scoped
  to `/admin`, preview served under `/preview/<token>/...` with short-lived
  random token, `frame-src`/CSP, no admin cookie in preview if possible (or
  SameSite/Path separation); preview renders draft snapshot read-only; no
  Studio-generated script shares admin origin privileges ideally (separate
  preview port/subdomain in prod). Document as design requirement.
- Code editor: textarea + local optional syntax highlighter; no build step;
  HTML escaping in diff/chat display; size limits; audit log of changes.
- Not a hard runtime gap once G1/G2/G3/G7 exist; include in coding plan UI
  scope rather than builtins.

---

## 15. Proposed increments (builtin-level sketch)

All new builtins must follow repo rules: add to `src/builtins.c` table **and**
`src/resolve.c` `is_builtin_name` whitelist; no `malloc`/`free` etc. in
`src/*.c` outside `arena.c`/`main.c` (`make check-alloc`); arena-based; update
`docs/grammar.md`; add unit tests (`tests/unit/builtins_test.c` etc.) and
golden/CLI/shell tests; keep existing Regal tests passing; no leading-zero
literals/strict NINA grammar in new `.nina` code.

| Increment | Builtin(s) / change | Where | Notes |
|---|---|---|---|
| **I1 (G1)** | `http_read_request(fd, max_head, max_body, timeout_ms)` returning Hash (method,target,path,query,version,headers Hash,body String); maybe `http_url_decode` | `builtins.c`, `resolve.c`, `docs/grammar.md` | looplet read with poll/timeout; Content-Length cap; reject chunked/multipart MVP; TLS-aware via `sp_tls_*`/pending; fragmented-read tests; strict limits; check-alloc |
| **I2 (G2)** | `json_parse(text)`, `json_stringify(value)` (+ maybe `json_pretty` later) | same | Hash/Array/scalars; limits (size/depth/entries); UTF-8/escapes; numbers int/Float; deterministic key order; tests/golden |
| **I3 (G3)** | `base64_encode(s)`, `url_decode(s)`, `url_encode(s)`; optionally `hmac_sha256_hex(key,msg)` | same | sessions/cookies mostly pure NINA + existing crypto; login rate limit/worker decision measured Phase 0 |
| **I4 (G7/G9)** | `atomic_write_file(path, data)`, `mkdir(path)`, `remove(path)`, `rename(old,new)`, `realpath(path)`/`path_safe_join`; `file_size`/stat optional | same | tmp+fsync+rename; no symlink traversal; tests/check-alloc; or minimize to atomic_write+remove for pointer snapshots |
| **I5 (G6)** | `str_replace`, `str_index_of`, `str_join`, `str_trim`, `str_starts_with`, `str_ends_with` as needed | same | only if measured render loops/steps need; avoid template language |
| **I6 (G4)** | If W1: `http_request(method, url, headers, body, timeout_ms)` or response parser `http_read_response(fd, ...)`; else W2 sidecar | same / site script | TLS-aware, timeout via poll, Content-Length/chunked, non-streaming JSON first; SSE later if needed |
| **I7 (G5/G11)** | Semantics/tests + Stück loading model; no builtin unless needed | tests/docs/lib | Phase 0 experiments: same-path edit, duplicate classes, actor require, compile/nbc, restart flags; decide restart-on-publish/boot-load/runner |
| **I8 (G10)** | File job protocol (pure NINA/worker) + atomic write/rename from I4; optionally enhance `actor_fork*`/worker supervision later | site script + worker | No need new builtin for MVP if unique files + marker; lock/claim via rename if multi-worker |

Effort rough order (indicative, one dev): I1 1–2 d, I2 1–2 d, I3 0.5–1 d,
I4 1–2 d, I5 0.5 d, I6 W1 +2–4 d / W2 1–2 d, G5/G11 spike 1 d + runner
2–4 d, G10 1–2 d; total Phase 1 builtins ~4–6 d before Stück UI.

---

## 16. Phase 0 experiments (must run before coding plan)

| # | Experiment | What to check / acceptance |
|---|---|---|
| E1 | Regal POST body split/cap | Send body split across two `send()`s or >65 536 total; confirm current failure; verify pure-NINA loop prototype reads full body and measure interpreter steps for 1/8/64 KiB vs 100k actor budget |
| E2 | Regal malformed request/actor crash | Send bad request line/headers/oversized; observe actor crash propagation through `actor_drain()` and server loop behavior; record needed fixes |
| E3 | `require` lifecycle | Interpreter: require `snippet_v1.nina`, render; edit same path, require again (stale?); require `snippet_v2.nina` same class name; unique class name; require inside connection actor; measure class/memory growth; `NINA-78 compile` + `.nbc` with top-level require defs vs top-level statements; run from different cwd |
| E4 | Actor step budget/page size | Render a realistic page in a connection actor; measure steps and arena bytes; test 100k limit crash; decide pre-render/cache/worker |
| E5 | PBKDF2 login cost | Measure `hash_password`/`verify_password` wall time on host; spamming login impact on a dummy Regal server; rate-limit/proxy/worker decision |
| E6 | Pure-NINA session/cookie/CSRF | Prototype login/session cookie using `hash_password`, `verify_password`, `random_bytes_hex`, `token_compare`, `time_now`, file store; verify no lost updates across two connections; measure steps/bytes |
| E7 | JSON/Hash mapping | Prototype small pure-NINA JSON tokenizer vs sketch C builtin limits; decide number mapping (int/float), error codes, max sizes |
| E8 | Studio mock worker | File job dir + mock provider script/worker; Regal admin POST/poll pass-through raw JSON; measure latency and crash isolation; decide W1 vs W2 |
| E9 | `nina` runner containment | Fork/separate NINA process executes snippet with timeout/error; parent survives crash/step limit; measure IPC latency; decide front-end-only vs runner vs trusted-in-process |
| E10 | Atomic publish/cache | Pointer file + `write_file` vs prototype atomic_write/rename; concurrent read/publish test; ETag/304 response with Regal headers/reason map; reverse proxy cache purge test |

---

## 17. Decisions requested for the gaps work

1. **Priority:** confirm Phase 0 spike order (E1/E2 request + E3/E4 snippet
   loading/crash first), and whether G1/G2 C builtins are approved as the first
   code increments on branch `Stück` (or stay docs-only until coding plan).
2. **JSON semantics:** objects→Hash (String keys), integers→Integer,
   fractional/exponent→Float vs Decimal; duplicate-key policy; size/depth caps.
3. **Request parser:** add C `http_read_request` builtin (recommended) vs
   pure-NINA looping `StueckApp` (no C change); response status map pure NINA.
4. **Sessions/auth:** single admin env credential + per-token session files +
   CSRF recommended; is multi-user needed later? Is login KDF allowed in server
   actor with rate limits, or must it run in worker?
5. **`nina` snippets:** front-end-only MVP (recommended) vs admin-trusted
   in-process with restart/safe mode vs isolated runner process from day one;
   sandbox/container later?
6. **Studio worker:** W1 NINA-78 worker vs W2 small sidecar; non-streaming JSON
   OK for MVP? Which provider/API/key handling? Is Base44-style optional
   bridge ever wanted?
7. **Filesystem builtins:** minimal set (atomic_write_file + remove) vs full
   mkdir/rename/realpath/fsync; pointer-file snapshot design approval.
8. **Media:** defer uploads (assets via CLI/git) vs raw-body PUT vs multipart.
9. **Docs cleanup:** may we correct stale "no Hash/no require" statements in
   `docs/regal_spec.md` / `docs/grammar.md` as part of the coding plan, while
   preserving legacy Regal behavior/tests?
10. **Cache:** reverse proxy cache + Regal ETag/304/pointer snapshots acceptable
    (vs app-level file cache)?

---

## 18. Non-claims

No code, builtin, test, UI or worker was added by this gap discovery. It is a
source-verified analysis of current NINA-78/Regal capabilities and missing
pieces for Stück, with proposed increments, experiments and decisions. The
existing NeXS31/RV32 work and gates are untouched on this branch.
