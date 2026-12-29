# NeXS31 v0 — typed display lists + window server + Mach transport in NINA-78

Status: v0.20 — host gates pass on the macOS host (SDL3 backend, dummy and
cocoa drivers; headless transport probe) and an RV32 bare-metal target profile
passes under QEMU `riscv32` (see `docs/rv32_target.md`), including the
transport probe, the bounded desktop render with host-identical frame hashes,
RGBA8888 and RGB565 present paths routed through the assembly fill/blit/copy
kernels and native NINA-visible surface operations (fill/blit/polygon/text for
both RGBA8888 and RGB565, plus opaque asset rectangles) backed by the assembly
kernels on target and by `src/surface.c` on host (v0.18 adds
`surface_rect_rgba` so all `NXAsset#raster_rect` rectangles are native; v0.19
adds `surface_text_cells_rgba`/`surface_text_cells_rgb565` so `GFXFont#draw`
uses a native cell renderer; v0.20 adds per-window RGBA backing stores
composited by blit and fixes inactive title-bar rendering). The window server
now tracks
multiple concurrent clients, routes each request reply/event to its sender,
unregisters disconnected clients, supports window resize/scroll and sends
opt-in damage notifications with acknowledgement (v0.13–v0.16); on POSIX
hosts the 8 Mach builtins can also run across two processes through a shared
memory file (`NINA78_MACH_SHM`, v0.17).
This is the NeXS31 increment inside NINA-78: the DPS replacement from
`../discovery.md` §11 and `../coding_plan.md` (M2/M3) in the language itself.
Desktop icons and the About logo come from **SVG → .nxv → rasterised picture
cache** assets (v0.2), the window server is driven by a **libdraw-style
client over a Mach-shaped port/message adapter** (v0.3, see "Transport
split" below), and the hot display paths, Mach adapter and a NINA bytecode
subset now run on RV32 (v0.4–v0.20). Handoff notes for future agents are in
`docs/nexs31_agent_notes.md`; the combined discovery + coding-plan archive
is `plans/NEXS31_DISCOVERY_AND_CODING_PLAN.md`.

## Run it

```sh
# build the SDL3 host backend first (see sdl_contracts.md)
make NINA78_GFX_SDL=1 BUILD=build-sdl SP_BUILD=build-sdl -j2 \
  build-sdl/NINA-78 build-sdl/native_gfx_sdl build-sdl/mach_test

# interactive SDL window
./build-sdl/NINA-78 examples/nexs31_desktop.nina

# deterministic scripted run (and gates)
./build-sdl/NINA-78 examples/nexs31_desktop.nina --bounded 14
sh tests/run_nexs31.sh

# headless transport probe + host Mach adapter unit test
./build-sdl/NINA-78 examples/nexs31_transport.nina
sh tests/run_nexs31_transport.sh

# RV32 target profile gate (zig + qemu-system-riscv32; bare-metal QEMU virt)
sh tests/run_rv32.sh
```

Interactive controls: click a desktop icon once to select it and again to
open/raise its window (`Workspace`, `About`, `Pong`); drag a window by its
title bar; click the close box; type text to see it echoed at the bottom-left;
press `q` to quit. `--bounded 14` injects the same gestures as scripted
pointer/text/key events and prints 11 summary lines.

## What is in the box

NINA-78 libraries (`lib/nexs31.nina`, `lib/nexs31_assets.nina`,
`lib/nexs31_wire.nina`, `lib/nexs31_apps.nina`, `lib/nexs31_client.nina`; no
change to `lib/gfx.nina`), plus a host adapter in C (`src/mach.c`/`src/mach.h`,
8 builtins):

| Class / module | Role |
|---|---|
| `NXCanvas` | Clipped immediate drawing on a `GFXSurface`: `fill`, `frame`, `bevel`, `text`, `icon` (procedural 32×32 vector-style icons), `draw_bitmap` and a clip stack (`push_clip`/`pop_clip`). Text writes straight into the surface `Bytes`. |
| `NXDList` | **Typed display list** — a window body is a sequence of commands: `[1, x,y,w,h, r,g,b,a]` fill, `[2, x,y,w,h, raised]` bevel, `[3, x,y, string, scale, r,g,b,a]` text, `[4, kind, x,y, selected]` procedural icon fallback, `[5, asset_id, x,y, scale]` cached picture. No PostScript, no client code execution. |
| `NXWindow` | Geometry, title, visibility, body `NXDList`, resize (`set_size`, min 60×56) and vertical body scroll offset (`scroll_y`/`scroll_by`, clamped at 0); hit tests for window/title bar/close box. |
| `NXDesktop` | **Window server / desktop model**: owned windows in z-order, focus, drag state, desktop icons, typed-text echo, dirty flag and **damage rectangle**, event handlers (`handle_pointer`, `handle_key`, `handle_text`), `paint(surface)`, and the server side of the transport (`attach_port`, `drain_messages`, typed window/input message handlers, client registry `client_count`/`client_port_at`/`client_name_at`, `window_owner`, `remove_client`, window getters incl. `window_w`/`window_h`/`window_scroll_y`, damage tracking `damage_subscriber_count`/`damage_sent_count`/`pending_damage_count`, `received_count`, `sent_count`, `protocol_errors`). |
| `NXMsg`, `NXWireWriter`, `NXWireReader` | Typed wire codec (`lib/nexs31_wire.nina`): 8-byte header (magic `NX`, u16 message id, u32 seq), little-endian i32 fields, length-prefixed strings; 1024-octet message budget. Since v0.13 `NXClient` appends its reply port as an optional trailing int so a multi-client server can route replies/events per sender. |
| `NXClient` | **libdraw-style client** (`lib/nexs31_client.nina`): bootstrap lookup, reply port, `create_window` with serialised display list, `move_window`/`set_visible`/`raise_window`/`close_window`/`focus_window`/`resize_window`/`scroll_window`, `post_pointer`/`post_key`/`post_text`, `subscribe_damage`/`ack_damage`, `drain_replies`, `disconnect` (also sent automatically by `close`), `close`; received damage events in `damages`/`damage_count`/`events`. |
| `NXApps` | Sample client content (`lib/nexs31_apps.nina`): `workspace`, `about`, `pong` body builders producing `NXDList`s that the client sends over the wire. |
| `src/mach.c` | Host Mach-shaped port/message adapter: 16 ports, 16 bootstrap services, 64-message static pool, 32-message per-port FIFO, 1024-octet inline payloads. No malloc, no threads (see `docs/grammar.md` §14). |

`examples/nexs31_desktop.nina` requires `lib/gfx.nina`,
`lib/nexs31_assets.nina`, `lib/nexs31_wire.nina`, `lib/nexs31.nina`,
`lib/nexs31_apps.nina` and `lib/nexs31_client.nina` in that order (library
files contain classes only; the main script requires them flatly). It allocates
and registers the server port (`"nexs31.desktop"`), connects an `NXClient`,
has the client create the three demo windows with their display lists, then
opens a 320×240 `GFX` session through `open_native` (SDL3 window on the host,
headless only if `open` is used). SDL pointer/text/key events are posted by the
client as typed Mach messages; each tick the server drains its port and the
client drains its reply port (replies and typed events); repaint happens only
when dirty and presents through `GFX#fit`/`present`.

## Transport split (v0.3)

```
        libdraw-style client                       window server
  ┌───────────────────────────┐             ┌───────────────────────────┐
  │ NXClient + NXApps/NXDList │             │ NXDesktop (NXCanvas,      │
  │  create_window / move /   │             │  windows, icons, focus,   │
  │  focus / post_pointer/... │             │  damage, paint)           │
  └─────────────┬─────────────┘             └─────────────┬─────────────┘
                │ mach_msg_send(@port, Bytes)             │
                └───────────────► mach_port ◄─────────────┘
                  typed wire      (src/mach.c)   mach_msg_receive(@port)
                  messages                      decode → NXDList/handlers
                ◄─────────────── reply port ◄──────────────┘
                  hello_ack, window_created, ack, error,
                  event_text, event_quit
```

- **Mach-shaped adapter builtins** (`src/mach.h`, 8 functions):
  `mach_port_allocate()` → receive-right port name or `-1`;
  `mach_port_destroy(port)` (fails while send rights are held; drops queued
  messages and service names); `mach_port_bootstrap_register(name, port)`;
  `mach_port_bootstrap_lookup(name)` → send-right name or `-1`;
  `mach_port_deallocate(port)`; `mach_msg_send(port, bytes)` → bool (payload
  ≤ 1024 octets; oversize raises `SP_ERR_LIMIT`); `mach_msg_receive(port)` →
  `Bytes` or `nil` (FIFO); `mach_msg_pending(port)` → count. Operations on
  unknown/dead ports return `false`/`nil`/`-1`; wrong argument types raise
  normal NINA type errors. Default backend is an in-process static table with
  a single linear port-name space, not a kernel ABI. On POSIX hosts (macOS /
  Linux) setting `NINA78_MACH_SHM` to a file path makes the same 8 builtins
  attach a `MAP_SHARED` mapping of the table (`SpMachShared`: atomic spinlock
  + magic + space) guarded by `flock` during first attach; independent NINA
  processes using the same path share port names, bootstrap services and
  message queues. The mapping file is initialized on first attach and is not
  unlinked by the adapter (tests/demos unlink a fresh path before use). The
  RV32 target and host-reference builds compile `src/mach.c` with
  `-DSP_MACH_FREESTANDING`, so they keep the static in-process backend. There
  is still no AF_UNIX `SOCK_SEQPACKET`/`SCM_RIGHTS` transport and no
  cross-process transport on RV32.
- **Wire protocol** (`lib/nexs31_wire.nina`, documented in its header):
  header `NX` magic + u16 msg id + u32 seq, fields = i32 LE / u32-len string.
  Client→server: `hello`, `create_window` (id, title, geometry, visible,
  focused, op count + typed display-list ops 1–5), `move_window`,
  `set_visible`, `raise_window`, `close_window`, `focus_window`, `disconnect`
  (id 17, empty body + sender trailer; no reply), `resize_window` (id 18, id +
  w + h), `scroll_window` (id 19, id + dy), `subscribe_damage` (id 23, empty
  body + sender trailer), `damage_ack` (id 41, int damage_id + sender trailer),
  `pointer`, `key`, `text`.
  Server→client: `hello_ack` (version, width, height),
  `window_created`, `ack` (window id, status 1/0), `error` (code 400/404/409/
  422), `event_text`, `event_quit`, `event_damage` (id 40, int x,y,w,h;
  header seq = damage id). Since v0.13 every `NXClient` request
  carries an optional trailing reply-port int (ignored by hello, which
  already carries one); raw `NXWireWriter` messages such as the wire fixture
  remain valid and fall back to the most recent hello port. The 82-byte
  fixture is unchanged.
- **Server behaviour:** `NXDesktop#initialize` starts with no windows and
  `focused_id = -1`; windows exist only once a client creates them. Content
  lives client-side in `NXApps`/`NXDList`; the server decodes the wire ops and
  executes them through the same `NXCanvas` path. Duplicate window ids,
  unknown message ids, malformed headers and malformed bodies bump
  `protocol_errors` (and produce `error` replies when a request seq is
  known).
- **Multiple clients (v0.13):** `hello` registers `[reply_port, name]` in
  `NXDesktop#clients` (replacing an existing entry for the same port);
  `client_count`, `client_port_at(i)`, `client_name_at(i)` expose the
  registry and `window_owner(id)` reports the creating client's reply port.
  Each valid request ends with the sender trailer, so replies/acks/errors
  and `event_text`/`event_quit` go to the requesting client even when
  another client owns the window; window ownership is tracked separately.
  Legacy raw messages without the trailer use the last hello port.
  Since v0.14 `disconnect` (id 17, fire-and-forget, sent explicitly or by
  `NXClient#close`) removes the client from `@clients`, hides its visible
  windows, sets their owner slots to `-1`, recomputes focus and resets the
  fallback port to the last remaining client (or `-1`). The server processes
  it on the next `drain_messages`; a client that crashes without sending
  `disconnect` still leaves its registry entry until the server is torn down.
- **Resize and scroll (v0.15):** `resize_window` sets the window size after
  checking both dimensions are ≥ 60×56 (otherwise `protocol_errors` bumps and
  `error` 422 goes to the sender), marks the old and new rectangles dirty and
  replies `ack(id, 1)`; unknown ids get `ack(id, 0)`. `scroll_window` adds
  `dy` to the body scroll offset (clamped at 0), marks the window dirty and
  acks; `paint_window` draws the body at `y + 18 - scroll_y` inside the body
  clip, so content scrolls behind the title bar and bottom border without
  changing chrome layout.
- **Damage notification / ack (v0.16):** `subscribe_damage` marks the
  sender's client entry subscribed (no reply). At the end of `paint`, before
  clearing the dirty flags, the server takes the painted rect (full screen if
  `@dirty_full`, else the pending damage rectangle) and for each subscribed
  client increments a server damage counter, sends `event_damage` with header
  seq = damage id and body `x,y,w,h`, bumps `damage_sent_count` on success and
  records `[reply_port, damage_id]` in `@damage_pending`. Unsubscribed clients
  receive nothing. `damage_ack` removes the matching `[sender, damage_id]`
  pending entry (idempotent, no reply); `disconnect` drops all pending entries
  for that client. This is protocol-level acknowledgement: the server still
  paints every frame itself and the client does not redraw; damage rects are
  the existing single union bounding rectangle. Since v0.20 each visible
  window owns an RGBA8888 `NXBitmap` backing store in local coordinates
  (`NXWindow#backing`, `backing_dirty`, `backing_active`): `paint_window`
  renders chrome + body into the backing only when missing/resized/scrolled
  or when the active flag changes, then composites it with
  `NXCanvas#draw_bitmap` at the window position clipped by the desktop dirty
  rect. Moving a window or repainting the desktop reuses the cached backing;
  `backing_build_count`/`backing_blit_count` expose the counters.
  `examples/nexs31_backing.nina` (38-line host probe) checks build/blit
  counts, move reuse, scroll/resize invalidation and active/inactive title
  colours. v0.20 also fixes `if active` truthiness (in NINA `0` is truthy), so
  inactive windows now actually render their grey 176 title bar and dark
  text; this changed the golden frames/hashes (see below).
- **Teardown:** `NXClient#close` deallocates the send right and destroys the
  reply port; `mach_port_destroy(server_port)` then succeeds. The desktop demo
  prints the same 11 summary lines. Golden frames (`frame-0000.ppm`
  `437008832`, `frame-0007.ppm` `521754660` since v0.20, when inactive title
  bars started using their intended inactive colours; v0.2–v0.19 were
  `3165068560`/`27881232`) are checked by `tests/run_nexs31.sh`.
- **Headless probe:** `examples/nexs31_transport.nina` (109 deterministic
  lines, checked by `tests/run_nexs31_transport.sh`) exercises bootstrap
  hello/ack, a 5-op display-list window, move/hide/show/focus/raise/close,
  unknown window ack(0), duplicate-window error 409, typed text/quit events,
  short malformed payload, unknown message id 404, message pending counts,
  destroy-with-send-right refusal, teardown, missing-service client, a second
  concurrent client (registration, window ownership, cross-client move ack,
  per-client typed echo, two-send-right teardown), disconnect cleanup
  (explicit `client2.disconnect` hides its visible window and restores the
  fallback port; `client.close` queues the automatic disconnect and the server
  drains it before teardown), resize/scroll requests (geometry update, scroll
  accumulation/clamp, error 422 on too-small resize), damage subscription/
  paint/ack (320x240 GFXSurface: full-screen damage id 1 to client2 only, ack
  clears pending; scroll marks window rect 30,40,90,70 as damage id 2, left
  pending then dropped by `disconnect`), and tx/rx counters (server 32 rx /
  28 tx, client1 15 tx / 14 rx, client2 15 tx / 14 rx). The
  same script runs the headless window integration probe
  `examples/nexs31_window_ops.nina` (30 lines): it paints a 160×120
  `GFXSurface` and checks body pixel colours before/after scroll +8 (clipped
  red row, body background, green row), clamp at 0, and body growth at y=80
  after resize to 100×80. The C unit test `tests/unit/mach_test.c` covers the
  adapter directly (FIFO, queue/pool limits, oversize rejection,
  service/unregister, send-ref accounting). `tests/unit/mach_ipc_test.c`
  spawns a fresh child process (`fork` + `execv`) that attaches the same
  `NINA78_MACH_SHM` file, looks up the parent's service, sends `"ping"` and
  waits for `"pong"`; the script also runs `examples/nexs31_mach_ipc.nina`
  as two separate NINA-78 processes (server allocates ports 0/1 and exchanges
  the 4-byte messages; client looks up port 0 and receives on reply port 1).

## Vector asset pipeline (v0.2)

```
assets/svg/*.svg  ──(tools/svg2nxv.py, host Python 3)──►  assets/nxv/*.nxv + manifest.txt
        │                                                        │
        │  rect, circle, ellipse, polygon, path (M/L/H/V/C/S/Q/T/Z),
        │  groups, translate/scale/matrix/rotate, fill/opacity
        ▼                                                        ▼
  authoring format only                          NINA runtime (lib/nexs31_assets.nina)
                                                 parse .nxv → NXAsset.rasterize() → NXBitmap cache
                                                 NXDList opcode 5 → NXCanvas#draw_bitmap → surface Bytes
```

- **Assets:** `app`, `document`, `folder`, `logo`, `trash` in `assets/svg/`;
  compiled `.nxv` files and `manifest.txt` (`id name` per line) live in
  `assets/nxv/` and are committed. Regenerate with
  `python3 tools/svg2nxv.py --batch assets/svg assets/nxv` (the gate re-runs
  this into `tmp/` and diffs it against `assets/nxv/` when `python3` exists).
- **`.nxv` format:** plain text, integers only — `canvas W H`,
  `rect x y w h r g b a`, `poly N x1 y1 … xN yN r g b a`. No XML, no SVG, no
  gradients/strokes on device.
- **On-device rasteriser:** `NXAsset.rasterize` fills rects and polygons
  (even-odd, half-open scanlines, pixel-centre sampling, intersections in
  1/1024-pixel integer fixed point — deterministic, no floats) into an RGBA88
  `NXBitmap` (`Bytes`, width·height·4). Results are cached per asset in
  `NXAssetCache` and reused by every window and desktop icon.
- **Blitting:** `NXCanvas#draw_bitmap` copies 1:1 (integer scale supported)
  straight into the surface `Bytes`; opaque pixels are a fast path, partial
  alpha is source-over blended on RGBA8888 (RGB565 takes the opaque path).
- **Fallback:** if an asset name is missing from the manifest, desktop icons
  fall back to the procedural `NXCanvas#icon` shapes. Missing files/read errors
  are loud NINA I/O errors.
- **Startup cost:** rasterising the five icons (≈3 KB of `.nxv` text total)
  adds about 0.1 s to the NINA AST interpreter run on the host; the per-frame
  cost is the same cached-bitmap blit.
- **Golden frames:** `tests/run_nexs31.sh` checks the POSIX `cksum` of
  `frame-0000.ppm` (`437008832`) and `frame-0007.ppm` (`521754660`) in addition
  to the 11 summary lines, so a rasteriser or asset regression fails the gate.
  The v0.20 backing-store refactor keeps the pixels identical to a direct
  paint; the checksum change from v0.19 is the inactive-title-bar fix.

The scripted bounded scenario: select the Pong icon → activate it (window opens
and gets focus) → drag its title bar from `(240,136)` to `(196,96)` (window lands
at `140,88`) → type `ok` → click the close box → select and activate Workspace
→ press `q`. Expected summary:

```
13        ticks
8         presented frames (initial + 7 damage updates)
false     input_error
0         selected_icon (Workspace)
1         focused_id (Workspace)
140       Pong window x (after drag)
88        Pong window y (after drag)
false     Pong window visible (closed)
ok        typed text
true      quit_requested
true      screen.close
```

## Design notes

- **Server-side state, client-side data.** Every window body is data in an
  `NXDList` built by the client (`NXApps`); the client serialises it into a
  typed Mach message, the server decodes it and paints chrome plus the list
  through `NXCanvas`. This is the v0 shape of the "typed vector command stream
  over Mach ports" architecture; the Mach adapter is in-process on the host
  (a native builtin, no threads/processes yet) and already has the
  receive/send-right, bootstrap, seq and reply-port surface a cross-process
  or RV32 backend will implement.
- **Damage clipping.** Changing a selection marks the two icon rectangles;
  dragging marks the old and new window rectangles; focus/raise marks the
  affected windows. `paint` clips the whole scene to the union damage rectangle
  and resets it on full repaint, so a drag does not clear and redraw the whole
  screen. On the scripted run, user time dropped from ~1.0 s to ~0.25 s for 8
  frames (NINA AST interpreter, Apple silicon host).
- **Bounded sessions.** NINA-78's main arena is monotone (`docs/limitations.md`
  LIM-019/LIM-020): the example is deterministic in `--bounded` mode and
  interactive runs are paced at 30 Hz with repaint only on input. A long-lived
  interactive server will need arena recycling / GC or a target VM profile.
- **Host test aid.** `NINA_SDL_DUMP_PREFIX=tmp/frame` makes the SDL presenter
  write each presented logical frame as `frame-NNNN.ppm` (see sdl_contracts.md).

## RV32 target profile (v0.20)

`target/rv32/` holds the RV32/S31 target profile, verified bare-metal under
QEMU `riscv32` (`virt`) with `zig cc` on both `rv32ima`/`ilp32` and
`rv32imafc`/`ilp32f`: hand-written RV32IMA assembly kernels for fill / RGBA
blit (blend + scale + clip) / RGB565 blit / RGBA→RGB565 present pack /
even-odd polygon scanline fill with source-over composite, blended RGBA
rectangle fill (`rv32_fill_rect_blend`) plus RGB565 fill and RGB565 frame
copy (27 parity cases bit-exact vs `rv32_ref.c`), the host
`src/mach.c` adapter compiled unchanged
for RV32, and a NINA `.nbc` target-profile VM with classes/methods/ivars,
arrays, strings, `Bytes`, embedded `read_file` assets, Mach builtins and
headless GFX builtins (`gfx_open/present/poll/now_ns/sleep_ns/close/error`,
`args()`). It runs `examples/rv32_sum.nina` (276 steps, `63`),
`examples/rv32_objects.nina` (213 steps, 12 lines), the **full NeXS31
transport probe** `examples/nexs31_transport.nina` compiled to ~240 KB of
bytecode with all `lib/nexs31*.nina`/`lib/gfx.nina` classes and embedded
`.nxv` icons — 155047 VM steps, 109-line output identical to host
`NINA-78 run` — `examples/rv32_gfx.nina` (4x4 RGBA8888 compositing present
over a translucent background: 1213 steps, frame hash `22c8a912`, identical
to an independent Python composite and host `NINA-78 run`),
`examples/rv32_gfx565.nina` (2x2 RGB565 present: 121 steps, hash `1ef86d63`)
and `examples/rv32_surface565.nina` (RGB565 `GFXSurface#fill_rect` plus
`NXCanvas#text` -> `surface_text_rgb565` and `GFXFont#draw` ->
`surface_text_cells_rgb565`/`surface_text_cells_rgba`, 29 lines, 2000 steps)
and the
**bounded desktop render** (`examples/nexs31_desktop.nina --bounded 14`,
**295,341 VM steps**, down from 342,269 in v0.18/v0.19, 624,987 in v0.11,
6.27M in v0.9/v0.10 and 56.2M before v0.9): same 11-line summary as the host
and 8
presented frames whose FNV-1a hashes equal the host SDL golden frames
(`88a53cec 6c10f253 c8621c49 96a78c13 70d2b22c 2f3c91ec 99070e42 6023f32a`).
Both pixel formats present through an `Rv32Surface` over a static output
buffer: RGBA8888 clears with `rv32_fill_rect` and uploads with
`rv32_blit_rgba`; RGB565 clears with `rv32_fill_rgb565` and uploads with
`rv32_copy_rgb565` (host reference aliases them to `rv32_ref_*`, so
host↔target transcript parity proves the assembly present path matches the C
reference). New NINA-level builtins `surface_fill_rgba`,
`surface_rect_rgba`, `surface_fill_rgb565`, `surface_blit_rgba`,
`surface_blit_rgb565`, `surface_raster_poly`, `surface_text_rgba`,
`surface_text_rgb565`, `surface_text_cells_rgba` and
`surface_text_cells_rgb565` (`src/surface.c` bit-exact host fallback, RV32
assembly kernels on target) back `GFXSurface#fill_rect` (both formats),
`NXCanvas#draw_bitmap`, `NXAsset#raster_poly`, both `NXCanvas#text` pixel
formats, all `NXAsset#raster_rect` rectangles (opaque via `surface_fill_rgba`,
partial alpha via `surface_rect_rgba` / `rv32_fill_rect_blend`) and
`GFXFont#draw` (single-line fast path and per-character cell render via
`surface_text_cells_*`), so those per-pixel NINA loops left the VM; the seven
`NINA_GFX_*` operations are unchanged. `NXDesktop` tracks multiple
clients (client registry + per-window owner reply port) and routes
replies/events by the trailing sender port appended by `NXClient` (raw wire
fixtures without it fall back to the last hello port), cleans up clients on
the v0.14 `disconnect` message, implements v0.15 `resize_window`/
`scroll_window` (body paint offset by `-scroll_y` inside the body clip) and
v0.16 `subscribe_damage`/`event_damage`/`damage_ack` (paint-time dirty rect
notifications to subscribed clients with pending-ack tracking). The target GFX path stays
headless: no native input (the virtual clock advances by sleeps), full-frame
presents only, the defensive `NXCanvas#text` fallback (font data != 665
bytes) and the `GFXFont#draw` fallback glyph loop (non-ASCII, wrapping or
scrolling lines, non-665-byte font data) still run in NINA, and the polygon
kernel has the documented `|coords| ≤ 256` assumption. Full details, ABI,
subset, transcript and non-claims are in `docs/rv32_target.md`.
`tests/run_rv32.sh` / `make test-rv32` gates host↔RV32 transcript parity
(235 lines).

## Non-claims and next steps

v0.20 host + QEMU RV32 target profile. Not yet implemented: ThorVG or binary
HVIF icons (the `.nxv` pipeline is our own text vector format with host-side
SVG compilation; strokes, gradients and runtime SVG parsing are out of
scope), socket/SCM_RIGHTS or kernel Mach transport and cross-process Mach on
RV32 (the host POSIX backend is a `MAP_SHARED` file behind the same 8 builtins,
while target/host-reference builds compile `src/mach.c` with
`-DSP_MACH_FREESTANDING` and keep the static in-process table; no threads, one
linear port-name space, payloads copied inside the shared/arena space), crash
cleanup without a `disconnect` message (windows of a vanished client are only
hidden when the server drains a disconnect), client-side redraw loop (damage
ack is protocol-level and the server still paints itself; per-window backing
stores exist server-side since v0.20 and the target VM object table allows 40
ivars per object because NXDesktop uses 34),
a full NINA runtime on RV32 (the target VM
runs the class-based NeXS31 transport probe and bounded desktop render with
Bytes/embedded assets/Mach, but still rejects contracts/blocks, actors,
hashes, floats/decimals and the rest of the builtins; native window/input
paths of GFX are not implemented on target, `gfx_present` is full-frame only
and routes RGBA8888 frames through `rv32_fill_rect` + `rv32_blit_rgba` and
RGB565 frames through `rv32_fill_rgb565` + `rv32_copy_rgb565`, RGBA8888/RGB565
fill, blit, polygon raster and text plus all `NXAsset#raster_rect` (opaque +
blended) use native surface builtins on both host and target while the
defensive text fallback and `GFXFont#draw` cell renderer still run in NINA
loops), any ESP32-S31 hardware/`esp-emu` image, LCD/PPA/2D-DMA HAL, or
floating-point kernels (the `rv32imafc`/`ilp32f` build is validated for ABI
and transcript parity but uses no FP instructions).

Planned continuation, in order:

1. ~~Asset pipeline (SVG → raster/picture cache)~~ — done (v0.2, above);
   remaining: multi-size picture cache keys, optional ThorVG adapter, HVIF
   binary import.
2. ~~Transport split over a Mach-shaped port/message adapter~~ — done
   (v0.3, above); multiple clients done (v0.13: sender trailer, client
   registry, per-window owner, routed replies/events); disconnect cleanup done
   (v0.14: id 17 unregisters, hides owned windows, restores focus/fallback;
   `close` sends it automatically); window resize/scroll done (v0.15);
   opt-in damage notification/ack done (v0.16: ids 23/40/41, pending tracking,
   disconnect cleanup, protocol-level only); POSIX shared-memory cross-process
   host backend done (v0.17: `NINA78_MACH_SHM`, same 8 builtins, two-process
   NINA demo + `mach_ipc_test`); remaining: AF_UNIX SOCK_SEQPACKET +
   SCM_RIGHTS or the ESP32-S31 Linux `libmach` behind the same 8 builtins,
   client-side redraw loop (server per-window backing stores done in v0.20).
3. **Target** — RV32 bare-metal profile done (v0.20: asm fill/blit/copy/pack/
   polygon kernels, Mach adapter on RV32, `.nbc` VM with objects/arrays/
   strings/Bytes/embedded assets/Mach/headless GFX/native surface ops
   running the real NeXS31 transport probe, RGBA8888 and RGB565 present
   samples and the bounded desktop render in 295,341 VM steps with
   host-identical frame hashes under QEMU virt, soft- and hard-float ABIs;
   both present paths go through `Rv32Surface` and assembly kernels, and
   fill/blit/polygon/text/rects/GFXFont cells go through the `surface_*`
   builtins on host and target); remaining: ESP32-S31 HAL (fbdev / PPA / 2D-DMA / LCD
   panel) and `esp-emu` CI, full runtime contracts/blocks, reusable heap/GC,
   on-hardware benchmarks, cross-process Mach transport keeping the wire
   protocol unchanged.
