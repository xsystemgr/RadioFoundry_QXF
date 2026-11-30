// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x GPIO helpers (GD32F30x Reference Manual §8).
// The GD32F30x GPIO register layout is identical to STM32F103; each pin uses 4 bits in CRL (pins 0-7) or CRH (8-15):
// [MODE1:MODE0 | CNF1:CNF0]. See platform.h for the bit definitions.
#include "platform.h"

// Set the 4-bit field for pin in CRL or CRH to (cnf<<2)|mode.
static void set_crf(uint32_t port, unsigned pin, uint32_t mode, uint32_t cnf)
{
    volatile uint32_t *cr = (pin < 8)
        ? gd32_reg(port, GPIO_CRL)
        : gd32_reg(port, GPIO_CRH);
    unsigned shift = (pin & 7u) * 4u;
    uint32_t v = *cr;
    v &= ~(0xFu << shift);
    v |=  ((cnf << 2) | mode) << shift;
    *cr = v;
}

void gd32_pin_output(uint32_t port, unsigned pin)
{
    set_crf(port, pin, GPIO_MODE_OUT_50, GPIO_CNF_PP);
}

void gd32_pin_output_af(uint32_t port, unsigned pin)
{
    set_crf(port, pin, GPIO_MODE_OUT_50, GPIO_CNF_AF_PP);
}

void gd32_pin_input_float(uint32_t port, unsigned pin)
{
    set_crf(port, pin, GPIO_MODE_INPUT, GPIO_CNF_FLOAT);
}

void gd32_pin_input_pullup(uint32_t port, unsigned pin)
{
    set_crf(port, pin, GPIO_MODE_INPUT, GPIO_CNF_PULL);
    // Pull direction: ODR bit = 1 for pull-up
    GD32_REG(port, GPIO_BSRR) = (1u << pin);
}

void gd32_pin_input_pulldown(uint32_t port, unsigned pin)
{
    set_crf(port, pin, GPIO_MODE_INPUT, GPIO_CNF_PULL);
    // Pull direction: ODR bit = 0 for pull-down (clear via BRR)
    GD32_REG(port, GPIO_BRR) = (1u << pin);
}

void gd32_pin_write(uint32_t port, unsigned pin, bool level)
{
    if (level)
        GD32_REG(port, GPIO_BSRR) = (1u << pin);
    else
        GD32_REG(port, GPIO_BSRR) = (1u << (pin + 16));
}

bool gd32_pin_read(uint32_t port, unsigned pin)
{
    return (GD32_REG(port, GPIO_IDR) >> pin) & 1u;
}

void gd32_port_write(uint32_t port, uint16_t set_mask, uint16_t clr_mask)
{
    // BSRR: high 16 bits = clear, low 16 = set
    GD32_REG(port, GPIO_BSRR) = ((uint32_t)clr_mask << 16) | set_mask;
}

uint16_t gd32_port_read(uint32_t port)
{
    return (uint16_t)GD32_REG(port, GPIO_IDR);
}
