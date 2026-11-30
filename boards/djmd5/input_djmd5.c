// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 keypad and PTT input stub.
// Key matrix wiring is a placeholder (see pins.h); verify row/column assignments from
// the DJ-MD5 PCB before enabling this in a real build.
#include "djmd5.h"
#include "pins.h"
#include "platform.h"
#include "input.h"

static void input_init(void)
{
    // PTT
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_PTT & 0xF);
    // Side keys
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_SK1 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_SK2 & 0xF);
    // Keypad columns (driven LOW when scanning) — placeholder assignments
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_COL0 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_COL1 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_COL2 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_ROW0 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_ROW1 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_ROW2 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_ROW3 & 0xF);
}

static uint32_t input_scan(void)
{
    uint32_t keys = 0;
    // PTT
    if (!gd32_pin_read(GD32_GPIO_C, PIN_PTT & 0xF)) keys |= (1u << KEY_PTT);
    if (!gd32_pin_read(GD32_GPIO_C, PIN_SK1 & 0xF)) keys |= (1u << KEY_SK1);
    if (!gd32_pin_read(GD32_GPIO_C, PIN_SK2 & 0xF)) keys |= (1u << KEY_SK2);
    // TODO: full keypad scan once matrix wiring is confirmed
    return keys;
}

const input_ops_t djmd5_input = {
    .init = input_init,
    .scan = input_scan,
};
