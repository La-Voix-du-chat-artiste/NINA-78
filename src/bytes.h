/* bytes.h — fixed-length, arena-owned mutable byte storage.
 *
 * Bytes is a native value used by the graphics surface and other binary
 * data paths. It never exposes a raw pointer to NINA code; C adapters use
 * the checked accessors or the const data view for a synchronous call.
 */
#ifndef SP_BYTES_H
#define SP_BYTES_H

#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "object.h"

#define SP_MAX_BYTES_LEN ((size_t)64 * 1024 * 1024)

typedef struct SpBytes {
    size_t len;
    uint8_t *data; /* arena-owned; NULL when len == 0 */
} SpBytes;

/* Allocate a zero-filled fixed-length buffer. NULL on invalid input, limit,
 * or arena exhaustion. The buffer never grows. */
SpBytes *sp_bytes_new(SpArena *a, size_t len);

/* Ruby-style normalized indexing, including negative indices. */
SpIndexStatus sp_bytes_get(const SpBytes *bytes, int64_t index, uint8_t *out);
SpIndexStatus sp_bytes_set(SpBytes *bytes, int64_t index, uint8_t value);

size_t sp_bytes_length(const SpBytes *bytes);
/* Synchronous native adapter view. NULL for a null/empty buffer. The caller
 * must not retain the pointer after the owning arena or buffer is released. */
const uint8_t *sp_bytes_data(const SpBytes *bytes);

#endif /* SP_BYTES_H */
