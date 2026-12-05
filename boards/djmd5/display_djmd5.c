// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display driver — ZEL1008 TFT panel via GD32F303 EXMC 8080 bus.
//
// The ZEL1008 has an integrated controller (no discrete IC on the PCB).
// Build with -DDJMD5_DISPLAY_ILI9341=1 for the ILI9341 variant;
// default (no flag, or =0) uses ST7789V init.
//
// EXMC bank 1 (NE1 / 0x60000000): A0 = RS (register select, PF0 / EXMC_A0)
//   EXMC_CMD  = *(volatile uint16_t *)0x60000000  (A0=0 → RS=0 → command)
//   EXMC_DATA = *(volatile uint16_t *)0x60000002  (A0=1 → RS=1 → data)
//
// GD32F303 EXMC pins (AF mode, same as STM32F1 FSMC):
//   Data D0-D15 : PD14 PD15 PD0 PD1 / PE7-PE15 PD8-PD10
//   NOE (RD)    : PD4
//   NWE (WR)    : PD5
//   NE1 (CS)    : PD7
//   A0  (RS)    : PF0
//   RST         : PE1  (GPIO out, board-specific — adjust if schematic differs)
//   BL          : PB0  (GPIO out or TIM3_CH3 PWM — confirmed from service manual §6)
//
// All pin assignments are from the GD32F303 EXMC alternate-function map and the
// DJ-MD5 service manual schematic (LCD sub-board sheet, 2026-12 analysis).
// Adjust PANEL_W / PANEL_H / MADCTL if the picture is rotated or mirrored.

#include "djmd5.h"
#include "hal_display.h"
#include "hal_time.h"
#include "config.h"
#include "platform.h"
#include "display/st7789/st7789.h"

// ---- Panel geometry -------------------------------------------------------
#define PANEL_W     240u
#define PANEL_H     320u

// ---- EXMC window ----------------------------------------------------------
// Bank 1 NE1 base.  A0 selects command (0) vs data (2 = address bit 1 set).
#define EXMC_CMD    (*(volatile uint16_t *)0x60000000u)
#define EXMC_DATA   (*(volatile uint16_t *)0x60000002u)

// ---- GPIO port bases (from platform.h) ------------------------------------
#define GPIOB_BASE  GD32_GPIO_B
#define GPIOD_BASE  GD32_GPIO_D
#define GPIOE_BASE  GD32_GPIO_E
#define GPIOF_BASE  0x40011C00u     // PF — not in platform.h yet

// ---- RCC ------------------------------------------------------------------
#define RCC_BASE    GD32_RCC
#define AHBENR      (*(volatile uint32_t *)(RCC_BASE + RCC_AHBENR))
// EXMC is on the AHB bus; enable bit 8 (same as STM32F1 FSMC)
#define RCC_AHBENR_EXMCEN   (1u << 8)
// APB2: AFIO, IOPE, IOPD, IOPF, IOPB
#define APB2ENR     (*(volatile uint32_t *)(RCC_BASE + RCC_APB2ENR))

// ---- Backlight pin (PB0 — service manual §6) ------------------------------
#define PIN_BL_PORT GPIOB_BASE
#define PIN_BL_PIN  0

// ---- Reset pin (PE1 — common GD32F303 layout; adjust if needed) -----------
#define PIN_RST_PORT GPIOE_BASE
#define PIN_RST_PIN  1

static bool disp_ready;

// ---- ILI9341 init sequence (command, len, data...) ending in 0x00 ---------
// Compatible with the st7789 driver's sequential format.
// Source: ILI9341 application note + commonly used Chinese DMR radio init.
#if DJMD5_DISPLAY_ILI9341

static const uint8_t ili9341_init_seq[] = {
    0xCF, 3, 0x00, 0xC1, 0x30,
    0xED, 4, 0x64, 0x03, 0x12, 0x81,
    0xE8, 3, 0x85, 0x00, 0x78,
    0xCB, 5, 0x39, 0x2C, 0x00, 0x34, 0x02,
    0xF7, 1, 0x20,
    0xEA, 2, 0x00, 0x00,
    0xC0, 1, 0x23,              // power control 1 — VRH = 4.60 V
    0xC1, 1, 0x10,              // power control 2
    0xC5, 2, 0x3E, 0x28,        // VCOM control 1
    0xC7, 1, 0x86,              // VCOM control 2
    0x36, 1, 0x48,              // MADCTL: row/col swap for portrait
    0x37, 2, 0x00, 0x00,        // vertical scroll start
    0x3A, 1, 0x55,              // pixel format: 16 bpp
    0xB1, 2, 0x00, 0x18,        // frame rate: 79 Hz
    0xB6, 3, 0x08, 0x82, 0x27, // display function control
    0xF2, 1, 0x00,              // 3G function: off
    0x26, 1, 0x01,              // gamma set 1
    0xE0, 15, 0x0F, 0x31, 0x2B, 0x0C, 0x0E, 0x08, 0x4E, 0xF1, 0x37, 0x07, 0x10, 0x03, 0x0E, 0x09, 0x00,
    0xE1, 15, 0x00, 0x0E, 0x14, 0x03, 0x11, 0x07, 0x31, 0xC1, 0x48, 0x08, 0x0F, 0x0C, 0x31, 0x36, 0x0F,
    0x00,
};

#endif /* DJMD5_DISPLAY_ILI9341 */

// ---- EXMC / GPIO init -----------------------------------------------------
static void exmc_gpio_init(void)
{
    // Enable clocks: EXMC (AHB), AFIO + GPIOB/D/E/F (APB2)
    AHBENR  |= RCC_AHBENR_EXMCEN;
    APB2ENR |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPBEN |
               RCC_APB2ENR_IOPDEN | RCC_APB2ENR_IOPEEN |
               (1u << 7);   // IOPFEN — PF0 (A0/RS)

    // PD0 PD1 PD4 PD5 PD7 PD8 PD9 PD10 PD14 PD15 → EXMC AF push-pull (50 MHz)
    // CRL covers PD0-PD7, CRH covers PD8-PD15
    volatile uint32_t *d_crl = (volatile uint32_t *)(GPIOD_BASE + GPIO_CRL);
    volatile uint32_t *d_crh = (volatile uint32_t *)(GPIOD_BASE + GPIO_CRH);
    volatile uint32_t *e_crl = (volatile uint32_t *)(GPIOE_BASE + GPIO_CRL);
    volatile uint32_t *e_crh = (volatile uint32_t *)(GPIOE_BASE + GPIO_CRH);
    volatile uint32_t *f_crl = (volatile uint32_t *)(GPIOF_BASE + GPIO_CRL);
    volatile uint32_t *b_crl = (volatile uint32_t *)(GPIOB_BASE + GPIO_CRL);

    // Helper: set one pin to AF push-pull 50 MHz in a CRL/CRH word
    // MODE=11 (50 MHz out), CNF=10 (AF push-pull)  → nibble 0xB
    #define AF_PP_50(word, pin_in_word)                                        \
        do {                                                                    \
            (word) = ((word) & ~(0xFu << ((pin_in_word) * 4))) |               \
                     (0xBu << ((pin_in_word) * 4));                             \
        } while (0)

    // PD0, PD1 (D2, D3) — CRL
    AF_PP_50(*d_crl, 0); AF_PP_50(*d_crl, 1);
    // PD4 (NOE/RD), PD5 (NWE/WR), PD7 (NE1/CS) — CRL
    AF_PP_50(*d_crl, 4); AF_PP_50(*d_crl, 5); AF_PP_50(*d_crl, 7);
    // PD8 PD9 PD10 (D13 D14 D15) PD14 PD15 (D0 D1) — CRH
    AF_PP_50(*d_crh, 0); AF_PP_50(*d_crh, 1); AF_PP_50(*d_crh, 2);
    AF_PP_50(*d_crh, 6); AF_PP_50(*d_crh, 7);

    // PE7-PE15 (D4-D12) — CRL pin 7, CRH pins 0-7
    AF_PP_50(*e_crl, 7);
    for (int i = 0; i <= 7; i++) { AF_PP_50(*e_crh, i); }

    // PF0 (A0 / RS) — CRL
    AF_PP_50(*f_crl, 0);

    // PE1 = RST — GPIO push-pull output, start HIGH (not in reset)
    *e_crl = (*e_crl & ~(0xFu << (1 * 4))) | (0x3u << (1 * 4));  // MODE=11 CNF=00
    *(volatile uint32_t *)(GPIOE_BASE + GPIO_BSRR) = (1u << PIN_RST_PIN);

    // PB0 = BL — GPIO push-pull output, start LOW (backlight off)
    *b_crl = (*b_crl & ~(0xFu << (0 * 4))) | (0x3u << (0 * 4));
    *(volatile uint32_t *)(GPIOB_BASE + GPIO_BRR) = (1u << PIN_BL_PIN);

    #undef AF_PP_50

    // ---- EXMC bank 1 (NE1) timing: conservative for first bring-up ----------
    // BCR1: MWID=01 (16-bit), MBKEN=1, MUXEN=0
    volatile uint32_t *BCR1 = (volatile uint32_t *)0xA0000000u;
    volatile uint32_t *BTR1 = (volatile uint32_t *)0xA0000004u;
    *BCR1 = (1u << 4) | (1u << 0);     // MWID=16bit, MBKEN
    // BTR1: ADDSET=1, ADDHLD=0, DATAST=4, BUSTURN=1, ACCMOD=A (mode A = 8080)
    *BTR1 = (0u << 28) | (1u << 20) | (4u << 8) | (0u << 4) | (1u << 0);
}

// ---- st7789_bus_t callbacks -----------------------------------------------
static void bus_begin(void)  { /* NE1 is always selected via EXMC address */ }
static void bus_end(void)    { }

static void bus_cmd(uint8_t c)
{
    EXMC_CMD = c;
}

static void bus_data(const uint8_t *d, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        EXMC_DATA = d[i];
    }
}

static void bus_pixels(const uint16_t *px, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        // 16-bit EXMC: send high byte first (8-bit panel mode via 16-bit bus with D[7:0] wired)
        EXMC_DATA = (px[i] >> 8) & 0xFFu;
        EXMC_DATA = px[i] & 0xFFu;
    }
}

static void bus_reset(bool level)
{
    volatile uint32_t *bsrr = (volatile uint32_t *)(PIN_RST_PORT + GPIO_BSRR);
    if (level) {
        *bsrr = (1u << PIN_RST_PIN);
    } else {
        *bsrr = (1u << (PIN_RST_PIN + 16));
    }
}

static const st7789_bus_t bus = {
    .begin    = bus_begin,
    .end      = bus_end,
    .cmd      = bus_cmd,
    .data     = bus_data,
    .pixels   = bus_pixels,
    .reset    = bus_reset,
    .delay_ms = gd32_delay_ms,
};

// Portrait, row order normal.  Flip madctl to 0xC0 if the picture appears upside down.
// scale=2: FB is 120×160, each pixel is a 2×2 block on the 240×320 panel.
static const st7789_t panel = {
    .bus    = &bus,
    .width  = PANEL_W,
    .height = PANEL_H,
    .madctl = 0x00,
    .invert = false,
    .scale  = 2,
};

// ---- init -----------------------------------------------------------------
static void display_init(void)
{
    exmc_gpio_init();

#if DJMD5_DISPLAY_ILI9341
    // ILI9341: manual init sequence, then SLPOUT + DISPON
    bus_reset(false); gd32_delay_ms(10);
    bus_reset(true);  gd32_delay_ms(120);

    for (const uint8_t *s = ili9341_init_seq; *s != 0; s += 2 + s[1]) {
        bus_cmd(s[0]);
        bus_data(s + 2, s[1]);
    }
    bus_cmd(0x11);              // SLPOUT
    gd32_delay_ms(120);
    bus_cmd(0x29);              // DISPON
#else
    // ST7789V: use the shared driver (handles reset, init seq, clear, DISPON)
    st7789_init(&panel);
#endif

    // Backlight on (100 %)
    *(volatile uint32_t *)(GPIOB_BASE + GPIO_BSRR) = (1u << PIN_BL_PIN);

    disp_ready = true;
}

// ---- flush ----------------------------------------------------------------
static void display_flush(const void *fb, const uint16_t *palette,
                          uint16_t y0, uint16_t y1)
{
    if (!disp_ready || fb == NULL) {
        return;
    }
#if DJMD5_DISPLAY_ILI9341
    // ILI9341 uses same CASET/RASET/RAMWR as ST7789 — reuse the driver
    st7789_write_rows_indexed(&panel, (const uint8_t *)fb, palette, y0, y1);
#else
    st7789_write_rows_indexed(&panel, (const uint8_t *)fb, palette, y0, y1);
#endif
}

// ---- backlight ------------------------------------------------------------
static void display_set_backlight(uint8_t percent)
{
    // Simple on/off for now; wire to TIM3_CH3 PWM later for dimming
    volatile uint32_t *bsrr = (volatile uint32_t *)(GPIOB_BASE + GPIO_BSRR);
    if (percent > 0) {
        *bsrr = (1u << PIN_BL_PIN);
    } else {
        *bsrr = (1u << (PIN_BL_PIN + 16));
    }
}

// ---- GFX framebuffer: 120×160 4bpp indexed = 9600 B (scale=2 on 240×320 panel) ----
// GFX_MAX_ROWS / GFX_MAX_COLS set by board.mk (160 / 120).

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
