// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus receive front end: the tuning voltage on PA6 (12-bit PWM, 0..4095) for a frequency. The points are
// where the band noise peaked as PA6 was swept, measured on one radio with the receiver working (2026-12-02,
// docs/testing/d878uv-bringup.md session 44); 470 MHz is set between its neighbors (its own peak was flat and lower).
// Between points the duty is interpolated, outside them held. The radio's own calibration may hold per-radio values
// (the vendor's test menu has "receive tracking" adjustments); they aren't identified in it yet. Pure: radio_d878uv.c
// applies it, d878uvRxTuneTest checks it
#ifndef D878UV_RXTUNE_H
#define D878UV_RXTUNE_H

#include <stdint.h>

#define RXTUNE_NONE	0xFFFFu		// outside both bands: PA6 released

typedef struct {
	uint16_t mhz;
	uint16_t duty;
} rxtune_point_t;

static const rxtune_point_t rxtune_vhf[] = {
	{ 136, 128 }, { 145, 1088 }, { 155, 2432 }, { 165, 3136 }, { 174, 3584 },
};

static const rxtune_point_t rxtune_uhf[] = {
	{ 400, 320 }, { 410, 832 }, { 420, 1088 }, { 430, 1344 }, { 440, 1792 }, { 450, 2496 }, { 460, 3200 },
	{ 470, 3296 }, { 480, 3392 }, { 500, 3712 }, { 520, 3776 },
};

static inline uint32_t rxtune_lookup(const rxtune_point_t *t, uint32_t n, uint32_t hz)
{
	if (hz <= (uint32_t)t[0].mhz * 1000000u) {
		return t[0].duty;
	}
	for (uint32_t i = 1; i < n; i++) {
		uint32_t hi = (uint32_t)t[i].mhz * 1000000u;
		if (hz <= hi) {
			uint32_t lo = (uint32_t)t[i - 1].mhz * 1000000u;
			uint32_t khz = (hz - lo) / 1000u, span = (hi - lo) / 1000u;
			return t[i - 1].duty + (uint32_t)(((uint64_t)(t[i].duty - t[i - 1].duty) * khz) / span);
		}
	}
	return t[n - 1].duty;
}

// PA6's duty for a receive frequency, or RXTUNE_NONE between the bands (200-399 MHz)
static inline uint32_t rxtune_duty(uint32_t hz)
{
	if (hz < 200000000u) {
		return rxtune_lookup(rxtune_vhf, sizeof rxtune_vhf / sizeof rxtune_vhf[0], hz);
	}
	if (hz < 380000000u) {
		return RXTUNE_NONE;
	}
	return rxtune_lookup(rxtune_uhf, sizeof rxtune_uhf / sizeof rxtune_uhf[0], hz);
}

#endif
