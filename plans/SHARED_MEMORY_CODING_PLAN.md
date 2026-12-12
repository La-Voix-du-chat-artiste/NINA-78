# SHARED_MEMORY_CODING_PLAN — mémoire « still » partagée entre acteurs (CP-51)

Source : `DISCOVERY.md` §25. Règle d'or : **aucun pointeur mutable
partagé entre arènes** — on ne partage que du read-only (AST résolu,
chaînes littérales internées). Jamais d'ivars, tableaux/hash mutables,
buffers réseau.

## 1. Objectifs mesurables

Benchmark 100k acteurs `each` (tests/bench ou script existant) :
- mode AST : mémoire actuelle ~34,5 MiB -> cible < 22 MiB.
- mode bytecode : ~20,4 MiB (déjà partagé côté code) -> inchangé ou mieux.

## 2. Changements

| Fichier | Changement |
|---|---|
| `src/actor.h` | `SpActorSystem` : `const SpAst *shared_ast; const SpProgram *shared_prog;` |
| `src/embed.c` | renseigne `shared_ast`/`shared_prog` après resolve (modes AST et bytecode) |
| `src/actor.c` | `sp_actor_step` mode AST : utilise l'AST partagé read-only, **ne re-parse plus** la source dans l'arène de l'acteur |
| `src/resolve.h` | `SpProgram` : `SpArena lit_arena; bool lit_arena_ready;` — pool de chaînes littérales internées, read-only |
| `src/embed.c` | init/destroy de `lit_arena` (arène dédiée, ex. 1 MiB, extensible non : taille fixe haute) |
| `src/eval.c` | `SP_NODE_STR_LIT` : alloue dans `prog->lit_arena` (jamais muté : concat copie toujours dans un nouveau SpString) |
| `tests/` | golden inchangés (sémantique externe identique) + bench 100k acteurs AST avant/après |
| `docs/`, `DEVLOG.md` | CP-51, LIM-052 (pool de littérales de taille fixe) |

## 3. Pourquoi c'est sûr

- L'AST est muté **uniquement par le resolver** (marquage op/ival en
  place), exécuté une seule fois par le superviseur. L'éval est
  read-only sur l'AST : partager le pointeur entre acteurs ne change
  rien à la sûreté (aucun acteur n'écrit dans l'AST).
- Les `SpString` littérales sont **immuables** : `sp_string_append`
  n'est appelé que sur des chaînes fraîchement allouées (concaténation
  `String#+` copie d'abord). Une littérale pointant dans `lit_arena`
  (arène du superviseur) est donc read-only pour tous les acteurs.
- La deep-copy inter-arènes (CP-18) reste le seul mécanisme de
  transfert de messages : elle **copie les octets** des chaînes, donc
  aucun pointeur vers `lit_arena` ne traverse jamais dans une arène
  d'acteur via un message.

## 4. Hors périmètre (CP-52+) : persistent containers (path-copying),
transfert de propriété one-shot — voir DISCOVERY.md §25.3 points 3-4.

## 5. Vérification

`make test`, `make test-asan`, `check-alloc`, `run_golden_bc.sh`,
bench 100k acteurs AST + bytecode (wall + RSS) avant/après.
