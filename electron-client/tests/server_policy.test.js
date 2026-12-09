'use strict';

const fs = require('node:fs');
const path = require('node:path');
const test = require('node:test');
const assert = require('node:assert/strict');
const {
  DEFAULT_SERVER_URL,
  isLoopbackHost,
  isLoopbackUrl,
  resolveServerPolicy,
} = require('../src/server_policy');
const {
  toGameWsUrl,
  normalizeMapServerUrl,
  buildGameArgs,
} = require('../src/launch_args');

const BASE_SETTINGS = {
  playerName: 'Player',
  displayMode: 'fullscreen',
  resolution: '1920x1080',
  displayIndex: 0,
  showFps: false,
  showPing: true,
  startCardSeconds: 10,
};

test('isLoopbackHost catches all IPv4, IPv6, bracketed, trailing-dot, and *.localhost loopback forms while allowing public & LAN hosts', () => {
  const loopbackHosts = [
    'localhost',
    'LOCALHOST',
    'localhost.',
    'sub.localhost',
    'a.b.localhost.',
    '127.0.0.1',
    '127.0.0.2',
    '127.255.255.254',
    '127.1',
    '0.0.0.0',
    '0.1.2.3',
    '0.0.0.1',
    '2130706433',
    '0x7f000001',
    '0177.0.0.1',
    'localhost.localdomain',
    'sub.localhost.localdomain',
    'ip6-localhost',
    'ip6-loopback',
    '::1',
    '[::1]',
    '[::1%lo0]',
    '0:0:0:0:0:0:0:1',
    '[0000:0000:0000:0000:0000:0000:0000:0001]',
    '::',
    '[::]',
    '0:0:0:0:0:0:0:0',
    '::ffff:127.0.0.1',
    '[::ffff:127.0.0.1]',
    '[::ffff:7f00:1]',
    '::ffff:0.0.0.0',
    '::ffff:0.1.2.3',
    '[::127.0.0.1]',
    '[::0.1.2.3]',
    '[::ffff:0:127.0.0.1]',
    '[64:ff9b::127.0.0.1]',
    '[64:ff9b::0.0.0.1]',
  ];
  for (const h of loopbackHosts) {
    assert.equal(isLoopbackHost(h), true, `expected loopback host: ${h}`);
  }

  const allowedHosts = [
    'play.playants.org',
    'playants.org',
    '192.168.1.20',
    '10.0.0.5',
    '172.16.0.1',
    'notlocalhost.org',
    'localhost.example.com',
    'fe80::1',
    '',
    null,
    undefined,
  ];
  for (const h of allowedHosts) {
    assert.equal(isLoopbackHost(h), false, `expected non-loopback host: ${String(h)}`);
  }
});

test('isLoopbackUrl detects loopback across http(s) and ws(s) URLs and allows production & LAN URLs', () => {
  const blockedUrls = [
    'http://127.0.0.1:8080',
    'ws://127.0.0.1:8080/ws',
    'https://localhost:8443/hub/ws',
    'http://sub.localhost:8080',
    'http://[::1]:8080',
    'ws://[::1]:8080/ws',
    'ws://[::ffff:127.0.0.1]:8080/ws',
    'http://0.0.0.0:8080',
    'http://0.1.2.3:8080',
    'ws://0.0.0.1:8080/ws',
    'http://[::]:8080',
    'http://[::127.0.0.1]:8080',
    'http://[::ffff:0:127.0.0.1]:8080',
    'http://[64:ff9b::127.0.0.1]:8080',
    'http://[::1%25lo0]:8080',
    'http://localhost.localdomain:8080',
    'http://ip6-localhost:8080',
    '127.0.0.1:8080',
  ];
  for (const u of blockedUrls) {
    assert.equal(isLoopbackUrl(u), true, `expected loopback URL: ${u}`);
  }

  const allowedUrls = [
    'https://play.playants.org',
    'wss://play.playants.org/ws',
    'http://192.168.1.20:8080',
    'ws://10.0.0.5:4002/ws',
    '',
    null,
  ];
  for (const u of allowedUrls) {
    assert.equal(isLoopbackUrl(u), false, `expected non-loopback URL: ${String(u)}`);
  }
});

test('resolveServerPolicy hard-blocks local dev env, loopback URLs, and dev companion origins when isPackaged=true', () => {
  const policy = resolveServerPolicy({
    isPackaged: true,
    env: {
      ANTS_DEV_MODE: '1',
      ANTS_SERVER_URL: 'http://127.0.0.1:8080',
    },
    defaultServerUrl: DEFAULT_SERVER_URL,
  });

  assert.equal(policy.isPackaged, true);
  assert.equal(policy.isDevServer, false);
  assert.equal(policy.allowLoopback, false);
  assert.equal(policy.getActiveServerUrl(), 'https://play.playants.org');

  for (const bad of [
    'http://127.0.0.1:8080',
    'http://localhost:8080',
    'http://sub.localhost:8080',
    'http://[::1]:8080',
    'http://[::ffff:127.0.0.1]:8080',
    'http://0.0.0.0:8080',
    'http://0.1.2.3:8080',
    'http://play.playants.org',
    'https://beta.playants.org',
    'wss://beta.playants.org/ws',
    'https://evil.example',
    'https://user:pass@play.playants.org',
    'http://192.168.1.50:8080',
    'http://169.254.169.254',
    'file:///etc/passwd',
    'not-a-url',
    '',
  ]) {
    assert.equal(policy.normalizeServerUrl(bad), 'https://play.playants.org', `packaged must block ${bad}`);
    assert.equal(policy.isUrlAllowed(bad, { allowWs: true }), false, `packaged isUrlAllowed must reject ${bad}`);
  }
  assert.equal(policy.normalizeServerUrl('https://play.playants.org/'), 'https://play.playants.org');
  assert.equal(policy.isUrlAllowed('https://play.playants.org', { allowWs: false }), true);
  assert.equal(policy.isUrlAllowed('wss://play.playants.org/ws', { allowWs: true }), true);
  assert.equal(policy.isUrlAllowed('ws://play.playants.org/ws', { allowWs: true }), false);

  assert.deepEqual(Array.from(policy.companionAllowedOrigins), ['https://play.playants.org']);
  assert.equal(policy.companionAllowedOrigins.has('http://127.0.0.1:8080'), false);
  assert.equal(policy.companionAllowedOrigins.has('http://localhost:8080'), false);
});

test('resolveServerPolicy preserves dev stack URL and dev companion origins when isPackaged=false', () => {
  const devPolicy = resolveServerPolicy({
    isPackaged: false,
    env: {
      ANTS_DEV_MODE: '1',
      ANTS_SERVER_URL: 'http://127.0.0.1:8080/',
    },
    defaultServerUrl: DEFAULT_SERVER_URL,
  });
  assert.equal(devPolicy.isPackaged, false);
  assert.equal(devPolicy.isDevServer, true);
  assert.equal(devPolicy.allowLoopback, true);
  assert.equal(devPolicy.getActiveServerUrl(), 'http://127.0.0.1:8080');
  assert.equal(devPolicy.companionAllowedOrigins.has('http://127.0.0.1:8080'), true);
  assert.equal(devPolicy.companionAllowedOrigins.has('http://localhost:8080'), true);
  assert.equal(devPolicy.companionAllowedOrigins.has('https://play.playants.org'), true);

  const nonDevUnpackaged = resolveServerPolicy({
    isPackaged: false,
    env: {},
    defaultServerUrl: DEFAULT_SERVER_URL,
  });
  assert.equal(nonDevUnpackaged.isDevServer, false);
  assert.equal(nonDevUnpackaged.getActiveServerUrl(), 'https://play.playants.org');
});

test('launch_args enforces allowLoopback=false for packaged builds and emits --server for dev solo/menu launches', () => {
  // Packaged policy strips loopback URLs from --join-url, --server, and --map-server
  assert.equal(toGameWsUrl('http://127.0.0.1:8080', { allowLoopback: false }), '');
  assert.equal(toGameWsUrl('ws://localhost:8080/ws', { allowLoopback: false }), '');
  assert.equal(toGameWsUrl('ws://[::1]:8080/ws', { allowLoopback: false }), '');
  assert.equal(toGameWsUrl('https://play.playants.org', { allowLoopback: false }), 'wss://play.playants.org/ws');

  assert.equal(normalizeMapServerUrl('http://127.0.0.1:8080', { allowLoopback: false }), '');
  assert.equal(normalizeMapServerUrl('http://sub.localhost:8080', { allowLoopback: false }), '');
  assert.equal(normalizeMapServerUrl('https://play.playants.org/', { allowLoopback: false }), 'https://play.playants.org');

  const packagedArgs = buildGameArgs(
    {
      joinUrl: 'http://127.0.0.1:8080',
      server: 'http://localhost:8080',
      room: 'room-1',
      mapServer: 'http://[::1]:8080',
    },
    BASE_SETTINGS,
    { allowLoopback: false }
  );
  assert.ok(!packagedArgs.includes('--join-url'), 'packaged build must never emit loopback --join-url');
  assert.ok(!packagedArgs.includes('--server'), 'packaged build must never emit loopback --server');
  assert.ok(!packagedArgs.includes('--map-server'), 'packaged build must never emit loopback --map-server');

  const packagedProdArgs = buildGameArgs(
    {
      joinUrl: 'https://play.playants.org',
      room: 'room-1',
      mapServer: 'https://play.playants.org',
    },
    BASE_SETTINGS,
    { allowLoopback: false }
  );
  assert.equal(packagedProdArgs[packagedProdArgs.indexOf('--join-url') + 1], 'wss://play.playants.org/ws');
  assert.equal(packagedProdArgs[packagedProdArgs.indexOf('--map-server') + 1], 'https://play.playants.org');

  // Unpackaged dev mode solo/menu launch passes --server ws://127.0.0.1:8080/ws (no --join-url)
  const devSoloArgs = buildGameArgs(
    {
      map: 'TINY.LVL',
      server: 'http://127.0.0.1:8080',
      mapServer: 'http://127.0.0.1:8080',
    },
    BASE_SETTINGS,
    { allowLoopback: true }
  );
  assert.equal(devSoloArgs[devSoloArgs.indexOf('--server') + 1], 'ws://127.0.0.1:8080/ws');
  assert.equal(devSoloArgs[devSoloArgs.indexOf('--map-server') + 1], 'http://127.0.0.1:8080');
  assert.ok(!devSoloArgs.includes('--join-url'));
});

test('main.js wires resolveServerPolicy, IS_PACKAGED hard-block, and dev-mode menu/solo --server forwarding', () => {
  const mainJs = fs.readFileSync(path.join(__dirname, '..', 'main.js'), 'utf8');
  assert.ok(mainJs.includes("require('./src/server_policy')"), 'main.js imports server_policy');
  assert.ok(mainJs.includes('const IS_PACKAGED = Boolean(app && app.isPackaged)'), 'main.js derives IS_PACKAGED');
  assert.ok(mainJs.includes('resolveServerPolicy({'), 'main.js resolves server policy');
  assert.ok(mainJs.includes('Local server connections are disabled in packaged builds.'), 'main.js rejects loopback launchGame opts when packaged');
  assert.ok(mainJs.includes('allowLoopback: SERVER_POLICY.allowLoopback'), 'main.js passes policy allowLoopback into buildGameArgs');
  assert.ok(mainJs.includes('IS_DEV_SERVER && !isReplayLaunch && !isOnlineLaunch && !opts.server'), 'main.js passes local dev --server on unpackaged solo/menu launches');
});
