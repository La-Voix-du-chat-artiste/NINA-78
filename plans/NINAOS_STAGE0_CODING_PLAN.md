# NINA/OS Stage 0 coding plan — freestanding bare-metal bring-up

**Status:** proposed plan; no implementation is claimed.
**Source:** [`ARISE_OF_NiNoX.md`](../ARISE_OF_NiNoX.md) §8, Stage 0.
**Prerequisite:** Gate 0 hardware and toolchain manifest.
**Depends on:** Gate 0 only.
**Target:** the exact Tab5 variant identified by the hardware manifest; no pin,
memory, ISA, or panel value is frozen by this plan.

## 1. Objective

Produce a reproducible freestanding image that can be flashed to the selected
board and observed through a board LED or backlight and a UART/USB-serial
console. The image must not depend on hosted libc, an operating system, or the
host NINA-78 runtime.

The stage proves the physical and build boundary. It does not prove the
scheduler, bytecode VM, display, security, or A/B boot behavior.

## 2. Gate 0 prerequisite — hardware and toolchain manifest

Complete and review these items before writing target code:

1. Record the exact board variant and schematic/datasheet references.
2. Record CPU ISA, ABI, word size, and compiler target triple.
3. Record flash/PSRAM capacities, base addresses, and alignment constraints.
4. Record UART, GPIO, LED/backlight pins and their active polarity.
5. Record the boot ROM/bootloader flow and choose an assisted or owned route.
6. Select a cross-compiler, linker, flashing tool, and reproducible build
   command. Document any required compiler flags for freestanding code.
7. Write the initial memory map and identify which regions are reserved for
   later kernel, VM, framebuffer, and A/B use.

**Gate 0 exit:** another engineer can reproduce the target build inputs and
identify the exact board and memory map without consulting this plan's
assumptions.

## 3. Proposed new paths

The following is a proposed isolated target tree; it does not modify the
hosted NINA-78 runtime:

```text
ninaos/
  board/tab5/
    board.h             board-specific constants and pin definitions
    memory.map.md       reviewed addresses, sizes, and reservations
  start/
    reset.S             reset entry and initial stack setup
  hal/
    gpio.c              minimal LED/backlight control
    uart.c              minimal UART transmit path
  port/
    port.c              freestanding platform hooks
  linker/
    tab5.ld             target memory layout
  tools/
    build.sh            documented cross-build entry point
    flash.sh            board-specific flashing entry point
  tests/
    check_image.sh      image/symbol/size checks
```

Adjust names to the selected toolchain and board rather than treating this
tree as an existing implementation.

## 4. Implementation tasks

### 4.1 Reset and image layout

- Define the reset entry point expected by the chosen boot route.
- Initialize the stack pointer and any required data/BSS setup without hosted
  runtime services.
- Place code, read-only data, mutable data, and BSS in explicit linker
  regions.
- Reserve later regions without allocating them prematurely.
- Check vector/reset alignment and flash executable permissions where the
  target requires them.

### 4.2 Minimal board support

- Implement only the GPIO operations needed for the LED or backlight.
- Implement UART initialization, transmit, and a blocking `hello` write using
  the documented pins and clock configuration.
- Keep driver state in fixed storage; do not allocate from a heap.
- Return explicit errors for unsupported pin/clock configurations instead of
  silently producing a non-working image.

### 4.3 Freestanding build

- Use the selected cross-compiler and linker with the appropriate freestanding
  and no-hosted-startup options.
- Separate target objects from host NINA-78 objects.
- Produce ELF, linker map, and a size report broken down by section.
- Check for unexpected hosted symbols or unresolved runtime dependencies using
  the toolchain's symbol/undefined-symbol inspection tools.
- Document the exact clean-build and flash commands.

## 5. Test plan

### 5.1 Build-time checks

- Clean cross-build succeeds with warnings treated as errors according to the
  project policy.
- ELF and map contain only the intended target sections.
- No unexpected hosted libc, pthread, socket, or NINA-78 host-runtime symbols
  are required by the target image.
- Repeating the clean build with unchanged inputs succeeds and produces the
  same documented artifacts; bit-for-bit reproducibility is required only if
  the selected toolchain supports it.

### 5.2 Hardware checks

- Flash the image using the documented workflow.
- Observe the selected LED or backlight transition.
- Observe `hello` and a newline on the serial console.
- Reset and flash a second time to verify reproducible operation.
- Record the observed UART settings, board variant, and image hash/size in the
  stage report.

## 6. Acceptance criteria

- [ ] Gate 0 manifest is complete and linked from the stage report.
- [ ] The target image builds without hosted libc or OS tasks.
- [ ] LED/backlight and UART output are observed on the exact board.
- [ ] ELF, linker map, and section size report are saved.
- [ ] Clean build and flash can be repeated by another engineer.
- [ ] No scheduler, VM, display, PMP, or A/B claim is made at this stage.

## 7. Out of scope

- NINA-78 bytecode loading or execution.
- Interrupt-driven scheduling, timers, or input queues.
- MIPI-DSI, framebuffer, PMP, ecall, secure boot, and A/B partitions.
- A full board support package or hosted NINA-78 port.

## 8. Handoff to Stage 1

Provide the reviewed board manifest, linker script, reset entry, UART/GPIO
interface, build/flash commands, and measured image report. Stage 1 must use
these interfaces rather than introducing a second board abstraction.

## 9. Tab5 research update

- Vendor sources identify M5Stack Tab5/ESP32-P4 with 16 MB flash and 32 MB
  PSRAM, but the physical Tab5 versus Tab5X and chip revision remain Gate 0
  blockers.
- The official pin map lists UART0 RXD0=GPIO38/TXD0=GPIO37, PC_RX=GPIO7/PC_TX=GPIO6,
  and backlight=GPIO22. Select the console route, clock, baud, and polarity before
  target code; do not assume a separate LED.
- ESP-IDF uses the `riscv32-esp-elf-` prefix and the demo recommends ESP-IDF
  v5.5.7. The complete target ABI and compiler flags still require a toolchain
  report.

**Revised Gate 0 / Stage 0 exit:** physical revision, ABI report, selected
console/backlight, and reproducible cross-build/flash evidence are mandatory.

**DbC contracts (specification predicates):** `require gate0_complete: hardware_manifest_complete && toolchain_reproducible && board_revision_confirmed; ensure stage0_complete: freestanding_image_built && led_uart_observed && elf_map_size_report_saved && repeatable_build_and_flash; invariant freestanding: target_image_has_no_hosted_libc_or_os_tasks`.
