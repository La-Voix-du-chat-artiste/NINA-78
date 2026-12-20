# Pong Design-by-Contract catalog

> **Status:** the hosted PONG-00 through PONG-03 contracts are implemented and
> covered by `tests/run_pong.sh`. The PONG-04 native entrypoint passes its
> automated native gate; manual visual/physical acceptance remains open.
> PONG-05 Tab5/target contracts remain pending. The normative game rules are
> in `PONG_DISCOVERY.md`, and the staged gates are in
> `plans/PONG_CODING_PLAN.md`.
>
> **Native addendum:** `docs/macos_contracts.md` defines the GFX-05 and PONG-04
> native contracts; implementation and acceptance evidence are tracked separately.
>
> **Contract language:** NINA `require`, `ensure`, and `invariant` clauses follow
> `docs/contracts.md`. Clauses may use literals, `self`, parameters, scalar
> `@ivars`, `result`, `old(...)`, arithmetic/comparison/logical operators, and
> `length`/`size` only on String/Array values. They may not call user methods,
> index arrays, inspect native handles, or call `value_type`.

## 1. Contract conventions

- A failed `require` prevents the method body. A failed `ensure` or
  `invariant` is a contract error at the observable boundary.
- With `--contracts=off`, clauses and `old(...)` captures are disabled, but
  body checks for memory, event shape, arithmetic, geometry, and session state
  remain mandatory.
- The usual successful mutating method returns `true`; invalid body input
  returns `false` without observable mutation when contracts are off. With
  contracts on, an invalid call may instead be reported as a contract error.
- `old(...)` is used only for scalar state. It is not a history of a `Bytes`,
  Array, session, or object contents.
- Arithmetic in a clause propagates overflow as an error. Game code must use
  checked operations before storing a new position, score, deadline, or size.
- Invariants are checked at external method boundaries, not implicitly for
  every internal helper call. Internal helpers must preserve the same state
  before returning to an external boundary.

## 2. `PongGame` state and invariants

The MVP stores scalar state in `PongGame`; it does not require object or array
inspection in clauses. The code blocks below are fragments of one class
skeleton, not standalone source files.

```text
class PongGame
  invariant dimensions_valid: @width >= 32 && @height >= 32
  invariant geometry_valid: @ball_w > 0 && @ball_h > 0 && @paddle_w > 0 && @paddle_h > 0
  invariant ball_inside: @ball_x >= 0 && @ball_y >= 0 && @ball_x + @ball_w <= @width && @ball_y + @ball_h <= @height
  invariant paddles_inside: @left_y >= 0 && @right_y >= 0 && @left_y + @paddle_h <= @height && @right_y + @paddle_h <= @height
  invariant scores_nonnegative: @left_score >= 0 && @right_score >= 0
  invariant state_valid: @state >= 0 && @state <= 3
  invariant speed_bounded: @ball_vx >= -2 && @ball_vx <= 2 && @ball_vy >= -2 && @ball_vy <= 2 && @ball_vx != 0
  invariant frame_count_nonnegative: @frame_count >= 0
  invariant input_state_valid: (@up_pressed == true || @up_pressed == false) && (@down_pressed == true || @down_pressed == false) && (@quit_requested == true || @quit_requested == false)
```

State values are `READY = 0`, `RUNNING = 1`, `PAUSED = 2`, and `OVER = 3`.
The ball and paddles must satisfy the geometry invariants after every external
method, including scoring/reset and game-over transitions.

### 2.1 Constructor and reset contracts

```text
  def initialize(width, height)
    require dimensions_valid: width >= 32 && height >= 32
    ensure initial_state_ready: @state == 0 && @left_score == 0 && @right_score == 0 && @frame_count == 0
    ensure initial_ball_centered: @ball_x == (@width - @ball_w) / 2 && @ball_y == (@height - @ball_h) / 2
    ensure initial_paddles_inside: @left_y >= 0 && @right_y >= 0 && @left_y + @paddle_h <= @height && @right_y + @paddle_h <= @height
    # body-only: allocate no native session; initialize every scalar ivar
  end

  def reset_ball(direction)
    require direction_valid: direction == -1 || direction == 1
    ensure ball_centered: @ball_x == (@width - @ball_w) / 2 && @ball_y == (@height - @ball_h) / 2
    ensure serve_velocity_deterministic: @ball_vx == 2 * direction && @ball_vy == 1
    ensure reset_reported: result == true
  end

  def reset_match
    require state_over: @state == 3
    ensure match_reset: @state == 0 && @left_score == 0 && @right_score == 0 && @frame_count == 0
    ensure match_ball_centered: @ball_x == (@width - @ball_w) / 2 && @ball_y == (@height - @ball_h) / 2
    ensure match_reset_reported: result == true
  end
```

The constructor body must check all size products and allocations before it
publishes a partially initialized object. `reset_match` is only valid from
`OVER`; starting a new match from another state is a precondition failure.

### 2.2 Movement and input contracts

```text
  def move_human(delta)
    require state_running: @state == 1
    require delta_bounded: delta >= -3 && delta <= 3
    ensure left_paddle_inside: @left_y >= 0 && @left_y + @paddle_h <= @height
    ensure cpu_paddle_unchanged: @right_y == old(@right_y)
    ensure move_reported: result == true
    # body-only: clamp the candidate before assigning @left_y
  end

  def move_cpu
    require state_running: @state == 1
    ensure right_paddle_inside: @right_y >= 0 && @right_y + @paddle_h <= @height
    ensure cpu_step_bounded: @right_y >= old(@right_y) - 2 && @right_y <= old(@right_y) + 2
    ensure cpu_reported: result == true
    # body-only: deterministic target selection and clamp; no randomness
  end

  def handle_key(key, pressed)
    require key_byte: key >= 0 && key <= 255
    require pressed_boolean: pressed == true || pressed == false
    ensure state_valid_after_input: @state >= 0 && @state <= 3
    ensure input_state_valid_after_input: (@up_pressed == true || @up_pressed == false) && (@down_pressed == true || @down_pressed == false) && (@quit_requested == true || @quit_requested == false)
    # body-only: unknown keys return false and leave all state unchanged
  end

  def handle_event(event)
    require event_present: event != nil
    ensure state_valid_after_event: @state >= 0 && @state <= 3
    # body-only: validate the array and payload with value_type before indexing
  end
```

The body must implement the key table from `PONG_DISCOVERY.md`: up `119`, down
`115`, start/reset `32`, pause/resume `112`, and quit `113`. Press and release
are distinct. Unknown keys, malformed arrays, and wrong payload types return
`false` without changing scores, positions, key state, or quit state.

### 2.3 Physics and rendering contracts

```text
  def step
    require state_running: @state == 1
    ensure ball_inside_after_step: @ball_x >= 0 && @ball_y >= 0 && @ball_x + @ball_w <= @width && @ball_y + @ball_h <= @height
    ensure paddles_inside_after_step: @left_y >= 0 && @right_y >= 0 && @left_y + @paddle_h <= @height && @right_y + @paddle_h <= @height
    ensure scores_nonnegative_after_step: @left_score >= 0 && @right_score >= 0
    ensure state_valid_after_step: @state >= 0 && @state <= 3
    ensure frame_advanced: @frame_count == old(@frame_count) + 1
    ensure step_reported: result == true
    # body-only: checked next-position arithmetic, wall/paddle collision,
    # scoring/reset, CPU update, and game-over transition
  end

  def render(surface)
    require surface_present: surface != nil
    ensure geometry_unchanged: @width == old(@width) && @height == old(@height) && @ball_w == old(@ball_w) && @ball_h == old(@ball_h)
    ensure render_reported: result == true
    # body-only: validate surface geometry/format/Bytes length and every
    # rectangle before drawing; no native call is made by the model
  end
```

`PongGame#render` draws into a supplied NINA surface; `PongRenderer` is the
application wrapper that presents that surface through GFX. The model does not
call a native window or device function.

`step` must not publish an out-of-bounds ball, even temporarily at an external
boundary. If a scoring boundary is crossed, the score and centered reset happen
before the postcondition is evaluated. The speed bounds and small fixed step
are part of the no-tunneling contract; increasing them requires a new collision
review.

## 3. `PongInput` contracts

`PongInput` is a non-queueing validator/translator, not a second gameplay
event queue. GFX owns bounded event storage; `PongGame` owns scalar key state.
This avoids two gameplay queues with different overflow policies.

```text
class PongInput
  def validate_event(event)
    require event_present: event != nil
    # body-only: return the event only after complete array/payload validation;
    # malformed input returns false and causes no mutation
  end

  def poll(screen)
    # body-only: delegate to the corrected GFX#poll; consume valid non-game
    # events and continue; return a gameplay event, nil when none remains,
    # or false for malformed input
  end
end
```

| Interface | Required body contract |
|---|---|
| `PongInput#validate_event` | Return the event only for the documented array shapes and payload types; key is an integer in `0..255`, pressed is Boolean, text is bounded, and resize dimensions are positive; return `false` for malformed input and never partially translate it |
| `PongInput#poll(screen)` | Delegate to `GFX#poll`; consume valid resize/text/pointer/touch events and continue; return a key/quit/close event, `nil` when no gameplay event remains, or `false` for malformed input; perform no additional queue allocation |
| Key translation | Produce the documented key value and pressed state for `PongGame#handle_key`; unknown keys are rejected without changing game state |

Queue capacity, overflow, and quit preservation are contracts of the GFX queue
in §4, not of a second Pong queue.

## 4. Implemented GFX input boundary

Pong uses the following GFX body contract, implemented in `lib/gfx.nina` and
covered by the hosted PONG-02 gate:

| Operation | Required behavior |
|---|---|
| `GFX#enqueue(event)` | Require an open session; validate the complete event before mutation; append at the tail; return `false` on malformed input or overflow without changing queue state |
| `GFX#poll` | If the NINA queue is nonempty, return and remove its oldest event without calling native polling; otherwise poll the native session once; return `nil` only when both sources are empty |
| Native key events | Preserve `[4, key, pressed]`; the backend translates physical keys to the Pong key table or the input layer performs an explicit translation |
| Non-game events | `PongInput#poll(screen)` consumes valid resize/text/pointer/touch events and continues until a gameplay event or empty queue; malformed events return `false` |
| Queue overflow | Never silently discard text, quit, or close events; report the limit and preserve FIFO ordering for accepted events |

The queue count and event contents are body-only checks because the current
contract whitelist cannot call `@events.count` or index an event array in a
clause. No eighth `NINA_GFX_*` operation is needed.

## 5. Renderer and application body contracts

| Interface | Required body contract |
|---|---|
| `PongGame#render` | Surface is non-null, has the game dimensions, a supported format, `stride >= width * bytes_per_pixel`, and `Bytes.length >= stride * height`; all paddle/ball rectangles are inside the surface; failure causes no partial write. Score drawing belongs to `PongRenderer` |
| `PongRenderer` wrapper | Calls the model drawing into the supplied surface and then `GFX#present`; it does not own or mutate physics state |
| `PongRenderer#present` | Uses the validated surface and `GFX#present`'s checked session, destination, pitch, and frame-length contract; session remains open after success |
| Headless entrypoint lifecycle | `examples/pong.nina` opens one session, keeps a hard frame bound, and calls `GFX#close` on normal termination; the wrapper is invalidated on close |
| Headless frame loop | Session is open, not quit, and within the frame limit; each successful frame performs at most one state update/presentation and no unbounded catch-up |
| Native input backend (PONG-04) | See `docs/macos_contracts.md` §4: the AppKit backend translates key press/release to the documented key values; resize/close events are not gameplay keys. Automated native checks pass; physical observation remains open |
| Headless acceptance | Fake time advances by the requested sleep; scripted input is deterministic; a hard frame limit guarantees termination; final state and renderer pixels are golden-tested |

Normal application shutdown must call `close`. VM/arena cleanup remains the
fallback for exceptional termination and does not replace the normal close
postcondition.

## 6. Verification requirements

The hosted gate exercises the contract boundaries with positive and negative
cases, including:

- invalid dimensions, deltas, key values, event arrays, payloads, surfaces,
  pitches, and closed sessions are rejected;
- failed preconditions leave state untouched;
- wall bounce, paddle collision, scoring/reset, CPU clamp, pause/resume, and
  game-over transitions preserve all invariants;
- queue overflow and malformed events do not partially mutate queue state;
- contracts-off execution retains body safety;
- AST, contracts-off bytecode, checked AST fallback, and serialized
class/definition-only `lib/pong.nina` loading produce the documented results;
- the headless application terminates with deterministic final state and
  golden pixels, then closes its session.

Run `sh tests/run_pong.sh` for the hosted contract and acceptance matrix. It
does not assert native-window, physical-keyboard, Tab5, or target support.

## 7. Consolidated DbC predicate

**Pong DbC (specification predicate):** `require gfx_queue_contract_fixed && key_encoding_frozen && pong_contracts_reviewed; ensure pong_model_valid: geometry_invariants_hold && checked_physics && deterministic_cpu && scoring_reset_inside && input_state_consistent; ensure pong_application_valid: pong_model_valid && session_closed_normally; invariant pong_boundary: pure_nina_game_model && bounded_event_queue && reusable_framebuffer && no_unvalidated_native_or_target_claim`.
