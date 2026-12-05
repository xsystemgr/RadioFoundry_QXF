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

REM --- locate Python (py launcher > python > python3) ---
set PY=
where py    >nul 2>&1 && set PY=py
if "%PY%"=="" where python  >nul 2>&1 && set PY=python
if "%PY%"=="" where python3 >nul 2>&1 && set PY=python3
if "%PY%"=="" (
    echo ERROR: Python not found on PATH.
    echo Install Python from https://python.org and tick "Add Python to PATH".
    exit /b 1
)
echo [rfoundry] Using Python: %PY%

echo [rfoundry] Installing / checking dependencies...
%PY% -m pip install --quiet --upgrade pyinstaller PySide6 pyserial
if errorlevel 1 (
    echo ERROR: pip install failed. Check your internet connection.
    exit /b 1
)

echo [rfoundry] Building exe...
%PY% -m PyInstaller loader_gui.spec --clean --noconfirm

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
