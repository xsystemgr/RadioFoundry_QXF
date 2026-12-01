// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Crash log for the GD32F303 (hal_crash.h, docs/spec/crash-log.md).
// Unlike the STM32F4 there is no backup SRAM: the crash record lives in a
// .noinit section so a software reset leaves it in place. It is lost on a
// power cycle (no battery-backed domain on this MCU).
#include "config.h"

#if CONFIG_CRASH_LOG
#include <string.h>
#include "platform.h"
#include "board.h"
#include "crash/crash.h"

#define FAULT_STACK_WORDS   256
#define FAULT_STACK_BYTES   1024
#define STR_(x)             #x
#define STR(x)              STR_(x)
#define FLASH_LO            0x08000000u
#define FLASH_HI            0x08080000u     // 512 KB (GD32F303RCT6)
#define SRAM_LO             0x20000000u
#define SRAM_HI             0x20018000u     // 96 KB
#define FRAME_FPU_BIT       0x10u
#define XPSR_ALIGN_BIT      0x200u

// The crash record survives a software reset because it is in .noinit
static crash_record_t crash_rec __attribute__((section(".noinit"), used));
static crash_boot_t   crash_boot __attribute__((section(".noinit"), used));

uint32_t gd32_fault_stack[FAULT_STACK_WORDS] __attribute__((used, aligned(8)));
_Static_assert(sizeof gd32_fault_stack == FAULT_STACK_BYTES, "fault stack size mismatch");

crash_record_t *hal_crash_store(void)
{
    return &crash_rec;
}

crash_boot_t *hal_crash_boot(void)
{
    return &crash_boot;
}

uint8_t hal_crash_arch(void)
{
    return CRASH_ARCH_CM4;
}

bool hal_crash_ram_addr(uint32_t a)
{
    return a >= SRAM_LO && a < SRAM_HI;
}

bool hal_crash_code_addr(uint32_t a)
{
    return a >= FLASH_LO && a < FLASH_HI;
}

static bool after_yield(uint32_t pc)
{
    pc &= ~1u;
    if (!hal_crash_code_addr(pc - 4u)) return false;
    const volatile uint16_t *h = (const volatile uint16_t *)(uintptr_t)(pc - 4u);
    return (h[0] == 0xF3BFu && h[1] == 0x8F6Fu) ||
           ((h[0] & 0xFFF0u) == 0xF380u && h[1] == 0x8811u);
}

uint32_t hal_crash_task_where(const void *task)
{
    const uint32_t f = *(const uint32_t *)task;
    if ((f & 3u) || !hal_crash_ram_addr(f) || !hal_crash_ram_addr(f + 35u))
        return 0;
    const uint32_t exc_return = ((const uint32_t *)(uintptr_t)f)[8];
    const uint32_t hw = f + 36u + ((exc_return & FRAME_FPU_BIT) ? 0u : 64u);
    if (!hal_crash_ram_addr(hw + 31u)) return 0;
    const uint32_t *frame = (const uint32_t *)(uintptr_t)hw;
    const uint32_t pc = frame[6];
    if (!after_yield(pc)) return pc & ~1u;
    const uint32_t above = hw + ((exc_return & FRAME_FPU_BIT) ? 32u : 104u) +
                           ((frame[7] & XPSR_ALIGN_BIT) ? 4u : 0u);
    const uint32_t ret = crash_stack_return(above, CRASH_TASK_SCAN_WORDS);
    return ((ret != 0 ? ret : pc) & ~1u) | 1u;
}

// RCC_RSTSCK (GD32F30x Reference Manual 7.4.6): reset flags
#define GD32_RCC_RSTSCK     (*(volatile uint32_t *)(GD32_RCC + 0x24u))
#define GD32_RSTSCK_RMVF    (1u << 24)
#define GD32_RSTSCK_WWDG    (1u << 28)
#define GD32_RSTSCK_FWDGT   (1u << 29)     // free watchdog (IWDG equivalent)
#define GD32_RSTSCK_SW      (1u << 26)
#define GD32_RSTSCK_POR     (1u << 27)
#define GD32_RSTSCK_EPRST   (1u << 25)     // external pin reset
#define GD32_RSTSCK_BOR     (1u << 23)     // brownout (GD32F30x only)

uint8_t hal_crash_reset_flags(uint32_t *raw)
{
    const uint32_t csr = GD32_RCC_RSTSCK;
    *raw = csr;
    GD32_RCC_RSTSCK = csr | GD32_RSTSCK_RMVF;
    if (csr & (GD32_RSTSCK_WWDG | GD32_RSTSCK_FWDGT))
        return CRASH_RESET_WATCHDOG;
    if (csr & GD32_RSTSCK_SW)
        return CRASH_RESET_SOFTWARE;
    if (csr & GD32_RSTSCK_POR)
        return CRASH_RESET_POWER;
    if (csr & GD32_RSTSCK_BOR)
        return CRASH_RESET_BROWNOUT;
    if (csr & GD32_RSTSCK_EPRST)
        return CRASH_RESET_PIN;
    return CRASH_RESET_UNKNOWN;
}

void hal_crash_restart(void)
{
    board_rf_safe();
    // Cortex-M4 software reset
    volatile uint32_t *aircr = (volatile uint32_t *)0xE000ED0Cu;
    *aircr = (0x5FAu << 16) | (1u << 2);
    for (;;) {}
}

// Fault: entered from assembly (see HardFault_Handler below)
void gd32_fault(const uint32_t *frame, uint32_t exc_return, const uint32_t *hi)
    __attribute__((used, noreturn));
void gd32_fault(const uint32_t *frame, uint32_t exc_return, const uint32_t *hi)
{
    board_rf_safe();
    crash_record_t r;
    memset(&r, 0, sizeof r);
    r.arch  = CRASH_ARCH_CM4;
    r.kind  = CRASH_KIND_FAULT;
    // IPSR holds the exception number
    uint32_t ipsr;
    __asm volatile("mrs %0, ipsr" : "=r"(ipsr));
    r.cause = ipsr & 0x1FFu;
    uint32_t f = (uint32_t)(uintptr_t)frame;
    if ((f & 3u) == 0 && hal_crash_ram_addr(f) && hal_crash_ram_addr(f + 31u)) {
        for (int k = 0; k < 4; k++) r.r[k] = frame[k];
        r.r[12] = frame[4];
        r.lr    = frame[5];
        r.pc    = frame[6];
        r.psr   = frame[7];
        r.sp    = f + ((exc_return & FRAME_FPU_BIT) ? 32u : 104u) +
                  ((r.psr & XPSR_ALIGN_BIT) ? 4u : 0u);
        if (r.psr & 0x1FFu) r.flags |= CRASH_F_ISR;
    } else {
        r.sp = f;
    }
    for (int k = 0; k < 8; k++) r.r[4 + k] = hi[k];
    r.r[13] = exc_return;
    // SCB fault status registers (same addresses on GD32F303 as Cortex-M4 standard)
    r.status[0] = *(volatile uint32_t *)0xE000ED28u;    // CFSR
    r.status[1] = *(volatile uint32_t *)0xE000ED2Cu;    // HFSR
    r.status[2] = *(volatile uint32_t *)0xE000ED34u;    // MMFAR
    r.status[3] = *(volatile uint32_t *)0xE000ED38u;    // BFAR
    crash_commit(&r);
}

#if CONFIG_WATCHDOG
void hal_crash_hang(uint32_t ms)
{
    static crash_record_t r;
    __asm volatile("cpsid i");
    board_rf_safe();
    memset(&r, 0, sizeof r);
    r.arch  = CRASH_ARCH_CM4;
    r.kind  = CRASH_KIND_HANG;
    r.cause = ms;
    uint32_t psp;
    __asm volatile("mrs %0, psp" : "=r"(psp));
    const uint32_t *frame = (const uint32_t *)(uintptr_t)psp;
    if ((psp & 3u) == 0 && hal_crash_ram_addr(psp) && hal_crash_ram_addr(psp + 31u)) {
        for (int k = 0; k < 4; k++) r.r[k] = frame[k];
        r.r[12] = frame[4];
        r.lr    = frame[5];
        r.pc    = frame[6];
        r.psr   = frame[7];
    }
    r.sp       = psp;
    r.status[0] = *(volatile uint32_t *)0xE000ED28u;
    r.status[1] = *(volatile uint32_t *)0xE000ED2Cu;
    crash_commit(&r);
}
#endif

__attribute__((naked, used)) void HardFault_Handler(void)
{
    __asm volatile(
        "cpsid  i\n"
        "tst    lr, #4\n"
        "ite    eq\n"
        "mrseq  r0, msp\n"
        "mrsne  r0, psp\n"
        "mov    r1, lr\n"
        "movw   r2, #:lower16:gd32_fault_stack\n"
        "movt   r2, #:upper16:gd32_fault_stack\n"
        "add    r2, r2, #" STR(FAULT_STACK_BYTES) "\n"
        "mov    sp, r2\n"
        "push   {r4-r11}\n"
        "mov    r2, sp\n"
        "b      gd32_fault\n");
}

void NMI_Handler(void)       __attribute__((alias("HardFault_Handler")));
void MemManage_Handler(void)  __attribute__((alias("HardFault_Handler")));
void BusFault_Handler(void)   __attribute__((alias("HardFault_Handler")));
void UsageFault_Handler(void) __attribute__((alias("HardFault_Handler")));

#endif // CONFIG_CRASH_LOG
