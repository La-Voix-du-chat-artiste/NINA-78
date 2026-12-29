/* Native SDL3 GFX synthetic lifecycle harness.
 * This is a private backend test, not a NINA program or a public API test.
 * Physical input and visible pixels require a separate observation.
 */
#include <stdio.h>
#include <string.h>

#include "gfx_backend.h"

static int failures = 0;

#define CHECK(condition, message)                                             \
    do {                                                                      \
        if (!(condition)) {                                                   \
            fprintf(stderr, "FAIL: %s (line %d)\n", message, __LINE__);      \
            failures++;                                                       \
        }                                                                     \
    } while (0)

static void check_status(NinaGfxStatus actual, NinaGfxStatus expected,
                         const char *message)
{
    if (actual != expected) {
        fprintf(stderr, "FAIL: %s: status %d != %d\n", message, (int)actual,
                (int)expected);
        failures++;
    }
}

static void inject(NinaGfxSession *session, const NinaGfxEvent *event)
{
    check_status(GFX_sdl_test_inject(session, event), NINA_GFX_OK,
                 "private event injection");
}

static void drain_events(NinaGfxSession *session)
{
    size_t guard = 0;

    for (;;) {
        NinaGfxEvent event;
        NinaGfxStatus status;

        memset(&event, 0, sizeof(event));
        status = NINA_GFX_POLL(session, &event);
        check_status(status, NINA_GFX_OK, "drain native events");
        if (status != NINA_GFX_OK || event.type == NINA_GFX_EVENT_NONE) {
            return;
        }
        guard++;
        if (guard > SP_GFX_EVENT_CAP * 2) {
            CHECK(false, "native event drain is bounded");
            return;
        }
    }
}

static void poll_expect(NinaGfxSession *session, NinaGfxEventType type,
                        NinaGfxEvent *out)
{
    NinaGfxEvent event;
    NinaGfxStatus status;

    memset(&event, 0, sizeof(event));
    status = NINA_GFX_POLL(session, &event);
    check_status(status, NINA_GFX_OK, "poll injected event");
    if (status == NINA_GFX_OK) {
        CHECK(event.type == type, "poll event type");
        if (out != NULL) {
            *out = event;
        }
    }
}

static void test_rgba_lifecycle(void)
{
    NinaGfxConfig config;
    NinaGfxInfo info;
    NinaGfxInfo second_info;
    NinaGfxSession *session = NULL;
    NinaGfxSession *second_session = NULL;
    NinaGfxFrame frame;
    NinaGfxEvent event;
    uint8_t pixels[4 * 4 * 4];
    uint64_t before = 0;
    uint64_t after = 0;
    size_t i;

    memset(&config, 0, sizeof(config));
    config.width = 4;
    config.height = 4;
    config.format = NINA_GFX_FORMAT_RGBA8888;
    config.flags = NINA_GFX_FLAG_TEXT_INPUT;
    config.title = "NiNa SDL GFX test";
    check_status(NINA_GFX_OPEN(&config, &session, &info), NINA_GFX_OK,
                 "sdl open");
    if (session == NULL) {
        return;
    }
    CHECK(info.width == 4 && info.height == 4, "logical geometry");
    CHECK(info.output_width > 0 && info.output_height > 0,
          "positive output geometry");
    memset(&second_info, 0, sizeof(second_info));
    check_status(NINA_GFX_OPEN(&config, &second_session, &second_info),
                 NINA_GFX_ERR_STATE, "second sdl open rejected");
    CHECK(second_session == NULL, "failed second open returns no handle");

    for (i = 0; i < sizeof(pixels); i++) {
        pixels[i] = (uint8_t)(i % 256);
    }
    memset(&frame, 0, sizeof(frame));
    frame.pixels = pixels;
    frame.width = 4;
    frame.height = 4;
    frame.pitch = 16;
    frame.format = NINA_GFX_FORMAT_RGBA8888;
    frame.destination.x = 0;
    frame.destination.y = 0;
    frame.destination.width = 4;
    frame.destination.height = 4;
    frame.background.r = 0;
    frame.background.g = 0;
    frame.background.b = 0;
    frame.background.a = 255;
    check_status(NINA_GFX_PRESENT(session, &frame), NINA_GFX_OK,
                 "sdl present");

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_KEY;
    event.as.key.key = 119;
    event.as.key.pressed = true;
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_KEY, &event);
    CHECK(event.as.key.key == 119 && event.as.key.pressed,
          "key payload preserved");

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_TEXT;
    event.as.text.length = 2;
    event.as.text.bytes[0] = 'o';
    event.as.text.bytes[1] = 'k';
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_TEXT, &event);
    CHECK(event.as.text.length == 2 && event.as.text.bytes[0] == 'o' &&
              event.as.text.bytes[1] == 'k',
          "text payload preserved");

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_POINTER;
    event.as.pointer.x = 3;
    event.as.pointer.y = 2;
    event.as.pointer.buttons = 1;
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_POINTER, &event);
    CHECK(event.as.pointer.x == 3 && event.as.pointer.y == 2 &&
              event.as.pointer.buttons == 1,
          "pointer payload preserved");

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_RESIZE;
    event.as.resize.width = 8;
    event.as.resize.height = 6;
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_RESIZE, &event);
    CHECK(event.as.resize.width == 8 && event.as.resize.height == 6,
          "resize payload preserved");
    CHECK(session->info.output_width == 8 && session->info.output_height == 6,
          "resize updates session output geometry");

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_QUIT;
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_QUIT, NULL);

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_CLOSE;
    inject(session, &event);
    poll_expect(session, NINA_GFX_EVENT_CLOSE, NULL);

    /* Fill the private native queue, then verify critical quit preservation
     * and the explicit overflow result after accepted events are drained. */
    drain_events(session);
    for (i = 0; i < SP_GFX_EVENT_CAP; i++) {
        memset(&event, 0, sizeof(event));
        event.type = NINA_GFX_EVENT_KEY;
        event.as.key.key = 119;
        event.as.key.pressed = true;
        check_status(GFX_sdl_test_inject(session, &event), NINA_GFX_OK,
                     "fill native event queue");
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_QUIT;
    check_status(GFX_sdl_test_inject(session, &event), NINA_GFX_ERR_LIMIT,
                 "native queue overflow is explicit");
    for (i = 0; i < SP_GFX_EVENT_CAP; i++) {
        poll_expect(session, NINA_GFX_EVENT_KEY, NULL);
    }
    poll_expect(session, NINA_GFX_EVENT_QUIT, NULL);
    memset(&event, 0, sizeof(event));
    check_status(NINA_GFX_POLL(session, &event), NINA_GFX_ERR_LIMIT,
                 "native overflow remains observable");

    check_status(NINA_GFX_NOW_NS(session, &before), NINA_GFX_OK,
                 "native monotonic clock");
    check_status(NINA_GFX_SLEEP_NS(session, 1000000), NINA_GFX_OK,
                 "native checked sleep");
    check_status(NINA_GFX_NOW_NS(session, &after), NINA_GFX_OK,
                 "native clock after sleep");
    CHECK(after >= before + 1000000, "sleep advances monotonic time");

    check_status(NINA_GFX_CLOSE(session), NINA_GFX_OK, "native close");
    check_status(NINA_GFX_CLOSE(session), NINA_GFX_ERR_STATE,
                 "double close rejected");
    memset(&event, 0, sizeof(event));
    check_status(NINA_GFX_POLL(session, &event), NINA_GFX_ERR_STATE,
                 "use after close rejected");
}

static void test_rgb565_lifecycle(void)
{
    NinaGfxConfig config;
    NinaGfxInfo info;
    NinaGfxSession *session = NULL;
    NinaGfxFrame frame;
    uint8_t pixels[8 * 6 * 2];
    size_t i;

    memset(&config, 0, sizeof(config));
    config.width = 8;
    config.height = 6;
    config.format = NINA_GFX_FORMAT_RGB565;
    config.flags = 0;
    config.title = "NiNa SDL RGB565 test";
    check_status(NINA_GFX_OPEN(&config, &session, &info), NINA_GFX_OK,
                 "sdl rgb565 open");
    if (session == NULL) {
        return;
    }
    CHECK(info.width == 8 && info.height == 6, "rgb565 logical geometry");
    CHECK(info.format == NINA_GFX_FORMAT_RGB565, "rgb565 negotiated format");
    CHECK(info.output_width > 0 && info.output_height > 0,
          "rgb565 positive output geometry");
    for (i = 0; i < sizeof(pixels); i++) {
        pixels[i] = (uint8_t)((i * 7) % 256);
    }
    memset(&frame, 0, sizeof(frame));
    frame.pixels = pixels;
    frame.width = 8;
    frame.height = 6;
    frame.pitch = 16;
    frame.format = NINA_GFX_FORMAT_RGB565;
    frame.destination.x = 0;
    frame.destination.y = 0;
    frame.destination.width = info.output_width;
    frame.destination.height = info.output_height;
    frame.background.r = 0;
    frame.background.g = 0;
    frame.background.b = 0;
    frame.background.a = 255;
    check_status(NINA_GFX_PRESENT(session, &frame), NINA_GFX_OK,
                 "sdl rgb565 present");
    check_status(NINA_GFX_CLOSE(session), NINA_GFX_OK,
                 "sdl rgb565 close");
}

int main(void)
{
    test_rgba_lifecycle();
    test_rgb565_lifecycle();

    if (failures == 0) {
        puts("sdl synthetic GFX lifecycle: OK");
        return 0;
    }
    fprintf(stderr, "sdl synthetic GFX lifecycle: %d failure(s)\n", failures);
    return 1;
}
