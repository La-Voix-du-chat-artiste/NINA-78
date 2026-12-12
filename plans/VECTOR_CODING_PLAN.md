# VECTOR_CODING_PLAN — type Vector first-class, Option A de DISCOVERY §46 (CP-78)

Design source : `DISCOVERY.md` §46 (Option A « Vector logiciel »). Objectif :
un buffer contigu de `double` dans l'arène + opérations élémentaires en
builtins C (auto-vectorisées par le compilateur, NEON sur arm64), pour
adresser « pas de SIMD dans NINA-78 » sans toucher au VM scalaire.
Hors scope : NEON explicite (CP-79), opcodes vectoriels (Option C rejetée
§46.4), vectorisation auto des boucles `while` (§46.5), Vector de Decimal.

## 1. Type runtime `SP_VAL_VECTOR` (src/vector.h, src/vector.c)

- `typedef struct SpVector { size_t len; double *data; } SpVector;` — `data`
  alloué dans l'arène (`sp_arena_alloc`), jamais de `SpValue` par élément.
- `value.h/.c` : `SP_VAL_VECTOR` dans l'enum (avant `SP_VAL_OBJECT`),
  `sp_value_vector()`, `sp_value_as_vector()` ; `sp_value_copy` entre arènes
  -> `SP_COPY_UNSUPPORTED` (comme Graph CP-62 / Property CP-64, LIM-063/065)
  ; égalité par identité ; `to_s` -> `"#<Vector len=N>"`.
- `sp_vector_new(arena, len)` (zéro-rempli), `sp_vector_get/set` avec
  normalisation d'index négative façon Array (`sp_array_normalize_index`).

## 2. Builtins (src/builtins.c + resolve.c si noms globaux)

Récepteur `SP_RECV_VECTOR` (nouvelle valeur de l'enum récepteur) :

- `Vector.new(n)` — constructeur de classe (comme `Graph.new`), `n >= 0`,
  plafond `SP_MAX_VECTOR_LEN` (ex 16M) -> `SP_ERR_LIMIT`.
- `v[i]` / `v[i] = x` — via `[]`/`[]=` comme String (CP-76) : dispatch AST
  (eval.c `eval_index_read`/`eval_index_write`) + `OP_INDEX`/`OP_INDEX_SET`
  inline en bytecode (bcvm.c), hors bornes lecture -> nil, écriture -> append
  si `i == len` sinon `SP_ERR_INDEX`.
- `v.size` / `v.length` -> entier.
- Ops élémentaires (contrat C : tailles égales pour les binaires) :
  `v.add!(w)`, `v.sub!(w)`, `v.scale!(k)`, `v.dot(w)` -> Float,
  `v.sum` -> Float, `v.map_square!`, `v.fill!(x)`.
- Retour : `add!`/`sub!`/`scale!`/`map_square!`/`fill!` retournent self
  (chaînage), `dot`/`sum` retournent un Float.

## 3. Câblage dispatch

- `resolve.c` : rien pour les méthodes (récepteur typé) ; `Vector` comme nom
  de classe si constructeur global (sinon classe builtin façon Graph).
- `eval.c` : `eval_index_read`/`eval_index_write` routent `SP_VAL_VECTOR` ;
  les appels de méthodes passent par la table builtins existante
  (`SP_RECV_VECTOR`).
- `bcvm.c` : `OP_INDEX`/`OP_INDEX_SET` ajoutent le cas `SP_VAL_VECTOR`
  (inline, comme Array) ; `OP_SEND` fonctionne via la table builtins.
- `native_arm64.c` : aucun changement (repli interpréteur pour les nouveaux
  opcodes, comme OP_INDEX).

## 4. Sérialisation MasgPack (src/masgpack.c)

- `SP_VAL_VECTOR` -> ext ou array de Float : format `VEC1` + u32 len + len
  doubles (binaire, 8 o/élément) ; désérialisation -> `SP_ERR_UNSUPPORTED`
  si type inconnu (cohérent LIM-064). Property pourra alors persister un
  Vector.

## 5. Tests

- Golden `vector_basics.{rb,expect}` : new/size/index/hors-bornes/add!/scale!/
  dot/sum/map_square!/fill!/swap de tailles ; `vector_index_write` (append +
  SP_ERR_INDEX hors bornes) ; `vector_masgpack` round-trip via Property ou
  builtin de test.
- `tests/unit/` : `sp_value_as_vector`, copy inter-arènes -> UNSUPPORTED.
- `make test`, `run_golden.sh`, `run_golden_bc.sh`, `run_golden_native.sh`,
  `check-alloc`.

## 6. Bench + doc

- `examples/vector_bench.nina` + `tests/run_vector_bench.sh` : produit
  scalaire 1M floats + add! 1M, en AST / --bytecode / compile-C, vs CRuby
  (`Array#each` + `inject`) et vs boucle `while` NINA sur Array de Float ;
  wall clock (`clock_ms`) + peak RSS (`/usr/bin/time -l`).
- Figures README (section Benchmarks) + DEVLOG CP-78 ; LIM-067 dans
  docs/limitations.md (Vector non partageable entre acteurs, NEON = CP-79).
- DISCOVERY §46 reste la source ; ce plan couvre Option A uniquement.
