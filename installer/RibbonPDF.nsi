; RibbonPDF - a PDF reader
; Copyright (C) 2026 ArtP2000
; Licensed under the MIT License (see LICENSE).

; RibbonPDF.nsi : the installer (NSIS 3)
;
; Build both Release configurations (Win32 and x64) first, then:
;   "C:\Program Files (x86)\NSIS\makensis.exe" installer\RibbonPDF.nsi
; The installer contains both builds and installs the x64 one on 64-bit Windows Vista and
; later (the x64 PDFium needs Vista); Windows XP, 64-bit too, gets the x86 build.
; It starts without administrator rights and installs either for all users (Program Files;
; it then restarts itself with administrator rights) or for the current user only
; (%LOCALAPPDATA%\Programs). It registers RibbonPDF for .pdf files; the program itself
; never touches file associations.
;
; Command line: /ALLUSERS or /CURRENTUSER chooses the installation without asking;
; /S installs silently (for all users when the account is an administrator).

Unicode true
ManifestSupportedOS all
RequestExecutionLevel user
SetCompressor /SOLID lzma

!include MUI2.nsh
!include nsDialogs.nsh
!include x64.nsh
!include WinVer.nsh
!include LogicLib.nsh
!include FileFunc.nsh

!define ROOT ".."   ; the project folder; makensis runs in the script's folder

; The version comes from the program's VERSIONINFO resource
!getdllversion "${ROOT}\Release\RibbonPDF.exe" VER_
!define VERSION "${VER_1}.${VER_2}.${VER_3}"

!define APP_NAME "RibbonPDF"
!define APP_EXE "RibbonPDF.exe"
!define PUBLISHER "ArtP2000"
!define PROGID "RibbonPDF.Document"
!define DOC_ICON_ID 130     ; IDR_PDFDocumentTYPE in Resource.h
!define REG_APP "Software\RibbonPDF"    ; installation data and capabilities (HKLM or HKCU)
!define REG_UNINSTALL "Software\Microsoft\Windows\CurrentVersion\Uninstall\RibbonPDF"
!define REG_SETTINGS "Software\RibbonPDF"   ; HKCU: the program's own settings

Name "${APP_NAME}"
OutFile "RibbonPDF-${VERSION}-setup.exe"
BrandingText "${APP_NAME} ${VERSION}"

Var OpenDefaultAppsPage     ; Windows 8 and later: the user confirms the default program
Var Use64                   ; 1: the x64 build, in the 64-bit Program Files and registry
Var AllUsers                ; 1: for all users (HKLM, Program Files); 0: for the current user
Var Elevated                ; 1: restarted with administrator rights; the choice is made
Var CustomDir               ; the folder given with /D=, which the choice does not change
Var UserName
Var RadioAllUsers
Var RadioCurrentUser

; --- Pages ---

!define MUI_ICON "${ROOT}\res\RibbonPDF.ico"
!define MUI_UNICON "${ROOT}\res\RibbonPDF.ico"
!define MUI_ABORTWARNING

; The restarted installer begins where the first one stopped
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipIfElevated
!insertmacro MUI_PAGE_WELCOME
!define MUI_PAGE_CUSTOMFUNCTION_PRE SkipIfElevated
!insertmacro MUI_PAGE_LICENSE "${ROOT}\LICENSE"
Page custom InstallModePage InstallModePageLeave
!insertmacro MUI_PAGE_COMPONENTS
!insertmacro MUI_PAGE_DIRECTORY
!insertmacro MUI_PAGE_INSTFILES
!define MUI_FINISHPAGE_RUN
!define MUI_FINISHPAGE_RUN_FUNCTION RunProgram
!insertmacro MUI_PAGE_FINISH

!insertmacro MUI_UNPAGE_CONFIRM
!insertmacro MUI_UNPAGE_INSTFILES

; The language follows the system: Russian on Russian Windows, English otherwise
!insertmacro MUI_LANGUAGE "English"
!insertmacro MUI_LANGUAGE "Russian"

; --- Strings ---

LangString SEC_PROGRAM ${LANG_ENGLISH} "RibbonPDF"
LangString SEC_PROGRAM ${LANG_RUSSIAN} "RibbonPDF"
LangString DESC_PROGRAM ${LANG_ENGLISH} "The program, a Start menu shortcut and the $\"Open with$\" entry for PDF files."
LangString DESC_PROGRAM ${LANG_RUSSIAN} "Программа, ярлык в меню $\"Пуск$\" и пункт $\"Открыть с помощью$\" для PDF-файлов."
LangString SEC_DESKTOP ${LANG_ENGLISH} "Desktop shortcut"
LangString SEC_DESKTOP ${LANG_RUSSIAN} "Ярлык на рабочем столе"
LangString DESC_DESKTOP ${LANG_ENGLISH} "A RibbonPDF shortcut on the desktop."
LangString DESC_DESKTOP ${LANG_RUSSIAN} "Ярлык RibbonPDF на рабочем столе."
LangString SEC_DEFAULT ${LANG_ENGLISH} "Open PDF files with RibbonPDF"
LangString SEC_DEFAULT ${LANG_RUSSIAN} "Открывать PDF-файлы в RibbonPDF"
LangString DESC_DEFAULT ${LANG_ENGLISH} "Make RibbonPDF the default program for PDF files. On Windows 8 and later Windows asks you to confirm it."
LangString DESC_DEFAULT ${LANG_RUSSIAN} "Сделать RibbonPDF программой по умолчанию для PDF-файлов. В Windows 8 и новее Windows попросит подтвердить выбор."
LangString TYPE_NAME ${LANG_ENGLISH} "PDF Document"
LangString TYPE_NAME ${LANG_RUSSIAN} "Документ PDF"
LangString APP_DESCRIPTION ${LANG_ENGLISH} "A fast PDF reader"
LangString APP_DESCRIPTION ${LANG_RUSSIAN} "Быстрая программа для чтения PDF"
LangString MSG_OLD_WINDOWS ${LANG_ENGLISH} "RibbonPDF requires Windows XP or later."
LangString MSG_OLD_WINDOWS ${LANG_RUSSIAN} "Для RibbonPDF нужна Windows XP или новее."
LangString MSG_REMOVE_SETTINGS ${LANG_ENGLISH} "Also delete your RibbonPDF settings (recent files, view options)?"
LangString MSG_REMOVE_SETTINGS ${LANG_RUSSIAN} "Удалить также ваши настройки RibbonPDF (недавние файлы, параметры просмотра)?"
LangString MODE_TITLE ${LANG_ENGLISH} "Choose Users"
LangString MODE_TITLE ${LANG_RUSSIAN} "Выбор пользователей"
LangString MODE_SUBTITLE ${LANG_ENGLISH} "Choose for whom to install RibbonPDF."
LangString MODE_SUBTITLE ${LANG_RUSSIAN} "Выберите, для кого установить RibbonPDF."
LangString MODE_ALL ${LANG_ENGLISH} "Install for &all users of this computer"
LangString MODE_ALL ${LANG_RUSSIAN} "Установить для &всех пользователей компьютера"
LangString MODE_ALL_DESC ${LANG_ENGLISH} "RibbonPDF is installed in Program Files. Administrator rights are required."
LangString MODE_ALL_DESC ${LANG_RUSSIAN} "RibbonPDF устанавливается в Program Files. Нужны права администратора."
LangString MODE_CURRENT ${LANG_ENGLISH} "Install only for &me ($UserName)"
LangString MODE_CURRENT ${LANG_RUSSIAN} "Установить только для &меня ($UserName)"
LangString MODE_CURRENT_DESC ${LANG_ENGLISH} "RibbonPDF is installed in your user profile. Administrator rights are not required."
LangString MODE_CURRENT_DESC ${LANG_RUSSIAN} "RibbonPDF устанавливается в ваш профиль пользователя. Права администратора не нужны."

VIProductVersion "${VER_1}.${VER_2}.${VER_3}.${VER_4}"
VIAddVersionKey /LANG=${LANG_ENGLISH} "ProductName" "${APP_NAME}"
VIAddVersionKey /LANG=${LANG_ENGLISH} "CompanyName" "${PUBLISHER}"
VIAddVersionKey /LANG=${LANG_ENGLISH} "FileDescription" "${APP_NAME} Setup"
VIAddVersionKey /LANG=${LANG_ENGLISH} "FileVersion" "${VERSION}"
VIAddVersionKey /LANG=${LANG_ENGLISH} "ProductVersion" "${VERSION}"
VIAddVersionKey /LANG=${LANG_ENGLISH} "LegalCopyright" "Copyright (C) 2026 ${PUBLISHER}. License: MIT"

; --- Installation ---

; Sets $Use64 and the registry view; the installer and the uninstaller decide the same way
!macro SelectBuild
	StrCpy $Use64 0
	${If} ${RunningX64}
	${AndIf} ${AtLeastWinVista}
		StrCpy $Use64 1
		SetRegView 64
	${EndIf}
!macroend

; Pushes 1 when the process has administrator rights (on Vista and later: is elevated)
!macro IsAdmin
	UserInfo::GetAccountType
	Pop $0
	${If} $0 == "Admin"
		Push 1
	${Else}
		Push 0
	${EndIf}
!macroend

Function .onInit
	${IfNot} ${AtLeastWinXP}
		MessageBox MB_ICONSTOP "$(MSG_OLD_WINDOWS)" /SD IDOK
		Abort
	${EndIf}

	!insertmacro SelectBuild
	StrCpy $CustomDir $INSTDIR      ; empty unless /D= was given
	ReadEnvStr $UserName "USERNAME"

	; The previous installation decides, then the account: administrators install for all
	; users. The rights are not checked here; an administrator under UAC is asked later.
	ReadRegStr $0 HKCU "${REG_UNINSTALL}" "InstallLocation"
	ReadRegStr $1 HKLM "${REG_UNINSTALL}" "InstallLocation"
	${If} $0 != ""
		StrCpy $AllUsers 0
	${ElseIf} $1 != ""
		StrCpy $AllUsers 1
	${Else}
		UserInfo::GetOriginalAccountType
		Pop $0
		${If} $0 == "Admin"
			StrCpy $AllUsers 1
		${Else}
			StrCpy $AllUsers 0
		${EndIf}
	${EndIf}

	StrCpy $Elevated 0
	${GetParameters} $R0
	ClearErrors
	${GetOptions} $R0 "/ALLUSERS" $R1
	${IfNot} ${Errors}
		StrCpy $AllUsers 1
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/CURRENTUSER" $R1
	${IfNot} ${Errors}
		StrCpy $AllUsers 0
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/ELEVATED" $R1
	${IfNot} ${Errors}
		StrCpy $AllUsers 1
		StrCpy $Elevated 1
	${EndIf}
	ClearErrors
	${GetOptions} $R0 "/LANG=" $R1
	${IfNot} ${Errors}
		StrCpy $LANGUAGE $R1        ; the restarted installer speaks the same language
	${EndIf}

	; A silent installation for all users without the rights asks for them now
	${If} ${Silent}
	${AndIf} $AllUsers == 1
	${AndIf} $Elevated == 0
		!insertmacro IsAdmin
		Pop $0
		${If} $0 == 0
			Call RestartElevated
			Abort
		${EndIf}
	${EndIf}

	Call ApplyInstallMode
FunctionEnd

; The shell folders, the registry root (SHCTX) and the default folder follow $AllUsers
Function ApplyInstallMode
	${If} $AllUsers == 1
		SetShellVarContext all
	${Else}
		SetShellVarContext current
	${EndIf}

	${If} $CustomDir != ""
		StrCpy $INSTDIR $CustomDir
		Return
	${EndIf}
	ReadRegStr $0 SHCTX "${REG_UNINSTALL}" "InstallLocation"
	${If} $0 != ""
		StrCpy $INSTDIR $0          ; the folder of the earlier installation
	${ElseIf} $AllUsers == 0
		StrCpy $INSTDIR "$LOCALAPPDATA\Programs\${APP_NAME}"
	${ElseIf} $Use64 == 1
		StrCpy $INSTDIR "$PROGRAMFILES64\${APP_NAME}"
	${Else}
		StrCpy $INSTDIR "$PROGRAMFILES\${APP_NAME}"
	${EndIf}
FunctionEnd

; Starts this installer again with administrator rights for all users and waits for it.
; Sets the error flag when the user refuses the rights.
Function RestartElevated
	StrCpy $0 "/ELEVATED /LANG=$LANGUAGE"
	${If} ${Silent}
		StrCpy $0 "$0 /S"
	${EndIf}
	${If} $CustomDir != ""
		StrCpy $0 "$0 /D=$CustomDir"    ; /D= must be the last one
	${EndIf}
	ClearErrors
	ExecShellWait "runas" "$EXEPATH" $0
FunctionEnd

Function SkipIfElevated
	${If} $Elevated == 1
		Abort
	${EndIf}
FunctionEnd

Function InstallModePage
	${If} $Elevated == 1
		Abort
	${EndIf}
	!insertmacro MUI_HEADER_TEXT "$(MODE_TITLE)" "$(MODE_SUBTITLE)"
	nsDialogs::Create 1018
	Pop $0

	${NSD_CreateRadioButton} 0 8u 100% 12u "$(MODE_ALL)"
	Pop $RadioAllUsers
	${NSD_AddStyle} $RadioAllUsers ${WS_GROUP}
	${NSD_CreateLabel} 12u 22u -12u 20u "$(MODE_ALL_DESC)"
	Pop $0
	${NSD_CreateRadioButton} 0 50u 100% 12u "$(MODE_CURRENT)"
	Pop $RadioCurrentUser
	${NSD_CreateLabel} 12u 64u -12u 20u "$(MODE_CURRENT_DESC)"
	Pop $0

	${If} $AllUsers == 1
		${NSD_Check} $RadioAllUsers
	${Else}
		${NSD_Check} $RadioCurrentUser
	${EndIf}
	${NSD_OnClick} $RadioAllUsers InstallModeChanged
	${NSD_OnClick} $RadioCurrentUser InstallModeChanged
	Call InstallModeChanged
	nsDialogs::Show
FunctionEnd

; The Next button shows the UAC shield when it will ask for administrator rights
Function InstallModeChanged
	Pop $0      ; the clicked control, when called by nsDialogs; nothing else is on the stack
	${NSD_GetState} $RadioAllUsers $1
	StrCpy $2 0
	${If} $1 == ${BST_CHECKED}
		!insertmacro IsAdmin
		Pop $0
		${If} $0 == 0
			StrCpy $2 1
		${EndIf}
	${EndIf}
	GetDlgItem $0 $HWNDPARENT 1
	SendMessage $0 ${BCM_SETSHIELD} 0 $2
FunctionEnd

Function InstallModePageLeave
	GetDlgItem $0 $HWNDPARENT 1
	SendMessage $0 ${BCM_SETSHIELD} 0 0
	${NSD_GetState} $RadioAllUsers $1
	${If} $1 == ${BST_CHECKED}
		StrCpy $AllUsers 1
		!insertmacro IsAdmin
		Pop $0
		${If} $0 == 0
			HideWindow
			Call RestartElevated
			${If} ${Errors}
				; The rights were refused: the user can install for themselves instead
				BringToFront
				Call InstallModeChanged
				Abort
			${EndIf}
			Quit
		${EndIf}
	${Else}
		StrCpy $AllUsers 0
	${EndIf}
	Call ApplyInstallMode
FunctionEnd

Section "$(SEC_PROGRAM)" SecProgram
	SectionIn RO

	SetOutPath "$INSTDIR"
	${If} $Use64 == 1
		File "${ROOT}\x64\Release\${APP_EXE}"
		File "${ROOT}\x64\Release\pdfium.dll"
		File "${ROOT}\x64\Release\RibbonPDFRUS.dll"
	${Else}
		File "${ROOT}\Release\${APP_EXE}"
		File "${ROOT}\Release\pdfium.dll"
		File "${ROOT}\Release\kernelex.dll"     ; lets pdfium.dll run on Windows XP
		File "${ROOT}\Release\RibbonPDFRUS.dll"
	${EndIf}
	File "/oname=LICENSE.txt" "${ROOT}\LICENSE"
	Delete "$INSTDIR\LICENSE-EXCEPTION.txt"     ; left by versions under the GPL
	File "${ROOT}\THIRD-PARTY-NOTICES.txt"
	SetOutPath "$INSTDIR\PDFium"
	File "${ROOT}\PDFium\LICENSE"
	SetOutPath "$INSTDIR\PDFium\licenses"
	File "${ROOT}\PDFium\licenses\*.*"
	SetOutPath "$INSTDIR"

	CreateShortCut "$SMPROGRAMS\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"

	; File type and "Open with"; SHCTX is HKLM for all users and HKCU for the current user
	WriteRegStr SHCTX "Software\Classes\${PROGID}" "" "$(TYPE_NAME)"
	WriteRegStr SHCTX "Software\Classes\${PROGID}\DefaultIcon" "" "$INSTDIR\${APP_EXE},-${DOC_ICON_ID}"
	WriteRegStr SHCTX "Software\Classes\${PROGID}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" "%1"'
	WriteRegStr SHCTX "Software\Classes\.pdf\OpenWithProgids" "${PROGID}" ""
	WriteRegStr SHCTX "Software\Classes\Applications\${APP_EXE}" "FriendlyAppName" "${APP_NAME}"
	WriteRegStr SHCTX "Software\Classes\Applications\${APP_EXE}\SupportedTypes" ".pdf" ""
	WriteRegStr SHCTX "Software\Classes\Applications\${APP_EXE}\shell\open\command" "" '"$INSTDIR\${APP_EXE}" "%1"'

	; Default Programs (Windows Vista and later)
	WriteRegStr SHCTX "${REG_APP}\Capabilities" "ApplicationName" "${APP_NAME}"
	WriteRegStr SHCTX "${REG_APP}\Capabilities" "ApplicationDescription" "$(APP_DESCRIPTION)"
	WriteRegStr SHCTX "${REG_APP}\Capabilities" "ApplicationIcon" "$INSTDIR\${APP_EXE},0"
	WriteRegStr SHCTX "${REG_APP}\Capabilities\FileAssociations" ".pdf" "${PROGID}"
	WriteRegStr SHCTX "Software\RegisteredApplications" "${APP_NAME}" "${REG_APP}\Capabilities"

	; Programs and Features; the uninstaller is told for whom the program was installed
	${If} $AllUsers == 1
		StrCpy $1 "/ALLUSERS"
	${Else}
		StrCpy $1 "/CURRENTUSER"
	${EndIf}
	WriteUninstaller "$INSTDIR\Uninstall.exe"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "DisplayName" "${APP_NAME}"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "DisplayVersion" "${VERSION}"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "Publisher" "${PUBLISHER}"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "DisplayIcon" "$INSTDIR\${APP_EXE},0"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "InstallLocation" "$INSTDIR"
	WriteRegStr SHCTX "${REG_UNINSTALL}" "UninstallString" '"$INSTDIR\Uninstall.exe" $1'
	WriteRegStr SHCTX "${REG_UNINSTALL}" "QuietUninstallString" '"$INSTDIR\Uninstall.exe" $1 /S'
	WriteRegDWORD SHCTX "${REG_UNINSTALL}" "NoModify" 1
	WriteRegDWORD SHCTX "${REG_UNINSTALL}" "NoRepair" 1
	${GetSize} "$INSTDIR" "/S=0K" $0 $1 $2
	WriteRegDWORD SHCTX "${REG_UNINSTALL}" "EstimatedSize" $0
SectionEnd

Section /o "$(SEC_DESKTOP)" SecDesktop
	CreateShortCut "$DESKTOP\${APP_NAME}.lnk" "$INSTDIR\${APP_EXE}"
SectionEnd

Section "$(SEC_DEFAULT)" SecDefault
	; Remember the previous program, so that uninstalling gives .pdf back to it
	ReadRegStr $0 SHCTX "Software\Classes\.pdf" ""
	${If} $0 != "${PROGID}"
		WriteRegStr SHCTX "${REG_APP}" "PreviousPdfProgID" $0
	${EndIf}
	WriteRegStr SHCTX "Software\Classes\.pdf" "" "${PROGID}"

	${If} ${AtLeastWin8}
		; Only the user can change the default program; open the page where they do it
		StrCpy $OpenDefaultAppsPage 1
	${ElseIf} ${AtLeastWinVista}
		; Windows Vista and 7 keep the user's own choice, which wins over the line above;
		; it is reset for the user running the installer
		DeleteRegKey HKCU "Software\Microsoft\Windows\CurrentVersion\Explorer\FileExts\.pdf\UserChoice"
	${EndIf}
SectionEnd

Section "-Notify"
	; Explorer shows the new icons and "Open with" entries at once
	System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd

!insertmacro MUI_FUNCTION_DESCRIPTION_BEGIN
	!insertmacro MUI_DESCRIPTION_TEXT ${SecProgram} "$(DESC_PROGRAM)"
	!insertmacro MUI_DESCRIPTION_TEXT ${SecDesktop} "$(DESC_DESKTOP)"
	!insertmacro MUI_DESCRIPTION_TEXT ${SecDefault} "$(DESC_DEFAULT)"
!insertmacro MUI_FUNCTION_DESCRIPTION_END

Function RunProgram
	; Started through Explorer, so that the program does not get the installer's
	; administrator rights (with them, dragging files from Explorer onto it would not work)
	Exec '"$WINDIR\explorer.exe" "$INSTDIR\${APP_EXE}"'
FunctionEnd

Function .onInstSuccess
	${If} $OpenDefaultAppsPage == 1
	${AndIfNot} ${Silent}
		${If} ${AtLeastWin10}
			ExecShell "open" "ms-settings:defaultapps"
		${Else}
			Exec '"$SYSDIR\control.exe" /name Microsoft.DefaultPrograms /page pageDefaultProgram\pageAdvancedSettings?pszAppName=${APP_NAME}'
		${EndIf}
	${EndIf}
FunctionEnd

; --- Uninstallation ---

Function un.onInit
	!insertmacro SelectBuild

	; Given by the uninstall entry; otherwise found by the folder
	${GetParameters} $R0
	ClearErrors
	${GetOptions} $R0 "/ALLUSERS" $R1
	${If} ${Errors}
		ClearErrors
		${GetOptions} $R0 "/CURRENTUSER" $R1
		${If} ${Errors}
			StrCpy $AllUsers 0
			ReadRegStr $0 HKLM "${REG_UNINSTALL}" "InstallLocation"
			${If} $0 == $INSTDIR
				StrCpy $AllUsers 1
			${EndIf}
		${Else}
			StrCpy $AllUsers 0
		${EndIf}
	${Else}
		StrCpy $AllUsers 1
	${EndIf}

	${If} $AllUsers == 1
		SetShellVarContext all
		; Removing it for all users needs administrator rights: run this copy of the
		; uninstaller again with them and wait for it
		!insertmacro IsAdmin
		Pop $0
		${If} $0 == 0
			StrCpy $0 "/ALLUSERS"
			${If} ${Silent}
				StrCpy $0 "$0 /S"
			${EndIf}
			ExecShellWait "runas" "$EXEPATH" '$0 _?=$INSTDIR'
			Quit
		${EndIf}
	${Else}
		SetShellVarContext current
	${EndIf}
FunctionEnd

Section "Uninstall"
	Delete /REBOOTOK "$INSTDIR\${APP_EXE}"
	Delete /REBOOTOK "$INSTDIR\pdfium.dll"
	Delete /REBOOTOK "$INSTDIR\kernelex.dll"
	Delete /REBOOTOK "$INSTDIR\RibbonPDFRUS.dll"
	Delete "$INSTDIR\LICENSE.txt"
	Delete "$INSTDIR\LICENSE-EXCEPTION.txt"
	Delete "$INSTDIR\THIRD-PARTY-NOTICES.txt"
	Delete "$INSTDIR\PDFium\licenses\*.*"
	RMDir "$INSTDIR\PDFium\licenses"
	Delete "$INSTDIR\PDFium\LICENSE"
	RMDir "$INSTDIR\PDFium"
	Delete "$INSTDIR\Uninstall.exe"
	RMDir /REBOOTOK "$INSTDIR"     ; only if empty: files the user put there stay

	Delete "$SMPROGRAMS\${APP_NAME}.lnk"
	Delete "$DESKTOP\${APP_NAME}.lnk"

	; Give .pdf back to the program it had before, if it still belongs to RibbonPDF
	ReadRegStr $0 SHCTX "Software\Classes\.pdf" ""
	${If} $0 == "${PROGID}"
		ReadRegStr $1 SHCTX "${REG_APP}" "PreviousPdfProgID"
		${If} $1 == ""
			DeleteRegValue SHCTX "Software\Classes\.pdf" ""
		${Else}
			WriteRegStr SHCTX "Software\Classes\.pdf" "" $1
		${EndIf}
	${EndIf}
	DeleteRegValue SHCTX "Software\Classes\.pdf\OpenWithProgids" "${PROGID}"
	DeleteRegKey SHCTX "Software\Classes\${PROGID}"
	DeleteRegKey SHCTX "Software\Classes\Applications\${APP_EXE}"
	DeleteRegValue SHCTX "Software\RegisteredApplications" "${APP_NAME}"
	; For the current user this key also holds the settings, asked about below
	DeleteRegKey SHCTX "${REG_APP}\Capabilities"
	DeleteRegValue SHCTX "${REG_APP}" "PreviousPdfProgID"
	DeleteRegKey /ifempty SHCTX "${REG_APP}"
	DeleteRegKey SHCTX "${REG_UNINSTALL}"

	; The settings of the user running the uninstaller
	MessageBox MB_YESNO|MB_ICONQUESTION "$(MSG_REMOVE_SETTINGS)" /SD IDNO IDNO keepSettings
		DeleteRegKey HKCU "${REG_SETTINGS}"
	keepSettings:

	System::Call 'shell32::SHChangeNotify(i 0x08000000, i 0, p 0, p 0)'
SectionEnd
