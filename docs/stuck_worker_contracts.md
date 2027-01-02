# Stück Studio Worker MVP — Eiffel / DbC Contract Specification

**Status:** v1 (implemented & audited) · 2026-12-31 · branch `Stück`
**Scope:** `StueckWorker` (`stuck/lib/stueck_worker.nina`, entry
`stuck/worker.nina`) and its job/provider boundary with `StueckStudio`
(`stuck/lib/stueck_studio.nina`); complements `docs/stuck_contracts.md`
(D13 policy) without changing it.
**Locked MVP constraints:** no streaming/SSE; no queue leases beyond atomic
`rename(req, run)` + stale recovery; production supervisor `Restart=always`;
real HTTPS provider calls need the TLS build (`NINA78_TLS=1`); mock fixture
mode is the test transport.

## 1. Contract philosophy (D13 applied to a worker process)

- Contracts assert **internal programmer invariants** (state/config bounds,
  internal argument presence, completion postconditions), never untrusted
  data. Job files written by an admin/worker (`req`/`run`), provider JSON,
  HTTP bodies, API keys and paths are validated in method bodies and turned
  into `.err` files or Hash error results.
- Clauses use only the pure whitelist (`self`, params, `@ivars`, `result`,
  literals, unary/binary operators, `length`/`size`); no calls, locals,
  allocation or side effects.
- Truthiness is explicit (`@max_jobs >= 0`, `result == true`, `result != nil`).
- **Failure containment:** a failed contract destroys the worker process
  (exit 13 `SP_ERR_PRECONDITION`, 14 `SP_ERR_POSTCONDITION`, 15
  `SP_ERR_INVARIANT`). The worker is an isolated process: the supervisor
  (`stuck/deploy/stueck-worker.service`, `Restart=always`) restarts it.
  The in-flight `.run` is then recovered by stale recovery (or `.res`
  promotion) on a later start. Server actors never run worker code.
- Compiled worker must be launched with `--contracts=all` (D13/LIM-046);
  tests verify interpreter/compiled all/off parity and negative fixtures.

## 2. Class invariants — `StueckWorker`

| Invariant | Clause | Meaning |
|---|---|---|
| `store_present` | `@store != nil` | composed store exists |
| `studio_present` | `@studio != nil` | composed Studio/job protocol exists |
| `limits_positive` | `@timeout_ms > 0 && @stale_sec > 0 && @max_jobs >= 0 && @max_context_bytes > 0` | bounded config after env parsing |
| `stale_after_timeout` | `@stale_sec * 1000 > @timeout_ms` | stale recovery window always strictly exceeds a job's wall-clock timeout (init clamps `stale_sec = timeout_ms/1000 + 2` when env is smaller) |
| `mock_delay_non_negative` | `@mock_delay_ms >= 0` | mock delay is a non-negative duration |

`@min`/`@max` context/prompt bounds live in `StueckStudio` invariants; job
file paths/ids are validated with `StueckStudio.u_valid_job_id`.

## 3. Method contracts — `StueckWorker`

Legend: **clause** = executed `require`/`ensure`; **n/e** = documented
`# contract: not expressible (<reason>)` immediately above the method with
body validation. Every `def` is covered by the automated audit in
`tests/run_stuck_contracts.sh`.

| Method | Requires | Ensures | Notes |
|---|---|---|---|
| `initialize(store, studio)` | n/e (env/config parsing; bounds in body) | — | parses `STUECK_WORKER_*`, mock, provider env; clamps stale window |
| `jobs_dir`, `studio_dir`, `job_path` | n/e (internal paths) | — | delegated to Studio |
| `log_line(action, detail)` | n/e (audit I/O) | — | delegates `audit_file` (sanitized) |
| `write_json(path, doc)` | `doc != nil` | `result != nil` | atomic temp+rename JSON write (`doc` is trusted internal value; raw provider/job data is not passed directly) |
| `check_cancel(id)` | `id != nil` | `result == true \|\| result == false` | checks `.cancel` marker existence |
| `recover_stale` | n/e (scans job dir, reads run/res/err/done files) | — | promotes valid `.res` without `.done`; uses `claimed_at` else `created_at`; writes `.err` on cancel/stale/invalid |
| `finish_error(id, error, detail, started_ms)` | `id != nil && error != nil && detail != nil && started_ms >= 0` | `result == true` | writes `.err` atomically, removes `.run`, logs; error/detail are internal codes, not raw secrets |
| `finish_done(id, res_doc, started_ms)` | `id != nil && res_doc != nil && started_ms >= 0` | `result == true` | writes `.res` atomically, then `.done` last, removes `.run`, records usage, logs |
| `record_usage(res_doc)` | `res_doc != nil` | `result == true` | locked daily jobs/requests/token counter |
| `build_context` | n/e (reads snapshot/snippets, bounds in body) | `result != nil` | ≤ 12 KiB site data only (pages/templates/snippet metadata); excludes `state/`, sessions, config, password hash, API key |
| `build_provider_payload(req)` | `req != nil` | `result != nil` | OpenAI-compatible non-streaming `{model,messages,stream:false}`; delimited `<site_context>`, bounded previous turns + prompt |
| `strip_fence(text)` | `text != nil` | `result != nil` | removes optional markdown ```json fence; untrusted provider text only used after body trims |
| `extract_patch(doc)` | n/e (provider JSON untrusted) | — | validates basic patch shape; allowlist/size validation happens in Studio `normalize_patch` at apply/publish |
| `call_provider(id, req, deadline)` | n/e (mock file/HTTP provider untrusted; deadline/job id internal) | — | mock fixture mode; W1 `http_request` HTTP(S) JSON; TLS build required for `https`; no streaming; API key only in request header |
| `wait_delay(id, delay_ms, deadline)` | `id != nil && delay_ms >= 0 && deadline >= 0` | `result != nil` | bounded sleep stepping 25 ms; checks cancel/timeout between steps |
| `process_job(id)` | `id != nil` | `result == true \|\| result == false` | reads `.run`, checks cancel/timeout, calls provider, extracts patch, writes `.res`/`.done` or `.err`; returns true |
| `process_one` | n/e (scans job dir; atomic rename claim) | — | rewrites `.run` with `claimed_at` immediately after claim; one job per call |
| `run` | n/e (service loop; env/once/max jobs) | — | recover stale then loop; once/max_jobs support tests and supervisor clean-exit |

### Untrusted boundary (never contracted)

`extract_patch` provider doc, mock fixture file contents, HTTP response
status/body/errors, `.req`/`.run` raw JSON, job paths from disk, prompt and
conversation content, site page/template/snippet contents embedded in
context, API key/CA path env. These are read/parsed in bodies, bounded, and
mapped to `.err` codes (`bad_provider_response`, `bad_patch_json`,
`bad_patch_shape`, `provider_error`, `provider_http`, `provider_unconfigured`,
`timeout`, `cancelled`, `mock_unavailable`, `bad_request`) or `.res` patch
data later rejected by Studio apply validation.

## 4. Job-protocol postconditions (file-level contracts)

| Event | Postcondition |
|---|---|
| Claim | exactly one worker succeeds `rename(.req → .run)`; loser sees `false` and skips; winner rewrites `.run` atomically with `claimed_at=time_now()` |
| Success | `.res` (JSON result) is atomically complete before `.done` exists; `.done` written last; `.run` removed; usage recorded; worker log has `job_done` |
| Failure | `.err` JSON `{ok:false,error,detail,...}` written; `.run` removed; worker log has `job_error`; no `.done` |
| Cancel | `.cancel` marker checked before provider, during mock delay, after provider; yields `.err` error `cancelled` and status `cancelled`; already finished jobs are not modified |
| Timeout | wall-clock deadline enforced by mock wait + `http_request` timeout + post-provider check; yields `.err` error `timeout` |
| Crash after `.res`, before `.done` | next worker start sees `.run` + valid `.res`, writes `.done` (`recovered:true`), removes `.run`, records usage, logs `job_res_recovered`; result is never re-executed |
| Stale `.run` (no `.res`) | on worker start, if `.cancel` → `.err cancelled`; else if `now - (claimed_at or created_at) > stale_sec` → `.err stale_run_recovered`; unreadable run → `.err stale_run_recovered` |
| `.done` without `.res` | `job_status` returns `status:"error"`, `result.error:"missing_res"` (never `done`/`queued`) |

## 5. Provider adapter contract (MVP)

- **Request:** `POST STUECK_AI_BASE_URL` with JSON `{model, messages:
  [system,user], stream:false}`, `Content-Type: application/json`, optional
  `Authorization: Bearer <STUECK_AI_API_KEY>` when key is non-empty. No
  streaming/SSE, no retries, no tool calls.
- **TLS boundary:** `https://` URLs require the TLS build (`NINA78_TLS=1`,
  certificate verification, optional `NINA78_HTTP_CA`). On a non-TLS build
  HTTPS calls fail as `provider_error` (`detail` transport error); no
  plaintext fallback. Tests use mock fixtures, no external network.
- **Mock mode:** when `STUECK_AI_MOCK_FILE` (or `STUECK_AI_MOCK`) is non-empty,
  read fixture JSON (`direct patch`, `{"patch":...}`, or
  `choices[0].message.content` JSON with optional code fence); optional
  `STUECK_AI_MOCK_DELAY_MS` exercises timeout/cancel; mock usage tokens are
  recorded in `.res.meta.usage`.
- **Response normalization:** `.res = {ok:true, summary, operations,
  meta:{job_id, provider, model, usage:{prompt_tokens,completion_tokens,
  total_tokens}, prompt_chars, response_chars, duration_ms}}`.
- **Secrecy:** API key is only placed in the request header in
  `call_provider`; never written to `.req`, `.res`, `.err`, worker/audit logs
  or admin poll responses.

## 6. Failure containment & supervisor contract

- Worker is a standalone process (`stuck/worker.nina`, compiled
  `stueck-worker`) with no shared memory with the admin server. Contract
  failure/crash exits the process; it cannot crash `stueck` server actors.
- Production supervisor: `stuck/deploy/stueck-worker.service`:
  `WorkingDirectory=/opt/stueck` (required NINA libs are read from cwd),
  `EnvironmentFile=/etc/stueck/stueck-worker.env`,
  `ExecStart=/opt/stueck/stueck-worker --contracts=all`,
  `Restart=always`, `RestartSec=2`, `StartLimitIntervalSec=0`, hardening
  (`NoNewPrivileges`, `ProtectSystem=strict`, `ReadWritePaths=/var/lib/stueck`).
- Supervisor restart alone does not immediately steal active `.run` files:
  stale recovery waits for `STUECK_WORKER_STALE_SEC` (strictly > timeout) and
  uses `claimed_at`, preventing queue-wait age from causing false staleness.
- Optional `STUECK_WORKER_MAX_JOBS=N` clean exit bounds NINA arena growth;
  `Restart=always` restarts even after clean exit. `STUECK_WORKER_ONCE=1` is
  for tests/one-shot cron-style runs.

## 7. Tests / audit coverage

| Test | File | What it proves |
|---|---|---|
| Contract coverage audit | `tests/run_stuck_contracts.sh` | every `def` in `stuck/lib/*.nina` (incl. `StueckStudio`, `StueckWorker`) has a clause or `# contract: not expressible` |
| Positive parity probe | `tests/stuck/contracts/studio_probe.nina` in `tests/run_stuck_studio.sh` | interpreter & compiled `--contracts=all/off` identical outputs; path/patch validation, quota helper, worker cancel/patch/fence/context/payload (`stream:false`, delimited context, previous turn, secret markers absent) |
| Negative worker precondition | `tests/stuck/contracts/worker_precondition.nina` | `write_json(path, nil)` fails 13 `SP_ERR_PRECONDITION` under `all`, skipped under `off` |
| Failures containment / invalid client input | `tests/run_stuck_studio.sh` | malformed prompt/JSON/job id/paths/provider responses become 4xx/.err; interpreter main server runs contracts `all` without crashes; worker errors/timeout/cancel/stale recovery/res promotion; compiled worker `--contracts=all` smoke; API key absence in results/logs |
| TLS provider gate | `tests/run_stuck_tls.sh` (`make test-stuck-tls`) | compiled worker `--contracts=all` with `NINA78_TLS=1` against local HTTPS mock provider: Bearer/model/`stream:false`/delimited context, `.res` provider/usage, API key absent from state/logs, untrusted CA rejected with tls detail (provider never hit), non-TLS build returns `provider_error` (no plaintext fallback) |
| Recovery regression cases | `tests/run_stuck_studio.sh` | `.res`-without-`.done` promoted done; fresh `claimed_at` not stale; old/unreadable `.run` → `stale_run_recovered`; `.done` without `.res` → `missing_res`; stale < timeout clamped (`stale_sec=3` for timeout 1000 ms) |

**Residual non-claims:** no streaming/SSE, no queue lease/visibility
timeout/heartbeat, no provider retries, no distributed lock beyond atomic
rename + stale recovery, no in-worker isolation of provider parse (worker
process isolation only), no external-network provider test (local HTTPS mock
covers the TLS build in `tests/run_stuck_tls.sh`), no media upload/PHP/WP/
multi-tenant.
