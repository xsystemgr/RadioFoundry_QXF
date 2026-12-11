// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x entry: clock init, board early init, then the core application under FreeRTOS.
#include "config.h"
#include "platform.h"
#include "board.h"
#include "hal_time.h"
#include "hal_watchdog.h"
#include "FreeRTOS.h"
#include "task.h"

void app_start(void);   // core/app: creates the tasks

// Debug UART helper: print only when CONFIG_DEBUG_UART is on so there
// is no code size penalty in production builds (CONFIG_DEBUG_UART=0).
#if CONFIG_DEBUG_UART
#define DBG(s)  gd32_uart_debug_puts(s)
#else
#define DBG(s)  do {} while (0)
#endif

int main(void)
{
    board_rf_safe();    // transmitter off before anything that could hang (docs/spec/crash-log.md 8)

#if CONFIG_DEBUG_UART
    // UART must come up first so we can log every step that follows.
    // gd32_uart_debug_init() enables the GPIOA and USART1 APB2 clocks itself,
    // so it is safe to call before gd32_clock_init().  At this point we may
    // still be on HSI (8 MHz) if the bootloader left us there; the baud rate
    // will be off until gd32_clock_init() runs, but the \n gives the terminal
    // a chance to resync and the next messages will be clean.
    gd32_uart_debug_init();
    DBG("\n\n--- RadioFoundry djmd5 boot ---\n");
    DBG("main: board_rf_safe done\n");
#endif

#if CONFIG_WATCHDOG
    hal_watchdog_start();
    DBG("main: watchdog started\n");
#endif

    // Set priority grouping before any NVIC configuration.  With 4 implemented
    // priority bits on the Cortex-M4, grouping 3 gives 4 bits of preemption and
    // 0 sub-priority bits — the layout FreeRTOS port_cm4f expects.
    // Direct SCB->AIRCR write (CMSIS NVIC_SetPriorityGrouping equivalent)
    // because the QXF tree has no device header for core_cm4.h yet.
    {
        volatile uint32_t *aircr = (volatile uint32_t *)0xE000ED0Cu;
        uint32_t val = *aircr;
        val &= ~(0xFFFFu << 16 | 7u << 8);   // clear VECTKEY + PRIGROUP
        val |=  (0x05FAu << 16 | 3u << 8);    // write key + group 3
        *aircr = val;
    }

    gd32_clock_init();  // platform/gd32f30x/clock.c: HSE × PLL → 120 MHz
    DBG("main: clock 120 MHz\n");

    gd32_time_init();   // start DWT cycle counter for hal_millis
    DBG("main: time_init\n");

    board_early_init(); // board power latch, GPIO defaults, LEDs off
    DBG("main: board_early_init done\n");

    gd32_time_init();   // restart DWT after clock settled
    DBG("main: time_init (2)\n");

#if CONFIG_WATCHDOG
    hal_watchdog_feed();
    DBG("main: watchdog fed\n");
#endif

    DBG("main: calling app_start\n");
    app_start();
    DBG("main: app_start returned\n");

#if CONFIG_WATCHDOG
    hal_watchdog_feed();
#endif

    DBG("main: starting scheduler\n");
    vTaskStartScheduler();
    // Should never return; if it does, the heap was too small to create the idle task.
    DBG("main: scheduler returned! heap exhausted?\n");
    for (;;) {}
}

#if !CONFIG_CRASH_LOG
void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
    (void)task; (void)name;
    __asm volatile("cpsid i");
    board_rf_safe();
    for (;;) {}
}

void vApplicationMallocFailedHook(void)
{
    __asm volatile("cpsid i");
    board_rf_safe();
    for (;;) {}
}

void HardFault_Handler(void)
{
    __asm volatile("cpsid i");
    board_rf_safe();
    for (;;) {}
}

void NMI_Handler(void) __attribute__((alias("HardFault_Handler")));
#endif
