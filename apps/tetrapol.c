// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools > TETRAPOL (docs/spec/tetrapol.md): a network's control channel, its group calls, and the voice of those sent in
// clear. Receive only, and an app only (docs/spec/apps.md).
#include <string.h>
#include "config.h"
#include "board.h"
#include "hal_audio.h"
#include "hal_time.h"
#include "apps/apps.h"
#include "codeplug/codeplug_kv.h"
#include "dsp/rx_agc.h"
#include "radio/beep.h"
#include "radio/radio.h"
#include "tetrapol/tetrapol_rx.h"
#include "tetrapol/tetrapol_voice.h"
#include "ui/ui_nav.h"
#include "ui/ui_screens.h"
#include "ui/fmt.h"
#include "ui/gfx.h"
#include "ui/i18n.h"
#if RFOUNDRY_APP
#include "FreeRTOS.h"
#include "task.h"
#include "storage/storage.h"
#endif
#define SCAN_LO		390000000u	// where networks send in the band the receiver can take apart
#define SCAN_HI		400000000u
#define SCAN_LOOK_MS	40u		// the level settles
#define SCAN_SYNC_MS	300u		// frames show
#define SCAN_CELL_MS	2600u		// system information comes every 2 s
#define SCAN_DBM	(-112)
#define ASK_MS		300u
#define RING		2048u		// 256 ms
#define PRIME		480u
#define SHOWN_MS	10000u		// a call not announced for this long is over

static tetrapol_rx_t rx;		// the receiver's task, or the radio's while that one is stopped
static tetrapol_voice_t voice;
static bool tables;			// the image has the speech codec's: else calls are only listed
static int16_t ring[RING];
static volatile uint32_t head, tail;	// the receiver's task writes, the audio task reads
static bool primed, routed;
static uint8_t quiet;
static volatile uint32_t want;		// the frequency the receiver asks for
static bool inited, running, streaming;	// the radio task's
static uint32_t asked_ms, started_ms, start_hz;
static volatile uint32_t new_hz;	// the UI asks: another control channel
static volatile bool regroup, scanning, rescan, respace;
static volatile bool wide;		// channels 12.5 kHz apart, not 10
static volatile uint16_t only;		// the one group to hear, 0 all
static volatile uint32_t busy_us, span_us;
static uint32_t since_us, work_us;
static uint32_t typed;			// the UI task's from here on
static uint8_t ntyped, at;
static bool loaded;
static struct {
	uint32_t hz;
	uint16_t group;
	uint8_t wide;
	uint8_t rsv;
} kept;

static void barrier(void) { __sync_synchronize(); }

// --- The receiver's task ---

static void on_tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	want = hz;
}

static void on_voice(void *ctx, const uint8_t data[15], bool ok)
{
	(void)ctx;
	int16_t pcm[TETRAPOL_PCM];
	uint32_t h = head;

	if (!tables)
		return;
	tetrapol_voice_decode(&voice, data, ok, pcm);
	if (RING - (h - tail) < TETRAPOL_PCM)
		return;
	for (unsigned i = 0; i < TETRAPOL_PCM; i++)
		ring[(h + i) % RING] = pcm[i];
	barrier();
	head = h + TETRAPOL_PCM;
}

static void on_samples(const int16_t *s, uint16_t n, bool gap, void *ctx)
{
	uint32_t t = hal_micros();

	(void)gap;
	(void)ctx;
	if (want == start_hz)			// else what still comes is the channel it leaves
		tetrapol_rx_push(&rx, s, n);
	work_us += hal_micros() - t;
	if (t - since_us > 1000000u) {
		busy_us = work_us;
		span_us = t - since_us;
		work_us = 0;
		since_us = t;
	}
}

// --- The audio task ---

static void audio(const int16_t *mic, int16_t *spk, void *ctx)
{
	uint32_t t = tail, have = head - t;
	bool on = false;

	(void)mic;
	(void)ctx;
	barrier();
	if (!primed && have >= PRIME) {
		primed = true;
		rx_level_start(RX_AGC_TETRA, 0);
	}
	if (primed && have < AUDIO_BLOCK_SAMPLES)
		primed = false;
	if (primed) {
		for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
			spk[i] = ring[(t + i) % RING];
		barrier();
		tail = t + AUDIO_BLOCK_SAMPLES;
		rx_level(spk, true);
		on = true;
	} else {
		memset(spk, 0, AUDIO_BLOCK_SAMPLES * sizeof spk[0]);
	}
#if CONFIG_BEEP
	on = beep_mix(spk) || on;
#endif
	if (on)
		quiet = 0;
	else if (routed && quiet < 50u) {	// the amplifier stays on over a short hole
		quiet++;
		on = true;
	}
	if (on != routed) {
		routed = on;
		if (board.audio->speaker_pcm != NULL)
			board.audio->speaker_pcm(on);
	}
}

// --- The radio task ---

static void release(void)
{
	if (streaming) {
		board.audio->stop();
		if (board.audio->speaker_pcm != NULL)
			board.audio->speaker_pcm(false);
		streaming = routed = false;
	}
	if (running) {
		board.baseband->rx_stop();
		running = false;
	}
}

static void scan_next(uint32_t hz)
{
	if (hz < SCAN_LO || hz >= SCAN_HI)
		hz = SCAN_LO;
	hz = rx.base_hz + ((hz - rx.base_hz) / rx.step_hz + 1u) * rx.step_hz;	// the next of the network's channels
	release();
	tetrapol_rx_start(&rx, hz < SCAN_HI ? hz : rx.base_hz + ((SCAN_LO - rx.base_hz) / rx.step_hz + 1u) * rx.step_hz);
}

static void scan(uint32_t now)
{
	uint32_t ms = now - started_ms;
	radio_status_t st = { 0 };

	if (!running || ms < SCAN_LOOK_MS)
		return;
	if (rx.dl.cell_ok) {
		scanning = false;
		return;
	}
	board.radio->status(&st);
	if (rx.state != TETRAPOL_CONTROL || st.rssi_dbm < SCAN_DBM || (ms > SCAN_SYNC_MS && !rx.fr.sync) || ms > SCAN_CELL_MS)
		scan_next(start_hz);
}

static void service(bool fm_rx)
{
	const hal_baseband_t *bb = board.baseband;
	uint32_t now = hal_millis(), hz = radio_app_hz();

	if (!inited) {
		if (bb == NULL || bb->rx_wide_start == NULL || bb->rx_wide_counts_per_khz == 0)
			return;
		inited = tetrapol_rx_init(&rx, bb->rx_wide_rate_hz, bb->rx_wide_counts_per_khz, bb->rx_wide_eq,
					  bb->rx_wide_eq_n, on_tune, on_voice, NULL);
		tables = tetrapol_tables_ok(tetrapol_tables_room());
		tetrapol_voice_open(&voice, tetrapol_tables_room());
	}
	if (!inited)
		return;
	if (respace) {
		respace = false;
		release();
		tetrapol_rx_spacing(&rx, wide ? TETRAPOL_STEP_12K5 : TETRAPOL_STEP_10K);
		if (new_hz == 0 && !scanning && rx.control_hz != 0)
			tetrapol_rx_start(&rx, rx.control_hz);
	}
	if (new_hz != 0) {			// the receiver is stopped while its state changes hands
		release();
		scanning = false;
		tetrapol_rx_start(&rx, new_hz);
		new_hz = 0;
	}
	if (rescan) {
		rescan = false;
		scanning = true;
		scan_next(rx.hz);
	}
	if (regroup) {
		uint16_t g = only;

		regroup = false;
		release();
		tetrapol_rx_groups(&rx, &g, g != 0);
	}
	if (want == 0)
		return;
	if (hz == 0 || !fm_rx || hz != want) {
		release();
	} else if (!running) {
		start_hz = hz;
		head = tail = 0;
		primed = false;
		running = bb->rx_wide_start(on_samples, NULL);
		started_ms = now;
		if (tables && running && !scanning && board.audio != NULL && board.audio->start != NULL)
			streaming = board.audio->start(audio, NULL);
	} else if (tables && !streaming && !scanning && board.audio != NULL && board.audio->start != NULL) {
		streaming = board.audio->start(audio, NULL);
	}
	if (hz != want && (want != start_hz || now - asked_ms >= ASK_MS)) {
		start_hz = want;		// asked once at once, then again now and then
		asked_ms = now;
		radio_req_app_rx(want);
	}
	if (scanning)
		scan(now);
}

static bool listening(void) { return running; }
static bool plays(void) { return streaming; }

// --- What it keeps: the UI task ---

#if RFOUNDRY_APP
static void store_job(void *ctx)
{
	(void)ctx;
	(void)codeplug_kv_set(CODEPLUG_KEY_TETRAPOL, &kept, sizeof kept);
}
#endif

static void store(void)
{
#if RFOUNDRY_APP
	// Seen through to its end here: the job is code of the app's, which only this task takes away
	if (storage_job_busy() || codeplug_foreign() || !storage_job_post(store_job, NULL))
		return;
	while (storage_job_busy())
		vTaskDelay(pdMS_TO_TICKS(10));
#endif
}

static void load(void)
{
#if RFOUNDRY_APP
	if (codeplug_kv_get(CODEPLUG_KEY_TETRAPOL, &kept, sizeof kept) != (int)sizeof kept)
		memset(&kept, 0, sizeof kept);
	if (!board_tetra_in_band(kept.hz)) {
		kept.hz = 0;
		kept.group = 0;
	}
#endif
	loaded = true;
	only = kept.group;
	regroup = only != 0;
	wide = kept.wide != 0;
	respace = wide;
	new_hz = kept.hz;
}

// --- The screen ---

static uint8_t list(tetrapol_seen_t out[TETRAPOL_CALLS_MAX])
{
	uint8_t n = 0;

	for (unsigned i = 0; i < TETRAPOL_CALLS_MAX; i++) {
		tetrapol_seen_t s = rx.seen[i];

		// The control channel isn't heard during a call: the list stays as it was then
		if (s.used && (rx.ms - s.ms < SHOWN_MS || rx.state == TETRAPOL_CALL))
			out[n++] = s;
	}
	return n;
}

static void put_mhz(sbuf_t *b, uint32_t hz)
{
	sb_u32(b, hz / 1000000u, 1);
	sb_chr(b, '.');
	sb_u32(b, hz / 1000u % 1000u, 3);
	if (hz % 1000u)				// 392.0125
		sb_u32(b, hz / 100u % 10u, 1);
}

static const char *status(void)
{
	if (want == 0 && !scanning)
		return "";
	if (radio_app_hz() == 0)
		return TR(FMR_BODY_PAUSED, "Paused");
	if (scanning)
		return TR(TETRA_STATE_SCANNING, "Scanning");
	switch (rx.state) {
	case TETRAPOL_CALL:
		return !tables ? TR(TETRA_STATE_NO_VOICE, "No sound: no tables") : rx.playing ? TR(TETRA_STATE_LISTENING, "Listening") :
		       TR(TETRA_STATE_HELD, "Nobody talks now");
	case TETRAPOL_CONTROL:
		return rx.dl.cell_ok ? TR(TETRA_STATE_NO_CALL, "No call") : TR(TETRA_STATE_TRYING, "Looking for the cell");
	case TETRAPOL_TRYING:
		return TR(TETRA_STATE_TRYING, "Looking for the cell");
	default:
		return TR(TETRA_STATE_LOST, "No cell found");
	}
}

static void draw(void)
{
	const font_t *f = ui_layout.small, *m = ui_layout.medium;
	int end = ui_layout.hint_y, y;
	tetrapol_seen_t s[TETRAPOL_CALLS_MAX];
	uint8_t n;
	char buf[48];
	sbuf_t b;

	if (!loaded)
		load();
	if (!scanning && new_hz == 0 && (rx.state == TETRAPOL_CONTROL || rx.state == TETRAPOL_CALL) && rx.cell.cell_ok &&
	    (kept.hz != rx.control_hz || kept.group != only || kept.wide != wide)) {
		kept.hz = rx.control_hz;
		kept.group = only;
		kept.wide = wide;
		store();
	}
	gfx_clear(ui_col.bg);
	y = ui_draw_top(ui_view(), &ui_st, "TETRAPOL", "") + 2;
	sb_init(&b, buf, sizeof buf);
	if (ntyped) {
		for (uint8_t k = 0; k < 6u; k++) {
			uint32_t v = typed;

			for (uint8_t j = (uint8_t)(k + 1u); j < ntyped; j++)
				v /= 10u;
			if (k == 3u)
				sb_chr(&b, '.');
			sb_chr(&b, k < ntyped ? (char)('0' + v % 10u) : '_');
		}
	} else if (want != 0) {
		put_mhz(&b, want);
	} else {
		sb_str(&b, "---.---");
	}
	gfx_text(m, 0, y, buf, rx.playing ? ui_col.rx : ui_col.fg);
	y += m->h + 2;
	gfx_text_fit(f, status(), gfx_width(), buf, sizeof buf);
	gfx_text(f, 0, y, buf, rx.playing ? ui_col.rx : ui_col.dim);
	y += f->h;
	sb_init(&b, buf, sizeof buf);
	if (rx.cell.cell_ok) {
		sb_u32(&b, rx.cell.cell.country, 1);
		sb_chr(&b, '-');
		sb_u32(&b, rx.cell.cell.network, 1);
		sb_str(&b, "  ");
		sb_u32(&b, rx.cell.cell.bn, 1);
		sb_chr(&b, '.');
		sb_u32(&b, rx.cell.cell.rsw, 1);
		sb_chr(&b, '.');
		sb_u32(&b, rx.cell.cell.bs, 1);
		sb_str(&b, "  ");
	}
	if (running) {
		sb_i32(&b, ui_view()->rssi_dbm);
		sb_str(&b, " dBm ");
		sb_u32(&b, span_us >= 100u ? busy_us / (span_us / 100u) : 0, 1);
		sb_chr(&b, '%');
	}
	gfx_text(f, 0, y, buf, ui_col.dim);
	y += f->h + 2;
	sb_init(&b, buf, sizeof buf);
	if (only != 0) {
		sb_str(&b, TR(TETRA_BODY_ONLY, "Only "));
		sb_u32(&b, only, 1);
	} else {
		sb_str(&b, TR(TETRA_VALUE_ALL_GROUPS, "All groups"));
	}
	gfx_text(f, 0, y, buf, only != 0 ? ui_col.tx : ui_col.dim);
	const char *step = wide ? "< 12.5 kHz >" : "< 10 kHz >";
	int sw = gfx_text_width(f, step);
	if (gfx_text_width(f, buf) + sw + gfx_text_width(f, " ") > gfx_width())	// a longer translation: a line of its own
		y += f->h + 2;
	gfx_text(f, gfx_width() - sw, y, step, ui_col.dim);
	y += f->h + 2;
	n = list(s);
	if (at >= n)
		at = 0;
	if (n == 0 && want == 0)
		ui_draw_wrapped(f, TR(TPOL_BODY_START, "# searches 390-400 MHz, or type a control channel's frequency"), y, end, ui_col.fg);
	for (uint8_t i = 0; i < n && y + f->h <= end; i++, y += f->h) {
		const char *right = s[i].call.key_index ? TR(TETRA_CHIP_ENCRYPTED, "Encr.") : "";
		color_t c = i == at ? ui_col.rx : s[i].call.key_index ? ui_col.dim : ui_col.fg;

		sb_init(&b, buf, sizeof buf);
		sb_chr(&b, rx.state == TETRAPOL_CALL && rx.call.channel == s[i].call.channel ? '>' : ' ');
		sb_u32(&b, s[i].call.group, 1);
		sb_str(&b, "  ");
		put_mhz(&b, tetrapol_rx_hz(&rx, s[i].call.channel));
		gfx_text(f, 0, y, buf, c);
		gfx_text(f, gfx_width() - gfx_text_width(f, right), y, right, c);
	}
	ui_draw_bottom(&ui_st, TR(TPOL_HINT, "OK group  # search"));
	ui_draw_banner(&ui_st);
}

static bool key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS;
	int dir = ev->action == ACT_ENC_STEP ? ev->value : !press ? 0 : ev->action == ACT_NAV_DOWN ? 1 : ev->action == ACT_NAV_UP ? -1 : 0;
	tetrapol_seen_t s[TETRAPOL_CALLS_MAX];
	uint8_t n = list(s);

	if (dir != 0) {
		if (n)
			at = (uint8_t)(((int)at + (dir > 0 ? 1 : (int)n - 1)) % n);
		return true;
	}
	if (!press)
		return false;
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {	// 432155 is 432.155
		if (ntyped == 0)
			typed = 0;
		typed = typed * 10u + (uint32_t)(ev->action - ACT_DIGIT_0);
		if (++ntyped < 6u)
			return true;
	} else if (ev->action == ACT_BACK && ntyped) {
		ntyped--;
		typed /= 10u;
		return true;
	} else if (ev->action == ACT_CONTEXT) {
		ntyped = 0;
		if (scanning)
			scanning = false;
		else
			rescan = true;
		return true;
	} else if (ev->action == ACT_NAV_LEFT || ev->action == ACT_NAV_RIGHT) {
		wide = !wide;
		respace = true;
		return true;
	} else if (ev->action != ACT_SELECT) {
		return false;
	}
	if (ntyped) {
		for (; ntyped < 6u; ntyped++)
			typed *= 10u;
		ntyped = 0;
		uint32_t hz = typed * 1000u, near = (hz + 6250u) / 12500u * 12500u;

		if (wide && hz <= near && near - hz <= 500u)	// 392012 is 392.0125
			hz = near;
		if (board_tetra_in_band(hz))
			new_hz = hz;
		return true;
	}
	if (only != 0 || at < n) {
		only = only != 0 ? 0 : s[at].call.group;
		regroup = true;
	}
	return true;
}

const app_ops_t app_ops __attribute__((section(".app_ops"), used)) = {
	.draw = draw, .key = key, .redraw_ms = 300, .service = service, .release = release, .listening = listening, .streaming = plays,
};
