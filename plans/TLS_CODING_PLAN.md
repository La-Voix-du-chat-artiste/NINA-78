# TLS_CODING_PLAN — TLS via mbedtls vendor (CP-82, DISCOVERY §51 Option B)

Design source : `DISCOVERY.md` §51. Objectif : donner à NINA-78 une surface
TLS C minimale (client + serveur) en vendant **mbedtls**, build optionnel
`make NINA78_TLS=1`, sans toucher au VM scalaire. Hors scope : proxy frontal
(Option A, posture documentée), TLS maison (Option C rejetée), mTLS, rotation
auto des certificats, OCSP.

**Statut (implémenté, variante OpenSSL système)** : `make NINA78_TLS=1`
compile `src/tls.c` contre OpenSSL (`pkg-config openssl`, sinon
`-lssl -lcrypto`) ; sans le flag, stubs sans dépendance. Builtins
`tls_available`, `tls_server_new`, `tls_accept`, `tls_connect`,
`tls_starttls`, `tls_is_active`, `tls_last_error` (+ alias
`tls_read`/`tls_write`/`tls_close`) ; `tcp_read`/`tcp_write`/`tcp_close`/
`tcp_poll` sont transparents après upgrade. IMAP et SMTP implémentent
STARTTLS (état de session jeté, buffer en clair écarté, CAPABILITY/EHLO
mis à jour) ; le client upstream gère STARTTLS et TLS implicite
(`NINAPS_UPSTREAM_TLS=starttls|tls`, `NINAPS_UPSTREAM_CA_FILE`). Gate :
`tests/run_ninaps_tls.sh`. Les listeners serveur implicites 993/465 ne
sont pas encore ajoutés (seuls STARTTLS côté serveur et TLS implicite
côté client le sont).

## 0. Phase 0 — gate PRIVACYREQUIRED (pure Nina, sans TLS)

But : fermer le gap « auth en clair » tant que TLS n'est pas là.

- `examples/ninaps.DS41/imap_session.nina` : `@tls_active` par connexion
  (false par défaut) ; `cmd_login` / `cmd_authenticate` répondent
  `NO [PRIVACYREQUIRED]` si pas de TLS et `NINAPS_ALLOW_INSECURE` != 1
  (PRD §7.1).
- `smtp_server.nina` : même gate sur AUTH le jour où AUTH existe ;
  documenter le posture STARTTLS absent.
- `admin_server.nina` : pas de changement (posture proxy localhost).
- Contrats DbC : `require tls_active || allow_insecure` sur les chemins de
  login (pattern CP-75).
- Tests : nouvelle section gate (extension `tests/run_ninaps_n3.sh` ou
  `tests/run_ninaps_tls_gate.sh`) : LOGIN en clair -> `NO [PRIVACYREQUIRED]` ;
  avec `NINAPS_ALLOW_INSECURE=1` -> OK.
- Critère : 7 gates NINAPS verts + nouveau test vert.

**Statut (implémenté)** : gate présent dans `imap_session.nina`
(`@tls_active` + `@allow_insecure`, `NO [PRIVACYREQUIRED]` sur LOGIN et
AUTHENTICATE, `LOGINDISABLED` dans CAPABILITY) ; test A/B
`tests/run_ninaps_privacy.sh` (refus sans override, login OK avec
`NIMAPS_ALLOW_INSECURE=1`). Contrat DbC : `establish_session(canon)` porte
`require secure_login: @tls_active || @allow_insecure` en **prologue**
(`require` = précondition Eiffel évaluée à l'entrée de méthode — un require
en milieu de corps casserait le gate protocolaire, vérifié par test).
SMTP n'a pas d'AUTH implémenté : rien à gateer
pour l'instant. Phase 2 branchera `@tls_active = true` après STARTTLS.

## 1. Phase 1 — vendor mbedtls + builtins client

1.1 **Vendor** : mbedtls 3.6.x pinné (`vendor/mbedtls/` ou
`src/crypto/mbedtls/`), build minimal (ssl + x509 + crypto seulement).

1.2 **Makefile** : `NINA78_TLS=1` -> compile + link mbedtls ; sans la
variable, binaire inchangé (pattern CP-81 `NINA78_LLVM`).

1.3 **Allocateurs** : hooks `mbedtls_platform_set_calloc_free` branchés sur
l'arène ; `make check-alloc` doit rester vert ; dette de non-libération
documentée (arène monotone, voir DISCOVERY §51.2.4).

1.4 **Builtins** (`src/builtins.c` + allow-list `resolve.c`) :
`tls_connect(host, port, ca_file) -> int`,
`tls_starttls(conn, ca_file) -> bool`, `tls_read(conn, max) -> String`,
`tls_write(conn, data) -> int`, `tls_close(conn)`. Contrats C : types des
arguments, fichiers lisibles, parse certificat ; erreurs `SP_ERR_TLS` +
message mbedtls.

1.5 **Tests unitaires** : certificats auto-signés de test (fixtures) ;
`tls_connect` vers un serveur mbedtls local de test ; round-trip
read/write ; mauvais CA -> erreur ; `check-alloc` vert.

## 2. Phase 2 — serveur + intégration NINAPS

2.1 Builtins serveur : `tls_server_new(cert_file, key_file) -> int`,
`tls_accept(ctx, tcp_conn) -> int`.

2.2 `imap_session.nina` : commande **STARTTLS** (upgrade du fd courant,
reset des buffers de ligne), CAPABILITY indique STARTTLS uniquement si build
TLS ; `@tls_active = true` après upgrade (rebranche le gate Phase 0).

2.3 **TLS implicite** : config mailbox (ports 993/995) via `tls_connect`.

2.4 `smtp_server.nina` : STARTTLS + gate AUTH après TLS.

2.5 `admin_server.nina` : HTTPS via `regal.rb`, ou posture proxy maintenue —
choix documenté dans le PRD.

2.6 **Contrats DbC par méthode publique** (require/ensure), pattern CP-75.

2.7 Gates : `tests/run_ninaps_tls.sh` — STARTTLS upgrade + login après TLS +
refus avant TLS ; test SMTPS de bout en bout.

## 3. Phase 3 — non-bloquant + durcissement

3.1 Bio callbacks mbedtls non-bloquants + intégration `tcp_poll`/réacteur
(LIM-049) : un actor en attente TLS se suspend, le scheduler chạy le suivant.

3.2 Deadlines de handshake + caps de taille.

3.3 Arène par connexion (reset au close) ou dette GC phase 3 assumée et
documentée.

3.4 Bench : latence handshake, throughput TLS vs proxy frontal.

3.5 Docs : LIM-041 (`docs/limitations.md`) et `docs/grammar.md` §10 mis à
jour, README + DEVLOG CP-82.

## 4. Hors scope

- mTLS (certificats client), rotation auto, OCSP.
- Implémentation TLS 1.3 maison (rejetée §51.3).
- TLS sans build optionnel : le binaire par défaut reste sans TLS.

## 5. Critères de done

- `make NINA78_TLS=1` + `make test` + 7 gates NINAPS + gate TLS verts ;
  `make check-alloc` vert ; docs à jour (LIM-041, grammar §10, README,
  DEVLOG).
