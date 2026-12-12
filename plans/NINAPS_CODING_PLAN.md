# NINAPS_CODING_PLAN — serveur mail « SMTP-in, IMAP-out » en NINA-78 (CP-76+)

Design source : `DISCOVERY.md` §43, PRD source : `plans/NINAPS_PRD.md`
(ex-NIMAPS, PRD Nim). Objectif : porter le produit NINAPS sur NINA-78 —
réception SMTP (RFC 5321) + service IMAP4rev1 (RFC 3501) + fetcher IMAP
upstream, un seul « fichier » de stockage (`Property` + `Graph`
persistant), un acteur par connexion, contrats DbC par méthode.
Jamais d'envoi (pas de SMTP sortant), comme le PRD.

## 0. Principes directeurs (hérités du PRD §15 + famille NINA-78)

- Un acteur par connexion TCP (comme REGAL), un acteur par mailbox
  fetcher. Pas de threads, pas de mémoire partagée.
- Un seul parser IMAP/SMTP, dogfoodé serveur et client fetcher.
- Stockage : `Property` (mailboxes, flags, file writeback) + `Graph`
  persistant CP-66 (mailbox → dossier → message, historique `.ghist`).
- Transcripts golden façon famille (`C:`/`S:`), fixtures épinglées,
  déterminisme total (UTC, pas d'horloge dans les tests).
- Contrats DbC sur chaque méthode publique (pattern CP-75).
- Hors scope : TLS (proxy frontal), bcrypt (builtin C ou acteur dédié),
  SQL (balayage dénormalisé).

## 1. Arborescence

```
examples/ninaps/
  ninaps.nina          point d'entrée CLI : serve / mailbox / sync / doctor / health
  lib/
    imap_parser.nina   parser wire IMAP (atoms, quoted, {n} literals, listes, CRLF)
    imap_session.nina  FSM not-auth/auth/selected, un acteur par connexion
    imap_commands.nina une méthode par commande (CAPABILITY…IDLE)
    imap_respond.nina  rendu des réponses (ENVELOPE/BODYSTRUCTURE depuis JSON stocké)
    smtp_server.nina   récepteur RFC 5321 (:25/:2525) : EHLO/MAIL/RCPT/DATA/RSET/QUIT
    mime_parse.nina    RFC 5322 headers/adresses, RFC 2047, arbre MIME (RFC 2045/2046)
    fetcher.nina       client IMAP upstream + sync incrémental UID + backoff
    store.nina         couche d'accès Property/Graph (ensureInbox, flagColumns, uid allocator)
    mailbox_cli.nina   mailbox add/list/remove/rekey, provision, doctor, health
  tests/
    run_ninaps_imap.sh   transcripts golden IMAP (M1)
    run_ninaps_smtp.sh   dialogue SMTP + fumée vrai expéditeur (M2.5)
    run_ninaps_fetch.sh  fake upstream NINA-78 : sync initial/incrémental/UIDVALIDITY (M2)
    run_ninaps_full.sh   e2e : SMTP in → IMAP out, IDLE mid-commit, writeback
    fixtures/*.eml       corpus mail golden
    transcripts/*.txt    C:/S: façon PRD annexe B (C2:/S2: 2e connexion)
```

## 2. Milestone N0 — IMAP read core (PRD M1)

### 2.1 Parser (`imap_parser.nina`)

- `ImapParser#parse_line(line)` -> objet commande (tag, verb, args) ;
  `require line_crlf_or_lf: line != nil` ; `ensure parsed_or_bad: result != nil`.
- Gestion littéraux `{n}` / `{n+}` : buffer borné `max_literal` 25 Mo,
  dépassement -> `NO [LIMIT]` ; `ensure bounded: @buf.length <= @max_literal`.
- Profondeur de listes ≤ 32 (pin PRD §12).

### 2.2 Session (`imap_session.nina`) — un acteur par connexion

- États `not_authenticated` / `authenticated` / `selected` ; `invariant
  state_valid: @state == "not_auth" || @state == "auth" || @state == "selected"`.
- `run()` : boucle `actor_receive` -> parser -> dispatch commande ->
  réponse CRLF ; `ensure always_tagged: toute commande reçoit un tagged`.
- `login(user, pass)` : lookup `Property` mailboxes, `require
  known_user: ...`, `ensure authed: @state == "auth"`.
- `select(name)` / `examine(name)` : bloc untagged épinglé PRD §7.4
  (FLAGS, PERMANENTFLAGS, EXISTS, RECENT, UNSEEN, UIDVALIDITY, UIDNEXT).
- `fetch`, `list`, `lsub`, `status`, `capability`, `noop`, `logout`.
- IDLE (N3) : `actor_receive` bloquant, `+ idling`, re-poll 29 min.

### 2.3 Store (`store.nina`)

- `ensure_inbox(mailbox)` : construct unique de livraison (PRD §7.5,
  M2.5b) ; `ensure inbox_exists: inbox_of(mailbox) != nil`.
- `flag_columns` : mapping unique flag → colonne (PRD §7.6), partagé
  SMTP/fetcher/STORE.
- Allocateur UID monotone par dossier (PRD M3d : partagé SMTP/fetcher/COPY).

### 2.4 Tests N0

- `tests/run_ninaps_imap.sh` : replay de transcripts `C:` sur DB
  fixture, comparaison octet des `S:` (runner façon PRD annexe B, avec
  `C2:`/`S2:` pour la 2e connexion).
- `make test`, golden, check-alloc.

## 3. Milestone N1 — Fetcher (PRD M2)

- `fetcher.nina` : un acteur par mailbox, timers `tcp_poll` + intervalle
  de poll (jitter ±10 %), backoff exponentiel (×2, plafond 30 min).
- Sync : LOGIN upstream → LIST → reconcile dossiers → `UID FETCH
  <last+1>:* (UID FLAGS INTERNALDATE RFC822.SIZE ENVELOPE BODY.PEEK[])`
  par lots de 100, commit par lot ; `BODY.PEEK[]` partout (jamais de \Seen
  upstream).
- UIDVALIDITY upstream changé = reset dossier (bump uidvalidity, wipe,
  resync) — PRD §8.3.
- Bus d'événements : insert → `actor_send` `EXISTS` aux acteurs session
  SELECTed sur le dossier.
- Tests : `run_ninaps_fetch.sh` avec `fake_upstream.nina` (serveur IMAP
  scripté sur le même parser) : sync initial, incrémental, reset
  UIDVALIDITY, latence IDLE < 200 ms (budget PRD §13).

## 4. Milestone N2 — Réception SMTP (PRD M2.5 / M2.5b)

- `smtp_server.nina` : :25 (prod) / :2525 (dev) ; greeting, EHLO + extensions,
  `MAIL`/`RCPT`/`DATA` avec dot-stuffing, caps taille 25 Mo / ligne 1000,
  `RSET`/`QUIT` ; `250` **uniquement après commit Property** ; RCPT
  inconnu -> `550` (livraison locale provisionnée uniquement, PRD §7.5).
- Parse MIME à l'insert (une fois pour toutes, PRD §6.2) : envelope JSON +
  bodystructure JSON + colonnes de recherche dénormalisées + blob brut.
- `mailbox add` provisionne l'INBOX dans la même opération ; `mailbox
  provision` idempotent ; `fetch_enabled = false` = smtp-only (jamais
  polled, `sync` refuse).
- Tests : `run_ninaps_smtp.sh` (dialogue golden + fumée vrai expéditeur).

## 5. Milestone N3 — Verbes d'écriture + query + push (PRD M3)

- `STORE` (+/−FLAGS, .SILENT) : écrit colonnes, écho FETCH non sollicité
  à la session actrice et aux autres sessions SELECTed ; writeback
  `FlagWrite` si `upstream_writeback` (file Property, drain FIFO par le
  fetcher, backoff).
- `EXPUNGE`/`CLOSE`/`CHECK`/`UNSELECT` : renumérotation lower→higher
  épinglée par transcript ; `CLOSE` sans EXPUNGE non sollicité.
- `UID` prefix (FETCH/STORE/SEARCH/EXPUNGE/COPY) ; `COPY`/`APPEND` local
  d'abord.
- `SEARCH` : jeu de clés RFC 3501 §6.4.4 complet, compilé en balayage sur
  colonnes dénormalisées ; dates comparées en unix seconds (`internal_ts`,
  `date_ts`) jamais en texte ; `BODY` = corps seul, `TEXT` = headers +
  blob ; `CHARSET` US-ASCII/UTF-8 sinon `NO [BADCHARSET]` ; résultat vide =
  `* SEARCH` nu.
- `IDLE` (RFC 2177) : `+ idling`, updates non sollicités à tout moment,
  re-poll serveur 29 min, DONE ; ordering PRD §7.8 (publish = enqueue
  synchrone, jamais d'écriture socket dans une transaction).
- `CREATE`/`DELETE`/`RENAME`/`SUBSCRIBE`/`UNSUBSCRIBE` locaux uniquement
  (DELETE refusé sur dossier upstream-mappé) ; `NAMESPACE` = `("" "/")
  NIL NIL` ; `ID`.
- Tests : transcripts `09`–`23` façon PRD ; budget SELECT < 200 ms sur
  dossier 50k messages.

## 6. Milestone N4 — Admin + ops (PRD M4/M5)

- CLI `ninaps.nina` : `serve`, `mailbox add/list/remove/rekey/provision`,
  `sync [email]`, `doctor`, `health` (exit 0/1) — builtins CP-75
  (`args`, `read_line`, `list_dir`, `path_kind`) + `require`.
- Admin HTTP REGAL (un acteur par connexion) : CRUD mailboxes, `/health`,
  token `ADMIN_TOKEN`.
- Supervision : fork-per-actor + hot restart pour les acteurs fetcher et
  sessions longues ; graceful shutdown ; runbook backup (copie du fichier
  Property/Graph + `VACUUM INTO` n/a — snapshot CP-66).
- Rate limiting : acteur LRU keyed par adresse source, refus avant hash
  (pin PRD §12), 5 échecs / 60 s.

## 7. Nouveaux builtins C envisagés (à scoping fin)

- Aucun bloquant pour N0–N2. Candidats N3/N4 : `tcp_peer_addr()` (rate
  limit + logs), `time_now()` déterministe en test (fixture), `hash_password`
  (bcrypt/PBKDF2 hors scheduler, pin PRD §12), `tls_*` (hors scope, proxy).

## 8. Budgets et gates (hérités PRD §13, adaptés)

- SELECT dossier 50k messages < 200 ms ; FETCH ≤ 5 Mo < 50 ms ; lot 100
  headers < 300 ms ; latence IDLE commit→EXISTS < 200 ms ; RSS idle
  < 128 Mo ; binaire `compile` < 25 Mo.
- Gates : transcripts golden byte-exact ; tests unitaires parser/MIME/sync ;
  intégration fake-upstream ; fumée mutt/Thunderbird (manuel) ; drift-gate
  des constantes PRD (ports, capabilities, codes) vs code.

## 9. Hors scope (pins)

- Pas de SMTP sortant, pas de POP3, pas de LMTP/Maildir, pas de sieve/spam,
  pas de webmail, pas d'ACL multi-utilisateurs (PRD §3.2).
- Pas de TLS dans le process (proxy frontal), pas de CONDSTORE avant N4,
  pas de BINARY/COMPRESS avant N3.
- Pas d'inflecteur, pas de second parser, pas de « shadow protocol ».
