# NiNa_OS Pong target discovery

> **Status:** portable C17 Pong core/tests and source-only ESP-IDF reference
> implemented. No Tab5 target image, freestanding GFX backend, reference build,
> or hardware acceptance is claimed. The Tab5 Gate 0 manifest remains open.
>
> **Goal:** determine what must exist before a Tab5 Pong application can be
> generated for, flashed to, and run on the physical Tab5. The hosted
> `pong_native.nina` route must preserve the seven-operation `NINA_GFX_*`
> semantics; the user-supplied pure-C ESP-IDF/ESP-BSP example is reviewed
> separately as a hardware reference, not as a NiNa_OS target image.

## 1. Executive conclusion

The hosted NINA-78 GFX/Pong stack and the opt-in macOS backend exist, and
their automated host/native checks pass. NiNa_OS is still a target-independent
C17 reference model with a host fake-HAL test suite. It does not currently
provide the software-to-hardware path needed to run Pong on a Tab5.

The first necessary step is therefore a **readiness and compatibility gate**,
not Pong physics code. In particular:

- Gate 0 must identify the physical board, panel, ISA/ABI, memory map,
  cache/DMA behavior, boot route, toolchain, and flash workflow.
- The target must provide display presentation, input, monotonic time, and
  sleep services behind an explicit target GFX contract.
- The current framebuffer model is text-oriented; it does not provide the
  general rectangle/blit/format-conversion operations needed by Pong.
- The reduced NBC2 VM cannot execute the hosted `lib/gfx.nina`,
  `lib/pong.nina`, or `examples/pong_native.nina` sources as-is. A target
  compatibility decision is required before implementation.
- The supplied pure-C ESP-IDF example is a useful reference for panel,
  framebuffer, touch, and game-loop structure, but it depends on ESP-IDF,
  FreeRTOS, the Tab5 BSP, and hosted C library services. It does not establish
  freestanding NiNa_OS compatibility or execute NINA source.
- The official ESP-BSP review found multiple Tab5 panel/touch variants and a
  native BSP geometry of 720×1280. The example's 1280×720 assumption and its
  zeroed display configuration must be resolved before any hardware claim.
- The Stage 7 implementation pass adds an allocation-free C17 Pong core and
  deterministic host tests, plus a separately labeled source-only ESP-IDF
  reference with explicit rotation, input, pacing, and cleanup paths.

A host fake-HAL test, a hosted macOS window, a pure-C reference build, or a
successful hosted Pong run must not be relabeled as Tab5 hardware evidence.

## 2. Current assets and their limits

| Asset | What exists | What is missing for Tab5 Pong |
|---|---|---|
| `src/gfx.h`, `src/gfx.c` | Seven public hosted GFX operations, checked sessions, headless backend, guarded macOS dispatch | No freestanding Tab5 implementation or target ownership model |
| `lib/gfx.nina`, `lib/pong.nina` | Portable surfaces, geometry, font, queue, pacing, scalar Pong model and renderer | Uses hosted classes, arrays, `Bytes`, contracts, `require`, and adapter builtins not present in NBC2 |
| `examples/pong_native.nina` | Hosted interactive and `--bounded N` entrypoint | No target-compatible loader/compiler path or target entrypoint yet |
| `NiNa_OS/include/ninaos/pong.h`, `NiNa_OS/src/pong.c` | Allocation-free C17 model, renderer, input, scoring, and pacing core | No ESP-IDF build or freestanding target adapter yet |
| `NiNa_OS/tests/test_pong.c` | Deterministic host tests for model, rendering, input, and pacing | Host evidence only; not physical input/display evidence |
| `NiNa_OS/target/tab5/espidf_reference/` | Source-only pure-C ESP-IDF reference with rotation and cleanup | Exact dependencies, target build, cache/DMA, and hardware acceptance remain open |
| `src/gfx_macos.m` | AppKit/Core Graphics window, events, presentation, clock, and sleep | Hosted macOS only; cannot be linked into a freestanding target |
| `NiNa_OS/src/framebuffer.c` | Checked geometry, clear, bounded text drawing, cache-sync model | No general pixel/rectangle/blit API, RGBA-to-RGB565 conversion, destination scaling, or panel-present operation |
| `NiNa_OS/include/ninaos/platform.h` | LED, UART read/write, reset, and cache-sync callbacks | No display-present, input-event, monotonic-time, or sleep callback |
| `NiNa_OS/docs/TARGET_BYTECODE.md` | Reduced NBC2 validator/VM and instruction manifest | No calls, arrays, classes, contracts, hosted files, or native backend support |
| `NiNa_OS/board/tab5/manifest.md` | Vendor research and explicit Gate 0 questions | Physical revision, full ABI, memory map, panel revision, cache/DMA facts, boot route, and reproducible toolchain remain unconfirmed |

## 2.1 External reference review

The following sources were inspected for inspiration. They are references, not
proof of the physical board or permission to copy unreviewed driver blobs.

| Source | Review result | How it may be used |
|---|---|---|
| [Hackster: Pong Wars for Tab5](https://www.hackster.io/anoken2017/pong-wars-for-tab5-80416f) | The page returned HTTP 403 during this review, including the AMP variant | The article text was **not** reviewed. No article claim is used as a contract or hardware fact |
| [Pong Wars for Tab5](https://github.com/anoken/pong-wars-for-Tab5/) | Reviewed shallow clone at `5c40cd936fb98ed9177151bdcd3ebd927c922f75`; MIT license | Build/display inspiration only; gameplay and implementation require independent review |
| [M5GFX](https://github.com/m5stack/m5gfx) | Reviewed shallow clone at `504242a08f9f0518455596316cd83e92c66aeb10`; repository MIT license, with LovyanGFX/FreeBSD notices in ESP32-P4 source files | Hardware/API inspiration; preserve notices and review licenses before reusing code |
| [ESP-BSP Tab5](https://github.com/espressif/esp-bsp/tree/850ee485e9b03c32bc2a2bbc433dbfe98c132a6d/bsp/m5stack_tab5) and the [component registry](https://components.espressif.com/components/espressif/m5stack_tab5) | Reviewed ESP-BSP commit `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d`; registry page reported component `1.3.4` | Authoritative API/configuration reference for the pure-C route; pin the exact ESP-IDF and BSP versions actually used |

### Pong Wars observations

- `platformio.ini` references Arduino, `esp32-p4-evboard`, ESP32-P4, QIO,
  240 MHz CPU, 80 MHz flash, M5Unified/M5GFX `develop`, and LGFX_PPA. These are
  reference build inputs, not a replacement for Gate 0's exact ABI/toolchain
  record.
- `src/main.cpp` uses a 360×640 logical canvas, 16-pixel squares, multiple
  balls/obstacles, dynamic vectors, floating-point physics, randomness, and
  PPA `pushSRM(..., 2, 2)` presentation. It also calls `M5.delay(1)` and
  `M5.update()`. Those gameplay and allocation choices are not Pong contracts
  for NiNa_OS.
- The README describes touch operation, but the inspected `main.cpp` contains
  no `getTouch`/`getTouchRaw` call. The touch claim is therefore **not**
  treated as proof of an implemented input path.

### M5GFX observations

- Tab5 and Tab5X board specifications list 720×1280 displays with touch,
  32 MB OPI PSRAM, GPIO22 backlight PWM, GPIO23 touch interrupt, and I²C
  SDA31/SCL32.
- The ST7123 touch implementation uses default I²C address `0x55`, raw
  coordinates in the 0..2047 range, and up to ten points. A target touch
  contract must define raw-to-display coordinate conversion and press/release
  semantics rather than copying raw coordinates directly into Pong.
- The ESP32-P4 DSI implementation defaults to two lanes and a 60 MHz DPI
  configuration, uses RGB565, sets `num_fbs = 1` for direct framebuffer
  drawing, and enables DMA2D. This is a useful reference for presentation and
  cache/DMA contracts; it does not prove that the physical panel uses those
  exact settings or that double buffering is required.
- ST7123, ST7121, and ILI9881C panel implementations have different
  initialization sequences; some contain `TODO:Check Params`, and ILI9881C
  has lane-dependent sequences. Register blobs must be reviewed and validated
  for the exact panel rather than copied wholesale.

These observations add the following contract obligations: explicit touch
coordinate policy if touch is selected, explicit direct-versus-double-buffer
presentation policy, cache/DMA validation, and license/attribution review for
any reused source or register material.

### Pure-C ESP-IDF example review

The user-supplied `main.c` is pure C and does not use Arduino, PlatformIO, or
LVGL APIs. It is nevertheless an **ESP-IDF/FreeRTOS/BSP reference application**,
not a freestanding NiNa_OS program. The following findings come from the
supplied text and the official ESP-BSP sources listed above; no compilation or
flashing of that text was performed. The snippet's provenance and license must
be recorded before any derivative is reused.

| Area | Verified review finding | Required correction or gate |
|---|---|---|
| Headers and LVGL | The reviewed umbrella `bsp/m5stack_tab5.h` includes `bsp/display.h` but not `bsp/touch.h`; the snippet uses `bsp_touch_config_t` and `bsp_touch_new` without that header. With the default BSP configuration, the umbrella header can also pull LVGL headers. | Include the low-level display/touch headers explicitly and select/document a no-LVGL BSP configuration if LVGL is not wanted. Verify the actual dependency graph rather than assuming “pure C” means dependency-free. |
| Display configuration | The snippet zero-initializes `bsp_display_config_t`. The reviewed implementation forwards `dsi_bus.lane_bit_rate_mbps` to the DSI bus, while its own initialization uses 1000 Mbps (and 965 Mbps for the ST7121 path). Zero is not a reviewed, validated configuration. | Pin the exact BSP/ESP-IDF version and initialize the clock/lane-bitrate fields explicitly for the detected panel. Do not copy a register or timing blob without revision validation. |
| Panel power | The BSP header says `bsp_display_new` performs reset/initialization only and requires `esp_lcd_panel_disp_on_off()`; the snippet turns on only the backlight. | Check `bsp_display_new`, explicitly enable the panel, and check `bsp_display_backlight_on` before claiming a visible image. |
| Geometry and orientation | The reviewed BSP defines `BSP_LCD_H_RES=720`, `BSP_LCD_V_RES=1280`, RGB565/16 bpp, while the product description and snippet use 1280×720 landscape. The snippet allocates and uploads using its own constants. | Define logical landscape versus native panel coordinates, rotation/swap/mirror policy, stride, and touch mapping together. Changing only `SCREEN_W`/`SCREEN_H` is not sufficient. |
| Touch controller and API | The reviewed BSP probes and supports ILI9881C+GT911, ST7123, and ST7121 variants; GT911 is not universal. `esp_lcd_touch_read_data` returns `esp_err_t`, which the snippet ignores. `esp_lcd_touch_get_coordinates` really does return `bool` (so the snippet's assignment is not an error-return inversion), but it is deprecated in favor of `esp_lcd_touch_get_data`. | Detect/record the actual controller, check the read status, use the current bounded point API where available, validate point counts, and define raw-to-display conversion and press/release semantics. |
| Errors and lifetime | `ESP_ERROR_CHECK` aborts on initialization failure; backlight, touch-read, and bitmap-draw results are ignored. The infinite loop has no ordered cleanup path. | Propagate failures explicitly, release partial resources on failure, and define quit/reset/cleanup behavior. Do not treat an abort as a recovered error. |
| Memory and presentation | For the snippet's 1280×720 RGB565 framebuffer, the allocation is 1,843,200 bytes (about 1.76 MiB); a double buffer would be 3,686,400 bytes. The snippet clears and uploads the full frame every iteration. `MALLOC_CAP_SPIRAM` alone does not document the required alignment, cache, or DMA policy. | Measure the actual geometry and buffer count, verify cache/DMA/alignment requirements, and choose direct versus double-buffer presentation with acceptance tests. |
| Game loop | The snippet has no score state, start/pause/quit controls, or bounded automation mode. Paddle collision reversal is not guarded by ball direction, scoring boundaries are asymmetric, and `vTaskDelay(16)` is not a monotonic fixed-step 60 Hz contract. | Reuse only the reviewed algorithms; add deterministic model tests for direction, tunneling, clipping, scoring/reset, input, pacing, and finite test mode. |

This review supports a corrected pure-C hardware-reference milestone only. It
does not select the NiNa_OS target language route or prove that the supplied
example compiles, runs, or produces a visible Pong on a physical Tab5.

### Stage 7 implementation status

The implementation pass adds `include/ninaos/pong.h`, `src/pong.c`, and
`tests/test_pong.c`, with host tests covering deterministic model behavior,
rendering formats/bounds, input/state transitions, scoring/reset, pacing, and
overflow. `make -C ./NiNa_OS test` passes. The source-only reference under
`target/tab5/espidf_reference/` implements the reviewed correction categories,
but it has not been compiled or run because the ESP-IDF/RISC-V toolchain is
unavailable. See `docs/TARGET_PONG_MANIFEST.md` for the precise evidence split.

## 3. Required software-to-hardware chain

```text
Pong model and application
    |
    v
Target compatibility decision
    |  (extended NINA VM, or an explicitly named target C port)
    v
Target GFX adapter implementing the seven operation semantics
    |
    +--> checked framebuffer drawing and format conversion
    +--> DSI/panel presentation and PSRAM/cache synchronization
    +--> input events and monotonic timer/sleep
    |
    v
Startup, linker layout, boot/flash workflow
    |
    v
Physical Tab5 observation and acceptance record
```

Each arrow needs an implementation and an acceptance result. A source file
alone does not prove any arrow.

## 4. Readiness matrix

| Gate | Current state | Required exit evidence before Pong implementation |
|---|---|---|
| Gate 0 — board and toolchain | Open vendor-research manifest | Exact Tab5/Tab5X revision, chip/panel revision, ISA/ABI and compiler flags, memory map, cache/DMA facts, boot route, cross-toolchain, and reproducible flash workflow |
| Stages 0–3 — minimal target | Host models only | Freestanding startup/linker/image, real UART/LED or backlight observation, vectors/interrupts, timer/UART input model validated on target, and target loader/execution path |
| Stage 4 — display | Proposed DSI plan; checked host framebuffer model; M5GFX provides a direct RGB565/DMA2D reference | Exact panel initialization, visible test pattern/text, measured PSRAM layout, direct-versus-double-buffer policy, cache/DMA validation, and failure behavior |
| Target GFX contract | Hosted seven-call ABI only; M5GFX demonstrates direct RGB565/DMA2D presentation | Reviewed target mapping for open/close/present/poll/time/sleep/error, direct-versus-double-buffer policy, cache/DMA synchronization, and explicit unsupported results |
| Framebuffer and drawing | Text/geometry model | Checked pixel, rectangle, blit, clipping, format conversion, destination geometry, and reusable target buffer operations |
| Input | UART model only; no validated Pong input route; M5GFX documents ST7123 touch at `0x55` with raw 0..2047 coordinates | Documented UART keyboard, touch, or other exact input route; raw-to-display coordinate conversion, press/release, quit/close, overflow, and target observations |
| Time and pacing | Host monotonic/sleep model | Target monotonic clock, timer/alarm, sleep/yield behavior, fixed-step pacing, and no versusync assumption |
| Target language/VM profile | Reduced NBC2 only | Versioned feature manifest and compiler/loader path for the chosen Pong route, with malformed-image and unsupported-feature tests |
| Pure-C ESP-IDF reference | Portable core/tests and source-only reference implemented; no target build or run | Exact dependency versions, target compilation, corrected headers/display/touch/error handling, explicit orientation and presentation policy, measured memory, and separate hardware evidence |
| Memory and privilege layout | Host models and proposed Stage 5 policy | Measured kernel/VM/framebuffer/stack regions, cache aliases, PMP/privilege rules where required, and no host pointers in target data |
| Boot/update/recovery | Proposed Stage 6 model | Required bootloader/flash route, valid image selection, recovery behavior, and A/B evidence if Stage 6 is in scope |

## 5. Target mapping for the seven GFX operations

The hosted public ABI should remain seven operations. A target backend may
return `UNSUPPORTED` for a capability it cannot provide, but it must not silently
substitute a different mode.

| Operation | Required Tab5 mapping |
|---|---|
| `NINA_GFX_OPEN` | Validate logical/output geometry and format; initialize the target session, framebuffer ownership, panel, input, and timer resources; return actual output dimensions |
| `NINA_GFX_CLOSE` | Release or safely retain target resources according to a documented lifetime rule; invalidate the handle and preserve recovery diagnostics |
| `NINA_GFX_PRESENT` | Validate source pitch/format/destination; convert or copy pixels synchronously; perform required cache/DMA synchronization and panel presentation without retaining host pointers |
| `NINA_GFX_POLL` | Return at most one bounded input/quit/close event without blocking; define resize/pointer/touch behavior explicitly rather than fabricating events |
| `NINA_GFX_NOW_NS` | Return a target monotonic nanosecond timestamp with checked overflow and session monotonicity |
| `NINA_GFX_SLEEP_NS` | Sleep/yield using the target timer while preserving required input/event progress; checked deadline arithmetic and no busy-wait |
| `NINA_GFX_ERROR` | Return a bounded target diagnostic through the selected UART/console/error path without unsynchronized global corruption |

## 6. NINA source compatibility decision

The hosted Pong sources cannot be assumed to run on NBC2. The current target
manifest explicitly excludes calls, arrays, classes, contracts, hosted files,
and native backends.

| Route | Benefit | Cost / required proof |
|---|---|---|
| Extend the target VM/compiler feature manifest for the required NINA subset | Preserves reuse of `lib/gfx.nina`, `lib/pong.nina`, and a target `pong_native.nina` | Largest VM/compiler work: calls, values/Bytes, classes or an equivalent lowering, contracts policy, builtins, loader, and target tests |
| Produce an explicitly named target C Pong port | Smaller first hardware milestone; can reuse the reviewed algorithms and target GFX semantics | Does **not** prove that `pong_native.nina` executes; documentation must name the C entrypoint and avoid a false NINA-source claim |
| Produce a pure-C ESP-IDF/BSP Tab5 reference | Useful first hardware-reference milestone for DSI, touch, framebuffer, and gameplay validation | Uses ESP-IDF, FreeRTOS, BSP, and hosted C services; it is not a freestanding NiNa_OS image and does not prove NINA-source execution |
| Generate a reduced NBC2 program | Useful only if the required operations can be lowered to the existing instruction set | Current NBC2 lacks the calls and graphics/input services needed by the hosted application; a feature extension is still required |

The route must be selected and recorded before writing the Pong stage. If the
requirement is literally to run the same `pong_native.nina`, route one (or a
fully specified equivalent lowering) is mandatory. A C port, including the
pure-C ESP-IDF reference, must not be presented as that result. The two C
routes must also be named separately: an ESP-IDF reference application and a
freestanding NiNa_OS target port are not interchangeable deliverables.

## 7. Hardware decisions that cannot be inferred

- **Panel:** exact controller/revision, orientation, geometry, pixel format,
  DSI timings, initialization sequence, and PSRAM/cache requirements. The
  reviewed ESP-BSP supports ILI9881C+GT911, ST7123, and ST7121 variants and
  defines native 720×1280 constants; the product page's 1280×720 description
  and the supplied landscape snippet require an explicit orientation decision.
  M5GFX's ST7123/ST7121/ILI9881C variants and TODO-marked blobs are references
  only; select and validate the sequence for the physical panel.
- **Framebuffer:** actual RGB565/RGBA layout, stride, alignment, direct versus
  double-buffer presentation, and the approximately 1.76 MiB single-frame /
  3.52 MiB double-frame RGB565 calculation for a 720×1280 panel, subject to
  confirmed geometry. M5GFX's `num_fbs = 1` direct path is a reference, not a
  requirement to omit double buffering.
- **Input:** UART keyboard versus touch/other route, press/release semantics,
  quit/close delivery, and overflow behavior. The BSP can select GT911 or
  ST712x touch by probing; record which controller is present and check
  `esp_lcd_touch_read_data` before reading points. If ST7123 touch is selected,
  define its `0x55` I²C address, raw 0..2047 coordinates, orientation
  conversion, and press/release mapping. GPIO23 touch interrupt research and
  the Pong Wars README are not a touch driver.
- **Time:** target monotonic counter, alarm/sleep implementation, frame pacing,
  and event progress during sleep. Vsync is not a contract dependency.
- **Boot and memory:** reset/vector entry, linker regions, PSRAM placement,
  cache aliases, bootloader responsibility, flash alignment, and recovery.

## 8. Recommended implementation order

1. Review and complete this discovery; record whether the immediate milestone
   is a corrected pure-C ESP-IDF/BSP reference, a freestanding target C port,
   an extended NINA route, or an explicitly separated combination.
2. Pin the exact ESP-IDF/BSP versions and complete Gate 0, including physical
   panel/controller revision, orientation, ABI, memory map, cache/DMA facts,
   boot route, and reproducible toolchain/flash workflow.
3. Complete the minimum Stage 0–3 target bring-up/loader path when a NiNa_OS
   target image is required; do not substitute ESP-IDF's runtime for it.
4. Complete Stage 4 display support and define the target GFX/HAL contract,
   including the BSP-required panel-on step, direct/double-buffer presentation,
   cache/DMA validation, and license review for reused reference code.
5. Implement the selected framebuffer/drawing, input, timer, and presentation
   services with host fake-HAL tests and a corrected pure-C reference where
   that route is selected.
6. Implement the selected Pong entrypoint and bounded tests; keep the ESP-IDF
   reference result separate from any `pong_native.nina` or freestanding claim.
7. Produce a reproducible image, map/size report, and flash/recovery procedure;
   observe the result on the exact hardware.
8. Preserve Stage 5 privilege boundaries and Stage 6 boot/A-B requirements
   where those stages are required for deployment.

## 9. Acceptance criteria for the future Pong step

A future Pong gate must provide separate evidence for:

- a reproducible build for the selected route and measured flash/RAM/PSRAM
  layout; if the pure-C ESP-IDF reference is selected, its exact dependency
  versions and corrected initialization must be recorded separately;
- visible ball, paddles, and scores on the exact panel (or an explicit statement
  that the reference has no score renderer);
- start, movement, pause/resume, scoring/reset, quit, and normal cleanup;
- real input press/release and target timer/pacing behavior, including
  raw-to-display touch coordinate conversion if touch is selected;
- cache/DMA synchronization and repeated redraw stability, including the
  selected direct or double-buffer presentation policy;
- license/attribution review for any reused Pong Wars, M5GFX, ESP-BSP source,
  or register material;
- malformed/unsupported feature and failure-path behavior, including ignored
  touch/read/backlight/draw errors in the supplied reference being corrected;
- host fake-HAL tests plus separate physical hardware observations. A pure-C
  ESP-IDF build is not a substitute for either the NiNa_OS target gate or the
  physical observation.

If the selected route cannot run the NINA source or complete a hardware gate,
the result must be recorded as an explicit unsupported/blocked outcome rather
than a successful `pong_native` claim.

## 10. Non-claims

This discovery does not claim that either the supplied snippet or the new
source-only reference compiles or runs on a Tab5, a target image, a working
freestanding DSI/GFX driver, a working Tab5 input driver, target bytecode
compatibility for hosted NINA sources, a hardware Pong, versusync, PMP
isolation, A/B recovery, or measured target memory consumption. Those require
the respective gates above.
