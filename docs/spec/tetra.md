<!-- SPDX-License-Identifier: MIT -->

# TETRA receive

Status: runs on the boards with the HR_C7000 wide tap ([the matrix](../feature-matrix.md); [On the wide tap](#on-the-wide-tap)), behind `CONFIG_TETRA`, on by default there only. No other board
feeds it samples (the screens say "Not on this radio"). Receive only. Voice needs ETSI's tables, which are not in this repository nor in any image it publishes ([Voice](#voice)).

Encrypted calls are shown, never followed or played, unless the network's key is put in ([Air interface
encryption](#air-interface-encryption)). Private (individual) calls are off until turned on. Message contents and
positions are not read.

| File | Does | State (Arm) |
|---|---|---|
| `core/tetra/tetra_fm.c` | Symbols from an FM discriminator | 212 B |
| `core/tetra/tetra_iq.c` | Symbols from one mixer branch, where the discriminator can't give them ([One branch](#one-branch-of-the-signal)) | about 2.4 KB, 1.8 KB of it tables |
| `core/tetra/tetra_iq_wide.c` | A burst of it that failed, read again with 32 states, when no samples wait and the idle task ran in the last 150 ms | about 1.7 KB of stack while it runs |
| `core/tetra/tetra_dl.c` | Trunked downlink: bursts, cell, time, clear signaling | 1104 B |
| `core/tetra/tetra_burst.c` | Direct mode: single bursts from the discriminator | 1148 B |
| `core/tetra/tetra_burst_iq.c` | Direct mode: single bursts from one branch of the signal | 3.8 KB, instead of `tetra_burst.c`'s |
| `core/tetra/tetra_dmo.c` | Direct mode: channel, calls, clear signaling | 1208 B |
| `core/tetra/tetra_code.c` | Channel decoding both modes use | |
| `core/tetra/tetra_tea.c` | TEA1, TEA2, TEA3 key streams, the mixing of a key the user has (TB5, TB6), the encrypted addresses (TA61) | |
| `core/tetra/tetra_follow.c` | Group filter, private calls, call following, roaming | 632 B |
| `core/tetra/tetra_speech.c` | Speech channel: a traffic timeslot to two speech frames | (the parser's 368 B of survivors) |
| `core/tetra/tetra_acelp.c` | Speech decoder, 137 bits to 240 samples | 528 B |
| `core/tetra/tetra_tables.c` | The image's room for ETSI's codebooks | 8976 B of flash |
| `core/tetra/tetra_rx.c` | All of these as one receiver, what the screens show, the groups heard | 4.2 KB with them, one mode at a time |
| `core/radio/radio_tetra.c` | On the radio: the session, its task, the speaker, what is kept across power off | In M17's, D-STAR's and YSF's shared block |
| `core/ui/ui_tetra.c` | Tools > TETRA (`CONFIG_TETRA`) | |

Together about 20 KB of flash, 9 KB for the codebooks and 4 KB for the screens (C-SKY).

## Air interface encryption

A network's, with a key the user has: the cell's static cipher key (class 2) or common cipher key (class 3), and which
of TEA1, TEA2 and TEA3 the network uses (EN 300 392-7). Nothing here finds a key. Direct mode's (EN 300 396-6) is
not there yet.

The key is put in on the radio (below) or with the Codeplug Editor: a system of type 14, TETRA ([channel-modes.md](channel-modes.md) 4),
whose identity is the network's MCC and MNC (4 octets: two 16-bit little endian numbers, 10 and 14 bits used), with
a traffic key (5.4) for the cipher the network uses: algorithm 1 TEA1, 2 TEA2, 3 TEA3, key ID 0, 10 key octets. No
channel names it: when the receiver reads a cell's MCC and MNC the housekeeping task looks for such a system and gives
its key to the receiver (`tetra_rx_key`); none, none is used. Tools > TETRA's info page shows it in its Encryption
row: "Key TEA2", "Wrong key" while what it decrypts makes no sense, else whether the cell offers encryption. Keys are
secrets as every traffic key is (channel-modes.md 8).

On the radio, OK > Encryption key (`tetra-key`) takes 20 hexadecimal digits for the network received when the first was
typed. `tetra_netkey_store` writes the same records in one write of the settings area: the network's system when there
is one, else a new one in a free number of the 8 a radio runs ("TETRA 214/300", listen only, not shared), and one
traffic key, in place of all the system had. Deleting removes the keys and leaves the system. Then the key is looked up
again, so the receiver has it without leaving the network. The screen never shows a stored key.

| | |
|---|---|
| Key stream | A new one for each timeslot: the key changed by TB5 for the carrier, location area and color code; the timeslot, frame, multiframe and hyperframe as the initial value. Only as many bits as are used |
| Hyperframe | From SYSINFO, counted on at each multiframe 60. Until the first SYSINFO with it, nothing is decrypted |
| Signaling | MAC-RESOURCE from after its channel allocation flag, MAC-FRAG whole, MAC-END from after its flag, but the fill bits; the key stream starts again with each TM-SDU, at bit 216 in a second half slot (6.4.2.2) |
| Addresses | An encrypted PDU's SSI is its ESI: TA61 with the same key gives it back, for the group filter and the screen |
| Speech | Encrypted before the channel coding: the two frames take KSS 0 to 273, B1 of the first first; the second alone takes 216 to 352 when the first half slot is stolen. A call's traffic is encrypted when the PDU that gave its usage marker was |
| A key put in | Judged first: until enough TM-SDUs in a row make sense (5 CMCE ones, or 20 of any) nothing it decrypts is acted on, neither calls, channel allocations nor speech. The verdict, good or bad, stays through carrier and cell changes. Clear calls never depend on the key |
| The wrong key | Seen in what it decrypts: an MLE protocol discriminator or a CMCE PDU there isn't. After about 20 such PDUs the key is taken as not the cell's (the view's `key_bad`), and the receiver goes on as without one until what it decrypts makes sense again for a while |
| Cost | 53 % of a 168 MHz CK803S, measured, `-O2`. Work every state shares is done once a sample, and the symbol instant is steered every 4th symbol once locked. The carrier's and the pulse's tables are in the borrowed RAM: from flash they push the code out of its cache (90 %), as `-O3` does (230 %) |

Checked on a computer (tetraTest, tetraVoiceTest, tetraTeaTest): the ciphers and TA61 as TETRA_crypto's on 20 000
keys and its vectors; a made-up encrypted cell with each of the three ciphers, its signaling, fragments, addresses
and key streams, and with no key, the wrong cipher and a key a bit off. No encrypted network has been received yet:
the order of the speech bits under the key stream is the standard's as read here, not yet checked against one.

## What a radio has to give

| | Needed |
|---|---|
| IF filter | 25 kHz. 12.5 kHz doesn't work |
| Samples | The discriminator at 24 to 48 kHz, 32 kHz tested. 8 kHz can't carry 18000 symbols/s |
| Band | Flat to about 9 kHz, or to about 6 kHz with the board's inverse as `eq` (16 taps, noise 45 dB down) |
| Low end | A high-pass at 20 Hz costs little, 50 Hz some blocks, 100 Hz most |
| Scale | Counts per kHz known to within 10 % |
| Carrier offset | Up to 2 kHz. A lock that starts on noise can settle 4.5 kHz (a quarter turn a symbol) off, with the eye as open and every symbol wrong: an offset tracked past 2.5 kHz is brought back by that much |

Direct mode takes 24 to 36 kHz (its ring of samples holds no more).

Measured on a recorded cell turned into discriminator samples on a computer. The scale has to be known because the
phase is kept modulo one turn: where the envelope passes next to zero, a discriminator counts a whole turn too many
(7 % of the symbols in the recording), and only a known scale makes that vanish.

## One branch of the signal

An RF chip's discriminator can fold the largest phase steps, and then no equalizer brings the symbols back. If the chip
gives the zero-IF signal before the discriminator on the same output, one mixer branch (I or Q) of it is enough
(`hal_baseband_t.rx_wide_raw`).

| | |
|---|---|
| Tuning | `off_hz` below the carrier, at 32 kHz about 3400 Hz. The branch alone can't tell above the carrier from below, so what is within 12 kHz less that offset of it folds onto itself: 2250 Hz is worse, 1125 Hz doesn't work |
| The path | `pulse`: one symbol as the chip gives it, fitted on a real carrier, complex (its filter isn't the same on both sides) |
| Detector | Viterbi with 8 states, the last symbol's phase and half of the one before; the pulse's next symbol from each state's path, its two oldest from the best path. The best path steers the carrier's phase and offset and the symbol instant, on the samples of two symbols ago |
| Read again | A burst whose access assignment, block or speech has an error is read once more from the ring by a detector with 32 states (the last two symbols' phases and half of the one before), from a mark the first one left every 48 symbols. At 18 dB the first gets one symbol in 50 wrong and this one one in 350. It takes about a timeslot's time, so one burst in 6 at most, up to 4 in a row. On a set-up B radio at -58 dBm 4.8 % of the blocks failed without it and 0.5 % with it |
| Search | 8 instants and 8 phases, first at the offset known, then at 7 offsets 150 Hz apart; a likely one is tried twice as long before it is taken. A lock lost within 400 symbols was a wrong guess near the offset known: the 7 offsets are tried next, and if none fits, the ones around 0. A start on another carrier forgets the offset |
| `TETRA_SURE` | Along the best path, two symbols late: how far apart it and the next best path into the same state were, for the steps they differ in |
| Rest | It takes most of a slow CPU: with a call's speech beside it nothing was left for the screen, and samples were given up. While a call is heard, the timeslots that aren't its own nor the control channel's (timeslot 1 of the main carrier) are left out in five frames of six: the symbols are counted, with the carrier's phase and the instant, and the detector starts over 36 symbols before the next timeslot needed. The carrier may have moved meanwhile: for 32 symbols the phase is pulled 3.6 times harder. Without that a carrier wandering 20 Hz twice a second lost 8 % of a call's timeslots, on a computer; with it, none Only with the last burst found where it was due |
| Cost | `make` builds it `-O3`. Work every state shares is done once a sample, and the symbol instant is steered every 4th symbol once locked |

Symbols wrong, on a computer with a measured pulse, the signal's noise in 16 kHz:

| Signal to noise | 26 dB | 20 dB | 16 dB | 13 dB |
|---|---|---|---|---|
| Wrong | 0.3 % | 1.3 % | 4 % | 10 % |

Nearly all of them come out as unsure ones.

Direct mode's bursts come one by one, each with its own carrier phase (`tetra_burst_iq.c`):

| | |
|---|---|
| Search | The frequency correction field of a synchronization burst is a tone 2250 Hz above the carrier: 48 samples against 10 frequencies 335 Hz apart, then measured to about 3 Hz. It gives the carrier's offset and about where the burst is |
| Training sequence | Looked for around its place at 4 instants a symbol. The branch folds the signal onto itself, so the best place isn't always the right one: of the best three, the one a least squares fit (carrier phase and level) explains best is taken, and its instant is moved to where the fit is best |
| Reading | From the training sequence to the end; there the loops know the carrier and the instant, and the whole burst is read backwards. The training sequence as read has to match |
| Carrier | From 600 Hz below to more than 1200 Hz above. Further below, too much folds |
| Cost | About 340 symbols of the detector for each burst. A call has one burst in four timeslots, two through a repeater: the whole firmware takes 56 % and 71 % of the processor in an emulator, voice included, not measured on a radio. The searches use 32-bit products only: with 64-bit ones it took 94 % and lost keys |

On a computer with the measured pulse, 156 bursts of two calls: none lost and 0.9 % of the symbols wrong at 26 dB, one lost and 2 % at 22 dB. Not tried on a radio.

## On the wide tap

The samples are the HR_C7000's wide tap ([modem-hrc7000.md](modem-hrc7000.md) 10.5). Its path turns the discriminator
upside down and loses 9 dB at 9 to 10 kHz; the board's `wide_eq` (16 taps, fitted on recordings of two
carriers of a real network) undoes both and leaves 1200 counts/kHz.

| Choice | Why |
|---|---|
| `radio_tetra` borrows the memory block of M17, D-STAR and YSF, its task's working stack included (`on_stack.h`) | The RTOS heap has about 13 KB left. None of those modes runs meanwhile |
| The radio core holds the channel and refuses PTT | Receive only, and the modem's clocks are changed |
| Task priority 4, above the input task | The keypad shares the display's bus: a key scan waiting for it lends the UI its priority for a whole redraw. Below it, the receiver stopped for 80 ms, longer than its queue of 64 |
| No 64-bit products in `tetra_fm.c`'s filter and interpolator | The demodulator took 41 % of the processor with them, 17 % without |

| Measured on one radio | Result |
|---|---|
| A real network at about -60 dBm, 90 s | 3069 blocks with a right CRC, 1 wrong; no samples lost; moves to the main carrier by itself |
| A recorded cell with noise added, through a model of the tap (on a computer), 12 and 10 dB | 98 and 84 % of the blocks with soft decisions (73 and 32 % before them), 95 and 92 % of the speech |
| Direct mode at 433.5 MHz from a signal generator (an SDR), one call with two overs | 404 speech frames, as many as on a computer. Through a repeater, a gateway and both: 400, 404, 400 |
| Processor | A third with no call, about half with one |
| After leaving | FM receives, and the audio clock divider is back |

Not checked: how the voice sounds, the carrier offset it takes, other units, DMR, M17 and beeps after a session.

## Direct mode (DMO)

Radios that talk to each other without a network, on one channel (EN 300 396-2 and -3). Tools > TETRA has the choice,
`tetra_rx_start_direct` starts it. The group filter, the private calls and the voice are the network's.

| | |
|---|---|
| Finding it | Each transmitter keys up for a timeslot at a time with its own offset, so there is no loop to keep locked. A synchronization burst has 32 symbols at one steady frequency: that gives the timeslots and the offset. Then every timeslot is tried until 4 s of nothing |
| Late entry | From the synchronization bursts in frames 6, 12 and 18: up to 0.4 s late |
| Repeater, gateway | Shown with its address. The call is read on its master link only, so the speech isn't heard twice |
| Encrypted | Shown, not played, never stayed on: a call entered late and only then known to be encrypted is left at once, and for 30 s its group is followed only when a PDU says it is clear. OK > Encrypted calls > Hide shows it as a small line under "No call". With the signaling encrypted whole there is no group: "Hidden call" |
| A network's channel | Said on the screen: nothing to hear there in this mode |
| Not read | Messages, fragments |

Against an independent generator (libtetra), five set-ups (direct, repeater types 1A and 1B, gateway, gateway and
repeater), about 200 traffic timeslots each, on a computer:

| Signal to noise in 25 kHz | Result |
|---|---|
| 25 and 15 dB | As portapack-tetra, which works on I/Q |
| 10 dB | Direct: 94 % of the timeslots (I/Q 98 %). The others 97 % or more. Soft decisions, and more errors taken in the training sequence where a burst is due |
| 8 dB | Much worse than I/Q: a discriminator costs 2 to 3 dB |
| Noise alone for 2 minutes, a network's recordings | No call |

## Following

- **Groups**: up to 48, none means all. A call being heard isn't cut by another one: with several on the carrier's
  timeslots, the others wait until it has been gone for 1.2 s. The screen stays with one call the same way.
- **Private calls**: off at first. On, with no groups set, every clear one. With groups, only when one of its two radios
  has talked in one of them since they were set: the call itself names no group. The last 32 such radios are kept, in
  memory only. One announced before it has a channel (it rings first) is known as private from the announcement.
- **Group or private** (a D-SETUP without options is 36 bits: a running call is announced so every 2 s; one cut short
  says nothing, and is a group): the basic service of the D-SETUP says it, or of a D-CONNECT that brings it. With both missed (a
  late start, a neighbor measured), by the address: one that talked, or that a D-TX-GRANTED allowed to talk (transmission
  grant 0), is a radio's (`tetra_follow_person`, the last 32), and its call private until a PDU with the same marker and
  call identifier names the group. The network addresses each turn of a private call to both radios: the call identifier
  keeps it one call.
- **Calls on another carrier**: the receiver goes to the carrier of a wanted call and comes back 3 s after its usage
  marker last shows. A call just left isn't followed again for 8 s.
- **Main carrier**: started on another carrier of the cell, it moves to the main one, where calls are announced.
- **Neighbors**: those of each D-NWRK-BROADCAST (a cell names up to 7 at a time, some names more over several) are
  kept, the last broadcast's first, up to 12 (`tetra_dl_neighbors`); another cell starts the list again.
- **Roaming**: it measures the neighbors when many blocks fail (at most every 20 s, 10 s when a third fail), and
  every 3 minutes otherwise, then one at a time as when they are shown, and all in a row only to move to one found
  better. During a call, its pauses between turns too (10 s after the last), only when the cell is
  being lost: not a block good for 2 s in a row (a few good ones, 13 % for 3 s indoors, come and go within a call).
  While none is good it measures every 3 s, in a call too, with the fast reselection's margin. It moves if the best
  one beats this cell by the network's own hysteresis, or 6 dB when the network sends none.
- **In a call** (on its carrier or the main one), the neighbors are measured too when:
  - the user asks: the knob on the TETRA screen while a call plays (`tetra_follow_reselect`, debug link
    `tetra.asked`);
  - the call's speech is bad: a third of its frames lost or in error for about 3 s, or an eighth while no neighbor
    has been measured yet (`tetra_follow_speech`, from
    `tetra_rx`; stolen halves aren't counted). At most every 10 s, doubled by each measurement that found nothing
    better (`tetra.speech_asked`, `tetra.speech_weak`).

  The margin is the network's fast reselection one (the weak cell's). With none better it goes back to the call's
  carrier; a neighbor costs about 100 ms of the call. A long call in a car never leaves the 10 s pause the measurement
  between turns waits for.
- **On another carrier of the cell** (a search can end on one: it sends the cell's SYSINFO but no call is announced
  there): to the main carrier, out of a call; one that didn't answer is tried again every minute.
- **Measurements that find nothing better** double the wait, up to 3 minutes; the cell 10 dB weaker than at the
  last one (its level averaged over about 8 s: indoors it swings 15 dB second by second) starts it again. Indoors a
  weak cell was measured every 10 s, deaf a moment each time.
- **Shown on the screen** (`tetra_follow_watch`, each time the cells are drawn with the backlight on): the neighbors are
  measured one at a time, a round in 10 s or 2.5 s between two when that is more (4 % of the time), only for their levels
  (`tetra.looks`). All in a row they left the receiver deaf for 1.5 s with 11 neighbors, enough to miss how a call
  starts. Not with a call heard in the last 10 s, nor with a block failing in a third or more. Two rounds
  that find the same neighbor better by the margin measure them all and move there, without waiting for the 3 minutes.
- **Priority**: with groups marked, their order is their priority. A call of a group higher in the list cuts in on the one
  heard, on the same carrier (seen by the usage markers) or announced on the control carrier while a call on it is heard;
  private calls come after every group. On a call's own carrier nothing of the control one is received.
- **What a neighbor sends while it is measured is dropped**, and the first 40 ms after a retune: its SYSINFO, taken for
  this cell's, named another main carrier and the receiver went to it, 20 dB weaker (seen on the air).
- **Cell lost**, no burst or no good block for 6 s: the neighbors in turn, the strongest at the last measurement
  first, then the last cell, then `TETRA_LOST`: the owner searches the band.
- **Roaming off** (`tetra_follow_roam`, the **Change cell** row of the options, kept in flag bit 6 of the TETRA
  settings; a blob from before it has 0 there and roams), for networks whose cells carry different calls:
  - the receiver never moves to a neighbor: not on a weak cell, not for bad speech, not with the knob;
  - the neighbors are measured only while the screen shows them, on a poor cell too;
  - a cell with bursts and no good block is kept. After 6 s without a burst it is `TETRA_LOST`, no neighbor is tried,
    and the owner tunes the same carrier again every 5 s: it searches by itself no more than for a channel;
  - a call is still followed to its carrier and back, and the cell's main carrier is still taken from another of its own.

## Searching

`core/tetra/tetra_scan.c` runs over the receiver: its owner calls `tetra_scan_tick` in place of `tetra_rx_tick`.

| Search | Does |
|---|---|
| A network | The six cells used last that lie in the band (a cell of a band used before is not tried), then the band: every channel's level, then the ones 8 dB over the floor, the strongest first. It stays on the first that says who it is; from there the follower roams as the cell says (above). Automatic (the default): when TETRA opens, and again when the cell is lost |
| The list | The same, the whole band, keeping each cell found: network, carrier, level |
| Direct mode | Memories or the band, round and round. It holds on a direct mode burst until 4 s after the last; networks' carriers are left out. Up and Down go on |

The bands are ETSI's pairs, where the radio tunes them, every 25 kHz. Before a strong channel is tried, it is measured
6.25 and 12.5 kHz either side (a cell's carrier offset) and tried on the strongest of the five. The
base stations' (downlinks): 390-395, 395-400, 390-400, 420-430, 460-470 and 915-921 MHz. The terminals' (uplinks:
direct mode channels and the terminals' side of a call, never a cell): 380-385, 385-390, 380-390, 410-420, 450-460 and
870-876 MHz. The choice goes through them by frequency. The stored choice keeps the numbers of the first six (as
portapack-tetra's); 870-876 and 915-921 MHz need a radio that tunes them, or its receive past the rated bands. **All** (`TETRA_BAND_ALL`, after them; never the default) is every band the
radio tunes except one inside another (390-395 and 395-400 inside 390-400), one after another
(`tetra_scan_set_bands`): a network search and the list leave the uplinks out (unless only uplinks are left); a network search tries the cells used last whatever their band, then each band in turn
until one answers, and the known cells again each time round; the list goes through every band; a direct mode scan goes
round each band twice (the levels, then the strong channels) before the next. A frequency typed, recalled or taken from the VFO stops the search, and there is none by itself until a cell was kept there.

## Memories

16, in the codeplug's keys 0x1E10-0x1E1F ([codeplug-settings.md](codeplug-settings.md)), so they go with its backups.
`tetra_mem_encode`, little endian: version 1, flags (bit 0 direct mode, 1 marked groups only, 2 private calls), the
frequency (32 bits), the name (12 bytes), the count, then up to 48 marked groups of 24 bits.

## Channels

Kinds 13 (direct mode) and 14 (a network's carrier) of [channel-modes.md](channel-modes.md) 4 are the radio core's mode
`RADIO_MODE_TETRA`, run as the other modes on the air interface: tuning the channel opens the receiver on its frequency
and leaving it closes it (`radio_tetra_channel`, `radio_tetra_end`). The record's RX frequency is all it holds. It is
receive only, never a scan stop nor a dual watch channel. A network channel doesn't search; it follows a call to its
carrier and moves to a neighbor cell as the tool does. The filter, the marked groups and private calls are the tool's.
Tools > TETRA on such a channel shows the channel's receiver; when it closes the channel is tuned again as stored. The
tool's own mode and frequencies are kept apart meanwhile and are what is saved.

## Bursts not seen

The downlink sends a burst every timeslot. A training sequence lost in noise doesn't stop the count: up to 4 in a row,
the burst is read where the cadence puts it, the CRCs saying whether it was one, and such a burst's bad block doesn't
count against the reception. Measured on a recorded cell with noise added, through the model of the wide tap: at 8 dB,
59 good speech frames instead of 43, as many blocks; at 10 dB and above the same.

Past 4 the count goes on for a multiframe (72 timeslots, 1 s), the call's timeslots filled in as they come. A training
sequence found again within 16 bits of it keeps the time; one further off gives it up until a sync burst. Before, the
time went with the fifth burst lost: no timeslot was filled in after it and the call's were known again only at a sync
burst, up to a second later, a hole in the speech that ran the queue to the speaker dry.

## Voice

The decoder is mbelib-neo's (GPL-2.0-or-later), made smaller. It needs two codebooks (8960 bytes: line spectral pairs
and gains) that exist only as data in the archive ETSI attaches to EN 300 395-2. They are ETSI's and nobody has given
leave to pass them on, so:

- The repository and the published images have an empty room for them (`tetra_tables_room`). Without them calls are
  shown, not heard, and the radio says why: a page each time Tools > TETRA is opened (what is missing, how to add it),
  "No sound: no tables" under a call that would be heard, and the Voice row of the network page, which opens the page.
- You download the archive from ETSI, under ETSI's terms, and `tools/tetra_tables.py` copies the numbers into your image:

```sh
tools/tetra_tables.py en_30039502v010303p0.zip --image rfoundry.bin -o rfoundry_tetra.bin
```

The web flasher does the same in the browser (`site/static/js/flasher/tetratables.js`): when the image has the room, a
step before the install one asks for ETSI's .zip, or to go on without the voice. Nothing is uploaded, and the browser keeps the tables, so an update fills its image
without asking. While no board plays the
voice the linker drops the room, so no image has it and nothing is asked. Tested with an image linked with the room
kept (the same output as the Python tool), not in a browser with a radio.

A filled image is for your own radio. Its hash on the About page is not the release's.

| Checked against | Result |
|---|---|
| mbelib-neo, which decodes ETSI's conformance stream bit for bit | 200,000 made-up frames, with and without losses: the same samples |
| portapack-tetra's speech channel decoder | 200,000 made-up timeslots and a recorded cell's: the same |

Frames with a wrong CRC carry the last good one on and fade. Work is a guess from a faster processor: a fifth of an
84 MHz one at worst. On the HR_C7000's CK803S a frame takes about 3.3 ms, a tenth.

The receiver's task runs above the user interface. When the idle task gets no turn for 1 s, the samples waiting are
given up and the task rests 20 ms, until it does: the watchdog's hang check would restart the radio after 3 s
([crash-log.md](crash-log.md) 1.1). The debug link counts it as `tetra.rests`; it should stay 0.

With the detector on the branch's samples, which leaves the other tasks little CPU (`radio_tetra_costly`), the samples
are given up only when they fill half the ring, and the user interface rests after each frame as long as it took
(300 ms at most, a key doesn't wait). It used to draw without a pause, and one user heard speech chopped until the
screen went dark. With the discriminator's detector neither applies.

A timeslot of the call that brings no speech (its burst not seen, both halves signaling, an access assignment with
errors) is filled in: two bad frames, that keep the sound's timing, three timeslots in a row at most
(`tetra_dl.c`, `fill`). The assignment's code corrects three errors; past them, one of
the last eight seen whole is taken when it is nearer to what came. An access assignment with errors on the call's own timeslot is taken as the call's; the speech's
CRC decides. Without this the 60 ms are missing in the queue to the speaker, which runs dry later in the call. The queue
starts two audio blocks after it has two timeslots, since frame 18 brings none. The debug link's `tetra` section counts
frames made up (`voice_bad`), timeslots filled (`voice_fill`) and holes heard within a call (`voice_cut`), and
`trail` has a character a timeslot (`tetra_rx.h`). Speech frames without their bits before a turn's first good one don't
play; after it one is carried over at half the level, and the rest of a run are silent. A run that begins in speech, not
stolen, fades out instead: two frames whole (the decoder's own fading), then half and a quarter of the level, then
silence. At a good level a wide tap (an FM discriminator) loses a timeslot or two now and then; silenced, they were holes of 30 to 90 ms,
heard as blinks.

## Tuning the wide path

Which numbers a board's wide receive path is read by depends on which path the core takes. Where the board hands
it a branch of the signal (`rx_wide_raw`), the symbols come off that and the scale and the equalizer below are never
read: the branch's own numbers are the level the chip drives it at and how far below the carrier it sits. Where it
does not, the discriminator is read instead and the scale is the number that matters. A board offers for tuning only
the numbers the path it hands over actually reads.

Which path a radio takes is not the board's choice where the chip has set-ups that differ: a board whose chip hands
over a branch takes the branch wherever that chip is found, and the same model with the older set-up takes the
discriminator. Two radios of one family can therefore run different receivers on the same cell, and neither one's
numbers say anything about the other's. A board's numbers are fitted on the path it actually takes.

Which one is better is a measurement and not a rule. The branch carries the symbols whole where the discriminator
has already thrown half of them away, so a board that can give a branch gives one - but a branch that arrives
misshapen can decode worse than a discriminator that is merely narrow, and only the radio in front of a live
network says which. Where a chip can give either, `CONFIG_TETRA_TUNE` offers the choice as a row of its own, from
both sides, so that whoever turns it is never left on the far receiver with no way back.

A board's wide receive path carries three numbers the rest of this spec takes as given: the level the baseband arrives
at, how far below the carrier a raw branch is tuned, and the counts a kHz of deviation arrives in. A board whose chip
is driven at a different level than the one the numbers were fitted on can camp on a cell and still decode few of its
blocks.

`CONFIG_TETRA_TUNE` adds the numbers a board offers to the end of the search screen, one press a place, with the
decode rate beside them. A board offers them through `rx_wide_tune` in `hal_baseband_t`
([hal/hal_baseband.h](../../hal/hal_baseband.h)): index `i`, a step of -1, 0 or 1, and out the number's name and its
value; false once `i` passes the last one. The receiver comes down and up around each step, since a board reads most
of these when it opens the path. The switch is off everywhere but a board bringing its path up, and the numbers a
board settles on belong in its sources, not in the menu.

The same switch adds one number of its own after the board's, where the radio has a reference trim: a cell's carrier is where the network says it is, so the offset the receiver measures on it is the radio's own error and nothing else. One press takes that error off the trim, and a reading taken while the signal wandered is corrected by the next press rather than kept. A radio whose reference is out needs no board numbers of its own: the offset it seemed to want was the error, and the family's numbers fit once the reference does.

The same switch adds, at the end of the TETRA info screen, what the decode rate is made of: the blocks the tap
delivered and those that found the queue full, the tap's gaps and the samples the receiver gave up for other tasks,
the CRC counts the rate is worked out from, the share of the time its own task was working, how far the symbols
sit from where they belong, and, where a branch is read, what it arrives at against what it should: the mean of a
sample and the mean the pulse says a branch of this signal gives, which a path driven right matches, with how many
of every thousand samples sat at the converter's end. A board driven too hard shows the last one climbing, and no gain below
puts back what the sample never held. These tell the causes apart on a cell the radio hears well but decodes badly: dropped blocks or rests mean
the CPU ran out, gaps mean the tap lost samples, samples at the converter's end mean the chip drives the branch
too hard, and a mean far below the one the pulse asks for means the opposite - the branch arrives too quiet for
the detector, which the level and the gain loop's target are there to move.

## Screens

| Screen | Shows |
|---|---|
| Tools > TETRA | Network, carrier, share of blocks received right in the last second, the group talking and who, else why a call isn't heard (encrypted, private, not marked), the last group heard, the filter |
| Digits | A frequency to go to, in either mode |
| VFO, quick menu, Mode | After the last mode: TETRA, opened by Back (as any mode is accepted) on the VFO's frequency. Back is the VFO, in FM |
| OK: options | Network or direct mode, the search or scan, the memories, hear all or only the marked ones, private calls, encrypted calls shown or hidden, then up to 48 groups: marked ones in their order of priority, the rest latest first. OK marks one, digits add one not heard yet. The groups heard are remembered, dim until heard again |
| PTT | "TETRA: receive only" |
| Context key: info | Color code, area, carriers, level, offset, air interface encryption, neighbors. Direct mode: the repeater or gateway, the caller's network, carrier, level, offset |

An open TETRA screen is noted at power off only and opens again at start-up, which clears the note: a restart TETRA
itself caused ends on the channel. The mode, a frequency for each, the filter, the private calls choice and the marked groups are kept across power off
([settings-store.md](settings-store.md) 2.2). With no mark left, the filter goes off. `tetra_rx_view` fills everything from the receiver's task; a board's part is
`rx_wide_start` (`hal/hal_baseband.h`) with its scale and inverse; without `CONFIG_TETRA` the screens' calls are stubs.

## Tests

`make -C tests/host run-tetra`: `tetraTest` codes, modulates and receives a made-up cell and feeds the parser blocks of
noise with a right CRC. `tetraFollowTest` drives the follower over made-up cells, `tetraScanTest` the searches and the memories' stored form, `tetraRxTest`
the view and the list of groups, `tetraDmoTest` made-up direct mode calls on the air and through the receiver,
`tetraVoiceTest` the speech channel and the decoder with made-up codebooks. The screens are in the simulator's gallery (`tetra_*`).
`make -C tests/host run-tetrach` (`radioCoreTetraTest`): the radio core on TETRA channels, over a stub of the receiver.
