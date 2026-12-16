'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const CLIENT_DIR = path.resolve(__dirname, '..');

function readClient(relPath) {
  return fs.readFileSync(path.join(CLIENT_DIR, relPath), 'utf8');
}

function extractMacro(nsh, name) {
  const re = new RegExp(`!macro\\s+${name}\\b([\\s\\S]*?)!macroend`, 'm');
  const match = nsh.match(re);
  assert.ok(match, `Expected !macro ${name} ... !macroend in build/installer.nsh`);
  return match[1];
}

test('Issue #211: package.json configures assisted NSIS wizard with install directory picker and wizard-owned desktop shortcuts', () => {
  const pkg = JSON.parse(readClient('package.json'));
  const nsis = pkg.build && pkg.build.nsis;
  assert.ok(nsis && typeof nsis === 'object', 'build.nsis must be configured');
  assert.equal(nsis.oneClick, false, 'oneClick must be false to show assisted wizard');
  assert.equal(nsis.allowToChangeInstallationDirectory, true, 'allowToChangeInstallationDirectory must be true');
  assert.equal(nsis.perMachine, false, 'perMachine must be false so per-user install stays default without forced UAC');
  assert.equal(nsis.createDesktopShortcut, false, 'createDesktopShortcut must be false so custom wizard toggles both desktop shortcuts without duplicates');
  assert.equal(nsis.createStartMenuShortcut, true, 'createStartMenuShortcut must stay true');
  assert.equal(nsis.runAfterFinish, true, 'runAfterFinish must stay true so electron-updater silent /S --force-run works');
  assert.equal(nsis.include, 'build/installer.nsh', 'include must point to build/installer.nsh');
});

test('Issue #211: installer.nsh guards installer-only Var declarations and balances all NSIS directives', () => {
  const nsh = readClient('build/installer.nsh');

  // Every Var declaration must live inside !ifndef BUILD_UNINSTALLER so the uninstaller build pass has zero unused vars.
  const uninstGuard = nsh.match(/!ifndef\s+BUILD_UNINSTALLER([\s\S]*?)!endif/);
  assert.ok(uninstGuard, 'Installer-only Var declarations must be wrapped in !ifndef BUILD_UNINSTALLER');
  const outsideGuard = nsh.replace(/!ifndef\s+BUILD_UNINSTALLER[\s\S]*?!endif/, '');
  assert.doesNotMatch(outsideGuard, /^\s*Var\s+/m, 'No unguarded top-level Var declarations allowed outside !ifndef BUILD_UNINSTALLER');

  for (const v of [
    'CreateHubDesktopShortcut',
    'CreateGameDesktopShortcut',
    'ShortcutsPageDialog',
    'ShortcutsPageHubCheckbox',
    'ShortcutsPageGameCheckbox',
    'FinishLaunchHub',
    'FinishLaunchGame',
    'FinishLaunchNone',
  ]) {
    assert.ok(uninstGuard[1].includes(`Var ${v}`), `Expected Var ${v} inside !ifndef BUILD_UNINSTALLER`);
  }

  // Balanced !macro / !macroend, !if* / !endif, and ${If} / ${EndIf}
  const macroOpens = (nsh.match(/^\s*!macro\s+/gm) || []).length;
  const macroCloses = (nsh.match(/^\s*!macroend\b/gm) || []).length;
  assert.equal(macroOpens, macroCloses, '!macro and !macroend counts must match');
  assert.equal(macroOpens, 5, 'Expected exactly 5 custom macros (customInit, customPageAfterChangeDir, customInstall, customFinishPage, customUnInstall)');

  const preprocOpens = (nsh.match(/^\s*!if(?:def|ndef)?\b/gm) || []).length;
  const preprocCloses = (nsh.match(/^\s*!endif\b/gm) || []).length;
  assert.equal(preprocOpens, preprocCloses, 'Preprocessor !if* and !endif counts must match');

  const logicOpens = (nsh.match(/\$\{If(?:Not)?\}/g) || []).length;
  const logicCloses = (nsh.match(/\$\{EndIf\}/g) || []).length;
  assert.equal(logicOpens, logicCloses, 'LogicLib ${If}/${IfNot} and ${EndIf} counts must match');
});

test('Issue #211: customInit loads persisted shortcut preferences before uninstallOldVersion and respects silent upgrades', () => {
  const nsh = readClient('build/installer.nsh');
  const initBody = extractMacro(nsh, 'customInit');

  assert.ok(
    initBody.includes('ReadRegStr $CreateHubDesktopShortcut SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut"'),
    'customInit must read persisted CreateHubDesktopShortcut from SHELL_CONTEXT'
  );
  assert.ok(
    initBody.includes('ReadRegStr $CreateGameDesktopShortcut SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut"'),
    'customInit must read persisted CreateGameDesktopShortcut from SHELL_CONTEXT'
  );
  assert.ok(
    initBody.includes('ReadRegStr $CreateHubDesktopShortcut HKCU "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut"'),
    'customInit must include HKCU fallback for CreateHubDesktopShortcut'
  );
  assert.ok(
    initBody.includes('${If} ${isNoDesktopShortcut}'),
    'customInit must honor --no-desktop-shortcut CLI flag'
  );
  assert.ok(
    initBody.includes('${If} ${isUpdated}') && initBody.includes('${ElseIf} ${Silent}'),
    'customInit must preserve existing desktop shortcuts on legacy --updated or /S upgrades without recreating deleted ones'
  );
  assert.ok(
    initBody.includes('${FileExists} "$DESKTOP\\${SHORTCUT_NAME}.lnk"') && initBody.includes('${FileExists} "$DESKTOP\\Ants.lnk"'),
    'customInit must inspect both desktop shortcuts on legacy upgrades'
  );
});

test('Issue #211: customPageAfterChangeDir renders individual desktop shortcut checkboxes without clobbering instFilesPre', () => {
  const nsh = readClient('build/installer.nsh');
  const pageBody = extractMacro(nsh, 'customPageAfterChangeDir');

  assert.ok(
    pageBody.includes('Page custom ShortcutsPageCreate ShortcutsPageLeave'),
    'customPageAfterChangeDir must use raw Page custom so MUI_PAGE_CUSTOMFUNCTION_PRE stays attached to MUI_PAGE_INSTFILES'
  );
  assert.doesNotMatch(
    pageBody,
    /^\s*!define\s+MUI_PAGE_CUSTOMFUNCTION_PRE\b/m,
    'customPageAfterChangeDir must not overwrite assistedInstaller.nsh MUI_PAGE_CUSTOMFUNCTION_PRE'
  );
  assert.ok(
    pageBody.includes('${If} ${isUpdated}') && pageBody.includes('Abort'),
    'ShortcutsPageCreate must skip itself during --updated flows'
  );
  assert.ok(
    pageBody.includes('${NSD_CreateCheckbox}') && pageBody.includes('Ants && Uncles (Online Hub && Lobbies)'),
    'Shortcuts page must offer a checkbox for Ants & Uncles desktop shortcut'
  );
  assert.ok(
    pageBody.includes('Ants (Direct Native 3D Game)'),
    'Shortcuts page must offer a checkbox for Ants desktop shortcut'
  );
  assert.ok(
    pageBody.includes('${NSD_GetState} $ShortcutsPageHubCheckbox') && pageBody.includes('${NSD_GetState} $ShortcutsPageGameCheckbox'),
    'ShortcutsPageLeave must read both checkbox states'
  );
});

test('Issue #211: customInstall persists shortcut preferences and conditionally manages both desktop shortcuts', () => {
  const nsh = readClient('build/installer.nsh');
  const installBody = extractMacro(nsh, 'customInstall');

  assert.ok(
    installBody.includes('WriteRegStr SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateHubDesktopShortcut" "$CreateHubDesktopShortcut"'),
    'customInstall must persist CreateHubDesktopShortcut to registry'
  );
  assert.ok(
    installBody.includes('WriteRegStr SHELL_CONTEXT "${INSTALL_REGISTRY_KEY}" "CreateGameDesktopShortcut" "$CreateGameDesktopShortcut"'),
    'customInstall must persist CreateGameDesktopShortcut to registry'
  );
  assert.ok(
    installBody.includes('CreateShortCut "$newDesktopLink" "$appExe"') && installBody.includes('WinShell::SetLnkAUMI "$newDesktopLink" "${APP_ID}"'),
    'customInstall must create Ants & Uncles desktop shortcut with AppUserModelId when enabled'
  );
  assert.ok(
    installBody.includes('Delete "$newDesktopLink"'),
    'customInstall must remove Ants & Uncles desktop shortcut when unchecked'
  );
  assert.ok(
    installBody.includes('CreateShortcut "$SMPROGRAMS\\Ants.lnk" "$INSTDIR\\resources\\bin\\ants.exe" \'--data-root "$INSTDIR\\resources"\' "$INSTDIR\\resources\\assets\\ui_3d\\ants_3d.ico"'),
    'customInstall must always create Start Menu Ants.lnk'
  );
  assert.ok(
    installBody.includes('CreateShortcut "$DESKTOP\\Ants.lnk" "$INSTDIR\\resources\\bin\\ants.exe" \'--data-root "$INSTDIR\\resources"\' "$INSTDIR\\resources\\assets\\ui_3d\\ants_3d.ico"'),
    'customInstall must create Desktop Ants.lnk when enabled'
  );
  assert.ok(
    installBody.includes('Delete "$DESKTOP\\Ants.lnk"'),
    'customInstall must remove Desktop Ants.lnk when unchecked'
  );
});

test('Issue #211: customFinishPage offers mutually-exclusive launch choice (Ants & Uncles, Ants, or neither) and skips silent mode', () => {
  const nsh = readClient('build/installer.nsh');
  const finishBody = extractMacro(nsh, 'customFinishPage');

  assert.ok(finishBody.includes('!define MUI_FINISHPAGE_NOREBOOTSUPPORT'), 'customFinishPage must disable reboot prompt');
  assert.ok(finishBody.includes('!insertmacro MUI_PAGE_FINISH'), 'customFinishPage must insert MUI_PAGE_FINISH');
  assert.ok(finishBody.includes('ShowWindow $mui.FinishPage.Text ${SW_HIDE}'), 'FinishPageShow must hide full-height default text so radio hit-targets never overlap');

  const radios = finishBody.match(/\$\{NSD_CreateRadioButton\}/g) || [];
  assert.equal(radios.length, 3, 'Finish page must render exactly 3 mutually-exclusive radio choices');
  assert.ok(finishBody.includes('${NSD_AddStyle} $FinishLaunchHub ${WS_GROUP}'), 'First radio button must start a WS_GROUP');
  assert.ok(finishBody.includes('Launch Ants && Uncles (Online Hub && Lobbies)'), 'Finish page must include Launch Ants & Uncles option');
  assert.ok(finishBody.includes('Launch Ants (Direct Native 3D Game)'), 'Finish page must include Launch Ants option');
  assert.ok(finishBody.includes('Do not launch anything now'), 'Finish page must include Do not launch option');
  assert.ok(finishBody.includes('${NSD_Check} $FinishLaunchHub'), 'Launch Ants & Uncles should be default selected');

  assert.ok(finishBody.includes('${If} ${Silent}') && finishBody.includes('Return'), 'FinishPageLeave must strictly guard against silent mode');
  assert.ok(finishBody.includes('${StdUtils.ExecShellAsUser} $0 "$launchLink" "open" "$1"'), 'FinishPageLeave must launch Ants & Uncles non-elevated via StdUtils.ExecShellAsUser');
  assert.ok(finishBody.includes('${StdUtils.ExecShellAsUser} $0 "$SMPROGRAMS\\Ants.lnk" "open" ""'), 'FinishPageLeave must launch Ants non-elevated via Start Menu shortcut');
  assert.ok(finishBody.includes('${StdUtils.ExecShellAsUser} $0 "$INSTDIR\\resources\\bin\\ants.exe" "open" \'--data-root "$INSTDIR\\resources"\''), 'FinishPageLeave must keep direct ants.exe fallback with --data-root');
});

test('Issue #211: customUnInstall removes both desktop shortcuts and Start Menu Ants shortcut unless --keep-shortcuts is set', () => {
  const nsh = readClient('build/installer.nsh');
  const uninstBody = extractMacro(nsh, 'customUnInstall');

  assert.ok(uninstBody.includes('${IfNot} ${isKeepShortcuts}'), 'customUnInstall must respect --keep-shortcuts during upgrades');
  assert.ok(uninstBody.includes('WinShell::UninstShortcut "$oldDesktopLink"') && uninstBody.includes('Delete "$oldDesktopLink"'), 'customUnInstall must clean up $oldDesktopLink');
  assert.ok(uninstBody.includes('WinShell::UninstShortcut "$newDesktopLink"') && uninstBody.includes('Delete "$newDesktopLink"'), 'customUnInstall must clean up $newDesktopLink');
  assert.ok(uninstBody.includes('Delete "$DESKTOP\\Ants.lnk"'), 'customUnInstall must delete Desktop Ants.lnk');
  assert.ok(uninstBody.includes('Delete "$SMPROGRAMS\\Ants.lnk"'), 'customUnInstall must delete Start Menu Ants.lnk');
});
