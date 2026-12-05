// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// Minimal bare-metal entry point for the DJ-MD5 LCD color test.
// Replaces the normal application main() when DJMD5_COLORTEST is defined.
//
// No FreeRTOS, no SCT3258, no RF. Clock is left at the POR default
// (HSI 8 MHz internal RC); display timing is not speed-critical for bring-up.
// The normal main() is excluded by the build system when DJMD5_COLORTEST=1.

#ifdef DJMD5_COLORTEST

void djmd5_lcd_colortest(void);     // implemented in lcd_colortest.c

// Vector table in platform startup sets the reset handler to main().
// This is the whole application for the color test image.
int main(void)
{
    djmd5_lcd_colortest();
    // never returns
    for (;;) {}
}

#endif /* DJMD5_COLORTEST */
