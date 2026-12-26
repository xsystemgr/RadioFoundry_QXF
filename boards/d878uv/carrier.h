// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// AT-D878UVII Plus DMR: the signal level that counts as a carrier for the baseband's sync search, by band, a few dB over
// the noise floor measured with the receiver working (docs/testing/d878uv-bringup.md session 48): UHF -111 to -104 dBm
// (median to 95th percentile over three frequencies), VHF -100 to -96 dBm (-89 at worst). Below that a DMR signal
// wouldn't decode anyway; under it the baseband searched noise for sync and a scan stopped on nothing. Pure: radio_d878uv.c
// applies it, d878uvCarrierTest checks it
#ifndef D878UV_CARRIER_H
#define D878UV_CARRIER_H

#include <stdbool.h>
#include <stdint.h>

#define DMR_CARRIER_UHF_DBM	(-100)
#define DMR_CARRIER_VHF_DBM	(-88)	// over the worst VHF floor seen, -89

static inline bool dmr_carrier(bool uhf, int16_t rssi_dbm)
{
	return rssi_dbm >= (uhf ? DMR_CARRIER_UHF_DBM : DMR_CARRIER_VHF_DBM);
}

#endif
