<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 M17Forge contributors -->
# Tools kept in the data flash

With `CONFIG_APPS` some tools are not in the firmware image: they are apps, stored in the board's data flash and run
from RAM while their screen is open. The program flash holds only the loader, their names in the menu and their texts.
A board needs an executable window of RAM it can lend (`hal_vocoder_t.window`, the one the DMR codec's code runs in)
and an apps area in its data flash (`hal_flash_map_t.apps_addr`, `apps_size`; `apps` in `board.toml`).

| Id | App | Spec |
|---|---|---|
| 1 | SSTV, when its own switch is off | [sstv.md](sstv.md) |
| 2 | Weather 433 | [weather.md](weather.md) |
| 3 | Ships AIS | [data9600.md](data9600.md) |
| 4 | Marine DSC | [dsc.md](dsc.md) |
| 5 | Aircraft ACARS | [acars.md](acars.md) |
| 6 | SSB and CW | [ssb.md](ssb.md) |
| 7 | FT8 | [ft8.md](ft8.md) |
| 8 | LoRa APRS | [lora.md](lora.md) |
| 9 | 406 beacons | [beacon406.md](beacon406.md) |
| 10 | TETRAPOL | [tetrapol.md](tetrapol.md) |

An id keeps its tool for good. All of them only receive, but LoRa APRS with `CONFIG_LORA_TX`.

## 1. The file

`make BOARD=<id> apps` links each app against the firmware's own symbols and packs them into `rfoundry_<id>_apps.bin`
(`tools/apps.py`). The apps follow each other, each from a 4 KB boundary: a 64-byte header
(`core/apps/app_image.h`), then its code. The first thing that is not a header ends the list.

| Offset | Size | Field |
|---|---|---|
| 0 | 4 | `0x4150374D` |
| 4 | 2, 2 | Version (1), id |
| 8 | 4 | CRC-32 of the firmware's `.bin` it was linked against |
| 12 | 4, 4, 4 | Where it runs, the bytes stored, the RAM it takes with its zeroed part |
| 24 | 4 | Address of its `app_ops_t` |
| 28 | 4 | CRC-32 of the bytes stored |
| 32 | 16 | Name, zero filled |
| 48 | 12 | 0 |
| 60 | 4 | CRC-32 of the 60 bytes before |

An app calls the firmware's functions by their address, so it runs with that one image and no other. The radio works
out its own image's CRC-32 the first time (about 0.2 s) and compares. The room for ETSI's TETRA tables counts as empty,
as it was built: a radio whose user filled them in runs the same apps.

## 2. Opening and closing

The UI task checks the header, borrows the window, copies the code, checks its CRC-32 and zeroes the rest. The radio
task runs the receiver (`service`), the UI task the screen (`draw`, `key`). One app at a time.

- **There is no DMR voice while an app is open**: the codec's code is what was in the window. It comes back when the
  app closes.
- An app closes with its screen, and when the window is wanted back (a firmware upload).
- PTT works as before, on the user's channel, not on the frequency the app listens to. An app with `ptt` in its
  `app_ops_t` takes PTT as a key of its own while its screen is on top (LoRa APRS: the position now).

| Shown | Why |
|---|---|
| The tools are of another version... | The CRC-32 differs: the firmware changed and the tools did not. Under it, the CRC-32 of this firmware and the one the tool was built with |
| Busy: try again | The window is not free: another app is closing |
| Install the tools again | Nothing in the area, or the code's CRC-32 is wrong |

## 3. Into the radio

A release's tools travel beside its image (`rfoundry-<board>-<version>.apps`, named with size and SHA-256 under `apps`
in the manifest). After an install or an update the web installer writes them by itself
(`site/static/js/flasher/apps.js`), over the fast codeplug protocol ([cps-fast.md](cps-fast.md)): only the blocks that
differ, the first block last, so a write cut short leaves no list rather than a broken one; then it compares them all.
`tools/apps.py install` does it from a computer.

## 4. What the tools keep

The apps take the first 128 KB of their area. The rest is what two of them keep (`core/apps/app_store.h`), and an install
leaves it as it is:

| From | Size | What |
|---|---|---|
| 0x20000 | 12 slots of 20 KB | SSTV pictures ([sstv.md](sstv.md)): a header of 64 bytes, then RGB332. The oldest is written over |
| 0x60000 | 64 KB | FT8's stations ([ft8.md](ft8.md)): a ring of records of 32 bytes |

The site's **Tools > What your radio heard** page (`site/static/js/radio-files.js`) reads both over the fast codeplug
protocol, as it reads any block. It makes PNG, CSV and ADIF of them. The credit goes in a band under a picture, never
over it. It can delete them.
