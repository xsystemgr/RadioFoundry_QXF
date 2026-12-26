// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus: RadioFoundry's NAND block ranges for the family's storage (boards/anytone_family/nand_store.h).
// Blocks 1792-2047 (0x0E000000-0x0FFFFFFF), inside the run that is blank as the storage layer judges it (first and last
// page all 0xFF but for the factory's block mark) on this radio: blocks 1731-2047 (docs/testing/d878uv-bringup.md 4.0)
#ifndef D878UV_NAND_STORE_CFG_H
#define D878UV_NAND_STORE_CFG_H

#define NAND_STORE_IDDB_FIRST		1792u
#define NAND_STORE_IDDB_BLOCKS		224u
#define NAND_STORE_IDDB_LOGICAL		192u	// 24 MB of ID database, the rest spare for bad blocks and moves
#define NAND_STORE_SECTORS_FIRST	2016u
#define NAND_STORE_SECTORS_BLOCKS	32u
_Static_assert(NAND_STORE_IDDB_FIRST + NAND_STORE_IDDB_BLOCKS == NAND_STORE_SECTORS_FIRST,
	       "one run of blocks: the ID database's range right below the sectors'");
_Static_assert(NAND_STORE_SECTORS_FIRST + NAND_STORE_SECTORS_BLOCKS == 2048u, "the range ends at the chip's last block");

#endif
