// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5: RadioFoundry's NAND block ranges for the family's storage (boards/anytone_family/nand_store.h).
// Blocks 1792-2047 (0x0E000000-0x0FFFFFFF), inside the run that is blank as the storage layer judges it (first and last
// page all 0xFF but for the factory's block mark) on this radio: blocks 1731-2047 (docs/testing/djmd5-bringup.md 4.0)
#ifndef DJMD5_NAND_STORE_CFG_H
#define DJMD5_NAND_STORE_CFG_H

#define NAND_STORE_IDDB_FIRST		1792u
#define NAND_STORE_IDDB_BLOCKS		224u
#define NAND_STORE_IDDB_LOGICAL		192u	// 24 MB of ID database, the rest spare for bad blocks and moves
#define NAND_STORE_SECTORS_FIRST	2016u
#define NAND_STORE_SECTORS_BLOCKS	32u
_Static_assert(NAND_STORE_IDDB_FIRST + NAND_STORE_IDDB_BLOCKS == NAND_STORE_SECTORS_FIRST,
	       "one run of blocks: the ID database's range right below the sectors'");
// The numbers above are the 2 Gbit part's. They say how far the ranges sit from the top, which is what the store
// and the chip's write window both use: a radio fitted with a 1 Gbit part keeps the same 256 blocks at its own top
_Static_assert(NAND_STORE_SECTORS_FIRST + NAND_STORE_SECTORS_BLOCKS == 2048u,
	       "the ranges end at the last block of the part the numbers were written for");

#endif
