; gma900 WDDM 1.1 display driver installer (NSIS 3, Unicode).
;
; Build (Linux, cross compiled):
;   makensis -INPUTCHARSET UTF8 -DDIST=/abs/dist -DPRODUCT_VERSION=1.3.0-preview.5 \
;            -DDRIVER_VERSION=1.3.0.0 -DOUTFILE=dist/gma900-setup.exe installer/gma900.nsi
;
; The installer:
;   * enables test signing (bcdedit testsigning on), trusts gma900-test.crt
;     when the build shipped one, stages the INF (pnputil -a) and force-binds
;     the package to any GMA 900 adapter (gma900-bind.exe, newdev API);
;   * registers an uninstall entry, Start Menu shortcuts and a native
;     uninstaller (gma900-uninstall.exe + NSIS uninstall.exe);
;   * supports /S (silent install) and uninstall.exe /S.

Unicode true
SetCompressor /SOLID lzma

!include "MUI2.nsh"
!include "nsDialogs.nsh"

; bbwk branding: installer / uninstaller icon and MUI header + welcome bitmaps
!define MUI_ICON "..\assets\bbwk.ico"
!define MUI_UNICON "..\assets\bbwk.ico"
!define MUI_HEADERIMAGE
!define MUI_HEADERIMAGE_BITMAP "..\assets\installer-header.bmp"
!define MUI_WELCOMEFINISHPAGE_BITMAP "..\assets\installer-sidebar.bmp"
!include "LogicLib.nsh"
!include "WinVer.nsh"
!include "x64.nsh"


!ifndef PRODUCT_VERSION
  !define PRODUCT_VERSION "0.0.0"
!endif
!ifndef DRIVER_VERSION
  !define DRIVER_VERSION "0.0.0.0"
!endif
!ifndef DIST
  !error "DIST must be defined (the dist/ directory)"
!endif
!ifndef OUTFILE
  !define OUTFILE "gma900-setup.exe"
!endif

Name "gma900 WDDM 1.1 driver"
OutFile "${OUTFILE}"
InstallDir "$PROGRAMFILES32\gma900"
InstallDirRegKey HKLM "Software\gma900" "InstallDir"
RequestExecutionLevel admin

VIProductVersion "${DRIVER_VERSION}"
VIAddVersionKey "ProductName" "Intel GMA 900 WDDM 1.1 display driver"
VIAddVersionKey "CompanyName" "bbwk"
VIAddVersionKey "FileDescription" "gma900 driver installer"
VIAddVersionKey "FileVersion" "${PRODUCT_VERSION}"
VIAddVersionKey "ProductVersion" "${PRODUCT_VERSION}"
VIAddVersionKey "LegalCopyright" "Apache-2.0; Microsoft WDK libraries are not included"

; ---------------------------------------------------------------- strings --
LangString INSTALLER_TITLE   1033 "gma900 WDDM 1.1 driver for Intel GMA 900"
LangString INSTALLER_TITLE   1049 "Драйвер gma900 WDDM 1.1 для Intel GMA 900"

LangString OPTIONS_TITLE     1033 "Install options"
LangString OPTIONS_TITLE     1049 "Параметры установки"
LangString OPTIONS_SUBTITLE  1033 "Choose what to do before the driver is bound to the adapter"
LangString OPTIONS_SUBTITLE  1049 "Что сделать перед привязкой драйвера к адаптеру"
LangString OPTIONS_TEXT      1033 "The driver package is unsigned. On 32-bit Windows 7 test signing is normally not required, but this installer can enable it anyway (a reboot is needed). This is EXPERIMENTAL: the first start of the driver may hang or blue-screen the machine. Keep Safe Mode / Last Known Good Configuration available."
LangString OPTIONS_TEXT      1049 "Пакет драйвера не подписан. В 32-битной Windows 7 тестовая подпись обычно не требуется, но установщик может её включить (понадобится перезагрузка). Это ЭКСПЕРИМЕНТАЛЬНАЯ сборка: первый запуск драйвера может привести к зависанию или BSOD. Держите под рукой Безопасный режим и «Последнюю удачную конфигурацию»."
LangString OPTIONS_TESTSIGN  1033 "Enable test signing (bcdedit /set testsigning on)"
LangString OPTIONS_TESTSIGN  1049 "Включить тестовую подпись (bcdedit /set testsigning on)"
LangString OPTIONS_DIAG      1033 "Run the diagnostic tool after installation"
LangString OPTIONS_DIAG      1049 "Запустить диагностику после установки"

LangString MSG_X64           1033 "This driver is built for 32-bit Windows 7. Windows 64-bit cannot load an x86 kernel driver."
LangString MSG_X64           1049 "Драйвер собран для 32-битной Windows 7. 64-битная Windows не может загрузить x86-драйвер ядра."
LangString MSG_OLDOS         1033 "This driver requires Windows 7 or newer."
LangString MSG_OLDOS         1049 "Для этого драйвера нужна Windows 7 или новее."
LangString MSG_PNP_FAILED    1033 "The driver package could not be staged (pnputil -a). The installer will continue with the binding, but it will likely fail. Run the log collector and check setupapi.dev.log."
LangString MSG_PNP_FAILED    1049 "Не удалось добавить пакет драйвера (pnputil -a). Установщик всё равно попробует привязать драйвер, но шансов мало. Запустите сбор логов и проверьте setupapi.dev.log."
LangString MSG_BIND_FAILED   1033 "The driver package was copied, but no GMA 900 adapter could be bound. Open gma900-logs (collect logs) and Device Manager. To remove the driver, use the uninstaller."
LangString MSG_BIND_REBOOT   1033 "The previous gma900 service is still loaded by Windows and is marked for deletion, so Windows cannot bind the new package in this session. Reboot the computer, then run the installer again."
LangString MSG_BIND_FAILED   1049 "Файлы драйвера скопированы, но привязать пакет ни к одному адаптеру GMA 900 не удалось. Соберите логи и проверьте Диспетчер устройств. Удалить драйвер можно через деинсталлятор."
LangString MSG_BIND_REBOOT   1049 "Предыдущая служба gma900 ещё загружена Windows и помечена на удаление — привязать новый пакет в этой сессии нельзя. Перезагрузите компьютер и снова запустите установщик."
LangString MSG_DONE          1033 "Installation finished. Reboot to apply test signing. After the reboot the device is expected to report code 10 while the WDDM DDIs are still stubs."
LangString MSG_DONE          1049 "Установка завершена. Перезагрузите компьютер, чтобы применилась тестовая подпись. После перезагрузки устройство, скорее всего, покажет код 10, пока DDIs WDDM остаются заглушками."
LangString MSG_UNINSTALL     1033 "Remove the gma900 driver and its service?"
LangString MSG_UNINSTALL     1049 "Удалить драйвер gma900 и его службу?"
LangString MSG_UNINSTALL_OK  1033 "The driver was removed. Reboot to return to the Microsoft Basic Display Adapter."
LangString MSG_UNINSTALL_OK  1049 "Драйвер удалён. Перезагрузите компьютер, чтобы вернуться к Microsoft Basic Display Adapter."
LangString SHORTCUT_DIAG     1033 "Diagnostics (gma900-diag)"
LangString SHORTCUT_DIAG     1049 "Диагностика (gma900-diag)"
LangString SHORTCUT_LOGS     1033 "Collect logs"
LangString SHORTCUT_LOGS     1049 "Собрать логи"
LangString SHORTCUT_UNINST   1033 "Uninstall gma900 driver"
LangString SHORTCUT_UNINST   1049 "Удалить драйвер gma900"
LangString UNINSTALL_DISPLAY 1033 "Intel GMA 900 WDDM driver (gma900) ${PRODUCT_VERSION}"
LangString UNINSTALL_DISPLAY 1049 "Драйвер Intel GMA 900 WDDM (gma900) ${PRODUCT_VERSION}"

; ----------------------------------------------------------------- pages --
!define MUI_WELCOMEPAGE_TITLE "$(INSTALLER_TITLE)"
!define MUI_WELCOMEPAGE_TEXT "This wizard installs the EXPERIMENTAL gma900 WDDM 1.1 driver (${PRODUCT_VERSION}) for the Intel GMA 900 family on Windows 7 x86.$\r$\n$\r$\nThe driver is unsigned and the WDDM DDIs are still stubs: the first start can hang or blue-screen the machine. Make sure Safe Mode and Last Known Good Configuration are available.$\r$\n$\r$\nThe uninstaller removes the driver package, the service and the shortcuts. Reboot afterwards."

!insertmacro MUI_PAGE_WELCOME
Page custom OptionsPageCreate OptionsPageLeave
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Russian"

; ------------------------------------------------------------------ vars --
Var TestSigningCheckbox
Var RunDiagCheckbox
Var TestSigningFlag
Var RunDiagFlag
Var BindResult

Function .onInit
  ${IfNot} ${Silent}
    !insertmacro MUI_LANGDLL_DISPLAY
  ${EndIf}

  ${If} ${RunningX64}
    MessageBox MB_OK|MB_ICONSTOP "$(MSG_X64)"
    Abort
  ${EndIf}
  ${IfNot} ${AtLeastWin7}
    MessageBox MB_OK|MB_ICONSTOP "$(MSG_OLDOS)"
    Abort
  ${EndIf}

  ; defaults, also used by /S
  StrCpy $TestSigningFlag "1"
  StrCpy $RunDiagFlag "0"
FunctionEnd

Function OptionsPageCreate
  !insertmacro MUI_HEADER_TEXT "$(OPTIONS_TITLE)" "$(OPTIONS_SUBTITLE)"
  nsDialogs::Create 1018
  Pop $0
  ${If} $0 == error
    Abort
  ${EndIf}

  ${NSD_CreateLabel} 0 0 100% 56u "$(OPTIONS_TEXT)"
  Pop $0
  ${NSD_CreateCheckbox} 0 64u 100% 12u "$(OPTIONS_TESTSIGN)"
  Pop $TestSigningCheckbox
  ${NSD_Check} $TestSigningCheckbox
  ${NSD_CreateCheckbox} 0 80u 100% 12u "$(OPTIONS_DIAG)"
  Pop $RunDiagCheckbox
  ${NSD_Check} $RunDiagCheckbox
  nsDialogs::Show
FunctionEnd

Function OptionsPageLeave
  ${NSD_GetState} $TestSigningCheckbox $0
  StrCpy $TestSigningFlag $0
  ${NSD_GetState} $RunDiagCheckbox $0
  StrCpy $RunDiagFlag $0
FunctionEnd



; --------------------------------------------------------------- install --
Section "Install"
  SetOutPath "$INSTDIR"
  File "${DIST}\gma900.sys"
  File "${DIST}\gma900.inf"
  File "${DIST}\gma900-diag.exe"
  File "${DIST}\gma900-bind.exe"
  File "${DIST}\gma900-pecheck.exe"
  File "${DIST}\gma900-uninstall.exe"
  File "${DIST}\gma900-report.exe"
  File "${DIST}\gma900-rootdev.exe"
  File "${DIST}\README-INSTALL.txt"
  File "${DIST}\PREVIEW.txt"
  File "${DIST}\collect-logs.bat"
  File "${DIST}\diagnostics.bat"
  File "${DIST}\uninstall.bat"
  !if /FileExists "${DIST}\gma900-test.crt"
    File "${DIST}\gma900-test.crt"
  !endif

  DetailPrint "Registering install information..."
  WriteRegStr HKLM "Software\gma900" "InstallDir" "$INSTDIR"
  WriteRegStr HKLM "Software\gma900" "Version" "${PRODUCT_VERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "DisplayName" "$(UNINSTALL_DISPLAY)"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "DisplayVersion" "${PRODUCT_VERSION}"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "Publisher" "bbwk"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "DisplayIcon" "$INSTDIR\uninstall.exe,0"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "InstallLocation" "$INSTDIR"
  WriteRegStr HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "UninstallString" '"$INSTDIR\uninstall.exe"'
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "NoModify" 1
  WriteRegDWORD HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900" "NoRepair" 1
  WriteUninstaller "$INSTDIR\uninstall.exe"

  CreateDirectory "$SMPROGRAMS\gma900"
  CreateShortCut "$SMPROGRAMS\gma900\$(SHORTCUT_DIAG).lnk" "$INSTDIR\diagnostics.bat"
  CreateShortCut "$SMPROGRAMS\gma900\$(SHORTCUT_LOGS).lnk" "$INSTDIR\collect-logs.bat"
  CreateShortCut "$SMPROGRAMS\gma900\$(SHORTCUT_UNINST).lnk" "$INSTDIR\uninstall.exe"

  ${If} $TestSigningFlag == "1"
    DetailPrint "Enabling test signing..."
    nsExec::ExecToLog 'bcdedit.exe /set testsigning on'
    Pop $0
    WriteRegStr HKLM "Software\gma900" "TestsigningEnabled" "1"
  ${EndIf}

  ${If} ${FileExists} "$INSTDIR\gma900-test.crt"
    DetailPrint "Trusting the test certificate..."
    nsExec::ExecToLog 'certutil.exe -addstore Root "$INSTDIR\gma900-test.crt"'
    Pop $0
    nsExec::ExecToLog 'certutil.exe -addstore TrustedPublisher "$INSTDIR\gma900-test.crt"'
    Pop $0
  ${EndIf}

  ; Do NOT run the uninstaller here any more: it deletes the gma900 service,
  ; and dxgkrnl keeps that service alive while the driver is registered, so
  ; the service ends up "marked for deletion" and the new package cannot be
  ; bound in this session (AddService fails with 1072).  Just stop it; the
  ; INF below modifies the existing service instead of recreating it.
  DetailPrint "Stopping a previously started gma900 service..."
  nsExec::ExecToLog 'sc.exe stop gma900'
  Pop $0

  DetailPrint "Staging the driver package (pnputil -a)..."
  nsExec::ExecToStack 'pnputil.exe -a "$INSTDIR\gma900.inf"'
  Pop $0
  Pop $1
  ${If} $0 != 0
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(MSG_PNP_FAILED)"
  ${EndIf}

  DetailPrint "Binding the driver to the GMA 900 adapter..."
  nsExec::ExecToStack '"$INSTDIR\gma900-bind.exe"'
  Pop $BindResult
  Pop $1
  ${If} $BindResult == "4"
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(MSG_BIND_REBOOT)"
    SetRebootFlag true
  ${ElseIf} $BindResult != 0
    MessageBox MB_OK|MB_ICONEXCLAMATION "$(MSG_BIND_FAILED)"
  ${EndIf}

  ${If} $RunDiagFlag == "1"
    ${IfNot} ${Silent}
      nsExec::ExecToStack '"$INSTDIR\gma900-diag.exe"'
      Pop $0
      Pop $1
      FileOpen $2 "$INSTDIR\diag.txt" w
      FileWrite $2 $1
      FileClose $2
      ExecShell "open" "$INSTDIR\diag.txt"
    ${EndIf}
  ${EndIf}

  ${If} $TestSigningFlag == "1"
    SetRebootFlag true
  ${EndIf}
SectionEnd

; ------------------------------------------------------------- uninstall --
Section "Uninstall"
  DetailPrint "Removing the driver package and service..."
  ${If} ${FileExists} "$INSTDIR\gma900-uninstall.exe"
    nsExec::ExecToLog '"$INSTDIR\gma900-uninstall.exe"'
    Pop $0
  ${EndIf}

  ReadRegStr $0 HKLM "Software\gma900" "TestsigningEnabled"
  ${If} $0 == "1"
    DetailPrint "Turning test signing off..."
    nsExec::ExecToLog 'bcdedit.exe /set testsigning off'
    Pop $0
  ${EndIf}

  Delete "$SMPROGRAMS\gma900\$(SHORTCUT_DIAG).lnk"
  Delete "$SMPROGRAMS\gma900\$(SHORTCUT_LOGS).lnk"
  Delete "$SMPROGRAMS\gma900\$(SHORTCUT_UNINST).lnk"
  RMDir "$SMPROGRAMS\gma900"

  Delete "$INSTDIR\gma900.sys"
  Delete "$INSTDIR\gma900.inf"
  Delete "$INSTDIR\gma900-diag.exe"
  Delete "$INSTDIR\gma900-bind.exe"
  Delete "$INSTDIR\gma900-pecheck.exe"
  Delete "$INSTDIR\gma900-uninstall.exe"
  Delete "$INSTDIR\gma900-report.exe"
  Delete "$INSTDIR\gma900-rootdev.exe"
  Delete "$INSTDIR\README-INSTALL.txt"
  Delete "$INSTDIR\PREVIEW.txt"
  Delete "$INSTDIR\gma900-test.crt"
  Delete "$INSTDIR\collect-logs.bat"
  Delete "$INSTDIR\diagnostics.bat"
  Delete "$INSTDIR\uninstall.bat"
  Delete "$INSTDIR\diag.txt"
  Delete "$INSTDIR\uninstall.exe"
  RMDir "$INSTDIR"

  DeleteRegKey HKLM "Software\Microsoft\Windows\CurrentVersion\Uninstall\gma900"
  DeleteRegKey HKLM "Software\gma900"

  MessageBox MB_OK|MB_ICONINFORMATION "$(MSG_UNINSTALL_OK)"
SectionEnd
