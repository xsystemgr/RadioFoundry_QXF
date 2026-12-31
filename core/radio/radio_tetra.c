// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// TETRA receive on the radio (radio_tetra.h). The tap's blocks come in the modem's task, which must not wait for a
// decoder: they go through a queue to a task of this module's own
#include "config.h"
#if CONFIG_TETRA	// the whole file
#include <stddef.h>
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"
#include "board.h"
#include "hal_time.h"
#if CONFIG_WATCHDOG
#include "app/watchdog.h"
#endif
#include "radio/radio_tetra.h"
#include "radio/ref_trim.h"
#include "codeplug/codeplug_modes.h"
#include "radio/radio_bands.h"
#include "radio/radio_p25.h"
#include "radio/beep.h"
#include "radio/on_stack.h"
#include "ui/ui.h"
#include "ui/ui_svc.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "codeplug/codeplug_records.h"
#include "tetra/tetra_netkey.h"
#include "ui/i18n.h"
#include "dsp/rx_agc.h"
#include "radio/radio_air_mem.h"

#define RING		4096u	// samples, a power of two: 128 ms at 32 kHz; a call and a redraw together take their time
#define BLOCK		128u	// samples a turn
#define TICK_MS		20u
#define PCM_RING	2048u	// speech at 8 kHz, a power of two: 256 ms
#define PCM_PRIME	720u	// queued before a call starts to play: a frame in 18 carries no speech
#define PRIME_BLOCKS	2u	// and this many blocks more: a call that starts at that frame leaves 7 ms without them
#define CUT_MS		600u	// the queue ran dry and speech goes on within this: a hole in a call
#define TASK_STACK	256u	// words, the RTOS's; the work runs on the one below (on_stack.h)
#define STACK		5632u
#define STACK_FILL	0x5AA5A55Au
// The radio task's, below audio and the modem. Above input: where the keypad shares the display's bus, a key scan waiting
// for it lends the UI the input task's priority for a whole redraw, 80 ms
#define TASK_PRIORITY	4
#define HZ_START	390000000u
#define HEARD_MS	400u		// a call is being heard until this long after its last frame

typedef struct {
	tetra_rx_t rx;
	tetra_scan_t scan;
	int16_t ring[RING];
	int16_t pcm[PCM_RING];
	uint64_t stack[STACK / 8u];
} mem_t;
_Static_assert(sizeof(mem_t) <= RADIO_AIR_TETRA_BYTES, "TETRA does not fit the air modes' memory (radio_air_mem.h)");

static mem_t *volatile mem;		// while running
// Snapshots of the tap for the debug link (tetra_ev section): SNAP samples into the lent memory past mem_t when it has
// room, held SNAP_HOLD_MS for the host to read (READ_MEM) before the next one
#define SNAP		1024u		// 32 ms
#define SNAP_HOLD_MS	1500u
static int16_t *snap;
static volatile uint32_t snap_seq;
static uint16_t snap_n;
static uint32_t snap_ms;
static volatile uint32_t head, tail;
static volatile bool stop, stopped;
static volatile bool costly;		// running on the branch's samples (tetra_iq.c)
#if CONFIG_TETRA_TUNE
static bool tune_retry = true;		// bring-up: reading a bad burst again, which is where a block's time can go
#define RETRY_ON	tune_retry
#else
#define RETRY_ON	true
#endif
static volatile uint32_t tune_hz;
static volatile int16_t level = -130;
static SemaphoreHandle_t lock;		// the receiver: its task and the UI's calls
static TaskHandle_t task;
static radio_tetra_stats_t st;

// What outlives a session: the mode, its frequency, the filter and the marked groups
static struct {
	bool direct, filter, individual;
	bool hide_enc;			// encrypted calls aren't shown as calls
	bool no_roam;			// stay on the cell whatever its neighbors' levels (off at first: it roams)
	uint8_t n;
	uint32_t hz[2];
	uint32_t mark[TETRA_HEARD_MAX];
	uint32_t known[TETRA_SCAN_KNOWN];	// cells used, the latest first
	uint8_t band;			// tetra_bands[], or TETRA_BAND_ALL
	bool by_hand;			// no search by itself
	bool vfo_freq;			// from the VFO: on the VFO's frequency, not the last cell
	uint8_t heard_n;
	uint32_t heard[TETRA_HEARD_MAX];	// not marked, the latest first; HEARD_ENC
	bool open;			// a TETRA screen is open
	bool resume;			// it was at the last power off: opened again at start-up (ui_svc_tetra_resume)
} keep;
static volatile bool unsaved;
// On a TETRA channel keep's mode and frequencies are the channel's, and the tool's own wait here
static struct {
	bool on, direct;
	uint32_t hz[2];
} own;
static bool at_off;			// saving at power off: only then does the blob say that it was open

// The blob: version, flags (bit 0 direct, 1 filter, 2 private calls, 3 by hand, 4 VFO's frequency, 5 open at power off,
// 6 stays on its cell, 7 hides encrypted calls), the count, the band; the two frequencies,
// the marked groups and the cells used, 32 bits little endian. After the marked groups the ones only heard, up to 48
// in all (32 before v26.12.25: the cells are the last ones of the record): bits 24 and 25 tell them and an encrypted one. The cells were appended: an older one ends before them
#define BLOB_VERSION	1u
#define HEARD_ONLY	0x01000000u
#define HEARD_ENC	0x02000000u
#define SSI(x)		((x) & 0xFFFFFFu)
#define BLOB_HEAD	12u
#define BLOB_KNOWN	(BLOB_HEAD + 4u * TETRA_HEARD_MAX)
#define BLOB_KNOWN_32	(BLOB_HEAD + 4u * 32u)
#define BLOB_LEN	(BLOB_KNOWN + 4u * TETRA_SCAN_KNOWN)
_Static_assert(BLOB_LEN <= SETTINGS_PAGE_BYTES, "TETRA's blob fits a record");

static tetra_rx_t *take(void);
static void ask_key(const tetra_view_t *v);
#define NET_NONE	0xFFFFFFFFu
static volatile uint32_t key_net = NET_NONE;	// the UI's: the network last looked up for a key, as MCC << 16 | MNC

static void put32(uint8_t *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++)
		p[i] = (uint8_t)(v >> (8u * i));
}

static uint32_t get32(const uint8_t *p)
{
	return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void blob_fill(uint8_t *p, uint16_t len, void *ctx)
{
	(void)ctx;
	const uint32_t *hz = own.on ? own.hz : keep.hz;
	uint8_t n = keep.n, h = keep.heard_n;	// the UI may change it meanwhile: unsaved is then set again

	memset(p, 0, len);
	p[0] = BLOB_VERSION;
	p[1] = (uint8_t)((own.on ? own.direct : keep.direct) | keep.filter << 1 | keep.individual << 2 | keep.by_hand << 3 | keep.vfo_freq << 4 |
			 (at_off && keep.open) << 5 | keep.no_roam << 6 | keep.hide_enc << 7);
	h = h < TETRA_HEARD_MAX - n ? h : (uint8_t)(TETRA_HEARD_MAX - n);
	p[2] = (uint8_t)(n + h);
	p[3] = keep.band;
	put32(p + 4, hz[0]);
	put32(p + 8, hz[1]);
	for (unsigned i = 0; i < n; i++)
		put32(p + BLOB_HEAD + 4u * i, keep.mark[i]);
	for (unsigned i = 0; i < h; i++)
		put32(p + BLOB_HEAD + 4u * (n + i), keep.heard[i] | HEARD_ONLY);
	for (unsigned i = 0; i < TETRA_SCAN_KNOWN; i++)
		put32(p + BLOB_KNOWN + 4u * i, keep.known[i]);
}

static void blob_parse(const uint8_t *p, uint16_t len, void *ctx)
{
	(void)ctx;
	if (len < BLOB_HEAD || p[0] != BLOB_VERSION || p[2] > TETRA_HEARD_MAX || len < BLOB_HEAD + 4u * p[2])
		return;
	keep.direct = p[1] & 1u;
	keep.filter = (p[1] & 2u) != 0;
	keep.individual = (p[1] & 4u) != 0;
	keep.by_hand = (p[1] & 8u) != 0;
	keep.vfo_freq = (p[1] & 16u) != 0;
	keep.resume = (p[1] & 32u) != 0;
	keep.no_roam = (p[1] & 64u) != 0;
	keep.hide_enc = (p[1] & 128u) != 0;
	keep.band = p[3] <= TETRA_BAND_ALL ? p[3] : 0;
	keep.hz[0] = get32(p + 4);
	keep.hz[1] = get32(p + 8);
	keep.n = keep.heard_n = 0;
	for (unsigned i = 0; i < p[2]; i++) {
		uint32_t g = get32(p + BLOB_HEAD + 4u * i);

		if (g & HEARD_ONLY)
			keep.heard[keep.heard_n++] = g & ~HEARD_ONLY;
		else
			keep.mark[keep.n++] = g;
	}
	unsigned at = len >= BLOB_LEN ? BLOB_KNOWN : len >= BLOB_KNOWN_32 + 4u * TETRA_SCAN_KNOWN ? BLOB_KNOWN_32 : 0;
	for (unsigned i = 0; i < TETRA_SCAN_KNOWN && at != 0; i++)
		keep.known[i] = get32(p + at + 4u * i);
}

void radio_tetra_load(void) { (void)settings_blob_load(SETTINGS_BLOB_TETRA, blob_parse, NULL); }

// The groups heard, for the next time
static void note_heard(const tetra_rx_t *rx)
{
	uint32_t was[TETRA_HEARD_MAX];
	uint8_t n = keep.heard_n;
	tetra_heard_t g;

	memcpy(was, keep.heard, sizeof was);
	keep.heard_n = 0;
	for (uint8_t i = 0; i < TETRA_HEARD_MAX && tetra_rx_group(rx, i, &g); i++)
		if (!g.mark)
			keep.heard[keep.heard_n++] = g.ssi | (g.enc ? HEARD_ENC : 0);
	if (n != keep.heard_n || memcmp(was, keep.heard, n * sizeof *was) != 0)
		unsaved = true;
}

void radio_tetra_save(void)
{
	tetra_rx_t *rx = take();

	if (rx != NULL) {
		note_heard(rx);
		xSemaphoreGive(lock);
	}
	if (!unsaved)
		return;
	unsaved = false;
	if (!settings_blob_save(SETTINGS_BLOB_TETRA, BLOB_LEN, blob_fill, NULL))
		unsaved = true;
}

static void save_job(void *ctx)
{
	(void)ctx;
	radio_tetra_save();
}

void radio_tetra_power_off(void)
{
	at_off = true;
	unsaved = unsaved || keep.open;
	radio_tetra_save();
	at_off = false;
	unsaved = unsaved || keep.open;		// still on after all: the next save takes it back
}

static void on_tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	tune_hz = hz;
	st.tunes++;
	radio_req_tetra_tune();
}

// The modem's task, every 8 ms
static void on_samples(const int16_t *s, uint16_t n, bool gap, void *ctx)
{
	mem_t *m = ctx;
	uint32_t h = head;

	st.blocks++;
	st.gaps += gap;
	if (RING - (h - tail) < n) {
		st.dropped++;
		return;
	}
	for (uint16_t i = 0; i < n; i++)
		m->ring[(h + i) % RING] = s[i];
	__atomic_thread_fence(__ATOMIC_RELEASE);
	head = h + n;
	if (task != NULL)
		xTaskNotifyGive(task);
}

// --- The speaker ---

static volatile uint32_t pcm_head, pcm_tail;
static volatile bool streaming, stream_want;
static volatile uint32_t voice_ms;	// the last frame decoded
static bool primed, routed;
static uint8_t waited;			// blocks since there was enough to start
static uint32_t dry_ms;
static uint8_t quiet;			// blocks without sound
#define ROUTE_BLOCKS	(500u * 8u / AUDIO_BLOCK_SAMPLES)	// the amplifier stays on over a hole this long
static int16_t blk[AUDIO_BLOCK_SAMPLES];

static void on_pcm(void *ctx, const int16_t pcm[TETRA_PCM_SAMPLES])
{
	mem_t *m = ctx;
	uint32_t h = pcm_head;

	st.voice_frames++;
	voice_ms = hal_millis();
	stream_want = true;
	if (PCM_RING - (h - pcm_tail) < TETRA_PCM_SAMPLES) {
		st.voice_full++;
		return;
	}
	for (unsigned i = 0; i < TETRA_PCM_SAMPLES; i++)
		m->pcm[(h + i) % PCM_RING] = pcm[i];
	__atomic_thread_fence(__ATOMIC_RELEASE);
	pcm_head = h + TETRA_PCM_SAMPLES;
}

// A block at 8 kHz: speech when there is enough of it, beeps over it
static void next_block(void)
{
	mem_t *m = mem;
	uint32_t t = pcm_tail, n = pcm_head - t;
	bool on = false;

	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	if (primed || n < PCM_PRIME) {
		waited = 0;
	} else if (++waited > PRIME_BLOCKS) {
		primed = true;
		rx_level_start(RX_AGC_TETRA, 0);
		st.voice_cut += st.voice_dry && hal_millis() - dry_ms < CUT_MS;
	}
	if (primed && n < AUDIO_BLOCK_SAMPLES) {
		primed = false;			// the call is over, or a hole in it
		st.voice_dry++;
		dry_ms = hal_millis();
	}
	if (m != NULL && primed) {
		for (unsigned i = 0; i < AUDIO_BLOCK_SAMPLES; i++)
			blk[i] = m->pcm[(t + i) % PCM_RING];
		pcm_tail = t + AUDIO_BLOCK_SAMPLES;
		rx_level(blk, true);
		on = true;
	} else {
		memset(blk, 0, sizeof blk);
	}
#if CONFIG_BEEP
	on = beep_mix(blk) || on;
#endif
	if (on)
		quiet = 0;
	else if (routed && quiet < ROUTE_BLOCKS) {
		quiet++;
		on = true;
	}
	if (on != routed) {
		routed = on;
		if (board.audio->speaker_pcm != NULL)
			board.audio->speaker_pcm(on);
	}
}

// The audio task, a block each time
static void audio_block(const int16_t *mic, int16_t *spk, void *ctx)
{
	(void)mic;
	(void)ctx;
	st.audio_blocks++;
	next_block();
	memcpy(spk, blk, sizeof blk);
}

bool radio_tetra_streaming(void) { return streaming; }

static bool fixed;			// tuned before it opened: it starts there, with no search

static bool one_band_ok(unsigned i)
{
	return i < TETRA_BANDS && board_tetra_in_band(tetra_bands[i].lo_hz) && board_tetra_in_band(tetra_bands[i].hi_hz);
}

// Every band this radio receives, but none that lies inside another of them (390-395 MHz inside 390-400 MHz)
static uint16_t all_bands(void)
{
	uint16_t mask = 0;

	for (unsigned i = 0; i < TETRA_BANDS; i++) {
		bool inside = false;

		for (unsigned j = 0; j < TETRA_BANDS && !inside; j++)
			inside = j != i && one_band_ok(j) && tetra_bands[j].lo_hz <= tetra_bands[i].lo_hz &&
				 tetra_bands[i].hi_hz <= tetra_bands[j].hi_hz &&
				 (tetra_bands[j].lo_hz != tetra_bands[i].lo_hz || tetra_bands[j].hi_hz != tetra_bands[i].hi_hz);
		if (one_band_ok(i) && !inside)
			mask |= (uint16_t)(1u << i);
	}
	return mask;
}

static bool band_ok(uint8_t i)
{
	return i == TETRA_BAND_ALL ? all_bands() != 0 : one_band_ok(i);
}

static void set_band(tetra_scan_t *s)
{
	if (keep.band == TETRA_BAND_ALL && tetra_scan_set_bands(s, all_bands()))
		return;
	if (!band_ok(keep.band) || keep.band == TETRA_BAND_ALL ||
	    !tetra_scan_set_band(s, tetra_bands[keep.band].lo_hz, tetra_bands[keep.band].hi_hz))
		(void)tetra_scan_set_band(s, 0, 0);
}

// The cells used changed: kept, and the last one is where a start without a search goes
static void note_cells(const tetra_scan_t *s)
{
	if (memcmp(keep.known, s->known, sizeof keep.known) != 0) {
		memcpy(keep.known, s->known, sizeof keep.known);
		*(own.on ? own.hz : keep.hz) = keep.known[0];
		unsaved = true;
	}
}

static void start_mode(tetra_rx_t *rx)
{
	tetra_scan_stop(&((mem_t *)rx)->scan);		// rx is its first member
	uint32_t hz = keep.hz[keep.direct];

	if (!keep.direct || !tetra_rx_start_direct(rx, hz, hal_millis()))
		tetra_rx_start(rx, hz, hal_millis());
}

static void longest(uint32_t *max, uint32_t us)
{
	if (us > *max)
		*max = us;
}

// More work than the CPU has time for would keep the idle task out until the watchdog restarts the radio: the samples
// waiting are given up instead, and the other tasks get their turn. Speech has a hole, the radio stays on
#define STARVED_MS	1000u		// the hang check fires after 3 s (docs/spec/crash-log.md 1.1)
#define REST_MS		20u
// The longest this task keeps the idle task out before standing aside for a tick. Dropping samples is the last
// resort above (REST_MS), and it only comes after a second: between the two, a radio whose blocks cost more than
// this one's share of the time runs everything else out of air - the screen, the engines, the watchdog's own feed
#define BREATHE_MS	40u

static bool overloaded(void)
{
#if CONFIG_WATCHDOG
	const watchdog_state_t *w = watchdog_state();

	return w->seen && hal_millis() - w->last_fed_ms >= STARVED_MS;
#else
	return false;
#endif
}

// Time to read bad bursts again: not with samples waiting, nor while the idle task is kept out. At the same point
// the loop below starts standing aside, so that one radio's answer to a tight processor is not two different ones
#define SPARE_MS	BREATHE_MS

static bool spare(uint32_t waiting)
{
#if CONFIG_WATCHDOG
	const watchdog_state_t *w = watchdog_state();

	if (w->seen && hal_millis() - w->last_idle_ms >= SPARE_MS)
		return false;
#endif
	return waiting < RING / 4u;
}

static void run(void *arg)
{
	mem_t *m = arg;
	uint32_t ticked = hal_millis(), span = hal_micros(), work = 0, done = span;

	while (!stop) {
		ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(TICK_MS));
		while (!stop && head - tail >= BLOCK) {
			uint32_t t = tail, t0 = hal_micros();

			if (overloaded()) {
				if (!costly || head - t >= RING / 2) {	// costly: until then they wait, the ring holds them
					tail = t + (head - t) / BLOCK * BLOCK;
					st.rests++;
				}
				vTaskDelay(pdMS_TO_TICKS(REST_MS));
				done = hal_micros();
				continue;
			}
			__atomic_thread_fence(__ATOMIC_ACQUIRE);
			longest(&st.wait_us, t0 - done);
			xSemaphoreTake(lock, portMAX_DELAY);
			longest(&st.lock_us, hal_micros() - t0);
			tetra_rx_spare(&m->rx, RETRY_ON && spare(head - t));
			tetra_rx_samples(&m->rx, &m->ring[t % RING], BLOCK);
			xSemaphoreGive(lock);
			if (snap != NULL && snap_n < SNAP) {
				memcpy(&snap[snap_n], &m->ring[t % RING], BLOCK * sizeof(int16_t));
				snap_n = (uint16_t)(snap_n + BLOCK);
				if (snap_n >= SNAP) {
					snap_seq++;
					snap_ms = hal_millis();
				}
			} else if (snap != NULL && hal_millis() - snap_ms >= SNAP_HOLD_MS) {
				snap_n = 0;
			}
			tail = t + BLOCK;
			done = hal_micros();
			work += done - t0;
#if CONFIG_WATCHDOG
			{
				const watchdog_state_t *w = watchdog_state();

				// A tick costs four blocks of the ring's hundred and twenty-eight milliseconds, and the
				// rest of the radio needs the time between blocks more than this task needs them back to
				// back. Not once the ring is nearly full, where the samples would be thrown away anyway
				if (w->seen && hal_millis() - w->last_idle_ms >= BREATHE_MS &&
				    head - tail < RING - RING / 4) {
					vTaskDelay(1);
					done = hal_micros();
				}
			}
#endif
			longest(&st.turn_us, done - t0);
		}
		uint32_t now = hal_millis(), us = hal_micros();

		if (now - ticked >= TICK_MS) {
			ticked = now;
			xSemaphoreTake(lock, portMAX_DELAY);
			tetra_scan_tick(&m->scan, &m->rx, now, level);
			note_cells(&m->scan);
			xSemaphoreGive(lock);
		}
		if (us - span >= 1000000u) {
			st.work_us = work;
			st.span_us = us - span;
			span = us;
			work = 0;
			const uint32_t *w = (const uint32_t *)m->stack;
			uint32_t n = 0;
			while (n < STACK / 4u && w[n] == STACK_FILL)
				n++;
			st.stack_free = n * 4u;
		}
	}
}

static void tetra_task(void *arg)
{
	mem_t *m = arg;

	on_stack(run, m, m->stack + STACK / 8u);
	stopped = true;
	vTaskDelete(NULL);
}

bool radio_tetra_running(void) { return mem != NULL; }
bool radio_tetra_costly(void) { return costly; }
uint32_t radio_tetra_hz(void) { return tune_hz; }

// The radio task, every poll
void radio_tetra_level(int16_t rssi_dbm)
{
	level = rssi_dbm;
	if (stream_want && !streaming && mem != NULL && board.audio != NULL && board.audio->start != NULL)
		streaming = board.audio->start(audio_block, NULL);
}

static void defaults(void)
{
	uint32_t start = HZ_START;

	for (unsigned i = 0; i < TETRA_BANDS && !board_tetra_in_band(start); i++)
		if (one_band_ok(i))
			start = tetra_bands[i].lo_hz;
	for (unsigned i = 0; i < 2; i++)
		if (!board_tetra_in_band(keep.hz[i]))	// none yet, or kept from before the bands changed
			keep.hz[i] = start;
}

static void own_back(void)
{
	if (!own.on)
		return;
	keep.direct = own.direct;
	memcpy(keep.hz, own.hz, sizeof keep.hz);
	own.on = false;
}

// A search by itself: not on a channel, which stays on its frequency, nor where the user wants one cell only
static bool search_again(void) { return !keep.by_hand && !keep.no_roam && !own.on; }

bool radio_tetra_begin(void)
{
	const hal_baseband_t *bb = board.baseband;
	const hal_baseband_raw_t *raw;
	size_t len = 0;
	mem_t *m;

	if (mem != NULL)
		return true;
	st.begins++;
	if (lock == NULL)
		lock = xSemaphoreCreateMutex();
	m = radio_p25_idle_mem(&len);		// M17, D-STAR and YSF's: none of them runs now
	if (lock == NULL || m == NULL || len < sizeof *m || bb == NULL || bb->rx_wide_start == NULL ||
	    bb->rx_wide_counts_per_khz == 0)
		goto fail;
	defaults();
	key_net = NET_NONE;			// the receiver starts with no key: look it up again
	memset(m, 0, sizeof *m);
	snap = len >= sizeof *m + SNAP * sizeof(int16_t) ? (int16_t *)(void *)((uint8_t *)m + sizeof *m) : NULL;
	snap_n = 0;
	for (unsigned i = 0; i < STACK / 4u; i++)
		((uint32_t *)m->stack)[i] = STACK_FILL;
	if (!tetra_rx_open(&m->rx, bb->rx_wide_rate_hz, bb->rx_wide_counts_per_khz, bb->rx_wide_eq, bb->rx_wide_eq_n,
			   on_tune, NULL))
		goto fail;
	raw = bb->rx_wide_raw != NULL ? bb->rx_wide_raw(true) : NULL;
	if (raw != NULL && !tetra_rx_raw(&m->rx, raw))
		goto fail;
	tetra_rx_ring(&m->rx, m->ring, RING - 1u);
	for (unsigned i = 0; i < keep.n; i++)
		(void)tetra_rx_mark(&m->rx, keep.mark[i], true);
	for (unsigned i = 0; i < keep.heard_n && keep.n + i < TETRA_HEARD_MAX; i++)
		tetra_rx_remember(&m->rx, SSI(keep.heard[i]), (keep.heard[i] & HEARD_ENC) != 0);
	tetra_rx_filter(&m->rx, keep.filter);
	tetra_rx_private(&m->rx, keep.individual);
	tetra_rx_roam(&m->rx, !keep.no_roam);
	tetra_rx_hide_enc(&m->rx, keep.hide_enc);
	(void)tetra_rx_voice(&m->rx, tetra_tables_room(), on_pcm, m);	// false without ETSI's tables: calls are only shown
	pcm_head = pcm_tail = 0;
	primed = routed = stream_want = false;
	st.voice_frames = st.voice_full = st.voice_dry = st.voice_cut = st.audio_blocks = 0;
	head = tail = 0;
	stop = stopped = false;
	st.turn_us = st.wait_us = st.lock_us = 0;
	st.blocks = st.gaps = st.dropped = st.tunes = 0;
	set_band(&m->scan);
	m->scan.again = search_again();
	memcpy(m->scan.known, keep.known, sizeof keep.known);
	start_mode(&m->rx);			// the first on_tune
	if (!keep.direct && m->scan.again && !fixed)
		tetra_scan_search(&m->scan, &m->rx, hal_millis());
	m->scan.stay = fixed;
	fixed = false;
	if (xTaskCreate(tetra_task, "tetra", TASK_STACK, m, TASK_PRIORITY, &task) != pdPASS) {
		task = NULL;
		goto fail;
	}
	mem = m;
	costly = raw != NULL;
	if (!bb->rx_wide_start(on_samples, m)) {
		radio_tetra_end();
		goto fail;
	}
	return true;
fail:
	if (bb != NULL && bb->rx_wide_raw != NULL)
		(void)bb->rx_wide_raw(false);
	st.begin_fails++;
	return false;
}

void radio_tetra_end(void)
{
	if (mem == NULL)
		return;
	if (streaming) {
		board.audio->stop();
		if (board.audio->speaker_pcm != NULL)
			board.audio->speaker_pcm(false);
		streaming = false;
	}
	board.baseband->rx_stop();
	if (board.baseband->rx_wide_raw != NULL)
		(void)board.baseband->rx_wide_raw(false);
	stop = true;
	xTaskNotifyGive(task);
	while (!stopped)			// its stack and state are in the borrowed memory: never given back under it
		vTaskDelay(1);
	// Again, with the task gone for certain. The platform hands the chip back to the slot engine as the tap closes,
	// and a tap still open at that moment leaves the engine halted: on a radio of this family DMR then stays off
	// until the mode is entered again. Both calls do nothing where there is nothing left open
	board.baseband->rx_stop();
	if (board.baseband->rx_wide_raw != NULL)
		(void)board.baseband->rx_wide_raw(false);
	xSemaphoreTake(lock, portMAX_DELAY);
	if (own.on)
		note_heard(&mem->rx);	// the tool saves its own on closing
	mem = NULL;
	costly = false;
	task = NULL;
	own_back();
	xSemaphoreGive(lock);
}

// --- A TETRA channel ---

bool radio_tetra_fits(void)
{
	const hal_baseband_t *bb = board.baseband;

	return bb != NULL && bb->rx_wide_start != NULL && bb->rx_wide_counts_per_khz != 0;
}

bool radio_tetra_take(channel_t *ch)
{
	if (!codeplug_kind_tetra(ch->kind) || !radio_tetra_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_TETRA;
	ch->bw = RADIO_BW_25K;
	ch->tx_hz = ch->rx_hz;
	ch->rx_only = true;
	return true;
}

// It stays on the channel's frequency: no search at the start or when a cell is lost
bool radio_tetra_channel(const channel_t *ch)
{
	if (mem != NULL)
		return false;
	if (!own.on) {
		own.direct = keep.direct;
		memcpy(own.hz, keep.hz, sizeof own.hz);
		own.on = true;
	}
	keep.direct = ch->kind == CODEPLUG_KIND_TETRA_DMO;
	keep.hz[keep.direct] = ch->rx_hz;
	fixed = true;
	if (radio_tetra_begin())
		return true;
	fixed = false;
	own_back();
	return false;
}

bool radio_tetra_on_channel(void) { return own.on; }

bool radio_tetra_heard(void)
{
	return mem != NULL && stream_want && hal_millis() - voice_ms < HEARD_MS;
}

static bool no_tx(void) { return true; }
static bool tx_never(void) { return false; }
static void tx_nothing(void) { }
static uint8_t tx_idle(void) { return AIR_TX_IDLE; }

const radio_air_ops_t radio_tetra_air = {
	radio_tetra_on_channel, no_tx, tx_never, tx_never, tx_nothing, tx_nothing, tx_idle, tx_nothing,
};

void radio_tetra_stats(radio_tetra_stats_t *out)
{
	*out = st;
	out->running = mem != NULL;
	if (mem != NULL) {
		uint32_t n = mem->rx.trail_n, k = n < TETRA_TRAIL ? n : TETRA_TRAIL;

		for (uint32_t i = 0; i < k; i++)
			out->trail[i] = mem->rx.trail[(n - k + i) % TETRA_TRAIL];
		out->trail[k] = '\0';
		out->trail_n = n;
		out->voice_bad = mem->rx.voice_bad;
		out->voice_fill = mem->rx.direct ? 0 : mem->rx.dl.filled;
	}
	if (mem != NULL && !mem->rx.direct) {
		out->crc_good = mem->rx.dl.crc_good;
		out->crc_bad = mem->rx.dl.crc_bad;
		out->err_deg = tetra_rx_err_deg(&mem->rx);
		out->locked = tetra_rx_locked(&mem->rx);
		out->iq_level = tetra_rx_level(&mem->rx, &out->iq_clip, &out->iq_seen, &out->iq_want);
	}
}

// --- The screens' calls (ui_svc.h), from the UI's task ---

static tetra_rx_t *take(void)
{
	if (lock == NULL)
		return NULL;
	xSemaphoreTake(lock, portMAX_DELAY);
	if (mem != NULL)
		return &mem->rx;
	xSemaphoreGive(lock);
	return NULL;
}

void ui_svc_tetra_run(bool on)
{
	tetra_rx_t *rx = on ? NULL : take();

	keep.open = on;
	if (rx != NULL) {
		note_heard(rx);
		xSemaphoreGive(lock);
	}
	radio_req_tetra(on);
	if (!on && unsaved)
		(void)storage_job_post(save_job, NULL);	// refused: at power off
}

// Once. The blob stops saying so right away: if TETRA is what made the radio restart, it starts on the channel next time
bool ui_svc_tetra_resume(void)
{
	if (!keep.resume)
		return false;
	keep.resume = false;
	unsaved = true;
	(void)storage_job_post(save_job, NULL);
	return true;
}

bool ui_svc_tetra_view(tetra_view_t *v)
{
	if (!radio_tetra_view(v))
		return false;
	ask_key(v);				// the UI's task: the one that posts storage jobs
	return true;
}

bool radio_tetra_view(tetra_view_t *v)
{
	tetra_rx_t *rx;

	if (board.baseband == NULL || board.baseband->rx_wide_start == NULL)
		return false;
	rx = take();
	if (rx == NULL) {			// about to start
		defaults();
		memset(v, 0, sizeof *v);
		v->state = TETRA_TRYING;
		v->quality = 0xFF;
		v->direct = keep.direct;
		v->filter = keep.filter;
		v->private_calls = keep.individual;
		v->roam = !keep.no_roam;
		v->hide_enc = keep.hide_enc;
		v->marks = keep.n;
		v->hz = keep.hz[keep.direct];
		v->band = keep.band;
		v->search = !keep.by_hand;
		v->vfo_last = !keep.vfo_freq;
		v->voice = tetra_tables_ok(tetra_tables_room());
		return true;
	}
	tetra_rx_view(rx, v);
	v->scan = mem->scan.phase;
	v->scan_percent = mem->scan.percent;
	if (v->scan == TETRA_SCAN_LEVELS || v->scan == TETRA_SCAN_TRYING) {
		v->listing = mem->scan.listing;
		v->cell = false;		// passing by: not the one it stays on
	}
	if (v->scan != TETRA_SCAN_OFF)
		v->hz = mem->scan.hz;
	v->band = keep.band;
	v->search = !keep.by_hand;
	v->vfo_last = !keep.vfo_freq;
	xSemaphoreGive(lock);
	return true;
}

bool radio_tetra_roam(radio_tetra_roam_t *r)
{
	tetra_rx_t *rx = take();
	const tetra_follow_t *f;

	memset(r, 0, sizeof *r);
	if (rx == NULL)
		return false;
	f = &rx->follow;
	if (!rx->direct) {
		r->resel = rx->dl.resel;
		r->nb_n = rx->dl.nb_n < TETRA_NB_MAX ? rx->dl.nb_n : TETRA_NB_MAX;
		for (unsigned i = 0; i < r->nb_n; i++)
			r->nb_hz[i] = tetra_dl_hz(&rx->dl, rx->dl.nb[i].carrier, rx->dl.nb[i].band, rx->dl.nb[i].offset);
	}
	r->measures = f->measures;
	r->moves = f->moves;
	r->asked = f->asked;
	r->speech_asked = f->speech_asked;
	r->looks = f->looks;
	r->speech_weak = f->speech_weak;
	r->cell_dbm = f->meas_cell_dbm;
	r->db = f->meas_db;
	r->meas_n = f->meas_n;
	memcpy(r->meas_hz, f->meas_hz, sizeof r->meas_hz);
	memcpy(r->meas_dbm, f->meas_dbm, sizeof r->meas_dbm);
	r->failing = f->failing;
	if (!rx->direct)
		memcpy(r->slots, rx->dl.slot, sizeof r->slots);
	{
		const tetra_call_t *c = tetra_follow_playing(f);

		if (c != NULL) {
			r->group = c->ssi;
			r->talker = c->party;
		}
	}
	xSemaphoreGive(lock);
	return true;
}

bool radio_tetra_ev(radio_tetra_ev_t *e)
{
	tetra_rx_t *rx = take();

	memset(e, 0, sizeof *e);
	if (rx == NULL)
		return false;
	e->total = rx->ev_n;
	e->n = (uint8_t)(rx->ev_n < TETRA_EV ? rx->ev_n : TETRA_EV);
	for (unsigned i = 0; i < e->n; i++)
		e->ev[i] = rx->ev[(rx->ev_n - e->n + i) % TETRA_EV];
	e->weak_avg = rx->weak_avg;
	e->cost_avg = rx->cost_avg;
	if (!rx->direct) {
		e->agains = rx->dl.agains;
		e->again_good = rx->dl.again_good;
	}
	e->snap_addr = (uint32_t)(uintptr_t)snap;
	e->snap_seq = snap_seq;
	e->snap_len = snap != NULL ? SNAP : 0;
	xSemaphoreGive(lock);
	return true;
}

bool ui_svc_tetra_group(uint8_t i, tetra_heard_t *g)
{
	tetra_rx_t *rx = take();
	bool ok = rx != NULL && tetra_rx_group(rx, i, g);

	if (rx != NULL)
		xSemaphoreGive(lock);
	return ok;
}

// --- The network's key: a codeplug system of type 14 with the cell's MCC and MNC (tetra.md, Air interface encryption).
// Looked up by the housekeeping task when the UI sees a network it hasn't looked for yet ---
static void wipe(uint8_t key[TETRA_KEY_BYTES])
{
	for (volatile uint8_t *p = key; p < key + TETRA_KEY_BYTES; p++)
		*p = 0;
}

static void key_job(void *ctx)
{
	uint32_t net = (uint32_t)(uintptr_t)ctx;
	uint8_t key[TETRA_KEY_BYTES];
	tetra_tea_t alg = tetra_netkey_find((uint16_t)(net >> 16), (uint16_t)net, key);
	tetra_rx_t *rx = take();

	if (rx != NULL) {
		if (!rx->direct && ((uint32_t)rx->dl.mcc << 16 | rx->dl.mnc) == net)
			tetra_rx_key(rx, alg, alg != TETRA_TEA_NONE ? key : NULL);
		xSemaphoreGive(lock);
	}
	wipe(key);
}

// The key the UI puts in: filled in by its task while no job is pending
static struct {
	uint16_t mcc, mnc;
	tetra_tea_t alg;		// TETRA_TEA_NONE: remove it
	uint8_t key[TETRA_KEY_BYTES];
} put;

static void put_job(void *ctx)
{
	tetra_netkey_t r = tetra_netkey_store(put.mcc, put.mnc, put.alg, put.alg != TETRA_TEA_NONE ? put.key : NULL);

	(void)ctx;
	wipe(put.key);
	key_net = NET_NONE;			// the next view looks it up again
	if (r != TETRA_NETKEY_OK) {
		ui_event_t ev;

		memset(&ev, 0, sizeof ev);
		ev.kind = UI_EV_SAVE_FAILED;
		ev.why = r == TETRA_NETKEY_FULL ? TRN(TETRA_WHY_KEY_FULL, "No room for another network's key: not saved") :
			TRN(STORE_ERR_CODEPLUG_WRITE, "Couldn't write the codeplug: not saved");
		ui_notify(&ev);
	}
}

bool ui_svc_tetra_key(uint16_t mcc, uint16_t mnc, uint8_t alg, const uint8_t *key)
{
	if (storage_job_busy())
		return false;
	put.mcc = mcc;
	put.mnc = mnc;
	put.alg = (tetra_tea_t)alg;
	if (alg != TETRA_TEA_NONE)
		memcpy(put.key, key, sizeof put.key);
	if (storage_job_post(put_job, NULL))
		return true;
	wipe(put.key);
	return false;
}

// The UI's view: a network not looked up yet
static void ask_key(const tetra_view_t *v)
{
	uint32_t net = (uint32_t)v->mcc << 16 | v->mnc;

	if (v->direct || !v->cell || net == key_net)
		return;
	if (storage_job_post(key_job, (void *)(uintptr_t)net))
		key_net = net;			// else the next view asks again
}

static void note_marks(const tetra_rx_t *rx)
{
	keep.n = 0;
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
		if (rx->heard[i].ssi && rx->heard[i].mark) {	// in their order
			keep.mark[rx->heard[i].mark - 1u] = rx->heard[i].ssi;
			keep.n++;
		}
	keep.filter = rx->filter;		// off with the last mark
	unsaved = true;
}

bool ui_svc_tetra_mark(uint32_t ssi, bool on)
{
	tetra_rx_t *rx = take();
	bool ok = rx != NULL && tetra_rx_mark(rx, ssi, on);

	if (ok)
		note_marks(rx);
	if (rx != NULL)
		xSemaphoreGive(lock);
	return ok;
}

bool ui_svc_tetra_raise(uint32_t ssi)
{
	tetra_rx_t *rx = take();
	bool ok = rx != NULL && tetra_rx_raise(rx, ssi);

	if (ok)
		note_marks(rx);
	if (rx != NULL)
		xSemaphoreGive(lock);
	return ok;
}

void ui_svc_tetra_forget(uint32_t ssi)
{
	tetra_rx_t *rx = take();

	if (rx == NULL)
		return;
	tetra_rx_forget(rx, ssi);
	note_marks(rx);
	xSemaphoreGive(lock);
}

void ui_svc_tetra_filter(bool on)
{
	tetra_rx_t *rx = take();

	keep.filter = on;
	unsaved = true;
	if (rx != NULL) {
		tetra_rx_filter(rx, on);
		xSemaphoreGive(lock);
	}
}

void ui_svc_tetra_private(bool on)
{
	tetra_rx_t *rx = take();

	keep.individual = on;
	unsaved = true;
	if (rx != NULL) {
		tetra_rx_private(rx, on);
		xSemaphoreGive(lock);
	}
}

void ui_svc_tetra_hide_enc(bool on)
{
	tetra_rx_t *rx = take();

	keep.hide_enc = on;
	unsaved = true;
	if (rx != NULL) {
		tetra_rx_hide_enc(rx, on);
		xSemaphoreGive(lock);
	}
}

void ui_svc_tetra_roam(bool on)
{
	tetra_rx_t *rx = take();

	keep.no_roam = !on;
	unsaved = true;
	if (rx != NULL) {
		tetra_rx_roam(rx, on);
		mem->scan.again = search_again();
		xSemaphoreGive(lock);
	}
}

bool ui_svc_tetra_direct(bool on)
{
	tetra_rx_t *rx = take();

	keep.direct = on;
	unsaved = true;
	if (rx != NULL) {
		start_mode(rx);
		xSemaphoreGive(lock);
	}
	return true;
}

void ui_svc_tetra_tune(uint32_t hz)
{
	if (!board_tetra_in_band(hz))
		return;			// the VFO on a broadcast station: the last frequency stays
	tetra_rx_t *rx = take();

	keep.hz[keep.direct] = hz;
	unsaved = true;
	if (rx != NULL) {
		start_mode(rx);
		mem->scan.stay = true;
		xSemaphoreGive(lock);
	} else {
		fixed = true;
	}
}

bool ui_svc_tetra_search(const uint32_t *hz, uint8_t n)
{
	tetra_rx_t *rx = take();
	bool ok = true;

	if (rx == NULL)
		return false;
	set_band(&mem->scan);
	if (rx->direct)
		ok = tetra_scan_direct(&mem->scan, rx, hz, n, hal_millis());
	else
		tetra_scan_search(&mem->scan, rx, hal_millis());
	ok = ok && mem->scan.phase != TETRA_SCAN_OFF;
	xSemaphoreGive(lock);
	return ok;
}

void ui_svc_tetra_search_stop(void)
{
	tetra_rx_t *rx = take();

	if (rx == NULL)
		return;
	start_mode(rx);			// back where it was
	xSemaphoreGive(lock);
}

void ui_svc_tetra_watch(void)
{
	tetra_rx_t *rx;

	if (ui_backlight() == 0)		// nobody sees them: no holes in the reception for it
		return;
	rx = take();
	if (rx == NULL)
		return;
	if (mem->scan.phase == TETRA_SCAN_OFF)
		tetra_rx_watch(rx);
	xSemaphoreGive(lock);
}

bool ui_svc_tetra_reselect(void)
{
	tetra_rx_t *rx = take();
	bool ok;

	if (rx == NULL)
		return false;
	ok = !rx->direct && mem->scan.phase == TETRA_SCAN_OFF && tetra_follow_reselect(&rx->follow);
	xSemaphoreGive(lock);
	return ok;
}

void ui_svc_tetra_search_skip(void)
{
	tetra_rx_t *rx = take();

	if (rx == NULL)
		return;
	tetra_scan_skip(&mem->scan, rx, hal_millis());
	xSemaphoreGive(lock);
}

#if CONFIG_TETRA_TUNE
// Bring-up: the radio's own reference against the network's. A cell's carrier is where the network says it is, so
// the error the receiver measures on it is this radio's and nothing else. The row shows that error in Hz, which is
// what a press works from and what tells whether it worked: press until it sits near zero. The trim it writes is
// the radio's own setting, saved and applied at every start, so a radio calibrated here stays calibrated
bool ui_svc_tetra_fit_freq(uint8_t i, int8_t step, const char **name, int32_t *value)
{
	tetra_view_t v;

	if (i == 1) {		// bring-up: with it off, a block costs only what one pass over it costs
		if (step != 0) {
			tune_retry = !tune_retry;
		}
		*name = "Burst retry";
		*value = tune_retry;
		return true;
	}
	if (i != 0) {
		return false;
	}
	*name = "Fit freq Hz";
	if (!ref_trim_available() || !ui_svc_tetra_view(&v)) {
		return false;
	}
	*value = v.hz != 0 ? v.off_hz : 0;
	if (step != 0 && v.hz != 0 && v.off_hz != 0) {
		// A carrier of f heard off_hz out says the reference runs off_hz/f out: trim by as much the other way
		int32_t ppb = radio_ref_trim() + (int32_t)(((int64_t)v.off_hz * 1000000000) / (int64_t)v.hz);
		bool was = mem != NULL;

		// The synthesizer is programmed for the trim where it is tuned, so a camped receiver carries on at the
		// frequency it already has and the error reads the same however often this is pressed: it comes down
		// and up on the new trim, as the numbers above it do
		if (was) {
			radio_tetra_end();
		}
		if (ui_svc_setting_set(UI_SET_REF_TRIM, ppb)) {
			ui_svc_apply(UI_SET_REF_TRIM, ppb);
		} else {
			(void)radio_set_ref_trim(ppb);	// not saved, but the radio is trimmed for this session
		}
		if (was) {
			(void)radio_tetra_begin();
		}
	}
	return true;
}

// Bring-up: what the decode rate is made of, for a radio whose rate stays low on a cell it hears well. Where the
// samples went tells the causes apart: the queue full or samples given up means the CPU ran out, gaps mean the tap
// lost them, and blocks arriving with a poor rate mean the signal was there and did not decode
bool ui_svc_tetra_bench(uint8_t i, const char **name, uint32_t *a, uint32_t *b)
{
	radio_tetra_stats_t now;

	radio_tetra_stats(&now);
	switch (i) {
	case 0: *name = "Blocks drop"; *a = now.blocks; *b = now.dropped; break;
	case 1: *name = "Gaps rests"; *a = now.gaps; *b = now.rests; break;
	case 2: *name = "CRC good bad"; *a = now.crc_good; *b = now.crc_bad; break;
	case 3:		// the share of the time its own task was working, and how far the symbols sit from where they belong
		*name = "CPU% err";
		*a = now.span_us ? (uint32_t)((uint64_t)now.work_us * 100u / now.span_us) : 0u;
		*b = now.err_deg;
		break;
	case 4:		// what the branch arrives at against what the pulse says it should: a path driven right matches
		*name = "Level want";
		*a = now.iq_level;
		*b = now.iq_want;
		break;
	case 5:		// the share the converter could not hold, which no gain below can put back
		*name = "Clip/1k";
		*a = now.iq_seen ? (uint32_t)((uint64_t)now.iq_clip * 1000u / now.iq_seen) : 0u;
		*b = now.locked;
		break;
#if CONFIG_WATCHDOG
	case 6: {	// the whole radio's load, not this receiver's: how long the idle task has been kept out, and the
			// longest it ever was. A receiver that reads a cell well but decodes it badly while this climbs
			// is not being given the time, whatever its own share says
		const watchdog_state_t *w = watchdog_state();

		*name = "Idle out/max ms";
		*a = w->seen ? hal_millis() - w->last_idle_ms : 0u;
		*b = w->max_gap_ms;
		break;
	}
#endif
	default:
		return false;
	}
	return true;
}

bool ui_svc_tetra_wide_tune(uint8_t i, int8_t step, const char **name, uint32_t *value)
{
	const hal_baseband_t *bb = board.baseband;
	bool was;

	if (bb == NULL || bb->rx_wide_tune == NULL)
		return false;
	if (step == 0)
		return bb->rx_wide_tune(i, 0, name, value);
	was = mem != NULL;
	if (was)
		radio_tetra_end();	// the offset and the scale are read where the receiver opens
	if (!bb->rx_wide_tune(i, step, name, value)) {
		if (was)
			(void)radio_tetra_begin();
		return false;
	}
	if (was)
		(void)radio_tetra_begin();
	return true;
}
#endif

void ui_svc_tetra_search_auto(bool on)
{
	tetra_rx_t *rx = take();

	keep.by_hand = !on;
	unsaved = true;
	if (rx != NULL) {
		mem->scan.again = search_again();
		xSemaphoreGive(lock);
	}
}

void ui_svc_tetra_vfo_last(bool on)
{
	keep.vfo_freq = !on;
	unsaved = true;
}

// Which bands there are; the next search uses the one picked
bool ui_svc_tetra_band(uint8_t i) { return band_ok(i); }

void ui_svc_tetra_band_set(uint8_t i)
{
	if (band_ok(i)) {
		keep.band = i;
		unsaved = true;
	}
}

void ui_svc_tetra_cells(void)
{
	tetra_rx_t *rx = take();

	if (rx == NULL)
		return;
	set_band(&mem->scan);
	tetra_scan_cells(&mem->scan, rx, hal_millis());
	xSemaphoreGive(lock);
}

bool ui_svc_tetra_cell(uint8_t i, tetra_scan_cell_t *c)
{
	tetra_rx_t *rx = take();
	bool ok = rx != NULL && i < mem->scan.found_n;

	if (ok)
		*c = mem->scan.found[i];
	if (rx != NULL)
		xSemaphoreGive(lock);
	return ok;
}

bool ui_svc_tetra_now(tetra_mem_t *m)
{
	tetra_rx_t *rx = take();

	memset(m, 0, sizeof *m);
	if (rx == NULL)
		return false;
	m->direct = keep.direct;
	m->hz = mem->scan.phase != TETRA_SCAN_OFF ? mem->scan.hz : keep.direct ? rx->d.hz : rx->follow.cell_hz;
	m->filter = keep.filter;
	m->private_calls = keep.individual;
	m->n = keep.n;
	memcpy(m->group, keep.mark, keep.n * sizeof *keep.mark);
	xSemaphoreGive(lock);
	return m->hz != 0;
}

void ui_svc_tetra_recall(const tetra_mem_t *m)
{
	tetra_rx_t *rx = take();

	keep.direct = m->direct;
	keep.hz[m->direct] = m->hz;
	keep.individual = m->private_calls;
	keep.n = m->n;
	memcpy(keep.mark, m->group, m->n * sizeof *keep.mark);
	keep.filter = m->filter;
	unsaved = true;
	if (rx == NULL)
		return;
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
		if (rx->heard[i].mark)
			(void)tetra_rx_mark(rx, rx->heard[i].ssi, false);
	for (unsigned i = 0; i < keep.n; i++)
		(void)tetra_rx_mark(rx, keep.mark[i], true);
	tetra_rx_filter(rx, keep.filter);
	tetra_rx_private(rx, keep.individual);
	start_mode(rx);
	mem->scan.stay = true;
	xSemaphoreGive(lock);
}

#endif	// CONFIG_TETRA
