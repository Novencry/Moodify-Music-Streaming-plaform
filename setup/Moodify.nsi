; Moodify installer (NSIS 3.x, Modern UI 2)
; Build with make-setup.ps1 (stages the app into ..\dist\stage first),
; or manually: makensis Moodify.nsi  from this directory.

Unicode true

SetCompressor /SOLID lzma
SetCompressorDictSize 64

!include "MUI2.nsh"

Name "Moodify"
OutFile "..\dist\Moodify-Setup.exe"
InstallDir "$LOCALAPPDATA\Programs\Moodify"
InstallDirRegKey HKCU "Software\Moodify" "InstallLocation"
RequestExecutionLevel user

Icon "..\assets\icons\m.ico"
UninstallIcon "..\assets\icons\m.ico"

; Keep in sync with CMakeLists.txt project VERSION (MOODIFY_VERSION).
VIProductVersion "1.1.0.0"
VIAddVersionKey "ProductName" "Moodify"
VIAddVersionKey "FileDescription" "Moodify Setup"
VIAddVersionKey "CompanyName" "Moodify"
VIAddVersionKey "FileVersion" "1.1.0.0"
VIAddVersionKey "LegalCopyright" "Moodify"

!define MUI_ICON "..\assets\icons\m.ico"
!define MUI_UNICON "..\assets\icons\m.ico"
!define MUI_FINISHPAGE_RUN "$INSTDIR\MusicPlayer.exe"
!define MUI_FINISHPAGE_RUN_TEXT "Launch Moodify"

!insertmacro MUI_PAGE_WELCOME
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

!insertmacro MUI_LANGUAGE "English"

Section "Moodify" SecMain
    SetOutPath "$INSTDIR"
    File /r "..\dist\stage\*.*"

    ; Ship the Microsoft VC++ runtime if windeployqt staged it, then
    ; remove the 24 MB installer payload from disk.
    IfFileExists "$INSTDIR\vc_redist.x64.exe" 0 +2
        ExecWait '"$INSTDIR\vc_redist.x64.exe" /quiet /norestart'
    Delete "$INSTDIR\vc_redist.x64.exe"

    WriteUninstaller "$INSTDIR\Uninstall.exe"

    CreateDirectory "$SMPROGRAMS\Moodify"
    CreateShortCut "$SMPROGRAMS\Moodify\Moodify.lnk" "$INSTDIR\MusicPlayer.exe" "" "$INSTDIR\MusicPlayer.exe" 0
    CreateShortCut "$SMPROGRAMS\Moodify\Uninstall Moodify.lnk" "$INSTDIR\Uninstall.exe" "" "$INSTDIR\Uninstall.exe" 0
    CreateShortCut "$DESKTOP\Moodify.lnk" "$INSTDIR\MusicPlayer.exe" "" "$INSTDIR\MusicPlayer.exe" 0

    WriteRegStr HKCU "Software\Moodify" "InstallLocation" "$INSTDIR"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "DisplayName" "Moodify"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "DisplayVersion" "1.1.0"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "Publisher" "Moodify"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "DisplayIcon" "$INSTDIR\MusicPlayer.exe"
    WriteRegStr HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "UninstallString" '"$INSTDIR\Uninstall.exe"'
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "NoModify" 1
    WriteRegDWORD HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify" "NoRepair" 1

    ; No discord-*/moodify:// protocol handlers: Listen Along join was removed.
    ; The uninstall section still deletes those keys for older installs.
SectionEnd

Section Uninstall
    Delete "$SMPROGRAMS\Moodify\Moodify.lnk"
    Delete "$SMPROGRAMS\Moodify\Uninstall Moodify.lnk"
    RMDir "$SMPROGRAMS\Moodify"
    Delete "$DESKTOP\Moodify.lnk"
    RMDir /r "$INSTDIR"
    DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Uninstall\Moodify"
    DeleteRegKey HKCU "Software\Moodify"
    DeleteRegKey HKCU "Software\Classes\discord-1471077862894207160"
    DeleteRegKey HKCU "Software\Classes\moodify"
SectionEnd
