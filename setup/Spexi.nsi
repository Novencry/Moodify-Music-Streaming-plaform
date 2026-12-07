; Spexi installer (NSIS 3.x, Modern UI 2)
; Build with make-setup.ps1 (stages the app into ..\dist\stage first),
; or manually: makensis Spexi.nsi  from this directory.

Unicode true

!include "MUI2.nsh"

Name "Spexi"
OutFile "..\dist\Spexi-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\Spexi"
InstallDirRegKey HKCU "Software\Spexi" "InstallLocation"
RequestExecutionLevel user

Icon "..\assets\icons\spexi.ico"
UninstallIcon "..\assets\icons\spexi.ico"

VIProductVersion "1.0.0.0"
VIAddVersionKey "ProductName" "Spexi"
VIAddVersionKey "FileDescription" "Spexi Setup"
VIAddVersionKey "CompanyName" "Spexi"
VIAddVersionKey "FileVersion" "1.0.0.0"
VIAddVersionKey "LegalCopyright" "Spexi"

!define MUI_ICON "..\assets\icons\spexi.ico"
!define MUI_UNICON "..\assets\icons\spexi.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\Spexi.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch Spexi"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "Spexi" SecMain
    SetOutPath "$INSTDIR"
    File /r "..\dist\stage\*.*"

    ; Ship the Microsoft VC++ runtime if windeployqt staged it.
    IfFileExists "$INSTDIR\vc_redist.x64.exe" 0 +2
        ExecWait '"$INSTDIR\vc_redist.x64.exe" /quiet /norestart'

    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\Spexi"
    CreateShortCut "$SMPROGRAMS\Spexi\Spexi.lnk" "$INSTDIR\Spexi.exe" "" "$INSTDIR\Spexi.exe" 0
    CreateShortCut "$SMPROGRAMS\Spexi\Uninstall Spexi.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
    CreateShortCut "$DESKTOP\Spexi.lnk" "$INSTDIR\Spexi.exe" "" "$INSTDIR\Spexi.exe" 0

    WriteRegStr HKCU "Software\Spexi" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "DisplayName" "Spexi"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "DisplayVersion" "1.0.0"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "Publisher" "Spexi"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "DisplayIcon" "$INSTDIR\Spexi.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "NoModify" 1
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi" "NoRepair" 1

    ; Protocol handlers so a Discord Join click (discord-<appId>://, registered
    ; by the app at runtime for a custom app id) and spexi://join/<token>
    ; links can launch Spexi even before its first run. The app re-registers
    ; both at startup with its actual exe path.
    WriteRegStr HKCU "Software\Classes\discord-1471077862894207160" "" "URL:Discord Protocol"
    WriteRegStr HKCU "Software\Classes\discord-1471077862894207160" "URL Protocol" ""
    WriteRegStr HKCU "Software\Classes\discord-1471077862894207160\shell\open\command" "" '"$INSTDIR\Spexi.exe" "%1"'
    WriteRegStr HKCU "Software\Classes\spexi" "" "URL:Spexi Protocol"
    WriteRegStr HKCU "Software\Classes\spexi" "URL Protocol" ""
    WriteRegStr HKCU "Software\Classes\spexi\shell\open\command" "" '"$INSTDIR\Spexi.exe" --join "%1"'
SectionEnd

Section Uninstall
    Delete "$SMPROGRAMS\Spexi\Spexi.lnk"
    Delete "$SMPROGRAMS\Spexi\Uninstall Spexi.lnk"
    RMDir "$SMPROGRAMS\Spexi"
    Delete "$DESKTOP\Spexi.lnk"
    RMDir /r "$INSTDIR"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Spexi"
    DeleteRegKey HKCU "Software\Spexi"
    DeleteRegKey HKCU "Software\Classes\discord-1471077862894207160"
    DeleteRegKey HKCU "Software\Classes\spexi"
SectionEnd
