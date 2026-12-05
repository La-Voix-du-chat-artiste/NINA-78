# Sémantique des contrats — NINA-78 MVP

**Statut :** gelée à la fin de CP-00.
**Références :** `CODING_PLAN.md` §4.6, `docs/grammar.md`, `issues.md` (ISS-003, ISS-004 tranchées ici).

---

## 1. Les clauses

| Clause | Position | Échec | Héritage |
|---|---|---|---|
| `require [label:] expr` | prologue de méthode | `SP_ERR_PRECONDITION`, corps non exécuté | OR avec les `require` du parent (même position de paramètre) |
| `ensure [label:] expr` | prologue de méthode | `SP_ERR_POSTCONDITION` | AND avec les `ensure` du parent |
| `invariant [label:] expr` | corps de classe | `SP_ERR_INVARIANT` | AND parent → enfant, dans l'ordre de déclaration |

- `label` est optionnel ; sans label, le diagnostic utilise la position source.
- Les paramètres sont liés **par position** : une redéfinition héritant de contrats doit garder la même arité positionnelle (`SP_ERR_RESOLVE` sinon).
- `ensure` n'a **aucun** lien avec le `ensure` Ruby de gestion d'exceptions ; c'est une postcondition.

## 2. Vérité et erreurs dans une clause (ISS-003 — tranché)

### Vérité : vérité Ruby

Une clause réussit si son expression évalue à une valeur autre que `false` ou `nil`. `0`, `""` et `[]` sont **vrais**. Aucune exigence de booléen strict.

### Erreur ≠ échec

Une **erreur** pendant l'évaluation d'une clause (overflow, division par zéro, OOM, limite, index, type) n'est **pas** une clause fausse : elle **propage** avec son propre statut. Un contrat ne convertit jamais une erreur en échec de contrat.

- Court-circuit `||`/`&&` : une erreur dans l'opérande de droite court-circuité ne se produit pas.
- Héritage `require` en OR : on s'arrête au premier groupe vrai ; les clauses suivantes ne sont pas évaluées. `ensure` en AND : on s'arrête au premier faux ; l'invariant de sortie n'est pas évalué après un échec de postcondition.
- Une erreur dans un invariant n'en masque pas un autre déjà constaté : la première erreur gagne.

### Pures par construction : liste blanche AST exacte

Une expression de contrat est validée statiquement (resolver) contre cette liste ; tout autre nœud est refusé avec `SP_ERR_RESOLVE` :

- littéraux : `INTEGER`, `STRING`, `nil`, `true`, `false` ;
- `self`, paramètres, `@ivar` ;
- `result` (dans `ensure` seulement) ; `old(expr)` où `expr` est lui-même une expression de contrat autorisée (jamais `result`, jamais `old` imbriqué) ;
- opérateurs : `!`, `-` unaire, `+ - * / % == != < <= > >= && ||` ;
- appels autorisés : `length`, `size` sur une valeur de type String ou Array (zéro argument).

**Interdits :** toute méthode utilisateur, toute affectation, toute construction de tableau `[...]`, `String#+` (car il alloue — un contrat ne peut pas échouer par OOM), tout appel autre que `length`/`size`, tout accès à une locale, `break`/`next`/`return`.

Conséquence assumée : **aucune clause de contrat n'alloue**, donc `SP_ERR_OUT_OF_MEMORY` ne peut jamais survenir pendant une clause (voir `issues.md` LIM-011 pour la restriction d'expressivité).

## 3. Capture `old` (ISS-004 — tranché)

- Chaque occurrence syntaxique `old(expr)` dans une postcondition est une capture **individuelle**, indexée par le `NodeId` du nœud `OLD_REF`. Deux occurrences textuellement identiques sont deux captures distinctes, jamais dédupliquées.
- Les captures sont évaluées **avidement**, en ordre source, après les préconditions et avant le corps. La première erreur de capture arrête tout : le corps ne s'exécute pas.
- Le cache `old` est porté par la **frame effective** de l'appel ; un appel récursif possède son propre cache. Les postconditions héritées agrègent les captures de toutes les clauses (parent puis enfant) dans le même cache.
- Capture **superficielle** : `old(@array)` mémorise la référence ; les mutations internes sont visibles dans `ensure`. Capturer un scalaire (`old(@array.length)`) est la façon d'obtenir l'historique.
- Une capture n'est évaluée qu'une seule fois, même si la même occurrence apparaît dans plusieurs clauses composées (le `NodeId` est stable).

## 4. Frontières d'invariant

L'invariant est vérifié **uniquement** aux frontières observables, calculées dynamiquement :

- **Vérifié :** après `new`/`initialize` (jamais avant l'initialisation des `@ivars`) ; avant et après une méthode appelée depuis le programme ou depuis un autre objet.
- **Non vérifié :** appel implicite (`helper`) et `self.helper` depuis une méthode du même objet.

Règle opératoire : à l'entrée d'un appel de méthode, la VM parcourt la chaîne de frames ; si un frame actif porte le même `self`, l'appel est interne (pas d'enveloppe d'invariant). Sinon c'est une frontière : invariant **avant** la précondition, puis invariant **après** la postcondition. En cas de précondition fausse, l'invariant de sortie n'est pas re-évalué (l'objet n'a pas été touché).

- Un objet fraîchement créé mais dont `initialize` échoue n'est jamais observable : l'erreur est fatale au script (`issues.md` LIM-014).
- `initialize` n'est jamais appelable explicitement (`SP_ERR_UNSUPPORTED`).

## 5. Mode `off`

`--contracts=off` désactive l'évaluation des clauses `require`/`ensure`/`invariant` **et** les captures `old` associées. Aucun contrôle mémoire n'est affaibli. Le resolver valide quand même la syntaxe et la pureté des clauses (un contrat invalide reste une erreur statique, même désactivé).

## 6. Ce que les contrats ne garantissent pas

Voir `issues.md` LIM-010, LIM-014, LIM-018 : pas de `require else`/`ensure then` Eiffel, pas d'évaluation après sortie exceptionnelle, assertions runtime et non preuve statique.

---

## 7. Contrats et acteurs (extension Actor, CP-15+ — `ACTOR_CODING_PLAN.md`)

Chaque acteur possède sa propre VM : les contrats (`require`/`ensure`/`invariant`/`old`/`result`) y sont vérifiés **dans l'arène de l'acteur**, exactement comme dans le script principal, avec `--contracts=off` qui s'applique aussi aux acteurs.

- Une précondition/postcondition/invariant fausse **dans un acteur** est un crash d'acteur : l'acteur est détruit (VM + arène), un message d'erreur est déposé dans la mailbox du superviseur, les autres acteurs continuent (`docs/limitations.md` LIM-034).
- Les clauses de contrat restent pures (pas d'appel utilisateur, pas d'allocation) dans les acteurs comme ailleurs : un contrat ne peut pas envoyer de message (`actor_send`) ni recevoir (`actor_receive()`).
- `old(...)` capture dans la VM de l'acteur courant uniquement ; aucune capture ne traverse une mailbox (les messages sont des valeurs copiées, pas des références d'exécution).

---

## 8. Contrats et blocs (extension Blocs, CP-22+ — `BLOCK_CODING_PLAN.md`)

- Un **littéral de bloc est interdit dans une clause de contrat** : la liste blanche de pureté (§2) ne l'admet pas -> `SP_ERR_RESOLVE` (« construction interdite dans un contrat »).
- Un bloc ne peut contenir ni clause de contrat ni `result`/`old` : `return`/`break`/`next` y sont interdits (`SP_ERR_RESOLVE`, `docs/grammar.md` §9.2).
- Les contrats d'une méthode s'exécutent **avant/après le corps de la méthode**, pas autour de chaque exécution d'un bloc appelé depuis ce corps : `b.call(...)` (CP-25) n'ouvre aucune frontière de contrat. Un bloc exécuté dans un **acteur-bloc** (spawned par `Array#each`, CP-26) s'exécute dans la VM de l'acteur avec les contrats actifs de cette VM, mais le bloc lui-même ne porte aucun contrat.
- La pureté des blocs (aucune capture de locales englobantes, `DISCOVERY.md` §16.2) est vérifiée au resolver, indépendamment du mode `--contracts=off` : ce n'est pas un contrat, c'est une règle de portée.
