# Stück — Phase 0 findings (M0 spikes)

**Status:** v0.1 · 2026-12-31 · **Branch:** `Stück`
**Inputs:** `plans/STUCK_CODING_PLAN.md` v2 (M0 S0.1–S0.7),
`STUCK_GAPS_DISCOVERY.md`.
**Method:** small scripts/fixtures under `tmp/stuck_m0/` (discarded/ignored
scratch), source verification from `src/`/`examples/`, host macOS arm64 build
`build/NINA-78`.

## 0. Decision sign-off

| Decision | Outcome after spikes |
|---|---|
| **D3 request parser** | Confirmed: Regal's single `tcp_read(65536)` + naive header split cannot serve admin POST/JSON; add C `http_read_request` (result Hash, no diag on bad/oversized input) in M1. Pure-NINA request loops stay Phase 0 prototype only. |
| **D4 JSON** | Confirmed: no JSON builtin; Hash exists (CP-49) and is the object representation; add `json_parse` result Hash + `json_stringify` in M1. |
| **D8 `nina` snippets** | Confirmed: only top-level `require` is pre-scanned/resolved before main; `require` inside a method does not make a class visible to static resolution and `require(...)` is not a general expression. Model = generated top-level require registry loaded at boot + restart-on-publish; `nina` snippets remain gated (front-end snippets first). |
| **D9 Studio worker** | Confirmed W1 NINA-78 worker target; M1 adds JSON/helpers/filesystem/request builtins; HTTP client (S1.6) remains gated by E8 mock job spike. Mock provider required. |
| **D13 Eiffel contracts** | Confirmed: contract failure in an actor aborts `actor_drain()`/process; compiled binaries default `--contracts=off`; `--contracts=all` restores checks. Contracts must never validate untrusted client input; compiled services must run `--contracts=all`. |
| **D5 auth KDF** | **New finding:** `verify_password` measured **~1.04 s** on this host (PBKDF2 600k iterations, fixed). Login verification must NOT run in the Regal connection actor in normal traffic; route login verification through a worker/auth job (or strictly rate-limited dedicated auth path) and keep reverse-proxy rate limits. Updated in M2.3. |

## 1. Spike results

### E3 — `require` lifecycle and snippet loading

| Test | Result |
|---|---|
| Top-level `require "snip_v1.nina"` in interpreter | OK (`v1:hello`), file resolved before main. |
| Compile (`NINA-78 compile`) script with top-level require, run from another cwd | Fails `SP_ERR_IO: require: fichier introuvable ou illisible` — compiled binary embeds only main source; top-level require files are read from disk at runtime (relative to cwd). Deploy must ship snippet files next to binary or set cwd. |
| Bytecode compile with static definition-only require | `compile --bytecode` succeeds (`.nbc` 474 bytes); static class emit works. |
| Same process edit+reload | `require "path"` is only a statement/contract form; `r = require(...)` is a syntax error (`SP_ERR_SYNTAX: expression attendue, require trouve`) and `require "path"` inside a method does not make the class visible to resolver (`SP_ERR_NAME: classe inconnue`). Dynamic reload via expression `require` is not a usable path. |
| Duplicate class name in two different required files | Accepted by resolver (`ok`); no class-reopen error observed, but ambiguous/unsafe — use unique `StueckSnippet_<slug>_<rev>` class names and restart-on-publish. |
| Conclusion | Boot-loaded generated top-level require registry (all active `nina` snippets listed at startup) + controlled restart on publish/activation; validation worker renders snippet in separate process; no runtime dynamic loading; `stuck` binary must be started from repo/runtime root or with required snippet files present. |

### E11 — Contracts in actors and compiled binaries

| Test | Result |
|---|---|
| Actor spawned with failing `require bad: false`, `actor_drain()` in supervisor | Process exit code **13** (`SP_ERR_PRECONDITION`), no code after `actor_drain()` executes: contract failure crashes actor and propagates through `actor_drain()` to abort server loop. Confirms D13/R2: never put client-triggerable preconditions in entry points; contain snippet contract failures in worker/runner. |
| `NINA-78 compile examples/account.rb` run default | Contracts OFF by default (LIM-046): full output includes `-160` after invalid withdrawal (invariant also skipped). |
| Same binary with `--contracts=all` | Exit 13 at `withdraw` precondition, output stops at `150`, `40`; contracts active. |
| Conclusion | Service/systemd commands and all compiled tests must pass `--contracts=all`; tests verify both on/off and successful output parity. |

### E5 — PBKDF2 login cost

- `verify_password("secret", hash_password("secret"))` measured **1036 ms**
  (`clock_ms` around verify) on host. `hash_password` itself also does 600k
  iterations (used only at provisioning). A single login attempt blocks the
  single-threaded Regal server for ~1 s; concurrent/spammed logins are a DoS.
- **Decision:** M2.3 must perform `verify_password` in `stuck-worker` (auth job
  or dedicated worker path) or equivalent isolated process; Regal handles
  only rate-limit/cookie/CSRF around the job. If worker unavailable, fail
  closed/retry, never block public actors. Reverse proxy rate limit + per-IP
  counters remain.

### E1/E2/E4/E7/E8/E10 source-verified notes (to be exercised further in M1/M2)

- `examples/regal.rb`: `tcp_read(fd, 65536)` once; `split("\r\n")`/`split(":")`
  header value keeps leading space and truncates second `:`; `Content-Length`
  ignored; body only in `env.raw` if read in same chunk; `Transfer-Encoding`
  not parsed; `reason()` only 200/404/500; `actor_drain()` crash propagation
  confirmed by E11.
- `http_read_request` C builtin will be tested with fragmented/oversized POSTs
  in S1.1; pure-NINA loop step budget risk confirmed by code review
  (`SP_ACTOR_STEP_BUDGET = 100000` per actor message, `src/config.h`).
- JSON/Hash: `Hash` exists CP-49 (`sp_hash_*`, string keys, insertion order;
  internal `sp_hash_delete` exists in `hash.c` but Hash builtin table still has
  no `delete` per LIM-051); no JSON symbol in `src/builtins.c`/`src/resolve.c`;
  M1 adds JSON builtins.
- Filesystem: `write_file` uses `fopen("wb")` in place, no fsync/rename; no
  `mkdir`/`rename`/`remove`/`realpath`/`atomic_write_file` builtins; M1 adds.
- Studio mock job protocol: to be implemented/tested with S4.1; W1 vs W2 final
  choice recorded after S1.6/E8; mock provider mandatory.
- Publisher/snapshots: `write_file` in-place vs `atomic_write_file` planned;
  `CURRENT` pointer + snapshot manifest tests in M2.4.

## 2. Non-claims

- Spike scripts under `tmp/stuck_m0/` are not product code/tests; they are
  ignored scratch. No Stück source files/builtins existed at M0; M1 starts
  builtins implementation after this sign-off.
