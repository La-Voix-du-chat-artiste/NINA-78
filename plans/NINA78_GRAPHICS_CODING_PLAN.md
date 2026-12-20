# NINA78_GRAPHICS_CODING_PLAN — hosted NINA-78 GFX core

- **Status:** the hosted headless milestone (GFX-00 through GFX-04) is green.
  The GFX-05 native macOS backend, private synthetic harness, and acceptance
  scripts pass their automated native checks; manual visual/physical acceptance
  remains open. Tab5 (GFX-06) and target bytecode (GFX-07) remain separate,
  gated work.
- **Source:** [`NINA_GRAPHICS_DISCOVERY.md`](../NINA_GRAPHICS_DISCOVERY.md).
- **Native discovery:** [`GFX05_PONG04_DISCOVERY.md`](../GFX05_PONG04_DISCOVERY.md).
- **Native contracts:** [`docs/macos_contracts.md`](../docs/macos_contracts.md).
- **Scope:** hosted NINA-78 first, followed by native macOS and gated Tab5/target
  integration behind the same interface.
- **Prerequisites:** the existing NINA-78 build and test suite must be green
  before the first increment; Tab5 work additionally requires its hardware Gate
  0 manifest.
- **Naming:** `NINA_GFX_*` is the public C platform ABI, `GFX_*` is private
  backend implementation, and `GFX` is the NINA library/class.

## 1. Objective

Implement the discovery as a small, testable graphics stack:

1. a compact mutable byte value for NINA surfaces;
2. a pure-NINA `lib/gfx.nina` library for surfaces, drawing, geometry, text,
   events, and pacing;
3. a thin native adapter with opaque session ownership;
4. exactly seven public C platform operations;
5. a deterministic headless backend, then a native macOS backend;
6. later, a freestanding Tab5 backend and a separately validated target
   bytecode profile.

The first usable milestone is a headless NINA program that draws into a byte
surface, presents a frame, polls scripted events, and closes cleanly. A visible
macOS window is a later milestone, not a prerequisite for the portable core.

### 1.1 Non-goals for the initial hosted milestone

- A complete window manager, full 2D renderer, image decoder, or arbitrary
  Unicode font system.
- Raw-pointer foreign calls or an untyped generic native-call builtin.
- A production Tab5 image, DSI validation, PMP claim, or target bytecode claim.
- Per-frame allocation of tagged arrays or arena buffers during steady-state
  distinct-surface rendering; a shared-buffer `blit` may allocate one checked
  temporary `Bytes` to define overlap behavior.
- A third-party windowing dependency in the NINA core.

## 2. Frozen interface to implement

The implementation must not add public platform operations beyond these seven.
The implemented hosted header is `src/gfx.h`; its hosted layout is frozen at
G0. Later backends must implement this same interface or return an explicit
unsupported status.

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

| Type or rule | Required content |
|---|---|
| `NinaGfxConfig` | Logical width/height, pixel format, flags, optional title |
| `NinaGfxInfo` | Logical and actual output dimensions, negotiated format/capabilities |
| `NinaGfxFrame` | Transient pixel pointer, source dimensions/pitch/format, destination rectangle, background color |
| `NinaGfxEvent` | Fixed-size type tag and bounded payload; no retained text pointer |
| `NinaGfxRect` / `NinaGfxColor` | Fixed-width rectangle and RGBA color |
| Statuses | `OK`, `INVALID`, `STATE`, `LIMIT`, `OVERFLOW`, `UNSUPPORTED`, `IO`, `OOM` |
| Formats | RGB565 and RGBA8888 initially; exact bit/byte order frozen at G0 |
| Events | `NONE`, `QUIT`, `CLOSE`, `RESIZE`, `KEY`, `TEXT`; pointer/touch shapes are reserved extensions and are not fabricated by the headless backend |
| Time | Monotonic nanoseconds, session-scoped; no wall clock or versusync promise |
| Errors | Last diagnostic for the calling thread; hosted sessions use a mutex-protected pool and thread-local error state |

`OPEN` creates all session resources. `CLOSE` releases them and cleans up
partial initialization internally on failure. `PRESENT` consumes or copies the
supplied bytes synchronously. `POLL` is nonblocking and returns `NONE` with
`OK` when no event is pending. No host pointer, `size_t`, `FILE *`, or native
structure dump may enter bytecode.

### 2.1 NINA adapter boundary

The native adapter exposes checked builtins `gfx_open`, `gfx_present`,
`gfx_poll`, `gfx_now_ns`, `gfx_sleep_ns`, `gfx_close`, and `gfx_error`. These
are bindings to the same seven C operations, **not** a second platform API.
Their names and value conversion rules are frozen at G0.

The adapter must convert between NINA values and C structs explicitly:

- a `Bytes` value supplies pixel storage and its length is checked against the
  session geometry, format, and pitch;
- an opaque session value supplies the native handle without exposing a raw
  pointer to NINA;
- frame destination/background values are converted with checked integer and
  byte-range rules;
- events become bounded NINA arrays/strings, with `nil` representing no event;
- errors become NINA diagnostics or `nil`, never a silent success.

The frozen hosted adapter shapes are:

| Builtin | NINA shape and result |
|---|---|
| `gfx_open(width, height, format, flags, title)` | Returns `[session, info]`; `info` is `[width, height, output_width, output_height, format, flags]` |
| `gfx_present(session, bytes, pitch, x, y, w, h, r, g, b, a)` | Returns `true` on success; checks the complete source buffer and destination |
| `gfx_poll(session)` | Returns `nil` or a bounded event array: `[type]`, `[type, width, height]`, `[type, key, pressed]`, `[type, text]`, `[type, x, y, buttons]`, or `[type, x, y, id, down]` |
| `gfx_now_ns(session)` / `gfx_sleep_ns(session, duration)` | Return a timestamp / boolean status |
| `gfx_close(session)` / `gfx_error()` | Return boolean status / diagnostic String or `nil` |

Formats are RGB565 = `1` and RGBA8888 = `2`; flags are text input = `1`,
headless = `2`, and double buffering = `4`. The hosted backend currently
accepts only headless, non-double-buffered sessions, with a 16-session pool,
fake monotonic time, FNV frame hashing, and scripted text event `"ok"` when
text input is enabled.

Do not implement a generic `gfx_call` or raw memory-address builtin.

## 3. Design by Contract specification

The contracts in this section are normative implementation contracts. The
per-phase `DbC` lines later in the plan are phase-exit predicates; they do not
replace the method and ABI contracts below.

### 3.1 Contract layers and language boundary

Two layers are required:

1. **C/body contracts** for native pointers, `Bytes`, opaque sessions, statuses,
   resource ownership, event payloads, and hardware behavior.
2. **NINA clauses** for object state that the current pure contract evaluator
   can express.

The current NINA whitelist permits literals, `self`, parameters, `@ivars`,
`result`, `old(...)`, arithmetic/comparison/logical operators, and `length` or
`size` only on String and Array values. It does **not** permit `Bytes#length`,
array indexing, user method calls, or native-handle inspection in a clause.
The NINA skeletons below therefore use numeric shadow ivars such as
`@capacity` and `@count`; the body must additionally check the actual `Bytes`
length and event types.

Use `old(@scalar)` for history. `old(@bytes)` or `old(@session)` is only a
shallow reference capture and is not a history of their contents. A failed
`require` prevents the body; a failed `ensure` or `invariant` is an error after
the relevant boundary. Arithmetic overflow while evaluating a clause propagates
as an error, so constructors and methods with size, rectangle, or deadline
arithmetic must perform checked operations before storing values.
`--contracts=off` disables clauses, never the C/body memory and handle checks.

For contract clarity, the NINA skeletons assume successful mutating methods
return `true` and failures raise. If an implementation instead returns a status
or `self`, its body contract must define that result explicitly; do not leave a
false `result == true` clause in the code.

### 3.2 C ABI contracts

The following notation is for C/body verification, not NINA clause syntax.
`open(s)` means a live session, `valid_frame(s, f)` includes matching session
geometry/format, readable source bytes, checked pitch, and an in-bounds
destination, and `error_set` means the current context has a diagnostic.

| Operation | Required precondition | Required postcondition | Invariant / failure rule |
|---|---|---|---|
| `NINA_GFX_OPEN` | `config`, `out_session`, and `out_info` are valid; dimensions, format, and flags are supported; size products are checked | `OK` implies a live session, valid info whose logical dimensions match the config, positive output geometry, and created resources; non-`OK` implies `*out_session == NULL`, unchanged info, and no retained resources | Partial initialization is cleaned up; failure sets `error_set` |
| `NINA_GFX_CLOSE` | `open(session)` | `OK` implies closed session and `resources_released(session)`; non-`OK` sets `error_set` and causes no memory corruption | A successfully closed handle is never reused; a double close is rejected |
| `NINA_GFX_PRESENT` | `open(session)` and `valid_frame(session, frame)` | `OK` implies the frame was consumed synchronously and the session remains open; non-`OK` leaves the session open and sets `error_set` | No out-of-bounds access or borrowed-pointer retention; visible output may be partial after a device error |
| `NINA_GFX_POLL` | `open(session)` and non-null `out_event` | `OK` initializes a valid event; `NONE` implies no pending event; a non-`NONE` event is valid and consumed; non-`OK` sets `error_set` | Nonblocking; event text/payload remains within fixed limits; no stale event on failure |
| `NINA_GFX_NOW_NS` | `open(session)` and non-null `out_ns` | `OK` implies `*out_ns` is monotonic relative to the session's previous timestamp; non-`OK` leaves `*out_ns` unchanged | Timestamp is monotonic, never wall-clock time |
| `NINA_GFX_SLEEP_NS` | `open(session)`, valid clock, and checked duration/deadline arithmetic | `OK` implies `now_after >= now_before + duration` using checked arithmetic; zero duration returns immediately; non-`OK` sets `error_set` | No busy-wait; if the backend cannot guarantee elapsed time, it returns an error rather than silent early success |
| `NINA_GFX_ERROR` | No session precondition | `NULL` implies no current diagnostic; non-null implies a bounded valid diagnostic string | String lifetime ends at the next API call in the same context; `ERROR` itself does not clear it |

A failed API call sets the current diagnostic; a successful call clears it.
This rule is to be frozen at G0. All session operations share the invariant that
invalid handles, use-after-close, and cross-arena session sharing are rejected.

### 3.3 NINA contracts for `GFXSurface`

The following is the contract skeleton for the implemented methods. The
constructor must perform checked products before assigning the numeric ivars.
The body must also enforce `bytes_length(@bytes) == @capacity`; that check
cannot be written as a current NINA clause.

```text
class GFXSurface
  invariant dimensions_positive: @width > 0 && @height > 0
  invariant bytes_per_pixel_valid: @bytes_per_pixel == 2 || @bytes_per_pixel == 4
  invariant stride_valid: @stride >= @width * @bytes_per_pixel
  invariant capacity_valid: @capacity >= @stride * @height

  def initialize(width, height, stride, bytes_per_pixel, capacity)
    require dimensions_valid: width > 0 && height > 0
    require bytes_per_pixel_valid: bytes_per_pixel == 2 || bytes_per_pixel == 4
    require stride_valid: stride >= width * bytes_per_pixel
    require capacity_valid: capacity >= stride * height
    @width = width
    @height = height
    @stride = stride
    @bytes_per_pixel = bytes_per_pixel
    @capacity = capacity
    @bytes = Bytes.new(capacity)
    # body-only: bytes_length(@bytes) == capacity
  end

  def set_pixel(x, y, r, g, b, a)
    require coordinates_inside: x >= 0 && y >= 0 && x < @width && y < @height
    require color_bytes: r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255 && a >= 0 && a <= 255
    ensure geometry_unchanged: @width == old(@width) && @height == old(@height) && @stride == old(@stride) && @capacity == old(@capacity)
    ensure write_reported: result == true
    # body-only: checked pixel offset; after success pixel_at(x, y) is the requested color
  end

  def fill_rect(x, y, w, h, r, g, b, a)
    require rectangle_nonnegative: x >= 0 && y >= 0 && w >= 0 && h >= 0
    require rectangle_inside: x + w <= @width && y + h <= @height
    require color_bytes: r >= 0 && r <= 255 && g >= 0 && g <= 255 && b >= 0 && b <= 255 && a >= 0 && a <= 255
    ensure geometry_unchanged: @width == old(@width) && @height == old(@height) && @stride == old(@stride) && @capacity == old(@capacity)
    ensure write_reported: result == true
    # body-only: every pixel in the rectangle has the requested color; pixels outside are unchanged
  end

  def clear
    ensure geometry_unchanged: @width == old(@width) && @height == old(@height) && @stride == old(@stride) && @capacity == old(@capacity)
    ensure clear_reported: result == true
    # body-only: every active pixel/byte is cleared, including padding policy
  end
end
```

### 3.4 NINA contracts for geometry, font, events, and sessions

```text
class GFXGeometry
  def fit(source_width, source_height, output_width, output_height)
    require source_dimensions_positive: source_width > 0 && source_height > 0
    require output_dimensions_positive: output_width > 0 && output_height > 0
    ensure destination_nonempty: @dst_width > 0 && @dst_height > 0
    ensure destination_inside: @dst_x >= 0 && @dst_y >= 0 && @dst_x + @dst_width <= output_width && @dst_y + @dst_height <= output_height
    ensure fit_reported: result == true
    # body-only: aspect error is within the G0 rounding bound; centering and letterbox policy are explicit
  end
end

class GFXFont
  invariant cell_dimensions_positive: @cell_width > 0 && @cell_height > 0
  invariant glyph_cache_bounded: @glyph_count >= 0 && @glyph_count <= @capacity

  def initialize(cell_width, cell_height, capacity)
    require cell_dimensions_positive: cell_width > 0 && cell_height > 0
    require capacity_nonnegative: capacity >= 0
    @cell_width = cell_width
    @cell_height = cell_height
    @capacity = capacity
    @glyph_count = 0
    # body-only: glyph(c) supports documented ASCII and reports unsupported input explicitly
  end
end

class GFXEventQueue
  invariant capacity_positive: @capacity > 0
  invariant count_bounded: @count >= 0 && @count <= @capacity

  def initialize(capacity)
    require capacity_positive: capacity > 0
    @capacity = capacity
    @count = 0
  end

  def push(event)
    require room_available: @count < @capacity
    require event_present: event != nil
    ensure count_incremented: @count == old(@count) + 1
    ensure push_reported: result == true
    # body-only: validate event type/payload; append at tail and preserve critical-event policy
  end

  def poll
    ensure empty_or_one_removed: (old(@count) == 0 && @count == 0 && result == nil) || (old(@count) > 0 && @count == old(@count) - 1 && result != nil)
    # body-only: result is the oldest event; remaining FIFO order is preserved
  end
end

class GFX
  invariant session_state_consistent: (@open && @session != nil) || (!@open && @session == nil)
  invariant dimensions_valid_when_open: !@open || (@width > 0 && @height > 0 && @output_width > 0 && @output_height > 0)

  def initialize(width, height)
    require dimensions_valid: width > 0 && height > 0
    @width = width
    @height = height
    @output_width = 0
    @output_height = 0
    @open = false
    @session = nil
    @last_now = 0
  end

  def open
    require not_open: !@open
    ensure open_state: @open && @session != nil && result == true
    ensure output_dimensions_valid: @output_width > 0 && @output_height > 0
  end

  def present(x, y, w, h)
    require session_open: @open && @session != nil
    require destination_inside: x >= 0 && y >= 0 && w > 0 && h > 0 && x + w <= @output_width && y + h <= @output_height
    ensure session_remains_open: @open && @session != nil && result == true
  end

  def close
    require session_open: @open && @session != nil
    ensure closed_state: !@open && @session == nil && result == true
  end

  def now
    require session_open: @open && @session != nil
    ensure monotonic: result >= old(@last_now)
    # body-only: store the returned timestamp in @last_now
  end

  def sleep(duration)
    require session_open: @open && @session != nil
    require duration_nonnegative: duration >= 0
    ensure time_advanced: @last_now >= old(@last_now) + duration
    ensure sleep_reported: result == true
    # body-only: checked deadline addition/native status; store the post-sleep timestamp in @last_now
  end
end
```

Queue coalescing is a separate body policy: it must not violate the `push`
contract for text or quit events, and resize coalescing must have its own
reviewed postcondition. Event type and payload checks remain in the body because
NINA clauses cannot inspect arbitrary event arrays.

### 3.5 Body-only contracts that must not be weakened

| Contract | Required implementation check |
|---|---|
| `Bytes.new(length)` | `length >= 0`, configured maximum, successful arena allocation, fixed resulting length, and no native pointer exposure |
| `Bytes#[]` | Normalize any supported negative index; return the byte in range and `nil` out of range without writing |
| `Bytes#[]=` | Require an in-range index and integer `0..255`; on success change only that byte and preserve length; on failure preserve the buffer |
| Value semantics | `Bytes` and session equality use identity; cross-arena deep copy is refused; serialization is explicitly unsupported or versioned |
| Pixel conversion | RGB565/RGBA8888 conversion preserves the documented channels and byte order within the specified rounding rule; golden round-trip tests are required |
| Surface storage | `bytes_length(@bytes) == @capacity`, valid stride/format, checked pixel offsets, and no write outside the active buffer |
| Geometry | `fit` returns a nonempty rectangle inside the output; aspect error stays within the G0 rounding bound and centering/letterbox policy is explicit |
| Drawing results | After `set_pixel`, `fill_rect`, and `clear`, golden tests verify the requested pixels and preservation outside the affected region |
| Blit | Copy raw source bytes for the matching format; validate both buffer lengths and geometry before writing; use a checked temporary when source and destination share a `Bytes` buffer so overlap is deterministic |
| Text rendering | Validate ASCII/glyph availability, cursor bounds, wrapping, and scrolling; golden tests verify pixels because clauses cannot inspect them |
| Event delivery | Validate the array and every payload with `value_type` before indexing/comparison; preserve text/quit events, report overflow explicitly, append at tail, and return the oldest event first |
| Clock conversion | Check `uint64`-to-NINA-integer conversion and deadline addition for overflow; never wrap a timestamp or duration silently |
| Session lifecycle | Validate opaque handle ownership, close state, actor/arena isolation, and resource counts after partial open/close |
| Bytecode/target boundary | Validate handles and fixed-width fields; reject native pointers, malformed images, and unsupported features before execution |

### 3.6 Contract verification requirements

Each contract must have a negative test as well as a success test:

- a failed `require` leaves the body and observable state untouched;
- a failed `ensure` or `invariant` produces the documented diagnostic;
- scalar `old(...)` captures preserve pre-call history, while reference captures
  are not used to prove mutation history;
- invalid bytes, handles, pitches, rectangles, event payloads, and target images
  are rejected by body/C checks even with `--contracts=off`;
- AST and bytecode execution produce the same contract outcomes;
- overflow in a clause propagates as an error rather than being converted to a
  false predicate.

### 3.7 Native macOS/PONG-04 contract addendum

`docs/macos_contracts.md` is the normative addendum for GFX-05 and PONG-04.
It adds native build/threading, resource ownership, event overflow, resize
geometry, bounded automation, and evidence contracts without weakening the
hosted contracts above.

## 4. Implemented and planned paths

The hosted files below exist and were reviewed before editing. The native
macOS entries pass automated runtime checks but still require manual acceptance;
Tab5 entries remain planned gates, not claims that those backends exist.

```text
src/
  gfx.h                    public NinaGfx types, statuses, and seven declarations
  gfx.c                    shared validation, session pool, and headless backend
  gfx_internal.h           private headless statistics and arena cleanup hooks
  gfx_backend.h            private backend dispatch interface and test hook
  gfx_macos.m              single Objective-C AppKit implementation
  bytes.h / bytes.c        compact fixed-length mutable byte value
  value.h / value.c        Bytes and opaque-session tags/accessors
  builtins.c               checked graphics adapter bindings and value_type
  resolve.c                builtin/pseudo-class allowlist updates
  eval.c / bcvm.c          Bytes indexing and native dispatch
  codegen.c / contract.c   bytecode lowering and contract ownership
  embed.c / aot.c          checked AST fallback and graphics AOT fallback
  llvmaot.c / native_arm64.c  explicit unsupported/fallback paths
lib/
  gfx.nina                 pure-NINA GFX/Surface/Font/EventQueue/Pacer library
tests/
  unit/bytes_test.c        allocation, indexing, bounds, OOM, value semantics
  unit/gfx_test.c          ABI validation and headless backend contract tests
  native_gfx_macos.c       private native synthetic lifecycle/overflow harness
  golden/gfx_*.rb          NINA grammar fixtures using the repository convention
  golden/gfx_*.expect      deterministic output/golden results
  run_graphics.sh          end-to-end hosted headless graphics gate
  run_graphics_macos.sh    optional native visual/smoke gate
  run_pong_macos.sh        optional native bounded Pong gate
examples/
  gfx_headless.nina        small headless drawing/event/pacing program
  gfx_native.nina          native open/present/clock/sleep/close smoke
  pong_native.nina         native interactive/bounded Pong entrypoint
docs/
  graphics.md              API, ownership, formats, limitations, and measurements
NiNa_OS/                   later target-only paths; no hosted target claim
```

GFX-05 uses a conditional `Makefile` entry for `src/gfx_macos.m`, the native
harness, and AppKit/Foundation/CoreGraphics linkage. The opt-in is
`NINA78_GFX_MACOS=1` with `BUILD=build-macos`; the default build remains
headless. The single Objective-C implementation unit is recorded in
`GFX05_PONG04_DISCOVERY.md`.

`Bytes` is implemented as the generic fixed-length arena value; a future
graphics-specific buffer would need the same ownership and indexing rules.
Do not substitute `Array` or the existing double-only `Vector` for pixels.

## 5. Implementation increments

Each increment must leave a compilable, tested state. A later increment must
not start while its prerequisite gate is red.

### GFX-00 — G0: freeze the ABI and ownership contract

**Status:** completed for the hosted headless ABI.

**Dependencies:** discovery review and current runtime test baseline.

Tasks:

1. Write `src/gfx.h` with fixed-width types, statuses, limits, and the seven
   declarations above.
2. Freeze RGB565/RGBA8888 bit order, row pitch rules, destination coordinates,
   event key encoding, text limits, and resize semantics.
3. Decide and document `Bytes` and opaque-session ownership, arena/GC rules,
   actor isolation, close semantics, and error-context lifetime.
4. Add C contract tests for null outputs, zero/overflowing dimensions, invalid
   formats, invalid pitches, and invalid destinations.
5. Record the selected headless test-double interface; do not implement a
   native window in this increment.
6. Review and freeze the contracts in §3, including diagnostic clearing,
   method result conventions, and the C/body-only checks.

**Exit gate:** reviewed ABI specification, exactly seven public operations,
explicit ownership/error rules, and passing validation tests.

**DbC:** `require discovery_reviewed && runtime_value_policy_approved; ensure abi_frozen: seven_public_operations_only && fixed_width_layouts && ownership_error_rules_documented; invariant gfx_boundary: no_host_pointers_in_bytecode && no_silent_unsupported_format_conversion`.

### GFX-01 — G1a: add compact `Bytes` runtime storage

**Status:** completed and unit/golden tested.

**Dependencies:** GFX-00.

Tasks:

1. Add `SpBytes` and `SP_VAL_BYTES` with arena-owned fixed-length storage.
   Allocate through `sp_arena_alloc_array`; never allocate pixel storage with
   `malloc`, `calloc`, or `realloc` outside the arena.
2. Add constructors/accessors, identity equality, checked deep-copy refusal
   across incompatible arenas, and an explicit textual/serialization policy.
   Do not silently serialize native pointers.
3. Implement `Bytes.new(length)`, `length`, `size`, `[]`, and `[]=` using the
   existing native-value/dispatch patterns. A zero-length value is valid; a
   fixed buffer never grows on index `length`.
4. Support checked negative indices if consistent with the existing index
   policy; otherwise reject them explicitly. Reads outside the buffer return
   `nil`; writes outside `0..length-1` raise `SP_ERR_INDEX`. Writes accept only
   integer bytes `0..255`.
5. Wire AST and bytecode index paths (`eval.c` and `bcvm.c`) without adding a
   new opcode when the existing `OP_INDEX`/`OP_INDEX_SET` dispatch is sufficient.
   Audit value copy, MasgPack, AOT, actor, and GC tag switches.
6. Add unit and golden tests for allocation, zero length, negative indices,
   out-of-bounds access, invalid byte values, OOM, identity, and cross-arena
   copy refusal.

**Exit gate:** `Bytes` works in the supported hosted execution modes, with
checked bounds and no allocation outside the arena.

**DbC:** `require abi_frozen && bytes_allocation_policy_approved; ensure bytes_valid: fixed_length && checked_indexing && byte_range_enforced && arena_ownership_preserved; invariant bytes_memory: no_raw_pointer_exposed && no_unsupported_serialization && cross_arena_copy_explicitly_refused`.

### GFX-02 — G1b: implement the pure-NINA portable core

**Status:** completed for the hosted portable algorithms, including raw blit
and checked event payload validation.

**Dependencies:** GFX-01. Native session support is not required for surface
algorithm tests; clock and event inputs can be injected as integers/arrays.

Tasks:

1. `lib/gfx.nina` provides `GFXSurface`, `GFXGeometry`, `GFXFont`,
   `GFXEventQueue`, `GFXPacer`, and `GFX`. Use `GFX.new(...)` and instance
   methods; ordinary NINA classes do not support `GFX.open(...)` class methods.
2. Implement surface invariants: nonzero dimensions, checked stride, format,
   and sufficient `Bytes` length. Reuse the same buffer for subsequent frames.
3. Implement clear, fill rectangle, set/get pixel, blit, clipping, and
   RGB565/RGBA8888 conversion with explicit byte order.
4. Implement aspect-preserving destination calculation and letterbox geometry
   using checked integer arithmetic. Return explicit errors for overflow or
   empty output instead of wrapping coordinates.
5. Implement ASCII-first glyph rendering, cursor movement, wrapping, and
   scrolling. Record font provenance/license if a font is added.
6. Implement a fixed-capacity event queue. Coalesce resize/pointer events where
   allowed; never silently discard text or quit events. Overflow returns an
   explicit limit/error.
7. Implement pure deadline calculations with injected timestamps: previous
   deadline plus frame interval, checked addition/subtraction, late-frame and
   early-wakeup handling. Native clock calls are connected in GFX-03.
8. Add golden fixtures for geometry, clipping, pixel conversion, text layout,
   queue overflow, and pacing. Run them in AST mode and, where the existing
   bytecode feature set supports them, bytecode mode.

**Exit gate:** portable algorithms pass deterministic NINA golden tests without
a window or native session.

**DbC:** `require bytes_valid && pure_core_spec_approved; ensure portable_core_valid: surface_invariants_hold && drawing_clipped && aspect_geometry_checked && event_queue_bounded && pacing_arithmetic_checked; invariant pure_nina_boundary: no_native_window_or_device_calls_in_algorithms`.

### GFX-03 — G2a: connect the headless native adapter

**Status:** completed; `sh tests/run_graphics.sh` is the end-to-end gate.

**Dependencies:** GFX-02.

Tasks:

1. Add an opaque `SpGfxSession` value/tag and checked accessors. Define close,
   identity, deep-copy refusal, actor isolation, and invalid-handle behavior.
   Do not expose the native pointer as an integer address.
2. Implement shared validation and the deterministic headless backend in
   `src/gfx.c` behind the seven `NINA_GFX_*` functions. The headless backend
   owns a fake session, fixed geometry, scripted events, a deterministic
   clock, and a frame sink.
3. Add the checked adapter builtins and resolver entries. Convert `Bytes`,
   frame metadata, events, and errors without retaining borrowed pointers.
4. Extend `lib/gfx.nina` with the session-owning `GFX` wrapper methods for
   open/present/poll/time/sleep/close/error. Keep drawing and queue logic in
   the pure-NINA classes from GFX-02.
5. Add an end-to-end `examples/gfx_headless.nina` and `tests/run_graphics.sh`.
   Test present, scripted events, fake time/sleep, close, malformed handles,
   invalid buffers, and partial-open cleanup.
6. Verify steady-state buffer reuse and run the gate in AST, contracts-off
   bytecode, and the checked native fallback. Contract-bearing bytecode uses
   the checked AST evaluator because bytecode does not carry every clause.

**Exit gate:** a NINA program can draw, present, poll, pace, and close using
only the headless backend; the public C surface remains exactly seven calls.

**DbC:** `require portable_core_valid && opaque_session_policy_approved; ensure headless_end_to_end: frame_presented && events_polled && clock_pacing_verified && close_clean && invalid_handles_rejected; invariant adapter_boundary: no_borrowed_pointer_retention && no_per_frame_tagged_array_allocation && exactly_seven_platform_operations`.

### GFX-04 — G2b: harden hosted bytecode, AOT, and runtime integration

**Status:** completed for the hosted milestone; `make test`, `make test-asan`,
the golden suites, bytecode gate, and graphics gate pass.

**Dependencies:** GFX-03.

Tasks:

1. Audit `src/codegen.c`, `src/bcvm.c`, `src/aot.c`, `src/llvmaot.c`, and
   `src/native_arm64.c`. New values and native calls must either have matching
   semantics or take an explicit C-VM fallback; never silently approximate.
2. Confirm that bytecode contains indices/handles, not native pointers. Add
   malformed-handle and invalid-bytecode tests.
3. Define actor/arena isolation and GC behavior for both new value tags.
   Mark session and buffer serialization unsupported unless a versioned format
   is deliberately added.
4. Run the full hosted gates:

   ```sh
   make test
   make test-asan
   make check-alloc
   sh tests/run_golden_bc.sh
   sh tests/run_golden_native.sh
   sh tests/run_graphics.sh
   ```

   These are the repository entry points. The graphics script additionally
   covers contracts-off bytecode and native fallback. Contract-bearing
   bytecode/native requests use the checked AST evaluator; contracts-off
   bytecode exercises the portable algorithms. LLVM graphics-related emission
   is suppressed, and AOT falls back conservatively after Bytes/GFX values
   exist. Class/method-definition-only required files are emitted statically,
   so their `require` is a true/no-op in serialized NBC; executable top-level
   required files remain outside the serialized compatibility gate.
5. `docs/graphics.md` and the grammar/limitations/README entries record
   formats, ownership, unsupported target features, and the absence of
   measured target code/data sizes.

**Exit gate:** all hosted tests and sanitizer/allocation checks pass; AST,
bytecode, and native fallback behavior is explicit and tested.

**DbC:** `require headless_end_to_end && hosted_feature_manifest_reviewed; ensure hosted_runtime_verified: ast_bytecode_fallback_consistent && malformed_inputs_rejected && sanitizer_checks_pass && allocation_gate_pass && documentation_updated; invariant runtime_isolation: no_cross_arena_session_sharing && no_native_pointer_serialization`.

### GFX-05 — G3: implement the native macOS backend

**Status:** implemented; automated native runtime checks pass. Manual visual
and physical-input acceptance remains open; no manual observation is claimed.

**Dependencies:** GFX-04 and the recorded AppKit/Foundation/CoreGraphics
backend selection. The native build is opt-in and separate from the hosted
build; PONG-04 manual acceptance depends on this gate's manual evidence.

**Contract addendum:** `docs/macos_contracts.md` §§2–3 and §7 define the native
ABI, threading, resize, and exit contracts.

Tasks:

1. The conditional `Makefile` entry selects `src/gfx_macos.m`, a separate
   `build-macos` directory, and Apple framework linkage with
   `NINA78_GFX_MACOS=1`. The default build still rejects non-headless requests.
2. The single Objective-C unit implements native window/session creation and
   destruction, synchronous frame copying, event translation, text input,
   monotonic time, and checked sleep behind the same seven-function ABI.
3. All native calls are main-thread-only; other-thread calls return `STATE`.
   AppKit pumping is bounded and sleep pumps between bounded chunks.
4. The backend consumes the core-computed destination rectangle and background
   color; aspect-ratio policy remains in the portable core.
5. Resize reports output pixels and updates native session info, the adapter,
   and NINA output geometry without changing the logical framebuffer.
6. Ordered cleanup handles partial initialization; unsupported formats and
   invalid events return explicit errors.
7. `tests/native_gfx_macos.c` covers synthetic lifecycle, event payloads,
   resize, overflow, clock/sleep, and close rejection and passes natively.
   `tests/run_graphics_macos.sh` adds passing native window smoke and explicit
   skip/error behavior. Physical keyboard, text, resize, visible pixels, and
   cleanup still require separate manual observation.

**Exit gate:** `sh tests/run_graphics_macos.sh` passes with real native
execution (observed), native window smoke and automated event/cleanup tests
pass, and a manual visual observation is recorded separately without changing
the portable NINA API. The automated portion is green; the full gate remains
open pending manual observation. Compile-only success or skip status `77` does
not satisfy it.

**DbC:** `require hosted_runtime_verified && native_backend_selected && native_build_integrated; ensure macos_backend_valid: open_close_valid && present_copied_synchronously && events_bounded && resize_geometry_updated && time_monotonic && cleanup_ordered; invariant native_affinity: main_thread_documented && seven_public_operations_only && no_borrowed_pixel_retention && no_unvalidated_native_claim`.

### GFX-06 — G4: implement the Tab5 backend only after hardware Gate 0

**Dependencies:** GFX-04 and the complete
`NiNa_OS/board/tab5/manifest.md` hardware/toolchain gate. This increment is
blocked until that prerequisite is genuinely complete; no Tab5 backend is
implemented or claimed.

Tasks:

1. Add a freestanding target backend under the reviewed `NiNa_OS` board/port
   tree, using private `GFX_*` helpers and the same public operation contract
   where the target adapter requires it.
2. Implement the exact panel/DSI sequence, PSRAM framebuffer placement,
   cache/DMA synchronization, optional double buffering, and measured memory
   layout. Reuse checked framebuffer geometry where applicable, but do not
   assume the current small glyph set is a complete font.
3. Implement target monotonic time/sleep and UART/console input; add touch or
   pointer input only when the exact board driver is available.
4. Keep hosted libc, host pointers, and hosted builtin assumptions out of the
   target image. Produce ELF/map/size reports and explicit unsupported errors.
5. Test a known pattern and text on the exact panel, repeated redraws, input,
   timer behavior, cache synchronization, and failure paths. Save hardware
   observations separately from host fake-HAL tests.

**Exit gate:** reproducible target build and measured memory map plus observed
panel/input/timer behavior. If hardware Gate 0 is incomplete, this gate remains
blocked and no target claim is made.

**DbC:** `require hardware_gate0_complete && hosted_runtime_verified; ensure tab5_backend_valid: target_build_reproducible && display_input_timer_observed && memory_cache_layout_measured && failures_explicit; invariant tab5_boundary: freestanding_image && checked_framebuffer_bounds && no_hosted_dependencies_or_unvalidated_hardware_claim`.

### GFX-07 — G5: integrate target bytecode and the NINA library

**Status:** pending; hosted NBC/AOT execution is not target-bytecode support.

**Dependencies:** GFX-06 for a hardware claim; a host-only target-format prototype
may be developed earlier but cannot be marked target-complete.

Tasks:

1. Extend `NiNa_OS/docs/TARGET_BYTECODE.md` with a versioned feature manifest
   for the required calls, byte buffers, session handles, graphics builtins,
   limits, and error propagation.
2. Add a host emitter/validator and target loader/VM dispatch for that manifest.
   Reject malformed images, invalid handles, unsupported opcodes, and overflow
   before execution.
3. Compile the supported subset of `lib/gfx.nina` or return an explicit
   unsupported result. Do not claim that hosted `NBC1` or the current reduced
   `NBC2` already supports the library.
4. Compare host and target golden outputs for the supported subset and save
   target image/bytecode/memory measurements.

**Exit gate:** a versioned target profile and host/target compatibility evidence
exist, or the unsupported result is explicitly documented.

**DbC:** `require target_feature_manifest_approved && target_loader_validator_available; ensure target_bytecode_verified: (supported_program_executes || unsupported_explicit) && malformed_images_rejected && host_target_results_compared; invariant target_format_safe: fixed_width_fields && no_host_pointers && checked_offsets_handles_and_limits`.

## 6. Test matrix

| Layer | Required coverage | Gate |
|---|---|---|
| C ABI/unit | Null outputs, invalid dimensions/formats/pitches/destinations, status/error lifetime, partial open/close | GFX-00/GFX-03 |
| `Bytes` | Zero/fixed length, negative and positive indices, byte range, OOM, identity, cross-arena copy | GFX-01 |
| Pure NINA | Clipping, aspect ratio, raw pixel formats, overlapping blit, glyph layout, malformed event payloads, queue bounds, deadline arithmetic | GFX-02 |
| Headless end-to-end | Draw → present → scripted event → fake clock/sleep → close | GFX-03 |
| Hosted runtime | AST/contracts-off bytecode/checked AST fallback/native fallback, malformed handles/images, sanitizer and allocation checks | GFX-04 |
| macOS | Window, resize, keyboard/text, presentation, cleanup, partial initialization | GFX-05 |
| Tab5 | Exact panel, PSRAM/cache/DMA, UART/input, timer, target size/map | GFX-06; hardware-gated |
| Target bytecode | Valid/corrupt images, feature manifest, host/target golden comparison | GFX-07 |

## 7. Final acceptance checklist

- [x] G0 ABI and ownership specifications are reviewed and frozen for hosted headless use.
- [x] The §3 contract catalog has success and negative tests, including behavior with `--contracts=off`.
- [x] `Bytes` and opaque session values pass bounds, lifetime, and isolation tests.
- [x] The pure-NINA core passes deterministic geometry/drawing/text/event/pacing tests.
- [x] The headless NINA program presents, polls, paces, and closes successfully.
- [x] Exactly seven public platform operations exist; no hidden second API exists.
- [x] `make test`, `make test-asan`, `make check-alloc`, and relevant golden suites pass.
- [ ] GFX-05 automated native runtime and `tests/run_graphics_macos.sh` pass; manual macOS visual/physical acceptance remains open.
- [ ] Tab5 and target-bytecode claims remain blocked until their hardware and format gates pass (GFX-06/GFX-07 pending).
- [x] Documentation records formats, ownership, limitations, and explicitly unmeasured target sizes.

## 8. Handoff and out-of-scope work

The hosted handoff consists of the reviewed ABI header, `Bytes`/session value
contracts, `lib/gfx.nina`, headless backend and tests, hosted runtime dispatch
changes, and `docs/graphics.md`.

The native macOS backend passes automated acceptance, but its manual visual
and physical-input handoff remains open. Later handoffs are the fully observed
macOS backend, the hardware-validated Tab5 backend, and the versioned target
bytecode profile.
Full 2D rendering, arbitrary Unicode,
window management, raw foreign calls, unmeasured target-size claims, and
hardware security claims remain out of scope.

**Hosted DbC (verified for GFX-00 through GFX-04):** `require gfx00_through_gfx04_prerequisites_ordered; ensure hosted_graphics_complete: abi_frozen && bytes_valid && portable_core_valid && headless_end_to_end && hosted_runtime_verified; invariant graphics_integrity: seven_public_operations_only && checked_memory_and_handles && pure_nina_algorithms_without_hidden_device_calls`.

**Full-plan DbC (later gates remain pending/blocked):** `require gfx00_through_gfx07_prerequisites_ordered; ensure graphics_plan_complete: abi_frozen && bytes_valid && portable_core_valid && headless_end_to_end && hosted_runtime_verified && (backend_gates_evidenced || explicitly_blocked); invariant graphics_integrity: seven_public_operations_only && checked_memory_and_handles && pure_nina_algorithms_without_hidden_device_calls && no_unvalidated_target_or_hardware_claim`.

The per-phase predicates remain design notation for review and contract
translation. The NINA skeletons in §3.3–§3.4 use the current contract
whitelist; the C/body contracts in §3.2 and §3.5 are mandatory and are not
claimed to be executable NINA clauses. Runtime checks and tests remain
authoritative.
