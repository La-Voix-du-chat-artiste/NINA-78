# NiNa_OS Pong target contracts

> **Status:** Stage 7 contract catalog with implemented C17 core mappings and
> host evidence. This is not a target-build or hardware acceptance claim. Gate
> 0, target GFX/VM prerequisites, and any pure-C ESP-IDF reference build remain
> open.
>
> **Sources:** [`PONG_DISCOVERY.md`](PONG_DISCOVERY.md),
> [`plans/NINAOS_STAGE7_CODING_PLAN.md`](../../plans/NINAOS_STAGE7_CODING_PLAN.md),
> and the external references reviewed there.
>
> **Contract layers:** target C/body contracts cover resources, pixels,
> geometry, events, timing, build artifacts, and evidence. NINA clauses may be
> used only if the selected target route actually supports them. NBC2's reduced
> manifest must not be assumed to support hosted classes, arrays, contracts,
> or native backends.

## 1. External references and review limits

| Reference | Review status | Contract consequence |
|---|---|---|
| [Hackster Pong Wars article](https://www.hackster.io/anoken2017/pong-wars-for-tab5-80416f) | HTTP 403 during review; article text not inspected | It is not evidence for any requirement or hardware claim |
| [Pong Wars for Tab5](https://github.com/anoken/pong-wars-for-Tab5/) | Reviewed at `5c40cd936fb98ed9177151bdcd3ebd927c922f75`; MIT license | Use as build/display inspiration; do not import its gameplay, dynamic allocation, floating-point physics, or unreviewed implementation as a contract |
| [M5GFX](https://github.com/m5stack/m5gfx) | Reviewed at `504242a08f9f0518455596316cd83e92c66aeb10`; repository MIT license with LovyanGFX/FreeBSD notices in ESP32-P4 files | Use hardware/API inspiration; preserve applicable notices and review licenses before reusing code or register material |
| [ESP-BSP Tab5](https://github.com/espressif/esp-bsp/tree/850ee485e9b03c32bc2a2bbc433dbfe98c132a6d/bsp/m5stack_tab5) / [component registry](https://components.espressif.com/components/espressif/m5stack_tab5) | Reviewed at ESP-BSP commit `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d`; registry reported `1.3.4` | Use for exact API/configuration review; pin versions and preserve applicable licenses/notices |

The Pong Wars README mentions touch, but its inspected `main.cpp` has no touch
API call. That discrepancy must be resolved by an actual target input driver
and observation, not by repeating the README claim.

## 2. Readiness and compatibility contracts

| Boundary | Precondition | Required postcondition / failure rule |
|---|---|---|
| Gate 0 | Exact physical board and panel are identified | ISA/ABI, compiler flags, memory map, cache/DMA facts, boot route, toolchain, and flash workflow are recorded. Otherwise the target stage is `BLOCKED` |
| Target route | A Pong implementation route is selected | The manifest names an extended NINA route, a freestanding target C port, or a separately labeled pure-C ESP-IDF/BSP reference. None of the C routes may be described as execution of `pong_native.nina` without the required NINA loader/VM evidence |
| Reference reuse | Any Pong Wars/M5GFX/ESP-BSP source, the user-supplied snippet, a register blob, or a substantial derivative is reused | Provenance and license/attribution notices are reviewed and preserved; unreviewed `TODO` initialization material is not copied as validated driver code |
| Target feature manifest | The selected route needs NINA or target services | Calls, values/Bytes, classes or equivalent lowering, contracts policy, builtins, loader, and graphics/input features are versioned and tested, or explicitly unsupported |

### Pure-C ESP-IDF reference contracts

These clauses apply only if the pure-C ESP-IDF/BSP reference route is selected.
They do not turn ESP-IDF, FreeRTOS, BSP, or libc into freestanding NiNa_OS
dependencies and do not imply execution of `pong_native.nina`.

| Boundary | Precondition | Required postcondition / failure rule |
|---|---|---|
| Reference build | An exact ESP-IDF, ESP-BSP, and target revision is selected | The dependency versions, target, compiler flags, and no-LVGL configuration are recorded. The build includes the required low-level display/touch headers; no PlatformIO/Arduino assumption is hidden |
| Display initialization | A non-null, explicitly initialized display configuration is supplied | DSI clock/lane bitrate are valid for the detected panel; `bsp_display_new`, panel-on, and backlight results are checked. Zeroed configuration is not accepted as a validated default. Failure returns an explicit error and releases partial resources |
| Geometry and framebuffer | Logical and native panel geometry are known | Width, height, orientation, RGB565 byte order, stride, capacity, alignment, and clipping are consistent and checked with overflow-safe arithmetic. The 1280×720 single-frame size is 1,843,200 bytes only when that geometry is actually selected |
| Presentation | A framebuffer and panel session exist | Panel-on/backlight state is explicit; `esp_lcd_panel_draw_bitmap` results are checked; direct versus double buffering and cache/DMA synchronization are documented and tested. No stale or failed frame is silently presented as success |
| Touch input | The exact touch controller and orientation are known | `esp_lcd_touch_read_data` status is checked before points are consumed. The current `esp_lcd_touch_get_data` API is preferred where available; the older `esp_lcd_touch_get_coordinates` boolean means “touched,” not an ESP error code. Point counts are bounded and raw coordinates are converted with an explicit press/release policy |
| Game model | A deterministic scalar model is used | Collision reversal depends on the incoming direction, high-speed tunneling is addressed or bounded, clipping is safe, scoring/reset boundaries are symmetric, and score/start/pause/quit behavior is explicit if claimed |
| Loop and resources | The application has a defined lifetime | Frame pacing uses monotonic time and checked fixed-step arithmetic rather than assuming `vTaskDelay(16)` is exactly 60 Hz. No per-frame allocation or unbounded loop without quit/reset/cleanup is allowed; failure paths release owned resources |

## 3. Target GFX C/body contracts

The hosted seven-operation semantics remain the reference. A target
implementation may return `UNSUPPORTED` for an unavailable capability, but it
must not silently change format, buffering, input, or timing behavior.

| Operation or boundary | Required contract |
|---|---|
| `NINA_GFX_OPEN` | Validate configuration and thread/target affinity; initialize owned session, framebuffer, panel, input, and timer resources; return positive logical and actual output geometry. On failure return no handle and release partial resources |
| `NINA_GFX_CLOSE` | Release or safely retain resources according to a documented lifetime rule; invalidate the handle; reject double close and use-after-close |
| `NINA_GFX_PRESENT` | Validate source pointer, pitch, format, dimensions, and destination with checked arithmetic; copy/convert synchronously; perform required cache/DMA synchronization and panel presentation; never retain a host/NINA pointer after return |
| Presentation policy | Explicitly select and document direct single-framebuffer presentation or double buffering. M5GFX's `num_fbs = 1`/DMA2D path is a reference, not proof of the target policy. Tearing and cache behavior require target observation |
| Framebuffer | Use reusable checked storage with measured stride, capacity, alignment, clipping, and format conversion. No per-frame framebuffer allocation or unbounded growth is allowed |
| `NINA_GFX_POLL` | Return at most one bounded event without blocking. Preserve quit/close on overflow; report overflow explicitly. Do not fabricate resize, pointer, touch, or keyboard events |
| Touch input | If touch is selected, use the exact controller and orientation. The ESP-BSP can probe ILI9881C+GT911, ST7123, or ST7121 variants; ST7123 references use I²C `0x55`, raw 0..2047 coordinates, and multiple points. Check read errors, convert raw coordinates to display coordinates, and define press/release mapping before using them for Pong |
| `NINA_GFX_NOW_NS` | Return a target monotonic timestamp with checked `uint64_t` arithmetic and session monotonicity; never use wall-clock time |
| `NINA_GFX_SLEEP_NS` | Check duration/deadline arithmetic, sleep/yield without busy-waiting, preserve required input/event progress, and verify elapsed time. Zero duration succeeds immediately |
| `NINA_GFX_ERROR` | Return a bounded diagnostic through the selected target error/console path without unsynchronized global corruption |

## 4. Pong application contracts

| Boundary | Required contract |
|---|---|
| Model | Use deterministic integer/scalar physics where the selected route permits. Pong Wars' floating-point, random, multi-ball, and dynamic-vector design is not a requirement |
| Resources | Reuse the target framebuffer and fixed-capacity event storage. Do not allocate per frame or retain borrowed pixel/text pointers |
| Input | Map the documented target controls to start, movement, pause/resume, and quit with distinct press/release behavior. Unknown input must not mutate game state |
| Presentation | Draw ball, paddles, and scores through checked target drawing operations and present through the selected GFX policy. Aspect-ratio policy remains in the application/core |
| Pacing | Use target monotonic time and fixed-step pacing. Do not assume versusync or busy-wait |
| Entrypoint | A claim that `pong_native.nina` runs requires the selected NINA-compatible route and target loader evidence. Otherwise use an explicitly named target C entrypoint and record the limitation |
| Bounded automation | Provide a finite test mode with bounded frames/events and deterministic injected input where supported; it is not physical-input evidence |
| Cleanup/failure | Honor quit/close and perform ordered cleanup or a documented safe reset. Display, input, timer, loader, and flash failures must be explicit |

## 5. Verification and evidence contracts

- Host fake-HAL tests cover model, drawing, events, overflow, arithmetic,
  presentation policy, and cleanup; they are not hardware evidence.
- Target build checks require a reproducible image, map/size report, exact
  board/ABI, and loader validation. A pure-C ESP-IDF reference additionally
  requires its exact BSP/ESP-IDF dependency record and corrected initialization;
  it is not loader or freestanding-target evidence.
- Physical acceptance requires visible Pong, real input, timing, cache/DMA,
  resize or fixed-geometry behavior, close/reset, and recovery observations.
- A skipped test, a host-only run, or an inaccessible article is not a pass.
- Automated and manual/physical evidence must be recorded separately.

## 6. Consolidated DbC predicates

```text
require gate0_complete && target_gfx_contract_defined &&
        target_pong_route_selected &&
        reference_license_reviewed_for_any_reuse;
ensure pong_target_valid:
  (target_build_reproducible && target_gfx_present_valid &&
   target_input_timer_observed && pong_visible_and_controls_observed &&
   touch_coordinate_policy_valid_if_touch_selected &&
   presentation_policy_valid && cleanup_ordered) || unsupported_explicit;
invariant pong_target_boundary:
  (seven_gfx_semantics_preserved || explicit_unsupported) &&
  no_host_pointers_or_hosted_dependencies &&
  no_unreviewed_register_blob_reuse && measured_memory &&
  evidence_distinguished.
```

For a separately selected pure-C ESP-IDF reference, the additional predicates
are:

```text
require pure_c_reference_route_selected && exact_espidf_bsp_versions_pinned &&
        panel_controller_and_orientation_identified;
ensure pure_c_reference_valid:
  (reference_build_reproducible && display_initialized_and_presented &&
   touch_read_errors_checked && framebuffer_bounds_checked &&
   pong_model_tests_pass && cleanup_ordered) || unsupported_explicit;
invariant pure_c_reference_boundary:
  espidf_freertos_bsp_dependencies_explicit &&
  no_nina_source_execution_claim && no_freestanding_target_claim.
```

The predicates are review notation, not a claim that the current NBC2 VM can
execute NINA contract clauses. C/body checks and physical acceptance remain
authoritative.

## 7. Implemented C17 core contract mapping

The following contracts now have host-testable C/body counterparts in
`src/pong.c`; they are not NINA assertions or hardware proofs.

| API / boundary | Implemented contract and evidence |
|---|---|
| `pong_default_config`, `pong_init` | Reject null, undersized, excessive, inconsistent, or unsafe geometry/speed configurations; initialize a centered ready game with bounded scores and valid paddles |
| `pong_handle_key`, `pong_move_human_to` | Unknown keys and invalid state transitions leave the game unchanged; movement is clamped and touch-target requests are rejected outside the running state |
| `pong_step` | Requires a valid running game; uses checked integer arithmetic, directional/swept paddle collisions, symmetric leading-edge scoring, deterministic reset, and transactional state commit on failure |
| `pong_render` | Validates game and surface geometry, stride, capacity, and 2/4-byte formats before clearing; clips drawing and provides checked RGB565/RGBA output |
| `pong_pacer_*` | Uses caller-supplied monotonic nanoseconds, checked deadline arithmetic, zero duration at/past deadline, and overflow rejection |
| Host evidence | `tests/test_pong.c` covers valid and hostile inputs, collisions, scoring/reset, rendering bounds/formats, pacing, and overflow; strict diagnostics and ASan/UBSan runs pass |

The ESP-IDF reference still has no target build or physical acceptance. Its
BSP-specific contracts remain proposals until Gate 0 and hardware evidence are
available.
