// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 LED: one three-color LED on PE3, PE4 and PE5, high = lit. The colors follow this radio's own
// observations (PE4 red, PE5 green, both seen at boot), which are the AT-D168UV's order and NOT the measured
// 878UVII's (PE3 green, PE4 blue, PE5 red). PE3 is taken as the third color here. An earlier port read PE3 as a power
// hold line instead, from the radio staying on without the button held; that was never measured, and the family's
// other handhelds have no hold line at all (the volume knob's switch cuts the supply). Build with
// DJMD5_DEFS=-DDJMD5_PE3_LATCH=1 to drive PE3 high at start and test that reading on the radio.
// Pure: power_djmd5.c drives the pins
#ifndef DJMD5_LEDS_H
#define DJMD5_LEDS_H

#include <stdint.h>
#include "hal_power.h"	// LED_GREEN, LED_RED, LED_BLUE

#define LED_PE_ALL	((uint16_t)((1u << 3) | (1u << 4) | (1u << 5)))

// The color's pin on port E as a mask, 0 for a color this LED doesn't have
static inline uint16_t led_pe_mask(uint8_t which)
{
	switch (which) {
	case LED_RED: return (uint16_t)(1u << 4);
	case LED_GREEN: return (uint16_t)(1u << 5);
#if !DJMD5_PE3_LATCH
	case LED_BLUE: return (uint16_t)(1u << 3);
#endif
	default: return 0;
	}
}

#endif
