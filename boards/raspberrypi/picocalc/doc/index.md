# PicoCalc board

## Overview

The PicoCalc board definition targets the Raspberry Pi Pico 2 and Pico 2 W. See the [Raspberry Pi Pico series documentation](https://www.raspberrypi.com/documentation/microcontrollers/pico-series.html).

The RP2350 SoC has two Cortex-M33 cores and two Hazard3 (RISC-V) cores. Zephyr supports builds targeting either CPU architecture, but currently runs on one core only; running code on the second core is not supported.

## Hardware

- Dual Cortex-M33 or Hazard3 processors at up to 150MHz
- 520KB of SRAM, and 4MB of on-board flash memory
- USB 1.1 with device and host support
- Low-power sleep and dormant modes
- Drag-and-drop programming using mass storage over USB
- 26 multi-function GPIO pins including 3 that can be used for ADC
- 2 SPI, 2 I2C, 2 UART, 3 12-bit 500 ksps analog-to-digital converters (ADCs), 24 controllable PWM channels
- 2 Timer with 4 alarms, 1 AON Timer
- Temperature sensor
- 3 Programmable IO (PIO) blocks, 12 state machines total for custom peripheral support
  - Supports user-programmable high-speed I/O and can emulate SD card or VGA interfaces
- Infineon CYW43439 2.4 GHz Wi-Fi chip (Pico 2 W only)

### Supported Features

See the [board definitions](../board.yml) and [devicetree configuration](../) for variants and enabled peripherals.

The 320×320 ST7365P panel uses write-only SPI1 with DMA. LVGL renders directly into two-byte RGB565 buffers. For the board's COLMOD setting of `0x65`, the driver packs the pixels in the panel's component and byte order before starting SPI DMA. ClockworkPi identifies the controller in its [display specification update](https://github.com/clockworkpi/PicoCalc/commit/0090c0237a1796054cd1a74f58985dab71897f5f). Panel register values follow the [zeptoforth PicoCalc initialization](https://github.com/tabemann/zeptoforth/blob/master/extra/common/st7365p_8_common.fs).

### Connections and IOs

See the [PicoCalc pinctrl definitions](../picocalc-pinctrl.dtsi) and the [Raspberry Pi Pico series documentation](https://www.raspberrypi.com/documentation/microcontrollers/pico-series.html) for pin assignments.

## Programming and Debugging

[The board runner configuration](../board.cmake) defaults to OpenOCD. Use Raspberry Pi's OpenOCD fork for RP2350 support.

With `board_root` set to the absolute path of this repository, run these commands from your Zephyr checkout to build and flash the Blinky sample for the Pico 2 target.

```sh
west build -b picocalc/rp2350a/m33_0 samples/basic/blinky -- -DBOARD_ROOT="$board_root"
west flash --openocd /usr/local/bin/openocd
```

For the Pico 2 W, use the Wi-Fi shell example below.

### Wi-Fi Firmware Setup

Before building applications that enable Wi-Fi on the Pico 2 W, you must fetch the required Wi-Fi firmware blobs. The Infineon CYW43439 chip requires proprietary firmware and CLM (Country Localization Module) files.

Run the following command to download these blobs:

```sh
west blobs fetch hal_infineon
```

This command downloads the necessary firmware files from Infineon's repositories, including:

- `43439A0.bin` - Wi-Fi firmware for CYW43439
- `43439A0.clm_blob` - Country localization data

You only need to run this command once per workspace. Without these blobs, the build will fail with CMake errors about missing firmware files.

### Building Wi-Fi Applications

After fetching the blobs, you can build Wi-Fi applications:

```sh
west build -b picocalc/rp2350a/m33_0/w -d build-wifi samples/net/wifi/shell \
    -- -DBOARD_ROOT="$board_root"
west flash -d build-wifi --openocd /usr/local/bin/openocd
```
