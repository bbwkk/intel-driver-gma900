@echo off
setlocal enabledelayedexpansion
cd /d "%~dp0"
title gma900 WDDM driver - uninstall
echo Removing the gma900 driver package ...
echo.

net session >nul 2>&1
if errorlevel 1 (
  echo ERROR: run this script as Administrator.
  pause
  exit /b 1
)

set FOUND=0
for %%F in ("%SystemRoot%\inf\oem*.inf") do (
  findstr /i /c:"gma900.sys" "%%~fF" >nul 2>&1
  if not errorlevel 1 (
    echo deleting package %%~nxF
    pnputil -d "%%~nxF" -f
    set FOUND=1
  )
)

if "%FOUND%"=="0" echo   no oem*.inf package mentioning gma900.sys found.

sc query gma900 >nul 2>&1
if not errorlevel 1 (
  echo deleting service gma900
  sc stop gma900 >nul 2>&1
  sc delete gma900
)

echo.
echo Done. Reboot to return to the Microsoft Basic Display Adapter.
echo To turn test signing off again:  bcdedit /set testsigning off
pause
exit /b 0
