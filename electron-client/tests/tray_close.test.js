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

function createFakeElectronHarness(opts) {
  const options = opts && typeof opts === 'object' ? opts : {};
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-tray-close-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const powerEvents = new EventEmitter();
  const createdWindows = [];
  const createdTrays = [];
  const spawnedChildren = [];
  let quitCalls = 0;
  let exitCalls = [];
  let quitAndInstallCalls = 0;

  class FakeWebContents extends EventEmitter {
    constructor(rendererUrl) {
      super();
      this.id = 1;
      this.mainFrame = { url: rendererUrl };
      this.sent = [];
      this._crashed = false;
      this._loading = false;
      this._url = rendererUrl;
    }
    send(channel, payload) {
      this.sent.push({ channel, payload });
    }
    setWindowOpenHandler(fn) {
      this._windowOpenHandler = fn;
    }
    setUserAgent() {}
    getURL() {
      return this._url;
    }
    isLoadingMainFrame() {
      return this._loading;
    }
    isCrashed() {
      return this._crashed;
    }
    isDestroyed() {
      return false;
    }
    reloadIgnoringCache() {}
  }

  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeBrowserWindow extends EventEmitter {
    constructor(cfg) {
      super();
      this.cfg = cfg || {};
      this.webContents = new FakeWebContents(rendererUrl);
      this._destroyed = false;
      this._minimized = false;
      this._visible = true;
      this.calls = [];
      createdWindows.push(this);
    }
    loadFile() {
      this.calls.push('loadFile');
    }
    loadURL() {
      this.calls.push('loadURL');
      return Promise.resolve();
    }
    isDestroyed() {
      return this._destroyed;
    }
    isMinimized() {
      return this._minimized;
    }
    isVisible() {
      return this._visible;
    }
    minimize() {
      this._minimized = true;
      this.calls.push('minimize');
    }
    restore() {
      this._minimized = false;
      this.calls.push('restore');
      this.emit('restore');
    }
    hide() {
      this._visible = false;
      this.calls.push('hide');
    }
    show() {
      this._visible = true;
      this.calls.push('show');
    }
    focus() {
      this.calls.push('focus');
      this.emit('focus');
    }
    setAlwaysOnTop(flag) {
      this.calls.push(`setAlwaysOnTop:${Boolean(flag)}`);
    }
    close() {
      this.calls.push('close');
      let prevented = false;
      this.emit('close', {
        preventDefault() {
          prevented = true;
        },
      });
      if (!prevented) {
        this._destroyed = true;
        this.emit('closed');
      }
      return !prevented;
    }
    destroy() {
      this._destroyed = true;
      this.calls.push('destroy');
      this.emit('closed');
    }
  }
  FakeBrowserWindow.getAllWindows = () => createdWindows.filter((w) => !w.isDestroyed());

  class FakeTray extends EventEmitter {
    constructor(image) {
      super();
      this.image = image;
      this.tooltip = '';
      this.menu = null;
      this._destroyed = false;
      createdTrays.push(this);
    }
    setToolTip(tip) {
      this.tooltip = String(tip || '');
    }
    setContextMenu(menu) {
      this.menu = menu;
    }
    isDestroyed() {
      return this._destroyed;
    }
    destroy() {
      this._destroyed = true;
    }
  }

  const fakeNativeImage = {
    createEmpty: () => ({
      empty: true,
      isEmpty: () => true,
      resize(size) {
        return { empty: true, isEmpty: () => true, resizedTo: size };
      },
    }),
    createFromPath: (p) => ({
      path: p,
      empty: false,
      isEmpty: () => false,
      resize(size) {
        return { path: p, empty: false, isEmpty: () => false, resizedTo: size };
      },
    }),
  };

  const fakeMenu = {
    buildFromTemplate: (template) => ({ template }),
  };

  const fakeApp = Object.assign(appEvents, {
    isPackaged: Boolean(options.isPackaged),
    userAgentFallback: 'Mozilla/5.0 Chrome/134.0.0.0',
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    getPath: (name) => (name === 'userData' ? userDataDir : userDataDir),
    getVersion: () => '0.24.3',
    isReady: () => true,
    whenReady: () => Promise.resolve(),
    relaunch: () => {},
    quit: () => {
      quitCalls += 1;
      appEvents.emit('before-quit');
      for (const w of createdWindows.slice()) {
        if (!w.isDestroyed()) w.close();
      }
      appEvents.emit('will-quit');
    },
    exit: (code) => {
      exitCalls.push(code);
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
    Menu: fakeMenu,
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
        webRequest: {
          onBeforeRequest: () => {},
          onHeadersReceived: () => {},
          onBeforeSendHeaders: () => {},
        },
      },
    },
    shell: {
      openExternal: async () => {},
    },
    Tray: FakeTray,
  };

  const fakeUpdater = Object.assign(new EventEmitter(), {
    autoDownload: false,
    autoInstallOnAppQuit: false,
    checkForUpdates: async () => {},
    quitAndInstall: () => {
      quitAndInstallCalls += 1;
    },
  });

  const fakeChildProcess = {
    spawn: (bin, args) => {
      const child = new EventEmitter();
      child.pid = 42000 + spawnedChildren.length;
      child.bin = bin;
      child.args = args;
      child.stderr = new EventEmitter();
      spawnedChildren.push(child);
      return child;
    },
    spawnSync: (cmd) => {
      if (cmd === 'codesign') {
        return {
          status: 0,
          stdout: '',
          stderr: 'Authority=Developer ID Application: Ants Studio LLC (TEAM123)\n',
          error: null,
        };
      }
      return { status: 1, stdout: '', stderr: '', error: null };
    },
  };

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

  let fakeBinPath = '';
  if (options.createFakeBinary) {
    fakeBinPath = path.join(userDataDir, process.platform === 'win32' ? 'ants.exe' : 'ants');
    fs.writeFileSync(fakeBinPath, 'stub-binary', 'utf8');
    fs.writeFileSync(
      path.join(userDataDir, 'ants-uncles-config.json'),
      JSON.stringify({ gameBinaryPath: fakeBinPath, closeAction: options.initialCloseAction || 'ask' }),
      'utf8'
    );
  } else if (options.initialCloseAction) {
    fs.writeFileSync(
      path.join(userDataDir, 'ants-uncles-config.json'),
      JSON.stringify({ closeAction: options.initialCloseAction }),
      'utf8'
    );
  }

  Module._load = function patchedLoad(request, parent, isMain) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    if (request === 'child_process') return fakeChildProcess;
    return origLoad.apply(this, arguments);
  };

  try {
    require(mainPath);
  } catch (err) {
    global.fetch = origFetch;
    Module._load = origLoad;
    restoreEnv();
    fs.rmSync(userDataDir, { recursive: true, force: true });
    throw err;
  }

  const cleanup = () => {
    try {
      appEvents.emit('before-quit');
      appEvents.emit('will-quit');
    } catch (_err) {}
    global.fetch = origFetch;
    Module._load = origLoad;
    restoreEnv();
    delete require.cache[mainPath];
    fs.rmSync(userDataDir, { recursive: true, force: true });
  };

  return {
    userDataDir,
    rendererUrl,
    ipcHandlers,
    app: fakeApp,
    createdWindows,
    createdTrays,
    spawnedChildren,
    fakeBinPath,
    getQuitCalls: () => quitCalls,
    getExitCalls: () => exitCalls.slice(),
    getQuitAndInstallCalls: () => quitAndInstallCalls,
    authorizedEvent: (win) => ({
      sender: win.webContents,
      senderFrame: win.webContents.mainFrame,
    }),
    cleanup,
  };
}

test('security_guards: normalizeCloseAction, sanitizeSettingsPatch, and resolveCloseBehavior pure state machine', () => {
  // normalizeCloseAction accepts strictly ask | tray | quit (case/whitespace normalized)
  assert.equal(guards.normalizeCloseAction('ask'), 'ask');
  assert.equal(guards.normalizeCloseAction('tray'), 'tray');
  assert.equal(guards.normalizeCloseAction('quit'), 'quit');
  assert.equal(guards.normalizeCloseAction('  TRAY  '), 'tray');
  assert.equal(guards.normalizeCloseAction('Quit'), 'quit');
  assert.equal(guards.normalizeCloseAction(''), 'ask');
  assert.equal(guards.normalizeCloseAction('invalid'), 'ask');
  assert.equal(guards.normalizeCloseAction(null), 'ask');
  assert.equal(guards.normalizeCloseAction(undefined), 'ask');
  assert.equal(guards.normalizeCloseAction(123), 'ask');
  assert.equal(guards.normalizeCloseAction({}, 'quit'), 'quit');

  // sanitizeSettingsPatch allowlists & normalizes valid closeAction, drops invalid values
  assert.deepEqual(guards.sanitizeSettingsPatch({ closeAction: 'tray', autoMinimizeOnLaunch: true }), {
    closeAction: 'tray',
    autoMinimizeOnLaunch: true,
  });
  assert.deepEqual(guards.sanitizeSettingsPatch({ closeAction: ' QUIT ' }), { closeAction: 'quit' });
  assert.deepEqual(guards.sanitizeSettingsPatch({ closeAction: 'bogus', theme: 'colony-obsidian' }), {
    theme: 'colony-obsidian',
  });
  assert.deepEqual(guards.sanitizeSettingsPatch({ closeAction: 42 }), {});

  // resolveCloseBehavior: isQuitting always allows close immediately without prompting or persisting
  const quitting = guards.resolveCloseBehavior({ isQuitting: true, closeAction: 'ask' });
  assert.equal(quitting.ok, true);
  assert.equal(quitting.action, 'allow');
  assert.equal(quitting.preventDefault, false);
  assert.equal(quitting.shouldPrompt, false);
  assert.equal(quitting.shouldHideToTray, false);
  assert.equal(quitting.persistCloseAction, null);

  // Window close event: ask -> preventDefault + prompt
  const onAsk = guards.resolveCloseBehavior({ isQuitting: false, closeAction: 'ask' });
  assert.equal(onAsk.ok, true);
  assert.equal(onAsk.action, 'ask');
  assert.equal(onAsk.preventDefault, true);
  assert.equal(onAsk.shouldPrompt, true);
  assert.equal(onAsk.shouldHideToTray, false);
  assert.equal(onAsk.shouldQuit, false);

  // Window close event: invalid/missing falls back to ask
  assert.equal(guards.resolveCloseBehavior({ isQuitting: false, closeAction: 'weird' }).shouldPrompt, true);

  // Window close event: tray -> preventDefault + hide to tray
  const onTray = guards.resolveCloseBehavior({ isQuitting: false, closeAction: 'tray' });
  assert.equal(onTray.ok, true);
  assert.equal(onTray.action, 'tray');
  assert.equal(onTray.preventDefault, true);
  assert.equal(onTray.shouldHideToTray, true);
  assert.equal(onTray.shouldPrompt, false);
  assert.equal(onTray.shouldQuit, false);

  // Window close event: quit -> allow close + quit
  const onQuit = guards.resolveCloseBehavior({ isQuitting: false, closeAction: 'quit' });
  assert.equal(onQuit.ok, true);
  assert.equal(onQuit.action, 'quit');
  assert.equal(onQuit.preventDefault, false);
  assert.equal(onQuit.shouldQuit, true);
  assert.equal(onQuit.shouldHideToTray, false);
  assert.equal(onQuit.shouldPrompt, false);

  // Prompt choice: tray (remember false vs true)
  const pTrayOnce = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'tray', remember: false });
  assert.equal(pTrayOnce.ok, true);
  assert.equal(pTrayOnce.shouldHideToTray, true);
  assert.equal(pTrayOnce.persistCloseAction, null);

  const pTrayRemember = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'tray', remember: true });
  assert.equal(pTrayRemember.ok, true);
  assert.equal(pTrayRemember.shouldHideToTray, true);
  assert.equal(pTrayRemember.persistCloseAction, 'tray');

  // Prompt choice: quit (remember false vs true)
  const pQuitOnce = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'quit', remember: false });
  assert.equal(pQuitOnce.ok, true);
  assert.equal(pQuitOnce.shouldQuit, true);
  assert.equal(pQuitOnce.persistCloseAction, null);

  const pQuitRemember = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'quit', remember: true });
  assert.equal(pQuitRemember.ok, true);
  assert.equal(pQuitRemember.shouldQuit, true);
  assert.equal(pQuitRemember.persistCloseAction, 'quit');

  // Prompt choice: cancel NEVER persists even if remember=true
  const pCancel = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'cancel', remember: true });
  assert.equal(pCancel.ok, true);
  assert.equal(pCancel.action, 'cancel');
  assert.equal(pCancel.preventDefault, true);
  assert.equal(pCancel.shouldHideToTray, false);
  assert.equal(pCancel.shouldQuit, false);
  assert.equal(pCancel.persistCloseAction, null);

  // Prompt choice: invalid action rejected
  const pBad = guards.resolveCloseBehavior({ isQuitting: false, promptAction: 'destroy', remember: true });
  assert.equal(pBad.ok, false);
  assert.equal(pBad.action, 'invalid');
  assert.equal(pBad.persistCloseAction, null);
});

test('main.js live lifecycle: Tray creation, close interception, window:resolveClose IPC auth, remember, game minimize/restore, and quit paths', async () => {
  const h = createFakeElectronHarness({ createFakeBinary: true });
  try {
    // Allow whenReady().then(...) microtasks to finish
    await new Promise((r) => setImmediate(r));

    assert.equal(h.createdWindows.length, 1, 'mainWindow created on ready');
    assert.equal(h.createdTrays.length, 1, 'persistent system tray created on ready');
    const win = h.createdWindows[0];
    const tray = h.createdTrays[0];

    // Verify tray tooltip & context menu items
    assert.equal(tray.tooltip, 'Ants & Uncles');
    assert.ok(tray.menu && Array.isArray(tray.menu.template));
    assert.equal(tray.menu.template[0].label, 'Ants & Uncles');
    assert.equal(tray.menu.template[0].enabled, false);
    assert.equal(tray.menu.template[1].label, 'Open Ants & Uncles');
    assert.equal(tray.menu.template[2].type, 'separator');
    assert.equal(tray.menu.template[3].label, 'Quit Ants & Uncles');

    // 1. Default closeAction='ask': closing window prevents close and emits window:close-requested
    const closedOnAsk = win.close();
    assert.equal(closedOnAsk, false, 'close must be prevented when closeAction is ask');
    assert.equal(win.isDestroyed(), false);
    assert.ok(
      win.webContents.sent.some((m) => m.channel === 'window:close-requested'),
      'mainWindow must emit window:close-requested'
    );

    // 2. window:resolveClose enforces assertAuthorizedIpc
    const resolveHandler = h.ipcHandlers.get('window:resolveClose');
    assert.equal(typeof resolveHandler, 'function', 'window:resolveClose handler registered');
    assert.throws(
      () => resolveHandler({ sender: {}, senderFrame: { url: 'https://evil.example' } }, { action: 'quit', remember: false }),
      /Unauthorized IPC sender/
    );
    assert.throws(
      () => resolveHandler({ sender: win.webContents, senderFrame: { url: 'https://play.playants.org/mapmaker' } }, { action: 'tray' }),
      /Unauthorized IPC sender/
    );

    const authEv = h.authorizedEvent(win);

    // Invalid action rejected cleanly
    const badRes = await resolveHandler(authEv, { action: 'nope', remember: true });
    assert.equal(badRes.ok, false);

    // 3. Cancel with remember=true must NOT persist closeAction or hide window
    const cancelRes = await resolveHandler(authEv, { action: 'cancel', remember: true });
    assert.deepEqual(cancelRes, { ok: true, action: 'cancel' });
    assert.equal(win.isVisible(), true);
    const settingsLoad = h.ipcHandlers.get('settings:load');
    assert.equal((await settingsLoad(authEv)).closeAction, 'ask');

    // 4. Minimize to Tray without remember hides window, keeps closeAction='ask'
    const trayOnceRes = await resolveHandler(authEv, { action: 'tray', remember: false });
    assert.equal(trayOnceRes.ok, true);
    assert.equal(trayOnceRes.action, 'tray');
    assert.equal(win.isVisible(), false, 'mainWindow hidden to tray');
    assert.equal((await settingsLoad(authEv)).closeAction, 'ask');

    // 5. Tray click / double-click / Open menu item restores window and emits system:wake('tray')
    win.webContents.sent.length = 0;
    tray.menu.template[1].click();
    assert.equal(win.isVisible(), true, 'Open Ants & Uncles shows hidden window');
    assert.ok(
      win.webContents.sent.some((m) => m.channel === 'system:wake' && m.payload && m.payload.reason === 'tray'),
      'tray open emits system:wake with reason tray'
    );

    // Single-click restores on Windows/Linux, double-click restores on all platforms
    win.hide();
    win.webContents.sent.length = 0;
    tray.emit('double-click');
    assert.equal(win.isVisible(), true);
    assert.ok(win.webContents.sent.some((m) => m.channel === 'system:wake' && m.payload.reason === 'tray'));

    if (process.platform !== 'darwin') {
      win.hide();
      win.webContents.sent.length = 0;
      tray.emit('click');
      assert.equal(win.isVisible(), true);
      assert.ok(win.webContents.sent.some((m) => m.channel === 'system:wake' && m.payload.reason === 'tray'));
    }

    // 6. Minimize to Tray WITH remember=true persists closeAction='tray'; next close skips prompt
    const trayRemRes = await resolveHandler(authEv, { action: 'tray', remember: true });
    assert.equal(trayRemRes.ok, true);
    assert.equal(trayRemRes.closeAction, 'tray');
    assert.equal(win.isVisible(), false);
    assert.equal((await settingsLoad(authEv)).closeAction, 'tray');

    // Restore then close again -> hides straight to tray with NO window:close-requested prompt
    tray.emit('double-click');
    assert.equal(win.isVisible(), true);
    win.webContents.sent.length = 0;
    const closedOnTray = win.close();
    assert.equal(closedOnTray, false);
    assert.equal(win.isVisible(), false);
    assert.equal(
      win.webContents.sent.some((m) => m.channel === 'window:close-requested'),
      false,
      'remembered tray setting must skip close prompt'
    );

    // 7. app.on('activate') restores existing hidden mainWindow
    h.app.emit('activate');
    assert.equal(win.isVisible(), true, 'activate must restore hidden mainWindow');

    // 8. launchGame minimizes mainWindow when autoMinimize=true and restores + nudges focus on child exit & error
    // (Re-seed dev gameBinaryPath into config file because saveSettings() intentionally strips gameBinaryPath.)
    fs.writeFileSync(
      path.join(h.userDataDir, 'ants-uncles-config.json'),
      JSON.stringify({ gameBinaryPath: h.fakeBinPath, closeAction: 'tray', autoMinimizeOnLaunch: true }),
      'utf8'
    );
    const launchHandler = h.ipcHandlers.get('game:launch');
    win.calls.length = 0;
    win.webContents.sent.length = 0;
    const launched = await launchHandler(authEv, {
      map: 'TREASURE.LVL',
      alone: true,
      autoMinimize: true,
      userInitiated: true,
    });
    assert.equal(launched.ok, true, `launchGame should succeed with stub binary: ${launched.error || ''}`);
    assert.equal(h.spawnedChildren.length, 1);
    assert.equal(win.isMinimized(), true, 'mainWindow must minimize on game launch');

    win.calls.length = 0;
    win.webContents.sent.length = 0;
    h.spawnedChildren[0].emit('exit', 0, null);
    assert.equal(win.isMinimized(), false, 'mainWindow must restore when game exits');
    assert.equal(win.isVisible(), true);
    assert.ok(win.calls.includes('restore'), 'restore() called on game exit');
    assert.ok(win.calls.includes('show'), 'show() called on game exit');
    assert.ok(win.calls.includes('focus'), 'focus() called on game exit');
    if (process.platform === 'win32') {
      const aotTrueIdx = win.calls.indexOf('setAlwaysOnTop:true');
      const aotFalseIdx = win.calls.indexOf('setAlwaysOnTop:false');
      const focusIdx = win.calls.indexOf('focus');
      assert.ok(
        aotTrueIdx >= 0 && aotFalseIdx > aotTrueIdx && focusIdx > aotFalseIdx,
        `Windows focus nudge must run before focus(): ${JSON.stringify(win.calls)}`
      );
    }
    assert.ok(
      win.webContents.sent.some((m) => m.channel === 'system:wake' && m.payload.reason === 'restore'),
      'restoreMainWindow must emit system:wake(restore)'
    );

    // Also verify child 'error' restores minimized window
    const launched2 = await launchHandler(authEv, {
      map: 'TREASURE.LVL',
      alone: true,
      autoMinimize: true,
      userInitiated: true,
    });
    assert.equal(launched2.ok, true);
    assert.equal(win.isMinimized(), true);
    h.spawnedChildren[1].emit('error', new Error('spawn failed'));
    assert.equal(win.isMinimized(), false, 'mainWindow must restore on child error');
    assert.equal(win.isVisible(), true);

    // 9. Tray Quit menu item sets isQuitting, destroys tray, and quits cleanly without prompt
    const settingsSave = h.ipcHandlers.get('settings:save');
    await settingsSave(authEv, { closeAction: 'ask' });
    win.webContents.sent.length = 0;
    tray.menu.template[3].click();
    assert.equal(tray.isDestroyed(), true, 'Tray Quit must destroy tray');
    assert.equal(h.getQuitCalls(), 1, 'Tray Quit must call app.quit()');
    assert.equal(win.isDestroyed(), true, 'mainWindow closes cleanly during Tray Quit');
    assert.equal(
      win.webContents.sent.some((m) => m.channel === 'window:close-requested'),
      false,
      'Tray Quit must never show close prompt'
    );
  } finally {
    h.cleanup();
  }
});

test('main.js live lifecycle: closeAction=quit, before-quit bypass, and updater:install bypass never prompt', async () => {
  // Case A: closeAction='quit' closes cleanly & destroys tray without prompt
  const h1 = createFakeElectronHarness({ initialCloseAction: 'quit' });
  try {
    await new Promise((r) => setImmediate(r));
    const win = h1.createdWindows[0];
    const tray = h1.createdTrays[0];
    const closed = win.close();
    assert.equal(closed, true, 'closeAction=quit must allow close immediately');
    assert.equal(tray.isDestroyed(), true, 'tray destroyed when closing with closeAction=quit');
    assert.equal(
      win.webContents.sent.some((m) => m.channel === 'window:close-requested'),
      false
    );
    await new Promise((r) => setImmediate(r));
    assert.ok(h1.getQuitCalls() >= 1, 'app.quit() triggered for closeAction=quit');
  } finally {
    h1.cleanup();
  }

  // Case B: OS before-quit bypasses close prompt even when closeAction='ask'
  const h2 = createFakeElectronHarness({ initialCloseAction: 'ask' });
  try {
    await new Promise((r) => setImmediate(r));
    const win = h2.createdWindows[0];
    h2.app.emit('before-quit');
    const closed = win.close();
    assert.equal(closed, true, 'before-quit must bypass close prompt');
    assert.equal(
      win.webContents.sent.some((m) => m.channel === 'window:close-requested'),
      false
    );
  } finally {
    h2.cleanup();
  }

  // Case C: updater:install bypasses close prompt and destroys tray
  const h3 = createFakeElectronHarness({ isPackaged: true, initialCloseAction: 'ask' });
  try {
    await new Promise((r) => setImmediate(r));
    const win = h3.createdWindows[0];
    const tray = h3.createdTrays[0];
    const installHandler = h3.ipcHandlers.get('updater:install');
    const res = await installHandler(h3.authorizedEvent(win));
    assert.equal(res.ok, true);
    assert.equal(h3.getQuitAndInstallCalls(), 1);
    assert.equal(tray.isDestroyed(), true, 'updater:install must destroy tray');
    assert.equal(win.close(), true, 'updater:install must allow window close without prompt');
  } finally {
    h3.cleanup();
  }
});

test('platform_bridge.js: exposes closeAction default, normalizes web storage, and wires Electron onCloseRequested/resolveWindowClose', async () => {
  const bridgeSrc = readClient('renderer/platform_bridge.js');

  // 1. Web mode
  const store = new Map();
  const webWin = {
    location: { protocol: 'http:', origin: 'http://127.0.0.1:8080', hostname: '127.0.0.1' },
    localStorage: {
      getItem: (k) => (store.has(k) ? store.get(k) : null),
      setItem: (k, v) => store.set(k, String(v)),
    },
    screen: { width: 1920, height: 1080 },
    addEventListener: () => {},
    removeEventListener: () => {},
  };
  webWin.window = webWin;
  vm.runInNewContext(bridgeSrc, webWin);
  const webPlat = webWin.AntsPlatform;
  assert.equal(webPlat.isElectron, false);
  assert.equal(webPlat.DEFAULT_SETTINGS.closeAction, 'ask');
  assert.equal((await webPlat.loadSettings()).closeAction, 'ask');
  assert.equal((await webPlat.saveSettings({ closeAction: 'tray' })).closeAction, 'tray');
  assert.equal((await webPlat.saveSettings({ closeAction: 'bogus' })).closeAction, 'tray', 'invalid closeAction must not overwrite saved choice');
  assert.equal(typeof webPlat.onCloseRequested(() => {}), 'function');
  const webResolve = await webPlat.resolveWindowClose({ action: 'tray', remember: false });
  assert.deepEqual({ ...webResolve }, { ok: false, action: 'cancel' });

  // 2. Electron mode
  let subscribedCb = null;
  let unsubscribed = false;
  const resolvedPayloads = [];
  const elecWin = {
    location: { protocol: 'file:', origin: 'null', hostname: '' },
    antsBridge: {
      getPlatformInfo: async () => ({ os: 'win32' }),
      listMaps: async () => [],
      fetchMatchHistory: async () => ({ ok: true, items: [] }),
      loadSettings: async () => ({ closeAction: 'ask' }),
      saveSettings: async (p) => p,
      loadGameSettings: async () => ({}),
      saveGameSettings: async (p) => p,
      fetchHubState: async () => ({ online: false }),
      launchGame: async () => ({ ok: true }),
      onGameStatus: () => () => {},
      onCloseRequested: (cb) => {
        subscribedCb = cb;
        return () => {
          unsubscribed = true;
        };
      },
      resolveWindowClose: async (payload) => {
        resolvedPayloads.push(payload);
        return { ok: true, action: payload.action };
      },
    },
    addEventListener: () => {},
    removeEventListener: () => {},
  };
  elecWin.window = elecWin;
  vm.runInNewContext(bridgeSrc, elecWin);
  const elecPlat = elecWin.AntsPlatform;
  assert.equal(elecPlat.isElectron, true);
  assert.equal(elecPlat.DEFAULT_SETTINGS.closeAction, 'ask');

  let fired = 0;
  const unsub = elecPlat.onCloseRequested(() => { fired += 1; });
  assert.equal(typeof subscribedCb, 'function');
  subscribedCb();
  assert.equal(fired, 1);
  unsub();
  assert.equal(unsubscribed, true);

  const res = await elecPlat.resolveWindowClose({ action: 'tray', remember: true });
  assert.deepEqual(res, { ok: true, action: 'tray' });
  assert.deepEqual(resolvedPayloads, [{ action: 'tray', remember: true }]);
});

test('Preview 13 UI & VM behavior: Close Window modal, Don\'t ask again sync, Cancel/Esc, and Settings -> Gameplay 3-way selector', async () => {
  const html = readClient('renderer/index.html');
  const stylesCss = readClient('renderer/styles.css');
  const themesCss = readClient('renderer/themes.css');
  const modalsSrc = readClient('renderer/ui_modals.js');
  const appJs = readClient('renderer/app.js');

  // Verify zero duplicate IDs in index.html
  const idCounts = new Map();
  for (const m of html.matchAll(/\bid="([^"]+)"/g)) {
    idCounts.set(m[1], (idCounts.get(m[1]) || 0) + 1);
  }
  const dupes = Array.from(idCounts.entries()).filter(([, c]) => c > 1);
  assert.deepEqual(dupes, [], `index.html must have zero duplicate IDs, found: ${JSON.stringify(dupes)}`);

  // Verify zero innerHTML sinks in ui_modals.js and American English spelling in touched files
  assert.equal(/\.innerHTML\s*=/.test(modalsSrc), false, 'ui_modals.js must never use innerHTML');
  const britishColorRe = new RegExp('\\bcolo' + 'ur\\b', 'i');
  for (const rel of [
    'src/security_guards.js',
    'main.js',
    'preload.js',
    'renderer/platform_bridge.js',
    'renderer/index.html',
    'renderer/styles.css',
    'renderer/themes.css',
    'renderer/ui_modals.js',
  ]) {
    assert.equal(britishColorRe.test(readClient(rel)), false, `${rel} must use American English spelling`);
  }

  // Verify all 6 light themes cover Preview 13 modal & segmented control in themes.css
  for (const lt of ['sunlit-sandstone', 'meadow-morning', 'picnic-linen', 'glacier-daylight', 'honeycomb-ivory', 'lavender-mist']) {
    assert.ok(themesCss.includes(`[data-theme="${lt}"]`), `themes.css defines ${lt}`);
  }
  assert.ok(themesCss.includes('.close-prompt-modal'), 'themes.css styles .close-prompt-modal');
  assert.ok(themesCss.includes('.seg-close-btn.active'), 'themes.css styles light-theme .seg-close-btn.active');
  assert.ok(stylesCss.includes('.close-prompt-modal'), 'styles.css styles .close-prompt-modal');
  assert.ok(stylesCss.includes('.seg-close-action'), 'styles.css styles .seg-close-action');

  // Verify every launchGame call in app.js & match_history.js spreads autoMinimize via buildCommonDisplayLaunchOpts
  const appLaunchCalls = appJs.match(/platform\.launchGame\(/g) || [];
  assert.ok(appLaunchCalls.length >= 6, 'app.js launchGame call sites present');
  assert.ok(appJs.includes('autoMinimize: state.settings.autoMinimizeOnLaunch !== false'));
  assert.ok(appJs.includes('platform.onCloseRequested('), 'app.js subscribes to onCloseRequested');
  assert.ok(appJs.includes('onCloseActionRemembered'), 'app.js syncs remembered closeAction into state.settings');

  // Execute real ui_modals.js in VM
  class StubNode {
    constructor(id, tag = 'div') {
      this.id = id;
      this.tagName = tag.toUpperCase();
      this.value = '';
      this.checked = false;
      this.textContent = '';
      this.disabled = false;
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
    removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    click(ev) {
      for (const fn of this.listeners.click || []) fn({ target: this, preventDefault: () => {}, ...(ev || {}) });
    }
    focus() { this._focused = true; }
    querySelectorAll(sel) {
      const cls = sel.startsWith('.') ? sel.slice(1) : '';
      return this.childNodes.filter((c) => !cls || c.classList.contains(cls));
    }
  }

  function mountModals({ isElectron }) {
    const domById = new Map();
    const ensureNode = (id, tag) => {
      if (!domById.has(id)) domById.set(id, new StubNode(id, tag));
      return domById.get(id);
    };
    for (const id of [
      'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
      'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
      'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
      'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
      'gameplayCloseActionRow', 'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize',
      'toggleMapZoom', 'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'toggleInGameChat', 'setPlayerName',
      'settingsAppVersion', 'settingsOverlay', 'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings',
      'btnResetSettings', 'guestWelcomeOverlay', 'guestWelcomeModal', 'guestWelcomeAvatar', 'guestWelcomeName',
      'guestWelcomeContinueName', 'btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeContinue',
      'btnCloseHostPrompt', 'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'hostRoomTitleInput',
      'closePromptOverlay', 'closePromptModal', 'chkCloseDontAsk', 'btnClosePromptTray', 'btnClosePromptQuit',
      'btnClosePromptCancel', 'btnClosePromptDismiss',
    ]) {
      ensureNode(id);
    }
    ensureNode('closePromptOverlay').classList.add('hidden');
    ensureNode('settingsOverlay').classList.add('hidden');
    ensureNode('hostPromptOverlay').classList.add('hidden');
    ensureNode('guestWelcomeOverlay').classList.add('hidden');

    const closeGroup = ensureNode('setCloseActionGroup');
    const segBtns = {};
    for (const val of ['ask', 'tray', 'quit']) {
      const b = new StubNode(`segClose_${val}`, 'button');
      b.classList.add('seg-close-btn');
      if (val === 'ask') b.classList.add('active');
      b.dataset.value = val;
      closeGroup.appendChild(b);
      segBtns[val] = b;
    }

    const winListeners = {};
    const modalsWin = {
      document: {
        documentElement: { dataset: {} },
        activeElement: null,
        getElementById: (id) => domById.get(id) || null,
        createElement: (tag) => new StubNode('', tag),
      },
      addEventListener: (type, fn) => {
        (winListeners[type] = winListeners[type] || []).push(fn);
      },
      dispatch: (type, ev) => {
        for (const fn of winListeners[type] || []) fn({ preventDefault: () => {}, stopImmediatePropagation: () => {}, ...(ev || {}) });
      },
    };
    modalsWin.window = modalsWin;
    vm.runInNewContext(modalsSrc, modalsWin);

    let settings = {
      playerName: 'Player',
      theme: 'colony-obsidian',
      displayMode: 'borderless',
      resolution: '1920x1080',
      displayIndex: 0,
      graphicsQuality: 'high',
      shadows: true,
      zoomEnabled: true,
      showFps: false,
      showPing: true,
      autoMinimizeOnLaunch: true,
      closeAction: 'ask',
    };
    const resolvedCloseCalls = [];
    const rememberedCalls = [];
    const ctrl = modalsWin.AntsModals.createModalsController({
      platform: {
        isElectron,
        APP_VERSION: '0.24.3',
        DEFAULT_SETTINGS: { ...settings },
        DEFAULT_GAME_SETTINGS: {
          master: 100, mute: false, soundVolume: 100, musicVolume: 65, cantGoVolume: 50,
          displayMode: 'borderless', resolution: '1920x1080', fullscreen: true, aspect: '16:9',
          graphicsQuality: 'high', shadows: true, zoomEnabled: true, showFps: false, showPing: false,
          scrollSpeed: 50, cursorSize: 50, antHealth: 'hurt', antHealthStyle: 'bar', healthChanges: true,
          chatFilter: 'all', chat: true,
        },
        loadGameSettings: async () => ({}),
        saveGameSettings: async (p) => p,
        saveSettings: async (patch) => {
          settings = { ...settings, ...patch };
          return settings;
        },
        resolveWindowClose: async (payload) => {
          resolvedCloseCalls.push(payload);
          return { ok: true, action: payload.action };
        },
      },
      showToast: () => {},
      getSettings: () => settings,
      getPlatformInfo: () => ({ appVersion: '0.24.3', displays: [] }),
      isHubOnline: () => true,
      isDiscordSignedIn: () => false,
      openUnifiedLobby: () => {},
      triggerDiscordLogin: async () => false,
      onCloseActionRemembered: (act) => {
        rememberedCalls.push(act);
        settings.closeAction = act;
      },
      onSettingsSaved: (next) => {
        settings = { ...settings, ...next };
      },
    });
    ctrl.wireModalEvents();
    return { ctrl, $: ensureNode, segBtns, modalsWin, getSettings: () => settings, resolvedCloseCalls, rememberedCalls };
  }

  // 1. Web mode hides #gameplayCloseActionRow cleanly
  const webCtx = mountModals({ isElectron: false });
  await webCtx.ctrl.openSettingsModal('gameplay');
  assert.equal(webCtx.$('gameplayCloseActionRow').classList.contains('hidden'), true, 'web mode must hide Electron close action setting');

  // 2. Electron mode shows #gameplayCloseActionRow, switches 3-way segmented control, saves, resets
  const elCtx = mountModals({ isElectron: true });
  await elCtx.ctrl.openSettingsModal('gameplay');
  assert.equal(elCtx.$('gameplayCloseActionRow').classList.contains('hidden'), false, 'Electron mode shows close action setting');
  assert.equal(elCtx.segBtns.ask.classList.contains('active'), true);
  assert.equal(elCtx.segBtns.ask.getAttribute('aria-pressed'), 'true');

  elCtx.segBtns.tray.click();
  assert.equal(elCtx.segBtns.tray.classList.contains('active'), true);
  assert.equal(elCtx.segBtns.ask.classList.contains('active'), false);
  await elCtx.$('btnSaveSettings').listeners.click[0]();
  assert.equal(elCtx.getSettings().closeAction, 'tray');

  await elCtx.ctrl.openSettingsModal('gameplay');
  assert.equal(elCtx.segBtns.tray.classList.contains('active'), true);
  elCtx.$('btnResetSettings').click();
  assert.equal(elCtx.segBtns.ask.classList.contains('active'), true);
  await elCtx.$('btnSaveSettings').listeners.click[0]();
  assert.equal(elCtx.getSettings().closeAction, 'ask');

  // 3. Preview 13 Close Prompt Modal: open -> Minimize to Tray without checkbox
  assert.equal(elCtx.ctrl.openClosePrompt(), true);
  assert.equal(elCtx.ctrl.isClosePromptOpen(), true);
  assert.equal(elCtx.$('closePromptOverlay').classList.contains('hidden'), false);
  assert.equal(elCtx.$('chkCloseDontAsk').checked, false);

  elCtx.$('btnClosePromptTray').click();
  await new Promise((r) => setImmediate(r));
  assert.equal(elCtx.ctrl.isClosePromptOpen(), false);
  assert.equal(elCtx.$('closePromptOverlay').classList.contains('hidden'), true);
  assert.deepEqual({ ...elCtx.resolvedCloseCalls.pop() }, { action: 'tray', remember: false });
  assert.equal(elCtx.rememberedCalls.length, 0);

  // 4. Open -> check "Don't ask again" + Minimize to Tray -> syncs state.settings & Settings UI immediately!
  await elCtx.ctrl.openSettingsModal('gameplay');
  elCtx.ctrl.openClosePrompt();
  elCtx.$('chkCloseDontAsk').checked = true;
  elCtx.$('btnClosePromptTray').click();
  await new Promise((r) => setImmediate(r));
  assert.deepEqual({ ...elCtx.resolvedCloseCalls.pop() }, { action: 'tray', remember: true });
  assert.deepEqual(elCtx.rememberedCalls, ['tray']);
  assert.equal(elCtx.getSettings().closeAction, 'tray');
  assert.equal(elCtx.segBtns.tray.classList.contains('active'), true, 'open Settings modal must immediately reflect remembered tray choice');

  // 5. Open -> check "Don't ask again" + Quit App
  elCtx.ctrl.openClosePrompt();
  assert.equal(elCtx.$('chkCloseDontAsk').checked, false, 'reopening prompt resets checkbox to unchecked');
  elCtx.$('chkCloseDontAsk').checked = true;
  elCtx.$('btnClosePromptQuit').click();
  await new Promise((r) => setImmediate(r));
  assert.deepEqual({ ...elCtx.resolvedCloseCalls.pop() }, { action: 'quit', remember: true });
  assert.equal(elCtx.getSettings().closeAction, 'quit');

  // 6. Cancel, X button, backdrop click, and Escape all resolve as cancel with remember=false and keep Settings open behind it
  for (const trigger of [
    () => elCtx.$('btnClosePromptCancel').click(),
    () => elCtx.$('btnClosePromptDismiss').click(),
    () => elCtx.$('closePromptOverlay').click({ target: elCtx.$('closePromptOverlay') }),
    () => elCtx.modalsWin.dispatch('keydown', { key: 'Escape' }),
  ]) {
    elCtx.ctrl.openClosePrompt();
    elCtx.$('chkCloseDontAsk').checked = true;
    const beforeRememberCount = elCtx.rememberedCalls.length;
    trigger();
    await new Promise((r) => setImmediate(r));
    assert.equal(elCtx.ctrl.isClosePromptOpen(), false);
    assert.deepEqual({ ...elCtx.resolvedCloseCalls.pop() }, { action: 'cancel', remember: false });
    assert.equal(elCtx.rememberedCalls.length, beforeRememberCount, 'cancel/Esc must never remember choice');
    assert.equal(elCtx.ctrl.isSettingsOpen(), true, 'canceling close prompt must not close Settings underneath');
  }
});
