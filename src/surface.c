/* surface.c — host C implementations of the NeXS31 native surface
 * operations (bit-exact with target/rv32/rv32_ref.c and the original NINA
 * loops). No allocation; everything is stack/static. */
#include "surface.h"

#include <limits.h>

static int64_t surface_floor_div(int64_t a, int64_t b)
{
    int64_t q = a / b;
    int64_t r = a % b;

    if (r != 0 && ((r < 0) != (b < 0))) {
        q--;
    }
    return q;
}

/* NINA NXAsset#ceil_div1024: positive ceil, negative floor(v/1024). */
static int64_t surface_ceil_div1024(int64_t v)
{
    if (v >= 0) {
        return (v + 1023) / 1024;
    }
    return surface_floor_div(v, 1024);
}

static void surface_put_pixel(uint8_t *p, uint32_t rgba)
{
    uint32_t r = rgba & 0xFFu;
    uint32_t g = (rgba >> 8) & 0xFFu;
    uint32_t b = (rgba >> 16) & 0xFFu;
    uint32_t a = (rgba >> 24) & 0xFFu;
    uint32_t da, inv, out_a;

    if (a >= 255u) {
        p[0] = (uint8_t)r;
        p[1] = (uint8_t)g;
        p[2] = (uint8_t)b;
        p[3] = 255u;
        return;
    }
    if (a == 0u) {
        return;
    }
    da = p[3];
    if (da == 0u) {
        p[0] = (uint8_t)r;
        p[1] = (uint8_t)g;
        p[2] = (uint8_t)b;
        p[3] = (uint8_t)a;
        return;
    }
    inv = 255u - a;
    out_a = (a * 255u + da * inv) / 255u;
    if (out_a == 0u) {
        return;
    }
    p[0] = (uint8_t)((r * a * 255u + (uint32_t)p[0] * da * inv) /
                     (out_a * 255u));
    p[1] = (uint8_t)((g * a * 255u + (uint32_t)p[1] * da * inv) /
                     (out_a * 255u));
    p[2] = (uint8_t)((b * a * 255u + (uint32_t)p[2] * da * inv) /
                     (out_a * 255u));
    p[3] = (uint8_t)out_a;
}

bool sp_surface_fill_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint32_t rgba)
{
    int64_t row, col;

    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 4 || x < 0 || y < 0 || w < 0 ||
        h < 0 || (int64_t)x + (int64_t)w > (int64_t)width ||
        (int64_t)y + (int64_t)h > (int64_t)height ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    for (row = y; row < (int64_t)y + h; row++) {
        uint8_t *p = pixels + (size_t)row * (size_t)stride +
                     (size_t)x * 4u;

        for (col = 0; col < w; col++) {
            p[0] = (uint8_t)(rgba & 0xFFu);
            p[1] = (uint8_t)((rgba >> 8) & 0xFFu);
            p[2] = (uint8_t)((rgba >> 16) & 0xFFu);
            p[3] = (uint8_t)((rgba >> 24) & 0xFFu);
            p += 4;
        }
    }
    return true;
}

bool sp_surface_fill_rgb565(uint8_t *pixels, size_t pixels_len, int32_t stride,
                            int32_t width, int32_t height, int32_t x, int32_t y,
                            int32_t w, int32_t h, uint32_t rgb565)
{
    int64_t row, col;
    uint8_t lo = (uint8_t)(rgb565 & 0xFFu);
    uint8_t hi = (uint8_t)((rgb565 >> 8) & 0xFFu);

    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 2 || x < 0 || y < 0 || w < 0 ||
        h < 0 || (int64_t)x + (int64_t)w > (int64_t)width ||
        (int64_t)y + (int64_t)h > (int64_t)height ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    for (row = y; row < (int64_t)y + h; row++) {
        uint8_t *p = pixels + (size_t)row * (size_t)stride +
                     (size_t)x * 2u;

        for (col = 0; col < w; col++) {
            p[0] = lo;
            p[1] = hi;
            p += 2;
        }
    }
    return true;
}

bool sp_surface_rect_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b,
                          uint8_t a)
{
    int32_t x0, y0, x1, y1;
    int32_t row, col;
    uint32_t rgba = (uint32_t)r | ((uint32_t)g << 8) |
                    ((uint32_t)b << 16) | ((uint32_t)a << 24);

    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 4 || w <= 0 || h <= 0 ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    x0 = x;
    if (x0 < 0) {
        x0 = 0;
    }
    x1 = x + w;
    if (x1 > width) {
        x1 = width;
    }
    y0 = y;
    if (y0 < 0) {
        y0 = 0;
    }
    y1 = y + h;
    if (y1 > height) {
        y1 = height;
    }
    if (x1 <= x0 || y1 <= y0) {
        return true;
    }
    for (row = y0; row < y1; row++) {
        uint8_t *p = pixels + (size_t)row * (size_t)stride +
                     (size_t)x0 * 4u;

        for (col = x0; col < x1; col++) {
            surface_put_pixel(p, rgba);
            p += 4;
        }
    }
    return true;
}

bool sp_surface_text_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t clip_x,
                          int32_t clip_y, int32_t clip_w, int32_t clip_h,
                          int32_t x, int32_t y, const uint8_t *text,
                          size_t text_len, const uint8_t *font, size_t font_len,
                          int32_t scale, uint8_t r, uint8_t g, uint8_t b,
                          uint8_t a)
{
    size_t i;

    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 4 || scale <= 0 || font == NULL ||
        font_len < 665u || (text == NULL && text_len > 0) ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    if (clip_w <= 0 || clip_h <= 0) {
        return true;
    }
    for (i = 0; i < text_len; i++) {
        int code = (int)text[i];
        int base;
        int row;

        if (code < 32 || code > 126) {
            continue;
        }
        base = (code - 32) * 7;
        for (row = 0; row < 7; row++) {
            int mask = (int)font[base + row] - 48;
            int col;

            for (col = 0; col < 5; col++) {
                int64_t px, py, qx, qy;

                if ((mask / (16 >> col)) % 2 != 1) {
                    continue;
                }
                px = (int64_t)x + (int64_t)i * 6 * scale + col * scale;
                py = (int64_t)y + (int64_t)row * scale;
                for (qy = py; qy < py + scale; qy++) {
                    if (qy < clip_y || qy >= (int64_t)clip_y + clip_h ||
                        qy < 0 || qy >= height) {
                        continue;
                    }
                    for (qx = px; qx < px + scale; qx++) {
                        uint8_t *p;

                        if (qx < clip_x ||
                            qx >= (int64_t)clip_x + clip_w || qx < 0 ||
                            qx >= width) {
                            continue;
                        }
                        p = pixels + (size_t)qy * (size_t)stride +
                            (size_t)qx * 4u;
                        p[0] = r;
                        p[1] = g;
                        p[2] = b;
                        p[3] = a;
                    }
                }
            }
        }
    }
    return true;
}

bool sp_surface_text_rgb565(uint8_t *pixels, size_t pixels_len, int32_t stride,
                            int32_t width, int32_t height, int32_t clip_x,
                            int32_t clip_y, int32_t clip_w, int32_t clip_h,
                            int32_t x, int32_t y, const uint8_t *text,
                            size_t text_len, const uint8_t *font,
                            size_t font_len, int32_t scale, uint8_t r,
                            uint8_t g, uint8_t b, uint8_t a)
{
    size_t i;
    uint32_t packed = (((uint32_t)r >> 3) << 11) |
                      (((uint32_t)g >> 2) << 5) | ((uint32_t)b >> 3);
    uint8_t lo = (uint8_t)(packed & 0xFFu);
    uint8_t hi = (uint8_t)((packed >> 8) & 0xFFu);

    (void)a;
    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * 2 || scale <= 0 || font == NULL ||
        font_len < 665u || (text == NULL && text_len > 0) ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    if (clip_w <= 0 || clip_h <= 0) {
        return true;
    }
    for (i = 0; i < text_len; i++) {
        int code = (int)text[i];
        int base;
        int row;

        if (code < 32 || code > 126) {
            continue;
        }
        base = (code - 32) * 7;
        for (row = 0; row < 7; row++) {
            int mask = (int)font[base + row] - 48;
            int col;

            for (col = 0; col < 5; col++) {
                int64_t px, py, qx, qy;

                if ((mask / (16 >> col)) % 2 != 1) {
                    continue;
                }
                px = (int64_t)x + (int64_t)i * 6 * scale + col * scale;
                py = (int64_t)y + (int64_t)row * scale;
                for (qy = py; qy < py + scale; qy++) {
                    if (qy < clip_y || qy >= (int64_t)clip_y + clip_h ||
                        qy < 0 || qy >= height) {
                        continue;
                    }
                    for (qx = px; qx < px + scale; qx++) {
                        uint8_t *p;

                        if (qx < clip_x ||
                            qx >= (int64_t)clip_x + clip_w || qx < 0 ||
                            qx >= width) {
                            continue;
                        }
                        p = pixels + (size_t)qy * (size_t)stride +
                            (size_t)qx * 2u;
                        p[0] = lo;
                        p[1] = hi;
                    }
                }
            }
        }
    }
    return true;
}

static bool surface_text_cells_common(uint8_t *pixels, size_t pixels_len,
                                      int32_t stride, int32_t width,
                                      int32_t height, int32_t x, int32_t y,
                                      const uint8_t *text, size_t text_len,
                                      const uint8_t *font, size_t font_len,
                                      int32_t cell_w, int32_t cell_h, uint8_t r,
                                      uint8_t g, uint8_t b, uint8_t a,
                                      bool rgb565)
{
    size_t i;
    int64_t bpp = rgb565 ? 2 : 4;
    uint32_t packed = (((uint32_t)r >> 3) << 11) |
                      (((uint32_t)g >> 2) << 5) | ((uint32_t)b >> 3);
    uint8_t lo = (uint8_t)(packed & 0xFFu);
    uint8_t hi = (uint8_t)((packed >> 8) & 0xFFu);

    if (pixels == NULL || width <= 0 || height <= 0 ||
        (int64_t)stride < (int64_t)width * bpp || cell_w <= 0 || cell_h <= 0 ||
        font == NULL || font_len < 665u || (text == NULL && text_len > 0) ||
        (uint64_t)stride * (uint64_t)height > (uint64_t)pixels_len) {
        return false;
    }
    for (i = 0; i < text_len; i++) {
        int code = (int)text[i];
        int base;
        int row;

        if (code < 32 || code > 126) {
            continue;
        }
        base = (code - 32) * 7;
        for (row = 0; row < 7; row++) {
            int mask = (int)font[base + row] - 48;
            int col;

            for (col = 0; col < 5; col++) {
                int64_t px, py;
                uint8_t *p;

                if ((mask / (16 >> col)) % 2 != 1) {
                    continue;
                }
                px = (int64_t)x + (int64_t)i * cell_w +
                     ((int64_t)col * cell_w) / 5;
                py = (int64_t)y + ((int64_t)row * cell_h) / 7;
                if (px < 0 || px >= width || py < 0 || py >= height) {
                    continue;
                }
                p = pixels + (size_t)py * (size_t)stride +
                    (size_t)px * (size_t)bpp;
                if (rgb565) {
                    p[0] = lo;
                    p[1] = hi;
                } else {
                    p[0] = r;
                    p[1] = g;
                    p[2] = b;
                    p[3] = a;
                }
            }
        }
    }
    return true;
}

bool sp_surface_text_cells_rgba(uint8_t *pixels, size_t pixels_len,
                                int32_t stride, int32_t width, int32_t height,
                                int32_t x, int32_t y, const uint8_t *text,
                                size_t text_len, const uint8_t *font,
                                size_t font_len, int32_t cell_w,
                                int32_t cell_h, uint8_t r, uint8_t g,
                                uint8_t b, uint8_t a)
{
    return surface_text_cells_common(pixels, pixels_len, stride, width, height,
                                     x, y, text, text_len, font, font_len,
                                     cell_w, cell_h, r, g, b, a, false);
}

bool sp_surface_text_cells_rgb565(uint8_t *pixels, size_t pixels_len,
                                  int32_t stride, int32_t width,
                                  int32_t height, int32_t x, int32_t y,
                                  const uint8_t *text, size_t text_len,
                                  const uint8_t *font, size_t font_len,
                                  int32_t cell_w, int32_t cell_h, uint8_t r,
                                  uint8_t g, uint8_t b, uint8_t a)
{
    return surface_text_cells_common(pixels, pixels_len, stride, width, height,
                                     x, y, text, text_len, font, font_len,
                                     cell_w, cell_h, r, g, b, a, true);
}

static bool surface_blit_common(uint8_t *dst, size_t dst_len, int32_t stride,
                                int32_t dst_width, int32_t dst_height,
                                int32_t clip_x, int32_t clip_y, int32_t clip_w,
                                int32_t clip_h, const uint8_t *src,
                                size_t src_len, int32_t src_width,
                                int32_t src_height, int32_t x, int32_t y,
                                int32_t scale, bool rgb565)
{
    int64_t out_w, out_h, dy, dx;
    int64_t bpp = rgb565 ? 2 : 4;

    if (dst_width <= 0 || dst_height <= 0 ||
        (int64_t)stride < (int64_t)dst_width * bpp || scale <= 0 ||
        (uint64_t)stride * (uint64_t)dst_height > (uint64_t)dst_len ||
        (dst == NULL && dst_len > 0)) {
        return false;
    }
    if (clip_w <= 0 || clip_h <= 0) {
        return true;
    }
    if (src_width <= 0 || src_height <= 0) {
        return true;
    }
    if (src == NULL ||
        (uint64_t)src_width * (uint64_t)src_height * 4u > (uint64_t)src_len) {
        return false;
    }
    out_w = (int64_t)src_width * scale;
    out_h = (int64_t)src_height * scale;
    for (dy = 0; dy < out_h; dy++) {
        int64_t qy = (int64_t)y + dy;
        uint8_t *row;

        if (qy < clip_y || qy >= (int64_t)clip_y + clip_h || qy < 0 ||
            qy >= dst_height) {
            continue;
        }
        row = dst + (size_t)qy * (size_t)stride;
        for (dx = 0; dx < out_w; dx++) {
            int64_t qx = (int64_t)x + dx;
            int64_t sp;
            uint32_t sa;
            uint8_t *pos;

            if (qx < clip_x || qx >= (int64_t)clip_x + clip_w || qx < 0 ||
                qx >= dst_width) {
                continue;
            }
            sp = ((dy / scale) * (int64_t)src_width + (dx / scale)) * 4;
            sa = src[sp + 3];
            if (sa == 0u) {
                continue;
            }
            if (rgb565) {
                uint32_t pixel =
                    ((uint32_t)src[sp] >> 3) << 11 |
                    ((uint32_t)src[sp + 1] >> 2) << 5 |
                    ((uint32_t)src[sp + 2] >> 3);

                pos = row + (size_t)qx * 2u;
                pos[0] = (uint8_t)(pixel & 0xFFu);
                pos[1] = (uint8_t)((pixel >> 8) & 0xFFu);
            } else {
                pos = row + (size_t)qx * 4u;
                if (sa == 255u) {
                    pos[0] = src[sp];
                    pos[1] = src[sp + 1];
                    pos[2] = src[sp + 2];
                    pos[3] = 255u;
                } else {
                    uint32_t inv = 255u - sa;

                    pos[0] = (uint8_t)(((uint32_t)src[sp] * sa +
                                        (uint32_t)pos[0] * inv) /
                                       255u);
                    pos[1] = (uint8_t)(((uint32_t)src[sp + 1] * sa +
                                        (uint32_t)pos[1] * inv) /
                                       255u);
                    pos[2] = (uint8_t)(((uint32_t)src[sp + 2] * sa +
                                        (uint32_t)pos[2] * inv) /
                                       255u);
                }
            }
        }
    }
    return true;
}

bool sp_surface_blit_rgba(uint8_t *dst, size_t dst_len, int32_t dst_stride,
                          int32_t dst_width, int32_t dst_height,
                          int32_t clip_x, int32_t clip_y, int32_t clip_w,
                          int32_t clip_h, const uint8_t *src, size_t src_len,
                          int32_t src_width, int32_t src_height, int32_t x,
                          int32_t y, int32_t scale)
{
    return surface_blit_common(dst, dst_len, dst_stride, dst_width, dst_height,
                               clip_x, clip_y, clip_w, clip_h, src, src_len,
                               src_width, src_height, x, y, scale, false);
}

bool sp_surface_blit_rgb565(uint8_t *dst, size_t dst_len, int32_t dst_stride,
                            int32_t dst_width, int32_t dst_height,
                            int32_t clip_x, int32_t clip_y, int32_t clip_w,
                            int32_t clip_h, const uint8_t *src, size_t src_len,
                            int32_t src_width, int32_t src_height, int32_t x,
                            int32_t y, int32_t scale)
{
    return surface_blit_common(dst, dst_len, dst_stride, dst_width, dst_height,
                               clip_x, clip_y, clip_w, clip_h, src, src_len,
                               src_width, src_height, x, y, scale, true);
}

bool sp_surface_raster_poly(uint8_t *pixels, size_t pixels_len, int32_t width,
                            int32_t height, const int32_t *xs,
                            const int32_t *ys, int32_t count, uint32_t rgba)
{
    int64_t scratch[SP_SURFACE_POLY_MAX * 2];
    int32_t y;

    if (pixels == NULL || xs == NULL || ys == NULL || count < 3 ||
        count > SP_SURFACE_POLY_MAX || width <= 0 || height <= 0 ||
        (uint64_t)width * (uint64_t)height * 4u > (uint64_t)pixels_len) {
        return false;
    }
    for (y = 0; y < height; y++) {
        int64_t yc2 = 2 * (int64_t)y + 1;
        int32_t n_inter = 0;
        int32_t i, j, k;

        for (i = 0; i < count; i++) {
            int64_t x1 = xs[i];
            int64_t y1 = ys[i];
            int64_t x2, y2, y1c, y2c, xfp;
            int cross = 0;

            j = i + 1;
            if (j >= count) {
                j = 0;
            }
            x2 = xs[j];
            y2 = ys[j];
            y1c = 2 * y1;
            y2c = 2 * y2;
            if (y1c <= yc2 && yc2 < y2c) {
                cross = 1;
            } else if (y2c <= yc2 && yc2 < y1c) {
                cross = 1;
            }
            if (cross == 0) {
                continue;
            }
            {
                int64_t num = (x2 - x1) * (yc2 - y1c);
                int64_t den = y2c - y1c;

                xfp = x1 * 1024 + surface_floor_div(num * 1024, den);
            }
            scratch[n_inter++] = xfp;
        }
        for (i = 1; i < n_inter; i++) {
            int64_t key = scratch[i];

            j = i - 1;
            while (j >= 0 && scratch[j] > key) {
                scratch[j + 1] = scratch[j];
                j--;
            }
            scratch[j + 1] = key;
        }
        k = 0;
        while (k + 1 < n_inter) {
            int64_t left = scratch[k];
            int64_t right = scratch[k + 1];
            int64_t start_x = surface_ceil_div1024(left - 512);
            int64_t end_x = surface_ceil_div1024(right - 512);
            int64_t px;

            if (start_x < 0) {
                start_x = 0;
            }
            if (end_x > width) {
                end_x = width;
            }
            for (px = start_x; px < end_x; px++) {
                uint8_t *p = pixels + (size_t)y * (size_t)width * 4u +
                             (size_t)px * 4u;

                surface_put_pixel(p, rgba);
            }
            k += 2;
        }
    }
    return true;
}
