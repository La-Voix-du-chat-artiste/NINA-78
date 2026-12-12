# GC_ACTOR_CODING_PLAN — contrôle mémoire des acteurs longévus (CP-50)

Source : `DISCOVERY.md` §24, révisé §24.6 après CP-51. Portée CP-50 =
**option 4 (statut quo renforcé)** : métrique + seuil par acteur + crash
propre + notification superviseur. Pas d'arène générationnelle (CP-52+).

## 1. Sémantique

- `actor_memory_used(handle)` -> entier, octets utilisés par l'arène
  **privée** de l'acteur (pas le pool partagé superviseur, §24.6).
  Handle invalide -> `SP_ERR_NAME`.
- `--actor-heap-bytes=N` (CLI) : arène de chaque acteur limitée à N
  octets (défaut 0 = hérite de `--heap-bytes`). Dépassement ->
  `SP_ERR_OUT_OF_MEMORY` dans l'acteur, état DEAD, superviseur notifié
  (crash existant CP-20), le scheduler continue avec les autres acteurs.

## 2. Changements

| Fichier | Changement |
|---|---|
| `src/vm.h` | `SpVmOptions.actor_heap_bytes` (0 = défaut) |
| `src/main.c` | parse `--actor-heap-bytes=N`, help, validation (>0) |
| `src/actor.c` | `spawn_common` : opts copie avec `heap_bytes = actor_heap_bytes` si > 0 |
| `src/builtins.c` | builtin `actor_memory_used` (SP_RECV_NONE, 1 arg) -> `sp_arena_used_bytes(&actor->vm.arena)` via registry lookup |
| `src/actor.h` | lookup handle -> acteur (existe ? sinon ajout `sp_actor_by_handle`) |
| `tests/golden/actor_memory.rb` | golden : spawn, `actor_memory_used(h)` > 0, croissant après message |
| `tests/errors/actor_heap_exceeded.rb` + check `run_golden.sh` | `--actor-heap-bytes=65536` -> acteur crash, diag OOM, statut 14 |
| `docs/grammar.md` §8, `docs/limitations.md` (LIM-053), `DEVLOG.md` CP-50, `README.md` | doc |

## 3. Vérification

`make test`, `make test-asan`, `check-alloc`, `run_golden_bc.sh`,
bench 100k acteurs inchangé (régression mémoire CP-51).
