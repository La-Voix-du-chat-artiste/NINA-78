# Plan de codage — Bytecode stack-machine (NINA-78, CP-37…)

Plan de la feature décrite dans `DISCOVERY.md` §22 et `docs/bytecode.md` :
remplacer l'embarquement de l'interpréteur (`NINA-78 compile` embarque la
source) par un **vrai bytecode stack-machine** : `NINA-78 compile --bytecode
app.rb -o app.nbc`, exécuté par `NINA-78 run app.nbc` (ou `ninavm`).

**Règle d'or :** le bytecode est une linéarisation de l'AST résolu ; la
sémantique d'exécution (valeurs, arithmétique checkée, contrats DbC,
acteurs, blocs purs) est **identique** à l'évaluateur AST — la golden
suite doit passer en mode bytecode sans modification des `.expect`.

---

## 1. Sémantique cible / format `.nbc`

| Élément | Format |
|---|---|
| Magic | `"NBC1"` + version u32 |
| Constantes | table : ints i64, chaînes (len+octets) |
| Noms | table de symboles (len+octets), indexés u32 |
| Code | tableau plat de u32 : opcode + opérandes inline (const/name/slot/jump) |
| Debug | table pc -> (line, col) pour les diagnostics |
| Classes/méthodes | opcodes `DEF_CLASS`/`DEF_METHOD` exécutés au chargement (comme l'AST) |

Opcodes (~40) : `PUSH_INT/STR/NIL/TRUE/FALSE/SELF`, `LOAD_LOCAL/STORE_LOCAL`,
`LOAD_IVAR/STORE_IVAR`, `ADD/SUB/MUL/DIV/MOD`, `LT/LE/GT/GE/EQ/NE`, `AND/OR`
(court-circuit via sauts), `NEG/NOT`, `JMP/JMP_IF_FALSE/JMP_IF_TRUE`,
`RETURN/BREAK/NEXT`, `POP`, `DUP`, `NEW`, `SEND name argc`, `SEND_BLOCK`,
`INDEX`, `ARRAY_LIT n`, `BLOCK_LIT`, `DEF_CLASS/DEF_METHOD`, contrats
(`PRE/POST/INVARIANT/OLD/RESULT` comme séquences d'opcodes ordinaires),
`ACTOR_SPAWN/SEND/RECEIVE/DRAIN`.

---

## 2. Tickets

| ID | Ticket | Dépend de | Taille |
|---|---|---|---:|
| CP-37 | Plan + gel sémantique + opcode set (ce fichier, `docs/bytecode.md`) | — | 0,5 j |
| CP-38 | `src/codegen.c/h` : AST résolu -> `SpBytecode` (code/consts/noms/lines) | CP-37 | 2 j |
| CP-39 | `src/bcvm.c/h` : interpréteur bytecode (pile valeurs, frames, appels, contrats, acteurs) réutilisant object/builtins/env/arena | CP-38 | 3 j |
| CP-40 | Sérialisation `.nbc` (write/read) + CLI `compile --bytecode` / `run` | CP-38 | 1 j |
| CP-41 | Tests : golden suite rejouée en mode bytecode + regal/bench sur `.nbc` | CP-39/40 | 2 j |
| CP-42 | Revue de code complète + docs finales + commit/push | CP-41 | 1 j |

---

## 3. Règles de conception

- **Zéro divergence sémantique** : bcvm réutilise `sp_frame_*`, `sp_object_*`,
  `sp_builtin_dispatch`, `sp_checked_*`, le scheduler acteurs ; seuls le
  dispatch d'instructions et la liaison contrats sont réécrits (mirroring
  `eval.c`).
- **Contrats** : compilés en opcodes ordinaires ; `old(expr)` capturé avant
  le corps dans un slot réservé, `result` = valeur de retour. Codes d'erreur
  identiques (`SP_ERR_PRECONDITION/POSTCONDITION/INVARIANT`).
- **Acteurs** : `actor_spawn("Classe","m")` exécute le bytecode de la méthode
  dans la VM acteur (équivalent bytecode de `sp_eval_run_actor`).
- check-alloc : aucune allocation hors arène (sauf coquille CLI main.c).
- Pas de JIT, pas de backend natif dans ce plan (CP-36 §3 : backend
  interchangeable plus tard).
