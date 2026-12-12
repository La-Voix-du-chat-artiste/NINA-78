# GRAPH_WAL_CODING_PLAN — Persistance Graph : snapshot + WAL + checkpoint (CP-66)

Design source : `DISCOVERY.md` §36. Objectif : un graphe persistant
`Graph.open(path)` dont chaque mutation append un delta MasgPack sur
`path.wal` (O(1)), avec snapshot `save` et checkpoint auto quand le
dernier acteur meurt. Rétrocompatible : `Graph.new` reste 100 %
in-memory, `Graph.load` reste snapshot-seul.

## 1. Sémantique (gelée)

- `g = Graph.open(path)` : snapshot `path` + replay `path.wal` ;
  graphe neuf si aucun des deux n'existe. Marque `g.persist = true`,
  `g.path = path`, `g.dirty = false`.
- Mutations sur graphe persistant (`add_node`, `add_edge`, + `set` /
  `drop` de CP-65) : mutation en mémoire + append delta sur
  `path.wal` + `dirty = true`. Jamais de reserialize.
- `g.save(path)` : snapshot complet ; si `path == g.path`, tronque
  `path.wal` et `dirty = false`.
- `g.checkpoint` : si persistant && dirty -> `save(g.path)`.
- Checkpoint auto : à la mort du dernier acteur (scheduler vide),
  checkpoint de tout graphe persistant dirty du superviseur.
- `Graph.load(path)` : inchangé (snapshot seul, `persist = false`).
- Delta MasgPack (CP-63) : `["add_node", label, props]`,
  `["add_edge", src, dst, type, w]`, `["set", id, key, val]`,
  `["drop", id]`.

## 2. Structure C (src/graph.{h,c})

```c
typedef struct SpGraph {
    ... champs CP-62 ...
    char    *path;      /* arène, NULL si non persistant */
    bool     persist;
    bool     dirty;
} SpGraph;
```

- `sp_graph_wal_append(SpArena*, SpGraph*, const char *op, ...)` :
  sérialise le delta en MasgPack (masgpack.c) + `append_file`.
- `sp_graph_wal_replay(SpArena*, SpGraph*, const char *buf, size_t len)` :
  lit `path.wal`, unpack chaque record, applique via les mêmes
  internes que les builtins (`sp_graph_add_node`, `sp_graph_add_edge`,
  `sp_graph_set_prop`, `sp_graph_drop`).
- `sp_graph_open(SpArena*, const char *path, SpError*)` : read_file
  snapshot -> `sp_graph_deserialize` ; read_file `path.wal` -> replay.

## 3. Fichiers et changements

- `src/graph.{h,c}` : champs persist/dirty/path, wal_append,
  wal_replay, sp_graph_open, hook `sp_graph_touch(g, op, ...)` appelé
  par chaque mutation si `g->persist`.
- `src/builtins.c` : builtin `open` (SP_RECV_NONE, 1 arg) -> sentinel
  classe Graph ; `checkpoint` (SP_RECV_GRAPH, 0 arg) ; `save` tronque
  le WAL si même path ; `add_node`/`add_edge` appellent le hook.
- `src/scheduler.c` : à la vidange du scheduler (dernier acteur mort),
  itérer les graphes persistants du superviseur et checkpoint ceux
  qui sont dirty (registry des graphes persistants, ou flag global).
- Bytecode : builtins communs, aucun OP nouveau.

## 4. Tests

- `tests/golden/core_graph_wal.{rb,expect}` : open, mutations, save,
  reopen -> état identique ; WAL rejoué après « crash » (open sans
  save intermédiaire).
- `tests/graph_wal.rb` : 1 000 add_edge sur graphe persistant, crash
  simulé (pas de save), reopen -> 1 000 arêtes ; checkpoint auto.
- `make check-alloc` vert ; `make test` ; golden AST + bytecode.

## 5. Hors scope

- WAL compacté en snapshot partiel (compaction incrémentale Glyphes
  avancée) — `save` full suffit au MVP.
- Concurrence multi-processus sur le même path (lock fichier) —
  enhancement.md.
