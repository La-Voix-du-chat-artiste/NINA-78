# PROPERTY_CODING_PLAN — Property : persistance clé-valeur façon PStore, adossée à MasgPack (CP-64)

Design source : `DISCOVERY.md` §34. Objectif : classe `Property` =
Hash persisté dans un fichier (`PRP1` + MasgPack, CP-63), façon PStore
de Ruby. 100 % arène (check-alloc). Un seul acteur propriétaire par
fichier (discipline CP-50..52) ; `SP_COPY_UNSUPPORTED` entre arènes.

## 1. Sémantique (gelée)

- `p = Property.new("path.prp")` — fichier absent -> store vide ;
  présent -> en-tête `PRP1` + MasgPack ; en-tête invalide ou contenu
  tronqué -> `SP_ERR_IO` (3).
- `p["k"] -> v` (nil si absent) ; `p["k"] = v` -> écrit en mémoire +
  **save automatique** (mode PStore hors transaction) ; clé non String
  -> `SP_ERR_TYPE` ; valeur non sérialisable (graph/objet/classe/bloc)
  -> `SP_ERR_UNSUPPORTED` au save.
- `p.fetch("k")` -> v ou `SP_ERR_NAME` (8) si absent ; `p.has_key("k")`
  (`?` non lexable)
  -> bool ; `p.delete("k")` -> valeur (save auto) ; `p.keys` -> Array
  de String (ordre d'insertion) ; `p.size` -> int ; `p.save` -> int
  (octets écrits).
- `p.transaction { |t| ... }` — bloc exécuté avec `t = p` ; succès ->
  save ; exception dans le bloc -> pas de save (abort PStore).
  **AST uniquement** (LIM-065 : pas de bloc attaché en bytecode hors
  each, LIM-047).
- Save atomique : écriture de `path.tmp` puis `rename()` ; échec ->
  `SP_ERR_IO`.
- `SP_VAL_PROPERTY` : identité pour `==`, `SP_COPY_UNSUPPORTED` entre
  arènes (comme Graph CP-62).

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/property.{h,c}` (nouveau) | `SpProperty { SpString *path; SpHash *data; }` ; `sp_property_new`, `sp_property_load` (fopen/fread arène, magic `PRP1` + `sp_mp_decode`), `sp_property_save` (`PRP1` + `sp_mp_encode`, tmp + rename) ; statut `SpPropStatus` |
| `src/value.{h,c}` | tag `SP_VAL_PROPERTY`, `sp_value_property`, `sp_value_as_property`, égalité identité, deep-copy `SP_COPY_UNSUPPORTED` |
| `src/hash.{h,c}` | `sp_hash_delete` (déliage seau + liste d'ordre), `sp_hash_keys` (Array des clés, ordre d'insertion) |
| `src/resolve.c` | pseudo-classe « Property » -> sentinelle -4 |
| `src/eval.c` | CLASS_REF -4 : `Property.new(path)` (load) ; dispatch natif `SP_VAL_PROPERTY` ; `transaction` avec bloc (eval_block_call + save) ; `eval_index_read`/`eval_index_write` : branches Property (get nil-si-absent, set + save auto) |
| `src/builtins.c` | `SP_RECV_PROPERTY` + lookup ; builtins récepteur Property : `fetch`, `has_key`, `delete`, `keys`, `size`, `save` ; builtin sans récepteur `Property`(1) = new+load (mode bytecode) |
| `src/codegen.c` | sentinelle -4 : `new` -> builtin `Property` (PUSH_NIL + OP_SEND), comme -2/-3 |
| `src/bcvm.c` | dispatch natif `SP_VAL_PROPERTY` ; `OP_INDEX`/`OP_INDEX_SET` : branches Property (set + save auto) ; bloc attaché reste réservé à each (LIM-047) |
| `Makefile` | `src/property.c` dans LIB_SRC |
| `tests/golden/core_property.rb` (+ `.expect`) | new/set/get/fetch/key?/delete/keys/size + rechargement depuis le disque ; rejoué en bytecode |
| `tests/errors/property_corrupt.rb` | fichier `XXXX` -> `SP_ERR_IO` (3) |
| `tests/run_golden.sh` | check erreur corrupt (3) + check AST-only `transaction` |
| `docs/grammar.md` §13, `docs/limitations.md` LIM-065, `DEVLOG.md` CP-64, `README.md` | doc CP-64 |

## 3. Ordre d'implémentation

1. `property.{h,c}` + hash delete/keys + value tag (unité C).
2. resolve sentinelle -4 ; eval CLASS_REF + dispatch + index + transaction.
3. builtins (méthodes d'instance + `Property` sans récepteur).
4. codegen -4 ; bcvm dispatch + OP_INDEX*.
5. Tests golden + erreurs ; `make test` / `test-asan` / `check-alloc` /
   `run_golden.sh` / `run_golden_bc.sh`.
6. Docs (grammar §13, LIM-065, DEVLOG CP-64, README).
