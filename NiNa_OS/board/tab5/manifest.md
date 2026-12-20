# Tab5 hardware and toolchain manifest — VENDOR RESEARCH / GATE 0 OPEN

**Status:** vendor-documented facts have been added from official M5Stack and
Espressif sources. Gate 0 is **not complete**: the physical board revision,
full compiler ABI, board memory map, panel revision, and hardware validation
must still be recorded. Vendor defaults are references, not proof of a specific
board's behavior.

## Sources

- [M5Stack Tab5 product page](https://shop.m5stack.com/products/m5stack-tab5-iot-development-kit-esp32-p4)
- [M5Stack Tab5 documentation](https://docs.m5stack.com/en/products/sku/K145)
- [Tab5 schematics](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/Tab5_Schematics_PDF.pdf)
- [ESP32-P4 datasheet](https://m5stack-doc.oss-cn-shenzhen.aliyuncs.com/1132/esp32-p4_datasheet_en.pdf)
- [ESP32-P4 Technical Reference Manual](https://www.espressif.com/sites/default/files/documentation/esp32-p4_technical_reference_manual_en.pdf)
- [ESP-BSP Tab5 configuration](https://github.com/espressif/esp-bsp/blob/master/bsp/m5stack_tab5/m5stack_tab5.json)
- [ESP-BSP Tab5 reviewed commit](https://github.com/espressif/esp-bsp/tree/850ee485e9b03c32bc2a2bbc433dbfe98c132a6d/bsp/m5stack_tab5) and [component registry](https://components.espressif.com/components/espressif/m5stack_tab5) (registry reported `1.3.4` during the pure-C Pong review)
- [M5Tab5 build guide](https://github.com/m5stack/M5Tab5-UserDemo/blob/main/README.md)
- [M5Stack Tab5 ESP-IDF factory firmware compilation](https://docs.m5stack.com/en/esp_idf/m5tab5/userdemo) — recommends ESP-IDF `v5.4.2` and documents the factory repository, dependency fetch, environment setup, and flash workflow

## Manifest

| Field | Vendor-documented value | Status / evidence still required |
|---|---|---|
| Board variant and revision | M5Stack Tab5/ESP32-P4. The demo maps ESP32-P4 revision `<3.0` to Tab5 and `>=3.0` to Tab5X. | **PARTIAL:** identify the physical Tab5/Tab5X board, chip revision, and display sticker. |
| CPU ISA | HP is documented as RV32IMAFC with Zc/custom extensions, or RV32IMAFCX in TRM v1.0; LP is RV32IMAC. | **PARTIAL:** obtain the exact privilege/trap ABI and revision-matched CPU capabilities. |
| Cross-compiler and linker | ESP-IDF uses the `riscv32-esp-elf-` prefix. The NiNa_OS reference selects ESP-IDF `v5.4.2` from the official factory page; it satisfies the BSP's declared `>=5.4` minimum. The separate M5Tab5 README's `v5.5.7` route is not selected for this reference. | **PARTIAL:** install and validate the selected toolchain and record full `-march`/`-mabi` and extension flags. Selection is documented, but no toolchain build has been run here. |
| Flash capacity and workflow | Product page: 16 MB flash. Demo defaults include QIO at 80 MHz and a 10 MB factory app partition. | **PARTIAL:** confirm actual erase/write alignment, mapping, programmer, and recovery workflow. The factory partition is not A/B. |
| PSRAM capacity and speed | Product page: 32 MB PSRAM. The demo lists Tab5 at 200 MHz and Tab5X at 250 MHz. | **PARTIAL:** confirm the physical revision, actual speed, base mapping, and cache/DMA properties. |
| Initial memory map | TRM documents external flash `0x4000_0000–0x43FF_FFFF` and external RAM `0x4800_0000–0x4BFF_FFFF`, with direct aliases at `0x8000_0000` and `0x8800_0000`. | **PARTIAL:** these are SoC windows, not a Tab5 layout. Record kernel/VM/stack/framebuffer/A-B reservations and PMA/cache mapping. |
| UART/GPIO/backlight pins | Official pin map: UART0 RXD0=GPIO38, TXD0=GPIO37; PC_RX=GPIO7, PC_TX=GPIO6; I²C SCL=GPIO32/SDA=GPIO31; backlight=GPIO22; touch INT=GPIO23. DSI has a dedicated clock and two data lanes. | **VENDOR DOCUMENTED:** select and validate the console route, clock, baud, polarity, and whether a separate LED is present. |
| Panel model and interface | Product page: 5-inch 1280×720 MIPI-DSI with ST7123/ST7121. Reviewed ESP-BSP defines H=720, V=1280, RGB565/16 bpp, two DSI lanes, and selects ILI9881C+GT911, ST7123, or ST7121 by probing; its low-level path does not enable rotation. DPI timings differ by variant. | **PARTIAL:** confirm panel/controller revision, logical landscape versus native portrait orientation, rotation/swap/mirror policy, and the matching initialization sequence. Do not assume the product-page geometry and BSP constants are interchangeable. |
| Touch controller and API | The reviewed BSP probes ST712x firmware and GT911 and supports ILI9881C+GT911, ST7123, and ST7121 variants. `esp_lcd_touch_read_data` returns `esp_err_t`; the older `esp_lcd_touch_get_coordinates` returns `bool` (touch present) and is deprecated in favor of `esp_lcd_touch_get_data`. | **PARTIAL:** identify the physical controller and orientation, check read errors, use the current bounded point API where available, and define raw-coordinate conversion and press/release semantics. |
| Cache, DMA, and bus masters | TRM v1.0 documents PMP and separate APM/DMA controls; it lists up to 32 PMP entries and 128-byte granularity. The older datasheet lists 16 PMP/PMA regions. | **UNCONFIRMED for the physical board:** record revision-specific PMP/APM/DMA capabilities and cache-alias tests. |
| Boot ROM/bootloader flow | Default SPI Boot uses GPIO35=1/GPIO36=`x1`; ROM loads the second stage into L2MEM. Joint Download supports USB/UART/SPI; Direct Boot requires `0xaedb041d` as the first two words. The factory page additionally documents a power-button/green-LED download-mode procedure. | **VENDOR DOCUMENTED:** choose and document assisted versus project-owned responsibility before Stage 6; validate the download-mode procedure on the physical unit. |
| Flash workflow | The factory page documents cloning `M5Tab5-UserDemo`, running `python ./fetch_repos.py`, entering `platforms/tab5`, sourcing `export.sh`, and running `idf.py flash`. It also documents holding the power button until the green LED blinks rapidly for download mode. The separate README records `menuconfig`/`build` with v5.5.7. | **PARTIAL:** pin the repository/dependency revisions and exact project build commands; confirm USB/programmer behavior and recovery. Do not treat the factory 10 MB app partition as A/B. |

## Factory-page review: what is and is not closed

The M5Stack factory-firmware page provides useful **vendor workflow inputs**:

| Page evidence | Gate 0 effect |
|---|---|
| ESP-IDF `v5.4.2`, recursive clone, `install.sh`, and `export.sh` | Selects `v5.4.2` for the NiNa_OS reference; installation, compiler flags, and build compatibility still require validation |
| `M5Tab5-UserDemo`, `fetch_repos.py`, and `platforms/tab5` | Supplies the factory dependency/build layout; exact repository and dependency revisions still need pinning |
| USB download mode, power button, green LED, and `idf.py flash` | Supplies a flash-entry workflow; does not prove the physical board's boot flags, partition layout, or recovery behavior |
| Tap-to-test factory modules | Suggests a basic display/touch smoke test only; it is not Pong or cache/DMA acceptance evidence |

The page does **not** identify the physical Tab5/Tab5X revision, exact panel or
touch controller, orientation, ISA/privilege ABI, board memory map, PSRAM
cache/DMA properties, no-LVGL BSP configuration, or a reproducible NiNa_OS
image. Those items remain open even though the toolchain/flash route is now
better documented.

## Gate 0 exit

Gate 0 remains blocked until the physical revision, full ABI report, board
memory map, panel revision, cache/DMA facts, boot route, and reproducible
cross-toolchain/flash workflow are recorded with source references. The factory
page narrows the toolchain/flash research but does not satisfy these exit
conditions by itself. For the pure-C ESP-IDF reference route, the manifest now
pins ESP-IDF `v5.4.2` and BSP `1.3.4`; toolchain installation/ABI validation and
the no-LVGL configuration remain open. Another engineer must be able to reproduce
the target build inputs and identify the exact board and memory map without
assuming vendor defaults.

No target image, flashing operation, DSI validation, PMP test, or A/B recovery
test is claimed by this manifest.
