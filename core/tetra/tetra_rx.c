// SPDX-License-Identifier: GPL-3.0-or-later
// The TETRA receiver as one piece (tetra_rx.h)
#include <stddef.h>
#include <string.h>
#include "tetra_rx.h"
#include "tetra_speech.h"

#define QUALITY_MS	1000u
#define UM_NONE		0xFFu		// no usage marker: they have 6 bits
#define PLAY_GAP_MS	800u		// network: a call heard stays on the screen over a gap (the follower gave it 400 ms)
#define NOISE_COST	80u		// half a timeslot of noise costs the speech decoder 85 to 120, one of speech about 5
#define VOICE_GAP_MS	250u		// silent this long, someone else talks or starts again: afresh
#define STALE_MS	40u		// from a retune to the first samples of the new carrier
#define SHOWN_MS	2000u		// a network, or signaling encrypted whole, shows this long after it was last heard

// --- The symbols: from the discriminator, or from one branch of the signal ---

static bool sym_open(tetra_rx_t *m)
{
	if (m->raw) {
		if (!tetra_iq_open(&m->iq, m->rate_hz, m->raw))
			return false;
		tetra_iq_ring(&m->iq, m->ring, m->ring_mask);
		return true;
	}
	return tetra_fm_open(&m->fm, m->rate_hz, m->counts_per_khz, m->eq, m->eq_n);
}

static int16_t sym_off_hz(const tetra_rx_t *m)
{
	return m->raw ? tetra_iq_off_hz(&m->iq) : tetra_fm_off_hz(&m->fm);
}

bool tetra_rx_locked(const tetra_rx_t *m)
{
	return !m->direct && (m->raw ? m->iq.locked : m->fm.locked);
}

bool tetra_rx_bursts(const tetra_rx_t *m)
{
	return m->direct && (m->raw ? m->d.burst_iq.locked : m->d.burst.locked);
}

// Only the branch has this: the discriminator's samples are a frequency, where the end of the range is not a limit
// of the same kind
uint32_t tetra_rx_level(const tetra_rx_t *m, uint32_t *clip, uint32_t *seen, uint32_t *want)
{
	if (m->direct || !m->raw) {
		*clip = *seen = *want = 0;
		return 0;
	}
	return tetra_iq_level(&m->iq, clip, seen, want);
}

uint8_t tetra_rx_err_deg(const tetra_rx_t *m)
{
	return m->raw ? tetra_iq_err_deg(&m->iq) : tetra_fm_err_deg(&m->fm);
}

static tetra_heard_t *entry(tetra_rx_t *m, uint32_t ssi)
{
	tetra_heard_t *old = NULL;

	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++) {
		tetra_heard_t *h = &m->heard[i];

		if (h->ssi == ssi)
			return h;
		// Room for a new one: a free entry, else the unmarked one quiet for longest
		if (!h->mark && (!old || (old->ssi && (!h->ssi || (int32_t)(h->ms - old->ms) <= 0))))
			old = h;
	}
	if (old) {
		memset(old, 0, sizeof *old);
		old->ssi = ssi;
	}
	return old;
}

static void on_res(void *ctx, const tetra_res_t *r)
{
	tetra_rx_t *m = ctx;

	tetra_follow_res(&m->follow, r);
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)	// a radio taken for a group until it talked, now or in an earlier session
		if (!m->heard[i].mark && tetra_follow_person(&m->follow, m->heard[i].ssi))
			memset(&m->heard[i], 0, sizeof m->heard[i]);
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++) {	// as the follower read it
		const tetra_call_t *c = &m->follow.call[i];
		tetra_heard_t *h;

		if (!c->um || c->ssi != r->ssi || !c->ssi || c->individual || c->data)
			continue;
		h = entry(m, c->ssi);
		if (!h)
			return;
		h->heard = true;
		h->ms = m->now;
		h->enc = c->enc;
		if (c->party)
			h->party = c->party;
		return;
	}
}

static void trail(tetra_rx_t *m, char c) { m->trail[m->trail_n++ % TETRA_TRAIL] = c; }

// A speech timeslot not right at a fair level, for the debug link: whether the burst was weak (noise), its training
// sequence off or the count slipped (timing), or neither (a few sure bits wrong: interference)
static void note(tetra_rx_t *m, char c, const uint8_t *slot, const uint8_t *sure)
{
	unsigned weak = 0;
	tetra_ev_t *e;

	for (unsigned i = 0; sure && i < 432; i++)
		weak += sure[i] <= 1u;
	if (c == '.' || c == 'h') {
		if (sure && c == '.') {
			m->weak_avg = (uint16_t)((m->weak_avg * 15u + weak * 4u + 8u) / 16u);
			m->cost_avg = (uint16_t)((m->cost_avg * 15u + (m->cost > 4000u ? 4000u : m->cost) * 4u + 8u) / 16u);
		}
		return;
	}
	if (m->quality == 0xFF || m->quality < TETRA_EV_QUALITY)
		return;
	e = &m->ev[m->ev_n++ % TETRA_EV];
	*e = (tetra_ev_t){ .ms = m->now, .c = c, .weak = (uint8_t)(weak > 255u ? 255u : weak), .slip = m->dl.slip,
			   .train = (uint8_t)(m->dl.train_err | (m->dl.guess ? 0x80u : 0u)), .deg = tetra_rx_err_deg(m),
			   .quality = m->quality, .cost = sure ? m->cost : 0xFFFFu, .off_hz = sym_off_hz(m), .rssi = m->rssi };
	if (slot)
		tetra_speech_errors(slot, sure, e->seg, &e->sure_wrong);
}

// The two speech frames of a traffic timeslot. Someone starting or ending to talk brings a few without speech. Before
// the first good one nothing plays: sound carried on from the last to talk would be a scrap of it. One bad frame is
// carried over at half the level and the rest are silent: the network sends runs of them where nobody's speech reaches
// it, and two carried over are heard as a stutter at the end of an over. But a run that begins in speech, not stolen
// (an over ends with its signaling), fades out instead: its first two frames whole (the decoder's own fading), then half
// and a quarter of the level, then silence. Silencing them was a hole of 30 to 90 ms in a call at a good level (a
// timeslot or two lost now and then, the tap's margin), heard as a blink. One stolen in the middle of speech, as some
// networks do every second, is carried over at half and at a quarter of the level
static void speak(tetra_rx_t *m, uint8_t um, const uint8_t slot[54], const uint8_t *sure, bool stolen, uint16_t *surv)
{
	uint8_t frame[2][TETRA_FRAME_BYTES], second[54];
	bool bad[2] = { true, true }, alone, dip;

	if (um != m->voice_um || m->now - m->voice_ms > VOICE_GAP_MS) {
		tetra_acelp_reset(&m->acelp, m->acelp.tab);
		m->bad_run = 0;
		trail(m, ' ');
	}
	m->voice_um = um;
	m->voice_ms = m->now;
	if (slot) {
		m->cost = tetra_speech_decode(slot, stolen, sure, surv, frame, bad);
		// Not in a run of them: the network's, without speech. Nor when as many bits are off as in noise: there is no
		// speech in it to be read (the second half of a stolen timeslot, which this network sends every 17)
		if (!m->direct && (bad[1] || (bad[0] && !stolen)) && m->bad_run < 3u && m->cost < (stolen ? NOISE_COST : 2u * NOISE_COST) && tetra_dl_slot_again(&m->dl, second)) {
			slot = second;
			m->cost = tetra_speech_decode(slot, stolen, sure, surv, frame, bad);
			m->dl.again_good += !bad[1];
		}
		if (!m->direct && m->dl.slot_ks)
			tetra_speech_decrypt(frame, stolen, m->dl.slot_ks);
	} else
		memset(frame, 0, sizeof frame);
	alone = !stolen && !m->bad_run && m->acelp.good_seen;	// the timeslot before had speech
	dip = stolen && !m->bad_run && m->acelp.good_seen;
	if (!m->bad_run)
		m->in_speech = alone;
	alone = m->in_speech && !stolen;
	trail(m, !slot ? 'f' : stolen ? (bad[1] ? 'H' : 'h') : bad[0] && bad[1] ? 'x' : bad[0] ? 'a' : bad[1] ? 'b' : '.');
	if (!m->direct)
		note(m, m->trail[(m->trail_n - 1) % TETRA_TRAIL], slot, slot ? sure : NULL);
	if (!m->direct && !stolen)	// heard badly: a better cell is looked for (a stolen half is signaling, not lost)
		tetra_follow_speech(&m->follow, 2, (unsigned)bad[0] + bad[1]);
	for (unsigned i = 0; i < 2; i++) {
		m->voice_bad += bad[i];
		if (bad[i] && !m->acelp.good_seen)
			continue;
		m->bad_run = !bad[i] ? 0 : m->bad_run < 0xFF ? m->bad_run + 1 : 0xFF;
		tetra_acelp_decode(&m->acelp, frame[i], bad[i], m->pcm);
		{
			// The level as a shift: whole, half, a quarter; 16 silence
			unsigned sh = !m->bad_run ? 0 : alone ? (m->bad_run <= 2 ? 0u : m->bad_run <= 4 ? m->bad_run - 2u : 16u)
							      : (m->bad_run == 1 ? 1u : dip && m->bad_run == 2 ? 2u : 16u);

			for (unsigned k = 0; sh && k < TETRA_PCM_SAMPLES; k++)
				m->pcm[k] = (int16_t)(sh >= 16 ? 0 : m->pcm[k] >> sh);
		}
		m->on_pcm(m->pcm_ctx, m->pcm);
	}
}

// A network's traffic timeslot
static void on_slot(void *ctx, uint8_t um, const uint8_t slot[54], const uint8_t *sure, bool stolen)
{
	tetra_rx_t *m = ctx;

	if (m->follow.play_um && um == m->follow.play_um)
		speak(m, um, slot, sure, stolen, m->dl.surv);
}

// The direct mode call as one of a network's, for the filter
static tetra_call_t direct_call(const tetra_rx_t *m)
{
	const tetra_dmo_t *d = &m->d.dmo;

	return (tetra_call_t){ .ssi = d->dst, .party = d->talker, .um = 1, .enc = d->enc, .individual = !d->group };
}

static void on_direct_slot(void *ctx, uint8_t um, const uint8_t slot[54], const uint8_t *sure, bool stolen)
{
	tetra_rx_t *m = ctx;
	tetra_call_t c = direct_call(m);

	if (m->on_pcm && tetra_follow_wants(&m->follow, &c))
		speak(m, um, slot, sure, stolen, m->d.dmo.surv);
}

static void on_burst(void *ctx, const tetra_burst_t *b)
{
	tetra_rx_t *m = ctx;
	tetra_dmo_t *d = &m->d.dmo;

	tetra_dmo_rx(d, b, m->d.burst_at ? tetra_burst_slots(m->rate_hz, m->d.burst_at, b->at) : 0);
	m->d.burst_at = b->at ? b->at : 1;
	m->d.off_hz = b->off_hz;
	if (d->overs != m->d.overs) {		// someone else talks
		tetra_call_t c = direct_call(m);
		tetra_heard_t *h;

		m->d.overs = d->overs;
		m->voice_um = 0;
		m->d.mcc = d->mcc;
		m->d.mnc = d->mnc;
		tetra_follow_learn(&m->follow, &c);
		h = d->group ? entry(m, d->dst) : NULL;
		if (h) {
			h->heard = true;
			h->ms = m->now;
			h->enc = d->enc;
			h->party = d->talker;
		}
	}
}

bool tetra_rx_voice(tetra_rx_t *m, const tetra_tables_t *t, tetra_pcm_fn on_pcm, void *ctx)
{
	if (!t || !on_pcm || !tetra_tables_ok(t))
		return false;
	tetra_acelp_reset(&m->acelp, t);
	m->on_pcm = on_pcm;
	m->pcm_ctx = ctx;
	if (!m->direct)
		m->dl.on_slot = on_slot;
	return true;
}

static bool read_again(void *ctx, uint32_t back, unsigned n, uint8_t *out)
{
	tetra_rx_t *m = ctx;

	return tetra_iq_wide(&m->iq, m->iq.outs - m->ahead - back, n, out);
}

static void dl_open(tetra_rx_t *m)
{
	tetra_dl_init(&m->dl, on_res, m);
	m->dl.again = m->raw ? read_again : NULL;
}

bool tetra_rx_open(tetra_rx_t *m, uint32_t rate_hz, uint16_t counts_per_khz, const int16_t *eq, uint8_t eq_n,
		   void (*tune)(void *ctx, uint32_t hz), void *ctx)
{
	memset(m, 0, sizeof *m);
	m->quality = 0xFF;
	m->rate_hz = rate_hz;
	m->counts_per_khz = counts_per_khz;
	m->eq = eq;
	m->eq_n = eq_n;
	if (!sym_open(m))
		return false;
	dl_open(m);
	m->dl.key = &m->key;
	tetra_follow_init(&m->follow, &m->dl, tune, ctx);
	return true;
}

bool tetra_rx_raw(tetra_rx_t *m, const hal_baseband_raw_t *raw)
{
	m->raw = raw;
	if (m->direct)
		return false;
	m->dl.again = raw ? read_again : NULL;
	return sym_open(m);
}

void tetra_rx_spare(tetra_rx_t *m, bool spare)
{
	m->dl.again_not = !spare;
}

void tetra_rx_ring(tetra_rx_t *m, const int16_t *ring, uint32_t mask)
{
	m->ring = ring;
	m->ring_mask = mask;
	if (m->raw && !m->direct)
		tetra_iq_ring(&m->iq, ring, mask);
}

void tetra_rx_key(tetra_rx_t *m, tetra_tea_t alg, const uint8_t *ck)
{
	tetra_key_set(&m->key, alg, ck);
	if (!m->direct) {
		m->dl.key = &m->key;
		m->dl.key_sure = 0;
		m->dl.key_bad = 0;		// judged again, as the first one was
		m->dl.key_wrong = false;
	}
}

static void start(tetra_rx_t *m, uint32_t now_ms)
{
	m->now = m->win_ms = now_ms;
	m->good = m->bad = 0;
	m->quality = 0xFF;
	m->ssi = 0;
	m->voice_um = 0;
}

void tetra_rx_start(tetra_rx_t *m, uint32_t hz, uint32_t now_ms)
{
	start(m, now_ms);
	if (m->direct) {
		m->direct = false;
		(void)sym_open(m);		// it took them before
		dl_open(m);
		m->dl.key = &m->key;
		if (m->on_pcm)
			m->dl.on_slot = on_slot;
	} else if (m->raw) {
		(void)sym_open(m);		// looking near the last carrier's offset takes longer than afresh
	}
	tetra_follow_start(&m->follow, hz, now_ms);
}

bool tetra_rx_start_direct(tetra_rx_t *m, uint32_t hz, uint32_t now_ms)
{
	if (m->rate_hz > TETRA_BURST_RATE_MAX)
		return false;
	start(m, now_ms);
	tetra_follow_stop(&m->follow);
	m->direct = true;
	memset(&m->d, 0, sizeof m->d);
	if (m->raw)
		(void)tetra_burst_iq_open(&m->d.burst_iq, m->rate_hz, m->raw, on_burst, m);
	else
		(void)tetra_burst_open(&m->d.burst, m->rate_hz, m->counts_per_khz, m->eq, m->eq_n, on_burst, m);
	tetra_dmo_init(&m->d.dmo, on_direct_slot, m);
	m->d.hz = hz;
	m->follow.tune(m->follow.ctx, hz);
	return true;
}

void tetra_rx_samples(tetra_rx_t *m, const int16_t *x, uint16_t n)
{
	uint8_t d[64];

	if (m->direct) {
		if (m->raw)
			tetra_burst_iq_rx(&m->d.burst_iq, x, n);
		else
			tetra_burst_rx(&m->d.burst, x, n);
		if (m->d.locked && !tetra_rx_bursts(m))
			tetra_dmo_quiet(&m->d.dmo);
		m->d.locked = tetra_rx_bursts(m);
		return;
	}
	// What a neighbor sends while its level is taken isn't this cell's: its SYSINFO named another main carrier, and the
	// follower went there. The samples from before a retune come a moment after it
	if (m->follow.state == TETRA_MEASURING)
		return;
	if (m->follow.stale) {
		m->follow.stale = false;
		m->skip = (uint16_t)(m->rate_hz * STALE_MS / 1000u);
		if (m->raw && m->iq.rest)
			tetra_iq_rest(&m->iq, 1);	// that was for the last carrier's timeslots
	}
	if (m->skip) {
		uint16_t k = m->skip < n ? m->skip : n;

		m->skip = (uint16_t)(m->skip - k);
		x += k;
		n = (uint16_t)(n - k);
	}
	m->dl.can_rest = m->raw != NULL;	// the discriminator's symbols cost much less
	while (n) {
		uint16_t k = n < 64 ? n : 64, s;

		s = m->raw ? tetra_iq_rx(&m->iq, x, k, d) : tetra_fm_rx(&m->fm, x, k, d);	// at 24 kHz and up, fewer symbols than samples
		for (uint16_t i = 0; i < s; i++) {
			m->ahead = (uint16_t)(s - 1u - i);
			tetra_dl_rx(&m->dl, d[i]);
			if (m->dl.rest) {	// the detector is ahead by the symbols it holds and the ones still here
				unsigned ahead = TETRA_IQ_DEPTH + TETRA_IQ_LEAD + (s - 1u - i);

				if (m->dl.rest > ahead)
					tetra_iq_rest(&m->iq, (uint16_t)(m->dl.rest - ahead));
				m->dl.rest = 0;
			}
		}
		x += k;
		n = (uint16_t)(n - k);
	}
}

// A count that moved since the last look: shown for a while
static bool lately(uint32_t count, uint32_t *seen, uint32_t *ms, uint32_t now, bool was)
{
	if (count != *seen) {
		*seen = count;
		*ms = now;
		return true;
	}
	return was && now - *ms < SHOWN_MS;
}

// A call for the screen: its traffic is on the carrier, or it is one to hear that is quiet between two talkers
static bool showable(const tetra_follow_t *f, const tetra_call_t *c)
{
	return c->um && c->live && (tetra_follow_shows(f, c) || tetra_follow_wants(f, c));
}

// With calls on several timeslots the one shown stays until it is gone
static void pick_shown(tetra_rx_t *m)
{
	const tetra_follow_t *f = &m->follow;
	uint8_t first = 0, enc = 0;

	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++) {
		const tetra_call_t *c = &f->call[i];

		if (!showable(f, c))
			continue;
		if (m->hide_enc && c->enc) {	// only when there is no other
			enc = c->um;
			continue;
		}
		if (c->um == m->show_um)
			return;
		if (!first)
			first = c->um;
	}
	m->show_um = first ? first : enc;
}

void tetra_rx_tick(tetra_rx_t *m, uint32_t now_ms, int16_t rssi_dbm)
{
	const tetra_call_t *c = NULL;
	tetra_call_t direct;
	uint32_t good, bad;

	m->now = now_ms;
	m->rssi = rssi_dbm;
	if (m->direct) {
		good = m->d.dmo.crc_good;
		bad = m->d.dmo.crc_bad;
		m->d.network = lately(m->d.dmo.networks, &m->d.networks, &m->d.network_ms, now_ms, m->d.network);
		m->d.cloaked = lately(m->d.dmo.hidden, &m->d.hidden, &m->d.hidden_ms, now_ms, m->d.cloaked);
		direct = direct_call(m);
		if (m->d.dmo.talking && tetra_follow_wants(&m->follow, &direct))
			c = &direct;
	} else {
		tetra_follow_tick(&m->follow, now_ms, rssi_dbm);
		good = m->dl.crc_good;
		bad = m->dl.crc_bad;
		c = tetra_follow_playing(&m->follow);
		if (c)
			m->show_um = c->um;
		pick_shown(m);
		m->dl.only_um = c ? c->um : UM_NONE;	// the other timeslots' speech needn't be taken out
	}
	if (now_ms - m->win_ms >= QUALITY_MS) {
		// The counters start again with a new cell
		uint32_t g = good - (good >= m->good ? m->good : 0), b = bad - (bad >= m->bad ? m->bad : 0);

		uint8_t q = g + b ? (uint8_t)(g * 100 / (g + b)) : 0xFF, was = m->quality;
		// A receiver taken off its own carrier hears another cell or nothing at all, and what fails there says
		// nothing about this one. The window still starts again, so the reading returns to a whole second of
		// this cell rather than to part of one, and what stands meanwhile is the last that was the cell's
		bool own = m->follow.state == TETRA_CAMPED || m->follow.state == TETRA_FOLLOWING;

		// Halfway to the new one, so that it doesn't jump each second
		if (own)
			m->quality = q == 0xFF || was == 0xFF ? q : (uint8_t)((q + was + (q > was)) / 2);
		m->good = good;
		m->bad = bad;
		m->win_ms = now_ms;
	}
	if (c) {
		m->play_ms = now_ms;
	} else if (m->ssi && !m->direct && now_ms - m->play_ms < PLAY_GAP_MS) {
		direct = (tetra_call_t){ .ssi = m->ssi, .party = m->party, .individual = m->individual };
		if (tetra_follow_wants(&m->follow, &direct))
			return;			// a hole in the reception, most likely; not one the user no longer wants
	}
	if (m->ssi && (!c || c->ssi != m->ssi)) {
		if (!m->individual) {
			m->last_ssi = m->ssi;
			m->last_party = m->party;
			m->last_ms = m->play_ms;
		}
		m->ssi = 0;
	}
	if (c) {
		if (!m->ssi)
			m->call_ms = now_ms;
		m->ssi = c->ssi;
		m->party = c->party;
		m->individual = c->individual;
	}
}

static void view_direct(const tetra_rx_t *m, tetra_view_t *v)
{
	const tetra_dmo_t *d = &m->d.dmo;

	v->direct = true;
	v->network = m->d.network;
	v->state = TETRA_CAMPED;
	v->hz = m->d.hz;
	v->off_hz = m->d.off_hz;
	v->mcc = m->d.mcc;
	v->mnc = m->d.mnc;
	v->cell = v->mcc != 0;
	v->comm = d->comm;
	v->relay = d->relay;
	v->calls = d->in_call;
	if (d->in_call && !m->ssi) {		// not heard: why
		v->individual = !d->group;
		v->ssi = d->group ? d->dst : 0;
		v->party = d->group ? d->talker : 0;
		v->enc = d->enc;
		v->held = !d->talking;
		v->call_ms = m->now;
	} else if (m->d.cloaked) {
		v->enc = true;
	}
}

static int8_t level8(int16_t dbm) { return (int8_t)(dbm < -127 ? -127 : dbm > 0 ? 0 : dbm); }

static void view_network(const tetra_rx_t *m, tetra_view_t *v)
{
	const tetra_follow_t *f = &m->follow;
	const tetra_dl_t *d = &m->dl;

	v->state = (uint8_t)f->state;
	v->cell = d->valid;
	v->sysinfo = d->sysinfo;
	v->air_enc = (d->services & 2u) != 0;		// BS service details (18.5.2), air interface encryption
	v->key = (uint8_t)m->key.alg;
	v->decrypted = d->decrypted;
	v->key_bad = d->key_wrong;
	v->follow = f->state == TETRA_FOLLOWING;
	v->cc = d->cc;
	v->mcc = d->mcc;
	v->mnc = d->mnc;
	v->la = d->la;
	v->hz = f->hz;
	v->cell_hz = f->cell_hz;
	v->cell_dbm = level8(tetra_follow_cell_dbm(f, m->rssi));
	v->meas_ms = f->meas_ms;
	if (f->look) {			// a moment away to show the levels: nothing the user need see
		v->state = TETRA_CAMPED;
		v->hz = f->cell_hz;
	}
	v->main_hz = d->main_hz;
	v->off_hz = sym_off_hz(m);
	for (unsigned i = 0; i < TETRA_CALLS_MAX; i++) {
		const tetra_call_t *c = &f->call[i];

		if (!c->um || !c->live)
			continue;
		v->calls++;
		// Not heard, and why. One to hear that is quiet between two talkers isn't "not marked"
		if (!m->ssi && c->um == m->show_um && showable(f, c)) {
			v->ssi = c->individual ? 0 : c->ssi;
			v->party = c->individual ? 0 : c->party;
			v->enc = c->enc;
			v->individual = c->individual;
			v->data = c->data;
			v->held = tetra_follow_wants(f, c);
			v->call_ms = m->now;
		}
	}
	for (unsigned i = 0; i < d->nb_n && i < TETRA_NB_MAX; i++) {
		v->nb_hz[v->nb_n] = tetra_dl_hz(d, d->nb[i].carrier, d->nb[i].band, d->nb[i].offset);
		v->nb_la[v->nb_n] = d->nb[i].la;
		v->nb_dbm[v->nb_n] = level8(tetra_follow_nb_dbm(f, v->nb_hz[v->nb_n]));
		bool shown = false;			// two far cells on one carrier: heard as one

		for (unsigned k = 0; k < v->nb_n; k++)
			shown |= v->nb_hz[k] == v->nb_hz[v->nb_n];
		if (v->nb_hz[v->nb_n] && !shown)
			v->nb_n++;
	}
}

void tetra_rx_watch(tetra_rx_t *m)
{
	if (!m->direct)
		tetra_follow_watch(&m->follow);
}

void tetra_rx_view(const tetra_rx_t *m, tetra_view_t *v)
{
	memset(v, 0, sizeof *v);
	if (m->direct)
		view_direct(m, v);
	else
		view_network(m, v);
	v->voice = m->on_pcm != NULL;
	v->filter = m->filter;
	v->private_calls = m->follow.private_calls;
	v->roam = m->follow.roam;
	v->quality = m->quality;
	v->rssi_dbm = !m->direct && m->follow.look ? v->cell_dbm : m->rssi;
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
		v->marks = (uint8_t)(v->marks + (m->heard[i].mark != 0));
	v->hide_enc = m->hide_enc;
	if (m->hide_enc && v->enc) {
		v->hidden = true;
		v->hidden_ssi = v->ssi;
		v->ssi = v->party = v->call_ms = 0;
		v->enc = v->individual = v->data = v->held = false;
	}
	if (m->ssi) {
		v->playing = true;
		v->ssi = m->ssi;
		v->party = m->party;
		v->call_ms = m->call_ms;
		v->enc = false;
		v->individual = m->individual;
	}
	v->last_ssi = m->last_ssi;
	v->last_party = m->last_party;
	v->last_ms = m->last_ms;
}

// a goes above b: marked first, in their order, then heard, then the latest; the number breaks a tie
static bool above(const tetra_heard_t *a, const tetra_heard_t *b)
{
	if (a->mark || b->mark)
		return a->mark && (!b->mark || a->mark < b->mark);
	if (a->heard != b->heard)
		return a->heard;	// not by number: three of them went round, none was first and the list was empty
	if (a->heard && a->ms != b->ms)
		return (int32_t)(a->ms - b->ms) > 0;
	return a->ssi < b->ssi;
}

bool tetra_rx_group(const tetra_rx_t *m, uint8_t i, tetra_heard_t *g)
{
	for (unsigned k = 0; k < TETRA_HEARD_MAX; k++) {
		unsigned rank = 0;

		if (!m->heard[k].ssi)
			continue;
		for (unsigned j = 0; j < TETRA_HEARD_MAX; j++)
			rank += m->heard[j].ssi && above(&m->heard[j], &m->heard[k]);
		if (rank == i) {
			*g = m->heard[k];
			return true;
		}
	}
	return false;
}

static void apply(tetra_rx_t *m)
{
	uint32_t ssi[TETRA_GROUPS_MAX];
	uint8_t n = 0;

	_Static_assert(TETRA_GROUPS_MAX >= TETRA_HEARD_MAX, "every group may be marked");
	for (unsigned i = 0; m->filter && i < TETRA_HEARD_MAX; i++)
		if (m->heard[i].mark) {
			ssi[m->heard[i].mark - 1u] = m->heard[i].ssi;
			n++;
		}
	if (!n)
		m->filter = false;		// nothing marked: hearing nothing at all helps nobody
	tetra_follow_groups(&m->follow, ssi, n);
}

// Its mark off: the ones below move up
static void unmark(tetra_rx_t *m, tetra_heard_t *h)
{
	for (unsigned i = 0; h->mark && i < TETRA_HEARD_MAX; i++)
		if (m->heard[i].mark > h->mark)
			m->heard[i].mark--;
	h->mark = 0;
}

bool tetra_rx_raise(tetra_rx_t *m, uint32_t ssi)
{
	tetra_heard_t *h = NULL, *over = NULL;

	for (unsigned i = 0; ssi && i < TETRA_HEARD_MAX; i++)
		if (m->heard[i].ssi == ssi)
			h = &m->heard[i];
	if (!h || h->mark < 2u)
		return false;
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
		if (m->heard[i].mark == h->mark - 1u)
			over = &m->heard[i];
	if (over)
		over->mark++;
	h->mark--;
	apply(m);
	return true;
}

bool tetra_rx_mark(tetra_rx_t *m, uint32_t ssi, bool on)
{
	tetra_heard_t *h = ssi ? entry(m, ssi) : NULL;

	if (!h)
		return false;
	if (!on) {
		unmark(m, h);		// without it, it stays in the list
	} else if (!h->mark) {		// after the ones there are
		uint8_t n = 1;

		for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
			n = (uint8_t)(n + (m->heard[i].mark != 0));
		h->mark = n;
	}
	apply(m);
	return true;
}

void tetra_rx_forget(tetra_rx_t *m, uint32_t ssi)
{
	for (unsigned i = 0; i < TETRA_HEARD_MAX; i++)
		if (ssi && m->heard[i].ssi == ssi) {
			unmark(m, &m->heard[i]);
			memset(&m->heard[i], 0, sizeof m->heard[i]);
		}
	apply(m);
}

void tetra_rx_remember(tetra_rx_t *m, uint32_t ssi, bool enc)
{
	tetra_heard_t *h = ssi ? entry(m, ssi) : NULL;

	if (h) {
		h->before = true;
		h->enc = enc;
	}
}

void tetra_rx_filter(tetra_rx_t *m, bool on)
{
	m->filter = on;
	apply(m);
}

void tetra_rx_private(tetra_rx_t *m, bool on) { tetra_follow_private(&m->follow, on); }
void tetra_rx_hide_enc(tetra_rx_t *m, bool on) { m->hide_enc = on; }
void tetra_rx_roam(tetra_rx_t *m, bool on) { tetra_follow_roam(&m->follow, on); }
