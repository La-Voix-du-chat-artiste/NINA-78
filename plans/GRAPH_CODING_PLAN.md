# GRAPH_CODING_PLAN — Graph first-class natif C (CP-62)

Design source : `DISCOVERY.md` §32. Objectif : un type `SP_VAL_GRAPH`
en C (arène uniquement), style Glyphes-lite : nœuds/arêtes à labels,
poids float (CP-60), parcours BFS en C, persistance binaire via
`write_file`/`read_file` (CP-59). Jamais de pointeur mutable partagé
entre arènes : un graphe est `SP_COPY_UNSUPPORTED` (comme objet/classe).

## 1. Sémantique (gelée)

- `g = Graph.new` (builtin sans récepteur, nom de classe `Graph` réservé
  au niveau appel — comme `float(x)`, implémenté en builtin).
- `id = g.add_node(label, props)` : `label` String, `props` Hash (ou
  nil -> hash vide) -> id entier (u32 croissant, déterministe).
- `g.add_edge(src, dst, type, weight)` : ids entiers, `type` String,
  `weight` float (défaut `1.0f` si nil) ; arête orientée.
- `g.node(id)` -> Hash des props (nil si id inconnu ? non :
  `SP_ERR_INDEX`) ; `g.neighbors(id)` -> Array d'ids (ordre d'insertion
  des arêtes) ; `g.edges_from(id)` -> Array de `[dst, type, weight]`.
- `g.bfs(start, max_depth)` -> Array d'ids en largeur, ordre d'id.
- `g.size` -> Array `[nb_noeuds, nb_aretes]`.
- `g.save(path)` -> octets écrits ; `Graph.load(path)` -> graphe
  (sérialisation binaire : magic, version, counts, slots).
- Erreurs nommées : id inconnu -> `SP_ERR_INDEX` (10) ; mauvais type
  d'argument -> `SP_ERR_TYPE` (7) ; fichier illisible/corrompu ->
  `SP_ERR_IO` (3) ; arène saturée -> `SP_ERR_OUT_OF_MEMORY` (17).

## 2. Structure C (src/graph.{h,c}, nouveau)

```c
typedef struct SpGraphEdge {
    uint32_t dst;
    uint32_t type;      /* id interné (pool de noms du graphe) */
    double   weight;    /* CP-60 */
} SpGraphEdge;

typedef struct SpGraphNode {
    uint32_t label;     /* id interné */
    SpHash  *props;     /* clés String, arène */
    uint32_t edge_off;  /* offset dans le tableau d'arêtes (CSR) */
    uint32_t edge_len;
} SpGraphNode;

typedef struct SpGraph {
    SpGraphNode *nodes; size_t node_count, node_cap;   /* arène */
    SpGraphEdge *edges; size_t edge_count, edge_cap;   /* arène, CSR */
    char **names; size_t name_count, name_cap;         /* labels/types internés */
} SpGraph;
```

- Tout en `sp_arena_alloc` (check-alloc vert). Croissance x2 avec cap.
- Interning des labels/types : lookup linéaire (MVP, peu de labels).
- CSR : `add_edge` append dans `edges` + rebuild des offsets (MVP :
  recompute O(E) à chaque ajout — acceptable MVP, note LIM) ; ou
  simpler : adjacency par nœud en liste chaînée arène. **Choisir la
  liste chaînée par nœud au MVP** (ajout O(1)), CSR en enhancement.
- `bfs` : file d'ids en arène (array), visite en ordre d'id.

## 3. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/graph.{h,c}` (nouveau) | `SpGraph` + `sp_graph_new/add_node/add_edge/node/neighbors/bfs/save/load` (sérialisation binaire little-endian explicite) |
| `src/value.{h,c}` | tag `SP_VAL_GRAPH`, constructeur, deep-copy -> `SP_COPY_UNSUPPORTED`, égalité identité |
| `src/builtins.c` | `SP_RECV_GRAPH` + `fn_graph_new` (SP_RECV_NONE, nom `Graph`), `add_node`, `add_edge`, `node`, `neighbors`, `edges_from`, `bfs`, `size`, `save` ; `Graph.load` (SP_RECV_NONE) |
| `src/eval.c` | dispatch récepteur `SP_VAL_GRAPH` (même condition que String/Array/Hash) |
| `src/resolve.c` | noms `Graph`, `load` dans `is_builtin_name` ; méthodes graph dans la liste des noms de méthodes valides |
| `src/lexer.c` | rien (`Graph` est un CLASS_NAME — géré comme appel builtin, cf. `float`) |
| `src/codegen.c`, `src/bcvm.c` | builtins communs ; aucun opcode nouveau (Graph.new = appel builtin) |
| `tests/golden/core_graph_native.rb` (+ `.expect`) | CRUD + BFS + save/load round-trip dans `./tmp/` ; rejoué en bytecode |
| `tests/errors/graph_bad_id.rb`, `graph_load_corrupt.rb` | `SP_ERR_INDEX` (10), `SP_ERR_IO` (3) |
| `docs/grammar.md`, `docs/limitations.md` (LIM-063), `README.md`, `DEVLOG.md` | doc CP-62 |

## 4. Ordre d'implémentation

1. `graph.{h,c}` + tag valeur + `Graph.new` ; test manuel via golden.
2. `add_node`/`add_edge`/`node`/`neighbors`/`size`.
3. `bfs`.
4. `save`/`Graph.load` (binaire, magic `NGB1`) + tests round-trip.
5. eval dispatch + resolve + bytecode replay.
6. `make test` / `test-asan` / `check-alloc` / `run_golden_bc.sh`.
7. Docs + DEVLOG CP-62.

## 5. Points de vigilance

- `check-alloc` : 100 % arène, y compris la file BFS et les tampons
  de sérialisation (buffer pile 4096 + écriture par morceaux).
- Deep-copy : `SP_VAL_GRAPH` -> `SP_COPY_UNSUPPORTED` (acteur reçoit
  l'id, pas le graphe — documenté LIM-063).
- Sérialisation : magic + version + counts + CRC32 simple (ou somme de
  contrôle) ; fichier tronqué -> `SP_ERR_IO`.
- `Graph` est un CLASS_NAME : le parser produit un appel ; le resolver
  doit accepter `Graph` comme builtin (comme `float`).
- Pas de suppression de nœuds/arêtes au MVP (pas de tombstone).
