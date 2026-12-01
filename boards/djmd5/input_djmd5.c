// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 keypad and PTT input stub.
// Key matrix wiring is a placeholder (see pins.h); verify row/column assignments from
// the DJ-MD5 PCB before enabling this in a real build.
#include "djmd5.h"
#include "pins.h"
#include "platform.h"
#include "hal_input.h"

static void input_init(void)
{
    // PTT
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_PTT & 0xF);
    // Side keys
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_SK1 & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_C, PIN_SK2 & 0xF);
    // Navigation keys
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_UP   & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_DOWN & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_GREEN & 0xF);
    gd32_pin_input_pullup(GD32_GPIO_D, PIN_KEY_RED   & 0xF);
}

static uint32_t input_scan(void)
{
    uint32_t keys = 0;
    if (!gd32_pin_read(GD32_GPIO_C, PIN_PTT   & 0xF)) keys |= (1u << KEY_PTT);
    if (!gd32_pin_read(GD32_GPIO_C, PIN_SK1   & 0xF)) keys |= (1u << KEY_SK1);
    if (!gd32_pin_read(GD32_GPIO_C, PIN_SK2   & 0xF)) keys |= (1u << KEY_SK2);
    if (!gd32_pin_read(GD32_GPIO_D, PIN_KEY_UP    & 0xF)) keys |= (1u << KEY_UP);
    if (!gd32_pin_read(GD32_GPIO_D, PIN_KEY_DOWN  & 0xF)) keys |= (1u << KEY_DOWN);
    if (!gd32_pin_read(GD32_GPIO_D, PIN_KEY_GREEN & 0xF)) keys |= (1u << KEY_GREEN);
    if (!gd32_pin_read(GD32_GPIO_D, PIN_KEY_RED   & 0xF)) keys |= (1u << KEY_RED);
    return keys;
}

// DJ-MD5 has no rotary encoder — return 0 always
static int8_t input_encoder(void)
{
    return 0;
}

const hal_input_t djmd5_input = {
    .init    = input_init,
    .scan    = input_scan,
    .encoder = input_encoder,
};
