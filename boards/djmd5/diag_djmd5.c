// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 board diagnostics lines (the debug link's diag): the NAND and its range survey, the calibration
#include <stddef.h>
#include "djmd5.h"
#include "keypad.h"
#include "mcu_io.h"
#if CONFIG_DMR
#include "modem/sct/sct_dmr.h"
#endif
#include "config.h"
#include "flash/nand_store/nand_store.h"

#if CONFIG_DIAG

typedef struct {
	char *p, *end;
} out_t;

static void put(out_t *o, const char *s)
{
	while (*s && o->p < o->end) {
		*o->p++ = *s++;
	}
}

static void put_u(out_t *o, uint32_t v)
{
	char t[11];
	int n = 0;
	do {
		t[n++] = (char)('0' + v % 10);
		v /= 10;
	} while (v && n < 10);
	while (n && o->p < o->end) {
		*o->p++ = t[--n];
	}
}

static void put_x(out_t *o, uint32_t v, int digits)
{
	for (int i = digits - 1; i >= 0 && o->p < o->end; i--) {
		*o->p++ = "0123456789ABCDEF"[(v >> (4 * i)) & 0xF];
	}
}

bool djmd5_diag_line(uint8_t i, char *buf, uint8_t len)
{
	out_t o = { buf, buf + len - 1 };
	if (i == 7) {
		put(&o, "nand id=");
		put_x(&o, djmd5_nand_id(), 4);
#if CONFIG_NAND_STORAGE
		nand_sectors_stats_t st;
		nand_store_stats(&st);
		put(&o, " store=");
		put_u(&o, nand_store_flash.size / 1024u);
		put(&o, "K used=");
		put_u(&o, st.blocks_used);
		put(&o, " free=");
		put_u(&o, st.blocks_free);
		put(&o, " st=");
		put_u(&o, st.status);
		put(&o, " writes=");
		put_u(&o, st.writes);
#endif
	} else if (i == 1) {
		const caldj_t *c = djmd5_cal();
		put(&o, "cal read=");
		put_u(&o, c != NULL);
		if (c != NULL) {
			put(&o, " valid=");
			put_u(&o, c->valid);
			put(&o, " eccf=");
			put_u(&o, djmd5_cal_ecc_fails());
			put(&o, " uhf_hz=");
			put_u(&o, c->uhf_hz[0]);
			put(&o, " vhf_hz=");
			put_u(&o, c->vhf_hz[0]);
		}
#if CONFIG_DMR
	} else if (i == 2) {
		static const char *const names[] = { "ok", "no_block", "bus", "no_app", "silent", "no_voice" };
		uint8_t r = djmd5_modem_boot_result();
		put(&o, "rf at1846s=");
		put_u(&o, djmd5_rf_ok());
		put(&o, " flags=");
		put_x(&o, djmd5_rf_flags(), 4);
		put(&o, " sct boot=");
		put(&o, djmd5_modem_booting() ? "running" : r < sizeof(names) / sizeof(names[0]) ? names[r] : "?");
		uint8_t have, list, done, last_id;
		int8_t last;
		uint16_t runs;
		djmd5_modem_analog_rec(&have, &list, &done, &last, &last_id, &runs);
		// The analog set-up: the state it has, the list last run, fields answered, the last field and its end, runs
		put(&o, " an ");
		put_u(&o, have);
		put(&o, "/");
		put_u(&o, list);
		put(&o, "/");
		put_u(&o, done);
		put(&o, " x");
		put_x(&o, last_id, 2);
		put(&o, last > 0 ? " ok" : last == 0 ? " to" : " no");
		put(&o, " r");
		put_u(&o, runs);
	} else if (i == 3) {
		// The modem's own counters, as the family's other board shows them: carrier readies, frames reported and
		// those after an FEC error, NAKs, restarts, calls it couldn't play (uns), playback blocks
		sct_dmr_stats_t st;
		sct_dmr_get_stats(&st);
		put(&o, "bb cr ");
		put_u(&o, st.carrier);
		put(&o, "/");
		put_u(&o, st.carrier_sent);
		put(&o, " rx ");
		put_u(&o, st.rx_frames);
		put(&o, " fec ");
		put_u(&o, st.rx_fec);
		put(&o, " nak ");
		put_u(&o, st.naks);
		put(&o, "/");
		put_u(&o, st.last_nak);
		put(&o, " rst ");
		put_u(&o, st.chip_restarts);
		put(&o, " uns ");
		put_u(&o, st.rx_unsupported);
	} else if (i == 4) {
		put(&o, "burst edges ");
		put_u(&o, djmd5_burst_edges());
		put(&o, " level ");
		put_u(&o, djmd5_burst_level());
		put(&o, " stalled ");
		put_u(&o, djmd5_tx_stalled());
	} else if (i == 5) {
		uint32_t k, r, at, dur;
		bool on;
		djmd5_tx_log(&k, &r, &at, &dur, &on);
		put(&o, "txlog keys ");
		put_u(&o, k);
		put(&o, " refused ");
		put_u(&o, r);
		put(&o, " last_at_ms ");
		put_u(&o, at);
		put(&o, " len_ms ");
		put_u(&o, dur);
		put(&o, " chip_tx ");
		put_u(&o, on);
		// What the PA was actually asked for. The drive is the calibration's byte for that level times 16, so
		// drive/16 is the byte: 0 means the calibration gave none at all, which is either a frequency outside both
		// tables or levels that do not rise at that entry (cal_djmd5.h), and a small one means the calibration
		// itself asks for little. Neither is the same as a PA that is not reaching its drive
		uint16_t drive = 0;
		uint32_t at_hz = 0;
		uint8_t lvl = 0;
		djmd5_tx_drive(&drive, &at_hz, &lvl);
		put(&o, " drive ");
		put_u(&o, drive);
		put(&o, " lvl ");
		put_u(&o, lvl);
		put(&o, " at ");
		put_u(&o, at_hz / 1000u);
		put(&o, "k");
		// The FM transmit registers as the chip held them at that key-up (rf_fm_tx.h): 3a's top nibble is the
		// voice source, 4 the microphone and 0 nothing at all, and 41 and 44 are the transmit gains. These are
		// what a transmission that is heard quietly turns on, where drive is what it is heard weakly on
		uint16_t r3a = 0, r41 = 0, r44 = 0;
		djmd5_tx_fm_regs(&r3a, &r41, &r44);
		put(&o, " fm 3a=");
		put_x(&o, r3a, 4);
		put(&o, " 41=");
		put_x(&o, r41, 4);
		put(&o, " 44=");
		put_x(&o, r44, 4);
	} else if (i == 6) {
		// The raw keypad lines, so this radio's map can be read off the screen: hold one printed key and note the
		// row digit and the sense line under it (keypad.h). "-" is a row with nothing closed
		uint8_t low[KEYPAD_ROWS], direct;
		bool pb2_idle;
		djmd5_keys_raw(low, &pb2_idle, &direct);
		put(&o, "keys");
		for (unsigned r = 0; r < KEYPAD_ROWS; r++) {
			put(&o, " ");
			put_u(&o, r);
			put(&o, ":");
			if (low[r] == 0) {
				put(&o, "-");
			} else {
				put_u(&o, low[r]);
			}
		}
		put(&o, " idle2 ");
		put_u(&o, pb2_idle);
		put(&o, " direct ");
		put_u(&o, direct);
	} else if (i == 0) {
		// Looking for a discriminator tap: the ADC channels this radio samples, each read in a burst and shown as
		// its spread and mean. A pin carrying the receiver's demodulated audio swings with a signal and sits flat
		// on a quiet channel; a supply or a knob reads nearly the same either way. PC1 is the battery and PC2 the
		// volume knob, so PC0 is the one with no identified use (docs/spec/hardware-djmd5.md 2)
#if CONFIG_TETRA
		// The symbol layer's view of the same pin, which is the question this build exists to answer. err is the
		// average distance of the steps from where a quadrant has them, 22 for a random input; off is the carrier
		// offset and rails at its limit on a pin carrying nothing. Neither a lock nor a zero error is a carrier on
		// its own (docs/spec/tetra-fm.md): n says whether any sample arrived at all
		bool locked = false;
		uint8_t err = 0;
		int16_t off = 0;
		uint32_t fed = 0;
		bool up = djmd5_tetra_poll();
		djmd5_tetra_state(&locked, &err, &off, &fed);
		put(&o, "tetra ");
		put(&o, up ? "up" : "down");
		put(&o, locked ? " lock" : " nolock");
		put(&o, " err ");
		put_u(&o, err);
		put(&o, " off ");
		if (off < 0) {
			put(&o, "-");
			put_u(&o, (uint32_t)(-off));
		} else {
			put_u(&o, (uint32_t)off);
		}
		put(&o, " n ");
		put_u(&o, fed);
#elif DJMD5_RXTAP_PROBE
		// The sample tap's view of PC0: peak and RMS of what it heard since the last look
		uint16_t pk = 0, rms = 0;
		uint32_t rd = 0, drop = 0;
		djmd5_rxtap_probe_levels(&pk, &rms, &rd, &drop);
		put(&o, "tap pk ");
		put_u(&o, pk);
		put(&o, " rms ");
		put_u(&o, rms);
		put(&o, " n ");
		put_u(&o, rd);
		put(&o, " lost ");
		put_u(&o, drop);
		bool run = false;
		uint32_t us = 0;
		put(&o, " ok ");
		put_u(&o, djmd5_rxtap_probe_state(&run, &us));
		put(&o, " run ");
		put_u(&o, run);
		put(&o, " ms ");
		put_u(&o, us / 1000u);
#else
		static const uint8_t chans[] = { 10u, 12u };
		put(&o, "adc");
		for (unsigned c = 0; c < sizeof(chans) / sizeof(chans[0]); c++) {
			uint16_t lo = 0xFFFFu, hi = 0;
			uint32_t sum = 0;
			for (unsigned k = 0; k < 64u; k++) {
				uint16_t v = mcu_adc_read(chans[c]);
				lo = v < lo ? v : lo;
				hi = v > hi ? v : hi;
				sum += v;
			}
			put(&o, " c");
			put_u(&o, chans[c]);
			put(&o, " ");
			put_u(&o, (uint32_t)(hi - lo));
			put(&o, "/");
			put_u(&o, sum / 64u);
		}
#endif
	} else if (i == 8) {
		// What the probe saw and the part it settled on: step 5 is a part read, 4 nothing driving the data
		// line, 1 to 3 a command that failed. The window follows the chip's size (nand_djmd5.c)
		put(&o, "nand probe ");
		put_u(&o, djmd5_nand_probe_step());
		put(&o, " id ");
		put_u(&o, djmd5_nand_probe_id());
		put(&o, " blocks ");
		put_u(&o, nand_store_blocks());

#if DJMD5_BENCH_STEPS
	} else if (i == 9) {
		uint16_t st, keys;
		uint8_t ph;
		djmd5_bench_state(&st, &ph, &keys);
		put(&o, "bench step ");
		put_u(&o, st + 1u);
		put(&o, " phase ");
		put_u(&o, ph);
		put(&o, " keys ");
		put_u(&o, keys);
	} else if (i >= 10) {
		return djmd5_bench_line((uint8_t)(i - 10u), buf, len);
#endif
#endif
	} else {
		return false;
	}
	*o.p = '\0';
	return true;
}

#endif
