# SPDX-License-Identifier: MIT
# Copyright (c) 2026 The RadioFoundry Authors
# PyInstaller spec for rfoundry-loader-gui.exe
#
# Build on Windows:
#   pip install pyinstaller PySide6 pyserial
#   pyinstaller tools/rfoundry/loader_gui.spec
#
# Output: dist/rfoundry-loader-gui.exe  (single-file, no console window)

import sys
from PyInstaller.building.api import PYZ, EXE, COLLECT
from PyInstaller.building.build_main import Analysis

block_cipher = None

a = Analysis(
    # entry-point: stand-alone wrapper that sets sys.path before importing
    ['rfoundry_loader_gui_entry.py'],
    pathex=['.'],          # run from tools/rfoundry/
    binaries=[],
    datas=[],
    hiddenimports=[
        # PySide6 platform plugin for Windows
        'PySide6.QtWidgets',
        'PySide6.QtGui',
        'PySide6.QtCore',
        'PySide6.plugins.platforms.qwindows',
        # pyserial list_ports
        'serial.tools.list_ports',
        'serial.tools.list_ports_common',
        'serial.tools.list_ports_windows',
        # anytonecdc is imported at runtime inside rfoundry package
        'rfoundry.anytonecdc',
    ],
    hookspath=[],
    hooksconfig={},
    runtime_hooks=[],
    excludes=[
        # keep the exe small — none of these are needed
        'tkinter', 'matplotlib', 'numpy', 'scipy',
        'PIL', 'cv2', 'PySide6.QtWebEngineWidgets',
        'PySide6.QtMultimedia', 'PySide6.Qt3DCore',
    ],
    win_no_prefer_redirects=False,
    win_private_assemblies=False,
    cipher=block_cipher,
    noarchive=False,
)

pyz = PYZ(a.pure, a.zipped_data, cipher=block_cipher)

exe = EXE(
    pyz,
    a.scripts,
    a.binaries,
    a.zipfiles,
    a.datas,
    [],
    name='rfoundry-loader-gui',
    debug=False,
    bootloader_ignore_signals=False,
    strip=False,
    upx=True,          # UPX compression if available; reduces size ~30%
    upx_exclude=[],
    runtime_tmpdir=None,
    console=False,     # no black console window
    disable_windowed_traceback=False,
    target_arch=None,
    codesign_identity=None,
    entitlements_file=None,
    # icon=None,       # set to an .ico path if you have one
)
