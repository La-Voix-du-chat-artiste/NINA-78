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

#define SP_HASH_BUCKETS 256u          /* taille initiale */
#define SP_HASH_BUCKETS_MAX (1u << 20) /* plafond de rehash */
#define SP_HASH_LOAD_FACTOR 4u         /* rehash quand count >= 4x seaux */

typedef struct SpHashNode {
    SpString *key;
    SpValue value;
    struct SpHashNode *bucket_next;
    struct SpHashNode *order_next; /* liste d'insertion */
} SpHashNode;

typedef struct SpHash {
    SpHashNode **buckets;   /* bucket_count seaux, arène */
    size_t bucket_count;    /* CP-64 : rehash dynamique (count >= 4x) */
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

/* CP-64 : suppression (déliage ; le nœud reste dans l'arène).
 * Retourne la valeur supprimée ; false si clé absente. */
bool sp_hash_delete(SpArena *a, SpHash *h, const SpString *key,
                    SpValue *out);

/* CP-64 : clés dans l'ordre d'insertion -> tableau créé dans a. */
bool sp_hash_keys(SpArena *a, const SpHash *h, SpArray **out);

#endif /* SP_HASH_H */
