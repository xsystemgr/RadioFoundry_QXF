// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus: the AT1846S's GPIO words. Receive: the front end needs GPIO0 driven high (about 48 dB) and GPIO7
// driven low (about 15 dB), against the shared init's word (GPIO0 on its internal function), measured on the hotspot's
// signal on 432.775 MHz (docs/testing/d878uv-bringup.md session 43); GPIO3 driven high, as on its own function its
// signal reached the speaker as a steady tone, in DMR and FM alike (sessions 45, 47); GPIO6 keeps its squelch output;
// GPIO4, the receive switch, stays released. Transmit: the same, but GPIO3 driven low: it enables the microphone
// (2026-12-03: held high, the transmitted voice was a faint leak under a hiss; low, clear speech at the hotspot)
#ifndef D878UV_RF_GPIO_H
#define D878UV_RF_GPIO_H
#include "rf/at1846s/at1846s.h"

#define D878UV_RF_GPIO_COMMON	(AT1846S_GPIO(0, AT1846S_GPIO_OUT_HIGH) | AT1846S_GPIO(6, AT1846S_GPIO_FUNC) | \
				 AT1846S_GPIO(7, AT1846S_GPIO_OUT_LOW))
#define D878UV_RF_GPIO_RX	((uint16_t)(D878UV_RF_GPIO_COMMON | AT1846S_GPIO(3, AT1846S_GPIO_OUT_HIGH)))
#define D878UV_RF_GPIO_TX	((uint16_t)(D878UV_RF_GPIO_COMMON | AT1846S_GPIO(3, AT1846S_GPIO_OUT_LOW)))

#endif
