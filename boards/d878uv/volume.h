// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus volume: the knob is a pot on PC2 (ADC channel 12, the pin in analog mode), turned into a position
// by the core's curve (measured, docs/testing/d878uv-bringup.md session 46). In both modes the voice comes from the
// codec's HPL output (muting it silenced a played call). Pure: power_d878uv.c and radio_d878uv.c
// apply it, d878uvVolumeTest checks it
#ifndef D878UV_VOLUME_H
#define D878UV_VOLUME_H

#include <stdbool.h>
#include <stdint.h>

#define VOL_ADC_CH		12u	// PC2
// The knob's readings for the core's curve (core/radio/volume_pot.h): bottom, mid-rotation and top, measured on one radio
// with the pin in analog mode. The first quarter turn reads 0-2: silent
#define VOL_POT_CAL		{ .min = 0, .mid = 2657, .max = 4095, .mute = 3 }

// The codec's HPL gain word (TLV320AIC3204 page 1 register 0x10): bit 6 mutes, bits 5:0 the gain in dB, two's
// complement, -6..+29. 1..100 spans -6 dB to +20 dB, the factory's level (the baseband's set-up writes 0x14)
static inline uint8_t vol_hpl_code(uint8_t percent)
{
	if (percent == 0u) {
		return 0x40u;
	}
	int32_t db = -6 + (int32_t)((percent - 1u) * 26u + 49u) / 99;
	return (uint8_t)(db & 0x3F);
}

// The AT1846S's output into the codec (register 0x44 bits 3:0, 0..15), which the knob doesn't set: all received audio
// goes through the baseband and out of the codec's HPL, where the knob is. Full in DMR (the baseband decodes it; turned
// down it starved the decoder), half in FM (full overloaded the baseband's analog path), measured in sessions 46-47
static inline uint8_t vol_rf_level(bool dmr)
{
	return dmr ? 15u : 8u;
}

#endif
