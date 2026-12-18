@echo off
rem roll back to the Basic theme (no composition), run as the logged-on user
reg add "HKLM\SOFTWARE\Microsoft\Windows\DWM" /v Composition /t REG_DWORD /d 0 /f
reg add "HKCU\Software\Microsoft\Windows\DWM" /v Composition /t REG_DWORD /d 0 /f
net stop uxsms
net start uxsms
