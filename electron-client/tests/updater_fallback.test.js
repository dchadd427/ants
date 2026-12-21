'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { EventEmitter } = require('node:events');
const fs = require('node:fs');
const path = require('node:path');

const {
  GITHUB_LATEST_RELEASE_API_URL,
  PERIODIC_UPDATE_CHECK_INTERVAL_MS,
  AUTO_UPDATE_CHECK_TIMEOUT_MS,
  compareSemver,
  checkGithubLatestReleaseFallback,
  createPeriodicUpdateChecker,
  runAutoUpdaterCheck,
} = require('../src/updater_fallback');

const EXPECTED_UPDATER_PACKAGES = [
  'electron-updater',
  'builder-util-runtime',
  'argparse',
  'debug',
  'fs-extra',
  'graceful-fs',
  'js-yaml',
  'jsonfile',
  'lazy-val',
  'lodash.escaperegexp',
  'lodash.isequal',
  'ms',
  'sax',
  'semver',
  'tiny-typed-emitter',
  'universalify',
];

test('package.json build.files explicitly includes electron-updater and all transitive runtime deps', () => {
  const pkgPath = path.join(__dirname, '..', 'package.json');
  const pkg = JSON.parse(fs.readFileSync(pkgPath, 'utf8'));
  const files = (pkg.build && Array.isArray(pkg.build.files)) ? pkg.build.files : [];
  for (const dep of EXPECTED_UPDATER_PACKAGES) {
    assert.ok(
      files.includes(`node_modules/${dep}/**/*`),
      `Missing node_modules/${dep}/**/* in electron-client/package.json build.files`
    );
  }
});

test('compareSemver compares versions accurately', () => {
  assert.equal(compareSemver('0.25.1', '0.25.0'), 1);
  assert.equal(compareSemver('v0.26.0', '0.25.9'), 1);
  assert.equal(compareSemver('1.0.0', '0.99.99'), 1);
  assert.equal(compareSemver('0.25.0', '0.25.0'), 0);
  assert.equal(compareSemver('v0.25.0', '0.25.0'), 0);
  assert.equal(compareSemver('0.24.9', '0.25.0'), -1);
  assert.equal(compareSemver('0.25.0', '0.25.0-beta.1'), 1);
  assert.equal(compareSemver('0.25.0-beta.1', '0.25.0'), -1);
  assert.equal(compareSemver('not-a-version', '0.25.0'), null);
});

test('checkGithubLatestReleaseFallback reports available update with validated releaseUrl', async () => {
  let fetchedUrl = '';
  const fetchImpl = async (url) => {
    fetchedUrl = url;
    return {
      ok: true,
      status: 200,
      async json() {
        return {
          tag_name: 'v0.26.0',
          html_url: 'https://github.com/dchadd427/ants/releases/tag/v0.26.0',
        };
      },
    };
  };

  const res = await checkGithubLatestReleaseFallback({
    currentVersion: '0.25.0',
    fetchImpl,
  });

  assert.equal(fetchedUrl, GITHUB_LATEST_RELEASE_API_URL);
  assert.deepEqual(res, {
    ok: true,
    status: 'available',
    manualDownload: true,
    version: '0.26.0',
    releaseUrl: 'https://github.com/dchadd427/ants/releases/tag/v0.26.0',
  });
});

test('checkGithubLatestReleaseFallback replaces untrusted html_url with validated release URL', async () => {
  const fetchImpl = async () => ({
    ok: true,
    status: 200,
    async json() {
      return {
        tag_name: 'v0.26.1',
        html_url: 'https://evil.example.com/phish.exe',
      };
    },
  });

  const res = await checkGithubLatestReleaseFallback({
    currentVersion: '0.25.0',
    fetchImpl,
  });

  assert.equal(res.ok, true);
  assert.equal(res.status, 'available');
  assert.equal(res.manualDownload, true);
  assert.equal(res.releaseUrl, 'https://github.com/dchadd427/ants/releases/tag/v0.26.1');
});

test('checkGithubLatestReleaseFallback reports not-available when already up to date', async () => {
  const fetchImpl = async () => ({
    ok: true,
    status: 200,
    async json() {
      return {
        tag_name: 'v0.25.0',
        html_url: 'https://github.com/dchadd427/ants/releases/tag/v0.25.0',
      };
    },
  });

  const res = await checkGithubLatestReleaseFallback({
    currentVersion: '0.25.0',
    fetchImpl,
  });

  assert.deepEqual(res, {
    ok: true,
    status: 'not-available',
    version: '0.25.0',
  });
});

test('checkGithubLatestReleaseFallback handles HTTP and network errors cleanly', async () => {
  const httpErr = await checkGithubLatestReleaseFallback({
    currentVersion: '0.25.0',
    fetchImpl: async () => ({ ok: false, status: 503 }),
  });
  assert.equal(httpErr.ok, false);
  assert.equal(httpErr.status, 'error');
  assert.match(httpErr.error, /503/);

  const netErr = await checkGithubLatestReleaseFallback({
    currentVersion: '0.25.0',
    fetchImpl: async () => { throw new Error('ENOTFOUND'); },
  });
  assert.equal(netErr.ok, false);
  assert.equal(netErr.status, 'error');
  assert.match(netErr.error, /ENOTFOUND/);
});

test('createPeriodicUpdateChecker unrefs timer, skips during active match, and stops cleanly', () => {
  assert.equal(PERIODIC_UPDATE_CHECK_INTERVAL_MS, 30 * 60 * 1000);

  let scheduledFn = null;
  let scheduledMs = 0;
  let unrefCalled = false;
  let clearedHandle = null;
  let matchRunning = false;
  let checks = 0;

  const fakeHandle = {
    unref() { unrefCalled = true; },
  };

  const checker = createPeriodicUpdateChecker({
    isMatchRunning: () => matchRunning,
    checkUpdate: () => { checks += 1; },
    setIntervalFn: (fn, ms) => {
      scheduledFn = fn;
      scheduledMs = ms;
      return fakeHandle;
    },
    clearIntervalFn: (h) => { clearedHandle = h; },
  });

  assert.equal(scheduledMs, 30 * 60 * 1000);
  assert.equal(unrefCalled, true);

  scheduledFn();
  assert.equal(checks, 1);

  matchRunning = true;
  scheduledFn();
  assert.equal(checks, 1, 'should skip check while match is running');

  matchRunning = false;
  scheduledFn();
  assert.equal(checks, 2);

  checker.stop();
  assert.equal(clearedHandle, fakeHandle);
  scheduledFn();
  assert.equal(checks, 2, 'should not run after stop()');
});

test('runAutoUpdaterCheck returns settled not-available status (never checking) and cleans up listeners', async () => {
  const updater = new EventEmitter();
  updater.checkForUpdates = async () => {
    updater.emit('checking-for-update');
    updater.emit('update-not-available', { version: '0.27.4' });
    return { updateInfo: { version: '0.27.4' } };
  };

  const res = await runAutoUpdaterCheck({
    updater,
    currentVersion: '0.27.4',
    timeoutMs: 1000,
  });

  assert.deepEqual(res, {
    ok: true,
    status: 'not-available',
    version: '0.27.4',
  });
  assert.equal(updater.listenerCount('update-not-available'), 0);
  assert.equal(updater.listenerCount('update-available'), 0);
  assert.equal(updater.listenerCount('error'), 0);
});

test('runAutoUpdaterCheck returns available (auto and manual Mac) and downloaded statuses accurately', async () => {
  const autoUpdater = new EventEmitter();
  autoUpdater.checkForUpdates = async () => {
    autoUpdater.emit('checking-for-update');
    autoUpdater.emit('update-available', { version: '0.28.0' });
    return { updateInfo: { version: '0.28.0' } };
  };
  const autoRes = await runAutoUpdaterCheck({
    updater: autoUpdater,
    currentVersion: '0.27.4',
    manualMacUpdate: false,
    timeoutMs: 1000,
  });
  assert.deepEqual(autoRes, {
    ok: true,
    status: 'available',
    version: '0.28.0',
  });

  const macUpdater = new EventEmitter();
  macUpdater.checkForUpdates = async () => {
    macUpdater.emit('checking-for-update');
    macUpdater.emit('update-available', { version: '0.28.0' });
    return { updateInfo: { version: '0.28.0' } };
  };
  const macRes = await runAutoUpdaterCheck({
    updater: macUpdater,
    currentVersion: '0.27.4',
    manualMacUpdate: true,
    timeoutMs: 1000,
  });
  assert.deepEqual(macRes, {
    ok: true,
    status: 'available',
    version: '0.28.0',
    manualDownload: true,
    releaseUrl: 'https://github.com/dchadd427/ants/releases/tag/v0.28.0',
  });

  const dlUpdater = new EventEmitter();
  dlUpdater.checkForUpdates = async () => {
    dlUpdater.emit('checking-for-update');
    dlUpdater.emit('update-available', { version: '0.28.0' });
    dlUpdater.emit('download-progress', { percent: 42.6 });
    dlUpdater.emit('update-downloaded', { version: '0.28.0' });
    return { updateInfo: { version: '0.28.0' } };
  };
  const dlRes = await runAutoUpdaterCheck({
    updater: dlUpdater,
    currentVersion: '0.27.4',
    timeoutMs: 1000,
  });
  assert.deepEqual(dlRes, {
    ok: true,
    status: 'downloaded',
    version: '0.28.0',
  });
});

test('runAutoUpdaterCheck settles cleanly on silent resolve, error event, rejection, and timeout', async () => {
  assert.equal(AUTO_UPDATE_CHECK_TIMEOUT_MS, 15 * 1000);

  // Silent resolve with same version -> not-available
  const silentUpdater = new EventEmitter();
  silentUpdater.checkForUpdates = async () => ({ updateInfo: { version: '0.27.4' } });
  const emitted = [];
  const silentRes = await runAutoUpdaterCheck({
    updater: silentUpdater,
    currentVersion: '0.27.4',
    timeoutMs: 1000,
    onStatus: (p) => emitted.push(p),
  });
  assert.deepEqual(silentRes, { ok: true, status: 'not-available', version: '0.27.4' });
  assert.equal(emitted.length, 1);
  assert.equal(emitted[0].status, 'not-available');

  // Silent resolve with newer version -> available
  const silentNewUpdater = new EventEmitter();
  silentNewUpdater.checkForUpdates = async () => ({ updateInfo: { version: '0.29.0' } });
  const silentNewRes = await runAutoUpdaterCheck({
    updater: silentNewUpdater,
    currentVersion: '0.27.4',
    timeoutMs: 1000,
  });
  assert.deepEqual(silentNewRes, { ok: true, status: 'available', version: '0.29.0' });

  // Rejected checkForUpdates -> error
  const rejectUpdater = new EventEmitter();
  rejectUpdater.checkForUpdates = async () => { throw new Error('ERR_INTERNET_DISCONNECTED'); };
  const rejectEmitted = [];
  const rejectRes = await runAutoUpdaterCheck({
    updater: rejectUpdater,
    currentVersion: '0.27.4',
    timeoutMs: 1000,
    onStatus: (p) => rejectEmitted.push(p),
  });
  assert.equal(rejectRes.ok, false);
  assert.equal(rejectRes.status, 'error');
  assert.match(rejectRes.error, /ERR_INTERNET_DISCONNECTED/);
  assert.equal(rejectEmitted.length, 1);

  // Hung checkForUpdates -> safety timeout settles cleanly with error
  const hungUpdater = new EventEmitter();
  hungUpdater.checkForUpdates = () => new Promise(() => {});
  const timeoutEmitted = [];
  const timeoutRes = await runAutoUpdaterCheck({
    updater: hungUpdater,
    currentVersion: '0.27.4',
    timeoutMs: 40,
    onStatus: (p) => timeoutEmitted.push(p),
  });
  assert.equal(timeoutRes.ok, false);
  assert.equal(timeoutRes.status, 'error');
  assert.match(timeoutRes.error, /timed out/i);
  assert.equal(timeoutEmitted.length, 1);
  assert.equal(hungUpdater.listenerCount('update-not-available'), 0);
  assert.equal(hungUpdater.listenerCount('error'), 0);
});

test('main.js uses runAutoUpdaterCheck and never returns status checking after checkForUpdates settles', () => {
  const mainSrc = fs.readFileSync(path.join(__dirname, '..', 'main.js'), 'utf8');
  assert.match(mainSrc, /runAutoUpdaterCheck\(/);
  assert.doesNotMatch(
    mainSrc,
    /await\s+updater\.checkForUpdates\(\);\s*return\s*\{\s*ok:\s*true,\s*status:\s*'checking'/
  );
});

test('bottom-right legal footer includes clickable version shortcut wired to check for updates', () => {
  const pkg = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'package.json'), 'utf8'));
  const html = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'index.html'), 'utf8');
  const css = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'styles.css'), 'utf8');
  const appJs = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'client_updater.js'), 'utf8');

  const footerMatch = html.match(/<footer class="legal-links-bar"[\s\S]*?<\/footer>/);
  assert.ok(footerMatch, 'Expected legal-links-bar footer in index.html');
  assert.match(footerMatch[0], /id="btnFooterVersion"/);
  assert.ok(
    footerMatch[0].includes(`>v${pkg.version}</button>`),
    `Expected footer version button to display v${pkg.version}`
  );

  assert.match(css, /\.footer-version-btn\s*\{/);
  assert.match(css, /\.footer-version-btn\.is-checking\s*\{/);
  assert.match(css, /\.footer-version-btn\.is-update-ready\s*\{/);

  assert.match(appJs, /function updateFooterVersionDisplay\(/);
  assert.match(appJs, /function triggerUpdateCheck\(/);
  assert.match(appJs, /\$\('btnFooterVersion'\)/);
});

test('Electron legal/privacy/terms links open in default browser via guarded shell:openExternal IPC', () => {
  const { isSafeExternalUrl, isAllowlistedExternalUrl } = require('../src/security_guards');
  const mainJs = fs.readFileSync(path.join(__dirname, '..', 'main.js'), 'utf8');
  const preloadJs = fs.readFileSync(path.join(__dirname, '..', 'preload.js'), 'utf8');
  const bridgeJs = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'platform_bridge.js'), 'utf8');
  const appJs = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'desktop_handoff.js'), 'utf8');

  for (const legalUrl of [
    'https://play.playants.org/legal',
    'https://play.playants.org/legal#privacy',
    'https://play.playants.org/legal#terms',
  ]) {
    assert.equal(isSafeExternalUrl(legalUrl, { isPackaged: true }), true);
    assert.equal(isAllowlistedExternalUrl(legalUrl, { isPackaged: true }), true);
  }
  assert.equal(isSafeExternalUrl('file:///legal', { isPackaged: true }), false);
  assert.equal(isSafeExternalUrl('javascript:alert(1)', { isPackaged: true }), false);

  assert.match(mainJs, /ipcMain\.handle\('shell:openExternal'/);
  assert.match(preloadJs, /openExternal:\s*\(url\)\s*=>\s*ipcRenderer\.invoke\('shell:openExternal',\s*url\)/);
  assert.match(bridgeJs, /openExternal:\s*\(url\)\s*=>/);
  assert.match(appJs, /function syncLegalLinks\(/);
  assert.match(appJs, /syncLegalLinks\(\);/);
  assert.match(fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8'), /platform\.openExternal\(targetUrl\)/);
});

test('Issue #45: web client shows clean web version info without Electron dev fallback or Check for Updates button', async () => {
  const vm = require('node:vm');
  const pkg = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'package.json'), 'utf8'));
  const bridgeSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'platform_bridge.js'), 'utf8');
  const modalsSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'ui_modals.js'), 'utf8');
  const appJs = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'client_updater.js'), 'utf8');

  // 1. Web platform_bridge.checkForUpdates returns status: 'web' (not 'dev')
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
  assert.equal(webRoot.AntsPlatform.isElectron, false);
  const webCheck = await webRoot.AntsPlatform.checkForUpdates();
  assert.deepEqual({ ...webCheck }, { ok: true, status: 'web', version: pkg.version });
  assert.notEqual(webCheck.status, 'dev');

  // 2. ui_modals hides desktop updater actions on web and displays Web Client version info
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
    querySelectorAll() { return []; }
  }

  async function mountAndOpenSettings(isElectron) {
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
    const ctrl = sandbox.AntsModals.createModalsController({
      platform: {
        isElectron,
        APP_VERSION: pkg.version,
        DEFAULT_SETTINGS: { theme: 'colony-obsidian', playerName: '', closeAction: 'ask', launchAtLogin: false },
        DEFAULT_GAME_SETTINGS: {
          master: 100, mute: false, soundVolume: 100, musicVolume: 100, cantGoVolume: 50,
          graphicsQuality: 'high', shadows: true, fpsLimit: 'unlimited', zoomEnabled: true,
          showFps: false, showPing: false, scrollSpeed: 20, cursorSize: 1,
          antHealth: 'hurt', antHealthStyle: 'bar', healthChanges: true, chatFilter: 'all', chat: true,
        },
        loadGameSettings: async () => ({}),
        saveGameSettings: async (p) => p,
        saveSettings: async (p) => p,
        getLoginItemSettings: async () => ({ ok: true, supported: isElectron, openAtLogin: false }),
      },
      getSettings: () => ({ theme: 'colony-obsidian', playerName: '', closeAction: 'ask', launchAtLogin: false }),
      getPlatformInfo: () => ({ appVersion: pkg.version, platform: isElectron ? 'win32' : 'web', displays: [] }),
      onSettingsSaved() {},
      showToast() {},
    });
    await ctrl.openSettingsModal('account');
    return domById;
  }

  const webDom = await mountAndOpenSettings(false);
  assert.equal(webDom.get('settingsUpdatesTitle').textContent, 'Web Client');
  assert.equal(webDom.get('updaterStatusLabel').textContent, `Web client (v${pkg.version}) — always up to date.`);
  assert.ok(!webDom.get('updaterStatusLabel').textContent.includes('Development build'));
  assert.equal(webDom.get('settingsUpdateActions').classList.contains('hidden'), true);
  assert.equal(webDom.get('btnCheckUpdates').classList.contains('hidden'), true);

  const desktopDom = await mountAndOpenSettings(true);
  assert.equal(desktopDom.get('settingsUpdatesTitle').textContent, 'Client Updates');
  assert.equal(desktopDom.get('settingsUpdateActions').classList.contains('hidden'), false);

  // 3. app.js guards triggerUpdateCheck & applyUpdaterStatus on web
  assert.match(appJs, /if\s*\(!platform\.isElectron\)\s*\{\s*const webStatus = \{\s*ok:\s*true,\s*status:\s*'web'/);
});
