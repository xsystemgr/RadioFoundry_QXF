// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools kept in the data flash and run from RAM (CONFIG_APPS, docs/spec/apps.md). One at a time, in the window the
// DMR codec's code runs in (hal_vocoder_t.window): there is no DMR voice while an app is open, and the codec comes back
// when it closes. The UI task opens, draws and closes an app; the radio task runs its receiver.
#ifndef APPS_H
#define APPS_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_input.h"

// What an app offers, a constant in its image
typedef struct {
	void (*draw)(void);				// the UI task, the whole screen
	bool (*key)(const input_event_t *ev);		// the UI task; true: used
	uint16_t redraw_ms;				// redraw this often (0: only on ui_dirty)
	// The radio task: every poll while the app is open; fm_rx: the radio receives FM and nothing else wants its audio
	void (*service)(bool fm_rx);
	void (*release)(void);				// let go of the receiver now; the app may be gone after it returns
	bool (*listening)(void);
	bool (*streaming)(void);	// NULL, or: its sound has the audio stream, with beep_mix in it
	bool ptt;			// PTT is a key of the app while its screen is on top: the radio doesn't get it
} app_ops_t;

typedef enum { APPS_OK, APPS_NONE, APPS_OTHER_FW, APPS_NO_RAM, APPS_DAMAGED } apps_err_t;

// The UI task
bool apps_installed(uint16_t id);	// the header is there, for this firmware or another
apps_err_t apps_open(uint16_t id);
// After APPS_OTHER_FW: this firmware's CRC-32 and the one the app was built with, for a report
void apps_crcs(uint32_t *fw, uint32_t *app);
void apps_close(void);
const app_ops_t *apps_ops(void);	// the open app, NULL none
bool apps_must_close(void);		// the window is wanted back (a firmware upload)
void apps_tick(void);			// finishes a close the radio task was late for

// The radio task
void radio_app_service(bool fm_rx);
void radio_app_release(void);
bool radio_app_listening(void);
bool radio_app_streaming(void);
bool radio_app_wanted(void);		// any task
void radio_app_tuned(uint32_t hz);	// the radio is on the frequency the app asked for (radio_req_app_rx), 0 no more
uint32_t radio_app_hz(void);		// any task: that frequency

#endif
