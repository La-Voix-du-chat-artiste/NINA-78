# NINA/OS implementation review

## Pre-implementation review

The generated plans and their appended DbC lines were reviewed against
`ARISE_OF_NiNoX.md` and `DISCOVERY.md` §52. The contracts are specification
predicates, not claims that the corresponding hardware or language feature is
already implemented. The main review findings were:

- Gate 0 must precede target addresses, vector assembly, panel sequences, PMP
  setup, and A/B sizing. The repository did not provide an exact board manifest
  or cross-compiler.
- Hosted `NBC1`, hosted actors, and hosted scheduler code cannot be linked as a
  bare-metal target unchanged.
- DbC assertions, PMP/privilege enforcement, DMA/cache protection, secure boot,
  and A/B CRC recovery are distinct mechanisms.
- Hardware observations remain necessary for Stages 0, 1, 2, 4, 5, and 6 even
  when host models pass.

## Implemented reference model

The `NiNa_OS/` folder now contains C17 implementations for:

- checked arithmetic and little-endian encoding;
- HAL-based board bring-up;
- fixed-capacity tasks, owned stack storage, deterministic cooperative
  round-robin scheduling, snapshots, IRQ masking, and tick wakeups;
- bounded byte queues, monotonic uptime/sleep modeling, and UART RX/TX modeling;
- a bounded `NBC2` validator and reduced VM;
- a bounded C shell with privileged `peek`/`poke`/`reboot` and an explicit
  `mount` stub;
- checked framebuffer/text layout, a small glyph subset, double-buffer
  reservation, and cache-sync callbacks;
- ring/capability dispatch, object/range checks, and PMP policy modeling;
- canonical A/B metadata, CRC32, checked slot sizing, generation selection,
  interrupted-update handling, and rollback fallback.

## Issues found and corrected during implementation review

- Corrected relative-jump operand addressing in the VM before accepting the
  valid jumping-program test.
- Corrected double-buffer active-base addressing and made framebuffer cursor
  bounds overflow-safe.
- Corrected the sleep transition so entering a sleeping state is the cooperative
  yield point without being rejected by the yield helper.
- Corrected two test fixtures (the jumping program's print placement and the
  double-buffer panel width) after the first test run; no failure was hidden.

## Follow-up review corrections

- Added portable signed little-endian `i32` decoding for relative jumps and
  made `EQ` total across value tags, while retaining type-checked ordering.
- Made VM runtime errors terminal so a failed instruction cannot be retried
  with popped operands or repeated output side effects.
- Expanded `ps` from a count-only response to the documented snapshot lines
  (ID, state, run count, wake tick, table slot, current flag), and added
  required-capacity snapshot queries.
- Rejected task-table mutation while the scheduler IRQ mask is active, added
  queue ring-consistency checks, and made sleep/terminate reject invalid
  current-task states and zero-duration sleep reject ISR or no-task contexts.
- Added defensive HAL callback checks and made framebuffer newline/wrap cursor
  updates commit only after bounds validation.
- Required power-of-two A/B erase alignment and expanded hostile-image, VM
  opcode/overflow, shell, PMP/syscall, framebuffer, and A/B negative tests.

## Pure-C Tab5 reference review

The user-supplied pure-C ESP-IDF/ESP-BSP Pong example was compared with ESP-BSP
commit `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d` and the component registry
page (which reported `1.3.4`). The review found that the snippet lacks an
explicit `bsp/touch.h` include, uses zeroed DSI configuration without a reviewed
default, does not call the BSP-required panel-on operation, ignores touch-read
and presentation/backlight errors, and assumes 1280×720 while the BSP defines
720×1280 native constants. The BSP can select GT911, ST7123, or ST7121 variants.

The older `esp_lcd_touch_get_coordinates` API does return `bool` for touch
presence; the error-handling defect is the ignored
`esp_lcd_touch_read_data` status, while the coordinate API is deprecated. The
example also lacks a complete score/start/pause/quit/bounded-test contract and
uses `vTaskDelay(16)` rather than a monotonic fixed-step pacing contract.

The original snippet was not compiled, flashed, or run. ESP-IDF, FreeRTOS, BSP,
and libc dependencies do not make it a freestanding NiNa_OS target or evidence
of NINA-source execution. The discovery, contracts, Stage 7 plan, and Tab5
manifest require separate reference and target acceptance routes.

## Stage 7 implementation update

The host-testable implementation now includes `include/ninaos/pong.h` and
`src/pong.c`: an allocation-free deterministic model, checked physics and
scoring, RGB565/RGBA rendering, touch-target movement, and monotonic pacing
helpers. `tests/test_pong.c` covers state/input, collisions, scoring/reset,
rendering bounds and formats, pacing, and overflow. The Makefile runs this suite
alongside the existing NiNa_OS tests.

A separately labeled source-only reference exists under
`target/tab5/espidf_reference/`. It includes explicit display/touch setup,
panel-on/backlight checks, bounded current touch API use, logical-landscape to
native-portrait rotation, deterministic bounded input, pacing, and cleanup.
`docs/TARGET_PONG_MANIFEST.md` records the route and verification; the physical
checklist is `board/tab5/pong_acceptance.md` and is **NOT RUN**.

The ESP-IDF reference has not been compiled: `idf.py` and the RISC-V ESP
toolchain are unavailable. ESP-IDF `v5.4.2` and BSP `1.3.4` are now selected in
the reference manifest, but installation/ABI validation, no-LVGL BSP
configuration, physical revision, cache/DMA policy, target build, and hardware
observations remain open. No freestanding target GFX adapter or NINA-bytecode
route is claimed.

## Remaining host-model boundaries

- The queue and scheduler are single-threaded host models. A target port must
  provide real interrupt critical sections for queue producer/consumer access
  and atomic or seqlocked 64-bit tick/snapshot reads on RV32; the new
  consistency check detects corruption but is not synchronization.
- Sleep/yield are cooperative state transitions. The task step callback must
  return after requesting sleep/yield so the next `scheduler_step()` can select
  another task; this is not a target context-switch implementation.
- The reduced validator checks structure and jump boundaries, while stack
  underflow/overflow and step limits are checked at runtime. A target loader
  that requires static stack-depth proof must add that analysis before Stage 3
  acceptance.
- PMP and object-valid flags are policy models, not hardware isolation or an
  object-lifetime registry. A/B code is a state model, not flash I/O or a
  power-loss/authentication proof.

## Post-implementation contract review

| Contract area | Host evidence | Remaining acceptance evidence |
|---|---|---|
| Gate 0 / Stage 0 | Manifest checklist; fake-HAL board test | Exact manifest, cross-build, ELF/map, real LED/UART and flash repetition |
| Stage 1 | Round-robin, capacity, snapshot position, IRQ-mask/task-mutation and tick tests | Real vectors, periodic IRQ, context switch and trap tests |
| Stage 2 | Queue wrap/drop/order/consistency, sleep/wake, conversion/overflow and UART error tests | Hardware timer, UART ISR, atomic 64-bit reads, timeout and sustained-input tests |
| Stage 3 | Valid/hostile `NBC2`, all reduced opcodes, VM limits/terminal errors, shell privilege/stub tests | Static stack-depth policy if required, host `NBC2` emitter, target ABI and target loader/VM tests |
| Stage 4 | Geometry, renderer bounds/recovery, double-buffer and cache-sync model tests | Exact DSI/panel validation, PSRAM/cache/DMA and visual tests |
| Stage 5 | Capability/table denial, malformed requests, PMP boundaries and policy tests | Hardware PMP negative tests, object lifetime and DMA/cache-alias review |
| Stage 6 | Metadata/CRC, sizing/overflow, generation, interrupted update and double-rollback model tests | Owned bootloader, real flash/power-loss injection and no-brick tests |
| Stage 7 | C17 Pong core/tests and source-only ESP-IDF reference implemented; no target build or hardware acceptance | Gate 0, exact reference dependencies/build if selected, target GFX/display/input/time path, selected NINA-or-C route, reproducible image, and physical Pong acceptance |

The Stage 7 readiness analysis is in [`PONG_DISCOVERY.md`](PONG_DISCOVERY.md),
with target contracts in [`PONG_CONTRACTS.md`](PONG_CONTRACTS.md), the
[implementation manifest](TARGET_PONG_MANIFEST.md), and
[`plans/NINAOS_STAGE7_CODING_PLAN.md`](../../plans/NINAOS_STAGE7_CODING_PLAN.md).

## Checks run

- `make -C ./NiNa_OS test` — PASS with the host C compiler, including the new
  Pong suite and the existing NiNa_OS suite.
- Strict Clang C17 diagnostics for `src/pong.c`, `src/common.c`, and
  `tests/test_pong.c` with `-Wall -Wextra -Wpedantic -Wconversion -Wshadow
  -Werror` — PASS.
- AddressSanitizer + UndefinedBehaviorSanitizer builds and tests for both the
  Pong and existing suites, with `ASAN_OPTIONS=detect_leaks=0` and
  `UBSAN_OPTIONS=halt_on_error=1` — PASS.
- `clang --analyze` over `src/*.c` — no diagnostics.
- `git diff --check` and a trailing-whitespace scan of `NiNa_OS` — clean.

These are host-model checks only. No target cross-build, flashing, DSI, PMP, or
physical A/B recovery test was performed. Leak detection was disabled because
this host's AddressSanitizer does not support it.

## Tab5 web research update

Official M5Stack and Espressif sources were subsequently reviewed and recorded
in `board/tab5/manifest.md`. They provide vendor-documented CPU, memory-window,
pin, display, boot, and toolchain references. Gate 0 remains open for the
physical Tab5/Tab5X and chip/panel revision, complete ABI flags, board memory
mapping, cache/DMA details, and hardware validation. The stage plans now include
these as explicit prerequisites; no target acceptance is claimed.
