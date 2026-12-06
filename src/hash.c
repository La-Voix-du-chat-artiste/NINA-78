/* hash.c — Hash à chaînage en arène, ordre d'insertion (CP-49). */
#include "hash.h"

#include <string.h>

#include "object.h"

static size_t hash_bytes(const char *bytes, size_t len)
{
    /* FNV-1a 64 bits */
    uint64_t h = 1469598103934665603ULL;
    size_t i;

    for (i = 0; i < len; i++) {
        h ^= (unsigned char)bytes[i];
        h *= 1099511628211ULL;
    }
    return (size_t)(h % SP_HASH_BUCKETS);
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
    h->head = NULL;
    h->tail = NULL;
    h->count = 0;
    return h;
}

bool sp_hash_set(SpArena *a, SpHash *h, SpString *key, SpValue v)
{
    size_t b = hash_bytes(key->bytes, key->len);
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
    return true;
}

bool sp_hash_get(const SpHash *h, const SpString *key, SpValue *out)
{
    size_t b = hash_bytes(key->bytes, key->len);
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
