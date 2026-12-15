// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x system clock init: HSE 8 MHz → PLL ×15 = 120 MHz (GD32_CORE_HZ).
// GD32F30x Reference Manual §4 (RCC) and §7 (PMU).
// SYSCLK = HSE × PLLMF / PREDV0 = 8 MHz × 15 / 1 = 120 MHz.
// AHB = 120 MHz, APB1 = 60 MHz (/2), APB2 = 120 MHz (/1).
//
// The GD32F30x core requires high-driver mode and a raised LDO voltage for
// SYSCLK above 108 MHz (user manual, RCU + PMU chapters). Without these the
// core voltage is insufficient and the MCU faults randomly under load.
#include "platform.h"

uint32_t SystemCoreClock = 8000000u;    // IRC8M after reset; updated once PLL runs

// GD32F30x-specific RCC_CFG bits not in the STM32F1 map
#define RCC_CFGR_SW_HSE         (1u << 0)
#define RCC_CFGR_SW_PLL         (2u << 0)
#define RCC_CFGR_SWS_PLL        (2u << 2)
#define RCC_CFGR_HPRE_DIV1      (0u << 4)      // AHB prescaler /1
#define RCC_CFGR_PPRE1_DIV2     (4u << 8)      // APB1 prescaler /2
#define RCC_CFGR_PPRE2_DIV1     (0u << 11)     // APB2 prescaler /1
#define RCC_CFGR_PLLSRC_HSE     (1u << 16)
#define RCC_CFGR_PLLXTPRE_DIV1  (0u << 17)
// GD32F30x: PLLMF is [21:18] | [29] for high multipliers. MF=15 → bits [21:18] = 0b1101 (13+2=15)
#define PLLMF_15                ((13u) << 18)   // 0b1101 in [21:18] → ×15 when PLLMF[29]=0

#define RCC_CR_HSION            (1u << 0)
#define RCC_CR_HSIRDY           (1u << 1)
#define RCC_CR_HSEON            (1u << 16)
#define RCC_CR_HSERDY           (1u << 17)
#define RCC_CR_PLLON            (1u << 24)
#define RCC_CR_PLLRDY           (1u << 25)

// GD32F30x flash latency: at 120 MHz we need 3 wait states (reference manual §5)
#define FLASH_ACR               (*(volatile uint32_t *)0x40022000u)
#define FLASH_ACR_LATENCY_3WS   3u
#define FLASH_ACR_PRFTBE        (1u << 4)

#define TIMEOUT  0x5000u

void gd32_clock_init(void)
{
    volatile uint32_t *rcc_cr  = gd32_reg(GD32_RCC, RCC_CR);
    volatile uint32_t *rcc_cfg = gd32_reg(GD32_RCC, RCC_CFGR);

    // 1. Switch to HSI so we can reconfigure safely
    *rcc_cfg = (*rcc_cfg & ~3u);           // SW = HSI
    *rcc_cr  |= RCC_CR_HSION;
    while (!(*rcc_cr & RCC_CR_HSIRDY));

    // Turn PLL off if the bootloader left it running
    *rcc_cr &= ~RCC_CR_PLLON;

    // 2. Flash: 3 wait states + prefetch enable before raising clock
    FLASH_ACR = FLASH_ACR_PRFTBE | FLASH_ACR_LATENCY_3WS;

    // 3. Enable HSE
    *rcc_cr |= RCC_CR_HSEON;
    uint32_t t = TIMEOUT;
    while (!(*rcc_cr & RCC_CR_HSERDY) && --t);
    // If HSE fails stay on HSI at 8 MHz (safe, low power, radio won't work but won't crash)
    if (!(*rcc_cr & RCC_CR_HSERDY))
        return;

    // 4. Enable PMU clock and set LDO to high voltage for 120 MHz stability
    volatile uint32_t *apb1enr = gd32_reg(GD32_RCC, RCC_APB1ENR);
    *apb1enr |= RCC_APB1ENR_PMUEN;
    (void)*apb1enr;     // read-back fence: the peripheral clock needs one AHB cycle

    volatile uint32_t *pmu_ctl = gd32_reg(GD32_PMU, PMU_CTL);
    *pmu_ctl = (*pmu_ctl & ~PMU_CTL_LDOVS_MASK) | PMU_CTL_LDOVS_HIGH;

    // 5. Configure PLL: source=HSE, MF=15, prescalers
    *rcc_cfg = RCC_CFGR_PLLSRC_HSE | RCC_CFGR_PLLXTPRE_DIV1 | PLLMF_15 |
               RCC_CFGR_HPRE_DIV1 | RCC_CFGR_PPRE1_DIV2 | RCC_CFGR_PPRE2_DIV1;

    // 6. Enable PLL (with timeout — a stuck PLL would otherwise hang forever)
    *rcc_cr |= RCC_CR_PLLON;
    t = TIMEOUT;
    while (!(*rcc_cr & RCC_CR_PLLRDY) && --t);
    if (!(*rcc_cr & RCC_CR_PLLRDY))
        return;                 // stay on HSI at 8 MHz

    // 7. High-driver mode: required for SYSCLK > 108 MHz (GD32F30x RM §7)
    *pmu_ctl |= PMU_CTL_HDEN;
    volatile uint32_t *pmu_cs = gd32_reg(GD32_PMU, PMU_CS);
    t = TIMEOUT;
    while (!(*pmu_cs & PMU_CS_HDRF) && --t);
    if (!(*pmu_cs & PMU_CS_HDRF))
        return;                 // stay on HSI at 8 MHz

    *pmu_ctl |= PMU_CTL_HDS;
    t = TIMEOUT;
    while (!(*pmu_cs & PMU_CS_HDSRF) && --t);
    if (!(*pmu_cs & PMU_CS_HDSRF))
        return;                 // stay on HSI at 8 MHz

    // 8. Switch SYSCLK to PLL (with timeout)
    *rcc_cfg = (*rcc_cfg & ~3u) | RCC_CFGR_SW_PLL;
    t = TIMEOUT;
    while ((*rcc_cfg & (3u << 2)) != RCC_CFGR_SWS_PLL && --t);

    SystemCoreClock = GD32_CORE_HZ;
}
