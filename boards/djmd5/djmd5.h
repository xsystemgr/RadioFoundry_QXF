// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 board internals shared between its files
#ifndef DJMD5_H
#define DJMD5_H

#include <stdint.h>
#include <stdbool.h>
#include "board.h"
#include "config.h"

extern const hal_display_t djmd5_display;
extern const hal_input_t djmd5_input;

// input_djmd5.c: the last key scan's raw lines for the diagnostics page, so this radio's keypad map can be read off
// the screen one key at a time (keypad.h holds the family's, which is not confirmed here)
void djmd5_keys_raw(uint8_t low[8], bool *pb2_idle, uint8_t *direct);
extern const hal_power_t djmd5_power;
extern const hal_radio_t djmd5_radio;

// The panel's MADCTL correction on top of its type's landscape (display_djmd5.c): 0x08 the BGR order; the orientation
// bits from the 868 vendor init (MADCTL 0x88, portrait 128x160) and the measured 878UVII (BGR only). A bench build can try others: make BOARD=djmd5 DJMD5_DEFS=-DDJMD5_MADCTL_XOR=0xC8
#ifndef DJMD5_MADCTL_XOR
#define DJMD5_MADCTL_XOR	0x08u
#endif

// The UI's x along the panel's column axis (MADCTL MV clear), as the 868 vendor init lays the panel out, instead of
// its row axis (display_djmd5.c). Confirmed on the radio: with MV clear and 128x160 the screen stands upright, so
// this radio differs from the family's other boards, whose driver types all set MV. Off builds the 160x128 layout
#ifndef DJMD5_PORTRAIT
#define DJMD5_PORTRAIT		1
#endif

// How the D+ pull-up is switched (usb_djmd5.c): 0 the board carries a fixed one and PE2 is left alone, 1 PE2 high =
// on (the measured 878UVII's), 2 PE2 low = on. Not read on this radio yet: the vendor bootloader comes up on USB
// here and the application does not
#ifndef DJMD5_USB_PULLUP
#define DJMD5_USB_PULLUP	1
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
#include "cal_djmd5.h"
const caldj_t *djmd5_cal(void);	// the calibration block as read at start, NULL if unread (valid inside says if usable)
uint32_t djmd5_cal_ecc_fails(void);	// pages of the calibration read that failed ECC

// The display and the keypad share PE7-PE14: a flush and a key scan each hold this (display_djmd5.c)
void djmd5_display_lock(void);
void djmd5_display_unlock(void);

#include "keypad.h"	// the key codes

bool djmd5_diag_line(uint8_t i, char *buf, uint8_t len);	// diag_djmd5.c

#endif
