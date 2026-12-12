# AOT_HOT_CODING_PLAN — AOT C partiel des « hot methods » (CP-79, DISCOVERY §48)

Design source : `DISCOVERY.md` §47.3 voie A + §48. Objectif : `NINA-78
compile --aot examples/levenshtein.nina -o lev` émet des fonctions C
natives pour les méthodes « chaudes » (boucle `while` numérique), appelées
par le VM via un pont `SpValue`, repli interprété sinon. Cible : ~2–5 ms
sur le bench Levenshtein (vs 78 ms bytecode, 3 ms Spinel).

## 1. Détection des méthodes compilables (src/aot.c)

- Walk de l'AST résolu : une méthode est **AOT-eligible** si son corps
  ne contient que : affectations de locaux, `while`, `if/else`, `return`,
  opérateurs arith/comparaison/logiques, appels de méthodes (résolubles),
  index `a[i]` / `a[i] = v` sur Array/Vector/String, littéraux
  int/float/string.
- Refus (repli VM) : blocs, acteurs (`actor_*`), hash/property/graph,
  contrats (`require`/`ensure`/`invariant` -> méthode non eligible),
  `break`/`next` hors boucle simple, classes imbriquées.
- `--aot=hot` : seules les méthodes contenant ≥1 `while` ; `--aot=all` :
  toutes les méthodes eligible.

## 2. Émission C (src/aot.c -> .gen.c)

- Par méthode eligible :
  `SpValue sp_aot_<Cls>_<m>(SpVm *vm, SpValue self, SpValue *args, size_t argc)`.
- Prologue : extraction des params en `int64_t`/`double`/`SpValue` selon
  l'usage (param utilisé comme entier -> int64_t, etc.) ; un seul check de
  tag par param.
- Corps : traduction directe de l'AST (while -> `while`, `a[i]` ->
  `sp_array_get`/`sp_vector_get`/`String#[]` inline, opérateurs -> C).
- Épilogue : `return sp_value_int(r)` / `sp_value_float(r)`.
- Table d'enregistrement générée :
  `static const SpAotMethod k_aot[] = { {"Lev", "distance", sp_aot_Lev_distance}, ... };`.

## 3. Pont VM

- `vm.h/.c` : champ `const SpAotMethod *aot; size_t aot_count;` +
  `sp_vm_find_aot(class_name, method_name)`.
- `eval.c` `dispatch_object` et `bcvm.c` `OP_SEND` : consultent la
  table AOT avant le dispatch interprété (contrats OFF en compile, CP-35).
- `main.c` : `compile --aot[=hot|all] <src> -o <out>` ; le `.gen.c`
  inclut les fonctions AOT + `sp_run_source_aot(src, name, opts, k_aot, n)`.

## 4. Tests

- Golden rejoués en AOT : `tests/run_golden_aot.sh` compile chaque
  golden eligible en `--aot=all` et compare sortie/exit au `.expect`.
- `examples/levenshtein.nina` en `compile --aot` : total=50200, bench
  dans `tests/run_levenshtein_bench.sh` (nouvelle ligne « NINA-78 AOT »).
- `make test`, golden CLI/bytecode/natif, `check-alloc` (l'arène reste
  la seule source de malloc).

## 5. Bench + doc

- Recap Levenshtein : CRuby / Spinel / Rust / NINA AST / bytecode /
  compile / **AOT** — README + DEVLOG CP-79.
- LIM-068 : méthodes non eligible restent interprétées ; acteurs/blocs
  exclus du MVP.

## 6. Hors scope

- Inférence whole-program (voie C §47.3), LLVM (voie D), acteurs AOT,
  contrats en AOT.
