// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's data flash on an SPI NAND (nand_store.h)
#include "config.h"
#if CONFIG_NAND_STORAGE	// the whole file
#include "nand_store.h"
#include "nand_store_cfg.h"
#include "hal_time.h"
#include "app/watchdog.h"
#include "FreeRTOS.h"
#include "task.h"

// RadioFoundry's ranges as the layers see them (nand_dev_t): blocks and pages from the range's first block, the range
// in ctx. The chip's write window refuses anything outside both as well
typedef struct {
	uint16_t first, blocks;
} range_t;

// The board's numbers end at the last block of the part it was written for. A radio of this family can be fitted
// with a smaller one, so rebase_ranges moves both down to end at this chip's last block, the same rule the chip's
// own write window follows (spi_nand_t.write_from_top): the two then agree on where the store may write
static range_t sectors_range = { NAND_STORE_SECTORS_FIRST, NAND_STORE_SECTORS_BLOCKS };
static range_t iddb_range = { NAND_STORE_IDDB_FIRST, NAND_STORE_IDDB_BLOCKS };
#define NAND_STORE_TOP	(NAND_STORE_SECTORS_FIRST + NAND_STORE_SECTORS_BLOCKS)

#define PPB		64u
#define MAX_CHUNKS	2u

static uint32_t pages(const range_t *r)
{
	return (uint32_t)r->blocks * PPB;
}

static uint32_t first_page(const range_t *r)
{
	return (uint32_t)r->first * PPB;
}

static bool dev_read(void *ctx, uint32_t page, uint16_t column, void *buf, uint32_t len)
{
	const range_t *r = ctx;
	nand_store_lock();
	bool ok = nand_store_chip_ready() && page < pages(r) &&
		  spi_nand_read_page(nand_store_chip(), first_page(r) + page, column, buf, len);
	nand_store_unlock();
	return ok;
}

static nand_result_t result(spi_nand_result_t r)
{
	return r == SPI_NAND_DONE ? NAND_OK : r == SPI_NAND_FAILED ? NAND_FAILED : NAND_ERROR;
}

static nand_result_t dev_program(void *ctx, uint32_t page, uint32_t src, const nand_chunk_t *chunks, unsigned n)
{
	const range_t *rg = ctx;
	spi_nand_chunk_t c[MAX_CHUNKS];
	if (!nand_store_chip_ready() || page >= pages(rg) || (src != NAND_SECTORS_NO_PAGE && src >= pages(rg)) ||
	    n > MAX_CHUNKS) {
		return NAND_ERROR;
	}
	for (unsigned i = 0; i < n; i++) {
		c[i].column = chunks[i].column;
		c[i].len = chunks[i].len;
		c[i].data = chunks[i].data;
	}
	nand_store_lock();
	spi_nand_result_t r = spi_nand_program(nand_store_chip(), first_page(rg) + page,
					       src == NAND_SECTORS_NO_PAGE ? SPI_NAND_NO_PAGE : first_page(rg) + src, c, n);
	nand_store_unlock();
	return result(r);
}

static nand_result_t dev_erase(void *ctx, uint16_t block)
{
	const range_t *rg = ctx;
	if (!nand_store_chip_ready() || block >= rg->blocks) {
		return NAND_ERROR;
	}
	nand_store_lock();
	spi_nand_result_t r = spi_nand_erase(nand_store_chip(), rg->first + block);
	nand_store_unlock();
	return result(r);
}

static bool dev_block_bad(void *ctx, uint16_t block, bool *bad)
{
	const range_t *rg = ctx;
	nand_store_lock();
	bool ok = nand_store_chip_ready() && block < rg->blocks && spi_nand_block_bad(nand_store_chip(), rg->first + block, bad);
	nand_store_unlock();
	return ok;
}

static void dev_mark_bad(void *ctx, uint16_t block)
{
	const range_t *rg = ctx;
	if (nand_store_chip_ready() && block < rg->blocks) {
		nand_store_lock();
		spi_nand_mark_bad(nand_store_chip(), rg->first + block);
		nand_store_unlock();
	}
}

// The sector layer's long loops keep the CPU with busy waits: the watchdog is fed per block or sector, and every
// DEV_BUSY_YIELD_MS of such work gives the other tasks one tick (docs/spec/watchdog.md 4)
#define DEV_BUSY_YIELD_MS	20u

static void dev_busy(void *ctx)
{
	static uint32_t last_yield;
	(void)ctx;
	uint32_t now = hal_millis();
#if CONFIG_WATCHDOG
	watchdog_kick(now);
#endif
	if (now - last_yield >= DEV_BUSY_YIELD_MS && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		vTaskDelay(1);
		last_yield = hal_millis();
	}
}

// The factory's block test leaves ten 0x55 bytes at the start of a block, the rest erased (read on a radio): blank to
// the sector layer
static const uint8_t factory_mark[10] = { 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55, 0x55 };

static const nand_dev_t sectors_dev = {
	.ctx = (void *)&sectors_range,
	.pages_per_block = PPB,
	.blocks = NAND_STORE_SECTORS_BLOCKS,
	.spare_size = 64,
	.read = dev_read,
	.program = dev_program,
	.erase = dev_erase,
	.block_bad = dev_block_bad,
	.mark_bad = dev_mark_bad,
	.busy = dev_busy,
	.factory_mark = factory_mark,
	.factory_mark_len = sizeof(factory_mark),
};

static const nand_dev_t iddb_dev = {
	.ctx = (void *)&iddb_range,
	.pages_per_block = PPB,
	.blocks = NAND_STORE_IDDB_BLOCKS,
	.spare_size = 64,
	.read = dev_read,
	.program = dev_program,
	.erase = dev_erase,
	.block_bad = dev_block_bad,
	.mark_bad = dev_mark_bad,
	.busy = dev_busy,
	.factory_mark = factory_mark,
	.factory_mark_len = sizeof(factory_mark),
};

// The device, laid out as the SPI NOR radios' so the open-firmware codeplug images sit at the addresses the core's
// defaults use: the 64 KB "EEPROM" image at 0, the settings ring and the sector journal in the gap after it, the 1 MB
// "flash" image at 0x20000 and the ID database's range right after it (the image's end), then the native codeplug and
// the staging area. The sector layer holds all but the ID database's range: its addresses from 0x120000 show above
// EXT_END. The factory calibration stays in the factory NAND blocks, read only
#define SECTORS		(0x260000u / NAND_SECTORS_SECTOR)
#define EXT		0x120000u
#define EXT_SIZE	((uint32_t)NAND_STORE_IDDB_LOGICAL * PPB * NAND_BLOCKS_PAGE)
#define EXT_END		(EXT + EXT_SIZE)

// The sector layer's RAM: 2 bytes per sector, 6 per block
static uint16_t sector_map[SECTORS];
static uint8_t block_live[NAND_STORE_SECTORS_BLOCKS];
static uint8_t block_flags[NAND_STORE_SECTORS_BLOCKS];
static uint32_t block_order[NAND_STORE_SECTORS_BLOCKS];
static nand_sectors_t layer = {
	.dev = &sectors_dev,
	.sectors = SECTORS,
	.map = sector_map,
	.live = block_live,
	.flags = block_flags,
	.order = block_order,
};

// The ID database's: 2 bytes per logical block, 1 per physical
static uint16_t ext_map[NAND_STORE_IDDB_LOGICAL];
static uint8_t ext_flags[NAND_STORE_IDDB_BLOCKS];
static nand_blocks_t ext = {
	.dev = &iddb_dev,
	.blocks = NAND_STORE_IDDB_LOGICAL,
	.map = ext_map,
	.flags = ext_flags,
};
static bool ext_up;

// A device range in one of the two layers: true for the ID database's range (*a made relative to it), false for the
// sector layer (*a its address there). Ranges don't straddle the boundaries: span() splits them
static bool in_ext(uint32_t *a)
{
	if (*a >= EXT && *a < EXT_END) {
		*a -= EXT;
		return true;
	}
	if (*a >= EXT_END) {
		*a -= EXT_SIZE;
	}
	return false;
}

// Bytes from addr to the next boundary between the layers
static uint32_t span(uint32_t addr, uint32_t len)
{
	uint32_t edge = addr < EXT ? EXT : addr < EXT_END ? EXT_END : 0xFFFFFFFFu;
	return edge - addr < len ? edge - addr : len;
}

static bool init(void)
{
	return nand_store_init();
}

static bool rd(uint32_t addr, void *buf, uint32_t len)
{
	uint8_t *p = buf;
	bool ok = true;
	nand_store_lock();
	while (ok && len > 0) {
		uint32_t n = span(addr, len), a = addr;
		ok = in_ext(&a) ? ext_up && nand_blocks_read(&ext, a, p, n) : nand_sectors_read(&layer, a, p, n);
		addr += n;
		p += n;
		len -= n;
	}
	nand_store_unlock();
	return ok;
}

// A change in the sector layer first finishes the ID database's open copy: whatever the core writes there next may
// count on what it wrote before
static bool sync_ext(void)
{
	return !ext_up || nand_blocks_sync(&ext);
}

static bool wr(uint32_t addr, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	bool ok = true;
	nand_store_lock();
	while (ok && len > 0) {
		uint32_t n = span(addr, len), a = addr;
		ok = in_ext(&a) ? ext_up && nand_blocks_write(&ext, a, p, n) : sync_ext() && nand_sectors_write(&layer, a, p, n);
		addr += n;
		p += n;
		len -= n;
	}
	nand_store_unlock();
	return ok;
}

static bool er(uint32_t addr)
{
	nand_store_lock();
	bool ok = in_ext(&addr) ? ext_up && nand_blocks_erase(&ext, addr) : sync_ext() && nand_sectors_erase(&layer, addr);
	nand_store_unlock();
	return ok;
}

// One sector's new content in one step: the core's codeplug sector rewrite uses it, with no journal and no erase first
static bool rep(uint32_t addr, const void *data)
{
	nand_store_lock();
	bool ok = in_ext(&addr) ? ext_up && nand_blocks_replace(&ext, addr, data) :
				  sync_ext() && nand_sectors_replace(&layer, addr, data);
	nand_store_unlock();
	return ok;
}

static bool syn(void)
{
	nand_store_lock();
	bool ok = sync_ext();
	nand_store_unlock();
	return ok;
}

hal_flash_t nand_store_flash = {
	.init = init,
	.size = 0,
	.erase_size = NAND_SECTORS_SECTOR,
	.read = rd,
	.write = wr,
	.erase = er,
	.replace = rep,
	.sync = syn,
	.map = &nand_store_map,
};

// Both ranges down to the chip's last block, once. False when they would not fit the part fitted: the store then
// stays down rather than writing somewhere the board never meant
static bool rebase_ranges(void)
{
	static bool done;
	if (done) {
		return iddb_range.first != 0;
	}
	done = true;
	uint16_t blocks = nand_store_chip()->blocks;
	if (blocks == 0 || blocks >= NAND_STORE_TOP) {
		return true;	// the part the board's numbers were written for, or a larger one
	}
	uint16_t down = (uint16_t)(NAND_STORE_TOP - blocks);
	if (down >= iddb_range.first) {
		iddb_range.first = 0;	// a chip too small for the store at all
		return false;
	}
	sectors_range.first = (uint16_t)(sectors_range.first - down);
	iddb_range.first = (uint16_t)(iddb_range.first - down);
	return true;
}

// The ranges as they stand, for the board's diagnostics
void nand_store_ranges(uint16_t *iddb_first, uint16_t *sectors_first, uint16_t *chip_blocks)
{
	*iddb_first = iddb_range.first;
	*sectors_first = sectors_range.first;
	*chip_blocks = nand_store_chip()->blocks;
}

bool nand_store_init(void)
{
	nand_store_lock();
	bool ok = nand_store_chip_ready() && rebase_ranges() && nand_sectors_mount(&layer);
	// The ID database's range: its own mount. Without it (foreign data in the range, a bad setup) the image ends where
	// the sector layer's first part does, as on the NOR radios, and the database keeps that room
	ext_up = ok && nand_blocks_mount(&ext);
	if (!ext_up) {
		nand_store_map.openfw_end = EXT;
	}
	nand_store_unlock();
	nand_store_flash.size = ok ? nand_sectors_size(&layer) + EXT_SIZE : 0;
	return ok;
}

void nand_store_stats(nand_sectors_stats_t *st)
{
	nand_store_lock();
	nand_sectors_get_stats(&layer, st);
	nand_store_unlock();
}

void nand_store_ext_stats(nand_blocks_stats_t *st)
{
	nand_store_lock();
	nand_blocks_get_stats(&ext, st);
	nand_store_unlock();
}

#endif	// CONFIG_NAND_STORAGE
