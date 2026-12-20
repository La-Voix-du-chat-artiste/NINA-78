# NINA/OS Stage 7 coding plan — target Pong and hardware acceptance

- **Status:** host-testable C17 Pong core and source-only pure-C ESP-IDF
  reference implemented; ESP-IDF build, freestanding target work, and physical
  acceptance remain blocked by the open prerequisites below.
- **Source:** [`NiNa_OS/docs/PONG_DISCOVERY.md`](../NiNa_OS/docs/PONG_DISCOVERY.md).
- **Contracts:** [`NiNa_OS/docs/PONG_CONTRACTS.md`](../NiNa_OS/docs/PONG_CONTRACTS.md).
- **Prerequisites:** Gate 0, the minimum Stage 0–3 target path, Stage 4 display
  support, a reviewed target GFX contract, and a selected target Pong
  compatibility route. Stage 5/6 requirements apply where deployment requires
  them.
- **Depends on:** [`NINAOS_STAGE0_CODING_PLAN.md`](NINAOS_STAGE0_CODING_PLAN.md)
  through [`NINAOS_STAGE6_CODING_PLAN.md`](NINAOS_STAGE6_CODING_PLAN.md), as
  applicable, and the Tab5 Gate 0 manifest.
- **Target:** the exact physical Tab5/Tab5X revision identified by Gate 0; no
  panel, ISA, address, or flash value is assumed by this plan.

## 1. Objective

Determine whether a Pong application can be built, flashed, and observed on the
exact Tab5 hardware through one or more explicitly named routes:

- a corrected pure-C ESP-IDF/ESP-BSP reference application;
- a freestanding NiNa_OS target C port; or
- a target-compatible NINA route preserving the hosted seven-operation
  `NINA_GFX_*` semantics and, if claimed, `pong_native.nina` execution.

The stage must preserve the distinction between:

- the hosted NINA Pong sources and their hosted/macOS acceptance;
- the supplied pure-C ESP-IDF snippet and any corrected reference derived from
  it;
- a target-compatible NINA route, if one is implemented;
- an explicitly named freestanding target C port, if that is the selected
  route; and
- a physical Tab5 observation, which is required for any hardware claim.

A host fake-HAL test, a hosted macOS window, or a pure-C ESP-IDF build is not a
Tab5 result and is not evidence that NINA source runs on NiNa_OS.

### 1.1 External reference obligations

The readiness discovery records the full source review. In summary:

- The Hackster article returned HTTP 403 and was not used as evidence.
- Pong Wars (`5c40cd9`, MIT) provides Arduino/PlatformIO, canvas, and PPA
  presentation inspiration, but its dynamic vectors, floating-point/random
  gameplay, and README touch claim are not NiNa_OS contracts.
- M5GFX (`504242a`, repository MIT with LovyanGFX/FreeBSD notices in relevant
  files) provides Tab5/Tab5X board data: 720×1280 touch displays, GPIO22
  backlight, GPIO23 touch interrupt, I²C SDA31/SCL32, ST7123 touch at `0x55`
  with raw 0..2047 coordinates, and direct RGB565/DMA2D presentation.
- The supplied pure-C ESP-IDF example was reviewed against ESP-BSP commit
  `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d` (registry reported `1.3.4`).
  It needs explicit touch headers/no-LVGL configuration, valid DSI settings,
  panel-on and error handling, a resolved 720×1280 versus 1280×720 orientation
  policy, controller-specific touch handling, and deterministic gameplay and
  pacing corrections. The reference source is now present, but it is not built
  or validated on hardware.
- ST7123/ST7121/ILI9881C initialization sequences and TODO-marked blobs must
  be selected and validated for the exact panel. Direct versus double buffer
  presentation, touch coordinate conversion, cache/DMA behavior, and license
  attribution are explicit Stage 7 contract obligations.

See `NiNa_OS/docs/PONG_DISCOVERY.md` §2.1 and
`NiNa_OS/docs/PONG_CONTRACTS.md` for the normative details.

## 2. Stage 7 paths and implementation state

The host core and reference source now exist. Other target files remain
proposals and must not be created merely to make the tree look complete:

```text
NiNa_OS/
  docs/
    PONG_DISCOVERY.md          readiness discovery
    TARGET_PONG_MANIFEST.md    implemented route and verification record
  include/ninaos/
    pong.h                   implemented allocation-free C17 interface
    gfx.h                    proposed target GFX contract; not implemented
  src/
    pong.c                   implemented portable model/renderer/pacing
    gfx_target.c             proposed freestanding adapter; not implemented
  target/
    tab5/espidf_reference/   implemented source-only ESP-IDF reference
    gfx/                     proposed target panel/input/timer port
    pong/                    proposed freestanding entrypoint
  tests/
    test_pong.c              implemented deterministic host tests
    pong_gfx.c               proposed fake-HAL lifecycle tests
  board/tab5/
    pong_acceptance.md       physical checklist; NOT RUN
plans/
  NINAOS_STAGE7_CODING_PLAN.md
```

The ESP-IDF reference is a separate deliverable, never linked into the
freestanding image. The exact target route remains subject to the compatibility
decision in the discovery.

## 3. Implementation tasks

### 3.1 Close the readiness gate

- Review `NiNa_OS/docs/PONG_DISCOVERY.md` and record the selected route,
  including whether a pure-C ESP-IDF/BSP reference is an immediate milestone.
- The reference manifest now selects ESP-IDF `v5.4.2` and BSP `1.3.4`; install
  and validate that toolchain and record the no-LVGL dependency configuration
  if that reference is used. Review the supplied snippet's
  missing touch header, zeroed DSI configuration, missing panel-on call,
  ignored errors, and geometry assumption before copying any of it.
- Complete Gate 0: physical board/panel/controller revision, ISA/ABI, compiler
  flags, memory map, cache/DMA facts, boot route, toolchain, and flash workflow.
- Confirm the minimum Stage 0–3 startup, UART, timer/input, loader, and
  freestanding build path.
- Confirm Stage 4 panel initialization, visible test pattern/text, PSRAM
  placement, and cache/DMA behavior.
- If any prerequisite is unavailable, record `BLOCKED`/`UNSUPPORTED` with the
  missing evidence; do not start as though hardware support exists.

### 3.2 Define the target GFX contract

- Map open, close, present, poll, monotonic time, sleep, and error to target
  services without adding host pointers or a second public hosted API.
- Define session ownership, framebuffer lifetime, output geometry, pixel
  formats, event shapes, and explicit unsupported results.
- Add checked target pixel/rectangle/blit/clipping operations and any required
  RGBA-to-RGB565 conversion; the current text framebuffer model is insufficient
  for Pong by itself.
- Define display presentation, cache/DMA synchronization, input press/release,
  quit/close, timer/sleep, and bounded diagnostics. Explicitly choose direct
  single-framebuffer or double-buffer presentation; M5GFX's direct RGB565/DMA2D
  path is a reference, not a mandatory target policy.
- If touch is selected, identify whether the BSP probes GT911, ST7123, or
  ST7121 hardware. Check `esp_lcd_touch_read_data` errors and prefer the current
  bounded `esp_lcd_touch_get_data` API; the older coordinate API's boolean is a
  touch indicator, not an error code. For ST7123 define its `0x55` I²C address,
  raw 0..2047 coordinates, orientation conversion, and press/release mapping.
  Do not copy raw touch coordinates directly into game state.
- Keep aspect-ratio and frame pacing policy in the portable application where
  possible; the backend must not invent versusync behavior.

### 3.3 Select and prove the target compatibility route

- If reusing NINA source, extend/version the target feature manifest and
  compiler/loader for the required calls, values/Bytes, classes or equivalent
  lowering, contracts policy, builtins, and graphics/input services.
- If selecting a freestanding target C port, name that entrypoint explicitly
  and reuse the reviewed algorithms where practical; do not claim that
  `examples/pong_native.nina` itself runs on the target.
- If selecting the pure-C ESP-IDF/BSP reference, name its entrypoint and build
  system separately, pin dependencies, and state that ESP-IDF/FreeRTOS/BSP/libc
  are reference dependencies rather than freestanding NiNa_OS services.
- Test valid images, malformed images, unsupported features, arithmetic and
  buffer bounds, and loader failure paths.
- Record the target feature manifest and the exact generated artifact format.
- Treat Pong Wars' PlatformIO/Arduino settings and M5GFX board specifications as
  reference inputs only; record the actual target toolchain and panel revision
  independently. Review licenses/attribution before reusing any source or
  register material.

### 3.4 Implement or correct the pure-C ESP-IDF reference

This task is optional and separate from the freestanding target tasks. The
reference source has now been implemented, but this task is not complete until
its exact dependencies, build, tests, and physical acceptance are evidenced.

- Create a reproducible ESP-IDF project with exact component versions and an
  explicitly documented no-LVGL configuration if LVGL is not required. Include
  `bsp/display.h` and `bsp/touch.h` directly or use an equivalent reviewed
  no-LVGL header path.
- Initialize DSI clock/lane-bitrate fields explicitly for the detected panel,
  check display initialization, call `esp_lcd_panel_disp_on_off(..., true)`, and
  check backlight activation. Do not use zeroed configuration as an assumed
  default or hide initialization failures behind an abort-only policy.
- Resolve logical 1280×720 landscape versus native 720×1280 panel coordinates.
  Define RGB565 byte order, stride, rotation/swap/mirror, framebuffer capacity,
  alignment, cache/DMA policy, and direct versus double buffering before drawing.
- Check touch-read and bitmap-draw errors. Use the current bounded touch-point
  API where available, validate counts, and implement controller/orientation
  specific coordinate conversion and press/release behavior.
- Reuse only reviewed game algorithms. Add deterministic tests for rectangle
  clipping/overflow, ball direction and tunneling, paddle collisions,
  scoring/reset symmetry, scores if claimed, input, and finite bounded mode.
- Replace `vTaskDelay(16)` as a timing contract with monotonic fixed-step pacing
  and checked sleep/deadline arithmetic. Provide explicit failure propagation,
  quit/reset, and ordered cleanup for display, touch, and framebuffer resources.
- Record build/map/size output and keep this reference's result separate from
  any NINA bytecode, `pong_native.nina`, or freestanding NiNa_OS claim.

### 3.5 Implement the target Pong application

- Reuse the scalar model and renderer where the selected route permits; keep
  physics independent of DSI, input drivers, and hosted libc.
- Implement the target entrypoint with start, movement, pause/resume, scoring,
  game-over/reset, quit/close, and a finite bounded test mode.
- Use a reusable target framebuffer and checked destination geometry; do not
  allocate a new framebuffer per frame.
- Define input mapping for the documented target route, including press and
  release. If touch is selected, implement and test raw-to-display coordinate
  conversion and touch press/release; the Pong Wars README alone is not a
  driver. Do not assume USB/HID, touch, or UART keyboard support without a
  driver and hardware evidence.
- Implement fixed-step pacing with target monotonic time and checked sleep;
  preserve input/event progress and do not depend on versusync.
- Provide explicit display/input/timer failure behavior and ordered cleanup or
  a documented safe reset path.

### 3.6 Build, flash, and measure

- Produce the exact startup/vector/linker/PSRAM layout and a reproducible
  cross-build with map and size reports.
- Derive framebuffer and application sizes from the confirmed geometry and
  selected format; include double buffering only if implemented and measured.
- Use the reviewed boot/flash route and preserve Stage 5 privilege boundaries
  and Stage 6 A/B recovery requirements where applicable.
- Record flash/RAM/PSRAM use and verify that the image fits the selected boot
  and partition layout without assuming a slot size.

### 3.7 Verify at each exit

- Host model tests: `tests/test_pong.c` covers deterministic physics,
  drawing/formats and bounds, input/state transitions, scoring/reset, pacing
  arithmetic, and overflow. `make -C ./NiNa_OS test` passes; these are host
  results, not cleanup or hardware evidence for the ESP-IDF reference.
- Fake-HAL tests: GFX open/present/poll/time/sleep/close, cache-sync calls,
  unsupported formats, and failure propagation.
- Target build checks: reproducible image, symbols/map/size, loader validation,
  and explicit unsupported results.
- Pure-C reference checks: source and bounded-input path are present, but the
  exact dependency/build record, target compilation, measured framebuffer/PSRAM
  use, and physical behavior remain open. Host model tests do not substitute for
  these checks or for loader/freestanding-target evidence.
- Physical target checks: visible ball/paddles/scores, real input press/release,
  start/pause/resume/quit, touch coordinate conversion if selected, resize or
  fixed-geometry behavior, repeated redraw, direct/double-buffer presentation
  policy, cache/DMA stability, close/reset, and recovery.
- Record automated and physical evidence separately. A skipped or host-only
  test is not a hardware pass.

## 4. Acceptance criteria

Implemented host-scope evidence:

- [x] Allocation-free C17 Pong model, renderer, input/state transitions, and
  pacing helpers are implemented in `src/pong.c` with public contracts in
  `include/ninaos/pong.h`.
- [x] `tests/test_pong.c` passes together with the existing NiNa_OS host suite.
- [x] Strict Clang diagnostics and ASan/UBSan host runs pass for the portable
  core and tests.
- [x] A separately labeled source-only ESP-IDF reference and implementation
  manifest are present; no target build is claimed.
- [x] The reference dependency route is reconciled to ESP-IDF `v5.4.2` and BSP
  `1.3.4`; installation and build validation remain separate open gates.

Remaining acceptance criteria:

- [ ] Gate 0 and the required Stage 0–4 prerequisites are evidenced.
- [ ] The target GFX contract and Pong compatibility route are reviewed.
- [ ] If the pure-C ESP-IDF reference is selected, its exact dependencies,
  corrected display/touch/error paths, deterministic tests, and separate build
  artifacts are accepted without claiming NINA-source or freestanding support.
- [ ] Touch raw-to-display coordinate conversion and press/release policy are
  validated if touch is selected.
- [ ] Direct versus double-buffer presentation and cache/DMA behavior are
  validated on the target.
- [ ] License and attribution review is complete for any reused reference code
  or register material.
- [ ] The selected target entrypoint, or the separately named pure-C reference
  entrypoint if that is the selected milestone, builds reproducibly with
  measured memory.
- [ ] The selected image presents the expected Pong frame on the exact panel;
  a reference-only result is labeled accordingly.
- [ ] Physical input, pause/resume, scoring/reset, quit/close, and cleanup are
  observed on the target.
- [ ] Timer, cache/DMA, failure paths, and boot/recovery behavior are validated
  as required.
- [ ] Host and physical evidence are recorded separately.
- [ ] If any requirement is unavailable, the result is explicitly
  `BLOCKED` or `UNSUPPORTED`, not a successful `pong_native` claim.

## 5. Out of scope

- A claim that hosted NINA sources run on NBC2 without the required feature
  manifest and implementation.
- Hosted macOS/AppKit code in the freestanding target.
- Treating ESP-IDF, FreeRTOS, BSP, or libc as freestanding NiNa_OS services, or
  copying the supplied pure-C snippet without the reviewed corrections.
- Full hosted VM features, arbitrary Unicode, audio, networking, two-player
  play, or a general windowing system.
- Secure boot, anti-rollback, PMP isolation, or A/B recovery claims without
  their own acceptance evidence.
- Unmeasured target memory, flash, PSRAM, or performance claims.

## 6. Final handoff

This pass provides the portable C17 core, deterministic host tests, the
source-only pure-C ESP-IDF reference, `TARGET_PONG_MANIFEST.md`, and the physical
acceptance checklist. Final target handoff still requires the selected target
GFX adapter/entrypoint or a reproducible reference build with map/size artifacts,
plus a separate physical acceptance report. Update the NiNa_OS stage status only
after the relevant criteria are actually green.

**DbC contracts (specification predicates):** `require pong_target_prerequisites: gate0_complete && stage4_display_validated && target_gfx_contract_defined && target_pong_route_selected && reference_license_reviewed_for_any_reuse; ensure pong_target_valid: (target_build_reproducible && target_gfx_present_valid && target_input_timer_observed && pong_visible_and_controls_observed && touch_coordinate_policy_valid_if_touch_selected && presentation_policy_valid && cleanup_ordered) || unsupported_explicit; invariant pong_target_boundary: (seven_gfx_semantics_preserved || explicit_unsupported) && no_host_pointers_or_hosted_dependencies && no_unreviewed_register_blob_reuse && measured_memory_and_separate_evidence`. For a selected pure-C ESP-IDF reference, additionally require exact dependency versions, corrected display/touch/error handling, deterministic model and geometry tests, and ordered cleanup; its acceptance must remain separate from NINA-source and freestanding-target claims.
