// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools > LoRa APRS (docs/spec/lora.md): the stations of the 70 cm LoRa APRS channel. Their list, and with
// CONFIG_LORA_TX our own position (by a key, at an interval or as we move) and messages; the beacon is core/lora/lora_beacon.c,
// which goes on with the app closed if told to. An app only (docs/spec/apps.md)
#pragma GCC optimize("Os")	// the receiver is core/lora
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "config.h"
#include "board.h"
#include "hal_time.h"
#include "apps/apps.h"
#include "aprs/aprs.h"
#include "aprs/aprs_fmt.h"
#include "codeplug/codeplug_kv.h"
#include "lora/lora_beacon.h"
#include "lora/lora_rx.h"
#include "position/position.h"
#include "radio/on_stack.h"
#include "radio/radio.h"
#include "storage/storage.h"
#include "ui/ui_nav.h"
#include "ui/ui_screens.h"
#include "ui/ui_svc_aprs.h"
#include "ui/fmt.h"
#include "ui/font.h"
#include "ui/gfx.h"
#include "ui/i18n.h"

#define UNDER_HZ	2000		// tuned under it: one branch can't tell the two sides of its own frequency
#define ASK_MS		2000u
#define KEEP		16u
#define TEXT		160u
#define STACK		2560u

typedef struct {
	char text[TEXT];		// CALL>DEST,PATH:information
	uint32_t ms;
	int32_t lat, lon;
	int16_t off_hz;
	uint16_t heard;
	uint8_t call;			// the call's length
	bool place;
} heard_t;

static lora_rx_t rx;
static uint64_t stack[STACK / 8u];
static heard_t kept[KEEP];		// a station each: the worker writes, the UI copies; seq is odd meanwhile
static heard_t one;			// the UI's copy
static volatile uint32_t seq, total;
static volatile uint8_t nkept;
static uint32_t feed_us;		// the provider's, since since_us
static volatile uint32_t work_us, busy_us, span_us;
static uint32_t since_us;
static bool running;			// the radio task's
static TaskHandle_t worker;
static volatile bool stop, stopped;
static uint32_t asked_ms, tuned_hz;	// the channel the receiver was opened on
static uint8_t at;			// in the order shown: newest first
static bool detail;

#if CONFIG_LORA_TX
#define ANSWER_MS	9000u
enum { B_NONE, B_ASKED, B_SENT, B_FAILED, B_NO_CALL, B_NO_POSITION };
enum { R_SEND, R_MESSAGES, R_WHEN, R_BACKGROUND, R_COMMENT, R_EACH, R_VOLTS, R_ALTITUDE, R_SYMBOL, R_SSID, R_PATH, R_POWER, R_CHANNEL,
       ROWS };
static lora_beacon_cfg_t set, saved;
static bool page;			// the beacon's is shown, on this row
static uint8_t row;
static char fdig[UI_ENTRY_MAX + 1];	// typing a custom frequency on the Frequency row
static uint8_t flen;
static bool ftyping;
static volatile bool send_now, ready;	// ready: the settings are read
static volatile uint8_t came;		// B_*, the last beacon's
static uint8_t asked_id;
static bool asking, asked_beacon;
static uint32_t ask_ms, looked_ms;
static volatile uint8_t refused;	// RADIO_LORA_*, why the last beacon failed
static volatile uint32_t beacon_ms, sent;
static bool tell;			// PTT asked for one: what becomes of it is said
#endif

static uint32_t channel_hz(void)
{
#if CONFIG_LORA_TX
	return lora_beacon_hz(&set);
#else
	return LORA_BEACON_HZ;
#endif
}

// MHz with dec decimals (3: kHz; 4: 10 Hz), e.g. 433.775 or 439.9125
static void put_mhz(sbuf_t *b, uint32_t hz, uint8_t dec)
{
	uint32_t scale = dec == 4u ? 100u : 1000u;

	sb_u32(b, hz / 1000000u, 1);
	sb_chr(b, '.');
	sb_u32(b, hz / scale % (dec == 4u ? 10000u : 1000u), dec);
}

static void barrier(void) { __sync_synchronize(); }

// --- The provider's task ---

static void on_samples(const int16_t *s, uint16_t n, bool gap, void *ctx)
{
	uint32_t t = hal_micros();

	(void)gap;
	(void)ctx;
	lora_rx_feed(&rx, s, n);
	feed_us += hal_micros() - t;
	if (t - since_us > 2000000u) {
		busy_us = feed_us + work_us;
		span_us = t - since_us;
		feed_us = work_us = 0;
		since_us = t;
	}
}

// --- The worker: under everything but the screen ---

static void on_packet(const lora_rx_packet_t *p, void *ctx)
{
	static heard_t h;
	unsigned n = 0, i, old = 0, colon = 0, to = 0;
	ax25_addr_t dst;
	aprs_parsed_t a;

	(void)ctx;
	// LoRa APRS puts "<", 0xFF and 0x01 before the text
	if (!p->crc_ok || p->len < 8u || p->p[0] != '<' || p->p[1] != 0xFFu || p->p[2] != 0x01u)
		return;
	memset(&h, 0, sizeof h);
	for (i = 3; i < p->len && n < TEXT - 1u; i++) {
		uint8_t c = p->p[i];

		h.text[n++] = c < 32u || c > 126u ? ' ' : (char)c;
	}
	while (h.call < n && h.text[h.call] != '>')
		h.call++;
	if (h.call == n || h.call < 3u || h.call > 9u)
		return;
	for (i = h.call + 1u; i < n && colon == 0; i++) {
		if (to == 0 && (h.text[i] == ',' || h.text[i] == ':'))
			to = i;
		if (h.text[i] == ':')
			colon = i;
	}
	if (colon != 0 && ax25_addr_parse(h.text + h.call + 1u, to - h.call - 1u, &dst) &&
	    aprs_parse(&dst, p->p + 3u + colon + 1u, p->len - 3u - colon - 1u, &a) && a.has_pos) {
		h.place = true;
		h.lat = a.pos.lat;
		h.lon = a.pos.lon;
	}
	h.off_hz = p->off_hz;
	h.ms = hal_millis();
#if CONFIG_LORA_TX
	aprs_lora_rx((const char *)p->p + 3, p->len - 3u, h.ms);
#endif
	for (i = 0; i < nkept && (kept[i].call != h.call || memcmp(kept[i].text, h.text, h.call) != 0); i++)
		if (h.ms - kept[i].ms > h.ms - kept[old].ms)
			old = i;
	seq++;
	barrier();
	if (i == nkept) {
		if (nkept < KEEP)
			nkept = (uint8_t)(nkept + 1u);
		else
			i = old;
		kept[i].heard = 0;
		kept[i].place = false;
	}
	h.heard = (uint16_t)(kept[i].heard + 1u);
	if (!h.place && kept[i].place) {	// a status after a position: it is still there
		h.place = true;
		h.lat = kept[i].lat;
		h.lon = kept[i].lon;
	}
	kept[i] = h;
	total++;
	barrier();
	seq++;
}

static void run(void *arg)
{
	(void)arg;
	while (!stop) {
		uint32_t t = hal_micros();

		if (lora_rx_work(&rx))
			work_us += hal_micros() - t;
		vTaskDelay(pdMS_TO_TICKS(5));
	}
}

static void task(void *arg)
{
	on_stack(run, arg, stack + STACK / 8u);
	stopped = true;
	for (;;)			// deleted from outside: this code goes away with the app
		vTaskDelay(pdMS_TO_TICKS(1000));
}

// --- The radio task ---

static void release(void)
{
	if (!running)
		return;
	board.baseband->rx_stop();
	(void)board.baseband->rx_wide_tap(HAL_WIDE_FM);
	stop = true;
	while (worker != NULL && !stopped)
		vTaskDelay(pdMS_TO_TICKS(2));
	if (worker != NULL)
		vTaskDelete(worker);
	worker = NULL;
	running = false;
}

#if CONFIG_LORA_TX
// The packet at pkt, len bytes with the three in front
static void ask(const uint8_t *pkt, uint8_t len, uint32_t now)
{
	uint8_t why;

	asked_id = (uint8_t)(radio_lora_answer(&why) + 1u);
	if (asked_id == 0)
		asked_id = 1;
	asking = true;
	ask_ms = now;
	radio_req_lora(channel_hz(), pkt, len, set.power, asked_id);
}

static void send_service(uint32_t now)
{
	static uint8_t pkt[RADIO_LORA_MAX + 1u];
	uint8_t why, len;
	size_t n;

	if (asking) {
		bool answered = radio_lora_answer(&why) == asked_id;

		if (!answered && now - ask_ms <= ANSWER_MS)
			return;
		asking = false;
		if (asked_beacon) {
			refused = answered ? why : RADIO_LORA_FAILED;
			came = refused == RADIO_LORA_SENT ? B_SENT : B_FAILED;
			sent += refused == RADIO_LORA_SENT;
		}
	}
	if (!ready || rx.state != 0)		// a packet is coming in: not over it
		return;
	n = aprs_lora_take(lora_beacon_path(&set), (char *)pkt + LORA_BEACON_HEAD, sizeof pkt - LORA_BEACON_HEAD);
	if (n != 0) {
		pkt[0] = '<';
		pkt[1] = 0xFF;
		pkt[2] = 0x01;
		asked_beacon = false;
		ask(pkt, (uint8_t)(LORA_BEACON_HEAD + n), now);
		return;
	}
	if (!send_now && now - looked_ms < 1000u)
		return;
	looked_ms = now;
	why = lora_beacon_next(&set, send_now, pkt, sizeof pkt, &len, now, ui_view()->battery_mv);
	send_now = false;
	if (why == LORA_BEACON_NOT_DUE)
		return;
	asked_beacon = true;
	beacon_ms = now;
	refused = RADIO_LORA_FAILED;
	came = why == LORA_BEACON_READY ? B_ASKED : why == LORA_BEACON_NO_CALL ? B_NO_CALL :
	       why == LORA_BEACON_NO_POSITION ? B_NO_POSITION : B_FAILED;
	if (why == LORA_BEACON_READY)
		ask(pkt, len, now);
}
#endif

static void service(bool fm_rx)
{
	const hal_baseband_t *bb = board.baseband;
	uint32_t now = hal_millis(), hz = radio_app_hz(), want = channel_hz() - UNDER_HZ;

	if (hz == 0 || !fm_rx || (running && want != tuned_hz)) {
		release();
	} else if (!running && hz == want && bb != NULL && bb->rx_wide_tap != NULL && bb->rx_wide_start != NULL &&
		   bb->rx_wide_rate_hz == LORA_RX_HZ) {
		tuned_hz = want;
		lora_rx_open(&rx, want / 1000000u, UNDER_HZ, on_packet, NULL);
		stop = stopped = false;
		if (xTaskCreate(task, "lora", 128, NULL, tskIDLE_PRIORITY + 1, &worker) != pdPASS)
			worker = NULL;
		(void)bb->rx_wide_tap(HAL_WIDE_IF);
		running = bb->rx_wide_start(on_samples, NULL);
		if (!running) {
			running = true;		// for release to undo it all
			release();
		}
	}
	if (hz != want && now - asked_ms >= (hz != 0 ? 200u : ASK_MS)) {
		asked_ms = now;
		radio_req_app_rx(want);
	}
#if CONFIG_LORA_TX
	if (hz == want)
		send_service(now);
#endif
}

static bool listening(void) { return running; }

// --- The screen ---

// The back-th newest station into one
static bool pick(unsigned back)
{
	uint32_t q, now = hal_millis();
	uint8_t n;

	do {
		q = seq;
		barrier();
		n = nkept;
		for (unsigned i = 0; i < n && back < n; i++) {
			unsigned newer = 0;

			for (unsigned k = 0; k < n; k++)
				newer += now - kept[k].ms < now - kept[i].ms || (kept[k].ms == kept[i].ms && k < i);
			if (newer == back)
				one = kept[i];
		}
		barrier();
	} while ((q & 1u) || q != seq);
	return back < n;
}

static void put_far(sbuf_t *b, uint32_t now)
{
	position_fix_t f;

	if (one.place && position_place(&f, now) != POSITION_SRC_NONE)
		sb_range(b, aprs_distance_m(f.lat, f.lon, one.lat, one.lon), aprs_bearing_deg(f.lat, f.lon, one.lat, one.lon));
}

static void put_age(sbuf_t *b, uint32_t sec)
{
	sb_u32(b, sec < 100u ? sec : sec / 60u, 1);
	sb_chr(b, sec < 100u ? 's' : 'm');
}

#if CONFIG_LORA_TX
static const struct { char table, code; tr_id_t name; } symbols[] = {
	{ '/', '[', TRN(LORA_VALUE_ON_FOOT, "On foot") }, { '/', 'b', TRN(LORA_VALUE_BICYCLE, "Bicycle") },
	{ '/', '>', TRN(LORA_VALUE_CAR, "Car") }, { '/', '<', TRN(LORA_VALUE_MOTORBIKE, "Motorbike") },
	{ '/', 'k', TRN(LORA_VALUE_TRUCK, "Truck") }, { '/', 's', TRN(LORA_VALUE_BOAT, "Boat") },
	{ '/', '-', TRN(LORA_VALUE_HOUSE, "House") }, { '/', ';', TRN(LORA_VALUE_CAMP, "Camp") },
};
#define SYMBOLS	(sizeof symbols / sizeof symbols[0])

static unsigned symbol_at(const aprs_cfg_t *c)
{
	unsigned i = 0;

	while (i < SYMBOLS && (symbols[i].table != c->sym_table || symbols[i].code != c->sym_code))
		i++;
	return i;
}

static const char *on_off(bool on) { return on ? TR(VALUE_ON, "On") : TR(VALUE_OFF, "Off"); }

static void put_row(sbuf_t *b, uint8_t i, const aprs_cfg_t *c, const aprs_view_t *v)
{
	unsigned k;

	switch (i) {
	case R_MESSAGES:
		sb_u32(b, v->unread, 1);
		sb_chr(b, '/');
		sb_u32(b, v->messages, 1);
		break;
	case R_WHEN:
		if (set.when >= LORA_BEACON_FIXED) {
			sb_str(b, tr(symbols[set.when - LORA_BEACON_FIXED].name));
		} else if (lora_beacon_minutes(set.when) == 0) {
			sb_str(b, on_off(false));
		} else {
			sb_u32(b, lora_beacon_minutes(set.when), 1);
			sb_str(b, " min");
		}
		break;
	case R_BACKGROUND: sb_str(b, on_off(set.flags & LORA_BEACON_BACKGROUND)); break;
	case R_COMMENT: sb_str(b, set.comment); break;
	case R_EACH: sb_u32(b, lora_beacon_each(set.each), 1); break;
	case R_VOLTS: sb_str(b, on_off(set.flags & LORA_BEACON_VOLTS)); break;
	case R_ALTITUDE: sb_str(b, on_off(!(set.flags & LORA_BEACON_NO_ALTITUDE))); break;
	case R_SYMBOL:
		k = symbol_at(c);
		if (k < SYMBOLS) {
			sb_str(b, tr(symbols[k].name));
		} else {
			sb_chr(b, c->sym_table);
			sb_chr(b, c->sym_code);
		}
		break;
	case R_SSID: sb_u32(b, c->ssid, 1); break;
	case R_PATH: sb_str(b, set.flags & LORA_BEACON_DIRECT ? on_off(false) : lora_beacon_path(&set)); break;
	case R_POWER: sb_str(b, ui_power_name(set.power, channel_hz())); break;
	case R_CHANNEL:
		if (ftyping) {
			for (uint8_t d = 0; d < flen; d++)
				sb_chr(b, fdig[d]);
			sb_chr(b, '_');
		} else if (set.flags & LORA_BEACON_CUSTOM) {
			put_mhz(b, channel_hz(), 4);
		} else {
			sb_str(b, set.flags & LORA_BEACON_UK ? "439.9125" : "433.775");
		}
		break;
	default: break;
	}
}

// Why the last beacon didn't go out
static const char *refusal(void)
{
	switch (refused) {
	case RADIO_LORA_BLOCKED: return TR(LORA_BODY_BLOCKED, "Transmit is blocked");
	case RADIO_LORA_MONITOR: return TR(LORA_BODY_MONITOR, "Monitor is on");
	case RADIO_LORA_BATTERY: return TR(LORA_BODY_BATTERY, "Battery too low");
	case RADIO_LORA_BUSY: return TR(LORA_BODY_BUSY, "Radio busy");
	case RADIO_LORA_CUT: return TR(LORA_BODY_CUT, "Stopped by PTT");
	default: return TR(APRS_TOAST_CANT_SEND_NOW, "Can't send now");
	}
}

static void draw_page(const font_t *f, int y, int end)
{
	static const tr_id_t names[ROWS] = { TRN(APRS_ROW_SEND_NOW, "Send position now"), TRN(TITLE_MESSAGES, "Messages"),
		TRN(APRS_LABEL_INTERVAL, "Interval"), TRN(LORA_LABEL_BACKGROUND, "In background"),
		TRN(LORA_LABEL_COMMENT, "Comment"),
		TRN(LORA_LABEL_COMMENT_EACH, "Comment every"), TRN(LORA_LABEL_VOLTS, "Battery voltage"),
		TRN(LORA_LABEL_ALTITUDE, "Altitude"),
		TRN(APRS_LABEL_SYMBOL, "Symbol"), TRX(APRS_LABEL_SSID, "SSID"), TRN(APRS_LABEL_PATH, "Path"),
		TRN(LABEL_POWER, "Power"), TRN(APRS_LABEL_FREQUENCY, "Frequency") };
	static aprs_view_t v;
	static aprs_cfg_t c;
	char buf[48], fit[48];
	sbuf_t b;
	int foot = end - f->h - 1, step = f->h + 2, w;
	uint8_t fits = (uint8_t)((foot - y) / step), first;

	aprs_get_view(&v);
	aprs_get_cfg(&c);
	if (fits == 0)
		fits = 1;
	first = (uint8_t)(row / fits * fits);
	for (uint8_t i = first; i < ROWS && i < first + fits; i++, y += step) {
		uint16_t col = i == row ? ui_col.rx : ui_col.fg;

		sb_init(&b, buf, sizeof buf);
		put_row(&b, i, &c, &v);
		w = gfx_text_width(f, tr(names[i]));
		gfx_text(f, 0, y, tr(names[i]), col);
		gfx_text_fit(f, buf, gfx_width() - w - f->w, fit, sizeof fit);
		gfx_text(f, gfx_width() - gfx_text_width(f, fit), y, fit, col);
	}
	if (came == B_FAILED && !send_now && v.call[0]) {	// the reason needs the whole line
		gfx_text_fit(f, refusal(), gfx_width(), fit, sizeof fit);
		gfx_text(f, 0, foot, fit, ui_col.warn);
		return;
	}
	gfx_text(f, 0, foot, v.call[0] ? v.call : TR(APRS_BODY_NO_CALLSIGN, "No callsign"), v.call[0] ? ui_col.dim : ui_col.warn);
	sb_init(&b, buf, sizeof buf);
	if (!v.pos_valid || came == B_NO_POSITION) {
		sb_str(&b, TR(APRS_BODY_NO_POSITION, "No position"));
	} else if (came == B_ASKED || send_now) {
		sb_str(&b, TR(SHARE_TOAST_SENDING, "Sending"));
	} else if (came == B_SENT) {
		sb_str(&b, "TX ");
		sb_u32(&b, sent, 1);
		sb_str(&b, "  ");
		put_age(&b, (hal_millis() - beacon_ms) / 1000u);
	}
	w = v.call[0] ? gfx_text_width(f, v.call) + f->w : gfx_width();
	if (w < gfx_width()) {
		gfx_text_fit(f, buf, gfx_width() - w, fit, sizeof fit);
		gfx_text(f, gfx_width() - gfx_text_width(f, fit), foot, fit,
			 !v.pos_valid || came == B_NO_POSITION ? ui_col.warn : ui_col.rx);
	}
}

// --- What is kept of it: the UI task ---

static void load(void)
{
	lora_beacon_load(&set);
	lora_beacon_use(&set);
	lora_beacon_open(hal_millis());
	saved = set;
	aprs_lora_link(true);		// off again as the tool is left (ui_apptool.c)
	barrier();
	ready = true;
}

static void store_job(void *ctx)
{
	(void)ctx;
	(void)codeplug_kv_set(CODEPLUG_KEY_LORA, &saved, sizeof saved);
}

static void store(void)
{
	bool ok = false;

	if (memcmp(&saved, &set, sizeof set) == 0)
		return;
	// Seen through to its end here: the job is code of the app's, which only this task takes away
	for (unsigned i = 0; i < 300u && storage_job_busy(); i++)
		vTaskDelay(pdMS_TO_TICKS(10));
	saved = set;
	lora_beacon_use(&set);
	if (!codeplug_foreign())
		ok = storage_job_post(store_job, NULL);
	while (ok && storage_job_busy())
		vTaskDelay(pdMS_TO_TICKS(10));
	if (!ok)
		ui_toast(TR(FMR_TOAST_NOT_SAVED, "Not saved"));
}

// OK while typing a custom frequency: take it if it parses and sits in 430-440 MHz, else keep typing (a toast says why)
static void freq_done(void)
{
	uint32_t hz;

	if (flen == 0) {
		if (set.custom_hz >= LORA_BEACON_LO_HZ && set.custom_hz <= LORA_BEACON_HI_HZ)
			ftyping = false;	// no new digits: keep the one already set
		else
			ui_toast(TR(LORA_TOAST_FREQ_RANGE, "Type a frequency, 430-440 MHz"));
		return;
	}
	hz = ui_freq_entry_hz(fdig, flen);
	if (hz == 0)
		return;			// not a whole frequency yet; the helper's toast says so
	if (hz < LORA_BEACON_LO_HZ || hz > LORA_BEACON_HI_HZ) {
		ui_toast(TR(LORA_TOAST_FREQ_RANGE, "Type a frequency, 430-440 MHz"));
		return;
	}
	set.custom_hz = hz;
	set.flags |= LORA_BEACON_CUSTOM;
	ftyping = false;
}

static void change(void)
{
	aprs_cfg_t c;
	unsigned k;

	switch (row) {
	case R_SEND: send_now = true; return;
	case R_MESSAGES: ui_push(SCR_MESSAGES, 0); return;
	case R_WHEN: set.when = (uint8_t)((set.when + 1u) % LORA_BEACON_WHENS); return;
	case R_BACKGROUND: set.flags ^= LORA_BEACON_BACKGROUND; return;
	case R_COMMENT: ui_menus_name_text(set.comment, sizeof set.comment - 1u, NULL); return;
	case R_EACH: set.each = (uint8_t)((set.each + 1u) % LORA_BEACON_EACHS); return;
	case R_VOLTS: set.flags ^= LORA_BEACON_VOLTS; return;
	case R_ALTITUDE: set.flags ^= LORA_BEACON_NO_ALTITUDE; return;
	case R_PATH: set.flags ^= LORA_BEACON_DIRECT; return;
	case R_POWER: set.power = (uint8_t)((set.power + 1u) % board.power_count); return;
	case R_CHANNEL:				// Europe -> UK -> a typed custom frequency
		if (set.flags & LORA_BEACON_CUSTOM) {
			flen = 0;		// on the custom row again: retype it
			fdig[0] = '\0';
			ftyping = true;
		} else if (set.flags & LORA_BEACON_UK) {
			set.flags = (uint8_t)((set.flags & ~LORA_BEACON_UK) | LORA_BEACON_CUSTOM);
			flen = 0;
			fdig[0] = '\0';
			ftyping = true;
		} else {
			set.flags |= LORA_BEACON_UK;
		}
		return;
	default: break;
	}
	aprs_get_cfg(&c);			// these two are the APRS settings' own
	if (row == R_SSID) {
		c.ssid = (uint8_t)((c.ssid + 1u) % 16u);
	} else {
		k = symbol_at(&c);
		k = k < SYMBOLS ? (k + 1u) % SYMBOLS : 0u;
		c.sym_table = symbols[k].table;
		c.sym_code = symbols[k].code;
	}
	ui_svc_aprs_set_cfg(&c);
}

static bool key_page(const input_event_t *ev, int dir)
{
	if (ftyping) {			// typing a custom frequency takes over the keypad
		bool press = ev->gesture == GESTURE_PRESS;

		if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
			if (press)
				(void)ui_freq_entry_digit(fdig, &flen, (char)('0' + (ev->action - ACT_DIGIT_0)));
		} else if (ev->action == ACT_SELECT && press) {
			freq_done();
		} else if (ev->action == ACT_BACK && press) {
			if (flen > 0)
				fdig[--flen] = '\0';
			else {			// nothing typed: leave the custom channel, back to the Europe preset
				ftyping = false;
				set.flags &= (uint8_t)~LORA_BEACON_CUSTOM;
			}
		}
		return true;
	}
	if (dir != 0) {
		row = (uint8_t)((row + (dir > 0 ? 1u : ROWS - 1u)) % ROWS);
		return true;
	}
	if (ev->gesture != GESTURE_PRESS)
		return false;
	if (ev->action == ACT_BACK || ev->action == ACT_CONTEXT) {
		page = false;
		store();
		return true;
	}
	if (ev->action != ACT_SELECT)
		return false;
	change();
	return true;
}

// Our message, after the counts: its tries, or that it was acknowledged
static void put_message(sbuf_t *b)
{
	static aprs_view_t v;

	aprs_get_view(&v);
	if (v.msg_tries == 0 && !v.msg_pending)
		return;
	sb_str(b, "  " GLYPH_ARROW);
	if (v.msg_acked) {
		sb_str(b, "OK");
	} else {
		sb_u32(b, v.msg_tries, 1);
		sb_chr(b, '/');
		sb_u32(b, APRS_MSG_TRIES, 1);
	}
}
#endif

#if CONFIG_LORA_TX
// PTT: the position now. Not without one, nor over the last one still under way
static void ptt_send(void)
{
	static aprs_view_t v;

	aprs_get_view(&v);
	if (send_now || came == B_ASKED)
		return;
	if (!v.call[0]) {
		ui_toast(TR(APRS_BODY_NO_CALLSIGN, "No callsign"));
	} else if (!v.pos_valid) {
		ui_toast(TR(APRS_BODY_NO_POSITION, "No position"));
	} else {
		ui_toast(TR(SHARE_TOAST_SENDING, "Sending"));
		came = B_NONE;
		tell = send_now = true;
	}
}

static void ptt_tell(void)
{
	if (!tell || send_now || came == B_NONE || came == B_ASKED)
		return;
	tell = false;
	ui_toast(came == B_SENT ? TR(LORA_TOAST_SENT, "Position sent") : came == B_NO_POSITION ?
		 TR(APRS_BODY_NO_POSITION, "No position") : came == B_NO_CALL ? TR(APRS_BODY_NO_CALLSIGN, "No callsign") : refusal());
}
#endif

static void draw(void)
{
	const font_t *f = ui_layout.small;
	int end = ui_layout.hint_y, y;
	uint32_t now = hal_millis();
	char buf[48], fit[48];
	sbuf_t b;

#if CONFIG_LORA_TX
	if (!ready)
		load();
	ptt_tell();
#endif
	gfx_clear(ui_col.bg);
	y = ui_draw_top(ui_view(), &ui_st, "LoRa APRS", "") + 1;
	sb_init(&b, buf, sizeof buf);
	put_mhz(&b, channel_hz(), 3);
	sb_chr(&b, ' ');
	if (radio_app_hz() == 0) {
		sb_str(&b, TR(FMR_BODY_PAUSED, "Paused"));
	} else {
		sb_u32(&b, total, 1);
		sb_chr(&b, '/');
		sb_u32(&b, rx.heads, 1);
		sb_chr(&b, ' ');
		sb_u32(&b, span_us >= 100u ? busy_us / (span_us / 100u) : 0, 1);
		sb_chr(&b, '%');
#if CONFIG_LORA_TX
		put_message(&b);
#endif
	}
	gfx_text(f, 0, y, buf, ui_col.dim);
	y += f->h + 2;
#if CONFIG_LORA_TX
	if (page) {
		draw_page(f, y, end);
		ui_draw_bottom(&ui_st, TR(LORA_HINT_BEACON, "OK change"));
		ui_draw_banner(&ui_st);
		return;
	}
#endif
	if (nkept == 0) {
		ui_draw_wrapped(f, TR(FT8_BODY_EMPTY, "Nothing yet"), y, end, ui_col.fg);
	} else if (detail && pick(at)) {
		sb_init(&b, buf, sizeof buf);
		put_age(&b, (now - one.ms) / 1000u);
		sb_str(&b, " x");
		sb_u32(&b, one.heard, 1);
		sb_chr(&b, ' ');
		sb_i32(&b, one.off_hz);
		sb_str(&b, " Hz");
		gfx_text(f, 0, y, buf, ui_col.dim);
		y += f->h;
		sb_init(&b, buf, sizeof buf);
		put_far(&b, now);
		gfx_text(f, 0, y, buf, ui_col.rx);
		y += f->h + 2;
		ui_draw_wrapped(f, one.text, y, end, ui_col.fg);
	} else {
		unsigned rows = (unsigned)((end - y) / (2 * f->h + 2));

		if (rows == 0)
			rows = 1;
		for (unsigned k = at / rows * rows, e = k + rows; k < e && pick(k); k++, y += 2 * f->h + 2) {
			const char *say = one.text + one.call;
			int w;

			sb_init(&b, buf, sizeof buf);
			put_age(&b, (now - one.ms) / 1000u);
			w = gfx_text_width(f, buf);
			gfx_text(f, gfx_width() - w, y, buf, ui_col.dim);
			memcpy(buf, one.text, one.call);
			buf[one.call] = '\0';
			gfx_text(f, 0, y, buf, k == at ? ui_col.rx : ui_col.fg);
			sb_init(&b, buf, sizeof buf);
			put_far(&b, now);
			if (buf[0] == '\0') {		// no distance: what it says
				while (*say && *say != ':')
					say++;
				sb_str(&b, *say ? say + 1 : "");
			}
			gfx_text_fit(f, buf, gfx_width() - f->w, fit, sizeof fit);
			gfx_text(f, f->w, y + f->h, fit, ui_col.dim);
		}
	}
#if CONFIG_LORA_TX
	ui_draw_bottom(&ui_st, detail ? TR(LORA_HINT_STATION, "OK list  # message") : TR(LORA_HINT, "OK details  # menu"));
#else
	ui_draw_bottom(&ui_st, detail ? TR(DSC_HINT_LIST, "OK list") : TR(DSC_HINT, "OK details"));
#endif
	ui_draw_banner(&ui_st);
}

static bool key(const input_event_t *ev)
{
	uint8_t n = nkept;
	int dir = ev->action == ACT_ENC_STEP ? ev->value : ev->gesture != GESTURE_PRESS ? 0 :
		  ev->action == ACT_NAV_DOWN ? 1 : ev->action == ACT_NAV_UP ? -1 : 0;

#if CONFIG_LORA_TX
	if (ev->action == ACT_PTT) {
		if (ev->gesture == GESTURE_DOWN)
			ptt_send();
		return true;
	}
	if (page)
		return key_page(ev, dir);
	if (ev->gesture == GESTURE_PRESS && ev->action == ACT_CONTEXT) {
		if (detail && pick(at)) {
			char call[10];

			memcpy(call, one.text, one.call);
			call[one.call] = '\0';
			ui_aprs_compose(call);
		} else {
			page = true;
		}
		return true;
	}
#endif
	if (dir != 0) {
		if (n)
			at = (uint8_t)(dir > 0 ? (at + 1u) % n : (at + n - 1u) % n);
		return true;
	}
	if (ev->gesture == GESTURE_PRESS && (ev->action == ACT_SELECT || (detail && ev->action == ACT_BACK))) {
		detail = !detail && n != 0;
		return true;
	}
	return false;
}

const app_ops_t app_ops __attribute__((section(".app_ops"), used)) = {
	.draw = draw, .key = key, .redraw_ms = 500, .service = service, .release = release, .listening = listening,
#if CONFIG_LORA_TX
	.ptt = true,
#endif
};
