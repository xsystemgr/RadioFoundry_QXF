// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus: the core's storage map on the NAND (the family's layout, boards/anytone_family/nand_store.c), in
// RadioFoundry's own block range (nand_store_cfg.h)
#include "d878uv.h"
#include "../anytone_family/nand_store.h"

// Not const: without the ID database's range (it didn't mount) the image ends at 0x120000 (nand_store_init)
hal_flash_map_t nand_store_map = {
	.settings_addr = 0x011000u,
	.settings_size = 0x008000u,	// 8 sectors
	.journal_addr = 0x019000u,	// 2 sectors
	.openfw_eeprom = 0x000000u,
	.openfw_flash = 0x020000u,
	.openfw_end = 0x1920000u,	// 0x120000 + the ID database's 192 blocks of 128 KB
	.calibration_addr = 0,
	.calibration_size = 0,
	.native_addr = 0x1920000u,	// the sector layer's 0x120000
	.native_size = 0x100000u,
	.staging_addr = 0x1A20000u,	// its 0x220000
	.staging_size = 0x040000u,
};
