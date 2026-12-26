// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Alinco DJ-MD5 USB identity: the IDs every RadioFoundry radio enumerates with and the chip's unique ID (platform.h)
#include "config.h"
#if CONFIG_USB	// the whole file
#include "mcu_io.h"
#include "pins.h"
#include "usb/usb_port.h"

const usb_ids_t board_usb_ids = {
	.vid = MCU_USB_VID,
	.pid_serial = MCU_USB_PID_SERIAL,
	.pid_network = MCU_USB_PID_NETWORK,
	.bcd_device = 0x0100,
	.manufacturer = "RadioFoundry",
	.product = "Alinco DJ-MD5",
	.serial_interface = "Alinco DJ-MD5 serial",
	.serial_number = mcu_usb_serial_number,
};

// The GD32's USBD core has no pull-up of its own, so a board either switches one or carries a fixed one. PE2 switches
// it on the measured 878UVII, but on this radio PE2 is a rail the display needs (pins.h) and driving it either way
// left the host seeing nothing, so the pull-up is not on PE2 here. Which line it is, or whether the board carries a
// fixed one, is not known: the platform's weak board_usb_pullup does nothing, which is what a fixed pull-up wants.
// The vendor bootloader does come up on USB on this radio, so the port and PA11/PA12 are sound.
// Open: USB enumeration (docs/testing/djmd5-bringup.md)

#endif	// CONFIG_USB
