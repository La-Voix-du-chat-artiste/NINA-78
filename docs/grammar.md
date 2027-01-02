# Grammaire gelée — NINA-78 MVP

**Statut :** gelée à la fin de CP-00. Toute modification passe par une révision de `CODING_PLAN.md` et de ce document.
**Références :** `CODING_PLAN.md` §5, `issues.md` (ISS-001, ISS-002 tranchées ici).

---

## 1. Tokens

| Token | Forme | Remarques |
|---|---|---|
| `NEWLINE` | `\n` ou `\r\n` | CRLF compte pour un seul newline |
| `INTEGER` | `[1-9] [0-9_]*` ou `0` | décimal uniquement ; zéro de tête autre que `0` refusé ; magnitude bornée à `2^63` (voir §5) |
| `DECIMAL` | `INTEGER "." [0-9] [0-9_]*` | CP-48 : décimal fixe façon COBOL (mantissa int64, échelle 10^9) ; max 9 chiffres après la virgule ; `1.foo` reste `INTEGER` + appel de méthode |
| `FLOAT` | suffixe `f`/`F` (`2.5f`, `2f`) ou exposant (`1e3`, `2.5e-2`) | CP-60 : IEEE 754 binary64 (`double` C) ; `2.5` seul reste DECIMAL |
| `STRING` | `"..."` | pas d'interpolation ; échappements `\\n`, `\\r`, `\\t`, `\\\\`, `\\\"`, `\\0` seulement (`\\r` ajouté en CP-30 pour le CRLF HTTP) ; NUL brut refusé |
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
terminator       = NEWLINE | EOF | "}" ; (* CP-23 : '}' termine une
                                  instruction de corps de bloc *)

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
                           | "." METHOD_NAME [ "(" [ arg_list ] ")" ]
                                          [ block_lit ]
                           | block_lit } ;
primary          = INTEGER | DECIMAL | STRING | "nil" | "true" | "false"
                 | "self" | METHOD_NAME [ "(" [ arg_list ] ")" ] [ block_lit ]
                 | IVAR | CLASS_NAME
                 | "(" expression ")"
                 | "[" [ arg_list ] "]"
                 | hash_lit
                 | block_lit
                 | "old" "(" expression ")"
                 | "result" ;
arg_list         = expression { "," expression } ;

(* CP-23 — blocs vivants, §9. Zéro paramètre = `{ ... }` ; `{|| ...}`
 * n'existe pas car `||` lexique toujours en SP_TOK_OR_OR. *)
block_lit        = "{" [ "|" [ METHOD_NAME { "," METHOD_NAME } ] "|" ]
                   { newline | statement } "}" ;
```

### Contraintes structurelles (contrôlées au parser/resolver)

- `class_def` n'apparaît qu'au niveau programme ; toutes les classes précèdent la première instruction exécutable.
- Le parent d'un `<` doit être défini avant l'enfant ; pas de cycle, pas de réouverture, pas de doublon de classe ou de méthode dans une classe.
- `require_clause`/`ensure_clause` : prologue de méthode uniquement, avant toute instruction du corps.
- `return` : uniquement dans une méthode. Dans `initialize`, `return valeur` est accepté ; la valeur est ignorée par `new`.
- `break`/`next` : uniquement dans un `while`.
- `old`/`result` : uniquement dans une clause de contrat ; `result` est interdit dans `initialize` ; `old(result)` est interdit.
- Un appel avec argument exige des parenthèses ; `foo.bar(1)` oui, `foo.bar 1` non.
- CP-23 : un bloc attaché (`recv.m(args) { |x| ... }`, `recv.m { ... }`, `m(args) { ... }`, `m { ... }`) est stocké hors de la liste d'arguments ; un littéral de bloc est une expression primaire (valeur de première classe, §9).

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
| `super` | `SP_ERR_SYNTAX` | mot réservé sans production |
| `eval("1")` | `SP_ERR_NAME` | nom non résolu ; pas de méta-programmation |
| `x = require("file")` | `SP_ERR_SYNTAX` | `require` n'est pas une expression ; seul `require "file"` top-level est accepté (CP-74, voir §12.1/Phase 0) |
| `def f(a, a)` | `SP_ERR_RESOLVE` | paramètre dupliqué |
| `class A; end` puis `class A; end` | `SP_ERR_RESOLVE` | réouverture |
| `foo.bar 1` | `SP_ERR_SYNTAX` | appel avec argument sans parenthèses |
| `x = 09` | `SP_ERR_SYNTAX` | zéro de tête illégal |
| `9223372036854775808` | `SP_ERR_INTEGER_OVERFLOW` | magnitude `2^63` sans moins unaire |
| `a[0] = 1` où `a` n'est ni locale, ni ivar, ni chaîne d'accès | `SP_ERR_SYNTAX` | cible d'affectation illégale |

### Tokens reconnus mais non supportés

`&`, `;` et `<` en dehors de `class A < B` n'ont aucune production (caractères inconnus -> `SP_ERR_SYNTAX`). Depuis CP-23, `{`, `}` et `|` sont des tokens de bloc valides (§9) ; depuis CP-49, `{}` et `{ "a" => 1 }` sont aussi des littéraux de Hash (`§9bis`, `=>` distingue du bloc). `require "…"` top-level est accepté depuis CP-74 (fichier chargé une fois avant le programme principal) ; `require` n'est pas une expression (`r = require(...)` -> `SP_ERR_SYNTAX`) et un `require` dans une méthode ne rend pas les classes visibles au resolver (`docs/stuck_phase0_findings.md`, E3).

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
| `actor_memory_used(h)` | CP-50 : octets utilisés par l'arène **privée** de l'acteur `h` (le pool partagé superviseur n'est pas compté, DISCOVERY.md §24.6) | `SP_ERR_NAME` (8) si handle inconnu ; `SP_ERR_TYPE` si non entier |

Option CLI CP-50 : `--actor-heap-bytes=N` limite l'arène privée de **chaque acteur** à N octets (0 = hérite de `--heap-bytes`) ; dépassement -> crash propre de l'acteur (`SP_ERR_OUT_OF_MEMORY`, 17), superviseur notifié, scheduler continue.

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

---

## 9. Extension Blocs vivants (CP-22…CP-28 — voir `BLOCK_CODING_PLAN.md`, `DISCOVERY.md` §16)

La grammaire MVP est étendue par les **blocs** (CP-23) : un littéral de
bloc est une expression primaire produisant une **valeur de première
classe**, et un appel peut recevoir un **bloc attaché**.

### 9.1 Syntaxe

| Forme | Sémantique |
|---|---|
| `{ |x, y\| ... }`, `{ ... }` | littéral de bloc (valeur `SP_VAL_BLOCK`) ; zéro paramètre = `{ ... }` (`{|| ...}` n'existe pas : `||` lexique en `SP_TOK_OR_OR`) |
| `recv.m(args) { \|x\| ... }`, `recv.m { \|x\| ... }` | bloc attaché à un appel avec récepteur |
| `m(args) { \|x\| ... }`, `m { \|x\| ... }` | bloc attaché à un appel sans récepteur |
| `b.call(args)` | exécution **locale et synchrone** du bloc `b` (seule méthode d'un bloc) |
| `a.each { \|x\| ... }` | **un acteur spawned par élément** (§9.3) |
| `p(...)` | alias de `puts(...)` (pour écrire `{ \|i\| p(i) }`) |
| `clock_ms()` | millisecondes de l'horloge monotone — **benchmark uniquement**, jamais en fixture golden (non déterministe) |

### 9.2 Blocs purs (règle de portée, CP-24)

Le corps d'un bloc résout uniquement : ses **paramètres**, ses
**locales internes** (affectations du corps), les **ivars de `self`**,
les **méthodes de la classe de `self`** et les **builtins**. Toute
référence à une locale ou un paramètre englobant -> `SP_ERR_NAME` au
resolver. `return`/`break`/`next` sont interdits dans un bloc
(`SP_ERR_RESOLVE`). Cette pureté est volontaire : c'est ce qui permet
de déléguer un bloc à un acteur sans jamais partager de mémoire
(`DISCOVERY.md` §16.1).

### 9.3 `Array#each` acteur-par-élément (CP-26)

`a.each { |x| ... }` **spawne un acteur-bloc par élément** : l'élément
est deep-copié (CP-18) dans la mailbox de l'acteur, qui exécute le
corps du bloc avec le paramètre lié, puis meurt. `{|x, i| ...}` reçoit
le message `[élément, index]`. `each` retourne le récepteur et est
**synchrone** : quand le pool atteint `SP_ACTOR_MAX`, le scheduler
coopératif est drainé (vagues bornées en mémoire), puis un drain final
avant le retour — ordre de sortie déterministe = ordre du tableau.

| Forme | Erreur |
|---|---|
| `a.each` sans bloc | `SP_ERR_UNSUPPORTED` (5) |
| bloc attaché sur une autre méthode | `SP_ERR_UNSUPPORTED` (5) |
| bloc `each` de plus de 2 paramètres | `SP_ERR_ARITY` (9) |
| `b.call(args)` d'arité inexacte | `SP_ERR_ARITY` (9) |
| méthode inconnue sur un bloc (`b.foo`) | `SP_ERR_NAME` (8) |
| crash d'un acteur-bloc pendant `each` | le run échoue avec le code du **premier crash** (diagnostic propagé, comme §8) |
| objet/classe/bloc passé entre acteurs | `SP_COPY_UNSUPPORTED` -> `SP_ERR_UNSUPPORTED` (5) |

### 9.4 Benchmark wall-clock (DISCOVERY.md §16.4)

`examples/bench_each.rb` compare 100 000 itérations `while` et
100 000 acteurs spawned par `each` (même corps), via `clock_ms()`.
Mesures constatées (CP-28, machine de développement, `-O2`) :
~12 ms pour la boucle, ~2 295 ms pour 100 000 acteurs (~23 µs/acteur :
VM + arène privées et re-parse de la source par acteur — le prix
mesuré de l'isolation, aucun AST partagé n'étant autorisé §15.3).
**Comparaison mesurée** (même machine arm64, même corps accumulant sur
100 000 itérations, contrôle `10000100000`) :

| Runtime | `while` 100 000 | `each` 100 000 | Pic RSS |
|---|---:|---:|---:|
| NINA-78 boucle seule | ~11 ms | — | ~8,6 MiB |
| NINA-78 (`-O2`) | ~10 ms | ~2 315 ms (100 000 acteurs) | ~27,2 MiB |
| CRuby 3.0.0p0 | ~3,7 ms | ~4,0 ms | ~32,1 MiB |
| CRuby 4.0.10 (`--yjit` : ~3,5 / ~3,3 ms) | ~3,5 ms | ~4,2 ms | ~18,7 MiB |
| Spinel AOT (natif `-O2`) | ~0,05 ms | ~0,10 ms | ~2,8 MiB |

NINA-78 `while` ≈ 4× CRuby 4.0.10 (tree-walking vs VM à bytecode) et
≈ 260× Spinel (boucle C spécialisée) ; `each` acteur-par-élément ≈
580× le `each` en ligne de CRuby et ≈ 23 000× le `each` compilé Spinel.
Hors fixtures golden (non déterministe).

---

## 9bis. Hash (CP-49, DISCOVERY.md §23)

```
hash_lit = "{" [ pair { "," pair } ] "}" ;
pair     = expression "=>" expression ;   /* clé : String uniquement */
```

- `{}` = hash vide ; `{ "k" => v, ... }` = littéral de hash (le parser
  distingue du bloc par le `=>` après la première expression).
- `h["k"]` -> valeur ou `nil` si absente ; `h["k"] = v` insère/écrase.
- Méthodes : `length`/`size`, `has_key(k)`, `keys`, `values` (tableaux
  dans l'ordre d'insertion), `each { |k, v| ... }` (acteur-par-entrée).
- Clé non-String -> `SP_ERR_TYPE`. Égalité de hash : identité. Un Hash
  est deep-copiable entre acteurs (contrairement aux objets).
- Graphe : Hash de listes d'adjacence, `g["a"] = ["b", "c"]` (LIM-051).

## 10. Réseau réel : sockets TCP (CP-30)

Builtins sans récepteur (bloquants, un seul thread OS — le serveur
reste séquentiel côté accept, chaque connexion est traitée par un
acteur spawned) :

| Forme | Sémantique | Erreur |
|---|---|---|
| `tcp_listen(port)` | `socket`+`bind`+`listen` sur `0.0.0.0:port` (`SO_REUSEADDR`), retourne le descripteur d'écoute (entier) | `SP_ERR_IO` (3) si bind échoue (ex. port déjà pris) |
| `tcp_accept(ecoute)` | `accept()` bloquant → descripteur de connexion (entier) | `SP_ERR_IO` |
| `tcp_connect(host, port)` | `getaddrinfo`+`connect` (IPv4) → descripteur (entier) | `SP_ERR_IO` |
| `tcp_read(conn, max)` | lit jusqu'à `max` octets (≤ 65536, tampon de pile) → chaîne ; `""` si EOF | `SP_ERR_IO`, `SP_ERR_TYPE` |
| `tcp_write(conn, chaine)` | écrit toute la chaîne (boucle) → nombre d'octets écrits | `SP_ERR_IO`, `SP_ERR_TYPE` |
| `tcp_close(fd)` | `close(fd)` → nil | `SP_ERR_TYPE` |
| `to_s(x)` | nil → `""`, bool → `"true"`/`"false"`, entier → décimal, décimal → fixe COBOL, float → plus court aller-retour (`inf`/`nan` affichés), chaîne inchangée | `SP_ERR_UNSUPPORTED` (5) pour array/objet/classe/bloc |
| `float(x)` | CP-60 : int/décimal/float → Float (binary64) | `SP_ERR_TYPE` (7) sinon |
| `actor_drain()` | exécute immédiatement tous les acteurs prêts (scheduler coopératif) — ex. traiter les gestionnaires spawned depuis la boucle principale | crash d'acteur → code du premier crash ; `SP_ERR_LIMIT` si acteur bloqué |

Exemple serveur réel (un acteur par connexion) : `examples/webserver_real.rb`
(écoute sur **:8080**, réponse `HTTP/1.1 200 OK ... hello from NINA-78 actor`),
client minimal : `examples/webclient_demo.rb`. Smoke test manuel (hors
`make test`, il bind un port) : `sh tests/run_network.sh`.

L'échappement `\r` a été ajouté aux chaînes (CP-30) pour le CRLF HTTP.
Pas d'UDP, pas de `fork`/thread par connexion : comparaison real-world
(puma, wrk, ab) en HTTP/1.1 clair sur loopback.

TLS optionnel (CP-82, `make NINA78_TLS=1`, OpenSSL système) : les
descripteurs acceptés par `tls_accept(ctx, conn)` ou connectés par
`tls_connect(host, port, ca_file)` deviennent transparents pour
`tcp_read`/`tcp_write`/`tcp_close`/`tcp_poll`. Builtins associés :
`tls_available()`, `tls_server_new(cert, key)`, `tls_starttls(conn,
host, ca_file)`, `tls_is_active(conn)`, `tls_last_error()` (et alias
`tls_read`/`tls_write`/`tls_close`). Sans `NINA78_TLS=1`, ces builtins
existent en stubs et renvoient `false`/`-1`. Handshake borné à 15 s,
TLS 1.2 minimum, vérification du certificat serveur et du nom d'hôte
côté client.

Mesures de référence (CP-30, `ab` sur :8080, même corps 24 octets,
`Connection: close`) : NINA-78 (`webserver_real.rb`) **8 349 req/s à
-c 1, 21 813 req/s à -c 10, 0 échec** ; puma 8.1.4 (ruby 4.0.10) 7 190
req/s à -c 1, 5 975 req/s à -c 10 — tableau complet dans `DEVLOG.md`
(CP-30 suite 2).

### 10.1 Fichiers (CP-45, CP-59)

| Forme | Sémantique | Erreur |
|---|---|---|
| `read_file(path)` | lit le fichier **entier** en mémoire arène → chaîne d'octets brute (binaire-compris) | `SP_ERR_IO` (3) si introuvable, `SP_ERR_LIMIT` (16) si chemin ≥ 4096 |
| `write_file(path, data)` | tronque/crée (`wb`), écrit toute la `String` (binaire-compris) → octets écrits (entier) | `SP_ERR_TYPE` (7) si `data` non-String, `SP_ERR_IO`, `SP_ERR_LIMIT` |
| `append_file(path, data)` | ajoute/crée (`ab`), idem → octets écrits | idem |

Helpers encodage/URL (M1 Stück, purs, sans allocation hors arène) :

| Forme | Sémantique | Erreur |
|---|---|---|
| `base64_encode(s)` | base64 standard RFC 4648 avec padding `=` ; entrée String (binaire) → String | `SP_ERR_TYPE`, `SP_ERR_LIMIT` (sortie > `SP_MAX_STRING_BYTES`) |
| `base64_decode(s)` | décode base64 avec padding (entrée invalide → `SP_ERR_*` documenté par l'implémentation) | `SP_ERR_TYPE`, `SP_ERR_LIMIT` |
| `url_encode(s)` | percent-encodage RFC 3986, octets non-unreserved → `%XX` majuscules (espace → `%20`, `+` → `%2B`) | `SP_ERR_TYPE`, `SP_ERR_LIMIT` |
| `url_decode(s)` | décode `%XX` hex valide et `+` → espace ; `%` invalide laissé littéral | `SP_ERR_TYPE` |

Pas de streaming, pas d'accès aléatoire, pas de verrou : la String
source (déjà en arène) est écrite d'un coup, aucun tampon intermédiaire
(`make check-alloc` reste vert). C'est le premier pas vers la
persistance (WAL append-only, snapshots) — voir `DISCOVERY.md` §29.

### 10.2 JSON (M1 Stück, D4)

| Forme | Sémantique | Erreur |
|---|---|---|
| `json_parse(s)` | parse JSON depuis une String → Hash résultat `{"ok": true, "value": v}` ou `{"ok": false, "error": "message"}` (jamais de crash pour entrée invalide/trop grande) | `SP_ERR_TYPE` si `s` non-String ; `SP_ERR_OUT_OF_MEMORY` (arène) |
| `json_stringify(value)` | sérialise nil/bool/Integer/Float/String/Array/Hash (clés String, ordre d'insertion) en JSON compact | `SP_ERR_UNSUPPORTED` (type non supporté, Float non fini, String non UTF-8), `SP_ERR_LIMIT` (profondeur/trop de valeurs/sortie trop grande) |

Règles de `json_parse` : objet ↔ Hash (clés String dans l'ordre
d'insertion, **clés dupliquées refusées**), tableau ↔ Array, entier ↔
Integer int64 (débordement → erreur résultat), fraction/exposant ↔
Float binary64, `true`/`false`/`null` ↔ bool/`nil`. Limites : entrée
≤ 1 Mio, profondeur ≤ 64, ≤ 65536 valeurs. Sont refusés (erreur
résultat) : octets après la valeur, zéro en tête (`01`), caractères de
contrôle bruts dans une chaîne, échappements invalides, surrogates
isolés, **UTF-8 invalide** ; `\uXXXX` et paires de surrogates sont
décodés en UTF-8.

Règles de `json_stringify` : compact sans espaces, ordre d'insertion
des Hash conservé, échappe `"`, `\` et les contrôles (`\b \f \n \r
\t`, sinon `\u00XX`). Les Float finis sont formatés au plus court
aller-retour avec `.0`/exposant pour rester des nombres JSON ;
`SP_ERR_UNSUPPORTED` pour NaN/Inf, Decimal, objets/classes/blocs/
graphes/Property/Vector/Bytes.

### 10.3 Helpers chaînes (M1 Stück, S1.5)

| Forme | Sémantique | Erreur |
|---|---|---|
| `str_replace(s, old, new)` | remplace toutes les occurrences littérales non chevauchantes (gauche → droite) ; `old` vide → copie inchangée de `s` | `SP_ERR_TYPE` (non-String), `SP_ERR_LIMIT` (sortie > `SP_MAX_STRING_BYTES`) |
| `str_index_of(s, needle)` | premier index d'**octet** de `needle` dans `s`, `-1` si absent ; `needle` vide → `0` | `SP_ERR_TYPE` |
| `str_join(array, sep)` | concatène les éléments **String** de `array` avec `sep` (tableau vide → `""`) | `SP_ERR_TYPE` (élément non-String), `SP_ERR_LIMIT` |
| `str_trim(s)` | retire les espaces ASCII (`space`, `\t`, `\n`, `\r`, `\v`, `\f`) au début et à la fin | `SP_ERR_TYPE` |
| `str_starts_with(s, prefix)` | booléen, comparaison par octets ; préfixe vide → `true` | `SP_ERR_TYPE` |
| `str_ends_with(s, suffix)` | booléen, comparaison par octets ; suffixe vide → `true` | `SP_ERR_TYPE` |
| `str_css_balanced(s)` | booléen, accolades CSS `{}` équilibrées en ignorant commentaires `/* */` et chaînes `"`/`'` (échappement `\`) ; M5 Stück | `SP_ERR_TYPE` |
| `str_js_balanced(s)` | booléen, délimiteurs JS `()[]{}` équilibrés en ignorant chaînes `"`/`'`/`` ` `` et commentaires `//`/`/* */` (échappement `\`) ; M5 Stück | `SP_ERR_TYPE` |

Tous littéraux (pas de regex), binaire-compris (octets nuls conservés),
allocation arène uniquement.

### 10.3bis Suspension bornée (M4 Stück)

| Forme | Sémantique | Erreur |
|---|---|---|
| `sleep_ms(ms)` | suspend le thread courant pendant `ms` millisecondes (entier `0..3600000`) ; retourne `nil` ; `EINTR` repris | `SP_ERR_TYPE` |

### 10.4 Filesystem atomique (M1 Stück, D7/S1.4)

Chemins < 4096 octets, allocation arène uniquement (aucun `malloc`).
Les **modes** sont des entiers décimaux (pas de littéral à zéro initial
en NINA) : `420` = 0644, `384` = 0600, `493` = 0755, `448` = 0700.

| Forme | Sémantique | Erreur |
|---|---|---|
| `atomic_write_file(path, data[, mode])` | écrit `data` (binaire) dans un fichier temporaire voisin créé en `O_EXCL` avec suffixe aléatoire CSPRNG, `write` complet, `fsync`, `fchmod(mode)`, `close`, `rename` sur `path`, puis `fsync` best-effort du répertoire parent → octets écrits. Mode par défaut `420` (0644). Refuse une cible symlink ; nettoie le temporaire en cas d'échec. | `SP_ERR_TYPE`, `SP_ERR_LIMIT` (chemin/sortie), `SP_ERR_IO` (échec OS, cible symlink) |
| `mkdir(path[, mode])` | crée **un seul niveau** (parents existants requis) ; mode par défaut `493` (0755) → `true` si créé, `false` si le répertoire existe déjà | `SP_ERR_TYPE`, `SP_ERR_LIMIT`, `SP_ERR_IO` (parent absent, existe non-dir, permissions) |
| `remove(path)` | retire un fichier, un symlink (le lien seul) ou un répertoire **vide** ; `false` si absent ou répertoire non vide | `SP_ERR_TYPE`, `SP_ERR_LIMIT`, `SP_ERR_IO` |
| `rename(old, new)` | renomme/déplace sur le même système de fichiers ; refuse une cible symlink ; `false` si la source est absente | `SP_ERR_TYPE`, `SP_ERR_LIMIT`, `SP_ERR_IO` (dont EXDEV) |
| `realpath(path)` | chemin absolu résolvant symlinks et `..` ; exige un chemin existant | `SP_ERR_TYPE`, `SP_ERR_LIMIT`, `SP_ERR_IO` (absent/non résolvable) |
| `read_file_optional(path)` | comme `read_file` mais retourne `nil` si le fichier est absent (`ENOENT`) | `SP_ERR_TYPE`, `SP_ERR_LIMIT`, `SP_ERR_IO` (autres erreurs) |

`read_file`/`write_file`/`append_file` gardent leur sémantique existante
(`write_file` reste non atomique). Limite connue : les couches Stück
doivent faire leurs propres contrôles de préfixe/allowlist ; il subsiste
une fenêtre TOCTOU documentée entre `realpath` et l'ouverture.

### 10.5 Lecteur HTTP/1.x (M1 Stück, D3/S1.1)

`http_read_request(fd, max_head, max_body, timeout_ms) -> Hash`

Lit **une** requête HTTP/1.1 ou HTTP/1.0 sur un descripteur TCP (ou TLS
actif via CP-82, `sp_tls_pending`/`sp_tls_read`). Lecture bloquante avec
échéance globale `timeout_ms` (0..3600000 ms, 0 = essai immédiat).
`max_head` 1..1048576 octets, `max_body` 0..`SP_MAX_STRING_BYTES`.
Erreurs de type/plage d'arguments → `SP_ERR_TYPE` ; échec d'arène →
`SP_ERR_OUT_OF_MEMORY`. **Toute entrée client invalide/trop grande est
retournée comme Hash résultat, jamais comme diagnostic/crash.**

Succès :

```
{"ok": true, "method": "POST", "target": "/admin/login?x=1",
 "path": "/admin/login", "query": "x=1",
 "version": "HTTP/1.1",
 "headers": {"host": "...", "cookie": "a=1; b=2", ...},
 "body": "octets binaires", "keep_alive": true}
```

- Ligne de requête stricte : `METHOD SP origin-form SP HTTP/1.x`, une
  seule espace, méthode token RFC, cible commençant par `/` (l'absolute-
  form et les contrôles → 400), version `HTTP/1.1` ou `HTTP/1.0`
  (sinon 400). `target` est brut, `path`/`query` sont coupés au premier
  `?` (pas de décodage pourcent ici).
- En-têtes : lignes `Name: value` CRLF ; noms tokens convertis en
  minuscules, valeurs trimées (SP/HTAB), contrôles refusés ; obs-fold
  (` ` ou `\t` en début de ligne), nom invalide, ligne sans `:` ou
  CRLF mal formé → 400. Doublons : **last-wins** (y compris `cookie`,
  conservé brut). Limite de taille = `max_head` octets, terminateur
  `\r\n\r\n` compris → sinon `too_large`/431.
- `Content-Length` : chiffres décimaux uniquement ; négatif, non
  numérique, débordement int64 ou valeurs dupliquées **conflictuelles**
  → `bad_request`/400 ; valeurs dupliquées identiques tolérées.
  `Content-Length > max_body` → `too_large`/413 (refus après en-têtes).
- `Transfer-Encoding` (toute valeur) → `unsupported`/501 (MVP, pas de
  chunked). Toute présence de `Expect` (y compris `100-continue`) →
  `expectation_failed`/417.
- Corps : lu exactement `Content-Length` octets (binaire-compris, par
  blocs) ; EOF prématuré → `eof`/400.
- `keep_alive` : HTTP/1.1 vrai sauf token `close` dans `Connection` ;
  HTTP/1.0 faux sauf token `keep-alive` (tokens insensibles à la casse,
  séparés par virgules).
- La lecture des en-têtes se fait octet par octet (aucun sur-arrachage
  de pipeline) ; le corps est lu sur exactement sa longueur.

Erreurs (Hash, toujours avec `detail`) :

| `error` | `status` | Cas |
|---|---|---|
| `eof` | 0 | connexion fermée avant tout octet |
| `eof` | 400 | EOF au milieu des en-têtes ou du corps |
| `bad_request` | 400 | requête/en-tête/Content-Length invalide ou conflictuel |
| `timeout` | 408 | échéance `timeout_ms` dépassée |
| `too_large` | 431 / 413 | en-têtes > `max_head` / corps > `max_body` |
| `unsupported` | 501 | `Transfer-Encoding` présent (chunked non géré) |
| `expectation_failed` | 417 | `Expect` présent |
| `io_error` | 0 | erreur socket/horloge |

Limites : ce builtin est **bloquant** (comme `tcp_read` par défaut) et
n'est pas coopératif avec `--io=reactor` (les autres acteurs attendent
pendant la lecture) ; le mode par défaut de Regal/Stück reste bloquant
(un acteur par connexion). Pas de pipelining : les octets au-delà du
corps ne sont pas lus.

### 10.6 Client HTTP/1.1 (M1 Stück, S1.6/W1)

`http_request(method, url, headers, body, timeout_ms) -> Hash`

Client HTTP(S) bloquant avec échéance globale (connexion, écriture,
lecture). `method` = String token, `url` = `http://` ou `https://`
(IPv4/domaine, `host[:port]`, chemin/cible origin-form, fragment
ignoré ; userinfo/IPv6 refusés), `headers` = Hash String→String ou
`nil` (noms tokens, valeurs sans contrôles ; `Host`, `Content-Length`,
`Transfer-Encoding`, `Connection` réservés et refusés), `body` = String
binaire, `timeout_ms` 0..3600000. Limites : URL ≤ 8192, en-têtes de
réponse ≤ 64 Kio, corps de réponse ≤ 16 Mio, corps de requête
≤ 16 Mio. `Content-Length` et `Connection: close` sont ajoutés par le
builtin.

`https://` passe par `sp_tls_client_start` (CP-82, vérification
certificat/nom d'hôte) ; variable d'environnement `NINA78_HTTP_CA`
remplace le bundle CA si définie. Sans build `NINA78_TLS=1`, toute URL
`https` retourne une erreur résultat `tls`.

Succès (y compris statut HTTP non-2xx) :

```
{"ok": true, "status": 200,
 "headers": {"content-type": "application/json", ...},
 "body": "octets binaires"}
```

- Statut : ligne `HTTP/1.0`/`HTTP/1.1` + code 3 chiffres 100..599 ;
  réponses `1xx` (sauf `101` → `unsupported`) ignorées jusqu'à la
  réponse finale. En-têtes : noms minuscules, valeurs trimées,
  doublons last-wins, obs-fold/noms invalides → `bad_response`.
- Corps : `HEAD`/204/304 → vide (même si `Content-Length` présent) ;
  `Transfer-Encoding: chunked` décodé (tailles hex, extensions `;…`
  ignorées, trailers consommés ≤ 8 Kio) ; sinon `Content-Length`
  strict (dupliqué conflictuel/invalide → `bad_response`) ; sinon
  lecture jusqu'à fermeture (EOF). `101` et TE non-chunked →
  `unsupported`. Pas de redirections, pas de SSE, pas de proxy.

Erreurs (Hash `{"ok": false, "error", "status", "detail"}` ; `status`
= code réponse si connu, sinon 0) : `bad_url`, `bad_method`,
`bad_header`, `resolve`, `connect`, `timeout`, `tls`, `io`,
`too_large`, `bad_response`, `unsupported`. `SP_ERR_TYPE` uniquement
pour les types d'arguments ; échec d'arène → `SP_ERR_OUT_OF_MEMORY`.
Comme `http_read_request`, bloquant/non coopératif avec
`--io=reactor`.

## 11. REGAL : mini-framework web « Rack-like » (CP-31)

Nouveau builtin String : `s.split(sep)` -> Array de String (séparateur
littéral 1+ octets, sans regex ; champs vides conservés ; `"".split(sep)`
-> `[]` ; sep vide -> `SP_ERR_UNSUPPORTED`).

Framework en pur NINA-78 (`examples/regal.rb`, spec complète :
`docs/regal_spec.md`) : une application REGAL est une
`class MonApp < RegalApp` implémentant `call(env) -> [status, headers,
body]` (headers = Array de paires, body = Array de String). `RegalServer`
spawne **un acteur (l'app elle-même) par connexion TCP** — les objets
ne passant pas entre acteurs (LIM-033), la classe app hérite de
`RegalApp#handle`. Démo : `examples/regal_app.rb` (concaténée à
`examples/regal.rb` par `tests/run_regal.sh`, pas de `require` en
NINA-78) — `sh tests/run_regal.sh` vérifie `/`, `/echo?x=1` et une 404.

## 12. Compilateur embarqué (CP-32)

`NINA-78 compile <script.rb> -o <executable>` génère `<out>.gen.c`
(source embarquée en littéral C échappé), le compile avec
`cc -std=c17 -O2 -Isrc <gen> ${NINA78_LIB:-<BUILD>/libNINA-78.a} -o <out> <LINK_LIBS>`
(build dir library and TLS/GFX link flags are baked in by the Makefile;
`NINA78_LIB` / `NINA78_LINK_LIBS` override them for custom builds)
et supprime le `.gen.c`. L'exécutable appelle `sp_run_source()`
(`src/embed.c`) — le même pipeline que le CLI, donc même comportement,
mêmes diagnostics, mêmes codes de sortie.

### 12.1 Contrats dans les exécutables compilés (CP-35)

Un binaire produit par `NINA-78 compile` démarre avec
`--contracts=off` (défaut) ; passer `--contracts=all` (ou
`--contracts=off`) en argument de l'exécutable change le mode.
L'interpréteur CLI garde `all` par défaut. Pour Stück (D13,
`docs/stuck_contracts.md`), les services compilés `stueck` et
`stueck-worker` doivent être lancés avec `--contracts=all` (dev, tests,
staging et production recommandée) ; les tests comparent les sorties
`--contracts=all` et `--contracts=off` et aucune fixture/gate n'utilise
`off` pour masquer un échec de contrat.

## 11. Graph natif C (CP-62)

Type `SP_VAL_GRAPH` en C (`src/graph.{h,c}`), style Glyphes-lite
(DISCOVERY.md §32). Un graphe est un pointeur mutable de l'arène :
**jamais copiable entre acteurs** (`SP_COPY_UNSUPPORTED`, LIM-063) —
il vit dans l'arène du superviseur, les acteurs y accèdent via les
builtins. Pas de suppression au MVP.

| Forme | Sémantique | Erreur |
|---|---|---|
| `Graph.new` | nouveau graphe vide | `SP_ERR_OUT_OF_MEMORY` (17) |
| `g.add_node(label, props)` | ajoute un nœud (label String, props Hash ou nil) → id (entier croissant) | `SP_ERR_TYPE` (7), `SP_ERR_OUT_OF_MEMORY` |
| `g.add_edge(src, dst, type, weight)` | arête orientée, `type` String, `weight` nombre ou nil (défaut 1.0) | `SP_ERR_INDEX` (10) si id inconnu, `SP_ERR_TYPE` |
| `g.node(id)` | Hash des propriétés du nœud | `SP_ERR_INDEX` |
| `g.neighbors(id)` | Array des ids voisins (ordre d'insertion) | `SP_ERR_INDEX` |
| `g.edges_from(id)` | Array de `[dst, type, weight]` | `SP_ERR_INDEX` |
| `g.bfs(start, max_depth)` | Array des ids en largeur (max_depth 0 = illimité) | `SP_ERR_INDEX` |
| `g.size` | Array `[nb_noeuds, nb_aretes]` | — |
| `g.save(path)` | sérialisation binaire (magic `NGB1`) → octets écrits | `SP_ERR_IO` (3), `SP_ERR_UNSUPPORTED` (5) si prop non scalaire |
| `Graph.load(path)` | charge un graphe sérialisé | `SP_ERR_IO` (3) si corrompu/tronqué |

Exemple : `tests/golden/core_graph_native.rb` (CRUD + BFS + save/load).

## 12. MasgPack : sérialisation binaire (CP-63)

Format MessagePack (little-endian) limité aux types NINA-78
(DISCOVERY.md §33). Le décimal COBOL est encodé en ext8 type `0x01`
(mantissa int64, exact). Graph/objet/classe/bloc : refusés.

| Forme | Sémantique | Erreur |
|---|---|---|
| `MasgPack.pack(v)` | valeur -> String d'octets binaires | `SP_ERR_UNSUPPORTED` (5) type interdit, `SP_ERR_LIMIT` (16) profondeur/taille, `SP_ERR_OUT_OF_MEMORY` (17) |
| `MasgPack.unpack(s)` | octets -> valeur | `SP_ERR_IO` (3) buffer tronqué/tag inconnu, `SP_ERR_TYPE` (7) |

Persistance : `write_file("x.mp", MasgPack.pack(v))` +
`MasgPack.unpack(read_file("x.mp"))`. Exemple :
`tests/golden/core_masgpack.rb`.

## 13. Property : persistance clé-valeur façon PStore (CP-64)

Store clé-valeur (clés String) persisté dans un fichier `PRP1` +
MasgPack (CP-63) — façon `PStore` de Ruby (DISCOVERY.md §34). Un seul
acteur propriétaire par fichier ; non copiable entre arènes.

| Forme | Sémantique | Erreur |
|---|---|---|
| `Property.new(path)` | ouvre ou crée le store (fichier absent = vide) | `SP_ERR_IO` (3) fichier corrompu |
| `p["k"]` | valeur ou nil si absent | `SP_ERR_TYPE` (7) clé non String |
| `p["k"] = v` | écrit + **save automatique** | `SP_ERR_UNSUPPORTED` (5) valeur non sérialisable |
| `p.fetch("k")` | valeur | `SP_ERR_NAME` (8) clé absente |
| `p.has_key("k")` | bool | `SP_ERR_TYPE` (7) |
| `p.delete("k")` | valeur supprimée + save auto | `SP_ERR_NAME` (8) clé absente |
| `p.keys` | Array des clés (ordre d'insertion) | — |
| `p.size` | nombre de paires | — |
| `p.save` | réécriture atomique (tmp + rename) -> true | `SP_ERR_IO` (3) |
| `p.transaction { \|t\| ... }` | bloc avec `t = p`, save si succès, aucun save si exception | AST uniquement (LIM-065) |
| `Property.update(path) { \|file\| ... }` | exécute le bloc dans un **acteur dédié** (message = chemin) : `p = Property.new(file)` dans le bloc, save, puis l'arène de l'acteur est libérée (GC après écriture) | AST uniquement, exige Actor (LIM-065) |

Exemples : `tests/golden/core_property.rb`, `tests/property_transaction.rb`,
`tests/errors/property_corrupt.rb`.

## 14. Hosted `Bytes` and GFX (graphics milestone)

`Bytes.new(length)` crée un buffer mutable à longueur fixe, alloué dans
l'arène. `bytes.length`/`bytes.size` retournent sa longueur ; `bytes[i]` et
`bytes[i] = value` sont vérifiés (index et octet `0..255`). Les valeurs `Bytes`
et les sessions GFX sont comparées par identité et ne sont pas sérialisables
MasgPack.

La bibliothèque `lib/gfx.nina` se charge avec `require "lib/gfx.nina"` et
fournit `GFXSurface`, `GFXGeometry`, `GFXEventQueue`, `GFXPacer`, `GFXFont` et
`GFX`. Le cycle de session est `screen = GFX.new(w, h)`, puis les méthodes
d'instance `open`, `present`, `poll`, `now`, `sleep` et `close`.

Les sept bindings `gfx_open`, `gfx_present`, `gfx_poll`, `gfx_now_ns`,
`gfx_sleep_ns`, `gfx_close` et `gfx_error` sont des adaptations des sept
opérations C `NINA_GFX_*`, pas une FFI générale. Les formes exactes des
tableaux, formats RGB565/RGBA8888, drapeaux et événements sont documentés dans
`docs/graphics.md`.

`value_type(value)` retourne un nom de type stable (`array`, `string`,
`integer`, `boolean`, `bytes`, `gfx_session`, etc.) pour la validation pure
NINA des événements. `ord(string)` retourne le code entier d'une chaîne
d'exactement un octet ; il est utilisé par le rendu de glyphes, car
`String#[]` en AST/bytecode retourne une chaîne d'un octet. Les limites du
backend headless et les non-claims macOS/Tab5/cible sont dans
`docs/graphics.md` et `docs/limitations.md`.

### Opérations de surface natives (NeXS31 v0.19)

Dix builtins supplémentaires sans récepteur permettent aux bibliothèques
`lib/gfx.nina`, `lib/nexs31.nina` et `lib/nexs31_assets.nina` de sortir les
boucles pixel par pixel de NINA. Ils ne changent pas les sept opérations
`NINA_GFX_*` : sur l'hôte ils sont implémentés en C dans `src/surface.c`
(aucune allocation) ; sur la VM `.nbc` RV32 ils appellent les noyaux
assembleur `rv32_fill_rect`, `rv32_fill_rect_blend`, `rv32_fill_rgb565`,
`rv32_blit_rgba`, `rv32_blit_rgb565` et `rv32_raster_poly` (`rv32_ref_*` sur
le build hôte de référence), avec les mêmes sémantiques que les boucles NINA
d'origine.

| Builtin | Effet |
|---|---|
| `surface_fill_rgba(bytes, stride, width, height, x, y, w, h, r, g, b, a)` | remplit un rectangle RGBA8888 opaque (octets `r,g,b,a` écrits tels quels) ; `false` si la géométrie est invalide |
| `surface_rect_rgba(bytes, stride, width, height, x, y, w, h, r, g, b, a)` | remplit un rectangle RGBA8888 clippé avec le composite source-over de `NXBitmap#put` (`a == 0` no-op, `a >= 255` écrit `r,g,b,255`, `da == 0` copie `r,g,b,a`, sinon `out_a = (a*255 + da*(255-a))/255` et mélange RGB avec dénominateur `out_a*255`, puis écrit `out_a`) ; noyau cible `rv32_fill_rect_blend` ; appelé par `NXAsset#raster_rect` pour `0 < a < 255` |
| `surface_fill_rgb565(bytes, stride, width, height, x, y, w, h, r, g, b, a)` | remplit un rectangle RGB565 (pixel `(r>>3)<<11 \| (g>>2)<<5 \| (b>>3)` stocké little-endian ; `a` ignoré, comme `GFXSurface#fill_rect` bpp 2) ; `false` si la géométrie est invalide |
| `surface_blit_rgba(dst_bytes, dst_stride, dst_width, dst_height, clip_x, clip_y, clip_w, clip_h, src_bytes, src_width, src_height, x, y, scale)` | copie un bitmap RGBA8888 vers une surface RGBA8888, échelle entière, clip, source-over (alpha destination conservé), `sa == 0` ignoré |
| `surface_blit_rgb565(...)` | même signature que `surface_blit_rgba` ; packe les pixels `sa > 0` en RGB565 little-endian sans mélange alpha |
| `surface_text_rgba(bytes, stride, width, height, clip_x, clip_y, clip_w, clip_h, x, y, text, font_data, scale, r, g, b, a)` | dessine du texte ASCII avec les glyphes 5×7 encodés dans `font_data` (665 octets, 95 glyphes `'0'..'O'` = masques 0..31), avance `6*scale`, blocs `scale×scale` clippés, octets `r,g,b,a` écrits tels quels (pas de mélange alpha) ; appelé par `NXCanvas#text` sur surface RGBA8888 |
| `surface_text_rgb565(bytes, stride, width, height, clip_x, clip_y, clip_w, clip_h, x, y, text, font_data, scale, r, g, b, a)` | même dessin de texte dans une surface RGB565 little-endian (pixel `(r>>3)<<11 \| (g>>2)<<5 \| (b>>3)`, `a` ignoré) ; appelé par `NXCanvas#text` sur surface bpp 2 |
| `surface_raster_poly(bytes, width, height, xs, ys, r, g, b, a)` | remplit un polygone even-odd par scanlines (échantillonnage centre pixel, points fixes 1/1024, division plancher Ruby, composite source-over) dans un bitmap RGBA8888 serré `width*height*4` ; 3 à 64 sommets (limite `|coords| ≤ 256` sur cible RV32) |
| `surface_text_cells_rgba(bytes, stride, width, height, x, y, text, font_data, cell_width, cell_height, r, g, b, a)` | rend `text` (une ligne ASCII, sans retour à la ligne) avec les cellules `cell_width×cell_height` de `GFXFont#draw` : glyphe 5×7 de `font_data` (665 octets), pixel allumé en `(x + i*cell_width + col*cell_width/5, y + row*cell_height/7)` écrit brut `r,g,b,a` (pas de mélange), clippé aux bornes de la surface ; appelé par `GFXFont#draw` sur surface RGBA8888 |
| `surface_text_cells_rgb565(bytes, stride, width, height, x, y, text, font_data, cell_width, cell_height, r, g, b, a)` | même rendu de cellules dans une surface RGB565 little-endian (pixel `(r>>3)<<11 \| (g>>2)<<5 \| (b>>3)`, `a` ignoré) ; appelé par `GFXFont#draw` sur surface bpp 2 |

Ces builtins lèvent `SP_ERR_TYPE` sur un argument mal typé et
`SP_ERR_LIMIT` pour un nombre de sommets hors 3..64 ou un `font_data` de
moins de 665 octets. `GFXSurface#fill_rect` utilise `surface_fill_rgba`
(bpp 4) ou `surface_fill_rgb565` (bpp 2), `NXCanvas#draw_bitmap` utilise
`surface_blit_rgba`/`surface_blit_rgb565`, `NXAsset#raster_poly` utilise
`surface_raster_poly`, `NXCanvas#text` utilise `surface_text_rgba` (bpp 4) ou
`surface_text_rgb565` (bpp 2) via `GFXFont#data`, `GFXFont#draw` utilise
`surface_text_cells_rgba`/`surface_text_cells_rgb565` pour son chemin rapide
ligne simple et par caractère (repli sur la boucle NINA `glyph` sinon), et
`NXAsset#raster_rect` utilise `surface_fill_rgba` pour les rectangles opaques
(`a >= 255`) ou `surface_rect_rgba` pour `0 < a < 255` (plus de boucle pixel
NINA). Le chemin présent RV32 est décrit dans `docs/rv32_target.md`.

### Adaptateur Mach hôte (transport NeXS31)

Huit builtins sans récepteur exposent un sous-ensemble Mach en mémoire
(`src/mach.h`, pools statiques, aucune allocation hors arène) :

| Builtin | Effet |
|---|---|
| `mach_port_allocate()` | alloue un droit de réception, retourne son nom entier ou `-1` |
| `mach_port_destroy(port)` | détruit le droit de réception (`false` si des droits d'envoi sont encore détenus), vide la file et retire les services |
| `mach_port_bootstrap_register(name, port)` | enregistre `name` (1..47 octets, sans NUL) → `port` ; `false` si doublon/table pleine |
| `mach_port_bootstrap_lookup(name)` | acquiert un droit d'envoi sur le port du service, ou `-1` |
| `mach_port_deallocate(port)` | relâche un droit d'envoi |
| `mach_msg_send(port, bytes)` | copie `bytes` (≤ 1024 octets, sinon `SP_ERR_LIMIT`) dans la file FIFO du port ; `false` si port mort/file pleine |
| `mach_msg_receive(port)` | retire le plus ancien message et retourne un `Bytes`, ou `nil` si vide |
| `mach_msg_pending(port)` | nombre de messages en attente |

Capacités fixes de l'adaptateur hôte : 16 ports, 16 services, 64 messages
(32 par port). Les noms de ports sont des entiers recyclés après destruction
sans droit d'envoi résiduel. Le protocole typé de NeXS31 (codec de messages,
`NXClient`, `NXDesktop`) vit dans `lib/nexs31_wire.nina`,
`lib/nexs31_client.nina` et `lib/nexs31.nina` ; voir `docs/nexs31.md`.
