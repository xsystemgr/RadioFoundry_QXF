// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus board diagnostics lines (the debug link's diag): the NAND and its range survey, the calibration
#include <stddef.h>
#include "d878uv.h"
#if CONFIG_DMR
#include "modem/sct/sct_dmr.h"
#endif
#include "config.h"
#include "../anytone_family/nand_store.h"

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

bool d878uv_diag_line(uint8_t i, char *buf, uint8_t len)
{
	out_t o = { buf, buf + len - 1 };
	if (i == 0) {
		put(&o, "nand id=");
		put_x(&o, d878uv_nand_id(), 4);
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
		const cal878_t *c = d878uv_cal();
		put(&o, "cal read=");
		put_u(&o, c != NULL);
		if (c != NULL) {
			put(&o, " valid=");
			put_u(&o, c->valid);
			put(&o, " eccf=");
			put_u(&o, d878uv_cal_ecc_fails());
			put(&o, " uhf_hz=");
			put_u(&o, c->uhf_hz[0]);
			put(&o, " vhf_hz=");
			put_u(&o, c->vhf_hz[0]);
		}
#if CONFIG_DMR
	} else if (i == 2) {
		static const char *const names[] = { "ok", "no_block", "bus", "no_app", "silent", "no_voice" };
		uint8_t r = d878uv_modem_boot_result();
		put(&o, "rf at1846s=");
		put_u(&o, d878uv_rf_ok());
		put(&o, " flags=");
		put_x(&o, d878uv_rf_flags(), 4);
		put(&o, " sct boot=");
		put(&o, d878uv_modem_booting() ? "running" : r < sizeof(names) / sizeof(names[0]) ? names[r] : "?");
		uint8_t have, list, done, last_id;
		int8_t last;
		uint16_t runs;
		d878uv_modem_analog_rec(&have, &list, &done, &last, &last_id, &runs);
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
		put_u(&o, d878uv_burst_edges());
		put(&o, " level ");
		put_u(&o, d878uv_burst_level());
		put(&o, " stalled ");
		put_u(&o, d878uv_tx_stalled());
	} else if (i == 5) {
		uint32_t k, r, at, dur;
		bool on;
		d878uv_tx_log(&k, &r, &at, &dur, &on);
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
#if D878UV_BENCH_STEPS
	} else if (i == 6) {
		uint16_t st, keys;
		uint8_t ph;
		d878uv_bench_state(&st, &ph, &keys);
		put(&o, "bench step ");
		put_u(&o, st + 1u);
		put(&o, " phase ");
		put_u(&o, ph);
		put(&o, " keys ");
		put_u(&o, keys);
	} else if (i >= 7) {
		return d878uv_bench_line((uint8_t)(i - 7u), buf, len);
#endif
#endif
	} else {
		return false;
	}
	*o.p = '\0';
	return true;
}

#endif
