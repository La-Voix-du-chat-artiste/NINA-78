# NeXS31 — notes for future agents (v0.6 handoff)

Status snapshot: `NeXS31` branch on top of NINA-78 master. Host implementation
is complete through v0.3 (SDL3 window server + vector asset cache + Mach-shaped
client/server transport); RV32 bare-metal target profile is complete through
v0.6 (assembly kernels, Mach adapter, NINA `.nbc` VM running the real NeXS31
transport probe under QEMU). Read `docs/nexs31.md` (host), `docs/rv32_target.md`
(RV32) and `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` (combined discovery +
coding plan archive) for the *what/why*.

## Where everything lives

| Area | Files |
|---|---|
| Host window server / display lists | `lib/nexs31.nina` (`NXCanvas`, `NXDList`, `NXWindow`, `NXDesktop`) |
| Vector assets (host, SVG → `.nxv`) | `assets/svg/*.svg`, `tools/svg2nxv.py`, `assets/nxv/*.nxv` + `manifest.txt`, `lib/nexs31_assets.nina` (`NXBitmap`, `NXAsset`, `NXAssetCache`) |
| Transport (host) | `src/mach.h`, `src/mach.c`, `lib/nexs31_wire.nina` (`NXMsg`, `NXWireWriter`, `NXWireReader`), `lib/nexs31_client.nina` (`NXClient`), `lib/nexs31_apps.nina` (`NXApps`), `lib/nexs31.nina` (server handlers) |
| Demo / examples | `examples/nexs31_desktop.nina` (interactive + `--bounded 14`), `examples/nexs31_transport.nina` (headless 43-line probe), `examples/nexs31_wire_fixture.nina` (82-byte `create_window` payload) |
| SDL3 host backend | `src/gfx_sdl.c`, `tests/native_gfx_sdl.c`, `docs/sdl_contracts.md` |
| RV32 target | `target/rv32/` (`start.S`, `link.ld`, `uart.c`, `string.c`, `compat/string.h`, `rv32_kernels.S`, `rv32_ref.c`, `rv32_int64.c`, `rv32_nbc.c`, `rv32_main.c`, `host_io.c`, `rv32.h`) |
| RV32 examples/blobs | `examples/rv32_sum.nina`, `examples/rv32_objects.nina`, `tools/bin2blob.py`, `tools/files2blob.py` |
| Gates | `tests/run_graphics_sdl.sh`, `tests/run_nexs31.sh`, `tests/run_nexs31_transport.sh`, `tests/run_rv32.sh`, `tests/unit/mach_test.c` |
| Marketing image | `assets/NeXS31.png` (referenced at the top of `README.md`) |
| Plan archive | `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md` |

## Build and verification commands

Run from `NINA-78/`:

```sh
# Default headless build (must stay dependency-free)
make -j2 build/NINA-78 build/mach_test
./build/mach_test
sh tests/run_graphics.sh && sh tests/run_pong.sh && make check-alloc

# SDL3 host build (optional host dependency: Homebrew SDL3)
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl build-sdl/mach_test

sh tests/run_graphics_sdl.sh                    # dummy driver
NINA_SDL_DRIVER=cocoa sh tests/run_graphics_sdl.sh   # real macOS window
sh tests/run_nexs31.sh                          # golden frames + asset regen
NINA_SDL_DRIVER=cocoa sh tests/run_nexs31.sh
sh tests/run_nexs31_transport.sh                # 43-line transport probe + mach_test

# RV32 target profile (requires zig, qemu-system-riscv32, python3, cc)
sh tests/run_rv32.sh                            # or: make test-rv32
SP_BUILD=build sh tests/run_rv32.sh             # with default headless NINA-78
```

Expected highlights:

- `run_nexs31.sh`: 11 summary lines (`13, 8, false, 0, 1, 140, 88, false,
  ok, true, true`), 8 PPM dumps, golden `cksum`s `frame-0000.ppm` =
  `3165068560`, `frame-0007.ppm` = `27881232` (230415 bytes each), and
  `assets/nxv` reproducible from `assets/svg` via `svg2nxv.py --batch`.
- `run_nexs31_transport.sh`: 43 probe lines; server 15 rx / 13 tx, client
  13 tx / 13 rx; also runs `mach_test` when present.
- `run_rv32.sh`: `RV32 target checks: OK (rv32ima/ilp32 + rv32imafc/ilp32f
  ELFs, 86 transcript lines, parity with host)`; builds and runs both ABIs
  under QEMU `virt`; compares target transcript bit-for-bit with host
  reference build; checks `.nbc` outputs of `rv32_sum` (`63`, 276 steps),
  `rv32_objects` (12 lines, 213 steps) and `nexs31_transport` (43 lines,
  53773 steps) against host `NINA-78 run`.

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
  message/opcode IDs in `lib/nexs31_wire.nina`. Host `src/mach.c` is
  in-process (16 ports, 16 services, 64 msgs, 32/port); target reuses the same
  file with `target/rv32/compat/string.h`.
- **RV32 VM** (`target/rv32/rv32_nbc.c`): executes the host `NBC1` `.nbc`
  format; static VM state + 1 MiB heap reset per run (no GC); limits: 1024
  names / 64 classes / 512 methods / 40 locals per frame / call depth 32 /
  256 objects / 2048 array cap / 20M steps. Rejected: contracts/old/result
  opcodes (host bytecode strips method contracts but `require` includes become
  PUSH_TRUE/POP), floats, decimals, hashes, blocks/`SEND_BLOCK`, actors, GFX
  builtins. `read_file` is served from `nbc_embedded_files` generated by
  `tools/files2blob.py` (only `assets/nxv/manifest.txt` + `.nxv` currently);
  add files in `tests/run_rv32.sh` if the VM needs more.
- **RV32 assembly kernels** (`target/rv32/rv32_kernels.S`): fill, RGBA blit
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
  cross-process Mach transport. State this honestly in docs/commits.

## Next steps (roadmap)

1. **RV32 GFX builtins + bounded desktop render**: wire `gfx_open`,
   `gfx_present`, `gfx_poll`, `gfx_now_ns`, `gfx_sleep_ns`, `gfx_close`,
   `gfx_error` in the target VM to an in-memory `Rv32Surface` framebuffer
   backed by the assembly kernels, then run a bounded `nexs31_desktop` render
   on RV32 with a golden frame checksum matching host `run_nexs31.sh`.
2. **ESP32-S31 HAL backend** behind `Rv32Surface`/kernel ABI (fbdev, PPA,
   2D-DMA, LCD panel) when a Linux image or `esp-emu` is available; add
   `esp-emu` scripted CI.
3. **Full NINA runtime profile** on RV32 (contracts/blocks, hashes/floats,
   GC/reusable heap) and on-hardware benchmark numbers (do not quote QEMU
   cycle counts as S31 performance).
4. **Transport hardening**: cross-process Mach adapter behind the same 8
   builtins (e.g. AF_UNIX SOCK_SEQPACKET + SCM_RIGHTS or target `libmach`),
   multiple clients, damage acknowledgement; keep the wire protocol unchanged.
