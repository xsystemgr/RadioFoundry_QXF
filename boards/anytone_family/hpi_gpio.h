// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's SCT3258 host port on GPIO (docs/spec/modem-sct.md 8): Intel mode, data on 8 pins in a row, chip
// select, write and read strobes, HOBIB, RSTN, and the chip's power-up lines. The board's pins.h gives HPI_DATA_PORT /
// HPI_DATA_SHIFT, PIN_HPI_CS / WR / RD / HOBI / RESET / PD1 / PD7, PIN_SCT_ENABLE, PIN_SCT_PC6, PIN_SCT_PC7 and
// PIN_SCT_PIO1. The three functions are sct_host_t's write, read and reset (drivers/modem/sct/sct_host.h)
#ifndef HPI_GPIO_H
#define HPI_GPIO_H

#include <stdbool.h>
#include <stdint.h>

bool hpi_gpio_write(const uint8_t *buf, uint16_t len, void *ctx);
uint16_t hpi_gpio_read(uint8_t *buf, uint16_t max, void *ctx);
void hpi_gpio_reset(void *ctx);

#endif
