# NINA/OS Stage 4 coding plan — MIPI-DSI and text display

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 4.
**Prerequisite:** Stage 3 shell/VM path and the Gate 0 panel/hardware manifest.
**Depends on:** [`NINAOS_STAGE3_CODING_PLAN.md`](NINAOS_STAGE3_CODING_PLAN.md).
**Target:** the exact panel model, DSI interface, pixel format, and PSRAM layout
from the hardware manifest.

## 1. Objective

Initialize the exact MIPI-DSI panel and render text, including the NINA/OS
prompt, using the smallest practical framebuffer/text-memory design. Document
PSRAM placement and cache/DMA behavior before claiming display support.

This stage is a driver and rendering stage, not a full graphics stack.

## 2. Proposed new paths

```text
ninaos/
  board/tab5/
    panel.h             panel model, DSI lanes, timing, and pixel format
  include/ninaos/
    dsi.h               DSI initialization and transfer interface
    framebuffer.h       framebuffer/text buffer layout
    font.h              glyph cache and text renderer interface
  src/
    dsi.c               DSI controller setup and transfers
    panel.c             panel-specific initialization sequence
    framebuffer.c       PSRAM buffer allocation and cache/DMA operations
    font.c              minimal glyph cache and text drawing
    display_shell.c     route shell output to UART and/or display
  linker/
    tab5.ld             PSRAM framebuffer region reservation
  tests/
    display_model.c     fake-panel layout and renderer tests
```

## 3. Implementation tasks

### 3.1 Panel and DSI validation

- Record the panel datasheet, controller, lane count, clock/timing requirements,
  and supported pixel formats.
- Validate the DSI initialization sequence against the exact hardware. Use
  Espressif register material only as a reviewed reference, with version and
  reuse conditions recorded.
- Implement the minimum required DSI transfers and error handling; do not
  copy an unreviewed full register dump.
- Define behavior for unsupported panel revisions and failed initialization.

### 3.2 Framebuffer and PSRAM layout

- Calculate the framebuffer size from the confirmed geometry and pixel format.
  Use the formulas in `ARISE_OF_NiNoX.md` §9.4, not an assumed panel size.
- Reserve a PSRAM region in the linker/memory map or document why a smaller
  text buffer is sufficient.
- Keep the framebuffer outside the NINA-78 arena unless an explicit ownership
  and lifetime policy says otherwise.
- Specify cache maintenance, DMA synchronization, alignment, and optional
  double buffering. Do not assume CPU writes are automatically visible to the
  display controller.
- Record the resulting flash/RAM/PSRAM measurements.

### 3.3 Text renderer

- Start with a small glyph cache and text buffer where the panel interface
  permits it; allocate a full framebuffer only if required.
- Implement a fixed character cell, clipping, newline handling, and bounded
  text output.
- Use a reviewed font/glyph source and record its license/attribution if
  applicable.
- Route shell output to the display while preserving UART diagnostics.
- Render the Stage 3 prompt without changing shell command semantics.

### 3.4 Failure and observability paths

- Define blank-screen, partial-transfer, and renderer-error behavior.
- Add a minimal test pattern or diagnostic text mode for bring-up.
- Ensure display failures do not corrupt kernel or VM memory.
- Document any remaining visual artifacts instead of hiding them.

## 4. Test plan

### 4.1 Host model tests

- Framebuffer size and offset calculations match the confirmed geometry and
  pixel format.
- Text clipping, newline, glyph bounds, and buffer wraparound are correct.
- Fake PSRAM/cache operations verify the required synchronization sequence.
- Double-buffer calculations, if enabled, reserve exactly the documented
  region.

### 4.2 Target checks

- DSI initialization completes for the exact panel.
- A test pattern and text are visible without unexplained artifacts.
- The Stage 3 prompt is visible and shell input still works over UART.
- PSRAM/cache/DMA behavior is checked under repeated redraws.
- Display failure follows the documented diagnostic path.

## 5. Acceptance criteria

- [ ] Exact panel and DSI configuration are documented and validated.
- [ ] Text and the prompt are visible on the panel.
- [ ] Framebuffer or text-buffer memory is measured and placed explicitly.
- [ ] Cache/DMA requirements and optional double buffering are documented.
- [ ] UART shell behavior remains intact.
- [ ] No full graphics stack or unsupported panel claim is made.

## 6. Out of scope

- Full 2D graphics, images, animation, or windowing.
- USB/HID input and a graphical pointer.
- PMP/ecall enforcement, secure boot, and A/B updates.
- A complete font foundry or arbitrary Unicode renderer.

## 7. Handoff to Stage 5

Provide the panel/DSI interface, framebuffer ownership rules, memory map, text
renderer API, and display test results. Stage 5 must preserve these buffer
ownership and cache/DMA rules when adding privilege separation.

## 8. Tab5 research update

- The product page lists a 5-inch 1280×720 MIPI-DSI panel with ST7123/ST7121.
  ESP-BSP specifies H=720, V=1280 with rotation enabled, RGB565/16 bpp, a 70 MHz
  DPI setting, timing values, and an ST7123 init-command blob.
- Confirm the physical panel revision and orientation before using those values.
  The ST7123 manual does not cover ST7121 or ILI9881C; obtain the matching
  sequence and validate PSRAM/cache/DMA behavior on hardware.

**Revised Stage 4 exit:** panel revision, orientation, timing, initialization,
and framebuffer/cache layout must all be validated; BSP values are references,
not a substitute for hardware acceptance.

**DbC contracts (specification predicates):** `require panel_manifest_valid: exact_panel_and_geometry_confirmed && stage3_shell_intact && panel_revision_confirmed && display_timing_validated; ensure stage4_complete: dsi_initialization_validated && text_and_prompt_visible && uart_shell_preserved && display_failures_explicit && memory_measurements_saved; invariant display_buffers: framebuffer_size_and_offsets_checked && renderer_bounds_checked && ownership_cache_dma_rules_enforced && display_failures_do_not_corrupt_memory`.
