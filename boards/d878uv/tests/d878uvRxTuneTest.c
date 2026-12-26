// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The receive front end's tuning voltage (rxtune.h): PA6's duty for a frequency, from the points measured on one
// 878UVII, interpolated in between and held at the ends
#include <stdio.h>
#include "rxtune.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	CHECK(rxtune_duty(400000000u) == 320u);			// a measured point
	CHECK(rxtune_duty(430000000u) == 1344u);
	CHECK(rxtune_duty(435000000u) == (1344u + 1792u) / 2u);	// halfway between two points
	CHECK(rxtune_duty(395000000u) == 320u);			// held below the first point
	CHECK(rxtune_duty(527000000u) == 3776u);			// held above the last
	CHECK(rxtune_duty(136000000u) == 128u);			// VHF's own table
	CHECK(rxtune_duty(174000000u) == 3584u);
	CHECK(rxtune_duty(150000000u) > 1088u && rxtune_duty(150000000u) < 2432u);
	for (uint32_t f = 400000000u; f < 520000000u; f += 1000000u) {
		CHECK(rxtune_duty(f) <= rxtune_duty(f + 1000000u));	// never falls with frequency
	}
	CHECK(rxtune_duty(250000000u) == RXTUNE_NONE);			// between the bands: released
	if (failures) {
		printf("d878uvRxTuneTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvRxTuneTest: passed\n");
	return 0;
}
