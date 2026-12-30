// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 WaveX (github.com/uv32-wavex/wavex-dm32, src/rds.c)
// Copyright (C) 2026 Manuel - EA7JRS (github.com/EA7JRS/wavexplus)
// Copyright (c) 2026 M17Forge contributors
// RDS (IEC 62106 / EN 50067): a broadcast station's name (PS), radio text (RT), programme type (PTY) and PI code from
// the groups its receiver decodes. From WaveX's decoder with EA7JRS's character set, programme type and alternative
// frequencies; the parts the FM radio screen doesn't show (other networks, RT+) are left out. One station at a
// time, one task feeds it.
#ifndef RDS_H
#define RDS_H

#include <stdbool.h>
#include <stdint.h>

#define RDS_NAME_MAX	9	// 8 characters in the screen's Latin-1 (ui/font.h) and the end
#define RDS_TEXT_MAX	65
#define RDS_PTY_NONE	0xFFu
#define RDS_AF_MAX	25u	// alternative frequencies kept: as many as a list may have

typedef struct {
	uint16_t block[4];	// A to D
	uint8_t err_a, err_b;	// the receiver's error level of A and B: 0 clean, 1 put right, above: not to be used
} rds_group_t;

void rds_reset(void);				// another station
bool rds_feed(const rds_group_t *g);		// true: something shown changed
void rds_name(char out[RDS_NAME_MAX]);		// "" none yet
void rds_text(char out[RDS_TEXT_MAX]);
uint8_t rds_pty(void);				// 0-31, RDS_PTY_NONE not known yet
uint32_t rds_clock(void);			// the time just sent (group 4A), local, seconds since 1970; 0 none since the last call
uint16_t rds_pi(void);				// 0 not known yet
void rds_retuned(void);				// the same station on another frequency, perhaps: what is known stays
uint16_t rds_pi_now(void);			// the last PI code read since the tune or rds_retuned(), 0 none
uint32_t rds_af(uint8_t i);			// the station's alternative frequency i in kHz, 0 past the last

#endif
