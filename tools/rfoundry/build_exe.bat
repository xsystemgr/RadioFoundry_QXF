@echo off
REM SPDX-License-Identifier: MIT
REM Copyright (c) 2026 The RadioFoundry Authors
REM
REM Build rfoundry-loader-gui.exe on Windows.
REM Run this script from tools\rfoundry\ (double-click or cmd).
REM
REM Requirements (install once):
REM   pip install pyinstaller PySide6 pyserial

setlocal
cd /d "%~dp0"

echo [rfoundry] Checking dependencies...
python -c "import PyInstaller" 2>nul || (
    echo   PyInstaller not found. Installing...
    pip install pyinstaller
)
python -c "import PySide6" 2>nul || (
    echo   PySide6 not found. Installing...
    pip install PySide6
)
python -c "import serial" 2>nul || (
    echo   pyserial not found. Installing...
    pip install pyserial
)

echo [rfoundry] Building exe...
pyinstaller loader_gui.spec --clean --noconfirm

if exist "dist\rfoundry-loader-gui.exe" (
    echo.
    echo [rfoundry] Done!
    echo   Output: %~dp0dist\rfoundry-loader-gui.exe
    echo.
    echo   Copy rfoundry-loader-gui.exe anywhere you like — it needs no install.
) else (
    echo.
    echo [rfoundry] Build FAILED. Check the output above for errors.
    exit /b 1
)
endlocal
