# NiNa_OS limitations

**Status:** current limitations of the host reference implementation and the
source-only Tab5 work. This document is not a claim that the listed items are
permanent design restrictions; several are gated implementation work.

## 1. Host model versus target hardware

- NiNa_OS currently contains target-independent C17 models and host tests, not a
  validated Tab5 boot image.
- The scheduler, queues, time, UART, framebuffer, PMP, and A/B code are host
  models. Fake-HAL tests do not prove interrupt safety, hardware isolation,
  flash recovery, or physical operation.
- The host scheduler and queue models are single-threaded. A target port must
  provide real interrupt critical sections and atomic or seqlocked 64-bit tick
  and snapshot access on RV32.
- No target flash/RAM/PSRAM map, map file, size report, or measured memory use
  has been produced.

## 2. Gate 0 and toolchain

- The physical Tab5/Tab5X revision, chip revision, panel controller, touch
  controller, orientation, ISA/privilege ABI, board memory map, cache/DMA
  properties, boot route, and flash/recovery workflow remain unconfirmed.
- The reference manifest selects ESP-IDF `v5.4.2` and BSP `1.3.4`, but the
  toolchain is not installed or build-tested in this environment. Compiler
  `-march`/`-mabi` and extension flags are not recorded.
- The BSP no-LVGL variant or equivalent component configuration must still be
  selected and verified. The reference application does not call LVGL, but that
  alone does not configure the BSP component.
- External repository cloning and toolchain installation were blocked by the
  environment's approval policy. No ESP-IDF build or flash was performed.
- The supplied board photograph does not establish the physical board or panel
  revision. Gate 0 still requires direct board identification and measurements.

## 3. Target software and bytecode

- The reduced NBC2 validator/VM does not support the hosted NINA feature set.
  Calls, arrays, classes, contracts, floats, hosted files, sockets, processes,
  and native backends are not part of the current target manifest.
- Hosted `lib/gfx.nina`, `lib/pong.nina`, and `examples/pong_native.nina` cannot
  be assumed to run on NBC2 or on a freestanding target.
- No freestanding target GFX adapter, startup/vector/linker port, target loader,
  or NINA-compatible Pong entrypoint is implemented.
- The pure-C ESP-IDF reference is a separate source-only route. ESP-IDF,
  FreeRTOS, BSP, and hosted C services are not freestanding NiNa_OS services,
  and the reference does not execute `pong_native.nina`.

## 4. Graphics, input, and Pong

- The hosted seven-operation GFX interface has a headless default backend and
  an opt-in macOS backend. A target Tab5 backend is not implemented.
- The existing NiNa_OS framebuffer model is text-oriented. The new Pong core has
  its own checked surface renderer; it is not a complete general-purpose GFX or
  panel driver.
- The ESP-IDF reference source has not been compiled or run. Panel initialization,
  touch coordinate conversion, rotation, cache/DMA synchronization, presentation
  policy, and physical touch gestures require target validation.
- The Pong core uses deterministic integer physics. It is not a full continuous
  physics engine, and its scoring uses the documented leading-edge rule. The
  reference touch gestures are a proposed policy, not physically validated
  controls.
- Framebuffer sizes in the documents are calculations for the stated geometry,
  not measured Tab5 memory consumption. Direct versus double buffering remains
  a target decision.

## 5. Security and recovery

- PMP and privilege code are policy models, not proof of hardware isolation or
  DMA/cache-alias safety.
- A/B metadata and CRC code are models, not authenticated secure boot,
  anti-rollback protection, or power-loss recovery evidence.
- No secure-boot, PMP negative test, flash interruption, or A/B recovery test has
  been performed on hardware.

## 6. Verification and images

- Host tests, strict compiler diagnostics, static analysis, and ASan/UBSan runs
  cover the portable models only. They are not target or physical acceptance.
- The JPEG board photograph is illustrative and does not prove a revision. The
  JPEG Pong screenshot shows the hosted native macOS application, not a Tab5
  frame or a successful target-bytecode run.
- Automated and manual/physical evidence must remain separate. A skipped test,
  a source-only reference, or a photograph is not a hardware pass.

See [the Tab5 Gate 0 manifest](../board/tab5/manifest.md),
[the Stage 7 manifest](TARGET_PONG_MANIFEST.md),
[the implementation review](REVIEW.md), and
[the planned future work](planned_future.md).
