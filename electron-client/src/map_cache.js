'use strict';

const crypto = require('crypto');
const fs = require('fs');
const path = require('path');

const WINDOWS_RESERVED_STEM_RE = /^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])$/i;

const MAX_MAP_BYTES = 4 * 1024 * 1024; // 4 MiB (matches web/map_files.js)
const DEFAULT_FETCH_TIMEOUT_MS = 25000;
const DEFAULT_FETCH_TRIES = 2;
const DEFAULT_RETRY_DELAY_MS = 400;
const REPLAY_MAGIC = [0x89, 0x41, 0x52, 0x50, 0x4c, 0x0d, 0x0a, 0x1a];

/**
 * Strict protocol map name validation matching net::valid_map_name and web/map_files.js:
 * 5–64 printable ASCII characters, no /\:*?"<>|, no leading '.', ends in '.lvl' or '.LVL'.
 */
function validMapName(name) {
  if (typeof name !== 'string' || name.length < 5 || name.length > 64) return false;
  if (name !== name.trim()) return false;
  for (let i = 0; i < name.length; i++) {
    const c = name.charCodeAt(i);
    if (c < 0x20 || c > 0x7e) return false;
  }
  if (/[\/\\:*?"<>|]/.test(name) || name.charAt(0) === '.') return false;
  const tail = name.slice(-4);
  if (tail !== '.LVL' && tail !== '.lvl') return false;
  const stem = name.slice(0, -4);
  if (!stem || !stem.trim()) return false;
  const baseStem = stem.split('.')[0].trim();
  if (WINDOWS_RESERVED_STEM_RE.test(baseStem)) return false;
  return true;
}

/**
 * Percent-encode every character outside unreserved RFC 3986 [A-Za-z0-9\-._~] as %XX,
 * matching web/map_files.js fileUrl() and ants_server map store URLs.
 */
function percentEncodeMapName(name) {
  const s = String(name || '');
  let out = '';
  for (let i = 0; i < s.length; i++) {
    const ch = s.charAt(i);
    if (/[A-Za-z0-9\-._~]/.test(ch)) {
      out += ch;
    } else {
      const code = s.charCodeAt(i);
      if (code <= 0x7f) {
        out += '%' + code.toString(16).toUpperCase().padStart(2, '0');
      } else {
        out += encodeURIComponent(ch);
      }
    }
  }
  return out;
}

/**
 * Normalize an HTTP(S) base URL (strips query, hash, and trailing slashes).
 */
function normalizeHttpBaseUrl(rawUrl) {
  if (typeof rawUrl !== 'string') return '';
  const trimmed = rawUrl.trim();
  if (!trimmed) return '';
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return '';
  }
  if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return '';
  parsed.search = '';
  parsed.hash = '';
  return parsed.toString().replace(/\/+$/, '');
}

/**
 * FNV-1a 64-bit hash matching net::hash_bytes / web/map_files.js hash64() (16 lowercase hex digits).
 */
function hash64Hex(bytes) {
  let hi = 0xcbf29ce4;
  let lo = 0x84222325;
  for (let i = 0; i < bytes.length; i++) {
    lo = (lo ^ bytes[i]) >>> 0;
    const low = lo * 0x1b3;
    const carry = Math.floor(low / 4294967296);
    const newLo = low % 4294967296;
    const newHi = (hi * 0x1b3 + carry + (lo << 8)) >>> 0;
    hi = newHi;
    lo = newLo >>> 0;
  }
  const hex8 = (n) => ('00000000' + (n >>> 0).toString(16)).slice(-8);
  return hex8(hi) + hex8(lo);
}

function u32le(bytes, at) {
  return (bytes[at] | (bytes[at + 1] << 8) | (bytes[at + 2] << 16) | (bytes[at + 3] << 24)) >>> 0;
}

function tagAt(bytes, at) {
  return String.fromCharCode(bytes[at], bytes[at + 1], bytes[at + 2], bytes[at + 3]);
}

function readPrintableAscii(bytes, at, len) {
  if (len > 64) return '';
  let text = '';
  for (let i = 0; i < len; i++) {
    const c = bytes[at + i];
    if (c < 0x20 || c > 0x7e) return '';
    text += String.fromCharCode(c);
  }
  return text;
}

/**
 * Parse the HEAD chunk of an .antsrep replay buffer (matching web/map_files.js headOf()).
 * Returns { name, hash, next, roster, names } or null.
 */
function headOfReplay(bytes) {
  if (!bytes || bytes.length < 20) return null;
  for (let m = 0; m < REPLAY_MAGIC.length; m++) {
    if (bytes[m] !== REPLAY_MAGIC[m]) return null;
  }
  if (tagAt(bytes, 8) !== 'HEAD') return null;
  const length = u32le(bytes, 12);
  let pos = 20; // 16-byte header + u16 format + u16 rules
  const end = 16 + length;
  if (length < 4 || end > bytes.length) return null;

  function varint() {
    let v = 0;
    let shift = 0;
    while (pos < end && shift < 35) {
      const b = bytes[pos++];
      v += (b & 0x7f) * Math.pow(2, shift);
      if (!(b & 0x80)) return v;
      shift += 7;
    }
    return -1;
  }

  let name = '';
  let hash = '';
  let roster;
  const names = ['', '', '', ''];
  while (pos < end) {
    const id = varint();
    const len = varint();
    if (id < 0 || len < 0 || pos + len > end) return null;
    if (id === 3) {
      if (len > 64) return null;
      name = readPrintableAscii(bytes, pos, len);
    } else if (id === 4 && len === 8) {
      hash = '';
      for (let k = 7; k >= 0; k--) hash += ('0' + bytes[pos + k].toString(16)).slice(-2);
    } else if (id === 6 && len === 1) {
      roster = bytes[pos];
    } else if (id >= 8 && id <= 11) {
      names[id - 8] = readPrintableAscii(bytes, pos, len);
    }
    pos += len;
  }
  if (!name) return null;
  return { name, hash, next: end + 4, roster, names };
}

/**
 * Extract replay map info ({ name, hash }) from a Buffer/Uint8Array or file path.
 * Returns null if the file is not a valid replay or has an invalid map name.
 */
function extractReplayMapInfo(bufferOrPath) {
  let bytes = null;
  if (typeof bufferOrPath === 'string') {
    try {
      const fd = fs.openSync(bufferOrPath, 'r');
      try {
        // HEAD chunks are tiny (~100-500 bytes), read up to 64 KiB cleanly.
        const chunk = Buffer.alloc(65536);
        const bytesRead = fs.readSync(fd, chunk, 0, chunk.length, 0);
        bytes = chunk.subarray(0, bytesRead);
      } finally {
        fs.closeSync(fd);
      }
    } catch (_err) {
      return null;
    }
  } else if (bufferOrPath && typeof bufferOrPath.length === 'number') {
    bytes = bufferOrPath;
  }
  if (!bytes) return null;
  const head = headOfReplay(bytes);
  if (!head || !validMapName(head.name)) return null;
  return { name: head.name, hash: head.hash || '' };
}

function normalizePathForCompare(p) {
  return process.platform === 'win32' ? p.toLowerCase() : p;
}

function isRegularNonSymlinkFile(filePath) {
  try {
    return fs.lstatSync(filePath).isFile();
  } catch (_err) {
    return false;
  }
}

function isRealPathInsideDir(candidatePath, resolvedRealDir) {
  try {
    if (!isRegularNonSymlinkFile(candidatePath)) return false;
    const realCandidate = fs.realpathSync(candidatePath);
    const dirWithSep = resolvedRealDir.endsWith(path.sep) ? resolvedRealDir : resolvedRealDir + path.sep;
    return normalizePathForCompare(realCandidate).startsWith(normalizePathForCompare(dirWithSep));
  } catch (_err) {
    return false;
  }
}

/**
 * Find a valid map file inside a single flat directory (exact match first, then case-insensitive).
 * Guarantees the resolved path stays strictly inside `dirPath` and is not a symlink.
 */
function findMapFileInDir(dirPath, mapName) {
  if (!dirPath || typeof dirPath !== 'string' || !validMapName(mapName)) return '';
  let resolvedDir;
  let realDir;
  try {
    resolvedDir = path.resolve(dirPath);
    if (!fs.existsSync(resolvedDir) || !fs.statSync(resolvedDir).isDirectory()) return '';
    realDir = fs.realpathSync(resolvedDir);
  } catch (_err) {
    return '';
  }
  const dirWithSep = resolvedDir.endsWith(path.sep) ? resolvedDir : resolvedDir + path.sep;

  const exact = path.resolve(resolvedDir, mapName);
  if (
    normalizePathForCompare(exact).startsWith(normalizePathForCompare(dirWithSep)) &&
    isRealPathInsideDir(exact, realDir)
  ) {
    return exact;
  }

  let entries;
  try {
    entries = fs.readdirSync(resolvedDir, { withFileTypes: true });
  } catch (_err) {
    return '';
  }
  const lower = mapName.toLowerCase();
  for (const entry of entries) {
    if (!entry.isFile() || entry.isSymbolicLink()) continue;
    if (entry.name.toLowerCase() === lower) {
      const candidate = path.resolve(resolvedDir, entry.name);
      if (
        normalizePathForCompare(candidate).startsWith(normalizePathForCompare(dirWithSep)) &&
        isRealPathInsideDir(candidate, realDir)
      ) {
        return candidate;
      }
    }
  }
  return '';
}

function writeFileAtomicSync(targetPath, buffer) {
  const dir = path.dirname(targetPath);
  fs.mkdirSync(dir, { recursive: true });
  const suffix = `${process.pid}.${Date.now()}.${crypto.randomBytes(6).toString('hex')}.part`;
  const partPath = `${targetPath}.${suffix}`;
  try {
    fs.writeFileSync(partPath, buffer);
    fs.renameSync(partPath, targetPath);
  } catch (err) {
    try {
      if (fs.existsSync(partPath)) fs.unlinkSync(partPath);
    } catch (_cleanupErr) {}
    throw err;
  }
}

async function readResponseBytesBounded(response, maxBytes) {
  const ct =
    response.headers && typeof response.headers.get === 'function'
      ? response.headers.get('content-type') || ''
      : '';
  if (/^\s*text\/html/i.test(ct)) {
    return { ok: false, retry: false, error: 'Server returned HTML instead of a map file.' };
  }
  const announcedRaw =
    response.headers && typeof response.headers.get === 'function'
      ? response.headers.get('content-length') || ''
      : '';
  const announced = parseInt(announcedRaw, 10);
  if (Number.isFinite(announced) && announced > maxBytes) {
    return { ok: false, retry: false, error: `Map file exceeds maximum size (${announced} bytes).` };
  }

  if (response.body && typeof response.body.getReader === 'function') {
    const reader = response.body.getReader();
    const chunks = [];
    let total = 0;
    try {
      while (true) {
        const { done, value } = await reader.read();
        if (done) break;
        if (!value || value.byteLength === 0) continue;
        total += value.byteLength;
        if (total > maxBytes) {
          try { await reader.cancel(); } catch (_err) {}
          return { ok: false, retry: false, error: `Map file exceeds maximum size (${maxBytes} bytes).` };
        }
        chunks.push(Buffer.from(value.buffer, value.byteOffset, value.byteLength));
      }
    } catch (err) {
      return { ok: false, retry: true, error: err && err.message ? err.message : String(err) };
    }
    if (total === 0) {
      return { ok: false, retry: false, error: 'Map file from server is empty.' };
    }
    return { ok: true, buffer: Buffer.concat(chunks, total) };
  }

  const arr = await response.arrayBuffer();
  if (!arr || arr.byteLength === 0) {
    return { ok: false, retry: false, error: 'Map file from server is empty.' };
  }
  if (arr.byteLength > maxBytes) {
    return { ok: false, retry: false, error: `Map file exceeds maximum size (${arr.byteLength} bytes).` };
  }
  return { ok: true, buffer: Buffer.from(arr) };
}

async function downloadMapBytes(mapName, baseUrl, options) {
  const opts = options || {};
  const fetchFn = typeof opts.fetchImpl === 'function' ? opts.fetchImpl : fetch;
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_MAP_BYTES;
  const timeoutMs =
    typeof opts.timeoutMs === 'number' && opts.timeoutMs > 0 ? opts.timeoutMs : DEFAULT_FETCH_TIMEOUT_MS;
  const tries = typeof opts.tries === 'number' && opts.tries >= 1 ? opts.tries : DEFAULT_FETCH_TRIES;
  const retryDelayMs =
    typeof opts.retryDelayMs === 'number' && opts.retryDelayMs >= 0 ? opts.retryDelayMs : DEFAULT_RETRY_DELAY_MS;

  const cleanBase = normalizeHttpBaseUrl(baseUrl);
  if (!cleanBase) {
    return { ok: false, status: 0, buffer: null, error: 'Invalid map server URL.' };
  }
  const url = `${cleanBase}/maps/files/${percentEncodeMapName(mapName)}`;

  let lastResult = { ok: false, status: 0, buffer: null, error: 'Could not download map.' };
  for (let attempt = 1; attempt <= tries; attempt++) {
    const controller = new AbortController();
    const timer = setTimeout(() => controller.abort(), timeoutMs);
    try {
      const response = await fetchFn(url, {
        method: 'GET',
        cache: 'no-store',
        redirect: 'error',
        signal: controller.signal,
      });
      if (response.status === 404 || response.status === 410) {
        return {
          ok: false,
          status: response.status,
          buffer: null,
          error: `Map "${mapName}" is not available on the server (HTTP ${response.status}).`,
        };
      }
      if (!response.ok) {
        lastResult = {
          ok: false,
          status: response.status,
          buffer: null,
          error: `Server returned HTTP ${response.status} for map "${mapName}".`,
        };
        const shouldRetry = response.status >= 500 && attempt < tries;
        if (!shouldRetry) return lastResult;
      } else {
        const body = await readResponseBytesBounded(response, maxBytes);
        if (body.ok) {
          return { ok: true, status: response.status, buffer: body.buffer, error: '' };
        }
        lastResult = { ok: false, status: response.status, buffer: null, error: body.error };
        if (!body.retry || attempt >= tries) return lastResult;
      }
    } catch (err) {
      lastResult = {
        ok: false,
        status: 0,
        buffer: null,
        error: err && err.message ? err.message : String(err),
      };
      if (attempt >= tries) return lastResult;
    } finally {
      clearTimeout(timer);
    }

    if (retryDelayMs > 0) {
      await new Promise((resolve) => setTimeout(resolve, retryDelayMs));
    }
  }
  return lastResult;
}

/**
 * Ensure `mapName` exists locally on disk, downloading it from `${baseUrl}/maps/files/<encoded>`
 * into `cacheDir` via atomic write when absent (or when `force` is true / `expectedHash` mismatches).
 *
 * Options:
 *   - cacheDir: writable cache directory (required when downloading)
 *   - searchDirs: ordered directories to check first (e.g. [Original-Ants/Maps, Community-Maps, cacheDir])
 *   - force: bypass existing disk copies and re-download into cacheDir
 *   - expectedHash: optional 16-hex FNV-1a 64 hash (ignored if empty or all zeros)
 *   - fetchImpl / timeoutMs / maxBytes / tries / retryDelayMs: test/runtime overrides
 */
async function ensureMapAvailable(mapName, baseUrl, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_MAP_BYTES;
  const cacheDir = typeof opts.cacheDir === 'string' && opts.cacheDir.trim() ? path.resolve(opts.cacheDir) : '';

  if (!validMapName(mapName)) {
    return {
      ok: false,
      source: 'invalid',
      path: '',
      downloaded: false,
      error: `Invalid map name "${String(mapName || '')}".`,
    };
  }

  const rawExpected = typeof opts.expectedHash === 'string' ? opts.expectedHash.trim().toLowerCase() : '';
  const wantHash = /^[0-9a-f]{16}$/.test(rawExpected) && !/^0{16}$/.test(rawExpected) ? rawExpected : '';

  const searchDirs = [];
  if (Array.isArray(opts.searchDirs)) {
    for (const d of opts.searchDirs) {
      if (typeof d === 'string' && d.trim()) searchDirs.push(path.resolve(d));
    }
  }
  if (cacheDir && !searchDirs.includes(cacheDir)) {
    searchDirs.push(cacheDir);
  }

  if (!opts.force) {
    for (const dir of searchDirs) {
      const found = findMapFileInDir(dir, mapName);
      if (!found) continue;
      try {
        const stat = fs.statSync(found);
        if (stat.size <= 0 || stat.size > maxBytes) continue;
        if (wantHash) {
          const bytes = fs.readFileSync(found);
          const actualHash = hash64Hex(bytes);
          if (actualHash !== wantHash) continue;
          return {
            ok: true,
            source: dir === cacheDir ? 'cache' : 'local',
            path: found,
            downloaded: false,
            hash: actualHash,
            error: '',
          };
        }
        return {
          ok: true,
          source: dir === cacheDir ? 'cache' : 'local',
          path: found,
          downloaded: false,
          error: '',
        };
      } catch (_err) {
        continue;
      }
    }
  }

  if (!cacheDir) {
    return {
      ok: false,
      source: 'config',
      path: '',
      downloaded: false,
      error: 'Map cache directory is not configured.',
    };
  }

  const downloaded = await downloadMapBytes(mapName, baseUrl, opts);
  if (!downloaded.ok || !downloaded.buffer) {
    return {
      ok: false,
      source: 'network',
      path: '',
      downloaded: false,
      status: downloaded.status || 0,
      error: downloaded.error || `Could not download map "${mapName}".`,
    };
  }

  const actualHash = hash64Hex(downloaded.buffer);
  if (wantHash && actualHash !== wantHash) {
    return {
      ok: false,
      source: 'hash-mismatch',
      path: '',
      downloaded: false,
      hash: actualHash,
      error: `Downloaded map "${mapName}" did not match the expected match hash.`,
    };
  }

  const dirWithSep = cacheDir.endsWith(path.sep) ? cacheDir : cacheDir + path.sep;
  const targetPath = path.resolve(cacheDir, mapName);
  if (!normalizePathForCompare(targetPath).startsWith(normalizePathForCompare(dirWithSep))) {
    return {
      ok: false,
      source: 'invalid',
      path: '',
      downloaded: false,
      error: `Refusing to write map outside cache directory: "${mapName}".`,
    };
  }
  try {
    fs.mkdirSync(cacheDir, { recursive: true });
    const realCacheDir = fs.realpathSync(cacheDir);
    const realCachePrefix = realCacheDir.endsWith(path.sep) ? realCacheDir : realCacheDir + path.sep;
    const realParent = fs.realpathSync(path.dirname(targetPath));
    if (normalizePathForCompare(realParent) !== normalizePathForCompare(realCacheDir)) {
      return {
        ok: false,
        source: 'invalid',
        path: '',
        downloaded: false,
        error: `Refusing to write map through symlinked directory: "${mapName}".`,
      };
    }
    if (fs.existsSync(targetPath)) {
      const lstat = fs.lstatSync(targetPath);
      if (lstat.isSymbolicLink() || !lstat.isFile()) {
        return {
          ok: false,
          source: 'invalid',
          path: '',
          downloaded: false,
          error: `Refusing to overwrite non-regular cache entry: "${mapName}".`,
        };
      }
      const realTarget = fs.realpathSync(targetPath);
      if (!normalizePathForCompare(realTarget).startsWith(normalizePathForCompare(realCachePrefix))) {
        return {
          ok: false,
          source: 'invalid',
          path: '',
          downloaded: false,
          error: `Refusing to write map outside cache directory: "${mapName}".`,
        };
      }
    }
  } catch (err) {
    return {
      ok: false,
      source: 'fs',
      path: '',
      downloaded: false,
      error: `Failed to verify cache directory: ${err && err.message ? err.message : String(err)}`,
    };
  }

  try {
    writeFileAtomicSync(targetPath, downloaded.buffer);
  } catch (err) {
    return {
      ok: false,
      source: 'fs',
      path: '',
      downloaded: false,
      error: `Failed to cache map "${mapName}": ${err && err.message ? err.message : String(err)}`,
    };
  }

  return {
    ok: true,
    source: 'downloaded',
    path: targetPath,
    downloaded: true,
    bytes: downloaded.buffer.length,
    hash: actualHash,
    error: '',
  };
}

module.exports = {
  MAX_MAP_BYTES,
  REPLAY_MAGIC,
  validMapName,
  percentEncodeMapName,
  normalizeHttpBaseUrl,
  hash64Hex,
  headOfReplay,
  extractReplayMapInfo,
  findMapFileInDir,
  writeFileAtomicSync,
  ensureMapAvailable,
};
