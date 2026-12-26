// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus FM transmit: the AT1846S modulates FM itself from its microphone input (the baseband isn't in the FM
// transmit path on this radio: its analog transmit put nothing on the carrier, 2026-12-03). The microphone reaches the
// AT1846S's MIC pin while GPIO3 is low (rf_gpio.h) and the USB cable is out of the accessory jack, which switches it out.
// During an FM key: 0x3A[14:12] = 100, the microphone as the TX voice source (AT1846S programming guide 1.4; the mode
// tables leave 000, "nothing"); the TX digital gains at the vendor's values, 0x44[11:8] = 0xF after the ADC and 0x41 =
// 0x4705 (the owner preferred them to the FM table's, 2026-12-03). Receive puts back what it had. Pure
#ifndef D878UV_RF_FM_TX_H
#define D878UV_RF_FM_TX_H
#include <stdint.h>

#define D878UV_FM_TX_41		0x4705u

static inline uint16_t d878uv_fm_tx_3a(uint16_t rx)
{
	return (uint16_t)((rx & ~0x7000u) | 0x4000u);
}

static inline uint16_t d878uv_fm_tx_44(uint16_t rx)
{
	return (uint16_t)(rx | 0x0F00u);
}

#endif
