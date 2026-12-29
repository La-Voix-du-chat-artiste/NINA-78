/* surface_test.c — NeXS31 native surface operations (src/surface.c). */
#include "test.h"

#include "surface.h"

int sp_test_failures = 0;

static void test_fill(void)
{
    uint8_t buf[4 * 4 * 4];
    uint32_t i;

    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0xEE;
    }
    ASSERT_TRUE(sp_surface_fill_rgba(buf, sizeof(buf), 16, 4, 4, 1, 1, 2, 2,
                                     10u | (20u << 8) | (30u << 16) |
                                         (40u << 24)));
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 0], 10);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 1], 20);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 2], 30);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 3], 40);
    ASSERT_EQ(buf[(2 * 4 + 2) * 4 + 3], 40);
    ASSERT_EQ(buf[0], 0xEE);
    ASSERT_EQ(buf[(3 * 4 + 3) * 4 + 3], 0xEE);
    ASSERT_TRUE(sp_surface_fill_rgba(buf, sizeof(buf), 16, 4, 4, 0, 0, 0, 0,
                                     1u | (2u << 8) | (3u << 16) |
                                         (4u << 24)));
    /* Invalid geometry reports false and writes nothing. */
    ASSERT_FALSE(sp_surface_fill_rgba(buf, sizeof(buf), 16, 4, 4, 3, 3, 2, 2,
                                      0u));
    ASSERT_FALSE(sp_surface_fill_rgba(buf, sizeof(buf), 8, 4, 4, 0, 0, 1, 1,
                                      0u));
}

static void test_fill_rgb565(void)
{
    uint8_t buf[4 * 4 * 2];
    uint32_t i;

    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0xEE;
    }
    ASSERT_TRUE(sp_surface_fill_rgb565(buf, sizeof(buf), 8, 4, 4, 1, 1, 2, 2,
                                       0xF81Fu));
    ASSERT_EQ(buf[(1 * 8 + 1 * 2) + 0], 0x1Fu);
    ASSERT_EQ(buf[(1 * 8 + 1 * 2) + 1], 0xF8u);
    ASSERT_EQ(buf[(2 * 8 + 2 * 2) + 1], 0xF8u);
    ASSERT_EQ(buf[0], 0xEE);
    ASSERT_EQ(buf[sizeof(buf) - 1], 0xEE);
    ASSERT_FALSE(sp_surface_fill_rgb565(buf, sizeof(buf), 4, 4, 4, 0, 0, 1,
                                        1, 0));
    ASSERT_FALSE(sp_surface_fill_rgb565(buf, sizeof(buf), 8, 4, 4, 3, 3, 2, 2,
                                        0));
}

static void test_rect_rgba(void)
{
    uint8_t buf[4 * 4 * 4];
    uint32_t i;

    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0;
    }
    /* Opaque: writes r,g,b,255 and clips. */
    ASSERT_TRUE(sp_surface_rect_rgba(buf, sizeof(buf), 16, 4, 4, 1, 1, 4, 4,
                                     10, 20, 30, 255));
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 0], 10);
    ASSERT_EQ(buf[(3 * 4 + 3) * 4 + 3], 255);
    ASSERT_EQ(buf[0], 0);
    /* Partial alpha over opaque: out_a stays 255, rgb = (64*128 + 10*127)/255. */
    ASSERT_TRUE(sp_surface_rect_rgba(buf, sizeof(buf), 16, 4, 4, 1, 1, 1, 1,
                                     64, 100, 200, 128));
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 0], (64 * 128 + 10 * 127) / 255);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 1], (100 * 128 + 20 * 127) / 255);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 2], (200 * 128 + 30 * 127) / 255);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 3], 255);
    /* Partial alpha over alpha 0 copies rgba (alpha becomes 128). */
    ASSERT_TRUE(sp_surface_rect_rgba(buf, sizeof(buf), 16, 4, 4, 0, 0, 1, 1,
                                     7, 8, 9, 128));
    ASSERT_EQ(buf[0], 7);
    ASSERT_EQ(buf[1], 8);
    ASSERT_EQ(buf[2], 9);
    ASSERT_EQ(buf[3], 128);
    /* Alpha 0 is a no-op; invalid stride rejected. */
    ASSERT_TRUE(sp_surface_rect_rgba(buf, sizeof(buf), 16, 4, 4, 0, 0, 1, 1,
                                     1, 2, 3, 0));
    ASSERT_EQ(buf[0], 7);
    ASSERT_FALSE(sp_surface_rect_rgba(buf, sizeof(buf), 8, 4, 4, 0, 0, 1, 1,
                                      1, 2, 3, 128));
}

static void test_text_rgba(void)
{
    uint8_t font[665];
    uint8_t buf[6 * 3 * 4];
    uint8_t big[12 * 6 * 4];
    uint8_t small[2 * 2 * 4];
    uint32_t i;
    const uint8_t *text = (const uint8_t *)"A";

    for (i = 0; i < sizeof(font); i++) {
        font[i] = (uint8_t)'0';
    }
    /* Glyph 'A' (code 65 -> base (65-32)*7 = 231):
     * row 0 mask 16 ('@') -> bit at col 0; row 1 mask 1 ('1') -> col 4. */
    font[231] = (uint8_t)'@';
    font[232] = (uint8_t)'1';
    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_rgba(buf, sizeof(buf), 24, 6, 3, 0, 0, 6, 3,
                                     0, 0, text, 1, font, sizeof(font), 1,
                                     10, 20, 30, 40));
    ASSERT_EQ(buf[(0 * 6 + 0) * 4 + 0], 10);
    ASSERT_EQ(buf[(0 * 6 + 0) * 4 + 1], 20);
    ASSERT_EQ(buf[(0 * 6 + 0) * 4 + 2], 30);
    ASSERT_EQ(buf[(0 * 6 + 0) * 4 + 3], 40);
    ASSERT_EQ(buf[(1 * 6 + 4) * 4 + 0], 10);
    ASSERT_EQ(buf[(0 * 6 + 1) * 4 + 0], 0);
    ASSERT_EQ(buf[(1 * 6 + 0) * 4 + 0], 0);
    /* scale 2 at (1,1): (0,0) -> block (1..2,1..2), (4,1) -> (9..10,3..4). */
    for (i = 0; i < sizeof(big); i++) {
        big[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_rgba(big, sizeof(big), 48, 12, 6, 0, 0, 12,
                                     6, 1, 1, text, 1, font, sizeof(font), 2,
                                     1, 2, 3, 4));
    ASSERT_EQ(big[(1 * 12 + 1) * 4 + 0], 1);
    ASSERT_EQ(big[(2 * 12 + 2) * 4 + 3], 4);
    ASSERT_EQ(big[(3 * 12 + 9) * 4 + 1], 2);
    ASSERT_EQ(big[(4 * 12 + 10) * 4 + 2], 3);
    ASSERT_EQ(big[(0 * 12 + 0) * 4 + 0], 0);
    /* Clip 1x1 keeps only (0,0). */
    for (i = 0; i < sizeof(small); i++) {
        small[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_rgba(small, sizeof(small), 8, 2, 2, 0, 0, 1,
                                     1, 0, 0, text, 1, font, sizeof(font), 1,
                                     9, 8, 7, 6));
    ASSERT_EQ(small[0], 9);
    ASSERT_EQ(small[(0 * 2 + 1) * 4 + 0], 0);
    ASSERT_FALSE(sp_surface_text_rgba(small, sizeof(small), 8, 2, 2, 0, 0, 2,
                                      2, 0, 0, text, 1, font, 664, 1, 9, 8, 7,
                                      6));
}

static void test_text_rgb565(void)
{
    uint8_t font[665];
    uint8_t buf[6 * 3 * 2];
    uint8_t big[12 * 6 * 2];
    uint32_t i;
    const uint8_t *text = (const uint8_t *)"A";
    /* 255,128,64 -> r5 31 (0xF800), g6 32 (0x0400), b5 8 -> 0xFC08. */
    const uint8_t lo = 0x08;
    const uint8_t hi = 0xFC;

    for (i = 0; i < sizeof(font); i++) {
        font[i] = (uint8_t)'0';
    }
    font[231] = (uint8_t)'@';
    font[232] = (uint8_t)'1';
    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0x55;
    }
    ASSERT_TRUE(sp_surface_text_rgb565(buf, sizeof(buf), 12, 6, 3, 0, 0, 6, 3,
                                       0, 0, text, 1, font, sizeof(font), 1,
                                       255, 128, 64, 255));
    ASSERT_EQ(buf[(0 * 6 + 0) * 2 + 0], lo);
    ASSERT_EQ(buf[(0 * 6 + 0) * 2 + 1], hi);
    ASSERT_EQ(buf[(1 * 6 + 4) * 2 + 0], lo);
    ASSERT_EQ(buf[(1 * 6 + 4) * 2 + 1], hi);
    ASSERT_EQ(buf[(0 * 6 + 1) * 2 + 0], 0x55);
    ASSERT_EQ(buf[(1 * 6 + 0) * 2 + 0], 0x55);
    /* scale 2 at (1,1): block (1..2,1..2) and block (9..10,3..4). */
    for (i = 0; i < sizeof(big); i++) {
        big[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_rgb565(big, sizeof(big), 24, 12, 6, 0, 0, 12,
                                       6, 1, 1, text, 1, font, sizeof(font), 2,
                                       255, 128, 64, 255));
    ASSERT_EQ(big[(1 * 12 + 1) * 2 + 0], lo);
    ASSERT_EQ(big[(2 * 12 + 2) * 2 + 1], hi);
    ASSERT_EQ(big[(3 * 12 + 9) * 2 + 0], lo);
    ASSERT_EQ(big[(4 * 12 + 10) * 2 + 1], hi);
    ASSERT_EQ(big[(0 * 12 + 0) * 2 + 0], 0);
    ASSERT_FALSE(sp_surface_text_rgb565(buf, sizeof(buf), 8, 6, 3, 0, 0, 6, 3,
                                        0, 0, text, 1, font, sizeof(font), 1,
                                        255, 128, 64, 255));
    ASSERT_FALSE(sp_surface_text_rgb565(buf, sizeof(buf), 12, 6, 3, 0, 0, 6, 3,
                                        0, 0, text, 1, font, 664, 1,
                                        255, 128, 64, 255));
}

static void test_text_cells(void)
{
    uint8_t font[665];
    uint8_t buf[20 * 14 * 4];
    uint8_t rgb[20 * 14 * 2];
    uint32_t i;
    const uint8_t *text = (const uint8_t *)"A";

    for (i = 0; i < sizeof(font); i++) {
        font[i] = (uint8_t)'0';
    }
    /* Glyph 'A': row 0 mask 14 -> cols 1..3; row 1 mask 17 -> cols 0,4. */
    font[231] = (uint8_t)'>'; /* 62 - 48 = 14 */
    font[232] = (uint8_t)'A'; /* 65 - 48 = 17 */
    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_cells_rgba(buf, sizeof(buf), 80, 20, 14, 0, 0,
                                           text, 1, font, sizeof(font), 20, 14,
                                           10, 20, 30, 40));
    /* cell 20x14: col*20/5 = col*4; row*14/7 = row*2. */
    ASSERT_EQ(buf[(0 * 20 + 4) * 4 + 0], 10);
    ASSERT_EQ(buf[(0 * 20 + 12) * 4 + 3], 40);
    ASSERT_EQ(buf[(2 * 20 + 0) * 4 + 1], 20);
    ASSERT_EQ(buf[(2 * 20 + 16) * 4 + 2], 30);
    ASSERT_EQ(buf[(0 * 20 + 0) * 4 + 0], 0);
    ASSERT_EQ(buf[(1 * 20 + 4) * 4 + 0], 0);
    for (i = 0; i < sizeof(rgb); i++) {
        rgb[i] = 0;
    }
    ASSERT_TRUE(sp_surface_text_cells_rgb565(rgb, sizeof(rgb), 40, 20, 14, 0,
                                             0, text, 1, font, sizeof(font),
                                             20, 14, 255, 0, 0, 0));
    /* red 255,0,0 -> 0xF800 -> lo 0, hi 248. */
    ASSERT_EQ(rgb[(0 * 20 + 4) * 2 + 0], 0);
    ASSERT_EQ(rgb[(0 * 20 + 4) * 2 + 1], 248);
    ASSERT_EQ(rgb[(2 * 20 + 0) * 2 + 1], 248);
    ASSERT_EQ(rgb[(0 * 20 + 0) * 2 + 1], 0);
    ASSERT_FALSE(sp_surface_text_cells_rgba(buf, sizeof(buf), 40, 20, 14, 0,
                                            0, text, 1, font, sizeof(font), 20,
                                            14, 1, 2, 3, 4));
    ASSERT_FALSE(sp_surface_text_cells_rgba(buf, sizeof(buf), 80, 20, 14, 0,
                                            0, text, 1, font, 664, 20, 14, 1,
                                            2, 3, 4));
}

static void test_blit_rgba(void)
{
    uint8_t dst[3 * 3 * 4];
    uint8_t src[2 * 2 * 4];
    uint32_t i;

    for (i = 0; i < sizeof(dst); i += 4) {
        dst[i] = 10;
        dst[i + 1] = 20;
        dst[i + 2] = 30;
        dst[i + 3] = 40;
    }
    /* src: (0,0) opaque, (1,0) half-alpha, (0,1) transparent, (1,1) opaque. */
    src[0] = 200; src[1] = 100; src[2] = 50; src[3] = 255;
    src[4] = 100; src[5] = 0;   src[6] = 200; src[7] = 128;
    src[8] = 1;   src[9] = 2;   src[10] = 3;  src[11] = 0;
    src[12] = 7;  src[13] = 8;  src[14] = 9;  src[15] = 255;
    /* Clip excludes column 3 (out of surface) and row 0? clip 0,0,3,2 with
     * destination at (1,1), scale 1: src (0,0) -> dst (1,1), etc. */
    ASSERT_TRUE(sp_surface_blit_rgba(dst, sizeof(dst), 12, 3, 3, 0, 0, 3, 2,
                                     src, sizeof(src), 2, 2, 1, 1, 1));
    /* (1,1): opaque copy */
    ASSERT_EQ(dst[(1 * 3 + 1) * 4 + 0], 200);
    ASSERT_EQ(dst[(1 * 3 + 1) * 4 + 3], 255);
    /* (2,1): half-alpha (100,0,200,128) over (10,20,30,40); alpha kept 40 */
    ASSERT_EQ(dst[(1 * 3 + 2) * 4 + 0], (100 * 128 + 10 * 127) / 255);
    ASSERT_EQ(dst[(1 * 3 + 2) * 4 + 1], (0 * 128 + 20 * 127) / 255);
    ASSERT_EQ(dst[(1 * 3 + 2) * 4 + 2], (200 * 128 + 30 * 127) / 255);
    ASSERT_EQ(dst[(1 * 3 + 2) * 4 + 3], 40);
    /* (1,2): transparent source leaves the destination untouched */
    ASSERT_EQ(dst[(2 * 3 + 1) * 4 + 0], 10);
    ASSERT_EQ(dst[(2 * 3 + 1) * 4 + 3], 40);
    /* (2,2) is clipped out (clip_h=2), untouched. */
    ASSERT_EQ(dst[(2 * 3 + 2) * 4 + 0], 10);
    /* (0,0) outside destination, untouched. */
    ASSERT_EQ(dst[0], 10);
    /* Scale 2 into a 4x4 surface at (0,0): pixel (3,3) copies src (1,1). */
    for (i = 0; i < sizeof(dst); i += 4) {
        dst[i] = 10; dst[i + 1] = 20; dst[i + 2] = 30; dst[i + 3] = 40;
    }
    ASSERT_TRUE(sp_surface_blit_rgba(dst, sizeof(dst), 12, 3, 3, 0, 0, 3, 3,
                                     src, sizeof(src), 2, 2, 0, 0, 2));
    ASSERT_EQ(dst[(0 * 3 + 0) * 4 + 0], 200);
    ASSERT_EQ(dst[(1 * 3 + 1) * 4 + 0], 200);
    ASSERT_EQ(dst[(2 * 3 + 2) * 4 + 0], 7);
    ASSERT_FALSE(sp_surface_blit_rgba(dst, sizeof(dst), 12, 3, 3, 0, 0, 3, 3,
                                      src, 4, 2, 2, 0, 0, 1));
}

static void test_blit_rgb565(void)
{
    uint8_t dst[2 * 2 * 2];
    uint8_t src[2 * 1 * 4];
    uint32_t i;
    uint32_t pixel = (200u >> 3) << 11 | (100u >> 2) << 5 | (50u >> 3);

    for (i = 0; i < sizeof(dst); i++) {
        dst[i] = 0xAA;
    }
    src[0] = 200; src[1] = 100; src[2] = 50; src[3] = 255;
    src[4] = 1;   src[5] = 2;   src[6] = 3;  src[7] = 0;
    ASSERT_TRUE(sp_surface_blit_rgb565(dst, sizeof(dst), 4, 2, 2, 0, 0, 2, 2,
                                       src, sizeof(src), 2, 1, 0, 0, 1));
    ASSERT_EQ(dst[0], pixel & 0xFFu);
    ASSERT_EQ(dst[1], (pixel >> 8) & 0xFFu);
    ASSERT_EQ(dst[2], 0xAA);
    ASSERT_EQ(dst[3], 0xAA);
}

static void test_raster_poly(void)
{
    uint8_t buf[4 * 4 * 4];
    const int32_t xs[4] = { 1, 3, 3, 1 };
    const int32_t ys[4] = { 1, 1, 3, 3 };
    uint32_t i;

    for (i = 0; i < sizeof(buf); i++) {
        buf[i] = 0;
    }
    ASSERT_TRUE(sp_surface_raster_poly(buf, sizeof(buf), 4, 4, xs, ys, 4,
                                       200u | (100u << 8) | (50u << 16) |
                                           (255u << 24)));
    /* Pixel centres inside [1,3) x [1,3): (1,1), (2,1), (1,2), (2,2). */
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 0], 200);
    ASSERT_EQ(buf[(2 * 4 + 2) * 4 + 1], 100);
    ASSERT_EQ(buf[(1 * 4 + 2) * 4 + 3], 255);
    ASSERT_EQ(buf[0], 0);
    ASSERT_EQ(buf[(0 * 4 + 3) * 4 + 3], 0);
    ASSERT_EQ(buf[(3 * 4 + 1) * 4 + 3], 0);
    /* Partial alpha over the opaque pixels blends RGB and keeps alpha 255:
     * (40*128 + 200*127)/255 = 119, (60*128 + 100*127)/255 = 79. */
    ASSERT_TRUE(sp_surface_raster_poly(buf, sizeof(buf), 4, 4, xs, ys, 4,
                                       40u | (60u << 8) | (80u << 16) |
                                           (128u << 24)));
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 0], (40 * 128 + 200 * 127) / 255);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 1], (60 * 128 + 100 * 127) / 255);
    ASSERT_EQ(buf[(1 * 4 + 1) * 4 + 3], 255);
    /* Fewer than 3 vertices or a short bitmap buffer is rejected. */
    ASSERT_FALSE(sp_surface_raster_poly(buf, sizeof(buf), 4, 4, xs, ys, 2,
                                        0xFFFFFFFFu));
    ASSERT_FALSE(sp_surface_raster_poly(buf, 8, 4, 4, xs, ys, 4, 0xFFFFFFFFu));
}

int main(void)
{
    SP_TEST_BEGIN_RUN("surface_test");
    test_fill();
    test_fill_rgb565();
    test_rect_rgba();
    test_text_rgba();
    test_text_rgb565();
    test_text_cells();
    test_blit_rgba();
    test_blit_rgb565();
    test_raster_poly();
    SP_TEST_END_RUN();
}
