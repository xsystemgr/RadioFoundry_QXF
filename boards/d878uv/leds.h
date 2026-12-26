// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus LED: one three-color LED on PE3 (green), PE4 (blue) and PE5 (red), high = lit (measured,
// docs/testing/d878uv-bringup.md 4). Pure: power_d878uv.c drives the pins, d878uvLedTest checks the mapping
#ifndef D878UV_LEDS_H
#define D878UV_LEDS_H

#include <stdint.h>
#include "hal_power.h"	// LED_GREEN, LED_RED, LED_BLUE

#define LED_PE_ALL	((uint16_t)((1u << 3) | (1u << 4) | (1u << 5)))

// The color's pin on port E as a mask, 0 for a color this LED doesn't have
static inline uint16_t led_pe_mask(uint8_t which)
{
	switch (which) {
	case LED_GREEN: return (uint16_t)(1u << 3);
	case LED_BLUE: return (uint16_t)(1u << 4);
	case LED_RED: return (uint16_t)(1u << 5);
	default: return 0;
	}
}

#endif
