// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// SCT3258 DMR/DPMR baseband (Wuxi Sicomm / CML Microcircuits) driver.
//
// The SCT3258 is a QFN64 DMR/DPMR DSP with on-chip AMBE+2 vocoder, 4FSK modem, FM demodulator and
// on-chip flash for firmware.  The host MCU communicates over an 8-bit HPI (Host Port Interface)
// parallel bus using the CT3258 Packet Interface (START_BYTES 0x84 0xA9 0x61).
//
// References (clean-room: derived from datasheet only, no factory firmware or disassembly):
//   SCT3258_datasheet_v2_0: pin map, HPI electrical spec, boot protocol (§10), clock requirements
//   CT3258_Packet_Interface: packet framing (§1), field table (Table 1-5), call flows (§2)
#ifndef SCT3258_H
#define SCT3258_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

// ---------------------------------------------------------------------------
// CT3258 Packet Interface constants (§1 of the Packet Interface document)
// ---------------------------------------------------------------------------
#define SCT_START_0     0x84u
#define SCT_START_1     0xA9u
#define SCT_START_2     0x61u

// TYPE byte bit fields (§1.2)
//  [7] AMBE_bypass  — 1: bypass AMBE vocoder (use raw PCM)
//  [6] Codec_bypass — 1: bypass codec
//  [5] R/W          — 1: READ request, 0: WRITE command
//  [4] Near/Far     — 1: far-end (over-air), 0: near-end (local)
//  [3:0] Packet_type: 0=Control, 3=DPMR, 4=Program, 5=DMR
#define SCT_TYPE_RW     (1u << 5)
#define SCT_TYPE_FAR    (1u << 4)
#define SCT_PTYPE_CTRL  0x00u
#define SCT_PTYPE_DPMR  0x03u
#define SCT_PTYPE_PROG  0x04u
#define SCT_PTYPE_DMR   0x05u

// Parity field ID (optional XOR checksum)
#define SCT_PARITY_ID   0x2Fu

// ---------------------------------------------------------------------------
// Field identifiers (CT3258 Table 1-5; a subset — add as needed)
// ---------------------------------------------------------------------------
#define SCT_FLD_CHAN_D          0x01u   // 36-byte voice frame (80 ms period)
#define SCT_FLD_VOCODER_CMODE   0x02u   // vocoder codec mode
#define SCT_FLD_AFC_CONFIG      0x05u   // AFC enable/bandwidth
#define SCT_FLD_COMPANDER_CFG   0x06u   // compander on/off
#define SCT_FLD_VOCODE_TONE     0x08u   // DTMF tone encode
#define SCT_FLD_ANALOG_FEATURE  0x0Au   // analog FM feature flags
#define SCT_FLD_VOCODER_SEL     0x10u   // vocoder selection: 4=AMBE+2, 16=analog
#define SCT_FLD_VOCODER_INI     0x12u   // vocoder init
#define SCT_FLD_CHIP_RESET      0x14u   // soft-reset the SCT3258
#define SCT_FLD_CHIP_LOWPWR     0x15u   // enter/exit low-power mode
#define SCT_FLD_WORK_MODE       0x18u   // key init: sets DMR/DPMR/analog + slot + CC
#define SCT_FLD_CARRIER_READY   0x19u   // RF timing signal ready (chip→MCU)
#define SCT_FLD_NEW_EVENT       0x1Bu   // unsolicited event from chip
#define SCT_FLD_CALL_START      0x20u   // start call session
#define SCT_FLD_CALL_STOP       0x21u   // stop call session
#define SCT_FLD_ANALOG_CONFIG   0x30u   // analog FM channel config
#define SCT_FLD_Q_HW_VER        0x31u   // query hardware version
#define SCT_FLD_Q_SW_VER        0x32u   // query software version
#define SCT_FLD_SQ_LEVEL        0x6Cu   // RSSI + out-of-band energy (readable)
#define SCT_FLD_SPI_OP          0x6Du   // SPI operation (flash access)

// ---------------------------------------------------------------------------
// WORK_MODE (0x18) — Table 1-21/1-22 in the CT3258 Packet Interface document.
// The field carries THREE bytes: [work_mode_byte, loop_byte, debug_byte].
//
// Byte 0 — Work Mode byte (Table 1-22):
//   bits[3:0]  Work Mode:  0=Idle, 1=RX, 2=TX, 3=Full Duplex
//   bit[6]     SCT3700 calibration loop enable (0=normal)
//   bit[7]     Two-point modulation disable (0=enable, 1=disable)
#define SCT_WMODE_IDLE          0x00u   // Idle
#define SCT_WMODE_RX            0x01u   // RX
#define SCT_WMODE_TX            0x02u   // TX
#define SCT_WMODE_FULL_DUPLEX   0x03u   // Full duplex
// Convenience: RX with two-point modulation enabled (bit7=0, bit6=0, mode=1)
#define SCT_WMODE_DMR_RX        (SCT_WMODE_RX)
// Convenience: TX with two-point modulation enabled
#define SCT_WMODE_DMR_TX        (SCT_WMODE_TX)
// Legacy names kept for callers (map to the new defines):
#define SCT_WMODE_ANALOG        SCT_WMODE_IDLE   // analog uses idle work mode + process mode 128
#define SCT_WMODE_DMR_MS        SCT_WMODE_RX     // DMR MS starts in RX

// Byte 1 — Loop byte (Table 1-21), upper nibble = Modem Loop, lower = Audio Loop.
//   Normal operation: 0x00 (no loopback).
#define SCT_LOOP_NONE           0x00u
// Byte 2 — Debug Mode byte (Table 1-23). Normal: 0x00.
#define SCT_DBG_NONE            0x00u
#define SCT_DBG_1KHZ_SINE       0x01u   // mod port outputs 1 kHz sine
#define SCT_DBG_4FSK_FS1        0x02u   // mod port outputs 4FSK FS1 pattern
#define SCT_DBG_BER             0x05u   // BER test mode
#define SCT_DBG_1031HZ_TONE     0x09u   // TX sends 1031 Hz tone instead of mic
#define SCT_DBG_TX_SILENCE      0x0Au   // TX sends silence instead of mic
#define SCT_DBG_DMR_BER_511     0x0Bu   // DMR BER test (STD ID 511)

// ---------------------------------------------------------------------------
// PROCESS_MODE (0x1A) — Table 1-25.
// Must be sent after WORK_MODE for DMR/DPMR operation.
//   2 = Layer 2 mode (DPMR / DMR Layer 2, default)
//   3 = Layer 3 Easy Mode
// 128 = Analog mode
// 131 = Automatic detection (analog or DPMR/DMR Layer 3)
#define SCT_FLD_PROCESS_MODE    0x1Au
#define SCT_PMODE_LAYER2        0x02u   // DPMR / DMR Layer 2 (default)
#define SCT_PMODE_LAYER3        0x03u   // Layer 3 Easy Mode
#define SCT_PMODE_ANALOG        0x80u   // Analog mode (128)
#define SCT_PMODE_AUTO          0x83u   // Auto detect analog or DPMR/DMR (131)

// ---------------------------------------------------------------------------
// VOCODER_SEL values
// ---------------------------------------------------------------------------
#define SCT_VSEL_AMBE2          0x04u   // AMBE+2 (DMR voice)
#define SCT_VSEL_ANALOG         0x10u   // analog FM path

// ---------------------------------------------------------------------------
// Boot firmware: 1024 words (2048 bytes) downloaded via HPI at power-on.
// The binary is NOT stored in this repository (it contains Wuxi Sicomm IP).
// boards/djmd5/sct_boot.h must define:
//   extern const uint8_t sct3258_bootloader[2048];   // 1024 × 16-bit words, MSB first
// The board brings-up the SCT3258 by calling sct3258_boot() which downloads this blob.
// ---------------------------------------------------------------------------
#define SCT_BOOT_WORDS          1024u
#define SCT_BOOT_BYTES          (SCT_BOOT_WORDS * 2u)

// Boot-complete banner sent by the SCT3258 after firmware loads (datasheet §10.2):
// 0x84 0xA9 0x61 0x00 0x02 0x20 0x17 0x01  → running firmware
// 0x84 0xA9 0x61 0x00 0x02 0x20 0x17 0x00  → no firmware in flash
#define SCT_BOOT_BANNER_LEN     8u
#define SCT_BOOT_ID_RUN         0x01u   // last byte when firmware running
#define SCT_BOOT_ID_NOFW        0x00u   // last byte when no firmware

// ---------------------------------------------------------------------------
// HPI pin abstraction — the board fills in an sct3258_pins_t describing which
// GD32F30x port/pin is wired to each SCT3258 HPI signal.
// ---------------------------------------------------------------------------
typedef struct {
    uint32_t port_data;     // GD32 GPIO port base for HPIDATA[7:0]
    uint32_t port_ctrl;     // GD32 GPIO port base for control pins (may equal port_data)
    // Control pin numbers within port_ctrl
    uint8_t  pin_csn;       // HCSN  — chip select, active LOW
    uint8_t  pin_rdn;       // HRDN  — read strobe / data strobe (Intel: RD active-LOW)
    uint8_t  pin_wrn;       // HWRN  — write strobe / direction (Intel: WR active-LOW)
    uint8_t  pin_hobib;     // HOBIB — output from SCT3258: LOW when chip has data ready
    // Data pins 0-7 within port_data (bit index = pin index)
    uint8_t  data_lsb;      // pin number of HPIDATA[0]; bits 1-7 at data_lsb+1 … +7
    // HPI mode: false=Intel (separate HRDN/HWRN), true=Motorola (HRDN=data, HWRN=dir)
    bool     motorola_mode;
} sct3258_pins_t;

// ---------------------------------------------------------------------------
// Driver object
// ---------------------------------------------------------------------------
typedef struct {
    const sct3258_pins_t *pins;
    // Registered callbacks (NULL = not registered)
    void (*on_voice_frame)(const uint8_t *frame36, void *ctx);     // CHAN_D received
    void (*on_event)(uint8_t event_id, const uint8_t *data, uint8_t dlen, void *ctx);
    void *cb_ctx;
    // State
    bool  booted;
    bool  in_call;
    uint8_t work_mode;
} sct3258_t;

// ---------------------------------------------------------------------------
// API
// ---------------------------------------------------------------------------

// Initialise the driver object and configure the HPI GPIO pins.
// Must be called before sct3258_boot() or any packet functions.
void sct3258_init(sct3258_t *s, const sct3258_pins_t *pins);

// Download the 1024-word bootloader via HPI and wait for the boot banner.
// 'fw' must be SCT_BOOT_BYTES of bootloader data (MSB-first word pairs from the datasheet).
// Returns true when the SCT3258 responds with 0x17 0x01 (firmware running).
// Caller supplies a timeout in milliseconds; returns false on timeout or banner error.
bool sct3258_boot(sct3258_t *s, const uint8_t fw[SCT_BOOT_BYTES], uint32_t timeout_ms);

// Send a WORK_MODE packet (CT3258 field 0x18, three bytes).
//   direction : SCT_WMODE_IDLE / SCT_WMODE_RX / SCT_WMODE_TX / SCT_WMODE_FULL_DUPLEX
//   loop_byte : SCT_LOOP_NONE (0x00) in normal use; set upper/lower nibbles for loopback tests
//   debug_byte: SCT_DBG_NONE (0x00) in normal use
bool sct3258_set_work_mode(sct3258_t *s, uint8_t direction, uint8_t loop_byte, uint8_t debug_byte);

// Send a PROCESS_MODE packet (CT3258 field 0x1A).
// Call after WORK_MODE during init.  Use SCT_PMODE_* values.
//   SCT_PMODE_LAYER2  (2)   — DMR / DPMR Layer 2  (default for DMR operation)
//   SCT_PMODE_LAYER3  (3)   — Layer 3 Easy Mode
//   SCT_PMODE_ANALOG  (128) — Analog FM
//   SCT_PMODE_AUTO    (131) — Auto detect
bool sct3258_set_process_mode(sct3258_t *s, uint8_t proc_mode);

// Send a VOCODER_SEL packet.
bool sct3258_set_vocoder(sct3258_t *s, uint8_t vsel);

// Send CALL_START / CALL_STOP.
bool sct3258_call_start(sct3258_t *s, bool tx);
bool sct3258_call_stop(sct3258_t *s);

// Read RSSI (SQ_LEVEL field, 1 byte returned in *rssi).
bool sct3258_read_rssi(sct3258_t *s, uint8_t *rssi);

// Send a 36-byte voice frame (CHAN_D, far-end).
bool sct3258_send_voice(sct3258_t *s, const uint8_t frame36[36]);

// Poll for incoming packets; call from a task loop or timer ISR.
// Calls on_voice_frame / on_event callbacks as frames arrive.
// Returns the number of packets processed (0 if HOBIB is inactive).
int  sct3258_poll(sct3258_t *s);

// Soft-reset the SCT3258 (CHIP_RESET field).
bool sct3258_reset(sct3258_t *s);

// Low-level HPI byte read/write (exposed for diagnostics; not for normal use).
void sct3258_hpi_write_byte(const sct3258_t *s, uint8_t b);
uint8_t sct3258_hpi_read_byte(const sct3258_t *s);

#endif // SCT3258_H
