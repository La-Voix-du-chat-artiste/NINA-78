#include "ninaos/common.h"

const char *ninaos_status_string(NinaOsStatus status)
{
    switch (status) {
    case NINAOS_OK: return "ok";
    case NINAOS_ERR_INVALID: return "invalid argument or image";
    case NINAOS_ERR_LIMIT: return "limit reached";
    case NINAOS_ERR_OVERFLOW: return "arithmetic overflow";
    case NINAOS_ERR_UNSUPPORTED: return "unsupported on this target";
    case NINAOS_ERR_STATE: return "invalid state transition";
    case NINAOS_ERR_IO: return "I/O error";
    case NINAOS_ERR_PERMISSION: return "permission denied";
    case NINAOS_ERR_OOM: return "out of memory";
    case NINAOS_ERR_TYPE: return "type error";
    default: return "unknown status";
    }
}

bool ninaos_add_u32(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL || b > UINT32_MAX - a) {
        return false;
    }
    *out = a + b;
    return true;
}

bool ninaos_mul_u32(uint32_t a, uint32_t b, uint32_t *out)
{
    if (out == NULL || (a != 0 && b > UINT32_MAX / a)) {
        return false;
    }
    *out = a * b;
    return true;
}

bool ninaos_add_size(size_t a, size_t b, size_t *out)
{
    if (out == NULL || b > SIZE_MAX - a) {
        return false;
    }
    *out = a + b;
    return true;
}

bool ninaos_mul_size(size_t a, size_t b, size_t *out)
{
    if (out == NULL || (a != 0 && b > SIZE_MAX / a)) {
        return false;
    }
    *out = a * b;
    return true;
}

bool ninaos_align_up_u32(uint32_t value, uint32_t alignment, uint32_t *out)
{
    uint32_t adjusted;
    if (out == NULL || alignment == 0 ||
        (alignment & (alignment - 1)) != 0 ||
        !ninaos_add_u32(value, alignment - 1, &adjusted)) {
        return false;
    }
    *out = adjusted & ~(alignment - 1);
    return true;
}

uint32_t ninaos_read_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

int32_t ninaos_read_le_i32(const uint8_t *p)
{
    uint32_t raw = ninaos_read_le32(p);
    if (raw <= (uint32_t)INT32_MAX) {
        return (int32_t)raw;
    }
    /* Avoid an implementation-defined unsigned-to-signed conversion. */
    return -1 - (int32_t)(UINT32_MAX - raw);
}

uint64_t ninaos_read_le64(const uint8_t *p)
{
    return (uint64_t)ninaos_read_le32(p) |
           ((uint64_t)ninaos_read_le32(p + 4) << 32);
}

void ninaos_write_le32(uint8_t *p, uint32_t value)
{
    p[0] = (uint8_t)value;
    p[1] = (uint8_t)(value >> 8);
    p[2] = (uint8_t)(value >> 16);
    p[3] = (uint8_t)(value >> 24);
}

void ninaos_write_le64(uint8_t *p, uint64_t value)
{
    ninaos_write_le32(p, (uint32_t)value);
    ninaos_write_le32(p + 4, (uint32_t)(value >> 32));
}
