// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The LoRa APRS beacon (docs/spec/lora.md 3): its settings, when one is due and its text. The tool (apps/lora.c) uses
// it while open; with LORA_BEACON_BACKGROUND the radio core does with the tool closed (radio_sm.c). Radio task, but for
// the settings, which the UI writes while the tool is open and the core leaves them alone
#ifndef LORA_BEACON_H
#define LORA_BEACON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "codeplug/codeplug.h"

#define LORA_BEACON_FIXED	7u		// "when" under it: lora_beacon_minutes; from it on foot, by bicycle, by car
#define LORA_BEACON_WHENS	10u
#define LORA_BEACON_EACHS	4u
#define LORA_BEACON_HZ		433775000u
#define LORA_BEACON_UK_HZ	439912500u
#define LORA_BEACON_LO_HZ	430000000u	// a typed frequency
#define LORA_BEACON_HI_HZ	440000000u
#define LORA_BEACON_HEAD	3u		// in front of the text in a packet: '<', 0xFF, 0x01

enum { LORA_BEACON_NO_ALTITUDE = 1, LORA_BEACON_DIRECT = 2, LORA_BEACON_UK = 4, LORA_BEACON_CUSTOM = 8,
       LORA_BEACON_BACKGROUND = 16, LORA_BEACON_VOLTS = 32 };

// What is kept (CODEPLUG_KEY_LORA). lora_beacon_load also reads the first versions', with a comment of 16 characters
// before custom_hz
#define LORA_BEACON_COMMENT_MAX	40u		// APRS's own limit, the battery's voltage (LORA_BEACON_VOLTS) included
typedef struct {
	uint8_t when;			// into the minutes, or LORA_BEACON_FIXED and up
	uint8_t power, flags, each;	// flags: LORA_BEACON_*; the comment goes in one of so many beacons (lora_beacon_each)
	uint32_t custom_hz;		// the channel with LORA_BEACON_CUSTOM
	char comment[LORA_BEACON_COMMENT_MAX + 1u];
} lora_beacon_cfg_t;

typedef enum { LORA_BEACON_NOT_DUE, LORA_BEACON_READY, LORA_BEACON_FAILED, LORA_BEACON_NO_CALL,
	       LORA_BEACON_NO_POSITION } lora_beacon_t;

uint8_t lora_beacon_minutes(uint8_t when);		// 0: off, or not a fixed interval
uint8_t lora_beacon_each(uint8_t each);
uint32_t lora_beacon_hz(const lora_beacon_cfg_t *c);
const char *lora_beacon_path(const lora_beacon_cfg_t *c);	// "" straight
void lora_beacon_load(lora_beacon_cfg_t *c);		// the stored ones, else the defaults
void lora_beacon_use(const lora_beacon_cfg_t *c);	// those in force from now on
const lora_beacon_cfg_t *lora_beacon_cfg(void);		// read from the store when they aren't yet
void lora_beacon_reload(void);				// the store has others: read again

// The tool opened: the first beacon an interval later, unless they went on in the background
void lora_beacon_open(uint32_t now_ms);
// One due now (asked: the user's, whatever the interval)? Its packet into p, LORA_BEACON_HEAD bytes first, *len of it.
// READY or a failure counts as sent. battery_mv: what LORA_BEACON_VOLTS adds after the comment, 0 none
lora_beacon_t lora_beacon_next(const lora_beacon_cfg_t *c, bool asked, uint8_t *p, size_t max, uint8_t *len,
			       uint32_t now_ms, uint16_t battery_mv);
void lora_beacon_again(void);				// the last one didn't go out: due as before it

#endif
