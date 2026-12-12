# ACTOR_GC_CODING_PLAN — GC pour acteurs uniquement (CP-57)

Source : `DISCOVERY.md` §26 (qui révise §24.6 après CP-51). Portée CP-57 =
**vrai GC sur l'arène privée de chaque acteur**, jamais sur l'arène
read-only du superviseur. CP-50 (métrique + seuil + crash propre) est déjà
livré et reste le filet de sécurité sous le GC.

## 0. Rappel des cinq options évaluées (§26.3)

| Option | Principe | Avantage | Inconvénient | Verdict |
|---|---|---|---|---|
| **1. Arène générationnelle jeune/vieille** | Messages/objets récents en arène jeune ; à chaque tour scheduler, survivants copiés en vieille, jeune vidée | Zéro marquage, prévisible, réutilise le deep-copy | Copie les persistants à chaque cycle | **Phase 2** |
| **2. Mark-sweep local (bitmap)** | Blocs d'arène taille fixe + freelist ; racines = pile + frames + mailbox ; sweep des non-marqués | Vrai GC, O(arène privée) | Nécessite de généraliser l'arène bump-pointer en allocateur par blocs | **Phase 3, si mesuré** |
| **3. Reference counting** | Compteur par objet, decref en sortie de scope | Incrémental, pas de pause | **Cycles non collectables** (acteur auto-référencé via ivars, graphes CP-49) | **Rejeté** |
| **4. Transfert de propriété one-shot** | Pour acteurs one-shot (`each`) : transférer le buffer message au lieu de deep-copy, rendu à la mort | Zéro copie sur le cas 100k acteurs | Ne traite pas les acteurs longévifs | **Phase 1** |
| **5. Statut quo + supervision** | Seuil `--actor-heap-bytes`, crash propre, restart superviseur (CP-50/CP-55) | Zéro coût, déjà en place | RSS croît linéairement entre restarts | **Filet de sécurité (déjà livré)** |

Pourquoi RC est rejeté : un acteur peut se référencer lui-même via ses
ivars, et les graphes CP-49 (hash de listes d'adjacence) peuvent contenir
des cycles intra-arène. Le RC pur laisserait ces cycles fuir
indéfiniment — pire qu'une arène monotone maîtrisée.

### 0.1 Arène générationnelle jeune/vieille (option 1, phase 2)

Chaque acteur possède deux arènes privées : **jeune** (toute allocation
récente : messages deep-copiés, objets créés à l'exécution) et **vieille**
(objets persistants). À chaque tour du scheduler, si l'arène jeune dépasse
`--actor-gc-bytes`, on copie dans la vieille tout ce qui est encore
référencé depuis les racines de l'acteur (pile VM, frames, registres,
mailbox), puis on vide la jeune. Aucun bit de marquage : la survie se
décide par simple copie, comme un deep-copy intra-arène. C'est le même
mécanisme que le deep-copy des messages (CP-18), donc éprouvé. Le coût
est la copie des persistants à chaque cycle — d'où la phase 3 si ce coût
domine.

### 0.2 Mark-sweep local par bitmap (option 2, phase 3)

L'arène privée passe d'un bump-pointer monotone à des blocs de taille
fixe avec freelist. Chaque bloc a un bit de marquage ; un cycle marque
depuis les racines (pile + frames + mailbox de l'acteur) puis sweep les
blocs non marqués. Vrai GC, coût O(arène privée), pause localisée à
l'acteur collecté (le scheduler coopératif entrelace les autres acteurs).
On n'y vient que si `actor_memory_used` montre que les persistants
dominent et que la copie de la phase 2 est le goulot.

### 0.3 Reference counting (option 3, rejeté)

Un compteur par objet, décrémenté en sortie de scope, libère dès que le
compteur tombe à zéro : incrémental, aucune pause. Mais un acteur peut
se référencer lui-même via ses ivars (`@self = self`), et un graphe
CP-49 peut boucler (nœud A → nœud B → nœud A). Ces cycles ont un compteur
> 0 forever et fuient indéfiniment. Il faudrait un cycle-collector
additionnel (mark-sweep de secours) — à ce stade, autant faire
 directement du mark-sweep local (option 2). **Rejeté.**

### 0.4 Transfert de propriété one-shot (option 4, phase 1)

Dans le cas `Array#each { |x| ... }` avec acteur par élément, le message
est consommé une seule fois : au lieu de deep-copier l'élément dans
l'arène de l'acteur, on **transfère la propriété** du buffer (flag
`SP_MSG_OWNED`) ; à la mort de l'acteur, le buffer est libéré sans copie.
Un seul propriétaire à chaque instant, donc l'isolation acteur est
préservée. Zéro copie sur le benchmark 100k acteurs. Limite : ne s'applique
qu'aux messages one-shot, pas aux acteurs longévifs qui accumulent.

### 0.5 Statut quo + supervision (option 5, filet de sécurité)

Déjà livré (CP-50/CP-55) : `actor_memory_used(handle)`, seuil
`--actor-heap-bytes=N`, crash propre de l'acteur (`SP_ERR_OUT_OF_MEMORY`),
notification et restart par le superviseur. Zéro coût de développement,
mais la RSS croît linéairement entre deux restarts. Ce n'est pas un GC,
c'est le filet sous lequel on déploie les phases 1–3.

## 1. Sémantique (contrat CP-57, §26.5)

- `actor_memory_used(handle)` compte **uniquement** l'arène privée (déjà CP-50).
- `actor_gc_cycles(handle)` -> nombre de cycles GC effectués.
- `actor_gc_freed_bytes(handle)` -> octets libérés au total.
- `--actor-gc-bytes=N` (CLI) : seuil de déclenchement d'un cycle GC par
  acteur (défaut 0 = 2× `--actor-heap-bytes`, ou 4 MiB si heap illimité).
- Le GC est **coopératif** : déclenché entre deux messages, jamais au
  milieu d'une instruction ; les autres acteurs ne sont pas bloqués.
- Aucun nouveau mot-clé ; sémantique externe inchangée.

## 2. Phase 1 — Transfert de propriété one-shot (option 4)

| Fichier | Changement |
|---|---|
| `src/actor.h` / `src/actor.c` | Flag `SP_MSG_OWNED` sur le message : buffer alloué dans l'arène émettrice, propriété transférée au lieu de deep-copy quand l'émetteur ne réutilise pas la valeur (one-shot `each`) |
| `src/actor.c` | À la mort de l'acteur (`sp_actor_destroy`), les buffers `SP_MSG_OWNED` sont rendus/libérés sans copie |
| `src/eval.c` | `Array#each` avec bloc acteur : marque le message one-shot |
| `tests/golden/actor_oneshot_each.rb` | 100k `each` acteur : `actor_memory_used` du superviseur ne croît pas du poste message |
| `DEVLOG.md` CP-57.1, `docs/limitations.md` | doc |

Vérification : bench 100k acteurs, RSS cible < 10 MiB (§25.5).

## 3. Phase 2 — Arène générationnelle jeune/vieille par acteur (option 1)

| Fichier | Changement |
|---|---|
| `src/arena.h` / `src/arena.c` | `SpArena` gagne une seconde région « vieille » ; `sp_arena_promote` copie les survivants |
| `src/actor.c` | Chaque acteur a jeune + vieille ; cycle GC au tour scheduler quand `used(jeune) > actor_gc_bytes` |
| `src/vm.c` / `src/actor.c` | Racines = pile VM + frames + registres + mailbox de l'acteur ; copie des survivants jeune→vieille, jeune vidée |
| `src/builtins.c` | `actor_gc_cycles`, `actor_gc_freed_bytes` |
| `src/main.c` | `--actor-gc-bytes=N` |
| `tests/golden/actor_gc_generational.rb` | acteur longévif, 10k messages, `actor_memory_used` plafonne puis `actor_gc_freed_bytes > 0` |
| `tests/golden/regal_gc_stable.rb` | REGAL keep-alive 10k requêtes : RSS plat |
| `DEVLOG.md` CP-57.2, `docs/enhancement.md`, `README.md` | doc |

## 4. Phase 3 — Mark-sweep local (option 2), seulement si mesuré

Déclenchée si `actor_memory_used` en production montre que les objets
persistants dominent (la copie des survivants de la phase 2 devient le
coût dominant). Remplace la copie par un marquage bitmap + freelist.
Nécessite l'allocateur par blocs de taille fixe dans `arena.c`.
Gardée en réserve : pas de dev avant une mesure.

## 5. Hors périmètre (explicitement)

- **Pas de GC sur l'arène superviseur** : read-only, bornée par la taille
  du programme, immuable (CP-51).
- **Pas de RC** (cycles).
- **Pas de GC global cross-acteur** : impossible par construction
  (deep-copy CP-18), et inutile.

## 6. Vérification

`make test` (29 suites), `make test-asan`, `make check-alloc`,
`sh tests/run_golden_bc.sh`, bench 100k acteurs (wall + RSS) avant/après
chaque phase, bench REGAL keep-alive 10k requêtes (RSS plat visé).
