# NINA-78 — Ruby-subset, actor-first, compiled to a 1.6 KB bytecode

> **A tiny Ruby-like language in C17 where every connection is an actor,
> every method carries contracts, and your `.rb` ships as a 1.6 KB
> bytecode file that beats puma on HTML pages.**

NINA-78 is a tree-walking interpreter **and** a stack-bytecode compiler
for a small, strict subset of Ruby — designed like a mainframe: GCOS 8
mailbox actors instead of threads, Eiffel's Design by Contract in every
method, and a monotone arena instead of a garbage collector.

## Why NINA-78?

| Strength | What it means for you |
|---|---|
| **Actor-first concurrency** | `actor_spawn` / `actor_send` / `actor_receive` — isolated actors with private mailboxes, deep-copied messages, deterministic cooperative scheduler. No shared memory, no data races, ever. |
| **Design by Contract, native** | `require` / `ensure` / `invariant` / `old(...)` / `result` are executed, not comments. A failed precondition never runs the body. |
| **Exact decimal arithmetic (COBOL-style)** | Fixed-point int64 at scale 10⁹ — `0.1 + 0.2` is exactly `0.3`, no binary float error. Money-safe by construction. |
| **Memory safety by construction** | Monotone arena (zero free, zero use-after-free), checked int64 arithmetic, explicit limits everywhere. `check-alloc` proves allocation happens only in `arena.c`. |
| **Real bytecode compiler** | `NINA-78 compile --bytecode app.rb -o app.nbc` → `NINA-78 run app.nbc`. 100k loop: **5 ms**, 100k actors: **72 ms / 20 MiB** — ~32× faster than the AST interpreter, artifact 1.6 KB. |
| **A web framework that holds its own** | REGAL (Rack-like, `call(env) -> [status, headers, body]`) served from bytecode: **7.7k req/s on a 133 KB HTML page vs puma's 4.8k** (ab -c 10, 0 failed). |
| **Zero dependencies** | `cc` + `make` + `ar`. No gems, no runtime, no external libs. ASan/UBSan/LSan clean, libFuzzer harnesses included. |

## 60-second quickstart

```sh
make                # build/NINA-78
./build/NINA-78 examples/actor_demo.rb        # pizza+sauce+baked, via actors
sh tests/run_regal.sh                          # web server on :8080, curl it
./build/NINA-78 compile --bytecode examples/regal_app.rb -o /tmp/app.nbc
./build/NINA-78 run /tmp/app.nbc               # same app, 1.6 KB bytecode
```

```ruby
class Account
  invariant balance_not_negative: @balance >= 0
  def withdraw(amount)
    require sufficient_funds: amount > 0 && amount <= @balance
    @balance = @balance - amount
    ensure still_not_negative: @balance >= 0
  end
end
```

## Design rationale (in one breath)

Threads and shared memory are where bugs live, so NINA-78 takes the
mainframe route instead: **GCOS 8-style mailboxes** (each actor owns a
private queue, messages are deep-copied between arenas — nothing is
shared), hardware-ring discipline in software (arena + checked
arithmetic + hard limits), and **Eiffel SCOOP** expressed as
`actor_spawn("Class", "method")`. The web layer (REGAL) maps Rack's
`call(env)` contract onto actors: one actor per TCP connection. The
compiler emits a flat stack bytecode interpreted by a small dedicated
VM — the same IR is the on-ramp to a future native (LLVM / RISC-V)
backend (`docs/bytecode.md`).

## Progress at a glance

- CP-00…14: frozen MVP — lexer/parser/resolver/eval, contracts, fuzz + sanitizers.
- CP-15…21: pure actor model (mailbox, registry, deep-copy, scheduler).
- CP-22…28: living blocks `{|i| p(i)}`, `Array#each` spawning one actor per element.
- CP-30…33: real TCP, REGAL web framework, compiled server vs puma.
- CP-37…47: stack bytecode + `.nbc`, actors in bytecode, big-payload benchmarks.
- CP-48: **COBOL-style fixed-point decimals** — `0.1 + 0.2` is exactly `0.3` (int64 mantissa, scale 10⁹, no binary float error).
- CP-49: **Hash maps + graphs** — `{ "k" => v }`, `h[k]`, `has_key`, `keys`/`values`, actor-per-entry `each`; a graph is a hash of adjacency lists.
- CP-51: **shared read-only memory between actors** — actors share the resolved AST and interned literals instead of re-parsing: 100k `each` actors drop from 37 MiB / 2.5 s to 28.5 MiB / 66 ms, with isolation intact (messages still deep-copied).
- CP-50: **per-actor memory control** — `actor_memory_used(h)` + `--actor-heap-bytes=N`: a long-lived actor that outgrows its private arena crashes cleanly (`SP_ERR_OUT_OF_MEMORY`) without taking the supervisor down.
- Honest caveats are documented, not hidden: `docs/limitations.md` (LIM-001…053).

## Documentation

- `docs/grammar.md` — grammaire gelée, diagnostics, codes de sortie.
- `docs/contracts.md` — sémantique des contrats.
- `docs/limitations.md` — divergences Ruby volontaires et limites du MVP (LIM-001…029).
- `docs/grammar.md` — grammaire gelée, diagnostics, codes de sortie.
- `docs/contracts.md` — sémantique des contrats.
- `docs/limitations.md` — divergences et limites volontaires (LIM-001…049).
- `docs/bytecode.md` / `docs/regal_spec.md` — bytecode et framework web.
- `DISCOVERY.md` — architecture et choix de conception.
- `BYTECODE_CODING_PLAN.md` — plan du compilateur bytecode.
- `issues.md` / `docs/enhancement.md` — décisions, risques, améliorations (E-049…).
- `DEVLOG.md` — journal de développement CP-00 → CP-51 (CP-50 included).

## Build

```sh
make            # build/NINA-78 + build/libNINA-78.a
make test               # tests unitaires + tests de sûreté + tests CLI
make test-asan          # idem sous ASan/UBSan/LSan
make fuzz               # fuzzing libFuzzer lexer/parser/éval + corpus (CP-13)
make test-compilers     # gcc/clang x debug/release, -Werror (CP-13)
make clean
```

Exigences : `cc` (Clang ou GCC), `make`, ar. Pas de dépendance externe.

## Arithmétique contrôlée

`src/checked.h` centralise toutes les opérations dangereuses :

- `+`, `-`, négation, `*` sur `int64_t` : échec **avant** l'opération C, donc aucun UB signé ;
- division et modulo avec la sémantique Ruby (plancher, reste du signe du diviseur) ;
- `INT64_MIN / -1` et `INT64_MIN % -1` refusés (LIM-006) ;
- `+`/`*` sur `size_t` pour les tailles et capacités ;
- conversions `int64_t ↔ size_t ↔ uint32_t` contrôlées ;
- littéraux : magnitude jusqu'à `2^63` acceptée uniquement sous un moins (`INT64_MIN`).

En cas d'échec, la sortie n'est jamais modifiée. `tests/safety/checked_boundaries.c` croise les valeurs frontières et une séquence pseudo-aléatoire avec un oracle `__int128`; `make test-asan` garantit l'absence d'UB.

## Mémoire : arène monotone

`src/arena.h` est le **seul** propriétaire de la mémoire : aucun `malloc`/`free`
ailleurs dans `src/` — la cible `make check-alloc` (exécutée par `make test`)
le vérifie par grep.

- plafond strict (`--heap-bytes`, défaut 64 MiB) : dépassement → `NULL`, l'appelant
  remonte `SP_ERR_OUT_OF_MEMORY`, jamais d'abort ni de dépassement silencieux ;
- mémoire alignée sur `max_align_t` et mise à zéro ;
- consommation monotone : tout est rendu par `sp_vm_destroy` (idempotent) ;
- **pas de GC** : l'arène monotone rend le MVP adapté aux **scripts de durée
  bornée uniquement** ; un processus long (REPL, serveur) exige un GC avant
  toute extension (E-001, `docs/limitations.md`) ;
- hook de test `sp_arena_test_arm(n)` : la n-ième allocation échoue, pour tester
  les chemins OOM (`tests/safety/oom_test.c`).

## Valeurs, chaînes, tableaux, objets (CP-04)

`src/value.h` définit la valeur taguée (`SpValue` : nil, booléen, int64,
chaîne, tableau, objet, classe). Les accesseurs (`sp_value_as_int`, ...)
vérifient le tag : jamais d'accès au mauvais membre de l'union. La vérité est
celle de Ruby (seuls `nil` et `false` sont faux ; `0`, `""` et `[]` sont vrais).

Égalité MVP (`sp_value_equal`) : nil/booléen/int par valeur, chaînes par
octets, tableaux/objets/classes par **identité** ; des tags différents ne sont
jamais égaux (`nil != false`).

`src/object.h` fournit les conteneurs, tous dans l'arène, à croissance
contrôlée (doublement via `checked.h`, plafond dur, échec propre sans écriture
partielle) :

- `SpString` : `len`/`capacity`/`bytes` explicites, plafond
  `SP_MAX_STRING_BYTES` (16 MiB) ;
- `SpArray` : éléments `SpValue`, plafond `SP_MAX_ARRAY_LEN` (4 194 304) ;
  index Ruby (`-1` = dernier élément) via `sp_array_normalize_index` ;
  hors bornes → `SP_INDEX_OUT_OF_BOUNDS` (`SP_ERR_INDEX`/IndexError côté
  évaluateur), jamais d'accès C hors bornes ;
- `SpIntern` : noms internés (ivars, classes), ids stables, plafond
  `SP_MAX_INTERNED_NAMES` (65 536) ;
- `SpClass`/`SpObject` : classe nommée avec parent, ivars absentes lues
  comme `nil`.

La croissance alloue un nouveau buffer et laisse l'ancien dans l'arène
(DISCOVERY.md §8.3) : sûreté d'abord, consommation monotone assumée.

## Diagnostics et lecture de source

`src/diag.h` porte les codes d'erreur et le diagnostic unique (première erreur
gagnante, message borné à 256 octets tronqué proprement). La lecture du source
(`sp_vm_read_file`) utilise une allocation unique quand la taille est
connaissable (fichier seekable) et un repli par morceaux pour les flux non
seekables (FIFO, périphérique). Un seul chargement est accepté par VM
(`source_loaded`, sinon `SP_ERR_INTERNAL`) ; la source est terminée par `\0`
mais `source_len` fait foi. Classification des échecs :

| Situation | Code |
|---|---|
| fichier absent / illisible / répertoire / erreur de lecture | `SP_ERR_USAGE` (2) |
| source > 16 MiB (`SP_MAX_SOURCE_BYTES`) | `SP_ERR_LIMIT` (16) |
| budget d'arène épuisé pendant la lecture | `SP_ERR_OUT_OF_MEMORY` (17) |
| fichier vide | accepté (`source_len == 0`) |

## Parser (CP-06)

`src/ast.[ch]` + `src/parser.[ch]` parsent toute la grammaire gelée
(descente récursive + précédence montante). L'AST est une table de noeuds à
identifiants (`SpNodeId`, jamais de pointeur nu), chaque noeud portant son
span source et sa position. Décisions (issues.md ISS-013) :

- `and`/`or`/`not` : mots réservés sans production → `SP_ERR_SYNTAX` (LIM-027) ;
  `super` est également refusé au parser (sans token dédié, §7 de la grammaire) ;
- clauses `require`/`ensure` acceptées entrelacées au corps, expression
  éventuellement à la ligne suivante (l'exemple `examples/account.rb` fait foi) ;
- pliage INT64_MIN (docs/grammar.md §5) : `- 2^63` et `- ( 2^63 )` →
  constante `INT64_MIN` ; tout autre ancrage de la magnitude 2^63 et la
  double négation → `SP_ERR_INTEGER_OVERFLOW` (11) ;
- cibles d'affectation validées au parse : locale, `@ivar`, ou chaîne
  d'accès `x[i]` / `x.y[i]` — sinon `SP_ERR_SYNTAX` ;
- limites : 65 536 noeuds (`SP_MAX_NODES`), profondeur 512
  (`SP_MAX_SYNTAX_DEPTH`) → `SP_ERR_LIMIT`, jamais de stack overflow.

| Situation | Code |
|---|---|
| token hors grammaire, cible illégale, `end` manquant, … | `SP_ERR_SYNTAX` (4) |
| littéral ≥ 2^63 hors moins unaire | `SP_ERR_INTEGER_OVERFLOW` (11) |

## Resolver (CP-07)

`src/resolve.[ch]` vérifie le programme avant toute exécution et écrit la
résolution en place dans les noeuds (`op`/`ival` : PARAM, LOCAL, CALL,
IVAR, CLASS, RESULT, OLD) ; `main.c` n'inclut que `vm.h` (`sp_vm_parse`,
`sp_vm_resolve`). Refus statiques (issues.md ISS-014) :

- classes : réouverture, parent inconnu ou défini après l'enfant,
  méthodes dupliquées, paramètres dupliqués — `SP_ERR_RESOLVE` ;
- contrats : `result` hors `ensure` (jamais dans `initialize`), `old`
  hors `ensure`, `old(result)`, `old` imbriqué, accès aux locales,
  appels autres que `recv.length`/`recv.size`, affectations et tableaux
  dans une clause — `SP_ERR_RESOLVE` ;
- `require "fichier"` (chargement Ruby) → `SP_ERR_UNSUPPORTED` ;
- `return` hors méthode, `break`/`next` hors boucle → `SP_ERR_RESOLVE` ;
- nom inconnu (bare name, appel sans récepteur hors chaîne de classe,
  classe inconnue en expression) → `SP_ERR_NAME` ;
- redéfinition héritant de contrats : même arité positionnelle exigée ;
- locales en portée méthode entière (une affectation n'importe où
  déclare la locale), slots indépendants par méthode ;
- récursion bornée (`SP_MAX_SYNTAX_DEPTH`) → `SP_ERR_LIMIT` ; une
  expression d'AST plus profonde que 512 (chaîne `1 + 1 + …` très longue)
  est refusée à la résolution, même si le parser l'accepte (LIM-029) ;
- arité héritée : la première définition ancêtre porteuse de contrats
  impose son arité positionnelle, même à travers une redéfinition
  intermédiaire sans contrat.
| limite de noeuds ou de profondeur | `SP_ERR_LIMIT` (16) |
| arène saturée pendant le parsing | `SP_ERR_OUT_OF_MEMORY` (17) |

`--dump-ast` imprime l'AST sur stdout après un parsing réussi (sortie 0),
sans exécution.

## Évaluateur (CP-08)

`src/eval.[ch]` (`sp_eval_program`, câblé derrière `vm.h` via
`sp_vm_run`) exécute le programme résolu :

- self racine = objet principal sans méthode utilisateur, porteur des
  `@ivar` de premier niveau (absente -> `nil`) ; frame racine avec les
  locales du programme, initialisées à `nil` (portée entière, ISS-002) ;
- arithmétique entière contrôlée (`checked.h`) : débordement ->
  `SP_ERR_INTEGER_OVERFLOW`, division/modulo par zéro ->
  `SP_ERR_DIVIDE_BY_ZERO`, division/modulo sémantique Ruby ;
- `&&`/`||` court-circuitent et valent l'opérande ; vérité Ruby (seuls
  `nil` et `false` sont faux) ; `!` retourne un booléen ;
- `if/elsif/else`, `while`, `break`, `next` ; `return` traverse les
  instructions (il n'est légal que dans une méthode, CP-09) ;
- affectations : locale, `@ivar`, `a[i]` avec l'ordre normalisé de
  grammar.md §3 (récepteur, index, valeur, bornes, écriture) ;
  `+=`/`-=` contrôlés ; lecture hors bornes -> `nil`, écriture hors
  bornes -> `SP_ERR_INDEX` ;
- builtins `puts`/`print` (sortie programme sur stdout, `fwrite`) ;
  `puts` termine chaque argument par `\n`, `print` jamais ; `nil`
  s'affiche comme ligne vide, `true`/`false`/entiers/chaînes comme
  CRuby ; pas d'inspection de tableau/objet (MVP) ;
- bornes d'exécution : `--max-steps=N` (pas d'évaluation, 0 =
  illimité) -> `SP_ERR_LIMIT` ; profondeur d'appel bornée par
  `--max-call-depth` ; garde de récursion d'évaluation (E-025) ->
  `SP_ERR_LIMIT` ; toute erreur arrête tout, la suite n'est jamais
  exécutée (première erreur gagne).

## Objets et méthodes (CP-09)

`src/eval.c` exécute le modèle objet minimal :

- `Classe.new(args)` : allocation de l'objet puis appel d'
  `initialize` (valeur de retour ignorée) ; sans `initialize`, `new`
  exige zéro argument. En cas d'échec (arité, erreur dans le
  constructeur), l'objet n'est jamais publié ;
- dispatch dynamique : méthode de la classe réelle d'abord, remontée
  parent -> racine (`sp_resolve_find_method`) ; une méthode utilisateur
  prime sur un builtin homonyme ; sinon `SP_ERR_NAME` ;
- héritage : classes uniques, parent défini avant l'enfant (resolver) ;
  méthodes héritées et surchargées, `self.m()` suit la classe réelle ;
- frames de méthode : paramètres liés par position (slots 0..n-1),
  locales stockées APRÈS les paramètres (aucune collision ; une locale
  ne peut pas écraser un paramètre), un paramètre est réaffectable
  comme une locale (`x = x + 1`, `x += 1`), `self` = récepteur, ivars
  par objet (absente -> `nil`) ; retour implicite = dernière
  instruction, ou valeur du `return` (traverse les boucles du corps) ;
- erreurs : méthode inconnue ou sur nil/bool/entier -> `SP_ERR_NAME`,
  arité -> `SP_ERR_ARITY`, `initialize` explicite refusé (resolver et
  runtime), méthodes de classe autres que `new` -> `SP_ERR_NAME` ;
- limites : chaque appel consomme un niveau de `--max-call-depth` et du
  garde combiné expressions+appels (`SP_EVAL_DEPTH_MAX`, garant de la
  pile C) -> `SP_ERR_LIMIT` ; la récursion pure est donc plafonnée à
  ~520 trames même avec un `--max-call-depth` élevé.

Hors MVP (jamais partiellement exécuté) :

- `String#[]`, comparaison d'ordre sur String, `Array#each`,
  inspection de tableau/objet -> `SP_ERR_UNSUPPORTED` ; valeur de
  classe nue -> `SP_ERR_UNSUPPORTED` (seul `Classe.new` existe).

## Contrats de méthode (CP-11)

`src/contract.c` exécute les contrats natifs (liste blanche résolue en
CP-07) via un évaluateur dédié qui **n'alloue jamais** (les littéraux
chaîne sont enveloppés sans copie) :

- `require [label:] expr` : précondition ; héritage en **OR** entre
  groupes parent -> enfant (le premier groupe vrai gagne, les suivants
  ne sont pas évalués), **AND** interne ; échec -> `SP_ERR_PRECONDITION`
  (exit 13), **le corps n'est jamais exécuté** (aucun effet de bord) ;
- `ensure [label:] expr` : postcondition ; **AND** parent -> enfant et
  interne ; `result` désigne la valeur de retour (explicite ou
  implicite) ; échec -> `SP_ERR_POSTCONDITION` (exit 14) ;
- `old(expr)` : capture avide, une fois par occurrence syntaxique et
  par appel (récursion indépendante), superficielle (les références
  sont partagées : capturer un scalaire comme `old(@a.length)` pour
  un historique) ;
- vérité Ruby (seuls `nil`/`false` sont faux) ; une ERREUR dans une
  clause (division par zéro, overflow...) propage avec son propre code,
  elle n'est jamais convertie en échec de contrat ;
- diagnostic positionné sur la clause, message citant le label, la
  méthode et la position d'appel ;
- `--contracts=off` : désactive require/ensure/old, jamais les
  contrôles mémoire ; la syntaxe des clauses reste validée.

### Invariants de classe (CP-12)

- `invariant [label:] expr` dans le corps d'une classe : composition
  **AND** racine -> enfant (l'invariant d'un parent s'applique à ses
  enfants), clauses en ordre source au sein d'une classe ; échec ->
  `SP_ERR_INVARIANT` (exit 15), diagnostic citant le label, la classe
  propriétaire et la position d'appel ;
- **frontière dynamique** : l'invariant n'est vérifié que si AUCUNE
  frame active ne sert le même objet — un appel interne (bare,
  `self.helper`, récursion) peut laisser l'objet transitoirement
  invalide, un appel depuis le programme ou un autre objet est une
  frontière ;
- à une frontière : invariant vérifié **avant** la précondition et
  **après** la postcondition ; un échec de précondition ne déclenche
  pas la vérification de sortie (objet inchangé) ;
- `new` : jamais d'invariant avant `initialize` (objet en
  construction), vérification après la postcondition du constructeur
  (ou après la création sans `initialize`) ; un échec => objet jamais
  publié ; `result` reste interdit dans un invariant (resolver) ;
- les invariants ne référencent ni paramètres, ni locales, ni
  `result`/`old` (liste blanche resolver, scope vide).

`examples/account.rb` : `150`, `40`, puis `sufficient_funds` (exit 13,
solde inchangé, invariant `balance_not_negative` actif).

## Chaînes et tableaux (CP-10)

`src/builtins.c` porte une table unique `{nom, récepteur, min_arity,
max_arity, fn}` : l'arité est vérifiée AVANT tout appel de la fonction
native (`SP_ERR_ARITY`, sans effet de bord). Une méthode utilisateur
prime toujours sur un builtin homonyme.

- String : `length`/`size` (octets utiles), `+` (concaténation dans
  une **nouvelle** chaîne, `SP_ERR_LIMIT` au plafond 16 MiB, sinon
  `SP_ERR_OUT_OF_MEMORY`), `+=` ; `==` via l'opérateur (égalité par
  octets, capable de contenir `\0` via fwrite) ;
- Array : `length`/`size`, `push(*valeurs)` (variadique comme CRuby,
  retourne le récepteur, croissance contrôlée jusqu'à
  `SP_MAX_ARRAY_LEN`), `pop` (`nil` si vide) ;
- `a[i]` : lecture hors plage → `nil`, index négatifs Ruby ;
- `a[i] = v` : index `0..len` accepté (`len` ajoute en fin, E-027
  clos), index négatif valide modifie, tout autre index →
  `SP_ERR_INDEX` sans écriture partielle (`sp_array_set_extend`) ;
- récepteurs sans builtin (entier, nil, booléen) : `SP_ERR_NAME` ;
- arithmétique portant sur un tableau/objet/classe (`[1] + [2]`,
  `objet + objet`) : `SP_ERR_UNSUPPORTED` explicite (pas un « entier
  attendu » trompeur) ;
- diagnostics : tous les builtins positionnent leurs erreurs sur
  l'appel (`fichier:ligne:colonne`), y compris `puts`/`print` d'un
  tableau.

Divergences MVP documentées : égalité d'Array par identité, pas de
`to_s`/`inspect` généralisé, pas d'opérateur `<` sur String,
`String#[]` et `Array#each` absents (`SP_ERR_UNSUPPORTED`),
`length`/`size` comptent les **octets** (CRuby : caractères UTF-8),
`pop(n)` absent (E-031).

## Lexer (CP-05)

`src/lexer.h` découpe la source en tokens localisés par span
`(offset, length)` ; le flux se termine toujours par `SP_TOK_EOF`. CRLF
compte pour un seul NEWLINE, EOF termine commentaire et dernière
instruction. STRING est décodé des échappements (`\n` `\t` `\\` `\"`
`\0` uniquement, sinon `SP_ERR_SYNTAX`) et INTEGER est remis sans les
`_` : la magnitude est stockée sans perte jusqu'à 2^63, le cas spécial
INT64_MIN étant jugé au parser (docs/grammar.md §5). Limites par token :

| Situation | Code |
|---|---|
| `{` `}` `|` (bloc/hash) | `SP_ERR_UNSUPPORTED` (5) |
| caractère inconnu, NUL brut, chaîne non terminée, échappement inconnu, CR isolé, zéro de tête, ivar mal formé | `SP_ERR_SYNTAX` (4) |
| un token > 1 Mio (`SP_MAX_TOKEN_BYTES`) | `SP_ERR_LIMIT` (16) |
| plus de 4 194 304 tokens (`SP_MAX_TOKENS`) | `SP_ERR_LIMIT` (16) |
| arène saturée pendant le décodage | `SP_ERR_OUT_OF_MEMORY` (17) |

## CLI

```sh
build/NINA-78 [options] <script.rb>
  --contracts=all|off    vérification des contrats (défaut : all)
  --heap-bytes=N         budget d'arène (défaut : 67108864)
  --max-call-depth=N     profondeur d'appel max (défaut : 2048)
  --max-steps=N          pas d'évaluation max, 0 = illimité (défaut : 0)
  --dump-ast             afficher l'AST après parsing (CP-06)
  --help, --version
```

Diagnostics sur **stderr**, sortie programme sur **stdout**. Codes de sortie : voir `docs/grammar.md` §6 (2 = usage, 4 = syntaxe, 13/14/15 = contrat, …).

## Exemple

Voir `examples/account.rb` : sortie `150`, `40`, puis échec de
précondition `sufficient_funds` (exit 13, solde inchangé) — contrats
exécutés depuis CP-11, invariants depuis CP-12.

## Feature Actor (CP-15…CP-21)

Concurrence par **mailboxes privées façon GCOS 8** (`DISCOVERY.md` §15,
`ACTOR_CODING_PLAN.md`) : un acteur = une VM/arène privée, les messages
sont copiés en profondeur d'une arène à l'autre, ordonnancement
coopératif déterministe sur un seul thread OS — aucun mutex, aucun flag
de thread, aucune mémoire partagée.

```ruby
w = actor_spawn("Worker", "run")   # handle (entier)
actor_send(w, "hello")             # deep-copy dans la mailbox de w
# dans l'acteur : msg = actor_receive()
```

Voir `examples/actor_demo.rb` (chaîne de montage 3 acteurs),
`examples/webserver_demo.rb` (mini-serveur web : `Array#each` spawn un
acteur `RequestHandler` par requête HTTP et lui poste la requête dans
sa mailbox — un gestionnaire par connexion, sans socket) et
`tests/actor/` (fixtures golden). Codes 19/20 : `SP_ERR_MAILBOX_FULL` /
`SP_ERR_ACTOR_DEAD` (`docs/grammar.md` §6/§8).

## Réseau réel (CP-30)

Sockets TCP POSIX en builtins bloquants : `tcp_listen(port)`,
`tcp_accept(l)`, `tcp_connect(host, port)`, `tcp_read(c, max)`,
`tcp_write(c, s)`, `tcp_close(c)`, plus `to_s(x)` et `actor_drain()`.
Serveur HTTP réel sur **:8080** avec un acteur par connexion :

```sh
./build/NINA-78 examples/webserver_real.rb &   # écoute :8080
./build/NINA-78 examples/webclient_demo.rb      # GET / -> 200 OK
kill %1
```

Réponse : `HTTP/1.1 200 OK ... hello from NINA-78 actor`. Smoke test
manuel (hors `make test`) : `sh tests/run_network.sh`. Prêt pour une
comparaison real-world (puma / wrk / ab) en HTTP/1.1 clair sur loopback
— voir `docs/grammar.md` §10 et `docs/limitations.md` LIM-041.

## Feature Blocs vivants (CP-22…CP-28)

`{|i| p(i)}` fonctionne vraiment (`DISCOVERY.md` §16,
`BLOCK_CODING_PLAN.md`) : un littéral de bloc est une **valeur de
première classe** (`b = {|i| ...}` puis `b.call(i)`), et
`Array#each { |x| ... }` — le test standard — **spawne un acteur par
élément** : chaque élément est deep-copié dans la mailbox d'un
acteur-bloc qui exécute le corps puis meurt. Les blocs sont **purs**
(pas de capture de locales englobantes), ce qui les rend délégables à
un acteur sans mémoire partagée. `each` est synchrone et déterministe
(vagues de `SP_ACTOR_MAX`), retourne le récepteur.

```ruby
a = [1, 2, 3]
a.each { |x| p(x) }        # 1 / 2 / 3 — un acteur spawned par élément
b = {|i| i + 1}
p(b.call(41))              # 42 — appel local synchrone du bloc
```

Benchmark wall-clock + mémoire (`examples/bench_each.rb`,
`clock_ms()`, pic RSS via `/usr/bin/time -l`) — 100 000 itérations,
même corps accumulant, contrôle `10000100000` :

Relevé complet CP-52 (macOS arm64, `clock_ms()` + pic RSS
`/usr/bin/time -l`, 100 000 itérations, même corps) :

| Runtime | `while` 100k (wall) | `each` 100k acteurs (wall) | Pic RSS boucle | Pic RSS acteurs | Taille artefact |
|---|---:|---:|---:|---:|---:|
| NINA-78 interprété (AST) | 7 ms | 71 ms | 2,75 Mo | 28,9 Mo | — |
| NINA-78 `--bytecode` (mémoire) | 5 ms | 72 ms | 2,75 Mo | 22,2 Mo | — |
| NINA-78 `run .nbc` | 5 ms | 80 ms | 2,74 Mo | 26,2 Mo | **707 / 945 o** |
| NINA-78 compilé C (`compile`) | 7 ms | 70 ms | 2,70 Mo | 28,8 Mo | 149 376 o |
| CRuby 3.0.0p0 | 3,0 ms | ~4,0 ms (`each` en ligne, pas d'acteurs) | 32,1 Mo | — | — |
| Spinel AOT natif `-O2` (relevé antérieur) | 0,05 ms | 0,10 ms | 2,8 MiB | 2,8 MiB | 285 Ko |

Relevé complet CP-54 contre **CRuby 4.0.10 (rvm, +PRISM)** — 29 suites de
tests vertes, 100 000 itérations, pic RSS `/usr/bin/time -l` :

| Implémentation | `while` 100k | `each`/acteurs 100k | Pic RSS | Artefact |
|---|---:|---:|---:|---:|
| NINA-78 AST | 8 ms | 98 ms | 28,9 Mo | — |
| NINA-78 `--bytecode` | 8 ms | 81 ms | 25,1 Mo | — |
| NINA-78 `--io=reactor` (CP-53) | 8 ms | 74 ms | 28,9 Mo | — |
| NINA-78 `--threads=8` (CP-54) | 8 ms | 318 ms (mutex domine sur petits messages) | 29,1 Mo | — |
| NINA-78 compilé C (`compile`) | 7 ms | 69 ms | 28,9 Mo | 184 Ko |
| CRuby 4.0.10 | 3,4 ms | 4,1 ms (`each` en ligne) | 19,7 Mo | — |
| CRuby 4.0.10 `--yjit` | 3,5 ms | 2,8 ms | 20,1 Mo | — |

Le `each` acteur-par-élément coûte ~0,7 µs/acteur en wall (71 ms/100k,
mémoire ~29 Mo après CP-51 : AST et littérales partagés read-only) :
le prix mesuré de l'isolation acteur (VM + arène privées, message
deep-copié), ~18× le `each` en ligne de CRuby — et ~0,05 ms/100k en
Spinel AOT natif. Mémoire bornée par les vagues de `SP_ACTOR_MAX`.
budget 64 MiB/acteur est un plafond). Voir `examples/each_demo.rb`,
`tests/blocks/` (fixtures golden), `docs/grammar.md` §9 et
`DISCOVERY.md` §16.4.

**Comparaison HTTP réelle vs puma** (`ab`, :8080, même corps 24 octets,
`Connection: close`) : NINA-78 (`webserver_real.rb`, 1 acteur par
connexion) **8 349 req/s à -c 1, 21 813 req/s à -c 10, 0 échec** ;
puma 8.1.4 (ruby 4.0.10) 7 190 req/s à -c 1, 5 975 req/s à -c 10.
Détails : `DEVLOG.md` (CP-30 suite 2), `docs/grammar.md` §10.

**CP-56 — REGAL vs puma, page 100 Ko + 16 images (set complet)** :
REGAL compilé **216-240 ms** vs puma **247-269 ms** (17 URLs x 20,
~162 Mo). **req/sec classique** (`ab -c 10`, 0 failed) : REGAL compilé
**6 259 req/s (-n 50), 8 348 req/s (-n 300)** vs puma **3 895 / 4 948
req/s**. Keep-alive HTTP/1.1 (CP-55), reset client toléré (ISS-057
fixé). Détails : `DEVLOG.md` CP-55/56, `tests/run_www_bench.sh`,
`tests/run_reqsec_bench.sh`.

## REGAL : mini-framework web « Rack-like » (CP-31)

Inspiré de la [SPEC Rack](https://rack.github.io/rack/main/SPEC_rdoc.html),
adapté à NINA-78 (pas de Hash, pas de `require`) — spec complète :
`docs/regal_spec.md`. Une app REGAL est une `class MonApp < RegalApp`
avec `call(env) -> [status, headers, body]` ; `env` est un objet
`Request` (`env.path`, `env.query`, `env.method`, `env.header("Host")`…).
Nouveau builtin `String#split(sep)`. Le serveur spawne **un acteur par
connexion** (l'app elle-même, héritant de `RegalApp#handle`) :

```sh
sh tests/run_regal.sh    # concatène examples/regal.rb + regal_app.rb, teste :8080
```

## Compilateur : `NINA-78 compile` (CP-32)

Un `.rb` devient un **exécutable autonome** : la source est embarquée
dans un `.c` généré, compilé avec `cc` contre `build/libNINA-78.a`
(override : variable `NINA78_LIB`). L'exécutable passe par le même
pipeline `sp_run_source()` que l'interpréteur — sortie identique :

```sh
./build/NINA-78 compile examples/actor_demo.rb -o build/actor_exec
./build/actor_exec        # même sortie que ./build/NINA-78 examples/actor_demo.rb
sh tests/run_compile.sh   # vérifie l'égalité des sorties
```

## CP-33 — REGAL compilé vs puma + benchmark 100k (wall + RSS + taille)

`sh tests/run_regal_bench.sh` (REGAL compilé sur :8080) vs
`sh tests/run_puma_bench.sh` (puma 8.1.4), ab, 0 failed des deux côtés :
REGAL compilé **2 468 req/s (-c1) / 3 484 (-c10)** ; puma 2 150 / 3 565.
Benchmark 100k complet (wall + pic RSS + taille, `tmp/run_bench.sh`) :
NINA-78 boucle 11 ms / 8,6 MiB ; 100k acteurs 2 911 ms / 36,9 MiB ;
compilé identique (148 Ko) ; CRuby 3.0.0 3,6 ms / 32,0 MiB ; CRuby
3.3.14 3,8 ms / 16,3 MiB (yjit 2,6 ms each) ; Spinel AOT 0,05 ms /
2,8 MiB / 285 Ko. Détails : `DEVLOG.md` CP-33.

## Bytecode stack-machine (CP-37…CP-41)

`NINA-78 compile --bytecode app.rb -o app.nbc` puis `NINA-78 run app.nbc`
(ou `NINA-78 --bytecode app.rb`) : codegen AST -> bytecode plat + VM pile
dédiée (`src/codegen.c`, `src/bcvm.c`, `src/bcfile.c`). Golden suite
rejouée en bytecode : `sh tests/run_golden_bc.sh`. Boucle 100k : 5 ms en
bytecode vs 8 ms interprété. Acteurs/contrats non supportés en bytecode
(LIM-047).

### CP-44 — REGAL en bytecode vs puma (même session, ab sur :8080)

REGAL bytecode (.nbc) **11 586 req/s (-c1) / 27 368 (-c10)**, 0 échec ;
REGAL compilé C 6 546 / 10 025 ; puma 8.1.4 8 665 / 6 977.
`sh tests/run_regal_bc_bench.sh`.

### CP-45 — gros payloads depuis ./www (read_file)

Nouveau builtin `read_file(path)`. `sh tests/gen_www.sh` génère ./www
(100 Ko + 16×500 Ko) ; REGAL bytecode les sert : page HTML 7 721 req/s
vs puma 4 800 req/s (ab -c 10). `sh tests/run_big_bench.sh` vs
`sh tests/run_puma_big_bench.sh`.

### CP-47 — benchmark 100k en bytecode (wall + RSS + taille)

Bytecode (`run .nbc`) : boucle 100k **5 ms**, 100k acteurs **72 ms**,
RSS **20,4 MiB**, .nbc **1,6 Ko** — vs interprété 8-10 ms / 2 302 ms /
34,5 MiB. Soit ~32x plus rapide et ~40 % moins de mémoire.
