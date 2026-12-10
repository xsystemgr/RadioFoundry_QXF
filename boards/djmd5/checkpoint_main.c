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

void gd32_clock_init(void);  // platform/gd32f30x/clock.c
void gd32_time_init(void);   // platform/gd32f30x/time.c

// ---------------------------------------------------------------------------
// Direct register access — no HAL, no board, no FreeRTOS dependency
// Use gd32_reg() from platform.h to form register pointers from base+offset.
// ---------------------------------------------------------------------------
#define CP_RCC_APB2ENR  (*gd32_reg(GD32_RCC,    RCC_APB2ENR))
#define CP_GPIOE_CRL    (*gd32_reg(GD32_GPIO_E,  GPIO_CRL))
#define CP_GPIOE_BSRR   (*gd32_reg(GD32_GPIO_E,  GPIO_BSRR))
#define CP_GPIOE_BRR    (*gd32_reg(GD32_GPIO_E,  GPIO_BRR))

// FWDGT (free watchdog) — feed key 0xAAAA reloads the counter.
// If the bootloader started the watchdog before jumping to us we must
// keep feeding it; without this the radio resets every ~5 s.
#define CP_FWDGT_CTL    (*(volatile uint32_t *)(GD32_FWDGT + 0x00u))
#define CP_FWDGT_FEED   0xAAAAu

static void cp_wdt_feed(void) { CP_FWDGT_CTL = CP_FWDGT_FEED; }

#define PE3_LATCH_BIT   (1u << 3)   // power latch — keep HIGH
#define PE4_LED_BIT     (1u << 4)   // red LED — blink this

static void cp_led_on(void)  { CP_GPIOE_BSRR = PE4_LED_BIT; }
static void cp_led_off(void) { CP_GPIOE_BRR  = PE4_LED_BIT; }

// Pure SysTick spin-wait — no SystemCoreClock dependency after HSI fallback.
// At 120 MHz: 120 cycles/us; at 8 MHz (HSI fallback): 8 cycles/us.
// We use a fixed cycle count loop instead, so it works at any clock speed.
static void cp_delay(volatile uint32_t n)
{
    while (n--) { __asm volatile("nop"); }
}

// ~200 ms at 120 MHz (24M nops). Slower at 8 MHz but still visible.
#define BLINK_HALF      24000000u
#define PAUSE_LONG      120000000u

static void blink_n(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        cp_wdt_feed();
        cp_led_on();  cp_delay(BLINK_HALF);
        cp_wdt_feed();
        cp_led_off(); cp_delay(BLINK_HALF);
    }
    // Feed watchdog during the long pause too (every ~200 ms worth of nops)
    for (unsigned j = 0; j < 10u; j++) {
        cp_wdt_feed();
        cp_delay(BLINK_HALF);
    }
}

// ---------------------------------------------------------------------------
// main — replaces platform/gd32f30x/main.c when DJMD5_CHECKPOINT=1
// Pure bare-metal: no FreeRTOS, no board HAL, no crash handler dependency.
// Goal: confirm the red LED blinks at all, before adding any complexity.
//
// Checkpoint codes (count the red LED blinks, 2 s pause between codes):
//   1 blink (repeating) — clocks up, GPIOE configured, power latch held
//   The firmware loops forever blinking 1, confirming:
//     - bootloader jumped to our app
//     - gd32_clock_init succeeded (120 MHz PLL)
//     - GPIOE APB2 clock enabled
//     - PE3 (power latch) stays HIGH → radio stays on
//     - PE4 (red LED) toggling correctly
// ---------------------------------------------------------------------------
// APB2ENR enable bits — same set as lcd_colortest.c hw_init() uses
#define CP_EN_AFIO   (1u << 0)   // AFIO
#define CP_EN_GPIOB  (1u << 3)   // GPIOB
#define CP_EN_GPIOE  RCC_APB2ENR_IOPEEN   // GPIOE (bit 6)

int main(void)
{
    // 1. Clocks: HSE → PLL → 120 MHz (already called in Reset_Handler;
    //    calling again is harmless — same as colortest_main.c).
    gd32_clock_init();
    gd32_time_init();   // arms SysTick for gd32_delay_ms (not used here, harmless)

    // 2. Enable AFIO + GPIOB + GPIOE APB2 clocks — identical to colortest hw_init().
    //    AFIO must be clocked before any EXTI/remap; GPIOB clocked to avoid bus errors
    //    if the bootloader left GPIOB peripherals configured.
    CP_RCC_APB2ENR |= CP_EN_AFIO | CP_EN_GPIOB | CP_EN_GPIOE;

    // 3. Configure PE3 (power latch) and PE4 (red LED) as push-pull outputs 50 MHz.
    //    CRL bits: each pin uses 4 bits; pin 3 → bits [15:12], pin 4 → bits [19:16].
    //    Mode=11 (50 MHz out), CNF=00 (push-pull) → nibble = 0x3.
    uint32_t crl = CP_GPIOE_CRL;
    crl &= ~((0xFu << 12) | (0xFu << 16));   // clear PE3, PE4 fields
    crl |=  ((0x3u << 12) | (0x3u << 16));   // PE3=out PP 50MHz, PE4=out PP 50MHz
    CP_GPIOE_CRL = crl;

    // 4. Assert power latch (PE3 HIGH) so the radio stays on.
    CP_GPIOE_BSRR = PE3_LATCH_BIT;

    // 5. LED off to start.
    CP_GPIOE_BRR = PE4_LED_BIT;

    // 6. Loop forever: blink 1 × (200 ms on, 200 ms off) then 2 s pause.
    for (;;) {
        blink_n(1);
    }
}

// No FreeRTOS hooks or crash handlers needed — bare-metal only.
// The linker will pull in the platform crash/fault handlers from
// crash_gd32f303.c if CONFIG_CRASH_LOG is set, which is fine.

#endif // DJMD5_CHECKPOINT
