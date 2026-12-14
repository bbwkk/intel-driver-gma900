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

echo This package is UNSIGNED. Windows installs it only after you confirm
echo "Install this driver software anyway" in Device Manager, or when the
echo package is test-signed and TEST SIGNING is enabled.
echo.

echo [1/5] enabling test signing (needed for test-signed builds, reboot required)
bcdedit /set testsigning on >nul
if errorlevel 1 echo   WARNING: bcdedit failed, enable TESTSIGNING manually.

echo [2/5] trusting the test certificate (if shipped) ...
if exist gma900-test.crt (
  certutil -addstore Root gma900-test.crt >nul
  certutil -addstore TrustedPublisher gma900-test.crt >nul
  echo   certificate added to Root and TrustedPublisher.
) else (
  echo   no gma900-test.crt here - skipping.
)

echo [3/5] staging the driver package ...
pnputil -a gma900.inf
if errorlevel 1 (
  echo   ERROR: could not stage the package. Run collect-logs.bat and check
  echo   setupapi.dev.log for the reason.
)

echo [4/5] trying an unattended install ...
pnputil -i -a gma900.inf
if errorlevel 1 (
  echo   Failed. Reason: an unsigned driver package is outranked by the
  echo   signed in-box "Standard VGA" driver, so Windows refuses to pick it
  echo   automatically. This is expected - install it from Device Manager.
)

echo [5/5] driver packages mentioning gma900:
pnputil -e | findstr /i "gma900"

echo.
echo Opening Device Manager in 3 seconds (close it if you do not need it) ...
timeout /t 3 >nul
start "" devmgmt.msc

echo.
echo NEXT STEPS
echo   IMPORTANT: update the adapter under "Display adapters"
echo   ("Standard VGA Graphics Adapter"), NOT the "Video Controller"
echo   entry. The Video Controller is PCI function 1 (DEV_2792); this
echo   driver intentionally does not support it.
echo.
echo   1. Reboot (test signing only takes effect after a reboot).
echo   2. Device Manager - Display adapters - Intel... - Update driver -
echo      Browse my computer - Let me pick - Have Disk - gma900.inf -
echo      select "Intel GMA 900 ..." - "Install this driver software anyway".
echo   3. Reboot again, then run collect-logs.bat.
echo.
echo NOTE: this is Stage 1. The driver refuses to start on purpose (WDDM ABI
echo gate), so Device Manager will show "This device cannot start (code 10)".
echo That is expected - the DbgPrint log will contain
echo "gma900: WDDM ABI not confirmed at build time".
pause
exit /b 0
