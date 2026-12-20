# Planned future work for NiNa_OS

**Status:** proposed roadmap, not completed work or a delivery commitment.
Each item remains subject to its acceptance evidence and the dependencies in the
stage plans.

## 1. Close Gate 0 and reconcile the target

- Identify the physical Tab5/Tab5X board, chip revision, display controller,
  touch controller, and orientation from direct board evidence.
- Install and validate the selected ESP-IDF `v5.4.2` toolchain, or explicitly
  approve a different version after compatibility review. Record the compiler,
  linker, `-march`, `-mabi`, and extension flags.
- Pin the factory repository/dependency revisions and select and test the BSP
  no-LVGL configuration.
- Record the board memory map, PSRAM placement, cache/DMA behavior, boot route,
  partition layout, and reproducible flash/recovery workflow.
- Replace the illustrative board photograph with a revision-identification
  record when direct evidence is available.

Exit evidence: a second engineer can reproduce the target inputs and identify
the exact board and memory layout without relying on vendor defaults.

## 2. Complete the minimum target foundation

Follow the Stage 0–4 plans in order:

1. Freestanding startup, vector/table entry, linker layout, UART, and a
   repeatable target build/flash route.
2. Real periodic interrupts, cooperative scheduling, timer/sleep, and UART input
   with target negative tests.
3. A versioned target bytecode/loader profile, or an explicitly selected
   freestanding C route. Do not assume hosted NINA features are supported.
4. Exact panel/DSI initialization, a visible test pattern, PSRAM placement, and
   cache/DMA validation.

Exit evidence: target ELF/map/size artifacts and separate physical observations
for each stage. Host fake-HAL results remain supporting evidence only.

## 3. Define the target GFX and input contract

- Map open, close, present, poll, monotonic time, sleep, and error to target
  services without exposing host pointers or adding a second public hosted API.
- Define framebuffer ownership, RGB565/RGBA formats, stride, clipping, event
  bounds, touch press/release, quit/close, and explicit unsupported results.
- Choose and validate direct single-framebuffer or double-buffer presentation,
  including cache/DMA synchronization and orientation policy.
- Validate GT911 and ST712x coordinate conversion for the actual controller;
  do not copy raw coordinates directly into game state.

Exit evidence: fake-HAL contract tests plus physical display/input/timer tests.

## 4. Finish the Stage 7 Pong routes

### Pure-C ESP-IDF reference

- Build the source-only reference with the pinned ESP-IDF/BSP route.
- Verify panel-on/backlight behavior, touch errors, rotation, bounded input,
  pacing, and ordered cleanup.
- Produce a reproducible build, map/size report, bounded run, and physical Pong
  acceptance record.

### Freestanding C or NINA target

- Select either a freestanding C port or an extended NINA VM/loader route and
  record that choice in `TARGET_PONG_MANIFEST.md`.
- Reuse the portable C17 Pong core where appropriate; keep hosted libc, host
  pointers, and unsupported builtins out of the target image.
- If NINA source execution is claimed, implement and test the required calls,
  values/Bytes, classes or equivalent lowering, contracts policy, builtins,
  loader, and graphics/input services.

Exit evidence: the selected entrypoint builds reproducibly and the physical
result is observed. A C reference or hosted macOS window must not be presented
as `pong_native.nina` target execution.

## 5. Security and recovery when required

Follow the Stage 5 and Stage 6 plans before deployment claims:

- Validate hardware PMP/privilege boundaries and DMA/cache aliases with negative
  tests.
- Implement and test project-owned boot/flash I/O, interrupted writes,
  power-loss recovery, and A/B rollback behavior.
- Keep authentication, secure boot, and anti-rollback as separate requirements;
  CRC alone is not security.

## 6. Documentation and evidence maintenance

- Keep `limitations.md`, `planned_future.md`, `TARGET_PONG_MANIFEST.md`, the
  stage plans, and the physical acceptance checklist synchronized.
- Record automated, manual, and physical evidence separately.
- Update the README images and captions when new verified evidence exists; do
  not use photographs or hosted screenshots as hardware proof.
- Mark an unavailable item `BLOCKED` or `UNSUPPORTED` rather than implying a
  successful target or `pong_native` result.

## References

- [Stage 7 coding plan](../../plans/NINAOS_STAGE7_CODING_PLAN.md)
- [Stage 7 Pong discovery](PONG_DISCOVERY.md)
- [Pong contracts](PONG_CONTRACTS.md)
- [Current limitations](limitations.md)
- [Tab5 Gate 0 manifest](../board/tab5/manifest.md)
- [Physical Pong acceptance checklist](../board/tab5/pong_acceptance.md)
