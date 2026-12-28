// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 receive front end: the tuning voltage on PA6 (12-bit PWM, 0..4095) for a frequency. The points are
// where the band noise peaked as PA6 was swept, measured on one radio with the receiver working (2026-12-02,
// docs/testing/djmd5-bringup.md session 44); 470 MHz is set between its neighbors (its own peak was flat and lower).
// Between points the duty is interpolated, outside them held, and RXTUNE_OFFSET below is added to every point. The
// radio's own calibration may hold per-radio values (the vendor's test menu has "receive tracking" adjustments);
// they aren't identified in it yet. Pure: radio_djmd5.c applies it, djmd5RxTuneTest checks it
#ifndef DJMD5_RXTUNE_H
#define DJMD5_RXTUNE_H

#include <stdint.h>

#define RXTUNE_NONE	0xFFFFu		// outside both bands: PA6 released
#define RXTUNE_TOP	4095u		// PA6's PWM is 12-bit

// The points above were swept on a different radio, so this one's front end sits a little off them. Found by ear on
// a live repeater at 438.975 MHz (2026-12-28): the recovered audio was cleanest 128 counts above the table, and the
// signal level barely moved across the range, which is why a sweep scored on RSSI could never have found it. One
// radio, one frequency, UHF: a constant bias is the simplest reading of a front end that differs from the swept one,
// but VHF has not been listened to and may want its own figure. Tools > Board bench moves PA6 either way from here
#define RXTUNE_OFFSET	128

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

// This radio's correction on a swept point, held inside the PWM's range
static inline uint32_t rxtune_correct(uint32_t duty)
{
	int32_t v = (int32_t)duty + RXTUNE_OFFSET;
	if (v < 0) {
		return 0u;
	}
	if (v > (int32_t)RXTUNE_TOP) {
		return RXTUNE_TOP;
	}
	return (uint32_t)v;
}

// PA6's duty for a receive frequency, or RXTUNE_NONE between the bands (200-399 MHz)
static inline uint32_t rxtune_duty(uint32_t hz)
{
	if (hz < 200000000u) {
		return rxtune_correct(rxtune_lookup(rxtune_vhf, sizeof rxtune_vhf / sizeof rxtune_vhf[0], hz));
	}
	if (hz < 380000000u) {
		return RXTUNE_NONE;	// not a tuning point, so the correction must not touch it
	}
	return rxtune_correct(rxtune_lookup(rxtune_uhf, sizeof rxtune_uhf / sizeof rxtune_uhf[0], hz));
}

#endif
