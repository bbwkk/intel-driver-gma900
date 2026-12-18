@echo off
setlocal
cd /d "%~dp0"
title gma900 WDDM driver - install
echo ============================================================
echo  gma900 WDDM 1.1 driver installer (Windows 7 x86)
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

if exist gma900.cat goto signed_package

echo This package is UNSIGNED (no gma900.cat).
echo Windows does not let pnputil stage an unsigned display driver, so the
echo package is installed through Device Manager:
echo.
echo   1. Device Manager - Display adapters - the GMA 900 device
echo      ("Standard VGA Graphics Adapter" or "Intel ...").
echo   2. Right click - Update driver - Browse my computer - Let me pick
echo      - Have Disk - gma900.inf - "Intel GMA 900 ..." - Install anyway.
echo   3. Reboot.
echo.
echo   Do NOT use the "Video Controller" device: it is PCI function 1,
echo   DEV_2792, which this driver intentionally does not bind.
echo.
echo Opening Device Manager now ...
timeout /t 5 >nul
start "" devmgmt.msc
pause
exit /b 0

:signed_package
echo This is a TEST-SIGNED package (gma900.cat present).
echo.

echo [1/4] enabling test signing (reboot required) ...
bcdedit /set testsigning on >nul
if errorlevel 1 echo   WARNING: bcdedit failed, enable TESTSIGNING manually.

echo [2/4] trusting the test certificate ...
if exist gma900-test.crt (
  certutil -addstore Root gma900-test.crt >nul
  certutil -addstore TrustedPublisher gma900-test.crt >nul
  echo   certificate added to Root and TrustedPublisher.
) else (
  echo   WARNING: gma900-test.crt not found - trust the certificate manually.
)

echo [3/4] staging and installing the driver package ...
pnputil -i -a gma900.inf
if errorlevel 1 (
  echo   ERROR: pnputil failed. Check setupapi.dev.log, or install through
  echo   Device Manager - Update driver - Have Disk - gma900.inf.
)

echo [4/4] driver packages mentioning gma900:
pnputil -e | findstr /i "gma900"

echo.
echo Reboot to activate the driver.
echo If the device still uses another driver:
echo   Device Manager - Display adapters - Update driver - Browse my computer
echo   - Let me pick - Have Disk - gma900.inf - "Intel GMA 900 ...".
echo Do NOT use the "Video Controller" device: it is PCI function 1, DEV_2792.
echo.
pause
exit /b 0
