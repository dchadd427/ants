#!/usr/bin/env node
'use strict';

/**
 * Unified Local Dev Stack for Ants & Uncles Electron Client
 *
 * Usage:
 *   npm run dev          -> starts ants_server + proxy/hub on 127.0.0.1:8080 + Electron
 *   npm run dev:server   -> starts ants_server + proxy/hub on 127.0.0.1:8080 (no Electron)
 */

const crypto = require('crypto');
const fs = require('fs');
const http = require('http');
const https = require('https');
const net = require('net');
const path = require('path');
const { spawn, execFileSync } = require('child_process');
const { WebSocketServer } = require('ws');
const { validMapName, findMapFileInDir } = require('../src/map_cache');
const NameLetters = require('../../web/front/name_letters.js');
const BotNames = require('../../web/front/bot_names.js');
const { resolveBuildInfo } = require('./stamp_build_info');

const ELECTRON_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(ELECTRON_DIR, '..');

let cachedDevBuildInfo = null;
function getDevBuildInfo() {
  if (!cachedDevBuildInfo) {
    cachedDevBuildInfo = resolveBuildInfo({ cwd: REPO_ROOT });
  }
  return cachedDevBuildInfo;
}

function escapeHtmlAttr(val) {
  return String(val == null ? '' : val)
    .replace(/&/g, '&amp;')
    .replace(/"/g, '&quot;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;');
}

function stampDevLobbyHtml(html) {
  const info = getDevBuildInfo();
  let version = '';
  try {
    version = fs.readFileSync(path.join(REPO_ROOT, 'VERSION'), 'utf8').trim();
  } catch (_err) {}
  const attrs = [];
  if (version) attrs.push(`data-version="v${escapeHtmlAttr(version)}"`);
  if (info.buildId) attrs.push(`data-build="${escapeHtmlAttr(info.buildId)}"`);
  if (info.buildDate) attrs.push(`data-built="${escapeHtmlAttr(info.buildDate)}"`);
  if (info.buildNumber) attrs.push(`data-build-number="${escapeHtmlAttr(info.buildNumber)}"`);
  if (!attrs.length) return html;
  return html.replace('<header class="topnav">', `<header class="topnav" ${attrs.join(' ')}>`);
}

function loadEnvFile(filePath) {
  if (!fs.existsSync(filePath)) return;
  let content = '';
  try {
    content = fs.readFileSync(filePath, 'utf8');
  } catch (_err) {
    return;
  }
  for (const rawLine of content.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith('#')) continue;
    const eq = line.indexOf('=');
    if (eq <= 0) continue;
    const key = line.slice(0, eq).trim();
    if (!/^[A-Za-z_][A-Za-z0-9_]*$/.test(key)) continue;
    if (process.env[key] !== undefined && process.env[key] !== '') continue;
    let val = line.slice(eq + 1).trim();
    if ((val.startsWith('"') && val.endsWith('"')) || (val.startsWith("'") && val.endsWith("'"))) {
      val = val.slice(1, -1);
    }
    process.env[key] = val;
  }
}

loadEnvFile(path.join(ELECTRON_DIR, '.env.local'));
loadEnvFile(path.join(ELECTRON_DIR, '.env'));

const HOST = '127.0.0.1';
const LISTEN_HOST = process.env.ANTS_DEV_LISTEN_HOST || '127.0.0.1';
const PROXY_PORT = Number(process.env.ANTS_DEV_PORT || 8080);
const WEB_UPSTREAM_PORT = Number(process.env.ANTS_WEB_UPSTREAM_PORT || 8088);
const EXPLICIT_WEB_DIST_DIR = process.env.ANTS_WEB_DIST_DIR || '';
const TCP_PORT = 4001;
const WS_PORT = 4002;
const CTL_PORT = 4010;
const REPLAY_PORT = 4020;
const SUBMIT_PORT = 4030;

const MIME_TYPES = {
  '.html': 'text/html; charset=utf-8',
  '.css': 'text/css; charset=utf-8',
  '.js': 'application/javascript; charset=utf-8',
  '.webmanifest': 'application/manifest+json',
  '.json': 'application/json; charset=utf-8',
  '.png': 'image/png',
  '.webp': 'image/webp',
  '.jpg': 'image/jpeg',
  '.jpeg': 'image/jpeg',
  '.gif': 'image/gif',
  '.svg': 'image/svg+xml',
  '.ico': 'image/x-icon',
  '.wasm': 'application/wasm',
  '.data': 'application/octet-stream',
  '.txt': 'text/plain; charset=utf-8',
  '.xml': 'application/xml; charset=utf-8',
  '.zip': 'application/zip',
  '.woff2': 'font/woff2',
  '.ttf': 'font/ttf',
};

function hasLocalWebDist(distDir) {
  try {
    return fs.existsSync(path.join(distDir, 'play.html')) && fs.existsSync(path.join(distDir, 'index.wasm'));
  } catch (_err) {
    return false;
  }
}

function resolveWebDistDir(explicitDir, repoRoot) {
  const override = typeof explicitDir === 'string' ? explicitDir.trim() : '';
  if (override) return override;
  const rootDir = repoRoot || REPO_ROOT;
  const buildDist = path.join(rootDir, 'build_web', 'web_dist');
  if (hasLocalWebDist(buildDist)) return buildDist;
  const siteDist = path.join(rootDir, 'dist');
  if (hasLocalWebDist(siteDist)) return siteDist;
  return buildDist;
}

function checkWebDistStaleness(distDir) {
  try {
    const playPath = path.join(distDir, 'play.html');
    const wasmPath = path.join(distDir, 'index.wasm');
    if (!fs.existsSync(playPath) || !fs.existsSync(wasmPath)) return null;
    const distMtime = Math.min(fs.statSync(playPath).mtimeMs, fs.statSync(wasmPath).mtimeMs);
    const probes = [
      path.join(REPO_ROOT, 'web', 'shell.html'),
      path.join(REPO_ROOT, 'web', 'game_menu.js'),
      path.join(REPO_ROOT, 'src', 'ants_app', 'game_menu.cpp'),
      path.join(REPO_ROOT, 'src', 'ants_app', 'application_tutorial.cpp'),
    ];
    let newestPath = '';
    let newestMtime = distMtime;
    for (const p of probes) {
      if (!fs.existsSync(p)) continue;
      const mt = fs.statSync(p).mtimeMs;
      if (mt > newestMtime + 2000) {
        newestMtime = mt;
        newestPath = path.relative(REPO_ROOT, p);
      }
    }
    if (!newestPath) return null;
    return {
      stale: true,
      newestSource: newestPath,
      distTime: new Date(distMtime).toISOString(),
    };
  } catch (_err) {
    return null;
  }
}

// Incremental builds can update play.html and the flat files before the
// hashed copies are staged. Never serve another build under a stale hash.
const flatAssetHashes = new Map();
function matchingFlatAsset(distDir, pathname) {
  const match = /^\/assets\/([a-f0-9]{8})\/(index\.(?:js|wasm|data))$/.exec(pathname);
  if (!match) return null;
  const file = path.join(distDir, match[2]);
  const stat = fs.statSync(file);
  if (!stat.isFile()) return null;
  let entry = flatAssetHashes.get(file);
  if (!entry || entry.mtime !== stat.mtimeMs || entry.size !== stat.size) {
    const hash = crypto.createHash('sha256').update(fs.readFileSync(file)).digest('hex').slice(0, 8);
    entry = { mtime: stat.mtimeMs, size: stat.size, hash };
    flatAssetHashes.set(file, entry);
  }
  return entry.hash === match[1] ? file : null;
}

function serveWebDistRequest(req, res, pathname, parsedUrl, distDir) {
  if (req.method !== 'GET' && req.method !== 'HEAD') return false;
  let relPath = pathname;
  if (relPath === '/' || relPath === '/play' || relPath === '/play.html') {
    relPath = '/play.html';
  } else if (relPath === '/changelog' || relPath === '/legal' || relPath === '/mapmaker') {
    relPath = `${relPath}.html`;
  } else if (relPath.endsWith('/')) {
    relPath = `${relPath}index.html`;
  }
  let target = resolveSafeSubpath(distDir, relPath);
  if (!target) return false;
  try {
    const staged = fs.existsSync(target);
    if (!staged) target = matchingFlatAsset(distDir, relPath);
    if (!target || !fs.statSync(target).isFile()) return false;
    const ext = path.extname(target).toLowerCase();
    const contentType = MIME_TYPES[ext] || 'application/octet-stream';
    const acceptEnc = String(req.headers['accept-encoding'] || '').toLowerCase();
    const gzPath = `${target}.gz`;
    // A flat .gz sibling may still contain the previous build.
    const useGz = staged && acceptEnc.includes('gzip') && fs.existsSync(gzPath) && fs.statSync(gzPath).isFile();
    const servePath = useGz ? gzPath : target;
    const stat = fs.statSync(servePath);
    const headers = {
      'Content-Type': contentType,
      'Cache-Control': 'no-cache, must-revalidate',
      'Cross-Origin-Opener-Policy': 'same-origin',
      'Cross-Origin-Embedder-Policy': 'require-corp',
      'X-Content-Type-Options': 'nosniff',
      'Content-Length': stat.size,
    };
    if (useGz) {
      headers['Content-Encoding'] = 'gzip';
      headers['Vary'] = 'Accept-Encoding';
    }
    res.writeHead(200, headers);
    if (req.method === 'HEAD') {
      res.end();
      return true;
    }
    fs.createReadStream(servePath).pipe(res);
    return true;
  } catch (_err) {
    return false;
  }
}

function serveStaticFile(res, filePath) {
  try {
    if (!fs.existsSync(filePath) || !fs.statSync(filePath).isFile()) return false;
    const ext = path.extname(filePath).toLowerCase();
    const contentType = MIME_TYPES[ext] || 'application/octet-stream';
    const data = fs.readFileSync(filePath);
    if (path.basename(filePath) === 'sw.js') res.setHeader('Service-Worker-Allowed', '/');
    res.writeHead(200, {
      'Content-Type': contentType,
      'Cache-Control': 'no-cache, must-revalidate',
      'Content-Length': data.length,
    });
    res.end(data);
    return true;
  } catch (_err) {
    return false;
  }
}

function normalizePathForCompare(p) {
  return process.platform === 'win32' ? p.toLowerCase() : p;
}

function resolveSafeSubpath(baseDir, urlSubpath) {
  let decoded = '';
  try {
    decoded = decodeURIComponent(urlSubpath);
  } catch (_err) {
    return null;
  }
  if (!decoded || decoded.includes('\0') || decoded.includes('\\')) return null;
  const rel = decoded.replace(/^\/+/, '');
  if (!rel) return null;
  const segments = rel.split('/');
  if (segments.some((seg) => !seg || seg === '.' || seg === '..')) return null;
  const resolvedBase = path.resolve(baseDir);
  const full = path.resolve(resolvedBase, rel);
  const rootWithSep = resolvedBase.endsWith(path.sep) ? resolvedBase : resolvedBase + path.sep;
  if (
    normalizePathForCompare(full) !== normalizePathForCompare(resolvedBase) &&
    !normalizePathForCompare(full).startsWith(normalizePathForCompare(rootWithSep))
  ) {
    return null;
  }
  try {
    const realBase = fs.existsSync(resolvedBase) ? fs.realpathSync(resolvedBase) : resolvedBase;
    const realRootWithSep = realBase.endsWith(path.sep) ? realBase : realBase + path.sep;
    if (fs.existsSync(full)) {
      if (fs.lstatSync(full).isSymbolicLink()) return null;
      const realFull = fs.realpathSync(full);
      if (
        normalizePathForCompare(realFull) !== normalizePathForCompare(realBase) &&
        !normalizePathForCompare(realFull).startsWith(normalizePathForCompare(realRootWithSep))
      ) {
        return null;
      }
      return realFull;
    }
  } catch (_err) {
    return null;
  }
  return full;
}

/**
 * Resolve a GET /maps/files/<rawSubpath> request against local Community-Maps
 * and Original-Ants/Maps folders with strict percent-decoding, validMapName,
 * traversal rejection via resolveSafeSubpath, and exact or case-insensitive match.
 *
 * Returns:
 *   - { status: 'found', filePath, decoded }
 *   - { status: 'miss', decoded }    -> valid map name not on local disk (fall through to upstream ants_server)
 *   - { status: 'invalid' }          -> bad percent-encoding, traversal, or invalid map filename (return 404)
 */
function resolveLocalMapFile(rawUrlSubpath, communityDir, officialDir) {
  if (typeof rawUrlSubpath !== 'string' || !rawUrlSubpath) {
    return { status: 'invalid' };
  }
  let decoded = '';
  try {
    decoded = decodeURIComponent(rawUrlSubpath);
  } catch (_err) {
    return { status: 'invalid' };
  }
  if (!decoded || decoded.includes('\0') || decoded.includes('/') || decoded.includes('\\')) {
    return { status: 'invalid' };
  }
  if (!validMapName(decoded)) {
    return { status: 'invalid' };
  }

  const dirs = [
    communityDir || path.join(REPO_ROOT, 'Community-Maps'),
    officialDir || path.join(REPO_ROOT, 'Original-Ants', 'Maps'),
  ];
  for (const dir of dirs) {
    const exactTarget = resolveSafeSubpath(dir, rawUrlSubpath);
    if (exactTarget) {
      try {
        if (fs.existsSync(exactTarget) && fs.statSync(exactTarget).isFile()) {
          return { status: 'found', filePath: exactTarget, decoded };
        }
      } catch (_err) {}
    }
    const ciMatch = findMapFileInDir(dir, decoded);
    if (ciMatch) {
      const verified = resolveSafeSubpath(dir, encodeURIComponent(path.basename(ciMatch)));
      if (verified) {
        return { status: 'found', filePath: verified, decoded };
      }
    }
  }
  return { status: 'miss', decoded };
}

function extractPreview3DStem(rawName) {
  if (typeof rawName !== 'string') return '';
  let base = rawName.trim();
  if (!base || base.includes('\0') || base.includes('/') || base.includes('\\')) return '';
  base = base.replace(/\.(?:lvl|png|webp|jpg|jpeg)$/i, '');
  base = base.replace(/^preview_/i, '');
  return /^[A-Za-z0-9_-]{1,64}$/.test(base) ? base.toLowerCase() : '';
}

function resolvePreview3DMapName(decodedName) {
  if (typeof decodedName !== 'string') return '';
  const trimmed = decodedName.trim();
  if (!trimmed || trimmed.includes('\0') || trimmed.includes('/') || trimmed.includes('\\')) return '';
  if (validMapName(trimmed)) return trimmed;
  const withoutImgExt = trimmed.replace(/\.(?:png|webp|jpg|jpeg)$/i, '');
  if (validMapName(withoutImgExt)) return withoutImgExt;
  const withLvl = /\.lvl$/i.test(withoutImgExt) ? withoutImgExt : `${withoutImgExt}.lvl`;
  return validMapName(withLvl) ? withLvl : '';
}

let previewCache3DInstance = null;
let previewCache3DLoadAttempted = false;

function getPreviewCache3D(opts) {
  const customCache = opts && opts.previewCache;
  if (customCache) return customCache;
  if (previewCache3DInstance) return previewCache3DInstance;
  if (previewCache3DLoadAttempted) return null;
  previewCache3DLoadAttempted = true;
  try {
    const mod = require('../src/preview_cache_3d');
    if (mod && typeof mod.createPreviewCache3D === 'function') {
      previewCache3DInstance = mod.createPreviewCache3D({
        repoRoot: (opts && opts.repoRoot) || REPO_ROOT,
        cacheDir: (opts && opts.cacheDir) || path.join(REPO_ROOT, '.local-server', 'previews_3d'),
        size: 640,
        maxConcurrent: 1,
      });
    }
  } catch (_err) {
    previewCache3DInstance = null;
  }
  return previewCache3DInstance;
}

function closePreviewCache3D() {
  const inst = previewCache3DInstance;
  previewCache3DInstance = null;
  previewCache3DLoadAttempted = false;
  if (!inst) return;
  try {
    if (typeof inst.close === 'function') Promise.resolve(inst.close()).catch(() => {});
    else if (typeof inst.destroy === 'function') Promise.resolve(inst.destroy()).catch(() => {});
    else if (typeof inst.dispose === 'function') Promise.resolve(inst.dispose()).catch(() => {});
    else if (typeof inst.shutdown === 'function') Promise.resolve(inst.shutdown()).catch(() => {});
  } catch (_err) {}
}

function sendImmutableImageFile(req, res, filePath, contentType) {
  try {
    if (!fs.existsSync(filePath) || !fs.statSync(filePath).isFile()) return false;
    const data = fs.readFileSync(filePath);
    addCorsHeaders(req, res);
    res.writeHead(200, {
      'Content-Type': contentType || 'image/png',
      'Cache-Control': 'public, max-age=31536000, immutable',
      'Content-Length': data.length,
    });
    res.end(req.method === 'HEAD' ? undefined : data);
    return true;
  } catch (_err) {
    return false;
  }
}

async function servePreview3DRequest(req, res, rawUrlSubpath, opts) {
  const options = opts && typeof opts === 'object' ? opts : {};
  const official3DDir =
    options.official3DDir || path.join(options.repoRoot || REPO_ROOT, 'assets', 'ui_3d', 'map_previews_3d');

  const send404 = () => {
    addCorsHeaders(req, res);
    res.writeHead(404, {
      'Content-Type': 'text/plain; charset=utf-8',
      'Cache-Control': 'no-store',
    });
    res.end(req.method === 'HEAD' ? undefined : 'Not found');
    return true;
  };

  if (typeof rawUrlSubpath !== 'string' || !rawUrlSubpath) return send404();

  let decoded = '';
  try {
    decoded = decodeURIComponent(rawUrlSubpath);
  } catch (_err) {
    return send404();
  }
  if (!decoded || decoded.includes('\0') || decoded.includes('/') || decoded.includes('\\')) {
    return send404();
  }

  const requestedWebp = /\.webp$/i.test(decoded);

  // 1. Instant static serve for pre-rendered 640x640 official 3D PNG previews
  const stem = extractPreview3DStem(decoded);
  if (stem && !requestedWebp) {
    const staticFile = resolveSafeSubpath(official3DDir, `preview_${stem}.png`);
    if (staticFile && sendImmutableImageFile(req, res, staticFile, 'image/png')) {
      return true;
    }
  }

  // 2. On-demand cached 640x640 3D preview via preview_cache_3d.js
  const mapName = resolvePreview3DMapName(decoded);
  if (!mapName) return send404();

  const cache = getPreviewCache3D(options);
  if (cache && typeof cache.getOrRenderPreview === 'function') {
    try {
      const rendered = requestedWebp
        ? await cache.getOrRenderPreview(mapName, { format: 'webp' })
        : await cache.getOrRenderPreview(mapName);
      if (rendered && rendered.ok && typeof rendered.filePath === 'string' && rendered.filePath) {
        const ct = rendered.contentType || (requestedWebp ? 'image/webp' : 'image/png');
        if (sendImmutableImageFile(req, res, rendered.filePath, ct)) {
          return true;
        }
      }
      if (options.fallthroughOnMissing === true && rendered && rendered.code === 'MAP_NOT_FOUND') {
        return false;
      }
    } catch (_err) {
      // Fall through cleanly to 404 so client <img onerror> falls back to legacy 2D preview.
    }
  }

  return send404();
}

function serveLocalMapFileRequest(req, res, rawUrlSubpath, communityDir, officialDir) {
  const result = resolveLocalMapFile(rawUrlSubpath, communityDir, officialDir);
  if (result.status === 'invalid') {
    addCorsHeaders(req, res);
    res.writeHead(404, {
      'Content-Type': 'text/plain; charset=utf-8',
      'Cache-Control': 'no-store',
    });
    res.end('Not found');
    return true;
  }
  if (result.status === 'found') {
    try {
      const data = fs.readFileSync(result.filePath);
      addCorsHeaders(req, res);
      res.writeHead(200, {
        'Content-Type': 'application/octet-stream',
        'Cache-Control': 'no-cache, must-revalidate',
        'Content-Length': data.length,
      });
      res.end(req.method === 'HEAD' ? undefined : data);
      return true;
    } catch (_err) {
      return false;
    }
  }
  return false;
}

const SERVER_ONLY = process.argv.includes('--server-only');
const IS_WIN = process.platform === 'win32';
const COOKIE_NAME = 'ants_dev_user';
const OAUTH_STATE_COOKIE = 'ants_dev_oauth_state';
const ELECTRON_RELAUNCH_CODE = 42;
const MAX_CHAT_HISTORY = 50;
const DEV_PROFILES_PATH = path.join(REPO_ROOT, '.local-server', 'results', 'dev-profiles.json');

function getDiscordOAuthConfig() {
  const clientId = String(process.env.ANTS_HUB_DISCORD_CLIENT_ID || '').trim();
  const clientSecret = String(process.env.ANTS_HUB_DISCORD_CLIENT_SECRET || '').trim();
  const redirectUri =
    String(process.env.ANTS_HUB_DISCORD_REDIRECT_URI || '').trim() ||
    `http://${HOST}:${PROXY_PORT}/hub/callback`;
  const botToken = String(process.env.ANTS_HUB_DISCORD_BOT_TOKEN || '').trim();
  const guildId = String(process.env.ANTS_HUB_DISCORD_GUILD || '').trim().replace(/[^0-9]/g, '');
  const adminRoleId = String(process.env.ANTS_HUB_ROLE_ADMIN || '').trim().replace(/[^0-9]/g, '');
  const modRoleId = String(process.env.ANTS_HUB_ROLE_MOD || '').trim().replace(/[^0-9]/g, '');
  const ownerId = String(process.env.ANTS_HUB_OWNER || '').trim().replace(/[^0-9]/g, '');
  const rolesConfigured = Boolean((botToken && guildId && (adminRoleId || modRoleId)) || ownerId);
  return {
    enabled: Boolean(clientId && clientSecret),
    clientId,
    clientSecret,
    redirectUri,
    botToken,
    guildId,
    adminRoleId,
    modRoleId,
    ownerId,
    rolesConfigured,
  };
}

async function resolveDiscordRole(userId, cfg) {
  if (cfg.ownerId && userId === cfg.ownerId) return 'admin';
  if (cfg.botToken && cfg.guildId && (cfg.adminRoleId || cfg.modRoleId) && userId) {
    try {
      const res = await httpsRequestJson(
        `https://discord.com/api/v10/guilds/${cfg.guildId}/members/${userId}`,
        {
          method: 'GET',
          headers: {
            Authorization: `Bot ${cfg.botToken}`,
            Accept: 'application/json',
          },
        }
      );
      if (res.status === 200 && res.json && Array.isArray(res.json.roles)) {
        const roles = res.json.roles.map(String);
        if (cfg.adminRoleId && roles.includes(cfg.adminRoleId)) return 'admin';
        if (cfg.modRoleId && roles.includes(cfg.modRoleId)) return 'mod';
        return 'none';
      }
      if (res.status === 404) return 'none';
      console.warn(`[dev_stack] Discord role lookup returned HTTP ${res.status} — defaulting to none.`);
      return 'none';
    } catch (err) {
      console.warn('[dev_stack] Discord role lookup failed:', err && err.message ? err.message : String(err));
      return 'none';
    }
  }
  const fallback = String(process.env.ANTS_HUB_DEV_ROLE || 'none').trim().toLowerCase();
  if (fallback === 'admin' || fallback === 'mod' || fallback === 'none') return fallback;
  return 'none';
}

function httpsRequestJson(urlStr, options, bodyStr) {
  return new Promise((resolve, reject) => {
    const parsed = new URL(urlStr);
    const req = https.request(
      {
        hostname: parsed.hostname,
        port: parsed.port || 443,
        path: parsed.pathname + parsed.search,
        method: (options && options.method) || 'GET',
        headers: (options && options.headers) || {},
        timeout: 6000,
      },
      (res) => {
        const chunks = [];
        let total = 0;
        res.on('data', (chunk) => {
          total += chunk.length;
          if (total <= 65536) chunks.push(chunk);
        });
        res.on('end', () => {
          const text = Buffer.concat(chunks).toString('utf8');
          let json = null;
          try {
            json = JSON.parse(text);
          } catch (_err) {}
          resolve({ status: res.statusCode || 0, json, text });
        });
      }
    );
    req.on('timeout', () => {
      req.destroy(new Error('Discord request timed out'));
    });
    req.on('error', reject);
    if (bodyStr) req.write(bodyStr);
    req.end();
  });
}

// ---- Helpers ----------------------------------------------------------------

function findServerBinary() {
  const candidates = IS_WIN
    ? [
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Release', 'ants_server.exe'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'ants_server.exe'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Debug', 'ants_server.exe'),
      ]
    : [
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'ants_server'),
        path.join(REPO_ROOT, 'build', 'src', 'ants_server', 'Release', 'ants_server'),
      ];
  for (const candidate of candidates) {
    if (fs.existsSync(candidate)) return candidate;
  }
  return null;
}

function resolveMapsConfig() {
  const standaloneDir = path.join(REPO_ROOT, 'assets', 'maps');
  const officialDir = fs.existsSync(standaloneDir) ? standaloneDir : path.join(REPO_ROOT, 'Original-Ants', 'Maps');
  const communityDir = path.join(REPO_ROOT, 'Community-Maps');
  const hasOfficial = fs.existsSync(officialDir);
  const mapsDir = hasOfficial ? path.relative(REPO_ROOT, officialDir) : 'Community-Maps';
  let demoMap = 'TREASURE.LVL';
  if (!hasOfficial && fs.existsSync(communityDir)) {
    const first = fs.readdirSync(communityDir).find((f) => /\.lvl$/i.test(f));
    if (first) demoMap = first;
  }
  return { mapsDir, communityDir: 'Community-Maps', demoMap };
}

function parseCookies(header) {
  const out = {};
  if (!header || typeof header !== 'string') return out;
  for (const part of header.split(';')) {
    const idx = part.indexOf('=');
    if (idx <= 0) continue;
    const key = part.slice(0, idx).trim();
    const val = part.slice(idx + 1).trim();
    try {
      out[key] = decodeURIComponent(val);
    } catch (_err) {
      out[key] = val;
    }
  }
  return out;
}

function sanitizeRoomCode(raw) {
  if (typeof raw !== 'string') return '';
  const cleaned = raw.trim();
  return /^[A-Za-z0-9][A-Za-z0-9_-]{0,31}$/.test(cleaned) ? cleaned : '';
}

function sanitizeRoomColors(raw) {
  if (!Array.isArray(raw)) return null;
  const out = ['', '', '', ''];
  for (let i = 0; i < 4; i++) {
    const val = typeof raw[i] === 'string' ? raw[i].trim() : '';
    out[i] = /^#[0-9a-fA-F]{6}$/.test(val) ? val.toLowerCase() : '';
  }
  return out;
}

function sanitizeUsername(raw) {
  if (typeof raw !== 'string') return '';
  const cleaned = raw.replace(/[^\x20-\x7e]/g, '').trim().slice(0, 24);
  return cleaned;
}

function escapeHtml(text) {
  return String(text || '')
    .replace(/&/g, '&amp;')
    .replace(/</g, '&lt;')
    .replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;');
}

function isLoopbackOriginHost(hostname) {
  const h = String(hostname || '').trim().toLowerCase();
  return h === '127.0.0.1' || h === 'localhost' || h === '[::1]' || h === '::1';
}

function isLanOriginHost(hostname) {
  const h = String(hostname || '').trim().toLowerCase();
  if (/^(?:[a-z0-9-]+\.)+ts\.net$/.test(h)) return true;
  // URL.hostname has already normalized IPv4 addresses.
  if (/^100\.(?:6[4-9]|[7-9]\d|1[01]\d|12[0-7])\.\d+\.\d+$/.test(h)) return true;
  return /^(?:10\.\d{1,3}\.\d{1,3}\.\d{1,3}|192\.168\.\d{1,3}\.\d{1,3}|172\.(?:1[6-9]|2\d|3[01])\.\d{1,3}\.\d{1,3})$/.test(h);
}

function isAllowedDevOrigin(originHeader, req) {
  if (typeof originHeader !== 'string' || !originHeader.trim()) return false;
  let parsed;
  try {
    parsed = new URL(originHeader.trim());
  } catch (_err) {
    return false;
  }
  if (parsed.username || parsed.password) return false;
  const allowLan = LISTEN_HOST !== '127.0.0.1' &&
    LISTEN_HOST !== '::1' &&
    process.env.ANTS_DEV_ALLOW_LAN_ORIGINS === '1';
  if (parsed.protocol === 'https:' && allowLan) {
    // A TLS terminator can expose a different port from the local listener.
    const headers = req?.headers;
    const authority = headers?.['x-forwarded-host'] ?? headers?.host;
    if (typeof authority !== 'string') return false;
    const host = authority.trim().toLowerCase();
    return host === parsed.host || (!parsed.port && host === parsed.hostname + ':443');
  }
  if (parsed.protocol !== 'http:') return false;
  const expectedPort = String(
    (req && req.socket && Number.isInteger(req.socket.localPort) && req.socket.localPort > 0
      ? req.socket.localPort
      : PROXY_PORT)
  );
  const originPort = parsed.port || '80';
  if (originPort !== expectedPort) return false;
  if (isLoopbackOriginHost(parsed.hostname)) return true;
  return allowLan && isLanOriginHost(parsed.hostname);
}

function isSafeWebUpstreamPath(pathname) {
  if (typeof pathname !== 'string' || !pathname.startsWith('/')) return false;
  if (pathname.includes('\0') || pathname.includes('\\') || /(?:^|\/)\.\.(?:\/|$)/.test(pathname)) {
    return false;
  }
  if (
    pathname === '/' ||
    pathname === '/play' ||
    pathname === '/play.html' ||
    pathname === '/changelog' ||
    pathname === '/legal' ||
    pathname === '/mapmaker' ||
    pathname === '/mapmaker.html'
  ) {
    return true;
  }
  const ext = path.extname(pathname).toLowerCase();
  return Boolean(ext && (MIME_TYPES[ext] || ext === '.gz'));
}

function addCorsHeaders(req, res) {
  const origin = req && req.headers && typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
  res.setHeader('Vary', 'Origin');
  if (origin && isAllowedDevOrigin(origin, req)) {
    res.setHeader('Access-Control-Allow-Origin', origin);
    res.setHeader('Access-Control-Allow-Credentials', 'true');
    res.setHeader('Access-Control-Allow-Methods', 'GET, POST, OPTIONS');
    res.setHeader('Access-Control-Allow-Headers', 'Content-Type, Accept');
  }
}

function sendJson(req, res, statusCode, obj, extraHeaders) {
  addCorsHeaders(req, res);
  const body = JSON.stringify(obj);
  res.writeHead(statusCode, {
    'Content-Type': 'application/json; charset=utf-8',
    'Cache-Control': 'no-store',
    ...(extraHeaders || {}),
  });
  res.end(body);
}

function sendHtml(req, res, statusCode, html, extraHeaders) {
  addCorsHeaders(req, res);
  res.writeHead(statusCode, {
    'Content-Type': 'text/html; charset=utf-8',
    'Cache-Control': 'no-store',
    ...(extraHeaders || {}),
  });
  res.end(html);
}

function readRequestBody(req, maxBytes) {
  return new Promise((resolve) => {
    const chunks = [];
    let total = 0;
    req.on('data', (chunk) => {
      total += chunk.length;
      if (total <= maxBytes) chunks.push(chunk);
    });
    req.on('end', () => resolve(Buffer.concat(chunks).toString('utf8')));
    req.on('error', () => resolve(''));
  });
}

function readRequestBuffer(req, maxBytes, expectedLength, timeoutMs) {
  return new Promise((resolve) => {
    const chunks = [];
    let total = 0;
    let settled = false;
    const done = (result) => {
      if (settled) return;
      settled = true;
      if (timer) clearTimeout(timer);
      resolve(result);
    };
    const timer = setTimeout(() => {
      try { req.destroy(); } catch (_err) {}
      done({ ok: false, status: 400, error: 'body' });
    }, Number.isFinite(timeoutMs) && timeoutMs > 0 ? timeoutMs : 30000);
    req.on('data', (chunk) => {
      if (settled) return;
      total += chunk.length;
      if (total > maxBytes) {
        done({ ok: false, status: 413, error: 'big' });
        return;
      }
      chunks.push(chunk);
    });
    req.on('end', () => {
      if (settled) return;
      if (Number.isInteger(expectedLength) && total !== expectedLength) {
        done({ ok: false, status: 400, error: 'body' });
        return;
      }
      done({ ok: true, buffer: Buffer.concat(chunks, total) });
    });
    req.on('aborted', () => done({ ok: false, status: 400, error: 'body' }));
    req.on('error', () => done({ ok: false, status: 400, error: 'body' }));
  });
}

const DEV_IMG_MAX_UPLOAD_BYTES = 4 * 1024 * 1024;
const DEV_IMG_PENDING_TTL_MS = 10 * 60 * 1000;
const DEV_IMG_MAX_COUNT = 200;
const DEV_IMG_MAX_TOTAL_BYTES = 100 * 1024 * 1024;
const DEV_IMG_MAX_PENDING_PER_USER = 3;
const DEV_IMG_PATH_RE = /^\/hub\/img\/([0-9a-f]{32})(\.t)?\.(jpg|png|gif)$/;
const ADMIN_PAGE_CSP =
  "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; font-src 'self'; connect-src 'self'; form-action 'self'; base-uri 'none'; frame-ancestors 'none'";
const ADMIN_PAGE_PERMISSIONS =
  'camera=(), microphone=(), geolocation=(), payment=(), usb=(), interest-cohort=()';
const DEV_ADMIN_STATIC_ASSETS = new Set([
  '/admin.css',
  '/admin_analytics.css',
  '/admin_page.js',
  '/admin_bots.js',
  '/admin_rooms.js',
  '/admin_analytics.js',
  '/admin_map_pick.js',
  '/front/topnav.css',
]);
const DEV_HUB_ADMIN_READS = new Set(['me', 'bans', 'mutes', 'hidden', 'imagesoff', 'modlog', 'status']);
const DEV_HUB_ADMIN_POSTS = new Set(['ban', 'unban', 'mute', 'unmute', 'nopic', 'pic', 'noimages', 'images', 'del', 'analytics']);
const DEV_ADMIN_ACCOUNT_RE = /^[!-~]{1,40}$/;
const DEV_ADMIN_ID_SHAPED_RE = /^[0-9]{15,20}$/;
const DEV_ADMIN_REF_RE = /^[0-9a-f]{16}$/;
const DEV_GAME_VERSION = (() => {
  try {
    return fs.readFileSync(path.join(REPO_ROOT, 'VERSION'), 'utf8').trim() || '0.0.0-dev';
  } catch (_err) {
    return '0.0.0-dev';
  }
})();
const DEV_BUILD_DATE = new Date().toISOString().replace(/\.\d{3}Z$/, 'Z');
const DEV_BOT_ORIGINAL_MAPS = [
  { file: 'TINY.LVL', name: 'TINY', group: 'original', width: 20, height: 20, players: 4, minutes: 10, places: 1, playable: true, random: true, checked: true },
  { file: 'SMALL.LVL', name: 'SMALL', group: 'original', width: 31, height: 31, players: 4, minutes: 12, places: 1, playable: true, random: true, checked: true },
  { file: 'MEDIUM.LVL', name: 'MEDIUM', group: 'original', width: 40, height: 40, players: 4, minutes: 15, places: 1, playable: true, random: true, checked: true },
  { file: 'GAUNTLET.LVL', name: 'GAUNTLET', group: 'original', width: 60, height: 60, players: 4, minutes: 20, places: 1, playable: true, random: true, checked: true },
  { file: 'TREASURE.LVL', name: 'TREASURE', group: 'original', width: 60, height: 60, players: 4, minutes: 20, places: 1, playable: true, random: true, checked: true },
  { file: 'ISLANDS.LVL', name: 'ISLANDS', group: 'original', width: 60, height: 60, players: 4, minutes: 20, places: 1, playable: true, random: true, checked: true },
];

function renderDevAdminHtml() {
  const raw = fs.readFileSync(path.join(REPO_ROOT, 'web', 'admin.html'), 'utf8');
  return raw
    .replace(/@@GAME_VERSION@@/g, DEV_GAME_VERSION)
    .replace(/@@BUILD_ID@@/g, 'dev')
    .replace(/@@BUILD_DATE@@/g, DEV_BUILD_DATE);
}

function readJsonBodyStrict(req, maxBytes) {
  return new Promise((resolve) => {
    const chunks = [];
    let total = 0;
    let over = false;
    req.on('data', (chunk) => {
      if (over) return;
      total += chunk.length;
      if (total > maxBytes) {
        over = true;
        return;
      }
      chunks.push(chunk);
    });
    req.on('end', () => {
      if (over) {
        resolve({ ok: false, status: 413, error: 'body' });
        return;
      }
      const text = Buffer.concat(chunks).toString('utf8').trim();
      if (!text) {
        resolve({ ok: false, status: 400, error: 'bad' });
        return;
      }
      try {
        const parsed = JSON.parse(text);
        if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) {
          resolve({ ok: false, status: 400, error: 'bad' });
          return;
        }
        resolve({ ok: true, data: parsed });
      } catch (_err) {
        resolve({ ok: false, status: 400, error: 'bad' });
      }
    });
    req.on('error', () => resolve({ ok: false, status: 400, error: 'body' }));
  });
}

function buildDevAnalyticsReport(fromStr, toStr, startedSec, nowSec) {
  const dateRe = /^(\d{4})-(\d{2})-(\d{2})$/;
  const mf = dateRe.exec(String(fromStr || ''));
  const mt = dateRe.exec(String(toStr || ''));
  if (!mf || !mt) return null;
  const fromUtc = Date.UTC(+mf[1], +mf[2] - 1, +mf[3]);
  const toUtc = Date.UTC(+mt[1], +mt[2] - 1, +mt[3]);
  const fd = new Date(fromUtc);
  const td = new Date(toUtc);
  if (
    fd.getUTCFullYear() !== +mf[1] || fd.getUTCMonth() !== +mf[2] - 1 || fd.getUTCDate() !== +mf[3] ||
    td.getUTCFullYear() !== +mt[1] || td.getUTCMonth() !== +mt[2] - 1 || td.getUTCDate() !== +mt[3]
  ) {
    return null;
  }
  const dayCount = Math.round((toUtc - fromUtc) / 86400000) + 1;
  if (dayCount < 1 || dayCount > 400) return null;
  const days = [];
  for (let i = 0; i < dayCount; i++) {
    const d = new Date(fromUtc + i * 86400000);
    const day =
      d.getUTCFullYear() + '-' +
      String(d.getUTCMonth() + 1).padStart(2, '0') + '-' +
      String(d.getUTCDate()).padStart(2, '0');
    days.push({ day, visitors: 0, visits: 0, nt: 0, signups: 0, errors: 0, perf: {}, vers: {} });
  }
  return {
    from: fromStr,
    to: toStr,
    days,
    before: { visitors: 0, visits: 0, nt: 0, signups: 0, errors: 0 },
    lists: {
      visitors: 0,
      visits: 0,
      nt: 0,
      new: 0,
      returning: 0,
      countries: {},
      browsers: {},
      systems: {},
      devices: {},
      langs: {},
      widths: [0, 0, 0, 0, 0],
      entry: {},
      exit: {},
      refs: {},
      dur: [0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0],
      dur_mid: 0,
      dur_sum: 0,
    },
    errors: [],
    counter: {
      since: startedSec,
      now: nowSec,
      first_day: null,
      last_at: null,
      accepted_today: 0,
      refused_today: 0,
      crawlers_today: 0,
      dropped_today: 0,
      raw_days: 0,
      oldest_raw: null,
      geo: null,
    },
    untrusted: true,
    untrusted_fields: ['lists.refs', 'errors'],
  };
}

function parseImageBuffer(buf) {
  if (!Buffer.isBuffer(buf) || buf.length < 12) {
    return { ok: false, status: 415, error: 'type' };
  }
  let ext = '';
  let mime = '';
  let w = 0;
  let h = 0;
  let anim = false;
  let still = false;

  // PNG: \x89PNG\r\n\x1a\n
  if (
    buf[0] === 0x89 && buf[1] === 0x50 && buf[2] === 0x4e && buf[3] === 0x47 &&
    buf[4] === 0x0d && buf[5] === 0x0a && buf[6] === 0x1a && buf[7] === 0x0a
  ) {
    if (buf.length < 24 || buf.toString('ascii', 12, 16) !== 'IHDR') {
      return { ok: false, status: 422, error: 'bad' };
    }
    w = buf.readUInt32BE(16);
    h = buf.readUInt32BE(20);
    ext = 'png';
    mime = 'image/png';
    // Scan chunks before IDAT for acTL (animated PNG -> flattened still flag)
    let pos = 8;
    while (pos + 8 <= buf.length) {
      const len = buf.readUInt32BE(pos);
      const tag = buf.toString('ascii', pos + 4, pos + 8);
      if (tag === 'acTL') {
        still = true;
        break;
      }
      if (tag === 'IDAT' || tag === 'IEND') break;
      pos += 12 + len;
    }
  } else if (buf[0] === 0xff && buf[1] === 0xd8 && buf[2] === 0xff) {
    // JPEG
    ext = 'jpg';
    mime = 'image/jpeg';
    let pos = 2;
    while (pos + 1 < buf.length) {
      if (buf[pos] !== 0xff) {
        pos++;
        continue;
      }
      while (pos < buf.length && buf[pos] === 0xff) pos++;
      if (pos >= buf.length) break;
      const marker = buf[pos++];
      if (marker === 0xd9 || marker === 0xda) break;
      if (marker === 0x01 || (marker >= 0xd0 && marker <= 0xd8)) continue;
      if (pos + 2 > buf.length) break;
      const segLen = buf.readUInt16BE(pos);
      if (segLen < 2 || pos + segLen > buf.length) break;
      if (
        (marker >= 0xc0 && marker <= 0xc3) ||
        (marker >= 0xc5 && marker <= 0xc7) ||
        (marker >= 0xc9 && marker <= 0xcb) ||
        (marker >= 0xcd && marker <= 0xcf)
      ) {
        if (pos + 7 <= buf.length) {
          h = buf.readUInt16BE(pos + 3);
          w = buf.readUInt16BE(pos + 5);
        }
        break;
      }
      pos += segLen;
    }
  } else if (buf.toString('ascii', 0, 4) === 'GIF8') {
    // GIF87a / GIF89a
    const hdr = buf.toString('ascii', 0, 6);
    if ((hdr !== 'GIF87a' && hdr !== 'GIF89a') || buf.length < 13) {
      return { ok: false, status: 422, error: 'bad' };
    }
    w = buf.readUInt16LE(6);
    h = buf.readUInt16LE(8);
    ext = 'gif';
    mime = 'image/gif';
    const packed = buf[10];
    let pos = 13 + ((packed & 0x80) ? 3 * (1 << ((packed & 0x07) + 1)) : 0);
    let frames = 0;
    while (pos < buf.length) {
      const intro = buf[pos++];
      if (intro === 0x3b) break;
      if (intro === 0x2c) {
        frames++;
        if (frames > 100) return { ok: false, status: 422, error: 'frames' };
        if (pos + 9 > buf.length) break;
        const imgPacked = buf[pos + 8];
        pos += 9;
        if (imgPacked & 0x80) pos += 3 * (1 << ((imgPacked & 0x07) + 1));
        if (pos >= buf.length) break;
        pos++; // LZW min code size
        while (pos < buf.length) {
          const subLen = buf[pos++];
          if (subLen === 0) break;
          pos += subLen;
        }
      } else if (intro === 0x21) {
        if (pos >= buf.length) break;
        pos++; // extension label
        while (pos < buf.length) {
          const subLen = buf[pos++];
          if (subLen === 0) break;
          pos += subLen;
        }
      } else {
        break;
      }
    }
    anim = frames > 1;
  } else if (buf.toString('ascii', 0, 4) === 'RIFF' && buf.toString('ascii', 8, 12) === 'WEBP') {
    if (buf.length < 20) return { ok: false, status: 422, error: 'bad' };
    ext = 'png';
    mime = 'image/webp';
    const chunk = buf.toString('ascii', 12, 16);
    if (chunk === 'VP8 ' && buf.length >= 30 && buf[23] === 0x9d && buf[24] === 0x01 && buf[25] === 0x2a) {
      w = buf.readUInt16LE(26) & 0x3fff;
      h = buf.readUInt16LE(28) & 0x3fff;
    } else if (chunk === 'VP8L' && buf.length >= 25 && buf[20] === 0x2f) {
      const bits = buf.readUInt32LE(21);
      w = (bits & 0x3fff) + 1;
      h = ((bits >> 14) & 0x3fff) + 1;
    } else if (chunk === 'VP8X' && buf.length >= 30) {
      still = Boolean(buf[20] & 0x02);
      w = 1 + (buf[24] | (buf[25] << 8) | (buf[26] << 16));
      h = 1 + (buf[27] | (buf[28] << 8) | (buf[29] << 16));
    } else {
      return { ok: false, status: 422, error: 'bad' };
    }
  } else {
    return { ok: false, status: 415, error: 'type' };
  }

  if (!Number.isInteger(w) || !Number.isInteger(h) || w <= 0 || h <= 0) {
    return { ok: false, status: 422, error: 'bad' };
  }
  if (w > 8192 || h > 8192 || w * h > 24000000) {
    return { ok: false, status: 422, error: 'pixels' };
  }
  const scale = Math.min(1, 360 / Math.max(w, h));
  const tw = Math.max(1, Math.min(360, Math.round(w * scale)));
  const th = Math.max(1, Math.min(360, Math.round(h * scale)));
  return { ok: true, ext, mime, w, h, tw, th, anim, still };
}

function waitForPort(port, pathToProbe, timeoutMs) {
  const deadline = Date.now() + timeoutMs;
  return new Promise((resolve) => {
    function probe() {
      const req = http.get({ host: HOST, port, path: pathToProbe, timeout: 1000 }, (res) => {
        res.resume();
        resolve(true);
      });
      req.on('error', () => {
        if (Date.now() >= deadline) return resolve(false);
        setTimeout(probe, 200);
      });
      req.on('timeout', () => {
        req.destroy();
        if (Date.now() >= deadline) return resolve(false);
        setTimeout(probe, 200);
      });
    }
    probe();
  });
}

// ---- HTTP & WS Proxy --------------------------------------------------------

function proxyHttp(req, res, targetPort) {
  addCorsHeaders(req, res);
  const headers = { ...req.headers, host: `${HOST}:${targetPort}` };
  const upstream = http.request(
    {
      hostname: HOST,
      port: targetPort,
      path: req.url,
      method: req.method,
      headers,
    },
    (upRes) => {
      const outHeaders = { ...upRes.headers };
      delete outHeaders['access-control-allow-origin'];
      delete outHeaders['access-control-allow-credentials'];
      res.writeHead(upRes.statusCode || 502, outHeaders);
      upRes.pipe(res);
    }
  );
  upstream.on('error', (err) => {
    if (!res.headersSent) {
      sendJson(req, res, 502, { error: 'Upstream unavailable', detail: err.message });
    } else {
      res.end();
    }
  });
  req.pipe(upstream);
}

function proxyRawWebSocket(req, clientSocket, head, targetPort) {
  const upstream = net.connect(targetPort, HOST, () => {
    let raw = `${req.method} ${req.url} HTTP/${req.httpVersion}\r\n`;
    for (let i = 0; i < req.rawHeaders.length; i += 2) {
      const name = req.rawHeaders[i];
      const value = req.rawHeaders[i + 1];
      if (/^(cookie|authorization)$/i.test(name)) continue;
      if (name.toLowerCase() === 'host') {
        raw += `Host: ${HOST}:${targetPort}\r\n`;
      } else {
        raw += `${name}: ${value}\r\n`;
      }
    }
    raw += '\r\n';
    upstream.write(raw);
    if (head && head.length > 0) upstream.write(head);
    upstream.pipe(clientSocket);
    clientSocket.pipe(upstream);
  });

  const cleanup = () => {
    if (!upstream.destroyed) upstream.destroy();
    if (!clientSocket.destroyed) clientSocket.destroy();
  };
  upstream.on('error', cleanup);
  clientSocket.on('error', cleanup);
  upstream.on('close', cleanup);
  clientSocket.on('close', cleanup);
}

// ---- Local Dev Hub (JSON v1 Protocol + Dev Login) ---------------------------

const ALLOWED_REACTIONS = new Set(['\ud83d\udc4d', '\ud83d\udd25', '\ud83d\ude02', '\ud83d\udc1c', '\ud83c\udfc6', '\ud83d\udc80']);
const DEV_CLIENT_PLATFORMS = new Set(['web', 'web-mobile', 'electron-windows', 'electron-macos', 'electron-linux']);
const DEV_CLIENT_VER_RE = /^[0-9A-Za-z._-]{1,32}$/;
const DEV_REACTION_MAX_EMOJIS = 20;
const DEV_REACTION_KEYCAP_RE = /^[0-9#*]\ufe0f?\u20e3$/;
const DEV_REACTION_FLAG_RE = /^[\u{1F1E6}-\u{1F1FF}]{2}$/u;

function validDevReactionEmoji(raw) {
  if (typeof raw !== 'string' || !raw || raw.length > 32) return false;
  if (ALLOWED_REACTIONS.has(raw)) return true;
  if (/[\x00-\x20\x7f<>`"'\\]/.test(raw)) return false;
  if (DEV_REACTION_KEYCAP_RE.test(raw) || DEV_REACTION_FLAG_RE.test(raw)) return true;
  if (/[A-Za-z0-9]/.test(raw)) return false;
  if (!/\p{Extended_Pictographic}/u.test(raw)) return false;
  if (typeof Intl !== 'undefined' && typeof Intl.Segmenter === 'function') {
    const segs = Array.from(new Intl.Segmenter('en', { granularity: 'grapheme' }).segment(raw));
    if (segs.length !== 1) return false;
  }
  return true;
}

const MAX_REACTION_TRACKED_MESSAGES = 200;
const DEV_WS_MAX_PAYLOAD = 16384;
const DEV_SESSION_TTL_MS = 30 * 24 * 60 * 60 * 1000;
const DEV_DESKTOP_START_TTL_MS = 5 * 60 * 1000;
const DEV_DESKTOP_PICKUP_TTL_MS = 60 * 1000;
const DEV_DESKTOP_PENDING_MAX = 2000;
const DEV_NAME_PASS_TTL_S = 120;
const DEV_NICK_MIN = 3;
const DEV_NICK_MAX = 16;
const DEV_TAG_MIN = 2;
const DEV_TAG_MAX = 5;
const DEV_NICK_RAW_MAX = 64;
const DEV_NICK_WAIT_SECONDS = 86400;
const DEV_NICK_HOLD_SECONDS = 7 * 86400;
const HEX_32_RE = /^[0-9a-f]{32}$/;
const HEX_64_RE = /^[0-9a-f]{64}$/;
const BEARER_32_RE = /^Bearer ([0-9a-f]{32})$/;
const VALID_HERE_AT = new Set(['look', 'wait', 'play', 'watch']);
const HUB_ROOM_CODE_RE = /^[a-z0-9_-]{1,32}$/;
const HUB_RESERVED_WIN_RE = /^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/;

function validDevHubMapFile(value) {
  if (typeof value !== 'string' || value.length < 5 || value.length > 64) return false;
  if (value[0] === '.' || !/\.(?:lvl|LVL)$/.test(value)) return false;
  if (/[^ -~]/.test(value) || /[\/\\:*?"<>|]/.test(value)) return false;
  const stem = value.split('.')[0].trim().toUpperCase();
  return !HUB_RESERVED_WIN_RE.test(stem);
}

function parseDevHereFrame(msg) {
  if (!msg || typeof msg !== 'object') return null;
  const at = msg.at;
  if (typeof at !== 'string' || !VALID_HERE_AT.has(at)) return null;
  if ('pub' in msg && typeof msg.pub !== 'boolean') return null;
  if ('solo' in msg && typeof msg.solo !== 'boolean') return null;
  const n = msg.n === undefined ? null : msg.n;
  const ofVal = msg.of === undefined ? null : msg.of;
  const file = msg.map === undefined ? null : msg.map;
  const code = msg.code === undefined ? null : msg.code;
  const ping = msg.ping === undefined ? null : msg.ping;
  if (ping !== null && (!Number.isInteger(ping) || ping < 0 || ping > 9999)) return null;
  if (n !== null && (!Number.isInteger(n) || n < 0 || n > 4)) return null;
  if (ofVal !== null && (!Number.isInteger(ofVal) || ofVal < 1 || ofVal > 4)) return null;
  if (n !== null && ofVal !== null && n > ofVal) return null;
  if (file !== null && !validDevHubMapFile(file)) return null;
  if (code !== null && (typeof code !== 'string' || !HUB_ROOM_CODE_RE.test(code))) return null;

  const slot = Number.isInteger(msg.slot) && msg.slot > 0 ? msg.slot : 0;
  let here;
  if (at === 'look') {
    here = { at: 'look' };
  } else if (msg.pub !== true) {
    if (msg.pub === false) {
      here = { at, priv: true };
    } else if (at === 'play' && msg.solo === true) {
      here = { at: 'play', solo: true, ...(file !== null ? { map: file } : {}) };
    } else {
      here = { at };
    }
  } else if (at === 'watch') {
    here = { at: 'watch', pub: true, ...(file !== null ? { map: file } : {}) };
  } else if (at === 'play') {
    here = {
      at: 'play',
      pub: true,
      ...(file !== null ? { map: file } : {}),
      ...(n !== null ? { n } : {}),
      ...(slot > 0 ? { slot } : {}),
    };
  } else {
    here = {
      at: 'wait',
      pub: true,
      ...(file !== null ? { map: file } : {}),
      ...(n !== null ? { n } : {}),
      ...(ofVal !== null ? { of: ofVal } : {}),
      ...(slot > 0 ? { slot } : {}),
      ...(code !== null ? { code } : {}),
    };
  }
  return { here, ping };
}

const NICK_SIGNS = new Set([' ', '.', '_', '-', "'"]);
const NICK_FOLDED = {
  '\u2018': "'", '\u2019': "'", '\u02bc': "'",
  '\u2010': '-', '\u2011': '-', '\u2012': '-', '\u2013': '-', '\u2014': '-', '\u2015': '-',
};
const NICK_BLANKS_RE = /[\s\u00a0\u1680\u2000-\u200a\u2028\u2029\u202f\u205f\u3000]+/g;
const LOOKALIKE_DIGIT_MAP = { '0': 'o', '1': 'i', '3': 'e', '4': 'a', '5': 's', '7': 't', 'l': 'i' };
const SCRIPT_LOOKALIKE_PAIRS = [
  ['a', '\u0430\u0410\u03b1\u0391'], ['b', '\u0412\u0392\u042c\u044c'], ['c', '\u0441\u0421\u03f2\u03f9'],
  ['d', '\u0501\u0500\u00d0\u00f0\u0110\u0111'], ['e', '\u0435\u0415\u03b5\u0395\u0417\u0437'], ['f', '\u03dc\u03dd'],
  ['h', '\u043d\u041d\u04bb\u04ba\u0397\u0126\u0127'], ['i', '\u0456\u0406\u04cf\u04c0\u03b9\u0399\u0131'],
  ['j', '\u0458\u0408'], ['k', '\u043a\u041a\u03ba\u039a\u0138'], ['m', '\u043c\u041c\u039c'],
  ['n', '\u03b7\u039d\u043f\u014a\u014b'], ['o', '\u043e\u041e\u03bf\u039f\u00d8\u00f8'],
  ['p', '\u0440\u0420\u03c1\u03a1\u00de\u00fe'], ['q', '\u051b'], ['r', '\u0433\u0413\u0490\u0491'],
  ['s', '\u0455\u0405'], ['t', '\u0442\u0422\u03c4\u03a4\u0166\u0167'], ['u', '\u03bc\u03c5'],
  ['v', '\u0475\u0474\u03bd'], ['w', '\u051d\u03c9'], ['x', '\u0445\u0425\u03c7\u03a7'],
  ['y', '\u0443\u0423\u03a5\u03b3'], ['z', '\u0396'], ['l', '\u0141\u0142'],
  ['ae', '\u00c6\u00e6'], ['oe', '\u0152\u0153'], ['ss', '\u00df'],
];
const SCRIPT_LOOKALIKE_MAP = new Map();
for (const [latin, others] of SCRIPT_LOOKALIKE_PAIRS) {
  for (const ch of others) SCRIPT_LOOKALIKE_MAP.set(ch, latin);
}

function writtenForm(name) {
  const plain = String(name || '').normalize('NFKD').replace(/\p{M}+/gu, '');
  return plain.toLowerCase().replace(/[ ._'-]/g, '');
}

function squashNick(name) {
  const plain = String(name || '').normalize('NFKD').replace(/\p{M}+/gu, '');
  let mapped = '';
  for (const ch of plain) {
    mapped += SCRIPT_LOOKALIKE_MAP.get(ch) || ch;
  }
  const stripped = mapped.toLowerCase().replace(/[ ._'\u02bb\u02bc\u00b7-]/g, '');
  let out = '';
  for (let i = 0; i < stripped.length; i++) {
    const c = stripped[i];
    out += LOOKALIKE_DIGIT_MAP[c] || c;
  }
  return out;
}

const HUB_TEXT_RESERVED = ['mod', 'admin', 'moderator', 'administrator', 'system', 'server', 'staff', 'ants', 'ants.bot', 'hub', 'everyone', 'here'];
const NICK_RESERVED_EXTRA = ['owner', 'developer', 'dev', 'host', 'gm', 'guest', 'player', 'computer', 'anonymous', 'null', 'undefined', 'bot', 'bots', 'everyone', 'nobody', 'unknown'];
const TAG_RESERVED_EXTRA = ['owner', 'dev', 'devs', 'team', 'gm', 'host', 'guest', 'everyone', 'unknown'];
const HUB_TEXT_RESERVED_SET = new Set(HUB_TEXT_RESERVED);
const HUB_TEXT_RESERVED_SQUASHED = new Set(HUB_TEXT_RESERVED.map(squashNick));
const NICK_RESERVED_SQUASHED = new Set(NICK_RESERVED_EXTRA.map(squashNick));
const TAG_RESERVED_EXACT = new Set([...HUB_TEXT_RESERVED, ...TAG_RESERVED_EXTRA]);
const TAG_RESERVED_SQUASHED = new Set([...HUB_TEXT_RESERVED, ...TAG_RESERVED_EXTRA].map(squashNick));

const { wholeWords: RUDE_WHOLE_WORDS, insideWords: RUDE_INSIDE_WORDS } = (() => {
  const whole = new Set();
  const inside = [];
  const rudePath = path.join(REPO_ROOT, 'hub', 'rude_words.txt');
  try {
    if (fs.existsSync(rudePath)) {
      const content = fs.readFileSync(rudePath, 'utf8');
      for (const rawLine of content.split(/\r?\n/)) {
        const w = rawLine.trim();
        if (!w || w.startsWith('#')) continue;
        if (w.startsWith('=')) whole.add(writtenForm(w.slice(1)));
        else inside.push(writtenForm(w));
      }
    }
  } catch (_err) {}
  return { wholeWords: whole, insideWords: inside };
})();

function isRudeNick(name) {
  const forms = [writtenForm(name), squashNick(name)];
  for (const f of forms) {
    if (RUDE_WHOLE_WORDS.has(f)) return true;
    for (let i = 0; i < RUDE_INSIDE_WORDS.length; i++) {
      if (f.includes(RUDE_INSIDE_WORDS[i])) return true;
    }
  }
  return false;
}

function normalizeNickRaw(raw) {
  if (typeof raw !== 'string') return null;
  const pts = Array.from(raw);
  if (pts.length > DEV_NICK_RAW_MAX) return null;
  const nfc = raw.normalize('NFC');
  let folded = '';
  for (const ch of nfc) folded += NICK_FOLDED[ch] || ch;
  return folded.replace(NICK_BLANKS_RE, ' ').trim();
}

function checkCharsAndAlphabets(name, allowSigns) {
  const chars = Array.from(name);
  const alphabets = new Set();
  let otherBad = false;
  let hasLetter = false;
  for (let i = 0; i < chars.length; i++) {
    const ch = chars[i];
    const cp = ch.codePointAt(0);
    const alpha = NameLetters.alphabetOf(cp);
    if (alpha >= 0) {
      hasLetter = true;
      alphabets.add(alpha);
      continue;
    }
    if (cp >= 0x30 && cp <= 0x39) continue;
    if (allowSigns && NICK_SIGNS.has(ch)) continue;
    if (/\p{L}/u.test(ch)) return { why: 'script', chars, alphabets, hasLetter };
    otherBad = true;
  }
  if (otherBad) return { why: 'chars', chars, alphabets, hasLetter };
  return { why: null, chars, alphabets, hasLetter };
}

function isNickLetterOrDigit(ch) {
  const cp = ch.codePointAt(0);
  return (cp >= 0x30 && cp <= 0x39) || NameLetters.alphabetOf(cp) >= 0;
}

function checkNickRules(raw) {
  const name = normalizeNickRaw(raw);
  if (name === null) return { ok: false, why: 'long', nick: null };
  if (!name) return { ok: false, why: 'empty', nick: null };
  const scan = checkCharsAndAlphabets(name, true);
  if (scan.why) return { ok: false, why: scan.why, nick: null };
  if (scan.chars.length < DEV_NICK_MIN) return { ok: false, why: 'short', nick: null };
  if (scan.chars.length > DEV_NICK_MAX) return { ok: false, why: 'long', nick: null };
  if (scan.alphabets.size > 1) return { ok: false, why: 'alphabets', nick: null };
  if (!isNickLetterOrDigit(scan.chars[0]) || !isNickLetterOrDigit(scan.chars[scan.chars.length - 1])) {
    return { ok: false, why: 'chars', nick: null };
  }
  if (!scan.hasLetter) return { ok: false, why: 'chars', nick: null };
  for (let i = 0; i + 1 < scan.chars.length; i++) {
    if (NICK_SIGNS.has(scan.chars[i]) && NICK_SIGNS.has(scan.chars[i + 1])) {
      return { ok: false, why: 'chars', nick: null };
    }
  }
  const sq = squashNick(name);
  if (
    HUB_TEXT_RESERVED_SET.has(name.toLowerCase()) ||
    HUB_TEXT_RESERVED_SQUASHED.has(sq) ||
    NICK_RESERVED_SQUASHED.has(sq) ||
    /^guest[0-9]*$/.test(name.toLowerCase().replace(/[ ._'-]/g, ''))
  ) {
    return { ok: false, why: 'reserved', nick: null };
  }
  if (isRudeNick(name)) return { ok: false, why: 'rude', nick: null };
  return { ok: true, why: null, nick: name };
}

function checkTagRules(raw, nickname) {
  if (raw === null || raw === undefined || raw === '') {
    return { ok: true, why: null, tag: '' };
  }
  const tag = normalizeNickRaw(raw);
  if (tag === null) return { ok: false, why: 'long', tag: null };
  if (!tag) return { ok: true, why: null, tag: '' };
  const scan = checkCharsAndAlphabets(tag, false);
  if (scan.why) return { ok: false, why: scan.why, tag: null };
  if (scan.chars.length < DEV_TAG_MIN) return { ok: false, why: 'short', tag: null };
  if (scan.chars.length > DEV_TAG_MAX) return { ok: false, why: 'long', tag: null };
  if (scan.alphabets.size > 1) return { ok: false, why: 'alphabets', tag: null };
  const capitals = tag.toUpperCase();
  if (TAG_RESERVED_EXACT.has(capitals.toLowerCase())) {
    return { ok: false, why: 'reserved', tag: null };
  }
  if (TAG_RESERVED_SQUASHED.has(squashNick(capitals))) {
    return { ok: false, why: 'staff', tag: null };
  }
  if (isRudeNick(capitals)) {
    return { ok: false, why: 'rude', tag: null };
  }
  if (BotNames.isReservedBotName(`[${capitals}] ${nickname || 'Name'}`)) {
    return { ok: false, why: 'bot', tag: null };
  }
  return { ok: true, why: null, tag };
}

function formatShownNickTag(nick, tag) {
  return tag ? `[${tag}] ${nick}` : nick;
}

function sha256Hex(value) {
  return crypto.createHash('sha256').update(String(value), 'ascii').digest('hex');
}

function timingSafeHexEqual(a, b) {
  if (typeof a !== 'string' || typeof b !== 'string' || a.length !== b.length || a.length === 0) return false;
  try {
    return crypto.timingSafeEqual(Buffer.from(a, 'ascii'), Buffer.from(b, 'ascii'));
  } catch (_err) {
    return false;
  }
}

function makeNamePass(name, gateSecret, nowSec) {
  const secret = typeof gateSecret === 'string' ? gateSecret.trim() : '';
  const cleanName = typeof name === 'string' ? name : '';
  if (!secret || secret.length < 32 || !cleanName) return '';
  const key = crypto.createHmac('sha256', Buffer.from(secret, 'ascii')).update('ants-name-pass-v1', 'ascii').digest();
  const exp = (Number.isFinite(nowSec) ? Math.floor(nowSec) : Math.floor(Date.now() / 1000)) + DEV_NAME_PASS_TTL_S;
  const msg = Buffer.concat([
    Buffer.from('name1\0', 'ascii'),
    Buffer.from(String(exp), 'ascii'),
    Buffer.from('\0', 'ascii'),
    Buffer.from(cleanName, 'utf8'),
  ]);
  const mac = crypto.createHmac('sha256', key).update(msg).digest('hex').slice(0, 32);
  return `${exp}.${mac}`;
}

function createTokenBucket(burst, refillMs, nowFn) {
  let tokens = burst;
  let lastAt = nowFn();
  return {
    take(cost = 1) {
      const now = nowFn();
      if (now > lastAt && refillMs > 0) {
        tokens = Math.min(burst, tokens + (now - lastAt) / refillMs);
        lastAt = now;
      }
      if (tokens < cost) return false;
      tokens -= cost;
      return true;
    },
  };
}

function createRateMap(burst, refillMs, nowFn) {
  const buckets = new Map();
  return {
    take(key) {
      const k = String(key || 'unknown');
      let b = buckets.get(k);
      if (!b) {
        if (buckets.size >= 4096) {
          const first = buckets.keys().next().value;
          if (first !== undefined) buckets.delete(first);
        }
        b = createTokenBucket(burst, refillMs, nowFn);
        buckets.set(k, b);
      }
      return b.take(1);
    },
  };
}

function createAccountChatLimiter(opts, nowFn) {
  const burst = Number.isFinite(opts.chatBurst) ? opts.chatBurst : 10;
  const refillMs = Number.isFinite(opts.chatRefillMs) ? opts.chatRefillMs : 500;
  const dupWindowMs = Number.isFinite(opts.dupWindowMs) ? opts.dupWindowMs : 30000;
  const states = new Map(); // lowerUser -> { bucket, lastText, lastAt }
  return {
    check(user, text) {
      const key = String(user || '').toLowerCase();
      let st = states.get(key);
      if (!st) {
        st = { bucket: createTokenBucket(burst, refillMs, nowFn), lastText: '', lastAt: 0 };
        states.set(key, st);
      }
      const now = nowFn();
      const normText = typeof text === 'string' ? text.trim() : '';
      if (normText && dupWindowMs > 0 && st.lastText === normText && now - st.lastAt < dupWindowMs) {
        return 'duplicate';
      }
      if (!st.bucket.take(1)) {
        return 'rate';
      }
      if (normText) {
        st.lastText = normText;
        st.lastAt = now;
      }
      return 'ok';
    },
  };
}

const USER_CODE_ALPHABET = '23456789ABCDEFGHJKLMNPQRSTUVWXYZ';

function generateUserCode() {
  let raw = '';
  for (let i = 0; i < 8; i++) {
    raw += USER_CODE_ALPHABET[crypto.randomInt(USER_CODE_ALPHABET.length)];
  }
  return `${raw.slice(0, 4)}-${raw.slice(4)}`;
}

function normalizeLoopbackAddress(addr) {
  if (addr === '::1' || addr === '::ffff:127.0.0.1') return '127.0.0.1';
  return addr;
}

function clientAddressOf(req) {
  const peer = normalizeLoopbackAddress((req && req.socket && req.socket.remoteAddress) || '127.0.0.1');
  const isLoopbackPeer = peer === '127.0.0.1';
  if (process.env.ANTS_DEV_TRUST_PROXY === '1' && isLoopbackPeer) {
    const xca = req && req.headers ? req.headers['x-client-address'] : '';
    if (typeof xca === 'string' && xca.trim()) return normalizeLoopbackAddress(xca.trim().slice(0, 64));
  }
  return peer;
}

function safeOriginForRequest(req) {
  const host = req && req.headers && typeof req.headers.host === 'string' ? req.headers.host.trim() : '';
  if (/^(?:127\.0\.0\.1|localhost|\[::1\])(?::[0-9]{1,5})?$/i.test(host)) {
    return `http://${host}`;
  }
  return `http://${HOST}:${PROXY_PORT}`;
}

function sanitizeReplyTo(raw) {
  if (!raw || typeof raw !== 'object') return null;
  const rawAuthor = typeof raw.author === 'string' ? raw.author : (typeof raw.name === 'string' ? raw.name : '');
  const author = rawAuthor
    ? rawAuthor.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 32)
    : '';
  if (!author) return null;
  const text = typeof raw.text === 'string'
    ? raw.text.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 140)
    : '';
  const id = Number.isInteger(raw.id) && raw.id > 0 ? raw.id : null;
  return id ? { id, author, text } : { author, text };
}

function resolveAuthoritativeReplyTo(raw, history) {
  if (!raw || typeof raw !== 'object' || !Array.isArray(history)) return null;
  const targetId = raw.id;
  if (typeof targetId !== 'number' || !Number.isInteger(targetId) || targetId <= 0) return null;
  const target = history.find((entry) => entry && entry.id === targetId && !entry.sys);
  if (!target) return null;
  const author = String(target.who || target.name || '').replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 32);
  if (!author) return null;
  const rawText = typeof target.text === 'string' ? target.text.replace(/[\x00-\x1f]/g, ' ').trim() : '';
  let text = '';
  if (rawText) {
    text = rawText.length <= 140 ? rawText : `${rawText.slice(0, 139).trimEnd()}\u2026`;
  } else if (target.img) {
    text = '[image]';
  }
  return { id: targetId, author, text };
}

function parseSlashTargetArgs(argRest) {
  const s = String(argRest || '').trim();
  if (!s) return { target: '', rest: '' };
  if (s.startsWith('"')) {
    const endQuote = s.indexOf('"', 1);
    if (endQuote > 1) {
      return {
        target: s.slice(1, endQuote).trim(),
        rest: s.slice(endQuote + 1).trim(),
      };
    }
  }
  const spaceIdx = s.search(/\s/);
  if (spaceIdx === -1) return { target: s, rest: '' };
  return {
    target: s.slice(0, spaceIdx).trim(),
    rest: s.slice(spaceIdx + 1).trim(),
  };
}

function createDevHub(hubOpts) {
  const opts = hubOpts && typeof hubOpts === 'object' ? hubOpts : {};
  const roleOverrides = opts.roles && typeof opts.roles === 'object' ? opts.roles : null;
  const nowFn = typeof opts.now === 'function' ? opts.now : () => Date.now();
  const hubStartedAt = nowFn();
  const rawGraceSec =
    typeof opts.joinLeaveGraceSeconds === 'number'
      ? opts.joinLeaveGraceSeconds
      : Number(process.env.HUB_JOIN_LEAVE_GRACE_SECONDS ?? process.env.ANTS_HUB_JOIN_LEAVE_GRACE_SECONDS ?? 60);
  const hubJoinLeaveGraceSeconds = Number.isFinite(rawGraceSec) && rawGraceSec >= 0 ? Math.min(3600, Math.floor(rawGraceSec)) : 60;
  const rateOpts = opts.rateLimits && typeof opts.rateLimits === 'object' ? opts.rateLimits : {};
  const discordCfg = opts.discordCfg || getDiscordOAuthConfig();
  const cookieSecret =
    typeof opts.cookieSecret === 'string' && opts.cookieSecret.length >= 32
      ? opts.cookieSecret
      : crypto.randomBytes(32).toString('hex');
  const gateSecret =
    typeof opts.adminGateSecret === 'string' && opts.adminGateSecret.trim().length >= 32
      ? opts.adminGateSecret.trim()
      : (process.env.ANTS_ADMIN_GATE_SECRET || '').trim().length >= 32
      ? process.env.ANTS_ADMIN_GATE_SECRET.trim()
      : crypto.randomBytes(32).toString('hex');
  const wss = new WebSocketServer({ noServer: true, maxPayload: DEV_WS_MAX_PAYLOAD });
  const ipBans = new Map();
  const guestBans = new Map(); // address -> { until (ms, Infinity for permanent), ref, name }
  const accountKicks = new Map();
  const guestKicks = new Map();
  const gameSockets = new Map(); // live /ws sockets, including clients without a chat tab
  const clients = new Map(); // ws -> { id, user, sessionKey, here, colorRoom, pingMs, frames, strikes }
  const sessions = new Map(); // sha256(token) -> { user, exp, kind: 'web' | 'desktop' }
  const activeMatches = new Map(); // lower(user) -> { room, seat, seat_key, server, map, updated, expires }
  const ACTIVE_MATCH_TTL_SEC = 2100;
  const ACTIVE_MATCH_ROOM_RE = /^[A-Za-z0-9_-]{1,32}$/;
  const ACTIVE_MATCH_KEY_RE = /^[0-9a-f]{32}$/;

  function getActiveMatchForUser(user) {
    if (!user) return null;
    const key = String(user).toLowerCase();
    const rec = activeMatches.get(key);
    const nowSec = Math.floor(nowFn() / 1000);
    if (!rec || rec.expires <= nowSec) {
      activeMatches.delete(key);
      return null;
    }
    return {
      room: rec.room,
      seat: rec.seat,
      seat_key: rec.seat_key,
      server: rec.server,
      map: rec.map,
      updated: rec.updated,
      expires: rec.expires,
    };
  }

  function parseActiveMatchBody(rawText) {
    let data = null;
    try { data = JSON.parse(rawText || '{}'); } catch (_err) { return null; }
    if (!data || typeof data !== 'object' || Array.isArray(data)) return null;
    const room = typeof data.room === 'string' && ACTIVE_MATCH_ROOM_RE.test(data.room) ? data.room : '';
    const seat = Number.isInteger(data.seat) && data.seat >= 0 && data.seat <= 3 ? data.seat : -1;
    const keyRaw = typeof data.seat_key === 'string' ? data.seat_key.toLowerCase() : '';
    const seatKey = ACTIVE_MATCH_KEY_RE.test(keyRaw) && !/^0+$/.test(keyRaw) ? keyRaw : '';
    if (!room || seat < 0 || !seatKey) return null;
    const server = typeof data.server === 'string' ? data.server.trim().slice(0, 255) : '';
    const mapName = typeof data.map === 'string' ? data.map.trim().slice(0, 64) : '';
    return { room, seat, seat_key: seatKey, server, map: mapName };
  }
  const desktopCodes = new Map(); // sha256(loginCode) -> { exp, pollKey, userCode, addr }
  const desktopPolls = new Map(); // sha256(pollToken) -> { exp, codeKey, addr, done, token }
  const desktopConfirms = new Map(); // confirmToken -> { exp, codeKey, addr }
  const userSettingsByUser = new Map(); // lower(user) -> { settings, updated }
  const allowDevBypass =
    !discordCfg.enabled ||
    opts.allowDevBypass === true ||
    process.env.ANTS_ALLOW_DEV_LOGIN_BYPASS === '1';
  const chatLimiter = createAccountChatLimiter(rateOpts, nowFn);
  const rateDesktopStart = createRateMap(
    Number.isFinite(rateOpts.desktopStartBurst) ? rateOpts.desktopStartBurst : 10,
    Number.isFinite(rateOpts.desktopStartRefillMs) ? rateOpts.desktopStartRefillMs : 6000,
    nowFn
  );
  const rateDesktopPoll = createRateMap(
    Number.isFinite(rateOpts.desktopPollBurst) ? rateOpts.desktopPollBurst : 15,
    Number.isFinite(rateOpts.desktopPollRefillMs) ? rateOpts.desktopPollRefillMs : 1000,
    nowFn
  );
  const rateSession = createRateMap(
    Number.isFinite(rateOpts.sessionBurst) ? rateOpts.sessionBurst : 20,
    Number.isFinite(rateOpts.sessionRefillMs) ? rateOpts.sessionRefillMs : 3000,
    nowFn
  );
  const rateLogin = createRateMap(
    Number.isFinite(rateOpts.loginBurst) ? rateOpts.loginBurst : 10,
    Number.isFinite(rateOpts.loginRefillMs) ? rateOpts.loginRefillMs : 6000,
    nowFn
  );
  const frameBurst = Number.isFinite(rateOpts.frameBurst) ? rateOpts.frameBurst : 10;
  const frameRefillMs = Number.isFinite(rateOpts.frameRefillMs) ? rateOpts.frameRefillMs : 200;
  const maxViolations = Number.isFinite(rateOpts.violations) ? rateOpts.violations : 20;
  const violationWindowMs = Number.isFinite(rateOpts.violationWindowMs) ? rateOpts.violationWindowMs : 60000;
  const nameSaveLimiter = createRateMap(
    Number.isFinite(rateOpts.nameSaveBurst) ? rateOpts.nameSaveBurst : 3,
    Number.isFinite(rateOpts.nameSaveRefillMs) ? rateOpts.nameSaveRefillMs : 20000,
    nowFn
  );
  const profilesPath = opts.persistProfiles === false
    ? ''
    : (typeof opts.profilesPath === 'string' ? opts.profilesPath : DEV_PROFILES_PATH);
  const userProfiles = new Map(); // user -> { name, avatar, role, nick, tag, nickat }
  const nickHolds = new Map(); // squashed -> { ownerLower, casefold, expSec }
  try {
    if (profilesPath && fs.existsSync(profilesPath)) {
      const saved = JSON.parse(fs.readFileSync(profilesPath, 'utf8'));
      if (saved && typeof saved === 'object' && !Array.isArray(saved)) {
        for (const [k, v] of Object.entries(saved)) {
          if (v && typeof v.name === 'string') {
            userProfiles.set(k, {
              name: v.name,
              avatar: typeof v.avatar === 'string' ? v.avatar : '',
              role: typeof v.role === 'string' ? v.role : 'dev',
              nick: typeof v.nick === 'string' ? v.nick : '',
              tag: typeof v.tag === 'string' ? v.tag : '',
              nickat: Number.isFinite(v.nickat) ? Math.floor(v.nickat) : 0,
            });
          }
        }
      }
    }
  } catch (_err) {}

  function saveUserProfiles() {
    if (!profilesPath) return;
    try {
      fs.mkdirSync(path.dirname(profilesPath), { recursive: true });
      const obj = {};
      const nowSec = Math.floor(nowFn() / 1000);
      for (const [k, v] of userProfiles.entries()) {
        const nickfree = v.nick && v.nickat + DEV_NICK_WAIT_SECONDS > nowSec ? v.nickat + DEV_NICK_WAIT_SECONDS : 0;
        obj[k] = {
          name: v.name,
          avatar: v.avatar || '',
          role: v.role || 'dev',
          ...(v.nick ? { nick: v.nick, nickat: v.nickat || 0 } : {}),
          ...(v.nick && v.tag ? { tag: v.tag } : {}),
          ...(nickfree ? { nickfree } : {}),
        };
      }
      fs.writeFileSync(profilesPath, JSON.stringify(obj, null, 2), 'utf8');
    } catch (_err) {}
  }

  function getProfileForAccount(user) {
    if (!user) return null;
    if (userProfiles.has(user)) return userProfiles.get(user);
    const lower = String(user).toLowerCase();
    for (const [k, v] of userProfiles.entries()) {
      if (k.toLowerCase() === lower) return v;
    }
    return null;
  }

  function ensureProfileForAccount(user) {
    let profile = getProfileForAccount(user);
    if (!profile) {
      profile = { name: user, avatar: '', role: 'dev', nick: '', tag: '', nickat: 0 };
      userProfiles.set(user, profile);
    }
    return profile;
  }

  function effectiveDisplayNameOf(user) {
    if (!user) return '';
    const profile = getProfileForAccount(user);
    return (profile && profile.nick) ? profile.nick : user;
  }

  function effectiveTagOf(user) {
    if (!user) return '';
    const profile = getProfileForAccount(user);
    return (profile && profile.nick && profile.tag) ? profile.tag : '';
  }

  function findNickOwner(candidateNick, excludeUserLower) {
    const sq = squashNick(candidateNick);
    if (!sq) return null;
    const nowSec = Math.floor(nowFn() / 1000);
    for (const [acct, prof] of userProfiles.entries()) {
      if (!prof || !prof.nick) continue;
      const acctLower = acct.toLowerCase();
      if (excludeUserLower && acctLower === excludeUserLower) continue;
      if (squashNick(prof.nick) === sq) {
        return { ownerLower: acctLower, casefold: prof.nick.toLowerCase() };
      }
    }
    for (const [holdKey, hold] of nickHolds.entries()) {
      if (!hold || hold.expSec <= nowSec) {
        nickHolds.delete(holdKey);
        continue;
      }
      if (holdKey === sq && (!excludeUserLower || hold.ownerLower !== excludeUserLower)) {
        return { ownerLower: hold.ownerLower, casefold: hold.casefold };
      }
    }
    return null;
  }
  const oauthStates = new Map(); // state -> { exp, pollKey, desktop }
  let nextMsgId = 1;
  const chatHistory = [
    {
      id: nextMsgId++,
      who: 'System',
      name: 'System',
      text: 'Local Dev Hub connected (127.0.0.1:' + PROXY_PORT + ').',
      sys: true,
      at: Math.floor(nowFn() / 1000),
    },
  ];
  const messageReactions = new Map(); // msgId -> Map<emoji, Set<userName>>
  const hubStartedAtSec = Math.floor(nowFn() / 1000);
  const mutedUsers = new Map(); // lowercase name -> expiresAtMs
  const muteMeta = new Map(); // lowercase name -> { ref, name, until, by, by_name }
  const bannedUsers = new Set(); // lowercase name
  const banMeta = new Map(); // lowercase name -> { ref, name, at, by, by_name }
  const hiddenPictures = new Map(); // lowercase name -> { ref, name }
  const noimagesUsers = new Set(); // lowercase name
  const noimagesMeta = new Map(); // lowercase name -> { ref, name, at, by, by_name }
  const modlogEntries = []; // [{ at, action, actor, actor_name, target, target_name, detail }]
  const adminCsrfKey = crypto.createHmac('sha256', Buffer.from(gateSecret, 'ascii')).update('ants-admin-server-csrf-v1', 'ascii').digest();
  const hubCsrfKey = crypto.createHmac('sha256', Buffer.from(gateSecret, 'ascii')).update('ants-admin-csrf-v1', 'ascii').digest();
  const devBotRotationDefaults = {
    'highest-score': DEV_BOT_ORIGINAL_MAPS.map((m) => ({
      file: m.file, name: m.name, group: m.group, width: m.width, height: m.height,
      players: m.players, minutes: m.minutes, places: m.places, random: m.random, state: 'ok',
    })),
    '187': DEV_BOT_ORIGINAL_MAPS.filter((m) => m.file !== 'ISLANDS.LVL').map((m) => ({
      file: m.file, name: m.name, group: m.group, width: m.width, height: m.height,
      players: m.players, minutes: m.minutes, places: m.places, random: m.random, state: 'ok',
    })),
  };
  const devBotRotationLists = {
    'highest-score': devBotRotationDefaults['highest-score'].map((m) => ({ ...m })),
    '187': devBotRotationDefaults['187'].map((m) => ({ ...m })),
  };

  function accountRefOf(user) {
    if (!user) return '';
    return crypto.createHmac('sha256', gateSecret).update('ref:' + String(user).toLowerCase(), 'utf8').digest('hex').slice(0, 16);
  }

  // Mirror hub/admindoor.py and AdminGate. Never forward a browser-supplied
  // admin pass, login cookie or CSRF token to the loopback submissions API.
  async function proxyRooms(req, res, pathname, name, ref, role) {
    const key = label => crypto.createHmac('sha256', gateSecret).update(label).digest();
    const payload = { exp: Math.floor(nowFn() / 1000) + 60, name, ref, role, nonce: crypto.randomBytes(8).toString('hex') };
    const body = 'v1.' + Buffer.from(JSON.stringify(payload)).toString('base64url');
    const mac = crypto.createHmac('sha256', key('ants-admin-pass-v1')).update(body).digest('hex');
    const headers = { 'X-Ants-Admin-Pass': body + '.' + mac, 'X-Client-Address': clientAddressOf(req) };
    if (req.method === 'POST') {
      const parsed = await readJsonBodyStrict(req, 512);
      if (!parsed.ok || Object.keys(parsed.data).length) {
        sendJson(req, res, 400, { error: 'bad' });
        return;
      }
      headers['Content-Type'] = 'application/json';
      headers['X-Ants-Csrf'] = crypto.createHmac('sha256', key('ants-admin-csrf-server-v1'))
        .update('csrf1\0' + ref).digest('hex').slice(0, 32);
    }
    try {
      const upstream = await fetch('http://' + HOST + ':' + (opts.submitPort || SUBMIT_PORT) + pathname, {
        method: req.method, headers, body: req.method === 'POST' ? '{}' : undefined,
        redirect: 'error', signal: AbortSignal.timeout(5000),
      });
      sendJson(req, res, upstream.status, await upstream.json(), { 'X-Content-Type-Options': 'nosniff' });
    } catch {
      sendJson(req, res, 503, { error: 'rooms_off' });
    }
  }

  function makeAdminCsrf(sessionKey, ref) {
    return crypto.createHmac('sha256', adminCsrfKey).update(`csrf1\0${sessionKey}\0${ref}`, 'ascii').digest('hex');
  }

  function makeHubCsrf(sessionKey, ref) {
    return crypto.createHmac('sha256', hubCsrfKey).update(`csrf1\0${sessionKey}\0${ref}`, 'ascii').digest('hex');
  }

  function appendModlog(actorUser, action, targetUser, detail) {
    modlogEntries.unshift({
      at: Math.floor(nowFn() / 1000),
      action: String(action || ''),
      actor: actorUser ? accountRefOf(actorUser) : 'terminal',
      actor_name: actorUser || '',
      target: targetUser ? accountRefOf(targetUser) : '',
      target_name: targetUser || '',
      detail: detail !== undefined && detail !== null ? String(detail) : '',
    });
    if (modlogEntries.length > 500) modlogEntries.length = 500;
  }

  if (Array.isArray(opts.banned)) {
    for (const u of opts.banned) {
      if (typeof u === 'string' && u.trim()) {
        const clean = u.trim();
        const low = clean.toLowerCase();
        bannedUsers.add(low);
        banMeta.set(low, { ref: accountRefOf(clean), name: clean, at: hubStartedAtSec, by: 'command line', by_name: '' });
      }
    }
  }
  if (Array.isArray(opts.noimages)) {
    for (const u of opts.noimages) {
      if (typeof u === 'string' && u.trim()) {
        const clean = u.trim();
        const low = clean.toLowerCase();
        noimagesUsers.add(low);
        noimagesMeta.set(low, { ref: accountRefOf(clean), name: clean, at: hubStartedAtSec, by: 'command line', by_name: '' });
      }
    }
  }
  const runKeySecret = crypto.randomBytes(16).toString('hex');
  const pendingImages = new Map(); // 32hex -> { id, ownerLower, ownerName, x, mime, w, h, tw, th, anim, still, bytes, createdAt }
  const storedImages = new Map(); // 32hex -> { id, ownerLower, lineId, x, mime, w, h, tw, th, anim, bytes, createdAt }
  const roomColors = new Map(); // roomCode -> [hexOrEmpty x 4]
  const roomColorOwners = new Map(); // roomCode -> lowercase username
  let pinnedAnnouncement = null;
  let nextClientId = 1;
  let nextHereSeq = 0;

  function authorKeyOf(user) {
    if (!user) return '';
    return crypto.createHmac('sha256', runKeySecret).update(String(user).toLowerCase(), 'utf8').digest('hex').slice(0, 12);
  }

  function prunePendingImages() {
    const now = nowFn();
    for (const [id, entry] of pendingImages.entries()) {
      if (!entry || now - entry.createdAt >= DEV_IMG_PENDING_TTL_MS) {
        pendingImages.delete(id);
      }
    }
  }

  function getImageStoreUsage() {
    let count = pendingImages.size + storedImages.size;
    let bytes = 0;
    for (const entry of pendingImages.values()) bytes += entry && entry.bytes ? entry.bytes.length : 0;
    for (const entry of storedImages.values()) bytes += entry && entry.bytes ? entry.bytes.length : 0;
    return { count, bytes };
  }

  function deleteStoredImagesForLine(lineId, imgObj) {
    if (imgObj && typeof imgObj.n === 'string') {
      storedImages.delete(imgObj.n);
    }
    if (Number.isInteger(lineId) && lineId > 0) {
      for (const [id, entry] of storedImages.entries()) {
        if (entry && entry.lineId === lineId) storedImages.delete(id);
      }
    }
  }

  function signSessionToken(token) {
    const sig = crypto.createHmac('sha256', cookieSecret).update(token, 'ascii').digest('hex').slice(0, 32);
    return `${token}.${sig}`;
  }

  function createSessionForUser(user, kind) {
    const clean = sanitizeUsername(user);
    if (!clean) return '';
    const sessionKind = kind === 'desktop' ? 'desktop' : 'web';
    const token = crypto.randomBytes(16).toString('hex');
    const key = sha256Hex(token);
    const now = nowFn();
    // Enforce max 10 active sessions per user (matching prod hub/limits.py)
    const userKeys = [];
    for (const [k, v] of sessions.entries()) {
      if (v.exp <= now) {
        sessions.delete(k);
      } else if (v.user.toLowerCase() === clean.toLowerCase()) {
        userKeys.push(k);
      }
    }
    while (userKeys.length >= 10) {
      const oldKey = userKeys.shift();
      sessions.delete(oldKey);
    }
    sessions.set(key, { user: clean, exp: now + DEV_SESSION_TTL_MS, kind: sessionKind });
    return token;
  }

  function resolveSessionToken(token, expectedKind) {
    if (typeof token !== 'string' || !HEX_32_RE.test(token)) return null;
    const key = sha256Hex(token);
    const row = sessions.get(key);
    if (!row) return null;
    if (row.exp <= nowFn()) {
      sessions.delete(key);
      return null;
    }
    if (expectedKind && row.kind !== expectedKind) {
      return null;
    }
    return { user: row.user, sessionKey: key, kind: row.kind };
  }

  function resolveSignedCookie(rawCookieVal) {
    if (typeof rawCookieVal !== 'string' || !rawCookieVal) return null;
    const dot = rawCookieVal.indexOf('.');
    if (dot !== 32 || rawCookieVal.length !== 65) return null;
    const token = rawCookieVal.slice(0, 32);
    const sig = rawCookieVal.slice(33);
    if (!HEX_32_RE.test(token) || !HEX_32_RE.test(sig)) return null;
    const expected = crypto.createHmac('sha256', cookieSecret).update(token, 'ascii').digest('hex').slice(0, 32);
    if (!timingSafeHexEqual(sig, expected)) return null;
    return resolveSessionToken(token, 'web');
  }

  function extractBearerToken(req) {
    const raw = req && req.headers && typeof req.headers.authorization === 'string' ? req.headers.authorization.trim() : '';
    const m = BEARER_32_RE.exec(raw);
    return m ? m[1] : '';
  }

  function closeSessionSockets(sessionKey) {
    if (!sessionKey) return;
    for (const [key, pending] of reconnecting) {
      if (pending.info.sessionKey === sessionKey && cancelDeparture(key)) broadcastPresence();
    }
    for (const [peerWs, peerInfo] of clients.entries()) {
      if (peerInfo.sessionKey === sessionKey) {
        peerInfo.explicit = true;
        try { peerWs.close(1000, 'logged out'); } catch (_err) {}
      }
    }
  }

  function pruneDesktopHandoffs() {
    const now = nowFn();
    for (const [k, v] of desktopCodes.entries()) {
      if (v.exp <= now) desktopCodes.delete(k);
    }
    for (const [k, v] of desktopPolls.entries()) {
      if (v.exp <= now) {
        if (v.done && v.token) {
          sessions.delete(sha256Hex(v.token));
        }
        desktopPolls.delete(k);
        desktopCodes.delete(v.codeKey);
      }
    }
    for (const [k, v] of desktopConfirms.entries()) {
      if (!v || v.exp <= now) desktopConfirms.delete(k);
    }
    while (desktopConfirms.size > DEV_DESKTOP_PENDING_MAX) {
      const oldest = desktopConfirms.keys().next().value;
      if (oldest === undefined) break;
      desktopConfirms.delete(oldest);
    }
  }

  function buildPlayPayload(user, address) {
    if (!user) return undefined;
    if (restriction(user, address)) {
      return { name: null };
    }
    const display = effectiveDisplayNameOf(user);
    const tag = effectiveTagOf(user);
    const playName = formatShownNickTag(display, tag);
    const pass = makeNamePass(playName, gateSecret, Math.floor(nowFn() / 1000));
    return pass ? { name: playName, pass } : { name: playName };
  }

  function recordStrike(ws, info) {
    const now = nowFn();
    if (!info.strikes) info.strikes = [];
    info.strikes.push(now);
    const cutoff = now - violationWindowMs;
    while (info.strikes.length > 0 && info.strikes[0] < cutoff) {
      info.strikes.shift();
    }
    if (info.strikes.length >= maxViolations) {
      try { ws.close(1008, 'too many mistakes'); } catch (_err) {}
      return true;
    }
    return false;
  }

  function serializeReactions(msgId) {
    const byEmoji = messageReactions.get(msgId);
    if (!byEmoji || byEmoji.size === 0) return {};
    const out = {};
    for (const [emoji, users] of byEmoji.entries()) {
      if (users && users.size > 0) out[emoji] = Array.from(users);
    }
    return out;
  }

  function findSocketsForUser(targetName) {
    const lower = String(targetName || '').trim().toLowerCase();
    if (!lower) return [];
    const matched = [];
    for (const [peerWs, peerInfo] of clients.entries()) {
      if (!peerInfo.user) continue;
      if (
        peerInfo.user.toLowerCase() === lower ||
        effectiveDisplayNameOf(peerInfo.user).toLowerCase() === lower
      ) {
        matched.push([peerWs, peerInfo]);
      }
    }
    return matched;
  }

  function scrubDeletedReplyQuotes(deletedId) {
    for (const entry of chatHistory) {
      if (entry && entry.replyTo && entry.replyTo.id === deletedId) {
        delete entry.replyTo;
      }
    }
  }

  function recordAndBroadcastLine(opts) {
    const id = nextMsgId++;
    const at = Math.floor(nowFn() / 1000);
    const author = String(opts.who || opts.name || 'Player');
    const loginUser = typeof opts.u === 'string' && opts.u ? opts.u : author;
    const entry = {
      id,
      who: author,
      name: author,
      text: String(opts.text || ''),
      at,
    };
    if (opts.tag) entry.tag = opts.tag;
    if (opts.role) entry.role = opts.role;
    if (opts.mod) entry.mod = true;
    if (opts.sys) entry.sys = true;
    if (opts.emote) entry.emote = true;
    if (opts.replyTo) entry.replyTo = opts.replyTo;
    if (opts.k) entry.k = opts.k;
    if (opts.img) entry.img = opts.img;
    chatHistory.push(entry);
    if (chatHistory.length > MAX_CHAT_HISTORY) {
      const evicted = chatHistory.shift();
      if (evicted && evicted.img) {
        deleteStoredImagesForLine(evicted.id, evicted.img);
      }
    }
    const baseFrame = { t: 'line', ...entry };
    const encodedPublic = JSON.stringify(baseFrame);
    const encodedStaff = !entry.sys ? JSON.stringify({ ...baseFrame, u: loginUser }) : encodedPublic;
    for (const [peerWs, peerInfo] of clients.entries()) {
      if (peerWs.readyState === peerWs.OPEN) {
        try {
          const staff = Boolean(peerInfo && peerInfo.user && isMod(roleOfUser(peerInfo.user)));
          peerWs.send(staff ? encodedStaff : encodedPublic);
        } catch (_err) {}
      }
    }
    return entry;
  }

  function deliverWhisper(senderWs, senderInfo, targetRaw, textRaw, inviteCodeRaw, toGuestRaw) {
    if (!senderInfo.user) {
      sendWs(senderWs, { t: 'err', code: 'login' });
      recordStrike(senderWs, senderInfo);
      return;
    }
    const lowerSender = senderInfo.user.toLowerCase();
    if (bannedUsers.has(lowerSender)) {
      sendWs(senderWs, { t: 'err', code: 'banned' });
      return;
    }
    const muteExp = mutedUsers.get(lowerSender) || 0;
    if (muteExp > nowFn()) {
      sendWs(senderWs, { t: 'err', code: 'muted' });
      return;
    }
    const target = typeof targetRaw === 'string' ? targetRaw.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 32) : '';
    const toGuest = typeof toGuestRaw === 'string' ? toGuestRaw.trim() : '';
    const text = typeof textRaw === 'string' ? textRaw.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 280) : '';
    if ((!target && !toGuest) || !text) {
      sendWs(senderWs, { t: 'reply', c: 'w', r: 'usage', text: 'Usage: /w PLAYER MESSAGE' });
      return;
    }
    const rl = chatLimiter.check(senderInfo.user, `w:${(toGuest || target).toLowerCase()}:${text}`);
    if (rl !== 'ok') {
      sendWs(senderWs, { t: 'err', code: 'rate' });
      return;
    }
    const findGuest = (handleOrName) => {
      const m = /^(?:g|row:)(\d+)$/.exec(handleOrName);
      if (m) {
        const wantId = Number(m[1]);
        for (const [peerWs, peerInfo] of clients.entries()) {
          if (!peerInfo.user && (peerInfo.rowId === wantId || peerInfo.id === wantId)) return [peerWs, peerInfo];
        }
        return null;
      }
      const lower = handleOrName.toLowerCase();
      const matches = [];
      for (const [peerWs, peerInfo] of clients.entries()) {
        if (!peerInfo.user) {
          const gname = peerInfo.guestName || peerInfo.defaultGuestName || `Guest #${peerInfo.rowId || peerInfo.id}`;
          if (gname.toLowerCase() === lower) matches.push([peerWs, peerInfo]);
        }
      }
      return matches.length === 1 ? matches[0] : null;
    };

    let recipientSockets = [];
    let recipientName = '';
    let recipientGuestHandle = '';
    if (toGuest) {
      const g = findGuest(toGuest);
      if (!g) {
        sendWs(senderWs, { t: 'reply', c: 'w', r: 'nobody', text: 'That guest is not online right now.' });
        return;
      }
      recipientSockets = [g];
      recipientName = g[1].guestName || g[1].defaultGuestName || `Guest #${g[1].rowId || g[1].id}`;
      recipientGuestHandle = `g${g[1].rowId || g[1].id}`;
    } else {
      if (target.toLowerCase() === lowerSender) {
        sendWs(senderWs, { t: 'reply', c: 'w', r: 'self', text: 'You cannot whisper yourself.' });
        return;
      }
      recipientSockets = findSocketsForUser(target);
      if (!recipientSockets.length) {
        const g = findGuest(target);
        if (g) {
          recipientSockets = [g];
          recipientName = g[1].guestName || g[1].defaultGuestName || `Guest #${g[1].rowId || g[1].id}`;
          recipientGuestHandle = `g${g[1].rowId || g[1].id}`;
        }
      }
      if (!recipientSockets.length) {
        sendWs(senderWs, { t: 'reply', c: 'w', r: 'nobody', text: `${target} is not online right now.` });
        return;
      }
      if (!recipientName) recipientName = effectiveDisplayNameOf(recipientSockets[0][1].user);
    }
    const senderName = effectiveDisplayNameOf(senderInfo.user);
    const cleanInvite = sanitizeRoomCode(inviteCodeRaw);
    const payload = {
      t: 'whisper',
      id: nextMsgId++,
      from: senderName,
      to: recipientName,
      text,
      at: Math.floor(Date.now() / 1000),
    };
    if (recipientGuestHandle) payload.toGuest = recipientGuestHandle;
    if (cleanInvite) payload.inviteCode = cleanInvite;

    // Deliver strictly to sender sockets and recipient sockets — NEVER broadcast.
    const delivered = new Set();
    for (const [peerWs] of findSocketsForUser(senderInfo.user)) {
      if (!delivered.has(peerWs)) {
        delivered.add(peerWs);
        sendWs(peerWs, payload);
      }
    }
    if (!delivered.has(senderWs)) {
      delivered.add(senderWs);
      sendWs(senderWs, payload);
    }
    for (const [peerWs] of recipientSockets) {
      if (!delivered.has(peerWs)) {
        delivered.add(peerWs);
        sendWs(peerWs, payload);
      }
    }
  }

  const DEV_LOGIN_PRESETS = Object.freeze([
    Object.freeze({ user: 'DevAdmin', label: 'DevAdmin (Admin)', role: 'admin' }),
    Object.freeze({ user: 'DevMod', label: 'DevMod (Moderator)', role: 'mod' }),
    Object.freeze({ user: 'DevAlice', label: 'DevAlice (User)', role: 'none' }),
    Object.freeze({ user: 'DevBob', label: 'DevBob (User)', role: 'none' }),
  ]);

  function defaultDevPresetRole(user) {
    const lower = String(user || '').trim().toLowerCase();
    if (lower === 'devadmin') return 'admin';
    if (lower === 'devmod') return 'mod';
    return null;
  }

  function roleOfUser(user) {
    if (!user) return 'none';
    if (roleOverrides) {
      if (typeof roleOverrides[user] === 'string') return roleOverrides[user];
      const lower = String(user).toLowerCase();
      for (const [k, v] of Object.entries(roleOverrides)) {
        if (k.toLowerCase() === lower && typeof v === 'string') return v;
      }
    }
    const profile = getProfileForAccount(user);
    if (profile && typeof profile.role === 'string' && profile.role !== 'dev') return profile.role;
    const explicitFallback = String(opts.defaultRole || process.env.ANTS_HUB_DEV_ROLE || '').trim().toLowerCase();
    if (
      explicitFallback === 'owner' ||
      explicitFallback === 'admin' ||
      explicitFallback === 'mod' ||
      explicitFallback === 'none'
    ) {
      return explicitFallback;
    }
    const presetRole = defaultDevPresetRole(user);
    if (presetRole) return presetRole;
    return 'none';
  }

  function isAdmin(role) { return role === 'admin' || role === 'owner'; }
  function isMod(role) { return role === 'mod' || isAdmin(role); }
  function roleRankOf(role) {
    const r = String(role || '').toLowerCase();
    if (r === 'owner') return 3;
    if (r === 'admin') return 2;
    if (r === 'mod' || r === 'moderator') return 1;
    return 0;
  }

  function resolveModTarget(rawWord) {
    const word = String(rawWord || '').trim();
    if (!word) return { error: 'bad' };
    const lineMatch = /^#([1-9][0-9]*)$/.exec(word);
    if (lineMatch) {
      const lineId = Number(lineMatch[1]);
      const foundLine = chatHistory.find((entry) => entry && entry.id === lineId);
      if (!foundLine) return { error: 'bad' };
      if (foundLine.sys) return { error: 'power' };
      return { user: foundLine.who || foundLine.name || '' };
    }
    const rowMatch = /^row:([1-9][0-9]*)$/i.exec(word);
    if (rowMatch) {
      const targetId = Number(rowMatch[1]);
      const players = buildPlayersList();
      const found = players.find((p) => p && p.rowId === targetId && !p.guest);
      if (!found || !found.user) {
        return { error: 'who' };
      }
      return { user: found.user };
    }
    const lower = word.toLowerCase();
    for (const peerInfo of clients.values()) {
      if (
        peerInfo.user &&
        (peerInfo.user.toLowerCase() === lower || effectiveDisplayNameOf(peerInfo.user).toLowerCase() === lower)
      ) {
        return { user: peerInfo.user };
      }
    }
    for (const [name, prof] of userProfiles.entries()) {
      if (name.toLowerCase() === lower || (prof && prof.nick && prof.nick.toLowerCase() === lower)) {
        return { user: name };
      }
    }
    if (roleOverrides) {
      for (const name of Object.keys(roleOverrides)) {
        if (name.toLowerCase() === lower) return { user: name };
      }
    }
    for (let i = chatHistory.length - 1; i >= 0; i--) {
      const h = chatHistory[i];
      if (h && !h.sys && typeof h.who === 'string' && h.who.toLowerCase() === lower) {
        return { user: h.who };
      }
    }
    if (noimagesUsers.has(lower)) {
      return { user: word };
    }
    return { error: 'who' };
  }

  function pruneOAuthStates() {
    const now = nowFn();
    for (const [k, entry] of oauthStates.entries()) {
      if (!entry || entry.exp <= now) oauthStates.delete(k);
    }
    while (oauthStates.size > 500) {
      const oldest = oauthStates.keys().next().value;
      if (oldest === undefined) break;
      oauthStates.delete(oldest);
    }
  }

  function buildYouPayload(user) {
    if (!user) return null;
    const profile = getProfileForAccount(user);
    const resolvedRole = roleOfUser(user);
    const lower = String(user).toLowerCase();
    const imgState = noimagesUsers.has(lower) ? 'off' : 'on';
    const k = authorKeyOf(user);
    const nowSec = Math.floor(nowFn() / 1000);
    const hasNick = Boolean(profile && profile.nick);
    const nickAt = hasNick && Number.isFinite(profile.nickat) ? profile.nickat : 0;
    const nickFree = hasNick && nickAt + DEV_NICK_WAIT_SECONDS > nowSec ? nickAt + DEV_NICK_WAIT_SECONDS : 0;
    const tag = hasNick && profile.tag ? profile.tag : '';
    const displayName = hasNick ? profile.nick : (profile ? profile.name : user);
    return {
      name: displayName,
      role: resolvedRole,
      k,
      img: imgState,
      ...(profile && profile.avatar ? { avatar: profile.avatar } : {}),
      ...(hasNick ? { nick: profile.nick, nickat: nickAt } : {}),
      ...(nickFree ? { nickfree: nickFree } : {}),
      ...(tag ? { tag } : {}),
    };
  }

  function formatHubMapLabel(rawMap) {
    if (typeof rawMap !== 'string' || !rawMap.trim()) return '';
    const base = rawMap.trim().replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '');
    if (!base) return '';
    if (base === base.toUpperCase() && /^[A-Z0-9 _-]+$/.test(base)) {
      return base
        .toLowerCase()
        .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
    }
    return base;
  }

  const accountRowIds = new Map();
  let nextWhoRowId = 1;
  function rowIdForAccount(user) {
    const key = String(user || '').toLowerCase();
    let id = accountRowIds.get(key);
    if (!id) {
      id = nextWhoRowId++;
      accountRowIds.set(key, id);
    }
    return id;
  }
  function makeDefaultGuestName() {
    return `Guest ${100000 + crypto.randomInt(900000)}`;
  }
  function resolveDevGuestName(raw) {
    if (typeof raw !== 'string') return '';
    const trimmed = raw.trim();
    if (!trimmed) return '';
    if (/^Guest [1-9][0-9]{5}$/.test(trimmed)) return trimmed;
    const candidate = trimmed.replace(/\s+\(Guest\)$/i, '').trim();
    const checked = checkNickRules(candidate);
    if (!checked.ok) return '';
    if (findNickOwner(checked.nick, '')) return '';
    return `${checked.nick} (Guest)`;
  }

  // Only the display survives a short transport gap. Routing and moderation use live sockets.
  const reconnecting = new Map();
  function cancelDeparture(key) {
    const pending = reconnecting.get(key);
    if (!pending) return false;
    clearTimeout(pending.timer);
    return reconnecting.delete(key);
  }

  const heartbeat = setInterval(() => {
    for (const [ws, info] of clients) {
      if (ws.readyState !== 1) continue;
      if (info.awaitingPong) ws.terminate();
      else {
        info.awaitingPong = true;
        ws.ping();
      }
    }
  }, 25000);
  heartbeat.unref();

  function buildPlayersList() {
    const byName = new Map();
    const bestMeta = new Map();
    const bestPing = new Map();
    const serverPings = new Map();
    const guestEntries = [];
    const statePriority = { play: 2, wait: 2, watch: 1, look: 0 };

    const pending = Array.from(reconnecting.values(), entry => entry.info);
    for (const info of [...clients.values(), ...pending]) {
      const here = info.here && typeof info.here === 'object' ? info.here : { at: 'look' };
      const rawAt = typeof here.at === 'string' ? here.at.trim().toLowerCase() : 'look';

      let playerState = 'look';
      if (rawAt === 'play') playerState = 'play';
      else if (rawAt === 'wait') playerState = 'wait';
      else if (rawAt === 'watch') playerState = 'watch';

      if (!info.user) {
        const isPrivate = here.priv === true;
        let detail = 'Looking for a game';
        if (playerState === 'play') detail = isPrivate ? 'Private Match' : 'Playing';
        else if (playerState === 'watch') detail = 'Spectating';
        else if (playerState === 'wait') detail = isPrivate ? 'Private Lobby' : 'In Lobby';
        guestEntries.push({
          rowId: info.rowId,
          name: info.guestName || info.defaultGuestName,
          guest: true,
          role: 'none',
          at: playerState,
          state: playerState,
          ...(isPrivate ? { priv: true } : {}),
          ...(typeof (info.serverRttMs ?? info.pingMs) === 'number' ? { ping: info.serverRttMs ?? info.pingMs } : {}),
          detail,
        });
        continue;
      }

      const profile = userProfiles.get(info.user);
      const isPublic = here.pub === true;
      const isPrivate = here.priv === true;
      const isSolo = here.solo === true && !isPrivate && !isPublic;
      const mapLabel = !isPrivate && here.map ? formatHubMapLabel(here.map) : '';
      const slotNum = isPublic && Number.isInteger(here.slot) && here.slot > 0 ? here.slot : 0;

      let detail = 'Looking for a game';
      if (playerState === 'play') {
        if (isPrivate) detail = 'Private Match';
        else if (isSolo) detail = mapLabel ? `Playing Solo \u00b7 ${mapLabel}` : 'Playing Solo';
        else detail = mapLabel ? `Playing \u00b7 ${mapLabel}` : 'Playing';
      } else if (playerState === 'watch') {
        detail = mapLabel ? `Spectating \u00b7 ${mapLabel}` : 'Spectating';
      } else if (playerState === 'wait') {
        if (isPrivate) {
          detail = 'Private Lobby';
        } else if (slotNum > 0 && mapLabel) {
          detail = `Lobby #${slotNum} \u00b7 ${mapLabel}`;
        } else if (slotNum > 0) {
          detail = `Lobby #${slotNum}`;
        } else if (mapLabel) {
          detail = `In Lobby \u00b7 ${mapLabel}`;
        } else {
          detail = 'In Lobby';
        }
      }

      const displayName = effectiveDisplayNameOf(info.user);
      const displayTag = effectiveTagOf(info.user);
      const entry = {
        rowId: rowIdForAccount(info.user),
        user: info.user,
        name: displayName,
        ...(displayTag ? { tag: displayTag } : {}),
        role: roleOfUser(info.user),
        ...(profile && profile.avatar ? { avatar: profile.avatar } : {}),
        at: playerState,
        state: playerState,
        ...(isPublic ? { pub: true } : {}),
        ...(isPrivate ? { priv: true } : {}),
        ...(isSolo ? { solo: true } : {}),
        ...(!isPrivate && (isPublic || isSolo) && here.map ? { map: here.map } : {}),
        ...(isPublic && Number.isInteger(here.n) ? { n: here.n } : {}),
        ...(isPublic && playerState === 'wait' && Number.isInteger(here.of) ? { of: here.of } : {}),
        ...(slotNum > 0 ? { slot: slotNum } : {}),
        ...(isPublic && playerState === 'wait' && typeof here.code === 'string' && here.code ? { code: here.code } : {}),
        ...(typeof info.pingMs === 'number' ? { ping: info.pingMs } : {}),
        detail,
      };

      const nextPriority = statePriority[entry.state] || 0;
      const nextSeq = Number.isInteger(info.hereSeq) ? info.hereSeq : 0;
      const measured = serverPings.get(info.user);
      if (info.serverRttMs != null && (!measured || nextPriority > measured.priority ||
          (nextPriority === measured.priority && nextSeq > measured.seq))) {
        serverPings.set(info.user, { priority: nextPriority, seq: nextSeq, ping: info.serverRttMs });
      }
      const prevMeta = bestMeta.get(info.user);
      if (
        !prevMeta ||
        nextPriority > prevMeta.priority ||
        (nextPriority === prevMeta.priority && nextSeq > prevMeta.seq)
      ) {
        byName.set(info.user, entry);
        bestMeta.set(info.user, { priority: nextPriority, seq: nextSeq });
      }
      if (typeof info.pingMs === 'number') {
        const prevP = bestPing.get(info.user);
        const pSeq = Number.isInteger(info.pingSeq) ? info.pingSeq : nextSeq;
        if (!prevP || pSeq > prevP.seq) {
          bestPing.set(info.user, { seq: pSeq, ping: info.pingMs });
        }
      }
    }
    for (const [acct, entry] of byName.entries()) {
      if (serverPings.has(acct)) {
        entry.ping = serverPings.get(acct).ping;
      } else if (entry.ping === undefined) {
        const bp = bestPing.get(acct);
        if (bp) entry.ping = bp.ping;
      }
    }
    return Array.from(byName.values()).concat(guestEntries);
  }

  function sendWs(ws, payload) {
    if (ws.readyState === ws.OPEN) {
      try {
        ws.send(JSON.stringify(payload));
      } catch (_err) {}
    }
  }

  function broadcast(payload) {
    const encoded = JSON.stringify(payload);
    for (const ws of clients.keys()) {
      if (ws.readyState === ws.OPEN) {
        try {
          ws.send(encoded);
        } catch (_err) {}
      }
    }
  }

  function buildWhoPayload(players, includeStaffMeta = false) {
    let guests = 0;
    const clientByRowId = new Map();
    const clientByUser = new Map();
    for (const info of clients.values()) {
      if (!info.user) {
        guests++;
        if (includeStaffMeta && info.clientPlatform && Number.isInteger(info.rowId)) {
          clientByRowId.set(info.rowId, { client: info.clientPlatform, ver: info.clientVer || '' });
        }
      } else if (info.clientPlatform && !clientByUser.has(info.user.toLowerCase())) {
        clientByUser.set(info.user.toLowerCase(), { client: info.clientPlatform, ver: info.clientVer || '' });
      }
    }
    const rows = players.map((p, idx) => {
      const rowId = Number.isInteger(p.rowId) && p.rowId > 0 ? p.rowId : idx + 1;
      const staffClient = includeStaffMeta
        ? (p.guest ? clientByRowId.get(rowId) : clientByUser.get((p.user || p.username || p.name || '').toLowerCase()))
        : null;
      return {
        i: rowId,
        name: p.name,
        ...(p.guest ? { guest: true } : {}),
        ...(!p.guest && p.tag ? { tag: p.tag } : {}),
        at: p.state || 'look',
        ...(!p.guest ? { role: p.role || 'none' } : {}),
        ...(!p.guest && isMod(p.role) ? { mod: true } : {}),
        ...(!p.guest && p.avatar ? { avatar: p.avatar } : {}),
        ...(!p.guest && p.pub === true
          ? {
              pub: true,
              ...(p.map ? { map: p.map } : {}),
              ...(Number.isInteger(p.n) ? { n: p.n } : {}),
              ...(Number.isInteger(p.of) ? { of: p.of } : {}),
              ...(p.slot ? { slot: p.slot } : {}),
              ...(p.code ? { code: p.code } : {}),
            }
          : p.priv === true
          ? { priv: true }
          : !p.guest && p.solo === true
          ? { solo: true, ...(p.map ? { map: p.map } : {}) }
          : {}),
        ...(typeof p.ping === 'number' ? { ping: p.ping } : {}),
        ...(staffClient ? { client: staffClient.client, ...(staffClient.ver ? { client_ver: staffClient.ver } : {}) } : {}),
      };
    });
    const inGrace = hubJoinLeaveGraceSeconds > 0 && nowFn() - hubStartedAt < hubJoinLeaveGraceSeconds * 1000;
    return { t: 'who', full: true, n: rows.length, g: guests, more: 0, rows, ...(inGrace ? { quiet: true } : {}) };
  }

  function broadcastPresence() {
    const players = buildPlayersList();
    broadcast({ t: 'online', n: players.length, count: players.length, online: players.length, players });
    const pubWho = JSON.stringify(buildWhoPayload(players, false));
    let staffWho = null;
    for (const [peerWs, peerInfo] of clients.entries()) {
      if (peerWs.readyState !== 1) continue;
      const isStaffPeer = Boolean(peerInfo.user && isMod(roleOfUser(peerInfo.user)));
      if (isStaffPeer) {
        if (staffWho === null) staffWho = JSON.stringify(buildWhoPayload(players, true));
        try { peerWs.send(staffWho); } catch (_err) {}
      } else {
        try { peerWs.send(pubWho); } catch (_err) {}
      }
    }
  }

  function identify(req) {
    const cookies = parseCookies(req.headers.cookie);
    const hasOrigin = req.headers.origin !== undefined;
    const hasCookie = req.headers.cookie !== undefined;
    const hasSecFetch = req.headers['sec-fetch-site'] !== undefined;
    let resolved = null;
    if (!hasOrigin && !hasCookie && !hasSecFetch) {
      // Native desktop handshake: authenticate ONLY via desktop Bearer session token (or guest if absent).
      const bearer = extractBearerToken(req);
      if (bearer) resolved = resolveSessionToken(bearer, 'desktop');
    } else if (hasCookie) {
      // Browser/Electron handshake: authenticate ONLY via HMAC-signed web session cookie (never ?user=).
      resolved = resolveSignedCookie(cookies[COOKIE_NAME] || '');
    }
    return resolved;
  }

  function restriction(user, address) {
    const lower = user.toLowerCase();
    const now = nowFn();
    const ban = user ? null : guestBans.get(address);
    if (ban && ban.until <= now) guestBans.delete(address);
    const until = ipBans.has(address) || bannedUsers.has(lower) ? Infinity : ban?.until;
    if (until > now) {
      return { t: 'bye', why: 'banned', seconds: Number.isFinite(until) ? Math.ceil((until - now) / 1000) : 0 };
    }
    const end = user ? accountKicks.get(lower) : guestKicks.get(address);
    return end > now ? { t: 'bye', why: 'kicked', seconds: Math.ceil((end - now) / 1000), guest: !user } : null;
  }

  function admitGame(req, socket) {
    const user = identify(req)?.user || '';
    const address = clientAddressOf(req);
    const denied = restriction(user, address);
    if (!denied && socket) {
      gameSockets.set(socket, { user, address });
      socket.once('close', () => gameSockets.delete(socket));
    }
    return denied;
  }

  function liveGuests() {
    return [...clients].filter(([socket, p]) => !p.user && socket.readyState === 1)
      .map(([, p]) => ({ ref: 'guest:g' + p.rowId, name: p.guestName || p.defaultGuestName, address: p.address }));
  }

  function banAddress(address, name) {
    ipBans.set(address, { name, ref: 'ip:' + crypto.randomBytes(12).toString('hex') });
    for (const [socket, p] of clients) {
      if (p.address !== address) continue;
      sendWs(socket, restriction(p.user, address));
      socket.close(1000, 'banned');
    }
    for (const [socket, p] of gameSockets) if (p.address === address) socket.destroy();
  }

  function notifyMute(lower, seconds) {
    for (const [socket, peer] of clients) {
      if (peer.user && peer.user.toLowerCase() === lower) sendWs(socket, { t: 'account_mute', seconds });
    }
  }

  function enforce(user, address, why, minutes, name = '') {
    const lower = user.toLowerCase();
    const now = nowFn();
    const matches = (p) => user ? p.user.toLowerCase() === lower : !p.user && p.address === address;
    if (why === 'kicked') {
      for (const map of [accountKicks, guestKicks]) {
        for (const [key, end] of map) if (end <= now) map.delete(key);
      }
      if (user) {
        accountKicks.set(lower, now + 60000);
        for (const [key, session] of sessions) if (matches(session)) sessions.delete(key);
        // After logout, the revoked cookie resolves to a guest. Cover that reconnect too.
        for (const peers of [clients, gameSockets]) {
          for (const p of peers.values()) if (matches(p)) guestKicks.set(p.address, now + 60000);
        }
      } else guestKicks.set(address, now + 60000);
    } else if (!user) {
      guestBans.set(address, { name, until: now + minutes * 60000, ref: 'guest:' + crypto.randomBytes(12).toString('hex') });
    }
    if (user && cancelDeparture(lower)) broadcastPresence();
    for (const [socket, p] of clients) {
      if (!matches(p)) continue;
      p.explicit = true;
      sendWs(socket, restriction(p.user, p.address));
      socket.close(1000, why);
    }
    for (const [socket, p] of gameSockets) if (matches(p)) socket.destroy();
  }

  wss.on('connection', (ws, req) => {
    const resolved = identify(req);
    const user = resolved ? resolved.user : '';
    const sessionKey = resolved ? resolved.sessionKey : '';
    const address = clientAddressOf(req);
    const denied = restriction(user, address);
    if (denied) {
      sendWs(ws, denied);
      ws.close(1000, denied.why);
      return;
    }
    const info = {
      id: nextClientId++,
      address,
      rowId: user ? rowIdForAccount(user) : nextWhoRowId++,
      user,
      sessionKey,
      defaultGuestName: user ? '' : makeDefaultGuestName(),
      guestName: '',
      here: { at: 'look' },
      hereSeq: 0,
      colorRoom: '',
      pingMs: null,
      pingSeq: 0,
      frames: createTokenBucket(frameBurst, frameRefillMs, nowFn),
      nameChecks: createTokenBucket(
        Number.isFinite(rateOpts.nameCheckBurst) ? rateOpts.nameCheckBurst : 12,
        Number.isFinite(rateOpts.nameCheckRefillMs) ? rateOpts.nameCheckRefillMs : 250,
        nowFn
      ),
      strikes: [],
    };
    const key = user.toLowerCase();
    if (user) cancelDeparture(key);
    clients.set(ws, info);
    ws.on('pong', () => { info.awaitingPong = false; });

    // Match production's control-frame RTT even if the renderer is suspended.
    let pingTimer;
    let pendingPing;
    function probe() {
      if (ws.readyState !== ws.OPEN) return;
      const token = crypto.randomBytes(4);
      pendingPing = { token, sent: performance.now() };
      ws.ping(token);
    }
    ws.on('pong', token => {
      if (!pendingPing || !pendingPing.token.equals(token)) return;
      const ms = Math.min(9999, Math.round(performance.now() - pendingPing.sent));
      pendingPing = null;
      if (ms === info.serverRttMs) return;
      info.serverRttMs = ms;
      broadcastPresence();
    });
    ws.once('close', () => clearInterval(pingTimer));

    const welcomeIsStaff = Boolean(user && isMod(roleOfUser(user)));
    const welcomeHistory = chatHistory.slice(-MAX_CHAT_HISTORY).map((h) =>
      welcomeIsStaff && h && !h.sys ? { ...h, u: h.who || h.name } : h
    );
    sendWs(ws, {
      t: 'welcome',
      v: 1,
      login: true,
      presence: true,
      me: info.rowId,
      uptime: Math.max(0, Math.floor((nowFn() - hubStartedAt) / 1000)),
      join_leave_grace: hubJoinLeaveGraceSeconds,
      you: buildYouPayload(user),
      online: clients.size + reconnecting.size,
      players: buildPlayersList(),
      history: welcomeHistory,
      pin: pinnedAnnouncement,
    });
    broadcastPresence();

    ws.on('message', (raw) => {
      if (ws.readyState !== 1) return;
      if (!info.frames.take(1)) {
        recordStrike(ws, info);
        return;
      }
      let msg;
      try {
        msg = JSON.parse(String(raw));
      } catch (_err) {
        recordStrike(ws, info);
        return;
      }
      if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') {
        recordStrike(ws, info);
        return;
      }

      if (msg.t === 'ping') {
        const pong = { t: 'pong', n: clients.size + reconnecting.size };
        if (typeof msg.ts === 'number' && Number.isFinite(msg.ts)) pong.ts = msg.ts;
        sendWs(ws, pong);
        return;
      }
      if (msg.t === 'you') {
        sendWs(ws, { t: 'you', you: buildYouPayload(info.user) });
        return;
      }
      if (msg.t === 'name') {
        const r = msg.r === undefined ? 0 : msg.r;
        const rawNick = msg.nick;
        const rawTag = msg.tag === undefined ? '' : msg.tag;
        const isGuest = msg.guest === undefined ? false : msg.guest;
        const isSave = msg.save === undefined ? false : msg.save;
        if (
          typeof r !== 'number' || !Number.isInteger(r) || r < 0 || r >= 0x80000000 ||
          typeof rawNick !== 'string' || typeof rawTag !== 'string' ||
          typeof isGuest !== 'boolean' || typeof isSave !== 'boolean'
        ) {
          sendWs(ws, { t: 'err', code: 'bad' });
          recordStrike(ws, info);
          return;
        }
        if (isGuest && isSave) {
          sendWs(ws, { t: 'err', code: 'bad' });
          recordStrike(ws, info);
          return;
        }
        if (!isGuest && !info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        if (!info.nameChecks.take(1)) {
          sendWs(ws, { t: 'name', r, ok: false, why: 'rate', ...(isGuest ? {} : { saved: false }) });
          return;
        }
        if (isGuest) {
          const checked = checkNickRules(rawNick);
          if (!checked.ok) {
            sendWs(ws, { t: 'name', r, ok: false, nick: { ok: false, why: checked.why }, tag: null, shown: null });
            return;
          }
          const owner = findNickOwner(checked.nick, '');
          if (owner) {
            sendWs(ws, { t: 'name', r, ok: false, nick: { ok: false, why: 'lookalike' }, tag: null, shown: null });
            return;
          }
          sendWs(ws, { t: 'name', r, ok: true, nick: { ok: true }, tag: null, shown: `${checked.nick} (Guest)` });
          return;
        }

        const lowerAcct = info.user.toLowerCase();
        const nowSec = Math.floor(nowFn() / 1000);
        if (isSave && bannedUsers.has(lowerAcct)) {
          sendWs(ws, { t: 'name', r, ok: false, why: 'banned', saved: false });
          return;
        }
        if (isSave && !nameSaveLimiter.take(lowerAcct)) {
          sendWs(ws, { t: 'name', r, ok: false, why: 'rate', saved: false });
          return;
        }

        const existingProf = getProfileForAccount(info.user);
        const existingNick = existingProf && existingProf.nick ? existingProf.nick : '';
        const existingNickAt = existingProf && Number.isFinite(existingProf.nickat) ? existingProf.nickat : 0;

        let nickField;
        let newNick = null;
        const nickCheck = checkNickRules(rawNick);
        if (!nickCheck.ok) {
          nickField = { ok: false, why: nickCheck.why };
        } else if (existingNick && existingNick === nickCheck.nick) {
          nickField = { ok: true };
          newNick = existingNick;
        } else {
          const owner = findNickOwner(nickCheck.nick, lowerAcct);
          if (owner) {
            nickField = { ok: false, why: owner.casefold === nickCheck.nick.toLowerCase() ? 'taken' : 'lookalike' };
          } else if (existingNick && existingNickAt + DEV_NICK_WAIT_SECONDS > nowSec) {
            nickField = { ok: false, why: 'soon', until: existingNickAt + DEV_NICK_WAIT_SECONDS };
          } else {
            nickField = { ok: true };
            newNick = nickCheck.nick;
          }
        }

        let tagField;
        let newTag = null;
        if (newNick || existingNick) {
          const tagCheck = checkTagRules(rawTag, newNick || existingNick);
          if (tagCheck.ok) {
            tagField = { ok: true };
            newTag = tagCheck.tag;
          } else {
            tagField = { ok: false, why: tagCheck.why };
          }
        } else if (!rawTag) {
          tagField = { ok: true };
          newTag = '';
        } else {
          tagField = { ok: false, why: 'nick' };
        }

        const ok = Boolean(nickField.ok && tagField.ok);
        const shown = ok ? formatShownNickTag(newNick, newTag || '') : null;
        let saved = false;
        if (ok && isSave) {
          const prof = ensureProfileForAccount(info.user);
          if (existingNick && existingNick !== newNick) {
            nickHolds.set(squashNick(existingNick), {
              ownerLower: lowerAcct,
              casefold: existingNick.toLowerCase(),
              expSec: nowSec + DEV_NICK_HOLD_SECONDS,
            });
          }
          const nextNickAt = existingNick && existingNick === newNick ? existingNickAt : nowSec;
          prof.nick = newNick;
          prof.tag = newTag || '';
          prof.nickat = nextNickAt;
          saveUserProfiles();
          saved = true;
        }
        sendWs(ws, { t: 'name', r, ok, nick: nickField, tag: tagField, shown, saved });
        if (saved) {
          const updatedYou = buildYouPayload(info.user);
          for (const [peerWs] of findSocketsForUser(info.user)) {
            sendWs(peerWs, { t: 'you', you: updatedYou });
          }
          broadcastPresence();
        }
        return;
      }
      if (msg.t === 'who') {
        const players = buildPlayersList();
        const isStaffPeer = Boolean(info.user && isMod(roleOfUser(info.user)));
        sendWs(ws, buildWhoPayload(players, isStaffPeer));
        sendWs(ws, { t: 'players', players, count: clients.size + reconnecting.size, online: clients.size + reconnecting.size });
        return;
      }
      if (msg.t === 'client') {
        const plat = typeof msg.platform === 'string' ? msg.platform.trim() : '';
        const ver = typeof msg.version === 'string' ? msg.version.trim() : '';
        if (DEV_CLIENT_PLATFORMS.has(plat)) {
          info.clientPlatform = plat;
          info.clientVer = DEV_CLIENT_VER_RE.test(ver) ? ver : '';
        }
        if (Number.isInteger(msg.protocol) && msg.protocol >= 1 && msg.protocol <= 65535) {
          info.clientProto = msg.protocol;
        }
        if (!info.user && typeof msg.guestName === 'string') {
          const cleanGuest = msg.guestName.replace(/[\x00-\x1f]/g, '').trim().slice(0, 24);
          if (cleanGuest) info.guestName = cleanGuest;
        }
        if (!info.user) {
          const gid = info.rowId || info.id;
          sendWs(ws, { t: 'guest', h: `g${gid}`, i: gid, name: info.guestName || info.defaultGuestName || `Guest #${gid}` });
        }
        broadcastPresence();
        return;
      }
      if (msg.t === 'here') {
        const hasName = Object.prototype.hasOwnProperty.call(msg, 'name');
        if (hasName && msg.name !== null && (typeof msg.name !== 'string' || msg.name.length > 64)) {
          sendWs(ws, { t: 'err', code: 'here' });
          recordStrike(ws, info);
          return;
        }
        const parsed = parseDevHereFrame(msg);
        if (!parsed || (!info.user && msg.inv !== undefined && msg.inv !== null)) {
          sendWs(ws, { t: 'err', code: 'here' });
          recordStrike(ws, info);
          return;
        }
        const seq = ++nextHereSeq;
        if (!info.user) {
          info.here = parsed.here.priv === true ? { at: parsed.here.at, priv: true } : { at: parsed.here.at };
          if (hasName) {
            info.guestName = msg.name === null ? '' : resolveDevGuestName(msg.name);
          }
        } else {
          info.here = parsed.here;
        }
        if (!pingTimer) {
          probe();
          pingTimer = setInterval(probe, 25000);
          pingTimer.unref();
        }
        info.hereSeq = seq;
        if (parsed.ping !== null) {
          info.pingMs = parsed.ping;
          info.pingSeq = seq;
        }
        broadcastPresence();
        return;
      }
      if (msg.t === 'room_colors_sync') {
        const prevRoom = info.colorRoom;
        const room = sanitizeRoomCode(msg.room);
        info.colorRoom = room;
        if (prevRoom && prevRoom !== room && info.user) {
          releaseRoomOwnerIfUnused(prevRoom, info.user.toLowerCase());
        }
        if (room) {
          const saved = roomColors.get(room) || ['', '', '', ''];
          sendWs(ws, { t: 'room_colors', room, colors: saved.slice() });
        }
        return;
      }
      if (msg.t === 'room_colors') {
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        const lowerUser = info.user.toLowerCase();
        if (bannedUsers.has(lowerUser)) {
          sendWs(ws, { t: 'err', code: 'banned' });
          return;
        }
        const room = sanitizeRoomCode(msg.room);
        const colors = sanitizeRoomColors(msg.colors);
        if (!room || !colors) return;

        const existingOwner = roomColorOwners.get(room);
        if (existingOwner && existingOwner !== lowerUser) {
          let ownerStillInRoom = false;
          for (const peerInfo of clients.values()) {
            if (
              peerInfo.user &&
              peerInfo.user.toLowerCase() === existingOwner &&
              (peerInfo.colorRoom === room || (peerInfo.here && peerInfo.here.code === room))
            ) {
              ownerStillInRoom = true;
              break;
            }
          }
          if (ownerStillInRoom) {
            sendWs(ws, { t: 'err', code: 'forbidden' });
            recordStrike(ws, info);
            return;
          }
        }
        if (!roomColorOwners.has(room) && roomColorOwners.size >= 500) {
          const oldestOwnerRoom = roomColorOwners.keys().next().value;
          if (oldestOwnerRoom !== undefined) roomColorOwners.delete(oldestOwnerRoom);
        }
        roomColorOwners.set(room, lowerUser);

        if (info.colorRoom && info.colorRoom !== room) {
          releaseRoomOwnerIfUnused(info.colorRoom, lowerUser);
        }
        info.colorRoom = room;
        const hasAny = colors.some((c) => Boolean(c));
        if (!hasAny) {
          roomColors.delete(room);
        } else {
          if (!roomColors.has(room) && roomColors.size >= 500) {
            const oldestKey = roomColors.keys().next().value;
            if (oldestKey !== undefined) {
              roomColors.delete(oldestKey);
              roomColorOwners.delete(oldestKey);
            }
          }
          roomColors.set(room, colors);
        }
        const payload = { t: 'room_colors', room, colors };
        for (const [peerWs, peerInfo] of clients.entries()) {
          if (peerInfo.colorRoom === room || (peerInfo.here && peerInfo.here.code === room)) {
            sendWs(peerWs, payload);
          }
        }
        return;
      }
      if (msg.t === 'whisper') {
        deliverWhisper(ws, info, msg.to, msg.text, msg.inviteCode, msg.toGuest);
        return;
      }
      if (msg.t === 'react') {
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        const lowerUser = info.user.toLowerCase();
        if (bannedUsers.has(lowerUser)) {
          sendWs(ws, { t: 'err', code: 'banned' });
          return;
        }
        const muteExp = mutedUsers.get(lowerUser) || 0;
        if (muteExp > nowFn()) {
          sendWs(ws, { t: 'err', code: 'muted' });
          return;
        }
        const msgId = Number(msg.id);
        const emoji = typeof msg.emoji === 'string' ? msg.emoji : '';
        if (!Number.isInteger(msgId) || msgId <= 0 || !validDevReactionEmoji(emoji)) {
          sendWs(ws, { t: 'err', code: 'bad' });
          return;
        }
        const rl = chatLimiter.check(info.user, '');
        if (rl !== 'ok') {
          sendWs(ws, { t: 'err', code: 'rate' });
          return;
        }

        let byEmoji = messageReactions.get(msgId);
        if (!byEmoji) {
          if (messageReactions.size >= MAX_REACTION_TRACKED_MESSAGES) {
            const oldestId = messageReactions.keys().next().value;
            if (oldestId !== undefined) messageReactions.delete(oldestId);
          }
          byEmoji = new Map();
          messageReactions.set(msgId, byEmoji);
        }
        let users = byEmoji.get(emoji);
        if (!users) {
          if (byEmoji.size >= DEV_REACTION_MAX_EMOJIS) {
            sendWs(ws, { t: 'err', code: 'bad' });
            return;
          }
          users = new Set();
          byEmoji.set(emoji, users);
        }
        if (users.has(info.user)) users.delete(info.user);
        else users.add(info.user);
        if (users.size === 0) byEmoji.delete(emoji);

        const serialized = serializeReactions(msgId);
        const histEntry = chatHistory.find((entry) => entry && entry.id === msgId);
        if (histEntry) {
          if (Object.keys(serialized).length > 0) histEntry.reactions = serialized;
          else delete histEntry.reactions;
        }
        broadcast({ t: 'react', id: msgId, reactions: serialized });
        return;
      }
      function deleteChatLineByStaff(targetId) {
        const idx = chatHistory.findIndex((entry) => entry && entry.id === targetId);
        if (idx === -1) {
          sendWs(ws, { t: 'err', code: 'bad' });
          return;
        }
        const found = chatHistory[idx];
        if (found.sys) {
          sendWs(ws, { t: 'err', code: 'power' });
          return;
        }
        const actorRole = roleOfUser(info.user);
        const isOwn = Boolean(found.k && found.k === authorKeyOf(info.user));
        const targetAcct = found.u || found.who || found.name || '';
        const targetRole = targetAcct ? roleOfUser(targetAcct) : (found.role || 'none');
        if (!isOwn && !(roleRankOf(actorRole) > roleRankOf(targetRole))) {
          sendWs(ws, { t: 'err', code: 'power' });
          return;
        }
        const removed = chatHistory.splice(idx, 1)[0];
        scrubDeletedReplyQuotes(targetId);
        messageReactions.delete(targetId);
        deleteStoredImagesForLine(targetId, removed && removed.img);
        broadcast({ t: 'del', id: targetId });
        if (!isOwn) {
          appendModlog(info.user, removed && removed.img ? 'del_img' : 'del', removed && !removed.sys ? (removed.who || removed.name || '') : '', String(targetId));
        }
        sendWs(ws, { t: 'ok', c: 'del', action: 'del', text: `Deleted message #${targetId}.` });
      }
      if (msg.t === 'del') {
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        const lowerUser = info.user.toLowerCase();
        if (bannedUsers.has(lowerUser)) {
          sendWs(ws, { t: 'err', code: 'banned' });
          return;
        }
        const muteExp = mutedUsers.get(lowerUser) || 0;
        if (muteExp > nowFn()) {
          sendWs(ws, { t: 'err', code: 'muted' });
          return;
        }
        const keys = Object.keys(msg);
        const lineId = msg.id;
        if (keys.length !== 2 || typeof lineId !== 'number' || !Number.isInteger(lineId) || lineId <= 0 || lineId >= Number.MAX_SAFE_INTEGER) {
          sendWs(ws, { t: 'err', code: 'bad' });
          recordStrike(ws, info);
          return;
        }
        if (!isMod(roleOfUser(info.user))) {
          sendWs(ws, { t: 'err', code: 'power' });
          recordStrike(ws, info);
          return;
        }
        deleteChatLineByStaff(lineId);
        return;
      }
      if (msg.t === 'delimg') {
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        const lineId = msg.id;
        if (typeof lineId !== 'number' || !Number.isInteger(lineId) || lineId <= 0) {
          sendWs(ws, { t: 'err', code: 'bad' });
          recordStrike(ws, info);
          return;
        }
        const idx = chatHistory.findIndex((entry) => entry && entry.id === lineId);
        const found = idx !== -1 ? chatHistory[idx] : null;
        if (!found || !found.img || found.k !== authorKeyOf(info.user)) {
          sendWs(ws, { t: 'err', code: 'bad' });
          recordStrike(ws, info);
          return;
        }
        chatHistory.splice(idx, 1);
        scrubDeletedReplyQuotes(lineId);
        messageReactions.delete(lineId);
        deleteStoredImagesForLine(lineId, found.img);
        broadcast({ t: 'del', id: lineId });
        return;
      }
      if (msg.t === 'say') {
        if (!info.user && info.guestMuteUntil > nowFn()) {
          sendWs(ws, { t: 'err', code: 'muted' });
          return;
        }
        if (!info.user) {
          sendWs(ws, { t: 'err', code: 'login' });
          recordStrike(ws, info);
          return;
        }
        const lowerUser = info.user.toLowerCase();
        if (bannedUsers.has(lowerUser)) {
          sendWs(ws, { t: 'err', code: 'banned' });
          return;
        }
        const muteExp = mutedUsers.get(lowerUser) || 0;
        if (muteExp > nowFn()) {
          sendWs(ws, { t: 'err', code: 'muted' });
          return;
        }
        const hasImg = msg.img !== undefined && msg.img !== null;
        let imgId = '';
        if (hasImg) {
          if (typeof msg.img !== 'string' || !HEX_32_RE.test(msg.img)) {
            sendWs(ws, { t: 'err', code: 'bad' });
            recordStrike(ws, info);
            return;
          }
          if (noimagesUsers.has(lowerUser)) {
            sendWs(ws, { t: 'err', code: 'img' });
            return;
          }
          imgId = msg.img;
        }
        const rawText = typeof msg.text === 'string' ? msg.text.replace(/[\x00-\x1f]/g, ' ').trim().slice(0, 300) : '';
        if (!rawText && !hasImg) {
          sendWs(ws, { t: 'err', code: 'empty' });
          return;
        }

        const role = roleOfUser(info.user);
        const replyTo = resolveAuthoritativeReplyTo(msg.replyTo, chatHistory);
        if (rawText.startsWith('/') && !rawText.startsWith('//')) {
          if (hasImg) {
            sendWs(ws, { t: 'err', code: 'bad' });
            recordStrike(ws, info);
            return;
          }
          const parts = rawText.slice(1).trim().split(/\s+/);
          const cmd = (parts[0] || '').toLowerCase();
          const argRest = rawText.slice(1 + cmd.length).trim();
          if (argRest.startsWith('guest:') && ['kick', 'ban', 'mute', 'unmute'].includes(cmd)) {
            if (!isMod(role) || (cmd === 'ban' && !isAdmin(role))) {
              sendWs(ws, { t: 'err', code: 'power' });
              return;
            }
            const match = /^guest:g([1-9]\d{0,15})(?: ([1-9]\d{0,5}|permanent))?$/.exec(argRest);
            const duration = match?.[2] === 'permanent' ? Infinity : Number(match?.[2] || 0);
            if (!match || (cmd === 'mute' && (!duration || duration > 10080)) ||
                (cmd === 'ban' && duration !== Infinity && duration > 525600) ||
                (duration && cmd !== 'ban' && cmd !== 'mute')) {
              sendWs(ws, { t: 'err', code: 'bad' });
              return;
            }
            const target = [...clients].find(([socket, p]) => !p.user && socket.readyState === 1 && p.rowId === Number(match[1]));
            if (!target) {
              sendWs(ws, { t: 'err', code: 'who' });
              return;
            }
            const [socket, guest] = target;
            if (cmd === 'mute' || cmd === 'unmute') {
              if (cmd === 'unmute' && !(guest.guestMuteUntil > nowFn())) {
                sendWs(ws, { t: 'err', code: 'bad' });
                return;
              }
              const seconds = Number(match[2] || 0) * 60;
              guest.guestMuteUntil = nowFn() + seconds * 1000;
              guest.muteRef = 'guest:' + crypto.randomBytes(12).toString('hex');
              sendWs(socket, { t: 'guest_mute', seconds });
            } else {
              const why = cmd === 'ban' ? 'banned' : 'kicked';
              enforce('', guest.address, why, duration || 60, guest.guestName || guest.defaultGuestName);
              recordAndBroadcastLine({ who: 'System', sys: true, text: (guest.guestName || guest.defaultGuestName) + ' was ' + why + '.' });
            }
            sendWs(ws, { t: 'ok', c: cmd });
            return;
          }
          if (cmd === 'help') {
            const cmds = isAdmin(role)
              ? '/help, /me ACTION, /w NAME MSG, /invite NAME [CODE], /pin TEXT, /unpin, /announce MSG, /mute NAME MIN, /unmute NAME, /kick NAME, /rename NAME [NEW], /inspect NAME, /del ID, /noimages NAME, /images NAME, /ban NAME, /unban NAME, /mutes, /bans'
              : isMod(role)
              ? '/help, /me ACTION, /w NAME MSG, /invite NAME [CODE], /pin TEXT, /unpin, /announce MSG, /mute NAME MIN, /unmute NAME, /kick NAME, /rename NAME [NEW], /inspect NAME, /del ID, /mutes'
              : '/help, /me ACTION, /w NAME MSG, /invite NAME [CODE]';
            sendWs(ws, { t: 'reply', c: 'help', r: 'list', text: `Available commands: ${cmds}` });
            return;
          }
          if (cmd === 'me') {
            if (!argRest) {
              sendWs(ws, { t: 'reply', c: 'me', r: 'usage', text: 'Usage: /me ACTION' });
              return;
            }
            const rl = chatLimiter.check(info.user, `/me ${argRest.slice(0, 280)}`);
            if (rl !== 'ok') {
              sendWs(ws, { t: 'err', code: 'rate' });
              return;
            }
            recordAndBroadcastLine({
              name: effectiveDisplayNameOf(info.user),
              tag: effectiveTagOf(info.user),
              u: info.user,
              text: argRest.slice(0, 280),
              role,
              mod: isMod(role),
              emote: true,
            });
            return;
          }
          if (cmd === 'w' || cmd === 'msg') {
            const parsed = parseSlashTargetArgs(argRest);
            deliverWhisper(ws, info, parsed.target, parsed.rest, '');
            return;
          }
          if (cmd === 'invite') {
            const parsed = parseSlashTargetArgs(argRest);
            const code = sanitizeRoomCode(parsed.rest);
            const inviteText = code
              ? `Invited you to join lobby ${code}.`
              : 'Invited you to join a match!';
            deliverWhisper(ws, info, parsed.target, inviteText, code);
            return;
          }
          if (cmd === 'announce' && isMod(role)) {
            if (!argRest) {
              sendWs(ws, { t: 'reply', c: 'announce', r: 'usage', text: 'Usage: /announce MESSAGE' });
              return;
            }
            const cleanAnnounce = argRest.slice(0, 240);
            pinnedAnnouncement = { text: cleanAnnounce, by: info.user, at: Math.floor(Date.now() / 1000) };
            broadcast({ t: 'pin', text: pinnedAnnouncement.text, by: pinnedAnnouncement.by });
            recordAndBroadcastLine({
              name: 'Announcement',
              text: `${info.user}: ${cleanAnnounce}`,
              sys: true,
            });
            sendWs(ws, { t: 'ok', action: 'announce', text: 'Announcement broadcast and pinned.' });
            return;
          }
          if (cmd === 'pin' && isMod(role)) {
            if (!argRest) {
              sendWs(ws, { t: 'reply', c: 'pin', r: 'usage', text: 'Usage: /pin ANNOUNCEMENT TEXT' });
              return;
            }
            pinnedAnnouncement = { text: argRest.slice(0, 240), by: info.user, at: Math.floor(Date.now() / 1000) };
            broadcast({ t: 'pin', text: pinnedAnnouncement.text, by: pinnedAnnouncement.by });
            sendWs(ws, { t: 'ok', action: 'pin', text: 'Announcement pinned.' });
            return;
          }
          if (cmd === 'unpin' && isMod(role)) {
            pinnedAnnouncement = null;
            broadcast({ t: 'pin', text: '', by: '' });
            sendWs(ws, { t: 'ok', action: 'unpin', text: 'Pinned announcement cleared.' });
            return;
          }
          if (cmd === 'del' && isMod(role)) {
            const targetId = Number(parts[1]);
            if (parts.length !== 2 || !Number.isInteger(targetId) || targetId <= 0) {
              sendWs(ws, { t: 'reply', c: 'del', r: 'usage', text: 'Usage: /del MESSAGE_ID' });
              return;
            }
            deleteChatLineByStaff(targetId);
            return;
          }
          if (cmd === 'mute' && isMod(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = parsed.target;
            const mins = Math.max(1, Math.min(10080, Number(parsed.rest) || 10));
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'mute', r: 'usage', text: 'Usage: /mute NAME MINUTES' });
              return;
            }
            if (target.toLowerCase() === lowerUser) {
              sendWs(ws, { t: 'reply', c: 'mute', r: 'self', text: 'You cannot mute yourself.' });
              return;
            }
            const expMs = nowFn() + mins * 60 * 1000;
            mutedUsers.set(target.toLowerCase(), expMs);
            notifyMute(target.toLowerCase(), mins * 60);
            muteMeta.set(target.toLowerCase(), {
              ref: accountRefOf(target),
              name: target,
              until: Math.floor(expMs / 1000),
              by: accountRefOf(info.user),
              by_name: info.user,
            });
            appendModlog(info.user, 'mute', target, String(mins));
            sendWs(ws, { t: 'ok', action: 'mute', text: `Muted ${target} for ${mins} min.` });
            return;
          }
          if (cmd === 'unmute' && isMod(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = parsed.target;
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'unmute', r: 'usage', text: 'Usage: /unmute NAME' });
              return;
            }
            if (mutedUsers.delete(target.toLowerCase())) notifyMute(target.toLowerCase(), 0);
            muteMeta.delete(target.toLowerCase());
            appendModlog(info.user, 'unmute', target, '');
            sendWs(ws, { t: 'ok', action: 'unmute', text: `Unmuted ${target}.` });
            return;
          }
          if (cmd === 'mutes' && isMod(role)) {
            const now = Date.now();
            const active = [];
            for (const [k, exp] of mutedUsers.entries()) {
              if (exp > now) active.push(`${k} (${Math.ceil((exp - now) / 60000)}m)`);
            }
            sendWs(ws, { t: 'reply', c: 'mutes', r: 'ok', text: active.length ? `Muted: ${active.join(', ')}` : 'No active mutes.' });
            return;
          }
          if (cmd === 'kick' && isMod(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = resolveModTarget(parsed.target).user || parsed.target;
            if (target && roleRankOf(roleOfUser(target)) >= roleRankOf(role)) {
              sendWs(ws, { t: 'err', code: 'power' });
              return;
            }
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'kick', r: 'usage', text: 'Usage: /kick NAME' });
              return;
            }
            if (target.toLowerCase() === lowerUser) {
              sendWs(ws, { t: 'reply', c: 'kick', r: 'self', text: 'You cannot kick yourself.' });
              return;
            }
            const kicked = [...clients.values(), ...gameSockets.values()].some(p => p.user.toLowerCase() === target.toLowerCase());
            if (kicked) {
              enforce(target, '', 'kicked');
              appendModlog(info.user, 'kick', target, '');
            }
            sendWs(ws, { t: 'ok', action: 'kick', text: kicked ? `Kicked ${target}.` : `User ${target} not online.` });
            return;
          }
          if (cmd === 'rename' && isMod(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const rawTarget = parsed.target;
            if (!rawTarget) {
              sendWs(ws, { t: 'reply', c: 'rename', r: 'usage', text: 'Usage: /rename NAME' });
              return;
            }
            const resolved = resolveModTarget(rawTarget);
            if (resolved.error) {
              sendWs(ws, { t: 'err', code: resolved.error });
              return;
            }
            const targetUser = resolved.user;
            const targetLower = targetUser.toLowerCase();
            const prof = getProfileForAccount(targetUser);
            const hadNickOrTag = Boolean(prof && (prof.nick || prof.tag));
            if (prof) {
              prof.nick = '';
              prof.tag = '';
              prof.nickat = 0;
              saveUserProfiles();
            }
            for (const [holdKey, hold] of nickHolds.entries()) {
              if (hold && hold.ownerLower === targetLower) nickHolds.delete(holdKey);
            }
            const refreshedYou = buildYouPayload(targetUser);
            for (const [clientWs] of findSocketsForUser(targetUser)) {
              sendWs(clientWs, { t: 'you', you: refreshedYou });
            }
            broadcastPresence();
            sendWs(ws, {
              t: 'ok',
              c: 'rename',
              action: 'rename',
              text: hadNickOrTag
                ? `Cleared nickname and clan tag for ${targetUser}.`
                : `Reset name for ${targetUser}.`,
            });
            return;
          }
          if (cmd === 'inspect' && isMod(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = parsed.target;
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'inspect', r: 'usage', text: 'Usage: /inspect NAME' });
              return;
            }
            const matched = findSocketsForUser(target);
            const lowerTarget = target.toLowerCase();
            const isMuted = (mutedUsers.get(lowerTarget) || 0) > Date.now();
            const isBanned = bannedUsers.has(lowerTarget);
            if (!matched.length) {
              sendWs(ws, {
                t: 'reply',
                c: 'inspect',
                r: 'ok',
                text: `${target}: offline · muted=${isMuted ? 'yes' : 'no'} · banned=${isBanned ? 'yes' : 'no'}`,
              });
              return;
            }
            const sample = matched[0][1];
            const hereAt = (sample.here && sample.here.at) || 'home';
            const pingStr = typeof sample.pingMs === 'number' ? `${sample.pingMs}ms` : 'n/a';
            const targetRole = roleOfUser(sample.user);
            sendWs(ws, {
              t: 'reply',
              c: 'inspect',
              r: 'ok',
              text: `${sample.user}: online (${matched.length} conn) · role=${targetRole} · state=${hereAt} · ping=${pingStr} · muted=${isMuted ? 'yes' : 'no'} · banned=${isBanned ? 'yes' : 'no'}`,
            });
            return;
          }
          if ((cmd === 'noimages' || cmd === 'images') && isAdmin(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const rawTarget = parsed.target;
            if (!rawTarget || parsed.rest) {
              sendWs(ws, { t: 'err', code: 'bad' });
              return;
            }
            const resolved = resolveModTarget(rawTarget);
            if (resolved.error) {
              sendWs(ws, { t: 'err', code: resolved.error });
              return;
            }
            const targetUser = resolved.user;
            const targetLower = targetUser.toLowerCase();
            if (targetLower === lowerUser || isAdmin(roleOfUser(targetUser))) {
              sendWs(ws, { t: 'err', code: 'power' });
              return;
            }
            if (cmd === 'noimages') {
              if (noimagesUsers.has(targetLower)) {
                sendWs(ws, { t: 'err', code: 'bad' });
                return;
              }
              noimagesUsers.add(targetLower);
              noimagesMeta.set(targetLower, {
                ref: accountRefOf(targetUser),
                name: targetUser,
                at: Math.floor(nowFn() / 1000),
                by: accountRefOf(info.user),
                by_name: info.user,
              });
              appendModlog(info.user, 'noimages', targetUser, '');
              for (const [peerWs, peerInfo] of findSocketsForUser(targetUser)) {
                sendWs(peerWs, { t: 'you', you: buildYouPayload(peerInfo.user) });
              }
              sendWs(ws, { t: 'ok', c: 'noimages', action: 'noimages', text: `Revoked image posting for ${targetUser}.` });
              return;
            }
            if (!noimagesUsers.has(targetLower)) {
              sendWs(ws, { t: 'err', code: 'bad' });
              return;
            }
            noimagesUsers.delete(targetLower);
            noimagesMeta.delete(targetLower);
            appendModlog(info.user, 'images', targetUser, '');
            for (const [peerWs, peerInfo] of findSocketsForUser(targetUser)) {
              sendWs(peerWs, { t: 'you', you: buildYouPayload(peerInfo.user) });
            }
            sendWs(ws, { t: 'ok', c: 'images', action: 'images', text: `Restored image posting for ${targetUser}.` });
            return;
          }
          if (cmd === 'ban' && isAdmin(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = resolveModTarget(parsed.target).user || parsed.target;
            if (target && roleRankOf(roleOfUser(target)) >= roleRankOf(role)) {
              sendWs(ws, { t: 'err', code: 'power' });
              return;
            }
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'ban', r: 'usage', text: 'Usage: /ban NAME' });
              return;
            }
            if (target.toLowerCase() === lowerUser) {
              sendWs(ws, { t: 'reply', c: 'ban', r: 'self', text: 'You cannot ban yourself.' });
              return;
            }
            bannedUsers.add(target.toLowerCase());
            banMeta.set(target.toLowerCase(), {
              ref: accountRefOf(target),
              name: target,
              at: Math.floor(nowFn() / 1000),
              by: accountRefOf(info.user),
              by_name: info.user,
            });
            appendModlog(info.user, 'ban', target, '');
            enforce(target, '', 'banned');
            sendWs(ws, { t: 'ok', action: 'ban', text: `Banned ${target}.` });
            return;
          }
          if (cmd === 'unban' && isAdmin(role)) {
            const parsed = parseSlashTargetArgs(argRest);
            const target = parsed.target;
            if (!target) {
              sendWs(ws, { t: 'reply', c: 'unban', r: 'usage', text: 'Usage: /unban NAME' });
              return;
            }
            bannedUsers.delete(target.toLowerCase());
            banMeta.delete(target.toLowerCase());
            appendModlog(info.user, 'unban', target, '');
            sendWs(ws, { t: 'ok', action: 'unban', text: `Unbanned ${target}.` });
            return;
          }
          if (cmd === 'bans' && isAdmin(role)) {
            const list = Array.from(bannedUsers);
            sendWs(ws, { t: 'reply', c: 'bans', r: 'ok', text: list.length ? `Banned: ${list.join(', ')}` : 'No active bans.' });
            return;
          }
          sendWs(ws, { t: 'reply', c: 'unknown', r: 'unknown', text: `Unknown or unauthorized command: /${cmd}` });
          return;
        }

        const text = rawText.startsWith('//') ? rawText.slice(1) : rawText;
        let attachedPending = null;
        if (hasImg) {
          prunePendingImages();
          const pend = pendingImages.get(imgId);
          if (!pend || pend.ownerLower !== lowerUser || nowFn() - pend.createdAt >= DEV_IMG_PENDING_TTL_MS) {
            sendWs(ws, { t: 'err', code: 'imgid' });
            return;
          }
          attachedPending = pend;
        }
        const rl = chatLimiter.check(info.user, hasImg ? `\0${imgId}` : text);
        if (rl !== 'ok') {
          sendWs(ws, { t: 'err', code: 'rate' });
          return;
        }
        let imgMeta = null;
        if (attachedPending) {
          pendingImages.delete(attachedPending.id);
          imgMeta = {
            n: attachedPending.id,
            x: attachedPending.x,
            w: attachedPending.w,
            h: attachedPending.h,
            tw: attachedPending.tw,
            th: attachedPending.th,
            ...(attachedPending.anim ? { a: 1 } : {}),
          };
        }
        const lineEntry = recordAndBroadcastLine({
          name: effectiveDisplayNameOf(info.user),
          tag: effectiveTagOf(info.user),
          u: info.user,
          text,
          role,
          mod: isMod(role),
          emote: !hasImg && msg.emote === true,
          replyTo,
          k: authorKeyOf(info.user),
          img: imgMeta,
        });
        if (attachedPending) {
          storedImages.set(attachedPending.id, {
            id: attachedPending.id,
            ownerLower: attachedPending.ownerLower,
            lineId: lineEntry.id,
            x: attachedPending.x,
            mime: attachedPending.mime,
            w: attachedPending.w,
            h: attachedPending.h,
            tw: attachedPending.tw,
            th: attachedPending.th,
            anim: attachedPending.anim,
            bytes: attachedPending.bytes,
            createdAt: attachedPending.createdAt,
          });
        }
      }
    });

    function disconnected() {
      if (!clients.delete(ws)) return;
      if (user && info.colorRoom) releaseRoomOwnerIfUnused(info.colorRoom, key);
      if (user && !info.explicit && !Array.from(clients.values()).some(p => p.user.toLowerCase() === key)) {
        const timer = setTimeout(() => {
          reconnecting.delete(key);
          broadcastPresence();
        }, 4000);
        timer.unref();
        reconnecting.set(key, { info, timer });
        return;
      }
      broadcastPresence();
    }
    ws.on('close', disconnected);
    ws.on('error', disconnected);
  });

  function releaseRoomOwnerIfUnused(room, lowerUser) {
    if (!room || !lowerUser || roomColorOwners.get(room) !== lowerUser) return;
    for (const peerInfo of clients.values()) {
      if (
        peerInfo.user &&
        peerInfo.user.toLowerCase() === lowerUser &&
        (peerInfo.colorRoom === room || (peerInfo.here && peerInfo.here.code === room))
      ) {
        return;
      }
    }
    roomColorOwners.delete(room);
  }

  function renderDesktopConfirmHtml(desktopCode, userCode, csrfToken, useDiscordOAuth) {
    const hiddenInputs =
      `<input type="hidden" name="code" value="${escapeHtml(desktopCode)}" />` +
      `<input type="hidden" name="csrf" value="${escapeHtml(csrfToken)}" />`;
    const bodyForm = useDiscordOAuth
      ? `<form method="POST" action="/hub/login/confirm">
          ${hiddenInputs}
          <button type="submit" class="primary" style="width:100%;">Confirm &amp; Sign In with Discord</button>
        </form>`
      : `<form method="POST" action="/hub/login/confirm">
          ${hiddenInputs}
          <div class="presets">${DEV_LOGIN_PRESETS
            .map((p) => `<button type="submit" name="user" value="${escapeHtml(p.user)}" class="preset preset-${escapeHtml(p.role)}">${escapeHtml(p.label)}</button>`)
            .join('')}</div>
        </form>
        <form method="POST" action="/hub/login/confirm" class="row">
          ${hiddenInputs}
          <input type="text" name="user" maxlength="24" placeholder="Custom username..." required autofocus />
          <button type="submit" class="primary">Confirm</button>
        </form>`;
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Confirm Desktop Sign-In — Ants &amp; Uncles</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; }
  .card { width:400px; background:#141d29; border:1px solid rgba(240,188,86,.35); border-radius:12px; padding:24px; box-shadow:0 16px 40px rgba(0,0,0,.45); }
  .badge { display:inline-block; background:rgba(240,188,86,.18); color:#f0bc56; border:1px solid rgba(240,188,86,.45); border-radius:999px; padding:3px 10px; font-size:11px; font-weight:700; letter-spacing:.06em; }
  .code-box { margin:14px 0 18px; padding:14px; text-align:center; font-family:ui-monospace,monospace; font-size:24px; font-weight:800; letter-spacing:.14em; color:#f0bc56; background:#0a1017; border:1px solid rgba(240,188,86,.4); border-radius:10px; }
  h1 { margin:12px 0 6px; font-size:20px; }
  p { margin:0 0 14px; font-size:13px; color:#9eb0c4; }
  .presets { display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-bottom:14px; }
  button { cursor:pointer; border-radius:8px; font-size:13px; font-weight:600; padding:10px 12px; transition:.15s; }
  .preset { background:#1d2a3a; color:#eef3f8; border:1px solid rgba(160,178,198,.25); }
  .preset-admin { border-color:rgba(240,188,86,.55); color:#fde68a; }
  .preset-mod { border-color:rgba(94,226,152,.5); color:#a7f3d0; }
  .preset:hover { background:#26384d; border-color:#f0bc56; }
  .row { display:flex; gap:8px; }
  input { flex:1; background:#0a1017; color:#fff; border:1px solid rgba(160,178,198,.3); border-radius:8px; padding:10px 12px; font-size:13px; }
  .primary { background:#1c9c56; color:#fff; border:1px solid #5ee298; }
  .primary:hover { background:#23b665; }
</style>
</head>
<body>
  <div class="card">
    <span class="badge">DESKTOP VERIFICATION</span>
    <h1>Confirm Desktop App Sign-In</h1>
    <p>Verify that this code matches the code shown in Ants &amp; Uncles before continuing:</p>
    <div class="code-box">${escapeHtml(userCode)}</div>
    ${bodyForm}
  </div>
</body>
</html>`;
  }

  function renderLoginHtml(currentUser, nextParam) {
    const nextInput = nextParam === 'admin' ? '<input type="hidden" name="next" value="admin" />' : '';
    const presetButtons = DEV_LOGIN_PRESETS
      .map(
        (p) =>
          `<button type="submit" name="user" value="${escapeHtml(p.user)}" class="preset preset-${escapeHtml(p.role)}">${escapeHtml(p.label)}</button>`
      )
      .join('');
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Local Dev Login — Ants &amp; Uncles</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; }
  .card { width:380px; background:#141d29; border:1px solid rgba(240,188,86,.35); border-radius:12px; padding:24px; box-shadow:0 16px 40px rgba(0,0,0,.45); }
  .badge { display:inline-block; background:rgba(240,188,86,.18); color:#f0bc56; border:1px solid rgba(240,188,86,.45); border-radius:999px; padding:3px 10px; font-size:11px; font-weight:700; letter-spacing:.06em; }
  h1 { margin:12px 0 6px; font-size:20px; }
  p { margin:0 0 16px; font-size:13px; color:#9eb0c4; }
  .presets { display:grid; grid-template-columns:1fr 1fr; gap:8px; margin-bottom:16px; }
  button { cursor:pointer; border-radius:8px; font-size:13px; font-weight:600; padding:10px 12px; transition:.15s; }
  .preset { background:#1d2a3a; color:#eef3f8; border:1px solid rgba(160,178,198,.25); }
  .preset-admin { border-color:rgba(240,188,86,.55); color:#fde68a; }
  .preset-mod { border-color:rgba(94,226,152,.5); color:#a7f3d0; }
  .preset:hover { background:#26384d; border-color:#f0bc56; }
  .row { display:flex; gap:8px; }
  input { flex:1; background:#0a1017; color:#fff; border:1px solid rgba(160,178,198,.3); border-radius:8px; padding:10px 12px; font-size:13px; }
  .primary { background:#1c9c56; color:#fff; border:1px solid #5ee298; }
  .primary:hover { background:#23b665; }
</style>
</head>
<body>
  <div class="card">
    <span class="badge">DEV HUB · 127.0.0.1:${PROXY_PORT}</span>
    <h1>Instant Dev Sign-In</h1>
    <p>${currentUser ? `Currently signed in as <strong>${escapeHtml(currentUser)}</strong>.` : 'Pick a test identity or enter any username to sign into the local Dev Hub.'}</p>
    <form method="POST" action="/hub/login">
      ${nextInput}
      <div class="presets">${presetButtons}</div>
    </form>
    <form method="POST" action="/hub/login" class="row">
      ${nextInput}
      <input type="text" name="user" maxlength="24" placeholder="Custom username..." required autofocus />
      <button type="submit" class="primary">Sign In</button>
    </form>
  </div>
</body>
</html>`;
  }

  function renderDesktopDoneHtml() {
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Signed In — Ants &amp; Uncles</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; text-align:center; }
  .card { background:#141d29; border:1px solid rgba(94,226,152,.4); border-radius:12px; padding:24px 32px; }
  h1 { margin:0 0 8px; font-size:18px; color:#7cf2ad; }
  p { margin:0; font-size:13px; color:#9eb0c4; }
</style>
</head>
<body>
  <div class="card">
    <h1>Signed in — return to Ants</h1>
    <p>You can close this tab and return to the Ants desktop app.</p>
  </div>
</body>
</html>`;
  }

  const ERROR_PAGE_CSP =
    "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'";

  function renderErrorHtml(title, detail) {
    const safeTitle = escapeHtml(title || 'Sign-in error');
    const safeDetail = detail
      ? `<p>${escapeHtml(detail)}</p>`
      : '<p>Return to Ants &amp; Uncles and try signing in again.</p>';
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>${safeTitle} — Ants &amp; Uncles</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; text-align:center; }
  .card { max-width:420px; background:#141d29; border:1px solid rgba(242,118,108,.48); border-radius:12px; padding:24px 32px; box-shadow:0 16px 40px rgba(0,0,0,.45); }
  h1 { margin:0 0 8px; font-size:18px; color:#f6a868; }
  p { margin:0; font-size:13px; color:#9eb0c4; line-height:1.45; }
</style>
</head>
<body>
  <div class="card">
    <h1>${safeTitle}</h1>
    ${safeDetail}
  </div>
</body>
</html>`;
  }

  function sendErrorHtml(req, res, status, title, detail, extraHeaders = {}) {
    sendHtml(req, res, status, renderErrorHtml(title, detail), {
      'Content-Security-Policy': ERROR_PAGE_CSP,
      'X-Frame-Options': 'DENY',
      'Referrer-Policy': 'no-referrer',
      ...extraHeaders,
    });
  }

  function renderDoneHtml(user) {
    return `<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8" />
<title>Signed In — Ants &amp; Uncles Dev Hub</title>
<style>
  body { margin:0; font-family: system-ui, -apple-system, sans-serif; background:#0c121a; color:#eef3f8; display:flex; align-items:center; justify-content:center; min-height:100vh; text-align:center; }
  .card { background:#141d29; border:1px solid rgba(94,226,152,.4); border-radius:12px; padding:24px 32px; }
  h1 { margin:0 0 8px; font-size:18px; color:#7cf2ad; }
  p { margin:0; font-size:13px; color:#9eb0c4; }
</style>
</head>
<body>
  <div class="card">
    <h1>Signed in as ${escapeHtml(user)}</h1>
    <p>Closing popup... You can close this window if it stays open.</p>
  </div>
  <script>
    try {
      if (typeof BroadcastChannel === 'function') {
        var bc = new BroadcastChannel('ants_hub_auth');
        bc.postMessage({ t: 'auth-done' });
        bc.close();
      }
    } catch (e) {}
    try { localStorage.setItem('ants_hub_auth_ts', String(Date.now())); } catch (e) {}
    try { window.close(); } catch (e) {}
  </script>
</body>
</html>`;
  }

  function sendDesktopJson(res, status, data, extraHeaders = {}) {
    const body = JSON.stringify(data);
    res.writeHead(status, {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
      'X-Content-Type-Options': 'nosniff',
      'Content-Length': Buffer.byteLength(body),
      ...extraHeaders,
    });
    res.end(body);
  }

  function completeDesktopPoll(pollKey, user) {
    pruneDesktopHandoffs();
    const pollEntry = desktopPolls.get(pollKey);
    if (!pollEntry || pollEntry.done || pollEntry.exp <= nowFn()) return false;
    const token = createSessionForUser(user, 'desktop');
    if (!token) return false;
    pollEntry.done = true;
    pollEntry.token = token;
    pollEntry.exp = nowFn() + DEV_DESKTOP_PICKUP_TTL_MS;
    return true;
  }

  async function handleHttp(req, res, parsedUrl) {
    const pathname = parsedUrl.pathname;
    if (req.method === 'GET' && pathname === '/hub/config') {
      sendJson(req, res, 200, { turnstileSiteKey: '' });
      return true;
    }
    if (req.method === 'GET' && pathname === '/hub/shards/lobbies') {
      sendJson(req, res, 200, { shards: [], lobbies: [] });
      return true;
    }
    if (req.method === 'POST' && pathname === '/hub/a') {
      addCorsHeaders(req, res);
      res.writeHead(204);
      res.end();
      return true;
    }

    const addr = clientAddressOf(req);
    const cookies = parseCookies(req.headers.cookie);
    const cookieSession = resolveSignedCookie(cookies[COOKIE_NAME] || '');
    const currentUser = cookieSession ? cookieSession.user : '';

    if (pathname.startsWith('/hub/desktop/')) {
      if (parsedUrl.search) {
        sendDesktopJson(res, 404, { error: 'not_found' });
        return true;
      }
      if (req.headers.origin !== undefined || req.headers['sec-fetch-site'] !== undefined || req.headers.cookie !== undefined) {
        sendDesktopJson(res, 403, { error: 'origin' });
        return true;
      }
      if (pathname === '/hub/desktop/start') {
        if (req.method !== 'POST') {
          sendDesktopJson(res, 405, { error: 'method' }, { Allow: 'POST' });
          return true;
        }
        if (!rateDesktopStart.take(addr)) {
          sendDesktopJson(res, 429, { error: 'rate' }, { 'Retry-After': '6' });
          return true;
        }
        const rawBody = await readRequestBody(req, 512);
        if (rawBody.trim()) {
          try {
            const parsed = JSON.parse(rawBody);
            if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) {
              sendDesktopJson(res, 400, { error: 'body' });
              return true;
            }
          } catch (_err) {
            sendDesktopJson(res, 400, { error: 'body' });
            return true;
          }
        }
        pruneDesktopHandoffs();
        const pollToken = crypto.randomBytes(32).toString('hex');
        const loginCode = crypto.randomBytes(16).toString('hex');
        const userCode = generateUserCode();
        const pollKey = sha256Hex(pollToken);
        const codeKey = sha256Hex(loginCode);
        const exp = nowFn() + DEV_DESKTOP_START_TTL_MS;
        desktopCodes.set(codeKey, { exp, pollKey, userCode, addr });
        desktopPolls.set(pollKey, { exp, codeKey, addr, done: false, token: null });
        while (desktopPolls.size > DEV_DESKTOP_PENDING_MAX) {
          const oldest = desktopPolls.keys().next().value;
          const dropped = desktopPolls.get(oldest);
          desktopPolls.delete(oldest);
          if (dropped) {
            if (dropped.done && dropped.token) sessions.delete(sha256Hex(dropped.token));
            desktopCodes.delete(dropped.codeKey);
          }
        }
        sendDesktopJson(res, 200, {
          login_url: `${safeOriginForRequest(req)}/hub/login?desktop=${loginCode}`,
          poll_token: pollToken,
          user_code: userCode,
          expires_in: Math.floor(DEV_DESKTOP_START_TTL_MS / 1000),
        });
        return true;
      }

      if (pathname === '/hub/desktop/poll') {
        if (req.method !== 'POST') {
          sendDesktopJson(res, 405, { error: 'method' }, { Allow: 'POST' });
          return true;
        }
        if (!rateDesktopPoll.take(addr)) {
          sendDesktopJson(res, 429, { error: 'rate' }, { 'Retry-After': '2' });
          return true;
        }
        const ctype = String(req.headers['content-type'] || '').split(';')[0].trim().toLowerCase();
        if (ctype !== 'application/json') {
          sendDesktopJson(res, 415, { error: 'type' });
          return true;
        }
        let body;
        try {
          const rawBody = await readRequestBody(req, 512);
          body = JSON.parse(rawBody);
        } catch (_err) {
          sendDesktopJson(res, 400, { error: 'body' });
          return true;
        }
        const pollToken = body && typeof body === 'object' ? body.poll_token : null;
        if (typeof pollToken !== 'string' || !HEX_64_RE.test(pollToken)) {
          sendDesktopJson(res, 400, { error: 'poll_token' });
          return true;
        }
        pruneDesktopHandoffs();
        const pollKey = sha256Hex(pollToken);
        const entry = desktopPolls.get(pollKey);
        if (!entry || entry.exp <= nowFn()) {
          desktopPolls.delete(pollKey);
          sendDesktopJson(res, 404, { error: 'expired' });
          return true;
        }
        if (entry.addr && entry.addr !== addr) {
          sendDesktopJson(res, 403, { error: 'address' });
          return true;
        }
        if (!entry.done) {
          sendDesktopJson(res, 200, { done: false });
          return true;
        }
        const resolved = resolveSessionToken(entry.token, 'desktop');
        if (!resolved) {
          sendDesktopJson(res, 404, { error: 'expired' });
          return true;
        }
        desktopPolls.delete(pollKey);
        desktopCodes.delete(entry.codeKey);
        const you = buildYouPayload(resolved.user);
        sendDesktopJson(res, 200, {
          done: true,
          token: entry.token,
          you: you ? { ...you, mod: isMod(you.role) } : null,
          play: buildPlayPayload(resolved.user, clientAddressOf(req)),
        });
        return true;
      }

      if (pathname === '/hub/desktop/me') {
        if (req.method !== 'GET') {
          sendDesktopJson(res, 405, { error: 'method' }, { Allow: 'GET' });
          return true;
        }
        if (!rateSession.take(addr)) {
          sendDesktopJson(res, 429, { error: 'rate' }, { 'Retry-After': '5' });
          return true;
        }
        const token = extractBearerToken(req);
        const resolved = resolveSessionToken(token, 'desktop');
        if (!resolved) {
          sendDesktopJson(res, 401, { error: 'login' });
          return true;
        }
        const you = buildYouPayload(resolved.user);
        sendDesktopJson(res, 200, {
          login: true,
          ...(discordCfg.clientId ? { discord_client_id: discordCfg.clientId } : {}),
          you: you ? { ...you, mod: isMod(you.role) } : null,
          play: buildPlayPayload(resolved.user, clientAddressOf(req)),
        });
        return true;
      }

      if (pathname === '/hub/desktop/active-match') {
        if (req.method !== 'GET' && req.method !== 'POST' && req.method !== 'DELETE') {
          sendDesktopJson(res, 405, { error: 'method' }, { Allow: 'GET, POST, DELETE' });
          return true;
        }
        if (!rateSession.take(addr)) {
          sendDesktopJson(res, 429, { error: 'rate' }, { 'Retry-After': '5' });
          return true;
        }
        const token = extractBearerToken(req);
        const resolved = resolveSessionToken(token, 'desktop');
        if (!resolved) {
          sendDesktopJson(res, 401, { error: 'login' });
          return true;
        }
        const userKey = String(resolved.user).toLowerCase();
        if (req.method === 'GET') {
          sendDesktopJson(res, 200, { match: getActiveMatchForUser(resolved.user) });
          return true;
        }
        const rawBody = await readRequestBody(req, 512).catch(() => null);
        if (rawBody === null) {
          sendDesktopJson(res, 413, { error: 'body' });
          return true;
        }
        if (req.method === 'POST') {
          const parsed = parseActiveMatchBody(rawBody);
          if (!parsed) {
            sendDesktopJson(res, 400, { error: 'bad' });
            return true;
          }
          const nowSec = Math.floor(nowFn() / 1000);
          activeMatches.set(userKey, { ...parsed, updated: nowSec, expires: nowSec + ACTIVE_MATCH_TTL_SEC });
          sendDesktopJson(res, 200, { ok: true, updated: nowSec, expires: nowSec + ACTIVE_MATCH_TTL_SEC });
          return true;
        }
        let delBody = {};
        if (rawBody && rawBody.trim()) {
          try { delBody = JSON.parse(rawBody); } catch (_err) {
            sendDesktopJson(res, 400, { error: 'bad' });
            return true;
          }
        }
        const existing = activeMatches.get(userKey);
        if (existing) {
          const matchRoom = typeof delBody.room === 'string' && delBody.room ? delBody.room : '';
          const matchKey = typeof delBody.seat_key === 'string' && delBody.seat_key ? delBody.seat_key.toLowerCase() : '';
          if ((!matchRoom || existing.room === matchRoom) && (!matchKey || existing.seat_key === matchKey)) {
            activeMatches.delete(userKey);
          }
        }
        sendDesktopJson(res, 200, { ok: true });
        return true;
      }

      if (pathname === '/hub/desktop/logout') {
        if (req.method !== 'POST') {
          sendDesktopJson(res, 405, { error: 'method' }, { Allow: 'POST' });
          return true;
        }
        if (!rateSession.take(addr)) {
          sendDesktopJson(res, 429, { error: 'rate' }, { 'Retry-After': '5' });
          return true;
        }
        const token = extractBearerToken(req);
        const resolved = resolveSessionToken(token, 'desktop');
        if (!resolved) {
          sendDesktopJson(res, 401, { error: 'login' });
          return true;
        }
        sessions.delete(resolved.sessionKey);
        closeSessionSockets(resolved.sessionKey);
        sendDesktopJson(res, 200, { ok: true });
        return true;
      }

      sendDesktopJson(res, 404, { error: 'not_found' });
      return true;
    }

    if (pathname === '/hub/img/up') {
      if (parsedUrl.search) {
        sendJson(req, res, 404, { error: 'not_found' });
        return true;
      }
      if (req.method !== 'POST') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'POST' });
        return true;
      }
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
      if (!isAllowedDevOrigin(origin, req) || secFetchSite !== 'same-origin') {
        sendJson(req, res, 403, { error: 'origin' });
        return true;
      }
      const ctype = String(req.headers['content-type'] || '').trim().toLowerCase();
      const xImg = String(req.headers['x-ants-image'] || '').trim();
      if (ctype !== 'application/octet-stream' || xImg !== '1') {
        sendJson(req, res, 415, { error: 'type' });
        return true;
      }
      if (!cookieSession || !cookieSession.user || cookieSession.kind !== 'web') {
        sendJson(req, res, 401, { error: 'login' });
        return true;
      }
      const lowerUploader = cookieSession.user.toLowerCase();
      const muteExp = mutedUsers.get(lowerUploader) || 0;
      if (bannedUsers.has(lowerUploader) || muteExp > nowFn() || noimagesUsers.has(lowerUploader)) {
        sendJson(req, res, 403, { error: 'images' });
        return true;
      }
      const rawCl = req.headers['content-length'];
      const clStr = typeof rawCl === 'string' ? rawCl.trim() : '';
      if (req.headers['transfer-encoding'] !== undefined || !/^\d{1,15}$/.test(clStr)) {
        sendJson(req, res, 411, { error: 'length' });
        return true;
      }
      const declaredLen = Number(clStr);
      if (!Number.isInteger(declaredLen) || declaredLen < 1) {
        sendJson(req, res, 411, { error: 'length' });
        return true;
      }
      if (declaredLen > DEV_IMG_MAX_UPLOAD_BYTES) {
        sendJson(req, res, 413, { error: 'big' });
        return true;
      }
      prunePendingImages();
      let userPending = 0;
      for (const entry of pendingImages.values()) {
        if (entry && entry.ownerLower === lowerUploader) userPending++;
      }
      if (userPending >= DEV_IMG_MAX_PENDING_PER_USER) {
        sendJson(req, res, 429, { error: 'rate' }, { 'Retry-After': '20' });
        return true;
      }
      const usage = getImageStoreUsage();
      if (usage.count >= DEV_IMG_MAX_COUNT || usage.bytes + declaredLen > DEV_IMG_MAX_TOTAL_BYTES) {
        sendJson(req, res, 503, { error: 'full' });
        return true;
      }
      const bodyRes = await readRequestBuffer(req, DEV_IMG_MAX_UPLOAD_BYTES, declaredLen, 30000);
      if (!bodyRes.ok) {
        sendJson(req, res, bodyRes.status || 400, { error: bodyRes.error || 'body' });
        return true;
      }
      const parsedImg = parseImageBuffer(bodyRes.buffer);
      if (!parsedImg.ok) {
        sendJson(req, res, parsedImg.status || 415, { error: parsedImg.error || 'type' });
        return true;
      }
      if (bannedUsers.has(lowerUploader) || noimagesUsers.has(lowerUploader)) {
        sendJson(req, res, 403, { error: 'images' });
        return true;
      }
      const id = crypto.randomBytes(16).toString('hex');
      pendingImages.set(id, {
        id,
        ownerLower: lowerUploader,
        ownerName: cookieSession.user,
        x: parsedImg.ext,
        mime: parsedImg.mime,
        w: parsedImg.w,
        h: parsedImg.h,
        tw: parsedImg.tw,
        th: parsedImg.th,
        anim: parsedImg.anim,
        still: parsedImg.still,
        bytes: bodyRes.buffer,
        createdAt: nowFn(),
      });
      sendJson(req, res, 200, {
        id,
        w: parsedImg.w,
        h: parsedImg.h,
        x: parsedImg.ext,
        anim: parsedImg.anim,
        still: parsedImg.still,
      });
      return true;
    }

    if (pathname.startsWith('/hub/img/')) {
      if (parsedUrl.search) {
        sendJson(req, res, 404, { error: 'not_found' });
        return true;
      }
      if (req.method !== 'GET' && req.method !== 'HEAD') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'GET, HEAD' });
        return true;
      }
      const m = DEV_IMG_PATH_RE.exec(pathname);
      if (!m) {
        sendJson(req, res, 404, { error: 'not_found' });
        return true;
      }
      const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
      if (secFetchSite === 'cross-site' || secFetchSite === 'same-site') {
        sendJson(req, res, 403, { error: 'origin' });
        return true;
      }
      const [, imgId, thumbPart, reqExt] = m;
      const entry = storedImages.get(imgId);
      const isThumb = Boolean(thumbPart);
      if (!entry || (isThumb ? reqExt !== 'jpg' : reqExt !== entry.x)) {
        sendJson(req, res, 404, { error: 'not_found' });
        return true;
      }
      addCorsHeaders(req, res);
      res.writeHead(200, {
        'Content-Type': entry.mime,
        'Content-Length': entry.bytes.length,
        'Cache-Control': 'private, no-cache',
        'Content-Security-Policy': "default-src 'none'; sandbox",
        'Cross-Origin-Resource-Policy': 'same-origin',
        'Referrer-Policy': 'no-referrer',
        'X-Content-Type-Options': 'nosniff',
      });
      if (req.method === 'HEAD') res.end();
      else res.end(entry.bytes);
      return true;
    }

    if (pathname === '/hub/active-match') {
      if (req.headers.authorization) {
        sendJson(req, res, 401, { error: 'login' }, { 'Cache-Control': 'no-store' });
        return true;
      }
      if (req.method !== 'GET' && req.method !== 'POST' && req.method !== 'DELETE') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'GET, POST, DELETE', 'Cache-Control': 'no-store' });
        return true;
      }
      if (!currentUser) {
        sendJson(req, res, 401, { error: 'login' }, { 'Cache-Control': 'no-store' });
        return true;
      }
      const userKey = String(currentUser).toLowerCase();
      if (req.method === 'GET') {
        sendJson(req, res, 200, { match: getActiveMatchForUser(currentUser) }, { 'Cache-Control': 'no-store' });
        return true;
      }
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (!isAllowedDevOrigin(origin, req) || String(req.headers['x-ants-active-match'] || '').trim() !== '1') {
        sendJson(req, res, 403, { error: 'origin' }, { 'Cache-Control': 'no-store' });
        return true;
      }
      const rawBody = await readRequestBody(req, 512).catch(() => null);
      if (rawBody === null) {
        sendJson(req, res, 413, { error: 'body' }, { 'Cache-Control': 'no-store' });
        return true;
      }
      if (req.method === 'POST') {
        const parsed = parseActiveMatchBody(rawBody);
        if (!parsed) {
          sendJson(req, res, 400, { error: 'bad' }, { 'Cache-Control': 'no-store' });
          return true;
        }
        const nowSec = Math.floor(nowFn() / 1000);
        activeMatches.set(userKey, { ...parsed, updated: nowSec, expires: nowSec + ACTIVE_MATCH_TTL_SEC });
        sendJson(req, res, 200, { ok: true, updated: nowSec, expires: nowSec + ACTIVE_MATCH_TTL_SEC }, { 'Cache-Control': 'no-store' });
        return true;
      }
      let delBody = {};
      if (rawBody && rawBody.trim()) {
        try { delBody = JSON.parse(rawBody); } catch (_err) {
          sendJson(req, res, 400, { error: 'bad' }, { 'Cache-Control': 'no-store' });
          return true;
        }
      }
      const existing = activeMatches.get(userKey);
      if (existing) {
        const matchRoom = typeof delBody.room === 'string' && delBody.room ? delBody.room : '';
        const matchKey = typeof delBody.seat_key === 'string' && delBody.seat_key ? delBody.seat_key.toLowerCase() : '';
        if ((!matchRoom || existing.room === matchRoom) && (!matchKey || existing.seat_key === matchKey)) {
          activeMatches.delete(userKey);
        }
      }
      sendJson(req, res, 200, { ok: true }, { 'Cache-Control': 'no-store' });
      return true;
    }

    if (pathname === '/hub/me') {
      const you = buildYouPayload(currentUser);
      sendJson(req, res, 200, {
        login: true,
        authenticated: Boolean(currentUser),
        discordOAuth: discordCfg.enabled,
        ...(discordCfg.clientId ? { discord_client_id: discordCfg.clientId } : {}),
        you: you ? { ...you, mod: isMod(you.role) } : null,
        ...(currentUser ? { play: buildPlayPayload(currentUser, clientAddressOf(req)) } : {}),
      });
      return true;
    }

    if (pathname === '/hub/settings') {
      if (parsedUrl.search) {
        sendJson(req, res, 404, { error: 'not_found' });
        return true;
      }
      if (req.method !== 'GET' && req.method !== 'PUT') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'GET, PUT' });
        return true;
      }
      if (!rateSession.take(addr)) {
        sendJson(req, res, 429, { error: 'rate' }, { 'Retry-After': '5' });
        return true;
      }
      const hasBrowserHdr =
        req.headers.origin !== undefined ||
        req.headers.cookie !== undefined ||
        req.headers['sec-fetch-site'] !== undefined;
      let authedUser = '';
      if (!hasBrowserHdr) {
        const token = extractBearerToken(req);
        const resolved = resolveSessionToken(token, 'desktop');
        if (resolved && resolved.user) authedUser = resolved.user;
      } else {
        const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
        if (req.method === 'PUT' && !isAllowedDevOrigin(origin, req)) {
          sendJson(req, res, 403, { error: 'origin' });
          return true;
        }
        if (origin && !isAllowedDevOrigin(origin, req)) {
          sendJson(req, res, 403, { error: 'origin' });
          return true;
        }
        authedUser = currentUser;
      }
      if (!authedUser) {
        sendJson(req, res, 401, { error: 'login' });
        return true;
      }
      const key = authedUser.toLowerCase();
      if (req.method === 'GET') {
        const stored = userSettingsByUser.get(key) || { settings: {}, updated: 0 };
        sendJson(req, res, 200, { settings: { ...stored.settings }, updated: stored.updated });
        return true;
      }
      const ctype = String(req.headers['content-type'] || '').split(';')[0].trim().toLowerCase();
      if (ctype !== 'application/json') {
        sendJson(req, res, 415, { error: 'type' });
        return true;
      }
      const clHeader = req.headers['content-length'];
      if (clHeader !== undefined) {
        const clNum = Number(clHeader);
        if (!Number.isInteger(clNum) || clNum < 0) {
          sendJson(req, res, 400, { error: 'body' });
          return true;
        }
        if (clNum > 4096) {
          sendJson(req, res, 413, { error: 'big' });
          return true;
        }
      }
      const bodyRes = await readRequestBuffer(req, 4096);
      if (!bodyRes.ok) {
        sendJson(req, res, bodyRes.status || 400, { error: bodyRes.error || 'body' });
        return true;
      }
      const rawBody = bodyRes.buffer.toString('utf8');
      let parsed;
      try {
        parsed = JSON.parse(rawBody);
      } catch (_err) {
        sendJson(req, res, 400, { error: 'body' });
        return true;
      }
      if (!parsed || typeof parsed !== 'object' || Array.isArray(parsed)) {
        sendJson(req, res, 400, { error: 'settings' });
        return true;
      }
      const BOOL_KEYS = new Set([
        'hideTutorialBanner', 'uiAudioMuted', 'notifyJoinSound', 'notifyLeaveSound',
        'notifyLobbyChatSound', 'chatChimeMuted', 'mute', 'zoomEnabled',
        'showFps', 'showPing', 'healthChanges', 'autoPlayPotg', 'attackAlerts', 'chat',
      ]);
      const INT_RANGES = {
        uiAudioVolume: [0, 100], master: [0, 100], soundVolume: [0, 100],
        musicVolume: [0, 100], weatherVolume: [0, 100], cantGoVolume: [0, 100],
        scrollSpeed: [0, 99], cursorSize: [0, 99], startCardSeconds: [0, 30],
      };
      const ENUMS = {
        lobbySoundPack: new Set(['classic', 'tactical', 'retro', 'soft', 'muted']),
        lobbyViewMode: new Set(['tiles', 'list']),
        antHealth: new Set(['hurt', 'all', 'off']),
        antHealthStyle: new Set(['bar', 'number']),
        chatFilter: new Set(['all', 'team']),
      };
      const HOTKEY_KEYS = new Set([
        'select_all', 'home_hill', 'next_ant', 'prev_ant', 'stop', 'health_marks',
        'quick_ping', 'open_settings', 'quit_dialog', 'vote_wait', 'vote_continue',
        'jump_alert',
      ]);
      const replace = parsed.replace === true;
      if (parsed.replace !== undefined && typeof parsed.replace !== 'boolean') {
        sendJson(req, res, 400, { error: 'settings' });
        return true;
      }
      let src = parsed;
      if (Object.prototype.hasOwnProperty.call(parsed, 'settings')) {
        if (!parsed.settings || typeof parsed.settings !== 'object' || Array.isArray(parsed.settings)) {
          sendJson(req, res, 400, { error: 'settings' });
          return true;
        }
        src = parsed.settings;
      }
      const patch = {};
      for (const [k, v] of Object.entries(src)) {
        if (BOOL_KEYS.has(k)) {
          if (typeof v !== 'boolean') { sendJson(req, res, 400, { error: 'settings' }); return true; }
          patch[k] = v;
        } else if (Object.prototype.hasOwnProperty.call(INT_RANGES, k)) {
          const [lo, hi] = INT_RANGES[k];
          if (!Number.isInteger(v) || v < lo || v > hi) { sendJson(req, res, 400, { error: 'settings' }); return true; }
          patch[k] = v;
        } else if (Object.prototype.hasOwnProperty.call(ENUMS, k)) {
          if (typeof v !== 'string' || !ENUMS[k].has(v)) { sendJson(req, res, 400, { error: 'settings' }); return true; }
          patch[k] = v;
        } else if (k === 'theme') {
          if (typeof v !== 'string' || !/^[a-z0-9][a-z0-9-]{0,39}$/.test(v)) { sendJson(req, res, 400, { error: 'settings' }); return true; }
          patch.theme = v;
        } else if (k === 'hotkeys') {
          if (!v || typeof v !== 'object' || Array.isArray(v)) { sendJson(req, res, 400, { error: 'settings' }); return true; }
          const hk = {};
          for (const [ak, chord] of Object.entries(v)) {
            if (!HOTKEY_KEYS.has(ak)) continue;
            if (typeof chord !== 'string' || !/^[\x20-\x7e]{1,32}$/.test(chord.trim())) { sendJson(req, res, 400, { error: 'settings' }); return true; }
            hk[ak] = chord.trim();
          }
          patch.hotkeys = hk;
        }
      }
      const prev = !replace && userSettingsByUser.has(key) ? userSettingsByUser.get(key).settings : {};
      const merged = { ...prev, ...patch };
      if (patch.hotkeys && prev.hotkeys && !replace) {
        merged.hotkeys = { ...prev.hotkeys, ...patch.hotkeys };
      }
      const updated = Math.floor(nowFn() / 1000);
      userSettingsByUser.set(key, { settings: merged, updated });
      sendJson(req, res, 200, { settings: merged, updated });
      return true;
    }

    if (pathname === '/hub/logout') {
      if (req.method !== 'POST') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'POST' });
        return true;
      }
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (!isAllowedDevOrigin(origin, req)) {
        sendJson(req, res, 403, { error: 'origin' });
        return true;
      }
      if (cookieSession) {
        sessions.delete(cookieSession.sessionKey);
        closeSessionSockets(cookieSession.sessionKey);
      }
      sendJson(req, res, 200, { ok: true }, {
        'Set-Cookie': `${COOKIE_NAME}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax`,
      });
      return true;
    }

    if (pathname === '/hub/done') {
      sendHtml(req, res, 200, renderDoneHtml(currentUser || 'DevUser'));
      return true;
    }

    if (pathname === '/hub/callback') {
      if (!rateLogin.take(addr)) {
        sendErrorHtml(req, res, 429, 'Too many tries', 'Wait a minute and start sign-in again.');
        return true;
      }
      if (!discordCfg.enabled) {
        sendErrorHtml(req, res, 400, 'Discord OAuth is not configured', 'Configure Discord credentials or use dev sign-in.');
        return true;
      }
      const errParam = parsedUrl.searchParams.get('error');
      const code = parsedUrl.searchParams.get('code') || '';
      const state = parsedUrl.searchParams.get('state') || '';
      const cookieState = cookies[OAUTH_STATE_COOKIE] || '';
      pruneOAuthStates();
      const stateEntry = state ? oauthStates.get(state) : null;
      const validState = Boolean(state && cookieState && state === cookieState && stateEntry);
      if (state) oauthStates.delete(state);

      if (errParam || !code || !validState) {
        console.warn(
          `[dev_stack] /hub/callback rejected: err=${JSON.stringify(errParam)} hasCode=${Boolean(code)} hasState=${Boolean(state)} hasCookieState=${Boolean(cookieState)} stateMatch=${Boolean(state && cookieState && state === cookieState)} hasStateEntry=${Boolean(stateEntry)} host=${JSON.stringify(req.headers.host || '')}`
        );
        sendHtml(
          req,
          res,
          400,
          `<!doctype html><html><body style="background:#0c121a;color:#eef3f8;font-family:system-ui;display:flex;align-items:center;justify-content:center;min-height:100vh;"><div><h2>Discord login canceled or invalid</h2><p><a href="/hub/login" style="color:#f0bc56;">Try again</a> · <a href="/hub/login?dev=1" style="color:#9eb0c4;">Use dev presets</a></p></div></body></html>`,
          { 'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax` }
        );
        return true;
      }

      try {
        const tokenBody = new URLSearchParams({
          client_id: discordCfg.clientId,
          client_secret: discordCfg.clientSecret,
          grant_type: 'authorization_code',
          code,
          redirect_uri: discordCfg.redirectUri,
        }).toString();

        const tokenRes = await httpsRequestJson(
          'https://discord.com/api/v10/oauth2/token',
          {
            method: 'POST',
            headers: {
              'Content-Type': 'application/x-www-form-urlencoded',
              'Content-Length': Buffer.byteLength(tokenBody),
            },
          },
          tokenBody
        );

        const accessToken = tokenRes.status === 200 && tokenRes.json && typeof tokenRes.json.access_token === 'string'
          ? tokenRes.json.access_token
          : '';
        if (!accessToken) {
          throw new Error(`Discord token exchange failed (HTTP ${tokenRes.status})`);
        }

        const meRes = await httpsRequestJson('https://discord.com/api/v10/users/@me', {
          method: 'GET',
          headers: {
            Authorization: `Bearer ${accessToken}`,
            Accept: 'application/json',
          },
        });
        if (meRes.status !== 200 || !meRes.json || !meRes.json.id) {
          throw new Error(`Discord profile lookup failed (HTTP ${meRes.status})`);
        }

        const displayName = sanitizeUsername(meRes.json.global_name || meRes.json.username || 'DiscordUser');
        const userId = String(meRes.json.id).replace(/[^0-9]/g, '');
        const avatarHash = typeof meRes.json.avatar === 'string' ? meRes.json.avatar.replace(/[^A-Za-z0-9_]/g, '') : '';
        const avatarUrl =
          userId && avatarHash
            ? `https://cdn.discordapp.com/avatars/${userId}/${avatarHash}.png?size=64`
            : '';

        const resolvedRole = await resolveDiscordRole(userId, discordCfg);
        const existingProf = getProfileForAccount(displayName);
        const profile = {
          name: displayName,
          avatar: avatarUrl,
          role: resolvedRole,
          nick: existingProf && existingProf.nick ? existingProf.nick : '',
          tag: existingProf && existingProf.tag ? existingProf.tag : '',
          nickat: existingProf && Number.isFinite(existingProf.nickat) ? existingProf.nickat : 0,
        };
        userProfiles.set(displayName, profile);
        saveUserProfiles();
        if (stateEntry && stateEntry.desktop && stateEntry.pollKey) {
          const completed = completeDesktopPoll(stateEntry.pollKey, displayName);
          sendHtml(
            req,
            res,
            completed ? 200 : 400,
            completed
              ? renderDesktopDoneHtml()
              : `<!doctype html><html><body style="background:#0c121a;color:#eef3f8;font-family:system-ui;display:flex;align-items:center;justify-content:center;min-height:100vh;"><div><h2>That login has run out</h2><p>Return to Ants and start sign-in again.</p></div></body></html>`,
            { 'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax` }
          );
          return true;
        }
        const sessionToken = createSessionForUser(displayName, 'web');
        const nextLocation = stateEntry && stateEntry.next === '/admin' ? '/admin' : '/hub/done';
        addCorsHeaders(req, res);
        res.writeHead(302, {
          'Set-Cookie': [
            `${COOKIE_NAME}=${signSessionToken(sessionToken)}; Path=/; Max-Age=604800; HttpOnly; SameSite=Lax`,
            `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax`,
          ],
          Location: nextLocation,
          'Cache-Control': 'no-store',
        });
        res.end();
        return true;
      } catch (err) {
        console.error('[dev_stack] Discord OAuth callback error:', err && err.message ? err.message : String(err));
        const fallbackHint = allowDevBypass
          ? `<p><a href="/hub/login?dev=1" style="color:#f0bc56;">Use dev presets instead</a></p>`
          : '';
        sendHtml(
          req,
          res,
          502,
          `<!doctype html><html><body style="background:#0c121a;color:#eef3f8;font-family:system-ui;display:flex;align-items:center;justify-content:center;min-height:100vh;"><div><h2>Discord login unavailable</h2><p>${escapeHtml(err && err.message ? err.message : 'Check your Discord app credentials and redirect URI.')}</p>${fallbackHint}</div></body></html>`,
          { 'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax` }
        );
        return true;
      }
    }

    if (pathname === '/hub/auth/account') {
      res.writeHead(302, { Location: '/hub/login' + parsedUrl.search });
      res.end();
      return true;
    }
    if (pathname === '/hub/login/confirm') {
      if (parsedUrl.search) {
        sendErrorHtml(req, res, 404, 'Not found');
        return true;
      }
      if (req.method !== 'POST') {
        sendErrorHtml(req, res, 405, 'Method not allowed', 'Use the confirmation form to sign in.', { Allow: 'POST' });
        return true;
      }
      if (!rateLogin.take(addr)) {
        sendErrorHtml(req, res, 429, 'Too many tries', 'Wait a minute and start sign-in again.');
        return true;
      }
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
      if (!isAllowedDevOrigin(origin, req) || (secFetchSite && secFetchSite !== 'same-origin')) {
        console.warn(`[dev_stack] Rejected /hub/login/confirm (403 Forbidden origin): origin=${JSON.stringify(origin)} sec-fetch-site=${JSON.stringify(secFetchSite)} host=${JSON.stringify(req.headers.host || '')} localPort=${req.socket && req.socket.localPort}`);
        sendErrorHtml(req, res, 403, 'Forbidden origin', 'Start sign-in directly from Ants & Uncles.');
        return true;
      }
      const rawBody = await readRequestBody(req, 512);
      const params = new URLSearchParams(rawBody);
      const desktopCode = String(params.get('code') || '').trim();
      const csrf = String(params.get('csrf') || '').trim();
      const cookieCsrf = String(cookies[OAUTH_STATE_COOKIE] || '').trim();

      pruneDesktopHandoffs();
      const confirmEntry = csrf ? desktopConfirms.get(csrf) : null;
      if (csrf) desktopConfirms.delete(csrf);

      const codeKey = HEX_32_RE.test(desktopCode) ? sha256Hex(desktopCode) : '';
      const validCsrf = Boolean(
        csrf &&
        cookieCsrf &&
        timingSafeHexEqual(csrf, cookieCsrf) &&
        confirmEntry &&
        confirmEntry.exp > nowFn() &&
        confirmEntry.addr === addr &&
        confirmEntry.codeKey === codeKey
      );
      if (!validCsrf) {
        sendErrorHtml(
          req,
          res,
          403,
          'Confirmation expired or invalid',
          'This confirmation link was already used or expired. Return to Ants & Uncles and start sign-in again.',
          { 'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax` }
        );
        return true;
      }

      // Atomically consume desktop_code_key (single attempt).
      const codeEntry = desktopCodes.get(codeKey);
      desktopCodes.delete(codeKey);
      if (!codeEntry || codeEntry.exp <= nowFn() || codeEntry.addr !== addr || !desktopPolls.has(codeEntry.pollKey)) {
        sendErrorHtml(
          req,
          res,
          400,
          'That login has run out',
          'Return to Ants & Uncles and start sign-in again.',
          { 'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax` }
        );
        return true;
      }

      if (discordCfg.enabled && (!allowDevBypass || (!params.get('user') && !params.get('username')))) {
        pruneOAuthStates();
        const state = crypto.randomBytes(16).toString('hex');
        oauthStates.set(state, { exp: nowFn() + 10 * 60 * 1000, pollKey: codeEntry.pollKey, desktop: true });
        const authUrl = new URL('https://discord.com/oauth2/authorize');
        authUrl.searchParams.set('client_id', discordCfg.clientId);
        authUrl.searchParams.set('response_type', 'code');
        authUrl.searchParams.set('scope', 'identify');
        authUrl.searchParams.set('redirect_uri', discordCfg.redirectUri);
        authUrl.searchParams.set('state', state);
        authUrl.searchParams.set('prompt', 'consent');
        addCorsHeaders(req, res);
        res.writeHead(302, {
          'Set-Cookie': `${OAUTH_STATE_COOKIE}=${state}; Path=/; Max-Age=600; HttpOnly; SameSite=Lax`,
          Location: authUrl.toString(),
          'Referrer-Policy': 'no-referrer',
          'Cache-Control': 'no-store',
        });
        res.end();
        return true;
      }

      const chosen = sanitizeUsername(params.get('user') || params.get('username') || '');
      if (!chosen) {
        sendErrorHtml(req, res, 400, 'Invalid username', 'Enter a valid username and try again.', {
          'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax`,
        });
        return true;
      }
      const completed = completeDesktopPoll(codeEntry.pollKey, chosen);
      if (completed) {
        sendHtml(req, res, 200, renderDesktopDoneHtml(), {
          'Content-Security-Policy': ERROR_PAGE_CSP,
          'X-Frame-Options': 'DENY',
          'Referrer-Policy': 'no-referrer',
          'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax`,
        });
      } else {
        sendErrorHtml(req, res, 400, 'Login expired', 'Return to Ants & Uncles and start sign-in again.', {
          'Set-Cookie': `${OAUTH_STATE_COOKIE}=; Path=/; Max-Age=0; HttpOnly; SameSite=Lax`,
        });
      }
      return true;
    }

    if (pathname === '/hub/login' || pathname === '/hub/login/select') {
      if (!rateLogin.take(addr)) {
        sendErrorHtml(req, res, 429, 'Too many tries', 'Wait a minute and start sign-in again.');
        return true;
      }
      const forceDevPresets = parsedUrl.searchParams.get('dev') === '1' && allowDevBypass;
      const desktopCode = (parsedUrl.searchParams.get('desktop') || '').trim();

      if (req.method === 'GET' && discordCfg.enabled && !forceDevPresets) {
        try {
          const reqParsed = new URL(safeOriginForRequest(req));
          const redirParsed = new URL(discordCfg.redirectUri);
          const reqPort = reqParsed.port || (reqParsed.protocol === 'https:' ? '443' : '80');
          const redirPort = redirParsed.port || (redirParsed.protocol === 'https:' ? '443' : '80');
          if (
            reqParsed.protocol === redirParsed.protocol &&
            reqPort === redirPort &&
            isLoopbackOriginHost(reqParsed.hostname) &&
            isLoopbackOriginHost(redirParsed.hostname) &&
            reqParsed.hostname.toLowerCase() !== redirParsed.hostname.toLowerCase()
          ) {
            const target = `${redirParsed.origin}${pathname}${parsedUrl.search || ''}`;
            addCorsHeaders(req, res);
            res.writeHead(302, { Location: target, 'Cache-Control': 'no-store' });
            res.end();
            return true;
          }
        } catch (_err) {}
      }

      if (req.method === 'GET' && desktopCode) {
        const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
        if (secFetchSite && secFetchSite !== 'same-origin' && secFetchSite !== 'none') {
          sendErrorHtml(req, res, 403, 'Forbidden cross-site request', 'Open sign-in directly from Ants & Uncles.');
          return true;
        }
        pruneDesktopHandoffs();
        const candidateKey = HEX_32_RE.test(desktopCode) ? sha256Hex(desktopCode) : '';
        const codeEntry = candidateKey ? desktopCodes.get(candidateKey) : null;
        if (
          !codeEntry ||
          codeEntry.exp <= nowFn() ||
          codeEntry.addr !== addr ||
          !desktopPolls.has(codeEntry.pollKey)
        ) {
          sendErrorHtml(req, res, 400, 'That login has run out', 'Return to Ants and start sign-in again.');
          return true;
        }
        const existingToken = String(cookies[OAUTH_STATE_COOKIE] || '').trim();
        const existingConfirm = existingToken && HEX_32_RE.test(existingToken) ? desktopConfirms.get(existingToken) : null;
        let confirmToken = '';
        if (
          existingConfirm &&
          existingConfirm.exp > nowFn() &&
          existingConfirm.codeKey === candidateKey &&
          existingConfirm.addr === addr
        ) {
          confirmToken = existingToken;
        } else {
          confirmToken = crypto.randomBytes(16).toString('hex');
          desktopConfirms.set(confirmToken, {
            exp: Math.min(codeEntry.exp, nowFn() + DEV_DESKTOP_START_TTL_MS),
            codeKey: candidateKey,
            addr,
          });
          while (desktopConfirms.size > DEV_DESKTOP_PENDING_MAX) {
            const oldestConfirm = desktopConfirms.keys().next().value;
            desktopConfirms.delete(oldestConfirm);
          }
        }
        const useDiscordOAuth = Boolean(discordCfg.enabled && !forceDevPresets);
        sendHtml(
          req,
          res,
          200,
          renderDesktopConfirmHtml(desktopCode, codeEntry.userCode, confirmToken, useDiscordOAuth),
          {
            'Set-Cookie': `${OAUTH_STATE_COOKIE}=${confirmToken}; Path=/; Max-Age=300; HttpOnly; SameSite=Lax`,
            'X-Frame-Options': 'DENY',
            'Referrer-Policy': 'strict-origin-when-cross-origin',
            'Content-Security-Policy':
              "default-src 'none'; style-src 'unsafe-inline'; base-uri 'none'; form-action 'self' https://discord.com; frame-ancestors 'none'",
          }
        );
        return true;
      }

      if (discordCfg.enabled && !forceDevPresets && req.method === 'GET') {
        pruneOAuthStates();
        const state = crypto.randomBytes(16).toString('hex');
        const nextPath = parsedUrl.searchParams.get('next') === 'admin' ? '/admin' : '/hub/done';
        oauthStates.set(state, { exp: nowFn() + 10 * 60 * 1000, pollKey: '', desktop: false, next: nextPath });
        const authUrl = new URL('https://discord.com/oauth2/authorize');
        authUrl.searchParams.set('client_id', discordCfg.clientId);
        authUrl.searchParams.set('response_type', 'code');
        authUrl.searchParams.set('scope', 'identify');
        authUrl.searchParams.set('redirect_uri', discordCfg.redirectUri);
        authUrl.searchParams.set('state', state);
        addCorsHeaders(req, res);
        res.writeHead(302, {
          'Set-Cookie': `${OAUTH_STATE_COOKIE}=${state}; Path=/; Max-Age=600; HttpOnly; SameSite=Lax`,
          Location: authUrl.toString(),
          'Referrer-Policy': 'no-referrer',
          'Cache-Control': 'no-store',
        });
        res.end();
        return true;
      }

      if (req.method === 'POST') {
        if (!allowDevBypass) {
          sendErrorHtml(req, res, 403, 'Dev preset login is disabled', 'Sign in with Discord instead.');
          return true;
        }
        const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
        if (!isAllowedDevOrigin(origin, req)) {
          sendErrorHtml(req, res, 403, 'Forbidden origin', 'Start sign-in from the local Ants & Uncles page.');
          return true;
        }
        const body = await readRequestBody(req, 4096);
        const params = new URLSearchParams(body);
        if (params.get('desktop')) {
          sendErrorHtml(req, res, 400, 'Invalid sign-in route', 'Use /hub/login/confirm for desktop sign-in.');
          return true;
        }
        const chosen = sanitizeUsername(params.get('user') || params.get('username') || '');
        if (!chosen) {
          sendErrorHtml(req, res, 400, 'Invalid username', 'Enter a valid username and try again.');
          return true;
        }
        const sessionToken = createSessionForUser(chosen, 'web');
        const nextLocation = params.get('next') === 'admin' ? '/admin' : '/hub/done';
        addCorsHeaders(req, res);
        res.writeHead(302, {
          'Set-Cookie': `${COOKIE_NAME}=${signSessionToken(sessionToken)}; Path=/; Max-Age=604800; HttpOnly; SameSite=Lax`,
          Location: nextLocation,
          'Cache-Control': 'no-store',
        });
        res.end();
        return true;
      }

      if (!allowDevBypass) {
        sendErrorHtml(req, res, 403, 'Dev preset login is disabled', 'Sign in with Discord instead.');
        return true;
      }
      sendHtml(req, res, 200, renderLoginHtml(currentUser, parsedUrl.searchParams.get('next') || ''));
      return true;
    }

    // ---- Local Dev Admin Page & Admin APIs (/admin, /admin/api/*, /hub/admin/api/*) ----
    function resolveAdminAccount(rawAccount, allowNewUsername) {
      if (typeof rawAccount !== 'string') return { error: 'bad' };
      const trimmed = rawAccount.trim();
      if (!trimmed || !DEV_ADMIN_ACCOUNT_RE.test(trimmed)) return { error: 'bad' };
      if (DEV_ADMIN_ID_SHAPED_RE.test(trimmed)) return { error: 'bad' };
      const clean = /^@[0-9]+$/.test(trimmed) ? trimmed.slice(1) : trimmed;
      if (DEV_ADMIN_REF_RE.test(clean)) {
        for (const map of [banMeta, muteMeta, noimagesMeta, hiddenPictures]) {
          for (const entry of map.values()) {
            if (entry && entry.ref === clean) {
              return { user: entry.name, lower: entry.name.toLowerCase(), ref: clean };
            }
          }
        }
        for (const peerInfo of clients.values()) {
          if (peerInfo && peerInfo.user && accountRefOf(peerInfo.user) === clean) {
            return { user: peerInfo.user, lower: peerInfo.user.toLowerCase(), ref: clean };
          }
        }
        for (const name of userProfiles.keys()) {
          if (accountRefOf(name) === clean) {
            return { user: name, lower: name.toLowerCase(), ref: clean };
          }
        }
        if (roleOverrides) {
          for (const name of Object.keys(roleOverrides)) {
            if (accountRefOf(name) === clean) {
              return { user: name, lower: name.toLowerCase(), ref: clean };
            }
          }
        }
        return { error: 'who' };
      }
      const lower = clean.toLowerCase();
      for (const map of [banMeta, muteMeta, noimagesMeta, hiddenPictures]) {
        const entry = map.get(lower);
        if (entry && entry.name) {
          return { user: entry.name, lower, ref: entry.ref || accountRefOf(entry.name) };
        }
      }
      const resolved = resolveModTarget(clean);
      if (resolved && resolved.user) {
        return { user: resolved.user, lower: resolved.user.toLowerCase(), ref: accountRefOf(resolved.user) };
      }
      if (allowNewUsername) {
        return { user: clean, lower, ref: accountRefOf(clean) };
      }
      return { error: 'who' };
    }

    function canAdminActOn(actorUser, actorRole, targetUser) {
      if (!actorUser || !targetUser) return false;
      if (actorUser.toLowerCase() === targetUser.toLowerCase()) return false;
      const targetRole = roleOfUser(targetUser);
      if (targetRole === 'owner') return false;
      if (actorRole === 'owner') return true;
      return !isAdmin(targetRole);
    }

    if (pathname === '/admin') {
      if (req.method !== 'GET' && req.method !== 'HEAD') {
        sendJson(req, res, 405, { error: 'method' }, { Allow: 'GET, HEAD' });
        return true;
      }
      const html = renderDevAdminHtml();
      const buf = Buffer.from(html, 'utf8');
      res.writeHead(200, {
        'Content-Type': 'text/html; charset=utf-8',
        'Content-Length': buf.length,
        'Cache-Control': 'no-store',
        'Content-Security-Policy': ADMIN_PAGE_CSP,
        'X-Frame-Options': 'DENY',
        'Referrer-Policy': 'no-referrer',
        'X-Robots-Tag': 'noindex, nofollow',
        'Permissions-Policy': ADMIN_PAGE_PERMISSIONS,
        'Cross-Origin-Opener-Policy': 'same-origin',
        'Cross-Origin-Embedder-Policy': 'require-corp',
        'X-Content-Type-Options': 'nosniff',
      });
      res.end(req.method === 'HEAD' ? undefined : buf);
      return true;
    }

    if (pathname === '/admin/') {
      res.writeHead(301, { Location: '/admin', 'Cache-Control': 'no-store' });
      res.end();
      return true;
    }

    if (pathname === '/admin.html') {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8', 'Cache-Control': 'no-store' });
      res.end('Not found');
      return true;
    }

    if ((req.method === 'GET' || req.method === 'HEAD') && DEV_ADMIN_STATIC_ASSETS.has(pathname)) {
      if (serveStaticFile(res, path.join(REPO_ROOT, 'web', pathname.slice(1)))) return true;
    }
    if ((req.method === 'GET' || req.method === 'HEAD') && pathname === '/site_topnav.js') {
      if (serveStaticFile(res, path.join(REPO_ROOT, 'web', 'site', 'site_topnav.js'))) return true;
    }

    if (pathname.startsWith('/admin/api/')) {
      const extraHdr = { 'X-Content-Type-Options': 'nosniff' };
      if (req.method !== 'GET' && req.method !== 'POST') {
        sendJson(req, res, 405, { error: 'method' }, { ...extraHdr, Allow: 'GET, POST' });
        return true;
      }
      if (!/^\/admin\/api\/[A-Za-z0-9/_-]{1,120}$/.test(pathname)) {
        sendJson(req, res, 404, { error: 'not_found' }, extraHdr);
        return true;
      }
      const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
      if (secFetchSite === 'cross-site' || secFetchSite === 'same-site') {
        sendJson(req, res, 403, { error: 'cross_site', message: "This request must come from the site's own page." }, extraHdr);
        return true;
      }
      const reqOrigin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (reqOrigin && !isAllowedDevOrigin(reqOrigin, req)) {
        sendJson(req, res, 403, { error: 'cross_site', message: "This request must come from the site's own page." }, extraHdr);
        return true;
      }
      if (!cookieSession || !cookieSession.user || cookieSession.kind !== 'web') {
        sendJson(req, res, 401, { error: 'not_signed_in', message: 'Log in with Discord.' }, extraHdr);
        return true;
      }
      const adminRole = roleOfUser(cookieSession.user);
      if (!isAdmin(adminRole)) {
        sendJson(req, res, 403, { error: 'not_allowed', message: "This page is for the site's admins." }, extraHdr);
        return true;
      }
      const actorRef = accountRefOf(cookieSession.user);
      const expectedCsrf = makeAdminCsrf(cookieSession.sessionKey, actorRef);
      if (req.method === 'POST') {
        const ctype = String(req.headers['content-type'] || '').split(';')[0].trim().toLowerCase();
        if (ctype !== 'application/json') {
          sendJson(req, res, 415, { error: 'type' }, extraHdr);
          return true;
        }
        const sentCsrf = typeof req.headers['x-ants-csrf'] === 'string' ? req.headers['x-ants-csrf'].trim() : '';
        if (!timingSafeHexEqual(sentCsrf, expectedCsrf)) {
          sendJson(req, res, 403, { error: 'csrf' }, extraHdr);
          return true;
        }
      }

      const sub = pathname.slice('/admin/api/'.length);
      if ((req.method === 'GET' && sub === 'rooms') ||
          (req.method === 'POST' && /^rooms\/[A-Za-z0-9_-]{1,32}\/close$/.test(sub))) {
        await proxyRooms(req, res, pathname, cookieSession.user, actorRef, adminRole);
        return true;
      }
      if (req.method === 'GET' && sub === 'me') {
        sendJson(req, res, 200, {
          name: cookieSession.user,
          ref: actorRef,
          role: adminRole,
          csrf: expectedCsrf,
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'maps') {
        const stParam = parsedUrl.searchParams.get('state') || 'waiting';
        const validStates = new Set(['waiting', 'approved', 'declined', 'taken_down']);
        const stateName = validStates.has(stParam) ? stParam : 'waiting';
        sendJson(req, res, 200, {
          state: stateName,
          counts: { waiting: 0, approved: 0, declined: 0, taken_down: 0 },
          maps: [],
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'next-name') {
        const baseName = String(parsedUrl.searchParams.get('name') || 'Map').trim().slice(0, 50) || 'Map';
        sendJson(req, res, 200, { name: `${baseName} 2` }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'audit') {
        const kind = parsedUrl.searchParams.get('kind') || 'all';
        sendJson(req, res, 200, {
          kind,
          entries: [],
          untrusted: true,
          untrusted_fields: ['who', 'target', 'detail'],
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'bot-matches') {
        sendJson(req, res, 200, {
          matches: [],
          queues: [],
          cap: 8,
          queue_max: 1000,
          places: { people: 0, total: 64 },
          replays: true,
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'bot-schedules') {
        sendJson(req, res, 200, {
          schedules: [],
          scheduling: true,
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'bot-options') {
        sendJson(req, res, 200, {
          maps: DEV_BOT_ORIGINAL_MAPS,
          checking: 0,
          random_max_minutes: 30,
        }, extraHdr);
        return true;
      }
      if (req.method === 'GET' && sub === 'bot-rotation') {
        sendJson(req, res, 200, {
          lists: devBotRotationLists,
          defaults: devBotRotationDefaults,
          max: 100,
          checking: 0,
        }, extraHdr);
        return true;
      }
      if (req.method === 'POST' && sub === 'bot-rotation') {
        const parsed = await readJsonBodyStrict(req, 8192);
        if (!parsed.ok) {
          sendJson(req, res, parsed.status, { error: parsed.error }, extraHdr);
          return true;
        }
        const rulesKey = parsed.data.rules;
        const mapFiles = parsed.data.maps;
        if ((rulesKey !== 'highest-score' && rulesKey !== '187') || !Array.isArray(mapFiles)) {
          sendJson(req, res, 400, { error: 'bad' }, extraHdr);
          return true;
        }
        if (mapFiles.length === 0) {
          sendJson(req, res, 400, { error: 'empty' }, extraHdr);
          return true;
        }
        if (mapFiles.length > 100) {
          sendJson(req, res, 400, { error: 'too_many', max: 100 }, extraHdr);
          return true;
        }
        const byFile = new Map(DEV_BOT_ORIGINAL_MAPS.map((m) => [m.file, m]));
        const nextList = [];
        for (const f of mapFiles) {
          const found = byFile.get(f);
          if (!found) {
            sendJson(req, res, 400, { error: 'bad_map', file: String(f || '') }, extraHdr);
            return true;
          }
          nextList.push({
            file: found.file, name: found.name, group: found.group, width: found.width, height: found.height,
            players: found.players, minutes: found.minutes, places: found.places, random: found.random, state: 'ok',
          });
        }
        devBotRotationLists[rulesKey] = nextList;
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (req.method === 'POST' && sub === 'bot-rotation/reset') {
        const parsed = await readJsonBodyStrict(req, 1024);
        if (!parsed.ok) {
          sendJson(req, res, parsed.status, { error: parsed.error }, extraHdr);
          return true;
        }
        const rulesKey = parsed.data.rules;
        if (rulesKey !== 'highest-score' && rulesKey !== '187') {
          sendJson(req, res, 400, { error: 'bad' }, extraHdr);
          return true;
        }
        devBotRotationLists[rulesKey] = devBotRotationDefaults[rulesKey].map((m) => ({ ...m }));
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (req.method === 'POST' && sub === 'bot-matches') {
        sendJson(req, res, 503, { error: 'bots_off' }, extraHdr);
        return true;
      }
      if (req.method === 'POST' && sub === 'bot-matches/stop-all') {
        sendJson(req, res, 200, { ok: true, stopped: 0, dropped: 0 }, extraHdr);
        return true;
      }
      sendJson(req, res, 404, { error: 'not_found' }, extraHdr);
      return true;
    }

    if (pathname.startsWith('/admin/')) {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8', 'Cache-Control': 'no-store' });
      res.end('Not found');
      return true;
    }

    if (pathname.startsWith('/hub/admin/api/')) {
      const extraHdr = { 'X-Content-Type-Options': 'nosniff' };
      if (parsedUrl.search) {
        sendJson(req, res, 404, { error: 'not_found' }, extraHdr);
        return true;
      }
      const name = pathname.slice('/hub/admin/api/'.length);
      const isRead = DEV_HUB_ADMIN_READS.has(name);
      const isPost = DEV_HUB_ADMIN_POSTS.has(name);
      if (!isRead && !isPost) {
        sendJson(req, res, 404, { error: 'not_found' }, extraHdr);
        return true;
      }
      const wantMethod = isPost ? 'POST' : 'GET';
      if (req.method !== wantMethod) {
        sendJson(req, res, 405, { error: 'method' }, { ...extraHdr, Allow: wantMethod });
        return true;
      }
      const secFetchSite = typeof req.headers['sec-fetch-site'] === 'string' ? req.headers['sec-fetch-site'].trim().toLowerCase() : '';
      if (secFetchSite && secFetchSite !== 'same-origin') {
        sendJson(req, res, 403, { error: 'origin' }, extraHdr);
        return true;
      }
      const reqOrigin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (reqOrigin && !isAllowedDevOrigin(reqOrigin, req)) {
        sendJson(req, res, 403, { error: 'origin' }, extraHdr);
        return true;
      }
      if (isPost) {
        const ctype = String(req.headers['content-type'] || '').split(';')[0].trim().toLowerCase();
        if (ctype !== 'application/json') {
          sendJson(req, res, 415, { error: 'type' }, extraHdr);
          return true;
        }
      }
      if (!cookieSession || !cookieSession.user || cookieSession.kind !== 'web') {
        sendJson(req, res, 401, { error: 'login' }, extraHdr);
        return true;
      }
      const adminRole = roleOfUser(cookieSession.user);
      if (!isAdmin(adminRole)) {
        sendJson(req, res, 403, { error: 'admin' }, extraHdr);
        return true;
      }
      const actorRef = accountRefOf(cookieSession.user);
      const expectedCsrf = makeHubCsrf(cookieSession.sessionKey, actorRef);
      if (isPost) {
        const sentCsrf = typeof req.headers['x-ants-csrf'] === 'string' ? req.headers['x-ants-csrf'].trim() : '';
        if (!timingSafeHexEqual(sentCsrf, expectedCsrf)) {
          sendJson(req, res, 403, { error: 'csrf' }, extraHdr);
          return true;
        }
      }

      if (name === 'me') {
        sendJson(req, res, 200, {
          name: cookieSession.user,
          role: adminRole,
          csrf: expectedCsrf,
          untrusted: true,
          untrusted_fields: ['name'],
        }, extraHdr);
        return true;
      }
      if (name === 'bans') {
        const out = [];
        for (const lower of bannedUsers) {
          const m = banMeta.get(lower);
          out.push(m ? { ...m } : { ref: accountRefOf(lower), name: lower, at: hubStartedAtSec, by: 'command line', by_name: '' });
        }
        out.sort((a, b) => (b.at || 0) - (a.at || 0));
        const guests = [];
        for (const [address, ban] of guestBans) {
          if (ban.until <= nowFn()) guestBans.delete(address);
          else guests.push({ ref: ban.ref, name: ban.name, address, until: Number.isFinite(ban.until) ? Math.ceil(ban.until / 1000) : 0 });
        }
        for (const [address, ban] of ipBans) guests.push({ ...ban, address, until: 0 });
        const online = liveGuests().map(({ ref, name }) => ({ ref, name }));
        sendJson(req, res, 200, { bans: out, guests, online, untrusted: true, untrusted_fields: ['name', 'by_name'] }, extraHdr);
        return true;
      }
      if (name === 'mutes') {
        const now = nowFn();
        const out = [];
        for (const [lower, expMs] of mutedUsers.entries()) {
          if (expMs <= now) {
            mutedUsers.delete(lower);
            muteMeta.delete(lower);
            continue;
          }
          const m = muteMeta.get(lower);
          out.push(
            m
              ? { ...m, until: Math.floor(expMs / 1000) }
              : { ref: accountRefOf(lower), name: lower, until: Math.floor(expMs / 1000), by: 'command line', by_name: '' }
          );
        }
        out.sort((a, b) => (a.until || 0) - (b.until || 0));
        const guests = [];
        for (const [socket, guest] of clients) {
          if (!guest.user && socket.readyState === 1 && guest.guestMuteUntil > now) {
            guests.push({ ref: guest.muteRef, name: guest.guestName || guest.defaultGuestName, until: Math.ceil(guest.guestMuteUntil / 1000) });
          }
        }
        sendJson(req, res, 200, { mutes: out, guests, untrusted: true, untrusted_fields: ['name', 'by_name'] }, extraHdr);
        return true;
      }
      if (name === 'hidden') {
        const out = Array.from(hiddenPictures.values()).map((entry) => ({ ref: entry.ref, name: entry.name }));
        out.sort((a, b) => a.ref.localeCompare(b.ref));
        sendJson(req, res, 200, { hidden: out, untrusted: true, untrusted_fields: ['name'] }, extraHdr);
        return true;
      }
      if (name === 'imagesoff') {
        const out = [];
        for (const lower of noimagesUsers) {
          const m = noimagesMeta.get(lower);
          out.push(m ? { ...m } : { ref: accountRefOf(lower), name: lower, at: hubStartedAtSec, by: 'command line', by_name: '' });
        }
        out.sort((a, b) => (b.at || 0) - (a.at || 0));
        sendJson(req, res, 200, { imagesoff: out, untrusted: true, untrusted_fields: ['name', 'by_name'] }, extraHdr);
        return true;
      }
      if (name === 'modlog') {
        sendJson(req, res, 200, {
          modlog: modlogEntries.slice(0, 500),
          untrusted: true,
          untrusted_fields: ['actor_name', 'target_name'],
        }, extraHdr);
        return true;
      }
      if (name === 'status') {
        const imgUsage = getImageStoreUsage();
        let lastImgAt = null;
        for (const entry of storedImages.values()) {
          if (entry && typeof entry.createdAt === 'number' && (lastImgAt === null || entry.createdAt > lastImgAt)) {
            lastImgAt = entry.createdAt;
          }
        }
        const oldestLine = chatHistory.length > 0 && chatHistory[0] && typeof chatHistory[0].at === 'number' ? chatHistory[0].at : null;
        sendJson(req, res, 200, {
          store: {
            bytes: 65536,
            limit: 64 * 1024 * 1024,
            log: 4096,
            free: 64 * 1024 * 1024 - 65536,
            lines: chatHistory.length,
            oldest: oldestLine,
            pictures: 0,
            pictures_max: 5000,
            picture_bytes: 0,
            picture_bytes_max: 64 * 1024 * 1024,
            off: 0,
            blocked: hiddenPictures.size,
          },
          images: {
            on: true,
            files: storedImages.size,
            files_max: DEV_IMG_MAX_COUNT,
            bytes: imgUsage.bytes,
            bytes_max: DEV_IMG_MAX_TOTAL_BYTES,
            off: noimagesUsers.size,
            converter: 'ok',
            last: lastImgAt === null ? null : Math.max(0, Math.floor((nowFn() - lastImgAt) / 1000)),
          },
          health: {
            roles: discordCfg.rolesConfigured ? 'ok' : 'off',
            roles_known: userProfiles.size,
            kind: null,
            status: null,
            retry: null,
          },
          last_picture: null,
          version: { code: 'devlocal', started: hubStartedAtSec },
        }, extraHdr);
        return true;
      }

      const parsed = await readJsonBodyStrict(req, 1024);
      if (!parsed.ok) {
        sendJson(req, res, parsed.status, { error: parsed.error }, extraHdr);
        return true;
      }
      const data = parsed.data;

      if (name === 'analytics') {
        const keys = Object.keys(data);
        if (keys.length !== 2 || typeof data.from !== 'string' || typeof data.to !== 'string') {
          sendJson(req, res, 400, { error: 'bad' }, extraHdr);
          return true;
        }
        const report = buildDevAnalyticsReport(data.from, data.to, hubStartedAtSec, Math.floor(nowFn() / 1000));
        if (!report) {
          sendJson(req, res, 400, { error: 'range' }, extraHdr);
          return true;
        }
        sendJson(req, res, 200, report, extraHdr);
        return true;
      }

      if (name === 'del') {
        const keys = Object.keys(data);
        const lineId = data.line;
        if (keys.length !== 1 || !Number.isInteger(lineId) || lineId <= 0) {
          sendJson(req, res, 400, { error: 'bad' }, extraHdr);
          return true;
        }
        const idx = chatHistory.findIndex((entry) => entry && entry.id === lineId);
        if (idx === -1) {
          sendJson(req, res, 404, { error: 'bad' }, extraHdr);
          return true;
        }
        const removed = chatHistory.splice(idx, 1)[0];
        scrubDeletedReplyQuotes(lineId);
        messageReactions.delete(lineId);
        deleteStoredImagesForLine(lineId, removed && removed.img);
        broadcast({ t: 'del', id: lineId });
        appendModlog(cookieSession.user, removed && removed.img ? 'del_img' : 'del', removed && !removed.sys ? (removed.who || removed.name || '') : '', String(lineId));
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }

      if (name === 'mute') {
        const keys = Object.keys(data);
        const mins = data.minutes;
        if (keys.length !== 2 || typeof data.account !== 'string' || !Number.isInteger(mins) || mins < 1 || mins > 10080) {
          sendJson(req, res, 400, { error: 'bad' }, extraHdr);
          return true;
        }
        const resolved = resolveAdminAccount(data.account, true);
        if (resolved.error) {
          sendJson(req, res, resolved.error === 'who' ? 404 : 400, { error: resolved.error }, extraHdr);
          return true;
        }
        if (!canAdminActOn(cookieSession.user, adminRole, resolved.user)) {
          sendJson(req, res, 403, { error: 'power' }, extraHdr);
          return true;
        }
        const expMs = nowFn() + mins * 60 * 1000;
        const untilSec = Math.floor(expMs / 1000);
        mutedUsers.set(resolved.lower, expMs);
        notifyMute(resolved.lower, mins * 60);
        muteMeta.set(resolved.lower, {
          ref: resolved.ref,
          name: resolved.user,
          until: untilSec,
          by: actorRef,
          by_name: cookieSession.user,
        });
        appendModlog(cookieSession.user, 'mute', resolved.user, String(mins));
        sendJson(req, res, 200, { ok: true, until: untilSec }, extraHdr);
        return true;
      }

      if ((name === 'unban' || name === 'unmute') && Object.keys(data).length === 1 &&
          typeof data.ref === 'string' && data.ref.startsWith('guest:')) {
        let lifted = false;
        if (name === 'unban') {
          for (const [address, ban] of guestBans) {
            if (ban.ref === data.ref && ban.until > nowFn()) lifted = guestBans.delete(address);
          }
        } else {
          for (const [socket, guest] of clients) {
            if (!guest.user && guest.muteRef === data.ref && guest.guestMuteUntil > nowFn()) {
              guest.guestMuteUntil = 0;
              sendWs(socket, { t: 'guest_mute', seconds: 0 });
              lifted = true;
            }
          }
        }
        if (lifted) appendModlog(cookieSession.user, name, '', 'guest');
        sendJson(req, res, lifted ? 200 : 404, lifted ? { ok: true } : { error: 'who' }, extraHdr);
        return true;
      }

      if (name === 'unban' && Object.keys(data).length === 1 && typeof data.ref === 'string' && data.ref.startsWith('ip:')) {
        const match = [...ipBans].find(([, ban]) => ban.ref === data.ref);
        if (match) {
          ipBans.delete(match[0]);
          appendModlog(cookieSession.user, name, '', 'ip');
        }
        sendJson(req, res, match ? 200 : 409, match ? { ok: true } : { error: 'bad' }, extraHdr);
        return true;
      }
      const scope = name === 'ban' && data.scope !== undefined ? data.scope : 'account';
      if (name === 'ban' && data.scope !== undefined) delete data.scope;
      if (scope === 'ip' && Object.keys(data).length === 1 && typeof data.ref === 'string') {
        const guest = liveGuests().find(p => p.ref === data.ref);
        if (!guest || ipBans.has(guest.address)) {
          sendJson(req, res, 409, { error: guest ? 'bad' : 'offline' }, extraHdr);
          return true;
        }
        banAddress(guest.address, guest.name);
        appendModlog(cookieSession.user, name, '', 'ip');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (!['account', 'ip', 'both'].includes(scope) || Object.keys(data).length !== 1 || typeof data.account !== 'string') {
        sendJson(req, res, 400, { error: 'bad' }, extraHdr);
        return true;
      }

      const allowNew = name === 'ban' || name === 'noimages' || name === 'nopic';
      const resolved = resolveAdminAccount(data.account, allowNew);
      if (resolved.error) {
        sendJson(req, res, resolved.error === 'who' ? 404 : 400, { error: resolved.error }, extraHdr);
        return true;
      }
      if (!canAdminActOn(cookieSession.user, adminRole, resolved.user)) {
        sendJson(req, res, 403, { error: 'power' }, extraHdr);
        return true;
      }

      if (name === 'ban') {
        if (scope !== 'account') {
          const addresses = new Set([...clients].filter(([socket, p]) => socket.readyState === 1 && p.user.toLowerCase() === resolved.lower)
            .map(([, p]) => p.address));
          const [address] = addresses;
          if (addresses.size !== 1 || !address || address === 'unknown') {
            sendJson(req, res, 409, { error: 'offline' }, extraHdr);
            return true;
          }
          if (ipBans.has(address) || (scope === 'both' && bannedUsers.has(resolved.lower))) {
            sendJson(req, res, 409, { error: 'bad' }, extraHdr);
            return true;
          }
          banAddress(address, resolved.user);
          if (scope === 'ip') {
            appendModlog(cookieSession.user, name, resolved.user, scope);
            sendJson(req, res, 200, { ok: true }, extraHdr);
            return true;
          }
        }
        if (bannedUsers.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        bannedUsers.add(resolved.lower);
        banMeta.set(resolved.lower, {
          ref: resolved.ref,
          name: resolved.user,
          at: Math.floor(nowFn() / 1000),
          by: actorRef,
          by_name: cookieSession.user,
        });
        if (scope === 'account') enforce(resolved.user, '', 'banned');
        appendModlog(cookieSession.user, 'ban', resolved.user, scope);
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'unban') {
        if (!bannedUsers.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        bannedUsers.delete(resolved.lower);
        banMeta.delete(resolved.lower);
        appendModlog(cookieSession.user, 'unban', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'unmute') {
        const expMs = mutedUsers.get(resolved.lower) || 0;
        if (expMs <= nowFn()) {
          mutedUsers.delete(resolved.lower);
          muteMeta.delete(resolved.lower);
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        mutedUsers.delete(resolved.lower);
        notifyMute(resolved.lower, 0);
        muteMeta.delete(resolved.lower);
        appendModlog(cookieSession.user, 'unmute', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'noimages') {
        if (noimagesUsers.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        noimagesUsers.add(resolved.lower);
        noimagesMeta.set(resolved.lower, {
          ref: resolved.ref,
          name: resolved.user,
          at: Math.floor(nowFn() / 1000),
          by: actorRef,
          by_name: cookieSession.user,
        });
        for (const [peerWs, peerInfo] of findSocketsForUser(resolved.user)) {
          sendWs(peerWs, { t: 'you', you: buildYouPayload(peerInfo.user) });
        }
        appendModlog(cookieSession.user, 'noimages', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'images') {
        if (!noimagesUsers.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        noimagesUsers.delete(resolved.lower);
        noimagesMeta.delete(resolved.lower);
        for (const [peerWs, peerInfo] of findSocketsForUser(resolved.user)) {
          sendWs(peerWs, { t: 'you', you: buildYouPayload(peerInfo.user) });
        }
        appendModlog(cookieSession.user, 'images', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'nopic') {
        if (hiddenPictures.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        hiddenPictures.set(resolved.lower, { ref: resolved.ref, name: resolved.user });
        appendModlog(cookieSession.user, 'nopic', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      if (name === 'pic') {
        if (!hiddenPictures.has(resolved.lower)) {
          sendJson(req, res, 409, { error: 'bad' }, extraHdr);
          return true;
        }
        hiddenPictures.delete(resolved.lower);
        appendModlog(cookieSession.user, 'pic', resolved.user, '');
        sendJson(req, res, 200, { ok: true }, extraHdr);
        return true;
      }
      sendJson(req, res, 404, { error: 'not_found' }, extraHdr);
      return true;
    }

    return false;
  }

  function handleUpgrade(req, socket, head) {
    const origin = req && req.headers && typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
    if (req && req.headers && req.headers.origin !== undefined && !isAllowedDevOrigin(origin, req)) {
      try {
        socket.write('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
      } catch (_err) {}
      socket.destroy();
      return;
    }
    wss.handleUpgrade(req, socket, head, (ws) => {
      wss.emit('connection', ws, req);
    });
  }

  function close() {
    clearInterval(heartbeat);
    for (const key of reconnecting.keys()) cancelDeparture(key);
    for (const ws of clients.keys()) {
      try {
        ws.terminate();
      } catch (_err) {}
    }
    clients.clear();
    for (const socket of gameSockets.keys()) socket.destroy();
    gameSockets.clear();
    pendingImages.clear();
    storedImages.clear();
    noimagesUsers.clear();
    try {
      wss.close();
    } catch (_err) {}
  }

  return {
    handleHttp,
    handleUpgrade,
    admitGame,
    close,
    issueSessionToken: (user) => createSessionForUser(user, 'desktop'),
    issueWebSessionToken: (user) => createSessionForUser(user, 'web'),
    issueSignedCookie: (user) => {
      const token = createSessionForUser(user, 'web');
      return token ? `${COOKIE_NAME}=${signSessionToken(token)}` : '';
    },
    gateSecret,
  };
}

// ---- Process Management -----------------------------------------------------

function killTree(child) {
  if (!child || child.exitCode !== null || !child.pid) return;
  try {
    if (IS_WIN) {
      execFileSync('taskkill', ['/PID', String(child.pid), '/T', '/F'], { stdio: 'ignore' });
    } else {
      child.kill('SIGTERM');
    }
  } catch (_err) {
    try {
      child.kill('SIGKILL');
    } catch (_err2) {}
  }
}

function spawnElectron() {
  const env = { ...process.env };
  delete env.ELECTRON_RUN_AS_NODE;
  env.ANTS_DEV_MODE = '1';
  env.ANTS_SERVER_URL = `http://${HOST}:${PROXY_PORT}`;

  try {
    const electronExe = require('electron');
    if (typeof electronExe === 'string' && fs.existsSync(electronExe)) {
      return spawn(electronExe, ['.'], {
        cwd: ELECTRON_DIR,
        env,
        stdio: 'inherit',
        shell: false,
      });
    }
  } catch (_err) {
    // Fall back to .bin launcher below if electron package resolution fails.
  }

  const localBin = path.join(ELECTRON_DIR, 'node_modules', '.bin', IS_WIN ? 'electron.cmd' : 'electron');
  if (fs.existsSync(localBin)) {
    if (IS_WIN) {
      return spawn(process.env.ComSpec || 'cmd.exe', ['/d', '/s', '/c', localBin, '.'], {
        cwd: ELECTRON_DIR,
        env,
        stdio: 'inherit',
        shell: false,
      });
    }
    return spawn(localBin, ['.'], {
      cwd: ELECTRON_DIR,
      env,
      stdio: 'inherit',
      shell: false,
    });
  }
  return spawn(IS_WIN ? (process.env.ComSpec || 'cmd.exe') : 'npx', IS_WIN ? ['/d', '/s', '/c', 'npx', 'electron', '.'] : ['electron', '.'], {
    cwd: ELECTRON_DIR,
    env,
    stdio: 'inherit',
    shell: false,
  });
}

// ---- Main -------------------------------------------------------------------

async function main() {
  const serverBin = findServerBinary();
  if (!serverBin) {
    console.error('[dev_stack] Could not find ants_server binary. Build it first:');
    console.error('  cmake --build build --config Release --target ants_server -j8');
    process.exit(1);
  }

  const resultsDir = path.join(REPO_ROOT, '.local-server', 'results');
  fs.mkdirSync(resultsDir, { recursive: true });

  const { mapsDir, communityDir, demoMap } = resolveMapsConfig();
  const serverArgs = [
    '--maps', mapsDir,
    '--community-maps', communityDir,
    '--bot-takeover', 'medium',
    '--port', String(TCP_PORT),
    '--ws-port', String(WS_PORT),
    '--ctl-port', String(CTL_PORT),
    '--replay-port', String(REPLAY_PORT),
    '--submit-port', String(SUBMIT_PORT),
    '--demo-rooms', '64',
    '--demo-map', demoMap,
    '--demo-lobbies', '150',
    '--replay-demo',
    '--no-address-limits',
    '--results-dir', '.local-server/results',
  ];

  const devAdminGateSecret =
    (process.env.ANTS_ADMIN_GATE_SECRET || '').trim().length >= 32
      ? process.env.ANTS_ADMIN_GATE_SECRET.trim()
      : crypto.randomBytes(32).toString('hex');

  console.log(`[dev_stack] Starting ants_server: ${path.relative(REPO_ROOT, serverBin)}`);
  const serverProc = spawn(serverBin, serverArgs, {
    cwd: REPO_ROOT,
    env: { ...process.env, ANTS_ADMIN_GATE_SECRET: devAdminGateSecret },
    stdio: ['ignore', 'pipe', 'pipe'],
  });
  serverProc.stdout.on('data', (d) => process.stdout.write(`[ants_server] ${d}`));
  serverProc.stderr.on('data', (d) => process.stderr.write(`[ants_server] ${d}`));

  // In preset-only previews, opt in a single test admin while keeping other
  // accounts ordinary players. Never override real Discord roles this way.
  const presetAdmin = !getDiscordOAuthConfig().enabled && sanitizeUsername(process.env.ANTS_DEV_PRESET_ADMIN || '');
  const devHub = createDevHub({
    adminGateSecret: devAdminGateSecret,
    roles: presetAdmin ? { [presetAdmin]: 'admin' } : null,
  });
  let electronProc = null;
  let shuttingDown = false;

  const httpServer = http.createServer(async (req, res) => {
    if (req.method === 'OPTIONS') {
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (origin && !isAllowedDevOrigin(origin, req)) {
        sendJson(req, res, 403, { error: 'Forbidden origin' });
        return;
      }
      addCorsHeaders(req, res);
      res.writeHead(204);
      res.end();
      return;
    }

    let parsedUrl;
    try {
      parsedUrl = new URL(req.url, `http://${HOST}:${PROXY_PORT}`);
    } catch (_err) {
      sendJson(req, res, 400, { error: 'Bad request' });
      return;
    }

    const p = parsedUrl.pathname;

    if (p === '/play' || p === '/play/') {
      const denied = devHub.admitGame(req);
      if (denied) {
        // A browser navigation returns to the lobby for its centered moderation dialog.
        if (req.method === 'GET' && (req.headers['sec-fetch-mode'] === 'navigate' || /text\/html/i.test(req.headers.accept || ''))) {
          res.writeHead(302, { Location: '/', 'Cache-Control': 'no-store' });
          res.end();
        } else sendJson(req, res, 403, denied);
        return;
      }
    }

    // 1. Built-in Local Dev Hub & Admin HTTP endpoints
    if (
      p.startsWith('/hub/') ||
      p === '/admin' ||
      p === '/admin/' ||
      p === '/admin.html' ||
      p.startsWith('/admin/')
    ) {
      const handled = await devHub.handleHttp(req, res, parsedUrl);
      if (handled) return;
    }

    // 2. Local Community-Maps / standalone assets/maps files & 100% 3D 640x640 previews before falling back to ants_server approved maps
    if ((req.method === 'GET' || req.method === 'HEAD') && p.startsWith('/maps/previews_3d/')) {
      const handled = await servePreview3DRequest(req, res, p.slice('/maps/previews_3d/'.length), {
        fallthroughOnMissing: true,
      });
      if (handled) return;
    }

    if ((req.method === 'GET' || req.method === 'HEAD') && p.startsWith('/maps/previews/')) {
      const handled = await servePreview3DRequest(req, res, p.slice('/maps/previews/'.length), {
        fallthroughOnMissing: true,
      });
      if (handled) return;
    }

    if ((req.method === 'GET' || req.method === 'HEAD') && p.startsWith('/maps/files/')) {
      const standaloneMaps = path.join(REPO_ROOT, 'assets', 'maps');
      const handled = serveLocalMapFileRequest(
        req,
        res,
        p.slice('/maps/files/'.length),
        path.join(REPO_ROOT, 'Community-Maps'),
        fs.existsSync(standaloneMaps) ? standaloneMaps : path.join(REPO_ROOT, 'Original-Ants', 'Maps')
      );
      if (handled) return;
    }

    // 2b. Replay/public door routes -> 127.0.0.1:4020
    if (
      p === '/lobbies' ||
      p === '/rejoin-check' ||
      p === '/live' || p.startsWith('/live/') ||
      p === '/replays' || p.startsWith('/replays/') ||
      p === '/history' || p.startsWith('/history/') ||
      p === '/maps' || p.startsWith('/maps/')
    ) {
      proxyHttp(req, res, REPLAY_PORT);
      return;
    }

    // 3. Game WS door status routes -> 127.0.0.1:4002
    if (p === '/stats' || p === '/busy') {
      proxyHttp(req, res, WS_PORT);
      return;
    }

    // 4. Dev stack health/info
    if (p === '/dev/health') {
      const activeDistDir = resolveWebDistDir(EXPLICIT_WEB_DIST_DIR, REPO_ROOT);
      const localWeb = hasLocalWebDist(activeDistDir);
      sendJson(req, res, 200, {
        ok: true,
        dev: true,
        serverUrl: `http://${HOST}:${PROXY_PORT}`,
        webSource: localWeb ? 'local-dist' : `http://${HOST}:${WEB_UPSTREAM_PORT}`,
        endpoints: ['/', '/play', '/lobbies', '/live', '/replays', '/history', '/maps', '/maps/all', '/maps/previews_3d/', '/stats', '/busy', '/ws', '/hub/ws', '/hub/login', '/hub/me', '/hub/logout'],
      });
      return;
    }

    // 5. Serve the NEW lobby UI directly in Chrome at http://127.0.0.1:8080/
    if (p === '/' && !parsedUrl.searchParams.has('join')) {
      // Align localhost <-> 127.0.0.1 with Discord OAuth redirectUri so browser tabs share the callback cookie host.
      const discordCfg = getDiscordOAuthConfig();
      if (req.method === 'GET' && discordCfg.enabled) {
        try {
          const reqParsed = new URL(safeOriginForRequest(req));
          const redirParsed = new URL(discordCfg.redirectUri);
          const reqPort = reqParsed.port || (reqParsed.protocol === 'https:' ? '443' : '80');
          const redirPort = redirParsed.port || (redirParsed.protocol === 'https:' ? '443' : '80');
          if (
            reqParsed.protocol === redirParsed.protocol &&
            reqPort === redirPort &&
            isLoopbackOriginHost(reqParsed.hostname) &&
            isLoopbackOriginHost(redirParsed.hostname) &&
            reqParsed.hostname.toLowerCase() !== redirParsed.hostname.toLowerCase()
          ) {
            res.writeHead(302, { Location: `${redirParsed.origin}/${parsedUrl.search || ''}`, 'Cache-Control': 'no-store' });
            res.end();
            return;
          }
        } catch (_err) {}
      }
      try {
        const rawHtml = fs.readFileSync(path.join(ELECTRON_DIR, 'renderer', 'index.html'), 'utf8');
        const body = Buffer.from(stampDevLobbyHtml(rawHtml), 'utf8');
        res.writeHead(200, {
          'Cross-Origin-Opener-Policy': 'same-origin',
          'Cross-Origin-Embedder-Policy': 'require-corp',
          'Content-Type': 'text/html; charset=utf-8',
          'Content-Length': body.length,
          'Cache-Control': 'no-store',
        });
        res.end(body);
        return;
      } catch (_err) {
        if (serveStaticFile(res, path.join(ELECTRON_DIR, 'renderer', 'index.html'))) return;
      }
    }
    if (
      p === '/styles.css' ||
      p === '/compact_rooms.css' ||
      p === '/themes.css' ||
      p === '/map_picker.css' ||
      p === '/match_detail.css' ||
      p === '/chat_plus.css' ||
      p === '/chat_images.css' ||
      p === '/chat_talk.css' ||
      p === '/app.js' ||
      p === '/pwa.js' ||
      p === '/desktop_handoff.js' ||
      p === '/client_updater.js' ||
      p === '/mobile_navigation.js' ||
      p === '/profile_images.js' ||
      p === '/wasm_prefetch.js' ||
      p === '/platform_bridge.js' ||
      p === '/auth_popup_done.js' ||
      p === '/name_sheet.js' ||
      p === '/match_detail.js' ||
      p === '/match_history.js' ||
      p === '/map_picker.js' ||
      p === '/lobby_audio.js' ||
      p === '/chat_plus.js' ||
      p === '/chat_images.js' ||
      p === '/chat_talk.js' ||
      p === '/hotkeys_ui.js' ||
      p === '/gamepad_ui.js' ||
      p === '/ui_modals.js'
    ) {
      if (serveStaticFile(res, path.join(ELECTRON_DIR, 'renderer', p.slice(1)))) return;
    }
    if (p === '/matches' || p === '/matches.html' || p === '/matches/') {
      res.writeHead(302, { Location: '/?view=history', 'Cache-Control': 'no-store' });
      res.end();
      return;
    }
    if (p === '/match') {
      if (serveStaticFile(res, path.join(REPO_ROOT, 'web', 'match.html'))) return;
    }
    if (
      p === '/site_theme.css' ||
      p === '/site_theme_sync.js' ||
      p === '/admin.css' ||
      p === '/admin_analytics.css' ||
      p === '/admin_page.js' ||
      p === '/admin_bots.js' ||
      p === '/admin_rooms.js' ||
      p === '/hub_here.js' ||
      p === '/admin_analytics.js' ||
      p === '/admin_map_pick.js' ||
      p === '/manifest.webmanifest' ||
      p === '/sw.js' ||
      /^\/icon-(?:maskable-)?(?:192|512)\.png$/.test(p) ||
      p === '/favicon.png' ||
      p === '/matches.css' ||
      p === '/match_stats.css' ||
      p === '/match_stats.js' ||
      p === '/death_map.css' ||
      p === '/death_map.js' ||
      p === '/history_page.js' ||
      p === '/replay_activity.js' ||
      p === '/replay_page.js' ||
      p === '/replay_likes.js' ||
      p === '/local_time.js' ||
      p === '/site_nav.css' ||
      p === '/site_nav.js' ||
      p === '/update_notice.css' ||
      p === '/update_notice.js' ||
      p === '/analytics.js'
    ) {
      if (serveStaticFile(res, path.join(REPO_ROOT, 'web', p.slice(1)))) return;
    }
    if (p === '/site_topnav.js') {
      if (serveStaticFile(res, path.join(REPO_ROOT, 'web', 'site', 'site_topnav.js'))) return;
    }
    if (
      p === '/src/themes.js' ||
      p === '/src/settings_ini.js' ||
      p === '/src/lobby_pool.js' ||
      p === '/src/lobby_teams.js' ||
      p === '/src/protocol_guard.js' ||
      p === '/src/web_tab_guard.js' ||
      p === '/src/map_catalog.js' ||
      p === '/src/build_info.js' ||
      p === '/src/hub_reconnect.js'
    ) {
      if (serveStaticFile(res, path.join(ELECTRON_DIR, 'src', p.slice('/src/'.length)))) return;
    }
    if (p.startsWith('/mapmaker_atlas_3d/')) {
      const target = resolveSafeSubpath(
        path.join(REPO_ROOT, 'assets', 'ui_3d', 'mapmaker_atlas_3d'),
        p.slice('/mapmaker_atlas_3d/'.length)
      );
      if (target && serveStaticFile(res, target)) return;
    }
    if (p.startsWith('/assets/')) {
      const target = resolveSafeSubpath(path.join(REPO_ROOT, 'assets'), p.slice('/assets/'.length));
      if (target && serveStaticFile(res, target)) return;
    }
    if (p.startsWith('/web/front/')) {
      const target = resolveSafeSubpath(path.join(REPO_ROOT, 'web', 'front'), p.slice('/web/front/'.length));
      if (target && serveStaticFile(res, target)) return;
    }
    if (p.startsWith('/front/')) {
      const target = resolveSafeSubpath(path.join(REPO_ROOT, 'web', 'front'), p.slice('/front/'.length));
      if (target && serveStaticFile(res, target)) return;
    }

    // 6. Serve WebAssembly game (/play, /index.wasm, /index.js, /index.data, etc.) directly from local build_web/web_dist or dist/
    // (single-port :8080 dev server — falls back to WEB_UPSTREAM_PORT ONLY for safe read methods/paths)
    const activeWebDistDir = resolveWebDistDir(EXPLICIT_WEB_DIST_DIR, REPO_ROOT);
    if (hasLocalWebDist(activeWebDistDir)) {
      if (serveWebDistRequest(req, res, p, parsedUrl, activeWebDistDir)) return;
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Not found');
      return;
    }
    if (req.method !== 'GET' && req.method !== 'HEAD') {
      res.writeHead(405, { 'Content-Type': 'text/plain; charset=utf-8', Allow: 'GET, HEAD' });
      res.end('Method not allowed');
      return;
    }
    if (!isSafeWebUpstreamPath(p)) {
      res.writeHead(404, { 'Content-Type': 'text/plain; charset=utf-8' });
      res.end('Not found');
      return;
    }
    proxyHttp(req, res, WEB_UPSTREAM_PORT);
    return;
  });

  httpServer.on('upgrade', (req, socket, head) => {
    let parsedUrl;
    try {
      parsedUrl = new URL(req.url, `http://${HOST}:${PROXY_PORT}`);
    } catch (_err) {
      socket.destroy();
      return;
    }
    const p = parsedUrl.pathname;
    if (p === '/hub/ws') {
      devHub.handleUpgrade(req, socket, head);
      return;
    }
    if (p === '/ws') {
      const origin = req && req.headers && typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (req && req.headers && req.headers.origin !== undefined && !isAllowedDevOrigin(origin, req)) {
        try {
          socket.write('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
        } catch (_err) {}
        socket.destroy();
        return;
      }
      if (devHub.admitGame(req, socket)) {
        socket.end('HTTP/1.1 403 Forbidden\r\nConnection: close\r\n\r\n');
        return;
      }
      proxyRawWebSocket(req, socket, head, WS_PORT);
      return;
    }
    socket.destroy();
  });

  function shutdown(exitCode) {
    if (shuttingDown) return;
    shuttingDown = true;
    console.log('\n[dev_stack] Shutting down cleanly...');
    closePreviewCache3D();
    devHub.close();
    try {
      httpServer.close();
    } catch (_err) {}
    if (electronProc) killTree(electronProc);
    killTree(serverProc);
    process.exit(typeof exitCode === 'number' ? exitCode : 0);
  }

  process.on('SIGINT', () => shutdown(0));
  process.on('SIGTERM', () => shutdown(0));
  serverProc.on('exit', (code) => {
    if (!shuttingDown) {
      console.error(`[dev_stack] ants_server exited unexpectedly (code ${code}).`);
      shutdown(code || 1);
    }
  });

  await new Promise((resolve, reject) => {
    httpServer.once('error', reject);
    httpServer.listen(PROXY_PORT, LISTEN_HOST, resolve);
  });

  const ready = await waitForPort(REPLAY_PORT, '/lobbies', 10000);
  if (!ready) {
    console.error('[dev_stack] Timed out waiting for ants_server on port ' + REPLAY_PORT);
    shutdown(1);
    return;
  }

  const discordCfg = getDiscordOAuthConfig();
  const activeDistDir = resolveWebDistDir(EXPLICIT_WEB_DIST_DIR, REPO_ROOT);
  const localWeb = hasLocalWebDist(activeDistDir);
  const distLabel = path.relative(REPO_ROOT, activeDistDir) || activeDistDir;
  console.log(`[dev_stack] Unified local server ready at http://${HOST}:${PROXY_PORT}`);
  console.log(`[dev_stack]   Web Lobby: http://${HOST}:${PROXY_PORT}/ (new lobby UI in Chrome)`);
  console.log(
    localWeb
      ? `[dev_stack]   WASM Game: http://${HOST}:${PROXY_PORT}/play (serving local ${distLabel} — single port)`
      : `[dev_stack]   WASM Game: http://${HOST}:${PROXY_PORT}/play -> ${HOST}:${WEB_UPSTREAM_PORT}`
  );
  if (localWeb) {
    const staleInfo = checkWebDistStaleness(activeDistDir);
    if (staleInfo && staleInfo.stale) {
      console.warn(
        `[dev_stack]   WARNING: ${distLabel} (${staleInfo.distTime}) is older than ${staleInfo.newestSource} — rebuild WASM to update /play!`
      );
    }
  }
  console.log(`[dev_stack]   Game WS:   ws://${HOST}:${PROXY_PORT}/ws -> ${HOST}:${WS_PORT}`);
  console.log(`[dev_stack]   Dev Hub:   ws://${HOST}:${PROXY_PORT}/hub/ws (login: http://${HOST}:${PROXY_PORT}/hub/login)`);
  console.log(
    discordCfg.enabled
      ? `[dev_stack]   Discord:   REAL OAuth enabled (redirect: ${discordCfg.redirectUri}; roles: ${discordCfg.rolesConfigured ? 'guild lookup active' : 'local dev fallback'})`
      : `[dev_stack]   Discord:   Dev presets mode (set ANTS_HUB_DISCORD_CLIENT_ID & ANTS_HUB_DISCORD_CLIENT_SECRET in electron-client/.env.local to test real Discord)`
  );
  console.log(`[dev_stack]   API Proxy: /lobbies, /live, /replays, /history, /maps -> ${HOST}:${REPLAY_PORT}`);

  if (SERVER_ONLY) {
    console.log('[dev_stack] Running in --server-only mode. Press Ctrl+C to stop.');
    return;
  }

  function startElectronClient() {
    console.log('[dev_stack] Launching Electron client...');
    electronProc = spawnElectron();
    electronProc.on('exit', (code) => {
      if (shuttingDown) return;
      if (code === ELECTRON_RELAUNCH_CODE) {
        console.log('[dev_stack] Electron requested reload — respawning client (keeping server alive)...');
        startElectronClient();
        return;
      }
      console.log(`[dev_stack] Electron exited (code ${code}).`);
      shutdown(code || 0);
    });
  }

  startElectronClient();
}

if (require.main === module) {
  main().catch((err) => {
    console.error('[dev_stack] Fatal error:', err);
    process.exit(1);
  });
}

module.exports = {
  LISTEN_HOST,
  resolveSafeSubpath,
  hasLocalWebDist,
  resolveWebDistDir,
  checkWebDistStaleness,
  serveWebDistRequest,
  resolveLocalMapFile,
  serveLocalMapFileRequest,
  extractPreview3DStem,
  resolvePreview3DMapName,
  servePreview3DRequest,
  closePreviewCache3D,
  sanitizeRoomCode,
  sanitizeRoomColors,
  isAllowedDevOrigin,
  isSafeWebUpstreamPath,
  clientAddressOf,
  addCorsHeaders,
  ALLOWED_REACTIONS,
  sanitizeReplyTo,
  resolveAuthoritativeReplyTo,
  parseSlashTargetArgs,
  makeNamePass,
  squashNick,
  checkNickRules,
  checkTagRules,
  parseImageBuffer,
  createDevHub,
};
