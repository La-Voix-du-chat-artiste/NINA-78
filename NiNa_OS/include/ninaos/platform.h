#ifndef NINAOS_PLATFORM_H
#define NINAOS_PLATFORM_H

#include "common.h"

/* Target ports are supplied by the board package. Host tests provide fakes.
 * No callback is allowed to allocate or call back into the scheduler. */
typedef struct NinaOsHal {
    void *ctx;
    NinaOsStatus (*led_write)(void *ctx, bool on);
    NinaOsStatus (*uart_write)(void *ctx, const uint8_t *data, size_t length);
    NinaOsStatus (*uart_read)(void *ctx, uint8_t *data, size_t capacity,
                              size_t *length);
    NinaOsStatus (*reset)(void *ctx);
    NinaOsStatus (*cache_sync)(void *ctx, void *buffer, size_t length);
} NinaOsHal;

#endif
