#ifndef SP_GFX_INTERNAL_H
#define SP_GFX_INTERNAL_H

#include "gfx_backend.h"

/* Private headless observations for deterministic C acceptance tests. This
 * is not a public platform operation and is not exposed to NINA builtins. */
typedef struct {
    uint64_t frames_presented;
    uint64_t frame_hash;
    uint64_t now_ns;
    size_t last_frame_bytes;
    size_t event_count;
    size_t open_sessions;
} GfxHeadlessStats;

bool GFX_headless_stats(const NinaGfxSession *session, GfxHeadlessStats *out);

/* Release all native sessions owned by an arena during VM destruction. */
void GFX_cleanup_arena(SpArena *arena);

/* Locked query used by arena GC; no native session is exposed. */
bool GFX_arena_pinned(const SpArena *arena);

#endif /* SP_GFX_INTERNAL_H */
