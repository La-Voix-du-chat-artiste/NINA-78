/* object.c — chaînes, tableaux, objets, classes, internage (CP-04).
 *
 * Toute allocation passe par l'arène ; croissance = nouveau buffer
 * alloué (mis à zéro), copie contrôlée, remplacement du pointeur
 * interne (DISCOVERY.md §8.3). L'ancien buffer reste dans l'arène :
 * consommation monotone assumée, aucune libération individuelle.
 */
#include "object.h"

#include <string.h>

#include "checked.h"
#include "config.h"

/* Les produits utilisés par les memcpy de croissance sont bornés par les
 * plafonds de config : preuve statique plutôt que contrôle runtime. */
_Static_assert(SP_MAX_ARRAY_LEN <= SIZE_MAX / sizeof(SpValue),
               "SP_MAX_ARRAY_LEN * sizeof(SpValue) doit tenir dans size_t");
_Static_assert(SP_MAX_INTERNED_NAMES <= SIZE_MAX / sizeof(SpInternEntry),
               "SP_MAX_INTERNED_NAMES * sizeof(SpInternEntry) doit tenir");
_Static_assert(SP_MAX_IVARS <= SIZE_MAX / sizeof(SpIvarSlot),
               "SP_MAX_IVARS * sizeof(SpIvarSlot) doit tenir");
_Static_assert(SP_MAX_INTERNED_NAMES <= (size_t)UINT32_MAX,
               "les identifiants internes doivent tenir dans uint32_t");
_Static_assert(SP_MAX_STRING_BYTES < SIZE_MAX,
               "SP_MAX_STRING_BYTES + 1 doit tenir dans size_t");

/* Croissance commune : double la capacité (min 4), plafonnée par
 * max_capacity. Retourne false si arène saturée ou plafond atteint. */
static bool grow_capacity(size_t current, size_t needed, size_t max_capacity,
                          size_t *out_cap)
{
    size_t cap;

    if (needed > max_capacity) {
        return false;
    }
    if (current == 0) {
        cap = 4;
    } else if (sp_checked_mul_size(current, 2, &cap) != SP_ARITH_OK) {
        cap = max_capacity; /* doublement impossible : plafond direct */
    }
    if (cap < needed) {
        cap = needed; /* le doublement ne suffit pas : au minimum requis */
    }
    if (cap > max_capacity) {
        cap = max_capacity;
    }
    if (cap < needed) {
        return false;
    }
    *out_cap = cap;
    return true;
}

/* --- SpString --- */

SpString *sp_string_new(SpArena *a)
{
    if (a == NULL) {
        return NULL;
    }
    return sp_arena_alloc(a, sizeof(SpString));
}

bool sp_string_from_bytes(SpArena *a, const char *bytes, size_t len,
                          SpString **out)
{
    SpString *s;

    if (a == NULL || (bytes == NULL && len > 0)) {
        return false;
    }
    if (len > SP_MAX_STRING_BYTES) {
        return false;
    }
    s = sp_string_new(a);
    if (s == NULL) {
        return false;
    }
    if (len > 0) {
        s->bytes = sp_arena_alloc_array(a, len, sizeof(char));
        if (s->bytes == NULL) {
            return false;
        }
        memcpy(s->bytes, bytes, len);
        s->len = len;
        s->capacity = len;
    }
    if (out != NULL) {
        *out = s;
    }
    return true;
}

bool sp_string_append(SpArena *a, SpString *s, const char *bytes, size_t len)
{
    size_t new_len;
    size_t cap;
    char *grown;

    if (a == NULL || s == NULL || (bytes == NULL && len > 0)) {
        return false;
    }
    if (sp_checked_add_size(s->len, len, &new_len) != SP_ARITH_OK ||
        new_len > SP_MAX_STRING_BYTES) {
        return false;
    }
    if (new_len <= s->capacity) {
        if (len > 0) {
            /* memmove : l'appelant peut ajouter une tranche de la
             * chaîne elle-même (chevauchement possible). */
            memmove(s->bytes + s->len, bytes, len);
        }
        s->len = new_len;
        return true;
    }
    if (!grow_capacity(s->capacity, new_len, SP_MAX_STRING_BYTES, &cap)) {
        return false;
    }
    grown = sp_arena_alloc_array(a, cap, sizeof(char));
    if (grown == NULL) {
        return false; /* *s inchangée, aucune écriture partielle */
    }
    if (s->len > 0) {
        memcpy(grown, s->bytes, s->len);
    }
    if (len > 0) {
        memcpy(grown + s->len, bytes, len);
    }
    s->bytes = grown;
    s->len = new_len;
    s->capacity = cap;
    return true;
}

bool sp_string_equal(const SpString *x, const SpString *y)
{
    if (x == y) {
        return true;
    }
    if (x == NULL || y == NULL || x->len != y->len) {
        return false;
    }
    if (x->len == 0) {
        return true;
    }
    return x->bytes != NULL && y->bytes != NULL &&
           memcmp(x->bytes, y->bytes, x->len) == 0;
}

size_t sp_string_length(const SpString *s)
{
    return s == NULL ? 0 : s->len;
}

/* --- SpArray --- */

SpArray *sp_array_new(SpArena *a)
{
    if (a == NULL) {
        return NULL;
    }
    return sp_arena_alloc(a, sizeof(SpArray));
}

bool sp_array_push(SpArena *a, SpArray *arr, SpValue v)
{
    size_t new_len;
    size_t cap;
    SpValue *grown;

    if (a == NULL || arr == NULL) {
        return false;
    }
    if (sp_checked_add_size(arr->len, 1, &new_len) != SP_ARITH_OK ||
        new_len > SP_MAX_ARRAY_LEN) {
        return false;
    }
    if (new_len <= arr->capacity) {
        arr->items[arr->len] = v;
        arr->len = new_len;
        return true;
    }
    if (!grow_capacity(arr->capacity, new_len, SP_MAX_ARRAY_LEN, &cap)) {
        return false;
    }
    grown = sp_arena_alloc_array(a, cap, sizeof(SpValue));
    if (grown == NULL) {
        return false;
    }
    if (arr->len > 0) {
        memcpy(grown, arr->items, arr->len * sizeof(SpValue));
    }
    arr->items = grown;
    arr->capacity = cap;
    arr->items[arr->len] = v;
    arr->len = new_len;
    return true;
}

bool sp_array_pop(SpArray *arr, SpValue *out)
{
    if (arr == NULL || arr->len == 0) {
        return false;
    }
    arr->len--;
    if (out != NULL) {
        *out = arr->items[arr->len];
    }
    return true;
}

SpIndexStatus sp_array_normalize_index(size_t len, int64_t index,
                                       size_t *pos)
{
    if (index < 0) {
        /* len <= -index <= len : l'index négatif est valide. La
         * conversion est sûre car |index| <= INT64_MAX <= len casté. */
        uint64_t back = (uint64_t)(-(index + 1)) + 1u; /* 1..INT64_MAX+1 */

        if ((uint64_t)len < back) {
            return SP_INDEX_OUT_OF_BOUNDS;
        }
        if (pos != NULL) {
            *pos = len - (size_t)back;
        }
        return SP_INDEX_OK;
    }
    if ((uint64_t)index >= (uint64_t)len) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    if (pos != NULL) {
        *pos = (size_t)index;
    }
    return SP_INDEX_OK;
}

SpIndexStatus sp_array_get(const SpArray *arr, int64_t index, SpValue *out)
{
    size_t pos;

    if (arr == NULL) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    if (sp_array_normalize_index(arr->len, index, &pos) !=
        SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    if (out != NULL) {
        *out = arr->items[pos];
    }
    return SP_INDEX_OK;
}

SpIndexStatus sp_array_set(SpArray *arr, int64_t index, SpValue v)
{
    size_t pos;

    if (arr == NULL) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    if (sp_array_normalize_index(arr->len, index, &pos) !=
        SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS; /* IndexError côté évaluateur */
    }
    arr->items[pos] = v;
    return SP_INDEX_OK;
}

bool sp_array_set_extend(SpArena *a, SpArray *arr, int64_t index,
                         SpValue v, SpIndexStatus *status)
{
    size_t pos;

    if (a == NULL || arr == NULL || status == NULL) {
        return false;
    }
    if (index >= 0 && (uint64_t)index == (uint64_t)arr->len) {
        /* index == len : ajout en fin (grammar.md §3, CP-10) */
        *status = SP_INDEX_OK;
        return sp_array_push(a, arr, v);
    }
    if (sp_array_normalize_index(arr->len, index, &pos) !=
        SP_INDEX_OK) {
        *status = SP_INDEX_OUT_OF_BOUNDS;
        return true;
    }
    arr->items[pos] = v;
    *status = SP_INDEX_OK;
    return true;
}

size_t sp_array_length(const SpArray *arr)
{
    return arr == NULL ? 0 : arr->len;
}

/* --- Internage --- */

bool sp_intern_init(SpIntern *t)
{
    if (t == NULL) {
        return false;
    }
    t->count = 0;
    t->capacity = 0;
    t->entries = NULL;
    return true;
}

bool sp_intern(SpIntern *t, SpArena *a, const char *name, size_t len,
               uint32_t *out_id)
{
    size_t i;
    size_t new_count;
    size_t cap;
    SpInternEntry *grown;

    if (t == NULL || a == NULL || (name == NULL && len > 0) ||
        out_id == NULL) {
        return false;
    }
    for (i = 0; i < t->count; i++) {
        if (t->entries[i].len == len &&
            (len == 0 ||
             memcmp(t->entries[i].bytes, name, len) == 0)) {
            *out_id = (uint32_t)i;
            return true;
        }
    }
    if (sp_checked_add_size(t->count, 1, &new_count) != SP_ARITH_OK ||
        new_count > SP_MAX_INTERNED_NAMES) {
        return false;
    }
    if (new_count > t->capacity) {
        if (!grow_capacity(t->capacity, new_count, SP_MAX_INTERNED_NAMES,
                           &cap)) {
            return false;
        }
        grown = sp_arena_alloc_array(a, cap, sizeof(SpInternEntry));
        if (grown == NULL) {
            return false;
        }
        if (t->count > 0) {
            memcpy(grown, t->entries, t->count * sizeof(SpInternEntry));
        }
        t->entries = grown;
        t->capacity = cap;
    }
    {
        size_t copy_size;
        char *copy;

        if (sp_checked_add_size(len, 1, &copy_size) != SP_ARITH_OK) {
            return false;
        }
        copy = sp_arena_alloc_array(a, copy_size, sizeof(char));
        if (copy == NULL) {
            return false;
        }
        if (len > 0) {
            memcpy(copy, name, len);
        }
        copy[len] = '\0';
        t->entries[t->count].bytes = copy;
        t->entries[t->count].len = len;
    }
    *out_id = (uint32_t)t->count;
    t->count = new_count;
    return true;
}

bool sp_intern_name(const SpIntern *t, uint32_t id, const char **bytes,
                    size_t *len)
{
    if (t == NULL || id >= t->count) {
        return false;
    }
    if (bytes != NULL) {
        *bytes = t->entries[id].bytes;
    }
    if (len != NULL) {
        *len = t->entries[id].len;
    }
    return true;
}

/* --- Classes et objets --- */

SpClass *sp_class_new(SpArena *a, uint32_t name, SpClass *super)
{
    SpClass *k;

    if (a == NULL) {
        return NULL;
    }
    k = sp_arena_alloc(a, sizeof(SpClass));
    if (k == NULL) {
        return NULL;
    }
    k->name = name;
    k->super = super;
    return k;
}

SpObject *sp_object_new(SpArena *a, SpClass *klass)
{
    SpObject *o;

    if (a == NULL) {
        return NULL;
    }
    o = sp_arena_alloc(a, sizeof(SpObject));
    if (o == NULL) {
        return NULL;
    }
    o->klass = klass;
    return o;
}

bool sp_object_get_ivar(const SpObject *o, uint32_t name, SpValue *out)
{
    size_t i;

    if (o == NULL || out == NULL) {
        return false;
    }
    for (i = 0; i < o->ivar_count; i++) {
        if (o->ivars[i].name == name) {
            *out = o->ivars[i].value;
            return true;
        }
    }
    *out = sp_value_nil(); /* ivar absente : nil */
    return true;
}

bool sp_object_set_ivar(SpArena *a, SpObject *o, uint32_t name, SpValue v)
{
    size_t i;
    size_t new_count;
    size_t cap;
    SpIvarSlot *grown;

    if (a == NULL || o == NULL) {
        return false;
    }
    for (i = 0; i < o->ivar_count; i++) {
        if (o->ivars[i].name == name) {
            o->ivars[i].value = v;
            return true;
        }
    }
    if (sp_checked_add_size(o->ivar_count, 1, &new_count) != SP_ARITH_OK ||
        new_count > SP_MAX_IVARS) {
        return false;
    }
    if (new_count > o->ivar_capacity) {
        if (!grow_capacity(o->ivar_capacity, new_count, SP_MAX_IVARS, &cap)) {
            return false;
        }
        grown = sp_arena_alloc_array(a, cap, sizeof(SpIvarSlot));
        if (grown == NULL) {
            return false;
        }
        if (o->ivar_count > 0) {
            memcpy(grown, o->ivars, o->ivar_count * sizeof(SpIvarSlot));
        }
        o->ivars = grown;
        o->ivar_capacity = cap;
    }
    o->ivars[o->ivar_count].name = name;
    o->ivars[o->ivar_count].value = v;
    o->ivar_count = new_count;
    return true;
}
