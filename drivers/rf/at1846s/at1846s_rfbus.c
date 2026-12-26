// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The AT1846S driver's bus on an rfbus_t (at1846s_rfbus.h)
#include "rf/at1846s/at1846s_rfbus.h"

static bool bus_write(void *ctx, uint8_t reg, uint16_t val)
{
	rfbus_write((rfbus_t *)ctx, reg, val);
	return true;
}

static bool bus_read(void *ctx, uint8_t reg, uint16_t *val)
{
	*val = rfbus_read((rfbus_t *)ctx, reg);
	return true;
}

void at1846s_bus_from_rfbus(at1846s_bus_t *out, rfbus_t *bus)
{
	out->write = bus_write;
	out->read = bus_read;
	out->delay_ms = bus->delay_ms;
	out->ctx = bus;
}
