'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const guard = require('../src/protocol_guard');

const ROOT = path.resolve(__dirname, '..');
const INDEX_HTML = fs.readFileSync(path.join(ROOT, 'renderer', 'index.html'), 'utf8');
const STYLES_CSS = fs.readFileSync(path.join(ROOT, 'renderer', 'styles.css'), 'utf8');
const APP_JS = fs.readFileSync(path.join(ROOT, 'renderer', 'app.js'), 'utf8');
const MAIN_JS = fs.readFileSync(path.join(ROOT, 'main.js'), 'utf8');
const BRIDGE_JS = fs.readFileSync(path.join(ROOT, 'renderer', 'platform_bridge.js'), 'utf8');

function extractAppFunction(src, name) {
  const marker = `function ${name}(`;
  const start = src.indexOf(marker);
  assert.notEqual(start, -1, `Expected function ${name} in renderer/app.js`);
  let depth = 0;
  let began = false;
  for (let i = start; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') {
      depth++;
      began = true;
    } else if (ch === '}') {
      depth--;
      if (began && depth === 0) {
        return src.slice(start, i + 1);
      }
    }
  }
  throw new Error(`Unclosed function ${name}`);
}

function makeFakeElement(id) {
  const classes = new Set();
  return {
    id,
    textContent: '',
    title: '',
    disabled: false,
    classList: {
      add(...names) { names.forEach((n) => classes.add(n)); },
      remove(...names) { names.forEach((n) => classes.delete(n)); },
      toggle(name, force) {
        const shouldHave = force === undefined ? !classes.has(name) : Boolean(force);
        if (shouldHave) classes.add(name);
        else classes.delete(name);
        return shouldHave;
      },
      contains(name) { return classes.has(name); },
    },
  };
}

test('#472: parseAppSemver, normalizeAppVersion, and compareAppSemver compare clean semver releases', () => {
  assert.deepEqual(guard.parseAppSemver('v0.30.3'), {
    major: 0,
    minor: 30,
    patch: 3,
    prerelease: '',
    version: '0.30.3',
    tag: 'v0.30.3',
  });
  assert.equal(guard.normalizeAppVersion(' V0.30.4 '), '0.30.4');
  assert.equal(guard.normalizeAppVersion('@@GAME_VERSION@@'), null);
  assert.equal(guard.normalizeAppVersion('0.30'), null);
  assert.equal(guard.normalizeAppVersion(''), null);
  assert.equal(guard.normalizeAppVersion(null), null);
  assert.equal(guard.normalizeAppVersion(37), null);

  assert.equal(guard.compareAppSemver('0.30.3', '0.30.4'), -1);
  assert.equal(guard.compareAppSemver('v0.30.9', 'v0.30.10'), -1);
  assert.equal(guard.compareAppSemver('v0.30.4', '0.30.4'), 0);
  assert.equal(guard.compareAppSemver('0.31.0', '0.30.99'), 1);
  assert.equal(guard.compareAppSemver('1.0.0-rc.1', '1.0.0'), -1);
  assert.equal(guard.compareAppSemver('invalid', '0.30.4'), null);
});

test('#472: extractServerAppVersion reads release version from direct fields and nested live/lobbies payloads', () => {
  assert.equal(guard.extractServerAppVersion({ serverAppVersion: 'v0.30.4' }), '0.30.4');
  assert.equal(guard.extractServerAppVersion({ game_version: 'v0.30.5' }), '0.30.5');
  assert.equal(guard.extractServerAppVersion({ live: { count: 0, live: [], protocol: 37, version: 'v0.30.4' } }), '0.30.4');
  assert.equal(guard.extractServerAppVersion({ lobbies: { format: 1, lobbies: [], count: 0, version: '0.30.6' } }), '0.30.6');
  assert.equal(guard.extractServerAppVersion({ live: { count: 0, live: [], protocol: 37 } }), null);
  assert.equal(guard.extractServerAppVersion({ version: '@@GAME_VERSION@@' }), null);
  assert.equal(guard.extractServerAppVersion(null), null);
});

test('#472: evaluateAppVersionFreshness warns when behind live, stays quiet when current/ahead/offline, and defers to #205 protocol mismatch', () => {
  const electronBehind = guard.evaluateAppVersionFreshness({
    isElectron: true,
    online: true,
    clientVersion: '0.30.3',
    serverVersion: 'v0.30.4',
    protocolMismatch: false,
  });
  assert.equal(electronBehind.status, 'outdated');
  assert.equal(electronBehind.outdated, true);
  assert.equal(electronBehind.visible, true);
  assert.equal(electronBehind.suppressedByProtocolMismatch, false);
  assert.equal(electronBehind.headline, 'Update available');
  assert.equal(
    electronBehind.detail,
    'Update available: you are running v0.30.3 while live is v0.30.4 \u2014 update now for the latest fixes.'
  );

  const webBehind = guard.evaluateAppVersionFreshness({
    isElectron: false,
    online: true,
    clientVersion: '0.30.3',
    serverVersion: 'v0.30.4',
    protocolMismatch: false,
  });
  assert.equal(webBehind.outdated, true);
  assert.equal(webBehind.visible, true);
  assert.equal(webBehind.headline, 'New version live');
  assert.equal(webBehind.detail, 'New version v0.30.4 is live \u2014 click Refresh to update.');

  // #205 hard-block protocol mismatch takes visual precedence without altering protocolGuard
  const suppressedByProto = guard.evaluateAppVersionFreshness({
    isElectron: true,
    online: true,
    clientVersion: '0.30.3',
    serverVersion: 'v0.30.4',
    protocolMismatch: true,
  });
  assert.equal(suppressedByProto.outdated, true);
  assert.equal(suppressedByProto.suppressedByProtocolMismatch, true);
  assert.equal(suppressedByProto.visible, false);

  const current = guard.evaluateAppVersionFreshness({
    isElectron: true,
    online: true,
    clientVersion: '0.30.4',
    serverVersion: 'v0.30.4',
  });
  assert.equal(current.status, 'up_to_date');
  assert.equal(current.outdated, false);
  assert.equal(current.visible, false);

  const ahead = guard.evaluateAppVersionFreshness({
    isElectron: true,
    online: true,
    clientVersion: '0.30.5',
    serverVersion: 'v0.30.4',
  });
  assert.equal(ahead.status, 'ahead');
  assert.equal(ahead.outdated, false);

  const offline = guard.evaluateAppVersionFreshness({
    isElectron: true,
    online: false,
    clientVersion: '0.30.3',
    serverVersion: 'v0.30.4',
  });
  assert.equal(offline.status, 'unknown');
  assert.equal(offline.outdated, false);
});

test('#472: resolveOutdatedBannerCta maps Electron updater states and Web refresh CTA cleanly', () => {
  const webCta = guard.resolveOutdatedBannerCta({ isElectron: false });
  assert.equal(webCta.primaryLabel, 'Refresh Now');
  assert.equal(webCta.primaryAction, 'reload');
  assert.equal(webCta.primaryDisabled, false);
  assert.equal(webCta.showReleasesLink, false);

  const idleCta = guard.resolveOutdatedBannerCta({ isElectron: true, updaterStatus: { status: 'idle' } });
  assert.equal(idleCta.primaryLabel, 'Check & Update');
  assert.equal(idleCta.primaryAction, 'check');
  assert.equal(idleCta.primaryDisabled, false);
  assert.equal(idleCta.showReleasesLink, false);

  const checkingCta = guard.resolveOutdatedBannerCta({ isElectron: true, updaterStatus: { status: 'checking' } });
  assert.equal(checkingCta.primaryLabel, 'Checking for Updates...');
  assert.equal(checkingCta.primaryDisabled, true);

  const dlProgressCta = guard.resolveOutdatedBannerCta({ isElectron: true, updaterStatus: { status: 'downloading', percent: 64.2 } });
  assert.equal(dlProgressCta.primaryLabel, 'Downloading Update (64%)...');
  assert.equal(dlProgressCta.primaryDisabled, true);

  const downloadedCta = guard.resolveOutdatedBannerCta({ isElectron: true, updaterStatus: { status: 'downloaded', version: '0.30.4' } });
  assert.equal(downloadedCta.primaryLabel, '\u21bb Restart & Update');
  assert.equal(downloadedCta.primaryAction, 'install');
  assert.equal(downloadedCta.primaryReady, true);

  const manualCta = guard.resolveOutdatedBannerCta({
    isElectron: true,
    updaterStatus: { status: 'available', manualDownload: true, version: '0.30.4' },
  });
  assert.equal(manualCta.primaryLabel, 'Download Update');
  assert.equal(manualCta.primaryAction, 'install');
  assert.equal(manualCta.primaryReady, true);

  const fallbackCta = guard.resolveOutdatedBannerCta({ isElectron: true, updaterStatus: { status: 'error' } });
  assert.equal(fallbackCta.primaryLabel, 'Check & Update');
  assert.equal(fallbackCta.showReleasesLink, true);
});

test('#472: platform_bridge fetchHubState surfaces serverAppVersion from /live alongside serverProtocol', async () => {
  const sandbox = {
    console,
    URL,
    URLSearchParams,
    AbortController,
    setTimeout,
    clearTimeout,
    AntsProtocolGuard: guard,
    location: {
      origin: 'https://play.playants.org',
      protocol: 'https:',
      host: 'play.playants.org',
      hostname: 'play.playants.org',
      href: 'https://play.playants.org/',
      pathname: '/',
      search: '',
      hash: '',
    },
    navigator: { userAgent: 'Mozilla/5.0' },
    document: { createElement: () => ({ style: {} }), body: { appendChild() {}, removeChild() {} } },
    fetch: async (url) => {
      if (String(url).endsWith('/lobbies')) {
        return { ok: true, status: 200, json: async () => ({ format: 1, count: 0, lobbies: [] }) };
      }
      if (String(url).endsWith('/live')) {
        return {
          ok: true,
          status: 200,
          json: async () => ({ count: 0, live: [], sim_rules: 25, protocol: 37, version: 'v0.30.4' }),
        };
      }
      return { ok: true, status: 200, json: async () => ({ now: { matches: 0, players: 1 } }) };
    },
  };
  sandbox.window = sandbox;
  sandbox.globalThis = sandbox;
  vm.runInNewContext(BRIDGE_JS, sandbox);

  const hubState = await sandbox.AntsPlatform.fetchHubState();
  assert.equal(hubState.online, true);
  assert.equal(hubState.serverProtocol, 37);
  assert.equal(hubState.serverAppVersion, '0.30.4');
});

test('#472: app.js syncAppVersionGuard & renderOutdatedVersionBanner drive DOM banner across Electron, Web, and #205 protocol mismatch', () => {
  assert.match(INDEX_HTML, /id="outdatedVersionBar"/);
  assert.match(INDEX_HTML, /id="btnOutdatedVersionAction"/);
  assert.match(INDEX_HTML, /id="btnOutdatedVersionReleases"/);
  assert.match(STYLES_CSS, /\.outdated-version-bar\s*\{/);
  assert.match(MAIN_JS, /extractServerAppVersion/);

  const dom = new Map();
  for (const id of [
    'outdatedVersionBar',
    'outdatedVersionTitle',
    'outdatedVersionDetail',
    'btnOutdatedVersionAction',
    'btnOutdatedVersionReleases',
  ]) {
    const el = makeFakeElement(id);
    if (id === 'outdatedVersionBar' || id === 'btnOutdatedVersionReleases') el.classList.add('hidden');
    dom.set(id, el);
  }

  let updateCheckCalls = 0;
  const ctx = {
    window: { AntsProtocolGuard: guard },
    $: (id) => dom.get(id) || null,
    platform: { isElectron: true, APP_VERSION: '0.30.3' },
    state: {
      platformInfo: { appVersion: '0.30.3' },
      hub: { online: true, serverAppVersion: '0.30.4' },
      wsConnected: true,
      lobby: { connected: false },
      protocolGuard: { mismatch: false },
      versionGuard: null,
      versionAutoUpdateKey: '',
      hubGameVersion: null,
      updaterStatus: { status: 'idle', version: '' },
    },
    triggerUpdateCheck: async () => { updateCheckCalls++; },
  };
  const fnNames = [
    'getCurrentAppVersion',
    'isOnlineProtocolMismatched',
    'getEffectiveServerAppVersion',
    'renderOutdatedVersionBanner',
    'syncAppVersionGuard',
  ];
  const code = fnNames.map((n) => extractAppFunction(APP_JS, n)).join('\n');
  vm.runInNewContext(code, ctx);

  // 1. Electron client on v0.30.3 while live is v0.30.4 (protocol matches): shows prominent banner & auto-checks once
  ctx.syncAppVersionGuard();
  assert.equal(dom.get('outdatedVersionBar').classList.contains('hidden'), false);
  assert.equal(dom.get('outdatedVersionTitle').textContent, 'Update available');
  assert.match(dom.get('outdatedVersionDetail').textContent, /v0\.30\.3/);
  assert.match(dom.get('outdatedVersionDetail').textContent, /v0\.30\.4/);
  assert.equal(dom.get('btnOutdatedVersionAction').textContent, 'Check & Update');
  assert.equal(updateCheckCalls, 1);

  // Re-syncing same version pair does not spam update checks
  ctx.syncAppVersionGuard();
  assert.equal(updateCheckCalls, 1);

  // 2. Updater finishes downloading -> CTA flips to Restart & Update
  ctx.state.updaterStatus = { status: 'downloaded', version: '0.30.4' };
  ctx.renderOutdatedVersionBanner();
  assert.equal(dom.get('btnOutdatedVersionAction').textContent, '\u21bb Restart & Update');
  assert.equal(dom.get('btnOutdatedVersionAction').classList.contains('is-ready'), true);

  // 3. Real #205 protocol mismatch occurs -> outdatedVersionBar hides so #protocolMismatchBar hard-blocks cleanly
  ctx.state.protocolGuard = { mismatch: true };
  ctx.syncAppVersionGuard();
  assert.equal(dom.get('outdatedVersionBar').classList.contains('hidden'), true);

  // 4. Web tab on v0.30.3 while live is v0.30.4 -> shows Refresh Now banner with zero desktop update checks
  ctx.platform.isElectron = false;
  ctx.state.protocolGuard = { mismatch: false };
  ctx.syncAppVersionGuard();
  assert.equal(dom.get('outdatedVersionBar').classList.contains('hidden'), false);
  assert.equal(dom.get('outdatedVersionTitle').textContent, 'New version live');
  assert.equal(dom.get('outdatedVersionDetail').textContent, 'New version v0.30.4 is live \u2014 click Refresh to update.');
  assert.equal(dom.get('btnOutdatedVersionAction').textContent, 'Refresh Now');
  assert.equal(updateCheckCalls, 1);

  // 5. Up-to-date client -> banner hides cleanly
  ctx.state.hub.serverAppVersion = '0.30.3';
  ctx.syncAppVersionGuard();
  assert.equal(dom.get('outdatedVersionBar').classList.contains('hidden'), true);
});
