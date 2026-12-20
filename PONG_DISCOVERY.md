# Pong example discovery for NINA-78 / GFX

> **Status:** hosted headless Pong is implemented and verified for PONG-00
> through PONG-03. The native PONG-04 entrypoint and automated native gate also
> pass; manual visual/physical-input acceptance remains open. Tab5/target
> integration (PONG-05) remains a separate gated work item.
>
> **Source interface:** `NINA_GRAPHICS_DISCOVERY.md`,
> `plans/NINA78_GRAPHICS_CODING_PLAN.md`, and `docs/graphics.md`.
>
> **Quick start:** see [Trying Pong](docs/pong.md) for headless, interactive
> macOS, bounded automation, controls, and troubleshooting commands.
>
> **Scope:** one human paddle against a deterministic CPU paddle, integer
> physics, keyboard state, scoring, text scores, fixed-step pacing, and a
> reusable framebuffer. Audio, networking, two-player input, image assets, and
> hardware-specific rendering are out of scope.

## 1. Objective

Produce a small Pong program that exercises the hosted GFX stack as an
application rather than as isolated drawing calls:

```text
keyboard/event input
    -> bounded event queue
    -> integer game-state update
    -> reusable GFXSurface framebuffer
    -> GFX present
    -> monotonic frame pacing
    -> clean session close
```

The hosted acceptance target is a finite headless demonstration with scripted
key presses, deterministic paddle/ball motion, scoring, and an explicit quit.
`examples/pong_native.nina` adds interactive and `--bounded N` native modes;
its automated native gate passes, while manual visible-window and physical
keyboard observation remains a separate acceptance gate.

## 2. What the current GFX layer already provides

| Capability | Current asset | Pong consequence |
|---|---|---|
| Rectangle drawing | `GFXSurface#fill_rect`, `clear`, `set_pixel` | Paddles and ball need no new drawing primitive |
| Text | `GFXFont` and `GFX#text` | Scores can use the existing ASCII font |
| Framebuffer | fixed-length arena `Bytes` | One surface can be reused for every frame |
| Presentation | `GFX#present` / `NINA_GFX_PRESENT` | No renderer-specific Pong call is needed |
| Events | `[4, key, pressed]` key event shape | Press and release state can be represented |
| Event storage | bounded `GFXEventQueue` | Input can be capped and validated |
| Time | `GFX#now`, `GFX#sleep`, `GFXPacer` | Fixed-step pacing can remain in NINA |
| Lifecycle | `GFX#open`, `GFX#close`, `gfx_error` | Session ownership and cleanup are already defined |

The default host backend is headless and scripts a text event `"ok"` when text
input is enabled; it does not script Pong keys. The opt-in macOS backend creates
a native window and translates bounded control-key, text, resize, quit, and
close events. Its automated native checks pass; manual physical-keyboard and
visual observation is still required.

## 3. GFX input boundary

### 3.1 Queued input is drained before native polling

`GFX#enqueue(event)` and `GFX#poll` implement the **NINA-only GFX correction**
required by Pong:

1. poll `@events` first and return the oldest queued event;
2. only when the NINA queue is empty, call `gfx_poll(@session)`;
3. preserve FIFO order and the bounded-capacity contract;
4. never silently discard a quit event on overflow.

This does not add an eighth C platform operation and does not require a C
scripted-key API. A headless test injects `[4, key, pressed]` through
`enqueue`; the native Pong entrypoint uses the same path for real and injected
key events. The focused Pong gate verifies queue priority, overflow, reopen
draining, and malformed-event handling.

### 3.2 Key encoding must be a contract, not a backend accident

The MVP uses stable ASCII-compatible key values:

| Action | Key value | Event |
|---|---:|---|
| human paddle up | 119 (`w`) | `[4, 119, pressed]` |
| human paddle down | 115 (`s`) | `[4, 115, pressed]` |
| start/reset | 32 (space) | `[4, 32, pressed]` |
| pause/resume | 112 (`p`) | `[4, 112, pressed]` |
| quit | 113 (`q`) | `[4, 113, pressed]` |

The AppKit backend translates its physical control keys to these values. The
initial native profile emits gameplay key events only for these five controls;
other printable characters may arrive as bounded text events. Arrow-key
aliases, key-repeat policy, and text-input events must be explicitly reviewed
before being added to Pong.

### 3.3 Native input and presentation

The opt-in native macOS backend provides window presentation and key events
through the existing seven-call C ABI; no new public C operation is proposed
for Pong. `examples/pong_native.nina` reuses the portable model and renderer,
and `tests/run_pong_macos.sh` passes its bounded automated native gate. Manual
physical input and visual observation remain separate from that result.

## 4. Application decomposition

| Component | Location | Responsibility |
|---|---|---|
| `PongGame` | `lib/pong.nina` | Scalar ball/paddle state, velocities, scores, input state, and deterministic update |
| `PongInput` | `lib/pong.nina` | Non-queueing event validation/translation and key press/release handling; GFX owns the bounded queue |
| `PongRenderer` | `lib/pong.nina` | Clear, draw paddles/ball/scores, present |
| `examples/pong.nina` | hosted example entrypoint | Open session, run the bounded headless loop, and close |
| `examples/pong_native.nina` | native entrypoint | Interactive loop plus deterministic `--bounded N` automation |
| `tests/run_pong.sh` | hosted acceptance gate | Model, renderer, input, lifecycle, serialized, and headless golden tests |
| `tests/run_pong_macos.sh` | native acceptance gate | AST/bytecode checks and bounded native application lifecycle |

The MVP deliberately keeps ball and paddle coordinates as scalar `PongGame`
ivars. This makes the important invariants expressible in the current NINA
contract whitelist; optional helper objects can be added later without making
object inspection a prerequisite for contracts.

The game model must not call native window functions. GFX-facing input and
renderer wrappers, plus the application entrypoint, are the only layers that
cross into GFX; collision and scoring logic remain pure NINA.

## 5. MVP game rules

### 5.1 Geometry and timing

- Logical playfield: **160 × 120** pixels, hosted RGBA8888 surface.
- One reusable framebuffer: `160 * 120 * 4 = 76,800` bytes.
- Human paddle: 4 × 24 pixels at the left edge; CPU paddle at the right edge.
- Ball: 4 × 4 pixels; initial horizontal speed 2 pixels/tick and vertical
  speed 1 pixel/tick, with checked integer arithmetic.
- Human paddle speed: at most 3 pixels/tick; CPU speed: at most 2 pixels/tick.
- Fixed step target: 16,666,667 ns (approximately 60 Hz). The headless clock
  advances exactly by the requested sleep; no wall-clock or vsync promise is
  made.
- One update per presented frame in the MVP. Late native frames may skip
  missed intervals through `GFXPacer`; they must not cause unbounded catch-up.

The small speeds are intentional: horizontal travel is smaller than the
paddle width and vertical travel is smaller than the ball height, so the MVP
can use checked AABB tests without a swept-collision subsystem. A future
speed increase requires a tunneling review.

### 5.2 State machine

| State | Value | Behavior |
|---|---:|---|
| `READY` | 0 | Ball centered; space starts the match |
| `RUNNING` | 1 | Update ball, CPU, collisions, and scores |
| `PAUSED` | 2 | No physics update; `p` resumes |
| `OVER` | 3 | Space resets the match; `q` quits |

The first score to reach **5** enters `OVER`. A score resets the ball to the
center and gives the next serve a deterministic direction. The CPU is
deterministic: it moves toward the ball only when the ball is moving toward
the CPU, otherwise it returns toward the center. No randomness is used.

### 5.3 Update order

For each `RUNNING` tick:

1. apply the current human key state and clamp the human paddle;
2. apply the deterministic CPU movement and clamp it;
3. compute the next ball position with checked arithmetic;
4. bounce from the top/bottom walls;
5. test paddle AABB collision and reflect/adjust the ball deterministically;
6. if the ball crossed a scoring boundary, increment the appropriate score
   and reset it before the method returns;
7. enter `OVER` when a score reaches 5.

The external `step` postcondition requires the ball and both paddles to be
inside the playfield after scoring/reset. Temporary out-of-bounds calculations
are body-local and must be rejected or converted before they become visible
state.

### 5.4 Input and termination

- `PongInput` validates/translates events without allocating a second queue;
  GFX owns bounded event storage. Key press and release events update scalar
  key-state fields in `PongGame`.
- `PongInput#poll(screen)` consumes valid resize, text, pointer, and touch
  events because they are not Pong gameplay events. It returns a key, quit, or
  close event when one is available, `nil` when no gameplay event remains, and
  `false` for malformed input.
- Unknown or malformed events return `false` through the body contract; they
  do not partially change game state.
- Queue overflow is explicit. Quit/close events must not be silently dropped.
- `q` requests termination. The headless example also has a hard frame limit
  so a test can terminate even if its script is incomplete.
- Normal termination calls `GFX#close`; VM/arena destruction remains the
  fallback for exceptional exits, not a substitute for the normal close
  contract.

## 6. Memory and allocation boundaries

- Allocate the surface and its `Bytes` once, before the loop.
- Prewarm the ASCII glyph cache before steady-state rendering if score text is
  drawn every frame.
- Do not allocate a new framebuffer, tagged pixel array, or physics object per
  frame.
- Native event conversion may allocate bounded event arrays; the queue itself
  has fixed capacity and reuses its storage.
- A shared-buffer `blit` temporary is not needed by the MVP renderer.
- Target PSRAM, DSI, cache/DMA, and target bytecode layout are later gates;
  the 76,800-byte calculation is hosted arithmetic, not a Tab5 measurement.

## 7. Acceptance gates

The focused hosted verification command is `sh tests/run_pong.sh`. It covers
PONG-00 through PONG-03 in AST, contracts-off bytecode, native ARM64 fallback,
and serialized execution where supported. `sh tests/run_pong_macos.sh` passes
the PONG-04 automated native gate; manual acceptance and PONG-05 remain open.

| Gate | Required evidence |
|---|---|
| PONG-00 — contract freeze | Key encoding, queue order, state values, geometry, scoring, and body-only checks reviewed |
| PONG-01 — pure model | Golden tests for initialization, wall bounce, paddle collision, CPU clamp, scoring/reset, pause, and game over |
| PONG-02 — GFX input correction | Queued key events are returned FIFO before native events; overflow and malformed events are explicit |
| PONG-03 — headless application | Finite scripted run draws/presents frames, handles input, reaches a deterministic final state, and closes cleanly |
| PONG-04 — native interactive | Automated bounded native gate passed; manual window, physical key press/release, presentation, resize/close, and cleanup observation remains open |
| PONG-05 — target | Optional target backend/bytecode profile with measured memory and hardware evidence |

The target readiness analysis, contracts, and proposed implementation step are
in [`NiNa_OS/docs/PONG_DISCOVERY.md`](NiNa_OS/docs/PONG_DISCOVERY.md),
[`NiNa_OS/docs/PONG_CONTRACTS.md`](NiNa_OS/docs/PONG_CONTRACTS.md), and
[`plans/NINAOS_STAGE7_CODING_PLAN.md`](plans/NINAOS_STAGE7_CODING_PLAN.md),
and [`NiNa_OS/docs/TARGET_PONG_MANIFEST.md`](NiNa_OS/docs/TARGET_PONG_MANIFEST.md).
The pure-C ESP-IDF/ESP-BSP Tab5 example is reviewed there as a separate
hardware-reference route; its source-only reference and portable C17 core are
implemented, but no hosted, target-build, or freestanding NiNa_OS result is
claimed.

For the headless gate, compare deterministic scalar state and golden pixel
output. The existing C headless statistics may verify frame count/hash in C
unit tests, but no new NINA frame-hash builtin should be added just for Pong.

## 8. Open questions and non-claims

- Should the native backend use arrow keys in addition to `w`/`s`? Translate
  them at the backend boundary rather than changing the game model.
- Is a two-player mode wanted later? It is not part of the MVP.
- Does the native backend provide vsync? The Pong contract must not depend on
  it; pacing remains monotonic-time based.
- What target key encoding and panel orientation will Tab5 use? Defer until
  the hardware manifest and target feature manifest are complete.

This document does not claim manual visible-Pong observation, physical
keyboard support, or a manually observed native window. Automated native
window/lifecycle checks pass, but manual visual and physical-input evidence is
still required. Tab5 driver, target bytecode support, audio, and hardware
security remain separate gates.
