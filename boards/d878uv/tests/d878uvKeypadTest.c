// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AT-D878UVII Plus keypad (keypad.h): every matrix position measured on the radio (docs/testing/d878uv-bringup.md
// 4.1) alone, PF3 on the third sense line with and without P1 / P2, and two keys at once
#include <stdio.h>
#include <string.h>
#include "keypad.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define S_PC5	0x01u
#define S_PB1	0x02u
#define S_PB2	0x04u
#define BIT(k)	(1u << (k))

// One key closed: its row reads its sense line low, nothing else
static uint32_t one(unsigned row, uint8_t sense)
{
	uint8_t low[KEYPAD_ROWS];
	memset(low, 0, sizeof(low));
	low[row] = sense;
	return keypad_decode(low, false);
}

static void test_each_position(void)
{
	static const uint8_t pc5[KEYPAD_ROWS] = { KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_0, KEY_STAR };
	static const uint8_t pb1[KEYPAD_ROWS] = { KEY_MENU, KEY_UP, KEY_DOWN, KEY_7, KEY_8, KEY_9, KEY_HASH, KEY_EXIT };
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		CHECK(one(r, S_PC5) == BIT(pc5[r]));
		CHECK(one(r, S_PB1) == BIT(pb1[r]));
	}
	CHECK(one(0, S_PB2) == BIT(KEY_P1));
	CHECK(one(1, S_PB2) == BIT(KEY_P2));
	for (unsigned r = 2; r < KEYPAD_ROWS; r++) {
		CHECK(one(r, S_PB2) == 0);	// no key there: a stray reading is not a key
	}
}

static void test_nothing(void)
{
	uint8_t low[KEYPAD_ROWS] = { 0 };
	CHECK(keypad_decode(low, false) == 0);
}

// PF3 takes PB2 to ground: low with no row pulled, and so on every row
static void test_pf3(void)
{
	uint8_t low[KEYPAD_ROWS];
	memset(low, S_PB2, sizeof(low));
	CHECK(keypad_decode(low, true) == BIT(KEY_PF3));
}

// PF3 held with P1 (or P2): PB2 is low everywhere, so P1 can't be told apart; PF3 alone is reported, never a ghost
static void test_pf3_with_p1(void)
{
	uint8_t low[KEYPAD_ROWS];
	memset(low, S_PB2, sizeof(low));
	CHECK(keypad_decode(low, true) == BIT(KEY_PF3));
	low[0] |= S_PC5;	// and 1 on the same row: still read from its own sense line
	CHECK(keypad_decode(low, true) == (BIT(KEY_PF3) | BIT(KEY_1)));
}

static void test_two_keys(void)
{
	uint8_t low[KEYPAD_ROWS] = { 0 };
	low[0] = S_PC5;		// 1
	low[5] = S_PB1;		// 9
	CHECK(keypad_decode(low, false) == (BIT(KEY_1) | BIT(KEY_9)));
}

int main(void)
{
	test_each_position();
	test_nothing();
	test_pf3();
	test_pf3_with_p1();
	test_two_keys();
	if (failures) {
		printf("d878uvKeypadTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvKeypadTest: passed\n");
	return 0;
}
