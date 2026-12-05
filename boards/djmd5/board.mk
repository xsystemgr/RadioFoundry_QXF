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
	drivers/input/keymatrix

# No USB on this platform (GD32F303 USB peripheral not wired — verify on hardware).
# Large-RAM features are gated in boards/djmd5/config.mk (96 KB RAM constraint).

# DMR voice: AMBE+2 is on the SCT3258 on-chip vocoder (not the host CPU).
# The host only forwards 36-byte CHAN_D frames; no on-host codec library needed.
MCU_DEFS   += -DCONFIG_DMR=1

# DJ-MD5 display: TBD from hardware. Stub a minimal text display for bring-up.
# GFX frame buffer sized for a 128×64 1bpp panel (1024 B).
# Update GFX_FB_BYTES, GFX_MAX_ROWS and display_djmd5.c when the real panel is known.
MCU_DEFS   += -DCONFIG_DISPLAY_STUB=1 \
              -DGFX_FB_BYTES=1024u -DGFX_MAX_ROWS=64u

# SCT3258 bootloader: define this when the board has a bootloader blob linked in.
# See boards/djmd5/sct_boot.h (not in this repo) for the blob declaration.
# MCU_DEFS   += -DSCT3258_BOOT_BLOB_AVAILABLE=1
