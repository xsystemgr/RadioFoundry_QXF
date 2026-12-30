// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 C31AG
#include "tetra_iq.h"
#include "tetra_fm.h"
#include <string.h>

#define DECIDE		(-0xC000)	// the last sample taken for a symbol, from its middle, Q16 symbols
#define ABS_RMS		222u		// a pi/4-DQPSK branch's mean |sample| over its effective value, Q8
#define LEVEL_N		256u
#define TRY_SYMS	48u		// a guess is judged after these
#define SURE_SYMS	(TRY_SYMS + 96u)	// and a likely one again after these, on the ones since
#define SETTLE		10u		// and not by its first ones
#define SURE_ERR	90u		// Q12 of the signal's power: this guess is right. A wrong one stays over 100
#define LOCK_ERR	110u		// and the best of all of them is taken up to this one
#define LOST_ERR	130u		// noise and other signals settle at 120 to 260
#define CLIP_AT		31000		// a sample this far out is at the converter's end, near enough
#define LOST_SYMS	400u
#define SURE_SHIFT	11		// a cost's difference (2^16: the signal's power) to TETRA_SURE's scale
#define DEPTH		((int)TETRA_IQ_DEPTH)
#define WAKE		32u		// steps after a rest in which the phase, counted on blindly, is pulled in
#define STEER		(TETRA_IQ_KEEP - 1u)
#define INSTANTS	8u
#define TURNS		8u		// the phase, within the 90 degrees the symbols' grid leaves
#define OFFS		7u
#define OFF_STEP	150		// Hz

#define ALL(m)		(INSTANTS * TURNS * ((m)->known ? 1u : OFFS))
#define TAKE		0xFFFFu		// hyp: the best one again, to stay

static int32_t om_of_hz(int32_t hz) { return hz * (int32_t)(0x80000000u / (TETRA_FM_SYM_RATE / 2u)); }

// A quarter turn in 64 steps, sine, Q12
static const int16_t quarter[65] = {
	0, 101, 201, 301, 401, 501, 601, 700, 799, 897, 995, 1092, 1189,
	1285, 1380, 1474, 1567, 1660, 1751, 1842, 1931, 2019, 2106, 2191, 2276, 2359,
	2440, 2520, 2598, 2675, 2751, 2824, 2896, 2967, 3035, 3102, 3166, 3229, 3290,
	3349, 3406, 3461, 3513, 3564, 3612, 3659, 3703, 3745, 3784, 3822, 3857, 3889,
	3920, 3948, 3973, 3996, 4017, 4036, 4052, 4065, 4076, 4085, 4091, 4095, 4096,
};

// No symbol known yet
static void paths_start(tetra_iq_t *m)
{
	memset(m->cost, 0, sizeof m->cost);
	for (unsigned s = 0; s < TETRA_IQ_STATES; s++)
		m->path[0][s] = s;
	memset(m->merge, 0, sizeof m->merge);
	m->sure = m->low = m->best = 0;
	memset(m->ny, 0, sizeof m->ny);
	m->now = m->at = 0;
}

// The next guess: the instants first, then the phase, then the offset from the last known one outwards
static void try_start(tetra_iq_t *m)
{
	unsigned h = m->hyp, turn, o;
	int32_t hz;

	if (h == ALL(m)) {
		h = m->best_err < LOCK_ERR ? m->likely : 0;
		m->hyp = m->best_err < LOCK_ERR ? TAKE : 0;
		if (m->hyp == 0) {
			if (!m->known)
				m->off = 0;	// nor near it: another carrier's
			m->known = false;	// not there any more: every offset the next time
		}
		m->best_err = 0xFFFFu;
	}
	turn = (h / INSTANTS) % TURNS;
	o = h / (INSTANTS * TURNS);
	hz = (o & 1u) ? (int32_t)(o + 1u) / 2 * OFF_STEP : -(int32_t)(o / 2u) * OFF_STEP;
	m->t = DECIDE - 0x10000 + (int32_t)((h % INSTANTS) * (0x10000u / INSTANTS));
	m->th = turn * (0x40000000u / TURNS);
	m->om = om_of_hz(m->off_hz) + m->off + om_of_hz(hz);
	paths_start(m);
	m->rest = m->fresh = m->wake = 0;
	m->n = 0;
	m->err = 0;
}

bool tetra_iq_open(tetra_iq_t *m, uint32_t rate_hz, const hal_baseband_raw_t *raw)
{
	uint32_t e = 0, rms = 8;

	memset(m, 0, sizeof *m);
	if (raw == NULL || raw->pulse == NULL || rate_hz < TETRA_FM_SYM_RATE * 5u / 4u || rate_hz > TETRA_FM_SYM_RATE * 2u)
		return false;			// one or two samples a symbol
	m->off_hz = raw->off_hz;
	for (unsigned i = 0; i < 64u; i++) {
		int16_t c = quarter[64u - i], v = quarter[i];

		m->circle[i][0] = m->circle[i + 64u][1] = c;
		m->circle[i][1] = m->circle[i + 192u][0] = v;
		m->circle[i + 128u][0] = m->circle[i + 192u][1] = (int16_t)-c;
		m->circle[i + 64u][0] = m->circle[i + 128u][1] = (int16_t)-v;
	}
	memcpy(m->pulse, raw->pulse, sizeof m->pulse);
	m->step = (TETRA_FM_SYM_RATE << 16) / rate_hz;
	m->best_err = 0xFFFFu;
	// The level the pulse gives a branch: half its energy a symbol
	for (unsigned i = 0; i < HAL_RAW_PULSE_N; i++)
		e += (uint32_t)(raw->pulse[i][0] * raw->pulse[i][0] + raw->pulse[i][1] * raw->pulse[i][1]) >> 6;
	while (rms * rms < e)
		rms += 8u;
	m->want = (rms * ABS_RMS) >> 8;
	try_start(m);
	return true;
}

// One sample: what each symbol near it adds, turned by the carrier. The two oldest of the pulse's five are the same on
// every path by now, or nearly, and small: the best path's are taken off here
static void sample(tetra_iq_t *m, int32_t y)
{
	uint32_t ph = m->th + (uint32_t)((m->t >> 6) * (m->om >> 10)) + 0x00800000u;
	unsigned e = m->ny[m->at]++, k = ph >> 24, h = m->best >> 4;
	unsigned idx = (unsigned)(m->t + (int32_t)(HAL_RAW_PULSE_HALF << 16) + 0x10000 / (int)HAL_RAW_PULSE_PER / 2) >> 11;
	const int16_t *g = m->circle[(k + (m->odd ? 32u : 0u)) & 255u], *o = m->circle[(k + (m->odd ? 0u : 32u)) & 255u];
	const int16_t *p = m->pulse[idx];
	int32_t c = g[0], s = g[1], co = o[0], so = o[1], re, im, q;
	int16_t *t = &m->in[m->at][e].tap[0][0];

	m->in[m->at][e].idx = (uint16_t)idx;
	m->in[m->at][e].c = m->circle[k][0];
	m->in[m->at][e].s = m->circle[k][1];
	re = p[0];
	im = p[1];
	t[0] = (int16_t)((re * c - im * s) >> 12);
	t[1] = (int16_t)((re * s + im * c) >> 12);
	p += 2u * HAL_RAW_PULSE_PER;
	re = p[0];
	im = p[1];
	t[2] = (int16_t)((re * co - im * so) >> 12);
	t[3] = (int16_t)((re * so + im * co) >> 12);
	p += 2u * HAL_RAW_PULSE_PER;
	re = p[0];
	im = p[1];
	t[4] = (int16_t)((re * c - im * s) >> 12);
	t[5] = (int16_t)((re * s + im * c) >> 12);
	p += 2u * HAL_RAW_PULSE_PER;
	q = 0;
	for (unsigned j = 0; j < 2u; j++, h >>= 2, p += 2u * HAL_RAW_PULSE_PER) {
		int32_t a, b;

		if (p >= &m->pulse[HAL_RAW_PULSE_N - 1u][1])
			break;
		re = p[0];
		im = p[1];
		if (j == 0) {
			a = (re * co - im * so) >> 12;
			b = (re * so + im * co) >> 12;
		} else {
			a = (re * c - im * s) >> 12;
			b = (re * s + im * c) >> 12;
		}
		if (h & 1u) {			// a quarter on: the real part is minus the imaginary one
			int32_t w = a;

			a = -b;
			b = w;
		}
		if (h & 2u) {
			y += a;
			q -= b;
		} else {
			y -= a;
			q += b;
		}
	}
	m->in[m->at][e].y = y;
	m->in[m->at][e].q = q;
}

// The samples of one symbol are in: a step of the detector. m->best is the best path after it
static void decide(tetra_iq_t *m)
{
	const uint32_t *was = m->cost[m->now], *path = m->path[m->now];
	uint32_t *cost = m->cost[m->now ^ 1u], *npath = m->path[m->now ^ 1u];
	uint32_t *gap = m->merge[m->at].gap, *diff = m->merge[m->at].diff;
	uint32_t low = 0xFFFFFFFFu, base, aa, bb, v[TETRA_IQ_STATES];
	int32_t da[TETRA_IQ_STATES], db[TETRA_IQ_STATES];
	unsigned best = 0, ny = m->ny[m->at];
	static const int16_t none[6];		// a sample that isn't there adds nothing
	const int16_t *t0 = ny > 0 ? &m->in[m->at][0].tap[0][0] : none;
	const int16_t *t1 = ny > 1u ? &m->in[m->at][1].tap[0][0] : none;
	int32_t y0 = ny > 0 ? m->in[m->at][0].y : 0, y1 = ny > 1u ? m->in[m->at][1].y : 0;
	int32_t a0 = t0[0], b0 = t0[1], a1 = t1[0], b1 = t1[1];
	int32_t e0 = t0[4], f0 = t0[5], e1 = t1[4], f1 = t1[5];

	// (d - v)^2 for the four turns of the new symbol, v = a, -b, -a, b: d^2 + v^2 - 2dv, so two products of d serve all
	aa = (uint32_t)(a0 * a0 + a1 * a1) >> 8;
	bb = (uint32_t)(b0 * b0 + b1 * b1) >> 8;
	base = 8u - m->low;			// 8: the rounding never takes a cost below 0
	for (unsigned i = 0; i < 4; i++) {	// the last symbol's phase
		int32_t d0 = y0, d1 = y1;

		d0 += i == 0 ? -t0[2] : i == 1 ? t0[3] : i == 2 ? t0[2] : -t0[3];
		d1 += i == 0 ? -t1[2] : i == 1 ? t1[3] : i == 2 ? t1[2] : -t1[3];
		for (unsigned s = i; s < TETRA_IQ_STATES; s += 4u) {
			unsigned j = (path[s] >> 2) & 3u;
			int32_t x = d0, z = d1;

			if (j == 0) {
				x -= e0;
				z -= e1;
			} else if (j == 1u) {
				x += f0;
				z += f1;
			} else if (j == 2u) {
				x += e0;
				z += e1;
			} else {
				x -= f0;
				z -= f1;
			}
			v[s] = was[s] + base + ((uint32_t)(x * x) >> 8) + ((uint32_t)(z * z) >> 8);
			da[s] = (x * a0 + z * a1) >> 7;
			db[s] = (x * b0 + z * b1) >> 7;
		}
	}
	for (unsigned n = 0; n < TETRA_IQ_STATES; n++) {	// n: this symbol, and the last one's pair
		unsigned p = n & 3u, b = n >> 2, i, k, l, o;
		const int32_t *d = (p & 1u) ? db : da;
		uint32_t add = (p & 1u) ? bb : aa, was_path;
		int32_t w, u, x, y, one, two;	// less v^2 yet, so they can be below 0

		if (p == 0 || p == 3u) {
			w = (int32_t)v[b] - d[b];
			u = (int32_t)v[b + 2u] - d[b + 2u];
			x = (int32_t)v[b + 4u] - d[b + 4u];
			y = (int32_t)v[b + 6u] - d[b + 6u];
		} else {
			w = (int32_t)v[b] + d[b];
			u = (int32_t)v[b + 2u] + d[b + 2u];
			x = (int32_t)v[b + 4u] + d[b + 4u];
			y = (int32_t)v[b + 6u] + d[b + 6u];
		}
		i = b;
		k = b + 4u;
		l = b + 2u;
		o = b + 6u;
		if (u < w) {
			int32_t z = w;

			w = u;
			u = z;
			i = b + 2u;
			l = b;
		}
		if (y < x) {
			int32_t z = x;

			x = y;
			y = z;
			k = b + 6u;
			o = b + 4u;
		}
		if (x < w) {			// the second best: the final's loser, or the winner's first one
			one = x;
			two = w;
			l = i;
			i = k;
			if (y < two) {
				two = y;
				l = o;
			}
		} else {
			one = w;
			two = x;
			if (u < two)
				two = u;
			else
				l = k;
		}
		was_path = path[i];
		gap[n] = (uint32_t)(two - one);
		diff[n] = was_path ^ path[l];
		add += (uint32_t)one;
		cost[n] = add;
		npath[n] = was_path << 2 | p;
		if (add < low) {
			low = add;
			best = n;
		}
	}
	m->low = low;
	m->best = npath[best];
	m->now ^= 1u;
	if (m->fresh) {
		m->fresh--;
	} else if (m->n >= SETTLE && ny) {
		int32_t e = (int32_t)(ny == 1u ? low : low >> 1) >> 4;	// Q12
		unsigned k = m->n >= TRY_SYMS ? m->n - TRY_SYMS : m->n - SETTLE;

		if (!m->locked && k < 64u)
			m->err += ((e << 8) - (int32_t)m->err) / (int32_t)(k + 1u);
		else
			m->err += ((e << 8) - (int32_t)m->err) / 64;
	}
}

// How sure the best path's steps are: where the path it won over at the merge of STEER symbols ago had another step, no
// more than the two were apart. By now the best path is likely to stay so
static void doubt(tetra_iq_t *m)
{
	unsigned at = m->at == STEER ? 0u : m->at + 1u;
	uint32_t h = m->best >> (2u * STEER);
	unsigned s = (h & 3u) | ((h >> 2) & 1u) << 2;
	uint32_t gap = m->merge[at].gap[s] >> SURE_SHIFT, r = m->sure << 3 | 7u, x;

	if (gap < 7u) {
		x = m->merge[at].diff[s];
		x = (x | x >> 1) & 0x55555555u;
		x = (x | x >> 2) & 0x5555u;	// a step is between two symbols; the last 8
		for (unsigned i = 3; x != 0; i += 3u, x >>= 2)
			if ((x & 1u) && ((r >> i) & 7u) > gap)
				r = (r & ~(7u << i)) | gap << i;
	}
	m->sure = r;
}

// The best path's own samples against the ones that came: the carrier's phase and offset, and the instant. On the samples
// of STEER symbols ago: the newest symbols are not settled yet, and steering by them is noise
static void steer(tetra_iq_t *m)
{
	uint32_t h = m->best >> (2u * STEER);
	unsigned at = m->at == STEER ? 0u : m->at + 1u, odd = (m->odd ^ STEER) & 1u;
	int32_t turn = 0, late = 0;
	bool instant = !m->locked || (m->n & 3u) == 0;

	for (unsigned e = 0; e < m->ny[at]; e++) {
		const int16_t *t = &m->in[at][e].tap[0][0];
		int32_t d = m->in[at][e].y, q = m->in[at][e].q;
		uint32_t w = h;

		for (unsigned j = 0; j < 3; j++, w >>= 2, t += 2) {
			int32_t a = t[0], b = t[1];

			if (w & 1u) {
				int32_t x = a;

				a = -b;
				b = x;
			}
			if (w & 2u) {
				d += a;
				q -= b;
			} else {
				d -= a;
				q += b;
			}
		}
		turn -= (d * q) >> 12;
		if (instant) {
			// The slope of the same sum: each symbol's from the points around it, the two grids apart
			const int16_t *p = m->pulse[m->in[at][e].idx];
			int32_t v[2][2] = { { 0 } }, re, im;

			w = h;
			for (unsigned j = 0; j < 3; j++, w >>= 2, p += 2u * HAL_RAW_PULSE_PER) {
				int32_t *g = v[(odd ^ j) & 1u], a = p[2] - p[-2], b = p[3] - p[-1];

				if (w & 1u) {
					int32_t x = a;

					a = -b;
					b = x;
				}
				if (w & 2u) {
					a = -a;
					b = -b;
				}
				g[0] += a;
				g[1] += b;
			}
			re = v[0][0] + (((v[1][0] - v[1][1]) * 2896) >> 12);
			im = v[0][1] + (((v[1][0] + v[1][1]) * 2896) >> 12);
			// The slopes are a 16th of a symbol's
			late += (d * ((re * m->in[at][e].c - im * m->in[at][e].s) >> 10)) >> 10;
		}
	}
	turn = turn > 4096 ? 4096 : turn < -4096 ? -4096 : turn;
	late = late > 8192 ? 8192 : late < -8192 ? -8192 : late;
	// 42 ms without looking: a carrier 6 Hz from where it was is a quarter turn away, half way to the next grid
	m->th += (uint32_t)(turn * (m->wake ? 60000 : 16700));
	m->om += turn * (m->locked && !m->wake ? 300 : 670);
	if (m->wake)
		m->wake--;
	m->t += late / (m->locked ? 32 : 16);
}

static void judge(tetra_iq_t *m)
{
	uint32_t e = m->err >> 8;

	// Round and round at the top: steer() moves the instant when it is a multiple of 4. Held at 0xFFFF it was never one
	// again after 3.6 s, and the instant slid with the two clocks' difference until the signal was lost
	m->n = m->n == 0xFFFFu ? 0xFFFCu : m->n + 1u;
	if (!m->locked) {
		if (m->n == SETTLE + 14u ? e < LOCK_ERR * 2u : m->n < TRY_SYMS)
			return;
		if (m->n == TRY_SYMS && e < LOCK_ERR) {
			m->err = 0;		// averaged anew, the loops have settled
			return;
		}
		if (m->n > TRY_SYMS) {
			if (m->n < SURE_SYMS)
				return;
			if (e < SURE_ERR || (m->hyp == TAKE && e < LOCK_ERR)) {
				m->best_err = 0xFFFFu;
				m->locked = true;
				return;
			}
			if (e < m->best_err) {
				m->best_err = (uint16_t)e;
				m->likely = m->hyp;
			}
		}
		m->hyp = m->hyp == TAKE ? 0u : m->hyp + 1u;
		try_start(m);
	} else {
		if (m->n == LOST_SYMS) {
			m->off = m->om - om_of_hz(m->off_hz);
			m->known = true;
		}
		if (e > LOST_ERR) {
			if (m->n < LOST_SYMS)
				m->known = false;	// a wrong guess, taken as the best near the last offset
			m->locked = false;
			m->best_err = 0xFFFFu;
			m->hyp = 0;
			try_start(m);
		}
	}
}

void tetra_iq_ring(tetra_iq_t *m, const int16_t *ring, uint32_t mask)
{
	m->ring = ring;
	m->mask = mask;
	for (unsigned i = 0; i < TETRA_IQ_MARKS; i++)
		m->mark[i].used = false;
}

// x: the first sample of the symbol about to be decided
static void mark(tetra_iq_t *m, const int16_t *x)
{
	tetra_iq_mark_t *k = &m->mark[m->mark_at];

	if (m->ring == NULL || !m->locked || m->fresh || m->wake ||
	    (k->used && m->outs + DEPTH - k->sym < TETRA_IQ_MARK_EVERY))
		return;
	m->mark_at = (uint8_t)((m->mark_at + 1u) % TETRA_IQ_MARKS);
	m->mark[m->mark_at] = (tetra_iq_mark_t){ .sym = m->outs + DEPTH, .at = (uint32_t)(x - m->ring), .t = m->t, .om = m->om,
						 .th = m->th, .path = m->best, .odd = m->odd, .used = true };
}

void tetra_iq_rest(tetra_iq_t *m, uint16_t n)
{
	if (m->locked)
		m->rest = n;
}

uint16_t tetra_iq_rx(tetra_iq_t *m, const int16_t *x, uint16_t n, uint8_t *out)
{
	// A step of one, two, three quarters less the grid's eighth: 45, 135, -135, -45 degrees
	static const uint8_t bits[4] = { 0, 1, 3, 2 };
	uint16_t no = 0;

	for (uint16_t i = 0; i < n; i++) {
		int32_t v;

		if (m->rest) {
			m->t += (int32_t)m->step;
			if (m->t >= DECIDE) {
				m->t -= 0x10000;
				m->th += (uint32_t)m->om;
				m->odd ^= 1u;
				out[no++] = 0;
				m->outs++;
				if (--m->rest == 0) {
					paths_start(m);
					m->fresh = SETTLE;
					m->wake = WAKE;
				}
			}
			continue;
		}
		v = x[i] - (m->dc >> 8);
		m->dc += v / 4;
		m->level += (uint32_t)(v < 0 ? -v : v);
		// A branch the chip drives too hard arrives flattened, and no gain below puts back what the sample
		// never held: these are counted so a radio being brought up can be told that from a weak signal
		if (x[i] >= CLIP_AT || x[i] <= -CLIP_AT)
			m->clip++;
		m->seen++;
		if (++m->level_n >= (m->gain ? LEVEL_N : LEVEL_N / 4u)) {
			uint32_t g = m->level / m->level_n;

			g = g < 8u ? 0u : (m->want << 16) / g;
			m->gain = m->gain == 0 || g == 0 || g > m->gain * 2u || g < m->gain / 2u ? g : m->gain - m->gain / 4u + g / 4u;
			m->level = 0;
			m->level_n = 0;
			// 15 bits of it: a sample's product fits 32, as some of these CPUs have no 64-bit one
			for (g = m->gain, m->shift = 16; g > 0x7FFFu; g >>= 1)
				m->shift--;
			m->mul = (uint16_t)g;
		}
		if (m->gain == 0)
			continue;
		m->t += (int32_t)m->step;
		if (m->t >= DECIDE) {			// the first sample of the next symbol: decide this one
			decide(m);
			doubt(m);
			steer(m);
			if (m->locked) {
				uint32_t h = m->best;
				unsigned now = (h >> (2 * DEPTH)) & 3u, was = (h >> (2 * DEPTH + 2)) & 3u;
				// on the grids: an odd symbol is 45 degrees on, so from odd to even a quarter less
				unsigned q = (now - was - (((m->odd ^ DEPTH) & 1u) ? 0u : 1u)) & 3u;
				unsigned r = (m->sure >> (3u * (DEPTH - STEER))) & 7u;

				out[no++] = (uint8_t)(bits[q] | r << 2 | r << 5);
				m->outs++;
			}
			judge(m);
			if (m->n != 0) {		// not a new guess
				m->t -= 0x10000;
				m->th += (uint32_t)m->om;
				m->odd ^= 1u;
				m->at = (uint8_t)(m->at == STEER ? 0u : m->at + 1u);
				m->ny[m->at] = 0;
				mark(m, &x[i]);
			}
		}
		if (m->ny[m->at] < 2u) {
			v = (v * (int32_t)m->mul) >> m->shift;
			sample(m, v > 20000 ? 20000 : v < -20000 ? -20000 : v);
		}
	}
	return no;
}

// What the branch arrives at: the mean of |sample| over the last window, and how many samples of all that have come
// sat at the converter's end. A board driven too hard shows the second climbing, and no gain can undo it
uint32_t tetra_iq_level(const tetra_iq_t *m, uint32_t *clip, uint32_t *seen, uint32_t *want)
{
	*clip = m->clip;
	*seen = m->seen;
	*want = m->want;
	return m->level_n ? m->level / m->level_n : 0u;
}

uint8_t tetra_iq_err_deg(const tetra_iq_t *m)
{
	uint32_t e = m->err >> 8;		// a clean signal's is 10

	return (uint8_t)(!m->locked || e >= LOST_ERR ? 22u : e * 22u / LOST_ERR);
}

int16_t tetra_iq_off_hz(const tetra_iq_t *m)
{
	return (int16_t)((m->om - om_of_hz(m->off_hz)) / (int32_t)(0x80000000u / (TETRA_FM_SYM_RATE / 2u)));
}

bool tetra_iq_gain(const tetra_iq_t *m, uint32_t level, int32_t *mul, unsigned *shift)
{
	uint32_t g;

	if (level < 8u)
		return false;
	g = (m->want << 16) / level;
	for (*shift = 16; g > 0x7FFFu; g >>= 1)
		--*shift;
	*mul = (int32_t)g;
	return true;
}

// The pulse read the other way: conjugate, last point first
static void flip(tetra_iq_t *m)
{
	for (unsigned i = 0; i <= HAL_RAW_PULSE_N / 2u; i++) {
		int16_t *a = m->pulse[i], *b = m->pulse[HAL_RAW_PULSE_N - 1u - i], re = a[0], im = a[1];

		a[0] = b[0];
		a[1] = (int16_t)-b[1];
		b[0] = re;
		b[1] = (int16_t)-im;
	}
}

uint32_t tetra_iq_run(tetra_iq_t *m, tetra_iq_run_t *r, unsigned n, uint8_t *out)
{
	static const uint8_t bits[4] = { 0, 1, 3, 2 };
	int32_t sps = (int32_t)(0xFFFFFFFFu / m->step);		// samples a symbol, Q16
	int32_t first = -(int32_t)(((int64_t)(0x10000 - DECIDE) * sps) >> 16) - r->t, k = (first + 0xFFFF) >> 16;
	unsigned known = (r->path & 3u) | ((r->path >> 2) & 1u) << 2, done = 0;
	uint32_t at = r->back ? r->at - (uint32_t)k : r->at + (uint32_t)k, err = 0, samples = 0;

	if (r->back)
		flip(m);
	paths_start(m);
	for (unsigned s = 0; s < TETRA_IQ_STATES; s++) {
		m->path[0][s] = (r->path & ~7u) | s;
		m->cost[0][s] = s == known ? 0u : 1u << 22;
	}
	m->best = r->path;
	m->sure = 0x3FFFFFFFu;
	m->locked = true;		// the loops at their steady pace
	m->wake = 0;
	m->n = 0;
	m->odd = r->odd;
	m->th = r->th;
	m->om = r->om;
	m->t = (int32_t)(((int64_t)(k * 65536 + r->t) * (int32_t)m->step) >> 16);
	while (done < n + STEER) {
		int32_t v = ((r->x[at & r->mask] - r->dc) * r->mul) >> r->shift;

		at += r->back ? 0xFFFFFFFFu : 1u;
		sample(m, v > 20000 ? 20000 : v < -20000 ? -20000 : v);
		m->t += (int32_t)m->step;
		if (m->t < DECIDE)
			continue;
		if (done < n)
			samples += m->ny[m->at];
		m->fresh = 1;			// its own average isn't wanted
		decide(m);
		doubt(m);
		steer(m);
		if (done < n)
			err += m->low >> 4;
		done++;
		m->t -= 0x10000;
		m->th += (uint32_t)m->om;
		m->odd ^= 1u;
		m->at = (uint8_t)(m->at == STEER ? 0u : m->at + 1u);
		m->ny[m->at] = 0;
		// The symbol DEPTH ago; at the end all that are left, by the best path
		for (unsigned d = done == n + STEER ? STEER : DEPTH;; d++) {
			unsigned now, was, q, sure;

			if (done > d && done - 1u - d < n) {
				now = (m->best >> (2u * d)) & 3u;
				was = (m->best >> (2u * d + 2u)) & 3u;
				q = (now - was - (((m->odd ^ d) & 1u) ? 1u : 0u)) & 3u;	// odd is the next symbol's by now
				sure = (m->sure >> (3u * (d - STEER))) & 7u;
				*(r->back ? out - (done - 1u - d) : out + (done - 1u - d)) = (uint8_t)(bits[q] | sure << 2 | sure << 5);
			}
			if (d == DEPTH)
				break;
		}
	}
	if (r->back)
		flip(m);		// as the next one to read it expects it
	r->at = at;
	return samples ? err / samples : 0xFFFFu;
}

void tetra_iq_turn(const tetra_iq_t *m, tetra_iq_run_t *r)
{
	// The next symbol would be STEER + 1 after the last one read, and that is TETRA_IQ_TURN before the first one now
	const unsigned d = STEER + 1u + TETRA_IQ_TURN;
	int32_t sps = (int32_t)(0xFFFFFFFFu / m->step);

	r->t = -(int32_t)(((int64_t)m->t * sps) >> 16) - (int32_t)d * sps;
	r->th = 0u - (m->th - d * (uint32_t)m->om);
	r->om = m->om;
	r->odd = m->odd ^ (d & 1u);
	r->path = 0;
	for (unsigned i = STEER; i < STEER + TETRA_IQ_TURN; i++) {
		unsigned ph = ((m->best >> (2u * i)) & 3u) * 2u + ((m->odd ^ i ^ 1u) & 1u);

		r->path = r->path << 2 | (((8u - ph) & 7u) >> 1);
	}
	r->back = !r->back;
}
