#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/i2c_master.h"
#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_touch.h"
#include "esp_lcd_touch_gt911.h"
#include "esp_lcd_touch_st7123.h"
#include "esp_timer.h"

#ifndef BSP_CONFIG_NO_GRAPHIC_LIB
#define BSP_CONFIG_NO_GRAPHIC_LIB 1
#endif
#include "bsp/display.h"
#include "bsp/touch.h"
#include "bsp/m5stack_tab5.h"
#include "ninaos/pong.h"

/* This is a reference application, not a freestanding NiNa_OS image. The
 * geometry below is the reviewed BSP native portrait layout. A logical
 * landscape image is rotated into it explicitly before presentation. */
#define TAB5_LOGICAL_W 1280u
#define TAB5_LOGICAL_H 720u
#define TAB5_NATIVE_W ((uint32_t)BSP_LCD_H_RES)
#define TAB5_NATIVE_H ((uint32_t)BSP_LCD_V_RES)
#define TAB5_ST712X_RAW_LIMIT 2048u
#define TAB5_ST7121_LANE_MBPS 965u

#ifndef NINAOS_PONG_BOUNDED_FRAMES
#define NINAOS_PONG_BOUNDED_FRAMES 0u
#endif

_Static_assert(BSP_LCD_H_RES == TAB5_LOGICAL_H,
               "reference requires the reviewed 720-pixel native width");
_Static_assert(BSP_LCD_V_RES == TAB5_LOGICAL_W,
               "reference requires the reviewed 1280-pixel native height");

typedef enum {
    TAB5_TOUCH_GT911 = 0,
    TAB5_TOUCH_ST7123 = 1,
    TAB5_TOUCH_ST7121 = 2
} Tab5TouchVariant;

typedef struct {
    esp_lcd_panel_handle_t panel;
    esp_lcd_panel_io_handle_t io;
    esp_lcd_touch_handle_t touch;
    Tab5TouchVariant touch_variant;
    uint8_t *logical_pixels;
    uint8_t *native_pixels;
    NinaOsPong game;
    NinaOsPongPacer pacer;
    uint8_t previous_touch_count;
    bool display_attempted;
    bool backlight_ready;
} Tab5App;

static esp_err_t tab5_core_status(NinaOsStatus status)
{
    return status == NINAOS_OK ? ESP_OK : ESP_ERR_INVALID_STATE;
}

static esp_err_t tab5_detect_touch(Tab5TouchVariant *variant)
{
    esp_lcd_panel_io_handle_t io = NULL;
    esp_lcd_panel_io_i2c_config_t config =
        ESP_LCD_TOUCH_IO_I2C_ST7123_CONFIG();
    uint8_t firmware = 0;
    esp_err_t err;
    esp_err_t delete_err;

    if (variant == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (i2c_master_probe(bsp_i2c_get_handle(),
                         ESP_LCD_TOUCH_IO_I2C_ST7123_ADDRESS, 100) == ESP_OK) {
        err = esp_lcd_new_panel_io_i2c(bsp_i2c_get_handle(), &config, &io);
        if (err != ESP_OK) {
            return err;
        }
        err = esp_lcd_panel_io_rx_param(io, 0x0000, &firmware, sizeof(firmware));
        delete_err = esp_lcd_panel_io_del(io);
        if (err != ESP_OK) {
            return err;
        }
        if (delete_err != ESP_OK) {
            return delete_err;
        }
        if (firmware == 1) {
            *variant = TAB5_TOUCH_ST7121;
            return ESP_OK;
        }
        if (firmware == 3) {
            *variant = TAB5_TOUCH_ST7123;
            return ESP_OK;
        }
        return ESP_ERR_NOT_SUPPORTED;
    }
    if (i2c_master_probe(bsp_i2c_get_handle(),
                         ESP_LCD_TOUCH_IO_I2C_GT911_ADDRESS_BACKUP, 100) == ESP_OK) {
        *variant = TAB5_TOUCH_GT911;
        return ESP_OK;
    }
    return ESP_ERR_NOT_FOUND;
}

/* Convert controller coordinates to the BSP native portrait coordinate system.
 * GT911 is treated as native BSP coordinates. ST712x references use raw
 * 0..2047 coordinates; this assumption must be validated for the pinned driver
 * and physical revision before hardware acceptance. */
static bool tab5_touch_native(Tab5TouchVariant variant, uint16_t raw_x,
                              uint16_t raw_y, uint32_t *native_x,
                              uint32_t *native_y)
{
    uint32_t x;
    uint32_t y;
    if (native_x == NULL || native_y == NULL) {
        return false;
    }
    if (variant == TAB5_TOUCH_GT911) {
        if (raw_x >= TAB5_NATIVE_W || raw_y >= TAB5_NATIVE_H) {
            return false;
        }
        x = raw_x;
        y = raw_y;
    } else {
        if (raw_x >= TAB5_ST712X_RAW_LIMIT ||
            raw_y >= TAB5_ST712X_RAW_LIMIT) {
            return false;
        }
        x = ((uint32_t)raw_x * TAB5_NATIVE_W) / TAB5_ST712X_RAW_LIMIT;
        y = ((uint32_t)raw_y * TAB5_NATIVE_H) / TAB5_ST712X_RAW_LIMIT;
    }
    if (x >= TAB5_NATIVE_W || y >= TAB5_NATIVE_H) {
        return false;
    }
    *native_x = x;
    *native_y = y;
    return true;
}

/* Inverse of the presentation rotation: native (x,y) -> logical (y, H-1-x). */
static bool tab5_touch_logical(Tab5TouchVariant variant, uint16_t raw_x,
                               uint16_t raw_y, int32_t *logical_x,
                               int32_t *logical_y)
{
    uint32_t native_x;
    uint32_t native_y;
    if (logical_x == NULL || logical_y == NULL ||
        !tab5_touch_native(variant, raw_x, raw_y, &native_x, &native_y) ||
        native_x >= TAB5_LOGICAL_H || native_y >= TAB5_LOGICAL_W) {
        return false;
    }
    *logical_x = (int32_t)native_y;
    *logical_y = (int32_t)(TAB5_LOGICAL_H - 1u - native_x);
    return true;
}

static void tab5_rotate_rgb565(const uint8_t *logical, uint8_t *native)
{
    uint32_t y;
    uint32_t x;
    for (y = 0; y < TAB5_LOGICAL_H; y++) {
        for (x = 0; x < TAB5_LOGICAL_W; x++) {
            size_t source = ((size_t)y * TAB5_LOGICAL_W + x) * 2u;
            size_t destination =
                ((size_t)x * TAB5_NATIVE_W + (TAB5_LOGICAL_H - 1u - y)) * 2u;
            native[destination] = logical[source];
            native[destination + 1] = logical[source + 1];
        }
    }
}

static esp_err_t tab5_now_ns(uint64_t *now_ns)
{
    int64_t microseconds;
    if (now_ns == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    microseconds = esp_timer_get_time();
    if (microseconds < 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if ((uint64_t)microseconds > UINT64_MAX / 1000u) {
        return ESP_ERR_OVERFLOW;
    }
    *now_ns = (uint64_t)microseconds * 1000u;
    return ESP_OK;
}

static esp_err_t tab5_sleep_ns(uint64_t sleep_ns)
{
    uint64_t microseconds;
    uint64_t ticks;
    if (sleep_ns == 0) {
        taskYIELD();
        return ESP_OK;
    }
    if (sleep_ns > UINT64_MAX - 999u) {
        return ESP_ERR_OVERFLOW;
    }
    microseconds = (sleep_ns + 999u) / 1000u;
    if (microseconds > (UINT64_MAX - 999999u) / (uint64_t)configTICK_RATE_HZ) {
        return ESP_ERR_OVERFLOW;
    }
    ticks = (microseconds * (uint64_t)configTICK_RATE_HZ + 999999u) / 1000000u;
    if (ticks == 0) {
        ticks = 1;
    }
    if (ticks > UINT32_MAX) {
        return ESP_ERR_OVERFLOW;
    }
    vTaskDelay((TickType_t)ticks);
    return ESP_OK;
}

static esp_err_t tab5_start_or_reset(Tab5App *app)
{
    NinaOsStatus status;
    if (app->game.state == NINAOS_PONG_READY) {
        status = pong_handle_key(&app->game, (uint8_t)' ', true);
    } else if (app->game.state == NINAOS_PONG_OVER) {
        status = pong_handle_key(&app->game, (uint8_t)' ', true);
        if (status == NINAOS_OK) {
            status = pong_handle_key(&app->game, (uint8_t)' ', true);
        }
    } else {
        return ESP_OK;
    }
    return tab5_core_status(status);
}

/* Reference controls: one finger starts/moves, two fingers toggle pause on a
 * rising edge, and three fingers request quit on a rising edge. These gestures
 * are a reference policy, not a physically validated Tab5 input contract. */
static esp_err_t tab5_handle_touch(Tab5App *app)
{
    esp_lcd_touch_point_data_t points[3];
    uint8_t count = 0;
    esp_err_t err;
    NinaOsStatus status;

    err = esp_lcd_touch_read_data(app->touch);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_lcd_touch_get_data(app->touch, points, &count, 3);
    if (err != ESP_OK) {
        return err;
    }
    if (count > 3) {
        return ESP_ERR_INVALID_ARG;
    }
    if (count == 0) {
        app->previous_touch_count = 0;
        return ESP_OK;
    }
    if (count >= 3) {
        if (app->previous_touch_count < 3) {
            status = pong_handle_key(&app->game, (uint8_t)'q', true);
            if (status != NINAOS_OK) {
                return tab5_core_status(status);
            }
        }
        app->previous_touch_count = count;
        return ESP_OK;
    }
    if (count == 2) {
        if (app->previous_touch_count < 2 &&
            (app->game.state == NINAOS_PONG_RUNNING ||
             app->game.state == NINAOS_PONG_PAUSED)) {
            status = pong_handle_key(&app->game, (uint8_t)'p', true);
            if (status != NINAOS_OK) {
                return tab5_core_status(status);
            }
        }
        app->previous_touch_count = count;
        return ESP_OK;
    }

    if (app->previous_touch_count == 0) {
        err = tab5_start_or_reset(app);
        if (err != ESP_OK) {
            return err;
        }
    }
    if (app->game.state == NINAOS_PONG_RUNNING) {
        int32_t logical_x;
        int32_t logical_y;
        if (tab5_touch_logical(app->touch_variant, points[0].x, points[0].y,
                               &logical_x, &logical_y)) {
            (void)logical_x;
            status = pong_move_human_to(&app->game, logical_y);
            if (status != NINAOS_OK) {
                return tab5_core_status(status);
            }
        }
    }
    app->previous_touch_count = count;
    return ESP_OK;
}

static esp_err_t tab5_bounded_input(Tab5App *app, uint64_t frame)
{
    NinaOsStatus status = NINAOS_OK;
    if (frame == 2) {
        status = pong_handle_key(&app->game, (uint8_t)'p', true);
    } else if (frame == 4) {
        status = pong_handle_key(&app->game, (uint8_t)'p', true);
    }
    return tab5_core_status(status);
}

static esp_err_t tab5_render_present(Tab5App *app)
{
    NinaOsPongSurface surface = {
        .data = app->logical_pixels,
        .capacity = (size_t)TAB5_LOGICAL_W * TAB5_LOGICAL_H * 2u,
        .width = TAB5_LOGICAL_W,
        .height = TAB5_LOGICAL_H,
        .stride = TAB5_LOGICAL_W * 2u,
        .bytes_per_pixel = 2,
    };
    NinaOsStatus status = pong_render(&app->game, &surface);
    if (status != NINAOS_OK) {
        return tab5_core_status(status);
    }
    tab5_rotate_rgb565(app->logical_pixels, app->native_pixels);
    return esp_lcd_panel_draw_bitmap(app->panel, 0, 0, (int)TAB5_NATIVE_W,
                                     (int)TAB5_NATIVE_H, app->native_pixels);
}

void app_main(void)
{
    Tab5App app = {0};
    bsp_display_config_t display_config = {0};
    size_t logical_bytes = (size_t)TAB5_LOGICAL_W * TAB5_LOGICAL_H * 2u;
    size_t native_bytes = (size_t)TAB5_NATIVE_W * TAB5_NATIVE_H * 2u;
    uint64_t frames = 0;
    uint64_t start_ns;
    esp_err_t err;
    NinaOsStatus status;

    err = bsp_touch_new(NULL, &app.touch);
    if (err != ESP_OK) {
        printf("Tab5 touch init failed: %s\n", esp_err_to_name(err));
        goto cleanup;
    }
    err = tab5_detect_touch(&app.touch_variant);
    if (err != ESP_OK) {
        printf("Tab5 touch detection failed: %s\n", esp_err_to_name(err));
        goto cleanup;
    }

    display_config.dsi_bus.phy_clk_src = 0; /* BSP default clock selection. */
    display_config.dsi_bus.lane_bit_rate_mbps =
        app.touch_variant == TAB5_TOUCH_ST7121 ? TAB5_ST7121_LANE_MBPS :
                                                 BSP_LCD_MIPI_DSI_LANE_BITRATE_MBPS;
    app.display_attempted = true;
    err = bsp_display_new(&display_config, &app.panel, &app.io);
    if (err != ESP_OK) {
        printf("Tab5 display init failed: %s\n", esp_err_to_name(err));
        goto cleanup;
    }
    err = esp_lcd_panel_disp_on_off(app.panel, true);
    if (err == ESP_OK) {
        err = bsp_display_backlight_on();
    }
    if (err != ESP_OK) {
        printf("Tab5 panel/backlight enable failed: %s\n", esp_err_to_name(err));
        goto cleanup;
    }
    app.backlight_ready = true;

    app.logical_pixels = heap_caps_malloc(logical_bytes, MALLOC_CAP_SPIRAM);
    app.native_pixels = heap_caps_malloc(native_bytes, MALLOC_CAP_SPIRAM);
    if (app.logical_pixels == NULL || app.native_pixels == NULL) {
        err = ESP_ERR_NO_MEM;
        printf("Tab5 framebuffer allocation failed\n");
        goto cleanup;
    }
    status = pong_default_config(&app.game.config, TAB5_LOGICAL_W, TAB5_LOGICAL_H);
    if (status == NINAOS_OK) {
        status = pong_init(&app.game, &app.game.config);
    }
    if (status != NINAOS_OK) {
        printf("Pong initialization failed: %d\n", (int)status);
        goto cleanup;
    }
    if (NINAOS_PONG_BOUNDED_FRAMES > 0) {
        err = tab5_start_or_reset(&app);
        if (err != ESP_OK) {
            goto cleanup;
        }
    }
    err = tab5_now_ns(&start_ns);
    if (err == ESP_OK) {
        status = pong_pacer_init(&app.pacer, start_ns);
        err = tab5_core_status(status);
    }
    if (err != ESP_OK) {
        goto cleanup;
    }

    printf("Tab5 reference: one finger move/start, two fingers pause, three quit\n");
    while (!app.game.quit_requested &&
           (NINAOS_PONG_BOUNDED_FRAMES == 0 ||
            frames < (uint64_t)NINAOS_PONG_BOUNDED_FRAMES)) {
        uint64_t now_ns;
        uint64_t sleep_ns;
        if (NINAOS_PONG_BOUNDED_FRAMES == 0) {
            err = tab5_handle_touch(&app);
        } else {
            err = tab5_bounded_input(&app, frames);
        }
        if (err != ESP_OK) {
            printf("Tab5 input failed: %s\n", esp_err_to_name(err));
            goto cleanup;
        }
        if (app.game.quit_requested) {
            break;
        }
        if (app.game.state == NINAOS_PONG_RUNNING) {
            status = pong_step(&app.game);
            if (status != NINAOS_OK) {
                printf("Pong step failed: %d\n", (int)status);
                goto cleanup;
            }
        }
        err = tab5_render_present(&app);
        if (err != ESP_OK) {
            printf("Tab5 presentation failed: %s\n", esp_err_to_name(err));
            goto cleanup;
        }
        frames++;
        err = tab5_now_ns(&now_ns);
        if (err == ESP_OK) {
            status = pong_pacer_sleep_ns(&app.pacer, now_ns, &sleep_ns);
            err = tab5_core_status(status);
        }
        if (err == ESP_OK) {
            err = tab5_sleep_ns(sleep_ns);
        }
        if (err == ESP_OK) {
            err = tab5_now_ns(&now_ns);
        }
        if (err == ESP_OK) {
            status = pong_pacer_advance(&app.pacer, now_ns);
            err = tab5_core_status(status);
        }
        if (err != ESP_OK) {
            printf("Tab5 pacing failed: %s\n", esp_err_to_name(err));
            goto cleanup;
        }
    }
    printf("Tab5 reference stopped after %llu frame(s)\n",
           (unsigned long long)frames);

cleanup:
    if (app.logical_pixels != NULL) {
        heap_caps_free(app.logical_pixels);
    }
    if (app.native_pixels != NULL) {
        heap_caps_free(app.native_pixels);
    }
    if (app.backlight_ready) {
        (void)bsp_display_backlight_off();
    }
    if (app.display_attempted) {
        bsp_display_delete();
    }
    if (app.touch != NULL) {
        (void)esp_lcd_touch_del(app.touch);
    }
}
