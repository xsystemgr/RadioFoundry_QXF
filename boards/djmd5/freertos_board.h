// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// FreeRTOS settings this radio changes from platform/gd32f30x/FreeRTOSConfig.h (read before its defaults)
#ifndef FREERTOS_BOARD_H
#define FREERTOS_BOARD_H

#include "config.h"

#if CONFIG_DMR
// 96 KB of RAM, no CCM: a 22 KB heap until this board's tasks view says otherwise
#define configTOTAL_HEAP_SIZE	(22 * 1024)
#endif

#endif
