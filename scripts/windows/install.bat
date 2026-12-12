@echo off
setlocal
cd /d "%~dp0"
title gma900 WDDM driver - install
echo ============================================================
echo  gma900 WDDM 1.1 driver installer (Acer Aspire 1640, Win7 x86)
echo ============================================================
echo.

net session >nul 2>&1
if errorlevel 1 (
  echo ERROR: this script must run as Administrator.
  echo        Close it, right click - "Run as administrator".
  pause
  exit /b 1
)

if not exist gma900.inf (
  echo ERROR: gma900.inf not found next to this script.
  pause
  exit /b 1
)

echo [1/4] enabling test signing ...
bcdedit /set testsigning on >nul
if errorlevel 1 echo   WARNING: bcdedit failed, enable TESTSIGNING manually.

echo [2/4] trusting the test certificate ...
if exist gma900-test.crt (
  certutil -addstore Root gma900-test.crt >nul
  certutil -addstore TrustedPublisher gma900-test.crt >nul
  echo   certificate added to Root and TrustedPublisher.
) else (
  echo   no gma900-test.crt here - skipping.
  echo   An unsigned build needs "Disable Driver Signature Enforcement"
  echo   in the F8 boot menu.
)

echo [3/4] installing the driver package ...
pnputil -i -a gma900.inf
if errorlevel 1 (
  echo   pnputil -i -a failed, trying pnputil -a ...
  pnputil -a gma900.inf
)

echo [4/4] driver packages mentioning gma900:
pnputil -e | findstr /i "gma900"

echo.
echo If the adapter still uses the Microsoft Basic Display Adapter:
echo   Device Manager - Display adapters - Intel... - Update driver -
echo   Browse my computer - Let me pick - Intel GMA 900 (915GM).
echo.
echo Reboot, then run collect-logs.bat.
pause
exit /b 0
