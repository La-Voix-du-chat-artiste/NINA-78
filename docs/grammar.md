# Grammaire gelée — NINA-78 MVP

**Statut :** gelée à la fin de CP-00. Toute modification passe par une révision de `CODING_PLAN.md` et de ce document.
**Références :** `CODING_PLAN.md` §5, `issues.md` (ISS-001, ISS-002 tranchées ici).

---

## 1. Tokens

| Token | Forme | Remarques |
|---|---|---|
| `NEWLINE` | `\n` ou `\r\n` | CRLF compte pour un seul newline |
| `INTEGER` | `[1-9] [0-9_]*` ou `0` | décimal uniquement ; zéro de tête autre que `0` refusé ; magnitude bornée à `2^63` (voir §5) |
| `STRING` | `"..."` | pas d'interpolation ; échappements `\\n`, `\\t`, `\\\\`, `\\\"`, `\\0` seulement ; NUL brut refusé |
| `IVAR` | `@ [a-z_][a-z0-9_]*` | |
| `CLASS_NAME` | `[A-Z][A-Za-z0-9_]*` | seules constantes du langage |
| `METHOD_NAME` / identifiant | `[a-z_][a-z0-9_]*` | ASCII uniquement ; suffixes Ruby `?`, `!`, `=` refusés |
| mots réservés | `class def end if elsif else while return break next nil true false self require ensure invariant old result and or not` | utilisables seulement dans leur rôle grammatical ; `super` est réservé sans production (refusé au parser, voir §7), sans token dédié |
| opérateurs | `+ - * / % == != < <= > >= = += -= && \|\| ! . , : ( ) [ ] <` | `<` dans `class A < B` seulement |

Espaces et tabulations séparent les tokens. Commentaires `#` jusqu'à la fin de ligne. EOF termine une instruction, un commentaire et le dernier `end` d'un fichier sans newline final.

---

## 2. EBNF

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
                   "end" terminator ;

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

### Contraintes structurelles (contrôlées au parser/resolver)

- `class_def` n'apparaît qu'au niveau programme ; toutes les classes précèdent la première instruction exécutable.
- Le parent d'un `<` doit être défini avant l'enfant ; pas de cycle, pas de réouverture, pas de doublon de classe ou de méthode dans une classe.
- `require_clause`/`ensure_clause` : prologue de méthode uniquement, avant toute instruction du corps.
- `return` : uniquement dans une méthode. Dans `initialize`, `return valeur` est accepté ; la valeur est ignorée par `new`.
- `break`/`next` : uniquement dans un `while`.
- `old`/`result` : uniquement dans une clause de contrat ; `result` est interdit dans `initialize` ; `old(result)` est interdit.
- Un appel avec argument exige des parenthèses ; `foo.bar(1)` oui, `foo.bar 1` non.

---

## 3. Cibles d'affectation et ordre d'évaluation (ISS-001 — tranché)

### Cibles légales

La partie gauche d'un `assign_op` est restreinte à exactement trois formes :

1. **Locale** : `name = expr`, `name += expr`, `name -= expr`.
2. **Ivar** : `@name = expr`, etc.
3. **Élément de tableau** : `expr[index] = expr` où `expr` est une *chaîne d'accès* finie : une locale, une `@ivar`, `self`, ou une telle chaîne suffixée par un ou plusieurs `[index]` ou `.name`. Tout autre LHS (`(a + b) = 1`, `"str" = 1`, appel de méthode en cible, `result = ...`, `old(...) = ...`) est refusé au parser avec `SP_ERR_SYNTAX`.

`result`, `old`, les littéraux et les expressions parenthésées ne sont jamais des cibles.

### Ordre d'évaluation normalisé

Pour `a[i] = v` et `a[i] op= v` :

1. évaluer le récepteur `a` (une seule fois) ;
2. évaluer l'index `i` (une seule fois) ;
3. pour `=` : évaluer `v` ; pour `+=`/`-=` : lire l'ancien élément `a[i]`, puis évaluer `v` ;
4. vérifier les bornes (`IndexError` avant toute écriture) ;
5. calculer et écrire.

Si une étape échoue (erreur d'évaluation, hors bornes, overflow), aucune écriture n'a lieu. `a[i] += v` lit `a[i]` une seule fois. Une lecture hors plage retourne `nil` ; une écriture hors plage (`Array#[]=`) exige un index normalisé dans `0..length` et échoue sinon.

Exemples :

```ruby
a = [1, 2]
a[0] += 10        # a == [11, 2] ; lecture unique de a[0]
i = 0
a[i = 1] = 99     # légal : i devient 1, l'écriture touche a[1]
(a[0] + 1) = 5    # REFUSÉ au parser
a[0] = (a[1] = 2) # légal : l'affectation est une expression ; vaut 2
```

---

## 4. Résolution des noms locaux (ISS-002 — tranché)

**Règle :** au niveau d'une méthode (ou du programme), un identifiant nu `name` est :

1. un **paramètre** s'il figure dans la liste de paramètres ;
2. une **locale** s'il apparaît comme cible d'un `assign_op` n'importe où dans la portée (y compris dans une branche non exécutée) ;
3. sinon un **appel implicite à zéro argument** résolu dynamiquement ;
4. sinon erreur `SP_ERR_NAME` au resolver.

Une locale shadowe un appel de méthode homonyme ; un paramètre shadowe une locale homonyme (refus si le même nom est paramètre et cible d'affectation : `SP_ERR_RESOLVE`). Les slots sont par portée de méthode : deux méthodes utilisant le même nom ont des slots indépendants.

**Divergence CRuby assumée (voir `issues.md` LIM-024) :** une locale lue avant sa première affectation *exécutée* vaut `nil`, alors que CRuby lèverait `NameError` quand l'affectation n'a même pas été vue textuellement ; ici l'affectation textuelle suffit à créer la locale.

```ruby
def example(flag)
  if flag
    x = 1
  end
  x        # == 1 si flag, sinon nil ; pas de NameError
end

y           # ni locale ni méthode -> SP_ERR_NAME au resolver
```

---

## 5. Littéraux entiers et `INT64_MIN`

- Les littéraux décimaux avec `_` de lisibilité sont validés contre une magnitude jusqu'à `2^63` incluse.
- `9223372036854775808` (magnitude `2^63`) n'est légal **que** sous un moins unaire : le parser réduit `- 9223372036854775808` en la constante `INT64_MIN`. Parenthésage transparent accepté : `-(9223372036854775808)`.
- Toute autre occurrence d'une magnitude `2^63` (`9223372036854775808` nu, `--9223372036854775808`, `1 + 9223372036854775808`) et toute magnitude supérieure sont refusées : `SP_ERR_INTEGER_OVERFLOW` au parser.
- Le pliage de constante au parse ne fait que ce cas unique ; tout autre débordement est détecté à l'exécution.

---

## 6. Diagnostics et codes de sortie

### Forme des diagnostics

Sur **stderr**, une ligne unique, terminée par `\n` :

```
<file>:<line>:<col>: <category>: <message>
```

- `<category>` est le nom symbolique du statut (`SP_ERR_SYNTAX`, `SP_ERR_PRECONDITION`, …), jamais le numéro.
- `<message>` est borné (256 octets max, tronqué proprement avec suffixe ASCII `...`) et n'alloue pas.
- Pour les contrats, le message inclut la clause et le label : `require 'sufficient_funds' failed in Account#withdraw`.
- La première erreur gagne ; les erreurs suivantes sont ignorées. `stdout` contient uniquement la sortie du programme.
- **Exception de forme :** les erreurs d'usage (avant chargement du source) n'ont pas de position et s'écrivent `NINA-78: SP_ERR_USAGE: <message>` sur stderr.
- **Erreurs de fichier sans position** (lecture du source) : `<file>: <category>: <message>`, par exemple `script.rb: SP_ERR_USAGE: fichier introuvable ou illisible`. La catégorie suit la table : fichier absent/illisible → `SP_ERR_USAGE`, source trop grande → `SP_ERR_LIMIT`, arène épuisée → `SP_ERR_OUT_OF_MEMORY`.

### Codes de sortie

`exit(N)` uniquement depuis `main`. La table ci-dessous fait foi ; le code est dérivé du `SpStatus` par une unique fonction de mapping testée.

| Code | Statut | Signification |
|---:|---|---|
| 0 | `SP_ERR_NONE` | succès |
| 2 | `SP_ERR_USAGE` | option inconnue, fichier absent ou illisible, valeur d'option invalide |
| 3 | `SP_ERR_IO` | erreur d'écriture sur la sortie du programme |
| 4 | `SP_ERR_SYNTAX` | erreur de lexing/parsing |
| 5 | `SP_ERR_UNSUPPORTED` | construction reconnue mais hors MVP |
| 6 | `SP_ERR_RESOLVE` | doublon, parent inconnu/cyclique, contexte illégal de `old`/`result`/`return`/`break` |
| 7 | `SP_ERR_TYPE` | opération sur un type incompatible |
| 8 | `SP_ERR_NAME` | nom non résolu |
| 9 | `SP_ERR_ARITY` | mauvais nombre d'arguments |
| 10 | `SP_ERR_INDEX` | index hors bornes en écriture |
| 11 | `SP_ERR_INTEGER_OVERFLOW` | overflow arithmétique ou littéral trop grand |
| 12 | `SP_ERR_DIVIDE_BY_ZERO` | division ou modulo par zéro |
| 13 | `SP_ERR_PRECONDITION` | précondition fausse |
| 14 | `SP_ERR_POSTCONDITION` | postcondition fausse |
| 15 | `SP_ERR_INVARIANT` | invariant faux à une frontière |
| 16 | `SP_ERR_LIMIT` | dépassement de limite (pas, profondeur, heap, source, tokens) |
| 17 | `SP_ERR_OUT_OF_MEMORY` | plafond d'arène atteint |
| 18 | `SP_ERR_INTERNAL` | invariant interne du C violé (bug de l'interpréteur) |
| 19 | `SP_ERR_MAILBOX_FULL` | mailbox d'acteur pleine à l'envoi (extension Actor, CP-15+) |
| 20 | `SP_ERR_ACTOR_DEAD` | envoi vers un acteur terminé (extension Actor, CP-15+) |

---

## 7. Exemples acceptés / refusés

### Acceptés

```ruby
class Greeter
  def greet(name)
    "Hello, " + name      # String#+ hors contrat : autorisé
  end
end

g = Greeter.new
puts(g.greet("world"))    # Hello, world
```

```ruby
x = 0
while x < 3
  x += 1
end
puts(x)                   # 3
```

```ruby
def f(n)
  require positive: n >= 0
  r = n * 2
  r
ensure
  result >= 0
end

puts(f(21))               # 42
```

### Refusés (avec catégorie attendue)

| Source | Catégorie | Raison |
|---|---|---|
| `h = { "a" => 1 }` | `SP_ERR_UNSUPPORTED` | pas de Hash |
| `[1,2].each { \|x\| }` | `SP_ERR_UNSUPPORTED` | pas de blocs |
| `x = 1.5` | `SP_ERR_SYNTAX` | pas de Float |
| `super` | `SP_ERR_SYNTAX` | mot réservé sans production |
| `eval("1")` | `SP_ERR_NAME` | nom non résolu ; pas de méta-programmation |
| `require "file"` dans un prologue | `SP_ERR_UNSUPPORTED` | une clause `require` dont l'expression est un littéral chaîne est la forme de chargement Ruby, refusée au resolver |
| `def f(a, a)` | `SP_ERR_RESOLVE` | paramètre dupliqué |
| `class A; end` puis `class A; end` | `SP_ERR_RESOLVE` | réouverture |
| `foo.bar 1` | `SP_ERR_SYNTAX` | appel avec argument sans parenthèses |
| `x = 09` | `SP_ERR_SYNTAX` | zéro de tête illégal |
| `9223372036854775808` | `SP_ERR_INTEGER_OVERFLOW` | magnitude `2^63` sans moins unaire |
| `a[0] = 1` où `a` n'est ni locale, ni ivar, ni chaîne d'accès | `SP_ERR_SYNTAX` | cible d'affectation illégale |

### Tokens reconnus mais non supportés

`{`, `}`, `|`, `&`, `;` et `<` en dehors de `class A < B` n'ont aucune production. Le lexer émet `SP_ERR_UNSUPPORTED` pour `{`/`}` (hash, bloc) et `|` (paramètres de bloc) ; les autres caractères inconnus produisent `SP_ERR_SYNTAX`. Le resolver refuse `require "…"` au prologue (chargement de fichier) avec `SP_ERR_UNSUPPORTED`, avant toute évaluation.

`eval`, `send`, `method_missing` ne sont pas des mots réservés : ce sont des appels à des noms inconnus, rejetés au resolver avec `SP_ERR_NAME`.

---

## 8. Extension Actor (post-MVP, CP-15…CP-21 — voir `ACTOR_CODING_PLAN.md`)

La grammaire MVP ci-dessus reste inchangée. L'extension Actor ajoute
uniquement des **builtins** (pas de nouveaux mots-clés ni productions) :

| Forme | Sémantique | Erreur |
|---|---|---|
| `actor_spawn("NomClasse", "methode")` | crée un acteur (VM + arène privées), lui dépose un message « start », et retourne le handle (entier) ; la méthode de la classe est exécutée dans la VM de l'acteur au premier tour du scheduler. **Pas de bloc, pas de `def` top-level** (grammaire gelée : `def` uniquement dans une classe) | `SP_ERR_LIMIT` si `SP_ACTOR_MAX` atteint ; `SP_ERR_NAME` (8) si la classe/méthode n'existe pas (crash de l'acteur au premier tour) |
| `actor_send(h, value)` | deep-copy de `value` dans la mailbox de l'acteur `h` (jamais de pointeur partagé) | `SP_ERR_ACTOR_DEAD` (20) si acteur terminé ; `SP_ERR_MAILBOX_FULL` (19) si pleine ; `SP_ERR_OUT_OF_MEMORY` si la copie échoue ; `SP_ERR_UNSUPPORTED` si objet/classe |
| `actor_receive()` | dépile le prochain message (FIFO) de la mailbox de l'acteur courant | `SP_ERR_LIMIT` (16) si mailbox vide (crash de l'acteur) ; `SP_ERR_UNSUPPORTED` hors d'un acteur |

Règles :

- Un seul thread OS : ordonnancement **coopératif déterministe**
  (round-robin sur les acteurs ayant un message en attente), jamais de
  parallélisme ni de mémoire partagée (`DISCOVERY.md` §15).
- La méthode exécutée dans l'acteur est une méthode d'instance de la
  classe nommée (instanciée dans la VM de l'acteur), contrats inclus
  (`docs/contracts.md` §7).
- Un acteur qui échoue (erreur runtime, contrat faux, OOM, limite de
  pas) est détruit seul et un message d'erreur est déposé dans la
  mailbox du superviseur ; les autres acteurs continuent.
- **Fin de run :** les acteurs sont exécutés après le script principal,
  par id croissant, tant qu'ils ont un message en attente. Si la
  mailbox du superviseur contient des erreurs de crash, le run se
  termine avec le code du **premier crash** et son diagnostic sur
  stderr. Un acteur encore bloqué sur `actor_receive()` avec une mailbox
  vide en fin de run fait échouer le run avec `SP_ERR_LIMIT` (16).
- Limites associées : `SP_MAILBOX_CAP`, `SP_ACTOR_MAX`,
  `SP_ACTOR_STEP_BUDGET`, `SP_SCHED_TURN_MAX`, `SP_COPY_DEPTH_MAX`
  (`docs/limitations.md` §2).
