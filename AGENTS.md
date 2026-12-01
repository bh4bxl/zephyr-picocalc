# PicoCalc CAS

PicoCalc CAS is a Zephyr application for a ClockworkPi PicoCalc with a Raspberry Pi Pico 2 W. The keyboard module publishes Zephyr input events. The app queues keystrokes in `main.c` and handles them on the main thread with LVGL. BC and DC share Gavin Howard's 7.0.3 interpreter source and keep independent sessions, drafts, and histories. File > Open runs SD-card scripts in the matching worksheet. Calculation errors play an embedded WAV. Graph samples functions in a separate BC session.

## Directory structure

- `boards/raspberrypi/picocalc/` contains board variants, devicetree, pinctrl, and runner configuration. `boards/raspberrypi/common/` holds shared Pico pinctrl and LED definitions.
- `modules/picocalc-keyboard/` contains the keyboard and battery driver. `modules/picocalc-snd/` contains the WAV decoder and PWM/DMA player. `modules/picocalc-psram/` contains the mainboard PSRAM driver. `modules/picocalc-st7365p/` contains the LCD driver. These modules provide devicetree bindings and load automatically from the app.
- `pico-calc/` is the Zephyr application. `CMakeLists.txt` lists its sources and `prj.conf` configures the build.
- `pico-calc/src/ui/` contains the worksheets, menus, and five-row file browser. Put shared colors and layout values in `theme.h` and `theme.c`. Keep the browser footer after the file list in the flex layout so it cannot cover rows.
- `pico-calc/src/storage/` prepares SPI0 for SD initialization, mounts FAT volumes, and reads filtered directory pages and complete scripts.
- `pico-calc/assets/error.wav` is embedded by CMake at build time.
- `pico-calc/src/bc/` contains the Zephyr adapter, worksheet API, and vendored BC/DC sources and notices under `upstream/`.

## Build and test

Use the external Zephyr west workspace with its virtual environment, CMake 3.28 or newer, Ninja, the Zephyr ARM SDK, and `picotool`. Adjust the paths below for your checkout. `BOARD_ROOT` points to the directory containing `boards/`.

```sh
cd "$HOME/zephyrproject"
source .venv/bin/activate
repo="$HOME/projects/zephyr"
build="$repo/pico-calc/build_pico2"

west build -b picocalc/rp2350a/m33_0/w -s "$repo/pico-calc" -d "$build" \
    -- -DBOARD_ROOT="$repo" -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
picotool uf2 convert "$build/zephyr/zephyr.elf" -t elf \
    "$build/zephyr/zephyr-rp2350.uf2" --family rp2350-arm-s
picotool info "$build/zephyr/zephyr-rp2350.uf2"
```

- Copy the converted UF2 to the Pico 2 W's BOOTSEL drive. Check UART0 at 115200 baud and verify typing, Esc/arrow/Enter navigation, theme switching, and battery status. In BC, `2^100` should print `1267650600228229401496703205376`. In DC, `2 3 + p` should print `5`.
- Enter `1/0` in BC to check WAV playback. Open a FAT-formatted SD card with folders, more than five scripts, and an unrelated file. Check that all five rows clear the footer, the unrelated file is filtered out, and both script types show their load message and output in the right worksheet.
- Run `west build -d "$build" -t ram_report` when changing memory use. `pico-calc/tests.yaml` is leftover Hello World metadata. Use the target build and hardware smoke checks for the app. Use `native_sim/native/64` harnesses for interpreter, FAT image, WAV decoding, or LVGL layout checks. These do not exercise the physical LCD, SD slot, or speakers.

## Constraints and workflow

- The main target is RP2350 Cortex-M33 with 4 MiB flash and 520 KiB RAM. The app currently leaves Wi-Fi disabled. The 320×320 ST7365P uses write-only SPI1 with DMA channels 0 and 1. LVGL renders in RGB565, and the driver packs RGB565 for the panel when COLMOD is 0x65. Keep the red/blue channel ordering aligned.
- The SD slot uses SPI0 with DMA channels 2 and 3, GPIO CS on GP17, and active-low card detect on GP22. Keep the initial clocks with CS deasserted. Mount FAT with VFAT long filenames read-only and without autoformat. File > Open accepts `.bc` and `.dc` scripts up to 16 KiB.
- WAV playback uses PWM slice 5 on GP26/GP27 and DMA channel 11. The player accepts 8- or 16-bit PCM, mono or stereo, from 8 to 48 kHz for about 250 ms. The player streams two 256-frame DMA buffers. The input WAV must stay valid until playback ends. Keep the LCD, SD, and audio DMA channels distinct.
- Mainboard PSRAM uses PIO1 with CS on GP20, clock on GP21, and Quad SPI data on GP2–GP5. Quad transfers use DMA channels 4 and 5. Help > PSRAM Benchmark overwrites and verifies only the last 1 MiB.
- The keyboard controller is at I²C1 address `0x1f` on GP6/GP7. Its register reads use separate write/read transfers with a delay. Keep battery reads serialized with keyboard polling. Keyboard BIOS 1.6 is the tested firmware.
- Keep LVGL and interpreter calls on the main thread. BC and DC share a 96 KiB SRAM arena with a PSRAM snapshot for the inactive interpreter. DC uses 64 KiB of the arena. Graph shares a 32 KiB arena with script loading. The port caps instructions per submission at 100,000, scale at 1,024, and worksheet output at 1,023 bytes.
- Follow the root `.clang-format` for project-owned C code (four spaces, no tabs). Use BH4BXL copyright and MIT SPDX headers for original code. Preserve the notices on Apache-licensed board files and the BSD-licensed BC/DC sources, and keep port changes behind `BC_PICOCALC` guards.
- Use a separate build directory or a pristine build when changing board variants. Edit source devicetree and Kconfig files directly. Build output, generated devicetree, and `compile_commands.json` should be regenerated. The root `.clangd` uses `pico-calc/build_pico2`. The root `.gitignore` excludes build directories and generated compile commands.
