// SPDX-License-Identifier: GPL-3.0-or-later
// The TETRA follower (core/tetra/tetra_follow.c) against made-up cells: what tetra_dl would report is written here
#include <stdio.h>
#include <string.h>
#include "tetra/tetra_follow.h"

static int checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define BAND	400000000u
#define HZ(c)	(BAND + (c) * 25000u)
enum { A = 3000, A2 = 3010, B = 3100, C = 3200 };	// two cells with a traffic carrier, and a third

static tetra_dl_t dl;
static tetra_follow_t f;
static uint32_t now, tuned, tunes;
static int16_t level[4000];		// by carrier number, 0: nothing there
static unsigned bad_share;		// of the serving cell's blocks, percent
static unsigned bad_only;		// the carrier bad_share is on (0: any)
static uint64_t on_air[4000];		// usage markers on a carrier

static void tune(void *ctx, uint32_t hz)
{
	(void)ctx;
	tuned = hz;
	tunes++;
}

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 20) {
		unsigned c = (tuned - BAND) / 25000u;
		bool main_c = c == A || c == B || c == C;

		now += 20;
		if (level[c] && now - f.since > 60) {
			dl.bursts++;
			dl.um_seen[0] |= (uint32_t)on_air[c];
			dl.um_seen[1] |= (uint32_t)(on_air[c] >> 32);
			if (now / 20 * 37 % 100 < bad_share && (!bad_only || c == bad_only))	// spread evenly
				dl.crc_bad++;
			else
				dl.crc_good++;
			if (now - f.since > 600) {
				dl.valid = true;
				dl.band = 4;
				dl.main_hz = main_c ? tuned : HZ(A);
				dl.sysinfo = true;
				dl.nb_n = 3;
				dl.nb[0].carrier = c == A || c == A2 ? B : A;
				dl.nb[1].carrier = c == C ? B : C;
				dl.nb[2].carrier = dl.nb[1].carrier;	// another cell on it, far away
			}
		}
		tetra_follow_tick(&f, now, level[c] ? level[c] : -125);
	}
}

static void call(uint32_t ssi, uint8_t um, uint16_t carrier, uint8_t pdu, uint8_t service, uint32_t party)
{
	tetra_res_t r = { .ssi = ssi, .usage_marker = um, .addr_type = 6, .alloc = carrier != 0, .carrier = carrier,
			  .timeslots = 4, .pdu = pdu, .service = service, .has_service = pdu == TETRA_D_SETUP, .party = party };

	tetra_follow_res(&f, &r);
}

#define GROUP_VOICE	0x04	// point to multipoint speech, clear

static void start(void)
{
	memset(level, 0, sizeof level);
	memset(on_air, 0, sizeof on_air);
	bad_share = bad_only = 0;
	level[A] = -80;
	level[A2] = -80;
	tetra_follow_init(&f, &dl, tune, NULL);
	tetra_dl_init(&dl, tetra_follow_res, &f);
	tetra_follow_start(&f, HZ(A), now);
	run(2000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "state %d", f.state);
}

static void testGroups(void)
{
	static const uint32_t two[2] = { 100, 200 };

	start();
	call(300, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	on_air[A] = 1ull << 10;
	run(200);
	CHECK(f.play_um == 10 && tetra_follow_playing(&f)->ssi == 300 && tetra_follow_playing(&f)->party == 9, "no filter: hears it");
	tetra_follow_groups(&f, two, 2);
	run(100);
	CHECK(f.play_um == 0, "not one of the groups");
	call(200, 40, A, TETRA_D_SETUP, GROUP_VOICE, 8);
	on_air[A] |= 1ull << 40;
	run(100);
	CHECK(f.play_um == 40, "its group plays: %u", f.play_um);
	call(100, 11, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	on_air[A] |= 1ull << 11;
	run(100);
	CHECK(f.play_um == 11, "the first group of the list cuts in on the second");
	run(1000);
	CHECK(f.play_um == 11, "not cut by the one below");
	on_air[A] &= ~(1ull << 11);
	run(1000);
	CHECK(f.play_um == 0, "its place is kept a moment");
	run(400);
	CHECK(f.play_um == 40, "then the other");
	call(100, 11, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	run(100);
	CHECK(f.play_um == 11 || f.play_um == 40, "announced again");
	on_air[A] |= 1ull << 11;
	run(100);
	CHECK(f.play_um == 11, "and cuts in again");
	// Announced on another carrier
	call(100, 0, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	on_air[A] = 1ull << 40;
	run(2000);
	CHECK(f.play_um == 40 && f.state == TETRA_CAMPED, "the second again");
	on_air[A2] = 1ull << 20 | 1ull << 21;
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 7);
	run(100);
	CHECK(f.state == TETRA_FOLLOWING && f.play_um == 20, "the first, on another carrier: there (%u)", f.play_um);
	on_air[A] = on_air[A2] = 0;
	run(8000);
	CHECK(f.state == TETRA_CAMPED && f.play_um == 0, "and back");
	call(200, 41, A2, TETRA_D_SETUP, GROUP_VOICE, 7);
	on_air[A2] = 1ull << 41;
	run(100);
	call(100, 42, A2, TETRA_D_SETUP, GROUP_VOICE, 7);
	on_air[A2] = 1ull << 41 | 1ull << 42;
	run(100);
	CHECK(f.state == TETRA_FOLLOWING && f.play_um == 42, "there the first of the list too: %u", f.play_um);
	on_air[A2] = 1ull << 42;
	run(20000);
	CHECK(f.state == TETRA_FOLLOWING && f.play_um == 42, "the call left there ends: this one goes on");
	on_air[A2] = 0;
	run(8000);
	call(200, 43, A2, TETRA_D_SETUP, GROUP_VOICE, 7);
	run(100);
	CHECK(f.state == TETRA_FOLLOWING, "to the second's carrier");
	on_air[A2] = 0;
	run(8000);
	CHECK(f.state == TETRA_CAMPED, "back");
	// The marker goes to a group that isn't wanted
	call(300, 11, A, TETRA_D_SETUP, GROUP_VOICE, 7);
	run(40);
	CHECK(f.play_um == 0, "a marker given again");
	tetra_follow_groups(&f, NULL, 0);
	on_air[A] = 1ull << 12 | 1ull << 13 | 1ull << 14;
	call(500, 12, A, TETRA_D_SETUP, GROUP_VOICE | 0x10, 1);
	call(501, 13, A, TETRA_D_SETUP, 0x00, 1);
	call(502, 14, A, TETRA_D_SETUP, GROUP_VOICE | 0x20, 1);
	run(4000);
	CHECK(f.play_um == 0, "encrypted, individual and data calls aren't played: %u", f.play_um);
}

static void callId(uint32_t ssi, uint8_t um, uint8_t pdu, uint8_t service, uint32_t party, uint16_t id)
{
	tetra_res_t r = { .ssi = ssi, .usage_marker = um, .addr_type = um ? 6 : 1, .alloc = um != 0, .carrier = um ? A : 0,
			  .timeslots = 4, .pdu = pdu, .service = service, .has_service = pdu == TETRA_D_SETUP, .party = party, .call_id = id,
			  .person = pdu == TETRA_D_CONNECT || (pdu == TETRA_D_TX_GRANTED && !party) };

	tetra_follow_res(&f, &r);
}

// A group call's PDUs to one radio, with the call's marker: the call stays the group's
static void testGroupCaller(void)
{
	const tetra_call_t *c;

	start();
	on_air[A] = 1ull << 20;
	callId(300, 20, TETRA_D_SETUP, GROUP_VOICE, 9001, 77);
	run(200);
	callId(9001, 20, TETRA_D_CONNECT, 0, 0, 77);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(f.play_um == 20 && c && c->ssi == 300 && c->party == 9001 && !c->individual, "the caller's answer: still the group's");
	callId(9002, 20, TETRA_D_TX_GRANTED, 0, 0, 77);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(c && c->ssi == 300 && c->party == 9002 && !c->individual, "who may talk now");
	// Another call with the marker: a private one
	callId(9003, 20, TETRA_D_CONNECT, 0, 0, 78);
	run(200);
	CHECK(f.play_um == 0, "a private call isn't played");
	// Announced before it had a channel
	start();
	on_air[A] = 1ull << 21;
	callId(400, 0, TETRA_D_SETUP, GROUP_VOICE, 9001, 79);
	callId(9001, 21, TETRA_D_CONNECT, 0, 0, 79);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(f.play_um == 21 && c && c->ssi == 400 && c->party == 9001, "announced without a marker");
	// A private call announced the same way stays private
	start();
	on_air[A] = 1ull << 22;
	callId(9004, 0, TETRA_D_SETUP, 0x00, 9001, 80);
	callId(9001, 22, TETRA_D_CONNECT, 0, 0, 80);
	run(200);
	CHECK(f.play_um == 0, "private: not played");
	// Its turns, told to both radios: the same private call
	tetra_follow_private(&f, true);
	for (unsigned i = 0; i < 4; i++) {
		callId(i & 1 ? 9004 : 9001, 22, TETRA_D_TX_GRANTED, 0, 0, 80);
		callId(i & 1 ? 9001 : 9004, 22, TETRA_D_TX_GRANTED, 0, i & 1 ? 9004 : 9001, 80);
		run(200);
		c = tetra_follow_playing(&f);
		CHECK(c && c->individual && c->ssi == 9004, "turn %u: private, %u", i, c ? (unsigned)c->ssi : 0);
	}
	// Come late to a group call: the talker is told first, at its own address
	start();
	on_air[A] = 1ull << 23;
	callId(9005, 23, TETRA_D_TX_GRANTED, 0, 0, 81);
	callId(500, 23, TETRA_D_TX_GRANTED, 0, 9005, 81);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(c && c->ssi == 500 && !c->individual, "the group's");
	callId(9006, 23, TETRA_D_TX_GRANTED, 0, 0, 81);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(c && c->ssi == 500 && c->party == 9006 && !c->individual, "the next one to talk");
	// Come late to a private one: known by its second turn at the latest
	start();
	on_air[A] = 1ull << 24;
	callId(9007, 24, TETRA_D_TX_GRANTED, 0, 9008, 82);
	run(200);
	callId(9008, 24, TETRA_D_TX_GRANTED, 0, 9007, 82);
	run(200);
	CHECK(f.play_um == 0, "private: not played as a group");
	tetra_follow_private(&f, true);
	run(200);
	c = tetra_follow_playing(&f);
	CHECK(c && c->individual, "a private one");
}

static void testFollow(void)
{
	static const uint32_t one[1] = { 100 };

	start();
	tetra_follow_groups(&f, one, 1);
	on_air[A2] = 1ull << 20 | 1ull << 21;
	call(300, 21, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(100);
	CHECK(tuned == HZ(A), "stays for another group");
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A2) && f.state == TETRA_FOLLOWING, "goes to the call's carrier");
	run(400);
	CHECK(f.play_um == 20, "plays it before the time is known");
	run(20000);
	CHECK(f.state == TETRA_FOLLOWING, "stays");
	on_air[A2] = 1ull << 21;
	run(3500);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A) && f.play_um == 0, "back when it ends");
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A), "not again at once");
	run(8000);
	on_air[A2] |= 1ull << 20;
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	CHECK(tuned == HZ(A2), "later, yes");
	run(400);
	tetra_follow_groups(&f, (const uint32_t[]){ 777 }, 1);
	CHECK(tuned == HZ(A), "the filter changed: back");
	// Encrypted over the air: no allocation to read, nothing to follow
	tetra_follow_groups(&f, NULL, 0);
	{
		tetra_res_t r = { .ssi = 100, .usage_marker = 22, .addr_type = 6, .enc = 2, .pdu = TETRA_PDU_NONE };

		on_air[A] = 1ull << 22;
		tetra_follow_res(&f, &r);
		run(400);
		CHECK(f.play_um == 0 && tuned == HZ(A), "air interface encryption: shown only");
		r = (tetra_res_t){ .ssi = 101, .usage_marker = 23, .addr_type = 6, .enc = 2, .dec = true, .pdu = TETRA_PDU_NONE };
		on_air[A] = 1ull << 23;
		tetra_follow_res(&f, &r);
		run(400);
		CHECK(f.play_um == 23 && tuned == HZ(A), "decrypted with the key: heard");
	}
}

// A call entered late: only on its carrier is it known to be encrypted
static void testLeaveEncrypted(void)
{
	tetra_res_t r = { .ssi = 100, .usage_marker = 22, .addr_type = 6, .enc = 2, .pdu = TETRA_PDU_NONE };

	start();
	on_air[A2] = 1ull << 22;
	call(100, 22, A2, TETRA_PDU_NONE, 0, 0);
	run(400);
	CHECK(f.state == TETRA_FOLLOWING && tuned == HZ(A2) && f.play_um == 22, "followed: nothing says it is encrypted");
	tetra_follow_res(&f, &r);
	run(100);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A), "encrypted: back at once, not at its end");
	run(10000);
	call(100, 22, A2, TETRA_PDU_NONE, 0, 0);
	run(100);
	CHECK(tuned == HZ(A), "not there again 10 s later");
	call(200, 23, A2, TETRA_D_SETUP, GROUP_VOICE, 5);
	on_air[A2] = 1ull << 23;
	run(400);
	CHECK(tuned == HZ(A2) && f.play_um == 23, "a clear one meanwhile is heard");
	on_air[A2] = 0;
	run(5000);
	CHECK(tuned == HZ(A), "over");
	// The same group, clear now: at once
	call(100, 24, A2, TETRA_PDU_NONE, 0, 0);
	on_air[A2] = 1ull << 24;
	run(400);
	tetra_follow_res(&f, &(tetra_res_t){ .ssi = 100, .usage_marker = 24, .addr_type = 6, .enc = 2, .pdu = TETRA_PDU_NONE });
	run(4000);
	CHECK(tuned == HZ(A), "encrypted again");
	call(100, 25, A2, TETRA_D_SETUP, GROUP_VOICE, 5);
	on_air[A2] = 1ull << 25;
	run(400);
	CHECK(tuned == HZ(A2) && f.play_um == 25, "said to be clear: followed at once");
	// Another call heard on that carrier isn't cut
	call(300, 26, A2, TETRA_D_SETUP, GROUP_VOICE, 5);
	on_air[A2] = 1ull << 25 | 1ull << 26;
	run(200);
	tetra_follow_res(&f, &(tetra_res_t){ .ssi = 100, .usage_marker = 25, .addr_type = 6, .enc = 2, .pdu = TETRA_PDU_NONE });
	run(400);
	CHECK(tuned == HZ(A2) && f.play_um == 26, "a clear call on the same carrier goes on: %u", f.play_um);
}

static void testRoam(void)
{
	uint32_t t;

	start();
	level[B] = -84;
	level[C] = -70;
	t = tunes;
	run(60000);
	CHECK(tunes == t && f.cell_hz == HZ(A), "a good cell is left alone");
	run(130000);
	CHECK(f.cell_hz == HZ(C), "a clearly better one is found in time");
	// Back to A, now weak; B only a little better: stays
	level[C] = 0;
	level[A] = -100;
	level[B] = -97;
	run(12000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz != HZ(C), "the cell is gone: a neighbor");
	start();
	level[B] = -78;
	bad_share = 20;
	run(40000);
	CHECK(f.cell_hz == HZ(A), "2 dB better: stays");
	level[B] = -70;
	run(25000);
	CHECK(f.cell_hz == HZ(B), "weak and 10 dB better: moves");
	// The network asks for more
	start();
	level[B] = -70;
	bad_share = 20;
	dl.resel = 0x0007;
	run(40000);
	CHECK(f.cell_hz == HZ(A), "14 dB of hysteresis from the network");
	dl.resel = 0x0004;
	run(25000);
	CHECK(f.cell_hz == HZ(B), "8 dB");
	// Weak and poor, the neighbors weaker still: measured ever less often
	start();
	level[A] = -95;
	level[B] = -100;
	bad_share = 40;
	{
		uint16_t m0 = f.measures;

		run(600000);
		CHECK(f.cell_hz == HZ(A) && f.measures - m0 >= 5 && f.measures - m0 <= 9,
		      "%u measurements in 10 minutes, none useful", f.measures - m0);
		m0 = f.measures;
		for (unsigned i = 0; i < 300; i++) {	// swinging 12 dB second by second, as indoors
			level[A] = i & 1u ? -107 : -95;
			run(1000);
		}
		CHECK(f.measures - m0 <= 3, "%u measurements in 5 minutes of a swinging level", f.measures - m0);
		level[A] = -115;		// much weaker now: at once again
		m0 = f.measures;
		run(45000);
		CHECK(f.measures > m0, "the cell fell: measured again");
	}
	// A call in a cell that still decodes isn't interrupted
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	bad_share = 20;
	t = tunes;
	run(60000);
	CHECK(tunes == t && f.play_um == 10, "measured during a call");
	// Its pauses between turns, a third of the blocks bad: still the call's
	bad_share = 40;
	for (unsigned i = 0; i < 6; i++) {
		on_air[A] = 1ull << 10;
		call(100, 10, A, TETRA_D_TX_GRANTED, GROUP_VOICE, 9 + i);	// each turn is granted
		run(4000);
		on_air[A] = 0;
		run(6000);
	}
	CHECK(tunes == t, "measured between turns: %u tunes", (unsigned)(tunes - t));
	run(15000);
	CHECK(tunes > t, "the call over, a poor cell is measured");
	// The cell being lost during a call: measured
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	bad_share = 87;
	t = tunes;
	run(15000);
	CHECK(tunes == t, "13 %% of the blocks good: the call goes on");
	bad_share = 100;
	run(15000);
	CHECK(tunes > t, "a call in a cell being lost: measured");
	start();
	level[B] = -60;
	bad_share = 20;
	run(1000);
	t = tunes;
	f.roam = false;
	on_air[A] = 0;
	run(200000);
	CHECK(tunes == t, "roaming off");
}

// Speech fed as tetra_rx would: frames a second, a share of them bad
static void speak(uint32_t ms, unsigned bad_pct)
{
	for (uint32_t t = 0; t < ms; t += 100) {
		tetra_follow_speech(&f, 4, bad_pct >= 75 ? 4 : bad_pct >= 50 ? 2 : bad_pct >= 25 ? 1 : 0);
		run(100);
	}
}

static void testInCall(void)
{
	uint32_t t;

	// The knob in a call on a traffic carrier: measured, back on the call when no neighbor is better
	start();
	level[B] = -90;
	level[C] = -95;
	on_air[A2] = 1ull << 20;
	call(100, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(400);
	CHECK(f.state == TETRA_FOLLOWING && f.play_um == 20, "following the call");
	t = tunes;
	CHECK(tetra_follow_reselect(&f), "neighbors to measure");
	run(600);
	CHECK(f.cand_n == 2, "two cells on one carrier are measured once: %u", (unsigned)f.cand_n);
	CHECK(tunes - t >= 3 && f.asked == 1, "measured: %u tunes", (unsigned)(tunes - t));
	CHECK(f.state == TETRA_FOLLOWING && tuned == HZ(A2) && f.cell_hz == HZ(A), "back on the call's carrier");
	run(400);
	CHECK(f.play_um == 20, "the call plays on");
	// A neighbor better by the fast margin: moves, even in the call
	level[B] = -70;
	CHECK(tetra_follow_reselect(&f), "asked again");
	run(2000);
	CHECK(f.cell_hz == HZ(B) && f.state == TETRA_CAMPED, "moved to the better cell: %u", (unsigned)f.cell_hz);

	// Bad speech in a call on the main carrier (its blocks still decode): measured after a few seconds
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	t = tunes;
	speak(20000, 0);
	CHECK(tunes == t && f.play_um == 10, "good speech: never measured");
	speak(1500, 50);
	CHECK(tunes == t, "a second and a half of bad speech: not yet");
	speak(4000, 50);
	CHECK(f.speech_asked == 1 && f.cell_hz == HZ(B), "seconds of bad speech: to the better cell (%u)",
	      (unsigned)f.speech_asked);
	// Opened on a poor cell in the middle of a call: no neighbor was ever measured, a quarter of bad speech is enough
	start();
	level[B] = -60;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	speak(6000, 25);
	CHECK(f.speech_asked == 1 && f.cell_hz == HZ(B), "a poor first cell left in a call (%u)", (unsigned)f.speech_asked);
	start();
	level[B] = -84;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	speak(60000, 25);
	CHECK(f.cell_hz == HZ(A) && f.speech_asked == 1, "no better one: asked once (%u)", (unsigned)f.speech_asked);
	// No better one: measured ever less often, the call heard meanwhile
	start();
	level[B] = -84;
	on_air[A] = 1ull << 10;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(200);
	speak(120000, 50);
	CHECK(f.cell_hz == HZ(A) && f.speech_asked >= 3 && f.speech_asked <= 6 && f.play_um == 10,
	      "%u measurements in 2 minutes of bad speech", (unsigned)f.speech_asked);
	// Roaming off: the knob does nothing
	f.roam = false;
	CHECK(!tetra_follow_reselect(&f), "roaming off: refused");
}

// Interference in a call: the carrier still strong, nothing decoded. The neighbors are measured within seconds and,
// the cell gone for good, the strongest of them tried first (the network names B first)
static void testFailing(void)
{
	uint32_t t, m;

	start();
	level[B] = -95;
	level[C] = -90;
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	on_air[A] = 1ull << 10;
	run(5000);
	CHECK(f.play_um == 10 && f.cell_hz == HZ(A), "in a call on A");
	m = f.measures;
	bad_only = A;
	bad_share = 100;
	for (t = 0; t < 15000 && f.cell_hz == HZ(A); t += 100)
		run(100);
	CHECK(f.measures > m, "measured while it failed: %u", (unsigned)(f.measures - m));
	CHECK(f.cell_hz == HZ(C) && t < 10000, "then the strongest neighbor, C, in %u ms", t);
}

// Somebody looks at the levels
static void watched(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 1000) {
		tetra_follow_watch(&f);
		run(1000);
	}
}

static void testWatch(void)
{
	uint16_t m;
	uint32_t t;

	start();
	level[B] = -84;
	level[C] = -60;
	run(30000);
	CHECK(f.looks == 0 && tetra_follow_nb_dbm(&f, HZ(B)) == 0, "nobody looks: not measured");
	m = f.measures;
	level[C] = -78;
	watched(60000);
	CHECK(f.looks >= 11 && f.looks <= 14, "%u in a minute", f.looks);
	CHECK(tetra_follow_nb_dbm(&f, HZ(B)) == -84 && tetra_follow_nb_dbm(&f, HZ(C)) == -78, "their levels");
	CHECK(f.cell_hz == HZ(A) && f.measures == m, "a little better: not enough to move");
	CHECK(tetra_follow_cell_dbm(&f, -80) == -80, "this cell's");
	level[C] = -60;
	watched(11000);
	level[C] = -78;
	watched(11000);
	CHECK(f.cell_hz == HZ(A), "better only once");
	level[C] = -60;
	watched(32000);
	CHECK(f.cell_hz == HZ(C) && f.moves == 1, "20 dB better twice: there");
	// A call: nothing measured, and 10 s after it the same
	start();
	level[B] = -84;
	watched(5000);
	CHECK(f.looks == 2, "soon after the start: %u", f.looks);
	call(100, 10, A, TETRA_D_SETUP, GROUP_VOICE, 9);
	on_air[A] = 1ull << 10;
	m = f.looks;
	t = tunes;
	watched(60000);
	CHECK(f.play_um == 10 && f.looks == m && tunes == t, "a call on this carrier isn't touched");
	on_air[A] = 0;
	watched(8000);
	CHECK(f.looks == m && tunes == t, "nor its pauses");
	watched(12000);
	CHECK(f.looks > m, "then again");
	on_air[A2] = 1ull << 20;
	call(200, 20, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	m = f.looks;
	t = tunes;
	watched(60000);
	CHECK(f.state == TETRA_FOLLOWING && f.looks == m && tunes == t, "nor one on another carrier");
	CHECK(tetra_follow_cell_dbm(&f, -99) == -80, "the cell's level is the last one there");
	// Badly received: the roaming's own measurements only
	start();
	level[B] = -84;
	bad_share = 40;
	run(4000);
	m = f.looks;
	watched(60000);
	CHECK(f.looks == m && f.measures > 0, "%u more on a poor cell", f.looks - m);
	// The knob while it looks
	start();
	level[B] = -60;
	for (unsigned i = 0; i < 1000 && !f.look; i++) {
		tetra_follow_watch(&f);
		run(20);
	}
	CHECK(f.look && f.state == TETRA_MEASURING && tetra_follow_reselect(&f), "asked meanwhile");
	run(3000);
	CHECK(f.asked == 1 && f.cell_hz == HZ(B), "a real one follows");
	// Not watched any more
	m = f.looks;
	run(60000);
	CHECK(f.looks == m, "it stops");
}

// Roaming off (tetra_follow_roam): the cell is kept whatever the levels, in good and bad times
static void testNoRoam(void)
{
	uint32_t t, t0;

	// A weak cell with a much stronger neighbor: not left, not even measured
	start();
	tetra_follow_roam(&f, false);
	level[B] = -55;
	bad_share = 60;
	t = tunes;
	run(300000);
	CHECK(tunes == t && f.state == TETRA_CAMPED && f.cell_hz == HZ(A) && f.measures == 0,
	      "weak cell, strong neighbor: stays (%u tunes, %u measurements)", (unsigned)(tunes - t), f.measures);
	CHECK(!tetra_follow_reselect(&f), "no manual measurement either");
	// Somebody looks: the levels are measured, on a poor cell too, and still it stays
	watched(60000);
	CHECK(f.looks >= 11 && f.looks <= 14 && tetra_follow_nb_dbm(&f, HZ(B)) == -55, "watched: %u looks", f.looks);
	CHECK(f.cell_hz == HZ(A) && f.state == TETRA_CAMPED && f.moves == 0, "25 dB better: stays");
	// No good block at all, the bursts still there: neither given up
	bad_share = 100;
	run(60000);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A), "failing: stays (state %d)", f.state);
	// The cell goes away altogether: none of the neighbors is tried, and the owner tunes it again
	start();
	tetra_follow_roam(&f, false);
	level[B] = level[C] = -55;
	level[A] = level[A2] = 0;
	run(5000);
	CHECK(f.state == TETRA_CAMPED, "a gap of 5 s is waited for");
	run(115000);
	CHECK(f.state == TETRA_LOST && tuned == HZ(A) && f.cell_hz == HZ(A) && f.moves == 0, "cell gone: state %d", f.state);
	level[A] = -80;
	tetra_follow_start(&f, f.cell_hz, now);
	run(5000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A) && !f.roam, "back: there again, and still not roaming");
	// Turned off while the neighbors are being measured: that stops, on the cell it started from
	start();
	level[B] = -60;
	bad_only = A;
	bad_share = 100;
	for (t0 = 0; t0 < 20000 && f.state != TETRA_MEASURING; t0 += 20)
		run(20);
	CHECK(f.state == TETRA_MEASURING && tuned != HZ(A), "a measurement is going on");
	tetra_follow_roam(&f, false);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A), "dropped: back on the cell (state %d)", f.state);
	t = tunes;
	run(60000);
	CHECK(tunes == t && f.cell_hz == HZ(A), "and no other measurement follows");
	// Turned on again: the cell failing is left for the strong neighbor as before
	tetra_follow_roam(&f, true);
	run(20000);
	CHECK(f.cell_hz == HZ(B), "roaming again: moved to B (%u)", (unsigned)(f.cell_hz - BAND) / 25000u);
	// A call is still followed to its carrier and back
	start();
	tetra_follow_roam(&f, false);
	on_air[A2] = 1ull << 10;
	call(300, 10, A2, TETRA_D_SETUP, GROUP_VOICE, 9);
	run(1000);
	CHECK(f.state == TETRA_FOLLOWING && tuned == HZ(A2), "a call: its carrier (state %d)", f.state);
	on_air[A2] = 0;
	run(5000);
	CHECK(f.state == TETRA_CAMPED && tuned == HZ(A), "over: the cell's carrier again");
}

static void testLost(void)
{
	start();
	memset(level, 0, sizeof level);
	run(30000);
	CHECK(f.state == TETRA_LOST && f.play_um == 0, "nothing left: state %d", f.state);
	// Started on a traffic carrier: the main one is where the calls are
	level[A] = level[A2] = -80;
	tetra_follow_start(&f, HZ(A2), now);
	run(3000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "to the main carrier");
	level[A] = 0;
	tetra_follow_start(&f, HZ(A2), now);
	run(20000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A2), "the main one can't be heard: stays");
	level[A] = -80;
	run(70000);
	CHECK(f.state == TETRA_CAMPED && f.cell_hz == HZ(A), "back on the main one when it can be heard again");
}

static void setup(uint32_t ssi, uint8_t service, uint32_t party)	// an announcement, no channel yet
{
	tetra_res_t r = { .ssi = ssi, .addr_type = 1, .pdu = TETRA_D_SETUP, .service = service, .has_service = true, .party = party };

	tetra_follow_res(&f, &r);
}

static bool hears(uint32_t ssi, uint8_t um, uint8_t pdu, uint8_t service, uint32_t party)
{
	call(ssi, um, 0, pdu, service, party);
	on_air[A] = 1ull << um;
	run(200);
	const tetra_call_t *c = tetra_follow_playing(&f);
	bool yes = c && c->ssi == ssi;

	on_air[A] = 0;
	run(4000);
	return yes;
}

static void testPrivate(void)
{
	const uint32_t group = 100;

	start();
	run(1000);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "private: off at first");
	setup(5001, 0, 5002);
	CHECK(!hears(5001, 21, 0, 0, 0), "announced as private, then a channel: not taken for a group");
	setup(100, GROUP_VOICE | 0x10, 5002);
	CHECK(!hears(100, 21, 0, 0, 0), "announced as encrypted");
	{	// A D-SETUP cut before its service says nothing of the kind of call: a group's, heard with the private ones off
		tetra_res_t r = { .ssi = 700, .usage_marker = 23, .addr_type = 6, .pdu = TETRA_D_SETUP };

		on_air[A] = 1ull << 23;
		tetra_follow_res(&f, &r);
		run(200);
		const tetra_call_t *c = tetra_follow_playing(&f);
		CHECK(c && c->ssi == 700 && !c->individual, "a group call isn't taken for a private one");
		on_air[A] = 0;
		run(4000);
	}
	tetra_follow_private(&f, true);
	CHECK(hears(5001, 20, TETRA_D_SETUP, 0, 5002), "every group: every private call");
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0x10, 5002), "never an encrypted one");
	tetra_follow_groups(&f, &group, 1);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "with groups: not of strangers");
	hears(200, 22, TETRA_D_SETUP, GROUP_VOICE, 5001);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "who talked in another group is a stranger");
	CHECK(hears(100, 22, TETRA_D_SETUP, GROUP_VOICE, 5002), "the group");
	CHECK(hears(5001, 20, TETRA_D_SETUP, 0, 5002), "its member calls");
	CHECK(hears(5002, 20, TETRA_D_SETUP, 0, 5003), "its member is called");
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5003), "the other one didn't become one");
	tetra_follow_private(&f, false);
	CHECK(!hears(5001, 20, TETRA_D_SETUP, 0, 5002), "off again");
}

int main(void)
{
	testPrivate();
	testGroups();
	testGroupCaller();
	testFollow();
	testLeaveEncrypted();
	testRoam();
	testFailing();
	testInCall();
	testWatch();
	testNoRoam();
	testLost();
	printf("tetraFollowTest: %d checks, %d failed\n", checks, failures);
	return failures ? 1 : 0;
}
