// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The LoRa APRS beacon (lora_beacon.h)
#include "config.h"
#if CONFIG_LORA_TX
#include <string.h>
#include "board.h"
#include "aprs/aprs.h"
#include "aprs/aprs_beacon.h"
#include "aprs/aprs_fmt.h"
#include "codeplug/codeplug_kv.h"
#include "lora/lora_beacon.h"
#include "position/position.h"
#include "ui/fmt.h"
#include "ui/font.h"

#define STANDING_S	900u		// SmartBeaconing: standing still, or with no speed to go by
#define TURN_S		30u

// The settings as first stored; V0_LEN of them before custom_hz was appended
typedef struct {
	uint8_t head[4];		// when, power, flags, each
	char comment[17];
	uint32_t custom_hz;
} stored_v1_t;
#define V0_LEN		21

static const uint8_t minutes[LORA_BEACON_FIXED] = { 0, 2, 5, 10, 15, 20, 30 };
static const uint8_t eachs[LORA_BEACON_EACHS] = { 1, 2, 5, 10 };
static const struct { uint8_t fast_kmh, slow_kmh, turn_deg; uint16_t slope; } moving[LORA_BEACON_WHENS - LORA_BEACON_FIXED] = {
	{ 15, 2, 25, 60 }, { 40, 5, 20, 120 }, { 100, 8, 15, 300 },
};

static lora_beacon_cfg_t cfg;
static volatile bool loaded;
static aprs_beacon_t plan, before;	// before: the plan the last beacon changed
static bool planned;
static uint32_t count;

uint8_t lora_beacon_minutes(uint8_t when) { return when < LORA_BEACON_FIXED ? minutes[when] : 0u; }
uint8_t lora_beacon_each(uint8_t each) { return eachs[each < LORA_BEACON_EACHS ? each : 0u]; }
const char *lora_beacon_path(const lora_beacon_cfg_t *c) { return c->flags & LORA_BEACON_DIRECT ? "" : "WIDE1-1"; }

uint32_t lora_beacon_hz(const lora_beacon_cfg_t *c)
{
	if ((c->flags & LORA_BEACON_CUSTOM) && c->custom_hz >= LORA_BEACON_LO_HZ && c->custom_hz <= LORA_BEACON_HI_HZ)
		return c->custom_hz;
	return c->flags & LORA_BEACON_UK ? LORA_BEACON_UK_HZ : LORA_BEACON_HZ;
}

void lora_beacon_load(lora_beacon_cfg_t *c)
{
	lora_beacon_cfg_t k;
	stored_v1_t old;
	int n;

	memset(&k, 0, sizeof k);
	n = codeplug_kv_get(CODEPLUG_KEY_LORA, &k, sizeof k);
	if (n == (int)sizeof old || n == V0_LEN) {
		memset(&old, 0, sizeof old);		// custom_hz stays 0 when the shorter one is read
		memcpy(&old, &k, (size_t)n);
		old.comment[sizeof old.comment - 1u] = '\0';
		memset(&k, 0, sizeof k);
		memcpy(&k, old.head, sizeof old.head);
		k.custom_hz = old.custom_hz;
		strcpy(k.comment, old.comment);
		n = (int)sizeof k;
	}
	if (n != (int)sizeof k || k.when >= LORA_BEACON_WHENS ||
	    k.each >= LORA_BEACON_EACHS) {
		memset(&k, 0, sizeof k);
		strcpy(k.comment, "M17Forge");
	}
	k.comment[sizeof k.comment - 1u] = '\0';
	if (k.power >= board.power_count)
		k.power = 0;
	*c = k;
}

void lora_beacon_use(const lora_beacon_cfg_t *c)
{
	cfg = *c;
	loaded = true;
}

const lora_beacon_cfg_t *lora_beacon_cfg(void)
{
	if (!loaded) {
		loaded = true;
		lora_beacon_load(&cfg);
	}
	return &cfg;
}

void lora_beacon_reload(void) { loaded = false; }

static void beacon_cfg(const lora_beacon_cfg_t *c, aprs_beacon_cfg_t *b)
{
	memset(b, 0, sizeof *b);
	if (c->when < LORA_BEACON_FIXED) {
		b->auto_on = minutes[c->when] != 0;
		b->interval_s = (uint16_t)(minutes[c->when] * 60u);
		return;
	}
	unsigned i = c->when - LORA_BEACON_FIXED;
	b->auto_on = b->smart = true;
	b->interval_s = b->slow_s = STANDING_S;
	b->fast_kmh = moving[i].fast_kmh;
	b->slow_kmh = moving[i].slow_kmh;
	b->fast_s = 60;
	b->turn_deg = moving[i].turn_deg;
	b->turn_slope = moving[i].slope;
	b->turn_s = b->min_s = TURN_S;
}

static void start(uint32_t now_ms)
{
	aprs_beacon_cfg_t b;

	memset(&b, 0, sizeof b);
	aprs_beacon_init(&plan, &b, now_ms);
	plan.last_ms = now_ms;
	before = plan;
	planned = true;
}

void lora_beacon_open(uint32_t now_ms)
{
	if (!planned || !(lora_beacon_cfg()->flags & LORA_BEACON_BACKGROUND))
		start(now_ms);
}

static size_t put(char *out, size_t max, size_t at, const char *s)
{
	size_t n = strlen(s);

	if (at + n >= max)
		return max;		// and so for the rest
	memcpy(out + at, s, n + 1u);
	return at + n;
}

// The battery's voltage after what say has, room kept for it: "M17Forge 7.9V"
static void put_volts(char *say, size_t max, uint16_t mv)
{
	char volts[9];			// " 7.9V", and room for any u16 of mV
	sbuf_t b;
	size_t n;

	sb_init(&b, volts, sizeof volts);
	sb_chr(&b, ' ');
	sb_u32(&b, (mv + 50u) / 1000u, 1);
	sb_chr(&b, '.');
	sb_u32(&b, (mv + 50u) / 100u % 10u, 1);
	sb_chr(&b, 'V');
	n = strlen(say);
	if (n > max - strlen(volts))
		n = max - strlen(volts);
	strcpy(say + n, n == 0 ? volts + 1 : volts);
}

static lora_beacon_t text(const lora_beacon_cfg_t *c, const position_fix_t *f, uint16_t battery_mv, char *out, size_t max,
			  size_t *len)
{
	static aprs_view_t v;
	static char info[72], say[sizeof c->comment];
	aprs_cfg_t a;
	aprs_report_t r = { .compressed = true, .messaging = true, .comment = say };
	size_t at;

	aprs_get_view(&v);
	aprs_get_cfg(&a);
	if (v.call[0] == '\0')
		return LORA_BEACON_NO_CALL;
	memset(say, 0, sizeof say);
	if (count++ % lora_beacon_each(c->each) == 0) {
		for (unsigned i = 0; i < sizeof say - 1u && c->comment[i]; i++) {
			say[i] = font_fold(c->comment[i]);
			if (say[i] < 32 || say[i] > 126)
				say[i] = '?';
		}
		if ((c->flags & LORA_BEACON_VOLTS) && battery_mv != 0)
			put_volts(say, sizeof say - 1u, battery_mv);
	}
	r.pos = (aprs_pos_t){ .lat = f->lat, .lon = f->lon, .alt_m = APRS_ALT_NONE, .course = APRS_COURSE_NONE,
			      .speed_kn = APRS_SPEED_NONE, .sym_table = a.sym_table, .sym_code = a.sym_code };
	if (f->speed_kmh != 0xFFFFu && f->course != 0xFFFFu) {
		r.pos.course = f->course != 0 ? f->course : 360u;
		r.pos.speed_kn = (uint16_t)(f->speed_kmh * 54u / 100u);
	}
	if (!(c->flags & LORA_BEACON_NO_ALTITUDE) && f->alt_m != POSITION_ALT_NONE)
		r.pos.alt_m = f->alt_m;
	info[aprs_build_position(&r, info, sizeof info - 1u)] = '\0';
	if (info[0] == '\0')
		return LORA_BEACON_FAILED;
	at = put(out, max, 0, v.call);
	at = put(out, max, at, ">" APRS_TOCALL);
	at = put(out, max, at, c->flags & LORA_BEACON_DIRECT ? ":" : ",WIDE1-1:");
	at = put(out, max, at, info);
	if (at >= max)
		return LORA_BEACON_FAILED;
	*len = at;
	return LORA_BEACON_READY;
}

lora_beacon_t lora_beacon_next(const lora_beacon_cfg_t *c, bool asked, uint8_t *p, size_t max, uint8_t *len,
			       uint32_t now_ms, uint16_t battery_mv)
{
	aprs_beacon_cfg_t b;
	aprs_beacon_pos_t at = { .valid = false };
	position_fix_t f;
	size_t n = 0;

	if (!planned)
		start(now_ms);
	if (position_fix(&f, now_ms) != POSITION_SRC_NONE)
		at = (aprs_beacon_pos_t){ true, f.lat, f.lon, f.speed_kmh, f.course };
	beacon_cfg(c, &b);
	uint8_t why = asked ? APRS_WHY_MANUAL : aprs_beacon_due(&plan, &b, &at, now_ms);
	if (why == APRS_WHY_NONE)
		return LORA_BEACON_NOT_DUE;
	before = plan;
	aprs_beacon_sent(&plan, why, &at, now_ms);
	if (!at.valid)
		return LORA_BEACON_NO_POSITION;
	p[0] = '<';
	p[1] = 0xFF;
	p[2] = 0x01;
	lora_beacon_t got = text(c, &f, battery_mv, (char *)p + LORA_BEACON_HEAD, max - LORA_BEACON_HEAD, &n);
	*len = (uint8_t)(LORA_BEACON_HEAD + n);
	return got;
}

void lora_beacon_again(void)
{
	plan = before;
	count--;
}
#endif
