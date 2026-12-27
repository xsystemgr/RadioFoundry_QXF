# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# Alinco DJ-MD5 feature defaults (config/features.mk lists them all). Bring-up state: docs/testing/djmd5-bringup.md.
# RAM is the limit (96 KB, no CCM)
# What the hardware can't do
CONFIG_AM_RX ?= n
BOARD_UNSUPPORTED += AM_RX	# no air band receiver: the AT1846S is FM only (docs/spec/airband-and-broadcast.md)
BOARD_UNSUPPORTED += FONT_XL	# the 160x128 panel is too small for the large font (it is for 240 px and wider)
# What the hardware can do but this radio's driver or glue doesn't yet (the bring-up plan's later tasks)
# DMR through the SCT3258 baseband, which carries its own vocoder and plays the voice to the codec itself
# (CAP_MODEM_VOICE). What needs the voice frames on the MCU is not written; with DMR on, what
# needs RAM this radio doesn't have is off (as on the family's other GD32 board)
CONFIG_DMR ?= y
BOARD_NO_PCM := y
CONFIG_HOTSPOT ?= n
CONFIG_SFR ?= n
CONFIG_DMR_PRIVACY ?= n
ifeq ($(CONFIG_DMR),n)
# APRS has no way out without DMR here: its FM tone path isn't written (below)
CONFIG_APRS ?= n
endif
ifeq ($(CONFIG_APRS_DMR),n)
CONFIG_APRS ?= n	# the same, with APRS over DMR off
endif
ifeq ($(CONFIG_DMR),y)
CONFIG_USB_NETWORK ?= n
CONFIG_ZONE_SHARE ?= n
CONFIG_DMR_TRUNK ?= n
endif
BOARD_NOT_WRITTEN += HOTSPOT	# needs the voice frames on the MCU: the baseband's frame bypass isn't written
BOARD_NOT_WRITTEN += HOTSPOT_SPLIT	# needs the hotspot (above)
BOARD_NOT_WRITTEN += SFR	# needs the voice frames on the MCU (above)
BOARD_NOT_WRITTEN += SFR_DUALPATH_RX	# needs SFR (above)
BOARD_NOT_WRITTEN += SFR_CWID	# needs SFR (above)
BOARD_NOT_WRITTEN += DMR_PRIVACY	# scrambles the voice frames on the MCU (above)
BOARD_NOT_WRITTEN += NET_USRP	# needs an audio tap (PCM both ways)
BOARD_NOT_WRITTEN += GPS	# the GPS supply and port aren't measured on this radio
BOARD_NOT_WRITTEN += BCAST_FM	# the RDA5807-family receiver answers on I2C; its driver isn't wired up yet
# The core's storage in RadioFoundry's own NAND range (nand_store_cfg.h: measured erased on the radio)
CONFIG_NAND_STORAGE ?= y
BOARD_NOT_WRITTEN += GPS_SKY	# needs GPS (above)
BOARD_NOT_WRITTEN += BT_PTT	# the Bluetooth/APRS daughter board's link isn't measured on this radio
# P25 and NXDN run on the soft modem from the RF chip's demodulator, and APRS on the receive audio: neither tap is
# measured on this radio yet. Off by name (as their RAM must be, with DMR on)
BOARD_NOT_WRITTEN += P25	# the demodulator tap the soft modem samples isn't measured on this radio
BOARD_NOT_WRITTEN += P25_TRUNK	# needs P25 (above)
BOARD_NOT_WRITTEN += NXDN	# the same tap (above)
BOARD_NOT_WRITTEN += NXDN_SCRAMBLER	# needs NXDN (above)
BOARD_NOT_WRITTEN += TETRA_FM	# the same tap, and wider than the others: 32 kHz flat to about 9 kHz
BOARD_NOT_WRITTEN += APRS_RX	# the receive audio tap isn't measured on this radio
BOARD_NOT_WRITTEN += APRS_IGATE	# needs APRS receive (above)
BOARD_NOT_WRITTEN += APRS_AFSK	# the AFSK tone path on transmit isn't measured
# RAM with DMR on, as on the family's other GD32 board: satellite tracking and signaling tones don't fit
CONFIG_SATELLITE_TLE ?= n
CONFIG_SIG_TONES ?= n
# Left out of tools/ci.sh's maximal configuration: what doesn't fit the RAM with DMR on (above), as on the family's
# other GD32 board. The USB network adapter and everything that runs on it, zone sharing, Tier III trunking, satellite
# tracking, signaling tones and voice capture (off by default, a bench tool)
MAXIMAL_SKIP := USB_NETWORK NET_PPP DMR_IP_GATEWAY NET_TCP NET_KISS NET_HTTP NET_HTTP_GZIP NET_WEBCTL NET_RIGCTL \
	NET_APRSIS MDNS TFTP TFTP_IDDB SNMP DMR_CONTROL_STATION ZONE_SHARE DMR_TRUNK DMR_TRUNK_TX DMR_TRUNK_SUPL \
	DMR_TRUNK_GW SATELLITE_TLE SIG_TONES VOICE_CAPTURE
MAXIMAL_VARS := CONFIG_SATELLITE_TLE=n CONFIG_SIG_TONES=n
BOARD_NOT_WRITTEN += YSF	# the full-rate voice needs the PCM path, which the baseband keeps to itself here
