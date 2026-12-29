// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 lyra XE1POC
#if CONFIG_DMR_REPLAY
#include "dmr/ambe/ambeVoice.h"
#ifndef BOARD_REPLAY_SECTION
#define BOARD_REPLAY_SECTION __attribute__((section(".dmr_replay")))
#endif
static uint8_t dmr_replay[AMBE_REPLAY_BYTES] BOARD_REPLAY_SECTION __attribute__((aligned(4)));
#endif
