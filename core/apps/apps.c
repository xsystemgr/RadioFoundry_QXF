// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// Tools kept in the data flash and run from RAM (apps.h)
#include "config.h"
#if CONFIG_APPS
#include <string.h>
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "hal_flash.h"
#include "hal_vocoder.h"
#include "storage/storage.h"
#include "tetrapol/tetrapol_voice.h"
#include "support/image_hash.h"
#if CONFIG_TETRA
#include "tetra/tetra_acelp.h"
#endif
#include "apps/app_image.h"
#include "apps/apps.h"
#include "radio/radio.h"

#define RELEASE_WAIT_MS	300u

static const app_ops_t *volatile want;	// the UI's: the app the radio task should run
static const app_ops_t *volatile cur;	// the radio task's: the one it runs
static bool lent;			// the window is ours
static uint32_t fw_crc;			// of this firmware's image, 0 not computed yet
static uint32_t app_crc;		// the image the last app asked for was built with

static bool rd(uint32_t addr, void *buf, uint32_t len)
{
	return board.flash != NULL && board.flash->size != 0u && board.flash->read(addr, buf, len);
}

// The app's header and where it is; the apps follow each other from the area's start, the first bad header ends them
static bool find(uint16_t id, app_header_t *h, uint32_t *at)
{
	const hal_flash_map_t *m = board.flash != NULL ? board.flash->map : NULL;

	if (m == NULL || m->apps_size == 0u)
		return false;
	for (uint32_t off = 0; m->apps_size - off >= sizeof *h; ) {
		if (!rd(m->apps_addr + off, h, sizeof *h) || !app_header_ok(h, m->apps_size - off) ||
		    storage_crc32(0, h, sizeof *h - 4u) != h->head_crc)
			return false;
		if (h->id == id) {
			*at = m->apps_addr + off + sizeof *h;
			return true;
		}
		off += app_step(h);
		if (off >= m->apps_size)
			return false;
	}
	return false;
}

// Speech tables, which the user fills in (from their CRC on), count as the empty room the image was built with
static void as_built(uint8_t *buf, uint32_t at, uint32_t n, const void *room, uint32_t size)
{
	uint32_t t = (uint32_t)(uintptr_t)room;

	for (uint32_t i = 0; i < n; i++)
		if (at + i >= t + 12u && at + i < t + size)
			buf[i] = 0xFFu;
}

// About 0.2 s once
static uint32_t firmware_crc(void)
{
	uint32_t addr, len;

	if (fw_crc == 0u && image_hash_span(&addr, &len)) {
		uint8_t buf[256];
		uint32_t c = 0;

		for (uint32_t o = 0; o < len; o += sizeof buf) {
			uint32_t n = len - o < sizeof buf ? len - o : sizeof buf;

			board.system->read(addr + o, buf, n);
#if CONFIG_TETRA
			as_built(buf, addr + o, n, tetra_tables_room(), sizeof(tetra_tables_t));
#endif
			as_built(buf, addr + o, n, tetrapol_tables_room(), sizeof(tetrapol_voice_tables_t));
			c = storage_crc32(c, buf, n);
		}
		fw_crc = c;
	}
	return fw_crc;
}

bool apps_installed(uint16_t id)
{
	app_header_t h;
	uint32_t at;

	return find(id, &h, &at);
}

void apps_crcs(uint32_t *fw, uint32_t *app)
{
	*fw = fw_crc;
	*app = app_crc;
}

static void give_back(void)
{
	if (lent) {
		lent = false;
		board.vocoder->window_back();
	}
}

apps_err_t apps_open(uint16_t id)
{
	app_header_t h;
	uint32_t at;
	size_t size = 0;

	if (want != NULL || cur != NULL || lent)
		return APPS_NO_RAM;	// one is still closing
	if (!find(id, &h, &at))
		return APPS_NONE;
	app_crc = h.fw_crc;
	if (h.fw_crc != firmware_crc()) {
		fw_crc = 0;		// worked out again: one wrong read would close every tool until power-off
		if (h.fw_crc != firmware_crc())
			return APPS_OTHER_FW;
	}
	if (board.vocoder == NULL || board.vocoder->window == NULL)
		return APPS_NO_RAM;
	uint8_t *ram = board.vocoder->window(&size);
	if (ram == NULL)
		return APPS_NO_RAM;
	lent = true;
	if (!app_fits(&h, (uint32_t)(uintptr_t)ram, (uint32_t)size)) {
		give_back();
		return APPS_NO_RAM;
	}
	if (!rd(at, ram, h.len) || storage_crc32(0, ram, h.len) != h.crc) {
		give_back();
		return APPS_DAMAGED;
	}
	memset(ram + h.len, 0, h.mem - h.len);
	__sync_synchronize();
	want = (const app_ops_t *)(uintptr_t)h.ops;
	return APPS_OK;
}

void apps_tick(void)
{
	if (lent && want == NULL && cur == NULL)
		give_back();
}

void apps_close(void)
{
	want = NULL;
	radio_req_app_rx(0);
	__sync_synchronize();
	for (uint32_t n = 0; cur != NULL && n < RELEASE_WAIT_MS / 5u; n++)
		vTaskDelay(pdMS_TO_TICKS(5));
	apps_tick();
}

const app_ops_t *apps_ops(void) { return want; }

bool apps_must_close(void)
{
	return lent && board.vocoder->window_wanted();
}

void radio_app_release(void)
{
	if (cur != NULL)
		cur->release();
}

void radio_app_service(bool fm_rx)
{
	const app_ops_t *w = want;

	if (cur != NULL && cur != w) {
		cur->release();
		__sync_synchronize();
		cur = NULL;		// the UI may take its memory from here on
		return;
	}
	cur = w;
	if (w != NULL)
		w->service(fm_rx);
}

bool radio_app_streaming(void) { return cur != NULL && cur->streaming != NULL && cur->streaming(); }

bool radio_app_listening(void) { return cur != NULL && cur->listening(); }

static volatile uint32_t tuned_hz;

void radio_app_tuned(uint32_t hz) { tuned_hz = hz; }

uint32_t radio_app_hz(void) { return tuned_hz; }

bool radio_app_wanted(void) { return want != NULL; }
#endif
