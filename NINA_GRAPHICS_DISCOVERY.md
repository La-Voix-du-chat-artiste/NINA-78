# NINA-78 graphics discovery — a small `NINA_GFX` core

> **Status:** the hosted headless implementation and the opt-in native macOS
> backend are present behind the seven-call C ABI. Hosted gates and automated
> native runtime gates pass; manual visual/physical-input acceptance remains
> open. Tab5, target bytecode, and hardware acceptance remain separate gated
> work and are not claimed here.
>
> **Naming:** `NINA_GFX_*` is the stable public C platform ABI. `GFX_*` is a
> private namespace for backend helpers. `GFX` is the NINA library/class.
> C types use the `NinaGfx` prefix.
>
> **Dependency boundary:** the core does not require a third-party windowing
> library. The opt-in AppKit/Core Graphics backend supplies hosted native
> window, event, clock, and sleep services; Tab5 still requires its own
> freestanding backend and hardware validation.
>
> **Runtime boundary:** hosted NINA-78 and the reduced NiNa_OS target VM are
> related but not identical. A NINA library that runs on the host is not
> automatically target-safe until the target bytecode and builtin manifest are
> extended.

## 1. Executive recommendation

Replace the call-by-call windowing surface with **seven platform operations**:

1. open a graphics session;
2. close it;
3. present one complete frame;
4. poll one event;
5. read a monotonic nanosecond clock;
6. sleep for a duration;
7. retrieve the last diagnostic.

The earlier 21-call surface is therefore reduced to **7 public platform calls**.
Most of the difference comes from folding resource creation, output geometry,
scaling, clearing, drawing, text-input setup, and teardown into a small number
of session operations. The old call names are not part of the new contract.

The recommended split is:

```text
NINA-78 program
    |
    v
GFX library (pure NINA where practical)
    |
    +-- surfaces and byte storage
    +-- clipping, rectangles, and aspect-ratio geometry
    +-- pixel-format conversion
    +-- glyphs, text layout, and scrolling
    +-- bounded event queue
    +-- frame pacing
    |
    v
thin native adapter (C builtins and explicit value/handle ownership)
    |
    v
NINA_GFX_* public platform ABI (exactly 7 operations)
    |
    +--> headless backend (tests and CI)
    +--> macOS backend (native window/events/timer)
    +--> Tab5 backend (freestanding display/input/timer)
```

`GFX_*` helpers remain inside a backend. They are not an additional public API
and must not become a second set of platform calls hidden from the core.

The implementation order is:

1. **completed:** pure-NINA geometry/drawing/event/pacing logic with `Bytes`;
2. **completed:** headless backend and deterministic golden tests;
3. **completed:** compact byte-buffer and opaque-session hosted adapter;
4. **implemented; automated native gates passed, manual acceptance open:** native macOS backend;
5. **blocked:** Tab5 backend until the existing hardware Gate 0 is satisfied;
6. **pending:** target bytecode/VM integration as a separate compatibility gate.

## 2. What the repository currently provides

The design must start from actual capabilities, not from an assumed general
FFI or a complete embedded runtime.

| Existing asset | Useful property | Limitation relevant to graphics |
|---|---|---|
| Hosted NINA-78 classes and `require` | `lib/gfx.nina` defines classes and is loaded with `require "lib/gfx.nina"` | Ordinary classes expose `new` and instance methods, not general class methods or arbitrary foreign calls |
| Native builtin registry (`src/builtins.c`) | Checked adapter bindings, `Bytes`, `ord`, and `value_type` are implemented | The seven GFX builtins are bindings, not a general FFI or another platform API |
| Resolver builtin allowlist (`src/resolve.c`) | Top-level builtin names, including the graphics adapter and `value_type`, are checked before evaluation | New builtin names must be added consistently; otherwise resolution fails |
| `SpArray` (`src/object.h`) | Indexed, mutable, arena-backed values | An array contains tagged `SpValue` elements, not packed pixels; it is suitable for reference/tests, not a compact production framebuffer |
| `SpVector` (`src/vector.h`) | Contiguous storage | It contains `double` elements and is not a byte or pixel buffer |
| `SpArena` (`src/arena.h`) | Checked, bounded allocation with explicit ownership | Session-owning arenas are pinned against mark-sweep GC; a long-running animation must still reuse its frame buffer |
| `Bytes` / `SpGfxSession` (`src/bytes.*`, `src/gfx.h`) | Fixed-length checked pixels and generation/owner-checked opaque sessions are implemented | Native session pointers never cross into NINA values; serialization is explicitly unsupported |
| NiNa_OS framebuffer (`NiNa_OS/include/ninaos/framebuffer.h`, `NiNa_OS/src/framebuffer.c`) | Checked geometry, caller-provided storage, text drawing, double buffering, and cache-sync hook | The current glyph set and text path are a small reference model, not a complete font or display driver |
| `NinaOsHal` (`NiNa_OS/include/ninaos/platform.h`) | Board services are already isolated behind callbacks | It currently has LED, UART, reset, and cache-sync services, but no display-present, event-poll, monotonic-time, or sleep service |
| Reduced target bytecode (`NiNa_OS/docs/TARGET_BYTECODE.md`) | A small validated target instruction manifest exists | Calls, arrays, classes, and the hosted builtin environment are not in the current target manifest |

Two consequences are non-negotiable:

- **No raw-pointer FFI should be invented implicitly.** A native adapter must
  define how a session handle and a byte buffer cross the NINA value boundary.
- **No target compatibility claim should be made from host execution alone.**
  The current reduced target VM cannot execute this high-level NINA library
  until its feature manifest grows.

## 3. Ownership and naming

| Name | Meaning | Exposure |
|---|---|---|
| `NINA_GFX_*` | Seven stable platform operations | Public C ABI used by the native adapter |
| `GFX_*` | Private backend helpers, fixed queues, scaling, or device glue | Backend implementation only |
| `GFX` | High-level NINA library/class | Loaded with `require`; application code sees NINA values and methods |
| `NinaGfx*` | Fixed-width C configuration, frame, event, info, and status types | Shared ABI definitions |

A single unnamespaced `GFX_*` public symbol set is acceptable inside the small
`NiNa_OS` C kernel if desired, but the hosted runtime should retain the
`NINA_GFX_*` public prefix to avoid collisions with other native modules.

## 4. Reduced public platform ABI

### 4.1 Seven operations

The following is the implemented hosted C header shape, frozen for the
headless milestone. Later backends must preserve it or return `UNSUPPORTED`.

```c
typedef struct NinaGfxSession NinaGfxSession;

NinaGfxStatus NINA_GFX_OPEN(const NinaGfxConfig *config,
                            NinaGfxSession **out_session,
                            NinaGfxInfo *out_info);
NinaGfxStatus NINA_GFX_CLOSE(NinaGfxSession *session);
NinaGfxStatus NINA_GFX_PRESENT(NinaGfxSession *session,
                               const NinaGfxFrame *frame);
NinaGfxStatus NINA_GFX_POLL(NinaGfxSession *session,
                            NinaGfxEvent *out_event);
NinaGfxStatus NINA_GFX_NOW_NS(NinaGfxSession *session,
                              uint64_t *out_ns);
NinaGfxStatus NINA_GFX_SLEEP_NS(NinaGfxSession *session,
                                uint64_t duration_ns);
const char *NINA_GFX_ERROR(void);
```

| Operation | Contract |
|---|---|
| `NINA_GFX_OPEN` | Validate the configuration, create the session and its backend resources, and return the session plus actual logical/output geometry. On failure, return no session and leave the info output unchanged. |
| `NINA_GFX_CLOSE` | Release every resource owned by the session, including backend resources created by `OPEN`. A closed handle must not be reused. Partial `OPEN` failures must clean up internally before returning. |
| `NINA_GFX_PRESENT` | Submit one complete source frame. The core supplies the source bytes, pitch, format, destination rectangle, and letterbox color. The backend copies or consumes the bytes synchronously; it does not retain a borrowed pointer. |
| `NINA_GFX_POLL` | Return at most one pending event without blocking. `NINA_GFX_EVENT_NONE` with `NINA_GFX_OK` means that no event is pending; it is not an error. |
| `NINA_GFX_NOW_NS` | Return a monotonic nanosecond timestamp, never wall-clock time. The backend must provide a usable clock before the session can be used for pacing. |
| `NINA_GFX_SLEEP_NS` | Sleep for the requested duration without busy-waiting. A zero duration returns successfully. The core, not the backend, computes frame deadlines. |
| `NINA_GFX_ERROR` | Return the last diagnostic for the calling runtime/thread, or `NULL` when there is no diagnostic. The returned string remains valid only until the next API call in that context. |

The hosted headless backend uses a mutex-protected 16-slot session table and
a thread-local diagnostic slot. `SpGfxSession` wrappers are generation/owner
checked and their owning arenas are pinned against mark-sweep GC until close
or arena destruction. A future backend must preserve per-context error
state and session affinity; a process-global mutable error string alone would
not be sufficient.

### 4.1.1 Hosted NINA adapter shapes

The seven C operations are bound by seven checked builtins, not exposed as a
general foreign-call mechanism:

| Builtin | NINA value shape |
|---|---|
| `gfx_open(width, height, format, flags, title)` | `[session, info]`, where `info = [width, height, output_width, output_height, format, flags]` |
| `gfx_present(session, bytes, pitch, x, y, w, h, r, g, b, a)` | `true` on success; the `Bytes` length, pitch, format, and destination are checked |
| `gfx_poll(session)` | `nil` or one bounded event array |
| `gfx_now_ns(session)` / `gfx_sleep_ns(session, duration)` | Monotonic timestamp / boolean status |
| `gfx_close(session)` / `gfx_error()` | Boolean status / diagnostic String or `nil` |

Event arrays are `[type]` for quit/close, `[type, width, height]` for resize,
`[type, key, pressed]` for key, `[type, text]` for text, `[type, x, y, buttons]`
for pointer, and `[type, x, y, id, down]` for touch. Type tags are 1 through 7
in that order. RGB565 = `1`, RGBA8888 = `2`; text/headless/double-buffer flags
are `1`/`2`/`4`. The current headless backend accepts only headless and
non-double-buffered configurations.

### 4.2 Shared data shapes

All integer fields use fixed-width types. C pointers are transient call
arguments only; no host pointer, `size_t`, `FILE *`, or native structure layout
is serialized into bytecode.

```c
typedef struct {
    int32_t x;
    int32_t y;
    uint32_t width;
    uint32_t height;
} NinaGfxRect;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} NinaGfxColor;
```

`NinaGfxConfig` contains:

- logical `width` and `height`;
- a pixel `format`;
- flags for text input, headless operation, and optional double buffering;
- an optional NUL-terminated title string.

`NinaGfxInfo` contains:

- the logical dimensions;
- the actual output dimensions in pixels;
- the negotiated format and relevant capability flags.

`NinaGfxFrame` contains:

- a caller-owned byte pointer;
- source `width`, `height`, `pitch`, and `format`;
- the core-computed destination rectangle in output pixels;
- the background/letterbox color.

For the first version, frame geometry and format must match the session. The
NINA core performs any requested conversion before calling `PRESENT`; a backend
must return `NINA_GFX_ERR_UNSUPPORTED` rather than silently approximating an
unsupported format.

`NinaGfxEvent` has a fixed size and a type tag. Initial event types are:

- `NONE`, `QUIT`, `CLOSE`, and `RESIZE`;
- `KEY` and `TEXT` for the serial console;
- reserved `POINTER` and `TOUCH` extensions for later board support.

Resize payloads contain output dimensions. Key payloads use a versioned,
target-independent key encoding. Text payloads use a fixed-size bounded buffer,
not a retained pointer. Pointer and touch payloads, if enabled, contain raw
output coordinates; the NINA core maps them into logical coordinates. Pointer
and touch support is not required for the first serial-console emulator and
must never be fabricated by a backend.

### 4.3 Status and validation rules

The implemented status set is `OK`, `INVALID`, `STATE`, `LIMIT`, `OVERFLOW`,
`UNSUPPORTED`, `IO`, and `OOM`. The following checks are required:

- nonzero logical dimensions and checked `width * height * bytes_per_pixel`;
- `pitch >= width * bytes_per_pixel` and checked `pitch * height`;
- a valid format supported by the negotiated session;
- a destination rectangle inside the current output rectangle;
- a valid open session for every operation except `OPEN` and `ERROR`;
  session-scoped clock calls also prevent ambiguity when multiple backends
  are linked into one runtime;
- bounded event text and bounded queue capacities;
- no out-of-bounds write or use-after-close, including on malformed input.

A device error during presentation is reported, but the API must not promise
that an already-started hardware scanout can be rolled back. The core contract
is “no memory corruption and an explicit error,” not “the previous visible
frame is always restored.”

## 5. How the 21 capabilities fold into seven calls

The reduction is architectural, not a renaming exercise.

| Capability from the earlier surface | New home |
|---|---|
| Subsystem initialization and window/renderer/texture creation | `NINA_GFX_OPEN` |
| Output-size query | `NINA_GFX_OPEN` info plus `RESIZE` events |
| Scale-mode selection | Fixed nearest-neighbor MVP; the NINA core computes the destination rectangle |
| Draw color and renderer clear | `NinaGfxFrame.background` plus core-side clearing |
| Texture upload, texture draw, and final presentation | One `NINA_GFX_PRESENT` call |
| Text-input start and stop | Text-input flag at `OPEN`; cleanup in `CLOSE` |
| Texture/renderer/window destruction and global shutdown | `NINA_GFX_CLOSE`, with last-session cleanup where needed |
| Error retrieval | `NINA_GFX_ERROR` plus status codes |
| Event polling | `NINA_GFX_POLL` |
| Monotonic ticks and sleeping | `NINA_GFX_NOW_NS` and `NINA_GFX_SLEEP_NS` |

No separate public operation remains for creating a renderer, allocating a
texture, selecting a scale mode, clearing a renderer, drawing a texture,
starting text input, or destroying individual backend subobjects.

## 6. Pure-NINA graphics library

### 6.1 Implemented library shape

`lib/gfx.nina` defines `GFX`, `GFXSurface`, `GFXGeometry`, `GFXEventQueue`,
`GFXPacer`, and `GFXFont`. The class decomposition can change without changing
the seven-call platform ABI.

The implemented application-facing lifecycle is:

```text
require "lib/gfx.nina"

screen = GFX.new(720, 1280)
screen.open
screen.clear
screen.text(16, 16, "NiNa/OS", 255, 255, 255, 255)
screen.present(0, 0, 720, 1280)
event = screen.poll()
screen.close()
```

Ordinary NINA classes support `Class.new` and instance methods; there is no
`GFX.open(...)` class method. `open` is an instance operation and returns
`true` on success. The hosted example is `examples/gfx_headless.nina`.

### 6.2 Responsibilities that belong in NINA

| Area | Pure-NINA responsibility |
|---|---|
| Surface model | Logical dimensions, stride, format, clipping, and buffer lifetime |
| Geometry | Rectangle validation, aspect-preserving destination calculation, letterboxing, and coordinate transforms |
| Pixels | Checked byte access, clear/fill/blit, RGB565/RGBA8888 conversion, and explicit byte order |
| Text | Glyph data/cache, ASCII-first rendering, cursor movement, wrapping, and scrolling |
| Events | Bounded queue, coalescing policy, and conversion of backend events into NINA values |
| Pacing | Deadline calculation, monotonic-time queries, remaining-time sleep, and overflow handling |
| Contracts | Preconditions, postconditions, and surface invariants where the target supports them |

The implemented event queue is a bounded FIFO: invalid events return `false`,
a full queue reports `false` from `push`, and no text/quit event is silently
coalesced or discarded. `blit` copies raw bytes and uses a checked temporary
only when source and destination share a `Bytes` buffer, making overlap
deterministic without per-frame allocation for distinct surfaces.

The NINA layer should not contain native window creation, native event
translation, hardware register programming, or direct OS timer calls.

### 6.3 Implemented byte-buffer and session values

`Bytes` is a fixed-length, arena-owned mutable byte buffer with checked
`[]`/`[]=` access and values restricted to `0..255`. `SpGfxSession` is an
opaque, generation/owner-checked value; it does not expose a native pointer.
Both value types use identity equality and refuse incompatible cross-arena
copying. MasgPack serialization is explicitly unsupported for them.

The selected design is therefore **Bytes plus an opaque session value**. Arrays
of integer pixels remain useful only for small reference tests, a global
integer-handle registry was rejected because lifetime and isolation are easy
to get wrong, and raw-pointer foreign calls are rejected. A native optimized
rasterizer may be added later behind the same surface interface without making
the platform ABI larger.

`value_type(value)` is a small runtime introspection helper used by NINA event
validation. It returns stable names such as `array`, `string`, `integer`,
`boolean`, `bytes`, and `gfx_session`; it is not an eighth graphics operation.

## 7. Hosted and target integration

### 7.1 Hosted NINA-78

The hosted path uses a small native adapter, not a complete graphics engine in
C:

1. `Bytes` and opaque session value/ownership rules are implemented;
2. the seven `NINA_GFX_*` operations are implemented by the headless backend;
3. only the required adapter builtins are exposed through `src/builtins.c` and
   the resolver allowlist in `src/resolve.c`;
4. high-level algorithms are loaded from `lib/gfx.nina` with `require`;
5. the C VM is the semantic fallback for bytecode/AOT paths that cannot
   represent a native call.

Contract-bearing `--bytecode` and native requests use the checked AST evaluator
because bytecode does not carry every contract clause. Contracts-off bytecode
exercises the portable algorithms. LLVM graphics-related emission is
suppressed, and AOT falls back conservatively once Bytes/GFX values exist.
Class/method-definition-only required files are emitted statically, making
serialized NBC graphics fixtures independent of the in-memory require AST
registry; executable top-level required files remain outside that gate.
These are hosted execution fallbacks, not target-bytecode compatibility.

The adapter builtins are runtime integration details. They must not become a
second, larger platform API. No native `GFX` pseudo-class is required.

### 7.2 NiNa_OS / Tab5

The target path has an additional gate:

- the current `NBC2` manifest has no calls, arrays, classes, or hosted builtins;
- therefore `lib/gfx.nina` cannot be claimed to run on the target yet;
- the first target implementation can use the existing C framebuffer and a
  freestanding `GFX_*` backend;
- a later target feature manifest must define calls, byte buffers, graphics
  builtins, handles, limits, and error propagation before target NINA source is
  promised to work;
- `NinaOsHal` must be extended, or a separate graphics HAL must be supplied,
  for display presentation, input events, monotonic time, and sleeping.

The existing framebuffer's checked storage and cache-sync model are useful
starting points. They do not prove DSI operation, panel compatibility, cache
coherency, or hardware input support.

## 8. Backend plan

| Backend | `OPEN` / `CLOSE` | `PRESENT` | `POLL` | Clock and sleep | Status |
|---|---|---|---|---|---|
| Headless | Allocate a fake session and report fixed geometry | Validate and record/hash a frame | Return scripted events | Deterministic fake clock | **Implemented and tested** |
| macOS | Create/destroy one native window/session | Convert straight RGBA to premultiplied samples and present synchronously | Translate bounded native window, control-key, text, resize, quit, and close events | Native monotonic clock and checked sleep | **Implemented; automated native checks pass; manual visual/physical observation open** |
| Tab5 | Configure the board display and framebuffer storage | Perform required cache maintenance and display scanout | Translate UART/console and any supported board input | Target timer/alarm | Hardware-gated; no current claim |

The macOS backend uses AppKit and Core Graphics in the single Objective-C unit
`src/gfx_macos.m`, selected by `NINA78_GFX_MACOS=1` with a separate
`build-macos` directory. It is main-thread-only, pumps events in bounded chunks,
and preserves the seven-call ABI. This is different from making the NINA core
depend on a third-party windowing library.

For Tab5, the exact board revision, panel revision, ISA/ABI, memory map,
cache/DMA behavior, and flash/boot workflow remain open in
`NiNa_OS/board/tab5/manifest.md`. A host fake backend is not evidence of
bare-metal operation.

## 9. Behavioral contracts

The hosted C/body checks and NINA clauses implement the following contract
catalog. The detailed executable skeletons and body-only checks are in
`plans/NINA78_GRAPHICS_CODING_PLAN.md` §3; contracts-off mode never disables
native memory and handle validation.

| Interface | Required precondition | Required postcondition / invariant |
|---|---|---|
| `OPEN` | Configuration is non-null; dimensions and flags are valid; requested format is supported | On `OK`, session is non-null and info describes valid geometry; on failure, session is null and no resource leaks |
| `PRESENT` | Session is open; frame pointer, pitch, format, and destination are valid | Frame is consumed synchronously; invalid input causes an error and no out-of-bounds access |
| `POLL` | Session is open and event output is non-null | Event is initialized; `NONE` means no pending event; queue overflow is explicit rather than silent |
| `CLOSE` | Session is a valid open handle | All owned resources are released or an error is reported; the handle cannot be used afterward |
| `NOW_NS` | Session is open and output pointer is valid | Returned time is monotonic within the session's runtime context |
| `SLEEP_NS` | Session is open, duration is representable, and the clock service exists | No busy-wait; zero is an immediate success; the core rechecks its deadline after waking |
| `GFXSurface` | Buffer length, stride, dimensions, and format are consistent | Every drawing operation stays within the surface and preserves the stride/format invariant |
| Event queue | Capacity is fixed and nonzero | Capacity never grows silently; text and quit events are never discarded without an explicit error/policy |

For frame pacing, the core should compute a deadline from the previous deadline,
not from a fresh timestamp after every frame. It should handle a zero frame
interval, timestamp overflow, late frames, and early wakeups explicitly. The ABI
does not promise vertical synchronization.

## 10. Memory and performance boundaries

For a hypothetical 720×1280 logical frame, before any backend padding:

| Format | One frame | Two frames |
|---|---:|---:|
| RGB565, 2 bytes/pixel | 1,843,200 bytes (about 1.76 MiB) | 3,686,400 bytes (about 3.52 MiB) |
| RGBA8888, 4 bytes/pixel | 3,686,400 bytes (about 3.52 MiB) | 7,372,800 bytes (about 7.03 MiB) |

These are arithmetic estimates, not a Tab5 memory-layout acceptance result. The
actual panel orientation, stride, PSRAM placement, cache aliases, and double
buffering must be confirmed by the hardware manifest.

The steady-state design must reuse buffers. Allocating a new NINA array or arena
buffer for every frame would make memory use grow with time and would also make
the tagged-value representation unnecessarily expensive.

## 11. Implementation and acceptance gates

| Gate | Work | Exit evidence |
|---|---|---|
| G0 — ABI freeze | **Completed:** structs, statuses, formats, event/key encoding, ownership, and limits | `src/gfx.h`; exactly seven public platform operations; no host pointers in interchange data |
| G1 — portable core and headless | **Completed:** NINA geometry, drawing, raw blit, text, queue, and pacing with a headless backend | Golden tests for geometry, pixel formats, overlapping blit, malformed events, glyph layout, event overflow, and fake-clock pacing |
| G2 — hosted adapter | **Completed:** compact byte storage, opaque session ownership, and adapter builtins | Hosted build/tests; malformed buffer/handle tests; arena pinning and cleanup; explicit AST fallback |
| G3 — macOS backend | **Automated native runtime checks passed:** window/session lifecycle, events, presentation, timer, resize, overflow, and ordered cleanup | `tests/run_graphics_macos.sh` and `tests/native_gfx_macos.c` pass; manual visual/physical/resize/close observation remains open |
| G4 — Tab5 backend | **Blocked:** freestanding display/input/timer backend after hardware Gate 0 | Reproducible target build, measured memory map, DSI/PSRAM/cache tests, input tests, and hardware observations |
| G5 — target bytecode | **Pending:** target calls/builtin/buffer feature manifest | An explicitly versioned target profile and a host/target compatibility test, or a documented unsupported result |

The main acceptance metric is not “number of lines saved.” It is:

- exactly seven public platform calls;
- no hidden platform calls in the NINA core;
- deterministic headless behavior;
- explicit failure on unsupported formats, events, and target features;
- measured target code/data size before any size claim is made.

## 12. Open questions and risks

| Question | Recommended resolution |
|---|---|
| Which runtime comes first? | Hosted portable/headless and automated macOS native checks are complete; manual macOS acceptance and NiNa_OS remain separate gates |
| What represents pixels and session handles? | Implemented `Bytes` plus generation/owner-checked opaque sessions; no tagged arrays for production pixels |
| Which pixel format and orientation? | Hosted RGB565/RGBA8888 byte order is frozen; Tab5 orientation remains board-manifest work |
| Are pointer and touch required initially? | Event shapes are reserved and validated; the headless backend currently scripts text only |
| How are errors scoped? | Hosted diagnostics are thread-local and the session pool is mutex-protected; define actor/target affinity before new backends |
| Which macOS native backend? | Resolved: single Objective-C AppKit/Core Graphics unit `src/gfx_macos.m`, opt-in `NINA78_GFX_MACOS=1`, seven-call ABI unchanged |
| How does target NINA call native graphics services? | Extend the target bytecode/builtin manifest before claiming target NINA support |
| How much framebuffer memory is available? | Hosted sizes are arithmetic estimates only; reserve and measure Tab5 PSRAM, stride, cache, and double buffering explicitly |
| Is frame pacing versusync? | No; the seven-call ABI provides monotonic timing and sleep only |
| What are the real Tab5 capabilities? | Complete the existing hardware Gate 0 before G4 or any hardware claim |

## 13. Non-claims and next action

This document does not claim manual visual or physical-input observation, a
working Tab5 display driver, a complete NINA runtime on bare metal, target
bytecode compatibility, or hardware security. The implemented result is the
smaller seven-call interface, checked hosted values/adapter, deterministic
headless backend, pure-NINA algorithms, and an opt-in AppKit backend whose
automated native runtime gates pass.

The remaining GFX-05 action is separate manual visual/physical observation;
GFX-06 remains blocked by hardware Gate 0 and GFX-07 requires its own target
feature manifest.
