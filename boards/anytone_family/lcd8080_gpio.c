// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's 8080 display bus on GPIO (lcd8080_gpio.h)
#include "lcd8080_gpio.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"

// One byte: the data lines in one store (set and clear at once), then WR low and high. The panel takes the byte on
// WR's rising edge; WR low is held for three stores, above the 15 ns minimum at 120 MHz even where the port sits on
// the AHB (one store in two cycles), and the whole cycle stays over the 66 ns write cycle
static inline void put_byte(uint8_t v)
{
	mcu_port_put(LCD_DATA_PORT, (uint16_t)(v << LCD_DATA_SHIFT), (uint16_t)((uint8_t)~v << LCD_DATA_SHIFT));
	mcu_pin_write(LCD_WR_PORT, LCD_WR_BIT, false);
	mcu_pin_write(LCD_WR_PORT, LCD_WR_BIT, false);
	mcu_pin_write(LCD_WR_PORT, LCD_WR_BIT, false);
	mcu_pin_write(LCD_WR_PORT, LCD_WR_BIT, true);
	mcu_pin_write(LCD_WR_PORT, LCD_WR_BIT, true);
}

static void bus_begin(void)
{
	mcu_pin_write(PIN_LCD_CS, false);
}

static void bus_end(void)
{
	mcu_pin_write(PIN_LCD_CS, true);
}

static void bus_cmd(uint8_t c)
{
	mcu_pin_write(PIN_LCD_RS, false);
	put_byte(c);
	mcu_pin_write(PIN_LCD_RS, true);
}

static void bus_data(const uint8_t *d, uint32_t n)
{
	for (uint32_t i = 0; i < n; i++) {
		put_byte(d[i]);
	}
}

static void bus_pixels(const uint16_t *px, uint32_t n, bool swap_rb)
{
	for (uint32_t i = 0; i < n; i++) {
		uint16_t v = px[i];
		if (swap_rb) {
			v = (uint16_t)((v & 0x07E0) | (v >> 11) | (v << 11));
		}
		put_byte((uint8_t)(v >> 8));
		put_byte((uint8_t)v);
	}
}

static void bus_reset(bool level)
{
	mcu_pin_write(PIN_LCD_RESET, level);
}

const st7735_bus_t lcd8080_bus = {
	.begin = bus_begin,
	.end = bus_end,
	.cmd = bus_cmd,
	.data = bus_data,
	.pixels = bus_pixels,
	.reset = bus_reset,
	.delay_ms = hal_delay_ms,
};

void lcd8080_pins_init(void)
{
	mcu_pin_out(PIN_LCD_CS, true, false);
	mcu_pin_out(PIN_LCD_RS, true, false);
	mcu_pin_out(PIN_LCD_WR, true, false);
	mcu_pin_out(PIN_LCD_RESET, true, false);
	mcu_pin_out(PIN_LCD_RD, true, false);
	mcu_pin_out(LCD_DATA_PORT, LCD_DATA_MASK, false, false);
}
