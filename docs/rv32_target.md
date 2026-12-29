# NeXS31 RV32 target profile — bare-metal bring-up (v0.20)

Status: RV32IMA/ILP32 **and** RV32IMAFC/ILP32F target profiles implemented
and verified under QEMU `virt` (`qemu-system-riscv32`) on the macOS host.
This is roadmap item 3 in `docs/nexs31.md`: hand-written RV32 assembly
kernels for the hot display paths (fill, RGBA/RGB565 blits, present pack,
and the even-odd polygon scanline rasteriser with source-over composite), the
host Mach adapter compiled unchanged for RV32, and a NINA `.nbc`
target-profile VM (classes/methods/ivars, arrays, strings, Bytes, embedded
`read_file`, Mach builtins, and headless GFX builtins) that now runs the
**actual NeXS31 transport probe bytecode** (`examples/nexs31_transport.nina`
plus all `lib/nexs31*.nina` / `lib/gfx.nina` classes and the embedded `.nxv`
assets) **and the bounded `examples/nexs31_desktop.nina --bounded 14` render**
with output identical to the host: the same 11-line summary and the same
FNV-1a hashes for all 8 presented logical frames as the host SDL golden
frames. The RGBA8888 present path goes through an `Rv32Surface` output
surface and the assembly `rv32_fill_rect` (background clear) +
`rv32_blit_rgba` (frame upload) kernels, exercised by a dedicated
`examples/rv32_gfx.nina` compositing case (transparent, partial-alpha and
opaque pixels over a translucent background). RGB565 sessions also go through
the output surface now: `rv32_fill_rgb565` clears the background and
`rv32_copy_rgb565` uploads the frame (`examples/rv32_gfx565.nina`). RGBA8888
fills, bitmap blits and polygon rasterisation in the libraries call native
surface builtins (`surface_fill_rgba`, `surface_blit_rgba`,
`surface_blit_rgb565`, `surface_raster_poly`, `surface_rect_rgba` for
partially transparent rectangles and `surface_text_cells_rgba`/`_rgb565` for
`GFXFont#draw`), and RGB565 `fill_rect` uses
`surface_fill_rgb565`; all are bound to the same assembly kernels on target
and to bit-exact C in `src/surface.c` on host. `NXCanvas#text` uses
`surface_text_rgba` on RGBA8888 and `surface_text_rgb565` on RGB565 (5x7 font
data expanded to clipped glyph blocks through `rv32_fill_rect` /
`rv32_fill_rgb565` on target, `src/surface.c` on host). `NXAsset#raster_rect`
rectangles use the native `surface_fill_rgba` for opaque pixels (`a >= 255`)
and `surface_rect_rgba` (NXBitmap#put source-over composite, backed by the
new `rv32_fill_rect_blend` kernel) for `0 < a < 255`; alpha 0 is a no-op.
The bounded desktop render dropped from 56.2M (v0.8) to 6.27M (v0.9),
624,987 (v0.11) and now **295,341 VM steps** (v0.20, per-window backing
store + inactive title-bar fix; 342,269 in v0.18/v0.19) with identical frame
hashes. ESP32-S31
hardware/`esp-emu` and the LCD/PPA/2D-DMA HAL are **not** part of this
increment (see Non-claims).

## Run it

```sh
cd /Users/lavoixduchatartiste/Boxes/ChatArtiste/NeXT/NINA-78
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl
sh tests/run_rv32.sh          # or: make test-rv32
# SP_BUILD=build sh tests/run_rv32.sh works with the default headless build too
```

Requirements: `zig` (0.17 tested) for the `riscv32-freestanding-none`
cross-build, `qemu-system-riscv32` (QEMU 11 tested), `python3` for blob
embedding, and a host `NINA-78` binary. All generated files go to `tmp/rv32/`
and `build-rv32/`; `ZIG_LOCAL_CACHE_DIR`/`ZIG_GLOBAL_CACHE_DIR` are pointed
inside `build-rv32/` so no project script writes to `~` or `/tmp`.

The gate builds:

1. `build-rv32/nexs31_rv32.elf` — bare-metal ELF, `rv32ima`/`ilp32`
   (soft-float, matching the S31 Linux preview profile), loaded at
   `0x80000000` with a 256 KiB stack, 16550 UART at `0x10000000` and
   `sifive_test` at `0x100000` for pass/fail exit.
2. `build-rv32/rv32_host_ref` — the same transcript program compiled for the
   host with `-DRV32_HOST_TEST`, where kernel calls are aliased to the C
   reference in `target/rv32/rv32_ref.c`.
3. `build-rv32/nexs31_rv32_f.elf` — the same sources for `rv32imafc`/`ilp32f`
   (single-float ABI), run with QEMU `-cpu rv32`, transcript must match too.

It runs both and requires **bit-identical transcripts** (235 lines), then
checks that the `.nbc` outputs from the RV32 VM equal the host
`NINA-78 run` outputs for `examples/rv32_sum.nina` (`63`),
`examples/rv32_objects.nina` (12 lines), `examples/nexs31_transport.nina`
(109 lines, the full NeXS31 client/server transport probe including the
second concurrent client, per-request reply routing, disconnect cleanup,
resize/scroll requests and damage subscription/ack),
`examples/rv32_gfx.nina` (7 lines: 4x4 RGBA8888 present path with
transparent, partial-alpha and opaque pixels over a translucent background),
`examples/rv32_gfx565.nina` (7 lines: 2x2 RGB565 present path) and
`examples/rv32_surface565.nina` (29 lines: RGB565 `GFXSurface#fill_rect`
bytes and unpacked pixel, a glyph 'A' through `NXCanvas#text` ->
`surface_text_rgb565`, and `GFXFont#draw` cells on RGB565 + RGBA8888
surfaces via `surface_text_cells_*`), and that the NINA-produced wire
fixture is 82 bytes.
`examples/nexs31_desktop.nina` is compiled to bytecode and embedded, then
executed on the target VM with `args()` = `["--bounded", "14"]`: its 11-line
summary and all 8 presented frame hashes are compared with the host golden
values, and when an SDL build is available the gate also dumps the host
logical frames with `SDL_VIDEODRIVER=dummy` and re-hashes the PPM bytes live.
(`NINA-78 run` does not forward program arguments and the desktop demo is
interactive without `--bounded`, so the desktop `.nbc` is not run through
`NINA-78 run`.)
`tools/files2blob.py` embeds `assets/nxv/manifest.txt` and the five `.nxv`
icon files for the target VM's `read_file` builtin. The gate also
cross-builds the same sources for the S31 hard-float profile
(`rv32imafc`/`ilp32f`, single-float ABI) and requires the same transcript
under QEMU `-cpu rv32`.

## Layout

```
target/rv32/
├── rv32.h            surface/bitmap ABI, kernel prototypes, I/O shims
├── start.S           _start, .bss zeroing, mtvec trap handler, pass/fail
├── link.ld           QEMU virt RAM map (0x80000000, 16 MiB, stack at top)
├── uart.c            16550 UART output, decimal/hex printers, sifive_test
├── string.c          freestanding memcpy/memset/memchr/memcmp
├── compat/string.h   minimal <string.h> so src/mach.c builds on target
├── rv32_kernels.S    hand-written RV32IMA assembly kernels (fill/blit/pack/poly)
├── rv32_ref.c        bit-exact C reference (same formulas as lib/nexs31.nina)
├── rv32_int64.c      __divdi3/__moddi3/__udivdi3/__umoddi3 for RV32
├── rv32_nbc.c        NINA .nbc target-profile VM (objects/Bytes/Mach/headless GFX)
├── rv32_main.c       transcript program (kernels, Mach/wire, bytecode)
└── host_io.c         stdio shims for the host reference build
```

Host integration:

- `examples/rv32_sum.nina` — integer top-level NINA example, compiled by
  `NINA-78 compile --bytecode` to `tmp/rv32/rv32_sum.nbc` and embedded via
  `tools/bin2blob.py`.
- `examples/rv32_objects.nina` — target-profile VM example using classes,
  methods, ivars, arrays, strings, arithmetic and builtins (`Counter`,
  `Label`), compiled and embedded the same way.
- `examples/nexs31_transport.nina` — the real NeXS31 transport probe
  (requires `lib/gfx.nina`, `lib/nexs31_assets.nina`, `lib/nexs31_wire.nina`,
  `lib/nexs31.nina`, `lib/nexs31_apps.nina`, `lib/nexs31_client.nina`),
  compiled with `NINA-78 compile --bytecode` (`tmp/rv32/nexs31_transport.nbc`,
  ~240 KB) and embedded with `tools/bin2blob.py`; `tools/files2blob.py`
  generates the embedded asset file table `assets_blob.c`. Since v0.13 it
  also connects a second concurrent `NXClient`, checks server client registry
  / window ownership, cross-client request acknowledgement, per-client typed
  echo routing and two-send-right teardown; since v0.14 it checks explicit
  `disconnect` (owner/window cleanup, fallback port) and `close`'s automatic
  disconnect trailer; since v0.15 it checks `resize_window` (geometry update
  and 422 on too-small sizes) and `scroll_window` (accumulation + clamp);
  since v0.16 it paints a 320x240 GFXSurface, verifies `event_damage` goes
  only to the subscribed client with the full-screen rect and damage id 1,
  acks it (pending count 0), scrolls a window and verifies the second damage
  rect (30,40,90,70) / id 2, then checks disconnect clears the still-pending
  entry.
- `examples/nexs31_desktop.nina` — the real NeXS31 desktop demo (SVG-icon
  asset cache, window server, Mach transport, typed display lists), compiled
  to `tmp/rv32/nexs31_desktop.nbc` (~236 KB) and embedded; run on the target
  VM with `--bounded 14` (scripted pointer/text/key events, virtual clock)
  and checked against the host summary and 8 golden frame hashes.
- `examples/rv32_gfx.nina` — target-profile GFX present sample: 4x4
  RGBA8888 frame with transparent, partial-alpha and opaque pixels presented
  over a translucent background `(8,16,24,200)`; checked against host
  `NINA-78 run` and used to verify the `rv32_fill_rect` + `rv32_blit_rgba`
  present path (host reference vs target frame hash `22c8a912`, 1213 VM
  steps).
- `examples/rv32_gfx565.nina` — target-profile RGB565 present sample: 2x2
  packed RGB565 frame (red/green/blue/mid-gray) presented over a background;
  checked against host `NINA-78 run` and used to verify the
  `rv32_fill_rgb565` + `rv32_copy_rgb565` present path (host reference vs
  target frame hash `1ef86d63`, 121 VM steps).
- `examples/rv32_surface565.nina` — `GFXSurface` with `bytes_per_pixel = 2`
  (stride 8, capacity 32), `fill_rect(1,1,2,2,255,128,64,255)` through
  `surface_fill_rgb565`, printing the packed little-endian bytes (`8,252`)
  and `get_pixel` result (`248,128,64`); since v0.12 it also draws `"A"` in
  red through `NXCanvas#text` -> `surface_text_rgb565` (the 9 extra lines are
  the call result `true` and the first 8 surface bytes). Since v0.19 it also
  calls `GFXFont#draw` on a 12x8 RGB565 surface and a 12x8 RGBA8888 surface
  (cell 5x7, glyph `A`), exercising `surface_text_cells_rgb565` and
  `surface_text_cells_rgba`. 29 lines, 2000 VM steps, matched against host
  `NINA-78 run`.
- `examples/nexs31_wire_fixture.nina` — uses `lib/nexs31_wire.nina`
  (`NXMsg`/`NXWireWriter`) to encode a real `create_window` message
  (seq 7, window 42 `"Pi"` at `(1,2)` 80×60, visible, one fill op) into
  `tmp/rv32/fixture.bin`.
- `tests/run_rv32.sh` — the gate (also `make test-rv32`).

## Kernels (hand-written RV32 assembly)

`target/rv32/rv32_kernels.S` ports the seven hot paths from
`lib/nexs31.nina` / `lib/nexs31_assets.nina` (ILP32 calling convention,
M-extension `mul`/`divu`, callee-saved `s0–s11` preserved):

| Kernel | Reference path | Semantics |
|---|---|---|
| `rv32_fill_rect(s, x, y, w, h, rgba)` | `NXCanvas#fill` / `GFXSurface#fill_rect` | Clipped opaque RGBA88 rectangle fill; clips to clip rect and surface bounds; `rgba` packed `r \| g<<8 \| b<<16 \| a<<24` so a word store writes `r,g,b,a`. |
| `rv32_fill_rgb565(s, x, y, w, h, rgb565)` | `GFXSurface#fill_rect` (`bpp == 2`) via `surface_fill_rgb565` | Clipped opaque RGB565 rectangle fill; stores the packed 16-bit pixel little-endian (`sh`, 2-byte stride). |
| `rv32_copy_rgb565(s, src, src_pitch, x, y, w, h)` | target `gfx_present` (format 1) | Clipped copy of an RGB565 rectangle from a pitch-strided source into an RGB565 `Rv32Surface`; used to upload the full-frame present into the static output buffer after `rv32_fill_rgb565` background clear. |
| `rv32_blit_rgba(s, bmp, x, y, scale)` | `NXCanvas#draw_bitmap` (`bpp == 4`) | RGBA88 bitmap → RGBA88 surface, integer scale, clip to clip rect + surface, skips `sa == 0`, copies word when `sa == 255`, partial alpha blends RGB as `(src*sa + dst*(255-sa))/255` and leaves destination alpha untouched (same as the host path). |
| `rv32_blit_rgb565(s, bmp, x, y, scale)` | `NXCanvas#draw_bitmap` (`bpp == 2`) | RGBA88 bitmap → RGB565 surface, integer scale, clip, `sa > 0` packs `(r>>3)<<11 \| (g>>2)<<5 \| (b>>3)` little-endian. |
| `rv32_rgba_to_rgb565(src, src_pitch, dst, dst_pitch, w, h)` | presentation path | Packs an RGBA88 surface into RGB565 for LCD/PPA output. |
| `rv32_raster_poly(args)` | `NXAsset#raster_poly` + `NXBitmap#put` | Even-odd scanline polygon fill with pixel-centre sampling (`yc2 = 2y+1`), 1/1024-pixel fixed-point intersections using Ruby floor division, insertion sort, `ceil_div1024` (positive ceil / negative floor), and source-over composite (`a==255` opaque word store, partial alpha blends RGB and destination alpha). Caller supplies pixels/pitch/width/height, vertex `xs`/`ys`/count, packed `rgba` and an intersection `scratch` array/capacity (`Rv32PolyArgs`). 32-bit coordinate range assumption documented in the assembly (|coords| ≤ 256). |

`Rv32Surface` mirrors the host `NXCanvas` state (`pixels`, `pitch`, `width`,
`height`, `clip_x`, `clip_y`, `clip_w`, `clip_h`); `Rv32Bitmap` mirrors the
`NXBitmap` header (`pixels`, `width`, `height`).

The parity harness fills surfaces with a deterministic LCG (including
clipping edges, negative destinations, scale 0/1/2/3, `sa` values 0/255/
partial) plus a 32×32 RGBA bitmap for polygons (logo diamond, concave star,
partial-alpha composite, negative/oversize clipping, flat degenerate and
offscreen cases) and prints FNV-1a checksums for reference and assembly
buffers: all 27 cases (`fill.*`, `fillblend.*`, `fill565.*`, `copy565.*`,
`blit_rgba.*`, `blit_565.*`, `pack`, `poly.*`) match (`ok=1`) on the
RV32/QEMU run and are identical to the host reference transcript.
`rv32_fill_rect_blend` (v0.18) clips like `rv32_fill_rect` and applies the
same NXBitmap#put source-over formula as `.Lpoly_put_pixel` per pixel:
`a == 0` no-op, `a == 255` or `da == 0` stores rgba, partial alpha computes
`out_a = (a*255 + da*(255-a))/255` and blends RGB with `(out_a*255)` as
denominator, writing alpha `out_a`.

## Mach adapter and wire protocol on RV32

`src/mach.c` (the same host file, compiled with `-DSP_MACH_FREESTANDING` so
the v0.17 POSIX shared-memory backend is excluded) is compiled for
`riscv32-freestanding-none` using the minimal `target/rv32/compat/string.h`
and `string.c` (`memcpy`/`memset`/`memchr`/`memcmp` only). The host reference
build also passes `-DSP_MACH_FREESTANDING`, keeping in-process semantics so
host/target transcripts match. On QEMU the transcript verifies:

- `mach_port_allocate()` → 0, `mach_port_bootstrap_register("com.nexs31.window", 0)`,
  `mach_port_bootstrap_lookup(...)` → 0;
- `mach_msg_send(0, fixture, 82)` → pending `0->1`,
  `mach_msg_receive` returns 82 bytes identical to the NINA-produced fixture;
- `mach_port_destroy(0)` while the send right is held → `false`,
  `mach_port_deallocate(0)` → `true`, then `mach_port_destroy(0)` → `true`.

The transcript also decodes the fixture with the same wire layout as
`lib/nexs31_wire.nina` and checks every field:

```
mach server=0 lookup=0 pending=0->1 len=82 roundtrip=1 destroy_busy=0 dealloc=1 destroy=1
wire msg=10 seq=7 window=42 title=Pi x=1 y=2 w=80 h=60 visible=1 focused=0 ops=1
wire op=1 fill=0,0,10,10,255,0,0,255
```

This proves the host NINA client's wire bytes reach and parse unchanged on
the RV32 target; no protocol change was needed.

## NINA bytecode on RV32 (target-profile subset, v0.20)

`target/rv32/rv32_nbc.c` loads the same `NBC1` container written by
`src/bcfile.c` (validates magic/version and all tables against the blob
length) and executes an expanded subset of the host bytecode VM:

- **values**: `nil`, `bool`, signed 64-bit `int`, `string`, `array`,
  `object` (classes with single-inheritance method lookup and up to 40
  ivars per object), `bytes` (`Bytes.new` fixed-length byte buffer).
- **opcodes**: `PUSH_INT/PUSH_STR/PUSH_NIL/TRUE/FALSE/SELF`,
  `LOAD_LOCAL`/`STORE_LOCAL`, `LOAD_IVAR`/`STORE_IVAR`, `ADD` (int add and
  string concatenation), `SUB/MUL/DIV/MOD` (Ruby floor division/modulo like
  `src/checked.c`), `LT/LE/GT/GE/EQ/NE` (int compare; `EQ/NE` for
  int/bool/nil/string/identity), `NEG`, `NOT`, `JMP`,
  `JMP_IF_FALSE`/`JMP_IF_TRUE`, `BREAK`/`NEXT`, `POP`, `DUP`, `DUP2`,
  `INDEX`/`INDEX_SET` (arrays with negative indices and append-at-len;
  strings index to a one-byte string; bytes index/set integers),
  `ARRAY_LIT`, `NEW` (allocates object + calls `initialize`), `SEND` (user
  method dispatch along the class chain, then builtin fallback),
  `DEF_CLASS`/`DEF_METHOD` (skipped; metadata comes from the `.nbc`
  class/method tables), `RETURN`, `HALT`.
- **builtins**: `puts`/`print` (0–4 scalar/string args), `to_s`, `ord`,
  `char_by_code`, `value_type`, `Bytes.new(n)`, `read_file(path)` over the
  embedded read-only file table (`assets/nxv/manifest.txt` + `.nxv` icons,
  generated by `tools/files2blob.py`), all 8 `mach_port_*`/`mach_msg_*`
  bindings calling the same `src/mach.c` adapter as the host; receiver
  methods `length`/`size`/`to_s`/`split(sep)`/`to_i` on strings,
  `length`/`size`/`push`/`pop` on arrays, `length`/`size` on bytes, `to_s`
  on int; `args()` (from `rv32_nbc_set_args`, used for `--bounded 14`) and
  the seven **headless GFX builtins**: `gfx_open` (one in-memory
  RGBA8888/RGB565 session, at most 640×480 pixels; returns `[session, [w, h,
  output_w, output_h, format, flags]]`), `gfx_present` (validates
  pitch/bytes/destination like `fn_gfx_present`, full-frame presents only
  because the target output geometry equals the session geometry; RGBA8888
  frames use an `Rv32Surface` over the static `nbc_gfx_out` buffer:
  `rv32_fill_rect` clears the background and `rv32_blit_rgba` uploads the
  frame with source-over blending, then the output's RGB bytes are hashed
  into `rv32_gfx_frame_hashes[]`; RGB565 frames clear an RGB565 output with
  `rv32_fill_rgb565`, upload with `rv32_copy_rgb565`, then hash the output
  expanded to RGB like the host PPM dump), `gfx_poll` (always `nil`: no native input on the target
  profile), `gfx_now_ns`/`gfx_sleep_ns` (virtual monotonic clock advanced
  only by sleeps), `gfx_close` (returns `true`) and `gfx_error` (`nil`);
  `exit(code)` returns code `-27`; and the ten native surface operations
  `surface_fill_rgba`, `surface_rect_rgba`, `surface_fill_rgb565`,
  `surface_blit_rgba`, `surface_blit_rgb565`, `surface_raster_poly`,
  `surface_text_rgba`, `surface_text_rgb565`, `surface_text_cells_rgba` and
  `surface_text_cells_rgb565` (argument checks mirror `src/surface.c`; they
  call `rv32_fill_rect`, `rv32_fill_rect_blend`, `rv32_fill_rgb565`,
  `rv32_blit_rgba`, `rv32_blit_rgb565`, `rv32_raster_poly`, and
  `rv32_fill_rect` / `rv32_fill_rgb565` per scaled glyph pixel block or
  `GFXFont#draw` cell pixel, with 3..64 vertices for polygons and the
  documented |coords| ≤ 256 assumption). The text builtins take the 665-byte
  font data string from `GFXFont#data`; `NBC_ARG_MAX` was raised to 18 for
  their 14..17 arguments.
- **limits**: 1024 names / 64 classes / 512 methods tables, 256-slot value
  stack, 40 locals per frame, call depth 32, 256 objects, 2048-element array
  cap, 1 MiB bump heap reset at each run (no GC), **200M-step budget** (the
  bounded desktop render uses **295,341 steps** since v0.20 adds per-window
  backing stores (chrome + body rendered once into an `NXBitmap`, composited
  by `draw_bitmap`, rebuilt only on size/scroll/active changes, -46,928 steps
  versus direct repaint) and fixes inactive title bars; RGBA8888 text glyphs
  moved to `surface_text_rgba` (v0.11), opaque `NXAsset#raster_rect` moved to
  `surface_fill_rgba` (v0.12), the v0.13 per-request sender trailer added a
  few transport checks per drain, v0.14 `close` sends the disconnect trailer,
  v0.15 adds window scroll offset in `paint_window`, v0.16 adds the damage
  notification loop in `paint` and v0.18 routes partial-alpha raster_rect
  through `surface_rect_rgba`; it was 342,269 in v0.18/v0.19, 342,047 in
  v0.16/v0.17, 340,971 in v0.15, 340,545 in v0.14, 339,790 in v0.13,
  335,760 in v0.12, 624,987 in v0.11, 6,271,869 in v0.9/v0.10 and
  56,165,638 in v0.7/v0.8); VM state is static (not on the target stack),
  target stack 256 KiB, BSS footprint of the test ELF is ~2.75 MiB (1 MiB VM
  heap + 1.17 MiB GFX output buffer + `NbcObj` table sized for 40
  ivars/object + stack/buffers), text ~751 KiB with the embedded
  transport/desktop/gfx bytecode and the sample blobs (`rv32_surface565.nbc`
  embeds the `nexs31`/`gfx` classes for the `NXCanvas#text`/`GFXFont#draw`
  calls; the transport/desktop blobs grew with v0.13–v0.18 and v0.20 adds
  backing-store methods). `NBC_IVAR_MAX` is 40 (NXDesktop now uses 36 ivars).
- **rejected** (`rc < 0`): contracts/`old`/`result` opcodes, floats,
  decimals, hashes, blocks/`SEND_BLOCK`, actors, other builtins; native
  window/event/input paths of GFX (the target profile is headless);
  non-full-frame presents, non-tight-pitch RGBA8888 presents (`-26`).

`examples/rv32_sum.nina` runs in **276 VM steps** and prints `63`;
`examples/rv32_objects.nina` runs in **213 VM steps** and prints 12 lines;
both match host `NINA-78 run`. The full NeXS31 transport probe compiled to
`.nbc` runs in **155047 VM steps** and reproduces the host 109-line output
(see transcript below), including asset rasterisation from embedded `.nxv`
files (`NXAssetCache` -> `NXBitmap` -> `Bytes`), wire codec
(`NXWireWriter`/`NXWireReader`), window server/client and Mach messaging.
The bounded desktop demo (`--bounded 14`) runs in **295,341 VM steps**
(342,269 in v0.18/v0.19, 342,047 in v0.16/v0.17, 340,971 in v0.15, 340,545 in
v0.14, 339,790 in v0.13, 335,760 in v0.12, 624,987 in v0.11, 6,271,869 in
v0.9/v0.10, 56,165,638 before v0.9), prints the same
11-line summary as the host (`13, 8, false, 0, 1, 140, 88, false, ok, true,
true`) and presents 8 frames whose FNV-1a hashes are identical to the host
SDL logical frames:
`88a53cec 6c10f253 c8621c49 96a78c13 70d2b22c 2f3c91ec 99070e42 6023f32a`
(v0.19 hashes were `f34ac82c 07530713 51226575 a243b7bb 727ffcb4 e17e2d2c
b2f548be 2352895c`, changed by the inactive-title-bar fix).
Its RGBA8888 present path now runs through the `Rv32Surface` output buffer:
each frame is background-cleared by `rv32_fill_rect` and uploaded with
`rv32_blit_rgba` before hashing the output; the host reference build aliases
those calls to `rv32_ref_fill_rect`/`rv32_ref_blit_rgba`, so the
host↔target transcript diff proves the assembly present path equals the C
reference on all 8 frames. `examples/rv32_gfx.nina` adds a 4x4 compositing
case (transparent skipped, partial-alpha blend preserves destination alpha,
opaque copy, translucent background): 1213 VM steps, hash `22c8a912`,
identical to an independent Python composite. Since v0.9, the libraries call
the native surface builtins `surface_fill_rgba` (RGBA8888
`GFXSurface#fill_rect`), `surface_blit_rgba`/`surface_blit_rgb565`
(`NXCanvas#draw_bitmap`) and `surface_raster_poly` (`NXAsset#raster_poly`):
on target these run the assembly kernels directly from the VM (host reference
build uses `rv32_ref_*`), so host↔target transcript parity covers fill,
RGBA/RGB565 blit and polygon compositing inside the desktop render and asset
rasterisation. Since v0.10 RGB565 sessions also present through the output
surface (`rv32_fill_rgb565` background + `rv32_copy_rgb565` upload):
`examples/rv32_gfx565.nina` runs in 121 VM steps with hash `1ef86d63`
(verified independently from the RGB565→RGB expansion), and
`examples/rv32_surface565.nina` exercises `surface_fill_rgb565` through
`GFXSurface#fill_rect`, `surface_text_rgb565` through `NXCanvas#text` and
`surface_text_cells_rgb565`/`surface_text_cells_rgba` through `GFXFont#draw`
(29 lines, 2000 VM steps). Since v0.11 `NXCanvas#text` on RGBA8888 surfaces
calls `surface_text_rgba`; since v0.12 RGB565 surfaces call
`surface_text_rgb565` (the 5x7 glyph bitmaps come from `GFXFont#data`, 665
bytes; each lit glyph pixel becomes a clipped `rv32_fill_rect` /
`rv32_fill_rgb565` block on target / raw byte loop in `src/surface.c` on
host), and `NXAsset#raster_rect` rectangles call `surface_fill_rgba` when
opaque or `surface_rect_rgba` when `0 < a < 255`.
Together these cut the desktop from 6,271,869 (v0.9/v0.10) to 624,987
(v0.11) to 335,760 VM steps (v0.12) with identical frame hashes. Since
v0.13 `NXClient` appends its reply port to every request so the server
registers multiple clients and routes replies/events to the sender (window
ownership is tracked separately); this adds 4,030 desktop steps and 26
transport transcript lines with byte-identical frames. Since v0.14 a
`disconnect` message (id 17, sent explicitly or automatically by
`NXClient#close`) unregisters the client, hides its visible windows, clears
their owner slot, updates focus and restores the fallback port; the desktop
gains 755 steps and the transport probe 10 transcript lines. Since v0.15
`resize_window`/`scroll_window` (ids 18/19) update `NXWindow#set_size` (min
60x56) and `#scroll_by` (clamped at 0); `paint_window` offsets the body origin
by `-scroll_y` inside the body clip, and the desktop gains 426 steps plus 9
probe lines. A host-only headless integration probe
(`examples/nexs31_window_ops.nina`, 30 lines) paints a 160x120 surface to
verify scroll clipping/clamping and body growth after resize. Since v0.16
`subscribe_damage` (id 23) marks a client subscribed; `paint` sends one
`event_damage` (id 40, header seq = damage id, body x,y,w,h) per subscribed
client with the painted dirty rect (full screen for the initial paint) and
records a pending entry; `damage_ack` (id 41, body damage id) clears it and
`disconnect` drops pending entries for that client. Host-only test additions
cover the two paints (full screen and scrolled window rect) and ack/pending
counts; the desktop gains 1,076 steps and the transport probe 21 transcript
lines. Since v0.18 `surface_rect_rgba` (12 args, clipped source-over rect via
`rv32_fill_rect_blend`) replaces the remaining NINA per-pixel loop in
`NXAsset#raster_rect`. Since v0.20 `NXWindow` owns a local-coordinate
`NXBitmap` backing store (`NXBitmap` gained the surface-compatible
`stride`/`bytes_per_pixel`/`fill_rect` view); `paint_window` renders chrome +
body only when the backing is missing, resized, scrolled or its active flag
changed and composites it with `draw_bitmap` clipped to the dirty rect;
`backing_build_count`/`backing_blit_count` report builds/blits and
`examples/nexs31_backing.nina` checks them on host. v0.20 also fixes the
`if active` truthiness bug (0 is truthy in NINA), so inactive windows render
their grey 176 title bar; all 8 desktop frame hashes and the two host PPM
checksums changed accordingly (`437008832`/`521754660`). Since v0.19
`surface_text_cells_rgba` (14 args) and
`surface_text_cells_rgb565` (14 args) implement the `GFXFont#draw` cell
renderer: raw pixels at `(x + i*cell_w + col*cell_w/5, y + row*cell_h/7)`
for lit 5x7 glyph bits from the 665-byte font data (non-printable bytes
skipped, clipped to the surface); `GFXFont#draw` uses them for the
single-line fitting fast path and per character in the wrapped/scrolling
loop, falling back to the NINA `glyph` loop only outside that path. The
remaining NINA pixel paths are the defensive `NXCanvas#text` fallback (font
data != 665 bytes) and that `GFXFont#draw` fallback loop.

## Verified transcript (RV32 = host, 235 lines)

The first 212 lines are the kernel/Mach/VM checks (27 kernel parity cases
including `poly.*`, `fillblend.*`, `fill565.*`, `copy565.*`, Mach fixture
round-trip and field decode, `nbc sum`, `nbc objects`, the 111 transport
lines, the 11 `nbc gfx` lines, the 11 `gfx565` lines and the 31 `surf565`
lines); the last 23 lines are the bounded desktop render on the target VM:

```
...
nbc transport begin
1
1
true
320
240
1
true
10
20
30
5
1
44
55
1
false
-1
1
true
10
5
false
0
1
409
hi
hi
true
true
true
true
3
2
404
true
2
true
true
nexs31-client
true
5
1
true
1
20
9
10
1
12
true
8
1
yo
hi
20
false
3
true
true
90
70
0
4
0
6
1
422
4
1
true
1
0
1
1
1
0
0
320
240
0
true
2
2
30
40
90
70
1
true
1
true
false
-1
0
false
false
true
0
-1
true
true
false
true
32
28
15
14
15
14
nbc transport status=0 steps=155047
nbc gfx begin
4
4
4
4
2
true
true
nbc gfx status=0 steps=1213
gfx frames=1
gfx frame=0 hash=22c8a912
nbc gfx565 begin
2
2
2
2
1
true
true
nbc gfx565 status=0 steps=121
gfx565 frames=1
gfx565 frame=0 hash=1ef86d63
nbc surf565 begin
true
0
0
8
252
8
252
248
128
64
true
0
0
0
248
0
248
0
248
true
0
248
0
248
true
10
0
10
0
nbc surf565 status=0 steps=2000
nbc desktop begin
13
8
false
0
1
140
88
false
ok
true
true
nbc desktop status=0 steps=295341
desktop frames=8
desktop frame=0 hash=88a53cec
desktop frame=1 hash=6c10f253
desktop frame=2 hash=c8621c49
desktop frame=3 hash=96a78c13
desktop frame=4 hash=70d2b22c
desktop frame=5 hash=2f3c91ec
desktop frame=6 hash=99070e42
desktop frame=7 hash=6023f32a
failures=0
```

The transport section matches `./build-sdl/NINA-78 examples/nexs31_transport.nina`
(and `NINA-78 run tmp/rv32/nexs31_transport.nbc`) line for line: window
creation with a 5-op display list, remote move/hide/show/focus/raise/close,
duplicate-window error 409, typed text/quit events, malformed payload, unknown
message id 404, pending counts, Mach teardown, and tx/rx counters (server
15 rx / 13 tx, client 13 tx / 13 rx). The desktop section matches the host
golden summary and, frame by frame, the host SDL PPM hashes for
`examples/nexs31_desktop.nina --bounded 14`: scripted icon select/activate,
window drag, typed text, close box, Workspace raise, quit. Changing desktop
visuals (text, colours, layout) changes these frame hashes and requires
updating `tests/run_rv32.sh` together with `tests/run_nexs31.sh`. The full
transcript is produced and diffed on both `rv32ima`/`ilp32` and
`rv32imafc`/`ilp32f` ELFs.

## Non-claims and next steps

This is a **QEMU virt bare-metal profile**, not an ESP32-S31 image. Not yet
implemented:

- ESP32-S31 hardware or `esp-emu` boot; Sv32/Linux userland, `libmach`
  syscalls, `esp-emu` golden CI; UART is QEMU's 16550 at `0x10000000`, exit
  is `sifive_test`, no flash/PSRAM/cache/DMA setup.
- LCD/PPA/2D-DMA HAL: `rv32_rgba_to_rgb565` is a scalar present pack;
  PPA/2D-DMA and panel timing are next; the hard-float build uses the
  `ilp32f` ABI but contains no floating-point kernels yet.
- Full NINA runtime on RV32: the target VM still rejects contracts/blocks,
  actors, hashes, floats/decimals and builtins other than the documented
  set, has no GC (fixed 1 MiB bump heap, reset per run) and uses embedded
  read-only assets rather than a filesystem. Both the transport probe and a
  bounded **headless** desktop render run on the target VM with host-identical
  output and frame hashes; there is no native window, keyboard/pointer input
  or resize path on the target profile (`gfx_poll` always returns `nil`,
  time is a virtual clock advanced by `gfx_sleep_ns`), present is full-frame
  through an `Rv32Surface` for both formats (RGBA8888: `rv32_fill_rect` +
  `rv32_blit_rgba`; RGB565: `rv32_fill_rgb565` + `rv32_copy_rgb565`),
  RGBA8888/RGB565 fills, RGBA/RGB565 blits, polygon raster, RGBA8888/RGB565
  text, all `NXAsset#raster_rect` (opaque + blended) and the `GFXFont#draw`
  fast path / per-character cell renderer go through native surface builtins
  on host and target, while the defensive `NXCanvas#text` fallback (font data
  != 665 bytes) and the `GFXFont#draw` fallback glyph loop still run in NINA,
  and the assembly polygon kernel documents a |coord| ≤ 256 range assumption.
- No meaningful cycle benchmark on QEMU (TCG timing is not S31 hardware);
  benchmark numbers must come from a real board or `esp-emu`.

Next target steps: (1) add an ESP32-S31 HAL backend behind the same
`Rv32Surface`/kernel ABI (fbdev/PPA/DMA when a Linux image or `esp-emu` is
available), (2) benchmark and tune the kernels on hardware, (3) full runtime
contracts/blocks and a reusable heap/GC on RV32, (4) cross-process Mach on
RV32 (e.g. target `libmach`) keeping the wire protocol unchanged; the host
POSIX shared-memory backend is host-only (`SP_MACH_FREESTANDING` on target).
