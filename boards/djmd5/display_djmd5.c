// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 display driver — ZEL1008 TFT panel.
//
// Transport: GPIO bit-bang 8080 parallel, 8-bit data bus.
// Confirmed from stock firmware binary (DJ-MD5-COM_V1.13e) static analysis (v2):
//   D0-D7  = PE7-PE14   (write-modify via GPIOE ODR, mask 0x807F, shift 7)
//   DC     = PB10       (low=command, high=data)
//   RESET  = PB11       (active low)
//   CS     = PB12       (active low)
//   WR     = PB13       (active low, write strobe)
//   RD     = PE15       (stock clears this in general GPIO setup; held LOW)
//   BL     = PB0        (TIM1 CH1N, AF push-pull — nibble 0xB in CRL)
//
// Controller: ST7735S-compatible.
// Init sequence: verbatim from stock 0x08031822.
// MADCTL = 0x68 → MY+MV+BGR → 160 columns × 128 rows.
// 0xE8 (stock) = 180°; 0x28 (MX+MV) = 90° CW wrong; 0x68 (MY+MV) = 90° CCW = correct mount.
// COLMOD = 0x55 (16-bit RGB565, high byte first).
//
// Window (from stock full-screen fill at 0x08023682):
//   2A (column): 0x00 00 00 9F  → 0..159  (160 columns)
//   2B (row):    0x00 00 00 7F  → 0..127  (128 rows)
// This differs from the init-only window (2A..80 / 2B..A0); the flush
// always sets its own window before writing pixels.
//
// Backlight: PB0 on TIMER7 (GD32F30x base 0x40013400), CH1N (complementary channel 1).
// IMPORTANT: on GD32F30x the advanced timer at 0x40013400 is TIMER7, not TIM1.
//   TIM1 is at 0x40012C00 (APB2ENR bit 11).
//   TIMER7 is at 0x40013400 (APB2ENR bit 13).
// Stock: period=0x0FFF (4095), prescaler=3, compare at offset +0x38 ← stock CCR1N.
// CH1N is the complementary output of CH1; both share CCR1 (offset +0x34).
// Stock appears to use the shadow CCR1N register directly at +0x38 for brightness.
// Stock brightness table: 2400, 2660, 3120, 3800, 4095 (uint16, 0x080AE3CE).
// We set compare directly for bring-up; a proper PWM HAL can be added later.

#include "djmd5.h"
#include "hal_display.h"
#include "hal_time.h"
#include "config.h"
#include "platform.h"

// ---- Panel geometry (MADCTL=0x68: MY+MV — landscape, 160×128) ----------
#define PANEL_W     160u
#define PANEL_H     128u

// ---- GPIO register shortcuts -----------------------------------------------
#define GPIOB_CRL   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_CRL))
#define GPIOB_CRH   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_CRH))
#define GPIOB_BSRR  (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BSRR))
#define GPIOB_BRR   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BRR))

#define GPIOE_CRL   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_CRL))
#define GPIOE_CRH   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_CRH))
#define GPIOE_ODR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_ODR))
#define GPIOE_BSRR  (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BSRR))
#define GPIOE_BRR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR))

// ---- GPIOB pin masks -------------------------------------------------------
#define PIN_DC      (1u << 10)  // PB10 — RS/DC
#define PIN_RST     (1u << 11)  // PB11 — reset (active low)
#define PIN_CS      (1u << 12)  // PB12 — chip select (active low)
#define PIN_WR      (1u << 13)  // PB13 — write strobe (active low)
// PB0 is TIM1 CH1N (AF PP) — do not drive it as a plain GPIO output

// ---- GPIOE data bus -------------------------------------------------------
// D0-D7 on PE7-PE14. Stock read-modify-write:
//   ODR = (ODR & 0x807F) | (byte << 7)
// PE15 is left LOW (stock clears it in general GPIO setup; it is not RD).
#define PE_KEEP_MASK    0x807Fu
#define PE_DATA_SHIFT   7u

// ---- TIMER7 backlight (GD32F30x: base 0x40013400, APB2ENR bit 13) ---------
// TIMER7 is the advanced timer whose PB0 output is CH1N (complementary).
// CH1N is the inverted/complementary output of CH1; they share CCR1 at +0x34.
// Stock firmware uses register offset +0x38 (CCR1N shadow) for the compare value.
// BDTR bit 15 (MOE) must be set to enable any complementary output.
#define TIMER7_BASE     0x40013400u
#define TIMER7_CR1      (*(volatile uint16_t *)(TIMER7_BASE + 0x00u))
#define TIMER7_CR2      (*(volatile uint16_t *)(TIMER7_BASE + 0x04u))
#define TIMER7_EGR      (*(volatile uint16_t *)(TIMER7_BASE + 0x14u))
#define TIMER7_CCMR1    (*(volatile uint16_t *)(TIMER7_BASE + 0x18u))
#define TIMER7_CCER     (*(volatile uint16_t *)(TIMER7_BASE + 0x20u))
#define TIMER7_PSC      (*(volatile uint16_t *)(TIMER7_BASE + 0x28u))
#define TIMER7_ARR      (*(volatile uint16_t *)(TIMER7_BASE + 0x2Cu))
// CCR1 (+0x34) not used for backlight; CH2 uses CCR1N (+0x38) per colortest
#define TIMER7_CCR1N    (*(volatile uint16_t *)(TIMER7_BASE + 0x38u))  // brightness
#define TIMER7_BDTR     (*(volatile uint16_t *)(TIMER7_BASE + 0x44u))

#define TIMER7_PERIOD   0x0FFFu     // stock: ARR = 4095
#define TIMER7_PRESCALER 3u         // stock: PSC = 3
#define BL_FULL         4095u       // stock brightness table max

// ---- RCC clock enables -----------------------------------------------------
// APB2ENR bit 13 = TIMER7 (NOT bit 11 = TIM1; TIM1 is at 0x40012C00)
// APB2ENR bit 0  = AFIO
#define RCC_APB2ENR_TIMER7EN (1u << 13)
#define RCC_APB2ENR_AFIOEN   (1u << 0)

// ---- Low-level GPIO helpers ------------------------------------------------
static inline void dc_low(void)   { GPIOB_BRR  = PIN_DC;  }
static inline void dc_high(void)  { GPIOB_BSRR = PIN_DC;  }
static inline void cs_low(void)   { GPIOB_BRR  = PIN_CS;  }
static inline void cs_high(void)  { GPIOB_BSRR = PIN_CS;  }
static inline void wr_low(void)   { GPIOB_BRR  = PIN_WR;  }
static inline void wr_high(void)  { GPIOB_BSRR = PIN_WR;  }
static inline void rst_low(void)  { GPIOB_BRR  = PIN_RST; }
static inline void rst_high(void) { GPIOB_BSRR = PIN_RST; }

// Write byte to PE7-PE14 (read-modify-write, confirmed from stock 0x080572FE).
// Interrupts are disabled across the read-modify-write so a preempting task
// or ISR cannot corrupt PE0-PE6/PE15 (power latch, LEDs, PE15) mid-sequence.
static inline void pe_data_byte(uint8_t b)
{
    __asm volatile("cpsid i" ::: "memory");
    uint32_t odr = GPIOE_ODR;
    odr = (odr & PE_KEEP_MASK) | ((uint32_t)b << PE_DATA_SHIFT);
    GPIOE_ODR = odr;
    __asm volatile("cpsie i" ::: "memory");
}

// Send command byte (DC low)
static void lcd_cmd(uint8_t c)
{
    dc_low();
    cs_low();
    pe_data_byte(c);
    wr_low();
    wr_high();
    cs_high();
}

// Send data byte (DC high)
static void lcd_data(uint8_t d)
{
    dc_high();
    cs_low();
    pe_data_byte(d);
    wr_low();
    wr_high();
    cs_high();
}

// Send 16-bit pixel high byte first (COLMOD=0x55 RGB565)
static inline void lcd_pixel(uint16_t px)
{
    lcd_data((uint8_t)(px >> 8));
    lcd_data((uint8_t)(px & 0xFFu));
}

// ---- Helper: set one CRL/CRH nibble (pins 0-7 → CRL, 8-15 → CRH) ---------
// nibble_val = (CNF[1:0] << 2) | MODE[1:0]; e.g. 0x3 = out PP 50 MHz
static inline void pin_cfg(volatile uint32_t *reg, unsigned pin_in_word,
                            uint32_t nibble_val)
{
    *reg = (*reg & ~(0xFu << (pin_in_word * 4u))) |
           (nibble_val << (pin_in_word * 4u));
}

// ---- GPIO / clock / TIM1 init ----------------------------------------------
static void gpio_init(void)
{
    volatile uint32_t *apb2enr = (volatile uint32_t *)(GD32_RCC + RCC_APB2ENR);

    // Enable clocks: AFIO, GPIOB, GPIOE, TIMER7
    // TIMER7 is at 0x40013400 → APB2ENR bit 13 (not bit 11, which is TIM1)
    *apb2enr |= RCC_APB2ENR_AFIOEN | RCC_APB2ENR_IOPBEN |
                RCC_APB2ENR_IOPEEN | RCC_APB2ENR_TIMER7EN;

    // PB0 — TIMER7 CH2N (complementary), AF push-pull 50 MHz.
    // GD32F30x CRL format: bits[1:0]=MODE=11 (50 MHz), bits[3:2]=CNF=10 (AF PP) → nibble 0xB
    pin_cfg(&GPIOB_CRL, 0u, 0xBu);     // PB0 AF PP 50 MHz — TIMER7 CH2N

    // PB10 (DC), PB11 (RST), PB12 (CS), PB13 (WR) — output PP 50 MHz (0x3)
    pin_cfg(&GPIOB_CRH, 2u, 0x3u);     // PB10
    pin_cfg(&GPIOB_CRH, 3u, 0x3u);     // PB11
    pin_cfg(&GPIOB_CRH, 4u, 0x3u);     // PB12
    pin_cfg(&GPIOB_CRH, 5u, 0x3u);     // PB13

    // PE7 (D0) — output PP 50 MHz; in CRL (pins 0-7)
    pin_cfg(&GPIOE_CRL, 7u, 0x3u);

    // PE8-PE14 (D1-D7) — output PP 50 MHz; in CRH (pins 8-15)
    for (unsigned i = 0u; i <= 6u; i++) {
        pin_cfg(&GPIOE_CRH, i, 0x3u);
    }

    // PE15 — stock clears this in general GPIO setup (0x0805729C).
    // Actively drive it low now, in case the reset-state default isn't 0.
    // Role unconfirmed (possibly RD or a panel enable); stock held it low, so do we.
    GPIOE_BRR = (1u << 15);

    // Initial control pin states: DC/RST/CS/WR all high (idle); data bus 0
    GPIOB_BSRR = PIN_DC | PIN_RST | PIN_CS | PIN_WR;
    GPIOE_ODR  = (GPIOE_ODR & PE_KEEP_MASK);   // data pins 0, PE15 already cleared
}

// Set up TIMER7 for PWM on PB0.
// TIMER7 base = 0x40013400 on GD32F30x (confirmed from stock binary address).
// APB2ENR bit 13 enables TIMER7.
//
// IMPORTANT: The working colortest uses CH2 of TIMER7, NOT CH1N.
// The colortest register sequence (confirmed working on hardware):
//   CCMR1 upper byte = 0x78 → CH2 PWM mode 1 + preload  (OC2M=110, OC2PE=1)
//   CCER bits[6:4]   = 0x7  → CC2NE(bit6) + CC2NP(bit5) + CC2E(bit4) for CH2
//   CR2 bit 11       = 1    → OIS2N = 1 (idle state for CH2 complementary)
//   BDTR bit 15      = 1    → MOE (main output enable, required for adv. timer)
//   CCR1N (+0x38) is the compare register used by colortest for brightness.
//
// CH2 / CC2NE on PB0: GD32F303 alternate function mapping for TIMER7 CH2N is PB0.
// This matches the colortest behavior and overrides the earlier CH1N assumption.
static void timer7_pwm_init(void)
{
    // Reset TIMER7 to clear any bootloader state
    volatile uint32_t *apb2rst = (volatile uint32_t *)(GD32_RCC + 0x0Cu);
    *apb2rst |=  (1u << 13);
    *apb2rst &= ~(1u << 13);

    TIMER7_PSC  = (uint16_t)TIMER7_PRESCALER;
    TIMER7_ARR  = (uint16_t)TIMER7_PERIOD;
    TIMER7_CCR1N = 0u;      // brightness = 0 (backlight off initially)

    // CCMR1 +0x18: upper byte 0x78 → CH2 PWM mode 1 (OC2M=110) + preload (OC2PE=1)
    // Lower byte (CH1) left as-is (CH1 not used for backlight).
    uint16_t ccmr = TIMER7_CCMR1;
    TIMER7_CCMR1 = (uint16_t)((ccmr & 0x00FFu) | 0x7800u);

    // CCER +0x20: bits[6:4] = 0x7 → CC2NE(6) + CC2NP(5) + CC2E(4) for CH2 output
    uint16_t ccer = TIMER7_CCER;
    TIMER7_CCER  = (uint16_t)((ccer & 0xFF0Fu) | 0x0070u);

    // CR2 +0x04: bit 11 = OIS2N = 1 (idle state for CH2 complementary output)
    uint16_t cr2 = TIMER7_CR2;
    TIMER7_CR2   = (uint16_t)((cr2 & 0xF4FFu) | 0x0800u);

    // BDTR +0x44: MOE (bit 15) = 1 — main output enable; required for adv. timer outputs
    uint16_t bdtr = TIMER7_BDTR;
    TIMER7_BDTR  = (uint16_t)(bdtr | 0x8000u);

    // UG: generate update event to latch PSC/ARR into shadow registers
    TIMER7_EGR   = 0x0001u;

    // Start timer: CEN(0) + ARPE(7) → 0x0081
    TIMER7_CR1   = (uint16_t)(TIMER7_CR1 | 0x0081u);
}

// Set backlight brightness (0 = off, 4095 = max).
// Colortest confirmed: write only CCR1N (+0x38); CCR1 (+0x34) is not used.
static void bl_set(uint16_t level)
{
    TIMER7_CCR1N = level;
}

// ---- Stock init sequence (extracted verbatim from 0x08031822) --------------
static void lcd_init_seq(void)
{
    // Reset sequence: high 100 ms, low 100 ms, high 500 ms
    rst_high();
    gd32_delay_ms(100);
    rst_low();
    gd32_delay_ms(100);
    rst_high();
    gd32_delay_ms(500);

    lcd_cmd(0x11);              // SLPOUT
    gd32_delay_ms(120);

    lcd_cmd(0xB1);              // Frame rate (normal mode)
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);

    lcd_cmd(0xB2);              // Frame rate (idle mode)
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);

    lcd_cmd(0xB3);              // Frame rate (partial mode)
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

    lcd_cmd(0x36);              // MADCTL
    lcd_data(0xE8);             // MX+MY+MV+BGR — stock MADCTL (v12)
                                // Stock firmware + colortest both use 0xE8.
                                // v5 showed 180° → framebuffer y-order was wrong; fixed by
                                // flushing rows bottom→top in display_flush.
                                // 0x68 (MY+MV+BGR) = portrait/vertical
                                // 0xA8 (MV+BGR) = next candidate

    lcd_cmd(0xE0);              // Positive gamma (16 bytes)
    lcd_data(0x05); lcd_data(0x1A); lcd_data(0x0C); lcd_data(0x0E);
    lcd_data(0x3A); lcd_data(0x34); lcd_data(0x2D); lcd_data(0x2F);
    lcd_data(0x2D); lcd_data(0x2A); lcd_data(0x2F); lcd_data(0x3C);
    lcd_data(0x00); lcd_data(0x01); lcd_data(0x02); lcd_data(0x10);

    lcd_cmd(0xE1);              // Negative gamma (16 bytes)
    lcd_data(0x04); lcd_data(0x1B); lcd_data(0x0D); lcd_data(0x0E);
    lcd_data(0x2D); lcd_data(0x29); lcd_data(0x24); lcd_data(0x29);
    lcd_data(0x28); lcd_data(0x26); lcd_data(0x31); lcd_data(0x3B);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x03); lcd_data(0x12);

    lcd_cmd(0x3A);              // COLMOD: 16-bit RGB565
    lcd_data(0x55);

    lcd_cmd(0x2C);              // RAMWR (init; stock uses it to begin clear)

    // Init-only window (stock init table values, before full-screen redraw)
    lcd_cmd(0x2A); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x80);
    lcd_cmd(0x2B); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0xA0);

    gd32_delay_ms(200);

    lcd_cmd(0x29);              // DISPON
}

// ---- Pixel window for framebuffer flush ------------------------------------
// Window addresses for 0xE8 MADCTL are set directly in display_flush using
// reversed panel-row mapping. set_window kept for lcd_fill_black only.
static void set_window_raw(uint8_t ca0, uint8_t ca1, uint8_t ra0, uint8_t ra1)
{
    lcd_cmd(0x2A);
    lcd_data(0x00); lcd_data(ca0); lcd_data(0x00); lcd_data(ca1);
    lcd_cmd(0x2B);
    lcd_data(0x00); lcd_data(ra0); lcd_data(0x00); lcd_data(ra1);
    lcd_cmd(0x2C);  // RAMWR
}

// ---- hal_display_t callbacks -----------------------------------------------
static bool disp_ready;

// Fill the full panel with one RGB565 color (used to blank before first frame).
static void lcd_fill_black(void)
{
    // Full-screen window (stock values): columns 0..159, rows 0..127
    set_window_raw(0x00u, 0x9Fu, 0x00u, 0x7Fu);
    for (uint32_t i = 0u; i < (uint32_t)(PANEL_W * PANEL_H); i++) {
        lcd_data(0x00);
        lcd_data(0x00);
    }
}

static void display_init(void)
{
    gpio_init();
    timer7_pwm_init();
    lcd_init_seq();
    lcd_fill_black();   // clear RAM garbage before first frame
    bl_set(BL_FULL);    // backlight on after screen is clean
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
    uint32_t fbw    = PANEL_W;
    uint32_t stride = (fbw + 1u) / 2u;
    const uint8_t *src = (const uint8_t *)fb + (uint32_t)y0 * stride;

    // MADCTL=0xE8 (MX+MY+MV+BGR, stock value): with MV the display column
    // address maps to the panel's physical row, and MY+MX mirror both axes.
    // The GFX engine delivers fb row 0 = top of screen. With 0xE8 the panel
    // scans bottom-right→top-left, so fb row 0 must be sent last (highest
    // panel address). Achieve this by opening the window to the FULL panel
    // and sending bands from the bottom: map fb y0 → panel row (H-1-y0).
    uint16_t H = PANEL_H;
    // Reversed window: panel rows (H-1-y0) down to (H-y1), i.e. high→low.
    // set_window uses inclusive [x0,x1) so pass end first as x0 trick won't
    // work here — use raw CASET/RASET instead.
    uint8_t pr0 = (uint8_t)(H - y1);       // panel row for fb row (y1-1) → smallest
    uint8_t pr1 = (uint8_t)(H - 1u - y0);  // panel row for fb row y0     → largest
    lcd_cmd(0x2A);
    lcd_data(0x00); lcd_data(0x00);
    lcd_data(0x00); lcd_data((uint8_t)(PANEL_W - 1u));
    lcd_cmd(0x2B);
    lcd_data(0x00); lcd_data(pr0);
    lcd_data(0x00); lcd_data(pr1);
    lcd_cmd(0x2C);  // RAMWR

    // Send fb rows bottom→top (y1-1 first) so they land at increasing panel addresses.
    src += (uint32_t)(y1 - y0 - 1u) * stride;
    for (uint16_t y = y0; y < y1; y++) {
        for (uint32_t x = 0u; x < fbw; x++) {
            uint8_t nib = src[x >> 1u];
            uint8_t idx = (x & 1u) ? (nib & 0x0Fu) : (nib >> 4u);
            lcd_pixel(palette[idx]);
        }
        src -= stride;
    }
}

static void display_set_backlight(uint8_t percent)
{
    uint16_t level = (uint16_t)(((uint32_t)percent * BL_FULL) / 100u);
    bl_set(level);
}

// ---- HAL export ------------------------------------------------------------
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
