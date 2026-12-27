// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 C31AG
// TETRA downlink symbols from one mixer branch: pi/4-DQPSK (EN 300 392-2 5), 18000 symbols/s, receive only.
//
// Some RF chips' discriminator folds TETRA's large phase steps, but give the zero-IF signal before it on the same
// output, one branch of the two (I or Q). Tuned a few kHz beside the carrier, that branch alone tells the symbols: it
// is the real part of the signal turning at the offset, and a sequence detector that knows the pulse and the
// carrier's phase finds the only sequence that fits. The further the carrier, the less of the band folds onto itself at 0
// and the clearer that is, up to where the sampling cuts it: at 32 kHz 3370 Hz is good, 2250 Hz less so, 1125 Hz bad.
//
// The detector is a Viterbi of 8 states: the phase of the last symbol (4, as even and odd symbols take turns on two grids 45
// degrees apart) and which pair of the 4 the one before had. The rest of the pulse comes from each state's own history. A
// symbol is decided on as soon as the samples three quarters of a symbol before it are in: what is left of it then goes
// into the choices after it. The best path steers the carrier's phase, its offset and the symbol instant.
#ifndef TETRA_IQ_H
#define TETRA_IQ_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_raw.h"

#define TETRA_IQ_STATES		8
#define TETRA_IQ_KEEP		3	// symbols

typedef struct {
	int16_t off_hz;			// hal_baseband_raw_t's
	uint32_t step;			// symbols a sample, Q16
	int32_t t;			// the newest sample's time from the symbol being decided, Q16 symbols
	uint32_t th;			// the carrier's phase at that symbol, 2^32 a turn
	int32_t om;			// and what it turns a symbol
	int32_t dc;			// Q8
	uint32_t gain, want;		// a sample to Q12, Q16; the mean |sample| that is to give, Q12
	uint16_t mul;			// gain as what a sample is multiplied by, and shifted
	uint8_t shift;
	uint32_t level;			// of the samples, summed
	uint16_t level_n;
	uint32_t cost[2][TETRA_IQ_STATES];	// now and the step before, taking turns; low is theirs to take off
	uint32_t path[2][TETRA_IQ_STATES];	// 16 symbols' phases, 2 bits each, the newest lowest
	uint32_t low;
	uint32_t best;			// the best path
	uint32_t sure;			// how sure its last 10 symbols are, 3 bits each
	struct {			// what each of the last merges gave up, by state
		uint32_t diff[TETRA_IQ_STATES], gap[TETRA_IQ_STATES];
	} merge[TETRA_IQ_KEEP];
	// The samples of this symbol (at) and of the ones before, Q12, less what the symbols long decided add; q: the
	// imaginary part of that; tap: the pulse's newest three turned by the carrier; idx: where in the pulse it was
	struct {
		int32_t y, q;
		int16_t tap[3][2];
		int16_t c, s;
		uint16_t idx;
	} in[TETRA_IQ_KEEP][2];
	uint8_t ny[TETRA_IQ_KEEP], at, now;
	uint8_t odd;			// which grid the symbol being decided is on
	uint16_t n;			// symbols since the try or the lock
	uint16_t rest;			// symbols still to leave out (tetra_iq_rest)
	uint8_t fresh;			// after them: steps until the costs mean something again
	uint8_t wake;			// after them: steps with the loops pulling harder
	uint32_t err;			// average cost of a sample, Q12 of the signal's power
	uint16_t hyp, likely, best_err;	// search: the instant, phase and offset being tried, and the best so far
	int32_t off;			// the offset kept from the last lock, as om
	bool locked, known;
	// Read several times a sample, so in RAM: out of flash they push the code out of a small cache and back
	int16_t circle[256][2];		// a turn, cosine and sine, Q12
	int16_t pulse[HAL_RAW_PULSE_N][2];
} tetra_iq_t;

bool tetra_iq_open(tetra_iq_t *m, uint32_t rate_hz, const hal_baseband_raw_t *raw);
// As tetra_fm_rx: samples in, dibits out with TETRA_SURE. Returns how many
uint16_t tetra_iq_rx(tetra_iq_t *m, const int16_t *x, uint16_t n, uint8_t *out);
// The next n symbols aren't needed: while locked they come out as 0, not sure at all, for next to no work, with the
// carrier's phase and the instant counted on. The detector starts over after them: TETRA_IQ_LEAD more until they are right
#define TETRA_IQ_LEAD	36u
#define TETRA_IQ_DEPTH	9u		// how old the symbol given out is
void tetra_iq_rest(tetra_iq_t *m, uint16_t n);
// As tetra_fm_err_deg: 0 clean, 22 noise
uint8_t tetra_iq_err_deg(const tetra_iq_t *m);
int16_t tetra_iq_off_hz(const tetra_iq_t *m);

#endif
