# Tab5 pure-C ESP-IDF Pong reference — SOURCE ONLY

This directory is a separately labeled reference application derived from the
review of the user-supplied pure-C ESP-IDF example. It is **not built, flashed,
or hardware-accepted** by the host test run. It is not a freestanding NiNa_OS
image, does not execute `pong_native.nina`, and does not close Tab5 Gate 0.

## What is implemented

- The reusable C17 model/renderer is in `NiNa_OS/src/pong.c`; this app links that
  core and `src/common.c` without hosted NINA-78 code.
- Explicit low-level BSP display/touch headers are used instead of relying on
  the umbrella header for touch declarations. The umbrella header is used only
  for board/I²C declarations with LVGL declarations disabled in the app; the
  BSP component itself must still be configured no-LVGL before a hardware build.
- The DSI configuration has an explicit lane bitrate. ST7121 selects the
  reviewed 965 Mbps reference value; other reviewed variants use the BSP default.
- Touch is detected through the reviewed ST712x firmware/GT911 probe path. The
  current bounded `esp_lcd_touch_get_data` API is used and read errors are checked.
- The panel is enabled with `esp_lcd_panel_disp_on_off(..., true)` and backlight
  errors are checked. Initialization, presentation, input, and pacing failures
  leave the loop through ordered cleanup.
- Gameplay is logical 1280×720 RGB565. Presentation rotates it by 90 degrees into
  the reviewed BSP native 720×1280 layout. The mapping is:
  `native_x = 719 - logical_y`, `native_y = logical_x`.
- One logical and one native framebuffer are allocated once. Each is 1,843,200
  bytes for this geometry (about 1.76 MiB); the pair is about 3.52 MiB. This is
  a source-level calculation, not a measured PSRAM report. No double buffer is
  claimed.
- Monotonic ESP timer deadlines and the C17 pacing helpers replace the supplied
  `vTaskDelay(16)` timing assumption. Actual tick conversion remains subject to
  the target FreeRTOS configuration.
- Reference controls are one finger for start/move, two fingers for pause/resume
  on a rising edge, and three fingers for quit on a rising edge. These gestures
  require physical validation. Defining `NINAOS_PONG_BOUNDED_FRAMES` to a
  positive value selects deterministic pause/resume input instead of reading
  physical touch.

## Build inputs still gated

`main/idf_component.yml` now pins BSP `1.3.4` and selects ESP-IDF `5.4.2` from
the official M5Stack factory-firmware page. That selection satisfies the BSP's
declared `>=5.4` minimum; the separate README's `v5.5.7` route is not selected
for this reference. Toolchain installation, compiler/ABI flags, physical
panel/controller revision, and flash workflow still require Gate 0 validation.

The BSP's default configuration can include LVGL. The application does not call
LVGL, but a hardware build must select and verify the BSP no-LVGL variant or the
equivalent `BSP_CONFIG_NO_GRAPHIC_LIB=1` configuration for the BSP component.
Do not silently fall back to an unverified component package.

The following remain target acceptance items, not completed implementation
claims:

- exact panel initialization and rotation for the physical revision;
- GT911 native-coordinate assumption and ST712x raw 0..2047 conversion;
- framebuffer alignment, PSRAM placement, cache/DMA synchronization, and the
  direct single-presentation policy;
- real touch gestures, visible output, bounded run, cleanup, and flash/recovery;
- measured flash/RAM/PSRAM use and a reproducible map/size report.

After those inputs are approved, the intended build root is this directory with
ESP-IDF's normal `idf.py` workflow. No `idf.py` command was run in this session;
`idf.py` and the RISC-V ESP toolchain are unavailable in the host environment.

## Host verification

From the repository root:

```sh
make -C ./NiNa_OS test
```

This runs the existing NiNa_OS tests and the new deterministic Pong tests. It
validates the portable core only; it is not a Tab5 build or hardware result.
