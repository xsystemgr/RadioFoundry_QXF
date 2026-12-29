// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The Alinco DJ-MD5's wide raw receive path (hal_baseband_t, the rx_wide_* fields): the AT1846S's discriminator on
// PC0, through the shared sample tap, pushed to whichever mode asked for it. TETRA is the first (docs/spec/tetra-fm.md,
// docs/spec/hardware-djmd5.md 8).
//
// Only the wide fields are filled in. This radio's DMR goes through the SCT3258 baseband and not through a soft modem
// on this tap, so rx_start, rx_read and the transmit side stay NULL: a mode that needs them finds nothing, which is
// what it should find here.
//
// The push: the tap is pull-only (sample_tap_rx_read) and this platform builds without FreeRTOS software timers
// (configUSE_TIMERS 0), so a small task of its own drains it. The mode's callback writes a ring and notifies its own
// task, which is not interrupt-safe, so the ADC's handler cannot call it directly
#include "djmd5.h"
#include "config.h"
#if CONFIG_TETRA
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#include "hal_baseband.h"
#include "app/rtos_static.h"
#include "audio/sample_tap/sample_tap.h"

#define WIDE_HZ		32000u
#define RING_LEN	2048u	// readings the tap keeps, 64 ms: the mode holds its own 128 ms past this
#define BLOCK		128u	// samples a push, about 4 ms
#define PUMP_MS		2u	// twice a block, so a late turn still finds room
#define PUMP_WORDS	256u	// 1 KB: a read, a memcpy and the mode's ring write

static uint16_t ring[RING_LEN];
static int16_t block[BLOCK];
static hal_baseband_wide_fn_t wide_fn;
static void *wide_ctx;
static volatile bool running;
static TaskHandle_t pump;

static void pump_task(void *arg)
{
	(void)arg;
	for (;;) {
		if (!running) {
			vTaskDelay(pdMS_TO_TICKS(20));
			continue;
		}
		uint16_t n = sample_tap_rx_read(block, BLOCK);

		if (n == 0u) {
			vTaskDelay(pdMS_TO_TICKS(PUMP_MS));
			continue;
		}
		hal_baseband_wide_fn_t fn = wide_fn;

		if (fn != NULL) {
			// gap is always false here: the tap's dropped counter is cleared by whoever reads it, and the
			// bench page reads it too, so this board cannot tell a hole from a quiet moment. The mode only
			// counts gaps, so nothing it decides turns on this
			fn(block, n, false, wide_ctx);
		}
		if (n < BLOCK) {
			vTaskDelay(pdMS_TO_TICKS(PUMP_MS));	// caught up: wait for the next block to fill
		}
	}
}

static bool wide_start(hal_baseband_wide_fn_t fn, void *ctx)
{
	if (fn == NULL || running) {
		return false;
	}
	if (pump == NULL) {
		RTOS_TASK(pump_task, "tetra_tap", PUMP_WORDS, NULL, 2, &pump);
	}
	djmd5_rf_wide_audio(true);	// 0x58: the digital word, flat far enough out for an 18 kBd discriminator
	mcu_pin_analog(PIN_RX_AUDIO);
	if (!sample_tap_rx_start(ADC_RX_AUDIO, WIDE_HZ, ring, RING_LEN)) {
		djmd5_rf_wide_audio(false);
		return false;
	}
	wide_fn = fn;
	wide_ctx = ctx;
	running = true;
	return true;
}

// Whether the wide receiver holds the path: a tune must put its filter word back (radio_djmd5.c)
bool djmd5_wide_running(void)
{
	return running;
}

static void wide_stop(void)
{
	running = false;
	wide_fn = NULL;
	wide_ctx = NULL;
	sample_tap_rx_stop();
	djmd5_rf_wide_audio(false);
}

const hal_baseband_t djmd5_baseband = {
	.rx_stop = wide_stop,
	.rx_wide_rate_hz = WIDE_HZ,
	.rx_wide_start = wide_start,
	// **Not measured on this radio.** The mode scales the discriminator by it, and refuses to run at all when it
	// is 0 (radio_tetra_fits), so a number has to be here for TETRA to be tried. 1000 is the figure the first
	// attempt at this radio carried, with nothing behind it.
	//
	// If nothing ever locks, this is the first thing to doubt, not the engine: the symbol error on Tools > TETRA
	// stays near a random input's when the scale is wrong, and the carrier offset rails. Measuring it means a
	// known deviation on the air and reading what the tap returns (docs/spec/hardware-djmd5.md 8)
	.rx_wide_counts_per_khz = 1000,
};

#endif	// CONFIG_TETRA
