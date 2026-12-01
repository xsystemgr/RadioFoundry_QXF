// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// SCT3258 DMR/DPMR baseband driver — HPI transport + CT3258 Packet Interface.
//
// Clean-room implementation: derived solely from the SCT3258 datasheet v2.0 (HPI §9, Boot §10)
// and the CT3258 Packet Interface document §1-§2.  No factory firmware, disassembly or vendor SDK.
//
// HPI (8-bit asynchronous parallel, Intel mode — the default; Motorola optional):
//   Write: assert CSN, assert WRN, put byte on D[7:0], deassert WRN, deassert CSN.
//   Read:  assert CSN, assert RDN, sample D[7:0], deassert RDN, deassert CSN.
//   The SCT3258 packs each 16-bit word MSB-first into two 8-bit transfers;
//   transfer lengths must be even (datasheet §9.3).
//   HOBIB (output from SCT3258) is LOW when the chip has data ready for the MCU.
//
// Packet framing (CT3258 §1):
//   START[3] = {0x84, 0xA9, 0x61}
//   LENGTH[2] = total bytes after START+LENGTH (TYPE + fields [+ parity])  (MS byte first)
//   TYPE[1]   = {AMBE_bypass[7], Codec_bypass[6], R/W[5], Near/Far[4], Ptype[3:0]}
//   FIELDS[]  = one or more {ID[1], LEN[1], DATA[LEN]}
//   PARITY[2] = optional {0x2F, XOR of all bytes from TYPE through last field data}
#include "sct3258.h"
#include "platform.h"   // gd32_pin_write / gd32_pin_read / gd32_pin_output etc.
#include <string.h>

// ---------------------------------------------------------------------------
// Internal helpers — GPIO
// ---------------------------------------------------------------------------

static inline void csn_low(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_csn, false);
}
static inline void csn_high(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_csn, true);
}
static inline void rdn_low(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_rdn, false);
}
static inline void rdn_high(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_rdn, true);
}
static inline void wrn_low(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_wrn, false);
}
static inline void wrn_high(const sct3258_t *s)
{
    gd32_pin_write(s->pins->port_ctrl, s->pins->pin_wrn, true);
}

// Set D[7:0] to output (write cycle) or input (read cycle).
// The 8 data pins share a contiguous block starting at data_lsb.
static void data_dir_out(const sct3258_t *s)
{
    for (unsigned i = 0; i < 8; i++)
        gd32_pin_output(s->pins->port_data, s->pins->data_lsb + i);
}
static void data_dir_in(const sct3258_t *s)
{
    for (unsigned i = 0; i < 8; i++)
        gd32_pin_input_float(s->pins->port_data, s->pins->data_lsb + i);
}

// Drive the data bus with a byte (data pins must already be outputs).
static void data_put(const sct3258_t *s, uint8_t b)
{
    uint8_t lsb = s->pins->data_lsb;
    uint32_t port = s->pins->port_data;
    uint16_t set_bits = 0, clr_bits = 0;
    for (unsigned i = 0; i < 8; i++) {
        if (b & (1u << i)) set_bits |= (1u << (lsb + i));
        else                clr_bits |= (1u << (lsb + i));
    }
    gd32_port_write(port, set_bits, clr_bits);
}

// Read a byte from the data bus (data pins must already be inputs).
static uint8_t data_get(const sct3258_t *s)
{
    uint8_t lsb = s->pins->data_lsb;
    uint16_t raw = gd32_port_read(s->pins->port_data);
    uint8_t b = 0;
    for (unsigned i = 0; i < 8; i++) {
        if (raw & (1u << (lsb + i))) b |= (1u << i);
    }
    return b;
}

// ---------------------------------------------------------------------------
// Low-level HPI byte transfers (Intel mode; Motorola TODO if needed)
// ---------------------------------------------------------------------------

void sct3258_hpi_write_byte(const sct3258_t *s, uint8_t b)
{
    data_dir_out(s);
    data_put(s, b);
    csn_low(s);
    wrn_low(s);
    // Setup time: 10 ns min at 3.3 V (datasheet §12); a couple of NOP cycles at 120 MHz > 10 ns
    __asm volatile ("nop\nnop\nnop\nnop" ::: "memory");
    wrn_high(s);
    csn_high(s);
}

uint8_t sct3258_hpi_read_byte(const sct3258_t *s)
{
    data_dir_in(s);
    csn_low(s);
    rdn_low(s);
    __asm volatile ("nop\nnop\nnop\nnop" ::: "memory");
    uint8_t b = data_get(s);
    rdn_high(s);
    csn_high(s);
    return b;
}

// Write a 16-bit word MSB-first (HPI always transfers in pairs, §9.3)
static void hpi_write_word(const sct3258_t *s, uint16_t w)
{
    sct3258_hpi_write_byte(s, (uint8_t)(w >> 8));
    sct3258_hpi_write_byte(s, (uint8_t)(w & 0xFF));
}

// Read a 16-bit word MSB-first (not yet called; kept for the upcoming rx path)
static uint16_t __attribute__((unused)) hpi_read_word(const sct3258_t *s)
{
    uint8_t hi = sct3258_hpi_read_byte(s);
    uint8_t lo = sct3258_hpi_read_byte(s);
    return ((uint16_t)hi << 8) | lo;
}

// HOBIB = LOW means the SCT3258 has data ready.
static inline bool hobib_has_data(const sct3258_t *s)
{
    return !gd32_pin_read(s->pins->port_ctrl, s->pins->pin_hobib);
}

// ---------------------------------------------------------------------------
// Packet builder and sender
// ---------------------------------------------------------------------------

// Maximum packet buffer size: 3 (START) + 2 (LENGTH) + 1 (TYPE) + N (fields) + 2 (parity)
#define PKT_MAX 128u

typedef struct {
    uint8_t buf[PKT_MAX];
    uint16_t len;
} pkt_t;

static void pkt_init(pkt_t *p, uint8_t type_byte)
{
    p->buf[0] = SCT_START_0;
    p->buf[1] = SCT_START_1;
    p->buf[2] = SCT_START_2;
    // LENGTH placeholder (bytes 3-4), filled in pkt_send
    p->buf[3] = 0;
    p->buf[4] = 0;
    // TYPE
    p->buf[5] = type_byte;
    p->len = 6;
}

// Append a field {ID, LEN, DATA[LEN]}
static bool pkt_add_field(pkt_t *p, uint8_t id, const uint8_t *data, uint8_t dlen)
{
    if ((uint16_t)(p->len + 2u + dlen) > PKT_MAX) return false;
    p->buf[p->len++] = id;
    p->buf[p->len++] = dlen;
    if (dlen && data) {
        memcpy(&p->buf[p->len], data, dlen);
        p->len += dlen;
    }
    return true;
}

// Finalize (write LENGTH) and send over HPI.
// LENGTH = total bytes from TYPE through end of fields (after the 5-byte header).
static void pkt_send(sct3258_t *s, pkt_t *p)
{
    uint16_t payload_len = p->len - 5;  // bytes after START[3] + LENGTH[2]
    p->buf[3] = (uint8_t)(payload_len >> 8);
    p->buf[4] = (uint8_t)(payload_len & 0xFF);
    // Transfer length must be even (§9.3); pad if needed
    uint16_t tx = p->len;
    if (tx & 1) {
        p->buf[tx] = 0;
        tx++;
    }
    for (uint16_t i = 0; i < tx; i++)
        sct3258_hpi_write_byte(s, p->buf[i]);
}

// ---------------------------------------------------------------------------
// Incoming packet parser
// ---------------------------------------------------------------------------

// Read bytes from HPI into buf (up to max), returning count read.
// Stops when HOBIB deasserts or max is reached.
static int hpi_recv(sct3258_t *s, uint8_t *buf, int max)
{
    int n = 0;
    while (n < max && hobib_has_data(s))
        buf[n++] = sct3258_hpi_read_byte(s);
    return n;
}

// Parse one packet from buf[0..len-1]. Dispatches callbacks.
static void parse_packet(sct3258_t *s, const uint8_t *buf, int len)
{
    // Minimum: START[3] + LENGTH[2] + TYPE[1] + at least one field header[2] = 8 bytes
    if (len < 8) return;
    if (buf[0] != SCT_START_0 || buf[1] != SCT_START_1 || buf[2] != SCT_START_2) return;

    uint16_t payload_len = ((uint16_t)buf[3] << 8) | buf[4];
    // TYPE byte
    // uint8_t type = buf[5];   (available if needed)

    // Walk fields starting at offset 6 (after START[3]+LEN[2]+TYPE[1])
    int pos = 6;
    int end = 5 + (int)payload_len;
    if (end > len) end = len;

    while (pos + 1 < end) {
        uint8_t fid   = buf[pos];
        uint8_t flen  = buf[pos + 1];
        pos += 2;
        if (pos + flen > end) break;

        const uint8_t *fdata = &buf[pos];
        pos += flen;

        // Skip parity field
        if (fid == SCT_PARITY_ID) continue;

        switch (fid) {
        case SCT_FLD_CHAN_D:
            if (flen == 36 && s->on_voice_frame)
                s->on_voice_frame(fdata, s->cb_ctx);
            break;
        case SCT_FLD_NEW_EVENT:
        case SCT_FLD_CARRIER_READY:
            if (s->on_event)
                s->on_event(fid, fdata, flen, s->cb_ctx);
            break;
        case SCT_FLD_SQ_LEVEL:
            if (s->on_event)
                s->on_event(fid, fdata, flen, s->cb_ctx);
            break;
        default:
            if (s->on_event)
                s->on_event(fid, fdata, flen, s->cb_ctx);
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void sct3258_init(sct3258_t *s, const sct3258_pins_t *pins)
{
    memset(s, 0, sizeof(*s));
    s->pins = pins;

    // Configure control pins as outputs; deassert all (idle state)
    gd32_pin_output(pins->port_ctrl, pins->pin_csn);   csn_high(s);
    gd32_pin_output(pins->port_ctrl, pins->pin_rdn);   rdn_high(s);
    gd32_pin_output(pins->port_ctrl, pins->pin_wrn);   wrn_high(s);
    // HOBIB is an output from the SCT3258, so configure as input
    gd32_pin_input_float(pins->port_ctrl, pins->pin_hobib);
    // Data bus: start as inputs (tri-stated)
    data_dir_in(s);
}

bool sct3258_boot(sct3258_t *s, const uint8_t fw[SCT_BOOT_BYTES], uint32_t timeout_ms)
{
    // Phase 1: Download 1024 words (2048 bytes) of bootloader via HPI (datasheet §10.1).
    // The SCT3258 must be in reset-released state; PIO1 selects Intel/Motorola mode at boot.
    for (uint32_t i = 0; i < SCT_BOOT_BYTES; i += 2)
        hpi_write_word(s, ((uint16_t)fw[i] << 8) | fw[i + 1]);

    // Phase 2: Wait for the 8-byte boot banner (datasheet §10.2).
    // 0x84 0xA9 0x61 0x00 0x02 0x20 0x17 {0x01=run, 0x00=no-fw}
    static const uint8_t banner_prefix[7] = { 0x84, 0xA9, 0x61, 0x00, 0x02, 0x20, 0x17 };
    uint8_t recv[SCT_BOOT_BANNER_LEN];
    uint32_t remaining_ms = timeout_ms;

    // Poll HOBIB until 8 bytes arrive
    int got = 0;
    while (got < (int)SCT_BOOT_BANNER_LEN && remaining_ms) {
        if (hobib_has_data(s)) {
            recv[got++] = sct3258_hpi_read_byte(s);
        } else {
            gd32_delay_ms(1);
            remaining_ms--;
        }
    }
    if (got < (int)SCT_BOOT_BANNER_LEN) return false;
    if (memcmp(recv, banner_prefix, 7) != 0) return false;
    if (recv[7] != SCT_BOOT_ID_RUN) return false;

    s->booted = true;
    return true;
}

bool sct3258_set_work_mode(sct3258_t *s, uint8_t direction, uint8_t loop_byte, uint8_t debug_byte)
{
    // WORK_MODE (0x18) carries THREE bytes (CT3258 Packet Interface Table 1-21/1-22):
    //   [0] Work Mode byte:  bits[3:0] = direction (0=Idle, 1=RX, 2=TX, 3=Full Duplex)
    //                        bit[6]    = SCT3700 calibration loop enable
    //                        bit[7]    = two-point modulation disable
    //   [1] Loop byte:       upper nibble = Modem Loop Mode, lower nibble = Audio Loop
    //   [2] Debug Mode byte: 0=normal operation, non-zero enables test patterns (Table 1-23)
    uint8_t data[3] = { direction, loop_byte, debug_byte };
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_CTRL);
    pkt_add_field(&p, SCT_FLD_WORK_MODE, data, sizeof(data));
    pkt_send(s, &p);
    s->work_mode = direction;
    return true;
}

bool sct3258_set_process_mode(sct3258_t *s, uint8_t proc_mode)
{
    // PROCESS_MODE (0x1A) selects the protocol layer (CT3258 Packet Interface Table 1-25).
    // Must be sent after WORK_MODE during channel initialization.
    //   SCT_PMODE_LAYER2 (2)   — DMR / DPMR Layer 2  (default for DMR)
    //   SCT_PMODE_LAYER3 (3)   — Layer 3 Easy Mode
    //   SCT_PMODE_ANALOG (128) — Analog FM
    //   SCT_PMODE_AUTO   (131) — Auto detect analog or DPMR/DMR
    uint8_t data = proc_mode;
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_CTRL);
    pkt_add_field(&p, SCT_FLD_PROCESS_MODE, &data, 1);
    pkt_send(s, &p);
    return true;
}

bool sct3258_set_vocoder(sct3258_t *s, uint8_t vsel)
{
    uint8_t data = vsel;
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_CTRL);
    pkt_add_field(&p, SCT_FLD_VOCODER_SEL, &data, 1);
    pkt_send(s, &p);
    return true;
}

bool sct3258_call_start(sct3258_t *s, bool tx)
{
    // CALL_START (0x20) data byte (CT3258 Packet Interface Table 1-26):
    //   bits[7:5]  M  — Communication Mode: 000=Voice, 001=Data
    //   bits[4:3]  V  — Version: 00=DPMR standard
    //   bits[2:1]  F  — Format: 00=Group, 01=Peer-to-peer, 10=All-call
    //   bit[0]     EP — Emergency: 0=Normal, 1=Emergency
    //
    // Normal voice peer-to-peer call (non-emergency):
    //   M=000 V=00 F=01 EP=0  →  0b 000 00 01 0  =  0x02
    // RX does not change the format byte; both TX and RX use the same CALL_START value
    // so the far-end knows the call type.  The direction (RX/TX) was already set via
    // sct3258_set_work_mode().
    (void)tx;   // direction set by WORK_MODE, not CALL_START
    uint8_t data = 0x02u;   // Voice / DPMR std / Peer-to-peer / Normal
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_DMR);
    pkt_add_field(&p, SCT_FLD_CALL_START, &data, 1);
    pkt_send(s, &p);
    s->in_call = true;
    return true;
}

bool sct3258_call_stop(sct3258_t *s)
{
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_DMR);
    pkt_add_field(&p, SCT_FLD_CALL_STOP, NULL, 0);
    pkt_send(s, &p);
    s->in_call = false;
    return true;
}

bool sct3258_send_voice(sct3258_t *s, const uint8_t frame36[36])
{
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_DMR | SCT_TYPE_FAR);
    pkt_add_field(&p, SCT_FLD_CHAN_D, frame36, 36);
    pkt_send(s, &p);
    return true;
}

bool sct3258_read_rssi(sct3258_t *s, uint8_t *rssi)
{
    // Send a READ request for SQ_LEVEL
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_CTRL | SCT_TYPE_RW);    // R/W=1 means READ
    pkt_add_field(&p, SCT_FLD_SQ_LEVEL, NULL, 0);
    pkt_send(s, &p);

    // The response arrives asynchronously via HOBIB; for a blocking read, poll briefly
    uint32_t t = 5000;
    while (!hobib_has_data(s) && --t);
    if (!t) return false;

    uint8_t buf[32];
    int n = hpi_recv(s, buf, sizeof(buf));
    if (n < 8) return false;
    // Parse to find SQ_LEVEL field
    int pos = 6;
    while (pos + 1 < n) {
        uint8_t fid  = buf[pos];
        uint8_t flen = buf[pos + 1];
        pos += 2;
        if (fid == SCT_FLD_SQ_LEVEL && flen >= 1) {
            *rssi = buf[pos];
            return true;
        }
        pos += flen;
    }
    return false;
}

bool sct3258_reset(sct3258_t *s)
{
    uint8_t data = 0x01u;
    pkt_t p;
    pkt_init(&p, SCT_PTYPE_CTRL);
    pkt_add_field(&p, SCT_FLD_CHIP_RESET, &data, 1);
    pkt_send(s, &p);
    s->booted  = false;
    s->in_call = false;
    return true;
}

int sct3258_poll(sct3258_t *s)
{
    if (!hobib_has_data(s)) return 0;

    uint8_t buf[PKT_MAX];
    int n = hpi_recv(s, buf, sizeof(buf));
    if (n < 8) return 0;

    parse_packet(s, buf, n);
    return 1;
}
