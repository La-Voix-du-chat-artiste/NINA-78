# LLVM_CODING_PLAN — backend LLVM depuis le bytecode (CP-81, DISCOVERY §50)

Design source : `DISCOVERY.md` §50 (voie D de §47.3). LLVM 23.1.6 dispo
via `/opt/homebrew/opt/llvm/bin/llvm-config`. **Voie MVP : AOT** —
`NINA-78 compile --llvm <src> -o <exec>` émet de l'IR LLVM (.ll) puis
appelle `clang -O3` ; pas de JIT ORC (complexité), fallback bcvm/bytecode
si le sous-ensemble est insuffisant. Objectif : Levenshtein ~5–15 ms
(vectorisation auto), entre AOT C (CP-79, 7 ms) et Spinel (3 ms).

## 1. Traduction bytecode -> IR LLVM (src/llvmaot.c, API C de LLVM)

- `sp_llvmaot_emit(SpArena*, const SpBytecode*, const SpProgram*, char **ll, size_t *len)`
  : traduit le programme en un module LLVM (fonctions par méthode +
  `main` appelant le runtime).
- Sous-ensemble traduit (granularité méthode, fallback sinon) :
  PUSH_INT/FLOAT/STR/NIL, LOAD/STORE_LOCAL, arith + comparaisons
  (génériques et I64/F64 de CP-80), JMP/JMP_IF_FALSE/TRUE, RETURN, POP,
  DUP, INDEX (Array/Vector via runtime), OP_SEND builtins numériques.
- Hors sous-ensemble : acteurs, hash/property/graph, blocs, contrats,
  classes -> méthode fallback (appel runtime `sp_rt_call_method`).
- Runtime C exporté (`sp_llvmaot_rt_*`) : allocation arène, index,
  builtins, dispatch méthodes fallback — l'arène reste seule source de
  mémoire (`check-alloc` inchangé).

## 2. Build optionnel

- `make NINA78_LLVM=1` : link via `llvm-config --libs/--cxxflags`
  (libLLVM), compile `src/llvmaot.c` en C (API C LLVM, pas C++).
- Sans la variable : `compile --llvm` -> erreur claire « build sans
  LLVM » ; le reste du projet inchangé.

## 3. CLI (main.c)

- `NINA-78 compile --llvm <src> -o <out>` : parse -> resolve -> codegen
  (bytecode) -> `sp_llvmaot_emit` -> écrit `<out>.ll` -> `clang -O3
  -mcpu=native <out>.ll libNINA-78.a -o <out>`.
- `NINA78_KEEP_GEN` conserve le .ll.

## 4. Tests

- `tests/run_golden_llvm.sh` : compile 8 goldens en `--llvm`, compare
  sortie + exit au .expect (identiques au bytecode).
- Bench : `tests/run_levenshtein_bench.sh` gagne une ligne
  « NINA-78 compile --llvm ».
- `make test`, golden CLI/bytecode/natif/AOT, check-alloc : verts.

## 5. Doc

- README (ligne LLVM dans les benchmarks), DEVLOG CP-81, LIM-070
  (sous-ensemble traduit, fallback méthode par méthode).

## 6. Hors scope

- JIT ORC (voie runtime, plus tard si l'AOT ne suffit pas) ;
- traduction des acteurs/blocs ; multi-cible explicite (LLVM le fait
  déjà : x86-64/arm64/riscv64 via -march).
