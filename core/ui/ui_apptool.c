// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The screen of a tool kept in the data flash (core/apps): the app draws it and takes its keys; without one, why not.
#include "config.h"
#if CONFIG_APPS
#include "ui_nav.h"
#include "ui_screens.h"
#include "gfx.h"
#include "i18n.h"
#include "apps/apps.h"
#if CONFIG_LORA_TX
#include "aprs/aprs.h"
#endif

static apps_err_t err;
static uint32_t drawn;

static void app_enter(void) { err = apps_open(ui_frame()->arg); }

static void app_leave(void)
{
	apps_close();
#if CONFIG_LORA_TX
	aprs_lora_link(false);
#endif
}

static void app_draw(void)
{
	const app_ops_t *a = apps_ops();

	if (a != NULL) {
		a->draw();
		return;
	}
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(ui_view(), &ui_st, tr(TRN(TITLE_TOOLS, "Tools")), "") + 4;
	y = ui_draw_wrapped(ui_layout.small, tr(err == APPS_OTHER_FW ?
		TRN(APP_OTHER_FW, "The tools are of another version. Update again on the web and wait for the tools to load") :
		err == APPS_NO_RAM ? TRN(APP_NO_RAM, "Busy: try again") : TRN(APP_DAMAGED, "Install the tools again")),
		y, ui_layout.hint_y, ui_col.fg);
	if (err == APPS_OTHER_FW && y + ui_layout.small->h <= ui_layout.hint_y) {
		char t[20];
		sbuf_t b;
		uint32_t fw, app;

		apps_crcs(&fw, &app);
		sb_init(&b, t, sizeof t);
		for (int i = 60; i >= 0; i -= 4) {
			if (i == 28)
				sb_chr(&b, ' ');
			sb_chr(&b, "0123456789abcdef"[((i >= 32 ? fw : app) >> (i & 31)) & 15u]);
		}
		gfx_text(ui_layout.small, 0, y, t, ui_col.fg);
	}
	ui_draw_bottom(&ui_st, TR_NONE);
	ui_draw_banner(&ui_st);
}

static bool app_key(const input_event_t *ev)
{
	const app_ops_t *a = apps_ops();

	return a != NULL && a->key != NULL && a->key(ev);
}

// top: the app's screen is on top. True: draw it again
bool ui_app_tool_tick(bool top, uint32_t now)
{
	const app_ops_t *a = apps_ops();

	apps_tick();
	if (!top || a == NULL || a->redraw_ms == 0 || now - drawn < a->redraw_ms)
		return false;
	drawn = now;
	return true;
}

const ui_scr_def_t ui_app_screen = {
	.name = "app", .flags = SF_FIELD, .draw = app_draw, .key = app_key, .enter = app_enter, .leave = app_leave,
};
#endif
