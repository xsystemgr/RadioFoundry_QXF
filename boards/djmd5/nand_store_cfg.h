// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5: how much of the NAND RadioFoundry keeps, in 128 KB blocks. No block numbers: the chip's write
// window is placed from the top of whatever part is fitted (spi_nand_t.write_from_top, nand_djmd5.c) and
// drivers/flash/nand_store lays both ranges out inside it, so a 1 Gbit and a 2 Gbit radio run the same image.
#ifndef DJMD5_NAND_STORE_CFG_H
#define DJMD5_NAND_STORE_CFG_H

#define DJMD5_NAND_IDDB_BLOCKS		224u
#define DJMD5_NAND_IDDB_LOGICAL		192u	// 24 MB of ID database, the rest spare for bad blocks and moves
#define DJMD5_NAND_SECTOR_BLOCKS	32u

#endif
