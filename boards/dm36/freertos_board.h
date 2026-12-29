// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 lyra XE1POC
#ifndef FREERTOS_BOARD_H
#define FREERTOS_BOARD_H

// Keep the shared full build's RTOS budget minus the 1536-byte GPS task.
#if CONFIG_P25 && CONFIG_NXDN && CONFIG_YSF
#define configTOTAL_HEAP_SIZE (31 * 1024)
#else
// Smaller mode sets reach different code paths after LTO and can need larger stack frames.
#define configTOTAL_HEAP_SIZE (31 * 1024 + 1280)
#define START_TASK_STACK 704
#define RADIO_TASK_STACK 832
#define UI_TASK_STACK_WORDS 688
#endif

#endif
