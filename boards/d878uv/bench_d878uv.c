// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus bench builds only (D878UV_BENCH_STEPS=1): the operator-paced step runner (docs/testing/bench-runner.md).
// The USB cable in the accessory jack switches the speaker and the internal microphone out, so the operator works with
// it unplugged: the screen shows the step, what it sets and what to do; the key above PTT moves on (a long press repeats
// the step), the key below marks "heard it"; the PTT keys the radio in a PTT step. The radio records every key, the
// marks and the RF chip's audio levels for the debug link afterwards (diag). Started by the debug link (chip 7, any
// write) once the radio is set up. The task holds the display's lock for good, which also stops the keypad scan, so the
// PTT goes to the radio from here (the transmit guard's limits as for any key). Power off, or restart over the debug
// link, to end it. An install ends it too: the stub entry holds the frame (gfx_hold) and needs the screen for its
// banner, so the run lets go of the PTT, puts its step back and gives the lock up (a debug link screen capture holds
// the frame the same way and ends a run as well). The step logic is bench_steps.h, a
// run's steps the table below
#include "config.h"

#if D878UV_BENCH_STEPS && CONFIG_DMR

#include "d878uv.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#include "FreeRTOS.h"
#include "task.h"
#include "bench_steps.h"
#include "radio/radio.h"
#include "ui/gfx.h"

#define POLL_MS		20u
#define LONG_MS		800u

#define BLACK		0x0000u
#define WHITE		0xFFFFu
#define YELLOW		0xFFE0u
#define GREEN		0x07E0u
#define CYAN		0x07FFu

// ---- A step: what it sets -------------------------------------------------------------------------------------------
// The name is what the operator reads: say what to do ("- TALK", "- NO TALK"). Codec writes go out when the step starts
// and again at each DMR key's start (the baseband's codec_tx); AT1846S writes are made as each key starts, DMR or FM,
// and put back after it; the PA drive holds from the step on; the MCU line is driven for the step and put back after.
// Nothing else is undone between steps: restart the radio after a run
#define STEP_CODEC_MAX	8u
#define STEP_RF_MAX	4u
typedef struct {
	const char *name;
	uint8_t kind;			// BENCH_PTT: the operator keys; BENCH_LISTEN: only listens
	uint16_t dac;			// the PA drive (0: as set over the debug link, chip 9)
	uint8_t power;			// the power level from this step on, 1 Low .. 4 Turbo (0: as set)
	uint8_t nc;
	sct_codec_write_t codec[STEP_CODEC_MAX];	// page, register, value
	uint8_t nr;
	uint8_t rf_reg[STEP_RF_MAX];
	uint16_t rf_val[STEP_RF_MAX];
	uint8_t port;			// an MCU line (0 PA .. 4 PE), 0xFF: none
	uint8_t pin;
	uint8_t level;
} step_t;

// ---- The run: the calibrated power levels (the transmit plan's Task 8) ----------------------------------------------------
// A power-level build (D878UV_TX_FULL_POWER=1, the bench override at 0): each key at the calibration's drive for its
// level, measured on a receiver's S-meter. Low last again, to show the reading came back. The FM check of session 55
// (the AT1846S's internal tone, then the voice) is in docs/testing/bench-runner.md
static const step_t table[] = {
	{ .name = "LOW - PTT 2 S", .kind = BENCH_PTT, .power = 1, .port = 0xFF },
	{ .name = "MID - PTT 2 S", .kind = BENCH_PTT, .power = 2, .port = 0xFF },
	{ .name = "HIGH - PTT 2 S", .kind = BENCH_PTT, .power = 3, .port = 0xFF },
	{ .name = "TURBO - PTT 2 S", .kind = BENCH_PTT, .power = 4, .port = 0xFF },
	{ .name = "LOW AGAIN - PTT 2 S", .kind = BENCH_PTT, .power = 1, .port = 0xFF },
};
#define N_STEPS		((uint16_t)(sizeof(table) / sizeof(table[0])))

static uint8_t kinds[N_STEPS];
static gd32_gpio_t *const ports[5] = { GPIOA, GPIOB, GPIOC, GPIOD, GPIOE };
static uint32_t saved_ctl, saved_octl;	// the step's MCU line as it was
static volatile uint8_t started;
static bench_t b;

// ---- The records, for the debug link afterwards ---------------------------------------------------------------------
// Every key's step and start (uptime, s); the steps marked "heard it"; per step, the AT1846S's mic level (0x1A[7:0]) and
// TX path level (0x1A[15:8]) while transmitting, 0.5 dB units (both rest near 14 and 0 in receive); the first key's
// mic levels, one a poll
#define LOG_MAX		400u
#define LEVEL_STEPS	16u
#define TRACE_MAX	200u
static struct {
	uint16_t step;
	uint16_t sec;
} keylog[LOG_MAX];
static uint16_t n_keys;
static uint8_t markbits[(N_STEPS + 7u) / 8u];
static uint8_t mic_min[LEVEL_STEPS], mic_max[LEVEL_STEPS], txd_min[LEVEL_STEPS], txd_max[LEVEL_STEPS];
static uint16_t pa[LEVEL_STEPS];	// the PA drive the step's last key used
static uint8_t trace[TRACE_MAX];
static uint16_t trace_n;

static void apply(uint16_t i)
{
	const step_t *s = &table[i];
	for (uint8_t k = 0; k < s->nc; k++) {
		(void)d878uv_modem_codec_write(s->codec[k].page, s->codec[k].reg, s->codec[k].value);
	}
	d878uv_bench_codec(s->codec, s->nc);
	d878uv_bench_rf_writes(s->rf_reg, s->rf_val, s->nr);
	if (s->dac != 0u) {
		d878uv_bench_dac(s->dac);
	}
	if (s->power != 0u) {
		radio_view_t v;
		radio_get_view(&v);
		int d = (int)(s->power - 1u) - (int)v.power;
		if (d != 0) {
			radio_req_power((int8_t)d);	// one step of the exact difference: never through the wrap
		}
	}
	if (s->port != 0xFFu) {
		gd32_gpio_t *g = ports[s->port];
		volatile uint32_t *c = s->pin < 8u ? &g->CTL0 : &g->CTL1;
		saved_ctl = *c;
		saved_octl = g->OCTL;
		mcu_pin_out(g, (uint16_t)(1u << s->pin), s->level != 0u, false);
	}
}

static void undo(uint16_t i)
{
	const step_t *s = &table[i];
	if (s->port != 0xFFu) {
		gd32_gpio_t *g = ports[s->port];
		uint16_t m = (uint16_t)(1u << s->pin);
		volatile uint32_t *c = s->pin < 8u ? &g->CTL0 : &g->CTL1;
		uint32_t sh = (s->pin & 7u) * 4u;
		g->OCTL = (g->OCTL & ~(uint32_t)m) | (saved_octl & m);
		*c = (*c & ~(0xFu << sh)) | (saved_ctl & (0xFu << sh));
	}
	d878uv_bench_rf_writes(NULL, NULL, 0);
	d878uv_bench_codec(NULL, 0);
}

// The AT1846S's levels while a key is held (polled from this task, as the debug link reads it)
static void record_levels(void)
{
	uint32_t v = 0;
	if (!d878uv_chip_reg(0, 0, 0x1A, &v, false)) {
		return;
	}
	uint8_t m = (uint8_t)(v & 0xFFu), t = (uint8_t)((v >> 8) & 0xFFu);
	if (m <= 20u) {
		return;		// not transmitting yet, or already back in receive
	}
	if (b.step < LEVEL_STEPS) {
		uint8_t i = (uint8_t)b.step;
		pa[i] = d878uv_tx_last_drive();
		mic_min[i] = mic_min[i] == 0u || m < mic_min[i] ? m : mic_min[i];
		mic_max[i] = m > mic_max[i] ? m : mic_max[i];
		txd_min[i] = txd_min[i] == 0u || t < txd_min[i] ? t : txd_min[i];
		txd_max[i] = t > txd_max[i] ? t : txd_max[i];
	}
	if (trace_n < TRACE_MAX) {
		trace[trace_n++] = m;
	}
}

// ---- The screen: a 5x7 font, scaled ---------------------------------------------------------------------------------

static const uint8_t font[][5] = {
	{ 0x00, 0x00, 0x00, 0x00, 0x00 },	// ' '
	{ 0x3E, 0x51, 0x49, 0x45, 0x3E }, { 0x00, 0x42, 0x7F, 0x40, 0x00 }, { 0x42, 0x61, 0x51, 0x49, 0x46 },
	{ 0x21, 0x41, 0x45, 0x4B, 0x31 }, { 0x18, 0x14, 0x12, 0x7F, 0x10 }, { 0x27, 0x45, 0x45, 0x45, 0x39 },
	{ 0x3C, 0x4A, 0x49, 0x49, 0x30 }, { 0x01, 0x71, 0x09, 0x05, 0x03 }, { 0x36, 0x49, 0x49, 0x49, 0x36 },
	{ 0x06, 0x49, 0x49, 0x29, 0x1E },	// '0'-'9'
	{ 0x7E, 0x11, 0x11, 0x11, 0x7E }, { 0x7F, 0x49, 0x49, 0x49, 0x36 }, { 0x3E, 0x41, 0x41, 0x41, 0x22 },
	{ 0x7F, 0x41, 0x41, 0x22, 0x1C }, { 0x7F, 0x49, 0x49, 0x49, 0x41 }, { 0x7F, 0x09, 0x09, 0x09, 0x01 },
	{ 0x3E, 0x41, 0x49, 0x49, 0x7A }, { 0x7F, 0x08, 0x08, 0x08, 0x7F }, { 0x00, 0x41, 0x7F, 0x41, 0x00 },
	{ 0x20, 0x40, 0x41, 0x3F, 0x01 }, { 0x7F, 0x08, 0x14, 0x22, 0x41 }, { 0x7F, 0x40, 0x40, 0x40, 0x40 },
	{ 0x7F, 0x02, 0x0C, 0x02, 0x7F }, { 0x7F, 0x04, 0x08, 0x10, 0x7F }, { 0x3E, 0x41, 0x41, 0x41, 0x3E },
	{ 0x7F, 0x09, 0x09, 0x09, 0x06 }, { 0x3E, 0x41, 0x51, 0x21, 0x5E }, { 0x7F, 0x09, 0x19, 0x29, 0x46 },
	{ 0x46, 0x49, 0x49, 0x49, 0x31 }, { 0x01, 0x01, 0x7F, 0x01, 0x01 }, { 0x3F, 0x40, 0x40, 0x40, 0x3F },
	{ 0x1F, 0x20, 0x40, 0x20, 0x1F }, { 0x3F, 0x40, 0x38, 0x40, 0x3F }, { 0x63, 0x14, 0x08, 0x14, 0x63 },
	{ 0x07, 0x08, 0x70, 0x08, 0x07 }, { 0x61, 0x51, 0x49, 0x45, 0x43 },	// 'A'-'Z'
	{ 0x00, 0x60, 0x60, 0x00, 0x00 },	// '.'
	{ 0x00, 0x36, 0x36, 0x00, 0x00 },	// ':'
	{ 0x08, 0x08, 0x08, 0x08, 0x08 },	// '-'
	{ 0x20, 0x10, 0x08, 0x04, 0x02 },	// '/'
	{ 0x02, 0x01, 0x51, 0x09, 0x06 },	// '?'
	{ 0x00, 0x00, 0x5F, 0x00, 0x00 },	// '!'
};

static uint8_t glyph(char c)
{
	if (c >= '0' && c <= '9') {
		return (uint8_t)(1 + c - '0');
	}
	if (c >= 'a' && c <= 'z') {
		c = (char)(c - 'a' + 'A');
	}
	if (c >= 'A' && c <= 'Z') {
		return (uint8_t)(11 + c - 'A');
	}
	switch (c) {
	case '.': return 37;
	case ':': return 38;
	case '-': return 39;
	case '/': return 40;
	case '?': return 41;
	case '!': return 42;
	default: return 0;
	}
}

// Text from (x, y), scale s, wrapping at the screen's edge and at '\n'
static void text(uint16_t x, uint16_t y, uint8_t s, uint16_t color, const char *str)
{
	uint16_t cx = x;
	for (; *str; str++) {
		if (*str == '\n' || cx + 5u * s > 160u) {
			cx = x;
			y = (uint16_t)(y + 9u * s);
			if (*str == '\n') {
				continue;
			}
		}
		const uint8_t *g = font[glyph(*str)];
		for (uint8_t col = 0; col < 5u; col++) {
			for (uint8_t row = 0; row < 7u; row++) {
				if (g[col] & (1u << row)) {
					uint16_t px = (uint16_t)(cx + col * s), py = (uint16_t)(y + row * s);
					d878uv_display_fill(px, py, (uint16_t)(px + s), (uint16_t)(py + s), color);
				}
			}
		}
		cx = (uint16_t)(cx + 6u * s);
	}
}

static void num(char *p, uint32_t v)
{
	char t[5];
	int n = 0;
	do {
		t[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && n < 4);
	while (n) {
		*p++ = t[--n];
	}
	*p = '\0';
}

static const char *instruction(void)
{
	switch (b.phase) {
	case BP_PICK_KEY: return "PRESS THE KEY\nABOVE PTT";
	case BP_LISTEN: return "LISTEN\nLOWER = HEARD IT\nTOP = NEXT";
	case BP_KEY: return "PTT AS ABOVE\nLOWER = HEARD IT\nTOP = NEXT";
	case BP_RECORD: return "PLAY TONE NOW\nPRESS NEXT TO STOP";
	case BP_PLAYBACK: return "STOP TONE\nPLAYING BACK...";
	case BP_PLAY_DONE: return "PLAY DONE\nPRESS NEXT";
	default: return "ALL DONE\nPLUG IN USB";
	}
}

static void draw(bool marked)
{
	char head[16];
	d878uv_display_fill(0, 0, 160, 128, BLACK);
	if (b.phase == BP_PICK_KEY) {
		text(4, 4, 3, CYAN, "BENCH");
	} else if (b.phase == BP_DONE) {
		text(4, 4, 3, GREEN, "DONE");
	} else {
		num(head, b.step + 1u);
		char *p = head;
		while (*p) {
			p++;
		}
		*p++ = '/';
		num(p, N_STEPS);
		text(4, 4, 3, marked ? GREEN : WHITE, head);
		text(4, 34, 2, CYAN, table[b.step].name);
	}
	text(4, 70, 2, YELLOW, instruction());
	if (b.phase != BP_PICK_KEY && b.phase != BP_DONE && marked) {
		text(4, 118, 1, GREEN, "MARKED: HEARD IT");
	}
}

// ---- The keys and the task ------------------------------------------------------------------------------------------

static uint8_t keys_down(void)
{
	return (uint8_t)((mcu_pin_read(PIN_PF1) ? 0u : 1u) | (mcu_pin_read(PIN_PF2) ? 0u : 2u));
}

static void act(uint8_t a)
{
	if (a & BA_UNDO) {
		undo(b.undo_step);
	}
	if (a & BA_APPLY) {
		apply(b.step);
	}
	// BA_REC, BA_PLAY, BA_PLAY_STOP: record-and-play steps aren't written on this board (no table uses them)
}

static void bench_task(void *arg)
{
	(void)arg;
	while (!started) {
		vTaskDelay(pdMS_TO_TICKS(200));
	}
	for (uint16_t i = 0; i < N_STEPS; i++) {
		kinds[i] = table[i].kind;
	}
	bench_init(&b, kinds, N_STEPS);
	d878uv_display_lock();	// held for good: the screen is the bench's, and the keypad scan (and its PTT) stop
	draw(false);
	uint8_t held = 0;
	uint32_t down_ms = 0;
	bool ptt = false;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(POLL_MS));
		if (gfx_held(hal_millis())) {
			break;			// an install wants the screen
		}
		// The PTT to the radio from here, only in a PTT step
		bool p = !mcu_pin_read(PIN_PTT) && b.phase == BP_KEY;
		if (p != ptt) {
			ptt = p;
			radio_req_ptt(p);
			if (p && n_keys < LOG_MAX) {
				keylog[n_keys].step = b.step;
				keylog[n_keys].sec = (uint16_t)(hal_millis() / 1000u);
				n_keys++;
			}
		}
		if (ptt) {
			record_levels();
		}
		uint8_t k = keys_down();
		if (held == 0u && (k == 1u || k == 2u)) {
			held = k;
			down_ms = hal_millis();
		} else if (held != 0u && (k & held) == 0u) {
			bool long_press = hal_millis() - down_ms >= LONG_MS;
			uint8_t a = bench_key(&b, held == 1u ? 1u : 2u, long_press);
			if (a & BA_MARK) {
				markbits[b.step / 8u] |= (uint8_t)(1u << (b.step % 8u));
			}
			act(a);
			draw((markbits[b.step / 8u] >> (b.step % 8u)) & 1u);
			held = 0;
		}
	}
	if (ptt) {
		radio_req_ptt(false);
	}
	act(bench_yield(&b));
	d878uv_display_unlock();
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(1000));	// the results stay for diag
	}
}

void d878uv_bench_start(void)
{
	started = 1;
}

void d878uv_bench_state(uint16_t *step, uint8_t *phase, uint16_t *keys)
{
	*step = b.step;
	*phase = (uint8_t)b.phase;
	*keys = n_keys;
}

static void put_u(char **p, char *end, uint32_t v)
{
	char t[6];
	int n = 0;
	do {
		t[n++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && n < 5);
	while (n && *p < end) {
		*(*p)++ = t[--n];
	}
}

static void put_s(char **p, char *end, const char *s)
{
	while (*s && *p < end) {
		*(*p)++ = *s++;
	}
}

// Diag lines: the marked steps (1-based); the key log, 5 keys a line as step@uptime-seconds; each step's levels in
// transmit as "levels <step>: mic <min>-<max> tx <min>-<max> pa <drive>"; the first key's mic level trace, 12 readings a line
bool d878uv_bench_line(uint8_t k, char *buf, uint8_t len)
{
	char *p = buf, *end = buf + len - 8;
	uint16_t key_lines = (uint16_t)((n_keys + 4u) / 5u);
	uint16_t level_lines = N_STEPS < LEVEL_STEPS ? N_STEPS : LEVEL_STEPS;
	if (k == 0u) {
		put_s(&p, end, "bench marks:");
		for (uint16_t i = 0; i < N_STEPS && p < end; i++) {
			if ((markbits[i / 8u] >> (i % 8u)) & 1u) {
				*p++ = ' ';
				put_u(&p, end, i + 1u);
			}
		}
	} else if (k - 1u < key_lines) {
		uint16_t first = (uint16_t)((k - 1u) * 5u);
		put_s(&p, end, "bench keys:");
		for (uint16_t i = first; i < n_keys && i < first + 5u; i++) {
			*p++ = ' ';
			put_u(&p, end, keylog[i].step + 1u);
			*p++ = '@';
			put_u(&p, end, keylog[i].sec);
		}
	} else if (k - 1u - key_lines < level_lines) {
		uint8_t i = (uint8_t)(k - 1u - key_lines);
		put_s(&p, end, "levels ");
		put_u(&p, end, i + 1u);
		put_s(&p, end, ": mic ");
		put_u(&p, end, mic_min[i]);
		*p++ = '-';
		put_u(&p, end, mic_max[i]);
		put_s(&p, end, " tx ");
		put_u(&p, end, txd_min[i]);
		*p++ = '-';
		put_u(&p, end, txd_max[i]);
		put_s(&p, end, " pa ");
		put_u(&p, end, pa[i]);
	} else {
		uint16_t t0 = (uint16_t)((k - 1u - key_lines - level_lines) * 12u);
		if (t0 >= trace_n) {
			return false;
		}
		put_s(&p, end, "trace:");
		for (uint16_t i = t0; i < trace_n && i < t0 + 12u; i++) {
			*p++ = ' ';
			put_u(&p, end, trace[i]);
		}
	}
	*p = '\0';
	return true;
}

void d878uv_bench_init(void)
{
	xTaskCreate(bench_task, "bench", 320, NULL, tskIDLE_PRIORITY + 2, NULL);
}

#endif
