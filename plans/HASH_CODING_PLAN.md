# HASH_CODING_PLAN — Hash (table associative) + graphes par Hash (CP-49)

Design source : `DISCOVERY.md` §23. Objectif : un Hash MVP cohérent avec
les contraintes NINA-78 (arène monotone uniquement, deep-copy inter-arènes,
déterminisme, bytecode), plus la représentation de graphes par Hash de
listes d'adjacence — aucun type `Graph` dédié.

## 1. Sémantique (gelée)

- Littéral `{ "k" => v, ... }` ; `{}` = hash vide. Le parser distingue
  hash vs bloc par lookahead `=>` (sauvegarde/restauration d'état lexer,
  même patron que le moins unaire §5).
- Clés **String uniquement** ; `h[k]` absent -> `nil` ; `h[k] = v` insère
  ou écrase. Itération dans **l'ordre d'insertion**.
- API : `h[k]`, `h[k] = v`, `length`/`size`, `has_key(k)`, `keys`, `values`,
  `each { |k, v| ... }` (acteur-par-entrée, comme `Array#each`).
  (`key?` de Ruby est impossible : `?` n'est pas un caractère d'identifiant
  du lexer MVP -> `has_key`.)
- Égalité de hash : **identité** (pointeur), comme Array (MVP).
- Hash deep-copiable entre arènes (clés String + valeurs scalaires,
  arrays, hashes imbriqués ; objets/classes toujours refusés).
- Graphe : `g = {} ; g["a"] = ["b", "c"]` — rien de plus au MVP (LIM-051).

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/hash.{h,c}` (nouveau) | `SpHash` : 256 seaux chaînés en arène + liste d'insertion (head/tail) ; FNV-1a ; `sp_hash_new/set/get/length`, deep-copy |
| `src/value.{h,c}` | tag `SP_VAL_HASH`, constructeur/accesseur, égalité identité, deep-copy récursif |
| `src/lexer.{h,c}` | token `SP_TOK_FATARROW` (`=>`) |
| `src/parser.c` | `SP_NODE_HASH_LIT` ; désambiguation `{` par lookahead `=>` |
| `src/ast.{h,c}` | kind `SP_NODE_HASH_LIT` (nom, dump) |
| `src/resolve.c`, `src/contract.c` | cas littéral |
| `src/eval.c` | eval littéral, `[]`/`[]=` sur hash (clé String exigée), dispatch méthodes hash, garde arithmétique |
| `src/builtins.{h,c}` | `SP_RECV_HASH` + `length`/`size`/`has_key`/`keys`/`values`/`each` |
| `src/codegen.{h,c}`, `src/bcvm.c` | `OP_HASH_LIT` (u32 n paires), `OP_INDEX`/`OP_INDEX_SET` sur hash, builtins hash en bytecode |
| `tests/golden/core_hash.rb`, `tests/golden/core_graph.rb`, `tests/errors/hash_bad_key.rb` | tests golden + erreur, rejoués en bytecode |
| `docs/grammar.md`, `docs/limitations.md` (LIM-051), `README.md`, `DEVLOG.md` | doc CP-49 |

## 3. Ordre d'implémentation

1. `hash.{h,c}` + valeur (tag, deep-copy) — tests unitaires value_copy.
2. Lexer `=>`, parser littéral hash, AST.
3. eval : littéral, index, méthodes builtins.
4. Bytecode : `OP_HASH_LIT`, index, builtins.
5. Tests golden (interprété + bytecode), erreurs, `make test` / `test-asan` / `check-alloc`.
6. Docs + DEVLOG CP-49.

## 4. Points de vigilance

- `check-alloc` : toute allocation via `sp_arena_*` uniquement.
- Deep-copy hash : récursion avec `SP_COPY_DEPTH_MAX`, clés recopiées.
- `each` hash : message `[clé, valeur]` (tableau de 2) pour 1 ou 2 params,
  comme `Array#each` avec `|x, i|`.
- Ordre d'insertion : la liste chaînée head/tail doit être maintenue par
  `sp_hash_set` (update ne déplace pas).
- Pas de `delete` au MVP -> pas de tombstone.
