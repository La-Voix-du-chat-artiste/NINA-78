# GFX-05 / PONG-04 native macOS discovery

> **Status:** the native backend and bounded Pong entrypoint are implemented.
> The native synthetic harness, native GFX smoke, bounded native Pong, and
> both macOS acceptance scripts pass. Hosted gates remain green. Manual
> visual, physical-keyboard, resize, and close observation is still pending;
> no manual observation is claimed.
>
> **Implemented baseline:** hosted headless GFX-00 through GFX-04 and PONG-00
> through PONG-03 are present and have passing hosted acceptance gates.
>
> **Remaining acceptance:** record separate manual visual/physical-input,
> resize, and close observations; the automated native gates are green.
>
> **Public boundary:** the seven `NINA_GFX_*` operations in `src/gfx.h` are
> frozen. Private backend helpers and test hooks are not additional public
> platform operations. No generic foreign-call API or raw-pointer exposure to
> NINA is permitted.

## 1. Current implementation and remaining evidence

Hosted tests prove the portable core; native runtime evidence is tracked
separately from manual observation:

| Current asset | Observed state | Consequence for the remaining work |
|---|---|---|
| `src/gfx.c` | Shared validation and guarded native dispatch exist; the default build still rejects non-headless requests | A default build cannot silently fall back to a fake native session |
| `src/gfx.h` | Seven public operations and fixed event/frame shapes are defined | The native backend implements this ABI, not a parallel API |
| `src/gfx_backend.h` / `src/gfx_macos.m` | Private session layout and the single Objective-C AppKit backend are present | Compile/link and native synthetic runtime checks pass; manual visual observation remains separate |
| `src/gfx_internal.h` | Headless statistics and arena cleanup are private | Native synthetic tests use a private hook, not a NINA builtin |
| `lib/gfx.nina` | Surface, queue, geometry, font, pacing, native open, and resize propagation exist | Portable algorithms are reused by the native entrypoint |
| `lib/pong.nina` | Pure model, input validation, and renderer exist | Physics and rendering rules remain unchanged by the native backend |
| `examples/pong.nina` | Fixed 160×120 headless script with a hard frame bound | It remains the hosted deterministic acceptance program |
| `examples/pong_native.nina` | Native entrypoint with interactive and `--bounded N` modes | AST/bytecode compilation and bounded native execution pass |
| `tests/native_gfx_macos.c` | Private synthetic lifecycle/overflow harness | Native execution passes |
| `tests/run_graphics_macos.sh` / `tests/run_pong_macos.sh` | Native acceptance commands exist | Both automated gates pass; explicit skip status `77` remains available |
| `tests/run_golden_native.sh` | Exercises `--native-arm64` bytecode fallback | This is not a macOS window, presentation, or physical-keyboard test |

The remaining blocker is manual visual/physical observation, not a missing
implementation unit or automated native gate. A successful hosted run must
never be relabeled as GFX-05 or PONG-04 evidence; likewise, automated native
checks do not substitute for manual observation.

## 2. Objective and scope

Implement a small, reviewable native macOS backend behind the existing ABI,
then run the existing Pong model and renderer in a real native window.

The first native profile should be deliberately small:

- one native window and one session at a time for the initial Pong profile;
- RGBA8888 source frames, with RGB565 and double buffering explicitly
  `UNSUPPORTED` until separately implemented and tested;
- nonblocking key, text, resize, quit, and close events;
- monotonic nanosecond time and checked sleep;
- synchronous frame consumption with no borrowed pixel-pointer retention;
- ordered cleanup and explicit partial-initialization failure handling;
- a bounded automated test mode plus a separately observed physical-keyboard
  and visual smoke test.

Out of scope for this discovery's first implementation pass:

- Tab5, ESP32-P4, DSI, PSRAM, PMP, target bytecode, or bare-metal claims;
- audio, networking, two-player input, image assets, or a general windowing
  framework;
- a new public graphics operation, generic foreign call, or raw pointer API;
- a versusync guarantee. Vsync, if observed, is recorded separately and is not
  a Pong contract dependency.

## 3. Recommended architecture

```text
NINA application
    |
    v
lib/gfx.nina (portable surface, geometry, queue, font, pacing)
    |
    v
checked NINA adapter builtins
    |
    v
seven NINA_GFX_* public C operations
    |
    +--> shared validation / opaque session ownership
    |
    +--> private backend dispatch
           +--> headless backend (existing hosted tests)
           +--> macOS backend (window, events, native presentation)
```

The public functions remain the only platform entry points. A private backend
interface may be added inside the runtime, but it must not become a second
namespaced public API or a new NINA builtin.

### 3.1 Implemented implementation units

AppKit is an Objective-C API. The reviewed implementation uses one Objective-C
unit rather than an unneeded C/Objective-C split:

```text
src/gfx.h                    frozen public ABI; no shape changes
src/gfx.c                    shared validation, session ownership, dispatch
src/gfx_backend.h            private backend interface; not a public API
src/gfx_macos.m              Objective-C AppKit window/event/render backend
tests/native_gfx_macos.c     private synthetic lifecycle/overflow harness
Makefile                     optional native build and framework linkage
```

There is no `src/gfx_macos.c` or `src/gfx_macos_appkit.m` in the implementation.
The single `.m` file is intentional: it contains the AppKit classes, private
state pool, event queue, presentation copy, clock, and sleep implementation.
The private test hook is declared only in `gfx_backend.h` and is not a NINA
builtin or an additional public platform operation.

### 3.2 Build selection

The default hosted build must remain headless and must continue to pass all
existing tests. A separate opt-in native build should:

1. select the macOS backend explicitly;
2. compile the Objective-C implementation unit;
3. link the selected Apple frameworks;
4. use a separate build directory so hosted and native artifacts cannot be
   confused;
5. record the selected backend, minimum macOS version, compiler flags, and
   framework versions in the build/review documentation.

The implemented opt-in is `NINA78_GFX_MACOS=1` with a separate build directory:

```sh
make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos -j2 \
  build-macos/NINA-78 build-macos/native_gfx_macos
```

This compiles and links the runtime, AppKit backend, and private synthetic
harness. The default build remains headless. Automated native execution and
window smoke pass; manual visual and physical-input acceptance remains a
separate gate, and compile/link success alone is not a window observation.

## 4. Native ABI and body contracts

The existing C contracts remain normative. The native backend must preserve
these behaviors:

| Operation | Native requirement |
|---|---|
| `NINA_GFX_OPEN` | Validate the complete configuration, create the window/session resources, return actual output geometry, and clean up every partial resource on failure. `*out_session` must be `NULL` and `out_info` unchanged on failure. |
| `NINA_GFX_CLOSE` | Release the window, view, event observers, queues, and other session-owned resources; invalidate the handle; reject double close and use-after-close. |
| `NINA_GFX_PRESENT` | Validate the complete frame, copy or consume it synchronously, and never retain the caller's `Bytes` pointer after return. The session remains open after an ordinary error. |
| `NINA_GFX_POLL` | Return at most one event without blocking. `NONE` with `OK` means empty; every returned payload is initialized, bounded, and consumed exactly once. |
| `NINA_GFX_NOW_NS` | Return a monotonic nanosecond timestamp, never wall-clock time, and preserve monotonicity relative to the session's previous timestamp. |
| `NINA_GFX_SLEEP_NS` | Perform checked duration/deadline arithmetic and sleep without busy-waiting. Zero duration succeeds immediately; inability to guarantee elapsed time is an error. |
| `NINA_GFX_ERROR` | Return the calling context's bounded diagnostic or `NULL`; its lifetime ends at the next API call in that context. |

A failed call sets a diagnostic and a successful call clears it according to
the existing contract. Native callbacks must not introduce unsynchronized
process-global error state.

### 4.1 Frame ownership and formats

The NINA `Bytes` buffer remains the source of the frame. The native backend
converts straight RGBA samples to premultiplied samples and copies them into
a Core Graphics bitmap context with explicit
`kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big` layout before
`PRESENT` returns.
The pixel buffer is reused; each present creates a new CGImage/NSImage
wrapper, releases the previous wrapper, and never retains the NINA arena
pointer. The backend must not keep a pointer into the NINA arena.

For the initial profile:

- RGBA8888 channel order, alpha handling, source pitch, and destination
  rectangle must be tested explicitly;
- Retina/backing-scale conversion must use checked arithmetic and must report
  output dimensions in pixels;
- RGB565 and double buffering return `UNSUPPORTED` rather than silently
  approximating a format or presentation mode;
- aspect-ratio policy remains in the portable core. The backend consumes the
  core-computed destination and background color and performs only required
  native copy/scale work.

### 4.2 Events and physical input

The backend must translate native events into the existing fixed shapes:

| Native source | Public event | Required rule |
|---|---|---|
| Window close request | `NINA_GFX_EVENT_CLOSE` / `[2]` | Do not confuse it with a gameplay key |
| Application quit | `NINA_GFX_EVENT_QUIT` / `[1]` | Preserve it; never silently drop it on queue overflow |
| Window resize | `NINA_GFX_EVENT_RESIZE` / `[3, width, height]` | Dimensions are output pixels, including backing scale |
| Key down/up | `NINA_GFX_EVENT_KEY` / `[4, key, pressed]` | Use the stable Pong key encoding and define repeat behavior |
| Text input | `NINA_GFX_EVENT_TEXT` / `[5, text]` | Bound the payload; do not retain a native string pointer |

The initial Pong key table remains:

| Action | Key value |
|---|---:|
| up / `w` | 119 |
| down / `s` | 115 |
| start or reset / space | 32 |
| pause or resume / `p` | 112 |
| quit / `q` | 113 |

The initial AppKit profile emits gameplay key events only for these five
controls; other physical keys do not become Pong gameplay events. Printable
characters can still arrive as bounded text events when text input is enabled.
Arrow-key aliases, if desired, are a backend mapping decision and must be
added to the contract before use. Key repeats are emitted as repeated press
events, while repeat-generated text is suppressed. Pointer and touch events
are not fabricated by the initial backend.

The native event queue needs a documented bounded capacity and overflow
policy. Critical quit/close events must not be silently discarded. Automated
injected-event tests do not replace a separate physical-keyboard observation.

### 4.3 Main-thread and timing rules

AppKit work must have a documented thread affinity. The safest first profile
is:

- the native Pong entrypoint and all native GFX calls run on the AppKit main
  thread;
- other-thread calls return an explicit error until a private main-thread
  dispatcher is designed and tested;
- no hidden scheduler callback or unowned event allocation is introduced;
- `POLL` remains nonblocking, and the sleep/event-pump policy is documented so
  a main-thread sleep cannot deadlock event delivery.

`NOW_NS` can use a monotonic system clock, but the backend must still enforce
session-level monotonicity and checked `uint64_t` arithmetic. No versusync
assumption is allowed in `PRESENT`, `SLEEP_NS`, or the game loop.

## 5. Resize and presentation geometry

Resize is a required native behavior, not just an event-printing test.

The current hosted wrapper records output dimensions when the session opens,
and `PongRenderer#present` currently presents at the game's logical width and
height. A native resize therefore requires an explicit, reviewed adaptation:

1. the backend reports new output pixel dimensions in `RESIZE`;
2. the opaque session info and the NINA `GFX` wrapper update their output
   geometry without exposing a native pointer;
3. the portable geometry code computes an aspect-preserving destination for
   the unchanged logical framebuffer;
4. `PongRenderer` presents that destination through the existing
   `GFX#present` operation;
5. tests cover both enlarging and shrinking the output, including a destination
   smaller than the logical framebuffer and a Retina backing-scale change.

No eighth C operation is needed for this. If the implementation instead chooses
to reject resize, that is an explicit unsupported result and PONG-04 cannot be
marked complete.

## 6. PONG-04 application boundary

The portable game model must not call AppKit or any native window function.
The native application is a separate entrypoint:

```text
examples/pong_native.nina
    |
    +--> open native GFX session
    +--> reuse PongGame, PongInput, and PongRenderer
    +--> poll native events
    +--> update at most once per presented frame
    +--> render and present through the existing GFX wrapper
    +--> pace with monotonic time
    +--> honor quit/close and ordered cleanup
```

The interactive loop runs until quit in normal use. `examples/pong_native.nina`
also accepts `--bounded N` through `args()` for deterministic application-level
automation; that mode injects start, movement, pause/resume, and quit through
the ordinary NINA event queue. It is distinct from physical keyboard evidence.

`PongInput#poll(screen)` continues to consume valid non-game events. Resize
and text events must not accidentally become paddle or quit input. Normal
termination calls `GFX#close`; VM/arena cleanup remains only the exceptional
fallback.

## 7. Acceptance gates and evidence

Each sub-gate needs its own command or recorded observation. A later stage
cannot be inferred from an earlier one.

### 7.1 GFX-05 native backend

| Sub-gate | Required evidence |
|---|---|
| Hosted preservation | `make test`, `sh tests/run_graphics.sh`, and `sh tests/run_pong.sh` remain green in the default build |
| Native build | Opt-in macOS build compiles and links the selected backend with the seven public symbols and no new NINA builtin |
| ABI and failure paths | C tests cover invalid configuration, unsupported format, short frame/pitch, double close, use-after-close, partial open failure, event bounds, and clock/sleep errors |
| Native presentation smoke | A known frame appears in a real window; source bytes are not retained after `PRESENT` |
| Native events | Key, text, resize, quit, and close translation is observed; resize updates output geometry |
| Cleanup | Partial initialization and normal close release all native resources; no stale handle or callback remains |
| Command gate | `sh tests/run_graphics_macos.sh` runs the automated native tests and records a separate manual visual observation |

The native scripts use exit status `77` for an explicit skip. `NINA_MACOS_SKIP=1`
records a headless-host/no-window-server skip; a skip is never reported as a
successful native test. Missing native binaries are an error, not a skip.

Current evidence: `./build-macos/native_gfx_macos`,
`./build-macos/NINA-78 examples/gfx_native.nina`, and
`./build-macos/NINA-78 examples/pong_native.nina --bounded 16` pass. Both
`sh tests/run_graphics_macos.sh` and `sh tests/run_pong_macos.sh` pass their
automated checks. GFX-05/PONG-04 remain open only for separate manual visual,
physical-input, resize, and close observations.

### 7.2 PONG-04 interactive application

| Sub-gate | Required evidence |
|---|---|
| Native entrypoint | `examples/pong_native.nina` opens a non-headless session and reuses the portable model/renderer |
| Presentation | Ball, paddles, and scores are visible; resize uses the computed destination rectangle |
| Physical input | `w`/`s`, space, `p`, and `q` press/release behavior is observed on the physical keyboard |
| Game behavior | Start, movement, pause/resume, quit, and normal close are observed; scoring/reset remains covered by the portable golden tests |
| Automated gate | `sh tests/run_pong_macos.sh` passes deterministic event/lifecycle tests without changing the headless golden results |
| Manual evidence | Window presentation, physical keyboard behavior, resize/close, and cleanup are recorded separately from CI output |

A deterministic injected-event test may verify translation and application
logic, but it must not be described as physical-keyboard evidence.

## 8. Design-by-Contract predicates

These are review predicates, not replacements for the C and NINA method
contracts in the existing plans.

```text
GFX-05 DbC:
require hosted_runtime_verified && native_backend_selected && native_build_integrated;
ensure macos_backend_valid:
  open_close_valid && present_copied_synchronously && events_bounded &&
  resize_geometry_updated && time_monotonic && cleanup_ordered;
invariant native_affinity:
  main_thread_documented && seven_public_operations_only &&
  no_borrowed_pixel_retention && no_unvalidated_native_claim.

PONG-04 DbC:
require gfx05_backend_accepted && pong_headless_running;
ensure pong_native_interactive:
  physical_keys_translated && window_presented && pause_quit_resize_observed &&
  cleanup_ordered && core_model_unchanged;
invariant pong_native_boundary:
  native_affinity_documented && no_hidden_platform_operations &&
  no_vsync_assumption && no_target_or_hardware_claim.
```

## 9. Proposed deliverables

| File or evidence | Purpose | Current state |
|---|---|---|
| `src/gfx_backend.h` | Private backend dispatch/ownership interface and synthetic test declaration | Implemented; private only |
| `src/gfx_macos.m` | Single Objective-C AppKit backend | Implemented; strict compile/link and automated native runtime checks passed |
| `Makefile` native option | `NINA78_GFX_MACOS=1`, separate `build-macos`, framework linkage, native harness target | Implemented; default build unchanged |
| `tests/native_gfx_macos.c` | Synthetic ABI/event/resize/overflow/cleanup harness | Implemented; native execution passed |
| `tests/run_graphics_macos.sh` | GFX-05 native acceptance command | Automated gate passed; manual observation open |
| `examples/gfx_native.nina` | Native open/present/clock/sleep/close smoke | Native execution passed |
| `examples/pong_native.nina` | Interactive Pong entrypoint with `--bounded N` | Bounded native execution passed |
| `tests/run_pong_macos.sh` | PONG-04 native acceptance command | Automated gate passed; manual observation open |
| `lib/gfx.nina` / `lib/pong.nina` reviewed changes | Native open, resize propagation, and computed presentation destination | Implemented; hosted gates passed |
| Native observation reports | Manual visual and physical-keyboard evidence | Not claimed; still required |

## 10. Open decisions and risks

1. **Manual validation:** automated native harness, window smoke, bounded Pong,
   and both acceptance scripts pass. The remaining priority is recording actual
   visual and physical-input observations; automated checks do not replace them.
2. **Language layout:** resolved as the single `src/gfx_macos.m` Objective-C
   unit; no split C/AppKit files are required.
3. **Threading:** the implemented profile is main-thread-only. Other-thread
   native calls return `STATE`; no hidden dispatcher is introduced.
4. **Resize/Retina:** output dimensions use checked backing-pixel conversion;
   resize updates native/session/NINA geometry and the portable fit rectangle.
   Actual resize observation is still required.
5. **Formats and buffering:** RGBA8888 only; RGB565 and double buffering return
   explicit `UNSUPPORTED` results.
6. **Event overflow:** the native queue has 32 slots, bounded event pumping,
   critical quit/close retention, and explicit overflow status. The synthetic
   harness covers and passes this path natively.
7. **Acceptance automation:** synthetic events and bounded Pong are separate
   from manual physical keyboard/visual evidence; scripts use skip status `77`.
8. **Build integration:** resolved as `NINA78_GFX_MACOS=1`, `BUILD=build-macos`,
   AppKit/Foundation/CoreGraphics linkage, and a separate native harness target.

## 11. Non-claims

This document does not claim manual visual observation, physical keyboard
support, manually observed visible Pong, versusync, Tab5 support, target
bytecode compatibility, hardware isolation, or a measured target memory layout.
Automated native window/lifecycle checks pass; manual evidence remains a
separate gate.
