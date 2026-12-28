// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AnyTone Alinco DJ-MD5: board descriptor, clocks and reset-time pin levels, key map
#include "board.h"
#include "config.h"
#include "djmd5.h"
#include "txguard.h"
#include "flash/nand_store/nand_store.h"
#include "pins.h"
#include "mcu_io.h"
#include "hal_time.h"
#if CONFIG_USB
#include "usb/usb_device.h"
#endif
#if CONFIG_DMR
#include "modem/sct/sct_dmr.h"
#endif

// Transmit on both bands (the transmit plan's Task 8); a receive-only build (DJMD5_TX=0, txguard.h) marks them off,
// and the core refuses a key-up on a band whose .tx is false
static const band_t bands[] = {
	{ 136000000, 174000000, DJMD5_TX },
	{ 400000000, 480000000, DJMD5_TX },
};

static const char *const power_names[] = { "Low", "Mid", "High", "Turbo" };

// The front keys as printed. P1 and P2 take QUICK and CONTEXT; MENU confirms (held: the key lock), EXIT goes back. PF1-PF3
// are the side keys (Settings > Keys): Monitor, dual watch (PF2, the bottom key below PTT: press the other channel,
// hold on / off, the owner's choice, 2026-12-04), VFO/channel by default
static const keymap_entry_t keymap[] = {
	{ KEY_P1, ACT_QUICK, ACT_ZONE_UP, false, false, 0 },
	{ KEY_P2, ACT_CONTEXT, ACT_CONTEXT, false, false, 0 },
	{ KEY_MENU, ACT_SELECT, ACT_QUICK, false, false, 0 },
	{ KEY_EXIT, ACT_BACK, ACT_BACK, false, false, 0 },
	{ KEY_UP, ACT_NAV_UP, ACT_NAV_UP, false, true, 0 },
	{ KEY_DOWN, ACT_NAV_DOWN, ACT_NAV_DOWN, false, true, 0 },
	// The two small keys above the keypad, direct inputs on this radio (pins.h), and the side key that grounds a
	// sense line. The scan reports P1 and P2 by those names, so the table has to as well
	{ KEY_P1, ACT_MONITOR, ACT_MONITOR, true, false, 0 },
	{ KEY_P2, ACT_AB, ACT_DUAL_WATCH, false, false, 0 },
	{ KEY_PF3, ACT_VFO_TOGGLE, ACT_COPY_VFO, false, false, 0 },
	{ KEY_PTT, ACT_PTT, ACT_PTT, true, false, 0 },
	{ KEY_0, ACT_DIGIT_0, ACT_DIGIT_0, false, false, 0 },
	{ KEY_1, ACT_DIGIT_1, ACT_DIGIT_1, false, false, 0 },
	{ KEY_2, ACT_DIGIT_2, ACT_DIGIT_2, false, false, 0 },
	{ KEY_3, ACT_DIGIT_3, ACT_DIGIT_3, false, false, 0 },
	{ KEY_4, ACT_DIGIT_4, ACT_DIGIT_4, false, false, 0 },
	{ KEY_5, ACT_DIGIT_5, ACT_DIGIT_5, false, false, 0 },
	{ KEY_6, ACT_DIGIT_6, ACT_DIGIT_6, false, false, 0 },
	{ KEY_7, ACT_DIGIT_7, ACT_DIGIT_7, false, false, 0 },
	{ KEY_8, ACT_DIGIT_8, ACT_DIGIT_8, false, false, 0 },
	{ KEY_9, ACT_DIGIT_9, ACT_DIGIT_9, false, false, 0 },
	// Star held toggles the VFO: ACT_VFO_TOGGLE sits on PF3, the side key that grounds a sense line, which this
	// radio has not been found to have (the stock analysis gives it two direct keys, not three), so without this
	// there is no way to reach the VFO from the keypad. Star's short press opens the quick menu as before
	{ KEY_STAR, ACT_QUICK, ACT_VFO_TOGGLE, false, false, '*' },
	{ KEY_HASH, ACT_CONTEXT, ACT_CONTEXT, false, false, '#' },
};

static const uint8_t side_keys[] = { KEY_P1, KEY_P2, KEY_PF3 };
static const char *const side_key_names[] = { "P1", "P2", "PF3" };

const board_t board = {
	.name = BOARD_T_NAME,
#if CONFIG_DMR
	.caps = CAP_ENCODER | CAP_NO_BATTERY | CAP_LED_RGB | CAP_DMR | CAP_MODEM_VOICE,
	.dmr = &sct_dmr_modem,	// start() fails until the baseband has booted. Without the boot block no audio at all: all of it goes through the baseband (radio_djmd5.c)
	.modem_codec = djmd5_modem_codec,
	.boot_busy = djmd5_modem_booting,
#else
	.caps = CAP_ENCODER | CAP_NO_BATTERY | CAP_LED_RGB,
#endif
	.bands = bands,
	.band_count = sizeof(bands) / sizeof(bands[0]),
	.power_count = sizeof(power_names) / sizeof(power_names[0]),
	.power_names = power_names,
	.power_default = 0,
	.display = &djmd5_display,
	.input = &djmd5_input,
	.keymap = keymap,
	.keymap_len = sizeof(keymap) / sizeof(keymap[0]),
	.side_keys = side_keys,
	.side_key_names = side_key_names,
	.side_key_count = sizeof(side_keys),
	.quick_label = "P1",
	.context_label = "P2",
	.lock_label = "MENU",
	.text_star_space = true,
	.radio = &djmd5_radio,
	.chip_reg = djmd5_chip_reg,
	.power = &djmd5_power,
#if CONFIG_USB
	.host_port = &usb_cdc_stream,	// the debug link and CPS on the USB serial port
#endif
	.system = &mcu_system,
#if CONFIG_NAND_STORAGE
	.flash = &nand_store_flash,
#endif
#if CONFIG_DIAG
	.diag_line = djmd5_diag_line,
#if CONFIG_BENCH_DIAG
	.bench_item = djmd5_bench_item,
	.bench_step = djmd5_bench_step,
#endif
	.chip_reg_bytes = djmd5_chip_reg_bytes,
#endif
#if CONFIG_TETRA
	// This radio's tap reaches 32 kHz, so it can carry a wide mode (baseband_djmd5.c). Only the rx_wide_* fields
	// are filled in: DMR here goes through the SCT3258, not a soft modem on this tap
	.baseband = &djmd5_baseband,
	.tetra_start = djmd5_tetra_start,
	.tetra_stop = djmd5_tetra_stop,
	.tetra_poll = djmd5_tetra_poll,
	.tetra_state = djmd5_tetra_state,
#endif
};

// The 12 MHz crystal (measured, docs/testing/djmd5-bringup.md section 1) to 120 MHz
#define CRYSTAL_HZ	12000000u
#define CORE_HZ		120000000u

// Transmitter off: both DAC channels off and the transmit path's pins as inputs, their reset state (pins.h). Plain
// register writes only
void board_rf_safe(void)
{
	// The DAC drives its pins whatever their GPIO mode: both channels off first (PA4, PA5)
	if (mcu_dac_clocked()) {
		DAC_CTL &= ~(DAC_CTL_DEN0 | DAC_CTL_DEN1);
	}
	mcu_pin_in(PIN_RF_SAFE_PA4, MCU_PULL_NONE);
	mcu_pin_in(PIN_RF_SAFE_PA5, MCU_PULL_NONE);
	mcu_pin_in(PIN_RF_SAFE_PC4, MCU_PULL_NONE);
	mcu_pin_in(PIN_RF_SAFE_PD0, MCU_PULL_UP);	// the burst line: an input; high when nothing drives it (pa_gate_can_key)
	mcu_pin_in(PIN_RF_SAFE_PE6, MCU_PULL_NONE);
}

void board_early_init(void)
{
	mcu_clock_init(CRYSTAL_HZ, CORE_HZ);
	// Hold the radio on before anything else can let go of it (pins.h), and park the NAND's chip select high: the
	// screen looked dead in a build that left PE2 low, which is this line, not a rail of the display's
	mcu_pin_out(PIN_POWER_HOLD, true, false);
	mcu_pin_out(PIN_NAND_CS, true, false);
	// PA15, PB3 and PB4 are the NAND's MISO and the RF bus, and PA14 is PF2: JTAG and SWD both off. A debugger connects
	// under reset (NRST held low) only
	mcu_swd_release();
}

void board_init(void)
{
	djmd5_power.init();
	djmd5_nand_init();	// the calibration, read only
#if CONFIG_NAND_STORAGE
	// The core's storage: mounted before storage_init reads it. Without it the radio runs on the default settings
	nand_store_flash.init();
#endif
#if CONFIG_DMR
	djmd5_modem_init();
#if DJMD5_BENCH_STEPS
	djmd5_bench_init();
#endif
#endif
}
