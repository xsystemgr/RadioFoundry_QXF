// SPDX-License-Identifier: GPL-3.0-or-later
// Tools > TETRA (CONFIG_TETRA, core/tetra, docs/spec/tetra.md): the system heard, the group talking in big digits, and
// the last one. OK: network or direct mode, and the groups, to mark the ones to hear. Context key: what the network says
// about itself. Digits: a frequency
#include <string.h>
#include "ui_nav.h"
#include "ui_screens.h"
#include "fmt.h"
#include "gfx.h"
#include "hal_time.h"
#include "i18n.h"
#include "config.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "storage/storage.h"

#if CONFIG_TETRA
#include "tetra/tetra_tea.h"
#include "tetra/tetra_rx.h"
#include "tetra/tetra_scan.h"
#include "tetra/tetra_mem.h"

static bool searching(const tetra_view_t *v)
{
	return v->scan == TETRA_SCAN_LEVELS || v->scan == TETRA_SCAN_TRYING || v->scan == TETRA_SCAN_ROUND;
}

static const char *state_word(const tetra_view_t *v)
{
	if (v->direct && searching(v))
		return TR(TETRA_STATE_SCANNING, "Scanning");
	if (v->scan == TETRA_SCAN_LEVELS || v->scan == TETRA_SCAN_TRYING)
		return TR(TETRA_STATE_SEARCHING, "Looking for a network");
	if (v->direct)
		return v->network ? TR(TETRA_STATE_IS_NETWORK, "This is a network") : TR(TETRA_STATE_LISTENING, "Listening");
	switch (v->state) {
	case TETRA_TRYING: return TR(TETRA_STATE_TRYING, "Looking for the cell");
	case TETRA_MEASURING: return TR(TETRA_STATE_MEASURING, "Measuring neighbors");
	case TETRA_LOST: return TR(TETRA_STATE_LOST, "No cell found");
	default: return TR(TETRA_STATE_NO_CALL, "No call");
	}
}

static void sb_net(sbuf_t *b, const tetra_view_t *v)	// "213/112"
{
	sb_u32(b, v->mcc, 3);
	sb_chr(b, '/');
	sb_u32(b, v->mnc, 1);
}

// The network's encryption: the key there is, or whether it offers any
static void sb_enc(sbuf_t *b, const tetra_view_t *v)
{
	if (v->key && v->key_bad) {
		sb_str(b, TR(TETRA_VALUE_KEY_WRONG, "Wrong key"));
	} else if (v->key) {
		sb_str(b, TR(TETRA_VALUE_KEY, "Key"));
		sb_str(b, " TEA");
		sb_chr(b, (char)('0' + v->key));
	} else {
		sb_str(b, v->air_enc ? TR(TETRA_VALUE_OFFERED, "Offered") : TR(TETRA_VALUE_NONE, "None"));
	}
}

// How well the blocks come in, as signal bars: the level alone says nothing about a signal that fades or overlaps
static uint8_t quality_bars(uint8_t q)
{
	return q == 0xFF ? 0 : q >= 98 ? 4 : q >= 90 ? 3 : q >= 70 ? 2 : q >= 30 ? 1 : 0;
}

static void center(const font_t *f, int y, const char *s, color_t c)
{
	char t[48];

	gfx_text_fit(f, s, gfx_width(), t, sizeof t);
	gfx_text(f, (gfx_width() - gfx_text_width(f, t)) / 2, y, t, c);
}

// The biggest font the number fits in
static const font_t *big_font(const char *s)
{
	if (gfx_text_width(ui_layout.large, s) <= gfx_width())
		return ui_layout.large;
	return gfx_text_width(ui_layout.medium, s) <= gfx_width() ? ui_layout.medium : ui_layout.small;
}

static void sb_talker(sbuf_t *b, uint32_t party)
{
	if (party) {
		sb_str(b, TR(TETRA_BODY_FROM, "From "));
		sb_u32(b, party, 1);
	}
}

// A private call: "1002003 > 1002117", a side not known "?"
static void sb_pair(sbuf_t *b, uint32_t from, uint32_t to)
{
	if (from)
		sb_u32(b, from, 1);
	else
		sb_chr(b, '?');
	sb_str(b, " > ");
	sb_u32(b, to, 1);
}

static void sb_filter(sbuf_t *b, const tetra_view_t *v)
{
	if (!v->filter) {
		sb_str(b, TR(TETRA_VALUE_ALL_GROUPS, "All groups"));
		return;
	}
	sb_str(b, TR(TETRA_BODY_ONLY, "Only "));
	sb_u32(b, v->marks, 1);
	sb_str(b, v->marks == 1 ? TR(TETRA_PART_GROUP, " group") : TR(TETRA_PART_GROUPS, " groups"));
}

// The frequency being typed: "390.5____"
static char entry[UI_ENTRY_MAX + 1];
static uint8_t entry_n;

static void sb_entry(sbuf_t *b)
{
	for (unsigned i = 0; i < UI_ENTRY_MAX; i++) {
		if (i == UI_ENTRY_MHZ)
			sb_chr(b, '.');
		sb_chr(b, i < entry_n ? entry[i] : '_');
	}
}

static void sb_relay(sbuf_t *b, const tetra_view_t *v)
{
	sb_str(b, v->comm == 1 ? TR(TETRA_CHIP_REPEATER, "Rep. ") : TR(TETRA_CHIP_GATEWAY, "Gate. "));
	sb_u32(b, v->relay, 1);
}

// The receiver from y down: the carrier, the call, the last one
// The cells: this one first, then its neighbors, the strongest first, each with its level as a bar. C a control carrier
// (every neighbor a network names is one), T the traffic carrier a call is followed on. Only this cell's level moves
// during a call: a neighbor takes the receiver away from it
#define CELL_ROW_GAP	0		// the sign leaves two lines free
#define CELL_DBM_LOW	(-110)
#define CELL_DBM_SPAN	60

static void cell_row(int y, char kind, uint32_t hz, int dbm, color_t c, bool here)
{
	const font_t *f = ui_layout.small;
	char buf[16], k[2] = { kind, '\0' };
	int w = gfx_width(), x = f->w + 4, end = w - 4 * f->w - 6, n;
	sbuf_t b;

	gfx_fill(0, y + 1, f->w + 2, f->h - 2, c);
	gfx_text(f, 1, y, k, ui_col.bg);
	sb_init(&b, buf, sizeof buf);
	sb_freq(&b, hz);
	gfx_text(f, x, y, buf, here ? ui_col.fg : ui_col.dim);
	x += 9 * f->w;				// 391.00625
	if (dbm) {
		n = (dbm - CELL_DBM_LOW) * (end - x) / CELL_DBM_SPAN;
		n = n < 1 ? 1 : n > end - x ? end - x : n;
		gfx_fill(x, y + 3, end - x, f->h - 6, ui_col.line);
		gfx_fill(x, y + 3, n, f->h - 6, c);
	}
	sb_init(&b, buf, sizeof buf);
	if (dbm)
		sb_i32(&b, dbm);
	else
		sb_chr(&b, '-');
	gfx_text(f, w - gfx_text_width(f, buf), y, buf, c);
}

static bool near_hz(uint32_t a, uint32_t b) { return (a > b ? a - b : b - a) <= 3000u; }

static void draw_cells(const tetra_view_t *v, int y, int end)
{
	const font_t *f = ui_layout.small;
	int step = f->h + CELL_ROW_GAP;
	bool call = v->playing || v->follow, away = v->follow && !near_hz(v->hz, v->cell_hz);
	uint16_t shown = 0;
	char buf[24];
	sbuf_t b;

	gfx_hline(0, y, gfx_width(), ui_col.line);
	y += 3;
	gfx_text(f, 0, y, call && v->nb_n ? TR(TETRA_LABEL_CELLS_HELD, "Neighbors held") : TR(TETRA_LABEL_CELLS, "Cells"), ui_col.dim);
	for (unsigned i = 0; i < v->nb_n; i++) {
		if (!v->nb_dbm[i])
			continue;
		sb_init(&b, buf, sizeof buf);
		sb_age_long(&b, hal_millis() - v->meas_ms);
		gfx_text(f, gfx_width() - gfx_text_width(f, buf), y, buf, ui_col.dim);
		break;
	}
	y += step;
	cell_row(y, v->sysinfo && v->main_hz && !near_hz(v->main_hz, v->cell_hz) ? 'T' : 'C', v->cell_hz, v->cell_dbm,
		 away ? ui_col.dim : ui_col.rx, true);
	y += step;
	if (away && y + f->h <= end) {
		cell_row(y, 'T', v->hz, v->rssi_dbm, ui_col.rx, true);
		y += step;
	}
	for (; y + f->h <= end; y += step) {
		int best = -1;

		// The strongest not shown yet, those not measured last
		for (int i = 0; i < v->nb_n; i++)
			if (!(shown & (1u << i)) && !near_hz(v->nb_hz[i], v->cell_hz) &&
			    (best < 0 || (v->nb_dbm[i] ? v->nb_dbm[i] : -128) > (v->nb_dbm[best] ? v->nb_dbm[best] : -128)))
				best = i;
		if (best < 0)
			break;
		shown |= (uint16_t)(1u << best);
		cell_row(y, 'C', v->nb_hz[best], v->nb_dbm[best],
			 !call && v->nb_dbm[best] && v->cell_dbm && v->nb_dbm[best] > v->cell_dbm ? ui_col.warn : ui_col.dim, false);
	}
	ui_svc_tetra_watch();
}

static void draw_receiver(const tetra_view_t *v, int y)
{
	const font_t *sm = ui_layout.small;
	char buf[48];
	sbuf_t b;
	int w = gfx_width(), gap = sm->h + (gfx_height() > 64 ? 2 : 0), end = ui_layout.hint_y;
	bool small = gfx_height() <= 64, tall = gfx_height() >= UI_TALL_PX;

	// The carrier, and how well it is received
	if (!small) {
		int bw = 4 * 4 + 3, x;

		sb_init(&b, buf, sizeof buf);
		sb_freq(&b, v->hz);
		x = gfx_text(sm, 0, y, buf, ui_col.fg);
		sb_init(&b, buf, sizeof buf);
		if (v->follow)
			sb_str(&b, TR(TETRA_CHIP_CALL_CARRIER, "call"));
		else if (v->direct && v->comm && v->calls)
			sb_relay(&b, v);
		gfx_text(sm, x + sm->w, y, buf, ui_col.dim);
		gfx_icon_bars(w - bw, y, bw, sm->h - 1, 4, quality_bars(v->quality), ui_col.rx, ui_col.line);
		if (searching(v)) {
			sb_init(&b, buf, sizeof buf);
			sb_u32(&b, v->scan_percent, 1);
			sb_chr(&b, '%');
			if (v->scan_percent)
				gfx_text(sm, w - bw - sm->w / 2 - gfx_text_width(sm, buf), y, buf, ui_col.dim);
		} else if (v->quality != 0xFF) {
			sb_init(&b, buf, sizeof buf);
			sb_u32(&b, v->quality, 1);
			sb_chr(&b, '%');
			gfx_text(sm, w - bw - sm->w / 2 - gfx_text_width(sm, buf), y, buf,
				 v->quality >= 90 ? ui_col.fg : ui_col.warn);
		}
		y += gap + (tall ? sm->h : 1);
	}
	// Two lines at the bottom where there is room: the last call, the filter. What is between is the call's
	{
		bool lines = !small && end - y - 2 * gap >= ui_layout.medium->h + gap;
		int foot = end - (lines ? 2 * gap : 0), mid;
		const font_t *f;
		int call_foot = foot;

		// On a tall display the call moves up for the cells, without the empty line above it: a header and two rows at
		// least
		mid = y + ui_layout.large->h + 6;
		if (tall && lines && !v->direct && v->cell && !searching(v) &&
		    foot - 3 - mid >= 3 * (sm->h + CELL_ROW_GAP)) {
			draw_cells(v, mid, foot - 3);
			y -= sm->h;
			foot = mid;
		}
		if (entry_n) {
			sb_init(&b, buf, sizeof buf);
			sb_entry(&b);
			f = gfx_text_width(ui_layout.medium, buf) <= w ? ui_layout.medium : sm;
			mid = y + (foot - y - f->h) / 2;
			center(f, mid < y ? y : mid, buf, ui_col.fg);
		} else if (v->ssi || v->enc || v->individual) {
			color_t c = v->playing ? ui_col.rx : v->enc ? ui_col.priv : ui_col.dim;

			sb_init(&b, buf, sizeof buf);
			if (v->ssi && !v->individual)
				sb_u32(&b, v->ssi, 1);
			else
				sb_str(&b, v->individual ? TR(TETRA_STATE_INDIVIDUAL, "Private call") :
					   TR(TETRA_STATE_HIDDEN, "Hidden call"));
			f = v->ssi && !v->individual ? big_font(buf) : ui_layout.medium;
			mid = y + (foot - y - f->h - gap) / 2;
			mid = mid < y ? y : mid;
			center(f, mid, buf, c);
			mid += f->h + 1;
			sb_init(&b, buf, sizeof buf);
			if (v->playing && !v->voice)	// the call would be heard: say here why it isn't
				sb_str(&b, TR(TETRA_STATE_NO_VOICE, "No sound: no tables"));
			else if (v->playing && v->individual)
				sb_pair(&b, v->party, v->ssi);
			else if (v->playing)
				sb_talker(&b, v->party);
			else if (v->enc)
				sb_str(&b, TR(TETRA_STATE_ENCRYPTED, "Encrypted: not played"));
			else if (v->held)
				sb_str(&b, TR(TETRA_STATE_HELD, "Nobody talks now"));
			else if (v->individual)
				sb_str(&b, TR(TETRA_STATE_NOT_PLAYED, "Not played"));
			else if (v->data)
				sb_str(&b, TR(TETRA_STATE_DATA, "Data: no voice"));
			else
				sb_str(&b, TR(TETRA_STATE_NOT_MARKED, "Group not marked"));
			if (mid + sm->h <= foot)
				center(sm, mid, buf, !v->playing ? ui_col.dim : v->voice ? ui_col.fg : ui_col.warn);
		} else {
			f = gfx_text_width(ui_layout.medium, state_word(v)) <= w ? ui_layout.medium : sm;
			mid = y + (foot - y - f->h - (v->hidden && v->voice ? 1 + sm->h : 0)) / 2;
			mid = mid < y ? y : mid;
			center(f, mid, state_word(v), v->state == TETRA_LOST || v->network ? ui_col.warn : ui_col.dim);
			// A small display has no lines of their own for these
			sb_init(&b, buf, sizeof buf);
			if (!v->voice)
				sb_str(&b, TR(TETRA_STATE_NO_VOICE, "No sound: no tables"));
			else if (v->hidden) {
				sb_str(&b, TR(TETRA_CHIP_ENCRYPTED, "Encr."));
				if (v->hidden_ssi) {
					sb_chr(&b, ' ');
					sb_u32(&b, v->hidden_ssi, 1);
				}
			} else if (v->direct)
				sb_freq(&b, v->hz);
			if ((small || (v->hidden && v->voice)) && mid + f->h + 1 + sm->h <= foot)
				center(sm, mid + f->h + 1, buf, v->voice ? ui_col.dim : ui_col.warn);
		}
		foot = call_foot;
		if (lines) {
			gfx_hline(0, foot - 1, w, ui_col.line);
			if (v->last_ssi) {
				sb_init(&b, buf, sizeof buf);
				sb_str(&b, TR(TETRA_LABEL_LAST, "Last "));
				sb_u32(&b, v->last_ssi, 1);
				gfx_text(sm, 0, foot + 1, buf, ui_col.fg);
				sb_init(&b, buf, sizeof buf);
				sb_age_long(&b, hal_millis() - v->last_ms);
				gfx_text(sm, w - gfx_text_width(sm, buf), foot + 1, buf, ui_col.dim);
			}
			sb_init(&b, buf, sizeof buf);
			if (v->voice)
				sb_filter(&b, v);
			else
				sb_str(&b, TR(TETRA_STATE_NO_VOICE, "No sound: no tables"));
			gfx_text(sm, 0, foot + 1 + sm->h, buf, v->filter || !v->voice ? ui_col.warn : ui_col.dim);
		}
	}
}

// Back asks before the receiver closes: it is easy to press by mistake, and what is on the air is lost. Not on a TETRA
// channel, whose own screen goes on receiving. Nobody answers: the question goes away
#define LEAVE_MS	8000u
static bool leaving;
static uint32_t leave_ms;

static bool leave_asked(void)
{
	leaving = leaving && hal_millis() - leave_ms < LEAVE_MS;
	return leaving;
}

bool ui_tetra_ask_leave(void)
{
	if (ui_view()->ch.mode == RADIO_MODE_TETRA)
		return false;
	leaving = true;
	leave_ms = hal_millis();
	entry_n = 0;
	ui_dirty();
	return true;
}

static __attribute__((noinline)) void draw_leave(void)
{
	const char *q = TR(TETRA_ASK_LEAVE, "Leave TETRA?");
	const font_t *f = gfx_text_width(ui_layout.medium, q) + 8 <= gfx_width() ? ui_layout.medium : ui_layout.small;
	int h = 2 * f->h, y = (gfx_height() - h) / 2;

	gfx_fill(0, y, gfx_width(), h, ui_col.bg);
	gfx_rect(0, y, gfx_width(), h, ui_col.warn);
	center(f, y + f->h / 2, q, ui_col.warn);
}

static void tetra_draw(void)
{
	tetra_view_t v;
	char net[24];
	sbuf_t b;
	int y;
	bool ok = ui_svc_tetra_view(&v);

	gfx_clear(ui_col.bg);
	sb_init(&b, net, sizeof net);
	if (ok && v.direct)
		sb_str(&b, TR(TETRA_CHIP_DIRECT, "direct"));
	else if (ok && v.cell)
		sb_net(&b, &v);
	y = ui_draw_top(ui_view(), &ui_st, "TETRA", net) + 2;
	if (ok)
		draw_receiver(&v, y);
	else
		gfx_text(ui_layout.small, 0, y, TR(TETRA_WHY_NO_RECEIVER, "Not on this radio"), ui_col.warn);
	if (leave_asked())
		draw_leave();
	ui_draw_bottom(&ui_st, leaving ? TR(TETRA_HINT_LEAVE, "OK leave  Back stay") :
		entry_n ? TR(APRS_HINT_TYPING, "0-9 type  OK set  Back") :
		TR(TETRA_HINT, "OK options  # info  Back"));
	ui_draw_banner(&ui_st);
}

void ui_tetra_home(int y)
{
	tetra_view_t v;

	entry_n = 0;			// one left half typed in the tool
	if (ui_svc_tetra_view(&v))
		draw_receiver(&v, y);
}

static bool tetra_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS;
	tetra_view_t v;

	if (leave_asked() && (press || ev->gesture == GESTURE_LONG)) {
		leaving = false;		// any other key stays, and does its own
		ui_dirty();
		if (ev->action == ACT_SELECT)
			ui_pop();
		if (ev->action == ACT_SELECT || ev->action == ACT_BACK)
			return true;
	}
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
		if (press && ui_svc_tetra_view(&v))
			(void)ui_tetra_entry_digit(entry, &entry_n, (char)('0' + (ev->action - ACT_DIGIT_0)));
		ui_dirty();
		return true;
	}
	if (entry_n && press) {
		uint32_t hz;

		ui_dirty();
		if (ev->action == ACT_BACK) {
			entry[--entry_n] = '\0';
			return true;
		}
		if (ev->action == ACT_SELECT) {
			hz = ui_tetra_entry_hz(entry, entry_n);
			if (hz) {			// else the toast says why: still typing
				ui_svc_tetra_tune(hz);
				entry_n = 0;
			}
			return true;
		}
		entry_n = 0;				// another key leaves the entry
		return false;
	}
	if (press && (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) && ui_svc_tetra_view(&v) &&
	    v.scan == TETRA_SCAN_HOLD) {
		ui_svc_tetra_search_skip();	// the scan goes on
		ui_dirty();
		return true;
	}
	// The knob in a call on a network: a better cell now, not after the call (a long one in a car leaves none). It
	// steps nothing else here
	if (ev->action == ACT_ENC_STEP && ui_svc_tetra_view(&v) && !v.direct && v.playing) {
		ui_toast(ui_svc_tetra_reselect() ? TR(TETRA_TOAST_RESELECT, "Looking for a better cell") :
			 !v.roam		 ? TR(TETRA_TOAST_CELL_KEPT, "Change cell is off") :
						   TR(TETRA_TOAST_NO_NEIGHBORS, "No neighbor cells to try"));
		return true;
	}
	if (press && ev->action == ACT_BACK)
		return ui_tetra_ask_leave();
	if (!press || (ev->action != ACT_SELECT && ev->action != ACT_CONTEXT))
		return false;
	ui_push(ev->action == ACT_SELECT ? SCR_TETRA_GROUPS : SCR_TETRA_INFO, 0);
	return true;
}

static void tetra_enter(void)
{
	entry_n = 0;
	leaving = false;
}

const ui_scr_def_t ui_tetra_screen = {
	.name = "tetra", .flags = SF_FIELD, .draw = tetra_draw, .key = tetra_key, .enter = tetra_enter,
};

// --- Why no call is heard: the image has no speech tables (docs/spec/tetra.md, "Voice") ---

static uint16_t voice_first, voice_max;

static void voice_enter(void) { voice_first = 0; }

static void voice_draw(void)
{
	voice_max = (uint16_t)ui_draw_text_page(ui_view(), &ui_st, TR(TETRA_TITLE_VOICE, "TETRA: no sound"),
		TR(TETRA_BODY_NO_TABLES, "No sound yet: the TETRA speech tables are missing. "
			"To add them, install again from the web and choose ETSI's file when it asks. "
			"The radio is fine: it still shows the calls. The tables are ETSI's, so the firmware "
			"can't bring them."), &voice_first, false);
}

static bool voice_key(const input_event_t *ev)
{
	if (ev->gesture == GESTURE_PRESS && ev->action == ACT_SELECT) {
		ui_pop();
		return true;
	}
	return ui_text_page_key(ev, &voice_first, voice_max);
}

const ui_scr_def_t ui_tetra_voice_screen = {
	.name = "tetra-voice", .flags = SF_FIELD | SF_NO_STRIP, .draw = voice_draw, .key = voice_key, .enter = voice_enter,
};

// Tools > TETRA. Without the tables the page above comes first, every time: the radio
// seems broken to who doesn't know. The network page opens it too
// One thing of the view, for those that go on to another screen: the view is off the UI's stack by then
enum { VIEW_ANY, VIEW_NO_VOICE, VIEW_VFO_LAST };
static __attribute__((noinline)) bool view_says(uint8_t what)
{
	tetra_view_t v;

	return ui_svc_tetra_view(&v) && (what == VIEW_ANY || (what == VIEW_NO_VOICE ? !v.voice : v.vfo_last));
}

void ui_tetra_open(void)
{
	ui_svc_tetra_run(true);
	ui_push(SCR_TETRA, 0);
	if (view_says(VIEW_NO_VOICE))
		ui_push(SCR_TETRA_VOICE, 0);
}

// Without the page about the tables: whoever left it open has seen it
void ui_tetra_resume(void)
{
	ui_svc_tetra_run(true);
	ui_push(SCR_TETRA, 0);
}

// From the VFO's mode tile: the VFO's frequency, in the mode it was left in, or the last cell where the setting says so
// (a frequency can still be typed). False where it can't
bool ui_tetra_from_vfo(uint32_t hz)
{
	if (!view_says(VIEW_ANY))
		return false;
	if (!view_says(VIEW_VFO_LAST))
		ui_svc_tetra_tune(hz);
	ui_tetra_open();
	return true;
}

// --- The options: the mode, the filter, private calls; then the groups: marked ones, then the latest heard. Digits type one, as "Add group" does ---

enum { G_MODE, G_SEARCH, G_MEMS, G_HEAR, G_PRIVATE, G_ROAM, G_ADD, G_KEY, G_ENC, G_FIRST };	// the rows above the groups

static char digits[8 + 1];
static uint8_t ndigits;
static bool adding;			// the entry is open, with no digit yet

static uint16_t groups_count(void)
{
	tetra_heard_t g;
	uint16_t n = 0;

	while (n < TETRA_HEARD_MAX && ui_svc_tetra_group((uint8_t)n, &g))
		n++;
	return (uint16_t)(n + G_FIRST);
}

static void groups_item(uint16_t i, ui_item_t *it)
{
	tetra_view_t v;
	tetra_heard_t g;
	sbuf_t b;

	if (i < G_FIRST) {
		if (!ui_svc_tetra_view(&v))
			return;
		sb_init(&b, it->value, sizeof it->value);
		if (i == G_MODE) {
			str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_MODE, "Mode"));
			sb_str(&b, v.direct ? TR(TETRA_VALUE_DIRECT, "Direct (DMO)") : TR(TETRA_VALUE_NETWORK, "Network (TMO)"));
			return;
		}
		if (i == G_SEARCH) {
			str_copy(it->label, sizeof it->label, v.direct ? TR(TETRA_LABEL_SCAN, "Scan") : TR(TETRA_LABEL_SEARCH, "Search"));
			if (searching(&v))
				sb_str(&b, TR(TETRA_VALUE_RUNNING, "Running"));
			else if (!v.direct && v.search && v.roam)
				sb_str(&b, TR(TETRA_VALUE_AUTO, "Automatic"));
			return;
		}
		if (i == G_MEMS) {
			str_copy(it->label, sizeof it->label, TR(TETRA_TITLE_MEMS, "Memories"));
			return;
		}
		if (i == G_ADD) {
			str_copy(it->label, sizeof it->label, TR(TETRA_ROW_ADD, "Add group"));
			return;
		}
		if (i == G_KEY) {
			str_copy(it->label, sizeof it->label, TR(TETRA_TITLE_KEY, "Encryption key"));
			if (v.key)
				sb_enc(&b, &v);
			return;
		}
		if (i == G_ENC) {
			str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_ENC_CALLS, "Encrypted calls"));
			sb_str(&b, v.hide_enc ? TR(TETRA_VALUE_HIDE, "Hide") : TR(TETRA_VALUE_SHOW, "Show"));
			return;
		}
		if (i == G_PRIVATE) {
			str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_PRIVATE, "Private calls"));
			sb_str(&b, !v.private_calls ? TR(VALUE_OFF, "Off") : v.filter ? TR(TETRA_VALUE_OF_GROUPS, "Of my groups") :
				TR(TETRA_VALUE_ALL, "All"));
			return;
		}
		if (i == G_ROAM) {
			// Off: stays on this cell, for a network whose cells carry different calls
			str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_CHANGE_CELL, "Change cell"));
			sb_str(&b, v.roam ? TR(VALUE_ON, "On") : TR(VALUE_OFF, "Off"));
			return;
		}
		str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_HEAR, "Hear"));
		sb_str(&b, v.filter ? TR(TETRA_VALUE_MARKED, "Marked") : TR(TETRA_VALUE_ALL_GROUPS, "All groups"));
		return;
	}
	if (!ui_svc_tetra_group((uint8_t)(i - G_FIRST), &g))
		return;
	sb_init(&b, it->label, sizeof it->label);
	sb_chr(&b, '[');			// a marked one's place: the first ones cut in on the others
	if (g.mark)
		sb_u32(&b, g.mark, 1);
	else
		sb_chr(&b, ' ');
	sb_str(&b, "] ");
	sb_u32(&b, g.ssi, 1);
	sb_init(&b, it->value, sizeof it->value);
	if (!g.heard)
		it->flags |= UI_ITEM_DIM;
	if (g.enc) {
		sb_str(&b, TR(TETRA_CHIP_ENCRYPTED, "Encr."));
	} else if (!g.heard) {
		sb_chr(&b, '-');
	} else {
		sb_age(&b, hal_millis() - g.ms);
	}
}

// The list is in order of marks: the focus goes with the group
static void focus_group(uint32_t ssi)
{
	tetra_heard_t at;

	for (uint8_t k = 0; k < TETRA_HEARD_MAX && ui_svc_tetra_group(k, &at); k++)
		if (at.ssi == ssi)
			ui_frame()->focus = (uint16_t)(k + G_FIRST);
}

static void groups_select(uint16_t i, bool hold)
{
	tetra_view_t v;
	tetra_heard_t g;

	if (!ui_svc_tetra_view(&v))
		return;
	if (i == G_MODE) {
		if (!ui_svc_tetra_direct(!v.direct))
			ui_toast(TR(TETRA_WHY_NO_RECEIVER, "Not on this radio"));
	} else if (i == G_SEARCH) {
		ui_push(SCR_TETRA_SEARCH, 0);
		return;
	} else if (i == G_MEMS) {
		ui_push(SCR_TETRA_MEMS, 0);
		return;
	} else if (i == G_KEY) {
		ui_push(SCR_TETRA_KEY, 0);
		return;
	} else if (i == G_ADD) {
		adding = true;
	} else if (i == G_PRIVATE) {
		ui_svc_tetra_private(!v.private_calls);
	} else if (i == G_ENC) {
		ui_svc_tetra_hide_enc(!v.hide_enc);
	} else if (i == G_ROAM) {
		ui_svc_tetra_roam(!v.roam);
	} else if (i == G_HEAR) {
		if (!v.filter && !v.marks)
			ui_toast(TR(TETRA_TOAST_MARK_FIRST, "Mark a group first"));
		else
			ui_svc_tetra_filter(!v.filter);
	} else if (ui_svc_tetra_group((uint8_t)(i - G_FIRST), &g)) {
		if (hold && g.mark)
			(void)ui_svc_tetra_raise(g.ssi);	// one place up
		else
			ui_svc_tetra_mark(g.ssi, !g.mark);
		focus_group(g.ssi);
	}
	ui_dirty();
}

static void groups_context(uint16_t i)
{
	tetra_heard_t g;

	if (i < G_FIRST || !ui_svc_tetra_group((uint8_t)(i - G_FIRST), &g))
		return;
	ui_svc_tetra_forget(g.ssi);
	ui_toast(TR(OOK_TOAST_DELETED, "Deleted"));
	ui_dirty();
}

static const char *groups_body(void)
{
	static char t[32];
	sbuf_t b;

	if (!ndigits && !adding)
		return NULL;
	sb_init(&b, t, sizeof t);
	sb_str(&b, TR(TETRA_LABEL_GROUP, "Group "));
	sb_str(&b, digits);
	sb_chr(&b, '_');
	return t;
}

static bool groups_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS;

	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
		if (press && ndigits < 8) {
			digits[ndigits++] = (char)('0' + (ev->action - ACT_DIGIT_0));
			digits[ndigits] = '\0';
			adding = true;
			ui_dirty();
		}
		return true;
	}
	if (!adding || !press)
		return false;
	if (ev->action == ACT_BACK) {
		adding = ndigits > 1;		// with the last digit, or without any, the entry closes
		if (ndigits)
			digits[--ndigits] = '\0';
	} else if (ev->action == ACT_SELECT && !ndigits) {
		adding = false;
	} else if (ev->action == ACT_SELECT) {
		uint32_t ssi = 0;

		for (uint8_t k = 0; k < ndigits; k++)
			ssi = ssi * 10u + (uint32_t)(digits[k] - '0');
		if (ssi == 0 || ssi > 0xFFFFFFu)
			ui_toast(TR(TETRA_TOAST_RANGE, "1 to 16777215"));
		else if (!ui_svc_tetra_mark(ssi, true))
			ui_toast(TR(TETRA_TOAST_FULL, "The list is full"));
		else {
			ndigits = 0;
			adding = false;
			focus_group(ssi);
		}
		digits[ndigits] = '\0';
	} else {
		ndigits = 0;		// another key leaves the entry
		digits[0] = '\0';
		adding = false;
		ui_dirty();
		return ev->action == ACT_CONTEXT;	// not the focused group's removal
	}
	ui_dirty();
	return true;
}

static void groups_enter(void)
{
	ndigits = 0;
	digits[0] = '\0';
	adding = false;
}

const ui_scr_def_t ui_tetra_groups_screen = {
	.name = "tetra-groups", .flags = SF_LIST | SF_FIELD, .prefix = TRN(TETRA_TITLE_GROUPS, "TETRA options"),
	.hint = TRN(TETRA_HINT_GROUPS, "OK mark  # remove  Back"),
	.count = groups_count, .item = groups_item, .select = groups_select, .context = groups_context, .key = groups_key, .body = groups_body,
	.enter = groups_enter,
};

// --- The network's key, typed: 20 hexadecimal digits. The keypad has 0-9; Up / Down and the knob step the last one 0-F,
// as a P25 NAC in the channel editor ---

enum { K_CIPHER, K_NET, K_STATE, K_SAVE, K_DELETE };
#define KEY_DIGITS	(2u * TETRA_KEY_BYTES)

static uint8_t kd[KEY_DIGITS], kd_n;	// a digit each, 0-15
static uint8_t k_alg;			// 1-3
static bool k_net;			// k_mcc, k_mnc known: the network the key is for, not changed while one is typed
static uint16_t k_mcc, k_mnc;
static bool k_delete;			// OK once on Delete

static void key_clear(void)
{
	memset(kd, 0, sizeof kd);
	kd_n = 0;
	k_delete = false;
}

static bool key_view(tetra_view_t *v)
{
	if (!ui_svc_tetra_view(v))
		return false;
	if (v->cell && !v->direct && (!k_net || !kd_n)) {
		k_mcc = v->mcc;
		k_mnc = v->mnc;
		k_net = true;
	}
	return true;
}

static void key_enter(void)
{
	tetra_view_t v;

	key_clear();
	k_net = false;
	k_alg = key_view(&v) && v.key ? v.key : (uint8_t)TETRA_TEA1;
}

static uint16_t key_count(void)
{
	tetra_view_t v;

	return !key_view(&v) ? 0 : v.key ? K_DELETE + 1 : K_SAVE + 1;
}

static void key_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t names[] = {
		TRN(TETRA_LABEL_CIPHER, "Cipher"), TRN(TETRA_LABEL_NETWORK, "Network"), TRN(TETRA_LABEL_AIR_ENC, "Encryption"),
		TRN(TETRA_ROW_KEY_SAVE, "Save key"), TRN(TETRA_ROW_KEY_DELETE, "Delete key") };
	tetra_view_t v;
	sbuf_t b;

	if (i > K_DELETE || !key_view(&v))
		return;
	str_copy(it->label, sizeof it->label, tr(names[i]));
	sb_init(&b, it->value, sizeof it->value);
	if (i == K_CIPHER) {
		sb_str(&b, "TEA");
		sb_chr(&b, (char)('0' + k_alg));
	} else if (i == K_NET && k_net) {
		v.mcc = k_mcc;
		v.mnc = k_mnc;
		sb_net(&b, &v);
	} else if (i == K_NET) {
		sb_chr(&b, '-');
	} else if (i == K_STATE) {
		sb_enc(&b, &v);
	} else if (i == K_SAVE) {
		sb_u32(&b, kd_n, 1);
		sb_chr(&b, '/');
		sb_u32(&b, KEY_DIGITS, 1);
	}
}

static const char *key_body(void)
{
	static char t[KEY_DIGITS + KEY_DIGITS / 4u + 1u];
	sbuf_t b;

	sb_init(&b, t, sizeof t);
	for (unsigned k = 0; k < kd_n; k++) {
		if (k && k % 4u == 0)
			sb_chr(&b, ' ');
		sb_hex(&b, kd[k], 1);
	}
	if (kd_n < KEY_DIGITS)
		sb_chr(&b, '_');
	return t;
}

static bool key_put(uint8_t alg, const uint8_t *key)
{
	if (codeplug_foreign()) {
		ui_toast(TR(OOK_WHY_FOREIGN, "Another firmware's codeplug: not saved"));
		return false;
	}
	if (ui_svc_tetra_key(k_mcc, k_mnc, alg, key))
		return true;
	ui_toast(TR(OOK_WHY_BUSY, "Busy saving: try again"));
	return false;
}

static void key_save(void)
{
	uint8_t key[TETRA_KEY_BYTES];

	if (kd_n < KEY_DIGITS) {
		ui_toast(TR(TETRA_TOAST_KEY_DIGITS, "Type its 20 digits"));
		return;
	}
	if (!k_net) {
		ui_toast(TR(TETRA_TOAST_KEY_NO_NETWORK, "No network yet"));
		return;
	}
	for (unsigned k = 0; k < sizeof key; k++)
		key[k] = (uint8_t)(kd[2 * k] << 4 | kd[2 * k + 1]);
	if (key_put(k_alg, key)) {
		key_clear();
		ui_frame()->focus = K_STATE;		// what the network says of it
		ui_toast(TR(TOAST_SAVED, "Saved"));
	}
	memset(key, 0, sizeof key);
}

static void key_select(uint16_t i, bool hold)
{
	(void)hold;
	if (i == K_CIPHER) {
		k_alg = (uint8_t)(k_alg % TETRA_TEA3 + 1);
	} else if (i == K_SAVE) {
		key_save();
	} else if (i == K_DELETE && !k_delete) {
		k_delete = true;
		ui_toast(TR(TETRA_TOAST_KEY_DELETE, "OK again deletes it"));
	} else if (i == K_DELETE && key_put(TETRA_TEA_NONE, NULL)) {
		k_delete = false;
		ui_frame()->focus = K_STATE;
		ui_toast(TR(OOK_TOAST_DELETED, "Deleted"));
	}
	ui_dirty();
}

static bool key_key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS;
	int dir = ev->action == ACT_NAV_UP ? 1 : ev->action == ACT_NAV_DOWN ? -1 :
		ev->action == ACT_ENC_STEP ? (ev->value > 0 ? 1 : -1) : 0;

	if ((press || dir) && ev->action != ACT_SELECT)
		k_delete = false;
	if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9) {
		if (press && kd_n < KEY_DIGITS) {
			kd[kd_n++] = (uint8_t)(ev->action - ACT_DIGIT_0);
			ui_dirty();
		}
		return true;
	}
	if (press && ev->action == ACT_CONTEXT) {	// the cipher, half typed too
		k_alg = (uint8_t)(k_alg % TETRA_TEA3 + 1);
		ui_dirty();
		return true;
	}
	if (!kd_n)
		return false;
	if (dir) {
		if (ev->gesture != GESTURE_UP)
			kd[kd_n - 1u] = (uint8_t)((kd[kd_n - 1u] + dir) & 15);
	} else if (press && ev->action == ACT_BACK) {
		kd[--kd_n] = 0;
	} else if (press && ev->action == ACT_SELECT) {
		key_save();
	} else {
		return false;
	}
	ui_dirty();
	return true;
}

const ui_scr_def_t ui_tetra_key_screen = {
	.name = "tetra-key", .flags = SF_LIST | SF_FIELD, .prefix = TRN(TETRA_TITLE_KEY, "Encryption key"),
	.hint = TRN(TETRA_HINT_KEY, "Up Down A-F  # cipher"), .empty = TRN(TETRA_WHY_NO_RECEIVER, "Not on this radio"),
	.count = key_count, .item = key_item, .select = key_select, .body = key_body, .key = key_key, .enter = key_enter,
};

// --- Memories: a network or a direct mode channel, its groups and its name, in the codeplug (tetra_mem.h) ---

#define MEM_KEY(slot)	(CODEPLUG_KEY_TETRA + (slot))

static struct {
	char name[TETRA_MEM_NAME + 1];
	uint32_t hz;			// 0: free
	bool direct;
} mems[TETRA_MEMS];			// what the list and the scan need; the rest is read when used
static tetra_mem_t edit;		// the one being read, named or written
static uint8_t edit_slot;

static bool mem_read(uint8_t slot)
{
	uint8_t rec[TETRA_MEM_REC];
	int n = codeplug_kv_get(MEM_KEY(slot), rec, sizeof rec);

	return n > 0 && tetra_mem_decode(rec, n, &edit);
}

static void mem_note(uint8_t slot, bool used)
{
	memset(&mems[slot], 0, sizeof mems[slot]);
	if (used) {
		memcpy(mems[slot].name, edit.name, sizeof mems[slot].name);
		mems[slot].hz = edit.hz;
		mems[slot].direct = edit.direct;
	}
}

static void mems_load(void)
{
	for (uint8_t i = 0; i < TETRA_MEMS; i++)
		mem_note(i, mem_read(i));
}

static uint8_t job_rec[TETRA_MEM_REC], job_len;	// 0: remove the key
static uint16_t job_key;

static void store_job(void *ctx)
{
	(void)ctx;
	(void)(job_len ? codeplug_kv_set(job_key, job_rec, job_len) : codeplug_kv_remove(job_key));
}

static bool mem_store(uint8_t slot, bool used)
{
	if (codeplug_foreign()) {
		ui_toast(TR(OOK_WHY_FOREIGN, "Another firmware's codeplug: not saved"));
		return false;
	}
	if (!storage_job_busy()) {
		job_key = MEM_KEY(slot);
		job_len = used ? tetra_mem_encode(&edit, job_rec) : 0u;
		if (storage_job_post(store_job, NULL)) {
			mem_note(slot, used);
			return true;
		}
	}
	ui_toast(TR(OOK_WHY_BUSY, "Busy saving: try again"));
	return false;
}

static void mem_named(void)
{
	edit.name[TETRA_MEM_NAME] = '\0';
	if (mem_store(edit_slot, true))
		ui_toast(TR(TOAST_SAVED, "Saved"));
	ui_dirty();
}

// What it listens to now into a slot, under a name; a network's is there to keep or change
static void mem_new(uint8_t slot)
{
	tetra_view_t v;
	sbuf_t b;

	if (!ui_svc_tetra_now(&edit) || !ui_svc_tetra_view(&v))
		return;
	sb_init(&b, edit.name, sizeof edit.name);
	if (v.cell && !v.direct)
		sb_net(&b, &v);
	else
		sb_freq(&b, edit.hz);
	edit_slot = slot;
	ui_menus_name_text(edit.name, TETRA_MEM_NAME, mem_named);
}

static uint16_t mems_count(void) { return TETRA_MEMS; }

static void mems_item(uint16_t i, ui_item_t *it)
{
	sbuf_t b;

	if (i >= TETRA_MEMS)
		return;
	it->num = i < 10u ? (char)('0' + (i + 1u) % 10u) : 0;
	if (!mems[i].hz) {
		str_copy(it->label, sizeof it->label, TR(OOK_ROW_EMPTY, "(empty)"));
		it->flags |= UI_ITEM_DIM;
		return;
	}
	str_copy(it->label, sizeof it->label, mems[i].name[0] ? mems[i].name : "-");
	sb_init(&b, it->value, sizeof it->value);
	if (mems[i].direct)
		sb_str(&b, "DMO ");
	sb_freq(&b, mems[i].hz);
}

static void mems_select(uint16_t i, bool hold)
{
	if (i >= TETRA_MEMS)
		return;
	if (!mems[i].hz) {
		mem_new((uint8_t)i);
	} else if (hold) {
		ui_push(SCR_TETRA_MEM, i);
	} else if (mem_read((uint8_t)i)) {
		ui_svc_tetra_recall(&edit);
		ui_pop();
		ui_pop();			// to the receiver
	}
}

static void mems_context(uint16_t i)
{
	if (i < TETRA_MEMS && mems[i].hz)
		ui_push(SCR_TETRA_MEM, i);
}

const ui_scr_def_t ui_tetra_mems_screen = {
	.name = "tetra-mems", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TETRA_TITLE_MEMS, "Memories"),
	.hint = TRN(TETRA_HINT_MEMS, "OK use or save  # edit"),
	.count = mems_count, .item = mems_item, .select = mems_select, .context = mems_context, .enter = mems_load,
};

enum { M_RENAME, M_REPLACE, M_DELETE, M_ROWS };

static uint16_t mem_count(void) { return M_ROWS; }

static void mem_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t rows[M_ROWS] = { TRN(LABEL_NAME, "Name"),
		TRN(TETRA_ROW_REPLACE, "Save what is on now"), TRN(OOK_ROW_DELETE, "Delete") };

	if (i >= M_ROWS)
		return;
	it->num = (char)('1' + i);
	str_copy(it->label, sizeof it->label, tr(rows[i]));
	if (i == M_RENAME)
		str_copy(it->value, sizeof it->value, mems[ui_frame()->arg % TETRA_MEMS].name);
}

static void mem_select(uint16_t i, bool hold)
{
	uint8_t slot = (uint8_t)(ui_frame()->arg % TETRA_MEMS);

	(void)hold;
	if (i == M_RENAME && mem_read(slot)) {
		edit_slot = slot;
		ui_menus_name_text(edit.name, TETRA_MEM_NAME, mem_named);
	} else if (i == M_REPLACE) {
		char name[TETRA_MEM_NAME + 1];

		memcpy(name, mems[slot].name, sizeof name);
		if (!ui_svc_tetra_now(&edit))
			return;
		memcpy(edit.name, name, sizeof name);
		edit_slot = slot;
		mem_named();
		ui_pop();
	} else if (i == M_DELETE && mem_store(slot, false)) {
		ui_toast(TR(OOK_TOAST_DELETED, "Deleted"));
		ui_pop();
	}
}

const ui_scr_def_t ui_tetra_mem_screen = {
	.name = "tetra-mem", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TETRA_TITLE_MEM, "Memory"),
	.hint = TRN(OOK_HINT_EDIT, "OK change  Back"),
	.count = mem_count, .item = mem_item, .select = mem_select,
};

// --- Searches: a network to stay on, or the list of them; direct mode: the memories or the band, round and round ---

enum { S_GO, S_AUTO, S_VFO, S_BAND, S_LIST, S_CELLS };		// network; then a row a cell found
enum { S_MEMS = 10, S_BAND_SCAN, S_DIRECT_BAND };	// direct mode

static const uint8_t net_rows[] = { S_GO, S_AUTO, S_VFO, S_BAND, S_LIST }, scan_rows[] = { S_MEMS, S_BAND_SCAN, S_DIRECT_BAND };

static uint8_t direct_mems(uint32_t hz[TETRA_MEMS])
{
	uint8_t n = 0;

	for (uint8_t i = 0; i < TETRA_MEMS; i++)
		if (mems[i].hz && mems[i].direct)
			hz[n++] = mems[i].hz;
	return n;
}

#if CONFIG_TETRA_TUNE
// How many of the bring-up rows are the board's; the core's own follow them
static uint8_t board_rows(void)
{
	const char *name;
	uint32_t value;
	uint8_t n = 0;

	while (n < 8u && ui_svc_tetra_wide_tune(n, 0, &name, &value))
		n++;
	return n;
}

// Bring-up: the board's own numbers of the wide path and the core's after them, following the rows above. The owner
// steps one and watches what the counters say; nothing here knows what any of them are
static uint8_t tune_rows(void)
{
	const char *name;
	int32_t ppb;
	uint8_t n = board_rows();

	while (n < 12u && ui_svc_tetra_fit_freq((uint8_t)(n - board_rows()), 0, &name, &ppb))
		n++;
	return n;
}
#endif

#if CONFIG_TETRA_TUNE
#define TUNE_ROWS	tune_rows()
#else
#define TUNE_ROWS	0u
#endif

static uint16_t search_count(void)
{
	tetra_view_t v;
	tetra_scan_cell_t c;
	uint16_t n = 0;

	if (!ui_svc_tetra_view(&v))
		return 0;
	if (v.direct)
		return (uint16_t)(sizeof scan_rows + TUNE_ROWS);
	while (ui_svc_tetra_cell((uint8_t)n, &c))
		n++;
	return (uint16_t)(n + sizeof net_rows + TUNE_ROWS);
}

static void search_item(uint16_t i, ui_item_t *it)
{
	uint32_t hz[TETRA_MEMS];
	tetra_view_t v;
	tetra_scan_cell_t c;
	sbuf_t b;

	if (!ui_svc_tetra_view(&v))
		return;
	it->num = i < 9u ? (char)('1' + i) : 0;
	sb_init(&b, it->value, sizeof it->value);
#if CONFIG_TETRA_TUNE
	{
		uint8_t base = (uint8_t)(v.direct ? sizeof scan_rows : sizeof net_rows);
		const char *name;
		uint32_t value;

		int32_t ppb;

		if (i >= base && !ui_svc_tetra_wide_tune((uint8_t)(i - base), 0, &name, &value) &&
		    ui_svc_tetra_fit_freq((uint8_t)(i - base - board_rows()), 0, &name, &ppb)) {
			str_copy(it->label, sizeof it->label, name);
			sb_i32(&b, ppb);
			return;
		}
		if (i >= base && ui_svc_tetra_wide_tune((uint8_t)(i - base), 0, &name, &value)) {
			str_copy(it->label, sizeof it->label, name);
			sb_u32(&b, value, 1);
			// the decode rate beside the number, so one screen is enough to turn it and read the result
			sb_chr(&b, ' ');
			if (v.quality == 0xFF) {
				sb_str(&b, "--");
			} else {
				sb_u32(&b, v.quality, 1);
				sb_chr(&b, '%');
			}
			return;
		}
	}
#endif
	if (!v.direct && i >= (uint16_t)(sizeof net_rows + TUNE_ROWS)) {
		if (!ui_svc_tetra_cell((uint8_t)(i - sizeof net_rows - TUNE_ROWS), &c))
			return;
		v.mcc = c.mcc;
		v.mnc = c.mnc;
		sb_i32(&b, c.dbm);
		sb_init(&b, it->label, sizeof it->label);
		sb_net(&b, &v);
		sb_chr(&b, ' ');
		sb_freq(&b, c.hz);
		return;
	}
	if (i >= (v.direct ? sizeof scan_rows : sizeof net_rows))
		return;
	switch (v.direct ? scan_rows[i] : net_rows[i]) {
	case S_GO: str_copy(it->label, sizeof it->label, TR(TETRA_ROW_SEARCH, "Search now")); break;
	case S_AUTO:
		str_copy(it->label, sizeof it->label, TR(TETRA_VALUE_AUTO, "Automatic"));
		sb_str(&b, v.search ? TR(VALUE_ON, "On") : TR(VALUE_OFF, "Off"));
		break;
	case S_VFO:
		str_copy(it->label, sizeof it->label, TR(TETRA_ROW_FROM_VFO, "From the VFO"));
		sb_str(&b, v.vfo_last ? TR(TETRA_VALUE_LAST_CELL, "Last cell") : TR(TETRA_VALUE_VFO_FREQ, "VFO freq."));
		break;
	case S_LIST:
		str_copy(it->label, sizeof it->label, TR(TETRA_ROW_CELLS, "List the networks"));
		if (v.listing) {
			sb_u32(&b, v.scan_percent, 1);
			sb_chr(&b, '%');
		} else if (v.scan == TETRA_SCAN_DONE && i + 1u == search_count()) {
			sb_str(&b, TR(TETRA_VALUE_NONE, "None"));
		}
		break;
	case S_MEMS:
		str_copy(it->label, sizeof it->label, TR(TETRA_ROW_SCAN_MEMS, "Scan memories"));
		sb_u32(&b, direct_mems(hz), 1);
		break;
	case S_BAND_SCAN: str_copy(it->label, sizeof it->label, TR(TETRA_ROW_SCAN_BAND, "Scan the band")); break;
	default:
		str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_BAND, "Band"));
		if (!ui_svc_tetra_band(v.band)) {
			sb_chr(&b, '-');
			break;
		}
		if (v.band >= TETRA_BANDS) {
			sb_str(&b, TR(TETRA_VALUE_ALL, "All"));
			break;
		}
		sb_u32(&b, tetra_bands[v.band].lo_hz / 1000000u, 1);
		sb_chr(&b, '-');
		sb_u32(&b, tetra_bands[v.band].hi_hz / 1000000u, 1);
		break;
	}
}

static void to_receiver(bool ok)
{
	if (!ok) {
		ui_toast(TR(TETRA_TOAST_NO_SEARCH, "Nothing to search"));
		return;
	}
	ui_pop();
	ui_pop();
}

static void search_select(uint16_t i, bool hold)
{
	uint32_t hz[TETRA_MEMS];
	tetra_view_t v;
	tetra_scan_cell_t c;
	uint8_t n, bd;

	(void)hold;
	if (!ui_svc_tetra_view(&v))
		return;
	ui_dirty();
	// The rows the list draws, in its order: the fixed ones, the numbers of the wide path where a board offers them
	// (search_item draws them there), then the cells
#if CONFIG_TETRA_TUNE
	{
		uint8_t base = (uint8_t)(v.direct ? sizeof scan_rows : sizeof net_rows);
		const char *name;
		uint32_t value;

		int32_t ppb;

		// One press moves the number one place and the receiver comes back up on it
		if (i >= base && ui_svc_tetra_wide_tune((uint8_t)(i - base), 1, &name, &value))
			return;
		if (i >= base && ui_svc_tetra_fit_freq((uint8_t)(i - base - board_rows()), 1, &name, &ppb))
			return;
	}
#endif
	if (!v.direct && i >= (uint16_t)(sizeof net_rows + TUNE_ROWS)) {
		if (ui_svc_tetra_cell((uint8_t)(i - sizeof net_rows - TUNE_ROWS), &c)) {
			ui_svc_tetra_tune(c.hz);
			to_receiver(true);
		}
		return;
	}
	if (i >= (v.direct ? sizeof scan_rows : sizeof net_rows))
		return;
	switch (v.direct ? scan_rows[i] : net_rows[i]) {
	case S_GO: case S_BAND_SCAN: to_receiver(ui_svc_tetra_search(NULL, 0)); break;
	case S_AUTO: ui_svc_tetra_search_auto(!v.search); break;
	case S_VFO: ui_svc_tetra_vfo_last(!v.vfo_last); break;
	case S_LIST:
		if (v.listing)
			ui_svc_tetra_search_stop();
		else
			ui_svc_tetra_cells();
		break;
	case S_MEMS:
		n = direct_mems(hz);
		if (n)
			to_receiver(ui_svc_tetra_search(hz, n));
		else
			ui_toast(TR(TETRA_TOAST_NO_MEMS, "No direct mode memories"));
		break;
	default:
		for (n = 0, bd = v.band; n <= TETRA_BAND_ALL; n++) {	// the bands by frequency, then all of them
			bd = tetra_band_after(bd);
			if (ui_svc_tetra_band(bd)) {
				ui_svc_tetra_band_set(bd);
				break;
			}
		}
		break;
	}
}

static const char *search_title(void)
{
	tetra_view_t v;

	return ui_svc_tetra_view(&v) && v.direct ? TR(TETRA_LABEL_SCAN, "Scan") : TR(TETRA_LABEL_SEARCH, "Search");
}

// Leaving with the list done or half done: the receiver back to work
static void search_leave(void)
{
	tetra_view_t v;

	if (ui_svc_tetra_view(&v) && v.scan == TETRA_SCAN_DONE)
		ui_svc_tetra_search_stop();
}

const ui_scr_def_t ui_tetra_search_screen = {
	.name = "tetra-search", .flags = SF_LIST | SF_NUMBERED, .prefix = TRN(TETRA_TITLE, "TETRA"), .title = search_title,
	.hint = TRN(TETRA_HINT_SEARCH, "OK select  Back"),
	.count = search_count, .item = search_item, .select = search_select, .enter = mems_load, .leave = search_leave,
};

// --- What the network says about itself ---

enum { I_VOICE, I_NET, I_CC, I_LA, I_CARRIER, I_MAIN, I_LEVEL, I_QUALITY, I_OFFSET, I_AIR_ENC, I_NB, I_RELAY };

// Direct mode has no cell: the rows it shows
static const uint8_t direct_rows[] = { I_VOICE, I_RELAY, I_NET, I_CARRIER, I_LEVEL, I_QUALITY, I_OFFSET };

#if CONFIG_TETRA_TUNE
// Bring-up rows, after everything the network says: what the decode rate is made of
static uint8_t info_bench_rows(void)
{
	const char *name;
	uint32_t a, c;
	uint8_t n = 0;

	while (n < 8u && ui_svc_tetra_bench(n, &name, &a, &c))
		n++;
	return n;
}
#define INFO_BENCH	info_bench_rows()
#else
#define INFO_BENCH	0u
#endif

static uint16_t info_count(void)
{
	tetra_view_t v;

	if (!ui_svc_tetra_view(&v))
		return 0;
	return (uint16_t)((v.direct ? sizeof direct_rows : (uint16_t)(I_NB + v.nb_n)) + INFO_BENCH);
}

static void info_item(uint16_t i, ui_item_t *it)
{
	static const tr_id_t names[I_NB] = {
		TRN(TETRA_LABEL_VOICE, "Voice"),
		TRN(TETRA_LABEL_NETWORK, "Network"), TRN(CHAN_LABEL_COLOR_CODE, "Color code"), TRN(TETRA_LABEL_AREA, "Area"),
		TRN(TETRA_LABEL_CARRIER, "Carrier"), TRN(TETRA_LABEL_MAIN, "Main"), TRN(TETRA_LABEL_LEVEL, "Level"),
		TRN(TETRA_LABEL_QUALITY, "Quality"), TRN(TETRA_LABEL_OFFSET, "Offset"), TRN(TETRA_LABEL_AIR_ENC, "Encryption") };
	tetra_view_t v;
	sbuf_t b;

	if (!ui_svc_tetra_view(&v))
		return;
	sb_init(&b, it->value, sizeof it->value);
#if CONFIG_TETRA_TUNE
	{
		uint16_t base = (uint16_t)(v.direct ? (unsigned)sizeof direct_rows : (unsigned)(I_NB + v.nb_n));
		const char *name;

		uint32_t a, c;

		if (i >= base && ui_svc_tetra_bench((uint8_t)(i - base), &name, &a, &c)) {
			str_copy(it->label, sizeof it->label, name);
			sb_u32(&b, a, 1);
			sb_chr(&b, ' ');
			sb_u32(&b, c, 1);
			return;
		}
	}
#endif
	if (i >= (v.direct ? (int)sizeof direct_rows : I_NB + v.nb_n))
		return;
	if (v.direct)
		i = direct_rows[i];
	if (v.direct && i == I_RELAY) {
		str_copy(it->label, sizeof it->label, TR(TETRA_LABEL_RELAY, "Through"));
		if (v.comm)
			sb_relay(&b, &v);
		else
			sb_chr(&b, '-');
		return;
	}
	if (i >= I_NB) {
		sbuf_t l;

		i = (uint16_t)(i - I_NB);
		sb_init(&l, it->label, sizeof it->label);
		sb_str(&l, TR(TETRA_LABEL_NEIGHBOR, "Neighbor "));
		sb_u32(&l, (uint32_t)i + 1u, 1);
		sb_freq(&b, v.nb_hz[i]);
		return;
	}
	str_copy(it->label, sizeof it->label, tr(names[i]));
	if (((i == I_NET || i == I_CC) && !v.cell) || ((i == I_LA || i == I_MAIN || i == I_AIR_ENC) && !v.sysinfo) ||
	    (i == I_QUALITY && v.quality == 0xFF)) {
		sb_chr(&b, '-');
		return;
	}
	switch (i) {
	case I_VOICE:
		sb_str(&b, v.voice ? TR(TETRA_VALUE_VOICE_READY, "Ready") : TR(TETRA_VALUE_NO_TABLES, "No tables"));
		break;
	case I_NET: sb_net(&b, &v); break;
	case I_CC: sb_u32(&b, v.cc, 1); break;
	case I_LA: sb_u32(&b, v.la, 1); break;
	case I_CARRIER: sb_freq(&b, v.hz); break;
	case I_MAIN: sb_freq(&b, v.main_hz); break;
	case I_LEVEL: sb_i32(&b, v.rssi_dbm); sb_str(&b, " dBm"); break;
	case I_QUALITY: sb_u32(&b, v.quality, 1); sb_chr(&b, '%'); break;
	case I_OFFSET: sb_i32(&b, v.off_hz); sb_str(&b, " Hz"); break;
	default:
		sb_enc(&b, &v);
		break;
	}
}

static void info_select(uint16_t i, bool hold)
{
	tetra_view_t v;

	(void)hold;
	if (i == I_VOICE && ui_svc_tetra_view(&v) && !v.voice)
		ui_push(SCR_TETRA_VOICE, 0);
}

const ui_scr_def_t ui_tetra_info_screen = {
	.name = "tetra-info", .flags = SF_LIST | SF_FIELD, .prefix = TRN(TETRA_TITLE_INFO, "TETRA info"),
	.hint = TRN(GPS_HINT, "Up Down page  Back"), .empty = TRN(TETRA_WHY_NO_RECEIVER, "Not on this radio"),
	.count = info_count, .item = info_item, .select = info_select,
};

#endif
