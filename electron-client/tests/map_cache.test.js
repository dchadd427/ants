'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const zlib = require('node:zlib');
const { WebSocket } = require('ws');

const {
  REPLAY_MAGIC,
  MAX_CATALOG_BYTES,
  MAX_THUMB_BYTES,
  THUMB_SIZE,
  MAX_THUMB_SIDE,
  THUMB_QUOTA_MAX_BYTES,
  THUMB_QUOTA_MAX_FILES,
  validMapName,
  percentEncodeMapName,
  normalizeHash16,
  hash64Hex,
  headOfReplay,
  extractReplayMapInfo,
  ensureMapAvailable,
  validatePngBuffer,
  loadCachedCatalog,
  saveCachedCatalog,
  getThumbCachePath,
  findCachedThumb,
  enforceThumbCacheQuota,
  writeCachedThumb,
  ensureThumbCached,
} = require('../src/map_cache');
const {
  scanLocalDiskMaps,
  createUnifiedCatalogManager,
} = require('../src/map_catalog_cache');
const {
  hasLocalWebDist,
  resolveWebDistDir,
  serveWebDistRequest,
  resolveLocalMapFile,
  serveLocalMapFileRequest,
  servePreview3DRequest,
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

    // Incremental builds can stamp /play before packaging assets/<hash>/.
    for (const ext of ['js', 'wasm', 'data']) {
      const file = path.join(tmpDir, 'index.' + ext);
      const bytes = Buffer.from('fresh-' + ext);
      fs.writeFileSync(file, bytes);
      const hash = crypto.createHash('sha256').update(bytes).digest('hex').slice(0, 8);
      const url = `http://127.0.0.1:${port}/assets/${hash}/index.${ext}`;
      const asset = await fetch(url);
      assert.equal(asset.status, 200);
      assert.equal(asset.headers.get('content-encoding'), null);
      assert.deepEqual(Buffer.from(await asset.arrayBuffer()), bytes);
      fs.writeFileSync(file, 'another build');
      assert.equal((await fetch(url, { method: 'HEAD' })).status, 404);
      fs.mkdirSync(path.join(tmpDir, 'assets', hash), { recursive: true });
      fs.writeFileSync(path.join(tmpDir, 'assets', hash, 'index.' + ext), bytes);
      assert.deepEqual(Buffer.from(await (await fetch(url)).arrayBuffer()), bytes);
    }

    // Path traversal rejected cleanly with 404
    const rTrav = await fetch(`http://127.0.0.1:${port}/..%2Fpackage.json`);
    assert.equal(rTrav.status, 404);
  } finally {
    await new Promise((resolve) => server.close(resolve));
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('dev_stack.js resolveWebDistDir prefers explicit override, then build_web/web_dist, then dist/', () => {
  const repoTmp = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-devstack-resolve-'));
  try {
    const buildDist = path.join(repoTmp, 'build_web', 'web_dist');
    const siteDist = path.join(repoTmp, 'dist');
    fs.mkdirSync(buildDist, { recursive: true });
    fs.mkdirSync(siteDist, { recursive: true });

    // Explicit env override wins regardless of local dirs
    assert.equal(resolveWebDistDir('/custom/web_dist', repoTmp), '/custom/web_dist');

    // Neither has play.html + index.wasm -> defaults to build_web/web_dist (caller falls back to :8088)
    assert.equal(resolveWebDistDir('', repoTmp), buildDist);
    assert.equal(hasLocalWebDist(resolveWebDistDir('', repoTmp)), false);

    // dist/ has play.html + index.wasm while build_web/web_dist is empty -> falls back to dist/
    fs.writeFileSync(path.join(siteDist, 'play.html'), '<!doctype html>');
    fs.writeFileSync(path.join(siteDist, 'index.wasm'), Buffer.from([0x00, 0x61, 0x73, 0x6d]));
    assert.equal(resolveWebDistDir('', repoTmp), siteDist);
    assert.equal(hasLocalWebDist(resolveWebDistDir('', repoTmp)), true);

    // Once build_web/web_dist also has play.html + index.wasm -> prefers build_web/web_dist
    fs.writeFileSync(path.join(buildDist, 'play.html'), '<!doctype html>');
    fs.writeFileSync(path.join(buildDist, 'index.wasm'), Buffer.from([0x00, 0x61, 0x73, 0x6d]));
    assert.equal(resolveWebDistDir('', repoTmp), buildDist);
  } finally {
    fs.rmSync(repoTmp, { recursive: true, force: true });
  }
});

function buildFramedPng(width, height, totalSize) {
  const sig = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
  const ihdrHeader = Buffer.alloc(8);
  ihdrHeader.writeUInt32BE(13, 0);
  ihdrHeader.write('IHDR', 4, 'ascii');
  const ihdrData = Buffer.alloc(13);
  ihdrData.writeUInt32BE(width, 0);
  ihdrData.writeUInt32BE(height, 4);
  ihdrData[8] = 8; // bit depth
  ihdrData[9] = 2; // RGB
  const ihdrCrc = Buffer.alloc(4);
  const iend = Buffer.from([0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82]);
  const baseLen = sig.length + ihdrHeader.length + ihdrData.length + ihdrCrc.length + iend.length;
  if (typeof totalSize === 'number' && totalSize > baseLen + 12) {
    const padDataLen = totalSize - baseLen - 12;
    const padHeader = Buffer.alloc(8);
    padHeader.writeUInt32BE(padDataLen, 0);
    padHeader.write('zTXt', 4, 'ascii');
    const padData = Buffer.alloc(padDataLen, 0x78);
    const padCrc = Buffer.alloc(4);
    return Buffer.concat([sig, ihdrHeader, ihdrData, ihdrCrc, padHeader, padData, padCrc, iend]);
  }
  return Buffer.concat([sig, ihdrHeader, ihdrData, ihdrCrc, iend]);
}

test('Unified catalog.json disk persistence enforces atomic writes, 2 MiB cap, and rejects corrupt/symlink files', () => {
  assert.equal(MAX_CATALOG_BYTES, 2 * 1024 * 1024);
  assert.equal(MAX_THUMB_BYTES, 2 * 1024 * 1024);
  assert.equal(THUMB_SIZE, 640);
  assert.equal(MAX_THUMB_SIDE, 640);
  assert.equal(THUMB_QUOTA_MAX_BYTES, 256 * 1024 * 1024);
  assert.equal(THUMB_QUOTA_MAX_FILES, 1000);

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-catalog-cache-'));
  const cacheDir = path.join(tmpDir, 'maps-cache');

  try {
    // Missing catalog returns ok:false
    assert.equal(loadCachedCatalog(cacheDir).ok, false);

    // Save valid /maps/all JSON with hash + size
    const payload = {
      format: 2,
      maps: [
        { file: 'TREASURE.LVL', hash: '0123456789abcdef', size: 12345, width: 60, height: 60, minutes: 20, players: 4, plays: 9, original: true, kind: 'classic' },
        { file: 'My Approved.lvl', hash: 'fedcba9876543210', size: 54321, width: 80, height: 80, minutes: 15, players: 4, plays: 2, maker: 'Mia', kind: 'extended' },
      ],
    };
    const saved = saveCachedCatalog(cacheDir, payload);
    assert.equal(saved.ok, true);
    assert.equal(saved.count, 2);

    const loaded = loadCachedCatalog(cacheDir);
    assert.equal(loaded.ok, true);
    assert.equal(loaded.format, 2);
    assert.equal(loaded.maps.length, 2);
    assert.equal(loaded.maps[0].hash, '0123456789abcdef');
    assert.equal(loaded.maps[1].size, 54321);

    // Reject oversized catalog (>2 MiB)
    const hugeRes = saveCachedCatalog(cacheDir, {
      format: 2,
      maps: [{ file: 'Big.lvl', description: 'x'.repeat(MAX_CATALOG_BYTES + 1024) }],
    });
    assert.equal(hugeRes.ok, false);

    // Reject corrupt JSON on disk
    fs.writeFileSync(path.join(cacheDir, 'catalog.json'), '{not-valid-json', 'utf8');
    assert.equal(loadCachedCatalog(cacheDir).ok, false);

    // Reject symlinked catalog.json (best-effort on platforms allowing file symlinks)
    const outsideFile = path.join(tmpDir, 'outside.json');
    fs.writeFileSync(outsideFile, JSON.stringify(payload), 'utf8');
    fs.unlinkSync(path.join(cacheDir, 'catalog.json'));
    let symlinkCreated = false;
    try {
      fs.symlinkSync(outsideFile, path.join(cacheDir, 'catalog.json'));
      symlinkCreated = true;
    } catch (_err) {
      // Windows without Developer Mode / admin may deny file symlinks
    }
    if (symlinkCreated) {
      assert.equal(loadCachedCatalog(cacheDir).ok, false, 'loadCachedCatalog must refuse symlink');
      assert.equal(saveCachedCatalog(cacheDir, payload).ok, false, 'saveCachedCatalog must refuse symlink overwrite');
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('Unified thumbs/<hash>_640.png cache validates PNG magic/IHDR bounds, enforces LRU quota, and blocks traversal/symlinks', async () => {
  assert.equal(normalizeHash16('0123456789ABCDEF'), '0123456789abcdef');
  assert.equal(normalizeHash16('0000000000000000'), '');
  assert.equal(normalizeHash16('../0123456789abcd'), '');
  assert.equal(normalizeHash16('not-hex'), '');

  const valid640 = buildFramedPng(640, 640);
  const valid320 = buildFramedPng(320, 320);
  const tooWide = buildFramedPng(641, 640);
  const tooTall = buildFramedPng(640, 641);
  const tooHeavy = buildFramedPng(640, 640, MAX_THUMB_BYTES + 1);
  const truncated = valid640.subarray(0, valid640.length - 4);

  assert.equal(validatePngBuffer(valid640).ok, true);
  assert.equal(validatePngBuffer(valid320).ok, true);
  assert.equal(validatePngBuffer(tooWide).ok, false);
  assert.equal(validatePngBuffer(tooTall).ok, false);
  assert.equal(validatePngBuffer(tooHeavy).ok, false);
  assert.equal(validatePngBuffer(truncated).ok, false);
  assert.equal(validatePngBuffer(Buffer.from('not a png at all')).ok, false);

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-thumb-cache-'));
  const cacheDir = path.join(tmpDir, 'maps-cache');

  try {
    // Reject bad hashes and invalid paths
    assert.equal(getThumbCachePath(cacheDir, '../evil', 640, 'png'), '');
    assert.equal(getThumbCachePath(cacheDir, '0123456789abcdef', 641, 'png'), '');
    assert.equal(getThumbCachePath(cacheDir, '0123456789abcdef', 640, 'exe'), '');
    assert.equal(writeCachedThumb(cacheDir, '0123456789abcdef', tooWide).ok, false);
    assert.equal(writeCachedThumb(cacheDir, '0123456789abcdef', tooHeavy).ok, false);

    // Valid write + lookup + LRU quota eviction (maxFiles = 2)
    const h1 = '1111111111111111';
    const h2 = '2222222222222222';
    const h3 = '3333333333333333';
    const w1 = writeCachedThumb(cacheDir, h1, valid640, { quotaMaxFiles: 10 });
    const w2 = writeCachedThumb(cacheDir, h2, valid640, { quotaMaxFiles: 10 });
    assert.equal(w1.ok, true);
    assert.equal(w2.ok, true);
    assert.equal(path.basename(w1.path), `${h1}_640.png`);
    assert.equal(path.basename(path.dirname(w1.path)), 'thumbs');

    // Make h1 oldest, h2 newer, then write h3 with quotaMaxFiles = 2 -> h1 evicted, h2 & h3 kept
    const tOld = new Date(Date.now() - 60000);
    const tMid = new Date(Date.now() - 30000);
    fs.utimesSync(w1.path, tOld, tOld);
    fs.utimesSync(w2.path, tMid, tMid);

    const w3 = writeCachedThumb(cacheDir, h3, valid640, { quotaMaxFiles: 2 });
    assert.equal(w3.ok, true);
    assert.equal(w3.evicted, 1);
    assert.equal(findCachedThumb(cacheDir, h1).ok, false, 'oldest thumb must be evicted by LRU quota');
    assert.equal(findCachedThumb(cacheDir, h2).ok, true, 'newer thumb must be retained');
    assert.equal(findCachedThumb(cacheDir, h3).ok, true, 'newest thumb must be retained');

    // Byte-cap LRU eviction
    const big1 = buildFramedPng(640, 640, 2000);
    const big2 = buildFramedPng(640, 640, 2000);
    const b1 = writeCachedThumb(cacheDir, h1, big1, { quotaMaxBytes: 10000, quotaMaxFiles: 10 });
    fs.utimesSync(b1.path, tOld, tOld);
    const quotaRes = enforceThumbCacheQuota(cacheDir, { maxBytes: 2500, maxFiles: 10, keepPaths: [w3.path] });
    assert.equal(quotaRes.ok, true);
    assert.ok(quotaRes.remainingBytes <= 2500);
    assert.equal(writeCachedThumb(cacheDir, h2, big2, { quotaMaxBytes: 2500, quotaMaxFiles: 10 }).ok, true);

    // Download via ensureThumbCached: hits /maps/previews_3d/<stem>.png, falls back to /maps/previews/<stem>.png, deduplicates concurrent calls, caches HIT
    const dlCacheDir = path.join(tmpDir, 'dl-cache');
    const fetchedUrls = [];
    const srv = http.createServer((req, res) => {
      fetchedUrls.push(req.url);
      if (req.url === '/maps/previews_3d/Sand%20Arena.png') {
        res.writeHead(200, { 'Content-Type': 'image/png', 'Content-Length': valid640.length });
        res.end(valid640);
        return;
      }
      if (req.url === '/maps/previews/Fallback%20Map.png') {
        res.writeHead(200, { 'Content-Type': 'image/png', 'Content-Length': valid640.length });
        res.end(valid640);
        return;
      }
      res.writeHead(404);
      res.end();
    });
    await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
    const baseUrl = `http://127.0.0.1:${srv.address().port}`;
    try {
      const [c1, c2] = await Promise.all([
        ensureThumbCached('Sand Arena.lvl', 'abcdef0123456789', baseUrl, { cacheDir: dlCacheDir }),
        ensureThumbCached('Sand Arena.lvl', 'abcdef0123456789', baseUrl, { cacheDir: dlCacheDir }),
      ]);
      assert.equal(c1.ok, true);
      assert.equal(c2.ok, true);
      assert.equal(c1.path, path.join(dlCacheDir, 'thumbs', 'abcdef0123456789_640.png'));
      assert.equal(fetchedUrls.filter((u) => u === '/maps/previews_3d/Sand%20Arena.png').length, 1, 'concurrent thumb fetches must dedupe');

      // Second call is pure disk HIT (0 extra network requests)
      const beforeCount = fetchedUrls.length;
      const hit = await ensureThumbCached('Sand Arena.lvl', 'abcdef0123456789', baseUrl, { cacheDir: dlCacheDir });
      assert.equal(hit.ok, true);
      assert.equal(hit.source, 'cache');
      assert.equal(hit.downloaded, false);
      assert.equal(fetchedUrls.length, beforeCount);

      // Fallback from 404 /maps/previews_3d/ -> /maps/previews/
      const fb = await ensureThumbCached('Fallback Map.lvl', '9999888877776666', baseUrl, { cacheDir: dlCacheDir });
      assert.equal(fb.ok, true);
      assert.equal(fb.source, 'downloaded');
      assert.ok(fetchedUrls.includes('/maps/previews_3d/Fallback%20Map.png'));
      assert.ok(fetchedUrls.includes('/maps/previews/Fallback%20Map.png'));
    } finally {
      await new Promise((resolve) => srv.close(resolve));
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('Unified catalog manager: offline 6-official-map fallback without Community-Maps, instant catalog.json cold boot + async refresh, and shared thumbs/<hash>_640.png resolution', async () => {
  const repoRoot = path.resolve(__dirname, '..', '..');
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-unified-cat-'));
  const cacheDir = path.join(tmpDir, 'maps-cache');
  const missingCommunityDir = path.join(tmpDir, 'NO_COMMUNITY_MAPS');
  const missingWebFrontDir = path.join(tmpDir, 'NO_WEB_FRONT');

  try {
    // 1. Offline packaged mode (ONLY 6 official .LVL in assets/maps/, NO Community-Maps, NO web/front previews, server offline)
    const offlineMgr = createUnifiedCatalogManager({
      baseUrl: 'http://127.0.0.1:1',
      cacheDir,
      assetsMapsDir: path.join(repoRoot, 'assets', 'maps'),
      originalMapsDir: path.join(tmpDir, 'NO_ORIGINAL_ANTS'),
      communityDir: missingCommunityDir,
      previews3DDir: path.join(repoRoot, 'assets', 'ui_3d', 'map_previews_3d'),
      webFrontDir: missingWebFrontDir,
      fetchJson: async () => ({ ok: false, status: 0, data: null }),
    });
    const offlineMaps = await offlineMgr.listMaps();
    assert.equal(offlineMaps.length, 6, 'Offline fallback must provide exactly the 6 official .LVL maps');
    for (const m of offlineMaps) {
      assert.equal(m.original, true);
      assert.equal(m.category, 'official');
      assert.match(m.hash, /^[0-9a-f]{16}$/);
      assert.ok(m.size > 0);
      assert.match(m.previewPath, /^file:\/\/\/.*map_previews_3d\/preview_[a-z]+\.png$/i);
    }

    // 2. Seed catalog.json + a shared C++/Electron thumb under maps-cache/thumbs/<hash>_640.png
    const communityHash = 'a1b2c3d4e5f60718';
    const cachedThumb = writeCachedThumb(cacheDir, communityHash, buildFramedPng(640, 640));
    assert.equal(cachedThumb.ok, true);
    saveCachedCatalog(cacheDir, {
      format: 2,
      maps: [
        { file: 'Cached Arena.lvl', hash: communityHash, size: 42000, width: 60, height: 60, minutes: 20, players: 4, plays: 12, kind: 'classic' },
      ],
    });

    // Warm boot with catalog.json returns immediately AND refreshes asynchronously in background!
    let resolveServerFetch;
    const serverPayload = {
      format: 2,
      maps: [
        { file: 'Cached Arena.lvl', hash: communityHash, size: 42000, width: 60, height: 60, minutes: 20, players: 4, plays: 99, kind: 'classic' },
        { file: 'Brand New Approved.lvl', hash: 'fedcba9876543210', size: 88000, width: 96, height: 96, minutes: 25, players: 4, plays: 5, maker: 'Mia', kind: 'extended' },
      ],
    };
    const updatedEvents = [];
    const warmMgr = createUnifiedCatalogManager({
      baseUrl: 'https://play.playants.org',
      cacheDir,
      assetsMapsDir: path.join(repoRoot, 'assets', 'maps'),
      originalMapsDir: path.join(tmpDir, 'NO_ORIGINAL_ANTS'),
      communityDir: missingCommunityDir,
      previews3DDir: path.join(repoRoot, 'assets', 'ui_3d', 'map_previews_3d'),
      webFrontDir: missingWebFrontDir,
      fetchJson: () => new Promise((resolve) => { resolveServerFetch = resolve; }),
      onUpdated: (maps) => updatedEvents.push(maps),
    });

    const instantMaps = await warmMgr.listMaps();
    const instantArena = instantMaps.find((m) => m.file === 'Cached Arena.lvl');
    assert.ok(instantArena, 'Instant catalog must immediately include cached community map before network completes');
    assert.equal(instantArena.plays, 12);
    assert.equal(instantArena.hash, communityHash);
    assert.match(instantArena.previewPath, /\/maps-cache\/thumbs\/a1b2c3d4e5f60718_640\.png$/i);

    // Complete background server fetch -> updates catalog.json and notifies renderer
    resolveServerFetch({ ok: true, status: 200, data: serverPayload });
    await new Promise((r) => setTimeout(r, 30));
    assert.equal(updatedEvents.length, 1);
    const refreshed = updatedEvents[0];
    assert.equal(refreshed.find((m) => m.file === 'Cached Arena.lvl').plays, 99);
    const approvedEntry = refreshed.find((m) => m.file === 'Brand New Approved.lvl');
    assert.ok(approvedEntry);
    assert.equal(approvedEntry.hash, 'fedcba9876543210');
    assert.equal(approvedEntry.size, 88000);
    assert.equal(approvedEntry.previewPath, 'https://play.playants.org/maps/previews_3d/Brand%20New%20Approved.png');

    // Disk catalog.json now reflects refreshed live server payload
    const persisted = loadCachedCatalog(cacheDir);
    assert.equal(persisted.ok, true);
    assert.equal(persisted.maps.length, 2);

    // Confirm dev_stack.js servePreview3DRequest falls through on MAP_NOT_FOUND when fallthroughOnMissing is true
    const dummyRes = { setHeader() {}, writeHead() { throw new Error('must not write 404 when falling through'); }, end() {} };
    const handled = await servePreview3DRequest({ method: 'GET', headers: {} }, dummyRes, 'ApprovedOnly.png', {
      official3DDir: path.join(tmpDir, 'empty'),
      fallthroughOnMissing: true,
      previewCache: { async getOrRenderPreview() { return { ok: false, code: 'MAP_NOT_FOUND' }; } },
    });
    assert.equal(handled, false, 'servePreview3DRequest must fall through to ants_server for approved maps missing locally');

    // Confirm local disk scan handles absent Community-Maps cleanly
    const diskOnly = scanLocalDiskMaps({
      assetsMapsDir: path.join(repoRoot, 'assets', 'maps'),
      communityDir: missingCommunityDir,
      cacheDir,
      previews3DDir: path.join(repoRoot, 'assets', 'ui_3d', 'map_previews_3d'),
    });
    assert.equal(diskOnly.length, 6);
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
