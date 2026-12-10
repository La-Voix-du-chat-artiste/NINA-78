# NATIVE CODEGEN CODING PLAN — vrai backend natif aarch64 (DISCOVERY §37)

Objectif : fermer l'écart `--bytecode` 5 ms vs CRuby 3.4 ms (100k while)
avec de la vraie génération de code machine arm64, en 3 étapes.

## Étape 1 — Computed goto dans la VM bytecode (gratuit, portable)

- Remplacer le `switch (op)` de `bc_exec` (src/bcvm.c:680) par
  `static void *dispatch[OP_KIND_COUNT] = { [OP_X] = &&L_OP_X, ... }`
  + `goto *dispatch[op];` (GCC/clang, `#ifdef __GNUC__`, fallback switch).
- Chaque `case OP_X:` devient label `L_OP_X:` ; les `break;` du switch
  principal deviennent `continue;` (ils sont dans le `for(;;)`).
- 66 `case OP_` dans bcvm.c, mécanique, testée par les suites golden.
- Gain attendu : 5 ms -> ~4 ms (dispatch ~20-30 % de la boucle).

## Étape 2 — Émetteur aarch64 minimal (chaud uniquement)

- Nouveau fichier `src/native_arm64.{h,c}` : mini-assembleur (buffer
  exécutable via mmap PROT_EXEC, arena pour le code) + encodage des
  opcodes chauds :
  - OP_PUSH_INT/STR/NIL/TRUE/FALSE/DEC/FLOAT : push sur pile VM (appel
    runtime `bc_push` conservé, ou pile natif x-regs pour le top-1).
  - OP_LOAD_LOCAL/STORE_LOCAL : slots -> registres natifs (x19-x28
    callee-saved, spill pile si > 8 locales).
  - OP_ADD/SUB/MUL/LT/LE/GT/GE/EQ/NE : `add/sub/mul/cmp+ccmp` natifs
    sur int64, tag-check conservé (cmp + br).
  - OP_JMP/JMP_IF_FALSE/JMP_IF_TRUE : `b` / `cbz` natifs, fixups de
    delta résolus à la génération (le bytecode est plat, sauts relatifs).
  - OP_SEND/NEW/INDEX/ARRAY_LIT/acteurs/etc. : `bl` vers le runtime C
    existant (`sp_builtin_dispatch`, `bc_dispatch_object`) — inchangé.
- Stratégie : traduction opcode-par-opcode, chaque opcode traduit émet
  du code natif OU un `bl` vers un stub C qui exécute l'opcode du switch.
  On ne touche pas à la sémantique : mêmes SpValue, même arène.
- `NINA-78 compile --native-arm64 script.rb -o prog` : génère le code
  machine, l'enveloppe dans un exécutable Mach-O arm64 (ou dump
  binaire + loader minimal) — réutilise le mécanisme CP-32.

## Étape 3 — Couverture complète + RISC-V

- Étendre l'émetteur à tous les opcodes restants.
- Backend rv64gc identique (mêmes stubs C, encodage RISC-V) — testé
  avec qemu-user quand la chaîne riscv sera disponible.

## Garde-fous

- `make test` + golden CLI + golden bytecode + golden du binaire natif
  (mêmes .expect) à chaque étape.
- `make check-alloc` : le buffer de code natif est mmap, pas arène.
- Fallback : si `--native-arm64` échoue, retomber sur la VM bytecode.

## Hors scope

- Inlining de méthodes / devirtualisation (chantier séparé).
- Réécriture du runtime en assembleur (jamais, §37.6).
