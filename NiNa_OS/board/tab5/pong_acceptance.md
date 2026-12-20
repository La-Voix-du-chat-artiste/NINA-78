# Tab5 Pong physical acceptance record

**Status:** NOT RUN. This file is a handoff checklist, not evidence of a
passing hardware test.

## Required identification before testing

- [ ] Physical Tab5/Tab5X and chip revision recorded.
- [ ] Panel controller, touch controller, orientation, and BSP version recorded.
- [ ] Exact ESP-IDF release, compiler/ABI flags, and no-LVGL BSP configuration
  recorded.
- [ ] Memory map, PSRAM placement, cache/DMA policy, boot route, and flash
  workflow recorded.

## Reference build evidence

- [ ] Reproducible ESP-IDF build completed with the exact dependency lock.
- [ ] Map/size report records flash, RAM, and PSRAM use.
- [ ] Bounded reference run completed with deterministic input.
- [ ] Build and test logs are stored separately from host fake-HAL results.

## Physical observations

- [ ] Visible ball, paddles, net, and scores on the exact panel.
- [ ] Logical landscape orientation and 90-degree native rotation are correct.
- [ ] One-finger start/movement and release behavior observed.
- [ ] Two-finger pause/resume and three-finger quit observed, if those reference
  gestures are retained.
- [ ] Touch coordinate conversion validated for the actual controller.
- [ ] Repeated redraw, cache/DMA behavior, and presentation policy observed.
- [ ] Pause/resume, scoring/reset, quit, and ordered cleanup observed.
- [ ] Failure paths and flash/recovery behavior observed where in scope.

No boxes above are checked by the host implementation pass. A host test or a
source-only ESP-IDF reference must not be used to check a physical item.
