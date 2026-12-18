@echo off
rem enable Aero composition on Windows 7 (run as the logged-on user)
reg add "HKLM\SOFTWARE\Microsoft\Windows\DWM" /v Composition /t REG_DWORD /d 1 /f
reg add "HKLM\SOFTWARE\Microsoft\Windows\DWM" /v CompositionPolicy /t REG_DWORD /d 2 /f
reg add "HKLM\SOFTWARE\Microsoft\Windows\DWM" /v UseMachineCheck /t REG_DWORD /d 0 /f
reg add "HKCU\Software\Microsoft\Windows\DWM" /v Composition /t REG_DWORD /d 1 /f
reg add "HKCU\Software\Microsoft\Windows\DWM" /v CompositionPolicy /t REG_DWORD /d 2 /f
reg add "HKCU\Software\Microsoft\Windows\DWM" /v UseMachineCheck /t REG_DWORD /d 0 /f
rem heavy fade animations off by default (set to 1 to compare)
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\Themes" /v CurrentTheme /t REG_SZ /d "C:\Windows\resources\Themes\Aero.theme" /f
reg add "HKCU\Software\Microsoft\Windows\CurrentVersion\ThemeManager" /v ThemeActive /t REG_SZ /d "1" /f
net stop uxsms
net start uxsms
