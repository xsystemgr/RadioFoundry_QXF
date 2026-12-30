// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 WaveX (github.com/uv32-wavex/wavex-dm32, src/rds.c)
// Copyright (C) 2026 Manuel - EA7JRS (github.com/EA7JRS/wavexplus)
// Copyright (c) 2026 M17Forge contributors
// RDS groups to a station's name, text and programme type (rds.h)
#include "config.h"
#if CONFIG_FM_RADIO
#include <string.h>
#include "rds.h"

#define WINDOW		228u	// groups, about 20 s (11.4 a second): the name's changes are counted over it
#define NAME_SCROLLS	3u	// changes of the steady name in a window: the station scrolls text through it
#define FAST_SCROLLS	6u
#define PI_FIRST	3u	// alike to learn a PI code
#define PI_OTHER	12u	// alike to believe another one: a bad block isn't another station

static struct {
	uint16_t last[3];		// the group read last (B, C, D)
	bool have;
	uint8_t groups;			// in this window
	// The name, whole: the same 8 letters in two passes running
	char ps[8], ps_buf[8], ps_last[8];
	bool ps_ok, scrolls;
	uint8_t pass, changes;
	// ... and piece by piece, each once it came twice alike: a weak station hardly ever has a whole pass
	char fast[8], cand[4][2];
	uint8_t seen, fast_ok, fast_changes;
	char rt[64];			// 0: the end, or not here yet
	uint32_t rt_cand[16];
	bool rt_ab, rt_b;
	uint16_t pi, pi_cand;
	uint8_t pi_n;
	uint8_t pty, pty_cand;		// + 1, 0 not known
	uint32_t clock;
	uint16_t pi_now;
	uint8_t af[RDS_AF_MAX], n_af;	// codes: 87.5 MHz + 100 kHz each
	uint16_t af_cand[8];		// the last pairs seen: a station sends its list in turn, a pair a group
	uint8_t af_at;
} s;

void rds_reset(void) { memset(&s, 0, sizeof s); }

void rds_retuned(void)
{
	s.have = false;
	s.pi_now = 0;
	s.pass = 0;
}

// 0A's two codes (EA7JRS): 1-204 a frequency, 224-249 the list's length, 250 an LF / MF frequency follows
static void af_add(uint8_t c)
{
	if (c < 1 || c > 204 || s.n_af >= RDS_AF_MAX || memchr(s.af, c, s.n_af) != NULL)
		return;
	s.af[s.n_af++] = c;
}

static void af_take(uint16_t c)
{
	for (unsigned i = 0; i < 8; i++)
		if (s.af_cand[i] == c) {	// came twice
			af_add((uint8_t)(c >> 8));
			if (c >> 8 != 250)
				af_add((uint8_t)c);
			return;
		}
	s.af_cand[s.af_at] = c;
	s.af_at = (uint8_t)((s.af_at + 1u) & 7u);
}

uint32_t rds_af(uint8_t i) { return i < s.n_af ? 87500u + s.af[i] * 100u : 0; }
uint16_t rds_pi_now(void) { return s.pi_now; }

// The RDS character set from 0x80 (EN 50067 annex E, figure E.1; EA7JRS): Latin-1, or the nearest plain letter
static const uint8_t ebu[128] = {
	0xE1, 0xE0, 0xE9, 0xE8, 0xED, 0xEC, 0xF3, 0xF2, 0xFA, 0xF9, 0xD1, 0xC7, 'S', 0xDF, 0xA1, 'J',
	0xE2, 0xE4, 0xEA, 0xEB, 0xEE, 0xEF, 0xF4, 0xF6, 0xFB, 0xFC, 0xF1, 0xE7, 's', 'g', 'i', 'j',
	'a', 'a', 'c', '%', 'G', 'e', 'n', 'o', 'p', 'E', 'L', '$', '<', '^', '>', 'v',
	'o', '1', '2', '3', '+', 'I', 'n', 'u', 'u', 0xBF, '/', 0xB0, ' ', ' ', ' ', 'S',
	0xC1, 0xC0, 0xC9, 0xC8, 0xCD, 0xCC, 0xD3, 0xD2, 0xDA, 0xD9, 'R', 'C', 'S', 'Z', 'D', 'L',
	0xC2, 0xC4, 0xCA, 0xCB, 0xCE, 0xCF, 0xD4, 0xD6, 0xDB, 0xDC, 'r', 'c', 's', 'z', 'd', 'l',
	0xC3, 'A', 'A', 'O', 'y', 'Y', 0xD5, 'O', 'T', 'N', 'R', 'C', 'S', 'Z', 'T', 'd',
	0xE3, 'a', 'a', 'o', 'w', 'y', 0xF5, 'o', 't', 'n', 'r', 'c', 's', 'z', 't', ' ',
};

static char printable(uint8_t c) { return (c >= 32 && c <= 126) || (c >= 0x80 && c < 0xFF) ? (char)c : ' '; }

static void latin1(const char *raw, unsigned n, char *out)
{
	for (unsigned i = 0; i < n && raw[i]; i++) {
		uint8_t c = (uint8_t)raw[i];

		*out++ = (char)(c >= 0x80 ? ebu[c - 0x80] : c);
	}
	*out = 0;
}

static bool pi_take(uint16_t a)
{
	uint8_t need = s.pi ? PI_OTHER : PI_FIRST;

	if (a == s.pi) {
		s.pi_n = 0;
	} else if (a != s.pi_cand) {
		s.pi_cand = a;
		s.pi_n = 1;
	} else if (s.pi_n < need && ++s.pi_n == need) {
		s.pi = a;
		return true;
	}
	return false;
}

static bool name_piece(uint8_t seg, char c1, char c2)
{
	uint8_t bit = (uint8_t)(1u << seg);
	unsigned at = seg * 2u;
	bool news = false;

	if (seg == 0 || s.pass == bit - 1u) {
		s.pass = seg == 0 ? 1u : (uint8_t)(s.pass | bit);
		s.ps_buf[at] = c1;
		s.ps_buf[at + 1] = c2;
	} else {
		s.pass = 0;			// a piece missed: this pass doesn't count
	}
	if (s.pass == 15) {
		s.pass = 0;
		if (!memcmp(s.ps_last, s.ps_buf, 8) && (!s.ps_ok || memcmp(s.ps, s.ps_buf, 8))) {
			if (s.ps_ok && ++s.changes >= NAME_SCROLLS)
				s.scrolls = true;
			memcpy(s.ps, s.ps_buf, 8);
			s.ps_ok = news = true;
		}
		memcpy(s.ps_last, s.ps_buf, 8);
	}
	if (!(s.seen & bit) || s.cand[seg][0] != c1 || s.cand[seg][1] != c2) {
		s.cand[seg][0] = c1;
		s.cand[seg][1] = c2;
		s.seen |= bit;
	} else if (!(s.fast_ok & bit) || s.fast[at] != c1 || s.fast[at + 1] != c2) {
		if (s.fast_ok == 15 && ++s.fast_changes >= FAST_SCROLLS)
			s.scrolls = true;
		s.fast[at] = c1;
		s.fast[at + 1] = c2;
		s.fast_ok |= bit;
		news = news || s.fast_ok == 15;
	}
	return news;
}

// 2A: four characters a piece (C and D), 2B: two (D). The A/B flag flips for a new text
static bool text_piece(uint16_t b, uint16_t c, uint16_t d)
{
	bool ver_b = b >> 11 & 1, ab = b >> 4 & 1, news = false;
	unsigned seg = b & 15u, w = ver_b ? 2 : 4, at = seg * w;
	uint32_t v = ver_b ? d : (uint32_t)c << 16 | d;

	if (ab != s.rt_ab || ver_b != s.rt_b) {
		s.rt_ab = ab;
		s.rt_b = ver_b;
		news = s.rt[0] != 0;
		memset(s.rt, 0, sizeof s.rt);
		memset(s.rt_cand, 0, sizeof s.rt_cand);
	}
	if (s.rt_cand[seg] != v) {
		s.rt_cand[seg] = v;
		return news;
	}
	s.rt_cand[seg] = 0;
	for (unsigned i = 0; i < w; i++) {
		uint8_t x = (uint8_t)(v >> 8u * (w - 1u - i));

		if (x == '\r') {
			news = news || s.rt[at + i] != 0;
			memset(s.rt + at + i, 0, sizeof s.rt - at - i);
			break;
		}
		if (s.rt[at + i] != printable(x)) {
			s.rt[at + i] = printable(x);
			news = true;
		}
	}
	for (unsigned i = 0; i < at; i++)	// pieces not here yet: spaces, not the end
		if (!s.rt[i])
			s.rt[i] = ' ';
	return news;
}

// 4A: the minute that begins now in UTC, as a modified Julian day, the hour and the minute, and the local offset in half
// hours. Nothing says whether C and D came right: the caller asks for a second one that agrees
static void clock_take(uint16_t b, uint16_t c, uint16_t d)
{
	uint32_t mjd = (uint32_t)(b & 3u) << 15 | c >> 1, h = (c & 1u) << 4 | d >> 12, m = d >> 6 & 63u;
	int32_t half = d & 0x1F;

	if ((b & 0x0800u) || mjd < 58000u || mjd > 80000u || h > 23u || m > 59u || half > 28)
		return;
	s.clock = ((mjd - 40587u) * 24u + h) * 3600u + m * 60u + (uint32_t)((d & 0x20 ? -half : half) * 1800);
}

uint32_t rds_clock(void)
{
	uint32_t t = s.clock;

	s.clock = 0;
	return t;
}

bool rds_feed(const rds_group_t *g)
{
	const uint16_t *b = &g->block[1];
	uint8_t pty = (uint8_t)((b[0] >> 5 & 31u) + 1u);
	bool news = false;

	// The receiver shows a group until the next is in: the same one again isn't another
	if (s.have && !memcmp(b, s.last, sizeof s.last))
		return false;
	memcpy(s.last, b, sizeof s.last);
	s.have = true;
	if (++s.groups >= WINDOW)
		s.groups = s.changes = s.fast_changes = 0;
	if (g->err_a <= 1) {
		news = pi_take(g->block[0]);
		s.pi_now = g->block[0];
	}
	if (g->err_b > 1)
		return news;
	// C and D carry no error level: a piece counts once it came twice alike, and so does the type
	if (pty == s.pty_cand && pty != s.pty) {
		s.pty = pty;
		news = true;
	}
	s.pty_cand = pty;
	switch (b[0] >> 12) {
	case 0:
		if (!(b[0] & 0x0800u))
			af_take(b[1]);
		return name_piece(b[0] & 3u, printable((uint8_t)(b[2] >> 8)), printable((uint8_t)b[2])) || news;
	case 2: return text_piece(b[0], b[1], b[2]) || news;
	case 4: clock_take(b[0], b[1], b[2]); return news;
	default: return news;
	}
}

// The steady name, else the one put together piece by piece; a scrolling one not beside the text that says the same
void rds_name(char out[RDS_NAME_MAX])
{
	out[0] = 0;
	if (s.ps_ok && !s.scrolls)
		latin1(s.ps, 8, out);
	else if (s.fast_ok == 15 && !(s.scrolls && s.rt[0]))
		latin1(s.fast, 8, out);
}

void rds_text(char out[RDS_TEXT_MAX]) { latin1(s.rt, sizeof s.rt, out); }
uint8_t rds_pty(void) { return s.pty ? (uint8_t)(s.pty - 1u) : RDS_PTY_NONE; }
uint16_t rds_pi(void) { return s.pi; }
#endif
