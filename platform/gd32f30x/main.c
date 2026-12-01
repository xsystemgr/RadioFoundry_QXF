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

int main(void)
{
    board_rf_safe();    // transmitter off before anything that could hang (docs/spec/crash-log.md 8)
#if CONFIG_WATCHDOG
    hal_watchdog_start();
#endif
    gd32_clock_init();  // platform/gd32f30x/clock.c: HSE × PLL → 120 MHz
    gd32_time_init();   // start DWT cycle counter for hal_millis
    board_early_init(); // board power latch, GPIO defaults, LEDs off
    gd32_time_init();   // restart after clock change
#if CONFIG_WATCHDOG
    hal_watchdog_feed();
#endif
    app_start();
#if CONFIG_WATCHDOG
    hal_watchdog_feed();
#endif
    vTaskStartScheduler();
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
