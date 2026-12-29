// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5: the AT1846S's GPIO words.
//
// Receive: GPIO0 driven **low** and GPIO7 driven **high**. That is the opposite of the AT-D878UVII, whose 70 dB of
// missing sensitivity was fixed by GPIO0 high and GPIO7 low (d878uv-bringup.md session 43, on the hotspot's signal at
// 432.775 MHz). This file arrived from that radio with its pair and a citation to a session of this radio's bring-up
// that does not exist, so the pair had never been tried here. Chosen on 2026-12-29 by listening to one repeater
// through two images that differed in nothing else: this way round was the clearer of the two. One radio, one
// repeater, by ear - which is more than the inherited pair ever had here, and less than a measurement.
//
// GPIO3 driven high, as on its own function its signal reached the speaker as a steady tone, in DMR and FM alike;
// GPIO6 keeps its squelch output; GPIO4, the receive switch, stays released. Transmit: the same, but GPIO3 driven
// low: it enables the microphone (2026-12-03: held high, the transmitted voice was a faint leak under a hiss; low,
// clear speech at the hotspot)
#ifndef DJMD5_RF_GPIO_H
#define DJMD5_RF_GPIO_H
#include "rf/at1846s/at1846s.h"

#define DJMD5_RF_GPIO_COMMON	(AT1846S_GPIO(0, AT1846S_GPIO_OUT_LOW) | AT1846S_GPIO(6, AT1846S_GPIO_FUNC) | \
				 AT1846S_GPIO(7, AT1846S_GPIO_OUT_HIGH))
#define DJMD5_RF_GPIO_RX	((uint16_t)(DJMD5_RF_GPIO_COMMON | AT1846S_GPIO(3, AT1846S_GPIO_OUT_HIGH)))
#define DJMD5_RF_GPIO_TX	((uint16_t)(DJMD5_RF_GPIO_COMMON | AT1846S_GPIO(3, AT1846S_GPIO_OUT_LOW)))

#endif
