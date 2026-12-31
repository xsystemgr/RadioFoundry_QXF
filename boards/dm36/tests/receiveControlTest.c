// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 lyra XE1POC (changes)
// Run the board's mode switch with a beep completion injected immediately after the RF table writes register 0x47.
#include <assert.h>
#include <stdio.h>
#include "platform.h"
#include "dm32.h"

static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t s) { (void)s; }
static uint32_t dac;
#define hrc_irq_save irq_save
#define hrc_irq_restore irq_restore
#undef DAC_DATA_B
#define DAC_DATA_B dac
#include "../../dm32/radio_dm32.c"

#include "../bands.h"
const board_t board = { .bands = bands, .band_count = sizeof(bands) / sizeof(bands[0]) };
static const fd6818_variant_t variant = { .bw_fm_12k5 = 0x4048 };
static uint32_t regs[0x600 / 4];
static uint8_t buf[0xA00];
static uint16_t af, adc, rf_volume;
static bool end_beep, amplifier, source_pin;
static unsigned rf_volume_writes;
static uint8_t dac_register(void) { return buf[C7_CODEC + C7_CODEC_GCR_DACL]; }

void hal_delay_us(uint32_t us) { (void)us; }	// the bit-banged RF bus, which this test's writes don't time
// Reaching the baseband descriptor keeps all of it, so the platform's sampling ends up linked too
bool hrc_tap_start(void) { return false; }
bool hrc_wide_start(hal_baseband_wide_fn_t fn, void *ctx) { (void)fn; (void)ctx; return false; }
uint16_t hrc_tap_read(int16_t *s, uint16_t max) { (void)s; (void)max; return 0; }
void hrc_tap_stop(void) { }
uint32_t hrc_tap_time(void) { return 0; }
uint32_t hrc_air_now_us(void) { return 0; }
// The tap's own gain loop, which takes the chip down off a strong cell; this test is about the paths around it
void fd6818_agc_reset(fd6818_agc_t *a) { (void)a; }
uint16_t fd6818_agc_word(const fd6818_agc_t *a) { (void)a; return 0; }
uint8_t fd6818_agc_atten_db(const fd6818_agc_t *a) { (void)a; return 0; }
bool fd6818_rx_gain_word(const fd6818_variant_t *v, uint32_t freq_10hz, uint16_t *word)
{
	(void)v; (void)freq_10hz; (void)word;
	return false;
}
void fd6818_set_am(fd6818_t *d, bool am) { d->am = am; }
void fd6818_set_freq(fd6818_t *d, uint32_t hz) {}
void fd6818_set_bandwidth(fd6818_t *d, uint16_t bw) {}
void fd6818_set_state(fd6818_t *d, uint16_t state) {}
void fd6818_set_rx_tone(fd6818_t *d, fd6818_tone_t type, uint16_t value) {}
bool fd6818_pll_locked(fd6818_t *d, uint32_t timeout_ms) { return true; }
bool fd6818_receiving_at(const fd6818_t *d, uint32_t hz) { return true; }

void fd6818_set_mode(fd6818_t *dev, fd6818_mode_t next)
{
	uint16_t table_af = next == FD6818_MODE_DMR ? 0x6943 : 0x6042;
	af = table_af;
	if (end_beep) {
		assert(pcm_on);
		speaker_pcm(false);
		assert(af == table_af);
	}
}

void fd6818_af_mute(fd6818_t *dev, bool mute) { af = mute ? 0x6042 : 0x6142; }
uint16_t fd6818_read(fd6818_t *dev, uint8_t reg) { (void)dev; (void)reg; return 0; }
// The driver's own lookup is covered by fd6818Test; here it only has to answer for this board's table, whose DMR
// level is lower than the set-up's default
uint16_t fd6818_dmr_reg(const fd6818_t *dev, uint8_t reg, uint16_t def)
{
	(void)dev;
	return reg == FD6818_REG_VOLUME ? 0xB2F8u : def;
}
void fd6818_write(fd6818_t *dev, uint8_t reg, uint16_t val)
{
	if (reg == FD6818_REG_VOLUME) {
		rf_volume = val;
		rf_volume_writes++;
	} else if (reg != FD6818_REG_AFC && reg != FD6818_REG_GAIN) {
		assert(reg == FD_REG_RX_GATE && (val == FD_RX_GATE_OPEN || val == FD_RX_GATE_CLOSED));
	}
}
void fd6818_rx_sleep(fd6818_t *dev, bool sleep, fd6818_mode_t m) {}
void hrc_audio_pcm_ring(hrc7000_t *d, bool on) {}
void hrc_pin_write(uint8_t pin, bool level)
{
	if (pin == PIN_AMP_EN)
		amplifier = level;
	if (pin == PIN_SPK_SOURCE)
		source_pin = level;
}
void hrc_dac_b_power(bool on) {}
void hrc_dmr_enter(void) {}
void hrc_dmr_leave(void) {}
void hrc_rfburst_disarm(void) {}
bool hrc_rfburst_armed(void) { return false; }
uint8_t bf_cal_tx_center(void) { return 128; }
uint16_t bf_cal_modcal(uint32_t hz) { return 0; }

void hrc_adc_init(void) {}
void hrc_pin_in(uint8_t pin) {}
void hrc_pin_out(uint8_t pin, bool on) {}
uint32_t hal_millis(void) { return 0; }
uint16_t hrc_adc_read(uint8_t ch) { assert(ch == KNOB_ADC_CH); return adc; }

static void test_mode_change(void)
{
	fd.bus = &fd_bus.bus;
	rx_audio = true;
	set_mode(RADIO_MODE_DMR);
	set_mode(RADIO_MODE_FM);
	speaker_pcm(true);
	assert(af == 0x6042);
	end_beep = true;
	set_mode(RADIO_MODE_DMR);
	end_beep = false;
	assert(!pcm_on && af == 0x6943);
	speaker_pcm(true);
	speaker_pcm(false);
	assert(af == 0x6943);
	speaker_pcm(true);
	end_beep = true;
	set_mode(RADIO_MODE_FM);
	end_beep = false;
	assert(!pcm_on && af == 0x6042);
	speaker_pcm(true);
	speaker_pcm(false);
	assert(af == 0x6142);
}

static void test_aprs_receive_mute(void)
{
	for (unsigned muted = 0; muted < 2; muted++) {
		vol_muted = muted;
		audio(true);
		assert(amplifier == !muted);
		aprs_listen_route(true);
		assert(amplifier == !muted && af == 0x6142);
		aprs_listen_route(false);
		assert(amplifier == !muted && af == 0x6142);
	}
	audio(false);
	aprs_listen_route(true);
	assert(!amplifier && af == 0x6142);
	aprs_listen_route(false);
	assert(!amplifier && af == 0x6042);
}

static void test_volume_knob(void)
{
	// Endpoints, calibration knots, interpolation on both slopes, and saturation above the last knot.
	static const struct { uint16_t raw; int percent; } points[] = {
		{ 0, 0 }, { 29, 12 }, { 43, 18 }, { 57, 25 }, { 86, 37 }, { 114, 50 }, { 178, 56 },
		{ 243, 62 }, { 387, 75 }, { 459, 81 }, { 532, 87 }, { 671, 99 }, { 672, 100 }, { 1023, 100 },
	};
	for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
		adc = points[i].raw;
		assert(board_power.volume() == points[i].percent);
	}
	int previous = 0;
	for (adc = 0; adc <= 1023; adc++) {
		int now = board_power.volume();
		assert(now >= previous && now <= previous + 1 && now <= 100);
		previous = now;
	}
}

static void quiet_blocks(unsigned n)
{
	while (n--)
		speaker_activity(false);
}

static void test_quiet_receive(void)
{
	set_mode(RADIO_MODE_DMR);
	audio(false);
	volume(50);
	quiet_blocks(20);
	assert(!amplifier);
	speaker_pcm(true);
	assert(amplifier);
	unsigned before = rf_volume_writes;
	quiet_blocks(7);
	assert(amplifier);
	speaker_activity(true);
	quiet_blocks(7);
	assert(amplifier);
	quiet_blocks(1);
	assert(!amplifier && af == 0x6943 && rf_volume_writes == before);
	quiet_blocks(300);
	assert(!amplifier);
	speaker_activity(true);
	assert(amplifier);
	quiet_blocks(8);
	volume(0);
	speaker_activity(true);
	assert(!amplifier);
	volume(50);
	assert(amplifier);
	quiet_blocks(8);
	assert(!amplifier);
	amp(AMP_SIDE, true);
	quiet_blocks(8);
	assert(amplifier);
	amp(AMP_SIDE, false);
	quiet_blocks(8);
	assert(!amplifier);
	amp(AMP_BCAST, true);
	assert(amplifier);
	amp(AMP_BCAST, false);
	transmitting = true;
	quiet_blocks(10);
	assert(amplifier);
	transmitting = false;
	quiet_blocks(8);
	assert(!amplifier);
	speaker_pcm(false);
	speaker_pcm(true);
	assert(amplifier);
	quiet_blocks(8);
	assert(!amplifier);
	set_mode(RADIO_MODE_FM);
	quiet_blocks(10);
	assert(amplifier);
	audio(true);
	speaker_pcm(false);
	assert(amplifier);
	audio(false);
	assert(!amplifier);
}

// A gated AF output must not be muted from the speaker path while the wide tap owns the chip's AF register. The
// board's mode is FM throughout a TETRA or air scan, because set_mode() knows only DMR and FM, and the squelch stays
// closed, so the route asks for a mute that would clear the demodulator field of the word the tap just wrote. The
// radio would then report no cell on a carrier another radio hears.
static void test_wide_tap_keeps_af(void)
{
	set_mode(RADIO_MODE_FM);
	audio(false);			// squelch closed, as it is while the tap scans
	assert(af == 0x6042);		// without the tap the gated output is muted, as before
	raw_rx = true;
	af = FD6818_AF_RAW_B;		// the word the tap writes for set-up B
	speaker_source();
	assert(af == FD6818_AF_RAW_B);
	audio(true);			// a squelch opening mid-scan must not rewrite it either
	audio(false);
	assert(af == FD6818_AF_RAW_B);
	raw_rx = false;
	wide_rx = true;
	af = 0x4943;			// FD6818_AF_WIDE_B
	speaker_source();
	assert(af == 0x4943);
	wide_rx = false;
	speaker_source();
	assert(af == 0x6042);		// the tap let go: the gate owns the register again
}

// Leaving the raw branch has to put this board's own DMR level back, not the set-up's default: the default overdrives
// its baseband input, and DMR then receives badly until the mode is entered again (a power cycle, or a mode change)
static void test_raw_restores_board_dmr_level(void)
{
	set_mode(RADIO_MODE_DMR);
	air_raw(true);
	// This board's own branch level, not the family's: it is driven one step quieter, which is what the sweep on a
	// live network decoded best, so a change that drops the override is caught here and not on the radio
	assert(rf_volume == 0xB0FDu);
	assert(rf_volume != FD6818_48_RAW_B);
	assert(rf_volume == RAW_48_NOW);
	air_raw(false);
	assert(rf_volume == 0xB2F8u);			// this board's table, not FD6818_48_DMR_B
	assert(rf_volume != FD6818_48_DMR_B);
	assert(!raw_rx);
}

// The wide path's numbers, which the owner moves on the radio while a cell is up (CONFIG_TETRA_TUNE). Only the ones
// the open path reads are offered: the branch's two where the chip gives one, the discriminator's scale where it
// does not. Each reports itself, steps one place and wraps at the end of its range.
static void turns_through(uint8_t i, const char *want)
{
	const char *name = NULL;
	uint32_t value, first;
	unsigned n;

	assert(wide_tune(i, 0, &name, &value) && name != NULL && strcmp(name, want) == 0);
	first = value;
	for (n = 0; n < 64; n++) {
		assert(wide_tune(i, 1, &name, &value));
		if (value == first)
			break;
	}
	assert(n > 1 && n < 64);		// it wrapped, and over more than one place
	assert(wide_tune(i, -1, &name, &value) && value != first);
	assert(wide_tune(i, 1, &name, &value) && value == first);
}

static void test_wide_tune(void)
{
	const char *name;
	uint32_t value;
	bool was = rf_b;

	rf_b = true;			// the chip gives a branch: its own numbers, and no scale
	turns_through(0, "Raw level 48");
	turns_through(1, "Raw offset Hz");
	turns_through(2, "Tap AGC at");
	assert(wide_tune(3, 0, &name, &value) && strcmp(name, "Tap atten dB") == 0);	// reported, not turned
	turns_through(4, "Raw AF 47");
	// The switch between the two receivers, and the way back: whichever one is open, the other is one press away
	assert(wide_tune(5, 0, &name, &value) && strcmp(name, "Branch not disc") == 0 && value == 1);
	assert(!wide_tune(6, 0, &name, &value));
	assert(wide_tune(5, 1, &name, &value) && value == 0);		// over to the discriminator
	assert(wide_tune(0, 0, &name, &value) && strcmp(name, "Counts per kHz") == 0);
	assert(wide_tune(1, 0, &name, &value) && strcmp(name, "Branch not disc") == 0 && value == 0);
	assert(!wide_tune(2, 0, &name, &value));
	assert(wide_raw(true) == NULL);					// and the core is handed no branch there
	assert(wide_tune(1, 1, &name, &value) && value == 1);		// back, from the row the other side offers
	assert(wide_raw(true) != NULL);
	assert(wide_tune(5, 0, &name, &value) && strcmp(name, "Branch not disc") == 0);
	// Every word it offers keeps the branch's own demodulator field, bits 11:8, and moves only the flags
	for (uint8_t k = 0; k < 4; k++) {
		assert(wide_tune(4, 1, &name, &value) && (value & 0x0F00u) == (FD6818_AF_RAW_B & 0x0F00u));
	}
	// 0 is among the loop's targets: a branch far below what the detector wants is told from a weak signal
	{
		unsigned n = 0;

		while (n < 16 && (wide_tune(2, 1, &name, &value), value != 0u))
			n++;
		assert(n < 16 && tune_agc_at == 0u);
		while (value != TAP_AGC_RAW_B)
			assert(wide_tune(2, 1, &name, &value));
	}
	assert(wide_tune(0, 0, &name, &value) && (value & 0xFFF0u) == (FD6818_48_RAW_B & 0xFFF0u));
	assert(wide_tune(1, 1, &name, &value) && (uint32_t)raw_b.off_hz == value);
	assert(wide_tune(1, -1, &name, &value) && (uint32_t)raw_b.off_hz == value);

	rf_b = false;			// the discriminator instead: its scale, and nothing of the branch's
	turns_through(0, "Counts per kHz");
	assert(!wide_tune(1, 0, &name, &value));
	assert(wide_tune(0, 0, &name, &value) && value >= 1000u && value <= 1400u);
	rf_b = was;
}

static void test_airband_and_voice_volume(void)
{
	set_mode(RADIO_MODE_FM);
	volume(6);	// step 1
	assert(rx_am(125000000u, RADIO_BW_12K5));
	audio(true);
	assert(amplifier && source_pin != SPK_SOURCE_FD6818 && (modem.audio_ctl & C7_AUDIO_FM_PLAY));
	assert(rf_volume == board_volume_fm(RADIO_VOLUME_DEFAULT, false));
	assert(dac_register() == 0x9F);
	unsigned am_writes = rf_volume_writes;
	volume(25);	// step 4 during reception
	assert(am_writes == rf_volume_writes);
	assert(dac_register() == 0x91 && rf_volume == board_volume_fm(RADIO_VOLUME_DEFAULT, false));
	assert(rx_am(126000000u, RADIO_BW_12K5) && dac_register() == 0x91);
	speaker_pcm(true);
	assert(!(modem.audio_ctl & C7_AUDIO_FM_PLAY));
	speaker_pcm(false);
	assert((modem.audio_ctl & C7_AUDIO_FM_PLAY) && dac_register() == 0x91);
	volume(0);
	assert(!amplifier);
	audio(false);
	audio(true);
	assert(!amplifier);
	volume(1);
	assert(amplifier && dac_register() == 0x9F);
	assert(rx(145000000u, RADIO_BW_12K5, NULL));
	assert(source_pin == SPK_SOURCE_FD6818 && !(modem.audio_ctl & C7_AUDIO_FM_PLAY));
	assert(rf_volume == board_volume_fm(1, false));
	audio(false);

	// P25 plays through the PCM speaker while the RF front end is in digital mode.
	set_mode(RADIO_MODE_DMR);
	unsigned before = rf_volume_writes;
	speaker_pcm(true);
	int previous = HRC7000_DAC_MIN_DB - 1;
	for (unsigned percent = 0; percent <= 100; percent++) {
		uint8_t step = radio_volume_step_of(percent);
		volume((uint8_t)percent);
		assert(vol_step == step && amplifier == (step != 0));
		assert(source_pin != SPK_SOURCE_FD6818 && rf_volume_writes == before);
		uint8_t code = dac_register() & 63u;
		int db = code <= 31 ? -(int)code : 64 - (int)code;
		if (step && step != radio_volume_step_of(percent - 1)) {
			assert(db > previous);
			previous = db;
		}
		if (step == 1 || step == RADIO_VOLUME_DEFAULT || step == RADIO_VOLUME_MAX)
			assert(db == (step == 1 ? -31 : step == RADIO_VOLUME_DEFAULT ? 0 : 12));
	}
	speaker_pcm(false);
}

int main(void)
{
	hrc7000_attach(&modem, regs, buf);
	fd.variant = &variant;
	test_mode_change();
	test_aprs_receive_mute();
	test_volume_knob();
	test_quiet_receive();
	set_mode(RADIO_MODE_DMR);
	audio(true);
	volume(50);
	speaker_pcm(true);
	assert(amplifier);
	volume(0);
	assert(!amplifier);
	// A new PCM session and a concurrent beep must respect the knob.
	speaker_pcm(false);
	speaker_pcm(true);
	amp(AMP_SIDE, true);
	assert(!amplifier);
	volume(1); // The first audible step on the display.
	assert(amplifier && dac_register() == 0x9F);
	volume(50);
	assert(amplifier && dac_register() == 0x80);
	amp(AMP_SIDE, false);
	speaker_pcm(false);
	audio(false);
	assert(!amplifier);
	test_airband_and_voice_volume();
	test_wide_tap_keeps_af();
	test_wide_tune();
	test_raw_restores_board_dmr_level();
	puts("receiveControlTest: mode switching, AM monitor, digital speaker levels, APRS mute, quiet digital receive, the wide tap, its numbers and the raw branch's level passed");
	return 0;
}
