// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AT1846S driver's bus (at1846s_bus_t) on an rfbus_t: for a board that wires the chip to a 3-wire serial bus
// (rfbus_3w_t: enable, clock, bidirectional data; 8-bit address with bit 7 = read, then 16 bits MSB first) instead of
// I2C. A register frame on that bus can't fail, so the reads and writes always report success
#ifndef AT1846S_RFBUS_H
#define AT1846S_RFBUS_H

#include "rf/at1846s/at1846s.h"
#include "rf/rfbus/rfbus.h"

// out's ctx is bus; bus must outlive out
void at1846s_bus_from_rfbus(at1846s_bus_t *out, rfbus_t *bus);

#endif
