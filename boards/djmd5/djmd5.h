// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 board internals shared between its files
#ifndef DJMD5_H
#define DJMD5_H

#include <stdint.h>
#include <stdbool.h>
#include "board.h"
#include "hal_baseband.h"
#include "config.h"

extern const hal_display_t djmd5_display;
extern const hal_input_t djmd5_input;

// input_djmd5.c: the last key scan's raw lines for the diagnostics page, so this radio's keypad map can be read off
// the screen one key at a time (keypad.h holds the family's, which is not confirmed here)
void djmd5_keys_raw(uint8_t low[8], bool *pb2_idle, uint8_t *direct);
extern const hal_power_t djmd5_power;
extern const hal_radio_t djmd5_radio;

// The panel's MADCTL correction on top of the type's 0xA0 (display_djmd5.c). 0x68 gives 0xC8: MY, MX and the BGR
// order, with MV clear so the UI's x runs along the panel's column axis (DJMD5_PORTRAIT below). Read on the radio:
// upright and in the right colors. The 868 vendor init's own 0x88 came out upside down here, so MX is this radio's.
// Both move together: MV set with the 128x160 geometry leaves the screen turned and the rows past the panel's end
// full of noise. A bench build can try others: make BOARD=djmd5 DJMD5_DEFS=-DDJMD5_MADCTL_XOR=0x28
#ifndef DJMD5_MADCTL_XOR
#define DJMD5_MADCTL_XOR	0x68u
#endif

// The UI's x along the panel's column axis (MADCTL MV clear), as the 868 vendor init lays the panel out, instead of
// its row axis (display_djmd5.c). Confirmed on the radio: with MV clear and 128x160 the screen stands upright, so
// this radio differs from the family's other boards, whose driver types all set MV. Off builds the 160x128 layout
#ifndef DJMD5_PORTRAIT
#define DJMD5_PORTRAIT		1
#endif

// Bring-up: drive PA1, PC3 and PC13 high before the NAND probe, in case one of them is the chip's supply. They are
// outputs the 868 page does not identify (hardware-anytone.md 4.3) and nothing else on this board uses them
#ifndef DJMD5_NAND_RAILS
#define DJMD5_NAND_RAILS	0
#endif

// The PTT line reads high while the key is down on this radio, where the family's other handheld reads it low.
// Measured with the key probe against each drive-line state: at rest it reads low in all three, held it reads high
// in all three, so the key has a line of its own with an external pull-down and does not cross the keypad matrix.
// input_djmd5.c still keys nothing until the line has read released once (gotchas.md 16.3)
#ifndef DJMD5_PTT_ACTIVE_HIGH
#define DJMD5_PTT_ACTIVE_HIGH	1
#endif

// Bring-up: sample PC0 at 16 kHz through the shared sample tap and show its levels, to find out whether this radio
// carries the receiver's demodulated signal there (rxtap_djmd5.c). The stream owns the ADC while it runs
#ifndef DJMD5_RXTAP_PROBE
#define DJMD5_RXTAP_PROBE	0
#endif
#if DJMD5_RXTAP_PROBE || CONFIG_BENCH_DIAG
void djmd5_rxtap_probe_levels(uint16_t *peak, uint16_t *rms, uint32_t *read, uint32_t *dropped);
bool djmd5_rxtap_probe_state(bool *running, uint32_t *us);
uint32_t djmd5_rxtap_hz(void);
void djmd5_rxtap_set_hz(uint32_t hz);
#endif

#if CONFIG_TETRA
// TETRA receive from the discriminator tap (tetra_djmd5.c), bring-up only: poll hands the tap's samples to the engine
// and returns whether it is running, state reports what the symbol layer makes of them
bool djmd5_tetra_start(void);
void djmd5_tetra_stop(void);
bool djmd5_tetra_poll(void);
// The receive audio path's bandwidth (radio_djmd5.c): TETRA needs the chip's wide, digital filter word
void djmd5_rf_wide_audio(bool wide);
// The wide raw receive path (baseband_djmd5.c): the discriminator on PC0, pushed to whichever mode asked
extern const hal_baseband_t djmd5_baseband;
void djmd5_tetra_state(bool *locked, uint8_t *err_deg, int16_t *off_hz, uint32_t *samples);
#endif

// PE3 as a power hold line instead of the third LED color (leds.h): a bench reading, off by default
#ifndef DJMD5_PE3_LATCH
#define DJMD5_PE3_LATCH		0
#endif
// --- Radio (radio_djmd5.c) ---
// The speaker amplifier line's level that turns it on (PIN_SPK_MUTE): high, measured (low at idle is quiet, high plays).
// The opposite of the family's other GD32 board, where the same pin mutes
#ifndef DJMD5_SPK_ON_LEVEL
#define DJMD5_SPK_ON_LEVEL	1
#endif

bool djmd5_chip_reg(uint8_t chip, uint8_t page, uint8_t reg, uint32_t *val, bool write);	// chip 0: the AT1846S
bool djmd5_rf_ok(void);	// the AT1846S answered its ID and took its init
uint16_t djmd5_rf_flags(void);	// its reg 0x1C as the last status read it
void djmd5_tx_log(uint32_t *keys, uint32_t *refused, uint32_t *last_ms, uint32_t *len_ms, bool *chip_on);
// What the last key-up asked the PA for: the DAC word, the frequency and the power level it was for
void djmd5_tx_drive(uint16_t *drive, uint32_t *hz, uint8_t *level);
#if CONFIG_BENCH_DIAG
// board.bench_item / board.bench_step: the RF chip's receive GPIO modes, stepped on the air (Tools > Board bench)
bool djmd5_bench_item(uint8_t i, char *name, uint8_t nlen, char *value, uint8_t vlen);
void djmd5_bench_step(uint8_t i, int8_t delta);
#endif
// The FM transmit registers read back off the chip at the last key-up (rf_fm_tx.h)
void djmd5_tx_fm_regs(uint16_t *r3a, uint16_t *r41, uint16_t *r44);
uint16_t djmd5_tx_last_drive(void);	// the last key-up's PA drive, 0 before one
uint32_t djmd5_burst_edges(void);
uint32_t djmd5_tx_stalled(void);	// DMR transmissions the burst watch ended (txguard.h)
bool djmd5_tx_uhf(void);
void djmd5_mod_gain_set(uint16_t g);	// the DMR modulator gain for the next keys, 0 = the band's default
uint16_t djmd5_mod_gain_get(void);	// the frequency being transmitted is UHF (the modem's transmit fields)	// the baseband's burst line (PD0): edges seen, never reset
bool djmd5_burst_level(void);

// --- DMR baseband (modem_djmd5.c) ---
// CARRIER_READY's "ready" value: 2, ready with the demodulated phase reversed (measured on the air: with 1 no call
// decoded at -76 dBm; with 2 the call's header decoded)
#ifndef DJMD5_CR_READY
#define DJMD5_CR_READY		2u
#endif
#if CONFIG_DMR
bool djmd5_modem_init(void);
void djmd5_modem_carrier(bool carrier);
const char *djmd5_modem_codec(void);
bool djmd5_modem_booting(void);
uint8_t djmd5_modem_boot_result(void);	// sct_boot_result_t
bool djmd5_modem_codec_write(uint8_t page, uint8_t reg, uint8_t value);	// bench: one codec register
void djmd5_volume_resend(void);	// radio_djmd5.c
int djmd5_modem_field_bytes(uint8_t type, uint8_t id, const uint8_t *data, uint8_t n, uint8_t *out, uint8_t cap);
bool djmd5_modem_field(uint8_t type, uint8_t id, uint32_t *val, bool write);
void djmd5_modem_analog(bool on);	// FM receive through the baseband: asked, set by the modem task
void djmd5_modem_analog_rec(uint8_t *have, uint8_t *list, uint8_t *done, int8_t *last, uint8_t *last_id, uint16_t *runs);	// diag
#endif

// --- The bench runner (DJMD5_BENCH_STEPS=1, bench builds only; docs/testing/bench-runner.md) ---
#ifndef DJMD5_BENCH_STEPS
#define DJMD5_BENCH_STEPS	0
#endif
void djmd5_bench_init(void);		// bench_djmd5.c
void djmd5_bench_start(void);		// the debug link's chip 7
void djmd5_bench_state(uint16_t *step, uint8_t *phase, uint16_t *keys);
bool djmd5_bench_line(uint8_t k, char *buf, uint8_t len);	// diag: the marks, the key log, the levels, the trace
void djmd5_bench_dac(uint16_t dac);	// radio_djmd5.c: the PA drive from the next key, under the bench cap (txguard.h)
// radio_djmd5.c: AT1846S writes made as the next keys start (DMR and FM), each register put back as read at the key's end
void djmd5_bench_rf_writes(const uint8_t *regs, const uint16_t *vals, uint8_t n);
#if CONFIG_DMR
#include "modem/sct/sct_pkt.h"
void djmd5_bench_codec(const sct_codec_write_t *w, uint8_t n);	// modem_djmd5.c: codec writes at each DMR key's start
#endif

void djmd5_display_fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t rgb565);
int djmd5_chip_reg_bytes(uint8_t chip, uint8_t pg, uint8_t reg, const uint8_t *data, uint8_t n, uint8_t *out,
			  uint8_t cap);	// radio_djmd5.c

// --- SPI NAND (nand_djmd5.c) ---
bool djmd5_nand_init(void);
uint16_t djmd5_nand_id(void);	// manufacturer << 8 | device, 0 before the probe answered
uint16_t djmd5_nand_probe_id(void);	// the two ID bytes the probe read, whether it got a part or not
uint8_t djmd5_nand_probe_step(void);	// how far the probe got (spi_nand_t.probe_step)
#include "cal_djmd5.h"
const caldj_t *djmd5_cal(void);	// the calibration block as read at start, NULL if unread (valid inside says if usable)
uint32_t djmd5_cal_ecc_fails(void);	// pages of the calibration read that failed ECC

// The display and the keypad share PE7-PE14: a flush and a key scan each hold this (display_djmd5.c)
void djmd5_display_lock(void);
void djmd5_display_unlock(void);

#include "keypad.h"	// the key codes

bool djmd5_diag_line(uint8_t i, char *buf, uint8_t len);	// diag_djmd5.c

#endif
