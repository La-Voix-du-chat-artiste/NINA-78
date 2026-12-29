# NeXS31 — Discovery & Coding Plan (combined archive)

> Combined single-file copy of `discovery.md` (v1.1, 2026-12-29) and
> `coding_plan.md` (v1, 2026-12-29), archived in `NINA-78/plans/` for agents
> and reviewers working inside the NINA-78 repository. Paths written relative
> to the original `NeXT/` workspace (e.g. `../discovery.md`, `nexs31/`,
> `out/host/nexsim`) are kept as historical context: the current
> implementation lives in NINA-78 (`lib/nexs31*.nina`, `examples/nexs31_*.nina`,
> `src/mach.*`, `target/rv32/`), with status, gates and non-claims in
> `docs/nexs31.md`, `docs/rv32_target.md`, `docs/nexs31_agent_notes.md` and
> `DEVLOG.md`.

---

## Part I — Discovery (v1.1)

# Discovery — NeXS31: porting NeXTSTEP Mach + Display PostScript to ESP32-S31

**Status:** v1.1 · 2026-12-29 · **Owner:** ChatArtiste
**Input:** Espressif ESP32-S31 product page (read 2026-12-29), ESP32-S31 preliminary datasheet, Espressif "Linux on a Microcontroller" preview (2026-12-10), NeXTSTEP 3.3 Display PostScript documentation, OpenStep specification, ThorVG project + ESP32-S31 ThorVG/SIMD demo, Haiku `libicon`/HVIF documentation.
**Purpose:** framing document. It establishes what the ESP32-S31 can do, what "NeXTSTEP Mach + Display PostScript" actually require, where the gaps are, which porting routes exist, and what should be decided before code is written. It is not a specification.
**Codename:** *NeXS31* (provisional — "NeXT on S31").

> **v1.1 revision note (2026-12-29).** Following the question *"could DPS be replaced by existing SVG, or even rebuilt from Haiku's (BeOS) vector icon stack?"*: **§11 evaluates replacing Display PostScript with a typed vector command-stream Window Server rendered by ThorVG, SVG as authoring/asset format, and Haiku's HVIF vector-icon format for icons.** It supersedes the DPS-specific design in §3.2, §7 and the P1 part of §8; the Mach analysis and the three-track structure are unchanged. Read §11 alongside §5–§8.

---

## 0. TL;DR — the verdict

**The ESP32-S31 is the first Espressif chip on which this question is technically meaningful, and the first on which it has a credible answer.** It brings the three things older ESP32s lacked: a real **Sv32 MMU** (per-process virtual memory, U/S privilege levels), a **single-precision FPU** on both cores, and enough **PSRAM (16–32 MB)** to hold a framebuffer, a PostScript VM and a small userland. It also already boots a **Linux 6.18 RV32 preview** to a shell in ~3 s. A NeXTstation was a 25–33 MHz 68040 with 8–16 MB of RAM and a 1120×832 2-bit display: the S31's envelope is in the same class or better.

**What cannot be done:** lift NeXTSTEP's kernel and Window Server and recompile them. NeXTSTEP 3.3 / OPENSTEP's Mach 2.5 kernel, BSD layer, DriverKit and the Window Server's Display PostScript interpreter are **closed source**, 32-bit Mach-O for m68k/i386/hppa/sparc, and there is **no usable open-source DPS interpreter** (Adobe's DPS is proprietary and retired; GNUstep's DPS backend was abandoned; the X11 DPS extension is obsolete). The only open descendant of NeXT's Mach is Apple's **XNU** (APSL) — 64-bit-centric, no RV32 or RISC-V support. **GNU Mach** is i386-only. **There is no Mach or DPS to "port": there is a system to re-implement, or a 1988-era machine to emulate.**

**Recommended route (three tracks, Linux-first):**

| Track | What | Why | Indicative effort |
|---|---|---|---|
| **B — primary** | Espressif RV32 Linux 6.18 as host kernel; a **Mach API personality (`libmach`)** over Linux primitives; a **DPS-compatible Window Server + client library** (`dpsd` + `libdps`) with a scoped PostScript subset and bitmap fonts; renders to the LCD through a soft rasteriser + PPA/2D-DMA. | Fastest path to a *running, demonstrable* Mach + DPS environment on real S31 hardware. Linux already provides VM, SMP, filesystems, network, USB, SD, Ethernet. | MVP ≈ **3–4 months** with 2 engineers |
| **C — fidelity track** | A **bare-metal Mach-subset kernel** (OpenSBI/S-mode, Sv32 pmap, tasks, threads, ports/messages, VM objects) with the same DPS server as first user task. | This is the *real* "Mach port". Only start it after a time-boxed spike passes its gate. | Spike 3–4 wks → 12–18 months to product grade |
| **A — stretch/demo** | **Emulate a NeXT machine** (Previous-derived m68k 68030/040 emulator) on the S31: LCD as framebuffer, SD as SCSI disk, USB HID as keyboard/mouse. Boots unmodified NeXTSTEP 3.3. | The only way to run *original* NeXTSTEP binaries. Faithful but slow, and legally blocked from distribution (ROM/OS media). | 6–10 wks to boot-to-desktop; speed uncertain |
| **D — fallback** | ESP-IDF/FreeRTOS-hosted **DPS engine component** (no Linux, no Mach kernel; Mach-like IPC as a library). | Best hardware support (display, touch, audio, Wi-Fi/BT) and fast boot if Linux display/driver gaps become blockers. | 6–10 wks to demo |

**v1.1 — the graphics layer is the part to swap out.** Display PostScript is the most expensive and least reusable half of the brief: it would mean writing a PostScript interpreter from scratch, and then trusting client-supplied code inside the Window Server. **§11 recommends dropping the interpreter and replacing it with a typed vector command-stream Window Server:**
- **Renderer:** **ThorVG** — MIT, core build from ≈170 KB, SVG Tiny 1.12 interpreter + Lottie + its own software rasteriser; **already runs on the ESP32-S31** with PIEv2 SIMD (`huming2207/tvg-esp-simd`: ARGB8888 → PPA → RGB565 strips → LCD). Not a hypothesis; prior art on the exact chip.
- **Assets:** **SVG** as the authoring/asset format (precompiled or cached; no XML parsing in the frame loop), and **Haiku's HVIF** vector-icon format (tiny binary icons, gradients, level-of-detail) for chrome/icons, parsed into ThorVG shapes.
- **Architecture:** keep the NeXT shape — Mach ports carrying drawing requests to a server task — but send **typed drawing commands** (a `BView`-style client API) instead of PostScript programs. Haiku's `app_server` (BView command stream → `ServerWindow` → AGG `Painter`) is the living proof this model scales.
- **Optional compatibility:** a thin client-side `libdps` shim can map the documented `PS*` C calls (`PSmoveto`, `PSrectfill`, `PSshow`, …) onto the command stream — source-level familiarity for simple clients, with **no PostScript language** (no dicts, procedures, loops) and no server-side code execution.
- **Effect on the plan:** the P1 "DPS Window Server MVP" drops from 5–8 weeks to **3–5 weeks** (renderer exists); the PostScript spec-creep risk (R2) and the server-side-code-execution risk (R10) largely disappear; remaining new work is ThorVG-on-Linux/display integration, scene/geometry caching (the S31 demo shows SVG `update` can cost 200 ms when transforms rebuild geometry) and HVIF authoring tooling. Total MVP ≈ **8–12 weeks** with 2 engineers.

**Decision requested:** confirm the goal is **source-compatible re-host (D2)** — software written against the Mach IPC/VM APIs and the DPS client API (or its `PS*` shim) runs on the S31 — with Route A as a demonstration only, and confirm the v1.1 graphics substitution (SVG/ThorVG + HVIF command-stream server) as the primary path. If the goal is instead *"boot actual NeXTSTEP 3.3"*, only Route A is possible, and it is an emulation project, not a port.

---

## 1. What was asked, and what "port" must mean

The brief: *read the ESP32-S31 page, and generate discovery for porting NeXTSTEP Mach and Display PostScript to ESP32-S31.*

Because neither Mach 2.5 nor DPS exists in a form that can be built for `riscv32`, "port" has to be defined before it can be estimated. Four distinct targets are hidden in the sentence:

| Ref | Target | Test of success |
|---|---|---|
| **D1** | Run **original NeXTSTEP** (Mach 2.5 + Window Server + DPS + AppKit + apps) on the chip. | A NeXTSTEP 3.3 disk image boots and Workspace Manager is usable on an S31 board. Only achievable by **emulating a NeXT computer**. |
| **D2** | **Source-compatible re-host**: NeXTSTEP's programming interfaces — Mach IPC/VM calls, the DPS client library (`DPSContext*`, `PS*` functions), optionally OpenStep AppKit via GNUstep — are available on S31 and run on an S31-native kernel or Linux host. | A program using Mach messaging and DPS drawing compiles for `riscv32`, runs on the board, windows appear, mouse/keyboard work. |
| **D3** | **NeXT-flavoured OS**: a Mach-style microkernel plus a Display-PostScript-style programmable window server, API-inspired rather than API-compatible. | A demo OS in the spirit of NeXTSTEP. Cheapest intellectually, least compatible. |
| **D4** | **DPS as an embedded display engine**: the Client Library + PostScript interpreter + Window Server, with no Mach at all. | An embedded GUI stack for S31 that speaks PostScript/DPS. |

This discovery assumes **D2 as the goal, D1 as a stretch demonstration, D3 as the fallback** — and routinely separates the *kernel* question (Mach) from the *graphics* question (DPS), because they have completely different costs and can be attacked independently.

---

## 2. The target: what the ESP32-S31 brings

### 2.1 SoC profile (from the product page and preliminary datasheet)

| Block | ESP32-S31 | Why it matters for this project |
|---|---|---|
| **CPU** | 2 × 32-bit RISC-V @ up to **320 MHz**, **RV32IMAFC** (+ Zc* compressed extensions), single-precision **FPU** on both cores; one core has a **128-bit data path with SIMD** (PIEv2). 6.86 CoreMark/MHz claimed. | **32-bit is the natural word size of NeXTSTEP** (all NeXTSTEP ports are ILP32) — no 64-to-32 pointer shrinking like an XNU port would require. F (no D) matches PostScript's single-precision *real* numbers. The asymmetric SIMD core is a rasteriser accelerator, not an SMP concern (scalar ISA is symmetric). |
| **Privilege / VM** | **M, S and U modes; Sv32 MMU** (two-level page tables, 4 KB pages, 4 MB megapages); PMP; CLIC + interrupt matrix. | The single most important feature. Sv32 is exactly the substrate Mach's `vm_map`/pmap wants: per-task address spaces, page faults, COW, lazy loading. |
| **On-chip memory** | 512 KB HP SRAM (`0x2F000000`, un-cached, ideal for DMA), 32 KB LP SRAM, 320 KB ROM. | DMA descriptor pool and low-latency code/data. Linux reserves 256 KB of SRAM as the DMA pool. |
| **Cache** | 32 KB L1 I-cache per core; **64 KB shared L1 D-cache**; 64 B blocks, 2-way. | Everything in PSRAM/flash lives behind these. Interpreter working set must stay cache-friendly. |
| **External memory** | **16–32 MB in-package PSRAM** (8-bit DDR @ 250 MHz, 500 MB/s theoretical peak, mapped at `0x50000000` through cache); **8–32 MB NOR flash** (mapped at `0x40000000`, execute-in-place possible); concurrent flash + PSRAM access. | Framebuffer, PostScript VM, window backing store, fonts. Flash holds the XIP kernel and compressed rootfs. **32 MB PSRAM variant recommended** (see §7.4). |
| **Display / HMI** | 8–24-bit parallel RGB, I8080, MOTO6800 LCD; DVP camera (8–16 bit); **JPEG codec, PPA** (scale / rotate / blend), **2D-DMA**, colour conversion RGB565↔YUV. Up to 14 capacitive-touch channels. No MIPI-DSI/CSI. | The Window Server's raster backend. PPA + 2D-DMA offload the blits, alpha and scaling that a DPS server does constantly. No 3D, no GPU — software scan-conversion for paths. |
| **Audio** | 2 × I2S (TDM, 16 ch), ASRC, CORDIC; BT 5.4 LE Audio (LC3), Classic A2DP. | NeXT-era "sound" (sndkit / DSP) is a stretch goal; not needed for DPS. |
| **Connectivity** | Wi-Fi 6 (2.4 GHz), BT 5.4 LE + BR/EDR, IEEE 802.15.4 (Thread/Zigbee), **1 Gbps Ethernet MAC** (external PHY), **USB 2.0 HS OTG (480 Mbit/s)** + USB Serial/JTAG, CAN FD, SD/MMC host. | USB HS = keyboard/mouse mass-storage; SD = "disk"; Ethernet/Wi-Fi = NFS, remote window server (NeXT's DPS was network-transparent), packet-pushed PostScript. |
| **Security** | Secure boot, flash/PSRAM encryption, TRNG, RAM PUF, AES/RSA/ECDSA/ECC accelerators, digital signature peripheral, **TEE**, **APM** (access permission management). | Optional later: a trusted display/key path, isolated Window Server. Not a v1 requirement. |
| **Package / supply** | QFN80 8×8 mm, 3.0–3.6 V, −40–85 °C. In mass production since July 2026. Modules `ESP32-S31-WROOM-1` (variants up to **N16R32V** = 16 MB flash / 32 MB PSRAM, and N32R16V), `WROOM-1U`, `WROOM-3`. Datasheet still marked **preliminary**. | Buy the 32 MB PSRAM module. Boards: Function-CoreBoard-1 (GbE, USB-A HS), Korvo-1 (4.3" LCD + camera + mics), Waveshare 4.3" 800×480 touch board. |

### 2.2 What already runs (the software landing zone)

- **ESP-IDF v6.1.1** — first officially supported release (`idf.py set-target esp32s31`), FreeRTOS, all radios, HMI/LVGL stack, GMF multimedia. Mature, fast-boot, no per-process VM.
- **Linux 6.18 preview (Espressif, Dec 2026)** — boot chain ROM → U-Boot SPL → **OpenSBI** (M-mode) → U-Boot → **Linux 6.18** (S-mode, XIP from flash), Buildroot, musl, BusyBox, CPython 3.12. Both cores online (SMP + CPU hotplug). **Kernel boots in ~1.8 s; shell in ~3 s** without countdown. Memory on a 16 MB PSRAM board: `Memory: 13964K/16384K available`, **~10 MB free after boot**; kernel 3.58 MB executes in place from flash. 4 MB megapages for kernel/windows, 4 KB pages for user processes.
- **Linux caveats:** preview quality; **FPU not enabled** (compiled `rv32imac`, soft-float) even though the hardware has F; Wi-Fi/BT only through community ports (GrieferPig's tree: Wi-Fi station + BTstack "stable", 802.15.4 WIP); display/2D-DMA/PPA/JPEG ("DMA2D / PPA / JPEG / Camera") marked experimental; writable storage not wired up officially; secure boot/encryption not wired.
- **Independent ports** — `GrieferPig/esp32-s31-p4-linux` (Linux 6.18, Sv32 stable, Wi-Fi/BT working, display blocks experimental) and `annoyedmilk/esp32-s31-linux` (Linux 7.3 preview); **NuttX** (`78/nuttx-esp32s31`); Zephyr; Arduino-ESP32 4.0.0.
- **Espressif Emulator (`esp-emu`)** — emulates the S31 including mask ROM, flash cache, PSRAM and Ethernet MAC; the same flash image boots unchanged, with scripted input injection and exit-on-marker. **This is the CI target** for the project — no board required for the test loop.
- **OpenSBI** gives an S-mode kernel vendor SBI calls for cache maintenance (ROM routines) and hart state management — the S31 cache is non-coherent with DMA masters.

### 2.3 Why the S31 changes the answer (versus every earlier ESP32)

| Missing on ESP32/S2/S3/C3/P4 | Present on S31 |
|---|---|
| No page-granular MMU for processes (P4 has only flash/PSRAM remappers; S3/C3 have none usable as Sv32). | **Sv32**: real per-process virtual memory, 4 KB pages, faults — Mach's `vm_map` can exist. |
| No U-mode/S-mode OS story outside experiments. | M/S/U + CLIC + SBI; **Linux 6.18 boots**. |
| 512 KB SRAM only, or 8–16 MB PSRAM with no MMU. | **16–32 MB PSRAM** + XIP flash + 512 KB SRAM. |
| No FPU (or no usable FPU OS support). | **Hardware single-precision F** on both cores (needs OS enablement). |
| Display = SPI panels or MIPI (P4). | **Parallel RGB up to 24-bit + PPA + 2D-DMA + JPEG**. |

### 2.4 Honest caveats

- The datasheet is **preliminary**; the Linux port is a **preview**. Anything below marked 🟡 may move.
- **FPU under Linux is not currently enabled**; making `rv32imaf`/`ilp32f` work under Linux means kernel FPU context-switch support, or compiling DPS hot paths for the hardware FPU after that lands. (PostScript reals are single precision; `double` should be banned in the interpreter.)
- **Display under Linux is the least-proven piece.** Espressif's "what's next" list still promises display panel demos. The Waveshare/Korvo panels are a bring-up task, not a given.
- **PSRAM is slower than SRAM and sits behind a shared 64 KB D-cache**; non-coherent DMA means explicit cache clean/invalidate around every PPA/2D-DMA/LCD operation.
- **16 MB PSRAM is tight** once a framebuffer, a DPS server and clients are resident. Prefer 32 MB PSRAM variants; design for 16 MB as the floor.

---

## 3. The asset: what NeXTSTEP Mach + Display PostScript actually are

### 3.1 The kernel side — Mach 2.5 + 4.3BSD + NeXT drivers

NeXTSTEP's kernel is a **32-bit, single-address-space kernel built on CMU Mach 2.5** with a **4.3BSD** layer and NeXT's object-oriented driver kit linked in. "Microkernel" is the marketing word; in practice Mach, BSD and drivers all live in supervisor mode, and only the higher-level servers live in user space.

What the Mach layer provides — and therefore what a port must provide to be Mach:

| Mach 2.5 concept | What it does | S31 mapping |
|---|---|---|
| **Task** | Address space + port rights + threads. | Sv32 address space, U-mode. |
| **Thread** | Kernel-scheduled execution in a task. | Hart context + trap frame + FPU state. |
| **Port / port right / port set** | Capability-style IPC endpoints (send/receive/send-once, dead-name notifications). | Kernel objects; tables per task. Sv32 protects the table. |
| **Message (`mach_msg`)** | Typed in-line data + out-of-line memory + port descriptors, atomic queueing. | Kernel copyin/copyout between address spaces. |
| **VM map / memory object / external pager** | Lazy, shared, copy-on-write memory; pages demanded from user-space pagers (the default pager is swap; files map through pagers). | Sv32 page faults, page cache in PSRAM, objects backed by flash/SD/Linux files. |
| **Bootstrap server** | Name → port registry for server rendezvous. | User-space name server over Mach IPC. |
| **BSD 4.3 layer** | `fork`/`exec`/signals, file descriptors, VFS/UFS, sockets, tty. | Out of scope for a first DPS-only Mach subset; full on Route A. |

Also relevant: NeXTSTEP binaries are **Mach-O**, fat for m68k/i386/hppa/sparc; drivers are written in **Objective-C++**; the kernel is **not** XNU (XNU is the later Apple synthesis of NeXT's Mach 2.5/3.0 with BSD 4.4 and IOKit — open source under APSL, 64-bit-centric, x86/ARM, no RISC-V).

**Open sources of truth for a Mach re-implementation:** Apple's XNU `osfmk/` (APSL; Mach 3.0 semantics, MIG message layouts) and GNU Mach (Mach 3.0, GPL, i386/x86_64). Neither has a 32-bit RISC-V port. Prior art for microkernels on Espressif RISC-V exists (the f9 L4-style kernel on ESP32-C3), but it is not Mach and has no MMU.

### 3.2 The display side — Display PostScript and the Window Server

NeXTSTEP's graphics stack is the other half of the brief, and it is structurally simple:

```
 AppKit / NeXT apps
   │  PS* C functions generated by pswrap (DPSWrap)  ── libdps (DPS Client Library)
   ▼
 Mach messages  (DPS "stream" port; one DPS context per window)
   ▼
 Window Server  (user-space Mach task)
   ├─ DPS interpreter(s): PostScript VM, one per context (isolated VM!)
   ├─ graphics state, paths, gstates, fonts
   ├─ window management, clipping, backing store, event queue
   └─ blit / rasterise into the framebuffer
```

- **All drawing is PostScript.** NeXT's Window Server embeds an **Adobe Display PostScript interpreter**; applications obtain a **DPS context** and send it PostScript programs. DPS adds operators that make PostScript usable for interactive display (`rectclip`, `rectfill`, `rectstroke`, `xshow`, `xyshow`, …), and NeXT added its own operators. Typed C wrappers (`PSsetgray`, `PSmoveto`, `PSshow`, …) are generated from `.psw` files by `pswrap`.
- **What the interpreter must implement:** not "all of PostScript" — the PostScript Level 1 core that DPS exposes. Operand stack, dictionaries, arrays, strings, **32-bit name objects** (DPS replaces name lookup with integer handles — a huge win on a small CPU), procedures and control (`if`, `for`, `loop`, `bind`), numbers as **single-precision reals**, local/global VM and `save`/`restore`, a mark-sweep GC, error handling per context. Then the imaging model: current point, path construction (`moveto`, `lineto`, `curveto`, `closepath`), fill (non-zero/even-odd) and stroke (joins, caps, dash), clipping, `gsave`/`grestore`, CTM (`translate`, `scale`, `rotate`, `concat`), colour (`setgray`, `setrgbcolor`, `image`, `imagemask`, `colorimage`), text (`findfont`, `setfont`, `show`, `xshow`, `xyshow`, `charpath`). Everything else (patterns, shading, composite fonts, Level 2/3) is deferrable.
- **Fonts:** NeXT ships `Helvetica`, `Times`, `Courier` as `.font` bundles with pre-rendered screen strikes and metrics; printing used Type 1 outlines. **A first DPS-on-S31 implementation can consume build-time generated bitmap strikes** (rasterise redistributable URW base-35 clones on the host and ship the strikes) and defer a Type 1 charstring rasteriser entirely. That removes the hardest graphics dependency from v1.
- **The Window Server** is where the compatibility surface really lives: contexts, windows (ordering, move/resize, clipping, backing store), event routing (mouse, keyboard, focus), cursor, pasteboard. Menus and window chrome are drawn by AppKit through DPS — the server only has to route events and composite windows.
- **History:** DPS was co-developed by Adobe and NeXT (1987), shipped on every NeXT computer, was carried into Mac OS X 10.0's Rhapsody lineage, and was **removed in March 2001** in favour of Quartz/PDF. Adobe's DPS is proprietary and discontinued. GNUstep's DPS backend ("XDPS") was attempted and **abandoned** ("DPS support is not being pursued"). The X11 DPS extension (XDPS) was a short-lived, never-widely-adopted R6-era option and is long obsolete. **No production-quality open-source DPS interpreter exists today** — only Ghostscript, which is a PostScript *printer/PDF* interpreter (AGPL, multi-MB working set, no window-server semantics, no DPS client protocol) and far too heavy to be a shortcut on a 16 MB MCU.

### 3.3 The original resource envelope (the sanity target)

| | NeXTstation (1990) | NeXTstation Turbo Color (1993) | ESP32-S31 board (2026) |
|---|---|---|---|
| CPU | 68030 @ 25 MHz + 68882 FPU | 68040 @ 33 MHz | 2 × RV32IMAFC @ 320 MHz |
| MMU | 68851 MMU, 32-bit VA | 68040 MMU | Sv32, 32-bit VA |
| RAM | 8–16 MB (up to 32+) | 16–32 MB | 16 or 32 MB PSRAM + 512 KB SRAM |
| Display | 1120×832, 2-bit mono (≈ 233 KB) | 1120×832, 24-bit colour (NeXTdimension, separate VRAM) | e.g. 800×480 RGB565 = 750 KB/frame; 1024×768 = 1.5 MB/frame |
| Storage | SCSI hard disk (100 MB – 1 GB) | SCSI | 16–32 MB flash + SD card |
| Network | 10 Mbit Ethernet | 10 Mbit | 1 Gbit Ethernet MAC, Wi-Fi 6, BT 5.4 |

**Conclusion:** DPS ran comfortably on hardware two orders of magnitude slower in integer throughput with the same RAM class. The S31 can host a DPS-class server if the interpreter is kept lean, fonts are pre-rasterised and rasterisation is offloaded or cache-friendly. The risk is not CPU, it is **memory bandwidth, cache footprint and bring-up software maturity**.

---

## 4. Gap analysis

Status: ✅ covered by hardware + existing software · 🟡 partial / needs work · 🔴 missing, must be built · ⚪ not applicable to v1.

| Requirement | S31 hardware | Available software (Dec 2026) | Gap | Status |
|---|---|---|---|---|
| 32-bit VM with 4 KB pages | Sv32 | Linux 6.18 RV32 (stable per Espressif + GrieferPig); ESP-IDF: no per-task VM | Bare-metal pmap if Route C | ✅ / 🟡 |
| Privilege separation (kernel / user) | M/S/U, PMP, APM | Linux stable; ESP-IDF mostly M-mode | — | ✅ |
| Single-precision FPU | F on both cores | **Not enabled under Linux** (soft-float build) | Kernel FPU context + `ilp32f` rebuild | 🟡 |
| SMP (2 cores) | 2 symmetric scalar harts | Linux SMP + hotplug | Bare-metal IPIs/timer if Route C | ✅ |
| Interrupts / timer | CLIC + matrix, 16 MHz systimer | Linux irqchip drivers in tree | — | ✅ |
| Boot chain, XIP, SBI | ROM, SPL, OpenSBI, U-Boot | All in Espressif branches | — | ✅ |
| RAM for OS + DPS + clients | 16–32 MB PSRAM | ~10 MB free after Linux boot on 16 MB | Memory discipline; prefer 32 MB | 🟡 |
| Framebuffer + blit/scale/alpha | Parallel RGB LCD, PPA, 2D-DMA, JPEG | ESP-IDF drivers mature; **Linux display/PPA = experimental** | Linux display driver bring-up (or Route D) | 🟡 |
| Display panel (800×480 class) | RGB565 possible | Boards exist (Waveshare, Korvo) | Panel DTS + timing | 🟡 |
| Keyboard / mouse | USB 2.0 HS OTG host | Linux USB host "experimental"; ESP-IDF USB HID host exists | Linux USB HID bring-up (or BT / touch) | 🟡 |
| Disk / filesystem | SD/MMC, 16–32 MB flash | Linux SD stable; rootfs cramfs RO; writable storage WIP | Use SD card for writable root / disk image | 🟡 |
| Ethernet / Wi-Fi | GbE MAC, Wi-Fi 6 | Linux Ethernet stable; Wi-Fi via community port; official Wi-Fi/BT "next" | Pick GrieferPig tree or accept wired-only | 🟡 |
| **Mach kernel (tasks, ports, messages, VM objects)** | Sv32 covers it | **Nothing on RV32**; XNU no RISC-V; GNU Mach i386 | **Build Mach subset (Route C) or Mach personality on Linux (Route B)** | 🔴 |
| BSD layer (VFS, sockets, tty) | — | Linux provides all of it; on Route C: BSD-licensed 4.3/NetBSD code or lwIP | Route C only | 🟡 |
| **DPS interpreter (PostScript subset)** | 320 MHz, F FPU, 64 KB D$ | **No open DPS interpreter**; Ghostscript too heavy; X11 DPS dead | **Write `dpsd` interpreter** | 🔴 |
| DPS Client Library + `pswrap` | — | API documented in NeXTSTEP 3.3 docs + OpenStep spec (`NSDPSContext`) | Write `libdps` + `pswrap` | 🔴 |
| Fonts | Flash/PSRAM | URW base-35 clones (free); original NeXT `.font` bundles (licensed) | Build-time bitmap strike pipeline (FreeType on host) | 🟡 |
| AppKit / Foundation / Objective-C | — | GNUstep + libobjc2 (unproven on RV32/musl/16 MB) | Optional; after DPS C client | 🟡 |
| Toolchain | — | `riscv64-esp-linux-musl` multilib (rv32imac), ESP-IDF GCC, upstream GCC/Clang rv32imafc | Enable `ilp32f`; clang for bare metal | 🟡 |
| Test / CI without hardware | — | **`esp-emu`** emulates S31 incl. PSRAM/cache/Ethernet; scripted input | Wire up emu + golden-image tests | ✅ |
| Original NeXTSTEP binaries (D1) | — | Previous emulator (68030/040 + MMU + FPU), SD-backed disk | Emulator port + speed + **ROM/OS licensing** | 🔴 (legal) |
| Security model for server-side PS | TEE, APM | Linux seccomp/quotas; TEE unused | Per-context quotas; no file/net ops in interpreter | 🟡 |

---

## 5. Four routes to a result

### Route A — Emulate a NeXT computer on the S31 ("time machine")

Port a Previous-class emulator (68030/68040 + MMU + FPU, WinUAE m68k core, NeXT framebuffer, SCSI disk) to run on S31 — on top of Linux or bare-metal.

- **For:** the only way to run **actual NeXTSTEP 3.3 / OPENSTEP 4.2** with its real Mach 2.5 kernel, Window Server, DPS, AppKit, Interface Builder and apps. Previous already emulates both MMUs and boots NeXTSTEP. Previous has been made to run bare-metal on a Raspberry Pi (`bmnext`), so the pattern exists.
- **Against:** speed. Faithful 68030/040 + MMU emulation is expensive per guest instruction; without a JIT (m68k→RISC-V) expect far less than the 320 MHz headline — boot could take tens of minutes and the UI may be unusable. A JIT on RV32 is a project in itself (code cache in PSRAM, Sv32 tricks, self-modifying-code handling). **Licensing:** NeXT ROMs and NeXTSTEP media remain copyrighted; a distributable image is not possible without rights, so this is a personal/demo route only.
- **Effort:** 6–10 weeks to boot-to-desktop with a 2-week speed spike first; treat as research.

### Route B — RV32 Linux host + Mach personality + DPS server (**recommended first**)

> **v1.1:** the DPS interpreter server described below is replaced by the **vector command-stream Window Server** of §11 (ThorVG renderer, SVG/HVIF assets, `BView`-style command API, optional `PS*` shim). The `libmach` Mach-personality part is unchanged.

Use the Espressif (or GrieferPig) **Linux 6.18 RV32** port as the kernel and hardware abstraction. Build:

1. **`libmach`** — the Mach 2.5 API surface that DPS and NeXT-style programs actually use, implemented over Linux primitives: ports = per-process port-right tables over `AF_UNIX` `SOCK_SEQPACKET` queues; `mach_msg` = framed message send/recv with port descriptors translated to fd passing (`SCM_RIGHTS`); `vm_allocate`/`vm_deallocate`/`vm_protect` = `mmap`/`mprotect`; tasks = processes, threads = pthreads; bootstrap = a name-server socket; memory objects = file-backed mappings.
2. **`dpsd`** — the DPS Window Server process: PostScript interpreter with one VM/context per client window, window manager, event routing, font cache, backing store, rasteriser; blits via PPA/2D-DMA; outputs to the LCD through `/dev/fb0` (or direct DRM/panel driver).
3. **`libdps`** (+ `pswrap`-compatible generator) — the DPS Client Library: `DPSOpenServer`, `DPSContextCreate`, `DPSWritePostScript`, `DPSWaitContext`, typed `PS*` wrappers, event retrieval; transport = `libmach` ports, so the whole stack exercises Mach IPC.
4. **Demo suite** — a NeXT-looking window with title bar and content drawn purely via `PS*` calls (text, lines, curves, clipping, images), then draw a small "Welcome" panel and a scrolling list; optionally a `NSDPSContext` adapter so GNUstep's AppKit/`gnustep-back` can target `libdps` later.

- **For:** fastest to a working, demonstrable system on real hardware and in `esp-emu`. Reuses Linux's MMU, SMP, drivers, filesystems, TCP/IP, USB, SD. Mach API is real enough that client/server code is written the way NeXTSTEP would have written it (ports and messages between app and Window Server).
- **Against:** it is not a Mach kernel — port rights, VM inheritance, external pagers are emulated at API level, not enforced by the kernel. Linux port is a preview: FPU off, display bring-up needed, Wi-Fi/BT community-grade.
- **Effort:** MVP 3–4 months (2 engineers).

### Route C — Bare-metal Mach-subset kernel + DPS server

Boot a small S-mode kernel via OpenSBI (or directly in M-mode), own Sv32 page tables, and implement the Mach subset for real:

`boot/CLIC/timer/UART` → `Sv32 pmap + page faults` → `physical allocator (SRAM DMA pool + PSRAM)` → `threads + FPU context + scheduler` → `tasks/address spaces` → `ports, port rights, messages` → `VM objects + pager` → `ELF loader + trap/syscall` → **`dpsd` as the first user task** → drivers (LCD + PPA/2D-DMA, SD, USB HID, Ethernet; optional Wi-Fi via ESP-IDF blob is not reusable in a custom kernel).

- **For:** the only route that is literally "porting Mach". Clean model, tiny kernel, full control, TEE/APM can isolate the display server, deterministic boot. 32-bit Mach is a natural fit for RV32.
- **Against:** you rebuild every driver and subsystem Linux already gives you, on a chip with preliminary documentation; S31's Wi-Fi/BT stacks are large ESP-IDF components, not bare-metal friendly. Realistic only as an incremental track with a hard gate, or with DPS-only scope (no BSD layer, no full POSIX).
- **Effort:** 3–4 week spike (boot, Sv32, two tasks, port ping-pong); 12–18 months to product grade.

### Route D — ESP-IDF/FreeRTOS-hosted DPS engine

Ship `dpsd` + `libdps` + a Mach-like IPC library as an ESP-IDF component on FreeRTOS: best-in-class LCD/touch/audio/Wi-Fi/BT drivers, millisecond boot, single binary. No MMU-based isolation for tasks (Sv32 not used for process VM in ESP-IDF), so "Mach" is a library, not a kernel. Good product fallback or early demo vehicle if Linux display bring-up stalls.

### Comparison

| | A — emulate NeXT | **B — Linux + Mach personality + DPS** | C — bare-metal Mach subset | D — ESP-IDF DPS |
|---|---|---|---|---|
| Runs original NeXTSTEP binaries (D1) | ✅ | ❌ | ❌ | ❌ |
| Source-compatible Mach + DPS APIs (D2) | n/a (it *is* NeXTSTEP, emulated) | ✅ (API-level) | ✅ (kernel-level) | 🟡 (library) |
| Real Mach kernel | (emulated) | ❌ | ✅ | ❌ |
| Time to first demo | 6–10 wks | **3–4 months** | 3–4 wks spike, 1 yr+ real | 2–3 months |
| Hardware/driver risk | medium | medium (display/USB Linux bring-up) | **high** | low |
| Performance ceiling for DPS | low (emulation) | high enough | high enough | high enough |
| Legal to ship | ❌ (ROM/OS media) | ✅ (own code + Linux) | ✅ | ✅ |
| **Recommendation** | stretch demo only | **primary** | gated second track | fallback |

---

## 6. Reference architecture (Route B; Route C swaps the bottom two layers)

```
┌─────────────────────────────────────────────────────────────────────┐
│  NeXT-style clients                                                  │
│   • demo apps using libdps PS* wrappers  • shell / terminal          │
│   • optional (later): GNUstep AppKit/Foundation via NSDPSContext     │
└───────────────▲─────────────────────────────────────────────────────┘
                │  libdps  (DPS Client Library: DPSContext*, PS*, events)
                │  libmach (mach_port_t, mach_msg, vm_allocate, task/thread)
┌───────────────▼─────────────────────────────────────────────────────┐
│  Window Server  ("dpsd" — one Linux process, later one Mach task)    │
│   • context manager (one PostScript VM per DPS context)              │
│   • PostScript subset interpreter (scanner, names, stack, dicts,     │
│     procedures, save/restore, GC, error handling)                    │
│   • imaging engine (paths, fill/stroke scan conversion, clipping,    │
│     gstate stack, colour, images, text/show)                         │
│   • fonts: build-time bitmap strikes + metrics; Type 1 later         │
│   • window manager: ordering, move/resize, clipping, backing store   │
│   • input router: USB HID / touch / keyboard events, focus, cursor   │
│   • raster backend: software → PPA (scale/rotate/blend) / 2D-DMA /    │
│     JPEG codec → RGB565 framebuffer in PSRAM → parallel LCD          │
└───────────────▲─────────────────────────────────────────────────────┘
                │  Mach messages (AF_UNIX SOCK_SEQPACKET + fd passing; later real ports)
┌───────────────┴─────────────────────────────────────────────────────┐
│  Route B: Linux 6.18 RV32 (XIP, OpenSBI SBI, Sv32, SMP, VFS, net,    │
│           USB host, SD/MMC, GbE, display/panel, fbdev)               │
│  Route C: Mach-subset kernel (Sv32 pmap, threads, ports, VM objects,  │
│           ELF loader, DPS-server as first user task, drivers)         │
│  Route D: ESP-IDF v6.1.1 + FreeRTOS (drivers, Wi-Fi/BT, LCD, touch)   │
└──────────────────────────────────────────────────────────────────────┘
```

**Design principles carried over from NeXTSTEP:**

1. **Server-side drawing.** Clients never touch the framebuffer; they send PostScript through a context. This is DPS's defining property and it stays.
2. **One VM per DPS context.** Isolates clients from each other inside the interpreter (and bounds a malicious/buggy PostScript program).
3. **Names are 32-bit integers**, not strings, at runtime — DPS's key optimisation for small CPUs.
4. **Mach ports are the transport**, even when they are implemented by `libmach` over Unix sockets; swapping to real ports (Route C) then changes no client code.
5. **Server owns fonts and rasterisation**; clients only reference font names and metrics.

---

## 7. DPS design notes for a 320 MHz, 16 MB machine

### 7.1 Scope: the operator profile that matters

Build the interpreter from the *observed* DPS surface, not from the PostScript LRM.

| Layer | v1 (must) | v1.5 | Deferred |
|---|---|---|---|
| Language | `def`, `bind`, `if`, `ifelse`, `for`, `loop`, `repeat`, `dup`, `exch`, `pop`, `index`, `roll`, `get`, `put`, `array`, `string`, `dict`, `length`, `type`, `cvs`/`cvx` (subset) | `forall`, `copy`, `getinterval`, `putinterval`, `save`/`restore`, `start`/`stop` | Level 2/3, patterns, shading, composite fonts, `setpagedevice` |
| Graphics | `newpath`, `moveto`, `lineto`, `curveto`, `closepath`, `stroke`, `fill`, `eofill`, `rectclip`, `rectfill`, `rectstroke`, `clip`, `gsave`, `grestore`, `translate`, `scale`, `rotate`, `concat`, `setlinewidth`, `setlinecap`, `setlinejoin`, `setmiterlimit`, `setdash`, `setgray`, `setrgbcolor` | `charpath`, `pathbbox`, `clip` with arbitrary paths, `setcachedevice` | transparency/Compositing beyond basic `composite` |
| Images | `imagemask`, `colorimage`, `image`, `rectimage` | `image` with transforms, JPEG-passthrough via codec | PostScript image dictionaries, halftones |
| Text | `findfont`, `scalefont`, `setfont`, `show`, `xshow`, `xyshow`, `stringwidth`, bitmap-strike metrics | `yshow`, `charpath`, Type 1 outlines | full hinting, printer fonts |
| Objects | 32-bit name interning, dicts, arrays, strings, procedures, single-precision reals | GC (mark-sweep), VM accounting | local/global VM split, incremental GC |
| Client API | `DPSOpenServer`, `DPSContextCreate`/`Destroy`, `DPSWritePostScript`, `DPSWaitContext`, generated `PS*` wrappers, event read | `DPSChainContext`, `DPSPostEvent`?, `pswrap`-compatible codegen, `NSDPSContext` adapter | binary DPS stream protocol compatibility with NeXTSTEP clients (not a goal) |

**Fidelity rule:** correctness against the documented NeXTSTEP/OpenStep DPS behaviour, tested with a golden-image corpus (PostScript script + expected RGBA/565 output generated on a host build of the same interpreter), not byte-for-byte DPS stream compatibility.

### 7.2 Fonts

- **v1:** host-side FreeType (build-time only) rasterises **URW Base-35 clones** (Nimbus Sans/Roman/Mono — metric-compatible with Helvetica/Times/Courier) at the sizes the UI needs (e.g. 12, 14, 18, 24 px) into compact strike files: glyph bitmaps + advance/bbox/kerning in a flat binary. On-device code is a loader + blitter — no FreeType, no Type 1 interpreter.
- **v1.5:** a trimmed Type 1 charstring interpreter (or a small subset of FreeType) for arbitrary sizes/zoom; `charpath` then works naturally.
- **Licensing:** do not ship NeXT `.font` bundles or Adobe Type 1 fonts from NeXTSTEP media; URW clones are redistributable (check current licence terms).

### 7.3 Raster backend and display pipeline

- **Frame format:** RGB565 in PSRAM. 800×480 → 768,000 B (750 KB) per buffer. Double buffer = 1.5 MB. 1024×768 → 1.5 MB per buffer (3 MB double) — possible on 32 MB PSRAM, tight on 16 MB.
- **Path rasterisation:** software scan-conversion with active edge table / trapezoid coverage; aliased first (NeXT-era look), analytic anti-aliasing behind a flag. Glyphs are 1-bit or 8-bit masks blitted with PPA alpha-blend where available.
- **Offloads:** PPA for scaled/rotated blits and blending; 2D-DMA for rect copies/fills; JPEG codec for compressed image decoding; CPU cache-friendly row buffers. Every DMA step needs cache clean/invalidate (non-coherent; use the ROM routines via SBI under Linux).
- **Update strategy:** clip to damaged regions; never redraw the full screen per frame. Window backing store is per-window and allocated lazily; expose events drive partial redraws, as on NeXT.
- **Bring-up order:** (1) Linux fbdev on the panel with a solid colour, (2) 2D-DMA blit test, (3) PPA blend, (4) `dpsd` soft rasteriser direct to framebuffer, (5) offloads enabled with fallbacks.

### 7.4 Memory budget (Route B, 16 MB PSRAM board)

| Consumer | Budget | Notes |
|---|---|---|
| Linux reserved at boot (per-CPU areas, initial page tables, DT, bookkeeping) | ≈ 2.0 MB | From the preview's boot log (`2012K reserved`) |
| Kernel writable data / `.bss` / init (copied to PSRAM) | ≈ 0.4 MB | Kernel text/rodata execute in place from flash |
| Root filesystem | in flash (cramfs, RO) | 16 MB flash: kernel 3.58 MB + rootfs 4–7 MB; writable data on SD card |
| **`dpsd` total** | **2.5–4.0 MB** | Interpreter code+data ~0.5 MB, PostScript VMs ~0.25–0.5 MB/context, font cache ~0.5 MB, damage/backing store ~1–2 MB |
| Framebuffers (800×480 RGB565, double) | 1.5 MB | Single-buffer + partial updates = 0.75 MB |
| Clients (demo app, shell) | 0.5–2.0 MB | Native C clients tens–hundreds of KB; a GNUstep app would be MBs |
| Linux page cache / slab headroom | ≥ 2 MB | Do not let the OOM killer reach `dpsd` |
| **Free after Linux boot (preview measurement)** | **≈ 10 MB** | Fits on 16 MB with care; **32 MB PSRAM removes the cliff** |

**Recommendation: target `ESP32-S31-WROOM-1` N16R32V (16 MB flash / 32 MB PSRAM), or N32R16V if more flash is needed; design must still boot on 16 MB PSRAM for the official Function-CoreBoard-1.**

### 7.5 Performance sanity check

| Metric | Number | Implication |
|---|---|---|
| CoreMark, ESP32-S31 Linux preview, `-O2`, code in PSRAM | 788.8 (≈ 2.46 CoreMark/MHz @ 320 MHz), one core | Real-world integer throughput is ~⅓ of the 6.86 CoreMark/MHz headline. Budget with the measured number. |
| Original DPS host | 25–33 MHz 68040, 8–16 MB | Thousands of PostScript operators per UI update; interpreter dispatch at tens of ns/op on S31 is plenty. |
| PSRAM bandwidth | 8-bit DDR @ 250 MHz = 500 MB/s peak; effective far lower with cache misses and non-coherent maintenance | A full-screen 800×480 RGB565 redraw at 60 fps = 46 MB/s of writes. **Partial updates and PPA/2D-DMA are mandatory**, full-screen software redraw will be single-digit fps. |
| L1 D-cache | 64 KB shared | Keep interpreter stacks, font strikes (hot glyphs), and row buffers inside 64 KB; stream the framebuffer. |
| FPU | Hardware single-precision F; **unused under current Linux port** | Until kernel FPU support lands, float-heavy interpreter paths are soft-float; prefer fixed-point for rasterisation from day one, and single-precision only for PostScript reals. |

### 7.6 Mach API shim — mapping table (Route B)

| Mach 2.5 API (what DPS/NeXT code calls) | Linux primitive used by `libmach` | Fidelity note |
|---|---|---|
| `mach_task_self()`, `task_create`, `task_terminate` | `getpid`, `fork`/`exec`, `kill` | Task = process. |
| `thread_create`, `thread_suspend`/`resume`, `thread_terminate` | `pthread_create`, signals (`SIGSTOP`-based suspend per thread), cancellation | Thread = pthread. |
| `mach_port_allocate`, `mach_port_insert_right`, `mach_port_deallocate`, `mach_port_mod_refs` | Per-process port table (ref-counted entries, rights bits) over `AF_UNIX` `SOCK_SEQPACKET` endpoints | **Rights are enforced by `libmach`, not the kernel** — a compromised process can bypass. |
| `mach_msg` (send/receive, `MACH_SEND_MSG`, `MACH_RCV_MSG`, timeouts, `SEND_ONCE`, dead-name notifications) | Length-prefixed message frames; port descriptors translated to `SCM_RIGHTS` fd passing; `poll` for timeouts and dead-name (peer close) | Message ordering/atomicity preserved per queue. |
| `mach_msg_server` / `mach_msg_server_once` | Loop helper in `libmach` | — |
| `bootstrap_register`, `bootstrap_look_up` | Name-server socket (a `bootstrapd` daemon) | — |
| `vm_allocate`, `vm_deallocate`, `vm_protect`, `vm_read`, `vm_write`, `vm_map`, `vm_remap` | `mmap(MAP_ANONYMOUS|MAP_SHARED)`, `munmap`, `mprotect`, `/proc/self/mem` or `process_vm_readv` | Real per-process VA from Linux's Sv32 pmap. |
| Memory objects, external pager, `vm_map` with pager | File-backed `mmap` + `userfaultfd` (if available on RV32) or a pager thread | No true external-pager protocol; lazy/COW semantics come from Linux mm. |
| `mach_port_set_*` (port sets) | `poll`/`epoll` set over the queue fds | — |

**What the shim does not give:** kernel-enforced port capabilities, Mach VM inheritance rules, task-level port namespaces, real Mach scheduling policies. That is exactly what Route C exists to provide — and the client/server code built on `libmach` ports unchanged when the bottom layer is swapped.

### 7.7 Security

- **DPS executes client-supplied code in the Window Server.** Even a compliant interpreter is an attack surface. v1 rules: no file, network, shell or device operators exposed in the server's PostScript environment; per-context limits on VM, operand stack depth, execution steps per `DPSWaitContext` slice, and wall-clock time; error → context error handler, never server crash; `dpsd` runs as an unprivileged user; `seccomp`-style syscall filter where available.
- **Fault isolation:** `dpsd` is a separate process; a crash is recoverable (clients get a broken-pipe equivalent of a dead-name notification), as on NeXTSTEP when the Window Server died.
- **Future:** S31's **TEE and APM** could host a trusted input/display path or isolate the Window Server from application cores; not a v1 dependency.

---

## 8. Roadmap, gates and effort

Indicative ranges for a team of **2 engineers** experienced in embedded Linux, C and graphics; not a commitment. Assumes 32 MB PSRAM board + Function-CoreBoard-1 + `esp-emu` CI.

> **v1.1:** the **P0 and P1 rows below describe the original DPS-interpreter plan and are superseded by §11.6** (ThorVG + SVG/HVIF command-stream server: P1 becomes 3–5 weeks, MVP ≈ 8–12 weeks). P2–P5 are unchanged.

| Phase | Duration | Deliverables | Exit criteria (gate) |
|---|---|---|---|
| **P0 — Spikes** | 2–3 wks | (a) Boot official ESP32-S31 Linux preview on board + `esp-emu`; record free memory, boot time. (b) Panel bring-up: RGB LCD shows framebuffer, 2D-DMA/PPA smoke test. (c) Host prototype of DPS subset interpreter against golden PNG/565 corpus. (d) Route A lookup: Previous on host with NeXTSTEP image, extrapolate S31 speed. | (a)+(b) pass → Route B proceeds. (c) ≥ 40 operators + 2 fonts with 0 golden-image diffs. (d) written go/no-go for the emulator stretch. |
| **P1 — DPS Window Server MVP** | 5–8 wks | `dpsd`: contexts, interpreter, imaging, bitmap fonts, window manager, input; `libdps` + `pswrap`-compatible stubs; demo app ("NeXT-ish" window: title bar, text, curves, clipped scrolling list, image); software framebuffer path then PPA/2D-DMA offload; `esp-emu` golden-image CI. | Demo runs on S31 board at 800×480; 40+ operators; text via 3 font families; mouse/keyboard events routed; window drag/scroll feels responsive (target ≥ 15 fps on damaged-region updates); soak 1 h without leak/crash; fits 16 MB PSRAM with ≥ 1 MB headroom. |
| **P2 — Mach personality** | 4–6 wks | `libmach` (ports, messages, VM, tasks/threads, bootstrap); DPS app↔server traffic moved onto `libmach`; API usage doc + demo client using raw Mach calls; benchmark (µs/message, MB/s out-of-line copy). | Demo client and `dpsd` exchange all DPS traffic via `libmach`; a standalone test suite passes (port rights, dead-name, out-of-line memory, timeouts). **MVP epoch: D2 demo achieved.** |
| **P3 — Mach-subset spike** (parallel with P1/P2, time-boxed) | 3–4 wks | Bare-metal S-mode payload via OpenSBI: Sv32 pmap + page fault, two U-mode tasks, timer preemption, `mach_msg` port ping-pong, ELF loader. | Ping-pong latency and page-fault handling demonstrated in `esp-emu` on the S31 model. Gate: only continue to Route C if the goal explicitly requires a non-Linux Mach kernel and P3 met its numbers. |
| **P4 — Stretch, pick one** | 6–10 wks | (A) Previous-derived emulator boots NeXTSTEP 3.3 on S31 (SD disk, LCD, USB HID, GbE); or (D2+) GNUstep AppKit on S31 via `NSDPSContext`; or Type 1 font engine + `charpath`. | Boot-to-Workspace-Manager usable, or a GNUstep app window on the S31 LCD. |
| **P5 — Productisation** (if pursued) | 9–15 mo | Route C kernel (or hardened Route B): writable SD root, Wi-Fi/BT, FPU-enabled build, FPU context in kernel, power management, secure boot, OTA. | Ship criteria (TBD in a follow-up PRD). |

**Bottom line:** a credible **Mach-API + DPS-compatible demo on real ESP32-S31 hardware is a 3–4 month, 2-engineer project** (P0–P2). A genuine Mach-subset kernel with product quality is a different order of magnitude and needs an explicit go decision after P3.

---

## 9. Risks and mitigations

| # | Risk | Likelihood | Impact | Mitigation |
|---|---|---|---|---|
| R1 | **Legal:** NeXTSTEP source, ROMs, OS media, `.font` bundles, Adobe Type 1 fonts are not redistributable; DPS is proprietary. | Certain if Route A or copying media | High | Clean-room implementation from public documentation and the OpenStep specification; ship only own code + Linux (GPL) + URW fonts; legal review before any public demo with original media; Route A stays private. |
| R2 | **Spec creep in the interpreter** (PostScript is huge). | High | High | Scope to the measured operator profile (§7.1); golden-image corpus; reject Level 2/3 until needed; bitmap-strike fonts first. |
| R3 | **Linux display / USB / FPU gaps** (preview-quality port; display drivers promised "next"; FPU off). | Medium–High | High | P0 brings up the panel with a hard checkpoint; fallback Route D (ESP-IDF drivers) for the display engine; FPU: fixed-point rasteriser + soft-float PS reals first, kernel F support later; keep the GrieferPig tree as an alternative (Wi-Fi/BT already working). |
| R4 | **Memory too tight on 16 MB PSRAM.** | Medium | Medium | Ship on 32 MB PSRAM variant; 16 MB budget (§7.4) as engineering constraint; per-window backing store on demand; single-buffer option; memory accounting tests in CI. |
| R5 | **PSRAM / D-cache bandwidth kills full-screen redraw.** | High if ignored | Medium | Partial updates via damage regions; PPA/2D-DMA; row-buffer streaming; glyph cache in SRAM; never full-frame redraw on input. |
| R6 | **No true Mach kernel in Route B** — reviewers/clients expect a kernel; "Mach shim" seen as not a port. | Medium | Medium | Be explicit in framing (this doc); P3 spike produces real numbers to decide Route C; keep the `libmach` boundary clean so swapping the substrate is a defined project. |
| R7 | **Driver burden in Route C** (LCD, USB HID, SD, GbE, Wi-Fi blob). | High | High | Route C scope limited initially to DPS demo with LCD + SD + UART; Wi-Fi/BT out of scope; boot via OpenSBI and reuse ROM cache routines; borrow SBI services. |
| R8 | **Emulator route too slow / Previous port effort underestimated.** | High | Medium (stretch only) | 2-week speed spike on host before any S31 port; treat as demo; JIT only if numbers justify. |
| R9 | **Toolchain / ABI:** `ilp32f` vs soft-float, musl multilib, GNUstep/libobjc2 not proven on RV32. | Medium | Medium | Native C first; avoid `double`; keep `libdps` pure C; GNUstep only after MVP. |
| R10 | **Server-side PostScript is an attack surface.** | Medium | High | §7.7: no file/net ops, per-context quotas, unprivileged process, fuzz the interpreter (libFuzzer on host build), CI in `esp-emu`. |
| R11 | **Hardware availability / preliminary datasheet**; modules not pin-compatible with S3. | Low–Medium | Low | Buy WROOM-1 N16R32V modules and a Function-CoreBoard-1 early; validate against `esp-emu`; track datasheet revisions. |

---

## 10. Open questions (decision log)

| Ref | Question | Why it matters | Default if unanswered |
|---|---|---|---|
| **Q-01** | Is the goal **D1** (run original NeXTSTEP 3.3), **D2** (source-compatible re-host), or **D3/D4** (NeXT-flavoured / DPS engine)? | Determines route: A only for D1; B/C for D2; D for D4. | **D2**. |
| **Q-02** | Is a **Linux dependency acceptable** in the shipped system? | Route B vs Route D/C; boot time, memory, footprint. | Yes (Route B); revisit after P3. |
| **Q-03** | Is AppKit/GNUstep compatibility required, or is the **DPS C client library** enough? | GNUstep on RV32/musl/16 MB is an unproven multi-month port; DPS C API is the NeXT-native core. | DPS C API first; AppKit optional stretch (P4). |
| **Q-04** | Which **panel/board** is the reference? 800×480 RGB565 (Waveshare / Korvo) or something larger? | Framebuffer budget, PPA bandwidth, LCD bring-up. | 800×480 RGB565, 32 MB PSRAM WROOM-1 N16R32V on Function-CoreBoard-1 for I/O tests. |
| **Q-05** | 16 MB or 32 MB PSRAM floor? | Memory budget cliff. | Build on 32 MB, must fit 16 MB with ≥ 1 MB headroom. |
| **Q-06** | Do we need **Wi-Fi/BT** in the MVP, or is wired Ethernet/USB enough? | Official Linux Wi-Fi is "next"; community tree works but diverges from Espressif. | Wired/USB only for MVP. |
| **Q-07** | Licence of produced code (GPL-2.0 for Linux/Routes B/D, BSD/MIT for own kernel)? | Linking with GPL Linux, reusing XNU (APSL) or GNU Mach (GPL) code. | Own code MIT/Apache-2.0; Linux stays GPL; no NeXT-proprietary code. |
| **Q-08** | What is the **demo acceptance** (fps, operators, memory, boot time)? | Gates in §8 are proposals. | As written in P1 exit criteria. |
| **Q-09** | Is a public demo with **original NeXTSTEP media** (Route A) wanted? | Legal exposure. | No public distribution; private research only. |

---

## 11. Addendum v1.1 — Replacing DPS: SVG, Haiku/HVIF and a command-stream vector server

**Question raised (2026-12-29):** *"Ok about DPS, could be existing SVG instead, or even using rebuild from Haiku (BeOS) vector based icon."*

**Short answer: yes — and it is the better plan.** DPS is the half of the brief with no reusable code, the highest schedule risk and the worst security model (the server interprets code sent by clients). Replacing it with **typed vector drawing commands + an existing renderer (ThorVG) + SVG/HVIF assets** removes the interpreter from the critical path and keeps everything that makes NeXTSTEP a NeXTSTEP-shaped system (Mach ports, client/server display, one server task owning windows, events and rasterisation). What is lost is PostScript programmability — not window-server architecture.

### 11.1 The four graphics-layer options, side by side

| Option | What it gives | What it does **not** give | Verdict |
|---|---|---|---|
| **DPS (v1 plan, §7)** | Exact NeXTSTEP model: one PostScript VM per context, client sends programs, server-side drawing. | Nothing exists to reuse. Must build scanner, objects, GC, procedures, dicts, imaging model, fonts, error handling, and live with untrusted code execution in the server. | **Drop as primary.** Keep only a thin `PS*` client shim if API familiarity is wanted. |
| **SVG + existing renderer (ThorVG et al.)** | Mature vector rendering: anti-aliased fills/strokes, gradients, transforms, images, text hooks; MIT licence; tooling (Inkscape, Figma, editors); **already demoed on ESP32-S31**. | SVG is a *document* format, not a display protocol: no windows, input, focus, damage tracking, IPC or incremental updates. XML parsing and geometry rebuilds cost real milliseconds on S31. | **Adopt** as renderer + authoring/asset format. Wrap it in a real window server. |
| **Haiku `app_server` (BeOS model)** | Living proof of a typed-command 2D vector server: BView calls → command stream over ports → `ServerWindow`/`View` → AGG `Painter`; no interpreter, deterministic, safe. | Full Haiku needs the Haiku kernel and kits; its RISC-V port is `riscv64` only and early, no RV32. `app_server` is entangled with `BApplication`/`BMessage`. Porting Haiku is not a shortcut. | **Borrow the architecture**, not the codebase. |
| **Haiku HVIF + `libicon`** | Compact binary vector *icon* format (a few hundred bytes), styles/linear+radial gradients, transformers, **level-of-detail** (shapes shown only above/below a size), designed for fast rendering; MIT `libicon` parser/renderer. | Icons, not general graphics or text; authoring tools are Haiku-centric (Icon-O-Matic); `libicon`'s renderer is AGG-based (extra dependency if used standalone). | **Adopt HVIF as the icon/asset format**; parse to ThorVG shapes (or port the parser + a small renderer). |

### 11.2 Why "just use SVG" is half the answer — the window server still exists

SVG is a retained, declarative scene description. A desktop needs mutable, interactive, multi-client state that SVG does not describe: per-window scenes, damage/invalidate regions, clipping, z-order, focus, pointer/keyboard routing, cursors, backing store, IPC and fault isolation. The v1.1 architecture therefore splits cleanly:

```
┌───────────────────────────────────────────────────────────────────┐
│ Clients: libdraw (BView-like C API)  •  optional libdps PS* shim   │
│   • scene = SVG picture (id) or HVIF icon (id) or primitives       │
└──────────────▲────────────────────────────────────────────────────┘
               │ typed vector commands + out-of-line data, over libmach ports
               │ (DRAW_PATH, FILL, STROKE, CLIP, GSET, DRAW_PICTURE, DRAW_TEXT, DAMAGE, FLUSH)
┌──────────────▼────────────────────────────────────────────────────┐
│ Window Server ("wsd", one process / later one Mach task)          │
│   • per-window scene graph (ThorVG Scene/Picture) + damage regions │
│   • window manager, input router, focus, cursor, font strikes      │
│   • picture/glyph cache: SVG scenes precompiled or loaded once;    │
│     HVIF icons converted to ThorVG shapes once, reused             │
│   • render: ThorVG SW rasteriser → ARGB8888 strip/tile → PPA       │
│     (ARGB8888→RGB565) → RGB565 framebuffer in PSRAM → LCD          │
│     or 2D-DMA for solid rect/blit fast paths                        │
└──────────────▲────────────────────────────────────────────────────┘
               │ Route B: Linux 6.18 RV32 (Sv32, SMP, fbdev, USB, SD, net)
               │ Route C: Mach-subset kernel
               └──────────────────────────────────────────────────────
```

**Key distinction from v1:** the client sends **data** (paths, transforms, picture references), never executable code. The server has a fixed, small operator set; a client cannot loop, recurse, allocate without bound or define procedures. Safety moves from "sandbox an interpreter" to "validate parsers and message lengths".

### 11.3 Prior art on the exact chip — ThorVG on ESP32-S31

`huming2207/tvg-esp-simd` (with the `esp-thorvg` submodule) runs **ThorVG on the ESP32-S31 under ESP-IDF v6.1 preview**, FreeRTOS, one task pinned to core 1 (only core 1 has PIE), ThorVG threading off, CPU 320 MHz, code XIP from PSRAM:

```
ThorVG (core 1) ──> ARGB8888 canvas (internal RAM) ──> PPA: ARGB8888 → RGB565 (16-line strips, 2 buffers) ──> SPI 40 MHz ──> NV3007 LCD, 428×142
```

Measured on real hardware (steady state; `draw` = `canvas->draw()` + `sync()`):

| Scene | draw, scalar | draw, PIEv2 SIMD | Speed-up | fps (SIMD) | Note |
|---|---|---|---|---|---|
| bubbles — 40 translucent circles | ~11.0 ms | ~8.3 ms | 1.3× | 23.8 | `update` ~10 ms |
| bars — 24 translucent bars + band | ~3.6 ms | ~2.15 ms | 1.7× | 38.6 | `update` ~0.23 ms |
| tigers — 3 rotating SVG copies | ~18.3 ms | ~17.1 ms | 1.07× | 4.0 | **`update` ~208 ms**; flush fixed 23.5 ms |

**What this proves, and what it teaches:**

1. **The renderer is not a research risk.** ThorVG (MIT; core build from ≈170 KB; SVG Tiny 1.12 interpreter + Lottie; own software rasteriser; C/C++ API; no dependencies) is already compiling and drawing on the S31.
2. **`update` (geometry rebuild) is the cost, not `draw`.** A changed transform on a loaded SVG re-processes every path; three rotating tigers cost ~208 ms/frame in update. → **Precompile or cache scene geometry**, prefer cheap transform/matrix changes over re-parsing/re-stroking SVG, and never parse XML in the frame loop. Use SVG as the build-time authoring format; keep runtime SVG loading out of the hot path (optional feature, host- or load-once).
3. **PIEv2 SIMD is a modest win (1.1–1.7×)** limited to solid fills and translucent runs; the scalar C path is viable. Keep raster code portable; do not depend on PIE intrinsics for correctness. (Only core 1 has PIE; the window server task should pin to it.)
4. **Display bandwidth was the real bottleneck in that demo:** flush was a fixed 23.5 ms on a 40 MHz SPI panel. On the S31 target use **parallel RGB LCD + PPA + 2D-DMA + double-buffered strips/tiles** — not SPI — to overlap render and scan-out.
5. **Memory shape:** ThorVG's PIE path is ARGB8888 (4 B/px). A full 800×480 canvas is 1.5 MB; the demo avoided that by rendering *strips* (16 lines × 428 px × 4 B ≈ 27 KB × 2 buffers) and PPA-converting to RGB565. On 800×480: 16-line ARGB8888 strip = 51.2 KB, ×2 = 102 KB, PPA → RGB565 strips into a 750 KB framebuffer. **Plan strip/tile rendering, not a full-screen ARGB canvas.**
6. **Under Linux** ThorVG is a normal C++ library, but the ESP-IDF demo's PPA/panel plumbing does not exist there yet: fbdev/DRM panel bring-up and a PPA path (or software conversion) are new work — P0/P1 items, not assumptions.

### 11.4 What is worth taking from Haiku (BeOS), and what is not

Haiku is MIT-licensed and is the closest living relative of NeXTSTEP's display architecture — a server-side 2D vector window server, but with **typed drawing commands** instead of PostScript.

**Worth borrowing / rebuilding:**

- **The `app_server` architecture (§11.2).** In Haiku a `BView` sends drawing commands through its `BWindow` to a server-side `View` inside a `ServerWindow` over ports (`PortLink`/`BMessage`-style messaging); the server owns windows, clipping and input and rasterises via the `Painter` class built on **AGG**. That is "DPS without an interpreter": predictable memory, no server-side code execution, and a command stream that maps naturally to Mach messages. Our `libdraw` should be a small C API in that spirit (`MovePenTo`, `StrokeLine`, `FillRect`, `DrawString`, `DrawPicture`, `PushState`/`PopState`), or PS*-named if compatibility matters more.
- **HVIF (Haiku Vector Icon Format, Stephan Aßmus, 2006).** A binary vector icon format engineered for tiny files and fast rendering: styles (solid, linear/radial gradient, 1/2/4/8-bit), path shapes, transformers, and **level-of-detail** rules (some shapes only rendered above or below a given size). It avoids XML, CSS, text and filters entirely — a very good fit for S31 flash/PSRAM and PPA display lists. Haiku's `libicon` (`src/libs/icon`: `flat_icon`, `shape`, `style`, `transformer`, `Icon`, `IconRenderer`) is MIT and self-contained apart from AGG; independent parsers exist in other languages (e.g. `azul_core::hvif` in Rust, HVIFViewer, fpGUI), showing the format is tractable to re-implement.
- **Adoption pattern:** parse HVIF → build a **ThorVG `Picture`/`Scene`** once → cache the flattened geometry; reuse one rasteriser (ThorVG) for everything. Porting `libicon`'s AGG renderer is the alternative but would add a second rasteriser and AGG's own licence terms; not recommended for v1.

**Not worth borrowing:**

- **Haiku itself.** The kernel and kits are not a path to RV32: Haiku's RISC-V work is `riscv64` only and early (its port status page has described the RISC-V state as early/bootloader-stage historically), and `app_server` is coupled to `BApplication`/`BMessage`/`BLooper`. Extracting it is more work than writing the small command stream above.
- **Haiku Interface Kit / `BView` source compatibility.** Nice-to-have later, not a v1 goal.
- **HVIF tooling assumption.** HVIF authoring is Haiku-centric (Icon-O-Matic, WonderBrush). Budget either a Haiku VM for authoring, an **SVG→HVIF** (or SVG→same scene cache) build-time converter, or limit HVIF use to an icon set (imported/curated) while app artwork stays SVG.

### 11.5 Recommended graphics stack: "DPS without PostScript"

| Component | Choice | Notes |
|---|---|---|
| **Client API** | `libdraw` — typed C API: gstate stack, path builder, fill/stroke, clip, pictures, text, blit, damage, event read | Model: Haiku `BView` command semantics × NeXT `PS*` naming where it helps. Small enough to fit in a few tens of KB. |
| **Transport** | Typed binary commands over **`libmach` ports** (§7.6), out-of-line memory for glyph/bitmap payloads, batched until `FLUSH`, a synchronous ack | Same Mach-personality boundary as v1: swapping `libmach` for the Route C kernel changes no client code. |
| **Window server (`wsd`)** | Per-window ThorVG `Scene`/`Picture`; damage regions; z-order; input/focus/cursor; font strikes; picture & glyph caches | Renders only damaged tiles/strips; one server process (later one Mach task). |
| **Renderer** | **ThorVG** (SW rasteriser, PIEv2 SIMD where available) → ARGB8888 strips → **PPA** → RGB565 framebuffer → parallel RGB LCD; **2D-DMA** for solid rects/blits | Fallback: scalar ThorVG; fallback display: software conversion. |
| **Authoring assets** | **SVG** (precompiled to ThorVG scene caches or loaded once; dynamic runtime SVG deferred); **HVIF** for icons; bitmap/outline glyph strikes | Build-time pipeline on host; no XML parsing in the frame loop. |
| **Text** | Pre-rasterised glyph strikes for v1; ThorVG text API or SVG glyph outlines later | Same conclusion as the DPS font plan (§7.2) — the font problem is independent of the interpreter. |
| **Optional DPS shim** | `libdps` mapping documented `PS*` calls (`PSmoveto`, `PSlineto`, `PSrectfill`, `PSsetgray`, `PSshow`, `DPSContextCreate`, `DPSWritePostScript` for single-operator strings) onto `libdraw` | Source-level familiarity for simple hand-written DPS clients. **No PostScript language**: no dicts/procedures/loops/GC; arbitrary DPS programs fail by design. |
| **Explicitly dropped** | PostScript interpreter, server-side PostScript programmability, DPS binary stream compatibility, Type 1 rasteriser | — |

**What this does to D2 ("source-compatible re-host"):** Mach IPC/VM APIs stay as specified. On the graphics side, "compatibility" now means the `PS*` client-library surface for straight-line drawing code (enough for typical AppKit-style drawing sequences and simple DPS clients), not the DPS language. If full PostScript compatibility is a hard requirement, it lives on only via Route A (emulated NeXTSTEP) — that is a Q-01 scope decision, not an engineering blocker.

### 11.6 What changes in the discovery

| Item | v1 (DPS) | v1.1 (vector command stream) |
|---|---|---|
| P0 spike | Host prototype of a DPS subset interpreter | (a) ThorVG baseline at **800×480** on host and S31 (ESP-IDF demo + Linux build); (b) HVIF spike: parse and convert sample icons, measure bytes/render/frame cost; (c) panel/PPA bring-up unchanged |
| P1 duration | 5–8 weeks | **3–5 weeks** (renderer exists) |
| P1 deliverables | `dpsd` interpreter + `libdps` + demo | `wsd` + `libdraw` + ThorVG + SVG scene caches + HVIF icon pipeline + demo window (NeXT-ish chrome, content drawn via `libdraw`) + golden-image CI in `esp-emu` |
| P1 exit criteria | 40+ PostScript operators, 0 diffs, ≥ 15 fps damaged-region updates | Vector window with SVG chrome + HVIF icons at 800×480; text via 3 font families; mouse/keyboard routed; drag/scroll ≥ 15–30 fps on damaged tiles; 1 h soak; fits 16 MB PSRAM (strip rendering) with ≥ 1 MB headroom; malformed SVG/HVIF fuzz corpus rejected cleanly |
| Total MVP (P0–P2) | ~3–4 months | **~8–12 weeks** with 2 engineers |
| Risks removed / reduced | R2 (interpreter spec creep), R10 (server-side PostScript attack surface) | largely eliminated |
| New risks | — | **R12** SVG/HVIF parser robustness + code size; **R13** ThorVG `update` geometry cost on dynamic content (cache scenes, mutate transforms only); **R14** ThorVG-on-Linux display path + ARGB8888 strip memory + PPA plumbing; **R15** HVIF authoring tooling (SVG→HVIF converter or curated icon set) |
| Memory note | Interpreter + PostScript VMs ≈ 0.5–1 MB | ThorVG code + caches (measure; core ≈170 KB baseline) + strips (~0.1 MB) + framebuffer (0.75 MB) ≈ same or lower; full-screen ARGB canvas (1.5 MB) avoided by strip rendering |

**Revised recommendation:** Route B stays the primary (Linux 6.18 RV32 + Mach personality), **with the §11.5 graphics stack replacing the §7 DPS interpreter**; Route C stays the gated fidelity track; Route A remains the only way to run unmodified NeXTSTEP/DPS software and stays a private demo.

### 11.7 New open questions

| Ref | Question | Why it matters | Default if unanswered |
|---|---|---|---|
| **Q-10** | Replace DPS outright, or ship the `PS*` client shim? | Shim costs ~1–2 weeks and keeps straight-line DPS client code source-compatible; no language compatibility either way. | Build the command stream first; add the shim only if a concrete client needs it. |
| **Q-11** | Asset mix: SVG only, HVIF only, or SVG authoring + HVIF icons? | Two parsers vs one; HVIF authoring tooling. | SVG authoring/precompiled scenes + HVIF icons (curated set, SVG→HVIF converter later). |
| **Q-12** | Renderer: ThorVG, Haiku Painter/AGG, or own rasteriser? | Prior art on S31 and MIT licence favour ThorVG; AGG adds a second rasteriser and licence review. | **ThorVG**. |
| **Q-13** | Runtime SVG loading needed (untrusted/user content) or build-time precompiled scenes only? | Parsing cost, attack surface, `update` millisecond budget. | Precompiled/cached scenes in v1; runtime SVG as a load-once feature behind a flag. |
| **Q-14** | Does "DPS compatibility" require PostScript *language* or only the `PS*` drawing API? | PostScript language = write an interpreter (v1 plan); `PS*` API = thin shim. | `PS*` API only; language compatibility = Route A. |

### 11.8 Addendum sources

- ThorVG repository — https://github.com/thorvg/thorvg (README: core build from ≈170 KB; SVG Tiny 1.12 interpreter; MIT); https://www.thorvg.org/about.
- "ThorVG + ESP32-S31 PIEv2 SIMD demo" — https://github.com/huming2207/tvg-esp-simd (with `esp-thorvg` submodule; architecture, scene results, timings, strip/PPA pipeline, core-1 PIE constraint).
- Haiku `libicon` / HVIF — https://github.com/haiku/haiku/tree/master/src/libs/icon (`Icon`, `IconRenderer`, `flat_icon`, `shape`, `style`, `transformer`); Icon-O-Matic user guide — https://www.haiku-os.org/docs/userguide/en/applications/icon-o-matic.html; "Icon Facts" (2006) — https://haiku-os.org/news/2006-11-06_icon_facts; OSNews "500 byte images: the Haiku Vector Icon Format" — https://www.osnews.com/story/29382/500-byte-images-the-haiku-vector-icon-format/ (quotes and LOD discussion).
- Haiku `app_server` / Painter / AGG — "Painter and How AGG Works" — http://haiku-os.org/documents/dev/painter_and_how_agg_works; "How to transform the app_server code to use compositing" — https://discuss.haiku-os.org/t/how-to-transform-the-app-server-code-to-use-compositing-haiku-project/9230 (server-side `View` receives drawing commands from `BView` via `BWindow`).
- Haiku RISC-V status — https://haiku-os.org/guides/building/compiling-riscv64 (riscv64 only, early); https://haiku-os.org/guides/building/port_status.
- Independent HVIF re-implementations — `azul_core::hvif` (Rust, https://azul.rs), `jmairboeck/HVIFViewer`, fpGUI HVIF support (https://github.com/graemeg/fpGUI/discussions/182).
- Alternatives surveyed (not chosen): NanoSVG, PlutoSVG/PlutoVG, LVGL vector/ThorVG integration, Skia.

---

## 12. Sources

**ESP32-S31**
- Espressif product page — https://www.espressif.com/en/products/socs/esp32-s31 (read 2026-12-29).
- ESP32-S31 Developer Platform — https://esp32-s31.espressif.com/en (dev boards, product table, community projects incl. Linux ports, NuttX, PPA/PPA SIMD demo, Waveshare panel).
- ESP32-S31 Series Datasheet (preliminary) — https://documentation.espressif.com/esp32-s31_datasheet_en.html (RV32IMAFC, L1 caches 32 KB I/core + 64 KB D shared, Sv32, memory map, peripherals).
- "Linux on a Microcontroller: The ESP32-S31", Espressif Developer Portal, 2026-12-10 — https://developer.espressif.com/blog/2026/12/linux-on-esp32-s31/ (boot chain, memory budget, CoreMark in PSRAM, XIP, FPU not used, CLIC, SBI cache calls).
- Espressif Linux branches: `espressif/linux` (`integration/v6.18-esp32s31`), `espressif/opensbi` (`integration/v1.6-esp32s31`), `espressif/u-boot` (`integration/v2024.07-esp32s31`), `espressif/esp-buildroot-external` (`buildroot/v2025.02-esp32s31`), `espressif/esp-linux-bsp`, `espressif/esp-linux-examples`, `espressif/esp-emulator`.
- Independent ports: `GrieferPig/esp32-s31-p4-linux` — https://github.com/GrieferPig/esp32-s31-p4-linux (Sv32 stable, Wi-Fi/BT via BTstack, display/PPA/JPEG experimental, "MMU-flavoured MMU" note for P4); `annoyedmilk/esp32-s31-linux`; `78/nuttx-esp32s31`.
- Secondary summary: "ESP32-S31 Complete Guide", esp32tutorials.com (specs table, FPU/Sv32, dev boards, IDF 6.1.1, Arduino 4.0.0).

**NeXTSTEP / Mach / Display PostScript**
- NeXTSTEP 3.3 Developer Documentation — Display PostScript (Client Library functions, types) — https://nextop.de/NeXTstep_3.3_Developer_Documentation/GeneralRef/05_DisplayPS/IntroDisplayPS.htmld and .../ClientLibFunctions/ClientLibFunctions.htmld.
- OpenStep specification: `NSDPSContext` — https://gnustep.github.io/resources/OpenStepSpec/DisplayPostScript/Classes/NSDPSContext.html.
- NeXTSTEP Concepts / Technical Review — Window Server embeds the Display PostScript interpreter; all screen/print drawing goes through it (P. Lynch, NeXTSTEP Technical Review; NeXTSTEP 3.0 book ch. 9 "Mach and the Window Server").
- Wikipedia, "Display PostScript" (retired March 2001, replaced by Quartz) — https://en.wikipedia.org/wiki/Display_postscript ; Display PostScript history — https://rip.so/display-postscript.html.
- GNUstep FAQ ("DPS support is not being pursued") — https://www.gnustep.org/resources/documentation/User/gnustepfaq_1.html ; GNUstep DPS backend history thread — https://lists.gnu.org/archive/html/discuss-gnustep/2024-04/msg00031.html ; X11 DPS obsoleted — https://xorg.freedesktop.org/archive/X11R6.7.0/PDF/dps.pdf.
- XNU / Mach heritage: Apple open-source XNU (`osfmk/`, APSL); Gunkies "NeXTSTEP" (XNU is the descendant of NeXTSTEP's Mach) — https://gunkies.org/wiki/NeXTSTEP ; Wikipedia XNU.
- Previous emulator (68030/68040 + MMUs + FPU, boots NeXTSTEP) — http://previous.alternative-system.com/ ; https://gunkies.org/wiki/Previous ; bare-metal on Raspberry Pi: `jhonnaker1/bmnext` — https://github.com/jhonnaker1/bmnext.
- f9 RISC-V microkernel port on ESP32-C3 (prior art, not Mach) — https://codeberg.org/michaelengel/f9-riscv.

---

## Appendix A — S31 board vs a NeXTstation at a glance

| | ESP32-S31 Function-CoreBoard-1 (2026) | NeXTstation Turbo Color (1993) |
|---|---|---|
| SoC / CPU | ESP32-S31-WROOM-3, 2 × RV32IMAFC @ 320 MHz, F FPU, Sv32 MMU | 68040 @ 33 MHz, integrated MMU + FPU |
| RAM | 16 MB PSRAM (in-package; 32 MB variant exists) + 512 KB SRAM | 16–32 MB |
| Code storage | 16 MB flash (XIP); SD card | SCSI HDD 100 MB–1 GB |
| Display | 4.3" 800×480 RGB565 LCD (Waveshare board: 800×480, touch) | 1120×832, 24-bit colour (NeXTdimension) |
| Network | 1000BASE-T MAC + PHY on board | 10 Mbit Ethernet |
| USB | USB 2.0 HS OTG host, USB Serial/JTAG | NeXT keyboard/mouse ports |
| Audio | ES8311 codec + mic + 3 W speaker (CoreBoard) | mono sound output, DSP |
| Boot chain | ROM → SPL → OpenSBI → U-Boot → Linux 6.18 XIP | ROM → Mach 2.5 kernel (from disk) |
| Entry price | ≈ US$4.5 SoC; modules/boards above that | ≈ US$4,600 (1990 dollars) |

## Appendix B — glossary

- **Sv32** — RISC-V 32-bit virtual memory scheme: 32-bit virtual addresses, two-level page tables, 4 KB pages and 4 MB megapages, per-hart.
- **CLIC** — Core Local Interrupt Controller (RISC-V); the S31 puts an interrupt matrix in front of it.
- **SBI / OpenSBI** — Supervisor Binary Interface; M-mode firmware providing S-mode kernels with timer/IPI, cache-maintenance and hart-state services.
- **XIP** — execute in place: code runs directly from the flash cache window (`0x40000000`) instead of being copied to RAM.
- **PPA** — Espressif's Pixel Processing Accelerator (2D scale/rotate/blend); **2D-DMA**: DMA engine for rectangle copies/fills.
- **Mach port** — a kernel-protected communication endpoint with transferable rights; **DPS context** — a per-client PostScript virtual machine in the Window Server; **pswrap** — NeXT's tool generating typed C wrappers (`PS*`) from `.psw` stubs.
- **Mach-O** — NeXTSTEP's executable format (fat binaries for m68k/i386/hppa/sparc); the S31-native world uses ELF, so "source-compatible" means recompile.
- **ilp32f / rv32imafc** — 32-bit ABI using hardware single-precision float arguments in FP registers / the ISA string with F (single float) and C (compressed).


---

## Part II — Coding plan (v1)

# Coding plan — NeXS31: simplified Mach + DPS-replacement vector display server

**v1 · 2026-12-29 · Input:** `discovery.md` (v1.1, §11) · **Milestones:** M0–M5 (MVP, 12 weeks, 2 engineers) + optional M6 follow-ons
**Scope of this plan:** Route B of the discovery, graphics stack of discovery §11.5 — **RV32 Linux 6.18 host kernel, `libmach` (simplified Mach API personality), `wsd` (vector command-stream Window Server on ThorVG), `libdraw` (client library), SVG scenes + HVIF icons + bitmap-strike text.** Not in scope: bare-metal Mach kernel (Route C), emulated NeXTSTEP (Route A), PostScript interpreter, GNUstep/AppKit.

---

## 0. Ground rules (enforce in code review)

1. **No PostScript interpreter. No server-side code execution.** Clients send typed binary *data* (paths, colours, transforms, asset ids), never programs. A client cannot loop, define procedures or allocate without a bound.
2. **SVG is an asset format, not a protocol.** Scenes are loaded once and rasterised into a picture cache; **no XML parsing in the frame loop**, no dynamic transform on a live SVG path per frame (the S31 ThorVG demo measured ~208 ms `update` on rotating SVG copies).
3. **Mach ports are the only transport.** `libdraw` talks to `wsd` via `libmach` (`mach_msg`), never raw sockets — so swapping the Linux-backed `libmach` for a real kernel later (Route C) touches no client code.
4. **One rasteriser, one display path.** ThorVG (software) renders into ARGB8888 strips; the HAL converts to RGB565 and writes the framebuffer (PPA on S31, scalar on host). No second graphics stack, no direct client framebuffer access.
5. **Fixed-point / integer in hot paths; single-precision `float` only where needed. Do not use `double`** — the S31 Linux build is soft-float (`rv32imac`/`ilp32`) until kernel FPU support lands. Build with `-Wdouble-promotion -Werror=double-promotion` on target code.
6. **Every byte from a client or from an asset file is untrusted.** Decoders check lengths, offsets, counts and recursion depth; each decoder has a libFuzzer target.
7. **Portable core, thin HAL.** Everything except `src/hal/<backend>/` must build and pass tests on the host (`nexsim`). S31-specific code lives only in HAL backends and the Buildroot package.
8. **Licences:** project code MIT; ThorVG MIT (submodule); fonts OFL/Apache only (no NeXT/Adobe font files); HVIF parser written from the format description (Haiku `libicon` is MIT and may be consulted, not vendored wholesale); Linux stays GPL-2.0 as a separate component. No NeXTSTEP ROM/OS media anywhere.
9. **All generated/scratch files under `./build` and `./out`** (project rule: nothing written to `~` or system temp by our scripts).

---

## 1. Repository layout

```
NeXT/
├── discovery.md                  # v1.1 source of truth for the "why"
├── coding_plan.md                # this file
└── nexs31/                       # ← new monorepo (MIT)
    ├── README.md                 # 10-minute quickstart: make host && ./out/host/nexsim
    ├── CMakeLists.txt
    ├── docs/
    │   ├── protocol.md           # command-stream wire protocol (normative)
    │   ├── mach-subset.md        # libmach API, semantics, divergences from Mach 2.5
    │   ├── hal.md                # display/input HAL contract
    │   ├── assets.md             # SVG/HVIF/font asset pipeline + manifest format
    │   └── benchmarks.md         # recorded numbers per milestone/target
    ├── include/nexs31/
    │   ├── mach.h                # simplified Mach types + calls (C)
    │   ├── draw.h                # libdraw public API (C99)
    │   ├── protocol.h            # wire structs/opcodes, shared by libdraw + wsd
    │   ├── hvif.h                # HVIF parser API
    │   └── hal.h                 # HAL interface
    ├── src/
    │   ├── libmach/              # port.c msg.c vm.c task.c thread.c bootstrap.c server.c
    │   ├── bootstrapd/           # name registry daemon (com.nexs31.window)
    │   ├── libdraw/              # context.c gstate.c path.c text.c picture.c events.c encode.c
    │   ├── wsd/                  # main.c conn.c scene.c wm.c render.c input.c text.c assets.c cache.c
    │   ├── hvif/                 # parse.c to_tvg.cpp
    │   ├── hal/
    │   │   ├── host/             # fb_mem.c, png_dump.c (stb_image_write), input_script.c, time.c
    │   │   └── s31/              # fbdev.c, evdev.c, ppa.c (v1.5), sd.c
    │   ├── tools/
    │   │   ├── nexsim/           # host simulator: runs bootstrapd + wsd + demo client, deterministic clock
    │   │   ├── svgpack/          # host: validate SVG, pre-render default sizes → .nxs + manifest
    │   │   ├── hvifinfo/         # host: parse/inspect HVIF; optional hvif→PPM for tests
    │   │   ├── fontgen/          # host: TTF/OTF → .nxfont strikes (stb_truetype / FreeType)
    │   │   └── fuzz/             # libFuzzer targets: protocol, hvif, nxfont, command replay
    │   ├── shim/libdps/          # M6 optional: PS* C calls → libdraw
    │   └── demos/
    │       ├── hello.c           # 1 window, shapes, text, 2 HVIF icons
    │       └── files.c           # NeXT-ish mini desktop: SVG chrome, HVIF icons, scroll list
    ├── assets/
    │   ├── svg/                  # app chrome authored as SVG (source)
    │   ├── hvif/                 # curated HVIF icons (source, licences recorded)
    │   └── manifest.json         # logical name → asset id (32-bit FNV-1a) → file/kind
    ├── third_party/thorvg/       # git submodule, pinned tag; built by scripts/build_thorvg.*
    ├── scripts/
    │   ├── build_thorvg.sh       # meson: host + riscv64-esp-linux-musl multilib cross file
    │   ├── build_host.sh         # cmake host build + ctest
    │   ├── build_s31.sh          # cross-build nexs31 binaries (static)
    │   ├── run_host.sh           # nexsim scenario runner
    │   ├── build_image.sh        # Buildroot image with buildroot-external/
    │   ├── run_emu.sh            # esp-emu scripted boot + markers
    │   └── ci.sh                 # host tests + fuzz-smoke + emu test
    ├── buildroot-external/       # BR2_EXTERNAL: package/nexs31, board/espressif/esp32s31, defconfig
    └── tests/
        ├── unit/                 # C tests (ctest): libmach, protocol, hvif, font, damage
        ├── integration/          # nexsim scenarios: .scn script → expected frame(s)
        ├── golden/               # expected ARGB/RGB565 frames (host exact; S31 tolerance ±1 LSB)
        └── fuzz/corpus/          # seed inputs from demos/assets
```

**Build system:** CMake ≥ 3.20 for `nexs31` (host + cross), Meson only inside `third_party/thorvg` via `scripts/build_thorvg.sh` (script invokes it, installs `libthorvg.a` + headers into `out/<target>/thorvg`). One toolchain file `cmake/riscv32-esp-linux.cmake` (`-march=rv32imac -mabi=ilp32`, musl multilib from the Espressif/Buildroot toolchain; `rv32imafc`/`ilp32f` variant behind a flag for when kernel FPU support lands).

**Top-level targets:** `make host` (= `scripts/build_host.sh`: build + `ctest` on host), `make sim SCENARIO=hello` (= `run_host.sh`), `make s31` (= `build_s31.sh`), `make image` (= `build_image.sh`), `make emu-test` (= `run_emu.sh`), `make fuzz-smoke`, `make ci`.

---

## 2. Milestones at a glance

Two engineers: **Eng A — systems** (toolchain, Linux image, HAL, `libmach`, bootstrap, CI/emu) · **Eng B — graphics** (protocol, `libdraw`, `wsd`, ThorVG, HVIF, text, asset tools). Both review each other's code. Durations assume full-time, no procurement delays.

| Milestone | Weeks | Theme | Gate / definition of done |
|---|---|---|---|
| **M0** | 1–2.5 | Foundations, host simulator, S31 Linux + panel + ThorVG spikes | `nexsim` renders a solid frame on host; S31 image boots from Buildroot with our init; **panel shows fb and ThorVG draws on S31**; visible-failure plan recorded |
| **M1** | 2–4.5 | `libmach` + `bootstrapd` | Multi-process port/message/VM test suite green on host **and** S31 Linux; latency/throughput recorded |
| **M2** | 3–7 | Protocol, `libdraw`, `wsd` core, host simulator | `hello` demo: host golden images exact; **same binary cross-compiled draws a window on the S31 LCD**; mouse/keyboard events routed; decoders pass fuzz smoke |
| **M3** | 5–8 | Assets: SVG scenes, HVIF icons, text, caches, performance | `files` demo at 800×480 on host: ≥ 30 fps drag/scroll on damaged tiles; fits 16 MB PSRAM budget on S31; golden images for 3 scenarios |
| **M4** | 7–10 | Mach-hardened integration, quota/robustness, docs | All `libdraw` traffic via `mach_msg`; 1 h soak + 24 h fuzz clean; memory headroom ≥ 1.5 MB; API/protocol docs complete |
| **M5** | 10–12 | Buildroot package, `esp-emu` CI, release | `make ci` green from clean checkout (host tests + fuzz smoke + emu scripted demo with markers); quickstart works on a real board and in `esp-emu` |
| **M6** | after | Optional: `libdps` PS* shim, PIEv2 SIMD hooks on Linux, runtime SVG flag, Route C spike, GNUstep adapter | each is its own small plan; not on the MVP critical path |

**Total MVP: 12 weeks elapsed, 2 engineers (~24 person-weeks).** If Linux panel bring-up fails at M0, Route D fallback (same `wsd`/`libdraw`/`libmach`, ESP-IDF HAL instead of Linux HAL) is a 1-week re-plan, not a restart — that is why the HAL boundary is rule 7.

---

## 3. M0 — Foundations & gates (weeks 1–2.5)

| ID | Task | Est. | Owner | Deliverable / DoD |
|---|---|---|---|---|
| M0.1 | Monorepo scaffold: CMake, header layout, `hal.h`, stub targets, clang-format, `.gitignore`, CI stub | 1 d | A | `make host` builds stubs; warnings-as-errors on |
| M0.2 | Host HAL + `nexsim` skeleton: in-memory RGB565 fb (800×480), virtual clock, PPM/PNG dump, scripted input file parser | 2 d | A | `nexsim` runs a null client, emits a solid colour frame + passes golden test |
| M0.3 | Pin ThorVG submodule; build host static lib (SW engine, SVG loader, threads off, RTTI/exceptions off as supported); CMake import target | 1.5 d | B | `thorvg_bench_host`: render an SVG at 800×480, print `load/update/draw` ms |
| M0.4 | S31 Linux image: clone `espressif/linux` (`integration/v6.18-esp32s31`), Buildroot external, build `s31_full_flash.bin`; flash real board; run in `esp-emu` | 3 d | A | Board boots to shell; `esp-emu --chip esp32s31 --firmware … --psram-size 16M` boots the same image; free-memory + time baselines in `docs/benchmarks.md` |
| M0.5 | Panel + framebuffer spike: RGB565 parallel LCD timing/DTS, `/dev/fb0` (or minimal fbdev/DRM driver), draw colour bars from a test program | 3 d | A | Panel shows bars; `fbdev` HAL `present()` works for a rect. **Gate G0** |
| M0.6 | ThorVG on S31 spike: (a) reproduce/measure `huming2207/tvg-esp-simd` pipeline concept under ESP-IDF on a SPI panel if Linux panel path is late; (b) cross-build ThorVG for `riscv32` musl and render 800×480 strips under Linux; (c) record scalar vs PIE numbers | 3 d | B | `docs/benchmarks.md#thorvg-s31`: `load/update/draw/convert` ms for bubbles/bars/tiger at 800×480 (strip mode). **Gate G0** |
| M0.7 | HVIF spike: fetch format notes + sample icons; parse `flat_icon` header/styles/paths for 3 icons; dump bounding boxes | 1.5 d | B | `hvifinfo` prints icon name/style count/path count; no rendering yet |
| M0.8 | Toolchain/FPU check: confirm musl multilib `rv32imac` vs `rv32imafc`; attempt F-extension user-space build on S31 (does Linux trap FPU?) | 1 d | A | Written note in `docs/benchmarks.md`; default `rv32imac` |

**Gate G0 (end of week 2.5):** panel shows framebuffer on S31 **and** ThorVG renders the 800×480 strip benchmark on S31 (Linux or ESP-IDF) with numbers. If ThorVG cannot be built/run for RV32 musl: fallback to NanoSVG/own rasteriser is evaluated for 3 days before M2 starts (risk R‑build).

**First 10 working days, concretely:**
- Day 1: repo + CMake + headers (A), ThorVG submodule build script (B).
- Day 2–3: host HAL + `nexsim` frame dump (A); ThorVG host bench + SVG assets (2–3 NeXT-ish window chrome SVGs authored in Inkscape/Figma) (B).
- Day 3–5: Buildroot image build + boot on board/emu (A); HVIF parser reading header + styles (B).
- Day 6–8: fbdev HAL panel bring-up (A); HVIF path/transform decode (B).
- Day 8–10: ThorVG cross-build + strip bench on S31 (A+B); G0 review, freeze ADRs (§9), start M1.

---

## 4. M1 — `libmach` + `bootstrapd` (weeks 2–4.5)

Goal: a small, honest, well-tested Mach 2.5-shaped IPC + VM subset over Linux. **Source-inspired API, not ABI-compatible with NeXTSTEP/XNU.**

### 4.1 API surface (v1, `include/nexs31/mach.h`)

```c
typedef uint32_t mach_port_t;           /* index+generation in per-process table */
typedef int      kern_return_t;         /* KERN_SUCCESS=0; KERN_INVALID_ARGUMENT, ... */
#define MACH_PORT_NULL 0

/* ports & rights */
kern_return_t mach_port_allocate(task_t task, mach_port_right_t right, mach_port_t *port);
kern_return_t mach_port_deallocate(task_t task, mach_port_t port);
kern_return_t mach_port_destroy(task_t task, mach_port_t port);
kern_return_t mach_port_insert_right(task_t task, mach_port_t port, mach_port_t right);
kern_return_t mach_port_mod_refs(task_t task, mach_port_t port, mach_port_right_t right, int delta);
kern_return_t mach_port_request_notification(task_t task, mach_port_t port, mach_msg_id_t msgid,
                                             mach_port_t notify, mach_msg_type_name_t type,
                                             mach_port_t *previous);

/* messages */
typedef struct { mach_msg_header_t header; /* msgh_bits, msgh_size, msgh_remote_port,
                     msgh_local_port, msgh_reserved, msgh_id; + descriptor count */ } mach_msg_t;
kern_return_t mach_msg(mach_msg_header_t *msg, mach_msg_option_t option,
                       mach_msg_size_t send_size, mach_msg_size_t rcv_size,
                       mach_port_t rcv_name, mach_msg_timeout_t timeout, mach_port_t notify);
kern_return_t mach_msg_server(mach_msg_handler_t handler, mach_msg_size_t max_size,
                              mach_port_t rcv_port, mach_msg_option_t options);

/* VM */
kern_return_t vm_allocate(task_t task, vm_address_t *addr, vm_size_t size, int flags);
kern_return_t vm_deallocate(task_t task, vm_address_t addr, vm_size_t size);
kern_return_t vm_protect(task_t task, vm_address_t addr, vm_size_t size, int set_max, vm_prot_t prot);
kern_return_t vm_read(task_t task, vm_address_t addr, vm_size_t size, vm_address_t *data, vm_size_t *n);
kern_return_t vm_write(task_t task, vm_address_t addr, vm_address_t data, vm_size_t size);

/* tasks / threads (thin) */
mach_port_t   mach_task_self(void);
kern_return_t task_create(mach_port_t parent, vm_size_t size, mach_port_t *child);
kern_return_t task_terminate(mach_port_t task);
kern_return_t thread_create(mach_port_t task, mach_port_t *thread);
kern_return_t thread_terminate(mach_port_t thread);

/* bootstrap */
kern_return_t bootstrap_register(mach_port_t bootstrap, const char *name, mach_port_t port);
kern_return_t bootstrap_look_up(mach_port_t bootstrap, const char *name, mach_port_t *port);
```

### 4.2 Implementation notes

- **Transport:** each receive port is an `AF_UNIX` `SOCK_SEQPACKET` socketpair (`SOCK_CLOEXEC`). The process keeps the receive end; senders hold dup'd send-end fds. `mach_msg` send = one `sendmsg` (SCM_RIGHTS for embedded port descriptors); receive = `recvmsg` with `poll()` for timeouts.
- **Message frame:** `{u32 magic, u16 version, u16 bits, u32 size, u32 remote_port, u32 local_port, u32 id, u32 ndescs}` + payload + descriptors. Descriptors: `PORT` (SCM_RIGHTS send/send-once), `OOL` (inline copy in v1; `memfd_create` + SCM_RIGHTS behind a size threshold later). `msgh_remote_port` is resolved on the **sender** side; `msgh_local_port`/reply ports require the client to pass a port descriptor explicitly in v1 (documented divergence from Mach's implicit reply-port translation).
- **Port table:** per-process, mutex-protected, `{right, generation, fd, refcount, dead, notify}`. Stale names (wrong generation) → `KERN_INVALID_NAME`. Rights (SEND, RECEIVE, SEND_ONCE) are enforced by `libmach` only — **not kernel-enforced**; state this in `docs/mach-subset.md`.
- **Dead names:** watcher thread `poll()`s send fds for `POLLHUP`/`POLLERR`; on peer close, dequeue the right and enqueue a `MACH_NOTIFY_DEAD_NAME` message to the registered notify port.
- **VM:** `vm_allocate` = `mmap(MAP_ANONYMOUS|MAP_PRIVATE)` (or `MAP_SHARED`), `vm_read/vm_write` = `process_vm_readv/writev` on self/child; `vm_protect` = `mprotect`. Addresses returned are real Linux VAs (Sv32 underneath on S31).
- **Tasks/threads:** `task_create` = `fork`/`posix_spawn` shell wrapper in v1 (with the same inherited env/rootfs); `thread_create` = `pthread_create` with a trampoline; `thread_terminate` = `pthread_cancel` + join. No `thread_suspend`/`thread_resume` in v1 (not needed by `libdraw`).
- **Bootstrap:** `bootstrapd` owns `/run/nexs31/bootstrap.sock` (SEQPACKET), keeps `name → (fd, port ref)`; `bootstrap_register` sends the port fd; `look_up` returns a fresh send right wrapped into the caller's table. Started by init before `wsd`.
- **Limits:** max message 64 KB in v1 (seqpacket buffer is ~208 KB on Linux); `wsd` enforces a per-client frame budget; large asset blobs travel by asset id (server-side file), not by message.

### 4.3 Tasks

| ID | Task | Est. | Owner | DoD |
|---|---|---|---|---|
| M1.1 | `port.c`: table, rights, refcounts, stale-name detection, unit tests | 2 d | A | Bounds/refcount tests; no leaks under ASan |
| M1.2 | `msg.c`: send/recv, framing, timeout via `poll`, SCM_RIGHTS port descriptors, OOL inline copy, MSG_SEND_ONCE | 3 d | A | Ping-pong multi-process test; port descriptor + reply test |
| M1.3 | Dead-name notification + `mach_msg_server` loop helper | 1.5 d | A | Test: close receiver → sender gets notification message |
| M1.4 | `vm.c`, `task.c`, `thread.c` thin wrappers | 1.5 d | A | `vm_allocate/read/write` round-trip test; thread create/terminate test |
| M1.5 | `bootstrapd` daemon + `bootstrap_register/look_up` + init script | 1.5 d | A | Client looks up `com.nexs31.test`; duplicate registration rejected; stale entry removed on close |
| M1.6 | `mach_msg` stress + benchmark: 10k request/reply, 1 MB OOL stream, latency percentiles | 1 d | A | Numbers in `docs/benchmarks.md` (target: ≤ 60 µs round-trip on host, ≤ 150 µs on S31; revisit if slower) |
| M1.7 | Cross-build `libmach` for S31 + run test suite on board (static binary) | 0.5 d | A | Same tests pass on S31 Linux |
| M1.8 | `docs/mach-subset.md`: API, semantics, divergences, limits, security note | 0.5 d | A | Card-coded: "what is NOT Mach" list matches implementation |

**Exit:** `ctest -R libmach` green on host and S31; dead-name + timeout + stress tests green.

---

## 5. M2 — Protocol, `libdraw`, `wsd` core (weeks 3–7)

### 5.1 Wire protocol (`docs/protocol.md`, `include/nexs31/protocol.h`)

- Transport: one `mach_msg`/port connection per client (`com.nexs31.window`), reliable ordered streams in both directions.
- Every packet: `struct nx_hdr { u16 type; u16 flags; u32 len; u32 seq; u32 window; }` (16 bytes, little-endian), followed by payload `len - 16`. `type` bit 15 = event (server→client), else command (client→server). All `rect = i16 x,y; u16 w,h`; coordinates are window-local pixels (integers) — **v1 protocol is integer-coordinate**; the client API accepts float and rounds, transforms are applied client-side to path points before encoding (keeps the server decoder simple and fast).
- Payload size cap 64 KB per packet; commands batched in a client-side buffer and sent as one packet per window per flush when ≤ 64 KB (chunked otherwise).

**Commands (client → server), v1:**

| Opcode | Payload (§ sketch) | Notes |
|---|---|---|
| `NX_C_HELLO` | `u16 ver, u16 client_ver, u8 name[]` | → `NX_E_WELCOME(w,h,format,max_pkt,server_ver)` |
| `NX_C_CREATE_WINDOW` | `rect, u32 style, u8 title[]` | → `NX_E_WINDOW_CREATED(window_id, w, h)` |
| `NX_C_MAP / _UNMAP / _DESTROY / _RAISE` | — | `window` in header |
| `NX_C_MOVE / _RESIZE` | `i16 x,y / u16 w,h` | Resize → server clips, emits expose |
| `NX_C_SET_TITLE` | `u8 title[]` | WM draws title text |
| `NX_C_SAVE / _RESTORE` | — | gstate stack (server-side depth ≤ 16) |
| `NX_C_SET_TRANSFORM` | `f32[6]` absolute matrix | client tracks current matrix; server just stores it |
| `NX_C_SET_COLOR` | `u8 r,g,b,a` | premultiplied alpha |
| `NX_C_SET_LINE` | `f32 width, u8 cap, u8 join, f32 miter` | |
| `NX_C_SET_DASH` | `u16 count, f32[]` | `count ≤ 32` |
| `NX_C_SET_FILL_RULE` | `u8` | even-odd / non-zero |
| `NX_C_SET_CLIP_RECT` | `rect` | intersects current clip |
| `NX_C_PATH_MOVE_TO / _LINE_TO` | `i16 x,y` | window-local, pre-transformed |
| `NX_C_PATH_CUBIC_TO` | `i16[6]` | |
| `NX_C_PATH_CLOSE` | — | |
| `NX_C_FILL / _STROKE` | `u8 preserve` | consumes or keeps current path |
| `NX_C_CLIP` | — | intersects clipping with current path |
| `NX_C_RESET_CLIP` | — | |
| `NX_C_DRAW_PICTURE` | `u32 asset_id, rect dst, u16 flags` | server resolves asset; caches by `(id,w,h)` |
| `NX_C_DRAW_ICON` | `u32 hvif_id, i16 x,y, u16 size` | HVIF → ThorVG scene, cached per size |
| `NX_C_DRAW_TEXT` | `u32 font_id, u16 px, i16 x,y, u16 flags, u8 utf8[]` | strike fonts v1 (ASCII+LATIN-1) |
| `NX_C_DRAW_IMAGE` | `u32 asset_id, rect dst` | pre-decoded image asset (PNG/JPEG via build tool) |
| `NX_C_FLUSH` | `u32 cookie` | render damaged tiles → present → `NX_E_FLUSH_DONE(cookie, rect damage)` |
| `NX_C_INVALIDATE` | `rect` | client declares its own damage (optional optimisation) |
| `NX_C_PING` | `u32 cookie` | liveness / round-trip test |

**Events (server → client):** `NX_E_WELCOME`, `NX_E_WINDOW_CREATED`, `NX_E_FLUSH_DONE`, `NX_E_WINDOW_RESIZED`, `NX_E_WINDOW_CLOSE_REQUEST`, `NX_E_WINDOW_EXPOSED(rect)`, `NX_E_FOCUS(in/out)`, `NX_E_KEY(u32 keycode, u16 mods, u8 down, u64 time_ms)`, `NX_E_MOUSE(i16 x,y, u16 buttons, u8 state, u32 window)`, `NX_E_CURSOR`, `NX_E_ERROR(code, text)`.

### 5.2 `libdraw` (client library)

```c
nx_conn_t *nx_connect(const char *server_name);          /* bootstrap_look_up + HELLO */
nx_app_t  *nx_app_new(nx_conn_t *);                      /* event queue */
nx_win_t  *nx_win_new(nx_app_t *, int x, int y, int w, int h, const char *title, uint32_t style);
void       nx_win_map(nx_win_t *); void nx_win_move(nx_win_t *, int x, int y);
void       nx_win_resize(nx_win_t *, int w, int h); void nx_win_destroy(nx_win_t *);

/* drawing (client-side gstate mirrors server state) */
void nx_save(nx_win_t *); void nx_restore(nx_win_t *);
void nx_translate(nx_win_t *, float dx, float dy); void nx_scale(nx_win_t *, float sx, float sy);
void nx_rotate(nx_win_t *, float deg); void nx_concat(nx_win_t *, const float m[6]);
void nx_set_rgba(nx_win_t *, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void nx_set_gray(nx_win_t *, uint8_t v, uint8_t a);
void nx_set_line_width(nx_win_t *, float w); void nx_set_line_cap(nx_win_t *, nx_cap_t);
void nx_set_line_join(nx_win_t *, nx_join_t); void nx_set_dash(nx_win_t *, const float *, int n);
void nx_begin_path(nx_win_t *); void nx_move_to(nx_win_t *, float x, float y);
void nx_line_to(nx_win_t *, float x, float y);
void nx_curve_to(nx_win_t *, float x1,float y1,float x2,float y2,float x,float y);
void nx_close_path(nx_win_t *);
void nx_fill(nx_win_t *); void nx_stroke(nx_win_t *); void nx_clip(nx_win_t *);
void nx_clip_rect(nx_win_t *, int x, int y, int w, int h); void nx_reset_clip(nx_win_t *);
void nx_draw_picture(nx_win_t *, uint32_t asset_id, int x, int y, int w, int h);
void nx_draw_icon(nx_win_t *, uint32_t hvif_id, int x, int y, int size);
void nx_draw_text(nx_win_t *, uint32_t font_id, int px, int x, int y, const char *utf8, size_t len);
void nx_invalidate(nx_win_t *, int x, int y, int w, int h);
void nx_flush(nx_win_t *); void nx_sync(nx_win_t *);      /* sync waits NX_E_FLUSH_DONE */

/* events */
int nx_next_event(nx_app_t *, nx_event_t *out, int timeout_ms);
int nx_dispatch(nx_app_t *, int timeout_ms);              /* pumps, calls registered callbacks */
```

- Encoding: per-window command buffer (initial 8 KB, grows to 64 KB cap, chunked); `nx_flush` sends `NX_C_FLUSH` synchronously through `mach_msg`; `nx_sync` blocks on the event queue for the matching cookie. One `libdraw` connection per process; event pump is caller-driven (single-threaded clients; a background `mach_msg` receive thread is an M4 option).
- The client library is **the only** place that converts floats to integer window coordinates; every float is sanitised (`NaN`/`Inf` → clamped to path bounds `[-32768, 32767]`, counts capped).

### 5.3 `wsd` (Window Server) core

- **Main loop / concurrency:** one accept loop on the bootstrap-owned receive port; one thread per client (pthread) reading `mach_msg` and decoding commands into that client's windows; one **render/commit thread** owns ThorVG + framebuffer + input poll (or render is performed inline on `NX_C_FLUSH` under a global render mutex — v1 chooses **render on flush under a mutex**, simpler and deterministic; input is polled by a separate thread and enqueued).
- **Window model:** `nx_window { id, client, rect, z, mapped, style, title, display list (array of `nx_op`), damage (list/bitmap of dirty tiles), cached ThorVG Scene?, state }`. Display list is our own compact op array (retained-mode); on flush, dirty tiles are marked from op bounding boxes.
- **Rendering path (v1):**
  1. For each dirty tile (width = window width, height = **tile line count `NX_TILE_LINES` default 32**, clipped to window): build/refresh a ThorVG `SwCanvas` over a strip buffer `tile[32 × win_w]` ARGB8888 (stride win_w×4; strip ≤ 800×32×4 = 102 KB at 800 wide; two strips for double buffer).
  2. Replay window display list into a ThorVG `Scene` (shapes, pictures, gradients, text pictures) **only when dirty**; set root transform `translate(-win.x, -strip_y)` + clip to window rect; `canvas->update(); canvas->draw(); canvas->sync()`.
  3. HAL convert `ARGB8888 → RGB565` strip (scalar on host; PPA on S31 if available, else scalar) and copy to framebuffer at `(win.x + fb_x, win.y + fb_y, strip_y)`.
  4. After all tiles: HAL `present(damage rects)`; send `NX_E_FLUSH_DONE`.
  - **Cache rule:** `NX_C_DRAW_PICTURE(id, dst)` resolves to a **rasterised bitmap cache** `(id, dst.w, dst.h)` produced once by ThorVG then blitted as an image (avoids SVG `update` cost); HVIF icons likewise cached per `(id, size)`; glyphs cached per `(font, px, codepoint)` as alpha masks in an atlas or a ThorVG image. Only cache misses invoke vector geometry.
- **WM:** z-order list, top-most hit-test, focus follows click, `NX_E_WINDOW_CLOSE_REQUEST` on close button (server-drawn title bar via style + optional SVG chrome), cursor default arrow (tiny RGBA bitmap; drawn last, restored from damage).
- **Input:** HAL event queue → hit-test → focus/mouse/key encode → client port. Keycodes: Linux `evdev` codes normalised to a small `nx_keymap` (ASCII/US layout v1).
- **Assets:** server-side manifest loader (`/usr/share/nexs31/assets/manifest.bin`), asset id → kind/path; SVG loaded through ThorVG `Picture::load(path)` (once), HVIF via our parser → ThorVG shapes; limits: max asset size 512 KB, max dimensions 2048, per-picture cache cap in §6.3.

### 5.4 Tasks

| ID | Task | Est. | Owner | DoD |
|---|---|---|---|---|
| M2.1 | `protocol.h` + `docs/protocol.md`; encoder (`libdraw/encode.c`) + bounds-checked decoder (`wsd/conn.c`); round-trip unit tests | 2 d | B | Every opcode encode→decode→re-encode identical; malformed inputs rejected |
| M2.2 | `wsd` main: bootstrap registration, accept loop, per-client thread, `HELLO/WELCOME`, window create/map/move/resize/raise/destroy | 3 d | B | `nexsim` creates 2 windows, moves them, golden frame |
| M2.3 | Display list + gstate stack + `SET_*` ops | 2 d | B | Unit + golden for transforms/colours |
| M2.4 | Path ops → ThorVG shapes; `FILL`, `STROKE`, `CLIP`, `SET_CLIP_RECT` (cap 16-deep state, 4096 segments per path, 65535 points) | 3 d | B | Shape golden images (cubic, dash, joins, even-odd); limits tested |
| M2.5 | Strip renderer + HAL host (`fb_mem` + PNG dump) + damage tiles; `FLUSH`/`FLUSH_DONE` | 2 d | B | Full-window and partial-damage render; golden diffs 0 |
| M2.6 | `libdraw` connection, window calls, drawing calls, gstate mirror, flush/sync, simple event pump | 3 d | B | `demos/hello.c` compiles against `libdraw` only |
| M2.7 | `wsd` input: HAL script events (host), hit-test/focus, `NX_E_KEY/MOUSE`, cursor bitmap | 2 d | B | Scripted click/keys reach focused client (integration test) |
| M2.8 | `nexsim`: run bootstrapd+wsd+client in one harness with virtual clock, script → raw frames; `tests/integration/hello.scn` | 2 d | A | `make sim SCENARIO=hello` reproducible; golden PNGs checked in |
| M2.9 | Cross-build + run `hello` on S31 Linux via fbdev HAL; verify with real LCD + USB mouse/keyboard (or serial-injected events if USB HID not ready) | 3 d | A | Board shows the hello window; click/key changes it; numbers in benchmarks |
| M2.10 | Fuzz target `fuzz_protocol` + seed corpus from integration scenarios; wire `make fuzz-smoke` | 1 d | A | 60 s smoke clean; crashes/timeouts fixed |

**Exit M2:** `hello` renders identically on host (golden 0-diff) and on S31 LCD (visual + frame checksum with ±1 LSB tolerance); `ctest` + fuzz-smoke green.

---

## 6. M3 — Assets, HVIF icons, text, performance (weeks 5–8)

### 6.1 SVG scenes

- Author NeXT-ish chrome as SVG: title bar (with close button, pinstripes optional), panel/menu background, window shadow, desktop backdrop, a few large illustrations. Keep each ≤ 100 KB, flat fills/gradients, no `<script>`, no external refs, no filters (validator rejects them).
- `svgpack` (host, links ThorVG): (a) validate: well-formed XML, no forbidden elements/URIs, intrinsic size ≤ 2048, file ≤ 512 KB; (b) render default-size variants (e.g. chrome pieces at 1×/2× for 800×480) to an `.nxs` sidecar or leave to runtime cache (decide by benchmark: if first-render cache fill < 50 ms/asset, skip pre-render; default **pre-render at build time** for static chrome and icons); (c) emit `manifest.bin` (`{u32 id; u8 kind; u16 w,h; u32 path_off; u32 file_size;}` sorted by id).
- Server cache: `picture_cache` LRU keyed `(asset_id, w, h)` storing RGB565+alpha/ARGB8888 bitmap; global cap 1.5 MB; evict least-recently-used; on `DRAW_ICON`/`DRAW_PICTURE`, missing entry → load → rasterise via ThorVG into an offscreen strip buffer at target size → insert. **No `update` of a transformed live SVG in the frame loop.**

### 6.2 HVIF icons (`src/hvif`, `include/nexs31/hvif.h`)

- Format coverage v1: header (version, flags, style count, path count, shape count), styles (solid `rgb`, linear/radial gradient with 2–4 stops and transform, bit-depth variants 1/2/4/8), paths (move/line/cubic/close, flags), shapes (path index + style index + transform index + LOD/hint fields), transformers (affine; translate/scale/rotate/translate). Reject unknown version, out-of-range indices, cycles.
- Conversion `hvif_to_tvg(icon, size)` → ThorVG `Scene` of `Shape`/`LinearGradient`/`RadialGradient`, honouring LOD hints (skip shapes whose min/max size excludes `size`); built once per `(icon, size)` then cached as bitmap like any picture. Errors → fallback placeholder icon; never crash.
- Curated icon set: 8–16 HVIF icons (file/folder/app/trash/terminal/network/settings…), licences recorded in `assets/hvif/LICENSES.md`; sample sources include Haiku's icon set (MIT) and/or icon files generated for the project. `hvifinfo` + `hvif2ppm` (test renderer) for golden comparisons against reference PNGs; cross-check parser on at least 20 real HVIF files (no rendering requirement for all).
- Nice-to-have (not DoD): `svg2hvif` or `hvifpack` builder for custom icons; until then author in Haiku Icon-O-Matic in a VM or curate.

### 6.3 Text

- `fontgen` (host, OFL font e.g. IBM Plex Sans / Inter / DejaVu Sans + Mono, licence in `assets/fonts/LICENSES.md`): emit `.nxfont` for sizes 10–32 px (subset: ASCII + Latin-1) with metrics, advance, kerning (optional), 8-bit alpha glyph bitmaps; file ≤ 200 KB per family/size set.
- Server: `font_get(font_id, px)`, UTF-8 decode (ASCII+Latin-1; unknown → `?`), layout (advance + optional pair kerning), glyph mask → cached RGBA/alpha picture at integer pen positions; baseline from metrics; `DRAW_TEXT` emits drawing to current colour/transform. v1 is unshaped left-to-right only.
- Cache: glyph atlas per `(font, px)` max 512 KB total (LRU across fonts).

### 6.4 Memory budget (measured, S31 16 MB PSRAM board; Linux free ≈ 10 MB after boot)

| Consumer | Cap | Notes |
|---|---|---|
| `wsd` executable code+rodata (incl. ThorVG static) | 0.8 MB | code in page cache/flash; measure RSS |
| Picture cache (SVG/HVIF rasterised) | 1.5 MB | LRU; strip-rendered sources |
| Glyph caches | 0.5 MB | LRU |
| Display lists (all windows) | 0.5 MB | hard cap per client (256 KB) + global |
| Command/decode buffers (per client × 8) | 0.5 MB | 64 KB cap per packet, per-client 256 KB |
| ARGB strips (32 lines × 800 px × 4 B × 2) | 0.2 MB | tile size configurable |
| WM/cursor/misc/stack | 0.5 MB | |
| **`wsd` total target** | **≤ 4.0 MB** | RSS check in emu/board test |
| Framebuffer RGB565 800×480 | 0.75 MB | single buffer; optional 1.5 MB double |
| Client (`files` demo) | 0.3–0.8 MB | static C |
| **Free headroom** | **≥ 1.5–2 MB** | OOM guard; test measures MemAvailable |

### 6.5 Performance targets (800×480, S31 Linux, scalar ThorVG)

| Metric | Target | Source of truth |
|---|---|---|
| `wsd` cached-picture blit / rect fill (2D-DMA or PPA where available) | ≤ 1.5 ms per 100 × 100 px | `bench_draw` |
| Damage-based window drag (chrome from cache, 200×100 px region) | ≥ 30 fps (≤ 33 ms/frame incl. flush) | integration `drag.scn` |
| Scroll list (full-width 400 px tall strip, cached glyphs) | ≥ 20 fps | `files.scn` |
| First-render cache fill of one 128×128 SVG | ≤ 80 ms (host ≤ 15 ms) | `bench_assets` |
| `mach_msg` round-trip (small) | ≤ 150 µs | M1 bench |
| Boot to first window (image, wsd, client) | ≤ 12 s from reset | `esp-emu` + board timing |

### 6.6 Tasks

| ID | Task | Est. | Owner | DoD |
|---|---|---|---|---|
| M3.1 | `svgpack` validator + manifest builder + `assets/manifest.json` | 2 d | A | Rejects scripts/external refs/oversize; builds manifest |
| M3.2 | `wsd/assets.c`: manifest load, asset open (RO), limits, `LOAD` errors → placeholder | 1.5 d | B | Bad asset doesn't kill server |
| M3.3 | Picture cache `(id,w,h)` LRU + ThorVG offscreen render → bitmap cache; cap 1.5 MB | 2.5 d | B | Cache hit = blit only; eviction test; `bench_assets` numbers |
| M3.4 | `hvif` parser in C + bounds/depth tests; `hvifinfo`/`hvif2ppm` | 3 d | B | 20 real HVIF files parsed clean; malformed rejected; coordinates match reference for 3 icons |
| M3.5 | `hvif/to_tvg.cpp`: shapes/styles/gradients/transformers + LOD; cache per size | 2 d | B | 8 icons render (golden vs `hvif2ppm`/reference); placeholder on error |
| M3.6 | `fontgen` + `.nxfont` format + `wsd/text.c` layout/blit/atlas | 3 d | B | Text golden (3 families, 3 sizes); Latin-1; missing glyph → `?` |
| M3.7 | Cursor sprite, title-bar style, window chrome via SVG cache | 1.5 d | B | `files` demo shell looks NeXT-ish (chrome + HVIF icons) |
| M3.8 | `demos/files.c`: desktop window, icon grid (HVIF), scrollable list (text), click → selection/drag, menus-lite | 2.5 d | B | Interactive on host and S31 |
| M3.9 | Perf pass on host + S31: tile size sweep (16/32/64), cache sizes, PPA/2D-DMA fast path if available, strip conversion | 2 d | A+B | `docs/benchmarks.md` meets §6.5 or deviations documented |
| M3.10 | Memory instrumentation + `files` scenario fits 16 MB budget on board; RSS tests | 1.5 d | A | `wsd` RSS ≤ 4 MB, headroom ≥ 1.5 MB on 16 MB board |
| M3.11 | Fuzz targets `fuzz_hvif`, `fuzz_nxfont`, `fuzz_svgpack`; corpora | 1 d | A | 60 s smoke clean each |
| M3.12 | Integration goldens: `files` (idle, drag, scroll, menu) host + S31 tolerance set | 1 d | B | 4 golden frames/scenario; CI compares |

**Exit M3:** `files` demo on host + S31 LCD, targets met or signed off; memory budget verified; all fuzz-smokes green.

---

## 7. M4 — Mach-hardened integration, robustness, docs (weeks 7–10)

| ID | Task | Est. | Owner | DoD |
|---|---|---|---|---|
| M4.1 | Move remaining `libdraw` traffic to `mach_msg` only: remove any direct socket use; `wsd` registers via bootstrap; `libdraw` resolves via `bootstrap_look_up` | 1 d | A | `strace`/code review: only `libmach` opens sockets |
| M4.2 | Large-payload path: OOL descriptors > 8 KB switch to `memfd_create` + SCM_RIGHTS (or document inline-only if measured OK) | 1.5 d | A | `bench_msgs` large payload; no regression |
| M4.3 | Server-death handling: `wsd` killed → clients get dead-name (`NX_E_ERROR`/disconnect), exit cleanly; `wsd` restart test in `nexsim` | 1.5 d | A | Integration test kills server, restarts, client reconnects |
| M4.4 | Per-client quotas & DoS limits: windows ≤ 16, display list ≤ 256 KB, path points ≤ 65535, recursion none, command rate/burst budget; error events instead of drop | 1.5 d | B | Quota tests; client can't exceed budget |
| M4.5 | Protocol/decoder hardening review + 24 h fuzz run (protocol, hvif, nxfont, asset manifest) | 2 d | A+B | No crashes/leaks/timeouts; findings fixed |
| M4.6 | ASan/UBSan host build in CI; valgrind/leak check on `nexsim` | 1 d | A | Clean runs; RSS stable after 1 h soak (idle, drag loop, create/destroy windows) |
| M4.7 | `docs/`: `protocol.md` finalised, `mach-subset.md` (limits/divergences), `hal.md`, `assets.md`, `benchmarks.md`; README quickstart | 2 d | A+B | A new engineer can build + run `hello` and `files` from README only |
| M4.8 | API review freeze for `libdraw`/`libmach` v1 (header comments, `-Werror` clean, symbol visibility) | 1 d | A+B | Tag `v0.9-mvp`; no TODO criticals |

**Exit M4:** all tests green on host + S31; 24 h fuzz clean; soak clean; docs complete; tag `v0.9-mvp`.

---

## 8. M5 — Buildroot package, `esp-emu` CI, release (weeks 10–12)

| ID | Task | Est. | Owner | DoD |
|---|---|---|---|---|
| M5.1 | `buildroot-external/package/nexs31`: CMake package installing `bootstrapd`, `wsd`, `libmach`, `libdraw`, demos, assets, fonts; init script (`S40nexs31`: bootstrapd → wsd → demo) | 2 d | A | Image builds; services start on board and in `esp-emu` |
| M5.2 | `esp-emu` scripted test: boot image, inject keys/pointer via `--inject-on/--inject`, wait for markers from demo, exit; framebuffer checksum hook in `wsd` test mode | 2 d | A | `make emu-test` green with 16 MB PSRAM model |
| M5.3 | `ci.sh`: host build + ctest + fuzz-smoke + emu test + golden compare; cached Buildroot/toolchain; artifact flash image | 1.5 d | A | One command, < 25 min cold (documented), green from clean clone |
| M5.4 | Board acceptance run: flash, boot, `files` demo, mouse/keyboard, timings, memory, 1 h soak; record in `benchmarks.md` | 1.5 d | A+B | Signed checklist in `docs/acceptance-m5.md` |
| M5.5 | Release notes + demo capture (30 s screen recording/frames), tag `v0.1-mvp` | 1 d | B | Artifacts: `s31_full_flash.bin`, source tag, golden frames, README |

**Exit M5 (MVP definition of done):**
- `make ci` green from a clean checkout: host unit+integration, fuzz-smoke, `esp-emu` scripted boot.
- Flash image boots on ESP32-S31 board to the `files` demo window at 800×480 on the LCD.
- `hello`/`files` clients talk to `wsd` only via `libmach` (Mach ports/messages); all drawing is typed commands; SVG scenes + HVIF icons + text rendered via ThorVG/caches.
- Memory within §6.4 on a 16 MB PSRAM board (and verified in a 32 MB variant); perf targets in §6.5 met or documented.
- Docs: protocol, mach subset, HAL, assets, benchmarks, quickstart; licence inventory clean (no NeXT/Adobe content).

---

## 9. M6 — Optional follow-ons (not in MVP)

| Item | Est. | When | Notes |
|---|---|---|---|
| **`libdps` PS* shim** (Q-10) | 5–8 d | if a client needs it | Map documented `PS*` calls (`PSsetgray`, `PSmoveto`, `PSrectfill`, `PSshow`, …) to `libdraw`; `DPSContextCreate` = per-window context; `DPSWritePostScript` only accepts a single operator token string, else error; document "no language, no dicts/procedures/loops". |
| **PIEv2 SIMD raster hooks** | 5–8 d | after MVP perf data | Port `esp-thorvg` PIE patches to Linux build or upstream; pin `wsd` render thread to core 1; expect 1.1–1.7× on fills/blends (per S31 demo) — only if profiling shows draw-bound. |
| **Runtime SVG loading flag** (Q-13) | 2–3 d | on demand | Load-once, size-limited, validator like `svgpack`; never in frame loop. |
| **SVG→HVIF / icon converter** | 3–5 d | when icon set grows | Or keep curated HVIF + SVG scenes. |
| **GNUstep `NSDPSContext` adapter** | unknown | later | `NSDPSContext` over `libdps` shim; GNUstep on RV32 unproven — separate spike first. |
| **Route C bare-metal Mach-subset spike** | 3–4 wks | per discovery P3 | Not started unless Q‑01 changes; `libmach` API is the seam. |
| **Previous-derived NeXTSTEP demo** | 6–10 wks | stretch | Private only; licensing. |

---

## 10. Test & CI strategy

| Layer | What | Where | Gate |
|---|---|---|---|
| Unit (C) | port table, framing/decoder, hvif, font, damage rects, cache LRU | `ctest` host; same binaries cross-run on S31 | every commit |
| Integration (`nexsim`) | scripted client scenarios (`hello`, `files`: idle/drag/scroll/click) → raw frames; golden compare (host exact, S31 ±1 LSB) | host; optional S31 bot | every commit |
| Fuzz (libFuzzer, ASan/UBSan) | `fuzz_protocol`, `fuzz_hvif`, `fuzz_nxfont`, `fuzz_manifest`; corpora from assets+scenarios | host CI: 60 s smoke each; nightly 1 h; pre-release 24 h | smoke every commit |
| Emulated S31 | Buildroot image boots in `esp-emu` (`--chip esp32s31 --psram-size 16M`), init starts `bootstrapd`/`wsd`/`files`, scripted input injection, marker on stdout, exit; `wsd --selftest` dumps framebuffer checksum | `make emu-test` | every commit / nightly |
| Real board | flash image, run acceptance script, capture timings/RSS, soak 1 h | before each milestone gate | M0, M2, M3, M5 |
| Benchmarks | `bench_msgs`, `bench_draw`, `bench_assets`, scenario fps | host + S31; numbers in `docs/benchmarks.md` | reported per milestone |

**Golden-frame mechanics:** `nexsim` runs with `NEXS31_DUMP_PREFIX=out/frame` and a fixed virtual clock; after each `NX_E_FLUSH_DONE` the host HAL writes the framebuffer as raw RGB565 + PNG. CI compares against `tests/golden/<scenario>/NNN.*`; updates require explicit `--update-golden` and review of the image diff. On S31, `wsd` has a test-only command `NX_C_DEBUG_DUMP` (loopback only) that returns an FNV-1a checksum of supplied damage rects; PPA rounding differs by ≤ 1 LSB so checksum comparison uses the host-rendered scalar conversion of the same damage (or a tolerance-based histogram in test harness).

**Definition of done for every task:** builds host + S31 without new warnings; tests/goldens added or updated; decoder changes accompanied by fuzz-target update; `docs/` touched if an interface changed; no `double` in hot paths; memory and perf not regressed beyond 10% unless explained in PR.

---

## 11. Risks specific to this plan and fallbacks

| # | Risk | Trigger | Fallback |
|---|---|---|---|
| P‑R1 | Linux fbdev/panel bring-up stalls (no panel driver / DTS / timing) | M0.5 not green by day 8 | Switch HAL target to **ESP-IDF backend** (Route D): same `wsd`/`libdraw`, HAL over `esp_lcd` + PPA + SPI/RGB; Linux image deferred |
| P‑R2 | ThorVG fails to build/run under RV32 musl (C++/exceptions) | M0.3 cross-build fails | Try flags/musl patches 3 days → fallback to **own scan-conversion rasteriser** (path flattener + AA trapezoid fill) behind same `render.c` interface; or NanoSVG for SVG parsing only |
| P‑R3 | ThorVG `update`/geometry cost on dynamic scenes | M3 bench shows > 33 ms frame on drag/scroll | Picture bitmap cache (already designed) + 2D-DMA/PPA blit fast path; limit live vector to cache-miss only; tile size sweep |
| P‑R4 | Memory over budget on 16 MB PSRAM (C++ runtime, caches, strips) | M3.10 misses 4 MB `wsd` | Lower cache caps; 16-line strips; single buffer; build ThorVG with SVG loader minimal + LTO/size-optimised; recommend 32 MB PSRAM module for dev |
| P‑R5 | Input devices not working under Linux (USB HID / evdev) | M2.9 no events | Serial-injected events for tests; touchscreen via evdev; ESP-IDF USB HID host later; keyboard via UART console mapping |
| P‑R6 | `libmach` performance (copy + context switches) dominates UI | M1.6 > 150 µs or render flush blocked | Batch drawing commands per flush (already), coalesce `FLUSH`, larger messages up to 64 KB, OOL via memfd; measure before optimizing |
| P‑R7 | HVIF parser edge cases (unknown versions, gradients, transforms) | fuzz/golden failures | Strict v1 subset + reject with placeholder; use `azul_core::hvif`/libicon as reference oracles; curated icon set only |
| P‑R8 | Demo scope creeps toward a toolkit (buttons, menus, layout) | `files` doesn't finish | Freeze demo feature list at M3.8 (drag/select/scroll only); widgets are client-side, not server features |
| P‑R9 | Fonts/encoding limits (UTF-8, shaping) mistaken as requirements | requests for arbitrary text | v1 ASCII+Latin-1 unshaped strikes; shaping/CJK = post-MVP with FreeType/ThorVG text (separate spike) |

---

## 12. Decisions frozen by this plan (ADRs)

| ADR | Decision |
|---|---|
| ADR‑01 | Route B: Espressif Linux 6.18 RV32 (`integration/v6.18-esp32s31`) on S31; fallback ESP-IDF HAL if panel bring-up fails |
| ADR‑02 | `libmach` = Mach 2.5-shaped API over `AF_UNIX SOCK_SEQPACKET` + SCM_RIGHTS; source-inspired, not ABI-compatible; rights enforced by library, documented |
| ADR‑03 | Graphics protocol = typed binary command stream over `mach_msg`, integer window coordinates, client-side transform, 64 KB packet cap |
| ADR‑04 | Renderer = ThorVG (SW, SVG Tiny loader, threads off), pinned submodule; picture/glyph bitmap caches |
| ADR‑05 | Display = ARGB8888 strip render (`NX_TILE_LINES` 32) → HAL convert (PPA if present, scalar fallback) → RGB565 fb; 2D-DMA fast paths optional |
| ADR‑06 | SVG = authoring/asset format only, validated by `svgpack`, pre-rendered where static; no XML parse in frame loop |
| ADR‑07 | Icons = HVIF (own parser → ThorVG shapes), curated set; no external HVIF tool dependency at build time for the MVP |
| ADR‑08 | Text = `.nxfont` bitmap strikes from an OFL font, ASCII+Latin-1, unshaped |
| ADR‑09 | `libdps` `PS*` shim is optional M6; no PostScript language support, ever |
| ADR‑10 | Licences: project MIT; ThorVG MIT; fonts OFL/Apache; no NeXT/Adobe assets |

---

## 13. What exists at each milestone (demo-able artefacts)

- **End M0:** `make sim` shows a colour bar frame; S31 board shows fb colour bars; `hvifinfo` reads an icon.
- **End M1:** two processes exchange Mach-style messages and VM copies on S31; `bootstrapd` resolves a name.
- **End M2:** a window with vector shapes and text appears on host simulator and on the S31 LCD; mouse/keyboard changes it.
- **End M3:** a NeXT-ish mini desktop (`files`): SVG chrome, HVIF icon grid, scrolling text list, selection/drag — golden-tested, fps/memory measured, fits 16 MB.
- **End M4:** hardened + documented; server kill/restart; 24 h fuzz clean; `v0.9-mvp`.
- **End M5:** `make ci` and one flash image; boots in `esp-emu` and on the board; `v0.1-mvp`.
- **M6 (optional):** straight-line DPS client code via `libdps` shim; SIMD-accelerated raster; runtime SVG flag; Route C seam unchanged.
