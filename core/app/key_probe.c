// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The key probe's screen (key_probe.h): the scan's mask and the board's own lines, redrawn as they change.
#include "config.h"
#if CONFIG_KEY_PROBE
#include "app/key_probe.h"
#include "board.h"
#include "hal_time.h"
#include "ui/fmt.h"
#include "ui/font.h"
#include "ui/gfx.h"
#include "ui/ui_screens.h"

#define POLL_MS		40u
// A key reads as held for this long after it is let go, so a press is still on the screen when the eyes get there
#define HOLD_MS		700u

static void line(int y, const char *s)
{
	gfx_text(&font_5x8, 2, y, s, ui_col.fg);
}

void key_probe_run(void)
{
	uint32_t shown = 0;		// the mask last drawn, held for HOLD_MS after the keys are let go
	uint32_t held_until = 0;
	char buf[48];

	for (;;) {
		uint32_t now = hal_millis();
		uint32_t m = board.input->scan();
		const char *raw = (board.input->raw_line != NULL) ? board.input->raw_line() : NULL;

		if (m != 0) {
			shown = m;
			held_until = now + HOLD_MS;
		} else if (now >= held_until) {
			shown = 0;
		}

		gfx_frame_begin();
		gfx_clear(ui_col.bg);
		line(2, "KEY PROBE");
		line(14, "hold one printed key");

		sbuf_t b;
		sb_init(&b, buf, sizeof buf);
		sb_str(&b, "mask ");
		sb_hex(&b, shown, 8);
		line(30, buf);

		if (raw != NULL) {
			// The board's line is longer than the screen: split it across rows of the same width
			int y = 44;
			const char *p = raw;
			while (*p != '\0' && y < (int)board.display->height - 10) {
				size_t n = 0;
				while (p[n] != '\0' && n < 20u) {
					n++;
				}
				for (size_t i = 0; i < n; i++) {
					buf[i] = p[i];
				}
				buf[n] = '\0';
				line(y, buf);
				p += n;
				y += 10;
			}
		}
		gfx_flush();
		hal_delay_ms(POLL_MS);
	}
}

#endif	// CONFIG_KEY_PROBE
