// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The bench step runner's logic (bench_steps.h): the operator's two keys, the phases of a step, the actions asked of
// the board
#include <stdio.h>
#include "bench_steps.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const uint8_t kinds[3] = { BENCH_LISTEN, BENCH_RECPLAY, BENCH_LISTEN };

static void test_first_key_picks_next(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	CHECK(b.phase == BP_PICK_KEY);
	uint8_t a = bench_key(&b, 2, false);	// the operator presses the key above PTT: PF2 here
	CHECK(b.next_key == 2);
	CHECK(b.step == 0 && b.phase == BP_LISTEN);
	CHECK(a == BA_APPLY);
	// The other key now marks, the same key moves on
	a = bench_key(&b, 1, false);
	CHECK(a == BA_MARK && b.marks == 1u);
	a = bench_key(&b, 2, false);
	CHECK(b.step == 1 && b.phase == BP_RECORD);
	CHECK(a == (BA_UNDO | BA_APPLY | BA_REC));
	CHECK(b.undo_step == 0);
}

static void test_recplay_phases(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);		// to step 1, recording
	uint8_t a = bench_key(&b, 1, false);	// stop the tone: playback
	CHECK(b.phase == BP_PLAYBACK && a == BA_PLAY);
	a = bench_play_ended(&b);
	CHECK(b.phase == BP_PLAY_DONE && a == BA_NONE);
	a = bench_key(&b, 2, false);		// heard it, after the playback
	CHECK(b.marks == 2u && a == BA_MARK);
	a = bench_key(&b, 1, true);		// a long press repeats the step from its recording
	CHECK(b.step == 1 && b.phase == BP_RECORD && a == (BA_UNDO | BA_APPLY | BA_REC) && b.undo_step == 1);
	bench_key(&b, 1, false);
	a = bench_key(&b, 1, false);		// next during the playback: stop it and move on
	CHECK(b.step == 2 && b.phase == BP_LISTEN && a == (BA_PLAY_STOP | BA_UNDO | BA_APPLY));
}

static void test_end(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);
	bench_play_ended(&b);
	bench_key(&b, 1, false);		// step 2
	uint8_t a = bench_key(&b, 1, false);	// past the last
	CHECK(b.phase == BP_DONE && a == (BA_UNDO | BA_FINISH) && b.undo_step == 2);
	CHECK(bench_key(&b, 1, false) == BA_NONE && bench_key(&b, 2, false) == BA_NONE && b.phase == BP_DONE);
}

static void test_long_press_in_listen_repeats(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	bench_key(&b, 1, false);
	uint8_t a = bench_key(&b, 1, true);
	CHECK(b.step == 0 && b.phase == BP_LISTEN && a == (BA_UNDO | BA_APPLY));
	// A long press of the mark key is a mark
	a = bench_key(&b, 2, true);
	CHECK(a == BA_MARK && b.marks == 1u);
}

static void test_play_ended_outside_playback_ignored(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	bench_key(&b, 1, false);
	CHECK(bench_play_ended(&b) == BA_NONE && b.phase == BP_LISTEN);
}

static void test_ptt_step_is_one_phase(void)
{
	static const uint8_t k[2] = { BENCH_PTT, BENCH_PTT };
	bench_t b;
	bench_init(&b, k, 2);
	uint8_t a = bench_key(&b, 1, false);
	CHECK(b.phase == BP_KEY && a == BA_APPLY);
	a = bench_key(&b, 1, false);
	CHECK(b.step == 1 && b.phase == BP_KEY && a == (BA_UNDO | BA_APPLY));
}

static void test_many_steps(void)
{
	static uint8_t k[300];
	for (int i = 0; i < 300; i++) {
		k[i] = BENCH_PTT;
	}
	bench_t b;
	bench_init(&b, k, 300);
	bench_key(&b, 1, false);
	for (int i = 0; i < 299; i++) {
		bench_key(&b, 1, false);
	}
	CHECK(b.step == 299 && b.phase == BP_KEY);
	CHECK(bench_key(&b, 2, false) == BA_MARK);
	CHECK(bench_key(&b, 1, false) == (BA_UNDO | BA_FINISH) && b.undo_step == 299);
}

// An install (the stub entry) takes the screen: the run ends where it is, the step's settings put back, PTT included
static void test_yield_mid_run_undoes_the_step(void)
{
	static const uint8_t ptt[2] = { BENCH_PTT, BENCH_PTT };
	bench_t b;
	bench_init(&b, ptt, 2);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);		// on step 1, keyed phase
	CHECK(b.phase == BP_KEY);
	CHECK(bench_yield(&b) == (BA_UNDO | BA_FINISH));
	CHECK(b.phase == BP_DONE && b.undo_step == 1);
	CHECK(bench_key(&b, 1, false) == BA_NONE);	// and nothing after
	CHECK(bench_yield(&b) == BA_NONE);
}

// Before the first key no step was applied, so there is nothing to put back; in playback the playing stops too
static void test_yield_before_start_and_in_playback(void)
{
	bench_t b;
	bench_init(&b, kinds, 3);
	CHECK(bench_yield(&b) == BA_FINISH && b.phase == BP_DONE);
	bench_init(&b, kinds, 3);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);
	bench_key(&b, 1, false);		// step 1, playing back
	CHECK(b.phase == BP_PLAYBACK);
	CHECK(bench_yield(&b) == (BA_PLAY_STOP | BA_UNDO | BA_FINISH) && b.undo_step == 1);
}

int main(void)
{
	test_yield_mid_run_undoes_the_step();
	test_yield_before_start_and_in_playback();
	test_many_steps();
	test_ptt_step_is_one_phase();
	test_first_key_picks_next();
	test_recplay_phases();
	test_end();
	test_long_press_in_listen_repeats();
	test_play_ended_outside_playback_ignored();
	printf("d878uvBenchStepsTest: %s\n", fails ? "FAILED" : "all passed");
	return fails != 0;
}
