# DEVLOG.md — journal de développement Spinelite (CP-00 → CP-14)

Projet : interpréteur minimal d'un sous-ensemble de Ruby en C17, avec
contrats natifs (Design by Contract) et sûreté mémoire façon COBOL
(arène monotone bornée). Plan : `CODING_PLAN.md`. Registre :
`enhancement.md` (E-001…E-033), `issues.md` (ISS/LIM/RSK).

## CP-00 — Spécification, grammaire, fixtures
- Grammaire EBNF gelée dans `docs/grammar.md`, sémantique des contrats
  dans `docs/contracts.md`, exemple `examples/account.rb`.
- Fixtures squelettes contrats/erreurs. Codes de sortie = enum + 1.

## CP-01 — Squelette, CLI, VM
- `Makefile` (C17, `-Werror` strict), `build/spinelite` + `libspinelite.a`.
- Options : `--contracts`, `--heap-bytes`, `--max-call-depth`,
  `--max-steps`, `--dump-ast`, `--help`, `--version`.
- Harnais C minimal (`tests/test.h`) + runners shell. `vm_init`/`vm_destroy`
  idempotent.

## CP-02 — Arithmétique contrôlée
- `checked.c` : add/sub/neg/mul signés, conversions int64↔size_t,
  division/modulo **sémantique Ruby** (floor), cas `INT64_MIN / -1`,
  `INT64_MIN % -1` refusés avant l'opération C.
- Tests aux limites + oracle `__int128` (`safety_checked_boundaries`).

## CP-03 — Arène, diagnostics, lecture source
- Arène monotone bornée, propriétaire unique (`make check-alloc`),
  hook de test `sp_arena_test_arm(n)`.
- `SpDiag` : première erreur gagne, message fixe 256 o tronqué proprement,
  sans allocation. Lecture source bornée (16 MiB), `fclose` sur tous les
  chemins.

## CP-04 — Valeurs, chaînes, tableaux, objets
- `SpValue` taguée (nil/bool/int/string/array/object/class), vérité Ruby,
  égalité MVP (identité pour les référentiels).
- Croissance contrôlée, index Ruby (négatifs), bornes vérifiées.

## CP-05 — Lexer
- Tokens avec spans, CRLF = un newline, échappements `\n \t \\ \" \0`,
  NUL brut refusé, token plafonné à 1 MiB, 4 194 304 tokens max.
- Magnitude 2^63 conservée pour `-9223372036854775808` = INT64_MIN.
- Fuzz lexer déterministe (puis libFuzzer en CP-13).

## CP-06 — AST et parser
- AST par `SpNodeId` (table, pas de pointeurs conservés), Pratt,
  profondeur ≤ 512, nœuds ≤ 65 536, `--dump-ast` borné.
- Refus explicite de tout ce qui est hors grammaire (blocs, hash, float,
  `super`, `and`/`or`/`not` réservés sans production).

## CP-07 — Resolver
- Internage, pools classes/méthodes, slots locaux après paramètres,
  contrats résolus en refs positionnelles (`PARAM_REF`, `IVAR_REF`,
  `RESULT_REF`, `OLD_REF`), pureté des clauses, arité héritée des contrats.

## CP-08 — Évaluateur expressions/contrôle
- Frames chaînées en arène, self principal, court-circuit, `if/while`,
  `break`/`next`/`return`, `puts`/`print` via `fwrite`, `--max-steps`,
  garde de profondeur d'évaluation.

## CP-09 — Classes, objets, méthodes
- `new` + `initialize` (valeur ignorée, objet jamais publié en cas
  d'échec), dispatch dynamique classe réelle d'abord, ivars par objet,
  héritage, `initialize` jamais appelable explicitement.

## CP-10 — Builtins String/Array
- Table unique avec arité vérifiée avant appel : `length`/`size`/`+`
  (String), `length`/`size`/`push`/`pop`/`[]`/`[]=` (Array, append en
  `len` accepté), `String#[]` et `Array#each` en `SP_ERR_UNSUPPORTED`.

## CP-11 — Préconditions/postconditions
- `require` OR entre groupes parent→enfant (groupe vide sauté), `ensure`
  AND, `old` capturé une fois par occurrence après les préconditions,
  `result` en postcondition, évaluateur dédié sans allocation,
  littéraux chaîne préparés une fois par programme. `--contracts=off`
  ne désactive que les contrats.

## CP-12 — Invariants de classe
- `invariant` AND racine→enfant, **frontière dynamique** (aucune frame
  active de même `self`), vérifié avant pré et après post à la frontière,
  après `initialize` pour `new` (jamais avant), `SP_ERR_INVARIANT` (15)
  avec label + classe propriétaire + position d'appel.

## CP-13 — Durcissement, fuzz, sanitizers
- Harnais fuzz lexer/parser/**éval** (pipeline complet), entrées
  libFuzzer `-DSP_LIBFUZZER`, corpus (programmes valides + soupes
  binaires), `run_fuzz.sh` avec repli déterministe quand le runtime
  libFuzzer est absent (macOS CommandLineTools).
- OOM injecté à **chaque** allocation d'un scénario court
  (`safety_oom_inject`). `test-compilers` (détection honnête GCC vs shim
  clang). `check-alloc` étendu. `docs/limitations.md` + NUL embarqué
  (`strings_nul`).

## CP-14 — Audit final et gel
- `clang --analyze` global ramené à 0 alerte réelle ; correctifs :
  arrêt `fread` sur lecture partielle (vm.c), garde `decode_escape`
  passe 2 (lexer.c), init `sp_value_nil()` des locales (eval.c), garde
  `total > 0` (contract.c), gardes NULL dans les harnais de test.
- Checklist `DISCOVERY.md` §13 : 11/11 cochés avec preuves.
- README/état à jour, arène sans GC = scripts de durée bornée documenté.

## Portes finales (dernier run)
- `make clean && make test` : 23 × TOUT OK + golden + check-alloc.
- `make test-asan` : 0 finding (ASan/UBSan/LSan).
- `make fuzz` : RUN FUZZ TOUT OK. `make test-compilers` : TOUT OK.
- `examples/account.rb` : `150`, `40`, exit 13 `sufficient_funds`.

## Leçons retenues
- Le harnais `ASSERT_TRUE` qui compte sans stopper transforme un échec
  d'init en crash masquant : préférer des gardes explicites.
- L'analyseur statique attrape les `SpValue` non initialisées sur
  chemins d'erreur que les tests dynamiques ne voient pas.
- Un probe libFuzzer avec `main` en double empêche silencieusement le
  mode fuzz : sonder sans `main`.
