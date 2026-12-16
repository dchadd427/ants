'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

function loadWebPlatform(fetchImpl) {
  let navigatedUrl = '';
  const storageMap = new Map();
  const sandbox = {
    console,
    URL,
    URLSearchParams,
    setTimeout,
    clearTimeout,
    AbortController,
    location: {
      protocol: 'https:',
      origin: 'https://play.playants.org',
      hostname: 'play.playants.org',
      href: 'https://play.playants.org/',
    },
    navigator: { userAgent: 'Mozilla/5.0' },
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 1,
    document: { querySelector: () => null },
    localStorage: {
      getItem: (k) => (storageMap.has(k) ? storageMap.get(k) : null),
      setItem: (k, v) => { storageMap.set(k, String(v)); },
      removeItem: (k) => { storageMap.delete(k); },
    },
    sessionStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    fetch: fetchImpl,
  };
  Object.defineProperty(sandbox.location, 'href', {
    get: () => navigatedUrl || 'https://play.playants.org/',
    set: (v) => { navigatedUrl = String(v); },
    enumerable: true,
    configurable: true,
  });
  sandbox.window = sandbox;
  sandbox.globalThis = sandbox;
  const src = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');
  vm.runInNewContext(src, sandbox);
  return { platform: sandbox.AntsPlatform, storageMap };
}

function jsonResp(status, body) {
  return {
    ok: status >= 200 && status < 300,
    status,
    json: async () => body,
    text: async () => JSON.stringify(body),
  };
}

test('Issue #34: normalizeShardWsPath validates single-segment lowercase shard WS paths strictly', () => {
  const { platform } = loadWebPlatform(async () => jsonResp(404, {}));
  assert.equal(platform.normalizeShardWsPath('/ws'), '/ws');
  assert.equal(platform.normalizeShardWsPath('/ws/s1'), '/ws/s1');
  assert.equal(platform.normalizeShardWsPath('/ws/eu_west-2'), '/ws/eu_west-2');
  assert.equal(platform.normalizeShardWsPath('/ws/S1'), '/ws');
  assert.equal(platform.normalizeShardWsPath('/ws/a/b'), '/ws');
  assert.equal(platform.normalizeShardWsPath('/ws/../hub/ws'), '/ws');
  assert.equal(platform.normalizeShardWsPath('https://evil.test/ws/s1'), '/ws');
  assert.equal(platform.normalizeShardWsPath(''), '/ws');
});

test('Issue #34: assignShard routes to least-loaded ready shard, surfaces draining 503, and falls back to /ws on 404', async () => {
  let mode = 'multi';
  const { platform } = loadWebPlatform(async (url) => {
    assert.equal(url, 'https://play.playants.org/hub/shards/assign');
    if (mode === 'multi') return jsonResp(200, { shard: 's2', ws_path: '/ws/s2', matches: 0, players: 0 });
    if (mode === 'draining') return jsonResp(503, { error: 'no_ready_shard' });
    return jsonResp(404, { error: 'not_found' });
  });

  const assigned = await platform.assignShard();
  assert.equal(assigned.ok, true);
  assert.equal(assigned.shard, 's2');
  assert.equal(assigned.wsPath, '/ws/s2');
  assert.equal(assigned.noReadyShard, false);

  mode = 'draining';
  const drained = await platform.assignShard();
  assert.equal(drained.ok, false);
  assert.equal(drained.noReadyShard, true);
  assert.match(drained.error, /draining/i);

  mode = 'legacy';
  const legacy = await platform.assignShard();
  assert.equal(legacy.ok, true);
  assert.equal(legacy.wsPath, '/ws');
  assert.equal(legacy.singleShard, true);
});

test('Issue #34: fetchHubState uses /hub/shards/* in multi-shard mode and falls back cleanly on single-shard 503 shards_off', async () => {
  const seenMulti = [];
  const { platform: multiPlat } = loadWebPlatform(async (url) => {
    seenMulti.push(url);
    if (url.endsWith('/hub/shards/lobbies')) {
      return jsonResp(200, { format: 1, count: 1, lobbies: [{ code: 'room-1', shard: 's2', ws_path: '/ws/s2' }] });
    }
    if (url.endsWith('/hub/shards/live')) {
      return jsonResp(200, { count: 1, live: [{ id: 's1/TREASURE-20261215-010203Z', live_path: '/hub/shards/live/s1/TREASURE-20261215-010203Z' }] });
    }
    if (url.endsWith('/hub/shards/stats')) {
      return jsonResp(200, { online: 42, local: 7, ready_shards: 2 });
    }
    return jsonResp(404, {});
  });
  const stMulti = await multiPlat.fetchHubState();
  assert.equal(stMulti.online, true);
  assert.equal(stMulti.lobbies.length, 1);
  assert.equal(stMulti.lobbies[0].ws_path, '/ws/s2');
  assert.equal(stMulti.live[0].id, 's1/TREASURE-20261215-010203Z');
  assert.equal(stMulti.stats.online, 42);

  const seenSingle = [];
  const { platform: singlePlat } = loadWebPlatform(async (url) => {
    seenSingle.push(url);
    if (url.includes('/hub/shards/')) return jsonResp(503, { error: 'shards_off' });
    if (url.endsWith('/lobbies')) return jsonResp(200, { format: 1, count: 1, lobbies: [{ code: 'room-1' }] });
    if (url.endsWith('/live')) return jsonResp(200, { count: 0, live: [] });
    if (url.endsWith('/stats')) return jsonResp(200, { online: 10 });
    return jsonResp(404, {});
  });
  const stSingle = await singlePlat.fetchHubState();
  assert.equal(stSingle.online, true);
  assert.equal(stSingle.lobbies.length, 1);
  assert.equal(stSingle.stats.online, 10);
  assert.ok(seenSingle.some((u) => u.endsWith('/lobbies')));
});

test('Issue #34: Web launchGame propagates wsPath in ?join=/ws/<shard> and rejoin key server URL', async () => {
  const { platform, storageMap } = loadWebPlatform(async () => jsonResp(404, {}));
  const res = await platform.launchGame({
    joinUrl: 'https://play.playants.org/ws/s2',
    wsPath: '/ws/s2',
    room: 'room-1',
    seat: 0,
    seatKey: '11223344556677889900aabbccddeeff',
    userInitiated: true,
  });
  assert.equal(res.ok, true);
  const u = new URL(res.url);
  assert.equal(u.searchParams.get('join'), '/ws/s2');
  const saved = JSON.parse(storageMap.get('ants.rejoin.room-1.0'));
  assert.equal(saved.s, 'wss://play.playants.org/ws/s2');
});

test('Issue #34: web/replay_page.js parses shard-prefixed live IDs and builds /hub/shards/live/<shard>/<id> URLs', () => {
  const sandbox = { window: {}, URLSearchParams };
  sandbox.window = sandbox;
  const src = fs.readFileSync(path.join(REPO_ROOT, 'web', 'replay_page.js'), 'utf8');
  vm.runInNewContext(src, sandbox);
  const R = sandbox.AntsReplay;

  assert.equal(R.liveIdOf('?live=TREASURE-20261215-010203Z'), 'TREASURE-20261215-010203Z');
  assert.equal(R.liveUrlOf('TREASURE-20261215-010203Z'), '/live/TREASURE-20261215-010203Z');
  assert.equal(R.liveIdOf('?live=s2/TREASURE-20261215-010203Z'), 's2/TREASURE-20261215-010203Z');
  assert.equal(R.liveUrlOf('s2/TREASURE-20261215-010203Z'), '/hub/shards/live/s2/TREASURE-20261215-010203Z');
  assert.equal(R.liveMap('s2/TREASURE-20261215-010203Z'), 'TREASURE');
  assert.equal(typeof R.startedOf('s2/TREASURE-20261215-010203Z'), 'number');
  assert.equal(R.liveIdOf('?live=../etc/TREASURE-20261215-010203Z'), null);
  assert.equal(R.liveIdOf('?live=S2/TREASURE-20261215-010203Z'), null);
});
