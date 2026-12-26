// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// FM transmit on the AT1846S (rf_fm_tx.h): the microphone as the TX voice source and the vendor's TX gains, every other
// bit of the receive words kept
#include <stdio.h>
#include "rf_fm_tx.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void)
{
	// 0x3A[14:12] = 100, the microphone; the receive detect bits and bit 15 kept
	CHECK(d878uv_fm_tx_3a(0x00C3) == 0x40C3);
	CHECK(d878uv_fm_tx_3a(0x40CB) == 0x40CB);
	CHECK(d878uv_fm_tx_3a(0xF0C3) == 0xC0C3);
	// 0x44[11:8] = 0xF, the TX digital gain after the ADC; the receive volume nibble and the rest kept
	CHECK(d878uv_fm_tx_44(0x06C8) == 0x0FC8);
	CHECK(d878uv_fm_tx_44(0x07EF) == 0x0FEF);
	CHECK(D878UV_FM_TX_41 == 0x4705);
	printf("d878uvFmTxTest: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
