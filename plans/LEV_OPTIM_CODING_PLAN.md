# LEV_OPTIM_CODING_PLAN — optimisations simples du hot loop Levenshtein (CP-77)

Design source : `DISCOVERY.md` §45. Objectif : fermer une partie du gap
`--bytecode` 104 ms vs CRuby 59 ms sur `examples/levenshtein.nina`, avec
des primitives **générales** (pas spécifiques à l'algo). Hors scope : SIMD,
JIT du hot loop (§45.3).

## 1. Opcodes dédiés index (codegen.c + bcvm.c)

- Ajouter `OP_STR_GET` (String#[] entier) et `OP_ARR_GET`/`OP_ARR_SET`
  rapides : codegen émet l'opcode dédié quand le receveur statique est
  String/Array et l'index est un entier ; bcvm exécute sans
  `sp_builtin_dispatch` (pas de lookup de nom).
- `String#[]` reste dispo via builtin pour le mode AST (CP-76 inchangé).
- Tests : golden `core_unsupported.rb` inchangé ; nouveau golden
  `str_index.rb` (lecture, hors bornes -> nil) ; `make test` + golden
  bytecode/natif.

## 2. Builtin `Array#swap_with(other)`

- `a.swap_with(b)` échange les buffers internes (O(1), arena) ;
  contrat C : deux Array, tailles quelconques.
- Utilisé dans `examples/levenshtein.nina` à la place de la copie
  `prev[i] = curr[i]` (économie ~m écritures par ligne).
- Tests : golden `array_swap.rb` (contenu échangé, tailles différentes).

## 3. Mise à jour de l'exemple

- `examples/levenshtein.nina` : remplacer la copie de ligne par
  `prev.swap_with(curr)` ; garder `min3` inline (pas d'appel par cellule).

## 4. Bench + doc

- `sh tests/run_levenshtein_bench.sh` avant/après (AST, --bytecode, compile C,
  CRuby) ; figures dans README + DEVLOG CP-77.
- `make test`, `run_golden_bc.sh`, `run_golden_native.sh`, `check-alloc`.

## 5. Hors scope

- `Array#prefix_min` builtin (généralisation §45.2, à faire si le bench le
  justifie), SIMD, JIT hot loop.
