'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const modalsSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'ui_modals.js'), 'utf8');
const settingsIni = require(path.join(CLIENT_DIR, 'src', 'settings_ini'));

class SelectNode {
  constructor(id, tag = 'div') {
    this.id = id;
    this.tagName = tag.toUpperCase();
    this.value = '';
    this.textContent = '';
    this.placeholder = '';
    this.disabled = false;
    this.selected = false;
    this.dataset = {};
    this.attributes = {};
    this.style = {};
    this.listeners = {};
    this.childNodes = [];
    this._classes = new Set();
    this.classList = {
      add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
      remove: (...ns) => ns.forEach((n) => this._classes.delete(n)),
      toggle: (n, force) => {
        const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
        if (on) this._classes.add(n);
        else this._classes.delete(n);
        return on;
      },
      contains: (n) => this._classes.has(n),
    };
  }
  get firstChild() { return this.childNodes[0] || null; }
  appendChild(c) { this.childNodes.push(c); return c; }
  removeChild(c) {
    const i = this.childNodes.indexOf(c);
    if (i >= 0) this.childNodes.splice(i, 1);
    return c;
  }
  setAttribute(k, v) { this.attributes[k] = String(v); }
  getAttribute(k) { return this.attributes[k]; }
  addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
  dispatch(type, ev) {
    for (const fn of this.listeners[type] || []) {
      fn({ target: this, preventDefault: () => {}, ...(ev || {}) });
    }
  }
  click() { this.dispatch('click'); }
  querySelectorAll(sel) {
    const cls = sel.startsWith('.') ? sel.slice(1) : '';
    return this.childNodes.filter((c) => !cls || c.classList.contains(cls));
  }
}

function mountSettingsModal({ displays, initialSettings, iniPath }) {
  const domById = new Map();
  const ensureNode = (id, tag) => {
    if (!domById.has(id)) domById.set(id, new SelectNode(id, tag));
    return domById.get(id);
  };
  for (const id of [
    'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
    'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
    'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
    'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
    'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize', 'toggleMapZoom',
    'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'setChatFilterGroup', 'toggleInGameChat', 'setPlayerName',
    'settingsAppVersion', 'settingsOverlay', 'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings',
    'btnResetSettings', 'guestWelcomeOverlay', 'guestWelcomeModal', 'guestWelcomeAvatar', 'guestWelcomeName',
    'guestWelcomeContinueName', 'btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeContinue',
    'btnCloseHostPrompt', 'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'hostRoomTitleInput',
  ]) {
    ensureNode(id);
  }
  const modeGroup = ensureNode('setDisplayModeGroup');
  for (const mode of ['windowed', 'borderless', 'fullscreen']) {
    const btn = new SelectNode(`mode_${mode}`, 'button');
    btn.classList.add('seg-btn');
    btn.dataset.value = mode;
    modeGroup.appendChild(btn);
  }

  const modalsWin = {
    document: {
      documentElement: { dataset: {} },
      getElementById: (id) => domById.get(id) || null,
      createElement: (tag) => new SelectNode('', tag),
    },
    addEventListener: () => {},
  };
  modalsWin.window = modalsWin;
  vm.runInNewContext(modalsSrc, modalsWin);

  let savedClient = {
    playerName: 'Player',
    theme: 'colony-obsidian',
    displayMode: 'windowed',
    resolution: '1920x1080',
    displayIndex: 0,
    graphicsQuality: 'high',
    shadows: true,
    zoomEnabled: true,
    showFps: false,
    showPing: false,
    autoMinimizeOnLaunch: true,
    closeAction: 'ask',
    ...(initialSettings || {}),
  };

  const ctrl = modalsWin.AntsModals.createModalsController({
    platform: {
      isElectron: true,
      APP_VERSION: '0.24.3',
      DEFAULT_SETTINGS: { ...savedClient },
      DEFAULT_GAME_SETTINGS: { ...settingsIni.DEFAULT_GAME_SETTINGS },
      loadGameSettings: async () => settingsIni.loadGameSettingsIni(iniPath),
      saveGameSettings: async (patch) => settingsIni.saveGameSettingsIni(iniPath, patch),
      saveSettings: async (patch) => {
        savedClient = { ...savedClient, ...patch };
        return savedClient;
      },
    },
    showToast: () => {},
    getSettings: () => savedClient,
    getPlatformInfo: () => ({ appVersion: '0.24.3', displays }),
    isHubOnline: () => true,
    isDiscordSignedIn: () => false,
    openUnifiedLobby: () => {},
    triggerDiscordLogin: async () => false,
    onSettingsSaved: (next) => { savedClient = { ...savedClient, ...next }; },
  });
  ctrl.wireModalEvents();
  return {
    ctrl,
    $: ensureNode,
    AntsModals: modalsWin.AntsModals,
    getSavedClient: () => savedClient,
  };
}

test('buildResolutionOptions marks preset native resolution cleanly without altering option values', () => {
  const ctx = mountSettingsModal({ displays: [], iniPath: '' });
  const { options, selectedValue } = ctx.AntsModals.buildResolutionOptions(
    { index: 0, width: 1920, height: 1080 },
    '1920x1080'
  );
  assert.equal(selectedValue, '1920x1080');
  const nativeOpts = options.filter((o) => o.isNative);
  assert.equal(nativeOpts.length, 1);
  assert.equal(nativeOpts[0].value, '1920x1080');
  assert.equal(nativeOpts[0].label, '1920 \u00d7 1080 (Native)');
  // Non-native presets keep their normal labels
  const qhd = options.find((o) => o.value === '2560x1440');
  assert.ok(qhd && qhd.label === '2560 \u00d7 1440 (QHD)' && !qhd.isNative);
  // Every option value is strictly WxH
  for (const o of options) {
    assert.match(o.value, /^\d+x\d+$/);
  }
});

test('buildResolutionOptions inserts non-preset native resolutions (Retina & ultrawide) in ascending pixel-area order', () => {
  const ctx = mountSettingsModal({ displays: [], iniPath: '' });

  // MacBook Retina 1512x982 -> sits between 1600x900 (1.44M) and 1920x1080 (2.07M)
  const macRes = ctx.AntsModals.buildResolutionOptions(
    { index: 0, width: 1512, height: 982 },
    '1512x982'
  );
  assert.equal(macRes.selectedValue, '1512x982');
  const macIdx = macRes.options.findIndex((o) => o.value === '1512x982');
  const hdPlusIdx = macRes.options.findIndex((o) => o.value === '1600x900');
  const fhdIdx = macRes.options.findIndex((o) => o.value === '1920x1080');
  assert.ok(hdPlusIdx >= 0 && macIdx === hdPlusIdx + 1 && fhdIdx === macIdx + 1);
  assert.equal(macRes.options[macIdx].label, '1512 \u00d7 982 (Native)');
  assert.equal(macRes.options[fhdIdx].label, '1920 \u00d7 1080 (Full HD)');

  // Ultrawide 3440x1440 -> sits between 2560x1440 (3.69M) and 3840x2160 (8.29M)
  const uwRes = ctx.AntsModals.buildResolutionOptions(
    { index: 1, width: 3440, height: 1440 },
    '1512x982'
  );
  assert.equal(uwRes.selectedValue, '1512x982', 'preserves previously selected custom resolution');
  const uwIdx = uwRes.options.findIndex((o) => o.value === '3440x1440');
  const qhdIdx = uwRes.options.findIndex((o) => o.value === '2560x1440');
  const uhdIdx = uwRes.options.findIndex((o) => o.value === '3840x2160');
  assert.ok(qhdIdx >= 0 && uwIdx === qhdIdx + 1 && uhdIdx === uwIdx + 1);
  assert.equal(uwRes.options[uwIdx].label, '3440 \u00d7 1440 (Native)');
  const keptCustom = uwRes.options.find((o) => o.value === '1512x982');
  assert.ok(keptCustom && keptCustom.label === '1512 \u00d7 982' && !keptCustom.isNative);

  // Unknown display -> zero options falsely tagged (Native)
  const unknownRes = ctx.AntsModals.buildResolutionOptions(null, '1920x1080');
  assert.equal(unknownRes.options.filter((o) => o.label.includes('(Native)')).length, 0);
});

test('Settings modal switches (Native) marker live when changing #setMonitor and persists clean WxH to settings.ini', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-native-res-modal-'));
  const iniPath = path.join(tmpDir, 'settings.ini');
  try {
    settingsIni.saveGameSettingsIni(iniPath, { displayMode: 'windowed', resolution: '1512x982' });
    const displays = [
      { index: 0, id: 1, label: 'Built-in Retina', width: 1512, height: 982, scaleFactor: 2, primary: true },
      { index: 1, id: 2, label: 'Ultrawide Monitor', width: 3440, height: 1440, scaleFactor: 1, primary: false },
      { index: 2, id: 3, label: 'FHD Secondary', width: 1920, height: 1080, scaleFactor: 1, primary: false },
    ];
    const h = mountSettingsModal({
      displays,
      initialSettings: { displayMode: 'windowed', resolution: '1512x982', displayIndex: 0 },
      iniPath,
    });

    await h.ctrl.openSettingsModal('video');
    const resSelect = h.$('setResolution');
    const monSelect = h.$('setMonitor');

    // Monitor 0 active: 1512x982 is marked (Native) and selected
    assert.equal(monSelect.value, '0');
    assert.equal(resSelect.value, '1512x982');
    let nativeOpts = resSelect.childNodes.filter((o) => o.textContent.includes('(Native)'));
    assert.equal(nativeOpts.length, 1);
    assert.equal(nativeOpts[0].value, '1512x982');
    assert.equal(nativeOpts[0].textContent, '1512 \u00d7 982 (Native)');

    // Switch #setMonitor to Monitor 1 (3440x1440): (Native) moves to 3440x1440, old 1512x982 preserved without (Native)
    monSelect.value = '1';
    monSelect.dispatch('change');
    nativeOpts = resSelect.childNodes.filter((o) => o.textContent.includes('(Native)'));
    assert.equal(nativeOpts.length, 1);
    assert.equal(nativeOpts[0].value, '3440x1440');
    assert.equal(nativeOpts[0].textContent, '3440 \u00d7 1440 (Native)');
    assert.equal(resSelect.value, '1512x982', 'switching monitor never blanks out previously chosen resolution');
    const oldMacOpt = resSelect.childNodes.find((o) => o.value === '1512x982');
    assert.ok(oldMacOpt && oldMacOpt.textContent === '1512 \u00d7 982');

    // Select 3440x1440 and switch Display mode (triggers populateSettingsForm) -> keeps Monitor 1 & 3440x1440!
    resSelect.value = '3440x1440';
    resSelect.dispatch('change');
    h.$('setDisplayModeGroup').childNodes[2].click(); // Fullscreen
    assert.equal(monSelect.value, '1');
    assert.equal(resSelect.value, '3440x1440');
    nativeOpts = resSelect.childNodes.filter((o) => o.textContent.includes('(Native)'));
    assert.equal(nativeOpts.length, 1);
    assert.equal(nativeOpts[0].value, '3440x1440');

    // Save -> settings.ini & client config store strictly "3440x1440" (never "(Native)")
    await h.$('btnSaveSettings').listeners.click[0]();
    const rawIni = fs.readFileSync(iniPath, 'utf8');
    assert.ok(rawIni.includes('resolution=3440x1440\n'));
    assert.equal(rawIni.includes('(Native)'), false);
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).resolution, '3440x1440');
    assert.equal(h.getSavedClient().resolution, '3440x1440');
    assert.equal(h.getSavedClient().displayIndex, 1);

    // Switch to Monitor 2 (preset 1920x1080): marks 1920 × 1080 (Native) cleanly
    await h.ctrl.openSettingsModal('video');
    monSelect.value = '2';
    monSelect.dispatch('change');
    nativeOpts = resSelect.childNodes.filter((o) => o.textContent.includes('(Native)'));
    assert.equal(nativeOpts.length, 1);
    assert.equal(nativeOpts[0].value, '1920x1080');
    assert.equal(nativeOpts[0].textContent, '1920 \u00d7 1080 (Native)');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
