// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5: board descriptor, IO init, key map.
// MCU: GD32F303 (Cortex-M4, 120 MHz). Baseband: SCT3258 (HPI parallel bus).
// RF front-end: TBD (verify from hardware). Display: TBD (small LCD, verify from hardware).
//
// Pin assignments are PLACEHOLDERS — see pins.h and docs/spec/hardware-djmd5.md.
// The SCT3258 bootloader blob is NOT included in this repository (Wuxi Sicomm IP).
// See docs/dev/djmd5-bringup.md for the SCT3258 firmware sourcing procedure.
#include "djmd5.h"
#include "pins.h"
#include "platform.h"
#include "config.h"
#include "modem/sct3258/sct3258.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

// ---------------------------------------------------------------------------
// FreeRTOS application-allocated heap (configAPPLICATION_ALLOCATED_HEAP=1)
// Placed in .noinit so heap_4's block list survives a software reset unharmed.
// ---------------------------------------------------------------------------
uint8_t ucHeap[configTOTAL_HEAP_SIZE]
    __attribute__((section(".noinit"), aligned(8)));

// ---------------------------------------------------------------------------
// FreeRTOS application hooks
// ---------------------------------------------------------------------------
// Heartbeat LED: blink the red LED at ~1 Hz to confirm the RTOS tick is running.
// Runs from the tick ISR (every configTICK_RATE_HZ ms) — keep it short.
// Remove this once UI responsiveness is confirmed from hardware testing.
void vApplicationTickHook(void)
{
    static volatile uint32_t tick_count;
    tick_count++;
    // Toggle at half the tick rate / configTICK_RATE_HZ to get ~1 Hz blink
    // configTICK_RATE_HZ is typically 1000 (1 ms ticks); 500 ticks = 0.5 s half-period
    if ((tick_count & 511u) == 0u) {
        // Read PE4 state from GPIOE_IDR and toggle — avoids race with djmd5_led()
        volatile uint32_t *bsrr = (volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR);
        volatile uint32_t *idr  = (volatile uint32_t *)(GD32_GPIO_E + GPIO_IDR);
        uint32_t pe4 = (1u << 4);
        if (*idr & pe4) {
            *bsrr = pe4 << 16;   // BRR — clear (LED off)
        } else {
            *bsrr = pe4;         // BSRR — set (LED on)
        }
    }
}

// ---------------------------------------------------------------------------
// Band plan — DJ-MD5 is a VHF/UHF DMR handheld (136-174 / 400-480 MHz)
// ---------------------------------------------------------------------------
static const band_t bands[] = {
    { 136000000, 174000000, true  },
    { 400000000, 480000000, true  },
#if CONFIG_AM_RX
    { 108000000, 136000000, false },    // airband RX-only (non-negotiable)
#endif
};

// ---------------------------------------------------------------------------
// Power levels (placeholder — calibrate from DJ-MD5 service data)
// ---------------------------------------------------------------------------
static const char *const power_names[] = { "L", "M", "H" };

// ---------------------------------------------------------------------------
// Key map — DJ-MD5 key set confirmed from hardware: PTT, UP, DOWN, GREEN,
// RED, SK1 (top side key), SK2 (lower side key).
// A numeric keypad is not confirmed; expand this table when hardware analysis
// identifies additional keys (see docs/spec/hardware-djmd5.md).
// ---------------------------------------------------------------------------
static const keymap_entry_t keymap[] = {
    { KEY_GREEN,  ACT_SELECT,   ACT_SELECT,   false, false, 0 },
    { KEY_RED,    ACT_BACK,     ACT_BACK,     false, false, 0 },
    { KEY_UP,     ACT_NAV_UP,   ACT_NAV_UP,   false, true,  0 },
    { KEY_DOWN,   ACT_NAV_DOWN, ACT_NAV_DOWN, false, true,  0 },
    { KEY_SK1,    ACT_MONITOR,  ACT_MONITOR,  true,  false, 0 },
    { KEY_SK2,    ACT_AB,       ACT_USER_2,   false, false, 0 },
    { KEY_PTT,    ACT_PTT,      ACT_PTT,      true,  false, 0 },
};

static const uint8_t side_keys[]        = { KEY_SK1, KEY_SK2 };
static const char *const side_key_names[] = { "SK1", "SK2" };

// ---------------------------------------------------------------------------
// Board descriptor
// ---------------------------------------------------------------------------
const board_t board = {
    .name            = "Alinco DJ-MD5",
    // CAP_NO_BATTERY not set: the DJ-MD5 is a handheld with a Li-ion pack.
    // battery_mv/battery_pct are NULL until the ADC channel is identified from
    // hardware analysis; the UI will show no battery bar until then.
    .caps            = CAP_KEYPAD |
                       (CONFIG_DMR   ? CAP_DMR   : 0) |
                       (CONFIG_AM_RX ? CAP_AM_RX  : 0),
    .bands           = bands,
    .band_count      = sizeof(bands) / sizeof(bands[0]),
    .power_count     = sizeof(power_names) / sizeof(power_names[0]),
    .power_names     = power_names,
    .power_default   = 1,       // medium
    .display         = &djmd5_display,
    .input           = &djmd5_input,
    .keymap          = keymap,
    .keymap_len      = sizeof(keymap) / sizeof(keymap[0]),
    .side_keys       = side_keys,
    .side_key_names  = side_key_names,
    .side_key_count  = sizeof(side_keys),
    .radio           = &djmd5_radio,
    .power           = &djmd5_power,
};

// ---------------------------------------------------------------------------
// RF-safe: deassert the PA and mute the speaker before anything can hang.
// Called from main() before any other init and from the fault handler.
// Must work with no peripheral clocks set up yet (GPIO writes are idempotent).
// ---------------------------------------------------------------------------
void board_rf_safe(void)
{
    // PA deassert — deassert VHF and UHF PA enables (active HIGH) and speaker amp
    gd32_pin_output(GD32_GPIO_C, PIN_VHF_PA     & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_VHF_PA     & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_UHF_PA     & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_UHF_PA     & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_SPK_AMP_EN & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_SPK_AMP_EN & 0xF, false);
}

// Called from the Reset_Handler before .bss/.data are set up — register writes only, no RAM access.
// Sets the transmitter-safe pin levels so the PA cannot fire even during a crash-restart loop.
void board_reset_early(void)
{
    board_rf_safe();
}

void board_early_init(void)
{
    djmd5_power_init();
}

// Called from the startup task after the RTOS scheduler is running and storage
// is available. Finish any subsystem init that requires tasks or heap.
void board_init(void)
{
    // TODO: storage init, GPS, bcast FM, SCT3258 power-on
}

// ---------------------------------------------------------------------------
// Power and LED helpers
// ---------------------------------------------------------------------------
void djmd5_power_init(void)
{
    // Enable GPIO clocks (APB2: GPIOA, GPIOB, GPIOC, GPIOE + AFIO).
    // GPIOE: power latch (PE3), red LED (PE4), PE5 (unknown), display data bus (PE7-PE14).
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);
    *apb2enr |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
                RCC_APB2ENR_IOPCEN | RCC_APB2ENR_IOPEEN | RCC_APB2ENR_AFIOEN;

    // Hold power latch so the radio stays on when the user releases the power key.
    // PE3 confirmed from stock binary: 5th init call at 0x08057ec4 sets PE3 HIGH via BSRR.
    gd32_pin_output(GD32_GPIO_E, PIN_POWER_LATCH & 0xF);
    gd32_pin_write(GD32_GPIO_E,  PIN_POWER_LATCH & 0xF, true);

    // Red LED off (PE4, confirmed boot = LOW from stock binary).
    gd32_pin_output(GD32_GPIO_E, PIN_LED_RED & 0xF);
    gd32_pin_write(GD32_GPIO_E,  PIN_LED_RED & 0xF, false);

    // PE5: role unconfirmed (green LED or buzzer).  Drive LOW so it does not
    // contribute to the LED color and confuse heartbeat diagnostics.
    // Once PE5's role is confirmed this line moves to the right subsystem.
    gd32_pin_output(GD32_GPIO_E, 5u);
    gd32_pin_write(GD32_GPIO_E,  5u, false);
}

void djmd5_led(bool green, bool red)
{
    // Red LED on PE4 (confirmed).  Green LED TBD — not yet located in stock binary;
    // suppress the green argument until the pin is identified.
    (void)green;
    gd32_pin_write(GD32_GPIO_E, PIN_LED_RED & 0xF, red);
}

// ---------------------------------------------------------------------------
// SCT3258 power-on sequence
// ---------------------------------------------------------------------------
bool djmd5_sct_poweron(const uint8_t *bootloader)
{
    // 1. Hold SCT3258 in reset
    gd32_pin_output(GD32_GPIO_B, PIN_SCT_RESET & 0xF);
    gd32_pin_write(GD32_GPIO_B,  PIN_SCT_RESET & 0xF, false);     // assert reset (active LOW)

    // 2. Power on SCT3258
    gd32_pin_output(GD32_GPIO_B, PIN_SCT_PWR & 0xF);
    gd32_pin_write(GD32_GPIO_B,  PIN_SCT_PWR & 0xF, true);
    gd32_delay_ms(10);

    // 3. Release reset — the SCT3258 starts sampling PIO1 (HPI mode select) on the rising edge
    gd32_pin_write(GD32_GPIO_B, PIN_SCT_RESET & 0xF, true);
    gd32_delay_ms(5);     // give the chip time to begin its boot sequence

    // 4. Download bootloader + wait for banner (sct3258_boot polls HOBIB for 500 ms)
    // The sct3258_t object is owned by radio_djmd5.c (the radio driver); we receive it here
    // as an extern.  This avoids duplicating the object between board.c and radio_djmd5.c.
    extern sct3258_t g_sct;
    return sct3258_boot(&g_sct, bootloader, 500);
}
