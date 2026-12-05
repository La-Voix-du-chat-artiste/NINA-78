# DEVLOG.md — journal de développement NINA-78 (CP-00 → CP-14)

Projet : interpréteur minimal d'un sous-ensemble de Ruby en C17, avec
contrats natifs (Design by Contract) et sûreté mémoire façon COBOL
(arène monotone bornée). Plan : `CODING_PLAN.md`. Registre :
`enhancement.md` (E-001…E-033), `issues.md` (ISS/LIM/RSK).

## CP-00 — Spécification, grammaire, fixtures
- Grammaire EBNF gelée dans `docs/grammar.md`, sémantique des contrats
  dans `docs/contracts.md`, exemple `examples/account.rb`.
- Fixtures squelettes contrats/erreurs. Codes de sortie = enum + 1.

## CP-01 — Squelette, CLI, VM
- `Makefile` (C17, `-Werror` strict), `build/NINA-78` + `libNINA-78.a`.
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

## CP-15 — Sémantique Actor gelée et fixtures (feature Actor)

- Sémantique figée dans `docs/grammar.md` §8 (builtins `Actor.spawn("m")`
  / `<<` / `Actor.receive`, codes 19/20, fin de run : premier crash →
  code du crash, acteur bloqué → `SP_ERR_LIMIT`), `docs/limitations.md`
  (LIM-030…035 + limites §2), `docs/contracts.md` §7 (contrats par VM
  d'acteur). `Actor.spawn` désigne une méthode top-level par chaîne :
  pas de bloc (`{`/`}` restent `SP_ERR_UNSUPPORTED`).
- 6 fixtures `tests/actor/actor_*.rb` + `.expect` (worker, pipeline DAG,
  crash isolé, mailbox pleine, envoi à acteur mort, receive vide) —
  non câblées dans `run_golden.sh` avant CP-21.
- Plan : `ACTOR_CODING_PLAN.md` (CP-15…CP-21).

## CP-16 — Mailbox bornée et registre des acteurs

- `src/mailbox.h/.c` : `SpMailbox` (ring buffer FIFO de `SpValue`,
  capacité bornée `SP_MAILBOX_CAP`, allocation arène uniquement) et
  `SpRegistry` (table id 1-based -> `SpActor*`, bornée `SP_ACTOR_MAX`).
- `src/config.h` : `SP_MAILBOX_CAP` 1024, `SP_ACTOR_MAX` 256,
  `SP_ACTOR_STEP_BUDGET`, `SP_SCHED_TURN_MAX`, `SP_COPY_DEPTH_MAX`.
- `src/diag.h/.c` : `SP_ERR_MAILBOX_FULL` (exit 19) et
  `SP_ERR_ACTOR_DEAD` (exit 20) + asserts statiques + noms symboliques.
- `tests/unit/mailbox_test.c` : FIFO, plein/vide, OOM init, bornes NULL,
  registre (ajout/retrait/plein). `make test` et `check-alloc` verts.

## CP-17 — Cycle de vie acteur : spawn/destroy, VM+arène privées, crash isolé

- `src/actor.h/.c` : `SpActor` (id, `SpVm` privée, mailbox privée,
  état, `crash_diag`) ; `SpActorSystem` (registre + pool de
  `SP_ACTOR_MAX` acteurs + mailbox superviseur, tout dans l'arène du
  superviseur). `sp_actor_spawn` (VM/arène neuves par acteur),
  `sp_actor_destroy` (idempotent), `sp_actor_crash` (diagnostic
  conservé, premier crash enregistré, notification int dans la mailbox
  superviseur), `sp_actor_system_destroy`.
- `tests/unit/actor_test.c` : spawn/destroy, limite `SP_ACTOR_MAX`,
  isolation des arènes (allocation acteur invisible du superviseur),
  crash isolé + notification + `first_crash` inchangé au 2e crash.
- `make test` et `make test-asan` verts, `check-alloc` OK.

## CP-18 — Deep-copy de valeurs entre arènes

- `sp_value_deep_copy(dst, src, depth, out)` dans `src/value.c` :
  nil/bool/int copiés tels quels ; string/array copiés en profondeur
  dans l'arène destination (profondeur bornée `SP_COPY_DEPTH_MAX`) ;
  objet/classe → `SP_COPY_UNSUPPORTED` (jamais de pointeur partagé) ;
  OOM → `SP_COPY_OOM` avec `*out` non modifié (LIM-033).
- `tests/unit/value_copy_test.c` : scalaires, isolation chaîne/tableau
  (mutation source sans effet sur la copie), profondeur max, refus
  objet/classe, OOM sans valeur partielle. `make test`/`test-asan` verts.

## CP-19 — Scheduler coopératif déterministe

- `src/scheduler.h/.c` : `sp_scheduler_run(sys, step)` — un seul thread
  OS, un pas par acteur prêt et par tour, par id croissant ; aucun
  rand/temps (déterminisme total). Retour : `SP_SCHED_OK` / `SP_SCHED_CRASH`
  (crash isolé, les autres acteurs continuent ; `sys->first_crash` fait
  foi) / `SP_SCHED_LIMIT` (tours max `SP_SCHED_TURN_MAX` ou acteur bloqué
  sur mailbox vide en fin de run). Le hook `SpActorStepFn` est branché
  sur l'évaluateur en CP-20.
- `tests/unit/scheduler_test.c` : ordre round-robin déterministe,
  crash isolé avec poursuite des autres, acteur bloqué -> LIMIT, NULL.
- `make test`/`test-asan` verts, `check-alloc` OK.

## CP-20 — Builtins Actor et exécution dans l'acteur

- Syntaxe figée en builtins sans récepteur (aucune production ajoutée) :
  `actor_spawn("Classe", "methode")` -> handle entier (message « start »
  déposé), `actor_send(h, v)` (deep-copy CP-18 dans l'arène cible ;
  `SP_ERR_ACTOR_DEAD`/`SP_ERR_MAILBOX_FULL`/OOM), `actor_receive()`
  (mailbox de l'acteur courant ; vide -> `SP_ERR_LIMIT`).
  `<<` n'est pas un token de la grammaire gelée et `def` top-level
  n'existe pas : la méthode est une méthode d'instance de classe.
- `src/eval.c` : `sp_eval_attach_actors` + `sp_eval_run_actor` (instancie
  la classe dans la VM de l'acteur et appelle la méthode).
- `src/builtins.c` : 3 builtins ; `src/resolve.c` : noms acceptés ;
  `src/vm.c` : attache le contexte acteur ; `src/main.c` : superviseur +
  scheduler après le script principal, exit = premier crash.
- `src/scheduler.c` : un pas réussi termine l'acteur (DEAD).
- 6 fixtures `tests/actor/` câblées dans `run_golden.sh` : TOUT OK.
  `make test` et `make test-asan` verts, `check-alloc` OK.

## CP-21 — Tests safety Actor, démo et documentation

- `tests/safety/actor_safety_test.c` (`safety_actor`) : mailbox pleine
  + OOM injecté au push, deep-copy interrompue par OOM (out inchangé),
  registre plein (`SP_ACTOR_MAX`), crash isolé avec les autres acteurs
  RUNNING, scheduler sans crash C. Câblé dans `make test`/`test-asan`.
- `examples/actor_demo.rb` : chaîne de montage 3 acteurs
  (`pizza+sauce+baked`), check verbatim dans `run_golden.sh`.
- `README.md` : section « Feature Actor ». `tests/README.md` à jour.
- `make test` et `make test-asan` verts, `check-alloc` OK.

## CP-22 — Sémantique Blocs gelée (feature Blocs vivants)

- `DISCOVERY.md` §16 : blocs purs (aucune capture de locales
  englobantes — c'est ce qui rend un bloc délégable à un acteur sans
  mémoire partagée), `Array#each` acteur-par-élément, benchmark
  wall-clock 100 000 `while` vs 100 000 acteurs. `BLOCK_CODING_PLAN.md`
  : tickets CP-22…CP-28.

## CP-23 — Lexer/parser/AST des blocs

- `src/lexer.{h,c}` : tokens `SP_TOK_LBRACE`/`SP_TOK_RBRACE`/`SP_TOK_PIPE`
  (`|` seul ; `||` reste OR_OR — donc pas de `{|| ...}`, zéro paramètre
  = `{ ... }`).
- `src/ast.{h,c}` : `SP_NODE_BLOCK_LIT` (enfants `PARAM*` + `BLOCK`
  corps) + champ `SpAstNode.block` (bloc attaché, hors liste d'enfants),
  dump du bloc attaché.
- `src/parser.c` : `parse_block_lit` en primaire, blocs attachés sur
  `CALL`/`METHOD_CALL` (4 formes), `expect_terminator` accepte `}`.
- Tests : `lexer_test` (matrice opérateurs +27), `parser_test`
  (`test_block_literals`). `tests/errors/lex_pipe`/`lex_brace` passent
  désormais en `SP_ERR_SYNTAX` côté parser.

## CP-24 — Resolver : portées de blocs pures

- `src/resolve.c` : `resolve_block_lit` (paramètres sans doublon,
  locales internes au corps uniquement — `collect_assigned` ne descend
  plus dans un `BLOCK_LIT`), noeud `BLOCK_LIT` : `op` = param_count,
  `ival` = local_count ; `in_block` : `return`/`break`/`next` refusés ;
  résolution du champ `block` des appels ; builtins `p`/`clock_ms`
  acceptés. Tests : `resolve_test` (`test_block_scopes`).

## CP-25 — Valeur bloc, `Block#call`, `p`/`clock_ms`

- `src/value.{h,c}` : `SP_VAL_BLOCK` + `SpBlock { node }` (id de noeud
  uint32, stable entre arènes), égalité par identité, deep-copy refusé
  (`SP_COPY_UNSUPPORTED`).
- `src/eval.c` : évaluation du littéral en valeur bloc ;
  `eval_block_call` (frame dédié, arité exacte, self repris) ;
  `sp_eval_run_block` (exécution dans la VM d'un acteur-bloc) ; bloc
  attaché refusé hors `Array#each` (`SP_ERR_UNSUPPORTED`).
- `src/builtins.{h,c}` : ctx gagne `ast` + `block` ; builtins `p`
  (alias `puts`) et `clock_ms` (`CLOCK_MONOTONIC`, benchmark seul).
  Tests : `eval_test` (`test_block_call`).

## CP-26 — Acteur-bloc et `Array#each` acteur-par-élément

- `src/actor.{h,c}` : `SpActor.block_node`, `sp_actor_spawn_block`
  (pas de message « start » : le premier push est le message de
  travail), `sp_actor_step` dispatche vers `sp_eval_run_block`
  (0 param = ignoré, 1 = message, 2 = message `[élément, index]`).
- `src/builtins.c` `fn_each` : un acteur spawned par élément,
  deep-copy du message dans l'arène de l'acteur ; pool plein -> drain
  du scheduler (vagues de `SP_ACTOR_MAX`) ; drain final avant retour ;
  retourne le récepteur ; crash -> diagnostic du premier crash propagé.
- Test standard : `[1,2,3].each { |x| p(x) }` -> 1/2/3, exit 0.
  Test : `actor_test` (`test_spawn_block`).

## CP-27 — Tests, exemples

- 10 fixtures `tests/blocks/` câblées dans `run_golden.sh` (each
  basique/index/vide/multi-lignes, `Block#call`, crash d'acteur-bloc
  exit 12, bloc pur `SP_ERR_NAME`, `return` dans un bloc, bloc hors
  each, arité `call`) + check verbatim `examples/each_demo.rb`
  (1/2/3/42/7). Déterminisme vérifié : 1 000 éléments -> sortie
  ordonnée 0..999, deux runs identiques.
- `examples/bench_each.rb` : benchmark 100 000 vs 100 000.

## CP-28 — Docs finales + benchmark mesuré

- `docs/grammar.md` §9 (syntaxe/sémantique/erreurs des blocs + §9.4
  benchmark), EBNF à jour, exemples §7 corrigés ; `docs/limitations.md`
  LIM-036…LIM-040 + §6 ; `docs/contracts.md` §8 ; `README.md` section
  « Feature Blocs vivants » ; `tests/README.md`.
- **Benchmark mesuré** (macOS arm64, `-O2`, `examples/bench_each.rb`) :
  100 000 itérations `while` ≈ **12 ms** ; 100 000 acteurs spawned par
  `each` ≈ **2 295 ms** (~23 µs/acteur : VM + arène privées, re-parse
  de la source par acteur — aucun AST partagé autorisé, §15.3). Soit
  ~190x le coût d'une itération de boucle : le prix honnête de
  l'isolation acteur. Hors fixtures golden (non déterministe).
- **Comparaison CRuby mesurée** (même machine, `ruby 3.0.0p0`,
  `tmp/bench_cruby.rb` équivalent, `CLOCK_MONOTONIC`) : boucle
  `while` 100 000 ≈ **3,0 ms** (NINA-78 ≈ **4×** plus lent —
  tree-walking vs VM à bytecode, écart attendu) ; `a.each { |x| ... }`
  100 000 ≈ **3,8 ms** sous CRuby (bloc exécuté en ligne, boucle C,
  zéro allocation par élément) contre **~2 290 ms** pour 100 000
  acteurs NINA-78, soit ≈ **600×** le `each` de CRuby.
- **Comparaison étendue (corps accumulant `s += i + 1`, contrôle
  `10000100000`, 100 000 itérations)** :
  NINA-78 : while **13 ms**, each-acteur **2 344 ms** ;
  CRuby 3.0.0p0 : **3,6 / 4,0 ms** ; CRuby 4.0.10 (rvm) : **3,4 / 4,0 ms**
  (`--yjit` : 3,4 / 3,2 ms) ; **Spinel AOT** (`spinel bench_fair.rb -o
  bench_fair_spinel`, binaire natif `-O2`, inférence whole-program) :
  **0,05 / 0,10 ms**. Soit NINA-78 while ≈ 4× CRuby 4.0.10 et ≈ 260×
  Spinel ; each-acteur ≈ 580× CRuby et ≈ 23 000× Spinel.
- `make test` : 29× TOUT OK ; `make test-asan` vert ; `check-alloc` OK
  (allocation uniquement dans `arena.c`).
