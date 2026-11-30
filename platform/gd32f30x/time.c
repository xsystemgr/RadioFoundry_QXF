// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x: SysTick-based delay (spin). Used only before FreeRTOS starts and in the SCT3258 boot sequence.
// FreeRTOS vTaskDelay / HAL_Delay replace these in normal task context.
#include "platform.h"

// SysTick registers (Cortex-M4 standard)
#define SYST_CSR    (*(volatile uint32_t *)0xE000E010u)
#define SYST_RVR    (*(volatile uint32_t *)0xE000E014u)
#define SYST_CVR    (*(volatile uint32_t *)0xE000E018u)
#define SYST_CALIB  (*(volatile uint32_t *)0xE000E01Cu)
#define SYST_CSR_EN     (1u << 0)
#define SYST_CSR_CLKSRC (1u << 2)   // 1 = processor clock
#define SYST_CSR_COUNTFLAG (1u << 16)

// Burn ns cycles with SysTick running at SystemCoreClock.
// gd32_delay_us: busy-wait; not FreeRTOS-aware. Keep calls < 1 ms.
void gd32_delay_us(uint32_t us)
{
    // 1 us at 120 MHz = 120 cycles.  SysTick counts down from RVR to 0.
    uint32_t ticks = (SystemCoreClock / 1000000u) * us;
    // Cap to 24-bit (SysTick max reload)
    if (ticks > 0xFFFFFFu) ticks = 0xFFFFFFu;
    SYST_RVR = ticks - 1u;
    SYST_CVR = 0u;              // clear current value and COUNTFLAG
    SYST_CSR = SYST_CSR_EN | SYST_CSR_CLKSRC;
    while (!(SYST_CSR & SYST_CSR_COUNTFLAG));
    SYST_CSR = 0u;
}

void gd32_delay_ms(uint32_t ms)
{
    while (ms--)
        gd32_delay_us(1000u);
}
