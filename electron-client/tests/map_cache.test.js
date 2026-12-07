'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const zlib = require('node:zlib');
const { WebSocket } = require('ws');

const {
  REPLAY_MAGIC,
  validMapName,
  percentEncodeMapName,
  hash64Hex,
  headOfReplay,
  extractReplayMapInfo,
  ensureMapAvailable,
} = require('../src/map_cache');
const {
  hasLocalWebDist,
  serveWebDistRequest,
  resolveLocalMapFile,
  serveLocalMapFileRequest,
  sanitizeRoomColors,
  createDevHub,
} = require('../scripts/dev_stack');

function encodeVarint(n) {
  const bytes = [];
  let v = n >>> 0;
  while (v >= 0x80) {
    bytes.push((v & 0x7f) | 0x80);
    v >>>= 7;
  }
  bytes.push(v);
  return bytes;
}

function buildSyntheticReplay(mapName, hashHex) {
  const payload = [0x01, 0x00, 0x00, 0x00]; // u16 format + u16 rules
  const nameBytes = Array.from(Buffer.from(mapName, 'ascii'));
  payload.push(...encodeVarint(3), ...encodeVarint(nameBytes.length), ...nameBytes);

  if (hashHex && /^[0-9a-f]{16}$/i.test(hashHex)) {
    const hashBytes = [];
    for (let k = 7; k >= 0; k--) {
      hashBytes.push(parseInt(hashHex.slice(k * 2, k * 2 + 2), 16));
    }
    payload.push(...encodeVarint(4), ...encodeVarint(8), ...hashBytes);
  }

  const out = Buffer.alloc(16 + payload.length + 4);
  Buffer.from(REPLAY_MAGIC).copy(out, 0);
  out.write('HEAD', 8, 'ascii');
  out.writeUInt32LE(payload.length, 12);
  Buffer.from(payload).copy(out, 16);
  out.writeUInt32LE(0, 16 + payload.length); // CRC placeholder
  return out;
}

test('validMapName and percentEncodeMapName enforce strict protocol map rules', () => {
  assert.equal(validMapName('TREASURE.LVL'), true);
  assert.equal(validMapName('My Community Map.lvl'), true);
  assert.equal(validMapName('a.lvl'), true);
  assert.equal(validMapName('.lvl'), false);
  assert.equal(validMapName('.hidden.lvl'), false);
  assert.equal(validMapName('../escape.lvl'), false);
  assert.equal(validMapName('sub/map.lvl'), false);
  assert.equal(validMapName('sub\\map.lvl'), false);
  assert.equal(validMapName('bad:name.lvl'), false);
  assert.equal(validMapName('not_a_map.txt'), false);
  assert.equal(validMapName('a'.repeat(61) + '.lvl'), false); // 65 chars > 64

  // Windows reserved device names & leading/trailing whitespace
  for (const bad of [
    'CON.lvl',
    'con.LVL',
    'PRN.lvl',
    'AUX.lvl',
    'NUL.lvl',
    'COM1.lvl',
    'COM9.LVL',
    'LPT1.lvl',
    'LPT9.lvl',
    'CON .lvl',
    'NUL.extra.lvl',
    ' leading.lvl',
    'trailing.lvl ',
    '   .lvl',
  ]) {
    assert.equal(validMapName(bad), false, `expected validMapName("${bad}") to be false`);
  }
  // Existing valid community map names with internal spaces remain accepted
  assert.equal(validMapName('Lero .lvl'), true);

  // headOfReplay rejects overlong map name field (>64 bytes)
  const overlongRep = buildSyntheticReplay('a'.repeat(65) + '.lvl', '');
  assert.equal(headOfReplay(overlongRep), null);

  assert.equal(percentEncodeMapName('Ant Arena #1.lvl'), 'Ant%20Arena%20%231.lvl');
  assert.equal(percentEncodeMapName('TREASURE.LVL'), 'TREASURE.LVL');
});

test('headOfReplay and extractReplayMapInfo extract map name and FNV-1a 64 hash from .antsrep HEAD chunk', () => {
  const sampleMapBytes = Buffer.from('FAKE_LVL_MAP_BYTES_V9_TEST', 'utf8');
  const expectedHash = hash64Hex(sampleMapBytes);
  assert.match(expectedHash, /^[0-9a-f]{16}$/);

  const repBuf = buildSyntheticReplay('Sand Castle.lvl', expectedHash);
  const head = headOfReplay(repBuf);
  assert.ok(head);
  assert.equal(head.name, 'Sand Castle.lvl');
  assert.equal(head.hash, expectedHash);

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-rep-test-'));
  try {
    const repFile = path.join(tmpDir, 'sample.antsrep');
    fs.writeFileSync(repFile, repBuf);
    const info = extractReplayMapInfo(repFile);
    assert.deepEqual(info, { name: 'Sand Castle.lvl', hash: expectedHash });

    const traversalRep = buildSyntheticReplay('../evil.lvl', expectedHash);
    assert.equal(extractReplayMapInfo(traversalRep), null);
    assert.equal(extractReplayMapInfo(Buffer.from('not a replay')), null);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('ensureMapAvailable checks local dirs first, downloads missing maps atomically into cache, and verifies hash/errors', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-map-cache-test-'));
  const localDir = path.join(tmpDir, 'local');
  const cacheDir = path.join(tmpDir, 'cache');
  fs.mkdirSync(localDir, { recursive: true });
  fs.mkdirSync(cacheDir, { recursive: true });

  const localBytes = Buffer.from('LOCAL_MAP_PAYLOAD');
  fs.writeFileSync(path.join(localDir, 'TREASURE.LVL'), localBytes);

  const remoteBytes = Buffer.from('REMOTE_COMMUNITY_MAP_PAYLOAD_1234567890');
  const remoteHash = hash64Hex(remoteBytes);
  let requestCount = 0;

  const server = http.createServer((req, res) => {
    requestCount++;
    if (req.url === '/maps/files/Canyon%20Clash.lvl') {
      res.writeHead(200, {
        'Content-Type': 'application/octet-stream',
        'Content-Length': remoteBytes.length,
      });
      res.end(remoteBytes);
      return;
    }
    if (req.url === '/maps/files/HtmlTrap.lvl') {
      res.writeHead(200, { 'Content-Type': 'text/html; charset=utf-8' });
      res.end('<html>not a map</html>');
      return;
    }
    res.writeHead(404, { 'Content-Type': 'text/plain' });
    res.end('Not found');
  });

  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;
  const baseUrl = `http://127.0.0.1:${port}`;

  try {
    // 1. Local case-insensitive hit without hitting network
    const localRes = await ensureMapAvailable('treasure.lvl', baseUrl, {
      searchDirs: [localDir],
      cacheDir,
    });
    assert.equal(localRes.ok, true);
    assert.equal(localRes.downloaded, false);
    assert.equal(localRes.source, 'local');
    assert.equal(requestCount, 0);

    // 2. Missing map downloaded atomically into cacheDir with hash verification
    const dlRes = await ensureMapAvailable('Canyon Clash.lvl', baseUrl, {
      searchDirs: [localDir],
      cacheDir,
      expectedHash: remoteHash,
    });
    assert.equal(dlRes.ok, true);
    assert.equal(dlRes.downloaded, true);
    assert.equal(dlRes.source, 'downloaded');
    assert.equal(dlRes.path, path.join(cacheDir, 'Canyon Clash.lvl'));
    assert.deepEqual(fs.readFileSync(dlRes.path), remoteBytes);
    assert.equal(requestCount, 1);

    // 3. Subsequent request served directly from cacheDir (0 extra network hits)
    const cachedRes = await ensureMapAvailable('Canyon Clash.lvl', baseUrl, {
      searchDirs: [localDir],
      cacheDir,
      expectedHash: remoteHash,
    });
    assert.equal(cachedRes.ok, true);
    assert.equal(cachedRes.downloaded, false);
    assert.equal(cachedRes.source, 'cache');
    assert.equal(requestCount, 1);

    // 4. Reject hash mismatch, HTML response, 404, and traversal name
    const mismatchRes = await ensureMapAvailable('Canyon Clash.lvl', baseUrl, {
      searchDirs: [],
      cacheDir: path.join(tmpDir, 'cache2'),
      expectedHash: 'deadbeefdeadbeef',
      tries: 1,
    });
    assert.equal(mismatchRes.ok, false);
    assert.equal(mismatchRes.source, 'hash-mismatch');

    const htmlRes = await ensureMapAvailable('HtmlTrap.lvl', baseUrl, {
      searchDirs: [],
      cacheDir,
      tries: 1,
    });
    assert.equal(htmlRes.ok, false);

    const missingRes = await ensureMapAvailable('NoSuchMap.lvl', baseUrl, {
      searchDirs: [],
      cacheDir,
      tries: 1,
    });
    assert.equal(missingRes.ok, false);
    assert.equal(missingRes.status, 404);

    const traversalRes = await ensureMapAvailable('../secret.lvl', baseUrl, {
      searchDirs: [localDir],
      cacheDir,
    });
    assert.equal(traversalRes.ok, false);
    assert.equal(traversalRes.source, 'invalid');

    // 5. Rejects HTTP 30x redirects (redirect: 'error')
    let sawRedirectError = false;
    const redirectRes = await ensureMapAvailable('RedirectTrap.lvl', baseUrl, {
      searchDirs: [],
      cacheDir,
      tries: 1,
      fetchImpl: async (_url, init) => {
        sawRedirectError = Boolean(init && init.redirect === 'error');
        throw new TypeError('redirect blocked');
      },
    });
    assert.equal(sawRedirectError, true, 'downloadMapBytes must set redirect: error');
    assert.equal(redirectRes.ok, false);
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('dev_stack.js /maps/files/ resolves Community-Maps then Original-Ants/Maps, rejects traversal, and falls through on miss', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-devstack-maps-'));
  const communityDir = path.join(tmpDir, 'Community-Maps');
  const officialDir = path.join(tmpDir, 'Original-Ants', 'Maps');
  fs.mkdirSync(communityDir, { recursive: true });
  fs.mkdirSync(officialDir, { recursive: true });

  const commBytes = Buffer.from('COMMUNITY_MAP_DATA');
  const offBytes = Buffer.from('OFFICIAL_MAP_DATA');
  fs.writeFileSync(path.join(communityDir, 'Picnic Park.lvl'), commBytes);
  fs.writeFileSync(path.join(officialDir, 'TREASURE.LVL'), offBytes);

  const server = http.createServer((req, res) => {
    const raw = (req.url || '').slice('/maps/files/'.length);
    const handled = serveLocalMapFileRequest(req, res, raw, communityDir, officialDir);
    if (!handled) {
      res.writeHead(299, { 'Content-Type': 'text/plain' });
      res.end('UPSTREAM_FALLTHROUGH');
    }
  });

  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;

  try {
    // Exact & case-insensitive Community-Maps hit
    const r1 = await fetch(`http://127.0.0.1:${port}/maps/files/Picnic%20Park.lvl`);
    assert.equal(r1.status, 200);
    assert.equal(r1.headers.get('content-type'), 'application/octet-stream');
    assert.deepEqual(Buffer.from(await r1.arrayBuffer()), commBytes);

    const r1ci = await fetch(`http://127.0.0.1:${port}/maps/files/picnic%20park.lvl`);
    assert.equal(r1ci.status, 200);
    assert.deepEqual(Buffer.from(await r1ci.arrayBuffer()), commBytes);

    // Fallback to Original-Ants/Maps
    const r2 = await fetch(`http://127.0.0.1:${port}/maps/files/treasure.lvl`);
    assert.equal(r2.status, 200);
    assert.deepEqual(Buffer.from(await r2.arrayBuffer()), offBytes);

    // Valid name missing locally -> returns handled=false so dev_stack proxies to ants_server
    assert.equal(resolveLocalMapFile('ServerApproved.lvl', communityDir, officialDir).status, 'miss');
    const rMiss = await fetch(`http://127.0.0.1:${port}/maps/files/ServerApproved.lvl`);
    assert.equal(rMiss.status, 299);
    assert.equal(await rMiss.text(), 'UPSTREAM_FALLTHROUGH');

    // Traversal & malformed names rejected with 404 (never falls through)
    for (const bad of ['..%2Fsecret.lvl', 'sub%2Fmap.lvl', '%E0%A4%A.lvl', 'not_a_lvl.txt', '.dot.lvl']) {
      assert.equal(resolveLocalMapFile(bad, communityDir, officialDir).status, 'invalid', `expected invalid for ${bad}`);
      const rBad = await fetch(`http://127.0.0.1:${port}/maps/files/${bad}`);
      assert.equal(rBad.status, 404, `expected HTTP 404 for ${bad}`);
    }
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('dev_stack.js /hub/ws sanitizes and room-scopes room_colors and room_colors_sync without leaking to outsiders', async () => {
  assert.deepEqual(
    sanitizeRoomColors(['#9B59B6', 'invalid', '#06b6d4', 'rgb(0,0,0)']),
    ['#9b59b6', '', '#06b6d4', '']
  );
  assert.equal(sanitizeRoomColors('not-an-array'), null);

  const hub = createDevHub();
  const server = http.createServer((_req, res) => {
    res.writeHead(404);
    res.end();
  });
  server.on('upgrade', (req, socket, head) => {
    hub.handleUpgrade(req, socket, head);
  });

  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;

  const connectWs = (user) =>
    new Promise((resolve, reject) => {
      const token = hub.issueSessionToken(user);
      const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
        headers: { Authorization: `Bearer ${token}` },
      });
      const inbox = [];
      ws.on('message', (raw) => {
        try {
          inbox.push(JSON.parse(String(raw)));
        } catch (_err) {}
      });
      ws.once('open', () => resolve({ ws, inbox }));
      ws.once('error', reject);
    });

  const waitForMsg = (inbox, predicate, timeoutMs = 1500) =>
    new Promise((resolve, reject) => {
      const deadline = Date.now() + timeoutMs;
      const tick = () => {
        const found = inbox.find(predicate);
        if (found) return resolve(found);
        if (Date.now() > deadline) return reject(new Error('Timed out waiting for WS message'));
        setTimeout(tick, 20);
      };
      tick();
    });

  const host = await connectWs('HostAlice');
  const guest = await connectWs('GuestBob');
  const outsider = await connectWs('OutsiderEve');

  try {
    // Guest joins private room color sync first
    guest.ws.send(JSON.stringify({ t: 'room_colors_sync', room: 'p7-priv99' }));
    const initialSync = await waitForMsg(guest.inbox, (m) => m.t === 'room_colors' && m.room === 'p7-priv99');
    assert.deepEqual(initialSync.colors, ['', '', '', '']);
    guest.inbox.length = 0;

    // Host broadcasts custom colors with mixed valid + invalid entries
    host.ws.send(
      JSON.stringify({
        t: 'room_colors',
        room: 'p7-priv99',
        colors: ['#9B59B6', 'evil<script>', '#F59E0B', '123456'],
      })
    );

    const guestUpdate = await waitForMsg(
      guest.inbox,
      (m) => m.t === 'room_colors' && m.room === 'p7-priv99' && m.colors[0] === '#9b59b6'
    );
    assert.deepEqual(guestUpdate.colors, ['#9b59b6', '', '#f59e0b', '']);

    // Late joiner receives stored room colors immediately via room_colors_sync
    const lateJoiner = await connectWs('LateCharlie');
    lateJoiner.ws.send(JSON.stringify({ t: 'room_colors_sync', room: 'p7-priv99' }));
    const lateSync = await waitForMsg(lateJoiner.inbox, (m) => m.t === 'room_colors' && m.room === 'p7-priv99');
    assert.deepEqual(lateSync.colors, ['#9b59b6', '', '#f59e0b', '']);
    lateJoiner.ws.close();

    // Outsider who never joined 'p7-priv99' must NEVER receive the private room's color message
    await new Promise((r) => setTimeout(r, 80));
    const leaked = outsider.inbox.find((m) => m.t === 'room_colors' && m.room === 'p7-priv99');
    assert.equal(leaked, undefined);
  } finally {
    host.ws.close();
    guest.ws.close();
    outsider.ws.close();
    hub.close();
    await new Promise((resolve) => server.close(resolve));
  }
});

test('dev_stack.js serveWebDistRequest serves /play, gzipped WASM with COOP/COEP/no-cache, and rejects traversal', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-devstack-webdist-'));
  assert.equal(hasLocalWebDist(tmpDir), false);

  const playHtml = '<!doctype html><title>Ants Play</title>';
  const wasmBytes = Buffer.from([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]);
  const wasmGz = zlib.gzipSync(wasmBytes);
  fs.writeFileSync(path.join(tmpDir, 'play.html'), playHtml);
  fs.writeFileSync(path.join(tmpDir, 'index.wasm'), wasmBytes);
  fs.writeFileSync(path.join(tmpDir, 'index.wasm.gz'), wasmGz);
  assert.equal(hasLocalWebDist(tmpDir), true);

  const server = http.createServer((req, res) => {
    const parsedUrl = new URL(req.url, 'http://127.0.0.1');
    if (serveWebDistRequest(req, res, parsedUrl.pathname, parsedUrl, tmpDir)) return;
    res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
    res.end('Not found');
  });
  await new Promise((resolve) => server.listen(0, '127.0.0.1', resolve));
  const port = server.address().port;

  try {
    const rPlay = await fetch(`http://127.0.0.1:${port}/play`);
    assert.equal(rPlay.status, 200);
    assert.equal(rPlay.headers.get('content-type'), 'text/html; charset=utf-8');
    assert.equal(rPlay.headers.get('cache-control'), 'no-cache, must-revalidate');
    assert.equal(rPlay.headers.get('cross-origin-opener-policy'), 'same-origin');
    assert.equal(rPlay.headers.get('cross-origin-embedder-policy'), 'require-corp');
    assert.equal(await rPlay.text(), playHtml);

    // Pre-compressed .wasm.gz served transparently when client accepts gzip
    const rWasm = await fetch(`http://127.0.0.1:${port}/index.wasm`, {
      headers: { 'Accept-Encoding': 'gzip' },
    });
    assert.equal(rWasm.status, 200);
    assert.equal(rWasm.headers.get('content-type'), 'application/wasm');
    assert.equal(rWasm.headers.get('content-encoding'), 'gzip');
    assert.equal(rWasm.headers.get('cache-control'), 'no-cache, must-revalidate');
    assert.deepEqual(Buffer.from(await rWasm.arrayBuffer()), wasmBytes);

    // Path traversal rejected cleanly with 404
    const rTrav = await fetch(`http://127.0.0.1:${port}/..%2Fpackage.json`);
    assert.equal(rTrav.status, 404);
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
