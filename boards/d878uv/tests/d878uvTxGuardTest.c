// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The transmit guard (txguard.h): a bench switch and a time limit around every key-up
#include <stdio.h>
#include "txguard.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	CHECK(!txg_expired(1000, 3999, 3000));
	CHECK(txg_expired(1000, 4000, 3000));
	CHECK(txg_expired(0xFFFFFF00u, 0x00000BB8u, 3000));	// across the millisecond counter's wrap
	CHECK(D878UV_TX == 1);					// released: every build transmits by default
	CHECK(D878UV_TX_BENCH == 0);				// the bench's limits and overrides only when asked for
	CHECK(!txg_may_key(false, true, true));			// a build with transmit off (D878UV_TX=0) never keys
	CHECK(!txg_may_key(true, false, true));			// the band's .tx false
	CHECK(!txg_may_key(true, true, false));			// out of band
	CHECK(txg_may_key(true, true, true));
	CHECK(TXG_BENCH_LIMIT_MS == 3000u);
	// The bench's power DAC cap: the calibration's Low level at 433 MHz (0x3C << 4), the owner's choice once 512 proved
	// below the PA's turn-on (only the RF chip's leakage came out up to 256)
	CHECK(TXG_BENCH_DAC_MAX == 960u);
	CHECK(txg_bench_dac(0) == 0);
	CHECK(txg_bench_dac(512) == 512);
	CHECK(txg_bench_dac(960) == 960);
	CHECK(txg_bench_dac(4095) == 960);
	// The key-up's drive: the bench override if set, else the calibration's level; capped unless full power is built
	CHECK(txg_drive(0, 1136, false) == 960);		// Mid from the calibration, capped at Low in a bench build
	CHECK(txg_drive(0, 1136, true) == 1136);		// the power-level build: the calibration's value as is
	CHECK(txg_drive(0, 0, true) == 0);			// no calibration: no drive (the key is refused)
	CHECK(txg_drive(512, 1136, true) == 512);		// the debug link's override wins
	CHECK(txg_drive(4095, 1136, false) == 960);		// and is capped too
	CHECK(txg_drive(4095, 1136, true) == 960);		// the override never past the cap, even then
	// A normal build: the calibration's drive for the level, no bench cap, no override
	CHECK(txg_key_drive(false, 0, 1424, false) == 1424);	// Turbo as calibrated
	CHECK(txg_key_drive(false, 512, 1424, false) == 1424);	// a stale bench override has no say
	CHECK(txg_key_drive(false, 0, 0, false) == 0);		// no calibration: the key is refused
	CHECK(txg_key_drive(true, 0, 1424, false) == 960);	// a bench build: capped as before
	CHECK(txg_key_drive(true, 512, 1424, true) == 512);	// and its override
	// The burst watch (a DMR transmission whose baseband stopped bursting: the burst line stuck, the PA held up by the
	// gate): stalled once no new edge came for TXG_BURST_STALL_MS, counted from the key-up until the first edge
	CHECK(TXG_BURST_STALL_MS == 1000u);
	txg_burst_watch_t w;
	txg_watch_start(&w, 77, 5000);				// keyed at 5.000 s, 77 edges before
	CHECK(!txg_watch_stalled(&w, 77, 5999));		// the baseband's start-up: no edge yet
	CHECK(txg_watch_stalled(&w, 77, 6000));		// none for 1 s: stalled
	txg_watch_start(&w, 77, 5000);
	CHECK(!txg_watch_stalled(&w, 78, 5900));		// an edge: the watch moves on
	CHECK(!txg_watch_stalled(&w, 78, 6899));
	CHECK(txg_watch_stalled(&w, 78, 6900));		// then none for 1 s
	txg_watch_start(&w, 0xFFFFFFFFu, 0xFFFFFF00u);	// across both counters' wrap
	CHECK(!txg_watch_stalled(&w, 0, 0x00000200u));
	CHECK(txg_watch_stalled(&w, 0, 0x00000200u + 1000u));
	if (failures) {
		printf("d878uvTxGuardTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvTxGuardTest: passed\n");
	return 0;
}
