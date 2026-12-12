# INFER_CODING_PLAN — inférence de types optionnelle + opcodes spécialisés (CP-80, DISCOVERY §49)

Design source : `DISCOVERY.md` §49 (voie B de §47.3). Objectif :
`--infer` propage des types par slot de méthode ; le codegen émet des
opcodes spécialisés `OP_*_I64`/`OP_*_F64` quand les opérandes sont inférés,
avec fallback générique à l'exécution — même sémantique, gain en
bytecode ET en AST. Cible : Levenshtein bytecode 78 ms -> ~40–50 ms.

## 1. Inférence dans resolve.c (--infer)

- `SpMethodInfo` gagne `uint8_t *slot_types` (taille param+local) ;
  valeurs : 0=unknown, 1=int, 2=double, 3=decimal, 4=string, 5=other.
- `infer_method_types()` après resolve_method_body : union des types
  d'affectation par slot (même algorithme que aot.c `infer_pass`,
  factorisé ou dupliqué MVP) ; littéral -> type ; binaire -> promotion
  int<double<decimal ; `length`/`size` -> int ; index/appel -> unknown.
- Option CLI `--infer` (main.c -> SpVmOptions.infer) ; sans l'option,
  aucun changement (rétro-compat).

## 2. Opcodes spécialisés (codegen.h, codegen.c, bcvm.c)

- Nouveaux opcodes avant OP_KIND_COUNT : `OP_ADD_I64, OP_SUB_I64,
  OP_MUL_I64, OP_LT_I64, OP_LE_I64, OP_GT_I64, OP_GE_I64, OP_EQ_I64,
  OP_ADD_F64, OP_SUB_F64, OP_MUL_F64`.
- codegen.c : à l'émission de SP_NODE_BINARY, si `--infer` et que les
  deux opérandes sont des NAME/param avec slot_type == int -> opcode I64
  (idem double -> F64) ; sinon opcode générique (fallback).
- bcvm.c : handler I64 = pop 2 SpValue, **vérifie quand même les tags**
  (si non INT -> fallback sur le handler générique, sémantique
  identique), puis `sp_checked_add_i64` direct. F64 idem avec double.
- native_arm64.c : aucun changement (fallback bcvm pour les nouveaux
  opcodes, comme OP_INDEX).

## 3. AST (eval.c)

- Si `opts.infer`, `apply_arith`/comparaisons prennent le chemin
  `sp_checked_*` direct quand les deux opérandes sont INT (vérifié au
  runtime, même sémantique).

## 4. Tests

- `make test` + goldens CLI/bytecode/natif **avec et sans --infer**
  (run_golden.sh gagne une passe `--infer`) : résultats identiques.
- Golden dédié `infer_types.rb` : boucle while sur entiers + float,
  vérifie sortie identique en AST/bytecode, --infer on/off.
- `tests/run_levenshtein_bench.sh` : ligne `--bytecode --infer`.

## 5. Bench + doc

- Recap Levenshtein : bytecode 78 ms vs `--bytecode --infer` (~40–50 ms
  attendu) vs AOT 7–8 ms — README + DEVLOG CP-80 ; LIM-069.

## 6. Hors scope

- Inférence inter-procédurale, spécialisation OP_SEND, Vector (CP-78).
