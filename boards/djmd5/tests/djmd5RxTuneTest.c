// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// This radio's receive tuning table (rxtune.h): interpolation between the swept points, the ends held, the gap
// between the bands left alone, the curve rising with frequency, and the correction this radio's front end needs on
// points that were swept on another one. That correction was found by ear on a live repeater, and a sweep scored on
// signal level could not have found it (docs/spec/hardware-djmd5.md 8), so what it comes to is pinned here
#include <stdio.h>
#include "rxtune.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define MHZ(x)	((uint32_t)((x) * 1000000.0))

int main(void)
{
	// --- The correction reaches every swept point ---
	CHECK(rxtune_duty(MHZ(136)) == 128u + RXTUNE_OFFSET);	// the VHF table's first point
	CHECK(rxtune_duty(MHZ(400)) == 320u + RXTUNE_OFFSET);	// the UHF table's first
	CHECK(rxtune_duty(MHZ(440)) == 1792u + RXTUNE_OFFSET);

	// --- The frequency it was measured on ---
	// 438.975 MHz falls between the 430 and 440 MHz points: 1344 + (1792 - 1344) * 8975/10000 = 1746, and the ear
	// put this radio's front end 128 counts above that
	CHECK(rxtune_duty(MHZ(438.975)) == 1746u + RXTUNE_OFFSET);

	// --- Outside the points the ends are held, corrected the same way ---
	CHECK(rxtune_duty(MHZ(130)) == 128u + RXTUNE_OFFSET);	// below the VHF table
	CHECK(rxtune_duty(MHZ(174)) == 3584u + RXTUNE_OFFSET);	// its last point
	CHECK(rxtune_duty(MHZ(180)) == 3584u + RXTUNE_OFFSET);	// and above it
	CHECK(rxtune_duty(MHZ(530)) == 3776u + RXTUNE_OFFSET);	// above the UHF table

	// --- Between the bands there is nothing to tune, so the correction must not touch it ---
	CHECK(rxtune_duty(MHZ(250)) == RXTUNE_NONE);
	CHECK(rxtune_duty(MHZ(300)) == RXTUNE_NONE);
	CHECK(rxtune_duty(MHZ(379)) == RXTUNE_NONE);

	// --- The curve rises with frequency and stays inside the PWM, across both bands ---
	uint32_t prev = 0;
	for (uint32_t mhz = 136; mhz <= 174; mhz++) {
		uint32_t d = rxtune_duty(MHZ(mhz));
		CHECK(d <= RXTUNE_TOP);
		CHECK(d >= prev);
		prev = d;
	}
	prev = 0;
	for (uint32_t mhz = 400; mhz <= 520; mhz++) {
		uint32_t d = rxtune_duty(MHZ(mhz));
		CHECK(d <= RXTUNE_TOP);
		CHECK(d >= prev);
		prev = d;
	}

	// --- The correction is held inside the PWM's range ---
	// Nothing in the table reaches the top today, but a later point or a larger offset must clip rather than wrap
	CHECK(rxtune_correct(RXTUNE_TOP) == RXTUNE_TOP);
	CHECK(rxtune_correct(RXTUNE_TOP - 1u) == RXTUNE_TOP);

	printf("%s: djmd5RxTuneTest\n", failures ? "FAIL" : "PASS");
	return failures ? 1 : 0;
}
