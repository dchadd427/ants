'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const fs = require('node:fs');
const Module = require('node:module');
const os = require('node:os');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const modalsSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'ui_modals.js'), 'utf8');
const indexHtml = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'index.html'), 'utf8');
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
  for (const mode of ['simple', 'advanced']) {
    const btn = ensureNode(mode, 'button');
    btn.classList.add('seg-btn');
    btn.dataset.value = mode;
    ensureNode('setVideoView').appendChild(btn);
  }
  for (const key of Object.keys(settingsIni.videoPreset('high'))) {
    ensureNode('video-' + key).parentElement = { style: {} };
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
  modalsWin.AntsSettingsIni = settingsIni;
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

  // MacBook Retina 1512x982 -> sits between 1600x900 (1.44M) and 1680x1050 (1.76M)
  const macRes = ctx.AntsModals.buildResolutionOptions(
    { index: 0, width: 1512, height: 982 },
    '1512x982'
  );
  assert.equal(macRes.selectedValue, '1512x982');
  const macIdx = macRes.options.findIndex((o) => o.value === '1512x982');
  const hdPlusIdx = macRes.options.findIndex((o) => o.value === '1600x900');
  const wsxgaIdx = macRes.options.findIndex((o) => o.value === '1680x1050');
  const fhdIdx = macRes.options.findIndex((o) => o.value === '1920x1080');
  assert.ok(hdPlusIdx >= 0 && macIdx === hdPlusIdx + 1 && wsxgaIdx === macIdx + 1 && fhdIdx === wsxgaIdx + 1);
  assert.equal(macRes.options[macIdx].label, '1512 \u00d7 982 (Native)');
  assert.equal(macRes.options[wsxgaIdx].label, '1680 \u00d7 1050 (WSXGA+)');
  assert.equal(macRes.options[fhdIdx].label, '1920 \u00d7 1080 (Full HD)');

  // 16:10 presets exist in both buildResolutionOptions and index.html
  for (const [val, tag] of [['1680x1050', 'WSXGA+'], ['1920x1200', 'WUXGA'], ['2560x1600', 'WQXGA']]) {
    const opt = macRes.options.find((o) => o.value === val);
    assert.ok(opt && opt.label.includes(tag), `preset ${val} includes (${tag})`);
    assert.ok(indexHtml.includes(`value="${val}"`), `index.html #setResolution includes ${val}`);
  }
  const qhd1610Native = ctx.AntsModals.buildResolutionOptions(
    { index: 0, width: 2560, height: 1600 },
    ''
  );
  assert.equal(qhd1610Native.selectedValue, '2560x1600');
  const wqxgaNative = qhd1610Native.options.find((o) => o.value === '2560x1600');
  assert.ok(wqxgaNative && wqxgaNative.isNative && wqxgaNative.label === '2560 \u00d7 1600 (Native)');

  // Ultrawide 3440x1440 -> sits between 2560x1600 (4.10M) and 3840x1600 (6.14M) / 5120x1440 (7.37M) / 3840x2160 (8.29M)
  const uwRes = ctx.AntsModals.buildResolutionOptions(
    { index: 1, width: 3440, height: 1440 },
    '1512x982'
  );
  assert.equal(uwRes.selectedValue, '1512x982', 'preserves previously selected custom resolution');
  const uwIdx = uwRes.options.findIndex((o) => o.value === '3440x1440');
  const wqxgaIdx = uwRes.options.findIndex((o) => o.value === '2560x1600');
  const uw4kIdx = uwRes.options.findIndex((o) => o.value === '3840x1600');
  const suwIdx = uwRes.options.findIndex((o) => o.value === '5120x1440');
  const uhdIdx = uwRes.options.findIndex((o) => o.value === '3840x2160');
  assert.ok(wqxgaIdx >= 0 && uwIdx === wqxgaIdx + 1 && uw4kIdx === uwIdx + 1 && suwIdx === uw4kIdx + 1 && uhdIdx === suwIdx + 1);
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
    const shadows = h.$('video-shadows');
    assert.equal(shadows.parentElement.style.display, 'none');
    assert.notEqual(h.$('video-visual_style').parentElement.style.display, 'none');
    h.$('advanced').click();
    assert.equal(shadows.parentElement.style.display, '');
    assert.equal(h.$('advanced').getAttribute('aria-pressed'), 'true');
    const before = shadows.value;
    h.$('simple').click();
    assert.equal(shadows.parentElement.style.display, 'none');
    assert.equal(shadows.value, before);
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

    // Desktop Electron hides Aspect Ratio and always forces aspect=auto into settings.ini
    assert.equal(h.$('setAspectRatio').value, 'auto');
    await h.$('btnSaveSettings').listeners.click[0]();
    assert.ok(fs.readFileSync(iniPath, 'utf8').includes('aspect=auto\n'));
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).aspect, 'auto');

    // Even if a legacy explicit aspect (e.g. 16:9) was in settings.ini, desktop modal keeps it auto and saves auto
    settingsIni.saveGameSettingsIni(iniPath, { aspect: '16:9', displayMode: 'windowed', resolution: '1920x1080' });
    await h.ctrl.openSettingsModal('video');
    assert.equal(h.$('setAspectRatio').value, 'auto', 'desktop always locks aspect to auto');
    await h.$('btnSaveSettings').listeners.click[0]();
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).aspect, 'auto');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('main.js platform:info snaps fractional Windows DPI scaling to exact physical resolutions (e.g. 1707x1067 * 1.5 -> 2560x1600)', async () => {
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-dpi-snap-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const createdWindows = [];
  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor(url) { super(); this.id = 1; this.mainFrame = { url }; this._url = url; }
    send() {}
    setWindowOpenHandler() {}
    setUserAgent() {}
    getURL() { return this._url; }
    isLoadingMainFrame() { return false; }
    isCrashed() { return false; }
    isDestroyed() { return false; }
    reloadIgnoringCache() {}
  }
  class FakeBrowserWindow extends EventEmitter {
    constructor() { super(); this.webContents = new FakeWebContents(rendererUrl); this._destroyed = false; createdWindows.push(this); }
    loadFile() {}
    loadURL() { return Promise.resolve(); }
    isDestroyed() { return this._destroyed; }
    isMinimized() { return false; }
    isVisible() { return true; }
    minimize() {}
    restore() {}
    hide() {}
    show() {}
    focus() {}
    setAlwaysOnTop() {}
    close() { this._destroyed = true; this.emit('closed'); }
    destroy() { this._destroyed = true; this.emit('closed'); }
  }
  FakeBrowserWindow.getAllWindows = () => createdWindows.filter((w) => !w.isDestroyed());

  const fakeDisplays = [
    { id: 1, label: '16:10 150% DPI', size: { width: 1707, height: 1067 }, scaleFactor: 1.5 },
    { id: 2, label: '16:9 QHD 150% DPI', size: { width: 1707, height: 960 }, scaleFactor: 1.5 },
    { id: 3, label: '16:10 125% DPI', size: { width: 2048, height: 1280 }, scaleFactor: 1.25 },
    { id: 4, label: '4K 16:10 175% DPI', size: { width: 2194, height: 1371 }, scaleFactor: 1.75 },
    { id: 5, label: 'Portrait 16:10 150% DPI', size: { width: 1067, height: 1707 }, scaleFactor: 1.5 },
    { id: 6, label: 'Custom Odd 150% DPI', size: { width: 1601, height: 901 }, scaleFactor: 1.5 },
  ];

  const fakeElectron = {
    app: Object.assign(appEvents, {
      isPackaged: false,
      userAgentFallback: 'Mozilla/5.0 Chrome/134.0.0.0',
      requestSingleInstanceLock: () => true,
      setAsDefaultProtocolClient: () => true,
      getPath: () => userDataDir,
      getVersion: () => '0.24.3',
      isReady: () => true,
      whenReady: () => Promise.resolve(),
      relaunch: () => {},
      quit: () => { appEvents.emit('before-quit'); appEvents.emit('will-quit'); },
      exit: () => {},
    }),
    BrowserWindow: FakeBrowserWindow,
    ipcMain: { handle: (ch, fn) => ipcHandlers.set(ch, fn) },
    dialog: { showMessageBox: async () => ({ response: 0 }), showSaveDialog: async () => ({ canceled: true }) },
    Menu: { buildFromTemplate: (t) => ({ template: t }) },
    nativeImage: {
      createEmpty: () => ({ empty: true, isEmpty: () => true, resize: () => ({ empty: true, isEmpty: () => true }) }),
      createFromPath: (p) => ({ path: p, empty: false, isEmpty: () => false, resize: () => ({ path: p, empty: false, isEmpty: () => false }) }),
    },
    powerMonitor: new EventEmitter(),
    screen: {
      getPrimaryDisplay: () => fakeDisplays[0],
      getAllDisplays: () => fakeDisplays,
    },
    session: {
      defaultSession: {
        setPermissionRequestHandler: () => {},
        setPermissionCheckHandler: () => {},
        cookies: { get: async () => [], remove: async () => {} },
        webRequest: { onBeforeRequest: () => {}, onHeadersReceived: () => {}, onBeforeSendHeaders: () => {} },
      },
    },
    shell: { openExternal: async () => {} },
    Tray: class extends EventEmitter { setToolTip() {} setContextMenu() {} isDestroyed() { return false; } destroy() {} },
  };
  const fakeUpdater = Object.assign(new EventEmitter(), { autoDownload: false, autoInstallOnAppQuit: false, checkForUpdates: async () => {}, quitAndInstall: () => {} });

  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const prevNoWatch = process.env.ANTS_NO_WATCH;
  const origLoad = Module._load;
  process.env.ANTS_NO_WATCH = '1';
  delete require.cache[mainPath];
  Module._load = function patchedLoad(request) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    return origLoad.apply(this, arguments);
  };

  try {
    require(mainPath);
    await new Promise((r) => setImmediate(r));
    const win = createdWindows[0];
    const ev = { sender: win.webContents, senderFrame: win.webContents.mainFrame };
    const info = await ipcHandlers.get('platform:info')(ev);
    if (process.platform === 'darwin') {
      assert.deepEqual(
        info.displays.map((d) => [d.width, d.height]),
        [[1707, 1067], [1707, 960], [2048, 1280], [2194, 1371], [1067, 1707], [1601, 901]]
      );
    } else {
      assert.deepEqual(
        info.displays.map((d) => [d.width, d.height]),
        [
          [2560, 1600],
          [2560, 1440],
          [2560, 1600],
          [3840, 2400],
          [1600, 2560],
          [2402, 1352],
        ]
      );
      const modalCtx = mountSettingsModal({ displays: info.displays, iniPath: '' });
      const resOpts = modalCtx.AntsModals.buildResolutionOptions(info.displays[0], '');
      assert.equal(resOpts.selectedValue, '2560x1600');
      assert.equal(resOpts.options.find((o) => o.isNative).label, '2560 \u00d7 1600 (Native)');
    }
  } finally {
    try { appEvents.emit('will-quit'); } catch (_err) {}
    Module._load = origLoad;
    if (prevNoWatch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevNoWatch;
    delete require.cache[mainPath];
    fs.rmSync(userDataDir, { recursive: true, force: true });
  }
});

test('openSettingsModal works cleanly when #setMonitor.childNodes is a browser NodeList (no .some method)', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-nodelist-settings-'));
  const iniPath = path.join(tmpDir, 'settings.ini');
  try {
    const h = mountSettingsModal({
      displays: [{ index: 0, label: 'Display 1', width: 1920, height: 1080, primary: true }],
      iniPath,
    });
    const monSelect = h.$('setMonitor');
    // Wrap childNodes in a real browser-like NodeList object (iterable, length, indexed, NO Array.prototype.some)
    const rawList = [];
    const nodeListLike = {
      get length() { return rawList.length; },
      [Symbol.iterator]() { return rawList[Symbol.iterator](); },
    };
    const origAppend = monSelect.appendChild.bind(monSelect);
    monSelect.appendChild = (c) => {
      const idx = rawList.length;
      rawList.push(c);
      Object.defineProperty(nodeListLike, idx, { configurable: true, enumerable: true, get: () => rawList[idx] });
      c.parentNode = monSelect;
      return c;
    };
    Object.defineProperty(monSelect, 'firstChild', { configurable: true, get: () => rawList[0] || null });
    monSelect.removeChild = (c) => {
      const i = rawList.indexOf(c);
      if (i >= 0) rawList.splice(i, 1);
      return c;
    };
    monSelect.childNodes = nodeListLike;
    assert.equal(typeof monSelect.childNodes.some, 'undefined');

    await h.ctrl.openSettingsModal('appearance');
    assert.equal(h.$('settingsOverlay').classList.contains('hidden'), false, 'settings overlay must open with real NodeList childNodes');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('buildWebResolutionOptions lists Auto (Native) + all 18 standard/ultrawide resolutions, defaults unset to 1920x1080, and preserves explicit auto/custom WxH', () => {
  const ctx = mountSettingsModal({ displays: [], iniPath: '' });
  const webDef = ctx.AntsModals.buildWebResolutionOptions({ width: 3840, height: 2160 }, '');
  assert.equal(webDef.selectedValue, '1920x1080');
  const webRes = ctx.AntsModals.buildWebResolutionOptions({ width: 3840, height: 2160 }, 'auto');
  assert.equal(webRes.selectedValue, 'auto');
  assert.equal(webRes.options[0].value, 'auto');
  assert.equal(webRes.options[0].label, 'Auto (Native \u2014 3840 \u00d7 2160)');
  assert.equal(webRes.options.length, 19);
  for (const val of ['3840x2160', '5120x1440', '3840x1600', '3440x1440', '2560x1600', '2560x1440', '2560x1080', '1920x1080', '1366x768', '1280x1024', '800x600']) {
    assert.ok(webRes.options.some((o) => o.value === val), `web presets include ${val}`);
  }
  const custom = ctx.AntsModals.buildWebResolutionOptions({ width: 2560, height: 1440 }, '1999x1111');
  assert.equal(custom.selectedValue, '1999x1111');
  assert.equal(custom.options.length, 20);
  assert.ok(custom.options.some((o) => o.value === '1999x1111'));
});

test('platform_bridge.js (Web) reports DPR-scaled physical resolution, strips desktop display keys, and preserves GPU auto-detect until quality is explicit', async () => {
  const bridgeSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');
  const storageMap = new Map();
  const mockStorage = {
    getItem: (k) => (storageMap.has(k) ? storageMap.get(k) : null),
    setItem: (k, v) => { storageMap.set(k, String(v)); },
    removeItem: (k) => { storageMap.delete(k); },
  };
  let lastHref = '';
  const sandbox = {
    window: null,
    document: { body: null },
    location: null,
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 2,
    navigator: { userAgent: 'test', language: 'en-US' },
    localStorage: mockStorage,
    sessionStorage: mockStorage,
    URLSearchParams,
    AntsSettingsIni: settingsIni,
    console,
    setTimeout,
    clearTimeout,
    setInterval,
    clearInterval,
  };
  sandbox.window = sandbox;
  sandbox.location = new Proxy(
    { protocol: 'http:', host: '127.0.0.1:8080', origin: 'http://127.0.0.1:8080', hostname: '127.0.0.1', href: 'http://127.0.0.1:8080/' },
    { set(t, p, v) { if (p === 'href') lastHref = String(v); t[p] = v; return true; } }
  );
  vm.runInNewContext(bridgeSrc, sandbox);
  const bridge = sandbox.AntsPlatform;
  assert.equal(bridge.isElectron, false);

  const info = await bridge.getPlatformInfo();
  assert.equal(info.displays[0].width, 3840);
  assert.equal(info.displays[0].height, 2160);

  // Stale desktop display_mode/fullscreen keys in ants.settings must be stripped on web launch, and ?quality= omitted when not explicit
  mockStorage.setItem('ants.settings', 'display_mode=borderless\nfullscreen=on\n');
  const launch1 = await bridge.launchGame({ map: 'treasure' });
  assert.equal(launch1.url.includes('quality='), false);
  assert.equal(lastHref, launch1.url);
  const ini1 = mockStorage.getItem('ants.settings') || '';
  assert.equal(ini1.includes('display_mode='), false);
  assert.equal(ini1.includes('fullscreen='), false);
  assert.equal(ini1.includes('graphics_quality='), false);

  // Saving webResolution syncs both ants.settings and ants.web_res.v1 without forcing graphicsQualityExplicit
  await bridge.saveGameSettings({ webResolution: '2560x1440' });
  assert.equal(mockStorage.getItem('ants.web_res.v1'), '2560x1440');
  assert.ok((mockStorage.getItem('ants.settings') || '').includes('web_resolution=2560x1440'));
  const g1 = await bridge.loadGameSettings();
  assert.equal(g1.webResolution, '2560x1440');
  assert.equal(g1.graphicsQualityExplicit, false);

  // Explicit Ultra persists and flows to launch URL; reset clears both web_res and graphicsQualityExplicit
  await bridge.saveGameSettings({ graphicsQuality: 'ultra' });
  assert.ok((mockStorage.getItem('ants.settings') || '').includes('graphics_quality=ultra'));
  const launch2 = await bridge.launchGame({ map: 'treasure' });
  assert.ok(launch2.url.includes('quality=ultra'));

  await bridge.resetAllSettings();
  assert.equal(mockStorage.getItem('ants.web_res.v1'), null);
  const gReset = await bridge.loadGameSettings();
  assert.equal(gReset.webResolution, '1920x1080');
  assert.equal(gReset.graphicsQualityExplicit, false);

  // Explicit auto remains selectable and persists across loads
  await bridge.saveGameSettings({ webResolution: 'auto' });
  assert.equal(mockStorage.getItem('ants.web_res.v1'), 'auto');
  assert.equal((await bridge.loadGameSettings()).webResolution, 'auto');
});

test('Web launchGame prefers live ants.settings over stale opts.*, keeps mobile web_resolution unset by default, and aligns player_viewport.js precedence', async () => {
  const bridgeSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');
  const viewportSrc = fs.readFileSync(path.join(CLIENT_DIR, '..', 'web', 'player_viewport.js'), 'utf8');

  const mountBridge = ({ userAgent, coarsePointer, initialStorage }) => {
    const storageMap = new Map(initialStorage || []);
    const mockStorage = {
      getItem: (k) => (storageMap.has(k) ? storageMap.get(k) : null),
      setItem: (k, v) => { storageMap.set(k, String(v)); },
      removeItem: (k) => { storageMap.delete(k); },
    };
    const sandbox = {
      window: null,
      document: { body: null },
      location: { protocol: 'https:', host: 'play.playants.org', origin: 'https://play.playants.org', hostname: 'play.playants.org', href: 'https://play.playants.org/' },
      screen: { width: 390, height: 844 },
      devicePixelRatio: 3,
      navigator: { userAgent: userAgent || 'Mozilla/5.0 (Windows NT 10.0; Win64; x64)', language: 'en-US' },
      matchMedia: (q) => ({ matches: Boolean(coarsePointer) && q === '(pointer: coarse)' }),
      localStorage: mockStorage,
      sessionStorage: mockStorage,
      URLSearchParams,
      URL,
      AntsSettingsIni: settingsIni,
      console,
      setTimeout,
      clearTimeout,
      setInterval,
      clearInterval,
    };
    sandbox.window = sandbox;
    vm.runInNewContext(bridgeSrc, sandbox);
    return { bridge: sandbox.AntsPlatform, storageMap };
  };

  // 1. Stale in-memory opts.* from app.js must NEVER overwrite newer ants.settings or stamp stale URL params
  {
    const { bridge, storageMap } = mountBridge({
      initialStorage: [
        ['ants.settings', 'graphics_quality=high\nshadows=on\nzoom_enabled=on\nweb_resolution=2560x1440\n'],
        ['ants.web_res.v1', '1920x1080'],
      ],
    });
    const res = await bridge.launchGame({
      map: 'treasure',
      graphicsQuality: 'low',
      shadows: false,
      zoomEnabled: false,
      webResolution: '1920x1080',
    });
    const url = new URL(res.url);
    assert.equal(url.searchParams.get('quality'), 'high', 'live ants.settings graphics_quality wins over stale opts.graphicsQuality');
    assert.equal(url.searchParams.get('shadows'), 'on', 'live ants.settings shadows wins over stale opts.shadows');
    assert.equal(url.searchParams.get('zoom_enabled'), 'on', 'live ants.settings zoom_enabled wins over stale opts.zoomEnabled');
    assert.equal(storageMap.get('ants.web_res.v1'), '2560x1440', 'launchGame syncs ants.web_res.v1 to live ants.settings web_resolution');
    const postIni = settingsIni.parseIniText(storageMap.get('ants.settings') || '');
    assert.equal(postIni.get('web_resolution'), '2560x1440');
    assert.equal(postIni.get('graphics_quality'), 'high');
    assert.equal(postIni.get('shadows'), 'on');
    assert.equal(postIni.get('zoom_enabled'), 'on');
  }

  // 2. Mobile first launch with unset web_resolution must NOT stamp desktop 1920x1080 into ants.settings or ants.web_res.v1
  {
    const { bridge, storageMap } = mountBridge({
      userAgent: 'Mozilla/5.0 (iPhone; CPU iPhone OS 17_0 like Mac OS X) Mobile/15E148',
      coarsePointer: true,
    });
    assert.equal((await bridge.loadSettings()).webResolution, '1280x720', 'mobile loadSettings defaults to 1280x720');
    assert.equal((await bridge.loadGameSettings()).webResolution, '1280x720', 'mobile loadGameSettings defaults to 1280x720');
    await bridge.launchGame({ map: 'treasure', webResolution: '1920x1080' });
    assert.equal(storageMap.has('ants.web_res.v1'), false, 'mobile first launch leaves ants.web_res.v1 unset');
    const postIni = settingsIni.parseIniText(storageMap.get('ants.settings') || '');
    assert.equal(postIni.has('web_resolution'), false, 'mobile first launch must not stamp desktop web_resolution=1920x1080 into ants.settings');
  }

  // 3. web/player_viewport.js prefers ants.settings web_resolution over stale ants.web_res.v1 and updates both on pick
  {
    const resStart = viewportSrc.indexOf('var ANTS_WEB_RES_KEY =');
    const resEnd = viewportSrc.indexOf('window.antsSetRenderScale =', resStart);
    assert.ok(resStart > 0 && resEnd > resStart, 'webResolution block found in web/player_viewport.js');
    const block = viewportSrc.slice(resStart, resEnd);

    const runViewportRes = ({ mobile, iniText, webResKey }) => {
      const store = new Map();
      if (iniText !== undefined) store.set('ants.settings', iniText);
      if (webResKey !== undefined) store.set('ants.web_res.v1', webResKey);
      const win = {
        localStorage: {
          getItem: (k) => (store.has(k) ? store.get(k) : null),
          setItem: (k, v) => { store.set(k, String(v)); },
          removeItem: (k) => { store.delete(k); },
        },
      };
      const fn = new Function(
        'window', 'AntsShapes', 'antsIsMobileDevice', 'antsReadIniSetting', 'antsWriteIniSetting', 'layoutBox',
        block + '\nreturn { get: window.antsGetWebResolution, pick: window.antsPickWebResolution };'
      );
      const api = fn(
        win,
        { DEFAULT_WEB_RESOLUTION: 'auto' },
        () => Boolean(mobile),
        (k) => settingsIni.parseIniText(store.get('ants.settings') || '').get(k) || '',
        (k, v) => {
          const m = settingsIni.parseIniText(store.get('ants.settings') || '');
          m.set(k, v);
          store.set('ants.settings', settingsIni.serializeIniMap(m));
        },
        () => {}
      );
      return { api, store };
    };

    const conflict = runViewportRes({ mobile: false, iniText: 'web_resolution=2560x1440\n', webResKey: '1920x1080' });
    assert.equal(conflict.api.get(), '2560x1440', 'player_viewport.js prefers ants.settings web_resolution over stale ants.web_res.v1');
    assert.equal(conflict.store.get('ants.web_res.v1'), '2560x1440', 'player_viewport.js aligns ants.web_res.v1 with ants.settings');
    conflict.api.pick('3840x2160');
    assert.equal(conflict.store.get('ants.web_res.v1'), '3840x2160');
    assert.equal(settingsIni.parseIniText(conflict.store.get('ants.settings')).get('web_resolution'), '3840x2160');

    const mobileUnset = runViewportRes({ mobile: true });
    assert.equal(mobileUnset.api.get(), 'auto', 'player_viewport.js defaults unset mobile resolution to auto');
    assert.equal(mobileUnset.store.has('ants.web_res.v1'), false);
  }
});
