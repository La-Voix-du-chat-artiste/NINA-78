# nimaps — PRD: the SMTP-in, IMAP-out mail server

> Receive it all. Send none of it back. One file.
> SMTP in, IMAP out, SQLite in between — Postfix + Dovecot, fused
> into one process.

**Status:** PRD, living. Every *pin* in this document is
normative; every *gate* is a merge condition. Where code and this
document disagree, this document leads (the standing rule from
`docs/JZYR.md` §8, applied to mail).

**Amendment history.** This document is amended *before* the code moves
(§15). The most recent amendment, **2026-10-05**, carries in the
decisions recorded as §0.4 of `docs/SPEC-PARITY.md` and rewrites §7.3,
§7.6, §7.9 and §14 to match the implementation-grade spec. Three
pre-existing pins were found to be wrong and are corrected here rather
than inherited:

1. **`UID FETCH` is not in M1.** §7.3 previously claimed a "`UID FETCH`
   door included" in the M1 row. No `UID` branch exists in
   `src/imap/dispatch.nim`; the M1 row now reads `FETCH` only, and the
   `UID` prefix is M3 work at A1 in the spec's grouping.
2. **`\Recent` is session-scoped**, per RFC 3501 §2.3.2. §7.6's old pin
   ("cleared the first time any nimaps session FETCHes that message's
   flags") was not the RFC's rule and made a message invisible as recent
   to every client after the first one. Corrected in §7.6.
3. **A `Defect` is a protocol event.** §7.9's "parse errors never drop
   the session" was right but under-specified: a Nim `Defect`
   (`RangeDefect`, `AssertionDefect`, `IndexDefect`) is *not* a
   `CatchableError`, so it escaped `except CatchableError` and, under
   `asyncCheck`, terminated the whole process. One malformed email
   killed SMTP, IMAP and the fetcher together. §7.9 now states the
   structural rule.

**Companion documents.** This PRD says *what* the product is;
`docs/SPEC-PARITY.md` says *how* the remaining Postfix/Dovecot parity
work is built (32 RFC-cited, gated specs), and `docs/PARITY-GAPS.md`
says *why* each one matters and in what order. Where those two are more
specific than this document, they are normative for the spec they cover;
this document still leads on product intent.

**Family:** nimaps is a runes-lang sibling of `nimblyru`, written in
Nim with the Ruby semantic skin. The style authority is this folder:
`docs/JZYR.md` (the Rails-flavored skin), `docs/JZYR-AR.md` (the
ActiveRecord-shaped model layer), `docs/VISION.md` §3 (the Four Laws).
nimaps does not depend on nimblyru the compiler — it is a plain Nim
program that *speaks* the dialect those specs define, today, with the
stock Nim toolchain.

---

## 1. What this is

**nimaps is a complete receive-and-serve mail server** — the two jobs
Postfix (SMTP reception) and Dovecot (IMAP service) do, fused into one
process over one SQLite file. It sits between external senders and your
mail clients:

- **Intake (two doors):**
  1. **SMTP receive (the MX role)** — external senders deliver
     directly to nimaps on port 25 (RFC 5321; the `contact@…` mailbox in
     each configured `mailboxes` row is a local recipient). Mail lands
     in SQLite, immediately readable over IMAP.
  2. **IMAP pull (the migration/cache role)** — for seeding from an
     existing mailbox (a provider, a legacy Mailcow/Dovecot) the
     fetcher pulls over IMAP4rev1 and caches into the same store.
- **Storage:** every message — SMTP-received or pulled — is stored in
  SQLite: envelope, MIME structure, flags, and the raw RFC 5322 bytes
  (one insert path, `src/store.nim`, shared by both doors).
- **Serving:** clients (Thunderbird, Apple Mail, mutt, phone mail apps)
  connect to nimaps over IMAP4rev1 (143/STARTTLS or 993/TLS) and read
  the cache. SELECT, FETCH, SEARCH, STORE, IDLE — the read half of the
  protocol, done properly.

**The problem it solves.** Running a full Mailcow means Postfix +
Dovecot + Rspamd + SOLR + a fat machine, tuned for *receiving* mail
from the internet. But the operator's actual need is often just:
*external mail arrives somewhere; I want to read it from my devices
with a fast, stable, backup-friendly server.* nimaps is that server.
The MX keeps receiving (Mailcow, or a provider); nimaps keeps
remembering. One small binary, one SQLite file, one backup story.

**What we deliberately don't do:** no outbound SMTP (we never send
mail, never relay — Postfix-as-relay is the classic abuse surface), no
POP3, no sieve/spam/AV daemon (mail lands exactly as sent), no webmail,
no MX-DNS management (your DNS `MX` record points at nimaps; that is a
one-line zone change). Everything on the receive path is RFC 5321/
5322-conformant: greeting, EHLO extensions, `MAIL`/`RCPT`/`DATA` with
dot-stuffing and size caps, and `250` only after the message is in
SQLite.

**Ruby semantics, stated once:** every construct in nimaps follows the
JZyr idiom pins (§9) — Rails naming, snake_case spellings, the Ruby
layer (`unless`, `until`, `loop`, `n.times`, `next`, `puts`, `x.nil`,
`a&.b`, `&"…"`), Jazzy's ORM verbatim, no inflector, ever.

## 2. Deployment topology

```
                 internet
 sender ──SMTP──►  ┌──────── nimaps (one process, one thread) ────────┐
   (MX points here)│                                              │
                    │  ┌────────────┐   ┌──────────┐              │
                    │  │ smtp recv  │──►│ SQLite   │              │
                    │  │ (RFC 5321) │   │ (WAL,    │              │
                    │  │ :25 / :2525│   │  1 file) │              │
 IMAP clients ◄────┼──┤ imap serve │◄──│ messages │              │
   (993/143, TLS)  │  │ (RFC 3501) │   │ folders  │              │
                    │  │ :993 / :143│  │ mailboxes│              │
                    │  └────────────┘   │ sync     │              │
                    │  ┌────────────┐   └──────────┘              │
                    │  │ fetcher    │──► pull (seed/migrate from  │
                    │  │ (RFC 3501) │    an existing IMAP store)  │
                    │  └────────────┘                             │
                    │  ┌─────────┐   ┌─────────┐   ┌──────────┐   │
                    │  │ CLI     │   │ doctor/ │   │ transcripts│  │
                    │  │ migrate │   │ health  │   │  (gate)  │   │
                    │  └─────────┘   └─────────┘   └──────────┘   │
                    └──────────────────────────────────────────────┘
```

Pins:

- nimaps is **one OS process** for the core (SMTP receiver + IMAP server
  + fetcher + CLI), single-threaded async event loop
  (`std/asyncdispatch` + `std/asyncnet`). One process keeps Jazzy's
  SQLite contract intact — its connection is process-local
  (`docs/JZYR-AR.md` §10) — and keeps the failure surface small. The
  receive and serve paths share one event loop and one SQLite
  connection, so a message is visible over IMAP the instant SMTP
  accepts it.
- **Ports:** 25 (SMTP, prod), 993/143 (IMAP, prod), 2525 (SMTP dev,
  unprivileged), 1143 (IMAP dev).
- **First production target:** the operator's own MX host (see
  `~/.claude/mailcow-mx-improv-chat-runbook.md` for the live context).
  The DNS `MX` record for the served domain is pointed at nimaps; the
  mail clients re-point to nimaps's IMAP port. Any existing Mailcow
  stays reachable only as an IMAP source for the fetcher (migration
  door), not as the MX.
- The HTTP admin API (§10) is a **separate executable** sharing only
  the SQLite file. Never a thread inside the core process (the
  Jazzy/Mummy threading model and the single-writer contract would
  collide; a second process with `busy_timeout` is honest and cheap).

## 3. Goals and non-goals

### 3.1 Goals

1. **IMAP4rev1 server** (RFC 3501) good enough that Thunderbird, Apple
   Mail, and mutt use it daily without visible defects.
0. **SMTP receiver** (RFC 5321) good enough that external senders
   deliver to a configured mailbox without bounces, and the message is
   readable over IMAP the moment `250` is sent.
2. **IMAP-only intake**: configured mailboxes are polled over IMAP from
   upstream; messages, flags, and folder structure are cached in
   SQLite.
3. **One binary, one file.** `nimaps serve` plus `mail.sqlite` (WAL).
   Backup = copy one file.
4. **Ruby-flavored Nim source** throughout — the JZyr/JZYR-AR idiom,
   not translated Nim-with-other-letters (§9).
5. **Deterministic, golden-tested protocol surface** — transcripts as
   the contract, in the family style (`docs/TESTING.md`, `docs/JZYR.md`
   §7).

### 3.2 Non-goals (pinned)

- **No outbound SMTP.** We never send, never relay, never submit. No
  queue, no retry, no bounce generation (an inbound `250` means "in
  SQLite", full stop). Inbound SMTP *is* in scope — see §1.
- **No POP3.** IMAP only, both directions.
- **No LMTP/LDA, no Maildir, no mbox.** The database is the store.
- **No spam/AV filtering, no Sieve, no search indexing daemon.** SEARCH
  is SQL over cached headers (§7.7).
- **No webmail.** Rendering mail to HTML is someone else's product.
- **No multi-user ACLs / shared mailboxes.** One nimaps login = one
  configured mailbox account (§7.5).
- **No planet build.** Code is stock-toolchain Nim. The dialect-R /
  WASI port is a standing open item (§16), not a deliverable.

## 4. The stack

| Layer | Choice | Pin |
|---|---|---|
| Language | Nim ≥ 2.2.4 | same floor as Jazzy |
| Web/ORM engine | Jazzy 0.5.3 (model macro, query builder, migrations, `hashPassword`, `ValidationError`) | verbatim, per `docs/JZYR-AR.md` §1 |
| Skin | JZyr Ruby layer (`docs/JZYR.md` §5.12) + AR forwarders (`docs/JZYR-AR.md` §5–§6, copy-compilable) | idioms only; nimaps ships its own thin forwarders where JZyr-AR is still spec |
| Database | SQLite3, WAL | `DB_CONNECTION=sqlite`; the only driver in contract |
| TCP/TLS | `std/asyncnet` + `std/openssl` | server sockets; STARTTLS + implicit TLS |
| IMAP parsing | in-repo, `src/imap/parser.nim` | no third-party IMAP library — the protocol core is the product |
| MIME/RFC 5322 | in-repo minimal parser, `src/mime/` (M0 spike picks vendored-vs-adopted; must be pure Nim) | envelope + MIME tree only; no rendering |
| At-rest secrets | `nimcrypto` (pure Nim) AES-256-GCM, or successor chosen at M0 | upstream mailbox passwords never hit disk in plaintext |
| Config | `.env` + CLI flags | nothing else — no TOML/YAML layer (one config story, Law 2) |

Notably absent: Mummy/JZyr HTTP in the core (admin is CLI-first, §10),
no cron (the fetcher is in-process), no message-queue software.

## 5. Architecture

### 5.1 Components

```
src/nimaps.nim            composition root: config → db → fetcher → server
src/config.nim            .env loading (Jazzy dotenv rules), typed env object
src/imap/
  server.nim              listeners (143, 993), connection accept loop
  session.nim             per-connection FSM: not-auth / auth / selected
  parser.nim              wire-format reader: atoms, quoted, literals {n},
                          lists, CRLF discipline; used by BOTH server and
                          the upstream client (dogfooded, one parser)
  commands.nim            one proc per IMAP command (§7.3 table)
  respond.nim             response writer; formatting pins live here
  envelope.nim            ENVELOPE / BODYSTRUCTURE rendering from stored JSON
src/fetcher/
  client.nim              upstream IMAP client (parser + session dialect)
  sync.nim                UID-incremental sync, resync, writeback queue
src/mime/
  parse.nim               RFC 5322 header/address parsing, RFC 2047 words,
                          MIME tree walk (RFC 2045/2046)
src/models.nim            Jazzy model blocks + table-handle templates (§6.2)
src/admin_cli.nim         mailbox CRUD, migrate, doctor (§10)
db/migrations/            Jazzy-format migrations (`jazzy make:migration` shape)
tests/
  imap/*.txt              golden transcripts (Appendix B)
  fake_upstream.nim       scripted upstream IMAP server (dogfoods parser.nim)
  mime/*.eml              golden mail fixtures
```

### 5.2 Process model

- One thread. The event loop interleaves: client connections, the
  fetcher's per-mailbox timers, and the writeback drain.
- All DB access happens on that thread through Jazzy's process-local
  locked connection (`docs/JZYR-AR.md` §10). Transactions stay short;
  no network I/O inside `DB.transaction:` (the JZyr-AR pin, §10).
- Cross-component notification (fetcher → IMAP sessions) is an
  in-process async event bus: `Table[folderId, seq[SessionRef]]` plus
  a per-session queue; sessions in IDLE (or just SELECTed) receive
  untagged EXISTS / EXPUNGE / FETCH updates (§7.8).

### 5.3 Data flow (one new message)

1. Fetcher: `UID FETCH <last+1>:* (UID FLAGS INTERNALDATE RFC822.SIZE
   ENVELOPE BODY.PEEK[])` — `BODY.PEEK[]` so upstream `\Seen` is never
   disturbed by caching.
2. MIME parser derives envelope JSON + bodystructure JSON; flags map to
   columns; message row + blob insert inside one `DB.transaction:`.
3. Folder `uid_next` / `last_upstream_uid` advanced in the same
   transaction.
4. Event bus notifies sessions SELECTed on that folder → untagged
   `EXISTS`.
5. Client `FETCH`es from SQLite; no upstream is touched on the read
   path.

## 6. Storage

### 6.1 Why SQLite (decision record)

Alternatives weighed: Maildir-on-disk (classic, but backup is a
directory tree, flags live in filename sidecars, SEARCH needs a
scanner — rejected); Postgres/MySQL (excellent, but a second server
to run for a single-node cache — rejected; Jazzy's SQLite-only
contract, `docs/JZYR-AR.md` §1, makes this cheap). SQLite with WAL
gives concurrent readers, single-writer simplicity, byte-portable
backups, and SQL-grade SEARCH. The RFC 822 blob lives in the row —
messages are served verbatim, never re-rendered.

Pragma pins, set once at open: `journal_mode=WAL`,
`synchronous=NORMAL`, `busy_timeout=5000`, `foreign_keys=ON`.

### 6.2 Schema (Jazzy model blocks; migrations in `db/migrations/`)

```nim
model Mailbox:                       # one nimaps account; an upstream account
  table "mailboxes"                 # only when fetchEnabled (§1: SMTP receive
  id int64                           # needs no upstream — the fetcher is the
  email string                      # secondary door)
  username string                   # canonical address, shown to clients
  passwordHash string, column = "password_hash"     # nimaps IMAP login
  upstreamHost string, column = "upstream_host"     # Jazzy hashPassword
  upstreamPort int, column = "upstream_port"        # "" / 0 when smtp-only
  upstreamTls bool, column = "upstream_tls"         # TLS vs STARTTLS
  upstreamUsername string, column = "upstream_username"
  upstreamPasswordEnc string, column = "upstream_password_enc"  # AES-256-GCM blob
  upstreamWriteback bool, column = "upstream_writeback"         # §8.4
  fetchEnabled bool, column = "fetch_enabled", default = true  # M2.5b: false =
                                    # smtp-only — never polled; `sync` refuses it
  pollInterval int, column = "poll_interval"        # seconds, default 300
  lastSyncAt Option[DateTime], column = "last_sync_at"
  lastSyncError Option[string], column = "last_sync_error"
  timestamps()

model Folder:                        # one row per (mailbox, upstream folder)
  table "folders"
  id int64
  mailboxId int64, column = "mailbox_id"
  name string                       # upstream spelling, verbatim; IMAP-ASCII
                                    # case-insensitive compares, case preserved
  uidValidity int64, column = "uid_validity"        # nimaps-side, §7.4
  uidNext int64, column = "uid_next"
  lastUpstreamUid int64, column = "last_upstream_uid"
  subscribed bool, default = true
  active bool, default = true       # false when absent from upstream LIST
  timestamps()

model Message:
  table "messages"
  id int64
  folderId int64, column = "folder_id"
  uid int64                         # nimaps-side UID per folder, monotonic
  upstreamUid Option[int64], column = "upstream_uid"
  messageId string                  # RFC 5322 Message-ID, raw; "" if absent
  subject string                    # decoded (RFC 2047), UTF-8, "" if absent
  fromHeader string, column = "from_header"         # raw header block, search
  toHeader string, column = "to_header"
  ccHeader string, column = "cc_header"
  dateHeader string, column = "date_header"         # raw Date value, search
  internalDate string               # pinned format: "dd-MMM-yyyy HH:mm:ss +0000"
  size int                          # RFC822.SIZE, byte count of blob
  seen bool
  answered bool
  flagged bool
  deleted bool
  draft bool
  recent bool                       # §7.6
  keywords string                   # JSON array, custom IMAP keywords
  envelope JsonNode                 # pre-rendered ENVELOPE (RFC 3501 §7.4.2)
  bodyStructure JsonNode            # pre-rendered BODYSTRUCTURE tree
  rfc822 string                     # the raw message, served verbatim
  timestamps()
  # indexes (migration-level):
  #   UNIQUE(folder_id, uid)   UNIQUE(folder_id, upstream_uid)   INDEX(folder_id, seen)
  #   INDEX(message_id)        INDEX(folder_id, internal_date)

model FlagWrite:                     # §8.4 writeback queue; drained by fetcher
  table "flag_writes"
  id int64
  folderId int64, column = "folder_id"
  upstreamUid int64, column = "upstream_uid"        # 0 = whole-folder op
  op string                         # "flags" | "append" | "expunge"
  targetFlags string, column = "target_flags"       # JSON snapshot for "flags"
  rfc822 string                     # payload for "append"
  attempts int, default = 0
  nextAttemptAt DateTime, column = "next_attempt_at"
  timestamps()
```

Pins:

- **MSN order = `uid` ascending.** Message sequence numbers are a pure
  view over the per-folder UID ordering; no separate sequence column.
- **Denormalized-at-write.** `envelope`, `bodystructure`, `size`, and
  the search columns are computed once at insert. FETCH never parses;
  it renders stored JSON to wire text. (One parse per message, ever.)
- **No soft deletes on `messages`.** IMAP EXPUNGE deletes the row; the
  upstream copy is the backup. `folders.active` is the only soft-delete
  flavored column, and it follows upstream LIST (§8.3).
- `validates Mailbox:` blocks (JZYR-AR §8) cover email/username
  presence+shape, host presence, sane port range.

### 6.3 At-rest encryption of upstream credentials

- Algorithm: AES-256-GCM (`nimcrypto`), random 96-bit nonce per
  ciphertext, `v1:<nonce>:<ct>` encoding.
- Key: 32 bytes from `NIMAPS_SECRET_KEY` (hex). File perms 0600 on any
  key file; env is the primary channel.
- `nimaps mailbox add` refuses to store an upstream password when no
  key is configured. Server-side: fetcher skips mailboxes whose
  ciphertext it cannot open (logged, surfaced by `doctor`).
- Rotation: `nimaps mailbox rekey` — decrypt/encrypt all rows inside
  one `DB.transaction:`.
- Client-facing passwords (`password_hash`) are Jazzy `hashPassword`
  (bcrypt-shaped, one-way) — never encrypted, never reversible.

## 7. The IMAP server

### 7.1 Listeners and TLS

| Port | Protocol | Mode | Pin |
|---|---|---|---|
| 993 | IMAP | implicit TLS (`asyncnet` + `std/openssl`) | the default; RFC 8314 prefers implicit |
| 143 | IMAP | plaintext + `STARTTLS` | pre-TLS `LOGIN`/`AUTHENTICATE` **refused** (`NO [PRIVACYREQUIRED]`) unless `NIMAPS_ALLOW_INSECURE=1` (lab only) |
| 25 | SMTP | plaintext + `STARTTLS` | `STARTTLS` advertised in `EHLO` **only** when a cert is configured and the session is not already TLS (RFC 3207) |
| 465 | SMTP | implicit TLS, off by default | `SMTP_TLS_PORT=0` disables it |

One cert/key pair serves all four listeners (`TLS_CERT_FILE`,
`TLS_KEY_FILE`, §11) — loaded once per process, one TLS story (Law 2).
Missing cert files ⇒ the implicit-TLS listeners (993, 465) stay down
and the plaintext ones (143, 25) still serve: 143 with the pre-TLS auth
pin above, 25 with `STARTTLS` simply not advertised. A broken cert is
a startup failure for the TLS listeners, never a silent downgrade.

`STARTTLS` is the only command allowed in the `not authenticated`
state, and it **discards all session state** on success (RFC 3501
§6.2.1 for IMAP, RFC 3207 §4.2 for SMTP: the envelope, every queued
recipient, and any buffered literal data are dropped, and the client
must re-issue `MAIL`/`RCPT` or `LOGIN`). The upgrade happens *after* the
`220`/`OK` line is on the wire, then the reader is rebuilt on the
encrypted socket.

TLS is terminated in-process; running behind a TLS-terminating proxy is
supported but not the reference topology (the proxy variant needs a
`PROXY`-aware listener, which is not built).

### 7.2 Session FSM

Three states, RFC 3501 §6: `not authenticated` → `authenticated` →
`selected`. One `Session` object per connection; in-memory only,
nothing session-shaped in the DB. A session binds to a `Mailbox` row
at login and to a `Folder` row at SELECT.

Connection discipline pins:

- Lines are CRLF-terminated; the parser accepts lone LF from sloppy
  clients but never emits one (output is always CRLF).
- Literals (`{n}` / `{n+}`) streamed to a bounded buffer; `max_literal`
  default 25 MB, over-limit ⇒ `NO [LIMIT]`.
- Inactivity timer, default 30 min; IDLE has its own 29 min
  server-initiated re-poll cadence (§7.8).
- Capability text is one function of the *connection*, not of the build
  (Law 2 still holds: one capability story, computed in one place):
  `STARTTLS` is advertised on a plaintext listener and never on an
  implicit-TLS one or after an upgrade; `LOGINDISABLED` appears exactly
  when the session may not authenticate (plaintext on 143 without
  `NIMAPS_ALLOW_INSECURE`, §7.1). Everything else is a compile-time
  constant. Transcripts pin the per-state strings.

### 7.3 Command surface by milestone

Every command is one proc in `commands.nim`, named exactly after the
command, snake_case (`proc select_(sess: Session, …)` — `select` is a
Nim pseudo-keyword, so the underscore suffix is the pinned escape).

| Command | M | Notes |
|---|---|---|
| `CAPABILITY` `NOOP` `LOGOUT` | 1 | |
| `LOGIN` `AUTHENTICATE PLAIN` | 1 | RFC 4616; pre-TLS auth per §7.1 |
| `SELECT` `EXAMINE` | 1 | §7.4 responses |
| `FETCH` | 1 | macros ALL/FAST/FULL; items FLAGS INTERNALDATE RFC822.SIZE ENVELOPE BODY BODYSTRUCTURE RFC822 RFC822.HEADER RFC822.TEXT BODY[…] BODY.PEEK[…] with part paths and `<partial>` ranges. **No `UID` variant** — see the 2026-10-05 amendment; `UID FETCH` is A1 |
| `LIST` `LSUB` | 1 | `%`/`*` wildcards; case-insensitive, case-preserving |
| `STATUS` | 1 | MESSAGES RECENT UIDNEXT UIDVALIDITY UNSEEN |
| `STARTTLS` | 3 | §7.1; state discarded on success, reader rebuilt on the TLS socket |
| `STORE` (+FLAGS −FLAGS FLAGS, `.SILENT`) | 3 | **A2** — flag arithmetic shares `flagColumns` with SMTP and the fetcher; untagged `FETCH` echo to other sessions, §7.8 |
| `EXPUNGE` `CLOSE` `CHECK` `UNSELECT` | 3 | **A3** — expunge renumbering is lower-to-higher and pinned by transcript; `CLOSE` sends no untagged `EXPUNGE` |
| `UID` prefix (FETCH/STORE/SEARCH/EXPUNGE/COPY) | 3 | **A1** — the prefix only; it dispatches to the twins above and to B1/B2. The response still carries MSNs. `UIDPLUS` replies are A1+B2+D1, and `UIDPLUS` is not advertised until then |
| `NAMESPACE` | 2 | returns `("" "/") NIL NIL` — personal namespace only (RFC 2342) |
| `CREATE` `DELETE` `RENAME` `SUBSCRIBE` `UNSUBSCRIBE` | 3 | local folders only, §7.5; **C1/C2** |
| `APPEND` | 3 | local-first; upstream writeback in M4 when enabled. **D1** |
| `COPY` | 3 | `COPYUID` when UIDPLUS advertised. **B2** |
| `SEARCH` | 3 | full RFC 3501 key set, §7.7. **B1** |
| `ID` | 3 | **C4** |
| `IDLE` | 3 | RFC 2177, §7.8. **E1/E2** |
| `LIST-EXTENDED` `SPECIAL-USE` | 3 | **D2** — `\All`/`\Flagged` omitted: they describe virtual mailboxes we do not have |
| `GETQUOTAROOT` `SETQUOTA` | 3 | **H4** — `QUOTA` + `QUOTA=RES-STORAGE`; without it one mailbox fills the disk for all |
| `ENABLE` `CONDSTORE` `UNSELECT` | — | `ENABLE` (with `UTF8=ACCEPT`) unblocks `SMTPUTF8` — F3; `CONDSTORE` is §16.1, not before M4 |

### 7.4 SELECT / EXAMINE responses

Pinned untagged block, in order (RFC 3501 §6.3.1):

```
* FLAGS (\Answered \Flagged \Deleted \Seen \Draft <custom keywords present>)
* OK [PERMANENTFLAGS (\Answered \Flagged \Deleted \Seen \Draft \*)] ...
* <n> EXISTS
* <n> RECENT
* OK [UNSEEN <first-unseen-msn>] ...        # when any unseen exists
* OK [UIDVALIDITY <v>] ...
* OK [UIDNEXT <n>] ...
```

`EXAMINE` returns the same block read-only (`[READ-ONLY]` tagged OK;
no PERMANENTFLAGS line). `UIDVALIDITY` is generated at folder creation
(crypto-random int32, stored, never regenerated except a full resync —
§8.3 — which bumps it deliberately so clients resync). `UIDNEXT` is
the stored counter.

### 7.5 Folders: the mapping

- **The delivery target is provisioned, not hand-made** (M2.5b). Every
  mailbox gets its `INBOX` at creation, in the same operation that
  creates the row; `mailbox provision` repairs an existing database and
  is idempotent. One construct answers "where does mail for this mailbox
  land" (`store.ensureInbox` / `store.inboxOf`) for the receiver, the
  CLI and the fetcher alike. A mailbox that exists but cannot receive is
  a broken install, not a pending setup step — and a dormant `INBOX`
  (`active = false`) is never a delivery target, so the receiver's `550`
  below stays a *configuration* fact rather than a surprise.
- One upstream folder = one nimaps folder, **name verbatim** (no
  rewriting, no namespace games; `INBOX` is `INBOX`). Compared
  case-insensitively per IMAP rules; stored case preserved.
- `LIST` shows the synced set (folders with `active = true`). `LSUB`
  shows `subscribed = true` of those.
- Client `CREATE`/`DELETE`/`RENAME` in M3 are **local-only**: they shape
  the cache namespace, are never pushed upstream, and never receive
  upstream mail (nothing upstream maps to them). `DELETE` refuses when
  the folder has an upstream twin (`NO [PERMISSIONDENIED]`). M4 adds
  upstream-propagating variants behind `upstream_writeback`, still
  never the default.

### 7.6 Flags and \Recent

- System flags map to columns (`seen answered flagged deleted draft`);
  custom keywords live in the `keywords` JSON array, unioned into
  FLAGS/PERMANENTFLAGS responses. The flag→column mapping has exactly
  **one** implementation (`store.flagColumns`) and its inverse, used by
  SMTP receive, the fetcher and `STORE` alike — one construct per
  concept (§15).
- **\Recent pin (corrected 2026-10-05).** `\Recent` is a **session
  flag**, per RFC 3501 §2.3.2: "This session is the first session to
  have been notified about this message." Concretely:
  - The `messages.recent` column (migration 004 renames it
    `recent_arrived`) means "this message has arrived", and is **never
    cleared by a read**.
  - A session computes its own `\Recent` set at `SELECT`/`EXAMINE` —
    messages that arrived since the last time any session closed the
    folder (`folders.last_seen_at`) — and holds it in
    `Session.selectedRecent`.
  - FETCH responses **never** report `\Recent` and **never** clear it.
    RFC 3501 §7.2.6 places `\Recent` in the SELECT untagged `FLAGS`
    list only.
  - `EXAMINE MUST NOT cause messages to lose the \Recent flag`
    (§6.3.2) and `STATUS MUST NOT cause messages to lose the \Recent
    flag` (§7.4.2). Both are therefore non-consuming reads. The second
    is easy to break while implementing `SEARCH`, because `STATUS` is
    where `RECENT` looks cheapest to compute.
  - A bulk migration legitimately reports everything it just imported as
    RECENT to the first session. That is correct, not a bug; suppressing
    it would need an explicit import marker.
  - Not an RFC rule, despite being near-universal: most servers clear
    `\Recent` when `\Deleted` is set. nimaps does not, deliberately, and
    any adoption of that coupling is a deviation to be pinned in a
    transcript rather than an implementation detail.
- STORE writes columns, emits the unsolicited `FETCH` echo to the
  acting session (unless `.SILENT`) and to every *other* session
  SELECTed on the folder, and — when the folder is upstream-mapped and
  the mailbox has `upstream_writeback = true` — enqueues a `FlagWrite`
  row (§8.4).

### 7.7 SEARCH

The full RFC 3501 §6.4.4 key set is implemented mechanically in M3:
`ALL ANSWERED BCC BEFORE BODY CC DELETED DRAFT FLAGGED FROM HEADER
KEYWORD LARGER NEW NOT OLD ON OR RECENT SEEN SENTBEFORE SENTON
SENTSINCE SINCE SMALLER SUBJECT TEXT TO UID UNANSWERED UNDELETED
UNDRAFT UNFLAGGED UNKEYWORD UNSEEN`, plus parenthesized sub-lists.

Pins:

- Compiled to SQL over the denormalized columns. Every *value* is a
  bound parameter; only fragments built from constants reach the SQL
  string (§12).
- `BODY` matches the message body only — RFC 3501 §6.4.4 says the string
  is matched "in the message body", so headers do not count. `TEXT` is a
  disjunction over the header columns *and* `rfc822`. Both are substring
  scans over `rfc822` (slower; acceptable at cache scale — this is a
  cache, not a mail archive).
- Header keys (`FROM TO CC SUBJECT …`) match ASCII
  case-insensitively, raw-value substring, no RFC 2047 decoding (open
  item §16). `HEADER` names a column from a fixed whitelist; an unknown
  name is a `BAD`, never a query.
- **Date keys compare unix seconds, never text.** `internal_date` is
  stored in the pinned `d-MMM-yyyy HH:mm:ss +0000` form, which does not
  sort lexicographically (`30-Jan` is after `1-Feb` as text and before it
  as time) and may carry a non-UTC offset; `date_header` is a full RFC
  5322 line with a weekday. Migration `003` therefore keeps a numeric
  twin of each — `internal_ts` and `date_ts` — and `BEFORE`/`ON`/`SINCE`
  compare `internal_ts` while `SENTBEFORE`/`SENTON`/`SENTSINCE` compare
  `date_ts`. `0` means absent or unparseable, and a date key against `0`
  is false rather than accidentally true. `ON` widens to the whole UTC
  day, because an internal date is an instant and a search date is a day.
- `KEYWORD`/`UNKEYWORD` read the `messages_keywords` join table, not the
  `keywords` JSON text, so a keyword named `Work-2` cannot satisfy
  `KEYWORD Work`.
- `CHARSET` argument: `US-ASCII` and `UTF-8` accepted; anything else
  ⇒ `NO [BADCHARSET (US-ASCII UTF-8)]`.
- Result MSNs are ascending; `UID SEARCH` returns ascending UIDs. A bare
  `sequence-set` is an MSN set in a positional `SEARCH` and a UID set in
  `UID SEARCH`; an explicit `UID <set>` is a UID set in both.
- An empty result is `* SEARCH` with nothing after it — not an error and
  not a missing line (RFC 3501 §7.2.5).

### 7.8 IDLE and unsolicited updates

- `IDLE` holds the command; the server answers `+ idling` and watches
  the parked connection, delivering queued unsolicited responses until
  `DONE` from the client, the 29-minute server re-poll (the tagged `OK`
  at that cadence, so a client can re-issue `IDLE` ahead of the
  §5.4 autologout), or shutdown. RFC 2177 defines no keepalive ping, so
  none is sent — while idling, real updates *are* the traffic, and
  RFC 2177 §3 lets `EXISTS`, `EXPUNGE` and other responses go out at
  any time during IDLE. *(Amended 2026-11-08: the earlier "server pings
  the connection with continuation-neutral traffic" wording named a
  mechanism no RFC describes; the 29-minute cadence this sentence
  promised is the one RFC 2177 actually describes.)*
- The event bus (§5.2) pushes: `EXISTS` on insert, `EXPUNGE` on
  expunge, `FETCH` (flags) on STORE/writeback. All are ordinary
  unsolicited responses — legal outside IDLE too (RFC 3501 §5.3) — and
  sent to every SELECTed session, acting one included where the RFC
  says so; the acting session's own copy precedes its tagged completion
  (§2.2.2), so publishes from an actoring command exclude it.
- **Ordering, pinned (amended 2026-11-08):** `publish` is a synchronous
  enqueue into a per-session queue — never a socket write, never inside
  an open transaction (append paths publish right after their commit) —
  and only the session's own loop writes its socket. The queue flushes
  when a command arrives (before that command's responses) and while
  IDLEing; an `EXPUNGE` additionally waits for a command other than
  positional `FETCH`/`STORE`/`SEARCH` (RFC 3501 §7.4.1; the `UID`
  twins may carry one), and an `EXISTS` never carries a reduced count
  (§5.2).
- End-to-end pin (tested at M3): fetcher commits a message mid-IDLE ⇒
  client sees `<n> EXISTS` within the §13 latency budget.

### 7.9 Errors

Response codes per RFC 5530 are used and pinned: `AUTHENTICATIONFAILED`
(bad login), `NONEXISTENT` (bad folder/message), `PERMISSIONDENIED`
(local CREATE/DELETE on upstream-mapped folders), `PRIVACYREQUIRED`
(pre-TLS auth), `LIMIT` (literal cap), `UNAVAILABLE` (temporary).
Unknown command ⇒ tagged `BAD`; malformed arguments ⇒ tagged `BAD`
with the offending line echoed; valid-but-impossible ⇒ tagged `NO`.
Parse errors never drop the session.

**A `Defect` is a protocol event (amended 2026-10-05).** "Parse errors
never drop the session" is not sufficient as written, because in Nim a
`Defect` — `RangeDefect`, `AssertionDefect`, `IndexDefect`, `KeyError`
is a `CatchableError` but the others are not — is **not** a
`CatchableError`. `except CatchableError` does not catch it, it escapes
the async proc, and `asyncCheck` turns an escaping exception into a
process exit. The observed consequence before this amendment: one email
containing an empty MIME part killed SMTP, IMAP and the fetcher together.

Three structural rules follow, and they are pins, not style:

1. **Session-level handlers are `except Exception`, never
   `except CatchableError`** — `imap/session.nim`'s run loop,
   `imap/server.nim`'s `handle`, and `smtp/server.nim`'s `handleConn`.
2. **Every renderer over stored JSON is total.** A missing key on a
   `JObject` raises `KeyError`; indexing a `JNull` raises
   `AssertionDefect`. Stored payloads are attacker-reachable (they come
   from a received message, and `"{}"` is the migration default for
   `envelope`/`body_structure`), so all such lookups go through
   `ruby_layer.jfield`/`jstr`, which return `JNull`/`""` instead.
   Likewise every byte-offset slice over a parsed message goes through a
   clamped helper — an offset from a MIME parse must not be able to
   produce a negative range.
3. **A command that raised must still answer *tagged*.** An untagged
   `BAD` does not complete a command, so the client waits for a tagged
   completion that never arrives. The measured symptom was `imaplib`
   hanging on `FETCH 1 (BODYSTRUCTURE)` of any forwarded mail
   (`message/rfc822`), because the fallback sent an untagged response.
   Untagged `BAD` is reserved for the case where the tag itself is
   unreadable (RFC 3501 §7.1.3 permits it).

## 8. The fetcher

### 8.1 Sync algorithm (per mailbox, per folder)

```
1. LOGIN (or AUTHENTICATE PLAIN) upstream; reuse the connection across
   folders and polls (connection pooling = one socket per mailbox).
2. LIST "" "*" → reconcile folder rows: new → create (uidvalidity ← random,
   uid_next ← 1, last_upstream_uid ← 0); missing → active = false.
3. Per active folder:
   SELECT folder
   if UIDVALIDITY != stored upstream UIDVALIDITY:
       bump stored uidvalidity; wipe folder's messages; last_upstream_uid ← 0
   UID FETCH <last_upstream_uid+1>:* (UID FLAGS INTERNALDATE RFC822.SIZE
                                       ENVELOPE BODY.PEEK[])
   → for each new UID, in one DB.transaction: parse, insert Message,
     advance last_upstream_uid / uid_next, flip recent.
4. Flag sweep (cheap pass, same connection): UID FETCH 1:* FLAGS for
   messages whose stored flags may have drifted → reconcile, upstream
   wins; emit unsolicited FETCH to SELECTed sessions.
5. Disconnect; sleep poll_interval (per-mailbox jitter ±10%) ; repeat.
```

- Batching pin: FETCH in batches of 100 UIDs; each batch commits in
  one transaction; a crash mid-sync resumes at the last committed
  `last_upstream_uid` (duplicate UIDs are unique-indexed away).
- `BODY.PEEK[]` everywhere: caching must never set `\Seen` upstream.
- Rate/budget pins: max 4 concurrent in-flight messages per mailbox
  (bounded memory), total literal buffer budget 64 MB across mailboxes.
- Errors: per-mailbox `last_sync_error` + exponential backoff
  (interval ×2, cap 30 min); `doctor` reports. A mailbox that fails
  does not stall other mailboxes (per-mailbox timers, no shared lock).

### 8.2 First sync

Empty cache: the algorithm degenerates to a full fetch of the folder
(two passes: headers+flags first, then bodies batched) so the mailbox
is browseable within seconds even on large archives. Pin: after the
header pass, the folder is SELECTable with `rfc822` lazily fetchable —
no; **rejected**: partial blobs complicate FETCH. Single-pass full
fetch, batched, is the pin. (Simple thing, whole messages, Law 2.)

### 8.3 Upstream UIDVALIDITY change

Treated as folder reset: bump nimaps `uid_validity`, delete the
folder's messages, reset `last_upstream_uid`, full resync. Clients
see a new UIDVALIDITY and resync themselves — exactly the RFC 3501
escape hatch, no cleverness.

### 8.4 Writeback (M4, opt-in per mailbox)

When `upstream_writeback = true`, client mutations propagate:

- `STORE` on an upstream-mapped folder → `FlagWrite(op = "flags",
  target_flags = <snapshot>)`. The fetcher's drain pass issues
  `UID STORE <uid> FLAGS.SILENT (<snapshot>)`; success deletes the
  row. Latest snapshot wins (row overwrite); upstream wins conflicts
  on the next flag sweep.
- `EXPUNGE`/`CLOSE` with \Deleted messages → `FlagWrite(op =
  "expunge")`; drained as upstream `STORE \Deleted` + `EXPUNGE`.
- `APPEND` to an upstream-mapped folder → row with the raw message
  attached (`op = "append"`); drained as upstream `APPEND`, and the
  next poll reconciles the assigned UID.
- Drain ordering: per folder, FIFO; `expunge` after `flags` for the
  same UID. Failures requeue with backoff (`attempts`, `next_attempt_at`).

### 8.5 What the fetcher never does

No upstream deletes during reconcile (absent upstream folder ⇒
`active = false`, messages stay). No flag writes upstream unless
`upstream_writeback` is on — nimaps is a cache first, a mirror second,
and the mirror is opt-in.

## 9. The Ruby semantic layer (style pins)

The whole codebase follows the JZyr idiom. Representative pins:

```nim
# control flow — the Ruby layer (docs/JZYR.md §5.12)
unless session.authenticated:
  discard reply(session, tag, "NO", "authenticate first")
until line.endsWith("\r\n"):
  await session.fillBuffer
loop:
  let ev = await session.nextEvent
  if ev.kind == shutdown: break
3.times:
  discard await sendLine(session, "* OK still here")

# nil / safe navigation / interpolation / puts
let mbox = await Mailbox.find_by("username", user)
if mbox.nil:
  quit "no such mailbox"                    # puts family
let upstream = mbox&.upstreamHost
echo &"connected {session.peer} as {mbox.email}"

# never-raising conversions at boundaries (Ruby semantics, pinned)
let port = envOrDefault("UPSTREAM_PORT", "993").to_i   # garbage → 0 → rejected by validates

# models — Jazzy ORM verbatim + AR forwarders (docs/JZYR-AR.md §5/§6)
let folder = await Folder.find_by("name", name)   # Option[Folder]
let msg = await Message.find(uid)                 # raises RecordNotFound
DB.transaction:
  discard await messages().insert(%*{...})
```

- **Naming:** snake_case everywhere; Nim's style-insensitivity makes
  Jazzy's camelCase API answer to it for free (`find_by` ≡ `findBy`,
  `order_by` ≡ `orderBy` — `docs/JZYR-AR.md` §3.1). First character
  still case-sensitive: models are capitalized (`Mailbox`), table
  handles are the table name (`mailboxes()`, `messages()`).
- **No inflector, ever.** `find_by("email", v)`, explicit `table
  "mailboxes"`, folder names verbatim. Rails' pluralization magic is
  not reproduced (the JZYR pin, §4).
- **One validation language:** `validates Mailbox:` blocks for CLI/
  admin input, the JZYR-AR §8 atom set (`required email int min max
  between:`). Request-shaped errors reuse Jazzy's
  `ValidationError(.msg, .errors)`.
- **`await` is explicit** (JZYR §4 pin). Async discipline is Jazzy's.
- **`puts` retires `echo`** for program output; `echo` remains legal
  only in test scaffolding (Law 2 direction; `docs/VISION.md` §3).
- **Exceptions:** JZyr-AR `RecordNotFound` for lookups that must hit;
  `Option` for lookups that may miss; protocol errors are values
  (tagged NO/BAD), not exceptions — the FSM never unwinds on client
  input.

## 10. Admin surface

CLI-first; HTTP is a later, separate process.

| Command | Does |
|---|---|
| `nimaps serve` | run IMAP server + fetcher (the product) |
| `nimaps migrate` / `migrate:status` / `migrate:rollback` | Jazzy migration CLI, verbatim (`docs/JZYR.md` §5.10) |
| `nimaps mailbox add` | interactive: email, login, password (hashed), upstream host/port/TLS, upstream creds (encrypted), poll interval |
| `nimaps mailbox list` | table incl. last sync status, message counts, usage |
| `nimaps mailbox remove <email>` | removes rows; asks before expunging cache |
| `nimaps mailbox rekey` | rotate `NIMAPS_SECRET_KEY` |
| `nimaps sync [email]` | one-shot fetch now (skips timer) |
| `nimaps doctor` | config, TLS files, key presence, DB writability, upstream reachability, port availability, last sync errors |
| `nimaps health` | exit-0/1 + one line; for systemd/supervisor probes |

HTTP admin (M4+, separate `nimaps_admin` executable, JZyr skin over
Jazzy/Mummy): mailbox CRUD over the same SQLite file, `POST
/mailboxes`, `GET /health`, token auth via `ADMIN_TOKEN` from `.env`.
Busy-timeout ≤ 5 s, short transactions; it is a convenience, never
required for operation.

## 11. Configuration (`.env`, auto-loaded like Jazzy)

| Key | Default | Meaning |
|---|---|---|
| `APP_ENV` | `production` | `production`/`development` behavior split (Jazzy rule) |
| `DB_CONNECTION` | `sqlite` | pinned; any other value is refused |
| `DB_DATABASE` | `./mail.sqlite` | cache file path |
| `IMAP_ADDRESS` | `0.0.0.0` | bind |
| `IMAP_PORT` | `993` | implicit-TLS port (`0` = disabled) |
| `IMAP_STARTTLS_PORT` | `143` | STARTTLS port (`0` = disabled) |
| `SMTP_TLS_PORT` | `0` | implicit-TLS SMTP port 465 (`0` = disabled; 25 serves plaintext + `STARTTLS`) |
| `TLS_CERT_FILE` / `TLS_KEY_FILE` | — | PEM paths; both or neither |
| `NIMAPS_ALLOW_INSECURE` | `0` | lab only: enables plaintext auth |
| `NIMAPS_SECRET_KEY` | — | hex 32 bytes; upstream-credential encryption |
| `MAX_LITERAL` | `26214400` | 25 MB literal cap |
| `SESSION_TIMEOUT_MIN` | `30` | idle-session reap |
| `LOG_LEVEL` | `info` | debug/info/warn/error |
| `SMTP_ADDRESS` | `0.0.0.0` | SMTP bind |
| `SMTP_PORT` | `25` | SMTP receive port (`0` disables; dev uses `2525`, unprivileged) |
| `SMTP_MAX_SIZE` | `26214400` | 25 MB message cap (552 beyond) |
| `SMTP_MAX_LINE` | `1000` | RFC 5321 line cap (500 beyond) |

Per-mailbox knobs (poll interval, upstream TLS mode, writeback) live
in the `mailboxes` table, set by CLI — not in `.env` (one config
story per layer).

## 12. Security

- TLS on the wire (§7.1); plaintext auth refused pre-TLS outside the
  lab flag. STARTTLS upgrade drops the pre-TLS session state per RFC
  2595 (capability reset).
- Client passwords: Jazzy `hashPassword` (one-way). Upstream
  passwords: AES-256-GCM at rest, §6.3. Keys never logged; `doctor`
  checks file permissions when key paths are files.
- No SQL string concatenation anywhere — Jazzy's builder/ORM only
  (its parameterization is the contract; `docs/JZYR-AR.md` §1).
- Parser is the attack surface: bounded literals (§7.2), bounded
  line length (64 KB), no recursion without depth cap (nesting ≤ 32),
  fuzzed at M3 (gate).
- Sessions authenticate against `mailboxes` only; a valid nimaps login
  sees exactly that mailbox's folders. No cross-mailbox paths, no
  admin verbs on the IMAP port.
- Fail2ban-style rate limiting: per-source login failure counter;
  temporary refusal after 5 failures in 60 s (pin; tunable later).
  Counter keyed by **remote address, not username** — keying by username
  lets an attacker lock a real account out, which is a denial of service
  *against* the account rather than a defence against the attacker.
  The refusal must happen *before* the hash runs, and the table is
  bounded (LRU) so it cannot be grown by rotating source addresses.
- **The hash must not run on the event loop (pin, measured 2026-10-05).**
  §5.2's one-thread model makes `verifyPassword` a denial-of-service
  primitive: PBKDF2-HMAC-SHA256 at 600k iterations is synchronous CPU
  work, measured at **~2.1 s per failed `LOGIN`** on this hardware, so
  twenty concurrent wrong passwords stall SMTP, IMAP *and* the fetcher
  for ~42 s of total stall — from unauthenticated input. Postfix and
  Dovecot hash off the event loop and rate-limit by source; this pin
  requires both. The rate limit alone bounds the count but not the cost,
  so the hash itself moves to a fixed worker pool (the connection slot
  is acquired before queueing, so a burst is bounded by
  `MAX_CONNECTIONS`). This **amends §5.2** from "one thread" to "one
  thread touching the database": the pin's purpose is to keep the shared
  SQLite connection lock-free, which a pure-CPU hash does not threaten.
  See `docs/SPEC-PARITY.md` G1/G2.
- Slowloris: every read is bounded (`COMMAND_TIMEOUT_SEC`, RFC 5321
  §4.5.3.2 asks 5 min) and concurrent clients are capped per listener
  (`MAX_CONNECTIONS`, refused at the door rather than queued). The IMAP
  idle deadline is `SESSION_TIMEOUT_MIN`, which is floored at 30 minutes
  by RFC 3501 §5.4.

## 13. Budgets and gates

Budgets are gates, not wishes (`docs/ARCHITECTURE.md` §7 rule):

| Metric | Budget | Measured by |
|---|---|---|
| Release build (`nim c -d:release`) | < 60 s | CI |
| Cold start to first banner (db with 100k messages) | < 500 ms | `nimaps doctor` timer |
| SELECT, 50k-message folder | < 200 ms | transcript timing harness |
| FETCH single ≤ 5 MB message | < 50 ms | same |
| UID FETCH 100-message header batch | < 300 ms | same |
| IDLE notify latency (commit → client sees EXISTS) | < 200 ms | fake-upstream integration test |
| Sync, 50 new messages (RTT 100 ms upstream) | < 45 s | fake-upstream test |
| Idle RSS | < 128 MB | CI probe |
| Binary size | < 25 MB | CI |

Gates (all must pass — this is `make gate`):

1. **Transcript gate.** Every §7.3 command has golden transcripts
   (`tests/imap/*.txt`, Appendix B format); runner replays `C:` lines
   against a fixture DB and byte-compares `S:` lines. Same DB state ⇒
   byte-identical output (no hash-ordered iteration, UTC everywhere,
   pinned date fixtures — the family determinism rule).
2. **Unit gates.** Parser round-trips (wire ⇔ AST), envelope/
   bodystructure rendering against `tests/mime/*.eml` goldens, sync
   state machine transitions, writeback queue semantics.
3. **Integration gate.** `fake_upstream.nim` (scripted IMAP server
   built on the same parser) replays capture-shaped sessions: initial
   sync, incremental sync, UIDVALIDITY reset, writeback round-trip,
   mid-IDLE insert.
4. **Interop smoke gate (manual, per release).** Thunderbird, Apple
   Mail, mutt: add account → sync → read → flag → expunge → resync.
5. **Docs drift gate.** This PRD's pins (ports, capability set,
   response codes, schema columns) are checked against code constants
   by a small script — JZYR §7's golden discipline applied to a PRD.

## 14. Milestones

Strictly ordered; each ships tests + updated docs; nothing is "done"
without its gate. (Roadmap style per `docs/ROADMAP.md`.)

| # | Name | Deliverable | Gate |
|---|---|---|---|
| M0 | Skeleton + spike | repo (`nimaps/`, this PRD moves in), `.env` config, models + first migration, CLI skeleton, MIME/RFC 5322 parser spike (vendored minimal vs adopt — decision recorded), `make gate` harness | schema migrates clean; parser spike parses the golden `.eml` corpus; budgets table wired into CI |
| M1 | IMAP read core | parser, session FSM, `commands.nim` M1 rows, seeded fixture mailbox, transcript runner | transcript gate green for M1 rows; mutt smoke read-only; cold-start budget |
| M2 | Fetcher | upstream client, sync algorithm, folder reconcile, backoff, STARTTLS + implicit TLS, NAMESPACE | integration gate (initial + incremental sync, fake upstream); Thunderbird smoke against a live mailbox |
| M2.5 | **SMTP receive** | RFC 5321 receiver on :25/:2525 — greeting, EHLO, `MAIL`/`RCPT`/`DATA` (dot-stuffing, size + line caps), `RSET`/`QUIT`, `250` only after the message is in SQLite; local-recipient-only (`RCPT` for an unknown mailbox → `550`) | `make gate` (SMTP dialogue suite + real-sender smoke) |
| M2.5b | **Provisioning + optional upstream** | `store.ensureInbox` as the single delivery-target construct; `mailbox add` provisions the `INBOX`; idempotent `mailbox provision`; migration 002 (`mailboxes.fetch_enabled`) so an SMTP-only mailbox needs no upstream, the fetcher skips it and `sync` refuses it | `make gate` (provision suite: create/reactivate/idempotence/isolation + the refusal); dev e2e with no SQL and no dummy upstream |
| M3a | **TLS** | one `tlsutil.nim`, 993 implicit / 143 STARTTLS / 25 STARTTLS / 465 implicit, session state discarded across an upgrade, per-connection capability, 15 s handshake deadline, TLS 1.2 floor | `tests/test_tls.nim` + `scripts/tls-floor-check.sh` |
| M3b | **Robustness** | §7.9's three Defect rules; bounded MIME offsets; MIME recursion cap (§12); total JSON accessors; tagged replies on error; idle + per-read deadlines; connection cap | `tests/test_robust.nim` (57 checks) + `scripts/liveness-check.sh` |
| M3c | **Write verbs** | spec Group A: `UID` prefix, `STORE`, `EXPUNGE`/`CLOSE`/`CHECK`/`UNSELECT`, expunge renumbering, `suppressExpunge` | transcripts `09`–`13`; §13 SELECT/FETCH budgets met |
| M3d | **Query** | **landed**: `SEARCH` full key set → SQL, `COPY`; migration 003 (`date_ts`, `internal_ts`, `messages_keywords`); one shared UID allocator across SMTP/fetcher/COPY | transcripts `13_search.txt`, `14_copy.txt`; robust 149; SEARCH budget met |
| M3e | **Namespaces + authoring** | spec Groups C/D: `CREATE`/`DELETE`/`RENAME`, `SUBSCRIBE`/`UNSUBSCRIBE`, `NAMESPACE`, `ID`, `APPEND`, D3 boundary matching; `LIST-EXTENDED`/`SPECIAL-USE` **deferred** (SPEC-PARITY D2, decided: no value until C1-driven folders exist) | transcripts `18`–`21`; MIME suite gains the boundary fixture |
| M3f | **Push** | spec Group E: event bus, `IDLE`, unsolicited `EXISTS`/`EXPUNGE`/`FETCH` with §7.8 ordering | transcript `22`/`23`; end-to-end pin: fetcher commit mid-IDLE ⇒ client sees `EXISTS` inside the §13 budget |
| M3g | **Abuse resistance** | spec Group G: per-source login failure counter (§12's existing pin, unimplemented until now), hashing off the event loop | `tests/test_tls.nim` auth suite; a hash burst must not stall another listener |
| M4 | Protocol hardening | spec Groups F/H: `Received:` header, envelope validation, `SMTPUTF8`, `BDAT`, DSN; column projection, `SELECT` cost, `\Recent` (migration 004), quota, upstream expunge | `scripts/dev-e2e.sh` updated for `Received:`; §13 budgets gated |
| M4 | Writeback + admin (was: protocol hardening) | `upstream_writeback` lanes (§8.4), CLI complete (§10), `nimaps_admin` HTTP (JZyr skin, separate process) | writeback round-trip integration test; doctor/health scripted in systemd unit |
| M5 | Ops hardening | spec Group I: backup/restore, graceful shutdown, cert reload, fetcher supervision, `rekey`; systemd unit + `ExecStartPre=doctor`, backup runbook (`VACUUM INTO` nightly), rotation (`rekey`), fail2ban pin tuned, README/operator docs | restore-from-backup drill passes on a fresh box |

## 15. Standing rules

- New IMAP behavior ⇒ (a) RFC section cited here, (b) transcript(s),
  (c) capability note, (d) the drift-gate constants updated. The PRD
  leads the code; code diverging from a pin amends the PRD first.
- One construct per concept (Law 2): one parser (server + fetcher), one
  config story (`.env` + table rows), one DB driver, one way to say
  "not yet synced".
- No inflector, ever. No second ORM, no second protocol core, no
  shadow SMTP/POP3 "just for testing".
- Released behavior is never broken (Law 3): transcript goldens are
  regression tests forever; pins only tighten, never silently move.
- Plain Jazzy remains legal wherever JZyr has no form (the boundary
  rule, `docs/JZYR.md` §5.10); `await` stays explicit.
- Determinism in everything test-visible: stable sorts, UTC, pinned
  randomness in fixtures (no wall clock, no hash iteration).
- SQLite only (`docs/JZYR-AR.md` §1 contract). If Postgres ever
  becomes real, it lands as its own PRD, not a flag.

## 16. Open items

1. **CONDSTORE / QRESYNC** (RFC 7162/5162): MODSEQ columns are cheap
   (`messages.modseq` int, bumped on flag writes); the protocol skin
   waits for a client that needs it. Not before M4.
2. **FETCH BINARY** (RFC 3516) and **COMPRESS=DEFLATE** (RFC 4978):
   both pure-wins for phone clients; sized only after M3.
3. **RFC 2047 decoding in SEARCH header keys** and UTF-8 mailbox names
   (RFC 6855): currently raw-byte substring / IMAP-ASCII names.
4. **Retention policy** (`max_age_days` per mailbox, prune at poll).
   Until then: cache grows until expunged.
5. **Metrics**: structured logs today; Prometheus endpoint only if
   `doctor` proves insufficient in production.
6. **Multiple upstreams per nimaps account** and **shared mailboxes**:
   out of scope by pin (§3.2); revisit with a real second user.
7. **Planet port**: when nimblyru's dialect R + WASI HTTP/TCP adapters
   land (`docs/JZYR.md` §9), nimaps is a candidate citizen — the
   protocol core is already pure-parse/render over an injected socket.
   Not a deliverable; tracked here so the port is never a surprise.
8. **Webmail**: permanently tempting, permanently out (`docs/JZYR.md`
   §5.10's boundary applied to products).

## Appendix A — reference `.env`

```sh
APP_ENV=production
DB_CONNECTION=sqlite
DB_DATABASE=/var/lib/nimaps/mail.sqlite

IMAP_ADDRESS=0.0.0.0
IMAP_PORT=993
IMAP_STARTTLS_PORT=143
TLS_CERT_FILE=/etc/letsencrypt/live/imap.example.net/fullchain.pem
TLS_KEY_FILE=/etc/letsencrypt/live/imap.example.net/privkey.pem

NIMAPS_SECRET_KEY=00112233…(64 hex chars)
LOG_LEVEL=info
```

## Appendix B — golden transcript format

Golden transcripts may use a **second connection** (added 2026-11-08,
for the S7 gate): a `C2: ` line is *sent* on a second connection and a
`S2: ` line asserts bytes *read* from it; `C: `/`S: `/`S-: ` keep
addressing connection 1. The second connection opens lazily at its
first `C2:` step and its greeting is consumed by the runner, not
asserted (connection 1's greeting stays the asserted one). Steps run
strictly in file order, so a two-session transcript interleaves
deterministically: an event published while connection 2 acts is queued
before connection 1's next flush point (§7.8).

`tests/imap/select_fetch.txt` (fixture DB pinned; `C:` client, `S:`
server; bytes compared exactly, CRLF shown):

```text
S: * OK [CAPABILITY IMAP4rev1 SASL-IR UIDPLUS IDLE] nimaps 0.3 ready
C: a1 LOGIN "ada@example.net" "s3cret"
S: a1 OK [CAPABILITY IMAP4rev1 SASL-IR UIDPLUS IDLE] logged in
C: a2 SELECT INBOX
S: * FLAGS (\Answered \Flagged \Deleted \Seen \Draft)
S: * OK [PERMANENTFLAGS (\Answered \Flagged \Deleted \Seen \Draft \*)] flags
S: * 12 EXISTS
S: * 2 RECENT
S: * OK [UNSEEN 1] first unseen
S: * OK [UIDVALIDITY 1727702401] uidvalidity
S: * OK [UIDNEXT 4213] next uid
S: a2 OK [READ-WRITE] selected
C: a3 UID FETCH 4212:* (FLAGS INTERNALDATE ENVELOPE)
S: * 12 FETCH (UID 4212 FLAGS (\Seen) INTERNALDATE "30-Sep-2026 12:03:11 +0000" ENVELOPE ("Tue, 29 Sep 2026 22:03:10 -0400" "Weekly status" (("Ada Lovelace" NIL "ada" "example.net")) (("Ada Lovelace" NIL "ada" "example.net")) (("Ada Lovelace" NIL "ada" "example.net")) ((NIL NIL "team" "example.net")) NIL NIL NIL "<m4212@example.net>"))
S: a3 OK fetched
C: a4 IDLE
S: + idling
S: * 13 EXISTS
C: DONE
S: a4 OK IDLE terminated
C: a5 LOGOUT
S: * BYE nimaps signing off
S: a5 OK logout complete
```

Fixture-DB pins keep timestamps deterministic: every golden message's
`internal_date` is fixed by the fixture, never by the runner's clock.

## Appendix C — normative references

| RFC | Subject |
|---|---|
| RFC 3501 | IMAP4rev1 (the serve contract) |
| RFC 5321 | SMTP — the receive path (the MX role) |
| RFC 5322 | Internet message format (the received message) |
| RFC 2177 | IDLE |
| RFC 2342 | NAMESPACE |
| RFC 4315 | UIDPLUS (untagged UID replies, APPENDUID/COPYUID) |
| RFC 4616 | PLAIN SASL (AUTHENTICATE) |
| RFC 5530 | response codes |
| RFC 2595 / 8314 | STARTTLS / implicit-TLS deployment |
| RFC 5322 | message format (parsing) |
| RFC 2045–2049 | MIME (tree, encodings) |
| RFC 2047 | encoded words (subject decoding at insert) |
| `docs/JZYR.md`, `docs/JZYR-AR.md` | the Ruby semantic skin this codebase speaks |
