/* hash.c — Hash à chaînage en arène, ordre d'insertion (CP-49). */
#include "hash.h"

#include <string.h>

#include "object.h"

static size_t hash_bytes(const char *bytes, size_t len, size_t mod)
{
    /* FNV-1a 64 bits */
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= (unsigned char)bytes[i];
        h *= 1099511628211ULL;
    }
    return (size_t)(h % mod);
}

SpHash *sp_hash_new(SpArena *a)
{
    SpHash *h = sp_arena_alloc(a, sizeof(SpHash));

    if (h == NULL) {
        return NULL;
    }
    h->buckets = sp_arena_alloc_array(a, SP_HASH_BUCKETS, sizeof(SpHashNode *));
    if (h->buckets == NULL) {
        return NULL;
    }
    memset(h->buckets, 0, SP_HASH_BUCKETS * sizeof(SpHashNode *));
    h->bucket_count = SP_HASH_BUCKETS;
    h->head = NULL;
    h->tail = NULL;
    h->count = 0;
    return h;
}

/* CP-64 : rehash — double le nombre de seaux et relink les nœuds via
 * la liste d'insertion (les nœuds eux-mêmes restent en place).
 * false si arène saturée ou plafond atteint (hash inchangé). */
static bool hash_rehash(SpArena *a, SpHash *h)
{
    size_t new_count = h->bucket_count * 2;
    SpHashNode **nb;
    SpHashNode *n;

    if (new_count > SP_HASH_BUCKETS_MAX) {
        return true; /* plafond : on garde les seaux actuels */
    }
    nb = sp_arena_alloc_array(a, new_count, sizeof(SpHashNode *));
    if (nb == NULL) {
        return false;
    }
    memset(nb, 0, new_count * sizeof(SpHashNode *));
    for (n = h->head; n != NULL; n = n->order_next) {
        size_t b = hash_bytes(n->key->bytes, n->key->len, new_count);

        n->bucket_next = nb[b];
        nb[b] = n;
    }
    h->buckets = nb;
    h->bucket_count = new_count;
    return true;
}

bool sp_hash_set(SpArena *a, SpHash *h, SpString *key, SpValue v)
{
    size_t b = hash_bytes(key->bytes, key->len, h->bucket_count);
    SpHashNode *n;

    for (n = h->buckets[b]; n != NULL; n = n->bucket_next) {
        if (sp_string_equal(n->key, key)) {
            n->value = v; /* update : l'ordre d'insertion ne change pas */
            return true;
        }
    }
    n = sp_arena_alloc(a, sizeof(SpHashNode));
    if (n == NULL) {
        return false;
    }
    n->key = key;
    n->value = v;
    n->bucket_next = h->buckets[b];
    h->buckets[b] = n;
    n->order_next = NULL;
    if (h->tail != NULL) {
        h->tail->order_next = n;
    } else {
        h->head = n;
    }
    h->tail = n;
    h->count++;
    /* CP-64 : facteur de charge 4 -> rehash (sinon les chaînes
     * s'allongent et chaque insertion devient O(n) au total). */
    if (h->count >= h->bucket_count * SP_HASH_LOAD_FACTOR) {
        return hash_rehash(a, h);
    }
    return true;
}

bool sp_hash_get(const SpHash *h, const SpString *key, SpValue *out)
{
    size_t b = hash_bytes(key->bytes, key->len, h->bucket_count);
    SpHashNode *n;

    for (n = h->buckets[b]; n != NULL; n = n->bucket_next) {
        if (sp_string_equal(n->key, key)) {
            *out = n->value;
            return true;
        }
    }
    return false;
}

bool sp_hash_has_key(const SpHash *h, const SpString *key)
{
    SpValue v;

    return sp_hash_get(h, key, &v);
}

size_t sp_hash_length(const SpHash *h)
{
    return h->count;
}

/* CP-64 : suppression (déliage du seau et de la liste d'ordre ; le
 * nœud reste dans l'arène, aucun free individuel). Retourne la valeur
 * supprimée ; false si la clé est absente (*out inchangé). */
bool sp_hash_delete(SpArena *a, SpHash *h, const SpString *key,
                    SpValue *out)
{
    size_t b = hash_bytes(key->bytes, key->len, h->bucket_count);
    SpHashNode *n, *prev = NULL;
    SpHashNode *oprev = NULL;

    (void)a;
    for (n = h->buckets[b]; n != NULL; prev = n, n = n->bucket_next) {
        if (sp_string_equal(n->key, key)) {
            if (prev != NULL) {
                prev->bucket_next = n->bucket_next;
            } else {
                h->buckets[b] = n->bucket_next;
            }
            for (oprev = NULL, prev = h->head; prev != NULL;
                 oprev = prev, prev = prev->order_next) {
                if (prev == n) {
                    break;
                }
            }
            if (prev == n) {
                if (oprev != NULL) {
                    oprev->order_next = n->order_next;
                } else {
                    h->head = n->order_next;
                }
                if (h->tail == n) {
                    h->tail = oprev;
                }
            }
            h->count--;
            *out = n->value;
            return true;
        }
    }
    return false;
}

/* CP-64 : clés dans l'ordre d'insertion -> tableau créé dans a.
 * false si arène saturée. */
bool sp_hash_keys(SpArena *a, const SpHash *h, SpArray **out)
{
    SpArray *arr = sp_array_new(a);
    SpHashNode *n;

    if (arr == NULL) {
        return false;
    }
    for (n = h->head; n != NULL; n = n->order_next) {
        if (!sp_array_push(a, arr, sp_value_string(n->key))) {
            return false;
        }
    }
    *out = arr;
    return true;
}
