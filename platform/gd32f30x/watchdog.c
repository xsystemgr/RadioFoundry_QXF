// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F303 free watchdog timer (FWDGT), equivalent to the STM32F4 IWDG
// (hal_watchdog.h, CONFIG_WATCHDOG; docs/spec/watchdog.md 3.1).
// FWDGT runs from the IRC40K (internal 40 kHz RC); once started it cannot be
// stopped without a reset. main() starts it only after board_early_init() so
// the bootloader path has already finished.
// Note: vApplicationIdleHook is defined in core/app/watchdog.c; this file
// provides only the hal_watchdog_* hardware functions.
#include "config.h"

#if CONFIG_WATCHDOG
#include "platform.h"
#include "hal_watchdog.h"

// FWDGT registers (GD32F30x Reference Manual 15.4)
#define FWDGT_CTL    (*(volatile uint32_t *)(GD32_FWDGT + 0x00u))   // key/control
#define FWDGT_PSC    (*(volatile uint32_t *)(GD32_FWDGT + 0x04u))   // prescaler
#define FWDGT_RLD    (*(volatile uint32_t *)(GD32_FWDGT + 0x08u))   // reload
#define FWDGT_STAT   (*(volatile uint32_t *)(GD32_FWDGT + 0x0Cu))   // status

#define CTL_FEED     0xAAAAu
#define CTL_ACCESS   0x5555u    // PSC and RLD writable
#define CTL_START    0xCCCCu

// IRC40K is nominally 40 kHz (GD32F30x RM 1.3.2: 20–60 kHz; typ 40 kHz)
#define IRC40K_HZ    40000u
// PSC=4 → divide by 64, 1 count = 1.6 ms at 40 kHz
#define PSC_DIV64    4u
#define PSC_DIV256   6u
#define RLD_MAX      0xFFFu
// 5 s at 40 kHz / 64:  40000/64 = 625 counts/s, 5 s = 3125 counts
#define TIMEOUT_MS   5000u
#define RELOAD       (IRC40K_HZ / 64u * TIMEOUT_MS / 1000u)

static bool running;
static uint32_t timeout_ms;

static void fwdgt_load(uint32_t psc, uint32_t rld)
{
    FWDGT_CTL = CTL_ACCESS;
    FWDGT_PSC = psc;
    FWDGT_RLD = rld;
    // Wait for the reload to propagate into the IRC40K domain
    for (uint32_t i = 0; i < 100000u && (FWDGT_STAT & 3u); i++) {}
    FWDGT_CTL = CTL_FEED;
}

void hal_watchdog_start(void)
{
    FWDGT_CTL = CTL_START;
    fwdgt_load(PSC_DIV64, RELOAD - 1u);
    running = true;
    timeout_ms = TIMEOUT_MS;
}

void hal_watchdog_feed(void)
{
    if (running)
        FWDGT_CTL = CTL_FEED;
}

bool hal_watchdog_stop(void)
{
    return false;   // FWDGT runs until the next reset
}

uint32_t hal_watchdog_timeout_ms(void)
{
    return running ? timeout_ms : 0;
}

uint8_t hal_watchdog_regs(uint32_t *out)
{
    out[0] = FWDGT_PSC;
    out[1] = FWDGT_RLD;
    out[2] = FWDGT_STAT;
    return 3;
}

bool hal_watchdog_test_load(const uint32_t arg[3])
{
    (void)arg;
    return false;   // IRC40K frequency is known; nothing to measure
}

#endif // CONFIG_WATCHDOG
