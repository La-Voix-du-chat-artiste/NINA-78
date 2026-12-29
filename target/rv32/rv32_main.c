/* rv32_main.c — NeXS31 RV32 target bring-up transcript.
 *
 * Runs the same program on the RV32/QEMU target (real assembly kernels,
 * src/mach.c compiled for RV32, NINA bytecode VM) and on the host
 * (RV32_HOST_TEST: kernels aliased to the C reference). The gate diffs the
 * two transcripts; every line must match bit for bit.
 *
 * Sections:
 *   1. kernel parity: assembly kernels vs rv32_ref.c over deterministic
 *      pseudo-random surfaces (FNV-1a checksums).
 *   2. Mach adapter: src/mach.c bootstrap/send/receive round-trip with the
 *      create_window wire fixture produced by NINA on the host.
 *   3. NINA bytecode: executes examples/rv32_sum.nina compiled by the host
 *      `NINA-78 compile --bytecode` with the minimal RV32 target VM.
 */
#include "rv32.h"

#define W 96
#define H 64
#define BW 20
#define BH 16

static uint8_t surf_a[W * H * 4];
static uint8_t surf_b[W * H * 4];
static uint8_t surf565_a[W * H * 2];
static uint8_t surf565_b[W * H * 2];
static uint8_t src565[W * H * 2];
static uint8_t bmp_pixels[BW * BH * 4];
static uint8_t poly_a[32 * 32 * 4];
static uint8_t poly_b[32 * 32 * 4];
static int32_t poly_scratch[64];
static uint8_t wire_buf[1024];

static int failures;

static uint32_t lcg_state;

static uint32_t lcg_next(void)
{
    lcg_state = lcg_state * 1664525u + 1013904223u;
    return lcg_state;
}

static void fill_pattern(uint8_t *buf, uint32_t len)
{
    uint32_t i;

    for (i = 0; i < len; i++) {
        buf[i] = (uint8_t)(lcg_next() >> 24);
    }
}

static uint32_t fnv1a(const uint8_t *data, uint32_t len)
{
    uint32_t h = 2166136261u;
    uint32_t i;

    for (i = 0; i < len; i++) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

static void print_hash_line(const char *name, uint32_t ref_h, uint32_t asm_h)
{
    int ok = (ref_h == asm_h);

    rv32_puts(name);
    rv32_puts(" ref=");
    rv32_put_hex32(ref_h);
    rv32_puts(" asm=");
    rv32_put_hex32(asm_h);
    rv32_puts(" ok=");
    rv32_put_i32(ok);
    rv32_putc('\n');
    if (!ok) {
        failures++;
    }
}

static void make_surface(Rv32Surface *s, uint8_t *pixels, int32_t bpp,
                         int32_t clip_x, int32_t clip_y, int32_t clip_w,
                         int32_t clip_h)
{
    s->pixels = pixels;
    s->pitch = W * bpp;
    s->width = W;
    s->height = H;
    s->clip_x = clip_x;
    s->clip_y = clip_y;
    s->clip_w = clip_w;
    s->clip_h = clip_h;
}

static void test_fill_case(const char *name, int32_t clip_x, int32_t clip_y,
                           int32_t clip_w, int32_t clip_h, int32_t x,
                           int32_t y, int32_t w, int32_t h, uint32_t rgba)
{
    Rv32Surface sa, sb;
    uint32_t ref_h, asm_h;

    lcg_state = 0x12345678u;
    fill_pattern(surf_a, sizeof(surf_a));
    lcg_state = 0x12345678u;
    fill_pattern(surf_b, sizeof(surf_b));
    make_surface(&sa, surf_a, 4, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf_b, 4, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_fill_rect(&sb, x, y, w, h, rgba);
    rv32_fill_rect(&sa, x, y, w, h, rgba);
    ref_h = fnv1a(surf_b, sizeof(surf_b));
    asm_h = fnv1a(surf_a, sizeof(surf_a));
    print_hash_line(name, ref_h, asm_h);
}

static void test_fill_blend_case(const char *name, int32_t clip_x,
                                 int32_t clip_y, int32_t clip_w, int32_t clip_h,
                                 int32_t x, int32_t y, int32_t w, int32_t h,
                                 uint32_t rgba)
{
    Rv32Surface sa, sb;
    uint32_t ref_h, asm_h;

    lcg_state = 0x22334455u;
    fill_pattern(surf_a, sizeof(surf_a));
    lcg_state = 0x22334455u;
    fill_pattern(surf_b, sizeof(surf_b));
    /* Force some destination alpha 0 and 255 plus partial values. */
    {
        uint32_t i = 0;

        while (i + 3u < sizeof(surf_a)) {
            if ((i / 4u) % 7u == 0u) {
                surf_a[i + 3u] = 0u;
                surf_b[i + 3u] = 0u;
            } else if ((i / 4u) % 5u == 0u) {
                surf_a[i + 3u] = 255u;
                surf_b[i + 3u] = 255u;
            }
            i += 4u;
        }
    }
    make_surface(&sa, surf_a, 4, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf_b, 4, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_fill_rect_blend(&sb, x, y, w, h, rgba);
    rv32_fill_rect_blend(&sa, x, y, w, h, rgba);
    ref_h = fnv1a(surf_b, sizeof(surf_b));
    asm_h = fnv1a(surf_a, sizeof(surf_a));
    print_hash_line(name, ref_h, asm_h);
}

static void init_bitmap(void)
{
    uint32_t i;

    lcg_state = 0xC0FFEE01u;
    fill_pattern(bmp_pixels, sizeof(bmp_pixels));
    /* Exercise sa == 0, sa == 255 and partial alpha values. */
    for (i = 0; i < (uint32_t)(BW * BH); i++) {
        uint32_t m = i % 9u;

        if (m == 0u || m == 3u) {
            bmp_pixels[i * 4u + 3u] = 0u;
        } else if (m == 1u || m == 4u || m == 6u) {
            bmp_pixels[i * 4u + 3u] = 255u;
        } else if (bmp_pixels[i * 4u + 3u] == 0u) {
            bmp_pixels[i * 4u + 3u] = 1u;
        }
    }
}

static void test_blit_rgba_case(const char *name, int32_t clip_x, int32_t clip_y,
                                int32_t clip_w, int32_t clip_h, int32_t x,
                                int32_t y, int32_t scale)
{
    Rv32Surface sa, sb;
    Rv32Bitmap bmp;
    uint32_t ref_h, asm_h;

    bmp.pixels = bmp_pixels;
    bmp.width = BW;
    bmp.height = BH;
    lcg_state = 0x0BADF00Du;
    fill_pattern(surf_a, sizeof(surf_a));
    lcg_state = 0x0BADF00Du;
    fill_pattern(surf_b, sizeof(surf_b));
    make_surface(&sa, surf_a, 4, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf_b, 4, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_blit_rgba(&sb, &bmp, x, y, scale);
    rv32_blit_rgba(&sa, &bmp, x, y, scale);
    ref_h = fnv1a(surf_b, sizeof(surf_b));
    asm_h = fnv1a(surf_a, sizeof(surf_a));
    print_hash_line(name, ref_h, asm_h);
}

static void test_fill565_case(const char *name, int32_t clip_x,
                              int32_t clip_y, int32_t clip_w, int32_t clip_h,
                              int32_t x, int32_t y, int32_t w, int32_t h,
                              uint32_t rgb565)
{
    Rv32Surface sa, sb;
    uint32_t ref_h, asm_h;

    lcg_state = 0x12845678u;
    fill_pattern(surf565_a, sizeof(surf565_a));
    lcg_state = 0x12845678u;
    fill_pattern(surf565_b, sizeof(surf565_b));
    make_surface(&sa, surf565_a, 2, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf565_b, 2, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_fill_rgb565(&sb, x, y, w, h, rgb565);
    rv32_fill_rgb565(&sa, x, y, w, h, rgb565);
    ref_h = fnv1a(surf565_b, sizeof(surf565_b));
    asm_h = fnv1a(surf565_a, sizeof(surf565_a));
    print_hash_line(name, ref_h, asm_h);
}

static void test_copy565_case(const char *name, int32_t clip_x,
                              int32_t clip_y, int32_t clip_w, int32_t clip_h,
                              int32_t x, int32_t y, int32_t w, int32_t h)
{
    Rv32Surface sa, sb;
    uint32_t ref_h, asm_h;

    lcg_state = 0x56565656u;
    fill_pattern(src565, sizeof(src565));
    lcg_state = 0x33334444u;
    fill_pattern(surf565_a, sizeof(surf565_a));
    lcg_state = 0x33334444u;
    fill_pattern(surf565_b, sizeof(surf565_b));
    make_surface(&sa, surf565_a, 2, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf565_b, 2, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_copy_rgb565(&sb, src565, W * 2, x, y, w, h);
    rv32_copy_rgb565(&sa, src565, W * 2, x, y, w, h);
    ref_h = fnv1a(surf565_b, sizeof(surf565_b));
    asm_h = fnv1a(surf565_a, sizeof(surf565_a));
    print_hash_line(name, ref_h, asm_h);
}

static void test_blit_565_case(const char *name, int32_t clip_x, int32_t clip_y,
                               int32_t clip_w, int32_t clip_h, int32_t x,
                               int32_t y, int32_t scale)
{
    Rv32Surface sa, sb;
    Rv32Bitmap bmp;
    uint32_t ref_h, asm_h;

    bmp.pixels = bmp_pixels;
    bmp.width = BW;
    bmp.height = BH;
    lcg_state = 0x50123456u;
    fill_pattern(surf565_a, sizeof(surf565_a));
    lcg_state = 0x50123456u;
    fill_pattern(surf565_b, sizeof(surf565_b));
    make_surface(&sa, surf565_a, 2, clip_x, clip_y, clip_w, clip_h);
    make_surface(&sb, surf565_b, 2, clip_x, clip_y, clip_w, clip_h);
    rv32_ref_blit_rgb565(&sb, &bmp, x, y, scale);
    rv32_blit_rgb565(&sa, &bmp, x, y, scale);
    ref_h = fnv1a(surf565_b, sizeof(surf565_b));
    asm_h = fnv1a(surf565_a, sizeof(surf565_a));
    print_hash_line(name, ref_h, asm_h);
}

static void test_pack_case(void)
{
    uint32_t ref_h, asm_h;

    lcg_state = 0x77777777u;
    fill_pattern(surf_a, sizeof(surf_a));
    lcg_state = 0x77777777u;
    fill_pattern(surf565_a, sizeof(surf565_a));
    lcg_state = 0x77777777u;
    fill_pattern(surf565_b, sizeof(surf565_b));
    rv32_ref_rgba_to_rgb565(surf_a, W * 4, (uint16_t *)(void *)surf565_b,
                            W * 2, W, H);
    rv32_rgba_to_rgb565(surf_a, W * 4, (uint16_t *)(void *)surf565_a, W * 2, W,
                        H);
    ref_h = fnv1a(surf565_b, sizeof(surf565_b));
    asm_h = fnv1a(surf565_a, sizeof(surf565_a));
    print_hash_line("pack", ref_h, asm_h);
}

static void test_poly_case(const char *name, const int32_t *xs,
                           const int32_t *ys, int32_t count, uint32_t rgba)
{
    Rv32PolyArgs pa, pb;
    uint32_t ref_h, asm_h;

    lcg_state = 0x22223333u;
    fill_pattern(poly_a, sizeof(poly_a));
    lcg_state = 0x22223333u;
    fill_pattern(poly_b, sizeof(poly_b));
    pa.pixels = poly_a;
    pa.pitch = 32 * 4;
    pa.width = 32;
    pa.height = 32;
    pa.xs = xs;
    pa.ys = ys;
    pa.count = count;
    pa.rgba = rgba;
    pa.scratch = poly_scratch;
    pa.scratch_cap = 64;
    pb = pa;
    pb.pixels = poly_b;
    rv32_ref_raster_poly(&pb);
    rv32_raster_poly(&pa);
    ref_h = fnv1a(poly_b, sizeof(poly_b));
    asm_h = fnv1a(poly_a, sizeof(poly_a));
    print_hash_line(name, ref_h, asm_h);
}

static int32_t rd_i32(const uint8_t *p)
{
    uint32_t v = (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
                 ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);

    return (int32_t)v;
}

static void test_mach_and_wire(void)
{
    int32_t server, lookup;
    size_t got = 0;
    uint32_t pending0, pending1;
    int roundtrip, busy, dealloc_ok, destroy_ok;
    uint32_t msg_id, seq, off;
    int32_t win_id, wx, wy, ww, wh, vis, foc, op_count;
    uint32_t title_len;
    char title[16];
    uint32_t i;

    sp_mach_reset();
    server = sp_mach_port_allocate();
    sp_mach_bootstrap_register("com.nexs31.window", 17, server);
    lookup = sp_mach_bootstrap_lookup("com.nexs31.window", 17);
    pending0 = sp_mach_port_pending(server);
    sp_mach_msg_send(server, nexs31_fixture, nexs31_fixture_len);
    pending1 = sp_mach_port_pending(server);
    if (!sp_mach_msg_receive(server, wire_buf, sizeof(wire_buf), &got)) {
        got = 0;
    }
    roundtrip = (got == nexs31_fixture_len &&
                 fnv1a(wire_buf, (uint32_t)got) ==
                     fnv1a(nexs31_fixture, nexs31_fixture_len));
    busy = sp_mach_port_destroy(server);
    dealloc_ok = sp_mach_port_deallocate(server);
    destroy_ok = sp_mach_port_destroy(server);

    rv32_puts("mach server=");
    rv32_put_i32(server);
    rv32_puts(" lookup=");
    rv32_put_i32(lookup);
    rv32_puts(" pending=");
    rv32_put_u32(pending0);
    rv32_puts("->");
    rv32_put_u32(pending1);
    rv32_puts(" len=");
    rv32_put_u32((uint32_t)got);
    rv32_puts(" roundtrip=");
    rv32_put_i32(roundtrip);
    rv32_puts(" destroy_busy=");
    rv32_put_i32(busy);
    rv32_puts(" dealloc=");
    rv32_put_i32(dealloc_ok);
    rv32_puts(" destroy=");
    rv32_put_i32(destroy_ok);
    rv32_putc('\n');
    if (!roundtrip || busy != 0 || !dealloc_ok || !destroy_ok) {
        failures++;
    }

    /* Decode the NINA-produced create_window fixture (wire header + body). */
    if (got < 8u || wire_buf[0] != 'N' || wire_buf[1] != 'X') {
        rv32_puts("wire invalid\n");
        failures++;
        return;
    }
    msg_id = (uint32_t)wire_buf[2] | ((uint32_t)wire_buf[3] << 8);
    seq = (uint32_t)rd_i32(wire_buf + 4);
    off = 8u;
    win_id = rd_i32(wire_buf + off);
    off += 4u;
    title_len = (uint32_t)rd_i32(wire_buf + off);
    off += 4u;
    if (title_len > sizeof(title) - 1u) {
        title_len = sizeof(title) - 1u;
    }
    for (i = 0; i < title_len; i++) {
        title[i] = (char)wire_buf[off + i];
    }
    title[title_len] = '\0';
    off += title_len;
    wx = rd_i32(wire_buf + off);
    off += 4u;
    wy = rd_i32(wire_buf + off);
    off += 4u;
    ww = rd_i32(wire_buf + off);
    off += 4u;
    wh = rd_i32(wire_buf + off);
    off += 4u;
    vis = rd_i32(wire_buf + off);
    off += 4u;
    foc = rd_i32(wire_buf + off);
    off += 4u;
    op_count = rd_i32(wire_buf + off);
    off += 4u;
    rv32_puts("wire msg=");
    rv32_put_u32(msg_id);
    rv32_puts(" seq=");
    rv32_put_u32(seq);
    rv32_puts(" window=");
    rv32_put_i32(win_id);
    rv32_puts(" title=");
    rv32_puts(title);
    rv32_puts(" x=");
    rv32_put_i32(wx);
    rv32_puts(" y=");
    rv32_put_i32(wy);
    rv32_puts(" w=");
    rv32_put_i32(ww);
    rv32_puts(" h=");
    rv32_put_i32(wh);
    rv32_puts(" visible=");
    rv32_put_i32(vis);
    rv32_puts(" focused=");
    rv32_put_i32(foc);
    rv32_puts(" ops=");
    rv32_put_i32(op_count);
    rv32_putc('\n');
    if (op_count >= 1) {
        int32_t code = rd_i32(wire_buf + off);
        int32_t ox = rd_i32(wire_buf + off + 4u);
        int32_t oy = rd_i32(wire_buf + off + 8u);
        int32_t ow = rd_i32(wire_buf + off + 12u);
        int32_t oh = rd_i32(wire_buf + off + 16u);
        int32_t cr = rd_i32(wire_buf + off + 20u);
        int32_t cg = rd_i32(wire_buf + off + 24u);
        int32_t cb = rd_i32(wire_buf + off + 28u);
        int32_t ca = rd_i32(wire_buf + off + 32u);

        rv32_puts("wire op=");
        rv32_put_i32(code);
        rv32_puts(" fill=");
        rv32_put_i32(ox);
        rv32_putc(',');
        rv32_put_i32(oy);
        rv32_putc(',');
        rv32_put_i32(ow);
        rv32_putc(',');
        rv32_put_i32(oh);
        rv32_putc(',');
        rv32_put_i32(cr);
        rv32_putc(',');
        rv32_put_i32(cg);
        rv32_putc(',');
        rv32_put_i32(cb);
        rv32_putc(',');
        rv32_put_i32(ca);
        rv32_putc('\n');
        if (msg_id != 10u || seq != 7u || win_id != 42 || title[0] != 'P' ||
            title[1] != 'i' || wx != 1 || wy != 2 || ww != 80 || wh != 60 ||
            vis != 1 || foc != 0 || op_count != 1 || code != 1 || ox != 0 ||
            oy != 0 || ow != 10 || oh != 10 || cr != 255 || cg != 0 ||
            cb != 0 || ca != 255) {
            failures++;
        }
    } else {
        failures++;
    }
}

static void run_nbc_section(const char *name, const uint8_t *blob,
                            uint32_t len)
{
    uint32_t steps = 0;
    int rc;

    rv32_puts("nbc ");
    rv32_puts(name);
    rv32_puts(" begin\n");
    rc = rv32_nbc_run(blob, len, &steps);
    rv32_puts("nbc ");
    rv32_puts(name);
    rv32_puts(" status=");
    rv32_put_i32(rc);
    rv32_puts(" steps=");
    rv32_put_u32(steps);
    rv32_putc('\n');
    if (rc != 0) {
        failures++;
    }
}

static void print_gfx_frames(const char *prefix)
{
    uint32_t fi;

    rv32_puts(prefix);
    rv32_puts(" frames=");
    rv32_put_u32(rv32_gfx_frame_count);
    rv32_putc('\n');
    for (fi = 0; fi < rv32_gfx_frame_count &&
                   fi < RV32_GFX_MAX_FRAMES; fi++) {
        rv32_puts(prefix);
        rv32_puts(" frame=");
        rv32_put_u32(fi);
        rv32_puts(" hash=");
        rv32_put_hex32(rv32_gfx_frame_hashes[fi]);
        rv32_putc('\n');
    }
}

int rv32_main(void)
{
    rv32_puts("== nexs31 rv32 target ==\n");

    init_bitmap();
    test_fill_case("fill.inside", 0, 0, W, H, 10, 8, 20, 12,
                   RV32_RGBA(0x11, 0x22, 0x33, 0x44));
    test_fill_case("fill.oversize", 0, 0, W, H, -5, -3, 120, 90,
                   RV32_RGBA(0xaa, 0xbb, 0xcc, 0xdd));
    test_fill_case("fill.clip", 16, 12, 40, 30, 8, 6, 60, 50,
                   RV32_RGBA(0x01, 0x02, 0x03, 0x04));
    test_fill_case("fill.empty", 0, 0, W, H, 200, 10, 5, 5,
                   RV32_RGBA(0xff, 0xff, 0xff, 0xff));

    test_fill_blend_case("fillblend.inside", 0, 0, W, H, 10, 8, 20, 12,
                         RV32_RGBA(0x40, 0x80, 0xc0, 128));
    test_fill_blend_case("fillblend.clip", 16, 12, 40, 30, 8, 6, 60, 50,
                         RV32_RGBA(0xfe, 0x80, 0x11, 64));
    test_fill_blend_case("fillblend.opaque", 0, 0, W, H, 5, 5, 10, 10,
                         RV32_RGBA(0x12, 0x34, 0x56, 255));
    test_fill_blend_case("fillblend.zero", 0, 0, W, H, 5, 5, 10, 10,
                         RV32_RGBA(0x99, 0x88, 0x77, 0));

    test_fill565_case("fill565.inside", 0, 0, W, H, 10, 8, 20, 12, 0xF81Fu);
    test_fill565_case("fill565.clip", 16, 12, 40, 30, 8, 6, 60, 50,
                      0x07E0u);
    test_copy565_case("copy565.inside", 0, 0, W, H, 5, 4, 30, 20);
    test_copy565_case("copy565.clip", 10, 8, 30, 20, 6, 5, 40, 30);

    test_blit_rgba_case("blit_rgba.s1", 0, 0, W, H, 7, 5, 1);
    test_blit_rgba_case("blit_rgba.s2clip", 12, 4, 60, 40, 10, 8, 2);
    test_blit_rgba_case("blit_rgba.s3edge", 0, 0, W, H, 80, 50, 3);
    test_blit_rgba_case("blit_rgba.neg", 0, 0, W, H, -4, -2, 1);
    test_blit_rgba_case("blit_rgba.s0", 0, 0, W, H, 5, 5, 0);

    test_blit_565_case("blit_565.s1", 0, 0, W, H, 3, 4, 1);
    test_blit_565_case("blit_565.s2clip", 20, 10, 50, 35, 18, 8, 2);
    test_blit_565_case("blit_565.edge", 0, 0, W, H, 85, 55, 2);
    test_pack_case();

    {
        static const int32_t logo_xs[4] = { 12, 16, 24, 20 };
        static const int32_t logo_ys[4] = { 7, 7, 23, 23 };
        static const int32_t star_xs[10] = { 16, 20, 31, 22, 25,
                                             16, 7,  30, 10, 1 };
        static const int32_t star_ys[10] = { 1, 11, 12, 19, 30,
                                             24, 30, 19, 12, 11 };
        static const int32_t clip_xs[5] = { -6, -4, 40, 30, 2 };
        static const int32_t clip_ys[5] = { -5, 20, 30, 4, -2 };
        static const int32_t flat_xs[3] = { 1, 2, 3 };
        static const int32_t flat_ys[3] = { 5, 5, 5 };
        static const int32_t off_xs[3] = { 40, 60, 50 };
        static const int32_t off_ys[3] = { 2, 30, 10 };

        test_poly_case("poly.logo", logo_xs, logo_ys, 4,
                       RV32_RGBA(242, 210, 75, 255));
        test_poly_case("poly.star", star_xs, star_ys, 10,
                       RV32_RGBA(80, 140, 255, 255));
        test_poly_case("poly.alpha", logo_xs, logo_ys, 4,
                       RV32_RGBA(200, 40, 40, 128));
        test_poly_case("poly.clip", clip_xs, clip_ys, 5,
                       RV32_RGBA(20, 200, 120, 255));
        test_poly_case("poly.flat", flat_xs, flat_ys, 3,
                       RV32_RGBA(255, 255, 255, 255));
        test_poly_case("poly.offscreen", off_xs, off_ys, 3,
                       RV32_RGBA(255, 255, 255, 255));
    }

    test_mach_and_wire();

    run_nbc_section("sum", rv32_sum_nbc, rv32_sum_nbc_len);
    run_nbc_section("objects", rv32_objects_nbc, rv32_objects_nbc_len);
    run_nbc_section("transport", nexs31_transport_nbc,
                    nexs31_transport_nbc_len);
    run_nbc_section("gfx", rv32_gfx_nbc, rv32_gfx_nbc_len);
    print_gfx_frames("gfx");
    run_nbc_section("gfx565", rv32_gfx565_nbc, rv32_gfx565_nbc_len);
    print_gfx_frames("gfx565");
    run_nbc_section("surf565", rv32_surface565_nbc,
                    rv32_surface565_nbc_len);
    {
        static const char *const desktop_args[2] = { "--bounded", "14" };

        rv32_nbc_set_args(desktop_args, 2u);
        run_nbc_section("desktop", nexs31_desktop_nbc,
                        nexs31_desktop_nbc_len);
        print_gfx_frames("desktop");
    }

    rv32_puts("failures=");
    rv32_put_i32(failures);
    rv32_putc('\n');
    return failures == 0 ? 0 : 1;
}
