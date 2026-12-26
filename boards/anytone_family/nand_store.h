// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AnyTone family's data flash for the core (hal_flash_t) on an SPI NAND: 4 KB sectors with NOR semantics over one
// block range (drivers/flash/nand_sectors, docs/spec/nand-sectors.md), with the ID database's range
// (drivers/flash/nand_blocks, docs/spec/nand-blocks.md) mapped in right after the open-firmware flash image's first
// 1 MB, so the image, and the ID database's room in it, runs on into it. Every call holds the board's NAND lock for the
// whole operation: a rewrite reads the old pages, then moves them inside the chip.
//
// The board's nand_store_cfg.h gives NAND_STORE_IDDB_FIRST / _BLOCKS / _LOGICAL and NAND_STORE_SECTORS_FIRST / _BLOCKS
// (its ranges, in blocks), and the board's code provides the functions below and the map, with the literals
// tools/boards.py reads, as `hal_flash_map_t nand_store_map`
#ifndef NAND_STORE_H
#define NAND_STORE_H

#include <stdbool.h>
#include "hal_flash.h"
#include "flash/spi_nand/spi_nand.h"
#include "flash/nand_blocks/nand_blocks.h"
#include "flash/nand_sectors/nand_sectors.h"

// --- From the board ---
spi_nand_t *nand_store_chip(void);	// the probed chip, its write window covering both ranges
bool nand_store_chip_ready(void);
void nand_store_lock(void);		// recursive; a no-op before the scheduler runs
void nand_store_unlock(void);
extern hal_flash_map_t nand_store_map;	// not const: without the ID database's range the image ends earlier

// --- The family's ---
extern hal_flash_t nand_store_flash;
bool nand_store_init(void);		// mount both ranges (the core's hal_flash_t.init calls it)
void nand_store_stats(nand_sectors_stats_t *st);
void nand_store_ext_stats(nand_blocks_stats_t *st);

// The ranges as they stand after the chip is known, and the chip's block count, for a board's diagnostics
void nand_store_ranges(uint16_t *iddb_first, uint16_t *sectors_first, uint16_t *chip_blocks);

#endif
