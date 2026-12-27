// SPDX-License-Identifier: GPL-3.0-or-later
// TETRA's channel coding for signaling (tetra_code.h). Clauses are EN 300 392-2's
#include <string.h>
#include "tetra_code.h"

uint32_t tetra_val(const uint8_t *p, unsigned pos, unsigned n)
{
	uint32_t v = 0;

	while (n--)
		v = (v << 1) | tetra_get(p, pos++);
	return v;
}

// 8.2.5.2
void tetra_scramble(uint8_t *out, unsigned n, uint32_t code)
{
	for (unsigned i = 0; i < n; i++) {
		// 1 + X + X^2 + X^4 + X^5 + X^7 + X^8 + X^10 + X^11 + X^12 + X^16 + X^22 + X^23 + X^26 + X^32
		unsigned b = tetra_pop32(code & 0xDB710641u) & 1u;

		code = (code >> 1) | ((uint32_t)b << 31);
		tetra_put(out, i, b);
	}
}

uint16_t tetra_acs(const uint16_t metric[16], uint16_t next[16], const uint8_t *cost, const uint8_t branch[8], unsigned all)
{
	unsigned sv = 0;

	for (unsigned s = 0; s < 8; s++) {	// two states lead to both s and s + 8
		unsigned b = branch[s], c = cost[b], d = cost[b ^ all], p = *metric++, q = *metric++;
		unsigned m0 = p + c, m1 = q + d;

		if (m1 < m0) {
			sv |= 1u << s;
			m0 = m1;
		}
		next[s] = (uint16_t)m0;
		m0 = p + d;
		m1 = q + c;
		if (m1 < m0) {
			sv |= 0x100u << s;
			m0 = m1;
		}
		next[s + 8u] = (uint16_t)m0;
	}
	return (uint16_t)sv;
}

// Deinterleaved (8.2.4, factor a), the rate 2/3 puncturing of the 16-state rate 1/4 mother code undone (8.2.3.1) and
// decoded in one pass: a bit unlike the code's costs one, and as much more as it is sure
bool tetra_decode(const uint8_t *coded, const uint8_t *sure, unsigned n, uint16_t surv[TETRA_CODE_SURV], uint8_t *out)
{
	// The two of the mother code's four bits that are sent, for the registers (u_k .. u_k-4, u_k on top) 0, 2 .. 14
	static const uint8_t branch[8] = { 0, 2, 2, 0, 1, 3, 3, 1 };
	uint16_t metric[2][16];
	unsigned a = n == 432 ? 103 : n == 216 ? 101 : 11, nbits = n * 2 / 3, at = 0, st = 0;
	uint16_t crc = 0xFFFF;

	for (unsigned k = 0; k < 16; k++)
		metric[0][k] = k ? 0x3FFF : 0;
	for (unsigned k = 0; k < nbits; k++) {
		// Of each pair of steps, the first sent two of its four bits and the second one
		uint8_t cost[4];		// by the code's two bits

		at += a;
		if (at >= n)
			at -= n;
		cost[0] = cost[2] = tetra_cost(coded, sure, at, 0);
		cost[1] = cost[3] = tetra_cost(coded, sure, at, 1);
		if (!(k & 1u)) {
			uint8_t c0, c1;

			at += a;
			if (at >= n)
				at -= n;
			c0 = tetra_cost(coded, sure, at, 0);
			c1 = tetra_cost(coded, sure, at, 1);
			cost[0] = (uint8_t)(cost[0] + c0);
			cost[1] = (uint8_t)(cost[1] + c0);
			cost[2] = (uint8_t)(cost[2] + c1);
			cost[3] = (uint8_t)(cost[3] + c1);
		}
		surv[k] = tetra_acs(metric[k & 1u], metric[~k & 1u], cost, branch, 3);
	}
	for (unsigned k = nbits; k-- > 0;) {	// the tail leaves the trellis in state 0
		tetra_put(out, k, st >> 3);
		st = ((st << 1) & 0xEu) | ((surv[k] >> st) & 1u);
	}
	for (unsigned i = 0; i < nbits - 4; i++) {
		crc ^= (uint16_t)(tetra_get(out, i) << 15);
		crc = (uint16_t)((crc & 0x8000u) ? (crc * 2u) ^ 0x1021u : crc * 2u);
	}
	return crc == 0x1D0F;
}

unsigned tetra_no_fill(const uint8_t *b, unsigned start, unsigned end, bool fill)
{
	if (!fill)
		return end;
	while (end > start && !tetra_get(b, end - 1))
		end--;
	return end > start ? end - 1 : start;
}
