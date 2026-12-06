/* hash.h — table associative à clés String, chaînage en arène (CP-49).
 *
 * DISCOVERY.md §23.3 : 256 seaux chaînés (nœuds arène) + liste
 * d'insertion head/tail pour itérer dans l'ordre d'insertion
 * (déterminisme requis par le scheduler coopératif). Pas de
 * suppression au MVP -> pas de tombstone. Hachage FNV-1a sur les octets.
 */
#ifndef SP_HASH_H
#define SP_HASH_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "value.h"

#define SP_HASH_BUCKETS 256u

typedef struct SpHashNode {
    SpString *key;
    SpValue value;
    struct SpHashNode *bucket_next;
    struct SpHashNode *order_next; /* liste d'insertion */
} SpHashNode;

typedef struct SpHash {
    SpHashNode **buckets;   /* SP_HASH_BUCKETS, arène */
    SpHashNode *head;       /* ordre d'insertion */
    SpHashNode *tail;
    size_t count;
} SpHash;

SpHash *sp_hash_new(SpArena *a);

/* Insère ou écrase la paire (clé copiée ? non : la clé doit être une
 * SpString de l'arène appelante). false si arène saturée. */
bool sp_hash_set(SpArena *a, SpHash *h, SpString *key, SpValue v);

/* true + *out si la clé existe, false sinon (*out inchangé). */
bool sp_hash_get(const SpHash *h, const SpString *key, SpValue *out);

bool sp_hash_has_key(const SpHash *h, const SpString *key);

size_t sp_hash_length(const SpHash *h);

#endif /* SP_HASH_H */
