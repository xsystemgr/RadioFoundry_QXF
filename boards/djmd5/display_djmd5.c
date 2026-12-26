// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display: 1.77" 160x128 ST7735S-class TFT on the family's 8080 bus (boards/anytone_family). The data
// lines PE7-PE14 are also the keypad rows: the key scan and a flush take turns (djmd5_display_lock). Backlight on PB0,
// on or off until its PWM is written
#include "djmd5.h"
#include "app/rtos_static.h"
#include "config.h"
#include "pins.h"
#include "mcu_io.h"
#include "../anytone_family/lcd8080_gpio.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include "task.h"

// The panel is 128x160. DJMD5_PORTRAIT picks which axis the UI's x runs along: the controller's row axis through
// MADCTL's MV bit (landscape, the family's other boards) or its column axis with MV clear, as the 868 vendor init
// does (hardware-anytone.md section 4.2: MADCTL 0x88, CASET 0..0x80, RASET 0..0xA0). The frame buffer is 10240 B
// either way. Which one stands upright on the glass is read on the radio
#if DJMD5_PORTRAIT
#define LCD_W		128u
#define LCD_H		160u
#else
#define LCD_W		160u
#define LCD_H		128u
#endif

// The two move together: the geometry above and MADCTL's MV bit pick the same axis, or the picture comes out turned
// with the rows past the panel's end full of noise. The driver's type 0 base is 0xA0 (MY | MV), so the correction
// carries MV exactly when the layout is the landscape one
#define LCD_MADCTL	(0xA0u ^ (DJMD5_MADCTL_XOR))
_Static_assert(((LCD_MADCTL & 0x20u) != 0) == (DJMD5_PORTRAIT == 0),
	       "DJMD5_MADCTL_XOR and DJMD5_PORTRAIT disagree about which panel axis the UI's x runs along");

static bool ready;
static SemaphoreHandle_t lock;

// The type's landscape with red and blue swapped: the panel is BGR (measured with the pin probe: 0xF800 showed blue).
// The orientation bits are checked on the radio (docs/testing/djmd5-bringup.md)
static const st7735_t panel = {
	.bus = &lcd8080_bus,
	.type = 0,
	.madctl_xor = DJMD5_MADCTL_XOR,
	.width = LCD_W,
	.height = LCD_H,
};

void djmd5_display_lock(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreTake(lock, portMAX_DELAY);
	}
}

void djmd5_display_unlock(void)
{
	if (lock != NULL && xTaskGetSchedulerState() == taskSCHEDULER_RUNNING) {
		xSemaphoreGive(lock);
	}
}

static void init(void)
{
	lock = RTOS_MUTEX();
	lcd8080_pins_init();
	mcu_pin_out(PIN_BACKLIGHT, false, false);
	st7735_init(&panel);
	ready = true;
}

static void flush(const void *fb, const uint16_t *palette, uint16_t y0, uint16_t y1)
{
	if (ready) {
		djmd5_display_lock();
		st7735_write_rows_indexed(&panel, (const uint8_t *)fb, palette, y0, y1);
		djmd5_display_unlock();
	}
}

#if DJMD5_BENCH_STEPS
// The bench runner's own drawing, with the display's lock already held (bench_djmd5.c)
void djmd5_display_fill(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint16_t rgb565)
{
	if (ready) {
		st7735_fill_raw(&panel, x0, y0, x1, y1, rgb565);
	}
}
#endif

static void set_backlight(uint8_t percent)
{
	mcu_pin_write(PIN_BACKLIGHT, percent > 0);
}

const hal_display_t djmd5_display = {
	.width = LCD_W,
	.height = LCD_H,
	.bpp = 4,
	.inset_top = DISPLAY_INSET_TOP,
	.inset_bottom = DISPLAY_INSET_BOTTOM,
	.inset_left = DISPLAY_INSET_LEFT,
	.inset_right = DISPLAY_INSET_RIGHT,
	.init = init,
	.flush_indexed = flush,
	.set_backlight = set_backlight,
};
