#include "gfx.h"
#include "gfx_internal.h"

#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "checked.h"

#define SP_GFX_MAX_SESSIONS ((size_t)16)
#define SP_GFX_MAX_PIXELS ((size_t)16 * 1024 * 1024)
#define SP_GFX_MAX_FRAME_BYTES ((size_t)64 * 1024 * 1024)
#define SP_GFX_FNV_OFFSET UINT64_C(14695981039346656037)
#define SP_GFX_FNV_PRIME UINT64_C(1099511628211)

static NinaGfxSession g_sessions[SP_GFX_MAX_SESSIONS];
static uint64_t g_next_generation = 1;
static pthread_mutex_t g_sessions_lock = PTHREAD_MUTEX_INITIALIZER;

static _Thread_local char g_gfx_error[256];
static _Thread_local bool g_gfx_error_set;

static void gfx_lock(void)
{
    (void)pthread_mutex_lock(&g_sessions_lock);
}

static void gfx_unlock(void)
{
    (void)pthread_mutex_unlock(&g_sessions_lock);
}

static void gfx_begin(void)
{
    g_gfx_error_set = false;
    g_gfx_error[0] = '\0';
}

static NinaGfxStatus gfx_fail(NinaGfxStatus status, const char *fmt, ...)
{
    if (!g_gfx_error_set) {
        va_list ap;
        int n;

        va_start(ap, fmt);
        n = vsnprintf(g_gfx_error, sizeof(g_gfx_error), fmt, ap);
        va_end(ap);
        if (n < 0) {
            (void)snprintf(g_gfx_error, sizeof(g_gfx_error),
                           "graphics operation failed");
        }
        g_gfx_error_set = true;
    }
    return status;
}

static NinaGfxStatus gfx_ok(void)
{
    g_gfx_error_set = false;
    g_gfx_error[0] = '\0';
    return NINA_GFX_OK;
}

static size_t gfx_bpp(NinaGfxPixelFormat format)
{
    switch (format) {
    case NINA_GFX_FORMAT_RGB565:
        return 2;
    case NINA_GFX_FORMAT_RGBA8888:
        return 4;
    default:
        return 0;
    }
}

static bool gfx_mul_size(size_t a, size_t b, size_t *out)
{
    return sp_checked_mul_size(a, b, out) == SP_ARITH_OK;
}

/* The session table lock must be held by every caller. */
static NinaGfxSession *gfx_find(NinaGfxSession *session)
{
    size_t i;

    if (session == NULL) {
        return NULL;
    }
    for (i = 0; i < SP_GFX_MAX_SESSIONS; i++) {
        if (g_sessions[i].used && &g_sessions[i] == session) {
            return &g_sessions[i];
        }
    }
    return NULL;
}

static bool gfx_title_valid(const char *title)
{
    size_t i = 0;

    if (title == NULL) {
        return true;
    }
    while (i <= NINA_GFX_MAX_TITLE) {
        if (title[i] == '\0') {
            return true;
        }
        i++;
    }
    return false;
}

NinaGfxStatus NINA_GFX_OPEN(const NinaGfxConfig *config,
                            NinaGfxSession **out_session,
                            NinaGfxInfo *out_info)
{
    NinaGfxInfo info;
    NinaGfxSession *session = NULL;
    NinaGfxStatus status;
    size_t i;
    size_t pixels;
    size_t frame_bytes;
    size_t bpp;
    uint32_t known_flags = NINA_GFX_FLAG_TEXT_INPUT |
                           NINA_GFX_FLAG_HEADLESS |
                           NINA_GFX_FLAG_DOUBLE_BUFFER;

    gfx_begin();
    gfx_lock();
    if (out_session == NULL) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "out_session is null");
        goto done;
    }
    *out_session = NULL;
    if (out_info == NULL || config == NULL) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "open output/config is null");
        goto done;
    }
    if (config->width == 0 || config->height == 0) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "dimensions must be nonzero");
        goto done;
    }
    if ((config->flags & ~known_flags) != 0) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "unknown graphics flags");
        goto done;
    }
    if ((config->flags & NINA_GFX_FLAG_HEADLESS) == 0) {
#if !defined(SP_HAVE_GFX_SDL) && !defined(SP_HAVE_GFX_MACOS)
        status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED,
                          "only the headless backend is available");
        goto done;
#elif defined(SP_HAVE_GFX_SDL)
        /* SDL3 accepts both RGBA8888 and RGB565 sessions; double buffering
         * is not part of the initial SDL profile. */
        if ((config->flags & NINA_GFX_FLAG_DOUBLE_BUFFER) != 0) {
            status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED,
                              "native double buffering is not available");
            goto done;
        }
#else
        if (config->format != NINA_GFX_FORMAT_RGBA8888) {
            status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED,
                              "native profile supports RGBA8888 only");
            goto done;
        }
        if ((config->flags & NINA_GFX_FLAG_DOUBLE_BUFFER) != 0) {
            status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED,
                              "native double buffering is not available");
            goto done;
        }
#endif
    } else if ((config->flags & NINA_GFX_FLAG_DOUBLE_BUFFER) != 0) {
        status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED,
                          "double buffering is not available in headless mode");
        goto done;
    }
    if (!gfx_title_valid(config->title)) {
        status = gfx_fail(NINA_GFX_ERR_LIMIT, "title is too long");
        goto done;
    }
    bpp = gfx_bpp(config->format);
    if (bpp == 0) {
        status = gfx_fail(NINA_GFX_ERR_UNSUPPORTED, "unsupported pixel format");
        goto done;
    }
    if (!gfx_mul_size((size_t)config->width, (size_t)config->height,
                      &pixels)) {
        status = gfx_fail(NINA_GFX_ERR_OVERFLOW, "pixel count overflow");
        goto done;
    }
    if (pixels > SP_GFX_MAX_PIXELS) {
        status = gfx_fail(NINA_GFX_ERR_LIMIT, "pixel count limit exceeded");
        goto done;
    }
    if (!gfx_mul_size(pixels, bpp, &frame_bytes)) {
        status = gfx_fail(NINA_GFX_ERR_OVERFLOW, "frame size overflow");
        goto done;
    }
    if (frame_bytes > SP_GFX_MAX_FRAME_BYTES) {
        status = gfx_fail(NINA_GFX_ERR_LIMIT, "frame size limit exceeded");
        goto done;
    }
    for (i = 0; i < SP_GFX_MAX_SESSIONS; i++) {
        if (!g_sessions[i].used) {
            session = &g_sessions[i];
            break;
        }
    }
    if (session == NULL) {
        status = gfx_fail(NINA_GFX_ERR_OOM, "graphics session pool is full");
        goto done;
    }

    memset(&info, 0, sizeof(info));
    info.width = config->width;
    info.height = config->height;
    info.output_width = config->width;
    info.output_height = config->height;
    info.format = config->format;
    info.flags = config->flags;

    memset(session, 0, sizeof(*session));
    session->used = true;
    if (g_next_generation == 0) {
        g_next_generation = 1;
    }
    session->generation = g_next_generation++;
    session->config = *config;
    session->config.title = NULL; /* never retain a borrowed title pointer */
    session->info = info;
    session->frame_hash = SP_GFX_FNV_OFFSET;
    session->backend = (config->flags & NINA_GFX_FLAG_HEADLESS) != 0
                           ? GFX_BACKEND_HEADLESS
#ifdef SP_HAVE_GFX_SDL
                           : GFX_BACKEND_SDL;
#else
                           : GFX_BACKEND_MACOS;
#endif
    session->backend_state = NULL;
#ifdef SP_HAVE_GFX_SDL
    if (session->backend == GFX_BACKEND_SDL) {
        status = GFX_sdl_open(session, config, &info);
        if (status != NINA_GFX_OK) {
            session->used = false;
            session->owner = NULL;
            session->event_count = 0;
            session->backend = GFX_BACKEND_HEADLESS;
            session->backend_state = NULL;
            status = gfx_fail(status, "native open failed");
            goto done;
        }
        session->info = info;
        *out_session = session;
        *out_info = session->info;
        status = gfx_ok();
        goto done;
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (session->backend == GFX_BACKEND_MACOS) {
        status = GFX_macos_open(session, config, &info);
        if (status != NINA_GFX_OK) {
            session->used = false;
            session->owner = NULL;
            session->event_count = 0;
            session->backend = GFX_BACKEND_HEADLESS;
            session->backend_state = NULL;
            status = gfx_fail(status, "native open failed");
            goto done;
        }
        session->info = info;
        *out_session = session;
        *out_info = session->info;
        status = gfx_ok();
        goto done;
    }
#endif
    if (session->backend == GFX_BACKEND_HEADLESS &&
        (config->flags & NINA_GFX_FLAG_TEXT_INPUT) != 0) {
        NinaGfxEvent *event = &session->events[0];

        event->type = NINA_GFX_EVENT_TEXT;
        event->as.text.length = 2;
        event->as.text.bytes[0] = 'o';
        event->as.text.bytes[1] = 'k';
        session->event_count = 1;
    }
    *out_session = session;
    *out_info = session->info;
    status = gfx_ok();

done:
    gfx_unlock();
    return status;
}

/* Close with the session-table lock already held. */
static NinaGfxStatus gfx_close_locked(NinaGfxSession *session)
{
    NinaGfxSession *found = gfx_find(session);

    if (found == NULL) {
        return gfx_fail(NINA_GFX_ERR_STATE, "invalid or closed session");
    }
#ifdef SP_HAVE_GFX_SDL
    if (found->backend == GFX_BACKEND_SDL) {
        NinaGfxStatus native_status = GFX_sdl_close(found);

        if (native_status != NINA_GFX_OK) {
            return gfx_fail(native_status, "native close failed");
        }
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (found->backend == GFX_BACKEND_MACOS) {
        NinaGfxStatus native_status = GFX_macos_close(found);

        if (native_status != NINA_GFX_OK) {
            return gfx_fail(native_status, "native close failed");
        }
    }
#endif
    found->used = false;
    found->owner = NULL;
    found->event_count = 0;
    found->backend = GFX_BACKEND_HEADLESS;
    found->backend_state = NULL;
    return gfx_ok();
}

NinaGfxStatus NINA_GFX_CLOSE(NinaGfxSession *session)
{
    NinaGfxStatus status;

    gfx_begin();
    gfx_lock();
    status = gfx_close_locked(session);
    gfx_unlock();
    return status;
}

NinaGfxStatus NINA_GFX_PRESENT(NinaGfxSession *session,
                               const NinaGfxFrame *frame)
{
    NinaGfxSession *found;
    NinaGfxStatus status;
    size_t bpp;
    size_t row_bytes;
    size_t frame_bytes;
    uint64_t dx;
    uint64_t dy;
    uint64_t hash;
    uint32_t y;

    gfx_begin();
    gfx_lock();
    found = gfx_find(session);
    if (found == NULL) {
        status = gfx_fail(NINA_GFX_ERR_STATE, "invalid or closed session");
        goto done;
    }
    if (frame == NULL || frame->pixels == NULL) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "frame or pixels is null");
        goto done;
    }
    if (frame->width != found->info.width ||
        frame->height != found->info.height ||
        frame->format != found->info.format) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "frame does not match session");
        goto done;
    }
    bpp = gfx_bpp(frame->format);
    if (bpp == 0 || !gfx_mul_size((size_t)frame->width, bpp, &row_bytes) ||
        frame->pitch < row_bytes ||
        !gfx_mul_size((size_t)frame->pitch, (size_t)frame->height,
                      &frame_bytes)) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "invalid frame pitch");
        goto done;
    }
    if (frame_bytes > SP_GFX_MAX_FRAME_BYTES) {
        status = gfx_fail(NINA_GFX_ERR_LIMIT, "frame size limit exceeded");
        goto done;
    }
    if (frame->destination.x < 0 || frame->destination.y < 0 ||
        frame->destination.width == 0 || frame->destination.height == 0) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "invalid destination rectangle");
        goto done;
    }
    dx = (uint32_t)frame->destination.x;
    dy = (uint32_t)frame->destination.y;
    if (dx > (uint64_t)found->info.output_width ||
        dy > (uint64_t)found->info.output_height ||
        (uint64_t)frame->destination.width >
            (uint64_t)found->info.output_width - dx ||
        (uint64_t)frame->destination.height >
            (uint64_t)found->info.output_height - dy) {
        status = gfx_fail(NINA_GFX_ERR_INVALID,
                          "destination is outside the output");
        goto done;
    }
    if (found->frames_presented == UINT64_MAX) {
        status = gfx_fail(NINA_GFX_ERR_OVERFLOW, "frame counter overflow");
        goto done;
    }

    hash = SP_GFX_FNV_OFFSET;
    for (y = 0; y < frame->height; y++) {
        const uint8_t *row = frame->pixels + (size_t)y * frame->pitch;
        size_t x;

        for (x = 0; x < row_bytes; x++) {
            hash ^= row[x];
            hash *= SP_GFX_FNV_PRIME;
        }
    }
#ifdef SP_HAVE_GFX_SDL
    if (found->backend == GFX_BACKEND_SDL) {
        status = GFX_sdl_present(found, frame);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native present failed");
            goto done;
        }
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (found->backend == GFX_BACKEND_MACOS) {
        status = GFX_macos_present(found, frame);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native present failed");
            goto done;
        }
    }
#endif
    found->frames_presented++;
    found->frame_hash = hash;
    found->last_frame_bytes = frame_bytes;
    status = gfx_ok();

done:
    gfx_unlock();
    return status;
}

NinaGfxStatus NINA_GFX_POLL(NinaGfxSession *session,
                            NinaGfxEvent *out_event)
{
    NinaGfxSession *found;
    NinaGfxStatus status;

    gfx_begin();
    gfx_lock();
    if (out_event == NULL) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "event output is null");
        goto done;
    }
    memset(out_event, 0, sizeof(*out_event));
    found = gfx_find(session);
    if (found == NULL) {
        status = gfx_fail(NINA_GFX_ERR_STATE, "invalid or closed session");
        goto done;
    }
#ifdef SP_HAVE_GFX_SDL
    if (found->backend == GFX_BACKEND_SDL) {
        status = GFX_sdl_poll(found, out_event);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native poll failed");
        }
        goto done;
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (found->backend == GFX_BACKEND_MACOS) {
        status = GFX_macos_poll(found, out_event);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native poll failed");
        }
        goto done;
    }
#endif
    if (found->event_count == 0) {
        status = gfx_ok();
        goto done;
    }
    *out_event = found->events[found->event_head];
    found->event_head = (found->event_head + 1) % SP_GFX_EVENT_CAP;
    found->event_count--;
    status = gfx_ok();

done:
    gfx_unlock();
    return status;
}

NinaGfxStatus NINA_GFX_NOW_NS(NinaGfxSession *session, uint64_t *out_ns)
{
    NinaGfxSession *found;
    NinaGfxStatus status;

    gfx_begin();
    gfx_lock();
    if (out_ns == NULL) {
        status = gfx_fail(NINA_GFX_ERR_INVALID, "time output is null");
        goto done;
    }
    found = gfx_find(session);
    if (found == NULL) {
        status = gfx_fail(NINA_GFX_ERR_STATE, "invalid or closed session");
        goto done;
    }
#ifdef SP_HAVE_GFX_SDL
    if (found->backend == GFX_BACKEND_SDL) {
        status = GFX_sdl_now_ns(found, out_ns);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native clock failed");
        }
        goto done;
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (found->backend == GFX_BACKEND_MACOS) {
        status = GFX_macos_now_ns(found, out_ns);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native clock failed");
        }
        goto done;
    }
#endif
    *out_ns = found->now_ns;
    status = gfx_ok();

done:
    gfx_unlock();
    return status;
}

NinaGfxStatus NINA_GFX_SLEEP_NS(NinaGfxSession *session,
                                uint64_t duration_ns)
{
    NinaGfxSession *found;
    NinaGfxStatus status;

    gfx_begin();
    gfx_lock();
    found = gfx_find(session);
    if (found == NULL) {
        status = gfx_fail(NINA_GFX_ERR_STATE, "invalid or closed session");
        goto done;
    }
#ifdef SP_HAVE_GFX_SDL
    if (found->backend == GFX_BACKEND_SDL) {
        status = GFX_sdl_sleep_ns(found, duration_ns);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native sleep failed");
        }
        goto done;
    }
#endif
#ifdef SP_HAVE_GFX_MACOS
    if (found->backend == GFX_BACKEND_MACOS) {
        status = GFX_macos_sleep_ns(found, duration_ns);
        if (status != NINA_GFX_OK) {
            status = gfx_fail(status, "native sleep failed");
        }
        goto done;
    }
#endif
    if (duration_ns > UINT64_MAX - found->now_ns) {
        status = gfx_fail(NINA_GFX_ERR_OVERFLOW, "sleep deadline overflow");
        goto done;
    }
    found->now_ns += duration_ns;
    status = gfx_ok();

done:
    gfx_unlock();
    return status;
}

const char *NINA_GFX_ERROR(void)
{
    return g_gfx_error_set ? g_gfx_error : NULL;
}

bool GFX_headless_stats(const NinaGfxSession *session, GfxHeadlessStats *out)
{
    GfxHeadlessStats stats;
    size_t i;
    size_t open_count = 0;
    bool found = false;

    if (session == NULL || out == NULL) {
        return false;
    }
    gfx_lock();
    memset(&stats, 0, sizeof(stats));
    for (i = 0; i < SP_GFX_MAX_SESSIONS; i++) {
        if (g_sessions[i].used) {
            open_count++;
            if (&g_sessions[i] == session) {
                stats.frames_presented = g_sessions[i].frames_presented;
                stats.frame_hash = g_sessions[i].frame_hash;
                stats.now_ns = g_sessions[i].now_ns;
                stats.last_frame_bytes = g_sessions[i].last_frame_bytes;
                stats.event_count = g_sessions[i].event_count;
                found = true;
            }
        }
    }
    if (found) {
        stats.open_sessions = open_count;
        *out = stats;
    }
    gfx_unlock();
    return found;
}

bool GFX_arena_pinned(const SpArena *arena)
{
    bool pinned = false;

    if (arena == NULL) {
        return false;
    }
    gfx_lock();
    pinned = arena->native_session_pinned;
    gfx_unlock();
    return pinned;
}

void GFX_cleanup_arena(SpArena *arena)
{
    size_t i;

    if (arena == NULL) {
        return;
    }
    gfx_lock();
    for (i = 0; i < SP_GFX_MAX_SESSIONS; i++) {
        if (g_sessions[i].used && g_sessions[i].owner == arena) {
            (void)gfx_close_locked(&g_sessions[i]);
        }
    }
    gfx_unlock();
}

SpGfxSession *sp_gfx_session_wrap(SpArena *arena, NinaGfxSession *native)
{
    SpGfxSession *wrapper = NULL;

    gfx_begin();
    gfx_lock();
    if (arena == NULL || native == NULL) {
        (void)gfx_fail(NINA_GFX_ERR_INVALID, "invalid session wrapper input");
        goto done;
    }
    if (native->owner != NULL && native->owner != arena) {
        (void)gfx_fail(NINA_GFX_ERR_STATE,
                       "session belongs to another arena");
        goto done;
    }
    wrapper = sp_arena_alloc(arena, sizeof(*wrapper));
    if (wrapper == NULL) {
        if (native->owner == NULL || native->owner == arena) {
            (void)gfx_close_locked(native);
        }
        (void)gfx_fail(NINA_GFX_ERR_OOM, "cannot allocate session wrapper");
        goto done;
    }
    arena->native_session_pinned = true;
    wrapper->arena = arena;
    wrapper->native = native;
    wrapper->info = native->info;
    wrapper->generation = native->generation;
    wrapper->closed = false;
    native->owner = arena;
    (void)gfx_ok();

done:
    gfx_unlock();
    return wrapper;
}

bool sp_gfx_session_valid(const SpGfxSession *session, const SpArena *arena)
{
    NinaGfxSession *native;
    bool valid = false;

    gfx_lock();
    if (session == NULL || arena == NULL || session->closed ||
        session->arena != arena || session->native == NULL) {
        goto done;
    }
    native = session->native;
    if (gfx_find(native) == native) {
        valid = native->owner == arena &&
                native->generation == session->generation;
    }

done:
    gfx_unlock();
    return valid;
}

void sp_gfx_session_mark_closed(SpGfxSession *session)
{
    gfx_lock();
    if (session != NULL) {
        session->closed = true;
    }
    gfx_unlock();
}
