// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 SPI NAND: Kioxia TC58CVG0S3 (1 Gbit, ID 98 C2, read on the radio) on GPIO pins, bit-banged, shared
// through drivers/flash/nand_store. The chip select is PE2 on this radio, not the PB8 the family's other handheld
// uses (docs/spec/hardware-djmd5.md 1). The factory calibration is read from it past ECC: its pages report ECC
// failures with correct bytes. With CONFIG_NAND_STORAGE the core's storage lives in RadioFoundry's own blocks, at
// the top of whatever part is fitted, the only blocks the driver will program or erase.
#include "djmd5.h"
#include "config.h"
#include "pins.h"
#include "mcu_io.h"
#include "nand_store_cfg.h"
#include "flash/nand_store/nand_store.h"
#include "bus/spi_gpio/spi_gpio.h"

static void chip_select(bool active)
{
	mcu_pin_write(PIN_NAND_CS, !active);
}

// Mode 0 through the shared bit-banged SPI (bus/spi_gpio). GPIO stores at 120 MHz keep each half period well above
// the chip's minimum
#define NAND_CLK(v)	mcu_pin_write(PIN_NAND_CLK, v)
#define NAND_MOSI(v)	mcu_pin_write(PIN_NAND_MOSI, v)
#define NAND_MISO()	mcu_pin_read(PIN_NAND_MISO)
SPI_GPIO_XFER(xfer, NAND_CLK, NAND_MOSI, NAND_MISO)

static const spi_bus_t bus = { .select = chip_select, .xfer = xfer };

#define PPB		64u
#define PAGE_SIZE	2048u

// 2 KB pages with 64 spare bytes (on-die ECC on). The block count is the 2 Gbit part's: spi_nand_fit replaces it
// with the fitted part's from its ID, so this radio's 1 Gbit part and a 2 Gbit one run the same image
static spi_nand_t nand = {
	.bus = &bus,
	.page_size = PAGE_SIZE,
	.spare_size = 64,
	.pages_per_block = PPB,
	.blocks = 2048,
#if CONFIG_NAND_STORAGE
	// Feature 0xB0: ECC on, the maker's high speed read off (the internal data move needs it off). Every block
	// locked except during a program or erase
	.config = 0x10,
	.lock_all = 0x38,
	// From the top of whatever part is fitted, not a fixed block: this radio carries 1 Gbit where the family's
	// other handheld carries 2 Gbit, and a fixed window written for the larger one falls off the smaller one and
	// leaves the chip read only. spi_nand_fit resolves it from the chip's ID, and nand_store lays its ranges out
	// inside the window it resolves, so neither needs to know the part
	.write_from_top = DJMD5_NAND_IDDB_BLOCKS + DJMD5_NAND_SECTOR_BLOCKS,
	.write_blocks = DJMD5_NAND_IDDB_BLOCKS + DJMD5_NAND_SECTOR_BLOCKS,
#endif
};

#if CONFIG_NAND_STORAGE
// The core's data flash, laid out as the SPI NOR radios' so the open-firmware codeplug images sit at the addresses
// the core's defaults use: the 64 KB "EEPROM" image at 0, the settings ring and the sector journal in the gap after
// it, the 1 MB "flash" image at 0x20000 and the ID database's 24 MB right after it (the image's end), then the
// native codeplug and the staging area. The factory calibration stays in the factory blocks, read only
#define SECTORS		(0x260000u / NAND_SECTORS_SECTOR)
#define EXT		0x120000u
#define EXT_SIZE	((uint32_t)DJMD5_NAND_IDDB_LOGICAL * PPB * PAGE_SIZE)
#define EXT_END		(EXT + EXT_SIZE)

static const hal_flash_map_t map = {
	.settings_addr = 0x011000u,
	.settings_size = 0x008000u,	// 8 sectors
	.journal_addr = 0x019000u,	// 2 sectors
	.openfw_eeprom = 0x000000u,
	.openfw_flash = 0x020000u,
	.openfw_end = 0x1920000u,	// EXT_END
	.calibration_addr = 0,
	.calibration_size = 0,
	.native_addr = 0x1920000u,	// the sector layer's 0x120000
	.native_size = 0x100000u,
	.staging_addr = 0x1A20000u,	// its 0x220000
	.staging_size = 0x040000u,
};
_Static_assert(EXT_END == 0x1920000u, "the map's literals (tools/boards.py reads them) follow EXT_END");

// The factory's block test leaves ten 0x55 bytes at the start of each block, the rest erased: blank to the sector
// layer, which would otherwise refuse the whole range as holding data it didn't write
static const uint8_t factory_mark[] = NAND_FACTORY_MARK_55;

// The sector layer's RAM: 2 bytes per sector, 6 per block; the ID database's: 2 per logical block, 1 per physical
static uint16_t sector_map[SECTORS];
static uint8_t block_live[DJMD5_NAND_SECTOR_BLOCKS];
static uint8_t block_flags[DJMD5_NAND_SECTOR_BLOCKS];
static uint32_t block_order[DJMD5_NAND_SECTOR_BLOCKS];
static uint16_t ext_map[DJMD5_NAND_IDDB_LOGICAL];
static uint8_t ext_flags[DJMD5_NAND_IDDB_BLOCKS];
#endif

static const nand_store_cfg_t store = {
	.nand = &nand,
#if CONFIG_NAND_STORAGE
	.map = &map,
	.sectors = SECTORS,
	.sector_map = sector_map,
	.block_live = block_live,
	.block_flags = block_flags,
	.block_order = block_order,
	.factory_mark = factory_mark,
	.factory_mark_len = sizeof(factory_mark),
	// ext_first 0: the ID database takes the window's first blocks and the sector layer gets the rest, so neither
	// range names a block number and both follow the window wherever the chip's size puts it
	.ext_blocks = DJMD5_NAND_IDDB_BLOCKS,
	.ext_logical = DJMD5_NAND_IDDB_LOGICAL,
	.ext_addr = EXT,
	.ext_map = ext_map,
	.ext_flags = ext_flags,
#endif
};

static caldj_t cal;
static bool cal_read;
static uint32_t cal_ecc_fails;

// The calibration read past ECC; the block's valid marker decides (caldj_parse). The ECC failures are counted
static void read_cal(void)
{
	static uint8_t head[CALDJ_HEAD_LEN];
	uint8_t mark[4];

	cal_read = nand_store_read_any(CALDJ_ADDR, head, sizeof(head), &cal_ecc_fails) &&
		   nand_store_read_any(CALDJ_ADDR + CALDJ_MARK_OFFSET, mark, sizeof(mark), &cal_ecc_fails);
	cal_read = cal_read && caldj_parse(head, sizeof(head), mark, &cal);
}

bool djmd5_nand_init(void)
{
	mcu_pin_out(PIN_NAND_CS, true, false);
	mcu_pin_out(PIN_NAND_CLK, false, false);
	mcu_pin_out(PIN_NAND_MOSI, false, false);
	mcu_pin_in(PIN_NAND_MISO, MCU_PULL_UP);
	bool ok = nand_store_init(&store);
	if (ok) {
		read_cal();
	}
	return ok;
}

uint16_t djmd5_nand_id(void)
{
	return nand_store_id();
}

uint16_t djmd5_nand_probe_id(void)
{
	return (uint16_t)(nand.probe_id[0] << 8 | nand.probe_id[1]);
}

uint8_t djmd5_nand_probe_step(void)
{
	return nand.probe_step;
}

const caldj_t *djmd5_cal(void)
{
	return cal_read ? &cal : NULL;
}

uint32_t djmd5_cal_ecc_fails(void)
{
	return cal_ecc_fails;
}
