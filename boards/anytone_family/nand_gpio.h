// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's SPI NAND bus: bit-banged mode 0 on GPIO (no SPI peripheral has the pins as SCK, MOSI and MISO).
// The board's pins.h gives PIN_NAND_CS, PIN_NAND_CLK, PIN_NAND_MOSI and PIN_NAND_MISO
#ifndef NAND_GPIO_H
#define NAND_GPIO_H

#include "flash/spi_nand/spi_nand.h"

// The pins to their idle levels (CS high, clock and data out low, data in with a pull-up)
void nand_gpio_pins_init(void);
// The bus the board's spi_nand_t takes
extern const spi_bus_t nand_gpio_bus;

#endif
