/* vector.c — CP-78 : voir vector.h. */
#include "vector.h"

#include <string.h>

SpVector *sp_vector_new(SpArena *a, size_t len)
{
    SpVector *v;

    if (len > SP_MAX_VECTOR_LEN) {
        return NULL;
    }
    v = sp_arena_alloc(a, sizeof(*v));
    if (v == NULL) {
        return NULL;
    }
    v->len = len;
    v->data = sp_arena_alloc_array(a, len, sizeof(double));
    if (v->data == NULL && len > 0) {
        return NULL;
    }
    if (len > 0) {
        memset(v->data, 0, len * sizeof(double));
    }
    return v;
}

SpIndexStatus sp_vector_get(const SpVector *v, int64_t index, double *out)
{
    size_t norm;

    if (v == NULL || out == NULL ||
        sp_array_normalize_index(v->len, index, &norm) != SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    *out = v->data[norm];
    return SP_INDEX_OK;
}

SpIndexStatus sp_vector_set(SpVector *v, int64_t index, double value)
{
    size_t norm;

    if (v == NULL ||
        sp_array_normalize_index(v->len, index, &norm) != SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    v->data[norm] = value;
    return SP_INDEX_OK;
}
