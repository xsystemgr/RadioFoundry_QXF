// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AT1846S's GPIO words on this radio (rf_gpio.h): receive as measured in sessions 43-47; transmit the same but
// GPIO3 driven low, the microphone's enable (2026-12-03)
#include <stdio.h>
#include "rf_gpio.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
	CHECK(D878UV_RF_GPIO_RX == 0x90C3u);
	CHECK(D878UV_RF_GPIO_TX == 0x9083u);
	// Only GPIO3 (bits 7:6) differs: high on receive (its tone kept off the speaker), low on transmit (the mic on)
	CHECK(((D878UV_RF_GPIO_RX ^ D878UV_RF_GPIO_TX) & ~(3u << 6)) == 0u);
	CHECK(((D878UV_RF_GPIO_TX >> 6) & 3u) == AT1846S_GPIO_OUT_LOW);
	CHECK(((D878UV_RF_GPIO_RX >> 6) & 3u) == AT1846S_GPIO_OUT_HIGH);
	printf("d878uvRfGpioTest: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
