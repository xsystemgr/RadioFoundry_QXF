// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display stub — placeholder until the display chip is identified.
// The DJ-MD5 likely uses a small segmented or dot-matrix LCD; type and bus to be confirmed
// from the service manual or hardware analysis (docs/spec/hardware-djmd5.md §display).
#include "djmd5.h"
#include "display.h"

static void disp_init(void)        { /* TODO: init display controller */ }
static void disp_clear(uint32_t c) { (void)c; }
static void disp_flush(void)       { }
static void disp_pix(int x, int y, uint32_t c) { (void)x; (void)y; (void)c; }

const display_ops_t djmd5_display = {
    .init  = disp_init,
    .clear = disp_clear,
    .flush = disp_flush,
    .pix   = disp_pix,
    .width  = 128,   // placeholder
    .height = 64,    // placeholder
};
