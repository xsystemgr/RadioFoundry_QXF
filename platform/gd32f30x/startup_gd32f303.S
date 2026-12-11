/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* GD32F303 startup: vector table and reset handler.                                        */
/* The reset handler sets up the main stack pointer, enables the FPU (required when         */
/* compiled with -mfloat-abi=hard), clears pending interrupts left by the bootloader,       */
/* relocates VTOR, copies .data, zeroes .bss, and calls main().                            */
/* Important: board_reset_early() is called before .bss is cleared so it can safely        */
/* drive GPIO with no RAM dependency (register writes only, no global variables).           */

    .syntax unified
    .cpu cortex-m4
    .fpu fpv4-sp-d16
    .thumb

    .global g_pfnVectors
    .global Default_Handler
    .global Reset_Handler

/* Linker symbols from memory.ld */
    .extern _sidata   /* LMA: start of .data initializers in flash   */
    .extern _sdata    /* VMA: start of .data in RAM                  */
    .extern _edata    /* VMA: end   of .data in RAM                  */
    .extern _sbss     /* start of .bss in RAM                        */
    .extern _ebss     /* end   of .bss in RAM                        */
    .extern _estack   /* top of RAM = initial MSP                    */

/* ---------------------------------------------------------------------------
 * Default_Handler: infinite loop for unhandled exceptions
 * --------------------------------------------------------------------------- */
    .section .text.Default_Handler,"ax",%progbits
    .weak  Default_Handler
    .thumb_func
Default_Handler:
    b Default_Handler
    .size Default_Handler, .-Default_Handler

/* ---------------------------------------------------------------------------
 * Reset_Handler
 * The bootloader (at 0x08000000) jumps here.  We must not assume any register
 * state except that the core is in Thumb, privileged Thread mode.
 * --------------------------------------------------------------------------- */
    .section .text.Reset_Handler,"ax",%progbits
    .weak  Reset_Handler
    .thumb_func
    .type  Reset_Handler, %function
Reset_Handler:
    /* 1. Load the application's own MSP from the vector table's first word.
     *    The bootloader may have left MSP pointing somewhere inside its own
     *    stack; we must own the stack before we touch .bss or the heap.      */
    ldr  r0, =_estack
    msr  msp, r0
    isb

    /* 2. Enable the Cortex-M4 FPU (CP10 + CP11 full access).
     *    REQUIRED when compiled with -mfloat-abi=hard: the first FPU
     *    instruction before this write triggers a UsageFault → HardFault.
     *    SCB->CPACR is at 0xE000ED88.                                        */
    ldr  r0, =0xE000ED88
    ldr  r1, [r0]
    orr  r1, r1, #(0xF << 20)   /* CP10[21:20]=11, CP11[23:22]=11            */
    str  r1, [r0]
    dsb
    isb

    /* 3. Relocate VTOR to our application's vector table.
     *    VTOR is SCB+0x08 = 0xE000ED08.                                      */
    ldr  r0, =0xE000ED08
    ldr  r1, =g_pfnVectors
    str  r1, [r0]
    dsb

    /* 4. Disable interrupts and clear any pending state left by the bootloader.
     *    Clearing NVIC->ICER[0..7] and NVIC->ICPR[0..7] covers all 240
     *    possible external interrupts on a Cortex-M4.                         */
    cpsid  i
    ldr    r0, =0xE000E180        /* NVIC->ICER[0]                            */
    ldr    r1, =0xE000E280        /* NVIC->ICPR[0]                            */
    ldr    r2, =0xFFFFFFFF
    mov    r3, #8
.nvic_loop:
    str    r2, [r0], #4           /* disable and clear 32 IRQs at a time      */
    str    r2, [r1], #4
    subs   r3, r3, #1
    bne    .nvic_loop

    /* 5. board_reset_early(): drive transmitter-safe pin levels before any
     *    RAM section is set up.  The implementation must only write peripheral
     *    registers (GPIO BSRR/BRR), never read or write RAM-backed variables. */
    bl   board_reset_early

    /* 6. Copy .data from flash to RAM */
    ldr  r0, =_sidata
    ldr  r1, =_sdata
    ldr  r2, =_edata
    b    .cpy_check
.cpy_loop:
    ldr  r3, [r0], #4
    str  r3, [r1], #4
.cpy_check:
    cmp  r1, r2
    bcc  .cpy_loop

    /* 7. Zero .bss (.noinit is excluded from _sbss/_ebss by memory.ld)       */
    ldr  r1, =_sbss
    ldr  r2, =_ebss
    movs r3, #0
    b    .bss_check
.bss_loop:
    str  r3, [r1], #4
.bss_check:
    cmp  r1, r2
    bcc  .bss_loop

    /* 8. Re-enable interrupts (RTOS masks by BASEPRI, not PRIMASK)            */
    cpsie  i

    /* 9. Call main() — which calls gd32_clock_init(), then FreeRTOS          */
    bl   main
    b    .
    .size Reset_Handler, .-Reset_Handler

/* ---------------------------------------------------------------------------
 * Weak aliases for all GD32F303 exception / IRQ handlers.
 * A driver or the platform layer may override any of these by providing a
 * non-weak definition with the same name.
 * --------------------------------------------------------------------------- */
    .macro  WEAK_HANDLER  name
    .weak   \name
    .thumb_set \name, Default_Handler
    .endm

    WEAK_HANDLER  NMI_Handler
    WEAK_HANDLER  HardFault_Handler
    WEAK_HANDLER  MemManage_Handler
    WEAK_HANDLER  BusFault_Handler
    WEAK_HANDLER  UsageFault_Handler
    WEAK_HANDLER  SVC_Handler
    WEAK_HANDLER  DebugMon_Handler
    WEAK_HANDLER  PendSV_Handler
    WEAK_HANDLER  SysTick_Handler
    /* GD32F303 peripheral IRQs */
    WEAK_HANDLER  WWDGT_IRQHandler
    WEAK_HANDLER  LVD_IRQHandler
    WEAK_HANDLER  TAMPER_IRQHandler
    WEAK_HANDLER  RTC_IRQHandler
    WEAK_HANDLER  FMC_IRQHandler
    WEAK_HANDLER  RCU_CTC_IRQHandler
    WEAK_HANDLER  EXTI0_IRQHandler
    WEAK_HANDLER  EXTI1_IRQHandler
    WEAK_HANDLER  EXTI2_IRQHandler
    WEAK_HANDLER  EXTI3_IRQHandler
    WEAK_HANDLER  EXTI4_IRQHandler
    WEAK_HANDLER  DMA0_Channel0_IRQHandler
    WEAK_HANDLER  DMA0_Channel1_IRQHandler
    WEAK_HANDLER  DMA0_Channel2_IRQHandler
    WEAK_HANDLER  DMA0_Channel3_IRQHandler
    WEAK_HANDLER  DMA0_Channel4_IRQHandler
    WEAK_HANDLER  DMA0_Channel5_IRQHandler
    WEAK_HANDLER  DMA0_Channel6_IRQHandler
    WEAK_HANDLER  ADC0_1_IRQHandler
    WEAK_HANDLER  USBD_HP_CAN0_TX_IRQHandler
    WEAK_HANDLER  USBD_LP_CAN0_RX0_IRQHandler
    WEAK_HANDLER  CAN0_RX1_IRQHandler
    WEAK_HANDLER  CAN0_EWMC_IRQHandler
    WEAK_HANDLER  EXTI5_9_IRQHandler
    WEAK_HANDLER  TIMER0_BRK_IRQHandler
    WEAK_HANDLER  TIMER0_UP_IRQHandler
    WEAK_HANDLER  TIMER0_TRG_CMT_IRQHandler
    WEAK_HANDLER  TIMER0_Channel_IRQHandler
    WEAK_HANDLER  TIMER1_IRQHandler
    WEAK_HANDLER  TIMER2_IRQHandler
    WEAK_HANDLER  TIMER3_IRQHandler
    WEAK_HANDLER  I2C0_EV_IRQHandler
    WEAK_HANDLER  I2C0_ER_IRQHandler
    WEAK_HANDLER  I2C1_EV_IRQHandler
    WEAK_HANDLER  I2C1_ER_IRQHandler
    WEAK_HANDLER  SPI0_IRQHandler
    WEAK_HANDLER  SPI1_IRQHandler
    WEAK_HANDLER  USART0_IRQHandler
    WEAK_HANDLER  USART1_IRQHandler
    WEAK_HANDLER  USART2_IRQHandler
    WEAK_HANDLER  EXTI10_15_IRQHandler
    WEAK_HANDLER  RTC_Alarm_IRQHandler
    WEAK_HANDLER  USBD_WKUP_IRQHandler
    WEAK_HANDLER  TIMER7_BRK_IRQHandler
    WEAK_HANDLER  TIMER7_UP_IRQHandler
    WEAK_HANDLER  TIMER7_TRG_CMT_IRQHandler
    WEAK_HANDLER  TIMER7_Channel_IRQHandler
    WEAK_HANDLER  ADC2_IRQHandler
    WEAK_HANDLER  EXMC_IRQHandler
    WEAK_HANDLER  SDIO_IRQHandler
    WEAK_HANDLER  TIMER4_IRQHandler
    WEAK_HANDLER  SPI2_IRQHandler
    WEAK_HANDLER  UART3_IRQHandler
    WEAK_HANDLER  UART4_IRQHandler
    WEAK_HANDLER  TIMER5_IRQHandler
    WEAK_HANDLER  TIMER6_IRQHandler
    WEAK_HANDLER  DMA1_Channel0_IRQHandler
    WEAK_HANDLER  DMA1_Channel1_IRQHandler
    WEAK_HANDLER  DMA1_Channel2_IRQHandler
    WEAK_HANDLER  DMA1_Channel3_4_IRQHandler

/* ---------------------------------------------------------------------------
 * Vector table — must be first in flash at APP_BASE (memory.ld .isr_vector)
 * --------------------------------------------------------------------------- */
    .section .isr_vector,"a",%progbits
    .type g_pfnVectors, %object
g_pfnVectors:
    .word _estack                       /* initial MSP                         */
    .word Reset_Handler
    .word NMI_Handler
    .word HardFault_Handler
    .word MemManage_Handler
    .word BusFault_Handler
    .word UsageFault_Handler
    .word 0
    .word 0
    .word 0
    .word 0
    .word SVC_Handler
    .word DebugMon_Handler
    .word 0
    .word PendSV_Handler
    .word SysTick_Handler
    /* GD32F303 peripheral IRQs (identical to STM32F103 layout through IRQ59) */
    .word WWDGT_IRQHandler
    .word LVD_IRQHandler
    .word TAMPER_IRQHandler
    .word RTC_IRQHandler
    .word FMC_IRQHandler
    .word RCU_CTC_IRQHandler
    .word EXTI0_IRQHandler
    .word EXTI1_IRQHandler
    .word EXTI2_IRQHandler
    .word EXTI3_IRQHandler
    .word EXTI4_IRQHandler
    .word DMA0_Channel0_IRQHandler
    .word DMA0_Channel1_IRQHandler
    .word DMA0_Channel2_IRQHandler
    .word DMA0_Channel3_IRQHandler
    .word DMA0_Channel4_IRQHandler
    .word DMA0_Channel5_IRQHandler
    .word DMA0_Channel6_IRQHandler
    .word ADC0_1_IRQHandler
    .word USBD_HP_CAN0_TX_IRQHandler
    .word USBD_LP_CAN0_RX0_IRQHandler
    .word CAN0_RX1_IRQHandler
    .word CAN0_EWMC_IRQHandler
    .word EXTI5_9_IRQHandler
    .word TIMER0_BRK_IRQHandler
    .word TIMER0_UP_IRQHandler
    .word TIMER0_TRG_CMT_IRQHandler
    .word TIMER0_Channel_IRQHandler
    .word TIMER1_IRQHandler
    .word TIMER2_IRQHandler
    .word TIMER3_IRQHandler
    .word I2C0_EV_IRQHandler
    .word I2C0_ER_IRQHandler
    .word I2C1_EV_IRQHandler
    .word I2C1_ER_IRQHandler
    .word SPI0_IRQHandler
    .word SPI1_IRQHandler
    .word USART0_IRQHandler
    .word USART1_IRQHandler
    .word USART2_IRQHandler
    .word EXTI10_15_IRQHandler
    .word RTC_Alarm_IRQHandler
    .word USBD_WKUP_IRQHandler
    .word TIMER7_BRK_IRQHandler
    .word TIMER7_UP_IRQHandler
    .word TIMER7_TRG_CMT_IRQHandler
    .word TIMER7_Channel_IRQHandler
    .word ADC2_IRQHandler
    .word EXMC_IRQHandler
    .word SDIO_IRQHandler
    .word TIMER4_IRQHandler
    .word SPI2_IRQHandler
    .word UART3_IRQHandler
    .word UART4_IRQHandler
    .word TIMER5_IRQHandler
    .word TIMER6_IRQHandler
    .word DMA1_Channel0_IRQHandler
    .word DMA1_Channel1_IRQHandler
    .word DMA1_Channel2_IRQHandler
    .word DMA1_Channel3_4_IRQHandler
    .size g_pfnVectors, .-g_pfnVectors
