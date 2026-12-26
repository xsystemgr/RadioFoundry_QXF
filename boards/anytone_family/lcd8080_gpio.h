// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's display bus: an ST7735-class panel on an 8-bit 8080 bus driven by GPIO. The board's pins.h gives
// LCD_DATA_PORT / LCD_DATA_SHIFT / LCD_DATA_MASK (8 data lines in a row), PIN_LCD_RS (D/C, high = data), PIN_LCD_CS,
// PIN_LCD_WR (and LCD_WR_PORT / LCD_WR_BIT), PIN_LCD_RD (held high) and PIN_LCD_RESET
#ifndef LCD8080_GPIO_H
#define LCD8080_GPIO_H

#include "display/st7735/st7735.h"

// The pins to their idle levels (CS, D/C, WR, RD, RESET high; data low), before st7735_init
void lcd8080_pins_init(void);
// The bus the panel's st7735_t takes
extern const st7735_bus_t lcd8080_bus;

#endif
