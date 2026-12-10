/* masgpack.h — sérialisation binaire façon MessagePack, limitée aux
 * types NINA-78 (CP-63, DISCOVERY.md §33, MASGPACK_CODING_PLAN.md).
 *
 * 100 % arène. Little-endian (spec MessagePack). Le décimal COBOL est
 * encodé en ext8 type 0x01 (mantissa int64) — exact. Graph/objet/
 * classe/bloc : refusés (SP_MP_UNSUPPORTED).
 */
#ifndef SP_MASGPACK_H
#define SP_MASGPACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "value.h"

typedef enum {
    SP_MP_OK = 0,
    SP_MP_OOM,          /* arène saturée */
    SP_MP_UNSUPPORTED,  /* type non sérialisable (graph/objet/...) */
    SP_MP_LIMIT,        /* profondeur ou taille max dépassée */
    SP_MP_IO            /* buffer tronqué ou tag inconnu (decode) */
} SpMpStatus;

/* Encode v en octets ; *out = SpString de l'arène (binaire-compris). */
SpMpStatus sp_mp_encode(SpArena *a, SpValue v, SpString **out);

/* Décode len octets ; *out = valeur. */
SpMpStatus sp_mp_decode(SpArena *a, const char *buf, size_t len,
                        SpValue *out);

#endif /* SP_MASGPACK_H */
