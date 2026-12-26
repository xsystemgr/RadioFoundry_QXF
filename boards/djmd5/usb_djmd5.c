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
// it on the measured 878UVII; the 868 page puts PE2 among the outputs whose function is not identified
// (hardware-anytone.md 4.3) and lists no pull-up line at all, so this radio may carry a fixed one instead. The vendor
// bootloader enumerates on this radio while the application does not, which fits either a pull-up this code drives
// the wrong way or one it should leave alone. DJMD5_USB_PULLUP picks which (djmd5.h)
void board_usb_pullup(bool on)
{
#if DJMD5_USB_PULLUP == 0
	(void)on;	// a fixed pull-up on the board: leave PE2 alone
#elif DJMD5_USB_PULLUP == 2
	mcu_pin_out(PIN_USB_PULLUP, !on, false);	// PE2 switches it, active low
#else
	mcu_pin_out(PIN_USB_PULLUP, on, false);		// PE2 switches it, active high (the 878UVII's)
#endif
}

#endif	// CONFIG_USB
