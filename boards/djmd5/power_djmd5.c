// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 power management: latch, power key, LEDs.
//
// PE3 = power latch (active HIGH, confirmed from stock binary 5th init at 0x08057ec4)
// PE4 = red LED (active HIGH, confirmed boot = LOW)
// PE5 = unknown (buzzer? green LED?) — left as input until identified
//
// Power key: pin PLACEHOLDER (PC15 assumed; verify by continuity or stock binary).
// Until confirmed, switch_on() returns true unconditionally so the radio
// stays on and the UI reaches the home screen. Update PIN_POWER_KEY in pins.h
// and remove the DJMD5_POWER_KEY_PLACEHOLDER guard once the pin is verified.
//
// Battery ADC: not yet wired (ADC channel TBD from hardware analysis).
// battery_mv and battery_pct are NULL; the UI shows no battery indicator.
#include "djmd5.h"
#include "pins.h"
#include "platform.h"

// ---------------------------------------------------------------------------
// Power latch (PE3, confirmed)
// ---------------------------------------------------------------------------
static void latch(bool on)
{
    gd32_pin_write(GD32_GPIO_E, PIN_POWER_LATCH & 0xFu, on);
}

// ---------------------------------------------------------------------------
// Power key (placeholder — PIN_POWER_KEY not yet confirmed on hardware)
// Returns true (keep radio on) unconditionally until the pin is verified.
// Once confirmed: read the GPIO and return !pressed (active LOW key).
// ---------------------------------------------------------------------------
static bool switch_on(void)
{
#ifdef DJMD5_POWER_KEY_PLACEHOLDER
    // Placeholder: always "on" — the user can still power off via the menu.
    // Replace with a real GPIO read once PIN_POWER_KEY is confirmed in pins.h.
    return true;
#else
    return gd32_pin_read(GD32_GPIO_C, PIN_POWER_KEY & 0xFu);  // HIGH = not pressed
#endif
}

// ---------------------------------------------------------------------------
// Volume: no hardware knob; the MCU does not read volume.
// ---------------------------------------------------------------------------
static int8_t volume(void)
{
    return -1;
}

// ---------------------------------------------------------------------------
// Status LEDs
// Red LED on PE4 (confirmed).  Green LED TBD — PE5 role unknown; ignored.
// ---------------------------------------------------------------------------
static void led(uint8_t which, bool on)
{
    if (which == LED_RED) {
        gd32_pin_write(GD32_GPIO_E, PIN_LED_RED & 0xFu, on);
    }
    // LED_GREEN: suppressed until PE5 role is confirmed
}

// ---------------------------------------------------------------------------
// HAL export
// ---------------------------------------------------------------------------
const hal_power_t djmd5_power = {
    .init       = NULL,         // power latch already asserted in djmd5_power_init() (board_early_init)
    .latch      = latch,
    .switch_on  = switch_on,
    .volume     = volume,
    .led        = led,
    // No battery ADC yet; no vibrate motor; no supply_mv (not a mobile)
    .battery_mv  = NULL,
    .battery_pct = NULL,
    .mic_level   = NULL,
    .vibrate     = NULL,
    .supply_mv   = NULL,
};
