#ifndef NINAOS_COMMON_H
#define NINAOS_COMMON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    NINAOS_OK = 0,
    NINAOS_ERR_INVALID = -1,
    NINAOS_ERR_LIMIT = -2,
    NINAOS_ERR_OVERFLOW = -3,
    NINAOS_ERR_UNSUPPORTED = -4,
    NINAOS_ERR_STATE = -5,
    NINAOS_ERR_IO = -6,
    NINAOS_ERR_PERMISSION = -7,
    NINAOS_ERR_OOM = -8,
    NINAOS_ERR_TYPE = -9
} NinaOsStatus;

const char *ninaos_status_string(NinaOsStatus status);

bool ninaos_add_u32(uint32_t a, uint32_t b, uint32_t *out);
bool ninaos_mul_u32(uint32_t a, uint32_t b, uint32_t *out);
bool ninaos_add_size(size_t a, size_t b, size_t *out);
bool ninaos_mul_size(size_t a, size_t b, size_t *out);
/* alignment must be a nonzero power of two; the byte helpers require a
 * readable/writable pointer to at least the accessed width. */
bool ninaos_align_up_u32(uint32_t value, uint32_t alignment, uint32_t *out);

uint32_t ninaos_read_le32(const uint8_t *p);
int32_t ninaos_read_le_i32(const uint8_t *p);
uint64_t ninaos_read_le64(const uint8_t *p);
void ninaos_write_le32(uint8_t *p, uint32_t value);
void ninaos_write_le64(uint8_t *p, uint64_t value);

#endif
