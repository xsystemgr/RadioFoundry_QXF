# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Alinco DJ-MD5: GD32F303 (Cortex-M4, 120 MHz) + SCT3258 DMR baseband via HPI.
PLATFORM   := gd32f30x
MCU        := gd32f303
HSE_VALUE  := 12000000      # 12 MHz crystal (service manual §5, Y200)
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

# DJ-MD5 display: ZEL1008 TFT panel, GPIO bit-bang 8080 parallel (8-bit data bus on PE7-PE14).
# Controller: ST7735S-compatible (confirmed from stock binary 0x08031822, v2 handoff).
# MADCTL=0xE8 (MX+MY+MV+BGR) → panel is landscape: 160 columns × 128 rows.
# Full-screen window from stock: 2A 0..159 (cols), 2B 0..127 (rows).
# Backlight: PB0 on TIMER7 CH1N (AF PP), period=4095, prescaler=3.
# TIMER7 base = 0x40013400 (APB2ENR bit 13); confirmed from stock binary analysis.
# Frame buffer: 160×128 at 4 bpp (16-color palette) = 10240 bytes.
# 96 KB RAM constraint: 160×128 at 4bpp fits comfortably alongside FreeRTOS.
MCU_DEFS   += -DGFX_INDEXED=1 -DGFX_FB_BYTES=10240u -DGFX_MAX_ROWS=128u -DGFX_MAX_COLS=160u

# Power key: pin not yet confirmed from hardware analysis.  With this defined,
# switch_on() always returns true (radio stays on); remove once PIN_POWER_KEY
# is confirmed and the GPIO read is validated on hardware.
MCU_DEFS   += -DDJMD5_POWER_KEY_PLACEHOLDER=1

# SCT3258 bootloader: define this when the board has a bootloader blob linked in.
# See boards/djmd5/sct_boot.h (not in this repo) for the blob declaration.
# MCU_DEFS   += -DSCT3258_BOOT_BLOB_AVAILABLE=1

# ---------------------------------------------------------------------------
# LCD color test build (bring-up only: bare-metal, no RTOS, no SCT3258, no RF)
# Usage:
#   make BOARD=djmd5 DJMD5_COLORTEST=1 BUILD=build/djmd5-colortest
# The resulting bin cycles red → green → blue → white on the display.
# ---------------------------------------------------------------------------
ifeq ($(DJMD5_COLORTEST),1)
MCU_DEFS          += -DDJMD5_COLORTEST=1
# Replace the platform FreeRTOS main with our bare-metal color test entry point.
# APP_SRC filtering runs after Makefile includes board.mk; use APP_SRC_EXCLUDE.
PLATFORM_MAIN_EXCLUDE := platform/gd32f30x/main.c
# The Makefile's APP_SRC line picks up all *.c; remove the platform main here
# so our lcd_colortest_main.c (which defines main()) is the only entry point.
# This hook is applied after APP_SRC is assembled (see Makefile APP_SRC filter).
# Because board.mk is included before APP_SRC is computed, we can set a var:
DJMD5_COLORTEST_EXCL := platform/$(PLATFORM)/main.c
endif

# ---------------------------------------------------------------------------
# Checkpoint blink diagnostic build (bring-up: FreeRTOS + display, no SCT3258)
# Usage:
#   make BOARD=djmd5 DJMD5_CHECKPOINT=1 BUILD=build/djmd5-checkpoint
# The resulting bin blinks PE4 LED in a Morse-like count code at each step of
# the display driver path, so the display blank can be narrowed to a specific
# phase. See boards/djmd5/checkpoint_main.c for the code table.
# ---------------------------------------------------------------------------
ifeq ($(DJMD5_CHECKPOINT),1)
MCU_DEFS          += -DDJMD5_CHECKPOINT=1
DJMD5_COLORTEST_EXCL := platform/$(PLATFORM)/main.c
endif

# ---------------------------------------------------------------------------
# LED blink-diagnostic build (bring-up: bare-metal, no RTOS, no display)
# Usage:
#   make BOARD=djmd5 DJMD5_BLINK=1 BUILD=build/djmd5-blink
# Output: build/djmd5-blink/rfoundry_djmd5.bin
# The resulting bin blinks PE4 N times at each boot checkpoint so you can
# tell exactly which init step fails without UART or a debugger.
# See boards/djmd5/blink_diag_main.c for the blink-count code table.
# ---------------------------------------------------------------------------
ifeq ($(DJMD5_BLINK),1)
MCU_DEFS          += -DDJMD5_BLINK=1
DJMD5_COLORTEST_EXCL := platform/$(PLATFORM)/main.c
endif
