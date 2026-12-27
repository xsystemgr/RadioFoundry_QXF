// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 receive tap, bring-up only (DJMD5_RXTAP_PROBE).
//
// Every software mode on this radio needs symbols, and this radio's baseband gives none of its own: the SCT3258's
// symbol ring (drivers/modem/sct/sct_ring.c) is the SCT3288's. The family's other radio with an SCT3258 reads the
// receiver's demodulated signal on an ADC pin instead, PC0 channel 10, and the stock firmware samples PC0 here too
// with no identified use. Whether this radio's board carries that signal to the pin is not known: its RF chip is an
// AT1846S where that radio's is a QA4818N, so even the register that would route it is a different chip's.
//
// So this samples PC0 the way the real thing would, with the shared sample tap (the platform's ADC stream: its own
// ADC, a timer's trigger, DMA) at 16 kHz, and reports the levels. A pin carrying the demodulated signal reads a
// peak and an RMS that follow what the receiver hears; a pin tied to nothing reads noise that doesn't. Burst reads
// of mcu_adc_read cannot tell those apart, which is what a first attempt tried.
//
// While this runs the stream owns the ADC, so the volume knob and the battery read through it are not to be trusted:
// a bench build, never a normal one.
#include "djmd5.h"
#include "config.h"
#if DJMD5_RXTAP_PROBE || CONFIG_BENCH_DIAG
#include "pins.h"
#include "mcu_io.h"
#include "audio/sample_tap/sample_tap.h"

#define TAP_HZ_DEFAULT		16000u
// The DMA's buffer and the ring of samples, half each (sample_tap.h), a power of two: 32 ms at 16 kHz
#define RING_LEN	1024u

static uint16_t ring[RING_LEN];
static bool started;

// Read the samples away so the levels cover the time since the last look, not a ring that filled and stopped
static int16_t drain[256];

// Whether the last start was taken, and whether the stream is running now: zeros everywhere mean nothing came, and
// these say whether that is a stream that refused to start or one that started and delivers nothing
bool djmd5_rxtap_probe_state(bool *running, uint32_t *us)
{
	*running = sample_tap_rx_running();
	// The driver counts a tick for each half of the DMA's buffer it was handed, and its clock is those ticks: so a
	// clock that stands still with the stream running says the interrupt is not arriving, and one that moves while
	// no sample reaches the ring puts the fault after it, in the averaging or the ring
	*us = sample_tap_rx_time_us();
	return started;
}

// The driver's own levels are cleared as they are read, and the diagnostics page asks a board for a line several times
// an refresh - once to find out whether a further page exists, once for each line it draws - so reading them there
// returns whatever landed between two calls a few microseconds apart, which is nothing even with a signal on the pin.
// So the peak and the sum are kept here instead, over everything drained since the start, and nothing clears them
// The driver keeps its own square root to itself, and this wants one for the same reason
static uint16_t isqrt_u32(uint32_t v)
{
	uint32_t r = 0, bit = 1u << 30;

	while (bit > v) {
		bit >>= 2;
	}
	while (bit != 0u) {
		if (v >= r + bit) {
			v -= r + bit;
			r = (r >> 1) + bit;
		} else {
			r >>= 1;
		}
		bit >>= 2;
	}
	return (uint16_t)r;
}

static uint16_t keep_peak;
static uint64_t keep_sq;
static uint32_t keep_n;
// The rate the next start asks for: the bench menu steps it, since what this pin can carry is the open question
static uint32_t tap_hz = TAP_HZ_DEFAULT;

uint32_t djmd5_rxtap_hz(void) { return tap_hz; }

// Stops the tap and forgets what it heard, so the next start is a clean reading at the new rate
void djmd5_rxtap_set_hz(uint32_t hz)
{
	if (started) {
		sample_tap_rx_stop();
		started = false;
	}
	tap_hz = hz;
	keep_peak = 0;
	keep_sq = 0;
	keep_n = 0;
}


void djmd5_rxtap_probe_levels(uint16_t *peak, uint16_t *rms, uint32_t *read, uint32_t *dropped)
{
	if (!started) {
		mcu_pin_analog(PIN_RX_AUDIO);
		started = sample_tap_rx_start(ADC_RX_AUDIO, tap_hz, ring, RING_LEN);
	}
	for (;;) {
		uint16_t n = sample_tap_rx_read(drain, (uint16_t)(sizeof drain / sizeof drain[0]));
		if (n == 0u) {
			break;
		}
		for (uint16_t i = 0; i < n; i++) {
			int32_t v = drain[i] < 0 ? -drain[i] : drain[i];
			if ((uint16_t)v > keep_peak) {
				keep_peak = (uint16_t)v;
			}
			keep_sq += (uint64_t)((uint32_t)v * (uint32_t)v);
		}
		keep_n += n;
	}
	uint16_t dummy_peak = 0, dummy_rms = 0;
	uint32_t dummy_read = 0;
	sample_tap_rx_levels(&dummy_peak, &dummy_rms, &dummy_read, dropped);	// only for the dropped count
	*peak = keep_peak;
	*rms = keep_n != 0u ? (uint16_t)isqrt_u32((uint32_t)(keep_sq / keep_n)) : 0u;
	*read = keep_n;
}

#endif	// DJMD5_RXTAP_PROBE || CONFIG_BENCH_DIAG
