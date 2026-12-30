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
const splashMod = require('../src/launch_splash');

function createFakeTimerHarness() {
  let nextId = 1;
  const timers = new Map();
  return {
    setTimeout(fn, ms) {
      const id = nextId++;
      timers.set(id, { id, fn, ms });
      return id;
    },
    clearTimeout(id) {
      timers.delete(id);
    },
    pendingCount() {
      return timers.size;
    },
    pendingList() {
      return Array.from(timers.values());
    },
    fireNext() {
      const first = timers.values().next().value;
      assert.ok(first, 'expected at least one pending timer');
      timers.delete(first.id);
      first.fn();
      return first;
    },
    fireByDelay(ms) {
      for (const entry of timers.values()) {
        if (entry.ms === ms) {
          timers.delete(entry.id);
          entry.fn();
          return entry;
        }
      }
      assert.fail(`no pending timer with delay ${ms}ms`);
    },
  };
}

function createMockSplashWindowClass(createdList) {
  return class MockSplashWindow extends EventEmitter {
    constructor(cfg) {
      super();
      this.cfg = cfg || {};
      this._destroyed = false;
      this._visible = this.cfg.show === false ? false : true;
      this.calls = [];
      this.loadedFile = null;
      this.loadedOptions = null;
      this.webContents = new EventEmitter();
      this.webContents.setWindowOpenHandler = (handler) => { this.openWindow = handler; };
      this.webContents.sent = [];
      this.webContents.isDestroyed = () => this._destroyed;
      this.webContents.setZoomFactor = (factor) => {
        this.calls.push(`setZoomFactor:${factor}`);
      };
      this.webContents.send = (channel, payload) => {
        this.webContents.sent.push({ channel, payload });
      };
      createdList.push(this);
    }
    setMenuBarVisibility(flag) {
      this.calls.push(`setMenuBarVisibility:${Boolean(flag)}`);
    }
    setContentSize(width, height) {
      this.calls.push(`setContentSize:${width}x${height}`);
    }
    loadFile(filePath, opts) {
      this.loadedFile = filePath;
      this.loadedOptions = opts || null;
      this.calls.push('loadFile');
      return Promise.resolve();
    }
    show() {
      this._visible = true;
      this.calls.push('show');
    }
    showInactive() {
      this._visible = true;
      this.calls.push('showInactive');
    }
    isVisible() {
      return this._visible;
    }
    setIgnoreMouseEvents(flag) {
      this.calls.push(`setIgnoreMouseEvents:${Boolean(flag)}`);
    }
    setAlwaysOnTop(flag, level) {
      this.calls.push(`setAlwaysOnTop:${Boolean(flag)}:${level || ''}`);
    }
    isDestroyed() {
      return this._destroyed;
    }
    destroy() {
      this._destroyed = true;
      this.calls.push('destroy');
      this.emit('closed');
    }
    close() {
      this._destroyed = true;
      this.calls.push('close');
      this.emit('closed');
    }
  };
}

test('launch_splash helpers: formatLaunchMapName, formatLaunchModeLabel, computeSplashBounds, isGameReadyLine', () => {
  assert.equal(splashMod.formatLaunchMapName('TREASURE.LVL', 'online'), 'Treasure');
  assert.equal(splashMod.formatLaunchMapName('C:\\maps\\BIG_ISLAND.lvl', 'local'), 'Big Island');
  assert.equal(splashMod.formatLaunchMapName('Community_Arena-2.lvl', 'online'), 'Community Arena 2');
  assert.equal(splashMod.formatLaunchMapName('', 'tutorial'), 'Interactive Tutorial');
  assert.equal(splashMod.formatLaunchMapName('', 'local'), 'Ants & Uncles');

  assert.equal(splashMod.formatLaunchModeLabel('online'), 'ONLINE MATCH');
  assert.equal(splashMod.formatLaunchModeLabel('local'), 'LOCAL MATCH');
  assert.equal(splashMod.formatLaunchModeLabel('spectate'), 'SPECTATING');
  assert.equal(splashMod.formatLaunchModeLabel('replay'), 'REPLAY');
  assert.equal(splashMod.formatLaunchModeLabel('tutorial'), 'TUTORIAL');
  assert.equal(splashMod.formatLaunchModeLabel('unknown'), 'MATCH');

  assert.equal(splashMod.formatLaunchStatus('Treasure', 'online'), 'Starting Treasure...');
  assert.equal(splashMod.formatLaunchStatus('Treasure', 'local'), 'Starting Treasure...');
  assert.equal(splashMod.formatLaunchStatus('Interactive Tutorial', 'tutorial'), 'Starting Interactive Tutorial...');
  assert.equal(splashMod.formatLaunchStatus('Treasure', 'spectate'), 'Starting Treasure live stream...');
  assert.equal(splashMod.formatLaunchStatus('Treasure', 'replay'), 'Loading Treasure replay...');

  const centered = splashMod.computeSplashBounds({ x: 1920, y: 0, width: 2560, height: 1440 }, 480, 310);
  assert.deepEqual(centered, { x: 2960, y: 565, width: 480, height: 310 });

  assert.equal(splashMod.isGameReadyLine('[ANTS_WINDOW_READY]'), true);
  assert.equal(splashMod.isGameReadyLine('  [ants_window_ready]  '), true);
  assert.equal(splashMod.isGameReadyLine('[ANTS_EXIT_ACTION] back_to_lobby'), false);
  assert.equal(splashMod.isGameReadyLine(''), false);
});

test('launch_splash controller: show, update, and hide-on-ready with smooth fade-out', () => {
  const created = [];
  const MockWin = createMockSplashWindowClass(created);
  const timers = createFakeTimerHarness();
  const transitions = [];
  const screenApi = {
    getAllDisplays: () => [
      { workArea: { x: 0, y: 0, width: 1920, height: 1080 } },
      { workArea: { x: 1920, y: 0, width: 2560, height: 1440 } },
    ],
  };

  const ctrl = splashMod.createLaunchSplashController({
    BrowserWindow: MockWin,
    screen: screenApi,
    readyFallbackMs: 2600,
    fadeOutMs: 320,
    maxTimeoutMs: 12000,
    setTimeout: timers.setTimeout,
    clearTimeout: timers.clearTimeout,
    onStateChange: (s) => transitions.push(s),
  });

  // 1. Show splash on display 1
  const shown = ctrl.show({
    mapName: 'TREASURE.LVL',
    launchKind: 'online',
    status: 'Connecting...',
    progress: 20,
    displayIndex: 1,
  });
  assert.equal(shown.visible, true);
  assert.equal(shown.phase, 'showing');
  assert.equal(shown.mapName, 'Treasure');
  assert.equal(shown.modeLabel, 'ONLINE MATCH');
  assert.equal(shown.status, 'Connecting...');
  assert.equal(shown.progress, 20);

  assert.equal(created.length, 1);
  const win = created[0];
  assert.equal(win.cfg.frame, false);
  assert.equal(win.cfg.useContentSize, true, 'splash window sizes viewport content directly without outer frame margin (#479)');
  assert.equal(win.cfg.thickFrame, false, 'splash window disables Windows WS_THICKFRAME non-client border (#479)');
  assert.equal(win.cfg.roundedCorners, false);
  assert.equal(win.cfg.autoHideMenuBar, true);
  assert.equal(win.cfg.hasShadow, false);
  assert.equal(win.cfg.show, false, 'splash window must stay hidden until painted (#479)');
  assert.equal(win.isVisible(), false, 'unpainted splash window is not visible before ready-to-show');
  assert.equal(win.cfg.focusable, false);
  assert.equal(win.cfg.alwaysOnTop, true);
  assert.equal(win.cfg.skipTaskbar, true);
  assert.equal(win.cfg.x, 2960);
  assert.equal(win.cfg.y, 565);
  assert.equal(win.cfg.webPreferences.sandbox, true);
  assert.equal(win.cfg.webPreferences.webSecurity, true);
  assert.equal(win.cfg.webPreferences.allowRunningInsecureContent, false);
  assert.equal(win.cfg.webPreferences.webviewTag, false);
  for (const name of ['will-navigate', 'will-redirect']) {
    let prevented = false;
    win.webContents.emit(name, { preventDefault() { prevented = true; } }, 'https://example.org');
    assert.ok(prevented);
  }
  assert.deepEqual(win.openWindow({ url: 'https://example.org' }), { action: 'deny' });
  assert.equal(win.cfg.webPreferences.contextIsolation, true);
  assert.equal(win.cfg.webPreferences.nodeIntegration, false);
  assert.equal(win.cfg.webPreferences.zoomFactor, 1);
  assert.equal(win.cfg.webPreferences.paintWhenInitiallyHidden, true);
  assert.equal(win.cfg.webPreferences.backgroundThrottling, false);
  assert.ok(win.calls.includes('setMenuBarVisibility:false'));
  assert.ok(win.calls.includes('setContentSize:480x310'));
  assert.ok(win.calls.includes('setZoomFactor:1'));
  assert.ok(win.calls.includes('setIgnoreMouseEvents:true'));
  assert.ok(win.loadedOptions && win.loadedOptions.query.map === 'Treasure');
  assert.equal(win.loadedOptions.query.status, 'Connecting...');

  // 2. First paint reveals via showInactive(), then update status and progress
  win.emit('ready-to-show');
  assert.equal(win.isVisible(), true, 'splash window becomes visible on ready-to-show');
  assert.ok(win.calls.includes('showInactive'), 'splash reveals non-focusingly via showInactive');
  win.webContents.emit('did-finish-load');
  ctrl.update({ status: 'Launching match...', progress: 84 });
  const lastUpdate = win.webContents.sent[win.webContents.sent.length - 1];
  assert.equal(lastUpdate.channel, 'splash:update');
  assert.equal(lastUpdate.payload.status, 'Launching match...');
  assert.equal(lastUpdate.payload.progress, 84);
  assert.equal(lastUpdate.payload.fadingOut, false);

  // 3. Schedule fallback, then markReady early (simulating native window ready)
  ctrl.scheduleReadyFallback();
  assert.equal(timers.pendingCount(), 2, 'maxTimeout + readyFallback timers active');

  const readyState = ctrl.markReady();
  assert.equal(readyState.phase, 'ready');
  assert.equal(readyState.progress, 100);
  assert.equal(readyState.fadingOut, true);
  assert.equal(win.isDestroyed(), false, 'window stays alive during fade-out');
  assert.equal(timers.pendingCount(), 1, 'only fadeOut timer remains');

  const readyMsg = win.webContents.sent[win.webContents.sent.length - 1];
  assert.equal(readyMsg.payload.fadingOut, true);
  assert.equal(readyMsg.payload.progress, 100);

  // 4. Fire fadeOut timer -> window destroyed and state idle
  timers.fireByDelay(320);
  assert.equal(win.isDestroyed(), true);
  assert.equal(ctrl.getState().visible, false);
  assert.equal(ctrl.getState().phase, 'idle');
  assert.equal(ctrl.getState().lastHideReason, 'ready');
  assert.equal(timers.pendingCount(), 0);
});

test('launch_splash controller: readyFallback and hard maxTimeout dismiss cleanly', () => {
  const created = [];
  const MockWin = createMockSplashWindowClass(created);
  const timers = createFakeTimerHarness();

  const ctrl = splashMod.createLaunchSplashController({
    BrowserWindow: MockWin,
    readyFallbackMs: 2000,
    fadeOutMs: 250,
    maxTimeoutMs: 10000,
    setTimeout: timers.setTimeout,
    clearTimeout: timers.clearTimeout,
  });

  // Fallback path
  ctrl.show({ mapName: 'GAUNTLET.LVL', launchKind: 'local' });
  ctrl.scheduleReadyFallback();
  timers.fireByDelay(2000);
  assert.equal(ctrl.getState().phase, 'ready');
  timers.fireByDelay(250);
  assert.equal(ctrl.getState().visible, false);
  assert.equal(ctrl.getState().lastHideReason, 'ready');
  assert.equal(created[0].isDestroyed(), true);

  // Hard timeout path (e.g. hung pre-spawn fetch)
  ctrl.show({ mapName: 'ISLANDS.LVL', launchKind: 'spectate' });
  assert.equal(ctrl.getState().visible, true);
  timers.fireByDelay(10000);
  assert.equal(ctrl.getState().visible, false);
  assert.equal(ctrl.getState().lastHideReason, 'timeout');
  assert.equal(created[1].isDestroyed(), true);
  assert.equal(timers.pendingCount(), 0);
});

test('launch_splash controller: hide-on-error and hide-on-exit recover cleanly for subsequent launches', () => {
  const created = [];
  const MockWin = createMockSplashWindowClass(created);
  const timers = createFakeTimerHarness();

  const ctrl = splashMod.createLaunchSplashController({
    BrowserWindow: MockWin,
    readyFallbackMs: 2600,
    fadeOutMs: 320,
    maxTimeoutMs: 12000,
    setTimeout: timers.setTimeout,
    clearTimeout: timers.clearTimeout,
  });

  // Launch 1 fails with error
  ctrl.show({ mapName: 'SMALL.LVL', launchKind: 'local' });
  ctrl.scheduleReadyFallback();
  ctrl.hide('error');
  assert.equal(created[0].isDestroyed(), true);
  assert.equal(ctrl.getState().visible, false);
  assert.equal(ctrl.getState().lastHideReason, 'error');
  assert.equal(timers.pendingCount(), 0, 'all timers cleared on error');

  // Launch 2 exits early
  ctrl.show({ mapName: 'MEDIUM.LVL', launchKind: 'online' });
  ctrl.scheduleReadyFallback();
  ctrl.hide('exit');
  assert.equal(created[1].isDestroyed(), true);
  assert.equal(ctrl.getState().visible, false);
  assert.equal(ctrl.getState().lastHideReason, 'exit');
  assert.equal(timers.pendingCount(), 0, 'all timers cleared on exit');

  // Launch 3 succeeds after previous failures
  ctrl.show({ mapName: 'TINY.LVL', launchKind: 'local' });
  assert.equal(ctrl.getState().visible, true);
  assert.equal(ctrl.getState().mapName, 'Tiny');
  ctrl.dispose();
  assert.equal(created[2].isDestroyed(), true);
  assert.equal(timers.pendingCount(), 0);
});

test('#479 regression: never flashes unpainted black box, defaults to "Starting <Map>...", delivers data-URI logo, and resolves waitForFirstPaint', async () => {
  const created = [];
  const MockWin = createMockSplashWindowClass(created);
  const timers = createFakeTimerHarness();

  const ctrl = splashMod.createLaunchSplashController({
    BrowserWindow: MockWin,
    didLoadRevealMs: 48,
    firstPaintWaitMs: 220,
    maxTimeoutMs: 12000,
    setTimeout: timers.setTimeout,
    clearTimeout: timers.clearTimeout,
  });

  // 1. Default status says "Starting Treasure..." and window stays hidden before paint
  const s1 = ctrl.show({ mapName: 'TREASURE.LVL', launchKind: 'local' });
  assert.equal(s1.status, 'Starting Treasure...');
  assert.equal(created[0].cfg.show, false);
  assert.equal(created[0].isVisible(), false);
  assert.equal(ctrl.isWindowShown(), false);

  // waitForFirstPaint resolves immediately once ready-to-show fires
  let paintResolved = false;
  const paintPromise = ctrl.waitForFirstPaint().then((shown) => {
    paintResolved = shown;
  });
  await Promise.resolve();
  assert.equal(paintResolved, false, 'waitForFirstPaint waits while window is still unpainted');

  created[0].emit('ready-to-show');
  await paintPromise;
  assert.equal(paintResolved, true);
  assert.equal(ctrl.isWindowShown(), true);
  assert.equal(created[0].isVisible(), true);
  assert.ok(created[0].calls.includes('showInactive'));

  // did-finish-load pushes data:image/png;base64 logoSrc for packaged ASAR reliability
  created[0].webContents.emit('did-finish-load');
  const sentPayload = created[0].webContents.sent[created[0].webContents.sent.length - 1].payload;
  assert.equal(sentPayload.status, 'Starting Treasure...');
  assert.match(sentPayload.logoSrc, /^data:image\/png;base64,/, 'splash:update delivers inline PNG data URI logo');
  ctrl.hide('done1');

  // 2. Fallback: if ready-to-show never fires, did-finish-load reveals cleanly after 48ms
  ctrl.show({ mapName: 'ISLANDS.LVL', launchKind: 'online' });
  assert.equal(created[1].isVisible(), false);
  created[1].webContents.emit('did-finish-load');
  assert.equal(created[1].isVisible(), false, 'waits 48ms grace window for compositor frame');
  timers.fireByDelay(48);
  assert.equal(created[1].isVisible(), true, 'did-finish-load fallback reveals painted window');
  ctrl.dispose();
  assert.equal(timers.pendingCount(), 0);
});

test('renderer launch_splash.js: renders query params and applies live splash:update + fade-out', () => {
  const scriptSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'launch_splash.js'), 'utf8');
  const htmlSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'launch_splash.html'), 'utf8');
  const cssSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'launch_splash.css'), 'utf8');

  assert.match(htmlSrc, /Content-Security-Policy/i, 'launch_splash.html must declare a strict CSP');
  assert.match(htmlSrc, /ants_logo\.png/, 'launch_splash.html must include Ants & Uncles logo');
  assert.match(cssSrc, /@keyframes\s+launchSplashShimmer/, 'launch_splash.css animates the loading bar (#479)');
  assert.match(cssSrc, /html,\s*body\s*\{[^}]*position:\s*fixed;[^}]*inset:\s*0;[^}]*width:\s*100vw;[^}]*height:\s*100vh;/s, 'html/body pin edge-to-edge (#479)');
  assert.match(cssSrc, /\.launch-splash-root\s*\{[^}]*position:\s*fixed;[^}]*inset:\s*0;[^}]*width:\s*100vw;[^}]*height:\s*100vh;/s, 'root fills viewport edge-to-edge (#479)');
  assert.match(cssSrc, /inset\s+0\s+0\s+0\s+1px\s+rgba\(240,\s*188,\s*86/, 'gold trim uses inset box-shadow instead of outer border (#479)');

  const classes = new Set();
  const nodes = {
    launchSplashRoot: {
      classList: {
        add: (c) => classes.add(c),
        remove: (c) => classes.delete(c),
        contains: (c) => classes.has(c),
      },
    },
    launchSplashMode: { textContent: '' },
    launchSplashMap: { textContent: '' },
    launchSplashBar: { style: { width: '0%' } },
    launchSplashStatus: { textContent: '' },
  };

  let registeredCb = null;
  const sandbox = {
    URLSearchParams,
    document: {
      readyState: 'complete',
      getElementById: (id) => nodes[id] || null,
      addEventListener: () => {},
    },
    window: {
      location: { search: '?map=Treasure&mode=ONLINE%20MATCH&status=Connecting...&progress=25' },
      antsLaunchSplash: {
        onUpdate: (cb) => {
          registeredCb = cb;
          return () => {};
        },
      },
    },
  };

  vm.runInNewContext(scriptSrc, sandbox);
  assert.equal(nodes.launchSplashMap.textContent, 'Treasure');
  assert.equal(nodes.launchSplashMode.textContent, 'ONLINE MATCH');
  assert.equal(nodes.launchSplashStatus.textContent, 'Connecting...');
  assert.equal(nodes.launchSplashBar.style.width, '25%');
  assert.equal(classes.has('fade-out'), false);

  assert.equal(typeof registeredCb, 'function');
  registeredCb({
    mapName: 'Gauntlet',
    modeLabel: 'LOCAL MATCH',
    status: 'Match ready!',
    progress: 100,
    fadingOut: true,
  });
  assert.equal(nodes.launchSplashMap.textContent, 'Gauntlet');
  assert.equal(nodes.launchSplashMode.textContent, 'LOCAL MATCH');
  assert.equal(nodes.launchSplashStatus.textContent, 'Match ready!');
  assert.equal(nodes.launchSplashBar.style.width, '100%');
  assert.equal(classes.has('fade-out'), true);
});

function createMainHarness() {
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-launch-splash-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const powerEvents = new EventEmitter();
  const createdWindows = [];
  const spawnedChildren = [];

  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor(url) {
      super();
      this.id = createdWindows.length + 1;
      this.mainFrame = { url };
      this.sent = [];
      this._url = url;
    }
    send(channel, payload) {
      this.sent.push({ channel, payload });
    }
    setWindowOpenHandler() {}
    setUserAgent() {}
    getURL() {
      return this._url;
    }
    isLoadingMainFrame() {
      return false;
    }
    isCrashed() {
      return false;
    }
    isDestroyed() {
      return false;
    }
    reloadIgnoringCache() {}
  }

  class FakeBrowserWindow extends EventEmitter {
    constructor(cfg) {
      super();
      this.cfg = cfg || {};
      this.webContents = new FakeWebContents(rendererUrl);
      this._destroyed = false;
      this._minimized = false;
      this._visible = this.cfg.show === false ? false : true;
      this.calls = [];
      this.loadedFile = null;
      this.loadedOptions = null;
      createdWindows.push(this);
    }
    loadFile(filePath, opts) {
      this.loadedFile = filePath;
      this.loadedOptions = opts || null;
      this.calls.push('loadFile');
      setImmediate(() => {
        if (!this._destroyed) {
          this.emit('ready-to-show');
          this.webContents.emit('did-finish-load');
        }
      });
      return Promise.resolve();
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
    }
    hide() {
      this._visible = false;
      this.calls.push('hide');
    }
    show() {
      this._visible = true;
      this.calls.push('show');
    }
    showInactive() {
      this._visible = true;
      this.calls.push('showInactive');
    }
    focus() {
      this.calls.push('focus');
    }
    setAlwaysOnTop(flag) {
      this.calls.push(`setAlwaysOnTop:${Boolean(flag)}`);
    }
    setIgnoreMouseEvents(flag) {
      this.calls.push(`setIgnoreMouseEvents:${Boolean(flag)}`);
    }
    close() {
      this._destroyed = true;
      this.calls.push('close');
      this.emit('closed');
    }
    destroy() {
      this._destroyed = true;
      this.calls.push('destroy');
      this.emit('closed');
    }
  }
  FakeBrowserWindow.getAllWindows = () => createdWindows.filter((w) => !w.isDestroyed());

  class FakeTray extends EventEmitter {
    setToolTip() {}
    setContextMenu() {}
    isDestroyed() {
      return false;
    }
    destroy() {}
  }

  const fakeApp = Object.assign(appEvents, {
    isPackaged: false,
    isReady: () => true,
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    getPath: (name) => (name === 'userData' ? userDataDir : os.tmpdir()),
    getVersion: () => '0.27.4',
    whenReady: () => Promise.resolve(),
    quit: () => {},
    exit: () => {},
  });

  const fakeElectron = {
    app: fakeApp,
    BrowserWindow: FakeBrowserWindow,
    Tray: FakeTray,
    Menu: { buildFromTemplate: (t) => ({ template: t }), setApplicationMenu: () => {} },
    nativeImage: {
      createEmpty: () => ({ isEmpty: () => true }),
      createFromPath: () => ({ isEmpty: () => false, resize: () => ({ isEmpty: () => false }) }),
    },
    ipcMain: {
      handle: (ch, fn) => ipcHandlers.set(ch, fn),
      on: () => {},
    },
    dialog: { showMessageBox: async () => ({ response: 0 }) },
    powerMonitor: powerEvents,
    screen: {
      getAllDisplays: () => [
        { id: 1, bounds: { x: 0, y: 0, width: 1920, height: 1080 }, workArea: { x: 0, y: 0, width: 1920, height: 1040 }, scaleFactor: 1 },
      ],
      getPrimaryDisplay: () => ({
        id: 1,
        bounds: { x: 0, y: 0, width: 1920, height: 1080 },
        workArea: { x: 0, y: 0, width: 1920, height: 1040 },
        scaleFactor: 1,
      }),
    },
    session: {
      defaultSession: {
        setPermissionRequestHandler: () => {},
        setPermissionCheckHandler: () => {},
        webRequest: { onBeforeSendHeaders: () => {}, onHeadersReceived: () => {} },
        cookies: { get: async () => [], remove: async () => {} },
      },
    },
    shell: { openExternal: async () => {} },
  };

  const fakeBinPath = path.join(userDataDir, process.platform === 'win32' ? 'ants.exe' : 'ants');
  fs.writeFileSync(fakeBinPath, 'stub', 'utf8');
  fs.writeFileSync(
    path.join(userDataDir, 'ants-uncles-config.json'),
    JSON.stringify({ gameBinaryPath: fakeBinPath, autoMinimizeOnLaunch: true }),
    'utf8'
  );

  const realChildProcess = require('child_process');
  const fakeChildProcess = {
    ...realChildProcess,
    spawn: (bin, args) => {
      const child = new EventEmitter();
      child.pid = 40000 + spawnedChildren.length;
      child.bin = bin;
      child.args = args;
      child.stderr = new EventEmitter();
      spawnedChildren.push(child);
      return child;
    },
  };

  const origLoad = Module._load;
  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const prevSdlPref = process.env.ANTS_SDL_PREF_DIR;
  const prevAppData = process.env.APPDATA;
  const prevXdgData = process.env.XDG_DATA_HOME;
  const origHomedir = os.homedir;
  process.env.ANTS_SDL_PREF_DIR = path.join(userDataDir, 'Ants', 'Ants');
  process.env.APPDATA = userDataDir;
  process.env.XDG_DATA_HOME = userDataDir;
  os.homedir = () => userDataDir;
  const restoreEnv = () => {
    os.homedir = origHomedir;
    if (prevSdlPref === undefined) delete process.env.ANTS_SDL_PREF_DIR;
    else process.env.ANTS_SDL_PREF_DIR = prevSdlPref;
    if (prevAppData === undefined) delete process.env.APPDATA;
    else process.env.APPDATA = prevAppData;
    if (prevXdgData === undefined) delete process.env.XDG_DATA_HOME;
    else process.env.XDG_DATA_HOME = prevXdgData;
  };
  delete require.cache[require.resolve(mainPath)];
  Module._load = function (request, parent, isMain) {
    if (request === 'electron') return fakeElectron;
    if (request === 'child_process') return fakeChildProcess;
    return origLoad.apply(this, arguments);
  };
  try {
    require(mainPath);
  } catch (err) {
    Module._load = origLoad;
    restoreEnv();
    fs.rmSync(userDataDir, { recursive: true, force: true });
    throw err;
  } finally {
    Module._load = origLoad;
  }

  return {
    createdWindows,
    spawnedChildren,
    ipcHandlers,
    app: fakeApp,
    authorizedEvent: (win) => ({
      sender: win.webContents,
      senderFrame: win.webContents.mainFrame,
    }),
    cleanup() {
      fakeApp.emit('will-quit');
      delete require.cache[require.resolve(mainPath)];
      restoreEnv();
      fs.rmSync(userDataDir, { recursive: true, force: true });
    },
  };
}

test('main.js integration: launch splash shows on game:launch, hides on [ANTS_WINDOW_READY], and hides on error/exit/pre-spawn failure', async () => {
  const h = createMainHarness();
  try {
    await new Promise((r) => setImmediate(r));
    assert.equal(h.createdWindows.length, 1, 'only mainWindow exists before launch');
    const mainWin = h.createdWindows[0];
    const authEv = h.authorizedEvent(mainWin);
    const launchHandler = h.ipcHandlers.get('game:launch');
    assert.equal(typeof launchHandler, 'function');

    // 1. Pre-spawn failure (invalid map name) shows then immediately hides splash cleanly
    mainWin.webContents.sent.length = 0;
    const badLaunch = await launchHandler(authEv, {
      map: '../evil.lvl',
      alone: true,
      userInitiated: true,
    });
    assert.equal(badLaunch.ok, false);
    assert.equal(h.createdWindows.length, 2, 'splash window was created for launch attempt');
    const failedSplash = h.createdWindows[1];
    assert.equal(failedSplash.isDestroyed(), true, 'splash window immediately destroyed on pre-spawn failure');
    assert.ok(
      mainWin.webContents.sent.some((m) => m.channel === 'game:status' && m.payload.state === 'launching'),
      'mainWindow received launching status'
    );
    assert.ok(
      mainWin.webContents.sent.some((m) => m.channel === 'game:status' && m.payload.state === 'launch-aborted'),
      'mainWindow received launch-aborted status on pre-spawn error'
    );

    // 2. Successful launch shows splash and hides cleanly when native binary emits [ANTS_WINDOW_READY]
    mainWin.webContents.sent.length = 0;
    const okLaunch = await launchHandler(authEv, {
      map: 'TREASURE.LVL',
      alone: true,
      autoMinimize: true,
      userInitiated: true,
    });
    assert.equal(okLaunch.ok, true, `expected launch ok, got: ${okLaunch.error || ''}`);
    assert.equal(h.createdWindows.length, 3, 'new splash window created for match launch');
    const splashWin = h.createdWindows[2];
    assert.equal(splashWin.cfg.show, false, 'splash window constructed hidden so no black box flashes (#479)');
    assert.ok(splashWin.calls.includes('showInactive'), 'splash window revealed via showInactive before native spawn');
    assert.equal(splashWin.isVisible(), true);
    assert.equal(splashWin.isDestroyed(), false, 'splash window stays visible while game boots');
    assert.equal(splashWin.loadedOptions.query.map, 'Treasure');
    assert.equal(splashWin.loadedOptions.query.status, 'Starting Treasure...');
    assert.equal(mainWin.isMinimized(), true, 'mainWindow minimized while splash stays visible');

    // Native binary reports window ready via stderr
    const child1 = h.spawnedChildren[0];
    child1.stderr.emit('data', '[ANTS_WINDOW_READY]\n');
    const readySent = splashWin.webContents.sent.find((m) => m.channel === 'splash:update' && m.payload.fadingOut === true);
    assert.ok(readySent, 'splash window received fadingOut update on [ANTS_WINDOW_READY]');
    assert.equal(readySent.payload.progress, 100);

    // Wait for fade-out timer (320ms) to finish destroying splash window
    await new Promise((r) => setTimeout(r, 400));
    assert.equal(splashWin.isDestroyed(), true, 'splash window destroyed after ready fade-out');

    // Exit first child cleanly
    child1.emit('exit', 0, null);
    assert.equal(mainWin.isMinimized(), false, 'mainWindow restored on exit');

    // 3. Child error immediately destroys active splash window
    const errLaunch = await launchHandler(authEv, {
      map: 'TREASURE.LVL',
      alone: true,
      userInitiated: true,
    });
    assert.equal(errLaunch.ok, true);
    const errSplash = h.createdWindows[3];
    assert.equal(errSplash.isDestroyed(), false);
    h.spawnedChildren[1].emit('error', new Error('spawn ENOENT'));
    assert.equal(errSplash.isDestroyed(), true, 'splash window immediately destroyed on child error');

    // 4. Early child exit immediately destroys active splash window
    const exitLaunch = await launchHandler(authEv, {
      map: 'TREASURE.LVL',
      alone: true,
      userInitiated: true,
    });
    assert.equal(exitLaunch.ok, true);
    const exitSplash = h.createdWindows[4];
    assert.equal(exitSplash.isDestroyed(), false);
    h.spawnedChildren[2].emit('exit', 1, null);
    assert.equal(exitSplash.isDestroyed(), true, 'splash window immediately destroyed on child exit');
  } finally {
    h.cleanup();
  }
});
