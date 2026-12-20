# NiNa_OS

**Status:** target-independent C17 reference implementation and host test model.
This folder does **not** contain a validated Tab5 boot image, and no hardware
acceptance gate is claimed as complete.

## Overview and evidence

NiNa_OS is a target-independent C17 reference model with host tests. The Stage 7
work also includes a portable Pong core and a separately labeled, source-only
pure-C ESP-IDF Tab5 reference.

| Tab5 reference photograph | Hosted native Pong screenshot |
|---|---|
| ![M5Stack Tab5 board and packaging](docs/images/tab5-board.jpg) | ![NiNa native macOS Pong window](docs/images/pong-native.jpg) |

The board photograph is illustrative only; it does not identify the physical
revision or prove Gate 0. The Pong screenshot shows the hosted macOS application,
not a Tab5 frame, target bytecode execution, or hardware acceptance.

## Build and test

```sh
make -C ./NiNa_OS test
make -C ./NiNa_OS clean
```

The tests use the host C library only in `tests/`; the modules in `src/` use the
small `NinaOsHal` interface for board services. A target port must supply that
interface and the target-specific startup, linker, driver, and boot code. The
Stage 7 `test_pong` binary additionally covers the allocation-free Pong core;
it does not build the ESP-IDF reference.

## Layout

```text
NiNa_OS/
  include/ninaos/   public C17 interfaces and fixed limits
  src/              target-independent kernel/VM/driver models
  tests/            host contract and negative-path tests
  docs/             bytecode format, review, limitations, roadmap, and JPEG images
  board/tab5/       vendor-research manifest with revision gates
  target/           target-port checklist and source-only Tab5 ESP-IDF reference
```

## Gate and stage status

| Gate/stage | Implemented here | Required before the plan can be marked complete |
|---|---|---|
| Gate 0 | Vendor-research manifest and target-port checklist | Physical Tab5/Tab5X and chip/panel revision, full ABI report, board memory map, cache/DMA facts, boot route, cross-toolchain flags, and reproducible flash workflow |
| Stage 0 | `board.c` HAL bring-up model and fake-HAL test | Freestanding target ELF/map, real LED/backlight and UART observation, repeatable flash |
| Stage 1 | Fixed task table, owned stacks, round-robin model, IRQ mask/tick model | ISA vector table, real periodic interrupt, target context switch and trap tests |
| Stage 2 | Bounded queue, monotonic tick/sleep model, nonblocking UART model | Hardware timer/alarm, real UART RX ISR, target overflow/timeout tests |
| Stage 3 | `NBC2` validator, reduced VM, bounded C shell, host tests | Host compiler support for `NBC2`, target ABI selection, target loader/execution and malformed-image tests |
| Stage 4 | Checked framebuffer geometry, bounded text renderer, cache-sync model | Exact panel/DSI sequence, PSRAM placement, real cache/DMA and visual tests |
| Stage 5 | Ring/capability dispatch and PMP policy model | Hardware PMP/privilege setup, target negative tests, DMA/cache-alias validation |
| Stage 6 | Canonical metadata, CRC32, checked A/B layout and rollback model | Project-owned bootloader, real flash I/O, interrupted-write/power-loss and recovery tests |
| Stage 7 | Allocation-free C17 Pong core/tests and source-only pure-C ESP-IDF reference implemented; ESP-IDF `v5.4.2` and BSP `1.3.4` selected | Gate 0, toolchain installation/build validation, target display/GFX/input/time path, selected NINA-or-C compatibility route, reproducible target image, and physical Pong acceptance |

For the Stage 7 readiness analysis, see [`docs/PONG_DISCOVERY.md`](docs/PONG_DISCOVERY.md),
[`docs/PONG_CONTRACTS.md`](docs/PONG_CONTRACTS.md), and
[`plans/NINAOS_STAGE7_CODING_PLAN.md`](../plans/NINAOS_STAGE7_CODING_PLAN.md),
and [`docs/TARGET_PONG_MANIFEST.md`](docs/TARGET_PONG_MANIFEST.md).
The pure-C ESP-IDF/ESP-BSP reference is a separately labeled source-only
hardware-reference route; it is not a freestanding NiNa_OS image or evidence
that `pong_native.nina` runs on NBC2. No reference build or Tab5 hardware
acceptance is claimed.

The reduced VM currently supports the instruction manifest documented in
`docs/TARGET_BYTECODE.md`; calls, actors, contracts, floats, arrays, classes,
hosted files, sockets, processes, and native backends are not part of this
host model. `NBC2` is a new reduced format, not a claim that hosted `NBC1`
files are target-safe.

## Documentation

- [Current limitations](docs/limitations.md)
- [Planned future work](docs/planned_future.md)
- [Implementation review](docs/REVIEW.md)
- [Stage 7 target Pong manifest](docs/TARGET_PONG_MANIFEST.md)
- [Tab5 Gate 0 manifest](board/tab5/manifest.md)

## Contract review

The appended plan contracts are specification predicates. Their C counterparts
return `NinaOsStatus` errors rather than executing NINA-78 assertions. See
`docs/REVIEW.md` for the post-implementation review and test evidence.

In particular, PMP policy checks do not prove hardware isolation, CRC/A-B does
not provide authentication or anti-rollback, and a host fake HAL is not evidence
of bare-metal operation.
