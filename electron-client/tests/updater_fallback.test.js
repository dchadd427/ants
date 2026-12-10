'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const {
  GITHUB_LATEST_RELEASE_API_URL,
  PERIODIC_UPDATE_CHECK_INTERVAL_MS,
  compareSemver,
  checkGithubLatestReleaseFallback,
  createPeriodicUpdateChecker,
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
          html_url: 'https://github.com/dchadd427/ants-dist/releases/tag/v0.26.0',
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
    releaseUrl: 'https://github.com/dchadd427/ants-dist/releases/tag/v0.26.0',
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
  assert.equal(res.releaseUrl, 'https://github.com/dchadd427/ants-dist/releases/tag/v0.26.1');
});

test('checkGithubLatestReleaseFallback reports not-available when already up to date', async () => {
  const fetchImpl = async () => ({
    ok: true,
    status: 200,
    async json() {
      return {
        tag_name: 'v0.25.0',
        html_url: 'https://github.com/dchadd427/ants-dist/releases/tag/v0.25.0',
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
