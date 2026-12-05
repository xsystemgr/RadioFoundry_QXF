# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""
Diagnostic: send PROGRAM and print the raw bytes the radio returns.
Run:  py probe_handshake.py COM4
"""
import sys, serial, time

port = sys.argv[1] if len(sys.argv) > 1 else input("COM port (e.g. COM4): ").strip()

print(f"Opening {port} ...")
s = serial.Serial(port, 115200, timeout=3)
time.sleep(0.3)
s.reset_input_buffer()

print("Sending PROGRAM ...")
s.write(b"PROGRAM")
s.flush()

resp = s.read(16)
print(f"Radio replied ({len(resp)} bytes): {resp!r}")
print(f"  hex: {resp.hex(' ')}")

s.close()
