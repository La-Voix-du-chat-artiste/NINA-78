#include "ninaos/pong.h"

#include <stdio.h>
#include <string.h>

static unsigned failures;

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: check failed: %s\n", __FILE__, __LINE__, \
                    #condition);                                             \
            failures++;                                                      \
        }                                                                    \
    } while (0)

static void make_running(NinaOsPong *game, uint32_t width, uint32_t height)
{
    NinaOsPongConfig config;
    CHECK(pong_default_config(&config, width, height) == NINAOS_OK);
    CHECK(pong_init(game, &config) == NINAOS_OK);
    CHECK(pong_handle_key(game, (uint8_t)' ', true) == NINAOS_OK);
}

static void test_initialization_and_input(void)
{
    NinaOsPongConfig config;
    NinaOsPong game;
    NinaOsPong before;
    CHECK(pong_default_config(NULL, 160, 120) == NINAOS_ERR_INVALID);
    CHECK(pong_default_config(&config, 31, 120) == NINAOS_ERR_INVALID);
    CHECK(pong_default_config(&config, 160, 120) == NINAOS_OK);
    CHECK(config.ball_width == 4 && config.paddle_height == 24);
    CHECK(pong_init(NULL, &config) == NINAOS_ERR_INVALID);
    CHECK(pong_init(&game, &config) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_READY);
    CHECK(game.left_score == 0 && game.right_score == 0);
    CHECK(game.frame_count == 0);
    CHECK(game.ball_x == (160 - 4) / 2 && game.ball_y == (120 - 4) / 2);
    CHECK(game.left_y >= 0 && game.left_y + 24 <= 120);
    CHECK(game.right_y >= 0 && game.right_y + 24 <= 120);
    CHECK(pong_handle_key(&game, (uint8_t)'p', true) == NINAOS_ERR_STATE);
    CHECK(game.state == NINAOS_PONG_READY);

    before = game;
    CHECK(pong_handle_key(&game, (uint8_t)'x', true) ==
          NINAOS_ERR_UNSUPPORTED);
    CHECK(game.state == before.state && game.ball_x == before.ball_x &&
          game.up_pressed == before.up_pressed);
    CHECK(pong_handle_key(&game, (uint8_t)' ', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_RUNNING);
    CHECK(pong_move_human_to(&game, -100) == NINAOS_OK);
    CHECK(game.left_y == 0);
    CHECK(pong_move_human_to(&game, 10000) == NINAOS_OK);
    CHECK(game.left_y == 120 - 24);
    CHECK(pong_handle_key(&game, (uint8_t)'w', true) == NINAOS_OK);
    CHECK(game.up_pressed);
    CHECK(pong_handle_key(&game, (uint8_t)'w', false) == NINAOS_OK);
    CHECK(!game.up_pressed);
    CHECK(pong_handle_key(&game, (uint8_t)'p', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_PAUSED);
    CHECK(pong_move_human_to(&game, 60) == NINAOS_ERR_STATE);
    CHECK(pong_step(&game) == NINAOS_ERR_STATE);
    CHECK(game.frame_count == 0);
    CHECK(pong_handle_key(&game, (uint8_t)'p', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_RUNNING);
    CHECK(pong_handle_key(&game, (uint8_t)'q', true) == NINAOS_OK);
    CHECK(game.quit_requested);
    CHECK(pong_handle_key(&game, (uint8_t)'q', false) == NINAOS_OK);
    CHECK(game.quit_requested);
    CHECK(pong_handle_key(&game, (uint8_t)'p', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_PAUSED);
    CHECK(pong_handle_key(&game, (uint8_t)'p', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_RUNNING);
}

static void test_wall_and_paddle_collisions(void)
{
    NinaOsPong game;
    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = 80;
    game.ball_y = 0;
    game.ball_vx = 2;
    game.ball_vy = -20;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.ball_y == 20 && game.ball_vy == 20);

    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = (int32_t)game.left_x + 5;
    game.ball_y = game.left_y;
    game.ball_vx = -20;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.ball_x == game.left_x + 4);
    CHECK(game.ball_vx == 20);
    CHECK(game.left_score == 0 && game.right_score == 0);

    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = game.right_x - 5;
    game.ball_y = game.right_y;
    game.ball_vx = 2;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.ball_x == game.right_x - 4);
    CHECK(game.ball_vx == -2);

    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = game.left_x;
    game.ball_y = game.left_y;
    game.ball_vx = 2;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.ball_vx == 2);
}

static void test_scoring_and_match_reset(void)
{
    NinaOsPong game;
    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = 0;
    game.ball_y = 60;
    game.ball_vx = -2;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.right_score == 1 && game.left_score == 0);
    CHECK(game.ball_x == (160 - 4) / 2 && game.ball_vx == -2);

    make_running(&game, 160, 120);
    game.config.cpu_speed = 0;
    game.ball_x = 160 - 4 - 1;
    game.ball_y = 60;
    game.ball_vx = 2;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.left_score == 1 && game.right_score == 0);
    CHECK(game.ball_x == (160 - 4) / 2 && game.ball_vx == 2);

    make_running(&game, 160, 120);
    game.state = NINAOS_PONG_OVER;
    game.left_score = 5;
    game.right_score = 3;
    CHECK(pong_reset_match(&game) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_READY);
    CHECK(game.left_score == 0 && game.right_score == 0);
    CHECK(game.frame_count == 0 && !game.quit_requested);
    CHECK(pong_reset_match(&game) == NINAOS_ERR_STATE);

    make_running(&game, 160, 120);
    game.left_score = 4;
    game.ball_x = 160 - 4 - 1;
    game.ball_y = 60;
    game.ball_vx = 2;
    game.ball_vy = 1;
    CHECK(pong_step(&game) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_OVER && game.left_score == 5);
    CHECK(pong_step(&game) == NINAOS_ERR_STATE);
    CHECK(pong_handle_key(&game, (uint8_t)' ', true) == NINAOS_OK);
    CHECK(game.state == NINAOS_PONG_READY && game.left_score == 0);
}

static void test_rendering(void)
{
    NinaOsPong game;
    NinaOsPongSurface surface;
    uint8_t pixels[160 * 120 * 2];
    uint8_t rgba[80 * 60 * 4];
    uint8_t small[8];
    size_t i;
    make_running(&game, 160, 120);
    surface = (NinaOsPongSurface){
        .data = pixels,
        .capacity = sizeof(pixels),
        .width = 160,
        .height = 120,
        .stride = 160 * 2,
        .bytes_per_pixel = 2,
    };
    CHECK(pong_render(&game, &surface) == NINAOS_OK);
    CHECK(pixels[(size_t)game.ball_y * surface.stride +
                 (size_t)game.ball_x * 2] == 0xff);
    CHECK(pixels[(size_t)game.ball_y * surface.stride +
                 (size_t)game.ball_x * 2 + 1] == 0xff);
    for (i = 0; i < sizeof(pixels); i++) {
        if (pixels[i] != 0) {
            break;
        }
    }
    CHECK(i < sizeof(pixels));

    {
        NinaOsPongConfig config;
        NinaOsPong small_game;
        CHECK(pong_default_config(&config, 80, 60) == NINAOS_OK);
        CHECK(pong_init(&small_game, &config) == NINAOS_OK);
        surface = (NinaOsPongSurface){
            .data = rgba,
            .capacity = sizeof(rgba),
            .width = 80,
            .height = 60,
            .stride = 80 * 4,
            .bytes_per_pixel = 4,
        };
        CHECK(pong_render(&small_game, &surface) == NINAOS_OK);
        CHECK(rgba[(size_t)small_game.ball_y * surface.stride +
                   (size_t)small_game.ball_x * 4 + 3] == 0xff);
    }

    memset(small, 0xa5, sizeof(small));
    surface.data = small;
    surface.capacity = sizeof(small);
    surface.width = 160;
    surface.height = 120;
    surface.stride = 160 * 2;
    surface.bytes_per_pixel = 2;
    CHECK(pong_render(&game, &surface) == NINAOS_ERR_LIMIT);
    for (i = 0; i < sizeof(small); i++) {
        CHECK(small[i] == 0xa5);
    }
    surface.data = pixels;
    surface.capacity = sizeof(pixels);
    surface.stride = 160 * 2 - 1;
    CHECK(pong_render(&game, &surface) == NINAOS_ERR_INVALID);
    surface.stride = 160 * 2;
    surface.data = NULL;
    CHECK(pong_render(&game, &surface) == NINAOS_ERR_INVALID);
}

static void test_pacer_and_overflow(void)
{
    NinaOsPongPacer pacer;
    NinaOsPong game;
    uint64_t sleep_ns = 99;
    uint64_t deadline;
    make_running(&game, 160, 120);
    CHECK(pong_pacer_init(&pacer, 100) == NINAOS_OK);
    deadline = pacer.next_deadline_ns;
    CHECK(deadline == 100 + NINAOS_PONG_FRAME_NS);
    CHECK(pong_pacer_sleep_ns(&pacer, 50, &sleep_ns) == NINAOS_OK);
    CHECK(sleep_ns == deadline - 50);
    CHECK(pong_pacer_sleep_ns(&pacer, deadline, &sleep_ns) == NINAOS_OK);
    CHECK(sleep_ns == 0);
    CHECK(pong_pacer_advance(&pacer, deadline - 1) == NINAOS_OK);
    CHECK(pacer.next_deadline_ns == deadline);
    CHECK(pong_pacer_advance(&pacer, deadline) == NINAOS_OK);
    CHECK(pacer.next_deadline_ns == deadline + NINAOS_PONG_FRAME_NS);
    CHECK(pong_pacer_advance(&pacer,
                             pacer.next_deadline_ns + 3 * NINAOS_PONG_FRAME_NS) ==
          NINAOS_OK);
    CHECK(pacer.next_deadline_ns > deadline + 3 * NINAOS_PONG_FRAME_NS);
    CHECK(pong_pacer_init(&pacer, UINT64_MAX) == NINAOS_ERR_OVERFLOW);
    pacer.initialized = false;
    CHECK(pong_pacer_sleep_ns(&pacer, 0, &sleep_ns) == NINAOS_ERR_INVALID);

    game.frame_count = UINT64_MAX;
    CHECK(pong_step(&game) == NINAOS_ERR_OVERFLOW);
    CHECK(game.frame_count == UINT64_MAX);
}

int main(void)
{
    test_initialization_and_input();
    test_wall_and_paddle_collisions();
    test_scoring_and_match_reset();
    test_rendering();
    test_pacer_and_overflow();
    if (failures == 0) {
        puts("NiNa_OS Pong host tests: PASS");
        return 0;
    }
    fprintf(stderr, "NiNa_OS Pong host tests: %u failure(s)\n", failures);
    return 1;
}
