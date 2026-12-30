// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 C31AG
// Symbols of tetra_iq.c read again with four times the states (tetra_iq.h). At 18 to 20 dB its 8 states get one symbol in 80
// wrong and these 32 one in 1000, nearly as few as 256 do; the time that takes is there for a burst that failed, not for
// all of them
#include <stddef.h>
#include "tetra_iq.h"

#define STATES		32u			// the phases of the last two symbols, and which pair the one before had
#define TAPS		5u			// symbols a sample hears
#define DECIDE		(-0xE000)		// the last sample taken for a symbol, from its middle, Q16 symbols
#define DEPTH		TETRA_IQ_DEPTH
#define STEER		2u			// as tetra_iq.c: the loops, and how sure the symbols are, lag the newest by it
#define SURE_SHIFT	11
#define TURN_GAIN	16700		// steer()'s, locked
#define OFFSET_GAIN	300
#define LEAD		12u			// symbols read before the first one wanted

typedef struct {
	uint32_t cost[2][STATES], path[2][STATES];
	uint32_t gap[STEER + 1u][STATES], diff[STEER + 1u][STATES];
	struct {
		int32_t y;
		int16_t v[TAPS][4];		// what a symbol j back adds with each phase of its grid
	} in[STEER + 1u][2];
	uint8_t ny[STEER + 1u];
} wide_t;

static int32_t left(const wide_t *w, unsigned at, unsigned e, uint32_t path, unsigned quarter)
{
	int32_t s = 0;

	for (unsigned j = 0; j < TAPS; j++, path >>= 2)
		s += w->in[at][e].v[j][(path + quarter) & 3u];
	return s;
}

bool tetra_iq_wide(const tetra_iq_t *m, uint32_t from, unsigned n, uint8_t *out)
{
	static const uint8_t bits[4] = { 0, 1, 3, 2 };
	const tetra_iq_mark_t *k = NULL;
	wide_t w;
	uint32_t sure = 0x3FFFFFFFu, best, low = 0, th, sym, i, now = 0;
	int32_t t, om;
	unsigned at = 0;
	bool odd;

	for (unsigned j = 0; j < TETRA_IQ_MARKS; j++) {
		const tetra_iq_mark_t *c = &m->mark[j];

		if (c->used && (int32_t)(from - c->sym) >= (int32_t)LEAD && (k == NULL || (int32_t)(c->sym - k->sym) > 0))
			k = c;
	}
	if (k == NULL || from - k->sym > 2u * TETRA_IQ_MARK_EVERY + LEAD || (int32_t)(m->outs - from - n) < 0)
		return false;
	for (unsigned s = 0; s < STATES; s++) {
		w.cost[0][s] = 0;
		w.path[0][s] = (k->path & ~31u) | s;
	}
	for (unsigned j = 0; j <= STEER; j++) {
		w.ny[j] = 0;
		for (unsigned s = 0; s < STATES; s++)
			w.gap[j][s] = w.diff[j][s] = 0;
	}
	t = k->t;
	th = k->th;
	om = k->om;
	odd = k->odd;
	i = k->at;
	for (sym = k->sym; sym != from + n + DEPTH; sym++) {
		const uint32_t *was = w.cost[now], *path = w.path[now];
		uint32_t *cost = w.cost[now ^ 1u], *npath = w.path[now ^ 1u], least = 0xFFFFFFFFu;
		int32_t d[2][STATES];
		unsigned ny = 0, b = 0, back;

		for (; t < DECIDE; t += (int32_t)m->step, i++) {
			uint32_t ph = th + (uint32_t)((t >> 6) * (om >> 10)) + 0x00800000u;
			unsigned idx = (unsigned)(t + (int32_t)(HAL_RAW_PULSE_HALF << 16) + 0x10000 / (int)HAL_RAW_PULSE_PER / 2) >> 11;
			int32_t y = ((m->ring[i & m->mask] - (m->dc >> 8)) * (int32_t)m->mul) >> m->shift;

			if (ny == 2u)
				continue;
			w.in[at][ny].y = y > 20000 ? 20000 : y < -20000 ? -20000 : y;
			for (unsigned j = 0; j < TAPS; j++, idx += HAL_RAW_PULSE_PER) {
				int16_t *v = w.in[at][ny].v[j];

				if (idx >= HAL_RAW_PULSE_N) {
					v[0] = v[1] = v[2] = v[3] = 0;
					continue;
				}
				const int16_t *g = m->circle[((ph >> 24) + (odd ^ (j & 1u) ? 32u : 0u)) & 255u], *p = m->pulse[idx];
				v[0] = (int16_t)((p[0] * g[0] - p[1] * g[1]) >> 12);
				v[3] = (int16_t)((p[0] * g[1] + p[1] * g[0]) >> 12);
				v[1] = (int16_t)-v[3];
				v[2] = (int16_t)-v[0];
			}
			ny++;
		}
		w.ny[at] = (uint8_t)ny;
		for (unsigned e = 0; e < ny; e++) {
			const int16_t (*v)[4] = (const int16_t (*)[4])w.in[at][e].v;

			for (unsigned s = 0; s < STATES; s++) {
				uint32_t h = path[s];

				d[e][s] = w.in[at][e].y - v[1][h & 3u] - v[2][h >> 2 & 3u] - v[3][h >> 4 & 3u] - v[4][h >> 6 & 3u];
			}
		}
		for (unsigned s = 0; s < STATES; s++) {		// s: this symbol, the last one, the pair of the one before it
			unsigned p = s & 3u, f = s >> 2, first = 0, second = 0;
			uint32_t one = 0xFFFFFFFFu, two = 0xFFFFFFFFu;

			for (unsigned j = 0; j < 4u; j++) {	// from: the last one, the one before it, a pair
				unsigned q = f + 8u * j;
				uint32_t c = was[q] - low;

				for (unsigned e = 0; e < ny; e++) {
					int32_t x = d[e][q] - w.in[at][e].v[0][p];

					c += (uint32_t)(x * x) >> 8;
				}
				if (c < one) {
					two = one;
					second = first;
					one = c;
					first = q;
				} else if (c < two) {
					two = c;
					second = q;
				}
			}
			cost[s] = one;
			npath[s] = path[first] << 2 | p;
			w.gap[at][s] = two - one;
			w.diff[at][s] = path[first] ^ path[second];
			if (one < least) {
				least = one;
				b = s;
			}
		}
		low = least;
		now ^= 1u;
		best = npath[b];

		// How sure the best path's steps are, and the carrier (doubt() and steer() in tetra_iq.c)
		uint32_t h = best >> (2u * STEER);
		back = at == STEER ? 0u : at + 1u;
		sure = sure << 3 | 7u;
		if (sym - k->sym >= STEER) {
			uint32_t gap = w.gap[back][h & 31u] >> SURE_SHIFT, x = w.diff[back][h & 31u];
			int32_t turn = 0;

			if (gap < 7u) {
				x = (x | x >> 1) & 0x55555555u;
				x = (x | x >> 2) & 0x5555u;
				for (unsigned j = 3; x != 0; j += 3u, x >>= 2)
					if ((x & 1u) && ((sure >> j) & 7u) > gap)
						sure = (sure & ~(7u << j)) | gap << j;
			}
			for (unsigned e = 0; e < w.ny[back]; e++)	// v[p + 3]: the imaginary part
				turn += ((w.in[back][e].y - left(&w, back, e, h, 0)) * left(&w, back, e, h, 3u)) >> 12;
			turn = turn > 4096 ? 4096 : turn < -4096 ? -4096 : turn;
			th -= (uint32_t)(turn * TURN_GAIN);
			om -= turn * OFFSET_GAIN;
		}
		if ((int32_t)(sym - DEPTH - from) >= 0) {
			unsigned a = (best >> (2u * DEPTH)) & 3u, c = (best >> (2u * DEPTH + 2u)) & 3u;
			unsigned q = (a - c - (((odd ^ DEPTH) & 1u) ? 0u : 1u)) & 3u, r = (sure >> (3u * (DEPTH - STEER))) & 7u;

			out[sym - DEPTH - from] = (uint8_t)(bits[q] | r << 2 | r << 5);
		}
		t -= 0x10000;
		th += (uint32_t)om;
		odd = !odd;
		at = back;
	}
	return true;
}
