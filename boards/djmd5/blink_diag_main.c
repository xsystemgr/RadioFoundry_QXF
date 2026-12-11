// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// DJ-MD5 blink-diagnostic: no FreeRTOS, no UART, no peripherals.
// Blinks the red LED (PE4) to show which boot step was reached.
// Flash count meaning (separated by 2 s pause):
//   1 blink  = main() reached (after startup + FPU + clock)
//   2 blinks = board_rf_safe + power latch done
//   3 blinks = gd32_clock_init done (120 MHz)
//   4 blinks = gd32_time_init done
//   5 blinks = board_early_init done
//   6 blinks = app_start returned (scheduler not yet called)
//   FAST continuous = vTaskStartScheduler returned (heap too small)
//   SLOW continuous (~1 Hz) = scheduler running (tick hook)
//
// Build:  make BOARD=djmd5 DJMD5_BLINK=1 BUILD=build/djmd5-blink
// Output: build/djmd5-blink/rfoundry_djmd5.bin
//
// This file is a bringup tool and is never committed to the main branch.
#include "platform.h"
#include "hal_watchdog.h"
#include "board.h"

// ---------------------------------------------------------------------------
// Bare-metal helpers — no hal_time (DWT may not be initialised yet)
// ---------------------------------------------------------------------------

// Busy-wait using DWT cycle counter if available, else a counting loop.
// At 120 MHz, 120000 cycles = 1 ms.  Before clock_init we are at ~8 MHz HSI
// so delays are ~15× longer — that is fine for diagnostics.
static void delay_ms(uint32_t ms)
{
    // DWT->CYCCNT at 0xE0001004; DWT->CTRL at 0xE0001000
    volatile uint32_t *dwt_ctrl  = (volatile uint32_t *)0xE0001000u;
    volatile uint32_t *dwt_cyccnt = (volatile uint32_t *)0xE0001004u;

    if (*dwt_ctrl & 1u) {
        // DWT enabled — use cycle counter
        // GD32_CORE_HZ defined in platform.h as 120000000
        uint32_t cycles = ms * (GD32_CORE_HZ / 1000u);
        uint32_t start  = *dwt_cyccnt;
        while ((*dwt_cyccnt - start) < cycles) {}
    } else {
        // Fallback counting loop — calibrated for 8 MHz HSI
        for (volatile uint32_t i = ms * 2000u; i; i--) {}
    }
}

// PE4 write via BSRR/BRR (no GPIO clock needed if already set up by power_latch init)
static void led_on(void)
{
    // GPIOE BSRR: set bit 4
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 4);
}

static void led_off(void)
{
    // GPIOE BRR: clear bit 4
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR)) = (1u << 4);
}

// Set PE3/PE4/PE5 as push-pull outputs and enable GPIOE APB2 clock.
// Mirrors djmd5_power_init() without calling it (avoids RAM dependency before .bss).
static void gpio_init_leds(void)
{
    // APB2ENR: bit 6 = IOPEEN
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);
    *apb2enr |= (1u << 6);   // IOPEEN
    (void)*apb2enr;           // read-back for clock enable propagation

    // GPIOE CRL: pins 3,4,5 → output push-pull 50 MHz (CNF=00, MODE=11)
    // CRL covers pins 0-7: each pin uses 4 bits [4n+3:4n] = CNF[1:0]:MODE[1:0]
    // Pin 3 → bits [15:12], Pin 4 → bits [19:16], Pin 5 → bits [23:20]
    volatile uint32_t *crl = (volatile uint32_t *)(GD32_GPIO_E + GPIO_CRL);
    uint32_t v = *crl;
    v &= ~(0xFFFu << 12);
    v |=  (0x333u << 12);   // 0x3 per pin = MODE=11 (50MHz output), CNF=00 (push-pull)
    *crl = v;

    // PE3 HIGH (power latch — keep radio on), PE4/PE5 LOW (LEDs off)
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR)) = (1u << 3);
    *((volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR))  = (1u << 4) | (1u << 5);
}

// Blink PE4 n times with 150 ms on / 150 ms off, then pause 2 s
static void blink(uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        led_on();
        delay_ms(150);
        led_off();
        delay_ms(150);
    }
    delay_ms(2000);
}

// ---------------------------------------------------------------------------
// Diagnostic main — replaces platform/gd32f30x/main.c
// ---------------------------------------------------------------------------
int main(void)
{
    // Step 0: GPIO and power latch (register-only, no RAM)
    gpio_init_leds();

    // CHECKPOINT 1: main() reached
    blink(1);

#if CONFIG_WATCHDOG
    hal_watchdog_start();
#endif

    board_rf_safe();

    // CHECKPOINT 2: board_rf_safe done
    blink(2);

    gd32_clock_init();

    // CHECKPOINT 3: clock init done (now at 120 MHz)
    blink(3);

    gd32_time_init();

    // CHECKPOINT 4: time init done
    blink(4);

    board_early_init();

    // CHECKPOINT 5: board_early_init done
    blink(5);

#if CONFIG_WATCHDOG
    hal_watchdog_feed();
#endif

    app_start();        // creates FreeRTOS tasks

    // CHECKPOINT 6: app_start returned (before scheduler)
    blink(6);

#if CONFIG_WATCHDOG
    hal_watchdog_feed();
#endif

    vTaskStartScheduler();

    // If we reach here: scheduler returned — heap too small to create idle task
    // Flash very fast (10 Hz) to indicate this specific failure
    for (;;) {
#if CONFIG_WATCHDOG
        hal_watchdog_feed();
#endif
        led_on();
        delay_ms(50);
        led_off();
        delay_ms(50);
    }
}
