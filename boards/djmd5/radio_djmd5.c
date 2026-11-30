// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 radio driver: RF front-end + SCT3258 baseband.
//
// The RF front-end chip on the DJ-MD5 is not yet identified from hardware analysis.
// This file stubs the RF calls and provides the full SCT3258 integration.
// Replace the stub_rf_* calls with the actual RF driver once the part is confirmed.
//
// SCT3258 HPI wiring (see pins.h for pin assignments; GD32F303 GPIO port A for data bus,
// port A for control signals):
//   HPIDATA[7:0]  → PA[7:0]
//   HCSN          → PA8  (chip select, active LOW)
//   HRDN          → PA9  (read strobe, active LOW, Intel mode)
//   HWRN          → PA10 (write strobe, active LOW)
//   HOBIB         → PA11 (data-ready output from SCT3258, active LOW)
#include "djmd5.h"
#include "pins.h"
#include "platform.h"
#include "config.h"
#include "radio.h"
#include "hal_time.h"
#include "modem/sct3258/sct3258.h"
#include <string.h>

// ---------------------------------------------------------------------------
// SCT3258 instance (shared with board.c via extern)
// ---------------------------------------------------------------------------
sct3258_t g_sct;

static const sct3258_pins_t sct_pins = {
    .port_data     = GD32_GPIO_A,
    .port_ctrl     = GD32_GPIO_A,
    .pin_csn       = (uint8_t)(PIN_HPI_CSN   & 0xF),   // PA8
    .pin_rdn       = (uint8_t)(PIN_HPI_RDN   & 0xF),   // PA9
    .pin_wrn       = (uint8_t)(PIN_HPI_WRN   & 0xF),   // PA10
    .pin_hobib     = (uint8_t)(PIN_HPI_HOBIB & 0xF),   // PA11
    .data_lsb      = (uint8_t)(PIN_HPI_D0    & 0xF),   // PA0
    .motorola_mode = false,                             // Intel mode (PIO1=LOW at boot)
};

// ---------------------------------------------------------------------------
// State
// ---------------------------------------------------------------------------
static radio_mode_t mode      = RADIO_MODE_FM;
static uint32_t     rx_hz     = 145500000;
static uint32_t     tx_hz     = 145500000;
static radio_bw_t   rx_bw     = RADIO_BW_12K5;
static subtone_t    rx_tone;
static bool         transmitting;
static bool         asleep;
static uint8_t      last_rssi;
static bool         sct_ready;

// ---------------------------------------------------------------------------
// RF stub (replace once RF chip is identified)
// ---------------------------------------------------------------------------
static void stub_rf_rx(uint32_t hz, radio_bw_t bw)
{
    (void)hz; (void)bw;
    // TODO: program the RF VCO/PLL to hz, set filter to bw
}

static void stub_rf_tx(uint32_t hz)
{
    (void)hz;
    // TODO: switch TX, program VCO
}

static void stub_rf_idle(void)
{
    // TODO: mute RX, dekey PA
}

static void stub_rf_pa(bool on)
{
    // LNA/PA selects — placeholders; verify bank/pin from hardware
    gd32_pin_write(GD32_GPIO_C, PIN_VHF_PA & 0xF, on && (tx_hz < 300000000));
    gd32_pin_write(GD32_GPIO_C, PIN_UHF_PA & 0xF, on && (tx_hz >= 300000000));
}

static void stub_rf_lna(bool on)
{
    gd32_pin_write(GD32_GPIO_C, PIN_VHF_LNA & 0xF, on && (rx_hz < 300000000));
    gd32_pin_write(GD32_GPIO_C, PIN_UHF_LNA & 0xF, on && (rx_hz >= 300000000));
}

// ---------------------------------------------------------------------------
// SCT3258 callbacks (invoked from sct3258_poll)
// ---------------------------------------------------------------------------
static void on_voice_frame(const uint8_t *frame36, void *ctx)
{
    (void)ctx;
    // Forward AMBE+2 frame to the vocoder subsystem
    // TODO: radio_voice_rx_ambe2(frame36);
    (void)frame36;
}

static void on_event(uint8_t fid, const uint8_t *data, uint8_t dlen, void *ctx)
{
    (void)ctx; (void)data; (void)dlen;
    switch (fid) {
    case SCT_FLD_CARRIER_READY:
        sct_ready = true;
        break;
    case SCT_FLD_SQ_LEVEL:
        if (dlen >= 1) last_rssi = data[0];
        break;
    case SCT_FLD_NEW_EVENT:
        // TODO: map event codes to radio state machine
        break;
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// radio_ops_t implementation
// ---------------------------------------------------------------------------

static void djmd5_radio_init(void)
{
    // Init HPI GPIO and driver object
    sct3258_init(&g_sct, &sct_pins);
    g_sct.on_voice_frame = on_voice_frame;
    g_sct.on_event       = on_event;
    g_sct.cb_ctx         = NULL;

    // LNA / PA pins as outputs, deasserted
    gd32_pin_output(GD32_GPIO_C, PIN_VHF_LNA & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_VHF_LNA & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_UHF_LNA & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_UHF_LNA & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_VHF_PA  & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_VHF_PA  & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_UHF_PA  & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_UHF_PA  & 0xF, false);
    gd32_pin_output(GD32_GPIO_C, PIN_SPK_AMP_EN & 0xF); gd32_pin_write(GD32_GPIO_C, PIN_SPK_AMP_EN & 0xF, false);

    // SCT3258 power-on is deferred to board_power_on() after the bootloader blob is available.
    // If the blob is present at boot (boards/djmd5/sct_boot.h), call djmd5_sct_poweron() here.
#ifdef SCT3258_BOOT_BLOB_AVAILABLE
    extern const uint8_t sct3258_bootloader[SCT_BOOT_BYTES];
    sct_ready = false;
    djmd5_sct_poweron(sct3258_bootloader);
    if (g_sct.booted) {
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_MS, 1, 1);
        sct3258_set_vocoder(&g_sct, SCT_VSEL_AMBE2);
    }
#endif
}

static void djmd5_radio_set_rx(uint32_t hz, radio_bw_t bw, subtone_t tone)
{
    rx_hz   = hz;
    rx_bw   = bw;
    rx_tone = tone;
    if (!asleep) {
        stub_rf_rx(hz, bw);
        stub_rf_lna(true);
    }
}

static void djmd5_radio_set_tx(uint32_t hz, radio_bw_t bw, subtone_t tone)
{
    tx_hz = hz;
    (void)bw; (void)tone;
}

static void djmd5_radio_key_up(void)
{
    if (transmitting) return;
    transmitting = true;
    stub_rf_lna(false);
    stub_rf_tx(tx_hz);
    stub_rf_pa(true);
    if (mode == RADIO_MODE_DMR && g_sct.booted)
        sct3258_call_start(&g_sct, true);
}

static void djmd5_radio_key_down(void)
{
    if (!transmitting) return;
    if (mode == RADIO_MODE_DMR && g_sct.booted)
        sct3258_call_stop(&g_sct);
    stub_rf_pa(false);
    stub_rf_idle();
    stub_rf_rx(rx_hz, rx_bw);
    stub_rf_lna(true);
    transmitting = false;
}

static void djmd5_radio_set_mode(radio_mode_t m)
{
    mode = m;
    if (!g_sct.booted) return;
    if (m == RADIO_MODE_DMR) {
        sct3258_set_vocoder(&g_sct, SCT_VSEL_AMBE2);
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_MS, 1, 1);
    } else {
        sct3258_set_vocoder(&g_sct, SCT_VSEL_ANALOG);
        sct3258_set_work_mode(&g_sct, SCT_WMODE_ANALOG, 0, 0);
    }
}

static void djmd5_radio_rx_sleep(bool sleep)
{
    asleep = sleep;
    if (sleep) {
        stub_rf_lna(false);
        stub_rf_idle();
    } else {
        stub_rf_rx(rx_hz, rx_bw);
        stub_rf_lna(true);
    }
}

static uint16_t djmd5_radio_rssi(void)
{
    if (g_sct.booted) {
        uint8_t r = 0;
        sct3258_read_rssi(&g_sct, &r);
        last_rssi = r;
    }
    // Map 0-255 SCT3258 RSSI to the platform's 0-65535 scale (linear approximation)
    return (uint16_t)last_rssi << 8;
}

static void djmd5_radio_poll(void)
{
    if (g_sct.booted)
        sct3258_poll(&g_sct);
}

const radio_ops_t djmd5_radio = {
    .init      = djmd5_radio_init,
    .set_rx    = djmd5_radio_set_rx,
    .set_tx    = djmd5_radio_set_tx,
    .key_up    = djmd5_radio_key_up,
    .key_down  = djmd5_radio_key_down,
    .set_mode  = djmd5_radio_set_mode,
    .rx_sleep  = djmd5_radio_rx_sleep,
    .rssi      = djmd5_radio_rssi,
    .poll      = djmd5_radio_poll,
};
