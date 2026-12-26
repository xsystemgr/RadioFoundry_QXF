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

// The GD32's USBD core has no pull-up of its own: PE1 switches the board's, high = the host sees the device. The
// measured 878UVII uses PE2 for this, which here is the NAND's chip select (pins.h)
void board_usb_pullup(bool on)
{
	mcu_pin_out(PIN_USB_PULLUP, on, false);
}

#endif	// CONFIG_USB
