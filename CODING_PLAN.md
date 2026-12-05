# Coding plan — Spinelite

**But :** transformer `DISCOVERY.md` en ordre d’implémentation exécutable.  
**Langage :** C17, bibliothèque standard seulement.  
**Principe d’ordonnancement :** chaque incrément produit du code compilable, testé et utilisable ; on ne commence pas l’incrément suivant tant que sa porte de sortie n’est pas verte.

Ce plan fige les choix nécessaires au codage. En cas de contradiction avec la discovery, ce document est la référence d’implémentation ; toute divergence doit être reportée dans `DISCOVERY.md`. Le registre `issues.md` liste les décisions de spécification restant à fermer, les limitations acceptées et les risques résiduels ; les points qu’il rattache à un ticket font partie de sa porte de sortie.

---

## 1. Règles d’exécution

1. **Tester avant d’élargir.** Chaque ticket ajoute ses tests en même temps que son code.
2. **Un seul chemin d’allocation.** Aucun module hors `arena.c` n’appelle `malloc`, `calloc`, `realloc` ou `free`.
3. **Aucune variante non vérifiée.** Pas de macro « unchecked » pour gagner en vitesse dans le MVP.
4. **Pas de fonctionnalité implicite.** Un token non supporté est une erreur de syntaxe, pas un identifiant ou un appel de méthode.
5. **Pas de pointeur nu dans les structures du langage.** AST, classes, méthodes et frames utilisent des identifiants contrôlés ; les objets runtime utilisent des pointeurs d’arène stables.
6. **Une erreur est collante.** `vm_set_error()` conserve la première erreur ; les couches supérieures ne l’écrasent pas.
7. **Aucun `exit()` hors de `main`.** Les erreurs remontent par `SpStatus`/`EvalResult`.
8. **Aucun avertissement supprimé.** Une exception de compilation doit être justifiée dans le code et le README.
9. **Pas de dépendance de test au runtime.** L’interpréteur reste exécutable sans CRuby ; CRuby sert seulement d’oracle de développement pour les programmes sans contrat.
10. **Chaque ticket est un commit vert.** Le message peut suivre `feat(scope): ...`, `test(scope): ...`, etc.

---

## 2. Décisions figées pour le MVP

| Sujet | Décision |
|---|---|
| Parser | Lexer + descente récursive + Pratt, aucun Prism |
| Exécution | Tree-walking, une frame par appel |
| Nombres | `int64_t`, overflow = erreur, pas de bigint |
| Chaînes | bytes UTF-8/ASCII, longueur explicite, immuables |
| Objets | champs `@ivar` dynamiques par nom interné |
| Héritage | une seule classe parente |
| Contrats | syntaxe en prologue de méthode |
| Invariants | vérifiés aux frontières observables et après `new` |
| Mémoire | arène monotone, plafonnée, détruite en fin de VM |
| GC | hors MVP ; obligatoire avant REPL/serveur |
| Exceptions Ruby | hors MVP ; erreurs fatales structurées |
| `puts` | appelle `puts(expr)`, parenthèses obligatoires |
| Builtins | liste fermée dans `builtins.c` |
| Tests | C pour l’unitaire, shell + fixtures pour le reste |
| Build | Makefile portable, GCC et Clang |

### 2.1 Hors périmètre de codage initial

Ne pas coder pendant ce plan : blocs, `yield`, lambdas, symbols, hashes, floats, `super`, mixins, `begin/rescue/ensure`, `attr_*`, `send`, `eval`, regexp, fichiers, threads, FFI, GC, bytecode, optimisation, REPL.

Toute demande qui touche ces éléments ouvre un nouveau plan après le MVP.

---

## 3. Arborescence cible

```text
.
├── Makefile
├── README.md
├── DISCOVERY.md
├── CODING_PLAN.md
├── docs/
│   ├── grammar.md
│   ├── contracts.md
│   └── limitations.md
├── examples/
│   └── account.rb
├── src/
│   ├── config.h
│   ├── checked.h
│   ├── checked.c
│   ├── arena.h
│   ├── arena.c
│   ├── diag.h
│   ├── diag.c
│   ├── value.h
│   ├── value.c
│   ├── object.h
│   ├── object.c
│   ├── ast.h
│   ├── ast.c
│   ├── lexer.h
│   ├── lexer.c
│   ├── parser.h
│   ├── parser.c
│   ├── resolve.h
│   ├── resolve.c
│   ├── env.h
│   ├── env.c
│   ├── contract.h
│   ├── contract.c
│   ├── eval.h
│   ├── eval.c
│   ├── builtins.h
│   ├── builtins.c
│   ├── vm.h
│   ├── vm.c
│   └── main.c
└── tests/
    ├── test.h
    ├── run_unit.sh
    ├── run_golden.sh
    ├── unit/
    ├── golden/
    ├── contracts/
    ├── errors/
    ├── safety/
    └── fuzz/
```

`vm.h` est le seul header que `main.c` inclut pour exécuter un programme. Les headers sont privés au projet : pas d’API publique stable avant le MVP.

### 3.1 Commandes

```sh
make                  # build/spinelite + libspinelite.a
make test             # unitaires + golden + contrats + erreurs
make test-asan        # tests avec ASan/UBSan/LSan
make fuzz             # fuzzers Clang, si disponible
make clean
```

Le Makefile expose au minimum :

```make
CC       ?= cc
CSTD     ?= -std=c17
CFLAGS   ?= -O2 -g
WARN     := -Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror \
            -Wstrict-prototypes -Wmissing-prototypes
SANFLAGS := -fsanitize=address,undefined -fno-omit-frame-pointer
```

La cible `test` ne dépend ni de Python ni de CRuby.

---

## 4. Conventions internes à figer

### 4.1 Nommage et types

```c
typedef uint32_t SpNodeId;
typedef uint32_t SpSymbolId;
typedef uint32_t SpClassId;
typedef uint32_t SpMethodId;

#define SP_NODE_NONE UINT32_MAX
#define SP_SYMBOL_NONE UINT32_MAX
#define SP_CLASS_NONE UINT32_MAX
#define SP_METHOD_NONE UINT32_MAX
```

- Toute fonction publique interne porte le préfixe `sp_`.
- Toute fonction non exportée est `static`.
- Les entrées sont `const` quand elles ne sont pas modifiées.
- Les sorties sont des paramètres pointeurs non nuls, sauf API documentée.
- En cas d’échec, une sortie n’est pas modifiée. L’appelant initialise toujours ses sorties.
- Les tailles et indices sont des `size_t`; les entiers Ruby sont des `int64_t`.
- Aucun `int` ne sert à stocker une taille ou un index.

### 4.2 Statut et erreur

```c
typedef enum {
  SP_OK = 0,
  SP_ERR = 1
} SpStatus;

typedef enum {
  SP_ERR_NONE = 0,
  SP_ERR_USAGE,
  SP_ERR_IO,
  SP_ERR_SYNTAX,
  SP_ERR_UNSUPPORTED,
  SP_ERR_RESOLVE,
  SP_ERR_TYPE,
  SP_ERR_NAME,
  SP_ERR_ARITY,
  SP_ERR_INDEX,
  SP_ERR_INTEGER_OVERFLOW,
  SP_ERR_DIVIDE_BY_ZERO,
  SP_ERR_PRECONDITION,
  SP_ERR_POSTCONDITION,
  SP_ERR_INVARIANT,
  SP_ERR_LIMIT,
  SP_ERR_OUT_OF_MEMORY,
  SP_ERR_INTERNAL
} SpErrorCode;
```

`SpError` contient au minimum le code, la position, un message fixe rempli avec `snprintf`, et un indicateur de troncature. `vm_set_error()` garde la première erreur. La pile d’appels est lue depuis les frames, sans allocation au moment du diagnostic.

### 4.3 Arithmétique contrôlée

```c
bool sp_i64_add(int64_t a, int64_t b, int64_t *out);
bool sp_i64_sub(int64_t a, int64_t b, int64_t *out);
bool sp_i64_neg(int64_t a, int64_t *out);
bool sp_i64_mul(int64_t a, int64_t b, int64_t *out);
bool sp_i64_div(int64_t a, int64_t b, int64_t *out);  /* sémantique Ruby */
bool sp_i64_mod(int64_t a, int64_t b, int64_t *out);  /* sémantique Ruby */
bool sp_size_add(size_t a, size_t b, size_t *out);
bool sp_size_mul(size_t a, size_t b, size_t *out);
bool sp_i64_to_size(int64_t v, size_t *out);
bool sp_size_to_i64(size_t v, int64_t *out);
```

`sp_i64_div` et `sp_i64_mod` implémentent la division entière Ruby (arrondi vers moins l’infini), pas la troncature C. Les cas `INT64_MIN / -1` et division par zéro échouent avant l’opération C.

### 4.4 Arène

```c
typedef struct SpArena SpArena;

bool sp_arena_init(SpArena *a, size_t limit_bytes);
void *sp_arena_alloc(SpArena *a, size_t bytes);
char *sp_arena_strndup(SpArena *a, const char *s, size_t len);
void sp_arena_destroy(SpArena *a);
size_t sp_arena_used(const SpArena *a);
```

Garanties :

- retour `NULL` si allocation impossible ou plafond dépassé ;
- mémoire retournée alignée pour tout type standard ;
- mémoire mise à zéro ;
- aucune libération individuelle ;
- `sp_arena_destroy` est idempotente ;
- aucun pointeur ne survit à `sp_arena_destroy`.

Le test du plafond utilise un champ de configuration `alloc_fail_at` pour les builds de test, contrôlé dans l’arène, jamais dans le code métier.

### 4.5 Valeurs

```c
typedef enum {
  SP_VALUE_NIL,
  SP_VALUE_BOOL,
  SP_VALUE_INT,
  SP_VALUE_STRING,
  SP_VALUE_ARRAY,
  SP_VALUE_OBJECT,
  SP_VALUE_CLASS
} SpValueTag;

typedef struct SpValue {
  SpValueTag tag;
  union {
    bool boolean;
    int64_t integer;
    SpString *string;
    SpArray *array;
    SpObject *object;
    SpClassId klass;
  } as;
} SpValue;
```

Constructeurs et accesseurs vivent dans `value.c`. Aucun accès direct au membre d’union hors de `value.c`/`object.c`. Toutes les `SpValue` sont initialisées avant lecture, même à `nil`.

```c
typedef enum {
  SP_FLOW_VALUE,
  SP_FLOW_RETURN,
  SP_FLOW_BREAK,
  SP_FLOW_NEXT,
  SP_FLOW_ERROR
} SpFlowKind;

typedef struct {
  SpFlowKind kind;
  SpValue value;
} SpEvalResult;
```

### 4.6 AST et slots

`SpNode` contient `kind`, `span`, des `SpNodeId` et des listes d’enfants allouées dans l’arène. `ast_get(vm, id)` contrôle l’identifiant. Aucun `SpNode *` n’est conservé dans une autre structure.

Le resolver remplace les noms par des slots :

- une lecture/écriture locale devient `LOCAL_REF {slot}` ;
- un paramètre de contrat devient `PARAM_REF {index}` ;
- une ivar devient `IVAR_REF {symbol}` ;
- une méthode devient `CALL {receiver, symbol, args, block=none}` ;
- `result` devient `RESULT_REF` ;
- `old(expr)` devient `OLD_REF {old_slot}` après préparation de la frame.

La liaison par position des paramètres de contrat est obligatoire : le contrat d’une classe parente ne dépend jamais du nom choisi par une redéfinition enfant.

### 4.7 Frames

```c
typedef struct SpFrame {
  struct SpFrame *caller;
  SpMethodId method;
  SpClassId owner;
  SpValue self;
  SpValue *locals;
  size_t local_count;
  SpValue result;
  struct {
    SpNodeId node;
    SpValue value;
  } *old_values;
  size_t old_count;
  SpNodeId call_site;
  bool constructor;
  bool explicit_receiver;
} SpFrame;
```

La frame est allouée dans l’arène pour que son adresse reste stable pendant la récursion. Une pile de frames chaînée évite la réallocation d’un tableau de frames.

### 4.8 Classes et méthodes

Les classes et méthodes sont stockées dans des pools indexés (`SpClassId`, `SpMethodId`), pas dans des tableaux de structures exposés. Une classe contient :

- nom interné ;
- parent `SpClassId` ou none ;
- liste de `SpMethodId` déclarées localement ;
- liste de clauses `invariant` ;
- position source.

Chaque instance possède ses propres entrées `@ivar` recherchées par symbole, sans slot fixe global ni table d’ivars partagée par la classe.

Une méthode contient nom, paramètres, nombre de slots locaux, corps, préconditions, postconditions et label de classe. La recherche de méthode remonte la chaîne des parents avec une limite de profondeur.

---

## 5. Grammaire gelée du MVP

La grammaire complète est écrite dans `docs/grammar.md`. Version de travail :

```ebnf
program          = { newline | top_statement } EOF ;
top_statement    = class_def | statement ;
statement        = if_stmt | while_stmt | return_stmt
                 | break_stmt | next_stmt | expression terminator ;

class_def        = "class" CLASS_NAME [ "<" CLASS_NAME ] newline
                   { newline | invariant_clause | method_def }
                   "end" terminator ;

method_def       = "def" METHOD_NAME [ "(" [ param_list ] ")" ] newline
                   { require_clause | ensure_clause }
                   { newline | statement }
                   "end" newline ;

param_list       = METHOD_NAME { "," METHOD_NAME } ;
invariant_clause = "invariant" [ label ":" ] expression newline ;
require_clause   = "require"   [ label ":" ] expression newline ;
ensure_clause    = "ensure"    [ label ":" ] expression newline ;
label            = METHOD_NAME ;

if_stmt          = "if" expression newline { statement }
                   { "elsif" expression newline { statement } }
                   [ "else" newline { statement } ]
                   "end" terminator ;
while_stmt       = "while" expression newline { statement }
                   "end" terminator ;
return_stmt      = "return" [ expression ] terminator ;
break_stmt       = "break" terminator ;
next_stmt        = "next" terminator ;
terminator       = NEWLINE | EOF ;

expression       = assignment ;
assignment       = logical_or [ assign_op assignment ] ;
assign_op        = "=" | "+=" | "-=" ;
logical_or       = logical_and { "||" logical_and } ;
logical_and      = equality { "&&" equality } ;
equality         = comparison { ( "==" | "!=" ) comparison } ;
comparison       = additive { ( "<" | "<=" | ">" | ">=" ) additive } ;
additive         = multiplicative { ( "+" | "-" ) multiplicative } ;
multiplicative   = unary { ( "*" | "/" | "%" ) unary } ;
unary            = ( "!" | "-" ) unary | postfix ;
postfix          = primary { "[" expression "]"
                           | "." METHOD_NAME [ "(" [ arg_list ] ")" ] } ;
primary          = INTEGER | STRING | "nil" | "true" | "false"
                 | "self" | METHOD_NAME [ "(" [ arg_list ] ")" ]
                 | IVAR | CLASS_NAME
                 | "(" expression ")"
                 | "[" [ arg_list ] "]"
                 | "old" "(" expression ")"
                 | "result" ;
arg_list         = expression { "," expression } ;
```

Règles sémantiques attachées :

- un appel avec argument exige des parenthèses ; un nom seul peut être une locale ou un appel à zéro argument ;
- une ligne vide est significative seulement comme séparateur ;
- le newline final peut manquer : `EOF` termine la dernière instruction et le dernier `end` de classe ou de bloc de contrôle ;
- les fichiers CRLF sont acceptés et un CRLF compte comme un newline ;
- une définition de classe n’est autorisée qu’au niveau programme ; toutes les classes précèdent la première instruction exécutable ;
- la classe parente d’un `<` doit être définie avant la classe enfant ;
- les seules constantes sont les noms de classes ;
- les seules chaînes sont littérales, sans interpolation ;
- les seuls entiers littéraux sont décimaux, avec `_` de lisibilité ; un zéro de tête autre que `0` est refusé ;
- une classe ne peut pas être rouverte ni dupliquée et un nom de méthode ne peut pas être dupliqué dans une même classe ;
- `@ivar` et `self` sont valides au niveau programme : le `self` racine est un objet principal sans méthode utilisateur ;
- une méthode `initialize` n’expose pas `result` ; un `return` explicite y est autorisé mais sa valeur est ignorée par `new` ;
- un `return` n’est valide que dans une méthode ;
- `break` et `next` ne sont valides que dans une boucle ;
- `old` et `result` sont interdits dans `require` et `invariant` ; `old(result)` est interdit ;
- les contrats ne peuvent référencer que paramètres, `self`, ivars, `result`/`old` autorisés et opérateurs purs ;
- `length`, `size` et `@ivar` sont les seuls appels/accès autorisés dans un contrat.

Le parser refuse `require "file"` dans un prologue de méthode : les contrats ne sont pas des chargements de fichiers. Le chargement de fichiers est hors MVP.

---

## 6. Vue d’ensemble des incréments

| ID | Incrément | Dépend de | Taille indicative |
|---|---|---|---:|
| CP-00 | Spécification, grammaire, fixtures | — | 0,5 j |
| CP-01 | Squelette build + CLI + test harness | CP-00 | 0,5 j |
| CP-02 | Arithmétique et conversions contrôlées | CP-01 | 1 j |
| CP-03 | Arène, diagnostics, lecture source | CP-01, CP-02 | 1 j |
| CP-04 | Valeurs et objets de base | CP-03 | 1,5 j |
| CP-05 | Lexer | CP-03, CP-04 | 1,5 j |
| CP-06 | AST et parser complet | CP-05 | 3 j |
| CP-07 | Resolver et tables sémantiques | CP-06 | 2,5 j |
| CP-08 | Évaluateur expressions/contrôle | CP-04, CP-07 | 2 j |
| CP-09 | Classes, méthodes, objets | CP-08 | 2,5 j |
| CP-10 | Builtins String/Array et I/O | CP-09 | 1,5 j |
| CP-11 | Préconditions/postconditions | CP-07, CP-09 | 2,5 j |
| CP-12 | Invariants et héritage | CP-11 | 1,5 j |
| CP-13 | Durcissement, fuzz, sanitizers | CP-12 | 2 j |
| CP-14 | Audit final et documentation | CP-13 | 1 j |

Les durées sont des ordres de grandeur pour une personne, pas un engagement. Un ticket peut être découpé, jamais fusionné avec un ticket dont il dépend sans mettre à jour les portes de sortie.

---

## 7. Tickets d’implémentation

### CP-00 — Geler la grammaire et les fixtures

**Objectif :** éliminer les ambiguïtés avant d’écrire du C.

**Fichiers :**
- `docs/grammar.md`
- `docs/contracts.md`
- `examples/account.rb`
- fixtures squelette dans `tests/contracts/` et `tests/errors/`

**Travail :**
1. Recopier la grammaire de la section 5 avec exemples acceptés/refusés.
2. Définir les formes exactes de diagnostic et les codes de sortie.
3. Créer les fixtures de contrats : précondition, postcondition, `result`, `old`, héritage, invariant, `ensure` Ruby futur.
4. Créer les fixtures de refus : accolade de bloc, hash, float, `super`, `eval`, mauvais contexte `old`/`result`.
5. Valider que `examples/account.rb` respecte la grammaire et que les exemples sont cohérents avec les tests.

**Porte de sortie :**
- revue de la grammaire faite ;
- aucune fixture n’utilise de syntaxe absente de l’EBNF ;
- les examples savent distinguer Ruby actuel, contrat et fonction non supportée.

---

### CP-01 — Squelette, CLI, cycle de vie de la VM

**Objectif :** un binaire qui démarre, valide ses options et se détruit proprement, sans encore interpréter du Ruby.

**Fichiers :**
- `Makefile`
- `src/config.h`
- `src/vm.h`, `src/vm.c`
- `src/main.c`
- `tests/test.h`, `tests/run_unit.sh`, `tests/run_golden.sh`
- `README.md`, `.gitignore`

**Travail :**
1. Créer `build/libspinelite.a` et `build/spinelite`.
2. Ajouter les options : `--contracts=all|off`, `--heap-bytes=N`, `--max-call-depth=N`, `--max-steps=N`, `--dump-ast`, `--help`, `--version`.
3. Refuser les options inconnues et les fichiers absents avec le code 2 ; les diagnostics vont sur stderr et la sortie programme sur stdout.
4. Implémenter `vm_init`, `vm_destroy` idempotent, et les premiers champs de `SpVM`.
5. Écrire un mini harness C (`ASSERT_TRUE`, `ASSERT_EQ`, `ASSERT_STATUS`) et un runner shell.
6. Ajouter les cibles `test`, `test-asan` et un placeholder `fuzz`.
7. Ajouter un test « aucune allocation ne fuit à la destruction » exécuté sous LSan plus tard.

**Porte de sortie :**
- `make` passe avec `-Werror` ;
- `build/spinelite --help` affiche les options sans allocation non libérée ;
- fichier absent → code 2 et message clair ;
- `make test` exécute au moins un test unitaire et un test de CLI.

---

### CP-02 — Arithmétique contrôlée

**Objectif :** garantir qu’aucun dépassement C n’est exécuté.

**Fichiers :**
- `src/checked.h`, `src/checked.c`
- `tests/unit/checked_test.c`
- `tests/safety/checked_boundaries.c`

**Travail :**
1. Implémenter les additions/soustractions/négations/multiplications signées.
2. Implémenter les conversions `int64_t`/`size_t` dans les deux sens.
3. Implémenter la division et le modulo Ruby, y compris les nombres négatifs.
4. Ajouter les cas `INT64_MIN`, `INT64_MAX`, `-1`, zéro et les tailles extrêmes.
5. Vérifier qu’un échec ne modifie pas la sortie.
6. Activer ASan/UBSan sur les tests.

**Porte de sortie :**
- tous les cas limites passent ;
- `INT64_MIN / -1`, `INT64_MIN % -1`, `INT64_MIN - 1` et `INT64_MAX + 1` échouent avant l’opération C ;
- aucun test ne produit d’UB sous UBSan ;
- la division et le modulo reproduisent CRuby pour des valeurs positives et négatives.

---

### CP-03 — Arène, diagnostics et lecture de source

**Objectif :** centraliser la propriété mémoire et les erreurs avant le parser.

**Fichiers :**
- `src/arena.h`, `src/arena.c`
- `src/diag.h`, `src/diag.c`
- `src/vm.h`, `src/vm.c`
- `tests/unit/arena_test.c`
- `tests/unit/diag_test.c`
- `tests/safety/oom_test.c`

**Travail :**
1. Implémenter les blocs d’arène, le plafond, les compteurs d’utilisation et la destruction.
2. Vérifier l’alignement et le zéro-initialisation.
3. Ajouter le hook de test `alloc_fail_at`.
4. Implémenter `sp_vm_read_file` avec taille maximale et `ferror`/`fclose` sur tous les chemins.
5. Implémenter `SpError`, `vm_set_error` (première erreur gagnante), `diag_print` et la troncature sûre.
6. Ajouter `--dump-ast` à la CLI comme option acceptée mais pas encore fonctionnelle, avec erreur explicite.

**Porte de sortie :**
- allocation à la Nième tentative → `SP_ERR_OUT_OF_MEMORY`, aucun crash ;
- fichier vide, fichier trop grand, répertoire, fichier inexistant → erreur contrôlée ;
- LSan propre après succès, échec, OOM et double `vm_destroy` ;
- aucun `malloc`/`free` en dehors de `arena.c` (vérification par grep en CI locale).

---

### CP-04 — Valeurs, chaînes, tableaux, objets

**Objectif :** disposer des types runtime avant l’évaluateur.

**Fichiers :**
- `src/value.h`, `src/value.c`
- `src/object.h`, `src/object.c`
- `tests/unit/value_test.c`
- `tests/unit/object_test.c`
- `tests/safety/bounds_test.c`

**Travail :**
1. Implémenter les constructeurs et accesseurs de `SpValue`.
2. Implémenter `SpString` avec `len`, `capacity`, bytes explicites et croissance contrôlée.
3. Implémenter `SpArray` avec `len`, `capacity`, éléments `SpValue` et croissance contrôlée.
4. Implémenter `SpObject` : classe, liste d’ivars internés, croissance contrôlée.
5. Implémenter la vérité Ruby (`nil`/`false` seulement faux).
6. Implémenter l’égalité MVP : entiers/booléens/nil par valeur, chaînes par bytes, tableaux/objets par identité.
7. Implémenter les helpers de bornes et d’index Ruby (négatifs inclus), avec `IndexError` pour les écritures invalides.
8. Ajouter `String#length`, `Array#length`, `Array#push`, `Array#pop`, `Array#[]` et `Array#[]=` comme fonctions C internes, pas encore comme builtins résolus.

**Porte de sortie :**
- zéro-initialisation, alignement et croissance vérifiés aux limites ;
- un index négatif valide est normalisé sans dépassement ;
- un index hors bornes ne produit jamais d’accès C hors bornes ;
- tous les tests passent avec ASan ;
- aucune allocation directe hors `arena.c`.

---

### CP-05 — Lexer

**Objectif :** transformer la source en tokens complets et localisés.

**Fichiers :**
- `src/lexer.h`, `src/lexer.c`
- `tests/unit/lexer_test.c`
- `tests/fuzz/fuzz_lexer.c`
- fixtures `tests/errors/lex_*.rb`

**Travail :**
1. Définir `SpTokenKind`, `SpToken` (kind, span, bytes pour identifiant/chaîne/int).
2. Implémenter espaces, commentaires `#`, newlines, identifiants, classes, ivars, labels, entiers, chaînes et opérateurs ; accepter LF et CRLF et considérer EOF comme fin de commentaire/d'instruction.
3. Gérer les échappements `\n`, `\t`, `\\`, `\"`, `\0`; refuser les échappements inconnus.
4. Refuser les chaînes non terminées, les NUL bruts et les tokens trop longs ; les entiers sont validés selon la magnitude définie au point 7, pas directement contre `INT64_MAX`.
5. Utiliser des `(offset, length)` vers la source, jamais `strlen` pour les tokens.
6. Ajouter les tokens de contrat : `require`, `ensure`, `invariant`, `old`, `result`.
7. Stocker la magnitude entière sans perte jusqu’à `2^63` afin que `-9223372036854775808` devienne `INT64_MIN` au parser ; toute autre valeur hors `int64_t` est refusée.
8. Brancher le fuzzer lexer avec limite de taille.

**Porte de sortie :**
- tous les tokens de la grammaire sont couverts ;
- EOF et NUL en fin de source ne provoquent aucune lecture hors buffer ;
- un fichier de 8 Mio et un token de 1 Mio échouent proprement ou respectent la limite documentée ;
- fuzz lexer : jamais de crash, de boucle infinie ni de lecture OOB.

---

### CP-06 — AST et parser complet

**Objectif :** parser tout le MVP, y compris les contrats, et produire une AST inspectable.

**Fichiers :**
- `src/ast.h`, `src/ast.c`
- `src/parser.h`, `src/parser.c`
- `tests/unit/parser_test.c`
- `tests/errors/syntax_*`
- `docs/grammar.md`
- `tests/fuzz/fuzz_parser.c`

**Travail :**
1. Définir les `SpNodeKind` : programme, classe, méthode, contrat, expression, affectation, appels, contrôle, littéraux, refs.
2. Implémenter `ast_new`, `ast_get`, `ast_add_child`, `ast_dump` borné.
3. Implémenter la descente récursive pour classes/méthodes/contrats/instructions.
4. Implémenter Pratt avec précédence et associativité de la section 5.
5. Implémenter les appels `recv.name(...)`, `name(...)`, les index `[]` et les littéraux de tableau.
6. Refuser explicitement tout token hors grammaire, toute syntaxe de bloc/hash/float/interpolation.
7. Implémenter `--dump-ast` et ses tests de fumée.
8. Conserver chaque `SourceSpan` sur les nœuds et les clauses.
9. Limiter la profondeur syntaxique et le nombre de nœuds.

**Porte de sortie :**
- `examples/account.rb` parse sans erreur ;
- chaque fixture de refus produit `SP_ERR_UNSUPPORTED` ou `SP_ERR_SYNTAX` avec la bonne ligne ;
- `--dump-ast` n’affiche que des nœuds de la grammaire ;
- la récursion profonde échoue avec `SP_ERR_LIMIT`, pas par stack overflow ;
- fuzz parser : aucune lecture hors buffer, aucune boucle infinie.

---

### CP-07 — Resolver et tables sémantiques

**Objectif :** transformer l’AST syntaxique en programme exécutable, sans encore exécuter.

**Fichiers :**
- `src/resolve.h`, `src/resolve.c`
- `src/vm.h`, `src/vm.c`
- `tests/unit/resolve_test.c`
- `tests/errors/resolve_*`

**Travail :**
1. Interner tous les symboles d’identifiants, ivars, classes et méthodes.
2. Construire les pools de classes et méthodes ; refuser doublons, parents inconnus, parents définis après l’enfant, cycles, méthodes dupliquées et paramètres dupliqués.
3. Allouer les slots de paramètres et de locales ; les affectations dans les branches appartiennent à la portée méthode.
4. Résoudre les accès aux classes et les noms de méthodes, sans figer la méthode cible : le dispatch reste dynamique.
5. Réécrire les références de contrat en `PARAM_REF(index)`, `IVAR_REF(symbol)`, `RESULT_REF`, `OLD_REF`.
6. Vérifier les contextes de `result`, `old`, `return`, `break`, `next`, y compris l’interdiction de `old(result)`.
7. Vérifier la pureté des expressions de contrat et l’interdiction des appels utilisateur.
8. Vérifier que les redéfinitions héritant de contrats gardent la même arité positionnelle.
9. Vérifier qu’une méthode `initialize` n’expose pas `result` ; un `return` explicite avec valeur y est accepté mais ignoré par `new`.
10. Préparer les métadonnées d’héritage nécessaires aux contrats et invariants.

**Porte de sortie :**
- toutes les fixtures valides se résolvent ;
- cycle d’héritage, doublon de classe, doublon de méthode, parent inconnu ou défini après l’enfant, `old` dans `require`, `result` dans `invariant`, `old(result)` et `break` hors boucle sont refusés avec un diagnostic précis ;
- deux méthodes qui utilisent le même nom local obtiennent des slots indépendants ;
- aucune exécution implicite n’a encore lieu.

---

### CP-08 — Évaluateur expressions, contrôle, frames

**Objectif :** exécuter un programme sans classes utilisateur, avec locals, conditions, boucles et builtins minimaux.

**Fichiers :**
- `src/env.h`, `src/env.c`
- `src/eval.h`, `src/eval.c`
- `src/builtins.h`, `src/builtins.c`
- `tests/golden/core_*`
- `tests/safety/flow_test.c`
- `tests/safety/step_limit_test.c`

**Travail :**
1. Implémenter frames, lookup local/param, initialisation à `nil`.
2. Implémenter le `self` racine du programme comme objet principal sans méthode utilisateur, avec ses `@ivar`.
3. Implémenter les littéraux, affectations, `+=`/`-=` avec arithmétique contrôlée ; gérer le cas spécial `-9223372036854775808` comme `INT64_MIN`.
4. Implémenter `&&`, `||` avec retour de l’opérande et court-circuit, `!` et la vérité Ruby.
5. Implémenter `if/elsif/else`, `while`, `break`, `next`, `return` avec `SpFlowKind`.
6. Implémenter la division/modulo Ruby et les erreurs numériques.
7. Implémenter `puts(expr)` et `print(expr)` pour nil, bool, int, string.
8. Ajouter un compteur de pas optionnel pour les tests de terminaison et les fuzzers.
9. Ajouter la profondeur maximale d’appels et de blocs d’exécution.

**Porte de sortie :**
- golden tests de calculs, conditions, boucles et retours ;
- `return` traverse correctement les statements ;
- les erreurs remontent sans exécuter la suite ;
- `INT64_MAX + 1` et division par zéro donnent une erreur ;
- un programme infini est arrêté par `--max-steps` avec `SP_ERR_LIMIT`.

---

### CP-09 — Classes, objets, méthodes

**Objectif :** exécuter le modèle objet minimal et l’héritage.

**Fichiers :**
- `src/object.c`, `src/object.h`
- `src/eval.c`
- `src/vm.c`
- `tests/golden/classes_*`
- `tests/golden/inheritance_*`
- `tests/errors/classes_*`

**Travail :**
1. Implémenter `Class#new` : allocation, appel de `initialize`, retour de l’objet et ignorance de la valeur éventuellement retournée par `initialize`.
2. Implémenter le dispatch dynamique par nom en remontant la classe réelle.
3. Implémenter les ivars par symboles, avec lookup absent → `nil`.
4. Implémenter `self`, les appels explicites et implicites.
5. Implémenter l’héritage des méthodes.
6. Refuser appel inconnu, arité incorrecte, `initialize` hors `new` et classe inconnue.
7. Vérifier qu’un objet n’est jamais partiellement accessible après un échec de constructeur.
8. Ajouter les limites de profondeur d’héritage et d’appel.
9. Définir la priorité de dispatch : méthode utilisateur de la classe réelle d’abord, builtins natifs seulement pour String/Array, puis erreur.

**Porte de sortie :**
- une classe avec `initialize` et méthodes retourne les bons résultats ;
- la méthode héritée est trouvée sur l’enfant ;
- une méthode surchargée est choisie dynamiquement ;
- `new` avec mauvaise arité ne fuit pas et ne retourne pas d’objet ;
- tests golden comparables à CRuby pour les programmes équivalents.

---

### CP-10 — Builtins String/Array et I/O

**Objectif :** compléter les primitives utilisées par les exemples et les contrats.

**Fichiers :**
- `src/builtins.h`, `src/builtins.c`
- `tests/unit/builtins_test.c`
- `tests/golden/strings_*`
- `tests/golden/arrays_*`
- `tests/safety/index_*`

**Travail :**
1. Enregistrer les builtins dans une table unique `{name, min_arity, max_arity, fn}`.
2. Implémenter `String#length`, `String#size`, `String#+`, `String#==`.
3. Implémenter `Array#length`, `Array#size`, `Array#push`, `Array#pop`, `Array#[]`, `Array#[]=`.
4. Faire passer tous les indices par le helper de normalisation et de bornes.
5. Pour `Array#[]`, une lecture hors plage retourne `nil` ; pour `Array#[]=`, un index `0..length` est accepté (`length` ajoute en fin), un index négatif valide modifie l’élément, tout autre index produit `IndexError`.
6. Interdire les opérations non supportées (`String#[]`, comparaison d’ordre sur String, `Array#each`, etc.) avec `SP_ERR_UNSUPPORTED`.
7. Documenter les divergences MVP : égalité d’Array par identité, pas de `to_s`/`inspect` généralisé, pas d’opérateur `<` sur String.
8. Vérifier les sorties avec des retours d’écriture contrôlés ; utiliser `fwrite(string.bytes, 1, string.length, stream)` pour une chaîne contenant `\0`, jamais `fputs`.

**Porte de sortie :**
- aucune opération d’index n’accède hors des buffers ;
- `push` au-delà de la capacité croît correctement ou échoue par `OutOfMemory` ;
- `pop` sur tableau vide retourne `nil` ;
- les builtins refusent une arité incorrecte sans appeler la fonction C ;
- tests ASan et UBSan verts.

---

### CP-11 — Préconditions et postconditions

**Objectif :** exécuter les contrats de méthode et capturer `old`/`result`.

**Fichiers :**
- `src/contract.h`, `src/contract.c`
- `src/eval.c`
- `tests/contracts/pre_*`
- `tests/contracts/post_*`
- `tests/contracts/old_*`
- `tests/contracts/result_*`
- `tests/contracts/inherit_pre_*`
- `tests/contracts/inherit_post_*`

**Travail :**
1. Implémenter `eval_contract_expr` séparément de l’évaluateur général.
2. Au début de `call_method` : arité, profondeur, frame, invariant d’entrée si applicable, préconditions.
3. Construire la précondition effective par groupes parent → enfant, OR entre groupes, AND interne.
4. Si une précondition échoue : ne pas exécuter le corps ; produire `SP_ERR_PRECONDITION` avec label, méthode et appelant.
5. Après préconditions : compter les `OLD_REF` des postconditions effectives, allouer les captures, évaluer chaque expression `old` une fois.
6. Exécuter le corps ; normaliser le retour explicite et implicite.
7. Évaluer les postconditions parent → enfant, AND entre groupes et interne.
8. Vérifier `result` et `old` ; une erreur de contrat est fatale et conserve la pile.
9. Ajouter `--contracts=off` qui désactive uniquement les contrats, jamais les contrôles mémoire.
10. Vérifier que la précondition d’un enfant ne s’exécute pas si la précondition parente est déjà vraie.

**Porte de sortie :**
- une précondition fausse empêche tout effet de bord du corps ;
- une postcondition fausse est signalée après le retour ;
- `old(@x)` conserve la valeur d’entrée, `result` la valeur de retour ;
- le contrat parent est lié par position et fonctionne après redéfinition ;
- `require` et `ensure` de contrat ne sont jamais confondus avec `ensure` Ruby ;
- `--contracts=off` ne désactive ni `checked_*`, ni les bornes, ni le plafond mémoire ;
- tous les tests de contrat passent sous ASan/UBSan.

---

### CP-12 — Invariants, constructeur et frontières

**Objectif :** compléter le modèle Design by Contract avec les invariants de classe.

**Fichiers :**
- `src/contract.c`
- `src/eval.c`
- `tests/contracts/invariant_*`
- `tests/contracts/inherit_invariant_*`
- `tests/contracts/boundary_*`
- `examples/account.rb`
- `tests/golden/account_*`

**Travail :**
1. Composer les invariants parent → enfant avec AND.
2. Définir la frontière dynamiquement : un appel vérifie l’invariant seulement s’il n’existe aucune frame active dont `self` est le même objet. Ainsi, `self.helper` dans une méthode de cet objet reste interne, tandis qu’un appel depuis le programme ou depuis un autre objet est une frontière.
3. Pour `new` : ne pas vérifier l’invariant avant `initialize`, le vérifier après la postcondition de `initialize`.
4. Pour un appel frontière, vérifier l’invariant avant la précondition et après la postcondition ; en cas d’échec de précondition, ne pas vérifier l’invariant de sortie.
5. Pour un appel interne implicite ou `self.helper`, ne pas déclencher la vérification de frontière.
6. Interdire `initialize` comme appel explicite ordinaire.
7. Accepter un `return` explicite dans `initialize`, mais ignorer sa valeur dans `new` ; `result` y reste interdit.
8. Ajouter les labels et la classe dans les diagnostics.
9. Faire fonctionner l’exemple `Account` complet et ses échecs attendus.

**Porte de sortie :**
- invariant faux après `initialize` → `SP_ERR_INVARIANT` ;
- invariant temporairement faux dans un helper, y compris via `self.helper`, n’est pas signalé ;
- invariant faux sur un objet appelé depuis un autre objet ou depuis le programme est signalé ;
- invariant restauré avant le retour de frontière est accepté ;
- invariant parent s’applique à l’enfant ;
- `account.deposit(50)` affiche `150` et `account.withdraw(200)` échoue avec `sufficient_funds` ;
- aucune opération de contrat ne modifie l’objet.

---

### CP-13 — Durcissement et fuzzing

**Objectif :** chercher activement les défauts mémoire et les chemins d’erreur incomplets.

**Fichiers :**
- `tests/fuzz/fuzz_lexer.c`
- `tests/fuzz/fuzz_parser.c`
- `tests/fuzz/fuzz_eval.c`
- `tests/fuzz/corpus/`
- `tests/run_fuzz.sh`
- `tests/safety/limits_*`
- `docs/limitations.md`

**Travail :**
1. Brancher libFuzzer pour lexer, parser et évaluation d’AST valide.
2. Ajouter des limites de taille, de pas et de mémoire dans les harnais.
3. Écrire des tests d’OOM à chaque allocation d’un scénario court.
4. Tester les tailles `INT64_MAX`, `SIZE_MAX`, les index négatifs, les tableaux vides et les chaînes avec NUL.
5. Tester les chemins : succès, syntaxe invalide, résolution invalide, contrat faux, OOM, limite de pas.
6. Exécuter GCC et Clang, debug et release, avec `-Werror`.
7. Vérifier qu’aucun `malloc`, `calloc`, `realloc`, `free`, `strdup`, `asprintf`, `getline` ou `open_memstream` n’apparaît hors `arena.c`.
8. Documenter les divergences Ruby volontaires et les limites du MVP.

**Porte de sortie :**
- corpus et fuzzers ne produisent aucun crash, OOB ou fuite détectable ;
- tous les tests passent sous ASan/UBSan/LSan ;
- un OOM à chaque point d’allocation produit une erreur propre ;
- les limites sont documentées et configurables ;
- les chemins d’erreur ne laissent pas de fichier ouvert ni de VM non détruite.

---

### CP-14 — Audit final et gel du MVP

**Objectif :** vérifier que le produit correspond à la discovery et qu’il est maintenable.

**Travail :**
1. Auditer chaque `memcpy`, `memset`, `snprintf`, accès tableau et conversion de taille.
2. Vérifier chaque `switch` sur `SpValueTag` et chaque dispatch de builtin.
3. Vérifier chaque sortie de `call_method` : pré, old, corps, post, invariant, frame.
4. Vérifier que les diagnostics n’allouent pas et ne tronquent pas dangereusement.
5. Vérifier que tous les fichiers sont fermés et que `vm_destroy` est appelé sur chaque issue.
6. Relire les fixtures et les sorties attendues.
7. Exécuter la checklist de `DISCOVERY.md` section 13.
8. Produire `docs/limitations.md` et une démo `examples/account.rb`.

**Porte de sortie :** les critères « done » de `DISCOVERY.md` sont tous cochés, ou chaque exception est documentée et acceptée explicitement.

---

## 8. Ordre de commits recommandé

```text
build: add C17 skeleton and test harness
feat(checked): add overflow-safe integer and size arithmetic
feat(arena): add bounded arena and first-error diagnostics
feat(value): add tagged values, strings, arrays and objects
feat(lexer): tokenize the frozen Ruby subset
feat(ast): add identifier-based AST and bounded dump
feat(parser): parse classes, methods, contracts and expressions
feat(resolve): build symbols, slots, classes and method tables
feat(eval): execute expressions, control flow and frames
feat(object): add dynamic dispatch, construction and inheritance
feat(builtins): add String/Array primitives and I/O
feat(contract): execute preconditions, postconditions, old and result
feat(contract): execute class invariants and inheritance
test(safety): add bounds, OOM, limit and fuzz coverage
docs: document limitations and finalize the MVP
```

Chaque commit doit contenir son test et laisser `make test` vert. Les commits de contrat peuvent être divisés en `contract/pre`, `contract/old`, `contract/invariant` si les diffs deviennent trop gros.

---

## 9. Matrice de tests minimale

| Zone | Tests obligatoires |
|---|---|
| checked | toutes les bornes signées et `size_t`, division/modulo Ruby |
| arena | OOM, plafond, alignement, zéro, destruction idempotente |
| lexer | EOF, NUL, escapes, CRLF, token long, entier trop grand, `INT64_MIN` unaire |
| parser | chaque production, chaque refus, profondeur maximale, fin de fichier sans newline |
| resolver | cycles, doublons, slots, contextes `old/result/break/return`, `old(result)` |
| eval | court-circuit, division négative, `return`, limites |
| classes | construction, héritage, dispatch, arité, méthode inconnue |
| arrays/strings | index négatif, OOB, croissance, `\0`, `pop` vide |
| contrats | pré false, post false, old, result, héritage OR/AND |
| invariants | init, frontière explicite, helper transitoire, héritage, `self.helper` interne |
| diagnostics | label, position, pile d’appels, première erreur |
| lifecycle | succès, syntaxe, resolve, runtime, OOM, contrat, limite |

### 9.1 Format des fixtures

Chaque test d’exécution peut utiliser :

```text
tests/contracts/pre_false.rb
tests/contracts/pre_false.stdout
tests/contracts/pre_false.stderr
tests/contracts/pre_false.status
```

Le harness compare le code de sortie, stdout, et un motif stable de stderr (catégorie + label). Les adresses, chemins absolus et numéros de ligne internes ne doivent pas être comparés.

### 9.2 Interdiction de tests fragiles

- Pas de snapshot de pointeurs.
- Pas de comparaison de pile complète si elle dépend de l’ordre d’allocation.
- Pas de tests qui supposent un nombre exact de `malloc` hors failpoint contrôlé.
- Pas de dépendance à CRuby pour `make test`.
- Les sorties golden sont mises à jour manuellement et relues.

---

## 10. Checklist de revue pour chaque ticket

Avant de considérer un ticket terminé :

- [ ] Toute allocation passe par l’arène.
- [ ] Toute taille/index est vérifié avant usage.
- [ ] Toute conversion est contrôlée.
- [ ] Toute opération arithmétique Ruby est contrôlée.
- [ ] Toute erreur est propagée, sans `exit()` ni valeur par défaut silencieuse.
- [ ] Les frames et captures `old` sont nettoyées par l’arène.
- [ ] Les builtins vérifient tag et arité.
- [ ] Le parser refuse ce qu’il ne comprend pas.
- [ ] Le diagnostic est borné, localisé et non alloué.
- [ ] Les tests de régression du ticket passent.
- [ ] `make test` global passe.
- [ ] La documentation de limite correspond au comportement codé.

---

## 11. Risques de mise en œuvre et points de vigilance

| Point | Décision de codage |
|---|---|
| Parser Ruby trop ambitieux | grammaire fermée, refus explicite, pas de compatibilité totale |
| `ensure` ambigu | contrats uniquement en prologue, nœuds AST distincts |
| `old` mutable | capture de la `SpValue` superficielle, documentée |
| Contrat hérité avec paramètres renommés | références par position, jamais par nom |
| Invariant faux pendant mutation | frontière observable calculée dynamiquement |
| Invariant après `new` | pas de check avant `initialize`, check après postcondition |
| Croissance de tableau et pointeurs | IDs AST, objets d’arène stables, pas de pointeur conservé |
| Fuite sans GC | arène détruite en fin de VM, plafond mémoire explicite |
| OOM au mauvais moment | failpoint d’arène et tests systématiques |
| Division négative | tests CRuby pour `/` et `%` |
| Pile d’appels C | profondeur maximale avant appel |
| Boucle infinie | `--max-steps` pour tests/fuzz, option documentée |
| Retour dans `initialize` | `return valeur` accepté, valeur ignorée par `new` ; `result` interdit |
| `result` avec `old` | `old` évalué après préconditions, `result` seulement après corps |
| Accesseur/builtin contournant un invariant | tout appel utilisateur explicite passe par l’enveloppe |

---

## 12. Ce qui déclenche une révision du plan

Arrêter l’implémentation et mettre à jour le plan si :

1. une fonctionnalité exige un pointeur brut exposé ou une allocation hors arène ;
2. un contrat doit appeler une méthode utilisateur pour fonctionner ;
3. `old` doit copier profondément un objet ;
4. l’héritage multiple ou les mixins deviennent nécessaires ;
5. un REPL est demandé avant le MVP (GC obligatoire) ;
6. une optimisation exige de contourner un contrôle de borne ou d’overflow ;
7. Prism ou une bibliothèque externe est imposé (la grammaire et le parser doivent être revalidés) ;
8. les contrats doivent être disponibles dans un `ensure` Ruby rattrapable (nécessite les exceptions Ruby et une nouvelle sémantique de pile).

---

## 13. Définition finale de « prêt à implémenter »

Le plan est prêt quand l’équipe peut dire sans ambiguïté :

- quels fichiers créer dans quel ordre ;
- quelles structures et API internes sont stables ;
- quel comportement exact a chaque contrat ;
- quelles erreurs sont attendues sur chaque chemin ;
- comment chaque fonctionnalité est testée ;
- quelles constructions sont refusées ;
- ce qui doit être fait avant un usage longue durée.

La première action de codage est **CP-00**, puis **CP-01**. La première ligne de code métier ne doit pas précéder la grammaire gelée et les fixtures de refus.
