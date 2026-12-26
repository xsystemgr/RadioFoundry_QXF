// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The two volume controls the knob drives (volume.h); the knob's own curve is the core's (volumePotTest)
#include <stdio.h>
#include "volume.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	// DMR: the codec's HPL gain (page 1 register 0x10): 0 mutes; 1..100 is -6 dB up to the factory +20 dB
	CHECK(vol_hpl_code(0) == 0x40);
	CHECK(vol_hpl_code(1) == 0x3A);		// -6 dB, six bits two's complement
	CHECK(vol_hpl_code(100) == 0x14);	// +20 dB: the factory's level
	CHECK(vol_hpl_code(50) == 7);		// +7 dB
	// The AT1846S's output into the codec (0x44 bits 3:0), whatever the knob: full in DMR (the baseband decodes it;
	// lower starved the decoder), half in FM (full overloaded the baseband's analog path)
	CHECK(vol_rf_level(true) == 15);
	CHECK(vol_rf_level(false) == 8);
	if (failures) {
		printf("d878uvVolumeTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvVolumeTest: passed\n");
	return 0;
}
