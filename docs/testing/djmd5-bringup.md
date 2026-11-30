<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# DJ-MD5 bring-up guide

Alinco DJ-MD5 — GD32F303 MCU + SCT3258 DMR baseband.

## Status

Port skeleton complete (`boards/djmd5`, `platform/gd32f30x`, `drivers/modem/sct3258`).
The following items are needed before a first working build:

| Item | Status |
|------|--------|
| RF front-end chip identification | ❌ unknown |
| Pin map verification (continuity test) | ❌ needed |
| SCT3258 bootloader blob | ❌ not in repo (see §3) |
| Display chip identification | ❌ unknown |
| Keypad matrix mapping | ❌ placeholder |
| APP_BASE confirmation (bootloader size) | ❌ placeholder (0x08010000) |

---

## 1. Hardware analysis checklist

Before flashing anything, complete these measurements on a donor radio:

1. **GD32F303 package** — confirm 100-pin LQFP or 144-pin LQFP; affects pin numbering.
2. **RF chip**: desolder shield can, photograph top, read markings. Likely candidates:
   - RFAXIS RDA1846S / RDA1846T (common in Chinese DMR portables)
   - Alinco custom ASIC (less likely on cost grounds)
3. **SCT3258 wiring**: with radio powered off, continuity from SCT3258 HPI pads to MCU:
   - HPIDATA[7:0], HCSN, HRDN, HWRN, HOBIB (verify against `pins.h` PA[0:11])
   - SCT3258 PIO1 pull: LOW for Intel mode, HIGH for Motorola mode (drives driver flag `motorola_mode`)
4. **Display**: identify chip from PCB or service manual. Update `display_djmd5.c`.
5. **Power key / latch**: confirm PIN_POWER_LATCH (PD14) with logic analyser at power-on.
6. **SCT3258 clock**: confirm 12.288 MHz crystal on the SCT3258 (not 12.0 MHz, which would miss the ×5 PLL target).

---

## 2. Build

```sh
make BOARD=djmd5
```

The build will fail until `SCT3258_BOOT_BLOB_AVAILABLE` is defined and
`boards/djmd5/sct_boot.h` exists (§3).

To build a stub image with no SCT3258 (LED blink, UART console only):
```sh
make BOARD=djmd5 EXTRA_DEFS="-DDJMD5_NO_SCT=1"
```
*(Add a `#ifdef DJMD5_NO_SCT` guard in `radio_djmd5.c` around the `djmd5_sct_poweron()` call.)*

---

## 3. SCT3258 bootloader

The SCT3258 requires a 1024-word (2048-byte) bootloader downloaded via HPI at every power-on.
This bootloader is Wuxi Sicomm proprietary firmware and is **not stored in this repository**.

Acquisition procedure (clean-room; do not read from a disassembly):
1. The bootloader resides in the SCT3258's on-chip flash at address 0x0000 (first 1024 words).
2. Using a JTAG probe on the GD32F303 during the DJ-MD5 boot sequence, capture the HPI
   write burst between `HCSN` assertion and the first `HOBIB` pulse. The 2048 bytes written
   are the bootloader in MSB-first word order.
3. Store the blob as `boards/djmd5/sct_boot.c` (not checked in; listed in `.gitignore`):

```c
// SPDX-License-Identifier: LicenseRef-Proprietary-WuxiSicomm
// SCT3258 bootloader — not redistributable; acquired from hardware under fair use.
#include "sct3258.h"
const uint8_t sct3258_bootloader[SCT_BOOT_BYTES] = { /* 2048 bytes */ };
```

4. Add `boards/djmd5/sct_boot.c` to `BOARD_DIRS` in `board.mk` and define
   `-DSCT3258_BOOT_BLOB_AVAILABLE=1` in `MCU_DEFS`.

---

## 4. First boot sequence

With bootloader in hand and pins verified:

1. Flash the image via the GD32F303's built-in DFU or via SWD.
2. Power on. The boot sequence in `board.c → djmd5_sct_poweron()` will:
   - Assert SCT_RESET, power-on SCT3258, release reset, download bootloader.
   - Wait up to 500 ms for the boot banner `84 A9 61 00 02 20 17 01`.
3. If `djmd5_led(true, false)` appears (green LED on), the SCT3258 is running.
4. If red LED → banner timeout; check HPI wiring and clock.

---

## 5. SCT3258 bring-up diagnostic

Add `DJMD5_SCT_DIAG=1` to the build (not yet implemented) to enable a UART console that
dumps every SCT3258 packet sent and received. This traces WORK_MODE ack, CARRIER_READY and
RSSI (SQ_LEVEL) to confirm the RF–baseband link before testing on air.

---

## 6. Known gaps (TODO before `bringup → alpha`)

- RF driver: `stub_rf_rx/tx/pa/lna` must be replaced with the real RF chip driver.
- Display driver: implement `display_djmd5.c` once chip is identified.
- Keypad matrix: confirm row/column assignments and implement full scan.
- CTCSS/DCS: wire `rx_tone` to the SCT3258 analog sub-audio path (`SCT_FLD_ANALOG_FEATURE`).
- Audio codec path: SCT3258 PIO0/PIO1 drive an external codec via I²C simulation; identify
  the codec chip and wire it up (I²S master is on SCT3258 Serial Port 1).
- WORK_MODE field format: the exact byte layout of the WORK_MODE (0x18) field data was not
  confirmed from the full CT3258 Packet Interface document (pages 20+). The placeholder in
  `sct3258_set_work_mode()` uses `{mode, slot, cc}` — verify against the datasheet §1 field
  table once the full document is available.
