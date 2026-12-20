# limitations.md — limites du MVP NINA-78 et divergences Ruby (CP-13)

Ce document recense les divergences Ruby **volontaires** et les limites
connues du MVP. Il complète `grammar.md` (surface langage gelée) et
`contracts.md` (sémantique des contrats, gelée). Les entrées renvoient
au registre `enhancement.md` quand un suivi existe.

## 1. Divergences Ruby volontaires

| Divergence | Détail | Suivi |
|---|---|---|
| Contrats natifs | `require`/`ensure`/`invariant`/`old`/`result` n'existent pas en CRuby : extension Eiffel-style, erreur statique (`SP_ERR_RESOLVE`) hors prologue de méthode | `contracts.md` |
| `and`/`or`/`not`, `super` | mots réservés **sans production** : toute utilisation -> `SP_ERR_SYNTAX` | E-021 |
| `String#length`/`size` | comptent les **octets**, CRuby compte les caractères UTF-8 | E-032 |
| `Array#pop(n)` | absent ; `pop` sans argument seulement | E-031 |
| Appel bare d'une méthode du descendant | refusé au resolver (CRuby l'accepte : dispatch dynamique) ; passer par un récepteur explicite | E-029 |
| `initialize` appelé explicitement | `SP_ERR_RESOLVE` (bare) / `SP_ERR_NAME` (récepteur explicite) ; CRuby le permet (méthode privée) | `contracts.md` §4 |
| `Array#[]=` à l'index `length` | autorisé (append en fin, style Ruby) ; au-delà -> `SP_ERR_INDEX` | E-027 |
| Vérité | Ruby : `0` et `""` sont vrais ; seule `false`/`nil` sont faux — conservé | — |
| Continuations de ligne | `a +\n b`, `[1,\n 2]` refusés (une instruction par ligne) | E-024 |
| Échappements octaux `\NNN` | hors grammaire gelée | E-019 |
| Classes | top-level uniquement, avant tout code exécutable, parent avant enfant, pas de réouverture | `grammar.md` |
| Pas de GC | arène monotone : les scripts doivent être de durée bornée ; la mémoire est rendue en bloc à `sp_vm_destroy` | E-001 |

## 2. Limites de ressources (toutes configurables sauf mention contraire)

| Limite | Défaut | CLI | Erreur |
|---|---|---|---|
| Taille du source | 16 MiB (`SP_MAX_SOURCE_BYTES`) | non (E-009) | `SP_ERR_LIMIT` |
| Taille d'un token | 1 MiB | non | `SP_ERR_LIMIT` |
| Nombre de tokens | 4 194 304 | non | `SP_ERR_LIMIT` |
| Nombre de nœuds AST | 65 536 (`SP_MAX_NODES`) | non | `SP_ERR_LIMIT` |
| Profondeur syntaxique | 512 (`SP_MAX_SYNTAX_DEPTH`) | non | `SP_ERR_LIMIT` |
| Budget arène (mémoire) | 64 MiB | `--heap-bytes=N` | `SP_ERR_OUT_OF_MEMORY` |
| Pas d'évaluation | illimité | `--max-steps=N` (0 = illimité) | `SP_ERR_LIMIT` |
| Profondeur d'appel | 2048 | `--max-call-depth=N` | `SP_ERR_LIMIT` |
| Profondeur d'éval | `SP_MAX_SYNTAX_DEPTH + 8` (dérivée) | non | `SP_ERR_LIMIT` |
| Noms internés / ivars | 65 536 chacun | non | `SP_ERR_LIMIT` |
| Longueur de chaîne | = `SP_MAX_SOURCE_BYTES` | non | `SP_ERR_LIMIT` |
| Longueur de tableau | 4 194 304 éléments | non | `SP_ERR_LIMIT` |
| Capacité d'une mailbox d'acteur | `SP_MAILBOX_CAP` messages | non | `SP_ERR_MAILBOX_FULL` (19) |
| Nombre max d'acteurs | `SP_ACTOR_MAX` | non | `SP_ERR_LIMIT` |
| Budget de pas par tour d'acteur | `SP_ACTOR_STEP_BUDGET` | non | `SP_ERR_LIMIT` |
| Tours max du scheduler | `SP_SCHED_TURN_MAX` | non | `SP_ERR_LIMIT` |
| Profondeur max de deep-copy inter-arènes | `SP_COPY_DEPTH_MAX` | non | `SP_ERR_LIMIT` |

Toute arithmétique `int64_t` en débordement -> `SP_ERR_INTEGER_OVERFLOW`
(seul le fold `- 2^63` est admis ; `INT64_MIN % -1` est un débordement).
Les tailles C passent par `checked.h` (jamais de `SIZE_MAX` implicite).

## 3. Memory safety (modèle COBOL-inspired)

- **Un seul propriétaire** : toute allocation passe par `arena.c`
  (`make check-alloc` le vérifie en porte de sortie) ; aucun
  `malloc`/`free`/`strdup`/… hors de ce fichier.
- Arène monotone bornée : dépassement -> `NULL` -> `SP_ERR_OUT_OF_MEMORY`
  diagnostiqué, jamais un abort ; injection de faute testée à chaque
  point d'allocation (`tests/safety/oom_inject_test.c`).
- Aucun pointeur brut exposé au langage : nœuds AST par `SpNodeId`,
  valeurs par `SpValue`.
- `docs` : tout échec laisse le diagnostic propre, aucun fichier ouvert
  ni VM non détruite (`tests/safety/oom_test.c`).

## 4. Fuzzing et sanitizers (CP-13)

- Harnais : `tests/fuzz/fuzz_{lexer,parser,eval}.c` — mode déterministe
  (dans `make test`) et entrée `LLVMFuzzerTestOneInput` sous
  `-DSP_LIBFUZZER` (E-012).
- `sh tests/run_fuzz.sh` : compile les harnais en mode libFuzzer avec
  ASan/UBSan quand le runtime est disponible (`FUZZ_SECS` secondes par
  harnais, corpus `tests/fuzz/corpus/`), sinon **repli déterministe** :
  rejeu du corpus sous ASan/UBSan. Sur une installation CommandLineTools
  macOS sans `libclang_rt.fuzzer_osx.a`, le repli est la voie de fait.
- Portes mémoire : `make test-asan` (ASan+UBSan+LSan sur toute la suite)
  ; `make test-compilers` (compilateurs disponibles × debug/release,
  `-Werror`). Sur macOS, `gcc` est généralement un **shim Apple clang** :
  la cible détecte un vrai GCC (`gcc-14`…`gcc-11`) et l'annonce ; à
  défaut elle le signale explicitement et ne teste que clang, plutôt que
  de rejouer clang sous le nom gcc.
- Corpus : programmes valides (`account.rb`, `invariants.rb`, …) et
  soupes d'octets (`soup_*.bin`) ; tout crash/OOB/fuite est un échec.

## 5. Limites de performance connues (assumées, P3)

- Dispatch : `class_index_of` + internage du nom d'appel à chaque appel
  (E-030).
- Contrats : clauses et chaîne de classes collectées/allouées à chaque
  appel ; invariants ~16 o par appel frontière (E-033).
- Internage en liste (E-018), double copie des chaînes (E-020),
  double lecture des tokens pour `- 2^63` (E-023).

## 6. Hors périmètre MVP

GC, REPL, threads, Fibonacci de typing dynamique avancé, méthodes
privées/publiques, modules/mixins, exceptions utilisateur (`raise`/
`rescue`), captures de fermeture (`Proc`/lambda avec environnement),
`yield`, symboles, hashes, splats, kwargs,
chaînes mutables in-place (`String#<<`), lecture de flux non seekable
(E-014/E-010), `--stats` (E-017), `--dump-tokens` réel (E-007).

**Blocs (CP-22…CP-28, `DISCOVERY.md` §16) :** les blocs sont supportés
mais **purs** — pas de capture de locales englobantes (LIM-036) ;
`return`/`break`/`next` interdits dans un bloc (LIM-037) ; seul
`Array#each` consomme un bloc attaché, et **un acteur est spawned par
élément** (LIM-038) ; `clock_ms()` est non déterministe et réservé aux
benchmarks (LIM-039) ; un bloc ne traverse pas entre acteurs par
deep-copy (LIM-040).

**Concurrence :** threads OS, fibres et mémoire partagée restent hors
périmètre, y compris après la feature Actor. La seule forme de
concurrence acceptée est le **modèle acteur** (`DISCOVERY.md` §15,
`ACTOR_CODING_PLAN.md`) : mailboxes privées, messages copiés en
profondeur entre arènes, ordonnancement coopératif déterministe sur un
seul thread OS. Aucun mutex, aucun flag de thread, aucun pointeur
partagé entre acteurs (LIM-030 à LIM-035).

## 7. Traçabilité LIM-001 à LIM-029 (`issues.md`)

Le registre `issues.md` liste 29 limitations acceptées. Leur forme
utilisable dans ce document :

- **LIM-001 à LIM-003** (sous-ensemble, méta-programmation, bibliothèque) :
  §1 et §6 ci-dessus.
- **LIM-004** (classes top-level, parent avant enfant, pas de réouverture) :
  §1 « Classes ».
- **LIM-005** (identifiants ASCII, pas de `?`/`!`/`=` en suffixe) :
  `docs/grammar.md`.
- **LIM-006** (int64, overflow/erreurs, `INT64_MIN % -1`) : §2 ci-dessus.
- **LIM-007** (chaînes = octets, `length` en octets) : §1 `String#length` (E-032).
- **LIM-008** (égalité tableau/objet = identité) : §1.
- **LIM-009/LIM-010** (contrats = extension, pas Eiffel certifié) :
  `docs/contracts.md`.
- **LIM-011** (pureté des clauses, pas d'appel utilisateur) :
  `docs/contracts.md`.
- **LIM-012/LIM-013** (`old` superficiel, captures avides) :
  `docs/contracts.md`.
- **LIM-014** (erreurs fatales, pas de post-invariant après erreur) :
  `docs/contracts.md` §4.
- **LIM-015** (frontière d'invariant = approximation) :
  `docs/contracts.md` §4.
- **LIM-016** (visibilité, `initialize` spécial) : §1 `initialize`.
- **LIM-017** (`--contracts=all|off` uniquement) : §2/CLI.
- **LIM-018** (contrats = assertions runtime, pas de preuve) : §3.
- **LIM-019/LIM-020** (arène monotone, scripts bornés, pas de GC) : §3 et §6.
- **LIM-021** (pas de concurrence) : §6.
- **LIM-022** (pas d'objectif de performance) : §5.
- **LIM-023** (sûreté = défenses + sanitizers, pas une preuve formelle) : §3/§4.
- **LIM-024** (locale lue avant affectation exécutée = `nil`) : `docs/grammar.md` §4.
- **LIM-025** (token 1 MiB, 4 194 304 tokens, copie arène ~2×) : §2.
- **LIM-026** (échappements limités, pas d'octal `\NNN`) : `docs/grammar.md` (E-019).
- **LIM-027** (`and`/`or`/`not` réservés sans production) : §1 (E-021).
- **LIM-028** (pas de continuation de ligne) : §1 (E-024).
- **LIM-029** (profondeur d'expression > 512 refusée au resolver) : §2 (E-026).
- **LIM-030** (feature Actor : pas de threads OS ni de mémoire partagée ; ordonnancement coopératif déterministe sur un seul thread) : §6, `DISCOVERY.md` §15.
- **LIM-031** (mailbox d'acteur bornée à `SP_MAILBOX_CAP` ; envoi sur mailbox pleine → `SP_ERR_MAILBOX_FULL`) : §2.
- **LIM-032** (nombre d'acteurs borné à `SP_ACTOR_MAX` ; envoi vers acteur terminé → `SP_ERR_ACTOR_DEAD`) : §2.
- **LIM-033** (messages = deep-copy inter-arènes, profondeur bornée `SP_COPY_DEPTH_MAX` ; aucun pointeur partagé ; copie abortée sans modifier la destination en cas d'OOM ; objets et classes refusés à la copie — `SP_COPY_UNSUPPORTED`) : §2/§3.
- **LIM-034** (crash d'un acteur isolé : VM/arène détruites, erreur notifiée au superviseur, les autres acteurs continuent ; pas de « let it crash » avec reprise automatique) : §6.
- **LIM-035** (`actor_spawn("Classe", "methode")` désigne une méthode d'instance par deux chaînes ; pas de `def` top-level) : `docs/grammar.md` §8. (Depuis CP-23, `{`/`}`/`|` sont des tokens de bloc valides — voir §9.)
- **LIM-036** (blocs purs : aucune capture de locales/paramètres englobants ; référence -> `SP_ERR_NAME` au resolver) : `docs/grammar.md` §9.2, `DISCOVERY.md` §16.2.
- **LIM-037** (`return`/`break`/`next` interdits dans un bloc -> `SP_ERR_RESOLVE`) : `docs/grammar.md` §9.2.
- **LIM-038** (`Array#each { |x| ... }` spawne un acteur par élément, exécuté en vagues de `SP_ACTOR_MAX` avec drain du scheduler ; synchrone, ordre déterministe ; bloc `each` limité à 0/1/2 paramètres) : `docs/grammar.md` §9.3.
- **LIM-039** (`clock_ms()` non déterministe : benchmark uniquement, jamais en fixture golden) : `docs/grammar.md` §9.4.
- **LIM-040** (un bloc ne se deep-copy pas entre arènes — `SP_COPY_UNSUPPORTED` ; seul l'id de noeud, stable entre arènes, est transmis à un acteur-bloc) : `docs/grammar.md` §9.3, `src/value.c`.
- **LIM-041** (réseau CP-30 : sockets TCP bloquants uniquement, un seul thread OS, accept séquentiel — chaque connexion est traitée par un acteur spawned via `actor_drain()` ; pas d'UDP, pas de HTTP/2, pas de keep-alive ; `tcp_read` plafonné à 65 536 octets par appel, tampon de pile — aucun malloc hors arène). TLS optionnel CP-82 (`make NINA78_TLS=1`, OpenSSL système, handshake bloquant borné à 15 s) ; sans ce flag les builtins `tls_*` sont des stubs : `docs/grammar.md` §10.
- **LIM-042** (REGAL CP-31 : pas de Hash, headers en Array de paires avec lookup linéaire ; valeur d'header tronquée au premier `:` après le nom) : `docs/regal_spec.md` §2/§4.
- **LIM-043** (REGAL CP-31 : pas de `require` — le lanceur concatène `examples/regal.rb` + l'app ; l'app doit être une classe `< RegalApp` spawnée comme acteur, les objets ne passant pas entre acteurs) : `docs/regal_spec.md` §3, `docs/grammar.md` §11.
- **LIM-044** (CP-32 : `compile` embarque la source en clair dans le binaire — pas d'obfuscation ; dépend de `cc` et de la lib statique au moment du compile ; l'exécutable reste un interpréteur embarqué, pas de code natif AOT) : `docs/grammar.md` §12, `DISCOVERY.md` §18.
- **LIM-045** (CP-34 : interpréteur tree-walking ~2x plus lent que CRuby sur les boucles serrées (8 ms vs 3,8 ms pour 100k itérations, malgré le LTO) ; la voie rapide est le compilé Spinel AOT — `NINA-78 compile` embarque l'interpréteur, pas du natif) : `DISCOVERY.md` §20, `DEVLOG.md` CP-34.
- **LIM-046** (CP-35 : les binaires `NINA-78 compile` démarrent avec les contrats off — passer `--contracts=all` pour les réactiver ; coût mesuré ~0 quand aucun contrat n'est déclaré) : `docs/grammar.md` §12.1, `DEVLOG.md` CP-35.
- **LIM-047** (CP-37…41 : en mode bytecode (`--bytecode`, `.nbc`), les opcodes acteurs (`actor_*`, `Array#each` avec bloc) et les clauses de contrat lèvent `SP_ERR_UNSUPPORTED` — la VM bytecode ne réimplémente pas le scheduler acteurs ni le DbC) : `docs/bytecode.md`, `BYTECODE_CODING_PLAN.md`.
- **LIM-047 (réduit, CP-43)** : en mode bytecode, seuls les contrats DbC (require/ensure/invariant) restent hors périmètre -> SP_ERR_UNSUPPORTED ; acteurs et blocs sont supportés (suite actor/blocks rejouée en bytecode).
- **LIM-048** (CP-45/CP-59 : `read_file` lit le fichier entier en mémoire arène à chaque appel, `write_file`/`append_file` écrivent la String entière d'un coup — pas de streaming, pas d'accès aléatoire, pas de verrou ; requête HTTP vide -> 400) : `docs/grammar.md` §10.1, `DEVLOG.md` CP-45/CP-59.
- **LIM-049** (CP-46, honest caveat) : **NINA-78 reste mono-thread coopératif — un `tcp_read`/`tcp_write` bloquant à l'intérieur d'un acteur bloque tout le processus.** `tcp_poll` + drain par tour entrelace les acteurs de connexion, mais il n'y a pas de vrai parallélisme comme les threads OS de puma : sur les gros payloads bruts, puma peut dépasser NINA-78 en débit (mesuré CP-45/46). Voir `docs/issues.md` ISS-049 et la proposition `docs/enhancement.md` §CP-46. : `DEVLOG.md` CP-46.
- **LIM-050** (CP-48 : décimal fixe façon COBOL, échelle 10^9) : un décimal est une mantissa int64 à l'échelle fixe 10^9 — représentation exacte de tout littéral à ≤ 9 chiffres après la virgule (`0.1 + 0.2 == 0.3`), mais partie entière limitée à ~9 chiffres (overflow `SP_ERR_INTEGER_OVERFLOW` au-delà) ; `*` et `/` tronquent vers zéro au 9e chiffre (comportement COBOL). Voir `src/decimal.h`, `DEVLOG.md` CP-48.
- **LIM-061** (CP-60 : Float IEEE 754 binary64, `SP_VAL_FLOAT`) : littéraux à suffixe `f`/`F` ou exposant (`2.5f`, `1e3`) ; `2.5` seul reste décimal COBOL. `0.1f + 0.2f != 0.3f` (arrondi binaire), `1.0f/0.0f` -> `inf`, `0.0f/0.0f` -> `nan` (jamais d'erreur) ; `to_s` = plus court aller-retour ; arithmétique mixte float x int/décimal -> float (promotion `double`). Conversion explicite : `float(x)` (nom minuscule : un identificateur capitalisé est un nom de classe). Voir `DISCOVERY.md` §30, `FLOAT_CODING_PLAN.md`, `DEVLOG.md` CP-60.
- **LIM-051** (CP-49 : Hash et graphes, DISCOVERY.md §23) : clés String uniquement (`SP_ERR_TYPE` sinon) ; égalité de hash par identité ; pas de `delete` ; itération dans l'ordre d'insertion. Un graphe est un Hash de listes d'adjacence — pas de poids d'arête, pas de détection de cycle, pas de persistance. Voir `HASH_CODING_PLAN.md`, `DEVLOG.md` CP-49.
- **LIM-052** (CP-51 : mémoire partagée read-only entre acteurs, DISCOVERY.md §25) : l'AST résolu et les chaînes littérales/noms internés sont partagés read-only entre le superviseur et tous les acteurs (arène du superviseur) — l'isolation « aucun pointeur mutable partagé » est préservée (deep-copy CP-18 pour les messages, strings immuables). Conséquence : un acteur ne re-parse plus la source (100k acteurs `each` : 37 MiB -> 28,5 MiB, 2 471 ms -> 66 ms en mode AST). Voir `SHARED_MEMORY_CODING_PLAN.md`, `DEVLOG.md` CP-51.
- **LIM-053** (CP-50 : contrôle mémoire acteur, DISCOVERY.md §24 révisé §24.6) : pas de GC — l'arène reste monotone ; la protection d'un acteur longévif est un **seuil par acteur** (`--actor-heap-bytes=N`) avec crash propre `SP_ERR_OUT_OF_MEMORY` + notification superviseur, et la métrique `actor_memory_used(h)` (arène privée uniquement). Arène générationnelle / mark-sweep = CP-53+. Voir `GC_ACTOR_CODING_PLAN.md`, `DEVLOG.md` CP-50.
- **LIM-054** (CP-53 PoC `--io=reactor`) : en mode reacteur, un `tcp_read`/`tcp_write`/`tcp_accept` sur socket non bloquante qui retourne `EAGAIN` **re-joue le message entier** de l'acteur (le message est remis en tête de mailbox, `SP_ERR_WOULDBLOCK` consommé par le scheduler) — sémantique de rejouement, pas de continuation : tout effet de bord avant l'appel bloquant est ré-exécuté. Sûr uniquement si l'appel IO bloquant est le premier effet du bloc. Voir `docs/enhancement.md` §CP-53, `DEVLOG.md` CP-53.
- **LIM-055** (CP-53 PoC `--io=reactor`) : `Array#each` draine le scheduler en ligne — un acteur qui yield sur IO pendant ce drain bloque le script principal (qui ne peut pas écrire sur le socket entre-temps). Le reacteur ne sert donc que les acteurs spawnés avant le drain (`actor_spawn` + `actor_drain`). Voir `DEVLOG.md` CP-53.
- **LIM-056** (CP-54 step 1) : budget de pas **par message** d'acteur (`SP_ACTOR_STEP_BUDGET` = 100 000, même avec `--max-steps=0`) — un acteur qui dépasse est crashé (`SP_ERR_LIMIT`) au lieu de monopoliser le scheduler. Préemption coopérative, pas de parallélisme.
- **LIM-057** (CP-54 step 2) : `actor_fork*` (fork-per-actor, PoC) sérialise seulement nil/int/string sur la socketpair ; ~0,7 ms par fork+aller-retour (200 forks = 145 ms) contre ~0,0007 ms pour un acteur in-process — le COW garde le RSS plat (2,75 Mo) mais le coût fork domine. Pas de supervision, pas de pool de processus.
- **LIM-058** (CP-54 step 4) : `--threads=N` rend le scheduler non déterministe (ordre = timing) et introduit un mutex sur registre/mailboxes — les arènes restent privées par acteur, mais l'interning runtime de chaînes dans l'arène partagée du superviseur n'est pas thread-safe (les littéraux résolus le sont, read-only). Gagnant seulement si le travail par acteur dépasse le coût du mutex (mesuré : 1000 acteurs × 8000 itérations, 441 ms en mono vs 137 ms en 8 threads).
- **LIM-059** (CP-55) : supervision PoC — `actor_fork_check`/`kill`/`recv` couvrent nil/int/string, 64 workers max (table pid->fd), pas de heartbeat ni de backoff de re-fork ; le hot restart est un re-fork (le code est embarqué, pas de rechargement à chaud du source).
- **LIM-060** (CP-57 phase 2) : le cycle GC de l'arène jeune ne s'exécute qu'en scheduler séquentiel (pas en `--threads=N`) et seulement quand la mailbox de l'acteur est vide ; les messages promus dans l'arène principale restent monotones (reclamation complète = phase 3, mark-sweep local).
- **LIM-060** (CP-57 phase 3, révisé) : le mark-sweep conservateur de l'arène principale d'un acteur ne s'exécute qu'en scheduler séquentiel, en fin de tour avec mailbox vide (hors pas d'évaluation) ; conservateur = peut retenir un objet dont un entier ressemble à un pointeur (sûr, jamais l'inverse).
- **LIM-063** (CP-62 : Graph natif C, DISCOVERY.md §32) : `SP_VAL_GRAPH` est un pointeur mutable de l'arène — **non copiable entre arènes** (`SP_COPY_UNSUPPORTED`) ; le graphe vit dans l'arène du superviseur, les acteurs y accèdent read-only via builtins (discipline CP-51). Adjacence en liste chaînée par nœud (ajout O(1), parcours O(E)) ; pas de CSR au MVP. Sérialisation binaire `NGB1` : props scalaires uniquement (nil/bool/int/décimal/float/string). Voir `src/graph.h`, `GRAPH_CODING_PLAN.md`, `DEVLOG.md` CP-62.
- **LIM-064** (CP-63 : MasgPack, DISCOVERY.md §33) : sérialisation binaire façon MessagePack limitée aux types NINA-78 sérialisables (nil/bool/int64/float/décimal via ext8 0x01/string/array/hash à clés String) ; graph/objet/classe/bloc -> `SP_ERR_UNSUPPORTED`. Pas de compression ni streaming (LIM-048). Voir `src/masgpack.h`, `MASGPACK_CODING_PLAN.md`, `DEVLOG.md` CP-63.
- **LIM-065** (CP-64 : Property, DISCOVERY.md §34) : `SP_VAL_PROPERTY` est un pointeur mutable de l'arène — **non copiable entre arènes** (`SP_COPY_UNSUPPORTED`, comme Graph CP-62) ; un seul acteur propriétaire par fichier (pas de lock inter-acteurs, la « transaction » est crash-safe via tmp+rename, pas concurrente). `Property#transaction { |t| ... }` exige un bloc attaché : **AST uniquement** (LIM-047 en bytecode). `[]=` et `delete` sauvegardent automatiquement (mode PStore hors transaction) : une valeur non sérialisable (graph/objet/classe/bloc) échoue au save avec `SP_ERR_UNSUPPORTED`. Fichier = `PRP1` + MasgPack (CP-63) : relu entièrement à l'ouverture, pas d'index secondaire. Voir `src/property.h`, `PROPERTY_CODING_PLAN.md`, `DEVLOG.md` CP-64.
- **LIM-066** (CP-64 : arène à croissance automatique) : par défaut l'arène démarre à 64 Mo et croît automatiquement (×2) jusqu'à 256 Mo (`--heap-max-bytes=N`) ; `--heap-bytes=N` fige le plafond à N (comportement strict). La croissance ne change pas la discipline monotone (aucun free individuel) : le RSS peut atteindre le plafond sur les grosses charges (310k entrées Property ≈ 182 Mo). Arènes d'acteurs : plafond strict (`--actor-heap-bytes`), jamais de croissance auto. Voir `src/arena.h` (`sp_arena_set_max`), `DEVLOG.md` CP-64.
- **LIM-067** (CP-78 : Vector, DISCOVERY.md §46) : `SP_VAL_VECTOR` est un
  buffer mutable de l'arène — **non copiable entre arènes**
  (`SP_COPY_UNSUPPORTED`, comme Graph LIM-063 / Property LIM-065) ; un
  Vector appartient à un seul acteur. Taille fixe (`v[len] = x` ->
  `SP_ERR_INDEX`, pas d'append). Sérialisable en MasgPack (ext 0x02) donc
  persistable via Property. Pas de NEON explicite (CP-79). Voir
  `src/vector.h`, `plans/VECTOR_CODING_PLAN.md`, `DEVLOG.md` CP-78.
- **LIM-068** (CP-79 : AOT C partiel, DISCOVERY.md §48) : seules les
  méthodes « chaudes » eligibles (boucles while, arith/index/appels
  simples) sont compilées en C natif via `compile --aot` ; tout le reste
  (acteurs, blocs, hash/property, contrats) retombe sur le VM. Index
  `String#[]` en AOT retourne l'octet en entier (pas de String 1-car).
  Voir `src/aot.h`, `plans/AOT_HOT_CODING_PLAN.md`, `DEVLOG.md` CP-79.
- **LIM-069** (CP-80 : --infer, DISCOVERY.md §49) : l'inférence de types
  par slot ne spécialise que les opérateurs binaires dont les 2 opérandes
  sont des slots inférés (INT/DOUBLE) ; index, appels, params non
  assignés -> OTHER (fallback générique, sémantique identique).
  Gain mesuré marginal sur les boucles (le dispatch domine) — l'AOT
  (CP-79) reste la voie perf. Voir `plans/INFER_CODING_PLAN.md`.
- **LIM-070** (CP-81 : backend LLVM AOT, DISCOVERY.md §50) : build
  optionnel `make NINA78_LLVM=1` ; `compile --llvm` traduit les méthodes
  éligibles en IR LLVM (arith I64/F64 inline, index Array inline) avec
  fallback VM par méthode ; acteurs/blocs/hash/property/NEW non
  traduits. Sur le bench Levenshtein, --llvm (150 ms) reste sous le
  bytecode (78 ms) à cause des appels runtime non inlinés — l'AOT C
  (CP-79, 7 ms) reste la voie perf. Voir `src/llvmaot.h`.
- **LIM-071** (graphisme hébergé) : `Bytes` est un buffer mutable à
  longueur fixe dans l'arène et `SpGfxSession` est une valeur opaque
  generation/propriétaire ; les deux sont non copiables entre arènes et non
  sérialisables MasgPack. Le build par défaut accepte seulement les sessions
  headless non double-bufferisées, avec 16 sessions maximum, horloge factice et
  événements scriptés. Le build opt-in macOS ajoute une session native RGBA,
  mais son observation visuelle/physique reste à documenter ; aucun panneau
  Tab5 n'est accessible.
- **LIM-072** (exécution GFX) : les requêtes bytecode/natives portant des
  contrats retombent sur l'évaluateur AST vérifié, le bytecode `--contracts=off`
  exerce les algorithmes avec les contrôles corps, et l'AOT/LLVM refuse les
  valeurs GFX. Les fichiers `require` contenant uniquement des définitions de
  classes/méthodes sont émis statiquement dans le NBC sérialisé ; ceux avec
  du code top-level exécutable restent hors de ce gate de compatibilité.
  Ces fallbacks hébergés ne constituent pas un support du bytecode cible NiNa_OS.
- **LIM-073** (bibliothèque GFX) : la police est ASCII 5x7, pas Unicode ; le
  double buffering n'est pas disponible headless. `blit` copie les octets bruts
  et alloue un temporaire `Bytes` uniquement lorsque source et destination
  partagent le même buffer, pour définir les chevauchements ; les surfaces
  distinctes réutilisent leur buffer.
- **LIM-074** (cibles et mesures) : le backend macOS est implémenté et ses
  gates automatisés passent, mais son acceptation visuelle/physique manuelle
  reste ouverte. Aucun backend Tab5, driver DSI/PSRAM, input matériel, timer
  cible ou profil bytecode cible n'est implémenté/validé par cette milestone.
  Les tailles flash/RAM et layouts PSRAM restent à mesurer après Gate 0
  matériel ; voir `docs/graphics.md` et
  `plans/NINA78_GRAPHICS_CODING_PLAN.md`.
