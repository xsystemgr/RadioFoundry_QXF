// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus bench builds: the step runner's logic, paced by the operator. The first key pressed (the one above
// PTT) becomes "next", the other "heard it" (a mark on the step). A listen step is one phase; a record-and-play step
// records while the operator plays the tone, then plays it back. A long press of "next" repeats the step. The board
// carries out the actions returned, in the order of the bits: PLAY_STOP, UNDO (undo_step's settings), APPLY (step's),
// REC, PLAY, FINISH
#ifndef D878UV_BENCH_STEPS_H
#define D878UV_BENCH_STEPS_H
#include <stdbool.h>
#include <stdint.h>

enum { BENCH_LISTEN, BENCH_RECPLAY, BENCH_PTT };	// BENCH_PTT: the operator keys the radio, one phase

typedef enum { BP_PICK_KEY, BP_LISTEN, BP_RECORD, BP_PLAYBACK, BP_PLAY_DONE, BP_DONE, BP_KEY } bench_phase_t;

enum {
	BA_NONE = 0,
	BA_PLAY_STOP = 0x01,
	BA_UNDO = 0x02,
	BA_APPLY = 0x04,
	BA_REC = 0x08,
	BA_PLAY = 0x10,
	BA_FINISH = 0x20,
	BA_MARK = 0x40,		// the other key: "heard it" on this step
};

typedef struct {
	const uint8_t *kinds;	// BENCH_LISTEN, BENCH_RECPLAY or BENCH_PTT per step
	uint16_t n;
	uint16_t step;
	uint16_t undo_step;	// the step BA_UNDO puts back
	uint8_t next_key;	// 0 until picked
	bench_phase_t phase;
	uint32_t marks;		// bit per step for the first 32 (BA_MARK says which step for any)
} bench_t;

static inline void bench_init(bench_t *b, const uint8_t *kinds, uint16_t n)
{
	b->kinds = kinds;
	b->n = n;
	b->step = 0;
	b->undo_step = 0;
	b->next_key = 0;
	b->phase = BP_PICK_KEY;
	b->marks = 0;
}

// The step's first phase and its actions (APPLY, and REC for a record-and-play step)
static inline uint8_t bench_enter(bench_t *b)
{
	if (b->kinds[b->step] == BENCH_RECPLAY) {
		b->phase = BP_RECORD;
		return BA_APPLY | BA_REC;
	}
	b->phase = b->kinds[b->step] == BENCH_PTT ? BP_KEY : BP_LISTEN;
	return BA_APPLY;
}

static inline uint8_t bench_advance(bench_t *b)
{
	b->undo_step = b->step;
	if (b->step + 1u >= b->n) {
		b->phase = BP_DONE;
		return BA_UNDO | BA_FINISH;
	}
	b->step++;
	return BA_UNDO | bench_enter(b);
}

// A key press (1 or 2: the board's two side keys), long or short. Returns the actions
static inline uint8_t bench_key(bench_t *b, uint8_t key, bool long_press)
{
	if (b->phase == BP_DONE || key == 0) {
		return BA_NONE;
	}
	if (b->phase == BP_PICK_KEY) {
		b->next_key = key;
		return bench_enter(b);
	}
	if (key != b->next_key) {
		if (b->step < 32u) {
			b->marks |= 1u << b->step;
		}
		return BA_MARK;
	}
	if (long_press) {
		uint8_t stop = b->phase == BP_PLAYBACK ? BA_PLAY_STOP : BA_NONE;
		b->undo_step = b->step;
		return (uint8_t)(stop | BA_UNDO | bench_enter(b));
	}
	switch (b->phase) {
	case BP_RECORD:
		b->phase = BP_PLAYBACK;
		return BA_PLAY;
	case BP_PLAYBACK:
		return (uint8_t)(BA_PLAY_STOP | bench_advance(b));
	default:
		return bench_advance(b);
	}
}

// The board's playback has played everything recorded
static inline uint8_t bench_play_ended(bench_t *b)
{
	if (b->phase == BP_PLAYBACK) {
		b->phase = BP_PLAY_DONE;
	}
	return BA_NONE;
}

// Something else needs the radio (an install takes the screen): end the run where it is. A step that was applied is
// put back, a playback stopped
static inline uint8_t bench_yield(bench_t *b)
{
	if (b->phase == BP_DONE) {
		return BA_NONE;
	}
	if (b->phase == BP_PICK_KEY) {
		b->phase = BP_DONE;
		return BA_FINISH;
	}
	uint8_t stop = b->phase == BP_PLAYBACK ? BA_PLAY_STOP : BA_NONE;
	b->undo_step = b->step;
	b->phase = BP_DONE;
	return (uint8_t)(stop | BA_UNDO | BA_FINISH);
}

#endif
