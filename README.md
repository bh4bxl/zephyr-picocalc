# Zephyr for PicoCalc with Raspberry Pi Pico 2 W

This repository provides an out-of-tree Zephyr board port for the ClockworkPi PicoCalc with a Raspberry Pi Pico 2 W. The port includes the board definition, devicetree, pin assignments, and drivers for PicoCalc hardware. Use it with an existing Zephyr west workspace.

[PicoCalc CAS](pico-calc/README.md) is an application built on the port. It uses the display, keyboard, SD card, audio, and onboard PSRAM to provide BC and DC worksheets, function plotting, and script execution.

## Repository layout

| Path | Contents |
| --- | --- |
| [`boards/raspberrypi/picocalc/`](boards/raspberrypi/picocalc/) | Board variants, devicetree, pin configuration, and flash/debug runners |
| [`modules/picocalc-keyboard/`](modules/picocalc-keyboard/) | I²C keyboard and battery driver |
| [`modules/picocalc-snd/`](modules/picocalc-snd/) | PCM WAV playback over PWM and DMA |
| [`modules/picocalc-psram/`](modules/picocalc-psram/) | Quad SPI PSRAM driver with DMA |
| [`modules/picocalc-st7365p/`](modules/picocalc-st7365p/) | ST7365P display driver with RGB565 output over SPI and DMA |
| [`pico-calc/`](pico-calc/) | PicoCalc CAS application |

## Build PicoCalc CAS

From your Zephyr west workspace, activate its virtual environment and set `repo` to the absolute path of this checkout.

```sh
cd "$HOME/zephyrproject"
source .venv/bin/activate
repo="$HOME/projects/zephyr"
build="$repo/pico-calc/build_pico2"

west build -b picocalc/rp2350a/m33_0/w -s "$repo/pico-calc" -d "$build" \
    -- -DBOARD_ROOT="$repo"
picotool uf2 convert "$build/zephyr/zephyr.elf" -t elf \
    "$build/zephyr/zephyr-rp2350.uf2" --family rp2350-arm-s
```

Hold **BOOTSEL** while connecting the Pico 2 W over USB, then copy `$build/zephyr/zephyr-rp2350.uf2` to the BOOTSEL drive. See the [PicoCalc CAS guide](pico-calc/README.md) for controls and hardware checks.

## Use the board port in another Zephyr app

Build for `picocalc/rp2350a/m33_0/w` and set `BOARD_ROOT` to this repository, which contains the `boards/` directory. Add the paths under `modules/` to `EXTRA_ZEPHYR_MODULES` before `find_package(Zephyr)` so Zephyr can load their devicetree bindings and build the drivers enabled by your app. The [PicoCalc CAS CMake configuration](pico-calc/CMakeLists.txt) shows how to register the board driver modules.

See the [board guide](boards/raspberrypi/picocalc/doc/index.md) for board variants and debugging, and [AGENTS.md](AGENTS.md) for development conventions.

## License

Project-owned code uses the [MIT license](LICENSE). Zephyr-derived files and vendored BC/DC code retain their respective license notices.
