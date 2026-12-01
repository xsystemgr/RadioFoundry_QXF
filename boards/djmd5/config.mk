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

# Heap: tasks + queues only (20 KB leaves ~4 KB headroom at bring-up)
configTOTAL_HEAP_SIZE := $(shell echo $$((20 * 1024)))
MCU_DEFS += -DconfigTOTAL_HEAP_SIZE=$(configTOTAL_HEAP_SIZE)
