// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Sample taps (docs/spec/air-interface.md 6): the discriminator read by the MCU and samples from the MCU into the
// modulator, on a board that has either path. The soft modem (core/air) turns them into an air interface provider
// for every profile the tap's band allows. Either direction may be missing (its start function NULL).
//
// The isolation rules of hal_air.h hold from rx_start / tx_start to the matching stop: raw receive never reaches the
// speaker, and nothing but tx_write reaches the modulator.
#ifndef HAL_BASEBAND_H
#define HAL_BASEBAND_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_traits.h"
#include "hal_raw.h"

// rx_wide_tap
typedef enum {
	HAL_WIDE_FM,	// the discriminator
	HAL_WIDE_IF,	// no demodulator: one mixer branch, a carrier off the frequency by f a tone of |f|, up to about
			// 13 kHz. Its level is held constant: a signal comes and goes against the noise, its AM is lost
	HAL_WIDE_AM,	// the envelope, at full gain
} hal_wide_tap_t;

typedef void (*hal_baseband_wide_fn_t)(const int16_t *s, uint16_t n, bool gap, void *ctx);

typedef struct {
	// Receive: discriminator samples, signed 16 bit, positive = above the carrier
	uint32_t rx_rate_hz;		// 8000 or more: the soft modem interpolates, so what a tap serves is set by its band
					// (rx_hi_hz), not by its rate
	uint8_t rx_channels;		// 1; 2 when the band is split over two pins (interleaved samples; the soft modem
					// equalizes and sums them)
	uint16_t rx_lo_hz, rx_hi_hz;	// the tap's -3 dB band; rx_lo_hz 0 = DC coupled
	uint16_t rx_counts_per_khz;	// 0 unknown
	// 0: the samples are the deviation (a flat discriminator). Else they are its derivative (they rise 6 dB an octave
	// over rx_lo_hz..rx_hi_hz): receive integrates them with a leak near this corner, in Hz, and tracks the level
	// (rx_counts_per_khz is not used). Taken only where board.mk says BOARD_SLOPE_TAP := y (hal_traits.h)
	uint16_t rx_slope_hz;
	// A flat tap behind a first-order high-pass (an audio stage's coupling capacitor), its corner in Hz; 0 none.
	// Receive undoes it (the samples plus their leaky sum), so the low end comes back flat in level and delay down to
	// the undo's own corner (about 5 Hz): a 4-level run sags through a high-pass far less than its phase smears the
	// symbols near it. rx_lo_hz is the band's edge after the undo. Not with rx_slope_hz
	uint16_t rx_hp_hz;
	// The path's equalizer (NULL: flat): rx_eq_n taps (AIR_SOFTMODEM_EQ_MAX at most) at rx_rate_hz, Q14, the board's
	// measured inverse of its receive path, 1 at 1 kHz; tap rx_eq_at is time 0. A path that loses the top of the band
	// smears each symbol into the next; rx_hi_hz is the band's edge with it
	const int16_t *rx_eq;
	uint8_t rx_eq_n, rx_eq_at;
	bool (*rx_start)(void);
	// Up to max samples (frames x rx_channels) received since the last call; the board buffers 60 ms or more
	uint16_t (*rx_read)(int16_t *buf, uint16_t max);
	void (*rx_stop)(void);
	// Optional: the discriminator at a higher rate, for data a voice band can't carry. fn gets every block of samples
	// from the provider's task (gap: they don't follow the last block's) and must keep up: a block comes every few
	// milliseconds. One receiver at a time, this or rx_start's; rx_stop ends either. Audio clocks may run fast
	// meanwhile, so the owner keeps beeps off
	uint32_t rx_wide_rate_hz;
	bool (*rx_wide_start)(hal_baseband_wide_fn_t fn, void *ctx);
	uint16_t rx_wide_counts_per_khz;	// of the samples through rx_wide_eq; 0 not measured
	// The wide path's measured inverse, rx_wide_eq_n taps, Q14, newest sample first; negative where the path turns the
	// discriminator upside down. NULL: flat
	const int16_t *rx_wide_eq;
	uint8_t rx_wide_eq_n;
	// Optional, for a radio whose discriminator can't carry pi/4-DQPSK: true asks for one branch of the signal (above)
	// from the next rx_wide_start on, false for the discriminator again. NULL, or returning NULL: always the discriminator
	const hal_baseband_raw_t *(*rx_wide_raw)(bool on);
	// Optional: what the next rx_wide_start takes, a hal_wide_tap_t, HAL_WIDE_FM again when the owner is done. The
	// board in its digital mode, as for rx_wide_start; the owner retunes after rx_stop
	bool (*rx_wide_tap)(uint8_t tap);
	// Optional, for bringing the wide path up on a radio it was not measured on: the numbers of that path the board
	// lets the user move while the receiver runs, so a value is found by watching what decodes instead of by one
	// build for each guess. Entry i, counted from 0: step 0 reports it, -1 or 1 moves it one place and wraps at the
	// end of what the board allows. name (a short label the owner reads) and value are filled in either way; false
	// past the last entry. The owner takes the receiver down and up again after a move, since a number may be read
	// only when it opens. NULL: nothing to move, which is every board whose path has been measured
	bool (*rx_wide_tune)(uint8_t i, int8_t step, const char **name, uint32_t *value);
	// Transmit: samples to the modulator, signed 16 bit, positive = above the carrier. The soft modem runs them
	// through tx_eq first, so the band and scale below are what the path gives with it
	uint32_t tx_rate_hz;
	uint16_t tx_lo_hz, tx_hi_hz;	// the path's band, flat in level and delay, with tx_eq
	uint16_t tx_counts_per_khz;	// counts per kHz of deviation in that band (with tx_eq); 0: no transmit
	// The path's equalizer (NULL: flat): tx_eq_n taps at tx_rate_hz, Q14, the board's measured inverse of its
	// modulator, 1 at 1 kHz. Tap tx_eq_at is time 0; the taps before it look ahead (a path whose inverse needs
	// that: the soft modem delays its output to give it)
	const int16_t *tx_eq;
	uint16_t tx_eq_n, tx_eq_at;
	// The path's low end (NULL: none to undo): tx_lf_n taps, Q14, a filter on the symbol levels at tx_lf_rate symbols
	// a second (a profile at that rate or half of it), tap tx_lf_at the symbol itself, the taps before it ahead. A path
	// with high-pass corners below its band (an audio input's coupling) makes a run of one level sag; this undoes
	// them (tools/air_tx_lf.py makes it from the corners). The soft modem delays its output by the look-ahead
	const int16_t *tx_lf;
	uint8_t tx_lf_n, tx_lf_at;
	uint16_t tx_lf_rate;
	// A slow first-order high-pass corner of the path in 0.1 Hz (0: none), undone by a leaky integrator on the symbol
	// levels; the leak (tx_hp_hold_dhz, below the corner) bounds a long run's growth. At most a tenth of the symbol rate
	uint16_t tx_hp_dhz, tx_hp_hold_dhz;
	// How long after tx_start the path's deviation takes to come up to full (a coupling network settling after the
	// key-up switched the input in): the tap sends the profile's idle symbols that long before the first queued one,
	// so a header is not lost to the ramp. 0: none
	uint16_t tx_settle_ms;
	// Start sending: from the call the board clocks the queued samples out at tx_rate_hz on the now_us clock;
	// false when it can't. Called with the transmitter keyed and the receive tap stopped (a board may share their
	// memory)
	bool (*tx_start)(void);
	// Queue n samples; returns how many it took (the board buffers 40 ms or more and holds the last value when dry)
	uint16_t (*tx_write)(const int16_t *buf, uint16_t n);
	void (*tx_stop)(void);
	// The path stopped taking samples (NULL: never): the tap ends the transmission with a failed AIR_EV_TX_DONE
	// rather than key an unmodulated carrier
	bool (*tx_failed)(void);
	// The sample clock in microseconds (wraps); rx_read's first sample of the next call is at rx_time_us()
	uint32_t (*now_us)(void);
	// A sample's way from the now_us clock to the air (0: none): tx_stop comes this long after the last sample's time
	uint16_t tx_delay_us;
	uint32_t (*rx_time_us)(void);
} hal_baseband_t;

#endif
