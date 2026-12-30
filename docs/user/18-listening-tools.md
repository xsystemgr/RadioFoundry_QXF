<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->

# Ships, aircraft and weather sensors

On radios that keep tools in their data flash (`CONFIG_APPS`, [radios](23-radios.md)), the **Tools** menu has
screens that receive data and show it as text, and a receiver of single sideband. Only [LoRa APRS](#lora-aprs) transmits.

| Tool | What it hears | What you need |
|---|---|---|
| **Weather 433** | Home weather sensors around 433.92 MHz | Be within some tens of meters. Most send once a minute |
| **Ships AIS** | Ships' positions, 161.975 and 162.025 MHz | The sea in view |
| **Marine DSC** | Ships' calls on channel 70, 156.525 MHz | The sea in view. Calls are few |
| **Aircraft ACARS** | Airliners' text messages, 131 MHz | Aircraft or an airport in view |

While one is open **DMR voice does not sound**, and the radio does not hear your channel. PTT still transmits, on your
channel. **Back** closes the tool and everything returns.

| Key | Weather 433 | Ships AIS | Marine DSC | Aircraft ACARS |
|---|---|---|---|---|
| Up / Down, knob | Move the list | Choose a ship | Choose a call | Choose a message |
| **OK** | Frequency: automatic or a fixed one | Details | Details | The text |
| **#** | | Channel: both, A or B. In the details, the ship's place as a code for your phone's camera | | Channel. In the text, the next page |

Ships are in order of distance when the radio knows where it is ([Position](17-settings.md#position)).

**Marine DSC is not a safety watch.** Don't rely on it for distress calls.

## 406 beacons

**Tools > 406 beacons** hears the distress beacons that ships (EPIRB), aircraft (ELT) and people (PLB) carry, on
406 MHz. It only listens. A beacon sends for half a second about every 50 seconds, so wait a few minutes.

- **Self-test** or **Test**: somebody is checking a beacon. You can read your own this way: do the self-test its manual
  describes, near the radio. **Never turn a beacon on to try it**: that starts a rescue.
- **DISTRESS**: not a test. Call the emergency number or the coast guard, and give them the 15 digits and the position
  on the screen.

**OK** opens a beacon and goes back to the list. The number after its kind is its country's, as in an MMSI (224 is
Spain, 366 the United States). Many beacons send no position, and the newest, second-generation ones are not read.

**This is not a safety watch.** The satellites are. Not tried with a real beacon yet.

## TETRAPOL

**Tools > TETRAPOL** finds a TETRAPOL network on 390-400 MHz and shows its group calls. It goes to the ones sent in
clear by itself and plays them. It only listens. Calls marked **Encr.** are encrypted: they are shown, never played.
On many networks every call is.

1. Press **Left** or **Right** to choose how far apart the network's channels are: **10 kHz** (France) or **12.5 kHz** (other countries).
   With the wrong one the calls may show but not be heard.
2. Press **#** to search. It takes a few minutes. If you know a control channel, type its frequency instead: 432155 is
   432.155 MHz.
3. The calls appear with their group and channel. **>** marks the one you hear. The radio never goes to the encrypted
   ones, so they don't delay the others. While it is on a call it can't hear the rest.
4. Choose a call with **Up** and **Down**, and press **OK** to hear only its group. **OK** again: all groups.

The radio keeps the network, the group and the spacing for the next time.

**The voice.** Three speech tables belong to the TETRAPOL Forum and no image carries them. Before it installs, the web
installer has a step for them: it links to the Forum's document on Airbus's site and puts the tables into your image on
your own computer (choose the PDF as it is); it remembers them for the next update. You can go on without the voice: then
the calls show, and the tool says **No sound: no tables**. A filled image is for your own radio: don't pass it on. On the
command line: `tools/tetrapol_tables.py DOCUMENT.pdf --image IMAGE.bin -o FILLED.bin`.

In many countries, listening to these networks, or telling what you
hear, is against the law: check yours. It works on air with RF set-up A and,
from v26.12.39 on, with set-up B.

## SSB and CW

**Tools > SSB and CW** plays single sideband voice and Morse, and writes Morse and RTTY as text. It opens on the
frequency of your channel or VFO.

| Key | Action |
|---|---|
| Up / Down, knob | Tune |
| **OK** | The step: 10 Hz, 100 Hz, 1 kHz or 5 kHz |
| **#** | USB, LSB, CW or RTTY |
| 0-9 | Type a frequency, three digits of MHz first: 027555 is 27.555, 1443 is 144.300. **OK** ends it |
| Hold **OK** | The memories |

**Memories.** The first row saves the frequency you are on, up to 16. Yours follow, then the usual calling
frequencies of CB, 10 m, 6 m, 2 m and 70 cm. **OK** tunes one, **#** deletes one of yours. They stay after an update.

Tune until the voice sounds natural. In CW, a station on the frequency sounds at 700 Hz. The radio's antenna is made for
VHF and UHF: on 27, 28 and 50 MHz it hears little without one for the band.

**RTTY** is the amateur one: 45 baud, 170 Hz of shift. Type the frequency the station gives, its upper tone, or open the
memory 28.085 RTTY. The line over the text shows how far off the station is: tune until it reads near 0 Hz. The tool
follows a station up to about 50 Hz to either side, and one sent upside down too.

## FT8

**Tools > FT8** shows the messages of amateur FT8 stations, every 15 seconds: the report in dB, the text, and at the
right the kilometers to the station when its message carries a locator and the radio knows its own place. Calls to
everyone (CQ) are in another color.

**The clock must be right within a second.** The tool takes the time from the GPS when it has a fix. The web
installer's GPS quick start and an FM station with RDS set the clock too. By hand, in **Tools > Clock**, type the next
minute and press **OK** as it begins. Once two stations are heard, the tool corrects what is left.

| Key | Action |
|---|---|
| Up / Down, knob | Move the list |
| **#** | The log. **#** again: the farthest first |
| **OK** | The band: 28.074, 50.313, 50.323, 144.174, 432.174, 18.100, 21.074 or 24.915 MHz |

FT8 is busiest on 28 and 50 MHz, where the radio needs an antenna for the band.

**The log** keeps each station once a day and band, some 2000 of them, also with the radio switched off. Leave the radio
listening and look later at how far it heard: it does not switch itself off while the tool is open.

## LoRa APRS

**Tools > LoRa APRS** shows the amateur stations of the LoRa APRS network on 433.775 MHz, sends your position there and
exchanges short messages. You need an amateur license and your callsign in the radio ([APRS](13-aprs.md)). It works
only while the tool is open.

| Key | In the list | In a station's text | In the menu |
|---|---|---|---|
| Up / Down, knob | Choose a station | | Choose a row |
| **OK** | Its text | Back to the list | Change it, send or open |
| **#** | The menu | Write to that station | Back to the list |

- **PTT** sends your position at once while the tool is on the screen, if there is a position; it doesn't talk on your
  channel there. With **Lock PTT** on and the keys locked it does nothing.
- **Send position now** sends one beacon. **Interval** sends them by itself: every 2 to 30 minutes, or **On foot**,
  **Bicycle** or **Car**, more often the faster you go and when you turn, and every 15 minutes standing still.
- **In background** goes on sending your position at that interval with the tool closed, on any channel and mode. It
  waits until the radio has been quiet for 5 seconds, so it never cuts a call. During the 2 to 5 seconds of each beacon
  you don't hear your channel and the keys don't answer; **PTT** stops it, and it is sent later. It also waits while
  another tool is listening or the monitor is on. A dark screen stays dark; the red and
  green LEDs light together. Messages still need the tool open.
- **Comment**, up to 40 characters, goes with the position, in every beacon or one of several (**Comment every**). A
  shorter packet leaves the channel free for others: every 5 characters are 0.16 s.
- **Battery voltage** adds it after the comment, as `M17Forge 7.9V`.
- **Messages** has those received; **#** on one answers it. The line on top follows yours: `1/3` is the first of three
  tries, `OK` means it was received. Leaving the tool gives up one still under way.
- **Path** `WIDE1-1` lets one gateway or digipeater repeat you. **Frequency** steps through 433.775 MHz (Europe),
  439.9125 MHz (United Kingdom) and **Custom**: on Custom, type a frequency between 430 and 440 MHz and press **OK**
  (**Back** with nothing typed returns to 433.775).

The radio has no LoRa chip and sees a part of the signal only, so **it hears less far than a LoRa tracker**; its
transmissions are normal ones. While it sends, 2 to 5 seconds, it does nothing else. Tested with a LoRa APRS gateway at
500 mW; the higher power levels are not tried yet.

## Take it to your computer

SSTV keeps its last 12 pictures and FT8 its log. The site's **Tools > What your radio heard** page reads both over the
cable. It saves the pictures as PNG and the log as ADIF or CSV, makes an image of your farthest stations to share, and
can empty the radio.

## The tool doesn't open

The tools belong to one firmware version. The web installer loads them after the firmware. If the radio says
**The tools are of another version** or **Install the tools again**, run the web installer's update again and
keep the page open and the cable in until it says the tools are loaded.

A radio next to a computer or a charger hears much less: move it away, near a window or outdoors.
