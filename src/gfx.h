/* gfx.h — small hosted graphics platform ABI and native session wrapper.
 *
 * The seven NINA_GFX_* functions are the complete public platform surface.
 * GFX_* helpers and the SpGfxSession wrapper are runtime implementation
 * details, not additional platform operations.
 */
#ifndef SP_GFX_H
#define SP_GFX_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "arena.h"
#include "value.h"

typedef struct NinaGfxSession NinaGfxSession;

typedef enum {
    NINA_GFX_OK = 0,
    NINA_GFX_ERR_INVALID = -1,
    NINA_GFX_ERR_STATE = -2,
    NINA_GFX_ERR_LIMIT = -3,
    NINA_GFX_ERR_OVERFLOW = -4,
    NINA_GFX_ERR_UNSUPPORTED = -5,
    NINA_GFX_ERR_IO = -6,
    NINA_GFX_ERR_OOM = -7
} NinaGfxStatus;

typedef enum {
    NINA_GFX_FORMAT_RGB565 = 1,
    NINA_GFX_FORMAT_RGBA8888 = 2
} NinaGfxPixelFormat;

#define NINA_GFX_FLAG_TEXT_INPUT   (1u << 0)
#define NINA_GFX_FLAG_HEADLESS     (1u << 1)
#define NINA_GFX_FLAG_DOUBLE_BUFFER (1u << 2)
#define NINA_GFX_TEXT_MAX          ((size_t)64)
#define NINA_GFX_MAX_TITLE         ((size_t)128)

typedef struct {
    uint32_t width;
    uint32_t height;
    NinaGfxPixelFormat format;
    uint32_t flags;
    const char *title; /* optional NUL-terminated string, not retained */
} NinaGfxConfig;

typedef struct {
    uint32_t width;
    uint32_t height;
    uint32_t output_width;
    uint32_t output_height;
    NinaGfxPixelFormat format;
    uint32_t flags;
} NinaGfxInfo;

typedef struct {
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
} NinaGfxRect;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} NinaGfxColor;

typedef struct {
    const uint8_t *pixels; /* borrowed only for the duration of PRESENT */
    uint32_t width;
    uint32_t height;
    uint32_t pitch; /* bytes per source row */
    NinaGfxPixelFormat format;
    NinaGfxRect destination; /* output-pixel coordinates */
    NinaGfxColor background;
} NinaGfxFrame;

typedef enum {
    NINA_GFX_EVENT_NONE = 0,
    NINA_GFX_EVENT_QUIT,
    NINA_GFX_EVENT_CLOSE,
    NINA_GFX_EVENT_RESIZE,
    NINA_GFX_EVENT_KEY,
    NINA_GFX_EVENT_TEXT,
    NINA_GFX_EVENT_POINTER,
    NINA_GFX_EVENT_TOUCH
} NinaGfxEventType;

typedef struct {
    NinaGfxEventType type;
    union {
        struct {
            uint32_t width;
            uint32_t height;
        } resize;
        struct {
            uint32_t key;
            bool pressed;
        } key;
        struct {
            char bytes[NINA_GFX_TEXT_MAX];
            uint32_t length;
        } text;
        struct {
            int32_t x;
            int32_t y;
            uint32_t buttons;
        } pointer;
        struct {
            int32_t x;
            int32_t y;
            uint32_t id;
            bool down;
        } touch;
    } as;
} NinaGfxEvent;

NinaGfxStatus NINA_GFX_OPEN(const NinaGfxConfig *config,
                            NinaGfxSession **out_session,
                            NinaGfxInfo *out_info);
NinaGfxStatus NINA_GFX_CLOSE(NinaGfxSession *session);
NinaGfxStatus NINA_GFX_PRESENT(NinaGfxSession *session,
                               const NinaGfxFrame *frame);
NinaGfxStatus NINA_GFX_POLL(NinaGfxSession *session,
                            NinaGfxEvent *out_event);
NinaGfxStatus NINA_GFX_NOW_NS(NinaGfxSession *session, uint64_t *out_ns);
NinaGfxStatus NINA_GFX_SLEEP_NS(NinaGfxSession *session,
                                uint64_t duration_ns);
const char *NINA_GFX_ERROR(void);

/* Arena-owned wrapper used by the NINA adapter. The native handle remains
 * opaque to NINA values; the wrapper records its owning arena and close state. */
typedef struct SpGfxSession {
    SpArena *arena;
    NinaGfxSession *native;
    NinaGfxInfo info;
    uint64_t generation;
    bool closed;
} SpGfxSession;

SpGfxSession *sp_gfx_session_wrap(SpArena *arena, NinaGfxSession *native);
bool sp_gfx_session_valid(const SpGfxSession *session, const SpArena *arena);
void sp_gfx_session_mark_closed(SpGfxSession *session);

#endif /* SP_GFX_H */
