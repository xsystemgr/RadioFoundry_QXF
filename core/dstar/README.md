<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# D-STAR DV — provenance and licence

**Read this before building with `CONFIG_DSTAR=y` or sending any of it anywhere.**

## What is here, and under what licence

| Files | Licence | Where from |
|---|---|---|
| `dstarVoice.c`, `dstarVoice.h` | **MIT** | M17Forge. The voice layer between the stream and the vocoder |
| everything else in this directory | **GPL-3.0-or-later** | M17Forge, carrying work by lyra XE1POC |
| `../radio/radio_dstar.c`, `../radio/radio_dstar.h` | **GPL-3.0-or-later** | M17Forge; the radio core's D-STAR mode |
| `../dsp/micagc.h`, `../dsp/rx_agc.c`, `../dsp/rx_agc.h` | **MIT** | M17Forge; needed by the voice path, and usable on their own |

The two MIT files in this directory and the three MIT ones in `core/dsp` are **not** made GPL by sitting beside GPL
code. They keep their own notices and can be taken anywhere MIT allows, including upstream.

The AMBE **codec tables are not here** and are not to be committed, as [AGENTS.md](../../AGENTS.md) rule 2 says.
`core/mbe` is the interface to a codec supplied separately.

## What this means for the firmware

**Building any board with `CONFIG_DSTAR=y` makes that image GPL-3.0-or-later as a whole.** GPL-3 cannot be
relicensed under this tree's MIT, so the combined work takes the stronger licence. MIT is GPL-compatible, so this is
a legitimate combination — RadioFoundry's own MIT notices stay exactly where they are and must not be stripped.

The obligations attach to **distribution**. While an image built this way is not handed to anyone, nothing is owed.
Once it is, that recipient is owed the complete corresponding source under the GPL.

`CONFIG_DSTAR` is **off by default on every board**, so a default image is unaffected and stays MIT. A branch meant
for a pull request upstream carries none of this directory.

## Where it stands

Stage 1: the sources are in the tree, behind the switch, and both build cleanly. The mode is **not wired up yet** —
the radio task, the UI, the debug link and the hotspot each have their own D-STAR touchpoints upstream, and those
come next. `CONFIG_DSTAR=y` therefore builds the code but does not yet give a usable D-STAR mode.

Nothing here has been heard on a radio.
