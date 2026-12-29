/* gfx_sdl.c — opt-in SDL3 host backend for NINA-78 graphics (NINA78_GFX_SDL=1).
 *
 * Same seven-operation NINA_GFX_* contract and event semantics as the AppKit
 * backend, but portable to macOS/Linux/Windows through SDL3. The window uses
 * high pixel density when available; logical geometry stays config.width x
 * config.height while output geometry is the renderer's pixel size.
 *
 * Initial profile: one active window/session per process, RGBA8888 and RGB565,
 * no double buffering, main-thread presentation/event pump (SDL contract).
 */
#define SDL_MAIN_HANDLED 1
#include <SDL3/SDL.h>

#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx_backend.h"

#define GFX_SDL_MAX_STATES ((size_t)16)
#define GFX_SDL_PUMP_MAX_EVENTS ((size_t)64)
#define GFX_SDL_SLEEP_CHUNK_NS UINT64_C(10000000)
#define GFX_SDL_MAX_DIMENSION ((uint32_t)16384)

typedef struct GfxSdlState {
    bool used;
    bool closing;
    NinaGfxSession *session;
    SDL_Window *window;
    SDL_Renderer *renderer;
    SDL_Texture *texture;
    SDL_WindowID window_id;
    uint32_t width;
    uint32_t height;
    NinaGfxPixelFormat format;
    bool text_input;
    NinaGfxEvent events[SP_GFX_EVENT_CAP];
    size_t event_head;
    size_t event_count;
    NinaGfxEvent critical[2];
    size_t critical_count;
    bool overflow;
    uint32_t output_width;
    uint32_t output_height;
    uint32_t mouse_buttons;
} GfxSdlState;

static GfxSdlState g_sdl_states[GFX_SDL_MAX_STATES];
static pthread_mutex_t g_sdl_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_sdl_owns_video = false;

/* Private host test aid: NINA_SDL_DUMP_PREFIX=dir/prefix writes each
 * presented frame as prefix-0000.ppm, prefix-0001.ppm, ... (logical frame,
 * RGB, no letterbox). Not a NINA builtin and not part of the public ABI. */
static unsigned g_sdl_dump_index = 0;
static bool g_sdl_dump_checked = false;
static const char *g_sdl_dump_prefix = NULL;

static void GFX_sdl_maybe_dump(const NinaGfxFrame *frame)
{
    char path[512];
    FILE *file;
    uint32_t x;
    uint32_t y;

    if (frame == NULL) {
        return;
    }
    if (!g_sdl_dump_checked) {
        g_sdl_dump_prefix = getenv("NINA_SDL_DUMP_PREFIX");
        g_sdl_dump_checked = true;
    }
    if (g_sdl_dump_prefix == NULL || g_sdl_dump_prefix[0] == '\0') {
        return;
    }
    if (snprintf(path, sizeof(path), "%s-%04u.ppm", g_sdl_dump_prefix,
                 g_sdl_dump_index) <= 0) {
        return;
    }
    file = fopen(path, "wb");
    if (file == NULL) {
        return;
    }
    (void)fprintf(file, "P6\n%u %u\n255\n", (unsigned)frame->width,
                  (unsigned)frame->height);
    for (y = 0; y < frame->height; y++) {
        const uint8_t *row = frame->pixels + (size_t)y * frame->pitch;

        for (x = 0; x < frame->width; x++) {
            if (frame->format == NINA_GFX_FORMAT_RGB565) {
                uint32_t value = (uint32_t)row[x * 2] |
                                 ((uint32_t)row[x * 2 + 1] << 8);
                uint32_t r5 = (value / 2048u) & 0x1fu;
                uint32_t g6 = (value / 32u) & 0x3fu;
                uint32_t b5 = value & 0x1fu;

                (void)fputc((int)((r5 * 255u) / 31u), file);
                (void)fputc((int)((g6 * 255u) / 63u), file);
                (void)fputc((int)((b5 * 255u) / 31u), file);
            } else {
                (void)fputc((int)row[x * 4], file);
                (void)fputc((int)row[x * 4 + 1], file);
                (void)fputc((int)row[x * 4 + 2], file);
            }
        }
    }
    (void)fclose(file);
    g_sdl_dump_index++;
}

static void GFX_sdl_lock(void)
{
    (void)pthread_mutex_lock(&g_sdl_lock);
}

static void GFX_sdl_unlock(void)
{
    (void)pthread_mutex_unlock(&g_sdl_lock);
}

static GfxSdlState *GFX_sdl_state(NinaGfxSession *session)
{
    if (session == NULL || session->backend != GFX_BACKEND_SDL) {
        return NULL;
    }
    return (GfxSdlState *)session->backend_state;
}

static NinaGfxStatus GFX_sdl_enqueue(GfxSdlState *state,
                                     const NinaGfxEvent *event)
{
    NinaGfxStatus status = NINA_GFX_OK;
    size_t tail;

    if (state == NULL || event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    GFX_sdl_lock();
    if (state->closing) {
        status = NINA_GFX_ERR_STATE;
        goto done;
    }
    if (state->event_count >= SP_GFX_EVENT_CAP) {
        state->overflow = true;
        if ((event->type == NINA_GFX_EVENT_QUIT ||
             event->type == NINA_GFX_EVENT_CLOSE) &&
            state->critical_count < 2) {
            state->critical[state->critical_count++] = *event;
        }
        status = NINA_GFX_ERR_LIMIT;
        goto done;
    }
    tail = (state->event_head + state->event_count) % SP_GFX_EVENT_CAP;
    state->events[tail] = *event;
    state->event_count++;

done:
    GFX_sdl_unlock();
    return status;
}

static NinaGfxStatus GFX_sdl_enqueue_key(GfxSdlState *state, uint32_t key,
                                         bool pressed)
{
    NinaGfxEvent event;

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_KEY;
    event.as.key.key = key;
    event.as.key.pressed = pressed;
    return GFX_sdl_enqueue(state, &event);
}

static NinaGfxStatus GFX_sdl_enqueue_text(GfxSdlState *state,
                                          const char *bytes, size_t length)
{
    NinaGfxEvent event;

    if (bytes == NULL || length > NINA_GFX_TEXT_MAX) {
        GFX_sdl_lock();
        if (state != NULL) {
            state->overflow = true;
        }
        GFX_sdl_unlock();
        return NINA_GFX_ERR_LIMIT;
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_TEXT;
    event.as.text.length = (uint32_t)length;
    if (length > 0) {
        memcpy(event.as.text.bytes, bytes, length);
    }
    return GFX_sdl_enqueue(state, &event);
}

static NinaGfxStatus GFX_sdl_enqueue_resize(GfxSdlState *state,
                                            uint32_t width, uint32_t height)
{
    NinaGfxEvent event;

    if (width == 0 || height == 0) {
        return NINA_GFX_ERR_INVALID;
    }
    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_RESIZE;
    event.as.resize.width = width;
    event.as.resize.height = height;
    return GFX_sdl_enqueue(state, &event);
}

static void GFX_sdl_enqueue_pointer(GfxSdlState *state, int32_t x, int32_t y,
                                    uint32_t buttons)
{
    NinaGfxEvent event;

    memset(&event, 0, sizeof(event));
    event.type = NINA_GFX_EVENT_POINTER;
    event.as.pointer.x = x;
    event.as.pointer.y = y;
    event.as.pointer.buttons = buttons;
    (void)GFX_sdl_enqueue(state, &event);
}

static uint32_t GFX_sdl_key_code(SDL_Keycode key)
{
    /* Same small Pong control set as the AppKit backend: w, s, space, p, q.
     * Other keys are ignored here; printable characters still arrive as text
     * when text input is enabled. */
    switch (key) {
    case SDLK_W:
        return 119u;
    case SDLK_S:
        return 115u;
    case SDLK_SPACE:
        return 32u;
    case SDLK_P:
        return 112u;
    case SDLK_Q:
        return 113u;
    default:
        return 0u;
    }
}

static uint32_t GFX_sdl_button_mask(uint32_t sdl_state)
{
    uint32_t mask = 0;

    if ((sdl_state & (uint32_t)SDL_BUTTON_LMASK) != 0) {
        mask |= 1u;
    }
    if ((sdl_state & (uint32_t)SDL_BUTTON_MMASK) != 0) {
        mask |= 2u;
    }
    if ((sdl_state & (uint32_t)SDL_BUTTON_RMASK) != 0) {
        mask |= 4u;
    }
    return mask;
}

static uint32_t GFX_sdl_button_bit(Uint8 button)
{
    switch (button) {
    case SDL_BUTTON_LEFT:
        return 1u;
    case SDL_BUTTON_MIDDLE:
        return 2u;
    case SDL_BUTTON_RIGHT:
        return 4u;
    default:
        return 0u;
    }
}

static bool GFX_sdl_pointer_logical(GfxSdlState *state, float window_x,
                                    float window_y, int32_t *out_x,
                                    int32_t *out_y)
{
    int ww = 0;
    int wh = 0;
    float fx;
    float fy;

    if (out_x == NULL || out_y == NULL || state == NULL ||
        state->window == NULL) {
        return false;
    }
    if (!SDL_GetWindowSize(state->window, &ww, &wh) || ww <= 0 || wh <= 0) {
        return false;
    }
    fx = window_x * (float)state->width / (float)ww;
    fy = window_y * (float)state->height / (float)wh;
    if (!(fx >= 0.0f)) {
        fx = 0.0f;
    }
    if (!(fy >= 0.0f)) {
        fy = 0.0f;
    }
    if (fx > (float)(state->width - 1u)) {
        fx = (float)(state->width - 1u);
    }
    if (fy > (float)(state->height - 1u)) {
        fy = (float)(state->height - 1u);
    }
    *out_x = (int32_t)fx;
    *out_y = (int32_t)fy;
    return true;
}

static void GFX_sdl_sync_output_size(GfxSdlState *state)
{
    int ow = 0;
    int oh = 0;

    if (state == NULL || state->renderer == NULL || state->closing) {
        return;
    }
    if (!SDL_GetRenderOutputSize(state->renderer, &ow, &oh) || ow <= 0 ||
        oh <= 0) {
        return;
    }
    if ((uint32_t)ow != state->output_width ||
        (uint32_t)oh != state->output_height) {
        state->output_width = (uint32_t)ow;
        state->output_height = (uint32_t)oh;
        (void)GFX_sdl_enqueue_resize(state, state->output_width,
                                     state->output_height);
    }
}

static bool GFX_sdl_text_has_control(const char *text)
{
    const unsigned char *p = (const unsigned char *)text;

    while (*p != '\0') {
        if (*p < 0x20u || *p == 0x7fu) {
            return true;
        }
        p++;
    }
    return false;
}

static void GFX_sdl_pump(GfxSdlState *state)
{
    SDL_Event ev;
    size_t pumped = 0;
    bool saw_resize = false;

    if (state == NULL || state->closing || !SDL_IsMainThread()) {
        return;
    }
    while (pumped < GFX_SDL_PUMP_MAX_EVENTS && SDL_PollEvent(&ev)) {
        pumped++;
        switch (ev.type) {
        case SDL_EVENT_QUIT: {
            NinaGfxEvent event;

            memset(&event, 0, sizeof(event));
            event.type = NINA_GFX_EVENT_QUIT;
            (void)GFX_sdl_enqueue(state, &event);
            break;
        }
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: {
            if (ev.window.windowID == state->window_id) {
                NinaGfxEvent event;

                memset(&event, 0, sizeof(event));
                event.type = NINA_GFX_EVENT_CLOSE;
                (void)GFX_sdl_enqueue(state, &event);
            }
            break;
        }
        case SDL_EVENT_WINDOW_RESIZED:
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
            saw_resize = true;
            break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            uint32_t key = GFX_sdl_key_code(ev.key.key);

            if (key != 0) {
                (void)GFX_sdl_enqueue_key(state, key, ev.key.down);
            }
            break;
        }
        case SDL_EVENT_TEXT_INPUT: {
            const char *text = ev.text.text;
            size_t length;

            if (text == NULL || state->session == NULL ||
                (state->session->config.flags & NINA_GFX_FLAG_TEXT_INPUT) ==
                    0) {
                break;
            }
            length = strlen(text);
            if (length == 0 || GFX_sdl_text_has_control(text)) {
                break;
            }
            (void)GFX_sdl_enqueue_text(state, text, length);
            break;
        }
        case SDL_EVENT_MOUSE_MOTION: {
            int32_t px = 0;
            int32_t py = 0;

            state->mouse_buttons = GFX_sdl_button_mask(ev.motion.state);
            if (GFX_sdl_pointer_logical(state, ev.motion.x, ev.motion.y, &px,
                                        &py)) {
                GFX_sdl_enqueue_pointer(state, px, py,
                                        state->mouse_buttons);
            }
            break;
        }
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            int32_t px = 0;
            int32_t py = 0;
            uint32_t bit = GFX_sdl_button_bit(ev.button.button);

            if (ev.button.down) {
                state->mouse_buttons |= bit;
            } else {
                state->mouse_buttons &= ~bit;
            }
            if (GFX_sdl_pointer_logical(state, ev.button.x, ev.button.y, &px,
                                        &py)) {
                GFX_sdl_enqueue_pointer(state, px, py,
                                        state->mouse_buttons);
            }
            break;
        }
        default:
            break;
        }
    }
    if (saw_resize) {
        GFX_sdl_sync_output_size(state);
    }
}

static void GFX_sdl_release_state(GfxSdlState *state)
{
    if (state == NULL) {
        return;
    }
    if (state->window != NULL && state->text_input) {
        (void)SDL_StopTextInput(state->window);
    }
    if (state->texture != NULL) {
        SDL_DestroyTexture(state->texture);
    }
    if (state->renderer != NULL) {
        SDL_DestroyRenderer(state->renderer);
    }
    if (state->window != NULL) {
        SDL_DestroyWindow(state->window);
    }
    state->texture = NULL;
    state->renderer = NULL;
    state->window = NULL;
    state->session = NULL;
    state->used = false;
    state->closing = false;
    state->event_head = 0;
    state->event_count = 0;
    state->critical_count = 0;
    state->overflow = false;
    state->mouse_buttons = 0;
}

NinaGfxStatus GFX_sdl_open(NinaGfxSession *session,
                           const NinaGfxConfig *config,
                           NinaGfxInfo *out_info)
{
    GfxSdlState *state = NULL;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    SDL_PixelFormat texture_format;
    SDL_BlendMode blend_mode;
    SDL_WindowFlags window_flags;
    const char *title;
    int out_w = 0;
    int out_h = 0;
    size_t i;
    bool owns_video = false;

    if (session == NULL || config == NULL || out_info == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    if (config->format != NINA_GFX_FORMAT_RGBA8888 &&
        config->format != NINA_GFX_FORMAT_RGB565) {
        return NINA_GFX_ERR_UNSUPPORTED;
    }
    if ((config->flags & (NINA_GFX_FLAG_HEADLESS |
                          NINA_GFX_FLAG_DOUBLE_BUFFER)) != 0) {
        return NINA_GFX_ERR_UNSUPPORTED;
    }
    if (config->width == 0 || config->height == 0) {
        return NINA_GFX_ERR_INVALID;
    }
    if (config->width > GFX_SDL_MAX_DIMENSION ||
        config->height > GFX_SDL_MAX_DIMENSION) {
        return NINA_GFX_ERR_LIMIT;
    }
    if (config->format == NINA_GFX_FORMAT_RGB565) {
        texture_format = SDL_PIXELFORMAT_RGB565;
        blend_mode = SDL_BLENDMODE_NONE;
    } else {
        /* NINA RGBA8888 is memory byte order R,G,B,A (straight alpha);
         * SDL_PIXELFORMAT_RGBA32 matches that byte order on every host. */
        texture_format = SDL_PIXELFORMAT_RGBA32;
        blend_mode = SDL_BLENDMODE_BLEND;
    }

    GFX_sdl_lock();
    for (i = 0; i < GFX_SDL_MAX_STATES; i++) {
        if (g_sdl_states[i].used) {
            GFX_sdl_unlock();
            return NINA_GFX_ERR_STATE;
        }
    }
    for (i = 0; i < GFX_SDL_MAX_STATES; i++) {
        if (!g_sdl_states[i].used) {
            state = &g_sdl_states[i];
            break;
        }
    }
    if (state == NULL) {
        GFX_sdl_unlock();
        return NINA_GFX_ERR_OOM;
    }
    memset(state, 0, sizeof(*state));
    state->used = true;
    state->session = session;
    state->width = config->width;
    state->height = config->height;
    state->format = config->format;
    state->text_input = (config->flags & NINA_GFX_FLAG_TEXT_INPUT) != 0;
    state->output_width = config->width;
    state->output_height = config->height;
    GFX_sdl_unlock();

    if (SDL_WasInit(SDL_INIT_VIDEO) == 0) {
        if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            GFX_sdl_release_state(state);
            return NINA_GFX_ERR_IO;
        }
        owns_video = true;
    }
    title = config->title != NULL ? config->title : "NiNa";
    window_flags = SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY;
    window = SDL_CreateWindow(title, (int)config->width, (int)config->height,
                              window_flags);
    if (window == NULL) {
        goto fail;
    }
    renderer = SDL_CreateRenderer(window, NULL);
    if (renderer == NULL) {
        goto fail;
    }
    texture = SDL_CreateTexture(renderer, texture_format,
                                SDL_TEXTUREACCESS_STREAMING,
                                (int)config->width, (int)config->height);
    if (texture == NULL) {
        goto fail;
    }
    if (!SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST) ||
        !SDL_SetTextureBlendMode(texture, blend_mode)) {
        goto fail;
    }
    if (state->text_input && !SDL_StartTextInput(window)) {
        goto fail;
    }
    if (!SDL_GetRenderOutputSize(renderer, &out_w, &out_h) || out_w <= 0 ||
        out_h <= 0) {
        goto fail;
    }

    state->window = window;
    state->renderer = renderer;
    state->texture = texture;
    state->window_id = SDL_GetWindowID(window);
    state->output_width = (uint32_t)out_w;
    state->output_height = (uint32_t)out_h;
    g_sdl_owns_video = owns_video;

    (void)SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
    (void)SDL_RenderClear(renderer);
    SDL_RenderPresent(renderer);

    out_info->width = config->width;
    out_info->height = config->height;
    out_info->output_width = state->output_width;
    out_info->output_height = state->output_height;
    out_info->format = config->format;
    out_info->flags = config->flags & ~NINA_GFX_FLAG_HEADLESS;
    session->backend_state = state;
    session->info = *out_info;
    session->now_ns = 0;
    return NINA_GFX_OK;

fail:
    if (texture != NULL) {
        SDL_DestroyTexture(texture);
    }
    if (renderer != NULL) {
        SDL_DestroyRenderer(renderer);
    }
    if (window != NULL) {
        SDL_DestroyWindow(window);
    }
    if (owns_video) {
        SDL_Quit();
    }
    GFX_sdl_release_state(state);
    return NINA_GFX_ERR_IO;
}

NinaGfxStatus GFX_sdl_close(NinaGfxSession *session)
{
    GfxSdlState *state = GFX_sdl_state(session);
    bool quit_video;

    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    GFX_sdl_lock();
    state->closing = true;
    GFX_sdl_unlock();
    GFX_sdl_release_state(state);
    quit_video = g_sdl_owns_video;
    g_sdl_owns_video = false;
    if (quit_video) {
        SDL_Quit();
    }
    session->backend_state = NULL;
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_sdl_present(NinaGfxSession *session,
                              const NinaGfxFrame *frame)
{
    GfxSdlState *state = GFX_sdl_state(session);
    SDL_Rect update_rect;
    SDL_FRect dst;
    size_t bpp;
    size_t row_bytes;

    if (state == NULL || frame == NULL || frame->pixels == NULL ||
        state->closing || state->texture == NULL || state->renderer == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    if (frame->format != state->format || frame->width != state->width ||
        frame->height != state->height) {
        return NINA_GFX_ERR_INVALID;
    }
    bpp = frame->format == NINA_GFX_FORMAT_RGB565 ? 2u : 4u;
    row_bytes = (size_t)frame->width * bpp;
    if ((size_t)frame->pitch < row_bytes) {
        return NINA_GFX_ERR_INVALID;
    }
    if ((size_t)frame->pitch == row_bytes) {
        if (!SDL_UpdateTexture(state->texture, NULL, frame->pixels,
                               (int)frame->pitch)) {
            return NINA_GFX_ERR_IO;
        }
    } else {
        uint32_t y;

        for (y = 0; y < frame->height; y++) {
            update_rect.x = 0;
            update_rect.y = (int)y;
            update_rect.w = (int)frame->width;
            update_rect.h = 1;
            if (!SDL_UpdateTexture(state->texture, &update_rect,
                                   frame->pixels + (size_t)y * frame->pitch,
                                   (int)row_bytes)) {
                return NINA_GFX_ERR_IO;
            }
        }
    }
    if (!SDL_SetRenderDrawColor(state->renderer, frame->background.r,
                                frame->background.g, frame->background.b,
                                frame->background.a) ||
        !SDL_RenderClear(state->renderer)) {
        return NINA_GFX_ERR_IO;
    }
    dst.x = (float)frame->destination.x;
    dst.y = (float)frame->destination.y;
    dst.w = (float)frame->destination.width;
    dst.h = (float)frame->destination.height;
    if (!SDL_RenderTexture(state->renderer, state->texture, NULL, &dst)) {
        return NINA_GFX_ERR_IO;
    }
    SDL_RenderPresent(state->renderer);
    GFX_sdl_maybe_dump(frame);
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_sdl_poll(NinaGfxSession *session, NinaGfxEvent *out_event)
{
    GfxSdlState *state = GFX_sdl_state(session);
    NinaGfxStatus status = NINA_GFX_OK;

    if (out_event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    GFX_sdl_pump(state);
    GFX_sdl_lock();
    memset(out_event, 0, sizeof(*out_event));
    if (state->event_count > 0) {
        *out_event = state->events[state->event_head];
        state->event_head = (state->event_head + 1) % SP_GFX_EVENT_CAP;
        state->event_count--;
        if (out_event->type == NINA_GFX_EVENT_RESIZE) {
            session->info.output_width = out_event->as.resize.width;
            session->info.output_height = out_event->as.resize.height;
        }
        goto done;
    }
    if (state->critical_count > 0) {
        size_t i;

        *out_event = state->critical[0];
        for (i = 1; i < state->critical_count; i++) {
            state->critical[i - 1] = state->critical[i];
        }
        state->critical_count--;
        goto done;
    }
    if (state->overflow) {
        state->overflow = false;
        status = NINA_GFX_ERR_LIMIT;
        goto done;
    }
    out_event->type = NINA_GFX_EVENT_NONE;

done:
    GFX_sdl_unlock();
    return status;
}

NinaGfxStatus GFX_sdl_test_inject(NinaGfxSession *session,
                                  const NinaGfxEvent *event)
{
    GfxSdlState *state = GFX_sdl_state(session);

    if (event == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    return GFX_sdl_enqueue(state, event);
}

NinaGfxStatus GFX_sdl_now_ns(NinaGfxSession *session, uint64_t *out_ns)
{
    uint64_t now;

    if (session == NULL || out_ns == NULL) {
        return NINA_GFX_ERR_INVALID;
    }
    if (GFX_sdl_state(session) == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    now = (uint64_t)SDL_GetTicksNS();
    if (now < session->now_ns) {
        return NINA_GFX_ERR_IO;
    }
    session->now_ns = now;
    *out_ns = now;
    return NINA_GFX_OK;
}

NinaGfxStatus GFX_sdl_sleep_ns(NinaGfxSession *session, uint64_t duration_ns)
{
    GfxSdlState *state = GFX_sdl_state(session);
    uint64_t deadline;
    uint64_t now;

    if (state == NULL) {
        return NINA_GFX_ERR_STATE;
    }
    if (!SDL_IsMainThread()) {
        return NINA_GFX_ERR_STATE;
    }
    if (duration_ns == 0) {
        return NINA_GFX_OK;
    }
    if (duration_ns > UINT64_MAX - session->now_ns) {
        return NINA_GFX_ERR_OVERFLOW;
    }
    deadline = session->now_ns + duration_ns;
    for (;;) {
        uint64_t chunk;

        if (GFX_sdl_now_ns(session, &now) != NINA_GFX_OK) {
            return NINA_GFX_ERR_IO;
        }
        if (now >= deadline) {
            break;
        }
        chunk = deadline - now;
        if (chunk > GFX_SDL_SLEEP_CHUNK_NS) {
            chunk = GFX_SDL_SLEEP_CHUNK_NS;
        }
        SDL_DelayNS(chunk);
        GFX_sdl_pump(state);
        if (state->closing) {
            return NINA_GFX_ERR_STATE;
        }
    }
    return NINA_GFX_OK;
}
