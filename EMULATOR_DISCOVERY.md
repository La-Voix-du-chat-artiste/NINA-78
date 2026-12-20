# Naive emulator and native-translation discovery — M1 Mac + ESP32-P4

> **Status:** discovery only. No translator, SDL frontend, target image, or
> hardware acceptance is claimed by this document.
>
> **Chip assumption:** the request says “ESP P3”; the existing repository
> target is **ESP32-P4/Tab5**. This document assumes ESP32-P4 and makes chip
> confirmation an E0 gate. If another chip was intended, the ISA and memory
> manifest must be redone.
>
> **Working goal:** generate one validated `NBC2` bytecode profile for macOS
> and ESP32-P4, while providing a **no-QEMU, minimal RV32-to-AArch64 host
> translation path** for M1. Bytecode portability and machine-code translation
> are separate problems.
>
> **Meaning of “naive”:** a small functional interpreter/translator for a
> frozen instruction subset. It does not imply cycle accuracy, complete ISA
> coverage, peripheral fidelity, or a replacement for the target bootloader.

## 1. Executive recommendation

Use three explicit layers instead of treating “same bytecode” and “same
assembly” as one requirement:

1. **Shared bytecode contract:** one versioned, target-safe `NBC2` profile with
   fixed semantics on macOS and ESP32-P4.
2. **Native execution on each host:** use the C VM or a reviewed native backend
   on macOS, and a freestanding RV32 port on ESP32-P4.
3. **M1 target-machine-code path:** decode a defined RV32 subset and execute it
   through a small C interpreter first as the semantic reference. Then implement
   the requested RV32-to-AArch64 assembly/machine code translator for the same
   frozen subset, retaining the C interpreter as fallback.

```text
NBC2 image
    |
    v
bounded validator
    |
    +--> macOS: C VM, or reviewed native backend adapter
    |
    +--> ESP32-P4: freestanding RV32 VM/native RISC-V backend

RV32 ELF or validated instruction stream
    |
    v
RV32 decoder
    |
    +--> naive C interpreter on M1       (recommended first)
    |
    +--> AArch64 assembly/machine code   (requested second stage, subset-limited)
                              |
                              v
                    host memory/trap/peripheral shims
                              |
                              v
                    SDL3 text/pixel presenter (host only)
```

**No QEMU is required for this custom translation path.** QEMU is relevant only
if someone later chooses full SoC emulation instead.

## 2. What “native” means on each path

| Path | Execution meaning | Current repository status |
|---|---|---|
| macOS C VM | Native host execution of the bytecode interpreter | Reduced `NBC2` host model exists; SDL event integration is not implemented |
| macOS AArch64 JIT/AOT | Native ARM machine code for a supported bytecode subset, with fallback | `src/native_arm64.c` translates a hosted `SpBytecode` subset; it is not an NBC2 or RV32 translator |
| ESP32-P4 native | Freestanding RV32 machine code/VM running on the target | Gate 0 and target port remain open; no target image is claimed |
| M1 RV32→ARM translation | RV32 instructions decoded and executed through C or emitted as AArch64 code on M1 | Feasible only for a defined subset; not implemented |
| Full Tab5 SoC emulation | CPU plus boot, memory, interrupts, DSI, flash/PSRAM, PMP/DMA and timing | Separate, substantially larger project |

The existing `src/native_arm64.c` is useful evidence that a small AArch64
emitter with fallback is possible. Its input is the repository's hosted
`SpBytecode`, its value layout is `SpValue`, and its unsupported-opcode path
falls back to the hosted VM. It must not be reused unchanged as an NBC2 or
RISC-V translator.

If “natively” means native machine code rather than interpreting bytecode,
define separate `NBC2`→AArch64 and `NBC2`→RV32 backends. The existing hosted
ARM backend does not satisfy that requirement for `NBC2` without an adapter or
a new backend, and the ESP32-P4 backend remains a target-port task.

## 3. Shared `NBC2` contract for macOS and ESP32-P4

The same bytes can be a portable program only if both sides implement the same
profile. The current `NBC2` document is a good starting point, but its ABI value
is explicitly a model identifier until Gate 0. The following must be frozen
before claiming cross-target execution:

- magic, format version, ABI/profile identifier, flags, and endianness;
- opcode manifest, operand widths, signed relative jumps, and instruction
  boundaries;
- integer-pool signed 64-bit semantics, including overflow and division errors;
- string/local limits, alignment, padding, total file size, and trailing-data
  policy;
- value representation and nil/boolean/string behavior;
- output, error, step-limit, and terminal-failure behavior;
- target memory/stack limits and the host services supplied by `PRINT` or other
  builtins.

A target-specific ABI identifier or profile version may be necessary. Do not
silently accept the current model identifier as proof of ESP32-P4 or macOS
compatibility.

The ESP32-P4 side still needs a freestanding C/RV32 port and the exact compiler
`-march`/`-mabi` report. The macOS side can reuse the C17 host model, but the
existing hosted native ARM backend needs a separate NBC2 adapter or a new
backend.

## 4. No-QEMU RV32-to-AArch64 translation

### 4.1 Recommended implementation order

| Option | Description | Assessment |
|---|---|---|
| **Naive C interpreter** | Decode each RV32 instruction and perform checked C operations on M1 | **Recommended first:** simplest to validate, no assembler or JIT W^X problem |
| **RV32→AArch64 assembly translator** | Decode RV32 and emit AArch64 assembly or machine code | **Requested second stage:** required for the ARM assembly path, after the C model passes; requires register, relocation, cache, and code-memory design |
| Assembly-text regex translator | Translate RISC-V assembly text directly with pattern replacements | **Reject:** misses encodings, relocations, labels, compressed instructions, and semantics |

For the assembly route, prefer a validated RV32 ELF file or a compiler
instruction stream as input. If assembly text is mandatory, first specify a
real parser, symbol/relocation model, and instruction decoder; do not translate
it with textual substitutions.

### 4.2 Initial instruction subset

Start with a deliberately small profile, for example **RV32IM user-mode
arithmetic/control flow**, and reject everything else explicitly.

| Area | Initial policy |
|---|---|
| RV32I base | Registers, PC, LUI/AUIPC, JAL/JALR, branches, loads/stores, and base arithmetic with exact 32-bit behavior |
| M extension | Multiplication/division with RISC-V-defined divide-by-zero and signed-overflow results; never rely on C signed-overflow UB |
| A extension | Exclude initially, or define a single-threaded/host-lock model and ordering rules |
| F extension | Exclude initially; floating-point NaN, rounding, and exception semantics need a separate contract |
| C compressed instructions | Exclude initially or implement 16-bit decoding and target validation; do not silently skip them |
| Privileged/PMP/custom X instructions | Host trap/error hooks or explicit unsupported errors; no assumed AArch64 equivalent |

The ESP32-P4 manifest currently mentions RV32IMAFC/Zc or RV32IMAFCX and an
RV32IMAC LP core, depending on document revision. Therefore the translator's
subset and the target compiler flags must be reconciled. In particular, a
compiler that emits compressed or custom instructions cannot be accepted by an
RV32IM-only translator without an explicit extension plan.

### 4.3 Semantic and memory rules

- **Registers:** use an explicit guest register file/context. Do not assume a
  one-to-one mapping from RV32 `x0`–`x31` to AArch64 `x0`–`x30`; preserve the
  hard-wired zero register, PC, condition results, and host calling convention.
- **32-bit semantics:** mask/wrap results exactly as RV32 requires. Implement
  signed division corner cases explicitly rather than executing C `/` on
  overflowing operands. For signed RV32 `DIV`, division by zero produces
  quotient `-1`; `INT32_MIN / -1` produces quotient `INT32_MIN` and remainder
  `0`. For `REM`, division by zero produces the dividend and the overflow case
  produces `0`. Unsigned variants have their own specified rules.
- **Memory:** keep guest memory in a bounded host arena or reviewed mapping.
  Check every guest address, alignment rule, endianness conversion, and offset;
  never dereference a raw guest pointer as a host pointer.
- **MMIO and peripherals:** route UART, timer, display, flash, and other devices
  through host callbacks or a documented fake-device model. SDL is only a host
  presentation device.
- **Traps/interrupts:** translate them into host events or controlled errors.
  AArch64 exceptions are not automatically equivalent to RISC-V traps/PMP.
- **Fallback:** an unsupported instruction or peripheral must produce a
  controlled unsupported/trap result or fall back to the reviewed C interpreter.
  It must never execute an approximation silently.

### 4.4 Conceptual lowering examples

These are semantic examples, not a complete encoder specification:

| RV32 operation | Conceptual AArch64 lowering |
|---|---|
| `LUI` / `AUIPC` | Materialize the 32-bit immediate/PC-relative value with wide-immediate or add sequences; preserve RV32 wrapping |
| `ADDI` / `ADD` / `SUB` | Use 32-bit AArch64 arithmetic where the immediate/form fits; otherwise materialize operands and mask the result |
| Conditional branches | Compare the guest registers, then use the correct signed or unsigned AArch64 condition and a checked PC-relative fixup |
| `JAL` / `JALR` (32-bit forms) | For the initial non-compressed profile, compute link `PC + 4` and the target explicitly; do not blindly use the host link register |
| Loads / stores | Use checked guest-memory helpers or correctly extended AArch64 accesses; preserve alignment and little-endian rules |
| `MUL` / `DIV` / `REM` | Use wide/32-bit arithmetic as appropriate, but guard RISC-V division corner cases in helper code |
| Compressed instructions | Decode to the equivalent base operation or reject them; never treat a 16-bit word as a 32-bit instruction |

### 4.5 If emitting AArch64 assembly or machine code

- Use a reviewed assembler/compiler path for AArch64; keep instruction encodings
  and branch fixups tested independently.
- Define guest-to-host memory and register contexts before emitting code.
- Handle symbols, relocations, branch range limits, and code-cache invalidation.
- If generating executable memory at runtime on macOS, design the W^X/JIT path
  explicitly. The existing `src/native_arm64.c` uses `MAP_JIT` and
  `pthread_jit_write_protect_np()`; that is a platform-specific requirement,
  not a detail to copy blindly.
- Prefer emitting C or using the C interpreter until golden tests prove the
  assembly path. Assembly output is a later correctness milestone, not the
  first one.

### 4.6 Historical attached `riscv2arm.adb` review

The attached 925-line Ada program is a historical **RV64IMAFD GNU-as/Linux
assembly-text → macOS ARM64 assembly** translator. It includes register
mapping, a small instruction emitter, Linux-to-macOS syscall shims, and a
hard-coded Mandelbrot/PPM output path. It is **not** an RV32 emulator, an ELF
loader, or a drop-in implementation of the NiNa/OS goal. It was reviewed
statically, not compiled or adopted as a working component.

Useful ideas to preserve:

- an explicit register-mapping table and small instruction emitter;
- separation of translated code from host OS services;
- fallback/error reporting for unsupported mnemonics.

Required corrections before any reuse:

| Finding in the attachment | Why it matters for NiNa/OS |
|---|---|
| RV64IMAFD Linux input versus the ESP32-P4 RV32 target | Word width, ABI, compressed/custom instructions, memory map, and privilege model differ |
| Assembly text parsing rather than validated ELF/instruction input | Relocations, symbols, data layout, and malformed-input handling are not a complete loader |
| `gp`/`tp` mappings collide with `s8`/`s9`; FP `ft*` handling is incomplete | The claimed near-one-to-one ABI mapping is not safe as written |
| Signed loads do not distinguish sign- versus zero-extension; `div`/`divu` lack RISC-V corner-case guards | Direct AArch64 load/divide instructions do not preserve RISC-V semantics |
| `jal`/`jalr` use `bl`/`blr` without general destination-link handling | Non-`ra` link registers and immediate/target forms are not translated correctly |
| FP `fneg`/`fabs` emit integer mnemonics and unordered FP comparisons are not fully handled | Floating-point output and NaN behavior require separate tests |
| Hard-coded Mandelbrot/PPM output and Linux/macOS syscall shims | This is a specific demo, not a generic framebuffer/SDL or bare-metal device model |
| Output is created before translation and can remain partial on failure | A translator needs checked, atomic output and cleanup |

The attachment is therefore a useful historical proof of concept, not source
to copy into E2/E3. The new decoder, memory model, ABI map, and golden tests
must be reviewed independently.

## 5. SDL3-only Tab5 screen emulator API manifest

SDL3 is the only presentation dependency. The following is the complete
function set planned for the Tab5 screen emulator **with serial console input**.
All window, renderer, texture, and event calls are made on the main thread.
No compatibility API is needed.

### 5.1 Functions to call

| Function | Purpose in the Tab5 emulator |
|---|---|
| `SDL_Init(SDL_INIT_VIDEO)` | Initialize video; video also initializes the event subsystem |
| `SDL_CreateWindow(...)` | Create the visible, high-pixel-density Tab5 window |
| `SDL_CreateRenderer(window, NULL)` | Create the default SDL3 renderer |
| `SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, guest_w, guest_h)` | Allocate the guest framebuffer texture |
| `SDL_SetTextureScaleMode(texture, SDL_SCALEMODE_NEAREST)` | Keep pixels sharp during scaling |
| `SDL_GetRenderOutputSize(renderer, &w, &h)` | Get true output pixels for Retina and aspect-ratio calculations |
| `SDL_SetRenderDrawColor(renderer, r, g, b, a)` | Select the letterbox/background color |
| `SDL_UpdateTexture(texture, NULL, pixels, pitch)` | Upload the converted guest pixel buffer |
| `SDL_RenderClear(renderer)` | Clear the output, including letterbox areas |
| `SDL_RenderTexture(renderer, texture, NULL, &dst)` | Draw the complete guest texture into the computed destination rectangle |
| `SDL_RenderPresent(renderer)` | Present the completed frame |
| `SDL_PollEvent(&event)` | Nonblocking quit, window, keyboard, text, pointer, and touch events |
| `SDL_StartTextInput(window)` | Enable text input for the serial console |
| `SDL_GetTicksNS()` | Read the monotonic clock for frame pacing |
| `SDL_DelayNS(ns)` | Sleep for the remaining frame interval without busy-waiting |
| `SDL_GetError()` | Report the SDL diagnostic after a failed call |
| `SDL_StopTextInput(window)` | Disable text input during ordered cleanup, if it was started |
| `SDL_DestroyTexture(texture)` | Destroy the texture during cleanup |
| `SDL_DestroyRenderer(renderer)` | Destroy the renderer before its window |
| `SDL_DestroyWindow(window)` | Destroy the window during cleanup |
| `SDL_Quit()` | Shut down SDL, including after partial initialization |

`SDL_GetRenderOutputSize()` is the geometry query used by this design: it returns
true output pixels rather than relying on logical window dimensions. The baseline
does not need display-mode enumeration, a window-surface API, a render-target API,
or a blocking event wait.

### 5.2 Constants and event payloads used with those functions

- Initialization/window flags: `SDL_INIT_VIDEO`,
  `SDL_WINDOW_HIGH_PIXEL_DENSITY`, and optionally `SDL_WINDOW_RESIZABLE`.
  `SDL_WINDOW_HIDDEN` is only a headless-test flag; it does not require another
  function call.
- Texture constants: `SDL_PIXELFORMAT_ARGB8888`,
  `SDL_TEXTUREACCESS_STREAMING`, and `SDL_SCALEMODE_NEAREST`.
- Geometry types: `SDL_Rect` for texture-update rectangles and `SDL_FRect` for
  the aspect-preserving destination rectangle.
- Core events: `SDL_EVENT_QUIT`, `SDL_EVENT_WINDOW_CLOSE_REQUESTED`,
  `SDL_EVENT_WINDOW_RESIZED`, `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED`,
  `SDL_EVENT_KEY_DOWN`, `SDL_EVENT_KEY_UP`, and `SDL_EVENT_TEXT_INPUT`.
- If pointer/touch input is enabled, consume `SDL_EVENT_MOUSE_MOTION`,
  `SDL_EVENT_MOUSE_BUTTON_DOWN`, `SDL_EVENT_MOUSE_BUTTON_UP`,
  `SDL_EVENT_MOUSE_WHEEL`, `SDL_EVENT_FINGER_DOWN`, `SDL_EVENT_FINGER_UP`,
  `SDL_EVENT_FINGER_MOTION`, and `SDL_EVENT_FINGER_CANCELED` through the same
  `SDL_PollEvent()` call; no additional mouse-state or touch-state function is
  required.
- Event payloads are read from `SDL_Event`: `key`, `text`, `window`, `motion`,
  `button`, `wheel`, and `tfinger` as appropriate.

### 5.3 Call order and failure policy

```text
SDL_Init
SDL_CreateWindow
SDL_CreateRenderer
SDL_CreateTexture
SDL_SetTextureScaleMode
SDL_StartTextInput (console builds)

loop:
    drain SDL_PollEvent events
    on startup/resize: SDL_GetRenderOutputSize
    convert guest pixels with checked size/stride arithmetic
    SDL_UpdateTexture
    SDL_SetRenderDrawColor
    SDL_RenderClear
    SDL_RenderTexture
    SDL_RenderPresent
    SDL_GetTicksNS / SDL_DelayNS for the next frame

cleanup:
    SDL_StopTextInput if started
    SDL_DestroyTexture
    SDL_DestroyRenderer
    SDL_DestroyWindow
    SDL_Quit
```

Check every pointer/bool return and call `SDL_GetError()` on failure. Check
`width * height * bytes_per_pixel` and ensure the pitch fits the API's `int`
parameter. Destroy only non-NULL objects, in the reverse order shown, and call
`SDL_Quit()` even after partial initialization. Do not silently continue with a
partially initialized renderer or texture.

### Local M1 evidence

- Apple clang 21.0.0, target `arm64-apple-darwin27.2.0`.
- SDL3 3.4.18 from `/opt/homebrew`: complete §5.1 function-manifest dummy-video
  **PASS** (initialization, rendering, events, timing, text input, and cleanup).
- QEMU `qemu-system-riscv64` 11.1.4 is installed, but its `-machine help` output
  listed no ESP machine entries.

These are host toolchain checks only. They do not prove a visible Retina window,
input latency, target bytecode compatibility, or RISC-V translation correctness.
Use one SDL3 prefix and verify it with `pkg-config`, `file`, and `otool -L`.
This interactive zsh does not split unquoted variable substitutions by default;
use a Makefile or POSIX shell for `pkg-config` flags, or pass explicit flags.

## 6. Proposed stages and acceptance gates

### E0 — target and translation manifest

- [ ] Confirm ESP32-P4 versus the “ESP P3” wording and the physical board revision.
- [ ] Record the exact HP/LP ISA, `-march`/`-mabi`, compressed/custom extensions,
      privilege model, and memory map.
- [ ] Freeze the shared `NBC2` profile and ABI identifier.
- [ ] Freeze the initial RV32 translation subset and input format (ELF or validated
      instruction stream).
- [ ] Select SDL3 and record one SDL3 prefix and reproducible build flags.

**Exit:** macOS, ESP32-P4, and M1 translation have separate, reviewable contracts.

### E1 — shared headless bytecode core

- [ ] Reuse or wrap `nbc2_validate()` and the reduced VM behind a host API.
- [ ] Add an incremental execution/slice interface if the SDL loop needs it.
- [ ] Run golden and malformed-image tests without SDL.
- [ ] Specify the freestanding ESP32-P4 port and its target ABI checks.

**Exit:** the same validated profile has headless macOS evidence and a reviewed
ESP32-P4 port plan; no cross-target claim is made without target tests.

### E2 — naive RV32-to-C interpreter on M1

- [ ] Implement the frozen RV32 subset with checked guest memory and register state.
- [ ] Implement RISC-V division corner cases and branch/jump semantics explicitly.
- [ ] Add host hooks for console, timer, display, traps, and unsupported devices.
- [ ] Reject unsupported instructions and malformed input without crashing.

**Exit:** instruction-level golden tests and differential tests against an
independent C model pass on M1, with no QEMU runtime dependency.

### E3 — requested RV32-to-AArch64 assembly translator

- [ ] Emit AArch64 for the same frozen subset and validate every encoding/fixup.
- [ ] Preserve guest memory, register, trap, and fallback semantics.
- [ ] Review assembler, code-cache, and macOS JIT/W^X requirements.
- [ ] Compare translated output with the C interpreter on every golden program.

**Exit:** the assembly path is equivalent on the supported subset and the C
interpreter remains the reviewed fallback. If equivalence is not proven, E3 is
not complete and the ARM assembly path must not be claimed.

### E4 — SDL3 presenter and events

- [ ] Create the visible high-pixel-density window/renderer/streaming texture using
      the §5.1 function manifest and checked pixel upload.
- [ ] Pass dummy-video and pixel-format/stride tests.
- [ ] Add bounded input, quit, frame pacing, and cleanup on partial initialization.
- [ ] Test a visible Retina window and sustained redraw on the physical M1 display.

**Exit:** the host presenter works with both the C VM and the reviewed RV32 path.

### E5 — cross-target and differential validation

- [ ] Run the same `NBC2` golden programs on macOS and the ESP32-P4 target port.
- [ ] Run the RV32 translation golden suite on M1 and compare observable results.
- [ ] Test malformed images, unsupported instructions, memory faults, traps, and
      peripheral failures.
- [ ] Save target compiler flags, ELF/map reports, and test evidence.

**Exit:** shared-bytecode and translation claims are supported by actual target
or host evidence, not by format inspection alone.

### E6 — optional full Tab5 SoC route

- [ ] Obtain a supported machine model or approve a separate custom SoC emulator.
- [ ] Define boot, memory, interrupts, UART, DSI, flash/PSRAM, PMP/DMA, and timing.
- [ ] Do not treat the generic RISC-V `virt` machine or the M1 instruction
      translator as proof of full Tab5 compatibility.

**Exit:** a separate target manifest and hardware/emulator acceptance report.
This is outside the naive SDL frontend and the minimal RV32 translator.

## 7. Build notes

A direct SDL3 compile/link smoke test on this M1 host used the equivalent of:

```sh
cc -std=c17 -O2 -Wall -Wextra -Werror \
  -I/opt/homebrew/include emulator.c -o emulator \
  -L/opt/homebrew/lib -lSDL3
```

For a portable Makefile/POSIX-shell build, select one prefix:

```sh
export PKG_CONFIG_PATH=/opt/homebrew/lib/pkgconfig
pkg-config --cflags sdl3
pkg-config --libs sdl3
```

On another M1 Mac, install SDL3 and `pkg-config` with Homebrew (for example,
`brew install sdl3 pkg-config`) rather than assuming they are present. Use only
the selected SDL3 prefix and its matching flags.

## 8. Test strategy

- **Shared bytecode:** valid programs, every reduced opcode, malformed/truncated
  images, invalid jumps, stack/step limits, and terminal runtime errors.
- **RV32 instruction tests:** each supported instruction, register zero, PC
  relative branches, unaligned/checked memory access, signed division corner
  cases, and unsupported encodings.
- **Differential tests:** compare the C interpreter and optional AArch64 output
  against an independent model on the same instruction stream; no QEMU runtime
  dependency is required.
- **Host integration:** MMIO/fake-device tests, trap injection, input overflow,
  and long-running guest/event-loop tests.
- **Renderer tests:** RGB565-to-ARGB conversion, pitch/stride overflow, repeated
  uploads, and cleanup after partial initialization.
- **Physical targets:** macOS visible window/Retina/input tests and ESP32-P4
  native UART/timer/display/trap tests remain separate acceptance activities.
- **Sanitizers:** ASan/UBSan for host-side decoder, memory, and event-loop code.

## 9. QEMU is not the translation dependency

QEMU's official RISC-V documentation says to select a board with `-machine` and
check `qemu-system-riscv64 -machine help` for supported models. The installed
QEMU 11.1.4 output contained no ESP machine entries, and the fetched RISC-V
target page did not establish ESP32-P4/Tab5 support.

That observation does **not** block the proposed custom RV32-to-AArch64 path:
the translator executes a defined instruction subset directly on M1 and uses
host shims for memory and devices. It does block any claim that the installed
QEMU can boot a full Tab5 image. Full SoC emulation remains E6, not a hidden
dependency of E2/E3.

## 10. Open questions

1. Does “ESP P3” mean ESP32-P4, or another chip? The document currently assumes
   ESP32-P4 from the existing Tab5 manifest.
2. Is the required input shared `NBC2`, RV32 ELF, RV32 assembly text, or a
   compiler instruction stream? ELF/validated instruction streams are preferred.
3. Which RV32 extensions must the first translator support: RV32I, RV32IM, or
   also A/F/C/custom instructions?
4. Is the required ARM output assembly text or AArch64 machine code? The request
   makes assembly output a required second-stage path; the C interpreter is the
   semantic reference and fallback, not a substitute claim of ARM translation.
5. What memory, MMIO, trap, and peripheral behavior must the host model reproduce?
6. What logical display size, pixel format, input, and frame-rate policy is needed
   for the first SDL demo?

## 11. References

- [RISC-V specifications index](https://www.riscv.org/technical/specifications/)
- [ARM ARM / AArch64 documentation landing](https://developer.arm.com/documentation/ddi0602/latest/)
- [SDL3 wiki](https://wiki.libsdl.org/SDL3/FrontPage)
- [SDL3 renderer API](https://wiki.libsdl.org/SDL3/SDL_CreateRenderer)
- [SDL3 texture update API](https://wiki.libsdl.org/SDL3/SDL_UpdateTexture)
- [SDL3 render-texture API](https://wiki.libsdl.org/SDL3/SDL_RenderTexture)
- [SDL3 event polling API](https://wiki.libsdl.org/SDL3/SDL_PollEvent)
- [Homebrew SDL3 formula](https://formulae.brew.sh/formula/sdl3)
- [QEMU RISC-V target documentation](https://www.qemu.org/docs/master/system/target-riscv.html)
- Repository: `src/native_arm64.c`, `NiNa_OS/docs/TARGET_BYTECODE.md`,
  `NiNa_OS/board/tab5/manifest.md`, and `NiNa_OS/src/framebuffer.c`.
- Attached historical `riscv2arm.adb`: statically reviewed as design input;
  not compiled, imported, or validated as a working translator.

## 12. Explicit non-claims

- No RV32-to-AArch64 translator or SDL frontend has been implemented by this
  discovery.
- Shared `NBC2` execution on macOS and ESP32-P4 is a goal requiring the E0/E1
  profile and target evidence, not a presently verified fact.
- No full ESP32-P4/Tab5 boot, DSI, PMP, flash, peripheral, or cycle-accurate
  emulation is claimed.
- No QEMU dependency is introduced by the custom translation proposal.
- The successful dummy-video smoke tests are host toolchain evidence only.
