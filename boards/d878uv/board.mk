# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# AnyTone AT-D878UVII Plus (handheld): GD32F303VG (1 MB flash, 96 KB SRAM) + SCT3258 DMR baseband + AT1846S RF chip +
# ST7735S-class 160x128 panel on an 8080 bus + 2 Gbit SPI NAND. Pin map: docs/testing/d878uv-bringup.md section 4.
# Transmit on both bands (board.c; D878UV_TX=0 builds a receive-only image, txguard.h)
PLATFORM   := gd32f30x
MCU        := gd32f303
# The image starts where the vendor bootloader starts the application (the stock 4.00 .CDI's load address)
APP_BASE   := 0x08004000
BOARD_T_NAME := AT-D878UV
# Bench knobs, e.g. D878UV_DEFS=-DD878UV_MADCTL_XOR=0xC8 to try a display orientation
D878UV_DEFS ?=
MCU_DEFS   += $(D878UV_DEFS)
# Task stacks as the other GD32F303 board's until make stack-check sizes this board's chains
MCU_DEFS   += -DUI_TASK_STACK_WORDS=538 -DSTART_TASK_STACK=720 -DRADIO_TASK_STACK=642 -DHOSTLINK_TASK_STACK=612
BOARD_DIRS := boards/d878uv boards/anytone_family drivers/display/st7735 drivers/flash/spi_nand drivers/input/quadrature drivers/modem/sct drivers/rf/at1846s drivers/rf/rfbus drivers/rf/subaudio
# The core's storage on the NAND, with CONFIG_NAND_STORAGE
BOARD_NAND_DIRS := drivers/flash/nand_sectors drivers/flash/nand_blocks
# The 160x128 panel in 16 colors: the 4 bpp frame buffer is 10240 B and 128 rows
MCU_DEFS   += -DGFX_INDEXED=1 -DGFX_FB_BYTES=10240u -DGFX_MAX_ROWS=128u
# Hardware traits (hal/hal_traits.h): the SCT3258 is a packet modem that plays the voice
BOARD_PACKET_MODEM := y
