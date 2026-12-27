// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// A TETRA network's air interface key in the codeplug, as the Codeplug Editor writes it (docs/spec/tetra.md "Air
// interface encryption"): a system of type 14 with the network's MCC and MNC, and a traffic key of it
#ifndef TETRA_NETKEY_H
#define TETRA_NETKEY_H

#include <stdbool.h>
#include <stdint.h>
#include "tetra_tea.h"

// The network's key into key and its cipher; TETRA_TEA_NONE without one
tetra_tea_t tetra_netkey_find(uint16_t mcc, uint16_t mnc, uint8_t key[TETRA_KEY_BYTES]);

typedef enum { TETRA_NETKEY_OK, TETRA_NETKEY_FULL, TETRA_NETKEY_FAILED } tetra_netkey_t;
// key as the network's only one, in place of any it had, with a system for the network when there is none (FULL: no
// number left for it); NULL: none, its system stays. One write, all or nothing. Not from the UI's task: it writes flash
tetra_netkey_t tetra_netkey_store(uint16_t mcc, uint16_t mnc, tetra_tea_t alg, const uint8_t *key);

#endif
