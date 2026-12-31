# STUCK_CODING_PLAN_REVIEW — review of Stück coding plan v1 + Eiffel contracts (v1)

**Status:** v1 · 2026-12-31 · **Owner:** ChatArtiste
**Branch:** `Stück`
**Reviewed:** `plans/STUCK_CODING_PLAN.md` v1 (commit `4d03c28`) against
`STUCK_DISCOVERY.md` v0.3, `STUCK_GAPS_DISCOVERY.md` v0.1,
`docs/contracts.md` and `docs/contracts-for-llm.md`.
**Outcome:** **conditional approval** — plan v1 has the right shape and
milestones, but needs amendments before M1/M2 coding starts. The main
missing piece is **Eiffel-style Design by Contract (DbC)**: the plan did not
say which Stück classes/methods carry `require`/`ensure`/`invariant`, how
contracts interact with the actor crash model, or how compiled binaries
(`--contracts=off` by default) are tested/launched with contracts enabled.
**Resolution:** plan v2 (`plans/STUCK_CODING_PLAN.md`) incorporates all
findings below, adds decision **D13 (Eiffel contracts)**, task **S0.7/E11**
(contract spike), `docs/stuck_contracts.md`, `tests/run_stuck_contracts.sh`
and contract audit gates in every milestone.

---

## 1. Findings

Severity: **B** = blocking before coding, **M** = major (must be in plan v2),
**m** = minor (clarify during implementation).

| ID | Sev | Finding in plan v1 | Required change (applied in plan v2) |
|---|---|---|---|
| **R1** | **B** | **No Eiffel/DbC contract strategy.** Plan says "contracts at method top" in ground rules but never defines contract coverage, style, purity constraints, tests or gates for Stück classes; `nina` snippets/worker also lack contract policy. | Add D13 + dedicated contract policy section + `docs/stuck_contracts.md` + `tests/run_stuck_contracts.sh` + contract audit checklist per milestone; add S0.7/E11 contract spike; require invariants/require/ensure on Stück NINA classes where expressible. |
| **R2** | **B** | **Contracts can kill Regal actors.** NINA-78 contract failure in an actor crashes that actor (`SP_ERR_PRECONDITION`/`POSTCONDITION`/`INVARIANT`); `actor_drain()` propagates first crash diag and can abort `RegalServer#serve` (G11). A precondition written on untrusted request values would let a client crash the server. | State explicit rule: contracts guard **programmer/internal invariants only**, never validate untrusted HTTP/JSON/cookie/session/patch input (those use result Hashes / validation); `StueckApp` entry points and actor methods must have no client-triggerable `require`; test that malformed/oversized input never trips a contract. |
| **R3** | **B** | **Compiled binaries run contracts off by default** (CP-32/CP-35 LIM-046: `NINA-78 compile` starts `--contracts=off`; interpreter CLI defaults `all`). Plan's `stuck`/`worker` compiled deployment would silently skip all Stück contracts. | Add launch policy: compiled `stuck`/`stuck-worker` run with `--contracts=all` in dev/staging/tests and recommended production (systemd `ExecStart` includes flag); explicit policy if off for benchmarks; gate proves compiled binary rejects a contract violation with `--contracts=all` and skips it with `--contracts=off`. |
| **R4** | **M** | **Contract expressiveness not reflected in API design.** NINA contracts are pure: literals, self/params/ivars, `result`/`old`, operators, `length`/`size` on String/Array only; no user method calls, no locals, no `String#+`, no array/Hash literal, no allocation; truthiness treats `0`/`""`/`[]` as true; `old` shallow; no `require else`/`ensure then`. Plan says nothing about keeping state scalar/array-shaped so contracts are writable. | Add contract style rules + concrete examples per Stück class (store/page/auth/snippet/studio): keep scalar counters/flags for invariants, return Arrays where `result.length` is useful, capture scalar `old(@len)`, use explicit comparisons (`!= nil`, `> 0`, `== true`), never `if @flag`; document "not expressible → body check + comment" policy. |
| **R5** | **M** | **`nina` snippet invocation contract undefined.** M3.4 says "snippet function invocation contract defined (e.g. `render(ctx)`)"; no signature, context type, class naming, registry format, restart trigger, or failure containment; in-process admin-trusted model conflicts with R2 crash propagation. | Freeze in plan v2: `class StueckSnippet_<slug>_<rev>` with `render(ctx_hash) -> String`; `ctx` is Hash (page slug/path/query/auth/params), `require ctx != nil`, `ensure result != nil`; validation worker compiles/renders with fixture ctx; registry file format + generated top-level requires; server loop checks shutdown/restart signal and exits cleanly for supervisor restart; safe mode + auto-disable; M3.4 gate requires crash/step-budget/contract-failure tests before enabling; runner option mandatory if in-process tests fail. |
| **R6** | **M** | **Job protocol concurrency/cancel/timeout underspecified.** Plan S4.1 says worker claims/processes/writes atomically but not claim race/multiple workers/state machine/timeouts/cancel. | Define job state machine `req -> run -> res -> done` (or `err`/`cancel`), single worker MVP; multi-worker claim only via `rename(req, run)`; result visibility via temp+rename or done marker; timeout/cancel markers checked by worker; stale `.run` recovery documented; mock provider tests. |
| **R7** | **M** | **Session/rate-limit concurrent writes not specified.** Per-token session files are safe, but rate-limit counters/login attempts are read-modify-write from actor connections; `Property` is single-owner/non-copyable and `file_lock` blocks the single OS thread. | Specify: per-session files written atomically (unique token paths); rate-limit counters per-IP hashed files with `atomic_write_file` and **approximate best-effort** semantics, primary protection at reverse proxy + PBKDF2 login cost gate; if exact counters needed, move to worker; no blocking `file_lock` in public/server actors (only in worker or short publish critical section documented). |
| **R8** | **M** | **HTTP/JSON edge-case contracts missing.** `http_read_request` result-Hash was specified, but not: conflicting/negative/overflow `Content-Length`, header-name validation/obs-fold, absolute-form target, `Expect: 100-continue`, keep-alive request cap, duplicate headers; JSON invalid UTF-8, stringify depth/size limits, decimal/float formatting. | Add explicit edge-case acceptance list in D3/D4 and S1.1/S1.2 tests; `http_read_request`: reject conflicting CL, negative/non-numeric CL, obs-fold, invalid header names/targets with 400/431/413/501 results; reject `Expect` with 417 or defined behavior; JSON parse validates UTF-8 (reject invalid), rejects duplicates/trailing, stringify caps depth/size and returns/raises documented (internal trusted); add tests. |
| **R9** | **M** | **Filesystem builtin security/units incomplete.** No mention of temp-file permissions/random suffix, fsync directory, symlink handling in `rename`/`remove`/`realpath`, `remove` recursive vs empty-dir, mkdir mode, cross-device rename, path length; TOCTOU between `realpath` and read/write. | Add D7/S1.4 details: random suffix temp in same dir + fsync file + best-effort fsync dir + rename; modes (site files 0644, state 0600/0700); `remove` non-recursive file/empty dir only; `mkdir` mode 0755/0700; `realpath` requires existing path and resolves symlinks; refuse symlink targets for remove/rename unless explicit; document residual TOCTOU and restrict roots by allowlist; tests for each. |
| **R10** | **M** | **Publish/mutation concurrency and store schema gaps.** Multiple connection actors can save pages/snippets/publish concurrently; plan had single `CURRENT` pointer but no serialization, snapshot manifest format, revision retention/GC, metadata schema/limits, draft isolation. | Add store serialization decision: single-admin MVP + short critical section via `file_lock(site/state/publish.lock)` around publish/mutations (never in public GET path); document blocked actor trade-off; snapshot manifest lists revision + file hashes; meta JSON schemas + max sizes; revision retention policy (keep N, no GC v1); draft dir isolated under `state/drafts/<id>/`; tests concurrent publish/read and rollback. |
| **R11** | **M** | **Preview isolation underspecified.** D12 says token URL but no token lifetime/storage, cookie behaviour, path allowlist, CSP, or test. | Specify preview token = random 256-bit, hashed+expiry stored in `state/previews/`, URL `/preview/<token>/<path>`, read-only draft, no admin cookie required, CSP `sandbox`/`frame-ancestors 'self'`, serve only allowlisted paths; tests token expiry/guess/escape/admin-cookie separation. |
| **R12** | **m** | **Gate integration.** Plan lists shell tests but no aggregate target/Makefile entry; `make test` should stay offline/no-network; compiled/tls modes need explicit commands; test ports/collisions/cleanup conventions not centralized. | Add `make test-stuck` (shell aggregate: core, snippets, studio, security, contracts) to Makefile in M5 (not part of default `make test` because it binds ports); document `STUECK_PORT` unique range, `trap` cleanup, `./tmp/stuck_test`; add `--contracts=all`/off compiled test to contracts gate. |
| **R13** | **m** | **Milestone exit criteria not measurable enough / no review checkpoint.** Plan has exit paragraphs but no per-milestone review checklist, no explicit contract audit criterion, no "stop if gate fails" decisions. | Add review & acceptance checklist section (plan §8): each milestone exit requires contract coverage audit, security checks for new inputs, docs/DEVLOG update, gate outputs recorded; M0 gate decisions table (D3/D4/D8/D9) must be signed in `docs/stuck_phase0_findings.md` before M1. |
| **R14** | **m** | **Naming/consistency:** plan mixes `.meta` vs JSON metadata (`D6` chose JSON, layout earlier says `.json` + `.html` but S3.1 mentions `.meta` revisions; typo `stuck-worker` vs `stuck` service; `Reversions` typo). | Standardize file names (`<slug>.json` metadata, code file; revisions `meta.json`) and service names (`stueck`, `stueck-worker`) in plan v2. |
| **R15** | **m** | **Contract benchmark parity:** plan mentions `--contracts=off` but not how to verify Stück behavior parity/performance with contracts on/off. | Add S0.7/S5.4 checks: page/snippet goldens identical under `--contracts=all` and `--contracts=off` (contracts don't change successful output), measure step/latency delta; never use off to hide contract failures in tests. |

---

## 2. Eiffel contract plan (added to plan v2)

### 2.1 Semantics and style (summary of `docs/contracts.md` + Stück policy)

- Clauses: `require`/`ensure` in method prologue, `invariant` in class body;
  `old(expr)` and `result` in `ensure` only; failure codes
  `SP_ERR_PRECONDITION`/`POSTCONDITION`/`INVARIANT`; first error wins.
- **Purity whitelist:** literals, `self`, params, `@ivars`, `result`,
  `old(...)`, operators `! - + - * / % == != < <= > >= && ||`, and
  `length`/`size` (zero args) on String/Array. Forbidden: user methods, locals,
  assignments, array/Hash literals, `String#+`, any other call, `break/next/
  return`. A contract cannot allocate/OOM.
- **Truthiness:** only `false`/`nil` false; `0`, `""`, `[]` true. Always compare
  explicitly (`active == 1`, `name != nil`, `count >= 0`).
- **`old` is shallow:** capture scalar expressions (`old(@count)`,
  `old(@items.length)`); mutating the referenced array is visible to `old`.
- **Invariant boundaries:** checked after `new`/`initialize` and on external
  method boundaries, not internal `self.helper` calls.
- **Not supported:** `require else`/`ensure then`, exception handlers,
  postconditions on error exits; contracts are runtime assertions, not proofs.
- **Stück rule:** contracts are for **trusted internal/programmer invariants**.
  Untrusted HTTP/JSON/cookie/session/patch data is validated in bodies with
  result Hashes; a client request must never be able to trigger a contract
  failure (R2).
- **Actor rule:** contract failure inside a Regal connection actor crashes the
  actor and surfaces through `actor_drain()`; hence entry points (`handle`,
  `call`, public request handlers) must have no untrusted precondition; any
  `nina` snippet contract failure is caught in the validation/runner boundary
  (or treated as server-crash risk with restart/safe mode).
- **Compiled binaries:** pass `--contracts=all` on `stuck`/`stuck-worker`
  service commands (LIM-046); tests must cover both on/off.

### 2.2 Coverage targets for Stück classes

| Class (M2–M4) | Invariants (scalar state) | Preconditions (trusted/internal) | Postconditions (examples) |
|---|---|---|---|
| `StueckRequest` / response helpers | `@initialized == true` if needed (or none) | status/header/method args from internal callers (`status >= 100 && status <= 599`, `name != nil`) | `status_reason(idx).length > 0`, `result != nil` |
| `StueckStore` | `@root_len > 0`, `@ready == true` after init | path/slug helpers require non-empty, length bounds (`slug.length > 0`, `slug.length <= 64`) — never raw requests before validation | `load_meta(...) != nil`? use `result == nil` policy documented; `read_optional` result scalar/string length; write returns `result >= 0` |
| `StueckPages` | `@page_count >= 0` (if tracked) | slug/title non-empty bounded; template id bounded | `render_page` returns Array/object `result != nil`; `slot_replace` `result != nil` |
| `StueckAuth` | `@session_ttl > 0`, `@pbkdf2_iterations >= 1` (constants/config) | internal token/user args non-nil/length; no contract on raw cookie | `new_session` returns `result != nil`; hash/verify bools are `true`/`false` explicit |
| `StueckSnippets` | `@max_priority >= 0`, `@rules_len >= 0` | kind/placement/priority for internal calls; slugs validated before | `resolve_snippets` returns Array (`result.length >= 0` always true; use result != nil? object result); `render_snippet` `result != nil` |
| `StueckStudio` | `@quota_limit >= 0`, `@patch_max_bytes > 0` | ops/path arrays trusted after validation; job id non-empty | `apply_patch` returns result array/object non-nil; `validate_patch` returns bool |
| `StueckApp` / server loop | `@port > 0`, `@data_root_len > 0`, `@started == true`? | only trusted construction args | request handler methods avoid client-triggerable require; `handle` returns nil/bool documented |
| `nina` snippets (`StueckSnippet_<slug>_<rev>`) | optional; keep simple scalar state | `require ctx_not_nil: ctx != nil` | `ensure result_not_nil: result != nil`; worker validates render with fixture ctx |
| Worker/studio helpers | `@jobs_dir_len > 0`, `@provider != nil` (ivars) | internal path/id/body args | job result/status scalar/array checks |

Coverage policy: **every public method of Stück NINA classes has at least one
`require` or `ensure` unless the contract whitelist cannot express the check;
in that case a comment `# contract: not expressible (<reason>)` plus body check
is mandatory**; every class with mutable scalar state gets an invariant where
meaningful. Review checklist enforces this.

### 2.3 Contract tasks and gates (plan v2)

- **S0.7 / E11 (M0):** spike contracts in Regal actor: verify failure crash
  propagation through `actor_drain()`; verify compiled binary `--contracts=off`
  default vs `--contracts=all`; measure contract cost on a page-render-like
  loop; verify purity whitelist limits with a Stück-like class; write
  `docs/stuck_contracts.md` skeleton + decisions.
- **M1 (S1.7 docs):** add `docs/stuck_contracts.md` (policy, examples,
  coverage table, compiled launch flags); update `docs/grammar.md` §12.1 note
  for Stück services; no C contract changes needed.
- **M2–M4:** implement contracts with each class/task; add unit/CLI contract
  cases per class in `tests/contracts/stuck_*` or `tests/run_stuck_contracts.sh`;
  ensure compiled `stuck`/`stuck-worker` tests run with `--contracts=all`;
  contract failure tests for precondition/postcondition/invariant/old/truthiness
  where applicable; add `--contracts=off` output parity check (successful
  requests produce identical HTML/JSON/status).
- **M5:** `tests/run_stuck_contracts.sh` + `make test-stuck` aggregate;
  deployment templates `ExecStart=... --contracts=all`; docs/DEVLOG contract
  coverage report; final contract audit in review checklist.

---

## 3. Plan v2 amendments checklist (traceability)

| Review finding | Plan v2 section/change |
|---|---|
| R1, R4, R15 | New §1.1 Eiffel contract policy / D13; new contract section; S0.7/E11; S1.7 docs; M2–M4 contract tasks; tests/run_stuck_contracts.sh; §8 checklist |
| R2 | Ground rule 4/7 + D13 rule: contracts never validate untrusted input; actor crash tests in security gate |
| R3 | D13 + deploy/systemd `--contracts=all`; S0.7/S5.4 compiled on/off tests |
| R5 | D8/S3.4 snippet contract `StueckSnippet_<slug>_<rev>#render(ctx)` + registry/restart/crash gate |
| R6 | D9/S4.1 job state machine, single worker MVP, rename claim, timeout/cancel/stale run |
| R7 | D5/S2.3 session/rate-limit file concurrency policy, proxy primary limits, no server `file_lock` |
| R8 | D3/D4 edge-case acceptance lists + S1.1/S1.2 tests |
| R9 | D7/S1.4 filesystem modes/fsync/symlink/remove semantics/TOCTOU note |
| R10 | D6/S2.4/S4.3 store schema, revision retention, publish lock, snapshot manifest, concurrency tests |
| R11 | D12/S4.3/S4.4 preview token lifecycle/CSP/tests |
| R12 | S5.4 `make test-stuck`, test port/tmp/trap conventions |
| R13 | §8 review/acceptance checklist per milestone; M0 decision signature |
| R14 | Naming/file standardisation in D6/S3.1/service names |

---

## 4. Verdict

With the amendments above (plan v2), the plan is approved to start **M0**
(Phase 0 spikes) and then **M1** builtins; no Stück production library code
before **S0.7/E11** contract findings and M0 gates are recorded. Eiffel
contracts are treated as a first-class deliverable of every Stück NINA class,
not an optional add-on, while preserving the rule that untrusted input never
touches a contract path.
