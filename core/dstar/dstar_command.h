// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 M17Forge contributors
// The commands a D-STAR gateway takes from the air as URCALL: link the repeater or hotspot to a reflector's module,
// unlink it, ask what it is linked to, and echo. docs/spec/dstar.md
#ifndef DSTAR_COMMAND_H
#define DSTAR_COMMAND_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { DSTAR_CMD_NONE, DSTAR_CMD_UNLINK, DSTAR_CMD_INFO, DSTAR_CMD_ECHO, DSTAR_CMD_LINK };
enum { DSTAR_REF, DSTAR_XRF, DSTAR_DCS, DSTAR_XLX, DSTAR_REFLECTORS };

// One word: the command, and for a link the kind of reflector, its number 0-999 and its module 0-25 (A-Z)
#define DSTAR_CMD_LINK_TO(kind, number, module) \
	((uint32_t)DSTAR_CMD_LINK | (uint32_t)(kind) << 3 | (uint32_t)(number) << 8 | (uint32_t)(module) << 18)

static inline const char *dstar_reflector(uint8_t kind)
{
	static const char names[DSTAR_REFLECTORS][4] = { "REF", "XRF", "DCS", "XLX" };

	return names[kind < DSTAR_REFLECTORS ? kind : 0];
}

// The URCALL a command goes out as; false: not one, ur unchanged
static inline bool dstar_command_ur(uint32_t c, uint8_t ur[8])
{
	uint32_t command = c & 7u, kind = c >> 3 & 31u, number = c >> 8 & 1023u, module = c >> 18;

	if (command == DSTAR_CMD_NONE || command > DSTAR_CMD_LINK)
		return false;
	if (command == DSTAR_CMD_LINK) {
		if (kind >= DSTAR_REFLECTORS || number > 999u || module > 25u)
			return false;
		memcpy(ur, dstar_reflector((uint8_t)kind), 3);
		ur[3] = (uint8_t)('0' + number / 100u);
		ur[4] = (uint8_t)('0' + number / 10u % 10u);
		ur[5] = (uint8_t)('0' + number % 10u);
		ur[6] = (uint8_t)('A' + module);
		ur[7] = 'L';
		return true;
	}
	memset(ur, ' ', 7);
	ur[7] = (uint8_t)(command == DSTAR_CMD_UNLINK ? 'U' : command == DSTAR_CMD_INFO ? 'I' : 'E');
	return true;
}

#endif
