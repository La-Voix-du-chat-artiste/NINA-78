# Conventions de fixtures — CP-00

Les fixtures sont des **spécifications exécutables** : à partir de CP-01, le runner les compare au binaire. Aucune ne dépend de CRuby (voir `issues.md` RSK-010).

## Convention

Chaque cas est un couple de fichiers :

- `NAME.rb` — le programme soumis à `NINA-78`.
- `NAME.expect` — résultat attendu :
  - ligne 1 : code de sortie (table de `docs/grammar.md` §6) ;
  - lignes suivantes, optionnelles : `stdout:` puis le stdout attendu verbatim ;
  - puis `stderr-pattern:` avec un motif stable (catégorie + label uniquement ; jamais de position exacte, jamais d'adresse).

Exemple :

```
13
stdout:
stderr-pattern: SP_ERR_PRECONDITION sufficient_funds Account#withdraw
```

Les programmes valides se terminent par le code `0`. Les refus statiques (syntaxe, resolver) s'attendent à un code non nul sans sortie stdout.

## Répertoires

- `tests/contracts/` — comportement des clauses `require`, `ensure`, `invariant`, `old`, `result`, héritage, frontières.
- `tests/errors/` — refus : constructions non supportées, contextes illégaux, cibles d'affectation illégales.
- `tests/unit/` — tests unitaires C, un binaire par fichier `*_test.c`, exécutés par `tests/run_unit.sh` (arène, diagnostics, arithmétique, VM, valeurs, objets, classes/méthodes CP-09 via `class_test`, builtins String/Array CP-10 via `builtins_test`, lexer, parser).
- `tests/safety/` — tests de sûreté aux bornes et chemins OOM (`checked_boundaries`, `oom_test`, `bounds_test` et `index_test` pour les index/croissances CP-04/CP-10), exécutés par `tests/run_safety.sh` (ASan/UBSan via `make test-asan`).
- `tests/fuzz/` — `fuzz_lexer.c`, `fuzz_parser.c` et `fuzz_eval.c` :
  harnais déterministes en process (byte soup + programmes générés +
  assertions de bornage), branchés dans `make test` via les binaires
  `safety_fuzz_*` ; mode fichier accepté en argument. Chaque harnais
  expose aussi `LLVMFuzzerTestOneInput` sous `-DSP_LIBFUZZER` (CP-13,
  E-012). `tests/run_fuzz.sh` (cible `make fuzz`) compile les trois en
  mode libFuzzer + ASan/UBSan quand le runtime est disponible, sinon
  repli déterministe : rejeu du corpus `tests/fuzz/corpus/` (programmes
  valides + soupes binaires). Tout crash/OOB/fuite est un échec.
- `tests/safety/oom_inject_test.c` — CP-13 : OOM injecté à chaque
  point d'allocation d'un scénario court (`sp_arena_test_arm(n)`) ;
  tout échec doit être diagnostiqué proprement, jamais silencieux.
- `make test-compilers` — CP-13 : gcc/clang x debug/release, `-Werror`.
- `tests/actor/` — fixtures de la feature Actor (CP-15…CP-21,
  `ACTOR_CODING_PLAN.md`) : sémantique gelée en CP-15, builtins
  `actor_spawn` / `actor_send` / `actor_receive` en CP-20, **câblées
  dans `run_golden.sh` depuis CP-20**. Format `.expect` identique à
  `tests/golden/`.
- `tests/run_network.sh` — smoke test réseau CP-30, **manuel et hors
  `make test`** (il bind un port localhost) : lance `webserver_real.rb`
  sur :18080, requête via `webclient_demo.rb`, compare la réponse.
- `tests/blocks/` — fixtures de la feature Blocs vivants (CP-22…CP-28,
  `BLOCK_CODING_PLAN.md`, `DISCOVERY.md` §16) : `Array#each`
  acteur-par-élément, `Block#call`, blocs purs, erreurs (bloc sans
  `each`, `return` dans un bloc, crash d'acteur-bloc…), **câblées dans
  `run_golden.sh` depuis CP-27**. Format `.expect` identique.
- `tests/golden/` — sorties de programmes complets. Les fixtures
  `core_*.rb` + `core_*.expect` (CP-08) sont exécutées par
  `tests/run_golden.sh` : code de sortie, stdout verbatim, motif stderr.
  `limit_max_steps.rb` est exécuté uniquement avec `--max-steps`
  (boucle infinie). Les fixtures `cls_*.rb` (CP-09 : classes, méthodes,
  héritage) sont comparées verbatim à la sortie CRuby.
  Les fixtures `strings_*.rb` et `arrays_*.rb` (CP-10 : builtins
  String/Array) sont comparées verbatim à la sortie CRuby.
  `examples/account.rb` exécute ses contrats depuis CP-11 : `150`,
  `40`, puis `SP_ERR_PRECONDITION sufficient_funds` (exit 13), avec
  l'invariant de classe actif (CP-12).

Les fixtures `contracts/` (CP-11 : préconditions, postconditions,
`old`/`result`, héritage require-OR / ensure-AND ; CP-12 : invariants
`invariant_*`, ordre parent -> enfant `inherit_invariant_*`,
frontières `boundary_*`) sont toutes exécutées par `run_golden.sh`.
L'exemple `examples/account.rb` y est comparé **verbatim**
(`150\n40`, exit 13, `sufficient_funds`) : le check ne se contente pas
d'un motif partiel.
`--contracts=off` est vérifié par le check CLI `contracts off execute`
(`errors/contracts_off.rb`). Les fixtures `errors/` restantes sont
exécutées progressivement : elles seront câblées du resolver à l'évaluateur (CP-07 à CP-11). Exceptions vérifiées par les tests unitaires (catégorie de diagnostic attendue lue dans le `.expect`) :
- `errors/lex_*.rb` par `tests/unit/lexer_test.c` ;
- `errors/syntax_*.rb`, `errors/assignment_*.rb`, `errors/int_literal_too_large.rb`, `errors/int64_min_negated.rb`, `errors/unsupported_super.rb` par `tests/unit/parser_test.c` (CP-06). Les littéraux décimaux sont supportés depuis CP-48 (décimal fixe COBOL, `tests/golden/core_decimal.rb`).
