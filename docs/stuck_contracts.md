# Stück — Eiffel / Design by Contract policy and coverage

**Status:** v0.6 (M2 Core + M3 Snippets front-end + M4 Studio/Worker + M5 hardening + M6 housekeeping audited) · 2026-12-31 · **Branch:** `Stück`
**Normative references:** `docs/contracts.md` (NINA-78 semantics),
`docs/contracts-for-llm.md` (authoring recipe), `plans/STUCK_CODING_PLAN.md`
v2 D13 + §1.1, review `plans/STUCK_CODING_PLAN_REVIEW.md` R1–R4/R15.
**Scope:** all Stück NINA classes under `stuck/` (M2–M4 / Worker MVP / M5
hardening / M6 housekeeping) and admin-authored `nina` snippets (`StueckSnippet_<slug>_<rev>`).
Worker-specific specification: `docs/stuck_worker_contracts.md`; M5 security
gate: `tests/run_stuck_security.sh` and `docs/stuck.md` §6. No Stück NINA class exists
yet at S1.7; this table is filled as classes land. `nina` snippets remain
gated by M3.4 (Phase 0 E3/E4/E9/S0.7).

## 1. Why contracts here

Stück is written in NINA-78, so Eiffel-style contracts (`require`, `ensure`,
`invariant`, `old`, `result`) are part of the language and mandatory in
Stück code. They exist to catch **programmer/internal invariant bugs**
early (bad internal IDs, violated bounds, broken state), not to validate
untrusted user input. Client-controlled input (HTTP headers/body, JSON,
cookies, session tokens, CSRF tokens, patch payloads) must be validated in
the method body and returned as result Hashes/HTTP errors — never enforced
by a contract clause.

## 2. Hard rules (D13)

1. **Semantics:** `require` fails with `SP_ERR_PRECONDITION` (body not run),
   `ensure` with `SP_ERR_POSTCONDITION`, class `invariant` with
   `SP_ERR_INVARIANT` at external boundaries. `old(expr)` and `result` are
   only valid in `ensure`. No `require else` / `ensure then` (not in the
   language). Contracts are runtime assertions, not proofs.
2. **Pure whitelist only:** literals, `self`, parameters, `@ivars`,
   `result`, `old(...)`, unary `!`/`-`, binary `+ - * / % == != < <= > >=
   && ||`, and `length`/`size` with zero args on String/Array. No user
   methods, locals, assignments, array/Hash literals, `String#+`, or other
   calls. Contracts allocate nothing and cannot OOM.
3. **Explicit truthiness:** only `nil` and `false` are false; `0`, `""`,
   `[]` are true. Always compare explicitly: `active == 1`,
   `slug != nil`, `count >= 0`, `result == true || result == false`.
4. **`old` is shallow:** capture scalars (`old(@count)`,
   `old(@items.length)`); capturing an array only keeps the reference.
5. **Never contract-check untrusted input:** in particular no `require`
   on raw request fields, cookies, JSON values, patch paths or job data in
   entry points (`handle`, `call`, public handlers). Parse/validate in the
   body and return result Hashes (`{"ok": false, ...}`) or status codes.
6. **Actors are fatal on contract failure:** a failed contract destroys the
   actor; Regal's `actor_drain()` propagates the first crash and aborts the
   server loop (verified S0.7/E11: process exit 13). Treat any contract
   failure as a server bug and keep client data out of clauses.
7. **Coverage:** every class with mutable scalar state has meaningful
   `invariant`s. Every public method has at least one `require` or `ensure`
   **or** a comment `# contract: not expressible (<reason>)` immediately
   above the method plus an explicit body check. Preconditions are for
   internal call contracts (validated slugs/ids/ints, non-nil internal
   objects, bounded indices); postconditions use what the whitelist allows
   (`result != nil`, scalar bounds, `result.length` on Array/String,
   `result == true || result == false` for boolean helpers).
8. **Compiled binaries:** NINA-78 compiled binaries default to
   `--contracts=off` (LIM-046). Compiled `stueck` and `stueck-worker` must
   be started with `--contracts=all` in dev, tests, staging and recommended
   production (systemd `ExecStart=... --contracts=all`, S5.2). Tests run both
   `--contracts=all` and `--contracts=off` on successful cases and assert
   identical output; violations must fail under `all`, and `off` is never
   used to hide a contract failure.
9. **`nina` snippet convention:** generated class name
   `StueckSnippet_<slug>_<rev>`, instance method `render(ctx) -> String`
   with `require ctx_not_nil: ctx != nil` and
   `ensure result_not_nil: result != nil`. `ctx` is a Hash (no objects cross
   actors). The validation worker renders with a fixture `ctx` in an
   isolated process under timeout/memory cap and reports contract failure
   as a validation error. Runtime contract failures are contained by the
   M3.4 gate (isolated runner or boot-loaded registry with safe mode +
   auto-disable) so they never crash the public server loop.

## 3. Contract tests

Implemented: `tests/run_stuck_contracts.sh` (coverage audit, core probe
parity, precondition/invariant fixtures), M3 additions in
`tests/run_stuck_snippets.sh` (`snippets_probe.nina` parity interpreter +
compiled, `snippets_precondition.nina` fails 13 under all / skipped under
off) and M4 additions in `tests/run_stuck_studio.sh`
(`studio_probe.nina` parity interpreter + compiled,
`studio_precondition.nina` rc13/off skip, compiled worker with
`--contracts=all`). M5 fixtures aggregated by `make test-stuck` (S5.4)
later. Each class family gets:

- positive fixtures proving clauses pass and successful output matches
  between `--contracts=all` and `--contracts=off` (interpreter default is
  `all`; compiled binaries need explicit `--contracts=all`);
- negative fixtures proving a deliberate internal precondition/postcondition/
  invariant violation fails with `SP_ERR_PRECONDITION` /
  `SP_ERR_POSTCONDITION` / `SP_ERR_INVARIANT` under `--contracts=all` and is
  skipped under `--contracts=off`;
- malformed-client-input fixtures proving invalid HTTP/JSON/cookies/patch
  data returns normal error results and **never** triggers a contract
  failure or actor crash;
- compiled-service smoke running the service binary with `--contracts=all`.

## 4. Coverage table (updated at every milestone exit)

Legend: **planned** = class not yet implemented; **done** = clauses present
and audited; **n/e** = documented `# contract: not expressible (<reason>)`
+ body check.

| Class (file) | Milestone | Invariants (scalar state) | Public methods: contract / n/e | Tests / status |
|---|---|---|---|---|
| `StueckUtil` (`stuck/lib/stueck_util.nina`) | M2.0 | none (stateless helpers) | pure helpers/substring/URL/cookie/JSON helpers: n/e (whitelist cannot express loops/content; bounds in body); response builders `u_json_response`/`u_html_response`/`u_api_error`/`u_redirect`: `require` status/location valid + `ensure result != nil` | done M2 (audited) |
| `StueckRequest` (`stuck/lib/stueck_request.nina`) | M2.1 | `@req != nil` | accessors/params: n/e (untrusted request data, validation in body); `header`/`query_param`/`form_param` require non-nil name | done M2 (audited) |
| `StueckApp` (`stuck/lib/stueck_app.nina`) | M2.1/S2.5 | actor spawn skips `initialize`: nil-guarded invariants `@max_head`/`@max_body`/`@keep_alive_max` > 0, `@port` 1..65535, `@data_root_len > 0` checked once set in `setup_defaults`/`configure` | `call`/`handle`: n/e (HTTP entry points, no preconditions on client data; body parses/validates/maps); routes/helpers: n/e (HTTP dispatch) | done M2 (audited) |
| `StueckServer` (`stuck/lib/stueck_app.nina`) | M2.1 | `@port > 0 && @port <= 65535` | `initialize(port)`: `require port_valid`; `serve`: n/e (accept loop, signal checks) | done M2 (audited) |
| `StueckStore` (`stuck/lib/stueck_store.nina`) | M2.2/M2.4 | `@root_len > 0`, `@max_meta_bytes > 0`, `@revision_keep > 0` | `snapshot_dir`/`draft_dir`/`write_snapshot_file`: `require` non-nil args + `ensure result != nil`; `draft_exists`: `require slug != nil` + `ensure result == true || result == false`; filesystem/JSON helpers: n/e (I/O and internal paths checked in body) | done M2 (audited) |
| `StueckPages` (`stuck/lib/stueck_pages.nina`) | M2.2/M2.4/M3.2 | `@store != nil`, `@snippets != nil`, `@max_title_len > 0`, `@max_content_bytes > 0` | `fill_layout`: `require` non-nil args + `ensure result != nil`; `render_with`/`render_live`: `require` slug/meta non-nil + `ensure result != nil`; layout/meta/sitemap/assets: n/e (template/snapshot/I/O, validation in body) | done M3 (audited) |
| `StueckAuth` (`stuck/lib/stueck_auth.nina`) | M2.3/M6 | `@store != nil`, `@session_ttl > 0`, `@rate_window_sec > 0`, `@rate_max >= 1` | `rate_record_failure`: `require ip != nil` + `ensure result != nil`; `rate_window_sec`: `ensure result > 0`; `cleanup_rate_expired`: `ensure result >= 0`; `cleanup_expired`: n/e (body scan); credential/cookie/session/CSRF: n/e (untrusted input, body checks) | done M2/M6 (audited; housekeeping probe + precondition in `tests/run_stuck_housekeeping.sh`) |
| `StueckAdmin` (`stuck/lib/stueck_admin.nina`) | M2.4/M2.5/M3.3/M4.4 | `@store/@pages/@auth/@snippets/@studio != nil`, `@max_content_bytes > 0 && @max_title_len > 0 && @max_slug_len > 0` | HTTP/JSON handlers and admin API (pages + snippets + Studio UI/API): n/e (untrusted payloads, validation and JSON envelopes in body) | done M4 (audited) |
| `StueckSnippets` (`stuck/lib/stueck_snippets.nina`) | M3.1–M3.3/M3.5 | `@store != nil`, `@max_code_bytes > 0 && @max_rules >= 1 && @max_priority > @min_priority` | `set_safe_mode(enabled)`: `require` boolean + `ensure` boolean result; `glob_match(pattern,text)`: `require` non-nil + `ensure` boolean result; `fragment_for(sn)`/`fragments(list)`/`apply_shortcodes(text,frag)`: `require` non-nil + `ensure result != nil`; `rate`-free validation/CRUD/conditions/resolution/import: n/e (raw JSON/HTTP fields validated in body, internal invariants in class) | done M3 front-end (audited; `snippets_probe` parity + `snippets_precondition` rc13/off skip in `tests/run_stuck_snippets.sh`) |
| `StueckSnippet_<slug>_<rev>` (`site/snippets/...`) | M3.4 | none (generated free-form class) | `render(ctx)`: `require ctx_not_nil: ctx != nil`, `ensure result_not_nil: result != nil` (convention) | **not enabled — M3.4 gate non-claim** (`kind:"nina"` rejected, never executed) |
| `StueckStudio` (`stuck/lib/stueck_studio.nina`) | M4.1–M4.5 | `@store/@pages/@snippets != nil`, `@max_prompt_len > 0 && @max_operations >= 1 && @max_op_bytes > 0 && @max_patch_bytes > 0`, `@daily_jobs_limit >= 1` | `quota_remaining(used)`: `require used >= 0` + `ensure 0 <= result <= @daily_jobs_limit`; path/patch/workspace/preview/publish/job handlers: n/e (untrusted JSON/HTTP/paths validated in body; internal allowlist in `validate_path`, `normalize_patch`) | done M4 (audited; `studio_probe` all/off parity + `studio_precondition` rc13/off skip in `tests/run_stuck_studio.sh`, main invalid-input tests run with interpreter contracts all) |
| `StueckHousekeeping` (`stuck/lib/stueck_housekeeping.nina`, entry `stuck/housekeeping.nina`) | M6.1–M6.5 | `@store/@auth/@snippets/@studio != nil`, `@snapshot_keep >= 2`, `@snippet_rev_keep >= 1`, `@job_keep_sec >= 0` | `snapshot_keep`/`snippet_rev_keep`/`job_keep_sec`: accessors with `ensure` bounds; `remove_tree(path)`: `require path != nil` + `ensure result == true \|\| result == false`; `cleanup_sessions`/`cleanup_rate`/`cleanup_previews`/`cleanup_jobs`/`cleanup_snippet_revisions`/`prune_snapshots`: `ensure result >= 0`; `run`: `ensure result != nil`; env config/state scans: n/e (state files/JSON/dir names validated in body; no contracts on file contents) | done M6 (audited; `housekeeping_probe` all/off parity + `housekeeping_precondition` rc13/off skip in `tests/run_stuck_housekeeping.sh`; compiled CLI `--contracts=all`) |
| `StueckWorker` (`stuck/lib/stueck_worker.nina`, entry `stuck/worker.nina`) | M4.1–M4.2 / Worker MVP | `@store/@studio != nil`, `@timeout_ms > 0 && @stale_sec > 0 && @max_jobs >= 0 && @max_context_bytes > 0`, `@stale_sec * 1000 > @timeout_ms`, `@mock_delay_ms >= 0` | `write_json`: `require doc != nil` + `ensure result != nil`; `check_cancel`/`process_job`: `require id != nil` + boolean ensure; `finish_error`/`finish_done`: `require` non-nil/`started_ms >= 0` + `ensure result == true`; `record_usage`: `require res_doc != nil` + `ensure result == true`; `build_context`: `ensure result != nil`; `build_provider_payload`: `require req != nil` + `ensure result != nil`; `strip_fence`: `require text != nil` + `ensure result != nil`; `wait_delay`: `require id/delay/deadline` + `ensure result != nil`; provider/mock/HTTP/parse/loop methods: n/e (untrusted job/provider data validated in bodies) | done Worker MVP (see `docs/stuck_worker_contracts.md`; coverage audit, `studio_probe`/`worker_precondition` all/off parity in `tests/run_stuck_studio.sh`, compiled worker `--contracts=all`) |

Each milestone exit audit records: classes/methods added, clauses present,
`# contract: not expressible` comments with reasons, tests added, on/off
parity result, compiled `--contracts=all` smoke result.

## 5. Illustrative legal class (NINA-78 syntax)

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

Counter-example (forbidden): a `require slug_valid: slug.length > 0` on
`handle(env)` where `slug` comes from the URL — a client could crash the
server actor. Validate the slug in the body and return a 400/404 result
instead.

## 6. Launch / deploy rule

```
# development / interpreter (default --contracts=all)
./build/NINA-78 stuck/server.nina

# compiled services: MUST pass --contracts=all (LIM-046 default is off)
./build/stueck --contracts=all
./build/stueck-worker --contracts=all

# systemd (S5.2 templates)
ExecStart=/opt/stueck/stueck --contracts=all
ExecStart=/opt/stueck/stueck-worker --contracts=all
```

Disabling contracts for a benchmark is allowed only as a documented,
non-default run and never in tests, gates or production templates.
