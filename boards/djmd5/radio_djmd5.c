// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 radio: the AT1846S on its 3-wire bus (PB5 enable, PB3 clock, PB4 data; measured), through the
// shared driver (drivers/rf/at1846s) and its rfbus adapter. Receive only: tx() refuses, and every band is receive only
// (board.c). PA7 high turns the speaker amplifier on (measured). The RSSI scale
// is another AT1846S board's field calibration until this radio's is measured
#include "djmd5.h"
#include "config.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#include "ui/fmt.h"	// str_copy, for the bench values' names
#include "rf/rfbus/rfbus.h"
#include "rf/at1846s/at1846s.h"
#include "rf/at1846s/at1846s_rfbus.h"
#include "rxtune.h"
#include "volume.h"
#include "carrier.h"
#include "txguard.h"
#include "../anytone_family/pa_gate.h"
#include "rf_gpio.h"
#include "rf_fm_tx.h"
#include "radio/ref_trim.h"
#if CONFIG_DMR
#include "modem/sct/sct_dmr.h"
#endif

// ---- the 3-wire bus

static void bus_cs(bool level)
{
	mcu_pin_write(PIN_RF_SEN, level);
}

static void bus_clk(bool level)
{
	mcu_pin_write(PIN_RF_SCLK, level);
}

static void bus_data_out(bool level)
{
	mcu_pin_out(PIN_RF_SDIO, level, false);
}

static void bus_data_release(void)
{
	mcu_pin_in(PIN_RF_SDIO, MCU_PULL_NONE);
}

static bool bus_data_in(void)
{
	return mcu_pin_read(PIN_RF_SDIO);
}

// Each register frame with interrupts masked: the radio task and the debug link's task both use the bus, and a task
// switch inside a frame corrupted the other's read (measured: 1 read in 400 of 0x30 came back 0xFFFF)
static uint32_t bus_crit_enter(void)
{
	uint32_t primask = __get_PRIMASK();
	__disable_irq();
	return primask;
}

static void bus_crit_exit(uint32_t saved)
{
	__set_PRIMASK(saved);
}

static const rfbus_3w_pins_t pins = {
	.cs = bus_cs,
	.clk = bus_clk,
	.data_out = bus_data_out,
	.data_release = bus_data_release,
	.data_in = bus_data_in,
	.delay_us = hal_delay_us,
	.crit_enter = bus_crit_enter,
	.crit_exit = bus_crit_exit,
	.delay_ms = hal_delay_ms,
	.fast = false,		// not checked at speed on this radio
};

static rfbus_3w_t bus3w;
static at1846s_bus_t chip_bus;
static at1846s_t rf;
static bool rf_ok;
static radio_mode_t mode;
#if DJMD5_BENCH_STEPS
// The bench runner's AT1846S writes (bench_djmd5.c, docs/testing/bench-runner.md): made as each key starts, DMR or FM,
// after the board's own transmit words; each register put back as read at the key's end
#define BENCH_RFW_MAX	4u
static struct {
	uint8_t reg;
	uint16_t val, saved;
} bench_rfw[BENCH_RFW_MAX];
static uint8_t bench_rfw_n, bench_rfw_on;
void djmd5_bench_rf_writes(const uint8_t *regs, const uint16_t *vals, uint8_t n)
{
	bench_rfw_n = n > BENCH_RFW_MAX ? BENCH_RFW_MAX : n;
	for (uint8_t i = 0; i < bench_rfw_n; i++) {
		bench_rfw[i].reg = regs[i];
		bench_rfw[i].val = vals[i];
	}
}

static void bench_rf_key(void)
{
	for (uint8_t i = 0; i < bench_rfw_n; i++) {
		(void)at1846s_read(&rf, 0, bench_rfw[i].reg, &bench_rfw[i].saved);
		(void)at1846s_write_force(&rf, 0, bench_rfw[i].reg, bench_rfw[i].val);
	}
	bench_rfw_on = bench_rfw_n;
}

static void bench_rf_unkey(void)
{
	while (bench_rfw_on != 0u) {	// in reverse: a register written twice ends as it was
		bench_rfw_on--;
		(void)at1846s_write_force(&rf, 0, bench_rfw[bench_rfw_on].reg, bench_rfw[bench_rfw_on].saved);
	}
}
#endif
static uint32_t rx_hz;		// the receive frequency rx() last tuned (tx_off returns to it)
static uint32_t tx_hz;		// the frequency of the last key-up

// The reference trim (hal_radio_t.ref_trim, radio-features.md 6.1): no reference control is known (PA5 is a switch,
// not a trim: bring-up session 58), so the AT1846S is programmed at f x (1 + trim), receive and transmit. The trim is
// the user's Freq trim only. The calibration's own trim word (caldj_t.ref_trim) drives a DAC not yet identified, and
// the value at 0x099 once taken for a correction in Hz is the baseband's speaker gain (upstream issue #391)
static volatile int16_t trim_ppb;

static uint32_t synth_hz(uint32_t hz)
{
	return ref_trim_tune_hz(hz, trim_ppb);
}

#if CONFIG_REF_TRIM
// Taken at the next tune, so the RF chip's bus stays the radio task's: true asks the core for one
static bool ref_trim(int16_t ppb)
{
	trim_ppb = ppb;
	return true;
}
#endif
#ifndef DJMD5_TX_TRIM_10HZ
#define DJMD5_TX_TRIM_10HZ	0
#endif
#if DJMD5_TX
static bool fm_tx_regs;			// an FM key changed the AT1846S's voice source and gains (rf_fm_tx.h)
static uint16_t fm_rx_3a, fm_rx_44, fm_rx_41;	// their receive values, put back by tx_off
#if DJMD5_TX_BENCH
static int16_t tx_trim_10hz = DJMD5_TX_TRIM_10HZ;	// the bench's transmit frequency offset, 10 Hz units (chip 10 reg 1)
#else
#define tx_trim_10hz	0
#endif

// The frequency the RF chip tunes for a key-up on hz: the reference trim's (synth_hz), then a bench build's trim on top
// for experiments (0 unless set over the debug link)
static uint32_t tx_tune_hz(uint32_t hz)
{
	return (uint32_t)((int32_t)synth_hz(hz) + 10 * (int32_t)tx_trim_10hz);
}
#endif
static bool uhf;
static at1846s_tone_t rx_tone_type;
static uint16_t rx_tone_value;	// its value, for restoring the receive tone after a transmission
static uint16_t last_flags;	// reg 0x1C as the last status read it (diag)
static int16_t last_rssi_dbm;	// and the level it worked out, for the bench screen

// The AT1846S's GPIO words, receive and transmit (GPIO3, the microphone's enable): rf_gpio.h

// All received audio goes through the baseband (the AT1846S's audio into the codec's IN2R; the baseband's vocoder for
// DMR, its analog mode for FM; out on the codec's HPL and through PE0 to the speaker): the AT1846S's own audio path
// carries no voice to the speaker (silent with GPIO3 high, session 47). So without the baseband (an image without its
// boot block, a build without DMR, a failed boot, the first seconds after power-on) the radio receives but plays nothing
#if CONFIG_BENCH_DIAG
// The receive GPIO word a bench build is using. rf_gpio.h's was measured on one radio on one band (432.775 MHz), and
// the stock firmware moves two of these bits with the band, so which word a band wants is open: Tools > Board bench
// steps them on the air rather than one image per candidate. Receive only, and nothing is stored
static uint16_t rf_gpio_rx = DJMD5_RF_GPIO_RX;
#define RF_GPIO_RX_WORD	rf_gpio_rx
#else
#define RF_GPIO_RX_WORD	DJMD5_RF_GPIO_RX
#endif

static bool rf_gpio_apply(void)
{
	return at1846s_write(&rf, 0, AT1846S_REG_GPIO, RF_GPIO_RX_WORD);
}


// The 26 MHz reference (hardware-anytone.md 1): reg 0x05's special word at its harmonics
static const at1846s_spur_cfg_t spur = { .step_hz = 6500000u, .step_r05 = AT1846S_R05_26M };

static void burst_init(void);
#if CONFIG_DMR && DJMD5_TX
static void burst_arm(uint16_t dac_word);
#endif
static void burst_disarm(void);

static void init(void)
{
	mcu_pin_out(PIN_RF_SEN, true, false);
	mcu_pin_out(PIN_RF_SCLK, false, false);
	mcu_pin_in(PIN_RF_SDIO, MCU_PULL_NONE);
	mcu_pin_out(PIN_SPK_MUTE, !DJMD5_SPK_ON_LEVEL, false);	// speaker off until audio(true)
	mcu_pin_out(PIN_VOICE_SPK, false, false);			// the baseband's voice off until a DMR call plays
	burst_init();
	rfbus_3w_attach(&bus3w, &pins);
	at1846s_bus_from_rfbus(&chip_bus, &bus3w.bus);
	at1846s_attach(&rf, &chip_bus);
	at1846s_set_spurs(&rf, &spur);
	uint16_t id = 0;
	rf_ok = at1846s_read(&rf, 0, 0x00, &id) && id == 0x1846 && at1846s_init(&rf) && at1846s_init_finish(&rf) &&
		rf_gpio_apply() && at1846s_set_mode(&rf, AT1846S_MODE_FM);
}

static void vol_apply(void);

// Keyed: tx() succeeded and tx_off() hasn't run. A mode change, a retune or a second key-up while keyed turns the
// transmitter off first (the core does so itself; this keeps the PA lines from outliving a key-up whatever it asks)
static bool keyed;
static void tx_off(void);
static bool wide_keep(void);

static void set_mode(radio_mode_t m)
{
	if (keyed) {
		tx_off();
	}
	mode = m;
	if (rf_ok) {
		(void)at1846s_set_mode(&rf, m == RADIO_MODE_DMR ? AT1846S_MODE_DMR : AT1846S_MODE_FM);
		(void)rf_gpio_apply();
	}
	vol_apply();	// the AT1846S's level differs by mode
}

static at1846s_tone_t tone_of(const subtone_t *t, uint16_t *value)
{
	*value = 0;
	if (t == NULL || t->value == 0) {
		return AT1846S_TONE_NONE;
	}
	*value = t->value;
	switch (t->type) {
	case TONE_CTCSS: return AT1846S_TONE_CTCSS;
	case TONE_DCS: return AT1846S_TONE_DCS;
	case TONE_DCS_INV: return AT1846S_TONE_DCS_INV;
	default: return AT1846S_TONE_NONE;
	}
}

static void tune_set(uint32_t duty);

static bool rx(uint32_t hz, radio_bw_t bw, const subtone_t *rx_tone)
{
	if (keyed) {
		tx_off();
	}
	if (!rf_ok) {
		return false;
	}
	// The antenna path: PC4 is driven high to transmit, and was left a floating input the rest of the time. On the
	// AT-D878UVII driving it high costs about 9 dB of receive, which is what it means - it moves the path toward
	// the transmitter (d878uv-bringup.md session 42). Floating, it sits wherever the board leaves it, and this
	// radio read 9 dB below a reference receiver on the same call. Driven low it reads 12 dB better: -73 dBm on a
	// DMR call a Baofeng UV-17 beside it read at -76, where before it read -85 (2026-12-29)
	mcu_pin_out(PIN_RF_SAFE_PC4, false, false);
	uint16_t value;
	rx_tone_type = tone_of(rx_tone, &value);
	rx_tone_value = value;	// kept so transmit can put it back (below)
	uhf = hz >= 300000000u;
	rx_hz = hz;
	bool ok = at1846s_set_bandwidth(&rf, bw == RADIO_BW_25K ? AT1846S_BW_25K : AT1846S_BW_12K5) &&
		  at1846s_set_mode(&rf, mode == RADIO_MODE_DMR ? AT1846S_MODE_DMR : AT1846S_MODE_FM) &&
		  wide_keep() &&
		  rf_gpio_apply() &&
		  at1846s_set_freq(&rf, synth_hz(hz), synth_hz(hz)) &&
		  at1846s_set_rx_tone(&rf, rx_tone_type, value) &&
		  at1846s_set_state(&rf, AT1846S_STATE_RX);
	tune_set(rxtune_duty(hz));	// the front end's tuning voltage (rxtune.h)
	vol_apply();
	return ok;
}

// Transmit, during the bring-up (the transmit plan): only in a bench build, in a band marked for transmit, and for at
// most the bench limit (txguard.h): the status poll ends a key-up at the limit. The RF path itself comes in the plan's
// later tasks; until then a permitted key-up still refuses
static uint32_t keyed_ms;
// The bench's key-up log (diag): key-ups that keyed the RF chip, refused ones, and the last one's start, length and
// whether the chip read back in transmit
static uint32_t tx_keys, tx_refused, tx_last_ms, tx_last_len_ms;
static bool tx_last_on;
static uint16_t tx_last_drive;	// the last key-up's PA drive (PA4's DAC word)
static uint32_t tx_last_hz;		// and where it was, and for which power level
static uint8_t tx_last_level;
static uint16_t tx_last_3a, tx_last_41, tx_last_44;	// the FM transmit registers as the chip held them
#if CONFIG_DMR && DJMD5_TX
static bool tx_dmr;			// the key-up is a DMR transmission (the burst watch runs)
static txg_burst_watch_t burst_watch;
static uint32_t tx_stalled;		// DMR transmissions ended by the burst watch (diag)
#endif

#if DJMD5_TX_BENCH
// The bench's PA level: PA4's DAC word, set through the debug link (chip 9) and capped (txguard.h); 0 until set
static uint16_t bench_dac;
#if DJMD5_BENCH_STEPS
void djmd5_bench_dac(uint16_t dac)	// the bench runner's PA drive, under the bench cap (txguard.h)
{
	bench_dac = txg_bench_dac(dac);
}
#endif
#else
#define bench_dac	0u
#endif

#if DJMD5_TX

static void pa_dac(bool on, uint16_t v)
{
	if (!on) {
		if (mcu_dac_clocked()) {
			mcu_dac_write(0, 0);
			DAC_CTL &= ~DAC_CTL_DEN0;
		}
		return;
	}
	mcu_dac_init(0);
	mcu_dac_write(0, v);
}
#endif

static bool tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tx_tone)
{
	(void)bw;
	if (keyed) {
		tx_off();	// a key-up over a key-up: its receive words (fm_rx_*) would be read in transmit otherwise
	}
	if (!rf_ok || !txg_may_key(DJMD5_TX, board_in_band(hz, true), board_in_band(hz, false))) {
		return false;
	}
#if DJMD5_TX
	// The PA drive: the calibration's value for the power level at hz (cal_djmd5.h), or a bench build's override and
	// cap; none, no key
	uint16_t drive = txg_key_drive(DJMD5_TX_BENCH, bench_dac, caldj_dac(djmd5_cal(), hz, power),
				       DJMD5_TX_FULL_POWER);
	if (drive == 0u) {
		tx_refused++;
		return false;
	}
#else
	(void)power;
#endif
	keyed_ms = hal_millis();
	tx_hz = hz;
	if (DJMD5_TX_DRY) {
		keyed = true;	// dry: keyed with nothing on (txguard.h)
		return true;
	}
#if DJMD5_TX
	if (mode == RADIO_MODE_DMR) {
#if CONFIG_DMR
		// DMR (the transmit plan's Task 6): only with the baseband booted (PD0 reads low without it, so its level
		// can't tell, measured); the RF chip keyed for the whole transmission, the antenna path on, the PA per burst
		if (djmd5_modem_booting() || djmd5_modem_boot_result() != 0u) {
			tx_refused++;
			return false;
		}
		uint32_t thz = tx_tune_hz(hz);
		if (!at1846s_set_freq(&rf, thz, thz) || !at1846s_set_state(&rf, AT1846S_STATE_DMR_TX)) {
			board_rf_safe();
			tx_refused++;
			return false;
		}
		(void)at1846s_write(&rf, 0, AT1846S_REG_GPIO, DJMD5_RF_GPIO_TX);	// the microphone on (rf_gpio.h)
#if DJMD5_BENCH_STEPS
		bench_rf_key();
#endif
		mcu_pin_out(PIN_RF_SAFE_PE6, false, false);	// the gate's
		mcu_pin_out(PIN_RF_SAFE_PC4, true, false);
		pa_dac(true, 0);
		burst_arm(drive);
		txg_watch_start(&burst_watch, djmd5_burst_edges(), keyed_ms);
		tx_dmr = true;
		tx_last_drive = drive;
		tx_last_hz = hz;
		tx_last_level = power;
		uint16_t dctl = 0;
		tx_last_on = at1846s_read(&rf, 0, 0x30, &dctl) && (dctl & (1u << 6)) != 0;
		tx_keys++;
		tx_last_ms = keyed_ms;
		keyed = true;
		return true;
#else
		return false;
#endif
	}
	// An FM carrier (the transmit plan's Task 3): the RF chip into transmit, then the antenna path (PC4) and the
	// transmitter (PE6), then the PA's level last
	// FM voice (the transmit plan's Task 7): the AT1846S modulates from its own microphone input (rf_fm_tx.h); the
	// baseband stays in analog receive. The microphone on (GPIO3 low), the mic as the TX voice source, the TX gains
	uint32_t thz = tx_tune_hz(hz);
	// The sub-tone the channel asks for, before the frequency and the state as the chip wants it. The chip adds it
	// to what it modulates, so nothing downstream of here has to know about it, and a channel with none set clears
	// whatever the last key-up left
	uint16_t tone_value = 0;
	at1846s_tone_t tone = tone_of(tx_tone, &tone_value);
	(void)at1846s_set_tx_tone(&rf, tone, tone_value);
	if (!at1846s_set_freq(&rf, thz, thz) || !at1846s_set_state(&rf, AT1846S_STATE_FM_TX)) {
		board_rf_safe();
		tx_refused++;
		return false;
	}
	(void)at1846s_write(&rf, 0, AT1846S_REG_GPIO, DJMD5_RF_GPIO_TX);	// the microphone on (rf_gpio.h)
	fm_rx_3a = fm_rx_44 = fm_rx_41 = 0;
	if (at1846s_read(&rf, 0, 0x3A, &fm_rx_3a) && at1846s_read(&rf, 0, 0x44, &fm_rx_44) &&
	    at1846s_read(&rf, 0, 0x41, &fm_rx_41)) {
		(void)at1846s_write_force(&rf, 0, 0x3A, djmd5_fm_tx_3a(fm_rx_3a));
		(void)at1846s_write_force(&rf, 0, 0x44, djmd5_fm_tx_44(fm_rx_44));
		(void)at1846s_write_force(&rf, 0, 0x41, DJMD5_FM_TX_41);
		fm_tx_regs = true;
	}
#if DJMD5_BENCH_STEPS
	bench_rf_key();
#endif
	uint16_t ctl = 0;
	tx_last_on = at1846s_read(&rf, 0, 0x30, &ctl) && (ctl & (1u << 6)) != 0;
	// Read back the three the FM transmit path just wrote (rf_fm_tx.h), so a key-up that sounds weak can be told
	// apart: these say whether the voice source and the transmit gains are in force on the chip, where the drive
	// below says what the PA was asked for. A write that never landed reads back as whatever receive left
	(void)at1846s_read(&rf, 0, 0x3A, &tx_last_3a);
	(void)at1846s_read(&rf, 0, 0x41, &tx_last_41);
	(void)at1846s_read(&rf, 0, 0x44, &tx_last_44);
	tx_keys++;
	tx_last_ms = keyed_ms;
	mcu_pin_out(PIN_RF_SAFE_PC4, true, false);
	mcu_pin_out(PIN_RF_SAFE_PE6, true, false);
	pa_dac(true, drive);
	tx_last_drive = drive;
	keyed = true;
	return true;
#else
	return false;
#endif
}

static void tx_off(void)
{
	if (keyed) {
		tx_last_len_ms = hal_millis() - keyed_ms;
	}
	keyed = false;
#if CONFIG_DMR && DJMD5_TX
	tx_dmr = false;
#endif
	burst_disarm();		// the gate's guard first
#if DJMD5_TX
	pa_dac(false, 0);	// the PA's level off first
#endif
	board_rf_safe();	// the transmitter's lines off before the RF chip changes state
	if (rf_ok) {
		// Put the receive tone back rather than clearing the transmit one. The two share registers - the receive
		// tone lives in 0x4D and a DCS code in 0x4B and 0x4C - so clearing the transmit tone drops the receive
		// tone with it, and this board writes the receive tone only when it tunes. Left cleared, the tone squelch
		// stops opening from the first key-up until the next channel change, which is a radio that has gone deaf
		(void)at1846s_set_rx_tone(&rf, rx_tone_type, rx_tone_value);
		(void)at1846s_write_force(&rf, 0, AT1846S_REG_GPIO, DJMD5_RF_GPIO_RX);	// the microphone off again
	}
#if DJMD5_BENCH_STEPS
	if (rf_ok) {
		bench_rf_unkey();
	}
#endif
#if DJMD5_TX
	// After the bench's writes: they were read with these in place
	if (rf_ok && fm_tx_regs) {
		fm_tx_regs = false;	// FM: the receive words back (the voice source "nothing", the gains)
		(void)at1846s_write_force(&rf, 0, 0x3A, fm_rx_3a);
		(void)at1846s_write_force(&rf, 0, 0x44, fm_rx_44);
		(void)at1846s_write_force(&rf, 0, 0x41, fm_rx_41);
	}
#endif
	if (rf_ok) {
		// Back to receive on the channel as it was tuned: the core doesn't retune after a transmission (the receiver
		// stayed off after the first keys, measured)
		(void)at1846s_set_state(&rf, AT1846S_STATE_IDLE);
		uint32_t rhz = synth_hz(rx_hz);	// trimmed as rx() tunes it
		(void)at1846s_set_freq(&rf, rhz, rhz);
		(void)at1846s_set_state(&rf, AT1846S_STATE_RX);
	}
}

// The baseband's burst line, PD0 (hardware-anytone.md 4.3, measured: one burst a 60 ms on one slot), and the PA gate on
// it (boards/anytone_family/pa_gate.h): in a DMR transmission the RF chip stays keyed and PE6 and PA4's DAC follow the
// bursts, late by the gate's delays, through EXTI 0 and TIMER1 as a one-shot in microseconds
#define BURST_LINE		(1u << 0)
#define BURST_TIM_N		2u			// the STM32 naming's TIM2: the GD32's TIMER1
#define BURST_TIMER		MCU_TIM(BURST_TIM_N)
#define BURST_IRQ_PRIORITY	3			// above the RTOS's syscall level: the handlers make no RTOS calls
static volatile bool burst_keyed;	// a DMR transmission is keyed: the handlers turn the PA on only while it is
static volatile uint16_t burst_dac;
static volatile uint32_t burst_edges;
static bool burst_level;
static pa_phase_t burst_phase;

static void burst_timer_stop(void)
{
	MCU_TIM_CR1(BURST_TIMER) &= ~MCU_TIM_CR1_CEN;
	MCU_TIM_SR(BURST_TIMER) = 0;
}

static void burst_timer_start(uint16_t us)
{
	MCU_TIM_CR1(BURST_TIMER) &= ~MCU_TIM_CR1_CEN;
	MCU_TIM_ARR(BURST_TIMER) = us - 1u;
	MCU_TIM_EGR(BURST_TIMER) = MCU_TIM_EGR_UG;
	MCU_TIM_SR(BURST_TIMER) = 0;
	MCU_TIM_CR1(BURST_TIMER) |= MCU_TIM_CR1_CEN;
}

static void burst_apply(pa_gate_t a)
{
	switch (a) {
	case PA_GATE_ON:
		mcu_dac0_put(burst_dac);
		mcu_pin_write(PIN_RF_SAFE_PE6, true);
		break;
	case PA_GATE_DOWN:
		mcu_dac0_put(0);
		break;
	case PA_GATE_OFF:
		burst_timer_stop();
		mcu_dac0_put(0);
		mcu_pin_write(PIN_RF_SAFE_PE6, false);
		break;
	case PA_GATE_NONE:
		break;
	}
}

static void burst_step(pa_step_t st)
{
	if (st.timer_us != 0) {
		burst_timer_start(st.timer_us);
	} else if (st.act != PA_GATE_OFF) {
		burst_timer_stop();
	}
	burst_apply(st.act);
}

void MCU_EXTI0_HANDLER(void)
{
	mcu_exti_clear(BURST_LINE);
	bool burst = mcu_pin_read(PIN_DMR_TX_BURST);
	if (burst != burst_level) {
		burst_level = burst;
		burst_edges++;
	}
	pa_step_t st = pa_gate_edge(&burst_phase, burst_keyed, burst);
	if (st.act == PA_GATE_NONE && st.timer_us == 0) {
		return;
	}
	burst_step(st);
}

void MCU_TIM2_HANDLER(void)
{
	MCU_TIM_SR(BURST_TIMER) = 0;
	burst_step(pa_gate_timer(&burst_phase, burst_keyed));
}

static void burst_init(void)
{
	mcu_pin_in(PIN_DMR_TX_BURST, MCU_PULL_UP);
	burst_level = mcu_pin_read(PIN_DMR_TX_BURST);
	mcu_exti_route(GPIOD, 0);
	mcu_exti_both_edges(BURST_LINE);
	mcu_exti_clear(BURST_LINE);
	NVIC_SetPriority(MCU_EXTI0_IRQn, BURST_IRQ_PRIORITY);
	NVIC_EnableIRQ(MCU_EXTI0_IRQn);
	mcu_exti_enable(BURST_LINE);	// counted always; the PA follows only while burst_keyed

	mcu_tim_clock_on(BURST_TIM_N);
	MCU_TIM_CR1(BURST_TIMER) = MCU_TIM_CR1_URS | MCU_TIM_CR1_OPM;
	MCU_TIM_PSC(BURST_TIMER) = SystemCoreClock / 1000000u - 1u;	// 1 us ticks
	MCU_TIM_ARR(BURST_TIMER) = PA_TAIL_US - 1u;
	MCU_TIM_EGR(BURST_TIMER) = MCU_TIM_EGR_UG;
	MCU_TIM_SR(BURST_TIMER) = 0;
	MCU_TIM_DIER(BURST_TIMER) = MCU_TIM_DIER_UIE;
	NVIC_SetPriority(MCU_TIM2_IRQn, BURST_IRQ_PRIORITY);
	NVIC_EnableIRQ(MCU_TIM2_IRQn);
}

#if CONFIG_DMR && DJMD5_TX
static void burst_arm(uint16_t dac_word)
{
	burst_dac = dac_word;
	__disable_irq();
	burst_phase = PA_IDLE;
	burst_level = mcu_pin_read(PIN_DMR_TX_BURST);
	burst_keyed = true;
	__enable_irq();
}
#endif

// The guard first, so a handler that runs before the line is off can only switch off
static void burst_disarm(void)
{
	burst_keyed = false;
	__DSB();
	burst_apply(PA_GATE_OFF);
}

// Every tune programs the chip from the driver's tables, and those put the voice filters back. While a wide mode is
// reading the discriminator that undoes what it needs, so the word goes back on after each one
static bool wide_keep(void)
{
#if CONFIG_TETRA
	if (djmd5_wide_running()) {
		djmd5_rf_wide_audio(true);
	}
#endif
	return true;
}

#if CONFIG_TETRA
// The AT1846S's voice filter bypass (0x58). A discriminator tap wants the flattest path the chip has, and 0x80F5 is
// everything bypassed - against the driver's DMR word 0xBC85, "filters on", which is what the chip is left holding
// when the air interface is taken (bench_enter puts the board in RADIO_MODE_DMR). Which of 0x80F5 and the stock
// firmware's 0x80E5 a tap reads better is untested here (docs/spec/hardware-djmd5.md 8, docs/spec/tetra-fm.md)
void djmd5_rf_wide_audio(bool wide)
{
	(void)at1846s_write_force(&rf, 0, 0x58, wide ? 0x80F5u : 0x8085u);
}
#endif

void djmd5_tx_log(uint32_t *keys, uint32_t *refused, uint32_t *last_ms, uint32_t *len_ms, bool *chip_on)
{
	*keys = tx_keys;
	*refused = tx_refused;
	*last_ms = tx_last_ms;
	*len_ms = tx_last_len_ms;
	*chip_on = tx_last_on;
}

// What the last key-up asked the PA for, and where. The drive is the calibration's byte for that level shifted up by
// four (cal_djmd5.h), so it reads back as the byte as well: a drive of 0 is the calibration refusing to give one -
// either the frequency is outside both tables or the levels at that entry do not rise, which the lookup treats as a
// flipped byte and answers with no drive rather than a wrong one
void djmd5_tx_drive(uint16_t *drive, uint32_t *hz, uint8_t *level)
{
	*drive = tx_last_drive;
	*hz = tx_last_hz;
	*level = tx_last_level;
}

void djmd5_tx_fm_regs(uint16_t *r3a, uint16_t *r41, uint16_t *r44)
{
	*r3a = tx_last_3a;
	*r41 = tx_last_41;
	*r44 = tx_last_44;
}

uint32_t djmd5_tx_stalled(void)
{
#if CONFIG_DMR && DJMD5_TX
	return tx_stalled;
#else
	return 0;
#endif
}

uint16_t djmd5_tx_last_drive(void)
{
	return tx_last_drive;
}

uint32_t djmd5_burst_edges(void)
{
	__disable_irq();	// the three from the same moment
	uint32_t n = pa_gate_edges_done(burst_edges, burst_phase, burst_level);
	__enable_irq();
	return n;
}

bool djmd5_tx_uhf(void)
{
	return tx_hz >= 300000000u;
}

bool djmd5_burst_level(void)
{
	return mcu_pin_read(PIN_DMR_TX_BURST);
}


static uint8_t vol_pct = 100;	// the volume (vol_apply, below)
static int16_t hpl_sent = -1;

// The chip's raw reading as dBm, by band: the sweep below reads the chip itself rather than waiting for the status
// call, so this is shared
static int16_t rssi_dbm(uint8_t rssi)
{
	return uhf ? (int16_t)(rssi - 151) : (int16_t)(-164 + rssi * 32 / 27);
}

static void status(radio_status_t *st)
{
	uint8_t rssi, noise;
	uint16_t flags;
#if CONFIG_DMR && DJMD5_TX
	if (keyed && tx_dmr && txg_watch_stalled(&burst_watch, djmd5_burst_edges(), hal_millis())) {
		tx_stalled++;
		tx_off();	// the baseband stopped bursting: the PA gate could hold the PA up (txguard.h)
	}
#endif
#if DJMD5_TX_BENCH
	if (keyed && txg_expired(keyed_ms, hal_millis(), TXG_BENCH_LIMIT_MS)) {
		tx_off();	// the bench limit, whatever the core asks (txguard.h); a normal build has the core's time-out
	}
#endif
	if (!rf_ok || !at1846s_read_signal(&rf, &rssi, &noise) || !at1846s_read_flags(&rf, &flags)) {
		st->rssi_dbm = -140;
		st->noise = 255;
		st->carrier = false;
		st->tone_ok = rx_tone_type == AT1846S_TONE_NONE;
		return;
	}
	st->rssi_dbm = rssi_dbm(rssi);
	st->noise = noise;
	st->tone_ok = at1846s_tone_match(flags, rx_tone_type);
	last_flags = flags;
	last_rssi_dbm = st->rssi_dbm;
	if (mode == RADIO_MODE_DMR) {
		// DMR: a signal level over the band's floor (carrier.h)
		st->carrier = dmr_carrier(uhf, st->rssi_dbm);
#if CONFIG_DMR
		djmd5_modem_carrier(st->carrier);	// the baseband's sync search follows the receiver
#endif
	} else {
		st->carrier = (flags & AT1846S_FLAG_SQ) != 0;
	}
#if CONFIG_DMR
	djmd5_modem_analog(mode != RADIO_MODE_DMR);	// the baseband's analog mode follows the radio's (modem_djmd5.c)
	if (hpl_sent < 0) {
		vol_apply();	// after a baseband boot (djmd5_volume_resend)
	}
#endif
}

// The volume (volume.h): the codec's HPL gain, sent when its step changes and again after each baseband boot (its codec
// set-up writes the factory level); the AT1846S's output into the codec by mode, after each retune too. Only the radio
// task sends: a boot marks HPL unsent (djmd5_volume_resend) and the next status poll sends it

static void vol_apply(void)
{
#if CONFIG_DMR
	uint8_t code = vol_hpl_code(vol_pct);
	if (hpl_sent != code && djmd5_modem_codec_write(1, 0x10, code)) {
		hpl_sent = code;
	}
#endif
	// In DMR the AT1846S's output is the 4FSK the baseband decodes (on the codec's IN2R): kept at full, or the knob
	// turned down starves the decoder (calls broke up, measured). FM: the knob's level
	if (rf_ok) {
		(void)at1846s_modify(&rf, 0, 0x44, 0xFFF0u, vol_rf_level(mode == RADIO_MODE_DMR));
	}
}

static void volume(uint8_t percent)
{
	vol_pct = percent > 100u ? 100u : percent;
	vol_apply();
}

// The baseband booted again: its codec set-up put HPL back to the factory level (modem_djmd5.c)
void djmd5_volume_resend(void)
{
	hpl_sent = -1;	// the radio task's next status poll sends it (status)
}

// The speaker: the amplifier (PA7) and the baseband's audio through PE0 (rf_gpio_apply). The voice switch goes on before
// the amplifier and off after it
static void audio(bool on)
{
	if (on) {
		mcu_pin_write(PIN_VOICE_SPK, true);
		mcu_pin_write(PIN_SPK_MUTE, DJMD5_SPK_ON_LEVEL);
	} else {
		mcu_pin_write(PIN_SPK_MUTE, !DJMD5_SPK_ON_LEVEL);
		mcu_pin_write(PIN_VOICE_SPK, false);
	}
}

// board.chip_reg: chip 0 is the AT1846S (page 0 or 1), for the debug link's register access. Writes go through the
// driver's cache so it stays true
// Chip 1, a bring-up aid: one MCU pin, page = port (0 PA .. 4 PE), reg = pin. A read gives the pin's input level in
// bit 0 and its mode nibble in bits 11:8; a write sets 0 output low, 1 output high, 2 input floating, 3 input pull-up,
// 4 input pull-down. Refused: the transmit path's pins (board_rf_safe), USB, SWD, the USB pull-up, and the baseband's
// host port, supply and strap. PC6, PC7, PD1 and PD7 (set in the baseband's power-up on the family's other board, roles
// unknown) are allowed: the baseband restarts itself if one upsets it
// A transmit-path bench build (below) also allows PD0 (kept floating by board_rf_safe; the stock firmware's receive
// may drive it) and PA13 (SWDIO), the last MCU lines not yet tried for the receiver's missing gain
#ifndef DJMD5_BENCH_TXPATH
#define DJMD5_BENCH_TXPATH	0
#endif
#if DJMD5_BENCH_TXPATH
#define BENCH_PA_EXTRA		(1u << 13)
#define BENCH_PD_EXTRA		(1u << 0)
#else
#define BENCH_PA_EXTRA		0u
#define BENCH_PD_EXTRA		0u
#endif

static bool bench_pin_allowed(uint8_t port, uint8_t pin)
{
	static const uint16_t denied[5] = {
		(uint16_t)(((1u << 4) | (1u << 5) | (1u << 8) | (1u << 11) | (1u << 12) | (1u << 13) | (1u << 14)) &
			~BENCH_PA_EXTRA),							// PA4 PA5 PA8 USB SWD
		0,
		(1u << 4) | (1u << 12),								// PC4, the baseband's strap PC12
		(uint16_t)(~((1u << 1) | (1u << 7)) & ~BENCH_PD_EXTRA),			// PD but PD1, PD7: the host port and PD0
		(1u << 2) | (1u << 6),								// PE2 (USB pull-up), PE6
	};
	return port < 5u && pin < 16u && !(denied[port] >> pin & 1u);
}

static gd32_gpio_t *const bench_ports[5] = { GPIOA, GPIOB, GPIOC, GPIOD, GPIOE };

// The transmit-enable lines PC4 and PE6: low is the transmitter's off state on the family's radios (the AT-D868UV's
// firmware drives them high only per transmitted burst; the other GD32 board's rf_safe drives PE6 low). A bench session
// may set them low or floating, never high
static bool bench_tx_line(uint8_t port, uint8_t pin)
{
	return (port == 2u && pin == 4u) || (port == 4u && pin == 6u);
}

// A bench build with DJMD5_BENCH_TXPATH=1 (never a release) may also set PC4/PE6 high and drive PA4's DAC (chip 4),
// to look for the receive path's switching on the transmit-path lines. The RF chip's tx_on stays clear and tx() refuses,
// so nothing is modulated; the bench script checks tx_on on every sample

static bool bench_pin(uint8_t port, uint8_t pin, uint32_t *val, bool write)
{
	if (bench_tx_line(port, pin) && (!write || *val == 0u || *val == 2u || (DJMD5_BENCH_TXPATH && *val == 1u))) {
		gd32_gpio_t *t = port == 2u ? GPIOC : GPIOE;
		uint16_t tm = (uint16_t)(1u << pin);
		if (write) {
			if (*val == 0u || *val == 1u) {
				mcu_pin_out(t, tm, *val == 1u, false);
			} else {
				mcu_pin_in(t, tm, MCU_PULL_NONE);
			}
		}
		uint32_t tctl = pin < 8u ? t->CTL0 : t->CTL1;
		*val = (mcu_pin_read(t, tm) ? 1u : 0u) | ((tctl >> ((pin & 7u) * 4u)) & 0xFu) << 8;
		return true;
	}
	if (!bench_pin_allowed(port, pin)) {
		return false;
	}
	gd32_gpio_t *g = bench_ports[port];
	uint16_t m = (uint16_t)(1u << pin);
	if (write) {
		switch (*val) {
		case 0: mcu_pin_out(g, m, false, false); break;
		case 1: mcu_pin_out(g, m, true, false); break;
		case 2: mcu_pin_in(g, m, MCU_PULL_NONE); break;
		case 3: mcu_pin_in(g, m, MCU_PULL_UP); break;
		case 4: mcu_pin_in(g, m, MCU_PULL_DOWN); break;
		default: return false;
		}
	}
	uint32_t ctl = pin < 8u ? g->CTL0 : g->CTL1;
	*val = (mcu_pin_read(g, m) ? 1u : 0u) | ((ctl >> ((pin & 7u) * 4u)) & 0xFu) << 8;
	return true;
}

// PA6 as TIMER2 channel 0's PWM, 12 bits at about 29 kHz: the receive front end's tuning voltage, set by rx() from
// rxtune.h. Chip 2 on the debug link reads it and, for bench work, overrides it until the next retune: a write sets
// the duty 0..4095, 0xFFFF releases PA6 to an input; a read gives the duty, or 0xFFFF when released
#define TUNE_TIMER		TIMER_BASE(2)	// GD32 TIMER2 (the STM32's TIM3), on APB1
#define TUNE_TOP		4095u
#define TIMER_CHCTL0_REG(b)	GD32_REG((b) + 0x18u)
#define TIMER_CH0CV_REG(b)	GD32_REG((b) + 0x34u)
#if CONFIG_BENCH_DIAG
static int16_t tune_off;		// PA6 away from rxtune.h's point, for a front end measured elsewhere
#endif
static uint32_t tune_duty = 0xFFFFu;
#if CONFIG_BENCH_DIAG
static uint32_t tune_base = 0xFFFFu;	// what rxtune.h asked for, before the bench offset
#endif

static void tune_set(uint32_t duty)
{
#if CONFIG_BENCH_DIAG
	// rxtune.h's points were swept on another radio's front end, so Tools > Board bench moves PA6 either way from
	// them. Applied here so every path that tunes carries it, and so stepping it re-applies the frequency's own
	tune_base = duty;
	if (duty <= TUNE_TOP && tune_off != 0) {
		int32_t v = (int32_t)duty + tune_off;
		duty = (uint32_t)(v < 0 ? 0 : v > (int32_t)TUNE_TOP ? (int32_t)TUNE_TOP : v);
	}
#endif
	if (duty > TUNE_TOP) {
		mcu_pin_in(GPIOA, MCU_PIN(6), MCU_PULL_NONE);
		TIMER_CTL0(TUNE_TIMER) = 0;
		tune_duty = 0xFFFFu;
		return;
	}
	if (tune_duty == 0xFFFFu) {
		RCU_APB1EN |= 1u << 1;		// TIMER2
		(void)RCU_APB1EN;
		TIMER_CTL0(TUNE_TIMER) = 0;
		TIMER_PSC(TUNE_TIMER) = 0;
		TIMER_CAR(TUNE_TIMER) = TUNE_TOP;
		TIMER_CHCTL0_REG(TUNE_TIMER) = (6u << 4) | (1u << 3);	// CH0: PWM mode 0, shadowed compare
		TIMER_CHCTL2(TUNE_TIMER) = 1u << 0;			// CH0 output on
		TIMER_SWEVG(TUNE_TIMER) = TIMER_SWEVG_UPG;
		TIMER_CTL0(TUNE_TIMER) = TIMER_CTL0_CEN | (1u << 7);	// running, auto-reload shadowed
		mcu_pin_af(GPIOA, MCU_PIN(6), 2, false);
	}
	TIMER_CH0CV_REG(TUNE_TIMER) = duty;
	tune_duty = duty;
}

#if DJMD5_BENCH_TXPATH
// Chip 3 (bench builds only), a bring-up aid: PA5 as DAC channel 1 (12 bits; the AT-D868UV's "DAC channel 2, configured, use not seen",
// hardware-anytone.md 4.3). A write sets 0..4095; 0xFFFF switches the channel off and makes PA5 an input again. A read
// gives the value, or 0xFFFF when off. Nothing keys the transmitter: tx() refuses and the PA lines stay off
static uint32_t dac5_value = 0xFFFFu;

static void dac5_set(uint32_t v)
{
	if (v > 4095u) {
		if (mcu_dac_clocked()) {
			DAC_CTL &= ~DAC_CTL_DEN1;
		}
		mcu_pin_in(GPIOA, MCU_PIN(5), MCU_PULL_NONE);
		dac5_value = 0xFFFFu;
		return;
	}
	if (dac5_value == 0xFFFFu) {
		mcu_dac_init(1);
	}
	mcu_dac_write(1, (uint16_t)v);
	dac5_value = v;
}

// Chip 4 (bench builds only): PA4 as DAC channel 0, the AT-D868UV's transmit power DAC. A write sets 0..4095; 0xFFFF
// switches it off and makes PA4 an input
static uint32_t dac4_value = 0xFFFFu;

static void dac4_set(uint32_t v)
{
	if (v > 4095u) {
		if (mcu_dac_clocked()) {
			DAC_CTL &= ~DAC_CTL_DEN0;
		}
		mcu_pin_in(GPIOA, MCU_PIN(4), MCU_PULL_NONE);
		dac4_value = 0xFFFFu;
		return;
	}
	if (dac4_value == 0xFFFFu) {
		mcu_dac_init(0);
	}
	mcu_dac_write(0, (uint16_t)v);
	dac4_value = v;
}
#endif

bool djmd5_chip_reg(uint8_t chip, uint8_t page, uint8_t reg, uint32_t *val, bool write)
{
	// No register writes while transmitting outside a bench build: an RF chip write could retune or rekey the carrier
	// past the band check, a baseband or codec write overdrive the modulation (reads stay open)
	if (write && keyed && !DJMD5_TX_BENCH) {
		return false;
	}
#if DJMD5_BENCH_TXPATH
	if (chip == 4) {
		if (write) {
			dac4_set(*val);
		}
		*val = dac4_value;
		return true;
	}
#endif
#if DJMD5_BENCH_TXPATH
	if (chip == 3) {	// PA5's DAC is on the transmit side: bench builds only, as PA4's (chip 4)
		if (write) {
			dac5_set(*val);
		}
		*val = dac5_value;
		return true;
	}
#endif
#if DJMD5_TX_BENCH
	// Chip 9 (transmit bench builds): the PA level for the next key-up, PA4's DAC word, capped (txguard.h)
	if (chip == 9) {
		if (write) {
			bench_dac = txg_bench_dac(*val);
		}
		*val = bench_dac;
		return true;
	}
	// Chip 10, the DMR transmit search (transmit plan Task 6, rule B): reg 0 the modulator gain word for the next keys
	// (0 = the band's default), reg 1 the transmit frequency's offset in units of 10 Hz (signed 16 bits)
	if (chip == 10 && reg <= 1u) {
		if (reg == 0u) {
			if (write) {
				djmd5_mod_gain_set(*val);
			}
			*val = djmd5_mod_gain_get();
		} else {
			if (write) {
				tx_trim_10hz = (int16_t)*val;
			}
			*val = (uint16_t)tx_trim_10hz;
		}
		return true;
	}
#endif
	// Chip 8, a bring-up aid: an ADC channel's reading (reg = channel 0..17, 12 bits), read only: finding the volume
	// knob's and the battery's inputs
	if (chip == 8) {
		if (write || reg > 17u) {
			return false;
		}
		*val = mcu_adc_read(reg);
		return true;
	}
#if CONFIG_DMR
#if DJMD5_BENCH_STEPS
	if (chip == 7) {
		djmd5_bench_start();	// the bench step runner (bench_djmd5.c)
		*val = 1;
		return true;
	}
#endif
	// Chip 11, bench: the baseband's report log (reg = the field ID, 0xFF every field; write 1 on, 0 off), its lines
	// in the debug link's log (sct_dmr_report_log)
	if (chip == 11) {
		if (write && (*val > 1u || !sct_dmr_report_log(reg, *val != 0))) {
			return false;
		}
		*val = sct_dmr_report_logged(reg);
		return true;
	}
	// Chip 5: the baseband's fields of up to 4 bytes (page = the packet TYPE), the longer ones through chip_reg_bytes
	if (chip == 5) {
		return djmd5_modem_field(page, reg, val, write);
	}
	// Chip 6, a bring-up aid: a TLV320AIC3204 register written through the modem (page, register, value); write only
	if (chip == 6) {
		return write && *val <= 0xFFu && djmd5_modem_codec_write(page, reg, (uint8_t)*val);
	}
#endif
	if (chip == 2) {
		if (write) {
			tune_set(*val);
		}
		*val = tune_duty;
		return true;
	}
	if (chip == 1) {
		return bench_pin(page, reg, val, write);
	}
	// Page 0 only, and not the page register 0x7F: a page change or a page-1 access from the debug link's task would
	// leave the driver's page state wrong for the radio task's next write (as the other AT1846S boards refuse it)
	if (chip != 0 || !rf_ok || page != 0u || reg >= 0x7Fu) {
		return false;
	}
	if (write) {
		return *val <= 0xFFFFu && at1846s_write_force(&rf, page, reg, (uint16_t)*val);
	}
	uint16_t v = 0;
	if (!at1846s_read(&rf, page, reg, &v)) {
		return false;
	}
	*val = v;
	return true;
}

bool djmd5_rf_ok(void)
{
	return rf_ok;
}

uint16_t djmd5_rf_flags(void)
{
	return last_flags;
}

const hal_radio_t djmd5_radio = {
	.init = init,
	.set_mode = set_mode,
	.rx = rx,
	.tx = tx,
	.tx_off = tx_off,
	.status = status,
	.audio = audio,
	.volume = volume,
	.volume_pcm = true,	// DMR's voice and its beeps go through the codec's HPL
#if CONFIG_REF_TRIM
	.ref_trim = ref_trim,
#endif
};

// board.chip_reg_bytes (debuglink.md 3.24): chip 5 is the baseband's fields of any length (page = the packet TYPE,
// reg = the field ID), as on the family's other board
int djmd5_chip_reg_bytes(uint8_t chip, uint8_t pg, uint8_t reg, const uint8_t *data, uint8_t n, uint8_t *out,
			  uint8_t cap)
{
#if CONFIG_DMR
	if (chip == 5) {
		return djmd5_modem_field_bytes(pg, reg, data, n, out, cap);
	}
#else
	(void)chip, (void)pg, (void)reg, (void)data, (void)n, (void)out, (void)cap;
#endif
	return -1;
}

#if CONFIG_BENCH_DIAG
// Tools > Board bench. Everything here is what this radio still has open, in one image rather than one image an
// experiment: the chip's GPIO modes (rf_gpio.h was measured on one band, and the stock firmware moves two of them with
// the band), the voice filter word the stock firmware changes between FM and digital, the receive tap's rate, the
// microphone and transmit gains, and four readings that answer what the changes did. Nothing is stored
// The readings come first and the controls under them: this screen is for turning something and watching what it did,
// and a radio's screen does not hold the whole list at once, so a meter at the bottom would scroll out of sight
// exactly when it is wanted
enum {
	BI_RSSI,		// reading: the receiver's level and the chip's flags
	BI_TAP,			// reading: the tap's samples and level
	BI_GPIO0, BI_GPIO3, BI_GPIO4, BI_GPIO6, BI_GPIO7,	// step: the pin's mode
	BI_TUNE,		// the front end's tuning voltage, away from what rxtune.h interpolates
	BI_R58,			// the voice filter bypass (0x58): FM's word, digital's, and both filters bypassed
	BI_TAP_HZ,		// the receive tap: off, 8k, 16k, 32k
	BI_TX_41, BI_TX_44,	// the transmit gains, stepped by one nibble
	BI_SWEEP_RF,		// run: try every GPIO0 and GPIO7 pair and keep the one that heard most
	BI_SWEEP_TUNE,		// run: the same along the front end's tuning voltage
	BI_COUNT
};

static const uint8_t bench_gpio_pin[5] = { 0, 3, 4, 6, 7 };
static const char *const gpio_mode_name[4] = { "hi-z", "func", "low", "high" };
// The three worth trying on 0x58: what receive writes now, what the stock firmware writes on a digital channel (both
// voice filters bypassed), and everything bypassed. A flat path is what a software mode needs (hardware-djmd5.md 8)
static const uint16_t r58_word[3] = { 0x8085u, 0x80E5u, 0x80F5u };
static const uint32_t tap_rate[4] = { 0u, 8000u, 16000u, 32000u };

static uint8_t r58_sel, tap_sel = 2u;	// 16 kHz, where the family's other radio reads its tap		// PA6 away from rxtune.h's point, for a front end measured elsewhere

static uint8_t bench_mode_of(uint8_t pin)
{
	return (uint8_t)((RF_GPIO_RX_WORD >> (pin * 2u)) & 3u);
}

static void bench_u(sbuf_t *b, uint32_t v) { sb_u32(b, v, 1); }


// ---- The sweep: the radio finding its own best setting, rather than an ear and a notebook ----
//
// Both of the things that decide this radio's sensitivity came from another radio (hardware-djmd5.md 8), and finding
// the right one by hand means stepping a row, waiting, reading a number and remembering it, sixteen times over. The
// radio can do that itself: hold a candidate, read the chip's own level, keep the best and finish on it.
//
// It needs a steady signal for the whole run, because it compares one candidate against another: a carrier that comes
// and goes is measured as the setting that happened to be in when it was there. Analog or digital makes no difference,
// since the level is of the carrier and not of what rides on it. It advances on the clock rather than per redraw, so
// how often the screen asks does not change the dwell
#define SWEEP_DWELL_MS	300u	// hold a candidate this long
#define SWEEP_SETTLE_MS	120u	// and ignore this much of it while the chip follows
#define SWEEP_RF_N	16u	// GPIO0 by GPIO7, four modes each
#define SWEEP_TUNE_N	33u	// -2048 to 2048 in steps of 128
// A run with nothing on the channel compares one noise floor against another and answers with whichever setting is
// noisiest, which is worse than no answer because it looks like one. Below this the run says so instead
#define SWEEP_MIN_DBM	(-112)

static uint8_t sweep_mode;	// 0 idle, BI_SWEEP_RF or BI_SWEEP_TUNE while running
static uint8_t sweep_at;	// the candidate being held
static uint32_t sweep_since;	// when it was applied
static int16_t sweep_peak;	// the best score this candidate has shown
static uint8_t sweep_best;	// and the best candidate so far, with what it read
static int16_t sweep_best_score;
static uint8_t sweep_best_rssi, sweep_best_noise;
static uint8_t sweep_rssi_at_peak, sweep_noise_at_peak;
static uint8_t sweep_from;	// the candidate the run started from, to put back if nothing is heard
// What each run settled on, kept apart. One shared slot showed whichever ran last on both rows, so a tune run's
// numbers appeared against the RF row too and read as two measurements agreeing when there was only ever one
static uint8_t sweep_done_rssi[2], sweep_done_noise[2];
static bool sweep_done[2];

// Which slot a row keeps its result in
static inline uint8_t sweep_slot(uint8_t which)
{
	return which == BI_SWEEP_RF ? 0u : 1u;
}

static void sweep_apply(uint8_t which, uint8_t i)
{
	if (which == BI_SWEEP_RF) {
		uint16_t w = rf_gpio_rx;

		w = (uint16_t)((w & ~(3u << (0 * 2u))) | ((uint16_t)(i / 4u) << (0 * 2u)));	// GPIO0
		w = (uint16_t)((w & ~(3u << (7 * 2u))) | ((uint16_t)(i % 4u) << (7 * 2u)));	// GPIO7
		rf_gpio_rx = w;
		if (rf_ok) {
			(void)rf_gpio_apply();
		}
	} else {
		tune_off = (int16_t)(((int16_t)i - 16) * 128);
		tune_set(tune_base);
	}
}

// One turn of the run, from wherever the screen happens to ask. Nothing blocks: a candidate is held until its dwell
// is up, and the next redraw moves on
static void sweep_poll(void)
{
	uint8_t rssi, noise;
	uint32_t now = hal_millis();
	uint8_t n = sweep_mode == BI_SWEEP_RF ? SWEEP_RF_N : SWEEP_TUNE_N;

	if (sweep_mode == 0u || keyed) {
		return;
	}
	if (now - sweep_since >= SWEEP_SETTLE_MS && rf_ok && at1846s_read_signal(&rf, &rssi, &noise)) {
		// Level alone would pick whichever setting hears the most noise, which is not the same as hearing the
		// signal best: a front end opened the wrong way reads a higher number on nothing at all. The chip's own
		// noise reading falls as a carrier takes over the channel, so it is subtracted. Half weight, because the
		// two are not in the same units and the level is still what is being looked for
		int16_t score = (int16_t)((int16_t)rssi - (int16_t)(noise / 2u));

		if (score > sweep_peak) {
			sweep_peak = score;	// the best this candidate showed, so a fade does not condemn it
			sweep_rssi_at_peak = rssi;
			sweep_noise_at_peak = noise;
		}
	}
	if (now - sweep_since < SWEEP_DWELL_MS) {
		return;
	}
	if (sweep_at == 0u || sweep_peak > sweep_best_score) {
		sweep_best_score = sweep_peak;
		sweep_best_rssi = sweep_rssi_at_peak;
		sweep_best_noise = sweep_noise_at_peak;
		sweep_best = sweep_at;
	}
	sweep_at++;
	sweep_peak = -32768;
	sweep_since = now;
	if (sweep_at >= n) {
		// Finish on what heard most, unless nothing was heard: then put back what the run started from, so a
		// run with no signal leaves the radio where it was instead of on the noisiest setting it found
		sweep_apply(sweep_mode, rssi_dbm(sweep_best_rssi) > SWEEP_MIN_DBM ? sweep_best : sweep_from);
		uint8_t slot = sweep_slot(sweep_mode);
		sweep_done_rssi[slot] = sweep_best_rssi;
		sweep_done_noise[slot] = sweep_best_noise;
		sweep_done[slot] = true;
		sweep_mode = 0u;
		return;
	}
	sweep_apply(sweep_mode, sweep_at);
}

static void sweep_start(uint8_t which)
{
	sweep_mode = which;
	sweep_at = 0u;
	sweep_peak = -32768;
	sweep_best = 0u;
	sweep_best_score = -32768;
	sweep_best_rssi = 0u;
	sweep_best_noise = 255u;
	sweep_done[sweep_slot(which)] = false;
	sweep_since = hal_millis();
	// Where it started, so a run that hears nothing can put it back
	sweep_from = which == BI_SWEEP_RF
			 ? (uint8_t)((((rf_gpio_rx >> 0) & 3u) * 4u) + ((rf_gpio_rx >> 14) & 3u))
			 : (uint8_t)((tune_off / 128) + 16);
	sweep_apply(which, 0u);
}

// What the row says: ready, how far along, or what the last run settled on
static void sweep_text(sbuf_t *b, uint8_t which)
{
	if (sweep_mode == which) {
		sb_u32(b, sweep_at + 1u, 1);
		sb_str(b, "/");
		sb_u32(b, which == BI_SWEEP_RF ? SWEEP_RF_N : SWEEP_TUNE_N, 1);
		sb_str(b, " ");
		sb_i32(b, rssi_dbm(sweep_best_rssi));
		return;
	}
	if (sweep_mode != 0u) {
		sb_str(b, "wait");	// the other one is running
		return;
	}
	uint8_t slot = sweep_slot(which);
	if (!sweep_done[slot]) {
		sb_str(b, "ready");
		return;
	}
	if (rssi_dbm(sweep_done_rssi[slot]) <= SWEEP_MIN_DBM) {
		// Nothing was heard the whole way through, so there was nothing to compare: say that rather than
		// report the loudest patch of noise as a setting
		sb_str(b, "no signal");
		return;
	}
	sb_str(b, "best ");
	sb_i32(b, rssi_dbm(sweep_done_rssi[slot]));
	sb_str(b, " n");
	sb_u32(b, sweep_done_noise[slot], 1);
}

bool djmd5_bench_item(uint8_t i, char *name, uint8_t nlen, char *value, uint8_t vlen)
{
	sbuf_t b;
	sb_init(&b, value, vlen);

	switch (i) {
	case BI_GPIO0: case BI_GPIO3: case BI_GPIO4: case BI_GPIO6: case BI_GPIO7: {
		uint8_t pin = bench_gpio_pin[i - BI_GPIO0];
		char n[8];
		sbuf_t nb;
		sb_init(&nb, n, sizeof n);
		sb_str(&nb, "GPIO");
		bench_u(&nb, pin);
		str_copy(name, nlen, n);
		sb_str(&b, gpio_mode_name[bench_mode_of(pin)]);
		break;
	}
	case BI_R58:
		str_copy(name, nlen, "0x58");
		sb_str(&b, r58_sel == 0u ? "fm" : r58_sel == 1u ? "digital" : "flat");
		break;
	case BI_TAP_HZ:
		str_copy(name, nlen, "tap");
		if (tap_rate[tap_sel] == 0u) {
			sb_str(&b, "off");
		} else {
			bench_u(&b, tap_rate[tap_sel] / 1000u);
			sb_str(&b, "k");
		}
		break;
	case BI_TX_41:
		str_copy(name, nlen, "tx 41");
		sb_hex(&b, DJMD5_FM_TX_41, 4);
		break;
	case BI_TX_44:
		str_copy(name, nlen, "tx 44");
		sb_hex(&b, tx_last_44, 4);
		break;
	case BI_TUNE:
		// rxtune.h's points were swept on another radio's front end, so what this one peaks at is open. The
		// offset moves PA6 either way from what the table gives for the frequency tuned
		str_copy(name, nlen, "tune");
		sb_i32(&b, tune_off);
		break;
	case BI_SWEEP_RF:
	case BI_SWEEP_TUNE:
		sweep_poll();	// the run advances from here, so it needs no task of its own
		str_copy(name, nlen, i == BI_SWEEP_RF ? "sweep rf" : "sweep tune");
		sweep_text(&b, i);
		break;
	case BI_RSSI:
		// What the receiver heard at the last status read, so a GPIO change is judged without leaving the screen
		str_copy(name, nlen, "rx");
		sb_i32(&b, last_rssi_dbm);
		sb_str(&b, "dBm f");
		sb_hex(&b, last_flags, 4);
		break;
	case BI_TAP: {
		uint16_t peak = 0, rms = 0;
		uint32_t n = 0, lost = 0;
		str_copy(name, nlen, "tap n");
		if (tap_rate[tap_sel] != 0u) {
			djmd5_rxtap_probe_levels(&peak, &rms, &n, &lost);
		}
		bench_u(&b, n);
		sb_str(&b, " r");
		bench_u(&b, rms);
		break;
	}
	default:
		return false;
	}
	return i < BI_COUNT;
}

void djmd5_bench_step(uint8_t i, int8_t delta)
{
	uint8_t fwd = delta >= 0 ? 1u : 3u;

	switch (i) {
	case BI_GPIO0: case BI_GPIO3: case BI_GPIO4: case BI_GPIO6: case BI_GPIO7: {
		uint8_t pin = bench_gpio_pin[i - BI_GPIO0];
		uint8_t next = (uint8_t)((bench_mode_of(pin) + fwd) & 3u);

		rf_gpio_rx = (uint16_t)((rf_gpio_rx & ~(3u << (pin * 2u))) | ((uint16_t)next << (pin * 2u)));
		if (rf_ok && !keyed) {
			(void)rf_gpio_apply();	// heard at once, so the ear judges it
		}
		break;
	}
	case BI_R58:
		r58_sel = (uint8_t)((r58_sel + (delta >= 0 ? 1u : 2u)) % 3u);
		if (rf_ok && !keyed) {
			(void)at1846s_write_force(&rf, 0, 0x58, r58_word[r58_sel]);
		}
		break;
	case BI_TAP_HZ:
		tap_sel = (uint8_t)((tap_sel + (delta >= 0 ? 1u : 3u)) & 3u);
		djmd5_rxtap_set_hz(tap_rate[tap_sel]);
		break;
	case BI_TX_44:
		// The transmit gain's nibble, tried between key-ups: the next transmission writes it
		tx_last_44 = (uint16_t)((tx_last_44 & ~0x0F00u) | (((tx_last_44 >> 8) + fwd) & 0x0Fu) << 8);
		break;
	case BI_TUNE:
		// 128 a step, which is about a thirtieth of the range: coarse enough to hear a peak move, fine enough
		// not to jump over one
		tune_off = (int16_t)(tune_off + (delta >= 0 ? 128 : -128));
		if (tune_off > 2048) {
			tune_off = -2048;
		} else if (tune_off < -2048) {
			tune_off = 2048;
		}
		tune_set(tune_base);	// the frequency's own point, with the new offset
		break;
	case BI_SWEEP_RF:
	case BI_SWEEP_TUNE:
		if (sweep_mode == i) {
			sweep_mode = 0u;	// pressed again: stop where it is
		} else if (sweep_mode == 0u && !keyed) {
			sweep_start(i);
		}
		break;
	default:
		break;	// the readings
	}
}
#endif
