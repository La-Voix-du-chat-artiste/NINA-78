# NeXS31 RV32 target profile — bare-metal bring-up (v0.6)

Status: RV32IMA/ILP32 **and** RV32IMAFC/ILP32F target profiles implemented
and verified under QEMU `virt` (`qemu-system-riscv32`) on the macOS host.
This is roadmap item 3 in `docs/nexs31.md`: hand-written RV32 assembly
kernels for the hot display paths (fill, RGBA/RGB565 blits, present pack,
and the even-odd polygon scanline rasteriser with source-over composite), the
host Mach adapter compiled unchanged for RV32, and a NINA `.nbc`
target-profile VM (classes/methods/ivars, arrays, strings, Bytes, embedded
`read_file`, Mach builtins) that now runs the **actual NeXS31 transport probe
bytecode** (`examples/nexs31_transport.nina` plus all `lib/nexs31*.nina` /
`lib/gfx.nina` classes and the embedded `.nxv` assets) with output identical
to the host. ESP32-S31 hardware/`esp-emu` and the LCD/PPA/2D-DMA HAL are
**not** part of this increment (see Non-claims).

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
   `0x80000000` with a 64 KiB stack, 16550 UART at `0x10000000` and
   `sifive_test` at `0x100000` for pass/fail exit.
2. `build-rv32/rv32_host_ref` — the same transcript program compiled for the
   host with `-DRV32_HOST_TEST`, where kernel calls are aliased to the C
   reference in `target/rv32/rv32_ref.c`.
3. `build-rv32/nexs31_rv32_f.elf` — the same sources for `rv32imafc`/`ilp32f`
   (single-float ABI), run with QEMU `-cpu rv32`, transcript must match too.

It runs both and requires **bit-identical transcripts** (86 lines), then
checks that the `.nbc` outputs from the RV32 VM equal the host
`NINA-78 run` outputs for `examples/rv32_sum.nina` (`63`),
`examples/rv32_objects.nina` (12 lines) and `examples/nexs31_transport.nina`
(43 lines, the full NeXS31 client/server transport probe), and that the
NINA-produced wire fixture is 82 bytes. `tools/files2blob.py` embeds
`assets/nxv/manifest.txt` and the five `.nxv` icon files for the target VM's
`read_file` builtin. The gate also cross-builds the same sources for the
S31 hard-float profile (`rv32imafc`/`ilp32f`, single-float ABI) and requires
the same transcript under QEMU `-cpu rv32`.

## Layout

```
target/rv32/
├── rv32.h            surface/bitmap ABI, kernel prototypes, I/O shims
├── start.S           _start, .bss zeroing, mtvec trap handler, pass/fail
├── link.ld           QEMU virt RAM map (0x80000000, 16 MiB, stack at top)
├── uart.c            16550 UART output, decimal/hex printers, sifive_test
├── string.c          freestanding memcpy/memset/memchr/memcmp
├── compat/string.h   minimal <string.h> so src/mach.c builds on target
├── rv32_kernels.S    hand-written RV32IMA assembly kernels (4 hot paths)
├── rv32_ref.c        bit-exact C reference (same formulas as lib/nexs31.nina)
├── rv32_int64.c      __divdi3/__moddi3/__udivdi3/__umoddi3 for RV32
├── rv32_nbc.c        minimal NINA .nbc target-profile VM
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
  ~210 KB: 18 classes, 250 methods, 24k code words) and embedded with
  `tools/bin2blob.py`; `tools/files2blob.py` generates the embedded asset
  file table `assets_blob.c`.
- `examples/nexs31_wire_fixture.nina` — uses `lib/nexs31_wire.nina`
  (`NXMsg`/`NXWireWriter`) to encode a real `create_window` message
  (seq 7, window 42 `"Pi"` at `(1,2)` 80×60, visible, one fill op) into
  `tmp/rv32/fixture.bin`.
- `tests/run_rv32.sh` — the gate (also `make test-rv32`).

## Kernels (hand-written RV32 assembly)

`target/rv32/rv32_kernels.S` ports the four hot paths from
`lib/nexs31.nina` (ILP32 calling convention, M-extension `mul`/`divu`,
callee-saved `s0–s11` preserved):

| Kernel | Reference path | Semantics |
|---|---|---|
| `rv32_fill_rect(s, x, y, w, h, rgba)` | `NXCanvas#fill` / `GFXSurface#fill_rect` | Clipped opaque RGBA88 rectangle fill; clips to clip rect and surface bounds; `rgba` packed `r \| g<<8 \| b<<16 \| a<<24` so a word store writes `r,g,b,a`. |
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
buffers: all 19 cases (`fill.*`, `blit_rgba.*`, `blit_565.*`, `pack`,
`poly.*`) match (`ok=1`) on the RV32/QEMU run and are identical to the host
reference transcript.

## Mach adapter and wire protocol on RV32

`src/mach.c` (the exact host file, unmodified) is compiled for
`riscv32-freestanding-none` using the minimal `target/rv32/compat/string.h`
and `string.c` (`memcpy`/`memset`/`memchr`/`memcmp` only). On QEMU the
transcript verifies:

- `mach_port_allocate()` → 0, `mach_port_bootstrap_register("com.nexs31.window", 17, 0)`,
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

## NINA bytecode on RV32 (target-profile subset, v0.6)

`target/rv32/rv32_nbc.c` loads the same `NBC1` container written by
`src/bcfile.c` (validates magic/version and all tables against the blob
length) and executes an expanded subset of the host bytecode VM:

- **values**: `nil`, `bool`, signed 64-bit `int`, `string`, `array`,
  `object` (classes with single-inheritance method lookup and up to 32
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
  on int.
- **limits**: 1024 names / 64 classes / 512 methods tables, 256-slot value
  stack, 40 locals per frame, call depth 32, 256 objects, 2048-element array
  cap, 1 MiB bump heap reset at each run (no GC), 20M-step budget; VM state
  is static (not on the target stack), target stack 256 KiB, BSS footprint
  of the test ELF is ~1.49 MiB (text ~243 KiB).
- **rejected** (`rc < 0`): contracts/`old`/`result` opcodes, floats,
  decimals, hashes, blocks/`SEND_BLOCK`, actors, GFX builtins (`gfx_*`),
  other builtins.

`examples/rv32_sum.nina` runs in **276 VM steps** and prints `63`;
`examples/rv32_objects.nina` runs in **213 VM steps** and prints 12 lines;
both match host `NINA-78 run`. The full NeXS31 transport probe compiled to
`.nbc` runs in **53773 VM steps** and reproduces the host 43-line output
(see transcript below), including asset rasterisation from embedded `.nxv`
files (`NXAssetCache` -> `NXBitmap` -> `Bytes`), wire codec
(`NXWireWriter`/`NXWireReader`), window server/client and Mach messaging.

## Verified transcript (RV32 = host, 86 lines)

The first 41 lines are the v0.5 kernel/Mach/VM checks (19 kernel parity cases
including `poly.*`, Mach fixture round-trip and field decode, `nbc sum`,
`nbc objects`); the last 45 lines are the real NeXS31 transport probe running
on the target VM:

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
false
true
true
false
true
15
13
13
13
nbc transport status=0 steps=53773
failures=0
```

The transport section matches `./build-sdl/NINA-78 examples/nexs31_transport.nina`
(and `NINA-78 run tmp/rv32/nexs31_transport.nbc`) line for line: window
creation with a 5-op display list, remote move/hide/show/focus/raise/close,
duplicate-window error 409, typed text/quit events, malformed payload, unknown
message id 404, pending counts, Mach teardown, and tx/rx counters (server
15 rx / 13 tx, client 13 tx / 13 rx). The full transcript is produced and
diffed on both `rv32ima`/`ilp32` and `rv32imafc`/`ilp32f` ELFs.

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
  actors, hashes, floats/decimals and GFX builtins, has no GC (fixed 1 MiB
  bump heap, reset per run) and uses embedded read-only assets rather than a
  filesystem. The transport probe runs (headless desktop/transport logic),
  but `examples/nexs31_desktop.nina` cannot run yet because `GFX` calls
  `gfx_open/present/poll/...` native builtins and the desktop renderer is
  not wired to the RV32 kernels. The assembly polygon kernel documents a
  |coord| ≤ 256 range assumption.
- No meaningful cycle benchmark on QEMU (TCG timing is not S31 hardware);
  benchmark numbers must come from a real board or `esp-emu`.

Next target steps: (1) bind the target VM's `gfx_*` builtins to an in-memory
`Rv32Surface` framebuffer backed by the assembly kernels (and run a bounded
`nexs31_desktop` render on RV32 with a golden frame checksum), (2) add an
ESP32-S31 HAL backend behind the same `Rv32Surface`/kernel ABI (fbdev/PPA/
DMA when a Linux image or `esp-emu` is available), (3) benchmark and tune
the kernels on hardware.
