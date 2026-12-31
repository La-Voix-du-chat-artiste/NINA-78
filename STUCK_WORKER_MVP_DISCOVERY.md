# Stück Studio Worker MVP — Discovery

**Status:** discovery completed 2026-12-31 · branch `Stück` · base commit
`1cb6075` (M4 Stück Studio) · implementation follows in this increment.
**Scope:** `Stück Studio worker MVP` (`stuck/worker.nina`,
`stuck/lib/stueck_worker.nina`, `stuck/lib/stueck_studio.nina` job protocol).
**Reference model:** Base44-like chat builder; no Base44 runtime/code.
**Locked product constraints (from request):**
- **No streaming / no SSE** — provider responses are one JSON document.
- **No queue leases beyond atomic `rename(req, run)` + stale `.run`
  recovery** — no broker, no visibility-timeout lease table, no worker
  heartbeat protocol.
- **Production relies on a supervisor with `Restart=always`** — a worker
  crash (including a contract failure or arena exhaustion) is contained by
  process isolation and restarted by the supervisor.
- **Real HTTPS provider calls require the NINA-78 TLS build** (`NINA78_TLS=1`);
  **mock fixture mode is what tests use** (no external network).

## 1. Current implementation evidence (M4 baseline)

| Area | Files / methods | Observed behaviour |
|---|---|---|
| Entry point | `stuck/worker.nina` | top-level requires (`util`, `store`, `snippets`, `pages`, `studio`, `worker`), reads `STUECK_DATA` (default `./site`), initialises store (`init_store`), constructs `StueckPages`, `StueckSnippets`, `StueckStudio`, `StueckWorker`, calls `worker.run()` |
| Job protocol | `StueckStudio.create_job`, `job_status`, `cancel_job`, `StueckWorker.process_one`, `process_job`, `finish_done`, `finish_error` | files under `state/jobs/`: `.req`, `.run`, `.res`, `.done`, `.err`, `.cancel`; claim = `rename(req, run)`; result = atomic `.res` then `.done` marker; errors = `.err`; status poll derives queued/running/done/error/cancelled |
| Queue/worker model | `StueckWorker.run` | single-process loop; `STUECK_WORKER_ONCE=1` drains pending jobs and exits; `STUECK_WORKER_MAX_JOBS=N` exits after N; `STUECK_WORKER_POLL_MS` idle sleep via bounded `sleep_ms`; no streaming/leases |
| Stale recovery | `StueckWorker.recover_stale` | scans `*.run` on start; writes `.err` (`cancelled` or `stale_run_recovered`) when run is older than `STUECK_WORKER_STALE_SEC` |
| Provider adapter | `build_context`, `build_provider_payload`, `call_provider`, `extract_patch`, `strip_fence` | mock fixture mode (`STUECK_AI_MOCK_FILE`/`STUECK_AI_MOCK`) or non-streaming OpenAI-compatible HTTP `POST` via `http_request` (`STUECK_AI_BASE_URL`, `STUECK_AI_MODEL`, `STUECK_AI_API_KEY`, timeout from job deadline); URL `https://` needs TLS build; response shapes: direct patch, `{"patch":...}`, `choices[0].message.content` JSON (optional code fence) |
| Budget/safety | env parsing + `call_provider` | prompt/conversation validation in server (`create_job`), site context capped 12 KiB (pages/templates/snippets only, no `state/`, sessions, config, password hash, API key), usage tokens in `.res.meta` + `state/studio/usage/day-<n>.json`, `state/studio/worker.log` |
| Tests | `tests/run_stuck_studio.sh`, `tests/stuck/mock_provider/*.json`, `tests/stuck/contracts/studio_probe.nina` | mock end-to-end flow, errors/timeout/unconfigured/stale recovery, compiled worker `--contracts=all`, contract probe parity, secret/context probes |

## 2. Findings and gaps fixed by this increment

| ID | Finding | Risk | Fix |
|---|---|---|---|
| W-F1 | `recover_stale` used `.req`'s `created_at` (queue enqueue time) to judge `.run` age; a job queued longer than `stale_sec` looked stale immediately after claim, and a second worker start could overwrite an active job with `.err` | active job loss under supervisor restart/second worker | after atomic rename, worker atomically rewrites `.run` with `claimed_at`; recovery uses `claimed_at` falling back to `created_at` |
| W-F2 | Crash between atomic `.res` write and `.done` marker left a completed result unpromoted (poll saw `running` or later stale `.err`) | lost completed job / duplicate work | `recover_stale` promotes a valid `.res` without `.done` to `.done`, removes `.run`, records usage, logs `job_res_recovered`; invalid `.res` becomes `stale_run_recovered` |
| W-F3 | `.done` without `.res` fell through status derivation | poll could report queued/running or wrong error | `job_status` now returns `status:"error", result.error:"missing_res"` for a `.done` without `.res` |
| W-F4 | `STUECK_WORKER_STALE_SEC` could be ≤ job timeout, letting stale recovery race an active provider call | active job marked stale | worker invariant `@stale_sec * 1000 > @timeout_ms`; init clamps `stale_sec = timeout_ms/1000 + 2` when needed |
| W-F5 | Contract coverage on `StueckWorker` was minimal (invariants + `write_json` only) | internal programmer errors not caught early; D13 audit thin | added pure-whitelist clauses on trusted internal methods (`check_cancel`, `finish_error`, `finish_done`, `record_usage`, `build_context`, `build_provider_payload`, `strip_fence`, `wait_delay`, `process_job`); untrusted/provider methods remain documented n/e; worker probe + negative precondition fixture |
| W-F6 | Supervisor assumption was documented in prose only; no service template | production restart contract not operationalized | added `stuck/deploy/stueck-worker.service` (`ExecStart=... --contracts=all`, `Restart=always`, `WorkingDirectory` runtime root, env file, hardening) + `stuck-worker.env.example` |
| W-F7 | Tests did not assert API key non-leakage or context segregation from `state/` secrets | secret leak regression risk | extended worker probe (context excludes session/hash markers, payload has `stream:false`, delimited `<site_context>`) and compiled-worker test with `STUECK_AI_API_KEY` checks state/res/log contain no secret |

## 3. Explicit non-claims / limits of the MVP

- **No streaming/SSE**, no token-by-token output, no partial patch streaming; one final JSON response per job.
- **No queue leases/visibility timeout/heartbeat**; claim is atomic `rename(req, run)`, stale recovery is best-effort on worker start, not a distributed lock service. Multi-worker safety relies on POSIX rename and stale window > timeout.
- **Supervisor is the crash-recovery mechanism**: worker is intentionally a single process; contract failure/arena exhaustion exits the process and `Restart=always` starts it again. There is no in-process catch of contract failures.
- **Provider network path**: non-streaming OpenAI-compatible HTTP only (`W1`: builtin `http_request` + TLS build; no `W2` Python sidecar). Without `NINA78_TLS=1`, `https://` provider calls cannot complete (error result `provider_error`); tests use mock fixture files and no external network. Local mock HTTP/TLS provider test is optional/M5.
- **No provider retries** in worker MVP: provider/HTTP error becomes `.err`; admin resubmits a new job. No multi-provider routing/tool calls/images.
- **Memory/lifetime**: NINA top-level evaluation arena is not reset per loop iteration; long-running workers should use supervisor restart (optionally `STUECK_WORKER_MAX_JOBS=N` to exit cleanly periodically; `Restart=always` restarts on clean exit too).
- **Stale recovery is startup-scan only**; a crashed `.run` is not reclaimed until the next worker start and only after stale threshold. `STUECK_WORKER_STALE_SEC` default 300 s.
- **Provider patch allowlist/size validation is enforced at apply/publish**, not in the worker (worker only checks patch shape); malicious provider paths are rejected by `StueckStudio.normalize_patch` and never touch live/draft files.
- **No streaming/queues UI**: polling `GET /admin/api/studio/jobs/<id>` is the only progress channel.

## 4. Decisions recorded for implementation

- **D-W1** Job result/error files remain raw JSON pass-through (`.res` structured result, `.err` error envelope, `.done` marker).
- **D-W2** `claimed_at` rewrite happens immediately after successful `rename(req, run)`; recovery prefers `claimed_at`.
- **D-W3** Valid `.res` without `.done` is promoted on recovery; never re-run a completed provider call.
- **D-W4** Worker contract clauses only on trusted internal values; no precondition on provider JSON/job-file raw fields (validated in bodies and returned as `.err`).
- **D-W5** Provider transport is W1 (`http_request`); TLS build required for `https`; mock fixtures are the default test transport.
- **D-W6** Supervisor template uses `--contracts=all` (D13/ LIM-046) and `Restart=always`.
