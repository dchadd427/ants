'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const zlib = require('node:zlib');
const { execFileSync, spawnSync } = require('node:child_process');
const { performance } = require('node:perf_hooks');

const {
  DEFAULT_SIZE,
  OFFICIAL_PREVIEW_MAP,
  createPreviewCache3D,
  resolveOfficialPreviewPath,
  isLibraryProtectedPath,
} = require('../src/preview_cache_3d');

const REPO_ROOT = path.resolve(__dirname, '..', '..');
const OFFICIAL_MAPS_DIR = path.join(REPO_ROOT, 'Original-Ants', 'Maps');
const COMMUNITY_MAPS_DIR = path.join(REPO_ROOT, 'Community-Maps');

const PNG_MAGIC = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const PYTHON_BIN = process.env.ANTS_PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
const HAS_PYTHON_RENDER_DEPS = (() => {
  try {
    const res = spawnSync(PYTHON_BIN, ['-c', 'import numpy, PIL'], { stdio: 'ignore', timeout: 5000 });
    return res.status === 0;
  } catch (_err) {
    return false;
  }
})();
const SKIP_WITHOUT_PYTHON_RENDER_DEPS = HAS_PYTHON_RENDER_DEPS
  ? false
  : 'Python 3D preview worker dependencies (numpy, Pillow) are not installed in this environment';

function paethPredictor(a, b, c) {
  const p = a + b - c;
  const pa = Math.abs(p - a);
  const pb = Math.abs(p - b);
  const pc = Math.abs(p - c);
  if (pa <= pb && pa <= pc) return a;
  if (pb <= pc) return b;
  return c;
}

/**
 * Parse a PNG buffer (8-bit RGB or RGBA), returning `{ width, height, colorType, uniqueSampleColors, meanLuma }`.
 */
function inspectPngBuffer(buf) {
  assert.ok(buf.length >= 33, 'PNG buffer is too small');
  assert.deepEqual(buf.subarray(0, 8), PNG_MAGIC, 'Invalid PNG signature');

  let pos = 8;
  let width = 0;
  let height = 0;
  let bitDepth = 0;
  let colorType = 0;
  const idatChunks = [];

  while (pos + 12 <= buf.length) {
    const chunkLen = buf.readUInt32BE(pos);
    const chunkType = buf.subarray(pos + 4, pos + 8).toString('ascii');
    const dataStart = pos + 8;
    const dataEnd = dataStart + chunkLen;
    assert.ok(dataEnd + 4 <= buf.length, `Truncated PNG chunk ${chunkType}`);
    if (chunkType === 'IHDR') {
      width = buf.readUInt32BE(dataStart);
      height = buf.readUInt32BE(dataStart + 4);
      bitDepth = buf[dataStart + 8];
      colorType = buf[dataStart + 9];
    } else if (chunkType === 'IDAT') {
      idatChunks.push(buf.subarray(dataStart, dataEnd));
    } else if (chunkType === 'IEND') {
      break;
    }
    pos = dataEnd + 4;
  }

  assert.equal(bitDepth, 8, 'Expected 8-bit PNG');
  const bpp = colorType === 2 ? 3 : colorType === 6 ? 4 : 0;
  assert.ok(bpp > 0, `Expected RGB or RGBA PNG, got colorType=${colorType}`);

  const raw = zlib.inflateSync(Buffer.concat(idatChunks));
  const stride = width * bpp;
  assert.equal(raw.length, height * (stride + 1), 'Unexpected inflated PNG byte length');

  const prev = new Uint8Array(stride);
  const curr = new Uint8Array(stride);
  const colors = new Set();
  let lumaSum = 0;
  let sampleCount = 0;

  for (let y = 0; y < height; y++) {
    const rowOff = y * (stride + 1);
    const filter = raw[rowOff];
    for (let i = 0; i < stride; i++) {
      const x = raw[rowOff + 1 + i];
      const a = i >= bpp ? curr[i - bpp] : 0;
      const b = prev[i];
      const c = i >= bpp ? prev[i - bpp] : 0;
      let v = x;
      if (filter === 1) v = (x + a) & 0xff;
      else if (filter === 2) v = (x + b) & 0xff;
      else if (filter === 3) v = (x + ((a + b) >> 1)) & 0xff;
      else if (filter === 4) v = (x + paethPredictor(a, b, c)) & 0xff;
      curr[i] = v;
    }
    if (y % 4 === 0) {
      for (let px = 0; px < width; px += 4) {
        const off = px * bpp;
        const r = curr[off];
        const g = curr[off + 1];
        const b = curr[off + 2];
        colors.add((r << 16) | (g << 8) | b);
        lumaSum += 0.299 * r + 0.587 * g + 0.114 * b;
        sampleCount++;
      }
    }
    prev.set(curr);
  }

  return {
    width,
    height,
    colorType,
    uniqueSampleColors: colors.size,
    meanLuma: sampleCount > 0 ? lumaSum / sampleCount : 0,
  };
}

function snapshotDirEntries(dirPath) {
  return fs.readdirSync(dirPath).sort();
}

test('all 6 official 3D map previews exist, are valid 640x640 HD non-blank PNGs, and resolve cleanly', () => {
  assert.equal(DEFAULT_SIZE, 640, 'preview_cache_3d DEFAULT_SIZE must be 640');
  const expectedFiles = Object.entries(OFFICIAL_PREVIEW_MAP);
  assert.equal(expectedFiles.length, 6);

  for (const [lvlName, pngName] of expectedFiles) {
    const resolved = resolveOfficialPreviewPath(REPO_ROOT, lvlName);
    assert.ok(resolved, `Missing pre-rendered 3D preview for ${lvlName}`);
    assert.equal(path.basename(resolved), pngName);

    const info = inspectPngBuffer(fs.readFileSync(resolved));
    assert.equal(info.width, 640, `${pngName} width must be 640`);
    assert.equal(info.height, 640, `${pngName} height must be 640`);
    assert.ok(info.uniqueSampleColors > 100, `${pngName} appears blank/flat (${info.uniqueSampleColors} colors)`);
    assert.ok(info.meanLuma > 25 && info.meanLuma < 235, `${pngName} luminance out of healthy range: ${info.meanLuma}`);
  }

  // Reject invalid names cleanly
  assert.equal(resolveOfficialPreviewPath(REPO_ROOT, '../preview_treasure.png'), '');
  assert.equal(resolveOfficialPreviewPath(REPO_ROOT, 'unknown.lvl'), '');
});

test('single-map render produces valid 640x640 HD non-blank PNG, 2nd request is instant cache HIT, and close() cleans up worker', { skip: SKIP_WITHOUT_PYTHON_RENDER_DEPS }, async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-test-'));
  const cacheDir = path.join(tmpDir, 'cache');
  const officialBefore = snapshotDirEntries(OFFICIAL_MAPS_DIR);
  const communityBefore = snapshotDirEntries(COMMUNITY_MAPS_DIR);

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    maxConcurrent: 1,
  });

  try {
    assert.equal(cache.size, 640);
    // 1st request: Cache MISS -> renders via persistent Python worker at default 640x640
    const first = await cache.getOrRenderPreview('TREASURE.LVL');
    assert.equal(first.ok, true, `Render failed: ${first.error}`);
    assert.equal(first.cached, false);
    assert.equal(first.contentType, 'image/png');
    assert.ok(first.filePath.startsWith(cacheDir + path.sep));
    assert.ok(fs.existsSync(first.filePath));

    const pngInfo = inspectPngBuffer(fs.readFileSync(first.filePath));
    assert.equal(pngInfo.width, 640);
    assert.equal(pngInfo.height, 640);
    assert.ok(pngInfo.uniqueSampleColors > 150, 'Rendered preview should have rich color detail');
    assert.ok(pngInfo.meanLuma > 30 && pngInfo.meanLuma < 220, `Unexpected luma: ${pngInfo.meanLuma}`);

    const statsAfterFirst = cache.getStats();
    assert.equal(statsAfterFirst.renders, 1);
    assert.equal(statsAfterFirst.hits, 0);
    assert.equal(statsAfterFirst.workerSpawns, 1);
    assert.equal(statsAfterFirst.workerAlive, true);

    // 2nd request: Cache HIT -> instant (< 5 ms), zero worker invocations!
    const t0 = performance.now();
    const second = await cache.getOrRenderPreview('treasure.lvl');
    const hitMs = performance.now() - t0;

    assert.equal(second.ok, true);
    assert.equal(second.cached, true);
    assert.equal(second.contentType, 'image/png');
    assert.equal(second.filePath, first.filePath);
    assert.ok(hitMs < 5, `Expected cache HIT < 5 ms, took ${hitMs.toFixed(2)} ms`);

    // Per-request webp format also renders at 640x640 cleanly
    const webpRes = await cache.getOrRenderPreview('TREASURE.LVL', { format: 'webp' });
    assert.equal(webpRes.ok, true, `WebP render failed: ${webpRes.error}`);
    assert.equal(webpRes.contentType, 'image/webp');
    const webpBytes = fs.readFileSync(webpRes.filePath);
    assert.equal(webpBytes.subarray(0, 4).toString('ascii'), 'RIFF');
    assert.equal(webpBytes.subarray(8, 12).toString('ascii'), 'WEBP');

    const statsAfterSecond = cache.getStats();
    assert.equal(statsAfterSecond.renders, 2, 'Worker must NOT be invoked a second time on PNG cache HIT');
    assert.equal(statsAfterSecond.hits, 1);
    assert.equal(statsAfterSecond.workerSpawns, 1);

    // Verify zero writes into Original-Ants/Maps or Community-Maps
    assert.deepEqual(snapshotDirEntries(OFFICIAL_MAPS_DIR), officialBefore);
    assert.deepEqual(snapshotDirEntries(COMMUNITY_MAPS_DIR), communityBefore);
  } finally {
    await cache.close();
    assert.equal(cache.getStats().workerAlive, false, 'Worker must exit cleanly on close()');
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('5 concurrent requests for the same uncached map deduplicate to ONLY 1 render', { skip: SKIP_WITHOUT_PYTHON_RENDER_DEPS }, async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-dedup-'));
  const cacheDir = path.join(tmpDir, 'cache');

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    size: 640,
    maxConcurrent: 1,
  });

  try {
    const results = await Promise.all([
      cache.getOrRenderPreview('ISLANDS.LVL'),
      cache.getOrRenderPreview('islands.lvl'),
      cache.getOrRenderPreview('ISLANDS.LVL'),
      cache.getOrRenderPreview('Islands.lvl'),
      cache.getOrRenderPreview('ISLANDS.LVL'),
    ]);

    for (const res of results) {
      assert.equal(res.ok, true, `Expected ok result, got: ${res.error}`);
      assert.equal(res.contentType, 'image/png');
      assert.equal(res.filePath, results[0].filePath);
    }

    const stats = cache.getStats();
    assert.equal(stats.renders, 1, `5 concurrent requests must trigger ONLY 1 render (got ${stats.renders})`);
    assert.equal(stats.deduped, 4, `Expected 4 deduplicated requests (got ${stats.deduped})`);
    assert.equal(stats.workerSpawns, 1, 'Must spawn only 1 persistent worker');
    assert.equal(stats.inFlight, 0);

    const pngInfo = inspectPngBuffer(fs.readFileSync(results[0].filePath));
    assert.equal(pngInfo.width, 640);
    assert.equal(pngInfo.height, 640);
    assert.ok(pngInfo.uniqueSampleColors > 150);
  } finally {
    await cache.close();
    assert.equal(cache.getStats().workerAlive, false);
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('burst of distinct uncached community + official maps queues cleanly behind maxConcurrent=1 on 1 worker', { skip: SKIP_WITHOUT_PYTHON_RENDER_DEPS }, async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-burst-'));
  const cacheDir = path.join(tmpDir, 'cache');

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    size: 640,
    maxConcurrent: 1,
  });

  try {
    const maps = ['TINY.LVL', 'SMALL.LVL', 'MEDIUM.LVL', 'Bomb Races.lvl'];
    const results = await Promise.all(maps.map((m) => cache.getOrRenderPreview(m)));

    for (let i = 0; i < maps.length; i++) {
      assert.equal(results[i].ok, true, `Failed on ${maps[i]}: ${results[i].error}`);
      const info = inspectPngBuffer(fs.readFileSync(results[i].filePath));
      assert.equal(info.width, 640);
      assert.equal(info.height, 640);
      assert.ok(info.uniqueSampleColors > 60, `Expected non-blank preview for ${maps[i]}`);
    }

    const stats = cache.getStats();
    assert.equal(stats.renders, maps.length);
    assert.equal(stats.workerSpawns, 1, 'Single persistent worker must serve all queued maps');
  } finally {
    await cache.close();
    assert.equal(cache.getStats().workerAlive, false);
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('path traversal, invalid extensions, and disallowed absolute paths are rejected without spawning worker', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-sec-'));
  const cacheDir = path.join(tmpDir, 'cache');

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    size: 640,
  });

  try {
    const badInputs = [
      '../etc/passwd',
      '../../etc/passwd.lvl',
      'Original-Ants/Maps/TREASURE.LVL',
      'sub\\map.lvl',
      '.hidden.lvl',
      'not_a_map.txt',
      'evil.png',
      'bad\0name.lvl',
      '/etc/passwd',
      path.join(tmpDir, 'outside.lvl'),
      '',
      null,
    ];

    for (const bad of badInputs) {
      const res = await cache.getOrRenderPreview(bad);
      assert.equal(res.ok, false, `Expected rejection for ${String(bad)}`);
      assert.equal(res.code, 'INVALID_MAP_NAME', `Expected INVALID_MAP_NAME for ${String(bad)}, got ${res.code}`);
    }

    const missing = await cache.getOrRenderPreview('NonExistentMap99999.lvl');
    assert.equal(missing.ok, false);
    assert.equal(missing.code, 'MAP_NOT_FOUND');

    // No worker should ever have been spawned for invalid/missing inputs!
    assert.equal(cache.getStats().workerSpawns, 0);
    assert.equal(cache.getStats().workerAlive, false);
  } finally {
    await cache.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('library guard forbids writing into Original-Ants/ or Community-Maps/ in both JS cache and Python CLI', () => {
  assert.equal(isLibraryProtectedPath(path.join(REPO_ROOT, 'Original-Ants', 'Maps', 'cache'), REPO_ROOT), true);
  assert.equal(isLibraryProtectedPath(path.join(REPO_ROOT, 'Community-Maps', 'previews_3d'), REPO_ROOT), true);

  assert.throws(
    () =>
      createPreviewCache3D({
        repoRoot: REPO_ROOT,
        cacheDir: path.join(REPO_ROOT, 'Original-Ants', 'Maps'),
      }),
    /map library/i
  );

  assert.throws(
    () =>
      createPreviewCache3D({
        repoRoot: REPO_ROOT,
        cacheDir: path.join(REPO_ROOT, 'Community-Maps', 'previews_3d'),
      }),
    /map library/i
  );

  // Verify Python CLI also enforces tools/library_guard.py (exit code 2, zero file created)
  if (!HAS_PYTHON_RENDER_DEPS) return;
  const forbiddenOut = path.join(COMMUNITY_MAPS_DIR, '_should_never_be_written.png');
  assert.equal(fs.existsSync(forbiddenOut), false);
  let exitCode = 0;
  try {
    execFileSync(
      process.env.ANTS_PYTHON || (process.platform === 'win32' ? 'python' : 'python3'),
      [
        path.join(REPO_ROOT, 'tools', 'render_map_preview_3d.py'),
        '--map',
        path.join(OFFICIAL_MAPS_DIR, 'TINY.LVL'),
        '--out',
        forbiddenOut,
      ],
      { cwd: REPO_ROOT, stdio: 'pipe' }
    );
  } catch (err) {
    exitCode = err.status || 1;
  }
  assert.equal(exitCode, 2, `Expected library_guard exit code 2, got ${exitCode}`);
  assert.equal(fs.existsSync(forbiddenOut), false, 'Forbidden output file must never be created');
});

test('idle worker auto-exits after idleTimeoutMs so idle RAM drops to 0 MB', { skip: SKIP_WITHOUT_PYTHON_RENDER_DEPS }, async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-idle-'));
  const cacheDir = path.join(tmpDir, 'cache');

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    size: 640,
    idleTimeoutMs: 120,
  });

  try {
    const res = await cache.getOrRenderPreview('TINY.LVL');
    assert.equal(res.ok, true);
    assert.equal(cache.getStats().workerAlive, true);

    // Wait for idle auto-shutdown to complete
    const deadline = Date.now() + 3000;
    while (cache.getStats().workerAlive && Date.now() < deadline) {
      await new Promise((r) => setTimeout(r, 40));
    }
    assert.equal(cache.getStats().workerAlive, false, 'Worker must auto-exit after idle timeout');
  } finally {
    await cache.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('preview_cache_3d rejects oversized maps (>4 MiB) and enforces bounded pendingQueue', async () => {
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-preview-3d-bounds-'));
  const extraDir = path.join(tmpDir, 'maps');
  const cacheDir = path.join(tmpDir, 'cache');
  fs.mkdirSync(extraDir, { recursive: true });
  fs.mkdirSync(cacheDir, { recursive: true });

  // Create a 4 MiB + 1 byte map file to verify computeMapHash16 refuses unbounded reads
  const hugeMapPath = path.join(extraDir, 'TooBig.lvl');
  fs.writeFileSync(hugeMapPath, Buffer.alloc(4 * 1024 * 1024 + 1, 0x41));

  const cache = createPreviewCache3D({
    repoRoot: REPO_ROOT,
    cacheDir,
    extraMapDirs: [extraDir],
    maxConcurrent: 1,
    maxQueueSize: 1,
  });

  try {
    const hugeRes = await cache.getOrRenderPreview('TooBig.lvl');
    assert.equal(hugeRes.ok, false);
    assert.equal(hugeRes.code, 'READ_ERROR');
    assert.equal(cache.getStats().workerSpawns, 0);

    // Windows reserved device name rejected immediately
    const devRes = await cache.getOrRenderPreview('CON.lvl');
    assert.equal(devRes.ok, false);
    assert.equal(devRes.code, 'INVALID_MAP_NAME');

    // Overflowing maxQueueSize=1 with 3 distinct uncached maps returns QUEUE_FULL on excess
    const burst = await Promise.all([
      cache.getOrRenderPreview('TINY.LVL'),
      cache.getOrRenderPreview('SMALL.LVL'),
      cache.getOrRenderPreview('MEDIUM.LVL'),
    ]);
    assert.ok(burst.some((r) => r.ok === false && r.code === 'QUEUE_FULL'), 'expected QUEUE_FULL when queue overflows');
  } finally {
    await cache.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
