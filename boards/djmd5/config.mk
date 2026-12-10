# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# DJ-MD5 feature configuration. The GD32F303 has 96 KB RAM.
# Disable large-RAM subsystems that do not fit at bring-up; enable them
# as the memory map is better understood (docs/build-config.md).

# No USB peripheral wired (verify on hardware)
CONFIG_USB         ?= n
CONFIG_HOSTLINK    ?= n
CONFIG_USB_NETWORK ?= n

# Network stack and large-buffer features exceed 96 KB RAM
CONFIG_NET_TCP     ?= n
CONFIG_NET_KISS    ?= n
CONFIG_NET_HTTP    ?= n
CONFIG_NET_WEBCTL  ?= n
CONFIG_NET_RIGCTL  ?= n
CONFIG_NET_APRSIS  ?= n
CONFIG_NET_USRP    ?= n
CONFIG_MDNS        ?= n
CONFIG_TFTP        ?= n
CONFIG_HOTSPOT     ?= n
CONFIG_DMR_CONTROL_STATION ?= n
CONFIG_SNMP        ?= n
CONFIG_SFR         ?= n
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_APRS_IGATE  ?= n
CONFIG_CPS_FAST    ?= n
CONFIG_DEBUGLINK   ?= n

# No GPS module fitted on the DJ-MD5 (connector TBD — verify on hardware)
CONFIG_GPS         ?= n

# No broadcast FM chip (the DJ-MD5 is DMR/FM analog only; no Si4703 or similar)
CONFIG_BCAST_FM    ?= n

# Zone share and zone edit require DMR data service TX, which needs the SCT3258
# bootloader blob; disable at bring-up to save RAM (assembly[] = 1040 bytes).
CONFIG_ZONE_SHARE  ?= n

# Debug UART: polling TX on USART1 (PA9, 115200 baud).
# Connect a 3.3 V USB-serial adapter to PA9 to see startup log.
# Disable once bring-up is complete to free flash and the PA9 pin for HPI.
CONFIG_DEBUG_UART  ?= y
MCU_DEFS += -DCONFIG_DEBUG_UART=$(if $(filter y,$(CONFIG_DEBUG_UART)),1,0)

# Heap: 20 KB on the GD32F303 (96 KB RAM).
# Static .bss = 66 KB; heap at 20 KB leaves ~10 KB for the MSP/ISR stack.
# Task stacks (startup=640w, radio=768w, input=256w, ui=1024w, timer=256w,
# idle=128w) + TCBs ≈ 15 KB → needs > 12 KB heap.  Raised from 12 KB to 20 KB.
# If the linker pushes .bss higher, reduce task stack sizes or trim .bss first.
configTOTAL_HEAP_SIZE := $(shell echo $$((20 * 1024)))
MCU_DEFS += -DconfigTOTAL_HEAP_SIZE=$(configTOTAL_HEAP_SIZE)
