'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const vm = require('node:vm');
const { execFileSync } = require('node:child_process');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

const buildInfoApi = require('../src/build_info');
const stampScript = require('../scripts/stamp_build_info');

function readRepo(rel) {
  return fs.readFileSync(path.join(REPO_ROOT, rel), 'utf8');
}

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

test('build_info.js: normalizeBuildInfo sanitizes build numbers, SHAs, dates, and placeholders', () => {
  assert.deepEqual(
    buildInfoApi.normalizeBuildInfo({
      buildNumber: ' #1234 ',
      buildId: '9E754B226ABCDEF1234567890',
      buildDate: '2026-12-15T18:55:00Z',
    }),
    { buildNumber: '1234', buildId: '9e754b2', buildDate: '2026-12-15T18:55:00Z' }
  );

  assert.deepEqual(
    buildInfoApi.normalizeBuildInfo({
      buildNumber: 'not-a-number',
      buildId: '@@BUILD_ID@@',
      buildDate: '@@BUILD_DATE@@',
    }),
    { buildNumber: '', buildId: '', buildDate: '' }
  );

  assert.deepEqual(
    buildInfoApi.normalizeBuildInfo({
      buildNumber: 'unknown',
      buildId: 'none',
      buildDate: '',
    }),
    { buildNumber: '', buildId: '', buildDate: '' }
  );
});

test('build_info.js: formatBuildDate formats ISO, PT, YYYY-MM-DD, and compact dates deterministically', () => {
  assert.equal(buildInfoApi.formatBuildDate('2026-12-15T18:55:00Z'), 'Dec 15, 2026');
  assert.equal(buildInfoApi.formatBuildDate('2026-04-05 14:22 PT'), 'Apr 5, 2026');
  assert.equal(buildInfoApi.formatBuildDate('2026-01-09'), 'Jan 9, 2026');
  assert.equal(buildInfoApi.formatBuildDate('20260704'), 'Jul 4, 2026');
  assert.equal(buildInfoApi.formatBuildDate('@@BUILD_DATE@@'), '');
  assert.equal(buildInfoApi.formatBuildDate(''), '');
});

test('build_info.js: formatBuildMetaLine and formatBuildTooltipTag handle all metadata combinations', () => {
  assert.equal(
    buildInfoApi.formatBuildMetaLine({ buildNumber: '482', buildId: '9e754b2', buildDate: '2026-12-15T18:55:00Z' }),
    'Build #482 (9e754b2) \u00b7 Dec 15, 2026'
  );
  assert.equal(
    buildInfoApi.formatBuildMetaLine({ buildNumber: '', buildId: '9e754b2', buildDate: '2026-12-15 18:55 PT' }),
    'Build 9e754b2 \u00b7 Dec 15, 2026'
  );
  assert.equal(
    buildInfoApi.formatBuildMetaLine({ buildNumber: '482', buildId: '', buildDate: '' }),
    'Build #482'
  );
  assert.equal(
    buildInfoApi.formatBuildMetaLine({ buildNumber: '', buildId: '', buildDate: '2026-12-15' }),
    'Built Dec 15, 2026'
  );
  assert.equal(buildInfoApi.formatBuildMetaLine({}), '');

  assert.equal(
    buildInfoApi.formatBuildTooltipTag({ buildNumber: '482', buildId: '9e754b2', buildDate: '2026-12-15T18:55:00Z' }),
    'Build #482 \u00b7 Dec 15, 2026'
  );
  assert.equal(
    buildInfoApi.formatBuildTooltipTag({ buildNumber: '', buildId: '9e754b2', buildDate: '2026-12-15 18:55 PT' }),
    'Build 9e754b2 \u00b7 Dec 15, 2026'
  );
});

test('build_info.js: formatVersionTooltip appends build number and date across updater statuses', () => {
  const desktopMeta = { buildNumber: '1234', buildId: '9e754b2', buildDate: '2026-12-15T18:55:00Z' };
  const webMeta = { buildNumber: '', buildId: '9e754b2', buildDate: '2026-12-15 18:55 PT' };

  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'not-available', version: '0.28.0', buildInfo: desktopMeta, isElectron: true }),
    'Up to date (v0.28.0) \u00b7 Build #1234 \u00b7 Dec 15, 2026 \u2014 click to check again'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'idle', version: '0.28.0', buildInfo: desktopMeta, isElectron: true }),
    'Ants & Uncles v0.28.0 \u00b7 Build #1234 \u00b7 Dec 15, 2026 \u2014 click to check for updates'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'dev', version: '0.28.0', buildInfo: desktopMeta, isElectron: true }),
    'Development build (v0.28.0) \u00b7 Build #1234 \u00b7 Dec 15, 2026 \u2014 click to open Profile & Updates'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'available', version: '0.28.0', targetVersion: '0.29.0', manualDownload: true, buildInfo: desktopMeta, isElectron: true }),
    'Update v0.29.0 available \u00b7 Build #1234 \u00b7 Dec 15, 2026 \u2014 click to download'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'downloaded', version: '0.28.0', targetVersion: '0.29.0', buildInfo: desktopMeta, isElectron: true }),
    'Update v0.29.0 ready \u00b7 Build #1234 \u00b7 Dec 15, 2026 \u2014 click to restart & update'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'web', version: '0.28.0', buildInfo: webMeta, isElectron: false }),
    'Web client (v0.28.0) \u00b7 Build 9e754b2 \u00b7 Dec 15, 2026 \u2014 click to view Profile & Version'
  );
  assert.equal(
    buildInfoApi.formatVersionTooltip({ status: 'not-available', version: '0.28.0', buildInfo: {}, isElectron: true }),
    'Up to date (v0.28.0) \u2014 click to check again'
  );
});

test('stamp_build_info.js: resolves env/CI/git metadata and writes build_info.json via CLI', () => {
  const fromEnv = stampScript.resolveBuildInfo({
    env: {
      ANTS_BUILD_NUMBER: '777',
      ANTS_BUILD_ID: 'abcdef1234567890',
      ANTS_BUILD_DATE: '2026-12-15T12:00:00Z',
    },
    runGit: () => '',
  });
  assert.deepEqual(fromEnv, {
    buildNumber: '777',
    buildId: 'abcdef1',
    buildDate: '2026-12-15T12:00:00Z',
  });

  const fromGit = stampScript.resolveBuildInfo({
    env: {},
    nowIso: '2026-12-16T01:02:03Z',
    runGit: (args) => (args[0] === 'rev-list' ? '4096' : 'deadbee'),
  });
  assert.deepEqual(fromGit, {
    buildNumber: '4096',
    buildId: 'deadbee',
    buildDate: '2026-12-16T01:02:03Z',
  });

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-build-info-'));
  try {
    const outPath = path.join(tmpDir, 'build_info.json');
    execFileSync(process.execPath, [path.join(CLIENT_DIR, 'scripts', 'stamp_build_info.js'), '--out', outPath], {
      env: {
        ...process.env,
        ANTS_BUILD_NUMBER: '905',
        ANTS_BUILD_ID: '1234567890abcdef',
        ANTS_BUILD_DATE: '2026-12-15T19:00:00Z',
      },
      encoding: 'utf8',
    });
    const written = JSON.parse(fs.readFileSync(outPath, 'utf8'));
    assert.deepEqual(written, {
      buildNumber: '905',
      buildId: '1234567',
      buildDate: '2026-12-15T19:00:00Z',
    });
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('platform_bridge.js: web getPlatformInfo reads header.topnav data-build/data-built/data-build-number', async () => {
  const attrs = {
    'data-version': 'v0.28.0',
    'data-build': '9e754b2',
    'data-built': '2026-12-15 18:55 PT',
    'data-build-number': '512',
  };
  const sandbox = {
    console,
    URL,
    URLSearchParams,
    setTimeout,
    clearTimeout,
    AntsBuildInfo: buildInfoApi,
    location: { protocol: 'https:', origin: 'https://play.playants.org', hostname: 'play.playants.org', href: 'https://play.playants.org/' },
    navigator: { userAgent: 'Mozilla/5.0' },
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 1,
    document: {
      querySelector(sel) {
        if (sel === 'header.topnav') {
          return { getAttribute: (k) => (k in attrs ? attrs[k] : null) };
        }
        return null;
      },
    },
    localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    fetch: async () => ({ ok: false, status: 404, json: async () => ({}) }),
  };
  sandbox.window = sandbox;
  sandbox.globalThis = sandbox;
  vm.runInNewContext(readClient('renderer/platform_bridge.js'), sandbox);

  const info = await sandbox.AntsPlatform.getPlatformInfo();
  assert.deepEqual(info.buildInfo, {
    buildNumber: '512',
    buildId: '9e754b2',
    buildDate: '2026-12-15 18:55 PT',
  });
});

test('ui_modals.js: Settings -> Profile renders settingsBuildMeta for Electron & Web without altering updaterStatusLabel', async () => {
  async function runSettingsOpen(isElectron, buildInfo) {
    const dom = new Map();
    const makeEl = (id) => {
      const classes = new Set();
      const el = {
        id,
        textContent: '',
        value: '',
        checked: false,
        disabled: false,
        title: '',
        style: {},
        dataset: {},
        children: [],
        firstChild: null,
        classList: {
          add: (...c) => c.forEach((x) => classes.add(x)),
          remove: (...c) => c.forEach((x) => classes.delete(x)),
          toggle: (c, f) => (f === undefined ? (classes.has(c) ? classes.delete(c) : classes.add(c)) : (f ? classes.add(c) : classes.delete(c))),
          contains: (c) => classes.has(c),
        },
        setAttribute: () => {},
        addEventListener: () => {},
        appendChild: (c) => el.children.push(c),
        removeChild: () => {},
        querySelector: () => null,
        querySelectorAll: () => [],
      };
      return el;
    };
    for (const id of [
      'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
      'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
      'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
      'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
      'gameplayWindowCard', 'gameplayCloseActionRow', 'gameplayLaunchAtLoginRow', 'launchAtLoginTitle', 'toggleLaunchAtLogin',
      'setCloseActionGroup', 'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize',
      'toggleMapZoom', 'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'toggleInGameChat', 'setPlayerName',
      'settingsAppVersion', 'settingsBuildMeta', 'settingsUpdatesCard', 'settingsUpdatesTitle', 'settingsUpdatesDesc',
      'updaterStatusLabel', 'settingsUpdateActions', 'btnCheckUpdates', 'btnSettingsInstallUpdate', 'settingsOverlay',
      'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings', 'btnResetSettings',
    ]) {
      dom.set(id, makeEl(id));
    }

    const sandbox = {
      console,
      AntsBuildInfo: buildInfoApi,
      document: {
        documentElement: { dataset: {} },
        activeElement: null,
        getElementById: (id) => dom.get(id) || null,
        querySelector: () => null,
        querySelectorAll: () => [],
        createElement: (tag) => makeEl(tag),
      },
      addEventListener() {},
      localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    };
    sandbox.window = sandbox;
    sandbox.globalThis = sandbox;
    vm.runInNewContext(readClient('renderer/ui_modals.js'), sandbox);

    const ctrl = sandbox.AntsModals.createModalsController({
      platform: {
        isElectron,
        APP_VERSION: '0.28.0',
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
      getPlatformInfo: () => ({ appVersion: '0.28.0', os: isElectron ? 'win32' : 'web', displays: [], buildInfo }),
      onSettingsSaved() {},
      showToast() {},
    });
    await ctrl.openSettingsModal('account');
    return dom;
  }

  const desktopDom = await runSettingsOpen(true, { buildNumber: '1234', buildId: '9e754b2', buildDate: '2026-12-15T18:55:00Z' });
  assert.equal(desktopDom.get('settingsBuildMeta').textContent, 'Build #1234 (9e754b2) \u00b7 Dec 15, 2026');
  assert.equal(desktopDom.get('settingsBuildMeta').classList.contains('hidden'), false);

  const webDom = await runSettingsOpen(false, { buildNumber: '', buildId: '9e754b2', buildDate: '2026-12-15 18:55 PT' });
  assert.equal(webDom.get('settingsBuildMeta').textContent, 'Build 9e754b2 \u00b7 Dec 15, 2026');
  assert.equal(webDom.get('settingsBuildMeta').classList.contains('hidden'), false);
  assert.equal(webDom.get('updaterStatusLabel').textContent, 'Web client (v0.28.0) \u2014 always up to date.');

  const emptyDom = await runSettingsOpen(true, {});
  assert.equal(emptyDom.get('settingsBuildMeta').textContent, '');
  assert.equal(emptyDom.get('settingsBuildMeta').classList.contains('hidden'), true);
});

test('Release, Docker, Web, and Renderer build metadata wiring invariants', () => {
  const html = readClient('renderer/index.html');
  assert.ok(html.includes('id="settingsBuildMeta"'), 'index.html must include settingsBuildMeta element');
  assert.ok(
    html.indexOf('src="../src/build_info.js"') > 0 &&
      html.indexOf('src="../src/build_info.js"') < html.indexOf('src="platform_bridge.js"'),
    'index.html must load build_info.js before platform_bridge.js'
  );

  const pkg = JSON.parse(readClient('package.json'));
  assert.equal(pkg.scripts.predist, 'node scripts/stamp_build_info.js');
  assert.ok(pkg.build.files.includes('build_info.json'), 'package.json build.files must package build_info.json');

  const dockerfile = readRepo('Dockerfile');
  assert.ok(dockerfile.includes('electron-client/src/build_info.js'), 'Dockerfile must copy build_info.js');
  assert.ok(dockerfile.includes('data-build=\\"') && dockerfile.includes('data-built=\\"'), 'Dockerfile must stamp data-build and data-built onto lobby.html');

  const buildSite = readRepo('scripts/build_site.sh');
  assert.ok(buildSite.includes('electron-client/src/build_info.js'), 'build_site.sh must copy build_info.js');
  assert.ok(buildSite.includes('data-build=') && buildSite.includes('data-built='), 'build_site.sh must stamp lobby.html');

  const devStack = readClient('scripts/dev_stack.js');
  assert.ok(devStack.includes("'/src/build_info.js'"), 'dev_stack.js must serve /src/build_info.js');

  const relYml = readRepo('.github/workflows/release-installers.yml');
  const stampCalls = relYml.match(/node scripts\/stamp_build_info\.js/g) || [];
  assert.equal(stampCalls.length, 3, 'release-installers.yml must stamp build_info.json in Windows, macOS, and Linux jobs');
});
