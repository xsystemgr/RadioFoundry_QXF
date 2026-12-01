// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 radio driver: RF front-end + SCT3258 baseband.
//
// The RF front-end chip on the DJ-MD5 is not yet identified from hardware analysis.
// This file stubs the RF calls and provides the full SCT3258 integration.
// Replace the stub_rf_* calls with the actual RF driver once the part is confirmed.
//
// SCT3258 HPI wiring (see pins.h for pin assignments):
//   HPIDATA[7:0]  → PA[7:0]
//   HCSN          → PA8  (chip select, active LOW)
//   HRDN          → PA9  (read strobe, active LOW, Intel mode)
//   HWRN          → PA10 (write strobe, active LOW)
//   HOBIB         → PA11 (data-ready output from SCT3258, active LOW)
#include "djmd5.h"
#include "pins.h"
#include "platform.h"
#include "config.h"
#include "hal_radio.h"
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
static uint32_t     rx_bw_val = 0;    // radio_bw_t, stored as uint32_t to avoid type pedantry
static subtone_t    rx_tone;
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

static void stub_rf_pa(bool on, uint32_t hz)
{
    gd32_pin_write(GD32_GPIO_C, PIN_VHF_PA & 0xF, on && (hz < 300000000u));
    gd32_pin_write(GD32_GPIO_C, PIN_UHF_PA & 0xF, on && (hz >= 300000000u));
}

static void stub_rf_lna(bool on, uint32_t hz)
{
    gd32_pin_write(GD32_GPIO_C, PIN_VHF_LNA & 0xF, on && (hz < 300000000u));
    gd32_pin_write(GD32_GPIO_C, PIN_UHF_LNA & 0xF, on && (hz >= 300000000u));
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
    default:
        break;
    }
}

// ---------------------------------------------------------------------------
// hal_radio_t implementation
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

    // SCT3258 power-on is deferred to board_power_on() after the bootloader blob is available
#ifdef SCT3258_BOOT_BLOB_AVAILABLE
    extern const uint8_t sct3258_bootloader[SCT_BOOT_BYTES];
    sct_ready = false;
    djmd5_sct_poweron(sct3258_bootloader);
    if (g_sct.booted) {
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_RX, SCT_LOOP_NONE, SCT_DBG_NONE);
        sct3258_set_process_mode(&g_sct, SCT_PMODE_LAYER2);
        sct3258_set_vocoder(&g_sct, SCT_VSEL_AMBE2);
    }
#endif
}

static void djmd5_radio_set_mode(radio_mode_t m)
{
    mode = m;
    if (!g_sct.booted) return;
    if (m == RADIO_MODE_DMR) {
        sct3258_set_process_mode(&g_sct, SCT_PMODE_LAYER2);
        sct3258_set_vocoder(&g_sct, SCT_VSEL_AMBE2);
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_RX, SCT_LOOP_NONE, SCT_DBG_NONE);
    } else {
        sct3258_set_process_mode(&g_sct, SCT_PMODE_ANALOG);
        sct3258_set_vocoder(&g_sct, SCT_VSEL_ANALOG);
        sct3258_set_work_mode(&g_sct, SCT_WMODE_ANALOG, SCT_LOOP_NONE, SCT_DBG_NONE);
    }
}

static bool djmd5_radio_rx(uint32_t hz, radio_bw_t bw, const subtone_t *tone)
{
    // Band check: DJ-MD5 is VHF/UHF + optional airband RX
    bool vhf = (hz >= 136000000u && hz <= 174000000u);
    bool uhf = (hz >= 400000000u && hz <= 480000000u);
#if CONFIG_AM_RX
    bool air = (hz >= 108000000u && hz < 136000000u);
#else
    bool air = false;
#endif
    if (!vhf && !uhf && !air) return false;

    rx_hz     = hz;
    rx_bw_val = (uint32_t)bw;
    if (tone) rx_tone = *tone;

    stub_rf_rx(hz, bw);
    stub_rf_lna(true, hz);

    if (g_sct.booted && mode == RADIO_MODE_DMR) {
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_RX, SCT_LOOP_NONE, SCT_DBG_NONE);
    }
    return true;
}

static bool djmd5_radio_tx(uint32_t hz, radio_bw_t bw, uint8_t power, const subtone_t *tone)
{
    bool vhf = (hz >= 136000000u && hz <= 174000000u);
    bool uhf = (hz >= 400000000u && hz <= 480000000u);
    if (!vhf && !uhf) return false;    // airband is RX-only, non-negotiable
    (void)bw; (void)power; (void)tone;

    stub_rf_lna(false, hz);
    stub_rf_tx(hz);
    stub_rf_pa(true, hz);

    if (g_sct.booted && mode == RADIO_MODE_DMR) {
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_TX, SCT_LOOP_NONE, SCT_DBG_NONE);
        sct3258_call_start(&g_sct, true);
    }
    return true;
}

static void djmd5_radio_tx_off(void)
{
    if (g_sct.booted && mode == RADIO_MODE_DMR) {
        sct3258_call_stop(&g_sct);
        sct3258_set_work_mode(&g_sct, SCT_WMODE_DMR_RX, SCT_LOOP_NONE, SCT_DBG_NONE);
    }
    stub_rf_pa(false, rx_hz);
    stub_rf_idle();
    stub_rf_rx(rx_hz, (radio_bw_t)rx_bw_val);
    stub_rf_lna(true, rx_hz);
}

static void djmd5_radio_status(radio_status_t *st)
{
    memset(st, 0, sizeof(*st));
    st->rssi_dbm = -100;    // placeholder until RF chip driver is in place
    if (g_sct.booted) {
        uint8_t r = 0;
        sct3258_read_rssi(&g_sct, &r);
        // Map 0-255 SCT3258 RSSI to dBm (approximate: -120 dBm at 0, -50 dBm at 255)
        st->rssi_dbm = (int16_t)(-120 + (int32_t)r * 70 / 255);
    }
    st->tone_ok = true;     // subtone decode TBD
}

static void djmd5_radio_audio(bool on)
{
    gd32_pin_write(GD32_GPIO_C, PIN_SPK_AMP_EN & 0xF, on);
}

const hal_radio_t djmd5_radio = {
    .init      = djmd5_radio_init,
    .set_mode  = djmd5_radio_set_mode,
    .rx        = djmd5_radio_rx,
    .tx        = djmd5_radio_tx,
    .tx_off    = djmd5_radio_tx_off,
    .status    = djmd5_radio_status,
    .audio     = djmd5_radio_audio,
};
