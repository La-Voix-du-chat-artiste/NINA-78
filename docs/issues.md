# Issues restantes et limitations attendues

**Portée :** revue finale de `DISCOVERY.md` et `CODING_PLAN.md`  
**État du projet :** implémentation C17 complète CP-00 à CP-13 ; ce registre décrit les lacunes de spécification tranchées, risques résiduels acceptés et limites volontaires. Les statuts ci-dessous reflètent l’état réel du code livré.
**Références :** `CODING_PLAN.md` reste la référence d’implémentation ; `docs/limitations.md` devra reprendre les limitations acceptées.

## 1. Synthèse de la revue

- **Aucun blocage architectural irréversible détecté** après les dernières corrections.
- Les points **P1 ci-dessous doivent être fermés pendant CP-00**, avant de considérer la grammaire et la sémantique gelées.
- Les différences avec CRuby et avec la sémantique Eiffel complète doivent être présentées comme des limites du MVP, jamais comme une compatibilité totale.
- Les protections C prévues réduisent fortement les risques mémoire, mais ne constituent pas une preuve formelle de sûreté.
- La conservation monotone de l’arène rend le MVP inadapté à un processus long jusqu’à l’ajout d’un GC.

### Légende

- **À fermer :** décision ou détail nécessaire avant/perdant le ticket indiqué.
- **Accepté :** divergence ou limitation volontaire du MVP à documenter et tester.
- **Résiduel :** risque qui ne disparaît pas complètement avec les règles prévues.

---

## 2. Points à fermer dans le plan

### ISS-001 — Cibles d’affectation et ordre d’évaluation incomplets

- **Priorité :** P1
- **Statut :** **tranchée en CP-00** — voir `docs/grammar.md` §3.
- **Décision retenue :** cibles limitées à locale, `@ivar` et `receiver[index]` avec `receiver` une chaîne d'accès finie (locale, `@ivar`, `self`, suffixée par `[i]`/`.name`) ; refus au parser sinon. Ordre d'évaluation : récepteur, index, puis valeur (`=`) ou lecture unique de l'élément puis valeur (`+=`/`-=`), bornes vérifiées avant toute écriture ; aucun écriture partielle en cas d'échec.
- **Tests attendus :** `tests/errors/assignment_bad_target.rb`, `tests/errors/assignment_result_target.rb` ; cibles avec effets observables et `a[i] += rhs` à couvrir en CP-06/CP-08.

### ISS-002 — Résolution d’une locale avant sa première affectation textuelle

- **Priorité :** P1
- **Statut :** **tranchée en CP-00** — voir `docs/grammar.md` §4.
- **Décision retenue :** identifiant nu = paramètre, sinon locale si affecté textuellement n'importe où dans la portée (slot initialisé à `nil`), sinon appel implicite à zéro argument, sinon `SP_ERR_NAME`. Une locale shadowe un appel homonyme ; paramètre et cible d'affectation homonymes sont refusés. Divergence CRuby enregistrée comme LIM-024.
- **Tests attendus :** lecture avant/affectation dans une branche non exécutée (`docs/grammar.md` §4), shadowing, slots indépendants entre méthodes — à couvrir en CP-07.

### ISS-003 — Vérité, erreurs et pureté exacte des contrats

- **Priorité :** P1
- **Statut :** **tranchée en CP-00** — voir `docs/contracts.md` §2.
- **Décision retenue :** vérité Ruby (`false`/`nil` échouent, tout le reste réussit). Une erreur pendant une clause **propage** avec son propre statut, elle n'est jamais convertie en échec de contrat. Liste blanche AST stricte et **sans allocation** : littéraux, `self`, paramètres, `@ivar`, `result` (dans `ensure`), `old(expr)` non imbriqué, opérateurs, et seuls appels `length`/`size`. `String#+` interdit dans les contrats car il alloue : aucun OOM possible pendant une clause.
- **Tests attendus :** `tests/contracts/contract_truthiness.rb`, `tests/contracts/contract_error_not_failure.rb`, `tests/errors/old_in_require.rb`, `tests/errors/result_in_invariant.rb` ; court-circuit OR/AND hérités à couvrir en CP-11/CP-12.

### ISS-004 — Représentation des captures `old` encore ambiguë

- **Priorité :** P2
- **Statut :** **tranchée en CP-00** (avant terme) — voir `docs/contracts.md` §3.
- **Décision retenue :** capture par occurrence syntaxique, indexée par le `NodeId` du nœud `OLD_REF`, jamais dédupliquée ; cache porté par la frame effective (récursion indépendante) ; captures évaluées avidement en ordre source après les préconditions ; postconditions héritées partagent le même cache.
- **Tests attendus :** `tests/contracts/old_capture.rb` ; deux `old(@x)` identiques, récursion, contrats parent/enfant — à couvrir en CP-11.

### ISS-005 — Classe sans `initialize` utilisateur

- **Priorité :** P2
- **Statut :** **tranchée en CP-09** (partiellement ; invariant en CP-12).
- **Constat :** CP-09 mentionne l’appel de `initialize`, mais ne fixe pas son absence. L’invariant après création doit s’appliquer aussi à la construction par défaut.
- **Décision retenue (CP-09) :** un `new` sans `initialize` utilisateur dans la chaîne accepte zéro argument, n'exécute aucun corps et retourne l'objet ; un argument non nul produit `SP_ERR_ARITY`. Testé (`sans initialize zero arg`, `sans initialize avec arg`). La vérification de l'invariant après création (avec ivars absentes lues comme `nil`) reste à câbler en CP-12.

### ISS-006 — Valeurs par défaut et sémantique des limites CLI

- **Priorité :** P2
- **Statut :** **partiellement tranchée en CP-01 et CP-03** — parsing CLI et limites de lecture figés.
- **Décision retenue (CLI) :** `sp_parse_size` (chiffres seuls, non vide, pas de signe, pas de dépassement de `SIZE_MAX`, sortie intacte en cas d'échec, testée) ; `--heap-bytes`/`--max-call-depth` exigent `>= 1` ; `--max-steps=0` = illimité (documenté dans `--help`) ; défauts dans `src/config.h` (64 MiB, 2048, 0). Le comptage exact d'un « pas » reste à figer en CP-08.
- **Décision retenue (CP-03, lecture de source) :** limite `SP_MAX_SOURCE_BYTES` = 16 MiB dans `src/config.h` → `SP_ERR_LIMIT` (16) ; fichier absent/illisible/répertoire/erreur de lecture → `SP_ERR_USAGE` (2), conformément à la table gelée de `docs/grammar.md` §6 ; budget d'arène épuisé pendant la lecture → `SP_ERR_OUT_OF_MEMORY` (17) ; fichier vide accepté (`source_len == 0`). Testé par `tests/safety/oom_test.c`.
- **Tests attendus :** couverts par `tests/unit/vm_test.c` et `tests/run_golden.sh` (zéro, un, négatif, dépassement, parasites) ; interruption déterministe au Nième pas en CP-08.

### ISS-007 — Lexing exact des labels et des identifiants

- **Priorité :** P2
- **Statut :** à fermer en CP-00/CP-05.
- **Constat :** `require positive_amount: expr` doit se distinguer sans ambiguïté d’un identifiant suivi d’un deux-points. Le caractère ASCII admis dans les noms, les noms réservés et les suffixes Ruby (`?`, `!`, `=`) ne sont pas explicitement interdits/listés.
- **Décision attendue :** définir un label comme `METHOD_NAME ":"` dans le prologue de contrat seulement, préciser si des espaces avant `:` sont permis, restreindre les identifiants à l’ASCII documenté et refuser explicitement les suffixes non supportés.
- **Tests attendus :** nom réservé comme variable/méthode/label, colonne collée ou espacée, UTF-8 dans identifiant, nom avec `?`/`!`/`=`, label vide ou dupliqué.

### ISS-008 — Bytes acceptés dans les chaînes source

- **Priorité :** P2
- **Statut :** à fermer en CP-00/CP-05.
- **Constat :** les chaînes sont dites UTF-8/ASCII, mais aucune règle ne dit si une séquence UTF-8 invalide doit être rejetée ou simplement traitée comme bytes. `String#length` est en bytes, pas nécessairement en caractères.
- **Décision attendue :** choisir validation UTF-8 stricte ou modèle byte-string non validé. La seconde est plus simple pour le MVP mais ne doit pas être présentée comme un support Unicode.
- **Tests attendus :** UTF-8 valide multi-octets, séquence invalide, byte `0x80`, NUL échappé, NUL brut refusé et taille en bytes.

### ISS-009 — Contrat exact de `puts`, `print` et des erreurs d’écriture

- **Priorité :** P2
- **Statut :** à fermer en CP-00/CP-08/CP-10.
- **Constat :** les types acceptés sont listés, mais pas leur représentation exacte ni les valeurs retournées. Un `fputs` ne convient pas à une chaîne contenant NUL ; ce point a été corrigé en faveur de `fwrite`.
- **Décision attendue :** une seule valeur par appel dans le MVP, retour `nil`, représentations documentées de nil/bool/int/string, ajout de newline seulement pour `puts`, et conversion d’une erreur éventuelle de flux en erreur runtime.
- **Tests attendus :** nil/true/false, négatifs, chaîne vide, NUL, longue chaîne, sortie pleine ou fermée si testable.

### ISS-010 — Forme exacte du littéral `INT64_MIN`

- **Priorité :** P2
- **Statut :** **tranchée (CP-02 + CP-06)** — primitive, règle de magnitude et pliage AST implémentés.
- **Décision retenue (CP-02) :** `sp_checked_magnitude_to_i64(mag, negative, out)` accepte `mag == 2^63` uniquement si `negative` (donne `INT64_MIN`), refuse `2^63` positif et toute magnitude supérieure. `sp_checked_parse_u64_magnitude` valide les chiffres seuls sans dépassement de `UINT64_MAX`. Testé par `tests/unit/checked_test.c` et `tests/safety/checked_boundaries.c`.
- **Décision retenue (CP-06, pliage AST) :** un littéral de magnitude `2^63` n'est légal que sous un moins unaire direct, parenthésage transparent accepté (`- 2^63`, `- ( 2^63 )`, parenthèses imbriquées) ; le parser le plie en constante `INT64_MIN` via un scan spéculatif avec restauration du lexer (aucun backtracking d'AST). Tout autre ancrage (littéral nu, membre d'opération, argument, index, cible) et la double négation `-- 2^63` produisent `SP_ERR_INTEGER_OVERFLOW` au parser. Testé par `tests/unit/parser_test.c` et les fixtures `int_literal_too_large` / `int64_min_negated`.

### ISS-012 — Représentation runtime des valeurs (CP-04)

- **Priorité :** P2
- **Statut :** **tranchée en CP-04** — implémentée dans `src/value.[ch]` et `src/object.[ch]`.
- **Décisions retenues :**
  - `SpValue` taguée (nil, bool, int64, string, array, object, class) ; accesseurs vérifiés, jamais d'accès au mauvais membre de l'union ; initialisation à zéro/nil, jamais de `memcmp`.
  - Vérité Ruby : seuls `nil` et `false` sont faux ; `0`, `""` et `[]` sont vrais (docs/contracts.md).
  - Égalité MVP : scalaires par valeur, chaînes par octets, tableaux/objets/classes par identité (LIM-008 confirmée, pas de récursion sur cycles).
  - Croissance contrôlée : doublement via `checked.h`, minimum `needed` si le doublement ne suffit pas, plafond dur (`SP_MAX_STRING_BYTES` 16 MiB, `SP_MAX_ARRAY_LEN` 4 194 304, `SP_MAX_INTERNED_NAMES` 65 536) ; échec propre sans écriture partielle ; l'ancien buffer reste dans l'arène (LIM-019).
  - Index Ruby (`-1` = dernier) via `sp_array_normalize_index` ; hors bornes → `SP_INDEX_OUT_OF_BOUNDS`, mappé sur `SP_ERR_INDEX` (IndexError) à l'évaluation ; `Array#[]=` hors bornes échoue sans trous remplis de `nil` (LIM-008).
  - `SpString` mutable **en interne** (construction contrôlée, `append` pour l'évaluateur) ; les chaînes vues par le programme Ruby restent immuables (LIM-007 inchangée).
  - Noms internés (`SpIntern`, ids stables `uint32_t`) pour ivars et classes ; ivar absente lue comme `nil`.
- **Tests :** `tests/unit/value_test.c`, `tests/unit/object_test.c`, `tests/safety/bounds_test.c` (bornes extrêmes `INT64_MIN/MAX`, OOM injecté, double destroy).

### ISS-011 — Durcissement et fuzzing dépendants de la plateforme

- **Priorité :** P2
- **Statut :** **traité en CP-13** — `make test-asan` (ASan/UBSan/LSan) vert ; `tests/run_fuzz.sh` détecte libFuzzer et sinon rejoue le corpus en déterministe sous sanitizers (plateforme sans `libclang_rt.fuzzer`) ; `make test-compilers` détecte un vrai GCC vs le shim Apple clang ; OOM injecté à chaque allocation (`safety_oom_inject`).
- **Constat :** LSan, libFuzzer, les options de sanitizer et les rapports de fuite varient selon GCC/Clang et le système. Une cible unique peut ne pas être portable, notamment sur macOS.
- **Décision attendue :** cibles optionnelles détectant les outils disponibles, test explicite de `ASAN_OPTIONS=detect_leaks=1` lorsque supporté, et alternative via compteurs d’arène. Le fuzzer d’AST doit préciser s’il construit des AST par générateur, par mutation de sources ou les deux.
- **Tests attendus :** build de chaque cible outil présent/absent, petit corpus reproductible, campagne bornée en CI, campagne prolongée manuelle séparée.

### ISS-013 — Décisions parser de CP-06 hors EBNF écrite

- **Priorité :** P1
- **Statut :** **tranchée en CP-06** — implémentée dans `src/parser.c`, testée par `tests/unit/parser_test.c`.
- **Décisions retenues :**
  1. `and`, `or`, `not` : mots réservés **sans production** (hors EBNF gelée) → `SP_ERR_SYNTAX` « mot réservé sans production », comme `super`. Divergence Ruby enregistrée en LIM-027 ; révision possible via E-021 (`enhancement.md`).
  2. Clauses de contrat : les `require`/`ensure` sont acceptés **entrelacés avec le corps** et l'expression d'une clause peut commencer **à la ligne suivante** du mot-clé ou du label — l'exemple de référence `examples/account.rb` (gelé en CP-00) impose les deux. L'ordre source est conservé dans l'AST ; le resolver (CP-07) contrôle le contexte (`old`/`result` interdits dans `require`/`invariant`, etc.). `invariant` reste réservé au corps de classe.
  3. `class` après une instruction exécutable : `SP_ERR_SYNTAX` au parser (les classes précèdent tout code exécutable, `docs/grammar.md` §2) ; les doublons/parents restent du resolver (CP-07).
  4. Parenthèses transparentes : `(e)` produit le noeud de `e`, mais le noeud est marqué et jamais cible d'affectation (`(x) = 1` → `SP_ERR_SYNTAX`, `docs/grammar.md` §3).
  5. `--dump-ast` imprime l'AST sur stdout (kind, annotation, `@ligne:col`) et sort 0 après un parsing réussi ; aucune exécution avant CP-08.
  6. Limites : `SP_MAX_NODES` 65 536 noeuds et `SP_MAX_SYNTAX_DEPTH` 512 → `SP_ERR_LIMIT` (jamais de stack overflow ; profondeur testée à 600 parenthèses imbriquées).
  7. `super` est réservé sans production (`docs/grammar.md` §7) mais n'a **pas** de token dédié dans l'enum du lexer (gelé en CP-05) : le parser le refuse dans les cinq positions de nom (expression, `def`, paramètre, label de contrat, appel pointé). Comportement voulu par §7 (aucune nouvelle limitation) ; §1 de `docs/grammar.md` a été complété pour lever l'incohérence documentaire.
  8. Spans : chaque noeud porte `(offset, len)` **hors terminateur** (le newline/EOF final n'est pas inclus) et `line/col` 1-based ; `sp_ast_dump` tronque à `SP_MAX_SYNTAX_DEPTH` les AST plus profonds (chaîne binaire longue) au lieu de récurser sans borne. La profondeur d'AST n'est autrement pas bornée : l'évaluateur devra la garder (E-025, P1/CP-08).
  9. Orchestration : `main.c` inclut `ast.h`/`parser.h` (dérogation temporaire à `CODING_PLAN.md` §3) ; déplacement derrière `vm.h` prévu par E-022 (P2/CP-07).
- **Revue CP-06 :** deux défauts bloquants trouvés et corrigés — refus des programmes multi-classes (scan de l'AST au lieu d'un drapeau `saw_exec`) et acceptation de `super`. Détail complet dans `enhancement.md` (« Issues de la revue CP-06 »).
- **Non-décisions (restent au resolver, CP-07) :** contextes de `old`/`result`/`return`/`break`/`next`, doublons de classes/méthodes, parents, pureté des contrats. Les fixtures `old_in_require`, `result_in_invariant`, `return_top_level`, `break_outside_loop`, `class_reopen`, `method_duplicate`, `parent_after_child`, `require_file_load`, `unsupported_eval` s'attendent donc encore à leurs codes CP-07 et ne sont pas câblées dans le gate CP-06.

---

### ISS-014 — Décisions resolver de CP-07 hors règles écrites

- **Priorité :** P1
- **Statut :** **tranchée en CP-07** — implémentée dans `src/resolve.c`,
  testée par `tests/unit/resolve_test.c`.
- **Décisions retenues :**
  1. Parent inconnu ou défini après l'enfant : `SP_ERR_RESOLVE` (la
     fixture gelée `parent_after_child` attend 6) — une déclaration de
     classe mal formée est une erreur de résolution, pas une référence.
     Un `CLASS_REF` inconnu dans une *expression* (`Z.new`) reste
     `SP_ERR_NAME` (ISS-002/LIM-024).
  2. `require "fichier"` : **CLOS en CP-74** — la forme Ruby de
     chargement de fichier est désormais supportée (require-once,
     AST + bytecode, DISCOVERY §41) ; la fixture `require_file_load`
     n'est plus une erreur.
  3. Appels sans récepteur (`f(...)` avec parenthèses) : vérifiés
     statiquement comme les bare names (ISS-002) — le nom doit exister
     dans la chaîne de la classe propriétaire, ou être un builtin.
     Liste builtin minimale en CP-07 : `puts`, `print` (complétée en
     CP-10) ; au premier niveau, self n'a aucune méthode utilisateur,
     donc `eval("...")` -> `SP_ERR_NAME` (fixture `unsupported_eval`).
  4. Références avant entre méthodes de la même classe autorisées
     (helper défini plus bas, Ruby) : les noms de méthodes sont
     pré-enregistrés (placeholders) avant la résolution des corps ;
     l'arité vérifiée pour les redéfinitions est celle des classes
     ancêtres, complètes à ce stade.
  5. Redéfinition héritant de contrats : la **première définition
     ancêtre qui porte** des `require`/`ensure` (même au-delà d'une
     redéfinition intermédiaire sans contrat) impose son arité
     positionnelle (`SP_ERR_RESOLVE`) ; sans aucun contrat dans la
     chaîne, l'arité est libre. (Corrigé en revue CP-07 : la version
     initiale ne regardait que l'ancêtre le plus proche et laissait
     passer `D.f(n, m)` alors que `D` hérite des contrats de `A`.)
  6. Pureté des contrats : liste blanche **syntaxique** (AST). `+` est
     admis (addition d'entiers) ; `String#+` est indécidable
     statiquement (même AST que `1 + 1`) — son rejet est du ressort du
     typage dynamique de l'évaluateur (CP-08/CP-11, LIM-011).
  7. Fixtures CP-00 « squelettes » mises en conformité avec la grammaire
     gelée (méthodes dans les classes uniquement, une expression par
     clause) : `old_in_require`, `old_of_result` et les neuf fixtures
     `tests/contracts/*.rb` concernées ; attendus inchangés.

---

## 3. Limitations volontaires à documenter et tester

| ID | Domaine | Limitation acceptée du MVP |
|---|---|---|
| LIM-001 | Compatibilité Ruby | Le langage est un petit sous-ensemble du Ruby accepté par Spinel, pas CRuby et pas la totalité de Spinel. Toute construction absente de la grammaire est refusée. |
| LIM-002 | Méta-programmation | Pas de `eval`, `send`, `method_missing`, `define_method`, blocs, lambdas, modules, mixins, `super`, threads, fibres ou FFI. |
| LIM-003 | Bibliothèque standard | Pas de Hash, Symbol, Float, Range, Regexp, Bigint, encodage Ruby, entrées fichiers, ARGV/ENV ni API complète Object/Kernel. |
| LIM-004 | Déclarations de classes | Classes seulement au niveau programme, avant le code exécutable ; parent déjà déclaré ; pas de réouverture, classe imbriquée ni méthode dupliquée. |
| LIM-005 | Identifiants | Sous-ensemble d’identifiants ASCII ; pas de syntaxe générale de méthodes avec `?`, `!`, `=` ou de mot réservé utilisé comme nom Ruby ordinaire. |
| LIM-006 | Entiers | `Integer` est limité à `int64_t`. Plus de wrap ni de Bignum implicite ; débordement, division par zéro et cas spéciaux `INT64_MIN` sont des erreurs. `INT64_MIN % -1` est traité comme erreur pour éviter l’UB C, même si le résultat mathématique serait zéro. |
| LIM-007 | Strings | Bytes à longueur explicite, immuables ; pas de sémantique Unicode complète. `length`/`size` et `==` travaillent sur les bytes. Le choix de validation UTF-8 reste ISS-008. |
| LIM-008 | Arrays | `==` compare l’identité, pas la structure. Les tableaux cycliques sont donc acceptés sans récursion d’égalité. `Array#[]=` au-delà de `length` échoue au lieu de remplir les trous avec `nil`. |
| LIM-009 | Contrats — syntaxe | `require`, `ensure` et `invariant` sont des extensions placées en prologue. `ensure` n’est pas le `ensure` Ruby de gestion d’exceptions. Le source n’est pas nécessairement valide dans CRuby. |
| LIM-010 | Contrats — Eiffel | Le modèle est inspiré d’Eiffel, pas une implémentation certifiée ECMA-367. Les `require else`/`ensure then` d’Eiffel ne sont pas repris : les clauses locales sont combinées automatiquement par OR/AND avec l’héritage. |
| LIM-011 | Pureté | Les assertions ne peuvent pas appeler une méthode utilisateur ou faire d’I/O ; cette restriction rend certaines spécifications impossibles à écrire. La liste exacte dépend de ISS-003. |
| LIM-012 | `old` superficiel | `old(@array)` conserve la référence et peut observer des mutations internes ; seule une expression telle que `old(@array.length)` capture une valeur scalaire historique. Aucune copie profonde. |
| LIM-013 | `old` et exceptions | Toutes les captures sont évaluées avidement après les préconditions et avant le corps ; une erreur de capture arrête donc immédiatement. Le mécanisme Eiffel plus fin d’exception associée reportée n’est pas implémenté. |
| LIM-014 | Sortie exceptionnelle | Les erreurs sont fatales au script. Postconditions et invariant de sortie ne sont pas évalués après un dépassement, la mémoire pleine ou une autre erreur du corps. Pas de rescue/retry. |
| LIM-015 | Frontières d’invariants | La frontière « aucune frame active avec le même `self` » est une approximation simple de l’observabilité. Elle ne reproduit pas le modèle complet Eiffel des features exportées et appels qualifiés. |
| LIM-016 | Visibilité | Pas de `public`/`private`/protected, sauf interdiction spéciale d’appeler `initialize` hors `new`. La règle Eiffel de bonne foi sur l’accessibilité des éléments de précondition n’est pas vérifiée. |
| LIM-017 | Modes de contrats | Seuls `all` et `off` sont prévus. `off` masque les violations fonctionnelles sans affaiblir les contrôles mémoire. Aucun mode `require`-only dans le MVP. |
| LIM-018 | Preuve des contrats | Les contrats sont des assertions runtime, pas une preuve statique. Un contrat trop faible, absent ou désactivé ne garantit rien ; un contrat exact ne prouve pas non plus terminaison ou absence d’autres erreurs. |
| LIM-019 | Arène monotone | Anciens buffers, objets temporaires et frames restent alloués jusqu’à `vm_destroy`. Une boucle qui alloue atteint le plafond même si aucun objet ne reste accessible Ruby. |
| LIM-020 | Durée de vie | Pas de REPL, serveur ou processus long supportés avant un GC précis. Le plafond mémoire transforme la saturation en erreur contrôlée ; ce n’est pas une solution de recyclage. |
| LIM-021 | Concurrence | Aucun support de concurrence Ruby ni promesse d’exécuter une même VM depuis plusieurs threads C. Des VMs séparées doivent rester indépendantes. |
| LIM-022 | Performance | Aucun objectif de rapidité proche de Spinel ou CRuby ; parcours AST, lookups symboliques et vérifications de contrats sont privilégiés pour leur simplicité. |
| LIM-023 | Sûreté formelle | La combinaison arène + bornes + arithmétique contrôlée + sanitizers n'est ni une preuve formelle de mémoire sûre ni une protection contre un compilateur, libc, noyau ou matériel compromis. |
| LIM-024 | Compatibilité Ruby — locales | Une locale lue avant sa première affectation *exécutée* vaut `nil` dès que l'affectation apparaît textuellement dans la portée ; CRuby lèverait `NameError` si l'affectation n'a jamais été vue. Décision ISS-002, `docs/grammar.md` §4. |
| LIM-025 | Limites lexer (CP-05) | Un token individuel est plafonné à 1 Mio (`SP_MAX_TOKEN_BYTES`) et un source à 4 194 304 tokens (`SP_MAX_TOKENS`) ; au-delà -> `SP_ERR_LIMIT`. Les chaînes décodées et magnitudes entières sont copiées dans l'arène (monotone) : un source rempli de chaînes consomme jusqu'à ~2× sa taille. La validation de la magnitude contre int64_t (cas unique INT64_MIN) appartient au parser, pas au lexer. |
| LIM-026 | Compatibilité Ruby — échappements | Seuls `\n`, `\t`, `\\`, `\"`, `\0` sont définis (grammaire gelée). CRuby interprète aussi `\NNN` octal : `"\01"` y vaut l'octet `0x01`, alors que NINA-78 produit NUL suivi de `'1'`. Divergence assumée, voir E-019 (`enhancement.md`) si la grammaire est révisée. |
| LIM-027 | Compatibilité Ruby — `and`/`or`/`not` | Mots réservés sans production dans la grammaire gelée : `x = 1 and 2` est refusé au parser (`SP_ERR_SYNTAX`) alors que CRuby l'accepte comme synonyme basse priorité de `&&`/`||`/`!`. Utiliser `&&`, `||`, `!`. Révision possible via E-021 (`enhancement.md`), décision ISS-013. |
| LIM-028 | Compatibilité Ruby — continuations de ligne | Une instruction ou une expression ne peut pas continuer sur la ligne suivante : `a +\n b`, `[1,\n 2]`, `f(\n 1\n)` sont refusés (`SP_ERR_SYNTAX`), alors que CRuby les accepte. La grammaire gelée termine toute instruction et toute clause à la fin de ligne (seule exception : l'expression d'une clause de contrat peut commencer à la ligne suivante, ISS-013). Révision possible via E-024. |
| LIM-029 | Profondeur d'expression à la résolution | Une expression dont la profondeur d'AST dépasse `SP_MAX_SYNTAX_DEPTH` (512) est refusée à la résolution avec `SP_ERR_LIMIT`, même si le parser l'a acceptée : les chaînes associatives gauches (`1 + 1 + …` de plus de ~512 termes) sont concernées, car l'AST est plus profond que le source. Aucune limite de ce type n'existait au parser (qui construit ces chaînes sans récursion). Le resolver est récursif et doit se protéger (E-025 s'applique à l'évaluateur). Révision possible via E-026 (parcours itératif). |

---

## 4. Risques d’implémentation résiduels à surveiller

| ID | Risque résiduel | Traitement minimal attendu |
|---|---|---|
| RSK-001 | Descente récursive et évaluateur AST peuvent épuiser la pile C avant une erreur logique, indépendamment du nombre de frames Ruby. | Profondeur syntaxique et AST bornée ; limites conservatrices testées avec grandes expressions/contrats ; éviter la récursion de destruction/dump non bornée. |
| RSK-002 | Une vérification manquée avant un opcode signé ou une opération de division peut produire un UB C au lieu d’une erreur Ruby. | Implémentation portable des wrappers puis intrinsics éventuels encapsulés ; mêmes tests aux limites sur GCC/Clang et release. |
| RSK-003 | `size_t`, `NodeId`, `ClassId` et sentinelle `UINT32_MAX` peuvent être mélangés ou tronqués. | Helpers de conversion, capacité `> UINT32_MAX - 1` refusée avant cast, tous les accès par ID contrôlés, tests de bornes synthétiques. |
| RSK-004 | La croissance de tableaux/ivars/AST peut invalider un pointeur intérieur même si l’objet propriétaire reste stable. | Ne jamais garder de pointeur intérieur à travers une allocation susceptible de croître ; utiliser IDs ou relire après croissance ; tests de déplacement simulés. |
| RSK-005 | La consommation d’arène doit inclure en-têtes, alignement et blocs de contrôle, sinon le plafond logique peut être dépassé au niveau système. | Arithmétique contrôlée sur le coût total réel, pas seulement la taille demandée ; compteurs visibles dans les tests. |
| RSK-006 | Une erreur lors du rendu du diagnostic ne doit ni masquer l’erreur initiale ni provoquer une nouvelle allocation/leak. | Message fixe borné, première erreur conservée, sortie sans heap, destruction ultérieure obligatoire. |
| RSK-007 | OOM, syntaxe, contrat, flux fermé ou limite de pas peuvent suivre des chemins de nettoyage différents. | VM/context owner central, un seul chemin final de `main`, fichiers fermés sur chaque branche, failpoints sur tous les prototypes. |
| RSK-008 | Les erreurs de court-circuit de contrat peuvent exécuter involontairement une clause pure mais coûteuse ou masquer le vrai label fautif. | Tests dédiés pour OR parent/enfant, AND parent/enfant et invariants, ainsi que le mode `off`. |
| RSK-009 | Les sanitizers et petits fuzzers ne couvrent pas tout l’espace d’entrée, et LeakSanitizer/outils peuvent être absents sur une plateforme. | Tests explicites aux limites + ASan/UBSan/LSan quand disponibles + corpus reproductible + campagne longue séparée. |
| RSK-010 | Les golden fixtures figées ne sont pas une comparaison dynamique systématique à CRuby ; une divergence accidentelle peut être enregistrée par erreur. | Revue manuelle des expected ; comparaison facultative à CRuby en développement ; ne jamais intégrer les divergences acceptées à l’oracle Ruby. |
| RSK-011 | Une future extension closures/exceptions/GC peut briser les hypothèses de propriété et de frontière d’invariants sans toucher le parser. | Refuser l’extension dans ce MVP ; rouvrir architecture et plan avant implémentation, comme la section 12 de `CODING_PLAN.md` l’impose. |

---

## 5. Corrections déjà appliquées lors de la revue finale

Les points suivants ne sont donc **pas** des issues ouvertes :

- `return valeur` est maintenant cohérent dans tout le plan : accepté dans `initialize`, ignoré par `new`, avec `result` interdit.
- Le lexer accepte la magnitude `2^63` uniquement pour permettre `INT64_MIN` ; il ne rejette plus ce cas par contradiction avec une limite `INT64_MAX`.
- La sortie des chaînes utilise `fwrite` avec longueur explicite et ne peut pas être tronquée par `fputs` sur NUL.
- Les ivars sont confirmées par instance, avec lookup par symbole ; elles ne sont plus décrites comme une table fixe partagée par classe.
- La frontière d’invariants est cohérentement décrite comme dynamique, et pas seulement comme un appel syntaxiquement explicite.
- Les contraintes EOF/CRLF, classes top-level et parenthèses optionnelles de `def` sont présentes dans la grammaire et les attendus de tests.

## 6. Critères de clôture du registre

### Avant CP-01

- [x] ISS-001 à ISS-003 sont tranchées dans `docs/grammar.md` et `docs/contracts.md` (fait en CP-00 ; ISS-004 également).
- [x] Les nouvelles règles ont des fixtures positives et négatives (`tests/contracts/`, `tests/errors/`).
- [x] Les choix sont reportés dans `DISCOVERY.md` si nécessaire (aucun divergent ; LIM-024 ajoutée au registre).

### Avant CP-05/CP-08

- [ ] ISS-004 à ISS-010 sont tranchées et portées par les tests des tickets correspondants.
- [ ] Les représentations CLI, entiers, bytes et I/O sont exactement documentées.

### Avant livraison du MVP

- [x] ISS-011 a une solution adaptée à chaque plateforme supportée.
- [x] Toutes les lignes LIM-001 à LIM-023 apparaissent sous une forme utilisable dans `docs/limitations.md` ou les sections Ruby/contrats/mémoire appropriées.
- [x] Les risques RSK-001 à RSK-011 ont chacun un test, une métrique ou une justification de résidu accepté (voir §4 risques et `enhancement.md`).
- [x] Aucune documentation ne revendique une compatibilité CRuby/Eiffel complète ou une preuve formelle de mémoire sûre (vérifié par grep : `docs/limitations.md` §3/§7, `README.md`).

### Avant usage longue durée

- [ ] Un GC précis est conçu, implémenté et stressé ; l’arène monotone seule reste un motif de rejet pour ce cas d’usage.

| LIM-047 | Bytecode (CP-37…43) | En mode bytecode, seuls les contrats DbC restent hors périmètre (`SP_ERR_UNSUPPORTED`) ; acteurs et blocs sont supportés. |
| LIM-048 | Fichiers statiques (CP-45) | `read_file` lit le fichier entier en mémoire arène à chaque appel — pas de streaming. |
| LIM-049 | Concurrence réseau (CP-46, honest caveat) | **NINA-78 reste mono-thread coopératif — un `tcp_read`/`tcp_write` bloquant à l'intérieur d'un acteur bloque tout le processus.** Pas de vrai parallélisme comme les threads OS de puma ; sur les gros payloads bruts, puma peut dépasser NINA-78 en débit (mesuré CP-45/46). Proposition : E-049 dans `enhancement.md`. |
| LIM-054 | Reacteur IO PoC (CP-53) | En mode `--io=reactor`, un yield IO re-joue le message entier de l'acteur (pas de continuation) — sûr uniquement si l'appel IO bloquant est le premier effet du bloc. |
| LIM-055 | Reacteur IO PoC (CP-53) | `Array#each` draine le scheduler en ligne : un acteur qui yield sur IO pendant ce drain bloque le script principal. |
| ISS-056 | Lexer (CP-55) | Un commentaire `#` à l'intérieur d'un bloc (`while`/`if`/méthode) provoque `SP_ERR_SYNTAX: expression attendue` — les commentaires ne sont sûrs qu'au niveau supérieur. |
| ISS-057 | REGAL (CP-56) | Un `Connection reset by peer` sur une connexion (ex. ab -c 10) crash l'acteur de connexion et propage au serveur via `actor_drain` — le serveur s'arrête. À isoler : crash acteur = fermer la connexion, pas tuer le serveur. |
| ISS-056 | FIXED (CP-56) | Lignes vides / commentaires dans un bloc : `parse_block_until` ignorait les NEWLINE entre instructions — corrigé (skip_newlines en tête de boucle). |
| ISS-057 | FIXED (CP-56) | `ECONNRESET`/`EPIPE` sur tcp_read/tcp_write = EOF (pas un crash) — le serveur REGAL survit à un reset client (ab -c 10 : 0 failed, 8 348 req/s). |
| ISS-058 | OPEN (CP-57) | Mode `--bytecode` : définir une classe puis appeler `Array#each` avec bloc segfault (139) — pré-existant (reproduit à HEAD sans CP-57) ; `each` sans classe et classe sans `each` passent. À investiguer dans bcvm (spawn acteur-bloc après OP_DEF_CLASS). |
| ISS-059 | FIXED (CP-71) | Boucle `actor_spawn` + `actor_send` + `actor_drain` : segfault (139) au-delà de ~450 itérations. Deux causes trouvées sous ASan/UBSan : (1) `sp_graph_ghist_append` écrivait `hdr[12]` dans un `unsigned char[12]` (header 13 o) — stack-buffer-overflow ; (2) use-after-free : le registry statique des graphes persistants (`g_reg`) gardait les `SpGraph*` des acteurs détruits, et `sp_graph_checkpoint_all` (fin de drain) checkpointait de la mémoire libérée — corrigé par `sp_graph_unregister_arena` appelé dans `sp_actor_destroy`. Repro : `sh tests/run_debug059.sh` (600 itérations, clean sous ASan). |
