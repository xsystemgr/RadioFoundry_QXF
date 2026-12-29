// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The parts of the DM-32UV descriptor a second board on these sources shares: the power level names, the key map and
// the key lists. A board whose keypad sits elsewhere on the same matrix gives BOARD_KEY_MAP in its pins.h (input_dm32.c
// reads it); one without the two arrow keys beside the 4-way defines BOARD_NO_HOME_KEYS before including this
#include "ui/fmt.h"
#include "power_levels.h"	// DM32_POWER_LEVELS, the calibration rows the names below count

// The power levels, per band (power_levels.h, hardware-dm32.md 11.4: set with a wattmeter). The lower four are the same
// on both bands, the top is the high calibration row
static const char *const power_names[] = { "500mW", "1W", "2.5W", "5W", "8W" };
static const char *const power_names_vhf[] = { "500mW", "1W", "2.5W", "5W", "9W" };
_Static_assert(sizeof(power_names) / sizeof(power_names[0]) == DM32_POWER_LEVELS &&
	       sizeof(power_names_vhf) / sizeof(power_names_vhf[0]) == DM32_POWER_LEVELS,
	       "a name for each level of power_levels.h");
static const board_power_band_t power_bands[] = {
	{ 136000000u, 174000000u, power_names_vhf },
	{ 400000000u, 480000000u, power_names },
};

// docs/ux/information-architecture.md 7.1 (the DM-32 has no top key; SK1 / SK2 are the side keys below the PTT)
static const keymap_entry_t keymap[] = {
	{ KEY_GREEN, ACT_SELECT, ACT_SELECT, false, false, 0 },
	{ KEY_RED, ACT_BACK, ACT_BACK, false, false, 0 },
	{ KEY_UP, ACT_NAV_UP, ACT_NAV_UP, false, true, 0 },
	{ KEY_DOWN, ACT_NAV_DOWN, ACT_NAV_DOWN, false, true, 0 },
#ifndef BOARD_NO_HOME_KEYS
	{ KEY_LEFT, ACT_NAV_LEFT, ACT_USER_1, false, true, 0 },
	{ KEY_RIGHT, ACT_NAV_RIGHT, ACT_USER_4, false, true, 0 },
#endif
	{ KEY_STAR, ACT_QUICK, ACT_QUICK, false, false, '*' },
	{ KEY_HASH, ACT_CONTEXT, ACT_CONTEXT, false, false, '#' },
	{ KEY_0, ACT_DIGIT_0, ACT_DIGIT_0, false, false, 0 },
	{ KEY_1, ACT_DIGIT_1, ACT_DIGIT_1, false, false, 0 },
	{ KEY_2, ACT_DIGIT_2, ACT_DIGIT_2, false, false, 0 },
	{ KEY_3, ACT_DIGIT_3, ACT_DIGIT_3, false, false, 0 },
	{ KEY_4, ACT_DIGIT_4, ACT_DIGIT_4, false, false, 0 },
	{ KEY_5, ACT_DIGIT_5, ACT_DIGIT_5, false, false, 0 },
	{ KEY_6, ACT_DIGIT_6, ACT_DIGIT_6, false, false, 0 },
	{ KEY_7, ACT_DIGIT_7, ACT_DIGIT_7, false, false, 0 },
	{ KEY_8, ACT_DIGIT_8, ACT_DIGIT_8, false, false, 0 },
	{ KEY_9, ACT_DIGIT_9, ACT_DIGIT_9, false, false, 0 },
	{ KEY_SK1, ACT_MONITOR, ACT_MONITOR, true, false, 0 },
	{ KEY_SK2, ACT_AB, ACT_USER_2, false, false, 0 },
	{ KEY_PTT, ACT_PTT, ACT_PTT, true, false, 0 },
};

// Reassignable in Settings > Keys and the codeplug (core/input/keyassign.h): the side keys top to bottom
static const uint8_t side_keys[] = { KEY_SK1, KEY_SK2 };
static const char *const side_key_names[] = { "SK1", "SK2" };
#ifndef BOARD_NO_HOME_KEYS
// The arrows left and right of the 4-way key are printed P1 and P2: programmable on Home, arrows in the menus
static const uint8_t home_keys[] = { KEY_LEFT, KEY_RIGHT };
static const char *const home_key_names[] = { "P1", "P2" };
#endif

// The support info (docs/spec/support-info.md 2): the FD6818 set-up start-up found (hardware-dm32.md 8.10: A the classic
// RF section, B the newer one, "no lock" neither); the HR_C7000 is the MCU line
static bool hw_line(uint8_t i, uint8_t *role, char *buf, uint8_t len)
{
	if (i != 0) {
		return false;
	}
	char s = dm32_rf_setup();
	*role = BOARD_HW_RF;
	str_copy(buf, len, s == 'A' ? "FD6818 set-up A" : s == 'B' ? "FD6818 set-up B" : "FD6818 no lock");
	return true;
}
