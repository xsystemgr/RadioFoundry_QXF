// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools > FM radio (CONFIG_FM_RADIO, docs/spec/airband-and-broadcast.md 4.6): the search for the next station and the
// station's RDS, beside the radio core (radio_sm.c), which owns the receiver and tunes. All but ui_svc_fmr_view:
// the radio task.
#ifndef RADIO_FMR_H
#define RADIO_FMR_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_bcast.h"
#include "radio/rds.h"

#define FMR_LO_KHZ	87500u		// where the steps and the search wrap (a typed 65-87.5 MHz still plays)
#define FMR_HI_KHZ	108000u
#define FMR_STEP_KHZ	100u
// The search. The level climbs from 0 after each tune and takes some 400 ms to be true, so none is asked for: the
// receiver's own word, a stereo pilot or RDS within FMR_LOOK_POLLS polls makes a point worth listening to, and it is a
// station if that stays (noise shows each now and then). Levels are only compared with each other, all read at
// FMR_LEVEL_POLLS after the tune: a strong station is heard on the points beside it too
#define FMR_LOOK_POLLS	3u		// 25 ms each
#define FMR_LEVEL_POLLS	8u
#define FMR_CHECK_POLLS	20u
#define FMR_CLIMB	3u		// a point this much stronger is the station's middle, whatever the receiver says of it

// The sweep: each station of the band, with the name its RDS gives within FMR_NAME_POLLS; RDS not in step within
// FMR_SYNC_POLLS: none to wait for
#define FMR_FOUND_MAX	40u
#define FMR_SYNC_POLLS	60u
#define FMR_NAME_POLLS	240u
#define FMR_SWEEP	2		// radio_fmr_seek's dir

// A station that got bad (no word of it from the receiver nor a pilot, or under FMR_AF_WEAK, in 3 of 4 polls of FMR_AF_BAD_POLLS)
// is looked for on its other frequencies, FMR_AF_TRY of them a time, silent. The best one the receiver calls a station
// is kept if it sends the same PI code. No luck: not again for FMR_AF_WAIT
// polls, twice that the next time, up to 8 times
#define FMR_AF_WEAK	30u
#define FMR_AF_BAD_POLLS 160u		// 4 s
#define FMR_AF_TRY	8u
#define FMR_AF_PI_POLLS	60u
#define FMR_AF_WAIT	1200u		// 30 s

typedef struct {
	uint32_t khz;
	uint8_t level;			// as the receiver reads it, 200 ms after the tune
	char name[RDS_NAME_MAX];	// "": none came
} radio_fmr_found_t;

typedef struct {
	bool stereo;
	bool rds;			// RDS comes in, though perhaps no name yet
	bool seeking;
	bool sweeping;			// ... the whole band
	uint8_t af;			// the station's other frequencies known
	uint8_t found;			// stations of the last sweep
	uint16_t pi;			// 0: not known
	uint8_t pty;			// RDS_PTY_NONE: not known
	uint32_t clock_s, clock_ms;	// a time the station sent, local, and when (hal_millis): two agreed. 0: none
	char name[RDS_NAME_MAX];
	char text[RDS_TEXT_MAX];
} radio_fmr_view_t;

// One step from khz, round the band's ends
static inline uint32_t radio_fmr_next(uint32_t khz, int dir)
{
	uint32_t k = khz / FMR_STEP_KHZ * FMR_STEP_KHZ;

	if (dir > 0)
		k += FMR_STEP_KHZ;
	else if (k == khz)
		k -= FMR_STEP_KHZ;		// between two points: the one below
	return k > FMR_HI_KHZ ? FMR_LO_KHZ : k < FMR_LO_KHZ ? FMR_HI_KHZ : k;
}
// Another station was tuned: its RDS starts empty
void radio_fmr_tuned(void);
void radio_fmr_seek(uint32_t from_khz, int dir);	// dir 0: stop where it is, FMR_SWEEP: all of them, then back to from_khz
bool radio_fmr_seeking(void);
bool radio_fmr_quiet(void);		// a search, or another frequency tried: no sound
// Each status poll: the frequency to tune for the search, 0 none. Reads the RDS when no search runs
uint32_t radio_fmr_poll(const bcast_status_t *st);

// The UI's task: the station now
void ui_svc_fmr_view(radio_fmr_view_t *v);
bool ui_svc_fmr_found(uint8_t i, radio_fmr_found_t *f);	// the last sweep's station i, by frequency
void ui_svc_fmr_follow(bool on);			// a bad station's other frequencies are tried (on at start)

#endif
