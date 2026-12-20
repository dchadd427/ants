'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const vm = require('node:vm');

const {
  parseRejoinFileText,
  serializeRejoinEntries,
  readRejoinFile,
  putRejoinFileEntry,
  removeRejoinFileEntry,
  normalizeRejoinServerUrl,
  serversMatch,
  REJOIN_MAX_AGE_MS,
  REJOIN_MAX_ENTRIES,
} = require('../src/rejoin_store');

const ROOT = path.resolve(__dirname, '..');
const BRIDGE_SRC = fs.readFileSync(path.join(ROOT, 'renderer', 'platform_bridge.js'), 'utf8');
const INDEX_HTML = fs.readFileSync(path.join(ROOT, 'renderer', 'index.html'), 'utf8');
const STYLES_CSS = fs.readFileSync(path.join(ROOT, 'renderer', 'styles.css'), 'utf8');
const APP_JS = fs.readFileSync(path.join(ROOT, 'renderer', 'app.js'), 'utf8');
const PRELOAD_JS = fs.readFileSync(path.join(ROOT, 'preload.js'), 'utf8');

const KEY_1 = '11223344556677889900aabbccddeeff';
const KEY_2 = 'ffeeddccbbaa00998877665544332211';

function createMemoryStorage(initial = {}) {
  const map = new Map(Object.entries(initial));
  return {
    get length() {
      return map.size;
    },
    key(i) {
      return Array.from(map.keys())[i] || null;
    },
    getItem(k) {
      return map.has(k) ? map.get(k) : null;
    },
    setItem(k, v) {
      map.set(String(k), String(v));
    },
    removeItem(k) {
      map.delete(String(k));
    },
    dump() {
      return Object.fromEntries(map.entries());
    },
  };
}

function loadWebBridge({ fetchImpl, localStorageInit = {}, origin = 'https://play.playants.org' }) {
  const localStorage = createMemoryStorage(localStorageInit);
  const sessionStorage = createMemoryStorage();
  const navigations = [];
  const locationObj = {
    origin,
    protocol: 'https:',
    host: 'play.playants.org',
    hostname: 'play.playants.org',
    href: `${origin}/`,
    pathname: '/',
    search: '',
    hash: '',
    assign(u) {
      navigations.push(String(u));
      this.href = String(u);
    },
  };
  Object.defineProperty(locationObj, 'href', {
    get() {
      return navigations.length ? navigations[navigations.length - 1] : `${origin}/`;
    },
    set(v) {
      navigations.push(String(v));
    },
    configurable: true,
    enumerable: true,
  });

  const sandbox = {
    console,
    URL,
    URLSearchParams,
    AbortController,
    setTimeout,
    clearTimeout,
    Date,
    Math,
    JSON,
    Promise,
    Map,
    Set,
    Array,
    Object,
    String,
    Number,
    Boolean,
    RegExp,
    Error,
    fetch: fetchImpl,
    localStorage,
    sessionStorage,
    location: locationObj,
    navigator: { userAgent: 'Mozilla/5.0' },
    screen: { width: 1920, height: 1080 },
    innerWidth: 1280,
    innerHeight: 720,
    devicePixelRatio: 1,
    addEventListener() {},
    removeEventListener() {},
  };
  sandbox.window = sandbox;
  sandbox.self = sandbox;
  sandbox.globalThis = sandbox;

  vm.runInNewContext(BRIDGE_SRC, sandbox, { filename: 'platform_bridge.js' });
  return {
    platform: sandbox.AntsPlatform,
    localStorage,
    sessionStorage,
    navigations,
  };
}

test('rejoin_store TSV parse/serialize, expiry, cap, and conditional removal', () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-rejoin-test-'));
  const filePath = path.join(tmpDir, 'rejoin.txt');
  try {
    const now = 1_700_000_000_000;
    putRejoinFileEntry(
      filePath,
      { server: 'wss://play.playants.org/ws', room: 'L05', seat: 2, key: KEY_1, writtenMs: now },
      now
    );
    const loaded = readRejoinFile(filePath, now + 5000);
    assert.equal(loaded.length, 1);
    assert.equal(loaded[0].room, 'L05');
    assert.equal(loaded[0].seat, 2);
    assert.equal(loaded[0].key, KEY_1);

    // Wrong key does not remove
    assert.equal(removeRejoinFileEntry(filePath, { room: 'L05', key: KEY_2 }, now + 6000), false);
    assert.equal(readRejoinFile(filePath, now + 6000).length, 1);

    // Matching key removes
    assert.equal(removeRejoinFileEntry(filePath, { room: 'L05', key: KEY_1 }, now + 7000), true);
    assert.equal(readRejoinFile(filePath, now + 7000).length, 0);

    // Expiry (> 3h) and cap (8 entries)
    for (let i = 0; i < REJOIN_MAX_ENTRIES + 3; i++) {
      const hex = String(i + 1).padStart(32, 'a');
      putRejoinFileEntry(
        filePath,
        { server: 'wss://play.playants.org/ws', room: `L${String(i + 1).padStart(2, '0')}`, seat: i % 4, key: hex, writtenMs: now + i * 1000 },
        now + i * 1000
      );
    }
    const capped = readRejoinFile(filePath, now + 60_000);
    assert.equal(capped.length, REJOIN_MAX_ENTRIES);
    // Expired entries are ignored
    assert.equal(readRejoinFile(filePath, now + REJOIN_MAX_AGE_MS + 100_000).length, 0);

    // Raw TSV round-trip
    const text = serializeRejoinEntries(capped);
    const reparsed = parseRejoinFileText(text, now + 60_000);
    assert.equal(reparsed.length, REJOIN_MAX_ENTRIES);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('rejoin_store normalizes and matches equivalent server URLs', () => {
  assert.equal(normalizeRejoinServerUrl('https://play.playants.org'), 'wss://play.playants.org/ws');
  assert.equal(normalizeRejoinServerUrl('wss://play.playants.org:443/ws'), 'wss://play.playants.org/ws');
  assert.equal(serversMatch('wss://play.playants.org/ws', 'https://play.playants.org'), true);
  assert.equal(serversMatch('/ws', 'https://play.playants.org'), true);
  assert.equal(serversMatch('wss://other.example/ws', 'https://play.playants.org'), false);
});

test('web bridge verifies local rejoin key, hides seatKey from offer, and navigates cleanly', async () => {
  const calls = [];
  const fetchImpl = async (url, init = {}) => {
    calls.push({ url: String(url), method: init.method || 'GET', body: init.body });
    if (String(url).endsWith('/rejoin-check')) {
      return {
        ok: true,
        status: 200,
        async json() {
          return { rejoinable: true, seat: 1, map: 'TREASURE.LVL', mode: 'score', in_game: true };
        },
      };
    }
    return { ok: false, status: 404, async json() { return {}; } };
  };

  const { platform, navigations } = loadWebBridge({
    fetchImpl,
    localStorageInit: {
      'ants.rejoin.L03.1': JSON.stringify({ k: KEY_1, s: 'wss://play.playants.org/ws', t: Date.now() }),
    },
  });

  const res = await platform.checkActiveMatch({ authed: false });
  assert.equal(res.ok, true);
  assert.ok(res.match);
  assert.equal(res.match.room, 'L03');
  assert.equal(res.match.seat, 1);
  assert.equal(res.match.map, 'TREASURE.LVL');
  assert.equal(res.match.source, 'local');
  // Security invariant: seatKey MUST NOT be returned to the renderer/DOM layer
  assert.equal('key' in res.match, false);
  assert.equal('seatKey' in res.match, false);
  assert.equal('seat_key' in res.match, false);
  assert.equal(JSON.stringify(res).includes(KEY_1), false);

  const launch = await platform.rejoinActiveMatch({ room: 'L03', seat: 1, name: 'Scout' });
  assert.equal(launch.ok, true);
  assert.equal(navigations.length, 1);
  assert.match(navigations[0], /\/play\?/);
  assert.match(navigations[0], /room=L03/);
  assert.match(navigations[0], /seat=1/);
  // Seat key MUST NEVER appear in URL query params
  assert.equal(navigations[0].includes(KEY_1), false);
});

test('web bridge silently prunes stale local & account keys on authoritative rejoinable:false, but keeps them on 503', async () => {
  const deletedBodies = [];
  let mode = '503';
  const fetchImpl = async (url, init = {}) => {
    const u = String(url);
    const method = (init.method || 'GET').toUpperCase();
    if (u.endsWith('/hub/active-match') && method === 'GET') {
      return {
        ok: true,
        status: 200,
        async json() {
          return {
            match: {
              room: 'L09',
              seat: 0,
              seat_key: KEY_2,
              server: 'wss://play.playants.org/ws',
              map: 'ISLANDS.LVL',
              updated: Math.floor(Date.now() / 1000),
            },
          };
        },
      };
    }
    if (u.endsWith('/hub/active-match') && method === 'DELETE') {
      deletedBodies.push(init.body ? JSON.parse(init.body) : {});
      return { ok: true, status: 200, async json() { return { ok: true }; } };
    }
    if (u.endsWith('/rejoin-check')) {
      if (mode === '503') {
        return { ok: false, status: 503, async json() { return {}; } };
      }
      return { ok: true, status: 200, async json() { return { rejoinable: false }; } };
    }
    return { ok: false, status: 404, async json() { return {}; } };
  };

  const { platform, localStorage } = loadWebBridge({
    fetchImpl,
    localStorageInit: {
      'ants.rejoin.L09.0': JSON.stringify({ k: KEY_2, s: 'wss://play.playants.org/ws', t: Date.now() }),
    },
  });

  // 1. Transient 503: must NOT prune localStorage or call DELETE
  const r503 = await platform.checkActiveMatch({ authed: true });
  assert.equal(r503.match, null);
  assert.ok(localStorage.getItem('ants.rejoin.L09.0'));
  assert.equal(deletedBodies.length, 0);

  // 2. Authoritative rejoinable: false -> prunes localStorage AND calls DELETE /hub/active-match
  mode = 'false';
  const rFalse = await platform.checkActiveMatch({ authed: true });
  assert.equal(rFalse.match, null);
  assert.equal(localStorage.getItem('ants.rejoin.L09.0'), null);
  assert.equal(deletedBodies.length, 1);
  assert.deepEqual(deletedBodies[0], { room: 'L09', seat_key: KEY_2 });
});

test('web bridge cross-device account rejoin stages localStorage key on Device 2 before launching /play', async () => {
  const fetchImpl = async (url, init = {}) => {
    const u = String(url);
    if (u.endsWith('/hub/active-match')) {
      return {
        ok: true,
        status: 200,
        async json() {
          return {
            match: {
              room: 'L14',
              seat: 3,
              seat_key: KEY_2,
              server: 'wss://play.playants.org/ws',
              map: 'RING.LVL',
              updated: Math.floor(Date.now() / 1000),
            },
          };
        },
      };
    }
    if (u.endsWith('/rejoin-check')) {
      const body = JSON.parse(init.body);
      assert.equal(body.room, 'L14');
      assert.equal(body.key, KEY_2);
      return {
        ok: true,
        status: 200,
        async json() {
          return { rejoinable: true, seat: 3, map: 'RING.LVL', mode: '187', in_game: true };
        },
      };
    }
    return { ok: false, status: 404, async json() { return {}; } };
  };

  // Device 2 starts with completely empty localStorage
  const { platform, localStorage, navigations } = loadWebBridge({ fetchImpl, localStorageInit: {} });

  const check = await platform.checkActiveMatch({ authed: true });
  assert.equal(check.ok, true);
  assert.ok(check.match);
  assert.equal(check.match.source, 'account');
  assert.equal(check.match.room, 'L14');
  assert.equal(check.match.seat, 3);
  assert.equal(JSON.stringify(check).includes(KEY_2), false);

  const launch = await platform.rejoinActiveMatch({ room: 'L14', seat: 3, name: 'Device2User' });
  assert.equal(launch.ok, true);
  // Device 2 localStorage now has the staged key for /play WASM client
  const stagedRaw = localStorage.getItem('ants.rejoin.L14.3');
  assert.ok(stagedRaw);
  const staged = JSON.parse(stagedRaw);
  assert.equal(staged.k, KEY_2);
  assert.equal(navigations.length, 1);
  assert.equal(navigations[0].includes(KEY_2), false);
});

test('Home Lobby rejoin banner markup, CSS accessibility, and preload IPC exposure', () => {
  assert.match(INDEX_HTML, /id="rejoinMatchBar"[^>]*role="status"[^>]*aria-live="polite"/);
  assert.match(INDEX_HTML, /id="btnRejoinMatch"[^>]*type="button"/);
  assert.match(INDEX_HTML, /id="btnDismissRejoinMatch"[^>]*type="button"/);
  assert.match(STYLES_CSS, /\.rejoin-match-btn:focus-visible/);
  assert.match(STYLES_CSS, /prefers-reduced-motion:\s*reduce[\s\S]*?\.rejoin-match-dot/);
  assert.match(APP_JS, /platform\.checkActiveMatch/);
  assert.match(APP_JS, /platform\.saveActiveMatch/);
  assert.match(APP_JS, /platform\.rejoinActiveMatch/);
  assert.match(PRELOAD_JS, /rejoin:checkActiveMatch/);
  assert.match(PRELOAD_JS, /rejoin:saveActiveMatch/);
  assert.match(PRELOAD_JS, /rejoin:clearActiveMatch/);
  assert.match(PRELOAD_JS, /rejoin:launchActiveMatch/);
});

test('Issue #476: multi-shard /ws/<shard> entries match server origin, preserve wsPath & lobby/starting flags, and support Return to Room / Leave Room', async () => {
  assert.equal(serversMatch('wss://play.playants.org/ws/s2', 'https://play.playants.org'), true);
  assert.equal(serversMatch('wss://other.example/ws/s2', 'https://play.playants.org'), false);

  let mode = 'starting';
  const fetchImpl = async (url) => {
    if (String(url).endsWith('/rejoin-check')) {
      if (mode === 'starting') {
        return {
          ok: true,
          status: 200,
          async json() {
            return { rejoinable: true, starting: true, seat: 1, map: 'TREASURE.LVL', mode: 'score', in_game: false };
          },
        };
      }
      return {
        ok: true,
        status: 200,
        async json() {
          return { rejoinable: true, lobby: true, seat: 1, map: 'TREASURE.LVL', mode: 'score', in_game: false };
        },
      };
    }
    if (String(url).endsWith('/hub/active-match')) {
      return { ok: true, status: 200, async json() { return { ok: true }; } };
    }
    return { ok: false, status: 404, async json() { return {}; } };
  };

  const { platform, localStorage, navigations } = loadWebBridge({
    fetchImpl,
    localStorageInit: {
      'ants.rejoin.room-1.1': JSON.stringify({ k: KEY_1, s: 'wss://play.playants.org/ws/s2', t: Date.now() }),
    },
  });

  const startingRes = await platform.checkActiveMatch({ authed: false });
  assert.equal(startingRes.ok, true);
  assert.ok(startingRes.match);
  assert.equal(startingRes.match.room, 'room-1');
  assert.equal(startingRes.match.wsPath, '/ws/s2');
  assert.equal(startingRes.match.starting, true);
  assert.equal(startingRes.match.lobby, false);
  assert.equal(JSON.stringify(startingRes).includes(KEY_1), false, 'seatKey stays hidden from checkActiveMatch result');

  // Rejoining starting match preserves shard wsPath (/ws/s2) and launchsync=1
  const launch = await platform.rejoinActiveMatch({ room: 'room-1', seat: 1, name: 'Guest 651643' });
  assert.equal(launch.ok, true);
  assert.equal(navigations.length, 1);
  assert.match(navigations[0], /join=%2Fws%2Fs2/);
  assert.match(navigations[0], /launchsync=1/);

  // Held waiting lobby seat (lobby: true) exposes takeLobbyReturnKey & forgetRejoinOffer cleanly
  mode = 'lobby';
  const lobbyRes = await platform.checkActiveMatch({ authed: false });
  assert.equal(lobbyRes.ok, true);
  assert.equal(lobbyRes.match.lobby, true);
  const taken = platform.takeLobbyReturnKey('room-1');
  assert.equal(taken.ok, true);
  assert.equal(taken.seatKey, KEY_1);
  assert.equal(taken.wsPath, '/ws/s2');

  const forgotten = platform.forgetRejoinOffer('room-1');
  assert.equal(forgotten.ok, true);
  assert.equal(localStorage.getItem('ants.rejoin.room-1.1'), null);
});
