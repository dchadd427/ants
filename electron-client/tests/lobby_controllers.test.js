'use strict';

const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const vm = require('node:vm');
const { createCloudSettings } = require('../src/cloud_settings');

const read = name => fs.readFileSync(path.join(__dirname, '..', 'renderer', name), 'utf8');

test('lobby controllers load before app.js and share live state', async () => {
  const html = read('index.html');
  const window = { innerWidth: 390, innerHeight: 844 };
  const context = vm.createContext({ window, URL });
  for (const name of ['client_updater', 'desktop_handoff', 'mobile_navigation', 'profile_images']) {
    const file = name + '.js';
    const offset = html.indexOf('src="' + file + '"');
    assert.ok(offset >= 0 && offset < html.indexOf('src="app.js"'), file);
    vm.runInContext(read(file), context, { filename: file });
  }
  const state = {};
  const deps = { state, platform: { isElectron: false }, $: () => null };
  const mobile = window.createMobileNavigation(deps);
  assert.equal(mobile.isMobileTabMode(), true);
  window.innerWidth = 1200;
  assert.equal(mobile.isMobileTabMode(), false);
  const desktop = window.createDesktopHandoff(deps);
  state.settings = { serverUrl: 'https://example.org/play' };
  assert.equal(desktop.getLegalOrigin(), 'https://example.org');
  const images = window.createProfileImages(deps);
  assert.equal(images.resolveSafeAvatarUrl('javascript:alert(1)'), '');
  const updater = window.createClientUpdater({
    ...deps, getCurrentAppVersion: () => '1.2.3',
    renderProtocolMismatchBanner() {}, renderOutdatedVersionBanner() {},
  });
  const result = await updater.triggerUpdateCheck();
  assert.equal(result.status, 'web');
  assert.equal(state.updaterStatus, result);
});

test('cloud settings reject invalid patches and unauthenticated calls before network access', async () => {
  const settings = createCloudSettings({
    getActiveServerUrl: () => 'https://example.org',
    fetchHubSessionCookieHeader: async () => '',
  });
  assert.equal((await settings.saveCloudSettings([])).status, 400);
  assert.equal((await settings.saveCloudSettings({})).status, 401);
  assert.equal((await settings.fetchCloudSettings()).status, 401);
});
