#include "ninaos/framebuffer.h"

static const uint8_t glyph_space[7] = {0, 0, 0, 0, 0, 0, 0};
static const uint8_t glyph_n[7] = {0x11, 0x11, 0x19, 0x15, 0x13, 0x11, 0x11};
static const uint8_t glyph_i[7] = {0x1f, 0x04, 0x04, 0x04, 0x04, 0x04, 0x1f};
static const uint8_t glyph_a[7] = {0x0e, 0x11, 0x11, 0x1f, 0x11, 0x11, 0x11};
static const uint8_t glyph_slash[7] = {0x01, 0x02, 0x02, 0x04, 0x08, 0x08, 0x10};
static const uint8_t glyph_o[7] = {0x0e, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0e};
static const uint8_t glyph_s[7] = {0x0f, 0x10, 0x10, 0x0e, 0x01, 0x01, 0x1e};
static const uint8_t glyph_greater[7] = {0x10, 0x08, 0x04, 0x02, 0x04, 0x08, 0x10};
static const uint8_t glyph_h[7] = {0x10, 0x10, 0x16, 0x19, 0x11, 0x11, 0x11};
static const uint8_t glyph_e[7] = {0x00, 0x0e, 0x11, 0x1f, 0x10, 0x11, 0x0f};
static const uint8_t glyph_l[7] = {0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x1f};
static const uint8_t glyph_unknown[7] = {0x0e, 0x11, 0x01, 0x02, 0x04, 0x00, 0x04};

static const uint8_t *glyph_for(char c)
{
    switch (c) {
    case ' ': return glyph_space;
    case 'N': return glyph_n;
    case 'I': return glyph_i;
    case 'A': return glyph_a;
    case '/': return glyph_slash;
    case 'O': return glyph_o;
    case 'S': return glyph_s;
    case '>': return glyph_greater;
    case 'h': return glyph_h;
    case 'e': return glyph_e;
    case 'l': return glyph_l;
    case 'o': return glyph_o;
    default: return glyph_unknown;
    }
}

NinaOsStatus framebuffer_measure(const NinaOsDisplayConfig *config,
                                 size_t *frame_size, size_t *total_size)
{
    size_t pixels;
    size_t frame;
    size_t total;
    if (config == NULL || frame_size == NULL || total_size == NULL ||
        config->width == 0 || config->height == 0 ||
        (config->bytes_per_pixel != 2 && config->bytes_per_pixel != 3 &&
         config->bytes_per_pixel != 4)) {
        return NINAOS_ERR_INVALID;
    }
    if (!ninaos_mul_size((size_t)config->width, (size_t)config->height,
                         &pixels) ||
        !ninaos_mul_size(pixels, (size_t)config->bytes_per_pixel, &frame)) {
        return NINAOS_ERR_OVERFLOW;
    }
    total = frame;
    if (config->double_buffer && !ninaos_mul_size(frame, 2, &total)) {
        return NINAOS_ERR_OVERFLOW;
    }
    *frame_size = frame;
    *total_size = total;
    return NINAOS_OK;
}

NinaOsStatus framebuffer_init(NinaOsFramebuffer *framebuffer,
                              const NinaOsDisplayConfig *config,
                              uint8_t *storage, size_t capacity)
{
    size_t frame_size;
    size_t total_size;
    NinaOsStatus status;
    if (framebuffer == NULL || config == NULL || storage == NULL ||
        config->cell_width < 5 || config->cell_height < 7 ||
        config->width < config->cell_width ||
        config->height < config->cell_height) {
        return NINAOS_ERR_INVALID;
    }
    status = framebuffer_measure(config, &frame_size, &total_size);
    if (status != NINAOS_OK) {
        return status;
    }
    if (capacity < total_size) {
        return NINAOS_ERR_LIMIT;
    }
    *framebuffer = (NinaOsFramebuffer){0};
    framebuffer->config = *config;
    framebuffer->storage = storage;
    framebuffer->capacity = capacity;
    framebuffer->frame_size = frame_size;
    framebuffer->total_size = total_size;
    framebuffer->initialized = true;
    return framebuffer_clear(framebuffer);
}

NinaOsStatus framebuffer_clear(NinaOsFramebuffer *framebuffer)
{
    size_t i;
    if (framebuffer == NULL || !framebuffer->initialized ||
        framebuffer->storage == NULL) {
        return NINAOS_ERR_STATE;
    }
    for (i = 0; i < framebuffer->total_size; i++) {
        framebuffer->storage[i] = 0;
    }
    framebuffer->cursor_x = 0;
    framebuffer->cursor_y = 0;
    framebuffer->second_active = false;
    framebuffer->cache_syncs = 0;
    return NINAOS_OK;
}

static NinaOsStatus draw_pixel(NinaOsFramebuffer *framebuffer, size_t x,
                               size_t y)
{
    size_t row;
    size_t column;
    size_t offset;
    size_t active_base;
    size_t bpp = framebuffer->config.bytes_per_pixel;
    if (x >= framebuffer->config.width || y >= framebuffer->config.height) {
        return NINAOS_ERR_LIMIT;
    }
    if (!ninaos_mul_size(y, (size_t)framebuffer->config.width, &row) ||
        !ninaos_add_size(row, x, &row) ||
        !ninaos_mul_size(row, bpp, &offset)) {
        return NINAOS_ERR_OVERFLOW;
    }
    active_base = framebuffer->second_active ? framebuffer->frame_size : 0;
    for (column = 0; column < bpp; column++) {
        size_t active_offset;
        if (!ninaos_add_size(offset, column, &active_offset) ||
            !ninaos_add_size(active_offset, active_base, &active_offset) ||
            active_offset >= framebuffer->total_size) {
            return NINAOS_ERR_LIMIT;
        }
        framebuffer->storage[active_offset] = 0xff;
        if (framebuffer->config.double_buffer) {
            size_t other = active_offset >= framebuffer->frame_size ?
                           active_offset - framebuffer->frame_size :
                           active_offset + framebuffer->frame_size;
            if (other >= framebuffer->total_size) {
                return NINAOS_ERR_LIMIT;
            }
            framebuffer->storage[other] = 0xff;
        }
    }
    return NINAOS_OK;
}

NinaOsStatus framebuffer_draw_text(NinaOsFramebuffer *framebuffer,
                                   const char *text, size_t length)
{
    size_t i;
    if (framebuffer == NULL || !framebuffer->initialized ||
        (length != 0 && text == NULL)) {
        return NINAOS_ERR_STATE;
    }
    for (i = 0; i < length; i++) {
        char c = text[i];
        const uint8_t *glyph;
        size_t scale_x;
        size_t scale_y;
        size_t row;
        size_t column;
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            size_t next_y;
            if (framebuffer->cursor_y > SIZE_MAX - framebuffer->config.cell_height) {
                return NINAOS_ERR_OVERFLOW;
            }
            next_y = framebuffer->cursor_y + framebuffer->config.cell_height;
            if (next_y >
                framebuffer->config.height - framebuffer->config.cell_height) {
                return NINAOS_ERR_LIMIT;
            }
            /* Commit the cursor only after the complete newline is valid. */
            framebuffer->cursor_x = 0;
            framebuffer->cursor_y = next_y;
            continue;
        }
        if ((uint8_t)c < 32 || (uint8_t)c > 126) {
            return NINAOS_ERR_UNSUPPORTED;
        }
        if (framebuffer->cursor_x >
            framebuffer->config.width - framebuffer->config.cell_width) {
            size_t next_y;
            if (framebuffer->cursor_y > SIZE_MAX -
                framebuffer->config.cell_height) {
                return NINAOS_ERR_OVERFLOW;
            }
            next_y = framebuffer->cursor_y + framebuffer->config.cell_height;
            if (next_y >
                framebuffer->config.height - framebuffer->config.cell_height) {
                return NINAOS_ERR_LIMIT;
            }
            framebuffer->cursor_x = 0;
            framebuffer->cursor_y = next_y;
        }
        if (framebuffer->cursor_y >
            framebuffer->config.height - framebuffer->config.cell_height) {
            return NINAOS_ERR_LIMIT;
        }
        glyph = glyph_for(c);
        scale_x = framebuffer->config.cell_width / 5u;
        scale_y = framebuffer->config.cell_height / 7u;
        if (scale_x == 0 || scale_y == 0) {
            return NINAOS_ERR_STATE;
        }
        for (row = 0; row < 7; row++) {
            size_t sy;
            for (column = 0; column < 5; column++) {
                size_t sx;
                if ((glyph[row] & (uint8_t)(1u << (4 - column))) == 0) {
                    continue;
                }
                for (sy = 0; sy < scale_y; sy++) {
                    for (sx = 0; sx < scale_x; sx++) {
                        NinaOsStatus status = draw_pixel(
                            framebuffer,
                            framebuffer->cursor_x + column * scale_x + sx,
                            framebuffer->cursor_y + row * scale_y + sy);
                        if (status != NINAOS_OK) {
                            return status;
                        }
                    }
                }
            }
        }
        framebuffer->cursor_x += framebuffer->config.cell_width;
    }
    return NINAOS_OK;
}

NinaOsStatus framebuffer_sync(NinaOsFramebuffer *framebuffer,
                              const NinaOsHal *hal)
{
    uint8_t *active;
    NinaOsStatus status;
    if (framebuffer == NULL || !framebuffer->initialized || hal == NULL ||
        hal->cache_sync == NULL) {
        return NINAOS_ERR_INVALID;
    }
    active = framebuffer->storage +
             (framebuffer->second_active ? framebuffer->frame_size : 0);
    status = hal->cache_sync(hal->ctx, active, framebuffer->frame_size);
    if (status != NINAOS_OK) {
        return status;
    }
    framebuffer->cache_syncs++;
    if (framebuffer->config.double_buffer) {
        framebuffer->second_active = !framebuffer->second_active;
    }
    return NINAOS_OK;
}
