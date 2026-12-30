<!-- SPDX-License-Identifier: MIT -->

# Air band AM receive and broadcast FM receive

Status: written, not yet tested on a radio (2026-10-22). What the radios RadioFoundry supports can do on the aeronautical
VHF band (AM, 108-137 MHz) and FM broadcast (65-108 MHz), and how RadioFoundry does it on any radio that has the hardware.
Both are receive only and need no menu: the frequency decides. An FM channel or the VFO in the air band is received
in AM; one in the broadcast band plays on the broadcast receiver. A channel or the VFO can also be set to AM elsewhere,
and to narrow FM in the broadcast band (3.4).

## 1. Which radios

A radio has air band receive when its build has `CONFIG_AM_RX` and its board sets `CAP_AM_RX` and `rx_am`, and
broadcast receive when it has `CONFIG_BCAST_FM` and sets `CAP_BCAST_FM` and `board.bcast`. Which radios do is in
[feature-matrix.md](../feature-matrix.md) (`am_rx`, `bcast_fm`), generated from the boards. A radio's own facts (pins,
audio path, open questions, bring-up checks) are on its hardware and bring-up pages.

## 2. Chips

| Chip | Air band AM | Notes |
|---|---|---|
| FD6818 | yes (inferred) | BK4819 class: the AF output type in 0x47 bits 11:8, type 7 = AM on the BK4819 (Apache-2.0 UV-K5 firmware). Unconfirmed on the FD6818 until a radio's bring-up |
| BK4819 | yes | the same register, documented |
| AT1846S | no | FM and the DMR baseband modes only (datasheet, our driver) |

| Broadcast tuner | Driver |
|---|---|
| RDA5807M | `drivers/bcast/rda5807m` (4.2) |
| RDA5802N | none checked yet; the RDA5807M driver may serve it after a bring-up check |

## 3. Air band AM

### 3.1 Representation: derived from the frequency, codeplug unchanged

The open-firmware CPS codeplug has no AM modulation, and RadioFoundry keeps the standard format as long as possible. So AM is not
stored: **an FM channel or the VFO tuned inside 108-137 MHz is received in AM** on a radio that can. This is how
most radios with an air band behave, it needs no CPS change, and qdmr can program air channels today (as FM
channels in that range). The band is an ITU allocation, the same everywhere, so the range is a core constant
(`RADIO_AM_LO_HZ` / `RADIO_AM_HI_HZ` in `core/radio/radio_am.h`), not a board value. A DMR channel in the range is
received in AM too: `tune()` sets `view.ch.mode` to FM in the air band and the broadcast range (`radio_listen_band()` in
`core/radio/radio_bands.h`), the VFO's own mode with it, and RREQ_MODE refuses DMR there. The codeplug keeps the stored mode. AM anywhere else is a choice (3.4).

The Codeplug Editor follows the same rule (`listenBand()` in `site/static/js/codeplug/model.js`, with the air band and
65-108 MHz for broadcast): a channel with its RX frequency in either band is RX Only with TX on RX, whether RX was
typed, read from the radio or imported (`followListen()`), so the channel list, the exports and the image written show no
other TX frequency. No radio transmits there: a TX frequency typed in either band (channel list, Bulk Edit or channel
form) is refused with `editor.err.tx_listen` and the old one kept. A channel read or imported with only its TX
frequency in either band is RX Only, with that TX cell left shown and open so it can be corrected. The channel list
shows the mode the radio uses and otherwise grays and blanks the TX frequency, TX tone and power of an RX Only
channel; the channel form also grays the TX timeout, VOX and the tone burst. The Problems list warns about a DMR channel in either band.

### 3.2 Behavior

| Item | Behavior |
|---|---|
| When | `CONFIG_AM_RX`, the board has `CAP_AM_RX` and `board.radio->rx_am`, and the channel's or the VFO's RX frequency is in [108, 137) MHz, whatever its stored mode (3.1) |
| Tuning | `tune()` calls `rx_am(hz, bw)` instead of `rx()`; if the board refuses, FM as before. `view.am` says AM is on |
| Transmit | refused with `TXDENY_AM` whenever `view.am`, and for any TX frequency in the air band on an AM radio (split channels, DMR channels, the VFO, the data service, the hotspot's frequencies) |
| Squelch | in AM the board's `status()` gives `noise` on the FM noise scale (larger = weaker) from the reading that tells a carrier from an empty channel in AM, so the levels and hysteresis are the FM ones (3.3). `view.noise` holds that value in AM. Scan uses the same value |
| Sub-audio | ignored in AM (`tone_needed()` is false, the tone counts as heard) |
| Steps | `radio_req_vfo_step_size()` (RREQ_VFO_STEP_SIZE, stored in `settings_t.vfo_step_hz`; 0 is auto, the default: 25 kHz at width 25K or in AM, else `RADIO_VFO_STEP_HZ`, recomputed on every view change, with `view.vfo_step_auto` set; Settings › Talk › VFO step); 8333 means the exact 8.33 kHz grid (n x 25/3 kHz, `radio_am_step_833()` snaps and steps without drift; in the menu and the radio core with `CONFIG_AM_RX`); 25 kHz is a plain step |
| Band table | the board lists the air band as an RX-only band ({108000000, 136000000, false} after the VHF TX band) |
| Saving | the channel editor makes a copy whose RX lands in an RX-only band of the table (New from current, a typed RX) RX only, and FM in a listen band (the air band on a radio with AM receive, the broadcast receiver's range), so it saves as is; a DMR copy in a listen band is refused ("Receive only band: set FM"). In another receive-only band a DMR copy stays DMR, RX only ([ui.md](ui.md) 2.1). The codeplug stores a listen band's channel as an FM channel |
| Mode tile | DMR is refused: "AM only in the air band" |
| Screen | "AM" in place of "FM" for the mode on Home, in the strip, on the mode tile and in the channel list, and in dual watch for each pane on its own (the pane, the strip for the selected one, "AM signal", the picker). Home's chips are "Air Band AM" and the squelch level (no tone, width or power). PTT shows "Air band: receive only" |

### 3.3 Board contract (hal_radio.h)

`rx_am(hz, bw)` tunes and receives AM; the board leaves AM at the next `rx()` or `set_mode()`. `tx()` is never called
while AM is on. NULL = no AM. In AM `status()` gives:

- `noise` on the squelch's scale (larger = weaker; the core opens below 64 at level 1 down to 40 at level 9), from
  whichever reading of its receiver tells a carrier from an empty channel in AM. Only the board knows its receiver's
  readings, their scale and the gain it runs at, so the board makes the value.
- `rssi_dbm`, the signal level with any gain the receiver took off added back.
- `tone_ok`: anything (the core takes it as true).

On an FD6818 (`fd6818_set_am`, `fd6818_am_status`, `fd6818_am_noise`):

| Part | AM | FM |
|---|---|---|
| 0x43 receive filter | `FD6818_BW_AM` = 0x0048, the narrowest (about 1.7 kHz) | 0x3028 / 0x4008 or the board's |
| 0x47 AF output | 0x6740, type 7 (AM) | 0x0140, type 1 (FM) |
| 0x13 receiver gain | a gain loop: 0x03FF (full gain) at each tune, then stepped through a 42-entry table to keep a signal's 0x67 reading just under 142 (down one step at 1-9 dB over, down at once by the excess less 8 dB at 10 dB or more; up one step per reading after 30 readings without a cut or a reading within 6 dB) | the board's FM word, written back when AM ends |
| 0x4A | 0x5450 | its value before AM, written back |
| Squelch value | 0x65 bits 7:0 (noise_sq, 1 dB/step) + an offset that puts level 1 at the chip's own noise_sq_th_in, 0x4F bits 6:0 as the board's tables set it (`fd6818_am_noise_offset`: 64 - th_in; 17 with 0x4F = 0x302F); each level 3 dB lower | 0x65 bits 7:0 + 25 |

The gain loop runs at the core's status poll (`RADIO_POLL_MS`). These are the air band settings an FD6818 radio's own
firmware uses (its hardware page has them); the loop's tick there isn't known. `rx()` and `set_mode()` end AM.

A new carrier is held back from the squelch while the gain loop is still cutting (0x67 5 dB or more over the target, 4
readings at most, after 3 without a carrier): at the gain an empty channel leaves, the demodulator is overdriven and the
steps are heard as a crackle at the start of a transmission. Not measured on a radio yet.

Why the squelch stays on noise_sq: the chip's own squelch (programming guide, squelch section) needs both RSSI 0x67 over
0x78 and noise_sq under 0x4F. In AM the gain loop holds 0x67 near its target whether or not a signal is there, so only
noise_sq tells them apart: on the bench it read 59 to 72 on empty channels and fell as a carrier rose (about 61, 53,
45 and 31 for carriers 5 dB apart, 14 to 19 for a strong one). Level 1 opens where the chip's own squelch does
(under 0x4F's noise_sq_th_in).

### 3.4 The band's other way: AM elsewhere, narrow FM in the broadcast band

`channel_t.alt_rx` on an FM channel, and on each VFO: received the other way its band can be (`radio_alt_rx()` in
`core/radio/radio_bands.h`).

| RX frequency | FM | With `alt_rx` |
|---|---|---|
| The broadcast receiver's range | broadcast FM (4) | "NFM": the channel receiver, at the channel's width, with its squelch and tones. For the two-way services below 88 MHz |
| 108-137 MHz, on a radio with AM | AM | no difference: there is only AM |
| Anywhere else, on a radio with AM | FM | AM, as in the air band (3.2, 3.3): CB, the military air bands |

- **Transmit**: none in either. In AM `view.am` refuses it (`TXDENY_AM`, "AM: receive only"); in the broadcast range the
  frequency does (`TXDENY_BCAST`).
- **Choosing it**: the VFO's mode tile, after FM and before DMR (`RADIO_REQ_MODE_ALT`), and the channel editor's Mode row
  (`CED_ALT`). The VFO goes back to plain FM when it enters or leaves the broadcast range or the air band, where the flag
  means something else (`radio_same_rx()`); so does a channel whose RX is typed to there.
- **Stored**: channel record byte 0x2A bits 5-4 = 1 ([open-firmware-cps.md](open-firmware-cps.md) 7.3.3), the VFO's mode
  byte 15 ([settings-store.md](settings-store.md)). The Codeplug Editor has it as a check box, its CSV as "AM or Narrow FM".
- **Step**: the VFO's Auto step is 10 kHz from 26 to 28 MHz (the CB channels), in FM too.
- A board that refuses `rx_am()` receives FM ([feature-matrix.md](../feature-matrix.md)).

## 4. Broadcast FM

### 4.1 A second receiver, chosen by the frequency

Broadcast FM is wideband FM (about 200 kHz) on a separate chip, so it is a separate receiver (`hal_bcast.h`,
`board.bcast`, `CAP_BCAST_FM`), not a channel mode. As with the air band, nothing is stored: **an FM channel or the
VFO tuned inside the broadcast receiver's range** (`board.bcast->lo_khz` to `hi_khz`, 65-108 MHz on the RDA5807M) plays
on it. The helpers are in `core/radio/radio_bcast.h`. The channel receiver stays on its last frequency, muted.

### 4.2 RDA5807M (drivers/bcast/rda5807m)

From the public datasheet (RDA Microelectronics, rev 1.1; register summary checked against
[done.land](https://done.land/components/data/datatransmission/wireless/fmpublicbroadcast/receiver/rda5807m/)).

| Item | Value |
|---|---|
| Bus | I2C, random access at 0x11: write reg, hi, lo; read reg, repeated START, hi, lo. Chip ID 0x58 in 0x00 bits 15:8 |
| 0x02 | DHIZ b15, DMUTE b14 (1 = audio), MONO, BASS, RCLK non-calibrate b11, RCLK direct b10, SEEKUP b9, SEEK b8, SKMODE b7 (0 = wrap), CLK_MODE b6:4, RDS_EN b3, NEW_METHOD b2, SOFT_RESET b1, ENABLE b0 |
| 0x03 | CHAN b15:6, TUNE b4, BAND b3:2 (2 = 76-108, 3 = 65-76 with 0x07 b9), SPACE b1:0 (2 = 50 kHz) |
| 0x04 / 0x05 / 0x07 | de-emphasis 50 us b11 / INT_MODE, SEEKTH b11:8, LNA port b7:6, LNA current b5:4 (2 = 2.5 mA), VOLUME b3:0 / soft blend threshold, 65M mode b9, soft blend b1 |
| 0x0A / 0x0B | STC b14, SF b13, ST b10, READCHAN b9:0 / RSSI b15:9, FM_TRUE b8, FM_READY b7 |

The driver tunes 65-76 and 76-108 MHz on a 50 kHz grid, keeps shadows so TUNE and SEEK are never written twice, and
follows the chip's STC. The board supplies the bus; `drivers/bus/i2c_gpio` is a bit-banged master (open-drain SDA,
push-pull SCL, no clock stretching).

### 4.3 Behavior

| Item | Behavior |
|---|---|
| When | `CONFIG_BCAST_FM`, the board has `CAP_BCAST_FM` and `board.bcast`, and the channel's or the VFO's RX frequency is in the receiver's range, whatever its stored mode (3.1). `view.bcast` says the broadcast receiver plays |
| Tuning | the receiver is powered and tuned to the nearest point of its grid (`radio_bcast_khz`). Leaving the range powers it off. If the chip doesn't answer, `view.bcast_fault` is set and the radio stays idle |
| Transmit | refused with `TXDENY_BCAST` whenever `view.bcast`, and for any TX frequency in the range on a radio with the receiver (split channels, DMR channels, the VFO, the hotspot's frequencies). The station plays on through the refusal |
| Squelch | on the receiver's RSSI (about dBuV): noise = 97 - RSSI on the FM noise scale, so level 5 opens above 45 dBuV, 1 above 33, 9 above 57. Set from a receiver without an antenna (2026-10-22): empty frequencies read 22 to 37, stations 50 and up. The signal meter shows RSSI - 107 dBm. Only a scan uses it (to stop on stations): otherwise the state stays RX, the LED stays off (a station isn't a call), the screen shows the level and the audio plays whatever the signal (`bcast_listening()`) |
| Sub-audio | ignored (`tone_needed()` is false) |
| Volume | the radio's own volume where it has one (`radio_volume_soft`), mapped onto the receiver's 0-15; a fixed 12 where a knob after the amplifier sets the level |
| Steps | the VFO's step is always the broadcast step setting (4.4), whatever Settings › Talk › VFO step says: a fixed step for the other bands doesn't apply here. Up or Down held opens the FM radio (4.6) at the station and searches the next one |
| Power | battery save is off while the receiver plays; hotspot mode powers it off |
| Saving, mode tile | as the air band (3.2): the board lists the range as an RX-only band; the mode tile offers TETRA where the radio has it (on TETRA's own last frequency), else says "FM only in the broadcast band" |
| Screen | Home's chips are "Broadcast FM" alone (no tone, width, power or squelch level). The mode word stays "FM". PTT shows "Broadcast: receive only" |
| APRS | a beacon's carrier sense reads the channel receiver on the APRS frequency, as on any channel |

### 4.4 Broadcast step

Settings › Talk & listen › FM broadcast step, `radio_settings_t.bcast_step`, stored in `settings_t.rs_bcast_step`
(page 1; `bcast_step + 1`, 0 = the default). The row shows only on a radio with the receiver (`UI_FEAT_BCAST`).

| Setting | VFO knob and Up / Down |
|---|---|
| 200 kHz | to the next odd tenth of a MHz: 88.1, 88.3 ... 107.9, the broadcast channels of the Americas. From an even tenth or a point between, the first step lands on the next odd tenth in that direction (90.2 up is 90.3, down is 90.1) |
| 100 kHz (default) | every 100 kHz, from wherever the VFO is |

Either way any frequency can be typed in: 90.2 is tuned and heard as entered.

The setting is also the region's: with 100 kHz the receiver's de-emphasis is 50 us and the FM radio shows the European
programme types, with 200 kHz the de-emphasis is 75 us (`hal_bcast.h` `deemph`, applied when the receiver powers up).

### 4.5 Board glue

The HR_C7000 boards share one composition, `platform/hrc7000/bcast_hrc.c` (`hrc_bcast_init`): the RDA5807M driver on
a bit-banged I2C bus (open-drain SDA) on the board's two pins, an optional enable pin and level, and the board's
audio path callback. A board fills in `hrc_bcast_cfg_t` and sets `board.bcast = &rda5807m_hal`; its pins and audio path
are on its hardware page.

The board decides how the broadcast reaches the speaker. The core keeps the channel receiver's audio off while the
broadcast plays, so the two never ask for the speaker at once (hal_bcast.h `audio`).

### 4.6 FM radio

**Tools > FM radio** (`CONFIG_FM_RADIO`, on with `CONFIG_BCAST_FM`; shown with `UI_FEAT_BCAST`) plays the band on its own
screen (`core/ui/ui_fmradio.c`), after the FM radio of RadioWorks (W2WFP, MIT).

| Item | Behavior |
|---|---|
| Station | `RREQ_FMR` (Hz, 0 = end): `view.fmr` is set and `view.ch` is the station, an FM, receive only channel. The channel or VFO it replaced comes back when the screen closes, on PTT, and before any request that retunes the radio (channel, zone, VFO, scan, dual watch, hotspot, panorama, TETRA). `persist()` saves nothing of it |
| While it plays | the channel isn't received. A scan or dual watch ends when it starts. VOX is off in the whole broadcast band |
| PTT | talks on the channel; refused, with the station on, where that is receive only. The station comes back once the channel has been quiet for 5 s |
| Search | `RREQ_FMR_SEEK` (1 up, -1 down), `core/radio/radio_fmr.c`: tunes 87.5-108 MHz in 100 kHz steps, silent, 75 ms each. A point where the receiver reports a station (FM_TRUE), a stereo pilot (ST) or RDS sync is listened to for 0.2 to 0.5 s and is a station if one of them stays: noise shows each only now and then. The points after it are looked at while they get stronger, so it ends on the middle and not beside it. No level is asked for: RSSI starts from 0 at each tune (measured on an RDA5807M: 11, 32, 54, 80 and 97 % of the final value after 25, 50, 100, 200 and 350 ms, a 72 dBuV station reading 23 at 50 ms), while FM_TRUE is right by 50 ms. Levels are only compared with each other, all read 200 ms after the tune. Once round with nothing found ends where it began. The chip's own seek isn't used: it works, but stops on its 50 kHz grid beside a station |
| RDS | `hal_bcast.h` `rds`: a group when the chip has a new one (0x02 RDS_EN b3; 0x0A RDSR b15, RDSS b12 in step with a station; blocks A-D in 0x0C-0x0F; error levels of A and B in 0x0B b3:2 and b1:0, block E b4), read at the status poll. `core/radio/rds.c` makes the name (PS), text (RT, 2A and 2B), programme type and PI code of them, from the decoder of WaveX with EA7JRS's character set (GPL-3.0-or-later). C and D have no error level, so a piece counts once it came twice alike |
| Sweep | `RREQ_FMR_SEEK` 2 (FMR_SWEEP): the search from 87.5 MHz to the end of the band, silent. On each station it waits for the name: 1.5 s without RDS in step, 6 s with it. Up to 40 stations stay in RAM until the next sweep or power off |
| Follow | the station's other frequencies (AF, group 0A, method A; a pair counts once it came twice in the last 8, from EA7JRS's decoder). A station with neither FM_TRUE nor a pilot, or under 30 dBuV, in 3 of 4 polls of 4 s is looked for on up to 8 of them, silent, 75 ms each, or 200 ms where FM_TRUE shows. The strongest of those is kept if it sends the same PI code within 1.5 s, else back. No luck: again after 30 s, then 60, 120 and 240 |
| Meter | broadcast scale, here and on Home: -82 dBm (a quiet frequency) to -42 dBm; the status strip's bars at -76, -68, -60 and -52 dBm |
| Memories | 20, in the settings area ([codeplug-settings.md](codeplug-settings.md)): key 0x1E20 + slot, the frequency in 10 kHz units (u16 LE) and up to 12 bytes of name (Latin-1). 0x1E3E: one byte, 1 = don't follow; 0x1E3F: the station played last |
| Debug link | `fmr`, `fmr.seeking`, `fmr.stereo`, `fmr.found` (stations of the last sweep), `rds.af` (other frequencies known), `rds.sync`, `rds.pi`, `rds.pty`, `rds.name`, `rds.text` while `bcast` is 1 |

Tests: `rdsTest`, `radioListenBandsTest` (test_fmr), `rda5807mTest`, `uiFlowTest` (FM radio flows).

## 5. Build switches

| Switch | Default | Covers |
|---|---|---|
| `CONFIG_AM_RX` | on with FM; off where the receiver has no AM | `radio_am.c` in the radio core, the 8.33 kHz VFO step; needs FM |
| `CONFIG_BCAST_FM` | on; off where there is no broadcast receiver | `radio_bcast.c` in the radio core, the board's tuner glue, the step setting |
| `CONFIG_FM_RADIO` | as `CONFIG_BCAST_FM` | Tools > FM radio (4.6) |

The board must also set the capability bits; without them the code does nothing at run time. Per-board defaults:
[feature-matrix.md](../feature-matrix.md).

## 6. Tests

| Test | Covers |
|---|---|
| `tests/host/radioListenBandsTest.c` | AM and broadcast channels and VFO, TX refusal, squelch, the steps, a dead receiver |
| `tests/host/fd6818Test.c` | the AF output word for AM and back to FM |
| `tests/host/uiFlowTest.c` | the FM broadcast step row on a radio with the receiver; AM in dual watch (a VFO and a channel pane, the signal line) |
| `tests/hil/test_listen_bands.py` | the VFO at 118.0 MHz gives `am=1`; at 100.1 MHz `bcast=1` and `bcast_fault=0`. Nothing keys |
