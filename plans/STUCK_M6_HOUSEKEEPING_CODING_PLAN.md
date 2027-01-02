# Stück M6 — Housekeeping & retention (coding plan + Eiffel/DbC contracts)

**Status:** v1 · 2027-01-02 · branch `Stück`
**Baseline:** M0–M5 complete (`8eedd98`, `1304f7d`). Known gaps from
`docs/stuck.md` §7 / `plans/STUCK_CODING_PLAN.md`:
- snapshot keep-N pruning is documented (D6 default 50) but not implemented;
- expired sessions only cleaned lazily on lookup; rate counters and expired
  preview state are not swept periodically; old finished Studio jobs and
  snippet revision directories accumulate forever;
- no scheduled/one-shot maintenance entry point or admin-triggered cleanup.

## 1. Goal & scope

Ship a small, safe, idempotent **housekeeping/retention** increment:

1. prune old snapshots (keep current + newest N, default 50, min 2);
2. prune old snippet revisions per slug (keep newest N, default 50, plus the
   live revision);
3. remove expired sessions, stale rate counters, expired preview tokens;
4. remove finished Studio job artifacts older than a retention window
   (default 7 days; `0` disables job cleanup), never touching queued/running
   jobs;
5. expose it as a one-shot CLI (`stuck/housekeeping.nina`), an admin API
   endpoint `POST /admin/api/housekeeping`, and systemd service+timer
   templates (`stuck/deploy/stueck-housekeeping.service` / `.timer`);
6. log an audit line with counts and return a JSON summary.

Out of scope (non-claims): automatic snapshot *creation*, revision content
diffing/compaction, job/draft archival elsewhere, DB/VACUUM (file-backed),
`nina` snippets, media, auth-worker offload, WordPress import.

## 2. Decisions (locked)

| Id | Decision |
|---|---|
| **H-D1** | New lib class `StueckHousekeeping` (`stuck/lib/stueck_housekeeping.nina`), entry `stuck/housekeeping.nina`; composed from existing `StueckStore`, `StueckAuth`, `StueckSnippets`, `StueckStudio`. |
| **H-D2** | **Snapshots:** read `state/history` (oldest→newest), always retain `CURRENT`; retain up to `STUECK_SNAPSHOT_KEEP` newest history revisions (default 50, valid 2..10000; invalid ignored). Delete only snapshot directories whose name is a valid `safe_rev` from history and not retained; never touch unknown directories; rewrite `state/history` atomically with retained revs; hold `state/publish.lock` while scanning/pruning to avoid racing publish/snapshot creation; audit `housekeeping`. |
| **H-D3** | **Snippet revisions:** for each valid slug under `snippets/revisions/`, keep the newest `STUECK_SNIPPET_REV_KEEP` numeric revision directories (default 50, valid 1..10000; invalid ignored) and always the live revision from `snippets/<slug>.json`; delete older numeric revision dirs only (never non-numeric/unknown entries). |
| **H-D4** | **Ephemeral state:** sessions use `StueckAuth.cleanup_expired` (delete expired `expires <= now`), rate counters use new `StueckAuth.cleanup_rate_expired` (delete malformed or `now - start >= rate_window_sec`; expose `rate_window_sec` accessor), previews delete `state/previews/*.json` with invalid JSON or `expires <= now`. |
| **H-D5** | **Jobs:** `STUECK_JOB_KEEP_SEC` default `604800` (7 days; valid 0..31536000; `0` disables job cleanup). For valid job ids with `.done` or `.err`, skip if `.req` or `.run` exists; read `finished_at` from `.done`/`.err`; if `finished_at > 0` and `now - finished_at >= keep_sec`, delete that job's `.done/.res/.err/.cancel`. Never delete `.req`/`.run`; skip corrupt/unreadable timestamps. |
| **H-D6** | **Entry points:** `stuck/housekeeping.nina` prints one JSON summary line and exits 0; `POST /admin/api/housekeeping` requires admin session + CSRF + Origin (same middleware as other mutating admin APIs; GET/other → 405) and returns the summary JSON; systemd oneshot service + timer template runs compiled `stueck-housekeeping --contracts=all` daily with `WorkingDirectory=/opt/stueck`, same data root/unit hardening. |
| **H-D7** | **DbC/D13:** `StueckHousekeeping` has scalar class invariants and `require`/`ensure` on trusted internal methods where expressible (`remove_tree`, cleanup counts, `run` result); file/dir names and JSON consumed from state are untrusted-ish and validated in bodies; **no contract checks raw file/JSON contents**, and cleanup failures are non-fatal (best-effort, verified existence). All contracts pure/whitelist, explicit truthiness, no receiver-less calls. |
| **H-D8** | **Idempotence & safety:** a second run deletes nothing (counts 0 for already-cleaned categories); only allowlisted state paths (`snapshots/<safe_rev>`, `snippets/revisions/<slug>/<digits>`, `state/{sessions,rate,previews,jobs}/*`) are touched; `CURRENT` and `history` last entry always survive; `remove_tree` refuses symlink-like/unknown kinds. |
| **H-D9** | **Observability:** summary `{"ok":true,"sessions","rate","previews","jobs","snapshots","snippet_revisions","snapshot_keep","snippet_rev_keep","job_keep_sec","duration_ms"}` and audit line `housekeeping sessions=… rate=… previews=… jobs=… snapshots=… snippet_revisions=…`. No secrets/prompts in logs. |
| **H-D10** | **Tests/docs:** new `tests/run_stuck_housekeeping.sh` added to `make test-stuck`; contract audit sees the new class; add `tests/stuck/contracts/housekeeping_probe.nina` (all/off parity) and `housekeeping_precondition.nina` (rc 13 under all, skipped under off); update `docs/stuck_contracts.md`, `docs/stuck.md` (env/API/retention/deploy timer), `README.md`, `DEVLOG.md`. |

## 3. Eiffel / DbC contract specification

### 3.1 Class invariants — `StueckHousekeeping < StueckUtil`

| Invariant | Clause | Meaning |
|---|---|---|
| `store_present` | `@store != nil` | store composed |
| `auth_present` | `@auth != nil` | auth composed |
| `snippets_present` | `@snippets != nil` | snippets composed |
| `studio_present` | `@studio != nil` | studio composed |
| `snapshot_keep_min` | `@snapshot_keep >= 2` | never prune current/previous-only set |
| `snippet_rev_keep_min` | `@snippet_rev_keep >= 1` | always keep at least one revision |
| `job_keep_non_negative` | `@job_keep_sec >= 0` | 0 disables job cleanup |

`StueckAuth` additional scalar invariant unchanged; new methods:
- `rate_window_sec`: `require` none, `ensure result > 0` (returns `@rate_window_sec`).
- `cleanup_rate_expired`: `ensure result >= 0` (count deleted).

### 3.2 Method contracts — `StueckHousekeeping`

Legend: **clause** = executed `require`/`ensure`; **n/e** = documented
`# contract: not expressible (<reason>)` with body validation (checked by
`tests/run_stuck_contracts.sh` coverage audit).

| Method | Requires | Ensures | Notes |
|---|---|---|---|
| `initialize(store, auth, snippets, studio)` | n/e (env/config parsing; bounds clamped in body) | — | parses `STUECK_SNAPSHOT_KEEP`, `STUECK_SNIPPET_REV_KEEP`, `STUECK_JOB_KEEP_SEC` |
| `snapshot_keep`, `snippet_rev_keep`, `job_keep_sec` | n/e (accessors) | — | scalar config (covered by invariants) |
| `remove_tree(path)` | `path_not_nil: path != nil` | `result == true \|\| result == false` | recursive file/empty-dir removal; returns false for missing/unsupported; internal paths only |
| `cleanup_sessions` | n/e (reads session files/JSON in body) | `result >= 0` | delegates `@auth.cleanup_expired()` |
| `cleanup_rate` | n/e (reads rate files/JSON in body) | `result >= 0` | delegates `@auth.cleanup_rate_expired()` |
| `cleanup_previews` | n/e (reads preview files/JSON in body) | `result >= 0` | deletes invalid/expired preview JSON |
| `cleanup_jobs` | n/e (scans jobs dir, reads `.done/.err` JSON in body) | `result >= 0` | retention/cutoff rules H-D5 |
| `cleanup_snippet_revisions` | n/e (scans revision dirs, validates slugs/digits in body) | `result >= 0` | retention H-D3 |
| `prune_snapshots` | n/e (scans history/snapshot dirs, validates revs in body) | `result >= 0` | retention H-D2 under `publish.lock` |
| `run` | n/e (orchestrates I/O cleanup) | `result != nil` | returns summary Hash, audits `housekeeping` |

### 3.3 Untrusted / state-file boundary (never contracted)

History lines, snapshot/snippet directory names (validated with
`safe_rev`/`u_valid_slug`/`u_digits`), session/rate/preview/job JSON fields
(`expires`, `start`, `finished_at`), job/path symlink kinds. Corrupt or
unreadable entries are skipped/removed safely in the body; no contract
clauses on file contents or existence.

## 4. Implementation tasks

| Task | Files | Acceptance |
|---|---|---|
| **H1 class + CLI** | `stuck/lib/stueck_housekeeping.nina`, `stuck/housekeeping.nina` | class with contracts; CLI prints JSON summary, `--contracts=all` compatible |
| **H2 auth helpers** | `stuck/lib/stueck_auth.nina` | `rate_window_sec` + `cleanup_rate_expired` with contracts |
| **H3 server/admin endpoint** | `stuck/lib/stueck_app.nina`, `stuck/server.nina` | `POST /admin/api/housekeeping` auth/CSRF/Origin + 405; app wires `@housekeeping` |
| **H4 deploy timer** | `stuck/deploy/stueck-housekeeping.service`, `.timer`, docs | oneshot compiled `--contracts=all`, daily timer, env note |
| **H5 tests** | `tests/run_stuck_housekeeping.sh`, `tests/stuck/contracts/housekeeping_*.nina`, `Makefile`, `tests/run_stuck_contracts.sh` if needed | snapshots/snippet revisions/jobs/rate/preview/session cleanup, idempotence, API auth/CSRF, compiled CLI, all/off probe + precondition, audit; added to `make test-stuck` |
| **H6 docs** | `docs/stuck_contracts.md`, `docs/stuck.md`, `README.md`, `DEVLOG.md` | coverage row, env vars, API route, deploy timer, retention/non-claims, test gate |

## 5. Test matrix (`tests/run_stuck_housekeeping.sh`)

1. Seed site, start server (`STUECK_SNAPSHOT_KEEP=3`, `STUECK_SNIPPET_REV_KEEP=2`, `STUECK_JOB_KEEP_SEC=1`), login admin.
2. Create 5 snapshot revisions (initial + 4 publishes), 4 snippet revisions for one snippet (`keep 2`).
3. Seed expired + valid session, old + recent rate counters, expired + valid previews, old/recent/queued job files.
4. Unauthenticated POST → 401; missing CSRF → 403; GET → 405.
5. `POST /admin/api/housekeeping` with CSRF → `ok:true`; verify counts, snapshot dirs = 3 (including CURRENT), history trimmed, current page still serves, rollback to previous kept snapshot works; snippet revisions dirs = newest 2 + live survives; expired session/rate/preview removed, valid kept; old job artifacts removed, queued `.req` + recent `.done/.res` kept; audit contains `housekeeping`.
6. Second run idempotent: all cleanup counts 0.
7. Run compiled `stuck/housekeeping.nina --contracts=all` on scratch copy → JSON + exit 0; probe all/off outputs identical; precondition fixture rc13/all, skip/off.
8. Existing gates (`make test-stuck`, TLS gate, `make test`, check-alloc, asan, Regal) remain green.

## 6. Non-claims

- No automatic scheduling inside the server/worker itself; operator enables the
  systemd timer (or calls the API/CLI).
- Finished job artifacts older than retention are deleted, not archived;
  drafts/workspaces and audit/usage/quota history are not pruned in M6.
- Snippet revisions are pruned only per slug; deleted snippets' revision
  directories are pruned by the same numeric rule (slug dirs still present).
- Snapshot pruning trims `state/history`; explicit rollback to a pruned rev id
  returns no-op as before (current snapshot always remains).
