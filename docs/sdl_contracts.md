# SDL3 host backend contracts (NINA78_GFX_SDL=1)

Status: implemented in `src/gfx_sdl.c`; automated gates pass on macOS arm64
(Homebrew SDL3 3.4.18) with the `dummy` and `cocoa` video drivers. Manual
visual/physical observation remains a separate gate, exactly as for the AppKit
backend.

## What it is

An opt-in host backend for the existing seven-operation `NINA_GFX_*` platform
ABI (`src/gfx.h`). It adds no public operation, no NINA builtin, and no change
to `lib/gfx.nina`. The same NINA programs (`examples/gfx_native.nina`,
`examples/pong_native.nina`) run in a real SDL window on macOS/Linux/Windows.

## Build and run

```sh
# Homebrew SDL3 prefix is the default on macOS: /opt/homebrew/opt/sdl3
# Override with SDL3_PREFIX=... or SDL3_CFLAGS/SDL3_LDFLAGS.
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl
sh tests/run_graphics_sdl.sh                         # dummy driver (CI)
NINA_SDL_DRIVER=cocoa sh tests/run_graphics_sdl.sh   # real macOS window
```

`NINA78_GFX_SDL=1` and `NINA78_GFX_MACOS=1` are mutually exclusive. The
default build stays dependency-free and headless.

## Runtime profile

| Item | Contract |
|---|---|
| Sessions | One active SDL window/session per process; a second `NINA_GFX_OPEN` returns `NINA_GFX_ERR_STATE` and `NULL`. |
| Formats | `RGBA8888` (memory byte order R,G,B,A; straight alpha, source-over blended over the background) and `RGB565` (little-endian 5/6/5). |
| Flags | `TEXT_INPUT` supported. `HEADLESS` selects the headless backend via `gfx.c`. `DOUBLE_BUFFER` returns `NINA_GFX_ERR_UNSUPPORTED` (initial profile). |
| Window | `SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY`; title = `config.title` or `"NiNa"`. |
| Geometry | `info.width/height` = logical surface (config) geometry. `info.output_width/height` = renderer output **pixels** (`SDL_GetRenderOutputSize`; 2× on Retina). `frame.destination` is in output pixels; the frame is cleared with `frame.background`, then the texture is drawn nearest-scaled into the destination. |
| Threading | `OPEN`, `CLOSE`, `PRESENT`, `POLL`, `NOW_NS`, `SLEEP_NS` and the private test inject require the SDL main thread (`SDL_IsMainThread()`); other threads get `NINA_GFX_ERR_STATE`. |
| Limits | width/height > 16384 → `NINA_GFX_ERR_LIMIT` (gfx.c already caps pixel count at 16 M and frame bytes at 64 MB). |

## Events

Same ring-buffer discipline and payload shapes as the AppKit backend
(`SP_GFX_EVENT_CAP` = 32; a 2-slot critical queue preserves `QUIT`/`CLOSE`
when the ring is full; sticky `overflow` is reported once as
`NINA_GFX_ERR_LIMIT` after accepted events are drained).

| Event | SDL source | Notes |
|---|---|---|
| `QUIT` (1) | `SDL_EVENT_QUIT` | Critical. |
| `CLOSE` (2) | `SDL_EVENT_WINDOW_CLOSE_REQUESTED` for our window id | Critical; window stays open until the program closes the session. |
| `RESIZE` (3) | `SDL_EVENT_WINDOW_RESIZED`, `SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED` | Emitted only when renderer output pixels change; `POLL` updates `session->info.output_width/height` when delivering it. |
| `KEY` (4) | `SDL_EVENT_KEY_DOWN/UP` | Same small control set as AppKit: `w`→119, `s`→115, `space`→32, `p`→112, `q`→113. Other keys are not emitted as key events. |
| `TEXT` (5) | `SDL_EVENT_TEXT_INPUT` when `TEXT_INPUT` is set | UTF-8 passed through; strings containing control bytes (< 0x20 or 0x7f) are dropped; length > 64 bytes sets overflow and returns `NINA_GFX_ERR_LIMIT`. |
| `POINTER` (6) | `SDL_EVENT_MOUSE_MOTION`, `SDL_EVENT_MOUSE_BUTTON_DOWN/UP` | Window-space coordinates converted to logical surface pixels (clamped); buttons bit 0 = left, bit 1 = middle, bit 2 = right. Extension beyond the AppKit profile. |
| `TOUCH` (7) | — | Not emitted by the SDL backend. |

## Time, errors, cleanup

- `NINA_GFX_NOW_NS` = `SDL_GetTicksNS()` (monotonic); a backwards step returns
  `NINA_GFX_ERR_IO`.
- `NINA_GFX_SLEEP_NS` sleeps in ≤ 10 ms chunks (`SDL_DelayNS`), pumping SDL
  events between chunks so the window stays responsive; it checks the
  `now_ns + duration` deadline, reports overflow, and returns
  `NINA_GFX_ERR_STATE` if the session is closing.
- Failing SDL calls on the open/present path return `NINA_GFX_ERR_IO`;
  invalid config/frame values return `NINA_GFX_ERR_INVALID`; closed or
  double-closed sessions return `NINA_GFX_ERR_STATE`.
- `CLOSE` stops text input, destroys the texture, renderer and window, and
  calls `SDL_Quit()` when this backend owns the video+events initialisation.

## Test hooks

`tests/native_gfx_sdl.c` mirrors the AppKit synthetic lifecycle harness using
the private `GFX_sdl_test_inject()` hook (not a NINA builtin or public ABI).
It also opens an RGB565 session after closing the RGBA session and presents a
565 frame.

`NINA_SDL_DUMP_PREFIX=dir/prefix` makes `GFX_sdl_present` also write the
logical source frame of each presentation as `prefix-NNNN.ppm` (P6 RGB, no
letterbox, frame index per process). It is a private host test aid used by
`tests/run_nexs31.sh` and `docs/nexs31.md`; unset, nothing is written.

## Non-claims

- Automated checks do not prove visible rendering, physical keyboard/text/
  pointer input, resize, close-button behaviour, or cleanup observation.
- No Tab5/ESP32-S31 target, no RV32/F extension code, no target bytecode
  profile, no double buffering, no touch events, no audio/gamepad.
- `lib/gfx.nina`'s 5×7 font and software surface rasteriser still run in the
  NINA VM; SDL is only a presenter/event source.
