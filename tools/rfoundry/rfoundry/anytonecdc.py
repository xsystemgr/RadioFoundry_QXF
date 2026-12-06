# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""Anytone/Alinco USB-CDC firmware-update protocol for GD32F303-based radios (DJ-MD5 and kin).

The radio enumerates as a USB CDC serial device ("GD32 Virtual ComPort in FS Mode",
VID 0x28E9 PID 0x018A) when PTT is held at power-on.  The host speaks the Anytone
update protocol over the CDC port:

  1. Handshake    host → "PROGRAM" (7 bytes)
                  radio → "QX\x06"  (3 bytes)

  2. Identify     host → 0x02       (1 byte)
                  radio → model ID string (variable; e.g. "DJ-MD5\0V100\0…")

  3. Flash        host → "UPDATE"   (6 bytes)
                  radio → 0x06      (ACK, 1 byte)
                  then for each 32-byte block of the payload:
                      host → 0x01 | addr_LE32 | payload[32] | cksum_LE16 | 0x06
                      radio → 0x06  (ACK)
                  host → 0x18       (end-of-transfer)
                  radio → 0x06      (final ACK)

  Checksum: sum of the 4 address bytes and 32 payload bytes, modulo 65536,
  sent little-endian.

  The final block is zero-padded to 32 bytes.  The image is loaded at the
  address from the board's CDI record (0x08004000 on the DJ-MD5).

  Baud-rate selection has no effect over USB CDC; the port is opened at
  921600 (Alinco DJ-MD5 stock loader default, mysetup.ini PortSpeed=921600).

Sources (clean-room, prose only):
  - anytone-flash-tools/at-d878uv_protocol.md (GitHub, prose description)
  - DJ-MD5-COM V1.13e firmware string analysis (file offset 0x0AA3D8: the
    string table PROGRAM/FALTORY/QX\x06/END/DJ-MD5/kindrecord/V100/NEWEROM
    and the QX\x06 three-byte response emitted at 0x0805C1FE confirm the
    handshake is compatible)
"""

import struct
import time

BAUD = 921600           # Alinco DJ-MD5 stock loader baud (mysetup.ini PortSpeed=921600; USB CDC ignores it)
BLOCK_SIZE = 32         # bytes per flash packet
TIMEOUT_HANDSHAKE = 5   # seconds
TIMEOUT_FLASH = 10      # seconds per block (generous)

# Commands
CMD_HANDSHAKE = b"PROGRAM"       # host → radio
CMD_ACK_HS    = b"QX\x06"       # radio → host
CMD_IDENTIFY  = b"\x02"         # host → radio
CMD_UPDATE    = b"UPDATE"        # host → radio
CMD_END       = b"\x18"         # host → radio (end of transfer)
CMD_ACK       = b"\x06"         # radio → host (generic ACK)
CMD_BLOCK_HDR = 0x01            # first byte of each flash packet

WINDOWS_DRIVER_STEPS = (
    "Install the WinUSB driver for the GD32 Virtual ComPort via Zadig, "
    "then re-run rfoundry."
)


class CDCError(Exception):
    pass


def _open(port):
    """Open the CDC serial port.  Raises CDCError on failure."""
    try:
        import serial
    except ImportError:
        raise CDCError("pyserial is not installed (pip install pyserial, or use the rfoundry executable)")
    try:
        s = serial.Serial(port, BAUD, timeout=1)
        s.reset_input_buffer()
        return s
    except Exception as e:
        raise CDCError("can't open %s: %s — make sure no other program is using it (CPS, qdmr, terminal)" % (port, e))


def _recv_exact(s, n, timeout=TIMEOUT_HANDSHAKE, label=""):
    """Read exactly n bytes; raises CDCError on timeout."""
    buf = b""
    deadline = time.monotonic() + timeout
    while len(buf) < n:
        chunk = s.read(n - len(buf))
        if chunk:
            buf += chunk
        elif time.monotonic() >= deadline:
            raise CDCError("timeout waiting for %s (got %d/%d bytes: %s)" % (
                label or ("response"), len(buf), n, buf.hex()))
    return buf


def _checksum(addr, payload):
    """Anytone block checksum: sum of 4 address bytes + 32 payload bytes, mod 65536."""
    addr_bytes = struct.pack("<I", addr)
    total = sum(addr_bytes) + sum(payload)
    return total & 0xFFFF


def handshake(s, timeout=TIMEOUT_HANDSHAKE):
    """Full DJ-MD5 handshake: PROGRAM → QX\\x06, then 0x02 identify, then UPDATE → 0x06.

    The Alinco DJ_Firmware_Update.exe sequence (from static analysis):
      1. host → "PROGRAM" (7 bytes)
         radio → "QX\\x06" (3 bytes)
      2. host → 0x02
         radio → model-ID string (variable, NUL-terminated fields)
      3. host → "UPDATE" (6 bytes)
         radio → 0x06 (ACK) — radio now in flash-write mode

    Returns the raw model-ID bytes received in step 2.
    """
    # Step 1: PROGRAM handshake
    s.write(CMD_HANDSHAKE)
    resp = _recv_exact(s, 3, timeout=timeout, label="PROGRAM response")
    if resp != CMD_ACK_HS:
        raise CDCError("unexpected PROGRAM response: %r (expected QX\\x06) — "
                       "is the radio in update mode? (hold PTT at power-on)" % resp)

    # Step 2: identify
    s.write(CMD_IDENTIFY)
    time.sleep(0.3)
    model = s.read(256)

    # Step 3: UPDATE → enter flash mode
    s.write(CMD_UPDATE)
    ack = _recv_exact(s, 1, timeout=timeout, label="UPDATE ACK")
    if ack != CMD_ACK:
        raise CDCError("unexpected UPDATE response: %r (expected 0x06 ACK)" % ack)

    return model


def identify(s, timeout=TIMEOUT_HANDSHAKE):
    """Send 0x02, return the raw model-ID bytes the radio sends back.

    Deprecated: identification is now done inside handshake().  Kept for
    probe_port() which does a quick PROGRAM-only probe without flashing.
    """
    s.write(CMD_IDENTIFY)
    # Radio sends a NUL-terminated or fixed-length string; read until timeout
    time.sleep(0.3)
    data = s.read(256)
    return data


def flash(s, image, app_base, log=print, progress=None, timeout_block=TIMEOUT_FLASH):
    """Write *image* to the radio starting at *app_base*.

    Assumes handshake() has already been called and the radio is in flash mode
    (UPDATE ACK already received).

    *image* is the raw binary (CDD payload, stripped of any trailer).
    *app_base* is the destination address (0x08004000 on the DJ-MD5).
    *log* receives one-line status strings.
    *progress* is called as progress(written_bytes, total_bytes) each block.
    """
    # Pad to a multiple of BLOCK_SIZE
    if len(image) % BLOCK_SIZE:
        image = image + b"\x00" * (BLOCK_SIZE - len(image) % BLOCK_SIZE)

    total_blocks = len(image) // BLOCK_SIZE
    total_bytes = len(image)

    log("writing %d blocks (%d bytes)" % (total_blocks, total_bytes))

    for blk in range(total_blocks):
        addr = app_base + blk * BLOCK_SIZE
        payload = image[blk * BLOCK_SIZE:(blk + 1) * BLOCK_SIZE]
        cksum = _checksum(addr, payload)
        pkt = struct.pack("<BI", CMD_BLOCK_HDR, addr) + payload + struct.pack("<HB", cksum, 0x06)
        s.write(pkt)
        ack = _recv_exact(s, 1, timeout=timeout_block, label="block %d ack" % blk)
        if ack != CMD_ACK:
            raise CDCError("no ACK for block %d at 0x%08X (got %r)" % (blk, addr, ack))
        if progress:
            progress((blk + 1) * BLOCK_SIZE, total_bytes)

    # End of transfer
    s.write(CMD_END)
    ack = _recv_exact(s, 1, timeout=TIMEOUT_HANDSHAKE, label="end-of-transfer ack")
    if ack != CMD_ACK:
        raise CDCError("no ACK after end-of-transfer (got %r)" % ack)
    log("transfer complete; radio will restart")


def probe_port(port, log=print):
    """Try PROGRAM handshake on *port*.  Returns model-ID bytes on success, None if no radio answers.

    Uses only the PROGRAM → QX\\x06 → 0x02 → model-ID steps (no UPDATE),
    so the radio stays in identify mode and can be re-probed or flashed
    without a power cycle.
    """
    try:
        s = _open(port)
    except CDCError as e:
        log("  %s" % e)
        return None
    try:
        s.write(CMD_HANDSHAKE)
        resp = _recv_exact(s, 3, timeout=2, label="PROGRAM response")
        if resp != CMD_ACK_HS:
            return None
        model = identify(s)
        return model
    except CDCError:
        return None
    finally:
        try:
            s.close()
        except Exception:
            pass


def flash_port(port, image, app_base=0x08004000, log=print, progress=None):
    """Full flash sequence on *port*: open → handshake (PROGRAM/identify/UPDATE) → flash → close.

    Raises CDCError on any failure.
    """
    s = _open(port)
    try:
        log("connected to %s" % port)
        model = handshake(s)
        if model:
            # strip NULs and control chars for display
            model_str = model.rstrip(b"\x00").replace(b"\x00", b" ").decode("ascii", errors="replace")
            log("model ID: %r" % model_str)
        log("handshake OK; radio in flash mode")
        flash(s, image, app_base=app_base, log=log, progress=progress)
    finally:
        try:
            s.close()
        except Exception:
            pass
