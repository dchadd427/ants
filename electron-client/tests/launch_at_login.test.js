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
const guards = require('../src/security_guards');

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

function createFakeMainHarness(opts = {}) {
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-login-item-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const powerEvents = new EventEmitter();
  const createdWindows = [];
  let openAtLoginState = Boolean(opts.initialOpenAtLogin);
  const setLoginItemCalls = [];
  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor(url) {
      super();
      this.id = 1;
      this.mainFrame = { url };
      this._url = url;
    }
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
    show() {}
    hide() {}
    focus() {}
    restore() {}
    close() { this._destroyed = true; }
    destroy() { this._destroyed = true; }
  }

  const fakeApp = Object.assign(appEvents, {
    isPackaged: Boolean(opts.isPackaged),
    userAgentFallback: 'Mozilla/5.0 Chrome/134.0.0.0',
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    getPath: () => userDataDir,
    getVersion: () => '0.28.0',
    isReady: () => true,
    whenReady: () => Promise.resolve(),
    relaunch: () => {},
    quit: () => {},
    exit: () => {},
    getLoginItemSettings: () => ({ openAtLogin: openAtLoginState }),
    setLoginItemSettings: (settings) => {
      setLoginItemCalls.push(settings);
      if (settings && typeof settings === 'object' && typeof settings.openAtLogin === 'boolean') {
        openAtLoginState = settings.openAtLogin;
      }
    },
  });

  const fakeElectron = {
    app: fakeApp,
    BrowserWindow: FakeBrowserWindow,
    ipcMain: {
      handle: (channel, handler) => ipcHandlers.set(channel, handler),
    },
    dialog: {
      showMessageBox: async () => ({ response: 0 }),
      showSaveDialog: async () => ({ canceled: true }),
    },
    Menu: { buildFromTemplate: (t) => ({ t }) },
    nativeImage: {
      createEmpty: () => ({ isEmpty: () => true, resize() { return this; } }),
      createFromPath: () => ({ isEmpty: () => false, resize() { return this; } }),
    },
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
        webRequest: {
          onBeforeRequest: () => {},
          onHeadersReceived: () => {},
          onBeforeSendHeaders: () => {},
        },
      },
    },
    shell: { openExternal: async () => {} },
    Tray: class FakeTray extends EventEmitter {
      setToolTip() {}
      setContextMenu() {}
      destroy() {}
    },
  };

  const fakeUpdater = Object.assign(new EventEmitter(), {
    autoDownload: false,
    autoInstallOnAppQuit: false,
    checkForUpdates: async () => {},
    quitAndInstall: () => {},
  });

  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const prevNoWatch = process.env.ANTS_NO_WATCH;
  const prevSdlPref = process.env.ANTS_SDL_PREF_DIR;
  const prevAppData = process.env.APPDATA;
  const prevXdgData = process.env.XDG_DATA_HOME;
  const origHomedir = os.homedir;
  const origLoad = Module._load;
  const origFetch = global.fetch;
  global.fetch = async () => ({ ok: false, status: 503, json: async () => ({}) });
  process.env.ANTS_NO_WATCH = '1';
  process.env.ANTS_SDL_PREF_DIR = path.join(userDataDir, 'Ants', 'Ants');
  process.env.APPDATA = userDataDir;
  process.env.XDG_DATA_HOME = userDataDir;
  os.homedir = () => userDataDir;
  delete require.cache[mainPath];

  Module._load = function patchedLoad(request, parent, isMain) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    return origLoad.apply(this, arguments);
  };

  const restoreEnv = () => {
    os.homedir = origHomedir;
    if (prevNoWatch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevNoWatch;
    if (prevSdlPref === undefined) delete process.env.ANTS_SDL_PREF_DIR;
    else process.env.ANTS_SDL_PREF_DIR = prevSdlPref;
    if (prevAppData === undefined) delete process.env.APPDATA;
    else process.env.APPDATA = prevAppData;
    if (prevXdgData === undefined) delete process.env.XDG_DATA_HOME;
    else process.env.XDG_DATA_HOME = prevXdgData;
  };

  try {
    require(mainPath);
  } catch (err) {
    Module._load = origLoad;
    global.fetch = origFetch;
    restoreEnv();
    fs.rmSync(userDataDir, { recursive: true, force: true });
    throw err;
  } finally {
    Module._load = origLoad;
  }

  return {
    userDataDir,
    isolatedIniPath: path.join(userDataDir, 'Ants', 'Ants', 'settings.ini'),
    ipcHandlers,
    setLoginItemCalls,
    getOpenAtLoginState: () => openAtLoginState,
    setOpenAtLoginState: (v) => { openAtLoginState = Boolean(v); },
    authorizedEvent: () => {
      const win = createdWindows[0];
      return {
        sender: win.webContents,
        senderFrame: win.webContents.mainFrame,
      };
    },
    unauthorizedEvent: () => ({
      sender: { id: 999, getURL: () => 'https://evil.example/' },
      senderFrame: { url: 'https://evil.example/' },
    }),
    cleanup() {
      appEvents.emit('before-quit');
      appEvents.emit('will-quit');
      delete require.cache[mainPath];
      global.fetch = origFetch;
      restoreEnv();
      fs.rmSync(userDataDir, { recursive: true, force: true });
    },
  };
}

test('Issue #51: security_guards allowlists launchAtLogin as boolean', () => {
  assert.ok(guards.ALLOWED_SETTINGS_KEYS.has('launchAtLogin'));
  assert.deepEqual(guards.sanitizeSettingsPatch({ launchAtLogin: true }), { launchAtLogin: true });
  assert.deepEqual(guards.sanitizeSettingsPatch({ launchAtLogin: 0 }), { launchAtLogin: false });
  assert.deepEqual(guards.sanitizeSettingsPatch({ launchAtLogin: 'yes' }), { launchAtLogin: true });
});

test('Issue #51: main.js login-item IPC reads OS state, applies setLoginItemSettings, persists, and resets', async () => {
  const harness = createFakeMainHarness({ initialOpenAtLogin: false });
  try {
    await new Promise((r) => setImmediate(r));
    const loadHandler = harness.ipcHandlers.get('settings:load');
    const saveHandler = harness.ipcHandlers.get('settings:save');
    const resetHandler = harness.ipcHandlers.get('settings:resetAll');
    const getLoginHandler = harness.ipcHandlers.get('system:getLoginItemSettings');
    const setLoginHandler = harness.ipcHandlers.get('system:setLoginItemSettings');

    assert.ok(getLoginHandler, 'system:getLoginItemSettings IPC must be registered');
    assert.ok(setLoginHandler, 'system:setLoginItemSettings IPC must be registered');

    // Unauthorized sender must be rejected
    assert.throws(() => getLoginHandler(harness.unauthorizedEvent()), /Unauthorized IPC/);
    assert.throws(() => setLoginHandler(harness.unauthorizedEvent(), true), /Unauthorized IPC/);

    // Default setting is off
    const initialSettings = loadHandler(harness.authorizedEvent());
    assert.equal(initialSettings.launchAtLogin, false);

    const supported = process.platform === 'win32' || process.platform === 'darwin';
    const initialOs = getLoginHandler(harness.authorizedEvent());
    assert.equal(initialOs.ok, true);
    assert.equal(initialOs.supported, supported);
    assert.equal(initialOs.openAtLogin, false);

    if (supported) {
      // Enabling via IPC calls app.setLoginItemSettings({ openAtLogin: true }) and persists
      const enabledRes = setLoginHandler(harness.authorizedEvent(), true);
      assert.deepEqual(enabledRes, { ok: true, supported: true, openAtLogin: true });
      assert.deepEqual(harness.setLoginItemCalls[harness.setLoginItemCalls.length - 1], { openAtLogin: true });
      assert.equal(loadHandler(harness.authorizedEvent()).launchAtLogin, true);

      // Reflects external OS state changes when read back
      harness.setOpenAtLoginState(false);
      assert.equal(getLoginHandler(harness.authorizedEvent()).openAtLogin, false);

      // Saving via settings:save also applies OS login item when changed
      const callsBeforeSave = harness.setLoginItemCalls.length;
      saveHandler(harness.authorizedEvent(), { launchAtLogin: false });
      assert.equal(harness.setLoginItemCalls.length, callsBeforeSave + 1);
      assert.deepEqual(harness.setLoginItemCalls[harness.setLoginItemCalls.length - 1], { openAtLogin: false });
      assert.equal(loadHandler(harness.authorizedEvent()).launchAtLogin, false);

      // Enable again then resetAll -> resets to false, updates OS, and writes only inside isolated test dir
      fs.mkdirSync(path.dirname(harness.isolatedIniPath), { recursive: true });
      fs.writeFileSync(harness.isolatedIniPath, 'fps_limit=60\ngraphics_quality=ultra\nzoom=0.779\nname=IsolatedPlayer\n', 'utf8');
      setLoginHandler(harness.authorizedEvent(), true);
      assert.equal(harness.getOpenAtLoginState(), true);
      const resetRes = resetHandler(harness.authorizedEvent());
      assert.equal(resetRes.settings.launchAtLogin, false);
      assert.equal(harness.getOpenAtLoginState(), false);
      const isolatedAfter = fs.readFileSync(harness.isolatedIniPath, 'utf8');
      assert.ok(isolatedAfter.includes('name=IsolatedPlayer'), 'isolated settings.ini preserves name on reset');
      assert.ok(!isolatedAfter.includes('fps_limit='), 'isolated settings.ini receives the reset instead of host user APPDATA');
    }
  } finally {
    harness.cleanup();
  }
});

test('Issue #51: preload, platform_bridge, index.html, and ui_modals wire Start with Windows (Electron only, default off)', async () => {
  const preloadJs = readClient('preload.js');
  const bridgeSrc = readClient('renderer/platform_bridge.js');
  const indexHtml = readClient('renderer/index.html');
  const modalsSrc = readClient('renderer/ui_modals.js');

  assert.match(preloadJs, /getLoginItemSettings:\s*\(\)\s*=>\s*ipcRenderer\.invoke\('system:getLoginItemSettings'\)/);
  assert.match(preloadJs, /setLoginItemSettings:\s*\(enabled\)\s*=>\s*ipcRenderer\.invoke\('system:setLoginItemSettings',\s*Boolean\(enabled\)\)/);
  assert.ok(indexHtml.includes('id="gameplayLaunchAtLoginRow"'));
  assert.ok(indexHtml.includes('id="toggleLaunchAtLogin"'));
  assert.ok(indexHtml.includes('Start with Windows'));

  // Web bridge reports unsupported & false
  const webRoot = {
    location: { protocol: 'https:', origin: 'https://play.playants.org', hostname: 'play.playants.org', href: 'https://play.playants.org/' },
    navigator: { userAgent: 'Mozilla/5.0' },
    addEventListener() {},
    document: { addEventListener() {} },
    URL,
    URLSearchParams,
    setTimeout,
    clearTimeout,
  };
  webRoot.window = webRoot;
  webRoot.self = webRoot;
  vm.runInNewContext(bridgeSrc, webRoot);
  assert.equal(webRoot.AntsPlatform.DEFAULT_SETTINGS.launchAtLogin, false);
  const webLogin = await webRoot.AntsPlatform.getLoginItemSettings();
  assert.deepEqual({ ...webLogin }, { ok: true, supported: false, openAtLogin: false });

  // ui_modals VM test: desktop reads OS state, toggles, saves; web hides row
  class StubNode {
    constructor(id, tag = 'div') {
      this.id = id || '';
      this.tagName = tag.toUpperCase();
      this.value = '';
      this.textContent = '';
      this.title = '';
      this.placeholder = '';
      this.readOnly = false;
      this.disabled = false;
      this.dataset = {};
      this.attributes = {};
      this.style = {};
      this.listeners = {};
      this.childNodes = [];
      this._classes = new Set();
      this.classList = {
        add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
        remove: (...ns) => ns.forEach((n) => n && this._classes.delete(n)),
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
    removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    click(ev) {
      for (const fn of this.listeners.click || []) fn({ target: this, preventDefault: () => {}, ...(ev || {}) });
    }
    querySelectorAll() { return []; }
  }

  async function mountModals({ isElectron, platformName, osOpenAtLogin }) {
    const domById = new Map();
    const ensure = (id, tag) => {
      if (!domById.has(id)) domById.set(id, new StubNode(id, tag));
      return domById.get(id);
    };
    for (const id of [
      'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
      'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
      'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
      'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
      'gameplayWindowCard', 'gameplayCloseActionRow', 'gameplayLaunchAtLoginRow', 'launchAtLoginTitle', 'toggleLaunchAtLogin',
      'setCloseActionGroup', 'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize',
      'toggleMapZoom', 'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'toggleInGameChat', 'setPlayerName',
      'settingsAppVersion', 'settingsUpdatesCard', 'settingsUpdatesTitle', 'settingsUpdatesDesc', 'updaterStatusLabel',
      'settingsUpdateActions', 'btnCheckUpdates', 'btnSettingsInstallUpdate', 'settingsOverlay', 'profilePill',
      'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings', 'btnResetSettings',
      'btnCloseHostPrompt', 'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'hostRoomTitleInput',
    ]) {
      ensure(id);
    }

    const sandbox = {
      document: {
        documentElement: { dataset: {} },
        activeElement: null,
        getElementById: (id) => domById.get(id) || null,
        createElement: (tag) => new StubNode('', tag),
      },
      addEventListener() {},
    };
    sandbox.window = sandbox;
    vm.runInNewContext(modalsSrc, sandbox);

    const loginSetCalls = [];
    let savedClientPatch = null;
    const ctrl = sandbox.AntsModals.createModalsController({
      platform: {
        isElectron,
        APP_VERSION: '0.28.0',
        DEFAULT_SETTINGS: { theme: 'colony-obsidian', playerName: '', closeAction: 'ask', launchAtLogin: false, autoMinimizeOnLaunch: true },
        DEFAULT_GAME_SETTINGS: {
          master: 100, mute: false, soundVolume: 100, musicVolume: 100, cantGoVolume: 50,
          graphicsQuality: 'high', shadows: true, fpsLimit: 'unlimited', zoomEnabled: true,
          showFps: false, showPing: false, scrollSpeed: 20, cursorSize: 1,
          antHealth: 'hurt', antHealthStyle: 'bar', healthChanges: true, chatFilter: 'all', chat: true,
        },
        loadGameSettings: async () => ({}),
        saveGameSettings: async (p) => p,
        saveSettings: async (p) => { savedClientPatch = p; return p; },
        getLoginItemSettings: async () => ({ ok: true, supported: isElectron, openAtLogin: Boolean(osOpenAtLogin) }),
        setLoginItemSettings: async (val) => {
          loginSetCalls.push(Boolean(val));
          return { ok: true, supported: isElectron, openAtLogin: Boolean(val) };
        },
      },
      getSettings: () => ({ theme: 'colony-obsidian', playerName: '', closeAction: 'ask', launchAtLogin: false, autoMinimizeOnLaunch: true }),
      getPlatformInfo: () => ({ appVersion: '0.28.0', platform: platformName, displays: [] }),
      onSettingsSaved() {},
      showToast() {},
    });
    ctrl.wireModalEvents();
    await ctrl.openSettingsModal('gameplay');
    return { domById, loginSetCalls, getSavedClientPatch: () => savedClientPatch };
  }

  // Electron Windows: reads actual OS state (true), toggles off, saves false
  const winSession = await mountModals({ isElectron: true, platformName: 'win32', osOpenAtLogin: true });
  assert.equal(winSession.domById.get('gameplayLaunchAtLoginRow').classList.contains('hidden'), false);
  assert.equal(winSession.domById.get('launchAtLoginTitle').textContent, 'Start with Windows');
  assert.equal(winSession.domById.get('toggleLaunchAtLogin').getAttribute('aria-checked'), 'true');
  winSession.domById.get('toggleLaunchAtLogin').click();
  assert.equal(winSession.domById.get('toggleLaunchAtLogin').getAttribute('aria-checked'), 'false');
  winSession.domById.get('btnSaveSettings').click();
  await new Promise((r) => setImmediate(r));
  assert.deepEqual(winSession.loginSetCalls, [false]);
  assert.equal(winSession.getSavedClientPatch().launchAtLogin, false);

  // Web: hidden and never invokes setLoginItemSettings
  const webSession = await mountModals({ isElectron: false, platformName: 'web', osOpenAtLogin: false });
  assert.equal(webSession.domById.get('gameplayLaunchAtLoginRow').classList.contains('hidden'), true);
  assert.equal(webSession.domById.get('gameplayWindowCard').classList.contains('hidden'), true);
  webSession.domById.get('btnSaveSettings').click();
  await new Promise((r) => setImmediate(r));
  assert.deepEqual(webSession.loginSetCalls, []);
});
