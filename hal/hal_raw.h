// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 C31AG
// A wide path that gives one branch (I or Q) of the zero-IF signal instead of the discriminator, tuned beside the carrier
#ifndef HAL_RAW_H
#define HAL_RAW_H

#include <stdint.h>

#define HAL_RAW_PULSE_HALF	3u	// symbols each side
#define HAL_RAW_PULSE_PER	32u	// points a symbol
#define HAL_RAW_PULSE_N		(2u * HAL_RAW_PULSE_HALF * HAL_RAW_PULSE_PER + 1u)
typedef struct {
	int16_t off_hz;			// where the carrier comes out: the carrier less the frequency the board tunes for it
	// One 18000 baud pi/4-DQPSK symbol as the path gives it, every 32nd of a symbol, 1 high, Q12, real and imaginary
	const int16_t (*pulse)[2];
} hal_baseband_raw_t;

#endif
