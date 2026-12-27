<!-- SPDX-License-Identifier: GPL-3.0-or-later -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# TETRA receive — provenance and licence

**Read this before building with `CONFIG_TETRA=y` or sending any of it anywhere.**

## What is here, and under what licence

| Files | Licence | Where from |
|---|---|---|
| `tetra_fm.c`, `tetra_fm.h` | **MIT** | M17Forge. The symbol layer: an FM discriminator's samples to π/4-DQPSK dibits |
| everything else in this directory | **GPL-3.0-or-later** | M17Forge, which in turn carries work from the projects below |
| `../../hal/hal_raw.h` | **GPL-3.0-or-later** | M17Forge; needed by `tetra_iq.h` |

Third-party work inside the GPL files, as `THIRD_PARTY` in this directory records:

| Component | File | Licence |
|---|---|---|
| speech decoder | `tetra_acelp.c` | mbelib-neo, **GPL-2.0-or-later** |
| Reed-Muller decoder | `tetra_dl.c` | tetra-kit, **GPL-3.0** |
| air interface ciphers | `tetra_tea.c` | TETRA_crypto (Midnight Blue), **Apache-2.0** |

The AMBE/ACELP **codec tables are not here** and are not to be committed, as
[AGENTS.md](../../AGENTS.md) rule 2 says.

## What this means for the firmware

**Building any board with `CONFIG_TETRA=y` makes that image GPL-3.0-or-later as a whole.** GPL-3 cannot be
relicensed under this tree's MIT, so the combined work takes the stronger licence. MIT is GPL-compatible, so this is
a legitimate combination — RadioFoundry's own MIT notices stay exactly where they are and must not be stripped.

The obligations attach to **distribution**, not to private use. While this fork stays internal, nothing is owed.
If an image built with `CONFIG_TETRA=y` is handed to anyone — a `.bin`, a release, a radio with it flashed — then
that recipient is owed the complete corresponding source under GPL-3, this directory included, and the notices.

`CONFIG_TETRA=n`, the default on every board, builds none of it, and such an image is unaffected.

## Not for upstream

Upstream RadioFoundry is MIT and cannot take a line of the GPL files. Anything meant to go back upstream must be
built on a branch that has none of this directory but `tetra_fm.*`. Keep that in mind before proposing a pull
request from a branch that carries it.

## Going MIT again

Deleting every file in this directory other than `tetra_fm.c`, `tetra_fm.h` and this README, dropping
`hal/hal_raw.h`, and building with `CONFIG_TETRA=n` leaves an MIT tree with the symbol layer intact. That is what
`CONFIG_TETRA_FM` alone covers, and what `tests/host/tetraFmTest.c` tests.

## One thing worth deciding on purpose

`tetra_tea.c` implements TETRA's air interface encryption (TEA1/2/3). Receiving unencrypted TETRA is ordinary
monitoring; decrypting traffic that someone encrypted is not the same thing, and in most of Europe, Greece
included, it is unlawful regardless of who holds a licence. The file is not needed to receive unencrypted
transmissions: removing it costs nothing for that use. Left in place because it came with the stack and the choice
is the tree owner's, not this file's.
