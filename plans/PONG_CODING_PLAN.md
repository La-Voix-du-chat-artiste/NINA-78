# Pong example coding plan

- **Status:** PONG-00 through PONG-03 pass hosted gates. The native backend,
  bounded Pong entrypoint, synthetic harness, and both macOS acceptance scripts
  pass their automated checks. GFX-05/PONG-04 manual visual/physical acceptance
  remains open; PONG-05 remains pending and is not claimed.
- **Discovery:** [`PONG_DISCOVERY.md`](../PONG_DISCOVERY.md).
- **Native discovery:** [`GFX05_PONG04_DISCOVERY.md`](../GFX05_PONG04_DISCOVERY.md).
- **Contracts:** [`docs/pong_contracts.md`](../docs/pong_contracts.md).
- **Native contracts:** [`docs/macos_contracts.md`](../docs/macos_contracts.md).
- **GFX baseline:** hosted headless GFX-00 through GFX-04 and its acceptance
  gates must remain green.
- **Scope:** one human paddle versus a deterministic CPU, integer physics,
  bounded keyboard input, reusable framebuffer, fixed-step pacing, and a
  finite headless demonstration. Native interactive and Tab5/target play are
  later gates.

## 1. Objective and milestone order

Implement Pong as an application of the existing GFX stack, not as a new
platform API:

1. freeze the game model, key encoding, queue, and lifecycle contracts;
2. implement and test the pure-NINA scalar game model;
3. correct queued GFX input delivery and implement the renderer;
4. run a bounded, deterministic headless Pong example with scripted input;
5. run the automated native window smoke (passed), then record manual physical
   keyboard and visual observation separately;
6. only after the hardware/target gates, consider Tab5 or target bytecode.

The first executable acceptance target is **PONG-03: a running headless
Pong**. A visible interactive Pong is **PONG-04** and must not be inferred
from the headless result.

### 1.1 Non-goals

- No new `NINA_GFX_*` operation, generic foreign call, or raw pointer API.
- No floating-point physics requirement, random CPU, audio, network play, or
  two-player input in the MVP.
- No per-frame framebuffer allocation or unbounded event queue.
- No manual claim of a visible native window or physical keyboard support;
  automated native smoke is recorded separately. Tab5 DSI driver, target
  bytecode compatibility, and measured target memory layout remain unclaimed.

## 2. Implemented files and existing dependencies

The hosted PONG-00 through PONG-03 files are present:

```text
lib/
  pong.nina                    scalar PongGame, PongInput, PongRenderer
examples/
  pong.nina                    bounded headless application entrypoint
tests/
  golden/pong_model.rb         pure model golden cases
  golden/pong_physics.rb       wall/paddle/movement cases
  golden/pong_game_over.rb     deterministic scoring/game-over/reset cases
  golden/pong_input.rb         queued key/event cases
  golden/pong_render.rb        drawing, pixels, and input delivery cases
  golden/pong_precondition.rb  negative contract case
  golden/pong_queue_overflow.rb negative queue case
  graphics/pong_headless.expect headless application golden output
  graphics/pong_body_off.rb    contracts-off body-safety cases
  graphics/pong_queue_body_off.rb contracts-off queue cases
  run_pong.sh                  Pong acceptance gate
```

The corresponding `.expect` files are stored beside each fixture. The following
native deliverables are present for GFX-05/PONG-04; automated native checks
pass, while manual visual/physical evidence remains separate:

```text
src/gfx_backend.h               private native backend dispatch interface
src/gfx_macos.m                 single Objective-C AppKit implementation
tests/native_gfx_macos.c        private synthetic lifecycle/overflow harness
tests/run_graphics_macos.sh     native graphics smoke/event/cleanup gate
examples/gfx_native.nina        native open/present/clock/sleep/close smoke
examples/pong_native.nina       interactive Pong with --bounded N test mode
tests/run_pong_macos.sh         PONG-04 native interactive acceptance gate
```

Existing files changed for the hosted implementation:

| File | Implemented change |
|---|---|
| `lib/gfx.nina` | Drain the NINA event queue before native polling; checked enqueue/poll body contracts from `docs/pong_contracts.md` §4 |
| `docs/graphics.md` | Record the queue-order correction, Pong key encoding, and non-game-event filtering |
| `src/gfx.c` / `src/gfx.h` | Seven-call ABI preserved; guarded native dispatch added without changing hosted behavior |
| `src/gfx_backend.h`, `src/gfx_macos.m`, and native tests | GFX-05 implementation present; excluded from the default hosted build |

The model must not call `gfx_*`, `GFX#present`, window functions, or device
APIs. `PongInput`, `PongRenderer`, and the application entrypoint are the only
layers that cross into GFX; `PongGame` remains pure.

## 3. Contract source of truth

`docs/pong_contracts.md` is normative. In particular:

- `PongGame` uses scalar ivars so its geometry, score, speed, state, and input
  invariants are expressible in the current contract whitelist.
- Event arrays, native sessions, surface storage, and queue contents require
  body-only checks; do not write array indexing or native calls into clauses.
- `GFX#poll` must return an already queued event before calling native poll.
- Invalid input with contracts off returns `false` without observable state
  mutation; native memory and handle checks remain active.
- Normal application shutdown calls `GFX#close`; VM cleanup is only the
  exceptional fallback.
- For GFX-05/PONG-04, `docs/macos_contracts.md` is additionally normative for
  native threading, resize geometry, input/evidence, and bounded automation.

Each stage below ends with a phase-exit DbC predicate. These predicates are
review notation and do not replace the method contracts in the catalog.

## 4. Stages and acceptance gates

### PONG-00 — Freeze the Pong contract and input boundary

**Status:** complete for the hosted headless scope.

**Dependencies:** current hosted GFX build/tests green; discovery and contract
catalog reviewed.

Tasks:

1. Confirm the 160×120 geometry, scalar state fields, state values, speed
   bounds, score limit, key table, and fixed-step target.
2. Review `docs/pong_contracts.md` for contract-whitelist compliance and for
   the distinction between clauses and body-only checks.
3. Decide and document the queued-input correction in `lib/gfx.nina`; do not
   add a C scripted-key API or an eighth platform operation.
4. Record the native key-translation obligation for PONG-04 and the fact that
   headless input is injected through validated key events.
5. Run the existing GFX gate before starting model code.

**Exit gate:** reviewed discovery/contracts, frozen key/state/geometry rules,
and an explicit queue-order design with no C ABI expansion.

**DbC:** `require discovery_reviewed && gfx_baseline_green; ensure pong_contract_freeze: key_encoding_frozen && state_values_frozen && geometry_and_speed_bounds_frozen && queue_order_specified && no_new_platform_operation; invariant pong_contract_boundary: clauses_pure && body_checks_explicit && no_native_claim`.

### PONG-01 — Implement the pure-NINA game model

**Status:** complete; deterministic model and physics gates pass.

**Dependencies:** PONG-00.

Tasks:

1. Create `lib/pong.nina` with scalar `PongGame` state, the invariants from
   `docs/pong_contracts.md` §2, and the non-queueing `PongInput` validator from
   §3.
2. Implement checked initialization, centered serve/reset, human movement
   clamping, deterministic CPU movement, key press/release handling, pause,
   reset, and game-over transitions.
3. Implement `step` with checked next-position arithmetic, top/bottom bounce,
   paddle AABB response, scoring/reset, and the documented update order.
4. Keep all model operations free of native calls and per-frame allocation.
5. Add `tests/golden/pong_model.rb` and `.expect` for initialization, wall
   bounce, paddle collision, CPU clamp, scoring/reset, pause, game over, and
   invalid input. Add negative contract cases and contracts-off body-safety
   cases.

**Exit gate:** the pure model passes deterministic AST and contracts-off
bytecode golden tests without opening a GFX session.

**DbC:** `require pong_contract_freeze; ensure pong_model_valid: geometry_invariants_hold && checked_physics && deterministic_cpu && scoring_reset_inside && input_state_consistent && no_native_calls; invariant pong_model_boundary: scalar_contract_state && no_per_frame_allocation && no_tunneling_at_frozen_speeds`.

### PONG-02 — Correct queued GFX input and implement the renderer

**Status:** complete; FIFO, filtering, pixel, and invalid-surface gates pass.

**Dependencies:** PONG-01.

Tasks:

1. In `lib/gfx.nina`, make `GFX#poll` drain the NINA queue before native poll;
   preserve FIFO order, empty-queue `nil`, and bounded capacity.
2. Add the enqueue/poll body checks and negative tests for malformed events,
   overflow, closed sessions, and quit preservation. Do not change the C ABI.
3. Implement `PongRenderer` using `GFXSurface#clear`, `fill_rect`, and the
   existing ASCII font for scores. Validate surface geometry, format, stride,
   and `Bytes` length before drawing.
4. Add `tests/golden/pong_input.rb` and `tests/golden/pong_render.rb` with
   expected output; include clipping and invalid-surface negative cases.
5. Run the existing GFX gate to prove the queue correction did not regress
   adapter, session, or contract behavior.

**Exit gate:** queued key events are delivered FIFO before native events, and
Pong rendering passes golden pixel/clipping tests with no new platform call.

**DbC:** `require pong_model_valid && gfx_baseline_green; ensure pong_input_render_valid: queued_events_fifo && native_poll_only_when_empty && malformed_events_rejected && overflow_explicit && renderer_bounds_checked && seven_platform_operations_only; invariant pong_render_boundary: no_model_native_calls && no_partial_write_on_invalid_surface`.

### PONG-03 — Run the bounded headless Pong example

**Status:** complete; the bounded headless application and execution-mode matrix pass.

**Dependencies:** PONG-02.

Tasks:

1. Create `examples/pong.nina`: open a 160×120 headless GFX session, create the
   game/input/renderer, inject a deterministic script of key press/release
   events, and run a hard-bounded frame loop.
2. For each frame, poll input, update when running, render, present, and pace
   with the existing monotonic fake clock/`GFXPacer`; honor quit and the frame
   limit.
3. Close the session on normal termination and print deterministic scalar
   final state for the golden fixture. Do not add a frame-hash builtin; use
   golden pixels/state and existing C statistics where appropriate.
4. Add `tests/graphics/pong_headless.expect` for `examples/pong.nina`, plus
   `tests/run_pong.sh` covering AST, contracts-off bytecode, checked fallback,
   and serialized class/definition-only `lib/pong.nina` loading where supported.
5. Run positive and negative lifecycle tests: short buffer, closed handle,
   malformed event, queue overflow, quit, and normal close.

**Exit gate:** a finite headless Pong program runs, draws/presents frames,
processes scripted input, reaches the expected final state, and closes
cleanly. This is not a visible-window claim.

**DbC:** `require pong_input_render_valid; ensure pong_headless_running: finite_frames_executed && scripted_input_processed && frames_presented && deterministic_final_state && normal_close && invalid_inputs_rejected; invariant pong_headless_boundary: reusable_framebuffer && bounded_queue && fake_time_deterministic && no_visible_or_physical_input_claim`.

### PONG-04 — Observe native interactive Pong

**Status:** automated native acceptance passes; manual visual and
physical-keyboard acceptance remains open. No manual observation is claimed.

**Dependencies:** PONG-03, the implemented GFX-05 backend, a successful native
build, and the passing automated `tests/run_graphics_macos.sh` gate.

**Contract addendum:** `docs/macos_contracts.md` §§4–7 defines native input,
application, evidence, and verification contracts.

Tasks:

1. Keep the native backend behind the existing seven-call ABI; the AppKit
   backend translates physical keys to the Pong key table. Backend implementation
   and build integration belong to GFX-05, not this stage.
2. `examples/pong_native.nina` reuses the same game model/renderer with an
   interactive-until-quit loop and `--bounded N` automation. It applies the
   resize/output-geometry and computed presentation-rectangle rules.
3. `tests/run_pong_macos.sh` covers AST/bytecode compilation and deterministic
   injected start, movement, pause/resume, quit, presentation, and close. Keep
   headless golden tests as the deterministic CI gate.
4. The bounded native application and `tests/run_pong_macos.sh` pass. Record
   separate manual observations for physical `w`/`s`, space, `p`, `q`, resize,
   window close, and cleanup. Record vsync separately; never make the game
   contract depend on it.

**Exit gate:** `sh tests/run_pong_macos.sh` passes with real native execution
(observed), automated event/cleanup tests pass without changing the portable
model, and manual window/physical-keyboard behavior is recorded separately.
The automated portion is green; the full gate remains open pending manual
observation. Compile-only success or a skip status `77` does not satisfy it.

**DbC:** `require pong_headless_running && gfx05_backend_accepted; ensure pong_native_interactive: physical_keys_translated && window_presented && pause_quit_resize_observed && bounded_automation_valid && cleanup_ordered && core_model_unchanged; invariant pong_native_boundary: native_affinity_documented && no_hidden_platform_operations && no_vsync_assumption && evidence_distinguished && no_target_or_hardware_claim`.

### PONG-05 — Optional Tab5/target integration

**Status:** host-testable C17 Pong core/tests and a source-only pure-C
ESP-IDF/BSP reference are implemented; target integration and hardware
acceptance remain blocked/pending. Gate 0 and the target GFX/VM prerequisites
remain open.

**Dependencies:** PONG-04 for a hardware claim, the complete Tab5 hardware
Gate 0, the target GFX contract, and the selected target feature/compatibility
manifest. See [`NiNa_OS/docs/PONG_DISCOVERY.md`](../NiNa_OS/docs/PONG_DISCOVERY.md),
[`NiNa_OS/docs/PONG_CONTRACTS.md`](../NiNa_OS/docs/PONG_CONTRACTS.md), and
[`NINAOS_STAGE7_CODING_PLAN.md`](NINAOS_STAGE7_CODING_PLAN.md), and
[`NiNa_OS/docs/TARGET_PONG_MANIFEST.md`](../NiNa_OS/docs/TARGET_PONG_MANIFEST.md).

The portable core and host tests are complete for this pass; the ESP-IDF
reference is source-only and has not been built or run on a Tab5.

Tasks:

1. Complete the discovery's readiness matrix and select an extended target
   NINA route, an explicitly named freestanding target C port, or a separately
   labeled pure-C ESP-IDF/BSP reference; do not silently claim that
   `pong_native.nina` runs on NBC2 or that ESP-IDF is freestanding NiNa_OS.
2. Define the target key mapping, framebuffer placement, panel orientation,
   timer/input services, and target bytecode feature manifest.
3. Reuse the portable C17 Pong core where the target profile supports it; keep
   hosted libc, host pointers, and unsupported builtins out of the target image.
4. Produce a reproducible target build, map/size report, and explicit
   unsupported results for unsupported features.
5. Observe panel, input, timer, cache/DMA behavior, and failure paths on the
   exact hardware; save observations separately from headless tests.

**Exit gate:** reproducible target evidence and observed hardware behavior, or
an explicit unsupported result. A pure-C ESP-IDF reference must have its own
build and hardware report and cannot substitute for NINA-source or freestanding
target evidence. No target claim is made from hosted execution.

**DbC:** `require hardware_gate0_complete && target_feature_manifest_approved && pong_native_interactive; ensure pong_target_valid: (target_build_reproducible && memory_layout_measured && panel_input_timer_observed) || unsupported_explicit; invariant pong_target_boundary: freestanding_image && checked_framebuffer_bounds && no_hosted_dependencies_or_unvalidated_hardware_claim`.

## 5. Test matrix

| Layer | Required coverage | Gate |
|---|---|---|
| Contract review | Whitelist compliance, scalar `old(...)`, body-only array/native checks | PONG-00 |
| Pure model | Initialization, movement, wall/paddle collision, CPU, scoring/reset, pause/over | PONG-01 |
| GFX input | FIFO queue drain, native fallback, malformed events, overflow, close | PONG-02 |
| Renderer | Geometry, clipping, scores, invalid surface/pitch/length | PONG-02 |
| Headless application | Scripted keys, finite frames, presentation, fake time, final state, close | PONG-03 |
| Execution modes | AST, contracts-off bytecode, checked fallback, serialized class-only require | PONG-03 |
| Native interactive | Physical keys, window, resize/close, cleanup | PONG-04 |
| Target | Manifest, build/map, panel/input/timer/cache, unsupported results | PONG-05 |

## 6. Verification commands

After each stage, run the relevant existing gates and the new Pong gate:

```sh
make test
make test-asan
sh tests/run_golden_bc.sh
sh tests/run_golden_native.sh
sh tests/run_golden_aot.sh
sh tests/run_graphics.sh
sh tests/run_pong.sh
```

For a start-to-end rerun, each hosted exit has its own acceptance gate:

| Exit | Acceptance command |
|---|---|
| PONG-00 | `make test && sh tests/run_graphics.sh` |
| PONG-01 | `PONG_STAGE=01 sh tests/run_pong.sh` |
| PONG-02 | `PONG_STAGE=02 sh tests/run_pong.sh && sh tests/run_graphics.sh` |
| PONG-03 | `PONG_STAGE=03 sh tests/run_pong.sh` |
| Complete hosted Pong matrix | `sh tests/run_pong.sh` |

`PONG_STAGE` defaults to `all`; selecting `01`, `02`, or `03` runs only that
stage's fixtures. Native interactive gates use the opt-in native build; both
automated commands have now passed:

```sh
make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos -j2 \
  build-macos/NINA-78 build-macos/native_gfx_macos
sh tests/run_graphics_macos.sh
sh tests/run_pong_macos.sh
```

The scripts return `77` for an explicit skip (`NINA_MACOS_SKIP=1` or a
non-macOS host); missing binaries and failed native checks return failure.

Target stages remain separate deliverables. The Tab5 host model may be run with
`make -C NiNa_OS test`, but that is not a hardware acceptance result while
`NiNa_OS/board/tab5/manifest.md` Gate 0 is open.

## 7. Final acceptance checklist

- [x] PONG-00 contracts and key/queue rules are reviewed and frozen.
- [x] The pure model passes deterministic positive and negative tests.
- [x] Queued GFX input is drained FIFO before native polling.
- [x] Renderer passes golden pixels and invalid-surface tests.
- [x] A bounded headless Pong runs, presents, processes scripted input, and
  closes cleanly.
- [x] AST/bytecode/fallback/serialized class-only require behavior is explicit.
- [ ] GFX-05 automated native gate passes; manual visual/physical acceptance remains open.
- [ ] PONG-04 automated native gate passes; manual interactive acceptance remains open.
- [ ] Tab5/target claims remain blocked until their hardware and format gates
  pass.

## 8. Consolidated DbC contract

**Hosted Pong DbC (PONG-00 through PONG-03):** `require pong00_through_pong03_prerequisites_ordered; ensure hosted_pong_running: pong_contract_freeze && pong_model_valid && pong_input_render_valid && pong_headless_running; invariant hosted_pong_integrity: seven_platform_operations_only && pure_nina_game_model && bounded_event_queue && reusable_framebuffer && no_unvalidated_native_claim`.

**Full Pong DbC (later gates remain pending/blocked):** `require pong00_through_pong05_prerequisites_ordered; ensure pong_example_complete: hosted_pong_running && (native_gate_evidenced || explicitly_pending) && (target_gate_evidenced || explicitly_blocked); invariant pong_integrity: checked_memory_and_input && deterministic_integer_physics && no_unvalidated_target_or_hardware_claim`.

The per-stage predicates and the method/invariant catalog in
`docs/pong_contracts.md` remain the authoritative review contract. Runtime
checks and tests are required before any implementation is marked complete.
