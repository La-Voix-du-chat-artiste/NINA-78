# Bytecode / pseudo-natif pour NINA-78 — étude (CP-36)

Constat (LIM-044/045) : `NINA-78 compile` embarque l'interpréteur
(tree-walking) dans le binaire — pas de code natif. Cette note explore
les voies simples pour émettre du **bytecode** (voire du natif), en
s'appuyant sur la structure réelle de l'AST (`src/ast.h` : ~30 kinds).

## 1. Pourquoi un bytecode stack-machine est la solution simple

L'AST est déjà un arbre d'expressions/statement à sémantique pile :
`SP_NODE_BINARY`, `SP_NODE_CALL`, `SP_NODE_INDEX` se traduisent
naturellement en opcodes. Un **jeu d'instructions stack-based** (~40
opcodes) suffit :

| famille | opcodes |
|---|---|
| constantes | `PUSH_INT`, `PUSH_STR`, `PUSH_NIL`, `PUSH_TRUE/FALSE`, `PUSH_SELF` |
| variables | `LOAD_LOCAL slot`, `STORE_LOCAL slot`, `LOAD_IVAR name`, `STORE_IVAR name` |
| arith/comparaison | `ADD SUB MUL DIV MOD LT LE EQ ...` (arithmétique checkée, comme `apply_arith`) |
| contrôle | `JMP`, `JMP_IF_FALSE`, `JMP_IF_TRUE`, `RETURN`, `BREAK`, `NEXT` |
| objets | `NEW class`, `SEND name argc`, `SEND_SELF`, `INDEX`, `ARRAY_LIT n`, `BLOCK_LIT node` |
| acteurs | `ACTOR_SPAWN`, `ACTOR_SEND`, `ACTOR_RECEIVE`, `ACTOR_DRAIN` |

Sérialisation : tableau plat d'opcodes + table de constantes (ints,
strings) + table de noms — format binaire compact, chargeable par une
**VM bytecode minimaliste** (~500 lignes C, un `switch` sur `fetch()`),
beaucoup plus petite que le parser+resolver+eval (~4 000 lignes).

## 2. Chaîne de compilation proposée

```
app.rb -> lexer -> parser -> AST -> resolver -> [NOUVEAU] codegen
                                                        |-> app.nbc (bytecode)
                                                        v
                                              ninavm app.nbc   (petit runtime)
```

- `NINA-78 compile --bytecode app.rb -o app.nbc` + runtime `ninavm`
  (ou `NINA-78 run app.nbc`) : binaire ~50-100 Ko au lieu de 148 Ko,
  démarrage plus rapide (pas de parse), perfs proches du tree-walk
  voire meilleures (dispatch switch vs pointeurs d'AST).
- Le même IR stack-machine est le point de départ pour un **vrai
  backend natif** : LLVM IR, ou bytecode RISC-V/ARM (registres -> pile
  via simple traduction) pour exécution sur cible embarquée ou
  interprétation JIT. Le codegen reste le même, seul le backend change.

## 3. Ordre de simplicité croissant

1. **Bytecode stack-machine + mini-VM** (recommandé, ~1-2 jours) :
   format `.nbc`, `ninavm`, perfs ~ tree-walk, binaire réduit.
2. **C généré optimisé** (déjà en place) : `-flto`, simple, portable.
3. **LLVM backend** : natif réel, mais dépendance lourde.
4. **RISC-V/ARM bytecode** : utile pour cible embarquée ; le IR
   stack-machine se traduit mécaniquement (chaque op stack -> séquence
   load/store registres). À réserver à un besoin cible.

## 4. Limites

- Les contrats (DbC) et le debug par ligne/colonne nécessitent une
  table de debug (pc -> line/col) dans le `.nbc` — prévu, pas bloquant.
- Les acteurs restent dans la VM (mailbox/arène) : le bytecode ne
  change que le front-end d'exécution, pas le modèle acteur.
