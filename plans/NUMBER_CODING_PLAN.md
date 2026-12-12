# NUMBER_CODING_PLAN — Number virtuel : .to_i / .to_f / .to_s (CP-61)

Design source : `DISCOVERY.md` §31. Objectif : un super-type « Number »
virtuel (INT ∪ DECIMAL ∪ FLOAT) exposé via un nouveau kind de récepteur
`SP_RECV_NUMBER`, sans toucher au modèle d'objets (les scalaires ne
sont pas des objets).

## 1. Sémantique (gelée)

Dispatch quand le récepteur est `SP_VAL_INT`, `SP_VAL_DECIMAL` ou
`SP_VAL_FLOAT` ; méthodes 0 argument :

| Méthode | int | décimal | float |
|---|---|---|---|
| `to_i` | soi-même | mantissa / 10⁹ (troncature vers zéro, COBOL) | `trunc()` ; inf/nan -> 0 |
| `to_f` | `(double)i` | mantissa / 10⁹ en double | soi-même |
| `to_s` | décimal | fixe COBOL (`sp_dec_format`) | plus court aller-retour (logique `to_s` CP-60) |

- `to_s` récepteur réutilise le formateur de `fn_to_s` (refactorisé en
  helper `format_value(arena, v, &SpString*)` partagé).
- Arité : 0..0, sinon `SP_ERR_ARITY`.

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/builtins.c` | `SP_RECV_NUMBER` ; `fn_to_i`, `fn_to_f`, `fn_to_s_recv` (via helper de formatage) ; 3 entrées table ; dispatch `sp_builtin_dispatch` accepte le kind pour ces 3 tags |
| `src/eval.c` | condition de dispatch récepteur : ajoute `recv_val.tag == SP_VAL_INT || SP_VAL_DECIMAL || SP_VAL_FLOAT` |
| `src/resolve.c` | `to_i`, `to_f` dans `is_builtin_name` (`to_s` déjà présent) |
| `src/bcvm.c` | dispatch builtins en bytecode : même condition (vérifier le chemin `bc` appelle `sp_builtin_dispatch` avec récepteur) |
| `tests/golden/core_number.rb` (+ `.expect`) | matrice 3×3 : `(2).to_i/to_f/to_s`, `(2.5).to_i/to_f/to_s`, `(2.5f).to_i/to_f/to_s`, inf/nan `.to_i` -> 0 ; rejoué en bytecode |
| `tests/errors/number_bad_arity.rb` | `2.to_i(1)` -> `SP_ERR_ARITY` (exit 9) |
| `docs/grammar.md`, `docs/limitations.md` (LIM-062), `README.md`, `DEVLOG.md` | doc CP-61 |

## 3. Ordre d'implémentation

1. Helper de formatage partagé + `fn_to_s_recv` ; `SP_RECV_NUMBER` +
   table ; dispatch `sp_builtin_dispatch`.
2. `fn_to_i`, `fn_to_f`.
3. eval.c + bcvm.c : condition de dispatch récepteur scalaire.
4. resolve.c : noms.
5. Tests golden + erreur ; `make test` / `test-asan` / `check-alloc` /
   `run_golden_bc.sh`.
6. Docs + DEVLOG CP-61.

## 4. Points de vigilance

- `to_i` sur float inf/nan -> 0 (documenté, jamais d'erreur).
- `to_i` sur décimal : division entière int64 (peut overflow ->
  `SP_ERR_INTEGER_OVERFLOW` si mantissa > int64, impossible ici).
- Ne pas casser le dispatch String/Array/Hash existant (ordre des
  conditions) ni `to_s(x)` sans récepteur.
- Bytecode : vérifier que `bc` passe bien le récepteur à
  `sp_builtin_dispatch` pour les scalaires.
