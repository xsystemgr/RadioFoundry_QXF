// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// GD32F30x debug UART: polling TX on USART1 (PA9), 115200 8N1 at 120 MHz APB2.
//
// Purpose: bring-up diagnostics before or during FreeRTOS startup.
// No IRQ, no DMA, no RTOS dependency.  Call gd32_uart_debug_init() once
// (before or after gd32_clock_init()), then gd32_uart_debug_puts() anywhere.
//
// Pin: PA9 → USART1 TX (AF push-pull, 50 MHz).
// Connect a 3.3 V USB-serial adapter to PA9 (and GND), open at 115200 baud.
// PA10 (RX) is not configured — TX-only is enough for diagnostics.
//
// Guard: compiled only when CONFIG_DEBUG_UART is defined non-zero in config.h
// or when the board sets DJMD5_CHECKPOINT.

#include "config.h"
#include "platform.h"

#if CONFIG_DEBUG_UART || defined(DJMD5_CHECKPOINT)

// BRR for 115200 baud at 120 MHz APB2 (16x oversampling):
//   120 000 000 / 115 200 = 1041.67  → mantissa=1041 (0x411), fraction=11 (0xB)
//   BRR = (mantissa << 4) | fraction = 0x4110 | 0xB = 0x411B
// Ref: GD32F30x RM §26.3.3 baud rate calculation.
#define DEBUG_UART_BRR  0x411Bu

static void uart_putc(char c)
{
    // Wait for TXE (transmit data register empty) before writing
    while (!(GD32_REG(GD32_USART1, USART_SR) & USART_SR_TXE)) {}
    GD32_REG(GD32_USART1, USART_DR) = (uint8_t)c;
}

void gd32_uart_debug_init(void)
{
    // 1. Enable APB2 clocks for AFIO, GPIOA, USART1 (must be done before
    //    configuring any of those peripherals — GD32F30x RM §5.3.5).
    GD32_REG(GD32_RCC, RCC_APB2ENR) |= RCC_APB2ENR_AFIOEN
                                      | RCC_APB2ENR_IOPAEN
                                      | RCC_APB2ENR_USART1EN;

    // 2. Configure PA9 as USART1_TX: AF push-pull, 50 MHz output.
    //    CRH bits [7:4] cover PA9 (pin 9 → high register, nibble index 1).
    //    nibble = MODE[1:0] | CNF[1:0] = 0b11 | (0b10 << 2) = 0xB
    volatile uint32_t *crh = gd32_reg(GD32_GPIO_A, GPIO_CRH);
    *crh = (*crh & ~(0xFu << 4)) | (0xBu << 4);    // PA9: AF PP 50 MHz

    // 3. Set baud rate, then enable TX and the USART.
    //    CR1: TE=1 (transmitter enable), UE=1 (USART enable); 8N1 is the default.
    GD32_REG(GD32_USART1, USART_BRR) = DEBUG_UART_BRR;
    GD32_REG(GD32_USART1, USART_CR1) = USART_CR1_TE | USART_CR1_UE;
}

void gd32_uart_debug_puts(const char *s)
{
    for (; *s; s++) {
        if (*s == '\n') {
            uart_putc('\r');
        }
        uart_putc(*s);
    }
}

void gd32_uart_debug_puthex(uint32_t v)
{
    static const char hex[] = "0123456789ABCDEF";
    for (int i = 28; i >= 0; i -= 4) {
        uart_putc(hex[(v >> i) & 0xFu]);
    }
}

#endif // CONFIG_DEBUG_UART || DJMD5_CHECKPOINT
