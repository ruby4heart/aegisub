; Installer for Aegisub FX, see tools/make-installer.sh
; Installs for the current user only, so that no administrator rights are needed
; and nothing of an official Aegisub gets touched.

Unicode true
!include "MUI2.nsh"

!define KEY "Software\Microsoft\Windows\CurrentVersion\Uninstall\AegisubFX"

Name "Aegisub FX"
OutFile "${OUTPUT}"
InstallDir "$LOCALAPPDATA\Programs\Aegisub FX"
InstallDirRegKey HKCU "Software\Aegisub FX" "InstallDir"
RequestExecutionLevel user
SetCompressor /SOLID lzma
BrandingText "Aegisub FX ${VERSION}"

!define MUI_ICON "${ICON}"
!define MUI_UNICON "${ICON}"
!define MUI_FINISHPAGE_RUN "$INSTDIR\aegisub.exe"
!define MUI_FINISHPAGE_SHOWREADME "$INSTDIR\使用说明.html"
!define MUI_FINISHPAGE_SHOWREADME_TEXT "打开使用说明"

!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!insertmacro MUI_PAGE_FINISH
!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES
!insertmacro MUI_LANGUAGE "SimpChinese"

; A program which is running can't be replaced or deleted, which would otherwise
; leave a mix of two versions behind
!macro WaitUntilClosed what
	!define ID ${__LINE__}
	again_${ID}:
	IfFileExists "$INSTDIR\aegisub.exe" 0 closed_${ID}
	ClearErrors
	FileOpen $0 "$INSTDIR\aegisub.exe" a
	IfErrors 0 free_${ID}
	MessageBox MB_RETRYCANCEL|MB_ICONEXCLAMATION "Aegisub FX 还开着。$\n$\n请先保存字幕，把它关掉，再点“重试”。" /SD IDCANCEL IDRETRY again_${ID}
	SetErrorLevel 2
	Abort "Aegisub FX 还开着，没有${what}。"
	free_${ID}:
	FileClose $0
	closed_${ID}:
	!undef ID
!macroend

Section "Aegisub FX（必需）" SecMain
	SectionIn RO
	!insertmacro WaitUntilClosed "安装"
	SetOutPath "$INSTDIR"
	File /r /x config.json "${SOURCE}/*"
	WriteUninstaller "$INSTDIR\uninstall.exe"
	WriteRegStr HKCU "Software\Aegisub FX" "InstallDir" "$INSTDIR"
	WriteRegStr HKCU "${KEY}" "DisplayName" "Aegisub FX"
	WriteRegStr HKCU "${KEY}" "DisplayVersion" "${VERSION}"
	WriteRegStr HKCU "${KEY}" "DisplayIcon" "$INSTDIR\aegisub.exe"
	WriteRegStr HKCU "${KEY}" "InstallLocation" "$INSTDIR"
	WriteRegStr HKCU "${KEY}" "UninstallString" '"$INSTDIR\uninstall.exe"'
	WriteRegDWORD HKCU "${KEY}" "EstimatedSize" ${SIZE}
	WriteRegDWORD HKCU "${KEY}" "NoModify" 1
	WriteRegDWORD HKCU "${KEY}" "NoRepair" 1
SectionEnd

Section "开始菜单" SecMenu
	CreateDirectory "$SMPROGRAMS\Aegisub FX"
	CreateShortcut "$SMPROGRAMS\Aegisub FX\Aegisub FX.lnk" "$INSTDIR\aegisub.exe"
	CreateShortcut "$SMPROGRAMS\Aegisub FX\使用说明.lnk" "$INSTDIR\使用说明.html"
	CreateShortcut "$SMPROGRAMS\Aegisub FX\卸载.lnk" "$INSTDIR\uninstall.exe"
SectionEnd

Section "桌面图标" SecDesktop
	CreateShortcut "$DESKTOP\Aegisub FX.lnk" "$INSTDIR\aegisub.exe"
SectionEnd

Section "右键「打开方式」里加入 Aegisub FX" SecOpen
	WriteRegStr HKCU "Software\Classes\AegisubFX.Subtitle" "" "ASS 字幕"
	WriteRegStr HKCU "Software\Classes\AegisubFX.Subtitle\DefaultIcon" "" "$INSTDIR\aegisub.exe,0"
	WriteRegStr HKCU "Software\Classes\AegisubFX.Subtitle\shell\open\command" "" '"$INSTDIR\aegisub.exe" "%1"'
	WriteRegStr HKCU "Software\Classes\.ass\OpenWithProgids" "AegisubFX.Subtitle" ""
	WriteRegStr HKCU "Software\Classes\.ssa\OpenWithProgids" "AegisubFX.Subtitle" ""
	WriteRegStr HKCU "Software\Classes\.srt\OpenWithProgids" "AegisubFX.Subtitle" ""
	System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
	!insertmacro MUI_DESCRIPTION_TEXT ${SecMain} "主程序、特效库、VSFilterMod 渲染器和压制工具。不会改动已安装的官方 Aegisub。"
	!insertmacro MUI_DESCRIPTION_TEXT ${SecMenu} "在开始菜单里创建快捷方式。"
	!insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "在桌面创建快捷方式。"
	!insertmacro MUI_DESCRIPTION_TEXT ${SecOpen} "只加入「打开方式」列表，不会改变字幕文件的默认打开程序。"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Section "Uninstall"
	!insertmacro WaitUntilClosed "卸载"
	!include "${FILES}"
	Delete "$INSTDIR\uninstall.exe"
	RMDir "$INSTDIR"
	Delete "$SMPROGRAMS\Aegisub FX\*.lnk"
	RMDir "$SMPROGRAMS\Aegisub FX"
	Delete "$DESKTOP\Aegisub FX.lnk"
	DeleteRegKey HKCU "Software\Classes\AegisubFX.Subtitle"
	DeleteRegValue HKCU "Software\Classes\.ass\OpenWithProgids" "AegisubFX.Subtitle"
	DeleteRegValue HKCU "Software\Classes\.ssa\OpenWithProgids" "AegisubFX.Subtitle"
	DeleteRegValue HKCU "Software\Classes\.srt\OpenWithProgids" "AegisubFX.Subtitle"
	DeleteRegKey HKCU "Software\Aegisub FX"
	DeleteRegKey HKCU "${KEY}"
SectionEnd
