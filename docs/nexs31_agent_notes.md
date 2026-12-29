# NeXS31 — notes for future agents (v0.20 handoff)

Status snapshot: `NeXS31` branch on top of NINA-78 master. Host implementation
is complete through v0.3 (SDL3 window server + vector asset cache + Mach-shaped
client/server transport); RV32 bare-metal target profile is complete through
v0.20 (assembly kernels incl. blended RGBA rect fill, Mach adapter with host
POSIX shared-memory cross-process backend + multi-client window server with
disconnect cleanup + resize/scroll + opt-in damage ack + per-window RGBA
backing stores, NINA `.nbc` VM running the real NeXS31 transport probe and
the bounded desktop render in 295,341 VM steps with host-identical frame
hashes under QEMU; both RGBA8888 and RGB565 present paths
are routed through an `Rv32Surface` and the fill/blit/copy kernels; native
NINA-visible surface builtins `surface_fill_rgba`/`surface_rect_rgba`/
`surface_fill_rgb565`/`surface_blit_rgba`/`surface_blit_rgb565`/
`surface_raster_poly`/`surface_text_rgba`/`surface_text_rgb565`/
`surface_text_cells_rgba`/`surface_text_cells_rgb565` are backed by the same
kernels on target and by `src/surface.c` on host). Read `docs/nexs31.md` (host),
`docs/rv32_target.md` (RV32) and
`plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` (combined discovery + coding
plan archive) for the *what/why*.

## Where everything lives

| Area | Files |
|---|---|
| Host window server / display lists | `lib/nexs31.nina` (`NXCanvas`, `NXDList`, `NXWindow`, `NXDesktop`) |
| Vector assets (host, SVG → `.nxv`) | `assets/svg/*.svg`, `tools/svg2nxv.py`, `assets/nxv/*.nxv` + `manifest.txt`, `lib/nexs31_assets.nina` (`NXBitmap`, `NXAsset`, `NXAssetCache`) |
| Transport (host) | `src/mach.h`, `src/mach.c` (static in-process table; POSIX `NINA78_MACH_SHM` shared-memory backend), `lib/nexs31_wire.nina` (`NXMsg`, `NXWireWriter`, `NXWireReader`), `lib/nexs31_client.nina` (`NXClient`), `lib/nexs31_apps.nina` (`NXApps`), `lib/nexs31.nina` (server handlers) |
| Demo / examples | `examples/nexs31_desktop.nina` (interactive + `--bounded 14`), `examples/nexs31_transport.nina` (headless 109-line probe, two clients + disconnect + resize/scroll + damage ack), `examples/nexs31_window_ops.nina` (30-line host headless resize/scroll paint probe), `examples/nexs31_mach_ipc.nina` (two-process `NINA78_MACH_SHM` ping/pong demo), `examples/nexs31_wire_fixture.nina` (82-byte `create_window` payload) |
| SDL3 host backend | `src/gfx_sdl.c`, `tests/native_gfx_sdl.c`, `docs/sdl_contracts.md` |
| Native surface ops (host fallback) | `src/surface.h`, `src/surface.c`, `tests/unit/surface_test.c` (builtins in `src/builtins.c`, whitelist in `src/resolve.c`) |
| RV32 target | `target/rv32/` (`start.S`, `link.ld`, `uart.c`, `string.c`, `compat/string.h`, `rv32_kernels.S`, `rv32_ref.c`, `rv32_int64.c`, `rv32_nbc.c`, `rv32_main.c`, `host_io.c`, `rv32.h`) |
| RV32 examples/blobs | `examples/rv32_sum.nina`, `examples/rv32_objects.nina`, `examples/rv32_gfx.nina`, `examples/rv32_gfx565.nina`, `examples/rv32_surface565.nina`, `tools/bin2blob.py`, `tools/files2blob.py` |
| Gates | `tests/run_graphics_sdl.sh`, `tests/run_nexs31.sh`, `tests/run_nexs31_transport.sh`, `tests/run_rv32.sh`, `tests/unit/mach_test.c`, `tests/unit/mach_ipc_test.c`, `tests/unit/surface_test.c` |
| Marketing image | `assets/NeXS31.png` (referenced at the top of `README.md`) |
| Plan archive | `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` |

## Build and verification commands

Run from `NINA-78/`:

```sh
# Default headless build (must stay dependency-free)
make -j2 build/NINA-78 build/mach_test build/mach_ipc_test
./build/mach_test && ./build/mach_ipc_test
sh tests/run_graphics.sh && sh tests/run_pong.sh && make check-alloc

# SDL3 host build (optional host dependency: Homebrew SDL3)
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl build-sdl/mach_test

sh tests/run_graphics_sdl.sh                    # dummy driver
NINA_SDL_DRIVER=cocoa sh tests/run_graphics_sdl.sh   # real macOS window
sh tests/run_nexs31.sh                          # golden frames + asset regen
NINA_SDL_DRIVER=cocoa sh tests/run_nexs31.sh
sh tests/run_nexs31_transport.sh                # 109-line transport probe + window ops + backing probe + cross-process ipc + mach_test

# RV32 target profile (requires zig, qemu-system-riscv32, python3, cc)
sh tests/run_rv32.sh                            # or: make test-rv32
SP_BUILD=build sh tests/run_rv32.sh             # with default headless NINA-78
```

Expected highlights:

- `run_nexs31.sh`: 11 summary lines (`13, 8, false, 0, 1, 140, 88, false,
  ok, true, true`), 8 PPM dumps, golden `cksum`s `frame-0000.ppm` =
  `437008832`, `frame-0007.ppm` = `521754660` (230415 bytes each; v0.20
  inactive-title-bar fix changed the v0.2–v0.19 `3165068560`/`27881232`), and
  `assets/nxv` reproducible from `assets/svg` via `svg2nxv.py --batch`.
- `run_nexs31_transport.sh`: output `OK (109 probe lines, window ops,
  backing store, cross-process ipc, host Mach adapter)`; server 32 rx / 28 tx,
  client1 15 tx / 14 rx, client2 15 tx / 14 rx; also runs the 30-line
  `examples/nexs31_window_ops.nina` headless paint probe, the 38-line
  `examples/nexs31_backing.nina` per-window backing probe (build/blit counts,
  move reuse, scroll/resize/focus invalidation, active/inactive title
  colours), the two-process `examples/nexs31_mach_ipc.nina` ping/pong demo
  (`NINA78_MACH_SHM`), and `mach_test`/`mach_ipc_test` when present.
- `run_rv32.sh`: `RV32 target checks: OK (rv32ima/ilp32 + rv32imafc/ilp32f
  ELFs, 235 transcript lines, parity with host)`; builds and runs both ABIs
  under QEMU `virt`; compares target transcript bit-for-bit with host
  reference build (so the asm present/surface kernels are diffed against
  `rv32_ref_*`, including the 27 kernel parity cases: `fill.*`,
  `fillblend.*`, `fill565.*`, `copy565.*`, `blit_rgba.*`, `blit_565.*`,
  `pack`, `poly.*`); checks `.nbc`
  outputs against host `NINA-78 run` for `rv32_sum` (`63`, 276 steps),
  `rv32_objects` (12 lines, 213 steps), `nexs31_transport` (109 lines, 155047
  steps), `rv32_gfx` (7 lines, 1213 steps), `rv32_gfx565` (7 lines, 121
  steps) and `rv32_surface565` (29 lines, 2000 steps); prints `gfx frames=1` /
  `gfx frame=0 hash=22c8a912` and `gfx565 frames=1` / `gfx565 frame=0
  hash=1ef86d63`; runs the embedded `nexs31_desktop.nbc` with
  `args()` = `["--bounded", "14"]` and requires the 11-line host summary
  (`13, 8, false, 0, 1, 140, 88, false, ok, true, true`, 295,341 steps)
  plus the 8 frame hashes `88a53cec 6c10f253 c8621c49 96a78c13 70d2b22c
  2f3c91ec 99070e42 6023f32a`; when the SDL build is present, dumps the host
  logical frames with `SDL_VIDEODRIVER=dummy` and re-hashes the PPM bytes
  live. The desktop render dropped from 56,165,638 (v0.8) to 6,271,869
  (v0.9/v0.10) to 624,987 (v0.11, native text) to 335,760 (v0.12, native
  opaque `NXAsset#raster_rect`) to 339,790 (v0.13, per-request sender trailer
  in the multi-client transport) to 340,545 (v0.14, disconnect cleanup and
  automatic disconnect from `NXClient#close`) to 340,971 (v0.15, resize/scroll
  messages and body scroll offset in `paint_window`) to 342,047 (v0.16,
  damage notification loop in `paint`) to 342,269 (v0.18, native blended
  `surface_rect_rgba` / simplified `NXAsset#raster_rect`) and down to
  **295,341** in v0.20 (per-window backing stores: chrome/body rendered once
  per invalidation and composited with `draw_bitmap`; inactive title-bar fix
  also changes the 8 frame hashes).

## Non-obvious constraints and pitfalls

- **NINA-78 subset rules**: no `for`, `case`, `unless`, ternary, string
  interpolation; contracts at method top; no receiver-less calls inside
  contracts (`SP_ERR_RESOLVE`); explicit `return` inside conditionals when a
  value is expected. Lib files contain classes only — **do not put `require`
  inside a library file** (nested requires are not supported/flat order is
  required in the main script); main scripts require `lib/gfx.nina`,
  `lib/nexs31_assets.nina`, `lib/nexs31_wire.nina`, `lib/nexs31.nina`,
  `lib/nexs31_apps.nina`, `lib/nexs31_client.nina` in that order.
- **Builtins**: bare calls resolve through both `src/builtins.c` table and
  `src/resolve.c` `is_builtin_name` whitelist — adding a builtin requires
  updating both. The Mach builtins are the 8 functions in `src/mach.h`.
- **Allocator rule**: `make check-alloc` fails on `malloc`/`calloc`/`free`/
  `strdup` etc. anywhere in `src/*.c` except `arena.c`/`main.c`. Host Mach
  adapter uses static pools; target uses static bump heap in
  `target/rv32/rv32_nbc.c`.
- **Scratch hygiene**: only write generated/scratch files under `tmp/`,
  `build*/` (ignored: `build/`, `build-sdl/`, `build-rv32/`, `tmp/*`). The
  RV32 gate points `ZIG_LOCAL_CACHE_DIR`/`ZIG_GLOBAL_CACHE_DIR` into
  `build-rv32/`; do not invoke `zig` without those env vars in new scripts.
- **SDL build isolation**: `NINA78_GFX_SDL=1` and `NINA78_GFX_MACOS=1` are
  mutually exclusive; use `build-sdl/` so tracked `build-macos/` artifacts are
  untouched. Default build must stay headless/dependency-free.
- **Golden desktop frames**: `run_nexs31.sh` compares CRCs; changing text or
  colours in `NXApps`/`NXCanvas` visuals (e.g. About text) intentionally
  changes frames — update golden CRCs in `tests/run_nexs31.sh` after visual
  verification (dump frames with `NINA_SDL_DUMP_PREFIX=tmp/frame` and convert
  PPM → PNG with `sips` if needed).
- **Transport protocol**: 8-byte header (`'N' 'X'`, u16 msg id, u32 seq),
  i32 little-endian fields, u32-length strings, 1024-octet Mach message cap;
  message/opcode IDs in `lib/nexs31_wire.nina`. Since v0.13 `NXClient`
  appends its reply port as an optional trailing int on every request; the
  server's `sender_port(r)` routes replies/events to that port (window
  ownership in `@window_ports` is separate) and falls back to the last hello
  port for raw `NXWireWriter` messages without the trailer (the 82-byte wire
  fixture is unchanged). `NXDesktop#clients` keeps `[port, name]` entries;
  message id 17 `disconnect` (empty body + trailer, fire-and-forget, also sent
  automatically by `NXClient#close`) calls `remove_client`: removes the
  registry entry, hides its visible windows, sets owner slots to `-1`,
  recomputes focus and resets `@client_port`/`@client_name` to the last
  remaining client (or `-1`/`""`). A raw crash without disconnect still leaves
  the entry until teardown. Message id 18 `resize_window` (body id + w + h)
  enforces w >= 60, h >= 56 (else `protocol_errors` + error 422), marks old and
  new rects dirty and acks; id 19 `scroll_window` (id + dy) updates
  `NXWindow#scroll_y` (clamped >= 0) and acks; `paint_window` draws the body at
  `y + 18 - scroll_y` inside the body clip. `examples/nexs31_window_ops.nina`
  is the host paint check (scroll +8 clipping, clamp 0, resize growth). Message
  id 23 `subscribe_damage` (empty body + trailer) marks the sender's
  `@clients` entry `[port, name, 1]`; at the end of `paint` the server captures
  the dirty rect (full screen if `@dirty_full`) and sends id 40 `event_damage`
  (header seq = damage id, body x,y,w,h) to every subscribed client via
  `send_to_port`, tracking `[port, damage_id]` in `@damage_pending` and
  incrementing `damage_sent_count`; id 41 `damage_ack` (int damage_id +
  trailer) removes the matching pending entry; `remove_client` also drops that
  port's pending entries. This is protocol-level only (server still paints
  everything; server-side per-window backing stores exist since v0.20 but no
  client-side redraw loop). `src/mach.c` is an in-process
  static table (16 ports, 16 services, 64 msgs, 32/port) by default; on POSIX
  hosts setting `NINA78_MACH_SHM` to a file path makes it mmap that file
  `MAP_SHARED` (`SpMachShared` header magic + atomic spinlock + space;
  `flock` around first attach/init) so independent processes share
  ports/services/queues. The file is created/initialized by the first process
  and not unlinked by the adapter; tests unlink a fresh path. RV32 and
  `rv32_host_ref` compile `src/mach.c` with `-DSP_MACH_FREESTANDING` (no POSIX
  branch; target also uses `target/rv32/compat/string.h`).
  `tests/unit/mach_ipc_test.c` runs a fresh child via `fork`+`execv` against
  the shared file and checks ping/pong; `examples/nexs31_mach_ipc.nina` runs
  server/client as two NINA processes.
- **Per-window backing store (v0.20)**: each visible `NXWindow` owns an
  `NXBitmap` (RGBA8888, local coordinates) built lazily on first paint or when
  its size changes; `NXBitmap` exposes a surface-compatible view (`stride`,
  `bytes_per_pixel`, `fill_rect` through `surface_fill_rgba`) so
  `NXCanvas.new(backing)` works unchanged. `render_window_backing(w)` draws
  chrome + body at local coordinates; `paint_window` composites the cached
  backing with `draw_bitmap(backing, x, y, 1)` clipped by the desktop dirty
  rect. Invalidate on `scroll_window`, `resize_window` / size mismatch and
  active-flag change; move/raise/dirty repaint reuse it. Counters
  `backing_build_count` / `backing_blit_count`. Inactive windows use
  `if active == 1` (NINA treats `0` as truthy — `if active` was a latent bug
  that made inactive title bars active-coloured until v0.20).
- **RV32 VM** (`target/rv32/rv32_nbc.c`): executes the host `NBC1` `.nbc`
  format; static VM state + 1 MiB heap reset per run (no GC); limits: 1024
  names / 64 classes / 512 methods / 40 locals per frame / call depth 32 /
  256 objects / 2048 array cap / 200M steps (bounded desktop render uses
  295,341 VM steps; before v0.9 the per-pixel NINA fill loops took 56.2M).
  `NBC_IVAR_MAX` was raised from 32 to 40 in v0.16 because NXDesktop now has
  36 ivars (damage tracking + v0.20 backing counters; 34 before v0.20) and
  STORE_IVAR returns -22 on overflow. Rejected:
  contracts/old/result opcodes (host bytecode strips method contracts but
  `require` includes become PUSH_TRUE/POP), floats, decimals, hashes,
  blocks/`SEND_BLOCK`, actors, other builtins. Target builtins include the
  8 Mach functions, `read_file` over `nbc_embedded_files` (generated by
  `tools/files2blob.py`: `assets/nxv/manifest.txt` + `.nxv`), `args()`
  (from `rv32_nbc_set_args`) and the 7 headless GFX builtins (`gfx_open`
  accepts sessions up to 640×480 pixels, `gfx_present` validates like
  `fn_gfx_present`, accepts full-frame/tight-pitch RGBA8888 presents only,
  clears the static `nbc_gfx_out` `Rv32Surface` via `rv32_fill_rect`, uploads
  via `rv32_blit_rgba`, then hashes the output's RGB bytes into
  `rv32_gfx_frame_hashes[]`/`rv32_gfx_frame_count`; RGB565 sessions use an
  RGB565 output surface: `rv32_fill_rgb565` background, `rv32_copy_rgb565`
  full-frame upload, then hash the output expanded to RGB; `gfx_poll` always
  nil, `gfx_now_ns`/`gfx_sleep_ns` virtual clock, `gfx_close`, `gfx_error`);
  `exit(code)` returns `-27`. Full-frame presents only (no resize path on
  target); RGBA8888 requires tight `width*4` source pitch (no stride field in
  `Rv32Bitmap`), RGB565 accepts any `pitch >= width*2`. `nbc_heap` and
  `nbc_gfx_out` are 4-byte aligned because the assembly blit uses word
  loads/stores on opaque RGBA pixels. BSS is ~2.75 MiB (1 MiB VM heap +
  1.17 MiB GFX output buffer + `NbcObj` table sized for 40 ivars/object +
  stack/buffers), text ~751 KiB (the `rv32_surface565` blob embeds the
  `nexs31`/`gfx` classes for `NXCanvas#text`/`GFXFont#draw`; the
  transport/desktop blobs grew with the v0.13–v0.18 multi-client, disconnect,
  resize/scroll, damage and blended rect support). The transport probe creates a 320x240 GFXSurface (307,200 bytes) for
  its damage paints; it fits in the 1 MiB bump heap. Add embedded files in
  `tests/run_rv32.sh` if the VM needs more.
- **Native surface builtins (v0.9–v0.19)**: `surface_fill_rgba` (opaque raw
  write), `surface_rect_rgba` (same 12 args; clipped NXBitmap#put source-over
  composite, target `rv32_fill_rect_blend`), and
  `surface_fill_rgb565` (12 args: bytes, stride, w, h, x, y, w, h, r, g, b,
  a; RGB565 ignores a and packs r5/g6/b5 little-endian), `surface_blit_rgba`/
  `surface_blit_rgb565` (14 args: dst bytes, stride, w, h, clip_x, clip_y,
  clip_w, clip_h, src bytes, src_w, src_h, x, y, scale) and
  `surface_raster_poly(bytes, w, h, xs, ys, r, g, b, a)`. Host:
  `src/surface.c` (no allocation; golden CRCs prove bit-exactness with the
  old NINA loops for RGBA8888; `surface_test.c` covers RGB565 fill/blit).
  Target VM: `target/rv32/rv32_nbc.c` validates arguments like
  `src/surface.c` and calls `rv32_fill_rect`/`rv32_fill_rect_blend`/
  `rv32_fill_rgb565`/`rv32_blit_rgba`/`rv32_blit_rgb565`/`rv32_raster_poly`
  plus `rv32_fill_rect`/`rv32_fill_rgb565` 1x1 per `GFXFont#draw` cell pixel
  (macros alias to
  `rv32_ref_*` on the host reference build, so transcript parity checks asm
  vs C reference). Libs call them from `GFXSurface#fill_rect` (RGBA8888 and
  RGB565), `NXCanvas#draw_bitmap` (RGBA and RGB565) and `NXAsset#raster_poly`
  (count 3..64; fallback NINA loop below that range). All
  `NXAsset#raster_rect` (opaque via `surface_fill_rgba`, partial alpha via
  `surface_rect_rgba` since v0.18), both `NXCanvas#text` pixel formats
  (v0.11/v0.12) and `GFXFont#draw` (`surface_text_cells_rgba` /
  `surface_text_cells_rgb565`, 14 args, single-line fast path and per-char
  wrapped loop, since v0.19) are native. Only the defensive `NXCanvas#text`
  fallback (font data != 665 bytes) and the `GFXFont#draw` fallback glyph
  loop remain as NINA text loops. Blit/fill stride validation
  uses 4 bytes/pixel for RGBA and 2 bytes/pixel for RGB565 (a v0.9
  unit-test catch). `surface_text_rgba(bytes, stride, w, h, clip_x, clip_y,
  clip_w, clip_h, x, y, text, font_data, scale, r, g, b, a)` (17 args, raised
  `NBC_ARG_MAX` to 18 in `target/rv32/rv32_nbc.c`) draws the 5x7 glyph
  bitmaps from the 665-byte `GFXFont#data` string (`'0'..'O'` = masks 0..31,
  advance `6*scale`, raw colour bytes no alpha blend); host
  `sp_surface_text_rgba` writes bytes directly, target VM calls
  `rv32_fill_rect` per clipped scaled glyph block (host reference aliases to
  `rv32_ref_fill_rect`). `NXCanvas#text` uses it only for RGBA8888 surfaces
  with `@font.data.length == 665`; since v0.12 RGB565 surfaces call
  `surface_text_rgb565` (same 17 args, alpha ignored, `rv32_fill_rgb565` per
  scaled glyph block on target; host `sp_surface_text_rgb565`); see above
  for `NXAsset#raster_rect` (`a >= 255` → `surface_fill_rgba`, `0 < a < 255`
  → `surface_rect_rgba`); `GFXFont#draw` calls `surface_text_cells_rgba` /
  `surface_text_cells_rgb565` (clipped raw cell pixels, 665-byte font data
  required, host `sp_surface_text_cells_*`). All builtins
  must be listed in `src/resolve.c` `is_builtin_name` and the table in
  `src/builtins.c`; they are NINA-level builtins and do **not** change the
  seven `NINA_GFX_*` host backend calls. The polygon kernel assumes
  |coords| ≤ 256; host `surface.c` uses int64 intermediates (parity holds
  for the documented target range).
- **Host `String#to_i` bug (fixed v0.7)**: `SpString.bytes` is not
  NUL-terminated; the old `strtol(s->bytes, ...)` read past the string and
  made `to_i` depend on arena garbage (visible only when running the desktop
  `.nbc` on cocoa, where `NXAssetCache` parsed `canvas 32 32` as
  `32343334`). `fn_str_to_i` now parses with `s->len` only (leading
  whitespace, optional sign, digits, LONG_MAX/LONG_MIN saturation). Do not
  call `strtol`/`atoi`/`sscanf` directly on `SpString.bytes`; copy or
  length-bound instead.
- **Desktop bytecode is interactive without args**: `NINA-78 run` does not
  forward program arguments, so `tests/run_rv32.sh` only compiles
  `examples/nexs31_desktop.nina` to `.nbc` (never runs it through
  `NINA-78 run`) and relies on the target VM's `args()` + the host
  `--bounded 14` reference. Changing desktop visuals (text, colours, layout)
  changes both `tests/run_nexs31.sh` golden PPM `cksum`s and the 8 frame
  hashes in `tests/run_rv32.sh`; update both together.
- **RV32 assembly kernels** (`target/rv32/rv32_kernels.S`): RGBA fill, RGB565
  fill (`sh` halfword stores), RGB565 source->RGB565 surface copy
  (`rv32_copy_rgb565`, `lhu`/`sh`, used by format-1 present), RGBA blit
  (scaled/clipped/source-over, preserves dst alpha), RGB565 blit, RGBA→RGB565
  pack, polygon scanline rasteriser (even-odd, 1/1024 fixed point, Ruby floor
  division, source-over composite). Struct offsets in `target/rv32/rv32.h`
  must match assembly comments. Polygon kernel assumes |coords| ≤ 256 for
  32-bit products. QEMU `virt` map: RAM `0x80000000`, UART0 `0x10000000`,
  `sifive_test` `0x100000`; stack 256 KiB.
- **Host reference parity**: `target/rv32/rv32_main.c` compiles for host with
  `-DRV32_HOST_TEST` (kernels aliased to C reference in `rv32_ref.c`); any new
  test/kernel must keep host and target transcripts identical, otherwise the
  RV32 gate fails. Host target-built `rv32_host_ref` also links `src/mach.c`,
  the embedded blobs and the VM.
- **No hardware claims**: QEMU `virt` bare-metal is not an ESP32-S31 image;
  no ESP32-S31 hardware/`esp-emu`, no LCD/PPA/2D-DMA HAL, no FP kernels
  (the `rv32imafc`/`ilp32f` build validates ABI/transcript only), no
  cross-process Mach on RV32 (the host POSIX shared-memory backend is
  host-only in `src/mach.c`). State this honestly in docs/commits.

## Next steps (roadmap)

1. **Remaining NINA pixel path**: only the defensive `NXCanvas#text` fallback
   (font data != 665 bytes) and the `GFXFont#draw` fallback glyph loop
   (wrapping/scrolling lines, non-665-byte font) still run as NINA loops
   (desktop is 295,341 VM steps; RGBA8888/RGB565 text, `GFXFont#draw` cells
   and all `NXAsset#raster_rect` rects are native since
   v0.11/v0.12/v0.18/v0.19).
2. **ESP32-S31 HAL backend** behind `Rv32Surface`/kernel ABI (fbdev, PPA,
   2D-DMA, LCD panel) when a Linux image or `esp-emu` is available; add
   `esp-emu` scripted CI.
3. **Full NINA runtime profile** on RV32 (contracts/blocks, hashes/floats,
   GC/reusable heap) and on-hardware benchmark numbers (do not quote QEMU
   cycle counts as S31 performance). Native window/input paths of GFX are
   still absent on target (`gfx_poll` nil, virtual clock only).
4. **Transport hardening**: host POSIX shared-memory cross-process backend
   done (v0.17, `NINA78_MACH_SHM`, same 8 builtins); remaining AF_UNIX
   SOCK_SEQPACKET + SCM_RIGHTS or target `libmach`, cross-process Mach on
   RV32, crash cleanup without disconnect, client-side redraw loop (server
   per-window backing stores are done since v0.20); keep the 8-builtin
   transport ABI and legacy wire-message compatibility.
