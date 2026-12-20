#include "ninaos/pong.h"

#define PONG_MAX_SPEED 256
#define PONG_REFLECT_GUARD 1024u

static bool pong_i64_to_i32(int64_t value, int32_t *out)
{
    if (out == NULL || value < INT32_MIN || value > INT32_MAX) {
        return false;
    }
    *out = (int32_t)value;
    return true;
}

static bool pong_config_valid(const NinaOsPongConfig *config)
{
    int64_t left;
    int64_t right;
    if (config == NULL || config->width < 32 || config->height < 32 ||
        config->width > NINAOS_PONG_MAX_DIMENSION ||
        config->height > NINAOS_PONG_MAX_DIMENSION ||
        config->ball_width == 0 || config->ball_height == 0 ||
        config->paddle_width == 0 || config->paddle_height == 0 ||
        config->ball_width >= config->width ||
        config->ball_height >= config->height ||
        config->paddle_width >= config->width ||
        config->paddle_height > config->height ||
        config->ball_speed_x <= 0 || config->ball_speed_y <= 0 ||
        config->ball_speed_x > PONG_MAX_SPEED ||
        config->ball_speed_y > PONG_MAX_SPEED ||
        config->paddle_speed < 0 || config->cpu_speed < 0 ||
        config->paddle_speed > PONG_MAX_SPEED ||
        config->cpu_speed > PONG_MAX_SPEED) {
        return false;
    }
    left = (int64_t)config->left_margin;
    right = (int64_t)config->width - (int64_t)config->right_margin -
            (int64_t)config->paddle_width;
    if (left < 0 || right < left ||
        left + (int64_t)config->paddle_width +
            (int64_t)config->ball_width > right) {
        return false;
    }
    return true;
}

static int32_t pong_clamp_paddle(int64_t value, int64_t maximum)
{
    if (value < 0) {
        return 0;
    }
    if (value > maximum) {
        return (int32_t)maximum;
    }
    return (int32_t)value;
}

static void pong_center_ball(NinaOsPong *game, int32_t direction)
{
    const NinaOsPongConfig *config = &game->config;
    game->ball_x = (int32_t)(((int64_t)config->width -
                              (int64_t)config->ball_width) / 2);
    game->ball_y = (int32_t)(((int64_t)config->height -
                              (int64_t)config->ball_height) / 2);
    game->ball_vx = direction * config->ball_speed_x;
    game->ball_vy = config->ball_speed_y;
}

static bool pong_valid(const NinaOsPong *game)
{
    int64_t right_x;
    int64_t maximum_y;
    if (game == NULL || !pong_config_valid(&game->config) ||
        game->state < NINAOS_PONG_READY || game->state > NINAOS_PONG_OVER ||
        game->left_score > NINAOS_PONG_MAX_SCORE ||
        game->right_score > NINAOS_PONG_MAX_SCORE ||
        game->ball_vx == 0 || game->ball_vy == 0 ||
        game->ball_vx < -PONG_MAX_SPEED || game->ball_vx > PONG_MAX_SPEED ||
        game->ball_vy < -PONG_MAX_SPEED || game->ball_vy > PONG_MAX_SPEED) {
        return false;
    }
    right_x = (int64_t)game->config.width -
              (int64_t)game->config.right_margin -
              (int64_t)game->config.paddle_width;
    maximum_y = (int64_t)game->config.height -
                (int64_t)game->config.paddle_height;
    if ((int64_t)game->left_x != (int64_t)game->config.left_margin ||
        (int64_t)game->right_x != right_x ||
        game->ball_x < 0 || game->ball_y < 0 ||
        (int64_t)game->ball_x + (int64_t)game->config.ball_width >
            (int64_t)game->config.width ||
        (int64_t)game->ball_y + (int64_t)game->config.ball_height >
            (int64_t)game->config.height ||
        game->left_y < 0 || game->right_y < 0 ||
        (int64_t)game->left_y > maximum_y ||
        (int64_t)game->right_y > maximum_y) {
        return false;
    }
    return true;
}

NinaOsStatus pong_default_config(NinaOsPongConfig *config, uint32_t width,
                                 uint32_t height)
{
    NinaOsPongConfig next;
    if (config == NULL) {
        return NINAOS_ERR_INVALID;
    }
    next = (NinaOsPongConfig){
        .width = width,
        .height = height,
        .ball_width = 4,
        .ball_height = 4,
        .paddle_width = 4,
        .paddle_height = 24,
        .left_margin = 4,
        .right_margin = 4,
        .ball_speed_x = 2,
        .ball_speed_y = 1,
        .paddle_speed = 3,
        .cpu_speed = 2,
    };
    if (!pong_config_valid(&next)) {
        return NINAOS_ERR_INVALID;
    }
    *config = next;
    return NINAOS_OK;
}

NinaOsStatus pong_init(NinaOsPong *game, const NinaOsPongConfig *config)
{
    NinaOsPong next;
    int64_t right_x;
    int64_t center_y;
    if (game == NULL || !pong_config_valid(config)) {
        return NINAOS_ERR_INVALID;
    }
    next = (NinaOsPong){0};
    next.config = *config;
    next.state = NINAOS_PONG_READY;
    right_x = (int64_t)config->width - (int64_t)config->right_margin -
              (int64_t)config->paddle_width;
    center_y = ((int64_t)config->height -
                (int64_t)config->paddle_height) / 2;
    next.left_x = (int32_t)config->left_margin;
    next.right_x = (int32_t)right_x;
    next.left_y = (int32_t)center_y;
    next.right_y = (int32_t)center_y;
    pong_center_ball(&next, 1);
    if (!pong_valid(&next)) {
        return NINAOS_ERR_INVALID;
    }
    *game = next;
    return NINAOS_OK;
}

NinaOsStatus pong_reset_match(NinaOsPong *game)
{
    NinaOsPong next;
    if (game == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (!pong_valid(game) || game->state != NINAOS_PONG_OVER) {
        return NINAOS_ERR_STATE;
    }
    next = *game;
    next.left_score = 0;
    next.right_score = 0;
    next.frame_count = 0;
    next.state = NINAOS_PONG_READY;
    next.up_pressed = false;
    next.down_pressed = false;
    next.quit_requested = false;
    pong_center_ball(&next, 1);
    if (!pong_valid(&next)) {
        return NINAOS_ERR_STATE;
    }
    *game = next;
    return NINAOS_OK;
}

NinaOsStatus pong_move_human_to(NinaOsPong *game, int32_t center_y)
{
    NinaOsPong next;
    int64_t maximum_y;
    int64_t target;
    if (game == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (!pong_valid(game) || game->state != NINAOS_PONG_RUNNING) {
        return NINAOS_ERR_STATE;
    }
    next = *game;
    maximum_y = (int64_t)next.config.height -
                (int64_t)next.config.paddle_height;
    target = (int64_t)center_y - (int64_t)next.config.paddle_height / 2;
    next.left_y = pong_clamp_paddle(target, maximum_y);
    if (!pong_valid(&next)) {
        return NINAOS_ERR_STATE;
    }
    *game = next;
    return NINAOS_OK;
}

NinaOsStatus pong_handle_key(NinaOsPong *game, uint8_t key, bool pressed)
{
    NinaOsPong next;
    if (game == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (!pong_valid(game)) {
        return NINAOS_ERR_STATE;
    }
    if (key != (uint8_t)'w' && key != (uint8_t)'s' &&
        key != (uint8_t)'p' && key != (uint8_t)' ' &&
        key != (uint8_t)'q') {
        return NINAOS_ERR_UNSUPPORTED;
    }
    next = *game;
    switch (key) {
    case (uint8_t)'w':
        next.up_pressed = pressed;
        break;
    case (uint8_t)'s':
        next.down_pressed = pressed;
        break;
    case (uint8_t)'q':
        if (pressed) {
            next.quit_requested = true;
        }
        break;
    case (uint8_t)'p':
        if (!pressed) {
            break;
        }
        if (next.state == NINAOS_PONG_RUNNING) {
            next.state = NINAOS_PONG_PAUSED;
        } else if (next.state == NINAOS_PONG_PAUSED) {
            next.state = NINAOS_PONG_RUNNING;
        } else {
            return NINAOS_ERR_STATE;
        }
        break;
    case (uint8_t)' ':
        if (!pressed) {
            break;
        }
        if (next.state == NINAOS_PONG_READY) {
            next.state = NINAOS_PONG_RUNNING;
            pong_center_ball(&next, 1);
        } else if (next.state == NINAOS_PONG_OVER) {
            next.left_score = 0;
            next.right_score = 0;
            next.frame_count = 0;
            next.state = NINAOS_PONG_READY;
            next.up_pressed = false;
            next.down_pressed = false;
            next.quit_requested = false;
            pong_center_ball(&next, 1);
        } else {
            return NINAOS_ERR_STATE;
        }
        break;
    default:
        return NINAOS_ERR_UNSUPPORTED;
    }
    if (!pong_valid(&next)) {
        return NINAOS_ERR_STATE;
    }
    *game = next;
    return NINAOS_OK;
}

static NinaOsStatus pong_reflect_y(int64_t *position, int32_t *velocity,
                                   int64_t limit)
{
    unsigned guard = 0;
    if (position == NULL || velocity == NULL || limit <= 0) {
        return NINAOS_ERR_INVALID;
    }
    while (*position < 0 || *position > limit) {
        if (*position < 0) {
            *position = -*position;
        } else {
            *position = 2 * limit - *position;
        }
        *velocity = -*velocity;
        guard++;
        if (guard > PONG_REFLECT_GUARD) {
            return NINAOS_ERR_OVERFLOW;
        }
    }
    return NINAOS_OK;
}

static bool pong_swept_vertical_overlap(int64_t old_y, int64_t new_y,
                                        int64_t ball_height, int32_t paddle_y,
                                        int32_t paddle_height)
{
    int64_t first = old_y < new_y ? old_y : new_y;
    int64_t old_end = old_y + ball_height;
    int64_t new_end = new_y + ball_height;
    int64_t last = old_end > new_end ? old_end : new_end;
    int64_t paddle_end = (int64_t)paddle_y + (int64_t)paddle_height;
    return last >= (int64_t)paddle_y && first <= paddle_end;
}

NinaOsStatus pong_step(NinaOsPong *game)
{
    NinaOsPong next;
    int64_t old_x;
    int64_t old_y;
    int64_t next_x;
    int64_t next_y;
    int64_t maximum_paddle_y;
    NinaOsStatus status;
    if (game == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (!pong_valid(game) || game->state != NINAOS_PONG_RUNNING) {
        return NINAOS_ERR_STATE;
    }
    if (game->frame_count == UINT64_MAX) {
        return NINAOS_ERR_OVERFLOW;
    }
    next = *game;
    maximum_paddle_y = (int64_t)next.config.height -
                       (int64_t)next.config.paddle_height;
    if (next.up_pressed != next.down_pressed) {
        int64_t delta = next.up_pressed ? -(int64_t)next.config.paddle_speed :
                                          (int64_t)next.config.paddle_speed;
        next.left_y = pong_clamp_paddle((int64_t)next.left_y + delta,
                                        maximum_paddle_y);
    }
    if (next.ball_vx > 0) {
        int64_t ball_center = (int64_t)next.ball_y +
                              (int64_t)next.config.ball_height / 2;
        int64_t paddle_center = (int64_t)next.right_y +
                                (int64_t)next.config.paddle_height / 2;
        if (ball_center < paddle_center) {
            next.right_y = pong_clamp_paddle((int64_t)next.right_y -
                                             (int64_t)next.config.cpu_speed,
                                             maximum_paddle_y);
        } else if (ball_center > paddle_center) {
            next.right_y = pong_clamp_paddle((int64_t)next.right_y +
                                             (int64_t)next.config.cpu_speed,
                                             maximum_paddle_y);
        }
    } else {
        int64_t center = maximum_paddle_y / 2;
        if ((int64_t)next.right_y < center) {
            next.right_y = pong_clamp_paddle((int64_t)next.right_y +
                                             (int64_t)next.config.cpu_speed,
                                             maximum_paddle_y);
        } else if ((int64_t)next.right_y > center) {
            next.right_y = pong_clamp_paddle((int64_t)next.right_y -
                                             (int64_t)next.config.cpu_speed,
                                             maximum_paddle_y);
        }
    }

    old_x = next.ball_x;
    old_y = next.ball_y;
    next_x = old_x + (int64_t)next.ball_vx;
    next_y = old_y + (int64_t)next.ball_vy;
    status = pong_reflect_y(&next_y, &next.ball_vy,
                            (int64_t)next.config.height -
                                (int64_t)next.config.ball_height);
    if (status != NINAOS_OK) {
        return status;
    }

    if (next.ball_vx < 0 &&
        old_x >= (int64_t)next.left_x + (int64_t)next.config.paddle_width &&
        next_x <= (int64_t)next.left_x + (int64_t)next.config.paddle_width &&
        pong_swept_vertical_overlap(old_y, next_y,
                                    (int64_t)next.config.ball_height,
                                    next.left_y,
                                    (int32_t)next.config.paddle_height)) {
        next_x = (int64_t)next.left_x + (int64_t)next.config.paddle_width;
        next.ball_vx = -next.ball_vx;
    } else if (next.ball_vx > 0 &&
               old_x + (int64_t)next.config.ball_width <= (int64_t)next.right_x &&
               next_x + (int64_t)next.config.ball_width >=
                   (int64_t)next.right_x &&
               pong_swept_vertical_overlap(old_y, next_y,
                                           (int64_t)next.config.ball_height,
                                           next.right_y,
                                           (int32_t)next.config.paddle_height)) {
        next_x = (int64_t)next.right_x - (int64_t)next.config.ball_width;
        next.ball_vx = -next.ball_vx;
    }

    if (next_x < 0) {
        if (next.right_score >= NINAOS_PONG_MAX_SCORE) {
            return NINAOS_ERR_STATE;
        }
        next.right_score++;
        if (next.right_score == NINAOS_PONG_MAX_SCORE) {
            next.state = NINAOS_PONG_OVER;
        }
        pong_center_ball(&next, -1);
    } else if (next_x + (int64_t)next.config.ball_width >
               (int64_t)next.config.width) {
        if (next.left_score >= NINAOS_PONG_MAX_SCORE) {
            return NINAOS_ERR_STATE;
        }
        next.left_score++;
        if (next.left_score == NINAOS_PONG_MAX_SCORE) {
            next.state = NINAOS_PONG_OVER;
        }
        pong_center_ball(&next, 1);
    } else {
        if (!pong_i64_to_i32(next_x, &next.ball_x) ||
            !pong_i64_to_i32(next_y, &next.ball_y)) {
            return NINAOS_ERR_OVERFLOW;
        }
    }
    next.frame_count++;
    if (!pong_valid(&next)) {
        return NINAOS_ERR_STATE;
    }
    *game = next;
    return NINAOS_OK;
}

static void pong_write_pixel(NinaOsPongSurface *surface, size_t offset,
                             uint16_t color)
{
    if (surface->bytes_per_pixel == 2) {
        surface->data[offset] = (uint8_t)(color & 0xffu);
        surface->data[offset + 1] = (uint8_t)(color >> 8);
    } else {
        uint32_t red = ((uint32_t)color >> 11) & 0x1fu;
        uint32_t green = ((uint32_t)color >> 5) & 0x3fu;
        uint32_t blue = (uint32_t)color & 0x1fu;
        surface->data[offset] = (uint8_t)((red << 3) | (red >> 2));
        surface->data[offset + 1] = (uint8_t)((green << 2) | (green >> 4));
        surface->data[offset + 2] = (uint8_t)((blue << 3) | (blue >> 2));
        surface->data[offset + 3] = 0xffu;
    }
}

static NinaOsStatus pong_draw_rect(NinaOsPongSurface *surface, int64_t x,
                                   int64_t y, int64_t width, int64_t height,
                                   uint16_t color)
{
    int64_t x_end;
    int64_t y_end;
    int64_t row;
    if (width <= 0 || height <= 0) {
        return NINAOS_OK;
    }
    if (x > INT64_MAX - width || y > INT64_MAX - height) {
        return NINAOS_ERR_OVERFLOW;
    }
    x_end = x + width;
    y_end = y + height;
    if (x < 0) {
        x = 0;
    }
    if (y < 0) {
        y = 0;
    }
    if (x_end > (int64_t)surface->width) {
        x_end = (int64_t)surface->width;
    }
    if (y_end > (int64_t)surface->height) {
        y_end = (int64_t)surface->height;
    }
    if (x_end <= x || y_end <= y) {
        return NINAOS_OK;
    }
    for (row = y; row < y_end; row++) {
        size_t row_offset;
        int64_t column;
        if (!ninaos_mul_size((size_t)row, (size_t)surface->stride,
                             &row_offset)) {
            return NINAOS_ERR_OVERFLOW;
        }
        for (column = x; column < x_end; column++) {
            size_t pixel_offset;
            size_t pixel = (size_t)column;
            size_t bpp = (size_t)surface->bytes_per_pixel;
            if (!ninaos_add_size(row_offset, pixel * bpp, &pixel_offset) ||
                pixel_offset > surface->capacity - (size_t)surface->bytes_per_pixel) {
                return NINAOS_ERR_LIMIT;
            }
            pong_write_pixel(surface, pixel_offset, color);
        }
    }
    return NINAOS_OK;
}

static const uint8_t pong_digits[6][5] = {
    {0x7, 0x5, 0x5, 0x5, 0x7},
    {0x2, 0x6, 0x2, 0x2, 0x7},
    {0x7, 0x1, 0x7, 0x4, 0x7},
    {0x7, 0x1, 0x7, 0x1, 0x7},
    {0x5, 0x5, 0x7, 0x1, 0x1},
    {0x7, 0x4, 0x7, 0x1, 0x7},
};

static NinaOsStatus pong_draw_digit(NinaOsPongSurface *surface, uint32_t digit,
                                    int64_t x, int64_t y, uint32_t scale)
{
    uint32_t row;
    uint32_t column;
    if (digit > 5 || scale == 0) {
        return NINAOS_ERR_INVALID;
    }
    for (row = 0; row < 5; row++) {
        for (column = 0; column < 3; column++) {
            if ((pong_digits[digit][row] & (uint8_t)(1u << (2 - column))) != 0) {
                NinaOsStatus status = pong_draw_rect(
                    surface, x + (int64_t)column * (int64_t)scale,
                    y + (int64_t)row * (int64_t)scale, (int64_t)scale,
                    (int64_t)scale, 0xffffu);
                if (status != NINAOS_OK) {
                    return status;
                }
            }
        }
    }
    return NINAOS_OK;
}

NinaOsStatus pong_render(const NinaOsPong *game, NinaOsPongSurface *surface)
{
    size_t row_bytes;
    size_t required;
    size_t index;
    uint32_t scale;
    int64_t net_x;
    int64_t digit_width;
    NinaOsStatus status;
    if (game == NULL || surface == NULL || !pong_valid(game) ||
        surface->data == NULL ||
        (surface->bytes_per_pixel != 2 && surface->bytes_per_pixel != 4) ||
        surface->width != game->config.width ||
        surface->height != game->config.height) {
        return NINAOS_ERR_INVALID;
    }
    if (!ninaos_mul_size((size_t)surface->width,
                         (size_t)surface->bytes_per_pixel, &row_bytes)) {
        return NINAOS_ERR_OVERFLOW;
    }
    if (surface->stride < row_bytes) {
        return NINAOS_ERR_INVALID;
    }
    if (!ninaos_mul_size((size_t)surface->stride, (size_t)surface->height,
                         &required)) {
        return NINAOS_ERR_OVERFLOW;
    }
    if (surface->capacity < required) {
        return NINAOS_ERR_LIMIT;
    }
    for (index = 0; index < required; index++) {
        surface->data[index] = 0;
    }

    net_x = (int64_t)game->config.width / 2 - 1;
    for (index = 0; index < game->config.height; index += 16) {
        status = pong_draw_rect(surface, net_x, (int64_t)index, 2, 8, 0xffffu);
        if (status != NINAOS_OK) {
            return status;
        }
    }
    status = pong_draw_rect(surface, game->left_x, game->left_y,
                            game->config.paddle_width, game->config.paddle_height,
                            0x07ffu);
    if (status == NINAOS_OK) {
        status = pong_draw_rect(surface, game->right_x, game->right_y,
                                game->config.paddle_width,
                                game->config.paddle_height, 0xf800u);
    }
    if (status == NINAOS_OK) {
        status = pong_draw_rect(surface, game->ball_x, game->ball_y,
                                game->config.ball_width, game->config.ball_height,
                                0xffffu);
    }
    if (status != NINAOS_OK) {
        return status;
    }

    scale = game->config.width >= 320 && game->config.height >= 240 ? 2u : 1u;
    digit_width = (int64_t)3 * (int64_t)scale;
    status = pong_draw_digit(surface, game->left_score, 4, 4, scale);
    if (status == NINAOS_OK) {
        status = pong_draw_digit(surface, game->right_score,
                                 (int64_t)game->config.width - 4 - digit_width,
                                 4, scale);
    }
    return status;
}

NinaOsStatus pong_pacer_init(NinaOsPongPacer *pacer, uint64_t now_ns)
{
    NinaOsPongPacer next;
    if (pacer == NULL) {
        return NINAOS_ERR_INVALID;
    }
    if (now_ns > UINT64_MAX - NINAOS_PONG_FRAME_NS) {
        return NINAOS_ERR_OVERFLOW;
    }
    next.next_deadline_ns = now_ns + NINAOS_PONG_FRAME_NS;
    next.initialized = true;
    *pacer = next;
    return NINAOS_OK;
}

NinaOsStatus pong_pacer_sleep_ns(const NinaOsPongPacer *pacer, uint64_t now_ns,
                                 uint64_t *sleep_ns)
{
    if (pacer == NULL || sleep_ns == NULL || !pacer->initialized) {
        return NINAOS_ERR_INVALID;
    }
    *sleep_ns = now_ns >= pacer->next_deadline_ns ?
                0 : pacer->next_deadline_ns - now_ns;
    return NINAOS_OK;
}

NinaOsStatus pong_pacer_advance(NinaOsPongPacer *pacer, uint64_t now_ns)
{
    uint64_t steps;
    uint64_t available;
    if (pacer == NULL || !pacer->initialized) {
        return NINAOS_ERR_INVALID;
    }
    if (now_ns < pacer->next_deadline_ns) {
        return NINAOS_OK;
    }
    steps = (now_ns - pacer->next_deadline_ns) / NINAOS_PONG_FRAME_NS + 1;
    available = (UINT64_MAX - pacer->next_deadline_ns) / NINAOS_PONG_FRAME_NS;
    if (steps > available) {
        return NINAOS_ERR_OVERFLOW;
    }
    pacer->next_deadline_ns += steps * NINAOS_PONG_FRAME_NS;
    return NINAOS_OK;
}
