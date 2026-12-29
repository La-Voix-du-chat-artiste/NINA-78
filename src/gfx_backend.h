#ifndef SP_GFX_BACKEND_H
#define SP_GFX_BACKEND_H

#include "gfx.h"

/* Private backend session layout. The public NinaGfxSession remains opaque. */
#define SP_GFX_EVENT_CAP ((size_t)32)

typedef enum {
    GFX_BACKEND_HEADLESS = 0,
    GFX_BACKEND_MACOS = 1,
    GFX_BACKEND_SDL = 2
} GfxBackendKind;

struct NinaGfxSession {
    bool used;
    uint64_t generation;
    SpArena *owner;
    NinaGfxConfig config;
    NinaGfxInfo info;
    uint64_t now_ns;
    uint64_t frames_presented;
    uint64_t frame_hash;
    size_t last_frame_bytes;
    NinaGfxEvent events[SP_GFX_EVENT_CAP];
    size_t event_head;
    size_t event_count;
    GfxBackendKind backend;
    void *backend_state;
};

/* Implemented only in the opt-in Objective-C native build. */
NinaGfxStatus GFX_macos_open(NinaGfxSession *session,
                             const NinaGfxConfig *config,
                             NinaGfxInfo *out_info);
NinaGfxStatus GFX_macos_close(NinaGfxSession *session);
NinaGfxStatus GFX_macos_present(NinaGfxSession *session,
                                const NinaGfxFrame *frame);
NinaGfxStatus GFX_macos_poll(NinaGfxSession *session,
                             NinaGfxEvent *out_event);
NinaGfxStatus GFX_macos_now_ns(NinaGfxSession *session, uint64_t *out_ns);
NinaGfxStatus GFX_macos_sleep_ns(NinaGfxSession *session,
                                 uint64_t duration_ns);

/* Private native test hook: enqueue an already validated event for the
 * synthetic lifecycle harness. This is not a NINA builtin or public ABI. */
NinaGfxStatus GFX_macos_test_inject(NinaGfxSession *session,
                                    const NinaGfxEvent *event);

/* Implemented only in the opt-in SDL3 backend build (host window via SDL3).
 * The SDL backend and the AppKit backend are mutually exclusive. */
NinaGfxStatus GFX_sdl_open(NinaGfxSession *session,
                           const NinaGfxConfig *config,
                           NinaGfxInfo *out_info);
NinaGfxStatus GFX_sdl_close(NinaGfxSession *session);
NinaGfxStatus GFX_sdl_present(NinaGfxSession *session,
                              const NinaGfxFrame *frame);
NinaGfxStatus GFX_sdl_poll(NinaGfxSession *session,
                           NinaGfxEvent *out_event);
NinaGfxStatus GFX_sdl_now_ns(NinaGfxSession *session, uint64_t *out_ns);
NinaGfxStatus GFX_sdl_sleep_ns(NinaGfxSession *session,
                               uint64_t duration_ns);

/* Private SDL test hook, same role as GFX_macos_test_inject. */
NinaGfxStatus GFX_sdl_test_inject(NinaGfxSession *session,
                                  const NinaGfxEvent *event);

#endif /* SP_GFX_BACKEND_H */
