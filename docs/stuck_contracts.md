# Stück — Eiffel / Design by Contract policy and coverage

**Status:** v0.1 skeleton (S1.7) · 2026-12-31 · **Branch:** `Stück`
**Normative references:** `docs/contracts.md` (NINA-78 semantics),
`docs/contracts-for-llm.md` (authoring recipe), `plans/STUCK_CODING_PLAN.md`
v2 D13 + §1.1, review `plans/STUCK_CODING_PLAN_REVIEW.md` R1–R4/R15.
**Scope:** all Stück NINA classes under `stuck/` (M2–M4) and admin-authored
`nina` snippets (`StueckSnippet_<slug>_<rev>`). No Stück NINA class exists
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

Planned (M2–M5): `tests/run_stuck_contracts.sh` and contract fixtures under
`tests/contracts/stuck_*`, aggregated by `make test-stuck` (S5.4). Each
class family gets:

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
| `StueckApp` (`stuck/app.nina`) | M2.1 | `@port > 0 && @port <= 65535`, `@data_root_len > 0` | `handle`: n/e (no preconditions on client data — entry point; body parses/validates); `call` if added: n/e (same) | planned M2 |
| `StueckStore` (`stuck/lib/stueck_store.nina`) | M2.2/M2.4 | `@root_len > 0`, `@max_head > 0`, `@max_body >= 0` | internal path/slug/id helpers: `require slug != nil`, `ensure result != nil`; filesystem result Hashes: n/e for deep content (body checks) | planned M2 |
| `StueckPages` (`stuck/lib/stueck_pages.nina`) | M2.2/M2.4 | `@max_title_len > 0`, `@revision_keep >= 1` | `render(page, ctx)` internal: `require page != nil`, `ensure result != nil`; slug validation stays body/result | planned M2 |
| `StueckAuth` (`stuck/lib/stueck_auth.nina`) | M2.3 | `@session_ttl > 0`, `@rate_limit_max >= 1`, `@rate_window_sec >= 1` | cookie/session parsing: n/e (untrusted input, body checks); internal token-hash/expiry helpers: `require` on validated non-nil args | planned M2 |
| `StueckSnippets` (`stuck/lib/stueck_snippets.nina`) | M3.1–M3.4 | `@max_priority >= 0`, `@max_rules >= 1`, `@max_priority >= @min_priority` | `priority_for`/`resolve`/`render` internal: `require` on validated rule/placement; raw snippet JSON validation: n/e (body) | planned M3 |
| `StueckSnippet_<slug>_<rev>` (`site/snippets/...`) | M3.4 | none (generated free-form class) | `render(ctx)`: `require ctx_not_nil: ctx != nil`, `ensure result_not_nil: result != nil` (convention) | planned M3 (gate) |
| `StueckStudio` (`stuck/lib/stueck_studio.nina`) | M4.3–M4.4 | `@max_patch_ops >= 1`, `@max_patch_bytes > 0` | patch apply helpers internal: `require op_path != nil`, `ensure result != nil`; patch/response parsing: n/e (untrusted, body) | planned M4 |
| Worker/job state (`stuck/worker.nina`, `stuck/lib/stueck_jobs.nina`) | M4.1–M4.2 | `@job_timeout_ms > 0`, `@max_jobs >= 1`, `@poll_ms > 0` | job id/state helpers internal: `require job_id != nil`, `ensure result != nil`; provider/JSON responses: n/e (untrusted, result Hash) | planned M4 |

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
