// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 TETRA receive: the board's discriminator tap into the receive engine (core/tetra).
//
// GPL, not MIT, because it calls core/tetra, which is: see core/tetra/README.md. A build with CONFIG_TETRA off does
// not compile this file at all and stays MIT.
//
// Bring-up glue, and deliberately so. It runs only while the diagnostics page asks for its line, so nothing here
// changes how the radio behaves anywhere else, and it answers one question: does this radio's PC0 carry a signal the
// symbol layer can lock to. The engine wants 32 kHz samples flat to about 9 kHz (docs/spec/tetra-fm.md) and this
// radio's tap is unproven at any rate, so a reading of no lock says as much about the pin as about TETRA.
//
// When a second radio needs this, it belongs in core behind the hal, not in a board: the tap's pin and scale are the
// only parts that are this radio's.
#include "djmd5.h"
#include "config.h"
#if CONFIG_TETRA
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#include "audio/sample_tap/sample_tap.h"
#include "tetra/tetra_rx.h"

// The engine's rate. The tap averages what the ADC can spare at this rate and no more (sample_tap.h)
#define TETRA_HZ	32000u
// The DMA's buffer and the ring of samples, half each: 32 ms at 32 kHz
#define RING_LEN	2048u

// What the tap reads for a kHz of the receiver's deviation. **Not measured on this radio** - the whole point of the
// bring-up below is that nothing about this pin is confirmed. The symbol layer cannot recover this from the signal
// (a phase kept modulo a turn cannot tell a turn from a level), so a wrong figure here reads as no lock
#ifndef DJMD5_TETRA_CPK
#define DJMD5_TETRA_CPK	1000u
#endif

static uint16_t ring[RING_LEN];
static int16_t drain[256];
static tetra_rx_t rx;
static bool opened, running;
static uint32_t fed;		// samples handed to the engine since the start
static uint32_t last_tick_ms;

// The engine retunes while it searches for a cell. This radio's tap is not proven on the channel it is already on, so
// nothing is retuned from here: it stays where the user put it and the reading means what it says
static void tune_fixed(void *ctx, uint32_t hz)
{
	(void)ctx;
	(void)hz;
}

// Put the front end where TETRA needs it and begin. Until this is called the radio receives as it always does: the
// mode costs nothing while the screen is closed, and a radio left on it does not sit with a wide filter
bool djmd5_tetra_start(void)
{
	djmd5_rf_wide_audio(true);	// 0x58: the digital word, flat far enough out for an 18 kBd discriminator
	return djmd5_tetra_poll();
}

void djmd5_tetra_stop(void)
{
	if (running) {
		sample_tap_rx_stop();
		running = false;
	}
	opened = false;		// the engine is reopened from scratch next time, rather than resumed on stale state
	fed = 0;
	djmd5_rf_wide_audio(false);
}

bool djmd5_tetra_poll(void)
{
	uint32_t now = hal_millis();

	if (!opened) {
		if (!tetra_rx_open(&rx, TETRA_HZ, DJMD5_TETRA_CPK, NULL, 0, tune_fixed, NULL)) {
			return false;
		}
		opened = true;
		tetra_rx_start(&rx, 0, now);
	}
	if (!running) {
		mcu_pin_analog(PIN_RX_AUDIO);
		running = sample_tap_rx_start(ADC_RX_AUDIO, TETRA_HZ, ring, RING_LEN);
		if (!running) {
			return false;
		}
	}
	for (;;) {
		uint16_t n = sample_tap_rx_read(drain, (uint16_t)(sizeof drain / sizeof drain[0]));
		if (n == 0u) {
			break;
		}
		tetra_rx_samples(&rx, drain, n);
		fed += n;
	}
	// The engine's own clock work, kept to once a tick so the page's several calls a refresh do not run it over and
	// over. No level to give it: what the tap reads is not calibrated to dBm on this radio
	if (now != last_tick_ms) {
		tetra_rx_tick(&rx, now, 0);
		last_tick_ms = now;
	}
	return true;
}

void djmd5_tetra_state(bool *locked, uint8_t *err_deg, int16_t *off_hz, uint32_t *samples)
{
	*locked = opened && tetra_rx_locked(&rx);
	*err_deg = opened ? tetra_rx_err_deg(&rx) : 0u;
	// The carrier offset is the discriminator branch's, which is the one this board feeds
	*off_hz = (opened && !rx.direct) ? tetra_fm_off_hz(&rx.fm) : 0;
	*samples = fed;
}

#endif	// CONFIG_TETRA
