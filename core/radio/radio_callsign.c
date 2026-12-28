// SPDX-License-Identifier: MIT
// Copyright (c) 2026 M17Forge contributors
// Copyright (c) 2026 The RadioFoundry Authors
// The digital voice modes' callsign (radio_callsign.h)
#include "config.h"
#if CONFIG_M17 || CONFIG_DSTAR || CONFIG_YSF	// the whole file
#include <string.h>
#include "radio/radio_callsign.h"
#include "settings/settings.h"
#include "hal_time.h"

// Where this is kept: settings_t.radio_name, the radio's own name, which already means "the operator's callsign, or
// empty for the codeplug's". M17Forge keeps it in a field of its own instead; a second store for one value is what
// AGENTS.md rule 4 rules out, and the fallback below is the same either way. radio_name is the longer field, so a
// name set elsewhere that is too long for a callsign is cut here rather than refused
void radio_callsign_stored(char out[RADIO_CALLSIGN_LEN + 1])
{
	const settings_t *st = settings_begin();

	memset(out, 0, RADIO_CALLSIGN_LEN + 1);
	for (size_t i = 0; i < RADIO_CALLSIGN_LEN && i < SETTINGS_NAME_LEN; i++) {
		if (st->radio_name[i] == 0) {
			break;
		}
		out[i] = st->radio_name[i];
	}
	settings_end(hal_millis());	// nothing changed: nothing to save
}

void radio_callsign(char out[CODEPLUG_NAME_LEN + 1])
{
	radio_callsign_stored(out);
	if (!out[0])
		codeplug_radio_name(out);
	for (char *p = out; *p; p++) {
		if (*p >= 'a' && *p <= 'z')
			*p = (char)(*p - 'a' + 'A');
	}
}

bool radio_callsign_set(const char *cs)
{
	char up[RADIO_CALLSIGN_LEN + 1];
	size_t n = strlen(cs);

	while (n > 0 && cs[n - 1] == ' ')
		n--;
	if (n > RADIO_CALLSIGN_LEN)
		return false;
	for (size_t i = 0; i < n; i++) {
		char c = cs[i] >= 'a' && cs[i] <= 'z' ? (char)(cs[i] - 'a' + 'A') : cs[i];

		if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '/' || c == '-'))
			return false;
		up[i] = c;
	}
	up[n] = 0;
	settings_t *st = settings_begin();

	memset(st->radio_name, 0, sizeof st->radio_name);
	memcpy(st->radio_name, up, n);
	settings_end(hal_millis());
	return true;
}
#endif
