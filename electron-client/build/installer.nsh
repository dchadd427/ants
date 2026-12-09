; Custom NSIS hooks for dual Windows shortcuts:
; - "Ants & Uncles" (default Electron desktop hub shortcut created by electron-builder)
; - "Ants" (direct launch of bundled native C++ binary with packaged resources)

!macro customInstall
  SetOutPath "$INSTDIR\resources"
  CreateShortcut "$DESKTOP\Ants.lnk" "$INSTDIR\resources\bin\ants.exe" '--data-root "$INSTDIR\resources"' "$INSTDIR\resources\assets\ui_3d\ants_3d.ico"
  CreateShortcut "$SMPROGRAMS\Ants.lnk" "$INSTDIR\resources\bin\ants.exe" '--data-root "$INSTDIR\resources"' "$INSTDIR\resources\assets\ui_3d\ants_3d.ico"
  SetOutPath "$INSTDIR"
!macroend

!macro customUnInstall
  Delete "$DESKTOP\Ants.lnk"
  Delete "$SMPROGRAMS\Ants.lnk"
!macroend
