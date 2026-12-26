// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus transmit guard: transmit only in a build with transmit on (D878UV_TX, on by default since the
// transmit plan's Task 8) and only in a band the board marks for transmit. A bench build (D878UV_TX_BENCH=1) adds the
// bring-up's limits and tools: every key-up ended at the bench limit whatever the core asks, the PA drive capped at
// Low, the debug link's drive and frequency overrides. Pure: radio_d878uv.c applies it, d878uvTxGuardTest checks it
#ifndef D878UV_TXGUARD_H
#define D878UV_TXGUARD_H

#include <stdbool.h>
#include <stdint.h>

#ifndef D878UV_TX
#define D878UV_TX		1	// 0: a receive-only image
#endif
#ifndef D878UV_TX_BENCH
#define D878UV_TX_BENCH		0
#endif
#if D878UV_TX_BENCH && !D878UV_TX
#error "D878UV_TX_BENCH needs D878UV_TX"
#endif
#define TXG_BENCH_LIMIT_MS	3000u
// A dry bench build (D878UV_TX_DRY=1, with D878UV_TX_BENCH=1): a key-up succeeds but keys nothing, so the baseband runs
// a DMR transmission (its burst line, PD0, toggles) with the RF chip and every PA line off. For the transmit plan's
// burst line check
#ifndef D878UV_TX_DRY
#define D878UV_TX_DRY		0
#endif

// The bench's power DAC (PA4, 12 bits) never past this until the transmit plan's power task: the owner skipped the
// stock reference, so power steps up from 0 and stops at the first clear reading on the measuring radio
#ifndef D878UV_TX_FULL_POWER
#define D878UV_TX_FULL_POWER	0	// 1: the power-level build, the calibration's levels uncapped (the owner's go-ahead)
#endif
#define TXG_BENCH_DAC_MAX	960u	// the calibration's Low level at 433 MHz (0x3C << 4), the owner's choice (512 was below the PA's turn-on)
static inline uint16_t txg_bench_dac(uint32_t want)
{
	return (uint16_t)(want > TXG_BENCH_DAC_MAX ? TXG_BENCH_DAC_MAX : want);
}

// The drive for a key-up: the debug link's bench override when set, else the calibration's value for the power level
// (cal878_dac; 0 refuses the key). Capped at TXG_BENCH_DAC_MAX in a bench build; full: the power-level build
// (D878UV_TX_FULL_POWER, the owner's go-ahead for keys above Low), where only the override stays capped
static inline uint16_t txg_drive(uint16_t bench_override, uint16_t cal, bool full)
{
	if (bench_override != 0u) {
		return txg_bench_dac(bench_override);
	}
	return full ? cal : txg_bench_dac(cal);
}

// The drive for a key-up in this build: a normal build the calibration's value as is (cal878_dac, the power level
// chosen in the core), a bench build txg_drive's
static inline uint16_t txg_key_drive(bool bench, uint16_t bench_override, uint16_t cal, bool full)
{
	return bench ? txg_drive(bench_override, cal, full) : cal;
}

// The key-up made at keyed_ms has run its limit by now_ms (the millisecond counter may wrap between them)
static inline bool txg_expired(uint32_t keyed_ms, uint32_t now_ms, uint32_t limit_ms)
{
	return now_ms - keyed_ms >= limit_ms;
}

// The burst watch: a DMR transmission ends when the baseband's burst line (PD0) stops changing, as when the baseband
// crashes with the line high and the PA gate would hold the PA up until PTT is released. A burst every 60 ms when
// working (bring-up session 51); the first comes after the baseband's call set-up, so the wait counts from the key-up
#define TXG_BURST_STALL_MS	1000u
typedef struct {
	uint32_t edges;		// the burst line's edge count when last seen to change
	uint32_t ms;		// and when
} txg_burst_watch_t;

static inline void txg_watch_start(txg_burst_watch_t *w, uint32_t edges, uint32_t now_ms)
{
	w->edges = edges;
	w->ms = now_ms;
}

// True once no edge came for TXG_BURST_STALL_MS
static inline bool txg_watch_stalled(txg_burst_watch_t *w, uint32_t edges, uint32_t now_ms)
{
	if (edges != w->edges) {
		txg_watch_start(w, edges, now_ms);
		return false;
	}
	return txg_expired(w->ms, now_ms, TXG_BURST_STALL_MS);
}

// Whether a key-up may go on: a build with transmit on, a band whose .tx is set, the frequency inside it
static inline bool txg_may_key(bool tx_on, bool band_tx, bool in_band)
{
	return tx_on && band_tx && in_band;
}

#endif
