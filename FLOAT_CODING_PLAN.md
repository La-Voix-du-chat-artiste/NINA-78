# FLOAT_CODING_PLAN — Float IEEE 754 binary64 (CP-60)

Design source : `DISCOVERY.md` §30. Objectif : un vrai `double` C17
(binary64) à côté du décimal fixe COBOL (CP-48), sans casser la
rétrocompatibilité (`2.5` reste décimal). Débloque le bloqueur B3
de §28 (index vectoriel Glyphes).

## 1. Sémantique (gelée)

- `SP_VAL_FLOAT` = `double`. Littéraux : suffixe `f` (`2.5f`, `2f`) et
  exposant (`1e3`, `2.5e-2`) -> Float. `2.5` sans suffixe/exposant
  reste `SP_VAL_DECIMAL` (CP-48).
- Arithmétique : int x float -> float ; decimal x float -> float
  (conversion `double`) ; decimal x decimal inchangé. `+ - * / %`,
  comparaisons `< <= == != >= >` (égalité IEEE : `nan != nan`).
- `1.0f / 0.0f` -> `inf` (pas d'erreur) ; `0.0f / 0.0f` -> `nan`.
- `to_s` : plus court aller-retour (`%.17g`, re-parse, raccourcir) ;
  affiche `inf`/`-inf`/`nan`.
- `Float(x)` : int/decimal -> float ; float -> lui-même ; autre ->
  `SP_ERR_TYPE`.
- Deep-copy inter-arènes : scalaire, triviale. Hash : non-clé (LIM-051).
- Bytecode : `OP_FLOAT_LIT` (8 octets double) + arithmétique float.

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/value.h/.c` | tag `SP_VAL_FLOAT` + `double f`, constructeur, égalité IEEE, `to_s`, deep-copy, `sp_value_as_float` |
| `src/lexer.c` | suffixe `f` après littéral numérique ; exposant `e[+-]?digits` -> `SP_TOK_FLOAT` |
| `src/parser.c`, `src/ast.{h,c}` | `SP_NODE_FLOAT_LIT` (texte -> `strtod`) |
| `src/resolve.c`, `src/contract.c` | cas littéral ; `Float` dans `is_builtin_name` |
| `src/eval.c` | eval littéral ; arithmétique/comparaison mixte (règles §1) ; builtin `Float(x)` |
| `src/builtins.c` | `Float` (SP_RECV_NONE, 1 arg) ; `to_s` float |
| `src/decimal.c` | `sp_decimal_to_double` (conversion mixte) |
| `src/codegen.c`, `src/bcvm.c`, `src/bcfile.c` | `OP_FLOAT_LIT`, arith float en bytecode |
| `tests/golden/core_float.rb` (+ `.expect`) | littéraux f/exposant, `0.1f+0.2f != 0.3f`, `1e300`, `1.0f/0.0f` -> inf, `to_s` round-trip, `Float(2)` ; rejoué en bytecode |
| `tests/errors/float_bad_literal.rb` | `1.2.3f` -> `SP_ERR_SYNTAX` |
| `docs/grammar.md`, `docs/limitations.md` (LIM-050 révisé + LIM-061), `README.md`, `DEVLOG.md` | doc CP-60 |

## 3. Ordre d'implémentation

1. `value.{h,c}` : tag + constructeur + to_s + égalité.
2. Lexer suffixe `f` / exposant ; parser/AST littéral float.
3. eval : littéral, arithmétique mixte, comparaisons, `Float()`.
4. Bytecode : `OP_FLOAT_LIT` + arith.
5. Tests golden + erreurs ; `make test` / `test-asan` / `check-alloc` /
   `run_golden_bc.sh`.
6. Docs + DEVLOG CP-60.

## 4. Points de vigilance

- Rétrocompatibilité : `2.5` doit rester décimal (tests CP-48/core_hash
  inchangés) ; seuls `f`/exposant produisent un float.
- `strtod` pour le parsing (gère `inf`/`nan` en entrée si exposé —
  sinon refusé `SP_ERR_SYNTAX`).
- `to_s` round-trip : tester `Float(s).to_s == s` sur les golden.
- Pas d'allocation : `check-alloc` inchangé (scalaire).
- Division par zéro float : `inf`/`nan`, jamais `SP_ERR_DIVIDE_BY_ZERO`
  (réservé aux entiers/décimaux).
