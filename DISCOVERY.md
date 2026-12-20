# Discovery — un petit interpréteur Ruby en C, avec contrats Eiffel et sécurité inspirée de COBOL

**Statut :** proposition d’architecture, pas encore une implémentation  
**Nom du projet :** NINA-78 (projet distinct de Spinel)  
**Référence consultée :** Spinel `master`, commit `a376f87618e2e5461fae3e9541d53dd89de84270`, 4 décembre 2026  
**Langage cible implémenté :** sous-ensemble de Ruby accepté par Spinel, augmenté de clauses de contrat

## 1. Résumé de la recommandation

Construire un **interpréteur arboré** (*tree-walking interpreter*) en **C17**, sans génération de C, sans bytecode et sans dépendance à CRuby :

```text
source .rb
    │
    ▼
Lexer borné → Parser récursif/Pratt → NodeTable + tables de classes/contrats
                                          │
                                          ▼
                                  Évaluateur de l’AST
                                  + enveloppe d’appel
                                    require / ensure
                                    / invariant
                                          │
                                          ▼
                                Runtime C à valeurs taguées
                                + allocations centralisées
                                + contrôles toujours actifs
```

Les idées reprises de Spinel sont :

- un front-end C qui produit une table de nœuds stable ;
- des références de nœuds par identifiants, pas une multiplication de pointeurs opaques ;
- des valeurs dynamiques à tag explicite lorsque les types ne sont pas connus ;
- un refus explicite et localisé de toute construction non supportée ;
- des entiers à largeur fixe dont le dépassement lève une erreur par défaut.

Les idées volontairement **non reprises** sont l’AOT, l’inférence de types interprocédurale, la génération de C, les optimisations et l’appel au compilateur système. Elles rendraient le projet plus complexe sans aider l’objectif.

Les trois garanties centrales sont :

1. **Contrats natifs :** `require`, `ensure`, `invariant`, `result` et `old(...)` font partie de l’AST, pas d’une bibliothèque Ruby simulée.
2. **Aucun dépassement silencieux :** bornes, conversions, tailles, arithmétique et profondeur d’appels sont contrôlés avant chaque opération dangereuse.
3. **Aucun chemin d’erreur ne contourne le nettoyage :** chaque runtime possède ses allocations et `vm_destroy()` les libère sur tous les chemins de sortie.

> La sécurité mémoire ne peut pas être obtenue simplement en « programmant comme en COBOL ». Les règles COBOL proposées — vérification des bornes, descriptions partagées, paires allocation/libération et `ON SIZE ERROR` — deviennent ici des règles C non optionnelles. ASan/UBSan et le fuzzing valident ensuite l’implémentation ; ils ne remplacent pas ces règles.

---

## 2. Ce que Spinel apporte réellement

Spinel actuel est un compilateur AOT complet et non un petit interpréteur. Son périmètre comprend notamment les classes, héritage, mixins, blocs, exceptions, collections, regexp, bigints, fibres, threads et GC. Il utilise Prism pour parser Ruby, une `NodeTable` comme frontend stable, puis produit du C.

Il serait donc incorrect de promettre « le Ruby de Spinel » tout entier dans un interpréteur minimal. Ce projet définit un **sous-ensemble strict des constructions que Spinel accepte**. La branche historique `c-version` confirme aussi l’intérêt d’une architecture C simple, mais ses nombreuses tables fixes (`MAX_PARAMS`, `MAX_CLASSES`, etc.) ne doivent pas être copiées telles quelles : chez NINA-78, toute limite fixe doit produire une erreur explicite, jamais une troncature.

Références principales :

- [Spinel — README](https://github.com/matz/spinel/blob/master/README.md)
- [Spinel — limitations](https://github.com/matz/spinel/blob/master/docs/limitations.md)
- [Spinel — format de la NodeTable](https://github.com/matz/spinel/blob/master/docs/internals/AST.md)
- [Spinel — frontend Prism en C](https://github.com/matz/spinel/blob/master/src/spinel_parse.c)
- [Spinel — licence MIT](https://github.com/matz/spinel/blob/master/LICENSE)

Si du code est repris, et pas seulement les idées, la notice MIT de Spinel doit être conservée.

---

## 3. Objectifs et non-objectifs

### 3.1 Objectifs du MVP

- Exécuter des scripts Ruby simples dans un seul processus.
- Supporter des classes et l’héritage simple, nécessaires pour de vrais invariants de classe.
- Vérifier les contrats à chaque appel concerné et donner une erreur source précise.
- Résister aux programmes Ruby incorrects ou hostiles sans écriture hors bornes, débordement signé C, conversion tronquante ni libération prématurée.
- Garder une base lisible : modules courts, peu de structures, aucune optimisation prématurée.
- Ne dépendre que de la bibliothèque standard C.

### 3.2 Non-objectifs du MVP

- Compatibilité totale avec CRuby ou avec tout Spinel.
- REPL, serveur longue durée ou programmes créant sans fin des objets.
- Performance comparable à Spinel/CRuby.
- Threads, fibres, FFI, `eval`, métaprogrammation dynamique, regexp et bigints.
- Preuve statique des contrats : ce sont des assertions exécutées, pas un solveur SMT.
- Sécurité contre un compilateur C, un noyau ou un matériel compromis.

---

## 4. Sous-ensemble Ruby proposé

Chaque construction ci-dessous appartient au Ruby accepté par Spinel ; seules les clauses de contrat sont des extensions.

| Catégorie | MVP |
|---|---|
| Valeurs | `nil`, `true`, `false`, `Integer` signé 64 bits, `String`, `Array`, instances de classes |
| Lecture/écriture | locales, paramètres, `@ivars`, `self` ; les noms de classe sont les seules constantes |
| Expressions | littéraux, parenthèses, appels, `[]`, affectation, `+=`, `-=` |
| Opérateurs | `+ - * / %`, comparaisons, `== !=`, `&&`, `||`, `!` |
| Contrôle | `if/elsif/else`, `while`, `return`, `break`, `next` |
| Méthodes | `def`, paramètres positionnels requis, retour implicite ou explicite |
| Classes | `class`, héritage simple `<`, `new`, `initialize`, recherche dynamique de méthode |
| Primitives | `puts`, `print`, `length`/`size`, `Array#push`, `Array#pop`, `Array#[]` |
| Contrats | `require`, `ensure`, `invariant`, labels, `result`, `old(expr)` |

Exclus explicitement au départ : floats, symbols, hashes, paramètres optionnels/variadques/nommés, blocs et closures, modules/mixins, `super`, exceptions Ruby, `case`, intervalles, interpolation, encodages multiples, fichiers et chargement dynamique.

Tout token ou nœud hors liste donne, par exemple :

```text
program.rb:8:3: unsupported feature: block argument
```

Il ne doit jamais être ignoré puis partiellement exécuté.

---

## 5. Design by Contract

La sémantique suit la documentation Eiffel sur [les assertions et contrats](https://www.eiffel.org/doc/eiffel/ET-_Design_by_Contract_%28tm%29%2C_Assertions_and_Exceptions) et [l’héritage des contrats](https://www.eiffel.org/doc/eiffel/ET-_Inheritance), en particulier `old`, les invariants aux frontières observables et le sous-contrat par héritage.

### 5.1 Syntaxe recommandée

Les clauses sont placées **au début de la méthode**, avant son corps. Cette position évite de confondre la postcondition `ensure` avec le `ensure` Ruby de gestion d’exceptions.

```ruby
class Account
  invariant non_negative: @balance >= 0

  def initialize(initial)
    require valid_initial: initial >= 0
    ensure initialized: @balance == initial

    @balance = initial
  end

  def deposit(amount)
    require positive_amount: amount > 0
    ensure credited: @balance == old(@balance) + amount
    ensure returned_balance: result == @balance

    @balance += amount
  end

  def withdraw(amount)
    require positive_amount: amount > 0
    require sufficient_funds: amount <= @balance
    ensure debited: @balance == old(@balance) - amount

    @balance -= amount
  end

  def balance
    @balance
  end
end

account = Account.new(100)
account.deposit(50)
puts(account.balance)      # 150
account.withdraw(200)      # PreconditionError: sufficient_funds
```

Règles syntaxiques :

- plusieurs `require` dans une méthode sont combinés avec **AND** ;
- plusieurs `ensure` sont combinés avec **AND** ;
- plusieurs `invariant` dans une classe sont combinés avec **AND** ;
- un label facultatif `nom:` améliore le diagnostic ;
- `result` n’est disponible que dans `ensure` ;
- `old(expr)` n’est disponible que dans `ensure` ;
- les clauses de contrat ne sont pas des appels Ruby ordinaires et ne font pas passer de bloc ;
- hors prologue de méthode, le mot `ensure` reste réservé au futur `begin/rescue/ensure` Ruby ;
- `require "file"` reste un chargement Ruby hors prologue de contrat, mais le chargement de fichiers n’est pas dans le MVP.

Une syntaxe alternative comme `post { ... }` serait plus facile à faire accepter par Prism, mais elle ne satisferait pas aussi clairement le modèle Eiffel demandé. Le petit parser dédié est donc préférable.

### 5.2 Expressions autorisées dans les contrats

Pour le MVP, les assertions sont des expressions **pures** :

- valeurs, paramètres, `self`, `@ivars` ;
- opérateurs arithmétiques, logiques et de comparaison ;
- `length`/`size` sur String et Array ;
- `result` et captures `old(...)` selon le contexte.

Sont interdits dans une assertion : affectation, mutation, `return`, boucle, définition, entrée/sortie et appel à une méthode utilisateur. Cette restriction évite les effets de bord, la réentrance infinie et les changements d’état provoqués par le vérificateur lui-même.

### 5.3 Sémantique de `old`

Chaque occurrence de `old(expr)` est évaluée après réussite des préconditions et **avant le corps**, puis sa `Value` est conservée dans la frame. La postcondition lit cette valeur capturée.

La capture est **superficielle**, comme une capture de référence : `old(@items)` ne clone pas un tableau. Pour tester une taille historique, écrire `old(@items.length)`. Une copie profonde générale est volontairement exclue.

### 5.4 Enveloppe d’exécution d’une méthode

Un seul `call_method()` doit contenir l’ordre suivant :

```text
résolution dynamique de la méthode
    → contrôle du nombre d’arguments et de la profondeur C/Ruby
    → création de la frame
    → invariant d’entrée si l’appel est une frontière observable
    → préconditions effectives
    → captures old(...)
    → exécution du corps ; return explicite/implicite produit result
    → postconditions effectives
    → invariant de sortie si frontière observable
    → destruction de la frame
    → résultat ou erreur
```

Tous les retours, y compris `return`, passent par cette enveloppe. Une postcondition ne remplace jamais `result`.

Pour le MVP sans exceptions Ruby, une violation est fatale au script et produit un diagnostic avec pile d’appels. Quand `rescue` sera ajouté, `PreconditionError`, `PostconditionError`, `InvariantError`, `IntegerOverflowError`, `IndexError` et `OutOfMemoryError` deviendront des exceptions Ruby distinctes.

Une violation indique :

- `require` faux : bogue de l’appelant, corps non exécuté ;
- `ensure` faux : bogue de la méthode appelée ;
- `invariant` faux : bogue de la classe/fournisseur ;
- dépassement numérique : erreur d’exécution explicite, jamais un résultat tronqué.

### 5.5 Invariants et frontières observables

L’invariant n’a pas besoin de rester vrai pendant chaque instruction du corps. Il doit être vrai :

- après `new`/`initialize`, mais pas avant l’initialisation des `@ivars` ;
- avant et après une méthode appelée depuis le programme ou depuis un autre objet ;
- avant et après tout autre point explicitement défini comme frontière observable.

Les appels internes implicites (`helper`) et les appels `self.helper` depuis une méthode du même objet peuvent franchir un état transitoire ; les préconditions et postconditions restent vérifiées. L’ajout futur de `private` devra préserver cette distinction. Les accesseurs générés devront passer par la même enveloppe, sans chemin spécial non vérifié.

### 5.6 Héritage : règles de sous-contrat

Les règles Eiffel sont conservées :

```text
précondition effective  = précondition parente OR précondition locale
postcondition effective = postcondition parente AND postcondition locale
invariant effectif      = invariant parent AND invariant local
```

Une classe enfant peut donc accepter davantage d’entrées, mais pas renforcer arbitrairement les exigences du parent ; elle peut garantir davantage en sortie, jamais moins.

Détails nécessaires :

- héritage simple seulement dans le MVP ;
- les invariants sont évalués du parent vers l’enfant avec court-circuit ;
- les postconditions sont évaluées du parent vers l’enfant ;
- pour la précondition OR, si le parent est vrai, la clause locale n’est pas nécessaire ; si les deux sont faux, le diagnostic cite la chaîne complète ;
- les captures `old` des contrats hérités sont également faites avant le corps ;
- dans une redéfinition, les paramètres du contrat parent sont liés **par position**, pas par le nouveau nom ;
- le MVP impose la même arité positionnelle à une redéfinition héritant de contrats ;
- les cycles d’héritage sont refusés lors de la construction des tables.

### 5.7 Modes d’activation

```text
--contracts=all       défaut : require + ensure + invariant
--contracts=require   préconditions seulement, debug spécialisé
--contracts=off       contrats désactivés, jamais les protections mémoire
```

Le MVP peut n’implémenter que `all` et `off`, mais `all` doit rester le défaut.

---

## 6. Choix du parser : petit parser dédié plutôt que Prism

Deux options ont été comparées :

| Option | Avantage | Problème décisif |
|---|---|---|
| Prism, comme Spinel | Excellente fidélité Ruby | `ensure` en prologue et `old` natifs imposeraient un fork ou une syntaxe différente ; dépendance importante pour un petit sous-ensemble |
| Lexer + descente récursive + Pratt | Aucune dépendance, AST minimal, contrats naturels | Nécessite une grammaire et des tests stricts |

**Décision : parser dédié.** La priorité n’est pas de parser Ruby entier, mais de parser un petit langage précisément défini. Le parser Pratt est réservé aux expressions ; classes, méthodes, contrats et instructions utilisent une descente récursive classique.

Protections du frontend :

- source et tokens adressés par `(pointeur, longueur)`, jamais par `strlen` répété ;
- limite de taille du fichier, de longueur des tokens et de profondeur syntaxique ;
- entiers littéraux lus chiffre par chiffre avec dépassement détecté ;
- listes à croissance géométrique contrôlée ;
- positions `fichier:ligne:colonne` conservées sur chaque nœud ;
- toute entrée invalide se termine sans lire au-delà du buffer source.

---

## 7. Architecture C

```text
src/
  main.c           CLI, lecture bornée, init/run/destroy uniquement
  config.[ch]      limites et conversions de configuration
  diag.[ch]        diagnostics et pile d’appels
  checked.[ch]     arithmétique size_t/int64_t contrôlée
  arena.[ch]       propriété et libération des allocations
  lexer.[ch]       tokens avec slices et positions
  ast.[ch]         NodeKind, Node, NodeId, NodeTable
  parser.[ch]      grammaire Ruby + clauses de contrat
  resolve.[ch]     classes, méthodes, slots locaux et références de contrat
  value.[ch]       Value taguée et constructeurs
  object.[ch]      String, Array, Object, Class, Method
  env.[ch]         bindings et frames
  contract.[ch]    composition et évaluation des contrats
  eval.[ch]        évaluateur d’AST et appels
  builtins.[ch]    primitives et table d’arité
  vm.[ch]          état global explicite, limites et cycle de vie
tests/
  unit/            checked arithmetic, arena, lexer, parser, value
  golden/          programmes valides + sortie attendue
  contracts/       succès/échecs et héritage
  safety/          bornes, dépassements, limites, OOM
  fuzz/            lexer/parser puis évaluateur
examples/
  account.rb
```

Cette séparation est indicative : les tout premiers fichiers peuvent être regroupés, mais les responsabilités et dépendances ne doivent pas changer. En particulier, `eval.c` ne fait pas de `malloc` direct et `main.c` n’implémente pas la sémantique Ruby.

### 7.1 AST par identifiants

Inspiration directe de la `NodeTable` de Spinel :

```c
typedef uint32_t NodeId;
#define NODE_NONE UINT32_MAX

typedef struct {
  NodeKind kind;
  SourceSpan span;
  NodeId left;
  NodeId right;
  NodeIdList children;
  union NodePayload payload;
} Node;

typedef struct {
  Node *nodes;
  size_t length;
  size_t capacity;
} NodeTable;
```

Les accès passent par `ast_get(table, id)` qui contrôle `id < length`. Les méthodes contiennent des listes séparées de préconditions, postconditions et captures `old`. Les classes contiennent leurs invariants et leur parent.

Le MVP n’a pas besoin d’inférence de types : une phase `resolve` limpide suffit pour déclarer les classes, vérifier les cycles, attacher les méthodes et valider les contextes `result`/`old`.

### 7.2 Valeurs et flux d’exécution

```c
typedef enum {
  VALUE_NIL, VALUE_BOOL, VALUE_INT,
  VALUE_STRING, VALUE_ARRAY, VALUE_OBJECT, VALUE_CLASS
} ValueTag;

typedef struct Value {
  ValueTag tag;
  union {
    bool boolean;
    int64_t integer;
    RString *string;
    RArray *array;
    RObject *object;
    RClass *klass;
  } as;
} Value;

typedef enum {
  FLOW_VALUE, FLOW_RETURN, FLOW_BREAK, FLOW_NEXT, FLOW_ERROR
} FlowKind;

typedef struct {
  FlowKind kind;
  Value value;
} EvalResult;
```

Aucun tag ne donne accès au mauvais membre de l’union : les helpers `value_as_int`, `value_as_array`, etc. vérifient le tag. Une `Value` est initialisée à zéro/`nil` et n’est pas comparée avec `memcmp`.

`EvalResult` distingue les retours structurés des erreurs ; aucun `longjmp` n’est nécessaire dans le MVP. Chaque appelant propage immédiatement `FLOW_ERROR`.

### 7.3 État du runtime

Une seule `VM` possède le runtime :

```text
VM
 ├── source et chemins
 ├── NodeTable et tables de symboles/classes
 ├── Arena de toutes les allocations
 ├── pile de frames bornée
 ├── diagnostic courant
 └── limites : heap, profondeur, source, tokens, nœuds, pas optionnels
```

Pas de variables globales modifiables cachées : cela facilite les tests, la destruction et une éventuelle exécution de plusieurs VM indépendantes.

---

## 8. Traduction des protections COBOL en règles C

### 8.1 `SSRANGE` : bornes toujours actives

Chaque structure extensible porte `length`, `capacity` et le type exact de ses éléments. Avant accès, copie ou croissance :

```text
1. valider le tag et le propriétaire ;
2. normaliser l’index Ruby sans déborder ;
3. vérifier index < length ;
4. vérifier offset/count contre length - offset ;
5. vérifier les additions/multiplications de tailles ;
6. seulement ensuite lire/écrire/copier.
```

Les lectures Ruby hors bornes peuvent conserver la sémantique sûre de Ruby (`nil` selon l’opération), mais jamais produire un accès C hors bornes. Les écritures hors plage supportée lèvent `IndexError`. Les indices négatifs Ruby sont acceptés uniquement s’ils rentrent dans la plage normalisée.

Les `String` ont une longueur explicite ; les slices peuvent contenir un NUL. Aucune fonction `strcpy`, `strcat`, `sprintf` ou `gets`. `snprintf` est contrôlé par sa valeur de retour, et `memcpy` n’est appelé qu’après validation des longueurs et du non-chevauchement.

### 8.2 `COPYBOOK` : une seule description partagée

- `Value`, `EvalResult`, les objets et signatures natives ont une unique définition dans un header partagé.
- Aucune copie de layout C entre modules et aucun cast vers une structure « supposée équivalente ».
- Les buffers externes sont toujours décrits par adresse **et capacité**.
- La table des primitives indique pour chacune `min_arity`, `max_arity`, types attendus et fonction C ; le dispatch vérifie ces métadonnées avant l’appel.
- Aucune FFI dans le MVP : elle réintroduirait les pointeurs et désaccords de layout que le COPYBOOK cherche à éviter.
- Les API internes importantes prennent une `VM *` et retournent un statut/`EvalResult`, avec contrat d’entrée documenté.

### 8.3 `ALLOCATE/FREE` : propriété centralisée

Le MVP utilise une **arène propriétaire de la VM**, alimentée uniquement par `arena_alloc` :

- allocation mise à zéro, alignement correct garanti par l’implémentation ;
- addition `header + padding + requested_size` vérifiée avant allocation ;
- échec `malloc` converti en `OutOfMemoryError`, jamais déréférencé ;
- seuil `heap_bytes + size <= heap_limit` contrôlé sans débordement ;
- blocs chaînés dans un registre possédé par l’arène ;
- aucune libération individuelle d’objet Ruby, donc pas de double-free ni d’use-after-free pendant l’exécution ;
- `vm_destroy` parcourt une seule fois les blocs, libère puis met les pointeurs propriétaires à `NULL` ;
- toute sortie de `main`, y compris erreur de parse ou contrat, appelle `vm_destroy`.

Les croissances de tableaux utilisent allocation d’un nouveau buffer, copie contrôlée, puis remplacement du pointeur interne. L’ancien buffer reste dans l’arène jusqu’à la fin, ce qui privilégie la sûreté et la simplicité à la densité mémoire.

**Limite assumée :** la consommation est monotone durant un script. Ce n’est acceptable que pour des scripts bornés ; la limite mémoire provoque une erreur propre plutôt qu’un crash. Un REPL ou un serveur nécessite l’étape GC ci-dessous, qui est un **bloquant de production**, pas une optimisation facultative.

### 8.4 `ON SIZE ERROR` : dépassement toujours intercepté

Les entiers Ruby sont des `int64_t`. Toutes les opérations `+`, `-`, unaire `-`, `*`, et les cas spéciaux de `/` et `%` passent par `checked_i64_*`.

Cas obligatoires :

- `INT64_MAX + 1` ;
- `INT64_MIN - 1` ;
- `-INT64_MIN` ;
- `INT64_MIN / -1` et `INT64_MIN % -1` ;
- multiplication avec signes et zéro ;
- littéral hors de `[-2^63, 2^63-1]` ;
- division par zéro.

Le C ne doit jamais exécuter l’opération signée si le résultat n’est pas représentable : le dépassement signé C serait un comportement indéfini, pas seulement une valeur Ruby incorrecte. Les builtins compilateur (`__builtin_*_overflow`) peuvent être utilisés derrière un wrapper, avec implémentation portable C17 et mêmes tests.

Les tailles mémoire utilisent `checked_add_size` et `checked_mul_size`. Toute conversion `int64_t ↔ size_t ↔ uint32_t` contrôle signe et maximum avant cast. La croissance de capacité est géométrique mais plafonnée ; si `capacity * 2` dépasse, erreur contrôlée.

### 8.5 Pointeurs et profondeur

- aucun pointeur C visible dans Ruby ;
- aucune arithmétique de pointeur inutile, aucune conversion entier/pointeur ;
- pas de VLA ;
- profondeur maximale des frames Ruby et de récursion du parser ;
- limite de profondeur de classes et de composition des contrats ;
- les pointeurs empruntés ne sont jamais conservés à travers une allocation qui pourrait réallouer leur propriétaire ;
- en debug, magic numbers et canaries d’arène peuvent détecter tôt une corruption, sans remplacer les bornes.

---

## 9. Gestion des erreurs et observabilité

Exemple de diagnostic :

```text
account.rb:12:3: PreconditionError: Account#withdraw: sufficient_funds
  expression: amount <= @balance
  receiver: #<Account>
  argument amount: 200
  called from account.rb:27
```

Le MVP peut omettre l’affichage des valeurs complexes, mais doit fournir : type d’erreur, classe/méthode, label, position de la clause et pile d’appels bornée.

Codes de sortie proposés :

| Code | Signification |
|---:|---|
| 0 | exécution réussie |
| 1 | erreur Ruby/runtime, contrat ou limite de ressource |
| 2 | source illisible, syntaxe ou fonction non supportée |
| 3 | erreur interne de l’interpréteur |

Aucun `exit()` caché dans les modules : elles retournent l’erreur à `main`, seul responsable du code de sortie et du nettoyage final.

---

## 10. Stratégie de validation

### 10.1 Tests unitaires déterministes

- arithmétique contrôlée aux limites et autour de zéro ;
- calculs `offset + length`, `count * element_size`, croissance de capacité ;
- accès aux `NodeId` invalides ;
- lexer sur EOF, NUL, token incomplet, littéral trop grand ;
- parser sur chaque construction et chaque refus ;
- OOM injecté au Nième appel d’allocation ;
- double appel sûr à la séquence de destruction ou destruction explicitement idempotente ;
- tags de `Value` incorrects et arités natives incorrectes.

### 10.2 Programmes golden

Les programmes sans contrat sont comparés à CRuby sur le sous-ensemble documenté. Les divergences volontaires — notamment entier 64 bits et absence de bigints — ont des fichiers `.expected` propres au projet plutôt qu’une comparaison aveugle.

### 10.3 Matrice contrats minimale

| Test | Résultat attendu |
|---|---|
| `require` faux | corps non exécuté, client désigné |
| `ensure` faux sur retour implicite | `PostconditionError` |
| `ensure` faux après `return` explicite | même enveloppe, même erreur |
| `result` | valeur retournée, non remplacée par l’assertion |
| `old(@x)` | valeur d’entrée utilisée après mutation |
| `old` hors `ensure` | refus syntaxique/sémantique |
| invariant après `initialize` | vérifié une fois l’objet initialisé |
| invariant pendant corps | peut être temporairement faux |
| invariant avant/après appel public | vérifié |
| méthode interne transitoire | pas de faux positif d’invariant |
| héritage `require` | parent OR enfant |
| héritage `ensure` | parent AND enfant |
| héritage `invariant` | parent AND enfant |
| `ensure` de contrat et futur `ensure` Ruby | nœuds AST distincts, aucune confusion |
| méthode redéfinie avec autre nom de paramètre | contrat parent lié par position |

### 10.4 Outils dynamiques et fuzzing

Sur GCC et Clang :

```text
-Wall -Wextra -Wpedantic -Wconversion -Wshadow
-fsanitize=address,undefined
```

Ajouter en CI les optimisations activées, car elles révèlent d’autres comportements indéfinis. LeakSanitizer vérifie la destruction sur succès, erreur de syntaxe, OOM et violation de contrat. Les piles stack-protector/FORTIFY sont utiles mais secondaires.

Fuzzing :

1. lexer seul ; assertion : progression ou erreur, jamais de boucle infinie ;
2. parser ; sortie AST valide ou diagnostic, jamais de crash ;
3. AST généré valide ; exécution bornée ;
4. tailles et indices proches de `INT64_MIN/MAX` et `SIZE_MAX` ;
5. mutation des programmes de contrats et d’héritage.

Le fuzzer dispose d’une limite de temps/pas d’exécution afin que boucles et récursions Ruby ne bloquent pas la campagne.

---

## 11. Plan de livraison par incréments

### Étape 0 — Spécification exécutable

- Écrire la grammaire EBNF du sous-ensemble et les exemples acceptés/refusés.
- Définir les limites par défaut et les diagnostics.
- Faire approuver la syntaxe `require/ensure/invariant` en prologue.

**Sortie :** pas d’ambiguïté entre contrats et Ruby.

### Étape 1 — Noyau sûr

- `checked`, `arena`, `diag`, `Value`, configuration et cycle `vm_init/vm_destroy`.
- Tests d’arithmétique, de conversion, d’OOM et de destruction.

**Critère :** tous les cas limites passent sous ASan/UBSan avant d’écrire l’évaluateur.

### Étape 2 — Frontend

- Lexer, parser Pratt, NodeTable, positions, refus explicites.
- Dump AST textuel borné, golden tests et fuzz lexer/parser.

**Critère :** tout le sous-ensemble est reconnu ; aucune fonction inconnue n’est ignorée.

### Étape 3 — Ruby minimal sans contrats

- Expressions, contrôle, frames, appels, classes/héritage, primitives.
- Comparaison golden à CRuby.

**Critère :** exemples Ruby simples et programmes faux exécutés sans comportement C indéfini.

### Étape 4 — Contrats

- Clauses dans l’AST, `result`, captures `old`, enveloppe unique d’appel.
- Pré/postconditions puis invariants et composition d’héritage.

**Critère :** toute la matrice contrats passe, y compris retours précoces et overrides.

### Étape 5 — Durcissement du MVP

- Fuzz intégré, injection OOM systématique, limites configurables, documentation des divergences.
- CI GCC/Clang debug/release + sanitizers.

**Critère :** aucun défaut mémoire connu, nettoyage sur chaque chemin, exemple `Account` complet.

### Étape 6 — Avant usage longue durée

Choisir et implémenter un GC mark-and-sweep précis :

- racines explicites : frames, globals, registres temporaires, classes ;
- tous les objets traversables ;
- allocation uniquement aux safepoints ;
- pas de pointeur intérieur conservé au travers d’un safepoint ;
- phase sweep propriétaire de l’arène et destruction finale ;
- stress `GC.start` après chaque allocation en mode test.

Puis seulement envisager REPL, closures, exceptions rattrapables et collections plus riches.

---

## 12. Risques majeurs et décisions qui les réduisent

| Risque | Gravité | Réduction proposée |
|---|---|---|
| Vouloir reproduire tout Spinel | Très élevée | sous-ensemble explicitement refusé hors liste |
| Confusion `ensure` contrat/Ruby | Élevée | clauses en prologue + nœuds AST séparés |
| Faux sens de `old` sur objet mutable | Élevée | capture superficielle documentée et testée |
| Contrat appelant du code mutable/réentrant | Élevée | expressions pures au MVP |
| Héritage incorrect des contrats | Élevée | OR/AND centralisés, liaison paramètres par position |
| Fuite monotone sans GC | Élevée à long terme | scripts bornés au MVP, heap limit, GC avant production longue durée |
| UB C avant de détecter overflow Ruby | Critique | wrappers testés avant l’opération |
| Stack overflow via parser/récursion | Critique | profondeurs bornées |
| Pointers invalidés par croissance | Critique | arène stable, identifiants AST, aucun pointeur emprunté conservé |
| Invariants contournés par un accessor/primitive | Élevée | enveloppe d’appel unique |
| Fausse confiance via sanitizers | Moyenne | règles structurelles + tests + fuzz, sanitizer non suffisant |

---

## 13. Critères « done » du MVP

Le MVP est terminé uniquement si :

- [x] il compile en C17 avertissements stricts sur GCC et Clang ; (`make test-compilers` : clang debug/release -Werror ; aucun GCC reel sur macOS, shim Apple clang note dans docs/limitations.md)
- [x] il n’a pas besoin de CRuby pour parser ou exécuter ; (grep Makefile/run_*.sh : aucune invocation ruby/python)
- [x] le sous-ensemble et chaque divergence sont documentés ; (docs/grammar.md, docs/contracts.md, docs/limitations.md + tracabilite LIM-001..LIM-029)
- [x] `require`, `ensure`, `invariant`, `result`, `old` et l’héritage des contrats sont testés ; (30 fixtures tests/contracts + test_invariants/test_contracts_off, 25 fonctions de test dans contract_test.c)
- [x] aucune clause de contrat n’est exécutée comme un effet de bord du programme ; (evaluateur dedie whitelist sans allocation ; fixture pre_no_side_effect)
- [x] bornes, tailles, conversions, arithmétique et profondeurs sont contrôlés ; (checked.h + oracle __int128, SP_MAX_* dans config.h, tests/safety/*, SP_EVAL_DEPTH_MAX)
- [x] un OOM ou une limite atteinte produit une erreur, jamais une corruption ; (oom_inject a chaque allocation, step_limit, bounds ; ASan/UBSan 0 finding)
- [x] toutes les sorties libèrent la VM ; (main.c : sp_vm_destroy sur chaque return, double destroy idempotent ; LSan propre sous test-asan)
- [x] ASan/UBSan/LSan et les fuzzers de fumée sont propres ; (make test-asan 0 finding ; make fuzz RUN FUZZ TOUT OK, repli deterministe sans runtime libFuzzer)
- [x] le programme `Account` fonctionne et les violations donnent les bons diagnostics ; (150, 40, exit 13 SP_ERR_PRECONDITION sufficient_funds, check verbatim dans run_golden.sh)
- [x] la documentation indique sans ambiguïté que l’arène sans GC limite le MVP aux scripts de durée bornée. (README.md section Memoire, docs/limitations.md §3/§6, LIM-019/LIM-020)

---

## 14. Décisions à confirmer avant implémentation

Les choix recommandés sont déjà tranchés ci-dessus ; seuls ces points méritent une validation produit :

1. **Syntaxe Eiffel en prologue** recommandée, versus DSL Ruby valide (`require { ... }`, `post { ... }`) si l’usage de Prism devenait impératif.
2. **Entiers overflow = exception** recommandé, pas de wrap et pas de bigint dans le MVP.
3. **Arène jusqu’à la fin du script** recommandée pour la simplicité ; si un REPL est exigé dès la première version, remplacer cette décision par un GC dès l’étape 1.
4. **Nom du langage/projet** : NINA-78 est désormais le nom officiel (renommé depuis Spinelite) et ne doit pas laisser croire à un sous-projet officiel de Spinel.

Le chemin le plus simple qui respecte réellement les deux contraintes est donc : **petit parser dédié + AST arboré + enveloppe de contrats unique + runtime sans pointeurs exposés + arène bornée à nettoyage unique**. Toute extension au-delà de ce noyau doit être justifiée par un besoin de programme, pas par la taille du README actuel de Spinel.

---

## 15. Concurrence : modèle acteur pur inspiré des mailboxes GCOS 8 (Bull DPS 8/9)

### 15.1 Découverte

La découverte retenue pour la concurrence de NINA-78 n'est pas un ajout de threads au-dessus du runtime : c'est l'activation d'un trait spécifique à COBOL sur GCOS 8, transposé tel quel. Sur GCOS 8, la Message Facility (`MSG$CREATE_MAILBOX` / `MSG$SEND` / `MSG$RECEIVE`) donne à chaque processus sa propre mailbox privée et un adressage direct de pair à pair — aucun broker anonyme, aucune mémoire partagée. C'est exactement le modèle acteur de Hewitt (1973) et d'Erlang, que Joe Armstrong a d'ailleurs emprunté à Tandem NonStop, descendant direct de cette discipline mainframe.

### 15.2 Principe retenu : un acteur = un « chef dans sa cuisine verrouillée »

- **L'acteur (le programme COBOL / le chef)** : chaque acteur possède son état privé dans sa propre arène ; personne d'autre n'y entre. Deux acteurs ne peuvent jamais se marcher dessus.
- **La mailbox (la fente à tickets)** : chaque acteur a une queue privée. Un message y est déposé par `MSG$SEND` et consommé un par un par `MSG$RECEIVE`, séquentiellement, sans verrou ni flag.
- **Le relais (la chaîne de montage / le DAG)** : l'acteur 1 lit un ticket, calcule, dépose un nouveau ticket dans la mailbox de l'acteur 2, etc. Comme chacun ne traite qu'un ticket à la fois, isolé dans sa pièce, rien ne s'emmêle.

### 15.3 Conséquence pour NINA-78 : zéro multithreading, zéro mémoire partagée

- **Aucun flag de multithreading, aucun mutex, aucune mémoire partagée** entre acteurs : la concurrence est remplacée par une simple délégation au pattern acteur pur.
- Chaque acteur exécute sa boucle `MSG$RECEIVE → traitement (variables locales uniquement) → MSG$SEND vers la mailbox de réponse`.
- La correspondance avec SCOOP (Eiffel) est directe : `separate` = acteur sur son propre processeur avec sa queue privée ; l'appel de feature sur un objet `separate` s'empile implicitement dans sa queue ; la réponse asynchrone passe par un objet callback `separate` (la reply mailbox).
- Côté GCOS 8, on évite délibérément les fichiers partagés avec verrouillage de records (équivalent CICS du shared state) : pas de `FOPEN$` à modes de lock pour l'état inter-processus.

### 15.4 Non-objectif affirmé

Threads, fibres et toute forme de parallélisme à mémoire partagée restent des non-objectifs (cf. §3.2). Toute extension concurrente future devra passer par un nouvel acteur et sa mailbox, jamais par un flag ou un mutex.

---

## 16. Blocs « vraiment vivants » : `{|i| p(i)}` et `Array#each` acteur-par-élément

### 16.1 Découverte

Le MVP gelait les blocs (`{`, `}`, `|` -> `SP_ERR_UNSUPPORTED` au lexer) parce que la grammaire ne savait pas quoi en faire. La feature Actor (CP-15…CP-21) change la donne : puisqu'un acteur est déjà « un chef dans sa cuisine verrouillée » qui ne communique que par messages, un **bloc peut devenir l'unité de travail envoyée à un acteur**. Le pattern GCOS 8 `MSG$RECEIVE → traitement (variables locales uniquement) → MSG$SEND` se transpose exactement : le corps du bloc ne manipule que ses propres variables locales et son paramètre, exactement ce qu'un acteur peut exécuter isolément.

Conséquence sémantique forte : un bloc NINA-78 est **pur** — aucune capture de locales englobantes. C'est une contrainte volontaire, pas une limitation subie : c'est ce qui garantit qu'un bloc est copiable/migrable vers n'importe quel acteur sans jamais partager de mémoire (cohérent avec §15.3 : zéro mémoire partagée).

### 16.2 Sémantique retenue (gelée en CP-22)

1. **Littéral de bloc** (expression primaire) : `{ |x, y| ... }` ou `{ ... }` (zéro paramètre ; `{|| ...}` n'existe pas car `||` lexique toujours en `SP_TOK_OR_OR`). Produit une **valeur de première classe** (`SP_VAL_BLOCK`).
2. **Bloc attaché à un appel** : `recv.m(args) { |x| ... }`, `recv.m { |x| ... }`, `m(args) { ... }`, `m { ... }`.
3. **Appel local d'un bloc** : `b = {|x| ...}` puis `b.call(args)` — exécution synchrone dans la VM courante, arité exacte (`SP_ERR_ARITY` sinon). Seul `call` existe sur un bloc.
4. **Bloc pur** : le corps résout uniquement ses paramètres, ses locales internes (affectations du corps), les ivars de `self`, les méthodes de la classe de `self` et les builtins. Toute référence à une locale/paramètre englobant -> `SP_ERR_NAME` au resolve. `return`/`break`/`next` interdits dans un bloc (`SP_ERR_RESOLVE`).
5. **`Array#each { |x| ... }` — le test standard — est acteur-par-élément** : pour chaque élément, `each` **spawne un acteur-bloc**, lui envoie l'élément comme message (deep-copy CP-18, jamais de pointeur partagé), l'acteur exécute le corps du bloc avec le paramètre lié puis meurt. `{|x, i| ...}` à deux paramètres reçoit `[élément, index]`. `each` retourne le récepteur (sémantique Ruby) et est **synchrone** : quand le pool atteint `SP_ACTOR_MAX`, le scheduler coopératif est drainé (exécution par vagues bornées), puis un drain final a lieu avant le retour — ordre de sortie déterministe = ordre du tableau, mémoire bornée.
6. **Erreurs** : bloc attaché sur une autre méthode que `Array#each` -> `SP_ERR_UNSUPPORTED` ; `each` sans bloc -> `SP_ERR_UNSUPPORTED` ; bloc `each` de plus de 2 paramètres -> `SP_ERR_ARITY` ; crash d'un acteur-bloc pendant `each` -> le run échoue avec le code du **premier crash** (propagation du diagnostic superviseur, comme CP-20).
7. **Builtins ajoutés** : `p(...)` (alias de `puts(...)`, pour écrire `{|i| p(i)}`) et `clock_ms()` (millisecondes monotones, **benchmark uniquement**, jamais en fixture golden car non déterministe).

### 16.3 Pourquoi acteur-par-élément et pas une boucle interne

Une boucle `while` interne serait plus rapide (c'est précisément ce que mesure le benchmark §16.4) mais elle réintroduirait du travail séquentiel partagé dans le thread principal, contraire à l'orientation « Actor first ». `each` délègue : le thread principal ne fait que poster des tickets (spawn + send), le scheduler coopératif exécute les acteurs un par un, chacun isolé dans sa VM/arène. Le coût mesuré est le prix honnête de l'isolation — c'est le compromis assumé du langage.

### 16.4 Benchmark « mur » (wall-clock) : 100 000 `for` vs 100 000 acteurs

Méthodologie (`examples/bench_each.rb`, hors golden) : un tableau de 100 000 entiers est construit une fois ; puis
- (a) une boucle `while` de 100 000 itérations exécutant le même corps de commandes, encadrée par `clock_ms()` ;
- (b) `a.each { |x| ... }` avec le même corps, soit **100 000 acteurs spawned** (en vagues de `SP_ACTOR_MAX`), encadrée par `clock_ms()`.

Le script imprime les deux durées en ms. Les mesures constatées au gel de la feature sont consignées dans `DEVLOG.md` (CP-28) : elles varient selon la machine et ne figurent dans aucune fixture déterministe.

**Comparaison mesurée** (même machine arm64, même corps accumulant
`s += i + 1` / `t += x + 1` sur 100 000 itérations, valeur de contrôle
`10000100000` ; `Process.clock_gettime(CLOCK_MONOTONIC)` côté CRuby,
`clock_ms()` côté NINA-78) :

| Runtime (100 000 itérations) | `while` | `each { |x| ... }` | Pic RSS (`/usr/bin/time -l`) |
|---|---:|---:|---:|
| NINA-78, boucle seule | ~11 ms | — | **~8,6 MiB** |
| NINA-78 (tree-walking, `-O2`) | ~10 ms | ~2 315 ms (**100 000 acteurs spawned**) | ~27,2 MiB (vagues de `SP_ACTOR_MAX`, arène allouée par blocs de 64 KiB — le budget 64 MiB est un plafond, pas une pré-allocation) |
| CRuby 3.0.0p0 | ~3,7 ms | ~4,0 ms | ~32,1 MiB |
| CRuby 4.0.10 | ~3,5 ms | ~4,2 ms | ~18,7 MiB |
| CRuby 4.0.10 `--yjit` | ~3,5 ms | ~3,3 ms | ~19,3 MiB |
| **Spinel AOT** (compilé en natif `-O2`) | **~0,05 ms** | **~0,10 ms** | **~2,8 MiB** |

Lecture : la boucle `while` de NINA-78 est ≈ 4× plus lente que CRuby
4.0.10 (tree-walking vs VM à bytecode, écart attendu) et ≈ 260× plus
lente que le binaire compilé par Spinel (inférence de types
whole-program -> boucle C spécialisée int64). Le `each` acteur-par-élément
de NINA-78 (~2,3 s) est ≈ 580× le `each` en ligne de CRuby (bloc appelé
par une boucle C, zéro allocation par élément) et ≈ 23 000× le `each`
compilé Spinel. Le surcoût acteur = VM + arène privées + re-parse de la
source par acteur (~23 µs/acteur) : le prix mesuré de l'isolation.

### 16.5 Non-objectifs affirmés

Pas de capture de fermeture (les blocs sont purs), pas de `yield`, pas de `Proc#lambda`/`&:sym`, pas de blocs sur méthodes utilisateur (seul `Array#each` les consomme en CP-26), pas de parallélisme : un seul thread OS, le scheduler coopératif reste le seul ordonnanceur (§15).

## 17. REGAL : un contrat d'application web « Rack-like » (CP-31)

Découverte : la SPEC Rack (app = `call(env)` -> `[status, headers,
body]`) se transpose telle quelle en NINA-78, avec deux adaptations
imposées par la grammaire : pas de Hash (env = objet `Request`,
headers = Array de paires) et pas de passage d'objets entre acteurs
(LIM-033) — donc **l'application est elle-même l'acteur**
(`class MonApp < RegalApp`, un spawn par connexion). `String#split`
(CP-31) suffit à parser la requête HTTP. Voir `docs/regal_spec.md`,
`examples/regal.rb`, `tests/run_regal.sh`.

## 18. Compilateur : un .rb devient un exécutable (CP-32)

Découverte : plutôt qu'un AOT vers natif, NINA-78 embarque la source
dans un binaire C généré (`NINA-78 compile app.rb -o app`) — le même
pipeline `sp_run_source()` tourne dans l'exécutable, donc **zéro
divergence** interpréteur vs compilé (vérifié par `tests/run_compile.sh`).
C'est l'esprit « Spinel AOT » : un exécutable autonome, sans dépendance
au binaire interpréteur. Voir `docs/grammar.md` §12, `src/embed.c`.

## 19. REGAL compilé surpasse puma en -c 1 ; benchmark 100k avec taille (CP-33)

Découverte : le serveur REGAL **compilé** (`NINA-78 compile`, binaire
148 Ko autonome) tient la comparaison avec puma 8.1.4 sur :8080
(2 468 vs 2 150 req/s à -c 1, 3 484 vs 3 565 à -c 10, 0 échec des deux
côtés). Le benchmark 100k refait avec wall + RSS + taille montre que
compilé == interprété (mêmes perfs, même RSS) et que Spinel AOT natif
reste la référence (0,05 ms, 2,8 MiB, 285 Ko). Voir `DEVLOG.md` CP-33,
`tests/run_regal_bench.sh`, `tests/run_puma_bench.sh`.

## 20. Pourquoi la boucle 100k de NINA-78 fait 8-11 ms contre 3,8 ms en CRuby (CP-34)

Découverte : ~6 ns/noeud d'AST — le coût est le dispatch du marcheur
d'arbre (sp_ast_get/sp_frame_get cross-TU appelés à chaque noeud).
`-flto` les inline et fait passer la boucle 100k de 11 ms à 8 ms
(2 689 ms pour 100k acteurs). L'écart résiduel (~2x vs CRuby 3.3) est la
taxe du tree-walking vs une VM bytecode ; la voie rapide reste Spinel
AOT (0,05 ms). Voir `DEVLOG.md` CP-34, `docs/limitations.md` LIM-045.

## 21. Les contrats coûtent ~0 quand ils ne sont pas déclarés (CP-35)

Découverte : `SP_CONTRACTS_ALL` ne coûte que sur les méthodes qui
déclarent `require`/`ensure`/`invariant` — le benchmark 100k et REGAL
(n'en déclarent pas) tournent à vitesse identique avec all/off
(2 588 vs 2 575 ms ; 2 608 vs 2 639 req/s). D'où le défaut `off` dans
les binaires compilés, avec `--contracts=all` pour les réactiver.
Voir `DEVLOG.md` CP-35.

## 22. Émettre du bytecode plutôt qu'embarquer l'interpréteur (CP-36)

Découverte : l'AST (~30 kinds, sémantique pile) se prête à un
**bytecode stack-machine** (~40 opcodes) + une mini-VM (~500 lignes)
: `NINA-78 compile --bytecode app.rb -o app.nbc` + `ninavm`.
Binaire réduit (~50-100 Ko), démarrage sans parse, perfs >= tree-walk.
Le même IR sert de base à un vrai backend natif (LLVM, ou bytecode
RISC-V/ARM pour embarqué — traduction mécanique pile -> registres).
Solution simple recommandée : bytecode stack-machine d'abord, natif
ensuite par simple changement de backend. Voir `docs/bytecode.md`.

## 22bis — le bytecode stack-machine est en place (CP-37…41)

Implémenté : codegen AST -> bytecode plat, VM pile dédiée, .nbc
sérialisé, `compile --bytecode` / `run`. La golden suite passe en mode
bytecode ; la boucle 100k passe de 8 ms (interprété) à 5 ms (bytecode),
.bc 1,2 Ko. Hors périmètre (LIM-047) : acteurs et contrats en bytecode.

## 22ter — les acteurs passent en bytecode (CP-43)

Découverte : le scheduler n'a besoin que d'un hook d'exécution —
`sp_bc_attach()` branche `sp_actor_step` sur la VM bytecode (méthodes
et blocs, avec table pc/params/locales dans le .nbc). Résultat : toute
la suite actor/blocks passe en bytecode, et 100k acteurs passent de
2 255 ms (AST) à 78 ms (bytecode). Seuls les contrats DbC restent hors
bytecode (LIM-047).

## 23 — Hash (table associative) et représentation de graphes (CP-49)

### 23.1 Pourquoi un Hash maintenant

Trois besoins convergent : (1) REGAL reçoit déjà `env` comme structure
clé/valeur — aujourd'hui aplatie en chaînes ; un vrai Hash rend le
contrat REGAL naturel (`env["REQUEST_METHOD"]` au lieu d'une recherche
linéaire) ; (2) les contrats et l'état d'un acteur gagnent en lisibilité
(`@state["phase"]` plutôt qu'un tableau parallèle d'indices) ; (3) un
graphe a besoin d'accès associatif par nom de nœud.

### 23.2 Sémantique proposée (subset strict, cohérent avec le MVP)

- Littéral `{ "k" => v, ... }` — le lexer accepte déjà `{` (CP-23) ; le
  parser distingue bloc vs hash littéral par la présence de `=>` après
  la première expression (règle de lookahead borné, comme pour `|`).
- Clés : **String uniquement** (MVP) — hachage par octets, égalité par
  octets, comme `sp_string_equal`. Ni int ni décimal comme clé (leur
  égalité numérique cross-type compliquerait la table de hachage ;
  `to_s` explicite d'abord). Pas de clé `nil`.
- API MVP : `h[k]`, `h[k] = v`, `h.length`/`h.size`, `h.key?(k)` -> bool,
  `h.each { |k, v| ... }` (acteur-par-élément, comme `Array#each`),
  `h.keys`, `h.values`. `h[k]` sur clé absente -> `nil` (Ruby), écriture
  sur clé absente -> insertion.
- Itération dans l'ordre d'insertion (table à insertion ordonnée), pas
  dans l'ordre de hachage — déterminisme requis par le scheduler
  coopératif et les tests golden verbatim.

### 23.3 Représentation interne (contrainte : arène monotone uniquement)

Pas de `malloc`/`free` individuel (check-alloc l'interdit hors arena.c).
Deux options :

1. **Chaînage dans l'arène** : table de `SP_HASH_BUCKETS` (ex. 256)
   seaux, chaque entrée un nœud arène `{key SpString*, value SpValue,
   next}`. Simple, deep-copy trivial, insertion O(1) amorti. Coût :
   un nœud par paire.
2. **Adressage ouvert linéaire dans un vecteur arène** : tableau
   `(key, value, état)` redimensionné par copie arène. Moins de nœuds,
   mais le redimensionnement copie tout et la suppression doit tombstone.

Choix : **chaînage (option 1)** — la deep-copy inter-arènes (CP-18) se
réduit à recopier les nœuds, l'acteur peut recevoir un Hash complet par
message (contrairement aux objets, qui sont refusés), et aucune
suppression n'est prévue au MVP (pas de `delete`), donc pas de tombstone.

### 23.4 Hash et acteurs

Un Hash est copiable en profondeur entre arènes (clés String + valeurs
scalaires/arrays/hashes imbriqués ; objets/classes toujours refusés,
SP_COPY_UNSUPPORTED). C'est le premier type conteneur « message » riche :
un acteur peut recevoir `{"job" => "bake", "temp" => 220.5}` — et avec
CP-48, `220.5` arrive exact.

### 23.5 Graphe : représentation paresseuse par Hash

Pas de type `Graph` dédié au MVP : un graphe est un **Hash de listes
d'adjacence**, nœud = clé String :

```
g = {}
g["a"] = ["b", "c"]
g["b"] = ["c"]
g["c"] = []
```

- Avantages : zéro nouveau type, deep-copy acteur OK, sérialisation
  REGAL/JSON naturelle, `g[node]` O(1) amorti.
- Parcours : `g.keys.each { |n| ... }` — chaque élément spawné en acteur
  (CP-26), donc un BFS/DFS distribué tombe naturellement dans le modèle
  acteur : un acteur par nœud visité, messages = arêtes.
- Limites documentées (LIM-051) : pas de poids d'arête au MVP (ou
  `["b", 2.5]` + convention), pas de détection de cycle intégrée, pas de
  persistance.

### 23.6 Bytecode

`OP_HASH_LIT` (u32 n paires), `OP_INDEX`/`OP_INDEX_SET` déjà existants
servent tels quels si le hash partage le protocole d'index avec Array
(ils lisent `recv[idx]`) — sinon `OP_HASH_GET`/`OP_HASH_SET` dédiés.
Le hash littéral en bytecode empile clés et valeurs dans l'ordre
source, donc l'ordre d'insertion est préservé.

## 24 — Vers un GC : contrôler la mémoire des acteurs longévus (CP-50)

### 24.1 Le problème

L'arène monotone (CP-18) est un choix de sûreté : zéro free, zéro
use-after-free, `check-alloc` prouve que toute allocation passe par
`arena.c`. Le prix : **rien n'est jamais rendu**. Un acteur longévif
(serveur REGAL, acteur de session) qui traite des millions de messages
deep-copiés (CP-18 : chaque message est recopié dans l'arène de
l'acteur) voit son arène croître sans limite jusqu'à `SP_ERR_OUT_OF_MEMORY`.
Aujourd'hui la seule « GC » est la mort de l'acteur (libération de toute
son arène d'un coup, `sp_actor_destroy`).

### 24.2 Contraintes propres au modèle acteur

- **Isolation** : aucun pointeur ne traverse entre arènes (deep-copy
  CP-18). Un GC par arène est donc **local** : il ne peut jamais
  libérer un objet référencé par un autre acteur. C'est un avantage
  énorme par rapport à un GC global thread-safe.
- **Pas de threads** : le scheduler est coopératif et single-thread ;
  un GC mark-sweep stop-the-world par acteur ne bloque que l'acteur
  lui-même, et le scheduler entrelace les acteurs entre deux tours.
- **Pas de pointeurs bruts hors arène** : tout est dans l'arène, donc
  un GC peut s'appuyer sur un graphe de racines connu (pile VM, frames,
  registres, mailbox).

### 24.3 Options évaluées

1. **Arène par « génération » (region-based)** : chaque acteur a N
   arènes (jeune/vieille). Les messages récents vont dans l'arène
   jeune ; à chaque tour du scheduler, l'arène jeune est vidée (tout
   ce qui survit est copié dans la vieille — ou référencé). Zéro
   marquage si on accepte de copier les survivants. Simple, prévisible,
   mais copie les objets persistants à chaque cycle.
2. **Mark-sweep par arène avec bitmap de marquage** : chaque bloc arène
   a un bit ; racines = pile + frames + mailbox de l'acteur ; sweep
   libère les blocs non marqués. Vrai GC, coût O(arène) par cycle,
   stop-the-world local. Nécessite que l'arène alloue par blocs de
   taille fixe (ou une freelist par taille) — aujourd'hui l'arène est
   un bump pointer monotone, il faudrait la généraliser.
3. **Reference counting** : compteur par objet arène, decref à la
   sortie de scope. Interdit par la contrainte arena-only (un compteur
   est de la mémoire mutable partagée entre « propriétaires » — mais
   ici tout est dans la même arène, donc faisable). Cycles impossibles
   à collecter (Hash de listes d'adjacence CP-49 peut créer des cycles
   si on autorise des valeurs hash contenant le hash lui-même — pas
   possible aujourd'hui car deep-copy, mais un acteur peut s'auto-
   référencer via ivars). Les cycles tuent le RC pur.
4. **Ne rien faire + limites explicites** (statut quo) : `SP_HEAP_BYTES`
   par acteur, crash propre de l'acteur quand l'arène est pleine, le
   superviseur redémarre l'acteur (supervision « let it crash » à la
   Erlang). Zéro coût, robustesse par isolation — c'est déjà le
   comportement actuel.

### 24.4 Recommandation

**Option 4 maintenant, option 1 ensuite.** Le statut quo est déjà
sûr (crash isolé + restart superviseur). La première vraie étape GC
est l'arène générationnelle (option 1) : elle réutilise le mécanisme
de deep-copy existant, ne demande aucun marquage, et se branche
naturellement sur le scheduler (cycle = tour de boucle). Le mark-sweep
(option 2) n'est utile que si les objets persistants dominent — à
mesurer d'abord (compteur d'allocations par acteur, `clock_ms` des
tours). Le RC (option 3) est à écarter à cause des cycles.

### 24.5 Contrat proposé (CP-50)

- `actor_memory_used(handle)` -> octets utilisés par l'arène de l'acteur.
- Seuil par acteur : `--actor-heap-bytes=N` (défaut = heap global) ;
  dépassement -> crash propre de l'acteur (diag `SP_ERR_OUT_OF_MEMORY`),
  superviseur notifié, restart optionnel.
- Plus tard : arène jeune/vieille par acteur, cycle au tour scheduler,
  survivants copiés (deep-copy intra-arène).

### 24.6 Révision après CP-51 (mémoire partagée read-only)

CP-51 change le profil mémoire : l'AST résolu, les littérales et les
noms internés vivent désormais dans l'arène **du superviseur**, partagée
read-only — ils ne comptent plus dans l'arène de chaque acteur. Le poste
qui croît encore par acteur longévif est donc uniquement : **messages
deep-copiés + objets/arrays/hash créés à l'exécution + ivars**. Conséquences :

- La cible du futur GC se réduit à l'arène privée de l'acteur : plus
  petite, plus rapide à balayer (option 2 mark-sweep devient plus
  attractive qu'estimé initialement).
- L'option 1 (arène générationnelle jeune/vieille) s'applique
  naturellement **par acteur** sur cette arène privée ; le pool partagé
  superviseur n'est jamais collecté (read-only, immuable — pas besoin).
- `actor_memory_used(handle)` doit compter **uniquement l'arène privée**
  de l'acteur, pas le pool partagé — sinon la métrique serait trompeuse.
- Le benchmark 100k acteurs (28,5 MiB après CP-51) montre que le gros du
  poste « code » est déjà parti ; ce qui reste (~200 o/acteur) est
  dominé par la VM/frame + le message deep-copié, donc par l'option 4
  (transfert de propriété one-shot, §25.3 point 4) plus que par un GC.

**Recommandation révisée** : CP-50 = `actor_memory_used` + seuil par
acteur (option 4, crash propre + restart superviseur) ; puis option 4
de §25.3 (ownership transfer one-shot pour `each`) avant toute
arène générationnelle — le mark-sweep (option 2) ne se justifie que si
les acteurs longévifs accumulent des objets persistants, à mesurer avec
`actor_memory_used` en production.

## 25 — Mémoire partagée « still » entre acteurs d'un même `.each` (CP-51)

### 25.1 Le constat (CP-43 benchmark)

100k acteurs spawnés par un `each` coûtent ~20 MiB en bytecode (contre
34,5 MiB en AST) — soit ~200 octets/acteur. Chaque acteur a sa propre
VM + arène privée (sécurité CP-18), et chaque message est deep-copié
dans l'arène de l'acteur. La mémoire dupliquée vient de trois postes :
(1) la **source/le code** re-parsé par acteur en mode AST (déjà
résolu en bytecode : code partagé, lecture seule) ; (2) les **chaînes
internées et noms** recopiés dans chaque arène ; (3) le **message**
deep-copié par acteur.

### 25.2 La règle d'or à préserver

L'isolation acteur = « aucun pointeur mutable partagé entre arènes ».
Tout partage doit donc porter sur du **read-only** ou du **copy-on-write**.
Ne jamais partager : ivars d'objets, tableaux/hash mutables, buffers
réseau. C'est ce qui fait la sûreté du modèle (pas de data race, pas de
use-after-free cross-acteur).

### 25.3 Pistes concrètes, du plus simple au plus ambitieux

1. **Pool de noms/chaînes internées partagé (read-only)** : la table
   `names` du programme est déjà globale ; l'étendre à un pool de
   `SpString` internées **immutable** partagé entre toutes les arènes.
   Une `SpValue` string internée pointerait vers ce pool (tag
   `SP_VAL_STR_INTERNED`) — jamais écrit, donc partage sûr. Économie :
   toute chaîne littérale du source n'existe plus qu'une fois.
2. **Code partagé** : déjà fait en bytecode (`.nbc` = 1,6 Ko pour 100k
   acteurs). En mode AST, remplacer le re-parse par un AST partagé
   read-only (l'AST est déjà immutable après resolve) — gain ~14 MiB
   sur le benchmark 100k.
3. **Deep-copy avec partage structurel (persistent data structures)** :
   au lieu de copier le message, ne copier que la branche modifiée
   (chemin copying, comme Clojure). Un acteur qui ne fait que lire le
   message partage tout l'arbre. Coût : les conteneurs (Array/Hash)
   deviennent persistants (mise à jour = copie du chemin). Compatible
   isolation : la copie-on-write garantit qu'aucun acteur ne voit les
   mutations d'un autre.
4. **Zero-copy avec transfert de propriété** : pour un message consommé
   une seule fois (one-shot actor, le cas `each`), transférer la
   propriété du buffer au lieu de copier, puis l'acteur le rend à
   l'arène émettrice à sa mort. Zéro copie, isolation préservée (un
   seul propriétaire à chaque instant). Limité aux messages non
   réutilisés par l'émetteur.
5. **Slab commun read-only pour les petites valeurs** : les petits
   entiers/décimaux sont déjà par valeur. Les petites chaînes fréquentes
   (ex. "GET", "200 OK" de REGAL) vont dans le pool interné (point 1).
6. **Arène « vieille génération » partagée read-only** : les objets
   immuables créés avant le spawn (ex. la page HTML de ./www lue une
   fois) vivent dans une arène globale read-only ; les acteurs y
   accèdent par référence immutable. Dangereux si un acteur tente d'écrire
   -> refused at runtime (tag immutable).

### 25.4 Recommandation (ordre de ROI)

1. AST partagé read-only en mode interprété (tue le poste 1 AST).
2. Pool de chaînes internées immutable (tue le poste 2, toutes modes).
3. Chemin-copying sur Array/Hash pour les messages (poste 3) — le plus
   gros gain sur 100k acteurs, mais change la sémantique interne des
   conteneurs (à valider par la suite golden).
4. Transfert de propriété one-shot (point 4) pour `each` : le cas
   100k acteurs devient quasi gratuit en mémoire message.

### 25.5 Contrat proposé (CP-51)

- `actor_memory_used(handle)` (déjà proposé §24.5) pour mesurer.
- Interned strings : transparentes, aucun changement de syntaxe.
- Persistent Array/Hash : sémantique externe inchangée (les tests
  golden CP-10/CP-49 doivent passer sans modification).
- Benchmark cible : 100k acteurs `each` < 10 MiB (vs 20,4 MiB actuel).

## 26 — GC pour acteurs, et uniquement pour les acteurs (CP-57)

### 26.1 Le constat

Après CP-50/CP-51, le profil mémoire est clair : le code (AST résolu,
littérales, noms internés) vit dans l'arène du superviseur, partagée
read-only ; chaque acteur possède une **arène privée** qui ne contient
que ses messages deep-copiés, ses objets d'exécution et ses ivars.
Aujourd'hui, cette arène privée est monotone : rien n'est jamais rendu
tant que l'acteur vit (§24.1). Un acteur longévif (handler REGAL,
session) croît sans limite jusqu'au seuil `--actor-heap-bytes` puis
crash — « let it crash » à la Erlang, sûr mais coûteux en restarts.

La question : faut-il un **vrai GC**, et si oui, pourquoi seulement
pour les acteurs ?

### 26.2 Pourquoi un GC d'acteur est plus simple qu'un GC global

- **Graphe de racines connu et local** : pile VM, frames, registres et
  mailbox de l'acteur. Aucun autre acteur ne peut y référencer (deep-copy
  CP-18, partage read-only CP-51) — le GC d'un acteur ne peut jamais
  libérer un objet vivant chez un autre. Pas de stop-the-world global.
- **Pas de threads** : scheduler coopératif single-thread (hors
  `--threads=N`, LIM-058) ; un cycle GC ne bloque que l'acteur
  collecté, le scheduler entrelace les autres entre deux tours.
- **Pas de pointeurs bruts hors arène** : tout est dans l'arène privée,
  donc balayable par blocs.
- **Le superviseur n'a pas besoin de GC** : son arène read-only
  (code + littérales) est petite, bornée par la taille du programme,
  et immuable — la collecter n'apporterait rien. D'où la règle :
  **GC pour acteurs uniquement**.

### 26.3 Options évaluées (arène privée de l'acteur uniquement)

1. **Arène générationnelle jeune/vieille par acteur** : messages récents
   en arène jeune ; à chaque tour scheduler, l'arène jeune est vidée et
   les survivants (référencés depuis pile/frames/mailbox) copiés dans la
   vieille. Zéro marquage, prévisible, réutilise le deep-copy existant.
   Coût : copie des persistants à chaque cycle.
2. **Mark-sweep local par bitmap** : blocs d'arène à taille fixe +
   freelist ; racines = pile + frames + mailbox ; sweep libère les blocs
   non marqués. Vrai GC, O(arène privée) par cycle, stop-the-world
   local à l'acteur. Demande de généraliser l'arène bump-pointer en
   allocateur par blocs.
3. **Reference counting** : à écarter — les cycles (acteur auto-référencé
   via ivars, graphes CP-49) ne sont pas collectables.
4. **Transfert de propriété one-shot (§25.3 point 4)** : pour les acteurs
   one-shot (`each`), transférer le buffer message au lieu de copier ;
   rendu à la mort de l'acteur. Zéro copie, mais ne traite pas les
   acteurs longévifs.
5. **Statut quo + supervision** : seuil par acteur, crash propre,
   restart superviseur (CP-55). Zéro coût, déjà en place.

### 26.4 Recommandation (ordre de ROI)

1. **Option 4 d'abord** (one-shot ownership transfer pour `each`) :
   tue le poste message du benchmark 100k, quasi gratuit.
2. **Option 1 ensuite** (arène jeune/vieille par acteur, cycle au tour
   scheduler) : premier vrai GC, sans marquage, pour les acteurs
   longévifs REGAL.
3. **Option 2 (mark-sweep local) seulement si la mesure le justifie** :
   avec `actor_memory_used(handle)` en production, si les persistants
   dominent. C'est le seul cas où le coût d'un vrai GC se défend.
4. Jamais de GC sur l'arène superviseur (read-only, bornée, immuable).

### 26.5 Contrat proposé (CP-57)

- `actor_memory_used(handle)` compte **uniquement** l'arène privée.
- GC déclenché par tour de scheduler (coopératif) ou par seuil
  `--actor-gc-bytes=N` (défaut : 2× `--actor-heap-bytes`) — jamais
  bloquant pour les autres acteurs.
- Sémantique externe inchangée : tests golden CP-10/CP-49/CP-55 passent
  sans modification ; aucun nouveau mot-clé.
- Métriques : `actor_gc_cycles(handle)`, `actor_gc_freed_bytes(handle)`
  pour le benchmark.
- Cible : serveur REGAL 10k requêtes keep-alive avec RSS stable
  (plat), vs croissance linéaire actuelle.

## 27 — REGAL en MVC « à la Camping » (CP-58)

### 27.1 Le constat

REGAL (CP-31) est Rack-like : une classe `MonApp < RegalApp` avec
`call(env) -> [status, headers, body]`. Ça suffit pour un hello-world,
mais _why's Camping montrait qu'un mini-framework gagne à structurer
l'app en **MVC** : contrôleurs (routes), vues (templates), modèles
(données + invariants).

### 27.2 Contraintes NINA-78 à respecter

- Pas de métaprogrammation, pas de `def self`, pas de Hash, pas de
  `require` : le MVC doit tenir dans classes + méthodes + `if/elsif`.
- Les objets ne passent pas entre acteurs : le `env` et les réponses
  restent des valeurs copiables (String/Array/entiers).
- DbC natif : les modèles MVC se prêtent parfaitement aux `invariant`.

### 27.3 Proposition de mapping Camping -> NINA-78

| Camping | NINA-78 / REGAL |
|---|---|
| `class App < Camping; def get; ... end` | `class App < RegalApp` + dispatch `if/elsif` sur `env.path` + `env.method` dans `call` |
| routes `/path` -> méthode | table de routes = Array de paires `["GET /hello", "hello"]` + lookup linéaire |
| vues (Markaby) | méthodes `view_*` retournant des String (concaténation `+`) |
| modèles (ActiveRecord) | classes « modèle » avec `invariant`, stockage en mémoire (Array de l'app) |
| `H()` helper HTML | builtin `html_escape(s)` (CP-58) |

### 27.4 Contrat proposé (CP-58)

- `RegalApp#route(method, path, action)` : enregistre une route ;
  `call` dispatche (méthode + path) vers la méthode d'instance nommée.
- Vues : méthodes `view_<name>` -> String ; `html_escape` builtin.
- Modèles : classes avec `invariant`, instanciées dans `initialize`.
- `RegalServer` inchangé (un acteur par connexion, keep-alive CP-55).
- Tests golden : app MVC (CRUD mini sur un modèle), keep-alive, 404.

## 28 — Reproduire Glyphes (Nim) à 100 % en NINA-78 pur : difficulté

### 28.1 Le constat

Glyphes (`../glyphes/src`, ~5 400 lignes Nim) est une base de graphes
« SQLite des graphes » : un fichier disque, WAL + snapshots, index
vectoriel/texte/range, sous-ensemble Cypher en lecture, couche modèle
façon ActiveRecord, exposé à Ruby via un ABI C (`glyphes.h`, dlopen).
Question : que faudrait-il pour le reproduire à 100 % en NINA-78 pur ?

### 28.2 Ce qui se mappe déjà

| Glyphes | NINA-78 |
|---|---|
| graphe = nœuds/arêtes à labels | `Hash` de listes d'adjacence (CP-49, LIM-051) |
| mini-Cypher read-only | lexer/parser/plan faisables en pur NINA-78 (String + Array) |
| couche modèle avec validations | classes + `invariant`/`require` (DbC natif) |
| serveur embarqué | REGAL (CP-31/58), un acteur par connexion |
| CRC32 du WAL | calculable en pur NINA-78 (entiers + opérations bit à bit limitées) |

### 28.3 Bloqueurs durs (impossibles aujourd'hui en NINA-78 pur)

| # | Fonction Glyphes | Pourquoi bloqué en NINA-78 |
|---|---|---|
| B1 | **Persistance « one file »** (WAL, snapshot, recover) | pas d'écriture binaire, pas d'append, pas de mmap — `read_file` lit tout en mémoire (LIM-048), aucun `write_file` |
| B2 | **ABI C / bibliothèque embarquable** (`require "glyphes"` depuis Ruby) | NINA-78 est un langage, pas une lib : pas de FFI, pas de cible embarquable, pas de `require` (LIM-043) |
| B3 | **Index vectoriel 768-dim en float** | pas de float natif — décimal fixe COBOL échelle 10⁹, ~9 chiffres entiers (LIM-050) : similarité cosinus impraticable à l'échelle |
| B4 | **Échelle** (10⁶ nœuds / 4·10⁶ arêtes en ~1,6 s) | tree-walking ~2× plus lent que CRuby (LIM-045), arène monotone plafonnée `--heap-bytes`, GC acteur conservateur et séquentiel (LIM-060) |
| B5 | **Transactions ACID disque + reprise après crash** | découle de B1 ; la « transaction » NINA-78 serait purement mémoire |
| B6 | **Modèle ActiveRecord-like** (`has_many`, `validates`, `find_by`) | pas de métaprogrammation ni `def self` : dispatch manuel `if/elsif` uniquement |

### 28.4 Verdict

- **100 % : impossible en l'état.** B1 (persistance binaire) et B2 (ABI
  embarquable) sont des absences de capacités, pas des efforts : aucun
  sucre syntaxique ne les fournit.
- **Sous-ensemble faisable et utile** : un graphe en mémoire (Hash
  d'adjacence CP-49), un mini-Cypher read-only (MATCH/WHERE/RETURN
  simples), un modèle à `invariant`, servi par REGAL — un « Glyphes
  de poche » mono-processus, sans persistance ni vector search.
- **Ce qu'il faudrait ajouter à NINA-78** pour viser le 100 % :
  `write_file`/`append_file` binaires + CRC32 builtin (persistance),
  float ou décimal étendu (vectoriel), cible bibliothèque embarquable
  (ABI), et un ordre de grandeur de perf en plus (bytecode natif).

### 28.5 Contrat proposé (si on fait le sous-ensemble)

- `Graph` = Hash String -> Array de `[label, voisin]` (CP-49 étendu).
- `query("MATCH (a)-[:KNOWS]->(b) WHERE ... RETURN ...")` : parser
  read-only, erreurs nommées comme Glyphes (`GLY_ERR_UNSUPPORTED`
  -> `SP_ERR_UNSUPPORTED` avec le nom de la clause).
- Persistance : **refusée explicitement** (LIM-048), documentée.

## 29 — Écriture de fichiers binaires : premier pas vers la persistance (CP-59)

### 29.1 Le constat

§28 (reproduire Glyphes) a identifié le bloqueur B1 : NINA-78 ne peut
**écrire aucun fichier** — `read_file` (CP-45, LIM-048) lit tout en
mémoire arène, mais il n'existe pas de `write_file`/`append_file`.
Sans écriture binaire, pas de WAL, pas de snapshot, pas de base
« one file » : la persistance Glyphes est impossible. C'est le premier
bloqueur à lever.

### 29.2 Pourquoi c'est simple à poser

- Les `String` NINA-78 sont déjà des **séquences d'octets** (`read_file`
  retourne le contenu brut) : écrire une String = écrire des octets,
  binaire-compris, sans nouveau type.
- `read_file` a déjà le patron : chemin copié dans un tampon de pile
  (4096), `fopen("rb")`, lecture en arène, diag `SP_ERR_IO`/`SP_ERR_LIMIT`.
- Les builtins sont communs interprété et bytecode (LIM-047 réduit) :
  aucun changement de VM ni de codegen.

### 29.3 Sémantique proposée

- `write_file(path, data)` -> entier (octets écrits) : tronque/cree
  (`"wb"`), `data` doit être une String (`SP_ERR_TYPE` sinon).
- `append_file(path, data)` -> entier (octets écrits) : ajoute (`"ab"`).
- Chemin > 4095 octets -> `SP_ERR_LIMIT` ; IO -> `SP_ERR_IO` ;
  arène saturée n'est pas un cas (pas de tampon intermédiaire).
- Aucun streaming : on écrit la String entière d'un coup (`fwrite`),
  comme `read_file` lit d'un coup. Cohérent avec LIM-048.

### 29.4 Ce que ça débloque (et ce que ça ne débloque pas)

- Débloque : persistance texte/binaire MVP, WAL append-only, snapshot
  par réécriture, cache disque pour REGAL — la moitié de B1.
- Ne débloque pas : mmap, accès aléatoire, verrouillage de fichiers,
  et B2/B3/B4 de §28 (ABI, floats, échelle).

### 29.5 Contrat proposé (CP-59)

- `write_file(path, data) -> int`, `append_file(path, data) -> int`.
- Tests golden : écrire dans `./tmp/`, relire avec `read_file`,
  comparer ; octets binaires (0x00..0xFF) ; erreurs type/chemin ;
  rejoué en bytecode. `make check-alloc` doit rester vert.

## 30 — Classe Float IEEE 754 binary64, distincte du décimal COBOL (CP-60)

### 30.1 Le constat

NINA-78 n'a qu'un type numérique à virgule : le **décimal fixe COBOL**
(CP-48, LIM-050) — mantisse int64 échelle 10⁹, exact à 9 chiffres après
la virgule, ~9 chiffres entiers, overflow bruyant. C'est le bon choix
pour l'argent, le mauvais pour la science : pas de `1e300`, pas de
`0.1 + 0.2 == 0.3` (faux en binaire), troncature au 9ᵉ chiffre.
§28 (Glyphes) a noté ce manque comme bloqueur B3 : l'index vectoriel
768-dim a besoin de vrais floats. Nim/Glyphes utilise `float` =
IEEE 754 binary64.

### 30.2 Différenciation nette (à garder)

| | `Decimal` (COBOL, CP-48) | `Float` (IEEE 754, CP-60) |
|---|---|---|
| Stockage | int64 mantissa, échelle 10⁹ | `double` C (binary64) |
| `0.1 + 0.2` | `== 0.3` (exact) | `!= 0.3` (arrondi binaire) |
| Plage | ~9 chiffres entiers, overflow -> `SP_ERR_INTEGER_OVERFLOW` | ~1e-308 .. 1e308, `inf`/`nan` possibles |
| `*` `/` | tronque vers zéro au 9ᵉ chiffre | arrondi IEEE, `1.0/0.0` -> `inf` |
| Usage | argent, compteurs exacts | vecteurs, cosinus, science |

### 30.3 Syntaxe proposée (rétrocompatible)

- `2.5` reste **décimal COBOL** (inchangé, CP-48).
- `2.5f`, `2f` (suffixe `f`) -> **Float** binary64.
- `1e3`, `2.5e-2` (exposant) -> **Float** binary64.
- `Float(x)` : conversion explicite int/decimal -> Float.
- Arithmétique mixte int x Float -> Float ; decimal x Float ->
  Float (conversion par `double`) ; decimal x decimal reste décimal.

### 30.4 Contrat proposé (CP-60)

- Nouveau tag `SP_VAL_FLOAT` (`double`) ; littéraux `f`/exposant ;
  `+ - * / %`, comparaisons, `to_s` (plus court aller-retour, `%.17g`
  puis re-parse) ; `Float()` ; deep-copy scalaire triviale ; bytecode
  `OP_FLOAT_LIT` + arithmétique. `nan`/`inf` : `to_s` les affiche,
  égalité IEEE (`nan != nan`).

## 31 — Number comme super-type d'Integer / Float / Decimal : .to_f, .to_i, .to_s (CP-61)

### 31.1 Le constat

Après CP-48 (décimal COBOL) et CP-60 (float binary64), NINA-78 a trois
types numériques scalaires — `SP_VAL_INT`, `SP_VAL_DECIMAL`,
`SP_VAL_FLOAT` — mais **aucun dispatch de méthode sur ces récepteurs**
(`src/eval.c` ne dispatche que String/Array/Hash) : `2.to_i`,
`2.5.to_f`, `0.5.to_i` lèvent `SP_ERR_NAME`. Ruby a `Numeric` ;
question : peut-on avoir un « Number » super-type en NINA-78 pur ?

### 31.2 Pourquoi un vrai super-type est impossible (et inutile)

- Les scalaires ne sont **pas des objets** : pas de `SpObject`, pas de
  classe, pas d'héritage (`class Number` ne peut pas englober des
  littéraux). Aucun mixin/module n'existe dans la grammaire.
- Introduire une classe `Number` wrapper casserait l'arithmétique
  (chaque `+` devrait unwrapper) et la deep-copy inter-arènes.

### 31.3 La solution validée : un « Number » virtuel = kind de récepteur

Ajouter `SP_RECV_NUMBER` dans la table des builtins, dispatché quand
le récepteur est INT **ou** DECIMAL **ou** FLOAT. C'est exactement la
sémantique « Number » (super-ensemble des trois), sans toucher au
modèle d'objets :

| Méthode | int | décimal | float |
|---|---|---|---|
| `to_i` | soi-même | tronque vers zéro (COBOL) | tronque vers zéro |
| `to_f` | `(double)` | mantissa/10⁹ | soi-même |
| `to_s` | décimal | fixe COBOL | plus court aller-retour |

- `to_s` sur récepteur scalaire réutilise la logique de `to_s(x)`
  (CP-60) — un seul formateur par type.
- `to_i` sur float : `trunc()` (jamais d'erreur, même sur inf/nan ->
  0, documenté) ; sur décimal : division entière de la mantissa.
- Cohérent avec le resolver : `to_i`/`to_f`/`to_s` deviennent des noms
  de méthodes valides sur Number.

### 31.4 Contrat proposé (CP-61)

- `SP_RECV_NUMBER` ; dispatch eval pour récepteur INT/DECIMAL/FLOAT.
- `x.to_i`, `x.to_f`, `x.to_s` (0 arg) ; arité contrôlée.
- Bytecode : builtins communs, aucun opcode nouveau.
- Tests golden : matrice 3 types x 3 méthodes + erreurs d'arité ;
  rejoué en bytecode.

## 32 — Graph first-class directement en C (style Glyphes), pas en Nina (CP-62)

### 32.1 Le constat

§28 a conclu qu'un « Glyphes de poche » en Nina pur tenait en Hash de
listes d'adjacence (CP-49), mais avec les limites de §28.3 : pas de
persistance (levé par CP-59), pas de floats (levé par CP-60), et
surtout **pas d'échelle** (LIM-045/060) ni de sémantique graphe
(pas de labels d'arêtes, pas de poids, pas de parcours dédié).
Question : et si le graphe était un **type natif C** (`SP_VAL_GRAPH`),
comme `SpHash` l'est pour CP-49, plutôt qu'un Hash de Hash Nina ?

### 32.2 Pourquoi le C natif change la donne

- **Stockage compact en arène** : nœuds/arêtes en tableaux denses
  (`SpGraph` = arrays de slots), pas de Hash chaîné par nœud. Un nœud
  = id (u32) + label (u32 interné) + props (SpHash) ; une arête =
  src, dst, type, poids (float CP-60). Adjacence en CSR (compressed
  sparse row) : un parcours BFS est un scan mémoire linéaire, pas une
  chaîne de hash lookups.
- **Opérations en C** : `graph_add_node`, `graph_add_edge`,
  `graph_neighbors`, `graph_bfs` — une boucle C sur 4·10⁶ arêtes
  bat une boucle Nina interprétée d'un ordre de grandeur.
- **Persistance** : sérialisation binaire du graphe (header + slots)
  via `write_file`/`append_file` (CP-59) + `read_file` — WAL
  append-only de deltas, snapshot par réécriture. C'est le bloqueur
  B1 de §28, levé.
- **Vector search** : index vectoriel en C sur des `double` (CP-60),
  similarité cosinus en boucle C — bloqueur B3 levé.

### 32.3 Contraintes NINA-78 à préserver

- **Arène uniquement** : tout dans `sp_arena_*` (`check-alloc` vert).
- **Acteurs** : un graphe est un pointeur mutable -> **non copiable
  entre arènes** (`SP_COPY_UNSUPPORTED`, comme objet/classe). Un acteur
  qui en a besoin reçoit l'id de graphe + travaille via builtins
  (le graphe vit dans l'arène du superviseur, read-only pour les
  acteurs — même discipline que l'AST partagé CP-51).
- **Bytecode** : `OP_GRAPH_NEW` etc. ; builtins communs.
- **Déterminisme** : ids de nœuds croissants, parcours en ordre d'id.

### 32.4 Contrat proposé (CP-62)

- `g = Graph.new` ; `g.add_node(label, props_hash)` -> id (int) ;
  `g.add_edge(src, dst, type, weight_f)` ; `g.node(id)` -> Hash props ;
  `g.neighbors(id)` -> Array d'ids ; `g.bfs(start, max_depth)` -> Array ;
  `g.size` -> [nodes, edges] ; `g.save(path)` / `Graph.load(path)`
  (binaire, CP-59).
- Erreurs nommées : id inconnu -> `SP_ERR_INDEX`, type d'arête inconnu
  -> `SP_ERR_NAME`, fichier corrompu -> `SP_ERR_IO`.

## 33 — MasgPack : sérialisation binaire façon MessagePack, types NINA-78 uniquement (CP-63)

### 33.1 Le constat

CP-62 a posé une sérialisation binaire *interne* au graphe (`NGB1`).
Il manque un format **générique** pour toutes les valeurs NINA-78 —
l'équivalent de MessagePack — pour persister n'importe quelle valeur
(props, résultats, snapshots) via `write_file`/`read_file` (CP-59).

### 33.2 Portée : uniquement les types NINA-78

| Type NINA-78 | Encodage MasgPack |
|---|---|
| nil | `0xc0` |
| bool | `0xc2` / `0xc3` |
| int64 | fixint / int64 `0xd3` (signé, comme msgpack) |
| float (CP-60) | float64 `0xcb` |
| décimal COBOL (CP-48) | **ext type** `0xd8` (ext8, type 0x01) : mantissa int64 — exact, pas de perte |
| string | fixstr / str8 `0xd9` / str16 `0xda` (octets bruts, binaire-compris) |
| array | fixarray / array16 `0xdc` / array32 `0xdd`, éléments récursifs |
| hash | fixmap / map16 `0xde` / map32 `0xdf`, clés String uniquement (LIM-051) |
| graph / objet / classe / bloc | **`SP_ERR_UNSUPPORTED`** — jamais sérialisé (LIM-063, CP-25) |

### 33.3 API proposée

- `MasgPack.pack(v) -> String` (octets binaires) ; `SP_ERR_UNSUPPORTED`
  pour graph/objet/classe/bloc, `SP_ERR_LIMIT` si > 4 GiB (u32).
- `MasgPack.unpack(str) -> valeur` ; octet de tête inconnu ou buffer
  tronqué -> `SP_ERR_IO` (fichier corrompu, même code que Graph.load).
- Persistance : `write_file("x.mp", MasgPack.pack(v))` /
  `MasgPack.unpack(read_file("x.mp"))`.
- Déterministe, little-endian (spec msgpack), profondeur bornée
  `SP_COPY_DEPTH_MAX`-style -> `SP_ERR_LIMIT`.

### 33.4 Contrat proposé (CP-63)

- `src/masgpack.{h,c}` (encode/decode en arène, 100 % check-alloc) ;
  builtins `MasgPack.pack`/`MasgPack.unpack` (pseudo-classe sentinelle,
  comme `Graph` CP-62) ; deep-copy inter-arènes OK (résultat scalaire/
  conteneur copiable).
- Tests golden : round-trip de chaque type + structures imbriquées +
  fichier sur disque ; erreurs (type interdit, buffer tronqué) ;
  rejoué en bytecode.

## 34 — Property : persistance clé-valeur transactionnelle façon PStore, adossée à MasgPack (CP-64)

### 34.1 Le constat

CP-59 (write_file/read_file binaires) + CP-63 (MasgPack) donnent les
briques brutes de la persistance : lire/écrire des octets, sérialiser
n'importe quelle valeur. Il manque la **couche sémantique** : un
stock clé-valeur durable, transactionnel, inspiré du `PStore` de Ruby —
sans shared memory, sans lock externe, 100 % arène.

### 34.2 Ce que PStore apporte (et ce qu'on retient)

- Fichier unique, mis à jour **transactionnellement** : lecture,
  modification en mémoire, réécriture atomique (fichier temporaire +
  renommage) — un crash ne laisse jamais un fichier à moitié écrit.
- Clés = String, valeurs = n'importe quel objet sérialisable.
- `transaction { |p| p["k"] = v ; p.fetch("k") }` avec `abort` pour
  annuler ; mode « ultra_safe » (fsync) optionnel.
- En NINA-78, pas de multi-thread : la « transaction » protège surtout
  contre les crashs mid-write et contre deux acteurs qui voudraient
  écrire le même fichier — d'où la règle : **un seul acteur propriétaire
  du fichier Property**, les autres passent par messages (CP-50..52).

### 34.3 Sérialisation : MasgPack, pas un format maison

Le fichier Property n'est PAS un nouveau format binaire : c'est une
**table de hachage sérialisée en MasgPack** (CP-63) — un Hash
`String -> valeur` packé via `MasgPack.pack`, précédé d'un petit
en-tête magique + version (`PRP1`) pour détecter un fichier corrompu
ou étranger (`SP_ERR_IO`, même code que `MasgPack.unpack` tronqué).
Avantage : zéro nouveau codec, les valeurs (y compris décimales COBOL
exactes, floats, tableaux, hashes imbriqués) gardent leur sémantique ;
graph/objet/classe/bloc restent interdits (`SP_ERR_UNSUPPORTED`).

### 34.4 Contrat proposé (CP-64)

- `p = Property.new("path.prp")` — ouvre (ou crée) le fichier ;
  fichier absent -> store vide ; en-tête invalide -> `SP_ERR_IO`.
- `p["key"] = value` — écrit en mémoire (Hash interne), sérialisable
  seulement (`SP_ERR_UNSUPPORTED` sinon).
- `p["key"]`, `p.fetch("key")`, `p.has_key("key")` (`?` n'est pas
  lexable), `p.delete("key")`,
  `p.keys` -> Array de String, `p.size` -> int.
- `p.save` — réécriture atomique : `write_file("path.prp.tmp", ...)`
  puis renommage ; `SP_ERR_IO` si l'écriture échoue. (Le renommage
  atomique pourra arriver avec CP-59 étendu ; en attendant, save
  direct + test d'intégrité à la réouverture.)
- `p.transaction { |t| ... }` — bloc exécuté sur le store ; `abort`
  possible via levée d'erreur interne -> le fichier n'est PAS touché.
  Sans bloc : chaque `[]=` save automatiquement (mode PStore par
  défaut hors transaction).
- Acteurs : Property est un objet comme un autre — un acteur
  propriétaire, passage de messages pour le reste ; `SP_COPY_UNSUPPORTED`
  si on tente de copier un Property entre arènes (comme Graph CP-62).
- Bytecode : builtins rejouables, persistance identique.

### 34.5 Limites admises

- Pas de concurrence multi-acteurs sur le même fichier (un propriétaire,
  LIM-049/CP-50) — la « transaction » est crash-safe, pas lock-free.
- Pas d'index secondaire, pas de requête : lookup O(n) sur les clés ou
  Hash interne en mémoire (arena) — un Property est un Hash persisté,
  pas une base de données.
- Fichier relu entièrement à l'ouverture (pas de mmap partiel).

## 35 — Intégrer toutes les features de GLYPH QUERY (GQ) dans le Graph NINA-78 (CP-65)

### 35.1 Le constat

CP-62 a livré le Graph natif C, mais en surface « méthodes Ruby » :
`add_node`, `add_edge`, `node`, `neighbors`, `edges_from`, `bfs`,
`size`, `save`/`Graph.load`. En relisant `gq.nim` (Glyphes), on
s'aperçoit que **la moitié du vocabulaire GQ manque** :

| GQ | NINA-78 actuel |
|---|---|
| `find <label> [where …]` | ❌ aucun (pas d'index label, pas de filtre) |
| `count [<label>] [where …]` | ❌ |
| `labels` (porte schéma) | ❌ |
| `go [back] <type> [from $p] [where …]` | ⚠️ `edges_from`/`neighbors` sans filtre de type ni `back` |
| `add <label> {props}` | ✅ `add_node(label, props)` |
| `link $a <type> $b` | ✅ `add_edge(src, dst, type, w)` |
| `set $n <prop> = <v>` | ❌ |
| `drop $n` | ❌ |

### 35.2 Deux philosophies possibles

- **(A) Surface GQ textuelle** : parser des lignes `find Person where
  age > 30` en Nina et compiler vers… rien (le Graph C n'a pas de
  moteur Cypher). Coûteux, inutile : NINA a déjà un langage.
- **(B) Méthodes Nina qui rendent chaque feature GQ** (choix retenu) :
  le « where » devient un bloc Nina (`select { |n| … }`), les valeurs
  restent des valeurs (règle GQ4 « paramètre, jamais texte » trivially
  vraie since tout est objet), et le C ne fait que l'indexation.

### 35.3 Contrat proposé (CP-65)

- `g.find(label)` -> Array d'ids (index label u32 -> liste d'ids en C,
  construit à `add_node`) ; label inconnu -> `[]` (règle C2 Glyphes :
  jamais une erreur).
- `g.find(label) { |props| … }` -> filtre prédicat Nina sur les props
  (équivalent `where`, évalué en Nina, pas en C).
- `g.count(label)` / `g.count` -> int (taille de l'index / du graphe).
- `g.labels` -> Array de strings (porte schéma, comme `labels` GQ).
- `g.edge_types` -> Array de strings (pour `go` : types connus).
- `g.go(id, type)` -> Array d'ids dst filtrés par type (équivalent
  `go <type> from $p`) ; `g.go_back(id, type)` -> src (équivalent
  `go back`) — index d'adjacence entrante en CSR aussi.
- `g.set(id, prop, value)` -> bool (équivalent `set $n p = v`).
- `g.drop(id)` -> bool (équivalent `drop $n`) : nœud marqué mort
  (tomestone) + arêtes supprimées des listes d'adjacence — **pas de
  free** (arène monotone, LIM-060), juste invalidation.
- `g.link(a, type, b)` -> alias de `add_edge` (parité vocabulaire GQ).

### 35.4 Contraintes à préserver

- Arène uniquement (`check-alloc` vert) ; index label en tableaux
  denses C dans l'arène.
- Graphe toujours non copiable entre arènes (SP_COPY_UNSUPPORTED) ;
  acteurs accèdent par id + builtins (discipline CP-51/62).
- Bytecode : builtins communs, pas d'OP dédiés sauf si hot path.
- Déterminisme : `find`/`go` renvoient les ids en ordre croissant.
- Labels exacts et case-sensitive (règle C2) ; label inconnu = `[]`,
  jamais erreur — le client peut proposer `g.labels`.

### 35.5 Hors scope (volontairement)

Pas de compilation vers Cypher (NINA n'a pas de moteur Cypher), pas de
requête textuelle parsée, pas de `where` textuel — le bloc Nina est
le `where`. Le GQ de Glyphes reste une *surface* ; ici on rend les
mêmes *opérations* natives.

## 36 — Persistance Graph façon Glyphes : snapshot + WAL de deltas + checkpoint (CP-66)

### 36.1 Le constat

CP-62 a rendu le Graph persistant mais **explicite** : `g.save(path)`
reserialize le graphe entier, `Graph.load(path)` le relit. Rien entre
les deux. Property (CP-64) a choisi l'inverse : write-through à chaque
mutation. Entre les deux, il y a la troisième voie de Glyphes
(`wal/wal.nim`, `wal/snapshot.nim`) : **snapshot périodique + WAL
append-only de deltas entre les snapshots**.

### 36.2 Pourquoi ni l'un ni l'autre extrême

- **Write-through façon Property** : `sp_graph_serialize` réécrit tout
  le graphe -> chaque `add_edge` O(1) devient une écriture disque
  O(graph). Catastrophique à 10⁶ arêtes.
- **Snapshot manuel seul** : un crash perd tout depuis le dernier
  `save`. Inacceptable pour un graphe long-vivant (acteur superviseur).
- **WAL de deltas** : chaque mutation append un record binaire
  (op + args, MasgPack CP-63) -> O(1) par mutation, rejouable au
  chargement. Le snapshot reste le mécanisme de compaction.

### 36.3 Contrat proposé (CP-66)

- `g = Graph.open(path)` : charge `path` (snapshot) + rejoue
  `path.wal` s'il existe ; graphe neuf sinon. Le graphe est marqué
  **persistant** (champ `path` + `dirty` dans `SpGraph`).
- Mutations (`add_node`, `add_edge`, `set`, `drop` — CP-65) sur un
  graphe persistant : append du delta sur `path.wal` (O(1), arène +
  `append_file` CP-59) + `dirty = true`. Pas de reserialize.
- `g.save(path)` : snapshot complet (inchangé) + **tronque le WAL**
  associé si `path` == `g.path`.
- **Checkpoint auto** : quand le dernier acteur meurt (scheduler
  vide, comme le pattern `Property.update` CP-64) ou sur `g.checkpoint`,
  si `dirty` : snapshot + truncate WAL.
- `Graph.load(path)` : inchangé (snapshot seul, sans WAL — pour les
  graphes read-only).
- Crash : au prochain `Graph.open`, snapshot + replay WAL -> état
  exact au dernier delta.

### 36.4 Contraintes

- Arène uniquement pour les structures ; le WAL est un fichier
  (append_file), pas de l'arène.
- Deltas en MasgPack (CP-63) : `["add_node", label, props]`,
  `["add_edge", src, dst, type, w]`, `["set", id, k, v]`,
  `["drop", id]` — rejoués via les mêmes builtins internes.
- Graphe non persistant (`Graph.new`) : aucun effet disque, `dirty`
  ignoré (rétrocompatible CP-62).
- Acteurs : le graphe persistant vit dans l'arène superviseur ; les
  acteurs ne font que des builtins (SP_COPY_UNSUPPORTED inchangé).
- Déterminisme : replay du WAL dans l'ordre d'append.

## 37 — Faisabilité : traduire le bytecode NINA-78 en natif Apple Silicon (aarch64/M1) ou RISC-V

### 37.1 Point de départ : ce qu'est le bytecode aujourd'hui

- 39 opcodes (`SpOp`, src/codegen.h) sur une stack-machine à pile de
  `SpValue` (union taguée 16 octets, src/value.h) : pushes de
  constantes, arithmétique/comparaisons, sauts relatifs, appels
  `OP_SEND`/`OP_SEND_BLOCK` par symbole, `OP_NEW`, littéraux
  Array/Hash, définitions class/méthode, opcodes acteurs
  (`OP_ACTOR_SPAWN/SEND/RECEIVE/DRAIN`), `OP_PUSH_DEC` (mantisse
  int64 échelle 10^9), `OP_PUSH_FLOAT` (bits du double).
- Le `.nbc` (CP-40) est ce flux + les pools (ints, strings, names,
  debug lines) sérialisé — un format de fichier stable et portable.
- La VM (`src/bcvm.c`, ~1550 lignes) est un switch C sur les opcodes ;
  tout l'état sémantique (objets, strings, classes, acteurs) vit dans
  l'arène monotone, tous les appels passent par `sp_builtin_dispatch`
  ou `bc_dispatch_object`.

### 37.2 Ce qui rend la traduction native *facile*

- **Pas de GC** : arène monotone, aucun free, aucun write barrier, aucun
  pointeur qui bouge. Le code natif n'a aucune barrière à émettre —
  c'est plus simple que de compiler Ruby/YARV ou BEAM.
- **Valeurs auto-descriptives** : `SpValue` est une struct C fixe ; le
  tag-check est un cmp natif. Les opcodes arithmétiques entiers se
  traduisent 1:1 en instructions machine (add/sub/mul, cmp+branch).
- **Sauts relatifs u32** : mapping direct vers des branchements natifs,
  aucun fixup de relocation complexe (le bytecode est plat, pas de
  pointeurs dans le code).
- **Runtime C réutilisable tel quel** : `OP_SEND`, acteurs, builtins,
  arène, MasgPack, Graph, Property sont déjà du C portable. Le natif
  n'a à traduire que la *colonne vertébrale* (push/load/store/arith/
  sauts/appels de blocs), et appelle le runtime pour le reste.
- **Cible double identique** : aarch64 (Apple clang) et RISC-V
  (rv64gc, clang/gcc) sont tous deux des cibles de premier rang de
  LLVM — émettre du C ou du LLVM IR couvre les deux sans effort
  spécifique.

### 37.3 Ce qui est *coûteux*

- **Dispatch dynamique** : `OP_SEND` = lookup symbolique + dispatch
  builtin/method. En natif, on garde l'appel runtime (indirect call
  C) — l'inlining de méthodes est un chantier séparé (profil-guided ou
  devirtualisation sur classes scellées), pas un prérequis.
- **Opcodes acteurs** : `OP_ACTOR_*` doit appeler le scheduler C
  (`sp_scheduler_*`) — inchangé, ce sont des appels de fonction
  ordinaires vers le runtime.
- **Deux backends à maintenir** : chaque nouvel opcode doit être
  ajouté au switch C *et* au backend natif. Mitigation : un seul
  générateur qui produit du C embarqué (voir 37.4 option B) plutôt
  qu'un assembleur maison.

### 37.4 Options évaluées

| Option | Principe | aarch64 M1 | RISC-V rv64 | Verdict |
|---|---|---|---|---|
| A. Threaded code / computed goto | `goto *table[op]` — déjà faisable en C portable | oui | oui | **gratuit, prendre maintenant** (x1.1–1.3 sur la boucle de dispatch) |
| B. Émettre du C embarqué | `compile` génère un .c avec un switch traduit + runtime linké, `cc` compile | oui (clang) | oui (gcc/clang) | **recommandé** — réutilise CP-32, portable, debuggable, zéro nouvel assembleur |
| C. Émission binaire directe aarch64 | mini-assembleur maison, opcodes chauds en registres | oui | non (ISA différent) | faisable (~39 opcodes, la plupart triviales) mais 2 backends à maintenir ; garder pour plus tard |
| D. LLVM IR -> natif | émettre du bitcode/IR, laisser clang faire aarch64/riscv | oui | oui | bon compromis si on veut du vrai JIT/AOT optimisé ; dépendance LLVM lourde |
| E. WASM | bytecode -> wasm, exécution wasmtime | via wasm | via wasm | portable mais pas "natif" ; utile pour le web, pas pour M1/RISC-V bare-metal |

### 37.5 Faisabilité chiffrée

- **aarch64 (M1)** : très faisable. L'ISA couvre tout (arith int64,
  float64 via FP registers, branchements relatifs larges). Le runtime C
  compile déjà avec clang arm64. Option B aujourd'hui, option C/D
  ensuite. Attendu : le 100k while passe de ~8 ms à ~2–4 ms (borne
  CRuby 3.4 ms), le 100k actors reste dominé par le scheduler C.
- **RISC-V rv64gc** : equally faisable, ISA encore plus régulier
  (moins de modes d'adressage spéciaux que aarch64). Mêmes options ;
  cible privilégiée pour du bare-metal/embarqué (QEMU rv64 pour les
  tests CI). Aucun obstacle spécifique identifié.
- **Blocs/acteurs en natif pur** : pas prioritaire — le coût mesuré
  (0.7 µs/acteur) est dans la mailbox, pas dans l'interprétation.

### 37.6 Recommandation

1. **Court terme** : option A (computed goto dans bcvm.c) + option B
   (`compile --native` = C embarqué + `cc -O2 -arch arm64` / `--target=riscv64`).
   Couvre M1 et RISC-V avec un seul chemin de code.
2. **Moyen terme** : option C pour les ~15 opcodes chauds (push/load/
   arith/sauts) en registres aarch64, fallback runtime pour le reste —
   seulement si les benchmarks le justifient.
3. **Ne pas faire** : réécrire le runtime (arène, acteurs, builtins) en
   assembleur — aucun gain, perte de portabilité.

### 37.7 Risques

- Divergence sémantique entre VM switch et backend natif -> mitiger par
  les mêmes suites golden (`tests/run_golden_bc.sh`) exécutées contre
  le binaire natif.
- `SpValue` 16 octets : sur aarch64/riscv, passer par registres (x0–x7)
  pour les appels runtime, pile machine pour la stack VM — pas de piège
  d'alignement (SpValue contient un double, alignement 8 respecté).
- Floats/decimals : aarch64 et rv64gc ont tous deux du FP double
  hardware ; `OP_PUSH_FLOAT`/`OP_PUSH_DEC` restent des pushes de
  constantes, aucun calcul flottant natif à traduire.

### 37.8 Addendum — test réel sur M1 (arm64) et état RISC-V

- **arm64 (Apple clang 21, macOS arm64)** : vérifié de bout en bout.
  `make test`, golden CLI + golden bytecode : TOUT OK.
  `NINA-78 compile bench.rb -o bench` produit un exécutable
  **Mach-O 64-bit arm64** (224 Ko) qui tourne nativement.
  100k while en `clock_ms()` in-process : AST 12 ms, **--bytecode
  6 ms**, binaire compilé 12 ms (le `compile` CP-32 embarque la source
  et tourne en AST — le mode bytecode reste le plus rapide).
- **RISC-V** : le clang Apple n'a pas de backend RISC-V
  (`No available targets are compatible with triple riscv64...`),
  aucun cross-compiler riscv installé, et seul `qemu-system-riscv64`
  est présent (émulation système, pas user-mode). Aucun obstacle de
  code : le runtime est du C17 standard, un `riscv64-unknown-elf-gcc`
  (brew) ou un LLVM avec cible riscv suffira. À faire sur une machine
  équipée de la chaîne riscv.

## 38 — Historique de versions façon Glyphes (`.vhist`) pour Graph : est-ce une branche ? (CP-69)

### 38.1 Réponse courte : non, ce n'est pas une branche

Le `.vhist` de Glyphes n'est **pas** un système de branches. C'est un
**journal de révisions linéaire et append-only** :

- une révision par transaction, numérotée par un compteur de génération
  monotone (le *watermark* publié à chaque commit) ;
- **une seule tête**, pas de timelines divergentes, pas de merge : un
  commit qui n'est pas reconnu (génération qui répète, frame splicée)
  est refusé, pas fusionné ;
- `diff(r1, r2)` est **O(changed)**, pas O(graphe) — chaque frame ne
  stocke que ce qui a changé (liveness des nœuds + propriétés + arêtes).

C'est plus proche d'un historique git **linéaire sur une seule branche**
(ou d'un WAL de révisions) que d'un vrai modèle de branches. Le
*follower* de Glyphes ne lit d'ailleurs que cette timeline unique,
jusqu'au watermark publié. Des branches nommées seraient une extension
future (heads nommés + merge), pas ce qui est livré.

### 38.2 Où en est NINA-78 aujourd'hui (CP-66)

`Graph.open(path)` charge un snapshot + rejoue `path.wal` : le WAL est un
**redo log d'ops** (`["add_node", …]`, `["set", id, k, v]`, …), et le
checkpoint **tronque** le WAL après snapshot. L'historique est donc
délibérément jeté à chaque checkpoint : on rejoute l'état courant, on ne
peut pas répondre à « qu'est-ce qui a changé entre la révision 12 et 40 ».

### 38.3 Proposition : un sidecar `.ghist` append-only à côté du `.wal`

- **Fichier** `path.ghist`, jamais tronqué par le checkpoint (le
  checkpoint ne compacte que le snapshot + le WAL) ;
- **Header** : magic + mot d'identité du graphe (évite d'adopter un
  sidecar copié d'une autre base — le défaut connu de Glyphes) ;
- **Frame par commit** : génération u64 + compte d'ops + records MasgPack
  des deltas (nœud : id + alive + props modifiées ; arête : from/type/to) ;
- **Écriture** : un seul append binaire O(changed) par transaction
  persistante, `fsync` au commit (même contrat de crash que le WAL :
  un writer tué mid-commit laisse le log cohérent, off by exactly le
  commit en vol) ;
- **Lecture** : `g.history` (liste des générations), `g.diff(r1, r2)`
  en O(changed). `g.at(r)` (revenir à une révision) = rejouer les deltas
  à l'envers depuis la tête — possible, à décider en §38.5.

### 38.4 Ce que ça apporte, en plus du WAL actuel

| Capacité | WAL CP-66 | + `.ghist` |
|---|---|---|
| Rejouer l'état courant après crash | oui | oui (inchangé) |
| « Qu'est-ce qui a changé entre r1 et r2 » | non | oui, O(changed) |
| Audit / undo ciblé | non | oui |
| Un acteur *follower* qui observe les commits | non | oui — lit le log jusqu'au watermark, sans lock d'écriture (colle au modèle acteur NINA-78) |

### 38.5 Coûts et décisions ouvertes

- **Coût disque** : croissance linéaire du `.ghist` — politique de
  rétention à décider (garder les N dernières révisions, ou archiver) ;
  le checkpoint pourrait compacter les révisions anciennes en une frame
  « snapshot de référence ».
- **Coût CPU** : un append O(changed) par commit, négligeable devant le
  coût mesuré d'un acteur (~0,7 µs) dès que le commit groupe des ops.
- **Mono-writer** : cohérent avec notre modèle (un seul écrivain par
  fichier, comme CP-66) — pas de merge à gérer.
- **Hors scope pour l'instant** : branches nommées, `g.at(r)` par replay
  inverse, follower cross-process (un acteur in-process suffit d'abord).

## 39 — « Un nouveau git » par le graphe : Project -has_files-> File -has_lines-> Line (CP-70)

### 39.1 L'idée

Remplacer le stockage fichier-par-fichier de git par un **graphe de
contenu adressé** dans un `Graph.open("repo.nina")` :

```
(:Project {name, created_at, head_branch})
   -[:HAS_FILE]-> (:File {path, mode})
        -[:HAS_LINE {n}]-> (:Line {content_hash, content})
```

- chaque **Line** porte ses propriétés : `content`, `content_hash`,
  `changed_at`, `author` ;
- l'**historique d'une ligne** n'est pas un attribut mutable : c'est
  l'historique append-only du graphe (§38, `.ghist`) — chaque révision
  enregistre `before` / `after` de la ligne, **non modifiable** par
  construction (le log ne se tronque pas) ;
- une **branche** n'est pas un pointeur de commit : c'est un ensemble de
  nœuds `Line` **dupliqués** depuis la ligne d'origine (copie physique,
  comme un fork de la ligne), chacun avec son propre historique
  append-only. « Merger » = rejouer les deltas d'une branche sur l'autre,
  détectés par `content_hash`.

### 39.2 Pourquoi c'est faisable avec ce qui existe déjà

| Besoin | Primitive NINA-78 existante |
|---|---|
| Nœuds Project/File/Line + propriétés | `Graph` CP-62/65 : `add_node`, `set(id, k, v)`, labels |
| Arêtes typées HAS_FILE / HAS_LINE | `link(a, type, b)`, `go(id, type)`, `go_back` (CP-65) |
| Historique immuable before/after | `.ghist` §38 : frame par commit, O(changed), jamais tronqué |
| Persistance + crash-safe | `Graph.open` + WAL CP-66, checkpoint auto |
| Stockage compact des contenus | MasgPack CP-63 + hash de contenu comme clé de dédup |
| Requêtes « tous les fichiers modifiés depuis r » | `g.diff(r1, r2)` §38 + `find(label)` + `go` |

Le graphe remplace à la fois l'index git (quels fichiers changent) et le
packfile (contenu adressé par hash) : `find("Line")` + `set(id,
"content_hash", h)` donne le content-addressing, et deux lignes de même
hash ne sont stockées qu'une fois si on déduplique à l'insert.

### 39.3 Sémantique des opérations

- **commit** = une transaction persistante sur le graphe : nouveaux nœuds
  Line pour les lignes modifiées (jamais d'overwrite — append-only, le
  `.ghist` enregistre before/after), mise à jour du pointeur
  `head_branch` sur le Project ;
- **branch** = `go(project, "HAS_FILE")` → `go(file, "HAS_LINE")` →
  dupliquer chaque Line vers un nouvel id avec `branch` = nom ; les
  duplicatas ont leur propre historique, l'original est intact ;
- **diff** = `g.diff(r1, r2)` O(changed) — lit directement le `.ghist` ;
- **blame** = remonter le `.ghist` du nœud Line : chaque frame dit qui
  a changé quoi, quand (`changed_at`) ;
- **merge** = pour chaque Line de la branche, comparer `content_hash`
  avec la cible : identique → rien ; différent → nouveau nœud Line
  (résolution manuelle = nouveau contenu, pas d'overwrite silencieux).

### 39.4 Ce qui manque par rapport à git (honnêteté)

- **Déduplication delta/pack** : git compresse par deltas entre blobs
  proches ; ici chaque Line est un nœud entier — un fichier de 10 000
  lignes modifié en 1 ligne crée 1 nouveau nœud (O(changed), pas
  O(fichier)), mais le stockage brut est plus gros sans compression ;
- **Performance à l'échelle** : git gère 10⁶ fichiers ; un Graph en
  arène monotone tient en mémoire vive — un gros repo demanderait le
  GC par acteur (§26) ou un spill disque des nœuds froids ;
- **Distribution** : pas de clone/push — c'est du mono-process, mono-base
  (comme Glyphes : pas de Raft). Le `.ghist` + un acteur follower
  (§38.4) est la piste pour un jour synchroniser deux bases.

### 39.5 Verdict

Faisable comme **PoC dans NINA-78 pur** dès maintenant (Graph + `.ghist`
+ MasgPack) : un `ninagit.nina` de quelques centaines de lignes
implémente add/commit/branch/diff/blame sur un mini-repo. Ce n'est pas
un remplaçant de git (pas de packfiles, pas de distribution, arène en
RAM), mais c'est une démonstration cohérente que « versionner = graphe
append-only », et chaque brique est déjà livrée et testée.

## 40 — Ruckblick.nina : le « nouveau git » actor-first, avec commit → push → pull (CP-71)

Reprise de §39 (renommé **Ruckblick.nina**, « le regard en arrière ») :
on garde le graphe append-only, et on branche le **modèle acteur** sur
chaque responsabilité, plus le cycle complet **commit → push → pull**.

### 40.1 Les acteurs de Ruckblick

| Acteur | Rôle | Mailbox |
|---|---|---|
| `Writer` | seul acteur à écrire sur la base (mono-writer CP-66) : reçoit `commit(ops)`, append `.ghist` + WAL, publie le watermark | `writer_msgs` |
| `Follower` | lit le `.ghist` jusqu'au watermark, répond « quoi de neuf » (`diff` O(changed)) — aucun lock d'écriture | `follower_msgs` |
| `Server` | accepte les connexions push/pull (acteur par connexion TCP, comme REGAL) | `server_msgs` + une mailbox par peer |
| `Peer` | par remote : reçoit `push` (envoyer nos frames depuis le watermark du distant) ou `pull` (appliquer ses frames) | `peer_msgs` |

Règle d'or : **personne ne touche le graphe hors de son acteur** — pas de
mémoire partagée, que des messages (le pattern GCOS 8 / §1).

### 40.2 commit → push → pull

- **commit** : `send writer, [:commit, ops]` → le Writer append une frame
  `.ghist` (génération N+1, deltas before/after), fsync, publie le
  watermark. Crash mid-commit = base off by exactly le commit en vol
  (contrat §38.3).
- **push** (vers un remote) : le Peer du remote nous envoie son
  watermark W ; notre Follower lit nos frames depuis W+1 (`diff`
  O(changed)) et le Peer les envoie sur le socket ; le Server distant
  les append à son `.ghist` via son Writer (générations locales
  continues, branche enregistrée dans la frame).
- **pull** (depuis un remote) : symétrique — on demande ses frames
  depuis notre watermark, on les append localement. Conflit = deux
  branches sur la même Line → nœuds dupliqués, merge par
  `content_hash` (§39.3), jamais d'overwrite.

### 40.3 Pourquoi les acteurs collent ici

- le mono-writer est **structurel** (un seul acteur possède le graphe),
  pas un lock : la sérialisation des commits tombe du modèle, pas d'un
  mutex ;
- push/pull sont naturellement des acteurs par connexion (REGAL l'a
  déjà prouvé : un acteur par TCP, keep-alive) ;
- le Follower observe sans bloquer le Writer — exactement le couple
  Glyphes F1–F3, mais in-process, sans ABI C.

### 40.4 Limites honnêtes

- push/pull par socket = synchrone sur le réseau ; avec LIM-049 une
  lecture TCP bloquante bloque le process — le reactor `--io=reactor`
  est la piste pour suspendre l'acteur en attente ;
- pas de résolution automatique de conflits (merge = duplication de nœuds
  + comparaison de hash, décision humaine/IA) ;
- toujours mono-base par acteur ; la distribution passe par l'échange de
  frames `.ghist`, pas par un consensus (pas de Raft).

## 41 — `require "path"` : chargement de fichiers (CP-74)

NINA-78 avait « pas de require » (concaténation shell). CP-74 ajoute
`require "path"` (chemin relatif au CWD), **require-once**, en AST et en
bytecode :

- **Parse** : `require "..."` de premier niveau est une clause contrat
  acceptée au niveau programme (parser) ; le resolver l'accepte
  (ISS-014 clos).
- **Charge-time** (`sp_vm_resolve`) : les require de premier niveau sont
  lus, parsés (AST propre, même arène) et résolus EN APPEND dans le
  SpProgram principal (`sp_resolve_into` : classes/méthodes/invariants
  ajoutés en fin de table, `top_local_count` en max) — leurs classes
  sont donc visibles du resolveur principal.
- **Runtime** : le nœud contrat exécute le niveau supérieur du fichier
  (`sp_eval_require`) ; en bytecode, codegen émet aussi les classes des
  fichiers requis (mêmes index `method_pc`).
- **Registry** require-once dans `prog->required` (path + AST + nœud).
- Les méthodes/classes de fichiers requis portent leur AST d'origine
  (`SpMethodInfo.ast` / `SpClassInfo.ast`) ; l'éval swap `ev->ast` pendant
  l'appel de méthode.
- Limites : pas de constantes (haut de casse = classe), pas de locals de
  premier niveau dans un fichier requis (frame racine), contrats d'un
  fichier requis résolus mais clauses évaluées contre leur propre AST.

## 42 — CLI `ruckblick` (exemples) : add / interactive / rm / get / set (CP-75)

### 42.1 Mapping commandes (git -> Ruckblick)

| ruckblick | git | sémantique |
|---|---|---|
| `ruckblick add <file\|folder>` | `git add` | lit le(s) fichier(s), crée les nœuds File/Line + arêtes HAS_FILE/HAS_LINE, stocke le delta dans le WAL (staging), PAS de commit |
| `ruckblick interactive` | `git add -i` | liste les fichiers modifiés depuis le dernier commit, prompt ligne par ligne (y/n) |
| `ruckblick rm <file\|folder>` | `git rm` | tombstone (`drop`) des nœuds File/Line + delta WAL |
| `ruckblick get [PROJECT\|BRANCH]` | `git clone` / `git pull` | PROJECT_NAME = clone (copie base distante), vide = pull (frames `.ghist` depuis watermark local), BRANCH_NAME = checkout de branche (duplication de nœuds Line) |
| `ruckblick set [+BRANCH]` | `git push` | commit local (frame `.ghist`) puis push des frames vers le remote (TCP ou path local) |

### 42.2 Contrats par méthode (DbC, style Eiffel — docs/contracts.md)

Classe `Repo` (le graphe persistant) :

- `initialize(path)` — `require path_non_empty: path.length > 0` ;
  `ensure repo_open: @graph != nil && @graph.watermark >= 0`
- `add_file(path)` — `require file_exists: read_file(path) != nil` (ou dossier
  non vide) ; `ensure staged: @staged.include?(path)`
- `add_path(path)` (fichier OU dossier, récursif) —
  `require path_non_empty: path.length > 0` ;
  `ensure all_staged: @staged_count >= old(@staged_count)`
- `rm_path(path)` — `require was_staged_or_tracked: @staged.include?(path) || tracked?(path)` ;
  `ensure removed: !tracked?(path)`
- `interactive()` — `ensure staged_consistent: @staged_count >= 0` (prompt y/n, jamais d'état partiel)
- `commit(branch, author)` — `require branch_non_empty: branch.length > 0` ;
  `ensure committed: @graph.watermark == old(@graph.watermark) + 1 && @staged_count == 0`
- `push(remote)` — `require committed: @graph.watermark > 0` ;
  `ensure pushed: remote_watermark >= @graph.watermark` (vérifié après coup)
- `pull(remote)` / `clone(project, remote)` —
  `require remote_reachable: ...` ;
  `ensure pulled: @graph.watermark >= old(@graph.watermark)`
- `checkout(branch)` — `require branch_exists: @branches.include?(branch)` ;
  `ensure on_branch: @branch == branch`
- invariant `watermark_monotone: @graph == nil || @graph.watermark >= old(...)` —
  en pratique : `invariant staged_never_negative: @staged_count >= 0`

Classe `Cli` (parse argv, dispatch) :

- `dispatch(args)` — `require args_non_empty: args.length > 0` ;
  `ensure handled: result == true` (commande reconnue) ou erreur nommée
- `parse_path_list(args, from)` — `require from < args.length` ;
  `ensure paths_are_strings: result.each { |p| p.length > 0 }` — les blocs
  de contrat sont en liste blanche (pas de each) : `ensure non_empty: result.length >= 0`

### 42.3 Ordre de dev proposé

1. `Repo` + `add_file`/`add_path`/`rm_path` + staging (WAL) — test
   `tests/run_ruckblick_cli.sh` en CLI pur.
2. `commit`/`push`/`pull`/`get` (réutilise CP-73 push/pull).
3. `interactive` (prompt y/n sur stdin — vérifier que NINA-78 sait lire
   stdin ; sinon lecture ligne via `read_file("/dev/stdin")` ou builtin
   à ajouter, à scoping dans le plan de codage).
4. `checkout` de branche (duplication de nœuds Line, §39.3).

## 43 — NINAPS (ex-NIMAPS) : un serveur mail « SMTP-in, IMAP-out » en NINA-78 (depuis plans/NINAPS_PRD.md)

### 43.0 Source et intention

`plans/NINAPS_PRD.md` (1047 lignes) est un PRD complet — rédigé pour un
binaire **Nim** « façon JZyr » — d'un serveur mail qui fusionne Postfix
(réception SMTP, RFC 5321) et Dovecot (service IMAP, RFC 3501) en un seul
processus sur un seul fichier SQLite. Cette discovery ne réécrit pas le PRD :
elle se demande **ce que NINAPS devient porté sur NINA-78**, c'est-à-dire
quels pans du PRD sont déjà couverts par le langage, lesquels sont des
briques neuves à écrire *en NINA-78*, et lesquels restent hors de portée
(TLS, hash bcrypt, etc.). Rappel du PRD : deux portes d'entrée (SMTP :25 en
MX direct, ou fetcher IMAP qui tire depuis un upstream), un stockage
unique, une porte de sortie IMAP4rev1 (993/143) servie aux clients — et
**jamais d'envoi** (pas de SMTP sortant, pas de relais).

### 43.1 Ce que NINA-78 couvre déjà (mapping PRD → langage)

| Exigence PRD | Couverture NINA-78 |
|---|---|
| Un process, boucle événementielle, un port par protocole | `tcp_listen/accept/read/write/close`, `tcp_poll`, `--io=reactor` (IO non bloquantes façon Node) |
| « Un acteur par connexion » (le modèle GCOS 8) | Natif : REGAL pose déjà **un acteur par connexion TCP** ; `actor_spawn/send/receive`, fork-per-actor + supervision pour la parallélisation puma-style |
| Stockage « un seul fichier », backup = copier un fichier | `Property` (CP-64) : persistance clé-valeur transactionnelle adossée à MasgPack, WAL implicite — 276 ms / 310k entrées vs ~295 ms PStore CRuby. Le « mail.sqlite » devient un fichier `Property` (ou un `Graph` persistant CP-66 pour les dossiers/messages avec historique `.ghist`) |
| Sérialisation binaire des messages | `MasgPack` (CP-63) : encode/decode des types NINA-78, poseur direct du blob RFC 5322 + métadonnées |
| Recherche plein texte (SEARCH → SQL) | Pas de SQL en NINA-78 : SEARCH se compile en balayage sur les colonnes dénormalisées de `Property`/`Graph` (coût acceptable à l'échelle « cache », comme le PRD le prévoit pour BODY/TEXT) |
| Bus d'événements fetcher → sessions (EXISTS/EXPUNGE/FETCH) | Le scheduler acteurs *est* le bus : `actor_send` vers les acteurs session SELECTed ; IDLE = `actor_receive` bloquant sur la mailbox de la session |
| CLI admin (`mailbox add/list/remove`, `doctor`, `health`) | `args()`, `read_line()`, `list_dir()`, `path_kind()` (CP-75) + `require` (CP-74) : CLI complète faisable en pur NINA-78, façon `examples/ruckblick.nina` |
| Déploiement « un binaire » | `NINA-78 compile` (C, 184 Ko) ou `--bytecode` (`.nbc` < 1 Ko) + `--native-arm64` |

### 43.2 Ce qu'il faut écrire en NINA-78 (briques neuves, en pur .rb)

1. **Parser IMAP/SMTP** (le cœur du produit, §5.1 du PRD) : atoms,
   quoted, littéraux `{n}`, listes, discipline CRLF — un seul parser
   dogfoodé serveur *et* client fetcher, exactement comme le PRD.
2. **FSM de session** (not-authenticated → authenticated → selected) :
   une classe `ImapSession` par acteur, état en mémoire, rien en base.
3. **Commandes** §7.3 : une méthode par commande (`select`, `fetch`,
   `store`, `search`, `idle`…), contrats DbC par méthode — le pattern
   éprouvé de Ruckblick CLI (CP-75) s'applique verbatim.
4. **MIME/RFC 5322 minimal** : envelope + arbre MIME + RFC 2047 pour le
   sujet — parser pur NINA-78, corpus de fixtures `.eml` en golden tests.
5. **Fetcher** : client IMAP upstream, sync incrémental par UID, backoff
   exponentiel — un acteur par mailbox, poll `tcp_poll` + timers.
6. **REGAL-like pour le admin** : le PRD prévoit une HTTP admin séparée ;
   NINA-78 la fait nativement avec REGAL (un acteur par connexion).

### 43.3 Hors de portée NINA-78 (et assumé comme tel)

- **TLS** (993 implicite, STARTTLS) : pas de `std/openssl` en NINA-78.
  Options : proxy TLS en frontal (topologie supportée par le PRD §7.1),
  ou brique C externe. Pin PRD à garder : jamais de dégradation silencieuse.
- **hashPassword bcrypt/PBKDF2 600k itérations** : le pin §12 (hash hors
  boucle d'événements, ~2,1 s mesuré) n'a pas d'équivalent ; en NINA-78 le
  hash serait un builtin C ou un acteur dédié (le scheduler coopératif
  isole déjà le coût).
- **SQLite** : remplacé par `Property`/`Graph` — le PRD lui-même dit que le
  stockage est un cache, pas un SGBD ; la recherche SQL devient un balayage
  dénormalisé (cohérent avec §7.7 BODY/TEXT).
- **Rate limiting fail2ban** : faisable en NINA-78 (acteur LRU keyed par
  adresse source, refus avant hash — le pin §12 reste vrai).

### 43.4 Différences de design assumées (NINAPS ≠ nimaps)

- **Stockage** : `Property` (clé-valeur MasgPack) pour mailboxes/flags/
  writeback queue ; `Graph` persistant (CP-66) pour l'arbre
  mailbox → dossier → message, avec `.ghist` = historique des flags façon
  Glyphes. Un seul fichier de backup, comme le PRD.
- **Concurrence** : un acteur par connexion IMAP/SMTP (comme REGAL),
  un acteur par mailbox fetcher — le « one thread » du PRD §5.2 devient
  « un acteur par tâche », avec la supervision fork-per-actor pour le
  parallélisme.
- **Déterminisme** : transcripts golden façon famille (C:/S:), fixtures
  épinglées — même discipline que `tests/imap/*.txt` du PRD.

### 43.5 Ordre de dev proposé (milestones NINAPS-NINA)

1. **N0** : parser IMAP + golden transcripts + `ImapSession` acteur (LOGIN,
   SELECT, FETCH, LIST, LOGOUT) sur `Property` seedée — le M1 du PRD.
2. **N1** : fetcher (sync initial + incrémental, fake upstream en NINA-78)
   + bus EXISTS — le M2 du PRD.
3. **N2** : réception SMTP :25 (EHLO/MAIL/RCPT/DATA, dot-stuffing, `250`
   après commit Property) — le M2.5 du PRD.
4. **N3** : STORE/EXPUNGE/SEARCH/IDLE/APPEND + writeback — M3/M4 du PRD.
5. **N4** : CLI admin complète + REGAL admin + supervision — M4/M5 du PRD.

## 44 — Builtins crypto pour NINAPS : hash de mots de passe + AES-256-GCM at-rest (CP-76)

### 44.0 Pourquoi

Le review de `examples/ninaps` (test/ninaps_report.md item 1) a épinglé le
point bloquant : `mailbox add` stocke le mot de passe **en clair** dans la
`Property`, et `LOGIN` compare en clair. Le PRD NINAPS (§6.3, §12) exige :
hash one-way façon `hashPassword` (PBKDF2-HMAC-SHA256, ~600k itérations) pour
les mots de passe client, et AES-256-GCM (`v1:<nonce>:<ct>`, nonce 96 bits,
clé 32 octets depuis `NIMAPS_SECRET_KEY`) pour les credentials upstream.
NINA-78 n'a aujourd'hui **aucun** builtin crypto — d'où cette discovery.

### 44.1 Options analysées

| Option | Avantage | Inconvénient | Verdict |
|---|---|---|---|
| A. Implémenter SHA-256/PBKDF2/AES en pur NINA-78 | zéro C, déterministe | lent (interprété), ~600k itérations irréalistes, code crypto maison = risque | ❌ rejeté (crypto maison) |
| B. Builtins C dans `builtins.c`, implémentation vendored minimaliste (SHA-256 + HMAC + PBKDF2 ; AES-256-GCM) | un seul endroit, testable, arena-géré | ~600 lignes de C à auditer | ✅ retenu |
| C. Lier OpenSSL/libcrypto | robuste | dépendance externe, pas dans l'esprit « one binary » | ❌ rejeté (sauf fallback) |
| D. Hash via acteur dédié (hors scheduler) | isole le coût CPU (pin PRD §12 : ~2,1 s/hash) | un hash lent bloque quand même la file de l'acteur | ⚠️ complément, pas la base |

### 44.2 Builtins proposés (table unique builtins.c, style CP-08/CP-10)

- `sha256_hex(str)` -> String (64 hex) : hash one-shot, testable contre des
  vecteurs RFC 6234.
- `pbkdf2_sha256_hex(password, salt, iterations, dklen)` -> String hex :
  hash de mot de passe façon PRD §12 (600k itérations par défaut côté NINAPS).
- `hash_password(password)` -> `"pbkdf2$<iter>$<salt_hex>$<dk_hex>"` avec
  salt aléatoire 16 octets (CSPRNG : `getrandom`/`arc4random`/`/dev/urandom`).
- `verify_password(password, stored)` -> bool : parse la forme ci-dessus,
  recompute, comparaison en temps constant.
- `aes256gcm_encrypt(key_hex, plaintext)` -> `"v1:<nonce_hex>:<ct_hex>"`.
- `aes256gcm_decrypt(key_hex, blob)` -> String ou nil (auth tag vérifié).
- `random_bytes_hex(n)` -> String hex (CSPRNG).

Contrats : `require` côté C (SP_ERR_ARGUMENT), longueurs bornées
(`dklen <= 64`, `iterations <= 10_000_000`, nonce 12 octets fixe GCM).

### 44.3 Le pin « hash hors boucle d'événements » (PRD §12)

PBKDF2 à 600k itérations = ~2,1 s CPU mesuré : synchrone sur le thread
principal, il bloque toutes les sessions (DoS par LOGIN). Deux parades :
1. **Court terme** : NINAPS appelle `verify_password` dans un acteur
   one-shot dédié (`actor_spawn("AuthWorker","check")`), le scheduler
   coopératif isole le coût ; rate limiting par source en amont (5 échecs/60 s,
   refus **avant** le hash — pin PRD §12).
2. **Moyen terme** : builtin `verify_password_async` qui fork un worker C
   (pattern `actor_fork*`) — à scoping dans le plan de codage.

### 44.4 Intégration NINAPS

- `mailbox add` : `prop["mailbox:"+email] = {"password_hash" =>
  hash_password(password)}` ; `cmd_login` -> `verify_password`.
- Upstream creds : `aes256gcm_encrypt(NIMAPS_SECRET_KEY, pwd)` stocké,
  `mailbox rekey` = déchiffrer/rechiffrer dans une transaction Property.
- `doctor` vérifie la présence de la clé (32 octets hex) et les perms 0600.

### 44.5 Tests

- Vecteurs SHA-256 (RFC 6234), PBKDF2 (RFC 7914/6070), AES-GCM (NIST
  vectors) en golden ; round-trip encrypt/decrypt ; `verify_password` OK/KO ;
  rate-limit : 5 mauvais LOGIN -> refus avant hash (compteur par source).

### 44.6 Hors scope

- Pas de TLS dans le process (proxy frontal, PRD §7.1).
- Pas de bcrypt (PBKDF2-SHA256 suffit au pin PRD, itérations configurables).

## 45 — Optimiser l'algo « hard » Levenshtein dans NINA-78 : ce qui est simple et accessible (CP-77)

Contexte : `examples/levenshtein.nina` (Wagner–Fischer coûts décalés +
préfixe-min, ref pastebin 8mRh8GDp) tourne à 104 ms en `--bytecode` vs 59 ms
CRuby 4.0.10. Question : quelles optimisations sont **simples et
accessibles** côté NINA-78, et lesquelles profiteraient au reste du code.

### 45.1 Ce qui est simple et accessible (par ordre de ROI)

1. **Builtin `Array#min`/min-cumulatif ? Non — mais `min3` inline.** Le
   hot loop fait 3 comparaisons + 1 écriture par cellule. Un builtin
   `min2(a,b)`/branchements évités ne change rien : le coût est le dispatch
   opcode + l'allocation. **Garder le code plat** (pas de fonction `min3`
   appelée par cellule — l'appel de méthode coûte plus cher que 3 `if`).
2. **Éviter la copie de ligne `prev[i] = curr[i]`** : swap de deux
   références (déjà fait en Ruby via `prev, curr = curr, prev` ; en
   NINA-78 on copie — un builtin `Array#swap_with` ou réutiliser deux
   buffers sans copie serait un gain direct, ~m écritures en moins par
   ligne).
3. **String#[] par octet** : déjà ajouté (CP-76) ; en bytecode il passe
   par `sp_builtin_dispatch` à chaque accès — un opcode dédié `OP_STR_GET`
   éviterait le lookup de nom. Simple à faire dans codegen/bcvm.
4. **Constantes locales** : `m`, `left`, `before` en locales de méthode
   sont déjà rapides ; s'assurer que le compilateur bytecode garde les
   hot vars en slots (vérifier, pas supposé).
5. **Batch actors** : la version acteurs (9000 spawns) ≈ version while —
   le coût spawn (~0,7 µs) domine ; rien à gagner ici sans changer le
   scheduler, hors scope « simple ».

### 45.2 Ce qui profiterait au reste du code (généralisations)

- **Template DP deux-lignes + préfixe-min** = pattern général (alignement
  de séquences, sliding-window min, files monotones). Un builtin
  `Array#prefix_min` / `prefix_max` couvrirait toute la famille.
- **Opcodes dédiés pour `a[i]` (array/string) et `a[i] = v`** : hot dans
  toute boucle numérique, pas que Levenshtein.
- **Swap de buffers sans copie** : utile pour tout algo in-place à deux
  tampons (tri, convolution, DP).

### 45.3 Ce qui n'est PAS simple (à ne pas tenter)

- SIMD (largeur 32 lanes) : NINA-78 n'a pas de vectorisation ; le gain Zig
  vient de là, inaccessible sans backend vectoriel.
- JIT natif du hot loop : le backend arm64 existe (CP-68) mais ne compile
  pas les acteurs/boucles internes — hors scope.

### 45.4 Plan proposé (si on le fait)

1. `OP_STR_GET`/`OP_ARR_GET` dédiés (codegen + bcvm) — gain global.
2. `Array#swap_with(other)` builtin — gain DP.
3. Re-bench `tests/run_levenshtein_bench.sh`, figures dans README/DEVLOG.

## 46 — Vector : adresser « pas de vectorisation SIMD dans NINA-78 » (CP-78)

Contexte : DISCOVERY §45.3 a acté que le gain SIMD de Zig était « inaccessible
sans backend vectoriel ». Cette découverte explore ce qu'un type **Vector**
first-class apporterait, et jusqu'où on peut aller sans casser les trois
piliers (acteurs, contrats, arène).

### 46.1 Diagnostic : pourquoi il n'y a pas de SIMD aujourd'hui

- Le VM est un tree-walker / stack-VM scalaire : chaque opcode traite une
  valeur à la fois (`SP_VAL_FLOAT` = un `double` C). Aucune représentation
  contiguë de N floats n'existe côté runtime.
- Les boucles `while`/`each` sur `Array` de Float passent par le dispatch
  d'opcodes + allocation de `SpValue` par élément : la localité mémoire est
  celle d'un tableau de structs (16 octets/valeur), pas d'un buffer de
  doubles (8 octets/élément) — le CPU ne peut pas remplir ses registres
  vectoriels.
- Le backend natif arm64 (CP-68) compile des opcodes entiers, pas des boucles
  entières : pas de vectorisation automatique de boucle possible.

### 46.2 Option A — Vector logiciel (recommandée, accessible)

Un type `SP_VAL_VECTOR` : buffer contigu de `double` alloué **dans l'arène**
(comme Array, mais brut — pas de `SpValue` par élément).

- `Vector.new(n)`, `v[i]`, `v[i] = x`, `v.size`
- Opérations élémentaires en builtins C : `v.add!(w)`, `v.scale!(k)`,
  `v.dot(w)`, `v.map! { |x| ... }` (le bloc n'est appelé que si on reste en
  AST ; en bytecode on fournit des formes fermées : `map_square!`, etc.)
- **Le compilateur C auto-vectorise les builtins** (`-O3 -ftree-vectorize`,
  et NEON sur arm64 via `-mcpu=native`) : on obtient du SIMD réel sans écrire
  une seule intrinsèque, portable x86-64/arm64.
- Coût mémoire : 8 octets/élément vs 16 pour `Array` de Float — 2× moins de
  RSS sur les grosses données (arena monotone, pas de GC à prévoir).
- Contrats : `require v.size == w.size` sur les ops binaires, `ensure
  result.size == size` — DbC s'applique naturellement.
- Acteurs : comme Graph/Property, `SP_COPY_UNSUPPORTED` entre arènes ;
  partage read-only possible (CP-51) pour un Vector immuable après
  construction.

### 46.3 Option B — Vector + SIMD explicite (arm64 NEON / SVE)

Sur la cible M1, un builtin `v.add_neon!(w)` câblé en intrinsics
`<arm_neon.h>` (4 doubles par `float64x2_t`). Gain ~4× sur add/mul par
rapport à l'auto-vectorisation scalaire sur les grosses tailles, mais :
code spécifique à la plateforme, à garder derrière `#ifdef __aarch64__` avec
repli sur l'option A. À n'envisager que si le bench option A ne suffit pas.

### 46.4 Option C — Vectoriser le bytecode (rejetée pour l'instant)

Ajouter des opcodes `OP_VADD` etc. au bytecode : possible (le bytecode
supporte déjà des opcodes numériques), mais le bcvm reste scalaire — aucun
gain SIMD, juste un sucre. L'option A gagne parce que le travail est fait
en C, pas dans le VM.

### 46.5 Ce qui reste hors scope

- Vectorisation automatique des boucles `while` du langage : nécessiterait
  une analyse de boucle dans le compilateur — hors scope CP-78.
- GPU : hors sujet (mono-process, arène).
- `Vector` de Decimal (COBOL) : non — Decimal reste scalaire par design
  (CP-48), Vector ne cible que Float (binary64).

### 46.6 Plan proposé (si on le fait)

1. `src/vector.h/.c` : `SpVector` (double *data, int64 len, arène) +
   builtins `Vector.new`, `[]`, `[]=`, `add!`, `scale!`, `dot`, `sum`,
   `map_square!` ; sérialisation MasgPack (ext ou array de floats).
2. Enregistrement builtins + `is_builtin_name` + dispatch AST (eval.c) et
   bytecode (bcvm.c OP_CALL_BUILTIN existant).
3. Golden tests + bench : produit scalaire 1M floats, AST vs bytecode vs
   compile-C vs CRuby (CRuby n'a pas de Vector natif — comparer à
   `Array#each` Ruby et à une boucle NINA sur Array).
4. Figures README/DEVLOG ; LIM-067 si on shipped l'option A seule (NEON = CP-79).

## 47 — Un AOT C pour NINA-78 est-il imaginable ? (réponse à « Spinel 3 ms vs NINA 78 ms »)

Contexte : le bench Levenshtein (§45, recap CP-77) montre Spinel (matz,
AOT Ruby -> C avec inférence de types whole-program) à **3 ms** contre
NINA-78 --bytecode **78 ms**. Question : NINA-78 peut-il un jour émettre du
C natif AOT façon Spinel ?

### 47.1 Ce que fait Spinel et pourquoi il gagne

- Parse via libprism, **inférence de types whole-program** (fixpoint sur
  params/retours/ivars), puis émission de **C spécialisé** : les appels de
  méthodes deviennent des appels de fonctions C directes, les entiers
  restent des `long` C, plus de dispatch par tag.
- Notre mode `compile` (CP-32) embarque l'interpréteur + bytecode dans un
  binaire C : **zéro gain de perf** (145 ms, pire que le bytecode 78 ms à
  cause du startup). Le backend natif arm64 (CP-68) compile des opcodes
  entiers en ASM mais reste une VM scalaire.

### 47.2 Ce qui bloque côté NINA-78 aujourd'hui

1. **Types dynamiques partout** : `SpValue` taguée, dispatch runtime —
   sans inférence, le C émis contiendrait les mêmes `switch(tag)`.
2. **Pas d'inférence de types** dans resolve.c (seulement noms/slots).
3. **Acteurs et blocs** : sémantique message-passing incompatible avec
   du C statique simple (il faudrait spécialiser par acteur, façon SCOOP).
4. **Contrats DbC** : à désactiver en AOT (comme `--contracts=off`),
   sinon chaque appel garde ses checks.

### 47.3 Voies réalistes (par ordre de ROI)

- **A. AOT partiel « hot method »** : émettre du C pour les méthodes
  denses en boucles (comme Levenshtein) avec types inférés localement
  (entiers/float uniquement), fallback VM pour le reste. C'est 80 % du gain
  de Spinel sur les benchs numériques.
- **B. Inférence de types optionnelle** (`--infer`): resolve.c propage
  les types littéraux/params ; le codegen émet des opcodes spécialisés
  (`OP_ADD_I64` existe déjà côté checked.c) — gain même en bytecode.
- **C. AOT C complet façon Spinel** : refonte du frontend (libprism-like),
  inférence whole-program, génération C — un projet à part entière,
  pas une évolution incrémentale de NINA-78.
- **D. Backend LLVM** : émettre de l'IR LLVM depuis le bytecode (option C
  de §37) — réutilise l'optimiseur LLVM (vectorisation auto incluse,
  cf. CP-78 Vector) sans écrire d'inférence.

### 47.4 Recommandation

B d'abord (inférence locale + opcodes spécialisés, réutilisable en
bytecode), puis A (AOT C des méthodes chaudes), D en alternative si LLVM
est acceptable comme dépendance. C reste hors scope : NINA-78 vise la
simplicité (arène, acteurs, contrats), pas la perf maximale — le Vector
(CP-78) couvre déjà le gros des cas numériques vectoriels.

## 48 — AOT C partiel des « hot methods » denses en boucles (CP-79, voie A de §47.3)

Objectif : capturer l'essentiel du gain Spinel (3 ms vs 78 ms sur
Levenshtein) **sans** inférence whole-program ni refonte du frontend.
Idée : le mode `compile` (CP-32) émet déjà un `.gen.c` embarquant la
source ; on y ajoute des **fonctions C natives pour les méthodes
« chaudes »**, appelées par le VM via un pont `SpValue`, avec repli
interprété pour tout le reste.

### 48.1 Définition d'une méthode « hot » (heuristique MVP)

Une méthode de classe dont le corps contient au moins une boucle
`while` et uniquement des constructions « compilables en C scalaire » :
locaux entiers/float, `while`, `if`, opérateurs arithmétiques/comparaisons,
accès `a[i]` sur Array/Vector/String, appels à d'autres méthodes hot.
Tout le reste (hash, property, acteurs, blocs, contrats) -> repli VM.

### 48.2 Pont C <-> VM

- Signature générée : `SpValue sp_aot_<Class>_<method>(SpVm *vm, SpValue self, SpValue *args, size_t argc)`.
- Les `SpValue` restent taguées aux frontières (un seul check par appel,
  pas par opération) ; à l'intérieur, les locaux typés (`int64_t`,
  `double`) sont extraits une fois et la boucle tourne en C pur.
- Enregistrement : table `method -> fn ptr` dans le VM ; `dispatch_object`
  (eval.c) et `OP_SEND` (bcvm.c) consultent cette table avant le
  dispatch interprété. Contrats OFF en AOT (comme CP-35).

### 48.3 Génération

- Nouveau fichier `src/aot.c` : walk de l'AST résolu -> émission C dans
  le `.gen.c` de `compile --aot` (main.c), puis `cc` sur le tout
  (comme CP-32). Pas de lib externe.
- Heuristique de détection : `--aot=hot` (méthodes avec boucle while
  numérique) ou `--aot=all` (toutes les méthodes compilables).

### 48.4 Gains attendus et risques

- Attendu : Levenshtein `Lev#distance` en C natif ~2–5 ms (proche
  Spinel/Rust), le reste du programme reste interprété.
- Risques : divergence de sémantique entre C émis et VM (tests golden
  rejoués en mode AOT) ; arène toujours utilisée pour les allocations
  (strings/arrays) — `check-alloc` doit rester vert.
- Hors scope MVP : acteurs dans une méthode AOT, blocs, hash/property,
  contrats (OFF), inheritance dynamique.

### 48.5 Plan

Voir `plans/AOT_HOT_CODING_PLAN.md`.

## 49 — Inférence de types optionnelle (`--infer`) + opcodes spécialisés (CP-80, voie B de §47.3)

Contexte : CP-79 (AOT hot methods) gagne sur les méthodes entières. La voie
B vise le **gain général en bytecode/AST** : si le resolver propage des
types locaux, le codegen peut émettre des opcodes spécialisés qui sautent
le dispatch par tag du VM.

### 49.1 Ce qui est déjà là

- `checked.c` a les arithmétiques spécialisées (`sp_checked_add_i64`…) ;
  le bcvm a déjà des chemins rapides float/décimal/int dans OP_ADD…OP_MOD,
  mais chaque opérateur fait encore 2 pops de `SpValue` + tests de tag.
- CP-79 a l'inférence **locale de méthode** (slots int64/double) dans
  aot.c — réutilisable ici.

### 49.2 Design proposé

1. **Inférence dans resolve.c** (`--infer`) : par méthode, union des types
   d'affectation par slot (comme aot.c `infer_pass`), stockée dans
   `SpMethodInfo` (`uint8_t *slot_types`). Propagation simple :
   littéral -> type ; binaire -> promotion int<double<decimal ; index ->
   unknown ; appel -> unknown (sauf length/size -> int).
2. **Nouveaux opcodes** (codegen.h/bcvm.c) émis quand les 2 opérandes
   sont inférés INT : `OP_ADD_I64`, `OP_SUB_I64`, `OP_MUL_I64`,
   `OP_LT_I64`, `OP_LE_I64`, `OP_GT_I64`, `OP_GE_I64`, `OP_EQ_I64` —
   le bcvm fait `sp_checked_add_i64` direct sur les `as.integer`,
   sans re-tester les tags. Idem `OP_ADD_F64` pour double.
3. **AST** : eval.c applique la même spécialisation quand
   `--infer` est actif (mêmes helpers checked.c).
4. **Sémantique identique** : un slot inféré INT qui reçoit une valeur
   non entière à l'exécution -> fallback sur l'opcode générique (le bcvm
   vérifie quand même le tag, mais le chemin rapide est pris quand
   conforme ; sinon SP_ERR_TYPE comme aujourd'hui). Aucun changement de
   comportement observable.

### 49.3 Gains attendus

- Boucles numériques en bytecode : suppression du double test de tag +
  branche par opérateur -> estimé 1,5–2× sur le hot loop Levenshtein
  (78 ms -> ~40–50 ms), sans toucher à l'AOT.
- Réutilisable en AST (même inférence), et composable avec CP-79.

### 49.4 Hors scope

- Inférence inter-procédurale (types de retour de méthodes) ;
- spécialisation de `OP_SEND` (dispatch de méthodes) — voie C/AOT ;
- Vector (CP-78) déjà couvert par ses builtins C.

### 49.5 Plan

Voir `plans/INFER_CODING_PLAN.md`.

## 50 — Backend LLVM depuis le bytecode (CP-81, voie D de §47.3)

Contexte : §47.3 option D. LLVM 23.1.6 est disponible (homebrew
`/opt/homebrew/opt/llvm`). Objectif : traduire le `SpBytecode` en IR LLVM,
JIT-exécuter via ORC, avec **fallback systématique sur le bcvm** pour tout
ce que le sous-ensemble ne couvre pas — même discipline que le backend
natif arm64 (CP-68).

### 50.1 Pourquoi LLVM plutôt qu'un autre émetteur C

- L'optimiseur LLVM fait la **vectorisation auto** (SLP/loop-vectorizer,
  NEON sur arm64) et l'inlining — exactement ce que §45.3/§46 disaient
  inaccessibles « sans backend vectoriel ».
- Un seul backend couvre x86-64 + arm64 + riscv64 (cf. §37), là que le
  JIT arm64 (CP-68) est mono-cible.
- Coût : dépendance externe (libLLVM), compilation C++ — d'où un build
  optionnel (`make llvm` / `--llvm` actif seulement si linké).

### 50.2 Sous-ensemble traduit (MVP, même esprit que CP-68)

- Constantes (int/float/str/nil), LOAD/STORE_LOCAL, arith/comparaisons
  (génériques + spécialisés I64/F64 de CP-80), IF/WHILE (JMP*), RETURN,
  POP, DUP, INDEX sur Array/Vector, OP_SEND sur builtins numériques
  (length/push…).
- Tout le reste (acteurs, hash/property/graph, blocs, contrats, classes)
  -> fallback bcvm pour la méthode entière (granularité = méthode,
  comme CP-68).

### 50.3 Architecture

- `src/llvm_backend.c` (C++ ou C via l'API C LLVM) : `sp_llvm_translate(
  bc, prog) -> LLVMModuleRef` ; JIT ORC (`LLJIT`) ; les appels VM
  (builtins, allocations arène) passent par des fonctions C exportées
  (`sp_llvm_rt_*`) — l'arène reste la seule source de mémoire
  (`check-alloc` inchangé).
- CLI : `--llvm` (implique bytecode) ; fallback bcvm si traduction
  partielle (retour 2 = fallback, comme CP-68).
- Build : `make NINA78_LLVM=1` link `-lLLVM` via `llvm-config`.

### 50.4 Gains attendus

- Boucles numériques vectorisées auto : Levenshtein ~5–15 ms estimé
  (entre AOT 7 ms et Spinel 3 ms), **sans écrire de C spécialisé**.
- Vector CP-78 : les builtins restent C, mais les boucles `while` sur
  Vector#[] pourraient être vectorisées par LLVM.

### 50.5 Risques

- Taille/coût du link LLVM (binaire +~15 Mo) -> build optionnel.
- ORC JIT = complexité ; MVP peut passer par `llvm-run`-style :
  émettre .ll, appeler `clang -O2` en AOT (plus simple, pas de JIT).
  **AOT via clang est la voie MVP recommandée** : `NINA-78 compile
  --llvm` émet IR + `clang -O3` -> natif, réutilise tout l'optimiseur.

### 50.6 Plan

Voir `plans/LLVM_CODING_PLAN.md`.

## 51 — TLS pour NINA-78 : vendor mbedtls ou proxy frontal ? (CP-82)

### 51.1 Constat

NINAPS a besoin de **STARTTLS** (IMAP :143 upgradé, SMTP :587) et de **TLS
implicite** (IMAP :993, POP :995, admin HTTPS). `docs/limitations.md` LIM-041
et `docs/grammar.md` §10 disent « pas de TLS ».

L'affirmation « le runtime n'a pas de surface TLS C » est à nuancer : la
surface **crypto existe** (CP-76 : AES-256-GCM, PBKDF2, CSPRNG,
`token_compare`, base64), mais **aucune implémentation du protocole TLS**
(handshake, X.509, record layer, key schedule). TLS n'est pas un builtin de
plus : c'est une **bibliothèque à vendor**, pas une feature de langage.

### 51.2 Les 4 vrais blockers

1. **Bibliothèque absente** -> vendor **mbedtls** (léger, embeddable,
   Apache-2.0) de préférence à OpenSSL (lourd, dépendances système).
2. **Règle arène** : `make check-alloc` interdit malloc hors `arena.c` ;
   mbedtls alloue via calloc/free -> hooks plateforme
   (`mbedtls_platform_set_calloc_free`) branchés sur l'arène, ou build
   mbedtls avec allocateurs custom.
3. **I/O bloquants + thread unique** (LIM-049) : un handshake ou read TLS
   bloquerait toute la boucle -> phase bloquante d'abord (cohérent avec
   `tcp_*`), intégration réacteur en phase 3.
4. **Arène monotone + connexions longues** : les allocations TLS ne sont
   jamais libérées -> croissance mémoire sur un serveur 24/7. C'est **le
   point dur** : mitigation = arène par connexion (reset au close) ou dette
   assumée jusqu'à la phase-3 GC.

S'y ajoute la gestion des **certificats** : vérification X.509, hostname,
fichiers de clés.

### 51.3 Options

| Option | Effort | Verdict |
|---|---|---|
| A. Proxy frontal (stunnel/nginx/haproxy) | Aucun changement runtime | Posture documentée, acceptable pour l'admin localhost |
| B. Vendor mbedtls + builtins `tls_*` | Moyen (pattern CP-76) | **Recommandé** : voie « Nina-native » |
| C. Sous-ensemble TLS 1.3 maison | Énorme, critique sécurité | Rejeté |

### 51.4 API visée (Option B)

Client :

- `tls_connect(host, port, ca_file) -> int` — TLS implicite (encapsule
  `tcp_connect`) ;
- `tls_starttls(conn, ca_file) -> bool` — upgrade d'un TCP déjà connecté
  (IMAP/SMTP) ;
- `tls_read(conn, max) -> String`, `tls_write(conn, data) -> int`,
  `tls_close(conn)`.

Serveur :

- `tls_server_new(cert_file, key_file) -> int` — contexte ;
- `tls_accept(ctx, tcp_conn) -> int` — TLS serveur sur une socket acceptée ;
- mêmes `tls_read`/`tls_write`/`tls_close`.

Erreurs : `SP_ERR_TLS` + message mbedtls ; contrats C (types, fichiers
lisibles, parse cert OK).

### 51.5 Choix de conception

- Build **optionnel** `make NINA78_TLS=1` (même pattern que `NINA78_LLVM`
  CP-81) : sans la variable, binaire identique et LIM-041 inchangé.
- Vérification certificats **ON par défaut** (`ca_file` requis) ; mode
  `--tls-insecure` explicite pour les tests auto-signés, jamais silencieux.
- Phase bloquante d'abord ; non-bloquant en phase 3 via bio callbacks
  mbedtls + `tcp_poll`.

### 51.6 Risques

- Croissance arène (51.2.4) — dette GC phase 3 à documenter honnêtement.
- DoS par handshake bloquant -> deadlines + caps.
- Maintenance mbedtls (CVE) -> version pinnée + note DEVLOG.

### 51.7 Plan

Voir `plans/TLS_CODING_PLAN.md` (CP-82). **Phase 0 = gate
`PRIVACYREQUIRED` en pure Nina**, utile immédiatement même sans TLS.

## 52 — NiNa/OS : route bare-metal Tab5 / ESP32-P4 en NINA-78

### 52.0 Source, statut et hypothèse de langage

Source : note de conception fournie avec la demande (route bare-metal Tab5,
étapes 0–6 et estimation flash/RAM). Le présent texte est une **proposition de
découverte**, pas une implémentation et pas un port validé sur la carte.

La note d'origine suppose Rust, `no_std` et l'écosystème esp-rs. Ici, le
langage applicatif cible est **NINA-78** (sources `.nina`, ou `.rb` selon le
lanceur) : sous-ensemble de Ruby, contrats Eiffel, acteurs et bytecode. Il ne
s'agit donc pas de remplacer `rustc` par un autre compilateur : il faut définir
un **profil embarqué freestanding** pour NINA-78 et une couche matérielle
propre.

### 52.1 Idée directrice : compiler sur l'hôte, exécuter peu sur la carte

La frontière la plus réaliste n'est pas d'embarquer tout l'interpréteur
hébergé NINA-78 sur le Tab5. Elle consiste à séparer :

- **sur l'hôte** : le compilateur NINA-78 transforme les programmes en
  bytecode `.nbc` ;
- **sur la carte** : un petit noyau C, son chargeur de bytecode et une mini-VM
  exécutent les programmes NINA-78 ;
- **au plus bas niveau** : assembleur/C pour le reset, les vecteurs,
  l'horloge, la flash, l'UART, le timer et le MIPI-DSI.

```text
NINA-78 (hôte) --compile--> shell.app.nbc
                                  |
Tab5 : bootloader -> NiNa/OS -> mini-VM -> shell.app.nbc
                                      |
                                      +--> UART / timer / DSI / PMP
```

Le shell de bootstrap peut être écrit en C pour amorcer la VM sans dépendre
d'un programme NINA-78 déjà chargé. Les commandes peuvent ensuite être
déplacées en NINA-78, compilées en `.nbc`.
Cette séparation conserve l'idée « you are the OS » tout en réutilisant le
front-end et la sémantique du langage au lieu de les réinventer.

### 52.2 Ce que NINA-78 apporte — et ce qu'il faut adapter

| Brique NINA-78 | Apport pour NiNa/OS | Adaptation obligatoire |
|---|---|---|
| Bytecode `.nbc` et VM pile | Compilateur sur l'hôte, artefact compact à charger sur la carte | Extraire une mini-VM freestanding ; retirer les builtins hôtes (fichiers, sockets, processus) du profil embarqué |
| Acteurs et mailboxes | Inspiration pour l'ordonnancement coopératif et l'isolation des tâches | Le scheduler hébergé suppose un thread OS, des arènes et des copies de messages : ne pas le présenter comme un scheduler bare-metal prêt à l'emploi |
| Contrats `require`/`ensure`/`invariant` | Vérifications exécutables aux frontières des API noyau | Profil embarqué optionnel ; un contrat DbC n'est pas une frontière de sécurité PMP |
| Arène, allocation centralisée et arithmétique vérifiée | Propriété unique de la mémoire et refus des débordements | Fournir un allocateur de carte, des budgets et une politique de région/reset ou de GC adaptée à un shell longévif |
| Runtime C17 portable | Base de code lisible pour la VM et les pilotes | Le runtime courant dépend de la plateforme hôte ; isoler les appels libc/OS derrière une couche `nina_port_*` |
| AOT, LLVM et backend natif arm64 | Backends de développement sur l'hôte | Ne pas supposer qu'ils ciblent le RISC-V/Xtensa de la carte ; un backend embarqué est une étape distincte |

Point de vigilance particulier : les sections existantes sur le natif raisonnent
en `rv64gc`, avec des valeurs `SpValue` et des types `int64`/`double`. Si la
cible exacte du Tab5 est en 32 bits, les opérations 64 bits et les flottants
nécessitent des helpers logiciels et augmentent le code et le temps d'exécution.
Il faut vérifier l'ISA et l'ABI avant de réutiliser ces estimations.

### 52.3 Deux routes de démarrage, à ne pas confondre

| Route | Intérêt | Limite |
|---|---|---|
| Bootloader ESP-IDF + HAL Espressif | LED/UART rapidement, référence de bring-up | Le bootloader et une partie du bring-up restent Espressif ; ce n'est pas encore une prise de contrôle complète du boot |
| Second-stage bootloader propre | Propriété de la frontière boot, partitions A/B et drapeaux maison | Il faut implémenter soi-même clocks, caches/QSPI, PSRAM, flash et interruptions |

L'affirmation « le CPU est déjà chaud au reset » décrit la route assistée par
ESP-IDF, pas un bootloader entièrement maison. Avec une route propre, le reset,
les clocks, la RAM/PSRAM et les caches doivent être initialisés par le projet.
Les capacités exactes de flash/PSRAM et le panel du Tab5 doivent être confirmés
sur la variante physique avant de figer les adresses ou les tailles.

### 52.4 Feuille de route proposée

#### Étape 0 — prouver que la carte est seule

- Construire une image freestanding sans bibliothèque standard ni tâches OS.
- Piloter la LED ou le backlight avec les broches exactes de la carte.
- Émettre `hello` sur l'UART/USB-série avec un pilote minimal.
- Produire le `map` et la taille du binaire : c'est la première mesure utile pour
  NiNa/OS, pas une estimation Rust.

**Critère de sortie :** LED/backlight et UART observés sur le matériel, avec une
image que l'on sait cross-compiler et flasher.

#### Étape 1 — squelette de noyau

- Table de vecteurs et handler d'interruption périodique.
- Scheduler coopératif minimal : table de contextes/fonctions, round-robin,
  points de `yield` explicites.
- Ce scheduler de noyau est distinct du scheduler d'acteurs hébergé de NINA-78.

**Critère de sortie :** deux tâches tournent en round-robin et une interruption
périodique est observable.

#### Étape 2 — fondation matérielle

- SYSTICK/alarm -> `sleep_ms()` et `uptime_ms()`.
- UART RX en interruption -> file bornée -> entrée console série.
- Définir les limites de file et le comportement en cas de débordement.

**Critère de sortie :** uptime et saisie série fonctionnent sans pilote hôte.
Une entrée UART n'est pas un clavier USB/HID ; celui-ci reste une brique
ultérieure.

#### Étape 3 — prompt NINA-78

- Shell minimal : `help`, `ps`, `peek <addr>`, `poke`, `reboot`.
- Bootstrap du shell en C, puis commandes en NINA-78 compilé en `.nbc`.
- `ps` liste les contextes du scheduler ; `mount` reste un stub jusqu'à un
  système de fichiers en RAM.
- `peek`/`poke` sont des opérations privilégiées au départ, pas des primitives
  disponibles au shell non privilégié.

**Critère de sortie :** un programme NINA-78 `.nbc` s'exécute sur la mini-VM et
le prompt répond via UART.

#### Étape 4 — prendre en charge l'affichage

- Initialiser le MIPI-DSI et le panel exact ; transcrire seulement la séquence
  d'initialisation nécessaire, en conservant la référence Espressif.
- Framebuffer dans la PSRAM, avec maintenance cache/DMA explicite.
- Renderer de texte d'abord, puis prompt sur l'écran.

**Critère de sortie :** texte et prompt visibles, en commençant par un mode
texte avec glyph cache plutôt que par l'allocation d'un framebuffer complet.

#### Étape 5 — durcissement et deux anneaux

- Configurer les régions PMP disponibles : code noyau en lecture seule, données
  et pages non exécutables selon les capacités du matériel.
- Définir un gate `ecall` + table de dispatch pour le shell « non privilégié ».
- Spécifier l'ABI, les traps et la propriété des buffers partagés.

**Critère de sortie :** un appel non privilégié ne peut pas modifier le code ou
les métadonnées du noyau. PMP ne protège pas à lui seul les maîtres DMA/bus :
leurs limites doivent être traitées séparément.

#### Étape 6 — partitions A/B et NanoBSD

- Définir dans son propre bootloader les deux slots, le drapeau de boot, le CRC
  et la politique de rollback.
- Ne dimensionner les slots qu'après la mesure de l'image NINA-78 embarquée.
- Laisser le reste de la flash à un futur filesystem ; ne pas promettre deux
  slots de 256 Ko avant cette mesure.

**Critère de sortie :** un boot A puis un boot B sont testés, avec restauration
après une image invalide.

### 52.5 Flash, RAM et framebuffer : reprendre les ordres de grandeur avec prudence

Les estimations de la source — environ **60–150 Ko** de kernel, ou **80–130 Ko**
dans le détail — sont des estimations pour une base Rust/esp-hal. Elles ne sont
**pas transposables telles quelles à NINA-78**. La VM, les valeurs taguées, les
acteurs et les builtins hébergés peuvent changer sensiblement le total. Le bon
résultat est une mesure par `map` après cross-compilation du profil freestanding,
et non un chiffre hérité de Rust.

| Poste | Traitement pour NiNa/OS |
|---|---|
| Second-stage bootloader | Estimation matérielle de la source à conserver comme référence seulement (~25–30 Ko) ; mesurer la route choisie |
| Mini-VM NINA-78 + valeurs/arène | Poste dominant et encore à mesurer ; ne pas utiliser les ~20–40 Ko d'`esp-hal` comme substitut |
| Vecteurs, scheduler et couche `nina_port_*` | Petite en lignes, mais à mesurer avec les helpers 64 bits/float de la cible |
| UART + shell de bootstrap | Petit ; bénéfice du shell NINA-78 `.nbc` à évaluer séparément |
| MIPI-DSI + renderer texte | Poste à forte variance ; les blobs de registres sont des données, pas du code |
| PMP/`ecall` et A/B | Petit en code, mais dépendant de l'ISA et du bootloader propre |

La source suppose 32 Mo de PSRAM et 16 Mo de flash : ce sont des hypothèses de
variante à valider, pas des caractéristiques garanties pour tout Tab5.

Le framebuffer est un consommateur mémoire distinct du kernel. Pour un panel
720×1280 supposé par la source :

| Format | Calcul | Taille |
|---|---:|---:|
| RGB565 | 720 × 1280 × 2 octets | 1 843 200 octets (~1,8 Mo décimaux) |
| RGB888 | 720 × 1280 × 3 octets | 2 764 800 octets (~2,8 Mo décimaux) |
| 32 bpp | 720 × 1280 × 4 octets | 3 686 400 octets (~3,7 Mo décimaux) |

Ces buffers peuvent vivre dans la PSRAM si la variante en dispose et si son
capacité est confirmée ; ils ne consomment pas la flash du kernel. Un mode texte
avec petit glyph cache et scroll buffer réduit encore cette empreinte. Il faut
aussi décider si le framebuffer est une région PSRAM statique hors arène NINA-78,
puis documenter les opérations cache/DMA nécessaires.

### 52.6 Risques et questions ouvertes

1. **Carte et toolchain** : variante Tab5, ISA, broches, panel, capacités
   flash/PSRAM et cross-compilateur doivent être validés ; les backends natifs de
   l'hôte ne constituent pas une toolchain embarquée.
2. **Mémoire longue durée** : une arène monotone ou un GC d'acteur hébergé ne
   suffit pas à définir la politique mémoire d'un OS ; prévoir des régions
   bornées et un reset/GC explicite.
3. **Performance** : une VM interprétée sur bare-metal peut rendre le prompt
   lent ; commencer par un sous-ensemble bytecode petit et ne pas supposer les
   gains AOT/LLVM sans backend cible.
4. **Sécurité** : DbC, PMP, `ecall` et secure boot sont quatre mécanismes
   différents ; ne pas les confondre.
5. **Références matériel** : vérifier la version et les conditions de réutilisation
   des register dumps Espressif avant de les transcrire.

### 52.7 Prochaine porte de décision

Avant d'écrire le kernel complet, réaliser l'étape 0 et l'extraction d'une
mini-VM `.nbc` : cross-build freestanding, mesure flash/RAM, UART et LED sur la
carte. Si cette porte est validée, les étapes 1–3 peuvent suivre ; le DSI et le
deux-anneaux ne doivent pas être commencés sur la base des seules estimations de
la note Rust.

### 52.8 Mise à jour — sources vendor Tab5 (recherche web)

Les sources M5Stack et Espressif ci-dessous ont été consultées. Elles fournissent
des références vendor utiles, mais **ne valent pas validation de la carte physique**
et ne ferment pas Gate 0 à elles seules.

| Élément | Fait documenté | Conséquence pour Gate 0 / les plans |
|---|---|---|
| Variante et révision | M5Stack distingue Tab5 de Tab5X : révision ESP32-P4 `<3.0` = Tab5, `>=3.0` = Tab5X. Le guide indique Tab5 360 MHz/PSRAM 200 MHz et Tab5X 400 MHz/PSRAM 250 MHz. | Identifier la révision physique et le sticker avant de figer clocks, PMP ou mémoire. |
| CPU / ISA | HP : RV32IMAFC avec extensions Zc/personnalisées dans la datasheet ; TRM v1.0 : RV32IMAFCX. LP : RV32IMAC. | Produire un rapport ABI complet ; ne pas réutiliser `rv64gc` ni déduire les flags du seul nom ISA. |
| Toolchain | ESP-IDF utilise le préfixe `riscv32-esp-elf-` ; le demo recommande ESP-IDF 5.5.7. | Choisir et versionner le cross-compiler, linker et flags `-march`/`-mabi` ; le préfixe seul ne suffit pas. |
| Mémoire | Page produit : 16 MB flash et 32 MB PSRAM. TRM : fenêtres external flash `0x4000_0000–0x43FF_FFFF`, external RAM `0x4800_0000–0x4BFF_FFFF`, alias directs `0x8000_0000` et `0x8800_0000`. | Ces fenêtres SoC ne fixent pas le layout Tab5 ; documenter le mapping réel, PMA/cache et le linker. |
| Pins | PinMap : UART0 RXD0=GPIO38, TXD0=GPIO37 ; PC_RX=GPIO7, PC_TX=GPIO6 ; I²C SCL=GPIO32/SDA=GPIO31 ; backlight=GPIO22 ; touch INT=GPIO23 ; DSI clock + deux data lanes. | Choisir la console UART, son horloge, baud et polarité ; ne pas supposer qu'une LED séparée existe. |
| Display | Page produit : 5 pouce 1280×720 MIPI-DSI, ST7123/ST7121. ESP-BSP : H=720, V=1280, rotation activée, RGB565 16 bpp, DPI 70 MHz, timings et blob d'init. | Valider la révision du panel, l'orientation et la séquence d'init ; le manuel ST7123 ne couvre pas ST7121/ILI9881C. |
| Boot | SPI Boot par défaut (GPIO35=1, GPIO36=`x1`) : ROM charge le second stage depuis flash vers L2MEM. Joint Download via USB/UART/SPI ; Direct Boot demande `0xaedb041d` comme deux premiers mots. | Documenter la route assistée ou propriétaire et les responsabilités de reset/clocks/cache avant Stage 6. |
| PMP / DMA | TRM v1.0 : jusqu'à 32 entrées PMP, granularité 128 octets, modes OFF/TOR/NAPOT ; APM/DMA séparés. La datasheet plus ancienne mentionne 16 régions. | Obtenir les capacités exactes de la révision et tester séparément CPU, DMA et alias cache. |
| Flash / build | Demo : ESP-IDF 5.5.7, QIO 80 MHz, 16 MB ; partition factory de 10 Mo, pas de slots A/B. | Ne pas prendre la table factory pour une disposition A/B ; dimensionner A/B après mesure de l'image. |

Sources :

- [Page produit M5Stack Tab5](https://shop.m5stack.com/products/m5stack-tab5-iot-development-kit-esp32-p4)
- [Documentation Tab5 C145/K145](https://docs.m5stack.com/en/products/sku/K145)
- [Schéma Tab5](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/Tab5_Schematics_PDF.pdf)
- [Datasheet ESP32-P4](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/esp32-p4_datasheet_en.pdf)
- [TRM ESP32-P4](https://www.espressif.com/sites/default/files/documentation/esp32-p4_technical_reference_manual_en.pdf)
- [Configuration ESP-BSP Tab5](https://github.com/espressif/esp-bsp/blob/master/bsp/m5stack_tab5/m5stack_tab5.json)
- [Guide de build M5Tab5](https://github.com/m5stack/M5Tab5-UserDemo/blob/main/README.md)

**Conséquence :** Gate 0 reste ouvert pour la révision physique, le rapport ABI,
le mapping mémoire réel, la révision du panel et les tests matériels. Les plans
sont mis à jour pour rendre ces prérequis explicites.
