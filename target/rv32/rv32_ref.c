/* rv32_ref.c — portable C reference for the RV32 assembly kernels.
 *
 * Bit-exact port of the hot paths in lib/nexs31.nina (NXCanvas#fill,
 * NXCanvas#draw_bitmap bpp==4 and bpp==2, and the RGB565 present pack).
 */
#include "rv32.h"

void rv32_ref_fill_rect(const Rv32Surface *s, int32_t x, int32_t y, int32_t w,
                        int32_t h, uint32_t rgba)
{
    int32_t x0, y0, x1, y1;
    int32_t row, col;

    if (s == NULL || s->pixels == NULL || w <= 0 || h <= 0 ||
        s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    x0 = x;
    if (x0 < s->clip_x) {
        x0 = s->clip_x;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    x1 = x + w;
    if (x1 > s->clip_x + s->clip_w) {
        x1 = s->clip_x + s->clip_w;
    }
    if (x1 > s->width) {
        x1 = s->width;
    }
    y0 = y;
    if (y0 < s->clip_y) {
        y0 = s->clip_y;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    y1 = y + h;
    if (y1 > s->clip_y + s->clip_h) {
        y1 = s->clip_y + s->clip_h;
    }
    if (y1 > s->height) {
        y1 = s->height;
    }
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    for (row = y0; row < y1; row++) {
        uint8_t *p = s->pixels + (int32_t)row * s->pitch + (int32_t)x0 * 4;

        for (col = x0; col < x1; col++) {
            p[0] = (uint8_t)(rgba & 0xFFu);
            p[1] = (uint8_t)((rgba >> 8) & 0xFFu);
            p[2] = (uint8_t)((rgba >> 16) & 0xFFu);
            p[3] = (uint8_t)((rgba >> 24) & 0xFFu);
            p += 4;
        }
    }
}

void rv32_ref_fill_rgb565(const Rv32Surface *s, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint32_t rgb565)
{
    int32_t x0, y0, x1, y1;
    int32_t row, col;

    if (s == NULL || s->pixels == NULL || w <= 0 || h <= 0 ||
        s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    x0 = x;
    if (x0 < s->clip_x) {
        x0 = s->clip_x;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    x1 = x + w;
    if (x1 > s->clip_x + s->clip_w) {
        x1 = s->clip_x + s->clip_w;
    }
    if (x1 > s->width) {
        x1 = s->width;
    }
    y0 = y;
    if (y0 < s->clip_y) {
        y0 = s->clip_y;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    y1 = y + h;
    if (y1 > s->clip_y + s->clip_h) {
        y1 = s->clip_y + s->clip_h;
    }
    if (y1 > s->height) {
        y1 = s->height;
    }
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    for (row = y0; row < y1; row++) {
        uint8_t *p = s->pixels + (int32_t)row * s->pitch + (int32_t)x0 * 2;

        for (col = x0; col < x1; col++) {
            p[0] = (uint8_t)(rgb565 & 0xFFu);
            p[1] = (uint8_t)((rgb565 >> 8) & 0xFFu);
            p += 2;
        }
    }
}

/* Copy an RGB565 rectangle from a tightly/pitch-strided source to an RGB565
 * surface (clipped to the surface clip rect + bounds). Used by the target
 * headless present path for format-1 (RGB565) sessions. */
void rv32_ref_copy_rgb565(const Rv32Surface *s, const uint8_t *src,
                          int32_t src_pitch, int32_t x, int32_t y, int32_t w,
                          int32_t h)
{
    int32_t x0, y0, x1, y1;
    int32_t row, col;

    if (s == NULL || s->pixels == NULL || src == NULL || w <= 0 || h <= 0 ||
        s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    x0 = x;
    if (x0 < s->clip_x) {
        x0 = s->clip_x;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    x1 = x + w;
    if (x1 > s->clip_x + s->clip_w) {
        x1 = s->clip_x + s->clip_w;
    }
    if (x1 > s->width) {
        x1 = s->width;
    }
    y0 = y;
    if (y0 < s->clip_y) {
        y0 = s->clip_y;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    y1 = y + h;
    if (y1 > s->clip_y + s->clip_h) {
        y1 = s->clip_y + s->clip_h;
    }
    if (y1 > s->height) {
        y1 = s->height;
    }
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    for (row = y0; row < y1; row++) {
        const uint8_t *sp = src + (int32_t)(row - y) * src_pitch +
                            (int32_t)(x0 - x) * 2;
        uint8_t *dp = s->pixels + (int32_t)row * s->pitch + (int32_t)x0 * 2;

        for (col = x0; col < x1; col++) {
            dp[0] = sp[0];
            dp[1] = sp[1];
            sp += 2;
            dp += 2;
        }
    }
}

void rv32_ref_blit_rgba(const Rv32Surface *s, const Rv32Bitmap *bmp,
                        int32_t x, int32_t y, int32_t scale)
{
    int32_t out_w, out_h, dy, dx;

    if (s == NULL || bmp == NULL || s->pixels == NULL || bmp->pixels == NULL ||
        scale <= 0 || s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    out_w = bmp->width * scale;
    out_h = bmp->height * scale;
    for (dy = 0; dy < out_h; dy++) {
        int32_t qy = y + dy;

        if (qy < s->clip_y || qy >= s->clip_y + s->clip_h || qy < 0 ||
            qy >= s->height) {
            continue;
        }
        for (dx = 0; dx < out_w; dx++) {
            int32_t qx = x + dx;
            int32_t sp;
            uint32_t sa;
            uint8_t *pos;

            if (qx < s->clip_x || qx >= s->clip_x + s->clip_w || qx < 0 ||
                qx >= s->width) {
                continue;
            }
            sp = ((dy / scale) * bmp->width + (dx / scale)) * 4;
            sa = bmp->pixels[sp + 3];
            if (sa == 0u) {
                continue;
            }
            pos = s->pixels + (int32_t)qy * s->pitch + (int32_t)qx * 4;
            if (sa == 255u) {
                pos[0] = bmp->pixels[sp];
                pos[1] = bmp->pixels[sp + 1];
                pos[2] = bmp->pixels[sp + 2];
                pos[3] = 255u;
            } else {
                uint32_t inv = 255u - sa;

                pos[0] = (uint8_t)(((uint32_t)bmp->pixels[sp] * sa +
                                    (uint32_t)pos[0] * inv) / 255u);
                pos[1] = (uint8_t)(((uint32_t)bmp->pixels[sp + 1] * sa +
                                    (uint32_t)pos[1] * inv) / 255u);
                pos[2] = (uint8_t)(((uint32_t)bmp->pixels[sp + 2] * sa +
                                    (uint32_t)pos[2] * inv) / 255u);
            }
        }
    }
}

void rv32_ref_blit_rgb565(const Rv32Surface *s, const Rv32Bitmap *bmp,
                          int32_t x, int32_t y, int32_t scale)
{
    int32_t out_w, out_h, dy, dx;

    if (s == NULL || bmp == NULL || s->pixels == NULL || bmp->pixels == NULL ||
        scale <= 0 || s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    out_w = bmp->width * scale;
    out_h = bmp->height * scale;
    for (dy = 0; dy < out_h; dy++) {
        int32_t qy = y + dy;

        if (qy < s->clip_y || qy >= s->clip_y + s->clip_h || qy < 0 ||
            qy >= s->height) {
            continue;
        }
        for (dx = 0; dx < out_w; dx++) {
            int32_t qx = x + dx;
            int32_t sp;
            uint32_t sa, pixel;
            uint8_t *pos;

            if (qx < s->clip_x || qx >= s->clip_x + s->clip_w || qx < 0 ||
                qx >= s->width) {
                continue;
            }
            sp = ((dy / scale) * bmp->width + (dx / scale)) * 4;
            sa = bmp->pixels[sp + 3];
            if (sa == 0u) {
                continue;
            }
            pixel = ((uint32_t)bmp->pixels[sp] >> 3) << 11 |
                    ((uint32_t)bmp->pixels[sp + 1] >> 2) << 5 |
                    ((uint32_t)bmp->pixels[sp + 2] >> 3);
            pos = s->pixels + (int32_t)qy * s->pitch + (int32_t)qx * 2;
            pos[0] = (uint8_t)(pixel & 0xFFu);
            pos[1] = (uint8_t)((pixel >> 8) & 0xFFu);
        }
    }
}

/* Ruby floor division (matches NINA checked.c / Ruby `/`). */
static int64_t floor_div64(int64_t a, int64_t b)
{
    int64_t q = a / b;
    int64_t r = a % b;

    if (r != 0 && ((r < 0) != (b < 0))) {
        q--;
    }
    return q;
}

/* NINA NXAsset#ceil_div1024: positive ceil, negative floor(v/1024). */
static int32_t ref_ceil_div1024(int32_t v)
{
    if (v >= 0) {
        return (int32_t)(((int64_t)v + 1023) / 1024);
    }
    return (int32_t)floor_div64((int64_t)v, 1024);
}

/* NINA NXBitmap#put source-over composite at byte offset pos. */
static void ref_put_pixel(uint8_t *p, uint32_t rgba)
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

/* Clipped rectangle fill using NXBitmap#put source-over composite (matches
 * NXAsset#raster_rect for partially transparent shapes). */
void rv32_ref_fill_rect_blend(const Rv32Surface *s, int32_t x, int32_t y,
                              int32_t w, int32_t h, uint32_t rgba)
{
    int32_t x0, y0, x1, y1;
    int32_t row, col;

    if (s == NULL || s->pixels == NULL || w <= 0 || h <= 0 ||
        s->clip_w <= 0 || s->clip_h <= 0) {
        return;
    }
    x0 = x;
    if (x0 < s->clip_x) {
        x0 = s->clip_x;
    }
    if (x0 < 0) {
        x0 = 0;
    }
    x1 = x + w;
    if (x1 > s->clip_x + s->clip_w) {
        x1 = s->clip_x + s->clip_w;
    }
    if (x1 > s->width) {
        x1 = s->width;
    }
    y0 = y;
    if (y0 < s->clip_y) {
        y0 = s->clip_y;
    }
    if (y0 < 0) {
        y0 = 0;
    }
    y1 = y + h;
    if (y1 > s->clip_y + s->clip_h) {
        y1 = s->clip_y + s->clip_h;
    }
    if (y1 > s->height) {
        y1 = s->height;
    }
    if (x1 <= x0 || y1 <= y0) {
        return;
    }
    for (row = y0; row < y1; row++) {
        uint8_t *p = s->pixels + (int32_t)row * s->pitch + (int32_t)x0 * 4;

        for (col = x0; col < x1; col++) {
            ref_put_pixel(p, rgba);
            p += 4;
        }
    }
}

/* NINA NXAsset#raster_poly: even-odd scanline fill, pixel-centre sampling,
 * intersections in 1/1024-pixel fixed point, then NXBitmap#put per pixel. */
void rv32_ref_raster_poly(const Rv32PolyArgs *a)
{
    int32_t y;

    if (a == NULL || a->pixels == NULL || a->xs == NULL || a->ys == NULL ||
        a->scratch == NULL || a->count < 3 || a->width <= 0 ||
        a->height <= 0 || a->scratch_cap <= 0) {
        return;
    }
    for (y = 0; y < a->height; y++) {
        int32_t yc2 = 2 * y + 1;
        int32_t n_inter = 0;
        int32_t i, j, k;

        for (i = 0; i < a->count; i++) {
            int32_t x1 = a->xs[i];
            int32_t y1 = a->ys[i];
            int32_t x2, y2, y1c, y2c, cross = 0;
            int64_t num, den, xfp;

            j = i + 1;
            if (j >= a->count) {
                j = 0;
            }
            x2 = a->xs[j];
            y2 = a->ys[j];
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
            num = (int64_t)(x2 - x1) * (int64_t)(yc2 - y1c);
            den = (int64_t)y2c - (int64_t)y1c;
            xfp = (int64_t)x1 * 1024 +
                  floor_div64(num * 1024, den);
            if (n_inter < a->scratch_cap) {
                a->scratch[n_inter++] = (int32_t)xfp;
            }
        }
        /* insertion sort of the intersection list */
        for (i = 1; i < n_inter; i++) {
            int32_t key = a->scratch[i];

            j = i - 1;
            while (j >= 0 && a->scratch[j] > key) {
                a->scratch[j + 1] = a->scratch[j];
                j--;
            }
            a->scratch[j + 1] = key;
        }
        k = 0;
        while (k + 1 < n_inter) {
            int32_t left = a->scratch[k];
            int32_t right = a->scratch[k + 1];
            int32_t start_x = ref_ceil_div1024(left - 512);
            int32_t end_x = ref_ceil_div1024(right - 512);
            int32_t px;

            if (start_x < 0) {
                start_x = 0;
            }
            if (end_x > a->width) {
                end_x = a->width;
            }
            for (px = start_x; px < end_x; px++) {
                uint8_t *p = a->pixels + (int32_t)y * a->pitch +
                             (int32_t)px * 4;

                ref_put_pixel(p, a->rgba);
            }
            k += 2;
        }
    }
}

void rv32_ref_rgba_to_rgb565(const uint8_t *src, int32_t src_pitch,
                             uint16_t *dst, int32_t dst_pitch_bytes,
                             int32_t w, int32_t h)
{
    int32_t row, col;

    if (src == NULL || dst == NULL || w <= 0 || h <= 0) {
        return;
    }
    for (row = 0; row < h; row++) {
        const uint8_t *srow = src + (int32_t)row * src_pitch;
        uint8_t *drow = (uint8_t *)dst + (int32_t)row * dst_pitch_bytes;

        for (col = 0; col < w; col++) {
            uint32_t pixel = ((uint32_t)srow[0] >> 3) << 11 |
                             ((uint32_t)srow[1] >> 2) << 5 |
                             ((uint32_t)srow[2] >> 3);

            drow[0] = (uint8_t)(pixel & 0xFFu);
            drow[1] = (uint8_t)((pixel >> 8) & 0xFFu);
            srow += 4;
            drow += 2;
        }
    }
}
