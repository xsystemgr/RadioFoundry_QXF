<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->

# RT-880 (iRadio UV98-Plus) — RadioFoundry port

Custom open-source firmware for the **RT-880 / iRadio UV98-Plus** handheld transceiver,
based on the [RadioFoundry](https://github.com/RadioFoundry/RadioFoundry) core.
Branch: `research/rt880-port` on fork `xsystemgr/RadioFoundry_QXF`.

> **Status:** Active development. FM TX/RX and the GOGUFW messenger work on hardware.
> HF/SSB reception is functional at the chip level but the front-end enable GPIO is not yet identified.

---

## Hardware

| Component | Part | Notes |
|---|---|---|
| MCU | AT32F423 (Cortex-M4F) | 48 MHz HICK, 256 KB flash, 48 KB RAM. App base `0x08002800`. |
| RF chip A | BK4819 (CS4087XC) | Idle control chip. Bus: PC8 CLK / PC7 CS / PC6 DATA. |
| RF chip B | BK4819 (CS4087XC) | Active receiver + transmitter. Bus: PF6 CLK / PA8 CS / PC9 DATA. |
| HF receiver | Si4732-D60 | 150 kHz – 30 MHz AM/SW/SSB. I2C: PC0 SCL / PC1 SDA. Power: PC5. Addr: 0x11. |
| Display | ST7789 | 240×320, driven at 120×160 logical (2× scale). Portrait. |
| Flash | W25Q32 (Winbond) | 4 MB SPI-NOR. CS: PB12 / SCK: PB13 / DO: PB14 / DI: PB15. |
| USB serial | CP210x | USB-C → USART6 (PA11 TX / PA12 RX, 115200 8N1). Used for CPS. |
| Antenna relay | K200 (Omron G6K-2F-Y) | UV/HF antenna switch. Driven by Q119/DTC114EE from PF0. |

Both BK4819 chips must respond with ID `0x4819` on power-up; a mismatch halts init.

---

## What works (confirmed on hardware)

| Feature | Notes |
|---|---|
| FM RX VHF/UHF | 136–174 MHz, 400–470 MHz. Squelch, RSSI. |
| FM TX VHF/UHF | Voice modulation. REG 0x58/0x59 FSK disarm required before keying. |
| AM airband RX | 108–137 MHz. **RX-only** — aviation safety, non-negotiable. |
| Dual VFO | A/B VFO with independent frequencies. |
| CTCSS/DCS sub-tones | TX sub-tone applied; RX detector armed. |
| GOGUFW messenger | FSK text messaging between radios. Default build. |
| Battery indicator | ADC1 ch7 (PA7), divider 300K/47K. Formula: `Vbatt = raw×347/47`. |
| Settings storage | Stored in W25Q32 at 0x3F0000 (above stock calibration area). |
| Codeplug | 128 channels at 0x3E0000. Blank-safe (refuses to adopt if not 0xFF). |
| CPS over USB-C | USART6/CP210x. Ping + radio info confirmed. Web CPS tool included. |
| Analog-only menus | DMR/hotspot/APRS entries hidden. Tools shows Scan, Diagnostics, Battery. |

---

## HF / Si4732 (partially working)

| Item | Status |
|---|---|
| I2C communication | ✅ Working |
| SSB patch upload | ✅ 1979 lines streamed OK (P1 in diagnostics) |
| BFO, mode display | ✅ AM / LSB / USB shown correctly |
| Antenna relay (K200/PF0) | ✅ Switched on HF VFO entry |
| HF signal reception | ⚠️ **–107 dBm with/without antenna** |

**Root cause of deaf HF:** an unknown GPIO must enable the HF front-end power supply
(`HF-RXPOWER-EN`). The Si4732 chip itself is functional (patch loads, I2C responds,
demodulator runs) but no RF signal reaches it. The GPIO is not directly on a labelled
MCU pin in the schematic — it likely routes through an I2C port expander (U509/U510).

The `v75ui` firmware includes a **PIN stepper** (first line on the Diagnostics page):
press `1`+`3` simultaneously to cycle through 18 candidate pins one at a time.
Tune to a known SW broadcast frequency with an antenna connected. The step that
makes the RSSI rise is the missing GPIO.

Build the HF image with `HF=1` (see below).

---

## Building

Requires `arm-none-eabi-gcc` on PATH (or under `~/opt/arm-gnu-toolchain-*`).

```sh
# Normal build (FM + messenger + codeplug editor, ~93.7% RAM)
make -f boards/rt880/Makefile RT880_VER=v63 image

# HF build (Si4732 + SSB, includes PIN stepper bring-up aid)
make -f boards/rt880/Makefile HF=1 RT880_VER=v75ui image

# LNA finder build (VHF/UHF preamp pin finder via Diagnostics)
make -f boards/rt880/Makefile LNA_FIND=1 RT880_VER=v63-lnafind image

# Host unit tests
make -f boards/rt880/Makefile test
make -f boards/rt880/Makefile test-hf    # Si4732 driver mock test
make -f boards/rt880/Makefile test-msg   # messenger packet/store test
```

Flash the resulting `.bin` at address **`0x08002800`** using the stock bootloader.
The normal and HF builds use separate build directories (`build/rt880-lab` and
`build/rt880-lab-hf`).

---

## Known open items

| Item | Notes |
|---|---|
| HF front-end GPIO | Use the v75ui PIN stepper to identify it |
| VHF/UHF sensitivity ~30 dB low | LNA/preamp enable pin not yet found; use `LNA_FIND=1` build |
| Codeplug editor untested on HW | Needs a real Load/Save to confirm the `D` protocol round-trip |
| PTT pin unconfirmed | TX works; the PTT key's MCU pin is not mapped yet |

---

## CPS / web tool

The web CPS tool (`rt880_web_cps.html`, delivered separately) is a standalone
single-file Web Serial application. It connects to the radio via USB-C and provides:

- Radio info and full 4 MB flash backup
- Hex explorer
- Protocol console
- **Codeplug editor:** load/edit/save channels and zones, export/import JSON

No plugin or driver is required beyond the CP210x USB driver (usually auto-installed).

---

## Key pin assignments

| Signal | Pin | Notes |
|---|---|---|
| BK4819-B CLK | PF6 | Receiver/TX chip |
| BK4819-B CS | PA8 | |
| BK4819-B DATA | PC9 | |
| Si4732 SCL | PC0 | **Never drive as GPIO** |
| Si4732 SDA | PC1 | **Never drive as GPIO** |
| Si4732 PWR | PC5 | **Never drive as GPIO** |
| Antenna relay | PF0 | High = HF path (K200/Q119) |
| Speaker gate | PF8 | High = speaker on |
| Audio mute | PC4 | High = muted |
| ANC power | PC3 | Low = mic routed to TX chip |
| PTT RX line | PA7 | Low = RX audio on speaker path |
| W25Q32 CS | PB12 | SPI-NOR flash |
| USART6 TX | PA11 | CPS to PC (USB-C/CP210x) |
| USART6 RX | PA12 | CPS from PC |
| Battery ADC | PA7 / ch7 | ADC1 ordinary ch7 |

---

## References

- [AT32F423 Reference Manual](https://www.arterychip.com/download/RM/RM_AT32F423_EN_V2.03.pdf)
- [AT32F423 register definitions](https://github.com/ArteryTek/AT32F423_Firmware_Library/blob/master/libraries/drivers/inc/at32f423_crm.h)
- [BK4819 register list](https://alfaexploit.com/files/BK4819V3Registers_List_20201218.pdf)
- [PU2CLR Si4732 Arduino library](https://github.com/pu2clr/SI4735) — SSB patch source
- [nicFW documentation](https://github.com/nicsure/nicFW880_950_Docs) — AT32F423 and BK4819 notes for the RT-880
- [AT32F423 PC13 errata](https://arterytek.com/file/download/2228)
- `docs/spec/hardware-rt880.md` — full hardware investigation notes
- `claude/ports-history.md` — full session history and port decisions

---

*This is not a supported release. See [RadioFoundry](https://github.com/RadioFoundry/RadioFoundry) for the upstream project.*

---

## Ελληνικά / Greek

### RT-880 — Τι κάνει αυτό το firmware

Custom firmware ανοιχτού κώδικα για τον πομποδέκτη **RT-880 / iRadio UV98-Plus**,
βασισμένο στον πυρήνα RadioFoundry. Αντικαθιστά το εργοστασιακό firmware με
περισσότερες λειτουργίες και καλύτερο interface.

### Τι δουλεύει (επιβεβαιωμένο στο hardware)

- **FM λήψη/εκπομπή** VHF/UHF — φωνή, CTCSS/DCS
- **AM λήψη airband** (108–137 MHz) — μόνο λήψη, ποτέ εκπομπή
- **GOGUFW messenger** — FSK μηνύματα μεταξύ radios
- **Dual VFO** — δύο ανεξάρτητες συχνότητες
- **Ένδειξη μπαταρίας** — βαθμονομημένη μέτρηση
- **Αποθήκευση ρυθμίσεων** — παραμένουν μετά την απενεργοποίηση
- **Κανάλια (codeplug)** — 128 κανάλια, επεξεργασία μέσω web εφαρμογής
- **CPS μέσω USB-C** — σύνδεση PC για προγραμματισμό

### HF / Βραχέα (μερικώς λειτουργικό)

Ο chip Si4732 επικοινωνεί, το SSB patch φορτώνεται επιτυχώς, αλλά
**δεν μπαίνει σήμα** γιατί ένα άγνωστο GPIO που τροφοδοτεί το HF front-end
δεν έχει ταυτοποιηθεί ακόμα. Χρησιμοποιήστε τον **PIN stepper** στην
οθόνη Diagnostics (πρώτη γραμμή) για να το βρείτε: πατήστε `1`+`3` μαζί
για να κάνετε κύκλο στους 18 υποψήφιους pins ενώ ακούτε SW σταθμό.
