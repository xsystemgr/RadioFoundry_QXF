// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 SPI NAND (Kioxia, ID 98 EB 40 measured) on the family's bit-banged bus. The factory calibration is
// read from it (read past ECC: its pages report ECC failures with correct bytes, measured); with CONFIG_NAND_STORAGE
// the core's storage lives in RadioFoundry's own block range (nand_store_cfg.h), the only blocks the driver will
// program or erase. One recursive mutex serializes every NAND transaction once the scheduler runs
#include "djmd5.h"
#include "app/rtos_static.h"
#include "config.h"
#include "pins.h"
#include "hal_time.h"
#include "nand_store_cfg.h"
#include "../anytone_family/nand_gpio.h"
#include "../anytone_family/nand_store.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

// 2 KB pages with 64 spare bytes (on-die ECC on), 64 pages per block. The block count here is the 2 Gbit part's;
// spi_nand_fit replaces it with the fitted part's from its ID, so a 1 Gbit radio runs the same image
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
	// From the top of whatever part is fitted, not a fixed block: the 868-family radios carry a 1 Gbit NAND where
	// the 878UVII carries 2 Gbit, and a fixed window written for the larger one falls off the smaller one and
	// leaves the chip read only, so nothing the user changes is kept. spi_nand_fit resolves it from the chip's ID;
	// boards/anytone_family/nand_store.c moves its own ranges down by the same rule
	.write_from_top = NAND_STORE_IDDB_BLOCKS + NAND_STORE_SECTORS_BLOCKS,
	.write_blocks = NAND_STORE_IDDB_BLOCKS + NAND_STORE_SECTORS_BLOCKS,
#endif
};
static bool ready;
static SemaphoreHandle_t lock;
static caldj_t cal;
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

// The calibration read past ECC; the block's valid marker decides (caldj_parse). The ECC failures are counted
static void read_cal(void)
{
	static uint8_t head[CALDJ_HEAD_LEN];
	uint8_t mark[4];
	nand_store_lock();
	cal_read = ready && spi_nand_read_any(&nand, CALDJ_ADDR, head, sizeof(head), &cal_ecc_fails) &&
		   spi_nand_read_any(&nand, CALDJ_ADDR + CALDJ_MARK_OFFSET, mark, sizeof(mark), &cal_ecc_fails);
	nand_store_unlock();
	cal_read = cal_read && caldj_parse(head, sizeof(head), mark, &cal);
}

bool djmd5_nand_init(void)
{
	if (lock == NULL) {
		lock = RTOS_RECURSIVE_MUTEX();
	}
#if DJMD5_NAND_RAILS
	// Bring-up: the chip answers nothing on this radio, so try the outputs the 868 page leaves unidentified
	// (hardware-anytone.md 4.3) as a supply for it. PC4 is the antenna path, PD1 and PD7 are the baseband's and
	// PC7 is low in its reset sequence, so those stay out; PE2 is the display's rail and is already high
	mcu_pin_out(GPIOA, MCU_PIN(1), true, false);
	mcu_pin_out(GPIOC, MCU_PIN(3) | MCU_PIN(13), true, false);
	hal_delay_ms(10);
#endif
	nand_gpio_pins_init();
	nand_store_lock();
	ready = spi_nand_probe(&nand);
	nand_store_unlock();
	if (ready) {
		read_cal();
	}
	return ready;
}

uint16_t djmd5_nand_id(void)
{
	return ready ? (uint16_t)(nand.manufacturer << 8 | nand.device) : 0;
}

// What the probe saw, whether it got a part or not: the two ID bytes and how far it got (spi_nand_t.probe_step)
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

