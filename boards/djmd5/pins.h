// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AnyTone Alinco DJ-MD5 pin map, each pin measured on a radio with the pin probe (docs/testing/djmd5-bringup.md
// section 4: the evidence for every line). Each pin is a port and a bit mask. Names are the AnyTone family's where the
// role is the same, so its bus glue reads this pins.h
#ifndef DJMD5_PINS_H
#define DJMD5_PINS_H

#include "mcu_io.h"

// LCD, 8080 bus: data on PE7-PE14 (bit 0 on PE7), shared with the keypad rows (input_djmd5.c takes turns with the
// display); RD held high
#define LCD_DATA_PORT		GPIOE
#define LCD_DATA_SHIFT		7u
#define LCD_DATA_MASK		((uint16_t)(0xFFu << LCD_DATA_SHIFT))
#define PIN_LCD_RS		GPIOB, MCU_PIN(10)	// D/C: high = data
#define PIN_LCD_RESET		GPIOB, MCU_PIN(11)
#define PIN_LCD_CS		GPIOB, MCU_PIN(12)
#define LCD_WR_PORT		GPIOB
#define LCD_WR_BIT		MCU_PIN(13)
#define PIN_LCD_WR		LCD_WR_PORT, LCD_WR_BIT
#define PIN_LCD_RD		GPIOE, MCU_PIN(15)
#define PIN_BACKLIGHT		GPIOB, MCU_PIN(0)	// high = on

// SPI NAND, bit-banged, mode 0 (the clock is PB14 and the data out PB15: the ID answers only this way round)
// CS is PE2 on this radio, not the PB8 the 878UVII uses: from a static analysis of the stock V1.13e application
// (docs/spec/hardware-djmd5.md). PB8 reads as an input there. Idle high, which is also why the screen looked dead
// in a build that stopped holding PE2 high
#define PIN_NAND_CS		GPIOE, MCU_PIN(2)
#define PIN_NAND_CLK		GPIOB, MCU_PIN(14)
#define PIN_NAND_MOSI		GPIOB, MCU_PIN(15)
#define PIN_NAND_MISO		GPIOA, MCU_PIN(15)

// The AT1846S's 3-wire bus: enable (low = selected), clock, bidirectional data; address bit 7 = read
#define PIN_RF_SEN		GPIOB, MCU_PIN(5)
#define PIN_RF_SCLK		GPIOB, MCU_PIN(3)
#define PIN_RF_SDIO		GPIOB, MCU_PIN(4)

// SCT3258 host port interface: data PD8-PD15, strobes and handshake on PD2-PD6; its power-up lines
#define HPI_DATA_PORT		GPIOD
#define HPI_DATA_SHIFT		8u
#define PIN_HPI_CS		GPIOD, MCU_PIN(2)
#define PIN_HPI_WR		GPIOD, MCU_PIN(3)
#define PIN_HPI_RD		GPIOD, MCU_PIN(4)
#define PIN_HPI_HOBI		GPIOD, MCU_PIN(5)	// input: the modem's handshake
#define PIN_HPI_RESET		GPIOD, MCU_PIN(6)	// RSTN
#define PIN_HPI_PD1		GPIOD, MCU_PIN(1)	// low in the reset sequence (role not measured)
#define PIN_HPI_PD7		GPIOD, MCU_PIN(7)	// low in the reset sequence (role not measured)
#define PIN_SCT_ENABLE		GPIOA, MCU_PIN(8)	// the modem's supply, high = on
#define PIN_SCT_PC6		GPIOC, MCU_PIN(6)	// high in the reset sequence (role not measured)
#define PIN_SCT_PC7		GPIOC, MCU_PIN(7)	// low in the reset sequence (role not measured)
#define PIN_SCT_PIO1		GPIOC, MCU_PIN(12)	// boot strap, low through RSTN's rise (Intel bus)

// The pin the family's other SCT3258 radio reads the receiver's demodulated signal on, and the one the stock
// firmware samples here with no identified use. Not confirmed to carry anything on this radio (rxtap_djmd5.c)
#define PIN_RX_AUDIO		GPIOC, MCU_PIN(0)
#define ADC_RX_AUDIO		10u

// Bit-banged I2C (open drain, pull-ups on the board): the RDA5807-family FM receiver (0x10/0x11) and the MMA8653FC
// accelerometer (0x1D). The 868 page names the FM part RDA5802
// 868: SCL PB6, SDA PB7 -- swapped against the measured 878UVII (hardware-anytone.md section 4.1)
#define PIN_I2C_SCL		GPIOB, MCU_PIN(6)
#define PIN_I2C_SDA		GPIOB, MCU_PIN(7)

// USB: the D+ pull-up's switch, high = seen by the host. PE1, not the 878UVII's PE2 (which is the NAND's chip
// select here): from the stock V1.13e analysis. PE1 is therefore not a key on this radio
#define PIN_USB_PULLUP		GPIOE, MCU_PIN(1)

// Power: the MCU holds itself on with PC3 high and lets go to switch off; PA0 high is the switch asking for it
#define PIN_POWER_HOLD		GPIOC, MCU_PIN(3)
#define PIN_POWER_KEY		GPIOA, MCU_PIN(0)

// Keys. Direct, low = pressed: PTT, PF1, PF2 (also SWD's SWCLK: SWD is off while RadioFoundry runs), PF3 (also the
// keypad's third sense line: PF3 takes it to ground on every row)
#define PIN_PTT			GPIOA, MCU_PIN(10)
// The two small keys above the keypad, direct inputs (the stock V1.13e analysis), not the matrix
#define PIN_P1			GPIOA, MCU_PIN(13)
#define PIN_P2			GPIOA, MCU_PIN(14)
#define PIN_PF3			GPIOB, MCU_PIN(2)
// The keypad: rows PE7-PE14 (the LCD data lines) pulled low one at a time, sense lines with pull-ups
#define KEY_ROW_PORT		GPIOE
#define KEY_ROW_SHIFT		7u
#define PIN_KEY_SENSE0		GPIOC, MCU_PIN(5)
#define PIN_KEY_SENSE1		GPIOB, MCU_PIN(1)
#define PIN_KEY_SENSE2		GPIOB, MCU_PIN(2)
// The channel knob, quadrature (clockwise: PC8 leads)
#define PIN_ENC_A		GPIOC, MCU_PIN(8)
#define PIN_ENC_B		GPIOC, MCU_PIN(9)

// The speaker amplifier: high = on (measured: low at idle is quiet). The family's other GD32 board mutes with it instead
#define PIN_SPK_MUTE		GPIOA, MCU_PIN(7)
#define PIN_VOICE_SPK		GPIOE, MCU_PIN(0)	// the codec's (baseband's) voice to the speaker, high = on (measured)

// The LED, high = lit
#define PIN_LED_GREEN		GPIOE, MCU_PIN(3)
#define PIN_LED_BLUE		GPIOE, MCU_PIN(4)
#define PIN_LED_RED		GPIOE, MCU_PIN(5)

// Never driven while the transmit path isn't measured (the AT-D868UV's DACs, PA switching and slot timing input):
// board_rf_safe makes them inputs
#define PIN_RF_SAFE_PA4		GPIOA, MCU_PIN(4)
#define PIN_RF_SAFE_PA5		GPIOA, MCU_PIN(5)
#define PIN_RF_SAFE_PC4		GPIOC, MCU_PIN(4)
#define PIN_RF_SAFE_PD0		GPIOD, MCU_PIN(0)	// the baseband's burst line, an input (hardware-anytone.md 4.3)
#define PIN_DMR_TX_BURST	GPIOD, MCU_PIN(0)
#define PIN_RF_SAFE_PE6		GPIOE, MCU_PIN(6)

#endif
