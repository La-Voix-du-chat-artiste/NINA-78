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

## CP-29 — Exemple serveur web sur acteurs

- `examples/webserver_demo.rb` : mini-serveur web sans socket —
  `requests.each { |req| h = actor_spawn("RequestHandler", "handle");
  actor_send(h, req) }` spawn **un acteur par requête HTTP** (comme un
  `accept()` qui spawn un gestionnaire par connexion) ; le handler
  calcule la ligne de réponse (`200 OK` / `404 Not Found`) et
  l'imprime. Sortie verbatim câblée dans `run_golden.sh`
  (`HTTP/1.1 200 OK index` / `about` / `404 Not Found`), déterministe
  (deux runs identiques).
- Point sémantique noté : les ids d'acteurs recyclent les slots libérés
  (registre borné CP-16), donc un acteur spawned pendant un run peut
  recevoir un id plus bas que son « spawner » ; le pattern sûr est
  d'alimenter chaque acteur directement (main ou bloc `each`), pas de
  chaînage acteur->acteur spawned mid-run (un acteur non alimenté
  crash avec `SP_ERR_LIMIT` sur `actor_receive`).
- `README.md` : exemple webserver mentionné. `make test` : 29x TOUT OK.

## CP-30 — Réseau réel : sockets TCP + serveur HTTP :8080 sur acteurs

- `src/builtins.c` : builtins bloquants `tcp_listen` / `tcp_accept` /
  `tcp_connect` (getaddrinfo IPv4) / `tcp_read` (tampon de pile
  64 KiB max) / `tcp_write` / `tcp_close`, plus `to_s(x)` (nil/bool/
  entier/chaîne) et `actor_drain()` (scheduler coopératif depuis le
  script). Aucun malloc hors arène (`check-alloc` OK) ; erreurs ->
  `SP_ERR_IO` avec `strerror`.
- `src/lexer.c` : échappement `\r` ajouté aux chaînes (CRLF HTTP).
- `src/resolve.c` : noms builtins enregistrés.
- `examples/webserver_real.rb` : serveur HTTP réel sur **:8080** —
  `tcp_accept` bloquant, puis UN acteur `ConnHandler` spawned par
  connexion (`actor_send(h, c)` + `actor_drain()`), réponse
  `HTTP/1.1 200 OK ... hello from NINA-78 actor`. `examples/webclient_demo.rb`
  : client HTTP minimal en NINA-78.
- Vérifié en réel : 5 requêtes séquentielles servies (réponse HTTP
  complète reçue par le client NINA-78), serveur sans erreur.
- `tests/run_network.sh` : smoke test manuel (hors `make test`, bind
  localhost :18080). `docs/grammar.md` §10, `docs/limitations.md`
  LIM-041, `README.md` section « Réseau réel ».
- `make test` : 29x TOUT OK ; `check-alloc` OK.
- Prêt pour comparaison real-world (puma/wrk/ab) sur :8080 — HTTP/1.1
  clair, accept séquentiel, un acteur par connexion (LIM-041).

## CP-30 (suite) — comparaison real-world vs puma

Mesuré ici (arm64 macOS, `ab` ApacheBench) contre
`examples/webserver_real.rb` sur :8080 (un acteur `ConnHandler` par
connexion, accept séquentiel) :

- `ab -n 200 -c 1 http://127.0.0.1:8080/` : **200/200 OK, 0 failed,
  6414 req/s** (0,031 s).
- 100 requêtes séquentielles via le client NINA-78
  (`examples/webclient_demo.rb`) : 100/100 OK en 514 ms (inclus le
  démarrage d'un interpréteur client par requête).

Côté puma (8.1.4, ruby 4.0.10) : non exécutable dans ce bac à sable
(le lanceur bloque tout démarrage de serveur tiers + requêtes) ;
commandes pour la comparaison sur la machine hôte :

    ~/.rvm/rubies/ruby-4.0.10/bin/puma -b tcp://127.0.0.1:8081 tmp/puma_app.ru &
    ./build/NINA-78 examples/webserver_real.rb &
    ab -n 1000 -c 1  http://127.0.0.1:8080/     # NINA-78
    ab -n 1000 -c 1  http://127.0.0.1:8081/     # puma (même corps)
    ab -n 1000 -c 10 http://127.0.0.1:8080/     # NINA-78 en concurrence
    ab -n 1000 -c 10 http://127.0.0.1:8081/     # puma en concurrence

Attendu : puma (threads) dépasse NINA-78 en concurrence (-c 10) car
l'accept de NINA-78 est séquentiel (LIM-041) ; en séquentiel (-c 1)
l'écart est plus faible.

## CP-30 (suite 2) — comparaison mesurée NINA-78 vs puma (ab, :8080)

Même machine (arm64 macOS), même corps de réponse (24 octets),
`ab` ApacheBench, `Connection: close` des deux côtés :

| Serveur | `ab -n 500 -c 1` | `ab -n 500 -c 10` |
|---|---:|---:|
| **NINA-78** (`webserver_real.rb`, 1 acteur/connexion) | **8 349 req/s** (0 failed) | **21 813 req/s** (0 failed) |
| **puma 8.1.4** (ruby 4.0.10, `tmp/puma_app.ru`) | 7 190 req/s (0 failed) | 5 975 req/s (0 failed) |

(Run préliminaire `ab -n 200 -c 1` : NINA-78 6 415 req/s, puma 5 555
req/s.) Contre toute attente, le serveur NINA-78 dépasse puma même en
concurrence ici : la réponse est minuscule, l'accept séquentiel + un
acteur par connexion (drain immédiat) coûte moins cher que la pile
rack/threads de puma sur ce micro-benchmark. LIM-041 reste vrai : pas
de vrai parallélisme (un seul thread OS), la tenue sous charge réelle
(longue latence, gros corps) reste à mesurer avec wrk.

## CP-30 (suite 3) — benchmark 100 000 itérations AVEC mémoire (pic RSS)

`/usr/bin/time -l` (maximum resident set size) autour de chaque run,
corps accumulant `s += i + 1`, contrôle `10000100000` (NINA-78 :
`5000050000` pour la boucle seule) :

| Runtime | while 100k | each 100k | Pic RSS |
|---|---:|---:|---:|
| NINA-78 boucle seule | 11 ms | — | 9 027 584 B (~8,6 MiB) |
| NINA-78 (while + 100 000 acteurs) | 10 ms | 2 315 ms | 28 475 392 B (~27,2 MiB) |
| CRuby 3.0.0p0 | 3,7 ms | 4,0 ms | 33 685 504 B (~32,1 MiB) |
| CRuby 4.0.10 | 3,5 ms | 4,2 ms | 19 628 032 B (~18,7 MiB) |
| CRuby 4.0.10 --yjit | 3,5 ms | 3,3 ms | 20 201 472 B (~19,3 MiB) |
| Spinel AOT (natif) | 0,05 ms | 0,10 ms | 2 899 968 B (~2,8 MiB) |

Lecture mémoire : la boucle seule de NINA-78 (~8,6 MiB) est plus
légère que CRuby (~19-32 MiB) ; les 100 000 acteurs culminent à
~27 MiB — borné par les vagues de SP_ACTOR_MAX (l'arène alloue par
blocs de 64 KiB à la demande, le budget 64 MiB/acteur est un plafond,
jamais pré-alloué). Spinel natif : ~2,8 MiB.

## CP-31 — REGAL, mini-framework web « Rack-like » (SPEC Rack adaptée)

- `String#split(sep)` (séparateur littéral, champs vides conservés,
  `""` -> `[]`, sep vide -> `SP_ERR_UNSUPPORTED`).
- `examples/regal.rb` : `Request` (env), `RegalApp` (base acteur :
  `handle` = read -> parse -> `call(env)` -> sérialise
  `[status, headers, body]`), `RegalServer` (un acteur app par
  connexion). `examples/regal_app.rb` : HelloApp (`/`, `/echo`, 404).
- `tests/run_regal.sh` : concatène regal.rb + regal_app.rb (pas de
  `require`), vérifie `/`, `/echo?x=1`, 404 via curl -> TOUT OK.
- Vérifié : `make test` 29x TOUT OK, `make test-asan` TOUT OK,
  `check-alloc` OK. Spec : `docs/regal_spec.md`, grammar §11,
  LIM-042/043.

## CP-32 — compilateur : `NINA-78 compile <script.rb> -o <exec>`

- `src/embed.c` : pipeline partagé `sp_run_source()` (init VM -> parse
  -> resolve -> run -> scheduler acteurs), utilisé par le CLI et par
  les exécutables générés ; `sp_vm_read_source()` (vm.c) pour charger
  une source en mémoire.
- `main.c` : sous-commande `compile` — embarque la source (échappée
  octet par octet) dans un `<out>.gen.c`, appelle `cc -std=c17 -O2
  -Isrc <gen> $NINA78_LIB|build/libNINA-78.a -o <out>`, nettoie le .gen.c.
- `tests/run_compile.sh` : sortie compilée == sortie interpréteur.
- check-alloc : main.c (coquille CLI) exclu du scan — l'arène reste le
  seul allocateur du cœur VM.
- Vérifié : `make test` TOUT OK, `make test-asan` TOUT OK,
  `check-alloc` OK, `run_compile.sh` TOUT OK, `actor_demo.rb` compilé
  -> même sortie.

## CP-33 — REGAL compilé vs puma + benchmark 100k complet (wall + RSS + taille)

REGAL compilé (`NINA-78 compile` sur regal.rb + regal_app.rb ->
build/regal_server, 148 048 B), ab sur :8080, même corps 32 octets,
`Connection: close` (`tests/run_regal_bench.sh`) :

| Serveur | ab -c 1 | ab -c 10 | Failed |
|---|---:|---:|---:|
| REGAL compilé (NINA-78) | 2 468 req/s | 3 484 req/s | 0 |
| puma 8.1.4 (`tests/run_puma_bench.sh`) | 2 150 req/s | 3 565 req/s | 0 |

Benchmark 100 000 itérations, wall clock interne + pic RSS
(`/usr/bin/time -l`) + taille binaire (`tmp/run_bench.sh`) :

| Runtime | while 100k | each/acteurs 100k | Pic RSS | Taille |
|---|---:|---:|---:|---:|
| NINA-78 boucle seule | 11 ms | — | 9 027 584 B (~8,6 MiB) | — |
| NINA-78 100 000 acteurs | 11 ms | 2 911 ms | 38 666 240 B (~36,9 MiB) | — |
| NINA-78 compilé 100k acteurs | 11 ms | 2 838 ms | 38 666 240 B (~36,9 MiB) | 148 048 B |
| CRuby 3.0.0p0 | 3,6 ms | 4,0 ms | 33 587 200 B (~32,0 MiB) | — |
| CRuby 3.3.14 | 3,8 ms | 3,1 ms | 17 137 664 B (~16,3 MiB) | — |
| CRuby 3.3.14 --yjit | 4,0 ms | 2,6 ms | 17 711 104 B (~16,9 MiB) | — |
| Spinel AOT (natif) | 0,05 ms | 0,10 ms | 2 899 968 B (~2,8 MiB) | 285 152 B |

Interprété vs compilé : mêmes perfs, même RSS (le binaire embarque juste
la source, 148 Ko). Note : CRuby 4.0.10 absent de cette machine au
moment du run — remplacements : 3.0.0 (/usr/local/bin) et 3.3.14
(/opt/homebrew/bin).

## CP-34 — optimisation : LTO sur le marcheur d'AST (boucle 100k 11 -> 8 ms)

Diagnostic : la boucle `while` 100k coûtait 11 ms contre 3,8 ms pour
CRuby 3.3.14. Micro-benchmarks (1 instruction = 7 ms, 2 = 11 ms) :
~65 ns/itération, soit ~6 ns/noeud d'AST — le coût est le dispatch de
l'arbre (node_at + step + enter + switch + sp_ast_get/sp_frame_get
cross-TU), pas les gardes. `-O3`, `-fomit-frame-pointer`, `-fno-stack-
protector` : aucun gain. **`-flto` inline les appels cross-TU du
marcheur** : boucle 100k **11 -> 8 ms**, 100k acteurs 2 911 -> 2 689 ms,
RSS inchangé. Adopté dans `CFLAGS` par défaut (test-asan compatible).
Reste un écart ~2x vs CRuby : taxe inhérente du tree-walking vs VM
bytecode ; la voie rapide reste Spinel AOT (0,05 ms). Voir LIM-045.

## CP-35 — compilé : contrats OFF par défaut, --contracts=all pour forcer

- `NINA-78 compile` génère un main avec `SP_CONTRACTS_OFF` par défaut ;
  l'exécutable accepte `--contracts=all` / `--contracts=off`.
- Coût mesuré des contrats (ils ne s'activent que sur require/ensure/
  invariant) : benchmark 100k acteurs 2 588 ms (all) vs 2 575 ms (off)
  ~0,5 % ; REGAL ab : 2 608/3 608 req/s (all) vs 2 639/5 357 (off,
  compilé) — écart dans le bruit, aucune contrat déclaré dans REGAL.
  `tests/run_regal_bench_contracts.sh` ajouté.

## CP-36 — étude : bytecode / pseudo-natif au lieu de l'interpréteur embarqué

- `docs/bytecode.md` : IR stack-machine (~40 opcodes) dérivé de l'AST,
  mini-VM cible, chaîne `compile --bytecode` + `ninavm`, et les voies
  natif (LLVM) / RISC-V / ARM par backend interchangeable.
- Aucune modification de code : discovery seule. LIM-044/045 restent
  valides en attendant l'implémentation.

## CP-37…CP-41 — bytecode stack-machine fonctionnel (BYTECODE_CODING_PLAN.md)

- `src/codegen.c` : AST résolu -> SpBytecode (code plat u32, sauts signés,
  pool chaînes, method_pc, table debug). `src/bcvm.c` : VM pile (frames,
  dispatch méthodes/builtin réutilisés). `src/bcfile.c` : .nbc (NBC1).
- CLI : `--bytecode` (run en mémoire), `compile --bytecode app.rb -o
  app.nbc`, `run app.nbc`.
- Tests : `tests/run_golden_bc.sh` (17 fixtures golden rejouées en
  bytecode : TOUT OK), `tests/run_bytecode.sh` (run .nbc == interprète).
- Perf : boucle 100k — interprété 8 ms, bytecode 5 ms ; .nbc = 1,2 Ko.
- LIM-047 : en bytecode, opcodes acteurs et contrats -> SP_ERR_UNSUPPORTED.
- make test / test-asan / check-alloc : OK.

## CP-43 — acteurs + blocs fonctionnels en mode bytecode

- Hook `sp_bc_attach()` : `sp_actor_step` exécute le bytecode partagé
  (sp_bc_run_actor / sp_bc_run_block) au lieu de re-parser la source.
- bcvm : opcodes acteurs délégués aux builtins, `Array#each` avec bloc
  via pc de bloc + table (params/locales) sérialisée dans le .nbc.
- Golden bytecode rejouée sur tests/golden + tests/actor + tests/blocks
  : TOUT OK. 100k acteurs en bytecode : 78 ms (vs 2 255 ms interprété).
- LIM-047 réduit : seuls les contrats DbC restent hors bytecode.

## CP-44 — REGAL en bytecode (.nbc) vs puma, même session

ab sur :8080, même corps, 0 échec des deux côtés (`tests/run_regal_bc_bench.sh`) :

| Serveur | ab -c 1 | ab -c 10 |
|---|---:|---:|
| REGAL bytecode (.nbc, `NINA-78 run`) | 11 586 req/s | 27 368 req/s |
| REGAL compilé C (interpréteur embarqué) | 6 546 req/s | 10 025 req/s |
| puma 8.1.4 | 8 665 req/s | 6 977 req/s |

Le bytecode bat le binaire C embarqué (~1,8x) et puma (~1,3x à -c1,
~3,9x à -c10) sur ce run.

## CP-45 — gros payloads depuis ./www : read_file + REGAL bytecode vs puma

- Nouveau builtin `read_file(path)` (contenu brut en arène).
- `tests/gen_www.sh` génère ./www (index.html 100 Ko + img0..15 500 Ko,
  base64 -> ~133 Ko / ~666 Ko servis). REGAL lit les fichiers à chaque
  requête via read_file ; puma via File.binread.
- ab -c 10 sur :8080, 0 échec : page HTML ~133 Ko — REGAL bytecode
  7 721 req/s (1 006 Mo/s) vs puma 4 800 req/s (625 Mo/s) ; image ~666 Ko
  — REGAL 2 788-3 190 req/s vs puma 3 229-4 529 req/s (puma légèrement
  devant en débit brut image, REGAL devant sur la page HTML).
- Fix robustesse : requête vide (EOF) -> 400 au lieu de crash acteur.
- Scripts : tests/run_big_bench.sh, tests/run_puma_big_bench.sh,
  tests/check_big.sh.

## CP-46 — boucle accept non bloquante (tcp_poll) : les acteurs s'entrelacent

- Nouveau builtin `tcp_poll(fd, timeout_ms)` (poll POLLIN).
- `RegalServer#serve` : `tcp_poll` + `tcp_accept` + spawn, puis
  `actor_drain()` à chaque tour — les connexions ne sont plus
  sérialisées par un drain bloquant par accept.
- ab -c 10 image ~666 Ko : img0 2 788 -> 3 225 req/s (img15 ~3 164,
  bruit de mesure) ; page HTML ~7 760 req/s. puma reste en tête sur le
  débit image brut (3 229-4 529 req/s) grâce à ses threads OS — NINA-78
  reste mono-thread coopératif (LIM-030), l'entrelacement des acteurs
  réduit l'écart.
- Note parser : un commentaire en première ligne d'un bloc `while`
  casse le parse (SP_ERR_SYNTAX) — commenter au-dessus de la boucle.

## CP-47 — benchmark 100k en bytecode : wall + RSS + taille

`/usr/bin/time -l`, boucle while 100k + 100k acteurs (`each`) :

| Mode | while 100k | 100k acteurs | Pic RSS | Taille |
|---|---:|---:|---:|---:|
| NINA-78 interprété (AST) | 8-10 ms | 2 302 ms | 36 175 872 B (~34,5 MiB) | — |
| NINA-78 bytecode (`run .nbc`) | 5 ms | 72 ms | 21 397 504 B (~20,4 MiB) | 1 654 B (.nbc) |
| NINA-78 `--bytecode` (en mémoire) | 5 ms | 70 ms | 19 251 200 B (~18,4 MiB) | — |

Le bytecode est ~32x plus rapide et ~40 % moins gourmand en mémoire que
l'AST sur 100k acteurs (les acteurs re-parsaient la source chacun en
mode AST ; en bytecode ils exécutent le code partagé).

## CP-48 — décimal fixe façon COBOL (float support)

Plus de virgule flottante binaire : un littéral `123.45` est un **décimal
fixe COBOL** — mantissa int64 à l'échelle 10^9 (`PIC V9(9)`), donc
`0.1 + 0.2` vaut exactement `0.3`. Lexer (`SP_TOK_DECIMAL`), parser
(`SP_NODE_DEC_LIT`), valeur (`SP_VAL_DECIMAL`), arithmétique `+ - * / %`
et comparaisons dans l'AST et le bytecode (`OP_PUSH_DEC`), `puts`/`to_s`,
`+=`/`-=` ; int et décimal se comparent numériquement (`2 == 2.0`).
Troncature vers zéro au 9e chiffre pour `*` et `/` (défaut COBOL).
Nouveau module `src/decimal.{h,c}` ; limite documentée LIM-050
(partie entière ~9 chiffres max). Tests : `tests/golden/core_decimal.rb`
(rejoué en bytecode via `run_golden_bc.sh`), `make test` + `test-asan` +
`check-alloc` verts.

## CP-49 — Hash (table associative) + graphes par Hash

Nouveau type `Hash` (DISCOVERY.md §23, plan `HASH_CODING_PLAN.md`) :
littéral `{ "k" => v }` (désambiguation `{` par lookahead `=>`), clés
String uniquement, chaînage en arène (256 seaux FNV-1a) + ordre
d'insertion préservé. API : `h[k]` (nil si absent), `h[k] = v`,
`length`/`size`, `has_key`, `keys`, `values`, `each { |k, v| ... }`
(acteur-par-entrée, comme Array#each). Deep-copy inter-arènes OK — un
Hash peut voyager comme message d'acteur. Bytecode : `OP_HASH_LIT` +
index sur hash. Graphes = Hash de listes d'adjacence
(`g["a"] = ["b","c"]`, LIM-051). Tests : `tests/golden/core_hash.rb`,
`core_graph.rb`, `core_hash_bad_key.rb` (interprété + bytecode),
`make test`/`test-asan`/`check-alloc` verts.

## CP-51 — mémoire « still » partagée read-only entre acteurs (DISCOVERY §25)

Les acteurs ne re-parsent plus la source en mode AST : ils partagent
l'AST + le programme résolus du superviseur (read-only après resolve),
via `SpActorSystem.shared_ast/shared_prog`. Les chaînes littérales et
les noms internés vont dans l'arène du superviseur (`SpProgram.lit_arena`),
pool immuable partagé. Isolation préservée : deep-copy CP-18 pour les
messages, aucun pointeur mutable partagé. Bench 100k acteurs `each`
(AST) : **37 MiB -> 28,5 MiB, 2 471 ms -> 66 ms** ; bytecode inchangé
(~20 MiB, code déjà partagé). ASan a détecté un UAF (internage dans
l'arène acteur d'une table partagée) — corrigé en internant dans le
pool partagé. `make test`/`test-asan`/`check-alloc`/`run_golden_bc.sh`
verts. Plan : `SHARED_MEMORY_CODING_PLAN.md`. Reste CP-52+ : persistent
containers (path-copying) et transfert de propriété one-shot (§25.3).

## CP-50 — contrôle mémoire des acteurs longévus (DISCOVERY §24.6)

Pas de GC (l'arène reste monotone, sûreté avant tout) mais : builtin
`actor_memory_used(handle)` (octets de l'arène privée de l'acteur, pool
partagé exclu) + option `--actor-heap-bytes=N` qui limite l'arène de
chaque acteur ; dépassement -> crash propre `SP_ERR_OUT_OF_MEMORY` (17),
superviseur notifié. Tests : `tests/actor/actor_memory.rb` (golden),
`tests/errors/actor_heap_exceeded.rb` + checks `run_golden.sh`.
`make test`/`test-asan`/`check-alloc`/`run_golden_bc.sh` verts.
Plan : `GC_ACTOR_CODING_PLAN.md`. CP-53+ : arène générationnelle ou
mark-sweep par acteur si `actor_memory_used` le justifie en production.

## CP-52 — revue complète du benchmark 100 000 (wall + RSS + taille)

Relevé frais (macOS arm64, `clock_ms()` + `/usr/bin/time -l`, 100 000
itérations, même corps ; CRuby 3.0.0p0 installé localement, Spinel AOT
= relevé antérieur faute de binaire local) :

| Runtime | while 100k | each 100k acteurs | RSS boucle | RSS acteurs | artefact |
|---|---:|---:|---:|---:|---:|
| NINA-78 AST | 7 ms | 71 ms | 2,75 Mo | 28,9 Mo | — |
| NINA-78 --bytecode | 5 ms | 72 ms | 2,75 Mo | 22,2 Mo | — |
| NINA-78 run .nbc | 5 ms | 80 ms | 2,74 Mo | 26,2 Mo | 707/945 o |
| NINA-78 compile (C) | 7 ms | 70 ms | 2,70 Mo | 28,8 Mo | 149 376 o |
| CRuby 3.0.0p0 | 3,0 ms | ~4 ms (each en ligne) | 32,1 Mo | — | — |
| Spinel AOT -O2 | 0,05 ms | 0,10 ms | 2,8 MiB | 2,8 MiB | 285 Ko |

Lecture : CP-51 a aplati le poste « code » (AST/littérales partagés) —
100k acteurs en AST passent de 2 471 ms/37 MiB (CP-43) à 71 ms/28,9 Mo ;
en bytecode le .nbc tient en < 1 Ko. Le compilé C embarque
l'interpréteur (perf = mode AST, artefact 149 Ko). CRuby reste plus
rapide en boucle nue (3,0 ms) mais 12x plus gourmand en RSS ; Spinel
AOT natif reste la référence de vitesse (0,05 ms). Tableau à jour dans
README.md.

## CP-53 — PoC reacteur IO (`--io=reactor`) : yield coopératif sur EAGAIN

Opt-in `--io=reactor` : sockets non bloquantes (`O_NONBLOCK` sur
listen/connect/accept), `tcp_read`/`tcp_write`/`tcp_accept` rendent
`SP_ERR_WOULDBLOCK` sur `EAGAIN`, le scheduler stash le message de
l'acteur (`pending_msg`), `poll()` les fds des acteurs suspendus, et
re-joue le message quand le fd est prêt. Hors acteur (main), poll
bloquant de repli. PoC : `tests/reactor_poc.rb` (2 acteurs lecteurs
servis sur un seul thread, OK en mode blocking, reactor et bytecode).

Bench 100k (wall / RSS) : reacteur = blocking (while 8 ms, 100k acteurs
72 ms / 28,9 Mo en AST ; 7 ms / 89 ms en bytecode) — le poll() ne coûte
rien tant qu'aucun acteur n'attend sur IO.

Risques exposés (honnêtes) : LIM-054 (re-jeu du message entier après
yield — pas de continuation ; sûr si l'IO bloquant est le premier effet
du bloc) et LIM-055 (`each` draine en ligne — un acteur qui yield
pendant ce drain bloque le main). Voir `docs/limitations.md`,
`docs/enhancement.md` §CP-46/CP-53.

## CP-54 — trois pas vers le parallélisme (PoC)

- **Step 1 (gratuit)** : `SP_ACTOR_STEP_BUDGET` (100 000 pas) enfin
  appliqué PAR MESSAGE d'acteur — préemption coopérative, un acteur
  glouton est crashé SP_ERR_LIMIT au lieu d'affamer le scheduler.
- **Step 2 (fork-per-actor, GCOS 8)** : builtins `actor_fork` /
  `actor_fork_send` / `actor_fork_receive` / `actor_fork_reply` /
  `actor_fork_wait` / `actor_fork_exit` — socketpair + fork, sérialisation
  nil/int/string. PoC `tests/fork_poc.rb`. Bench : 200 forks + aller-retour
  = 145 ms, RSS 2,75 Mo (COW) vs ~0,0007 ms/acteur in-process.
- **Step 4 (pool de threads)** : `--threads=N` — N workers OS dépilent
  sous mutex, exécutent hors mutex (arènes privées). Bench 1000 acteurs
  × 8000 itérations : 441 ms (mono) -> 168 ms (4) -> 137 ms (8 threads,
  8 cœurs). Le mutex ne paie que si le travail par acteur est conséquent.

Risques : LIM-056/057/058 (`docs/limitations.md`).

### CP-54 — benchmark complet re-joué contre CRuby 4.0.10 (rvm, +PRISM)

| implémentation | 100k while | 100k acteurs/each | RSS | artefact |
|---|---:|---:|---:|---:|
| NINA-78 AST | 8 ms | 98 ms | 28,9 Mo | — |
| NINA-78 --bytecode | 8 ms | 81 ms | 25,1 Mo | — |
| NINA-78 --io=reactor | 8 ms | 74 ms | 28,9 Mo | — |
| NINA-78 --threads=8 | 8 ms | 318 ms (mutex domine sur petits messages) | 29,1 Mo | — |
| NINA-78 compile (C) | 7 ms | 69 ms | 28,9 Mo | 184 272 o |
| CRuby 4.0.10 | 3,4 ms | 4,1 ms (each en ligne) | 19,7 Mo | — |
| CRuby 4.0.10 --yjit | 3,5 ms | 2,8 ms | 20,1 Mo | — |

Bug trouvé en passant : le gabarit C de `compile` n'initialisait pas
`actor_heap_bytes`/`threads` -> valeur garbage -> échec des gros `each`
en binaire compilé ; corrigé (champs initialisés explicitement).

## CP-55 — REGAL : keep-alive HTTP/1.1

`RegalApp#handle` boucle sur la connexion (plafond 100 requêtes) tant que
le client n'envoie pas `Connection: close` ; `write_response` émet
`Connection: keep-alive` sinon. Test : `tests/run_regal_ka.sh`
(3 requêtes sur une même connexion puis close) — TOUT OK.
Bug lexer trouvé en passant : ISS-056 (commentaire `#` dans un bloc).

### CP-55 — clustering + supervision + hot restart (PoC façon puma)

Nouveaux builtins : `actor_fork_check(pid)` (waitpid WNOHANG, -1 = vivant),
`actor_fork_kill(pid)` (SIGTERM), `actor_fork_recv(pid)` (réponse d'un
worker précis), table pid->socketpair. `examples/supervisor_demo.rb` :
3 workers forkés, boucle de supervision (re-fork des morts), hot restart
(SIGTERM + wait + re-fork) — sortie propre, 29 suites OK. Bug stdio
corrigé : fflush avant fork (tampon stdout hérité).

## CP-56 — benchmark ensemble page HTML 100 Ko + 16 images 500 Ko (REGAL vs puma)

`www/index.html` (100 Ko) référence img0..img15 comme ressources <img> ;
le client (`tests/www_client.rb`) sert l'ensemble des 17 URLs x 20
itérations (~162 Mo) en `Connection: close`, wall `clock_ms()` :
REGAL compilé **216-240 ms**, puma (ruby 4.0.10) **247-269 ms** — REGAL
en tête sur le set complet. Scripts : `tests/gen_www_page.sh`,
`tests/run_www_bench.sh`.

### CP-56 — req/sec classique (ab -c 1, page 100 Ko) : REGAL vs puma

ab -n 50 / -n 300, 0 failed : REGAL compilé **2 510-3 089 / 2 906-4 662
req/s**, puma (ruby 4.0.10) **2 137-2 587 / 1 770-2 249 req/s**. Note :
keep-alive HTTP/1.1 tient la connexion ouverte ; HTTP/1.0 (ab sans -k)
ferme après la réponse. Robustesse : un reset client (ab -c 10) crash
l'acteur connexion et propage au serveur — à isoler (ISS à ouvrir).
Scripts : `tests/run_reqsec_bench.sh`.

## CP-56 (fixes) — ISS-056 + ISS-057 corrigés

- ISS-056 : lignes vides/commentaires dans un bloc -> `parse_block_until`
  skippe désormais les NEWLINE entre instructions (parser.c).
- ISS-057 : `ECONNRESET`/`EPIPE` = EOF sur tcp_read/tcp_write ; le serveur
  REGAL ne meurt plus sur un reset client.
- Re-bench ab -c 10 (page 100 Ko) : REGAL compilé **6 259 / 8 348 req/s**
  (-n 50 / -n 300, 0 failed) vs puma **3 895 / 4 948 req/s**.

## CP-57.1 — GC acteurs, phase 1 : transfert de propriété one-shot (`each`)

Source : `DISCOVERY.md` §26, plan `ACTOR_GC_CODING_PLAN.md` §2 (option 4).

- `SpActor.msg_owned` (src/actor.h) : true si le message de la mailbox a
  été transféré SANS deep-copy.
- `spawn_block_actor` (src/builtins.c) : les scalaires
  (nil/bool/int/decimal — des valeurs, pas des pointeurs) sont poussés
  tels quels, sans deep-copy. Les conteneurs (string/array/hash) restent
  deep-copiés : le superviseur conserve la référence de l'élément du
  tableau, aucun pointeur mutable partagé entre arènes (§25.2).
- Test : `tests/actor/each_oneshot.rb` (scalaires + isolation conteneur).
- `make test` + `run_golden_bc.sh` : TOUT OK.
- Bench 100k : while 7 ms, acteurs `each` **61 ms** (81-98 ms avant).
- Phases 2 (arène générationnelle) et 3 (mark-sweep local) : plan §3/§4.

## CP-57.2 — GC acteurs, phase 2 : arène jeune/vieille par acteur

Source : `ACTOR_GC_CODING_PLAN.md` §3 (option 1, DISCOVERY.md §26.3).

- `SpVmOptions.actor_gc_bytes` + `--actor-gc-bytes=N` (défaut 1 MiB,
  clampé au heap acteur) ; template `compile` mis à jour (main.c).
- Chaque acteur a une **arène jeune** (`SpActor.young`) : les messages
  entrants (deep-copy, `actor_send` et spawn `each`) y sont déposés.
- `actor_receive` **promène** le message : deep-copy jeune -> arène
  principale, la valeur retournée reste valide après recyclage.
- Cycle GC en fin de tour scheduler (sequential only, LIM-060) :
  mailbox vide + pas de pending -> recyclage de l'arène jeune si
  `used >= gc_threshold` ; `gc_cycles++`, `gc_freed_bytes +=`.
- Builtins `actor_gc_cycles(h)`, `actor_gc_freed_bytes(h)`.
- Tests : `tests/actor/each_gc_young.rb` (conteneurs via arène jeune +
  isolation), `tests/actor/actor_gc_metrics.rb`, checks CLI
  `--actor-gc-bytes`. `make test` + `run_golden_bc.sh` : TOUT OK.
- ISS-058 ouvert : segfault pré-existant `--bytecode` classe + `each`.
- Bench 100k : while 7 ms, acteurs 72 ms (phase 1 : 61 ms ; mesure
  bruitée, même ordre de grandeur).

## CP-57.3 — GC acteurs, phase 3 : mark-sweep conservateur local

Source : `ACTOR_GC_CODING_PLAN.md` §4 (option 2, DISCOVERY.md §26.3).

- `arena.c` : en-tête de chunk 16 octets (hors accounting `used_total`,
  budget = charge utile) + freelist first-fit avec split ; nouveau
  `sp_arena_gc(a, roots, n)` : marquage conservateur (racines externes
  + balayage des mots alignés pointant dans l'arène) puis sweep.
- `scheduler.c` : en fin de tour, mailbox vide et pas de pending,
  si l'arène principale de l'acteur >= `--actor-gc-bytes` ->
  `sp_arena_gc` avec racines {vm.source, mailbox.slots} ;
  `gc_cycles++`, `gc_freed_bytes +=`.
- `make test`, `run_golden_bc.sh`, `make test-asan`, `check-alloc` :
  TOUT OK. Bench 100k : 61 ms (défaut) / 57 ms avec
  `--actor-gc-bytes=4096` (cycles GC actifs).
- LIM-060 révisé : le sweep conservateur ne tourne qu'en séquentiel,
  hors pas d'évaluation (mailbox vide) — un acteur longévif a désormais
  une arène principale recyclable, RSS plafonnable.

## CP-58 — REGAL en MVC « à la Camping » (DISCOVERY.md §27)

- builtin `String#html_escape` (builtins.c, resolve.c) + golden
  `tests/golden/strings_html_escape.rb`.
- `examples/regal.rb` : `RegalApp#route/dispatch/view_404` + `call`
  par défaut (404). Dispatch = nom d'action (pas de `send` en NINA-78).
- `examples/regal_mvc_app.rb` : modèle `Post` (invariant), routes
  GET /, /posts, /hello, vues `view_*` avec html_escape. Init paresseux
  (actor_spawn n'appelle pas initialize) ; boucle `while` (les objets
  ne passent pas dans les acteurs `each`).
- `tests/run_regal_mvc.sh` : 200 + contenu HTML échappé + 404 -> TOUT OK.
- `make test`, `run_golden_bc.sh` : TOUT OK. README : note _why.

## CP-58 (suite) — page de lancement façon rubycamping.org

- `examples/camping_home.rb` : app REGAL servant la page « Camping,
  25/12 0:00 — the site goes camping » (NINA-78 edition).
- `tests/run_camping_home.sh` : vérifie Camping / 25/12 0:00 / REGAL
  + 404 -> TOUT OK.

## CP-59 — write_file / append_file binaires (DISCOVERY §29, BINFILE_CODING_PLAN.md)

- `src/builtins.c` : `fn_write_file`/`fn_append_file` (patron
  `fn_read_file` : chemin tampon pile 4096, `fopen("wb"/"ab")`,
  `fwrite` en boucle depuis l'arène — aucun malloc hors arène) +
  entrées table ; `src/resolve.c` : noms ajoutés à `is_builtin_name`.
- Sémantique : `write_file(path, data) -> octets écrits`,
  `append_file(path, data) -> octets écrits` ; `data` String
  (binaire-compris, `\0` OK) ; `SP_ERR_TYPE` (7) / `SP_ERR_IO` (3) /
  `SP_ERR_LIMIT` (16, chemin ≥ 4096).
- Tests : `tests/golden/core_io_write.rb` (write + append + read-back,
  octet NUL, fichier vide), `tests/errors/io_write_bad_type.rb`,
  `tests/errors/io_write_bad_path.rb`, 2 `check` dans
  `tests/run_golden.sh`. `make test`, `make test-asan`,
  `make check-alloc`, `sh tests/run_golden_bc.sh` : TOUT OK.
- Docs : `docs/grammar.md` §10.1, LIM-048 révisé.
- Débloque la persistance MVP (WAL append-only, snapshot) — premier
  pas vers le bloqueur B1 de DISCOVERY §28 (Glyphes).

## CP-60 — Float IEEE 754 binary64 (DISCOVERY §30, FLOAT_CODING_PLAN.md)

- `src/value.{h,c}` : tag `SP_VAL_FLOAT` (`double`), constructeur,
  égalité IEEE (+ comparaisons mixtes float/int/décimal en double),
  deep-copy scalaire. `src/lexer.{h,c}` : suffixe `f`/`F` et exposant
  `e[+-]?digits` -> `SP_TOK_FLOAT` (rétrocompatible : `2.5` reste
  décimal COBOL). `src/parser.c` : `SP_NODE_FLOAT_LIT` via `strtod`
  (tampon 64 o — un tampon de SP_MAX_TOKEN_BYTES inliné dans
  parse_primary épuisait la pile à -O2, test_depth_limit).
- `src/eval.c` : arithmétique/comparaison/négation float (promotion
  double ; `1.0f/0.0f` -> `inf`, `0.0f/0.0f` -> `nan`, jamais
  d'erreur) ; `src/builtins.c` : `to_s` plus court aller-retour,
  `puts` float, builtin `float(x)` (minuscule : un nom capitalisé est
  une classe pour le lexer). Bytecode : `OP_PUSH_FLOAT` +
  arith/cmp/nég float dans `bcvm.c`.
- Tests : `tests/golden/core_float.rb` (f/exposant, `0.1f+0.2f !=
  0.3f` vs `0.1+0.2 == 0.3`, inf/nan, `float()`, `to_s`, mixte),
  `tests/errors/float_bad_literal.rb`, check dans `run_golden.sh`.
  `make test` (29 suites), `make test-asan`, `make check-alloc`,
  `run_golden_bc.sh` : TOUT OK.
- Docs : `docs/grammar.md` (token FLOAT, `float(x)`), LIM-061.
- Débloque le bloqueur B3 de DISCOVERY §28 (index vectoriel Glyphes).

## CP-62 — Graph first-class natif C (DISCOVERY §32, GRAPH_CODING_PLAN.md)

- `src/graph.{h,c}` (nouveau) : `SpGraph` 100 % arène — nœuds denses
  (label interné + props Hash + liste d'adjacence), arêtes
  (dst, type, poids double CP-60) ; `sp_graph_bfs` en C ; sérialisation
  binaire `NGB1` (magic + version + noms internés + nœuds + section
  arêtes séparée) / `sp_graph_deserialize`.
- `src/value.{h,c}` : tag `SP_VAL_GRAPH`, identité, deep-copy ->
  `SP_COPY_UNSUPPORTED` (jamais de pointeur mutable partagé entre
  arènes). `src/builtins.c` : `Graph.new`, `Graph.load`, `add_node`,
  `add_edge`, `node`, `neighbors`, `edges_from`, `bfs`, `size`, `save`
  (`SP_RECV_GRAPH`). `src/eval.c` : dispatch récepteur graphe +
  sentinelle classe -2 pour `Graph` ; `src/resolve.c` : sentinelle ;
  `src/codegen.c`/`src/bcvm.c` : `Graph.new`/`Graph.load` compilés en
  appel builtin sans récepteur (PUSH_NIL + OP_SEND).
- Tests : `tests/golden/core_graph_native.rb` (CRUD + BFS + save/load
  round-trip), `tests/errors/graph_bad_id.rb` (SP_ERR_INDEX),
  `graph_load_corrupt.rb` (SP_ERR_IO), checks dans `run_golden.sh`.
  `make test` (29), `make test-asan` (29), `make check-alloc`,
  `run_golden_bc.sh` : TOUT OK.
- Docs : `docs/grammar.md` §11, LIM-063.
- Bugs attrapés en route : wild write via `put_str(p + 1, ...)` (char**
  rvalue) dans la sérialisation ; section arêtes écrite avant les nœuds
  cibles au load.

## CP-63 — MasgPack : sérialisation binaire façon MessagePack (DISCOVERY §33, MASGPACK_CODING_PLAN.md)

- `src/masgpack.{h,c}` (nouveau) : encodeur/décodeur récursifs 100 %
  arène, little-endian ; nil/bool/int64 (fixint ou 0xd3)/float64 0xcb/
  décimal ext8 0x01 (mantissa int64 exacte)/fixstr-str8-16-32/
  fixarray-array16-32/fixmap-map16-32 (clés String). Profondeur bornée
  SP_COPY_DEPTH_MAX. Graph/objet/classe/bloc -> SP_MP_UNSUPPORTED.
- Builtins `MasgPack.pack`/`MasgPack.unpack` via pseudo-classe
  sentinelle -3 (resolve/eval/codegen/bcvm, comme Graph -2).
- Tests : `tests/golden/core_masgpack.rb` (round-trip tous types +
  imbrication + fichier disque via CP-59), `tests/errors/
  masgpack_truncated.rb` (SP_ERR_IO), `masgpack_unsupported.rb`
  (SP_ERR_UNSUPPORTED). `make test` (29), `test-asan` (29),
  `check-alloc`, `run_golden_bc.sh` : TOUT OK.
- Docs : `docs/grammar.md` §12, LIM-064.

## CP-64 — Property : persistance clé-valeur façon PStore, adossée à MasgPack (DISCOVERY §34, PROPERTY_CODING_PLAN.md)

- `src/property.{h,c}` (nouveau) : `SpProperty { path, SpHash *data }`,
  100 % arène ; fichier = `PRP1` + MasgPack.pack(hash) (CP-63, aucun
  codec maison) ; `sp_property_load` (fichier absent = store vide,
  en-tête invalide/tronqué = SP_PROP_IO), `sp_property_save` (écriture
  `path.tmp` + `rename`, atomique). `SP_VAL_PROPERTY` : identité,
  `SP_COPY_UNSUPPORTED` entre arènes (comme Graph CP-62).
- `src/hash.{h,c}` : `sp_hash_delete` (déliage seau + ordre d'insertion),
  `sp_hash_keys` (Array des clés, ordre d'insertion).
- Pseudo-classe sentinelle -4 (resolve/eval/codegen/bcvm) :
  `Property.new(path)` ; méthodes d'instance `fetch`, `has_key`
  (`?` non lexable), `delete`, `keys`, `size`, `save` ;
  `p["k"]`/`p["k"] = v` (index read/write AST + OP_INDEX/OP_INDEX_SET
  bytecode, save auto façon PStore hors transaction) ;
  `p.transaction { |t| ... }` en AST (bloc exécuté avec le store, save
  si succès, aucun save si exception — LIM-065 en bytecode).
- Tests : `tests/golden/core_property.rb` (rejoué en bytecode),
  `tests/property_transaction.rb` (AST seul), `tests/errors/
  property_corrupt.rb` (SP_ERR_IO). `make test` (29), `test-asan` (29),
  `check-alloc`, `run_golden.sh`, `run_golden_bc.sh` : TOUT OK.
- Docs : `docs/grammar.md` §13, LIM-065.

### CP-64 — addendum : rehash dynamique du Hash, arène à croissance auto, benchmarks

- **Hash (CP-49) : rehash dynamique** — `SP_HASH_BUCKETS` 256 fixe
  rendait l'insertion O(n²) au-delà de ~1k entrées (chaînes de ~390
  nœuds à 100k). Les seaux doublent maintenant au facteur de charge 4
  (plafond 2²⁰), relink via la liste d'insertion ; 100k insertions de
  clés neuves : 717 ms -> **45 ms**.
- **Arène à croissance automatique (CP-64)** — `SpArena.max_budget` +
  `sp_arena_set_max()` : budget 64 Mo -> croissance ×2 jusqu'à 256 Mo
  par défaut (`--heap-max-bytes=N`) ; `--heap-bytes=N` fige le plafond
  (max = N, comportement strict antérieur) ; arènes d'acteurs toujours
  plafonnées (`--actor-heap-bytes` = plafond strict, test golden
  "acteur hors arene" toujours 17).
- **Property#transaction corrigé** — `in_tx` : les `[]=`/`delete` dans
  un bloc de transaction n'auto-savent plus (O(n²) + OOM à 100k) ;
  save unique au commit, façon PStore.
- **Benchmarks Property vs CRuby 4.0.10 PStore** (1 transaction, macOS
  arm64, `/usr/bin/time -l`) : 100k writes 51 ms vs 74.8 ms ; workload
  250k ins / 60k upd / 40k del / 100k ins (final 310 000) : NINA
  **~295 ms / 182 Mo / 5,1 Mo** vs CRuby **337 ms / 114 Mo / 5,6 Mo**.
- `make test` (29), `run_golden.sh`, `run_golden_bc.sh`, `check-alloc` :
  TOUT OK.

### CP-64 — addendum 2 : phase 5 du benchmark (100 × 1k updates)

Benchmark 5 phases (250k ins / 60k upd / 40k del / 100k ins / 100×1k upd,
final 310 000) : NINA **276 ms / 213 Mo / 5,1 Mo** vs CRuby PStore
**360 ms / 114 Mo / 5,6 Mo**. Phase 5 (updates pointés de clés
existantes) à égalité 32 ms des deux côtés. README + DEVLOG à jour.

### CP-64 — addendum 3 : Property.update(path) { |file| ... } — acteur par round

- Nouveau builtin `Property.update(path) { |file| ... }` (sentinelle
  -4, AST uniquement) : spawn d'un acteur-bloc (message = chemin),
  drain synchrone ; l'acteur charge le Property, modifie, sauve, meurt
  — `sp_actor_destroy` libère son arène entière (GC après écriture).
- Bench : 100 rounds read+1k upd+write sur store 100k entrées =
  **1 391 ms, RSS plat ~86 Mo** (vs CRuby PStore 5 619 ms ; NINA
  in-process OOM à ~20 rounds car l'arène monotone accumule chaque
  decode). Test : `tests/property_update.rb` (100 rounds, sortie 1/1/2).
- Piège documenté : `[]=` auto-save dans la boucle -> 1 save/écriture
  (O(n²) d'encodage) ; utiliser `transaction` dans le bloc.
- `make test`, `run_golden.sh`, `run_golden_bc.sh`, `check-alloc` : OK.

### CP-64 — addendum 4 : memo LLM `docs/actors-for-llm.md`

- `docs/actors-for-llm.md` : pour un LLM qui code, la règle mesurée
  « read → modify → write répété = un acteur par round » avec les
  chiffres (CRuby PStore 5 619 ms / 55 Mo ; NINA in-process OOM ~20
  rounds / 338 Mo ; NINA `Property.update` 1 391 ms / 86 Mo plat),
  le pattern, et les règles de sûreté (pas de pointeur mutable partagé,
  un propriétaire par fichier, transaction dans le bloc, blocs AST).
- README : entrée dans la documentation map.

### CP-64 — addendum 5 : README, phase 5 = read+change+write+re-read disque

La phase 5 du benchmark force le disque à chaque round (read →
1k upd → write → re-read) : MasgPack 14,9 ms/round vs Marshal
54,8 ms/round (10 rounds : 149 ms vs 548 ms ; 100 rounds via
Property.update : 1 391 ms, RSS plat 86 Mo vs CRuby 5 619 ms).
README corrigé en conséquence.

## CP-65 — Graph : vocabulaire GQ complet (DISCOVERY §35)

- `src/graph.{h,c}` : index label (par label, ids croissants), index
  d'adjacence entrante (`in_edges`/`next_in`) pour `go_back`,
  tombstones (`alive`, `drop` — jamais de free, arène monotone),
  sérialisation version 2 (octet alive par nœud, arêtes vers nœuds
  morts non écrites). `sp_graph_node` retourne NULL pour un tombstone.
- Builtins : `find(label)` (label inconnu -> `[]`, règle C2),
  `count` / `count(label)`, `labels`, `edge_types`, `go(id, type)`,
  `go_back(id, type)` (ids triés croissant), `set(id, key, val)`,
  `drop(id)`, `link(a, type, b)` (alias `add_edge`, poids 1.0).
  `neighbors`/`edges_from`/`bfs`/`size` ignorent les tombstones.
- Test : `tests/golden/core_graph_gq.{rb,expect}` (find/count/go/
  go_back/set/drop/link + save/load avec tombstone). `make test`,
  golden CLI + bytecode, `make check-alloc` : verts.
- Hors scope (note) : la forme `find(label) { |props| … }` du §35.3
  demandrait un appel de bloc synchrone depuis un builtin (seul
  `each`/`transaction` consomment un bloc aujourd'hui) ; le filtre
  where se fait en Nina via `find(...).each { |id| … g.node(id) … }`.

## CP-66 — Graph persistant : snapshot + WAL de deltas + checkpoint (DISCOVERY §36, GRAPH_WAL_CODING_PLAN.md)

- `src/graph.{h,c}` : `SpGraph` gagne `arena/path/persist/dirty/replaying`.
  `Graph.open(path)` charge le snapshot + rejoue `path.wal` (records =
  u32 LE len + MasgPack `["op", args…]`, ops add_node/add_edge/set/drop)
  et marque le graphe persistant. `sp_graph_wal_append` (O(1), append
  binaire), `sp_graph_checkpoint` (snapshot + tronque le WAL),
  `sp_graph_wal_truncate`, registry statique + `sp_graph_checkpoint_all`.
- Builtins : `Graph.open(path)` (sentinelle -2, eval.c + codegen),
  `g.checkpoint` ; `add_node`/`add_edge`/`set`/`drop`/`link` appendent
  leur delta WAL si persistant ; `save` sur le path d'origine tronque
  le WAL. `Graph.new`/`Graph.load` inchangés (rétrocompatible).
- `src/scheduler.c` : `sp_graph_checkpoint_all()` en fin de
  `sp_scheduler_run` (chemins coopératif et parallèle) — checkpoint auto
  quand le dernier acteur meurt.
- Test : `tests/graph_wal.rb` (mutations sans save -> reopen rejoue le
  WAL ; drop rejoué ; checkpoint explicite). `make test`, golden CLI +
  bytecode, `make check-alloc` : verts.

## CP-67 — VM bytecode : dispatch computed-goto (DISCOVERY §37 étape 1)

- `bc_exec` (src/bcvm.c) : `switch (op)` -> `goto *dispatch[op]` sous
  `__GNUC__` (table `&&L_OP_*`, pragma `-Wgnu-label-as-value`), fallback
  switch sinon. `break;` -> `continue;`, `default:` -> `L_OP_DEFAULT`
  avec garde `op >= OP_KIND_COUNT`.
- 100k while in-process : bytecode 5-6 ms -> **4 ms** (AST 7-8 ms).
- `make test`, golden CLI + bytecode, `make check-alloc` : OK.

## CP-68 — Backend natif aarch64 (DISCOVERY §37 étape 2, NATIVE_CODEGEN_CODING_PLAN.md)

- Nouveau `src/native_arm64.{h,c}` : traduit le top-level bytecode en
  code machine arm64 (mmap MAP_JIT + pthread_jit_write_protect_np) pour
  PUSH_INT/NIL/TRUE/FALSE, LOAD/STORE_LOCAL, ADD/SUB/MUL, LT/LE/GT/GE/
  EQ/NE, NEG, JMP/JMP_IF_FALSE, POP, DUP, RETURN, HALT. Tout autre
  opcode -> traduction refusée, fallback VM bytecode ; arith non-entière
  -> fallback à l'exécution. Buffers JIT en mmap (check-alloc OK).
- CLI : `--native-arm64` (embed.c `sp_run_source_native`).
- 100k while : bytecode 4 ms, natif ~parité (pile opérandes en mémoire ;
  le vrai gain demande le cache de sommet de pile en registres, étape 2b).
- make test (hors oom_test, ECHEC préexistant aussi sur arbre propre),
  golden CLI + bytecode, check-alloc : OK.

### CP-68 — addendum étape 2b : sommet de pile en registres

- Invariant `top_valid` : w11/x10 = sommet de pile ; spill mémoire
  uniquement aux cibles de sauts et avant push. `tests/run_golden_native.sh`
  : 30/30 OK (fallback VM pour opcodes hors sous-ensemble).
- Compteur de pas : +8 par saut arrière (approx. corps de boucle), sinon
  boucle infinie native vs limite VM (limit_max_steps).
- 5M while wall : bytecode 337 ms, natif 333 ms — parité ; le vrai gain
  demanderait aussi les locaux en registres (étape 2c).

### CP-68 — addendum étape 2c : sp en registre (x16), locaux 0-7 en x19-x26

- x16 = sp persistant, x19-x26 = valeurs des locaux 0-7 (tags en
  mémoire), prologue/epilogue stp/ldp. Golden natif 30/30 OK.
- 5M while wall : bytecode ~332-359 ms, natif ~328-338 ms — natif
  maintenant >= VM bytecode (bruit de mesure), borne CRuby ~170 ms.

### CP-68 — addendum étape 2d : invariant "sommet toujours en registres"

- Plus de spill/reload aux sauts : top en w11/x10 à chaque frontière
  d'opcode (reload après POP/STORE_LOCAL/JMP_IF_FALSE), gardes runtime
  `cbz x16` (sp==0) sur spill/reload. Sauts = branchements purs.
- Golden natif 30/30 OK. 5M while : natif 331-333 ms vs bytecode 340 ms
  (gain modeste, ~3 %) — le coût dominant reste le tag-check + sp
  arithmétiques, pas la mémoire.

## CP-68 — README : backend natif arm64 documenté

- Table benchmarks : ligne `--native-arm64` ; paragraphe JIT (registres,
  fallback VM, 5M while 331-333 ms vs 340 ms bytecode, golden natif
  30/30). Section Compiler & bytecode : IR -> aarch64 natif, plan
  NATIVE_CODEGEN_CODING_PLAN.md, prochaine cible RISC-V.

## CP-71 — Graph : historique de révisions `.ghist` (DISCOVERY §38, RUCKBICK_CODING_PLAN.md)

- `src/graph.{h,c}` : `generation`/`watermark` dans `SpGraph` ;
  `sp_graph_ghist_path/append/scan/read`. Sidecar `path.ghist` append-only
  (header magic `GHST1` + identity FNV-1a du path ; frame = u64 gen + u32
  len + MasgPack `["commit", gen, branch, author, deltas]`), JAMAIS
  tronqué par le checkpoint CP-66. Scan refuse frame tronquée ou
  génération non monotone. Buffer de lecture en arène (check-alloc OK).
- `src/builtins.c` : `Graph.open` scanne le `.ghist` (génération/watermark,
  `.ghist` corrompu -> SP_ERR_IO) ; nouveaux builtins `g.commit(branch,
  author, deltas)` -> génération, `g.history` -> [générations],
  `g.diff(r1, r2)` -> frames O(changed), `g.watermark`.
- Test : `tests/golden/core_graph_ghist.{rb,expect}` (commit, history,
  diff, reopen, checkpoint ne tronque PAS le .ghist). Golden CLI +
  bytecode + natif, `make test`, `make check-alloc` : verts (hors oom_test
  préexistant).

## CP-72 — Ruckblick.nina : un acteur par commit (DISCOVERY §40)

- `lib/ruckblick.nina` (pur NINA-78, concaténé — pas de require) :
  `Writer` (ouvre le graphe depuis le path — un graphe ne traverse pas
  les mailboxes — applique les ops, append le `.ghist` via `g.commit`,
  meurt : run() = une exécution par message, pas de serveur long vivant,
  pattern « one actor per read-modify-write round » façon CP-64) et
  `Follower` (history/diff/watermark, lecture seule).
- `tests/ruckblick_driver.rb` + `tests/run_ruckblick.sh` : 2 commits via
  2 acteurs Writer, puis history/diff/watermark via 3 acteurs Follower.
  Vert.

## CP-73 — Ruckblick push/pull sur TCP loopback (DISCOVERY §40)

- `tests/ruckblick_server.rb` (:8091, reçoit un pack MasgPack de frames
  `.ghist`, re-committe chaque frame dans sa base locale) et
  `tests/ruckblick_client.rb` (2 commits locaux, pousse `g.diff(0,
  g.watermark)` packé). `tests/run_ruckblick_pushpull.sh` : serveur en
  arrière-plan, client pousse, vérifie `ok`/`2` des deux côtés et le
  `.ghist` serveur. Vert.

### CP-71/72 — addendum : heavy bench Ruckblick (tests/run_ruckblick_bench.sh)

30 000 commits (add_node + set + `g.commit` chacun), arène 256 Mo :
phase 1 = **2 511 ms** (~84 µs/commit, append `.ghist` + WAL O(1) inclus) ;
history + `diff(0, 30000)` = **28 ms** (O(changed) confirmé) ; reopen
(replay WAL 1,5 Mo + scan `.ghist` 2,6 Mo) = **16 ms**, watermark 30 000.
Tailles : `.wal` 1 528 976 o, `.ghist` 2 636 949 o (~88 o/commit).
Phase acteur : 400 commits via acteurs Writer = 28 ms (~70 µs/acteur,
spawn + Graph.open + commit). Au-delà d'environ 450 spawn+drain
séquentiels : segfault -> **ISS-059** (ouvert). 40k commits dépassent
l'arène (plafond 256 Mo) : plafond honnête du bench.

### ISS-059 — debug : segfault de la boucle spawn+drain (FIXED)

Repro `tests/run_debug059.sh` (10k commits puis 600 spawn+send+drain),
ASan/UBSan. Deux causes :
1. `sp_graph_ghist_append` (CP-71) : `unsigned char hdr[12]` mais le
   header `.ghist` fait 13 octets — écriture `hdr[12]` (stack-buffer-
   overflow, 1 octet sur la pile). Corrigé : `hdr[13]`, write du header
   en un `fwrite`.
2. use-after-free : `g_reg` (registry CP-66 des graphes persistants)
   gardait les `SpGraph*` des acteurs détruits ; `sp_graph_checkpoint_all`
   (fin de `actor_drain`) lisait l'arène libérée. Corrigé :
   `sp_graph_unregister_arena(&actor->vm.arena)` dans `sp_actor_destroy`.
Après fix : 600 itérations clean sous ASan, bench 30k commits + 1000
commits acteur = 65 ms, toutes les suites golden (CLI/bytecode/natif),
check-alloc, `make test` : verts (hors oom_test préexistant).

## CP-74 — `require "path"` (DISCOVERY §41)

- parser : `require "..."` accepté au niveau programme ; resolve :
  `sp_resolve_into` (append dans le SpProgram, ISS-014 clos), registry
  require-once `prog->required` ; `SpMethodInfo.ast`/`SpClassInfo.ast`
  pour les nœuds des fichiers requis ; eval swap `ev->ast` à l'appel.
- `sp_require_scan_toplevel` (load-time, dans `sp_vm_resolve`) + runtime
  `sp_eval_require` ; builtin `require` (AST + bytecode, codegen émet
  aussi les classes des fichiers requis via `cg_emit_class`).
- Tests : `tests/golden/core_require.{rb,expect}` + `lib_hello.nina` ;
  `tests/run_ruckblick.sh` charge désormais `lib/ruckblick.nina` par
  require. `make test`, golden CLI/bytecode/natif, check-alloc : verts.

## CP-75 — pré-dev : discovery §42 + squelette à contrats (examples/ruckblick.nina)

- DISCOVERY §42 : mapping commandes (add/interactive/rm/get/set vs git),
  contrats par méthode (DbC, pureté docs/contracts.md : ivars/params/
  result/old uniquement — pas de labels sur `ensure`, pas de `result`
  en local).
- `examples/ruckblick.nina` : classes Repo + Cli, un contrat par méthode,
  corps en squelette. Parse + resolve OK en AST et bytecode.

## CP-75 — CLI `ruckblick` (examples/ruckblick.nina, DISCOVERY §42, RUCKBICK_CLI_CODING_PLAN.md)

- Nouveaux builtins C : `args()` (arguments CLI après le script, via
  `SpVmOptions.prog_argc/prog_argv`), `list_dir(path)`, `read_line()`
  (stdin), `path_kind(path)` (stat), `String#to_i`. parse_args : les args
  après le script ne sont plus une erreur d'usage (check golden mise à
  jour).
- `examples/ruckblick.nina` : Repo (add_file/add_path récursif/rm_path/
  interactive/commit/push/pull/clone/checkout) + Cli#dispatch, un contrat
  par méthode (squelette §42 validé au resolve, AST + bytecode).
- Test de bout en bout `tests/run_ruckblick_cli.sh` : add dossier ->
  set (commit + push vers serveur CP-73) -> history -> rm -> interactive
  (stdin piped). Vert. `make test`, golden CLI/bytecode/natif,
  check-alloc : verts.

## CP-77 — Optimisations hot loop Levenshtein (DISCOVERY §45, plans/LEV_OPTIM_CODING_PLAN.md)

- `String#[]` en bytecode : chemin inline dans `OP_INDEX` (bcvm.c) au lieu
  de `sp_builtin_dispatch` (plus de lookup de nom par accès) — CP-76
  inchangé en AST. Note : pas d'opcodes dédiés `OP_STR_GET`/`OP_ARR_GET`
  émis au codegen — sans inférence de types statique le receveur n'est pas
  connu à la compilation ; le dispatch inline côté bcvm est strictement
  équivalent et couvre tous les receveurs.
- Nouveau builtin `Array#swap_with(other)` : échange O(1) des buffers
  internes (contrat : argument Array, tailles quelconques, retourne self).
- `examples/levenshtein.nina` : copie de ligne `prev[i] = curr[i]` remplacée
  par `prev.swap_with(curr)` (toutes les cellules de `curr` sont réécrites à
  chaque ligne, aucun zéroissage nécessaire). total=50200 préservé.
- Golden : `tests/golden/str_index.{rb,expect}`,
  `tests/golden/array_swap.{rb,expect}`. `make test`, golden
  CLI/bytecode/natif, check-alloc : verts.
- Bench `tests/run_levenshtein_bench.sh` (macOS arm64, clock_ms + peak RSS,
  200 répétitions × 45 paires, total=50200) :

| implémentation | while avant | while après | acteurs avant | acteurs après | RSS |
|---|---|---|---|---|---|
| CRuby 4.0.10 | 59 ms | 52 ms | — | — | 32 MB |
| NINA-78 AST | 192 ms | 146 ms | 208 ms | 166 ms | 50 MB |
| NINA-78 --bytecode | 104 ms | **79 ms** | 109 ms | **86 ms** | 47 MB |
| NINA-78 compile (C) | 171 ms | 160 ms | 173 ms | 162 ms | 48 MB |

- Hors scope (inchangé §45.3) : SIMD, JIT du hot loop, `Array#prefix_min`.

## CP-78 — Vector first-class, Option A de DISCOVERY §46 (plans/VECTOR_CODING_PLAN.md)

- `src/vector.{h,c}` : `SpVector` = buffer contigu de `double` dans l'arène
  (8 o/élément, 2× moins qu'un Array de Float), `SP_VAL_VECTOR`,
  `sp_value_vector`/`sp_value_as_vector`, identité, deep-copy inter-arènes
  -> `SP_COPY_UNSUPPORTED` (comme Graph/Property).
- Pseudo-classe `Vector` (sentinelle -5, resolve.c/eval.c/codegen.c) :
  `Vector.new(n)` zéro-rempli, plafond 16M. Index `v[i]`/`v[i] = x`
  inline en AST (eval.c) et bytecode (bcvm.c OP_INDEX/OP_INDEX_SET),
  hors bornes -> nil / SP_ERR_INDEX (taille fixe). Accepte Float, Decimal
  (littéraux `1.5` sont DECIMAL CP-48) et Integer.
- Builtins `SP_RECV_VECTOR` : `size`/`length`, `add`/`sub` (binaire, tailles
  égales, retournent self), `scale`, `dot`, `sum`, `map_square`, `fill`.
  Noms sans `!` (le lexeur n'accepte pas `!` dans les identifiants).
- MasgPack : ext type 0x02 (`VEC` = u32 len + len float64 LE), ext8/16/32 ;
  round-trip vérifié via `MasgPack.pack/unpack` et persistance `Property`.
- `to_s` -> `#<Vector len=N>`.
- Golden : `vector_basics`, `vector_index_write` (SP_ERR_INDEX), `vector_masgpack`
  (round-trip Property). `make test`, golden CLI/bytecode/natif,
  check-alloc : verts.
- Bench `tests/run_vector_bench.sh` (1M éléments, macOS arm64, clock_ms +
  peak RSS) : **Vector dot 1 ms** (builtin C auto-vectorisé) vs boucle
  `while` sur Array NINA **69–110 ms** vs CRuby 4.0.10 **62 ms** ;
  add+sum Vector 1 ms. RSS 166 Mo dominé par les deux Array de SpValue
  (16 o/élément) — le Vector lui-même ne coûte que 8 Mo pour 1M.
- LIM-067 : Vector non partageable entre acteurs (SP_COPY_UNSUPPORTED) ;
  NEON explicite = CP-79 (hors scope Option A).

## CP-79 — AOT C partiel des « hot methods » (DISCOVERY §47.3 voie A + §48, plans/AOT_HOT_CODING_PLAN.md)

- `src/aot.{h,c}` : `sp_aot_emit()` parcourt l'AST résolu et émet du C pour
  les méthodes eligibles (corps = while/if/assign/arith/index/appels
  length/push/pop/swap_with/self sur méthode eligible) ; inférence locale
  des slots (int64_t/double quand possible) ; repli VM sinon.
  Helpers runtime C purs (`sp_aot_index`, `sp_aot_length`, …) sans lookup
  de nom. Registre global `sp_aot_register`/`sp_aot_find`.
- Pont VM : `dispatch_object` (eval.c) consulte `sp_aot_find` avant
  l'interprétation ; `sp_run_source_aot` (embed.c) enregistre la table.
- CLI : `NINA-78 compile --aot[=hot|all] <src> -o <out>` (main.c) ;
  `NINA78_KEEP_GEN=1` conserve le `.gen.c`.
- Bench Levenshtein (200×45 paires, total=50200) : **NINA-78
  compile --aot=hot : 7–8 ms** vs --bytecode 78 ms, compile C 145 ms,
  CRuby 53 ms, Spinel (matz) 3 ms, Rust 0–2 ms. Acteurs (non AOT) :
  21 ms.
- Tests : `tests/run_golden_aot.sh` (8 goldens recompilés en --aot=all,
  sortie + exit identiques) ; `make test`, golden CLI/bytecode/natif,
  check-alloc : verts.
- LIM-068 : méthodes non eligibles (acteurs, blocs, hash/property,
  contrats) restent interprétées ; index String AOT -> octet entier (MVP).

## CP-80 — Inférence de types optionnelle + opcodes spécialisés (DISCOVERY §49, plans/INFER_CODING_PLAN.md)

- `resolve.c` : `--infer` (via `sp_resolve_set_infer`, vm.c) remplit
  `SpMethodInfo.slot_types` (SP_ST_INT/DBL/DEC/STR/OTHER) par union des
  affectations, 2 passes (même algorithme que aot.c).
- `codegen.c/h` : nouveaux opcodes `OP_ADD/SUB/MUL/LT/LE/GT/GE/EQ_I64`
  + `OP_ADD/SUB/MUL_F64`, émis quand les 2 opérandes sont des slots
  inférés de même type ; `sp_codegen_emit` gagne un param `infer`.
- `bcvm.c` : handlers I64/F64 — chemin rapide direct si les tags
  correspondent, **fallback sur bc_arith/bc_cmp générique sinon**
  (sémantique identique, SP_ERR_TYPE/DIV_ZERO préservés).
- CLI : `--infer` (main.c -> SpVmOptions.infer).
- Vérification : 8 goldens en `--bytecode --infer` = sortie identique ;
  `make test`, golden CLI/bytecode/natif/AOT, check-alloc : verts.
- **Constat honnête** : gain mesuré marginal — Levenshtein bytecode
  79 -> 78 ms ; boucle 100 % entière sum(10M) 473 -> 477 ms. Le coût du
  hot loop est le dispatch d'opcodes + LOAD/STORE, pas les tests de tag :
  l'inférence seule ne paie pas ; le vrai gain reste l'AOT (CP-79,
  7–8 ms). --infer reste utile comme infrastructure (slot_types réutilisé
  par de futurs backends) et ne change jamais le comportement.
- LIM-069 : --infer ne spécialise que les binaires sur slots inférés ;
  index/appels -> OTHER ; pas d'inférence inter-procédurale.

## CP-81 — Backend LLVM AOT depuis le bytecode (DISCOVERY §50, plans/LLVM_CODING_PLAN.md)

- `src/llvmaot.{h,c}` (build optionnel `make NINA78_LLVM=1`, LLVM 23 via
  homebrew) : traduit les méthodes éligibles du bytecode en IR LLVM —
  une fonction par méthode, signature pont AOT (SpAotFn), pile virtuelle
  %SpValue {i32,i64}, arith I64/F64 inline (CP-80), index Array inline
  (tag check + load direct), le reste via helpers runtime C
  (sp_rt_arith/cmp/send, sp_aot_*). Toute méthode avec opcode hors
  sous-ensemble -> fallback VM (absence de la table).
- CLI : `NINA-78 compile --llvm <src> -o <out>` = codegen(--infer) ->
  .ll -> `clang -O3 -mcpu=native` + libNINA-78.a ; `NINA78_KEEP_GEN=1`
  conserve .ll/.gen.c. Sans LLVM : erreur claire.
- Bench Levenshtein (total=50200 ✓) : **--llvm 150 ms** vs bytecode
  78 ms, AOT C 7 ms, Spinel 3 ms, Rust 0–2 ms. Constat honnête : LLVM
  gagne sur la vectorisation auto des réductions, mais ici la boucle DP
  dépend de `length`/`push` (appels runtime non inlinés) -> le LLVM reste
  sous le bytecode sur ce bench ; l'AOT C (CP-79) reste la voie perf.
- `make test`, golden CLI/bytecode/natif/AOT, check-alloc : verts
  (build par défaut sans LLVM inchangé).
- LIM-070 : sous-ensemble = constantes/locaux/arith/sauts/index Array/
  SEND builtins ; acteurs, blocs, hash/property, NEW -> fallback méthode.

## GFX-05 / PONG-04 — Backend macOS natif et Pong interactif

- `src/gfx_macos.m` : backend AppKit/Core Graphics unique derrière les sept
  opérations `NINA_GFX_*`, activé par `NINA78_GFX_MACOS=1` avec
  `BUILD=build-macos`. Le build par défaut reste headless. Session native
  unique, appels main-thread, file d’événements bornée, resize/Retina,
  horloge monotone et nettoyage ordonné.
- Présentation : le contexte non prémultiplié alpha-last était refusé par le
  runtime macOS (`CGBitmapContextCreate` -> NULL, ouverture `OOM`). Le backend
  utilise maintenant `kCGImageAlphaPremultipliedLast` avec conversion explicite
  des samples RGBA droits vers prémultipliés ; le buffer pixel est réutilisé.
- `examples/pong_native.nina` : mode interactif et mode `--bounded N`.
  Correction CP-75 dans `src/main.c` : les arguments après le script, y compris
  ceux commençant par `--`, sont transmis à `args()` au lieu d’être analysés
  comme options NINA. Régression ajoutée dans `tests/run_golden.sh`.
- `tests/native_gfx_macos.c` : harnais privé de cycle de vie, événements,
  resize, overflow, horloge/sleep et fermeture. Commandes vérifiées :
  `./build-macos/native_gfx_macos`,
  `./build-macos/NINA-78 examples/gfx_native.nina`,
  `./build-macos/NINA-78 examples/pong_native.nina --bounded 16`,
  `sh tests/run_graphics_macos.sh` et `sh tests/run_pong_macos.sh`.
- Résultats : harnais `OK`, smoke GFX huit `true`, Pong borné
  `10 / false / 1 / true / true`, les deux gates macOS automatisés `OK`.
  `make test`, les gates GFX/Pong hosted et les gates hosted du build natif
  restent verts.
- Limite explicite : les checks automatisés ne remplacent pas l’observation
  manuelle du rendu, des touches physiques, du resize et de la fermeture.
  Aucun claim Tab5, bare-metal ou target bytecode n’est ajouté.

## Stage 7 — Revue du Pong Tab5 en C pur ESP-IDF

- Source fournie : exemple `main.c` en C pur ESP-IDF/ESP-BSP, comparé aux
  sources officielles ESP-BSP au commit
  `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d` ; la page du composant reportait
  `1.3.4`. Aucune compilation, flash ou exécution de l’exemple n’a été faite.
- Corrections nécessaires : include explicite de `bsp/touch.h`, configuration
  DSI non nulle et validée, appel `esp_lcd_panel_disp_on_off`, vérification des
  erreurs backlight/touch/draw, configuration no-LVGL si nécessaire, et choix
  explicite entre géométrie logique 1280×720 et constantes BSP 720×1280.
- Tactile : le BSP peut sélectionner ILI9881C+GT911, ST7123 ou ST7121. Le
  retour booléen d’`esp_lcd_touch_get_coordinates` est correct pour « touch
  present », mais cette API est dépréciée ; le vrai défaut est l’ignorance du
  retour `esp_err_t` d’`esp_lcd_touch_read_data` et l’absence de conversion
  d’orientation/pression-relâchement.
- Jeu et ressources : pas de score, start/pause/quit ou mode borné complet ;
  collisions et scoring à tester, `vTaskDelay(16)` ne définit pas un pas fixe
  monotone à 60 Hz. Framebuffer RGB565 1280×720 = 1 843 200 octets, avec
  alignment/cache/DMA à valider.
- Documentation mise à jour : `NiNa_OS/docs/PONG_DISCOVERY.md`,
  `PONG_CONTRACTS.md`, `plans/NINAOS_STAGE7_CODING_PLAN.md`, le manifeste Tab5,
  `docs/pong.md` et les liens de statut. La route C pure ESP-IDF reste séparée
  du target freestanding NiNa_OS et de l’exécution de `pong_native.nina`.
- Gate 0 reste ouverte : révision physique, contrôleur/panneau, orientation,
  ABI, mémoire, cache/DMA, toolchain et workflow de flash restent à confirmer.

## Stage 7 — Implémentation du cœur C17 et référence Tab5 source-only

- `NiNa_OS/include/ninaos/pong.h` et `NiNa_OS/src/pong.c` : cœur Pong C17 sans
  allocation, transitions d’état/entrées, collisions directionnelles et balayées,
  scoring/reset déterministe, rendu RGB565/RGBA borné et helpers de pacing
  monotone. `pong_move_human_to` fournit le chemin de cible tactile.
- `NiNa_OS/tests/test_pong.c` et Makefile : tests d’initialisation, contrôles,
  collisions, scoring, formats/bornes de rendu, pacing et overflow. `make -C
  ./NiNa_OS test` passe pour les tests Pong et la suite NiNa_OS existante.
- `NiNa_OS/target/tab5/espidf_reference/` : référence ESP-IDF source-only avec
  headers bas niveau, configuration DSI explicite, panel-on/backlight, lecture
  tactile bornée et erreurs, rotation logique 1280×720 -> native 720×1280,
  input borné déterministe, pacing et cleanup ordonné.
- `docs/TARGET_PONG_MANIFEST.md` et `board/tab5/pong_acceptance.md` : état
  d’implémentation et checklist physique **NOT RUN**.
- Vérifications : tests hôte PASS, diagnostics Clang stricts PASS
  (`-Wconversion -Wshadow -Werror`), ASan/UBSan PASS pour les deux suites.
- Limite explicite : `idf.py` et le toolchain RISC-V ESP sont absents ; la
  référence n’a pas été compilée, flashée ou exécutée. Gate 0, la version ESP-IDF
  exacte, la configuration no-LVGL, cache/DMA et l’acceptation physique restent
  ouverts. Aucun target freestanding ou exécution NINA n’est claimé.

## Toolchain reconciliation — ESP-IDF v5.4.2

- La page officielle M5Stack recommande ESP-IDF `v5.4.2`; la référence
  `main/idf_component.yml` sélectionne maintenant `idf: "5.4.2"` avec BSP
  `1.3.4`. Ce choix satisfait la déclaration BSP `>=5.4`; la route `v5.5.7`
  du README séparé n’est pas sélectionnée pour cette référence.
- La sélection de version est documentée, mais l’installation, les flags ABI et
  la compilation ne sont pas validés : `idf.py` et le toolchain RISC-V restent
  absents, et le clone externe a été bloqué par la politique d’approbation.
- L image HEIC jointe n’a pas pu être inspectée : lecture binaire non supportée,
  conversion/OCR bloqués. L’identification physique du board reste donc ouverte.
- Les manifestes Gate 0, Stage 7 et la documentation de référence ont été mis à
  jour. Aucun build, flash ou acceptation matériel n’est claimé.

## NeXS31 — fenêtre SDL3 et Window Server typé (v0.1, 2026-12-29)

- Découverte et plan combinés archivés dans
  `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` (copie unique de
  `../discovery.md` v1.1 et `../coding_plan.md` v1) ; image marketing
  `assets/NeXS31.png` référencée en tête de `README.md`.
- Backend hôte SDL3 optionnel `src/gfx_sdl.c` (`NINA78_GFX_SDL=1`, build
  `build-sdl/`, `docs/sdl_contracts.md`) : toujours les sept opérations
  `NINA_GFX_*`, aucune nouvelle opération publique ; pilotes `dummy` et
  `cocoa` validés, `NINA_SDL_DUMP_PREFIX` pour dumper les frames PPM.
- `lib/nexs31.nina` v0.1 : `NXCanvas` (fill/frame/bevel/texte 5×7/icônes
  procédurales/clip stack), `NXDList` (display list typée, opcodes 1–4),
  `NXWindow`, `NXDesktop` (fenêtres, focus, drag, icônes, écho clavier,
  damage rect unique, `paint`). `examples/nexs31_desktop.nina` (320×240,
  interactif + `--bounded 14`), `tests/run_nexs31.sh`.
- Golden borné : 13 ticks, 8 frames, `input_error=false`, icône 0, focus 1,
  fenêtre Pong à 140,88 fermée, `typed=ok`, `quit=true`, `screen.close=true`.
- Limites : pas de transport, icônes procédurales, pas de RV32.

## NeXS31 — pipeline d'assets vectoriels (v0.2, 2026-12-29)

- `assets/svg/*.svg` (app, document, folder, logo, trash) compilés par
  `tools/svg2nxv.py` (Python 3 stdlib : rect/circle/ellipse/polygon/path
  M/L/H/V/C/S/Q/T/Z, groupes, transformations, couleurs/opacité) vers
  `assets/nxv/*.nxv` + `manifest.txt`.
- `lib/nexs31_assets.nina` : `NXBitmap` (RGBA88 `Bytes`), `NXAsset`
  (rastériseur scanline even-odd, échantillonnage centre pixel, points
  fixes 1/1024, sans flottants), `NXAssetCache` (manifest + cache paresseux
  via `read_file`).
- `NXDList` opcode 5 (`add_picture`), `NXCanvas#draw_bitmap` (copie opaque,
  blend source-over alpha partiel, RGB565), repli icônes procédurales si
  asset absent.
- Gate `run_nexs31.sh` : régénération `svg2nxv.py --batch` + diff contre
  `assets/nxv`, CRCs golden frames `0000=3165068560`, `0007=27881232`
  (230415 octets chacune, 8 frames). Coût démarrage rastérisation ≈ 0.1 s
  sur l'interpréteur AST hôte.

## NeXS31 — transport Mach et découpage client/serveur (v0.3, 2026-12-29)

- Adaptateur Mach hôte `src/mach.h`/`src/mach.c` (aucun malloc, pools
  statiques : 16 ports, 16 services, 64 messages, 32/port, 1024 octets) et
  8 builtins : `mach_port_allocate`, `mach_port_destroy`,
  `mach_port_deallocate`, `mach_port_bootstrap_register`,
  `mach_port_bootstrap_lookup`, `mach_msg_send`, `mach_msg_receive`,
  `mach_msg_pending` (noms ajoutés à la whitelist `src/resolve.c`).
- Codec filaire `lib/nexs31_wire.nina` : en-tête 8 octets (`NX`, u16 msg id,
  u32 seq), i32 little-endian, chaînes préfixées longueur ; messages
  hello/hello_ack/create_window/window_created/ack/error/move/set_visible/
  raise/close/focus/pointer/key/text/event_text/event_quit ; opcodes
  display-list 1–5.
- `lib/nexs31_client.nina` (`NXClient`, style libdraw), `lib/nexs31_apps.nina`
  (`NXApps` constructeurs de corps côté client), `NXDesktop` serveur sans
  fenêtres initiales : `attach_port`, `drain_messages`, handlers typés,
  compteurs rx/tx et `protocol_errors`, `window_op_count`.
- `examples/nexs31_desktop.nina` : création des fenêtres et entrées via
  messages Mach ; sortie 11 lignes et frames golden identiques à v0.2.
- `examples/nexs31_transport.nina` + `tests/run_nexs31_transport.sh` : sonde
  headless 43 lignes (hello/ack, fenêtre 5 opcodes, move/hide/show/focus/
  raise/close, ack(0), erreur 409, texte/quit, payload court invalide, msg
  inconnu 404, pending, refus destroy avec droit d'envoi, teardown, service
  absent, compteurs serveur 15 rx / 13 tx, client 13 tx / 13 rx). Test C
  `tests/unit/mach_test.c` (FIFO, files/pool, oversize, services, refs).
- Limites : transport en processus, un seul client, pas d'ack damage.

## NeXS31 — profil cible RV32 bare-metal (v0.4, 2026-12-29)

- `target/rv32/` : démarrage QEMU `virt` (`start.S`, `link.ld` RAM
  `0x80000000`, UART 16550 `0x10000000`, `sifive_test` `0x100000`,
  `uart.c`, `string.c`, `compat/string.h`), `rv32.h`, `rv32_ref.c`,
  `rv32_int64.c` (`__divdi3`/`__moddi3`), `rv32_nbc.c`, `rv32_main.c`,
  `host_io.c`.
- Noyaux assembleur RV32IMA écrits main : `rv32_fill_rect`,
  `rv32_blit_rgba` (échelle/clip/source-over, alpha dst préservé),
  `rv32_blit_rgb565`, `rv32_rgba_to_rgb565` ; parité bit-exacte avec la
  référence C (FNV-1a) via transcript hôte vs cible.
- `src/mach.c` recompilé tel quel pour `riscv32-freestanding-none` (via
  compat string.h) : bootstrap/send/receive du fixture `create_window`
  82 octets produit par NINA, destruction/refs.
- VM `.nbc` minimale (sous-ensemble entier haut niveau) exécutant
  `examples/rv32_sum.nina` (276 étapes, sortie 63) identique à l'hôte.
- Build `zig cc` + `qemu-system-riscv32` ; `tests/run_rv32.sh` /
  `make test-rv32` ; caches zig confinés dans `build-rv32/`.

## NeXS31 — noyau polygone, VM objets et ABI hard-float (v0.5, 2026-12-29)

- `rv32_raster_poly` (assembleur RV32IMA) : remplissage even-odd par
  scanline, échantillonnage centre pixel `yc2=2y+1`, intersections en
  points fixes 1/1024 avec division plancher Ruby, tri insertion,
  `ceil_div1024`, composite source-over `NXBitmap#put` (alpha partiel) ;
  6 cas de parité (`poly.logo/star/alpha/clip/flat/offscreen`), soit 19 cas
  noyaux au total ; hypothèse documentée |coords| ≤ 256.
- VM `.nbc` étendue : classes/méthodes/héritage/ivars, tableaux, chaînes,
  arithmétique entière (div/mod plancher Ruby), `NEW`, `INDEX/INDEX_SET`,
  `ARRAY_LIT`, `DUP2`, builtins `puts/print/to_s/ord/char_by_code/
  value_type`, `length/size/push/pop` ; limites (pile, frames, objets,
  tas 256 Kio) ; rejets contrats/blocs/acteurs/hash/floats/GFX.
- `examples/rv32_objects.nina` (`Counter`, `Label`) : 12 lignes, 213 étapes,
  identique à `NINA-78 run` ; `rv32_sum` 276 étapes.
- Gate RV32 : build et exécution aussi en `rv32imafc`/`ilp32f` (ABI
  single-float, `-cpu rv32`), transcript identique (41 lignes).

## NeXS31 — la sonde de transport complète tourne sur la VM RV32 (v0.6, 2026-12-29)

- VM RV32 : type `Bytes` (`Bytes.new`, length/size, index get/set),
  builtins `read_file` sur table de fichiers embarqués
  (`tools/files2blob.py` → `assets/nxv/manifest.txt` + 5 `.nxv`), `split`,
  `to_i`, et les 8 builtins Mach branchés sur `src/mach.c` (payloads
  `Bytes`) ; `BREAK/NEXT`, `value_type("bytes")` ; limites relevées
  (1024 noms, 64 classes, 512 méthodes, 40 locales/méthode, profondeur 32,
  256 objets, tableau 2048, tas 1 Mio, 20M pas), état VM statique, pile
  cible 256 Kio.
- `examples/nexs31_transport.nina` compilé en `.nbc` (~210 Ko : 18 classes,
  250 méthodes, 24 k mots) et embarqué : la VM RV32 exécute toute la sonde
  (rastérisation d'assets `.nxv` comprise) en 53773 pas et reproduit les
  43 lignes de l'hôte (fenêtre 5 opcodes, manipulations distantes, erreurs
  409/404, événements texte/quit, Mach teardown, compteurs 15 rx/13 tx et
  13 tx/13 rx).
- `tests/run_rv32.sh` : transcript hôte/cible 86 lignes identique sur
  `rv32ima/ilp32` et `rv32imafc/ilp32f` ; ELF test ≈ 243 Kio texte /
  ≈ 1.49 Mio BSS (tas 1 Mio + pile 256 Kio + buffers).
- Non-claims maintenus : QEMU `virt` seulement (pas de matériel S31, pas
  d'`esp-emu`, pas de HAL LCD/PPA/2D-DMA, pas de noyaux flottants, pas de
  transport inter-processus, pas de `gfx_*` dans la VM RV32 donc
  `nexs31_desktop.nina` pas encore exécutable sur cible).
- Notes de passation pour agents futurs : `docs/nexs31_agent_notes.md`.

## NeXS31 — GFX headless dans la VM RV32 et rendu desktop borné (v0.7, 2026-12-29)

- VM `.nbc` RV32 (`target/rv32/rv32_nbc.c`) : les 7 builtins GFX headless
  (`gfx_open` — une session en mémoire RGBA8888/RGB565 ; `gfx_present` —
  mêmes validations que `fn_gfx_present`, calcule le hachage FNV-1a de la
  frame logique RGB présentée et l'enregistre dans `rv32_gfx_frame_hashes[]`
  / `rv32_gfx_frame_count` ; `gfx_poll` — toujours `nil` ; `gfx_now_ns` /
  `gfx_sleep_ns` — horloge virtuelle monotone avancée par les sleeps ;
  `gfx_close` ; `gfx_error` — `nil`), plus `args()` alimenté par
  `rv32_nbc_set_args` (utilisé pour `--bounded 14`) et `exit(code)` → code
  `-27`. Limite de pas portée de 20M à 200M : le rendu desktop borné en
  utilise 56 165 638 (surtout `GFXSurface#fill_rect` pixel par pixel).
- `examples/nexs31_desktop.nina` compilé en `.nbc` (~217 Ko), embarqué par
  `tools/bin2blob.py` et exécuté sur la VM RV32 avec `--bounded 14` :
  résumé 11 lignes identique à l'hôte (`13, 8, false, 0, 1, 140, 88, false,
  ok, true, true`) et 8 frames présentées dont les hachages FNV-1a sont
  exactement ceux des frames logiques SDL de l'hôte (`f34ac82c 07530713
  51226575 a243b7bb 727ffcb4 e17e2d2c b2f548be 2352895c`).
- `tests/run_rv32.sh` : transcript hôte/cible 108 lignes identique sur
  `rv32ima/ilp32` et `rv32imafc/ilp32f` ; le `.nbc` desktop n'est pas lancé
  par `NINA-78 run` (pas de passage d'arguments, démo interactive sans
  `--bounded`) mais son résumé et ses 8 hachages sont comparés aux goldens,
  et si un build SDL est présent, les frames hôte sont dumpées en PPM avec
  `SDL_VIDEODRIVER=dummy` puis re-hachées en direct. ELF test ≈ 458 Kio texte
  / ≈ 1.49 Mio BSS.
- Correctif interpréteur trouvé au passage : `String#to_i`
  (`src/builtins.c`, `fn_str_to_i`) appelait `strtol(s->bytes, ...)` sur des
  `SpString` non terminées par NUL ; la lecture débordait sur l'arène et
  `to_i` dépendait du contenu résiduel (visible seulement en lançant le
  `.nbc` desktop avec le pilote cocoa : `canvas 32 32` donnait
  `32343334`). Le parseur borné par `s->len` (espaces initiaux, signe
  optionnel, chiffres, saturation `LONG_MAX`/`LONG_MIN`) remplace `strtol`.
- Docs : `docs/rv32_target.md` (v0.7), `docs/nexs31.md`, `README.md`,
  `docs/nexs31_agent_notes.md` mis à jour ; non-claims maintenus : GFX cible
  headless (pas de fenêtre/entrée native, horloge virtuelle), `gfx_present`
  hache le `Bytes` NINA sans passer par les noyaux assembleur, QEMU `virt`
  seulement, pas de matériel S31/`esp-emu`/HAL LCD/PPA/2D-DMA.

## NeXS31 — présent RGBA8888 cible via les noyaux assembleur (v0.8, 2026-12-29)

- VM `.nbc` RV32 (`target/rv32/rv32_nbc.c`) : `gfx_open` limite les sessions
  à 640×480 pixels et initialise une `Rv32Surface` de sortie sur le buffer
  statique `nbc_gfx_out` (aligné 4 octets, ~1.17 Mio de BSS) ; `gfx_present`
  n'accepte plus que les présentations pleine frame (géométrie de sortie =
  géométrie de session, pas de redimensionnement natif sur cible). Pour une
  session RGBA8888 (pitch serré `width*4`) il efface le fond avec
  `rv32_fill_rect`, charge la frame avec `rv32_blit_rgba` (source-over), puis
  hache les octets RGB de la surface de sortie ; les sessions RGB565 restent
  expansées/hachées directement (pas encore de noyau RGB565→source).
- `examples/rv32_gfx.nina` : cas de composition 4×4 (pixels transparents
  ignorés, alpha partiel mélangé en conservant l'alpha destination, copie
  opaque, fond translucide `(8,16,24,200)`) ; sortie 7 lignes identique à
  l'hôte `NINA-78 run`, 1213 pas VM, hachage `22c8a912` (vérifié aussi par un
  composite Python indépendant). Le build hôte de référence aliasant les
  noyaux vers `rv32_ref_*`, le diff de transcript hôte↔cible prouve parité
  des noyaux `fill`/`blit_rgba` sur ce cas et sur les 8 frames du desktop.
- `target/rv32/rv32_main.c` : section `nbc gfx` + helper `print_gfx_frames`
  partagé avec `desktop` (`gfx frames=1`, `gfx frame=0 hash=22c8a912`).
- `tests/run_rv32.sh` : compile/exécute/embarque `rv32_gfx` (comparaison de
  sortie avec `NINA-78 run`), transcript hôte/cible 119 lignes identique sur
  `rv32ima/ilp32` et `rv32imafc/ilp32f` ; les 8 hachages desktop restent
  inchangés. ELF test ≈ 462 Kio texte / ≈ 2.66 Mio BSS (tas VM 1 Mio +
  buffer de sortie GFX 1.17 Mio + pile 256 Kio + buffers).
- Non-claims maintenus : présentation pleine frame uniquement, RGBA8888 via
  noyaux (RGB565 haché directement), boucles de dessin NINA
  (`fill_rect`/`draw_bitmap`/rastérisation d'assets) toujours en bytecode
  (56.2M pas pour le desktop), pas de fenêtre/entrée native, QEMU `virt`
  seulement, pas de matériel S31/`esp-emu`/HAL LCD/PPA/2D-DMA.

## NeXS31 — opérations de surface natives fill/blit/poly (v0.9, 2026-12-29)

- Quatre builtins NINA sans récepteur (`surface_fill_rgba`,
  `surface_blit_rgba`, `surface_blit_rgb565`, `surface_raster_poly`)
  ajoutés à la table `src/builtins.c` et à la whitelist `src/resolve.c` ;
  les sept opérations `NINA_GFX_*` sont inchangées. Implémentation hôte
  dans `src/surface.h`/`src/surface.c` (aucune allocation, sémantique
  bit-exacte avec `target/rv32/rv32_ref.c` et les boucles NINA d'origine) ;
  sur la VM `.nbc` RV32 ils appellent directement les noyaux assembleur
  `rv32_fill_rect`, `rv32_blit_rgba`, `rv32_blit_rgb565`,
  `rv32_raster_poly` (`rv32_ref_*` via macros sur le build hôte de
  référence).
- Bibliothèques passées aux opérations natives : `GFXSurface#fill_rect`
  (RGBA8888 ; RGB565 garde sa boucle), `NXCanvas#draw_bitmap` (RGBA8888 et
  RGB565) et `NXAsset#raster_poly` (3..64 sommets, sinon repli boucle
  NINA). `raster_rect`, le texte NXCanvas et `fill_rect` RGB565 restent en
  NINA.
- Effet mesuré sur le rendu desktop borné (`--bounded 14`) : 56 165 638 →
  **6 271 869 pas VM** (~9× moins), résumé 11 lignes et 8 hachages de frames
  identiques (`f34ac82c … 2352895c`) ; `rv32_gfx` reste à 1213 pas et
  `22c8a912` ; transport inchangé (53 773 pas). Le gate `run_rv32.sh` passe
  en ~6 s (contre ~17–25 s). Transcript hôte/cible toujours 119 lignes sur
  `rv32ima/ilp32` et `rv32imafc/ilp32f`.
- Tests : nouveau `tests/unit/surface_test.c` (fill, blit RGBA alpha/clip/
  échelle, blit RGB565, polygone composite alpha, rejets géométrie) ajouté
  à `UTESTS` ; les CRCs golden `run_nexs31.sh` (dummy + cocoa), la sonde
  transport, `run_graphics*`, `run_pong.sh`, `make test` et `check-alloc`
  passent inchangés. `docs/grammar.md` §14 documente les quatre builtins,
  `docs/nexs31.md`, `docs/rv32_target.md`, `docs/nexs31_agent_notes.md`,
  `README.md` mis à jour en v0.9.
- Non-claims maintenus : pas encore de noyau RGB565→source pour `gfx_present`
  (sessions RGB565 hachées directement), `fill_rect` RGB565 et glyphes texte
  en NINA, polygone natif limité à 3..64 sommets et |coords| ≤ 256 sur
  cible, QEMU `virt` seulement, pas de matériel S31/`esp-emu`/HAL LCD/PPA/
  2D-DMA.

## NeXS31 — chemins RGB565 natifs : fill, copie et présent (v0.10, 2026-12-29)

- Deux nouveaux noyaux assembleur RV32IMA dans `target/rv32/rv32_kernels.S` :
  `rv32_fill_rgb565` (remplissage rectangulaire RGB565 clippé, stockage
  demi-mot little-endian) et `rv32_copy_rgb565` (copie clippée d'un rectangle
  RGB565 depuis une source pitchée vers une `Rv32Surface` RGB565), avec
  références C bit-exactes `rv32_ref_fill_rgb565`/`rv32_ref_copy_rgb565`
  (`rv32_ref.c`, macros `rv32.h`) et 4 nouveaux cas de parité dans le
  harnais : `fill565.inside`, `fill565.clip`, `copy565.inside`,
  `copy565.clip` (23 cas noyaux au total, tous `ok=1`).
- Builtin NINA `surface_fill_rgb565(bytes, stride, width, height, x, y, w,
  h, r, g, b, a)` (pixel `(r>>3)<<11 | (g>>2)<<5 | (b>>3)` little-endian,
  `a` ignoré) : hôte dans `src/surface.c` (`sp_surface_fill_rgb565`), VM
  cible dans `target/rv32/rv32_nbc.c` appelant `rv32_fill_rgb565` ; ajouté à
  la whitelist `src/resolve.c` et à la table `src/builtins.c`.
  `GFXSurface#fill_rect` (bpp 2) passe désormais par ce builtin (le bpp 4
  utilisait déjà `surface_fill_rgba`), la boucle NINA reste en repli.
- Présent RV32 format 1 (RGB565) : `gfx_open` initialise la `Rv32Surface` de
  sortie avec le bon bpp ; `gfx_present` efface le fond RGB565 avec
  `rv32_fill_rgb565`, charge la frame pleine avec `rv32_copy_rgb565`, puis
  hache la sortie RGB565 expansée en RGB comme le dump PPM hôte. Les deux
  formats passent donc par le buffer de sortie et les noyaux (le cas
  « RGB565 haché directement » disparaît).
- Exemples/tests : `examples/rv32_gfx565.nina` (frame 2×2 RGB565, 7 lignes,
  121 pas VM, hachage `1ef86d63` vérifié par expansion Python indépendante)
  et `examples/rv32_surface565.nina` (`GFXSurface.new(4,4,8,2,32)` +
  `fill_rect` bpp 2, 10 lignes, 433 pas VM) ; `tests/unit/surface_test.c`
  couvre `sp_surface_fill_rgb565` (octets, rejets stride/bornes). Section
  `nbc gfx565` + `gfx565 frames=1` dans `rv32_main.c`, blobs
  `gfx565_blob.c`/`surf565_blob.c` dans `tests/run_rv32.sh` : transcript
  hôte/cible 146 lignes sur `rv32ima/ilp32` et `rv32imafc/ilp32f` ; desktop
  inchangé (6 271 869 pas, 8 hachages identiques), transport 53 773 pas,
  `rv32_gfx` 1213 pas/`22c8a912` inchangés. ELF test ≈ 517 Kio texte /
  ≈ 2.67 Mio BSS.
- Docs : `docs/grammar.md` (cinq builtins de surface), `docs/nexs31.md`,
  `docs/rv32_target.md`, `docs/nexs31_agent_notes.md`, `README.md` en v0.10.
  Non-claims : texte NXCanvas et `NXAsset#raster_rect` encore en NINA, pas de
  HAL S31/`esp-emu`, QEMU `virt` seulement.

## NeXS31 — texte natif RGBA8888 via surface_text_rgba (v0.11, 2026-12-29)

- Nouveau builtin NINA `surface_text_rgba(bytes, stride, width, height,
  clip_x, clip_y, clip_w, clip_h, x, y, text, font_data, scale, r, g, b, a)`
  (17 arguments ; `NBC_ARG_MAX` porté à 18 dans `target/rv32/rv32_nbc.c`) :
  dessine les glyphes ASCII 5×7 encodés dans la chaîne `font_data` de 665
  octets (`GFXFont#data`, 95 glyphes `'0'..'O'` = masques 0..31), avance
  `6*scale`, blocs `scale×scale` clippés, octets `r,g,b,a` écrits tels quels
  sans mélange alpha. Hôte : `sp_surface_text_rgba` dans `src/surface.c`
  (boucle directe, aucune allocation) ; VM cible : `surface_text_builtin`
  appelle `rv32_fill_rect` par bloc de pixel de glyphe clippé (alias
  `rv32_ref_fill_rect` sur le build hôte de référence). Ajouté à la table
  `src/builtins.c` et à la whitelist `src/resolve.c`.
- `GFXFont#data` ajouté dans `lib/gfx.nina` ; `NXCanvas#text` utilise le
  builtin sur les surfaces RGBA8888 (`@surface.bytes_per_pixel == 4` et
  `@font.data.length == 665`), le texte RGB565 garde la boucle NINA.
- Effet : rendu desktop borné (`--bounded 14`) 6 271 869 → **624 987 pas VM**
  (~10× de moins, ~90× moins qu'en v0.8), résumé 11 lignes et 8 hachages de
  frames inchangés (`f34ac82c … 2352895c`) ; CRCs golden hôte inchangés
  (dummy + cocoa) ; `rv32_gfx` 1213 pas/`22c8a912`, `gfx565` 121 pas/
  `1ef86d63` inchangés ; `surf565` 434 pas (433 avant l'ajout de méthode) ;
  transport 53 773 pas inchangé ; gate `run_rv32.sh` ~4,5 s. Transcript
  hôte/cible toujours 146 lignes sur `rv32ima/ilp32` et `rv32imafc/ilp32f`.
  ELF test ≈ 521 Kio texte / ≈ 2.67 Mio BSS.
- Tests : `tests/unit/surface_test.c` couvre `sp_surface_text_rgba` (glyphe
  'A' bit row0/row1, scale 1 et 2, clip 1×1, font_data trop court rejeté).
  Docs : `docs/grammar.md` (six builtins de surface), `docs/nexs31.md`,
  `docs/rv32_target.md`, `docs/nexs31_agent_notes.md`, `README.md` en v0.11.
  Non-claims : texte RGB565 et `NXAsset#raster_rect` encore en NINA, pas de
  HAL S31/`esp-emu`, QEMU `virt` seulement.

## NeXS31 — texte RGB565 natif et rectangles opaques natifs (v0.12, 2026-12-29)

- Nouveau builtin NINA `surface_text_rgb565(bytes, stride, width, height,
  clip_x, clip_y, clip_w, clip_h, x, y, text, font_data, scale, r, g, b, a)`
  (17 arguments, `a` ignoré) : même rendu de glyphes 5×7 que
  `surface_text_rgba` dans une surface RGB565 little-endian (pixel
  `(r>>3)<<11 | (g>>2)<<5 | (b>>3)`). Hôte : `sp_surface_text_rgb565` dans
  `src/surface.c` (boucle directe, aucune allocation) ; VM cible :
  `surface_text_builtin` paramétré `rgb565` appelle `rv32_fill_rgb565` par
  bloc de pixel de glyphe clippé (`rv32_ref_fill_rgb565` sur le build hôte de
  référence). Ajouté à la table `src/builtins.c` et à la whitelist
  `src/resolve.c` ; `fn_surface_text_rgba`/`fn_surface_text_rgb565` partagent
  un helper C unique. `NXCanvas#text` utilise le builtin sur les surfaces bpp
  2 (`@font.data.length == 665`), la boucle NINA reste en repli.
- `NXAsset#raster_rect` : les rectangles opaques (`a >= 255`, cas de tous les
  `.nxv` livrés) sont clippés aux bornes du bitmap puis écrits par
  `surface_fill_rgba` (stride serré `@width * 4`) ; les rectangles
  semi-transparents (`0 < a < 255`) gardent la boucle source-over NINA
  (`bitmap.put`), donc pas de changement de sémantique.
- Effet mesuré : rendu desktop borné (`--bounded 14`) 624 987 → **335 760 pas
  VM** (6 271 869 en v0.9/v0.10, 56 165 638 en v0.7/v0.8), résumé 11 lignes
  et 8 hachages inchangés (`f34ac82c … 2352895c`) ; CRCs golden hôte
  inchangés (dummy + cocoa) ; `rv32_gfx` 1213 pas/`22c8a912`, `gfx565` 121
  pas/`1ef86d63` inchangés ; transport 53 774 pas (+1 depuis v0.11) ; gate
  `run_rv32.sh` ~4 s.
- Exemple/transcript : `examples/rv32_surface565.nina` étendu avec un
  `NXCanvas#text(0, 0, "A", 1, 255, 0, 0, 255)` sur sa surface 4×4 bpp 2
  (19 lignes, **860 pas VM**) ; le gate `run_rv32.sh` passe à **155 lignes**
  de transcript identiques hôte/cible sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f`. Le blob `rv32_surface565.nbc` embarque désormais les
  classes `nexs31` pour tester la vraie voie bibliothèque, d'où un ELF test
  ≈ 648 Kio texte / ≈ 2.67 Mio BSS.
- Tests : `tests/unit/surface_test.c` couvre `sp_surface_text_rgb565`
  (glyphe 'A' rows 0/1, échelle 1 et 2, octets little-endian `0x08/0xFC`,
  rejets stride et `font_data` trop court). Docs : `docs/grammar.md` (sept
  builtins de surface), `docs/nexs31.md`, `docs/rv32_target.md`,
  `docs/nexs31_agent_notes.md`, `README.md` en v0.12. Non-claims :
  `NXAsset#raster_rect` semi-transparent et repli texte toujours en NINA,
  pas de HAL S31/`esp-emu`, QEMU `virt` seulement.

## NeXS31 — serveur multi-clients et routage par expéditeur (v0.13, 2026-12-29)

- `NXClient#send_writer` ajoute désormais le port de réponse du client en
  entier optionnel en fin de chaque requête c→s (`lib/nexs31_wire.nina`
  documenté) ; les messages bruts `NXWireWriter` (fixture de 82 octets,
  tests d'erreur) restent valides et retombent sur le dernier port hello.
- `NXDesktop` gagne un registre de clients `@clients` (`[reply_port, name]`) et
  un propriétaire par fenêtre `@window_ports` : `client_count`,
  `client_port_at(i)`, `client_name_at(i)`, `window_owner(id)`. Chaque
  handler lit `sender_port(r)` après ses champs et répond via
  `send_to_port` / `send_ack_to` / `send_error_to` (les réponses `ack`,
  `window_created`, `error`, `event_text`, `event_quit` vont à l'expéditeur
  de la requête ; `hello_ack` va au `reply_port` du hello). Le hello enregistre
  ou remplace l'entrée du même port ; la fermeture d'un client ne
  désenregistre pas encore son entrée (pas de message disconnect).
- `examples/nexs31_transport.nina` étendu (43 → **69 lignes**) : deuxième
  `NXClient` concurrent, enregistrement, création de la fenêtre 20, `move`
  client2, `move` croisé par client1 (ack routé à client1, propriété
  inchangée), écho texte routé uniquement à client2, focus/close par client2,
  teardown avec deux droits d'envoi. Compteurs : serveur 22 rx / 20 tx,
  client1 14 tx / 14 rx, client2 6 tx / 6 rx. `tests/run_nexs31_transport.sh`
  mis à jour (69 lignes attendues).
- Effet RV32 : transcript hôte/cible **181 lignes** sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` ; transport 53 774 → **86 385 pas VM** ; desktop borné
  335 760 → **339 790 pas VM** (+4 030, 11 lignes de résumé et 8 hachages de
  frames inchangés) ; `surf565` 860 → 869 pas ; `rv32_gfx` 1213/`22c8a912`,
  `gfx565` 121/`1ef86d63`, golden CRCs hôte (dummy + cocoa) inchangés. ELF
  test ≈ 665 Kio texte / ≈ 2.67 Mio BSS.
- Docs : `docs/nexs31.md` (registre clients, protocole, compteurs, non-claims
  disconnect/damage ack restants), `docs/rv32_target.md` (transcript complet
  régénéré), `docs/nexs31_agent_notes.md`, `README.md`, `DEVLOG.md` en v0.13.
  Non-claims : pas de transport inter-processus, pas de nettoyage à la
  déconnexion, pas d'ack de damage, pas de HAL S31/`esp-emu`, QEMU `virt`
  seulement.

## NeXS31 — déconnexion client et nettoyage des fenêtres (v0.14, 2026-12-29)

- Nouveau message filaire id 17 `disconnect` (corps vide + trailer de port
  expéditeur optionnel, sans réponse) : `NXMsg#disconnect`,
  `NXClient#disconnect` (fire-and-forget, met `@connected` à `false`) et
  envoi automatique par `NXClient#close` si le client ne s'est pas déjà
  déconnecté. Le trailer reste compatible avec les messages bruts
  `NXWireWriter` (fixture 82 octets inchangée).
- `NXDesktop#handle_disconnect_message` lit `sender_port(r)` et appelle
  `remove_client` : retire l'entrée `@clients` (tableau reconstruit, pas de
  suppression en place), masque les fenêtres visibles du client en marquant
  leur damage, passe leur emplacement `@window_ports` à `-1`, annule
  `@drag_id`, recalcule le focus via `top_visible_id` si la fenêtre focalisée
  a été masquée, et remet `@client_port`/`@client_name` sur le dernier client
  restant (ou `-1`/`""`). `dispatch_message` route l'id 17.
- `examples/nexs31_transport.nina` étendu (69 → **79 lignes**) : création
  d'une fenêtre visible 21 par client2, `client2.disconnect()` explicite
  (client_count 1, fallback sur client1, fenêtre 21 masquée, owner -1,
  connected false), puis `client.close` automatique dont le message en file
  est drainé avant `mach_port_destroy` (client_count 0, owner -1, destroy
  true). Compteurs : serveur 25 rx / 21 tx, client1 15 tx / 14 rx, client2
  8 tx / 7 rx. `tests/run_nexs31_transport.sh` mis à jour (79 lignes).
- Effet RV32 : transcript hôte/cible **191 lignes** sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` ; transport 86 385 → **96 727 pas VM** ; desktop borné
  339 790 → **340 545 pas VM** (+755, résumé 11 lignes et 8 hachages de
  frames inchangés) ; `surf565` 869 → 872 pas ; `rv32_gfx` 1213/`22c8a912`,
  `gfx565` 121/`1ef86d63`, golden CRCs hôte (dummy + cocoa) inchangés. ELF
  test ≈ 678 Kio texte / ≈ 2.67 Mio BSS.
- Docs : `lib/nexs31_wire.nina` (id 17), `docs/nexs31.md` (déconnexion,
  compteurs, non-claims : un crash sans disconnect laisse l'entrée jusqu'au
  teardown), `docs/rv32_target.md` (transcript régénéré), 
  `docs/nexs31_agent_notes.md`, `README.md`, `DEVLOG.md` en v0.14.
  Non-claims : pas de transport inter-processus, pas d'ack de damage, pas de
  HAL S31/`esp-emu`, QEMU `virt` seulement.

## NeXS31 — redimensionnement et défilement vertical des fenêtres (v0.15, 2026-12-29)

- Nouveaux messages filaires c→s : id 18 `resize_window` (int id, int w, int h)
  et id 19 `scroll_window` (int id, int dy) ; `NXMsg#resize_window`/
  `#scroll_window`, méthodes `NXClient#resize_window(id,w,h)` et
  `#scroll_window(id,dy)`. Le trailer de port expéditeur v0.13 s'applique.
- `NXWindow` : `@scroll_y = 0`, `set_size(nw, nh)` refuse sous 60×56,
  `scroll_y`/`scroll_by(dy)` (défilement vertical cumulé, borné à 0).
  `NXDesktop` expose `window_w(id)`, `window_h(id)`, `window_scroll_y(id)` ;
  `handle_resize_window` vérifie la géométrie (trop petit → `protocol_errors`
  + `error` 422), marque l'ancien et le nouveau rectangle dirty puis ack ;
  `handle_scroll_window` marque la fenêtre dirty, applique le delta puis ack ;
  `dispatch_message` route les ids 18/19. `paint_window` dessine le corps à
  `y + 18 - scroll_y` dans le clip du corps, le chrome garde sa mise en page.
- `examples/nexs31_transport.nina` étendu (79 → **88 lignes**) : resize valide
  90×70 (w/h/getter/ack 4), deux scrolls (+8 puis -20 → 0, ack 6), resize
  invalide 20×20 → `error_count` 1, code 422, `protocol_errors` 4, puis
  déconnexion. Compteurs : serveur 29 rx / 25 tx, client1 15 tx / 14 rx,
  client2 12 tx / 11 rx. `tests/run_nexs31_transport.sh` mis à jour et lancé
  aussi sur `examples/nexs31_window_ops.nina` (30 lignes) : peinture réelle
  d'une GFXSurface 160×120, vérifie le rouge/vert/background avant et après
  scroll +8 (ligne rouge clippée en y=29, fond corps 212 en y=33, vert en
  y=45), le clamp à 0 (rouge restauré en y=33) et la croissance du corps
  après resize 100×80 (y=80 devient fond corps 212).
- Effet RV32 : transcript hôte/cible **200 lignes** sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` ; transport 96 727 → **108 693 pas VM** ; desktop borné
  340 545 → **340 971 pas VM** (+426, résumé et 8 hachages de frames
  inchangés) ; `surf565` 872 → 882 pas ; `rv32_gfx` 1213/`22c8a912`,
  `gfx565` 121/`1ef86d63`, golden CRCs hôte (dummy + cocoa) inchangés. ELF
  test ≈ 697 Kio texte / ≈ 2.67 Mio BSS.
- Docs : `lib/nexs31_wire.nina` (ids 18/19), `docs/nexs31.md`,
  `docs/rv32_target.md` (transcript régénéré), `docs/nexs31_agent_notes.md`,
  `README.md`, `DEVLOG.md` en v0.15. Non-claims : pas de transport
  inter-processus, pas d'ack de damage, pas de HAL S31/`esp-emu`, QEMU `virt`
  seulement.

## NeXS31 — abonnement damage et acquittement des notifications (v0.16, 2026-12-29)

- Nouveaux messages filaires : id 23 `subscribe_damage` c→s (corps vide +
  trailer expéditeur, sans réponse), id 40 `event_damage` s→c (int x, y, w, h ;
  seq d'en-tête = identifiant de damage), id 41 `damage_ack` c→s (int
  damage_id + trailer, sans réponse). `NXMsg#subscribe_damage`/
  `#event_damage`/`#damage_ack`, `NXClient#subscribe_damage`/
  `#ack_damage`, getters `damages`/`damage_count`, réception dans
  `dispatch_reply` (`[seq, x, y, w, h]` + `events`).
- `NXDesktop` : les entrées `@clients` deviennent `[port, name, subscribed]`
  (`register_client` initialise 0, `handle_subscribe_damage` passe à 1) ;
  nouveaux compteurs/getters `damage_subscriber_count`, `damage_sent_count`,
  `pending_damage_count` et file `@damage_pending` (`[port, damage_id]`). À la
  fin de `paint`, avant de remettre les drapeaux dirty à zéro, le serveur
  capture le rectangle peint (`@dirty_full` → écran entier, sinon le rectangle
  de damage courant), incrémente `@damage_seq`, envoie id 40 à chaque client
  abonné via `send_to_port` (succès → `@damage_sent += 1` et ajout à
  `@damage_pending`). `handle_damage_ack` retire l'entrée `[sender, id]`
  correspondante ; `remove_client` purge aussi les pending du port déconnecté.
  Les clients non abonnés ne reçoivent rien. C'est un acquittement de
  protocole : le serveur peint toujours lui-même, pas de backing store par
  fenêtre ni de redraw client.
- `examples/nexs31_transport.nina` étendu (88 → **109 lignes**) : surface
  GFXSurface 320×240, `client2.subscribe_damage()`, premier `paint()` →
  damage id 1 (rect 0,0,320,240) reçu par client2 seul (client 0),
  `damage_sent_count` 1, pending 1, `ack_damage(1)` → pending 0 ; scroll de la
  fenêtre 21 de 4 → `paint()` → damage id 2 (rect 30,40,90,70), pending 1
  laissé en attente, puis `disconnect()` de client2 → pending 0. Compteurs
  finaux : serveur 32 rx / 28 tx, client1 15 tx / 14 rx, client2 15 tx / 14 rx
  (les deux à 15/14). `tests/run_nexs31_transport.sh` attend 109 lignes.
- RV32 : NXDesktop passe à 34 ivars > `NBC_IVAR_MAX` 32 → `STORE_IVAR`
  renvoyait -22 ; `NBC_IVAR_MAX` porté à **40** (`target/rv32/rv32_nbc.c`).
  Transcript hôte/cible **221 lignes** sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` ; transport 108 693 → **156 043 pas VM** (deux peintures
  320×240) ; desktop borné 340 971 → **342 047 pas VM** (+1 076, résumé et 8
  hachages de frames inchangés) ; `surf565` 882 → 890 pas ; `rv32_gfx`
  1213/`22c8a912`, `gfx565` 121/`1ef86d63`, golden CRCs hôte (dummy + cocoa)
  inchangés. ELF test ≈ 724 Kio texte / ≈ 2.75 Mio BSS.
- Docs : `lib/nexs31_wire.nina` (ids 23/40/41), `docs/nexs31.md`,
  `docs/rv32_target.md` (transcript régénéré, 40 ivars), 
  `docs/nexs31_agent_notes.md`, `README.md`, `DEVLOG.md` en v0.16.
  Non-claims : damage ack protocolaire seulement (pas de backing store
  client), pas de transport inter-processus, pas de HAL S31/`esp-emu`,
  QEMU `virt` seulement.

## NeXS31 — adaptateur Mach inter-processus POSIX par mémoire partagée (v0.17, 2026-12-29)

- `src/mach.c` conserve son backend par défaut en table statique intra-processus
  (16 ports, 16 services, 64 messages, 32/port) mais gagne, sur hôte POSIX
  uniquement (`!SP_MACH_FREESTANDING`), un backend fichier : si
  `NINA78_MACH_SHM` pointe un chemin, la première utilisation ouvre/crée le
  fichier, prend `flock(LOCK_EX)`, vérifie ou allonge sa taille à
  `sizeof(SpMachShared)`, mappe `MAP_SHARED` et initialise un en-tête magique
  `NXM1` sur espace nul ; les opérations sont sérialisées par un spinlock
  atomique (`__atomic_exchange_n`/`__atomic_store_n`) dans la zone partagée.
  Les 8 builtins (`mach_port_*`, `mach_msg_*`) ne changent pas d'ABI ; le
  fichier n'est pas supprimé par l'adaptateur (les scripts/tests unlink un
  chemin neuf). Aucun `malloc` (`make check-alloc` reste vert).
- Les builds RV32 et la référence hôte `rv32_host_ref` compilent désormais
  `src/mach.c` avec `-DSP_MACH_FREESTANDING` (flags ajoutés dans
  `tests/run_rv32.sh`) pour garder le backend statique ; le transcript RV32
  reste **221 lignes** et les pas inchangés (transport 156 043, desktop
  **342 047**, surf565 890, `rv32_gfx` 1213/`22c8a912`, `gfx565`
  121/`1ef86d63`, 8 hachages de frames inchangés). ELF ≈ 724 Kio texte /
  ≈ 2.75 Mio BSS.
- Nouveau test unitaire `tests/unit/mach_ipc_test.c` (ajouté à `UTESTS`) :
  le parent initialise le fichier partagé, enregistre le service, puis
  `fork`+`execv` un enfant frais qui s'attache au même chemin via
  `NINA78_MACH_SHM`, cherche `"ipc.test"`, envoie `"ping"` sur le port 0 et
  attend `"pong"` sur le port réponse 1 ; le parent reçoit, répond et vérifie
  le code de sortie. Nouveau démo deux processus NINA
  `examples/nexs31_mach_ipc.nina` (rôles `server`/`client` via `args()` :
  serveur alloue ports 0/1, enregistre `nexs31.ipc`, échange 4 octets
  `112,105,110,103` / `112,111,110,103` ; client cherche le service, envoie
  et reçoit) ; `tests/run_nexs31_transport.sh` le lance en arrière-plan
  (`NINA78_MACH_SHM`, sleep 0.5) et compare les deux sorties, ainsi que
  `mach_ipc_test` si présent. Message du gate :
  `OK (109 probe lines, window ops, cross-process ipc, host Mach adapter)`.
- Docs : `docs/nexs31.md` (backend POSIX, hôte seulement, non-claims :
  pas AF_UNIX/SCM_RIGHTS, pas de cross-process RV32), `docs/rv32_target.md`
  (titre v0.17, `-DSP_MACH_FREESTANDING`, nombres inchangés),
  `docs/nexs31_agent_notes.md`, `README.md`, `DEVLOG.md` en v0.17.

## NeXS31 — remplissage rectangulaire RGBA avec mélange source-over natif (v0.18, 2026-12-29)

- Nouveau noyau assembleur RV32IMA `rv32_fill_rect_blend` dans
  `target/rv32/rv32_kernels.S` : même clipping que `rv32_fill_rect`, puis
  composite `NXBitmap#put` par pixel (formule de `.Lpoly_put_pixel` :
  `a == 0` no-op ; `a == 255` ou `da == 0` écrit le mot rgba ; alpha partiel
  calcule `out_a = (a*255 + da*(255-a))/255`, mélange RGB avec dénominateur
  `out_a*255`, écrit `out_a`). Référence C `rv32_ref_fill_rect_blend`
  (`rv32_ref.c`, macro `rv32.h`) ; 4 nouveaux cas de parité
  `fillblend.inside`, `fillblend.clip`, `fillblend.opaque`,
  `fillblend.zero` (27 cas noyaux au total, tous `ok=1`, transcript hôte/cible
  bit-identique).
- Nouveau builtin NINA `surface_rect_rgba(bytes, stride, width, height, x, y,
  w, h, r, g, b, a)` (12 args, clippé aux bornes de la surface) : hôte
  `sp_surface_rect_rgba` dans `src/surface.c` (réutilise `surface_put_pixel`),
  VM cible `surface_rect_builtin` dans `target/rv32/rv32_nbc.c` appelant
  `rv32_fill_rect_blend` ; ajouté à la table `src/builtins.c` et à la
  whitelist `src/resolve.c`. `tests/unit/surface_test.c` ajoute
  `test_rect_rgba` (opaque, alpha partiel sur opaque, sur alpha 0, alpha 0
  no-op, stride invalide).
- `lib/nexs31_assets.nina` : `NXAsset#raster_rect` clip d'abord, puis
  `surface_fill_rgba` si `a >= 255` ou `surface_rect_rgba` si `0 < a < 255`
  (a <= 0 no-op) ; la boucle pixel NINA `bitmap.put` disparaît. Le seul
  chemin pixel NINA restant est le repli défensif `NXCanvas#text` (font data
  ≠ 665 octets) et `GFXFont#draw` (`GFXSurface#text`/`GFX#text`).
- Effet RV32 : transcript **225 lignes** sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` (+4 cas noyaux) ; transport 156 043 → **156 223 pas** ;
  desktop borné 342 047 → **342 269 pas** (+222, 11 lignes de résumé et 8
  hachages de frames inchangés : `f34ac82c … 2352895c`) ; `surf565` 890 pas
  inchangé ; `rv32_gfx` 1213/`22c8a912`, `gfx565` 121/`1ef86d63`, golden
  CRCs hôte (dummy + cocoa) inchangés. ELF test ≈ 725 Kio texte / ≈ 2.75 Mio
  BSS.
- Docs : `docs/grammar.md` (huit builtins de surface), `docs/nexs31.md`,
  `docs/rv32_target.md` (transcript régénéré, 27 cas de parité),
  `docs/nexs31_agent_notes.md`, `README.md`, `DEVLOG.md` en v0.18.
  Non-claims : pas de transport inter-processus sur RV32, pas de HAL
  S31/`esp-emu`, QEMU `virt` seulement.

## NeXS31 — rendu natif des cellules de GFXFont#draw (v0.19, 2026-12-29)

- Nouveaux builtins NINA `surface_text_cells_rgba` et
  `surface_text_cells_rgb565` (14 args : bytes, stride, width, height, x, y,
  text, font_data, cell_width, cell_height, r, g, b, a) : rendu brut des
  cellules `cell_width×cell_height` de `GFXFont#draw` pour une ligne ASCII
  (pixel allumé en `(x + i*cell_width + col*cell_width/5,
  y + row*cell_height/7)` pour chaque bit 5×7 de `font_data`, glyphes
  `(code-32)*7`, caractères non imprimables ignorés, clippé aux bornes de la
  surface, `a` ignoré en RGB565). Hôte : `sp_surface_text_cells_rgba` /
  `sp_surface_text_cells_rgb565` dans `src/surface.c` (aucune allocation) ;
  VM cible : `surface_text_cells_builtin` dans `target/rv32/rv32_nbc.c` qui
  appelle `rv32_fill_rect` / `rv32_fill_rgb565` 1×1 par pixel allumé ;
  ajoutés à `src/builtins.c` (tables 14 args) et `src/resolve.c`.
  `tests/unit/surface_test.c` ajoute `test_text_cells` (glyphe 'A' en
  RGBA8888 et RGB565, stride invalide, font_data de 664 octets rejeté).
- `lib/gfx.nina` : `GFXFont#draw` utilise les builtins natifs pour son chemin
  rapide ligne simple (pas de LF/CR, `x + longueur*cell_width <= width`,
  `y + cell_height <= height`, font 665 octets, bpp 2/4) et par caractère
  dans la boucle de retour à la ligne / défilement ; le repli sur la boucle
  NINA `glyph` reste pour les autres cas.
- Effet RV32 : `examples/rv32_surface565.nina` étendu avec `GFXFont#draw("A")`
  sur surfaces RGB565 et RGBA8888 12×8 (29 lignes, 890 → **1987 pas**) ;
  transcript **235 lignes** sur `rv32ima/ilp32` et `rv32imafc/ilp32f` ;
  transport 156 223 pas, desktop borné 342 269 pas et 8 hachages de frames
  inchangés (`f34ac82c … 2352895c`), `rv32_gfx` 1213/`22c8a912`, `gfx565`
  121/`1ef86d63`, `surf565` 1987 ; golden CRCs hôte inchangés (dummy +
  cocoa). ELF test ≈ 738 Kio texte / ≈ 2.75 Mio BSS.
- Docs : `docs/grammar.md` (dix builtins de surface), `docs/nexs31.md`,
  `docs/rv32_target.md` (transcript régénéré), `docs/nexs31_agent_notes.md`,
  `README.md`, `DEVLOG.md` en v0.19. Non-claims inchangés : pas de HAL
  ESP32-S31/`esp-emu`, QEMU `virt` seulement, pas de transport
  inter-processus RV32.

## NeXS31 — backing store par fenêtre et titre inactif corrigé (v0.20, 2026-12-29)

- **Backing store par fenêtre** : `NXWindow` possède désormais un `NXBitmap`
  RGBA8888 en coordonnées locales (`@backing`, `@backing_active`,
  `@backing_dirty` ; `backing`, `set_backing`, `mark_backing_clean`,
  `invalidate_backing`). `NXBitmap` expose une vue compatible surface
  (`stride`, `bytes_per_pixel`, `fill_rect` via `surface_fill_rgba`) pour que
  `NXCanvas.new(backing)` fonctionne sans changement. `paint_window` rend le
  chrome + le corps dans le backing uniquement s'il est absent, redimensionné,
  scrollé ou si l'état actif change (`render_window_backing`), puis le
  composite avec `NXCanvas#draw_bitmap` à la position de la fenêtre, clippé
  par le rectangle sale du bureau. Déplacement, raise et repaint sale
  réutilisent le backing ; `scroll_window` et `resize_window` l'invalident.
  Nouveaux compteurs `backing_build_count` / `backing_blit_count` (NXDesktop
  passe à 36 ivars, toujours ≤ 40 sur la VM RV32).
- **Bug corrigé** : `if active` en NINA teste la véracité Ruby, où `0` est
  vrai ; les fenêtres inactives étaient donc dessinées avec le titre actif
  (222) depuis v0.3. v0.20 compare `active == 1` : titre inactif gris 176,
  texte 70. Les 8 hachages de frames bureau et les deux `cksum` PPM hôte
  changent en conséquence (nouveaux : `88a53cec 6c10f253 c8621c49 96a78c13
  70d2b22c 2f3c91ec 99070e42 6023f32a` ; PPM `437008832` / `521754660`).
- **Sonde hôte** : `examples/nexs31_backing.nina` (38 lignes) vérifie les
  compteurs build/blit (1/1 initial, 1/2 repaint sale, 1/3 déplacement,
  2/4 scroll, 3/5 resize, 4/7 seconde fenêtre, 6/9 changement de focus),
  les pixels composites (rouge, fond bureau restauré, fond corps 212) et les
  couleurs de titre actif/inactif (222/176). Ajoutée à
  `tests/run_nexs31_transport.sh` (sortie `OK (109 probe lines, window ops,
  backing store, cross-process ipc, host Mach adapter)`).
- **Effet RV32** : transcript **235 lignes** inchangé sur `rv32ima/ilp32` et
  `rv32imafc/ilp32f` ; transport 156 223 → **155 047 pas** ; desktop borné
  342 269 → **295 341 pas** (-46 928) avec les 8 nouveaux hachages
  identiques hôte/cible ; `surf565` 1987 → **2000 pas** ; `rv32_gfx`
  1213/`22c8a912`, `gfx565` 121/`1ef86d63` inchangés ; golden CRCs hôte
  (dummy + cocoa) mis à jour dans `tests/run_nexs31.sh` ; ELF test ≈ 751 Kio
  texte / ≈ 2.75 Mio BSS.
- Docs : `docs/nexs31.md`, `docs/rv32_target.md` (transcript régénéré,
  nouveaux hachages/étapes), `docs/nexs31_agent_notes.md`, `README.md`,
  `DEVLOG.md` en v0.20. Non-claims inchangés : pas de redraw côté client,
  pas de transport inter-processus RV32, pas de HAL ESP32-S31/`esp-emu`,
  QEMU `virt` seulement.

## Stück — première discovery : Regal + WordPress + Base44 autour des snippets NINA-78 (branche `Stück`, 2026-12-30)

- **Branche** : `Stück` créée depuis `NeXS31` (`002f3bd`). Aucun changement de
  code, de comportement NeXS31/RV32 ni de gates ; seul le document de discovery
  est ajouté (`STUCK_DISCOVERY.md`, v0.1, 2026-12-30).
- **Hypothèse de travail** : un « Stück » est un morceau de code NINA-78
  versionné dans le dépôt NINA-78 (source + manifest + tests + démo CI),
  servi en lecture seule par Regal (JSON/HTML générés au build, GET seulement,
  sans parseur JSON dans NINA), présenté/éditorialisé par WordPress (CPT,
  bloc dynamique/shortcode, cache transitoire + fallback, purge REST) et
  entouré par Base44 (auth, entités soumissions/favoris/collections, RLS,
  fonctions Deno, admin). Base44 n'exécute jamais de code utilisateur ;
  Regal n'exécute que des snippets validés par CI.
- **Contraintes relevées** : Regal = un acteur par connexion, Keep-alive 100,
  un `tcp_read(65536)` par requête, pas de TLS applicatif (reverse proxy),
  routage exact (pas de path params), pas de Hash/JSON/`require`, scheduler
  coopératif mono-thread ; Base44 = hébergement SPA seulement (pas de SSR),
  GitHub 2-way/export sur plan Builder+, fonctions 5 min / 128 Mo / 10 000
  requêtes sortantes / chaîne 7, intégrations custom OpenAPI ≤ 30 endpoints ;
  WordPress = plugin custom nécessaire (auto-hébergé ou Business+ sur WP.com),
  Application Passwords + REST + HTTP API.
- **Décisions demandées** : définition exacte du produit (curated + proposals
  vs exécution live), WP auto-hébergé vs WP.com, qui porte l'UX connectée
  (Pattern A WordPress-centré recommandé vs Pattern B Base44-centré), plan et
  budget Base44, domaine ASCII `stueck` vs umlaut, source de vérité du
  manifest, auth/SSO, conformité RGPD/licence des snippets.
- **Prochaine étape proposée** : spike Phase 0 (WP local + plugin minimal +
  Regal `StuckApp` + projet Base44 dev avec 2 entités/RLS/1 fonction) avant
  tout plan de codage.

## Stück — discovery v0.2 : WP replacement sur Regal + snippets façon WPCode + chat façon Base44 (branche `Stück`, 2026-12-30)

- **Clarification de définition** : Stück n'est pas une intégration de
  WordPress et Base44 ; c'est un **remplacement de WordPress construit sur
  Regal/NINA-78**, composant trois piliers : **Stück Core** (pages/templates/
  routing/assets/admin/auth/prévisualisation-publication/SEO, sans PHP ni
  plugins WP), **Stück Snippets** (interaction façon WPCode : types `html`/
  `css`/`js`/`nina`, placements head/body_start/body_end/content_before/
  content_after/shortcode, conditions déclaratives, priorité, toggle actif,
  révisions complètes, import/export, safe mode, validation, journal
  d'erreurs) et **Stück Studio** (chat façon Base44 pour construire la partie
  front : pages/templates/sections/snippets HTML/CSS/JS, diff/apply/preview/
  publish/rollback). WordPress/WPCode et Base44 sont des **modèles de
  référence**, pas des services intégrés ; NINA-78 reste la base des snippets.
- **Architecture découverte** : `StueckApp < RegalApp` pour le site public +
  admin/API ; arborescence `site/` canonique en fichiers (pages, templates,
  snippets, revisions, assets, snapshots, config) ; worker séparé
  (`stueck-worker`) pour les jobs Studio/LLM et la validation de snippets
  (évite de bloquer le serveur Regal mono-thread et permet du polling sans
  SSE/WebSocket) ; reverse proxy TLS ; `NINA78_TLS=1` optionnel plus tard.
- **Lacunes NINA-78/Regal identifiées** : parseur de requête Regal (un seul
  `tcp_read(65536)`, pas de Content-Length/chunked/multipart, header tronqué
  au premier `:`, pas de cookies/URL decode), pas de JSON parse/serialize, pas
  de sessions/auth/CSRF prêts, pas de client HTTP/SSE LLM, `require(path)`
  dynamique sans déchargement de classes (rechargement snippet `nina` =
  précompilation au boot ou restart-on-publish à tester en Phase 0), pas de
  sandbox pour snippets non fiables, pas de cache/ETag/publish atomique.
  Incréments proposés G1–G12 (builtins `json_*`, parseur HTTP, cookies/
  sessions, etc. selon les règles du dépôt).
- **Sécurité** : niveaux de confiance (snippets `nina` admin = privilégiés
  comme le PHP de WPCode ; sorties chat = brouillon validé/prévisualisé/
  publié par un admin, génération `nina` désactivée par défaut ; visiteurs =
  lecture seule), garde-fous path traversal/XSS/CSRF/prompt injection/quotas
  LLM/safe mode.
- **Questions ouvertes** : kinds de snippets au MVP (`html`/`css`/`js` seuls
  ou `nina` dès le MVP), confiance/exécution `nina`, provider LLM et worker
  NINA-78 (W1) vs sidecar (W2), périmètre chat front-only, contenu (pages vs
  blog/menus/uploads), stockage fichiers vs Property/Graph, auth mono-admin
  vs multi-utilisateurs, priorité du spike Phase 0 (parseur/JSON, reload
  `nina`, pipeline mock Studio).
- **Non-claims** : aucun code Stück, UI admin, worker, dépendance WordPress/
  Base44, builtin JSON/HTTP ou appel LLM ajouté ; NeXS31/RV32 inchangés.

## Stück — discovery dédiée aux lacunes NINA-78/Regal (branche `Stück`, 2026-12-30)

- **Nouveau document** : `STUCK_GAPS_DISCOVERY.md` (v0.1), découverte dédiée
  sur les lacunes listées dans `STUCK_DISCOVERY.md` §7 ; `STUCK_DISCOVERY.md`
  passe en v0.3 (lien + corrections de capacités), README mis à jour.
- **Corrections de capacités vérifiées dans le code** : NINA-78 a déjà `Hash`
  (CP-49, `docs/grammar.md` §9bis, `src/hash.c`) et `require` au top-level +
  builtin runtime `require(path)` (CP-74, `src/eval.c`/`src/codegen.c` ; la
  clause `require` de prologue de méthode reste refusée) ; TLS optionnel
  `NINA78_TLS=1` avec vérification certificat/hostname TLS 1.2+ (CP-82) ;
  crypto (PBKDF2 600k, CSPRNG hex, `token_compare`), I/O fichier binaire,
  Property/Graph existent. Les anciennes mentions « no Hash / no require »
  de `docs/regal_spec.md`/grammaire sont du drift pré-CP-49/CP-74.
- **Constat structurel majeur** : Regal spawne un acteur par connexion TCP
  (VM/arène/ivars par connexion, pas d'état partagé) ; pas d'exceptions/
  try-catch ; un crash d'acteur ou dépassement de `SP_ACTOR_STEP_BUDGET`
  (100 000 pas/message) se propage via `actor_drain()` et peut tuer la boucle
  `RegalServer#serve`. Sessions/jobs/cache doivent vivre en fichiers/worker
  externe ; les snippets `nina` exigent boot-load + restart-on-publish ou un
  runner séparé (ou MVP front-end seulement).
- **Analyse par lacune** : G1 parseur HTTP Regal (un `tcp_read(65536)`,
  header tronqué au `:`, pas de Content-Length/chunked/multipart, statuts
  limités) ; G2 JSON absent (design `json_parse`/`json_stringify` sur Hash) ;
  G3 cookies/URL/base64_encode/auth (PBKDF2 bloquant, rate-limit/worker) ;
  G4 client HTTP/TLS LLM (TLS existe, manque framing/timeouts/SSE/worker
  W1 vs W2 sidecar) ; G5 `require` require-once/classes non déchargeables
  (restart ou registre boot) ; G6 helpers de chaînes/assemblage ; G7
  fichiers (pas de mkdir/rename/remove/atomic_write/fsync) ; G8 upload média
  (reporter, raw-body PUT plus tard) ; G9 pas d'état partagé entre acteurs,
  ETag/304/publish par pointeur + snapshots atomiques ; G10 file de jobs
  fichier + worker ; G11 isolation snippets (crash/step budget/sandbox ;
  front-end d'abord) ; G12 UI admin/preview. Incréments proposés I1–I8 et
  expériences Phase 0 E1–E10, décisions §17.
- **Non-claims** : aucun code/builtin/test/worker ajouté ; NeXS31/RV32 et
  gates inchangés.

## Stück — coding plan v1 (branche `Stück`, 2026-12-31)

- **Nouveau document** : `plans/STUCK_CODING_PLAN.md` (v1) ; `README.md`,
  `STUCK_DISCOVERY.md` (lien plan) et `STUCK_GAPS_DISCOVERY.md` (lien plan)
  mis à jour. Aucun code ajouté.
- **Décisions verrouillées D1–D12** : produit autonome sur Regal/NINA-78 ;
  correction docs Hash/`require` ; parseur HTTP `http_read_request` en builtin
  C avec résultat Hash (pas de crash acteur) ; JSON `json_parse` résultat
  `{"ok":true/false,...}` + `json_stringify` (objets=Hash, int/float, limites) ;
  auth mono-admin env + sessions fichiers + CSRF + rate-limit (worker si
  PBKDF2 pénalise) ; store fichier `site/` avec `CURRENT`/snapshots/JSON meta ;
  builtins fichiers `atomic_write_file`/`mkdir`/`remove`/`rename`/`realpath` ;
  snippets `html`/`css`/`js` au MVP puis `nina` boot-load + restart-on-publish
  (ou runner/déféré selon gates) ; Studio worker W1 NINA-78 par défaut,
  fallback W2 sidecar, JSON non-streaming, patchs front-only ; assets hors
  snapshots servis par reverse proxy ; upload média différé ; preview token
  isolée.
- **Milestones** : M0 spikes Phase 0 (S0.1–S0.6 / E1–E10) ; M1 builtins
  runtime S1.1–S1.7 (request reader, JSON, base64/URL, filesystem atomique,
  helpers chaînes, client HTTP/TLS W1, docs) ; M2 Stück Core (serveur/routes,
  store/pages/templates/SEO, auth/admin, pages CRUD/preview/publish/rollback,
  API JSON) ; M3 Stück Snippets (modèle/résolveur/conditions/placements,
  admin UI/API/révisions/import-export/safe mode, validation, `nina` snippets
  sous gate) ; M4 Stück Studio (job queue worker mock/provider, patch
  validation/apply/preview/publish/rollback, UI chat) ; M5 durcissement,
  sécurité, déploiement Caddy/systemd, docs et gates complètes.
- **Traçabilité** : matrice G1–G12 / I1–I8 → tâches ; commandes de gates
  (make test, check-alloc, test-asan, regal/*, stuck/*, TLS) ; risques et
  non-claims v1 (pas de PHP/WP, comptes publics, upload média, multi-tenant,
  `nina` généré par chat, sandbox NINA).

## Stück — revue du coding plan + contrat Eiffel/DbC (branche `Stück`, 2026-12-31)

- **Nouveaux documents** : `plans/STUCK_CODING_PLAN_REVIEW.md` (v1, revue du
  plan v1 : constats R1–R15, plan contrat Eiffel) ; `plans/STUCK_CODING_PLAN.md`
  passe en v2 (D13 + §1.1 + tâches/gates contrats + checklist de revue §7).
  README, `STUCK_DISCOVERY.md`, `STUCK_GAPS_DISCOVERY.md` mis à jour.
- **Contrat Eiffel/DbC (D13)** : `require`/`ensure`/`invariant`/`old`/`result`
  obligatoires sur les classes NINA de Stück selon la whitelist pure de
  NINA-78 (littéraux, self/params/@ivars/result/old, opérateurs, `length`/
  `size` String/Array seulement ; pas d'appels utilisateur, pas d'allocation,
  pas de `String#+`), vérité Ruby (`0`/`""`/`[]` vrais → comparaisons
  explicites), `old` superficiel, pas de `require else`/`ensure then`.
  Règle clé : les contrats gardent les **invariants internes/programmeur**
  uniquement, jamais les entrées non fiables (HTTP/JSON/cookies/sessions/
  patchs → Hashes de résultat/validation), car un échec de contrat dans un
  acteur Regal crash l'acteur et peut tuer la boucle via `actor_drain()`.
  Les binaires compilés démarrent `--contracts=off` (LIM-046) → `stueck`/
  `stueck-worker` lancés avec `--contracts=all` en dev/tests/staging et prod
  recommandée (units systemd), tests on/off + parité goldens ; couverture :
  tout méthode publique a un contrat ou un commentaire
  `# contract: not expressible (<raison>)` + vérification dans le corps ;
  snippets `nina` : `StueckSnippet_<slug>_<rev>#render(ctx)` avec
  `require ctx != nil` / `ensure result != nil`, validation worker.
- **Autres amendements de revue intégrés** : S0.7/E11 spike contrats (crash
  acteur, compiled on/off, coût, whitelist) ; cas limites HTTP (Content-Length
  conflictuel/négatif, obs-fold, Expect, keep-alive cap), JSON (UTF-8 strict,
  clés dupliquées, caps stringify), fichiers (tmp aléatoire + fsync + rename,
  modes, remove non récursif, symlinks, TOCTOU), auth (compteurs rate-limit
  approximatifs par IP atomiques, pas de `file_lock` serveur, sessions
  atomiques), store (manifest snapshot + hashes, rétention keep-N, verrou
  court publish), job Studio (machine `req→run→res→done`, claim rename,
  timeout/cancel), preview (token 256 bits hash+expiry, CSP, pas de cookie
  admin), `make test-stuck`, `tests/run_stuck_contracts.sh`, checklist de
  revue par milestone (§7), corrections de nommage.
- **Non-claims** : toujours aucun code/builtin/test ajouté ; docs seulement,
  NeXS31/RV32 inchangés.

## Stück M1 — helpers encodage/URL (`base64_encode`, `url_decode`, `url_encode`) (2026-12-31)

- Ajout des builtins sans récepteur `base64_encode(s)`, `url_decode(s)`,
  `url_encode(s)` dans `src/builtins.c` + whitelist `src/resolve.c`
  (`base64_decode` existait déjà) : base64 standard avec padding,
  percent-encodage RFC 3986, décodage `%XX`/`+` avec `%` invalide laissé
  littéral. Zéro malloc (arène uniquement), bornes `SP_MAX_STRING_BYTES`.
- Tests unitaires `tests/unit/builtins_test.c` (padding 0/1/2, vide,
  roundtrip avec octet nul, URL roundtrip, `%` invalide, erreurs de type/
  arité) ; `make test` OK (dont `check-alloc`), fichier golden restauré.
- Docs : `docs/grammar.md` §10.1 (table des helpers encodage/URL).

## Stück M1 — JSON (`json_parse`, `json_stringify`) (2026-12-31)

- Ajout des builtins `json_parse(s) -> Hash` (résultat `{"ok":true,
  "value":…}` / `{"ok":false,"error":"…"}`, jamais de crash pour entrée
  invalide/trop grande) et `json_stringify(value) -> String` dans
  `src/builtins.c` + whitelist `src/resolve.c`. Zéro malloc (arène).
- `json_parse` : objets ↔ Hash (ordre d'insertion, clés dupliquées
  refusées), tableaux ↔ Array, entiers int64 (débordement → erreur
  résultat), fractions/exposants ↔ Float binary64, `true/false/null` ↔
  bool/nil. Limites : entrée ≤ 1 Mio, profondeur 64, ≤ 65536 valeurs ;
  refus des octets après valeur, zéro en tête, contrôles bruts,
  échappements invalides, surrogates isolés, UTF-8 invalide ; `\uXXXX`
  et paires de surrogates décodés en UTF-8.
- `json_stringify` : compact, ordre d'insertion des Hash, échappement
  `"`/`\`/contrôles (`\u00XX`), Float fini au plus court aller-retour
  avec `.0`/exposant, erreurs `SP_ERR_UNSUPPORTED` (type non supporté,
  Float non fini, String non UTF-8) et `SP_ERR_LIMIT` (profondeur,
  nombre de valeurs, sortie).
- Tests unitaires `tests/unit/builtins_test.c` (objet/tableau/nombres/
  chaînes/surrogates/clés dupliquées/UTF-8 invalide/profondeur/limite
  1 Mio/stringify aller-retour/ordre/échappement/erreurs de type) ;
  `make test` OK (`check-alloc` vert), golden restauré.
- Docs : `docs/grammar.md` §10.2.

## Stück M1 — helpers chaînes (`str_replace`, `str_index_of`, `str_join`, `str_trim`, `str_starts_with`, `str_ends_with`) (2026-12-31)

- Ajout des 6 builtins sans récepteur dans `src/builtins.c` + whitelist
  `src/resolve.c` : remplacement littéral global (`old` vide = copie
  inchangée), recherche par index d'octet (`-1` absent, needle vide = 0),
  jointure de tableau de String, trim des espaces ASCII, préfixe/suffixe.
  Littéraux, binaire-compris, arène uniquement ; bornes `SP_MAX_STRING_BYTES`.
- Tests unitaires `tests/unit/builtins_test.c` (cas de base, vide,
  octet nul, non-String/type) ; `make test` OK, golden restauré.
- Docs : `docs/grammar.md` §10.3.

## Stück M1 — filesystem atomique (`atomic_write_file`, `mkdir`, `remove`, `rename`, `realpath`, `read_file_optional`) (2026-12-31)

- Ajout des 6 builtins dans `src/builtins.c` + whitelist `src/resolve.c`,
  arène uniquement (`make check-alloc` vert), chemins < 4096.
- `atomic_write_file(path, data[, mode])` : temporaire voisin `O_EXCL`
  à suffixe aléatoire CSPRNG, `write` complet, `fsync`, `fchmod`,
  `close`, `rename`, `fsync` best-effort du répertoire parent ; mode
  décimal par défaut 420 (0644), 384 (0600) possible ; refuse cible
  symlink ; nettoie le temporaire en cas d'échec.
- `mkdir(path[, mode])` un niveau (défaut 493/0755, `false` si existant),
  `remove(path)` fichier/symlink/répertoire vide seulement (`false` si
  absent/non vide), `rename(old, new)` même FS et refuse cible symlink
  (`false` si source absente), `realpath(path)` résout symlinks/`..`,
  `read_file_optional(path)` → `nil` si `ENOENT`.
- Tests unitaires `tests/unit/builtins_test.c` (création/écriture
  binaire/lecture/realpath, rename/remove/optional, mode 0600 vérifié
  par `stat`, symlinks : realpath, remove du lien, refus atomic_write/
  rename) ; `make test` OK, golden restauré.
- Docs : `docs/grammar.md` §10.4 (sémantique, modes décimaux, limites,
  TOCTOU résiduel documenté).

## Stück M1 — lecteur HTTP `http_read_request` (D3/S1.1) (2026-12-31)

- Ajout `http_read_request(fd, max_head, max_body, timeout_ms) -> Hash`
  dans `src/builtins.c` + whitelist `src/resolve.c`, arène uniquement.
- Succès : `{"ok":true, "method", "target", "path", "query", "version",
  "headers" (noms minuscules, valeurs trimées, doublons last-wins,
  cookie brut), "body" binaire, "keep_alive"}`.
- Erreurs résultat (jamais de diag/crash pour entrée client) :
  `eof` 0/400, `bad_request` 400, `timeout` 408, `too_large` 431
  (en-têtes > max_head) / 413 (corps > max_body), `unsupported` 501
  (Transfer-Encoding), `expectation_failed` 417 (Expect), `io_error` 0.
  `SP_ERR_TYPE` seulement pour types/plages d'arguments.
- Lecture stricte : ligne de requête origin-form HTTP/1.0/1.1, en-têtes
  tokens sans obs-fold, Content-Length décimal (négatif/non numérique/
  overflow/conflictuel → 400), échéance globale monotone via poll,
  TLS actif via `sp_tls_pending`/`sp_tls_read`, lecture des en-têtes
  octet par octet (pas de sur-arrachage), corps lu exactement sur CL.
  Bloquant, non coopératif avec `--io=reactor` (documenté).
- Tests unitaires `tests/unit/builtins_test.c` via `socketpair`+`fork`
  (GET/POST fragmentés, corps binaire avec octet nul, keep-alive
  1.1/1.0, Content-Length conflictuel/négatif/non numérique/overflow,
  obs-fold, nom invalide, absolute-form, chunked 501, Expect 417,
  431, 413, EOF corps/avant requête, timeout 408, type) ; `make test`
  OK, golden restauré.
- Docs : `docs/grammar.md` §10.5.

## Stück M1 — client HTTP `http_request` (S1.6/W1) (2026-12-31)

- Ajout `http_request(method, url, headers, body, timeout_ms) -> Hash`
  dans `src/builtins.c` + whitelist `src/resolve.c`, arène uniquement.
- Client HTTP/1.1 (http/https via `sp_tls_client_start`, CA override
  `NINA78_HTTP_CA`, vérification CP-82) : parsing URL (host[:port],
  origin-form, fragment ignoré, userinfo/IPv6/contrôles refusés),
  en-têtes fournis Hash/nil avec réservation de Host/Content-Length/
  Transfer-Encoding/Connection, `Content-Length` + `Connection: close`
  ajoutés, échéance globale monotone (connexion non bloquante + poll,
  écriture, lecture), lecture du corps `Content-Length`, chunked
  (tailles hex, extensions, trailers ≤ 8 Kio) ou jusqu'à EOF ;
  HEAD/204/304 sans corps ; 1xx ignorés (101 refusé).
- Résultat succès `{"ok":true,"status","headers" minuscules last-wins,
  "body"}` même pour 4xx/5xx ; erreurs résultat `bad_url`,
  `bad_method`, `bad_header`, `resolve`, `connect`, `timeout`, `tls`,
  `io`, `too_large`, `bad_response`, `unsupported` avec statut connu
  et `detail` ; `SP_ERR_TYPE` seulement pour les types d'arguments.
  Limites : URL 8192, en-têtes réponse 64 Kio, corps réponse/requête
  16 Mio. Bloquant / non coopératif `--io=reactor` documenté.
- Tests unitaires `tests/unit/builtins_test.c` via serveur loopback
  éphémère + fork (GET 200, POST avec en-tête+corps et vérification
  exacte de la requête, chunked simple et fragmenté, 204, 404, corps
  jusqu'à EOF, corps tronqué, chunk invalide, timeout, bad_url,
  connexion refusée, mauvais méthode, en-tête réservé, erreurs de
  type) ; `make test` OK, golden restauré.
- Docs : `docs/grammar.md` §10.6.

## Stück M1 — S1.7 docs cleanup + politique contrats Eiffel (`docs/stuck_contracts.md`) (2026-12-31)

- Création `docs/stuck_contracts.md` (v0.1 skeleton S1.7) : règles D13
  (whitelist pure, vérité explicite, `old` superficiel, jamais de
  contrat sur entrée non fiable, crash acteur via `actor_drain`),
  couverture par méthode publique ou commentaire `# contract: not
  expressible`, convention `StueckSnippet_<slug>_<rev>#render(ctx)`,
  lancement compilé `--contracts=all` (LIM-046), plan de tests
  `tests/run_stuck_contracts.sh`, tableau de couverture par classe
  (StueckApp/Store/Pages/Auth/Snippets/Studio/Worker, statut planned),
  exemple légal + contre-exemple interdit.
- Corrections docs obsolètes : `docs/regal_spec.md` (Hash CP-49,
  `require` CP-74, header Array choix Regal, limites réelles) ;
  `docs/grammar.md` §12.1 (règle de lancement `--contracts=all` pour
  les services Stück compilés) ; `README.md` (liens
  `docs/stuck_phase0_findings.md` et `docs/stuck_contracts.md`).
- Gates M1 exécutés : `make test` OK (dont `check-alloc`), `make
  test-asan` OK, `sh tests/run_regal.sh` / `run_regal_mvc.sh` /
  `run_regal_ka.sh` OK, `sh tests/run_ninaps_tls.sh` OK ; build TLS
  `NINA78_TLS=1 BUILD=build/tls all` OK et smoke HTTPS réel
  (`http_request` vers serveur TLS local avec `NINA78_HTTP_CA`,
  certificat non fiable → `error:"tls"`) validé.
- Notes : M1 livré (S1.1–S1.7) ; M2 (Stück Core) reste à démarrer.

## Stück M1 — S1.7 suite : nettoyage grammaire/README (2026-12-31)

- `docs/grammar.md` : tableau des refus MVP nettoyé (Hash CP-49 et
  Float CP-60 existent ; exemple `require` remplacé par
  `x = require("file")` → `SP_ERR_SYNTAX`), paragraphe tokens mis à
  jour (Hash §9bis, `require` top-level CP-74, `require` en méthode
  non résolu), §12.1 règle de lancement `--contracts=all` pour
  `stueck`/`stueck-worker` compilés.
- `README.md` : liens `docs/stuck_phase0_findings.md` et
  `docs/stuck_contracts.md` ajoutés à la liste des docs Stück.

## Stück M2 — Stück Core MVP (serveur, pages/store/templates/SEO, auth/admin, drafts/publish/rollback/preview) (2026-12-31)

- **Correctif NINA-78 (prérequis)** : héritage de classes à travers
  plusieurs fichiers `require` top-level (`src/resolve.c`) — index parent
  global unifié, plus de cycle infini ni de parent perdu ; fixture golden
  `core_require_inherit` (+ `lib_parent.nina`/`lib_child.nina`).
- **Runtime Stück** (`stuck/`) : `server.nina` (requires top-level,
  `STUECK_PORT`/`STUECK_DATA`, init store, boucle `StueckServer#serve`
  avec `shutdown()`/`hot_restart()`), `lib/stueck_util.nina` (helpers purs
  + réponses JSON/HTML/CSRF), `stueck_request.nina`,
  `stueck_store.nina` (snapshots + `CURRENT` atomique + manifest hashes
  + historique + audit + brouillons + sessions/rate/previews + verrou
  court publish), `stueck_pages.nina` (templates/slots, SEO/OpenGraph,
  canonical, 404, fallback template, sitemap.xml, robots.txt, assets
  avec realpath/anti-traversée, ETag/304), `stueck_auth.nina` (login
  mono-admin `verify_password`, cookie `HttpOnly; SameSite=Lax; Path=/admin`
  + `Secure` optionnel, sessions hashées en fichiers 0600, CSRF
  `token_compare`, rate-limit approché par IP en fichiers atomiques,
  nettoyage sessions), `stueck_admin.nina` (login/logout, dashboard shell
  + CSP, API JSON `session/pages/pages/<slug>/draft/publish/rollback/
  preview/revisions`, assets admin locaux), `stueck_app.nina`
  (`StueckApp < RegalApp`, `http_read_request` + keep-alive 100,
  mapping statuts/erreurs, routes publiques/admin/preview, Origin+CSRF,
  invariants nil-tolérants car `actor_spawn` n'appelle pas `initialize`).
- **Fixture** `tests/stuck/site` (config, default template, home/hello/
  about, CSS) + `tests/stuck/admin.hash.example` (pbkdf2 10k itérations,
  tests uniquement).
- **Contrats D13** : invariants par classe, clauses `require`/`ensure`
  sur méthodes internes stables, commentaires `# contract: not
  expressible (...)` sur toutes les autres méthodes publiques (audit
  automatique dans `tests/run_stuck_contracts.sh`).
- **Tests** : `tests/run_stuck_core.sh` (health, pages/SEO/404/HEAD/405,
  sitemap/robots/assets/traversées, requêtes malformées/trop
  grandes/fragmentées, login faux/JSON/cookie, dashboard/CSP/CSRF/Origin,
  draft/preview isolé/publish/manifest/CURRENT/audit/rollback/révisions,
  lecteur concurrent, rate-limit 429, logout, binaire compilé
  `--contracts=all`) ; `tests/run_stuck_contracts.sh` (audit couverture,
  parité all/off interpréteur + compilé, violations précondition 13 /
  invariant 15, skip sous off) ; `docs/stuck.md` + `docs/stuck_contracts.md`
  mis à jour ; README.
- **Limites assumées M2** : `verify_password` (600k itérations en prod
  ~1 s) tourne encore dans l'acteur de connexion (fixture tests 10k) ;
  job auth worker à faire en M4/S5 ; rétention keep-N des snapshots et
  cron de nettoyage sessions non planifiés ; snippets/Studio non inclus.

## M3 — Stück Snippets front-end (2026-12-31)

- **Runtime env bugfix** (`src/builtins.c`): `env(name)` passed
  `SpString#bytes` directly to `getenv()`; NINA strings are not guaranteed
  NUL-terminated, so intermittent empty values broke `STUECK_DATA`/ports/
  password hash under actor requests (manifesting as random 404/401/rate
  bypasses). `env` now copies the name into a bounded NUL-terminated buffer
  (rejects embedded NUL/too-long names); regression check
  `tests/golden/env_probe.rb` in `run_golden.sh`.
- **Stück Snippets** (`stuck/lib/stueck_snippets.nina`):
  - file-backed live model `snippets/<slug>.json` + code file; full
    revisions `snippets/revisions/<slug>/<rev>/meta.json` + code; restore
    appends a new revision; delete keeps revisions; last-known-good on
    rejected save; error log `state/snippet_errors.log`.
  - kinds `html`/`css`/`js` (`nina` explicitly rejected — M3.4 gate
    non-claim), placements `head`/`body_start`/`body_end`/`content_before`/
    `content_after`/`shortcode`, declarative conditions (`mode`/`match_all`/
    `match_any`, rules `path_equals`, `path_prefix`, `path_glob`, `page_slug`,
    `auth`, `query_has`; max 16 rules), priority descending + slug tie-break,
    shortcode `[[stueck:<slug>]]` single-pass expansion, safe mode env/file/
    admin toggle.
  - validation: slug/title/description/code caps, placement/kind/priority/
    active/conditions checks, CSS brace smoke (quotes/comments aware), JS
    delimiter smoke, HTML `<script>` warnings; results stored per revision.
  - import/export JSON bundle `{version,exported_at,snippets:[{meta,code}]}`
    (partial import surfaces per-item errors); admin debug endpoint.
  - `render` path optimized (no duplicate metadata reads) to stay within
    NINA actor step budget; single-pass layout token substitution
    (`fill_layout`) so snippet code containing `{{...}}` cannot corrupt
    layout; single-pass shortcode replacement.
- **Page/Admin integration** (`stueck_pages.nina`, `stueck_admin.nina`,
  `stueck_app.nina`): snippet injection into layout slots/content/shortcode,
  admin API endpoints (`/admin/api/snippets*`, `/admin/api/safe-mode`),
  session exposes `safe_mode`, CSP-safe snippets UI in `stuck/admin/admin.js`
  (list/filter/edit/toggle/delete/revisions/diff/restore/preview/import/
  export/errors/safe-mode) and dashboard form.
- **Fixtures/tests/docs**: `tests/stuck/site/snippets/*` fixture snippets,
  golden HTML `tests/stuck/golden/hello.expected.html` and
  `home.expected.html`, contract probes
  `tests/stuck/contracts/snippets_{probe,precondition}.nina`,
  `tests/run_stuck_snippets.sh` (M3 gate), updated
  `docs/stuck.md` + `docs/stuck_contracts.md` (v0.3 M3 coverage table),
  README; gates `run_stuck_core`, `run_stuck_contracts`, `run_stuck_snippets`,
  `make test`, `make test-asan`, Regal gates.
- **Non-claims**: `nina` snippets remain disabled (M3.4 gate not cleared);
  per-request snippet scanning is bounded by actor step budget (~a few dozen
  snippets; aggregated index deferred); CSS/JS validation is smoke-level;
  bundle embeds code in JSON (no zip).
- **Legacy flake fix**: `tests/regal_keepalive.rb` now accumulates fragmented
  TCP response chunks instead of a single `tcp_read`, making
  `tests/run_regal_ka.sh` deterministic (head/body are written separately by
  Regal).

## M4 — Stück Studio (2026-12-31)

- **Runtime builtin** (`src/builtins.c`, `src/resolve.c`, `docs/grammar.md`):
  `sleep_ms(ms)` bounded 0..3600000 ms (worker poll/backoff + mock timeout
  tests); golden `tests/golden/core_sleep.rb`; `check-alloc` clean.
- **Job protocol/worker** (`stuck/lib/stueck_studio.nina`,
  `stuck/lib/stueck_worker.nina`, `stuck/worker.nina`):
  - jobs under `state/jobs/`: create `.req` (atomic, random `job_<hex>`),
    quota per UTC day (`state/studio/quota/day-<n>.json`, lock + env
    `STUECK_STUDIO_DAILY_JOBS`), history `state/studio/history.jsonl`;
    worker claims via atomic `rename(req, run)`, checks `.cancel`,
    enforces `STUECK_WORKER_TIMEOUT_MS`, writes `.res` atomically then
    `.done` last, `.err` on failure/error, removes req/run; stale `.run`
    recovery (`STUECK_WORKER_STALE_SEC`), worker log/usage counters,
    `STUECK_WORKER_ONCE=1`/`STUECK_WORKER_MAX_JOBS` for supervisor/tests.
  - provider adapter: mock fixture mode (`STUECK_AI_MOCK_FILE` /
    `STUECK_AI_MOCK`, no network) and non-streaming OpenAI-compatible HTTP
    `POST` via `http_request` (`STUECK_AI_BASE_URL`, `STUECK_AI_MODEL`,
    `STUECK_AI_API_KEY` Bearer, TLS build for https); bounded/delimited site
    context (pages/templates/snippets only, no state/sessions/secrets),
    previous turns; parses direct patch, `{"patch":...}`, or
    `choices[0].message.content` JSON with markdown fence stripping;
    usage/token metadata in `.res.meta` + daily usage file; API key never
    logged/stored.
- **Patch/workspace/preview/publish/rollback** (`StueckStudio`,
  `StueckStore` studio preview tokens, `StueckPages`/`StueckSnippets`
  helpers): strict allowlist (`pages/`, `templates/`, `snippets/` json/html/
  css/js; rejects `..`, absolute, state/config, nina, >32 ops, duplicate,
  size caps); apply validates-all then writes workspace
  `state/drafts/ws_<hex>/` (`meta.json` + `files/...`); selected_paths
  subset; preview token 256-bit hashed/expiry/revoke, `/preview/<token>/`
  page overlay workspace pages/templates/snippets, CSP sandbox/no-store/
  noindex/no cookie; publish validates pages/templates/snippets then under
  `publish.lock` writes one snapshot (writes+deletes, manifest, CURRENT,
  history) + validates/saves snippet docs/deletes, audits studio_publish;
  rollback via existing snapshot rollback (documented snippet rollback
  limitation: snippet edits revert via snippet revisions).
- **Admin UI/API**: `stuck/admin/studio.js`, `/admin/studio` page
  (`studio_html`), dashboard link, CSP-safe chat/prompt/poll/patch view/
  apply/new draft/preview iframe sandbox/publish/rollback/quota/error UI;
  APIs `/admin/api/studio/{quota,jobs,jobs/<id>,jobs/<id>/cancel,apply,
  drafts/<id>,preview,preview/revoke,publish}`; existing rollback endpoint;
  auth/CSRF/Origin enforced.
- **Tests/fixtures/docs**: `tests/stuck/mock_provider/*.json`,
  `tests/stuck/contracts/studio_{probe,precondition}.nina`,
  `tests/run_stuck_studio.sh` (M4 gate, mock provider end-to-end with
  no network, compiled worker `--contracts=all`, quota separate server),
  `docs/stuck.md` M4 sections/env/API/layout/limits,
  `docs/stuck_contracts.md` v0.4 coverage table, README/DEVLOG.
- **Non-claims**: `nina` snippets still disabled (M3.4 gate); worker MVP
  once/supervisor loop (no streaming/leases); preview/publish use current
  snapshot + workspace overlay; snapshot rollback restores pages/templates
  only; request body cap 64 KiB still bounds single-op content over HTTP.

## Studio worker MVP — discovery, plan, Eiffel contracts & hardening (2026-12-31)

- **Docs:** `STUCK_WORKER_MVP_DISCOVERY.md` (baseline evidence, findings
  W-F1..W-F7, locked constraints/non-claims), `plans/STUCK_WORKER_MVP_CODING_PLAN.md`
  (W1–W5, decisions W-D1..W-D9, gate matrix) and
  `docs/stuck_worker_contracts.md` (class invariants, method
  requires/ensures/n-e table, job-protocol postconditions, provider/TLS/
  secrecy contract, failure containment/supervisor contract, test coverage).
- **Worker state-machine hardening** (`stuck/lib/stueck_worker.nina`,
  `stuck/lib/stueck_studio.nina`): claimed_at written atomically after
  rename(req,run) and preferred by stale recovery (fixes false staleness
  from queue age); valid `.res` without `.done` promoted to `.done` with
  usage/log recovery (`job_res_recovered`); `.done` without `.res` yields
  `error/missing_res`; invariant + clamp `stale_sec * 1000 > timeout_ms`;
  no streaming/SSE, no queue leases beyond rename/stale, no provider retries.
- **Eiffel contracts** (`StueckWorker`): added invariants
  `stale_after_timeout`, `mock_delay_non_negative` and clauses on
  trusted internal methods (`check_cancel`, `finish_error`, `finish_done`,
  `record_usage`, `build_context`, `build_provider_payload`, `strip_fence`,
  `wait_delay`, `process_job`); untrusted provider/job data remains n/e and
  body-validated. New negative fixture
  `tests/stuck/contracts/worker_precondition.nina` (write_json nil → rc13
  under all / skipped under off); extended `studio_probe.nina` with
  `stream:false`, delimited `<site_context>`, previous turns, session/password
  hash markers excluded; updated `docs/stuck_contracts.md` row.
- **Supervisor/deploy:** `stuck/deploy/stueck-worker.service`
  (WorkingDirectory=/opt/stueck, EnvironmentFile, ExecStart=... --contracts=all,
  Restart=always, RestartSec=2, StartLimitIntervalSec=0, hardening,
  ReadWritePaths) and `stuck/deploy/stueck-worker.env.example` (provider env,
  timeout/stale/poll/max jobs, mock-fixture note, 0600 key warning).
- **Tests:** `tests/run_stuck_studio.sh` adds res-without-done promotion,
  fresh claimed_at stays running, done-without-res error, stale clamp log
  check, API key non-leakage in compiled worker result/log, worker
  precondition all/off, and secret-marker context checks; docs/stuck.md
  worker section + limits updated; README/DEVLOG updated.
- **Gates:** `tests/run_stuck_studio.sh`, `run_stuck_core.sh`,
  `run_stuck_snippets.sh`, `run_stuck_contracts.sh`, `make test`,
  `make test-asan`, Regal gates unchanged all green.


## M5 hardening, security gate, deploy templates, README/screenshots (2026-12-31)

- **Actor step-budget fixes found by browser/real-size demo:** Stück server
  now answers `Connection: close` with one request per actor message
  (`@keep_alive_max = 1`) — a browser admin session reusing keep-alive
  across assets/APIs accumulated >100k steps in one Regal actor message and
  exited the process. CSS/JS balance validation moved to C builtins
  `str_css_balanced` / `str_js_balanced` (`src/builtins.c`, `src/resolve.c`,
  `docs/grammar.md`), replacing per-character NINA scans that made a ~3 KiB
  CSS publish exceed `SP_ACTOR_STEP_BUDGET` and kill the server. Studio
  publish large-CSS regression covered by the security gate.
- **M5 security gate:** new `tests/run_stuck_security.sh` (asset/page
  traversal + URL-encoding + symlink escape, malformed/oversized HTTP
  400/431/413/501/417, keep-alive cap regression, malformed JSON, login rate
  limit + hashed counters, CSRF/Origin, cookie HttpOnly/SameSite/Path/Secure,
  session fixation/expiry/hashing, XSS escaping + CSP + no innerHTML, large
  8 KiB snippet save, Studio traversal/state/nina rejection, safe mode,
  secrets absent from responses/logs/stdio, compiled `--contracts=all`
  containment) → `STUCK SECURITY: TOUT OK`.
- **Deploy templates (S5.2):** `stuck/deploy/Caddyfile` (TLS proxy, static
  `/assets/*`, admin/preview allowlist, security headers, log rotation),
  `stueck.service` (compiled server `--contracts=all`, `Restart=always`,
  hardening, MemoryMax), `stueck.env.example`, `backup.sh`/`restore.sh`,
  `stueck.logrotate`; docs/stuck.md §5bis deployment, upgrade/restart,
  backup/restore, health/log rotation, migration/non-claims.
- **Aggregate gate (S5.4):** `make test-stuck` (contracts, core, snippets,
  studio, security); core gate adds `str_*_balanced` builtin probes;
  security gate adds keep-alive and large CSS actor-budget regressions.
- **README (S5.3):** full review with Stück promoted to the top: hero
  screenshot, WordPress-replacement section with feature table, quick start
  (server + mock worker + compiled `--contracts=all`), gates, scope/
  non-claims, migration/license; screenshots in `assets/stuck/` (public
  home/hello, admin dashboard/snippets, Studio workspace); documentation
  map and build commands updated (TLS build dir, `make test-stuck`,
  `check-alloc`, deploy templates, security gate).
- **UI polish:** admin snippet list button spacing/compact buttons in
  `stuck/admin/admin.css`.


## M5 TLS provider gate + compile build-dir fix (2027-01-02)

- **Compile build-dir fix:** `NINA-78 compile` hard-coded
  `build/libNINA-78.a` and no TLS linker flags, so binaries compiled with
  `build/tls/NINA-78` silently linked the non-TLS default library (a
  compiled worker failed HTTPS with `provider_error` detail `tls` while the
  interpreted worker succeeded). Makefile now bakes
  `SP_BUILD_LIB`/`SP_BUILD_LINK_LIBS` from the calling build into `main.o`
  (`$(LIB)` + `$(LINK_LIBS)`), with `NINA78_LIB`/`NINA78_LINK_LIBS` env
  overrides; docs/grammar.md updated. `build/tls/NINA-78 compile` now
  produces a genuinely TLS-enabled binary.
- **New `tests/run_stuck_tls.sh` / `make test-stuck-tls`:** local HTTPS
  OpenAI-compatible mock provider with self-signed cert
  (SAN localhost/127.0.0.1), compiled worker `--contracts=all` over
  `NINA78_TLS=1` + `NINA78_HTTP_CA`: verifies POST path, Bearer API key,
  model, `stream:false`, delimited site context, prompt, `.res`
  provider=http/usage, no API key in state/logs, untrusted CA rejected
  (provider never reached, no `.done`), non-TLS build fails HTTPS with no
  plaintext fallback → `STUCK TLS: TOUT OK`.
- Docs updated: docs/stuck.md test/gate list + deploy note that compiled
  binaries link the calling build's TLS library/flags, docs/
  stuck_worker_contracts.md coverage table/non-claims, README quickstart and
  doc map, DEVLOG.


## M6 housekeeping & retention (2027-01-02)

- **Plan:** `plans/STUCK_M6_HOUSEKEEPING_CODING_PLAN.md` (H-D1..H-D10,
  Eiffel/DbC invariants + method table, test matrix, non-claims).
- **New `StueckHousekeeping`** (`stuck/lib/stueck_housekeeping.nina`):
  snapshot keep-N (CURRENT always kept, publish.lock, history rewrite,
  safe_rev-only dirs), snippet revisions keep-N per slug + live revision,
  expired sessions/rate/previews, old finished job artifacts (valid job ids,
  skip `.req`/`.run`, `.done/.err finished_at` cutoff, `0` disables);
  idempotent JSON summary + `housekeeping` audit line. Contracts:
  invariants (`store/auth/snippets/studio_present`, `snapshot_keep_min`,
  `snippet_rev_keep_min`, `job_keep_non_negative`), `remove_tree` require/
  ensure, cleanup count `ensure result >= 0`, `run ensure result != nil`.
- **StueckAuth M6:** `rate_window_sec` (`ensure result > 0`) and
  `cleanup_rate_expired` (`ensure result >= 0`).
- **Entry points:** `stuck/housekeeping.nina` compiled CLI (`--contracts=all`),
  `POST /admin/api/housekeeping` (admin session + CSRF + Origin, GET 405),
  deploy templates `stueck-housekeeping.service` / `.timer` /
  `stueck-housekeeping.env.example`.
- **Tests:** `tests/run_stuck_housekeeping.sh` (API + FS cleanup counts,
  snapshots/history/rollback, snippet revs/live, sessions/rate/previews,
  job retention/protected cases, audit, idempotence, compiled CLI,
  `housekeeping_probe` all/off + compiled parity, precondition rc13/off
  skip), `tests/stuck/contracts/housekeeping_probe.nina` +
  `housekeeping_precondition.nina`, `make test-stuck` includes gate.
- **Docs:** `docs/stuck.md` header/env/API/deploy/tests/limits,
  `docs/stuck_contracts.md` v0.6 + StueckHousekeeping/StueckAuth rows,
  README feature/gates/doc map, DEVLOG.
