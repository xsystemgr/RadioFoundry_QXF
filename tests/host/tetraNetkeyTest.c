// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// A TETRA network's key in the codeplug (core/tetra/tetra_netkey.c) on a simulated flash: a new network, its key
// changed and removed, the Codeplug Editor's records, other systems' left alone, no room
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_records.h"
#include "storage/storage.h"
#include "tetra/tetra_netkey.h"
#include "sim/sim_flash.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

void storage_lock(void) {}
void storage_unlock(void) {}

#define FLASH_SIZE	0x200000u

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};
static band_t bands[] = { { 400000000, 480000000, true } };
const board_t board = { .name = "test", .bands = bands, .band_count = 1, .power_count = 9, .flash = &sim_flash };

static const uint8_t A[TETRA_KEY_BYTES] = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xAB }, B[TETRA_KEY_BYTES] = { 0xFF, 0xEE };

static void fresh(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	CHECK(storage_init());
	codeplug_init();
}

static unsigned count(uint16_t from, uint16_t to)
{
	codeplug_kv_cursor_t c;
	uint16_t k;
	uint8_t v[64];
	unsigned n = 0;

	codeplug_kv_begin(&c, from, to);
	while (codeplug_kv_next(&c, &k, v, sizeof v) >= 0)
		n++;
	return n;
}
#define SYSTEMS()	count(0x0100, 0x01FF)
#define KEYS()		count(0x1900, 0x1CFF)

static void testStore(void)
{
	// As site/static/js/codeplug/mode_tetra.js writes them
	static const uint8_t net[CODEPLUG_SYS_HDR + 4] = { [0] = 14, [3] = 4, [12] = 'T', 'E', 'T', 'R', 'A', ' ', '2', '1', '4', '/',
		'3', '0', '0', [28] = 214, 0, 44, 1 };
	static const uint8_t rec[15] = { 0, TETRA_TEA2, 0, 0, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0xAB };
	uint8_t k[TETRA_KEY_BYTES], v[64];

	fresh();
	CHECK(tetra_netkey_find(214, 300, k) == TETRA_TEA_NONE);
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA_NONE, NULL) == TETRA_NETKEY_OK && SYSTEMS() == 0);	// nothing to remove
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA2, A) == TETRA_NETKEY_OK);
	CHECK(codeplug_kv_get(0x0100, v, sizeof v) == (int)sizeof net && !memcmp(v, net, sizeof net));
	CHECK(codeplug_kv_get(0x1900, v, sizeof v) == (int)sizeof rec && !memcmp(v, rec, sizeof rec));
	CHECK(tetra_netkey_find(214, 300, k) == TETRA_TEA2 && !memcmp(k, A, sizeof k));
	CHECK(tetra_netkey_find(214, 301, k) == TETRA_TEA_NONE && tetra_netkey_find(213, 300, k) == TETRA_TEA_NONE);

	// Another cipher: in its place, not beside it
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA1, B) == TETRA_NETKEY_OK && SYSTEMS() == 1 && KEYS() == 1);
	CHECK(tetra_netkey_find(214, 300, k) == TETRA_TEA1 && !memcmp(k, B, sizeof k));

	CHECK(tetra_netkey_store(1023, 16383, TETRA_TEA3, A) == TETRA_NETKEY_OK && SYSTEMS() == 2 && KEYS() == 2);
	CHECK(tetra_netkey_find(1023, 16383, k) == TETRA_TEA3 && tetra_netkey_find(214, 300, k) == TETRA_TEA1);
	CHECK(codeplug_kv_get(0x0101, v, sizeof v) == 32 && !memcmp(&v[12], "TETRA 1023/16383", 16));	// all 16

	CHECK(tetra_netkey_store(214, 300, TETRA_TEA_NONE, NULL) == TETRA_NETKEY_OK && SYSTEMS() == 2 && KEYS() == 1);
	CHECK(tetra_netkey_find(214, 300, k) == TETRA_TEA_NONE && tetra_netkey_find(1023, 16383, k) == TETRA_TEA3);
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA3, A) == TETRA_NETKEY_OK && SYSTEMS() == 2 && KEYS() == 2);
}

// Of the Codeplug Editor's: a name of the user's, a key a cipher, a system of another type with the same numbers
static void testOthers(void)
{
	uint8_t sys[CODEPLUG_SYS_HDR + 4] = { [0] = 14, [3] = 4, [12] = 'M', 'i', 'n', 'e', [28] = 214, 0, 44, 1 }, v[64], k[TETRA_KEY_BYTES];
	uint8_t rec[15] = { 0, 0, 0, 0, 0, 9 };

	fresh();
	CHECK(codeplug_kv_set(0x0105, sys, sizeof sys));
	sys[0] = 13;
	CHECK(codeplug_kv_set(0x0100, sys, sizeof sys));
	for (uint8_t a = 1; a <= 3; a++) {
		rec[0] = 5;
		rec[1] = a;
		CHECK(codeplug_kv_set((uint16_t)(0x1900 + a), rec, sizeof rec));
	}
	rec[0] = 0;
	CHECK(codeplug_kv_set(0x1900, rec, sizeof rec));
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA2, A) == TETRA_NETKEY_OK && SYSTEMS() == 2 && KEYS() == 2);
	CHECK(tetra_netkey_find(214, 300, k) == TETRA_TEA2 && !memcmp(k, A, sizeof k));
	CHECK(codeplug_kv_get(0x0105, v, sizeof v) == 32 && !memcmp(&v[12], "Mine", 5));
	CHECK(codeplug_kv_get(0x1900, v, sizeof v) == 15 && v[0] == 0 && v[5] == 9);
	CHECK(tetra_netkey_store(214, 300, TETRA_TEA_NONE, NULL) == TETRA_NETKEY_OK && KEYS() == 1);
}

static void testFull(void)
{
	uint8_t k[TETRA_KEY_BYTES];

	fresh();
	for (uint16_t n = 0; n < CODEPLUG_SYSTEMS_RUN; n++)
		CHECK(tetra_netkey_store(214, n, TETRA_TEA1, A) == TETRA_NETKEY_OK);
	CHECK(tetra_netkey_store(214, 100, TETRA_TEA1, A) == TETRA_NETKEY_FULL && KEYS() == CODEPLUG_SYSTEMS_RUN);
	CHECK(tetra_netkey_store(214, 7, TETRA_TEA2, B) == TETRA_NETKEY_OK);	// one that is there still can
	CHECK(tetra_netkey_find(214, 7, k) == TETRA_TEA2 && tetra_netkey_find(214, 100, k) == TETRA_TEA_NONE);
}

int main(void)
{
	testStore();
	testOthers();
	testFull();
	printf("tetraNetkeyTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
