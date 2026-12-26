// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// DMR's carrier for the baseband's sync search (carrier.h): a level over each band's measured noise floor
#include <stdio.h>
#include "carrier.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	// UHF: the floor measured -111 to -104 dBm (95th percentile); the hotspot's signal -42
	CHECK(!dmr_carrier(true, -104));
	CHECK(!dmr_carrier(true, -101));
	CHECK(dmr_carrier(true, -100));
	CHECK(dmr_carrier(true, -42));
	// VHF: the floor measured -100 median, -96 at the 95th percentile, -89 at worst
	CHECK(!dmr_carrier(false, -96));
	CHECK(!dmr_carrier(false, -89));	// the worst floor seen
	CHECK(dmr_carrier(false, -88));
	CHECK(dmr_carrier(false, -60));
	if (failures) {
		printf("d878uvCarrierTest: %d failures\n", failures);
		return 1;
	}
	printf("d878uvCarrierTest: passed\n");
	return 0;
}
