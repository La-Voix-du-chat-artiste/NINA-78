# BINFILE_CODING_PLAN — write_file / append_file binaires (CP-59)

Design source : `DISCOVERY.md` §29 (bloqueur B1 de §28, persistance
Glyphes). Objectif : deux builtins d'écriture binaire de fichiers,
cohérents avec les contraintes NINA-78 (arène monotone, pas de malloc
hors arène, déterminisme, bytecode rejoué).

## 1. Sémantique (gelée)

- `write_file(path, data) -> int` : `fopen(path, "wb")` (tronque ou
  crée), `fwrite` de la String entière, retourne les octets écrits.
- `append_file(path, data) -> int` : `fopen(path, "ab")` (ajoute ou
  crée), idem.
- `data` doit être une `String` (séquence d'octets, binaire-compris) ;
  autre type -> `SP_ERR_TYPE`.
- Chemin >= 4096 octets -> `SP_ERR_LIMIT` (tampon de pile 4096, même
  patron que `read_file`).
- `fopen`/`fwrite`/`fclose` en échec -> `SP_ERR_IO` avec message.
- Pas de tampon intermédiaire en arène : la String source est déjà en
  arène, on écrit directement -> `check-alloc` inchangé.
- Pas de streaming, pas de position, pas de verrou : MVP cohérent avec
  LIM-048 (`read_file` lit tout d'un coup).

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/builtins.c` | `fn_write_file`, `fn_append_file` (patron `fn_read_file` : tampon pile 4096, `fopen("wb"/"ab")`, `fwrite`, diag) + 2 entrées dans la table des builtins (`SP_RECV_ANY`, arité 2) |
| `src/builtins.h` | rien (table interne) |
| `src/codegen.c`, `src/bcvm.c` | rien : builtins communs aux deux modes (LIM-047 réduit) |
| `tests/golden/io_write_file.rb` | write dans `./tmp/`, `read_file` relit, comparaison, `append_file` + relecture, octets binaires 0x00..0xFF via `chr`-équivalent ou littéral ; rejoué en bytecode |
| `tests/errors/io_write_bad_type.rb` | `write_file("x", 42)` -> `SP_ERR_TYPE` |
| `tests/errors/io_write_bad_path.rb` | chemin trop long -> `SP_ERR_LIMIT` |
| `docs/grammar.md` §10, `docs/limitations.md` (LIM-048 révisé), `README.md`, `DEVLOG.md` | doc CP-59 |

## 3. Ordre d'implémentation

1. `fn_write_file` + entrée table ; test manuel `./build/NINA-78` sur
   un golden provisoire dans `./tmp/`.
2. `fn_append_file` ; golden write+append+read-back.
3. Tests d'erreurs (type, chemin long) ; golden binaire (256 octets).
4. `make test`, `make test-asan` (rebuild ensuite), `make check-alloc`,
   `sh tests/run_golden_bc.sh`.
5. Docs : `docs/grammar.md` §10, LIM-048 révisé (« read_file lit tout,
   write_file/append_file écrivent tout »), DEVLOG CP-59, README.

## 4. Points de vigilance

- `check-alloc` : aucun `malloc` — `fwrite` écrit directement depuis
  `path->bytes`/`data->bytes` (arène).
- Fermer le `FILE*` sur **tous** les chemins d'erreur (comme
  `fn_read_file`).
- `fwrite` partiel : boucler jusqu'à écriture complète ou erreur.
- Pas d'écriture dans un répertoire inexistant -> `SP_ERR_IO` (test).
- Bytecode : aucun opcode nouveau, juste rejouer le golden via
  `run_golden_bc.sh`.
