/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 The RadioFoundry Authors */
/* GD32F303 startup file: vector table + Reset_Handler reset routine.                       */
/* The GD32F303 vector table is identical in structure to STM32F103 (Cortex-M4, same IRQs) */
/* but with GD32-specific peripheral interrupts above 59.  We handle the first 68 (enough   */
/* for GPIO / USART / SPI / TIM / DMA used by boards/djmd5).                                */

    .syntax unified
    .cpu cortex-m4
    .fpu softvfp
    .thumb

    .global g_pfnVectors
    .global Default_Handler

/* Linker symbols */
    .word _sidata   /* start of .data in flash  */
    .word _sdata    /* start of .data in RAM    */
    .word _edata    /* end   of .data in RAM    */
    .word _sbss     /* start of .bss            */
    .word _ebss     /* end   of .bss            */

    .section .text.Reset_Handler
    .weak Reset_Handler
    .type Reset_Handler, %function
Reset_Handler:
    /* Relocate the vector table to our application base.
     * The stock bootloader leaves VTOR pointing at 0x08000000; we must
     * update it before any exception or interrupt can fire correctly.
     * VTOR is at 0xE000ED08 (SCB base 0xE000ED00 + 0x08). */
    ldr r0, =0xE000ED08
    ldr r1, =g_pfnVectors
    str r1, [r0]

    /* copy .data from flash to RAM */
    ldr r0, =_sidata
    ldr r1, =_sdata
    ldr r2, =_edata
    b   .cpy_check
.cpy_loop:
    ldr r3, [r0], #4
    str r3, [r1], #4
.cpy_check:
    cmp r1, r2
    bcc .cpy_loop

    /* zero .bss */
    ldr r1, =_sbss
    ldr r2, =_ebss
    movs r3, #0
    b   .bss_check
.bss_loop:
    str r3, [r1], #4
.bss_check:
    cmp r1, r2
    bcc .bss_loop

    /* Call platform clock init then main */
    bl  gd32_clock_init
    bl  main
    b   .

    .size Reset_Handler, .-Reset_Handler

    .section .text.Default_Handler,"ax",%progbits
    .weak  Default_Handler
    .thumb_func
Default_Handler:
    b   Default_Handler
    .size Default_Handler, .-Default_Handler

/* Vector table */
    .section .isr_vector,"a",%progbits
    .type g_pfnVectors, %object
    .size g_pfnVectors, .-g_pfnVectors
g_pfnVectors:
    .word   _estack
    .word   Reset_Handler
    .word   NMI_Handler
    .word   HardFault_Handler
    .word   MemManage_Handler
    .word   BusFault_Handler
    .word   UsageFault_Handler
    .word   0
    .word   0
    .word   0
    .word   0
    .word   SVC_Handler
    .word   DebugMon_Handler
    .word   0
    .word   PendSV_Handler
    .word   SysTick_Handler
    /* External interrupts 0-67 */
    .word   WWDGT_IRQHandler
    .word   LVD_IRQHandler
    .word   TAMPER_IRQHandler
    .word   RTC_IRQHandler
    .word   FMC_IRQHandler
    .word   RCU_IRQHandler
    .word   EXTI0_IRQHandler
    .word   EXTI1_IRQHandler
    .word   EXTI2_IRQHandler
    .word   EXTI3_IRQHandler
    .word   EXTI4_IRQHandler
    .word   DMA0_Channel0_IRQHandler
    .word   DMA0_Channel1_IRQHandler
    .word   DMA0_Channel2_IRQHandler
    .word   DMA0_Channel3_IRQHandler
    .word   DMA0_Channel4_IRQHandler
    .word   DMA0_Channel5_IRQHandler
    .word   DMA0_Channel6_IRQHandler
    .word   ADC0_1_IRQHandler
    .word   USBD_HP_CAN0_TX_IRQHandler
    .word   USBD_LP_CAN0_RX0_IRQHandler
    .word   CAN0_RX1_IRQHandler
    .word   CAN0_EWMC_IRQHandler
    .word   EXTI5_9_IRQHandler
    .word   TIMER0_BRK_IRQHandler
    .word   TIMER0_UP_IRQHandler
    .word   TIMER0_TRG_CMT_IRQHandler
    .word   TIMER0_Channel_IRQHandler
    .word   TIMER1_IRQHandler
    .word   TIMER2_IRQHandler
    .word   TIMER3_IRQHandler
    .word   I2C0_EV_IRQHandler
    .word   I2C0_ER_IRQHandler
    .word   I2C1_EV_IRQHandler
    .word   I2C1_ER_IRQHandler
    .word   SPI0_IRQHandler
    .word   SPI1_IRQHandler
    .word   USART0_IRQHandler
    .word   USART1_IRQHandler
    .word   USART2_IRQHandler
    .word   EXTI10_15_IRQHandler
    .word   RTC_Alarm_IRQHandler
    .word   USBD_WKUP_IRQHandler
    .word   TIMER7_BRK_IRQHandler
    .word   TIMER7_UP_IRQHandler
    .word   TIMER7_TRG_CMT_IRQHandler
    .word   TIMER7_Channel_IRQHandler
    .word   ADC2_IRQHandler
    .word   EXMC_IRQHandler
    .word   SDIO_IRQHandler
    .word   TIMER4_IRQHandler
    .word   SPI2_IRQHandler
    .word   UART3_IRQHandler
    .word   UART4_IRQHandler
    .word   TIMER5_IRQHandler
    .word   TIMER6_IRQHandler
    .word   DMA1_Channel0_IRQHandler
    .word   DMA1_Channel1_IRQHandler
    .word   DMA1_Channel2_IRQHandler
    .word   DMA1_Channel3_4_IRQHandler

/* Weak aliases so boards only define the ones they use.
 * .thumb_set (not .set) ensures the alias inherits the Thumb interwork bit,
 * so every handler pointer in the vector table has bit 0 = 1 as required
 * by the ARM Architecture Reference Manual. */
    .macro WEAK_IRQ name
    .weak       \name
    .thumb_set  \name, Default_Handler
    .endm

    WEAK_IRQ NMI_Handler
    WEAK_IRQ HardFault_Handler
    WEAK_IRQ MemManage_Handler
    WEAK_IRQ BusFault_Handler
    WEAK_IRQ UsageFault_Handler
    WEAK_IRQ SVC_Handler
    WEAK_IRQ DebugMon_Handler
    WEAK_IRQ PendSV_Handler
    WEAK_IRQ SysTick_Handler
    WEAK_IRQ WWDGT_IRQHandler
    WEAK_IRQ LVD_IRQHandler
    WEAK_IRQ TAMPER_IRQHandler
    WEAK_IRQ RTC_IRQHandler
    WEAK_IRQ FMC_IRQHandler
    WEAK_IRQ RCU_IRQHandler
    WEAK_IRQ EXTI0_IRQHandler
    WEAK_IRQ EXTI1_IRQHandler
    WEAK_IRQ EXTI2_IRQHandler
    WEAK_IRQ EXTI3_IRQHandler
    WEAK_IRQ EXTI4_IRQHandler
    WEAK_IRQ DMA0_Channel0_IRQHandler
    WEAK_IRQ DMA0_Channel1_IRQHandler
    WEAK_IRQ DMA0_Channel2_IRQHandler
    WEAK_IRQ DMA0_Channel3_IRQHandler
    WEAK_IRQ DMA0_Channel4_IRQHandler
    WEAK_IRQ DMA0_Channel5_IRQHandler
    WEAK_IRQ DMA0_Channel6_IRQHandler
    WEAK_IRQ ADC0_1_IRQHandler
    WEAK_IRQ USBD_HP_CAN0_TX_IRQHandler
    WEAK_IRQ USBD_LP_CAN0_RX0_IRQHandler
    WEAK_IRQ CAN0_RX1_IRQHandler
    WEAK_IRQ CAN0_EWMC_IRQHandler
    WEAK_IRQ EXTI5_9_IRQHandler
    WEAK_IRQ TIMER0_BRK_IRQHandler
    WEAK_IRQ TIMER0_UP_IRQHandler
    WEAK_IRQ TIMER0_TRG_CMT_IRQHandler
    WEAK_IRQ TIMER0_Channel_IRQHandler
    WEAK_IRQ TIMER1_IRQHandler
    WEAK_IRQ TIMER2_IRQHandler
    WEAK_IRQ TIMER3_IRQHandler
    WEAK_IRQ I2C0_EV_IRQHandler
    WEAK_IRQ I2C0_ER_IRQHandler
    WEAK_IRQ I2C1_EV_IRQHandler
    WEAK_IRQ I2C1_ER_IRQHandler
    WEAK_IRQ SPI0_IRQHandler
    WEAK_IRQ SPI1_IRQHandler
    WEAK_IRQ USART0_IRQHandler
    WEAK_IRQ USART1_IRQHandler
    WEAK_IRQ USART2_IRQHandler
    WEAK_IRQ EXTI10_15_IRQHandler
    WEAK_IRQ RTC_Alarm_IRQHandler
    WEAK_IRQ USBD_WKUP_IRQHandler
    WEAK_IRQ TIMER7_BRK_IRQHandler
    WEAK_IRQ TIMER7_UP_IRQHandler
    WEAK_IRQ TIMER7_TRG_CMT_IRQHandler
    WEAK_IRQ TIMER7_Channel_IRQHandler
    WEAK_IRQ ADC2_IRQHandler
    WEAK_IRQ EXMC_IRQHandler
    WEAK_IRQ SDIO_IRQHandler
    WEAK_IRQ TIMER4_IRQHandler
    WEAK_IRQ SPI2_IRQHandler
    WEAK_IRQ UART3_IRQHandler
    WEAK_IRQ UART4_IRQHandler
    WEAK_IRQ TIMER5_IRQHandler
    WEAK_IRQ TIMER6_IRQHandler
    WEAK_IRQ DMA1_Channel0_IRQHandler
    WEAK_IRQ DMA1_Channel1_IRQHandler
    WEAK_IRQ DMA1_Channel2_IRQHandler
    WEAK_IRQ DMA1_Channel3_4_IRQHandler
