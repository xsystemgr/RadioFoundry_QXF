<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# DJ-MD5 bring-up guide

Alinco DJ-MD5 — GD32F303VGT6 MCU (Cortex-M4, 120 MHz) + SCT3258 DMR baseband.

Hardware reference: [docs/spec/hardware-djmd5.md](../spec/hardware-djmd5.md), which holds what this radio does
differently and where each fact came from; the family's shared facts are in
[hardware-anytone.md](../spec/hardware-anytone.md). The DJ-MD5 is the AnyTone AT-D868UV rebadged, so the board is an
AnyTone-family board. The measured sibling to compare against is [d878uv-bringup.md](d878uv-bringup.md).

## Status

| Item | Status |
|------|--------|
| APP_BASE (bootloader size) | ✅ 0x08004000 — confirmed from stock loader analysis |
| Flash protocol | ✅ Anytone UPDATE command, single-byte 0x06 ACK, 32-byte blocks |
| Bootloader entry | ✅ PF1 + PF2 held at power-on (top and lower side keys) |
| RF front-end chip | ✅ RDA1846S (U200, QFN32-5×5) — from parts list |
| FM receiver chip | ✅ RDA5802N (U800, QFN24-4×4) — from parts list |
| EEPROM | ✅ TC58CVGOS3HRA1G (U204, 256 Kbit, WSON8) |
| SCT3258 wiring (HPI) | ✅ driver skeleton complete; bootloader blob needed (§3) |
| Display panel | ✅ ZEL1008 (flex cable, 32-pin 0.5 mm pitch at J204) — no external controller IC |
| Display controller | ✅ ST7735S-compatible; init sequence extracted from stock (§5) |
| Keypad matrix | ⚠️ schematic confirmed; mapping needs verification on hardware |
| Display driver (GPIO bit-bang, ST7735S) | ✅ driver complete; color test binary available (§5) |
| Backlight PWM (TIMER7 CH1N on PB0) | ✅ confirmed; APB2ENR bit 13 for TIMER7 |
| First boot (green LED) | ✅ firmware flashes and runs; green LED confirms execution |
| Receive GPIO pair (AT1846S 0x1F) | ✅ GPIO0 low, GPIO7 high — **the opposite of the AT-D878UVII's**, chosen by ear on 2026-12-29 (see below) |
| Receive tuning voltage (PA6) | ✅ the swept table plus 128 counts (`RXTUNE_OFFSET`), by ear at 438.975 MHz; VHF unconfirmed |
| Receiver sensitivity | ✅ **12 dB recovered 2026-12-29** by driving PC4 low in receive: −73 dBm on a DMR call a Baofeng UV-17 beside it read at −76, where before it read −85 |
| Antenna path (PC4) | ✅ driven low to receive, high to transmit — it was left floating in receive |

Firmware flashed and confirmed running (2026-12). Green LED lights on power-on.

### The receive GPIO pair, 2026-12-29

`rf_gpio.h` arrived from the AT-D878UVII carrying that radio's pair — GPIO0 high, GPIO7 low, which recovered 70 dB
there (`d878uv-bringup.md` session 43) — and a citation to a session of *this* radio's bring-up that does not exist.
So the pair had never been tried here.

Two images were built differing in nothing but the pair, and one repeater was listened to through each. **The
inverse — GPIO0 low, GPIO7 high — was the clearer**, and is what `rf_gpio.h` now holds.

One radio, one repeater, by ear. That is less than a measurement, and more than the inherited pair ever had here.
A level reading cannot settle this: an earlier sweep scored candidates on RSSI alone and chose on noise
([hardware-djmd5.md](../spec/hardware-djmd5.md) 8).

### The antenna path, 2026-12-29

With the pair above settled, this radio still read **9 dB below** a Baofeng UV-17 beside it on the same DMR call:
−85 against −76. That figure was already written down for the sibling: driving **PC4** high costs *about 9 dB* and
"moves the antenna path toward the transmitter" ([d878uv-bringup.md](d878uv-bringup.md) session 42).

Here PC4 was driven high to transmit and **left a floating input the rest of the time**, so in receive it sat
wherever the board left it. Driven low in `rx()`, the same call read **−73 dBm**: 12 dB recovered, and 3 dB better
than the reference radio.

`PA4` and `PA5` are still floating inputs that nothing ever drives. Neither has been tried.
Display under active bring-up; use the color test binary (§5.1) to verify the panel.

---

## 0. Before anything

1. **Back up flash** with the stock loader (`DJ_Firmware_Update.exe`) before making any
   changes. The stock tool reads back the current image. Keep the `.bin` somewhere safe —
   it is the only recovery if an image does not boot.
2. Confirm update mode works with stock firmware: hold **PF1 + PF2** (top side key and lower
   side key) while pressing Power On. Release when the radio enumerates as
   `GD32 Virtual ComPort in FS Mode` (USB ID 28E9:018A) on the host.
3. Build and flash:

   ```sh
   make BOARD=djmd5
   python3 tools/rfoundry/rfoundry-cli.py flash --board djmd5 build/djmd5/rfoundry_djmd5.bin
   ```

   Or use the rfoundry GUI (`tools/rfoundry/loader_gui.py`), which shows the bootloader
   instructions and finds the COM port automatically.

---

## 1. What is confirmed from hardware analysis

### 1.1 MCU

- **GD32F303VGT6** — LQFP100, Cortex-M4, 120 MHz, 1 MB flash, 96 KB SRAM.
- Crystal Y200: 12.000 MHz (confirmed from service manual §5).
- RTC crystal Y201: 32.768 KHz.
- U203 is the MCU designator; U204 is the external EEPROM.

### 1.2 Flash layout

| Region | Address | Size | Notes |
|--------|---------|------|-------|
| Bootloader | 0x08000000 | 16 KB | Stock Alinco bootloader (read-only) |
| Application | 0x08004000 | ~1008 KB | RadioFoundry image |

APP_BASE 0x08004000 is confirmed: the stock loader sends `UPDATE`, receives a single
`0x06` ACK, then writes 32-byte blocks starting at this address.

### 1.3 RF front-end

- **RDA1846S** (U200) — covers both VHF (144–148 MHz) and UHF (430–440 MHz) bands.
  Controlled by the GD32F303 via I²C (service manual circuit confirms `RDA1846/LHF-TX`,
  `RDA1846/VHF-TX`, `RDA1846/A-RX`).
- **RDA5802N** (U800) — FM broadcast receiver (87.5–108 MHz). I²C bus,
  controlled via `FM/I2C-SDA` / `FM/I2C-SCL`. Not related to DMR operation.

### 1.4 RF module pin map (from service manual schematic, sheet 3)

The MCU drives the RDA1846S via a parallel HPI-style interface shared with the SCT3258:

| MCU signal | Purpose |
|-----------|---------|
| HPIDATA[7:0] | 8-bit parallel data bus to SCT3258 |
| HCSN | SCT3258 chip-select |
| HRDN | SCT3258 read strobe |
| HWRN | SCT3258 write strobe |
| HOBIB | SCT3258 output buffer indicator |
| INT0 | SCT3258 interrupt |
| NIMI | SCT3258 NIM interface |
| RSIN | SCT3258 reset input |

Exact MCU pin assignments are in `boards/djmd5/pins.h`.

### 1.5 Display

The LCD panel part number is **ZEL1008** (service manual teardown page).
The panel appears as a ~2.4-inch color TFT, connecting via a 32-pin 0.5 mm pitch FPC
cable at connector J204 (designator in the LCD & GPS sub-board section).

**There is no discrete display controller IC** in either the main board or LCD sub-board
parts lists. The controller is integrated in the ZEL1008 panel module.

Confirmed from stock binary static analysis (v2 handoff, 2026-12):

| Item | Value |
|------|-------|
| Transport | GPIO bit-bang 8080 parallel, 8-bit data bus |
| Data pins | D0-D7 = PE7-PE14 (ODR read-modify-write, mask 0x807F, shift 7) |
| DC | PB10 (low=command, high=data) |
| RESET | PB11 (active low) |
| CS | PB12 (active low) |
| WR | PB13 (active low, write strobe) |
| PE15 | Held LOW (stock clears in GPIO init; role unconfirmed) |
| Backlight | PB0 → TIMER7 CH1N (AF PP), period=4095, prescaler=3 |
| Controller | ST7735S-compatible |
| MADCTL | 0xE8 (MX+MY+MV+BGR) → landscape: 160 columns × 128 rows |
| COLMOD | 0x55 (16-bit RGB565, high byte first) |
| Full-screen window | 2A: 0..159 (cols), 2B: 0..127 (rows) |

**TIMER7 note:** on GD32F30x the advanced timer at 0x40013400 is TIMER7, not TIM1.
TIM1 is at 0x40012C00 (APB2ENR bit 11). TIMER7 uses APB2ENR bit 13.

See `boards/djmd5/display_djmd5.c` for the full driver and init sequence (extracted
verbatim from stock binary at 0x08031822).

### 1.6 Keypad

The 16-key keypad (S1–S16 on the LCD sub-board) connects to the main board via PCJ
(key connector). The service manual parts list gives the key functions:
UP, FUNC, 1, DN, 2, ESC, 3, 4, 7, *, 5, 8, 0, 6, 9, #.

Backlight LEDs D1–D7 are driven from PB0 (service manual §6).

### 1.7 LEDs

| Color | Function | MCU pin |
|-------|---------|---------|
| Blue | Digital RX | PE4 |
| Green | Analog RX | PE3 |
| Red | TX | PE2 |

---

## 2. Build

```sh
make BOARD=djmd5
```

The normal build includes the full display driver (ST7735S-compatible, GPIO bit-bang).
For a minimal display-only test with no RTOS or SCT3258 initialization:

```sh
make BOARD=djmd5 DJMD5_COLORTEST=1 BUILD=build/djmd5-colortest
```

See §5.1 for the expected result. To confirm the main firmware is running, the green LED
lights immediately on power-on (driven from `board_early_init()`).

---

## 3. SCT3258 bootloader blob

The SCT3258 requires a 2048-byte (1024-word) bootloader downloaded via HPI at every
power-on. This is Wuxi Sicomm proprietary firmware and is **not stored in this
repository**.

**Acquisition procedure (clean-room; no disassembly):**

1. The stock GD32F303 firmware downloads the bootloader via HPI on each power-on.
2. Attach a logic analyser to HCSN, HRDN, HWRN, HPIDATA[7:0] and HOBIB.
3. Power the radio from stock firmware. Capture the first HPI write burst after HCSN
   asserts (before the first HOBIB pulse). The 2048 bytes transferred are the bootloader
   in MSB-first word order.
4. Store as `boards/djmd5/sct_boot.c` (not checked in; listed in `.gitignore`):

```c
// SPDX-License-Identifier: LicenseRef-Proprietary-WuxiSicomm
// SCT3258 bootloader — not redistributable; acquired from hardware under fair use.
#include "sct3258.h"
const uint8_t sct3258_bootloader[SCT_BOOT_BYTES] = { /* 2048 bytes */ };
```

5. Add `boards/djmd5/sct_boot.c` to `BOARD_DIRS` in `board.mk` and uncomment
   `-DSCT3258_BOOT_BLOB_AVAILABLE=1` in `MCU_DEFS`.

---

## 4. First real boot sequence

With the bootloader blob in place:

1. Flash: `make BOARD=djmd5 && rfoundry flash build/djmd5/rfoundry_djmd5.bin`
2. Power on. `board.c → djmd5_sct_poweron()` will:
   - Assert SCT_RESET, power SCT3258, release reset, download bootloader.
   - Wait up to 500 ms for the boot banner `84 A9 61 00 02 20 17 01`.
3. Green LED on → SCT3258 running.
4. Red LED → banner timeout; check HPI wiring and the 12.288 MHz crystal on the SCT3258.

---

## 5. Display bring-up

The display subsystem (transport, controller, backlight) is confirmed from stock binary
static analysis. The driver in `boards/djmd5/display_djmd5.c` implements the full init
sequence extracted from stock 0x08031822 and the full-screen flush from 0x08023682.

### 5.1 LCD color test (bare-metal, no RTOS, no SCT3258)

A standalone color test binary cycles red → green → blue → white at 1.5 s per color,
with backlight at full brightness. Use this to verify the display subsystem independently
of the full firmware.

```sh
make BOARD=djmd5 DJMD5_COLORTEST=1 BUILD=build/djmd5-colortest
python3 tools/rfoundry/rfoundry-cli.py flash --board djmd5 \
    build/djmd5-colortest/rfoundry_djmd5.bin
```

Expected result:
- Backlight lights immediately on power-on.
- Screen cycles: solid red → solid green → solid blue → solid white → repeat.
- Green LED on (init running).

If backlight is dark: check PB0 wiring; TIMER7 at 0x40013400 must have APB2ENR bit 13
set (not bit 11). If screen shows no image but backlight is on: check PE7-PE14 data bus.

### 5.2 After color test passes

1. Confirm full firmware display works (`make BOARD=djmd5`).
2. Update `board.toml` `[hardware]` `display` and `gallery` fields.
3. Run `make -C tests/host ui-gallery` and commit the updated PNGs.

---

## 6. Keypad matrix verification

The keypad schematic shows a matrix with rows from the MCU driving LEDs and columns
read back. Verify the matrix by toggling rows and reading columns while pressing each
key. Update `boards/djmd5/keypad_djmd5.c` with the confirmed row/column mapping.

---

## 7. Known gaps (TODO before `bringup → alpha`)

| Gap | File to edit |
|-----|------------|
| Display on hardware (color test must pass) | `boards/djmd5/display_djmd5.c` |
| SCT3258 bootloader blob acquired | `boards/djmd5/sct_boot.c` (gitignored) |
| Keypad matrix confirmed | `boards/djmd5/keypad_djmd5.c` |
| CTCSS/DCS: wire `rx_tone` to SCT3258 analog sub-audio path | `boards/djmd5/radio_djmd5.c` |
| Audio codec path: identify I²C codec on SCT3258 PIO0/PIO1 | `drivers/codec/` |
| WORK_MODE field byte layout confirmed against SCT3258 datasheet | `drivers/modem/sct3258/sct3258.c` |
| RDA1846S calibration procedure | `boards/djmd5/radio_djmd5.c` |

---

## 8. Useful references

- Service manual: Alinco DJ-MD5 service manual (PDF, Scribd ID 588935462)
  - §5 Control Circuit: MCU U203 (GD32F303VGT6), EEPROM U204 (TC58CVGOS3HRA1G)
  - §6 Display Circuit: PB0 → key backlight LEDs; PE4/PE3/PE2 → blue/green/red LEDs
  - §7 Power Supply: U101 (5 V boost), U102/U103 (3.3 V LDOs)
  - Parts list row 719: U200 = RDA1846S; row 734: U506 = SCT3258TD; row 735: U800 = RDA5802N
- Flash protocol: `tools/rfoundry/rfoundry/anytonecdc.py` (UPDATE command, 0x06 ACK)
- Board config: `boards/djmd5/board.mk`, `boards/djmd5/board.toml`
- Pin definitions: `boards/djmd5/pins.h`
