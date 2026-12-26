// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 power: the LED (leds.h) and the power switch. The switch is the volume knob's, mechanical: the MCU
// loses power with it, so the radio is on while this runs, and there is no hold line to drive. The battery voltage and
// the volume knob is the pot on PC2 (volume.h). The battery's input isn't identified yet: CAP_NO_BATTERY until it is
#include "djmd5.h"
#include "pins.h"
#include "mcu_io.h"
#include "leds.h"
#include "volume.h"
#include "radio/volume_pot.h"

static void init(void)
{
	mcu_pin_out(GPIOE, LED_PE_ALL, false, false);	// all three colors off
#if DJMD5_PE3_LATCH
	mcu_pin_write(GPIOE, (uint16_t)(1u << 3), true);	// bench reading: PE3 as a power hold line (leds.h)
#endif
	mcu_pin_analog(GPIOC, MCU_PIN(2));		// the volume knob (volume.h)
	mcu_adc_init();
}

static void latch(bool on)
{
	(void)on;	// nothing to hold: the switch cuts the supply itself
}

static bool switch_off(void)
{
	return false;	// the volume knob's switch cuts the supply itself: the MCU never sees an off request
}

static volume_pot_t pot;
static const volume_pot_cal_t pot_cal = VOL_POT_CAL;

static int8_t volume(void)
{
	return volume_pot_percent(&pot, &pot_cal, mcu_adc_read(VOL_ADC_CH));
}

static void led(uint8_t which, bool on)
{
	uint16_t m = led_pe_mask(which);
	if (m != 0) {
		mcu_pin_write(GPIOE, m, on);
	}
}

const hal_power_t djmd5_power = {
	.init = init,
	.latch = latch,
	.volume = volume,
	.switch_off = switch_off,
	.led = led,
};
