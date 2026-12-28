<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# Alinco DJ-MD5 hardware

The DJ-MD5 is the **AnyTone AT-D868UV rebadged**: GD32F303VGT6, SCT3258 DMR baseband, AT1846S, an ST7735S-class
128x160 panel on an 8-bit 8080 bus and an SPI NAND. The family's shared facts are in
[hardware-anytone.md](hardware-anytone.md); this page holds only what differs on this radio, or what was read on
one. The bring-up record is [docs/testing/djmd5-bringup.md](../testing/djmd5-bringup.md).

## Where these facts come from

Three sources, and the table below says which applies to each line.

| Mark | Source |
|---|---|
| **radio** | Read on a DJ-MD5 running RadioFoundry: a screen, an LED, a key, a probe's own report |
| **stock** | A hardware description handed to the project from a static analysis of the vendor V1.13e application, done outside this project. The image is not in the tree and was not read here. Each line carries the confidence that analysis gave it |
| **family** | [hardware-anytone.md](hardware-anytone.md), and so not specific to this radio |

A **stock** line is a candidate until a **radio** line agrees with it. Several below already do.

## 1. Where this radio differs from the AT-D878UVII

These are the lines that cost the port time, because the family's other handheld does each one differently.

| Role | DJ-MD5 | AT-D878UVII | Source |
|---|---|---|---|
| **SPI NAND chip select** | **PE2**, active low, idle high | PB8 | stock, high |
| **USB D+ pull-up** | **PE1**, high = connected | PE2 | stock, high |
| **Power** | **holds itself on: PC3 high**, let go to switch off; **PA0** high is the switch asking | no hold line, the volume knob cuts the supply | stock, high |
| **PTT** | **high = held**, its own line with an external pull-down | low = held | radio |
| **Display layout** | **128x160, MADCTL 0xC8** (MY, MX, BGR, **MV clear**) | 160x128 with MV set | radio |
| **NAND size** | **1 Gbit, 1024 blocks** | 2 Gbit, 2048 blocks | stock, high |
| **Keypad drive lines** | **PE7-PE12**, six rows | PE7-PE14 | stock, and the radio found rows 0-5 only |
| **Small keys P1, P2** | **PA13, PA14**, direct inputs | on the matrix | stock, high for the pins |
| **I2C** | SCL PB6, SDA PB7 | swapped | family (the 868 page) |

PB8 reads as an input in the stock application, so it is not the chip select here. PE2 idle high also explains a
**radio** observation that looked like something else at the time: two builds that stopped holding PE2 high left the
screen dead. Whether that is the NAND being held selected or a second role for the pin is not established.

## 2. Pin map

Confirmed on the radio unless the source column says otherwise.

| Bus or signal | Pins | Source |
|---|---|---|
| LCD 8080: data / RS / CS / WR / RESET / backlight | PE7-PE14 / PB10 / PB12 / PB13 / PB11 / PB0 | radio |
| LCD RD | PE15, held high | family, unconfirmed; the stock application also drives it outside display work |
| **SPI NAND: CS / CLK / MOSI / MISO** | **PE2** / PB14 / PB15 / PA15 | stock, high |
| AT1846S: SCLK / SDIO / SEN | PB3 / PB4 / PB5 | radio (the chip answers) |
| SCT3258 HPI: data / CS / WR / RD / HOBIB / RSTN | PD8-PD15 / PD2 / PD3 / PD4 / PD5 / PD6 | radio (the baseband boots) |
| SCT3258: PIO1 strap / enables | PC12 / PA8, PC6 | family |
| Keypad drive | PE7-PE12 | stock; the radio found rows 0-5 |
| Keypad sense | PC5 (bit 0), PB1 (bit 1), PB2 (bit 2), pull-ups, low = closed | radio |
| **PTT** | **PA10, high = held** (the family reads it low), its own line with an external pull-down | radio |
| P1 / P2 | PA13 / PA14, direct, active low | stock |
| Channel knob | PC8, PC9 quadrature | family |
| **USB connect** | **PE1**, high = connected | stock, high |
| USB D- / D+ | PA11 / PA12 | family |
| **Power hold / switch sense** | **PC3** high = on / **PA0** high = shut down | stock, high |
| LED: red / green / third | PE4 / PE5 / PE3, active high | radio for red and green; the third colour is not established |
| Battery | PC1, ADC channel 11, divider 4:1 | stock; not wired up or read on the radio |
| Volume knob | PC2, ADC channel 12 | family |

PA13, PA14 and PA15 are SWD and JTAG pins: `board_early_init` calls `mcu_swd_release()`, so a debugger connects
only under reset.

## 3. The keypad

Each printed row of keys is one matrix row, and its three columns fall on the sense lines in the order bit 0,
bit 2, bit 1. The keypad's **fourth column (star, 0, hash) is not a column of the matrix**: those three share row 5.
Read on the radio, one printed key at a time, with `CONFIG_KEY_PROBE`.

| Row | sense bit 0 | sense bit 2 | sense bit 1 |
|---|---|---|---|
| 0 | — | DOWN | — |
| 1 | MENU | UP | EXIT |
| 2 | 1 | 2 | 3 |
| 3 | 4 | 5 | 6 |
| 4 | 7 | 8 | 9 |
| 5 | star | 0 | hash |

**PTT is not on the matrix.** Read with the key probe against each drive-line state: at rest it reads low whether
the drive lines are pulled low, released high or left floating, and held it reads high in all three. So the key has
a line of its own, the board pulls it down and the key takes it high — the opposite of the family's other handheld.
The board pulls the pin the way the key is not, so a connection that comes apart reads released.

Read before this was settled, the radio transmitted at rest, which looked like a PTT that stuck through a
transmission and would not release. The start-up rule saved it from keying at power-on: the line has to read
released once before it can key (gotchas.md 16.3), so the first press armed it and the inversion only showed after
that, which is what made the fault look like a latch.

**Open:** star and hash both read as bit 1 and cannot share it; star is taken as bit 0, by the order every other row
follows. Rows 6 and 7 answered no key, which agrees with the stock analysis putting the drive lines at PE7-PE12.

## 4. Display

**MADCTL `0xC8`** — MY, MX, BGR, **MV clear** — with a **128x160** layout, read on the radio. Every type the
`st7735` driver offers sets MV, which is what the family's other boards need and what leaves this panel turned, so
the board applies the correction `0x68` over the driver's `0xA0` and a `_Static_assert` keeps the two in step. The
stock application's own value is reported as `0xE8` initially with a separate path writing `0x08`; the radio
disagrees with both, and the radio wins.

## 5. The SPI NAND

**1 Gbit: 2048-byte pages, 64 spare bytes, 64 pages per block, 1024 blocks** (stock, high). The stock application
accepts manufacturer **0xC8** (GigaDevice) and **0x98** (Toshiba/Kioxia); it does not compare the device byte, so
the exact part is not established.

**READ ID framing differs by family** (stock): GigaDevice answers `0x9F` with 3 bytes; Toshiba/Kioxia wants `0x9F`
followed by one more byte and answers 2. The extra byte's value is not established. RadioFoundry's driver sends
`0x9F 0x00` and reads 2, which matches the Toshiba/Kioxia form.

Block protection: the stock application reads feature `0xA0`, ANDs with `0x83` and writes it back, clearing bits
2-6. No startup write to feature `0xB0` was identified, so on-die ECC is left at its power-on default. No dedicated
reset, retry loop or NAND-specific startup delay was identified.

**No supply enable or external reset was found in the stock NAND initialization.** That is high confidence for what
the initialization does, not proof that no board-level dependency exists.

### What RadioFoundry keeps there

The store's two ranges sit at the **top of whatever part is fitted**: the board asks for `write_from_top`, and
`boards/anytone_family/nand_store.c` moves its own ranges down to match, so one image serves a 1 Gbit and a 2 Gbit
radio. The vendor's own records are far below:

| Record | Byte address | Block |
|---|---|---|
| Calibration, primary | `0x02F60000` | 379 |
| Calibration, fallback | `0x02F80000` | 380 |
| Settings, A and B | `0x02501000` / `0x02521000` | 296 |

The sector layer judges a block blank before it uses one, so a range landing on vendor data is refused, not erased.

### Calibration tables

Offsets from the calibration record's base, 1 MHz spacing (stock, high for the lengths and indexing). **The UHF
tables hold 121 entries, not the 81 the 868 page gives.** Physical power-level ordering is not established, and
these are the storage format, not frequencies the radio may transmit on.

| Table | Offset | Entries | Range |
|---|---|---:|---|
| UHF, power 1-4 | `0x0200`, `0x0280`, `0x0300`, `0x0380` | 121 | 400-520 MHz |
| VHF, power 1-4 | `0x0400`, `0x0440`, `0x0480`, `0x04C0` | 39 | 136-174 MHz |

## 6. USB

The GD32's USB device core has no D+ pull-up of its own. On this radio **PE1 high** makes the host see the device
(stock, high). The 48 MHz clock is **IRC48M**, which `platform/gd32f30x/clock.c` already selects. The stock
application resets the USB peripheral and clears its interrupt and address state before connecting, and its
disconnect waits about a second.

## 7. Audio — not settled

| Pin | What is reported | Confidence |
|---|---|---|
| PA7 | Low disables the audio, high enables it, in some paths | stock, medium-high. The 868 page calls the same pin a mute, high = muted — the two disagree |
| PE0 | Starts low, switched as the radio changes state, probably audio | stock, medium. **Not** established as a supply rail |
| FM vs decoded voice | PA7 and PE0 are candidates; PE15 is also driven outside display work | stock, low |

Nothing here is wired up in the board yet.

## 8. The receive baseband tap

Every software digital mode (P25, NXDN, YSF, APRS receive) needs the receiver's demodulated baseband at an MCU pin.
The SCT3258 demodulates DMR and plays the voice itself, so the MCU never sees it on a DMR channel.

| Fact | Confidence |
|---|---|
| **PC0 (ADC channel 10) is an audio-band receive input**, not a supply or thermistor line | stock, high. The stock DTMF decoder samples it, correlates a 128-sample window against quadrature references, and its eight phase increments resolve to the standard DTMF frequencies within rounding error. A supply monitor would not carry that computation |
| The stock ADC runs channels 10, 11 and 12 as one continuous regular scan on ADC0 with circular DMA into three halfwords, software-triggered, sample time 55.5 cycles | stock, high |
| Stock consumers do **not** buffer a waveform: a timer interrupt reads whatever the DMA last deposited | stock, high |
| The stock signaling rates are 9,023.9 Hz (DTMF) and 11,200.3 Hz (an interval-counting mode). There is no 16 kHz stock stream | stock, high for the timer constants; medium-high for the rates, which assume the nominal 120 MHz clock |
| The stock DTMF path keeps only the top 8 bits of each reading. That is a software choice, not an ADC limit — all 12 bits are available | stock, high |
| PC1 is the battery reading and PC2 the volume control, both on the same scan | stock, high |

### AT1846S register 0x58 — the filter bypass

| Mode | Register 0x58 | Register 0x40 |
|---|---|---|
| Analog FM receive | `0x8085` | `0x0030` |
| Digital receive | `0x80E5` | `0x0031` |

The difference is exactly `0x0060`: bits 6 and 5 bypass the voice high-pass and low-pass filters, and bit 7, set in
both, bypasses pre/de-emphasis. So the stock firmware asks the RF chip for a **flatter audio output on a digital
channel** than on an FM one. That is the register to reach for when a software mode needs flat baseband, and the
first thing to try before touching the board.

Confidence: high for the written values, medium-high for the field meanings, which come from the AT1846S
programming guide rev 1.4.

### What was looked for and not found

| Question | Answer | Confidence |
|---|---|---|
| Does any register explicitly route a raw discriminator signal to a pin? | None identified. Register `0x3A`'s upper field is **transmit** input selection, not receive output routing, so it is not the AT1846S counterpart of the D578UV's AF routing register | medium, a negative search |
| Does the MCU ever read raw samples or symbols out of the SCT3258? | Nothing found. The host port carries a framed packet protocol whose payloads were not shown to be samples; no packet type or chip address was identified as raw PCM, discriminator or symbol data. Absence of evidence, not proof | medium, a negative search |
| Is there a spare ADC-capable pin for a wire? | None can be certified: every external ADC channel on the part is configured for something in the stock firmware. A board survey, not firmware, would settle it | high for the pin uses, unknown for actual spare nets |

What is still unproven is the part that firmware cannot answer: **the analog path itself**. Whether PC0 carries a
flat, unmuted, usefully biased signal during a digital channel, and what its response is above the signaling band,
needs a scope on the radio. Audio reaching the pin for DTMF does not establish bandwidth or DC behavior.

### What is wired for it

`CONFIG_TETRA=y` (off by default, and GPL — `core/tetra/README.md`) builds `boards/djmd5/tetra_djmd5.c`, which
offers the board's TETRA hooks (`board_t.tetra_start`, `tetra_stop`, `tetra_poll`, `tetra_state`). The generic screen
behind them is **Tools > TETRA**, and it shows three rows: whether the engine has the signal, how close the symbols
sit to a quadrant as a percentage, and the carrier offset once locked.

Opening the screen starts the receiver and leaving it puts the front end back, so the wide filter word TETRA needs
(`0x58` = `0x80E5`, `djmd5_rf_wide_audio`) is in force only while someone is looking, and the radio receives as it
always does the rest of the time. The tap runs at 32 kHz for this, against 16 kHz elsewhere. It costs about 28 KB of
flash and 12 KB of RAM, which takes this board to 92 % of its RAM.

This was on the first line of the diagnostics page until the mode had a screen of its own; the page carries no TETRA
line now.

### What the full TETRA mode would cost here, measured

The screen above is a reading of the engine, not the mode M17Forge runs: that one (`core/radio/radio_tetra.c`,
`core/ui/ui_tetra.c`) scans, holds a cell and its neighbors, keeps groups and memories, and plays speech. It takes one
block from the shared engine memory for all of it - receiver state, scan, sample ring, speech ring and its own task's
stack - which measures about **26.9 KB** at the sizes it uses (rx 7,736 B, scan 744 B, ring 8,192 B, speech 4,096 B,
stack 6,144 B).

Today's engine costs 12.4 KB of static memory, which that block would replace, so the real increase is about 14.5 KB.
Measured against this radio's 96 KB (2026-12-29):

| Build | RAM free |
|---|---:|
| `CONFIG_TETRA=y` as it stands | 8,656 B |
| and `CONFIG_BT=n CONFIG_BT_AUDIO=n CONFIG_BT01=n` | 8,656 B - Bluetooth is not built on this board, so it frees nothing |
| and `CONFIG_APRS=n CONFIG_SATELLITE_TLE=n CONFIG_DUAL_WATCH=n` | 11,812 B |
| and `CONFIG_NET_HTTP=n CONFIG_HOTSPOT=n CONFIG_USB_NETWORK=n` | 11,812 B - these cost flash here, not RAM |

So it does not fit as an addition. It fits as **a TETRA image instead of an APRS and satellite one**, and only with the
sample ring halved from 128 ms to 64 ms, which leaves about 3.4 KB. That is a build this radio's owner chooses, not
something a default image grows into.

The task's stack living inside that block is what makes even this possible: a stack of its own would be more static
memory again, and this platform builds without FreeRTOS software timers (`configUSE_TIMERS 0`), so there is no timer
task to borrow instead.

Read it with the page's own cautions in mind: a lock is not a carrier (a tap reading a constant locks and reports no
error at all, because a phase that never moves sits on a step as well as any other), the offset rails at its limit on
a pin carrying nothing, and `n` is the one number that says whether any sample arrived.

The scale the engine is given, `DJMD5_TETRA_CPK`, is **a guess at 1000 counts per kHz**: nothing on this radio has
been measured. The symbol layer cannot recover that from the signal, so a wrong figure reads as no lock.

### Stepping the RF chip's GPIOs on the air

The receive GPIO word in `rf_gpio.h` was measured on one radio on one band (432.775 MHz), and the stock firmware
moves two of its bits with the band, so which word each band wants is open. A bench build
(`make BOARD=djmd5 CONFIG_BENCH_DIAG=y`) puts what is still open on this radio under **Tools > Board bench**, in one
image rather than one image an experiment. OK steps the row under the cursor, held steps it back, and each takes
effect at once:

| Row | Steps through | What it answers |
|---|---|---|
| `rx`, `tap n` | — | the readings, kept at the top: a radio's screen does not hold the whole list, and a meter that scrolls away is no use while something is being turned |
| `GPIO0` `GPIO3` `GPIO4` `GPIO6` `GPIO7` | hi-z, its own function, low, high | `rf_gpio.h` was measured on one band, and the stock firmware moves GPIO7 and GPIO4 with the band |
| `0x58` | `fm`, `digital`, `flat` | the voice filters the stock firmware bypasses on a digital channel (above). A flat path is what a software mode needs |
| `tap` | off, 8k, 16k, 32k | what the receive tap can carry, without an image for each rate |
| `tx 44` | the gain's nibble | transmit level, tried between key-ups |
| `sweep rf` | OK runs it, OK again stops it | holds each of the sixteen GPIO0 and GPIO7 pairs for 300 ms and finishes on the best, scored as the chip's level less half its noise reading: level alone picks whichever setting hears the most noise, which is not the same as hearing the signal best. It shows the level and the noise it settled on |
| `sweep tune` | the same | the same along PA6, -2048 to 2048 in steps of 128 |
| `tune` | PA6, 128 a step either way | `rxtune.h`'s points were swept on the AT-D878UVII's front end, not this one |

Nothing is stored: the radio comes back on what it was built with, and a value that proves better belongs in the
source with what was heard written beside it.

### What the receiver turned out to be

The receiver is **not deaf**, and the figure that said it was had nothing behind it.

Measured against a reference radio on the same repeater at the same moment (2026-12-28): this radio read **-99 dBm**
and a Baofeng UV-17 beside it read about **-95 to -90 dBm** on 438.975 MHz. A few dB between two different signal
meters is agreement, so the front end, the receive GPIO word carried over from the AT-D878UVII and the band filters
are all doing their job. The earlier reading of -48 dBm from a handheld in the same room says the same thing: a
receiver 50 dB short does not produce it.

What was wrong was quality, not level, and the offender was the **front end's tuning voltage**. `rxtune.h`'s points
were swept on the AT-D878UVII's front end, and this radio's sits 128 counts above them. Found by ear on a live
repeater: the recovered audio was cleanest at `tune` +128, while the level barely moved across the whole range.
`RXTUNE_OFFSET` in `rxtune.h` carries it, and `rxTuneTest` pins what it comes to.

**One radio, one frequency, UHF.** A constant bias is the simplest reading of a front end that differs from the one
that was swept, but VHF has not been listened to and may want a figure of its own.

### What the sweep could not do, and why

Two sweeps were run over the receive GPIO pair before the tuning voltage was suspected, and neither could have found
anything, for reasons worth recording:

- **It scored on signal level, and the fault did not change the level.** A tuning voltage 128 counts off wrecks the
  recovered audio and leaves the level where it was. No amount of scoring in dBm reaches that; an ear reaches it in
  a minute. Pick the instrument for the quantity.
- **A run with nothing on the channel compares one noise floor against another** and answers with whichever setting
  was noisiest, which is worse than no answer because it looks like one. Two runs did exactly this and returned
  -80 dBm and -98 dBm, two measurements of nothing. The rows say `no signal` now and leave the radio as they found
  it.
- **Both rows shared one result slot**, so whichever sweep ran last appeared against both. Two rows showing
  `best -98 n17` read as two measurements agreeing when there had only ever been one. Each row keeps its own now.

The sweeps remain in the bench for the question they can answer - which candidate hears a steady carrier loudest -
and the signal has to be present for the whole run, since a carrier that comes and goes is scored as whichever
setting it arrived on. Analog or digital makes no difference: what is measured is the carrier, not what rides on it.

The AT-D878UVII's [bring-up log](../testing/d878uv-bringup.md) is still worth reading, because it records what did
**not** move that radio's floor, which is most of the board.

### Where to start

1. Confirm the chain end to end at the **stock rate** first: sample PC0 at about 9,024 Hz and decode a DTMF
   transmission. A known signal proves the pin, the ADC and the plumbing in one step, before an unknown one is asked
   to prove anything.
2. Then try 16 kHz, and the `0x58` bypass, as two separate changes.
3. Measure PC0 and the AT1846S audio output with a scope under both FM and digital receive before considering a wire.

## 9. The vendor package

| File | Size | What it is |
|---|---:|---|
| `.CDD` | 723,380 B | the raw Cortex-M application, base `0x08004000`, no encryption observed |
| `.CDI` | 278 B | a download descriptor: the image's filename, load address and length |
| `.spi` | 51 B | package metadata: the model and version strings and a length |

None of the three is a NAND dump, so none carries a radio's factory calibration.

## 10. Open questions

1. The NAND's exact part and device ID, its spare geometry and its ECC configuration — read them off the radio.
2. Whether any board-level line has to be driven before the NAND answers.
3. The audio routing: PA7's polarity and what PE0 does.
4. Which of star and hash is sense bit 0.
5. The third LED's colour, and the battery divider and reference, measured rather than assumed.
6. Whether PC0 carries flat baseband during a digital channel, and what register, if any, makes it so — see
   [section 8](#8-the-receive-baseband-tap). This gates every software digital mode.
