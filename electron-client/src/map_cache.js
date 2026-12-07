'use strict';

const crypto = require('crypto');
const fs = require('fs');
const path = require('path');

const WINDOWS_RESERVED_STEM_RE = /^(?:con|prn|aux|nul|com[1-9]|lpt[1-9])$/i;

const MAX_MAP_BYTES = 4 * 1024 * 1024; // 4 MiB (matches web/map_files.js)
const MAX_CATALOG_BYTES = 2 * 1024 * 1024; // 2 MiB hard cap for catalog.json
const MAX_THUMB_BYTES = 2 * 1024 * 1024; // 2 MiB hard cap per thumbnail
const THUMB_SIZE = 640; // unified 640x640 HD thumbnail resolution (shared with C++ --map-cache)
const MAX_THUMB_SIDE = 640;
const THUMB_QUOTA_MAX_BYTES = 256 * 1024 * 1024; // 256 MiB bounded LRU disk quota
const THUMB_QUOTA_MAX_FILES = 1000;
const DEFAULT_FETCH_TIMEOUT_MS = 25000;
const DEFAULT_FETCH_TRIES = 2;
const DEFAULT_RETRY_DELAY_MS = 400;
const REPLAY_MAGIC = [0x89, 0x41, 0x52, 0x50, 0x4c, 0x0d, 0x0a, 0x1a];
const PNG_SIGNATURE = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
const PNG_IEND = Buffer.from([0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82]);
const HEX_16_RE = /^[0-9a-f]{16}$/;
const STALE_PART_MS = 5 * 60 * 1000;
const inFlightThumbDownloads = new Map();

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
  if (cacheDir) {
    const mapsSubDir = path.join(cacheDir, 'maps');
    if (!searchDirs.includes(mapsSubDir) && fs.existsSync(mapsSubDir)) {
      searchDirs.push(mapsSubDir);
    }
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

/**
 * Normalize a 16-hex FNV-1a 64 hash string (lowercase, non-zero). Returns '' if invalid.
 */
function normalizeHash16(raw) {
  if (typeof raw !== 'string') return '';
  const clean = raw.trim().toLowerCase();
  if (!HEX_16_RE.test(clean) || /^0{16}$/.test(clean)) return '';
  return clean;
}

/**
 * Validate PNG signature, IHDR dimensions (1..maxSide), trailing IEND, and max byte size.
 */
function validatePngBuffer(buffer, maxSide, maxBytes) {
  const sideCap = Number.isInteger(maxSide) && maxSide >= 1 ? maxSide : MAX_THUMB_SIDE;
  const byteCap = Number.isInteger(maxBytes) && maxBytes >= 64 ? maxBytes : MAX_THUMB_BYTES;
  if (!buffer || typeof buffer.length !== 'number') {
    return { ok: false, width: 0, height: 0, error: 'Missing PNG buffer.' };
  }
  const buf = Buffer.isBuffer(buffer) ? buffer : Buffer.from(buffer);
  if (buf.length < 8 + 25 + 12 || buf.length > byteCap) {
    return { ok: false, width: 0, height: 0, error: `PNG size out of bounds (${buf.length} bytes).` };
  }
  if (!buf.subarray(0, 8).equals(PNG_SIGNATURE)) {
    return { ok: false, width: 0, height: 0, error: 'Invalid PNG signature.' };
  }
  const ihdrLen = buf.readUInt32BE(8);
  const ihdrTag = buf.subarray(12, 16).toString('ascii');
  if (ihdrLen !== 13 || ihdrTag !== 'IHDR') {
    return { ok: false, width: 0, height: 0, error: 'Missing PNG IHDR header.' };
  }
  const width = buf.readUInt32BE(16);
  const height = buf.readUInt32BE(20);
  if (width < 1 || height < 1 || width > sideCap || height > sideCap) {
    return { ok: false, width, height, error: `PNG dimensions ${width}x${height} exceed ${sideCap}x${sideCap}.` };
  }
  if (!buf.subarray(buf.length - 12).equals(PNG_IEND)) {
    return { ok: false, width, height, error: 'Truncated PNG (missing IEND).' };
  }
  return { ok: true, width, height, error: '' };
}

/**
 * Validate WebP RIFF/WEBP container header and byte cap.
 */
function validateWebpBuffer(buffer, maxBytes) {
  const byteCap = Number.isInteger(maxBytes) && maxBytes >= 32 ? maxBytes : MAX_THUMB_BYTES;
  if (!buffer || typeof buffer.length !== 'number') {
    return { ok: false, error: 'Missing WebP buffer.' };
  }
  const buf = Buffer.isBuffer(buffer) ? buffer : Buffer.from(buffer);
  if (buf.length < 16 || buf.length > byteCap) {
    return { ok: false, error: `WebP size out of bounds (${buf.length} bytes).` };
  }
  if (buf.subarray(0, 4).toString('ascii') !== 'RIFF' || buf.subarray(8, 12).toString('ascii') !== 'WEBP') {
    return { ok: false, error: 'Invalid WebP signature.' };
  }
  return { ok: true, error: '' };
}

/**
 * Compute FNV-1a 64 hash and byte size of a regular non-symlink local file within maxBytes.
 */
function computeFileHashAndSize(filePath, maxBytes) {
  const cap = Number.isInteger(maxBytes) && maxBytes > 0 ? maxBytes : MAX_MAP_BYTES;
  if (typeof filePath !== 'string' || !filePath.trim()) return { ok: false, hash: '', size: 0 };
  try {
    const st = fs.lstatSync(filePath);
    if (!st.isFile() || st.isSymbolicLink() || st.size <= 0 || st.size > cap) {
      return { ok: false, hash: '', size: 0 };
    }
    const bytes = fs.readFileSync(filePath);
    return { ok: true, hash: hash64Hex(bytes), size: bytes.length };
  } catch (_err) {
    return { ok: false, hash: '', size: 0 };
  }
}

function ensureRealCacheDirectory(dirPath, createIfMissing) {
  if (typeof dirPath !== 'string' || !dirPath.trim()) {
    return { ok: false, dir: '', realDir: '', error: 'Cache directory is not configured.' };
  }
  const resolved = path.resolve(dirPath);
  try {
    if (fs.existsSync(resolved)) {
      const lstat = fs.lstatSync(resolved);
      if (lstat.isSymbolicLink() || !lstat.isDirectory()) {
        return { ok: false, dir: resolved, realDir: '', error: 'Cache directory must be a regular directory, not a symlink.' };
      }
    } else if (createIfMissing) {
      fs.mkdirSync(resolved, { recursive: true });
      const lstat = fs.lstatSync(resolved);
      if (lstat.isSymbolicLink() || !lstat.isDirectory()) {
        return { ok: false, dir: resolved, realDir: '', error: 'Cache directory is not a regular directory.' };
      }
    } else {
      return { ok: false, dir: resolved, realDir: '', error: 'Cache directory does not exist.' };
    }
    return { ok: true, dir: resolved, realDir: fs.realpathSync(resolved), error: '' };
  } catch (err) {
    return {
      ok: false,
      dir: resolved,
      realDir: '',
      error: err && err.message ? err.message : String(err),
    };
  }
}

function ensureSafeSubdir(cacheDir, subName, createIfMissing) {
  const rootCheck = ensureRealCacheDirectory(cacheDir, createIfMissing);
  if (!rootCheck.ok) return rootCheck;
  if (!/^[a-z0-9_-]{1,32}$/i.test(subName)) {
    return { ok: false, dir: '', realDir: '', error: 'Invalid cache subdirectory name.' };
  }
  const subDir = path.resolve(rootCheck.dir, subName);
  const rootPrefix = rootCheck.dir.endsWith(path.sep) ? rootCheck.dir : rootCheck.dir + path.sep;
  if (!normalizePathForCompare(subDir).startsWith(normalizePathForCompare(rootPrefix))) {
    return { ok: false, dir: '', realDir: '', error: 'Subdirectory escapes cache directory.' };
  }
  try {
    if (fs.existsSync(subDir)) {
      const lstat = fs.lstatSync(subDir);
      if (lstat.isSymbolicLink() || !lstat.isDirectory()) {
        return { ok: false, dir: subDir, realDir: '', error: `Refusing symlinked cache subdirectory "${subName}".` };
      }
    } else if (createIfMissing) {
      fs.mkdirSync(subDir, { recursive: true });
    } else {
      return { ok: false, dir: subDir, realDir: '', error: 'Subdirectory does not exist.' };
    }
    const realSub = fs.realpathSync(subDir);
    const realRootPrefix = rootCheck.realDir.endsWith(path.sep) ? rootCheck.realDir : rootCheck.realDir + path.sep;
    if (!normalizePathForCompare(realSub).startsWith(normalizePathForCompare(realRootPrefix))) {
      return { ok: false, dir: subDir, realDir: '', error: 'Resolved cache subdirectory escapes cache root.' };
    }
    return { ok: true, dir: subDir, realDir: realSub, rootRealDir: rootCheck.realDir, error: '' };
  } catch (err) {
    return { ok: false, dir: subDir, realDir: '', error: err && err.message ? err.message : String(err) };
  }
}

function verifySafeTargetFile(targetPath, expectedRealParent) {
  try {
    if (!fs.existsSync(targetPath)) return { ok: true, exists: false, error: '' };
    const lstat = fs.lstatSync(targetPath);
    if (lstat.isSymbolicLink() || !lstat.isFile()) {
      return { ok: false, exists: true, error: 'Refusing to read/overwrite non-regular or symlinked cache file.' };
    }
    const realTarget = fs.realpathSync(targetPath);
    const parentPrefix = expectedRealParent.endsWith(path.sep) ? expectedRealParent : expectedRealParent + path.sep;
    if (!normalizePathForCompare(realTarget).startsWith(normalizePathForCompare(parentPrefix))) {
      return { ok: false, exists: true, error: 'Cache file escapes cache directory.' };
    }
    return { ok: true, exists: true, size: lstat.size, mtimeMs: lstat.mtimeMs, error: '' };
  } catch (err) {
    return { ok: false, exists: false, error: err && err.message ? err.message : String(err) };
  }
}

function getCatalogCachePath(cacheDir) {
  if (typeof cacheDir !== 'string' || !cacheDir.trim()) return '';
  return path.join(path.resolve(cacheDir), 'catalog.json');
}

/**
 * Load the last-good `/maps/all` JSON persisted in `<cacheDir>/catalog.json` (max 2 MiB, non-symlink).
 */
function loadCachedCatalog(cacheDir, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_CATALOG_BYTES;
  const dirCheck = ensureRealCacheDirectory(cacheDir, false);
  if (!dirCheck.ok) {
    return { ok: false, format: 0, maps: [], path: '', error: dirCheck.error };
  }
  const targetPath = path.join(dirCheck.dir, 'catalog.json');
  const fileCheck = verifySafeTargetFile(targetPath, dirCheck.realDir);
  if (!fileCheck.ok || !fileCheck.exists) {
    return { ok: false, format: 0, maps: [], path: targetPath, error: fileCheck.error || 'Catalog cache not found.' };
  }
  if (fileCheck.size <= 0 || fileCheck.size > maxBytes) {
    return { ok: false, format: 0, maps: [], path: targetPath, error: `Catalog cache size out of bounds (${fileCheck.size} bytes).` };
  }
  try {
    const raw = fs.readFileSync(targetPath, 'utf8');
    const parsed = JSON.parse(raw);
    if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed) || !Array.isArray(parsed.maps)) {
      return { ok: false, format: 0, maps: [], path: targetPath, error: 'Invalid catalog.json payload.' };
    }
    return {
      ok: true,
      format: Number.isInteger(parsed.format) ? parsed.format : 2,
      maps: parsed.maps,
      path: targetPath,
      bytes: fileCheck.size,
      mtimeMs: fileCheck.mtimeMs,
      error: '',
    };
  } catch (err) {
    return {
      ok: false,
      format: 0,
      maps: [],
      path: targetPath,
      error: err && err.message ? err.message : String(err),
    };
  }
}

/**
 * Atomically persist a `/maps/all` JSON payload to `<cacheDir>/catalog.json` (max 2 MiB, symlink-safe).
 */
function saveCachedCatalog(cacheDir, catalogPayload, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_CATALOG_BYTES;

  let parsed = null;
  let serialized = null;
  if (typeof catalogPayload === 'string' || Buffer.isBuffer(catalogPayload)) {
    const rawBuf = Buffer.isBuffer(catalogPayload) ? catalogPayload : Buffer.from(catalogPayload, 'utf8');
    if (rawBuf.length === 0 || rawBuf.length > maxBytes) {
      return { ok: false, path: '', bytes: 0, error: `Catalog payload size out of bounds (${rawBuf.length} bytes).` };
    }
    try {
      parsed = JSON.parse(rawBuf.toString('utf8'));
    } catch (_err) {
      return { ok: false, path: '', bytes: 0, error: 'Catalog payload is not valid JSON.' };
    }
    serialized = rawBuf;
  } else if (catalogPayload && typeof catalogPayload === 'object' && !Array.isArray(catalogPayload)) {
    parsed = catalogPayload;
  }
  if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed) || !Array.isArray(parsed.maps)) {
    return { ok: false, path: '', bytes: 0, error: 'Catalog payload must be an object with a maps array.' };
  }
  if (!serialized) {
    const normalized = {
      format: Number.isInteger(parsed.format) ? parsed.format : 2,
      maps: parsed.maps,
    };
    serialized = Buffer.from(JSON.stringify(normalized), 'utf8');
  }
  if (serialized.length === 0 || serialized.length > maxBytes) {
    return { ok: false, path: '', bytes: 0, error: `Catalog payload exceeds maximum size (${maxBytes} bytes).` };
  }

  const dirCheck = ensureRealCacheDirectory(cacheDir, true);
  if (!dirCheck.ok) {
    return { ok: false, path: '', bytes: 0, error: dirCheck.error };
  }
  const targetPath = path.join(dirCheck.dir, 'catalog.json');
  const targetCheck = verifySafeTargetFile(targetPath, dirCheck.realDir);
  if (!targetCheck.ok) {
    return { ok: false, path: targetPath, bytes: 0, error: targetCheck.error };
  }
  try {
    writeFileAtomicSync(targetPath, serialized);
    return { ok: true, path: targetPath, bytes: serialized.length, count: parsed.maps.length, error: '' };
  } catch (err) {
    return { ok: false, path: targetPath, bytes: 0, error: err && err.message ? err.message : String(err) };
  }
}

/**
 * Resolve content-addressed thumbnail path `<cacheDir>/thumbs/<16hex-hash>_<size>.<ext>`.
 * Returns '' if hash, size, or extension is invalid.
 */
function getThumbCachePath(cacheDir, hash16, size, ext) {
  if (typeof cacheDir !== 'string' || !cacheDir.trim()) return '';
  const cleanHash = normalizeHash16(hash16);
  if (!cleanHash) return '';
  const effectiveSize = size === undefined ? THUMB_SIZE : Number(size);
  if (!Number.isInteger(effectiveSize) || effectiveSize < 32 || effectiveSize > MAX_THUMB_SIDE) return '';
  const cleanExt = ext === undefined ? 'png' : String(ext).trim().toLowerCase();
  if (cleanExt !== 'png' && cleanExt !== 'webp') return '';
  return path.join(path.resolve(cacheDir), 'thumbs', `${cleanHash}_${effectiveSize}.${cleanExt}`);
}

/**
 * Look up a validated content-addressed thumbnail in `<cacheDir>/thumbs/<hash>_<size>.<ext>`.
 */
function findCachedThumb(cacheDir, hash16, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const cleanHash = normalizeHash16(hash16);
  const size = opts.size === undefined ? THUMB_SIZE : Number(opts.size);
  const ext = opts.ext === undefined ? 'png' : String(opts.ext).trim().toLowerCase();
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_THUMB_BYTES;
  const maxSide = Number.isInteger(opts.maxSide) && opts.maxSide >= 32 ? opts.maxSide : MAX_THUMB_SIDE;

  if (!cleanHash || !Number.isInteger(size) || size < 32 || size > maxSide || (ext !== 'png' && ext !== 'webp')) {
    return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
  }
  const subCheck = ensureSafeSubdir(cacheDir, 'thumbs', false);
  if (!subCheck.ok) {
    return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
  }
  const targetPath = path.join(subCheck.dir, `${cleanHash}_${size}.${ext}`);
  const fileCheck = verifySafeTargetFile(targetPath, subCheck.realDir);
  if (!fileCheck.ok || !fileCheck.exists || fileCheck.size <= 0 || fileCheck.size > maxBytes) {
    return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
  }
  try {
    const buf = fs.readFileSync(targetPath);
    if (ext === 'png') {
      const valid = validatePngBuffer(buf, maxSide, maxBytes);
      if (!valid.ok) return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
      if (opts.touch !== false) {
        const now = new Date();
        try { fs.utimesSync(targetPath, now, now); } catch (_err) {}
      }
      return { ok: true, path: targetPath, hash: cleanHash, width: valid.width, height: valid.height, bytes: buf.length, ext };
    }
    const valid = validateWebpBuffer(buf, maxBytes);
    if (!valid.ok) return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
    if (opts.touch !== false) {
      const now = new Date();
      try { fs.utimesSync(targetPath, now, now); } catch (_err) {}
    }
    return { ok: true, path: targetPath, hash: cleanHash, width: size, height: size, bytes: buf.length, ext };
  } catch (_err) {
    return { ok: false, path: '', hash: cleanHash, width: 0, height: 0, bytes: 0, ext };
  }
}

/**
 * Enforce bounded LRU disk quota (default 256 MiB / 1000 files) on `<cacheDir>/thumbs/`.
 * Evicts oldest-mtime regular files first; never follows symlinks.
 */
function enforceThumbCacheQuota(cacheDir, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const maxBytes =
    typeof opts.maxBytes === 'number' && Number.isFinite(opts.maxBytes) && opts.maxBytes > 0
      ? Math.floor(opts.maxBytes)
      : THUMB_QUOTA_MAX_BYTES;
  const maxFiles =
    typeof opts.maxFiles === 'number' && Number.isFinite(opts.maxFiles) && opts.maxFiles > 0
      ? Math.floor(opts.maxFiles)
      : THUMB_QUOTA_MAX_FILES;
  const keepPaths = new Set(
    Array.isArray(opts.keepPaths) ? opts.keepPaths.map((p) => normalizePathForCompare(path.resolve(p))) : []
  );

  const subCheck = ensureSafeSubdir(cacheDir, 'thumbs', false);
  if (!subCheck.ok) {
    return { ok: false, evicted: 0, remainingFiles: 0, remainingBytes: 0, error: subCheck.error };
  }

  let entries;
  try {
    entries = fs.readdirSync(subCheck.dir, { withFileTypes: true });
  } catch (err) {
    return { ok: false, evicted: 0, remainingFiles: 0, remainingBytes: 0, error: err && err.message ? err.message : String(err) };
  }

  const nowMs = Date.now();
  const files = [];
  let totalBytes = 0;

  for (const entry of entries) {
    if (entry.isSymbolicLink() || !entry.isFile()) continue;
    const full = path.join(subCheck.dir, entry.name);
    let st;
    try {
      st = fs.lstatSync(full);
    } catch (_err) {
      continue;
    }
    if (st.isSymbolicLink() || !st.isFile()) continue;
    if (entry.name.endsWith('.part')) {
      if (nowMs - st.mtimeMs > STALE_PART_MS) {
        try { fs.unlinkSync(full); } catch (_err) {}
      }
      continue;
    }
    if (!/\.(?:png|webp)$/i.test(entry.name)) continue;
    files.push({ path: full, name: entry.name, size: st.size, mtimeMs: st.mtimeMs });
    totalBytes += st.size;
  }

  let evicted = 0;
  if (files.length > maxFiles || totalBytes > maxBytes) {
    files.sort((a, b) => (a.mtimeMs !== b.mtimeMs ? a.mtimeMs - b.mtimeMs : a.name.localeCompare(b.name)));
    let remaining = files.length;
    for (const f of files) {
      if (remaining <= maxFiles && totalBytes <= maxBytes) break;
      if (keepPaths.has(normalizePathForCompare(f.path))) continue;
      try {
        fs.unlinkSync(f.path);
        evicted += 1;
        remaining -= 1;
        totalBytes = Math.max(0, totalBytes - f.size);
      } catch (_err) {}
    }
    return { ok: true, evicted, remainingFiles: remaining, remainingBytes: totalBytes, error: '' };
  }

  return { ok: true, evicted: 0, remainingFiles: files.length, remainingBytes: totalBytes, error: '' };
}

/**
 * Validate and atomically write a thumbnail into `<cacheDir>/thumbs/<hash>_<size>.<ext>`,
 * enforcing PNG/WebP bounds, symlink refusal, and bounded LRU quota.
 */
function writeCachedThumb(cacheDir, hash16, buffer, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const cleanHash = normalizeHash16(hash16);
  const size = opts.size === undefined ? THUMB_SIZE : Number(opts.size);
  const ext = opts.ext === undefined ? 'png' : String(opts.ext).trim().toLowerCase();
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_THUMB_BYTES;
  const maxSide = Number.isInteger(opts.maxSide) && opts.maxSide >= 32 ? opts.maxSide : MAX_THUMB_SIDE;

  if (!cleanHash) {
    return { ok: false, path: '', error: 'Invalid map hash for thumbnail cache.' };
  }
  if (!Number.isInteger(size) || size < 32 || size > maxSide) {
    return { ok: false, path: '', error: `Invalid thumbnail size "${size}".` };
  }
  if (ext !== 'png' && ext !== 'webp') {
    return { ok: false, path: '', error: `Unsupported thumbnail format "${ext}".` };
  }

  const buf = Buffer.isBuffer(buffer) ? buffer : Buffer.from(buffer || []);
  let width = size;
  let height = size;
  if (ext === 'png') {
    const check = validatePngBuffer(buf, maxSide, maxBytes);
    if (!check.ok) return { ok: false, path: '', error: check.error };
    width = check.width;
    height = check.height;
  } else {
    const check = validateWebpBuffer(buf, maxBytes);
    if (!check.ok) return { ok: false, path: '', error: check.error };
  }

  const subCheck = ensureSafeSubdir(cacheDir, 'thumbs', true);
  if (!subCheck.ok) {
    return { ok: false, path: '', error: subCheck.error };
  }
  const targetPath = path.join(subCheck.dir, `${cleanHash}_${size}.${ext}`);
  const fileCheck = verifySafeTargetFile(targetPath, subCheck.realDir);
  if (!fileCheck.ok) {
    return { ok: false, path: targetPath, error: fileCheck.error };
  }

  try {
    writeFileAtomicSync(targetPath, buf);
  } catch (err) {
    return { ok: false, path: targetPath, error: err && err.message ? err.message : String(err) };
  }

  const quota = enforceThumbCacheQuota(cacheDir, {
    maxBytes: opts.quotaMaxBytes,
    maxFiles: opts.quotaMaxFiles,
    keepPaths: [targetPath],
  });
  return {
    ok: true,
    path: targetPath,
    hash: cleanHash,
    width,
    height,
    bytes: buf.length,
    ext,
    evicted: quota.evicted || 0,
    error: '',
  };
}

/**
 * Download and atomically cache a 640x640 HD thumbnail under `<cacheDir>/thumbs/<hash>_640.png`
 * (shared layout with C++ `--map-cache`). Deduplicates concurrent fetches for the same key.
 */
async function ensureThumbCached(mapName, hash16, baseUrl, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const cacheDir = typeof opts.cacheDir === 'string' && opts.cacheDir.trim() ? path.resolve(opts.cacheDir) : '';
  const cleanHash = normalizeHash16(hash16);
  const size = opts.size === undefined ? THUMB_SIZE : Number(opts.size);
  const ext = opts.ext === undefined ? 'png' : String(opts.ext).trim().toLowerCase();
  const maxBytes = typeof opts.maxBytes === 'number' && opts.maxBytes > 0 ? opts.maxBytes : MAX_THUMB_BYTES;
  const maxSide = Number.isInteger(opts.maxSide) && opts.maxSide >= 32 ? opts.maxSide : MAX_THUMB_SIDE;
  const timeoutMs = typeof opts.timeoutMs === 'number' && opts.timeoutMs > 0 ? opts.timeoutMs : 12000;
  const fetchFn = typeof opts.fetchImpl === 'function' ? opts.fetchImpl : fetch;

  if (!validMapName(mapName)) {
    return { ok: false, source: 'invalid', path: '', downloaded: false, error: `Invalid map name "${String(mapName || '')}".` };
  }
  if (!cleanHash) {
    return { ok: false, source: 'invalid', path: '', downloaded: false, error: 'Invalid map hash.' };
  }
  if (!cacheDir) {
    return { ok: false, source: 'config', path: '', downloaded: false, error: 'Map cache directory is not configured.' };
  }

  if (!opts.force) {
    const hit = findCachedThumb(cacheDir, cleanHash, { size, ext, maxBytes, maxSide, touch: true });
    if (hit.ok) {
      return {
        ok: true,
        source: 'cache',
        path: hit.path,
        hash: cleanHash,
        width: hit.width,
        height: hit.height,
        bytes: hit.bytes,
        downloaded: false,
        error: '',
      };
    }
  }

  const cleanBase = normalizeHttpBaseUrl(baseUrl);
  if (!cleanBase) {
    return { ok: false, source: 'config', path: '', downloaded: false, error: 'Invalid map server URL.' };
  }

  const dedupeKey = `${normalizePathForCompare(cacheDir)}|${cleanHash}|${size}|${ext}`;
  if (!opts.force && inFlightThumbDownloads.has(dedupeKey)) {
    return inFlightThumbDownloads.get(dedupeKey);
  }

  const stem = mapName.slice(0, -4);
  const encodedStem = percentEncodeMapName(stem);
  const candidateUrls = [
    `${cleanBase}/maps/previews_3d/${encodedStem}.${ext}`,
    `${cleanBase}/maps/previews/${encodedStem}.${ext}`,
  ];

  const run = (async () => {
    let lastError = 'Could not download map thumbnail.';
    let lastStatus = 0;

    for (const url of candidateUrls) {
      const controller = new AbortController();
      const timer = setTimeout(() => controller.abort(), timeoutMs);
      try {
        const response = await fetchFn(url, {
          method: 'GET',
          cache: 'no-store',
          redirect: 'error',
          signal: controller.signal,
        });
        lastStatus = response.status || 0;
        if (!response.ok) {
          lastError = `Server returned HTTP ${lastStatus} for map thumbnail.`;
          if (lastStatus === 404 || lastStatus === 410) continue;
          break;
        }
        const body = await readResponseBytesBounded(response, maxBytes);
        if (!body.ok || !body.buffer) {
          lastError = body.error || 'Thumbnail download failed.';
          continue;
        }
        const saved = writeCachedThumb(cacheDir, cleanHash, body.buffer, {
          size,
          ext,
          maxBytes,
          maxSide,
          quotaMaxBytes: opts.quotaMaxBytes,
          quotaMaxFiles: opts.quotaMaxFiles,
        });
        if (!saved.ok) {
          lastError = saved.error || 'Thumbnail failed validation.';
          continue;
        }
        return {
          ok: true,
          source: 'downloaded',
          path: saved.path,
          hash: cleanHash,
          width: saved.width,
          height: saved.height,
          bytes: saved.bytes,
          downloaded: true,
          error: '',
        };
      } catch (err) {
        lastError = err && err.message ? err.message : String(err);
      } finally {
        clearTimeout(timer);
      }
    }

    return {
      ok: false,
      source: 'network',
      path: '',
      hash: cleanHash,
      status: lastStatus,
      downloaded: false,
      error: lastError,
    };
  })().finally(() => {
    inFlightThumbDownloads.delete(dedupeKey);
  });

  inFlightThumbDownloads.set(dedupeKey, run);
  return run;
}

module.exports = {
  MAX_MAP_BYTES,
  MAX_CATALOG_BYTES,
  MAX_THUMB_BYTES,
  THUMB_SIZE,
  MAX_THUMB_SIDE,
  THUMB_QUOTA_MAX_BYTES,
  THUMB_QUOTA_MAX_FILES,
  REPLAY_MAGIC,
  validMapName,
  percentEncodeMapName,
  normalizeHttpBaseUrl,
  normalizeHash16,
  hash64Hex,
  headOfReplay,
  extractReplayMapInfo,
  findMapFileInDir,
  writeFileAtomicSync,
  ensureMapAvailable,
  validatePngBuffer,
  validateWebpBuffer,
  computeFileHashAndSize,
  getCatalogCachePath,
  loadCachedCatalog,
  saveCachedCatalog,
  getThumbCachePath,
  findCachedThumb,
  enforceThumbCacheQuota,
  writeCachedThumb,
  ensureThumbCached,
};
