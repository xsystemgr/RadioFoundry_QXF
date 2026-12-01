// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display stub — placeholder until the display chip is identified.
// The DJ-MD5 likely uses a small segmented or dot-matrix LCD; type and bus to be confirmed
// from the service manual or hardware analysis (docs/spec/hardware-djmd5.md §display).
#include "djmd5.h"
#include "hal_display.h"
#include "config.h"

#define LCD_W   128u    // placeholder — verify from hardware
#define LCD_H   64u     // placeholder — verify from hardware

static void init(void)
{
    // TODO: identify display controller and init here
}

static void flush(const void *fb, uint16_t y0, uint16_t y1)
{
    (void)fb; (void)y0; (void)y1;
    // TODO: push frame buffer rows y0..y1-1 to the display
}

static void set_backlight(uint8_t percent)
{
    (void)percent;
    // TODO: PWM or GPIO backlight control
}

const hal_display_t djmd5_display = {
    .width          = LCD_W,
    .height         = LCD_H,
    .bpp            = 1,            // placeholder; update when controller is identified
    .inset_top      = CONFIG_DISPLAY_INSET_TOP,
    .inset_bottom   = CONFIG_DISPLAY_INSET_BOTTOM,
    .inset_left     = CONFIG_DISPLAY_INSET_LEFT,
    .inset_right    = CONFIG_DISPLAY_INSET_RIGHT,
    .init           = init,
    .flush          = flush,
    .set_backlight  = set_backlight,
};
