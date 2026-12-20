# Trying Pong in NINA-78

Run the commands below from the repository root.

There are two implemented hosted Pong programs and two different build
products. The choice matters: one is a deterministic headless demonstration,
and the other is the native macOS application. A separate pure-C ESP-IDF Tab5
reference source and portable C17 core are present, but the reference is not a
third built or hardware-accepted program in this repository.

| Goal | Program | Runtime | Window? |
|---|---|---|---|
| Deterministic console/golden test | `examples/pong.nina` | `build/NINA-78` | No |
| Interactive macOS game | `examples/pong_native.nina` | `build-macos/NINA-78` | Yes, when run on macOS |
| Bounded native automation | `examples/pong_native.nina --bounded 16` | `build-macos/NINA-78` | Opens and closes a native window |

## 1. Build the runtimes

Build the default hosted runtime first:

```sh
make -j2
```

This binary is intentionally headless. It does not link AppKit and cannot
open a native Pong window.

For the native macOS runtime, use the separate opt-in build:

```sh
make NINA78_GFX_MACOS=1 BUILD=build-macos SP_BUILD=build-macos -j2 \
  build-macos/NINA-78 build-macos/native_gfx_macos
```

Keep `build/` and `build-macos/` separate. `NINA78_GFX_MACOS=1` enables the
AppKit/Core Graphics backend; it is not enabled by `--native-arm64`.

## 2. Try the headless Pong

```sh
./build/NINA-78 examples/pong.nina
```

This runs a finite 160×120 framebuffer demonstration with scripted input. It
prints values instead of displaying a window. The expected stdout is recorded
in `tests/graphics/pong_headless.expect`:

```text
true
true
true
true
true
true
60
false
60
1
0
0
98
114
45
48
true
true
```

The final values are, in order: presented frame count, input-error flag, game
frame count, game state, left score, right score, ball X, ball Y, left paddle
Y, right paddle Y, quit-requested flag, and close result. The scripted run
reaches a running state, requests quit, and closes the session cleanly.

Run the complete hosted Pong acceptance matrix with:

```sh
sh tests/run_pong.sh
```

To run only one hosted stage, use `PONG_STAGE=01`, `PONG_STAGE=02`, or
`PONG_STAGE=03`.

## 3. Try the interactive macOS Pong

On macOS, after building `build-macos/NINA-78`, run:

```sh
./build-macos/NINA-78 examples/pong_native.nina
```

The game starts in its ready state. Use the physical keyboard in the native
window:

| Key | Action |
|---|---|
| `space` | Start the game; reset a finished match; resume from pause |
| `w` | Move the left paddle up while held |
| `s` | Move the left paddle down while held |
| `p` | Pause or resume |
| `q` | Quit |

Closing the window also requests quit. Normal termination calls `GFX#close`.
The initial native profile emits gameplay key events only for these five
controls; other printable characters can arrive as bounded text events but do
not become Pong controls. Arrow-key aliases are not part of the initial
profile.

The logical framebuffer remains 160×120. The native backend scales the
presented frame to the current output geometry; resize handling is separate
from the game physics.

## 4. Try bounded native automation

```sh
./build-macos/NINA-78 examples/pong_native.nina --bounded 16
```

This mode injects a deterministic start, movement, pause/resume, and quit
script through the ordinary NINA event queue. It is useful for testing the
application lifecycle without an unbounded interactive loop. An observed
successful run printed:

```text
10
false
1
true
true
```

Those lines are the presented frame count, input-error flag, game state,
quit-requested flag, and close result. The exact frame count is an observation,
not a replacement for the hosted golden fixture.

This automated run is **not** physical-keyboard or manual visual evidence.

## 5. Run the acceptance gates

```sh
make test
sh tests/run_graphics.sh
sh tests/run_pong.sh
sh tests/run_graphics_macos.sh
sh tests/run_pong_macos.sh
```

The hosted gates and the automated native gates have passed. The macOS scripts
use exit status `77` for an explicit skip; a skip is not a pass. Missing native
binaries and failed native checks are failures.

Manual observation of the visible frame, physical `w`/`s`/space/`p`/`q` input,
resize, window close, and cleanup remains a separate acceptance gate. No Tab5,
bare-metal, or target-bytecode claim is made by these host tests.

## 6. Troubleshooting

### `only the headless backend is available`

You used the default `build/NINA-78` with `examples/pong_native.nina`.
Either run the headless `examples/pong.nina`, or build and use
`build-macos/NINA-78` as shown above.

### `option inconnue: '--bounded'`

The runtime is older than the CP-75 argument-order fix. Rebuild the runtime so
arguments after the script are passed to `args()` instead of being parsed as
NINA options.

### No native window appears

Use the native `build-macos/NINA-78` binary on macOS with a working window
server. The default build cannot create one. For an explicitly skipped native
CI run, `NINA_MACOS_SKIP=1 sh tests/run_graphics_macos.sh` returns `77`; it does
not demonstrate a window.

### The interactive program does not exit

That is expected: without `--bounded`, the game runs until `q` or window
close. Use `--bounded 16` for a finite automated run.

## 7. Tab5 pure-C ESP-IDF reference status

The user-supplied pure-C ESP-IDF/ESP-BSP Pong example was reviewed against the
official Tab5 BSP sources. A separately labeled **source-only reference** and
an allocation-free C17 Pong core have now been implemented under `NiNa_OS/`.
The host Pong tests pass, but the ESP-IDF reference is **not compiled, flashed,
or accepted** in this repository. The implementation includes explicit DSI,
panel-on/backlight, touch-error, orientation, cleanup, and pacing corrections.

That reference uses ESP-IDF, FreeRTOS, BSP, and hosted C services. It is not a
freestanding NiNa_OS image and does not show that `pong_native.nina` runs on
NBC2. Gate 0, the exact ESP-IDF/no-LVGL dependency record, target build, and
physical acceptance remain open. See the [implementation manifest](../NiNa_OS/docs/TARGET_PONG_MANIFEST.md),
[NiNa_OS Pong discovery](../NiNa_OS/docs/PONG_DISCOVERY.md),
[target contracts](../NiNa_OS/docs/PONG_CONTRACTS.md), and
[Stage 7 coding plan](../plans/NINAOS_STAGE7_CODING_PLAN.md) for the separate
reference and target routes. Run the portable host checks with:

```sh
make -C ./NiNa_OS test
```

## 8. More details

- [Pong discovery](../PONG_DISCOVERY.md): model, input, renderer, and gates.
- [Graphics guide](graphics.md): GFX ABI, formats, ownership, and backends.
- [Pong contracts](pong_contracts.md): Design-by-Contract rules.
- [Tab5 Gate 0 manifest](../NiNa_OS/board/tab5/manifest.md): vendor facts and
  unresolved physical-revision, orientation, ABI, and toolchain questions.
- [Native macOS contracts](macos_contracts.md): native threading, events,
  resize, presentation, and evidence requirements.
- [Pong coding plan](../plans/PONG_CODING_PLAN.md): staged implementation and
  acceptance predicates.
