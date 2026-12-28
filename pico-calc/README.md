# PicoCalc CAS

PicoCalc CAS is a Zephyr calculator for the ClockworkPi PicoCalc with a Raspberry Pi Pico 2 W. It provides separate BC and DC worksheets, function plots, and a browser for running calculator scripts from SD card or internal flash.

The app uses LVGL for the display and loads the board's ST7365P display, keyboard, audio, and PSRAM driver modules from [`../modules/`](../modules/). The keyboard controller uses I2C1 at address `0x1f` on GP6 (SDA) and GP7 (SCL).

## Build and flash

Build from the external Zephyr west workspace with its virtual environment, CMake 3.28 or newer, Ninja, the Zephyr ARM SDK, and `picotool`. Adjust `repo` to the absolute path of this checkout. `BOARD_ROOT` points to the directory containing `boards/`.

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

Hold BOOTSEL while connecting the Pico 2 W's USB port. Copy `$build/zephyr/zephyr-rp2350.uf2` to the BOOTSEL drive.

## Check UART output

Open the PicoCalc UART console at 115200 baud, 8 data bits, no parity, and one stop bit. Press and release A, Enter, and Up. The log should show a press followed by a release for each key, with codes 30, 28, and 103, respectively. Hold A for a second and release it. The driver should emit one press and one release. Repeated "Keyboard poll failed" messages indicate a failed I2C transaction with the keyboard controller.

## Calculator worksheets

The app starts in BC. Enter `2+3*4` to get `14`, or `2^100` for an exact integer result. Variables and functions persist between submissions. Enter `quit` to reset the BC session.

Enter `1/0` in BC to check the error sound. The embedded `assets/error.wav` should play when the worksheet displays the error. The player accepts short PCM WAV clips (8- or 16-bit, mono or stereo, 8 to 48 kHz, up to about 250 ms). Successful calculations are silent.

Press Esc to open the menu bar. Use Left and Right to switch between File, Setting, and Help, Up and Down to select an item, and Enter to confirm. Select File > DC to open the reverse Polish calculator. Enter `2 3 + p` to add two numbers and print `5`. DC keeps its stack and registers between submissions. Enter `q` to reset the DC session.

Each worksheet keeps its own draft and the last 16 history entries. Use Left and Right to move the cursor, Backspace to delete the previous character, and Up and Down to scroll history. Open Setting > Theme to choose Light or Dark. Open Setting > Font to select the System and Content fonts independently. Use Up/Down to select a row, Left/Right to change its font, Enter to save, and Esc to cancel. PicoCalc starts with the Light theme and Zephyr’s default font unless saved preferences exist. The title bar shows the battery percentage and charging status. Help > BC and Help > DC show the built-in references.

The last 512 KiB of onboard flash contains 32 KiB of NVS settings at offset `0x380000` and a 480 KiB LittleFS partition at offset `0x388000`. Zephyr mounts it at `/lfs` on boot and formats the partition if mounting fails. A full flash erase clears both partitions.

BC and DC share a 96 KiB SRAM arena. BC can use all 96 KiB and DC uses 64 KiB. Switching away from a live worksheet saves its interpreter heap to PSRAM, so the switch requires working PSRAM. History also uses PSRAM when available. If a history write fails, the worksheet keeps new entries in internal RAM. Worksheet state lasts for the current firmware session.

See the [BC/DC port documentation](src/bc/README.md) for supported features and limits.

## Plot a function

Choose File > Graph, type an expression in `x` such as `x^2-4`, `y = sin(x)`, or `sqrt(x)`, and press Enter. The plot starts with both axes spanning −10 to 10. Press `+` to halve the range or `-` to double it. Use the arrow keys to pan. Esc returns to the worksheet.

Use BC operators and math functions such as `s(x)`, `c(x)`, `l(x)`, and `e(x)`, or the graph aliases `sin(x)`, `cos(x)`, `log(x)`, `exp(x)`, and `atan(x)`. Angles are in radians and `log` is the natural logarithm. The plot skips undefined samples and uses a separate BC session, so plotting preserves your worksheet variables and functions.

## Open a script

Choose File > Open, then select **SD card** or **Internal flash**. The browser shows five entries per page and lists folders and `.bc` or `.dc` scripts. Use Up and Down to move and Enter to open a location or folder or run a script. Left goes to the parent folder or returns to the location list from the volume root. Esc closes the browser. Leaving the SD card unmounts it. Each location remembers its last folder, page, and selection until the PicoCalc restarts.

On the SD card, press **F2** to copy the selected script to the root of internal flash. An existing file with the same name is preserved. In internal flash, press **Del** on a script, then **Enter** to delete it or **Esc** to cancel.

The browser mounts FAT volumes read-only and supports VFAT long filenames. Scripts up to 16 KiB run in the matching worksheet's current session. The history shows the filename followed by any output or interpreter error.

## Benchmark onboard PSRAM

Choose Help > PSRAM Benchmark to overwrite and verify the last 4 MiB of the PicoCalc mainboard's 8 MiB PSRAM. The dialog reports write and read throughput in KiB/s or the first failure. Esc closes the dialog.

The test covers byte offsets `0x400000` through `0x7FFFFF`. Worksheet history and inactive interpreter heaps occupy lower addresses and stay outside the test range.

The driver uses Quad SPI with DMA and can fall back to single-bit SPI. The UART line `PSRAM using Quad SPI with DMA` reports the selected burst size and PIO divider. The supported quad combinations are 128 bytes at 37.5 MHz, 64 bytes at 37.5, 25, or 18.75 MHz, and 32 bytes at 18.75 MHz.

## Licensing

Project-owned code is copyright (c) 2026 BH4BXL and uses the MIT license in the repository's [LICENSE](../LICENSE). Apache-licensed Zephyr-derived files retain their existing notices, with the license in [LICENSES/Apache-2.0.txt](../LICENSES/Apache-2.0.txt). The vendored BC and DC code uses the license and notices in `src/bc/upstream/`.
