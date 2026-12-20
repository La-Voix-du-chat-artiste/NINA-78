#ifndef NINAOS_FRAMEBUFFER_H
#define NINAOS_FRAMEBUFFER_H

#include "platform.h"

typedef struct NinaOsDisplayConfig {
    uint32_t width;
    uint32_t height;
    uint8_t bytes_per_pixel;
    uint8_t cell_width;
    uint8_t cell_height;
    bool double_buffer;
} NinaOsDisplayConfig;

typedef struct NinaOsFramebuffer {
    NinaOsDisplayConfig config;
    uint8_t *storage;
    size_t capacity;
    size_t frame_size;
    size_t total_size;
    size_t cursor_x;
    size_t cursor_y;
    size_t cache_syncs;
    bool second_active;
    bool initialized;
} NinaOsFramebuffer;

NinaOsStatus framebuffer_measure(const NinaOsDisplayConfig *config,
                                 size_t *frame_size, size_t *total_size);
NinaOsStatus framebuffer_init(NinaOsFramebuffer *framebuffer,
                              const NinaOsDisplayConfig *config,
                              uint8_t *storage, size_t capacity);
NinaOsStatus framebuffer_clear(NinaOsFramebuffer *framebuffer);
/* Text output is not transactional: earlier characters may already be drawn.
 * A failing newline/wrap leaves the cursor unchanged; clear before reuse after
 * a LIMIT error. Only printable ASCII 32..126 and CR/LF are accepted. */
NinaOsStatus framebuffer_draw_text(NinaOsFramebuffer *framebuffer,
                                   const char *text, size_t length);
NinaOsStatus framebuffer_sync(NinaOsFramebuffer *framebuffer,
                              const NinaOsHal *hal);

#endif
