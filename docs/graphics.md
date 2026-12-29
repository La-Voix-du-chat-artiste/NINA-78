# Hosted NINA-78 graphics interface

## Status and scope

The hosted headless graphics milestone is implemented in `src/gfx.h`,
`src/gfx.c`, `src/bytes.*`, `src/builtins.c`, and `lib/gfx.nina`. It provides
checked pixel storage, opaque sessions, a deterministic headless backend, and
pure-NINA drawing/geometry/text/event/pacing algorithms. An opt-in native
macOS backend is implemented in `src/gfx_macos.m`; its automated native runtime
gates pass, while manual visual and physical-input acceptance remains separate.

Tab5, bare-metal, and target-bytecode implementations remain separate gates in
`plans/NINA78_GRAPHICS_CODING_PLAN.md`. Hosted tests are not native evidence.

## Seven platform operations

`NINA_GFX_*` is the complete public C platform surface. Private `GFX_*` helpers
and the `SpGfxSession` wrapper are implementation details, not additional
platform calls.

| Operation | Purpose |
|---|---|
| `NINA_GFX_OPEN` | Validate configuration and create a session plus negotiated info |
| `NINA_GFX_CLOSE` | Release all session resources and invalidate the handle |
| `NINA_GFX_PRESENT` | Consume one complete frame synchronously |
| `NINA_GFX_POLL` | Return at most one nonblocking event |
| `NINA_GFX_NOW_NS` | Return a session-scoped monotonic nanosecond timestamp |
| `NINA_GFX_SLEEP_NS` | Sleep for a checked duration |
| `NINA_GFX_ERROR` | Return the calling thread's last diagnostic or `NULL` |

Statuses are `OK`, `INVALID`, `STATE`, `LIMIT`, `OVERFLOW`, `UNSUPPORTED`,
`IO`, and `OOM` (with the corresponding `NINA_GFX_ERR_*` C names). Formats are
RGB565 = `1` and RGBA8888 = `2`. Flags are text input = `1`, headless = `2`,
and double buffering = `4`.

The default backend accepts only headless, non-double-buffered configurations.
The opt-in macOS build additionally accepts non-headless RGBA8888 sessions.
The shared implementation has a 16-session pool, checked size limits, and FNV
frame hashing. Headless mode uses fake monotonic time and a scripted `"ok"`
text event; native mode uses the AppKit clock, event queue, and window. The
default build does not create a visible window or access a panel.

## NINA adapter

The adapter builtins are checked bindings to the seven C operations:

```text
gfx_open(width, height, format, flags, title)
  -> [session, [width, height, output_width, output_height, format, flags]]

gfx_present(session, bytes, pitch, x, y, w, h, r, g, b, a)
  -> true | error

gfx_poll(session)
  -> nil | event_array

gfx_now_ns(session)       -> integer timestamp
gfx_sleep_ns(session, ns) -> boolean
gfx_close(session)        -> boolean
gfx_error()               -> String | nil
```

Event arrays use these shapes and type tags:

| Tag | Shape | Meaning |
|---:|---|---|
| 1 | `[1]` | quit |
| 2 | `[2]` | close |
| 3 | `[3, width, height]` | resize |
| 4 | `[4, key, pressed]` | key |
| 5 | `[5, text]` | bounded text |
| 6 | `[6, x, y, buttons]` | pointer (reserved extension) |
| 7 | `[7, x, y, id, down]` | touch (reserved extension) |

`value_type(value)` is a runtime introspection helper used by the NINA event
validator. It returns stable names including `nil`, `boolean`, `integer`,
`decimal`, `float`, `string`, `array`, `hash`, `object`, `bytes`, and
`gfx_session`. It is not an eighth graphics operation.

`Bytes` is fixed-length and arena-owned. `Bytes.new(length)` accepts zero or a
positive checked length; indexing is bounds-checked, negative indices follow
the runtime index policy, and writes accept only integers in `0..255`.
`Bytes` and session values use identity equality and are not MasgPack
serializable.

## Pure-NINA library

Load the library with:

```text
require "lib/gfx.nina"
```

It defines:

- `GFXSurface`: checked dimensions/stride/capacity, `set_pixel`, `get_pixel`,
  `fill_rect`, `clear`, `scroll_up`, and raw-byte `blit`;
- `GFXGeometry`: aspect-preserving, centered destination geometry;
- `GFXEventQueue`: bounded FIFO storage and full event/payload validation;
- `GFXPacer`: checked deadline/reset/advance/remaining calculations;
- `GFXFont`: original compact 5x7 ASCII glyph data (codes 32 through 126),
  caching, wrapping, and scrolling;
- `GFX`: the session-owning high-level wrapper.

The session lifecycle is instance-based:

```text
screen = GFX.new(8, 8)
screen.open
screen.clear
screen.text(0, 0, "A", 255, 255, 255, 255)
screen.present(0, 0, 8, 8)
event = screen.poll()
screen.close()
```

There is no `GFX.open(...)` class method. See `examples/gfx_headless.nina` for
a complete deterministic example.

## Hosted Pong application

`lib/pong.nina` builds on this adapter without adding a platform operation:
`PongGame` keeps scalar physics/state, `PongInput` validates and filters events,
and `PongRenderer` draws through the reusable `GFXSurface`. The bounded demo is
`examples/pong.nina`; its golden gate is `tests/run_pong.sh`.

`GFX#poll` returns queued NINA events before calling the native backend. A
`PongInput#poll(screen)` call additionally consumes valid resize, text,
pointer, and touch events because they are not Pong gameplay events. It returns
a key/quit/close event, `nil` when no gameplay event remains, or `false` for
malformed input. The Pong key table is `[4, key, pressed]` with `w`/`s` movement,
space start/reset, `p` pause/resume, and `q` quit.

The hosted Pong scope is PONG-00 through PONG-03. `examples/pong_native.nina`
is the separate PONG-04 entrypoint with interactive and `--bounded N` modes;
its automated native gate passes, while physical-input evidence remains open.
Neither hosted nor automated synthetic results imply manual visual observation,
physical keyboard translation, Tab5 panel support, or target bytecode compatibility.
See [Trying Pong](pong.md) for the exact headless, interactive macOS, bounded
automation, controls, and troubleshooting commands.

### Pixel and blit rules

RGBA8888 stores bytes in `R, G, B, A` memory order. RGB565 stores a
little-endian 5/6/5 pixel; conversion from 8-bit channels truncates to 5, 6,
and 5 bits, and reads alpha as `255`.

`blit` requires matching formats and validates both surfaces before writing.
It copies raw bytes rather than converting through RGBA. Distinct surfaces do
not need a temporary allocation. If source and destination share a `Bytes`
buffer, a checked temporary copy makes horizontal and vertical overlap
deterministic and preserves the original source rectangle.

### Contracts and body checks

The normative contract catalog is in
`plans/NINA78_GRAPHICS_CODING_PLAN.md` §3. The native macOS/PONG-04 addendum
is in `docs/macos_contracts.md`. NINA clauses cover scalar state;
C/body checks cover native pointers, `Bytes` lengths, opaque handles, event
payloads, arithmetic limits, and resource cleanup. `--contracts=off` disables
clauses, never those body checks.

## Hosted execution modes

- AST execution checks contracts by default.
- Contracts-off bytecode executes the portable algorithms with body checks.
- Contract-bearing `--bytecode` and native requests use the checked AST
  evaluator because bytecode does not retain every contract clause.
- LLVM graphics-related emission is suppressed.
- AOT falls back conservatively after Bytes/GFX values exist.
- Serialized `compile --bytecode` → `run` covers class/method-definition-only
  required files such as `lib/gfx.nina`: their definitions are emitted
  statically and the require becomes a true/no-op. Required files with
  executable top-level statements remain outside this serialized compatibility
  gate.

These are hosted execution modes, not evidence that the reduced target VM can
execute the library.

## Verification

Run the focused gate with:

```sh
sh tests/run_graphics.sh
```

It covers AST/bytecode/native fallback fixtures, malformed events, raw and
overlapping blits, adapter validation, contract failures, closed handles,
short buffers, serialization refusal, and the headless example. The Pong
application gate is:

```sh
sh tests/run_pong.sh
```

It covers the pure model, deterministic physics/game-over, queued input and
filtering, renderer pixels, contracts-off body safety, serialized loading, and
the bounded headless example. C unit tests are run by `make test`; the broader
hosted gates are `make test`, `make test-asan`, `make check-alloc`, and the
golden bytecode/native/AOT scripts.

The opt-in native gates are separate:

```sh
make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos -j2 \
  build-macos/NINA-78 build-macos/native_gfx_macos
sh tests/run_graphics_macos.sh
sh tests/run_pong_macos.sh
```

Both automated native gates have passed. Exit `77` is an explicit skip, not
a pass; compile/link success alone does not close GFX-05 or PONG-04, and
manual visual/physical observation remains required.

The **SDL3 host backend** is the alternative to AppKit for the same seven
`NINA_GFX_*` operations (RGBA8888 and RGB565, one window per process, pointer
events in addition to the AppKit event set). Build and run:

```sh
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl
sh tests/run_graphics_sdl.sh                         # SDL dummy driver (CI)
NINA_SDL_DRIVER=cocoa sh tests/run_graphics_sdl.sh   # real macOS window
```

See [sdl_contracts.md](sdl_contracts.md) for the exact profile, event mapping
and non-claims. `NINA78_GFX_SDL=1` and `NINA78_GFX_MACOS=1` are mutually
exclusive; the default build stays dependency-free and headless.

## Limitations and non-claims

- The native macOS backend passes automated runtime checks, but manual visual
  observation, physical keyboard/text input, resize, and close behavior still
  require separate evidence.
- No Tab5 DSI/PSRAM/cache/DMA driver, hardware input, or target timer is
  implemented or validated.
- No target bytecode feature manifest or host/target compatibility claim is
  made.
- The font is ASCII-first, not a complete Unicode font system.
- Double buffering is unsupported by the headless backend.
- A shared-buffer blit allocates a temporary `Bytes`; steady-state drawing with
  distinct surfaces reuses the surface buffer.
- Target code/data sizes and hardware memory layouts have not been measured.
