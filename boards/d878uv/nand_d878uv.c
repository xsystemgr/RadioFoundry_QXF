// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus SPI NAND (Kioxia, ID 98 EB 40 measured) on the family's bit-banged bus. The factory calibration is
// read from it (read past ECC: its pages report ECC failures with correct bytes, measured); with CONFIG_NAND_STORAGE
// the core's storage lives in RadioFoundry's own block range (nand_store_cfg.h), the only blocks the driver will
// program or erase. One recursive mutex serializes every NAND transaction once the scheduler runs
#include "d878uv.h"
#include "app/rtos_static.h"
#include "config.h"
#include "pins.h"
#include "nand_store_cfg.h"
#include "../anytone_family/nand_gpio.h"
#include "../anytone_family/nand_store.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

// 2 KB pages with 64 spare bytes (on-die ECC on), 64 pages per block, 2048 blocks (2 Gbit)
static spi_nand_t nand = {
	.bus = &nand_gpio_bus,
	.page_size = 2048,
	.spare_size = 64,
	.pages_per_block = 64,
	.blocks = 2048,
#if CONFIG_NAND_STORAGE
	// Feature 0xB0: ECC on, Kioxia's high speed read off (the stock firmware leaves it on; the internal data move
	// needs it off). Every block locked (0xA0 = 0x38, as the stock firmware leaves it) except during a program or
	// erase. Writes only in RadioFoundry's range. Without storage the window is empty: the chip is read only
	.config = 0x10,
	.lock_all = 0x38,
	.write_first = NAND_STORE_IDDB_FIRST,
	.write_blocks = NAND_STORE_IDDB_BLOCKS + NAND_STORE_SECTORS_BLOCKS,
#endif
};
static bool ready;
static SemaphoreHandle_t lock;
static cal878_t cal;
static bool cal_read;
static uint32_t cal_ecc_fails;

void nand_store_lock(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreTakeRecursive(lock, portMAX_DELAY);
	}
}

void nand_store_unlock(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreGiveRecursive(lock);
	}
}

spi_nand_t *nand_store_chip(void)
{
	return &nand;
}

bool nand_store_chip_ready(void)
{
	return ready;
}

// The calibration read past ECC; the block's valid marker decides (cal878_parse). The ECC failures are counted
static void read_cal(void)
{
	static uint8_t head[CAL878_HEAD_LEN];
	uint8_t mark[4];
	nand_store_lock();
	cal_read = ready && spi_nand_read_any(&nand, CAL878_ADDR, head, sizeof(head), &cal_ecc_fails) &&
		   spi_nand_read_any(&nand, CAL878_ADDR + CAL878_MARK_OFFSET, mark, sizeof(mark), &cal_ecc_fails);
	nand_store_unlock();
	cal_read = cal_read && cal878_parse(head, sizeof(head), mark, &cal);
}

bool d878uv_nand_init(void)
{
	if (lock == NULL) {
		lock = RTOS_RECURSIVE_MUTEX();
	}
	nand_gpio_pins_init();
	nand_store_lock();
	ready = spi_nand_probe(&nand);
	nand_store_unlock();
	if (ready) {
		read_cal();
	}
	return ready;
}

uint16_t d878uv_nand_id(void)
{
	return ready ? (uint16_t)(nand.manufacturer << 8 | nand.device) : 0;
}

const cal878_t *d878uv_cal(void)
{
	return cal_read ? &cal : NULL;
}

uint32_t d878uv_cal_ecc_fails(void)
{
	return cal_ecc_fails;
}

