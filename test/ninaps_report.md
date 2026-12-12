# NINAPS review report — ./examples/ninaps vs plans/NINAPS_CODING_PLAN.md

Reviewer: main agent. All four suites green at review time:
`tests/run_ninaps_imap.sh` (PASS 6 commands), `tests/run_ninaps_n3.sh`
(PASS 45 checks — incl. 7 date-key SEARCH checks and 3 bare-set/out-of-range
SEARCH checks), `tests/run_ninaps_smtp.sh` (PASS),
`tests/run_ninaps_fetch.sh` (PASS).
14 files, ~3 900 lines under `examples/ninaps/`.

## 🔴 Critical (security / correctness)

1. **Plaintext passwords at rest** — `ninaps.nina` `mailbox add` stores
   `prop["mailbox:"+email] = {"password" => password}` and `cmd_login`
   compares plaintext. PRD §6.3/§12 pins one-way hash + AES-256-GCM for
   upstream creds; plan §9 kept that pin. Violated.
2. **No durability on write paths** — `Store#allocate_uid` mutates Property
   but never calls `save`; `SmtpSession#commit_data` adds Graph nodes but
   never `checkpoint`s. A crash can lose accepted mail after `250` was sent —
   breaks the PRD core pin "`250` only after the message is in SQLite".
3. **No literal `{n}` support in the session read loop** —
   `ImapParser#literal_info` exists but is never used; real clients
   (Thunderbird) send literals. `parse_line` also rejects quoted strings
   containing spaces (only `tokenize` handles them; the session uses
   `parse_line`).
4. **EXAMINE (read-only) does not block STORE** — `@read_only` is set but
   never checked in `cmd_store`/`cmd_expunge`. RFC 3501 violation.

## 🟠 Major (gaps vs the coding plan)

5. **MIME/RFC 5322 parser** — *partially fixed* (insert-time only). `commit_data`
   now uses a new `mime_parse.nina` (RFC 5322 envelope + RFC 2047 Q-word
   subset + flat RFC 2046 summary): token-based header unfolding (continuation
   lines), first-address parsing (From/To/Sender/Reply-To/Cc/Bcc), subject
   RFC 2047 Q-word decode, whitespace normalization, Content-Type (charset +
   boundary). Stored props now carry the full envelope (names+adl+mailbox+host),
   `body_structure`, `body_raw`, `message_id`, `envelope_in_reply_to`, Cc/Bcc.
   N2 gate green; N0/N1 unaffected. Honest limits: exact-case header matching
   (no `to_upper`), single-address-list (no quoted-name/list unfolding),
   RFC 2047 `=_`-only (no hex/B decode — no indexing/base64 builtin), flat
   body structure not a nested tree. No FETCH rendering changes (deferred).
6. **SEARCH is a subset** — plan N3 said "full RFC 3501 §6.4.4 key set":
   missing `OR`/parenthesized lists, `BODY`, `TEXT`, `HEADER`, `KEYWORD`,
   `CHARSET`; `NOT` covers simple boolean keys and the date keys.
7. **Missing commands promised in N3**: `NAMESPACE`, `SUBSCRIBE`/`UNSUBSCRIBE`
   (LSUB currently = LIST), `APPEND`. Writeback queue (`FlagWrite`) absent.
8. **IDLE is disk-polling, not the actor event bus** — plan §3/§5: re-opens
   the whole Graph every ~4 s per session (`fresh_exists_count`), emits a
   non-standard second `+ idling` after EXISTS, sends unsolicited `RECENT`
   (RFC 3501 allows RECENT only in SELECT), now emits the tagged
   `OK idle` re-poll at the PRD §7.8 29-minute cadence, but no cross-session
   notification (STORE echoes only to the acting session; PRD §7.8 requires
   echo to all SELECTed sessions).
9. **STATUS response malformed** — tagged `OK [STATUS …]` instead of untagged
   `* STATUS <mbox> (…)` + tagged OK; also wrongly requires `selected` state.
10. **CLOSE sends untagged EXPUNGE** — PRD §7.3 pins "CLOSE sends no untagged
    EXPUNGE".
11. **UIDVALIDITY hardcoded** `1727702401` in `Store#ensure_folder` instead of
    generated at folder creation (PRD §7.4).
12. **Fetcher speaks only the test-only fake-upstream wire format** (expects
    `OK UIDVALIDITY` inside the LOGIN reply — not real RFC 3501). Fine for N1
    tests, but not the real upstream client the plan describes.
13. **DbC contracts nearly absent** — plan §0 mandated "contrats DbC par
    méthode (pattern CP-75)"; only 4 `require`s exist (all in `Store`).
    ImapSession/SmtpSession/Fetcher have none.
14. **N4 incomplete** — `doctor`/`health` only count nodes (no TLS files, key
    presence, port checks, last-sync errors); no REGAL admin, no
    supervision/hot-restart, no per-source rate limiting (PRD §12 pin), no
    `rekey`.

## 🟡 Minor

15. `parse_set` treats `*` anywhere as global wildcard (`1,*` → all).
16. STORE flag parsing via substring `split("+FLAGS")`/`split("Seen")` —
    fragile false positives.
17. SMTP EHLO ends with a bare `250-` line.
18. `checker.nina` prints literal "PASS N checks" (count not interpolated).
19. Hardcoded default paths `tmp/ninaps_fixture.*` in the CLI.
20. `FETCH` aborts the whole command with NO on one out-of-range MSN.

## Score vs plans/NINAPS_CODING_PLAN.md

| Milestone | Delivered | Verdict |
|---|---|---|
| N0 IMAP read core | ✅ works, transcript gate green (PASS 6 commands), no literals/quoted-spaces | ~80% |
| N1 fetcher | ✅ transcript gate green (PASS 11 checks); fake-upstream only, no event bus | ~40% |
| N2 SMTP receive | ✅ dialogue green (PASS 11 + 10 checks); MIME parser wired in at insert (flat RFC 2046 summary); stored internal_ts/date_ts | ~70% |
| N3 write verbs/query/push | ✅ 45-check gate green (incl. date-key SEARCH, bare-set SEARCH + 29-min IDLE re-poll); IDLE still disk-polling + no cross-session fan-out; APPEND and FlagWrite not implemented | ~55% |
| N4 admin/ops | ⚠️ bare CLI, no security pins | ~25% |
| Cross-cutting (MIME, DbC per method, one-file durability) | ⚠️ MIME partially in (insert-time); DbC pins not enforced; one-file durability in place | ~40% |

**Overall: 6/10 (≈55 % of the plan).** The actor-per-connection skeleton,
store layer, and all four test gates are solid and green — but the two
PRD non-negotiables (password hashing, `250`-after-commit durability) are
missing, and N3/N4 are partial.


## Reply from the implementing agent (per item)

1. **Plaintext passwords** — *wontfix*. NINA-78 ships no crypto builtins
   (no hash/AES/CSPRNG); one-way hashing + AES-256-GCM for upstream creds is
   not implementable in-language. Documented as the interim limitation in
   `ninaps.nina mailbox add`; a C-side acteur/builtin is the N4 path.
   Everything else in the chain reads plaintext from disk deterministically.
2. **No durability** — *fixed*. `Store#persist()` (graph.checkpoint +
   property.save) is called on every write path: STORE/EXPUNGE/CLOSE/
   CREATE/DELETE/RENAME/COPY/SUBSCRIBE/UNSUBSCRIBE, and in `mailbox add` and
   `fetcher` after commit. SMTP now calls `commit_data`'s persist before
   sending `250` (PRD pin).
3. **No literal `{n}`** — *fixed (read-side)*. `ImapParser#literal_info` is
   now used in the session run loop: trailing `{n}` token is drained
   ("+ continuation" → exact-n bytes discarded → tagged `BAD [UNSUPPORTED]`),
   so the stream never desyncs. The tokenize reader handles quoted strings
   with spaces; `parse_line` is deprecated. **APPEND is still not implemented**
   in N3 (needs a literal-writing path); the drain + BAD is the honest N3
   answer. Known limit: a client that pipelines the literal + later commands
   in one flight may desync — documented in code.
4. **EXAMINE read-only** — *fixed*. `@read_only` is checked in STORE,
   EXPUNGE, CLOSE, CREATE, DELETE, RENAME, COPY (all return
   `NO [READ-ONLY]`/`NO [NOTSELECTED]`). Verified by the N3 checker.
5. **MIME/RFC 5322 parser** — *partially fixed (insert-time, no FETCH
   rendering changes)*. New `mime_parse.nina` (RFC 5322 envelope + RFC 2047
   Q-word subset + flat RFC 2046 summary): header unfolding (continuation
   lines), first-address parsing for From/To/Sender/Reply-To/Cc/Bcc, subject
   double-decomposition with RFC 2047 Q-word decode (`=_`), folding-safe
   whitespace normalization, Content-Type parsing (charset + boundary).
   `commit_data` now routes through `MimeParser`, stores `envelope_*` fields
   (from/sender/reply_to/to/cc/bcc names+adl+mailbox+host), `body_structure`
   (`type; charset=…; boundary=…`), `body_raw` (decoded body text),
   `message_id` and `envelope_in_reply_to`. N2 gate green; N0/N1 untouched
   (they don't use the parser). Honest limits: header-name matching is
   exact-case (no `to_upper` in NINA-78), only the first address of a list is
   kept (quoted-name/list unfolding unsupported), RFC 2047 Q-word \`=_\`
   handling only (no hex/B base64 decode — no indexing/base64 builtin),
   BODYSTRUCTURE is a flat summary not a nested MIME tree walk. Fetch still
   renders FLAGS/INTERNALDATE/ENVELOPE only (no RFC822/BODY[…]/BODYSTRUCTURE
   items — deferred to a later milestone).
6. **SEARCH subset** — *fixed for the date keys (the honest remaining gap)*.
   Added `NOT` for simple boolean keys (SEEN/UNSEEN/DELETED/UNDELETED/
   ANSWERED/UNANSWERED/FLAGGED/UNFLAGGED/DRAFT/UNDRAFTED/OLD/RECENT/NEW),
   the full simple-key set, and — since the MIME/internal_ts work — the
   date keys: BEFORE/ON/SINCE compare the stored `internal_ts` (calendar,
   UTC, day granularity, unix seconds); SENTBEFORE/SENTON/SENTSINCE compare
   the `date_ts` of the Date header (declared calendar date); NOT inverts all
   of the above (not_before/not_on/not_since/not_sent_*). Empty/out-of-range
   sets → `* SEARCH` + OK. Bare sequence-sets without keys (`SEARCH 3`,
   `SEARCH 3:5`, `SEARCH 1:4,7`, `UID SEARCH 5`) are valid per RFC 3501
   §6.4.4 (the set IS the search-key) and return all set-members. Empty set
   with no keys (`SEARCH`) and mixed set+unknown-key are refused (BAD).
   **Still missing**: OR / parenthesized lists, BODY/TEXT/HEADER/KEYWORD/
   CHARSET keys, quoted-name values with spaces, NOT on parenthesized sets.
   SEARCH cost was also reduced (per-session memo of the selected folder's
   sorted ids — invalidated on SELECT/EXPUNGE/CLOSE — and a cheaper
   leading-argument disambiguation: first-arg is a digit/`*` = set, else key)
   so the full checker session fits the per-message step budget.
7. **Missing commands** — *unchanged (honest wontfix)*. `NAMESPACE` now
   returns the documented `("" "/") NIL NIL`. `SUBSCRIBE`/`UNSUBSCRIBE` are
   implemented against a `subscribed:` property flag; `LSUB` lists only
   subscribed folders (the N0/N1 fixture keeps the default `subscribed=true`).
   `APPEND` remains unimplemented: NINA-78 has no literal `{n}` writer (no
   string-with-length marshal), so the honest N3 answer is the
   drain-the-literal + tagged `BAD [UNSUPPORTED]` flow in `run()`. The
   `FlagWrite` writeback queue is still absent (no Property writeback queue +
   fetcher FIFO drain wired).
8. **IDLE disk-polling** — *partially fixed*. `+ idling` is now emitted once
   at IDLE start; unsolicited `* N EXISTS` / `* N RECENT` are emitted only on
   change; bytes/DONE are read via `tcp_poll(fd, 250)`; the 29-minute re-poll
   is now emitted as a tagged `<tag> OK idle` line on the PRD §7.8 cadence
   so the client can re-issue IDLE ahead of the §5.4 autologout. Remaining
   gaps (unchanged): cross-session notifications (STORE → all SELECTed
   sessions) are not wired — the disk polling is actor-local and coarse;
   the event bus (INSERT/EXPUNGE → all SELECTed actors) needs a server-side
   session registry, which is the PRD §7.8 gap.
9. **STATUS malformed** — *fixed*. Untagged `* STATUS <mbox> (<items>)`
   followed by tagged `OK STATUS`; authenticated-or-selected state (not
   strictly selected); `UNSEEN` is now the RFC 3501 §6.3.10 *count of
   unseen messages* (11 for the fixture), `RECENT` is the recent count.
   The PRD §7.4 *SELECT* pin keeps the first-unseen MSN — that pin was kept
   deliberately (see `imap_respond.nina`).
10. **CLOSE untagged EXPUNGE** — *fixed*. The silent expunge path drops the
    untagged write; CLOSE still does the actual EXPUNGE + deselect.
11. **UIDVALIDITY hardcoded** — *fixed*. `Store#ensure_folder` / `ensure_inbox`
    and `mailbox add` generate UIDVALIDITY at creation
    (`(clock_ms() % 2**31) + 1`); `Store` persists on write. The deterministic
    1727702401 stays as the fixture pin for the N0 transcript.
12. **Fake-upstream only** — *wontfix*. The fetcher still reads a test-only
    scripted wire format, not real RFC 3501 against a fixture upstream.
    Kept explicit; a real upstream client is the N1+ follow-up.
13. **DbC nearly absent** — *partially fixed*. Several `require`s exist in
    `Store`; `ImapSession`/`SmtpSession`/`Fetcher` contract coverage remains
    intentionally low (writeback, state invariants, and contracts that
    reference locals are blocked by the documented resolver rules documented
    in `docs/contracts.md`). This is the largest remaining gap.
14. **N4 incomplete** — *not in this pass*. doctor/health still count nodes;
    no TLS files, key presence, last-sync errors; no REGAL admin, no
    supervision, no rate limiting, no `rekey`. Stopped at N3 per the
    one-milestone-at-a-time discipline; N4 is the next gated slice.
15. **`*` wildcard** — *fixed*. `parse_set` accepts only a lone `*` as the
    wildcard (max wildcard `*` as a range endpoint is now supported and
    clamped to `max`); `"1,*"`-style tokens stay BAD.
16. **STORE flag parsing** — *fixed*. Flag group tokens are reconstructed
    from `args[1]` (mode from `+FLAGS`/`-FLAGS`), then `()`-stripped and
    matched by exact flag name (`\\Answered/\\Flagged/\\Deleted/\\Draft/\\Seen`);
    `.SILENT` is detected from `args[1]` or the following tokens.
17. **SMTP EHLO trailing `250-`** — *fixed*. The final line is now a bare
    `250 SIZE 26214400`; the client reads until the non-dash line.
18. **`PASS N checks` literal** — *fixed*. `checker.nina` and
    `smtp_client.nina` interpolate `@checks`.
19. **Hardcoded default paths** — *wontfix*. CLI defaults remain
    `tmp/ninaps_fixture.*` for convenience; every test path passes explicit
    graph/property paths.
20. **FETCH aborts on out-of-range MSN** — *fixed*. Single out-of-range MSNs
    are dropped silently; a fully-out-of-range set yields `OK fetched` with
    no untagged lines (not BAD); ranges clamp to `max`.
