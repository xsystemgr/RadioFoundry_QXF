// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 WaveX (github.com/uv32-wavex/wavex-dm32, tests/rds_test.c)
// Copyright (C) 2026 Manuel - EA7JRS (github.com/EA7JRS/wavexplus)
// Copyright (c) 2026 M17Forge contributors
// RDS groups into a station's name, text, programme type and PI code (core/radio/rds.c), from WaveX's and EA7JRS's
// tests: a strong station, a weak one that misses pieces, a scrolling name, 2A and 2B texts, bad blocks, accents
#include <stdio.h>
#include <string.h>
#include "radio/rds.h"

static int failures, checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static char name[RDS_NAME_MAX], text[RDS_TEXT_MAX];
static uint16_t af = 0xE0CD;		// block C of 0A: it changes so that groups differ

static void feed(uint8_t ea, uint8_t eb, uint16_t a, uint16_t b, uint16_t c, uint16_t d)
{
	rds_group_t g = { { a, b, c, d }, ea, eb };
	rds_feed(&g);
	rds_name(name);
	rds_text(text);
}
static uint16_t two(const char *p) { return (uint16_t)((uint8_t)p[0] << 8 | (uint8_t)p[1]); }
static void g0(uint8_t ea, uint8_t eb, uint16_t pi, unsigned seg, const char *ps)
{
	af ^= 0x0101;
	feed(ea, eb, pi, (uint16_t)(10u << 5 | seg), af, two(ps + seg * 2));
}
static void g2a(unsigned seg, unsigned ab, const char *t)
{
	feed(0, 0, 0xE123, (uint16_t)(0x2000u | ab << 4 | seg), two(t + seg * 4), two(t + seg * 4 + 2));
}
static void g2b(unsigned seg, unsigned ab, const char *t)
{
	feed(0, 0, 0xE123, (uint16_t)(0x2800u | ab << 4 | seg), 0xE123, two(t + seg * 2));
}
static void other(uint8_t ea, uint16_t pi)
{
	static uint16_t t;
	t++;
	feed(ea, 0, pi, 0x4000, t, (uint16_t)(t * 7u));
}

int main(void)
{
	rds_reset();
	rds_name(name);
	CHECK(!name[0] && rds_pty() == RDS_PTY_NONE && !rds_pi());
	for (int pass = 0; pass < 3; pass++)
		for (unsigned i = 0; i < 4; i++)
			g0(0, 0, 0xE123, i, "STRONG  ");
	CHECK(!strcmp(name, "STRONG  ") && rds_pi() == 0xE123 && rds_pty() == 10);
	for (int i = 0; i < 5; i++)
		other(0, 0x5555);			// a few others: kept
	CHECK(rds_pi() == 0xE123);

	rds_reset();					// every pass misses a piece
	for (unsigned pass = 0; pass < 8; pass++)
		for (unsigned i = 0; i < 4; i++) {
			if (i == pass % 4)
				other(1, 0xE200);
			else
				g0(1, 0, 0xE200, i, "WEAK 925");
		}
	CHECK(!strcmp(name, "WEAK 925") && rds_pi() == 0xE200);

	rds_reset();					// bad blocks: A gives no PI, B nothing at all
	for (int pass = 0; pass < 3; pass++)
		for (unsigned i = 0; i < 4; i++)
			g0(2, 0, 0x1234, i, "NOPI    ");
	CHECK(!rds_pi() && !strcmp(name, "NOPI    "));
	rds_reset();
	for (int pass = 0; pass < 3; pass++)
		for (unsigned i = 0; i < 4; i++)
			g0(0, 2, 0xE123, i, "GARBAGE!");
	CHECK(!name[0]);

	rds_reset();					// the receiver shows one group many times: one, not many
	for (int i = 0; i < 9; i++)
		feed(0, 0, 0xE123, 0x0000, 0x1111, 0x4142);
	CHECK(!rds_pi() && rds_pty() == RDS_PTY_NONE);

	static const char *const scroll[5] = { "ARTIST  ", "NAME OF ", "THE SONG", "ON 93.3 ", "ARTIST  " };
	for (int with = 0; with < 2; with++) {
		rds_reset();
		for (int k = 0; k < 5; k++)
			for (int pass = 0; pass < 3; pass++) {
				for (unsigned i = 0; i < 4; i++)
					g0(0, 0, 0xE123, i, scroll[k]);
				for (unsigned i = 0; with && i < 9; i++)
					g2a(i, 0, "NOW PLAYING: A SONG BY AN ARTIST\r   ");
			}
		CHECK(!strcmp(name, with ? "" : "ARTIST  "));	// scrolling: shown unless the text says it
		CHECK(!strcmp(text, with ? "NOW PLAYING: A SONG BY AN ARTIST" : ""));
	}

	rds_reset();
	for (int pass = 0; pass < 2; pass++)
		for (unsigned i = 0; i < 7; i++)
			g2b(i, 1, "HELLO FROM 2B\r");
	CHECK(!strcmp(text, "HELLO FROM 2B"));
	g2b(0, 0, "XY");				// A/B flipped: a new text
	CHECK(!text[0]);

	rds_reset();					// EA7JRS: annex E's letters
	for (int pass = 0; pass < 3; pass++)
		for (unsigned i = 0; i < 4; i++)
			g0(0, 0, 0xE123, i, "ESPA\x8A" "A  ");
	CHECK(!strcmp(name, "ESPA\xD1" "A  "));
	for (int pass = 0; pass < 2; pass++)
		for (unsigned i = 0; i < 3; i++)
			g2a(i, 0, "\xB9QU\x82 \xCB" "AS?\r  ");
	CHECK(!strcmp(text, "\xBFQU\xE9 CAS?"));

	rds_reset();					// the longest: 64 accented letters fit
	char full[65];
	memset(full, 0x82, 64);
	full[64] = 0;
	for (int pass = 0; pass < 2; pass++)
		for (unsigned i = 0; i < 16; i++) {
			full[i * 4] = (char)(0x80 + (i & 7));	// groups that differ
			g2a(i, 0, full);
		}
	CHECK(strlen(text) == 64);
	rds_reset();					// 4A: 2026-12-26 12:59 UTC (MJD 61400), an hour ahead
	CHECK(rds_clock() == 0);
	unsigned mjd = 61400, hh = 12, mm = 59;
	feed(0, 0, 0xE123, (uint16_t)(0x4000u | mjd >> 15), (uint16_t)(mjd << 1 | hh >> 4), (uint16_t)(hh << 12 | mm << 6 | 2));
	CHECK(rds_clock() == 1798293540u && rds_clock() == 0);
	feed(0, 0, 0xE123, (uint16_t)(0x4000u | mjd >> 15), (uint16_t)(mjd << 1 | hh >> 4), (uint16_t)(hh << 12 | mm << 6 | 0x20 | 7));
	CHECK(rds_clock() == 1798289940u - 12600u);	// 3 h 30 min behind
	feed(0, 0, 0xE123, (uint16_t)(0x4000u | mjd >> 15), (uint16_t)(mjd << 1 | hh >> 4), (uint16_t)(hh << 12 | 60u << 6));
	CHECK(rds_clock() == 0);			// no minute 60
	feed(0, 2, 0xE123, (uint16_t)(0x4000u | mjd >> 15), (uint16_t)(mjd << 1 | hh >> 4), (uint16_t)(hh << 12 | 1u << 6));
	CHECK(rds_clock() == 0);			// block B bad
	// The other frequencies, a pair a group in turn: 5 of them, then 87.6 and a filler; an LF one isn't taken
	rds_reset();
	static const uint16_t list[] = { 0xE507, 0x4BA0, 0x0A01, 0xFA20, 0x01CD };
	for (int pass = 0; pass < 2; pass++) {
		CHECK(pass || rds_af(0) == 0);
		for (unsigned i = 0; i < 5; i++)
			feed(0, 0, 0xE123, (uint16_t)(i & 3u), list[i], 0x2020);
	}
	CHECK(rds_af(0) == 88200 && rds_af(1) == 95000 && rds_af(2) == 103500 && rds_af(3) == 88500 && rds_af(4) == 87600);
	CHECK(rds_af(5) == 0 && rds_af(255) == 0);
	CHECK(rds_pi_now() == 0xE123);
	rds_retuned();					// another frequency: the list and the PI stay, the one heard now doesn't
	CHECK(rds_pi_now() == 0 && rds_pi() == 0xE123 && rds_af(0) == 88200);
	printf("# rdsTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
