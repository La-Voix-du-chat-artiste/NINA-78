# NINAPS review report — ./examples/ninaps vs plans/NINAPS_CODING_PLAN.md

Reviewer: main agent, pass 3 (full rewrite by the new model). All seven gates
green at review time: `tests/run_ninaps_imap.sh` (N0), `run_ninaps_n3.sh`
(PASS 35 checks), `run_ninaps_smtp.sh` (PASS 7 + 8), `run_ninaps_fetch.sh`
(PASS 9), `run_ninaps_admin.sh`, `run_ninaps_supervision.sh`,
`run_ninaps_writeback.sh` (new — FlagWrite drain). `make` clean.
17 files, ~8 150 lines under `examples/ninaps/` (was ~4 600).

## 🔴 Critical (security / correctness)

1. **Plaintext passwords at rest** — *fixed (N4, kept from pass 2)*.
   Client passwords PBKDF2 (600k iters, `hash_password`/`verify_password`),
   upstream credentials AES-256-GCM under `NIMAPS_SECRET_KEY` (env).
   `mailbox add` refuses to persist an upstream password without the key;
   `cmd_login` verifies the hash with a loudly-flagged plaintext fallback for
   fixture-seeded DBs; `doctor` reports per-mailbox hash status. Honest
   limits: hash still runs on the event loop (~2.1 s/login, worker pool
   deferred); plaintext fallback exists for fixtures.
2. **Durability on write paths** — *fixed*. `Store` persists
   (graph.checkpoint + property.save) on every write verb; SMTP sends `250`
   only after `commit_data` persists (PRD core pin).
3. **Literal `{n}` support** — *fixed for real this pass*. `process_line`
   detects a trailing `{n}`, sends `+ Ready for literal data`, reads exactly
   n bytes, and **APPEND is implemented** (`cmd_append`, 26 MB cap,
   `OK [APPENDUID …]`). No more drain+BAD.
4. **EXAMINE read-only** — *fixed*. `@read_only` checked in STORE, EXPUNGE,
   CLOSE, CREATE, DELETE, RENAME, COPY.

## 🟠 Major (gaps vs the coding plan)

5. **MIME/RFC 5322 parser** — *much improved*. `mime_parse.nina` now does
   header unfolding, full address lists, RFC 2047 **Q and B** decode (base64
   table in pure Nina via `char_by_code`), Content-Type charset/boundary, flat
   body. `to_upper` is available (C builtin), so header matching is
   case-insensitive. Remaining: flat body structure, not a nested MIME tree;
   FETCH rendering unchanged (FLAGS/INTERNALDATE/ENVELOPE).
6. **SEARCH** — *nearly full RFC 3501 §6.4.4*: ALL, ANSWERED/UNANSWERED,
   DELETED/UNDELETED, DRAFT/UNDRAFT, FLAGGED/UNFLAGGED, KEYWORD/UNKEYWORD,
   NEW/OLD/RECENT, SEEN/UNSEEN, BEFORE/ON/SINCE, SENTBEFORE/SENTON/SENTSINCE,
   FROM/TO/CC/BCC/SUBJECT, BODY, TEXT, HEADER, LARGER/SMALLER, NOT, OR,
   parenthesized lists, CHARSET (US-ASCII/UTF-8, else `NO [BADCHARSET]`),
   bare sequence-sets. Honest limit: quoted values with spaces still
   fragile in the tokenizer.
7. **IDLE** — still disk-polling per session (`tcp_poll` + store reload);
   `+ idling` once, untagged EXISTS on change, tagged `OK IDLE terminated` on
   the 29-min cadence. **No cross-session fan-out** (STORE does not echo to
   other SELECTed sessions) — the PRD §7.8 gap remains.
8. **DbC contracts nearly absent** — plan §0 mandated contracts per method;
   only 4 `require`s exist (fixture + store). ImapSession/SmtpSession/Fetcher
   have none. Largest remaining cross-cutting gap.
9. **N4 honest gaps** — sessions stay in-process (only fetchers are forked;
   no heartbeat/deadline for IMAP/SMTP accept loops); admin server has no TLS
   (localhost posture) and no constant-time token compare; `rl:` entries
   persist (bounded by distinct source IPs); hash worker pool deferred;
   `SP_FORK_MAX`=64 caps live forked children.

## 🟡 Minor

10. N3 gate check count dropped 45 → 35 (checker rewritten; coverage moved into
    the wider SEARCH key set rather than more assertions per key).
11. Hardcoded default paths `tmp/ninaps_fixture.*` in the CLI (wontfix,
    tests pass explicit paths).
12. Junk artifacts left in the worktree by the model: `examples/inkling2mini.zip`,
    `old.zip`, `test.zip` — untracked, must NOT be committed.

## Score vs plans/NINAPS_CODING_PLAN.md

| Milestone | Delivered | Verdict |
|---|---|---|
| N0 IMAP read core | ✅ literals + quoted handling, transcript gate green | ~95% |
| N1 fetcher | ✅ real RFC 3501 client, short-read loop, UIDVALIDITY reset; no event bus | ~90% |
| N2 SMTP receive | ✅ MIME insert-time with Q/B decode, `250`-after-persist | ~90% |
| N3 write/query/push | ✅ APPEND + FlagWrite + near-full SEARCH; IDLE still disk-poll, no cross-session fan-out | ~90% |
| N4 admin/ops | ✅ CLI + REGAL admin + rate limit + backup + fork supervision + hot restart + writeback gate; sessions unsupervised, hash on loop | ~85% |
| Cross-cutting (MIME, DbC per method, durability) | ⚠️ MIME strong, durability fixed, DbC still thin | ~65% |

**Overall: 9/10 (≈90 % of the plan).** The rewrite closed APPEND, literals,
FlagWrite and most of SEARCH; both PRD non-negotiables are gate-tested. The
remaining 10 % is cross-session IDLE fan-out, per-method DbC, the hash worker
pool, and session supervision — all documented above with pure-Nina or
small-builtin remedies (see pass-2 limitations table, still valid), except
long-lived-process GC (CP-57 phase 3, planned).

---

# Review pass 4 — full-folder static review (after the rename)

Reviewer: main agent + 3 parallel sub-reviewers. Scope: **all 16 files of
`examples/ninaps.DS41/` (8 154 lines)**, read end-to-end. Method: static
review only — **the seven gates cannot run**: every `tests/run_ninaps_*.sh`
still references the deleted `examples/ninaps/` directory (file-not-found).
The pass-3 score (9/10) was gate-based; this pass revises it.

## Confirmed still open from pass 3

Plaintext legacy fallbacks (`store.nina:439-460`), no cross-session IDLE
fan-out, DbC thin (3 contracts total, all in store/fixture), PBKDF2 on the
event loop, admin without TLS/rate-limit, sessions unsupervised, no
long-lived-process GC. All still present.

## 🔴 New / confirmed critical

1. **Gates broken after rename** — all 7 `tests/run_ninaps_*.sh` point at
   `examples/ninaps/`; code now lives in `examples/ninaps.DS41/`.
2. **`fixture.nina` duplicates 1 842 lines of `store.nina` + `mime_parse.nina`**
   (verified byte-identical by diff) — classes defined twice, silent
   divergence risk. Keep only the `Fixture` class; concatenate explicitly.
3. **No TLS-gated auth** — LOGIN/AUTHENTICATE accepted in cleartext on :143
   while STARTTLS is hard-refused (`imap_session.nina:241,265,297`);
   PRD §7.1 `PRIVACYREQUIRED` not implemented.
4. **Plaintext fallbacks** — `verify_client_password` compares cleartext for
   non-`pbkdf2$` values; `decrypt_upstream_password` returns non-`v1:` blobs
   raw (`store.nina:439-460`) — PRD §6.3 violation.
5. **Unbounded memory** — no line cap in IMAP `read_line`
   (`imap_session.nina:61-89`) nor SMTP `read_line`/DATA accumulator
   (`smtp_server.nina:36-52,118-135`); SIZE advertised but never enforced;
   over-limit literal rejected without draining → stream desync
   (`imap_session.nina:125-132`).
6. **No single-writer / file locking on the shared `.prp`** — per-connection
   Store instances + forked fetchers + CLI do unlocked read-modify-write:
   lost updates, duplicate UIDs (`store.nina:814-830`). *The actor-pattern
   fix (one writer actor + mailbox) applies directly.*
7. **Fork storm risk** — `actor_fork()` return unchecked, no `SP_FORK_MAX`
   cap on sessions/fetchers (`ninaps.nina:58-70,184-196`).
8. **Client silent data loss** — `uid_fetch` never validates the tagged
   response (`imap_client.nina:326-345`); truncated literals accepted as
   complete (`imap_client.nina:86-97`); literal >25 MB abandoned without
   draining → desync (`imap_client.nina:139-141`).
9. **SMTP state machine + false durability** — RCPT without MAIL and nested
   MAIL accepted; `250 OK queued` sent even when persist fails; `trim_right`
   mangles DATA body trailing whitespace; dot-unstuffing too narrow.
10. **EXPUNGE numbering wrong** — ascending MSNs with pre-removal numbers
    (`imap_session.nina:1389-1403`); RFC requires descending/shift-aware.
11. **EXAMINE still mutates** — `BODY[]`/`RFC822` set `\Seen` via `mark_seen`
    under `@read_only` (`imap_session.nina:633,804`).
12. **Truncated literal silently executed** — `read_exact` short read not
    checked; post-literal `read_line` result ignored
    (`imap_session.nina:91-160`).
13. **CRLF injection** — `Text.quote` escapes `"` and `\` but not CR/LF
    (`imap_client.nina:24-25`) → command injection into LOGIN/SELECT.
14. **Hardcoded fixture dates in production paths** — `30-Sep-2026 …` used as
    INTERNALDATE in APPEND, IDLE, SMTP `commit_data`, fetcher fallback
    (`imap_session.nina:1690,1740`, `smtp_server.nina:141`, `fetcher.nina:130`).
15. **Admin security** — plaintext token transport, case-sensitive header
    lookup, no rate limiting on 401s, no URL-decoding
    (`admin_server.nina:19-44`).

## 🟠 Major

- Parser: `expand_parens` splits quoted strings (`imap_parser.nina:31-60`);
  multi-literal commands unsupported; UIDVALIDITY predictable
  (`store.nina:265-267`); re-SELECT doesn't expunge; `\Recent` global not
  per-session (`imap_session.nina:360-395`).
- IDLE: client never notified of inserted message; 100 ms poll re-parses the
  whole property file (`imap_session.nina:1720-1780`); `counts()` loads raw
  bodies just to count (`store.nina:760-772,965`).
- FETCH/ENVELOPE: only first address rendered (`imap_respond.nina:27-37`);
  `HEADER.FIELDS` unfiltered and part sections return whole message
  (`imap_respond.nina:141-143`); partial `<offset.count>` dropped from the
  response name (`imap_session.nina:778-793`).
- No inactivity timeout (PRD 30 min) (`imap_session.nina:105-117`).
- MIME: multipart detected but never walked (plan gap); RFC 2047 charset
  ignored (`mime_parse.nina:300-345`); `parse_addresses` uses plain
  `split(",")` while quote-aware `split_commas` is dead code
  (`mime_parse.nina:96-98,262-290`).
- Fake upstream: reversed ranges (`*:5`) return zero messages; out-of-bounds
  crash on malformed FETCH (`fake_upstream.nina:184-197`); strictly
  single-client accept loop.
- Fetcher: `UID FETCH last+1:*` unbounded (plan requires batches of 100);
  UIDVALIDITY reset doesn't clear the flag-write queue (stale writes land on
  different messages); `kill_children` iterates mailboxes not `pids` → orphan
  fetchers survive shutdown (`ninaps.nina:72-88,111-127`).
- Client: case-sensitivity bug on UIDVALIDITY extraction
  (`imap_client.nina:196-233`); no socket read timeout; LOGIN password not
  escaped; `read_more` conflates EAGAIN with EOF.
- Store: `mailbox_add` mutates in-memory list before key validation and the
  re-encrypt check compares plaintext to ciphertext (`store.nina:335-345`);
  graph nodes never deleted/updated on remove/rename → unbounded divergence
  (`store.nina:919-940,680-716`); `rl:` keys unsaved + never expired
  (`store.nina:1106-1155`); `health` reports ok unconditionally with dead
  variables (`store.nina:1189-1202`).
- Tests: `writer_checker` asserts non-RFC `"OK stored"`; SEARCH checks only
  that `* SEARCH` appears, never which UIDs; no IDLE/APPEND/COPY/oversized
  literal gates; `transcript_client` can't replay `{n}` literals.

## 🟡 Minor (selection)

Unquoted mailbox name in STATUS (`imap_session.nina:537`); APPEND date
detection by `"-"` substring (`imap_session.nina:1686-1688`); over-strict
read-only checks on COPY/other-mailbox mutations; `\Seen` inconsistent for
`BODY[TEXT]`/`BODY[HEADER]`; SASL response read with no timeout/strict
validation; `parse_set` assumes UID-sorted `folder_msgs`; dead code
(`mime_parse.nina:283-285,126-127`, `smtp` nits); CLI `args()` indexing
without length checks; old env name `NIMAPS_SECRET_KEY` (→ `NINAPS_…`);
passwords passed as CLI args (visible in `ps`); backoff cap 60 s vs plan's
30 min; junk zips `old.zip`, `test.zip`, `examples/inkling2mini.zip` still
untracked — do not commit.

## Score revision (pass 4)

| Milestone | Pass 3 | Pass 4 (static) |
|---|---|---|
| N0 IMAP read core | ~95% | ~70% (truncated literals, EXAMINE \Seen, EXPUNGE numbering, tokenizer) |
| N1 fetcher | ~90% | ~65% (unchecked tagged responses, literal desync, unlocked writes) |
| N2 SMTP receive | ~90% | ~60% (unbounded buffers, state machine, false 250, dead split_commas) |
| N3 write/query/push | ~90% | ~65% (IDLE notify bug, counts() full reload, no fan-out) |
| N4 admin/ops | ~85% | ~60% (fork caps missing, admin no rate limit/TLS, gates broken) |
| Cross-cutting | ~65% | ~40% (fixture duplication, DbC = 3 contracts, plaintext fallbacks) |

**Revised overall: ~6/10.** The architecture and RFC surface described in
pass 3 are real, but the static review surfaced ~15 critical
security/correctness flaws that gate-based scoring could not see — and the
gates themselves are currently broken by the directory rename. Fix P0
(gate paths + fixture dedupe) first, then P1 (single-writer actor for the
Store), P2 (bounds/timeouts/plaintext fallbacks).
