; Assisted NSIS setup hooks for Ants & Uncles (Issue #211):
; - Per-user assisted wizard with install directory picker (via package.json build.nsis)
; - Individual Desktop shortcut toggles for:
;     1. "Ants & Uncles" (Electron online hub & lobbies)
;     2. "Ants" (direct launch of bundled native 3D game binary with --data-root)
; - Persisted shortcut preferences across silent electron-updater (/S) upgrades
; - Finish page mutually-exclusive launch choice: Ants & Uncles, Ants, or neither

!ifndef BUILD_UNINSTALLER
  Var CreateHubDesktopShortcut
  Var CreateGameDesktopShortcut
  Var ShortcutsPageVisited
  Var ShortcutsPageDialog
  Var ShortcutsPageIntro
  Var ShortcutsPageHubCheckbox
  Var ShortcutsPageGameCheckbox
  Var ShortcutsPageNote
  Var FinishPageIntro
  Var FinishLaunchHub
  Var FinishLaunchGame
  Var FinishLaunchNone
!endif

!macro customInit
  StrCpy $ShortcutsPageVisited "0"
  StrCpy $CreateHubDesktopShortcut ""
  StrCpy $CreateGameDesktopShortcut ""

  ; Read persisted preferences BEFORE Section "install" runs uninstallOldVersion,
  ; because uninstaller.nsh removes ${INSTALL_REGISTRY_KEY} during upgrades.
  ReadRegStr $CreateHubDesktopShortcut SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut"
  ReadRegStr $CreateGameDesktopShortcut SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut"

  ${If} $CreateHubDesktopShortcut == ""
    ReadRegStr $CreateHubDesktopShortcut HKCU "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut"
  ${EndIf}
  ${If} $CreateGameDesktopShortcut == ""
    ReadRegStr $CreateGameDesktopShortcut HKCU "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut"
  ${EndIf}

  ${If} ${isNoDesktopShortcut}
    StrCpy $CreateHubDesktopShortcut "0"
    StrCpy $CreateGameDesktopShortcut "0"
  ${Else}
    ; Detect upgrades from pre-wizard installers that did not store shortcut preferences yet.
    ReadRegStr $R0 SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "InstallLocation"
    ${If} $R0 == ""
      ReadRegStr $R0 HKCU "${INSTALL_REGISTRY_KEY}" "InstallLocation"
    ${EndIf}

    ${If} $CreateHubDesktopShortcut != "0"
    ${AndIf} $CreateHubDesktopShortcut != "1"
      ${If} ${isUpdated}
        ${If} ${FileExists} "$DESKTOP\${SHORTCUT_NAME}.lnk"
          StrCpy $CreateHubDesktopShortcut "1"
        ${Else}
          StrCpy $CreateHubDesktopShortcut "0"
        ${EndIf}
      ${ElseIf} ${Silent}
      ${AndIf} $R0 != ""
        ${If} ${FileExists} "$DESKTOP\${SHORTCUT_NAME}.lnk"
          StrCpy $CreateHubDesktopShortcut "1"
        ${Else}
          StrCpy $CreateHubDesktopShortcut "0"
        ${EndIf}
      ${Else}
        StrCpy $CreateHubDesktopShortcut "1"
      ${EndIf}
    ${EndIf}

    ${If} $CreateGameDesktopShortcut != "0"
    ${AndIf} $CreateGameDesktopShortcut != "1"
      ${If} ${isUpdated}
        ${If} ${FileExists} "$DESKTOP\Ants.lnk"
          StrCpy $CreateGameDesktopShortcut "1"
        ${Else}
          StrCpy $CreateGameDesktopShortcut "0"
        ${EndIf}
      ${ElseIf} ${Silent}
      ${AndIf} $R0 != ""
        ${If} ${FileExists} "$DESKTOP\Ants.lnk"
          StrCpy $CreateGameDesktopShortcut "1"
        ${Else}
          StrCpy $CreateGameDesktopShortcut "0"
        ${EndIf}
      ${Else}
        StrCpy $CreateGameDesktopShortcut "1"
      ${EndIf}
    ${EndIf}
  ${EndIf}
!macroend

!macro customPageAfterChangeDir
  !include "nsDialogs.nsh"

  ; Use raw Page custom so assistedInstaller.nsh's MUI_PAGE_CUSTOMFUNCTION_PRE (instFilesPre)
  ; remains attached to the following MUI_PAGE_INSTFILES page.
  Page custom ShortcutsPageCreate ShortcutsPageLeave

  Function ShortcutsPageCreate
    ${If} ${isUpdated}
      Abort
    ${EndIf}

    !insertmacro MUI_HEADER_TEXT "Desktop Shortcuts" "Choose which desktop shortcuts to create."

    nsDialogs::Create 1018
    Pop $ShortcutsPageDialog
    ${If} $ShortcutsPageDialog == error
      Abort
    ${EndIf}

    ; If the user changed install scope before visiting this page, refresh from that context if present.
    ${If} $ShortcutsPageVisited != "1"
    ${AndIfNot} ${isNoDesktopShortcut}
      ReadRegStr $R0 SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut"
      ${If} $R0 == "0"
      ${OrIf} $R0 == "1"
        StrCpy $CreateHubDesktopShortcut $R0
      ${EndIf}
      ReadRegStr $R0 SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut"
      ${If} $R0 == "0"
      ${OrIf} $R0 == "1"
        StrCpy $CreateGameDesktopShortcut $R0
      ${EndIf}
    ${EndIf}

    ${NSD_CreateLabel} 0u 0u 300u 24u "Select the desktop shortcuts you would like Setup to create. Start Menu shortcuts for both apps are always created."
    Pop $ShortcutsPageIntro

    ${NSD_CreateCheckbox} 10u 32u 280u 14u "Create Desktop shortcut for Ants && Uncles (Online Hub && Lobbies)"
    Pop $ShortcutsPageHubCheckbox
    ${If} $CreateHubDesktopShortcut == "1"
      ${NSD_Check} $ShortcutsPageHubCheckbox
    ${EndIf}

    ${NSD_CreateCheckbox} 10u 54u 280u 14u "Create Desktop shortcut for Ants (Direct Native 3D Game)"
    Pop $ShortcutsPageGameCheckbox
    ${If} $CreateGameDesktopShortcut == "1"
      ${NSD_Check} $ShortcutsPageGameCheckbox
    ${EndIf}

    ${NSD_CreateLabel} 0u 84u 300u 24u "Your shortcut choices are saved and preserved during future automatic updates."
    Pop $ShortcutsPageNote

    nsDialogs::Show
  FunctionEnd

  Function ShortcutsPageLeave
    StrCpy $ShortcutsPageVisited "1"

    ${NSD_GetState} $ShortcutsPageHubCheckbox $R0
    ${If} $R0 == ${BST_CHECKED}
      StrCpy $CreateHubDesktopShortcut "1"
    ${Else}
      StrCpy $CreateHubDesktopShortcut "0"
    ${EndIf}

    ${NSD_GetState} $ShortcutsPageGameCheckbox $R0
    ${If} $R0 == ${BST_CHECKED}
      StrCpy $CreateGameDesktopShortcut "1"
    ${Else}
      StrCpy $CreateGameDesktopShortcut "0"
    ${EndIf}
  FunctionEnd
!macroend

!macro customInstall
  ; Persist desktop shortcut preferences for future silent electron-updater (/S) upgrades.
  WriteRegStr SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut" "$CreateHubDesktopShortcut"
  WriteRegStr SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut" "$CreateGameDesktopShortcut"

  ; Create or remove Desktop shortcut for "Ants & Uncles" (Electron online hub)
  ${If} $CreateHubDesktopShortcut == "1"
  ${AndIfNot} ${isNoDesktopShortcut}
    SetOutPath "$INSTDIR"
    CreateShortCut "$newDesktopLink" "$appExe" "" "$appExe" 0 "" "" "${APP_DESCRIPTION}"
    ClearErrors
    WinShell::SetLnkAUMI "$newDesktopLink" "${APP_ID}"
  ${Else}
    WinShell::UninstShortcut "$newDesktopLink"
    Delete "$newDesktopLink"
  ${EndIf}

  ; Always create Start Menu shortcut for "Ants" (direct native 3D game),
  ; and create or remove Desktop shortcut according to user choice.
  SetOutPath "$INSTDIR\resources"
  CreateShortcut "$SMPROGRAMS\Ants.lnk" "$INSTDIR\resources\bin\ants.exe" '--data-root "$INSTDIR\resources"' "$INSTDIR\resources\assets\ui_3d\ants_3d.ico"
  ${If} $CreateGameDesktopShortcut == "1"
  ${AndIfNot} ${isNoDesktopShortcut}
    CreateShortcut "$DESKTOP\Ants.lnk" "$INSTDIR\resources\bin\ants.exe" '--data-root "$INSTDIR\resources"' "$INSTDIR\resources\assets\ui_3d\ants_3d.ico"
  ${Else}
    Delete "$DESKTOP\Ants.lnk"
  ${EndIf}
  SetOutPath "$INSTDIR"

  ; Refresh Windows desktop shell icons
  System::Call 'shell32::SHChangeNotify(i 0x8000000, i 0, i 0, i 0)'
!macroend

!macro customFinishPage
  !define MUI_FINISHPAGE_NOREBOOTSUPPORT
  !define MUI_PAGE_CUSTOMFUNCTION_SHOW FinishPageShow
  !define MUI_PAGE_CUSTOMFUNCTION_LEAVE FinishPageLeave
  !insertmacro MUI_PAGE_FINISH

  Function FinishPageShow
    ; Replace the full-height default text label with a compact subtitle + 3-way launch radio group.
    ShowWindow $mui.FinishPage.Text ${SW_HIDE}

    ${NSD_CreateLabel} 120u 45u 195u 38u "Ants && Uncles has been installed on your computer.$\r$\n$\r$\nChoose what to open when Setup closes:"
    Pop $FinishPageIntro
    SetCtlColors $FinishPageIntro "${MUI_TEXTCOLOR}" "${MUI_BGCOLOR}"

    ${NSD_CreateRadioButton} 120u 92u 195u 14u "Launch Ants && Uncles (Online Hub && Lobbies)"
    Pop $FinishLaunchHub
    ${NSD_AddStyle} $FinishLaunchHub ${WS_GROUP}
    SetCtlColors $FinishLaunchHub "${MUI_TEXTCOLOR}" "${MUI_BGCOLOR}"

    ${NSD_CreateRadioButton} 120u 112u 195u 14u "Launch Ants (Direct Native 3D Game)"
    Pop $FinishLaunchGame
    SetCtlColors $FinishLaunchGame "${MUI_TEXTCOLOR}" "${MUI_BGCOLOR}"

    ${NSD_CreateRadioButton} 120u 132u 195u 14u "Do not launch anything now"
    Pop $FinishLaunchNone
    SetCtlColors $FinishLaunchNone "${MUI_TEXTCOLOR}" "${MUI_BGCOLOR}"

    ${NSD_Check} $FinishLaunchHub
    ${NSD_SetFocus} $FinishLaunchHub

    !ifndef MUI_FORCECLASSICCONTROLS
      ${If} ${IsHighContrastModeActive}
    !endif
        System::Call 'UXTHEME::SetWindowTheme(p$FinishLaunchHub,w" ",w" ")'
        System::Call 'UXTHEME::SetWindowTheme(p$FinishLaunchGame,w" ",w" ")'
        System::Call 'UXTHEME::SetWindowTheme(p$FinishLaunchNone,w" ",w" ")'
    !ifndef MUI_FORCECLASSICCONTROLS
      ${EndIf}
    !endif
  FunctionEnd

  Function FinishPageLeave
    ; Never launch from the finish page in silent mode (electron-updater uses /S + --force-run).
    ${If} ${Silent}
      Return
    ${EndIf}

    ${NSD_GetState} $FinishLaunchHub $R0
    ${If} $R0 == ${BST_CHECKED}
      ${If} ${isUpdated}
        StrCpy $1 "--updated"
      ${Else}
        StrCpy $1 ""
      ${EndIf}
      ${StdUtils.ExecShellAsUser} $0 "$launchLink" "open" "$1"
      Return
    ${EndIf}

    ${NSD_GetState} $FinishLaunchGame $R0
    ${If} $R0 == ${BST_CHECKED}
      ${If} ${FileExists} "$SMPROGRAMS\Ants.lnk"
        ${StdUtils.ExecShellAsUser} $0 "$SMPROGRAMS\Ants.lnk" "open" ""
      ${Else}
        ${StdUtils.ExecShellAsUser} $0 "$INSTDIR\resources\bin\ants.exe" "open" '--data-root "$INSTDIR\resources"'
      ${EndIf}
      Return
    ${EndIf}
  FunctionEnd
!macroend

!macro customUnInstall
  ${IfNot} ${isKeepShortcuts}
    WinShell::UninstShortcut "$oldDesktopLink"
    Delete "$oldDesktopLink"
    WinShell::UninstShortcut "$newDesktopLink"
    Delete "$newDesktopLink"
    Delete "$DESKTOP\Ants.lnk"
    Delete "$SMPROGRAMS\Ants.lnk"
  ${EndIf}
!macroend
