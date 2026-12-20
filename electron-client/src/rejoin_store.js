'use strict';

const crypto = require('crypto');
const fs = require('fs');
const path = require('path');

const REJOIN_MAX_AGE_MS = 3 * 60 * 60 * 1000;
const REJOIN_MAX_ENTRIES = 8;
const MAX_FILE_BYTES = 64 * 1024;
const ROOM_RE = /^[A-Za-z0-9_-]{1,32}$/;
const KEY_HEX_RE = /^[0-9a-fA-F]{32}$/;
const DIGITS_RE = /^[0-9]{1,12}$/;
const SHARD_WS_PATH_RE = /^\/ws(?:\/[a-z0-9_-]{1,32})?$/;

function extractShardWsPath(raw) {
  const text = typeof raw === 'string' ? raw.trim() : '';
  if (!text) return '/ws';
  if (text.startsWith('/')) {
    const clean = text.replace(/\/+$/, '') || '/ws';
    return SHARD_WS_PATH_RE.test(clean) ? clean : '/ws';
  }
  try {
    const parsed = new URL(text);
    const clean = parsed.pathname.replace(/\/+$/, '') || '/ws';
    return SHARD_WS_PATH_RE.test(clean) ? clean : '/ws';
  } catch (_err) {
    return '/ws';
  }
}

function isPrintableAscii(str, maxLen) {
  if (typeof str !== 'string' || str.length === 0 || str.length > maxLen) return false;
  for (let i = 0; i < str.length; i++) {
    const c = str.charCodeAt(i);
    if (c < 0x20 || c > 0x7e) return false;
  }
  return true;
}

function isValidRoomCode(room) {
  return typeof room === 'string' && ROOM_RE.test(room);
}

function normalizeSeatKeyHex(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  if (!KEY_HEX_RE.test(trimmed) || /^0+$/.test(trimmed)) return '';
  return trimmed.toLowerCase();
}

function isFreshAt(writtenMs, nowMs) {
  if (!Number.isFinite(writtenMs) || writtenMs < 0) return false;
  if (nowMs - writtenMs > REJOIN_MAX_AGE_MS) return false;
  if (writtenMs - nowMs > REJOIN_MAX_AGE_MS) return false;
  return true;
}

/**
 * Normalize a server URL (http/https/ws/wss) to canonical "ws(s)://host[:port]/path" for matching
 * between Electron settings.serverUrl, Hub active_match.server, and C++ FileRejoinStore entries.
 */
function normalizeRejoinServerUrl(raw, fallbackBaseUrl) {
  const text = typeof raw === 'string' ? raw.trim() : '';
  if (!text) {
    return fallbackBaseUrl ? normalizeRejoinServerUrl(fallbackBaseUrl, '') : '';
  }
  if (text.startsWith('/')) {
    if (!fallbackBaseUrl) return text;
    const base = normalizeRejoinServerUrl(fallbackBaseUrl, '');
    if (!base) return text;
    try {
      const u = new URL(base);
      u.pathname = text;
      u.search = '';
      u.hash = '';
      return u.toString();
    } catch (_err) {
      return text;
    }
  }
  let parsed;
  try {
    parsed = new URL(text);
  } catch (_err) {
    return text.toLowerCase();
  }
  if (parsed.username || parsed.password) return '';
  if (parsed.protocol === 'http:') parsed.protocol = 'ws:';
  else if (parsed.protocol === 'https:') parsed.protocol = 'wss:';
  else if (parsed.protocol !== 'ws:' && parsed.protocol !== 'wss:') return '';
  const cleanPath = parsed.pathname.replace(/\/+$/, '');
  parsed.pathname = cleanPath && cleanPath !== '/' ? cleanPath : '/ws';
  parsed.search = '';
  parsed.hash = '';
  return parsed.toString();
}

function serversMatch(entryServer, targetBaseUrl) {
  const normTarget = normalizeRejoinServerUrl(targetBaseUrl, '');
  if (!normTarget) return false;
  const normEntry = normalizeRejoinServerUrl(entryServer, targetBaseUrl);
  if (!normEntry) return false;
  if (normEntry === normTarget) return true;
  try {
    const uTarget = new URL(normTarget);
    const uEntry = new URL(normEntry);
    if (uTarget.protocol !== uEntry.protocol || uTarget.host !== uEntry.host) return false;
    if (uTarget.pathname === '/ws' && SHARD_WS_PATH_RE.test(uEntry.pathname)) return true;
  } catch (_err) {}
  return false;
}

function parseRejoinFileText(text, nowMs) {
  const now = Number.isFinite(nowMs) ? nowMs : Date.now();
  if (typeof text !== 'string' || !text) return [];
  const out = [];
  const lines = text.split('\n');
  for (let i = 0; i < lines.length; i++) {
    let line = lines[i];
    if (line.endsWith('\r')) line = line.slice(0, -1);
    if (!line) continue;
    const fields = [];
    let from = 0;
    for (;;) {
      const tab = line.indexOf('\t', from);
      if (tab === -1 || fields.length === 4) {
        fields.push(line.slice(from));
        break;
      }
      fields.push(line.slice(from, tab));
      from = tab + 1;
    }
    if (fields.length !== 5) continue;
    const server = fields[0];
    const room = fields[1];
    const seatStr = fields[2];
    const keyHex = normalizeSeatKeyHex(fields[3]);
    const secStr = fields[4];
    if (!isPrintableAscii(server, 255)) continue;
    if (!isValidRoomCode(room)) continue;
    if (!/^[0-3]$/.test(seatStr)) continue;
    if (!keyHex) continue;
    if (!DIGITS_RE.test(secStr)) continue;
    const writtenMs = Number(secStr) * 1000;
    if (!isFreshAt(writtenMs, now)) continue;
    out.push({
      server,
      room,
      seat: Number(seatStr),
      key: keyHex,
      writtenMs,
    });
  }
  out.sort((a, b) => b.writtenMs - a.writtenMs);
  if (out.length > REJOIN_MAX_ENTRIES) out.length = REJOIN_MAX_ENTRIES;
  return out;
}

function serializeRejoinEntries(entries) {
  if (!Array.isArray(entries) || entries.length === 0) return '';
  let out = '';
  for (const e of entries) {
    if (!e || typeof e !== 'object') continue;
    const keyHex = normalizeSeatKeyHex(e.key);
    if (!isPrintableAscii(e.server, 255) || !isValidRoomCode(e.room) || !Number.isInteger(e.seat) || e.seat < 0 || e.seat > 3 || !keyHex) {
      continue;
    }
    const sec = Math.max(0, Math.floor((Number(e.writtenMs) || 0) / 1000));
    out += `${e.server}\t${e.room}\t${e.seat}\t${keyHex}\t${sec}\n`;
  }
  return out;
}

function rejoinFilePathForSettings(settingsIniPath) {
  if (typeof settingsIniPath !== 'string' || !settingsIniPath.trim()) return '';
  return path.join(path.dirname(settingsIniPath), 'rejoin.txt');
}

function readRejoinFile(filePath, nowMs) {
  if (typeof filePath !== 'string' || !filePath) return [];
  try {
    if (!fs.existsSync(filePath)) return [];
    const fd = fs.openSync(filePath, 'r');
    try {
      const buf = Buffer.alloc(MAX_FILE_BYTES);
      const bytesRead = fs.readSync(fd, buf, 0, MAX_FILE_BYTES, 0);
      return parseRejoinFileText(buf.subarray(0, bytesRead).toString('utf8'), nowMs);
    } finally {
      fs.closeSync(fd);
    }
  } catch (_err) {
    return [];
  }
}

function writeRejoinFileAtomic(filePath, entries) {
  if (typeof filePath !== 'string' || !filePath) return false;
  try {
    if (!Array.isArray(entries) || entries.length === 0) {
      if (fs.existsSync(filePath)) {
        fs.unlinkSync(filePath);
      }
      return true;
    }
    const dir = path.dirname(filePath);
    if (!fs.existsSync(dir)) {
      fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
    }
    const text = serializeRejoinEntries(entries);
    if (!text) {
      if (fs.existsSync(filePath)) fs.unlinkSync(filePath);
      return true;
    }
    const tmp = `${filePath}.${crypto.randomBytes(4).toString('hex')}.tmp`;
    fs.writeFileSync(tmp, text, { encoding: 'utf8', mode: 0o600 });
    if (process.platform !== 'win32') {
      try { fs.chmodSync(tmp, 0o600); } catch (_err) {}
    }
    fs.renameSync(tmp, filePath);
    return true;
  } catch (_err) {
    return false;
  }
}

function putRejoinFileEntry(filePath, entry, nowMs) {
  const now = Number.isFinite(nowMs) ? nowMs : Date.now();
  if (!entry || typeof entry !== 'object') return false;
  const keyHex = normalizeSeatKeyHex(entry.key);
  if (!isPrintableAscii(entry.server, 255) || !isValidRoomCode(entry.room) || !Number.isInteger(entry.seat) || entry.seat < 0 || entry.seat > 3 || !keyHex) {
    return false;
  }
  const existing = readRejoinFile(filePath, now).filter(
    (e) => !(e.server === entry.server && e.room === entry.room && e.seat === entry.seat)
  );
  const next = [
    {
      server: entry.server,
      room: entry.room,
      seat: entry.seat,
      key: keyHex,
      writtenMs: Number.isFinite(entry.writtenMs) ? entry.writtenMs : now,
    },
    ...existing,
  ];
  next.sort((a, b) => b.writtenMs - a.writtenMs);
  if (next.length > REJOIN_MAX_ENTRIES) next.length = REJOIN_MAX_ENTRIES;
  return writeRejoinFileAtomic(filePath, next);
}

function removeRejoinFileEntry(filePath, filter, nowMs) {
  const now = Number.isFinite(nowMs) ? nowMs : Date.now();
  if (!filter || typeof filter !== 'object' || !isValidRoomCode(filter.room)) return false;
  const before = readRejoinFile(filePath, now);
  if (before.length === 0) return false;
  const targetKey = filter.key ? normalizeSeatKeyHex(filter.key) : '';
  const hasSeat = Number.isInteger(filter.seat) && filter.seat >= 0 && filter.seat <= 3;
  const after = before.filter((e) => {
    if (e.room !== filter.room) return true;
    if (hasSeat && e.seat !== filter.seat) return true;
    if (targetKey && e.key !== targetKey) return true;
    if (filter.server && !serversMatch(e.server, filter.server)) return true;
    return false;
  });
  if (after.length === before.length) return false;
  writeRejoinFileAtomic(filePath, after);
  return true;
}

module.exports = {
  REJOIN_MAX_AGE_MS,
  REJOIN_MAX_ENTRIES,
  isValidRoomCode,
  normalizeSeatKeyHex,
  normalizeRejoinServerUrl,
  extractShardWsPath,
  serversMatch,
  parseRejoinFileText,
  serializeRejoinEntries,
  rejoinFilePathForSettings,
  readRejoinFile,
  writeRejoinFileAtomic,
  putRejoinFileEntry,
  removeRejoinFileEntry,
};
