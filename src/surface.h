/* surface.h — NeXS31 native surface operations (host C fallback/reference).
 *
 * These four operations back the NINA builtins surface_fill_rgba,
 * surface_blit_rgba, surface_blit_rgb565 and surface_raster_poly. On the
 * RV32 target VM the same builtins call the hand-written assembly kernels in
 * target/rv32/rv32_kernels.S; on the host these C implementations have the
 * same semantics as target/rv32/rv32_ref.c and the original NINA loops in
 * lib/gfx.nina, lib/nexs31.nina and lib/nexs31_assets.nina. No allocation. */
#ifndef SP_SURFACE_H
#define SP_SURFACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Maximum polygon vertex count accepted by the native rasteriser
 * (intersection scratch is a fixed stack array). */
#define SP_SURFACE_POLY_MAX 64

/* Clipped opaque RGBA8888 rectangle fill on a tight-or-padded surface. */
bool sp_surface_fill_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint32_t rgba);

/* Clipped opaque RGB565 rectangle fill; each pixel is the packed little-endian
 * RGB565 value (alpha is not stored, matching GFXSurface#fill_rect bpp==2). */
bool sp_surface_fill_rgb565(uint8_t *pixels, size_t pixels_len, int32_t stride,
                            int32_t width, int32_t height, int32_t x, int32_t y,
                            int32_t w, int32_t h, uint32_t rgb565);

/* RGBA8888 bitmap -> RGBA8888 surface, integer scale, clipped to
 * [clip_x, clip_x+clip_w) x [clip_y, clip_y+clip_h), source-over blend. */
bool sp_surface_blit_rgba(uint8_t *dst, size_t dst_len, int32_t dst_stride,
                          int32_t dst_width, int32_t dst_height,
                          int32_t clip_x, int32_t clip_y, int32_t clip_w,
                          int32_t clip_h, const uint8_t *src, size_t src_len,
                          int32_t src_width, int32_t src_height, int32_t x,
                          int32_t y, int32_t scale);

/* RGBA8888 bitmap -> RGB565 surface (same scaling/clipping; sa > 0 writes
 * the packed pixel little-endian, no alpha blending). */
bool sp_surface_blit_rgb565(uint8_t *dst, size_t dst_len, int32_t dst_stride,
                            int32_t dst_width, int32_t dst_height,
                            int32_t clip_x, int32_t clip_y, int32_t clip_w,
                            int32_t clip_h, const uint8_t *src, size_t src_len,
                            int32_t src_width, int32_t src_height, int32_t x,
                            int32_t y, int32_t scale);

/* Clipped RGBA8888 rectangle filled with NXBitmap#put source-over composite
 * semantics (a==0 no-op; a==255 writes r,g,b,255; partial alpha computes
 * out_a and blends RGB over existing pixels; matches NXAsset#raster_rect). */
bool sp_surface_rect_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint8_t r, uint8_t g, uint8_t b,
                          uint8_t a);

/* Draw ASCII text with the 5x7 glyph bitmaps encoded in font_data (95 glyphs
 * for codes 32..126, 7 rows each, bytes '0'..'O' = masks 0..31), scaled by
 * `scale`, advance 6*scale, clipped to [clip_x, clip_x+clip_w) x [clip_y,
 * clip_y+clip_h) and the surface bounds. Raw r,g,b,a bytes are written (no
 * alpha blending), matching NXCanvas#text. */
bool sp_surface_text_rgba(uint8_t *pixels, size_t pixels_len, int32_t stride,
                          int32_t width, int32_t height, int32_t clip_x,
                          int32_t clip_y, int32_t clip_w, int32_t clip_h,
                          int32_t x, int32_t y, const uint8_t *text,
                          size_t text_len, const uint8_t *font, size_t font_len,
                          int32_t scale, uint8_t r, uint8_t g, uint8_t b,
                          uint8_t a);

/* Same glyph text renderer into a little-endian RGB565 surface (bytes per
 * pixel = 2, packed r5/g6/b5, alpha ignored), matching NXCanvas#text. */
bool sp_surface_text_rgb565(uint8_t *pixels, size_t pixels_len, int32_t stride,
                            int32_t width, int32_t height, int32_t clip_x,
                            int32_t clip_y, int32_t clip_w, int32_t clip_h,
                            int32_t x, int32_t y, const uint8_t *text,
                            size_t text_len, const uint8_t *font,
                            size_t font_len, int32_t scale, uint8_t r,
                            uint8_t g, uint8_t b, uint8_t a);

/* GFXFont#draw cell renderer: one-line ASCII text starting at (x, y) with
 * cell_width x cell_height cells (raw pixel writes at col*cell_w/5,
 * row*cell_h/7 for lit 5x7 glyph bits, no wrap/scroll; used by the wrapped
 * draw loop per character and by its simple-line fast path). */
bool sp_surface_text_cells_rgba(uint8_t *pixels, size_t pixels_len,
                                int32_t stride, int32_t width, int32_t height,
                                int32_t x, int32_t y, const uint8_t *text,
                                size_t text_len, const uint8_t *font,
                                size_t font_len, int32_t cell_w,
                                int32_t cell_h, uint8_t r, uint8_t g,
                                uint8_t b, uint8_t a);
bool sp_surface_text_cells_rgb565(uint8_t *pixels, size_t pixels_len,
                                  int32_t stride, int32_t width,
                                  int32_t height, int32_t x, int32_t y,
                                  const uint8_t *text, size_t text_len,
                                  const uint8_t *font, size_t font_len,
                                  int32_t cell_w, int32_t cell_h, uint8_t r,
                                  uint8_t g, uint8_t b, uint8_t a);

/* Even-odd polygon scanline fill with pixel-centre sampling, 1/1024 fixed
 * point (Ruby floor division), source-over composite into a tight RGBA8888
 * bitmap (width * height * 4 bytes). */
bool sp_surface_raster_poly(uint8_t *pixels, size_t pixels_len, int32_t width,
                            int32_t height, const int32_t *xs,
                            const int32_t *ys, int32_t count, uint32_t rgba);

#endif
