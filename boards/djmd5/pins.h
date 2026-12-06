// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 pin map — GD32F303 MCU + SCT3258 DMR baseband.
//
// Pin numbers are (bank × 16 + pin): A=0, B=16, C=32, D=48.
// These are PLACEHOLDER assignments based on the QFN64 SCT3258 pinout (datasheet §4) and
// typical Alinco/Chinese DMR radio layouts. Verify against the DJ-MD5 service manual or
// continuity measurements before bringing up hardware (docs/spec/hardware-djmd5.md).
#ifndef DJMD5_PINS_H
#define DJMD5_PINS_H

// --- SCT3258 HPI data bus: HPIDATA[7:0] on PA[7:0] -------------------------
#define PIN_HPI_D0      0x00    // PA0 = HPIDATA[0]
#define PIN_HPI_D1      0x01
#define PIN_HPI_D2      0x02
#define PIN_HPI_D3      0x03
#define PIN_HPI_D4      0x04
#define PIN_HPI_D5      0x05
#define PIN_HPI_D6      0x06
#define PIN_HPI_D7      0x07    // PA7 = HPIDATA[7]

// --- SCT3258 HPI control signals -------------------------------------------
#define PIN_HPI_CSN     0x08    // PA8  — HCSN,  active LOW (chip select)
#define PIN_HPI_RDN     0x09    // PA9  — HRDN,  active LOW (read strobe, Intel mode)
#define PIN_HPI_WRN     0x0A    // PA10 — HWRN,  active LOW (write strobe)
#define PIN_HPI_HOBIB   0x0B    // PA11 — HOBIB, SCT3258→MCU, LOW=data ready

// --- SCT3258 power and reset -----------------------------------------------
#define PIN_SCT_RESET   0x10    // PB0  — SCT3258 nRESET, active LOW
#define PIN_SCT_PWR     0x11    // PB1  — SCT3258 power enable, active HIGH

// --- RF transceiver (device TBD — Alinco likely uses a custom VCO/PLL combo) --
// Placeholder: HR_C5000-style 3-wire serial (CLK/DAT/CS) on SPI1
#define PIN_RF_CLK      0x1D    // PB13 — SPI1 SCK
#define PIN_RF_DAT      0x1F    // PB15 — SPI1 MOSI (bidirectional)
#define PIN_RF_CS       0x14    // PB4  — RF chip select, active LOW

// --- PA / LNA band selects (assumption; verify on hardware) ----------------
#define PIN_VHF_LNA     0x20    // PC0  — VHF LNA supply, HIGH = on
#define PIN_UHF_LNA     0x21    // PC1  — UHF LNA supply, HIGH = on
#define PIN_VHF_PA      0x22    // PC2  — VHF PA select,  HIGH = on
#define PIN_UHF_PA      0x23    // PC3  — UHF PA select,  HIGH = on

// --- Audio -----------------------------------------------------------------
#define PIN_SPK_AMP_EN  0x24    // PC4  — speaker amplifier enable, HIGH = on
#define PIN_MIC_PATH    0x25    // PC5  — mic to DMR path (1) or analog path (0)

// --- LEDs ------------------------------------------------------------------
// Red LED confirmed PE4 (stock binary 5th init call at 0x08057ec4).
// Green LED TBD — not yet located in stock binary; placeholder removed.

// --- PTT and side keys -----------------------------------------------------
#define PIN_PTT         0x2B    // PC11 — PTT, LOW = pressed
#define PIN_SK1         0x2C    // PC12 — side key 1, LOW = pressed
#define PIN_SK2         0x2D    // PC13 — side key 2, LOW = pressed

// --- Display (placeholder — DJ-MD5 likely has a small segmented or dot LCD) --
// The specific display type and pinout need verification from the service manual.
#define PIN_LCD_CS      0x30    // PD0
#define PIN_LCD_DC      0x31    // PD1
#define PIN_LCD_RST     0x32    // PD2

// --- Keypad (placeholder assignments — verify from PCB) --------------------
// UP/DOWN/GREEN/RED are assumed direct-to-GPIO; exact pins TBD from hardware.
#define PIN_KEY_UP      0x34    // PD4  — UP key, LOW = pressed
#define PIN_KEY_DOWN    0x35    // PD5  — DOWN key, LOW = pressed
#define PIN_KEY_GREEN   0x36    // PD6  — GREEN/call key, LOW = pressed
#define PIN_KEY_RED     0x37    // PD7  — RED/end key, LOW = pressed
// Keypad matrix rows/cols (if the radio uses a matrix — verify from hardware)
#define PIN_KEY_COL0    0x38    // PD8
#define PIN_KEY_COL1    0x39
#define PIN_KEY_COL2    0x3A
#define PIN_KEY_ROW0    0x3B    // PD11
#define PIN_KEY_ROW1    0x3C
#define PIN_KEY_ROW2    0x3D
#define PIN_KEY_ROW3    0x3E

// --- Power management ------------------------------------------------------
// Power latch confirmed from stock binary analysis (5th init call at 0x08057ec4):
// configures PE3|PE4|PE5 as push-pull outputs; sets PE3 HIGH (latch), PE4 LOW (red LED).
#define PIN_POWER_LATCH 0x43    // PE3  — keep the radio on (active HIGH, confirmed)
#define PIN_LED_RED     0x44    // PE4  — red LED, active HIGH (confirmed boot = LOW)
#define PIN_PE5         0x45    // PE5  — unknown (buzzer? green LED?), confirmed boot = LOW
#define PIN_POWER_KEY   0x2F    // PC15 — power key sense, LOW = pressed (placeholder)

// --- UART to optional GPS module -------------------------------------------
// The DJ-MD5 optional GPS is UART2 (USART3 in GD32F30x peripheral numbering)
#define PIN_GPS_RXD     0x2A    // PC10 — USART3 RXD (AF)
#define PIN_GPS_TXD     0x2B    // PC11 — USART3 TXD (AF) [overlaps PTT if GPS fitted — resolve at HW rev]

#endif // DJMD5_PINS_H
