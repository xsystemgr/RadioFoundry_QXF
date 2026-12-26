// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Bring-up: read a board's keypad map off its own screen (CONFIG_KEY_PROBE, under BENCH_DIAG).
//
// A board whose matrix is not measured yet carries another radio's map, so its keys decode as the wrong ones: the
// menu cannot be opened and the diagnostics page cannot be reached from the keypad at all. With no debug adapter and
// no USB there is no way in. This takes the screen instead of starting the UI and shows what the scan reads, so one
// printed key at a time gives the pair it closes.
#ifndef KEY_PROBE_H
#define KEY_PROBE_H

// Draws the key state until the radio is switched off. Never returns. Called after the display, the graphics and the
// board's input are up (core/app/app.c); the board's lines come from hal_input_t.raw_line, when it offers one
void key_probe_run(void);

#endif
