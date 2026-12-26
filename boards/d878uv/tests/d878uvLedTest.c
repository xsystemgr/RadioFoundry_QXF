// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AT-D878UVII Plus LED's colors on their pins (leds.h): measured green PE3, blue PE4, red PE5; any other color none
#include <stdio.h>
#include "leds.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	CHECK(led_pe_mask(LED_GREEN) == (1u << 3));
	CHECK(led_pe_mask(LED_BLUE) == (1u << 4));
	CHECK(led_pe_mask(LED_RED) == (1u << 5));
	CHECK(led_pe_mask(7) == 0);
	CHECK(LED_PE_ALL == ((1u << 3) | (1u << 4) | (1u << 5)));
	if (failures) {
		printf("d878uvLedTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvLedTest: passed\n");
	return 0;
}
