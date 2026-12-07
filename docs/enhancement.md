# Registre des améliorations — NINA-78

Ce document est la file d'attente **explicite** des améliorations connues qui ne
sont pas des corrections de bug bloquantes. Règle : toute remarque de revue non
corrigée immédiatement doit produire une entrée ici, avec un identifiant, une
priorité et un ticket cible. Une entrée ne disparaît que lorsqu'elle est
implémentée (statut `fait`) ou explicitement rejetée (statut `rejeté`, avec
motif).

- **Priorités** : P1 = bloquant production/MVP+1 ; P2 = nécessaire avant la
  sortie ; P3 = confort, performance ou robustesse optionnelle.
- **Statuts** : `ouvert`, `planifié`, `fait`, `rejeté`.
- Les tickets `CP-xx` renvoient à `CODING_PLAN.md` ; les `ISS-xxx`/`RSK-xxx` à
  `issues.md`.

## Vue d'ensemble

| ID | Amélioration | Priorité | Ticket cible | Statut |
|---|---|---|---|---|
| E-001 | GC / REPL : reprise de mémoire hors script borné | P1 | post-MVP (MVP-2) | ouvert |
| E-002 | Régions d'arène avec `mark`/`release` pour le scratch du parser | P2 | CP-06 | rejeté |
| E-003 | Allocation sans zéro explicite (opt-in, documentée) | P3 | CP-13 | ouvert |
| E-004 | Comptabilité du budget incluant les en-têtes de blocs | P3 | CP-04 | ouvert |
| E-005 | Lecture en flux pour le lexer (sources > mémoire bornée) | P2 | CP-05 | ouvert |
| E-006 | Diagnostics enrichis (extrait de ligne, caret, JSON) | P2 | CP-05 | ouvert |
| E-007 | `--dump-ast` / `--dump-tokens` réels | P2 | CP-06 | ouvert |
| E-008 | CLI : `--`, stdin (`-`), politique multi-fichiers | P2 | CP-13 | ouvert |
| E-009 | `--max-source-bytes` configurable | P3 | CP-13 | ouvert |
| E-010 | Test automatisé du chemin de lecture non seekable (FIFO) | P2 | CP-03 suite | ouvert |
| E-011 | LSan/ASan forcés, aucun rapport masqué | P2 | CP-13 / ISS-011 | ouvert |
| E-012 | Fuzzing lexer/parser (libFuzzer optionnel) | P1 | CP-13 | **clos (CP-13)** : entrées `LLVMFuzzerTestOneInput` sur les 3 harnais (lexer/parser/ÉVAL), `tests/run_fuzz.sh` avec corpus et repli déterministe si le runtime libFuzzer manque |
| E-013 | Accélération optionnelle de l'arithmétique contrôlée | P3 | CP-13 | ouvert |
| E-014 | Portabilité de la lecture au-delà de la limite actuelle | P3 | CP-13 | ouvert |
| E-015 | Vérification automatique docs ↔ enum des codes de sortie | P3 | CP-14 | ouvert |
| E-016 | Runner de tests : parallélisme, TAP, timeouts | P3 | CP-13 | ouvert |
| E-017 | Statistiques d'arène (`--stats`) et préallocation | P3 | CP-09 | ouvert |
| E-018 | Internage en table de hachage (lookup O(1)) | P2 | CP-07 | ouvert |
| E-019 | Échappements octaux CRuby (`\NNN`) hors grammaire gelée | P3 | CP-13 | ouvert |
| E-020 | Éviter la double copie chaîne : token décodé -> `SpString` | P3 | CP-08 | ouvert |
| E-021 | Synonymes Ruby `and`/`or`/`not` (`&&`/`||`/`!`) | P3 | CP-13 | ouvert |
| E-022 | Orchestration parse via `vm.h` seulement (main minimal) | P2 | CP-07 | **fait (CP-07)** : `sp_vm_parse`/`sp_vm_resolve` dans vm.[ch] |
| E-023 | Éviter la double lecture des tokens par le scan `- 2^63` | P3 | CP-13 | ouvert |
| E-024 | Continuations de ligne Ruby (`a +\n b`, `[1,\n 2]`) | P3 | CP-13 | ouvert |
| E-025 | Borne de profondeur d'AST à l'évaluation (récursion) | P1 | CP-08 | fermé (CP-08) |
| E-027 | Array#[]= : écriture à l'index `length` (append en fin) | P2 | CP-10 | fermé (CP-10) |
| E-026 | Parcours d'expression itératif (limite statique 512, LIM-029) | P2 | CP-13 | ouvert |
| E-028 | **CLOS en CP-12** : require/ensure/old/result (CP-11) + invariants de classe (AND racine -> enfant), frontière dynamique (aucune frame active de même self), constructeur (invariant après `initialize`, jamais avant) ; `withdraw(200)` échoue avec `sufficient_funds` | P1 | — | clos |
| E-029 | Appel bare vers une méthode définie seulement dans un descendant refusé au resolver (Ruby l'accepte : dispatch dynamique) | P3 | CP-13 | ouvert |
| E-030 | Dispatch : `class_index_of` et internage du nom d'appel en O(classes)/O(noms) par appel | P3 | CP-13 | ouvert |
| E-031 | `Array#pop(n)` absent (CRuby : retire n éléments et retourne un tableau) ; `pop` accepte 0 argument | P3 | CP-13 | ouvert |
| E-032 | `String#length`/`size` comptent les octets, CRuby compte les caractères UTF-8 | P3 | CP-14 | ouvert |
| E-033 | Contrats : collecte des clauses et chaîne de classes parcourues/allouées à CHAQUE appel (tableaux arène : chaîne, définitions, bornes de groupes) ; invariants de classe (CP-12) : un tableau arène par vérification de frontière (~8 o mesurés, 2 par appel frontière) ; précalculer les listes effectives par méthode/classe au démarrage (type CP-09/CP-13) | P3 | CP-13 | ouvert |

## Détail

### E-001 — GC / REPL

- **Constat :** l'arène est monotone (DISCOVERY.md §8.3) ; la mémoire d'un script
  ne revient qu'à `sp_vm_destroy`. Acceptable pour des scripts bornés, pas pour
  un REPL, un serveur ou une boucle longue.
- **Proposition :** hors MVP, introduire une phase de collecte (ou des arènes
  générationnelles) derrière la même API de propriété unique ; aucune fuite de
  pointeur brut vers l'extérieur.
- **Critères d'acceptation :** boucle longue à mémoire stable ; tests de
  résurrection/interdiction de références mortes ; LSan propre ; aucune
  régression des contrats ni des diagnostics.
- **Priorité :** P1 (bloquant production, pas MVP).

### E-002 — Régions d'arène (`mark`/`release`)

- **Constat :** le parser produira beaucoup d'objets temporaires (tokens,
  buffers de travail) qui n'ont pas besoin de vivre jusqu'à la fin du script ;
  aujourd'hui tout s'accumule jusqu'à la destruction.
- **Proposition :** `sp_arena_mark` / `sp_arena_release(mark)` bornés, utilisés
  uniquement pour le scratch interne (jamais pour des valeurs visibles du
  programme). Le budget reste global ; `release` ne rend pas la mémoire au
  système, il réutilise les blocs.
- **Statut : rejeté en CP-06** — motif : le parser final n'alloue aucun
  scratch temporaire. Les noeuds vivent dans des blocs chaînés de 256 entrées
  alloués une seule fois en arène (l'AST doit vivre jusqu'à l'exécution de
  toute façon) et les noms pointent directement dans le buffer source ; la
  seule copie décodée (contenu des `STRING`) doit rester visible. Le besoin
  pourrait renaître pour le resolver ou l'évaluateur : rouvrir alors une
  entrée dédiée.
- **Critères d'acceptation :** API testée (mark/release imbriqués refusés),
  consommation stable sur un gros fichier, aucune valeur vivante libérée.
- **Priorité :** P2 — CP-06.

### E-003 — Allocation sans zéro explicite

- **Constat :** chaque allocation fait un `memset` complet ; pour de gros
  buffers immédiatement écrasés, c'est du travail inutile.
- **Proposition :** `sp_arena_alloc_uninit` documentée, réservée aux buffers
  entièrement écrits avant lecture ; interdite pour les structures exposées au
  programme.
- **Critères d'acceptation :** revue de sûreté, tests de non-régression,
  bénéfice mesuré avant adoption.
- **Priorité :** P3 — CP-13.

### E-004 — Comptabilité des en-têtes dans le budget

- **Constat :** le budget compte la charge utile, pas les en-têtes de blocs
  (~32–64 octets par bloc) ; l'empreinte réelle dépasse donc légèrement
  `--heap-bytes`.
- **Proposition :** comptabiliser les en-têtes, ou exposer
  `sp_arena_overhead_bytes()` et documenter l'écart. Décider avant que le
  parser ne multiplie les blocs.
- **Priorité :** P3 — CP-04.

### E-005 — Lecture en flux pour le lexer

- **Constat :** la source entière (≤ 16 MiB) est chargée en mémoire puis
  analysée ; la limite est un plafond dur, pas une propriété du langage.
- **Proposition :** lexer incremental sur un `FILE *` ou un buffer glissant,
  avec la même table de diagnostics ; conserver le buffer complet en option
  (`--dump-ast` et extraits de ligne).
- **Critères d'acceptation :** mêmes sorties pour la suite de fixtures ;
  empreinte mémoire indépendante de la taille du fichier ; erreurs de lecture
  classées comme aujourd'hui.
- **Priorité :** P2 — CP-05.

### E-006 — Diagnostics enrichis

- **Constat :** les diagnostics sont corrects mais minimaux (catégorie,
  position, message). Pas d'extrait de ligne, pas de format machine.
- **Proposition :** extrait de ligne + caret quand la source est disponible ;
  `--error-format=text|json` stable pour l'outillage ; conserver l'invariant
  « une ligne, stderr, pas d'allocation » pour le format texte par défaut.
- **Priorité :** P2 — CP-05.

### E-007 — `--dump-ast` / `--dump-tokens`

- **Constat :** `--dump-ast` est accepté mais renvoie `SP_ERR_UNSUPPORTED`
  (erreur explicite, CP-03) ; aucun dump de tokens.
- **Proposition :** dumps textuels stables (ordre déterministe, ids de nœuds),
  golden tests dédiés ; supprimer l'erreur précoce en CP-06.
- **Priorité :** P2 — CP-06.

### E-008 — CLI : `--`, stdin, multi-fichiers

- **Constat :** `--` n'est pas reconnu (toute option inconnue = usage) ;
  `-` n'est pas un fichier source ; deux fichiers sont refusés.
- **Proposition :** `--` termine les options ; `-` lit stdin (chemin non
  seekable, déjà supporté par `read_stream`) ; documenter la politique
  multi-fichiers (refus explicite ou concaténation, mais pas d'ambiguïté).
- **Priorité :** P2 — CP-13.

### E-009 — Limite de source configurable

- **Constat :** `SP_MAX_SOURCE_BYTES` (16 MiB) est une constante de compilation.
- **Proposition :** `--max-source-bytes=N`, borné par `SIZE_MAX`, défaut
  inchangé ; validé comme les autres options (`sp_parse_size`), testé aux
  bornes. Étendre au besoin aux limites du lexer (`SP_MAX_TOKEN_BYTES`,
  `SP_MAX_TOKENS`) si un test charge un source légitime au-delà.
- **Priorité :** P3 — CP-13.

### E-010 — Test du chemin de lecture non seekable

- **Constat :** `read_seekable` + `read_stream` : le repli flux n'est couvert
  que manuellement (vérifié avec un FIFO lors de la revue CP-03), pas par
  `make test`.
- **Proposition :** fixture FIFO créée par `mkfifo` dans TMPDIR, écrivain dans
  un processus enfant ou thread ; saut explicite si `mkfifo` indisponible.
- **Critères d'acceptation :** test vert sous ASan, aucun blocage (timeout),
  nettoyage garanti du FIFO.
- **Priorité :** P2 — suite CP-03.

### E-011 — LSan/ASan forcés

- **Constat :** sur macOS, LSan n'est pas garanti actif par défaut ; un rapport
  peut passer inaperçu si le runner ne cherche que « TOUT OK » (constaté en
  revue CP-03).
- **Proposition :** `make test-asan` échoue sur toute ligne
  `ERROR: LeakSanitizer`/`runtime error`, force
  `ASAN_OPTIONS=detect_leaks=1` si supporté (ISS-011/RSK-009).
- **Priorité :** P2 — CP-13.

### E-012 — Fuzzing

- **Constat :** aucune cible de fuzzing ; `make fuzz` est un placeholder.
- **Proposition :** cible libFuzzer optionnelle (détection du support), corpus
  initial issu de `tests/`, arène bornée, timeouts ; campagne courte en CI et
  longue manuelle.
- **Priorité :** P1 pour CP-13.

### E-013 — Accélération de l'arithmétique contrôlée

- **Constat :** l'implémentation portable est correcte mais peut coûter cher
  dans les boucles chaudes.
- **Proposition :** `__builtin_*_overflow` derrière détection de capacité,
  mêmes tests et même oracle `__int128` ; benchmark avant/après.
- **Priorité :** P3 — CP-13.

### E-014 — Portabilité de la lecture

- **Constat :** `fseek`/`ftell` supposent un `long` suffisant et un fichier
  régulier seekable ; sans conséquence sous la limite de 16 MiB.
- **Proposition :** si la limite augmente, passer par `fstat` (POSIX) ou une
  API de plateforme, avec repli flux conservé.
- **Priorité :** P3 — CP-13.

### E-015 — Docs ↔ enum

- **Constat :** la table des codes de sortie est dupliquée entre
  `docs/grammar.md` et `SpErrorCode`, protégée seulement par trois
  `_Static_assert`.
- **Proposition :** vérification exhaustive (script de génération ou asserts
  pour chaque entrée) exécutée par `make test`.
- **Priorité :** P3 — CP-14.

### E-016 — Runner de tests

- **Constat :** runners séquentiels, pas de timeout par test, sortie non TAP ;
  les fixtures de `oom_test` sont désormais uniques (mkstemp), mais le runner
  reste séquentiel.
- **Proposition :** TAP, timeout, exécution parallèle sûre, rapport agrégé.
- **Priorité :** P3 — CP-13.

### E-017 — Statistiques d'arène

- **Constat :** impossible d'observer blocs, charge utile, gaspillage
  d'alignement sans instrumenter.
- **Proposition :** `--stats` (blocs, octets demandés/consommés, pics) et
  éventuelle préallocation du premier bloc ; utile pour régler `SP_ARENA_CHUNK`.
- **Priorité :** P3 — CP-09.

### E-018 — Internage en table de hachage

- **Constat :** `sp_intern` fait une recherche linéaire O(n) sur les noms déjà
  internés ; chaque ivar/accès de méthode paiera ce coût, et CP-07/CP-08
  résolvent beaucoup de noms. Le plafond `SP_MAX_INTERNED_NAMES` (65 536) rend
  le pire cas mesurable mais pas dangereux.
- **Proposition :** table ouverte (open addressing) dans l'arène, hachage
  déterministe (FNV-1a ou similaire), rehash à 70 % de charge ; ids stables
  et compatibles avec les objets existants ; comparaison par (bytes, len).
- **Critères d'acceptation :** mêmes ids pour les mêmes noms qu'aujourd'hui,
  tests de collision/rehash, budget d'arène respecté (rehash = nouvel espace,
  ancien conservé), benchmark sur un source à nombreux noms.
- **Priorité :** P2 — CP-07.

### E-019 — Échappements octaux CRuby (`\NNN`)

- **Constat :** `docs/grammar.md` §1 gèle les échappements à `\n`, `\t`, `\\`,
  `\"`, `\0` ; le lexer suit strictement. CRuby interprète en plus `\NNN`
  octal : `"\01"` y vaut l'octet `0x01`, alors que NINA-78 produit NUL + `'1'`
  (2 octets). Divergence assumée (nouvelle LIM-026) qui peut surprendre un
  portage de code Ruby existant.
- **Proposition :** si la grammaire est révisée, décoder `[0-7]{1,3}` en un
  octet (refus au-delà de `\377`), avec tests de bornes et mise à jour de
  `docs/grammar.md` §1 et LIM-026. Sinon, documenter explicitement la
  divergence dans `docs/limitations.md`.
- **Critères d'acceptation :** décision tranchée (support ou refus documenté),
  tests `\0`, `\01`, `\101`, `\777`, et non-régression des échappements
  actuels ; aucune lecture hors buffer pendant le décodage.
- **Priorité :** P3 — CP-13 (aligné sur `docs/limitations.md`).

### E-020 — Eviter la double copie des chaînes token -> `SpString`

- **Constat :** le lexer alloue le contenu décodé d'un `STRING` dans l'arène
  (`token.text`), et le parser CP-06 devra le recopier dans un `SpString`
  (`sp_string_from_bytes`) : deux copies pour chaque littéral, alors que
  l'arène ne libère jamais. Coût mémoire borné (limite de token 1 Mio) mais
  évitable.
- **Proposition :** soit un `sp_string_from_owned_bytes(arena, bytes, len)`
  qui adopte le buffer du token (propriété unique, pas d'alias visible), soit
  faire décoder directement le littéral dans un `SpString` en fin de lexing.
  Interdit : exposer le buffer du token comme `SpString` mutable partagé.
- **Critères d'acceptation :** un seul buffer par littéral, tests ASan
  (aucune double libération, aucune écriture après adoption), aucune API qui
  permette à deux objets de croire posséder le même buffer.
- **Priorité :** P3 — CP-08 (l'AST CP-06 stocke le pointeur d'arène du
  token sans copie ; la conversion en `SpString` n'aura lieu qu'à
  l'évaluation).

### E-021 — Synonymes Ruby `and`/`or`/`not`

- **Constat :** l'EBNF gelée (`docs/grammar.md` §2) n'a pas de production
  pour `and`/`or`/`not` ; le parser CP-06 les refuse donc avec
  `SP_ERR_SYNTAX` (décision ISS-013, LIM-027), alors que CRuby les accepte
  comme versions basse priorité de `&&`/`||`/`!`.
- **Proposition :** si la grammaire est révisée, les traiter comme synonymes
  **basse priorité** (précédence inférieure à `||`/`&&`, comme en Ruby), avec
  matrice de précédence testée (`a || b and c` etc.) et mise à jour de
  `docs/grammar.md` §1-§2 et LIM-027.
- **Critères d'acceptation :** décision tranchée (support ou refus maintenu),
  tests de précédence et de court-circuit, non-régression des opérateurs
  symboliques.
- **Priorité :** P3 — CP-13.

### E-022 — Orchestration du parse derrière `vm.h`

- **Constat :** `CODING_PLAN.md` §3 pose que `vm.h` est le seul header que
  `main.c` inclut pour exécuter un programme. CP-06 fait de `main.c`
  l'orchestrateur (`ast.h` + `parser.h` inclus) ; CP-08 ajouterait `eval.h`.
- **Proposition :** exposer `sp_vm_parse(SpVm *, SpAst *, SpNodeId *)` (et plus
  tard `sp_vm_run`) dans `vm.[ch]`, `main.c` ne gardant que options + diagnostics.
- **Critères d'acceptation :** `main.c` n'inclut que `vm.h` ; les tests CLI
  restent identiques ; aucun cycle d'inclusion (`vm.h` ne dépend pas de `eval.h`
  s'il reste opaque).
- **Priorité :** P2 — CP-07 (avant que l'évaluateur n'élargisse le couplage).

### E-023 — Double lecture des tokens par le scan de pliage `- 2^63`

- **Constat :** le pliage INT64_MIN scanne spéculativement `(` `)` + littéral,
  puis restaure le lexer ; le chemin général relit les mêmes tokens. Les
  allocations de décodage (chaînes/entiers) sont donc doublées dans l'arène
  pour les tokens traversés, et `token_count` est recompté.
- **Proposition :** mémoriser les tokens scannés (petit buffer) ou décider du
  pliage par un vrai lookahead borné (ex. 2 tokens + profondeur de
  parenthèses) sans relire ni réallouer.
- **Critères d'acceptation :** un seul passage du lexer sur les tokens du
  pliage ; tests de pliage existants inchangés ; aucune régression de
  consommation mémoire mesurable sur `account.rb`.
- **Priorité :** P3 — CP-13.

### E-024 — Continuations de ligne Ruby

- **Constat :** la grammaire gelée termine toute instruction et toute clause à
  la fin de ligne ; CRuby accepte `a +\n b`, `[1,\n 2]`, `f(\n 1\n)` et
  l'opérateur en fin de ligne continue l'expression. NINA-78 refuse
  (`SP_ERR_SYNTAX`). Divergence à documenter (LIM-028).
- **Proposition :** si la grammaire est révisée, autoriser la continuation
  quand la ligne se termine par un opérateur binaire, une virgule, `(`, `[` ou
  `=`, avec une règle explicite et testée (pas de continuation après un
  opérande nu).
- **Critères d'acceptation :** décision tranchée, tests des formes acceptées et
  refusées, mise à jour de `docs/grammar.md` §2 et LIM-028.
- **Priorité :** P3 — CP-13.

### E-025 — Profondeur d'AST non bornée pour l'évaluateur

- **Constat :** le parser construit des arbres gauches profonds sans récursion
  (chaîne `1+1+…` de 3 000 termes = AST de profondeur ~3 000 ; 65 536 noeuds
  possibles). `sp_ast_dump` est protégé (troncature à `SP_MAX_SYNTAX_DEPTH`),
  mais l'évaluateur CP-08 sera récursif : sans garde, une expression profonde
  peut déborder la pile C avant toute limite d'appel.
- **Proposition :** compter la profondeur d'évaluation d'expression (budget
  distinct de `max_call_depth` ou partagé), ou aplatir les chaînes binaires en
  boucle ; `SP_ERR_LIMIT` au dépassement.
- **Critères d'acceptation :** évaluation d'une expression de 65 536 noeuds →
  `SP_ERR_LIMIT`, jamais de crash ; test ASan ; pas de régression de
  performance sur les programmes courants.
- **Priorité :** P1 — CP-08 (risque de stack overflow, pas seulement de
  confort).
- **Clôture (CP-08) :** `eval.c` incrémente une profondeur
  d'évaluation (`enter`/`leave`) plafonnée à `SP_EVAL_DEPTH_MAX`
  (`SP_MAX_SYNTAX_DEPTH + 8`) -> `SP_ERR_LIMIT`. La marge est
  nécessaire : l'évaluation ajoute ses propres trames à celles de l'AST
  (instruction englobante + affectation = +2 mesurés), et la borne
  initiale à 512 refusait à l'exécution une expression de profondeur
  511 pourtant acceptée par le resolver (défaut trouvé en revue, test de
  frontière). La borne reste un plafond dur de la récursion C ; elle
  n'est jamais atteinte par un programme accepté au resolver (mutation
  « borne = 512 » -> 2 ECHEC).

### E-026 — Parcours d'expression itératif dans le resolver

- **Constat :** `resolve.c` parcourt l'AST récursivement (contrats, corps,
  collecte des locales) et borne sa profondeur à `SP_MAX_SYNTAX_DEPTH`
  (512). Une chaîne associative gauche de plus de ~512 termes est acceptée
  par le parser (construction itérative) mais refusée à la résolution
  (`SP_ERR_LIMIT`, LIM-029).
- **Proposition :** parcourir les expressions avec une pile explicite
  (tableau de `SpNodeId` alloué dans l'arène, borné par `SP_MAX_NODES`) —
  ou partager le parcours itératif avec l'évaluateur de CP-08 (E-025).
- **Critères d'acceptation :** une chaîne de 65 536 termes produit un
  diagnostic `SP_ERR_LIMIT` **sans** dépasser 512 de profondeur d'AST ;
  aucun stack overflow sous ASan ; pas de régression de performance.
- **Priorité :** P2 — CP-13 (durcissement), en coordination avec E-025.

## Issues de la revue CP-03

| Remarque de revue | Traitement |
|---|---|
| Source non terminée par `\0` | **corrigé** : `total + 1`, test dédié |
| Dépendances d'en-têtes absentes du Makefile | **corrigé** : `-MMD -MP` |
| Porte `check-alloc` absente/inefficace | **corrigé** : cible `make check-alloc` portable, testée dans les deux sens |
| `sp_arena_init` lisait une `_Bool` non initialisée (UBSan) | **corrigé** : init sans lecture |
| Hook `alloc_fail_at` exposé en variable | **corrigé** : API `sp_arena_test_arm` uniquement |
| Suffixe de troncature incohérent avec la doc | **corrigé** : `...` ASCII, doc alignée |
| `meta_cap * 2` non contrôlé | **corrigé** : `sp_checked_mul_size` |
| Forme des erreurs de fichier non documentée | **corrigé** : `docs/grammar.md` §6 |
| Lecture par morceaux coûteuse / double copie | **corrigé** : allocation unique pour fichiers seekable, repli flux sans double copie |
| Relecture silencieuse de la source | **corrigé** : `source_loaded`, `SP_ERR_INTERNAL` explicite |
| Fixtures de test relatives au CWD | **corrigé** : `mkstemp` dans TMPDIR |
| Chemin de repli flux non couvert par les tests | **E-010** |
| LSan non forcé, rapports potentiellement masqués | **E-011** |
| Ligne de diagnostic > 256 octets (préfixe) | **documenté** (seul le message est borné) |

## Issues de la revue CP-04

| Remarque de revue | Traitement |
|---|---|
| `sp_value_equal` lisait des membres d'union non actifs (ARRAY lisait `as.object`/`as.klass`) | **corrigé** : un `case` par tag, un seul membre lu |
| `sp_intern` allouait `len + 1` sans arithmétique contrôlée | **corrigé** : `sp_checked_add_size`, test `SIZE_MAX` |
| `SpIntern` stockait un pointeur d'arène (pointeur périmé si copie/ré-init) | **corrigé** : arène passée à chaque appel, aucun pointeur stocké |
| `sp_string_append` utilisait `memcpy` sur plages chevauchantes (UB) | **corrigé** : `memmove` ; mutant `memcpy` détecté par ASan (`memcpy-param-overlap`, object.c:113) |
| Produits de taille des `memcpy` de croissance non contrôlés | **prouvé statiquement** : `_Static_assert` sur les plafonds de config |
| Limite d'ivars exprimée via `SP_MAX_INTERNED_NAMES` | **corrigé** : constante dédiée `SP_MAX_IVARS` |
| `String#length` / `Array#length` internes absents du ticket | **corrigé** : `sp_string_length`, `sp_array_length` |
| Zéro-initialisation et identité objets/classes non testées | **corrigé** : `test_zero_init`, assertions d'identité dans `value_test` |
| `sp_arena_test_arm(0)` non documenté alors que les tests l'utilisent | **corrigé** : doc `arena.h` |
| Lookup d'internage O(n) | **E-018** |

## Issues de la revue CP-05

| Remarque de revue | Traitement |
|---|---|
| Le décodage allouait avant le contrôle `SP_MAX_TOKENS` (allocation inutile au-delà de la limite) | **corrigé** : contrôle remonté dans `sp_lexer_next`, test `SP_MAX_TOKENS + 1` |
| Le littéral `0` passait une chaîne statique comme `token.text`, contrairement au contrat « dans l'arène » | **corrigé** : magnitude allouée dans l'arène, comme les autres |
| `sp_lexer_next` ne gardait que `l`/`out`/`diag` (lexer non initialisé accepté) | **corrigé** : garde `src`/`arena`/`diag` complets |
| `peek` calculait `pos + ahead` sans arithmétique contrôlée | **corrigé** : comparaison `ahead < len - pos`, sans addition (idem pour le `\` final) |
| Tests : longueurs codées en dur fausses, cas « raw NUL » lisant le terminateur du littéral | **corrigé** : `sizeof(s) - 1`, tableau explicite avec NUL, matrice des 24 opérateurs |
| Couverture manquante : `0x`, chemins OOM, limite de tokens | **corrigé** : tests armés (`sp_arena_test_arm`) et comptage exact `SP_MAX_TOKENS` |
| `tests/README.md` disait les fixtures `errors/` non exécutées ; cible `fuzz:` obsolète | **corrigé** : paragraphe et cible `make fuzz` à jour |
| Échappements octaux `\NNN` CRuby non supportés (divergence) | **E-019** + LIM-026 |
| Double copie du contenu `STRING` (token -> `SpString`) au parser | **E-020** |
| Décodage en deux passes (validation puis copie) : coût linéaire doublé | **assumé** : évite toute allocation partielle sur source invalide, borné par 1 Mio |

## Issues de la revue CP-06

| Remarque de revue | Traitement |
|---|---|
| **Multi-classes refusé** : `program_has_executable` scannait tout l'AST, y compris les corps des méthodes de classes précédentes — `class A … end` puis `class B < A … end` échouait en `SP_ERR_SYNTAX` | **corrigé** : drapeau `saw_exec` posé lors du parsing d'une instruction de niveau programme (O(1), supprime aussi un O(n²)) ; test `test_multi_class_program` (deux classes + hiérarchie) |
| **`super` accepté** comme identifiant ordinaire (la fixture `unsupported_super` ne passait que par accident, à cause du bug multi-classes) alors que `docs/grammar.md` §7 exige `SP_ERR_SYNTAX` | **corrigé** : `name_reserved()` refuse `super` dans les cinq positions de nom (expression, nom de méthode, paramètre, label de contrat, appel pointé) ; test `test_super_reserved` (7 formes) ; §1 de la grammaire complété |
| Position du diagnostic `2^63` : l'erreur pointait le token *suivant* (newline) au lieu du littéral | **corrigé** : `check_pending` rapporte `line/col` du noeud ; test `test_pending_literal_position` (`1:5`, `1:9`) |
| Spans des instructions/classes/méthodes/contrats incluant le newline final | **corrigé** : `finish()` appelé avant `expect_terminator` ; test `test_node_spans` (`x = 1 + 2` → len 9, classe → len 11) |
| `sp_ast_dump` déréférençait `sp_ast_get(...)->next_sibling` sans contrôle NULL | **corrigé** : boucle durcie, arrêt propre sur table incohérente |
| Invariants de compilation implicites (table = `SP_MAX_NODES`, offset uint32) | **corrigé** : deux `_Static_assert` dans `ast.h` |
| Noms de fixtures trompeurs (`syntax_class_in_method_body`, `syntax_method_call_no_name`) | **corrigé** : renommées `syntax_class_after_code`, `syntax_missing_operand` |
| Fixture `assignment_result_target` testait un `def` de niveau programme (refus pour la mauvaise raison) | **corrigé** : enveloppée dans une classe ; elle exerce maintenant la validation de cible `result` |
| Scan spéculatif du pliage `- 2^63` : tokens relus et décodages réalloués | **E-023** (P3, CP-13) |
| `main.c` inclut `ast.h`/`parser.h` alors que `CODING_PLAN.md` §3 veut `vm.h` seul | **E-022** (P2, CP-07) |
| Profondeur d'AST non bornée pour l'évaluateur récursif de CP-08 | **E-025** (P1, CP-08) |
| Continuations de ligne Ruby (`a +\n b`) refusées (grammaire gelée) | **E-024** + LIM-028 |
| `and`/`or`/`not` refusés (déjà tranché) | **E-021** + LIM-027 (ISS-013) |
| Couverture fuzz du dump absente ; borne de table non vérifiée dans le harnais | **corrigé** : `fuzz_parser` dumpe les AST valides vers `/dev/null` et vérifie `node_count <= SP_MAX_NODES` |
| Les tests déréférençaient des noeuds `sp_ast_get` potentiellement NULL : un mutant produisait un SIGSEGV au lieu d'un ECHEC lisible | **corrigé** : helper `nodep()` (noeud factice + ECHEC), 63 accès durcis ; mutants rejoués → échecs propres (M1/M3/M4/M5 : 9 ECHEC, span+1 : 4 ECHEC) |

## Issues de la revue CP-07

| Remarque de revue | Traitement |
|---|---|
| **Arité héritée à travers une redéfinition intermédiaire** : `A.f(n)` avec contrats, `B.f(n)` sans contrat, `D.f(n, m)` était accepté alors que `D` hérite des contrats de `A` (porte de sortie CP-07 point 8 violée) | **corrigé** : `ancestor_contract_arity` cherche la première définition de la chaîne qui porte des contrats, pas seulement l'ancêtre le plus proche ; tests `test_uniqueness_and_inheritance` (cas 2 et 3 niveaux) ; mutant « ancêtre le plus proche » → 5 ECHEC |
| **Faux `SP_ERR_LIMIT` sur des locales légitimes** : la capacité du tableau de locales était déduite du nombre d'enfants directs (`x = (y = (z = …))` en une seule instruction refusé) | **corrigé** : `push_local` à croissance dynamique (doublement borné) ; test `test_nested_assign_locals` (méthode et premier niveau) |
| **`return` accepté dans un bloc de premier niveau** : `walk_block` forçait `in_method = true`, donc `if … return` hors méthode passait | **corrigé** : `in_method` propagé par `walk_block` ; test de flux (`if`/`while` de premier niveau → `SP_ERR_RESOLVE`) ; mutant → 5 ECHEC |
| **`break`/`next` dans un `while` de premier niveau** : refusés par accident (règle « méthode ») alors qu'une boucle suffit | **corrigé** : la condition est le niveau de boucle seul ; cas valide ajouté |
| **Builtins nus** : `puts` / `print` sans parenthèses rejetés en `SP_ERR_NAME` alors que `puts()` passait (ISS-002 : un bare name est un appel zéro argument) | **corrigé** : repli builtin dans la résolution des `NAME` (la méthode utilisateur reste prioritaire) ; test `test_bare_calls` ; mutant → 2 ECHEC |
| **`sp_resolve` publiait un `*out` partiellement rempli** en cas d'échec, contrairement à son contrat `resolve.h` | **corrigé** : construction dans un temporaire, publication après succès ; test `test_out_untouched_on_error` ; mutant → 2 ECHEC |
| Diagnostics `SP_ERR_LIMIT` sans position et message « profondeur dépassée (collecte des locales) » | **corrigé** : position du nœud + message « expression/instruction trop profonde (limite 512) » ; test de profondeur |
| `old(old(...))` et `old(result)` signalés par un message générique trompeur (« clause ensure uniquement ») | **corrigé** : « old imbrique interdit » / « result interdit dans une capture old » (`in_capture`) |
| Message « seuls les paramètres sont accessibles » pour un identifiant interdit dans un **invariant** (aucun paramètre n'existe) | **corrigé** : message neutre (paramètres, self et ivars) |
| Limite statique de profondeur d'expression (512) non documentée | **LIM-029** + **E-026** (parcours itératif, P2/CP-13) |
| Commentaires obsolètes (`next_child(ast, …)`, « l'ancêtre le plus proche décide », doublon de commentaire sur `collect_assigned`) | corrigés |
| `self` et `@ivar` utilisables dans du code de premier niveau (pas de self défini pour CP-08/09) | **remarque** : à trancher en CP-09 (objet principal ou refus explicite) |

### E-027 — Array#[]= : écriture à l'index `length` (append)

- **Constat :** `docs/grammar.md` §3 exige une écriture acceptée pour
  un index normalisé dans `0..length` (`length` ajoute en fin), mais
  `sp_array_set` (CP-04) refuse `index == length` : `a[len] = v`
  produit actuellement `SP_ERR_INDEX` au lieu d'ajouter l'élément.
- **Proposition :** en CP-10 (Array#[]=), implémenter l'append à
  l'index `length` via `sp_array_push` après normalisation, avec les
  mêmes garanties (aucune écriture partielle, `SP_MAX_ARRAY_LEN` ->
  `SP_ERR_LIMIT`).
- **Critères d'acceptation :** `a = []; a[0] = 1` ajoute en fin ;
  `a[1] = v` sur un tableau de longueur 1 ajoute en fin ; index >
  length -> `SP_ERR_INDEX` ; test de borne et ASan verts.
- **Priorité :** P2 — CP-10.
- **Clôture (CP-10) :** `sp_array_set_extend` (object.c) accepte
  `0..len` (`len` ajoute en fin via `sp_array_push`), index négatif
  valide modifie, tout autre index -> `SP_ERR_INDEX` sans écriture
  partielle ; OOM/`SP_MAX_ARRAY_LEN` -> `SP_ERR_OUT_OF_MEMORY`/
  `SP_ERR_LIMIT`. Tests : `builtins_test` (append, append sur vide,
  ivar `@a[@a.length] = v`), `safety_index` (INT64 extremes, OOM),
  golden `arrays_basics` (comparé à CRuby).

### E-031 — `Array#pop(n)` absent

- **Constat :** CRuby `pop(n)` retire les n derniers éléments et
  retourne un tableau ; `pop` n'accepte que 0 argument dans le MVP
  (`SP_ERR_ARITY`).
- **Proposition :** en CP-13, implémenter `pop(n)` (retour tableau,
  croissance/erreurs bornées) ou consigner définitivement le refus.
- **Priorité :** P3 — CP-13.

### E-032 — `String#length`/`size` en octets

- **Constat :** le MVP compte les octets ; CRuby compte les caractères
  UTF-8 (`"é".length` -> 1 en CRuby, 2 ici). La représentation est
  byte-oriented (aucune validation UTF-8), cohérente avec la sortie
  `fwrite`.
- **Proposition :** documenter la divergence (fait, README) ; une
  éventuelle sémantique caractères appartient à CP-14 (hors MVP).
- **Priorité :** P3 — CP-14.

## Suivi CP-07 (implémentation)

Choix d'implémentation notables, à revoir lors de la revue CP-07 :

| Point | Traitement |
|---|---|
| Résolution écrite en place dans l'AST | champ `op` des noeuds recyclé comme `SpResolveKind` (PARAM/LOCAL/CALL/IVAR/CLASS/RESULT/OLD), `ival` porte l'index ou le symbole ; CP-08 lit des références prêtes sans table parallèle |
| Tables croissantes (classes, méthodes, invariants) | doublement contrôlé dans l'arène monotone (copies O(n²) bornées par SP_MAX_NODES, arène 64 Mo par défaut) ; `push_semantic` stocke toujours la nouvelle entrée |
| Références avant entre méthodes d'une classe | passe 1 : placeholders (unicité incluse), passe 2 : corps ; décision ISS-014.4 |
| Parent inconnu/tardif vs CLASS_REF inconnu | RESOLVE pour la déclaration, NAME pour l'expression (ISS-014.1) |
| Arité héritée | première définition ancêtre porteuse de contrats, même au-delà d'une redéfinition sans contrat (ISS-014.5, corrigé en revue) |
| Builtins `puts`/`print` en dur | liste minimale dans resolve.c, complétée en CP-10 (ISS-014.3) |
| `String#+` dans un contrat | indécidable statiquement ; rejet dynamique CP-08/CP-11 (ISS-014.6) |
| Validation des invariants dès CP-07 | pureté + interdits result/old vérifiés à l'enregistrement de la classe (scope vide) ; l'évaluation reste CP-12 |
| Profondeur | le resolver borne sa récursion à SP_MAX_SYNTAX_DEPTH -> SP_ERR_LIMIT (redondant avec le parser, défense E-025) |
| Orchestration derrière vm.h (E-022) | **fermé** : `sp_vm_parse`/`sp_vm_resolve` dans vm.[ch], main.c n'inclut plus que vm.h |
| Fixtures CP-00 hors grammaire | `old_in_require`, `old_of_result`, 7 fixtures tests/contracts mises dans des classes / clauses séparées ; attendus inchangés (ISS-014.7) |
| Mutants resolver | unicité méthode (compteur classe) -> fixture method_duplicate ; push_semantic sans écriture -> tout programme multi-classes échoue ; couverts par resolve_test |

## Suivi CP-06 (implémentation)

Choix d'implémentation notables, à revoir lors de la revue CP-06 :

| Point | Traitement |
|---|---|
| Pliage INT64_MIN avec parenthésage transparent sans backtracking | scan spéculatif après le `-` unaire (parenthèses + littéral 2^63 + fermetures), restauration complète du lexer et du diagnostic si le motif ne colle pas ; chemin général en repli |
| Double contrôle des littéraux 2^63 (assign et niveau binaire) | conservé en défense en profondeur ; mutation « retrait du contrôle d'assign » équivalente (le niveau binaire ancre tout) |
| elsif = if imbriqué | un seul `end` consommé, par le if englobant (paramètre `top`) ; testé par mutation |
| Pas de régions mark/release (E-002) | rejeté : le parser n'alloue aucun scratch (blocs de noeuds chaînés + noms pointant dans la source) |
| Double copie des chaînes (E-020) | ne s'applique pas au parser : l'AST stocke le pointeur d'arène du token ; recopie éventuelle à l'évaluation (E-020 reciblé CP-08) |
| `--dump-ast` sur stdout | borné par `SP_MAX_NODES` lignes ; test de fumée golden |

## Processus

1. Toute nouvelle remarque de revue produit une entrée (ou une correction
   immédiate) : pas de remarque orale perdue.
2. Une entrée `fait` doit citer le ou les tests qui la couvrent.
3. `make test` doit rester indépendant de Python et CRuby ; une amélioration qui
   introduit une dépendance outillage doit fournir une cible optionnelle.

## Issues de la revue CP-08

| Remarque de revue | Traitement |
|---|---|
| **Fausse limite de profondeur à l'exécution** : une expression de profondeur 511 (`x = 1 + 1 + …`, 511 termes) est acceptée par le resolver mais refusée par le garde d'évaluation (`profondeur d'evaluation depassee, limite 512`) : l'évaluation ajoute 2 trames (instruction + affectation) à la profondeur de l'AST | **corrigé** : `SP_EVAL_DEPTH_MAX = SP_MAX_SYNTAX_DEPTH + 8` (marge documentée) ; test de frontière (511 s'exécute, 512 est refusé au resolver) ; mutant « borne 512 » → 2 ECHEC |
| **Incohérence `SP_ERR_IO` dans `main.c`** : sur échec d'exécution, un `fflush` en erreur remplaçait le code de sortie par `SP_ERR_IO` alors que le diagnostic imprimé restait l'erreur d'origine (`sp_vm_set_error` est ignoré, première erreur gagne) | **corrigé** : sur échec, le code reste celui du diagnostic et `fflush` est best-effort ; `SP_ERR_IO` n'est décidé que sur un programme réussi |
| **Internage du self principal** : un échec de `sp_intern` (plafond de noms internés atteint) était classé `SP_ERR_OUT_OF_MEMORY` | **corrigé** : plafond → `SP_ERR_LIMIT`, sinon OOM ; défense `eval.h` : `diag` vierge exigé, rien n'est exécuté/alloué sinon (test sur `sp_arena_alloc_count`, mutant → 2 ECHEC) |
| **Ordre d'évaluation `a[i] += v`** : l'index n'était testé qu'une fois pour `=` ; la double évaluation (mutation) passait inaperçue | **corrigé** : test `ordre index une fois opassign` (index à effet de bord) ; mutant « index réévalué avant écriture » → 2 ECHEC |
| Gardes défensifs manquants : `IVAR_REF` non marquée par le resolver, `sp_vm_run` avec un noeud programme incohérent | **corrigé** : vérification `op == SP_RSLT_IVAR` (non observable via programme valide, le resolver marque toujours) ; `sp_vm_run` refuse un noeud différent de `prog->program_node` (`SP_ERR_INTERNAL`) + test d'intégration `vm_test` |
| Message « pas d'inspection textuelle (CP-10) » pour une **classe** | corrigé : « CP-09/CP-10 » |
| Sémantique des valeurs (arithmétique Ruby, vérité, court-circuit, ordre d'index, alias) peu couverte par les tests unitaires | **ajouté** : `test_value_semantics` (~30 assertions par pattern « erreur si faux »), OOM en boucle allouante, builtin refusant un tableau/objet ; **fixtures golden comparées à CRuby** : 6/6 identiques |

## Issues de la revue CP-09

| Remarque de revue | Traitement |
|---|---|
| **Collision de slots paramètres/locales (critique, silencieuse)** : les locales étaient indexées depuis 0 comme les paramètres ; `def f(x); y = 7; x + y; end` retournait **14** au lieu de 8 (`y` écrasait `x`), `f(a,b){c=100; a+b+c}` retournait 202 au lieu de 103 | **corrigé** : `SpScope.local_offset` (= `param_count`), `scope_find` décale les locales après les paramètres ; slot layout documenté (`env.h`) ; tests (`param non ecrase par locale`, `deux params + locale`, `locales multiples`, `accumulateur local`), test resolver (`test_local_slots_after_params`, ival local = 2), golden `cls_params` comparé à CRuby ; mutant offset=0 → 5 ECHEC (class) + 2 ECHEC (resolve) |
| **Réaffectation d'un paramètre** : `x = x + 1` (légal en Ruby : un paramètre est une locale) produisait `SP_ERR_INTERNAL: cible d'affectation inattendue` | **corrigé** : la cible d'affectation accepte `SP_RSLT_PARAM` comme `SP_RSLT_LOCAL` (même slot) ; tests `param reassigne`, `param opassign` ; mutant → 3 ECHEC |
| **Diagnostics d'arité/profondeur positionnés sur la définition** : `a.f()` avec `def f(x)` signalait la ligne du `def`, pas l'appel | **corrigé** : `call_method` reçoit le noeud d'appel et pointe l'appel (repli sur la définition pour `new`/interne) |
| Message de méthode inconnue sans la classe du récepteur | corrigé : « … pour un objet de classe A » |
| `eval_class_new` dupliquait l'évaluation des arguments (`eval_args`) | corrigé : réutilise `eval_args` |
| Sondes : dispatch (surcharge, héritage 3 niveaux, self/enfant, `self.m()`), frames (récursion, locales, réassignation), `new` (init hérité/surchargé, valeur ignorée, échec constructeur), erreurs (nom/arité/initialize explicite), self switches imbriqués, alias d'objet, chaînes d'appels — **comparées à CRuby** sur 8 programmes, tous identiques sauf `@a[len] = v` (E-027, CP-10) et `def next` (mot réservé, grammar.md) | conformes |
| Limitation assumée : appel bare vers une méthode d'un descendant refusé au resolver (contrôle statique CP-07) | **E-029** (P3, CP-13) |
| Performance : `class_index_of` + internage par appel en linéaire | **E-030** (P3, CP-13) |

## Issues de la revue CP-11

| Remarque de revue | Traitement |
|---|---|
| **Préconditions héritées ignorées** : un groupe VIDE (classe redéfinissant la méthode sans `require`) était vacuement vrai et court-circuitait l'OR ; `Parent#f` avec `require x > 0`, `Child#f` sans `require` acceptait `f(-1)` (exit 0). Idem parent sans require + enfant avec require (le groupe enfant n'était jamais évalué) | **corrigé** : `set.count == 0` -> true ; les groupes vides sont **sautés** (ni vrais ni faux) ; un groupe non vide vrai court-circuite toujours les suivants. Tests : `inherit parent require + enfant sans require`, `inherit grand-parent require`, `inherit parent sans require`, `inherit enfant sans require valide` ; fixture `inherit_pre_override_no_require` |
| **`old("abc")` -> segfault (exit 139)** : les littéraux chaîne de contrat étaient des `SpString` **sur la pile** de `contract_expr` ; une valeur capturée par `old` pointait sur une structure morte, lue par la postcondition (ASan : `stack-use-after-return` dans `sp_string_equal`, aussi pour `"a" == "a"`) | **corrigé** : table `SpString` stable préparée une fois par programme (`sp_contract_prepare`), un slot par noeud STR_LIT de clause, octets = texte de l'AST (aucune copie, aucune allocation par appel) ; `--contracts=off` ne paie pas la table. Preuves : ASan `detect_stack_use_after_return=1` sur captures et comparaisons de littéraux ; tests `old chaine litterale`, `old chaine litterale length`, `pre litteraux compares` ; fixture `old_literal` ; mutant « table non remplie » tué (3 unités + 4 golden) |
| Collecte de clauses : `sp_ast_get(...)->next_sibling` déréférençait un pointeur non vérifié (table corrompue = crash au lieu de `SP_ERR_INTERNAL`) | **corrigé** : boucles avec vérification ; bornes défensives sur les deux parcours de chaîne (cycle impossible par le resolver, mais aucun bouclage/débordement possible) |
| Coût par appel : 3 tableaux arène + parcours O(classes) même sans aucun contrat | **assumé/documenté -> E-033** (P3, CP-13, précalcul des listes effectives) ; mesuré : ~95 o/appel (frame, base CP-09) + ~24 o/appel avec contrats + ~8 o/appel avec `old` ; cohérent avec l'arène monotone (frames déjà alloués par appel) |
| `docs/contracts.md` §2 liste `String#+` comme interdit statiquement ; le resolver ne peut pas typer les opérandes, le refus est donc **runtime** (`SP_ERR_UNSUPPORTED`, jamais d'exécution partielle) | divergence de précision assumée, notée ici ; pas de modification du document gelé |
| `SpEvalLimits` partiellement initialisé (booléen indéterminé) : UBSan `load of value ... not a valid value for type 'bool'` dans plusieurs tests après ajout de `contracts_disabled` | **corrigé** : `SpEvalLimits x = {0}` partout dans les tests + note d'API dans `eval.h` (initialisation complète obligatoire) |
| Sondes conformes | vérité Ruby (`0` vrai), court-circuit `&&`/`||` dans une clause, erreurs propagées (division par zéro, overflow, `length` sur nil -> TYPE), `old` superficiel (référence) et scalaire, `old` par frame en récursion, `old` agrégé dans l'héritage, `old`/`result` interdits hors contexte (RESOLVE), `--contracts=off` valide toujours la syntaxe, échec de précondition d'`initialize` via `new` (objet jamais publié), appels bare et `self.helper` soumis aux contrats, ordre des diagnostics (clause + appel) |

## Suivi CP-14 (audit final et gel du MVP)

| Point du ticket | Résultat |
|---|---|
| 1. Audit memcpy/memset/snprintf/accès tableau/conversions | 39 sites revus : memset = init struct complet ; memcpy/memmove à croissance bornés par checked.h (object.c, resolve.c, vm.c, ast.c) ; label[32] tronqué proprement (contract.c x2) ; snprintf int64 avec garde n<0/>=sizeof (builtins.c) ; vsnprintf diag avec truncated flag (diag.c) ; 133 casts revus, tous gardés (index bornes avant cast) |
| 2. switch SpValueTag + dispatch builtins | value.c/builtins.c : case par tag + default -> false/INTERNAL ; table unique {name, recv, min/max_arity, fn}, arité vérifiée avant fn (builtins.c:300) ; dispatch SP_BUILTIN_NONE -> SP_ERR_NAME, ARITY -> erreur positionnée |
| 3. sorties de call_method | revu : arité -> profondeur x2 -> frame (OOM) -> liaison params -> frontière -> invariant entrée -> pré -> old -> corps -> restauration frame/depth -> break/next interne -> post -> invariant sortie ; chaque sortie restaure depth/frame/call_depth |
| 4. diagnostics sans allocation | diag.c : tampon fixe 256 o, vsnprintf, truncated, première erreur gagne ; aucun appel arène |
| 5. fichiers fermés / vm_destroy partout | vm.c : un seul fopen, fclose sur tous les chemins (y compris fclose en erreur) ; fread arrêté sur lecture partielle (corrigé en revue consolidée) ; main.c : sp_vm_destroy sur chaque return, double destroy idempotent, fflush vérifié, diag imprimé avant destroy |
| 6. fixtures relues | 110 .rb / 106 .expect, appariement vérifié (5 errors/*.rb sans .expect sont des checks CLI directs dans run_golden.sh) ; footers stderr-pattern présents partout ; NUL volontaire unique (lex_raw_nul_string.rb) |
| 7. checklist DISCOVERY §13 | 11/11 cochés avec preuve exécutable (test-compilers, grep CRuby, docs, 30 fixtures contrats, bornes, oom_inject, LSan, fuzz, account 150/40/13, README arène sans GC) |
| 8. limitations.md + account.rb | présents et à jour (LIM-001..029 tracés en §7) |
| clang --analyze global | 0 alerte réelle (4 faux positifs errno/fgets en test) |
| Correctifs CP-14 | README : état CP-13 + mention explicite « pas de GC -> scripts de durée bornée » ; DISCOVERY §13 cochée ; issues.md déjà à jour |
| Portes | `make clean && make test` 23 x TOUT OK + golden + check-alloc ; `test-asan` 0 ; `make fuzz` TOUT OK ; `test-compilers` TOUT OK ; account 150/40 exit 13 |

## Revue consolidée CP-01 -> CP-13 (audit final transverse)

| Remarque | Traitement |
|---|---|
| `clang --analyze` sur tout `src/` + tests : 23 alertes initiales | **réduit à 0 réelle** (4 faux positifs `errno` après `fgets` en test, non lus) |
| `src/vm.c` `read_seekable` : boucle `fread` pouvait retenter une lecture après EOF/erreur -> position de flux indéterminée (C17 7.21.8.1) | **corrigé** : arrêt sur lecture partielle (`got < request`), test `ferror` après boucle |
| `src/lexer.c` passe 2 des chaînes : `(void)decode_escape(...)` ignorait le statut pourtant garanti par la passe 1 -> octet non initialisé si tables incohérentes | **corrigé** : échec -> `SP_ERR_INTERNAL`, jamais de valeur par défaut |
| `src/eval.c` : 14 `SpValue` locales non initialisées (INDEX/UNARY/binaire/op-assign/array-lit/assign) ; l'analyseur les marquait lisibles sur chemins d'erreur | **corrigé** : init `sp_value_nil()` systématique |
| `src/contract.c` `collect_clauses` : écriture `clauses[w++]` avec `clauses == NULL` quand `total == 0` (chemin théorique) | **corrigé** : garde `total > 0` explicite sur la boucle de copie |
| Harnais de test : `ASSERT_TRUE` compte mais ne stoppe pas -> déréférencements après échec d'init (object_test, parser_test memcmp, resolve_test `rp` non init, diag_test/oom_test `tmpfile`/`fopen`/`access`, fuzz `ftell` négatif) | **corrigé** : gardes `if (... == NULL) { fail; return/continue; }`, `memset(&rp,0,...)`, `ftell < 0` refusé |
| README obsolète : « invariants pas encore vérifiés (CP-12) » dans la section CP-09 alors que CP-12 est livré | **corrigé** : section « Hors MVP » ne contient plus les invariants |
| `issues.md` : en-tête « aucune implémentation C n'existe encore » et ISS-011 « à fermer en CP-13 » obsolètes | **corrigé** : état réel, ISS-011 traité, checklist cochée |
| `docs/limitations.md` : LIM-001..LIM-029 non tracés (checklist issues.md) | **corrigé** : §7 table de correspondance LIM -> section |
| Sondes sémantiques rejouées : division/modulo Ruby (-4/1/-4/-1), INT64_MIN unaire OK mais `/ -1` et `% -1` -> exit 11, court-circuit, break/next, égalité identité, String/Array builtins, précondition sans effet de bord, old, frontière invariant interne/externe, --contracts=off, classe après code, doublon, parent inconnu, break hors boucle, old dans require | conformes |
| Cohérence docs : exit codes grammar.md == enum+1 (`sp_exit_code`) == probes CLI (usage 2, etc.) ; commandes README == cibles Makefile ; chiffres limitations == config.h ; toutes les fixtures référencées existent ; tous les `.expect` ont le footer `stderr-pattern:` ; E-001..E-033 tous présents | conformes |
| NUL scan : seul `tests/errors/lex_raw_nul_string.rb` contient un NUL (volontaire, fixture de refus) | conforme |
| Portes rejouées après correctifs : `make clean && make test` 23 x TOUT OK + golden + check-alloc ; `make test-asan` 0 finding ; `account.rb` 150/40/exit 13 | conformes |

## Issues de la revue CP-13

| Remarque de revue | Traitement |
|---|---|
| **Sonde libFuzzer fausse** : `have_libfuzzer` compilait un `int main(void)` avec `-fsanitize=fuzzer` ; quand le runtime EST présent, libFuzzer fournit aussi un main -> échec de link par symbole dupliqué, donc le mode libFuzzer n'aurait JAMAIS été sélectionné (faux négatif silencieux) | **corrigé** : sonde sans main utilisateur (`LLVMFuzzerTestOneInput` seul) ; le repli n'est choisi que si le runtime/link échoue réellement |
| **Replay parser inexistant** : `run_fuzz.sh` passait le corpus à `fuzz_parser` dont le `main(void)` ignorait argv — le corpus n'était jamais parsé en mode repli (seule la suite interne tournait) | **corrigé** : mode fichier ajouté (`run_file`) : parse + resolve complets, init en échec accepté seulement s'il est diagnostiqué (ex. `soup_lexer.bin` rejeté au premier token) |
| **`test-compilers` malhonnête** : sur macOS `gcc` est un shim Apple clang ; la cible annonçait « gcc/clang » en rejouant clang deux fois | **corrigé** : détection d'un vrai GCC (`gcc-14`…`gcc-11`), note explicite si absent, message final listant les compilateurs réellement testés |
| **Troncature `snprintf` dans `fuzz_eval`** : `off += snprintf(...)` puis `sizeof(buf) - off` ; un gabarit futur dépassant 2048 octets aurait fait déborder la taille (sous-évaluation size_t) | **corrigé** : `appendf` avec `vsnprintf` contrôlé (échec = tour abandonné, jamais d'écriture hors tampon) |
| **Violations de harnais invisibles sous libFuzzer** : `ASSERT_TRUE` incrémentait un compteur que libFuzzer ignore | **corrigé** : sous `SP_LIBFUZZER`, toute incohérence de diagnostic/échec silencieux fait `abort()` (devient un crash + artefact) ; contrôles ajoutés aux entrées lexer (échec sans diag, non-progrès) et parser (succès sans programme, résolution sans diag) |
| **Artefacts de crash dans le dépôt** : `libFuzzer` écrit `crash-*` dans le CWD par défaut | **corrigé** : `-artifact_prefix="$BUILD/artifacts/"` |
| **Duplication de `LIB_SRC`** dans `run_fuzz.sh` (dérive silencieuse si un fichier source est ajouté) | **corrigé** : cible `make -s print-lib-src`, le script consomme la liste du Makefile |
| **Corpus `strings.rb` invalide** : utilisait `String#[]`, non supporté au MVP — la graine n'exerçait pas le chemin succès | **corrigé** : longueur/égalité/concaténation ; nouvelle fixture golden `strings_nul` (point 4 du plan : NUL embarqué via `\0`, longueur 3, égalité avec octet 0, concaténation) |
| Sondes : `make test` 23 x TOUT OK, `make test-asan` 0 finding, `sh tests/run_fuzz.sh` TOUT OK (repli), `make test-compilers` TOUT OK (note GCC absent) | conformes |
| Mutations : (M1) `sp_arena_test_arm` neutralisé -> `safety_oom_inject` échoue (3) ; (M2) `sp_eval_program` échoue sans diagnostic -> `safety_fuzz_eval` échoue (2003) — prouve que le harnais atteint bien l'évaluation ; (M3) `malloc` planté dans `src/diag.c` -> `check-alloc` échoue ; (M4) harnais lexer en échec -> `run_fuzz.sh` échoue (`RUN FUZZ : ECHEC`) | 4/4 tuées |
| Chemins d'erreur : `sp_vm_read_file` ouvre UNE fois et `fclose` sur tous les chemins (échec de lecture, fallback non seekable, fermeture en erreur) ; double destroy sans LSan (oom_test) | conformes |
| `docs/limitations.md` : valeurs vérifiées contre `config.h`/`src` (16 MiB source, 1 MiB/token, 4 194 304 tokens, 65 536 nœuds, profondeur 512, heap 64 MiB, pas illimité, profondeur d'appel 2048, ivars 65 536, chaîne = source, tableau 4 194 304, eval depth 520) ; `gcc` shim documenté | conformes |

## Suivi CP-13 (implémentation)

| Élément | Détail |
|---|---|
| fuzz_eval | `tests/fuzz/fuzz_eval.c` : fuzz du pipeline COMPLET (lexing -> parsing -> résolution -> évaluation) ; soupes de fragments (syntaxe/résolution invalides) + programmes valides générés (classes, contrats, tableaux, chaînes, récursion bornée) ; chaque entrée tourne contrats ON puis OFF ; tout échec doit porter un code valide + message non vide, jamais un succès et une erreur à la fois |
| libFuzzer (E-012) | entrées `LLVMFuzzerTestOneInput` ajoutées aux trois harnais sous `-DSP_LIBFUZZER` ; `tests/run_fuzz.sh` compile en mode libFuzzer + ASan/UBSan si le runtime est disponible, sinon REPLI DÉTERMINISTE (rejeu du corpus sous ASan/UBSan) — sur CommandLineTools macOS sans `libclang_rt.fuzzer_osx.a`, le repli est la voie de fait |
| Corpus | `tests/fuzz/corpus/` : programmes valides (account, invariants, arrays, strings, limits) + 4 soupes binaires (contrats, lexer, mots-clés, extrêmes) ; tout crash/OOB/fuite = échec |
| OOM injecté | `tests/safety/oom_inject_test.c` : scénario court (classes + contrats + tableaux + chaînes), `sp_arena_test_arm(n)` pour n = 1..N (N = nb d'allocations du run propre) : chaque injection produit soit un échec DIAGNOSTIQUÉ (code valide, message non vide — jamais silencieux), soit un succès au-delà du dernier point |
| check-alloc étendu | grep ajoute `asprintf`/`open_memstream` à la liste interdite hors arena.c |
| Multi-compilateurs | `make test-compilers` : gcc/clang x debug/release, `-Werror`, tout (lib + CLI + tests) compilé et testé dans chaque configuration |
| Limites documentées | `docs/limitations.md` : divergences Ruby volontaires (renvois E-0xx), tableau des limites de ressources (défauts, CLI, erreurs), modèle memory safety, fuzzing/sanitizers, coût P3 assumé, hors périmètre MVP |
| NUL embarqué | fixture golden `strings_nul` : `"a\0b"` -> length 3, égalité avec octet 0, concaténation 4 ; aucun strlen implicite (`fwrite` avec longueur) |
| Portes | `make clean && make test` : 23 x TOUT OK + golden + check-alloc + safety_oom_inject + safety_fuzz_eval ; `make test-asan` : 0 finding ; `sh tests/run_fuzz.sh` : TOUT OK (repli, runtime libFuzzer absent de CommandLineTools) ; `make test-compilers` : TOUT OK (clang seul, GCC réel absent) ; `examples/account.rb` : 150, 40, exit 13 |

## Issues de la revue CP-12

| Remarque de revue | Traitement |
|---|---|
| Sondes sémantiques : aucune divergence trouvée (portes CP-12, ordre parent -> enfant sur 40 classes, `self.helper`, récursion, autre objet, restauration, constructeur hérité, `return` dans `initialize`, littéraux chaîne, erreurs propagées, `--contracts=off`) | conforme, aucune correction de sémantique nécessaire |
| Bornes défensives : `prog->invariants[kl->invariant_first + m]` indexait sans vérifier la tranche (`SpClassInfo` corrompu = lecture hors table) et `real_class` n'était pas validé dans `sp_contract_check_invariant` | **corrigé** : validation `real_class`, contrôle `invariant_first/count` contre `prog->invariant_count` -> `SP_ERR_INTERNAL` (jamais d'OOB) |
| Porte « `account.deposit(50)` affiche `150` » : le check CLI ne testait que la présence de `40` (une sortie `150` fausse ou une ligne parasite passait) | **corrigé** : le check compare la sortie **exacte** `150\n40`, exige exit 13 et `SP_ERR_PRECONDITION: precondition 'sufficient_funds'` |
| Couverture : ordre parent -> enfant non verrouillé quand parent ET enfant sont faux ; `self.helper` seulement en unité ; `return` dans `initialize` et invariants sous `--contracts=off` sans test | **ajouté** : fixture `inherit_invariant_order` (motif `parent_holds`), fixture `boundary_self_helper`, tests unitaires `return explicite dans initialize ignore` / `return explicite cassant invariant` / contrat off invariant |
| Coût : un tableau arène par vérification de frontière | mesuré : ~8 o par vérification (chaîne de 1 classe), 2 vérifications par appel frontière (~16 o/appel) ; aucune allocation quand la chaîne n'a pas d'invariant ; suivi **E-033** étendu (P3, CP-13) |
| `docs/contracts.md` §4 : `initialize` explicite -> `SP_ERR_UNSUPPORTED` ; le code renvoie `SP_ERR_RESOLVE` (bare) / `SP_ERR_NAME` (récepteur explicite) depuis CP-09 | divergence de précision préexistante, comportement enregistré (suivi CP-09) ; document gelé inchangé |
| Vérification d'entrée de frontière non atteignable par un programme valide (tout état au repos a franchi une frontière contrôlée) | conservée : exigée par `docs/contracts.md` §4 ; joue le rôle de défense si une future construction contournait une frontière |
| « Aucune opération de contrat ne modifie l'objet » | vérifié : clauses et invariants passent par `contract_expr` (liste blanche, aucune affectation/appel utilisateur) ; seule allocation = tableaux de collecte/chaîne (arène), jamais l'état de l'objet |
| Mutations (complément) : frontière toujours externe tue aussi `boundary_self_helper` ; invariant parent ignoré tue aussi `inherit_invariant_order` | 4/4 mutants initiaux toujours tués, nouvelles fixtures incluses |

## Suivi CP-12 (implémentation)

| Élément | Détail |
|---|---|
| Invariants exécutés | `sp_contract_check_invariant` (contract.c) : AND racine -> enfant (chaîne parcourue récepteur -> racine puis évaluée à l'envers), clauses en ordre source par classe, court-circuit au premier faux ; diagnostic `SP_ERR_INVARIANT` (exit 15) sur la clause, citant label + classe propriétaire + position d'appel ; `cx.frame = NULL` (aucun paramètre autorisé par le resolver) |
| Frontière dynamique | calculée UNE fois par `call_method` : aucune frame active (`saved` -> `caller`) ne sert le même objet ; réutilisée à l'entrée (avant précondition) et à la sortie (après postcondition) ; échec de précondition => pas de vérification de sortie |
| Constructeur | `call_method(..., in_ctor = true)` depuis `eval_class_new` : aucun invariant pendant `initialize` ; `eval_class_new` vérifie l'invariant après le retour (postconditions d'`initialize` déjà évaluées), et aussi sans `initialize` ; échec => objet jamais publié ; diagnostic positionné sur l'appel `new` |
| Table de littéraux | `sp_contract_prepare` étendue aux clauses `invariant` (prog->invariants) : `old`-free mais `"a" == @s` sûr (mêmes SpString stables) |
| Tests | 13 tests unitaires CP-12 (`test_invariants` dans contract_test) ; 7 fixtures golden (`invariant_boundary_external/helper`, `invariant_ctor_fail`, `invariant_restore`, `inherit_invariant_parent/and`, `boundary_object_call`) toutes branchées dans `run_golden.sh` |
| Coût | un tableau arène (chaîne de classes) PAR vérification de frontière (2 par appel frontière) — même famille qu'E-033 ; précalcul possible en CP-13 |
| Mutations | 4/4 tuées : frontière toujours externe (4 unités + 7 golden), pas de vérification de sortie (6 + 10), invariant de sortie du constructeur sauté (2 + 3), invariant parent ignoré (7 + 12) |
| Portes | `make clean && make test` : 21 x TOUT OK + golden + check-alloc ; `make test-asan` : 0 finding ; `examples/account.rb` : 150, 40, exit 13 `sufficient_funds` (invariant `balance_not_negative` actif) |

## Suivi CP-11 (implémentation)

Choix d'implémentation notables :

| Point | Traitement |
|---|---|
| `eval_contract_expr` séparé de l'évaluateur général (CP-11 point 1) | `contract.c` : évaluateur dédié (`contract_expr`) à liste blanche exacte (littéraux, self, param, @ivar, result, old, opérateurs, `length`/`size`) ; toute autre construction = `SP_ERR_INTERNAL` (le resolver garantit l'impossibilité) |
| **Aucune allocation dans une clause** (docs/contracts.md §2) | littéraux chaîne servis par une table `SpString` **stable préparée une fois par programme** (`sp_contract_prepare`, octets = texte de l'AST, index dans `n->ival`) ; seules allocations : cette table (une fois), le cache `old` et les tableaux de collecte (hors clause) |
| Héritage : collecte par chaîne réelle | `collect_clauses` parcourt la chaîne de la classe du récepteur, groupes ancêtre -> enfant (une borne de groupe par classe définissante) ; `require` OR entre groupes (premier groupe vrai gagne, suivants NON évalués), AND interne ; `ensure` AND partout |
| Précondition fausse -> corps jamais exécuté | vérification dans `call_method` après liaison des paramètres, avant toute instruction ; `SP_ERR_PRECONDITION` positionné sur la clause, message = label (ou position source), méthode, appel |
| Captures `old` | comptage des noeuds OLD des postconditions effectives, cache alloué dans l'arène, évaluation avide en ordre source (parent puis enfant), UNE fois par occurrence (index posé dans `n->ival`, libre pour `SP_RSLT_OLD`) ; cache par frame effectif (récursion indépendante, vérifié par test) |
| `result` | valeur de retour normalisée (explicite via `return` ou implicite) évaluée dans les postconditions après le corps ; erreur dans le corps -> pas de postcondition |
| Erreur ≠ échec | une erreur dans une clause (division par zéro, overflow, type) propage avec son propre code (testé : `SP_ERR_DIVIDE_BY_ZERO`), court-circuit `&&`/`||` respecté |
| `--contracts=off` | `SpEvalLimits.contracts_disabled` (défaut false) ; désactive require/ensure/captures old, jamais les contrôles mémoire (testé : `x + nil` reste `SP_ERR_TYPE`) ; le resolver valide toujours la syntaxe |
| Contrats et `max_steps` | les clauses de contrat ne consomment pas de pas d'évaluation (pures, bornées par l'AST : <= SP_MAX_NODES noeuds, profondeur <= SP_MAX_SYNTAX_DEPTH + garde 8) ; assumé, à reconsidérer si un besoin de bornage fin apparaît |
| Diagnostics | position = clause (position source, label ou non) ; message cite label, méthode et `appel ligne X:Y` ; vérité Ruby (`0` vrai, testé) |
| Fixtures | `tests/contracts/` (pré/post/old/result/héritage + fixtures CP-07 déjà posées) branchées dans `run_golden.sh` ; `invariant_*` laissées pour CP-12 ; `--contracts=off` vérifié par check CLI dédié (`tests/errors/contracts_off.rb`) |
| `examples/account.rb` | comportement final CP-11 : `150`, `40`, puis `SP_ERR_PRECONDITION sufficient_funds` (exit 13, solde inchangé 40) — golden CLI mis à jour ; les invariants (CP-12) complèteront le tableau |

Revue (mutation) CP-11 — 11/11 mutants tués : OR de groupes non court-circuité (crash + golden), précondition ignorée (9+17), postcondition ignorée (7+8), old non capturé (9+9), index de capture écrasé (8+7), result->nil (13+26), vérité inversée (25+44), --contracts=off ignoré (2+4), diagnostic déplacé (3, unité), ordre d'héritage inversé (2+4), old évalué après le corps (9+9).

## Issues de la revue CP-10

| Remarque de revue | Traitement |
|---|---|
| **Entrées de table inatteignables** : `[]`/`[]=` (String et Array) étaient annoncées comme refus explicites mais la grammaire refuse un opérateur après `.` (`.`, puis `[` -> `SP_ERR_SYNTAX`) ; aucun test ne pouvait les exercer (mutant survivant), et le message « utilisez a[i] » n'était jamais émis | **corrigé** : entrées supprimées ; commentaire de table et `builtins.h` expliquent que `a[i]`/`a[i] = v` passent par `eval_index_read`/`eval_index_write` ; `Array#each` (seule entrée non supportée réellement atteignable) conservée et vérifiée par golden sur le message |
| **`puts`/`print` d'un tableau sans position** : `/fichier: SP_ERR_UNSUPPORTED` (line/col 0) alors que tous les autres builtins positionnent | **corrigé** : `write_value` reçoit `line`/`col` du contexte ; test `puts tableau` vérifie `line == 2`, `col == 1` |
| **Message trompeur** : `[1] + [2]` ou `objet + objet` -> `SP_ERR_TYPE: entier attendu pour cette operation` | **corrigé** : opérandes ARRAY/OBJECT/CLASS -> `SP_ERR_UNSUPPORTED` « operation arithmetique non supportee pour ce type » ; `nil`/booléen restent `SP_ERR_TYPE` ; tests `array plus tableau`, `array fois entier`, `objet plus objet` |
| Divergence CRuby : `push` mono-argument, alors que CRuby est variadique (`a.push(1,2,3)` -> `SP_ERR_ARITY`) | **corrigé** : `push(*valeurs)` (min 1, max illimité) ; tests `array push variadique`/`cumul`, golden `arrays_basics` étendu et **identique à CRuby** ; arité 0 refusée avant la fn (message « au moins 1 argument(s) ») |
| Divergence CRuby : `length`/`size` en octets (CRuby : caractères) | assumée et documentée (README) -> **E-032** (P3, CP-14) ; les goldens restent ASCII |
| Divergence CRuby : `pop(n)` absent | assumée et documentée (README) -> **E-031** (P3, CP-13) |
| Sondes : `a[0,1]`/`a[]`/`a.[](0)`/`a.[]=(0,2)`/`a[0] = 1,2` refusés au parser ; index négatifs, append sur vide, `a[-1] = v`, `a[a.length] = v`, `@a[@a.length] = v`, imbrication `a[0][1] = v` et `+=`, alias de tableaux/ivars, `push` chaîné, ordre récepteur/index/valeur (`a[(i+=1)] = (i+=10)` -> i=11 comme CRuby), `--max-steps` avec push, OOM push, concat avec `\0` (sortie octet-exacte vérifiée par `od`), limite 16 MiB (`SP_ERR_LIMIT` avec arène large, OOM sinon), `String#length` après concat, méthodes utilisateur homonymes `length`/`push` | conformes (comparaison CRuby sur les programmes valides) |

## Suivi CP-10 (implémentation)

Choix d'implémentation notables :

| Point | Traitement |
|---|---|
| Table unique `{name, récepteur, min_arity, max_arity, fn}` (CP-10 point 1) | `builtins.c` : `k_builtins` couvre `puts`/`print` (0..illimité) et les méthodes de String/Array ; `sp_builtin_dispatch` retourne un tri-statut (NONE/ARITY/DONE) ; `sp_builtin_exists` (resolver) conservé comme wrapper |
| **Arité refusée AVANT tout appel de fn** (porte de sortie) | vérification dans `sp_builtin_dispatch` avant `b->fn` et avant l'entrée `unsupported_msg` ; diag `SP_ERR_ARITY` positionné sur l'appel (line/col du noeud) ; mutant « gate retiré » -> crash UB (fn lit `args[0]` sur argc=0) = tué |
| Entrées explicitement non supportées | `Array#each` : entrée dédiée à message propre -> `SP_ERR_UNSUPPORTED` après le contrôle d'arité, jamais partiellement exécutée (message vérifié par golden). Revue : les entrées `[]`/`[]=` (et un premier jet `String#[]`) étaient **inatteignables** (`.`, puis opérateur -> `SP_ERR_SYNTAX`) et ont été supprimées ; `a[i]`/`a[i] = v` sont refusés/acceptés par `eval_index_read`/`eval_index_write`, pas par la table |
| `String#+` / `==` | opérateurs binaires (eval.c `eval_str_concat` : **nouvelle** chaîne, opérandes inchangées, plafond 16 MiB -> `SP_ERR_LIMIT`, sinon OOM ; `==` par octets via `sp_value_equal`) ; la grammaire refuse `.` + opérateur (`"a".+("b")` -> SP_ERR_SYNTAX), l'entrée `+` de la table était donc du code mort : **supprimée** ; `+=` sur locale/ivar/chaîne supporté (concat) |
| `Array#push` | **variadique** `push(*valeurs)` comme CRuby (`min_arity` 1, `max_arity` SIZE_MAX, ordre source), croissance contrôlée (`sp_array_push`), retourne le **récepteur** ; plafond -> `SP_ERR_LIMIT`, arène -> OOM ; arité 0 refusée avant la fn (`au moins 1 argument(s) attendu(s)`) |
| `Array#pop` | `sp_array_pop` ; vide -> `nil` ; retourne l'élément retiré |
| `a[i] = v` : append en fin (E-027 clos) | `sp_array_set_extend` (object.c) : `0..len` accepté (`len` -> `sp_array_push`), négatif valide modifie, tout autre index -> `SP_ERR_INDEX` sans écriture partielle ; OOM/plafond -> `SP_ERR_OUT_OF_MEMORY`/`SP_ERR_LIMIT` |
| Priorité de dispatch | méthode utilisateur d'abord (objets) ; String/Array n'ont pas de méthodes utilisateur -> table native directement ; récepteur entier/nil/booléen -> `SP_ERR_NAME` |
| Comparaison d'ordre | entiers uniquement ; String (et autres types référentiels) -> `SP_ERR_UNSUPPORTED` explicite (divergence MVP documentée, README) |
| Égalité d'Array | par identité (inchangé, MVP documenté) ; pas de `to_s`/`inspect` généralisé |
| Arithmétique sur tableaux/objets | `[1] + [2]`, `[1] * 2`, `objet + objet` -> `SP_ERR_UNSUPPORTED` explicite (auparavant `SP_ERR_TYPE: entier attendu`, trompeur) ; `nil`/booléen restent `SP_ERR_TYPE` |
| Diagnostics positionnés | `puts`/`print` d'un tableau/objet -> `SP_ERR_UNSUPPORTED` avec `fichier:ligne:colonne` de l'appel (auparavant sans position) |
| Sortie avec `\0` | `fwrite(string.bytes, 1, len)` (jamais `fputs`) ; le lexer refuse toujours le NUL brut dans la source |
| Tests | `tests/unit/builtins_test.c` (~40 assertions), `tests/safety/index_test.c` (INT64 extremes, OOM append, programmes extrêmes), golden `strings_basics`/`arrays_basics` **comparés à CRuby**, erreurs `strings_order`/`arrays_oob_write`/`builtins_bad_arity`/`arrays_each` câblées dans `run_golden.sh` ; `core_unsupported` mis à jour (String#[] au lieu de String#+) ; `class_test`/`eval_test` ajustés (String#length accepté, append E-027) |
| Mutations (reconstruction propre) | gate d'arité retiré -> **crash** (tué) ; append retiré (object.c) -> **18 échecs** ; append refusé côté eval -> **tué** ; push retourne nil -> **2** ; pop vide != nil -> **3** ; fn_length String -> 0 -> **4** ; bypass des entrées unsupported -> **golden** ; concat inversée -> **tué** |

## Suivi CP-09 (implémentation)

| Décision / remarque | Traitement |
|---|---|
| Dispatch dynamique : table runtime `SpClass **klasses` indexée comme `prog->classes` (parent construit avant enfant, garantie resolver, vérifiée en défense) ; `sp_resolve_find_method` remonte la chaîne réelle | surcharge et héritage en profondeur testés (`class_test`, golden `cls_inherit` comparé à CRuby) |
| Priorité de dispatch : méthode utilisateur de la classe réelle, puis builtins (sans récepteur), sinon `SP_ERR_NAME` ; une méthode utilisateur prime sur un builtin homonyme (accord resolver/évaluateur) | testé (« methode prime sur builtin ») |
| `Class#new` : récepteur `CLASS_REF` + nom `new` uniquement ; `initialize` cherché dans la chaîne, valeur de retour ignorée ; sans `initialize`, `new` exige 0 argument (`SP_ERR_ARITY`) | objet jamais publié si le constructeur échoue (tests arité, division, index) |
| `initialize` jamais appelable explicitement : refus au resolver (`SP_ERR_RESOLVE`, bare) et au runtime (`SP_ERR_NAME`, récepteur explicite) | tests `initialize-explicite*` |
| Profondeur d'appel : chaque appel consomme un niveau de `max_call_depth` ET du garde combiné `SP_EVAL_DEPTH_MAX` (expressions + appels) : chaque niveau d'appel empile une demi-douzaine de frames C, la borne combinée garantit la pile C (récursion 10000 -> `SP_ERR_LIMIT`, jamais de crash sous ASan) | tests `recursion profonde`, `max_call_depth` serré ; conséquence documentée : la récursion pure est plafonnée à ~520 trames |
| Frames de méthode : paramètres liés par position puis locales (`param_count + local_count` slots), self = récepteur, retour = valeur de la dernière instruction ou du `return` (traverse les boucles) | testé (récursion, locales indépendantes, return dans while) |
| Contrats (require/ensure) exécutés en CP-11 (invariants en CP-12, **E-028** partiellement clos) ; `examples/account.rb` : 150, 40, puis échec `sufficient_funds` (exit 13, solde inchangé) ; golden CLI mis à jour |
| Méthodes natives String/Array -> `SP_ERR_UNSUPPORTED` (CP-10) ; valeur de classe nue -> `SP_ERR_UNSUPPORTED` (seul `Classe.new` existe) | tests + messages |
| Limites d'internage à l'évaluation (nom de méthode inconnu interné pour le diagnostic) : plafond -> `SP_ERR_LIMIT`, sinon OOM | réutilise `fail_intern` (revue CP-08) |
| Pas de mutation possible des méthodes : pas de setters `obj.m = v` (syntaxe refusée au parser), pas de réouverture de classe (resolver) | rien à faire au runtime |
| Mutations (reconstruction propre) | garde `initialize` explicite retiré -> 2 ECHEC ; frame non restauré -> 6 ECHEC ; arité retirée -> 4 ECHEC ; valeur d'initialize publiée par `new` -> 5 ECHEC ; garde combiné de profondeur d'appel retiré -> non observable par le code (les deux bornes donnent `SP_ERR_LIMIT`, la seconde — `max_call_depth` — reste active) ; maintenu comme défense de pile |

## Suivi CP-08 (implémentation)

| Décision / remarque | Traitement |
|---|---|
| `return` traverse les instructions (SpFlowKind) mais n'est pas exécutable en CP-08 (aucun frame de méthode) | code en place et testé par le flux `break`/`next` ; test de traversal complet reporté à CP-09 (frames de méthode) |
| Compteur de pas : un « pas » = une entrée dans `eval_expr`/`eval_stmt`/`eval_block` | `--max-steps` documenté ; `tests/safety/step_limit_test.c` (6 programmes infinis x 5 budgets) ; mutant m1 -> blocage détecté |
| Garde de récursion E-025 non observable via programme valide (le resolver refuse déjà > 512) | garde maintenu en défense ; clôture notée dans E-025 |
| `String#+`, `String#[]` (CP-10) et appels de méthode (CP-09) -> `SP_ERR_UNSUPPORTED` explicites | jamais partiellement exécutés ; fixtures `core_unsupported` |
| `a[a.length] = v` (append grammar.md §3) -> `SP_ERR_INDEX` en attendant CP-10 | **E-027** (P2, CP-10) |
| `puts`/`print` : to_s MVP (nil -> ligne vide, pas d'inspect tableau/objet) | conforme CRuby pour les types supportés ; inspect -> CP-10 |
| Erreur d'écriture stdout -> `SP_ERR_IO` (3) | `fflush` vérifié dans `main.c`, `fwrite` vérifié dans `builtins.c` |
| Fichier vide -> SP_ERR_INTERNAL (le lexer exige un pointeur non NULL, vm.c passait NULL pour source_len == 0) | **corrigé** : littéral statique pour source vide dans `sp_vm_parse` ; tests (eval « whitespace-only », golden « fichier vide ») |
| Mutations (reconstruction propre) | compteur de pas m1 (détecté), court-circuit m2 (2 ECHEC), lecture OOB m3 (2 ECHEC), next->break m4 (9 ECHEC), garde profondeur m5 (non observable, cf. E-025) |

## E-049 (P2, CP-46) — I/O réseau non bloquantes dans les acteurs

**Problème (LIM-049)** : NINA-78 reste mono-thread coopératif — un
`tcp_read`/`tcp_write` bloquant dans un acteur bloque tout le processus ;
sur les gros payloads, puma (threads OS) dépasse NINA-78 en débit
(mesuré CP-45/46 : image ~666 Ko, puma 3 229-4 529 req/s vs REGAL
bytecode 2 788-3 225 req/s en ab -c 10).

**Proposition** : rendre les sockets acteurs non bloquants
(`tcp_set_nonblocking(fd)` + `tcp_poll` dans la boucle du handler,
état de lecture/écriture par acteur, reprise au tour de scheduler
suivant). Le scheduler coopératif entrelace alors vraiment les
transferts, toujours sans thread OS ni mémoire partagée — dans l'esprit
GCOS 8 (mailboxes + poll), pas dans celui des threads puma.

## E-053 (P2, CP-53) — reacteur IO : PoC livré, suite = continuations

Le PoC `--io=reactor` (CP-53) livre le mécanisme (sockets non
bloquantes + `poll()` scheduler + yield `SP_ERR_WOULDBLOCK`), mais avec
deux limites honnêtes : LIM-054 (le message est re-joué en entier après
un yield — il faut des continuations/une VM à pile allouée pour
reprendre mid-message) et LIM-055 (`each` draine en ligne). La suite
propre est une VM CPS ou à segments de pile pour suspendre un acteur
mid-message sans re-jeu.
