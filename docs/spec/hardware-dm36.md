<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
<!-- Copyright (c) 2026 lyra XE1POC -->

# Baofeng DM-36 hardware

## 1. Board

The board marked DM36-C7000-V2.0 uses an HR_C7000, an FD6818B and a 240 × 320 color panel. The owner’s handset reported stock version DM36.NRFB.01.020 and bootloader BFUV36-V1. The programming jack carries the wired host link. USB-C on the battery supplies charging power. [HR_C7000 platform](https://github.com/joshuafuller/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/platform-hrc7000.md)

## 2. Reset and program flash

The application starts at 0x0300C000. The first 48 KiB of the 1 MiB program flash contain the factory bootloader. The linker reserves program flash from 0x030E8000 for the codec slot. A codec-free build boots and can exercise the user interface and debug link.

### 2.1 Codec windows

The NRFB.01.020 codec profile identifies the code and tables by hash. Tables load at 0x18000EFC and end at 0x18003E74. For DMR voice the owner can merge the codec from their matching program-flash backup. The repository contains the placement map and hashes. [Codec placement](codec-placement.md#hr_c7000-radios)

### 2.2 NRFB.01.015 program-flash backup

The additional NRFB.01.015 profile accepts a full 1 MiB program-flash read with independently checked code and table SHA-256 hashes. In the inspected backup, `BFUV36-V1` occurs at program offset `0x1D64` and `DM36.NRFB.01.015` at `0xACE28`. Its codec code lies at `0xC5CA8` for `0x14600` bytes and its tables at `0x714AC` for `0x2F78` bytes. The map uses the same seven entry offsets and three self references as the .020 map. All 81 table-address literals were checked against the .015 code, including nine not listed by the original .020 map. The stock run addresses are `0x16CDC` and `0x18000EFC`, confirmed from the startup copy loops. After accounting for the table-address shift and the non-codec regions documented for the 049 family, its codec bytes match the verified DM32.01.01.049 code.

The .015 code has a distinct hash and is matched by its own map, `dm36-nrfb-015`. Its slot uses stock tag 15 (`dm36-015`); it does not impersonate .020. Extracting, relocating and validating the slot can be checked offline. Physical startup, calibration and RF interoperability of a .015 handset still need a bench check. The program backup does not establish that handset's data-flash contents or board revision.

### 2.3 NRFB.01.026 table relocation

The NRFB.01.026 tools profile uses the web flasher's existing map and fingerprints. Its code lies at program offset `0xCA79C` for `0x14600` bytes; its table block at `0x750AC` for `0x2F78` bytes. The stock code runs at `0x16CDC`. Stock tables start at `0x18000F8C` and extend past the end of the application's reserved table window.

Slot creation rewrites the map's 82 table-address words to place the unchanged tables at `0x18000EFC`, then verifies the transformed code hash `8007343b8370d5c53cd93d6e2ab6e5513431675d4e2cc7a32c37dbae7bc1fa0c`. The slot retains tag 26 (`dm36-026`). The CPU's three self references still move at load time. Python and generated web metadata preserve both the original and transformed code hashes. Software fixtures cover all three stock profiles; the original .026 backup was unavailable for a new extraction with real bytes in this revision.

## 3. Wired programming

The programming jack uses UART0 at 115200 baud. Power up on the cable and use the debug link to read the board name and revision. The battery's USB-C socket provides no data link. For the first install, use the supervised boot-ROM stub procedure with verified backups of both flashes. The DM-36 board profile excludes the factory updater. [Board installation instructions](../../boards/dm36/board.toml)

## 4. GPIO

### 4.1 Boot state

The common initialization latches power, disables both PA selects, and mutes the amplifier. The board then applies its reset levels before setting the three final GPIO direction registers. The module enable at PTB16 and keypad backlight at PTB8 stay configured as outputs with their latches low. The board preflash host test exercises initial GPIO values and verifies the resulting levels and directions. [Board initialization](../../boards/dm36/io_init.h)

## 5. Controls

### 5.1 Knobs

The top channel encoder uses PTB7 and PTB6, with two transitions per detent. The separate volume/power knob is a potentiometer on ADC0. The firmware maps its measured taper to the speaker volume steps.

### 5.2 Keys

The keypad shares pins with the display. The two side keys have their own active-low inputs. The board pin definitions give the matrix ordering and GPIO assignments. [Board pins](../../boards/dm36/pins.h)

## 6. Module power

Firmware drives PTB16 low during board initialization to disable the fitted module. The board uses the programming cable for host traffic.

## 7. Display

The shared ST7789-class display driver drives the 240 × 320 panel over the i8080 bus. Verify the visible edges and backlight on the handset. [Panel reset and initialization](https://github.com/joshuafuller/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/display-st7789.md#reset-and-initialization)

## 8. Radio

The FD6818B provides the RF path for the HR_C7000 baseband. The rated bands are 136–174 and 400–470 MHz. The UHF tuning table permits reception through 480 MHz. The transmitter requires the factory calibration page and remains within the rated bands. Airband, broadcast and extended coverage entries are receive-only. [FD6818 bus timing](https://github.com/joshuafuller/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/rf-fd6818.md#bus-timing)

### 8.3 DMR receive and key-up

The measured UHF receive setting on the owner's handset is FD6818 register 0x48 = 0xB2F8 in DMR mode. The board sets the PA drive once at key-up without an initial boost. Absolute output power at each setting requires a wattmeter. The earlier conducted measurements used a build with a software PA drive ceiling. A bench that relies on that ceiling requires the image that implements and reports it.

### 8.4 Airband entry

On set-up B, airband entry writes bandwidth register 0x43 = 0x0048, then 0x47 = 0x6740, 0x4A = 0x5450 and 0x13 = 0x03FF. The sequence preserves volume register 0x48. In FM the gated AF word is 0x6042 when muted and 0x6142 when open.

### 8.5 TETRA wide branch

The chip is set-up B, so the core reads the wide path off the branch and not off the discriminator. Both numbers
below were swept on the handset against a live TETRA network, one at a time, reading the decode rate off the bench
rows. The AF word came first, because the level means nothing while the branch arrives misshapen.

| 0x47 | Decode rate | Symbol error |
| --- | --- | --- |
| 0x6440 | 14 % | 22 (not locked) |
| 0x4440 | 28 % | 22 |
| **0x2440** | **37 %** | **11** |
| 0x0440 | 35 % | 22 |

Bit 14 halves the rate wherever it is set. The chip's own word is in the driver, as every set-up B radio wants it.

| 0x48 | Measured level | Decode rate |
| --- | --- | --- |
| 0xB0FF | 815 | 37 % |
| 0xB0FE | 665 | 46 % |
| **0xB0FD** | **617** | **52 %** |
| 0xB0FC | 481 | nothing |

The measured level falls as the rate climbs, so the number the detector reports its branch against is not what this
path is short of. How hard the baseband is driven is this board's RF path, so the level is a board override
(`BOARD_RAW_48`). The offset keeps the family's: it has not been swept since the AF word was fitted.

## 9. Audio and power

### 9.1 Speaker route

PTB15 selects the audio source and PTB14 follows the radio mode. The FD6818 AF output is gated during FM receive. For direct analog speaker audio, FD6818 register 0x48 keeps its low nibble at 1 and advances bits 9–4 from 3 to 63 in increments of 4. All 16 settings produced increasing levels at the modem input in a receive-only bench sweep. When APRS takes that input, the firmware restores the APRS gain map. At step 0 the receive path keeps the speaker amplifier off, including when the APRS listener starts or stops with squelch open. DMR listening volume uses the HR_C7000 line-out gain and preserves the modem input level.

Airband uses the FD6818 AM demodulator and the HR_C7000 monitor path. The RF chip feeds the monitor at the ordinary midrange AF setting. Opening squelch enables codec playback, and a PCM beep temporarily takes the speaker. The knob sets the codec line-out gain for AM and decoded speech, including P25. Step 1 requests −31 dB and step 8 requests 0 dB. Step 0 gates the amplifier. These settings have host register tests. Speaker loudness on the handset still needs a listening check.

### 9.2 DMR receive hiss

In DMR the FD6818 AF output stays on because the modem demodulates it, and it also reaches the speaker amplifier after the volume control. With the amplifier on and no speech, the speaker line measured -55 dBFS. Muting the FD6818 AF output, or turning the amplifier off, brought it to the -97 dBFS floor. Cutting the codec output mid-call removed the voice but not the hiss. The former peak gate on decoded frames could mute soft speech along with the hiss, since the decoder's silent frames peak at 10–72 and a quiet voice is not far above that. The board now watches the mixed PCM queue in digital receive, which carries beeps as well as speech. Eight consecutive 20 ms blocks with peaks at most 72 and RMS at most 24 mute the speaker amplifier; any block above either threshold wakes it before FIFO playback. The gate applies only while that PCM alone holds the amplifier, and the volume knob can always mute the speaker. The modem input remains live. Hiss during speech and the thresholds for quiet voices need a handset check.

The wide path's numbers were fitted on another radio of this family, and this one camps on a cell at -83 dBm while only about a fifth of its blocks decode. The branch keeps set-up B's own measured level: deriving it from this radio's lower DMR word was wrong, because the two are not the same thing - the DMR word is what the chip puts into the baseband, which this radio is overdriven by, and the branch's is what reaches the converter, which at B0F8 arrived at 345 against the 2358 its pulse asks for, with nothing clipped. Three are movable on the radio (`CONFIG_TETRA_TUNE`, in the TETRA search menu, one press a place), and the level with them as a starting point: how far below the carrier the raw branch is tuned, in 50 Hz places around 3370 Hz; and the counts a kHz of deviation arrives in, in 25 count places around 1200. The receiver comes down and up at each press, because the last two are read when it opens. The decode rate stands beside each number, so one screen turns it and reads the result; it starts again from nothing at each press, so read it a few seconds later. The inverse and the symbol pulse are not movable: they are 16 and 200 numbers, and they only matter once these three are right.

### 9.3 ADC connections

ADC0 measures the volume knob and ADC2 measures the battery. This board does not supply a VOX hook. [Platform microphone level](https://github.com/joshuafuller/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/platform-hrc7000.md#microphone-level)

### 9.4 Battery scale

The owner's handset gave 103 ADC counts per volt. Verify the reading against a meter on another handset.

### 9.5 Volume taper

The board uses nine points from sweeps of the volume knob to interpolate its position. The host test checks the FM gain steps and the mute end of the range.

### 9.6 Broadcast receiver

The receiver uses PTA25 and PTA26 for the control bus and an active-low enable on PTA29.

## 10. Data flash

The owner's 16 MiB SPI NOR reported JEDEC ID 85 20 18. Populated stock ranges extended through 0x6E7FFF.

### 10.1 Calibration

The factory calibration is in the page pool below 0xC9000. The owner's handset had one page tagged 2 at 0x78000. A calibration reading from an earlier build is evidence for that handset only.

### 10.3 RadioFoundry storage

The DM-36 uses the [16 MiB data flash layout](https://github.com/joshuafuller/RadioFoundry/blob/4a85cf8a2f0d1bfa1884163a17853e8d80708083/docs/spec/platform-hrc7000.md#data-flash-layout). Its open-firmware region ends at 0xE00000. The next MiB stays reserved before the native codeplug at 0xF00000. Firmware writes and erases reject transactions that touch that gap.

## 11. Bring-up checks

Keep complete program- and data-flash backups before installing an image. The owner's integrated build has separate handset results. On this standalone build, check the wired link, display, keypad, both knobs, battery reading and calibration before any RF test. Check FM and DMR receive and transmit with a second receiver, voice with an owner-supplied codec, and power on a meter. [Handset results from the integrated build](https://github.com/RadioFoundry/RadioFoundry/pull/607#issuecomment-6942014561)
