// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus board internals shared between its files
#ifndef D878UV_H
#define D878UV_H

#include <stdint.h>
#include <stdbool.h>
#include "board.h"
#include "config.h"

extern const hal_display_t d878uv_display;
extern const hal_input_t d878uv_input;
extern const hal_power_t d878uv_power;
extern const hal_radio_t d878uv_radio;

// The panel's MADCTL correction on top of its type's landscape (display_d878uv.c): 0x08 the BGR order; the orientation
// bits as checked on the radio. A bench build can try others: make BOARD=d878uv D878UV_DEFS=-DD878UV_MADCTL_XOR=0xC8
#ifndef D878UV_MADCTL_XOR
#define D878UV_MADCTL_XOR	0x08u
#endif
// --- Radio (radio_d878uv.c) ---
// The speaker amplifier line's level that turns it on (PIN_SPK_MUTE): high, measured (low at idle is quiet, high plays).
// The opposite of the family's other GD32 board, where the same pin mutes
#ifndef D878UV_SPK_ON_LEVEL
#define D878UV_SPK_ON_LEVEL	1
#endif

bool d878uv_chip_reg(uint8_t chip, uint8_t page, uint8_t reg, uint32_t *val, bool write);	// chip 0: the AT1846S
bool d878uv_rf_ok(void);	// the AT1846S answered its ID and took its init
uint16_t d878uv_rf_flags(void);	// its reg 0x1C as the last status read it
void d878uv_tx_log(uint32_t *keys, uint32_t *refused, uint32_t *last_ms, uint32_t *len_ms, bool *chip_on);
uint16_t d878uv_tx_last_drive(void);	// the last key-up's PA drive, 0 before one
uint32_t d878uv_burst_edges(void);
uint32_t d878uv_tx_stalled(void);	// DMR transmissions the burst watch ended (txguard.h)
bool d878uv_tx_uhf(void);
void d878uv_mod_gain_set(uint16_t g);	// the DMR modulator gain for the next keys, 0 = the band's default
uint16_t d878uv_mod_gain_get(void);	// the frequency being transmitted is UHF (the modem's transmit fields)	// the baseband's burst line (PD0): edges seen, never reset
bool d878uv_burst_level(void);

// --- DMR baseband (modem_d878uv.c) ---
// CARRIER_READY's "ready" value: 2, ready with the demodulated phase reversed (measured on the air: with 1 no call
// decoded at -76 dBm; with 2 the call's header decoded)
#ifndef D878UV_CR_READY
#define D878UV_CR_READY		2u
#endif
#if CONFIG_DMR
bool d878uv_modem_init(void);
void d878uv_modem_carrier(bool carrier);
const char *d878uv_modem_codec(void);
bool d878uv_modem_booting(void);
uint8_t d878uv_modem_boot_result(void);	// sct_boot_result_t
bool d878uv_modem_codec_write(uint8_t page, uint8_t reg, uint8_t value);	// bench: one codec register
void d878uv_volume_resend(void);	// radio_d878uv.c
int d878uv_modem_field_bytes(uint8_t type, uint8_t id, const uint8_t *data, uint8_t n, uint8_t *out, uint8_t cap);
bool d878uv_modem_field(uint8_t type, uint8_t id, uint32_t *val, bool write);
void d878uv_modem_analog(bool on);	// FM receive through the baseband: asked, set by the modem task
void d878uv_modem_analog_rec(uint8_t *have, uint8_t *list, uint8_t *done, int8_t *last, uint8_t *last_id, uint16_t *runs);	// diag
#endif

// --- The bench runner (D878UV_BENCH_STEPS=1, bench builds only; docs/testing/bench-runner.md) ---
#ifndef D878UV_BENCH_STEPS
#define D878UV_BENCH_STEPS	0
#endif
void d878uv_bench_init(void);		// bench_d878uv.c
void d878uv_bench_start(void);		// the debug link's chip 7
void d878uv_bench_state(uint16_t *step, uint8_t *phase, uint16_t *keys);
bool d878uv_bench_line(uint8_t k, char *buf, uint8_t len);	// diag: the marks, the key log, the levels, the trace
void d878uv_bench_dac(uint16_t dac);	// radio_d878uv.c: the PA drive from the next key, under the bench cap (txguard.h)
// radio_d878uv.c: AT1846S writes made as the next keys start (DMR and FM), each register put back as read at the key's end
void d878uv_bench_rf_writes(const uint8_t *regs, const uint16_t *vals, uint8_t n);
#if CONFIG_DMR
#include "modem/sct/sct_pkt.h"
void d878uv_bench_codec(const sct_codec_write_t *w, uint8_t n);	// modem_d878uv.c: codec writes at each DMR key's start
#endif

void d878uv_display_fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t rgb565);
int d878uv_chip_reg_bytes(uint8_t chip, uint8_t pg, uint8_t reg, const uint8_t *data, uint8_t n, uint8_t *out,
			  uint8_t cap);	// radio_d878uv.c

// --- SPI NAND (nand_d878uv.c) ---
bool d878uv_nand_init(void);
uint16_t d878uv_nand_id(void);	// manufacturer << 8 | device, 0 before the probe answered
#include "cal878.h"
const cal878_t *d878uv_cal(void);	// the calibration block as read at start, NULL if unread (valid inside says if usable)
uint32_t d878uv_cal_ecc_fails(void);	// pages of the calibration read that failed ECC

// The display and the keypad share PE7-PE14: a flush and a key scan each hold this (display_d878uv.c)
void d878uv_display_lock(void);
void d878uv_display_unlock(void);

#include "keypad.h"	// the key codes

bool d878uv_diag_line(uint8_t i, char *buf, uint8_t len);	// diag_d878uv.c

#endif
