# Stück Studio Worker MVP — Coding Plan

**Status:** implementation plan v1 · 2026-12-31 · branch `Stück`
**Discovery:** `STUCK_WORKER_MVP_DISCOVERY.md`
**Contract specification:** `docs/stuck_worker_contracts.md`
**Scope constraints (locked):** no streaming/SSE; no queue leases beyond
atomic `rename(req, run)` + stale `.run` recovery; production relies on
supervisor `Restart=always`; real `https://` provider calls require the
NINA-78 TLS build; tests use deterministic mock fixture mode (no external
network).

## 1. Locked decisions

| ID | Decision |
|---|---|
| W-D1 | Job protocol stays file-based `state/jobs/<job_id>.{req,run,res,done,err,cancel}`; no broker/DB. |
| W-D2 | Claim is atomic `rename(.req, .run)`; after claim, `.run` is rewritten atomically with `claimed_at` epoch seconds; stale recovery uses `claimed_at` first, then `created_at`. |
| W-D3 | Stale window invariant: `STUECK_WORKER_STALE_SEC * 1000 > STUECK_WORKER_TIMEOUT_MS`; init clamps stale seconds to `timeout_ms/1000 + 2` if env is smaller. |
| W-D4 | Completion order: atomic `.res`, then `.done` last; recovery promotes valid `.res` without `.done` to `.done` and records usage; invalid/missing `.res` with `.done` yields `status:error / missing_res`. |
| W-D5 | Provider adapter is W1: in-process `http_request` (non-streaming JSON); `https://` requires `NINA78_TLS=1`; no sidecar. Mock fixture mode (`STUECK_AI_MOCK_FILE`/`STUECK_AI_MOCK`) is used by all tests. |
| W-D6 | No provider retries/streaming/tool calls; errors become `.err`; admin resubmits a new job. |
| W-D7 | Worker crash/contract failure/arena exhaustion is contained by process isolation; supervisor unit uses `ExecStart=... --contracts=all`, `Restart=always`, `WorkingDirectory` serving required NINA libs, env file; optional `STUECK_WORKER_MAX_JOBS` periodic clean exit. |
| W-D8 | Eiffel/DbC (D13): contracts on class scalar invariants and trusted internal methods only, pure whitelist clauses; provider responses/job file bodies are untrusted and validated in the method body with `.err`/Hash results. |
| W-D9 | No secret leakage: API key never written to `.req`/`.res`/`.err`/logs/audit; site context includes only snapshot pages/templates + snippet metadata, capped 12 KiB, delimited as untrusted data. |

## 2. Tasks

| Task | Files | Content / acceptance |
|---|---|---|
| **W1 State-machine robustness** | `stuck/lib/stueck_worker.nina`, `stuck/lib/stueck_studio.nina` | `claimed_at` on claim; stale recovery uses claimed_at fallback created_at; `.res` promotion recovery; `.done` without `.res` → `error/missing_res`; stale/timeout invariant + clamp; tests for all four cases (including fresh `claimed_at` not recovered, old `claimed_at` recovered, `res` without `done` promoted done, `done` without `res` error) |
| **W2 Eiffel contracts + audit** | `stuck/lib/stueck_worker.nina`, `docs/stuck_worker_contracts.md`, `docs/stuck_contracts.md`, `tests/stuck/contracts/studio_probe.nina`, `tests/stuck/contracts/worker_precondition.nina` | invariants `store_present`, `studio_present`, `limits_positive`, `stale_after_timeout`, `mock_delay_non_negative`; clauses on `write_json`, `check_cancel`, `finish_error`, `finish_done`, `record_usage`, `build_context`, `build_provider_payload`, `strip_fence`, `wait_delay`, `process_job`; all other methods documented `# contract: not expressible (...)`; positive probe parity interpreter + compiled all/off; `worker_precondition` fails 13 under all and is skipped under off; coverage audit green |
| **W3 Provider/mock/TLS boundaries** | `stuck/lib/stueck_worker.nina`, `tests/run_stuck_studio.sh`, `docs/stuck.md`, `docs/stuck_worker_contracts.md` | probe asserts `stream:false`, delimited `<site_context>`, previous turns included, session/password-hash markers excluded; compiled worker test with `STUECK_AI_API_KEY` asserts no secret in state/res/log; docs record TLS build requirement and mock fixture test mode; no external network in tests |
| **W4 Supervisor/deploy template** | `stuck/deploy/stueck-worker.service`, `stuck/deploy/stueck-worker.env.example`, `docs/stuck.md` | systemd unit: `WorkingDirectory=/opt/stueck`, `EnvironmentFile=/etc/stueck/stueck-worker.env`, `ExecStart=/opt/stueck/stueck-worker --contracts=all`, `Restart=always`, `RestartSec=2`, hardening (`NoNewPrivileges`, `PrivateTmp`, `ProtectSystem=strict`, `ReadWritePaths` data dir), documented env (`STUECK_DATA`, provider vars, timeout/stale/max jobs/poll, `NINA78_HTTP_CA`) and backup/supervisor notes |
| **W5 Tests/docs/commit** | `tests/run_stuck_studio.sh`, `docs/stuck.md`, `docs/stuck_contracts.md`, `README.md`, `DEVLOG.md`, `STUCK_WORKER_MVP_DISCOVERY.md`, `plans/STUCK_WORKER_MVP_CODING_PLAN.md` | extend M4 studio gate with worker recovery/contract/secret assertions; update coverage table + docs; commit/push `origin/Stück`; clean tree; restore `tests/golden/tmp_ghist.ngb.ghist` if touched |

## 3. Test / gate matrix

| Gate | Command | Expected |
|---|---|---|
| Studio + worker MVP gate | `sh tests/run_stuck_studio.sh` | `STUCK STUDIO: TOUT OK` (includes new recovery/contract/secret checks) |
| Contract audit/parity | `sh tests/run_stuck_contracts.sh` | `STUCK CONTRACTS: TOUT OK` |
| M2/M3 regressions | `sh tests/run_stuck_core.sh`, `sh tests/run_stuck_snippets.sh` | `TOUT OK` |
| Language/runtime gates | `make test`, `make check-alloc`, `make test-asan` | OK |
| Legacy Regal | `sh tests/run_regal.sh`, `sh tests/run_regal_mvc.sh`, `sh tests/run_regal_ka.sh` | `TOUT OK` |
| Deploy template review | `stuck/deploy/stueck-worker.service` | `--contracts=all`, `Restart=always`, `WorkingDirectory`, env file, no secret in file |

## 4. Exit criteria

- Worker MVP state machine recovers `.res`-before-`.done` crashes, protects
  active runs via `claimed_at`, clamps stale window above timeout, and reports
  `done`-without-`.res` as an error.
- `StueckWorker` contracts are documented, audited, positive/negative tested
  (all/off parity, compiled `--contracts=all` worker smoke), with untrusted
  provider data excluded from clauses.
- Supervisor unit and env template are committed; docs record the Restart=always
  model, TLS-build requirement for real HTTPS provider calls, and mock fixture
  test transport; non-claims (no streaming/SSE, no leases/retries) explicit.
- Working tree clean; branch pushed to `origin/Stück`.
