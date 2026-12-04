# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
"""PySide6 GUI firmware loader for USB-CDC Anytone-protocol radios (e.g. Alinco DJ-MD5).

Scan for the GD32 Virtual ComPort (VID 28E9:018A), let the user pick a .bin image,
and flash it via the Anytone update protocol implemented in anytonecdc.py.

Usage (stand-alone):
    python -m rfoundry.loader_gui
or via the rfoundry CLI:
    rfoundry loader-gui
"""

from __future__ import annotations

import os
import sys
import threading
from pathlib import Path

# ---------------------------------------------------------------------------
# Optional pyserial import for port scanning — deferred to avoid import errors
# when pyserial is absent at import time.
# ---------------------------------------------------------------------------

try:
    from PySide6.QtCore import (
        Qt, QThread, Signal, QObject, QTimer, QSize,
    )
    from PySide6.QtGui import QFont, QIcon, QPixmap, QColor, QPainter
    from PySide6.QtWidgets import (
        QApplication, QMainWindow, QWidget, QVBoxLayout, QHBoxLayout,
        QLabel, QPushButton, QComboBox, QProgressBar, QTextEdit,
        QFileDialog, QFrame, QSizePolicy, QMessageBox, QLineEdit,
        QGroupBox,
    )
except ImportError:
    sys.exit(
        "PySide6 is not installed.\n"
        "Install it with:  pip install PySide6\n"
        "Then re-run:      python -m rfoundry.loader_gui"
    )

from rfoundry import anytonecdc

# ---------------------------------------------------------------------------
# Board definitions — extended from board.toml as needed.
# A board dict has: name, vid, pid, app_base, bootloader_steps.
# ---------------------------------------------------------------------------

BOARDS: list[dict] = [
    {
        "id": "djmd5",
        "name": "Alinco DJ-MD5",
        "vid": 0x28E9,
        "pid": 0x018A,
        "app_base": 0x08010000,
        "bootloader_steps": (
            "1. Power off the radio.\n"
            "2. Hold PTT + orange alarm button (top side key).\n"
            "3. While holding both, power on the radio.\n"
            "4. Release when the red LED starts blinking.\n"
            "5. Connect the USB cable to this computer.\n"
            "   The port should appear in the list above."
        ),
    },
]

# Default board — DJ-MD5
DEFAULT_BOARD = BOARDS[0]

# Scan interval while waiting for the radio to appear (ms)
_SCAN_INTERVAL_MS = 1500

# ---------------------------------------------------------------------------
# Worker thread — runs the flash sequence off the GUI thread
# ---------------------------------------------------------------------------


class FlashWorker(QObject):
    """Runs anytonecdc.flash_port() in a worker thread and emits signals."""

    log_line   = Signal(str)       # one log line
    progress   = Signal(int, int)  # written_bytes, total_bytes
    finished   = Signal(bool, str) # success, message

    def __init__(self, port: str, image: bytes, app_base: int) -> None:
        super().__init__()
        self._port     = port
        self._image    = image
        self._app_base = app_base

    def run(self) -> None:
        try:
            anytonecdc.flash_port(
                port     = self._port,
                image    = self._image,
                app_base = self._app_base,
                log      = self._log,
                progress = self._progress,
            )
            self.finished.emit(True, "Flash complete — radio is restarting.")
        except anytonecdc.CDCError as e:
            self.finished.emit(False, str(e))
        except Exception as e:  # noqa: BLE001
            self.finished.emit(False, "Unexpected error: %s" % e)

    def _log(self, msg: str) -> None:
        self.log_line.emit(msg)

    def _progress(self, written: int, total: int) -> None:
        self.progress.emit(written, total)


# ---------------------------------------------------------------------------
# Port scanner — called on a QTimer so it doesn't block the GUI
# ---------------------------------------------------------------------------


def _list_cdc_ports(vid: int, pid: int) -> list[str]:
    """Return serial port names whose USB VID/PID match the target radio.

    Falls back to listing all serial ports if pyserial's list_ports.comports()
    lacks USB VID/PID info (older pyserial on some platforms).
    """
    try:
        from serial.tools import list_ports
        matched = [
            p.device
            for p in list_ports.comports()
            if getattr(p, "vid", None) == vid and getattr(p, "pid", None) == pid
        ]
        if matched:
            return sorted(matched)
        # Fallback: return all ports with "(GD32" in description
        return sorted(
            p.device for p in list_ports.comports()
            if "GD32" in (p.description or "").upper() or "28E9" in (p.hwid or "")
        )
    except Exception:  # noqa: BLE001
        return []


# ---------------------------------------------------------------------------
# Main window
# ---------------------------------------------------------------------------


class LoaderWindow(QMainWindow):
    """RadioFoundry firmware loader GUI."""

    def __init__(self, board: dict | None = None) -> None:
        super().__init__()
        self._board = board or DEFAULT_BOARD
        self._image_path: Path | None = None
        self._image_bytes: bytes | None = None
        self._flash_thread: QThread | None = None
        self._flash_worker: FlashWorker | None = None

        self.setWindowTitle("RadioFoundry Loader — %s" % self._board["name"])
        self.setMinimumSize(QSize(560, 640))
        self._build_ui()

        # Port-scan timer
        self._scan_timer = QTimer(self)
        self._scan_timer.timeout.connect(self._scan_ports)
        self._scan_timer.start(_SCAN_INTERVAL_MS)
        self._scan_ports()  # immediate first scan

    # ------------------------------------------------------------------
    # UI construction
    # ------------------------------------------------------------------

    def _build_ui(self) -> None:
        central = QWidget()
        self.setCentralWidget(central)
        root = QVBoxLayout(central)
        root.setContentsMargins(20, 20, 20, 20)
        root.setSpacing(14)

        # ---- Header ----
        hdr = QHBoxLayout()
        logo_lbl = QLabel()
        logo_lbl.setPixmap(self._make_logo(48))
        logo_lbl.setFixedSize(QSize(48, 48))
        hdr.addWidget(logo_lbl)
        title_lbl = QLabel("RadioFoundry Loader")
        title_lbl.setFont(QFont("Segoe UI", 18, QFont.Bold))
        hdr.addWidget(title_lbl)
        hdr.addStretch()
        root.addLayout(hdr)

        # Board label
        board_lbl = QLabel("Radio: %s" % self._board["name"])
        board_lbl.setFont(QFont("Segoe UI", 10))
        board_lbl.setStyleSheet("color: #888;")
        root.addWidget(board_lbl)

        self._add_separator(root)

        # ---- Bootloader instructions ----
        inst_box = QGroupBox("Step 1 — Enter bootloader mode")
        inst_layout = QVBoxLayout(inst_box)
        inst_text = QLabel(self._board["bootloader_steps"])
        inst_text.setWordWrap(True)
        inst_text.setFont(QFont("Segoe UI", 9))
        inst_layout.addWidget(inst_text)
        root.addWidget(inst_box)

        # ---- Port selection ----
        port_box = QGroupBox("Step 2 — Select port")
        port_layout = QHBoxLayout(port_box)
        self._port_combo = QComboBox()
        self._port_combo.setMinimumWidth(180)
        self._port_combo.setSizePolicy(QSizePolicy.Expanding, QSizePolicy.Fixed)
        port_layout.addWidget(self._port_combo)
        self._scan_btn = QPushButton("⟳  Refresh")
        self._scan_btn.setFixedWidth(100)
        self._scan_btn.clicked.connect(self._scan_ports)
        port_layout.addWidget(self._scan_btn)
        root.addWidget(port_box)

        # Port status indicator
        self._port_status = QLabel("")
        self._port_status.setFont(QFont("Segoe UI", 9))
        root.addWidget(self._port_status)

        # ---- Firmware file ----
        fw_box = QGroupBox("Step 3 — Select firmware image (.bin)")
        fw_layout = QHBoxLayout(fw_box)
        self._fw_edit = QLineEdit()
        self._fw_edit.setPlaceholderText("No file selected…")
        self._fw_edit.setReadOnly(True)
        fw_layout.addWidget(self._fw_edit)
        browse_btn = QPushButton("Browse…")
        browse_btn.setFixedWidth(90)
        browse_btn.clicked.connect(self._browse_firmware)
        fw_layout.addWidget(browse_btn)
        root.addWidget(fw_box)

        self._fw_status = QLabel("")
        self._fw_status.setFont(QFont("Segoe UI", 9))
        root.addWidget(self._fw_status)

        self._add_separator(root)

        # ---- Flash button + progress ----
        self._flash_btn = QPushButton("⚡  Flash firmware")
        self._flash_btn.setFont(QFont("Segoe UI", 12, QFont.Bold))
        self._flash_btn.setFixedHeight(44)
        self._flash_btn.setEnabled(False)
        self._flash_btn.clicked.connect(self._start_flash)
        root.addWidget(self._flash_btn)

        self._progress = QProgressBar()
        self._progress.setRange(0, 100)
        self._progress.setValue(0)
        self._progress.setVisible(False)
        root.addWidget(self._progress)

        # ---- Log ----
        log_box = QGroupBox("Log")
        log_layout = QVBoxLayout(log_box)
        self._log = QTextEdit()
        self._log.setReadOnly(True)
        self._log.setFont(QFont("Consolas", 8) if sys.platform == "win32"
                          else QFont("Monospace", 9))
        self._log.setMinimumHeight(130)
        log_layout.addWidget(self._log)
        root.addWidget(log_box, stretch=1)

        self._apply_style()

    @staticmethod
    def _add_separator(layout: QVBoxLayout) -> None:
        line = QFrame()
        line.setFrameShape(QFrame.HLine)
        line.setFrameShadow(QFrame.Sunken)
        layout.addWidget(line)

    @staticmethod
    def _make_logo(size: int) -> QPixmap:
        """Generate a simple logo pixmap (R inside a rounded rect)."""
        px = QPixmap(size, size)
        px.fill(Qt.transparent)
        p = QPainter(px)
        p.setRenderHint(QPainter.Antialiasing)
        p.setBrush(QColor("#1565C0"))
        p.setPen(Qt.NoPen)
        p.drawRoundedRect(0, 0, size, size, size // 4, size // 4)
        p.setPen(QColor("white"))
        font = QFont("Segoe UI", size // 2, QFont.Bold)
        p.setFont(font)
        p.drawText(px.rect(), Qt.AlignCenter, "R")
        p.end()
        return px

    def _apply_style(self) -> None:
        self.setStyleSheet("""
            QGroupBox {
                font-weight: bold;
                border: 1px solid #bdbdbd;
                border-radius: 6px;
                margin-top: 8px;
                padding: 8px 10px 10px 10px;
            }
            QGroupBox::title {
                subcontrol-origin: margin;
                left: 10px;
                padding: 0 4px;
            }
            QPushButton {
                border: 1px solid #1565C0;
                border-radius: 5px;
                padding: 5px 14px;
                background: #1976D2;
                color: white;
            }
            QPushButton:hover  { background: #1565C0; }
            QPushButton:pressed{ background: #0D47A1; }
            QPushButton:disabled {
                background: #9E9E9E;
                border-color: #757575;
                color: #e0e0e0;
            }
            QProgressBar {
                border: 1px solid #bdbdbd;
                border-radius: 4px;
                text-align: center;
            }
            QProgressBar::chunk { background: #1976D2; border-radius: 3px; }
            QTextEdit {
                background: #F5F5F5;
                border: 1px solid #bdbdbd;
                border-radius: 4px;
            }
        """)

    # ------------------------------------------------------------------
    # Port scanning
    # ------------------------------------------------------------------

    def _scan_ports(self) -> None:
        vid = self._board["vid"]
        pid = self._board["pid"]
        ports = _list_cdc_ports(vid, pid)

        current = self._port_combo.currentText()
        self._port_combo.blockSignals(True)
        self._port_combo.clear()

        if ports:
            self._port_combo.addItems(ports)
            # Restore previous selection if still present
            idx = self._port_combo.findText(current)
            if idx >= 0:
                self._port_combo.setCurrentIndex(idx)
            self._port_status.setText(
                "✅  Radio detected on %s" % self._port_combo.currentText()
            )
            self._port_status.setStyleSheet("color: #2E7D32;")
        else:
            self._port_combo.addItem("— no radio detected —")
            self._port_status.setText(
                "⏳  Waiting for radio… (VID %04X PID %04X)" % (vid, pid)
            )
            self._port_status.setStyleSheet("color: #E65100;")

        self._port_combo.blockSignals(False)
        self._update_flash_btn()

    # ------------------------------------------------------------------
    # Firmware file
    # ------------------------------------------------------------------

    def _browse_firmware(self) -> None:
        path, _ = QFileDialog.getOpenFileName(
            self,
            "Select firmware image",
            str(Path.home()),
            "Firmware images (*.bin);;All files (*)",
        )
        if not path:
            return
        self._load_firmware(Path(path))

    def _load_firmware(self, path: Path) -> None:
        try:
            data = path.read_bytes()
        except OSError as e:
            self._fw_status.setText("❌  Cannot read file: %s" % e)
            self._fw_status.setStyleSheet("color: #C62828;")
            self._image_bytes = None
            self._image_path = None
            self._update_flash_btn()
            return

        if len(data) < 256:
            self._fw_status.setText("❌  File too small to be a valid firmware image.")
            self._fw_status.setStyleSheet("color: #C62828;")
            self._image_bytes = None
            self._image_path = None
            self._update_flash_btn()
            return

        self._image_path = path
        self._image_bytes = data
        self._fw_edit.setText(str(path))
        self._fw_status.setText(
            "✅  %s — %d bytes (%.1f KiB)" % (path.name, len(data), len(data) / 1024)
        )
        self._fw_status.setStyleSheet("color: #2E7D32;")
        self._update_flash_btn()

    # ------------------------------------------------------------------
    # Flash button state
    # ------------------------------------------------------------------

    def _update_flash_btn(self) -> None:
        port_ok = not self._port_combo.currentText().startswith("—")
        fw_ok   = self._image_bytes is not None
        self._flash_btn.setEnabled(port_ok and fw_ok)

    # ------------------------------------------------------------------
    # Flash sequence
    # ------------------------------------------------------------------

    def _start_flash(self) -> None:
        port = self._port_combo.currentText()
        if not port or port.startswith("—"):
            return

        assert self._image_bytes is not None  # noqa: S101

        # Confirm with user
        reply = QMessageBox.question(
            self,
            "Confirm flash",
            (
                "Flash <b>%s</b> (%d KiB) to <b>%s</b> on <b>%s</b>?<br><br>"
                "Make sure the radio is in bootloader mode (red LED blinking)."
            ) % (
                self._image_path.name if self._image_path else "image",
                len(self._image_bytes) // 1024,
                self._board["name"],
                port,
            ),
            QMessageBox.Yes | QMessageBox.No,
        )
        if reply != QMessageBox.Yes:
            return

        self._set_busy(True)
        self._log.clear()
        self._append_log("Starting flash on %s …" % port)
        self._progress.setValue(0)
        self._progress.setVisible(True)

        # Worker in a QThread
        self._flash_thread = QThread()
        self._flash_worker = FlashWorker(
            port     = port,
            image    = self._image_bytes,
            app_base = self._board["app_base"],
        )
        self._flash_worker.moveToThread(self._flash_thread)
        self._flash_thread.started.connect(self._flash_worker.run)
        self._flash_worker.log_line.connect(self._append_log)
        self._flash_worker.progress.connect(self._update_progress)
        self._flash_worker.finished.connect(self._on_flash_finished)
        self._flash_thread.start()

    def _update_progress(self, written: int, total: int) -> None:
        pct = int(written * 100 / total) if total else 0
        self._progress.setValue(pct)

    def _append_log(self, msg: str) -> None:
        self._log.append(msg)
        sb = self._log.verticalScrollBar()
        sb.setValue(sb.maximum())

    def _on_flash_finished(self, success: bool, message: str) -> None:
        if self._flash_thread:
            self._flash_thread.quit()
            self._flash_thread.wait()

        self._set_busy(False)
        self._progress.setVisible(False)

        if success:
            self._append_log("✅  " + message)
            self._progress.setValue(100)
            QMessageBox.information(self, "Done", message)
        else:
            self._append_log("❌  " + message)
            QMessageBox.critical(self, "Flash failed", message)

    def _set_busy(self, busy: bool) -> None:
        self._flash_btn.setEnabled(not busy)
        self._scan_btn.setEnabled(not busy)
        self._port_combo.setEnabled(not busy)
        if busy:
            self._scan_timer.stop()
        else:
            self._scan_timer.start(_SCAN_INTERVAL_MS)
            self._scan_ports()


# ---------------------------------------------------------------------------
# Entry point
# ---------------------------------------------------------------------------


def main(board: dict | None = None) -> None:
    """Launch the loader GUI.  Pass a board dict to override the default."""
    app = QApplication.instance() or QApplication(sys.argv)
    win = LoaderWindow(board=board)
    win.show()
    sys.exit(app.exec())


if __name__ == "__main__":
    main()
