# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# DJ-MD5 feature configuration. The GD32F303 has 96 KB RAM.
# Bring-up: only FM RX, DMR RX and the UI. Everything that transmits, and every
# feature whose hardware glue is not written, is off. Enable them one at a time
# as the board matures (docs/build-config.md).

# ---- Hardware the DJ-MD5 does not have ----
CONFIG_GPS         ?= n		# no GPS module
CONFIG_BCAST_FM    ?= n		# no broadcast FM receiver
CONFIG_AM_RX       ?= n		# the RF chip's AM path is unverified
CONFIG_VIBRATE     ?= n		# no vibration motor

# ---- No USB peripheral wired (verify on hardware) ----
CONFIG_USB         ?= n
CONFIG_HOSTLINK    ?= n
CONFIG_USB_NETWORK ?= n

# ---- Network stack: not available without USB/host link ----
CONFIG_NET_TCP     ?= n
CONFIG_NET_KISS    ?= n
CONFIG_NET_HTTP    ?= n
CONFIG_NET_HTTP_GZIP ?= n
CONFIG_NET_WEBCTL  ?= n
CONFIG_NET_RIGCTL  ?= n
CONFIG_NET_APRSIS  ?= n
CONFIG_NET_USRP    ?= n
CONFIG_NET_PPP     ?= n
CONFIG_MDNS        ?= n
CONFIG_TFTP        ?= n
CONFIG_SNMP        ?= n
CONFIG_DMR_CONTROL_STATION ?= n
CONFIG_DMR_IP_GATEWAY ?= n
CONFIG_CPS_FAST    ?= n
CONFIG_CPS_OPENFW  ?= n
CONFIG_DEBUGLINK   ?= n

# ---- Transmit features: SCT3258 HPI glue not written yet ----
CONFIG_APRS        ?= n		# needs TX; aprs.o alone = 10 KB RAM
CONFIG_APRS_RX     ?= n		# needs MCU PCM path
CONFIG_APRS_IGATE  ?= n		# needs APRS + host link
CONFIG_FM_TX_TONES ?= n		# needs TX
CONFIG_DTMF        ?= n		# needs TX
CONFIG_VOX         ?= n		# needs TX
CONFIG_DMR_SMS     ?= n		# needs TX (a message is acknowledged)
CONFIG_DMR_TMS     ?= n		# needs TX
CONFIG_DMR_ARS     ?= n		# needs TX
CONFIG_DMR_LRRP    ?= n		# needs TX
CONFIG_DMR_SIGNALING ?= n	# needs TX (radio check is answered)
CONFIG_DMR_EMERGENCY ?= n	# needs TX
CONFIG_DMR_ROAMING ?= n		# needs TX (wakes repeaters)
CONFIG_DMR_GPS     ?= n		# needs TX
CONFIG_DMR_PRIVACY ?= n		# voice stays in DMR chip; MCU path untried
CONFIG_DMR_UDP_COMPRESS ?= n	# needs TX
CONFIG_DMR_CONFIRMED ?= n	# needs TX for confirmed data
CONFIG_CRASH_REPORT ?= n	# needs TX
CONFIG_ZONE_SHARE  ?= n		# needs TX
CONFIG_ZONE_EDIT   ?= n		# needs DMR data TX
CONFIG_HOTSPOT     ?= n		# needs TX
CONFIG_HOTSPOT_SPLIT ?= n	# needs TX
CONFIG_SFR         ?= n		# needs TX
CONFIG_SFR_CWID    ?= n		# needs SFR
CONFIG_SFR_DUALPATH_RX ?= n	# needs SFR
CONFIG_STUB_ENTRY  ?= n		# flash stub not written
CONFIG_AUDIO_PROBE ?= n		# voice stays in DMR chip
CONFIG_NAND_STORAGE ?= n	# no NAND flash

# ---- UI: keep lightweight for 96 KB RAM ----
CONFIG_FONT_XL     ?= n		# panel too small (160x128)
CONFIG_FONT_BIG    ?= n		# panel too small
CONFIG_FONT_AA     ?= n		# anti-aliased fonts need more RAM

# ---- No PCM path from MCU to DMR chip at bring-up ----
BOARD_NO_PCM       := y
CONFIG_BEEP        ?= n		# needs MCU audio output

# ---- Features on by default: disable to isolate the boot crash ----
CONFIG_DMR          ?= n
CONFIG_SCAN         ?= n
CONFIG_DUAL_WATCH   ?= n
CONFIG_KEY_ASSIGN   ?= n
CONFIG_BATTERY_SAVE ?= n
CONFIG_SUBTONE      ?= n
CONFIG_CHANNEL_EDIT ?= n
CONFIG_VFO          ?= n
CONFIG_VFO_FM       ?= n
CONFIG_VFO_DMR      ?= n
CONFIG_CHANNEL_LIST ?= n
CONFIG_DIAG         ?= n
CONFIG_UI_SETTINGS  ?= n

# ---- P25, NXDN, D-STAR: not tried on this radio yet ----
CONFIG_P25         ?= n
CONFIG_NXDN        ?= n
CONFIG_DSTAR       ?= n

# Debug UART: polling TX on USART1 (PA9, 115200 baud).
CONFIG_DEBUG_UART  ?= y
MCU_DEFS += -DCONFIG_DEBUG_UART=$(if $(filter y,$(CONFIG_DEBUG_UART)),1,0)

# Task stacks: larger than the defaults while chasing the boot crash.
# UI default is 528 words, radio default 768.
MCU_DEFS += -DUI_TASK_STACK_WORDS=768
MCU_DEFS += -DRADIO_TASK_STACK=1024

# Heap: 20 KB on the GD32F303 (96 KB RAM).
# With the unused features disabled, static RAM drops well below 66 KB,
# leaving comfortable room for the heap and the MSP/ISR stack.
configTOTAL_HEAP_SIZE := $(shell echo $$((20 * 1024)))
MCU_DEFS += -DconfigTOTAL_HEAP_SIZE=$(configTOTAL_HEAP_SIZE)
