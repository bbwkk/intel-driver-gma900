@echo off
setlocal
cd /d "%~dp0"
title gma900 WDDM driver - collect logs

set "STAMP=%DATE:/=-%_%TIME::=-%"
set "STAMP=%STAMP: =0%"
set "OUT=%~dp0gma900-logs-%STAMP%"
mkdir "%OUT%" 2>nul

echo Collecting information into:
echo   %OUT%
echo.

systeminfo > "%OUT%\systeminfo.txt" 2>&1
bcdedit /enum {current} > "%OUT%\bcdedit.txt" 2>&1
wevtutil qe System /q:"*[System[(EventID=1001)]]" /f:text /c:10 > "%OUT%\bugchecks.txt" 2>&1
wevtutil qe System /q:"*[System[(Level=1 or Level=2)]]" /f:text /c:30 > "%OUT%\system-errors.txt" 2>&1
pnputil -e > "%OUT%\pnputil.txt" 2>&1
driverquery /v > "%OUT%\driverquery.txt" 2>&1
sc qc gma900 > "%OUT%\service.txt" 2>&1
reg query "HKLM\SYSTEM\CurrentControlSet\Services\gma900" /s >> "%OUT%\service.txt" 2>&1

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
echo Done. Copy the folder back to the development machine and drop its
echo contents into logs\ in the repository.
explorer "%OUT%"
pause
exit /b 0
