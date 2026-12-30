// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The tools of the data flash (core/apps/apps.h) in the simulator: the apps that need no RTOS are linked in under a name
// of their own, two others stand for a tool of another build and a damaged one
#include <stddef.h>
#include "apps/app_image.h"
#include "apps/apps.h"
#include "hal_time.h"
#include "position/gps_aid.h"
#include "position/position.h"
#include "ui/ui_svc.h"

extern const app_ops_t weather_ops, ais_ops, dsc_ops, acars_ops, beacon406_ops, tetrapol_ops;
static const app_ops_t *const linked[] = {
	[APP_ID_WEATHER] = &weather_ops, [APP_ID_AIS] = &ais_ops, [APP_ID_DSC] = &dsc_ops, [APP_ID_ACARS] = &acars_ops,
	[APP_ID_BEACON406] = &beacon406_ops, [APP_ID_TETRAPOL] = &tetrapol_ops,
};
static const app_ops_t *open;
static uint32_t rx_hz;

bool apps_installed(uint16_t id) { return id >= APP_ID_WEATHER && id <= APP_ID_TETRAPOL; }

apps_err_t apps_open(uint16_t id)
{
	apps_close();		// a flow may end with one open
	if (id == APP_ID_SSB)
		return APPS_OTHER_FW;
	if (id >= sizeof linked / sizeof linked[0] || linked[id] == NULL)
		return APPS_DAMAGED;
	open = linked[id];
	return APPS_OK;
}

void apps_crcs(uint32_t *fw, uint32_t *app) { *fw = 0x12345678; *app = 0x9abcdef0; }

void apps_close(void)
{
	if (open != NULL)
		open->release();
	open = NULL;
}

const app_ops_t *apps_ops(void) { return open; }
void apps_tick(void) { if (open != NULL) open->service(true); }
void radio_req_app_rx(uint32_t hz) { rx_hz = hz; }
uint32_t radio_app_hz(void) { return rx_hz; }
bool apps_must_close(void) { return false; }
bool radio_app_wanted(void) { return open != NULL; }

// What the build with apps brings besides (CONFIG_GPS_LAST), and the clock the apps measure their work with
uint32_t hal_micros(void) { return hal_millis() * 1000u; }
void ui_svc_position_keep(uint32_t now_ms) { (void)now_ms; }
bool gps_aid_clock(uint32_t *local_s, uint32_t *ms) { (void)local_s; (void)ms; return false; }
uint8_t position_place(position_fix_t *out, uint32_t now_ms) { (void)out; (void)now_ms; return POSITION_SRC_NONE; }

bool ui_svc_position_last(ui_position_t *out, uint32_t *date)
{
	out->lat_e7 = 423456789;
	out->lon_e7 = -712345678;
	out->utc_hms = 93015;
	*date = 260720;
	return true;
}

// The speaker's side of an app that plays: no sound here
void rx_level_start(uint8_t mode, uint32_t id) { (void)mode; (void)id; }
void rx_level(int16_t *pcm, bool speech) { (void)pcm; (void)speech; }
bool beep_mix(int16_t *pcm) { (void)pcm; return false; }
