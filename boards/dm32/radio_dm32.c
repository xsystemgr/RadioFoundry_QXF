// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// DM-32UV radio: FD6818 RF transceiver (bit-banged), the HR_C7000 baseband for FM and DMR, LNA / PA selects and the
// PA drive on DAC channel B (docs/spec/hardware-dm32.md 3.8, 8, 9, 11.3; modem-hrc7000.md 4, 5.1, 8).
//
// The FD6818 is also driven from the DMR interrupts (the per-burst TX / RX switch), so every FD6818 frame runs with
// interrupts off (the bus's crit_enter); a frame takes about 50 us.
#include <string.h>
#include "dm32.h"
#include "config.h"
#include <pins.h>
#ifdef BOARD_VOLUME_HEADER
#include BOARD_VOLUME_HEADER
#endif
#include "power_levels.h"
#include "platform.h"
#include "hal_vocoder.h"
#include "hal_time.h"
#include "rf/fd6818/fd6818.h"
#include "modem/hrc7000/hrc7000.h"
#include "fm_rx_audio.h"
#include "audio_route.h"
#include "hrc_afsk.h"
#if CONFIG_OOK
#include "hrc_ook.h"
#endif
#if CONFIG_LORA_TX
#include "lora/lora_tx.h"
#include "app/watchdog.h"
#include "FreeRTOS.h"
#include "task.h"
#endif
#include "radio/ref_trim.h"
#include "radio/pa_keyup.h"

// A board whose transmitter may only be keyed on a handset with its factory calibration read (BOARD_FACTORY_CAL_ONLY:
// no decoded copy to fall back on)
#ifdef BOARD_FACTORY_CAL_ONLY
#define BOARD_FACTORY_CAL_REQUIRED 1
#else
#define BOARD_FACTORY_CAL_REQUIRED 0
#endif

#define DAC_C_INIT		0x06E2u

#define UHF_FROM_HZ		DM32_UHF_FROM_HZ	// PA / LNA band split (8.5, power_levels.h)
#define MIC_GAIN_DB		11u		// GCR_ADCL at init (9.1)
// DMR bursts on the shared RF-burst task (dmr_rfburst.h), timed from the RF TX interrupt (hardware-dm32.md 8.5). The PA
// keys up from the power cal table (radio/pa_keyup.h): a drive boost sized for the step, then the
// step's drive. A low step's drive alone took 3-4 ms to full power; with the boost every step is up by the first
// symbol. The boost charges the control before the PA is selected; the FD6818 goes to TX 0.3 ms before the PA: 1.2 ms
// before the first symbol on a simplex channel (two state writes, 0.1 ms). Earlier, the receive loses the end of the
// inbound burst before ours, and an SFR repeater the burst (at 1.8 ms it repeated about half a call). A split
// channel's retune holds the task 1.1-1.4 ms, so it runs before the boost. The lead leaves the task's wake (up to
// 0.42 ms) room before that
#define RF_TX_LEAD		26u		// 100 us steps (RF_CONTROL b13:8)
#define SWITCH_AHEAD_US		300u		// the FD6818 to TX this long before the PA
#define SWITCH_AHEAD_SIMPLEX_MAX_US 1200u	// the simplex switch's longest lead: earlier cuts the inbound burst before ours
#define SWITCH_AHEAD_SPLIT_US	1450u		// the same with the synthesizer's move to the TX frequency, before the boost
#define TASK_WAKE_US		420u		// the RF task's latest wake after the interrupt
// The earliest key-up point: the split's switch still after the task's wake
#define KEYUP_MAX_AHEAD_US	(RF_TX_LEAD * 100u + HRC_RFBURST_SYMBOL_AFTER_LEAD_US - TASK_WAKE_US - SWITCH_AHEAD_SPLIT_US)
// The key-up constants (docs/spec/pa-keyup.md), [VHF, UHF], fitted on the SDR bench at the five levels in watts over
// both bands, edges included (hardware-dm32.md 8.5). No dead zone and no knee: every level boosts to slope / (window -
// settle) of its own drive (1.6 x on UHF, 1.5 x on VHF), at most PA_KEYUP_BOOST_MAX_PCT of the top level's, from
// 1.5 ms to 0.4 ms before the first symbol. The dead zone anchored on the low row put the levels under it on one boost,
// about twice their drive: the two lowest came up 1-3 dB over. The top level is at the cap and creeps its last
// 0.3-0.9 dB over a few ms whatever the boost (a longer one moved it 0.2 dB and put the lower levels 0.5 dB over).
// A boost is at least the lift, a part of the knee (ref: dm32_knee_drive, at the PA's turn-on): 1.6 x the knee left
// the PA dark for the first 8-11 symbols of every burst, and a repeater missed the wake-up. The lift brings the PA up
// by the first symbol, with the loop's overshoot from the turn-on (8.5)
#define KEYUP_BOOST_US		1500u
#define KEYUP_PA_US_VHF		500u
#define KEYUP_PA_US_UHF		900u
#define KEYUP_DRIVE_US_VHF	400u
#define KEYUP_DRIVE_US_UHF	400u
#define KEYUP_SLOPE_US_VHF	1650u	// 1.5 x (KEYUP_BOOST_US - KEYUP_DRIVE_US_VHF): the boost's part of the drive
#define KEYUP_SLOPE_US_UHF	1760u	// 1.6 x (KEYUP_BOOST_US - KEYUP_DRIVE_US_UHF)
#define KEYUP_LIFT_PM_VHF	2150u	// the least boost, 1/1000 of the knee (146 MHz: on time)
#define KEYUP_LIFT_PM_UHF	2150u
_Static_assert(KEYUP_BOOST_US <= KEYUP_MAX_AHEAD_US && KEYUP_PA_US_VHF <= KEYUP_BOOST_US &&
	       KEYUP_PA_US_UHF <= KEYUP_BOOST_US && KEYUP_DRIVE_US_VHF <= KEYUP_BOOST_US &&
	       KEYUP_DRIVE_US_UHF <= KEYUP_BOOST_US,
	       "the key-up's points must come after the split's switch, in order (pa_keyup_valid)");
_Static_assert(SWITCH_AHEAD_US + KEYUP_PA_US_VHF <= SWITCH_AHEAD_SIMPLEX_MAX_US &&
	       SWITCH_AHEAD_US + KEYUP_PA_US_UHF <= SWITCH_AHEAD_SIMPLEX_MAX_US,
	       "the simplex switch to TX must come after the inbound burst before ours");
#if CONFIG_DMR
// A board whose PA comes up from its own drive with no boost (BOARD_KEYUP_FIXED_US: its stock firmware writes one
// drive, and the shared boost overshoots there) keys up on a fixed lead instead
#ifdef BOARD_KEYUP_FIXED_US
static const pa_keyup_cfg_t keyup_cfg[2] = {
	PA_KEYUP_FIXED(BOARD_KEYUP_FIXED_US),
	PA_KEYUP_FIXED(BOARD_KEYUP_FIXED_US),
};
#else
static const pa_keyup_cfg_t keyup_cfg[2] = {
	{ .dead_pm = 0, .knee_us = 0, .slope_us = KEYUP_SLOPE_US_VHF, .window_us = KEYUP_BOOST_US,
	  .settle_us = KEYUP_DRIVE_US_VHF, .pa_us = KEYUP_PA_US_VHF, .lift_pm = KEYUP_LIFT_PM_VHF },
	{ .dead_pm = 0, .knee_us = 0, .slope_us = KEYUP_SLOPE_US_UHF, .window_us = KEYUP_BOOST_US,
	  .settle_us = KEYUP_DRIVE_US_UHF, .pa_us = KEYUP_PA_US_UHF, .lift_pm = KEYUP_LIFT_PM_UHF },
};
#endif
#endif
// TX data advance (hrc7000_t.tx_pre_on): the chip's 0.4 ms until the inbound burst's offset against the outbound is
// measured here. The other FD6818 board needed 1.1 ms
#define TX_PRE_ON		4u
// FM TX limiter (FM_DEV_COEF b23:16, hrc7000_t.fm_tx_limit) at 12.5 / 25 kHz: the driver's default 4 holds mic audio
// to about 1.65 kHz peak at 25 kHz (modem-hrc7000.md 8.4). The values measured on the other FD6818 board; at 12.5 kHz a loud whistle and
// voice peaked at 1.3 kHz (99.9 %) on the SDR bench, so the 12.5 kHz value may still be low. 25 kHz not measured yet
#define FM_TX_LIMIT_12K5	5u
#define FM_TX_LIMIT_25K		0x0Fu
#define FD_REG_NOISE		0x65u
#define FD_REG_RSSI		0x67u
// Two RF sections (hardware-dm32.md 8.10): the newer one's FD6818 doesn't lock on the default set-up and takes set-up B,
// with these writes on top. Which one the radio has is found at start-up (rf_detect)
#define RF_PROBE_HZ		145000000u	// in band on both sections
#define RF_LOCK_MS		20u		// the probe's wait for the lock bit after the tune
#define FD_REG_CSS_A		0x2Eu		// set-up B: two words by the receive sub-audio type
#define FD_REG_CSS_B		0x2Fu
// Set-up B on this board, on top of the shared tables: 0x7D (b12:8 receive digital gain 9, the low byte the analog
// mic step; the step set-up A's 0xE35E uses), FD6818 GPIO 5 as function 1 (0x33 b9 and b1 clear, 0x34 b7:4), and
// 0x28 b8 set while the FM audio is wanted (rx_gate)
#define FD_REG_7D		0x7Du
#define FD_7D_B			0xE92Cu
#define FD_REG_GPIO_DIR		0x33u
#define FD_REG_GPIO_FN		0x34u
#define FD_GPIO5_DIR		0x0202u
#define FD_GPIO5_FN_MASK	0x00F0u
#define FD_GPIO5_FN		0x0010u
#define FD_REG_RX_GATE		0x28u
#define FD_RX_GATE_CLOSED	0x0A40u
#define FD_RX_GATE_OPEN		0x0B40u
#define C7_RF_MODE_RX_INVERT	(1u << 15)	// HR_C7000 RF_MODE: RX IQ invert, off on the newer section
#define C7_RF_MODE_AF_GAIN	(0xFFu << 16)	// HR_C7000 RF_MODE: AF receive gain
// The classic section's DMR receive levels: the modem's AF receive gain 4.75 (default 2.375), with the FD6818's AF level
// into the modem at 8 from its DMR table (FD6818_DMR_AF_LEVEL). Together they decoded out to 2.5 kHz off
// (hardware-dm32.md 8.10)
#ifndef DM32_DMR_AF_RX_GAIN
#define DM32_DMR_AF_RX_GAIN	0x4C
#endif
_Static_assert(DM32_DMR_AF_RX_GAIN >= 0 && DM32_DMR_AF_RX_GAIN <= 0xFF, "DM32_DMR_AF_RX_GAIN is RF_MODE bits 23:16 (0-255)");
#define C7_AF_GAIN_A		((uint32_t)DM32_DMR_AF_RX_GAIN << 16)
#define C7_AF_GAIN_INIT		(HRC7000_RF_MODE_DEFAULT & C7_RF_MODE_AF_GAIN)	// the start-up gain, put back for FM

static fd6818_t fd;
static rfbus_3w_t fd_bus;
static hrc7000_t modem;
static bool rf_b;		// the newer RF section: FD6818 set-up B (rf_detect)
static bool rf_unlocked;	// neither set-up locked the synthesizer: no transmitting

static radio_mode_t mode = RADIO_MODE_FM;
static uint32_t rx_hz;
static radio_bw_t rx_bw = RADIO_BW_12K5;
static subtone_t rx_tone;
static bool have_rx;
static bool transmitting;
static uint32_t tx_hz;		// TX frequency: the FM tone deviation, the LNA band between DMR bursts
static bool tx_wide;
static volatile bool dmr_keyed;		// DMR transmission on: the burst sequence may key the PA
static volatile bool tx_uhf;
static volatile uint16_t tx_drive;	// DAC B value for the transmission
static pa_keyup_t ku;			// the transmission's DMR key-up, set before the RF task is armed
static uint16_t last_rssi_raw, last_noise_raw;
static bool pcm_on;		// a beep or DMR voice plays through the codec
static bool rx_audio;		// the squelch is open (the radio's audio hook)
static bool asleep;		// the receiver is powered down between listen windows (rx_sleep)
static bool aprs_listen;	// APRS takes the HR_C7000's FM audio (aprs_listen_route)
#if CONFIG_LORA_TX
static uint8_t lora_kept[LORA_LEN_MAX], lora_kept_len;	// a packet for the next key-up
static bool lora_sent;
static void lora_play(void);
#endif
static bool afsk_tx;		// APRS tones play through the prompt FIFO into the modulator (afsk_tx_route)
#ifdef BOARD_VOLUME_HEADER
static uint8_t vol_step = RADIO_VOLUME_DEFAULT;
static bool vol_muted;
static bool volume_initialized;	// the first call writes even where the step is already the default
#endif

// A board's own stock audio usages (audio_route.h): BOARD_PATH_PIN_BY_MODE, PTB14 by the mode (FM low, DMR high, never
// by a transmission or a tone) instead of as PTB15's complement; BOARD_FM_AF_GATED, the FD6818's AF output muted in FM
// while a tone plays or the squelch is closed
#ifndef BOARD_PATH_PIN_BY_MODE
#define BOARD_PATH_PIN_BY_MODE	0
#endif
#ifndef BOARD_FM_AF_GATED
#define BOARD_FM_AF_GATED	0
#endif

// A PCM callback may write the FM output only after RF setup has finished
static volatile bool fm_af_ready;

// The speaker amplifier is on while any user wants it
#define AMP_RADIO	0x01u	// receive audio
#define AMP_PCM		0x02u	// speaker PCM
#define AMP_SIDE	0x40u	// the transmitted tone's sidetone
#define AMP_BCAST	0x04u	// the broadcast receiver (dm32_bcast_audio)
static uint8_t amp_users;	// AMP_* bits (the debug link's board.amp_users)

static void speaker_source(void);
static void rx_gate(void);
static void speaker_pcm(bool on);
#ifndef BOARD_DMR_AMP_GATE
#define BOARD_DMR_AMP_GATE	0
#endif
#if BOARD_DMR_AMP_GATE && CONFIG_DMR
static void speaker_activity(bool active);
#endif
static void ring_play(void);
static void amp(uint8_t who, bool on);
static void audio(bool on);
#ifdef BOARD_VOLUME_HEADER
static void vol_apply(void);
#endif
static void tx_tone_side(bool on);

// ---- FD6818 bus ----

static void fd_cs(bool level) { hrc_pin_write(PIN_FD_CS, level); }
static void fd_clk(bool level) { hrc_pin_write(PIN_FD_CLK, level); }
static void fd_data_out(bool level) { hrc_pin_out(PIN_FD_DATA, level); }
static void fd_data_release(void) { hrc_pin_in(PIN_FD_DATA); }
static bool fd_data_in(void) { return hrc_pin_read(PIN_FD_DATA); }

static const rfbus_3w_pins_t fd_bus_pins = {
	.cs = fd_cs,
	.clk = fd_clk,
	.data_out = fd_data_out,
	.data_release = fd_data_release,
	.data_in = fd_data_in,
	.delay_us = hal_delay_us,
	.crit_enter = hrc_irq_save,
	.crit_exit = hrc_irq_restore,
	.delay_ms = hal_delay_ms,
};

// ---- PA, LNA, DAC ----

static void pa_off(void)
{
	DAC_DATA_B = 0;
	hrc_pin_write(PIN_UHF_PA, false);
	hrc_pin_write(PIN_VHF_PA, false);
}

static void lna(uint32_t hz, bool on)
{
	bool uhf = hz >= UHF_FROM_HZ;
	hrc_pin_write(PIN_UHF_LNA, on && uhf);
	hrc_pin_write(PIN_VHF_LNA, on && !uhf);
}

static void pa_select(void)
{
	hrc_pin_write(tx_uhf ? PIN_UHF_PA : PIN_VHF_PA, true);
}

static void pa_key(void)
{
	pa_select();
	DAC_DATA_B = tx_drive;
}

// The FM ramps' knee at the TX frequency (dm32_knee_drive), set at the key-up
static uint16_t ramp_floor;

// DAC B along the ramp between its start (pct of the knee) and tx_drive, with the PA selected: the crawl's steps
// crawl_us apart and the rise's rise_us, ending on the drive (up) or the start (down)
static void pa_ramp(bool up, uint8_t pct, uint16_t crawl, uint16_t crawl_us, uint16_t rise, uint16_t rise_us)
{
	uint16_t n = (uint16_t)(crawl + rise);
	for (uint16_t i = 1u; i <= n; i++) {
		uint16_t j = up ? i : (uint16_t)(n - i);
		DAC_DATA_B = dm32_ramp_level(tx_drive, ramp_floor, pct, j, crawl, rise);
		hal_delay_us((up ? j <= crawl : j < crawl) ? crawl_us : rise_us);	// the step lands in the crawl
	}
}

// FM keys down on the ramp (power_levels.h), so the carrier doesn't splatter (a cut at once put the channel next to it
// 20 dB higher than the key-up's, and a 5 ms ramp 5-15 dB higher than the 10 ms one), then 0 for the PA loop's low-pass
// to settle; the caller then turns the PA off. Every path out of an FM transmission (tx_end, a retune with the PA up)
// comes here before pa_off
#define RAMP_TAIL_US		300u

static void fm_key_down(void)
{
#if CONFIG_OOK
	hrc_ook_stop();		// never a remote control's frame past the transmission
#endif
	if (transmitting && mode == RADIO_MODE_FM) {
		pa_ramp(false, DM32_DOWN_END_PCT, DM32_DOWN_CRAWL_STEPS, DM32_DOWN_CRAWL_US, DM32_DOWN_RISE_STEPS,
			DM32_DOWN_RISE_US);
		uint16_t end = dm32_ramp_start(tx_drive, ramp_floor, DM32_DOWN_END_PCT);
		for (uint16_t i = 1u; i <= DM32_DOWN_TAIL_STEPS; i++) {
			DAC_DATA_B = dm32_tail_level(end, i);
			hal_delay_us(DM32_DOWN_TAIL_US);
		}
		hal_delay_us(RAMP_TAIL_US);
	}
}

static uint16_t fm_bw_reg(radio_bw_t bw)
{
	return bw == RADIO_BW_25K ? fd.variant->bw_fm_25k : fd.variant->bw_fm_12k5;
}

static hrc7000_tone_t c7_tone(uint8_t type)
{
	switch (type) {
	case TONE_CTCSS: return HRC7000_TONE_CTCSS;
	case TONE_DCS: return HRC7000_TONE_DCS;
	case TONE_DCS_INV: return HRC7000_TONE_DCS_INV;
	default: return HRC7000_TONE_NONE;
	}
}

static fd6818_tone_t fd_tone(uint8_t type)
{
	switch (type) {
	case TONE_CTCSS: return FD6818_TONE_CTCSS;
	case TONE_DCS: return FD6818_TONE_DCS;
	case TONE_DCS_INV: return FD6818_TONE_DCS_INV;
	default: return FD6818_TONE_NONE;
	}
}

static void write_mod_bias(uint32_t hz)
{
	hrc7000_wr(&modem, C7_RF_MOD_BIAS, hrc7000_mod_bias(bf_cal_tx_center(), bf_cal_modcal(hz)));
}

// ---- From the DMR interrupts ----

// The reference trim (hal_radio_t.ref_trim): the FD6818 is programmed f x (1 + trim), at every tune and burst. The
// modem's DC bias stays the factory's tune
static volatile int16_t trim_ppb;

static uint32_t synth_hz(uint32_t hz)
{
	return ref_trim_tune_hz(hz, trim_ppb);
}

#if CONFIG_REF_TRIM
// Taken at the next tune, so the RF chips' bus stays the radio task's: true asks the core for one
static bool ref_trim(int16_t ppb)
{
	trim_ppb = ppb;
	return true;
}
#endif

// The LNA off and the FD6818 idle then TX, on the TX frequency (a split channel's one synthesizer moves for the burst
// and back)
static void burst_switch(void)
{
	lna(tx_hz, false);
	fd6818_dmr_burst_at(&fd, true, fd.variant->bw_dmr, synth_hz(tx_hz));
	fd6818_tx_audio(&fd, true);
}

// One burst's TX on, from the RF task (dmr_rfburst.h): the key-up's points in time order (the boost, the PA on, the
// drive to the step's), with the switch to TX before the PA, or before them all on a split channel; every
// point from the RF TX interrupt. Without a boost the PA is keyed at its point at the step's drive
static void burst_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)wait;
	bool boost = dmr_keyed && ku.boost != 0u;
	bool split = tx_hz != rx_hz;
	enum { P_SWITCH, P_BOOST, P_PA, P_DRIVE, P_COUNT };	// on a tie in this order
	// The switch to TX: ahead of the PA, or ahead of every point on a split channel (its retune holds the task)
	uint32_t boost_us = ku.boost_us, pa_us = ku.pa_us;	// the PA never before the boost (pa_keyup.h)
	uint32_t sw = split ? SWITCH_AHEAD_SPLIT_US + (boost ? boost_us : pa_us) : SWITCH_AHEAD_US + pa_us;
	const uint32_t ahead[P_COUNT] = { sw, boost_us, pa_us, ku.drive_us };
	bool done[P_COUNT] = { false, !boost, false, !boost };
	for (;;) {
		int8_t next = -1;
		for (int8_t i = 0; i < P_COUNT; i++) {
			if (!done[i] && (next < 0 || ahead[i] > ahead[next])) {
				next = i;
			}
		}
		if (next < 0) {
			break;
		}
		done[next] = true;
		at(hrc_rfburst_pa_at_us(RF_TX_LEAD, ahead[next]));
		if (next == P_SWITCH) {
			burst_switch();
			continue;
		}
		if (!dmr_keyed) {
			// Disarmed in the sequence: the drive may be at the boost, so the PA goes off now, not at burst_off
			if (boost) {
				pa_off();
			}
			continue;
		}
		switch (next) {
		case P_BOOST:
			DAC_DATA_B = ku.boost;
			break;
		case P_DRIVE:
			DAC_DATA_B = tx_drive;
			break;
		default:
			if (boost) {
				pa_select();	// the drive has its own points
			} else {
				pa_key();
			}
			break;
		}
	}
}

// The burst's TX off, after the task's hold to its last symbol: the drive to 0 and the loop's own fall (power_levels.h),
// then the PA off, the FD6818 and the LNA back to RX, so the radio hears the other slot (the hotspot listens while
// keyed)
static void burst_off(void)
{
	DAC_DATA_B = 0;
	hal_delay_us(DM32_DMR_FALL_US);
	pa_off();
	fd6818_dmr_burst_at(&fd, false, fd.variant->bw_dmr, synth_hz(rx_hz));
	lna(rx_hz, true);
}

// The fall 300 us after the last symbol's point, inside the guard (hardware-dm32.md 8.5): the drive and the PA cut at
// once at the point left the carrier 5 dB down 0.2 ms before the last symbol's end, and 300 us later the carrier holds
// to the end. The PA select goes off DM32_DMR_FALL_US later, 1.1 ms after the point, inside the mask's 1.5 ms
static const hrc_rfburst_board_t rf_board = { .on = burst_on, .off = burst_off, .off_after_us = DM32_DMR_OFF_AFTER_US };

static void dmr_tx_end(void);

// burst_off() puts the FD6818 back on the RX frequency: the slots between our bursts hear a repeater's outbound
#if CONFIG_AIR
static volatile bool raw_want, raw_rx;	// the wide tap takes set-up B's raw output (wide_raw); it has it
#if CONFIG_TETRA
// The wide copy (modem-hrc7000.md 10.5): its inverse to 9 kHz, fitted on two TETRA carriers' own symbols. Upside down
static const int16_t wide_eq[16] = {
	691, -2510, 4512, -4832, 2921, 3821, -13069, 17,
	3362, -3634, 3119, -1440, 297, 285, -305, 128 };
// Set-up B's discriminator folds TETRA's largest phase steps; its raw output (hardware-dm32.md 8.10) gives one mixer
// branch, tuned RAW_B_OFF_HZ below the carrier. The pulse: fitted on one carrier's symbols, from one radio
// Set-up B's raw branch, as fitted on the radio the branch was measured on. A board whose own was fitted says so:
// the level the chip drives the branch at, and how far below the carrier it is tuned, which is as much a property of
// the board's audio path as of the chip (one of this family decoded 94 % of its blocks at 3820 against 21 % at 3370)
#define RAW_B_OFF_HZ	3370
#ifndef BOARD_RAW_48
#define BOARD_RAW_48	FD6818_48_RAW_B
#endif
#ifndef BOARD_RAW_OFF_HZ
#define BOARD_RAW_OFF_HZ	RAW_B_OFF_HZ
#endif
// What the gain loop holds the chip's own reading at: the tap's, and the branch's with its shorter hold
#define TAP_AGC		126u
#define TAP_AGC_RAW_B	202u
#define TAP_HOLD_RAW_B	4u
#if CONFIG_TETRA_TUNE
// None of the three was measured on every radio these sources run on (the inverse and the pulse below were
// fitted on one): the level the chip puts into the baseband, how far below the carrier the branch sits, and
// the counts a kHz of deviation arrives in. The owner moves them on the radio and watches what decodes
static uint16_t tune_48;		// 0: the board's own level, as the chip is driven in DMR
static uint16_t tune_off_hz = BOARD_RAW_OFF_HZ;
static uint16_t tune_agc_at = TAP_AGC_RAW_B;	// 0: no loop, the gain stays full
static uint16_t tune_af = FD6818_AF_RAW_B;	// the branch's own 0x47 word, with its two flag bits to try
// Which of the two receivers the core is handed where the chip can give either. Set-up B hands over the branch
// because the symbols come off it whole, where the discriminator has already thrown half of them away - but that
// is the theory, and this radio decides it by measurement: a branch that arrives misshapen can lose to a
// discriminator that is merely narrow. The discriminator's own words are written for set-up B already
// (FD6818_AF_WIDE_B), so nothing but this reaching them kept the path shut
static bool tune_branch = true;
#define BRANCH_ON	tune_branch
#define RAW_48_NOW	(tune_48 != 0 ? tune_48 : BOARD_RAW_48)
#define RAW_OFF_NOW	tune_off_hz
#define RAW_AGC_NOW	tune_agc_at
#define RAW_AF_NOW	tune_af
#else
#define RAW_48_NOW	BOARD_RAW_48
#define RAW_OFF_NOW	BOARD_RAW_OFF_HZ
#define RAW_AGC_NOW	TAP_AGC_RAW_B
#define RAW_AF_NOW	FD6818_AF_RAW_B
#define BRANCH_ON	true		// without the bench, the chip alone says which receiver the core is handed
#endif
static const int16_t raw_pulse_b[HAL_RAW_PULSE_N][2] = {
	{ 40, 15 }, { 31, 20 }, { 22, 25 }, { 13, 30 }, { 3, 35 }, { -6, 40 }, { -15, 45 }, { -24, 50 },
	{ -33, 55 }, { -28, 59 }, { -23, 63 }, { -19, 67 }, { -14, 71 }, { -9, 74 }, { -4, 78 }, { 0, 82 },
	{ 5, 86 }, { 6, 74 }, { 6, 61 }, { 7, 49 }, { 7, 37 }, { 8, 25 }, { 9, 12 }, { 9, 0 },
	{ 10, -12 }, { 6, -25 }, { 3, -39 }, { -1, -52 }, { -5, -66 }, { -8, -79 }, { -12, -92 }, { -15, -106 },
	{ -19, -119 }, { -57, -141 }, { -95, -163 }, { -133, -186 }, { -171, -208 }, { -209, -230 }, { -247, -252 }, { -284, -274 },
	{ -322, -296 }, { -322, -292 }, { -322, -288 }, { -322, -283 }, { -322, -279 }, { -322, -275 }, { -322, -270 }, { -321, -266 },
	{ -321, -262 }, { -320, -226 }, { -320, -191 }, { -319, -156 }, { -318, -120 }, { -317, -85 }, { -316, -49 }, { -316, -14 },
	{ -315, 21 }, { -248, 77 }, { -181, 133 }, { -114, 189 }, { -47, 244 }, { 19, 300 }, { 86, 356 }, { 153, 411 },
	{ 220, 467 }, { 347, 510 }, { 475, 554 }, { 603, 597 }, { 730, 640 }, { 858, 683 }, { 985, 727 }, { 1113, 770 },
	{ 1240, 813 }, { 1402, 832 }, { 1563, 851 }, { 1724, 869 }, { 1885, 888 }, { 2046, 907 }, { 2207, 926 }, { 2368, 945 },
	{ 2529, 963 }, { 2639, 921 }, { 2750, 878 }, { 2860, 835 }, { 2970, 792 }, { 3080, 749 }, { 3190, 706 }, { 3300, 663 },
	{ 3411, 620 }, { 3479, 545 }, { 3547, 469 }, { 3615, 394 }, { 3683, 318 }, { 3751, 242 }, { 3819, 167 }, { 3888, 91 },
	{ 3956, 16 }, { 3892, -53 }, { 3828, -121 }, { 3765, -189 }, { 3701, -257 }, { 3637, -325 }, { 3573, -393 }, { 3510, -461 },
	{ 3446, -529 }, { 3331, -587 }, { 3216, -646 }, { 3101, -704 }, { 2986, -762 }, { 2871, -821 }, { 2756, -879 }, { 2641, -937 },
	{ 2526, -995 }, { 2371, -980 }, { 2216, -964 }, { 2061, -948 }, { 1907, -933 }, { 1752, -917 }, { 1597, -901 }, { 1442, -885 },
	{ 1287, -870 }, { 1154, -831 }, { 1022, -792 }, { 889, -753 }, { 757, -715 }, { 624, -676 }, { 492, -637 }, { 359, -598 },
	{ 226, -560 }, { 153, -504 }, { 79, -449 }, { 6, -394 }, { -68, -338 }, { -142, -283 }, { -215, -228 }, { -289, -172 },
	{ -363, -117 }, { -367, -88 }, { -372, -60 }, { -376, -31 }, { -381, -3 }, { -385, 26 }, { -390, 54 }, { -394, 83 },
	{ -399, 111 }, { -386, 128 }, { -373, 146 }, { -360, 163 }, { -347, 180 }, { -334, 198 }, { -321, 215 }, { -308, 233 },
	{ -295, 250 }, { -259, 228 }, { -223, 207 }, { -187, 185 }, { -150, 163 }, { -114, 142 }, { -78, 120 }, { -42, 99 },
	{ -5, 77 }, { -5, 66 }, { -4, 54 }, { -3, 43 }, { -3, 32 }, { -2, 20 }, { -1, 9 }, { -1, -2 },
	{ 0, -14 }, { 5, -34 }, { 10, -54 }, { 15, -74 }, { 20, -93 }, { 25, -113 }, { 30, -133 }, { 35, -153 },
	{ 40, -173 }, { 33, -161 }, { 25, -149 }, { 17, -137 }, { 10, -124 }, { 2, -112 }, { -6, -100 }, { -13, -88 },
	{ -21, -75 }, { -27, -71 }, { -34, -66 }, { -40, -62 }, { -47, -57 }, { -53, -53 }, { -60, -48 }, { -66, -44 },
	{ -73, -39 },
};
static DM32_COPY_CONST hal_baseband_raw_t raw_b = { .off_hz = BOARD_RAW_OFF_HZ, .pulse = raw_pulse_b };

// Past the discriminator the level matters: over a 0x67 of about 137 the chip's output compresses (hardware-dm32.md
// 8.7). The AM gain loop holds it at 126. Set-up B's raw output for TETRA is linear at 196 still, and its peaks reach
// full scale about 11 dB from there (8.10): held at 202, as what is cut for a strong moment is missing in the next
// weak one. For the same reason the gain comes back sooner than in AM, in status() readings
#if CONFIG_AM_RX
static volatile uint16_t tap_agc_at;	// 0: the gain stays as it is
static fd6818_agc_t tap_agc;
#endif

#if CONFIG_APPS
static volatile uint8_t tap_want;	// hal_wide_tap_t: what the wide tap takes, with either set-up
static bool wide_tap(uint8_t tap)
{
	tap_want = tap;
	return true;
}
#endif

#if CONFIG_TETRA_TUNE
// The numbers above, for the owner to move on the radio. Each wraps at the end of a range wide enough to hold what
// another radio of this family is likely to want, and narrow enough to walk through: the level's low nibble, the
// offset in 50 Hz places, the scale in 25 count places. The caller reopens the receiver, which is where the offset
// and the scale are read.
//
// The offset's range reaches well past this family's own 3370: a radio of it decoded 94 % of its blocks at 3770,
// which was the end of a narrower range, so the best may lie beyond. Sampling is what bounds it in the end, not the
// range here - the band must still fit under half the tap's rate with the carrier that far out (tetra_iq.h)
#define TUNE_OFF_LO	2970u
#define TUNE_OFF_STEP	50u
#define TUNE_OFF_N	41u
#define TUNE_CNT_LO	1000u
#define TUNE_CNT_STEP	25u
#define TUNE_CNT_N	17u

static uint16_t tune_wrap(uint16_t now, int8_t step, uint16_t lo, uint16_t size, uint16_t n)
{
	uint16_t i = now > lo ? (uint16_t)((now - lo) / size) : 0;

	i = (uint16_t)((i + (step > 0 ? 1u : n - 1u)) % n);
	return (uint16_t)(lo + i * size);
}

static bool wide_tune(uint8_t i, int8_t step, const char **name, uint32_t *value)
{
	// Set-up B hands the core the branch, and the core reads the symbols off that (tetra_rx.c sym_open): the scale
	// and the equalizer below it are the discriminator's alone and are never read there, so they are not offered.
	// Offering a number the open path does not read sends whoever turns it after a change that cannot come
	if (!rf_b || !BRANCH_ON) {	// the discriminator, whose own number is the scale
		if (i == 0) {
			if (step != 0)
				dm32_copy.rx_wide_counts_per_khz = tune_wrap(dm32_copy.rx_wide_counts_per_khz, step,
									     TUNE_CNT_LO, TUNE_CNT_STEP, TUNE_CNT_N);
			*name = "Counts per kHz";
			*value = dm32_copy.rx_wide_counts_per_khz;
			return true;
		}
		// The way back: a chip that can give either must offer the switch from both sides, or whoever turned
		// it has no way to the other receiver short of flashing the radio again
		if (i == 1 && rf_b) {
			if (step != 0)
				tune_branch = !tune_branch;
			*name = "Branch not disc";
			*value = tune_branch;
			return true;
		}
		return false;
	}
	switch (i) {
	case 0:		// the level this radio's chip puts into the baseband: 0x48's low nibble
		if (tune_48 == 0)
			tune_48 = BOARD_RAW_48;		// start where this board's branch was fitted
		if (step != 0)
			tune_48 = (uint16_t)((tune_48 & 0xFFF0u) | ((tune_48 + (uint16_t)step) & 0x000Fu));
		*name = "Raw level 48";
		*value = tune_48;
		break;
	case 1:
		if (step != 0) {
			tune_off_hz = tune_wrap(tune_off_hz, step, TUNE_OFF_LO, TUNE_OFF_STEP, TUNE_OFF_N);
			raw_b.off_hz = tune_off_hz;
		}
		*name = "Raw offset Hz";
		*value = tune_off_hz;
		break;
	case 2: {	// what the gain loop holds the chip's own reading at; 0 leaves the gain full, which a branch
			// arriving far below what the detector wants needs to be told apart from a weak signal
		static const uint16_t at[] = { 0u, 150u, 175u, TAP_AGC_RAW_B, 230u, 255u };
		enum { AT_N = sizeof at / sizeof at[0] };

		if (step != 0) {
			unsigned k = 0;

			while (k < AT_N && at[k] != tune_agc_at)
				k++;
			k = k >= AT_N ? 0u : (k + (step > 0 ? 1u : AT_N - 1u)) % AT_N;
			tune_agc_at = at[k];
		}
		*name = "Tap AGC at";
		*value = tune_agc_at;
		break;
	}
	case 3:		// what it has taken off, which no step changes: the loop's own answer to the level above
		*name = "Tap atten dB";
		*value = tap_agc_at != 0 ? fd6818_agc_atten_db(&tap_agc) : 0u;
		break;
	case 4: {	// the branch's own 0x47 word. Bits 14 and 13 are the flags that tell this set-up's wide words
			// apart - 0x6140 is cut from 3.5 kHz where 0x4943, with bit 13 clear, is flat (fd6818.h) - and
			// the branch carries bit 13 set. A signal of TETRA's width read through a cut that low arrives
			// small and misshapen, which is one reading away from being told apart from a weak branch
			// The four, built off the word itself so the list holds whichever of them it has settled on
#define AF_FLAGS	0x6000u
#define AF_BARE		(FD6818_AF_RAW_B & (uint16_t)~AF_FLAGS)
		static const uint16_t af[] = { AF_BARE | 0x6000u, AF_BARE | 0x4000u, AF_BARE | 0x2000u, AF_BARE };
		enum { AF_N = sizeof af / sizeof af[0] };

		if (step != 0) {
			unsigned k = 0;

			while (k < AF_N && af[k] != tune_af)
				k++;
			k = k >= AF_N ? 0u : (k + (step > 0 ? 1u : AF_N - 1u)) % AF_N;
			tune_af = af[k];
		}
		*name = "Raw AF 47";
		*value = tune_af;
		break;
	}
	case 5:		// which receiver the core is handed, where the chip can give either
		if (step != 0)
			tune_branch = !tune_branch;
		*name = "Branch not disc";
		*value = tune_branch;
		break;
	default:
		return false;
	}
	return true;
}
#define WIDE_TUNE .rx_wide_tune = wide_tune,
#else
#define WIDE_TUNE
#endif

static const hal_baseband_raw_t *wide_raw(bool on)
{
	raw_want = on && rf_b && BRANCH_ON;
	return raw_want ? &raw_b : NULL;
}
#if CONFIG_APPS
#define WIDE_TAP .rx_wide_tap = wide_tap,
#else
#define WIDE_TAP
#endif
#define WIDE	WIDE_TAP WIDE_TUNE .rx_wide_counts_per_khz = 1200, .rx_wide_eq = wide_eq, .rx_wide_eq_n = 16, .rx_wide_raw = wide_raw,
#else
#define WIDE
#endif
// The receive copy through this radio's RF chip: flat to about 2.7 kHz, and to 3.2 kHz with this measured inverse;
// with the wide one
static const int16_t copy_eq[8] = { -711, 2291, -7732, 26366, -3784, 54, 342, -442 };
DM32_COPY_CONST hal_baseband_t dm32_copy = HRC_BASEBAND(3200u, copy_eq, 8, 3, WIDE);
#endif

// air_verified: P25 (conventional and trunked) and NXDN at both rates checked both ways (hardware-dm32.md 17.3)
#if CONFIG_AIR
static volatile bool wide_rx;	// the wide tap holds the receiver: its filter at every tune

static uint16_t dmr_bw(void)
{
	return wide_rx ? (uint16_t)(fd.variant->bw_dmr | FD6818_BW_WIDEST) : fd.variant->bw_dmr;
}

// Where the synthesizer goes to receive hz in DMR: below it for set-up B's raw output, which AFC would pull onto it
static uint32_t dmr_rx_hz(uint32_t hz)
{
#if CONFIG_TETRA
	return synth_hz(raw_rx ? hz - RAW_OFF_NOW : hz);
#else
	return synth_hz(hz);
#endif
}

#if CONFIG_TETRA
// The gain of a tap whose level matters: from full, the loop in status() takes it down to a 0x67 of at most at. 0: the
// gain from before
static void tap_gain(uint16_t at)
{
#if CONFIG_AM_RX
	static uint16_t before;
	uint16_t w;

	if (at == 0 && tap_agc_at == 0)
		return;
	fd6818_agc_reset(&tap_agc);
	if (at != 0 && tap_agc_at == 0)
		before = fd6818_read(&fd, FD6818_REG_GAIN);
	w = before;		// set-up B has no word by frequency: nothing else writes this one again until power-on
	if (at == 0)
		(void)fd6818_rx_gain_word(fd.variant, fd.freq_10hz, &w);
	fd6818_write(&fd, FD6818_REG_GAIN, at != 0 ? fd6818_agc_word(&tap_agc) : w);
	tap_agc_at = at;
#else
	(void)at;
#endif
}

// Set-up B's raw output, and its DMR words back after it (fd6818_setup_b.c dmr_table_6943)
static void air_raw(bool on)
{
	uint16_t afc = (uint16_t)(fd6818_read(&fd, FD6818_REG_AFC) & ~FD6818_AFC_OFF);

	raw_rx = on;
	fd6818_write(&fd, FD6818_REG_AFC, on ? afc | FD6818_AFC_OFF : afc);
	// Back to this board's own DMR level, not the table default: leaving the default on a board whose table
	// carries a lower one overdrives its AF input, and DMR then receives badly until the mode is entered again
	fd6818_write(&fd, FD6818_REG_VOLUME, on ? RAW_48_NOW :
			 fd6818_dmr_reg(&fd, FD6818_REG_VOLUME, FD6818_48_DMR_B));
	fd6818_set_freq(&fd, dmr_rx_hz(rx_hz));
	fd6818_set_state(&fd, FD6818_STATE_RX);
	tap_gain(on ? RAW_AGC_NOW : 0);
}
#endif

static void air_wide(bool on)
{
#if CONFIG_TETRA && CONFIG_APPS
	static uint16_t vol, afc, r4a;

	if (tap_want == HAL_WIDE_AM) {
		if (on)
			r4a = fd6818_read(&fd, FD6818_REG_AM_4A);
		fd6818_set_bandwidth(&fd, on ? fd.variant->bw_fm_12k5 : fd.variant->bw_dmr);
		fd6818_write(&fd, FD6818_REG_AF, on ? FD6818_AF_AM : rf_b ? FD6818_AF_DMR_B : FD6818_AF_FM);
		tap_gain(on ? TAP_AGC : 0);
		fd6818_write(&fd, FD6818_REG_AM_4A, on ? FD6818_AM_4A : r4a);
		return;
	}
	if (tap_want == HAL_WIDE_IF) {
		if (on) {
			vol = fd6818_read(&fd, FD6818_REG_VOLUME);
			afc = fd6818_read(&fd, FD6818_REG_AFC);
		}
		wide_rx = on;
		fd6818_set_bandwidth(&fd, dmr_bw());
		fd6818_write(&fd, FD6818_REG_AF, on ? RAW_AF_NOW : rf_b ? FD6818_AF_DMR_B : FD6818_AF_FM);
		fd6818_write(&fd, FD6818_REG_VOLUME, on ? RAW_48_NOW : vol);
		fd6818_write(&fd, FD6818_REG_AFC, on ? (uint16_t)(afc | FD6818_AFC_OFF) : afc);
		tap_gain(on ? TAP_AGC : 0);
		return;
	}
#endif
	wide_rx = on;
	fd6818_set_bandwidth(&fd, dmr_bw());
	// Back to the DMR table's word, which set-up B has another of (hardware-dm32.md 8.10)
	fd6818_write(&fd, FD6818_REG_AF, !on ? (rf_b ? FD6818_AF_DMR_B : FD6818_AF_FM) :
				   raw_want ? RAW_AF_NOW : rf_b ? FD6818_AF_WIDE_B : FD6818_AF_WIDE);
#if CONFIG_TETRA
	if (raw_want || raw_rx)
		air_raw(on);
#endif
}
#else
static uint16_t dmr_bw(void) { return fd.variant->bw_dmr; }
static uint32_t dmr_rx_hz(uint32_t hz) { return synth_hz(hz); }
#endif

static const hrc_dmr_board_t dmr_board = { .burst = &rf_board, .tx_end = dmr_tx_end, .listen_split = true,
	.air_verified = true,
#if CONFIG_AIR
	.air_wide = air_wide,
	.copy = &dm32_copy,
#endif
};

// Per-burst keying off (task level): waits for the RF task to finish the burst it is in and leave the RF receiving
static void dmr_disarm(void)
{
	dmr_keyed = false;
#if CONFIG_DMR
	if (hrc_rfburst_armed()) {
		hrc_rfburst_disarm();
	}
#endif
}

#if CONFIG_APRS_AFSK
static bool afsk_tx_route(bool on);
static void aprs_listen_route(bool on);

// PCM amplitude per AFSK level step: 50 (nominal) = 450, about 3.2 kHz peak. The tones go out with the microphone on
// the DMR path (afsk_tx_route), where they come out much hotter than with it on the FM path, with mark about 4 dB
// under space. Bench, 25 kHz: 435 gave 3.1 kHz peak, 725 4.7 kHz; 1450 and up are limited near 5.2 kHz
#ifndef BOARD_AFSK_AMP_PER_LEVEL
#define BOARD_AFSK_AMP_PER_LEVEL 9
#endif
static const hrc_afsk_board_t afsk_board = {
	.tx_route = afsk_tx_route, .listen = aprs_listen_route, .amp_per_level = BOARD_AFSK_AMP_PER_LEVEL,
};
#endif

// ---- hal_radio_t ----

// Which RF section the radio has (hardware-dm32.md 8.10): the default set-up, tuned, locks the classic section's
// synthesizer and never the newer one's; set-up B locks both, so the default goes first (fd6818_detect). Neither
// locking leaves the default and blocks transmitting: on the wrong set-up the newer section transmitted 74 MHz off
#ifndef BOARD_FD6818_VARIANT_B
#define BOARD_FD6818_VARIANT_B	fd6818_variant_b_dmr6943
#endif

static void rf_detect(void)
{
	static const fd6818_variant_t *const variants[] = {
#ifndef BOARD_FD6818_REQUIRE_B
		&fd6818_variant_default,
#endif
		&BOARD_FD6818_VARIANT_B,
	};
	enum { VARIANT_COUNT = sizeof variants / sizeof variants[0] };
	uint8_t i = fd6818_detect(&fd, &fd_bus.bus, variants, VARIANT_COUNT, RF_PROBE_HZ, RF_LOCK_MS);
	rf_b = i == VARIANT_COUNT - 1;
	rf_unlocked = i == VARIANT_COUNT;
	fd6818_set_state(&fd, FD6818_STATE_IDLE);
	if (rf_b) {
		fd6818_write(&fd, FD_REG_7D, FD_7D_B);
		fd6818_write(&fd, FD_REG_GPIO_DIR, (uint16_t)(fd6818_read(&fd, FD_REG_GPIO_DIR) & ~FD_GPIO5_DIR));
		fd6818_write(&fd, FD_REG_GPIO_FN,
			(uint16_t)((fd6818_read(&fd, FD_REG_GPIO_FN) & ~FD_GPIO5_FN_MASK) | FD_GPIO5_FN));
		hrc7000_wr(&modem, C7_RF_MODE, hrc7000_rd(&modem, C7_RF_MODE) & ~C7_RF_MODE_RX_INVERT);
	}
}

static void init(void)
{
	hrc7000_attach(&modem, (volatile uint32_t *)HRC7000_REG_BASE, (volatile uint8_t *)HRC7000_BUF_BASE);
	modem.tx_pre_on = TX_PRE_ON;
	hrc_modem_analog_init(DAC_C_INIT);
	pa_off();
	lna(0, false);
	hrc7000_power_on_init(&modem, bf_cal_tx_center(), MIC_GAIN_DB);
	modem.fm_tx_limit[0] = FM_TX_LIMIT_12K5;
	modem.fm_tx_limit[1] = FM_TX_LIMIT_25K;
	hrc7000_set_rf_tx_lead(&modem, RF_TX_LEAD);
#if CONFIG_DMR
	pa_keyup_init(&keyup_cfg[1], KEYUP_MAX_AHEAD_US, DAC_MAX);
#endif

	hrc_pin_out(PIN_FD_CS, true);
	hrc_pin_out(PIN_FD_CLK, false);
	rfbus_3w_attach(&fd_bus, &fd_bus_pins);
	if (BOARD_FM_AF_GATED) {
		fm_af_ready = false;
	}
	rf_detect();
	mode = RADIO_MODE_FM;
	if (BOARD_FM_AF_GATED) {
		fm_af_ready = true;
	}

	hrc_dmr_board_init(&modem, &dmr_board);
	hrc_audio_pcm_attach(&modem, speaker_pcm);
#if BOARD_DMR_AMP_GATE && CONFIG_DMR
	hrc_audio_pcm_watch(speaker_activity);
#endif
	hrc_fm_rx_attach(&modem);
#if CONFIG_APRS_AFSK
	hrc_afsk_attach(&modem, &afsk_board);
#endif
}

// Out of the receiver's sleep before anything else touches the FD6818: its 0x37 low-power word would stay otherwise
static void wake(void)
{
	if (asleep) {
		fd6818_rx_sleep(&fd, false, FD6818_MODE_FM);
		asleep = false;
	}
}

// Set-up B's two receive sub-audio words: DCS one pair, CTCSS and no tone the other
static void css_words(bool dcs)
{
	if (rf_b) {
		fd6818_write(&fd, FD_REG_CSS_A, dcs ? 0x9608u : 0x8608u);
		fd6818_write(&fd, FD_REG_CSS_B, dcs ? 0x9890u : 0x1890u);
	}
}

static void set_mode(radio_mode_t m)
{
	wake();
	if (m == mode) {
		return;
	}
	if (BOARD_FM_AF_GATED) {
		fm_af_ready = false;	// the mode table owns 0x47 even if a beep ends during the switch
	}
	if (m == RADIO_MODE_DMR && CONFIG_DMR) {
		fd6818_set_mode(&fd, FD6818_MODE_DMR);	// the FM channel's receive tone off (0x51 would key it on the 4FSK)
		css_words(false);
		hrc_dac_b_power(true);	// FM receive powers DAC B down; DMR needs it (hardware-dm32.md 3.8)
		hrc7000_dmr_enter(&modem, hrc7000_mod_bias(bf_cal_tx_center(), bf_cal_modcal(rx_hz)), MIC_GAIN_DB);
		if (!rf_b) {	// set-up B keeps its own words (0x48 = 0xB2FF) and the default gain
			hrc7000_wr(&modem, C7_RF_MODE, (hrc7000_rd(&modem, C7_RF_MODE) & ~C7_RF_MODE_AF_GAIN) | C7_AF_GAIN_A);
		}
		mode = RADIO_MODE_DMR;
		hrc_dmr_enter();
	} else {
		dmr_disarm();
		hrc_dmr_leave();
		pa_off();
		fd6818_set_mode(&fd, FD6818_MODE_FM);
		hrc7000_fm_idle(&modem);
		hrc7000_wr(&modem, C7_RF_MODE, (hrc7000_rd(&modem, C7_RF_MODE) & ~C7_RF_MODE_AF_GAIN) | C7_AF_GAIN_INIT);	// FM as at start-up
		mode = RADIO_MODE_FM;
#if BOARD_DMR_AMP_GATE && CONFIG_DMR
		// A beep can keep the same PCM route across a digital to FM change.
		uint32_t irq = hrc_irq_save();
		speaker_activity(true);
		hrc_irq_restore(irq);
#endif
		if (BOARD_FM_AF_GATED) {
			fm_af_ready = true;
		}
	}
#ifdef BOARD_VOLUME_HEADER
	vol_apply();		// the mode tables wrote 0x48 back to 0xBBBF
#endif
	have_rx = false;	// the next rx() retunes everything
}

// FM (or DMR) receive, or AM in FM mode: the same set-up, only the FD6818's AF output differs. keep (the end of a DMR
// transmission, dmr_tx_end): the burst switch already put the FD6818 in RX; on the same channel it stays as it is
static bool rx_tune(uint32_t hz, radio_bw_t bw, const subtone_t *tone, bool am, bool keep)
{
	if (!board_tetra_in_band(hz) || (am && mode != RADIO_MODE_FM)) {	// the core keeps the other modes to the bands in force
		return false;
	}
	dmr_disarm();	// a retune ends DMR TX (the hotspot's rx() disarms too)
	bool back = keep && mode == RADIO_MODE_DMR && have_rx && hz == rx_hz && !asleep;
	wake();
	fm_key_down();
	pa_off();
	lna(hz, true);
	if (back) {
		// receiving already
	} else if (mode == RADIO_MODE_DMR) {
		fd6818_set_freq(&fd, dmr_rx_hz(hz));
		fd6818_set_bandwidth(&fd, dmr_bw());
		fd6818_set_state(&fd, FD6818_STATE_RX);
#if CONFIG_TETRA && CONFIG_AIR
		if (raw_rx)
			tap_gain(RAW_AGC_NOW);	// another carrier's level: from full again, or a search misses weak cells
#endif
	} else {
		fd6818_set_freq(&fd, synth_hz(hz));
#if CONFIG_AM_RX
		fd6818_set_bandwidth(&fd, am ? FD6818_BW_AM : fm_bw_reg(bw));
#else
		(void)am;
		fd6818_set_bandwidth(&fd, fm_bw_reg(bw));
#endif
		fd6818_set_state(&fd, FD6818_STATE_RX);
		hrc_dac_b_power(false);
		hrc7000_fm_rx(&modem, bw == RADIO_BW_25K);
		hrc7000_audio_bits(&modem, 0, C7_AUDIO_FM_PLAY);	// FM plays on the analog path (speaker_source)
		// The FD6818 detects the tone on its own demodulated audio: the C7000's detector gets no audio while the
		// FD6818 plays FM to the speaker (hardware-dm32.md 8.4)
		fd6818_set_rx_tone(&fd, fd_tone(tone != NULL ? tone->type : TONE_NONE), tone != NULL ? tone->value : 0);
		css_words(tone != NULL && (tone->type == TONE_DCS || tone->type == TONE_DCS_INV));
#if CONFIG_AM_RX
		fd6818_set_am(&fd, am);	// every AM tune: full gain again for the new channel; FM: AM off
#endif
#ifdef BOARD_VOLUME_HEADER
		vol_apply();
#endif
	}
	rx_hz = hz;
	rx_bw = bw;
	rx_tone = tone != NULL ? *tone : (subtone_t){ TONE_NONE, 0 };
	have_rx = true;
	transmitting = false;
	rx_gate();
	speaker_source();
	return true;
}

static bool rx(uint32_t hz, radio_bw_t bw, const subtone_t *tone)
{
	return rx_tune(hz, bw, tone, false, false);
}

#if CONFIG_AM_RX
// Air band AM (docs/spec/airband-and-broadcast.md 3.3, hardware-dm32.md 8.7): FM receive with the FD6818's AM set-up
// (its narrowest filter, the AF output on the AM demodulator, the gain loop). speaker_source routes the demodulated
// audio to the speaker; no sub-audio. The 108-136 MHz signal comes in through the VHF LNA
static bool rx_am(uint32_t hz, radio_bw_t bw)
{
	return rx_tune(hz, bw, NULL, true, false);
}
#endif

// Back on the frequency, mode and demodulator the receiver had (after a transmission or the receiver's sleep); keep as
// in rx_tune
static void retune(bool keep)
{
	subtone_t t = rx_tone;
	rx_tune(rx_hz, rx_bw, &t, fd6818_am_on(&fd), keep);
}

// The PA drive set over the debug link for the next transmission (power calibration; hal_radio_t.tx_drive), 0 = the
// level's. Any task sets it; tx_off clears it
static volatile uint16_t drive_override;

// A power level's PA drive at the TX frequency from this radio's own calibration rows (power_levels.h,
// hardware-dm32.md 11.4)
static uint16_t level_drive(uint32_t hz, uint8_t level)
{
	return dm32_level_drive_at(hz, level);
}

#if CONFIG_DMR
// The key-up drives from the cal table at the TX frequency (radio/pa_keyup.h), before the RF task is armed
static void keyup_plan(uint32_t hz)
{
	uint16_t top = 0u;
	for (uint8_t l = 0u; l < board.power_count; l++) {
		uint16_t v = level_drive(hz, l);
		top = v > top ? v : top;
	}
	pa_keyup_select(&keyup_cfg[hz >= UHF_FROM_HZ ? 1 : 0]);
	// The anchor: the knee (ramp_floor, set by tx() first), at the PA's turn-on, which the lift is a part of
	ku = pa_keyup_plan(tx_drive, top, ramp_floor);
}
#endif

static bool tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tone)
{
	if (!board_in_band(hz, true) || rf_unlocked || (BOARD_FACTORY_CAL_REQUIRED && !bf_cal_valid())) {
		return false;
	}
	wake();
	tx_uhf = hz >= UHF_FROM_HZ;
	tx_drive = level_drive(hz, power);
	ramp_floor = dm32_knee_drive(level_drive(hz, 0u));
	if (drive_override != 0u) {
		tx_drive = drive_override;
	}
#if CONFIG_DMR
	if (mode == RADIO_MODE_DMR) {
		keyup_plan(hz);
	}
#endif
	tx_hz = hz;
	write_mod_bias(hz);
	// DMR keeps listening on the RX frequency until a burst (burst_on retunes per burst); on a split channel the
	// synthesizer on the TX frequency here left the radio deaf to the repeater's downlink
	fd6818_set_freq(&fd, synth_hz(mode == RADIO_MODE_DMR && have_rx ? rx_hz : hz));
	hrc_dac_b_power(true);
	transmitting = true;
	rx_gate();	// closed before the FD6818 switches to TX
	if (mode == RADIO_MODE_DMR) {
		// 8.5 "Enter DMR TX": the PA select and drive wait for each burst's sequence. Between bursts the radio
		// receives: the FD6818 in RX and the LNA on until the RF task switches to the first burst (burst_on). In TX
		// here, the hotspot, which keys to listen, heard nothing until its first burst
		if (!BOARD_PATH_PIN_BY_MODE) {
			hrc_pin_write(PIN_MIC_PATH, false);
		}
		lna(have_rx ? rx_hz : hz, true);
		fd6818_set_bandwidth(&fd, fd.variant->bw_dmr);
		fd6818_set_state(&fd, FD6818_STATE_RX);
		dmr_keyed = true;
#if CONFIG_DMR
		hrc_rfburst_arm();
#endif
	} else {
		lna(hz, false);
		fd6818_set_rx_tone(&fd, FD6818_TONE_NONE, 0);	// 0x51's enable would add the FD6818's tone to the C7000's
		fd6818_fm_tx_prepare(&fd);
		if (bf_cal_valid()) {
			// The band's calibration byte; without calibration the variant's word stays. The next rx() puts the
			// band word back (fd6818_set_freq)
			fd6818_fm_tx_cal(&fd, bf_cal_tx_byte(hz, BF_ROW_REG40));
		}
		tx_wide = bw == RADIO_BW_25K;
		hrc7000_set_subtone(&modem, true, c7_tone(tone != NULL ? tone->type : TONE_NONE),
			tone != NULL ? tone->value : 0);	// before FM_PTT: the modem takes the DCS code then
		hrc7000_fm_tx(&modem, tx_wide);
		if (!BOARD_PATH_PIN_BY_MODE) {
			hrc_pin_write(PIN_MIC_PATH, true);
		}
		fd6818_set_bandwidth(&fd, fm_bw_reg(bw));
		fd6818_set_state(&fd, FD6818_STATE_TX);
		fd6818_tx_audio(&fd, true);
		if (rf_b) {
			hal_delay_ms(1);
		}
		// Up on the ramp from its start (power_levels.h): a step of the drive came up in 0.09 ms with 2 dB of overshoot
		// where the PA loop is fast (the top of the UHF band)
		pa_select();
		DAC_DATA_B = dm32_ramp_start(tx_drive, ramp_floor, DM32_UP_START_PCT);
		pa_ramp(true, DM32_UP_START_PCT, DM32_UP_CRAWL_STEPS, DM32_UP_CRAWL_US, DM32_UP_RISE_STEPS, DM32_UP_RISE_US);
	}
	ring_play();
#if CONFIG_LORA_TX
	if (lora_kept_len != 0u && mode == RADIO_MODE_FM) {
		transmitting = true;
		hal_delay_ms(100);
		lora_play();
	}
#endif
	return true;
}

static void tx_end(bool keep)
{
	dmr_disarm();
	fm_key_down();
	pa_off();
	fd6818_tx_audio(&fd, false);
#if CONFIG_APRS_AFSK
	if (afsk_tx) {
		hrc_afsk.tx_stop();	// the core stops the tones first; this is the safety net
	}
#endif
	if (mode == RADIO_MODE_FM) {
		hrc7000_fm_idle(&modem);
	}
	transmitting = false;
	ring_play();
	if (have_rx) {
		retune(keep);
	}
}

static void tx_off(void)
{
	tx_tone_side(false);
	tx_end(false);
	drive_override = 0u;
}

static uint16_t drive_level(uint32_t hz, uint8_t level)
{
	return board_in_band(hz, true) ? level_drive(hz, level) : 0u;
}

static bool drive_set(uint16_t drive)
{
	if (drive > 4095u) {	// DAC B is 12 bits
		return false;
	}
	drive_override = drive;
	return true;
}

// hrc_dmr_board_t.tx_end: the burst switch left the FD6818 receiving
static void dmr_tx_end(void)
{
	tx_end(true);
}

// FM TX tone (1750 Hz burst, roger beep, Morse): the modem's DTMF sender as a single tone (modem-hrc7000.md 8.3).
// hrc7000_fm_idle() at the end of the transmission gives the microphone back
// The DCS turn-off tail, from the modem (modem-hrc7000.md 8.2); the core holds the carrier for it
static bool tx_tail(bool on)
{
	if (!transmitting || mode != RADIO_MODE_FM) {
		return false;
	}
	return hrc7000_tx_tail(&modem, on);
}

static bool tx_tone(uint16_t hz)
{
	if (!transmitting || mode != RADIO_MODE_FM) {
		return false;
	}
	hrc7000_tx_tone(&modem, hz, hrc7000_dtmf_dev(tx_hz, tx_wide));
	return true;
}

// The sidetone: the codec plays the modem's tone, the speaker listens to the codec (speaker_source: not receiving)
static void tx_tone_side(bool on)
{
	if (on && (!transmitting || mode != RADIO_MODE_FM)) {
		return;
	}
	uint32_t s = hrc_irq_save();
	if (on) {
		hrc7000_tx_tone_side(&modem, true);
		amp(AMP_SIDE, true);
	} else {
		amp(AMP_SIDE, false);
		hrc7000_tx_tone_side(&modem, false);
	}
	hrc_irq_restore(s);
}

static bool tx_tone_key(bool down)
{
	if (!transmitting || mode != RADIO_MODE_FM || !modem.tone_on) {
		return false;
	}
	hrc7000_tx_tone_key(&modem, down);
	return true;
}

#if CONFIG_DTMF
// DTMF (radio-features.md 3.7): the same sender with the digit's two tones at the tone deviation
static bool tx_dtmf(char digit)
{
	if (!transmitting || mode != RADIO_MODE_FM) {
		return false;
	}
	return hrc7000_tx_dtmf(&modem, digit, hrc7000_dtmf_dev(tx_hz, tx_wide));
}
#endif

static void status(radio_status_t *st)
{
	uint16_t r67 = fd6818_read(&fd, FD_REG_RSSI);
	uint16_t r65 = fd6818_read(&fd, FD_REG_NOISE);
	last_rssi_raw = fd6818_rssi_raw(r67);
	last_noise_raw = r65 & 0xFFu;
	st->rssi_dbm = fd6818_rssi_dbm(r67);
	st->noise = fd6818_noise(r65);	// the chip's floor lifted above the core's squelch levels (fd6818.h)
#if CONFIG_AM_RX
	(void)fd6818_am_status(&fd, r65, r67, &st->rssi_dbm, &st->noise);	// AM: its own level and squelch value
#endif
#if CONFIG_TETRA && CONFIG_AIR && CONFIG_AM_RX
	if (tap_agc_at != 0) {
		st->rssi_dbm = (int16_t)(st->rssi_dbm + fd6818_agc_atten_db(&tap_agc));
		if (fd6818_agc_step_at(&tap_agc, r67, tap_agc_at, raw_rx ? TAP_HOLD_RAW_B : FD6818_AGC_HOLD))
			fd6818_write(&fd, FD6818_REG_GAIN, fd6818_agc_word(&tap_agc));
	}
#endif
	st->carrier = false;
	st->tone_ok = mode != RADIO_MODE_FM || fd6818_rx_tone_ok(&fd, fd_tone(rx_tone.type));
}

// The speaker hears one of two sources (PTB15, checked on the radio): 1 = the FD6818's audio output directly (FM
// receive), 0 = the HR_C7000's codec output (beeps, DMR voice). PTB15 = 1 also takes the FD6818's audio off the
// HR_C7000's ADC, so DMR receive finds no sync while it is high. PTB14 is driven as its complement, as on the other
// FD6818 board; during a transmission the TX path owns PTB14 (the microphone route).
//
// While APRS listens the HR_C7000 must hear the FD6818 all the time (its FM receive audio is what the demodulator
// gets, squelch open or not), so PTB15 stays 0 and an open squelch plays FM through the HR_C7000's own FM playback
// (AUDIO_CONTROL b6) and the codec instead
//
// BOARD_FM_AF_GATED: the mute comes before PTB15 turns to the codec, the unmute after it turns to the FD6818
static void speaker_source(void)
{
	dm32_audio_route_t r = dm32_audio_route((dm32_audio_state_t){
		.fm = mode == RADIO_MODE_FM, .transmitting = transmitting, .pcm = pcm_on, .rx_audio = rx_audio,
		.aprs_listen = aprs_listen,
#ifdef BOARD_VOLUME_HEADER
		.am_codec = fd6818_am_on(&fd),
#endif
	}, BOARD_PATH_PIN_BY_MODE, BOARD_FM_AF_GATED);
	// The wide tap owns 0x47 while it runs: it writes the wide or raw output there (wide_mode, air_raw) and the
	// board's mode is FM throughout, since set_mode() knows only DMR and FM. Muting the output from here would clear
	// the demodulator field of the word the tap just wrote and leave its listener with nothing to hear
#if CONFIG_AIR
	bool tap_af = wide_rx || raw_rx;
#else
	const bool tap_af = false;
#endif
	bool gate = BOARD_FM_AF_GATED && fm_af_ready && !transmitting && fd.bus != NULL && !tap_af;
	if (gate && !r.af_on) {
		fd6818_af_mute(&fd, true);
	}
	hrc_pin_write(PIN_SPK_SOURCE, r.fd6818_spk ? SPK_SOURCE_FD6818 : !SPK_SOURCE_FD6818);
	if (!transmitting) {
		hrc_pin_write(PIN_MIC_PATH, r.path_pin);
	}
	if (gate && r.af_on) {
		fd6818_af_mute(&fd, false);
	}
	if (mode == RADIO_MODE_FM && !transmitting) {
		uint32_t s = hrc_irq_save();	// the AUDIO_CONTROL shadow is shared with the audio task
		hrc7000_audio_bits(&modem, r.fm_play ? C7_AUDIO_FM_PLAY : 0, r.fm_play ? 0 : C7_AUDIO_FM_PLAY);
		hrc_irq_restore(s);
	}
}

#if CONFIG_APRS_AFSK
// APRS listens (hrc_afsk.c): the FD6818's audio stays on the HR_C7000's input, which also plays it to the speaker
static void aprs_listen_route(bool on)
{
	aprs_listen = on;
	rx_gate();	// before the source switch, as in audio()
	uint32_t s = hrc_irq_save();	// speaker_pcm runs speaker_source from the audio task
	if (rx_audio) {
		amp(AMP_RADIO, false);	// the source changes under an open squelch: no click
	}
#ifdef BOARD_VOLUME_HEADER
	vol_apply();
#endif
	audio(rx_audio);
	hrc_irq_restore(s);
}
#endif

// FD6818 AF must remain live for demodulation. Mute only the speaker during
// sustained quiet on a digital PCM route (hardware-dm36.md 9.2).
#define AMP_GATE_HOLD	8u	// 20 ms blocks, long enough to play the FIFO and bridge short gaps
static uint8_t amp_gate_quiet;

static void amp_pin(void)
{
	bool gate = BOARD_DMR_AMP_GATE && amp_gate_quiet == AMP_GATE_HOLD && amp_users == AMP_PCM;
#ifdef BOARD_VOLUME_HEADER
	gate = gate || vol_muted;	// step 0 gates the amplifier, whatever holds the speaker
#endif
	hrc_pin_write(PIN_AMP_EN, amp_users != 0 && !gate);
}

static void amp(uint8_t who, bool on)
{
	uint32_t s = hrc_irq_save();
	amp_users = on ? (uint8_t)(amp_users | who) : (uint8_t)(amp_users & ~who);
	if (BOARD_DMR_AMP_GATE && amp_users != AMP_PCM) {
		// A new call or another speaker owner starts with the amplifier on.
		amp_gate_quiet = 0;
	}
	amp_pin();
	hrc_irq_restore(s);
}

uint8_t dm32_amp_users(void)
{
	return amp_users;
}

#if BOARD_DMR_AMP_GATE && CONFIG_DMR
// The PCM task calls this with IRQs masked just before publishing the block.
// The first voice or beep wakes the amplifier ahead of its FIFO playback.
static void speaker_activity(bool active)
{
	bool muted = amp_gate_quiet == AMP_GATE_HOLD;
	if (active || mode != RADIO_MODE_DMR || transmitting || amp_users != AMP_PCM) {
		amp_gate_quiet = 0;
	} else if (!muted) {
		amp_gate_quiet++;
	}
	if (muted != (amp_gate_quiet == AMP_GATE_HOLD))
		amp_pin();
}
#endif

// Set-up B's 0x28 receive gate: open while the squelch is open or APRS listens. The APRS demodulator needs the FM
// audio with the squelch closed too, and with Mute APRS audio on the core holds audio() off on the APRS frequency
// (radio_sm.c, aprs_mute_hz). Closed in transmit. Worked out from the state at each change, and again after every FM
// tune: the first FM tune after DMR finds the DMR table's closed word (the FM table doesn't write 0x28), and the tune
// after a transmission finds the gate closed
static void rx_gate(void)
{
	if (rf_b && mode == RADIO_MODE_FM) {
		bool open = !transmitting && (rx_audio || aprs_listen);
		fd6818_write(&fd, FD_REG_RX_GATE, open ? FD_RX_GATE_OPEN : FD_RX_GATE_CLOSED);
	}
}

#ifdef BOARD_VOLUME_HEADER
static void vol_apply(void)
{
	if (fd.bus == NULL || asleep) {
		return;		// wake() and the next tune apply it
	}

	if (mode != RADIO_MODE_FM) {
		return;		// DMR: 0x48 is the level into the HR_C7000's demodulator, the mode table's (DMR voice uses the line out)
	}
	// AM is demodulated in the RF chip and monitored through the codec. Give its input a fixed reference
	// while the knob adjusts line out. A PCM listener retains its input calibration.
	unsigned step = fd6818_am_on(&fd) && !aprs_listen ? RADIO_VOLUME_DEFAULT : vol_step;
	fd6818_write(&fd, FD6818_REG_VOLUME, board_volume_fm(step, aprs_listen));
}

static void volume(uint8_t percent)
{
	uint8_t step = radio_volume_step_of(percent);
	if (volume_initialized && step == vol_step) {
		return;		// the knob reads the same step: no register writes
	}
	volume_initialized = true;
	vol_step = step;
	if (step == 0) {
		vol_muted = true;
		audio(rx_audio);	// the amplifier, before the gain falls
	}
	uint8_t code = hrc7000_dac_code(board_speaker_db(step));
	if (fd.bus != NULL) {
		hrc7000_set_dac_gain(&modem, code);
	} else {
		modem.dac_gain = code;	// before init(): its codec set-up writes the kept gain
	}
	if (!fd6818_am_on(&fd) || aprs_listen) {
		vol_apply();		// AM keeps its fixed input reference; the knob moved the line out
	}
	if (vol_muted && step != 0) {
		vol_muted = false;
		audio(rx_audio);
	}
}

#endif

static void audio(bool on)
{
	rx_audio = on;
	rx_gate();
#ifdef BOARD_VOLUME_HEADER
	on = on && !vol_muted;
#endif
	if (!on) {
		amp(AMP_RADIO, false);	// before the source switch, so the switch doesn't click
	}
	speaker_source();
	if (on) {
		amp(AMP_RADIO, true);
	}
}

// The codec plays the speaker PCM only outside a transmission: the HR_C7000 mixes its ring playback into the TX
// modulator, so a beep during DMR TX (the talk permit tone) put audio on the 4FSK and the bursts it overlapped lost
// their sync (checked on the SDR bench: the voice LC headers sent during the tone didn't decode). In DMR the gate in
// audio_pcm.c holds it off while the engine transmits; armed between bursts, the radio receives and beeps play (the
// talk permit before the first burst). In FM TX the microphone has the modulator
static void ring_play(void)
{
	bool on = (pcm_on && !(transmitting && mode != RADIO_MODE_DMR)) || afsk_tx;
	hrc_audio_pcm_ring(&modem, on);
}

// Speaker PCM (a beep, DMR voice): the codec plays the CPU's samples from the prompt FIFO, the speaker listens to the
// codec, and the PCM route owns the amplifier independently of squelch. The modem's own FM playback is not used
static void speaker_pcm(bool on)
{
	uint32_t s = hrc_irq_save();	// the AUDIO_CONTROL shadow is shared with the audio task
	if (on != pcm_on) {
		pcm_on = on;
		hrc7000_audio_bits(&modem, 0, on ? C7_AUDIO_FM_PLAY : 0);
		ring_play();
		// Off: the amplifier first, so the FD6818's squelched noise doesn't come through as the source switches back
		if (!on) {
			amp(AMP_PCM, false);
		}
		speaker_source();
		if (on) {
			amp(AMP_PCM, true);
		}
	}
	hrc_irq_restore(s);
}

#if CONFIG_APRS_AFSK
// APRS AFSK (hrc_afsk.c): during an FM transmission the prompt FIFO's audio goes to the modulator (the path that put
// beeps on DMR bursts, modem-hrc7000.md 8.4). In FM TX the microphone takes the analog FM path (0x2E = 1), which
// muting the codec's microphone doesn't reach, so the voice rode on the tones (#828). While the tones play the
// microphone goes to the DMR path (0x2E = 0) as well, where the codec mute holds it. The FD6818's own audio input
// stays on: the tones reach the modulator through it. False when the radio isn't transmitting FM
static bool afsk_tx_route(bool on)
{
	if (on && (!transmitting || mode != RADIO_MODE_FM)) {
		return false;
	}
	afsk_tx = on;
	hrc7000_codec_mute(&modem, on, false);
	if (!BOARD_PATH_PIN_BY_MODE) {
		hrc_pin_write(PIN_MIC_PATH, !on);
	}
	ring_play();
	return true;
}
#endif

#if CONFIG_BCAST_FM
// The broadcast receiver's audio (hrc_bcast.h audio_path) needs the amplifier. The core mutes the channel's audio
// while it plays, so the speaker source stays on the codec, which is silent then
void dm32_bcast_audio(bool on)
{
	amp(AMP_BCAST, on);
}
#endif

char dm32_rf_setup(void)
{
	return rf_unlocked ? '-' : rf_b ? 'B' : 'A';
}

void dm32_radio_diag(dm32_radio_diag_t *d)
{
	d->rssi_raw = last_rssi_raw;
	d->noise_raw = last_noise_raw;
	d->fm_noise = hrc7000_fm_noise(&modem);
	d->fd_writes = fd_bus.bus.writes;
	d->rf_setup = rf_unlocked ? '-' : rf_b ? 'B' : 'A';
}

// Receiver battery saving (FM receive only, the radio's own sequence: hardware-dm32.md 8.8): FD6818 idle with its
// low-power 0x37 word and the LNA supply off; waking retunes with rx(). The HR_C7000 keeps its clocks
static void rx_sleep(bool sleep)
{
	if (mode != RADIO_MODE_FM || transmitting || !have_rx || sleep == asleep) {
		return;
	}
	if (sleep) {
		fd6818_rx_sleep(&fd, true, FD6818_MODE_FM);
		lna(rx_hz, false);
		asleep = true;
	} else {
		retune(false);
	}
}

// The debug link's CHIP_REG (board.chip_reg, hardware-dm32.md 8.1): chip 0 is the FD6818, page 0 only, registers
// 0x00-0x7F (bit 7 of the address is the read flag). Straight on the bus: the driver's copies of the state and bandwidth
// words don't follow a write, and its next set-up overwrites it. A frame is atomic (rfbus.h), so the radio task's
// frames and this one don't mix. Chip 1 is the HR_C7000 modem's register block: page and register the offset's high
// and low byte, a word's (modem-hrc7000.md), up to 0xFFC; its next set-up overwrites a write too
bool dm32_chip_reg(uint8_t chip, uint8_t page, uint8_t reg, uint32_t *val, bool write)
{
	if (chip == 1) {
		uint32_t off = (uint32_t)page << 8 | reg;

		if (page > 0x0Fu || (reg & 3u) || modem.regs == NULL)
			return false;
		if (write)
			hrc7000_wr(&modem, off, *val);
		*val = hrc7000_rd(&modem, off);
		return true;
	}
	if (chip != 0 || page != 0 || reg > 0x7Fu || (write && *val > 0xFFFFu) || fd.bus == NULL) {
		return false;	// fd.bus: not attached yet (radio init)
	}
	if (write) {
		rfbus_write(fd.bus, reg, (uint16_t)*val);
	}
	*val = rfbus_read(fd.bus, reg);
	return true;
}

// Digital gain on the mic PCM before the AMBE+2 encoder (hal_radio_t.mic_pcm_db, with the core's limiter). Measured
// off air: speech from this radio's AMBE+2 encoder decoded at -31 dBFS (rms of the loudest 30 % of 100 ms blocks)
// against -18 dBFS for another maker's handheld decoded the same way, while the encoder itself reaches full scale (a
// speech clip on DMR). 12 dB brings normal speech to about that radio's level. Digital rather than the codec's
// analogue gain (GCR_ADCL, 11 dB): that register also feeds the VOX meter and every other use of the mic ADC, and a
// 16-bit PCM at -31 dBFS still has 60 dB and more over its quantization, so the analogue gain buys nothing audible
#define MIC_PCM_DB		12

#if CONFIG_OOK
// OOK remote controls (hal_radio_t.ook_start, docs/spec/ook.md): the band's PA select keys the carrier, the drive and
// the exciter left as the transmission has them. How much later the PA falls than it rises is not measured yet
static void ook_key(bool on)
{
	hrc_pin_write(tx_uhf ? PIN_UHF_PA : PIN_VHF_PA, on);
}

static const hrc_ook_board_t ook_board = { .key = ook_key, .fall_us = 0u };

static bool ook_start(const uint8_t *chips, uint16_t nchips, uint16_t te_us)
{
	return transmitting && mode == RADIO_MODE_FM && hrc_ook_start(&ook_board, chips, nchips, te_us);
}

// The bench test (hal_radio_t.tx_ook), to choose the switch: 1 the PA select, 2 the FD6818's TX state, 4 the drive
static void ook_level(uint8_t how, bool on)
{
	if (how & 1u)
		ook_key(on);
	if (how & 2u)
		fd6818_set_state(&fd, on ? FD6818_STATE_TX : FD6818_STATE_IDLE);
	if (how & 4u)
		DAC_DATA_B = on ? tx_drive : 0u;
}

static bool tx_ook(const uint8_t *bits, uint16_t nbits, uint16_t te_us, uint8_t how, uint8_t repeats, uint16_t gap_us)
{
	uint8_t sw = how & 7u;

	if (!transmitting || mode != RADIO_MODE_FM || hrc_ook_running() || sw == 0u || nbits == 0u || te_us < 20u)
		return false;
	for (uint8_t rep = 0; rep < repeats; rep++) {
		uint32_t t = hrc_cycles();
		for (uint16_t i = 0; i < nbits; i++) {
			ook_level(sw, ((bits[i >> 3] >> (7u - (i & 7u))) & 1u) != 0u);
			t += te_us * 84u;
			while ((int32_t)(hrc_cycles() - t) < 0) {
			}
		}
		ook_level(sw, false);
		hal_delay_us(gap_us);
	}
	ook_level(sw, true);
	return true;
}
#endif

#if CONFIG_LORA_TX
// The FD6818's DCS generator with a constant code is a steady level into the modulator, down to DC, and 0x40 scales it:
// b11:8 an exponent, b7:0 a mantissa, b13:12 the sign (3 up, 1 down). 25.159 Hz a unit at gain 127, linear past 77 kHz
// each way (measured with an SDR at 433.775 MHz). The synthesizer stays locked and the phase continuous
#define LORA_FD_DCS_CODE	0x0FFFu
#define LORA_FD_DCS_ON		0x887Fu		// b15 on, b11 24 bits, the gain
#define LORA_MHZ_PER_UNIT	25184u		// sweeping, 0.1 % above the steady 25159
// Set-up B's chip does the same with the sign the other way round (1 up, 3 down) and less for a unit (measured with an
// SDR at 433.775 MHz, the same steady and sweeping, linear to 100 kHz)
#define LORA_MHZ_PER_UNIT_B	24407u
#define LORA_STEP_US		190u
#define LORA_PTT_US		60000u
#define LORA_EDGE_US		8u	// waited with the interrupts off

static uint32_t lora_unit(void) { return rf_b ? LORA_MHZ_PER_UNIT_B : LORA_MHZ_PER_UNIT; }

static uint16_t lora_dev_word(int32_t hz)
{
	uint32_t u = (uint32_t)((uint64_t)(uint32_t)(hz < 0 ? -hz : hz) * 256000u / lora_unit());	// 1/256 unit
	uint8_t e = 8;

	while (e < 15u && u >= 512u * 256u) {
		u >>= 1;
		e++;
	}
	while (e > 0u && u < 256u * 256u) {
		u <<= 1;
		e--;
	}
	u = (u + 128u) >> 8;
	u = u < 256u ? 256u : u > 511u ? 511u : u;
	return (uint16_t)(((hz < 0) != rf_b ? 0x1000u : 0x3000u) | (uint32_t)e << 8 | (u & 0xFFu));
}

static int32_t lora_dev_hz16(uint16_t w)	// the word's frequency, 1/16 Hz
{
	int32_t v = (int32_t)(((uint64_t)(256u + (w & 0xFFu)) << (w >> 8 & 15u)) * lora_unit() / 16000u);
	return !(w & 0x2000u) != rf_b ? -v : v;
}

static bool tx_lora(const uint8_t *p, uint8_t len)
{
	bool was = lora_sent;

	lora_kept_len = 0;
	lora_sent = false;
	if (len == 0u)
		return was;
	if (len < 2u || len > sizeof lora_kept)
		return false;
	memcpy(lora_kept, p, len);
	lora_kept_len = len;
	return true;
}

// The kept packet, on the carrier just keyed. Each step corrects the phase the last ones left (the word's rounding,
// another task's turn)
static void lora_play(void)
{
	static uint16_t syms[LORA_SYMS_MAX];
	uint16_t n = lora_symbols(lora_kept, lora_kept_len, syms);

	lora_kept_len = 0;
	uint16_t r40 = fd6818_read(&fd, FD6818_REG_BAND_B), r51 = fd6818_read(&fd, FD6818_REG_SUBAUDIO);
	uint16_t r07 = fd6818_read(&fd, FD6818_REG_CTCSS_FREQ);
	// The modem's own FM (the microphone, on the reference too) off
	hrc_pin_write(PIN_MIC_PATH, false);
	hrc7000_wr(&modem, C7_FM_PTT, 0);
	fd6818_tx_audio(&fd, false);
	fd6818_write(&fd, FD6818_REG_BAND_B, lora_dev_word(-62500));
	fd6818_write(&fd, FD6818_REG_CTCSS_FREQ, 0x0AD7);
	fd6818_write(&fd, FD6818_REG_DCS_CODE, LORA_FD_DCS_CODE);
	fd6818_write(&fd, FD6818_REG_DCS_CODE, 0x8000u | LORA_FD_DCS_CODE);
	fd6818_write(&fd, FD6818_REG_SUBAUDIO, LORA_FD_DCS_ON);
	// The audio path takes some 200 ms to come to rest after the mute: 300 Hz of it at this deviation
	hal_delay_ms(250);

	UBaseType_t prio = uxTaskPriorityGet(NULL);
	vTaskPrioritySet(NULL, configMAX_PRIORITIES - 1);	// another task's turn costs the chirp
	const uint32_t air = lora_air_us(n) * 16u, step = LORA_STEP_US * 16u;	// 1/16 us
	uint32_t t0 = hrc_cycles(), t = 0, due = 0, phase = 0;
	int32_t set = lora_dev_hz16(lora_dev_word(-62500));
	bool up = false;		// PTT was seen up: a line held low by the cable is no press
	uint32_t high = 0, fed = 0;
	while (transmitting && due < air) {
		// The word first, then its moment to the cycle: where a chirp folds, 125 kHz away, 4 us are half a turn
		uint32_t end = due + step < air ? due + step : air - 1u;
		int32_t ff = lora_offset_hz(syms, n, (due + (end - due) / 2u) / 16u);
		uint32_t ahead = (uint32_t)(((int64_t)ff * step * 17592186) >> 16);
		int32_t err = (int32_t)(lora_phase(syms, n, end) - phase - ahead);	// cycles / 2^32
		int32_t hz = ff + (int32_t)((int64_t)err * 1000000 / (int32_t)LORA_STEP_US >> 32);
		uint16_t w = lora_dev_word(hz > 75000 ? 75000 : hz < -75000 ? -75000 : hz);
		int32_t next = lora_dev_hz16(w);
		uint32_t irq;

		for (;;) {
			irq = hrc_irq_save();
			t = (hrc_cycles() - t0) / 21u * 4u;
			if (t + LORA_EDGE_US * 16u >= due)
				break;
			hrc_irq_restore(irq);
		}
		while (t < due)
			t = (hrc_cycles() - t0) / 21u * 4u;
		fd6818_write(&fd, FD6818_REG_BAND_B, w);
		hrc_irq_restore(irq);
		if (hrc_pin_read(PIN_PTT)) {
			up = true;
			high = t;
		} else if (up && t - high >= LORA_PTT_US * 16u) {
			break;		// PTT: the user's turn. Longer than a character of the serial line it shares
		}
		// set until t, next from there to the step's end. 2^32 / 1e6 / 256
		phase += (uint32_t)(((int64_t)set * (int64_t)(t - due) * 1099512) >> 16);
		phase += (uint32_t)(((int64_t)next * (int64_t)(due + step - t) * 1099512) >> 16);
		set = next;
		due += step;
		if (t - fed >= 500000u * 16u) {
			fed = t;
#if CONFIG_WATCHDOG
			watchdog_kick(hal_millis());	// no idle task meanwhile: a packet over 3 s restarted the radio
#endif
		}
	}
	lora_sent = due >= air;
	if (lora_sent)			// the last step
		hal_delay_us(LORA_STEP_US);
	vTaskPrioritySet(NULL, prio);
	fd6818_write(&fd, FD6818_REG_SUBAUDIO, r51);
	fd6818_write(&fd, FD6818_REG_CTCSS_FREQ, r07);
	fd6818_write(&fd, FD6818_REG_BAND_B, r40);	// the carrier stays until the key is up, unmodulated
}
#endif

const hal_radio_t dm32_radio = {
	.mic_pcm_db = MIC_PCM_DB,
	.init = init,
	.set_mode = set_mode,
	.rx = rx,
	.tx = tx,
	.tx_off = tx_off,
	.dmr_tx_end = hrc_dmr_tx_end,
	.tx_tone = tx_tone,
	.tx_tail = tx_tail,
	.tx_tone_key = tx_tone_key,
	.tx_tone_side = tx_tone_side,
#if CONFIG_DTMF
	.tx_dtmf = tx_dtmf,
#endif
	.rx_sleep = rx_sleep,
#if CONFIG_AM_RX
	.rx_am = rx_am,
#endif
	.status = status,
	.audio = audio,
#ifdef BOARD_VOLUME_HEADER
	.volume = volume,
	.volume_pcm = true,	// the line out gain scales DMR voice and beeps
#else
	.volume = NULL,
#endif
#if CONFIG_REF_TRIM
	.ref_trim = ref_trim,
#endif
	.tx_drive_level = drive_level,
	.tx_drive = drive_set,
#if CONFIG_OOK
	.tx_ook = tx_ook,
	.ook_start = ook_start,
	.ook_stop = hrc_ook_stop,
#endif
#if CONFIG_LORA_TX
	.tx_lora = tx_lora,
#endif
};

// The shared PTT line's gate trusts no new press while this is set (drivers/input/sharedptt)
bool dm32_radio_transmitting(void)
{
	return transmitting;
}
