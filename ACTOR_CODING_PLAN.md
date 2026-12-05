# Plan de codage — Feature « Actor » (NINA-78)

Plan de la feature Actor décrite dans `DISCOVERY.md` §15 : concurrence par **mailboxes privées façon GCOS 8** (`MSG$CREATE_MAILBOX` / `MSG$SEND` / `MSG$RECEIVE`), zéro multithreading, zéro mémoire partagée. Le MVP CP-00…CP-14 reste gelé ; ce plan démarre à **CP-15** et ne modifie jamais le comportement MVP existant.

**Règle d’or :** un acteur = une VM + une arène privées. Les messages sont des **valeurs copiées en profondeur** dans l’arène de l’acteur destinataire — aucun pointeur partagé, aucun mutex, aucun flag de thread.

---

## 1. Sémantique cible (à geler en CP-15)

| Concept GCOS 8 | API du sous-ensemble NINA-78 | Implémentation C |
|---|---|---|
| `MSG$CREATE_MAILBOX` | `actor_spawn("NomClasse", "methode")` → handle (entier) | `SpActor` + `SpMailbox` bornée dans l’arène du superviseur |
| `MSG$SEND` | `actor_send(h, message)` | deep-copy de la valeur dans la mailbox de la cible |
| `MSG$RECEIVE` | `actor_receive()` (mailbox de l’acteur courant) | dépilement FIFO, un message à la fois |
| reply mailbox | `Actor.reply_to` / second arg de `spawn` | handle passé dans le message, comme adresse de retour |
| processus isolé | chaque acteur a sa propre `SpVm` + `SpArena` | `sp_actor_spawn` crée un `SpVm` neuf |
| scheduler | **coopératif déterministe** : un seul thread OS, drain round-robin des mailboxes | `sp_scheduler_run` dans `src/scheduler.c` |

Non-objectifs de la feature : threads OS, `fork`, mémoire partagée, communication par pointeur, ordonnancement parallèle. Tout acteur qui échoue (erreur runtime, OOM, limite de pas) **crashe seul** : son état est détruit, un message d’erreur est déposé dans la mailbox du superviseur, les autres acteurs continuent (« let it crash » + supervision minimale).

---

## 2. Vue d’ensemble des tickets

| ID | Ticket | Dépend de | Taille indicative |
|---|---|---|---:|
| CP-15 | Geler la sémantique Actor + grammaire/builtins + fixtures | — | 0,5 j |
| CP-16 | Mailbox bornée + registre des acteurs (superviseur) | CP-15 | 1 j |
| CP-17 | Cycle de vie acteur : spawn/destroy, VM+arène privées, crash isolé | CP-16 | 2 j |
| CP-18 | Deep-copy de valeurs entre arènes (sérialisation sûre) | CP-16 | 1,5 j |
| CP-19 | Scheduler coopératif déterministe + limites par acteur | CP-17, CP-18 | 2 j |
| CP-20 | Builtins `actor_spawn` / `actor_send` / `actor_receive` + évaluation dans l’acteur | CP-19 | 2 j |
| CP-21 | Tests (unit, safety, golden) + exemples + docs | CP-20 | 2 j |

---

## 3. Tickets d’implémentation

### CP-15 — Geler la sémantique Actor et les fixtures

**Objectif :** aucune ambiguïté avant le C.

**Fichiers :**
- `DISCOVERY.md` §15 (référence), `docs/grammar.md` §8 (extension Actor + codes 19/20), `docs/limitations.md` (LIM-030+, limites §2), `docs/contracts.md` §7 (contrats dans les acteurs)
- fixtures : `tests/golden/actor_*.rb` + `.stdout/.stderr/.status`

**Travail :**
1. Figer la syntaxe : `actor_spawn("NomClasse", "methode")` (méthode d’instance — pas de `def` top-level ni de bloc), `actor_send(h, value)`, `actor_receive()` ; le handle sert d’adresse de retour.
2. Figer les erreurs : mailbox pleine (`SP_ERR_MAILBOX_FULL`), acteur mort (`SP_ERR_ACTOR_DEAD`), `receive` sur acteur sans message disponible en fin de programme, dépassement du nombre max d’acteurs (`SP_ACTOR_MAX` dans `config.h`).
3. Fixtures : ping-pong 2 acteurs, chaîne de montage 3 acteurs (DAG), crash d’un acteur + notification superviseur, mailbox pleine, acteur orphelin en fin de run.

**Porte de sortie :** grammaire et codes d’erreur relus ; chaque fixture a son `.status` attendu.

---

### CP-16 — Mailbox bornée et registre des acteurs

**Objectif :** la structure `MSG$CREATE_MAILBOX` en C, sans allocation hors arène.

**Fichiers :**
- `src/mailbox.h`, `src/mailbox.c` (nouveaux)
- `src/config.h` (`SP_MAILBOX_CAP`, `SP_ACTOR_MAX`)
- `tests/unit/mailbox_test.c`

**Travail :**
1. `SpMailbox` : ring buffer borné de `SpValue` dans l’arène, `push`/`pop`/`is_full`/`is_empty`, compteur de messages déposés (pour les tests déterministes).
2. Registre superviseur : table bornée de `SpActor*` indexée par id (l’« adresse » de l’acteur, façon PID).
3. Toute allocation passe par l’arène du propriétaire ; `check-alloc` doit rester vert.

**Porte de sortie :** tests unitaires mailbox (push/pop/plein/vide/destroy idempotent) ; `make check-alloc` OK.

---

### CP-17 — Cycle de vie de l’acteur : spawn, VM privée, crash isolé

**Objectif :** `actor_spawn` crée un acteur = `SpVm` + `SpArena` neufs ; la destruction d’un acteur ne touche jamais aux autres.

**Fichiers :**
- `src/actor.h`, `src/actor.c` (nouveaux)
- `src/vm.h` (éventuel `sp_vm_create` exposé proprement)
- `tests/unit/actor_test.c`

**Travail :**
1. `SpActor` : id, `SpVm *vm` privé, `SpMailbox` d’entrée, état (`RUNNING`/`DEAD`), erreur de crash.
2. `sp_actor_spawn(supervisor, ast, program)` : crée la VM, charge le programme, enregistre l’acteur.
3. `sp_actor_destroy` : détruit VM + arène + mailbox, idempotent ; crash = destroy + message d’erreur vers le superviseur.
4. Aucun pointeur entre arènes d’acteurs différents (vérifié par test : deux acteurs, modification d’un array dans l’un, l’autre inchangé — après CP-18).

**Porte de sortie :** spawn/destroy/crash testés ; LSan propre sous `make test-asan`.

---

### CP-18 — Deep-copy de valeurs entre arènes

**Objectif :** `MSG$SEND` = transfert de valeur, jamais de pointeur partagé.

**Fichiers :**
- `src/value.c` / `src/value.h` (`sp_value_deep_copy(SpArena *dst, SpValue src)`)
- `tests/unit/value_copy_test.c`, `tests/safety/` (OOM pendant la copie)

**Travail :**
1. Copie récursive bornée (profondeur max `SP_COPY_DEPTH_MAX`) : nil/bool/int copiés tels quels ; string/array copié en profondeur dans l’arène destination ; objet → copie de classe + attributs (ou refus explicite avec diagnostic si non copiable — décision à prendre en CP-15).
2. Toute erreur (OOM, profondeur) avorte la copie **sans modifier la destination** et notifie l’expéditeur.
3. Test oracle : copie puis mutation de la source, la copie reste inchangée.

**Porte de sortie :** tests de copie + OOM-inject vert ; aucun `memcpy` de pointeur interne entre arènes.

---

### CP-19 — Scheduler coopératif déterministe

**Objectif :** un seul thread OS, les acteurs s’exécutent à tour de rôle quand leur mailbox n’est pas vide — jamais de parallélisme.

**Fichiers :**
- `src/scheduler.h`, `src/scheduler.c` (nouveaux)
- `src/config.h` (`SP_ACTOR_STEP_BUDGET` : pas d’évaluation max par tour)
- `tests/unit/scheduler_test.c`

**Travail :**
1. Boucle : tant qu’il existe un acteur `RUNNING` avec un message en attente, dépiler un message, exécuter le pas de l’acteur (budget de pas), round-robin sur les acteurs prêts.
2. Déterminisme total : ordre = ordre des ids, pas de hasard (pas de `rand`, pas de temps).
3. Limites : budget de pas par tour, nombre max de tours (`SP_SCHED_TURN_MAX`) → erreur `SP_ERR_STEP_LIMIT`, jamais de boucle infinie.
4. Fin de run : tous les acteurs `DEAD` ou toutes les mailboxes vides → arrêt propre, destroy de tout.

**Porte de sortie :** tests d’ordonnancement déterministe (deux exécutions → même sortie), step-limit, acteur bloqué sur `receive` avec mailbox vide en fin de programme.

---

### CP-20 — Builtins Actor et évaluation dans l’acteur

**Objectif :** brancher la sémantique gelée en CP-15 sur l’évaluateur.

**Fichiers :**
- `src/builtins.c`, `src/eval.c`, `src/vm.h`
- `tests/golden/actor_*.rb` (fixtures CP-15)

**Travail :**
1. `actor_spawn("NomClasse", "methode")` : spawn + dépose un message « start » dans la mailbox du nouvel acteur.
2. `actor_send(h, value)` : deep-copy (CP-18) + push dans la mailbox de la cible ; erreur si cible morte ou mailbox pleine.
3. `actor_receive()` : dépile le prochain message de la mailbox de l’acteur courant (dans le contexte d’exécution de l’acteur).
4. La méthode de `spawn` s’exécute dans la VM de l’acteur, avec contrats actifs (pré/post/invariant de l’acteur aussi).

**Porte de sortie :** toutes les fixtures golden actor passent ; `make test` vert.

---

### CP-21 — Tests, exemples et documentation

**Objectif :** la feature est couverte et documentée comme le MVP.

**Fichiers :**
- `tests/run_golden.sh` (ajout des fixtures actor), `tests/safety/actor_*` (OOM mailbox, step limit, acteur max)
- `examples/actor_demo.rb` (chaîne de montage 3 acteurs)
- `DISCOVERY.md` §15 (note d’implémentation), `docs/limitations.md` (LIM-030…), `DEVLOG.md`

**Travail :**
1. Safety : OOM pendant push/copie, `SP_ACTOR_MAX` atteint, mailbox pleine, crash mid-copy.
2. Exemple démo + README (section Actor courte).
3. DEVLOG : entrée CP-15…CP-21.

**Porte de sortie :** `make test` et `make test-asan` verts ; `make check-alloc` vert ; docs à jour.

---

## 4. Ordre de commits recommandé

```text
spec(actor): freeze actor/mailbox semantics and fixtures (CP-15)
feat(mailbox): bounded mailbox + actor registry (CP-16)
feat(actor): actor lifecycle with private VM/arena and isolated crash (CP-17)
feat(value): deep-copy values across arenas (CP-18)
feat(scheduler): deterministic cooperative scheduler with step budgets (CP-19)
feat(actor): actor_spawn / actor_send / actor_receive builtins (CP-20)
test(actor): unit, safety and golden coverage + demo + docs (CP-21)
```

Chaque commit contient son test et laisse `make test` vert.

---

## 5. Matrice de tests minimale

| Zone | Tests obligatoires |
|---|---|
| mailbox | push/pop FIFO, plein → `SP_ERR_MAILBOX_FULL`, vide, destroy idempotent, OOM au push |
| actor | spawn, destroy idempotent, crash isolé (les autres acteurs continuent), `SP_ACTOR_MAX`, VM/arène privées |
| deep-copy | string/array/objet copiés en profondeur, mutation source sans effet, OOM mid-copy, profondeur max |
| scheduler | déterminisme (2 runs → même sortie), round-robin, budget de pas, `SP_SCHED_TURN_MAX`, acteur bloqué en fin de run |
| builtins | `actor_spawn`, `actor_send` sur acteur mort, `actor_receive` vide, handle comme adresse de retour |
| golden | ping-pong, chaîne 3 acteurs, crash + notification superviseur, mailbox pleine |
| lifecycle | run complet détruit tous les acteurs (LSan propre) |

---

## 6. Risques et points de vigilance

1. **Fuite de pointeurs entre arènes** : toute valeur passée à `actor_send` doit être deep-copiée (CP-18) ; un test d’isolation (mutation source vs copie) est obligatoire.
2. **Boucle infinie du scheduler** : budgets de pas + tours max testés ; jamais de `while (true)` sans condition de sortie bornée.
3. **Crash mid-copy** : la copie avorte sans modifier la destination ; test OOM-inject.
4. **Déterminisme** : aucun appel à `rand`/temps dans le scheduler ; golden fixtures rejouées deux fois.
5. **check-alloc** : `mailbox.c`, `actor.c`, `scheduler.c` n’alloquent que via l’arène.
