# ARISE_OF_NiNoX — NINA/OS discovery

> **Status:** design exploration only. This document is not an implementation,
> a hardware validation report, or a claim that NINA-78 already runs bare-metal.
>
> **Naming:** the requested filename uses `NiNoX`; this document uses it as the
> working label for the NINA/OS exploration. The application language is
> **NINA-78**. No separate NiNoX codebase was found in this repository.
>
> **Source:** the user-supplied bare-metal Tab5/ESP32-P4 note, including its
> staged roadmap and preliminary flash/RAM estimates. Hardware details in that
> note are treated as assumptions until checked against the exact board.

## 1. Executive recommendation

Build NINA/OS around a **small target kernel and a small NINA-78 bytecode
runtime**, not around the complete hosted NINA-78 interpreter.

The recommended split is:

```text
NINA-78 compiler (host)
    |
    | source -> AST -> bytecode (.nbc)
    v
Tab5 flash
    |
    v
bootloader -> reset/clock/cache setup -> NINA/OS kernel
                                           |
                                           +--> vectors, traps, scheduler
                                           +--> timer, UART, GPIO
                                           +--> bytecode loader and mini-VM
                                           +--> shell and NINA-78 programs
                                           +--> MIPI-DSI / framebuffer
                                           +--> PMP / ecall gate
```

A C bootstrap shell is the safest first shell because it can start the VM
without depending on a NINA-78 program that has not been loaded yet. Shell
commands can later be moved into NINA-78 and compiled to `.nbc`.

The two non-negotiable design rules are:

1. **Do not claim ownership of the boot process while using ESP-IDF's
   bootloader.** An assisted bring-up is useful, but it is a different route
   from owning the bootloader boundary.
2. **Do not carry over Rust size estimates or hosted runtime assumptions.**
   The target image must be cross-compiled and measured, and the `.nbc` format
   must be made target-safe before it is loaded on the device.

## 2. Scope and non-goals

### 2.1 In scope

- A freestanding target profile for NINA-78 applications.
- Reset, vectors, interrupts, clocks, UART, timers, and a small scheduler.
- A versioned bytecode loader and a reduced VM for a defined language subset.
- A serial shell with `help`, `ps`, `peek`, `poke`, and `reboot` commands,
  with privileged operations separated from unprivileged use.
- A MIPI-DSI/text-rendering path and a PSRAM framebuffer when required.
- A privilege gate and, later, A/B flash partitions.
- Measurements and tests that make each stage objectively acceptable.

### 2.2 Explicit non-goals for the first usable kernel

- Full CRuby or complete NINA-78 compatibility.
- Hosted TCP, TLS, property files, process spawning, or the host CLI in the
  target image.
- A complete garbage collector or general-purpose dynamic memory manager in
  the initial image.
- USB/HID keyboard support merely because UART input exists.
- A native AOT/LLVM backend for the target before the bytecode VM is proven.
- Secure boot, anti-rollback, or a complete security audit as an implied side
  effect of PMP.

## 3. Case-by-case review of the source proposal

| Source case | Review finding | NINA/OS decision |
|---|---|---|
| “You are the OS; own everything after boot.” | True only for a project-owned bootloader and hardware bring-up. ESP-IDF can still supply the bootloader and low-level setup. | Label assisted and owned routes separately; do not use one to prove the other. |
| “Use Rust/esp-rs with `no_std`.” | NINA-78 is a C17 Ruby-like runtime with a different object model and hosted dependencies. | Define a NINA-78 freestanding profile; use C/target assembly for the kernel and HAL. |
| “A cooperative scheduler is about 100 lines.” | A minimal round-robin table is small, but VM contexts, interrupt safety, blocking I/O, and task stacks add real requirements. | Specify task contexts, yield points, stack ownership, and interrupt masking before estimating code size. |
| “UART RX becomes a keyboard.” | UART provides a serial console, not a keyboard/HID device. | Call it console input initially; add a separate input driver only when required. |
| “The kernel will be about 60–150 KB.” | This is a Rust/esp-hal estimate, not a NINA-78 measurement. The hosted VM also pulls in many builtins and runtime modules. | Treat all target sizes as unmeasured until a cross-build and linker map exist. |
| “There is 32 MB of PSRAM and 16 MB of flash.” | These are variant-specific assumptions in the source note, not universal Tab5 facts. | Record the exact board variant and capacity in the hardware manifest before layout work. |
| “Enable PMP for a two-ring OS.” | PMP can help, but its availability, regions, execute permissions, and DMA coverage depend on the target. | Make PMP and the ecall ABI a hardware-validated security stage, not a language feature. |
| “Two 256 KB A/B slots are generous.” | That conclusion depends on the actual target image and metadata/alignment requirements. | Size slots from the measured image; do not fix 256 KB before Stage 3 measurements. |

## 4. Review of the current NINA-78 base

The repository provides useful starting points, but each one needs an embedded
adaptation.

| Existing asset | Useful property | Embedded gap / required work |
|---|---|---|
| Stack bytecode and `.nbc` (`src/codegen.h`, `src/bcfile.c`) | Compilation can happen on the host; execution does not require parsing source on the target. | Audit format version, endianness, alignment, fixed-width fields, counts, lengths, jump validation, and malformed-input handling. The current loader uses host `FILE *` I/O and raw `uint32_t` arrays, so it is not automatically a safe device loader. |
| Tagged `SpValue` (`src/value.h`) | Values have explicit tags and checked accessors. | `SpValue` contains pointers, `int64_t`, and `double`; target word size and ABI affect layout, code size, and helper calls. Define the target representation rather than assuming the host layout. |
| Arena allocation (`src/arena.h`) | Allocation has one owner, checked sizes, budgets, and explicit failure behavior. | The hosted arena has monotone-allocation defaults and actor-GC machinery, but a long-lived shell still needs explicit regions, reset/reuse, root management, and a bounded-memory policy. |
| Actors and scheduler (`src/scheduler.c`) | Mailboxes and cooperative scheduling provide useful semantic inspiration. | The hosted scheduler includes OS threads, `poll`, pthreads, process-related machinery, and host I/O. It is not a bare-metal scheduler to link unchanged. |
| Design by Contract | `require`/`ensure`/`invariant` can check API boundaries. | Contracts are runtime assertions, not a privilege boundary. Keep them optional in the smallest target profile. |
| C17 runtime and Makefile | The implementation is readable and has strict warning/checked-arithmetic infrastructure. | The current build and several modules assume hosted libc/OS services. Extract a target subset behind a platform interface. |
| AOT, LLVM, and native arm64 backends | They are useful host-side optimization paths. | Do not assume they support the Tab5 ISA or provide a target toolchain. A native target backend is a separate project. |

### 4.1 Recommended target subset

Start with the smallest subset that can express the shell and a useful test
program:

- nil, booleans, integers, strings, and fixed-size arrays if needed;
- local variables, arithmetic, comparisons, conditionals, loops, and calls;
- a small set of kernel builtins behind explicit capabilities;
- no host files, sockets, processes, graphs, properties, or native backends
  in the initial image;
- contracts and actors only after their target semantics and memory cost are
  measured.

The subset must be specified as a **target feature manifest**, not inferred
from whatever happens to compile on the host.

## 5. Hardware manifest and boot decision

### 5.1 Facts to record before implementation

| Fact | Why it matters | Required evidence |
|---|---|---|
| Exact Tab5 board variant | Determines pins, memory, panel, and boot support. | Board schematic or vendor specification, recorded in the project. |
| CPU ISA and ABI | Determines instruction set, word size, `int64`/`double` helpers, trap encoding, and PMP support. | Compiler target triple and ABI report. |
| Flash and PSRAM capacity/layout | Determines linker script, A/B slots, framebuffer placement, and filesystem space. | Memory map with addresses and sizes. |
| Panel model and interface | Determines DSI lanes, pixel format, initialization sequence, and framebuffer format. | Panel datasheet and validated initialization sequence. |
| UART/GPIO/LED assignments | Determines Stage 0 and console bring-up. | Pinout table with board references. |
| Cache, DMA, and bus-master behavior | Determines PSRAM/framebuffer coherency and whether PMP is sufficient. | Hardware documentation and a cache/DMA test plan. |
| Bootloader and ROM flow | Determines what is actually owned by NINA/OS. | Boot-flow diagram and bootloader version. |

The source note's 32 MB PSRAM, 16 MB flash, and 720×1280 panel values were
initially assumptions. Vendor research now records 16 MB flash and 32 MB PSRAM
on the product page, and a 1280×720 MIPI-DSI panel with ST7123/ST7121 variants.
These are vendor-documented values, not a substitute for identifying the physical
Tab5/Tab5X revision, exact ABI, memory mapping, or validated panel sequence.
See §15.

### 5.2 Boot routes

| Route | What it proves | What it does not prove | Recommended use |
|---|---|---|---|
| ESP-IDF bootloader + Espressif HAL | Rapid LED/UART bring-up and a reference for clocks/peripherals. | Project ownership of reset, bootloader, or the complete hardware boundary. | Temporary assisted route for early experiments. |
| Project-owned second-stage bootloader | Project control of boot selection, image validation, clocks, caches, PSRAM, and A/B metadata. | Automatic correctness of every peripheral driver. | Required before claiming a fully owned bare-metal route or implementing Stage 6. |

**Recommended decision:** use an assisted route only as a labeled bring-up
harness. Switch to a project-owned bootloader before the ownership and A/B
claims are made.

## 6. Architecture and interface decisions

### 6.1 Layers

1. **Bootloader:** image selection, validation, and handoff.
2. **Reset/HAL:** clocks, stack, caches, memory regions, GPIO, UART, timers.
3. **Kernel:** vectors, traps, scheduler, task contexts, uptime, and reboot.
4. **Platform interface:** `nina_port_*` functions for allocation, time, I/O,
   reset, memory mapping, and cache maintenance.
5. **Bytecode loader/VM:** fixed-width target format, bounded stacks, checked
   jumps, and a reduced builtin table.
6. **Shell/application layer:** C bootstrap first, NINA-78 programs later.
7. **Drivers:** display, input, storage, and future devices.

### 6.2 Bytecode format gate

The current `.nbc` writer is a useful host artifact, but the target needs a
specified interchange format. Before target loading is accepted, specify:

- magic, format version, target ABI identifier, endianness, and alignment;
- fixed-width integer fields and explicit string/name lengths;
- maximum counts and total file size;
- validation of every offset, method range, block range, and relative jump;
- stack-depth and call-depth limits;
- rejection of truncated files and trailing data according to a documented
  policy;
- no host pointers, `size_t` fields, `FILE *`, or native struct dumps in the
  file format;
- a host-side validator used by both the compiler and target loader tests.

Until this gate passes, the project should call the artifact “host `.nbc`
for review,” not “target-ready bytecode.”

### 6.3 Scheduler decision

Use a small kernel scheduler for the first stages:

- a fixed table of task contexts;
- cooperative round-robin with explicit `yield` points;
- per-task stacks owned by the kernel;
- interrupt-safe queue operations and bounded mailboxes/queues;
- a documented rule that a blocking driver call must yield or be nonblocking.

Do not equate this with the hosted actor scheduler. Actor mailboxes, deep
copy, supervision, and GC can be added later only after their target memory
and scheduling semantics are defined.

## 7. Questions raised by the review and their recommended answers

### Q1. What exactly is the target?

**Answer:** the target family is now identified as M5Stack Tab5/ESP32-P4, but
the physical Tab5 versus Tab5X variant and chip/panel revision must still be
named before hardware addresses, clocks, PMP limits, or sizes are frozen.

### Q2. Can the existing `.nbc` files run on the device?

**Answer:** not by assumption. The current format and loader need a portability
and validation audit, including endianness and malformed-input behavior.

### Q3. Can the hosted actor scheduler be reused?

**Answer:** not unchanged. Its OS-thread, `poll`, pthread, and host-I/O
dependencies make it a hosted component. Start with a small kernel scheduler
and define actor semantics separately.

### Q4. Is the arena enough for a long-running shell?

**Answer:** not without an embedded policy. Allocation ownership and checked
sizes are valuable, but region reset/reuse, roots, budgets, and GC or lifetime
rules must be specified for a shell that runs indefinitely.

### Q5. What happens on a 32-bit target?

**Answer:** the HP core is documented as 32-bit RISC-V (RV32IMAFC/Zc or
RV32IMAFCX depending on document revision), and the LP core as RV32IMAC.
`int64_t`, `double`, and host `SpValue` layout still require an exact ABI
report; do not reuse rv64gc assumptions or infer compiler flags from the ISA
name alone.

### Q6. Is UART input a keyboard?

**Answer:** no. It is a serial console. A keyboard/HID driver is a separate
input case with its own queue and driver requirements.

### Q7. What is the security boundary?

**Answer:** a trap/privilege boundary plus hardware-enforced memory rules.
DbC checks are not a security boundary. PMP does not automatically cover DMA
or every bus master.

### Q8. What should the shell commands do?

**Answer:** `help` and `ps` are informational; `reboot` is privileged;
`peek`/`poke` must be privileged or capability-checked. The initial C shell
can expose a minimal privileged table, and the unprivileged NINA-78 shell must
use the ecall gate later.

### Q9. How much flash and RAM will the kernel need?

**Answer:** unknown until the target subset and cross-build exist. Measure the
ELF, map, data/BSS, stacks, queues, and framebuffer separately. Do not use the
Rust 60–150 KB range as a NINA-78 commitment.

### Q10. Should the display use a full framebuffer?

**Answer:** only if the DSI/panel design requires it. Start with a text mode
and a small glyph cache where possible. The ESP-BSP reference uses H=720,
V=1280 with rotation enabled, RGB565 and a 70 MHz DPI setting; validate that
configuration against the physical panel revision. If a framebuffer is required,
place it in a validated PSRAM region and specify cache/DMA maintenance and
optional double buffering.

### Q11. What toolchain is required?

**Answer:** ESP-IDF's Tab5 reference uses the `riscv32-esp-elf-` prefix and
the M5Stack demo recommends ESP-IDF v5.5.7. A cross-compiler and linker for the
exact target, a full `-march`/`-mabi` report, and a host NINA-78 compiler for
`.nbc` generation are still required. Host Apple Silicon/LLVM backends are not
a substitute for a target toolchain.

### Q12. How will correctness be tested without hardware?

**Answer:** use host tests for the loader, VM subset, scheduler model, and
format validator; use hardware-in-the-loop tests for reset, interrupts, UART,
DSI, PMP, and A/B. A host test is not evidence of hardware correctness.

### Q13. When are A/B partitions designed?

**Answer:** after the target image size and bootloader ownership are known.
Slot size must include image, metadata, alignment, and rollback requirements.
The Tab5 product page documents 16 MB flash, but the M5Stack demo's factory
partition table is not an A/B layout; derive a new layout from measurements.

## 8. Staged roadmap with acceptance gates

### Gate 0 — hardware and toolchain manifest

- Complete the hardware manifest in §5.1, including the physical Tab5/Tab5X
  and chip/panel revision.
- Select and document the cross-compiler, linker, ABI, and flash workflow.
- Record the chosen boot route and its ownership boundary.

**Exit criteria:** another engineer can reproduce the target build inputs and
identify the exact board and memory map.

### Stage 0 — prove the bare-metal base

- Build a freestanding image without hosted libc or OS tasks.
- Drive the board LED or backlight using the documented pins.
- Print `hello` over UART/USB-serial with a minimal driver.
- Produce the ELF, linker map, and size report.

**Exit criteria:** LED/backlight and UART are observed on the exact board;
the image can be rebuilt and flashed reproducibly.

### Stage 1 — kernel skeleton

- Install the vector table and a periodic interrupt handler.
- Add a cooperative round-robin scheduler with explicit task contexts and
  stack ownership.
- Define interrupt masking and yield rules.

**Exit criteria:** two tasks alternate deterministically and the periodic
interrupt is observable without a host OS.

### Stage 2 — time and input foundation

- Implement a hardware alarm/SYSTICK equivalent supported by the target.
- Provide `sleep_ms()` and `uptime_ms()` with overflow behavior defined.
- Add UART RX interrupt handling and a bounded input queue.
- Define queue-full and timeout behavior.

**Exit criteria:** uptime advances, sleep/yield works, and serial input is
queued without unbounded allocation.

### Stage 3 — shell and first NINA-78 program

- Start with a C bootstrap shell.
- Add the target-safe bytecode loader and reduced VM.
- Execute a small `.nbc` test program.
- Add `help`, `ps`, `peek`, `poke`, and `reboot` with explicit privilege
  rules; keep `mount` as a stub until a RAM filesystem exists.
- Move shell commands to NINA-78 only after the VM path is stable.

**Exit criteria:** a NINA-78 program runs on the target, the shell responds,
and malformed bytecode is rejected without a crash.

### Stage 4 — display

- Validate the exact panel and MIPI-DSI initialization sequence.
- Add the smallest necessary framebuffer/text renderer.
- Document PSRAM placement, cache maintenance, DMA, and optional double
  buffering.

**Exit criteria:** text and the prompt are visible on the panel, with a
measured memory layout and no unexplained artifacts.

### Stage 5 — privilege and hardening

- Configure PMP regions only where the hardware supports them.
- Define kernel/user rings, the ecall ABI, trap handling, and a dispatch
  table with permission checks.
- Separate DbC assertions from security enforcement.
- Address DMA/bus-master and cache-alias boundaries explicitly.

**Exit criteria:** an unprivileged program cannot modify protected kernel
code/metadata through the defined interface, and prohibited operations fail
closed in negative tests.

### Stage 6 — A/B boot and recovery

- Own the bootloader boundary and define A/B slots, a boot flag, CRC/metadata,
  and rollback policy.
- Derive slot sizes from measured images and flash capacity.
- Test valid A, valid B, corrupt image, interrupted write, and rollback.

**Exit criteria:** the bootloader recovers from the documented failure cases
without bricking the board.

## 9. Memory and size model

### 9.1 Keep four memory categories separate

| Category | Contents | Measurement required |
|---|---|---|
| Flash code/rodata | Bootloader, kernel, VM, drivers, shell, constant data | ELF sections and linker map |
| Internal RAM | `.data`, `.bss`, stacks, queues, VM state | Linker map plus runtime high-water marks |
| PSRAM | Optional framebuffer, large buffers, future filesystem cache | Memory map and allocation audit |
| Storage | A/B images, metadata, future filesystem | Slot-size formula and flash layout |

### 9.2 Component-by-component treatment

| Source component | NINA/OS treatment |
|---|---|
| Second-stage bootloader | Keep as a separately measured component. Use an assisted bootloader only for a labeled bring-up route; own it before Stage 6. |
| esp-hal base + RCC/clock/cache init | Replace with a target reset/HAL layer. Do not carry over the Rust `esp-hal` size or assume its initialization sequence is sufficient. |
| Vector table + trap/interrupt entry | Implement for the confirmed ISA/ABI, with explicit trap and interrupt-safety rules. |
| Cooperative scheduler | Implement a small kernel scheduler with task contexts and stacks; keep it distinct from hosted actors. |
| UART driver + RX queue | Implement a bounded serial console queue with interrupt and overflow behavior. |
| Shell parser + command table | Use a C bootstrap shell first; move commands to NINA-78 after the target VM is stable. |
| MIPI-DSI driver + text renderer | Treat as the largest driver variance; use the exact panel sequence and a text-first renderer. |
| PMP/syscall gate | Implement only after the privilege ABI, hardware regions, and DMA boundaries are defined. |
| A/B partition logic | Implement in the owned bootloader after image sizes and flash layout are measured. |
| NINA-78 mini-VM + values/arena | New target-specific component and likely a major size contributor; measure rather than borrowing the Rust runtime estimate. |

### 9.3 Size estimates and measurements

The source's approximately **60–150 KB** kernel range and its detailed
**80–130 KB** breakdown are Rust/esp-hal estimates. They are not a NINA-78
budget. In particular, the hosted VM dependencies and target word-size helpers
can materially change the result.

Use this measurement template after Stage 0 and again after Stage 3:

| Measurement | Required artifact |
|---|---|
| Bootloader size | Bootloader ELF/map |
| Kernel + mini-VM + shell size | Target ELF/map, separated by section |
| Internal RAM high-water mark | Linker report plus stack/queue accounting |
| Bytecode artifact size | Host-produced `.nbc` and target loader report |
| Framebuffer size | Panel format calculation and PSRAM allocation report |
| A/B layout | `2 * slot_size + metadata + filesystem <= flash_capacity` |

A slot must be at least large enough for the largest supported image plus its
metadata and alignment requirements. Two 256 KB slots are a hypothesis, not a
decision.

### 9.4 Framebuffer calculations

The original source assumed a 720×1280 panel. Vendor sources now list a
1280×720 product display and an ESP-BSP configuration of H=720, V=1280 with
rotation enabled; confirm the physical orientation before using either as a
hardware layout. For the original assumed geometry:

| Format | Bytes per pixel | Exact framebuffer size | Approximate decimal size |
|---|---:|---:|---:|
| RGB565 | 2 | 1,843,200 bytes | 1.8 MB |
| RGB888 | 3 | 2,764,800 bytes | 2.8 MB |
| 32 bpp | 4 | 3,686,400 bytes | 3.7 MB |

If double buffering is required, reserve `2 * framebuffer_size` instead. A
text-mode design can instead use:

```text
text_buffer = rows * columns * cell_size
glyph_cache = glyph_count * glyph_bytes
total_text_memory = text_buffer + glyph_cache
```

The panel's actual geometry and pixel format must be confirmed before these
formulas become a hardware layout.

## 10. Security model

### 10.1 Separate the mechanisms

| Mechanism | Purpose | What it does not provide by itself |
|---|---|---|
| NINA-78 DbC | Check expected API preconditions/postconditions | Hardware privilege enforcement |
| PMP/regions | Restrict physical memory access where supported | DMA/bus-master protection or secure boot |
| `ecall` + dispatch table | Mediate requests from a less-privileged ring | Validation of every driver or shared buffer |
| Secure boot/signature verification | Authenticate boot images | Runtime memory isolation |
| A/B + CRC/rollback | Recover from bad updates | Authentication unless signatures are added |

### 10.2 Minimum privilege rules

- Kernel code and kernel metadata are not writable by the unprivileged ring.
- `peek` and `poke` are privileged or require an explicit capability.
- Every ecall validates argument ranges, object lifetimes, and permissions
  before touching hardware or memory.
- Shared buffers have a documented owner and cache/DMA protocol.
- Failure paths fail closed and produce a diagnosable trap/error.

## 11. Validation matrix

| Area | Host-side checks | Target/hardware checks |
|---|---|---|
| Bytecode format | Truncated, corrupt, oversized, wrong-endian, invalid jump/offset tests | Load known-good and known-bad images from flash/UART |
| VM semantics | Golden tests against hosted NINA-78 for the supported subset | Run the same programs on the target and compare observable output |
| Memory safety | Allocation limits, overflow, stack/call-depth, fault injection | UART queue overflow, OOM, reset during allocation |
| Scheduler | Deterministic round-robin model tests | Interrupt/yield timing and blocking-driver behavior on hardware |
| UART/timer | Queue and timeout unit tests with fake platform | LED/UART/uptime observation on the board |
| Display | Framebuffer size/layout tests with fake panel data | Text/prompt visibility and cache/DMA artifact inspection |
| Security | Dispatch-table permission and malformed-call tests | Attempt prohibited memory access from the unprivileged ring |
| A/B | Metadata/CRC/rollback model tests | Valid A/B, corrupt image, interrupted write, and recovery |

No result in this table is claimed as completed by this document.

## 12. Risk register

| Risk | Impact | Mitigation / decision gate |
|---|---|---|
| Unknown board variant or ISA | Wrong addresses, ABI, drivers, and toolchain | Gate 0 hardware manifest |
| Hosted runtime dependencies | Target image becomes large or cannot link | Extract a feature manifest and `nina_port_*` layer |
| Non-portable `.nbc` format | Corrupt loader, invalid jumps, or unsafe allocations | Format specification and hostile-input tests before Stage 3 |
| 32-bit numeric helpers | Unexpected flash/RAM/performance cost | Measure target ABI and helper code early |
| Long-lived shell memory growth | Device exhaustion or unbounded latency | Bounded regions, explicit lifetime/GC policy, high-water tests |
| Cooperative blocking calls | One driver stalls every task | Nonblocking/yielding driver contract and scheduler tests |
| DSI/framebuffer complexity | Large driver and memory variance | Minimal panel sequence and text-first display gate |
| PMP/DMA misconception | False security claim | Separate memory, DMA, and boot authentication reviews |
| Premature A/B sizing | Wasted flash or unrecoverable updates | Measure image first; test failure cases before deployment |

## 13. Decision gates and next actions

The next implementation action is **Gate 0 plus Stage 0**, not a full kernel:

1. Identify the exact board, ISA/ABI, memory, panel, and toolchain.
2. Choose and label the boot route.
3. Produce a freestanding LED/UART image and its linker map.
4. Define the target bytecode feature manifest and format-validation plan.
5. Only then estimate the NINA-78 mini-VM and shell image from measurements.

Stages 4–6 remain conditional on the earlier gates. In particular, do not start
from the source's Rust size total, assume the hosted actor scheduler is
portable, or claim a secured two-ring OS before negative hardware tests pass.

## 14. Repository references

- [`DISCOVERY.md`](DISCOVERY.md) §52 — the initial NiNa/OS discovery section.
- [`docs/bytecode.md`](docs/bytecode.md) — bytecode and native-backend background.
- [`docs/limitations.md`](docs/limitations.md) — hosted runtime limitations.
- [`src/codegen.h`](src/codegen.h) — bytecode opcodes and pools.
- [`src/bcfile.c`](src/bcfile.c) — current host `.nbc` serialization/loading.
- [`src/bcvm.c`](src/bcvm.c) — current bytecode VM dependencies.
- [`src/value.h`](src/value.h) — tagged value representation.
- [`src/arena.h`](src/arena.h) — allocation ownership and lifetime APIs.
- [`src/scheduler.c`](src/scheduler.c) — hosted scheduler dependencies.
- [`Makefile`](Makefile) — current hosted C17 build and optional backends.

## 15. Tab5 vendor research update

The following official sources were reviewed after the initial roadmap was
written. They improve the hardware manifest but do not constitute a hardware
validation report or close Gate 0 by themselves.

| Area | Recorded vendor information | Remaining gate |
|---|---|---|
| Board/revision | M5Stack distinguishes Tab5 from Tab5X: ESP32-P4 revision `<3.0` is Tab5 and `>=3.0` is Tab5X. The demo lists Tab5 at 360 MHz/PSRAM 200 MHz and Tab5X at 400 MHz/PSRAM 250 MHz. | Identify the physical board and chip/panel revision before freezing clocks, PMP limits, or memory layout. |
| CPU/ABI | HP is documented as RV32IMAFC with Zc/custom extensions, or RV32IMAFCX in TRM v1.0; LP is RV32IMAC. ESP-IDF uses the `riscv32-esp-elf-` prefix. | Produce the exact compiler target, `-march`/`-mabi`, extension flags, and trap ABI report. |
| Memory | Product page documents 16 MB flash and 32 MB PSRAM. TRM documents external flash `0x4000_0000–0x43FF_FFFF` and external RAM `0x4800_0000–0x4BFF_FFFF`, with direct aliases at `0x8000_0000` and `0x8800_0000`. | Record the actual board mapping, PMA/cache behavior, and linker reservations; SoC windows are not a board layout. |
| Pins | Official pin map lists UART0 RXD0=GPIO38/TXD0=GPIO37, PC_RX=GPIO7/PC_TX=GPIO6, I²C SCL=GPIO32/SDA=GPIO31, backlight=GPIO22, touch INT=GPIO23, and DSI clock plus two data lanes. | Select and validate the console UART, clock, baud, and polarity; do not assume a separate LED. |
| Display | Product page lists a 5-inch 1280×720 MIPI-DSI panel with ST7123/ST7121. ESP-BSP specifies H=720, V=1280 with rotation enabled, RGB565, a 70 MHz DPI setting, timings, and an init-command blob. | Confirm panel revision, orientation, and the appropriate ST7123, ST7121, or ILI9881C sequence. |
| Boot | Default SPI Boot uses GPIO35=1/GPIO36=`x1`; ROM loads the second stage into L2MEM. Joint Download supports USB/UART/SPI; Direct Boot requires `0xaedb041d` as the first two words. | Choose and document assisted versus project-owned boot responsibility. |
| PMP/DMA | TRM v1.0 documents up to 32 PMP entries, 128-byte granularity, OFF/TOR/NAPOT, and separate APM/DMA controls; the older datasheet lists 16 regions. | Obtain revision-specific capabilities and test CPU, DMA, and cache-alias boundaries separately. |
| Flash/build | Demo defaults include ESP-IDF 5.5.7, QIO 80 MHz, and 16 MB flash; its factory app partition is 10 MB and is not A/B. | Select the toolchain/flash workflow and derive A/B slots from measured images and actual flash geometry. |

Sources:

- [M5Stack Tab5 product page](https://shop.m5stack.com/products/m5stack-tab5-iot-development-kit-esp32-p4)
- [M5Stack Tab5 documentation](https://docs.m5stack.com/en/products/sku/K145)
- [Tab5 schematics](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/Tab5_Schematics_PDF.pdf)
- [ESP32-P4 datasheet](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/esp32-p4_datasheet_en.pdf)
- [ESP32-P4 Technical Reference Manual](https://www.espressif.com/sites/default/files/documentation/esp32-p4_technical_reference_manual_en.pdf)
- [ESP-BSP Tab5 configuration](https://github.com/espressif/esp-bsp/blob/master/bsp/m5stack_tab5/m5stack_tab5.json)
- [M5Tab5 build guide](https://github.com/m5stack/M5Tab5-UserDemo/blob/main/README.md)

Gate 0 remains open for the physical revision, exact ABI report, board memory
map, panel revision, and hardware validation. The stage plans incorporate
these requirements without claiming target acceptance.
