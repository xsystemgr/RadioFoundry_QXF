// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
#include <string.h>
#include "tetra_netkey.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_records.h"
#include "codeplug/codeplug_tag.h"
#include "ui/fmt.h"

#define ID_LEN		4u		// a system's identity: MCC and MNC
#define TRAFFIC_N	0x0400u
#define REC		(CODEPLUG_TRAFFIC_HDR + TETRA_KEY_BYTES)

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static void wipe(uint8_t *p, unsigned n)	// a secret: not left on the stack
{
	for (volatile uint8_t *q = p; n; n--)
		*q++ = 0;
}

// The next system after *at that is this network's: its number, CODEPLUG_SYSTEM_NONE at the end
static uint8_t next_system(int *at, uint16_t mcc, uint16_t mnc)
{
	uint8_t block[CODEPLUG_SYS_HDR + ID_LEN];
	codeplug_system_t s;

	while (++*at < (int)CODEPLUG_SYSTEMS_RUN)
		if (codeplug_system((uint8_t)*at, &s, block, ID_LEN) >= (int)ID_LEN && s.type == CODEPLUG_SYSTYPE_TETRA &&
		    (rd16(block) & 0x3FFu) == mcc && (rd16(block + 2) & 0x3FFFu) == mnc)
			return (uint8_t)*at;
	return CODEPLUG_SYSTEM_NONE;
}

tetra_tea_t tetra_netkey_find(uint16_t mcc, uint16_t mnc, uint8_t key[TETRA_KEY_BYTES])
{
	int at = -1;

	for (uint8_t n; (n = next_system(&at, mcc, mnc)) != CODEPLUG_SYSTEM_NONE;)
		for (unsigned a = TETRA_TEA1; a <= TETRA_TEA3; a++)
			if (codeplug_traffic_key(n, (uint8_t)a, 0, key, TETRA_KEY_BYTES) == (int)TETRA_KEY_BYTES)
				return (tetra_tea_t)a;
	return TETRA_TEA_NONE;
}

// The first number of a family of n without a record, -1 when all have one
static int free_number(uint16_t base, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		if (codeplug_kv_get((uint16_t)(base + i), NULL, 0) < 0)
			return (int)i;
	return -1;
}

tetra_netkey_t tetra_netkey_store(uint16_t mcc, uint16_t mnc, tetra_tea_t alg, const uint8_t *key)
{
	enum { OPS = 8 };
	codeplug_kv_op_t op[OPS];
	uint8_t sys[CODEPLUG_SYS_HDR + ID_LEN], rec[REC], nets = 0, no = CODEPLUG_SYSTEM_NONE, ops = 0;
	codeplug_kv_cursor_t c;
	uint16_t k;
	int at = -1, put = -1, len;
	bool ok;

	for (uint8_t n; (n = next_system(&at, mcc, mnc)) != CODEPLUG_SYSTEM_NONE;) {
		if (no == CODEPLUG_SYSTEM_NONE)
			no = n;
		nets = (uint8_t)(nets | 1u << n);
	}
	// Its keys go, but for the record the new one is written over
	codeplug_kv_begin(&c, CODEPLUG_KEY_TRAFFIC, CODEPLUG_KEY_TRAFFIC + TRAFFIC_N - 1u);
	while ((len = codeplug_kv_next(&c, &k, rec, sizeof rec)) >= 0) {
		if (len < (int)CODEPLUG_TRAFFIC_HDR || rec[0] >= CODEPLUG_SYSTEMS_RUN || !(nets >> rec[0] & 1u))
			continue;
		if (key != NULL && put < 0) {
			put = k - CODEPLUG_KEY_TRAFFIC;
		} else if (ops < OPS - 2) {	// two are the new key's
			op[ops++] = (codeplug_kv_op_t){ k, CODEPLUG_KV_REMOVE, NULL };
		} else {
			wipe(rec, sizeof rec);
			return TETRA_NETKEY_FAILED;
		}
	}
	if (key != NULL) {
		if (no == CODEPLUG_SYSTEM_NONE) {
			char name[CODEPLUG_NAME_LEN + 1];
			sbuf_t b;
			int n = free_number(CODEPLUG_KEY_SYSTEM, CODEPLUG_SYSTEMS_RUN);

			if (n < 0)
				return TETRA_NETKEY_FULL;
			no = (uint8_t)n;
			memset(sys, 0, sizeof sys);	// listen only, not shared
			sys[0] = CODEPLUG_SYSTYPE_TETRA;
			sys[3] = ID_LEN;
			sb_init(&b, name, sizeof name);
			sb_str(&b, "TETRA ");
			sb_u32(&b, mcc, 1);
			sb_chr(&b, '/');
			sb_u32(&b, mnc, 1);
			memcpy(&sys[12], name, strlen(name));
			sys[CODEPLUG_SYS_HDR] = (uint8_t)mcc;
			sys[CODEPLUG_SYS_HDR + 1] = (uint8_t)(mcc >> 8);
			sys[CODEPLUG_SYS_HDR + 2] = (uint8_t)mnc;
			sys[CODEPLUG_SYS_HDR + 3] = (uint8_t)(mnc >> 8);
			op[ops++] = (codeplug_kv_op_t){ (uint16_t)(CODEPLUG_KEY_SYSTEM + no), sizeof sys, sys };
		}
		if (put < 0)
			put = free_number(CODEPLUG_KEY_TRAFFIC, TRAFFIC_N);
		if (put < 0)
			return TETRA_NETKEY_FULL;
		memset(rec, 0, sizeof rec);
		rec[0] = no;
		rec[1] = (uint8_t)alg;
		memcpy(&rec[CODEPLUG_TRAFFIC_HDR], key, TETRA_KEY_BYTES);
		op[ops++] = (codeplug_kv_op_t){ (uint16_t)(CODEPLUG_KEY_TRAFFIC + put), sizeof rec, rec };
	}
	ok = ops == 0 || codeplug_kv_write(op, ops);
	wipe(rec, sizeof rec);
	return ok ? TETRA_NETKEY_OK : TETRA_NETKEY_FAILED;
}
