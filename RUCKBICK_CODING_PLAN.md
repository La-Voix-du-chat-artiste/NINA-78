# RUCKBICK_CODING_PLAN — « nouveau git » par le graphe, actor-first (CP-71…73)

Design source : `DISCOVERY.md` §38 (`.ghist`), §39 (modèle Project/File/Line),
§40 (Ruckblick.nina, acteurs + commit → push → pull). Objectif : un mini
système de versionning dans un `Graph.open("repo.nina")` persistant,
avec historique append-only lisible en O(changed), des acteurs
Writer/Follower, puis push/pull entre deux bases. Tout le stockage passe
par MasgPack (CP-63) et le WAL (CP-66).

## 1. Sémantique (gelée)

- **Nœuds** : `(:Project {name, head_branch, created_at})`,
  `(:File {path})`, `(:Line {content, content_hash, changed_at, branch})`.
- **Arêtes** : `Project -[:HAS_FILE]-> File`, `File -[:HAS_LINE {n}]-> Line`.
- **Historique** : sidecar `path.ghist`, append-only, jamais tronqué par
  le checkpoint. Header : magic `GHST1` + identity word (hash du path).
  Frame par commit : `u64 generation` + MasgPack
  `["commit", branch, author, ts, [deltas…]]` où un delta =
  `["line", file_id, n, before_hash, after_hash]` ou
  `["file", path, before, after]`.
- **commit** = transaction persistante : nouveaux nœuds Line (jamais
  d'overwrite), frame `.ghist` append + fsync, watermark = génération.
- **branche** = duplication des nœuds Line avec `branch` = nom ; merge =
  comparaison `content_hash`, conflit → nœuds dupliqués, jamais d'overwrite.
- **Acteurs** (§40.1) : `Writer` (seul à écrire), `Follower` (lit
  `.ghist` jusqu'au watermark), `Server`/`Peer` (push/pull TCP).

## 2. Phases

### CP-71 — `.ghist` : historique de révisions du Graph (sidecar append-only)

- `src/graph.{h,c}` : `char *ghist_path`, `uint64_t generation`,
  `uint64_t watermark`. `sp_graph_ghist_append(g, record)` (u32 len +
  MasgPack, comme le WAL, + `fsync`), `sp_graph_ghist_read(g, from_gen,
  out_buf)` pour le Follower. Le checkpoint CP-66 **ne tronque pas**
  `.ghist`.
- Builtins : `g.history` → liste des générations ; `g.diff(r1, r2)` →
  deltas MasgPack entre deux révisions, O(changed) ; `g.watermark`.
- Tests : `tests/golden/core_graph_ghist.{rb,expect}` (commit, history,
  diff O(changed), reopen conserve l'historique) ; `make check-alloc`,
  `make test`, golden AST + bytecode.

### CP-72 — Ruckblick.nina : couche acteur Writer/Follower + commandes de base

- `lib/ruckblick.nina` (pur NINA-78) : spawn `Writer` (mailbox
  `[:commit, ops]` → applique les ops sur le graphe via le builtin, puis
  append `.ghist` + watermark), spawn `Follower` (répond `[:diff, r1, r2]`
  via `g.diff`). Commandes : `ruck add <file>` (lit le fichier, crée
  File + Line nodes), `ruck commit <msg>` (envoie au Writer),
  `ruck log` (Follower → `g.history`), `ruck diff r1 r2`.
- Le graphe est **owné par le Writer** : personne d'autre ne mute.
- Tests : `tests/ruckblick_basic.rb` (add → commit → reopen → log →
  diff), golden CLI + bytecode.

### CP-73 — push / pull entre deux bases (Server + Peer, TCP)

- `lib/ruckblick.nina` : `ruck serve <port>` spawn un `Server` (acteur
  par connexion TCP, comme REGAL) ; `ruck push <host:port>` /
  `ruck pull <host:port>` spawn un `Peer` qui échange le watermark puis
  les frames `.ghist` depuis W+1 (MasgPack sur le socket) ; le Server
  route les frames reçues vers son Writer.
- Conflit : deux branches sur la même Line → nœuds dupliqués, merge par
  `content_hash`.
- Tests : `tests/ruckblick_pushpull.rb` (deux `Graph.open` sur deux
  paths, push de l'un vers l'autre via socket loopback, pull inverse,
  vérification `diff` identique des deux côtés).

## 3. Fichiers et changements

- `src/graph.{h,c}` : champs `.ghist`, génération/watermark,
  `sp_graph_ghist_append/read`, builtins `history`/`diff`/`watermark`.
- `src/builtins.c`, `src/eval.c`, `src/codegen.c` : nouveaux builtins
  (pas d'OP nouveau).
- `lib/ruckblick.nina` : toute la logique acteur (Writer/Follower/
  Server/Peer) en NINA-78 pur.
- `tests/` : golden + scripts ci-dessus.

## 4. Tests

- `make test`, `make check-alloc`, golden AST + bytecode pour chaque CP.
- `tests/ruckblick_basic.rb`, `tests/ruckblick_pushpull.rb`.

## 5. Hors scope

- Packfiles / compression delta (chaque Line est un nœud entier).
- Résolution automatique de conflits (merge = duplication + hash).
- Multi-process distribué avec consensus (pas de Raft) ; push/pull
  synchrone (LIM-049 : le reactor `--io=reactor` est la piste).
- Scale au-delà de la RAM de l'arène (GC acteur §26 d'abord).
