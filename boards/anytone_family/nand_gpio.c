// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's bit-banged SPI NAND bus (nand_gpio.h)
#include "nand_gpio.h"
#include "pins.h"
#include "mcu_io.h"

static void chip_select(bool active)
{
	mcu_pin_write(PIN_NAND_CS, !active);
}

// Mode 0, MSB first: data out while the clock is low, sampled on the rising edge. GPIO stores at 120 MHz keep each
// half period well above the chip's 7.5 ns minimum
static uint8_t xfer_byte(uint8_t out)
{
	uint8_t in = 0;
	for (uint8_t m = 0x80; m != 0; m >>= 1) {
		mcu_pin_write(PIN_NAND_MOSI, (out & m) != 0);
		mcu_pin_write(PIN_NAND_CLK, true);
		if (mcu_pin_read(PIN_NAND_MISO)) {
			in |= m;
		}
		mcu_pin_write(PIN_NAND_CLK, false);
	}
	return in;
}

static bool xfer(const uint8_t *tx, uint8_t *rx, uint32_t len)
{
	for (uint32_t i = 0; i < len; i++) {
		uint8_t v = xfer_byte(tx != NULL ? tx[i] : 0xFF);
		if (rx != NULL) {
			rx[i] = v;
		}
	}
	return true;
}

const spi_bus_t nand_gpio_bus = { .select = chip_select, .xfer = xfer };

void nand_gpio_pins_init(void)
{
	mcu_pin_out(PIN_NAND_CS, true, false);
	mcu_pin_out(PIN_NAND_CLK, false, false);
	mcu_pin_out(PIN_NAND_MOSI, false, false);
	mcu_pin_in(PIN_NAND_MISO, MCU_PULL_UP);
}
