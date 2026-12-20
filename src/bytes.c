#include "bytes.h"

#include <string.h>

SpBytes *sp_bytes_new(SpArena *a, size_t len)
{
    SpBytes *bytes;

    if (a == NULL || len > SP_MAX_BYTES_LEN) {
        return NULL;
    }
    bytes = sp_arena_alloc(a, sizeof(*bytes));
    if (bytes == NULL) {
        return NULL;
    }
    bytes->len = len;
    bytes->data = NULL;
    if (len > 0) {
        bytes->data = sp_arena_alloc_array(a, len, sizeof(uint8_t));
        if (bytes->data == NULL) {
            return NULL;
        }
        memset(bytes->data, 0, len);
    }
    return bytes;
}

SpIndexStatus sp_bytes_get(const SpBytes *bytes, int64_t index, uint8_t *out)
{
    size_t pos;

    if (bytes == NULL || out == NULL ||
        sp_array_normalize_index(bytes->len, index, &pos) != SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    *out = bytes->data[pos];
    return SP_INDEX_OK;
}

SpIndexStatus sp_bytes_set(SpBytes *bytes, int64_t index, uint8_t value)
{
    size_t pos;

    if (bytes == NULL ||
        sp_array_normalize_index(bytes->len, index, &pos) != SP_INDEX_OK) {
        return SP_INDEX_OUT_OF_BOUNDS;
    }
    bytes->data[pos] = value;
    return SP_INDEX_OK;
}

size_t sp_bytes_length(const SpBytes *bytes)
{
    return bytes == NULL ? 0 : bytes->len;
}

const uint8_t *sp_bytes_data(const SpBytes *bytes)
{
    if (bytes == NULL || bytes->len == 0) {
        return NULL;
    }
    return bytes->data;
}
