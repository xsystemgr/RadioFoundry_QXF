<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 The RadioFoundry Authors -->
# TETRA downlink symbols from an FM discriminator

`CONFIG_TETRA` (`core/tetra/tetra_fm.h`). Receive only. Which radios have it is in
[the feature matrix](../feature-matrix.md).

**Licence first: everything in `core/tetra` but `tetra_fm.*` is GPL-3.0-or-later, so a build with `CONFIG_TETRA=y` is
GPL as a whole.** Read [core/tetra/README.md](../../core/tetra/README.md) before turning it on. This page describes
the MIT symbol layer, which is the part that is tested here and the part an MIT tree can keep.

## What this is, and what it is not

TETRA's downlink is π/4-DQPSK at 18000 symbols/s (EN 300 392-2 clause 5) — a *phase* modulation, where an FM radio's
receiver gives *frequency*. Those are one integration apart, and that is the whole trick: a wide discriminator's
samples are the carrier's frequency, so their running sum is its phase, and the phase step over one symbol is the
difference of that sum. The steps are ±45 and ±135 degrees.

Two consequences fall out of that and both matter to a board:

- **The tap's scale has to be known.** The sum is kept modulo one turn, so a level tracker cannot help: it cannot tell
  a turn of phase from a change of level. A board states its counts per kHz of deviation and has to be right.
- **A discriminator miscounts a whole turn** where the envelope passes next to zero — on a recorded cell about 7 % of
  the symbols. Modulo one turn that is nothing, which is why the phase is kept that way.

The layers above it — burst synchronization, channel coding, the speech decoder and the air-interface ciphers — are
in this tree under GPL, as the README says. A board reaches them by handing `tetra_rx_samples` what its tap reads;
until a board does, `CONFIG_TETRA=y` compiles them and the linker drops every one, which is worth knowing because the
image then comes out the same size as the default and nothing has gone wrong. There is no user interface for any of
it: what a board gets is a receive engine and a view of what it makes of the signal.

## What a board has to provide

| Requirement | Why |
|---|---|
| Samples at **32 kHz** | 18000 symbols/s needs better than two samples a symbol to place the instant |
| An ADC that sustains them | the shared tap averages several readings into a sample, but only as far as the ADC reaches (`SAMPLE_TAP_MAX_ADC_HZ`): past that the trigger arrives while a conversion is still running and the readings stop rather than slow down |
| **25 kHz IF** | the signal is 25 kHz wide; a 12.5 kHz filter cuts the outer phase steps |
| Flat to about **9 kHz**, or about 6 kHz with the board's inverse (`eq`) | a ±135 degree step a symbol is 6.75 kHz of deviation, and the transitions sit above that |
| A known **counts per kHz** | see above: the scale cannot be recovered from the signal |

This is wider than the soft modem's other modes ask for, which is why `CONFIG_TETRA` is off unless a board says its
tap reaches that far. A radio whose receive filtering rolls off in the voice band will not do, however fast it samples
— and many RF chips keep a voice high-pass and low-pass in the path that a register has to bypass first.

## Using it

```c
tetra_fm_t m;
tetra_fm_open(&m, 32000, counts_per_khz, eq, eq_n);	// eq: NULL for none
uint16_t n = tetra_fm_rx(&m, samples, n_samples, dibits);
```

`out` holds `n * 18000 / rate + 1`. Each dibit carries the first bit of the pair in bit 1 and a per-bit confidence
reachable with `TETRA_SURE`, which is that bit's distance from where *it* changes — so the two move independently, and
on the edge between two steps one bit is undecided while the other is as far from its own boundary as it gets.

`tetra_fm_err_deg` is the average distance of the steps from where they belong; a random input gives 22.
`tetra_fm_off_hz` is the carrier's offset, ±2250.

**`locked` is not a carrier detect.** It says the symbol instant was found. A tap reading a constant — an unmeasured
pin, a muted path — locks and reports no error at all, because a phase that never moves sits on a step as well as any
other. What gives it away is `tetra_fm_off_hz` railing at its limit. A board bringing a new tap up should check that
before it trusts anything above this layer. `tests/host/tetraFmTest.c` pins this down.

## Where this came from

All of it is M17Forge's, carried over unchanged: the symbol layer under MIT, everything above it under GPL. The tree
owner's decision to carry GPL here, and what it costs, is recorded in [AGENTS.md](../../AGENTS.md) rule 1 and in
[core/tetra/README.md](../../core/tetra/README.md).
