// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 keys and knob (docs/testing/djmd5-bringup.md 4, 4.1). PTT, PF1 and PF2 have pins of their own, low
// when pressed. The keypad is a matrix: rows PE7-PE14 (the display's data lines) pulled low one at a time, sense lines
// PC5, PB1 and PB2 with pull-ups; PF3 takes PB2 to ground (keypad.h). The scan holds the display lock and leaves the
// rows as the display's outputs. The knob's lines PC8 and PC9 are sampled on every edge of either (EXTI 8 and 9)
#include "djmd5.h"
#include "config.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#include "ui/fmt.h"
#include "input/quadrature/quadrature.h"

#define ENC_LINES	((1u << 8) | (1u << 9))	// EXTI 8 and 9: PC8, PC9
#define ROW_SETTLE_US	30u			// a row pulled low to its sense lines (the probe's scan used the same)
#define ROW_MASK	((uint16_t)(0xFFu << KEY_ROW_SHIFT))

static quad_dec_t enc;
static int32_t enc_taken;

// The lines given to the decoder as (B, A): clockwise is "forward" (hal_input.h). Measured: as (A, B) clockwise counted
// -3 for three detents and anticlockwise +3, with no illegal step
static uint8_t enc_ab(void)
{
	return QUAD_AB(mcu_pin_read(PIN_ENC_B), mcu_pin_read(PIN_ENC_A));
}

void MCU_EXTI9_5_HANDLER(void)
{
	mcu_exti_clear(ENC_LINES);
	quad_sample(&enc, enc_ab());
}

static void init(void)
{
	// Pulled the way the key is not: the board pulls this line down and the key takes it high (djmd5.h), so a
	// connection that comes apart reads released rather than keying the radio
	mcu_pin_in(PIN_PTT, DJMD5_PTT_ACTIVE_HIGH ? MCU_PULL_DOWN : MCU_PULL_UP);
	mcu_pin_in(PIN_P1, MCU_PULL_UP);
	mcu_pin_in(PIN_P2, MCU_PULL_UP);
	mcu_pin_in(PIN_KEY_SENSE0, MCU_PULL_UP);
	mcu_pin_in(PIN_KEY_SENSE1, MCU_PULL_UP);
	mcu_pin_in(PIN_KEY_SENSE2, MCU_PULL_UP);
	mcu_pin_in(PIN_ENC_A, MCU_PULL_UP);
	mcu_pin_in(PIN_ENC_B, MCU_PULL_UP);
	// Two steps per detent, resting where the lines are equal (measured: each detent moves both lines)
	quad_init(&enc, 2, QUAD_REST_EQUAL, enc_ab());
	mcu_exti_route(GPIOC, 8);
	mcu_exti_route(GPIOC, 9);
	mcu_exti_both_edges(ENC_LINES);
	mcu_exti_clear(ENC_LINES);
	mcu_exti_enable(ENC_LINES);
	NVIC_SetPriority(MCU_EXTI9_5_IRQn, 6);
	NVIC_EnableIRQ(MCU_EXTI9_5_IRQn);
}

static uint8_t sense_low(void)
{
	return (uint8_t)((mcu_pin_read(PIN_KEY_SENSE0) ? 0 : 1u) | (mcu_pin_read(PIN_KEY_SENSE1) ? 0 : 2u) |
			 (mcu_pin_read(PIN_KEY_SENSE2) ? 0 : 4u));
}

// The matrix, with the display's bus parked: rows open drain and released (an open-drain row only pulls low, so two
// keys on one sense line never short a high row to a low one), one pulled low at a time, then the rows back to the
// display's push-pull outputs. The panel ignores its data lines while its chip select is high
static uint8_t last_low[KEYPAD_ROWS];	// the last scan's sense lines, for the diagnostics page
static bool last_pb2_idle;
static uint8_t last_direct;		// PTT, P1, P2 as bits 0, 1, 2, set = held
static bool ptt_armed;			// the PTT line has read released at least once since start-up
#if CONFIG_KEY_PROBE
static uint8_t ptt_states;		// bring-up: PTT read low with the rows low (1), released high (2), floating (4)
#endif

// The last scan's raw lines, so the keypad map can be read off the radio: which sense line closed on which row for
// each printed key (keypad.h). The direct keys are the three the matrix doesn't reach
void djmd5_keys_raw(uint8_t low[KEYPAD_ROWS], bool *pb2_idle, uint8_t *direct)
{
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		low[r] = last_low[r];
	}
	*pb2_idle = last_pb2_idle;
	*direct = last_direct;
}

static uint32_t scan_matrix(void)
{
	uint8_t low[KEYPAD_ROWS];

	djmd5_display_lock();
	mcu_pin_out(KEY_ROW_PORT, ROW_MASK, true, true);
	hal_delay_us(ROW_SETTLE_US);
	bool pb2_idle = !mcu_pin_read(PIN_KEY_SENSE2);
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		uint16_t row = (uint16_t)(1u << (KEY_ROW_SHIFT + r));
		mcu_port_put(KEY_ROW_PORT, 0, row);
		hal_delay_us(ROW_SETTLE_US);
		low[r] = sense_low();
		mcu_port_put(KEY_ROW_PORT, row, 0);
	}
	// The keys that have a line of their own but cross the matrix as well (the 868 page has PA10, the PTT's line,
	// among the keypad's sense inputs) read the button only while the line they cross is low, so they are read
	// here, with every row pulled low together, and inside the scan. Reading them after it, as this board did at
	// first, reads them against whatever byte the display last left on the rows, which it owns between scans: that
	// left PTT stuck on through a transmission, and reading them with the rows released high inverted it
	mcu_port_put(KEY_ROW_PORT, 0, ROW_MASK);
	hal_delay_us(ROW_SETTLE_US);
#if CONFIG_KEY_PROBE
	// Bring-up: the PTT line read against each state the drive lines can be in, so what the line is tied to can be
	// told apart from how it is read. Low here, then released high, then the rows left floating
	ptt_states = mcu_pin_read(PIN_PTT) ? 0 : 1u;
	mcu_pin_out(KEY_ROW_PORT, ROW_MASK, true, true);
	hal_delay_us(ROW_SETTLE_US);
	ptt_states |= mcu_pin_read(PIN_PTT) ? 0 : 2u;
	mcu_pin_in(KEY_ROW_PORT, ROW_MASK, MCU_PULL_NONE);
	hal_delay_us(ROW_SETTLE_US);
	ptt_states |= mcu_pin_read(PIN_PTT) ? 0 : 4u;
	mcu_pin_out(KEY_ROW_PORT, ROW_MASK, true, true);
	mcu_port_put(KEY_ROW_PORT, 0, ROW_MASK);
	hal_delay_us(ROW_SETTLE_US);
#endif
	bool ptt = mcu_pin_read(PIN_PTT) == (DJMD5_PTT_ACTIVE_HIGH != 0);
	// A press is a fall from released, never a level found at start-up (docs/spec/gotchas.md 16.3). Until the line
	// has read released once, it keys nothing: a polarity read the wrong way round, or a line held by something
	// else, then leaves the radio silent instead of transmitting from the moment it is switched on
	if (!ptt) {
		ptt_armed = true;
	}
	last_direct = (uint8_t)(((ptt && ptt_armed) ? 1u : 0) | (mcu_pin_read(PIN_P1) ? 0 : 2u) |
				(mcu_pin_read(PIN_P2) ? 0 : 4u));
	mcu_pin_out(KEY_ROW_PORT, ROW_MASK, false, false);
	djmd5_display_unlock();
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		last_low[r] = low[r];
	}
	last_pb2_idle = pb2_idle;
	return keypad_decode(low, pb2_idle);
}

#if CONFIG_KEY_PROBE
// Bring-up: the last scan's lines as "r0:m r1:m ... |2 d", m the sense bitmask ("-" for none), |2 the idle reading
// of the grounded sense line and d the direct keys (bits 0, 1, 2 = PTT, PF1, PF2)
static const char *raw_line(void)
{
	static char s[64];
	sbuf_t b;

	sb_init(&b, s, sizeof s);
	for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
		sb_u32(&b, r, 1);
		sb_chr(&b, ':');
		if (last_low[r] == 0) {
			sb_chr(&b, '-');
		} else {
			sb_u32(&b, last_low[r], 1);
		}
		sb_chr(&b, ' ');
	}
	sb_chr(&b, '|');
	sb_u32(&b, last_pb2_idle ? 1u : 0u, 1);
	sb_chr(&b, ' ');
	sb_u32(&b, last_direct, 1);
	sb_str(&b, " ptt");
	sb_u32(&b, ptt_states, 1);
	return s;
}
#endif

static uint32_t scan(void)
{
	// scan_matrix reads the direct keys too, while the rows are released: see there for why it has to be then
	uint32_t m = scan_matrix();
	if (last_direct & 1u) {
		m |= 1u << KEY_PTT;
	}
	if (last_direct & 2u) {
		m |= 1u << KEY_P1;
	}
	if (last_direct & 4u) {
		m |= 1u << KEY_P2;
	}
	return m;
}

static int8_t encoder(void)
{
	int32_t d = quad_take(&enc, &enc_taken);
	return (int8_t)(d > INT8_MAX ? INT8_MAX : d < INT8_MIN ? INT8_MIN : d);
}

static void encoder_stats(hal_encoder_stats_t *st)
{
	st->detents = enc.detents;
	st->transitions = enc.transitions;
	st->illegal = enc.illegal;
	st->reversals = enc.reversals;
	st->steps_per_detent = enc.steps;
}

const hal_input_t djmd5_input = {
	.init = init,
	.scan = scan,
#if CONFIG_KEY_PROBE
	.raw_line = raw_line,
#endif
	.encoder = encoder,
	.encoder_stats = encoder_stats,
};
