@echo off
setlocal
cd /d "%~dp0"
title gma900 WDDM driver - collect logs
echo ============================================================
echo  gma900 WDDM 1.1 driver - log collector
echo ============================================================
echo.

net session >nul 2>&1
if errorlevel 1 (
  echo ERROR: this script must run as Administrator.
  pause
  exit /b 1
)

rem Pick a free folder name without locale-specific characters.
set "BASE=%~dp0gma900-logs"
set "OUT=%BASE%"
set /a N=2
:pickfolder
if not exist "%OUT%" goto create
set "OUT=%BASE%-%N%"
set /a N+=1
if %N% LEQ 50 goto pickfolder
:create
mkdir "%OUT%" 2>nul
if not exist "%OUT%" (
  echo ERROR: cannot create "%OUT%".
  echo        Try copying the package to %%USERPROFILE%% and running again.
  pause
  exit /b 1
)

echo Collecting into:
echo   %OUT%
echo.

ver > "%OUT%\ver.txt" 2>&1
systeminfo > "%OUT%\systeminfo.txt" 2>&1
bcdedit /enum {current} > "%OUT%\bcdedit.txt" 2>&1
wevtutil qe System /q:"*[System[(EventID=1001)]]" /f:text /c:10 > "%OUT%\bugchecks.txt" 2>&1
wevtutil qe System /q:"*[System[(Level=1 or Level=2)]]" /f:text /c:30 > "%OUT%\system-errors.txt" 2>&1
pnputil -e > "%OUT%\pnputil.txt" 2>&1
driverquery /v > "%OUT%\driverquery.txt" 2>&1
sc qc gma900 > "%OUT%\service.txt" 2>&1
reg query "HKLM\SYSTEM\CurrentControlSet\Services\gma900" /s >> "%OUT%\service.txt" 2>&1
wmic path Win32_PnPEntity get DeviceID,Name,Status,ConfigManagerErrorCode /format:list > "%OUT%\pnp-devices.txt" 2>&1
copy /y "%SystemRoot%\INF\setupapi.dev.log" "%OUT%\setupapi.dev.log" >nul 2>&1
if exist "%OUT%\setupapi.dev.log" echo   setupapi.dev.log copied
if exist gma900-diag.exe (
  gma900-diag.exe > "%OUT%\diag.txt" 2>&1
  echo   diag.txt written
) else (
  echo   gma900-diag.exe not found, skipping
)

if exist dbgview.exe (
  echo   capturing kernel DbgPrint for 30 seconds ...
  start "" dbgview.exe /accepteula /k /l "%OUT%\dbgview.log"
  timeout /t 30 >nul
  taskkill /im dbgview.exe /f >nul 2>&1
) else (
  echo   dbgview.exe not found: download DebugView from Sysinternals,
  echo   put it next to this script and run again to capture the driver log.
)

echo.
echo Done. Copy this folder back to the development machine:
echo   %OUT%
explorer "%OUT%"
pause
exit /b 0
