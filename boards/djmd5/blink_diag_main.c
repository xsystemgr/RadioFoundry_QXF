// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// Minimal bare-metal LED blink for the DJ-MD5 — same pattern as the
// colortest that works: no FreeRTOS, no board.c, no app.
//
// Build:  make BOARD=djmd5 DJMD5_BLINK=1 BUILD=build/djmd5-blink
//
// Expected: PE3 HIGH (power latch), PE5 LOW (green off),
//           PE4 blinks red ~1 Hz forever.
//
// If red blinks → startup/clock/main all work, problem is in the app.
// If only green → binary did not flash, or startup crashes before main.

#ifdef DJMD5_BLINK

#include "platform.h"

void gd32_clock_init(void);  // platform/gd32f30x/clock.c

static void delay_loop(volatile uint32_t count)
{
    while (count--) {}
}

int main(void)
{
    // 1. Clock init (same call the colortest makes)
    gd32_clock_init();

    // 2. Enable GPIOE clock (APB2ENR bit 6 = IOPEEN)
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);
    *apb2enr |= (1u << 6);
    (void)*apb2enr;

    // 3. PE3, PE4, PE5 → push-pull output 50 MHz
    volatile uint32_t *crl = (volatile uint32_t *)(GD32_GPIO_E + GPIO_CRL);
    uint32_t v = *crl;
    v &= ~(0xFFFu << 12);       // clear pins 3,4,5
    v |=  (0x333u << 12);       // 0x3 = 50 MHz push-pull
    *crl = v;

    // 4. PE3 HIGH (power latch), PE5 LOW (green off)
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 3);
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 5) << 16;

    // 5. Blink PE4 (red) forever ~1 Hz
    // 120 MHz, ~4 cycles/iteration → 15M ≈ 500 ms
    for (;;) {
        *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 4);
        delay_loop(15000000u);
        *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 4) << 16;
        delay_loop(15000000u);
    }
}

#endif /* DJMD5_BLINK */
