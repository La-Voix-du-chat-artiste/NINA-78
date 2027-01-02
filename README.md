# NINA-78: Ruby, with twists…

<p align="center">
  <a href="assets/stuck/admin-studio.png"><img src="assets/stuck/public-home.png" alt="Stück — a WordPress replacement running on NINA-78/REGAL: live home page with snippets" width="860"></a>
</p>

> **Stück** turns NINA-78/Regal into a self-contained **WordPress
> replacement**: pages, templates, assets, WPCode-style snippets, safe mode,
> immutable snapshots with rollback, a local admin, and **Stück Studio** — a
> Base44-style chat that turns prompts into validated site patches, previews
> and atomic publishes. No PHP, no plugins, no MySQL, no external services.
> **Start here:** [Stück — a WordPress replacement](#stück--a-wordpress-replacement)
> · [`docs/stuck.md`](docs/stuck.md) · [`docs/stuck_worker_contracts.md`](docs/stuck_worker_contracts.md).

<p align="center">
  <img src="assets/NeXS31.png" alt="NeXS31 — NeXT on ESP32-S31, built in NINA-78" width="642">
</p>

> **NeXS31** — a NeXTSTEP-flavoured Mach-shaped window server, typed display
> lists and RV32/S31 target profile, built in NINA-78. See
> [`docs/nexs31.md`](docs/nexs31.md), [`docs/rv32_target.md`](docs/rv32_target.md)
> and the combined plan archive
> [`plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md`](plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md).

## Stück — a WordPress replacement

**Stück** is the WordPress-shaped application built on NINA-78/Regal: one
small self-contained runtime and one site data root replace a WordPress +
WPCode + Base44-style front-end stack. WordPress, WPCode and Base44 are
reference models only — Stück has no PHP runtime, no WordPress tables or
plugins, and no external SaaS dependency.

<p align="center">
  <img src="assets/stuck/admin-dashboard.png" alt="Stück Admin dashboard: pages, snippets list, editor and safe mode" width="49%">
  <img src="assets/stuck/admin-snippets.png" alt="Stück Snippets section: WPCode-style snippets with placements, priority and revision controls" width="49%">
</p>
<p align="center"><sub><b>Admin dashboard + Snippets (WPCode-style)</b> — pages list, snippets CRUD/editor, placements/conditions/priority, revisions, import/export, error log, safe mode toggle; local CSP-safe JS, no CDN.</sub></p>

<p align="center">
  <img src="assets/stuck/public-home.png" alt="Stück public home page rendered from a snapshot with live CSS/HTML snippets and shortcode" width="49%">
  <img src="assets/stuck/public-hello.png" alt="Hello page published atomically from Stück Studio" width="49%">
</p>
<p align="center"><sub><b>Public site</b> — snapshot pages + templates, SEO/canonical/OpenGraph, ETag/304, assets; the hello page (right) was edited by Studio, previewed and published as a new revision.</sub></p>

<p align="center">
  <a href="assets/stuck/admin-studio.png"><img src="assets/stuck/admin-studio.png" alt="Stück Studio chat, proposed patch, workspace draft, preview iframe and publish/rollback" width="440"></a>
</p>
<p align="center"><sub><b>Stück Studio</b> — prompt → job → worker → proposed patch → workspace draft → hashed preview → atomic publish/rollback, with quota and usage tracking.</sub></p>

| Piece | What Stück does |
|---|---|
| **Pages, templates, SEO** | Slug pages and templates from immutable snapshots (`CURRENT` pointer + manifest hashes); `canonical`, OpenGraph, `sitemap.xml`, `robots.txt`, `ETag`/304, 404 layout, escaped dynamic values, `realpath`-checked `/assets/<path>` with MIME types. |
| **WPCode-style snippets** | `html` / `css` / `js` snippets with placements (`head`, `body_start`, `body_end`, `content_before`, `content_after`, `shortcode`), priority ordering, conditions (`path_equals`, `path_prefix`, `path_glob`, `page_slug`, `auth`, `query_has`), revisions/diff/restore, import/export JSON, preview, error log, live edits without republish, and **safe mode** (one switch disables all snippets). `nina` snippets are rejected (M3.4 gate non-claim). |
| **Admin** | Local `/admin` dashboard + `/admin/studio`; single admin login with PBKDF2, `HttpOnly`/`SameSite=Lax`/`Path=/admin` session cookie (optional `Secure`), CSRF token + Origin check, per-IP login rate limit, hashed session/rate/preview files on disk, CSP headers, no `innerHTML`. |
| **Stück Studio** | Chat prompt (bounded conversation history) → file-based job queue → worker → JSON patch proposal (`create`/`update`/`delete` on allowlisted pages/templates/snippets) → workspace draft → 256-bit hashed preview token in a sandboxed iframe → atomic snapshot publish and rollback. Validation rejects path traversal, `state/`, `config.json`, `snippets/*.nina`, oversize patches and quota abuse. |
| **Worker + contracts** | Separate `stück-worker` process: atomic `rename(.req → .run)` claim, `claimed_at` stale recovery, `.res`-without-`.done` promotion, `.done`-without-`.res` → `missing_res`, timeout/cancel, no streaming/SSE, no leases beyond rename/stale, no provider retries. Supervisor template uses `Restart=always` + `--contracts=all`. Eiffel/DbC contracts cover Stück classes and are audited by `tests/run_stuck_contracts.sh`. |
| **Provider modes** | Deterministic mock fixtures for tests (no network); non-streaming OpenAI-compatible `POST` via `http_request` for production. Real `https://` calls require the TLS build (`make NINA78_TLS=1 BUILD=build/tls all`). API keys never enter `.req`/`.res`/`.err`/logs or poll responses. |
| **Hardening** | M5 security gate covers traversal/URL-encoding/symlink escape, oversized/malformed HTTP and JSON, chunked/Expect handling, session fixation/expiry, brute-force rate limits, XSS escaping/CSP, CSRF/Origin, safe mode, secret leakage, compiled `--contracts=all` containment, and actor step-budget regressions (large CSS validation, browser keep-alive). |
| **Housekeeping** | M6 retention CLI/API/timer: snapshot keep-N + `CURRENT`/history, snippet revision keep-N + live, expired sessions/rate/previews, finished job artifact retention (queued/running kept), idempotent summary + audit; `POST /admin/api/housekeeping`, `stuck/housekeeping.nina`, `stueck-housekeeping.timer`. |
| **Deploy** | Templates in `stuck/deploy/`: `Caddyfile` (TLS reverse proxy, static assets, admin allowlist), `stueck.service`, `stueck-worker.service`, `stueck-housekeeping.service`/`.timer`, env examples, `backup.sh`/`restore.sh`, logrotate. See [`docs/stuck.md`](docs/stuck.md) §5bis. |

### Stück quick start

```sh
make -j4
mkdir -p tmp/stuck_demo && cp -R tests/stuck/site tmp/stuck_demo/site
HASH=$(cat tests/stuck/admin.hash.example)
STUECK_DATA=tmp/stuck_demo/site STUECK_PORT=18081 STUECK_ADMIN_USER=admin STUECK_ADMIN_PASSWORD_HASH="$HASH" ./build/NINA-78 stuck/server.nina
# public: http://127.0.0.1:18081/   admin: http://127.0.0.1:18081/admin/login
# fixture login: admin / stuck-test-pass (test only — generate a real PBKDF2 hash)

# second terminal: deterministic Studio worker (mock provider, no network)
STUECK_DATA=tmp/stuck_demo/site STUECK_AI_MOCK_FILE=tests/stuck/mock_provider/patch_hello.json STUECK_WORKER_POLL_MS=50 ./build/NINA-78 stuck/worker.nina
```

Compiled production binaries must be launched with contracts enabled (D13):
`./build/NINA-78 compile stuck/server.nina -o stueck && ./stueck --contracts=all`
(and the same for `stuck/worker.nina`). The tests use loopback ports and
scratch directories; `make test-stuck` runs the full Stück gate set:

```sh
make test-stuck                         # contracts, core, snippets, studio, security, housekeeping
make test-stuck-tls                     # compiled worker over local HTTPS mock provider (TLS build)
sh tests/run_stuck_security.sh          # standalone M5 security gate
make NINA78_TLS=1 BUILD=build/tls all   # TLS worker/provider build
```

**Documentation:** [`docs/stuck.md`](docs/stuck.md) (runtime, admin API,
deployment, limits/non-claims) · [`docs/stuck_contracts.md`](docs/stuck_contracts.md)
(D13 Eiffel contract policy/coverage) ·
[`docs/stuck_worker_contracts.md`](docs/stuck_worker_contracts.md) (worker
contract spec) · [`STUCK_DISCOVERY.md`](STUCK_DISCOVERY.md) /
[`STUCK_GAPS_DISCOVERY.md`](STUCK_GAPS_DISCOVERY.md) /
[`STUCK_WORKER_MVP_DISCOVERY.md`](STUCK_WORKER_MVP_DISCOVERY.md) ·
[`plans/STUCK_CODING_PLAN.md`](plans/STUCK_CODING_PLAN.md) (M0–M5) ·
[`plans/STUCK_M6_HOUSEKEEPING_CODING_PLAN.md`](plans/STUCK_M6_HOUSEKEEPING_CODING_PLAN.md) (M6 housekeeping, DbC contract table).

**Scope and non-claims:** WordPress/WPCode/Base44 are reference models only;
there is no PHP/WP plugin runner, no WordPress database or importer, no media
upload, no comments/public accounts, no multi-tenant mode, no `nina` snippet
execution (gate M3.4), and snapshot rollback restores pages/templates only
(snippet edits are reverted via snippet revisions). Migration is manual:
copy pages/templates/assets and recreate snippets as `html`/`css`/`js`.
License: MIT + NO CLAUDE (MITNC-1.0, see [`LICENSE`](LICENSE)).

## Actors over threads · Contracts over tests · Simplicity over Complexity

> **Every TCP connection is an actor, every method carries a contract,
> and your `.rb` ships as a sub-kilobyte bytecode file — with a built-in
> web framework that out-serves puma on real pages.**

NINA-78 is a tree-walking interpreter **and** a stack-bytecode compiler
for a small, strict subset of Ruby — designed like a mainframe: GCOS 8
mailbox actors instead of threads, Eiffel's Design by Contract in every
method, and a simplified Ruby-like keyword set learnable in 20 minutes.

> In memory of **_why (why the lucky stiff, 1981–2009)**, whose Camping
> showed that a whole web framework can fit in a single small file —
> the spirit REGAL carries forward in NINA-78.

## Why NINA-78?

| Strength | What it means for you |
|---|---|
| **Batteries-included WordPress replacement** | **Stück** ships on REGAL: pages/templates/SEO, WPCode-style snippets + safe mode, snapshots/rollback, local admin, Studio chat patch workspace and contract-audited worker — self-contained, no PHP/MySQL/plugins. |
| **Actor-first concurrency** | `actor_spawn` / `actor_send` / `actor_receive` — isolated actors with private mailboxes, deep-copied messages, deterministic cooperative scheduler. No shared memory, no data races, ever. |
| **Design by Contract, native** | `require` / `ensure` / `invariant` / `old(...)` / `result` are executed, not comments. A failed precondition never runs the body. |
| **Exact decimal arithmetic (COBOL-style)** | Fixed-point int64 at scale 10⁹ — `0.1 + 0.2` is exactly `0.3`, no binary float error. Money-safe by construction. |
| **Memory safety by construction** | Monotone arena (zero free, zero use-after-free), checked int64 arithmetic, explicit limits everywhere. `check-alloc` proves allocation happens only in `arena.c`. |
| **Real bytecode compiler** | `NINA-78 compile --bytecode app.rb -o app.nbc` → `NINA-78 run app.nbc`. 100k loop: **5 ms**, 100k actors: **80 ms / 26 MiB**, artifact **< 1 KB**. |
| **A web framework that holds its own** | REGAL (Rack-like, `call(env) -> [status, headers, body]`), one actor per connection, keep-alive: **8 348 req/s vs puma's 4 948** on a 100 KB page (ab -c 10, -n 300, 0 failed). |
| **Zero dependencies** | `cc` + `make` + `ar`. No gems, no runtime, no external libs. ASan/UBSan/LSan clean, libFuzzer harnesses included. |

## 60-second quickstart

```sh
make                # build/NINA-78
./build/NINA-78 examples/actor_demo.rb        # pizza+sauce+baked, via actors
sh tests/run_regal.sh                          # web server on :8080, curl it
sh tests/run_stuck_core.sh                     # Stück WordPress replacement gate
make test-stuck                                # all Stück gates (contracts/core/snippets/studio/security/housekeeping)
./build/NINA-78 compile --bytecode examples/regal_app.rb -o /tmp/app.nbc
./build/NINA-78 run /tmp/app.nbc               # same app, sub-KB bytecode
```

```ruby
class Account
  invariant balance_not_negative: @balance >= 0
  def withdraw(amount)
    require sufficient_funds: amount > 0 && amount <= @balance
    @balance = @balance - amount
    ensure still_not_negative: @balance >= 0
  end
end
```

## Design rationale (in one breath)

Threads and shared memory are where bugs live, so NINA-78 takes the
mainframe route instead: **GCOS 8-style mailboxes** (each actor owns a
private queue, messages are deep-copied between arenas — nothing is
shared), hardware-ring discipline in software (arena + checked
arithmetic + hard limits), and **Eiffel SCOOP** expressed as
`actor_spawn("Class", "method")`. The web layer (REGAL) maps Rack's
`call(env)` contract onto actors: one actor per TCP connection. The
compiler emits a flat stack bytecode interpreted by a small dedicated
VM — the same IR is the on-ramp to a future native (LLVM / RISC-V)
backend (`docs/bytecode.md`).

## What it feels like

Actors instead of threads, contracts instead of tests, simplicity instead
of complexity — the whole language is built so that whole classes of bugs
cannot exist: no shared mutable memory between actors (messages are
deep-copied between private arenas), no signed-overflow UB (every
arithmetic op is checked before it runs), no use-after-free (one
monotone arena owns all memory, proven by `make check-alloc`), and a
failed `require` never executes the method body. On top of that: a
Rack-like web framework (REGAL) where **one actor handles one TCP
connection**, keep-alive included, and a bytecode compiler that ships a
`.rb` as a ~1 KB `.nbc`.

Highlights: COBOL-style fixed-point decimals (`0.1 + 0.2 == 0.3`
exactly), Hash maps and graphs, `Array#each { |x| ... }` spawning one
actor per element, real TCP builtins, fork-per-actor processes with
supervision and hot restart, and an opt-in IO reactor
(`--io=reactor`) that turns blocking socket calls into cooperative
yields. Honest caveats are documented, not hidden: `docs/limitations.md`.

## Documentation map

- `docs/grammar.md` — the frozen grammar, diagnostics, exit codes.
- `docs/ai-first.md` — note to AI coders: why the language is small on purpose.
- `docs/contracts-for-llm.md` — field report: contracts as an aid (resolve-time purity checks) vs a chore (fluid designs), with a recipe.
- `docs/actors-for-llm.md` — note to AI coders: when a feature is better as an Actor (with measured figures).
- `docs/contracts.md` — Design-by-Contract semantics.
- `docs/limitations.md` / `docs/issues.md` — deliberate divergences from Ruby, known limits, fixed bugs.
- `docs/bytecode.md` / `docs/regal_spec.md` — the bytecode VM and the web framework.
- `DISCOVERY.md` — architecture and design decisions; `DEVLOG.md` — the full CP-00 → CP-56 build log.
- `docs/enhancement.md` — roadmap (GC for long-lived actors, native codegen, …).
- `docs/nexs31.md` — NeXS31 v0.20: typed display lists + window server + SVG→`.nxv` vector asset cache + Mach-shaped multi-client client/server transport (in-process or POSIX shared-memory host backend via `NINA78_MACH_SHM`) in NINA-78 on GFX/SDL, plus the RV32 target profile link (`examples/nexs31_desktop.nina`, `examples/nexs31_transport.nina`, `examples/nexs31_mach_ipc.nina`).
- `docs/rv32_target.md` — RV32 bare-metal target profile: hand-written RV32IMA fill/blit/copy/pack/polygon kernels, `src/mach.c` on RV32, NINA `.nbc` VM with classes/arrays/strings/Bytes/embedded assets/Mach/headless GFX (RGBA8888 and RGB565 present through `Rv32Surface` + `rv32_fill_rect`/`rv32_fill_rgb565`/`rv32_blit_rgba`/`rv32_copy_rgb565`) and native surface builtins (`surface_fill_*`/`surface_rect_rgba`/`surface_blit_*`/`surface_raster_poly`/`surface_text_rgba`/`surface_text_rgb565`/`surface_text_cells_rgba`/`surface_text_cells_rgb565`, `src/surface.c` host fallback) running the real NeXS31 transport probe, compositing present samples and the bounded desktop render (295,341 VM steps, per-window backing stores, 8 host-identical frame hashes) under QEMU `virt` (`target/rv32/`, `tests/run_rv32.sh`).
- `docs/nexs31_agent_notes.md` — handoff notes for future agents (file map, build/gate commands, pitfalls, next steps).
- `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` — combined archive of the NeXS31 discovery (v1.1) and coding plan (v1).
- `STUCK_DISCOVERY.md` — first discovery for **Stück** (branch `Stück`): a WordPress replacement built on Regal/NINA-78, with WPCode-like snippet management (`html`/`css`/`js`/`nina` snippets, placements, conditions, revisions, safe mode) and a Base44-like chat (Stück Studio) for building the front end; WordPress and Base44 are reference models, not dependencies — layer constraints, gaps, security, phases, open questions.
- `STUCK_GAPS_DISCOVERY.md` — dedicated gap discovery for Stück: verified NINA-78/Regal constraints (request parser/65 536-byte read, JSON, sessions/cookies/CSRF, HTTP/TLS/LLM client, `require` reload, snippet isolation/step budget/crash propagation, media upload, snapshots/cache/atomic publish, jobs), capability corrections (Hash CP-49, `require` CP-74, optional TLS CP-82), proposed builtins I1–I8 and Phase 0 experiments E1–E10.
- `plans/STUCK_CODING_PLAN.md` — Stück coding plan v2: locked decisions D1–D13 (incl. Eiffel/DbC contracts), milestones M0 (Phase 0 spikes incl. S0.7 contract spike) → M1 runtime builtins (request reader, JSON, helpers, filesystem, HTTP client) → M2 Stück Core → M3 Stück Snippets → M4 Stück Studio → M5 hardening/docs (implemented on branch `Stück`; see docs/stuck.md), traceability matrix and gates.
- `plans/STUCK_CODING_PLAN_REVIEW.md` — review of coding plan v1 (findings R1–R15) + Eiffel contract plan: contract purity/truthiness rules, actor crash constraints, per-class coverage targets, compiled `--contracts=all` launch policy, contract tests and gates.
- `docs/stuck_phase0_findings.md` — Phase 0 (M0) spike findings: `require` lifecycle (top-level only, compiled binaries read required files at runtime), contract failures in actors/compiled binaries (`--contracts=off` default → `--contracts=all`), PBKDF2 login cost (~1 s), decision sign-off for D3/D4/D8/D9/D13.
- `docs/stuck_contracts.md` — Stück D13 Eiffel/DbC policy + per-class coverage table (updated at M4 Studio/Worker and M5 hardening): contract purity/truthiness, untrusted-input rule, `render(ctx)` snippet convention, compiled `--contracts=all` launch rule, contract tests (`tests/run_stuck_contracts.sh`, `tests/run_stuck_snippets.sh`, `tests/run_stuck_studio.sh`).
- `docs/stuck.md` — Stück runtime/admin/operations guide (M2 Core + M3 Snippets + M4 Studio + M5 Hardening): quick start, env vars, routes, page/SEO rendering, snippets, Studio jobs/worker/provider/patch workspace/preview/publish/rollback, deployment (Caddy/unit templates, TLS build, backup/restore, log rotation), admin JSON API, file/snapshot layout, manual `curl` smoke, tests/gates, limits and non-claims (`nina` snippets gate non-claim, no PHP/WP importer, migration notes).
- `STUCK_WORKER_MVP_DISCOVERY.md`, `plans/STUCK_WORKER_MVP_CODING_PLAN.md`, `docs/stuck_worker_contracts.md` — Studio worker MVP discovery, coding plan, and Eiffel/DbC contract specification (no streaming/SSE, no queue leases beyond atomic rename + stale recovery, supervisor `Restart=always`, TLS build required for real HTTPS provider calls, mock fixture tests); deploy templates `stuck/deploy/stueck-worker.service` + `stueck-worker.env.example`.
- `stuck/` — Stück runtime (`server.nina`, `worker.nina`, `housekeeping.nina`, `lib/stueck_{util,request,store,snippets,pages,studio,worker,auth,admin,app,housekeeping}.nina`, admin/studio CSS/JS), deploy templates (`stuck/deploy/Caddyfile`, `stueck.service`, `stueck-worker.service`, `stueck-housekeeping.service`/`.timer`, env examples, backup/restore, logrotate), plus `tests/run_stuck_core.sh`, `tests/run_stuck_snippets.sh`, `tests/run_stuck_studio.sh`, `tests/run_stuck_contracts.sh`, `tests/run_stuck_security.sh` (M5), `tests/run_stuck_tls.sh` (M5 TLS provider gate), `tests/run_stuck_housekeeping.sh` (M6), `make test-stuck` / `make test-stuck-tls`, fixtures/mock provider/goldens `tests/stuck/`.
- `assets/stuck/*.png` — Stück screenshots used in this README (public home/hello, admin dashboard/snippets, Studio workspace); `assets/NeXS31.png` — NeXS31 banner.

## Build

```sh
make            # build/NINA-78 + build/libNINA-78.a
make NINA78_TLS=1 BUILD=build/tls all  # TLS optionnel (OpenSSL systeme) : STARTTLS + tls_* + http_request HTTPS
make test               # unit + safety + CLI tests
make test-asan          # same under ASan/UBSan/LSan
make test-stuck         # Stück gates (contracts/core/snippets/studio/security/housekeeping; loopback ports)
make check-alloc        # prove allocation happens only in arena.c/main.c
make fuzz               # libFuzzer harnesses for lexer/parser/eval
make clean
```

Requirements: `cc` (Clang or GCC), `make`, `ar`. Zero external dependencies
(optional: OpenSSL headers/libs for `NINA78_TLS=1`, Caddy + systemd on the
deployment host for the Stück templates in `stuck/deploy/`).

Optional host windows: the AppKit backend (`make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos ...`)
or the **SDL3 backend** (`make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 build-sdl/NINA-78 build-sdl/native_gfx_sdl`, then `sh tests/run_graphics_sdl.sh`). SDL3 is a host-only optional dependency (`brew install sdl3`; override `SDL3_PREFIX` if needed — see `docs/sdl_contracts.md`); the default build stays headless and dependency-free. The NeXS31 desktop demo (`examples/nexs31_desktop.nina`), its gate (`sh tests/run_nexs31.sh`) and the headless Mach transport probe (`examples/nexs31_transport.nina`, `sh tests/run_nexs31_transport.sh`) run on the same SDL build; see `docs/nexs31.md`.

## The language at a glance

A strict Ruby subset — everything below is enforced, not documented away:

- **Values**: `nil`, booleans, int64, exact fixed-point decimals (COBOL
  style), IEEE 754 floats (`2.5f`, `1e3`), strings, arrays, hashes,
  native graphs, objects, classes. Ruby truthiness (`nil`/`false` only).
  Numbers share a virtual `Number` interface: `.to_i` / `.to_f` / `.to_s`.
- **Contracts (Eiffel-style, executed)**: `require` / `ensure` /
  `invariant` / `old(...)` / `result` — a failed precondition never runs
  the body; invariants are checked at dynamic boundaries.
- **Actors**: `actor_spawn("Class", "method")`, `actor_send`,
  `actor_receive` — private mailbox per actor, deep-copied messages,
  deterministic cooperative scheduler, crash isolation with supervisor
  notification. Plus fork-per-actor processes (`actor_fork*`) with
  supervision and hot restart, and `--threads=N` worker pool.
- **Blocks**: `{|i| ...}` are first-class values; `Array#each { |x| ... }`
  spawns one actor per element.
- **Network**: `tcp_listen/accept/connect/read/write/close`, `tcp_poll`,
  keep-alive HTTP/1.1 in REGAL, `--io=reactor` for non-blocking IO.
- **Safety rails**: checked int64 arithmetic (no signed-overflow UB),
  hard limits on strings/arrays/nodes/tokens/steps, arena-only
  allocation, `--heap-bytes` / `--actor-heap-bytes` budgets, exit codes
  per error class (`docs/grammar.md` §6).

```sh
build/NINA-78 [--bytecode] [--contracts=all|off] [--heap-bytes=N]
              [--actor-heap-bytes=N] [--io=blocking|reactor] [--threads=N]
              [--max-steps=N] [--max-call-depth=N] [--dump-ast] app.rb
build/NINA-78 compile [--bytecode] app.rb -o out   # standalone binary / .nbc
```

## Benchmarks (macOS arm64, `clock_ms()` + peak RSS, 100k iterations)

| Runtime | `while` 100k | 100k actors (`each`) | Peak RSS | Artifact |
|---|---:|---:|---:|---:|
| NINA-78 AST | 10 ms | 65 ms | 19.8 MB | — |
| NINA-78 `--bytecode` | 5 ms | 65 ms | 19.3 MB | — |
| NINA-78 `--io=reactor` | 8 ms | 74 ms | 28.9 MB | — |
| NINA-78 `--threads=8` | 8 ms | 318 ms (mutex-bound on tiny messages) | 29.1 MB | — |
| NINA-78 `compile` (C) | 7 ms | 69 ms | 28.9 MB | 184 KB |
| NINA-78 `run .nbc` | 5 ms | 80 ms | 26.2 MB | **< 1 KB** |
| NINA-78 `--native-arm64` (CP-68) | ~4 ms | fallback VM | — | JIT in-memory |
| CRuby 4.0.10 | 3.4 ms | 4.1 ms (inline `each`) | 19.7 MB | — |
| CRuby 4.0.10 `--yjit` | 3.5 ms | 2.8 ms | 20.1 MB | — |

One actor per element costs ~0.7 µs and ~290 B marginal (shared
read-only AST + literals) — the measured price of actor isolation.

**Native arm64 JIT (CP-68, `--native-arm64`)**: the bytecode is
translated to real Apple Silicon machine code at load (mmap `MAP_JIT`),
with the operand-stack top and `sp` in registers and locals 0–7 in
callee-saved registers — jumps are pure branches, no memory traffic on
back-edges. 5M-iteration `while` wall: **native 331–333 ms vs bytecode
340 ms** (100k in-process: both ~4 ms; CRuby 3.4 ms). Opcodes outside
the hot subset (send, actors, I/O…) fall back to the bytecode VM, so
`--native-arm64` is always correct — golden suite 30/30 via
`tests/run_golden_native.sh`. RISC-V rv64gc is the same design with a
different encoder (DISCOVERY §37) once a riscv toolchain is available.

**Actors and GC.** Every actor owns a private arena and a private
mailbox; messages are deep-copied between arenas, so no mutable pointer
is ever shared (no data races by construction). Memory is reclaimed per
actor, never globally: scalar messages are transferred without copy
(one-shot), container messages live in a per-actor *young* arena
recycled at each scheduler turn, and each actor's main arena is
reclaimed by a conservative local mark-sweep (`--actor-gc-bytes=N`,
metrics `actor_gc_cycles` / `actor_gc_freed_bytes`) — so a long-lived
actor's RSS stays bounded instead of growing forever. The supervisor's
read-only arena (shared AST + literals) is never collected.

**HTTP vs puma (ab, :8080, 0 failed requests)**: REGAL compiled serves a
100 KB page + 16×500 KB images as one set in **216–240 ms vs puma's
247–269 ms**; in req/s at `-c 10`: **6 259 (-n 50) / 8 348 (-n 300)** vs
puma's 3 895 / 4 948. Scripts: `tests/run_www_bench.sh`,
`tests/run_reqsec_bench.sh`.

**Property vs CRuby PStore (one transaction, peak RSS via
`/usr/bin/time -l`)**: 250k insert → 60k update → 40k delete → 100k
insert → 100×1k point updates, final size 310 000 on both — NINA-78
Property **276 ms / 213 MB / 5.1 MB file** vs CRuby 4.0.10 PStore
**360 ms / 114 MB / 5.6 MB**. Per phase (ms): insert 250k **121** vs
137, update 60k 33 vs **19**, delete 40k 22 vs **16**, insert 100k
**55** vs 74, 100×1k updates 32 vs **32**. Hash inserts are O(1)
amortized thanks to dynamic rehashing (buckets double at load factor 4);
the commit is MasgPack encode+write (~22 ms for 310k entries) vs
Marshal dump (~86–228 ms).

**Phase 5 with disk forced (read → change → write → re-read each
round, 100k-key store)**: MasgPack round-trip **14.9 ms/round** vs
Marshal **54.8 ms/round** (10 rounds: 149 ms vs 548 ms; 100 rounds via
`Property.update` actors: **1 391 ms, RSS flat 86 MB** vs CRuby
5 619 ms) — the serialization format, not the in-memory hash, is what
separates the two.

**Levenshtein « hard » (CP-77, `examples/levenshtein.nina`, 200×45
pairs, total=50200)** — full recap (macOS arm64, wall clock + peak RSS,
`tests/run_levenshtein_bench.sh`):

<table>
<tr><th>implementation</th><th>while</th><th>actors (9000)</th><th>peak RSS</th></tr>
<tr><td>Rust (rustc -O)</td><td>0–2 ms</td><td>—</td><td>1,9 Mo</td></tr>
<tr><td>Spinel (matz, AOT C)</td><td>3 ms</td><td>—</td><td>2,6 Mo</td></tr>
<tr><td bgcolor="#ffd700"><b>NINA-78 compile --aot=hot (CP-79)</b></td><td bgcolor="#ffd700"><b>7–8 ms</b></td><td bgcolor="#ffd700">21 ms</td><td bgcolor="#ffd700">—</td></tr>
<tr><td>CRuby 4.0.10</td><td>53 ms</td><td>— (inline each)</td><td>31,7 Mo</td></tr>
<tr><td>NINA-78 --bytecode</td><td>78 ms</td><td>90 ms</td><td>47,4 Mo</td></tr>
<tr><td>NINA-78 --bytecode --infer (CP-80)</td><td>78 ms</td><td>—</td><td>—</td></tr>
<tr><td>NINA-78 compile (C)</td><td>145 ms</td><td>155 ms</td><td>47,1 Mo</td></tr>
<tr><td>NINA-78 AST</td><td>150 ms</td><td>159 ms</td><td>50,5 Mo</td></tr>
<tr><td>NINA-78 compile --llvm (CP-81)</td><td>150 ms</td><td>154 ms</td><td>—</td></tr>
</table>

CP-77 detail: `--bytecode` **79 ms** (was 104 ms before CP-77:
`String#[]` inline in the VM + `Array#swap_with` O(1) buffer swap);
actor-per-pair version 86 ms.

**Vector (CP-78, `examples/vector_bench.nina`)**: a first-class contiguous
`double` buffer in the arena (8 B/element, half an Array of Float) whose
builtins (`dot`, `add`, `scale`, `sum`…) are auto-vectorized by the C
compiler — **1M-element dot product in 1 ms** vs 69–110 ms for a `while`
loop over an Array in NINA-78, vs 62 ms in CRuby 4.0.10. Serializable via
MasgPack, persistable via Property.

**AOT hot methods (CP-79, `compile --aot=hot`)**: eligible methods
(dense `while` loops) are emitted as native C functions called through a
`SpValue` bridge, everything else stays interpreted — Levenshtein
bench: **7–8 ms** vs 78 ms bytecode, 53 ms CRuby, 3 ms Spinel, 0–2 ms Rust.

**Type inference + specialized opcodes (CP-80, `--infer`)**: per-slot type
inference in the resolver feeds specialized `OP_*_I64/F64` opcodes in the
bytecode VM (runtime tag check + generic fallback, identical semantics).
Measured gain is marginal on loops (dispatch dominates, not tag checks) —
kept as infrastructure for future backends.

**LLVM backend (CP-81, `compile --llvm`, optional build
`make NINA78_LLVM=1`)**: eligible bytecode methods are translated to LLVM
IR and compiled with `clang -O3 -mcpu=native` (auto-vectorization included),
with per-method fallback to the VM. Levenshtein: 150 ms — correct, but
below bytecode (78 ms) on this DP loop because `length`/`push` stay
runtime calls; AOT C remains the perf path.

## Web: REGAL (Rack-like, MVC à la Camping)

```ruby
class HelloApp < RegalApp
  def call(env)
    [200, [["Content-Type", "text/plain"]], ["hello\n"]]
  end
end
```

MVC version (CP-58): `route("GET", "/posts", "posts")` + `dispatch(env)`
in `call`, `view_*` methods returning Strings, `String#html_escape`,
models as classes with `invariant`:

```ruby
class MvcApp < RegalApp
  def call(env)
    self.ensure_routes            # route("GET", "/", "index"), ...
    action = self.dispatch(env)   # -> "index" | "posts" | nil
    if action == "index"
      return [200, [["Content-Type", "text/html"]], [self.view_index]]
    end
    return [404, [["Content-Type", "text/html"]], [self.view_404(env)]]
  end
end
```

One actor per TCP connection, keep-alive HTTP/1.1, static files from
`./www` via `read_file`. Spec: `docs/regal_spec.md`; demos:
`sh tests/run_regal.sh`, `sh tests/run_regal_mvc.sh`,
`sh tests/run_camping_home.sh` (rubycamping.org-style launch page,
25/12 0:00).

## Graphs: a native graph database type (CP-62, GQ vocabulary CP-65, WAL CP-66)

`Graph` is a first-class type implemented **in C** (`src/graph.c`), not
as a Hash of adjacency lists — Glyphes-style, one process, no daemon.
It speaks the full GLYPH QUERY vocabulary as native methods:

```ruby
g = Graph.new
a = g.add_node("Person", {"name" => "Ana"})
b = g.add_node("Person", {"name" => "Bob"})
g.link(a, "KNOWS", b)          # alias of add_edge(a, b, "KNOWS", 1.0)
g.find("Person")               # => [0, 1] (label index, ascending ids)
g.count("Person")              # => 2 ; unknown label => 0, never an error
g.labels                       # => ["Person"] ; g.edge_types => ["KNOWS"]
g.go(a, "KNOWS")               # => [1]  (typed outgoing, like `go KNOWS from $a`)
g.go_back(b, "KNOWS")          # => [0]  (typed incoming, like `go back KNOWS`)
g.set(a, "age", 34)            # like `set $n age = 34`
g.drop(b)                      # tombstone: invisible to find/go/bfs/count
g.neighbors(a)                 # => [1]
g.bfs(a, 0)                    # breadth-first ids, in C
g.save("social.ngb")           # binary snapshot (magic NGB1, v2)
h = Graph.load("social.ngb")   # snapshot only, read-only style
```

- Dense arena-allocated nodes (interned labels + property hashes) and
  edges with float weights; label index, in/out adjacency, BFS and
  traversals are C loops, not interpreted hash lookups.
- **Durable graphs (CP-66)**: `g = Graph.open("social.ngb")` loads the
  snapshot *and replays `social.ngb.wal`* — every mutation appends an
  O(1) MasgPack delta to the WAL, and a checkpoint (explicit
  `g.checkpoint`, `g.save`, or automatically when the last actor dies)
  folds the WAL back into a fresh snapshot. Crash-safe: reopen replays
  exactly up to the last delta.
- Actor-safe by construction: a graph is a mutable arena pointer, so it
  is never deep-copied between actors — it lives in the supervisor's
  arena and actors access it through builtins (same discipline as the
  shared read-only AST).

## Ruckblick: a git-like versioned graph, actor-first (CP-71…74)

`Project -[:HAS_FILE]-> File -[:HAS_LINE]-> Line`, with an **append-only
revision log** (`path.ghist`, never truncated by checkpoints — Glyphes
`.vhist`-style, linear history, not branches) and `require "path"` for
loading libraries (CP-74):

```ruby
require "lib/ruckblick.nina"   # CP-74: require-once, AST + bytecode
g = Graph.open("repo.nina")
g.commit("main", "nina", [["node", id, "Line"]])  # -> generation 1
g.history                       # => [1, 2, ...]
g.diff(0, g.watermark)          # frames changed since rev 0, O(changed)
```

- One **actor per commit** (NINA-78 actors are one-shot per message):
  the Writer actor opens the graph, applies the ops, appends the `.ghist`
  frame; a Follower actor answers `history`/`diff` read-only.
- **push/pull** over TCP loopback: ship `g.diff(0, watermark)` as
  MasgPack frames, the remote re-commits them (`tests/run_ruckblick_pushpull.sh`).
- Heavy bench (`tests/run_ruckblick_bench.sh`, 30k commits, 256 MB arena):
  30 000 commits in **2 511 ms** (~84 µs/commit), `history`+`diff(0,N)`
  in **28 ms**, reopen (WAL replay + `.ghist` scan) in **16 ms**;
  `.wal` 1.5 MB, `.ghist` 2.6 MB (~88 B/commit); 1 000 actor-commits in
  **65 ms** (~70 µs/actor).

### The `ruckblick` CLI (CP-75, `examples/ruckblick.nina`)

A working git-like CLI on top of the above — every method carries a
Design-by-Contract clause:

```sh
./build/NINA-78 examples/ruckblick.nina add src/            # git add (file or folder)
./build/NINA-78 examples/ruckblick.nina interactive         # git add -i (y/n per file)
./build/NINA-78 examples/ruckblick.nina rm src/old.rb        # git rm
./build/NINA-78 examples/ruckblick.nina get                  # git pull (empty) / clone (PROJECT)
./build/NINA-78 examples/ruckblick.nina set +feature        # commit + git push
```

`require "path"` (CP-74) loads libraries require-once in AST and
bytecode modes; the CLI itself uses the new `args()`, `list_dir()`,
`read_line()`, `path_kind()` builtins. End-to-end test:
`tests/run_ruckblick_cli.sh`.

## MasgPack: binary serialization for any value (CP-63)

`MasgPack` serializes any NINA-78 value to MessagePack-format bytes
(little-endian), including exact COBOL decimals (ext8 type `0x01`) and
IEEE 754 floats:

```ruby
s = MasgPack.pack({"name" => "Ana", "score" => 9.5f, "balance" => 0.1})
write_file("doc.mp", s)                 # persist (CP-59)
v = MasgPack.unpack(read_file("doc.mp")) # => identical value
```

Graphs/objects/classes/blocks are refused (`SP_ERR_UNSUPPORTED`) —
never serialized, same rule as actor message passing.

## Property: PStore-style persistent key-value store (CP-64)

`Property` is a Hash persisted to a single file (`PRP1` + MasgPack
bytes), Ruby-PStore-style — atomic save via temp file + rename, one
owning actor per file:

```ruby
p = Property.new("data.prp")   # missing file = empty store
p["name"] = "nina"             # []= saves automatically
p["n"] = 42
puts(p.fetch("n"))             # => 42
puts(p.has_key("name"))        # => true
p.transaction { |t| t["tx"] = 99 }  # saved only if the block succeeds
q = Property.new("data.prp")   # reloads from disk
puts(q["tx"])                  # => 99
```

For long-lived processes doing repeated read-modify-write cycles, use
`Property.update` — each call runs in a **dedicated actor** whose arena
is freed right after the save (the actor *is* the GC unit), so RSS
stays flat instead of growing with every load:

```ruby
100.times do
  Property.update("data.prp") { |file|
    p = Property.new(file)
    p.transaction { |t| t["last"] = clock_ms() }
  }
end
# 100 rounds on a 100k-key store: 1.4 s, peak RSS flat at ~86 MB
# (vs CRuby PStore 5.6 s; in-process NINA would OOM on the monotone arena)
```

## Graphics (GFX): hosted headless + opt-in macOS

`lib/gfx.nina` provides pure-NINA surfaces, geometry, ASCII glyphs, bounded
event queues, pacing, and a session wrapper. The native adapter exposes exactly
seven `NINA_GFX_*` platform operations through checked builtins; pixels use the
fixed-length arena value `Bytes`, and sessions are opaque generation/owner
checked values.

```ruby
require "lib/gfx.nina"
screen = GFX.new(8, 8)
screen.open
screen.clear
screen.text(0, 0, "A", 255, 255, 255, 255)
screen.present(0, 0, 8, 8)
event = screen.poll()
screen.close()
```

The default backend is deterministic and headless: RGB565/RGBA8888, fake
monotonic time, scripted events, and no double buffering or visible window.
The opt-in macOS backend (`NINA78_GFX_MACOS=1`, `BUILD=build-macos`) adds an
AppKit/Core Graphics window, native events, and monotonic time; its automated
native gates pass, while manual visual/physical-input acceptance remains open.
Contract-bearing bytecode/native requests use the checked AST fallback;
contracts-off bytecode retains body checks. See
[`docs/graphics.md`](docs/graphics.md) for encodings, ownership, native build
commands, and the Tab5/target non-claims. Run `sh tests/run_graphics.sh` for
the hosted gate and `sh tests/run_graphics_macos.sh` for the native gate.
For step-by-step headless, interactive macOS, bounded automation, controls,
and troubleshooting, see [Trying Pong](docs/pong.md).

## Compiler & bytecode

`NINA-78 compile app.rb -o app` embeds the interpreter in a standalone C
binary; `compile --bytecode app.rb -o app.nbc` + `NINA-78 run app.nbc`
runs a flat stack bytecode on a dedicated VM (`docs/bytecode.md`) —
100k loop in **5 ms**, artifact under 1 KB. The same IR now feeds a
**native aarch64 backend** (`--native-arm64`, CP-68): bytecode → arm64
machine code JIT on Apple Silicon, register-allocated stack top and
locals, VM fallback for unsupported opcodes (DISCOVERY §37, plan
`NATIVE_CODEGEN_CODING_PLAN.md`). Next targets: RISC-V rv64gc encoder,
then actor bodies in native code.

## Memory model

One monotone arena per VM owns **all** memory (`make check-alloc`
proves no `malloc` outside `arena.c`): zero use-after-free, clean
`SP_ERR_OUT_OF_MEMORY` at the ceiling. The arena starts at 64 MB and
**auto-grows up to 256 MB** by default (`--heap-max-bytes=N` tunes the
cap; `--heap-bytes=N` keeps a hard fixed ceiling). On top of it,
a **per-actor GC** (CP-57): one-shot message transfer, a young arena
recycled each scheduler turn, and a conservative local mark-sweep of
each actor's main arena (`--actor-gc-bytes=N`, metrics
`actor_gc_cycles(h)` / `actor_gc_freed_bytes(h)`) — long-lived actors
keep a bounded RSS. `--actor-heap-bytes=N` + `actor_memory_used(h)`
still give per-actor control and clean crashes.
