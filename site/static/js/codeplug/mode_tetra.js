// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// TETRA networks in a codeplug: a system is one network, named by the MCC and MNC it broadcasts.
//
// This is the editor's side of the record the firmware reads (core/tetra/tetra_netkey.c): a system's identity is four
// octets, the mobile country code in the first two and the mobile network code in the next two, each big-endian, and
// the firmware compares them masked to 10 and 14 bits as the air interface carries them. Writing to the same layout is
// interoperability, not shared code: nothing here is derived from that file, which is GPL where this is MIT.
//
// What is deliberately not here: the traffic records, which hold air interface keys. The firmware stores them and this
// module could edit them, but a key is only useful for reading traffic somebody encrypted, which is unlawful in most of
// Europe and needs none of this for receiving a network that is in the clear. Adding the column is a few lines, and
// whoever adds them should mean to.
import { grow } from "./modebytes.js";

export const TETRA_SYSTYPE = 14;	// CODEPLUG_SYSTYPE_TETRA (core/codeplug/codeplug_modes.h)

const MCC_MAX = 0x3FF;		// 10 bits on the air
const MNC_MAX = 0x3FFF;		// 14 bits

export const tetraSystem = {
	id: TETRA_SYSTYPE, feature: "TETRA", idLen: 4, conventional: true, defaultTx: false,
	newFields: () => ({ mcc: 0, mnc: 0 }),
	decode: (v) => ({
		mcc: ((v?.[0] ?? 0) << 8 | (v?.[1] ?? 0)) & MCC_MAX,
		mnc: ((v?.[2] ?? 0) << 8 | (v?.[3] ?? 0)) & MNC_MAX,
	}),
	encode: (p, prev) => {
		const v = grow(prev, 4);
		const mcc = (p.mcc ?? 0) & MCC_MAX, mnc = (p.mnc ?? 0) & MNC_MAX;

		v[0] = mcc >> 8; v[1] = mcc & 0xFF;
		v[2] = mnc >> 8; v[3] = mnc & 0xFF;
		return v;
	},
	identity: (p) => `${p.mcc}-${p.mnc}`,
	classes: [], ownedKeys: () => [], validate() {},
	fields: () => [
		{ key: "mcc", label: "editor.tetra.mcc", type: "int", min: 0, max: MCC_MAX },
		{ key: "mnc", label: "editor.tetra.mnc", type: "int", min: 0, max: MNC_MAX },
	],
};
