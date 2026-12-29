// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 M17Forge contributors
// Copyright (c) 2026 The RadioFoundry Authors
// The block core/radio/radio_tetra.c runs in: receiver state, the scan, the sample and speech rings, and the mode's
// own task stack. It is taken from the shared engine memory (radio_air.h), which the air modes use one at a time, so
// the layout has to be visible where that memory is sized - the same reason radio_nxdn_mem.h and radio_ysf_mem.h
// exist. Upstream borrows the P25 engine's block instead, which this radio does not build.
#ifndef RADIO_TETRA_MEM_H
#define RADIO_TETRA_MEM_H

#include "config.h"
#if CONFIG_TETRA
#include <stdint.h>
#include "tetra/tetra_rx.h"
#include "tetra/tetra_scan.h"

// The tap's samples, a power of two: 64 ms at 32 kHz. Upstream keeps 128 ms, and so should this - it is the ring
// that has to survive a redraw during a call - but the radio it is built for has not the memory. At 128 ms the image
// is 3,384 B over, at 96 ms 1,336 B over, and at 64 ms it fits with 712 B to spare
// (docs/spec/hardware-djmd5.md 8). A radio with more RAM should raise it
#define RADIO_TETRA_RING	2048u
// Decoded speech at 8 kHz, a power of two: 128 ms. Upstream keeps 256 ms; this radio has not the memory for both
// rings at their full size, and of the two this is the one a late redraw does not reach
#define RADIO_TETRA_PCM_RING	1024u
// The mode's own task, which runs the receiver
#define RADIO_TETRA_STACK	6144u

typedef struct {
	tetra_rx_t rx;
	tetra_scan_t scan;
	int16_t ring[RADIO_TETRA_RING];
	int16_t pcm[RADIO_TETRA_PCM_RING];
	uint64_t stack[RADIO_TETRA_STACK / 8u];
} radio_tetra_mem_t;

#endif	// CONFIG_TETRA
#endif
