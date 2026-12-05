// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
//
// DJ-MD5 standalone LCD color test — bare-metal, no RTOS, no SCT3258, no RF.
//
// Purpose: verify display transport and backlight independently of the full firmware.
// The test cycles through red, green, blue, and white full-screen fills with
// backlight at maximum. If the panel lights up and shows colors, the display
// subsystem (GPIO bit-bang, ST7735S init, TIMER7 PWM) is confirmed working.
//
// Build:
//   make BOARD=djmd5 DJMD5_COLORTEST=1 BUILD=build/djmd5-colortest
//
// The resulting binary replaces the normal application; flash it over USB and
// cycle power. No debug link or serial output is needed — the panel is the probe.
//
// Pin summary (all from stock binary analysis v2):
//   D0-D7  = PE7-PE14   (8-bit data bus, write-modify via ODR, mask 0x807F, shift 7)
//   DC     = PB10       (low=command, high=data)
//   RESET  = PB11       (active low)
//   CS     = PB12       (active low)
//   WR     = PB13       (active low, write strobe)
//   PE15   = held LOW   (stock clears; role unconfirmed)
//   BL     = PB0        (TIMER7 CH1N, AF PP, nibble 0xB in CRL)
//
// TIMER7 (0x40013400) APB2ENR bit 13 — NOT TIM1 (0x40012C00) bit 11.

#ifdef DJMD5_COLORTEST

#include "platform.h"
#include "hal_time.h"

// ---- Panel geometry ---------------------------------------------------------
#define PANEL_W     160u
#define PANEL_H     128u

// ---- RCC register (APB2ENR only) -------------------------------------------
#define RCC_APB2ENR_ADDR    (GD32_RCC + RCC_APB2ENR)
#define RCC_APB2ENR_REG     (*(volatile uint32_t *)(RCC_APB2ENR_ADDR))

// APB2ENR clock enable bits
#define EN_AFIO     (1u << 0)
#define EN_GPIOB    (RCC_APB2ENR_IOPBEN)
#define EN_GPIOE    (RCC_APB2ENR_IOPEEN)
#define EN_TIMER7   (1u << 13)      // 0x40013400 = TIMER7 on GD32F30x

// ---- GPIO register shortcuts ------------------------------------------------
#define GPIOB_CRL   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_CRL))
#define GPIOB_CRH   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_CRH))
#define GPIOB_BSRR  (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BSRR))
#define GPIOB_BRR   (*(volatile uint32_t *)(GD32_GPIO_B + GPIO_BRR))

#define GPIOC_CRH   (*(volatile uint32_t *)(GD32_GPIO_C + GPIO_CRH))
#define GPIOC_BRR   (*(volatile uint32_t *)(GD32_GPIO_C + GPIO_BRR))
#define GPIOC_BSRR  (*(volatile uint32_t *)(GD32_GPIO_C + GPIO_BSRR))

#define GPIOD_CRL   (*(volatile uint32_t *)(GD32_GPIO_D + GPIO_CRL))
#define GPIOD_BSRR  (*(volatile uint32_t *)(GD32_GPIO_D + GPIO_BSRR))

#define GPIOE_CRL   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_CRL))
#define GPIOE_CRH   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_CRH))
#define GPIOE_ODR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_ODR))
#define GPIOE_BRR   (*(volatile uint32_t *)(GD32_GPIO_E + GPIO_BRR))

// ---- GPIOB display pin masks ------------------------------------------------
#define PIN_DC      (1u << 10)
#define PIN_RST     (1u << 11)
#define PIN_CS      (1u << 12)
#define PIN_WR      (1u << 13)

// ---- GPIOC power + LED pins (from board.c) ----------------------------------
// Keep radio silent: PA_VHF=PC8, PA_UHF=PC9, SPK_AMP=PC10 — deassert all.
// LED_GREEN=PC11, LED_RED=PC12.
#define PIN_VHF_PA      (1u << 8)
#define PIN_UHF_PA      (1u << 9)
#define PIN_SPK_AMP_EN  (1u << 10)
#define PIN_LED_GREEN   (1u << 11)
#define PIN_LED_RED     (1u << 12)

// ---- GPIOD power latch (PD0 — board stays on while held high) ---------------
#define PIN_POWER_LATCH (1u << 0)

// ---- Data bus ---------------------------------------------------------------
#define PE_KEEP_MASK    0x807Fu
#define PE_DATA_SHIFT   7u

// ---- TIMER7 registers (backlight PWM) ----------------------------------------
#define T7_BASE     0x40013400u
#define T7_CR1      (*(volatile uint16_t *)(T7_BASE + 0x00u))
#define T7_CR2      (*(volatile uint16_t *)(T7_BASE + 0x04u))
#define T7_CCMR1    (*(volatile uint16_t *)(T7_BASE + 0x18u))
#define T7_CCER     (*(volatile uint16_t *)(T7_BASE + 0x20u))
#define T7_PSC      (*(volatile uint16_t *)(T7_BASE + 0x28u))
#define T7_ARR      (*(volatile uint16_t *)(T7_BASE + 0x2Cu))
#define T7_CCR1     (*(volatile uint16_t *)(T7_BASE + 0x34u))
#define T7_CCR1N    (*(volatile uint16_t *)(T7_BASE + 0x38u))
#define T7_BDTR     (*(volatile uint16_t *)(T7_BASE + 0x44u))
#define T7_EGR      (*(volatile uint16_t *)(T7_BASE + 0x14u))

#define BL_FULL     4095u

// ---- Helper: set one CRL/CRH nibble -----------------------------------------
static inline void pin_cfg(volatile uint32_t *reg, unsigned pin_in_word,
                            uint32_t nibble_val)
{
    *reg = (*reg & ~(0xFu << (pin_in_word * 4u))) |
           (nibble_val << (pin_in_word * 4u));
}

// ---- Low-level bus helpers --------------------------------------------------
static inline void dc_low(void)   { GPIOB_BRR  = PIN_DC;  }
static inline void dc_high(void)  { GPIOB_BSRR = PIN_DC;  }
static inline void cs_low(void)   { GPIOB_BRR  = PIN_CS;  }
static inline void cs_high(void)  { GPIOB_BSRR = PIN_CS;  }
static inline void wr_low(void)   { GPIOB_BRR  = PIN_WR;  }
static inline void wr_high(void)  { GPIOB_BSRR = PIN_WR;  }
static inline void rst_low(void)  { GPIOB_BRR  = PIN_RST; }
static inline void rst_high(void) { GPIOB_BSRR = PIN_RST; }

static inline void pe_data(uint8_t b)
{
    uint32_t odr = GPIOE_ODR;
    odr = (odr & PE_KEEP_MASK) | ((uint32_t)b << PE_DATA_SHIFT);
    GPIOE_ODR = odr;
}

static void lcd_cmd(uint8_t c)
{
    dc_low();  cs_low();
    pe_data(c);
    wr_low();  wr_high();
    cs_high();
}

static void lcd_data(uint8_t d)
{
    dc_high(); cs_low();
    pe_data(d);
    wr_low();  wr_high();
    cs_high();
}

static void lcd_color(uint16_t px)
{
    lcd_data((uint8_t)(px >> 8));
    lcd_data((uint8_t)(px & 0xFFu));
}

// ---- Diagnostic: blink green LED N times so we know where we are -----------
// Each blink = 200 ms on + 200 ms off (pure spin, no SysTick).
// Called at checkpoints; count the flashes to find the hang point.
// Uses a simple spin loop so it works even if SysTick is broken.
static void diag_spin_ms(uint32_t ms)
{
    // Conservative: 8000 iterations ≈ 1 ms even at HSI (8 MHz).
    // At 120 MHz this overestimates by 15×, making each blink longer — that
    // is fine for visibility.  Pure spin: no SysTick dependency.
    volatile uint32_t n = ms * 8000u;
    while (n--) {}
}

static void diag_blink(unsigned count)
{
    // Long pause before the group so the observer is ready
    diag_spin_ms(500u);
    for (unsigned i = 0u; i < count; i++) {
        GPIOC_BSRR = PIN_LED_GREEN;
        diag_spin_ms(500u);   // 500 ms on  — clearly visible
        GPIOC_BRR  = PIN_LED_GREEN;
        diag_spin_ms(500u);   // 500 ms off
    }
    diag_spin_ms(1500u);  // 1.5 s dark pause between groups
}

// ---- Hardware init ----------------------------------------------------------
static void hw_init(void)
{
    volatile uint32_t *apb2 = (volatile uint32_t *)RCC_APB2ENR_ADDR;
    volatile uint32_t *apb1 = (volatile uint32_t *)(GD32_RCC + 0x1Cu); // APB1ENR
    (void)apb1; // not needed for display test

    // Enable GPIO clocks + AFIO + TIMER7
    *apb2 |= EN_AFIO | EN_GPIOB | EN_GPIOE | EN_TIMER7;

    // Also enable GPIOC (PA deassert, LEDs) and GPIOD (power latch)
    // RCC_APB2ENR bits: IOPCEN=bit4, IOPDEN=bit5
    *apb2 |= RCC_APB2ENR_IOPCEN | RCC_APB2ENR_IOPDEN;

    // --- Power latch: PD0 high so radio stays on after power key released ---
    pin_cfg(&GPIOD_CRL, 0u, 0x3u);         // PD0 out PP 50 MHz
    GPIOD_BSRR = PIN_POWER_LATCH;

    // --- RF-safe: deassert PA enables and speaker amp (all active HIGH) ----
    pin_cfg(&GPIOC_CRH, 0u, 0x3u);         // PC8  VHF PA
    pin_cfg(&GPIOC_CRH, 1u, 0x3u);         // PC9  UHF PA
    pin_cfg(&GPIOC_CRH, 2u, 0x3u);         // PC10 SPK AMP
    GPIOC_BRR = PIN_VHF_PA | PIN_UHF_PA | PIN_SPK_AMP_EN;

    // --- LEDs: configure outputs -------------------------------------------
    pin_cfg(&GPIOC_CRH, 3u, 0x3u);         // PC11 LED green
    pin_cfg(&GPIOC_CRH, 4u, 0x3u);         // PC12 LED red
    GPIOC_BRR = PIN_LED_GREEN | PIN_LED_RED;

    // CHECKPOINT 1: GPIO clocks + power latch + LEDs configured
    diag_blink(1u);

    // --- Display control pins: PB10-PB13 output PP 50 MHz ------------------
    pin_cfg(&GPIOB_CRH, 2u, 0x3u);         // PB10 DC
    pin_cfg(&GPIOB_CRH, 3u, 0x3u);         // PB11 RST
    pin_cfg(&GPIOB_CRH, 4u, 0x3u);         // PB12 CS
    pin_cfg(&GPIOB_CRH, 5u, 0x3u);         // PB13 WR

    // --- PB0: AF push-pull (nibble 0xB) for TIMER7 CH1N ----------------------
    // AF PP is required: plain GPIO PP (0x3) cannot drive the timer output.
    // Factory trace confirms nibble 0xB (input 00 | AF PP 10, speed bits 11).
    pin_cfg(&GPIOB_CRL, 0u, 0xBu);

    // --- Data bus PE7-PE14 output PP 50 MHz ---------------------------------
    pin_cfg(&GPIOE_CRL, 7u, 0x3u);         // PE7  D0
    for (unsigned i = 0u; i <= 6u; i++) {
        pin_cfg(&GPIOE_CRH, i, 0x3u);      // PE8-PE14 D1-D7
    }

    // --- PE15: actively drive low (stock clears; role unconfirmed) ----------
    GPIOE_BRR = (1u << 15);
    pin_cfg(&GPIOE_CRH, 7u, 0x3u);         // PE15 output PP 50 MHz

    // Initial states: control pins high (idle), data bus zero
    GPIOB_BSRR = PIN_DC | PIN_RST | PIN_CS | PIN_WR;
    GPIOE_ODR  = (GPIOE_ODR & PE_KEEP_MASK);

    // CHECKPOINT 2: all GPIO pins configured, control pins idle-high
    diag_blink(2u);

    // --- TIMER7 PWM init (factory-verified register sequence) ----------------
    // Peripheral reset: clears any bootloader leftovers in TIMER7 only.
    volatile uint32_t *apb2rst = (volatile uint32_t *)(GD32_RCC + 0x0Cu);
    *apb2rst |=  (1u << 13);
    *apb2rst &= ~(1u << 13);

    T7_PSC   = 3u;              // prescaler = 3 → f_timer = 120MHz/4 = 30MHz
    T7_ARR   = 4095u;           // period: gives ~7.3 kHz PWM
    T7_CCR1N = 0u;              // compare at +0x38 (factory writes only CCR1N)
    // CCMR1 +0x18: upper byte = 0x78 → CH2 PWM mode 1 + preload
    //              (factory uses CH2 of TIMER7 for CH1N complementary output)
    uint16_t ccmr = T7_CCMR1;
    T7_CCMR1 = (uint16_t)((ccmr & 0x00FFu) | 0x7800u);
    // CCER +0x20: bits[6:4] = 0x7 → CC2NE + CC2NP + CC2E
    uint16_t ccer = T7_CCER;
    T7_CCER  = (uint16_t)((ccer & 0xFF0Fu) | 0x0070u);
    // CR2 +0x04: bit 11 = 1 → OIS2N = 1 (idle state for complementary)
    uint16_t cr2 = T7_CR2;
    T7_CR2   = (uint16_t)((cr2 & 0xF4FFu) | 0x0800u);
    // BDTR +0x44: bit 15 = 1 → MOE (main output enable)
    uint16_t bdtr = T7_BDTR;
    T7_BDTR  = (uint16_t)(bdtr | 0x8000u);
    T7_EGR   = 1u;              // update event: latch prescaler + preloads
    T7_CR1   = (uint16_t)(T7_CR1 | 0x0081u); // ARPE + CEN: start

    // CHECKPOINT 3: TIMER7 started
    diag_blink(3u);
}

// ---- ST7735S init sequence (from stock 0x08031822) -------------------------
static void lcd_init(void)
{
    // CHECKPOINT 4: entering lcd_init
    diag_blink(4u);

    rst_high(); gd32_delay_ms(100);
    rst_low();  gd32_delay_ms(100);
    rst_high(); gd32_delay_ms(500);

    // CHECKPOINT 5: after RST sequence, before SLPOUT
    diag_blink(5u);

    lcd_cmd(0x11); gd32_delay_ms(120);     // SLPOUT

    lcd_cmd(0xB1); lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);
    lcd_cmd(0xB2); lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);
    lcd_cmd(0xB3);
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);
    lcd_data(0x01); lcd_data(0x01); lcd_data(0x01);
    lcd_cmd(0xB4); lcd_data(0x03);

    lcd_cmd(0xC0); lcd_data(0x28); lcd_data(0x08); lcd_data(0x84);
    lcd_cmd(0xC1); lcd_data(0xC0);
    lcd_cmd(0xC2); lcd_data(0x0C); lcd_data(0x00);
    lcd_cmd(0xC3); lcd_data(0x8C); lcd_data(0x2A);
    lcd_cmd(0xC4); lcd_data(0x8A); lcd_data(0xEE);
    lcd_cmd(0xC5); lcd_data(0x0C);

    lcd_cmd(0x36); lcd_data(0xE8);         // MADCTL: MX+MY+MV+BGR → 160×128

    lcd_cmd(0xE0);
    lcd_data(0x05); lcd_data(0x1A); lcd_data(0x0C); lcd_data(0x0E);
    lcd_data(0x3A); lcd_data(0x34); lcd_data(0x2D); lcd_data(0x2F);
    lcd_data(0x2D); lcd_data(0x2A); lcd_data(0x2F); lcd_data(0x3C);
    lcd_data(0x00); lcd_data(0x01); lcd_data(0x02); lcd_data(0x10);

    lcd_cmd(0xE1);
    lcd_data(0x04); lcd_data(0x1B); lcd_data(0x0D); lcd_data(0x0E);
    lcd_data(0x2D); lcd_data(0x29); lcd_data(0x24); lcd_data(0x29);
    lcd_data(0x28); lcd_data(0x26); lcd_data(0x31); lcd_data(0x3B);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x03); lcd_data(0x12);

    lcd_cmd(0x3A); lcd_data(0x55);         // COLMOD: 16-bit RGB565

    // Init-only window (stock init table values)
    lcd_cmd(0x2C);
    lcd_cmd(0x2A); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x80);
    lcd_cmd(0x2B); lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0xA0);

    // CHECKPOINT 6: before DISPON
    diag_blink(6u);

    gd32_delay_ms(200);
    lcd_cmd(0x29);                          // DISPON

    // CHECKPOINT 7: lcd_init complete
    diag_blink(7u);
}

// ---- Fill full screen with one RGB565 color ---------------------------------
static void fill_screen(uint16_t color)
{
    // Full-screen window: columns 0..159, rows 0..127 (from stock 0x08023682)
    lcd_cmd(0x2A);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x9Fu);
    lcd_cmd(0x2B);
    lcd_data(0x00); lcd_data(0x00); lcd_data(0x00); lcd_data(0x7Fu);
    lcd_cmd(0x2C);  // RAMWR

    for (uint32_t i = 0u; i < (uint32_t)(PANEL_W * PANEL_H); i++) {
        lcd_color(color);
    }
}

// ---- Backlight level (0..4095) ----------------------------------------------
// Factory trace writes only CCR1N (+0x38); CCR1 (+0x34) is left at zero.
// This matches the stock firmware behavior exactly.
static inline void bl_set(uint16_t level)
{
    T7_CCR1N = level;   // +0x38 only — factory-confirmed
}

// ---- Color test entry point -------------------------------------------------
// Called from main() when DJMD5_COLORTEST is defined (see lcd_colortest_main.c).
void djmd5_lcd_colortest(void)
{
    hw_init();
    lcd_init();

    // CHECKPOINT 8: backlight on
    diag_blink(8u);

    // Backlight full brightness: TIMER7 running, set compare to max
    bl_set(BL_FULL);

    // RGB565 color constants
    // Red   = 0xF800 (R=31, G=0,  B=0)
    // Green = 0x07E0 (R=0,  G=63, B=0)
    // Blue  = 0x001F (R=0,  G=0,  B=31)
    // White = 0xFFFF (R=31, G=63, B=31)
    static const uint16_t colors[] = {
        0xF800u,    // red
        0x07E0u,    // green
        0x001Fu,    // blue
        0xFFFFu,    // white
    };
    static const unsigned n_colors = sizeof(colors) / sizeof(colors[0]);

    unsigned ci = 0u;
    while (1) {
        fill_screen(colors[ci]);
        ci = (ci + 1u) % n_colors;
        gd32_delay_ms(1500);    // hold each color 1.5 s
    }
}

#endif /* DJMD5_COLORTEST */
