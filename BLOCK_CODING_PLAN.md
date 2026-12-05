# Plan de codage — Feature « Blocs vivants » (NINA-78)

Plan de la feature décrite dans `DISCOVERY.md` §16 : rendre `{|i| p(i)}`
vraiment fonctionnel, avec `Array#each { |x| ... }` comme test standard,
**un acteur spawned par élément** (réutilisation de la feature Actor
CP-15…CP-21), plus un benchmark wall-clock 100 000 itérations `while`
vs 100 000 acteurs. Le MVP CP-00…CP-14 et la feature Actor restent gelés ;
ce plan démarre à **CP-22**.

**Règle d’or :** un bloc est une valeur pure (aucune capture de locales
englobantes) ; passé à un acteur, il ne manipule que son paramètre et ses
locales — jamais de mémoire partagée (DISCOVERY.md §15.3, §16.2).

---

## 1. Sémantique cible (gelée en CP-22, DISCOVERY.md §16.2)

| Concept | API NINA-78 | Implémentation C |
|---|---|---|
| Littéral de bloc | `{ |x| ... }`, `{ ... }` (zéro paramètre ; pas de `{||}` car `||` lexique en OR_OR) | `SP_NODE_BLOCK_LIT` (enfants : `PARAM*` + `BLOCK` corps) + `SpAstNode.block` pour les blocs attachés |
| Valeur bloc | `b = {|x| ...}` | `SP_VAL_BLOCK` -> `SpBlock { SpNodeId node }` (arène) |
| Appel local | `b.call(args)` | frame dédié dans la VM courante (`eval_block_call`) |
| Bloc attaché | `a.each { |x| ... }` | champ `block` du noeud `CALL`/`METHOD_CALL` |
| `Array#each` acteur-par-élément | un acteur-bloc par élément, message = élément (deep-copy) | `sp_actor_spawn_block` + `sp_eval_run_block` + drain par vagues dans `fn_each` |
| `\|x, i\|` | message = `[élément, index]` | `fn_each` construit le tableau message |
| Horloge (benchmark) | `clock_ms()` | `clock_gettime(CLOCK_MONOTONIC)`, hors golden |
| `p(...)` | alias de `puts(...)` | entrée table builtins + liste resolver |

Non-objectifs : captures de fermeture, `yield`, `&:sym`, blocs sur méthodes
utilisateur, parallélisme (un seul thread OS, scheduler coopératif §15).

---

## 2. Vue d’ensemble des tickets

| ID | Ticket | Dépend de | Taille indicative |
|---|---|---|---:|
| CP-22 | Geler la sémantique blocs + DISCOVERY §16 + plan | — | 0,5 j |
| CP-23 | Lexer `{` `}` `\|` + parser littéral/bloc attaché + AST | CP-22 | 1 j |
| CP-24 | Resolver : portée pure des blocs, règles in_block, noms builtins | CP-23 | 1,5 j |
| CP-25 | Valeur bloc, `call` local, `p`/`clock_ms`, plumbing bloc dans le ctx builtin | CP-24 | 1,5 j |
| CP-26 | Acteur-bloc (spawn_block, run_block) + `Array#each` acteur-par-élément + drain | CP-25 | 2 j |
| CP-27 | Tests (unit, safety, golden) + exemples (each_demo, bench_each) | CP-26 | 2 j |
| CP-28 | Docs finales + DEVLOG + mesure benchmark + `make test`/`test-asan`/`check-alloc` | CP-27 | 1 j |

---

## 3. Tickets d’implémentation

### CP-22 — Geler la sémantique et écrire le plan

**Fichiers :** `DISCOVERY.md` §16, `BLOCK_CODING_PLAN.md` (ce fichier).

**Porte de sortie :** sémantique §16.2 relue, sans ambiguïté (bloc pur,
`each` synchrone par vagues, erreurs figées).

---

### CP-23 — Lexer, parser, AST

**Fichiers :** `src/lexer.h/.c`, `src/parser.c`, `src/ast.h/.c`, `tests/unit/lexer_test.c`, `tests/unit/parser_test.c`.

**Travail :**
1. Lexer : nouveaux tokens `SP_TOK_LBRACE`, `SP_TOK_RBRACE`, `SP_TOK_PIPE` (`|` seul ; `||` reste `SP_TOK_OR_OR`) ; doc lexer.h mise à jour (ces caractères ne sont plus `SP_ERR_UNSUPPORTED`).
2. AST : nouveau kind `SP_NODE_BLOCK_LIT` (enfants : `PARAM*` puis un `BLOCK` corps) ; nouveau champ `SpAstNode.block` (`SP_NODE_INVALID` = pas de bloc attaché), initialisé dans `sp_ast_new` ; nom dans `sp_node_kind_name` + dump.
3. Parser : `parse_block_lit` en primaire (`{`, params optionnels entre `|`…`|`, corps jusqu’à `}` ; zéro paramètre = `{ ... }` car `{||` lexique en `||`) ; attachement d’un bloc de fin sur `CALL`/`METHOD_CALL` (`recv.m(args) {…}`, `recv.m {…}`, `m(args) {…}`, `m {…}`) ; `expect_terminator` accepte `SP_TOK_RBRACE`.

**Porte de sortie :** `a.each { |x| p(x) }` parse ; `--dump-ast` montre `block_lit` ; tests lexer/parser verts.

---

### CP-24 — Resolver : portées de blocs pures

**Fichiers :** `src/resolve.c`, `tests/unit/resolve_test.c`.

**Travail :**
1. `resolve_block_lit` : collecte les `PARAM` (unicité), collecte les locales **du corps uniquement** (`collect_assigned` ne descend plus dans un `BLOCK_LIT` imbriqué), scope enfant `{params, locales, local_offset = param_count}` ; le noeud `BLOCK_LIT` porte `op = param_count`, `ival = local_count`.
2. `walk_expr` : cas `SP_NODE_BLOCK_LIT` ; résolution du champ `block` des `CALL`/`METHOD_CALL`.
3. `walk_stmt`/`walk_block` : paramètre `in_block` — `return`/`break`/`next` interdits dans un bloc (`SP_ERR_RESOLVE`).
4. Noms builtins ajoutés à `is_builtin_name` : `p`, `clock_ms`.
5. Une référence à une locale englobante depuis un bloc -> `SP_ERR_NAME` (test).

**Porte de sortie :** tests resolver (bloc pur, doublon de paramètre, return dans bloc, bloc attaché résolu).

---

### CP-25 — Valeur bloc, `call` local, builtins `p`/`clock_ms`

**Fichiers :** `src/value.h/.c`, `src/eval.c`, `src/builtins.h/.c`, `tests/unit/value_test.c`, `tests/unit/eval_test.c`, `tests/unit/builtins_test.c`.

**Travail :**
1. `SP_VAL_BLOCK` + `SpBlock { uint32_t node }` (arène) + accesseur ; égalité par identité ; `puts` d’un bloc -> `SP_ERR_UNSUPPORTED` ; deep-copy d’un bloc -> `SP_COPY_UNSUPPORTED` (jamais de pointeur inter-arènes).
2. `eval_expr` cas `SP_NODE_BLOCK_LIT` -> valeur bloc.
3. `b.call(args)` dans `eval_method_call` (récepteur bloc) : `eval_block_call` — frame dédié (params puis locales), self repris, arité exacte, corps exécuté, valeur implicite retournée.
4. Plumbing : `SpBuiltinCtx` gagne `const SpAst *ast` + `SpNodeId block` ; `sp_builtin_dispatch` prend ces arguments ; `eval_call`/`eval_method_call` passent `n->block` ; bloc attaché hors `Array#each` -> `SP_ERR_UNSUPPORTED`.
5. Builtins : `p` (alias `puts`), `clock_ms` (`CLOCK_MONOTONIC`, ms int64).

**Porte de sortie :** `b = {|x| x + 1}; p(b.call(41))` affiche 42 ; arité `call` testée.

---

### CP-26 — Acteur-bloc et `Array#each` acteur-par-élément

**Fichiers :** `src/actor.h/.c`, `src/eval.h/.c`, `src/builtins.c`, `src/scheduler.c` (inchangé normalement), `tests/unit/actor_test.c`, `tests/unit/scheduler_test.c`.

**Travail :**
1. `SpActor` gagne `SpNodeId block_node` (`SP_NODE_INVALID` = mode méthode CP-20) ; `sp_actor_spawn_block(sys, opts, source_path, block_node)` (pas de message « start » : le premier message déposé est l’élément).
2. `sp_actor_step` : si `block_node != INVALID` -> `sp_eval_run_block(..., message)` (prépare la VM une fois, frame bloc, lie le paramètre : 1 param = message ; 2 params = message tableau `[élément, index]` ; 0 param = ignoré), sinon chemin CP-20.
3. `fn_each` : pour chaque élément, spawn acteur-bloc + deep-copy du message + push ; si le pool est plein, `sp_scheduler_run` (drain, vagues de `SP_ACTOR_MAX`) puis retry ; drain final avant retour ; retourne le récepteur. Crash -> diagnostic du premier crash propagé dans le diag appelant, `false`. `each` sans bloc -> `SP_ERR_UNSUPPORTED` ; bloc > 2 params -> `SP_ERR_ARITY`.
4. `examples/bench_each.rb` : 100 000 `while` vs 100 000 acteurs, `clock_ms()` autour.

**Porte de sortie :** `[1,2,3].each { |x| p(x) }` affiche 1/2/3 dans l’ordre, statut 0 ; crash d’acteur-bloc -> code du premier crash.

---

### CP-27 — Tests et exemples

**Fichiers :** `tests/blocks/*.rb` + `.expect` (wired dans `tests/run_golden.sh`), `tests/errors/arrays_each.rb` (message mis à jour), `tests/unit/*_test.c`, `tests/safety/actor_safety_test.c` (ajouts), `examples/each_demo.rb`, `examples/bench_each.rb`.

**Fixtures golden prévues :** each basique (`p(x)`), each `{|x,i|}`, each tableau vide, each retourne le récepteur, bloc valeur + `call`, `p` alias, bloc sur autre méthode -> `SP_ERR_UNSUPPORTED`, `each` sans bloc -> `SP_ERR_UNSUPPORTED`, référence à une locale englobante -> `SP_ERR_NAME`, return dans un bloc -> `SP_ERR_RESOLVE`, crash acteur-bloc (ex. division par zéro dans le bloc) -> code du crash, arité `call`.

**Porte de sortie :** `make test` vert, fixtures rejouées deux fois (déterminisme).

---

### CP-28 — Docs finales, benchmark, vérifications globales

**Fichiers :** `docs/grammar.md` §9 (+ mise à jour de l’exemple §6 « pas de blocs »), `docs/limitations.md` (LIM-036+), `docs/contracts.md` §8, `README.md`, `DEVLOG.md` (CP-22…CP-28 + mesures benchmark), `tests/README.md`.

**Travail :** docs à jour, mesure du benchmark consignée (DEVLOG), `make test`, `make test-asan`, `make check-alloc` tous verts.

**Porte de sortie :** revue complète `./docs/*` finale, suite complète verte.

---

## 4. Ordre de commits recommandé

```text
spec(blocks): freeze block semantics + actor-per-element each (CP-22)
feat(lexer): tokens { } | and block literal parsing (CP-23)
feat(resolve): pure block scopes (CP-24)
feat(eval): block values, Block#call, p/clock_ms builtins (CP-25)
feat(actor): block actors + Array#each spawning one actor per element (CP-26)
test(blocks): unit, safety, golden fixtures + demos (CP-27)
docs(blocks): grammar/limitations/README/DEVLOG + benchmark (CP-28)
```

---

## 5. Matrice de tests minimale

| Zone | Tests obligatoires |
|---|---|
| lexer/parser | `{ } \|` tokenisés, littéral de bloc, bloc attaché (4 formes), `}` terminateur, dump AST |
| resolver | bloc pur (locale englobante -> `SP_ERR_NAME`), doublon de param, return/break/next dans bloc refusés, `op`/`ival` du noeud |
| valeur | `SP_VAL_BLOCK`, égalité identité, deep-copy refusé, `puts` refusé |
| eval | `b.call(args)` (valeur, arité), bloc attaché hors each -> `SP_ERR_UNSUPPORTED` |
| acteur-bloc | spawn_block, run_block (0/1/2 params), crash isolé + propagation via `each` |
| each | ordre déterministe, tableau vide, récepteur retourné, vagues (`SP_ACTOR_MAX`), drain final, `\|x,i\|` |
| golden | les 10 fixtures CP-27, rejouées 2x |
| benchmark | `examples/bench_each.rb` exécuté, durées consignées (hors golden) |

---

## 6. Risques et points de vigilance

1. **100 000 acteurs** : mémoire bornée par les vagues (`SP_ACTOR_MAX` vivants max) ; chaque acteur re-lit/re-parse le source à son premier pas — c’est le coût mesuré par le benchmark, ne pas « optimiser » en partageant l’AST (ce serait de la mémoire partagée, interdit §15.3).
2. **Déterminisme** : `clock_ms` jamais en golden ; ordre `each` = ordre tableau (ids croissants, scheduler déterministe).
3. **Réentrance du scheduler** : `fn_each` draine depuis un builtin (éventuellement depuis un acteur) ; la mailbox de l’acteur courant est vide pendant son pas -> jamais réentré.
4. **Crash pendant `each`** : propager `first_crash_diag` dans le diag de l’appelant, sinon le code de sortie serait perdu.
5. **check-alloc** : aucune allocation hors arène dans les nouveaux chemins (`SpBlock`, messages `[elem, index]`).
