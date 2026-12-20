#include "test.h"

#include <string.h>

#include "gfx.h"
#include "gfx_internal.h"

int sp_test_failures = 0;

static NinaGfxConfig headless_config(uint32_t width, uint32_t height)
{
    NinaGfxConfig config;

    memset(&config, 0, sizeof(config));
    config.width = width;
    config.height = height;
    config.format = NINA_GFX_FORMAT_RGBA8888;
    config.flags = NINA_GFX_FLAG_HEADLESS | NINA_GFX_FLAG_TEXT_INPUT;
    config.title = "gfx-test";
    return config;
}

static void test_open_validation_and_events(void)
{
    NinaGfxConfig config = headless_config(2, 2);
    NinaGfxSession *session = (NinaGfxSession *)1;
    NinaGfxInfo info;
    NinaGfxEvent event;
    SpArena arena;
    SpGfxSession *wrapper;
    GfxHeadlessStats stats;

    memset(&info, 0, sizeof(info));
    info.width = 123;
    ASSERT_EQ(NINA_GFX_OPEN(NULL, &session, &info), NINA_GFX_ERR_INVALID);
    ASSERT_TRUE(session == NULL);
    ASSERT_EQ(info.width, 123);
    ASSERT_TRUE(NINA_GFX_ERROR() != NULL);

    config.width = 0;
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info),
              NINA_GFX_ERR_INVALID);
    config = headless_config(2, 2);
    config.flags = 0;
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info),
              NINA_GFX_ERR_UNSUPPORTED);
    config = headless_config(2, 2);
    config.flags |= NINA_GFX_FLAG_DOUBLE_BUFFER;
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info),
              NINA_GFX_ERR_UNSUPPORTED);
    config = headless_config(2, 2);
    config.format = (NinaGfxPixelFormat)99;
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info),
              NINA_GFX_ERR_UNSUPPORTED);

    ASSERT_TRUE(sp_arena_init(&arena, 4096));
    config = headless_config(2, 2);
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info), NINA_GFX_OK);
    ASSERT_TRUE(session != NULL);
    ASSERT_EQ(info.width, 2);
    ASSERT_EQ(info.output_width, 2);
    ASSERT_TRUE(NINA_GFX_ERROR() == NULL);
    wrapper = sp_gfx_session_wrap(&arena, session);
    ASSERT_TRUE(wrapper != NULL);
    ASSERT_TRUE(sp_gfx_session_valid(wrapper, &arena));
    ASSERT_TRUE(GFX_headless_stats(session, &stats));
    ASSERT_EQ(stats.open_sessions, 1);
    ASSERT_EQ(stats.event_count, 1);

    ASSERT_EQ(NINA_GFX_POLL(session, &event), NINA_GFX_OK);
    ASSERT_EQ(event.type, NINA_GFX_EVENT_TEXT);
    ASSERT_EQ(event.as.text.length, 2);
    ASSERT_STREQ(event.as.text.bytes, "ok");
    ASSERT_EQ(NINA_GFX_POLL(session, &event), NINA_GFX_OK);
    ASSERT_EQ(event.type, NINA_GFX_EVENT_NONE);
    ASSERT_EQ(NINA_GFX_POLL(session, &event), NINA_GFX_OK);
    ASSERT_EQ(event.type, NINA_GFX_EVENT_NONE);
    ASSERT_TRUE(NINA_GFX_ERROR() == NULL);

    ASSERT_EQ(NINA_GFX_CLOSE(session), NINA_GFX_OK);
    sp_gfx_session_mark_closed(wrapper);
    ASSERT_FALSE(sp_gfx_session_valid(wrapper, &arena));
    ASSERT_EQ(NINA_GFX_CLOSE(session), NINA_GFX_ERR_STATE);
    ASSERT_FALSE(GFX_headless_stats(session, &stats));
    sp_arena_destroy(&arena);
}

static void test_present_time_and_generation(void)
{
    NinaGfxConfig config = headless_config(2, 2);
    NinaGfxSession *first = NULL;
    NinaGfxSession *second = NULL;
    NinaGfxInfo info;
    NinaGfxFrame frame;
    NinaGfxEvent event;
    SpArena arena;
    SpGfxSession *old_wrapper;
    SpGfxSession *new_wrapper;
    GfxHeadlessStats stats;
    uint8_t pixels[16] = {1, 2, 3, 4, 5, 6, 7, 8,
                          9, 10, 11, 12, 13, 14, 15, 16};
    uint64_t now = 99;

    ASSERT_TRUE(sp_arena_init(&arena, 4096));
    ASSERT_EQ(NINA_GFX_OPEN(&config, &first, &info), NINA_GFX_OK);
    old_wrapper = sp_gfx_session_wrap(&arena, first);
    ASSERT_TRUE(old_wrapper != NULL);

    memset(&frame, 0, sizeof(frame));
    frame.pixels = pixels;
    frame.width = 2;
    frame.height = 2;
    frame.pitch = 8;
    frame.format = NINA_GFX_FORMAT_RGBA8888;
    frame.destination.width = 2;
    frame.destination.height = 2;
    ASSERT_EQ(NINA_GFX_PRESENT(first, &frame), NINA_GFX_OK);
    ASSERT_TRUE(GFX_headless_stats(first, &stats));
    ASSERT_EQ(stats.frames_presented, 1);
    ASSERT_EQ(stats.last_frame_bytes, 16);
    ASSERT_TRUE(stats.frame_hash != UINT64_C(14695981039346656037));

    frame.pitch = 1;
    ASSERT_EQ(NINA_GFX_PRESENT(first, &frame), NINA_GFX_ERR_INVALID);
    ASSERT_TRUE(GFX_headless_stats(first, &stats));
    ASSERT_EQ(stats.frames_presented, 1);
    frame.pitch = 8;
    frame.destination.x = 1;
    ASSERT_EQ(NINA_GFX_PRESENT(first, &frame), NINA_GFX_ERR_INVALID);
    frame.destination.x = 0;
    frame.destination.width = UINT32_MAX;
    ASSERT_EQ(NINA_GFX_PRESENT(first, &frame), NINA_GFX_ERR_INVALID);
    frame.destination.width = 2;

    ASSERT_EQ(NINA_GFX_NOW_NS(first, &now), NINA_GFX_OK);
    ASSERT_EQ(now, 0);
    ASSERT_EQ(NINA_GFX_SLEEP_NS(first, 5), NINA_GFX_OK);
    ASSERT_EQ(NINA_GFX_NOW_NS(first, &now), NINA_GFX_OK);
    ASSERT_EQ(now, 5);
    ASSERT_EQ(NINA_GFX_SLEEP_NS(first, 0), NINA_GFX_OK);
    ASSERT_EQ(NINA_GFX_SLEEP_NS(first, UINT64_MAX),
              NINA_GFX_ERR_OVERFLOW);
    ASSERT_EQ(NINA_GFX_NOW_NS(first, &now), NINA_GFX_OK);
    ASSERT_EQ(now, 5);

    ASSERT_EQ(NINA_GFX_CLOSE(first), NINA_GFX_OK);
    sp_gfx_session_mark_closed(old_wrapper);
    ASSERT_EQ(NINA_GFX_OPEN(&config, &second, &info), NINA_GFX_OK);
    new_wrapper = sp_gfx_session_wrap(&arena, second);
    ASSERT_TRUE(new_wrapper != NULL);
    ASSERT_FALSE(sp_gfx_session_valid(old_wrapper, &arena));
    ASSERT_TRUE(sp_gfx_session_valid(new_wrapper, &arena));
    ASSERT_EQ(NINA_GFX_POLL(second, &event), NINA_GFX_OK);
    ASSERT_EQ(event.type, NINA_GFX_EVENT_TEXT);
    ASSERT_EQ(NINA_GFX_CLOSE(second), NINA_GFX_OK);
    sp_gfx_session_mark_closed(new_wrapper);
    sp_arena_destroy(&arena);
}

static void test_arena_isolation_and_cleanup(void)
{
    NinaGfxConfig config = headless_config(1, 1);
    NinaGfxSession *session = NULL;
    NinaGfxInfo info;
    SpArena a;
    SpArena b;
    SpGfxSession *wa;
    SpGfxSession *wb;
    GfxHeadlessStats stats;

    ASSERT_TRUE(sp_arena_init(&a, 4096));
    ASSERT_TRUE(sp_arena_init(&b, 4096));
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info), NINA_GFX_OK);
    wa = sp_gfx_session_wrap(&a, session);
    ASSERT_TRUE(wa != NULL);
    wb = sp_gfx_session_wrap(&b, session);
    ASSERT_TRUE(wb == NULL);
    ASSERT_TRUE(sp_gfx_session_valid(wa, &a));
    GFX_cleanup_arena(&b);
    ASSERT_TRUE(sp_gfx_session_valid(wa, &a));
    GFX_cleanup_arena(&a);
    ASSERT_FALSE(sp_gfx_session_valid(wa, &a));
    ASSERT_FALSE(GFX_headless_stats(session, &stats));
    sp_arena_destroy(&a);
    sp_arena_destroy(&b);
}

static void test_arena_pin_and_destroy(void)
{
    NinaGfxConfig config = headless_config(1, 1);
    NinaGfxSession *session = NULL;
    NinaGfxInfo info;
    SpArena arena;
    SpGfxSession *wrapper;
    GfxHeadlessStats stats;

    ASSERT_TRUE(sp_arena_init(&arena, 4096));
    ASSERT_EQ(NINA_GFX_OPEN(&config, &session, &info), NINA_GFX_OK);
    wrapper = sp_gfx_session_wrap(&arena, session);
    ASSERT_TRUE(wrapper != NULL);
    ASSERT_TRUE(arena.native_session_pinned);
    ASSERT_EQ(sp_arena_gc(&arena, NULL, 0), 0);
    /* Destruction, unlike explicit cleanup, releases the pool session even
     * though the arena and its wrapper storage are about to disappear. */
    sp_arena_destroy(&arena);
    ASSERT_FALSE(GFX_headless_stats(session, &stats));
}

int main(void)
{
    SP_TEST_BEGIN_RUN("gfx_test");
    test_open_validation_and_events();
    test_present_time_and_generation();
    test_arena_isolation_and_cleanup();
    test_arena_pin_and_destroy();
    SP_TEST_END_RUN();
}
