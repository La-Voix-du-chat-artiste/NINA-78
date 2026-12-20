# Target port checklist

No target image is claimed in this folder yet. After Gate 0 supplies the exact
ISA/ABI and board manifest, add and review the target-specific pieces:

```text
start/reset.S       reset entry and initial stack
start/vectors.S     ISA-specific vector table and trap entry
linker/tab5.ld      flash/RAM/PSRAM layout and section permissions
hal/                GPIO, UART, timer, cache, and reset ports
boot/               project-owned second-stage bootloader and A/B flash I/O
tools/build.sh      reproducible cross-build and map/size report
tools/flash.sh      board-specific programming and recovery workflow
```

The C modules in `../src/` are target-independent models. A target port must
provide `NinaOsHal` callbacks and must not use hosted libc, OS tasks, pthreads,
sockets, or the hosted NINA-78 scheduler. Target acceptance requires the
hardware checks listed in `../docs/REVIEW.md`; host tests are not substitutes.

Until the manifest is complete, target assembly, linker addresses, DSI register
sequences, PMP regions, and A/B slot addresses are intentionally not invented.
