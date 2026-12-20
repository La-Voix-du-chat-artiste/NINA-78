# GFX-05 / PONG-04 native macOS contracts

> **Status:** normative contracts for the implemented native backend and Pong
> entrypoint. Hosted checks and automated native runtime gates pass. GFX-05
> and PONG-04 full acceptance remains open pending manual visual and
> physical-input evidence. The hosted GFX/Pong contracts remain unchanged.
>
> **Sources:** `GFX05_PONG04_DISCOVERY.md`,
> `plans/NINA78_GRAPHICS_CODING_PLAN.md`, and `plans/PONG_CODING_PLAN.md`.
>
> **Contract layers:** C/body contracts cover native resources, pointers,
> handles, events, geometry, threading, and evidence. NINA clauses are limited
> to the existing scalar whitelist. Array contents, native handles, and native
> resource state are body-only checks.
>
> **Implementation layout:** the native backend is the single Objective-C unit
> `src/gfx_macos.m`; `tests/native_gfx_macos.c` uses the private injection hook
> in `src/gfx_backend.h`. Neither adds a NINA builtin or public GFX operation.

## 1. Native build and boundary contracts

| Contract | Required behavior |
|---|---|
| Hosted build preservation | The default build remains headless and passes `make test`, `sh tests/run_graphics.sh`, and `sh tests/run_pong.sh` without selecting AppKit |
| Explicit native selection | A native build requires an explicit opt-in, a separate build directory, and a recorded backend/framework selection |
| Public surface | Exactly the seven `NINA_GFX_*` operations remain public; private backend functions and test hooks are not NINA builtins |
| Language boundary | AppKit implementation code is in an Objective-C unit (or an explicitly reviewed equivalent); a C-only file is not assumed to provide AppKit support |
| Handle isolation | A session handle is valid only for its owning runtime/arena and selected backend; cross-arena, cross-backend, serialized, and use-after-close handles are rejected |
| No hidden API | No generic foreign call, raw pointer builtin, or second platform operation is introduced |

A native build that cannot satisfy these contracts must fail explicitly; it
must not silently fall back to headless mode while reporting native success.

## 2. GFX-05 C/body contracts

The general C ABI contracts in `plans/NINA78_GRAPHICS_CODING_PLAN.md` §3.2
remain in force. The following native refinements are additional requirements.

| Operation or boundary | Precondition | Postcondition / failure rule |
|---|---|---|
| Native `NINA_GFX_OPEN` | Configuration is non-headless, dimensions/format/flags are in the selected native profile, the call satisfies the documented thread affinity, and no other native session is active | On `OK`, one live native session and positive logical/output geometry exist. A second native open returns `STATE`. On failure, `*out_session == NULL`, `out_info` is unchanged, and every partial resource is released |
| Native format support | The requested format and buffering mode are supported by the selected profile | RGBA8888 is supported in the initial profile. RGB565 and double buffering return `UNSUPPORTED` unless separately implemented; no silent conversion or mode change occurs |
| Native `NINA_GFX_PRESENT` | Session is open, call is on the documented thread, source bytes are readable, pitch/format/destination are valid, and checked size arithmetic succeeds | Straight RGBA samples are converted to premultiplied samples and copied synchronously into the reusable Core Graphics bitmap using explicit premultiplied RGBA-last layout. No source pointer is retained; the previous image wrapper is released. An error leaves the session open and sets a diagnostic |
| Native `NINA_GFX_POLL` | Session is open, call is on the documented thread, and output event storage is valid | At most one event is returned without blocking. `NONE + OK` means empty. Every payload is initialized and bounded; no stale event is returned after failure |
| Native resize delivery | A validated resize event is available and its dimensions are positive output pixels | Session info and NINA output geometry are updated before the resize event is returned to the application; logical framebuffer dimensions are not implicitly changed |
| Native event queue | Events are appended to a bounded queue with a documented capacity and overflow policy | FIFO order is preserved for accepted events. Quit/close events are never silently discarded; overflow is reported explicitly |
| Native `NINA_GFX_NOW_NS` | Session is open, output pointer is valid, and the clock is available | Timestamp is monotonic relative to the previous session timestamp and never comes from wall-clock time. Failure leaves the output unchanged |
| Native `NINA_GFX_SLEEP_NS` | Session is open, duration and deadline addition are checked, and the thread/event-pump policy is satisfied | Elapsed monotonic time is at least the requested duration; zero duration returns immediately. No busy-wait or silent early success is allowed |
| Native `NINA_GFX_CLOSE` | Session is open and the call satisfies native thread affinity | All window/view/observer/queue resources are released and the handle is invalidated. Double close and subsequent calls are rejected |
| `NINA_GFX_ERROR` | No session precondition | The diagnostic is bounded, valid, and thread-local. Its lifetime ends at the next API call in that context; asynchronous callbacks cannot overwrite it without synchronization |

### 2.1 Thread and callback contract

The initial native profile requires native GFX calls and the Pong loop to run
on the AppKit main thread. A call from another thread returns an explicit
error until a private main-thread dispatcher is designed and tested.

Native callbacks must not allocate from an unowned context, retain borrowed
frame memory, or perform unsynchronized error writes. `POLL` remains
nonblocking. The implementation pumps at most 64 AppKit events across the
default, event-tracking, and modal-panel run-loop modes; sleep uses bounded
50 ms chunks and pumps between chunks. This keeps the main-thread event policy
explicit and prevents an unbounded event stream from spinning in `POLL`.

`GFX_macos_test_inject` is a private synthetic-event hook for
`tests/native_gfx_macos.c`. It is not callable as a NINA builtin and does not
replace physical AppKit input observation.

## 3. Resize and presentation contracts

These are body contracts because they involve native geometry and output
state, not just scalar NINA clauses.

| Interface | Required contract |
|---|---|
| Backend resize event | `[3, width, height]` contains positive output-pixel dimensions, including backing-scale conversion |
| `SpGfxSession` info | Output width/height are updated atomically with the validated resize; logical width/height and pixel format remain unchanged |
| `GFX#poll` | On a valid resize event, update `@output_width` and `@output_height` before returning the event. If the session is closed or the event is malformed, return the documented error/nil without publishing partial geometry |
| `GFX#present` | Require an open session and a destination inside the current output geometry. Presentation does not change output geometry. Source bytes, pitch, and frame length remain validated |
| `GFXGeometry#fit` | Return a nonempty aspect-preserving rectangle inside the current output, with the existing centering/rounding policy |
| `PongRenderer#present` | Present the game surface at the computed destination, not unconditionally at the logical width/height. The destination remains inside output geometry and the session remains open after success |
| Resize rejection | If resize is unsupported, return an explicit unsupported result; PONG-04 cannot be marked complete |

A NINA clause may express the scalar invariant that an open session has
positive output dimensions. Updating output dimensions from an event array
remains a body-only operation because the current contract whitelist cannot
inspect arbitrary event arrays.

## 4. Native input contracts

| Input | Required contract |
|---|---|
| Key event shape | `[4, key, pressed]` with an integer key and Boolean pressed state; press and release are distinct |
| Pong key mapping | `w` = 119, `s` = 115, space = 32, `p` = 112, `q` = 113. The initial AppKit profile emits gameplay key events only for these controls; any additional alias must be added to the contract before use |
| Key repeat | The AppKit backend emits repeated key-press events for repeats; text generated by repeats is suppressed. Press/release state remains correct for the selected policy |
| Unknown keys | The initial AppKit profile ignores non-control keys as gameplay events; printable characters may still produce text events. No unknown key changes Pong game state |
| Text event | `[5, text]` is bounded to 64 UTF-8 bytes and does not retain a native string pointer; key-generated control characters are ignored |
| Resize/close/quit | These events are not mistaken for gameplay keys. Quit/close remain preservation-critical during queue overflow |
| Pointer/touch | Not fabricated by the initial native backend |
| Physical evidence | Synthetic/injected events verify translation and application logic only; physical keyboard behavior requires a separate manual observation |

## 5. PONG-04 application contracts

The native entrypoint is `examples/pong_native.nina`. The following are
application-level review contracts; they are not claims that a `PongApp` class
already exists.

| Boundary | Required contract |
|---|---|
| Native open | Open exactly one supported native session; do not open a second session while one is active. On success, session and output geometry are valid |
| Interactive loop | Run until quit/close in normal mode. Each iteration polls input, performs at most one state update and one presentation, and uses monotonic pacing without unbounded catch-up |
| Bounded automation | An explicit test mode has a hard frame/event bound and terminates deterministically; it is distinct from the interactive mode |
| Model purity | `PongGame` physics, scoring, and state transitions do not call native window functions or mutate native session state |
| Input handling | Use `PongInput#poll(screen)` and the existing key table. Resize, text, pointer, and touch events are consumed as non-game events; malformed input returns `false` without partial game mutation |
| Rendering | Reuse `PongRenderer` and the reusable surface. Present through the computed destination after resize; do not allocate a new framebuffer per frame |
| Quit and close | Honor quit/close and call `GFX#close` on normal termination. On successful close, `@open == false && @session == nil`; exceptional VM cleanup is only a fallback |
| Vsync | No versusync assumption is made. If observed, it is recorded separately and does not affect the game contract |
| Evidence | Automated tests and manual physical/visual observations are recorded separately; neither is substituted for the other |

### 5.1 Application-level DbC notation

```text
require native_session_open && native_thread_valid && frame_bound_valid;
ensure native_frame_valid:
  input_valid && at_most_one_update && at_most_one_present &&
  destination_inside_output && no_unbounded_catch_up;
ensure native_close_valid:
  quit_or_close_observed && gfx_closed && resources_released;
invariant native_application_boundary:
  pure_pong_model && reusable_framebuffer && bounded_events &&
  no_hidden_platform_operations && no_unvalidated_native_claim.
```

## 6. Verification contract matrix

| Contract area | Success evidence | Negative evidence |
|---|---|---|
| Build/ABI | Default hosted build and opt-in native build both compile with seven public operations | Native selection failure is explicit; no silent headless fallback |
| Open/close | Window/session opens and closes with valid geometry | Invalid config, partial initialization, double close, and use-after-close are rejected and cleaned up |
| Present | Known RGBA8888 frame is copied synchronously and visible | Short buffer, bad pitch, invalid destination, unsupported format, and closed session fail without pointer retention |
| Events | Key/text/resize/quit/close arrive in FIFO order with valid payloads | Malformed payload, overflow, and closed session are explicit; critical events are preserved |
| Resize | Output geometry and presentation destination update correctly | Invalid dimensions and unsupported resize fail without partial geometry updates |
| Time | Monotonic timestamps and checked sleep succeed | Overflow, invalid session, and inability to guarantee elapsed time fail |
| Pong application | Interactive and bounded modes reuse the model/renderer and close normally | Invalid input, quit/close, resize, and frame-bound tests preserve state and cleanup contracts |
| Evidence | Automated native tests plus recorded manual visual/physical observations | A skipped native test is not reported as a pass; injected input is not called physical input |

Observed automated evidence: `./build-macos/native_gfx_macos`,
`./build-macos/NINA-78 examples/gfx_native.nina`,
`./build-macos/NINA-78 examples/pong_native.nina --bounded 16`,
`sh tests/run_graphics_macos.sh`, and `sh tests/run_pong_macos.sh` all pass.
These results do not replace manual visual or physical-keyboard observation.

## 7. Consolidated native DbC predicate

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
  bounded_automation_valid && cleanup_ordered && core_model_unchanged;
invariant pong_native_boundary:
  native_affinity_documented && no_hidden_platform_operations &&
  no_vsync_assumption && evidence_distinguished && no_target_or_hardware_claim.
```
