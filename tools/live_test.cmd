@echo off
cd /d C:\Users\Public
echo ==== START %date% %time%
dwm_state.exe
echo ---- dwm at start:
tasklist /fi "imagename eq dwm.exe"
start notepad.exe
start calc.exe
ping -n 4 127.0.0.1 >nul
echo ---- d3d9_test:
d3d9_test.exe 2
echo ---- d3d10l9_test:
d3d10l9_test.exe
ping -n 2 127.0.0.1 >nul
echo ---- screenshot:
powershell -NoProfile -ExecutionPolicy Bypass -File C:\Users\Public\shot.ps1
copy /y C:\Users\Public\aero_screen.png C:\Users\Public\aero_live_test.png >nul
ping -n 52 127.0.0.1 >nul
echo ---- dwm after 60s:
tasklist /fi "imagename eq dwm.exe"
dwm_state.exe
echo ==== END %date% %time%
