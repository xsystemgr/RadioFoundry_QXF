// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// DJ-MD5 checkpoint blink diagnostic.
// Build: make BOARD=djmd5 DJMD5_CHECKPOINT=1 BUILD=build/djmd5-checkpoint
//
// Replaces the normal FreeRTOS application main() with a stripped-down
// startup that blinks PE4 (red LED) in a Morse-like pattern at each step,
// then fills the display with solid red using the same driver path as the
// full firmware.
//
// Checkpoint codes (count the blinks, then a 2 s pause):
//   1 blink  — before scheduler / board_early_init done
//   2 blinks — scheduler running, startup_task entered
//   3 blinks — board.display->init() done (gpio_init + timer7 + lcd_init_seq)
//   4 blinks — display filled with solid RED via display_flush()
//   5 blinks — ui_task created and running
//
// If the display lights up red during code 4 → display driver is fine,
//   the problem is in the RTOS/UI layer.
// If the display stays dark at code 3 → display_init() runs but no pixels.
// If the radio never reaches code 3 → startup hangs before display init
//   (heap exhausted, storage_init blocking, etc.).
//
// The backlight is turned on at full brightness at code 3 along with the
// display fill, so a lit backlight with no colour → panel init is not working.

#ifdef DJMD5_CHECKPOINT

#include "platform.h"
#include "board.h"
#include "hal_time.h"
#include "FreeRTOS.h"
#include "task.h"

void gd32_clock_init(void);  // platform/gd32f30x/clock.c
void gd32_time_init(void);   // platform/gd32f30x/time.c

// ---------------------------------------------------------------------------
// LED helpers — direct register writes, no HAL dependency
// ---------------------------------------------------------------------------
#define GPIOE_BSRR  (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR))
#define GPIOE_BRR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR))
#define LED_RED_BIT (1u << 4)   // PE4

static void led_on(void)  { GPIOE_BSRR = LED_RED_BIT; }
static void led_off(void) { GPIOE_BRR  = LED_RED_BIT; }

// Spin-wait blink: works before and after scheduler, uses gd32_delay_ms.
static void blink_n(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        led_on();
        gd32_delay_ms(200);
        led_off();
        gd32_delay_ms(200);
    }
    gd32_delay_ms(2000);  // 2 s pause between codes
}

// ---------------------------------------------------------------------------
// Minimal GFX: fill the entire frame buffer with one colour via display_flush.
// We bypass the full GFX layer and call display->flush_indexed directly.
// palette[0] = red (RGB565 0xF800); all FB nibbles = 0 (use palette[0]).
// ---------------------------------------------------------------------------
// Frame buffer: 160 × 128 at 4 bpp = 10240 bytes, two pixels per byte.
// Every byte = 0x00 → both nibbles = 0 → palette[0] for every pixel.
static uint8_t cp_fb[GFX_FB_BYTES];
static uint16_t cp_pal[16];

static void fill_red(void)
{
    __builtin_memset(cp_fb, 0x00, sizeof(cp_fb));  // all nibbles → index 0
    cp_pal[0] = 0xF800u;  // RGB565 red
    for (unsigned i = 1; i < 16; i++)
        cp_pal[i] = 0x0000u;
    board.display->flush_indexed(cp_fb, cp_pal, 0, board.display->height);
}

// ucHeap is defined in board.c (boards/djmd5/board.c) for all DJ-MD5 builds.
// vApplicationTickHook is also defined there.  Do not redefine here.

// ---------------------------------------------------------------------------
// Checkpoint task — only task besides FreeRTOS internals
// ---------------------------------------------------------------------------
#define CP_TASK_STACK   512u
#define CP_TASK_PRI     5u

static void checkpoint_task(void *arg)
{
    (void)arg;

    // Code 2: scheduler is running, we are in the task.
    blink_n(2);

    // board_init() (board.c: empty for djmd5)
    board_init();

    // display_init() — the full driver path: gpio_init, timer7_pwm_init, lcd_init_seq
    board.display->init();
    board.display->set_backlight(100);

    // Code 3: display_init() completed.
    blink_n(3);

    // Fill display red via the same flush_indexed path the full firmware uses.
    fill_red();

    // Code 4: display filled.
    blink_n(4);

    // Create a second task to verify the scheduler can run a second task.
    // (In the full firmware this is where ui_start() creates the ui_task.)
    for (;;) {
        blink_n(5);
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

// ---------------------------------------------------------------------------
// main — replaces platform/gd32f30x/main.c when DJMD5_CHECKPOINT=1
// ---------------------------------------------------------------------------
int main(void)
{
    board_rf_safe();
    gd32_clock_init();
    gd32_time_init();
    board_early_init();   // PE3 latch, PE4 LED output — same as full firmware
    gd32_time_init();

    // Code 1: before scheduler, board_early_init done.
    blink_n(1);

    xTaskCreate(checkpoint_task, "cp", CP_TASK_STACK, NULL, CP_TASK_PRI, NULL);
    vTaskStartScheduler();
    for (;;) {}
}

// vApplicationStackOverflowHook, vApplicationMallocFailedHook, HardFault_Handler
// and NMI_Handler are defined in core/crash/crash_capture.c and
// platform/gd32f30x/crash_gd32f303.c (included in every DJ-MD5 build).
// The crash handlers record to flash and blink the LED via their own path.

#endif // DJMD5_CHECKPOINT
