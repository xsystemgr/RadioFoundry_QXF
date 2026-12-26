// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 keys: their codes and the keypad matrix's decode, read on this radio with the key probe. Pure, no hardware: input_djmd5.c reads the lines, djmd5KeypadTest checks the decode
#ifndef DJMD5_KEYPAD_H
#define DJMD5_KEYPAD_H

#include <stdbool.h>
#include <stdint.h>

// The keys by their printed names
enum {
	KEY_0, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9,
	KEY_STAR, KEY_HASH, KEY_MENU, KEY_UP, KEY_DOWN, KEY_EXIT, KEY_P1, KEY_P2,
	KEY_PF1, KEY_PF2, KEY_PF3, KEY_PTT,
	KEY_COUNT
};
_Static_assert(KEY_COUNT <= 32, "the key scan is a 32-bit mask");

// Rows PE7-PE14 pulled low one at a time; sense lines PC5 (bit 0), PB1 (bit 1), PB2 (bit 2), low = closed.
//
// Read on this radio with the key probe (CONFIG_KEY_PROBE), one printed key at a time. Each printed row of keys is
// one matrix row, and its three columns fall on the sense lines in the order bit 0, bit 2, bit 1: the keypad's
// fourth column (star, 0, hash) shares row 5 instead. Rows 6 and 7 answered no key; the small keys above the keypad
// have not been read yet. The side keys are direct lines, not the matrix (pins.h)
#define KEYPAD_ROWS	8u
#define KEYPAD_NONE	0xFFu

static const uint8_t keypad_map[KEYPAD_ROWS][3] = {
	{ KEYPAD_NONE, KEYPAD_NONE, KEY_DOWN },
	{ KEY_MENU, KEY_EXIT, KEY_UP },
	{ KEY_1, KEY_3, KEY_2 },
	{ KEY_4, KEY_6, KEY_5 },
	{ KEY_7, KEY_9, KEY_8 },
	{ KEY_STAR, KEY_HASH, KEY_0 },
	{ KEYPAD_NONE, KEYPAD_NONE, KEYPAD_NONE },
	{ KEYPAD_NONE, KEYPAD_NONE, KEYPAD_NONE },
};

// The keys held: sense_low[r] has a bit set for each sense line read low while row r was pulled low; pb2_low_idle is PB2
// read low with no row pulled. PF3 takes PB2 straight to ground, which makes PB2 low on every row: then PF3 is held and
// P1 / P2 can't be told apart from it, so PB2 counts for PF3 only
static inline uint32_t keypad_decode(const uint8_t sense_low[KEYPAD_ROWS], bool pb2_low_idle)
{
	uint32_t keys = pb2_low_idle ? 1u << KEY_PF3 : 0;
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		for (unsigned s = 0; s < 3u; s++) {
			uint8_t k = keypad_map[r][s];
			if ((sense_low[r] >> s & 1u) && k != KEYPAD_NONE && !(s == 2u && pb2_low_idle)) {
				keys |= 1u << k;
			}
		}
	}
	return keys;
}

#endif
