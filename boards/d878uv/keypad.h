// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus keys: their codes and the keypad matrix's decode, measured on the radio (docs/testing/d878uv-bringup.md
// 4.1). Pure, no hardware: input_d878uv.c reads the lines, d878uvKeypadTest checks the decode
#ifndef D878UV_KEYPAD_H
#define D878UV_KEYPAD_H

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

// Rows PE7-PE14 pulled low one at a time; sense lines PC5 (bit 0), PB1 (bit 1), PB2 (bit 2), low = closed
#define KEYPAD_ROWS	8u
#define KEYPAD_NONE	0xFFu

static const uint8_t keypad_map[KEYPAD_ROWS][3] = {
	{ KEY_1, KEY_MENU, KEY_P1 },
	{ KEY_2, KEY_UP, KEY_P2 },
	{ KEY_3, KEY_DOWN, KEYPAD_NONE },
	{ KEY_4, KEY_7, KEYPAD_NONE },
	{ KEY_5, KEY_8, KEYPAD_NONE },
	{ KEY_6, KEY_9, KEYPAD_NONE },
	{ KEY_0, KEY_HASH, KEYPAD_NONE },
	{ KEY_STAR, KEY_EXIT, KEYPAD_NONE },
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
