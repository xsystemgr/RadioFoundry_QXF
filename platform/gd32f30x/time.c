// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x: DWT cycle counter millisecond clock + SysTick spin delay.
// hal_millis/hal_micros/hal_delay_ms/hal_delay_us — the same interface as the STM32F4 platform.
// gd32_delay_us/gd32_delay_ms — SysTick spin, works before DWT is enabled (early boot / SCT3258 boot).
#include "platform.h"
#include "hal_time.h"
#include "FreeRTOS.h"
#include "task.h"

// ---------------------------------------------------------------------------
// DWT-based millisecond clock (gd32_time_init must be called from main)
// ---------------------------------------------------------------------------
static uint64_t cycles_base;
static uint32_t last_cyc;

void gd32_time_init(void)
{
    // Enable DWT and cycle counter (Cortex-M4 standard)
    volatile uint32_t *demcr = (volatile uint32_t *)0xE000EDFCu;
    volatile uint32_t *cyccnt = (volatile uint32_t *)0xE0001004u;
    volatile uint32_t *ctrl   = (volatile uint32_t *)0xE0001000u;
    *demcr |= (1u << 24);   // TRCENA
    *cyccnt = 0;
    *ctrl  |= 1u;            // CYCCNTENA
    last_cyc = 0;
    cycles_base = 0;
}

static uint64_t cycles_now(void)
{
    uint32_t primask;
    __asm volatile("mrs %0, primask" : "=r"(primask));
    __asm volatile("cpsid i");
    volatile uint32_t *cyccnt = (volatile uint32_t *)0xE0001004u;
    uint32_t now = *cyccnt;
    cycles_base += (uint32_t)(now - last_cyc);
    last_cyc = now;
    uint64_t c = cycles_base;
    __asm volatile("msr primask, %0" : : "r"(primask));
    return c;
}

uint32_t hal_millis(void)
{
    return (uint32_t)(cycles_now() / (SystemCoreClock / 1000u));
}

uint32_t hal_micros(void)
{
    return (uint32_t)(cycles_now() / (SystemCoreClock / 1000000u));
}

void hal_delay_us(uint32_t us)
{
    uint64_t end = cycles_now() + (uint64_t)us * (SystemCoreClock / 1000000u);
    while (cycles_now() < end) {}
}

void hal_delay_ms(uint32_t ms)
{
    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
        vTaskDelay(pdMS_TO_TICKS(ms));
    } else {
        hal_delay_us(ms * 1000u);
    }
}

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

// The tick interrupt: the hang check first (crash-log.md 1.1), here rather
// than in the tick hook, which xTaskResumeAll also calls from a task for ticks
// that came while the scheduler was suspended; the check needs the interrupted
// task's frame on the PSP.
#if CONFIG_WATCHDOG && CONFIG_CRASH_LOG
#include "app/watchdog.h"
#endif
void xPortSysTickHandler(void);
void SysTick_Handler(void);
void SysTick_Handler(void)
{
#if CONFIG_WATCHDOG && CONFIG_CRASH_LOG
    watchdog_tick();
#endif
    xPortSysTickHandler();
}
