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
echo "Install this driver software anyway", or when the package is
echo test-signed and TEST SIGNING is enabled.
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

echo [2b/5] removing any previous gma900 driver package ...
if exist gma900-uninstall.exe gma900-uninstall.exe

echo [3/5] staging the driver package ...
pnputil -a gma900.inf
if errorlevel 1 (
  echo   ERROR: could not stage the package. Run collect-logs.bat and check
  echo   setupapi.dev.log for the reason.
)

echo [4/5] binding the driver to the GMA 900 display adapter ...
if not exist gma900-bind.exe goto bind_without_tool
gma900-bind.exe
if errorlevel 1 goto bind_failed
goto bind_done

:bind_without_tool
echo   gma900-bind.exe not found, falling back to pnputil.
pnputil -i -a gma900.inf
if errorlevel 1 echo   As expected for an unsigned package, Windows prefers the signed in-box VGA driver.
goto bind_done

:bind_failed
echo   Binding failed - use the manual Device Manager steps below.

:bind_done
echo.

echo [5/5] driver packages mentioning gma900:
pnputil -e | findstr /i "gma900"

echo.
echo NEXT STEPS
echo   1. Reboot (test signing only takes effect after a reboot).
echo   2. If the binding above failed, update the adapter manually:
echo      Device Manager - Display adapters - Standard VGA Graphics Adapter
echo      - Update driver - Browse my computer - Let me pick - Have Disk
echo      - gma900.inf - "Intel GMA 900 ..." - install anyway.
echo      Do NOT use the "Video Controller" device: it is PCI function 1,
echo      DEV_2792, which this driver intentionally does not support.
echo   3. Reboot again, then run collect-logs.bat.
echo.
echo NOTE: this is Stage 1. The driver refuses to start on purpose (WDDM ABI
echo gate), so Device Manager will show "This device cannot start (code 10)".
echo That is expected - the DbgPrint log will contain
echo "gma900: WDDM ABI not confirmed at build time".
echo.
echo Opening Device Manager in 5 seconds (close it if you do not need it) ...
timeout /t 5 >nul
start "" devmgmt.msc
pause
exit /b 0
