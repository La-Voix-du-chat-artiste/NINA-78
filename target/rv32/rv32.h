/* rv32.h — NeXS31 RV32 target profile: surface/bitmap ABI and kernels.
 *
 * The structures mirror the fields NXCanvas/NXBitmap use on the host
 * (surface pixels/pitch/width/height + top clip rectangle, RGBA88 bitmap).
 * Kernels are hand-written RV32 assembly in rv32_kernels.S; rv32_ref.c is
 * the bit-exact C reference (same formulas as lib/nexs31.nina).
 */
#ifndef RV32_H
#define RV32_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Rv32Surface {
    uint8_t *pixels; /* RGBA8888 or RGB565 buffer */
    int32_t pitch;   /* bytes per row */
    int32_t width;
    int32_t height;
    int32_t clip_x;
    int32_t clip_y;
    int32_t clip_w;
    int32_t clip_h;
} Rv32Surface;

typedef struct Rv32Bitmap {
    const uint8_t *pixels; /* RGBA8888, width * height * 4 */
    int32_t width;
    int32_t height;
} Rv32Bitmap;

typedef struct Rv32PolyArgs {
    uint8_t *pixels;      /* RGBA8888 bitmap buffer (width * height * 4) */
    int32_t pitch;        /* bytes per row */
    int32_t width;
    int32_t height;
    const int32_t *xs;    /* polygon vertex x coordinates */
    const int32_t *ys;    /* polygon vertex y coordinates */
    int32_t count;        /* >= 3 */
    uint32_t rgba;        /* packed r | g<<8 | b<<16 | a<<24 */
    int32_t *scratch;     /* caller-provided intersection scratch */
    int32_t scratch_cap;  /* capacity in int32 entries */
} Rv32PolyArgs;

/* Packed RGBA word for rv32_fill_rect: bytes in memory are r,g,b,a. */
#define RV32_RGBA(r, g, b, a)                                             \
    ((uint32_t)(r) | ((uint32_t)(g) << 8) | ((uint32_t)(b) << 16) |       \
     ((uint32_t)(a) << 24))

/* Hand-written RV32 assembly kernels (rv32_kernels.S). */
void rv32_fill_rect(const Rv32Surface *s, int32_t x, int32_t y, int32_t w,
                    int32_t h, uint32_t rgba);
void rv32_fill_rect_blend(const Rv32Surface *s, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint32_t rgba);
void rv32_fill_rgb565(const Rv32Surface *s, int32_t x, int32_t y, int32_t w,
                      int32_t h, uint32_t rgb565);
void rv32_copy_rgb565(const Rv32Surface *s, const uint8_t *src,
                      int32_t src_pitch, int32_t x, int32_t y, int32_t w,
                      int32_t h);
void rv32_blit_rgba(const Rv32Surface *s, const Rv32Bitmap *bmp, int32_t x,
                    int32_t y, int32_t scale);
void rv32_blit_rgb565(const Rv32Surface *s, const Rv32Bitmap *bmp, int32_t x,
                      int32_t y, int32_t scale);
void rv32_rgba_to_rgb565(const uint8_t *src, int32_t src_pitch, uint16_t *dst,
                         int32_t dst_pitch_bytes, int32_t w, int32_t h);
void rv32_raster_poly(const Rv32PolyArgs *a);

/* Portable C reference implementations (rv32_ref.c). */
void rv32_ref_fill_rect(const Rv32Surface *s, int32_t x, int32_t y, int32_t w,
                        int32_t h, uint32_t rgba);
void rv32_ref_fill_rect_blend(const Rv32Surface *s, int32_t x, int32_t y,
                              int32_t w, int32_t h, uint32_t rgba);
void rv32_ref_fill_rgb565(const Rv32Surface *s, int32_t x, int32_t y,
                          int32_t w, int32_t h, uint32_t rgb565);
void rv32_ref_copy_rgb565(const Rv32Surface *s, const uint8_t *src,
                          int32_t src_pitch, int32_t x, int32_t y, int32_t w,
                          int32_t h);
void rv32_ref_blit_rgba(const Rv32Surface *s, const Rv32Bitmap *bmp,
                        int32_t x, int32_t y, int32_t scale);
void rv32_ref_blit_rgb565(const Rv32Surface *s, const Rv32Bitmap *bmp,
                          int32_t x, int32_t y, int32_t scale);
void rv32_ref_rgba_to_rgb565(const uint8_t *src, int32_t src_pitch,
                             uint16_t *dst, int32_t dst_pitch_bytes,
                             int32_t w, int32_t h);
void rv32_ref_raster_poly(const Rv32PolyArgs *a);

#ifdef RV32_HOST_TEST
/* On the host the parity harness runs the C reference in place of the
 * assembly symbols so the same test program produces the reference
 * transcript; the RV32/QEMU run executes the real assembly kernels. */
#define rv32_fill_rect rv32_ref_fill_rect
#define rv32_fill_rect_blend rv32_ref_fill_rect_blend
#define rv32_fill_rgb565 rv32_ref_fill_rgb565
#define rv32_copy_rgb565 rv32_ref_copy_rgb565
#define rv32_blit_rgba rv32_ref_blit_rgba
#define rv32_blit_rgb565 rv32_ref_blit_rgb565
#define rv32_rgba_to_rgb565 rv32_ref_rgba_to_rgb565
#define rv32_raster_poly rv32_ref_raster_poly
#endif

/* Minimal target/host I/O shims (uart.c on RV32, host_io.c on host). */
void rv32_putc(char c);
void rv32_puts(const char *s);
void rv32_put_u32(uint32_t v);
void rv32_put_i32(int32_t v);
void rv32_put_i64(int64_t v);
void rv32_put_hex32(uint32_t v);

/* Minimal NINA bytecode subset VM (rv32_nbc.c). Returns 0 on success.
 * rv32_nbc_set_args() supplies the strings returned by the target `args()`
 * builtin (used for `--bounded 14` when running the desktop demo headless). */
int rv32_nbc_run(const uint8_t *blob, uint32_t len, uint32_t *steps_out);
void rv32_nbc_set_args(const char *const *argv, uint32_t argc);

/* Target headless GFX frame hashes (FNV-1a over the presented output frame's
 * RGB bytes; equal to the host SDL PPM dump for full opaque RGBA8888 frames),
 * filled by gfx_present during a VM run. RGBA8888 sessions present through
 * an Rv32Surface over a static output buffer using rv32_fill_rect (background
 * clear) and rv32_blit_rgba (frame upload); full-frame presents only. */
#define RV32_GFX_MAX_FRAMES 64u
extern uint32_t rv32_gfx_frame_count;
extern uint32_t rv32_gfx_frame_hashes[RV32_GFX_MAX_FRAMES];

/* Embedded blobs generated by tools/bin2blob.py at build time. */
extern const uint8_t nexs31_fixture[];
extern const uint32_t nexs31_fixture_len;
extern const uint8_t rv32_sum_nbc[];
extern const uint32_t rv32_sum_nbc_len;
extern const uint8_t rv32_objects_nbc[];
extern const uint32_t rv32_objects_nbc_len;
extern const uint8_t nexs31_transport_nbc[];
extern const uint32_t nexs31_transport_nbc_len;
extern const uint8_t nexs31_desktop_nbc[];
extern const uint32_t nexs31_desktop_nbc_len;
extern const uint8_t rv32_gfx_nbc[];
extern const uint32_t rv32_gfx_nbc_len;
extern const uint8_t rv32_gfx565_nbc[];
extern const uint32_t rv32_gfx565_nbc_len;
extern const uint8_t rv32_surface565_nbc[];
extern const uint32_t rv32_surface565_nbc_len;

/* Embedded read-only files (nxv assets, generated by tools/files2blob.py)
 * exposed to the RV32 VM builtin read_file(path). */
typedef struct Rv32EmbeddedFile {
    const char *path;
    const uint8_t *data;
    uint32_t len;
} Rv32EmbeddedFile;

extern const Rv32EmbeddedFile nbc_embedded_files[];
extern const uint32_t nbc_embedded_file_count;

/* src/mach.c adapter (compiled unchanged for RV32 with target/rv32/compat). */
void sp_mach_reset(void);
int32_t sp_mach_port_allocate(void);
bool sp_mach_port_destroy(int32_t port);
bool sp_mach_bootstrap_register(const char *name, size_t len, int32_t port);
int32_t sp_mach_bootstrap_lookup(const char *name, size_t len);
bool sp_mach_port_deallocate(int32_t port);
bool sp_mach_msg_send(int32_t port, const uint8_t *data, size_t len);
bool sp_mach_msg_receive(int32_t port, uint8_t *out, size_t cap,
                         size_t *out_len);
uint32_t sp_mach_port_pending(int32_t port);

#endif /* RV32_H */
