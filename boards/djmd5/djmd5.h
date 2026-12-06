// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 board-private declarations.
#ifndef DJMD5_H
#define DJMD5_H

#include "board.h"

// Physical key identifiers for the DJ-MD5 keypad.
// Extend with additional side keys as pin mapping is confirmed from hardware analysis.
enum {
    KEY_PTT,
    KEY_UP,
    KEY_DOWN,
    KEY_GREEN,  // green/call button
    KEY_RED,    // red/end/power button
    KEY_SK1,    // left side key (top)
    KEY_SK2,    // left side key (bottom)
    KEY_COUNT
};

// Subsystem descriptors declared in the per-module .c files
extern const hal_display_t  djmd5_display;
extern const hal_input_t    djmd5_input;
extern const hal_radio_t    djmd5_radio;
extern const hal_power_t    djmd5_power;

// Called from board_init() (sysboot sequence)
void djmd5_power_init(void);
void djmd5_led(bool green, bool red);

// SCT3258 power cycle (100 ms reset hold, then boot sequence)
// Returns true when the SCT3258 firmware is running.
// 'bootloader' points to the 2048-byte bootloader blob (not in this repo — boards/djmd5/sct_boot.h).
bool djmd5_sct_poweron(const uint8_t *bootloader);

#endif // DJMD5_H
