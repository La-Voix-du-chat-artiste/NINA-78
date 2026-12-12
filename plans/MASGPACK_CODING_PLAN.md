# MASGPACK_CODING_PLAN — MasgPack (MessagePack-like, types NINA-78) (CP-63)

Design source : `DISCOVERY.md` §33. Objectif : sérialisation binaire
générique de toutes les valeurs NINA-78 sérialisables, format
MessagePack (little-endian) + ext8 type 0x01 pour le décimal COBOL.
100 % arène (check-alloc).

## 1. Sémantique (gelée)

- `MasgPack.pack(v) -> String` (octets) ; `MasgPack.unpack(str) -> v`.
- Encodage : nil `0xc0`, false `0xc2`, true `0xc3`, int fixint/int64
  `0xd3`, float64 `0xcb`, décimal ext8 `0xd8 0x01 <int64 LE>`, string
  fixstr/str8 `0xd9`/str16 `0xda`, array fixarray/array16 `0xdc`, hash
  fixmap/map16 `0xde` (clés String, LIM-051).
- Refus : graph/objet/classe/bloc -> `SP_ERR_UNSUPPORTED` (5) ;
  profondeur > SP_COPY_DEPTH_MAX -> `SP_ERR_LIMIT` (16) ;
  unpack tronqué/tag inconnu -> `SP_ERR_IO` (3).
- Pseudo-classe « MasgPack » : sentinelle classe -3 (comme Graph -2),
  méthodes `pack`/`unpack`.

## 2. Fichiers et changements

| Fichier | Changement |
|---|---|
| `src/masgpack.{h,c}` (nouveau) | `sp_mp_encode(a, v, depth, SpString **out)`, `sp_mp_decode(a, bytes, len, &v, &err)` ; encodeur/décodeur récursifs en arène |
| `src/builtins.c` | `fn_mp_pack`, `fn_mp_unpack` (SP_RECV_NONE, noms `pack`/`unpack` via sentinelle) |
| `src/eval.c` | branche sentinelle -3 dans CLASS_REF (pack/unpack) |
| `src/resolve.c` | CLASS_REF "MasgPack" -> ival = -3 |
| `src/codegen.c`, `src/bcvm.c` | sentinelle -3 comme -2 (builtin sans récepteur, PUSH_NIL + OP_SEND ; noms de méthodes = noms de builtins) |
| `Makefile` | `src/masgpack.c` |
| `tests/golden/core_masgpack.rb` (+ `.expect`) | round-trip de chaque type + imbrication + fichier disque ; rejoué en bytecode |
| `tests/errors/masgpack_truncated.rb`, `masgpack_unsupported.rb` | `SP_ERR_IO` (3), `SP_ERR_UNSUPPORTED` (5) |
| `docs/grammar.md` §12, `docs/limitations.md` (LIM-064), `DEVLOG.md` | doc CP-63 |

## 3. Ordre d'implémentation

1. `masgpack.{h,c}` : encode scalaires + string ; tests via golden.
2. Encode récursif array/hash + decode complet.
3. Builtins + sentinelle -3 (eval/resolve/codegen/bcvm).
4. Tests golden + erreurs ; `make test` / `test-asan` / `check-alloc` /
   `run_golden_bc.sh`.
5. Docs + DEVLOG CP-63.

## 4. Points de vigilance

- Encodeur : deux passes ou buffer extensible en arène (cap x2) — jamais
  de malloc. Borne 4 GiB -> `SP_ERR_LIMIT`.
- Décodeur : tout read borné par `left` ; tag inconnu -> err=1.
- Décimal : ext8 0xd8 0x01 + 8 octets ; au decode, type 0x01 -> décimal,
  autre type ext -> err=1.
- Hash : clés String exigées au pack (sinon `SP_ERR_TYPE`).
- Pas de compression, pas de streaming (cohérent LIM-048).
