// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus DMR baseband: the SCT3258 on the family's host port (boards/anytone_family/hpi_gpio.c), the shared
// driver (drivers/modem/sct, docs/spec/modem-sct.md). Receive only: no transmit fields, and the board refuses to
// transmit. The chip's boot block is the one the tree carries (drivers/modem/sct/sct3258_boot.c), as on the
// stock file at install; without it the radio receives but plays nothing, as all its audio goes through the baseband. The boot takes seconds and runs in modem_task, so the
// screen comes up first
#include <string.h>
#include "d878uv.h"
#include "app/rtos_static.h"
#include "config.h"
#if CONFIG_DMR	// the whole file
#include "../anytone_family/hpi_gpio.h"
#include "pins.h"
#include "mcu_io.h"
#include "modem/sct/sct_host.h"
#include "modem/sct/sct_dmr.h"
#include "modem/sct/sct_pkt.h"
#include "modem/sct/sct3258_boot.h"
#include "hal_time.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

#define MODEM_TASK_STACK	384	// words: the deepest chain make stack-check finds is about 1064 bytes (a scan start's
				// replay down to the host port); with its overhead and margin 1400, and room to grow
#define MODEM_TASK_PRIORITY	(configMAX_PRIORITIES - 2)
#define MODEM_POLL_MS		2
#define BOOT_TIMEOUT_MS		5000	// the chip answered about 5 s after the block on this radio (pin probe, session 11)
#define BOOT_POLL_MS		10
// CRC-32 (zlib) of the 2048-byte boot block every stock image holds (SHA-256 743515b9...): the slot holds it, not an
// erased page or something else

#ifndef D878UV_NO_MODEM
#define D878UV_NO_MODEM		0
#endif


// The voice set-up: the codec is a TLV320AIC3204, the vocoder AMBE+2. The levels are the family's factory defaults:
// this radio's calibration bytes for them aren't identified yet (docs/testing/d878uv-bringup.md)
#define VOICE_CODEC		1
#define VOICE_VOCODER		4
#define MIC_GAIN		0x20
static const sct_codec_write_t codec_writes[] = {
	{ 1, 0x12, 0x08 },
	{ 1, 0x13, 0x04 },
	{ 1, 0x3C, 0x14 },
	{ 1, 0x10, 0x14 },
	{ 1, 0x34, 0x80 },
	{ 0, 0x56, 0x80 | MIC_GAIN },
	{ 0, 0x58, MIC_GAIN },
	// The right channel's input: IN2R alone, the AT1846S's audio (the received 4FSK; the baseband's own set-up mixes
	// more in, and the speaker fed back into it, session 45). The microphone is the left channel's: IN1L (0x34) under
	// the AGC (0x56, 0x58), on while transmitting by the AT1846S's GPIO3 (rf_gpio.h; 2026-12-03)
	{ 1, 0x37, 0x10 },
	// ... and the negative input the common mode only: the microphone fed back through it in FM (session 47)
	{ 1, 0x39, 0x40 },
};
// The digital mode speaker and microphone gains (Q16.11, 2048 = 0 dB): factory defaults
static const uint8_t spk_gain[2] = { 0x05, 0x46 };
static const uint8_t mic_gain[2] = { 0x07, 0xD0 };

static const sct_field_t voice_fields[] = {
	{ SCT_F_DIGI_SPK_GAIN, sizeof(spk_gain), spk_gain },
	{ SCT_F_DIGI_MIC_GAIN, sizeof(mic_gain), mic_gain },
};

static const sct_voice_t voice = {
	.codec = VOICE_CODEC,
	.vocoder = VOICE_VOCODER,
	.fields = voice_fields,
	.field_count = sizeof(voice_fields) / sizeof(voice_fields[0]),
	.codec_writes = codec_writes,
	.codec_count = sizeof(codec_writes) / sizeof(codec_writes[0]),
};

// The DMR start's own fields: DMR_OFFSET (factory default), the squelch's fixed levels and the demodulator's auto
// calibration, as the family's other board sends them
static const uint8_t dmr_offset[8] = { 0x00, 0x82, 0x02, 0xD0, 0x02, 0xD0, 0x02, 0xD0 };
static const uint8_t sq_level[12] = { 0x00, 0x02, 0x00, 0x3C, 0x17, 0x70, 0x15, 0x7C, 0x17, 0x70, 0x15, 0x7C };
static const uint8_t demod_gain[2] = { 0x00, 0x00 };

static const sct_field_t start_fields[] = {
	{ SCT_F_DMR_OFFSET, sizeof(dmr_offset), dmr_offset },
	{ SCT_F_SQ_LEVEL, sizeof(sq_level), sq_level },
	{ SCT_F_DEMOD_GAIN, sizeof(demod_gain), demod_gain },
};

static const sct_host_t host = {
	.write = hpi_gpio_write,
	.read = hpi_gpio_read,
	.reset = hpi_gpio_reset,
	.delay_ms = hal_delay_ms,
	.now_ms = hal_millis,
	.boot = SCT_BOOT_BLOCK,
	.boot_block = sct3258_dmr_boot,
	.voice = &voice,
};

// The baseband's analog mode (FM through the baseband: the Packet Interface document's analog voice call, its 2.5.3):
// the radio asks for it (d878uv_modem_analog), the modem task sets it one field at a time without waiting (analog_step),
// so the radio task never waits on the chip. The field slot is shared with the debug link's field access (field_lock)
#define FIELD_WAIT_MS	200	// the manual's 40 ms for most fields, with room for a busy modem task
#define FIELD_TAKE_MS	4000	// the debug link's wait for the field slot: longer than the analog set-up's longest step
static volatile int8_t analog_want = -1;	// -1 nothing asked yet; 0 DMR; 1 FM
static int8_t analog_have = -1;			// -1 unknown (each boot)
static SemaphoreHandle_t field_lock;
static volatile bool boot_done;		// the boot has ended, either way (modem_task)
static volatile bool booted;		// false again while a restart boots the chip (modem_task)
static sct_boot_result_t boot_result = SCT_BOOT_SILENT;
static SemaphoreHandle_t lock;
static sct_rx_t rx;

static bool port_send(const uint8_t *buf, uint16_t len, void *ctx)
{
	(void)ctx;
	if (!booted) {
		return false;	// the chip restarts (modem_task): its bus belongs to the boot
	}
	return sct_host_send(&host, buf, len);
}

static bool port_ready(void *ctx)
{
	(void)ctx;
	while (!boot_done) {
		vTaskDelay(pdMS_TO_TICKS(BOOT_POLL_MS));
	}
	return booted;
}

static void port_lock(void *ctx)
{
	(void)ctx;
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreTakeRecursive(lock, portMAX_DELAY);
	}
}

static void port_unlock(void *ctx)
{
	(void)ctx;
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreGiveRecursive(lock);
	}
}

// DMR_CALL_OPTION and REPORT_FIELD as the family's other board: the chip's own squelch off, so the board's carrier
// reading (d878uv_modem_carrier) starts the sync search; four good CACH, two LC header repeats; every idle frame, CSBK,
// LC header and terminator reported. CARRIER_READY says ready with the phase reversed (D878UV_CR_READY, measured)
// Transmit: the modulator's gain and the modulation output's timing, the family's other board's measured values to start
// from (UHF 0x0C60, VHF 0x2475; MODOUT_CONFIG byte 0 the LOR/LOL delay), sent before each transmission
static const uint16_t mod_gain_default[2] = { 0x2475u, 0x0C60u };	// VHF, UHF
static uint8_t mod_gain[2];
static volatile uint16_t mod_gain_override;	// the bench's search (chip 10 reg 0), 0 = the default

void d878uv_mod_gain_set(uint16_t g)
{
	mod_gain_override = g;
}

uint16_t d878uv_mod_gain_get(void)
{
	return mod_gain_override != 0 ? mod_gain_override : mod_gain_default[d878uv_tx_uhf() ? 1 : 0];
}
static const uint8_t modout_config[5] = { 0xEB, 0x10, 0x00, 0x00, 0x00 };
static const sct_field_t tx_fields[] = {
	{ SCT_F_MOD_GAIN, sizeof(mod_gain), mod_gain },
	{ SCT_F_MODOUT_CONFIG, sizeof(modout_config), modout_config },
};

// The microphone (transmit plan Task 6): the shared set-up's left input (IN1L) under its AGC, switched on while
// transmitting by the AT1846S's GPIO3 (rf_gpio.h); normal builds write nothing to the codec around a transmission. The
// bench runner (D878UV_BENCH_STEPS, docs/testing/bench-runner.md) sends a step's codec writes at the start of each DMR
// transmission (the start is where the engine sends codec_tx): the list padded by repeating its last write
#if D878UV_BENCH_STEPS
#define BENCH_CODEC_MAX	12
static sct_codec_write_t bench_codec[BENCH_CODEC_MAX] = { { 1, 0x34, 0x80 } };
void d878uv_bench_codec(const sct_codec_write_t *w, uint8_t n)
{
	sct_codec_write_t last = { 1, 0x34, 0x80 };	// the shared set-up's left input: harmless when a step has none
	for (uint8_t i = 0; i < BENCH_CODEC_MAX; i++) {
		if (i < n) {
			last = w[i];
		}
		bench_codec[i] = last;
	}
}
#endif

static uint8_t port_tx_fields(const sct_field_t **fields, void *ctx)
{
	(void)ctx;
	uint16_t g = d878uv_mod_gain_get();
	mod_gain[0] = (uint8_t)(g >> 8);
	mod_gain[1] = (uint8_t)g;
	*fields = tx_fields;
	return sizeof(tx_fields) / sizeof(tx_fields[0]);
}

static const sct_dmr_port_t port = {
	.send = port_send,
	.call_option = { 0x01, 0x40, 0x42, 0x4F, 0x08 },
	.report_field = 0xFF,
	.rx_ready = D878UV_CR_READY,
	.rx_settle_ms = 14,
	.burst_edges = d878uv_burst_edges,
	.tx_fields = port_tx_fields,
#if D878UV_BENCH_STEPS
	.codec_tx = bench_codec,
	.codec_tx_count = BENCH_CODEC_MAX,
#endif
	.start_fields = start_fields,
	.start_count = sizeof(start_fields) / sizeof(start_fields[0]),
	.ready = port_ready,
	.lock = port_lock,
	.unlock = port_unlock,
};

static void on_packet(const uint8_t *pkt, uint16_t len, void *ctx)
{
	(void)ctx;
	sct_dmr_packet(pkt, len, hal_millis());
}

// The set-up's fields: FM the analog vocoder (16), analog process mode (128), work mode receive, carrier ready 1 (its
// "reversed phase" value doesn't apply in analog); DMR AMBE+2 (4) and layer 2 (2), the DMR engine's start sets the rest.
// The AnyTone's FM audio goes this way: the AT1846S's audio into the codec's IN2R, the baseband's analog processing
// (de-emphasis, its filters), the codec's HPL, PE0 (owner, 2026-12-02: voice; with the baseband idle, nothing)
typedef struct {
	uint8_t id, n;
	uint8_t d[12];
	uint16_t wait_ms;
	uint8_t type;		// the packet TYPE (0 control)
} analog_field_t;

static const analog_field_t analog_fm[] = {
	{ 0x10, 1, { 16 }, 3500, SCT_TYPE_CONTROL },		// VOCODER_SEL: up to 3 s to answer (modem-sct.md 2)
	{ 0x1A, 1, { 128 }, FIELD_WAIT_MS, SCT_TYPE_CONTROL },	// PROCESS_MODE
	{ 0x18, 3, { 0x01, 0x00, 0x00 }, FIELD_WAIT_MS, SCT_TYPE_CONTROL },	// WORK_MODE receive
	{ 0x19, 1, { 1 }, FIELD_WAIT_MS, SCT_TYPE_CONTROL },	// CARRIER_READY
};
static const analog_field_t analog_dmr[] = {
	{ 0x10, 1, { 4 }, 3500, SCT_TYPE_CONTROL },
	{ 0x1A, 1, { 2 }, FIELD_WAIT_MS, SCT_TYPE_CONTROL },
};
// FM transmit doesn't use the baseband on this radio: the AT1846S modulates from its own microphone input (rf_fm_tx.h).
// The baseband's documented analog transmit (the Packet Interface's 2.5.3.2, with every option it lists) took its
// fields and put nothing on the carrier, its own test tones neither (session 55)
// The analog set-up's record for the debug link (diag): per list switch, how far it got and how the last field ended
static struct {
	uint8_t list_id;	// the list last run: 0 DMR, 1 FM receive
	uint8_t done;		// fields answered in it
	int8_t last;		// the last field's end: 1 answered, 0 timed out, -1 refused
	uint8_t last_id;	// its ID
	uint16_t runs;
} arec;

#define ANALOG_RETRY_MS	500u
static struct {
	const analog_field_t *list;
	uint8_t count, i;
	int8_t target;
	bool busy;		// a field is out and field_lock held
	uint32_t at, next_ms;
} as;

static bool analog_begin(uint32_t now)
{
	const analog_field_t *f = &as.list[as.i];
	if (!sct_dmr_field_begin(f->type, f->id, f->d, f->n, false)) {
		return false;	// the engine has a packet of its own out: next pass
	}
	as.at = now;
	as.busy = true;
	return true;
}

static void analog_release(uint32_t now, bool done)
{
	as.busy = false;
	xSemaphoreGive(field_lock);
	if (done) {
		analog_have = as.target;
	} else {
		as.next_ms = now + ANALOG_RETRY_MS;
	}
}

static void analog_step(uint32_t now)
{
	if (!as.busy) {
		int8_t want = analog_want;
		if (want < 0 || want == analog_have || (int32_t)(now - as.next_ms) < 0 ||
		    xSemaphoreTake(field_lock, 0) != pdTRUE) {
			return;
		}
		as.target = want;
		arec.runs++;
		arec.done = 0;
		arec.list_id = (uint8_t)want;
		if (want == 1) {
			as.list = analog_fm;
			as.count = (uint8_t)(sizeof(analog_fm) / sizeof(analog_fm[0]));
		} else {
			as.list = analog_dmr;
			as.count = (uint8_t)(sizeof(analog_dmr) / sizeof(analog_dmr[0]));
		}
		as.i = 0;
		if (!analog_begin(now)) {
			analog_release(now, false);
		}
		return;
	}
	uint8_t got;
	int r = sct_dmr_field_poll(NULL, 0, &got);
	if (r == 0) {
		if (now - as.at >= as.list[as.i].wait_ms) {
			arec.last = 0;
			arec.last_id = as.list[as.i].id;
			sct_dmr_field_cancel();
			analog_release(now, false);
		}
		return;
	}
	arec.last = r < 0 ? -1 : 1;
	arec.last_id = as.list[as.i].id;
	if (r < 0) {
		analog_release(now, false);
		return;
	}
	arec.done++;
	if (++as.i >= as.count) {
		analog_release(now, true);
	} else if (!analog_begin(now)) {
		sct_dmr_field_cancel();
		analog_release(now, false);
	}
}

// The radio's mode: FM (on) puts the baseband in analog receive, DMR takes it back out. Doesn't wait
void d878uv_modem_analog(bool on)
{
	analog_want = on ? 1 : 0;
}

void d878uv_modem_analog_rec(uint8_t *have, uint8_t *list, uint8_t *done, int8_t *last, uint8_t *last_id, uint16_t *runs)
{
	*have = (uint8_t)analog_have;
	*list = arec.list_id;
	*done = arec.done;
	*last = arec.last;
	*last_id = arec.last_id;
	*runs = arec.runs;
}

static void modem_task(void *arg)
{
	(void)arg;
	boot_result = sct_host_boot(&host, &rx, BOOT_TIMEOUT_MS);
	booted = boot_result == SCT_BOOT_OK;
	boot_done = true;
	analog_have = -1;
	// After boot_done: the engine can hold the port's lock while it waits for the boot (port_ready), and the re-send
	// takes that lock (a deadlock at start-up, measured: the radio stopped on its start screen)
	d878uv_volume_resend();
	if (!booted) {
		sct_dmr_restarted(false, hal_millis());	// a fault of its own: restarted like a chip that went silent
	}
	for (;;) {
		// A chip that stopped answering, or whose boot failed, is reset and booted again (docs/spec/modem-sct.md 11)
		if (sct_dmr_restart_due(hal_millis())) {
			port_lock(NULL);
			booted = false;
			port_unlock(NULL);
			// The boot block's load is a tight bus loop for seconds: at this task's priority it would starve the
			// radio task, the screen and the debug link
			vTaskPrioritySet(NULL, tskIDLE_PRIORITY + 1);
			boot_result = sct_host_boot(&host, &rx, BOOT_TIMEOUT_MS);
			vTaskPrioritySet(NULL, MODEM_TASK_PRIORITY);
			booted = boot_result == SCT_BOOT_OK;
			if (as.busy) {
				analog_release(hal_millis(), false);
			}
			analog_have = -1;
			d878uv_volume_resend();
			sct_dmr_restarted(booted, hal_millis());
		}
		if (booted) {
			port_lock(NULL);
			sct_host_poll(&host, &rx, on_packet, NULL);
			port_unlock(NULL);
			sct_dmr_poll(hal_millis());
			analog_step(hal_millis());
		}
		vTaskDelay(pdMS_TO_TICKS(MODEM_POLL_MS));
	}
}

bool d878uv_modem_init(void)
{
	sct_dmr_init(&port);
#if D878UV_NO_MODEM
	// Bench build: the modem never powered, so the codec it sets up has no clock either (finding the speaker's tone)
	mcu_pin_out(PIN_SCT_ENABLE, false, false);
	boot_result = SCT_BOOT_NO_APP;
	boot_done = true;
	return false;
#endif
	lock = RTOS_RECURSIVE_MUTEX();
	field_lock = RTOS_MUTEX();
	RTOS_TASK(modem_task, "modem", MODEM_TASK_STACK, NULL, MODEM_TASK_PRIORITY, NULL);
	return true;
}

// The board's carrier reading for the chip's sync search (the radio's receiver, Task 7 of the bring-up)
void d878uv_modem_carrier(bool carrier)
{
	if (booted) {
		sct_dmr_carrier(carrier ? D878UV_CR_READY : 0);
	}
}

// A codec register write through the chip (bench work, the debug link's chip 6): false while it isn't running
bool d878uv_modem_codec_write(uint8_t page, uint8_t reg, uint8_t value)
{
	uint8_t p[SCT_CODEC_PKT_BYTES];
	const sct_codec_write_t w = { page, reg, value };

	if (!booted) {
		return false;
	}
	sct_pkt_codec(p, &w);
	port_lock(NULL);
	bool ok = port_send(p, sizeof(p), NULL);
	port_unlock(NULL);
	return ok;
}


// A baseband field for the debug link (chip 5, as on the family's other board): a write sends n bytes as the field, a
// query (n == 0) its ID alone. Returns the answer's bytes copied to out (at most cap), 0 for a plain ACK, -1: not
// booted, a wrong length, the engine's slot busy, refused or no answer in FIELD_WAIT_MS
int d878uv_modem_field_bytes(uint8_t type, uint8_t id, const uint8_t *data, uint8_t n, uint8_t *out, uint8_t cap)
{
	uint8_t got = 0;
	int res = -1;
	bool query = n == 0;
	int flen = sct_field_len(id);

	if (!booted || (!query && flen >= 0 && flen != n) || field_lock == NULL ||
	    xSemaphoreTake(field_lock, pdMS_TO_TICKS(FIELD_TAKE_MS)) != pdTRUE) {
		return -1;
	}
	// VOCODER_SEL takes up to 3 s to answer (modem-sct.md 2)
	int wait = type == 0x00u && id == 0x10u ? 3500 : FIELD_WAIT_MS;
	if (sct_dmr_field_begin(type, id, data, n, query)) {
		int t;
		for (t = 0; t < wait; t += 2) {
			int r = sct_dmr_field_poll(out, cap, &got);
			if (r != 0) {
				res = r < 0 ? -1 : got;
				break;
			}
			vTaskDelay(pdMS_TO_TICKS(2));
		}
		if (t >= wait) {
			sct_dmr_field_cancel();
		}
	}
	xSemaphoreGive(field_lock);
	return res;
}

// board.chip_reg's baseband fields: a field of up to 4 bytes, MSB first (as the family's other board)
bool d878uv_modem_field(uint8_t type, uint8_t id, uint32_t *val, bool write)
{
	int len = sct_field_len(id);
	uint8_t d[4];

	if (write) {
		if (len < 0 || len > 4 || (len < 4 && (*val >> (8 * len)) != 0)) {
			return false;
		}
		for (int i = 0; i < len; i++) {
			d[i] = (uint8_t)(*val >> (8 * (len - 1 - i)));
		}
		return d878uv_modem_field_bytes(type, id, d, (uint8_t)len, NULL, 0) == 0;
	}
	int r = d878uv_modem_field_bytes(type, id, NULL, 0, d, sizeof(d));
	if (r < 0) {
		return false;
	}
	*val = 0;
	for (int i = 0; i < r; i++) {
		*val = (*val << 8) | d[i];
	}
	return true;
}

const char *d878uv_modem_codec(void)
{
	return NULL;	// no boot slot to fill: the block is in the image
}

bool d878uv_modem_booting(void)
{
	return !boot_done;
}

uint8_t d878uv_modem_boot_result(void)
{
	return (uint8_t)boot_result;
}

#endif	// CONFIG_DMR
