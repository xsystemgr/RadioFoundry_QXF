# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Alinco DJ-MD5 (handheld), the AnyTone AT-D868UV rebadged: GD32F303VGT6 (1 MB flash, 96 KB SRAM) + SCT3258 DMR
# baseband + AT1846S RF chip + ST7735S-class 128x160 panel on an 8080 bus + 1 Gbit SPI NAND. Pin map:
# docs/spec/hardware-anytone.md section 4 (the 868 map; not confirmed on a DJ-MD5).
# Transmit on both bands (board.c; DJMD5_TX=0 builds a receive-only image, txguard.h)
PLATFORM   := gd32f30x
MCU        := gd32f303
# The image starts where the vendor bootloader starts the application (confirmed on the radio with the Alinco loader)
APP_BASE   := 0x08004000
BOARD_T_NAME := DJ-MD5
# Bench knobs, e.g. DJMD5_DEFS=-DDJMD5_MADCTL_XOR=0xC8 to try a display orientation
DJMD5_DEFS ?=
MCU_DEFS   += $(DJMD5_DEFS)
# Task stacks as the other GD32F303 board's until make stack-check sizes this board's chains
MCU_DEFS   += -DUI_TASK_STACK_WORDS=538 -DSTART_TASK_STACK=720 -DRADIO_TASK_STACK=642 -DHOSTLINK_TASK_STACK=612
BOARD_DIRS := boards/djmd5 boards/anytone_family drivers/display/st7735 drivers/flash/spi_nand drivers/input/quadrature drivers/audio/sample_tap drivers/bus/spi_gpio drivers/flash/nand_store drivers/modem/sct drivers/rf/at1846s drivers/rf/rfbus drivers/rf/subaudio
# The core's storage on the NAND, with CONFIG_NAND_STORAGE
BOARD_NAND_DIRS := drivers/flash/nand_sectors drivers/flash/nand_blocks
# The 128x160 panel driven in landscape, 16 colors: the 4 bpp frame buffer is 10240 B and 128 rows
# The 128x160 panel in 16 colors, the UI's x on its column axis (DJMD5_PORTRAIT, confirmed on the radio): the 4 bpp
# frame buffer is 10240 B and 160 rows. DJMD5_DEFS=-DDJMD5_PORTRAIT=0 builds the family's 160x128 layout instead
ifneq ($(findstring DJMD5_PORTRAIT=0,$(DJMD5_DEFS)),)
MCU_DEFS   += -DGFX_INDEXED=1 -DGFX_FB_BYTES=10240u -DGFX_MAX_ROWS=128u
else
MCU_DEFS   += -DGFX_INDEXED=1 -DGFX_FB_BYTES=10240u -DGFX_MAX_ROWS=160u
endif
# Hardware traits (hal/hal_traits.h): the SCT3258 is a packet modem that plays the voice
BOARD_PACKET_MODEM := y
