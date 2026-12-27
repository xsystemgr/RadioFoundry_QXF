// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// TETRA's symbol layer (core/tetra/tetra_fm.h): that the tap turns a discriminator's frequency into phase at the scale
// it was told, that a step maps to the dibit its quadrant belongs to and is marked unsure on a quadrant's edge, and
// that a synthesized pi/4-DQPSK carrier at 32 kHz comes back as the dibits it was built from.
//
// The mapping of a dibit to its phase step is the standard's and lives in the layers above this one, which are not in
// this tree, so this test does not assert one: it reads the mapping from tetra_fm_dibit and checks the chain against
// itself. What it does assert is the arithmetic the tap documents, which is where a wrongly scaled board tap shows up.
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "tetra/tetra_fm.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define RATE		32000u	// what the tap's comment asks for
#define CPK		1000u	// counts a kHz of deviation: a board's tap scale
#define TURN		4294967296.0	// 2^32, a turn of phase

// A quarter turn and an eighth, as the steps of pi/4-DQPSK: +-45 and +-135 degrees
#define DEG(d)		((uint32_t)((int64_t)(d) * 4294967296LL / 360))

// A sample for a frequency in Hz, at the tap's scale
static int16_t sample_for_hz(double hz)
{
	return (int16_t)(hz / 1000.0 * (double)CPK);
}

static void test_tap_scale(void)
{
	tetra_tap_t t;

	CHECK(tetra_tap_open(&t, RATE, CPK, NULL, 0));

	// A constant frequency is a constant phase slope: after one second of samples at 1 kHz the phase has turned 1000
	// times, so modulo a turn it is back where it started, and after a quarter of 1/1000 s it is a quarter turn on
	uint32_t ph0 = t.ph;
	for (unsigned i = 0; i < RATE / 1000u / 4u; i++) {
		(void)tetra_tap(&t, sample_for_hz(1000.0));
	}
	uint32_t moved = t.ph - ph0;
	// 8 samples of 1 kHz at 32 kHz is 8/32 of a cycle: a quarter turn, within the tap's rounding
	int32_t err = (int32_t)(moved - DEG(90));
	CHECK(err > -(int32_t)DEG(2) && err < (int32_t)DEG(2));

	// The sign follows the frequency's
	tetra_tap_open(&t, RATE, CPK, NULL, 0);
	ph0 = t.ph;
	for (unsigned i = 0; i < 8; i++) {
		(void)tetra_tap(&t, sample_for_hz(-1000.0));
	}
	err = (int32_t)(t.ph - ph0) + (int32_t)DEG(90);
	CHECK(err > -(int32_t)DEG(2) && err < (int32_t)DEG(2));

	// Zero frequency does not move the phase at all
	tetra_tap_open(&t, RATE, CPK, NULL, 0);
	ph0 = t.ph;
	for (unsigned i = 0; i < 64; i++) {
		(void)tetra_tap(&t, 0);
	}
	CHECK(t.ph == ph0);
}

static void test_dibit_quadrants(void)
{
	// The four steps are four different dibits: whatever the standard's order, the quadrants do not collide
	uint8_t d[4];
	const int deg[4] = { 45, 135, -45, -135 };

	for (int i = 0; i < 4; i++) {
		d[i] = (uint8_t)(tetra_fm_dibit(DEG(deg[i])) & 3u);
	}
	for (int i = 0; i < 4; i++) {
		for (int j = i + 1; j < 4; j++) {
			CHECK(d[i] != d[j]);
		}
	}

	// Each bit's confidence is its own distance from where that bit changes, so the two do not move together: at a
	// quadrant's centre both have some margin, while on the edge between two steps one bit is undecided and the
	// other is as far from its own boundary as it gets. The sum is the same either way; the smaller of the two is
	// what separates them
	uint8_t mid = tetra_fm_dibit(DEG(45));
	uint8_t edge = tetra_fm_dibit(DEG(90));
	uint8_t mid_min = TETRA_SURE(mid, 1) < TETRA_SURE(mid, 0) ? TETRA_SURE(mid, 1) : TETRA_SURE(mid, 0);
	uint8_t edge_min = TETRA_SURE(edge, 1) < TETRA_SURE(edge, 0) ? TETRA_SURE(edge, 1) : TETRA_SURE(edge, 0);
	CHECK(mid_min > 0);
	CHECK(edge_min == 0);
}

// The phase in turns at a time given in symbol periods: whole symbols behind it, plus the part of the one it is in
static double phase_at(double tau, const uint8_t *dibits, const int *step_deg_of_dibit)
{
	unsigned k = (unsigned)tau;
	double p = 0.0;

	for (unsigned i = 0; i < k; i++) {
		p += (double)step_deg_of_dibit[dibits[i] & 3u] / 360.0;
	}
	return p + (tau - (double)k) * (double)step_deg_of_dibit[dibits[k] & 3u] / 360.0;
}

// Build a carrier from dibits. A discriminator's sample is the carrier's average frequency over that sample, which is
// the phase's difference across it: a symbol is only 1.78 samples here, so a symbol's boundary falls inside a sample
// more often than not and holding one frequency for whole samples would put the phase step itself out by up to half a
// symbol's worth. No pulse shaping, so the transitions are sharp and a few symbols an interval land off their quadrant
static uint16_t synth(const uint8_t *dibits, uint16_t n_sym, int16_t *out, uint16_t out_max,
		      const int *step_deg_of_dibit)
{
	const double per_samp = (double)TETRA_FM_SYM_RATE / (double)RATE;	// symbols in a sample
	double prev = 0.0;
	uint16_t n = 0;

	while (n < out_max && (double)(n + 1u) * per_samp < (double)n_sym - 1.0) {
		double cur = phase_at((double)(n + 1u) * per_samp, dibits, step_deg_of_dibit);
		out[n++] = sample_for_hz((cur - prev) * (double)RATE);
		prev = cur;
	}
	return n;
}

static void test_link(void)
{
	// Read the mapping out of the demodulator so the test does not restate the standard
	int step_of[4];
	const int deg[4] = { 45, 135, -45, -135 };
	for (int i = 0; i < 4; i++) {
		step_of[tetra_fm_dibit(DEG(deg[i])) & 3u] = deg[i];
	}

	// A sequence with every step and every pair of them, repeated: the timing recovery needs a while to settle
	static const uint8_t pattern[] = { 0, 1, 2, 3, 0, 2, 1, 3, 3, 1, 2, 0, 1, 1, 2, 2, 3, 3, 0, 0 };
	static uint8_t dibits[4000];
	for (unsigned i = 0; i < sizeof dibits; i++) {
		dibits[i] = pattern[i % (sizeof pattern)];
	}

	static int16_t x[8000];
	uint16_t n = synth(dibits, (uint16_t)(sizeof dibits), x, (uint16_t)(sizeof x / sizeof *x), step_of);

	tetra_fm_t m;
	CHECK(tetra_fm_open(&m, RATE, CPK, NULL, 0));

	static uint8_t out[8000];
	uint16_t got = tetra_fm_rx(&m, x, n, out);
	CHECK(got > 0);

	// The steps sit near their quadrants, well clear of the 22 degrees a random input gives. It is not near zero:
	// the carrier is unshaped, so a sharp transition inside a sample drags the instants either side of it
	CHECK(m.locked);
	CHECK(tetra_fm_err_deg(&m) < 18);

	// The carrier was built with no offset, so none should be reported
	int16_t off = tetra_fm_off_hz(&m);
	CHECK(off > -200 && off < 200);

	// The dibits come back. The modem finds its own symbol instant, so the stream can start at any offset within the
	// pattern: look for the alignment, then every symbol after the first few has to match
	if (got > 200) {
		unsigned best = 0, best_hits = 0;
		for (unsigned off_i = 0; off_i < sizeof pattern; off_i++) {
			unsigned hits = 0;
			for (unsigned i = 100; i < 200; i++) {
				if ((out[i] & 3u) == pattern[(i + off_i) % (sizeof pattern)]) {
					hits++;
				}
			}
			if (hits > best_hits) {
				best_hits = hits;
				best = off_i;
			}
		}
		CHECK(best_hits >= 90);
		unsigned bad = 0;
		for (unsigned i = 200; i < got - 1u; i++) {
			if ((out[i] & 3u) != pattern[(i + best) % (sizeof pattern)]) {
				bad++;
			}
		}
		// A few symbols an interval differ, from the unshaped transitions above. A tap at the wrong scale or the
		// wrong rate does not land anywhere near this: it is the scale this catches, not the last percent
		CHECK(bad * 20u < (got - 201u));	// under five percent
	}
}

static void test_a_flat_tap_is_not_a_carrier(void)
{
	// Worth knowing before a board trusts it: locked says the symbol instant was found, not that anything is on the
	// pin. A tap reading a constant - which is what an unmeasured pin gives - locks, and reports no error at all,
	// because a phase that never moves sits on a step as well as any other. What does give it away is the carrier
	// offset, which rails: nothing is where a quadrant is
	tetra_fm_t m;
	CHECK(tetra_fm_open(&m, RATE, CPK, NULL, 0));

	static int16_t flat[4000];
	static uint8_t out[4000];
	memset(flat, 0, sizeof flat);
	(void)tetra_fm_rx(&m, flat, (uint16_t)(sizeof flat / sizeof *flat), out);

	int16_t off = tetra_fm_off_hz(&m);
	CHECK(off > 2200 || off < -2200);
}

int main(void)
{
	test_tap_scale();
	test_dibit_quadrants();
	test_link();
	test_a_flat_tap_is_not_a_carrier();

	if (failures) {
		printf("tetraFmTest: %d failure(s)\n", failures);
		return 1;
	}
	printf("tetraFmTest: all checks passed\n");
	return 0;
}
