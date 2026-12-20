# Stage 7 target Pong manifest

**Status:** host-testable C17 core implemented; pure-C ESP-IDF reference source
implemented; target build and physical acceptance remain blocked.

## Selected implementation route for this pass

The immediate route is a separately named **pure-C ESP-IDF/ESP-BSP reference**
with a reusable allocation-free C17 Pong core. No freestanding target C port or
NINA-bytecode route is selected or claimed by this pass. The reference is not
`pong_native.nina` and does not use the hosted seven-operation GFX implementation.

## Implemented artifacts

| Artifact | Status |
|---|---|
| `include/ninaos/pong.h`, `src/pong.c` | Allocation-free deterministic model, input/state transitions, checked physics/scoring, RGB565/RGBA rendering, and monotonic pacing helpers |
| `tests/test_pong.c` | Host tests for initialization, controls, touch-target movement, collisions, scoring/reset, rendering bounds/formats, pacing, and overflow |
| `Makefile` | Builds and runs both the existing NiNa_OS suite and the new Pong suite |
| `target/tab5/espidf_reference/` | Source-only ESP-IDF project/reference entrypoint with explicit display/touch setup, rotation, bounded input, pacing, and cleanup |
| `target/tab5/espidf_reference/README.md` | Reference controls, geometry, dependency, and hardware-gate record |

## Reference configuration record

- Reviewed ESP-BSP commit: `850ee485e9b03c32bc2a2bbc433dbfe98c132a6d`.
- Component registry version used in the reference manifest: `1.3.4`.
- ESP-IDF: `v5.4.2` is selected in the reference manifest from the official
  M5Stack factory-firmware page and satisfies the BSP's declared `>=5.4`
  minimum. The separate M5Tab5 README's `v5.5.7` route is not selected for this
  reference. Toolchain installation and build validation remain open.
- No-LVGL BSP variant/configuration: **open**; the reference does not call
  LVGL, but the BSP component configuration must be verified before building.
- Logical geometry: 1280×720 RGB565. Reviewed BSP native geometry: 720×1280.
  Presentation uses an explicit 90-degree software rotation.
- Framebuffer calculation: 1,843,200 bytes per logical/native frame; two frames
  are allocated by the reference source. These are calculations, not measurements.

## Verification completed

- `make -C ./NiNa_OS test` — PASS (existing suite and Pong suite).
- Strict Clang C17 diagnostics with `-Wconversion -Wshadow -Werror` — PASS for
  the Pong core and tests.
- AddressSanitizer + UndefinedBehaviorSanitizer host runs — PASS for both
  suites, with leak detection disabled on this host.
- Independent rotation/framebuffer calculation — PASS for all 921,600 logical
  pixels, including inverse mapping and unique native destinations.

The ESP-IDF reference source was **not compiled** because `idf.py` and the
RISC-V ESP toolchain are unavailable. No target image, map/size report, flash,
or physical observation exists.

## Open acceptance gates

| Gate | State |
|---|---|
| Gate 0 board/panel/controller/ABI/memory/cache-DMA/boot/toolchain/flash | Open |
| Toolchain installation/ABI validation and no-LVGL BSP configuration | Open; ESP-IDF `v5.4.2` is selected but not installed or build-tested |
| Reproducible ESP-IDF reference build and measured memory | Blocked by missing toolchain and Gate 0 |
| Freestanding target GFX adapter/startup/loader | Not implemented; not claimed |
| NINA source/bytecode execution | Not implemented; not claimed |
| Physical display, touch, pacing, cleanup, recovery | Not run |

See [`PONG_DISCOVERY.md`](PONG_DISCOVERY.md), [`PONG_CONTRACTS.md`](PONG_CONTRACTS.md),
and [`../board/tab5/manifest.md`](../board/tab5/manifest.md) for the normative
review and hardware questions.
