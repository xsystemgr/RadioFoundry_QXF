<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->
# LoRa APRS

Tools > LoRa APRS shows the stations of the 70 cm LoRa APRS channel, 433.775 MHz (439.9125 MHz in the United Kingdom),
while it is open, and with `CONFIG_LORA_TX` sends our own position and exchanges messages there. It is an app ([apps.md](apps.md), id 8). The radio has no LoRa chip: the
packets are taken from, and made with, its FM transceiver.

The packets are LoRa's at spreading factor 12, 125 kHz, coding rate 4/5, explicit header, CRC, low data rate
optimization and sync word 0x12: a symbol lasts 32.768 ms and carries 10 bits, a position takes 2 to 3 s. Three bytes,
`3C FF 01`, come before the APRS text (`CALL>DEST,PATH:information`).

## 1. Receive (`core/lora/lora_rx.c`)

The input is one mixer branch, 32000 samples a second (`rx_wide_tap(HAL_WIDE_IF)`), tuned 2 kHz under the channel. About
26 of the 125 kHz get through, and each chirp crosses them in 7 of its 33 ms: when it does tells the symbol.

- **Search**: each block of a symbol is correlated with an up-chirp at all its shifts, by FFT. A preamble gives the
  same place in every block.
- **Level**: the radio's filter falls by 25 dB towards the ends of the window. While searching, the receiver measures
  the noise in bands of 16 bins and makes it level, so the ends count too.
- **In step**: the network's word and two down-chirps end the preamble. Three blocks running with their strongest at
  another place are another preamble: the first was noise.
- **Data**: at 4/5 the five values of a block add to nothing, once each is turned by its column. The block is decoded
  whole: the best sum with four of each value's likeliest and the fifth that they ask for. Other rates go bit by bit.

- **Clock**: after each block, the points on both sides of its chirps say how far the sender's clock has gone from ours,
  and the next ones are looked for there. Without it 6 parts per million lose most packets, however strong.

Simulated with the filter measured on a radio, 400 packets of 41 bytes at each level, up to 4.5 kHz off frequency:

| SNR in 125 kHz | 0 dB | -8 dB | -13 dB | -14 dB | -15 dB | -16 dB |
|---|---|---|---|---|---|---|
| Decoded | 100 % | 99 % | 97 % | 93 % | 61 % | 13 % |

The data sheets give a LoRa chip some 6 dB more (-20 dB). On a radio, with a transmitter whose level went in 1 dB
steps, all of 13 packets came through 2 dB over the level where none did, also 4.7 kHz off frequency.

## 2. Transmit (`core/lora/lora_tx.c`, the board's part)

The RF chip's DCS generator, with a code of all ones, moves the carrier by a constant amount that its gain register
sets, the synthesizer locked. One write a step, every 190 us to the quarter microsecond (the word is worked out before
its moment comes), follows the chirp over its 125 kHz with a continuous
phase; each step takes back the phase error of the ones before. The microphone and the modem are off, and 250 ms of
carrier come before the preamble: the audio's transient moves the frequency by 300 Hz at first.

The two RF set-ups differ in the generator's sign and scale, both measured with an SDR at 433.775 MHz:

| Set-up | b13:12 of register 0x40 | Hz for each (256 + b7:0) × 2^(b11:8 - 8) | Linear to |
|---|---|---|---|
| A | 3 up, 1 down | 25.16 | 77 kHz |
| B | 1 up, 3 down | 24.41 | 100 kHz |

With set-up A's sign a set-up B radio sends every chirp upside down, and no gateway hears a packet.

Recorded with an SDR beside a set-up B radio, a 4 s packet's symbols keep some 0.98 of an ideal chirp's peak; what is lost
towards the end is the two clocks' 2 ppm. The watchdog is fed twice a second: the packet keeps the idle task out.

A packet goes out only with the radio idle and within its transmit limits. The radio does nothing else meanwhile.
Gateways have received its packets at 500 mW from set-up A and at the highest level from set-up B.

## 3. The screen

- **The list**: each station once, the newest first, with its age and distance. OK opens the text and how far off
  frequency it was. The line on top: packets decoded / headers read, and the load on the CPU.
- **`#` in the list, the settings and the beacon**:

| Row | What |
|---|---|
| Send position now | One beacon, also with the interval off |
| Messages | Unread / kept; OK opens the radio's Messages |
| Interval | Off, 2 to 30 minutes, or SmartBeaconing (`core/aprs/aprs_beacon.c`) on foot, by bicycle or by car: every minute at 15, 40 or 100 km/h, less often when slower, at a turn (30 s apart at least), and every 15 minutes standing still |
| In background | The beacon goes on with the tool closed (below) |
| Comment, Comment every | 40 characters, in every beacon or in one of 2, 5 or 10: each 5 characters cost 5 symbols, 0.16 s |
| Battery voltage | Off, or the voltage after the comment and in the same beacons: `M17Forge 7.9V`. It counts in the 40 characters; the comment is cut for it |
| Altitude | `/A=` in the beacon, when the position has one |
| Symbol, SSID | The APRS settings' own, changed there too |
| Path | `WIDE1-1` or none; for messages too |
| Power | The power levels are the board's |
| Frequency | 433.775 MHz (Europe), 439.9125 MHz (UK), or a typed custom one in 430-440 MHz |

  The callsign is the APRS settings'; the position is the GPS's, or the fixed one. While the app is open the first goes
  an interval after it is opened, and none while a packet is coming in. The last line says why one did not go out
  (`RADIO_LORA_*`). What isn't the APRS settings'
  is kept when the page is left (`CODEPLUG_KEY_LORA`).
- **`#` in a station's text**: write it a message.

### In the background

`core/lora/lora_beacon.c` has the settings, the schedule and the text, for the app and for the radio core
(`lora_background`, `radio_sm.c`). With the app closed and **In background** on, a beacon that is due waits until the
radio has had nothing on for 5 s: no PTT, reception, DMR call or data, monitor, hotspot, APRS packet, or tool that
listens (an app, the pager, TETRA, the panorama). A scan or dual watch that moves on counts as nothing; one that stays for
a signal does not. The packet then has the position of that moment, one packet however long the wait was, and the
receiver goes back to the channel, mode and scan it left. PTT held 60 ms ends the packet; it is sent again after the
next 5 s of quiet. The screen stays as it is, and both LEDs light, to tell it from the user's own. Nothing is received by LoRa in the background, so no messages.

## 4. Messages

They are the APRS engine's (`core/aprs/aprs_ax25.c`, [aprs.md](aprs.md)), with the same inbox, three tries (30, then 60 s
later) and acks. While the tool is open (`aprs_lora_link`), what it hears goes to `aprs_lora_rx`, which takes only
messages to our callsign and SSID, straight or in a gateway's third-party packet, and a new message waits for
`aprs_lora_take` instead of the AFSK queue. One ack waits at a time; a sender whose ack is lost tries again. Nothing
heard by LoRa is digipeated or passed on to APRS-IS. The top line shows our message's tries (`1/3`) or `OK` once
acknowledged. Leaving the tool gives up a message under way.
