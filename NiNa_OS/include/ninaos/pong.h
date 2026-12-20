#ifndef NINAOS_PONG_H
#define NINAOS_PONG_H

#include "common.h"

/* Fixed-capacity, allocation-free Pong core shared by host tests and the
 * separately labeled Tab5 ESP-IDF reference. All positions and velocities are
 * integer pixels per fixed step; no wall clock or hosted libc is used. */
#define NINAOS_PONG_MAX_DIMENSION 4096u
#define NINAOS_PONG_MAX_SCORE 5u
#define NINAOS_PONG_FRAME_NS UINT64_C(16666667)

typedef enum {
    NINAOS_PONG_READY = 0,
    NINAOS_PONG_RUNNING = 1,
    NINAOS_PONG_PAUSED = 2,
    NINAOS_PONG_OVER = 3
} NinaOsPongState;

typedef struct NinaOsPongConfig {
    uint32_t width;
    uint32_t height;
    uint32_t ball_width;
    uint32_t ball_height;
    uint32_t paddle_width;
    uint32_t paddle_height;
    uint32_t left_margin;
    uint32_t right_margin;
    int32_t ball_speed_x;
    int32_t ball_speed_y;
    int32_t paddle_speed;
    int32_t cpu_speed;
} NinaOsPongConfig;

typedef struct NinaOsPong {
    NinaOsPongConfig config;
    int32_t ball_x;
    int32_t ball_y;
    int32_t ball_vx;
    int32_t ball_vy;
    int32_t left_x;
    int32_t right_x;
    int32_t left_y;
    int32_t right_y;
    uint32_t left_score;
    uint32_t right_score;
    NinaOsPongState state;
    bool up_pressed;
    bool down_pressed;
    bool quit_requested;
    uint64_t frame_count;
} NinaOsPong;

/* Surface rows are tightly or padded stride bytes. RGB565 is stored little
 * endian in two bytes. Four-byte surfaces use R, G, B, A bytes with A=255. */
typedef struct NinaOsPongSurface {
    uint8_t *data;
    size_t capacity;
    uint32_t width;
    uint32_t height;
    uint32_t stride;
    uint8_t bytes_per_pixel;
} NinaOsPongSurface;

typedef struct NinaOsPongPacer {
    uint64_t next_deadline_ns;
    bool initialized;
} NinaOsPongPacer;

NinaOsStatus pong_default_config(NinaOsPongConfig *config, uint32_t width,
                                 uint32_t height);
NinaOsStatus pong_init(NinaOsPong *game, const NinaOsPongConfig *config);
NinaOsStatus pong_reset_match(NinaOsPong *game);
/* Move the human paddle so its center is as close as possible to center_y.
 * The request is clamped to the playfield and is ignored unless running. */
NinaOsStatus pong_move_human_to(NinaOsPong *game, int32_t center_y);
/* ASCII controls: w/s movement, p pause, space start/reset, q quit. Unknown
 * keys return NINAOS_ERR_UNSUPPORTED and leave the game unchanged. */
NinaOsStatus pong_handle_key(NinaOsPong *game, uint8_t key, bool pressed);
NinaOsStatus pong_step(NinaOsPong *game);
NinaOsStatus pong_render(const NinaOsPong *game, NinaOsPongSurface *surface);

/* Monotonic fixed-step pacing helpers. A zero sleep duration means the
 * deadline has arrived; callers remain responsible for the actual sleep. */
NinaOsStatus pong_pacer_init(NinaOsPongPacer *pacer, uint64_t now_ns);
NinaOsStatus pong_pacer_sleep_ns(const NinaOsPongPacer *pacer, uint64_t now_ns,
                                 uint64_t *sleep_ns);
NinaOsStatus pong_pacer_advance(NinaOsPongPacer *pacer, uint64_t now_ns);

#endif
