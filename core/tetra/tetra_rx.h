// SPDX-License-Identifier: GPL-3.0-or-later
// The TETRA receiver as one piece, for a network (trunked) or a direct mode channel: samples in, a picture of the system out for the screen, and the list of groups heard
// with the marks the filter uses. One task; the owner copies the view for another one
#ifndef TETRA_RX_H
#define TETRA_RX_H

#include "tetra_burst_iq.h"
#include "tetra_fm.h"
#include "tetra_iq.h"
#include "tetra_dl.h"
#include "tetra_dmo.h"
#include "tetra_follow.h"
#include "tetra_acelp.h"
#include "tetra_speech.h"

#define TETRA_TRAIL	40u
#define TETRA_HEARD_MAX	48
#define TETRA_EV	8u		// speech timeslots not right, at a fair level, kept for the debug link
#define TETRA_EV_QUALITY 80u		// ... from this quality on
// One of them: what the burst and the tap looked like
typedef struct {
	uint32_t ms;
	char c;				// as in the trail
	uint8_t weak;			// coded bits hardly sure (0 or 1 of 7), of 432
	uint8_t train;			// errors in its training sequence; 0x80 on: not seen, read where it was due
	int8_t slip;			// bits off the count where it was found
	uint8_t deg, quality;		// the tap's phase error; the reception then
	uint16_t cost;			// the speech decoder's path cost (tetra_speech.h): low, the bits came as the network sent them
	uint8_t seg[TETRA_SPEECH_SEGS];	// coded bits off the path in each eighth of the timeslot (tetra_speech_errors)
	uint8_t sure_wrong;		// ... of them sure ones
	int16_t off_hz, rssi;
} tetra_ev_t;

typedef struct {
	uint32_t ssi;			// 0: a free entry
	uint32_t party;			// who talked last, 0 not known
	uint32_t ms;			// when, with heard
	bool heard;			// since the start (else only marked)
	uint8_t mark;			// the filter lets it through: its place among them from 1 on, the most wanted first; 0 not marked
	bool enc;			// its last call was encrypted
	bool before;			// in the list from an earlier session
} tetra_heard_t;

typedef struct {
	uint8_t state;			// tetra_follow_state_t
	bool cell;			// mcc, mnc, cc known; sysinfo: la, main_hz, air_enc too
	bool sysinfo;
	bool air_enc;			// the cell offers air interface encryption
	uint8_t key;			// the cipher of the key put in (tetra_rx_key), 0 none
	uint32_t decrypted;		// encrypted PDUs read with it
	bool key_bad;			// what it decrypts makes no sense: not this cell's key
	bool voice;			// the codebooks are there: calls are heard, not only shown
	bool filter;			// only the marked groups
	bool private_calls;		// private calls are heard too
	bool hide_enc;			// encrypted calls that can't be heard aren't shown as calls
	bool hidden;			// ... and one is on now: its group hidden_ssi, 0 not known
	uint32_t hidden_ssi;
	bool roam;			// the receiver moves to a neighbor cell by the levels; off: it stays on its frequency
	bool follow;			// the call is on another carrier than the cell's
	// Direct mode: state, cell, sysinfo, la, main_hz and the neighbors are a network's alone
	bool direct;
	bool network;			// a network's signal on the channel: nothing to hear in direct mode
	bool held;			// nobody talks now, the channel is kept for the call
	uint8_t comm;			// 0 direct, 1 repeater, 2 gateway, 3 both, relay its address
	uint16_t relay;
	uint8_t marks;
	uint8_t quality;		// blocks received right in the last second, percent; 0xFF none came
	uint8_t cc;
	uint16_t mcc, mnc, la;
	uint32_t hz, main_hz;
	int16_t rssi_dbm, off_hz;
	// A private call has no ssi unless it is the one being heard: then the radio called, party the caller
	// A call: the one being heard, else an encrypted or unwanted one on this carrier (playing false)
	uint32_t ssi, party, call_ms;	// ssi 0 none; call_ms when it began
	bool data;			// a data call
	bool playing, enc, individual;
	uint8_t calls;			// calls running on this carrier
	uint32_t last_ssi, last_party, last_ms;	// the last one heard that ended, last_ssi 0 none
	// The owner's (tetra_rx_view leaves them 0): what tetra_scan.h does, and the choices it goes by
	uint8_t scan, scan_percent;	// tetra_scan_phase_t
	bool listing;			// ... all the networks, not one to stay on
	uint8_t band;			// tetra_bands[]
	bool search;			// looks for a cell by itself
	bool vfo_last;			// opened from the VFO: stays on the last cell (the UI's setting, kept here)
	uint8_t nb_n;
	uint32_t nb_hz[TETRA_NB_MAX];
	uint16_t nb_la[TETRA_NB_MAX];
	int8_t nb_dbm[TETRA_NB_MAX];	// at the last measurement, meas_ms; 0 not measured
	uint32_t meas_ms;
	uint32_t cell_hz;		// the cell's carrier, also while a call is followed on another; its level then, 0 not known
	int8_t cell_dbm;
} tetra_view_t;

// Speech of the call being heard: 240 samples at 8 kHz, two of these every 57 ms or so
typedef void (*tetra_pcm_fn)(void *ctx, const int16_t pcm[TETRA_PCM_SAMPLES]);

typedef struct {
	bool direct;
	union {				// one mode at a time
		struct {
			union {		// the discriminator's, or with raw the branch's
				tetra_fm_t fm;
				tetra_iq_t iq;
			};
			tetra_dl_t dl;
		};
		struct {
			union {
				tetra_burst_rx_t burst;
				tetra_burst_iq_t burst_iq;
			};
			tetra_dmo_t dmo;
			uint32_t burst_at, hz, networks, network_ms, hidden, hidden_ms, overs;
			uint16_t mcc, mnc;	// of the last one who talked
			int16_t off_hz;
			bool network, cloaked, locked;
		} d;
	};
	uint32_t rate_hz;		// the tap, to change the mode
	const int16_t *eq;
	const hal_baseband_raw_t *raw;
	uint16_t counts_per_khz;
	uint16_t skip;			// samples still to drop after a retune
	uint8_t eq_n;
	tetra_follow_t follow;
	tetra_key_t key;		// the network's, put in by the user
	tetra_heard_t heard[TETRA_HEARD_MAX];
	bool hide_enc;			// tetra_rx_hide_enc
	bool filter, individual;
	int16_t rssi;
	uint32_t now, win_ms, good, bad;
	uint8_t quality;
	uint32_t ssi, party, call_ms, play_ms, last_ssi, last_party, last_ms;
	uint8_t show_um;		// network: the call on the screen; the others wait for it to go
	// Voice
	tetra_pcm_fn on_pcm;
	void *pcm_ctx;
	uint8_t voice_um;
	uint8_t bad_run;		// the last of them in a row
	bool in_speech;			// ... and the run began in speech, not stolen (tetra_rx.c speak)
	char trail[TETRA_TRAIL];	// for the debug link, a character a timeslot: . speech, h its first half signaling (H the
					// other with errors), x both frames with errors, a the first only, b the second only,
	uint32_t trail_n;		// f filled in, a space before a turn
	uint32_t voice_bad;		// speech frames without their bits: stolen, lost or with errors
	uint32_t voice_ms;
	tetra_ev_t ev[TETRA_EV];	// the last ones, ev_n of them since the start
	uint32_t ev_n;
	uint16_t weak_avg;		// weak in the right ones, averaged, x4
	uint16_t cost_avg;		// cost in them, x4
	uint16_t cost;			// the last timeslot's
	const int16_t *ring;		// tetra_rx_ring
	uint32_t ring_mask;
	uint16_t ahead;			// symbols the detector has given that dl hasn't taken yet
	tetra_acelp_t acelp;
	int16_t pcm[TETRA_PCM_SAMPLES];
} tetra_rx_t;

// The tap (tetra_fm_open) and the board's tuning; then tetra_rx_start on a frequency
bool tetra_rx_open(tetra_rx_t *m, uint32_t rate_hz, uint16_t counts_per_khz, const int16_t *eq, uint8_t eq_n,
		   void (*tune)(void *ctx, uint32_t hz), void *ctx);
// After tetra_rx_open: the samples are one branch of the signal, not the discriminator
bool tetra_rx_raw(tetra_rx_t *m, const hal_baseband_raw_t *raw);
// The ring tetra_rx_samples' samples are in (mask: its size less 1; 25 ms of them and what waits must fit): a burst of a
// raw branch that came wrong is read again from it (tetra_iq_wide). Without it none is
void tetra_rx_ring(tetra_rx_t *m, const int16_t *ring, uint32_t mask);
bool tetra_rx_locked(const tetra_rx_t *m);	// a network's symbols; never in direct mode
uint8_t tetra_rx_err_deg(const tetra_rx_t *m);
// The branch's own: the mean |sample|, those at the converter's end and all of them; 0 where there is no branch
uint32_t tetra_rx_level(const tetra_rx_t *m, uint32_t *clip, uint32_t *seen, uint32_t *want);
// The voice, after tetra_rx_open: false without good codebooks, then calls are only shown. on_pcm is called from
// tetra_rx_samples
bool tetra_rx_voice(tetra_rx_t *m, const tetra_tables_t *t, tetra_pcm_fn on_pcm, void *ctx);
void tetra_rx_start(tetra_rx_t *m, uint32_t hz, uint32_t now_ms);
// Direct mode on a channel: radios that talk to each other without a network. tetra_rx_start goes back to the network.
// The marks, the filter and private calls are the same in both. False: the tap's rate is too high (tetra_burst_open)
bool tetra_rx_bursts(const tetra_rx_t *m);	// in direct mode: somebody's timeslots are known
bool tetra_rx_start_direct(tetra_rx_t *m, uint32_t hz, uint32_t now_ms);
// Samples as the tap gives them, and every 20 to 50 ms a tick
void tetra_rx_samples(tetra_rx_t *m, const int16_t *x, uint16_t n);
void tetra_rx_tick(tetra_rx_t *m, uint32_t now_ms, int16_t rssi_dbm);
// Somebody looks at the neighbors' levels (tetra_follow_watch)
void tetra_rx_watch(tetra_rx_t *m);
void tetra_rx_view(const tetra_rx_t *m, tetra_view_t *v);

// The groups: marked ones first in their order, then the latest heard. Row i, false past the end
bool tetra_rx_group(const tetra_rx_t *m, uint8_t i, tetra_heard_t *g);
// Marks or unmarks a group, heard or not; false when there is no room for another
bool tetra_rx_mark(tetra_rx_t *m, uint32_t ssi, bool on);
// A marked group one place up, before the one above it; false for the first one and for one not marked
bool tetra_rx_raise(tetra_rx_t *m, uint32_t ssi);
// Whether there is time to read bad bursts again (at first there is): a busy CPU hears more without it
void tetra_rx_spare(tetra_rx_t *m, bool spare);
void tetra_rx_forget(tetra_rx_t *m, uint32_t ssi);	// out of the list, until it is heard again
void tetra_rx_remember(tetra_rx_t *m, uint32_t ssi, bool enc);	// a group heard in an earlier session
void tetra_rx_filter(tetra_rx_t *m, bool on);
// The network's key (SCK or CCK) and its cipher, after tetra_rx_open; NULL ck: none. Encrypted calls are heard with it
void tetra_rx_key(tetra_rx_t *m, tetra_tea_t alg, const uint8_t *ck);
void tetra_rx_private(tetra_rx_t *m, bool on);
// Only for the screen: encrypted calls are never played nor stayed on, shown or not
void tetra_rx_hide_enc(tetra_rx_t *m, bool on);
// Roaming between cells (on at first); off keeps the receiver on the frequency it was given (tetra_follow_roam)
void tetra_rx_roam(tetra_rx_t *m, bool on);

#endif
