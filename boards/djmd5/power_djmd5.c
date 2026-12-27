// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 power: the LED (leds.h) and the power switch. Unlike the family's other handheld this radio holds
// itself on: PC3 high keeps the supply and letting go switches it off, with PA0 high the switch asking for that (the
// stock V1.13e analysis). The volume knob is the pot on PC2 (volume.h). The battery is PC1, ADC channel 11, divider
// 4:1 by the same analysis, not wired up here yet: CAP_NO_BATTERY until it is read on the radio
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
	// PC0 is sampled by the stock firmware with no identified use: in analog mode so the diagnostics page can
	// look for the receiver's demodulated audio on it, which is the tap every software mode on this radio needs
	mcu_pin_analog(GPIOC, MCU_PIN(0));
	mcu_pin_in(PIN_POWER_KEY, MCU_PULL_NONE);	// the switch's own line, read every pass (switch_off)
	mcu_adc_init();
}

static void latch(bool on)
{
	mcu_pin_write(PIN_POWER_HOLD, on);	// board_early_init raised it; letting go switches the radio off
}

static bool switch_off(void)
{
	return mcu_pin_read(PIN_POWER_KEY);	// PA0 high is the switch asking to shut down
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
