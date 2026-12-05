// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// Minimal bare-metal entry point for the DJ-MD5 LCD color test.
// Replaces the normal application main() when DJMD5_COLORTEST is defined.
//
// No FreeRTOS, no SCT3258, no RF.
// Clock is brought up to 120 MHz (HSE × PLL) so that gd32_delay_ms()
// SysTick ticks match SystemCoreClock. Without this the delays run 15×
// too fast (8 MHz HSI vs 120 MHz assumed), leaving the ST7735S in an
// undefined state after reset.
// The normal main() is excluded by the build system when DJMD5_COLORTEST=1.

#ifdef DJMD5_COLORTEST

#include "platform.h"

void gd32_clock_init(void);         // platform/gd32f30x/clock.c
void djmd5_lcd_colortest(void);     // implemented in lcd_colortest.c

// Vector table in platform startup sets the reset handler to main().
// This is the whole application for the color test image.
int main(void)
{
    gd32_clock_init();              // HSE × PLL → 120 MHz; sets SystemCoreClock
    djmd5_lcd_colortest();
    // never returns
    for (;;) {}
}

#endif /* DJMD5_COLORTEST */
