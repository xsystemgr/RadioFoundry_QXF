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
#include "semphr.h"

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
// Key map — DJ-MD5 has a full numeric keypad + PTT + 2 side keys.
// Exact key matrix TBD from hardware analysis.
// ---------------------------------------------------------------------------
static const keymap_entry_t keymap[] = {
    { KEY_GREEN,  ACT_SELECT,   ACT_SELECT,   false, false, 0 },
    { KEY_RED,    ACT_BACK,     ACT_BACK,     false, false, 0 },
    { KEY_UP,     ACT_NAV_UP,   ACT_NAV_UP,   false, true,  0 },
    { KEY_DOWN,   ACT_NAV_DOWN, ACT_NAV_DOWN, false, true,  0 },
    { KEY_LEFT,   ACT_NAV_LEFT, ACT_USER_1,   false, true,  0 },
    { KEY_RIGHT,  ACT_NAV_RIGHT,ACT_USER_4,   false, true,  0 },
    { KEY_STAR,   ACT_QUICK,    ACT_QUICK,    false, false, '*' },
    { KEY_HASH,   ACT_CONTEXT,  ACT_CONTEXT,  false, false, '#' },
    { KEY_0,      ACT_DIGIT_0,  ACT_DIGIT_0,  false, false, 0 },
    { KEY_1,      ACT_DIGIT_1,  ACT_DIGIT_1,  false, false, 0 },
    { KEY_2,      ACT_DIGIT_2,  ACT_DIGIT_2,  false, false, 0 },
    { KEY_3,      ACT_DIGIT_3,  ACT_DIGIT_3,  false, false, 0 },
    { KEY_4,      ACT_DIGIT_4,  ACT_DIGIT_4,  false, false, 0 },
    { KEY_5,      ACT_DIGIT_5,  ACT_DIGIT_5,  false, false, 0 },
    { KEY_6,      ACT_DIGIT_6,  ACT_DIGIT_6,  false, false, 0 },
    { KEY_7,      ACT_DIGIT_7,  ACT_DIGIT_7,  false, false, 0 },
    { KEY_8,      ACT_DIGIT_8,  ACT_DIGIT_8,  false, false, 0 },
    { KEY_9,      ACT_DIGIT_9,  ACT_DIGIT_9,  false, false, 0 },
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
};

// ---------------------------------------------------------------------------
// Power and LED helpers
// ---------------------------------------------------------------------------
void djmd5_power_init(void)
{
    // Enable GPIO clocks (APB2: GPIOA, GPIOB, GPIOC, GPIOD)
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);
    *apb2enr |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_IOPBEN |
                RCC_APB2ENR_IOPCEN | RCC_APB2ENR_IOPDEN | RCC_APB2ENR_AFIOEN;

    // Hold power latch so the radio stays on when the user releases the power key
    gd32_pin_output(GD32_GPIO_D, PIN_POWER_LATCH & 0xF);
    gd32_pin_write(GD32_GPIO_D,  PIN_POWER_LATCH & 0xF, true);

    // LEDs off
    gd32_pin_output(GD32_GPIO_C, PIN_LED_GREEN & 0xF);
    gd32_pin_output(GD32_GPIO_C, PIN_LED_RED   & 0xF);
    gd32_pin_write(GD32_GPIO_C,  PIN_LED_GREEN & 0xF, false);
    gd32_pin_write(GD32_GPIO_C,  PIN_LED_RED   & 0xF, false);
}

void djmd5_led(bool green, bool red)
{
    gd32_pin_write(GD32_GPIO_C, PIN_LED_GREEN & 0xF, green);
    gd32_pin_write(GD32_GPIO_C, PIN_LED_RED   & 0xF, red);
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
