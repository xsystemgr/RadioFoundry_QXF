// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 M17Forge contributors
// Tools > FM radio (CONFIG_FM_RADIO, docs/spec/airband-and-broadcast.md 4.6), after the FM radio screen of RadioWorks
// (W2WFP, MIT): the broadcast band on its own screen. The station plays while the screen is open and the channel or VFO
// comes back when it closes. Up and Down search the next station, the knob steps 100 kHz, digits type a frequency
// (981 is 98.1 MHz), OK opens the memories, # saves the station with the name its RDS gives.
#include "config.h"
#if CONFIG_FM_RADIO
#include <string.h>
#include "ui_nav.h"
#include "ui_svc.h"
#include "ui_screens.h"
#include "fmt.h"
#include "font.h"
#include "gfx.h"
#include "i18n.h"
#include "codeplug/codeplug_kv.h"
#include "radio/radio.h"
#include "radio/radio_fmr.h"
#include "storage/storage.h"

#define FMR_DEFAULT_KHZ	100000u		// before anything was saved
#define FMR_TYPE_MAX	4		// digits typed: 1079 is 107.9 MHz
#define FMR_BACK_MS	5000u		// after a transmission: the channel quiet this long, then the station again
#define FMR_ASKED_MS	400u		// a request on its way: the view still shows the frequency before it

// Memories in the codeplug's settings area (docs/spec/codeplug-settings.md): a slot's key holds the frequency in 10 kHz
// units (u16) and the station's name; the last key the station played last
#define MEMS		20u
#define MEM_KEY(i)	((uint16_t)(CODEPLUG_KEY_FM_RADIO + (i)))
#define LAST_SLOT	0x1Fu
#define FOLLOW_SLOT	0x1Eu		// one byte: 1, the station isn't followed to its other frequencies
#define NAME_MAX	12u		// the RDS name is 8, a name typed may be longer
#define MEM_REC		(2u + NAME_MAX)

static uint32_t khz;			// the station asked for
static uint32_t asked_ms, quiet_ms, now;
static bool txed;			// PTT ended the station: it comes back
static char typed[FMR_TYPE_MAX + 1];
static uint16_t mem[MEMS];		// the memories' frequencies in 10 kHz units, 0 free

static uint8_t job_rec[MEM_REC], job_len;	// 0: remove the key
static uint16_t job_key;

static char named[NAME_MAX + 1u];	// the name being typed, for
static uint8_t named_slot;
static uint32_t named_khz;

static void store_job(void *ctx)
{
	(void)ctx;
	(void)(job_len ? codeplug_kv_set(job_key, job_rec, job_len) : codeplug_kv_remove(job_key));
}

static bool store(uint8_t slot, uint32_t k, const char *name)
{
	if (codeplug_foreign() || storage_job_busy())
		return false;
	uint32_t u = k / 10u;
	size_t n = strlen(name);

	while (n && name[n - 1u] == ' ')
		n--;
	job_key = MEM_KEY(slot);
	job_rec[0] = (uint8_t)u;
	job_rec[1] = (uint8_t)(u >> 8);
	memcpy(job_rec + 2, name, n);
	job_len = k ? (uint8_t)(2u + n) : 0u;
	return storage_job_post(store_job, NULL);
}

static uint32_t recall(uint8_t slot, char name[NAME_MAX + 1u])
{
	uint8_t b[MEM_REC];
	int n = codeplug_kv_get(MEM_KEY(slot), b, sizeof b);

	if (n < 2 || n > (int)sizeof b)
		return 0;
	if (name != NULL) {
		memcpy(name, b + 2, (size_t)n - 2u);
		name[n - 2] = 0;
	}
	return ((uint32_t)b[0] | (uint32_t)b[1] << 8) * 10u;
}

static bool in_band(uint32_t k) { return k >= 65000u && k <= FMR_HI_KHZ; }

static void go(uint32_t k)
{
	khz = k;
	asked_ms = now;
	radio_req_fmr(k * 1000u);
}

static void sb_mhz(sbuf_t *b, uint32_t k)
{
	sb_u32(b, k / 1000u, 1);
	sb_chr(b, '.');
	sb_u32(b, k % 1000u / 100u, 1);
	if (k % 100u / 10u)
		sb_u32(b, k % 100u / 10u, 1);
}

// Digits before the point: three from 100 MHz up, else two
bool ui_fmr_typing(void) { return typed[0] != 0; }
static size_t typed_whole(void) { return typed[0] == '1' ? 3u : 2u; }

// The typed digits as a frequency: whole MHz ("98", "100") or tenths ("981", "1015"). 0: neither
static uint32_t typed_khz(void)
{
	uint32_t v = 0;

	for (const char *p = typed; *p; p++)
		v = v * 10u + (uint32_t)(*p - '0');
	return in_band(v * 1000u) ? v * 1000u : in_band(v * 100u) ? v * 100u : 0;
}

// The memory the station is in, 1 to MEMS; 0 none
static uint8_t mem_of(uint32_t k)
{
	for (uint8_t i = 0; i < MEMS; i++)
		if (mem[i] && mem[i] * 10u == k)
			return (uint8_t)(i + 1u);
	return 0;
}

static bool mem_store(uint8_t slot, uint32_t k, const char *name)
{
	if (!store(slot, k, name)) {
		ui_toast(TR(FMR_TOAST_NOT_SAVED, "Not saved"));
		return false;
	}
	mem[slot] = (uint16_t)(k / 10u);
	return true;
}

// The station into the memory it is in already (the name heard since), else the first free one
static void mem_save(uint32_t k, const char *name)
{
	static char done[40];
	uint8_t i = mem_of(k);
	sbuf_t b;

	if (i)
		i--;
	else
		while (i < MEMS && mem[i])
			i++;
	if (i == MEMS) {
		ui_toast(TR(FMR_TOAST_FULL, "Memories full"));
		return;
	}
	if (!name[0] && mem[i])
		(void)recall(i, named);		// no name now: the one it has stays
	else
		str_copy(named, sizeof named, name);
	if (!mem_store(i, k, named))
		return;
	sb_init(&b, done, sizeof done);
	sb_str(&b, TR(FMR_TOAST_SAVED, "Saved in memory "));
	sb_u32(&b, i + 1u, 1);
	ui_toast(done);
}

static bool follow;

static void follow_set(bool on)
{
	follow = on;
	ui_svc_fmr_follow(on);
}

static uint32_t start_khz;		// opened from the VFO: the search starts here
static int8_t start_dir;

void ui_fmr_search(uint32_t k, int dir)
{
	start_khz = k;
	start_dir = (int8_t)dir;
	ui_push(SCR_FMR, 0);
}

static void fmr_enter(void)
{
	uint8_t off = 0;

	typed[0] = 0;
	txed = false;
	follow_set(codeplug_kv_get(MEM_KEY(FOLLOW_SLOT), &off, 1) != 1 || off != 1u);
	for (uint8_t i = 0; i < MEMS; i++)
		mem[i] = (uint16_t)(recall(i, NULL) / 10u);
	khz = recall(LAST_SLOT, NULL);
	if (start_dir && in_band(start_khz))
		khz = start_khz;
	go(in_band(khz) ? khz : FMR_DEFAULT_KHZ);
	if (start_dir)
		radio_req_fmr_seek(start_dir);
	start_dir = 0;
}

static void fmr_leave(void)
{
	radio_req_fmr(0);			// the channel or VFO back
	if (khz != recall(LAST_SLOT, NULL))
		(void)store(LAST_SLOT, khz, "");
}

bool ui_fmr_tick(const radio_view_t *v, uint32_t now_ms)
{
	static uint32_t drawn;

	now = now_ms;
	if (v->state == RS_TX) {
		txed = true;
		quiet_ms = now_ms;
	} else if (txed) {
		if (v->state != RS_IDLE)
			quiet_ms = now_ms;	// the answer on the channel is heard first
		else if (now_ms - quiet_ms >= FMR_BACK_MS) {
			txed = false;
			go(khz);
		}
	}
	if (v->fmr && now_ms - asked_ms >= FMR_ASKED_MS)
		khz = v->ch.rx_hz / 1000u;	// a search moves on by itself
	if (now_ms - drawn < 500u)
		return false;
	drawn = now_ms;
	return true;
}

// The programme types of EN 50067 (the Americas' are others: shown only with the 100 kHz step, Europe's)
static tr_id_t pty_name(uint8_t pty)
{
	static const tr_id_t names[] = {
		TRN(FMR_PTY_NEWS, "News"), TRN(FMR_PTY_AFFAIRS, "Current affairs"), TRN(FMR_PTY_INFO, "Information"),
		TRN(FMR_PTY_SPORT, "Sport"), TRN(FMR_PTY_EDUCATION, "Education"), TRN(FMR_PTY_DRAMA, "Drama"),
		TRN(FMR_PTY_CULTURE, "Culture"), TRN(FMR_PTY_SCIENCE, "Science"), TRN(FMR_PTY_VARIED, "Varied"),
		TRN(FMR_PTY_POP, "Pop music"), TRN(FMR_PTY_ROCK, "Rock music"), TRN(FMR_PTY_EASY, "Easy listening"),
		TRN(FMR_PTY_LIGHT, "Light classical"), TRN(FMR_PTY_CLASSICAL, "Classical music"),
		TRN(FMR_PTY_OTHER, "Other music"), TRN(FMR_PTY_WEATHER, "Weather"), TRN(FMR_PTY_FINANCE, "Finance"),
		TRN(FMR_PTY_CHILDREN, "Children"), TRN(FMR_PTY_SOCIAL, "Social affairs"),
		TRN(FMR_PTY_RELIGION, "Religion"), TRN(FMR_PTY_PHONE_IN, "Phone-in"), TRN(FMR_PTY_TRAVEL, "Travel"),
		TRN(FMR_PTY_LEISURE, "Leisure"), TRN(FMR_PTY_JAZZ, "Jazz music"), TRN(FMR_PTY_COUNTRY, "Country music"),
		TRN(FMR_PTY_NATIONAL, "National music"), TRN(FMR_PTY_OLDIES, "Oldies music"),
		TRN(FMR_PTY_FOLK, "Folk music"), TRN(FMR_PTY_DOCUMENTARY, "Documentary"),
	};

	if (pty < 1 || pty > sizeof names / sizeof names[0] || ui_svc_setting_get(UI_SET_BCAST_STEP) != 100)
		return TR_NONE;
	return names[pty - 1u];
}

static void center(const font_t *f, int y, const char *t, color_t c)
{
	int w = gfx_text_width(f, t);

	gfx_text(f, w < gfx_width() ? (gfx_width() - w) / 2 : 0, y, t, c);
}

// The radio text over the lines left, broken at spaces
static void draw_text(const char *t, int y, int end)
{
	const font_t *f = ui_layout.small;

	while (*t && y + f->h <= end) {
		char line[RDS_TEXT_MAX];
		size_t n = 0, fit = 0;

		while (*t == ' ')
			t++;
		while (t[n]) {
			line[n] = t[n];
			line[n + 1] = 0;
			n++;
			if (gfx_text_width(f, line) > gfx_width())
				break;
			if (!t[n] || t[n] == ' ' || !fit || !memchr(t, ' ', fit))
				fit = n;
		}
		if (!fit)
			break;
		line[fit] = 0;
		gfx_text(f, 0, y, line, ui_col.fg);
		t += fit;
		y += f->h;
	}
}

static void fmr_draw(void)
{
	const radio_view_t *v = ui_view();
	const ui_layout_t *L = &ui_layout;
	const font_t *sm = L->small;
	int w = gfx_width(), end = L->hint_y;
	radio_fmr_view_t f;
	char buf[40];
	sbuf_t b;

	ui_svc_fmr_view(&f);
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, TR(TITLE_FM_RADIO, "FM radio"), "") + 2;

	sb_init(&b, buf, sizeof buf);
	if (typed[0]) {
		// The point comes by itself: "10_", "103._", "103.3"
		size_t n = strlen(typed), whole = typed_whole();
		for (size_t i = 0; i <= n; i++) {
			if (i == whole)
				sb_chr(&b, '.');
			if (i < n)
				sb_chr(&b, typed[i]);
		}
		if (n <= whole)
			sb_chr(&b, '_');
	} else {
		sb_mhz(&b, khz);
	}
	const font_t *big = gfx_text_width(L->large, buf) + gfx_text_width(sm, " MHz") > w ? L->medium : L->large;
	int tw = gfx_text_width(big, buf), x = (w - tw - gfx_text_width(sm, " MHz")) / 2;
	gfx_text(big, x, y, buf, typed[0] ? ui_col.rx : ui_col.fg);
	gfx_text(sm, x + tw, y + big->ascent - sm->ascent, " MHz", ui_col.dim);
	y += big->h + 1;

	const char *why = txed || !v->fmr ? TR(FMR_BODY_PAUSED, "Paused") :
		v->bcast_fault ? TR(FMR_BODY_FAULT, "No FM receiver") : f.seeking ? TR(FMR_BODY_SEEKING, "Searching...") : NULL;
	if (y + L->medium->h <= end)
		center(L->medium, y, why ? why : f.name, why ? ui_col.warn : ui_col.rx);
	y += L->medium->h + 2;

	if (!why && y + sm->h <= end) {
		const char *st = f.stereo ? TR(FMR_BODY_STEREO, "Stereo") : TR(FMR_BODY_MONO, "Mono");
		int sw = gfx_text_width(sm, st);

		ui_draw_meter(0, y + sm->h / 4, w - sw - sm->w, sm->h / 2, v->rssi_dbm, true);
		gfx_text(sm, w - sw, y, st, f.stereo ? ui_col.fg : ui_col.dim);
		y += sm->h + 1;
	}
	uint8_t m = mem_of(khz);
	tr_id_t pty = pty_name(f.pty);
	if (!why && y + sm->h <= end) {
		sb_init(&b, buf, sizeof buf);
		if (m) {
			sb_str(&b, "M");
			sb_u32(&b, m, 1);
			sb_str(&b, "  ");
		}
		sb_str(&b, pty != TR_NONE ? tr(pty) : f.name[0] ? "RDS" : f.rds ? TR(FMR_BODY_RDS_WAIT, "RDS: reading...") :
			TR(FMR_BODY_RDS_NONE, "No RDS"));
		gfx_text(sm, 0, y, buf, ui_col.dim);
		y += sm->h + 1;
	}
	if (!why)
		draw_text(f.text, y, end);
	ui_draw_bottom(&ui_st, typed[0] ? TR(FMR_HINT_TYPING, "OK tune  Back clear") : TR(FMR_HINT, "OK memories  # save"));
	ui_draw_banner(&ui_st);
}

static bool fmr_key(const input_event_t *ev)
{
	const radio_view_t *v = ui_view();
	int dir = 0;

	if (ev->action == ACT_ENC_STEP && ev->value != 0) {
		typed[0] = 0;
		go(radio_fmr_next(khz, ev->value > 0 ? 1 : -1));
		return true;
	}
	if (ev->gesture == GESTURE_PRESS)
		dir = ev->action == ACT_NAV_UP || ev->action == ACT_NAV_RIGHT ? 1 :
		      ev->action == ACT_NAV_DOWN || ev->action == ACT_NAV_LEFT ? -1 : 0;
	if (dir != 0) {
		typed[0] = 0;
		if (v->fmr)
			radio_req_fmr_seek((int8_t)dir);
		else
			go(khz);		// paused: the station again
		return true;
	}
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9 && ev->gesture == GESTURE_PRESS) {
		size_t n = strlen(typed);

		if (n == 0 || n <= typed_whole()) {	// one digit after the point
			typed[n] = (char)('0' + (ev->action - ACT_DIGIT_0));
			typed[n + 1] = 0;
		}
		return true;
	}
	if (!typed[0] && ((ev->action == ACT_SELECT && ev->gesture == GESTURE_LONG) ||
			  (ev->action == ACT_CONTEXT && ev->gesture == GESTURE_PRESS))) {
		radio_fmr_view_t f;

		ui_svc_fmr_view(&f);
		mem_save(khz, f.name);
		return true;
	}
	if (ev->gesture != GESTURE_PRESS)
		return false;
	if (ev->action == ACT_QUICK && typed[0])
		return true;		// * for the point: it is there already
	if (ev->action == ACT_SELECT) {
		if (typed[0]) {
			uint32_t k = typed_khz();

			typed[0] = 0;
			if (k)
				go(k);
			else
				ui_toast(TR(FMR_TOAST_NOT_BCAST, "Not an FM broadcast frequency"));
		} else {
			ui_push(SCR_FMR_MEMS, 0);
		}
		return true;
	}
	if (ev->action == ACT_BACK && typed[0]) {
		typed[0] = 0;
		return true;
	}
	return false;
}

const ui_scr_def_t ui_fmr_screen = {
	.name = "fmradio", .flags = SF_FIELD, .key = fmr_key, .draw = fmr_draw, .enter = fmr_enter, .leave = fmr_leave,
};

// --- The memories, as TETRA's: OK plays one, or saves the station in an empty one; # edits. Over them the band's
// stations, and whether one is followed to its other frequencies ---

enum { H_FOUND, H_FOLLOW, HEAD };

static void mem_named(void)
{
	named[NAME_MAX] = 0;
	if (mem_store(named_slot, named_khz, named))
		ui_toast(TR(TOAST_SAVED, "Saved"));
	ui_dirty();
}

static void name_ask(uint8_t slot, uint32_t k)
{
	named_slot = slot;
	named_khz = k;
	ui_menus_name_text(named, NAME_MAX, mem_named);
}

static void mems_enter(void) { ui_frame()->focus = HEAD; }
static uint16_t mems_count(void) { return HEAD + MEMS; }

static void mems_item(uint16_t i, ui_item_t *it)
{
	char name[NAME_MAX + 1u] = "";
	sbuf_t b;

	if (i == H_FOUND) {
		str_copy(it->label, sizeof it->label, TR(FMR_ROW_BAND, "Stations here"));
		return;
	}
	if (i == H_FOLLOW) {
		str_copy(it->label, sizeof it->label, TR(FMR_ROW_FOLLOW, "Follow station"));
		str_copy(it->value, sizeof it->value, follow ? TR(VALUE_ON, "On") : TR(VALUE_OFF, "Off"));
		return;
	}
	i = (uint16_t)(i - HEAD);
	if (i >= MEMS)
		return;
	it->num = i < 10u ? (char)('0' + (i + 1u) % 10u) : 0;
	if (!mem[i]) {
		str_copy(it->label, sizeof it->label, TR(OOK_ROW_EMPTY, "(empty)"));
		it->flags |= UI_ITEM_DIM;
		return;
	}
	(void)recall((uint8_t)i, name);
	str_copy(it->label, sizeof it->label, name[0] ? name : "FM");
	sb_init(&b, it->value, sizeof it->value);
	sb_mhz(&b, mem[i] * 10u);
}

static void mems_context(uint16_t i)
{
	if (i >= HEAD && i < HEAD + MEMS && mem[i - HEAD])
		ui_push(SCR_FMR_MEM, (uint16_t)(i - HEAD));
}

static void mems_select(uint16_t i, bool hold)
{
	radio_fmr_view_t f;

	if (i == H_FOUND) {
		ui_push(SCR_FMR_FOUND, 0);
		return;
	}
	if (i == H_FOLLOW) {
		if (codeplug_foreign() || storage_job_busy()) {
			ui_toast(TR(FMR_TOAST_NOT_SAVED, "Not saved"));
			return;
		}
		follow_set(!follow);
		job_key = MEM_KEY(FOLLOW_SLOT);
		job_rec[0] = 1;
		job_len = follow ? 0 : 1;
		(void)storage_job_post(store_job, NULL);
		return;
	}
	i = (uint16_t)(i - HEAD);
	if (i >= MEMS)
		return;
	if (!mem[i]) {
		ui_svc_fmr_view(&f);
		str_copy(named, sizeof named, f.name);
		name_ask((uint8_t)i, khz);
	} else if (hold) {
		mems_context((uint16_t)(i + HEAD));
	} else {
		go(mem[i] * 10u);
		ui_pop();
	}
}

const ui_scr_def_t ui_fmr_mems_screen = {
	.name = "fmradio-mems", .flags = SF_LIST | SF_FIELD | SF_NUMBERED, .prefix = TRN(FMR_TITLE_MEMS, "FM memories"),
	.hint = TRN(FMR_HINT_MEMS, "OK play or save  # edit"),
	.count = mems_count, .item = mems_item, .select = mems_select, .context = mems_context, .enter = mems_enter,
};

// --- The band's stations: a sweep lists them with their names; OK plays one, # saves it ---

static uint32_t found_from;	// played before the sweep
static bool found_on;		// a sweep of this screen's runs, as far as it knows

static void found_sweep(bool on)
{
	found_on = on;
	if (on)
		radio_req_fmr_seek(FMR_SWEEP);
	else
		go(found_from);
}

static void found_enter(void)
{
	radio_fmr_view_t f;

	ui_svc_fmr_view(&f);
	found_from = khz;
	found_on = false;
	if (!f.found && ui_view()->fmr)
		found_sweep(true);
}

static void found_leave(void)
{
	radio_fmr_view_t f;

	ui_svc_fmr_view(&f);
	if (found_on && f.sweeping)
		found_sweep(false);
}

static uint16_t found_count(void)
{
	radio_fmr_view_t f;

	ui_svc_fmr_view(&f);
	return (uint16_t)(1u + f.found);
}

static void found_item(uint16_t i, ui_item_t *it)
{
	radio_fmr_view_t f;
	radio_fmr_found_t s;
	sbuf_t b;

	sb_init(&b, it->value, sizeof it->value);
	if (i == 0) {
		ui_svc_fmr_view(&f);
		str_copy(it->label, sizeof it->label, f.sweeping ? TR(FMR_BODY_SEEKING, "Searching...") :
			TR(FMR_ROW_AGAIN, "Search again"));
		if (f.sweeping)
			sb_mhz(&b, ui_view()->ch.rx_hz / 1000u);
		return;
	}
	if (!ui_svc_fmr_found((uint8_t)(i - 1u), &s))
		return;
	uint8_t m = mem_of(s.khz);
	char known[NAME_MAX + 1u] = "";
	if (m && !s.name[0])
		(void)recall((uint8_t)(m - 1u), known);	// none heard: the memory's
	str_copy(it->label, sizeof it->label, s.name[0] ? s.name : known[0] ? known : "FM");
	if (m) {
		sb_str(&b, "M");
		sb_u32(&b, m, 1);
		sb_str(&b, "  ");
	}
	sb_mhz(&b, s.khz);
}

static void found_context(uint16_t i)
{
	radio_fmr_found_t s;

	if (i > 0 && ui_svc_fmr_found((uint8_t)(i - 1u), &s))
		mem_save(s.khz, s.name);
}

static void found_select(uint16_t i, bool hold)
{
	radio_fmr_view_t f;
	radio_fmr_found_t s;

	if (i == 0) {
		ui_svc_fmr_view(&f);
		if (!f.sweeping)
			found_from = khz;
		found_sweep(!f.sweeping);
	} else if (hold) {
		found_context(i);
	} else if (ui_svc_fmr_found((uint8_t)(i - 1u), &s)) {
		found_on = false;
		go(s.khz);
		ui_pop();
		ui_pop();
	}
}

const ui_scr_def_t ui_fmr_found_screen = {
	.name = "fmradio-found", .flags = SF_LIST | SF_FIELD, .prefix = TRN(FMR_ROW_BAND, "Stations here"),
	.hint = TRN(FMR_HINT_FOUND, "OK play  # save"),
	.count = found_count, .item = found_item, .select = found_select, .context = found_context,
	.enter = found_enter, .leave = found_leave,
};

enum { M_NAME, M_REPLACE, M_DELETE, M_ROWS };

static uint16_t mem_count(void) { return M_ROWS; }

static void mem_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t rows[M_ROWS] = { TRN(LABEL_NAME, "Name"), TRN(FMR_ROW_SAVE, "Save this station"),
		TRN(OOK_ROW_DELETE, "Delete") };
	sbuf_t b;

	if (i >= M_ROWS)
		return;
	it->num = (char)('1' + i);
	str_copy(it->label, sizeof it->label, tr(rows[i]));
	if (i == M_NAME) {
		char name[NAME_MAX + 1u] = "";

		(void)recall((uint8_t)(ui_frame()->arg % MEMS), name);
		str_copy(it->value, sizeof it->value, name);
	} else if (i == M_REPLACE) {
		sb_init(&b, it->value, sizeof it->value);
		sb_mhz(&b, khz);
	}
}

static void mem_select(uint16_t i, bool hold)
{
	uint8_t slot = (uint8_t)(ui_frame()->arg % MEMS);
	radio_fmr_view_t f;

	(void)hold;
	if (i == M_NAME) {
		named[0] = 0;
		uint32_t k = recall(slot, named);
		if (k)
			name_ask(slot, k);
	} else if (i == M_REPLACE) {
		ui_svc_fmr_view(&f);
		if (mem_store(slot, khz, f.name)) {
			ui_toast(TR(TOAST_SAVED, "Saved"));
			ui_pop();
		}
	} else if (i == M_DELETE && mem_store(slot, 0, "")) {
		ui_toast(TR(OOK_TOAST_DELETED, "Deleted"));
		ui_pop();
	}
}

const ui_scr_def_t ui_fmr_mem_screen = {
	.name = "fmradio-mem", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TETRA_TITLE_MEM, "Memory"),
	.hint = TRN(OOK_HINT_EDIT, "OK change  Back"),
	.count = mem_count, .item = mem_item, .select = mem_select,
};
#endif
