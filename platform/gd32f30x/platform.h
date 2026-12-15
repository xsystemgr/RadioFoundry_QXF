// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x platform: GigaDevice Cortex-M4, STM32F103-register-compatible SoC used in the Alinco DJ-MD5.
// Peripheral map from GD32F30x_Datasheet_Rev2.1 (not checked in; keep clean).
#ifndef PLATFORM_GD32F30X_H
#define PLATFORM_GD32F30X_H

#include <stdint.h>
#include <stdbool.h>

// --- Core clock -------------------------------------------------------
// DJ-MD5: 8 MHz HSE × PLL = 120 MHz (the GD32F30x's max; stock firmware configures this)
#define GD32_CORE_HZ    120000000u

// --- GPIO base addresses (identical to STM32F1 / GD32F10x layout) -----
#define GD32_GPIO_A     0x40010800u
#define GD32_GPIO_B     0x40010C00u
#define GD32_GPIO_C     0x40011000u
#define GD32_GPIO_D     0x40011400u
#define GD32_GPIO_E     0x40011800u

// --- GPIO register offsets (GD32F30x Reference Manual, §8) ------------
// Each port: CRL (pins 0-7 config), CRH (pins 8-15), IDR, ODR, BSRR, BRR, LCKR
#define GPIO_CRL        0x00u   // config low  (pins 0–7):  CNF[1:0] | MODE[1:0] per pin
#define GPIO_CRH        0x04u   // config high (pins 8–15)
#define GPIO_IDR        0x08u   // input data
#define GPIO_ODR        0x0Cu   // output data
#define GPIO_BSRR       0x10u   // bit set/reset (high 16 = reset, low 16 = set)
#define GPIO_BRR        0x14u   // bit reset only

// CRL/CRH MODE bits: 00=input, 01=10 MHz out, 10=2 MHz out, 11=50 MHz out
#define GPIO_MODE_INPUT     0x0u
#define GPIO_MODE_OUT_50    0x3u
// CRL/CRH CNF bits (output): 00=push-pull, 01=open-drain, 10=AF push-pull, 11=AF open-drain
#define GPIO_CNF_PP         0x0u
#define GPIO_CNF_AF_PP      0x2u
// CRL/CRH CNF bits (input): 00=analog, 01=floating, 10=pull (ODR sets up/down), 11=reserved
#define GPIO_CNF_FLOAT      0x1u
#define GPIO_CNF_PULL       0x2u

// --- RCC (clocks, same layout as GD32F10x / STM32F1) -----------------
#define GD32_FWDGT      0x40003000u     // Free Watchdog Timer (APB1)
#define GD32_RCC        0x40021000u
#define RCC_CR          0x00u
#define RCC_CFGR        0x04u
#define RCC_CIR         0x08u
#define RCC_APB2RSTR    0x0Cu
#define RCC_APB1RSTR    0x10u
#define RCC_AHBENR      0x14u
#define RCC_APB2ENR     0x18u
#define RCC_APB1ENR     0x1Cu

// APB2ENR clock bits
#define RCC_APB2ENR_AFIOEN    (1u << 0)
#define RCC_APB2ENR_IOPAEN    (1u << 2)
#define RCC_APB2ENR_IOPBEN    (1u << 3)
#define RCC_APB2ENR_IOPCEN    (1u << 4)
#define RCC_APB2ENR_IOPDEN    (1u << 5)
#define RCC_APB2ENR_IOPEEN    (1u << 6)

// --- USART (APB2: USART1; APB1: USART2/3) ----------------------------
#define GD32_USART1     0x40013800u
#define GD32_USART2     0x40004400u
#define GD32_USART3     0x40004800u
#define USART_SR        0x00u
#define USART_DR        0x04u
#define USART_BRR       0x08u
#define USART_CR1       0x0Cu
#define USART_CR2       0x10u
#define USART_CR3       0x14u
#define USART_SR_RXNE   (1u << 5)
#define USART_SR_TXE    (1u << 7)
#define USART_SR_TC     (1u << 6)
#define USART_CR1_UE    (1u << 13)
#define USART_CR1_RE    (1u << 2)
#define USART_CR1_TE    (1u << 3)

// APB2ENR USART1 enable bit (bit 14, GD32F30x RM §5.3.5)
#define RCC_APB2ENR_USART1EN  (1u << 14)

// --- Debug UART (USART1, PA9=TX) — polling, no interrupts, no DMA ----
// Enabled only when CONFIG_DEBUG_UART is set in config.h / board config.
// Baud rate is set to 115200 at 120 MHz APB2 (BRR = 0x0412).
// Use gd32_uart_debug_init() once before the scheduler, then
// gd32_uart_debug_puts() / gd32_uart_debug_puthex() anywhere.
void gd32_uart_debug_init(void);
void gd32_uart_debug_puts(const char *s);
void gd32_uart_debug_puthex(uint32_t v);  // 8-digit hex, no prefix

// --- SPI (APB2: SPI1; APB1: SPI2/3) ----------------------------------
#define GD32_SPI1       0x40013000u
#define GD32_SPI2       0x40003800u
#define SPI_CR1         0x00u
#define SPI_CR2         0x04u
#define SPI_SR          0x08u
#define SPI_DR          0x0Cu
#define SPI_CR1_SPE     (1u << 6)
#define SPI_CR1_MSTR    (1u << 2)
#define SPI_CR1_BR_DIV2 (0u << 3)
#define SPI_CR1_BR_DIV4 (1u << 3)
#define SPI_SR_TXE      (1u << 1)
#define SPI_SR_RXNE     (1u << 0)
#define SPI_SR_BSY      (1u << 7)

// --- PMU (Power Management Unit, APB1) --------------------------------
// The GD32F30x core needs high-driver mode for SYSCLK above 108 MHz
// (GD32F30x User Manual, RCU + PMU chapters).
#define GD32_PMU        0x40007000u
#define PMU_CTL         0x00u
#define PMU_CS          0x04u
#define PMU_CTL_LDOVS_MASK   (3u << 14)
#define PMU_CTL_LDOVS_HIGH   (3u << 14)   // highest LDO output for 120 MHz
#define PMU_CTL_HDEN         (1u << 16)   // high-driver mode enable
#define PMU_CTL_HDS          (1u << 17)   // high-driver mode switch
#define PMU_CS_HDRF          (1u << 16)   // HDEN ready flag
#define PMU_CS_HDSRF         (1u << 17)   // HDS ready flag

// APB1ENR bits
#define RCC_APB1ENR_PMUEN    (1u << 28)

// --- I2C (APB1) -------------------------------------------------------
#define GD32_I2C1       0x40005400u
#define GD32_I2C2       0x40005800u

// --- Systick / NVIC (Cortex-M4 standard) -----------------------------
#define GD32_SYSTICK    0xE000E010u
#define GD32_NVIC       0xE000E100u
#define SCB_VTOR        (*(volatile uint32_t *)0xE000ED08u)

// --- inline register helpers ------------------------------------------
static inline volatile uint32_t *gd32_reg(uint32_t base, uint32_t off)
{
    return (volatile uint32_t *)(base + off);
}
#define GD32_REG(base, off) (*gd32_reg((base), (off)))

// --- GPIO API ---------------------------------------------------------
// pin = 0-15 within the given port base
void gd32_pin_output(uint32_t port, unsigned pin);
void gd32_pin_output_af(uint32_t port, unsigned pin);
void gd32_pin_input_float(uint32_t port, unsigned pin);
void gd32_pin_input_pullup(uint32_t port, unsigned pin);
void gd32_pin_input_pulldown(uint32_t port, unsigned pin);
void gd32_pin_write(uint32_t port, unsigned pin, bool level);
bool gd32_pin_read(uint32_t port, unsigned pin);
void gd32_port_write(uint32_t port, uint16_t set_mask, uint16_t clr_mask);
uint16_t gd32_port_read(uint32_t port);

// --- IRQ helpers (Cortex-M4 PRIMASK) ----------------------------------
static inline uint32_t gd32_irq_save(void)
{
    uint32_t s;
    __asm volatile ("mrs %0, primask\n cpsid i" : "=r"(s) :: "memory");
    return s;
}
static inline void gd32_irq_restore(uint32_t s)
{
    __asm volatile ("msr primask, %0" :: "r"(s) : "memory");
}

// --- Clock init -------------------------------------------------------
// Called from main() before FreeRTOS starts: configure PLL for GD32_CORE_HZ.
void gd32_clock_init(void);
void gd32_time_init(void);      // start DWT cycle counter for hal_millis/hal_micros

// --- Delay ------------------------------------------------------------
void gd32_delay_us(uint32_t us);
void gd32_delay_ms(uint32_t ms);

extern uint32_t SystemCoreClock;

#endif // PLATFORM_GD32F30X_H
