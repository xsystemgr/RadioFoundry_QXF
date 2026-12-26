// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The transmit power from the calibration (cal878.h, cal878_dac): the level's table byte at the frequency's MHz << 4, as
// PA4's DAC takes it; 0 when the calibration can't say
#include <stdio.h>
#include "cal878.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// A block shaped as the radio's: UHF 400-520 MHz and VHF 136-174 MHz, a byte per MHz per level, rising with the level
static cal878_t block(void)
{
	cal878_t c;
	memset(&c, 0, sizeof(c));
	c.valid = true;
	for (unsigned l = 0; l < CAL878_LEVELS; l++) {
		for (unsigned i = 0; i < CAL878_UHF_LEN; i++) {
			c.uhf[l][i] = (uint8_t)(0x3C + 0x0B * l + i / 40u);
		}
		for (unsigned i = 0; i < CAL878_VHF_LEN; i++) {
			c.vhf[l][i] = (uint8_t)(0x3C + 0x0A * l);
		}
	}
	return c;
}

int main(void)
{
	cal878_t c = block();
	// 446 MHz: index 46 of each UHF table
	for (uint8_t l = 0; l < CAL878_LEVELS; l++) {
		CHECK(cal878_dac(&c, 446000000u, l) == (uint16_t)(c.uhf[l][46] << 4));
	}
	// The levels rise
	CHECK(cal878_dac(&c, 446000000u, 0) < cal878_dac(&c, 446000000u, 1));
	CHECK(cal878_dac(&c, 446000000u, 2) < cal878_dac(&c, 446000000u, 3));
	// The band edges: 400.000 and 520.999 MHz in, 399.999 and 521 MHz out; VHF 136-174.999
	CHECK(cal878_dac(&c, 400000000u, 0) == (uint16_t)(c.uhf[0][0] << 4));
	CHECK(cal878_dac(&c, 520999999u, 0) == (uint16_t)(c.uhf[0][120] << 4));
	CHECK(cal878_dac(&c, 399999999u, 0) == 0);
	CHECK(cal878_dac(&c, 521000000u, 0) == 0);
	CHECK(cal878_dac(&c, 145500000u, 2) == (uint16_t)(c.vhf[2][9] << 4));
	CHECK(cal878_dac(&c, 174999999u, 0) == (uint16_t)(c.vhf[0][38] << 4));
	CHECK(cal878_dac(&c, 175000000u, 0) == 0);
	CHECK(cal878_dac(&c, 135999999u, 0) == 0);
	// A table entry whose levels are out of order (a flipped byte: the block is read without ECC) refuses every level
	// there, and only there
	c.uhf[0][46] = 0xFF;
	for (uint8_t l = 0; l < CAL878_LEVELS; l++) {
		CHECK(cal878_dac(&c, 446000000u, l) == 0);
	}
	CHECK(cal878_dac(&c, 447000000u, 0) == (uint16_t)(c.uhf[0][47] << 4));
	c.uhf[0][46] = c.uhf[1][46];				// equal levels are in order
	CHECK(cal878_dac(&c, 446000000u, 0) == (uint16_t)(c.uhf[1][46] << 4));
	c.vhf[3][9] = 0;
	CHECK(cal878_dac(&c, 145500000u, 2) == 0);
	// Out of band, an unknown level, an invalid block, no block: 0
	CHECK(cal878_dac(&c, 300000000u, 0) == 0);
	CHECK(cal878_dac(&c, 446000000u, 4) == 0);
	c.valid = false;
	CHECK(cal878_dac(&c, 446000000u, 0) == 0);
	CHECK(cal878_dac(NULL, 446000000u, 0) == 0);
	printf("d878uvTxPowerTest: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
