// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's SCT3258 host port on GPIO (hpi_gpio.h)
#include "hpi_gpio.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"

// The bus has no wait line: about 1 us inside each strobe. Strobes of about 30 ns got no answer on a radio
#define STROBE_US		1u
#define RESET_RUN_MS		100u	// after RSTN goes high, before the boot block
#define SUPPLY_OFF_MS		300u	// supply and lines held low before the power-up

static inline void settle(void)
{
	hal_delay_us(STROBE_US);
}

// The data lines: outputs only while a write runs; between writes inputs with pull-up
static void data_dir(bool out)
{
	if (out) {
		mcu_port_high_byte_dir(HPI_DATA_PORT, true);
	} else {
		mcu_port_high_byte_pullup(HPI_DATA_PORT);
	}
}

// A write: CS low once for the whole transfer; per byte WR low, then the data, then WR high (the chip latches on WR's
// rise, inferred). No handshake: the boot block's 2048 bytes go out back to back
bool hpi_gpio_write(const uint8_t *buf, uint16_t len, void *ctx)
{
	(void)ctx;
	data_dir(true);
	mcu_pin_write(PIN_HPI_CS, false);
	for (uint16_t i = 0; i < len; i++) {
		uint8_t v = buf[i];

		mcu_pin_write(PIN_HPI_WR, false);
		settle();
		mcu_port_put(HPI_DATA_PORT, (uint16_t)(v << HPI_DATA_SHIFT), (uint16_t)((uint8_t)~v << HPI_DATA_SHIFT));
		settle();
		mcu_pin_write(PIN_HPI_WR, true);
		settle();
	}
	mcu_pin_write(PIN_HPI_CS, true);
	data_dir(false);
	return true;
}

static uint8_t read_byte(void)
{
	mcu_pin_write(PIN_HPI_CS, false);
	mcu_pin_write(PIN_HPI_RD, false);
	settle();
	uint8_t v = (uint8_t)(mcu_port_read(HPI_DATA_PORT) >> HPI_DATA_SHIFT);

	mcu_pin_write(PIN_HPI_RD, true);
	mcu_pin_write(PIN_HPI_CS, true);
	settle();
	return v;
}

// HOBIB low: the chip has a word waiting. Whole words only (16-bit mode)
uint16_t hpi_gpio_read(uint8_t *buf, uint16_t max, void *ctx)
{
	(void)ctx;
	uint16_t n = 0;

	while (n + 2 <= max && !mcu_pin_read(PIN_HPI_HOBI)) {
		buf[n++] = read_byte();
		buf[n++] = read_byte();
	}
	return n;
}

// The power-up: supply on, strobes idle high, PIO1 driven low (the Intel bus strap), RSTN high 100 ms, low 500 ms (the
// reset), then high again: the chip runs and latches PIO1 (measured on a radio: left low, it never answered)
void hpi_gpio_reset(void *ctx)
{
	(void)ctx;
	// Off first: supply low and every line low, so the chip powers up from cold even after a warm reset of the MCU
	// (the GPIO reset state floats the supply enable and may leave it on)
	mcu_pin_out(PIN_SCT_ENABLE, false, false);
	mcu_pin_out(PIN_HPI_CS, false, false);
	mcu_pin_out(PIN_HPI_WR, false, false);
	mcu_pin_out(PIN_HPI_RD, false, false);
	mcu_pin_out(PIN_HPI_RESET, false, false);
	mcu_pin_out(PIN_HPI_PD1, false, false);
	mcu_pin_out(PIN_HPI_PD7, false, false);
	mcu_pin_out(PIN_SCT_PIO1, false, false);
	mcu_pin_out(PIN_SCT_PC7, false, false);
	mcu_pin_out(PIN_SCT_PC6, false, false);
	data_dir(true);
	mcu_port_put(HPI_DATA_PORT, 0, (uint16_t)(0xFFu << HPI_DATA_SHIFT));
	hal_delay_ms(SUPPLY_OFF_MS);
	data_dir(false);
	mcu_pin_out(PIN_SCT_ENABLE, true, false);
	mcu_pin_out(PIN_HPI_CS, true, false);
	mcu_pin_out(PIN_HPI_WR, true, false);
	mcu_pin_out(PIN_HPI_RD, true, false);
	mcu_pin_out(PIN_HPI_PD1, false, false);
	mcu_pin_out(PIN_HPI_PD7, false, false);
	mcu_pin_out(PIN_SCT_PIO1, false, false);	// the strap: driven low through RSTN's rise selects the Intel bus
	mcu_pin_out(PIN_SCT_PC7, false, false);
	mcu_pin_out(PIN_SCT_PC6, true, false);
	mcu_pin_in(PIN_HPI_HOBI, MCU_PULL_UP);	// an undriven line reads idle, not "a word waiting"
	data_dir(false);
	hal_delay_ms(100);
	mcu_pin_out(PIN_HPI_RESET, true, false);
	hal_delay_ms(100);
	mcu_pin_write(PIN_HPI_RESET, false);
	hal_delay_ms(500);
	mcu_pin_write(PIN_HPI_RESET, true);
	// The chip has latched PIO1: released to the pull-down after the rise; a pull-down alone loses to the chip's side
	// and the strap read Motorola (measured on a radio: no answer)
	mcu_pin_in(PIN_SCT_PIO1, MCU_PULL_DOWN);
	// The chip's ROM gets time to start before the boot block
	hal_delay_ms(RESET_RUN_MS);
}
