'use strict';

const fs = require('fs');
const path = require('path');
const { spawn } = require('child_process');
const { MAX_MAP_BYTES, validMapName, hash64Hex, findMapFileInDir } = require('./map_cache');

const DEFAULT_SIZE = 640;
const MIN_SIZE = 32;
const MAX_SIZE = 2048;
const DEFAULT_MAX_CONCURRENT = 1;
const DEFAULT_IDLE_TIMEOUT_MS = 60 * 1000;
const DEFAULT_REQUEST_TIMEOUT_MS = 30 * 1000;
const MAX_STAT_HASH_ENTRIES = 2048;
const DEFAULT_MAX_QUEUE_SIZE = 64;
const MAX_WORKER_STDOUT_BYTES = 1024 * 1024;

const OFFICIAL_PREVIEW_MAP = Object.freeze({
  'tiny.lvl': 'preview_tiny.png',
  'small.lvl': 'preview_small.png',
  'medium.lvl': 'preview_medium.png',
  'gauntlet.lvl': 'preview_gauntlet.png',
  'treasure.lvl': 'preview_treasure.png',
  'islands.lvl': 'preview_islands.png',
});

const PROTECTED_LIBRARY_NAMES = new Set(['original-ants', 'community-maps']);

function normalizePathForCompare(p) {
  return process.platform === 'win32' ? p.toLowerCase() : p;
}

function isRegularFile(filePath) {
  try {
    return fs.lstatSync(filePath).isFile();
  } catch (_err) {
    return false;
  }
}

function isNonEmptyFile(filePath) {
  try {
    const st = fs.lstatSync(filePath);
    return st.isFile() && st.size > 0;
  } catch (_err) {
    return false;
  }
}

function safeRealpath(targetPath) {
  try {
    return fs.realpathSync(targetPath);
  } catch (_err) {
    return path.resolve(targetPath);
  }
}

function pathIsInsideDir(candidatePath, baseDir) {
  const resolvedBase = safeRealpath(baseDir);
  const resolvedCandidate = safeRealpath(candidatePath);
  const prefix = resolvedBase.endsWith(path.sep) ? resolvedBase : resolvedBase + path.sep;
  return normalizePathForCompare(resolvedCandidate).startsWith(normalizePathForCompare(prefix));
}

/**
 * Guard matching tools/library_guard.py: never allow writing cache output into
 * `Original-Ants/` or `Community-Maps/`.
 */
function isLibraryProtectedPath(targetPath, repoRoot) {
  if (!targetPath || typeof targetPath !== 'string') return false;
  const resolved = path.resolve(targetPath);
  const real = safeRealpath(resolved);
  const normReal = normalizePathForCompare(real);

  for (const p of [resolved, real]) {
    const parts = p.split(/[\\/]+/).filter(Boolean);
    if (parts.some((seg) => PROTECTED_LIBRARY_NAMES.has(seg.toLowerCase()))) {
      return true;
    }
  }

  if (repoRoot) {
    const libDirs = [
      path.join(repoRoot, 'Original-Ants'),
      path.join(repoRoot, 'Community-Maps'),
    ];
    for (const dir of libDirs) {
      if (!fs.existsSync(dir)) continue;
      const realLib = safeRealpath(dir);
      const normLib = normalizePathForCompare(realLib);
      const normPrefix = normLib.endsWith(path.sep) ? normLib : normLib + path.sep;
      if (normReal === normLib || normReal.startsWith(normPrefix)) return true;
    }
  }
  return false;
}

/**
 * Convert a `.lvl` filename into a safe filesystem stem for deterministic cache keys.
 */
function sanitizeStem(fileName) {
  const base = String(fileName || '')
    .replace(/\.lvl$/i, '')
    .toLowerCase();
  const clean = base
    .replace(/[^a-z0-9_-]+/g, '_')
    .replace(/_+/g, '_')
    .replace(/^_+|_+$/g, '')
    .slice(0, 48);
  return clean || 'map';
}

/**
 * Resolve the pre-rendered 3D official preview PNG in `assets/ui_3d/map_previews_3d/`
 * for one of the 6 official maps, or '' if not an official map / missing.
 */
function resolveOfficialPreviewPath(repoRoot, mapName) {
  if (!repoRoot || typeof mapName !== 'string') return '';
  const trimmed = mapName.trim();
  if (!trimmed || /[\\/]/.test(trimmed)) return '';
  const previewFile = OFFICIAL_PREVIEW_MAP[trimmed.toLowerCase()];
  if (!previewFile) return '';
  const candidate = path.join(path.resolve(repoRoot), 'assets', 'ui_3d', 'map_previews_3d', previewFile);
  return isNonEmptyFile(candidate) ? candidate : '';
}

function clampSize(raw, fallback) {
  const n = Number(raw);
  if (!Number.isFinite(n)) return fallback;
  return Math.max(MIN_SIZE, Math.min(MAX_SIZE, Math.round(n)));
}

/**
 * Create an on-demand 3D map preview cache backed by a single lazy persistent
 * low-overhead Python worker (`tools/render_map_preview_3d.py --worker`).
 *
 * - Cache HIT: < 1 ms, zero CPU, zero Python process spawned.
 * - Cache MISS: deduplicates concurrent requests for the same key and queues
 *   strictly behind `maxConcurrent` (default 1) so bursts never lag the server.
 * - Idle auto-exit: worker shuts down cleanly after `idleTimeoutMs` (default 60s)
 *   so idle RAM returns to 0 MB.
 */
function createPreviewCache3D(options = {}) {
  const repoRoot = path.resolve(options.repoRoot || path.resolve(__dirname, '..', '..'));
  const cacheDir = path.resolve(options.cacheDir || path.join(repoRoot, '.cache', 'map_previews_3d'));
  if (isLibraryProtectedPath(cacheDir, repoRoot)) {
    throw new Error(`Refusing to use map library path as preview cacheDir: ${cacheDir}`);
  }

  const defaultSize = clampSize(options.size, DEFAULT_SIZE);
  const maxConcurrent = Math.max(1, Math.floor(Number(options.maxConcurrent) || DEFAULT_MAX_CONCURRENT));
  const maxQueueSize = Math.max(1, Math.floor(Number(options.maxQueueSize) || DEFAULT_MAX_QUEUE_SIZE));
  const maxStdoutBytes = Math.max(
    4096,
    Math.floor(Number(options.maxStdoutBytes) || MAX_WORKER_STDOUT_BYTES)
  );
  const idleTimeoutMs = Math.max(
    50,
    Number.isFinite(Number(options.idleTimeoutMs)) ? Number(options.idleTimeoutMs) : DEFAULT_IDLE_TIMEOUT_MS
  );
  const requestTimeoutMs = Math.max(
    1000,
    Number.isFinite(Number(options.requestTimeoutMs)) ? Number(options.requestTimeoutMs) : DEFAULT_REQUEST_TIMEOUT_MS
  );
  const format = String(options.format || 'png').toLowerCase() === 'webp' ? 'webp' : 'png';
  const contentType = format === 'webp' ? 'image/webp' : 'image/png';
  const pythonBin =
    typeof options.pythonBin === 'string' && options.pythonBin.trim()
      ? options.pythonBin.trim()
      : process.env.ANTS_PYTHON || (process.platform === 'win32' ? 'python' : 'python3');
  const scriptPath = path.resolve(options.scriptPath || path.join(repoRoot, 'tools', 'render_map_preview_3d.py'));
  const atlasDir = path.resolve(options.atlasDir || path.join(repoRoot, 'assets', 'ui_3d', 'mapmaker_atlas_3d'));

  const extraMapDirs = [];
  if (Array.isArray(options.extraMapDirs)) {
    for (const dir of options.extraMapDirs) {
      if (typeof dir === 'string' && dir.trim()) {
        extraMapDirs.push(path.resolve(dir));
      }
    }
  }

  const mapSearchDirs = [
    path.join(repoRoot, 'assets', 'maps'),
    path.join(repoRoot, 'Original-Ants', 'Maps'),
    path.join(repoRoot, 'Community-Maps'),
    ...extraMapDirs,
  ];

  // Runtime state
  let closed = false;
  let activeCount = 0;
  const pendingQueue = [];
  const inFlight = new Map(); // cacheFilePath -> Promise<result>
  const statHashCache = new Map(); // lvlPath -> { mtimeMs, size, hash16 }

  // Persistent worker state
  let workerProc = null;
  let workerReadyPromise = null;
  let workerStdoutBuf = '';
  let workerStderrTail = '';
  let nextReqId = 1;
  const pendingWorkerReqs = new Map(); // id -> { resolve, reject, timer }
  let idleTimer = null;

  const stats = {
    hits: 0,
    misses: 0,
    renders: 0,
    deduped: 0,
    errors: 0,
    workerSpawns: 0,
  };

  function clearIdleTimer() {
    if (idleTimer) {
      clearTimeout(idleTimer);
      idleTimer = null;
    }
  }

  function scheduleIdleShutdown() {
    clearIdleTimer();
    if (!workerProc || activeCount > 0 || pendingQueue.length > 0 || pendingWorkerReqs.size > 0) {
      return;
    }
    idleTimer = setTimeout(() => {
      idleTimer = null;
      if (activeCount === 0 && pendingQueue.length === 0 && pendingWorkerReqs.size === 0) {
        shutdownWorker().catch(() => {});
      }
    }, idleTimeoutMs);
    if (typeof idleTimer.unref === 'function') {
      idleTimer.unref();
    }
  }

  function failAllWorkerRequests(message) {
    for (const [id, entry] of pendingWorkerReqs.entries()) {
      pendingWorkerReqs.delete(id);
      clearTimeout(entry.timer);
      entry.reject(new Error(message));
    }
  }

  function shutdownWorker() {
    clearIdleTimer();
    const proc = workerProc;
    workerProc = null;
    workerReadyPromise = null;
    workerStdoutBuf = '';

    if (!proc) {
      return Promise.resolve();
    }

    failAllWorkerRequests('Preview worker shut down.');

    return new Promise((resolve) => {
      if (proc.exitCode !== null || proc.signalCode !== null) {
        resolve();
        return;
      }

      let finished = false;
      const done = () => {
        if (finished) return;
        finished = true;
        clearTimeout(termTimer);
        clearTimeout(killTimer);
        resolve();
      };

      proc.once('exit', done);
      proc.once('close', done);

      try {
        if (proc.stdin && !proc.stdin.destroyed) {
          proc.stdin.write(JSON.stringify({ id: 0, cmd: 'quit' }) + '\n');
          proc.stdin.end();
        }
      } catch (_err) {}

      const termTimer = setTimeout(() => {
        if (finished) return;
        try {
          proc.kill('SIGTERM');
        } catch (_err) {}
      }, 1500);
      if (typeof termTimer.unref === 'function') termTimer.unref();

      const killTimer = setTimeout(() => {
        if (finished) return;
        try {
          proc.kill('SIGKILL');
        } catch (_err) {}
        done();
      }, 3000);
      if (typeof killTimer.unref === 'function') killTimer.unref();
    });
  }

  function ensureWorker() {
    if (closed) {
      return Promise.reject(new Error('Preview cache is closed.'));
    }
    if (workerProc && workerReadyPromise && workerProc.exitCode === null && !workerProc.killed) {
      return workerReadyPromise;
    }

    clearIdleTimer();
    workerStdoutBuf = '';
    workerStderrTail = '';
    stats.workerSpawns++;

    const args = [scriptPath, '--worker', '--atlas-dir', atlasDir, '--size', String(defaultSize)];
    const proc = spawn(pythonBin, args, {
      cwd: repoRoot,
      stdio: ['pipe', 'pipe', 'pipe'],
      windowsHide: true,
    });
    workerProc = proc;

    let readyResolved = false;
    let resolveReady;
    let rejectReady;

    const readyPromise = new Promise((resolve, reject) => {
      resolveReady = resolve;
      rejectReady = reject;
    });
    workerReadyPromise = readyPromise;

    const readyTimer = setTimeout(() => {
      if (readyResolved) return;
      readyResolved = true;
      const errMsg = `Preview worker failed to become ready within ${requestTimeoutMs}ms.${
        workerStderrTail ? ` stderr: ${workerStderrTail.trim()}` : ''
      }`;
      if (workerProc === proc) {
        shutdownWorker().catch(() => {});
      }
      rejectReady(new Error(errMsg));
    }, requestTimeoutMs);
    if (typeof readyTimer.unref === 'function') readyTimer.unref();

    const handleLine = (line) => {
      const trimmed = line.trim();
      if (!trimmed) return;
      let msg;
      try {
        msg = JSON.parse(trimmed);
      } catch (_err) {
        return;
      }
      if (!readyResolved && msg && msg.ready === true) {
        readyResolved = true;
        clearTimeout(readyTimer);
        resolveReady(proc);
        return;
      }
      if (msg && msg.id !== undefined && msg.id !== null) {
        const entry = pendingWorkerReqs.get(msg.id);
        if (entry) {
          pendingWorkerReqs.delete(msg.id);
          clearTimeout(entry.timer);
          entry.resolve(msg);
        }
      }
    };

    proc.stdout.setEncoding('utf8');
    proc.stdout.on('data', (chunk) => {
      if (workerStdoutBuf.length + chunk.length > maxStdoutBytes) {
        workerStdoutBuf = '';
        if (workerProc === proc) {
          shutdownWorker().catch(() => {});
        }
        return;
      }
      workerStdoutBuf += chunk;
      let nl = workerStdoutBuf.indexOf('\n');
      while (nl >= 0) {
        const line = workerStdoutBuf.slice(0, nl);
        workerStdoutBuf = workerStdoutBuf.slice(nl + 1);
        handleLine(line);
        nl = workerStdoutBuf.indexOf('\n');
      }
    });

    proc.stderr.setEncoding('utf8');
    proc.stderr.on('data', (chunk) => {
      workerStderrTail = (workerStderrTail + chunk).slice(-2000);
    });

    const onCrash = (reason) => {
      clearTimeout(readyTimer);
      if (workerProc === proc) {
        workerProc = null;
        workerReadyPromise = null;
        clearIdleTimer();
      }
      const detail = workerStderrTail ? ` (${workerStderrTail.trim()})` : '';
      const errMsg = `Preview worker exited unexpectedly: ${reason}${detail}`;
      if (!readyResolved) {
        readyResolved = true;
        rejectReady(new Error(errMsg));
      }
      failAllWorkerRequests(errMsg);
    };

    proc.once('error', (err) => {
      onCrash(err && err.message ? err.message : String(err));
    });
    proc.once('exit', (code, signal) => {
      if (workerProc === proc) {
        onCrash(`code=${code} signal=${signal}`);
      }
    });

    return readyPromise;
  }

  async function sendWorkerRender(mapPath, outPath, size) {
    clearIdleTimer();
    const proc = await ensureWorker();
    if (!proc || proc.exitCode !== null || !proc.stdin || proc.stdin.destroyed) {
      throw new Error('Preview worker is unavailable.');
    }

    const reqId = nextReqId++;
    const payload = JSON.stringify({ id: reqId, map: mapPath, out: outPath, size }) + '\n';

    return new Promise((resolve, reject) => {
      const timer = setTimeout(() => {
        pendingWorkerReqs.delete(reqId);
        shutdownWorker().catch(() => {});
        reject(new Error(`Preview render timed out after ${requestTimeoutMs}ms for ${path.basename(mapPath)}`));
      }, requestTimeoutMs);
      if (typeof timer.unref === 'function') timer.unref();

      pendingWorkerReqs.set(reqId, { resolve, reject, timer });

      try {
        proc.stdin.write(payload, 'utf8', (err) => {
          if (err && pendingWorkerReqs.has(reqId)) {
            pendingWorkerReqs.delete(reqId);
            clearTimeout(timer);
            reject(err);
          }
        });
      } catch (err) {
        pendingWorkerReqs.delete(reqId);
        clearTimeout(timer);
        reject(err);
      }
    });
  }

  function pumpQueue() {
    while (activeCount < maxConcurrent && pendingQueue.length > 0) {
      const job = pendingQueue.shift();
      activeCount++;
      Promise.resolve()
        .then(job.run)
        .then(job.resolve, job.reject)
        .finally(() => {
          activeCount--;
          if (pendingQueue.length > 0) {
            pumpQueue();
          } else {
            scheduleIdleShutdown();
          }
        });
    }
  }

  function enqueueTask(run) {
    return new Promise((resolve, reject) => {
      if (closed) {
        resolve({ ok: false, error: 'Preview cache is closed.', code: 'CLOSED' });
        return;
      }
      if (pendingQueue.length >= maxQueueSize) {
        stats.errors++;
        resolve({ ok: false, error: 'Preview render queue is full.', code: 'QUEUE_FULL' });
        return;
      }
      pendingQueue.push({ run, resolve, reject });
      pumpQueue();
    });
  }

  /**
   * Resolve a map name (preferred) or an absolute path strictly inside an allowed
   * map directory. Rejects all path traversal, relative paths, and non-.lvl files.
   */
  function resolveMapLocation(mapNameOrPath) {
    if (typeof mapNameOrPath !== 'string') {
      return { status: 'invalid', error: 'Map name must be a string.' };
    }
    const raw = mapNameOrPath.trim();
    if (!raw || raw.includes('\0')) {
      return { status: 'invalid', error: 'Invalid map name.' };
    }
    if (/(^|[\\/])\.\.([\\/]|$)/.test(raw)) {
      return { status: 'invalid', error: 'Path traversal is not allowed.' };
    }

    const hasSlash = raw.includes('/') || raw.includes('\\');
    if (!hasSlash) {
      if (!validMapName(raw)) {
        return { status: 'invalid', error: `Invalid map filename: "${raw}".` };
      }
      for (const dir of mapSearchDirs) {
        const found = findMapFileInDir(dir, raw);
        if (found && pathIsInsideDir(found, dir) && isRegularFile(found)) {
          return { status: 'found', mapPath: found };
        }
      }
      return { status: 'miss', error: `Map "${raw}" was not found.` };
    }

    // Only allow full absolute paths that stay strictly inside a configured map directory
    if (!path.isAbsolute(raw)) {
      return { status: 'invalid', error: 'Relative paths are not allowed.' };
    }
    const base = path.basename(raw);
    if (!validMapName(base)) {
      return { status: 'invalid', error: `Invalid map filename: "${base}".` };
    }
    const resolved = path.resolve(raw);
    const inAllowedDir = mapSearchDirs.some((dir) => fs.existsSync(dir) && pathIsInsideDir(resolved, dir));
    if (!inAllowedDir) {
      return { status: 'invalid', error: 'Map path is outside allowed map directories.' };
    }
    if (!isRegularFile(resolved)) {
      return { status: 'miss', error: `Map "${base}" was not found.` };
    }
    return { status: 'found', mapPath: resolved };
  }

  function computeMapHash16(mapPath) {
    const st = fs.lstatSync(mapPath);
    if (!st.isFile() || st.size <= 0 || st.size > MAX_MAP_BYTES) {
      throw new Error(`Map file size out of bounds (${st.size} bytes).`);
    }
    const cached = statHashCache.get(mapPath);
    if (cached && cached.mtimeMs === st.mtimeMs && cached.size === st.size) {
      return cached.hash16;
    }
    const bytes = fs.readFileSync(mapPath);
    const hash16 = hash64Hex(bytes);
    if (statHashCache.size >= MAX_STAT_HASH_ENTRIES) {
      const oldestKey = statHashCache.keys().next().value;
      if (oldestKey !== undefined) statHashCache.delete(oldestKey);
    }
    statHashCache.set(mapPath, { mtimeMs: st.mtimeMs, size: st.size, hash16 });
    return hash16;
  }

  async function getOrRenderPreview(mapNameOrPath, callOpts = {}) {
    if (closed) {
      return { ok: false, error: 'Preview cache is closed.', code: 'CLOSED' };
    }

    const loc = resolveMapLocation(mapNameOrPath);
    if (loc.status === 'invalid') {
      stats.errors++;
      return { ok: false, error: loc.error, code: 'INVALID_MAP_NAME' };
    }
    if (loc.status === 'miss') {
      stats.errors++;
      return { ok: false, error: loc.error, code: 'MAP_NOT_FOUND' };
    }

    const mapPath = loc.mapPath;
    const effectiveSize = clampSize(callOpts && callOpts.size !== undefined ? callOpts.size : defaultSize, defaultSize);
    const effectiveFormat =
      callOpts && typeof callOpts.format === 'string' && callOpts.format.trim().toLowerCase() === 'webp'
        ? 'webp'
        : callOpts && typeof callOpts.format === 'string' && callOpts.format.trim().toLowerCase() === 'png'
        ? 'png'
        : format;
    const effectiveContentType = effectiveFormat === 'webp' ? 'image/webp' : 'image/png';

    let hash16;
    try {
      hash16 = computeMapHash16(mapPath);
    } catch (err) {
      stats.errors++;
      return {
        ok: false,
        error: `Failed to read map file: ${err && err.message ? err.message : String(err)}`,
        code: 'READ_ERROR',
      };
    }

    const stem = sanitizeStem(path.basename(mapPath));
    const cacheFileName = `${stem}_${hash16}_${effectiveSize}.${effectiveFormat}`;
    const cacheFilePath = path.resolve(cacheDir, cacheFileName);
    const cachePrefix = cacheDir.endsWith(path.sep) ? cacheDir : cacheDir + path.sep;
    if (
      !normalizePathForCompare(cacheFilePath).startsWith(normalizePathForCompare(cachePrefix)) ||
      isLibraryProtectedPath(cacheFilePath, repoRoot)
    ) {
      stats.errors++;
      return { ok: false, error: 'Invalid cache target path.', code: 'INVALID_CACHE_PATH' };
    }

    // Fast path: disk cache HIT (< 1 ms, zero CPU, zero worker spawn)
    if (isNonEmptyFile(cacheFilePath)) {
      stats.hits++;
      return {
        ok: true,
        filePath: cacheFilePath,
        cached: true,
        contentType: effectiveContentType,
        hash: hash16,
        mapPath,
      };
    }

    // Deduplicate concurrent requests for the exact same uncached map
    const existingPromise = inFlight.get(cacheFilePath);
    if (existingPromise) {
      stats.deduped++;
      return existingPromise;
    }

    stats.misses++;
    const renderPromise = enqueueTask(async () => {
      if (closed) {
        return { ok: false, error: 'Preview cache is closed.', code: 'CLOSED' };
      }
      // Double-check cache in case file appeared while waiting in queue
      if (isNonEmptyFile(cacheFilePath)) {
        stats.hits++;
        return {
          ok: true,
          filePath: cacheFilePath,
          cached: true,
          contentType: effectiveContentType,
          hash: hash16,
          mapPath,
        };
      }

      fs.mkdirSync(cacheDir, { recursive: true });
      try {
        const resp = await sendWorkerRender(mapPath, cacheFilePath, effectiveSize);
        if (!resp || resp.ok !== true || !isNonEmptyFile(cacheFilePath)) {
          stats.errors++;
          return {
            ok: false,
            error: (resp && resp.error) || 'Failed to render 3D map preview.',
            code: 'RENDER_FAILED',
          };
        }
        stats.renders++;
        return {
          ok: true,
          filePath: cacheFilePath,
          cached: false,
          contentType: effectiveContentType,
          hash: hash16,
          mapPath,
          width: resp.width,
          height: resp.height,
          renderMs: resp.render_ms,
        };
      } catch (err) {
        stats.errors++;
        return {
          ok: false,
          error: err && err.message ? err.message : String(err),
          code: 'RENDER_ERROR',
        };
      }
    }).finally(() => {
      inFlight.delete(cacheFilePath);
    });

    inFlight.set(cacheFilePath, renderPromise);
    return renderPromise;
  }

  async function close() {
    closed = true;
    while (pendingQueue.length > 0) {
      const job = pendingQueue.shift();
      job.resolve({ ok: false, error: 'Preview cache is closed.', code: 'CLOSED' });
    }
    await shutdownWorker();
  }

  function getStats() {
    return {
      ...stats,
      inFlight: inFlight.size,
      queued: pendingQueue.length,
      active: activeCount,
      workerAlive: Boolean(workerProc && workerProc.exitCode === null && !workerProc.killed),
    };
  }

  return {
    getOrRenderPreview,
    close,
    getStats,
    cacheDir,
    size: defaultSize,
    maxConcurrent,
  };
}

module.exports = {
  DEFAULT_SIZE,
  OFFICIAL_PREVIEW_MAP,
  createPreviewCache3D,
  resolveOfficialPreviewPath,
  sanitizeStem,
  isLibraryProtectedPath,
};
