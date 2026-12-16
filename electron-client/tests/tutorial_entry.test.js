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
const guards = require('../src/security_guards');
const { buildGameArgs } = require('../src/launch_args');

// Load AntsNameLetters before name_sheet.js (same load order as index.html)
globalThis.AntsNameLetters = require(path.join(REPO_ROOT, 'web', 'front', 'name_letters.js'));
const NameSheet = require(path.join(CLIENT_DIR, 'renderer', 'name_sheet.js'));

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

function createFakeElectronHarness(opts) {
  const options = opts && typeof opts === 'object' ? opts : {};
  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-tutorial-entry-test-'));
  const ipcHandlers = new Map();
  const appEvents = new EventEmitter();
  const powerEvents = new EventEmitter();
  const createdWindows = [];
  const spawnedChildren = [];

  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;

  class FakeWebContents extends EventEmitter {
    constructor(url) {
      super();
      this.id = 1;
      this.mainFrame = { url };
      this.sent = [];
      this._url = url;
    }
    send(channel, payload) {
      this.sent.push({ channel, payload });
    }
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
      this._minimized = false;
      this._visible = true;
      createdWindows.push(this);
    }
    loadFile() {}
    loadURL() { return Promise.resolve(); }
    isDestroyed() { return this._destroyed; }
    isMinimized() { return this._minimized; }
    isVisible() { return this._visible; }
    minimize() { this._minimized = true; }
    restore() { this._minimized = false; this.emit('restore'); }
    hide() { this._visible = false; }
    show() { this._visible = true; }
    focus() { this.emit('focus'); }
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
    isPackaged: Boolean(options.isPackaged),
    userAgentFallback: 'Mozilla/5.0 Chrome/134.0.0.0',
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    getPath: () => userDataDir,
    getVersion: () => '0.24.3',
    isReady: () => true,
    whenReady: () => Promise.resolve(),
    relaunch: () => {},
    quit: () => {
      appEvents.emit('before-quit');
      appEvents.emit('will-quit');
    },
    exit: () => {},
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
        webRequest: {
          onBeforeRequest: () => {},
          onHeadersReceived: () => {},
          onBeforeSendHeaders: () => {},
        },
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

  const fakeChildProcess = {
    spawn: (bin, args, spawnOpts) => {
      const child = new EventEmitter();
      child.pid = 43000 + spawnedChildren.length;
      child.bin = bin;
      child.args = args;
      child.spawnOpts = spawnOpts || {};
      child.stderr = new EventEmitter();
      spawnedChildren.push(child);
      return child;
    },
  };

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
  fs.writeFileSync(fakeBinPath, 'stub-binary', 'utf8');
  fs.writeFileSync(
    path.join(userDataDir, 'ants-uncles-config.json'),
    JSON.stringify({ gameBinaryPath: fakeBinPath }),
    'utf8'
  );

  Module._load = function patchedLoad(request) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    if (request === 'child_process') return fakeChildProcess;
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
    ipcHandlers,
    createdWindows,
    spawnedChildren,
    fakeBinPath,
    authorizedEvent: (win) => ({
      sender: win.webContents,
      senderFrame: win.webContents.mainFrame,
    }),
    cleanup,
  };
}

class StubNode {
  constructor(id, tagName) {
    this.id = id || '';
    this.tagName = (tagName || 'div').toUpperCase();
    this.className = '';
    this.textContent = '';
    this.value = '';
    this.checked = false;
    this.disabled = false;
    this.readOnly = false;
    this.title = '';
    this.src = '';
    this.alt = '';
    this.dataset = {};
    this.style = {};
    this.childNodes = [];
    this.attributes = {};
    this.listeners = {};
    this._classes = new Set();
    this.classList = {
      add: (...ns) => {
        for (const n of ns) if (n) this._classes.add(n);
        this.className = Array.from(this._classes).join(' ');
      },
      remove: (...ns) => {
        for (const n of ns) this._classes.delete(n);
        this.className = Array.from(this._classes).join(' ');
      },
      toggle: (n, force) => {
        const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
        if (on) this._classes.add(n);
        else this._classes.delete(n);
        this.className = Array.from(this._classes).join(' ');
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
    const payload = { target: this, preventDefault: () => {}, ...(ev || {}) };
    for (const fn of this.listeners[type] || []) fn(payload);
  }
  click(ev) { this.dispatch('click', ev); }
  focus() { this._focused = true; }
  select() { this._selected = true; }
  querySelectorAll(sel) {
    const cls = sel.startsWith('.') ? sel.slice(1) : '';
    return this.childNodes.filter((c) => !cls || c.classList.contains(cls));
  }
}

test('settings_ini & security_guards: hide_tutorial_banner defaults false, round-trips on/off, and passes allowlist', () => {
  assert.equal(settingsIni.DEFAULT_GAME_SETTINGS.hideTutorialBanner, false);
  assert.equal(guards.ALLOWED_SETTINGS_KEYS.has('hideTutorialBanner'), true);

  assert.deepEqual(guards.sanitizeSettingsPatch({ hideTutorialBanner: true }), { hideTutorialBanner: true });
  assert.deepEqual(guards.sanitizeSettingsPatch({ hideTutorialBanner: false }), { hideTutorialBanner: false });
  assert.deepEqual(guards.sanitizeSettingsPatch({ hideTutorialBanner: 1 }), { hideTutorialBanner: true });
  assert.deepEqual(guards.sanitizeSettingsPatch({ hideTutorialBanner: 0 }), { hideTutorialBanner: false });

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-tut-ini-'));
  try {
    const iniPath = path.join(tmpDir, 'settings.ini');
    fs.writeFileSync(iniPath, 'custom_unknown_key=hello\n', 'utf8');

    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, false);

    const savedOn = settingsIni.saveGameSettingsIni(iniPath, { hideTutorialBanner: true });
    assert.equal(savedOn.hideTutorialBanner, true);
    const rawOn = fs.readFileSync(iniPath, 'utf8');
    assert.match(rawOn, /^hide_tutorial_banner=on$/m);
    assert.match(rawOn, /^custom_unknown_key=hello$/m);
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, true);

    const savedOff = settingsIni.saveGameSettingsIni(iniPath, { hideTutorialBanner: false });
    assert.equal(savedOff.hideTutorialBanner, false);
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^hide_tutorial_banner=off$/m);
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, false);

    fs.writeFileSync(iniPath, 'hide_tutorial_banner=1\n', 'utf8');
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, true);
    fs.writeFileSync(iniPath, 'hide_tutorial_banner=TRUE\n', 'utf8');
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, true);
    fs.writeFileSync(iniPath, 'hide_tutorial_banner=0\n', 'utf8');
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).hideTutorialBanner, false);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('launch_args: tutorial mode emits --tutorial and strips all online, map, bot, lighting, and team-color flags', () => {
  const args = buildGameArgs(
    {
      tutorial: true,
      name: 'Rook',
      joinUrl: 'wss://play.playants.org/ws',
      server: 'http://127.0.0.1:8080',
      room: 'abc123',
      roomMap: 'TREASURE.LVL',
      roomSeats: 4,
      map: 'Original-Ants/Maps/TREASURE.LVL',
      mapServer: 'https://play.playants.org',
      mapCache: '/tmp/cache',
      bots: ['hard', 'medium'],
      fillBots: 'hard',
      teams: '0+1',
      gameMode: 'koth',
      lighting: 'night',
      teamColors: 'ff0000,00ff00',
      replay: '/tmp/match.antsrep',
      seatKey: '0123456789abcdef0123456789abcdef',
      namePass: 'v1.deadbeef',
      graphicsQuality: 'medium',
      shadows: false,
      zoomEnabled: false,
      displayMode: 'windowed',
      windowSize: '1600x900',
      display: 1,
      showFps: true,
      showPing: true,
    },
    { graphicsQuality: 'high', shadows: true, zoomEnabled: true }
  );

  assert.equal(args[0], '--tutorial');
  assert.ok(!args.includes('--view'), '3D is the unconditional default; --view flag is not emitted');
  assert.equal(args[args.indexOf('--name') + 1], 'Rook');
  assert.equal(args[args.indexOf('--quality') + 1], 'medium');
  assert.ok(args.includes('--no-shadows'));
  assert.ok(args.includes('--no-zoom'));
  assert.ok(args.includes('--windowed'));
  assert.equal(args[args.indexOf('--window-size') + 1], '1600x900');
  assert.equal(args[args.indexOf('--display') + 1], '1');
  assert.equal(args[args.indexOf('--show-fps') + 1], 'on');
  assert.equal(args[args.indexOf('--show-ping') + 1], 'on');

  for (const forbidden of [
    '--join-url', '--server', '--room', '--room-map', '--room-seats',
    '--map', '--play', '--map-server', '--map-cache', '--bot', '--fill-bots',
    '--alone', '--teams', '--game-mode', '--start-card-seconds', '--replay',
    '--replay-live', '--lighting', '--team-colors', '--seat-key', '--name-pass',
    '--fog', '--fog-mode',
  ]) {
    assert.ok(!args.includes(forbidden), `tutorial args must omit ${forbidden}`);
  }
});

test('main.js live IPC: hideTutorialBanner syncs with settings.ini and tutorial launch spawns offline --tutorial', async () => {
  const h = createFakeElectronHarness();
  try {
    await new Promise((r) => setImmediate(r));
    const win = h.createdWindows[0];
    assert.ok(win, 'mainWindow created');
    const ev = h.authorizedEvent(win);

    const loadSettings = h.ipcHandlers.get('settings:load');
    const saveSettings = h.ipcHandlers.get('settings:save');
    const launchGame = h.ipcHandlers.get('game:launch');
    assert.ok(loadSettings && saveSettings && launchGame, 'expected IPC handlers registered');

    const initial = await loadSettings(ev);
    assert.equal(initial.hideTutorialBanner, false);

    const updated = await saveSettings(ev, { hideTutorialBanner: true });
    assert.equal(updated.hideTutorialBanner, true);
    const iniPath = h.expectedIniPath;
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^hide_tutorial_banner=on$/m);
    assert.equal((await loadSettings(ev)).hideTutorialBanner, true);

    await saveSettings(ev, { hideTutorialBanner: false });
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^hide_tutorial_banner=off$/m);

    // Simulate native C++ game toggling Interface -> Tutorial banner in settings.ini before exiting
    fs.writeFileSync(iniPath, 'hide_tutorial_banner=on\n', 'utf8');
    assert.equal((await loadSettings(ev)).hideTutorialBanner, true, 'settings:load picks up native C++ settings.ini toggle');
    fs.writeFileSync(iniPath, 'hide_tutorial_banner=off\n', 'utf8');
    assert.equal((await loadSettings(ev)).hideTutorialBanner, false);

    const res = await launchGame(ev, {
      tutorial: true,
      userInitiated: true,
      name: 'Scout',
      joinUrl: 'wss://play.playants.org/ws',
      server: 'http://127.0.0.1:8080',
      room: 'room99',
      map: 'TREASURE.LVL',
      bots: ['hard'],
      teams: '0+1',
      lighting: 'storm',
      teamColors: '112233',
      fog: true,
      autoMinimize: false,
    });
    assert.equal(res.ok, true);
    assert.equal(h.spawnedChildren.length, 1);
    const child = h.spawnedChildren[0];
    assert.ok(child.args.includes('--tutorial'), 'native binary receives --tutorial');
    assert.ok(!child.args.includes('--view'), '3D is the unconditional default; --view flag is not emitted');
    assert.equal(child.args[child.args.indexOf('--name') + 1], 'Scout');
    for (const forbidden of ['--join-url', '--server', '--room', '--map', '--map-server', '--map-cache', '--bot', '--teams', '--lighting', '--team-colors', '--fog', '--fog-mode']) {
      assert.ok(!child.args.includes(forbidden), `spawned tutorial must omit ${forbidden}`);
    }
    assert.equal(child.spawnOpts.env.ANTS_EXTERNAL_LOBBY, '1');

    const statusEvents = win.webContents.sent.filter((m) => m.channel === 'game:status');
    assert.ok(statusEvents.some((m) => m.payload && m.payload.state === 'running' && Array.isArray(m.payload.args) && m.payload.args.includes('--tutorial')));

    child.emit('exit', 0, null);
    const exitEvents = win.webContents.sent.filter((m) => m.channel === 'game:status' && m.payload && m.payload.state === 'exited');
    assert.ok(exitEvents.some((m) => m.payload.launchKind === 'tutorial'));
  } finally {
    h.cleanup();
  }
});

test('name_sheet.js: first-time mode offers Save & Start Tutorial vs Save & Enter Lobby while preserving standard open()', () => {
  const byId = new Map();
  const ids = [
    'nameSheetOverlay', 'nameSheetModal', 'nameSheetTitle', 'nameSheetSubtitle',
    'btnCloseNameSheet', 'nameSheetBanner', 'nameSheetPreviewAvatar', 'nameSheetPreviewAvatarDot',
    'nameSheetPreviewTag', 'nameSheetPreviewNick', 'nameSheetPreviewGuest', 'nameSheetPreviewRole',
    'nameSheetPreviewNote', 'nameSheetNickLabel', 'nameSheetCooldownBadge', 'nameSheetNickCount',
    'nameSheetNickWrap', 'nameSheetNickInput', 'nameSheetNickLockedPill', 'nameSheetNickStateIcon',
    'nameSheetNickStatus', 'nameSheetTagSection', 'nameSheetTagEditablePill', 'nameSheetTagCount',
    'nameSheetTagWrap', 'nameSheetTagInput', 'nameSheetTagPreviewPill', 'btnClearNameSheetTag',
    'nameSheetTagStatus', 'nameSheetGuestNotice', 'btnNameSheetDiscordSignIn',
    'btnCancelNameSheet', 'btnSaveNameSheet', 'btnSaveNameSheetTutorial', 'profilePill',
  ];
  for (const id of ids) {
    const node = new StubNode(id);
    if (id === 'nameSheetOverlay' || id === 'btnSaveNameSheetTutorial') node.classList.add('hidden');
    byId.set(id, node);
  }
  const winListeners = {};
  const doc = {
    getElementById: (id) => byId.get(id) || null,
    createElement: (tag) => new StubNode('', tag),
    createElementNS: (_ns, tag) => new StubNode('', tag),
    createTextNode: (txt) => ({ nodeType: 3, textContent: String(txt) }),
  };
  const win = {
    addEventListener: (type, fn) => { (winListeners[type] = winListeners[type] || []).push(fn); },
  };
  const $ = (id) => byId.get(id);

  let signedIn = false;
  let wsOpen = false;
  let guestSaved = [];
  let sentFrames = [];
  let tutorialStarts = 0;
  const pendingTimers = [];
  const flushTimers = () => {
    while (pendingTimers.length > 0) {
      const fn = pendingTimers.shift();
      fn();
    }
  };

  const ctrl = NameSheet.createNameSheetController({
    document: doc,
    window: win,
    debounceMs: 0,
    setTimeout: (fn) => { pendingTimers.push(fn); return pendingTimers.length; },
    clearTimeout: () => { pendingTimers.length = 0; },
    setInterval: () => 1,
    clearInterval: () => {},
    getUser: () => (signedIn ? { signedIn: true, nick: 'OldName', tag: '', name: 'OldName', role: 'none' } : null),
    getGuestName: () => 'Wren',
    getGuestAvatarColor: () => '#4caf50',
    isWsOpen: () => wsOpen,
    onSaveGuest: (name) => { guestSaved.push(name); },
    sendWsFrame: (frame) => { sentFrames.push(frame); return true; },
    onStartTutorial: () => { tutorialStarts += 1; },
  });
  ctrl.wireEvents();

  // 1. Standard open() keeps Save & Start Tutorial hidden and retains "Save Name"
  ctrl.open();
  flushTimers();
  assert.equal(ctrl.getState().firstTimeMode, false);
  assert.equal($('btnSaveNameSheetTutorial').classList.contains('hidden'), true);
  assert.equal($('btnSaveNameSheet').textContent, 'Save Name');
  ctrl.close();

  // 2. First-time guest open({ firstTime: true }) shows both choices (even with unchanged pre-filled guest name)
  ctrl.open({ firstTime: true });
  flushTimers();
  assert.equal(ctrl.getState().firstTimeMode, true);
  assert.equal($('btnSaveNameSheetTutorial').classList.contains('hidden'), false);
  assert.equal($('btnSaveNameSheetTutorial').textContent, 'Save & Start Tutorial');
  assert.equal($('btnSaveNameSheet').textContent, 'Save & Enter Lobby');
  assert.equal($('btnSaveNameSheetTutorial').disabled, false, 'first-time guest can accept pre-filled name and start tutorial');

  // Clicking Save & Enter Lobby saves name and does NOT launch tutorial
  $('nameSheetNickInput').value = 'Scout';
  $('nameSheetNickInput').dispatch('input');
  flushTimers();
  $('btnSaveNameSheet').click();
  assert.deepEqual(guestSaved, ['Scout']);
  assert.equal(tutorialStarts, 0);
  assert.equal($('nameSheetOverlay').classList.contains('hidden'), true);

  // Clicking Save & Start Tutorial saves name, closes sheet, and starts tutorial
  ctrl.open({ firstTime: true });
  flushTimers();
  $('nameSheetNickInput').value = 'Forager';
  $('nameSheetNickInput').dispatch('input');
  flushTimers();
  $('btnSaveNameSheetTutorial').click();
  assert.deepEqual(guestSaved, ['Scout', 'Forager']);
  assert.equal(tutorialStarts, 1);
  assert.equal($('nameSheetOverlay').classList.contains('hidden'), true);

  // 3. Signed-in first-time mode waits for WS save confirmation; refusal does not start tutorial
  signedIn = true;
  wsOpen = true;
  ctrl.open({ firstTime: true });
  flushTimers();
  assert.equal($('btnSaveNameSheetTutorial').classList.contains('hidden'), false);
  assert.equal($('btnSaveNameSheet').textContent, 'Save & Enter Lobby');
  $('nameSheetNickInput').value = 'Queen';
  $('nameSheetNickInput').dispatch('input');
  flushTimers();
  const checkReq1 = sentFrames.at(-1);
  ctrl.onNameFrame({ t: 'name', r: checkReq1.r, ok: true, nick: { ok: true }, tag: { ok: true } });

  $('btnSaveNameSheetTutorial').click();
  const saveReq1 = sentFrames.at(-1);
  assert.equal(saveReq1.save, true);
  assert.equal(tutorialStarts, 1, 'must wait for server save reply before launching tutorial');

  ctrl.onNameFrame({ t: 'name', r: saveReq1.r, ok: false, why: 'busy' });
  assert.equal(tutorialStarts, 1, 'refused name save must not launch tutorial');

  $('nameSheetNickInput').value = 'QueenTwo';
  $('nameSheetNickInput').dispatch('input');
  flushTimers();
  const checkReq2 = sentFrames.at(-1);
  ctrl.onNameFrame({ t: 'name', r: checkReq2.r, ok: true, nick: { ok: true }, tag: { ok: true } });
  $('btnSaveNameSheetTutorial').click();
  const saveReq2 = sentFrames.at(-1);
  ctrl.onNameFrame({ t: 'name', r: saveReq2.r, ok: true, saved: true, nick: { ok: true }, tag: { ok: true }, name: 'QueenTwo' });
  assert.equal(tutorialStarts, 2, 'confirmed signed-in name save launches tutorial');
});

test('ui_modals.js, index.html, styles.css, themes.css, app.js: Settings toggle, offline Host Tutorial card, Guest Welcome, and Top-Bar pill', async () => {
  const html = readClient('renderer/index.html');
  const stylesCss = readClient('renderer/styles.css') + '\n' + fs.readFileSync(path.join(REPO_ROOT, 'web', 'front', 'topnav.css'), 'utf8');
  const themesCss = readClient('renderer/themes.css');
  const appJs = readClient('renderer/app.js');
  const modalsSrc = readClient('renderer/ui_modals.js');

  for (const id of [
    'tutorialNavPill', 'btnNavTutorial', 'btnHideNavTutorial',
    'toggleShowTutorialBanner', 'btnHostTutorial',
    'btnGuestWelcomeTutorial', 'btnSaveNameSheetTutorial',
  ]) {
    assert.ok(html.includes(`id="${id}"`), `index.html contains #${id}`);
  }
  assert.ok(stylesCss.includes('.tutorial-nav-pill'), 'styles.css styles .tutorial-nav-pill');
  assert.ok(stylesCss.includes('.host-choice-tutorial'), 'styles.css styles .host-choice-tutorial');
  assert.ok(stylesCss.includes('.gw-btn-tutorial'), 'styles.css styles .gw-btn-tutorial');
  assert.ok(stylesCss.includes('.modal-save-tutorial-btn'), 'styles.css styles .modal-save-tutorial-btn');
  assert.ok(themesCss.includes('.tutorial-nav-pill'), 'themes.css includes light-theme .tutorial-nav-pill');
  assert.ok(themesCss.includes('.host-choice-tutorial'), 'themes.css includes light-theme .host-choice-tutorial');

  assert.ok(appJs.includes('function syncTutorialNavBanner()'), 'app.js defines syncTutorialNavBanner');
  assert.ok(appJs.includes('function hideTutorialNavBanner()'), 'app.js defines hideTutorialNavBanner');
  assert.ok(appJs.includes('async function launchTutorial()'), 'app.js defines launchTutorial');
  assert.ok(appJs.includes('tutorial: true'), 'app.js launches tutorial with tutorial: true');
  assert.ok(appJs.includes("launchKind === 'tutorial'"), 'app.js handles tutorial exit cleanly');
  const exitReloadMatch = /else if \(payload\.state === 'exited'\) \{[\s\S]*?platform\.loadSettings\(\)\.then\([\s\S]*?syncTutorialNavBanner\(\);/.exec(appJs);
  assert.ok(exitReloadMatch, 'app.js reloads settings.ini and syncs tutorial banner when native game exits');

  // Execute real ui_modals.js in VM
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
    'toggleShowTutorialBanner', 'gameplayCloseActionRow', 'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed',
    'sliderCursorSize', 'valCursorSize', 'toggleMapZoom', 'setAntHealth', 'setHealthStyle', 'toggleHealthChanges',
    'toggleInGameChat', 'setPlayerName', 'settingsAppVersion', 'settingsOverlay', 'profilePill', 'btnCloseSettings',
    'btnCancelSettings', 'btnSaveSettings', 'btnResetSettings', 'guestWelcomeOverlay', 'guestWelcomeModal',
    'guestWelcomeAvatar', 'guestWelcomeName', 'guestWelcomeContinueName', 'btnGuestWelcomeDiscord',
    'btnGuestWelcomeSetName', 'btnGuestWelcomeTutorial', 'btnGuestWelcomeContinue', 'btnCloseHostPrompt',
    'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'btnHostTutorial', 'hostRoomTitleInput',
    'closePromptOverlay', 'closePromptModal', 'chkCloseDontAsk', 'btnClosePromptTray', 'btnClosePromptQuit',
    'btnClosePromptCancel', 'btnClosePromptDismiss', 'setCloseActionGroup',
  ]) {
    ensureNode(id);
  }
  ensureNode('settingsOverlay').classList.add('hidden');
  ensureNode('hostPromptOverlay').classList.add('hidden');
  ensureNode('guestWelcomeOverlay').classList.add('hidden');
  ensureNode('closePromptOverlay').classList.add('hidden');

  const localStore = new Map();
  const winListeners = {};
  const modalsWin = {
    setTimeout: (fn) => { fn(); return 1; },
    clearTimeout: () => {},
    localStorage: {
      getItem: (k) => (localStore.has(k) ? localStore.get(k) : null),
      setItem: (k, v) => { localStore.set(k, String(v)); },
    },
    document: {
      documentElement: { dataset: {} },
      activeElement: null,
      getElementById: (id) => domById.get(id) || null,
      createElement: (tag) => new StubNode('', tag),
    },
    addEventListener: (type, fn) => { (winListeners[type] = winListeners[type] || []).push(fn); },
  };
  modalsWin.window = modalsWin;
  vm.runInNewContext(modalsSrc, modalsWin);

  let hubOnline = false;
  let clientSettings = {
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
    hideTutorialBanner: false,
    closeAction: 'ask',
  };
  let gameSettings = {
    master: 100, mute: false, soundVolume: 100, musicVolume: 65, cantGoVolume: 50,
    displayMode: 'borderless', resolution: '1920x1080', fullscreen: true, aspect: '16:9',
    graphicsQuality: 'high', shadows: true, zoomEnabled: true, showFps: false, showPing: false,
    scrollSpeed: 50, cursorSize: 50, antHealth: 'hurt', antHealthStyle: 'bar', healthChanges: true,
    inGameChat: true, hideTutorialBanner: false,
  };
  const savedClientPatches = [];
  const savedGamePatches = [];
  const openNameSheetCalls = [];
  let tutorialLaunchCount = 0;

  const ctrl = modalsWin.AntsModals.createModalsController({
    platform: {
      isElectron: true,
      APP_VERSION: '0.24.3',
      DEFAULT_SETTINGS: { ...clientSettings },
      DEFAULT_GAME_SETTINGS: { ...gameSettings },
      loadGameSettings: async () => ({ ...gameSettings }),
      saveGameSettings: async (patch) => {
        savedGamePatches.push(patch);
        gameSettings = { ...gameSettings, ...patch };
        return gameSettings;
      },
      saveSettings: async (patch) => {
        savedClientPatches.push(patch);
        clientSettings = { ...clientSettings, ...patch };
        return clientSettings;
      },
      getDisplays: async () => [{ index: 0, label: 'Primary', width: 1920, height: 1080 }],
    },
    themes: {
      THEMES: [{ id: 'colony-obsidian', name: 'Colony Obsidian', group: 'dark', swatches: ['#111', '#222', '#333', '#444'] }],
      normalizeThemeId: (id) => id || 'colony-obsidian',
      getThemeById: () => ({ id: 'colony-obsidian', name: 'Colony Obsidian' }),
    },
    getSettings: () => clientSettings,
    setSettings: (s) => { clientSettings = s; },
    getGameSettings: () => gameSettings,
    setGameSettings: (g) => { gameSettings = g; },
    getPlatformInfo: () => ({ platform: 'win32' }),
    getAccount: () => ({ signedIn: false, me: null }),
    isHubOnline: () => hubOnline,
    getGuestName: () => 'Wren',
    getGuestAvatarColor: () => '#4caf50',
    applyTheme: () => {},
    syncProfileUI: () => {},
    onSettingsSaved: () => {},
    openNameSheet: (opts) => { openNameSheetCalls.push(opts || {}); },
    launchTutorial: () => { tutorialLaunchCount += 1; },
    showToast: () => {},
    openHostLobby: () => {},
    triggerDiscordLogin: () => {},
    $: (id) => domById.get(id) || null,
  });
  ctrl.wireModalEvents();

  // 1. Settings -> Interface toggle reflects !hideTutorialBanner and persists both stores
  await ctrl.openSettingsModal();
  const toggleBtn = domById.get('toggleShowTutorialBanner');
  assert.equal(toggleBtn.classList.contains('on'), true, 'tutorial banner switch starts ON');
  toggleBtn.click();
  assert.equal(toggleBtn.classList.contains('on'), false, 'clicking switch turns it OFF');
  domById.get('btnSaveSettings').click();
  await new Promise((r) => setImmediate(r));
  assert.equal(savedGamePatches.at(-1).hideTutorialBanner, true);
  assert.equal(savedClientPatches.at(-1).hideTutorialBanner, true);

  // Reopen -> switch is OFF; reset defaults turns it back ON
  await ctrl.openSettingsModal();
  assert.equal(toggleBtn.classList.contains('on'), false);
  domById.get('btnResetSettings').click();
  assert.equal(toggleBtn.classList.contains('on'), true, 'Reset to Defaults unhides tutorial banner');
  ctrl.closeSettingsModal();

  // 2. Host Game modal keeps Try Interactive Tutorial enabled even when hub is offline,
  //    and syncHostPromptOnline() live-updates Public/Private buttons when hub comes online/offline
  hubOnline = false;
  ctrl.openHostPrompt();
  assert.equal(domById.get('btnHostPublic').disabled, true);
  assert.equal(domById.get('btnHostPrivate').disabled, true);
  assert.equal(domById.get('btnHostTutorial').disabled, false, 'Try Interactive Tutorial stays enabled offline');

  hubOnline = true;
  ctrl.syncHostPromptOnline();
  assert.equal(domById.get('btnHostPublic').disabled, false, 'syncHostPromptOnline enables Public button when hub comes online');
  assert.equal(domById.get('btnHostPrivate').disabled, false, 'syncHostPromptOnline enables Private button when hub comes online');

  hubOnline = false;
  ctrl.syncHostPromptOnline();
  assert.equal(domById.get('btnHostPublic').disabled, true, 'syncHostPromptOnline re-disables Public button when hub goes offline');
  assert.equal(domById.get('btnHostPrivate').disabled, true, 'syncHostPromptOnline re-disables Private button when hub goes offline');

  domById.get('btnHostTutorial').click();
  assert.equal(domById.get('hostPromptOverlay').classList.contains('hidden'), true);
  assert.equal(tutorialLaunchCount, 1);

  // 3. Guest Welcome actions
  ctrl.openGuestWelcome();
  domById.get('btnGuestWelcomeSetName').click();
  assert.equal(openNameSheetCalls.length, 1);
  assert.equal(openNameSheetCalls[0].firstTime, true);

  ctrl.openGuestWelcome();
  domById.get('btnGuestWelcomeTutorial').click();
  assert.equal(localStore.get('ants.guestwelcome'), '1');
  assert.equal(domById.get('guestWelcomeOverlay').classList.contains('hidden'), true);
  assert.equal(tutorialLaunchCount, 2);
});

test('platform_bridge.js (Web) & web/shell.html: tutorial URL navigation, localArguments, startCard bypass, and report suppression', async () => {
  // 1. Execute platform_bridge.js in browser VM (no antsBridge)
  const bridgeSrc = readClient('renderer/platform_bridge.js');
  const localStore = new Map();
  const sessionStore = new Map();
  const nav = { href: 'https://play.playants.org/', origin: 'https://play.playants.org', protocol: 'https:', host: 'play.playants.org' };
  const bridgeWin = {
    location: nav,
    localStorage: {
      getItem: (k) => (localStore.has(k) ? localStore.get(k) : null),
      setItem: (k, v) => { localStore.set(k, String(v)); },
      removeItem: (k) => { localStore.delete(k); },
    },
    sessionStorage: {
      getItem: (k) => (sessionStore.has(k) ? sessionStore.get(k) : null),
      setItem: (k, v) => { sessionStore.set(k, String(v)); },
      removeItem: (k) => { sessionStore.delete(k); },
    },
    URL,
    URLSearchParams,
    console,
  };
  bridgeWin.window = bridgeWin;
  vm.runInNewContext(bridgeSrc, bridgeWin);

  const platform = bridgeWin.AntsPlatform;
  assert.equal(platform.isElectron, false);
  assert.equal(platform.DEFAULT_SETTINGS.hideTutorialBanner, false);
  assert.equal(platform.DEFAULT_GAME_SETTINGS.hideTutorialBanner, false);

  await platform.saveSettings({ hideTutorialBanner: true });
  assert.equal((await platform.loadSettings()).hideTutorialBanner, true);
  await platform.saveGameSettings({ hideTutorialBanner: true });
  assert.equal((await platform.loadGameSettings()).hideTutorialBanner, true);

  const res = await platform.launchGame({
    tutorial: true,
    name: 'Rook',
    graphicsQuality: 'medium',
    shadows: false,
    zoomEnabled: false,
    lighting: 'night',
    teamColors: 'ff0000',
  });
  assert.equal(res.ok, true);
  assert.equal(sessionStore.get('ants.joinas'), 'Rook');
  const parsedUrl = new URL(nav.href);
  assert.equal(parsedUrl.pathname, '/play');
  assert.equal(parsedUrl.searchParams.get('tutorial'), '1');
  assert.equal(parsedUrl.searchParams.get('name'), 'Rook');
  assert.equal(parsedUrl.searchParams.get('quality'), 'medium');
  assert.equal(parsedUrl.searchParams.get('shadows'), 'off');
  assert.equal(parsedUrl.searchParams.get('zoom_enabled'), 'off');
  assert.equal(parsedUrl.searchParams.get('view'), '3d');
  for (const omitted of ['join', 'room', 'map', 'bots', 'lighting', 'team_colors']) {
    assert.equal(parsedUrl.searchParams.has(omitted), false, `Web tutorial URL must omit ${omitted}`);
  }

  // 2. Execute web/player_boot.js ANTS_PAGE and ANTS_REPORT blocks directly
  const shellText = fs.readFileSync(path.join(REPO_ROOT, 'web', 'player_boot.js'), 'utf8');
  assert.ok(shellText.includes('ANTS_LOCAL_FILE = local.file;'), 'player_boot.js preserves ANTS_LOCAL_FILE wiring');

  const between = (begin, end) => {
    const at = shellText.indexOf(begin);
    assert.ok(at >= 0, `${begin} marker exists`);
    const from = shellText.indexOf('\n', at) + 1;
    const stop = shellText.indexOf(end, from);
    assert.ok(stop > from, `${end} marker exists`);
    return shellText.slice(from, shellText.lastIndexOf('\n', stop - 1) + 1);
  };

  const pageBlock = between('ANTS_PAGE_BEGIN', 'function antsReadIniSetting(');
  const reportBlock = between('ANTS_REPORT_BEGIN', 'ANTS_REPORT_END');

  const shapes = require(path.join(REPO_ROOT, 'web', 'shapes.js'));
  const pageCtx = {
    window: {
      location: { search: '?tutorial=1&name=Rook', protocol: 'https:', host: 'play.playants.org', pathname: '/play', hash: '' },
      localStorage: null,
      sessionStorage: { getItem: () => 'Rook', removeItem: () => {} },
      history: { replaceState: () => {} },
      AntsReplay: { fileOf: () => null, liveIdOf: () => null },
    },
    document: {
      getElementById: () => ({ setAttribute: () => {}, classList: { add: () => {} } }),
      body: { style: { setProperty: () => {} } },
    },
    AntsNameLetters: globalThis.AntsNameLetters,
    AntsShapes: shapes,
    URLSearchParams,
  };
  const pageRes = new Function(
    'window', 'document', 'AntsNameLetters', 'AntsShapes', 'URLSearchParams',
    pageBlock + '\nreturn { P: ANTS_PAGE, args: ANTS_ARGS, tut: ANTS_TUTORIAL, ownName: ANTS_OWN_NAME };'
  )(pageCtx.window, pageCtx.document, pageCtx.AntsNameLetters, pageCtx.AntsShapes, URLSearchParams);

  assert.equal(pageRes.tut, true);
  assert.equal(pageRes.ownName, false);
  assert.ok(pageRes.args.includes('--tutorial'));
  assert.equal(pageRes.args[pageRes.args.indexOf('--name') + 1], 'Rook');
  assert.ok(!pageRes.args.includes('--start-card-seconds'), 'tutorial skips 10s start card countdown');

  const tutStripped = pageRes.P.localArguments('?tutorial=1&map=treasure&bots=hard&teams=0+1');
  assert.equal(tutStripped.tutorial, true);
  assert.deepEqual(tutStripped.args, ['--tutorial']);
  assert.equal(tutStripped.map, '');
  assert.equal(tutStripped.bots, '');
  assert.equal(tutStripped.nameless, false);

  const tutTrue = pageRes.P.localArguments('?tutorial=true&name=Scout');
  assert.equal(tutTrue.tutorial, true);
  assert.deepEqual(tutTrue.args, ['--tutorial', '--name', 'Scout']);

  assert.deepEqual(pageRes.P.startCardArguments(['--tutorial']), []);
  assert.deepEqual(pageRes.P.startCardArguments(['--map', 'Original-Ants/Maps/TINY.LVL', '--play']), ['--start-card-seconds', '10']);

  // antsReportLocalGame must suppress reporting when ANTS_TUTORIAL is true
  let reportCalls = 0;
  const runReport = (tutFlag, testFlag) => {
    const fn = new Function(
      'ANTS_TUTORIAL', 'ANTS_TEST', 'antsSite',
      reportBlock + '\nantsReportLocalGame();'
    );
    fn(tutFlag, testFlag, { localGameReport: () => { reportCalls += 1; } });
  };
  runReport(true, null);
  assert.equal(reportCalls, 0, 'antsReportLocalGame suppresses reporting for tutorial');
  runReport(false, null);
  assert.equal(reportCalls, 1, 'antsReportLocalGame still reports normal local games');
});
