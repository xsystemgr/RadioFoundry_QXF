// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The FM radio's station search and RDS (radio_fmr.h). The search steps the receiver over the 100 kHz points itself
// rather than with the chip's own seek, whose 50 kHz grid stops beside a station.
#include "config.h"
#if CONFIG_FM_RADIO
#include <string.h>
#include "board.h"
#include "hal_time.h"
#include "radio_fmr.h"

static struct {
	int8_t dir;		// 0: no search
	uint8_t steps;
	uint32_t from, at;
	uint8_t n, pilot, true_, rds;	// polls on this point, and those with a pilot, the receiver's station flag, RDS in step
	uint8_t level;		// this point's, at FMR_LEVEL_POLLS
	uint8_t last;		// the point before it, if a station was heard there: a weaker one is still that one
	uint32_t best;		// a station: the points after it are looked at too, while they get stronger
	uint8_t best_level;
	bool sweep;		// all of the band; to its end, from the bottom
	bool naming;		// on a station of the sweep, its name awaited: n counts
	uint16_t waited;
} seek;

static struct {
	uint16_t polls, bad;	// of the station, and those that were bad
	uint16_t wait;		// polls until another try
	uint8_t fails;		// tries without luck: the wait doubles, three times at most
	uint8_t next;		// where in the list the next try begins
	uint8_t tried;		// this time; 0: not trying
	uint8_t n, true_;	// polls on this frequency
	uint32_t home, at, best;
	uint8_t best_level;
	bool proving;		// on best: is it the same station?
	bool kept;		// it is: the tune to it forgets nothing
} af;

static volatile bool follow = true;

static radio_fmr_found_t found[FMR_FOUND_MAX];

// Written by the radio task, copied by the UI's: odd while it changes
static volatile uint32_t seq;
static radio_fmr_view_t pub = { .pty = RDS_PTY_NONE };

static void open_(void) { seq++; __asm__ volatile("" ::: "memory"); }
static void close_(void) { __asm__ volatile("" ::: "memory"); seq++; }

void radio_fmr_tuned(void)
{
	bool same = af.kept;

	memset(&af, 0, sizeof af);
	if (same) {
		af.wait = FMR_AF_WAIT;	// two bad ones aren't changed for each other all the time
		rds_retuned();
		return;
	}
	uint8_t n = pub.found;
	rds_reset();
	open_();
	memset(&pub, 0, sizeof pub);
	pub.pty = RDS_PTY_NONE;
	pub.seeking = seek.dir != 0;
	pub.sweeping = seek.sweep;
	pub.found = n;
	close_();
}

void radio_fmr_seek(uint32_t from_khz, int dir)
{
	memset(&seek, 0, sizeof seek);
	memset(&af, 0, sizeof af);
	seek.sweep = dir == FMR_SWEEP;
	seek.dir = (int8_t)(seek.sweep ? 1 : dir);
	seek.from = seek.at = from_khz;
	open_();
	pub.seeking = dir != 0;
	pub.sweeping = seek.sweep;
	if (seek.sweep)
		pub.found = 0;
	close_();
}

bool radio_fmr_seeking(void) { return seek.dir != 0; }
bool radio_fmr_quiet(void) { return seek.dir != 0 || af.tried != 0; }

static uint32_t go(uint32_t khz)
{
	seek.at = khz;
	seek.n = seek.pilot = seek.true_ = seek.rds = 0;
	return khz;
}

static uint32_t end(uint32_t khz)
{
	seek.dir = 0;
	seek.sweep = false;
	pub.seeking = pub.sweeping = false;
	return khz == seek.at ? 0 : khz;
}

// The point listened to: 1 a station, 0 not one, -1 not known yet. The pilot alone comes for 200 ms on noise too
static int check(void)
{
	if (seek.n < FMR_LEVEL_POLLS)
		return seek.n >= FMR_LOOK_POLLS && seek.pilot + seek.true_ + seek.rds == 0 ? 0 : -1;
	if (seek.true_ >= FMR_LEVEL_POLLS - 2u && seek.n == FMR_LEVEL_POLLS)
		return 1;
	if (seek.n == FMR_LEVEL_POLLS && seek.pilot < 4u && seek.true_ < 4u && seek.rds < 4u)
		return 0;
	if (seek.n < FMR_CHECK_POLLS)
		return -1;
	return seek.pilot >= FMR_CHECK_POLLS * 3u / 4u || seek.true_ >= FMR_CHECK_POLLS * 3u / 4u ||
	       seek.rds >= FMR_CHECK_POLLS / 2u;
}

// The next point of the search; the sweep ends with the band
static uint32_t onward(uint32_t next)
{
	if (seek.sweep ? next <= seek.at : ++seek.steps > (FMR_HI_KHZ - FMR_LO_KHZ) / FMR_STEP_KHZ)	// once round
		return end(seek.from);
	return go(next);
}

// A station found: the search's end, or the sweep's next name
static uint32_t station(uint32_t khz)
{
	if (!seek.sweep)
		return end(khz);
	seek.best = khz;
	seek.naming = true;
	seek.waited = 0;
	bool here = khz == seek.at;
	(void)go(khz);
	if (here)
		rds_reset();
	return here ? 0 : khz;
}

static bool rds_poll(const bcast_status_t *st)
{
	rds_group_t g;

	return board.bcast->rds != NULL && !st->tuning && board.bcast->rds(g.block, &g.err_a, &g.err_b) && rds_feed(&g);
}

static uint32_t name_poll(const bcast_status_t *st)
{
	radio_fmr_found_t *f = &found[pub.found];

	(void)rds_poll(st);
	seek.rds += st->rds && seek.rds < 255u;
	rds_name(f->name);
	if (++seek.waited < (seek.rds ? FMR_NAME_POLLS : FMR_SYNC_POLLS) && !f->name[0])
		return 0;
	f->khz = seek.at;
	f->level = seek.best_level;
	open_();
	pub.found++;
	close_();
	seek.naming = false;
	seek.best = 0;
	seek.last = seek.best_level;		// its other side is still that station
	return pub.found == FMR_FOUND_MAX ? end(seek.from) : onward(radio_fmr_next(seek.at, 1));
}

static uint32_t seek_poll(const bcast_status_t *st)
{
	uint32_t next = radio_fmr_next(seek.at, seek.dir);

	if (seek.steps == 0 && seek.sweep) {
		seek.steps = 1;
		return go(FMR_LO_KHZ);
	}
	if (seek.steps == 0) {			// the start isn't the next station
		seek.steps = 1;
		seek.last = st->station || st->stereo ? st->rssi : 0;	// its other side is still that station
		return go(next);
	}
	if (st->tuning || st->khz != seek.at)
		return 0;
	if (seek.naming)
		return name_poll(st);
	seek.n++;
	seek.pilot += st->stereo;
	seek.true_ += st->station;
	seek.rds += st->rds;
	if (seek.n == FMR_LEVEL_POLLS)
		seek.level = st->rssi;
	if (seek.best != 0) {			// the point after a station: is it the stronger one?
		if (seek.n < FMR_LEVEL_POLLS)
			return 0;
		bool heard = seek.true_ >= FMR_LEVEL_POLLS - 2u || seek.pilot >= FMR_LEVEL_POLLS - 2u;
		if (seek.level < seek.best_level + (heard ? 1u : FMR_CLIMB))
			return station(seek.best);
	} else {
		int is = check();
		if (is < 0)
			return 0;
		if (is == 0 || seek.level <= seek.last) {
			seek.last = is ? seek.level : 0;
			return onward(next);
		}
	}
	seek.best = seek.at;
	seek.best_level = seek.level;
	return seek.sweep && next < seek.at ? station(seek.at) : go(next);
}

// --- The station's other frequencies (AF) ---

static void af_tune(uint32_t khz)
{
	af.at = khz;
	af.n = af.true_ = 0;
	rds_retuned();
	(void)board.bcast->tune(khz);
}

static void af_home(void)
{
	uint8_t next = af.next, fails = af.fails;
	uint32_t home = af.home;

	memset(&af, 0, sizeof af);
	af.next = next;
	af.fails = (uint8_t)(fails < 3u ? fails + 1u : 3u);
	af.wait = (uint16_t)(FMR_AF_WAIT << fails);
	rds_retuned();
	(void)board.bcast->tune(home);
}

// The next of the list to try, not the one it is on
static bool af_next(void)
{
	uint32_t khz = 0;

	for (unsigned i = 0; i < 2u && !khz; i++) {
		if (af.tried >= FMR_AF_TRY || af.tried >= pub.af)
			return false;
		af.tried++;
		khz = rds_af(af.next);
		af.next = (uint8_t)(af.next + 1u >= pub.af ? 0 : af.next + 1u);
		if (khz == af.home)
			khz = 0;
	}
	if (khz)
		af_tune(khz);
	return khz != 0;
}

static bool af_bad(const bcast_status_t *st)
{
	if (af.wait)
		af.wait--;
	af.bad = (uint16_t)(af.bad + ((!st->station && !st->stereo) || st->rssi < FMR_AF_WEAK));
	if (++af.polls < FMR_AF_BAD_POLLS)
		return false;
	bool bad = af.bad >= FMR_AF_BAD_POLLS * 3u / 4u;
	af.polls = af.bad = 0;
	return bad && !af.wait && follow && pub.af != 0 && rds_pi() != 0;
}

// Trying: the frequency to stay on, 0 none (yet)
static uint32_t af_poll(const bcast_status_t *st)
{
	if (st->tuning || st->khz != af.at) {
		if (++af.n > FMR_AF_PI_POLLS)	// it never got there
			af_home();
		return 0;
	}
	af.n++;
	af.true_ += st->station;
	if (af.proving) {
		(void)rds_poll(st);
		uint16_t pi = rds_pi_now();
		if (pi != 0 && pi == rds_pi()) {
			af.kept = true;
			return af.at;
		}
		if (pi != 0 || af.n >= FMR_AF_PI_POLLS)
			af_home();
		return 0;
	}
	if (af.n < FMR_LOOK_POLLS || (af.true_ != 0 && af.n < FMR_LEVEL_POLLS))
		return 0;
	if (af.true_ >= FMR_LEVEL_POLLS - 2u && st->rssi > af.best_level) {
		af.best = af.at;
		af.best_level = st->rssi;
	}
	if (af_next())
		return 0;
	if (af.best) {
		af.proving = true;
		af_tune(af.best);
	} else {
		af_home();
	}
	return 0;
}

#if CONFIG_CLOCK
// The station's time, once two in a row are as far apart as they came: a bad group isn't believed
static void clock_heard(void)
{
	static uint32_t was_s, was_ms;
	uint32_t s = rds_clock(), ms = hal_millis();

	if (s == 0)
		return;
	uint32_t ds = s - was_s, dms = ms - was_ms;
	if (ds >= 30u && ds <= 600u && dms + 3000u >= ds * 1000u && dms <= ds * 1000u + 3000u) {
		open_();
		pub.clock_s = s;
		pub.clock_ms = ms;
		close_();
	}
	was_s = s;
	was_ms = ms;
}
#endif

uint32_t radio_fmr_poll(const bcast_status_t *st)
{
	if (af.tried != 0)
		return af_poll(st);
	pub.stereo = st->stereo && st->station;
	pub.rds = st->rds;
	if (seek.dir != 0)
		return seek_poll(st);
	bool news = rds_poll(st);
	uint8_t n = 0;
	while (rds_af(n) != 0)
		n++;
	pub.af = n;
	if (!st->tuning && af_bad(st)) {
		af.home = st->khz;
		if (!af_next()) {		// its own is all the list has
			af.tried = 0;
			af.wait = FMR_AF_WAIT;
		}
		return 0;
	}
#if CONFIG_CLOCK
	clock_heard();
#endif
	if (news) {
		open_();
		rds_name(pub.name);
		rds_text(pub.text);
		pub.pty = rds_pty();
		pub.pi = rds_pi();
		close_();
	}
	return 0;
}

void ui_svc_fmr_follow(bool on) { follow = on; }

bool ui_svc_fmr_found(uint8_t i, radio_fmr_found_t *f)
{
	if (i >= pub.found)
		return false;
	*f = found[i];			// written before it counts
	return true;
}

void ui_svc_fmr_view(radio_fmr_view_t *v)
{
	uint32_t was;

	do {
		was = seq;
		__asm__ volatile("" ::: "memory");
		*v = pub;
		__asm__ volatile("" ::: "memory");
	} while ((was & 1u) || was != seq);
}
#endif
