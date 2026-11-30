# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# GD32F30x: arm-none-eabi GCC, Cortex-M4F hard float, bare-metal (no ST HAL), FreeRTOS CM4F port.
# The GD32F30x is register-compatible with STM32F103 for GPIO/USART/SPI/I2C (GD32F30x Reference Manual).
# We drive peripherals directly (platform/gd32f30x/platform.h) so there is no vendor HAL dependency.
ARM_GCC_DIR ?= $(firstword $(wildcard $(HOME)/opt/arm-gnu-toolchain-*-arm-none-eabi/bin/) /usr/bin/)
CROSS ?= $(ARM_GCC_DIR)arm-none-eabi-
CC := $(CROSS)gcc
OBJCOPY := $(CROSS)objcopy
SIZE := $(CROSS)size

CPUFLAGS := -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard
# Stack overhead: same calculation as stm32f4 (CM4F with FPU lazy stacking, FreeRTOS CM4F port)
STACK_OVERHEAD := 208

CMSIS_CORE := third_party/cmsis-core
RTOS       := third_party/FreeRTOS-Kernel

ifeq ($(MCU),gd32f303)
MCU_DEFS += -DGD32F303xx
# GD32F30x startup file: same vector table layout as STM32F103 (identical Cortex-M4 start-up sequence).
# We supply our own since there is no cmsis-device-gd32f30x in third_party.
MCU_STARTUP := platform/gd32f30x/startup_gd32f303.s
else
$(error boards/$(BOARD)/board.mk: MCU must name a supported part (gd32f303), not "$(MCU)")
endif
$(if $(HSE_VALUE),,$(error boards/$(BOARD)/board.mk: HSE_VALUE (crystal Hz) is missing))
$(if $(APP_BASE),,$(error boards/$(BOARD)/board.mk: APP_BASE (image base address) is missing))

# VTOR at the image base (no ST HAL macro available; set it directly in sysboot.c)
MCU_DEFS += -DHSE_VALUE=$(HSE_VALUE) -DAPP_BASE=$(APP_BASE)u
# CCM is not present on GD32F30x; use ordinary SRAM sections
MCU_DEFS += -DRFOUNDRY_CPU_RAM_SECTION='".bss"' -DRFOUNDRY_CPU_RAM_NOINIT_SECTION='".noinit"'
LDSCRIPT ?= boards/$(BOARD)/memory.ld

PLATFORM_DIRS := platform/gd32f30x
PLATFORM_INC  := -I$(CMSIS_CORE)/Include -I$(RTOS)/include -I$(RTOS)/portable/GCC/ARM_CM4F

PLATFORM_3P_SRC := $(MCU_STARTUP) \
	$(RTOS)/tasks.c $(RTOS)/queue.c $(RTOS)/list.c $(RTOS)/timers.c $(RTOS)/event_groups.c \
	$(RTOS)/portable/GCC/ARM_CM4F/port.c $(RTOS)/portable/MemMang/heap_4.c
