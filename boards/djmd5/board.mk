# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Alinco DJ-MD5: GD32F303 (Cortex-M4, 120 MHz) + SCT3258 DMR baseband via HPI.
PLATFORM   := gd32f30x
MCU        := gd32f303
HSE_VALUE  := 8000000       # 8 MHz crystal (verify on hardware)
# Application image base confirmed from stock loader analysis (DJ_Firmware_Update.exe):
# the stock bootloader expects the application at 0x08004000. The loader uses the
# "UPDATE" command (not "PROGRAM") and writes 32-byte blocks with the Anytone packet
# format (0x01 | addr_LE32 | payload[32] | cksum_LE16 | 0x06).
APP_BASE   := 0x08004000

BOARD_DIRS := boards/djmd5 \
	drivers/modem/sct3258 \
	drivers/input/keymatrix \
	drivers/display/st7789

# No USB on this platform (GD32F303 USB peripheral not wired — verify on hardware).
# Large-RAM features are gated in boards/djmd5/config.mk (96 KB RAM constraint).

# DMR voice: AMBE+2 is on the SCT3258 on-chip vocoder (not the host CPU).
# The host only forwards 36-byte CHAN_D frames; no on-host codec library needed.
MCU_DEFS   += -DCONFIG_DMR=1

# DJ-MD5 display: ZEL1008 TFT panel via GD32F303 EXMC 8080 bus.
# Integrated controller — build with DJMD5_DISPLAY_ILI9341=1 for ILI9341 variant;
# default (0) uses ST7789V init sequence.
# Frame buffer: 120×160 at 4 bpp (16-color palette, scale=2 → 240×320 panel) = 9600 bytes.
# 96 KB RAM constraint: full 240x320 4bpp = 38400 B does not fit alongside FreeRTOS.
# scale=2 halves each axis in the FB; every pixel is a 2×2 block on the panel.
DJMD5_DISPLAY_ILI9341 ?= 0
MCU_DEFS   += -DDJMD5_DISPLAY_ILI9341=$(DJMD5_DISPLAY_ILI9341) \
              -DGFX_FB_BYTES=9600u -DGFX_MAX_ROWS=160u -DGFX_MAX_COLS=120u

# SCT3258 bootloader: define this when the board has a bootloader blob linked in.
# See boards/djmd5/sct_boot.h (not in this repo) for the blob declaration.
# MCU_DEFS   += -DSCT3258_BOOT_BLOB_AVAILABLE=1
