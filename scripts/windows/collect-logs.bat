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

rem The package folder can be read-only (the reference laptop boots a Ventoy
rem USB stick).  Pick the first writable location and a free folder name there.
set "OUT="
call :mkfolder "%~dp0gma900-logs"
if not defined OUT call :mkfolder "%USERPROFILE%\Desktop\gma900-logs"
if not defined OUT call :mkfolder "%TEMP%\gma900-logs"
if not defined OUT (
  echo ERROR: no writable location for the logs.
  echo        Copy the package to %%USERPROFILE%% and run it again.
  pause
  exit /b 1
)
goto collected

:mkfolder
set "CAND=%~1"
set "IDX=1"
:mkloop
if not exist "%CAND%" goto mkcreate
set /a IDX+=1
if %IDX% GTR 50 exit /b 0
set "CAND=%~1-%IDX%"
goto mkloop
:mkcreate
mkdir "%CAND%" 2>nul
if not exist "%CAND%" exit /b 0
set "OUT=%CAND%"
exit /b 0

:collected
echo Collecting into:
echo   %OUT%
echo.

rem DbgPrint capture is optional. DebugView 4.x runs on Windows 7; the 5.x
rem builds need Windows 8 API sets and cannot start. If a compatible
rem dbgview.exe is next to this script it is started in kernel capture mode.
if exist dbgview.exe (
  echo   starting dbgview.exe in kernel capture mode ...
  start "" dbgview.exe /accepteula /k /l "%OUT%\dbgview.log"
  timeout /t 5 >nul
) else (
  echo   dbgview.exe not found: DbgPrint capture skipped
  echo   the stage markers in the registry - gma900-diag.exe - are still collected
)
echo.

ver > "%OUT%\ver.txt" 2>&1
systeminfo > "%OUT%\systeminfo.txt" 2>&1
bcdedit /enum {current} > "%OUT%\bcdedit.txt" 2>&1
wevtutil qe System /q:"*[System[(EventID=1001)]]" /f:text /c:10 /rd:true > "%OUT%\bugchecks.txt" 2>&1
wevtutil qe System /q:"*[System[(Level=1 or Level=2)]]" /f:text /c:30 /rd:true > "%OUT%\system-errors.txt" 2>&1
pnputil -e > "%OUT%\pnputil.txt" 2>&1
driverquery /v > "%OUT%\driverquery.txt" 2>&1
sc qc gma900 > "%OUT%\service.txt" 2>&1
reg query "HKLM\SYSTEM\CurrentControlSet\Services\gma900" /s >> "%OUT%\service.txt" 2>&1
rem Ask the SCM to start the driver: the stage marker plus the SCM error code
rem show whether DriverEntry ran.
sc start gma900 > "%OUT%\sc-start.txt" 2>&1
sc query gma900 >> "%OUT%\sc-start.txt" 2>&1
wmic path Win32_PnPEntity get DeviceID,Name,Status,ConfigManagerErrorCode /format:list > "%OUT%\pnp-devices.txt" 2>&1
copy /y "%SystemRoot%\INF\setupapi.dev.log" "%OUT%\setupapi.dev.log" >nul 2>&1
if exist "%OUT%\setupapi.dev.log" echo   setupapi.dev.log copied
if exist gma900-pecheck.exe (
  gma900-pecheck.exe > "%OUT%\pecheck.txt" 2>&1
  echo   pecheck.txt written
)
if exist gma900-diag.exe (
  gma900-diag.exe > "%OUT%\diag.txt" 2>&1
  echo   diag.txt written
) else (
  echo   gma900-diag.exe not found, skipping
)

if exist dbgview.exe (
  timeout /t 5 >nul
  taskkill /im dbgview.exe /f >nul 2>&1
)
echo.
echo Done. Copy this folder back to the development machine:
echo   %OUT%
explorer "%OUT%"
pause
exit /b 0
