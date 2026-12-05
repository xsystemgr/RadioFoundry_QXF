// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display driver — ZEL1008 TFT panel.
//
// Transport: GPIO bit-bang 8080 parallel, 8-bit data bus.
// Confirmed from stock firmware binary (DJ-MD5-COM_V1.13e) static analysis:
//   D0-D7  = PE7-PE14   (write-modify via GPIOE OCTL, mask 0x807F, shift 7)
//   DC     = PB10       (low=command, high=data)
//   RESET  = PB11       (active low)
//   CS     = PB12       (active low)
//   WR     = PB13       (active low, write strobe)
//   RD     = PE15       (held high; no readback needed)
//   BL     = PB0        (confirmed from service manual §6)
//
// Controller: ST7735S-compatible command set (B1/B2/B3/B4/C0-C5/E0/E1 gamma).
// Init sequence extracted verbatim from stock function at 0x08031822.
// Window: 128×160 (CASET 0x00-0x7F, RASET 0x00-0x9F in stock init).
// MADCTL = 0xE8 (from stock), COLMOD = 0x55 (16-bit RGB565).
// Display On (0x29) is a separate call in stock — not part of the init function.

#include "djmd5.h"
#include "hal_display.h"
#include "hal_time.h"
#include "config.h"
#include "platform.h"

// ---- Panel geometry -------------------------------------------------------
// Stock CASET/RASET: 0x00-0x80 (128 columns), 0x00-0xA0 (160 rows)
#define PANEL_W     128u
#define PANEL_H     160u

// ---- GPIO bases -----------------------------------------------------------
#define GPIOB_ODR   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_ODR))
#define GPIOB_BSRR  (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BSRR))
#define GPIOB_BRR   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BRR))
#define GPIOE_ODR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_ODR))
#define GPIOE_BSRR  (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR))
#define GPIOE_BRR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR))

// ---- GPIOB pin masks (stock-confirmed) ------------------------------------
#define PIN_BL      (1u << 0)   // PB0  — backlight
#define PIN_DC      (1u << 10)  // PB10 — data/command
#define PIN_RST     (1u << 11)  // PB11 — reset (active low)
#define PIN_CS      (1u << 12)  // PB12 — chip select (active low)
#define PIN_WR      (1u << 13)  // PB13 — write strobe (active low)

// ---- GPIOE constants (stock-confirmed) ------------------------------------
// D0-D7 live at PE7-PE14. The stock read-modify-write:
//   new_odr = (old_odr & 0x807F) | (byte << 7)
// preserves PE0-PE6 and PE15, writes the byte into PE7-PE14.
#define PE_DATA_MASK    0x7F80u     // bits 7-14
#define PE_KEEP_MASK    0x807Fu     // bits 0-6, 15
#define PE_DATA_SHIFT   7

// RD (PE15) stays high: set once in init and never touched again.
#define PIN_RD      (1u << 15)  // PE15

// ---- Low-level GPIO helpers -----------------------------------------------
static inline void dc_low(void)   { GPIOB_BRR  = PIN_DC; }
static inline void dc_high(void)  { GPIOB_BSRR = PIN_DC; }
static inline void cs_low(void)   { GPIOB_BRR  = PIN_CS; }
static inline void cs_high(void)  { GPIOB_BSRR = PIN_CS; }
static inline void wr_low(void)   { GPIOB_BRR  = PIN_WR; }
static inline void wr_high(void)  { GPIOB_BSRR = PIN_WR; }
static inline void rst_low(void)  { GPIOB_BRR  = PIN_RST; }
static inline void rst_high(void) { GPIOB_BSRR = PIN_RST; }
static inline void bl_on(void)    { GPIOB_BSRR = PIN_BL; }
static inline void bl_off(void)   { GPIOB_BRR  = PIN_BL; }

// Write byte to PE7-PE14 (read-modify-write, confirmed from stock 0x080572FE)
static inline void pe_data_byte(uint8_t b)
{
    uint32_t odr = GPIOE_ODR;
    odr = (odr & PE_KEEP_MASK) | ((uint32_t)b << PE_DATA_SHIFT);
    GPIOE_ODR = odr;
}

// Send one command byte (DC low, CS low, data, WR strobe, CS high)
// Matches stock lcd_write_command at 0x0805731C.
static void lcd_cmd(uint8_t c)
{
    dc_low();
    cs_low();
    pe_data_byte(c);
    wr_low();
    wr_high();
    cs_high();
}

// Send one data byte (DC high, CS low, data, WR strobe, CS high)
// Matches stock lcd_write_data at 0x080573A0.
static void lcd_data(uint8_t d)
{
    dc_high();
    cs_low();
    pe_data_byte(d);
    wr_low();
    wr_high();
    cs_high();
}

// Send a 16-bit pixel (high byte first, confirmed COLMOD=0x55 RGB565)
static inline void lcd_pixel(uint16_t px)
{
    lcd_data((uint8_t)(px >> 8));
    lcd_data((uint8_t)(px & 0xFFu));
}

// ---- GPIO / clock init ----------------------------------------------------
static void gpio_init(void)
{
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);
    *apb2enr |= RCC_APB2ENR_IOPBEN | RCC_APB2ENR_IOPEEN;

    volatile uint32_t *b_crl = (volatile uint32_t *)(GD32_GPIO_B + GPIO_CRL);
    volatile uint32_t *b_crh = (volatile uint32_t *)(GD32_GPIO_B + GPIO_CRH);
    volatile uint32_t *e_crh = (volatile uint32_t *)(GD32_GPIO_E + GPIO_CRH);

    // Helper: set one pin to push-pull output 50 MHz (nibble 0x3)
    #define OUT_PP_50(word, pin_in_word)                                    \
        (word) = ((word) & ~(0xFu << ((pin_in_word) * 4))) |               \
                 (0x3u << ((pin_in_word) * 4))

    // PB0 (BL), PB10 (DC), PB11 (RST), PB12 (CS), PB13 (WR) — output PP
    OUT_PP_50(*b_crl, 0);           // PB0
    OUT_PP_50(*b_crh, 2);           // PB10
    OUT_PP_50(*b_crh, 3);           // PB11
    OUT_PP_50(*b_crh, 4);           // PB12
    OUT_PP_50(*b_crh, 5);           // PB13

    // PE7 (D0) is in CRL (pins 0-7); PE8-PE14 (D1-D7) and PE15 (RD) are in CRH.
    volatile uint32_t *e_crl = (volatile uint32_t *)(GD32_GPIO_E + GPIO_CRL);
    OUT_PP_50(*e_crl, 7);           // PE7  — D0
    for (int i = 0; i <= 6; i++) {  // PE8-PE14 — D1-D7
        OUT_PP_50(*e_crh, i);
    }
    OUT_PP_50(*e_crh, 7);           // PE15 — RD (held high, no readback)

    #undef OUT_PP_50

    // Initial pin states: everything idle (CS/WR/RST/DC/RD high, BL off)
    GPIOB_BSRR = PIN_DC | PIN_RST | PIN_CS | PIN_WR;
    bl_off();
    GPIOE_BSRR = PIN_RD;
}

// ---- Stock init sequence (extracted from 0x08031822) ----------------------
// Verbatim command/data pairs as disassembled from stock binary.
// MADCTL=0xE8 and COLMOD=0x55 preserved exactly as in stock.
static void lcd_init_seq(void)
{
    // Reset sequence (from stock: RST high, delay 100, RST low, delay 100,
    //   RST high, delay 500, then CMD 0x11 + delay 120)
    rst_high();
    gd32_delay_ms(100);
    rst_low();
    gd32_delay_ms(100);
    rst_high();
    gd32_delay_ms(500);

    lcd_cmd(0x11);              // SLPOUT
    gd32_delay_ms(120);

    lcd_cmd(0xB1);              // Frame rate control (normal mode)
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);

    lcd_cmd(0xB2);              // Frame rate control (idle mode)
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);

    lcd_cmd(0xB3);              // Frame rate control (partial mode)
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);

    lcd_cmd(0xB4);              // Display inversion control
    lcd_data(0x03);

    lcd_cmd(0xC0);              // Power control 1
    lcd_data(0x28); lcd_data(0x08); lcd_data(0x84);

    lcd_cmd(0xC1);              // Power control 2
    lcd_data(0xC0);

    lcd_cmd(0xC2);              // Power control 3 (normal mode)
    lcd_data(0x0C); lcd_data(0x00);

    lcd_cmd(0xC3);              // Power control 4 (idle mode)
    lcd_data(0x8C); lcd_data(0x2A);

    lcd_cmd(0xC4);              // Power control 5 (partial mode)
    lcd_data(0x8A); lcd_data(0xEE);

    lcd_cmd(0xC5);              // VCOM control
    lcd_data(0x0C);

    lcd_cmd(0x36);              // MADCTL — memory access control
    lcd_data(0xE8);             // ← stock value; do NOT change to 0x88

    lcd_cmd(0xE0);              // Positive gamma
    lcd_data(0x05); lcd_data(0x1A); lcd_data(0x0C); lcd_data(0x0E);
    lcd_data(0x3A); lcd_data(0x34); lcd_data(0x2D); lcd_data(0x2F);
    lcd_data(0x2D); lcd_data(0x2A); lcd_data(0x2F); lcd_data(0x3C);
    lcd_data(0x00); lcd_data(0x01); lcd_data(0x02); lcd_data(0x10);

    lcd_cmd(0xE1);              // Negative gamma
    lcd_data(0x04); lcd_data(0x1B); lcd_data(0x0D); lcd_data(0x0E);
    lcd_data(0x2D); lcd_data(0x29); lcd_data(0x24); lcd_data(0x29);
    lcd_data(0x28); lcd_data(0x26); lcd_data(0x31); lcd_data(0x3B);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x03); lcd_data(0x12);

    lcd_cmd(0x3A);              // COLMOD: 16-bit RGB565
    lcd_data(0x55);

    // Stock clears the window: RAMWR, CASET 0x00-0x7F, RASET 0x00-0xA0
    lcd_cmd(0x2C);              // RAMWR (begin pixel write; stock uses this to clear)

    lcd_cmd(0x2A);              // CASET (column address)
    lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data(0x80);    // end col 0x80 = 128

    lcd_cmd(0x2B);              // RASET (row address)
    lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data(0xA0);    // end row 0xA0 = 160

    // Stock: delay 200, then calls 0x08023674(0) then Display Off (0x28).
    // We skip Display Off and go straight to Display On.
    gd32_delay_ms(200);

    lcd_cmd(0x29);              // DISPON — Display On (stock: separate call at 0x08031AE2)
}

// ---- Window + pixel burst -------------------------------------------------
static void set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    lcd_cmd(0x2A);
    lcd_data(0x00); lcd_data((uint8_t)x0);
    lcd_data(0x00); lcd_data((uint8_t)(x1 - 1));

    lcd_cmd(0x2B);
    lcd_data(0x00); lcd_data((uint8_t)y0);
    lcd_data(0x00); lcd_data((uint8_t)(y1 - 1));

    lcd_cmd(0x2C);  // RAMWR
}

// ---- hal_display_t callbacks ----------------------------------------------
static bool disp_ready;

static void display_init(void)
{
    gpio_init();
    lcd_init_seq();
    bl_on();
    disp_ready = true;
}

static void display_flush(const void *fb, const uint16_t *palette,
                          uint16_t y0, uint16_t y1)
{
    if (!disp_ready || fb == NULL || palette == NULL) {
        return;
    }
    // Frame buffer: 4bpp indexed, GFX_MAX_COLS wide.
    // Two pixels per byte: high nibble = left pixel, low nibble = right pixel.
    uint32_t fbw = PANEL_W;
    uint32_t stride = (fbw + 1u) / 2u;
    const uint8_t *src = (const uint8_t *)fb + y0 * stride;

    set_window(0, y0, (uint16_t)fbw, y1);

    for (uint16_t y = y0; y < y1; y++) {
        for (uint32_t x = 0; x < fbw; x++) {
            uint8_t nib = src[x >> 1];
            uint8_t idx = (x & 1u) ? (nib & 0x0Fu) : (nib >> 4);
            lcd_pixel(palette[idx]);
        }
        src += stride;
    }
}

static void display_set_backlight(uint8_t percent)
{
    // Simple on/off; wire to TIM3 PWM later for dimming
    if (percent > 0) {
        bl_on();
    } else {
        bl_off();
    }
}

// ---- HAL export -----------------------------------------------------------
const hal_display_t djmd5_display = {
    .width         = PANEL_W,
    .height        = PANEL_H,
    .bpp           = 4,
    .inset_top     = CONFIG_DISPLAY_INSET_TOP,
    .inset_bottom  = CONFIG_DISPLAY_INSET_BOTTOM,
    .inset_left    = CONFIG_DISPLAY_INSET_LEFT,
    .inset_right   = CONFIG_DISPLAY_INSET_RIGHT,
    .init          = display_init,
    .flush_indexed = display_flush,
    .set_backlight = display_set_backlight,
};
