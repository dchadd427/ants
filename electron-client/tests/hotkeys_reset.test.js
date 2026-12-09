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
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

const settingsIni = require('../src/settings_ini');

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

function createFakeElectronHarness() {
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-hotkeys-reset-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const powerEvents = new EventEmitter();
  const createdWindows = [];

  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor(url) {
      super();
      this.id = 1;
      this.mainFrame = { url };
      this.sent = [];
      this._url = url;
    }
    send(channel, payload) { this.sent.push({ channel, payload }); }
    setWindowOpenHandler() {}
    setUserAgent() {}
    getURL() { return this._url; }
    isLoadingMainFrame() { return false; }
    isCrashed() { return false; }
    isDestroyed() { return false; }
    reloadIgnoringCache() {}
  }

  class FakeBrowserWindow extends EventEmitter {
    constructor(cfg) {
      super();
      this.cfg = cfg || {};
      this.webContents = new FakeWebContents(rendererUrl);
      this._destroyed = false;
      createdWindows.push(this);
    }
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

  class FakeTray extends EventEmitter {
    constructor() { super(); this._destroyed = false; }
    setToolTip() {}
    setContextMenu() {}
    isDestroyed() { return this._destroyed; }
    destroy() { this._destroyed = true; }
  }

  const fakeNativeImage = {
    createEmpty: () => ({ empty: true, isEmpty: () => true, resize: () => ({ empty: true, isEmpty: () => true }) }),
    createFromPath: (p) => ({ path: p, empty: false, isEmpty: () => false, resize: () => ({ path: p, empty: false, isEmpty: () => false }) }),
  };

  const fakeApp = Object.assign(appEvents, {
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
  });

  const fakeElectron = {
    app: fakeApp,
    BrowserWindow: FakeBrowserWindow,
    ipcMain: { handle: (channel, handler) => ipcHandlers.set(channel, handler) },
    dialog: { showMessageBox: async () => ({ response: 0 }), showSaveDialog: async () => ({ canceled: true }) },
    Menu: { buildFromTemplate: (t) => ({ template: t }) },
    nativeImage: fakeNativeImage,
    powerMonitor: powerEvents,
    screen: {
      getPrimaryDisplay: () => ({ id: 1, label: 'Primary', size: { width: 1920, height: 1080 }, scaleFactor: 1 }),
      getAllDisplays: () => [{ id: 1, label: 'Primary', size: { width: 1920, height: 1080 }, scaleFactor: 1 }],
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
    Tray: FakeTray,
  };

  const fakeUpdater = Object.assign(new EventEmitter(), {
    autoDownload: false,
    autoInstallOnAppQuit: false,
    checkForUpdates: async () => {},
    quitAndInstall: () => {},
  });

  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const prevNoWatch = process.env.ANTS_NO_WATCH;
  const prevAppData = process.env.APPDATA;
  const prevXdgData = process.env.XDG_DATA_HOME;
  const origHomedir = os.homedir;
  const origLoad = Module._load;
  process.env.ANTS_NO_WATCH = '1';
  process.env.APPDATA = userDataDir;
  process.env.XDG_DATA_HOME = userDataDir;
  os.homedir = () => userDataDir;
  delete require.cache[mainPath];

  const expectedIniPath =
    process.platform === 'darwin'
      ? path.join(userDataDir, 'Library', 'Application Support', 'Ants', 'Ants', 'settings.ini')
      : path.join(userDataDir, 'Ants', 'Ants', 'settings.ini');

  const fakeBinPath = path.join(userDataDir, process.platform === 'win32' ? 'ants.exe' : 'ants');
  fs.writeFileSync(fakeBinPath, 'stub', 'utf8');
  fs.writeFileSync(
    path.join(userDataDir, 'ants-uncles-config.json'),
    JSON.stringify({ gameBinaryPath: fakeBinPath, playerName: 'Commander', usernameConfigured: true }),
    'utf8'
  );

  const spawnedChildren = [];
  Module._load = function patchedLoad(request) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    if (request === 'child_process') {
      const realCp = origLoad.apply(this, arguments);
      return {
        ...realCp,
        spawn: (bin, args, opts) => {
          const child = Object.assign(new EventEmitter(), {
            pid: 42420 + spawnedChildren.length,
            stderr: new EventEmitter(),
            kill() {},
          });
          spawnedChildren.push({ bin, args, opts, child });
          return child;
        },
      };
    }
    return origLoad.apply(this, arguments);
  };

  try {
    require(mainPath);
  } catch (err) {
    Module._load = origLoad;
    os.homedir = origHomedir;
    if (prevNoWatch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevNoWatch;
    if (prevAppData === undefined) delete process.env.APPDATA;
    else process.env.APPDATA = prevAppData;
    if (prevXdgData === undefined) delete process.env.XDG_DATA_HOME;
    else process.env.XDG_DATA_HOME = prevXdgData;
    fs.rmSync(userDataDir, { recursive: true, force: true });
    throw err;
  }

  const cleanup = () => {
    try { appEvents.emit('will-quit'); } catch (_err) {}
    Module._load = origLoad;
    os.homedir = origHomedir;
    if (prevNoWatch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevNoWatch;
    if (prevAppData === undefined) delete process.env.APPDATA;
    else process.env.APPDATA = prevAppData;
    if (prevXdgData === undefined) delete process.env.XDG_DATA_HOME;
    else process.env.XDG_DATA_HOME = prevXdgData;
    delete require.cache[mainPath];
    fs.rmSync(userDataDir, { recursive: true, force: true });
  };

  return {
    userDataDir,
    expectedIniPath,
    fakeBinPath,
    ipcHandlers,
    createdWindows,
    spawnedChildren,
    authorizedEvent: (win) => ({ sender: win.webContents, senderFrame: win.webContents.mainFrame }),
    cleanup,
  };
}

class StubNode {
  constructor(id, tagName) {
    this.id = id || '';
    this.tagName = (tagName || 'div').toUpperCase();
    this.textContent = '';
    this.value = '';
    this.checked = false;
    this.disabled = false;
    this.title = '';
    this.dataset = {};
    this.style = {};
    this.childNodes = [];
    this.attributes = {};
    this.listeners = {};
    this._classes = new Set();
    this.classList = {
      add: (...ns) => { for (const n of ns) if (n) this._classes.add(n); },
      remove: (...ns) => { for (const n of ns) this._classes.delete(n); },
      toggle: (n, force) => {
        const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
        if (on) this._classes.add(n);
        else this._classes.delete(n);
        return on;
      },
      contains: (n) => this._classes.has(n),
    };
  }
  get className() { return Array.from(this._classes).join(' '); }
  set className(val) {
    this._classes.clear();
    for (const tok of String(val || '').split(/\s+/)) if (tok) this._classes.add(tok);
  }
  get firstChild() { return this.childNodes[0] || null; }
  appendChild(c) { this.childNodes.push(c); return c; }
  removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; }
  setAttribute(k, v) { this.attributes[k] = String(v); }
  getAttribute(k) { return this.attributes[k]; }
  addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
  click(ev) { for (const fn of this.listeners.click || []) fn({ target: this, preventDefault: () => {}, ...(ev || {}) }); }
  focus() { this._focused = true; }
  allDescendants() {
    const out = [];
    for (const c of this.childNodes) {
      out.push(c);
      if (typeof c.allDescendants === 'function') out.push(...c.allDescendants());
    }
    return out;
  }
  querySelectorAll(sel) {
    const all = this.allDescendants();
    if (sel.startsWith('.')) {
      const cls = sel.slice(1);
      return all.filter((c) => c.classList && c.classList.contains(cls));
    }
    const attrM = /^\[data-([a-z-]+)="([^"]+)"\]$/.exec(sel);
    if (attrM) {
      const camel = attrM[1].replace(/-([a-z])/g, (_, ch) => ch.toUpperCase());
      return all.filter((c) => c.dataset && c.dataset[camel] === attrM[2]);
    }
    return all;
  }
}

test('settings_ini UMD: 11-action hotkey contract, normalization, conflict swap, and 38-key Master Reset', () => {
  assert.equal(settingsIni.HOTKEY_ACTIONS.length, 11);
  assert.deepEqual(
    settingsIni.HOTKEY_ACTIONS.map((a) => [a.id, a.iniKey, a.defaultChord, a.playOnly]),
    [
      [0, 'hotkey_select_all', 'Ctrl+A', true],
      [1, 'hotkey_home_hill', 'Ctrl+H', true],
      [2, 'hotkey_next_ant', 'Ctrl+N', true],
      [3, 'hotkey_prev_ant', 'Ctrl+P', true],
      [4, 'hotkey_stop', 'Ctrl+S', true],
      [5, 'hotkey_health_marks', 'Ctrl+L', false],
      [6, 'hotkey_quick_ping', 'G', true],
      [7, 'hotkey_open_settings', 'Ctrl+O', false],
      [8, 'hotkey_quit_dialog', 'Ctrl+Q', false],
      [9, 'hotkey_vote_wait', 'F2', true],
      [10, 'hotkey_vote_continue', 'F3', true],
    ]
  );

  // Normalization & reserved rejections
  assert.equal(settingsIni.normalizeHotkeyChord('shift+alt+cmd+k'), 'Ctrl+Alt+Shift+K');
  assert.equal(settingsIni.normalizeHotkeyChord('arrowup'), 'Up');
  assert.equal(settingsIni.normalizeHotkeyChord(' '), 'Space');
  assert.equal(settingsIni.normalizeHotkeyChord('Alt+F4'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Ctrl+Alt+F4'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Alt+Shift+F4'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Escape'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Enter'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Backspace'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('PrintScreen'), '');
  assert.equal(settingsIni.normalizeHotkeyChord('Ctrl'), '');

  // DOM event conversion
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'Escape', code: 'Escape' }).reason, 'cancel');
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'Shift', code: 'ShiftLeft', shiftKey: true }).reason, 'modifier');
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'Enter', code: 'Enter' }).reason, 'reserved');
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'F4', code: 'F4', altKey: true }).reason, 'reserved');
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'F4', code: 'F4', ctrlKey: true, altKey: true }).reason, 'reserved');
  assert.equal(settingsIni.eventToHotkeyChord({ key: 'F4', code: 'F4', altKey: true, shiftKey: true }).reason, 'reserved');
  assert.deepEqual(
    settingsIni.eventToHotkeyChord({ key: 's', code: 'KeyS', metaKey: true }),
    { ok: true, chord: 'Ctrl+S', reason: '' }
  );
  assert.deepEqual(
    settingsIni.eventToHotkeyChord({ key: '∂', code: 'KeyD', altKey: true, shiftKey: true }),
    { ok: true, chord: 'Alt+Shift+D', reason: '' }
  );

  // Conflict swap
  const swapped = settingsIni.bindHotkeyWithSwap(settingsIni.DEFAULT_HOTKEYS, 'stop', 'Ctrl+H');
  assert.equal(swapped.ok, true);
  assert.equal(swapped.status, 'swapped');
  assert.equal(swapped.swappedWith.action, 'home_hill');
  assert.equal(swapped.hotkeys.stop, 'Ctrl+H');
  assert.equal(swapped.hotkeys.home_hill, 'Ctrl+S');

  // Round-trip + resetGameSettingsIni erases all engine/hotkey keys while preserving name & server
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-hk-ini-'));
  try {
    const iniPath = path.join(tmpDir, 'settings.ini');
    fs.writeFileSync(
      iniPath,
      'name=Commander\nserver=wss://beta.playants.org/ws\nhp_numbers=off\nShow Quick Help at Startup=0\nQuick Chat F9=Rush!\ncustom_keep=yes\n',
      'utf8'
    );
    settingsIni.saveGameSettingsIni(iniPath, {
      master: 42,
      weatherVolume: 15,
      monitor: 2,
      hideTutorialBanner: true,
      hotkeys: { ...settingsIni.DEFAULT_HOTKEYS, stop: 'S', quick_ping: 'V' },
    });
    const loaded = settingsIni.loadGameSettingsIni(iniPath);
    assert.equal(loaded.hotkeys.stop, 'S');
    assert.equal(loaded.hotkeys.quick_ping, 'V');
    assert.equal(loaded.weatherVolume, 15);
    assert.equal(loaded.monitor, 2);

    const resetRes = settingsIni.resetGameSettingsIni(iniPath, { preserveKeys: ['name', 'server'] });
    assert.deepEqual(resetRes, settingsIni.DEFAULT_GAME_SETTINGS);
    const remaining = settingsIni.parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(remaining.get('name'), 'Commander');
    assert.equal(remaining.get('server'), 'wss://beta.playants.org/ws');
    assert.equal(remaining.get('custom_keep'), 'yes');
    for (const erasedKey of [
      'master', 'weather_volume', 'monitor', 'hide_tutorial_banner',
      'hp_numbers', 'Show Quick Help at Startup', 'Quick Chat F9',
      'hotkey_stop', 'hotkey_quick_ping',
    ]) {
      assert.equal(remaining.has(erasedKey), false, `resetGameSettingsIni must erase ${erasedKey}`);
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  // Verify browser UMD load without Node globals
  const browserWin = {};
  browserWin.window = browserWin;
  vm.runInNewContext(readClient('src/settings_ini.js'), browserWin);
  assert.ok(browserWin.AntsSettingsIni, 'UMD attaches window.AntsSettingsIni in browser');
  assert.equal(browserWin.AntsSettingsIni.HOTKEY_ACTIONS.length, 11);
});

test('main.js live IPC: settings:resetAll atomically resets client JSON + settings.ini while preserving name, server, and binaryPath', async () => {
  const h = createFakeElectronHarness();
  try {
    await new Promise((r) => setImmediate(r));
    const win = h.createdWindows[0];
    const ev = h.authorizedEvent(win);
    const saveSettings = h.ipcHandlers.get('settings:save');
    const saveGame = h.ipcHandlers.get('gameSettings:save');
    const resetAll = h.ipcHandlers.get('settings:resetAll');
    assert.ok(saveSettings && saveGame && resetAll, 'settings:resetAll IPC registered');

    await saveSettings(ev, {
      theme: 'meadow-morning',
      closeAction: 'tray',
      hideTutorialBanner: true,
      displayMode: 'windowed',
      resolution: '1600x900',
      displayIndex: 2,
      showPing: true,
    });
    await saveGame(ev, {
      master: 33,
      weatherVolume: 12,
      aspect: '16:9',
      hotkeys: { ...settingsIni.DEFAULT_HOTKEYS, stop: 'S', quick_ping: 'V' },
      name: 'Commander',
    });
    // Also inject server= into settings.ini to confirm preservation
    fs.appendFileSync(h.expectedIniPath, 'server=wss://beta.playants.org/ws\n', 'utf8');

    // Verify settings:save forwarded display_mode, resolution, monitor into settings.ini
    const preIni = settingsIni.parseIniText(fs.readFileSync(h.expectedIniPath, 'utf8'));
    assert.equal(preIni.get('display_mode'), 'windowed');
    assert.equal(preIni.get('resolution'), '1600x900');
    assert.equal(preIni.get('monitor'), '2');
    assert.equal(preIni.get('hotkey_stop'), 'S');

    const res = await resetAll(ev);
    assert.equal(res.settings.theme, 'colony-obsidian');
    assert.equal(res.settings.closeAction, 'ask');
    assert.equal(res.settings.hideTutorialBanner, false);
    assert.equal(res.settings.displayMode, 'borderless');
    assert.equal(res.settings.displayIndex, 0);
    assert.equal(res.settings.resolution, '');
    assert.equal(res.settings.showPing, false);
    assert.equal(res.settings.playerName, 'Commander');
    assert.equal(res.settings.usernameConfigured, true);
    assert.equal(res.settings.gameBinaryPath, h.fakeBinPath);

    assert.equal(res.gameSettings.master, 100);
    assert.equal(res.gameSettings.weatherVolume, 50);
    assert.equal(res.gameSettings.monitor, 0);
    assert.equal(res.gameSettings.aspect, 'auto');
    assert.equal(res.gameSettings.hotkeys.stop, 'Ctrl+S');
    assert.equal(res.gameSettings.hotkeys.quick_ping, 'G');

    const postIni = settingsIni.parseIniText(fs.readFileSync(h.expectedIniPath, 'utf8'));
    assert.equal(postIni.get('name'), 'Commander');
    assert.equal(postIni.get('server'), 'wss://beta.playants.org/ws');
    assert.equal(postIni.has('aspect'), false);
    assert.equal(postIni.has('hotkey_stop'), false);
    assert.equal(postIni.has('weather_volume'), false);
    assert.equal(postIni.has('monitor'), false);

    // Native in-game Reset All Settings (erasing all engine keys from settings.ini while ants.exe runs)
    // must sync all 9 engine-mirrored fields back to defaults in ants-uncles-config.json on game exit.
    const getSettings = h.ipcHandlers.get('settings:load');
    const launchGame = h.ipcHandlers.get('game:launch');
    await saveSettings(ev, {
      theme: 'meadow-morning',
      displayMode: 'windowed',
      resolution: '1600x900',
      displayIndex: 2,
      graphicsQuality: 'low',
      shadows: false,
      zoomEnabled: false,
      showFps: true,
      showPing: true,
      hideTutorialBanner: true,
    });
    const launched = await launchGame(ev, { tutorial: true });
    assert.equal(launched.ok, true);
    assert.equal(h.spawnedChildren.length, 1);
    // Simulate ants.exe erasing all engine keys on in-game Master Reset (keeping only name & server)
    fs.writeFileSync(h.expectedIniPath, 'name=Commander\nserver=wss://beta.playants.org/ws\n', 'utf8');
    h.spawnedChildren[0].child.emit('exit', 0, null);
    const afterNativeReset = await getSettings(ev);
    assert.equal(afterNativeReset.displayMode, 'borderless');
    assert.equal(afterNativeReset.resolution, '');
    assert.equal(afterNativeReset.displayIndex, 0);
    assert.equal(afterNativeReset.graphicsQuality, 'high');
    assert.equal(afterNativeReset.shadows, true);
    assert.equal(afterNativeReset.zoomEnabled, true);
    assert.equal(afterNativeReset.showFps, false);
    assert.equal(afterNativeReset.showPing, false);
    assert.equal(afterNativeReset.hideTutorialBanner, false);
    assert.equal(afterNativeReset.playerName, 'Commander');
    assert.equal(afterNativeReset.theme, 'meadow-morning', 'client-only theme stays untouched by native ini sync');
    assert.equal(afterNativeReset.gameBinaryPath, h.fakeBinPath, 'unpackaged binaryPath preserved');
  } finally {
    h.cleanup();
  }
});

test('platform_bridge.js (Web): bidirectional sync with localStorage["ants.settings"] INI and Master Reset cleanup', async () => {
  const localStore = new Map([
    ['ants_chat_chime_muted_v1', '1'],
    ['ants_sidebar_width', '340'],
    ['ants_chat_height', '280'],
    ['ants.chat.animate', '0'],
    ['ants.aspect.v3', '4:3'],
    ['ants.pointerlock', 'off'],
    ['ants.touchkeys', 'off'],
    ['ants.alerts.v1', '{}'],
    ['ants.cam', 'manual'],
    ['ants.mapview', 'thumbs'],
    ['ants.lobby.gameType', 'koth'],
    ['ants.guest', '123456'],
    ['ants.guestname', 'Wren'],
    ['ants_chat_ignored_v1', '["troll"]'],
    ['ants.rejoin.k7m2xq.0', '{"k":"abc"}'],
  ]);
  const bridgeWin = {
    location: { href: 'https://beta.playants.org/', origin: 'https://beta.playants.org', protocol: 'https:', host: 'beta.playants.org' },
    localStorage: {
      getItem: (k) => (localStore.has(k) ? localStore.get(k) : null),
      setItem: (k, v) => { localStore.set(k, String(v)); },
      removeItem: (k) => { localStore.delete(k); },
    },
    URL,
    URLSearchParams,
    console,
  };
  bridgeWin.window = bridgeWin;
  vm.runInNewContext(readClient('src/settings_ini.js'), bridgeWin);
  vm.runInNewContext(readClient('renderer/platform_bridge.js'), bridgeWin);

  const platform = bridgeWin.AntsPlatform;
  await platform.saveSettings({ playerName: 'Wren', usernameConfigured: true, theme: 'meadow-morning', hideTutorialBanner: true });
  await platform.saveGameSettings({
    master: 70,
    weatherVolume: 25,
    aspect: '21:9',
    hotkeys: { ...settingsIni.DEFAULT_HOTKEYS, stop: 'S', quick_ping: 'V' },
    name: 'Wren',
  });

  // Verify raw INI written to localStorage['ants.settings'] for Web WASM ConfigStore
  const rawIni = localStore.get('ants.settings');
  assert.ok(rawIni, 'ants.settings written');
  assert.match(rawIni, /^master=70$/m);
  assert.match(rawIni, /^weather_volume=25$/m);
  assert.match(rawIni, /^aspect=21:9$/m);
  assert.match(rawIni, /^hotkey_stop=S$/m);
  assert.match(rawIni, /^hotkey_quick_ping=V$/m);
  assert.match(rawIni, /^name=Wren$/m);

  // Simulate /play WASM writing directly to localStorage['ants.settings']
  localStore.set('ants.settings', `${rawIni}hotkey_select_all=Q\nSound Volume=42\n`);
  const reloaded = await platform.loadGameSettings();
  assert.equal(reloaded.hotkeys.select_all, 'Q');
  assert.equal(reloaded.soundVolume, 42);

  // Master Reset clears all UI/Web preference keys and resets ants.settings while preserving identity/rejoin/ignore
  const resetRes = await platform.resetAllSettings();
  assert.equal(resetRes.settings.theme, 'colony-obsidian');
  assert.equal(resetRes.settings.playerName, 'Wren');
  assert.equal(resetRes.settings.hideTutorialBanner, false);
  assert.equal(resetRes.gameSettings.aspect, 'auto');
  assert.equal(resetRes.gameSettings.hotkeys.stop, 'Ctrl+S');
  assert.equal(resetRes.gameSettings.hotkeys.select_all, 'Ctrl+A');
  assert.equal(resetRes.gameSettings.soundVolume, 100);

  for (const clearedKey of platform.RESET_WEB_STORAGE_KEYS) {
    assert.equal(localStore.has(clearedKey), false, `Master Reset must remove ${clearedKey}`);
  }
  assert.equal(localStore.get('ants.guest'), '123456', 'guest digits preserved');
  assert.equal(localStore.get('ants.guestname'), 'Wren', 'guest name preserved');
  assert.equal(localStore.get('ants_chat_ignored_v1'), '["troll"]', 'ignore list preserved');
  assert.equal(localStore.get('ants.rejoin.k7m2xq.0'), '{"k":"abc"}', 'active rejoin key preserved');
  assert.equal(settingsIni.parseIniText(localStore.get('ants.settings') || '').get('name'), 'Wren');
  assert.equal(settingsIni.parseIniText(localStore.get('ants.settings') || '').has('hotkey_stop'), false);
});

test('hotkeys_ui.js & ui_modals.js: Controls tab capture/Esc/swap, Weather Volume, and Master Reset confirmation modal', async () => {
  const domById = new Map();
  const ensureNode = (id, tag) => {
    if (!domById.has(id)) domById.set(id, new StubNode(id, tag));
    return domById.get(id);
  };
  for (const id of [
    'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabControls', 'stabGameplay', 'stabAccount', 'stabCredits',
    'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
    'sliderMusicVol', 'valMusicVol', 'sliderWeatherVol', 'valWeatherVol', 'sliderCantGoVol', 'valCantGoVol',
    'setDisplayModeGroup', 'setResolution', 'lblResolution', 'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup',
    'toggleShadows', 'toggleShowFps', 'toggleShowPing', 'toggleShowTutorialBanner', 'gameplayCloseActionRow',
    'setCloseActionGroup', 'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize',
    'toggleMapZoom', 'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'toggleInGameChat', 'setPlayerName',
    'settingsAppVersion', 'settingsOverlay', 'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings',
    'btnResetSettings', 'hotkeysListContainer', 'hotkeysStatusBanner', 'btnResetHotkeys',
    'resetConfirmOverlay', 'resetConfirmModal', 'btnConfirmResetAll', 'btnCancelResetAll', 'btnCloseResetConfirm',
    'guestWelcomeOverlay', 'guestWelcomeModal', 'guestWelcomeAvatar', 'guestWelcomeName', 'guestWelcomeContinueName',
    'btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeTutorial', 'btnGuestWelcomeContinue',
    'btnCloseHostPrompt', 'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'btnHostTutorial', 'hostRoomTitleInput',
    'closePromptOverlay', 'closePromptModal', 'chkCloseDontAsk', 'btnClosePromptTray', 'btnClosePromptQuit',
    'btnClosePromptCancel', 'btnClosePromptDismiss',
  ]) {
    ensureNode(id);
  }
  ensureNode('settingsOverlay').classList.add('hidden');
  ensureNode('resetConfirmOverlay').classList.add('hidden');
  ensureNode('hostPromptOverlay').classList.add('hidden');
  ensureNode('guestWelcomeOverlay').classList.add('hidden');
  ensureNode('closePromptOverlay').classList.add('hidden');

  const winListeners = {};
  const vmWin = {
    setTimeout: (fn) => { fn(); return 1; },
    clearTimeout: () => {},
    document: {
      documentElement: { dataset: {} },
      activeElement: null,
      getElementById: (id) => domById.get(id) || null,
      createElement: (tag) => new StubNode('', tag),
    },
    addEventListener: (type, fn) => { (winListeners[type] = winListeners[type] || []).push(fn); },
    dispatchKey: (ev) => {
      const payload = { preventDefault: () => {}, stopPropagation: () => {}, stopImmediatePropagation: () => {}, ...ev };
      for (const fn of winListeners.keydown || []) fn(payload);
      return payload;
    },
  };
  vmWin.window = vmWin;
  vm.runInNewContext(readClient('src/settings_ini.js'), vmWin);
  vm.runInNewContext(readClient('renderer/hotkeys_ui.js'), vmWin);
  vm.runInNewContext(readClient('renderer/ui_modals.js'), vmWin);

  let clientSettings = {
    playerName: 'Commander', usernameConfigured: true, theme: 'meadow-morning',
    displayMode: 'borderless', resolution: '', displayIndex: 0, graphicsQuality: 'high',
    shadows: true, zoomEnabled: true, showFps: false, showPing: false,
    autoMinimizeOnLaunch: true, closeAction: 'tray', hideTutorialBanner: true,
  };
  let gameSettings = { ...settingsIni.DEFAULT_GAME_SETTINGS, weatherVolume: 20, hotkeys: settingsIni.cloneDefaultHotkeys() };
  const savedGamePatches = [];
  let resetAllCalled = 0;
  let onAllResetCalled = 0;
  const toasts = [];

  const ctrl = vmWin.AntsModals.createModalsController({
    platform: {
      isElectron: true,
      APP_VERSION: '0.24.3',
      DEFAULT_SETTINGS: { ...clientSettings, theme: 'colony-obsidian', closeAction: 'ask', hideTutorialBanner: false },
      DEFAULT_GAME_SETTINGS: { ...settingsIni.DEFAULT_GAME_SETTINGS, hotkeys: settingsIni.cloneDefaultHotkeys() },
      loadGameSettings: async () => ({ ...gameSettings, hotkeys: { ...gameSettings.hotkeys } }),
      saveGameSettings: async (patch) => {
        savedGamePatches.push(patch);
        gameSettings = { ...gameSettings, ...patch };
        return gameSettings;
      },
      saveSettings: async (patch) => {
        clientSettings = { ...clientSettings, ...patch };
        return clientSettings;
      },
      resetAllSettings: async () => {
        resetAllCalled += 1;
        clientSettings = { ...clientSettings, theme: 'colony-obsidian', closeAction: 'ask', hideTutorialBanner: false };
        gameSettings = { ...settingsIni.DEFAULT_GAME_SETTINGS, hotkeys: settingsIni.cloneDefaultHotkeys() };
        return { settings: { ...clientSettings }, gameSettings: { ...gameSettings, hotkeys: { ...gameSettings.hotkeys } } };
      },
    },
    getSettings: () => clientSettings,
    getPlatformInfo: () => ({ displays: [{ index: 0, label: 'Primary', width: 1920, height: 1080, primary: true }] }),
    isHubOnline: () => true,
    onSettingsSaved: () => {},
    onAllSettingsReset: () => { onAllResetCalled += 1; },
    showToast: (msg) => { toasts.push(msg); },
    openUnifiedLobby: () => {},
  });
  ctrl.wireModalEvents();

  await ctrl.openSettingsModal('controls');
  assert.equal(ctrl.isSettingsOpen(), true);
  assert.equal(domById.get('valWeatherVol').textContent, '20%');

  const keycaps = () => domById.get('hotkeysListContainer').querySelectorAll('.hk-keycap');
  assert.equal(keycaps().length, 11, 'Controls tab renders all 11 hotkey rows');

  // Click Stop ants -> press Escape -> cancels capture WITHOUT closing Settings modal
  const stopBtn = () => domById.get('hotkeysListContainer').querySelectorAll('[data-hotkey-action="stop"]')[0];
  stopBtn().click();
  assert.equal(ctrl.getHotkeysController().isCapturing(), true);
  vmWin.dispatchKey({ key: 'Escape', code: 'Escape' });
  assert.equal(ctrl.getHotkeysController().isCapturing(), false);
  assert.equal(ctrl.isSettingsOpen(), true, 'Esc cancels hotkey capture without closing Settings');

  // Rebind Stop ants to Ctrl+H -> swaps with Home anthill; reserved Enter rejected first
  stopBtn().click();
  vmWin.dispatchKey({ key: 'Enter', code: 'Enter' });
  assert.equal(ctrl.getHotkeysController().isCapturing(), true, 'reserved Enter stays in capture');
  vmWin.dispatchKey({ key: 'h', code: 'KeyH', ctrlKey: true });
  assert.equal(ctrl.getHotkeysController().isCapturing(), false);
  assert.match(domById.get('hotkeysStatusBanner').textContent, /swapped with "Home anthill"/i);

  // Save & Apply persists rebound hotkeys + weatherVolume + monitor
  domById.get('btnSaveSettings').click();
  await new Promise((r) => setImmediate(r));
  assert.equal(savedGamePatches.at(-1).hotkeys.stop, 'Ctrl+H');
  assert.equal(savedGamePatches.at(-1).hotkeys.home_hill, 'Ctrl+S');
  assert.equal(savedGamePatches.at(-1).weatherVolume, 20);
  assert.equal(savedGamePatches.at(-1).monitor, 0);

  // Reopen & click Reset All Settings -> opens confirmation modal first
  await ctrl.openSettingsModal('controls');
  domById.get('btnResetSettings').click();
  assert.equal(ctrl.isResetConfirmOpen(), true);
  assert.equal(resetAllCalled, 0, 'confirmation required before resetting');

  // Pressing Esc cancels reset confirmation WITHOUT closing Settings modal
  vmWin.dispatchKey({ key: 'Escape', code: 'Escape' });
  assert.equal(ctrl.isResetConfirmOpen(), false);
  assert.equal(ctrl.isSettingsOpen(), true);

  // Confirm Reset Everything -> calls resetAllSettings + onAllSettingsReset + resets hotkeys & UI
  domById.get('btnResetSettings').click();
  domById.get('btnConfirmResetAll').click();
  await new Promise((r) => setImmediate(r));
  assert.equal(resetAllCalled, 1);
  assert.equal(onAllResetCalled, 1);
  assert.equal(ctrl.isResetConfirmOpen(), false);
  assert.equal(gameSettings.hotkeys.stop, 'Ctrl+S');
  assert.equal(domById.get('valWeatherVol').textContent, '50%');
  assert.ok(toasts.some((t) => /factory defaults/i.test(t)));
});

test('Web /play: game_menu.js interactive hotkeys + Master Reset, shell.html cancelsBrowserKey, and touch_keys.js rebound chords', () => {
  // 1. web/player_boot.js cancelsBrowserKey with custom chords
  const shellText = fs.readFileSync(path.join(REPO_ROOT, 'web', 'player_boot.js'), 'utf8');
  const at = shellText.indexOf('ANTS_PAGE_BEGIN');
  const from = shellText.indexOf('\n', at) + 1;
  const stop = shellText.indexOf('ANTS_PAGE_END', from);
  const pageBlock = shellText.slice(from, shellText.lastIndexOf('\n', stop - 1) + 1);
  const shapes = require(path.join(REPO_ROOT, 'web', 'shapes.js'));
  const NameLetters = require(path.join(REPO_ROOT, 'web', 'front', 'name_letters.js'));
  const P = new Function(
    'window', 'document', 'AntsNameLetters', 'AntsShapes', 'URLSearchParams',
    pageBlock + '\nreturn ANTS_PAGE;'
  )(
    { location: { search: '' }, localStorage: null, sessionStorage: null, history: { replaceState() {} }, AntsReplay: { fileOf: () => null, liveIdOf: () => null } },
    { getElementById: () => ({ setAttribute() {}, classList: { add() {} } }), body: { style: { setProperty() {} } } },
    NameLetters, shapes, URLSearchParams
  );

  const custom = ['ctrl+d', 'ctrl+minus', 'ctrl+equal', 'ctrl+bracketleft', 'ctrl+up', 'tab', 'f4', 'ctrl+w', 'f5', 'f12', 'alt+f4', 'ctrl+alt+f4', 's'];
  assert.equal(P.cancelsBrowserKey({ key: 'd', code: 'KeyD', ctrlKey: true }, custom), true, 'custom Ctrl+D canceled');
  assert.equal(P.cancelsBrowserKey({ key: '-', code: 'Minus', ctrlKey: true }, custom), true, 'custom Ctrl+Minus canceled');
  assert.equal(P.cancelsBrowserKey({ key: '=', code: 'Equal', ctrlKey: true }, custom), true, 'custom Ctrl+Equal canceled');
  assert.equal(P.cancelsBrowserKey({ key: '[', code: 'BracketLeft', ctrlKey: true }, custom), true, 'custom Ctrl+BracketLeft canceled');
  assert.equal(P.cancelsBrowserKey({ key: 'ArrowUp', code: 'ArrowUp', ctrlKey: true }, custom), true, 'custom Ctrl+Up canceled');
  assert.equal(P.cancelsBrowserKey({ key: 'Tab', code: 'Tab' }, custom), true, 'custom Tab canceled');
  assert.equal(P.cancelsBrowserKey({ key: 'F4', code: 'F4' }, custom), true, 'custom F4 canceled');
  assert.equal(P.cancelsBrowserKey({ key: 'F5', code: 'F5' }, custom), false, 'F5 never hijacked');
  assert.equal(P.cancelsBrowserKey({ key: 'F12', code: 'F12' }, custom), false, 'F12 never hijacked');
  assert.equal(P.cancelsBrowserKey({ key: 'w', code: 'KeyW', ctrlKey: true }, custom), false, 'Ctrl+W never hijacked');
  assert.equal(P.cancelsBrowserKey({ key: 'F4', code: 'F4', altKey: true }, custom), false, 'Alt+F4 never hijacked');
  assert.equal(P.cancelsBrowserKey({ key: 'F4', code: 'F4', ctrlKey: true, altKey: true }, custom), false, 'Ctrl+Alt+F4 never hijacked');
  assert.equal(P.cancelsBrowserKey({ key: 's', code: 'KeyS' }, custom), false, 'plain letter S not hijacked');

  // 1b. web/player_boot.js antsResetWebGamePrefs clears stale Web Lobby & UI pref storage while preserving identity/ignore/rejoin
  const resetFnStart = shellText.indexOf('function antsResetWebGamePrefs()');
  const resetFnEnd = shellText.indexOf('function antsOnMenuSettingChanged(', resetFnStart);
  assert.ok(resetFnStart > 0 && resetFnEnd > resetFnStart, 'antsResetWebGamePrefs found in web/player_boot.js');
  const shellStore = new Map([
    ['ants_uncles_game_settings_v1', JSON.stringify({ master: 10, graphicsQuality: 'low', hotkeys: { stop: 'S' } })],
    ['ants_uncles_settings_v2', JSON.stringify({ playerName: 'Wren', usernameConfigured: true, theme: 'meadow-morning', hideTutorialBanner: true, graphicsQuality: 'low' })],
    ['ants_chat_chime_muted_v1', '1'],
    ['ants_sidebar_width', '340'],
    ['ants_chat_height', '280'],
    ['ants.chat.animate', '0'],
    ['ants.alerts.v1', '{}'],
    ['ants.cam', 'manual'],
    ['ants.mapview', 'thumbs'],
    ['ants.lobby.gameType', 'koth'],
    ['ants_chat_ignored_v1', '["troll"]'],
    ['ants.rejoin.k7m2xq.0', '{"k":"abc"}'],
  ]);
  const resetWin = {
    localStorage: {
      getItem: (k) => (shellStore.has(k) ? shellStore.get(k) : null),
      setItem: (k, v) => { shellStore.set(k, String(v)); },
      removeItem: (k) => { shellStore.delete(k); },
    },
    AntsShapes: { AUTO: 'auto' },
  };
  let lockReset = null;
  let tkReset = null;
  let shapeReset = null;
  new Function(
    'window', 'antsLock', 'antsTouchKeys', 'antsPickShape', 'antsRefreshCustomChords',
    shellText.slice(resetFnStart, resetFnEnd) + '\nantsResetWebGamePrefs();'
  )(
    resetWin,
    { set: (v) => { lockReset = v; } },
    { set: (v) => { tkReset = v; } },
    (v) => { shapeReset = v; },
    () => {}
  );
  assert.equal(lockReset, true);
  assert.equal(tkReset, true);
  assert.equal(shapeReset, 'auto');
  for (const wiped of [
    'ants_uncles_game_settings_v1', 'ants_chat_chime_muted_v1', 'ants_sidebar_width',
    'ants_chat_height', 'ants.chat.animate', 'ants.alerts.v1', 'ants.cam', 'ants.mapview', 'ants.lobby.gameType',
  ]) {
    assert.equal(shellStore.has(wiped), false, `antsResetWebGamePrefs must remove ${wiped}`);
  }
  assert.deepEqual(JSON.parse(shellStore.get('ants_uncles_settings_v2')), { playerName: 'Wren', usernameConfigured: true });
  assert.equal(shellStore.get('ants_chat_ignored_v1'), '["troll"]');
  assert.equal(shellStore.get('ants.rejoin.k7m2xq.0'), '{"k":"abc"}');

  // 2. web/touch_keys.js dispatches custom rebound chord from ants.settings
  const TouchKeys = require(path.join(REPO_ROOT, 'web', 'touch_keys.js'));
  const dispatched = [];
  const el = (tag, id) => {
    const node = {
      tag, id: id || '', className: '', children: [], parent: null, attrs: {}, listeners: [], hidden: false, textContent: '', type: '',
      style: { setProperty() {} }, clientHeight: 300, clientWidth: 400, offsetHeight: 48,
      getBoundingClientRect: () => ({ left: 200, top: 60 }),
      setAttribute(k, v) { this.attrs[k] = String(v); }, getAttribute(k) { return this.attrs[k] || null; },
      appendChild(c) { c.parent = this; this.children.push(c); return c; },
      insertBefore(c) { c.parent = this; this.children.push(c); return c; },
      addEventListener(type, fn) { this.listeners.push({ type, fn }); },
      contains(t) { return t === this; },
      blur() {},
      dispatchEvent(e) { dispatched.push(e); return true; },
      click() { this.listeners.filter((l) => l.type === 'click').forEach((l) => l.fn({ type: 'click', target: this, stopPropagation() {}, preventDefault() {} })); },
      classList: { toggle() {}, contains: () => false },
    };
    return node;
  };
  const stage = el('div', 'game-stage'), canvas = el('canvas', 'canvas'), body = el('body');
  class FakeKE { constructor(type, init) { this.type = type; Object.assign(this, init); } }
  const tkWin = {
    innerWidth: 390, innerHeight: 844, pageYOffset: 0, KeyboardEvent: FakeKE,
    addEventListener() {}, getComputedStyle: () => ({ paddingLeft: '0px', paddingBottom: '0px' }),
  };
  const tkDoc = { createElement: (t) => el(t), body, activeElement: body, getElementById: () => null, addEventListener() {} };
  const fakeStore = {
    getItem: (k) => (k === 'ants.settings'
      ? 'hotkey_stop=Alt+X\nhotkey_select_all=Ctrl+BracketLeft\nhotkey_home_hill=Up\nhotkey_next_ant=Tab\n'
      : 'on'),
    setItem() {},
  };
  const tk = TouchKeys.forPage({
    doc: tkDoc, win: tkWin, stage, canvas, store: () => fakeStore,
    touch: () => true, ready: () => true, watching: () => false, running: () => true,
    ask: (n) => (n === 5 ? 0 : -1), menu: (n) => (n === 100 ? 0 : 0), isFullscreen: () => false, relayout() {}, every: () => 1,
  });
  const stopTouchBtn = tk.bar.children.find((c) => c.attrs['data-key'] === 'stop');
  stopTouchBtn.click();
  assert.equal(dispatched.some((e) => e.type === 'keydown' && e.code === 'KeyX' && e.altKey === true && e.ctrlKey === false), true, 'touch Stop dispatches rebound Alt+X');
  dispatched.length = 0;
  tk.bar.children.find((c) => c.attrs['data-key'] === 'all').click();
  assert.equal(dispatched.some((e) => e.type === 'keydown' && e.code === 'BracketLeft' && e.keyCode === 219 && e.ctrlKey === true), true, 'touch All dispatches rebound Ctrl+BracketLeft');
  dispatched.length = 0;
  tk.bar.children.find((c) => c.attrs['data-key'] === 'home').click();
  assert.equal(dispatched.some((e) => e.type === 'keydown' && e.code === 'ArrowUp' && e.keyCode === 38 && e.ctrlKey === false), true, 'touch Home dispatches rebound Up');
  dispatched.length = 0;
  tk.bar.children.find((c) => c.attrs['data-key'] === 'next').click();
  assert.equal(dispatched.some((e) => e.type === 'keydown' && e.code === 'Tab' && e.keyCode === 9 && e.ctrlKey === false), true, 'touch Next dispatches rebound Tab');

  // 3. web/game_menu.js interactive hotkeys + Reset All Settings confirmation
  const GameMenu = require(path.join(REPO_ROOT, 'web', 'game_menu.js'));
  const baseMatch = JSON.parse(fs.readFileSync(path.join(REPO_ROOT, 'tests', 'data', 'game_menu_match.json'), 'utf8'));
  const hkState = { 0: 'Ctrl+A', 4: 'Ctrl+S' };
  const doCalls = [];
  let hotkeysChangedCalls = 0;
  let resetPagePrefsCalls = 0;
  const mockJson = () => JSON.stringify({
    ...baseMatch,
    hotkeys: [
      { id: 0, key: 'select_all', label: 'Select all ants', chord: hkState[0], def: 'Ctrl+A', playOnly: true },
      { id: 4, key: 'stop', label: 'Stop ants', chord: hkState[4], def: 'Ctrl+S', playOnly: true },
    ],
  });
  const fakeMod = {
    UTF8ToString: (s) => s,
    _ants_menu_describe: () => mockJson(),
    _ants_menu_get: (w) => (w === 100 ? 0 : w === 101 ? 0 : w === 102 ? 2 : 50),
    _ants_menu_set: () => 1,
    _ants_menu_do: (act) => {
      doCalls.push(act);
      if (act === 6 || act === 7) { hkState[0] = 'Ctrl+A'; hkState[4] = 'Ctrl+S'; }
      return 1;
    },
    _ants_menu_open: () => {},
    _ants_hotkey_get: (id) => hkState[id] || '',
    _ants_hotkey_set: (id, chord) => { hkState[id] = chord; return 1; },
  };
  const gmNodes = [];
  class GmNode {
    constructor(tag) {
      this.tagName = tag; this.className = ''; this.children = []; this.parentNode = null;
      this.attrs = {}; this.listeners = {}; this.own = ''; this.style = {}; this.id = '';
      this.type = ''; this.hidden = false; this.disabled = false; this.title = '';
      gmNodes.push(this);
    }
    appendChild(c) { c.parentNode = this; this.children.push(c); return c; }
    insertBefore(c) { c.parentNode = this; this.children.push(c); return c; }
    removeChild(c) { const i = this.children.indexOf(c); if (i >= 0) this.children.splice(i, 1); c.parentNode = null; return c; }
    setAttribute(k, v) { this.attrs[k] = String(v); if (k === 'id') this.id = String(v); }
    getAttribute(k) { return k in this.attrs ? this.attrs[k] : null; }
    removeAttribute(k) { delete this.attrs[k]; }
    hasAttribute(k) { return k in this.attrs; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    removeEventListener() {}
    get classList() {
      const n = this, list = () => n.className.split(/\s+/).filter(Boolean);
      return {
        toggle: (c, on) => { const l = list().filter((x) => x !== c); if (on) l.push(c); n.className = l.join(' '); },
        contains: (c) => list().includes(c),
      };
    }
    get textContent() { return this.own + this.children.map((c) => c.textContent).join(''); }
    set textContent(v) { this.own = String(v); this.children = []; }
    all() { return this.children.reduce((a, c) => a.concat([c], c.all()), []); }
    querySelectorAll(sel) {
      const cls = sel.startsWith('.') ? sel.slice(1) : '';
      return this.all().filter((n) => !cls || n.classList.contains(cls));
    }
    focus() {}
    click() { (this.listeners.click || []).forEach((fn) => fn({ target: this, preventDefault() {}, stopPropagation() {} })); }
  }
  const gmDocListeners = {};
  const gmBody = new GmNode('body'), gmHead = new GmNode('head'), gmStage = new GmNode('div'), gmCanvas = new GmNode('canvas'), gmToast = new GmNode('div');
  gmStage.setAttribute('data-aspect', '16:9');
  gmBody.appendChild(gmStage);
  const gmDoc = {
    body: gmBody, head: gmHead, activeElement: gmBody,
    createElement: (t) => new GmNode(t),
    createTextNode: (t) => { const n = new GmNode('#text'); n.own = String(t); return n; },
    getElementById: (id) => gmBody.all().find((n) => n.id === id) || null,
    addEventListener: (t, fn) => { (gmDocListeners[t] = gmDocListeners[t] || []).push(fn); },
    removeEventListener: () => {},
  };
  const gmWin = { addEventListener() {}, removeEventListener() {}, screen: { width: 1280, height: 720 } };
  const gm = GameMenu.forPage({
    doc: gmDoc, win: gmWin, stage: gmStage, canvas: gmCanvas, toast: gmToast,
    module: () => fakeMod, ready: () => true, replay: false, live: false, version: 'v0.24.3',
    every: () => 1,
    onHotkeysChanged: () => { hotkeysChangedCalls += 1; },
    resetPagePrefs: () => { resetPagePrefsCalls += 1; },
  });
  gmHead.children.forEach((l) => { if (l.onload) l.onload(); });
  assert.equal(gm.open(), true);

  // Switch to Controls tab -> rebind Stop ants to Ctrl+D
  gmDoc.getElementById('gm-tab-controls').click();
  const hkBtns = gmStage.querySelectorAll('.gm-hk-btn');
  assert.equal(hkBtns.length, 2, 'interactive hotkey buttons rendered');
  hkBtns[1].click(); // capturing Stop ants
  gm.onKey({ key: 'Escape', code: 'Escape', preventDefault() {}, stopPropagation() {} });
  assert.equal(gm.isOpen(), true, 'Esc cancels hotkey capture without closing Web game menu');
  gmStage.querySelectorAll('.gm-hk-btn')[1].click();
  gm.onKey({ key: 'F4', code: 'F4', ctrlKey: true, altKey: true, preventDefault() {}, stopPropagation() {} });
  assert.equal(hkState[4], 'Ctrl+S', 'Ctrl+Alt+F4 rejected as reserved');
  gm.onKey({ key: 'F4', code: 'F4', altKey: true, shiftKey: true, preventDefault() {}, stopPropagation() {} });
  assert.equal(hkState[4], 'Ctrl+S', 'Alt+Shift+F4 rejected as reserved');
  gm.onKey({ key: 'd', code: 'KeyD', ctrlKey: true, preventDefault() {}, stopPropagation() {} });
  assert.equal(hkState[4], 'Ctrl+D');
  assert.equal(hotkeysChangedCalls, 1);

  // F12.17: Web /play game_menu.js captures Mouse3 / Mouse4 / Mouse5 during hotkey capture
  gmStage.querySelectorAll('.gm-hk-btn')[1].click();
  let m4Prevented = false;
  (gmDocListeners.mousedown || []).forEach((fn) =>
    fn({ button: 3, preventDefault() { m4Prevented = true; }, stopPropagation() {} })
  );
  assert.equal(m4Prevented, true, 'Mouse4 capture prevents browser Back navigation');
  assert.equal(hkState[4], 'Mouse4', 'Mouse4 binds cleanly in Web /play');
  assert.equal(settingsIni.normalizeHotkeyChord('m4'), 'Mouse4');
  assert.equal(settingsIni.normalizeHotkeyChord('Shift+Mouse5'), 'Shift+Mouse5');
  assert.equal(settingsIni.normalizeHotkeyChord('MiddleClick'), 'Mouse3');
  assert.equal(settingsIni.mouseEventToHotkeyChord({ button: 0 }).ok, false, 'Left click stays reserved');
  assert.equal(settingsIni.mouseEventToHotkeyChord({ button: 2 }).ok, false, 'Right click stays reserved');
  assert.equal(settingsIni.mouseEventToHotkeyChord({ button: 4, ctrlKey: true }).chord, 'Ctrl+Mouse5');

  // Reset Hotkeys button calls _ants_menu_do(7)
  gmStage.querySelectorAll('.gm-hk-reset-all')[0].click();
  assert.equal(doCalls.at(-1), 7);
  assert.equal(hkState[4], 'Ctrl+S');

  // Footer Reset Defaults is visible on every tab (even Sound tab) and calls _ants_menu_do(6) + resetPagePrefs
  gmDoc.getElementById('gm-tab-sound').click();
  gmStage.querySelectorAll('.gm-reset-all')[0].click();
  const askBtns = gmStage.querySelectorAll('.gm-leave');
  askBtns[askBtns.length - 1].click();
  assert.equal(doCalls.at(-1), 6);
  assert.equal(resetPagePrefsCalls, 1);
  gm.close();
});
