'use strict';

const crypto = require('crypto');
const http = require('http');
const path = require('path');
const fs = require('fs');
const os = require('os');
const { pathToFileURL } = require('url');
const { spawn } = require('child_process');
const { app, BrowserWindow, ipcMain, dialog, screen, session, shell } = require('electron');
const { computeLobbyPool, DEFAULT_BASE_SIZE, DEFAULT_STEP_SIZE } = require('./src/lobby_pool');
const { loadGameSettingsIni, saveGameSettingsIni, normalizeGraphicsQuality, parseIniText } = require('./src/settings_ini');
const { buildGameArgs } = require('./src/launch_args');
const { DEFAULT_SERVER_URL, isLoopbackUrl, resolveServerPolicy } = require('./src/server_policy');
const { DEFAULT_THEME_ID, normalizeThemeId } = require('./src/themes');
const {
  validMapName,
  extractReplayMapInfo,
  ensureMapAvailable: ensureMapAvailableInDir,
} = require('./src/map_cache');

const REPO_ROOT = path.resolve(__dirname, '..');
const ICON_PATH = path.join(REPO_ROOT, 'assets', 'ui_3d', 'app_icon_3d.png');
const FETCH_TIMEOUT_MS = 4000;
const DEEP_LINK_SCHEME = 'ants3d';
const COMPANION_HOST = '127.0.0.1';
const COMPANION_PORT = 41998;

const IS_PACKAGED = Boolean(app && app.isPackaged);
const SERVER_POLICY = resolveServerPolicy({
  isPackaged: IS_PACKAGED,
  env: process.env,
  defaultServerUrl: DEFAULT_SERVER_URL,
});
const COMPANION_ALLOWED_ORIGINS = SERVER_POLICY.companionAllowedOrigins;
const IS_DEV_SERVER = SERVER_POLICY.isDevServer;

const DEFAULT_SETTINGS = {
  playerName: 'Player',
  usernameConfigured: false,
  lobbyViewMode: 'tiles',
  theme: DEFAULT_THEME_ID,
  gameBinaryPath: '',
  displayMode: 'fullscreen',
  resolution: '1920x1080',
  displayIndex: 0,
  graphicsQuality: 'high',
  shadows: true,
  zoomEnabled: true,
  showFps: false,
  showPing: true,
  autoMinimizeOnLaunch: true,
  startCardSeconds: 10,
};

const OFFICIAL_PREVIEW_MAP = {
  'tiny.lvl': 'preview_tiny.png',
  'small.lvl': 'preview_small.png',
  'medium.lvl': 'preview_medium.png',
  'gauntlet.lvl': 'preview_gauntlet.png',
  'treasure.lvl': 'preview_treasure.png',
  'islands.lvl': 'preview_islands.png',
};

const OFFICIAL_FALLBACK_DIMS = {
  'tiny.lvl': { width: 20, height: 20, minutes: 10, players: 4 },
  'small.lvl': { width: 31, height: 31, minutes: 12, players: 4 },
  'medium.lvl': { width: 40, height: 40, minutes: 15, players: 4 },
  'gauntlet.lvl': { width: 60, height: 60, minutes: 20, players: 4 },
  'treasure.lvl': { width: 60, height: 60, minutes: 20, players: 4 },
  'islands.lvl': { width: 60, height: 60, minutes: 20, players: 4 },
};

function resolveResourcePath(...segments) {
  if (app && app.isPackaged && process.resourcesPath) {
    const packaged = path.join(process.resourcesPath, ...segments);
    if (fs.existsSync(packaged)) return packaged;
  }
  return path.join(REPO_ROOT, ...segments);
}

function percentEncodeMapParam(name) {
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

function isCompanionOriginAllowed(originHeader) {
  if (typeof originHeader !== 'string' || !originHeader.trim()) return true;
  return COMPANION_ALLOWED_ORIGINS.has(originHeader.trim());
}

let mainWindow = null;
let activeGameChild = null;
let authWindow = null;
let autoUpdaterInstance = null;
let updaterWired = false;
let companionServer = null;
let pendingDeepLinkRoom = '';
const devWatchers = [];

function normalizeServerUrl(raw) {
  return SERVER_POLICY.normalizeServerUrl(raw);
}

function getActiveServerUrl() {
  return SERVER_POLICY.getActiveServerUrl();
}

function isExistingFile(filePath) {
  if (!filePath || typeof filePath !== 'string') return false;
  try {
    return fs.statSync(filePath).isFile();
  } catch (_err) {
    return false;
  }
}

function getSdlPrefDir() {
  if (process.platform === 'win32') {
    const appData = process.env.APPDATA || path.join(os.homedir(), 'AppData', 'Roaming');
    return path.join(appData, 'Ants', 'Ants');
  }
  if (process.platform === 'darwin') {
    return path.join(os.homedir(), 'Library', 'Application Support', 'Ants', 'Ants');
  }
  const xdg = process.env.XDG_DATA_HOME || path.join(os.homedir(), '.local', 'share');
  return path.join(xdg, 'Ants', 'Ants');
}

function getGameSettingsIniPath() {
  return path.join(getSdlPrefDir(), 'settings.ini');
}

function getSettingsPath() {
  return path.join(app.getPath('userData'), 'ants-uncles-config.json');
}

function getMapsCacheDir() {
  const dir = path.join(app.getPath('userData'), 'maps-cache');
  try {
    fs.mkdirSync(dir, { recursive: true });
  } catch (_err) {}
  return dir;
}

async function ensureMapAvailable(mapName, baseUrl, extraOpts) {
  const cacheDir = getMapsCacheDir();
  const effectiveBaseUrl = normalizeServerUrl(baseUrl || getActiveServerUrl());
  return ensureMapAvailableInDir(mapName, effectiveBaseUrl, {
    cacheDir,
    searchDirs: [
      resolveResourcePath('assets', 'maps'),
      resolveResourcePath('Original-Ants', 'Maps'),
      resolveResourcePath('Community-Maps'),
      cacheDir,
    ],
    ...(extraOpts && typeof extraOpts === 'object' ? extraOpts : {}),
  });
}

function loadSettings() {
  const filePath = getSettingsPath();
  let stored = {};
  try {
    if (fs.existsSync(filePath)) {
      const parsed = JSON.parse(fs.readFileSync(filePath, 'utf8'));
      if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
        stored = parsed;
      }
    }
  } catch (_err) {
    stored = {};
  }

  const merged = { ...DEFAULT_SETTINGS, ...stored };
  merged.theme = normalizeThemeId(merged.theme);
  merged.graphicsQuality = normalizeGraphicsQuality(merged.graphicsQuality, DEFAULT_SETTINGS.graphicsQuality);
  merged.shadows = merged.shadows !== false;
  merged.zoomEnabled = merged.zoomEnabled !== false;
  try {
    const iniPath = getGameSettingsIniPath();
    if (fs.existsSync(iniPath)) {
      const rawIni = fs.readFileSync(iniPath, 'utf8');
      const iniMap = parseIniText(rawIni);
      if (iniMap.has('graphics_quality') || iniMap.has('shadows') || iniMap.has('zoom_enabled')) {
        const ini = loadGameSettingsIni(iniPath);
        if (iniMap.has('graphics_quality')) {
          merged.graphicsQuality = normalizeGraphicsQuality(ini.graphicsQuality, merged.graphicsQuality);
        }
        if (iniMap.has('shadows')) {
          merged.shadows = ini.shadows !== false;
        }
        if (iniMap.has('zoom_enabled')) {
          merged.zoomEnabled = ini.zoomEnabled !== false;
        }
      }
    }
  } catch (_err) {
    // Non-fatal if settings.ini cannot be read.
  }
  if (stored.usernameConfigured === undefined) {
    const trimmed = typeof stored.playerName === 'string' ? stored.playerName.trim() : '';
    merged.usernameConfigured = Boolean(trimmed && trimmed.toLowerCase() !== 'player');
  }
  merged.serverUrl = getActiveServerUrl();
  merged.devMode = IS_DEV_SERVER;
  delete merged.viewMode;
  delete merged.hudArt;
  return merged;
}

function saveSettings(patch) {
  const current = loadSettings();
  const next =
    patch && typeof patch === 'object' && !Array.isArray(patch)
      ? { ...current, ...patch }
      : current;

  const toPersist = { ...next };
  toPersist.theme = normalizeThemeId(toPersist.theme);
  toPersist.graphicsQuality = normalizeGraphicsQuality(toPersist.graphicsQuality, DEFAULT_SETTINGS.graphicsQuality);
  toPersist.shadows = toPersist.shadows !== false;
  toPersist.zoomEnabled = toPersist.zoomEnabled !== false;
  delete toPersist.serverUrl;
  delete toPersist.devMode;
  delete toPersist.viewMode;
  delete toPersist.hudArt;

  const filePath = getSettingsPath();
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, JSON.stringify(toPersist, null, 2), 'utf8');

  // Keep overlapping settings.ini keys in sync with Electron config.
  try {
    const iniPatch = {};
    if (patch && typeof patch.displayMode === 'string') {
      iniPatch.fullscreen = patch.displayMode !== 'windowed';
    }
    if (patch && patch.graphicsQuality !== undefined) {
      const q = normalizeGraphicsQuality(patch.graphicsQuality, '');
      if (q) iniPatch.graphicsQuality = q;
    }
    if (patch && typeof patch.shadows === 'boolean') iniPatch.shadows = patch.shadows;
    if (patch && typeof patch.zoomEnabled === 'boolean') iniPatch.zoomEnabled = patch.zoomEnabled;
    if (patch && typeof patch.showFps === 'boolean') iniPatch.showFps = patch.showFps;
    if (patch && typeof patch.showPing === 'boolean') iniPatch.showPing = patch.showPing;
    if (patch && typeof patch.playerName === 'string' && patch.playerName.trim()) {
      iniPatch.name = patch.playerName.trim();
    }
    if (Object.keys(iniPatch).length > 0) {
      saveGameSettingsIni(getGameSettingsIniPath(), iniPatch);
    }
  } catch (_err) {
    // Non-fatal if settings.ini directory is temporarily unavailable.
  }

  return loadSettings();
}

function findGameBinary(configuredPath) {
  if (isExistingFile(configuredPath)) {
    return path.resolve(configuredPath);
  }

  const winCandidates = [
    process.resourcesPath ? path.join(process.resourcesPath, 'bin', 'ants.exe') : '',
    path.join(REPO_ROOT, 'build', 'src', 'ants_app', 'Release', 'ants.exe'),
    path.join(REPO_ROOT, 'build', 'src', 'ants_app', 'Debug', 'ants.exe'),
    path.join(REPO_ROOT, 'build', 'Release', 'ants.exe'),
    path.join(REPO_ROOT, 'build', 'ants.exe'),
    path.join(REPO_ROOT, 'ants.exe'),
  ];
  const posixCandidates = [
    path.join(REPO_ROOT, 'build', 'src', 'ants_app', 'ants'),
    path.join(REPO_ROOT, 'build', 'src', 'ants_app', 'Release', 'ants'),
    path.join(REPO_ROOT, 'build', 'ants'),
    path.join(REPO_ROOT, 'ants'),
  ];

  const ordered =
    process.platform === 'win32'
      ? [...winCandidates, ...posixCandidates]
      : [...posixCandidates, ...winCandidates];

  if (app.isPackaged && process.resourcesPath) {
    const exeName = process.platform === 'win32' ? 'ants.exe' : 'ants';
    ordered.unshift(path.join(process.resourcesPath, 'game', exeName));
    ordered.unshift(path.join(process.resourcesPath, exeName));
  }

  for (const candidate of ordered) {
    if (isExistingFile(candidate)) return candidate;
  }
  return '';
}

function formatMapDisplayName(fileName) {
  const base = fileName.replace(/\.lvl$/i, '');
  if (base === base.toUpperCase() && /^[A-Z0-9 _-]+$/.test(base)) {
    return base
      .toLowerCase()
      .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
  }
  return base;
}

function readLocalCommunityCatalog(communityDir) {
  const described = new Map();
  const pictured = new Map();
  try {
    const mapsJsonPath = path.join(communityDir, 'maps.json');
    if (isExistingFile(mapsJsonPath)) {
      const parsed = JSON.parse(fs.readFileSync(mapsJsonPath, 'utf8'));
      const list = parsed && Array.isArray(parsed.maps) ? parsed.maps : [];
      for (const m of list) {
        if (m && typeof m.file === 'string') {
          described.set(m.file.toLowerCase(), m);
        }
      }
    }
  } catch (_err) {}
  try {
    const previewsJsonPath = path.join(communityDir, 'previews.json');
    if (isExistingFile(previewsJsonPath)) {
      const parsed = JSON.parse(fs.readFileSync(previewsJsonPath, 'utf8'));
      if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
        for (const [fileName, info] of Object.entries(parsed)) {
          if (info && typeof info.picture === 'string') {
            pictured.set(fileName.toLowerCase(), info.picture);
          }
        }
      }
    }
  } catch (_err) {}
  return { described, pictured };
}

function resolveMapPreviewPath(fileName, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const name = typeof fileName === 'string' ? fileName.trim() : '';
  const lower = name.toLowerCase();
  const previews3DDir = opts.previews3DDir || resolveResourcePath('assets', 'ui_3d', 'map_previews_3d');
  const webFrontDir = opts.webFrontDir || resolveResourcePath('web', 'front');
  const communityPreviewsDir = opts.communityPreviewsDir || path.join(resolveResourcePath('Community-Maps'), 'previews');
  const pictured = opts.pictured instanceof Map ? opts.pictured : null;
  const baseUrl = typeof opts.baseUrl === 'string' ? opts.baseUrl.trim().replace(/\/+$/, '') : '';
  const serverThumb = typeof opts.serverThumb === 'string' ? opts.serverThumb.trim() : '';

  let preview3d = '';
  let preview2d = '';

  if (OFFICIAL_PREVIEW_MAP[lower]) {
    const file3d = path.join(previews3DDir, OFFICIAL_PREVIEW_MAP[lower]);
    if (isExistingFile(file3d)) preview3d = pathToFileURL(file3d).href;
    const file2d = path.join(webFrontDir, OFFICIAL_PREVIEW_MAP[lower]);
    if (isExistingFile(file2d)) preview2d = pathToFileURL(file2d).href;
  } else {
    const stem = lower.replace(/\.lvl$/i, '');
    if (/^[a-z0-9_-]{1,64}$/.test(stem)) {
      const file3d = path.join(previews3DDir, `preview_${stem}.png`);
      if (isExistingFile(file3d)) preview3d = pathToFileURL(file3d).href;
    }
    if (pictured && pictured.has(lower)) {
      const picName = path.basename(pictured.get(lower));
      const candidate2d = path.join(communityPreviewsDir, picName);
      if (isExistingFile(candidate2d)) preview2d = pathToFileURL(candidate2d).href;
    }
  }

  if (!preview2d && serverThumb) {
    preview2d = serverThumb;
  }
  if (!preview3d && baseUrl && name && validMapName(name)) {
    preview3d = `${baseUrl}/maps/previews_3d/${encodeURIComponent(name)}`;
  }

  return {
    preview3d,
    preview2d,
    previewPath: preview3d || preview2d,
    thumb: preview2d || serverThumb || '',
  };
}

function listLocalDiskMaps() {
  const results = [];
  const webFrontDir = resolveResourcePath('web', 'front');
  const previews3DDir = resolveResourcePath('assets', 'ui_3d', 'map_previews_3d');
  const communityDir = resolveResourcePath('Community-Maps');
  const communityPreviewsDir = path.join(communityDir, 'previews');
  const { described, pictured } = readLocalCommunityCatalog(communityDir);

  const seenLower = new Set();
  const scanDir = (dirPath, category) => {
    if (!fs.existsSync(dirPath)) return;
    let entries = [];
    try {
      entries = fs.readdirSync(dirPath, { withFileTypes: true });
    } catch (_err) {
      return;
    }
    for (const entry of entries) {
      if (!entry.isFile() || !/\.lvl$/i.test(entry.name)) continue;
      const lower = entry.name.toLowerCase();
      if (seenLower.has(lower)) continue;
      seenLower.add(lower);
      const resolvedPreviews = resolveMapPreviewPath(entry.name, {
        previews3DDir,
        webFrontDir,
        communityPreviewsDir,
        pictured,
      });

      const meta = described.get(lower) || OFFICIAL_FALLBACK_DIMS[lower] || null;
      results.push({
        file: entry.name,
        name: entry.name,
        displayName: formatMapDisplayName(entry.name),
        path: path.join(dirPath, entry.name),
        category,
        original: category === 'official' && Boolean(OFFICIAL_PREVIEW_MAP[lower]),
        width: meta && typeof meta.width === 'number' ? meta.width : 0,
        height: meta && typeof meta.height === 'number' ? meta.height : 0,
        minutes: meta && typeof meta.minutes === 'number' ? meta.minutes : 0,
        players: meta && typeof meta.players === 'number' ? meta.players : 4,
        plays: 0,
        description: meta && typeof meta.description === 'string' ? meta.description : '',
        maker: '',
        kind: 'classic',
        online: true,
        online_why: '',
        heavy: false,
        thumb: resolvedPreviews.thumb,
        previewPath: resolvedPreviews.previewPath,
      });
    }
  };

  const standaloneMapsDir = resolveResourcePath('assets', 'maps');
  scanDir(fs.existsSync(standaloneMapsDir) ? standaloneMapsDir : resolveResourcePath('Original-Ants', 'Maps'), 'official');
  scanDir(communityDir, 'community');
  scanDir(getMapsCacheDir(), 'community');
  return results;
}

async function listMaps() {
  const localMaps = listLocalDiskMaps();
  const byKey = new Map();
  for (const m of localMaps) {
    byKey.set(m.file.toLowerCase(), m);
  }

  const baseUrl = getActiveServerUrl();
  const previews3DDir = resolveResourcePath('assets', 'ui_3d', 'map_previews_3d');
  const webFrontDir = resolveResourcePath('web', 'front');
  let serverRes = await fetchJsonWithTimeout(`${baseUrl}/maps/all`, 3500);
  if (!serverRes.ok || !serverRes.data || !Array.isArray(serverRes.data.maps)) {
    serverRes = await fetchJsonWithTimeout(`${baseUrl}/maps`, 3500);
  }

  const resolveThumbUrl = (thumb) => {
    if (typeof thumb !== 'string' || !thumb.trim()) return '';
    const t = thumb.trim();
    if (/^https?:\/\//i.test(t)) return t;
    if (t.startsWith('/')) return `${baseUrl}${t}`;
    return '';
  };

  if (serverRes.ok && serverRes.data && Array.isArray(serverRes.data.maps)) {
    for (const raw of serverRes.data.maps) {
      if (!raw || typeof raw !== 'object') continue;
      const file = typeof raw.file === 'string' ? raw.file : typeof raw.name === 'string' ? raw.name : '';
      if (!file) continue;
      const key = file.toLowerCase();
      const existing = byKey.get(key);
      const isOriginal = raw.original === true || Boolean(OFFICIAL_PREVIEW_MAP[key]);
      const maker = typeof raw.maker === 'string' ? raw.maker : '';
      const serverThumb = resolveThumbUrl(raw.thumb);
      const category = isOriginal ? 'official' : maker ? 'approved' : 'community';
      const resolvedPreviews = resolveMapPreviewPath(file, {
        previews3DDir,
        webFrontDir,
        baseUrl,
        serverThumb,
      });

      if (existing) {
        existing.file = file;
        existing.name = file;
        existing.original = isOriginal;
        existing.category = category;
        if (typeof raw.width === 'number' && raw.width > 0) existing.width = raw.width;
        if (typeof raw.height === 'number' && raw.height > 0) existing.height = raw.height;
        if (typeof raw.minutes === 'number' && raw.minutes > 0) existing.minutes = raw.minutes;
        if (typeof raw.players === 'number' && raw.players > 0) existing.players = raw.players;
        if (typeof raw.plays === 'number' && Number.isFinite(raw.plays)) existing.plays = Math.max(0, Math.floor(raw.plays));
        if (typeof raw.description === 'string' && raw.description.trim()) existing.description = raw.description;
        if (maker) existing.maker = maker;
        if (typeof raw.kind === 'string' && raw.kind) existing.kind = raw.kind;
        if (typeof raw.online === 'boolean') existing.online = raw.online;
        if (typeof raw.online_why === 'string') existing.online_why = raw.online_why;
        if (typeof raw.heavy === 'boolean') existing.heavy = raw.heavy;
        if (!existing.thumb && resolvedPreviews.thumb) {
          existing.thumb = resolvedPreviews.thumb;
        } else if (serverThumb && !existing.thumb) {
          existing.thumb = serverThumb;
        }
        if (resolvedPreviews.preview3d && !/map_previews_3d\//i.test(existing.previewPath || '')) {
          existing.previewPath = resolvedPreviews.preview3d;
        } else if (!existing.previewPath) {
          existing.previewPath = resolvedPreviews.previewPath;
        }
      } else {
        byKey.set(key, {
          file,
          name: file,
          displayName: formatMapDisplayName(file),
          path: '',
          category,
          original: isOriginal,
          width: typeof raw.width === 'number' ? raw.width : 0,
          height: typeof raw.height === 'number' ? raw.height : 0,
          minutes: typeof raw.minutes === 'number' ? raw.minutes : 0,
          players: typeof raw.players === 'number' ? raw.players : 4,
          plays: typeof raw.plays === 'number' && Number.isFinite(raw.plays) ? Math.max(0, Math.floor(raw.plays)) : 0,
          description: typeof raw.description === 'string' ? raw.description : '',
          maker,
          kind: typeof raw.kind === 'string' ? raw.kind : 'classic',
          online: raw.online !== false,
          online_why: typeof raw.online_why === 'string' ? raw.online_why : '',
          heavy: raw.heavy === true,
          thumb: resolvedPreviews.thumb,
          previewPath: resolvedPreviews.previewPath,
        });
      }
    }
  }

  for (const item of byKey.values()) {
    if (!/map_previews_3d\//i.test(item.previewPath || '') && baseUrl && validMapName(item.file)) {
      if (!item.thumb && item.previewPath) item.thumb = item.previewPath;
      item.previewPath = `${baseUrl}/maps/previews_3d/${encodeURIComponent(item.file)}`;
    }
  }

  const results = Array.from(byKey.values());
  results.sort((a, b) => {
    const playDiff = (b.plays || 0) - (a.plays || 0);
    if (playDiff !== 0) return playDiff;
    if (Boolean(a.original) !== Boolean(b.original)) return a.original ? -1 : 1;
    return a.displayName.localeCompare(b.displayName);
  });

  return results;
}

async function fetchJsonWithTimeout(url, timeoutMs = FETCH_TIMEOUT_MS) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, {
      method: 'GET',
      cache: 'no-store',
      headers: { Accept: 'application/json' },
      signal: controller.signal,
    });
    if (!response.ok) {
      return { ok: false, status: response.status, data: null };
    }
    const data = await response.json();
    return { ok: true, status: response.status, data };
  } catch (err) {
    return { ok: false, status: 0, data: null, error: err && err.message ? err.message : String(err) };
  } finally {
    clearTimeout(timer);
  }
}

async function fetchHubState() {
  const baseUrl = getActiveServerUrl();

  const [lobbiesRes, liveRes, statsRes] = await Promise.all([
    fetchJsonWithTimeout(`${baseUrl}/lobbies`),
    fetchJsonWithTimeout(`${baseUrl}/live`),
    fetchJsonWithTimeout(`${baseUrl}/stats`),
  ]);

  const online = lobbiesRes.ok || liveRes.ok || statsRes.ok;
  const lobbies =
    lobbiesRes.ok && lobbiesRes.data && Array.isArray(lobbiesRes.data.lobbies)
      ? lobbiesRes.data.lobbies
      : [];
  const live =
    liveRes.ok && liveRes.data && Array.isArray(liveRes.data.live)
      ? liveRes.data.live
      : [];
  const stats = statsRes.ok && statsRes.data && typeof statsRes.data === 'object' ? statsRes.data : null;

  const takenCount = lobbies.length + live.length;
  const pool = computeLobbyPool(takenCount, DEFAULT_BASE_SIZE || 50, DEFAULT_STEP_SIZE || 10);

  return {
    online,
    serverUrl: baseUrl,
    devMode: IS_DEV_SERVER,
    lobbies,
    live,
    stats,
    pool,
    fetchedAt: Date.now(),
    error: online ? '' : lobbiesRes.error || liveRes.error || statsRes.error || 'Offline',
  };
}

async function fetchMatchDetail(matchId) {
  const baseUrl = getActiveServerUrl();
  const cleanId = typeof matchId === 'string' ? matchId.trim() : '';
  if (!cleanId || !/^[A-Za-z0-9._-]{1,80}$/.test(cleanId)) {
    return { ok: false, status: 400, serverUrl: baseUrl, record: null, error: 'Invalid match ID.' };
  }
  const res = await fetchJsonWithTimeout(`${baseUrl}/history/${encodeURIComponent(cleanId)}`, 6000);
  if (res.ok && res.data && typeof res.data === 'object') {
    return { ok: true, status: res.status || 200, serverUrl: baseUrl, data: res.data, record: res.data, error: '' };
  }
  return {
    ok: false,
    status: res.status || 0,
    serverUrl: baseUrl,
    data: null,
    record: null,
    error: (res.data && typeof res.data.error === 'string' && res.data.error) || res.error || 'Match stats are unavailable.',
  };
}

async function fetchDeathMap(mapName) {
  const baseUrl = getActiveServerUrl();
  const cleanMap = typeof mapName === 'string' ? mapName.trim() : '';
  if (!cleanMap || cleanMap.length > 80) {
    return { ok: false, status: 400, serverUrl: baseUrl, deaths: null, error: 'Invalid map name.' };
  }
  const res = await fetchJsonWithTimeout(`${baseUrl}/history/deaths?map=${percentEncodeMapParam(cleanMap)}`, 6000);
  if (res.ok && res.data && typeof res.data === 'object') {
    return { ok: true, status: res.status || 200, serverUrl: baseUrl, deaths: res.data, data: res.data, error: '' };
  }
  return {
    ok: false,
    status: res.status || 0,
    serverUrl: baseUrl,
    deaths: null,
    data: null,
    error: res.error || 'Death map data is unavailable.',
  };
}

async function fetchMatchHistory(options) {
  if (options && typeof options === 'object') {
    if (options.action === 'detail' || typeof options.matchId === 'string') {
      return fetchMatchDetail(options.id || options.matchId);
    }
    if (options.action === 'deaths' || typeof options.deathsMap === 'string') {
      return fetchDeathMap(options.map || options.deathsMap);
    }
  }
  const baseUrl = getActiveServerUrl();
  const limit =
    options && Number.isInteger(options.limit) && options.limit >= 1 && options.limit <= 100
      ? options.limit
      : 50;

  const historyRes = await fetchJsonWithTimeout(`${baseUrl}/history?limit=${limit}`, 6000);
  if (historyRes.ok && historyRes.data && Array.isArray(historyRes.data.history)) {
    return {
      ok: true,
      source: 'history',
      serverUrl: baseUrl,
      items: historyRes.data.history,
      total: typeof historyRes.data.total === 'number' ? historyRes.data.total : historyRes.data.history.length,
      error: '',
    };
  }

  const replaysRes = await fetchJsonWithTimeout(`${baseUrl}/replays`, 6000);
  if (replaysRes.ok && replaysRes.data && Array.isArray(replaysRes.data.replays)) {
    return {
      ok: true,
      source: 'replays',
      serverUrl: baseUrl,
      items: replaysRes.data.replays,
      total: typeof replaysRes.data.count === 'number' ? replaysRes.data.count : replaysRes.data.replays.length,
      error: '',
    };
  }

  return {
    ok: false,
    source: 'none',
    serverUrl: baseUrl,
    items: [],
    total: 0,
    error: historyRes.error || replaysRes.error || 'Match history is unavailable.',
  };
}

function sendGameStatus(payload) {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send('game:status', payload);
  }
}

function restoreMainWindow() {
  if (!mainWindow || mainWindow.isDestroyed()) return;
  if (mainWindow.isMinimized()) mainWindow.restore();
  mainWindow.show();
  mainWindow.focus();
}

function sanitizeDeepLinkRoom(raw) {
  if (typeof raw !== 'string') return '';
  const clean = raw.trim().replace(/[^A-Za-z0-9_-]/g, '').slice(0, 32);
  return clean;
}

function parseDeepLinkUrl(rawUrl) {
  if (typeof rawUrl !== 'string') return null;
  const trimmed = rawUrl.trim();
  if (!/^ants3d:\/\//i.test(trimmed)) return null;
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return null;
  }
  const host = (parsed.hostname || '').toLowerCase();
  const pathParts = (parsed.pathname || '')
    .split('/')
    .map((p) => p.trim())
    .filter(Boolean);
  if (host === 'join') {
    const room = sanitizeDeepLinkRoom(pathParts[0] || parsed.searchParams.get('room') || '');
    return { action: 'join', room };
  }
  if (host === 'open' || host === '') {
    const room = sanitizeDeepLinkRoom(parsed.searchParams.get('room') || '');
    return { action: room ? 'join' : 'open', room };
  }
  const fallbackRoom = sanitizeDeepLinkRoom(parsed.searchParams.get('room') || '');
  return { action: fallbackRoom ? 'join' : 'open', room: fallbackRoom };
}

function extractDeepLinkFromArgv(argv) {
  if (!Array.isArray(argv)) return '';
  for (const arg of argv) {
    if (typeof arg === 'string' && /^ants3d:\/\//i.test(arg.trim())) {
      return arg.trim();
    }
  }
  return '';
}

function dispatchDeepLinkRoom(roomCode) {
  const cleanRoom = sanitizeDeepLinkRoom(roomCode);
  restoreMainWindow();
  if (!cleanRoom) return;
  if (mainWindow && !mainWindow.isDestroyed() && !mainWindow.webContents.isLoadingMainFrame()) {
    mainWindow.webContents.send('deeplink:join', { room: cleanRoom });
    mainWindow.webContents
      .executeJavaScript(
        `window.dispatchEvent(new CustomEvent('ants:deeplink-join', { detail: ${JSON.stringify({ room: cleanRoom })} }));`
      )
      .catch(() => {});
  } else {
    pendingDeepLinkRoom = cleanRoom;
  }
}

function handleDeepLinkUrl(rawUrl) {
  const parsed = parseDeepLinkUrl(rawUrl);
  if (!parsed) return false;
  if (parsed.room) {
    dispatchDeepLinkRoom(parsed.room);
  } else {
    restoreMainWindow();
  }
  return true;
}

function registerProtocolClient() {
  try {
    if (process.defaultApp && process.argv.length >= 2) {
      app.setAsDefaultProtocolClient(DEEP_LINK_SCHEME, process.execPath, [path.resolve(process.argv[1])]);
    } else {
      app.setAsDefaultProtocolClient(DEEP_LINK_SCHEME);
    }
  } catch (_err) {
    // Non-fatal on environments that restrict custom URL registration.
  }
}

function startCompanionServer() {
  if (companionServer) return;

  const applyCors = (req, res) => {
    const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
    if (origin && COMPANION_ALLOWED_ORIGINS.has(origin)) {
      res.setHeader('Access-Control-Allow-Origin', origin);
      res.setHeader('Vary', 'Origin');
    }
    res.setHeader('Access-Control-Allow-Methods', 'GET, POST, OPTIONS');
    res.setHeader('Access-Control-Allow-Headers', 'Content-Type, Accept');
    if (req.headers['access-control-request-private-network'] === 'true') {
      res.setHeader('Access-Control-Allow-Private-Network', 'true');
    }
  };

  const replyJson = (req, res, statusCode, payload) => {
    applyCors(req, res);
    const body = JSON.stringify(payload);
    res.writeHead(statusCode, {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
      'Content-Length': Buffer.byteLength(body),
    });
    res.end(body);
  };

  const server = http.createServer((req, res) => {
    if (req.method === 'OPTIONS') {
      applyCors(req, res);
      res.writeHead(204);
      res.end();
      return;
    }

    let parsedUrl;
    try {
      parsedUrl = new URL(req.url || '/', `http://${COMPANION_HOST}:${COMPANION_PORT}`);
    } catch (_err) {
      replyJson(req, res, 400, { ok: false, error: 'Bad request' });
      return;
    }

    const pathname = parsedUrl.pathname;
    if (req.method === 'GET' && pathname === '/ping') {
      replyJson(req, res, 200, {
        ok: true,
        app: 'ants-and-uncles',
        version: app.getVersion(),
        platform: process.platform,
      });
      return;
    }

    if (pathname === '/open') {
      const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';
      if (origin && !isCompanionOriginAllowed(origin)) {
        replyJson(req, res, 403, { ok: false, error: 'Forbidden origin' });
        return;
      }
      if (req.method !== 'POST') {
        res.setHeader('Allow', 'POST, OPTIONS');
        replyJson(req, res, 405, { ok: false, error: 'Method not allowed' });
        return;
      }

      const queryRoom = sanitizeDeepLinkRoom(parsedUrl.searchParams.get('room') || '');
      if (queryRoom) {
        dispatchDeepLinkRoom(queryRoom);
        replyJson(req, res, 200, { ok: true, focused: true, room: queryRoom });
        return;
      }

      const chunks = [];
      let total = 0;
      req.on('data', (chunk) => {
        total += chunk.length;
        if (total <= 4096) chunks.push(chunk);
      });
      req.on('end', () => {
        let bodyRoom = '';
        try {
          const raw = Buffer.concat(chunks).toString('utf8').trim();
          if (raw) {
            const data = JSON.parse(raw);
            if (data && typeof data.room === 'string') {
              bodyRoom = sanitizeDeepLinkRoom(data.room);
            }
          }
        } catch (_err) {}
        if (bodyRoom) dispatchDeepLinkRoom(bodyRoom);
        else restoreMainWindow();
        replyJson(req, res, 200, { ok: true, focused: true, room: bodyRoom });
      });
      req.on('error', () => {
        restoreMainWindow();
        replyJson(req, res, 200, { ok: true, focused: true, room: '' });
      });
      return;
    }

    replyJson(req, res, 404, { ok: false, error: 'Not found' });
  });

  server.on('error', (err) => {
    if (err && err.code === 'EADDRINUSE') {
      // Quietly ignore if another instance already holds 127.0.0.1:41998.
      companionServer = null;
      return;
    }
    companionServer = null;
  });

  try {
    server.listen(COMPANION_PORT, COMPANION_HOST, () => {
      companionServer = server;
    });
  } catch (_err) {
    companionServer = null;
  }
}

async function fetchBinaryBytes(url, timeoutMs) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs || 8000);
  try {
    const res = await fetch(url, {
      method: 'GET',
      cache: 'no-store',
      signal: controller.signal,
    });
    if (!res.ok) {
      return { ok: false, status: res.status, buffer: null, error: `HTTP ${res.status}` };
    }
    const arr = await res.arrayBuffer();
    return { ok: true, status: res.status, buffer: Buffer.from(arr), error: '' };
  } catch (err) {
    return { ok: false, status: 0, buffer: null, error: err && err.message ? err.message : String(err) };
  } finally {
    clearTimeout(timer);
  }
}

function writeFileAtomic(targetPath, buffer) {
  const partPath = `${targetPath}.part`;
  fs.writeFileSync(partPath, buffer);
  fs.renameSync(partPath, targetPath);
}

function cleanupTempReplayFiles(tempPath) {
  if (!tempPath) return;
  for (const p of [tempPath, `${tempPath}.part`]) {
    try {
      if (fs.existsSync(p)) fs.unlinkSync(p);
    } catch (_err) {}
  }
}

async function launchGame(options) {
  if (activeGameChild) {
    return { ok: false, error: 'A game instance is already running.' };
  }

  const settings = loadSettings();
  const binaryPath = findGameBinary(settings.gameBinaryPath);
  if (!binaryPath) {
    return {
      ok: false,
      error: 'Game executable not found.',
    };
  }

  const opts = options && typeof options === 'object' ? { ...options } : {};
  const baseUrl = getActiveServerUrl();
  if (IS_PACKAGED) {
    if (
      (typeof opts.joinUrl === 'string' && isLoopbackUrl(opts.joinUrl)) ||
      (typeof opts.server === 'string' && isLoopbackUrl(opts.server)) ||
      (typeof opts.mapServer === 'string' && isLoopbackUrl(opts.mapServer))
    ) {
      return { ok: false, error: 'Local server connections are disabled in packaged builds.' };
    }
    opts.allowLoopback = false;
  }
  const mapsCacheDir = getMapsCacheDir();
  let tempReplayPath = '';
  let stagedReplayBuffer = null;
  let liveStreamUrl = '';
  let liveLastBytes = 0;

  if (typeof opts.liveId === 'string' && opts.liveId.trim()) {
    liveStreamUrl = `${baseUrl}/live/${encodeURIComponent(opts.liveId.trim())}`;
    const initial = await fetchBinaryBytes(liveStreamUrl, 5000);
    if (!initial.ok || !initial.buffer || initial.buffer.length === 0) {
      return {
        ok: false,
        error: initial.status
          ? `Live match stream unavailable (HTTP ${initial.status})`
          : `Live match stream unavailable (${initial.error || 'network error'})`,
      };
    }
    const safeId = opts.liveId.trim().replace(/[^A-Za-z0-9._-]/g, '_') || 'match';
    tempReplayPath = path.join(os.tmpdir(), `ants-live-${safeId}.antsrep`);
    try {
      writeFileAtomic(tempReplayPath, initial.buffer);
      stagedReplayBuffer = initial.buffer;
      liveLastBytes = initial.buffer.length;
    } catch (err) {
      cleanupTempReplayFiles(tempReplayPath);
      return { ok: false, error: `Failed to stage live stream: ${err && err.message ? err.message : String(err)}` };
    }
    opts.replay = tempReplayPath;
    opts.replayLive = true;
    delete opts.joinUrl;
    delete opts.server;
    delete opts.room;
  } else if (typeof opts.replayFile === 'string' && opts.replayFile.trim()) {
    const rawFile = opts.replayFile.trim();
    const fileName = /\.antsrep$/i.test(rawFile) ? rawFile : `${rawFile}.antsrep`;
    const downloadUrl = `${baseUrl}/replays/${encodeURIComponent(fileName)}`;
    const downloaded = await fetchBinaryBytes(downloadUrl, 12000);
    if (!downloaded.ok || !downloaded.buffer || downloaded.buffer.length === 0) {
      return {
        ok: false,
        error: downloaded.status
          ? `Replay file unavailable on server (HTTP ${downloaded.status})`
          : `Could not download replay (${downloaded.error || 'network error'})`,
      };
    }
    const safeName = fileName.replace(/[^A-Za-z0-9._-]/g, '_');
    tempReplayPath = path.join(os.tmpdir(), `ants-replay-${safeName}`);
    try {
      writeFileAtomic(tempReplayPath, downloaded.buffer);
      stagedReplayBuffer = downloaded.buffer;
    } catch (err) {
      cleanupTempReplayFiles(tempReplayPath);
      return { ok: false, error: `Failed to save replay file: ${err && err.message ? err.message : String(err)}` };
    }
    opts.replay = tempReplayPath;
    delete opts.replayLive;
    delete opts.joinUrl;
    delete opts.server;
    delete opts.room;
  }

  // Always pass map server & persistent cache dir to native ants on all launch modes.
  opts.mapServer = baseUrl;
  opts.mapCache = mapsCacheDir;

  // Pre-fetch community/server maps into maps-cache before spawning native ants.
  const isReplayLaunch = typeof opts.replay === 'string' && opts.replay.trim().length > 0;
  const isOnlineLaunch =
    !isReplayLaunch &&
    ((typeof opts.joinUrl === 'string' && opts.joinUrl.trim().length > 0) ||
      (typeof opts.server === 'string' &&
        opts.server.trim().length > 0 &&
        typeof opts.room === 'string' &&
        opts.room.trim().length > 0));

  if (isReplayLaunch) {
    const replayInfo = extractReplayMapInfo(stagedReplayBuffer || opts.replay.trim());
    if (replayInfo && replayInfo.name) {
      await ensureMapAvailable(replayInfo.name, baseUrl, {
        expectedHash: replayInfo.hash || '',
      });
    }
  } else if (isOnlineLaunch) {
    const candidateRoomMap =
      typeof opts.roomMap === 'string' && opts.roomMap.trim()
        ? opts.roomMap.trim()
        : typeof opts.prefetchMap === 'string' && opts.prefetchMap.trim()
        ? opts.prefetchMap.trim()
        : '';
    if (candidateRoomMap) {
      const roomMapBase = path.win32.basename(candidateRoomMap);
      if (validMapName(roomMapBase)) {
        await ensureMapAvailable(roomMapBase, baseUrl);
      }
    }
  } else if (typeof opts.map === 'string' && opts.map.trim()) {
    const rawMap = opts.map.trim();
    if (!isExistingFile(rawMap)) {
      const mapBase = path.win32.basename(rawMap);
      if (validMapName(mapBase)) {
        const ensured = await ensureMapAvailable(mapBase, baseUrl);
        if (ensured.ok && ensured.path) {
          opts.map = ensured.path;
        } else {
          return {
            ok: false,
            error: ensured.error || `Map "${mapBase}" is not available on this computer or the server.`,
          };
        }
      }
    }
  }

  if (isOnlineLaunch && !opts.namePass) {
    const playIdentity = await fetchHubPlayIdentity(baseUrl);
    if (playIdentity && playIdentity.pass) {
      opts.namePass = playIdentity.pass;
      if (playIdentity.name) {
        opts.name = playIdentity.name;
      }
    }
  }

  if (IS_DEV_SERVER && !isReplayLaunch && !isOnlineLaunch && !opts.server) {
    opts.server = baseUrl;
  }

  const args = buildGameArgs(opts, settings, { allowLoopback: SERVER_POLICY.allowLoopback });
  const autoMinimize =
    typeof opts.autoMinimize === 'boolean'
      ? opts.autoMinimize
      : settings.autoMinimizeOnLaunch !== false;

  let child;
  let stderrChunks = '';
  try {
    child = spawn(binaryPath, args, {
      cwd: REPO_ROOT,
      detached: false,
      stdio: ['ignore', 'ignore', 'pipe'],
      windowsHide: false,
    });
    if (child.stderr) {
      child.stderr.on('data', (chunk) => {
        if (stderrChunks.length < 4096) {
          stderrChunks += String(chunk);
        }
      });
    }
  } catch (err) {
    cleanupTempReplayFiles(tempReplayPath);
    const message = err && err.message ? err.message : String(err);
    sendGameStatus({ state: 'error', error: message });
    return { ok: false, error: message };
  }

  let livePollTimer = null;
  let livePollInFlight = false;
  const stopTempReplay = (removeFiles) => {
    if (livePollTimer) {
      clearInterval(livePollTimer);
      livePollTimer = null;
    }
    if (removeFiles) cleanupTempReplayFiles(tempReplayPath);
  };

  if (tempReplayPath && liveStreamUrl) {
    livePollTimer = setInterval(async () => {
      if (livePollInFlight || !activeGameChild) return;
      livePollInFlight = true;
      try {
        const res = await fetchBinaryBytes(liveStreamUrl, 5000);
        if (res.status === 404) {
          stopTempReplay(false);
        } else if (res.ok && res.buffer && res.buffer.length > liveLastBytes) {
          writeFileAtomic(tempReplayPath, res.buffer);
          liveLastBytes = res.buffer.length;
        }
      } catch (_err) {
        // Ignore transient poll errors; next interval retries.
      } finally {
        livePollInFlight = false;
      }
    }, 2000);
  }

  activeGameChild = child;
  sendGameStatus({ state: 'running', pid: child.pid, binaryPath, args });

  if (autoMinimize && mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.minimize();
  }

  child.on('error', (err) => {
    stopTempReplay(true);
    activeGameChild = null;
    restoreMainWindow();
    sendGameStatus({
      state: 'error',
      error: err && err.message ? err.message : String(err),
    });
  });

  child.on('exit', (code, signal) => {
    stopTempReplay(true);
    activeGameChild = null;
    restoreMainWindow();
    const exitCode = code === null ? 0 : code;
    let errorDetail = '';
    if (exitCode !== 0 && stderrChunks.trim()) {
      const lines = stderrChunks
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter((line) => line && !/^Failed to initialize Ants Application$/i.test(line));
      errorDetail = lines.length > 0 ? lines[0] : stderrChunks.trim().slice(0, 240);
    }
    sendGameStatus({
      state: 'exited',
      code: exitCode,
      signal: signal || null,
      error: errorDetail,
    });
  });

  return { ok: true, pid: child.pid, binaryPath, args };
}

async function getPlatformInfo() {
  const settings = loadSettings();
  const primaryDisplay = screen.getPrimaryDisplay();
  const displays = screen.getAllDisplays().map((d, index) => ({
    index,
    id: d.id,
    label: d.label || `Display ${index + 1}`,
    width: d.size.width,
    height: d.size.height,
    scaleFactor: d.scaleFactor,
    primary: d.id === primaryDisplay.id,
  }));

  const serverUrl = getActiveServerUrl();
  const devUser = IS_DEV_SERVER ? await getDevAuthUser(serverUrl) : '';

  return {
    os: process.platform,
    arch: process.arch,
    displays,
    binaryPath: findGameBinary(settings.gameBinaryPath),
    dataRoot: REPO_ROOT,
    settingsIniPath: getGameSettingsIniPath(),
    serverUrl,
    devMode: IS_DEV_SERVER,
    devUser,
    appVersion: app.getVersion(),
    gameRunning: Boolean(activeGameChild),
  };
}

function createWindow() {
  mainWindow = new BrowserWindow({
    width: 1440,
    height: 900,
    minWidth: 1100,
    minHeight: 700,
    title: 'Ants & Uncles',
    backgroundColor: '#070b0f',
    autoHideMenuBar: true,
    icon: isExistingFile(ICON_PATH) ? ICON_PATH : undefined,
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: false,
    },
  });

  mainWindow.loadFile(path.join(__dirname, 'renderer', 'index.html'));
  mainWindow.webContents.on('did-finish-load', () => {
    if (pendingDeepLinkRoom) {
      const room = pendingDeepLinkRoom;
      pendingDeepLinkRoom = '';
      dispatchDeepLinkRoom(room);
    }
  });
  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

function sendUpdaterStatus(payload) {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send('updater:status', payload);
  }
}

function getAutoUpdater() {
  if (autoUpdaterInstance !== null) return autoUpdaterInstance;
  try {
    const mod = require('electron-updater');
    autoUpdaterInstance = mod && mod.autoUpdater ? mod.autoUpdater : null;
  } catch (_err) {
    autoUpdaterInstance = null;
  }
  return autoUpdaterInstance;
}

function setupAutoUpdater() {
  if (updaterWired) return getAutoUpdater();
  const updater = getAutoUpdater();
  if (!updater) return null;
  updaterWired = true;
  updater.autoDownload = true;
  updater.autoInstallOnAppQuit = true;

  updater.on('checking-for-update', () => {
    sendUpdaterStatus({ status: 'checking', version: app.getVersion() });
  });
  updater.on('update-available', (info) => {
    sendUpdaterStatus({ status: 'available', version: (info && info.version) || '' });
  });
  updater.on('update-not-available', (info) => {
    sendUpdaterStatus({ status: 'not-available', version: (info && info.version) || app.getVersion() });
  });
  updater.on('download-progress', (progress) => {
    sendUpdaterStatus({
      status: 'downloading',
      percent: progress && typeof progress.percent === 'number' ? Math.round(progress.percent) : 0,
    });
  });
  updater.on('update-downloaded', (info) => {
    sendUpdaterStatus({ status: 'downloaded', version: (info && info.version) || '' });
  });
  updater.on('error', (err) => {
    sendUpdaterStatus({ status: 'error', error: err && err.message ? err.message : String(err) });
  });
  return updater;
}

async function fetchHubSessionCookieHeader(baseUrl) {
  try {
    const cookies = await session.defaultSession.cookies.get({ url: baseUrl });
    const wanted = cookies.filter(
      (c) => c && c.value && (c.name === '__Host-ants_hub' || c.name === 'ants_dev_user')
    );
    return wanted.map((c) => `${c.name}=${c.value}`).join('; ');
  } catch (_err) {
    return '';
  }
}

async function fetchHubPlayIdentity(baseUrl) {
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return null;
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) return null;

  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  try {
    const response = await fetch(`${baseUrl}/hub/me`, {
      method: 'GET',
      cache: 'no-store',
      headers: {
        Accept: 'application/json',
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: cookieHeader,
      },
      signal: controller.signal,
    });
    if (!response.ok) return null;
    const data = await response.json();
    if (!data || typeof data !== 'object') return null;
    const play = data.play && typeof data.play === 'object' ? data.play : null;
    const youName = data.you && typeof data.you.name === 'string' ? data.you.name.trim() : '';
    const playName = play && typeof play.name === 'string' ? play.name.trim() : youName;
    const playPass = play && typeof play.pass === 'string' ? play.pass.trim() : '';
    if (!playName && !playPass) return null;
    return { name: playName, pass: playPass };
  } catch (_err) {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

async function getDevAuthUser(baseUrl) {
  try {
    const identity = await fetchHubPlayIdentity(baseUrl);
    return identity && identity.name ? identity.name : '';
  } catch (_err) {
    return '';
  }
}

async function hasHubAuthCookie(baseUrl) {
  try {
    const cookies = await session.defaultSession.cookies.get({ url: baseUrl });
    return cookies.some(
      (c) => c && (c.name === '__Host-ants_hub' || c.name === 'ants_hub' || c.name === 'ants_dev_user')
    );
  } catch (_err) {
    return false;
  }
}

function getCleanChromeUserAgent() {
  const base = app.userAgentFallback || '';
  const cleaned = base
    .replace(/\s*Electron\/[^\s]+/gi, '')
    .replace(/\s*ants-and-uncles-client\/[^\s]+/gi, '')
    .replace(/\s{2,}/g, ' ')
    .trim();
  return (
    cleaned ||
    'Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/134.0.0.0 Safari/537.36'
  );
}

async function loginDiscord() {
  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, error: 'Invalid server URL.' };
  }

  if (IS_DEV_SERVER) {
    const me = await fetchJsonWithTimeout(`${baseUrl}/hub/me`, 2500);
    if (!me.ok || !me.data) {
      return {
        ok: false,
        error: `Local dev server (${baseUrl}) is not reachable. Run "npm run dev" to start it.`,
      };
    }
  }

  if (authWindow && !authWindow.isDestroyed()) {
    authWindow.focus();
    return { ok: false, error: 'Sign-in window is already open.' };
  }

  return new Promise((resolve) => {
    let settled = false;
    const finish = (result) => {
      if (settled) return;
      settled = true;
      if (authWindow && !authWindow.isDestroyed()) {
        try { authWindow.close(); } catch (_err) {}
      }
      authWindow = null;
      resolve(result);
    };

    const chromeUa = getCleanChromeUserAgent();
    authWindow = new BrowserWindow({
      width: 520,
      height: 740,
      parent: mainWindow && !mainWindow.isDestroyed() ? mainWindow : undefined,
      modal: Boolean(mainWindow && !mainWindow.isDestroyed()),
      title: 'Sign in with Discord — Ants & Uncles',
      backgroundColor: '#0c121a',
      autoHideMenuBar: true,
      webPreferences: {
        nodeIntegration: false,
        contextIsolation: true,
        sandbox: true,
      },
    });
    authWindow.webContents.setUserAgent(chromeUa);

    const checkUrlCompleted = async (urlStr) => {
      if (settled || !urlStr) return;
      let parsed;
      try {
        parsed = new URL(urlStr);
      } catch (_err) {
        return;
      }
      if (parsed.origin !== targetOrigin) return;
      const p = parsed.pathname || '/';
      if (p.startsWith('/hub/login') || p.startsWith('/hub/callback')) return;
      if (p === '/' || p.startsWith('/hub/') || (await hasHubAuthCookie(baseUrl))) {
        const devUser = IS_DEV_SERVER ? await getDevAuthUser(baseUrl) : '';
        finish({ ok: true, devUser });
      }
    };

    authWindow.webContents.on('did-navigate', (_ev, url) => { checkUrlCompleted(url); });
    authWindow.webContents.on('did-redirect-navigation', (_ev, url) => { checkUrlCompleted(url); });
    authWindow.webContents.on('did-finish-load', () => {
      if (authWindow && !authWindow.isDestroyed()) {
        checkUrlCompleted(authWindow.webContents.getURL());
      }
    });

    authWindow.on('closed', async () => {
      authWindow = null;
      if (!settled) {
        const authed = await hasHubAuthCookie(baseUrl);
        const devUser = authed && IS_DEV_SERVER ? await getDevAuthUser(baseUrl) : '';
        finish(authed ? { ok: true, devUser } : { ok: false, canceled: true });
      }
    });

    authWindow.loadURL(`${baseUrl}/hub/login?next=home`, { userAgent: chromeUa }).catch((err) => {
      finish({ ok: false, error: err && err.message ? err.message : String(err) });
    });
  });
}

async function logoutDiscord() {
  const baseUrl = getActiveServerUrl();
  try {
    const cookies = await session.defaultSession.cookies.get({ url: baseUrl });
    for (const c of cookies) {
      if (c && (c.name === '__Host-ants_hub' || c.name === '__Host-ants_oauth' || c.name.includes('ants'))) {
        try {
          await session.defaultSession.cookies.remove(baseUrl, c.name);
        } catch (_err) {}
      }
    }
  } catch (_err) {}
  return { ok: true };
}

function configureMapMakerEmbedHeaders() {
  if (!session || !session.defaultSession || !session.defaultSession.webRequest) return;
  let serverOrigin = '';
  try {
    serverOrigin = new URL(getActiveServerUrl()).origin;
  } catch (_err) {
    return;
  }
  if (!serverOrigin) return;

  session.defaultSession.webRequest.onHeadersReceived(
    { urls: [`${serverOrigin}/mapmaker*`], types: ['subFrame'] },
    (details, callback) => {
      const headers = details && details.responseHeaders ? { ...details.responseHeaders } : {};
      for (const key of Object.keys(headers)) {
        const lower = key.toLowerCase();
        if (lower === 'x-frame-options') {
          delete headers[key];
        } else if (lower === 'content-security-policy' && Array.isArray(headers[key])) {
          headers[key] = headers[key].map((val) =>
            typeof val === 'string'
              ? val.replace(/\bframe-ancestors\s+'none'/gi, 'frame-ancestors *')
              : val
          );
        }
      }
      callback({ responseHeaders: headers });
    }
  );
}

function configureDesktopGameWsHeaders() {
  if (!session || !session.defaultSession || !session.defaultSession.webRequest) return;
  let serverUrl;
  try {
    serverUrl = new URL(getActiveServerUrl());
  } catch (_err) {
    return;
  }
  const httpOrigin = serverUrl.origin;
  const wsProto = serverUrl.protocol === 'https:' ? 'wss:' : 'ws:';
  const wsOrigin = `${wsProto}//${serverUrl.host}`;
  if (!httpOrigin || !wsOrigin) return;

  // Desktop Electron loads renderer/index.html over file://, which makes Chromium send
  // "Origin: file://". Production nginx /ws explicitly allows desktop clients with no Origin
  // header while refusing "file://"/"null" web origins; omit Chromium's file:// pseudo-origin
  // so Electron identifies cleanly as a desktop program just like the native game binary.
  session.defaultSession.webRequest.onBeforeSendHeaders(
    { urls: [`${wsOrigin}/ws`, `${httpOrigin}/ws`], types: ['webSocket'] },
    (details, callback) => {
      const headers = details && details.requestHeaders ? { ...details.requestHeaders } : {};
      for (const key of Object.keys(headers)) {
        if (key.toLowerCase() === 'origin') {
          const val = String(headers[key] || '').trim().toLowerCase();
          if (val === 'file://' || val === 'null' || val === '') {
            delete headers[key];
          }
        }
      }
      callback({ requestHeaders: headers });
    }
  );

  // For Electron's authenticated /hub/ws connection (which sends Chromium's stored HttpOnly hub
  // cookie), rewrite the file:// pseudo-origin to the server's exact origin + same-origin metadata.
  session.defaultSession.webRequest.onBeforeSendHeaders(
    { urls: [`${wsOrigin}/hub/ws`, `${httpOrigin}/hub/ws`], types: ['webSocket'] },
    (details, callback) => {
      const headers = details && details.requestHeaders ? { ...details.requestHeaders } : {};
      let originKey = '';
      for (const key of Object.keys(headers)) {
        if (key.toLowerCase() === 'origin') originKey = key;
      }
      const curOrigin = originKey ? String(headers[originKey] || '').trim().toLowerCase() : '';
      if (!curOrigin || curOrigin === 'file://' || curOrigin === 'null') {
        if (originKey) delete headers[originKey];
        headers.Origin = httpOrigin;
        headers['Sec-Fetch-Site'] = 'same-origin';
      }
      callback({ requestHeaders: headers });
    }
  );
}

function registerIpcHandlers() {
  ipcMain.handle('platform:info', () => getPlatformInfo());
  ipcMain.handle('maps:list', () => listMaps());
  ipcMain.handle('history:fetch', (_event, options) => fetchMatchHistory(options));
  ipcMain.handle('history:detail', (_event, id) => fetchMatchDetail(id));
  ipcMain.handle('history:deaths', (_event, mapName) => fetchDeathMap(mapName));
  ipcMain.handle('settings:load', () => loadSettings());
  ipcMain.handle('settings:save', (_event, patch) => saveSettings(patch));
  ipcMain.handle('gameSettings:load', () => loadGameSettingsIni(getGameSettingsIniPath()));
  ipcMain.handle('gameSettings:save', (_event, patch) => saveGameSettingsIni(getGameSettingsIniPath(), patch));
  ipcMain.handle('hub:fetchState', () => fetchHubState());
  ipcMain.handle('auth:loginDiscord', () => loginDiscord());
  ipcMain.handle('auth:logoutDiscord', () => logoutDiscord());
  ipcMain.handle('updater:check', async () => {
    if (!app.isPackaged) {
      const payload = { ok: true, status: 'dev', version: app.getVersion() };
      sendUpdaterStatus(payload);
      return payload;
    }
    const updater = setupAutoUpdater();
    if (!updater) {
      const payload = { ok: false, status: 'error', error: 'Auto-updater unavailable.' };
      sendUpdaterStatus(payload);
      return payload;
    }
    try {
      await updater.checkForUpdates();
      return { ok: true, status: 'checking', version: app.getVersion() };
    } catch (err) {
      const message = err && err.message ? err.message : String(err);
      sendUpdaterStatus({ status: 'error', error: message });
      return { ok: false, status: 'error', error: message };
    }
  });
  ipcMain.handle('updater:install', () => {
    const updater = getAutoUpdater();
    if (updater && app.isPackaged) {
      updater.quitAndInstall();
      return { ok: true };
    }
    return { ok: false, error: 'No downloaded update ready.' };
  });
  ipcMain.handle('game:launch', (_event, options) => launchGame(options));

  ipcMain.handle('dialog:pickBinary', async () => {
    const filters =
      process.platform === 'win32'
        ? [{ name: 'Game Executable', extensions: ['exe'] }]
        : [{ name: 'All Files', extensions: ['*'] }];
    const result = await dialog.showOpenDialog(mainWindow || undefined, {
      title: 'Select Ants Game Executable',
      properties: ['openFile'],
      filters,
    });
    if (result.canceled || !result.filePaths.length) {
      return { canceled: true, path: '' };
    }
    return { canceled: false, path: result.filePaths[0] };
  });

  ipcMain.on('window:control', (_event, action) => {
    if (!mainWindow || mainWindow.isDestroyed()) return;
    if (action === 'minimize') mainWindow.minimize();
    else if (action === 'maximize') {
      if (mainWindow.isMaximized()) mainWindow.unmaximize();
      else mainWindow.maximize();
    } else if (action === 'close') {
      mainWindow.close();
    }
  });
}

const gotSingleInstanceLock = app.requestSingleInstanceLock();
if (!gotSingleInstanceLock) {
  app.quit();
} else {
  app.on('open-url', (event, url) => {
    event.preventDefault();
    handleDeepLinkUrl(url);
  });

  app.on('second-instance', (_event, commandLine) => {
    const deepUrl = extractDeepLinkFromArgv(commandLine);
    if (deepUrl) {
      handleDeepLinkUrl(deepUrl);
    } else {
      restoreMainWindow();
    }
  });

  function setupDevAutoReload() {
    if (app.isPackaged || process.env.ANTS_NO_WATCH === '1') return;

    const rendererDir = path.join(__dirname, 'renderer');
    let reloadTimer = null;
    try {
      const rendererWatcher = fs.watch(rendererDir, (_eventType, filename) => {
        if (filename && !/\.(html|css|js)$/i.test(String(filename))) return;
        if (reloadTimer) clearTimeout(reloadTimer);
        reloadTimer = setTimeout(() => {
          reloadTimer = null;
          if (mainWindow && !mainWindow.isDestroyed()) {
            mainWindow.webContents.reloadIgnoringCache();
          }
        }, 150);
      });
      devWatchers.push(rendererWatcher);
    } catch (_err) {}

    let relaunchTimer = null;
    let relaunching = false;
    const triggerRelaunch = () => {
      if (relaunching) return;
      if (relaunchTimer) clearTimeout(relaunchTimer);
      relaunchTimer = setTimeout(() => {
        relaunchTimer = null;
        if (relaunching) return;
        relaunching = true;
        for (const w of devWatchers) {
          try { w.close(); } catch (_err) {}
        }
        if (IS_DEV_SERVER) {
          // Signal dev_stack.js to respawn Electron cleanly while keeping ants_server + proxy alive.
          app.exit(42);
        } else {
          app.relaunch();
          app.exit(0);
        }
      }, 250);
    };

    for (const file of ['main.js', 'preload.js']) {
      try {
        const watcher = fs.watch(path.join(__dirname, file), () => triggerRelaunch());
        devWatchers.push(watcher);
      } catch (_err) {}
    }

    app.on('will-quit', () => {
      if (reloadTimer) clearTimeout(reloadTimer);
      if (relaunchTimer) clearTimeout(relaunchTimer);
      for (const w of devWatchers) {
        try { w.close(); } catch (_err) {}
      }
      devWatchers.length = 0;
    });
  }

  app.whenReady().then(() => {
    registerProtocolClient();
    configureMapMakerEmbedHeaders();
    configureDesktopGameWsHeaders();
    registerIpcHandlers();
    createWindow();
    startCompanionServer();
    setupDevAutoReload();

    const initialDeepLink = extractDeepLinkFromArgv(process.argv);
    if (initialDeepLink) {
      handleDeepLinkUrl(initialDeepLink);
    }

    if (app.isPackaged) {
      const updater = setupAutoUpdater();
      if (updater) {
        updater.checkForUpdates().catch(() => {});
      }
    }

    app.on('activate', () => {
      if (BrowserWindow.getAllWindows().length === 0) {
        createWindow();
      }
    });
  });

  app.on('will-quit', () => {
    if (companionServer) {
      try { companionServer.close(); } catch (_err) {}
      companionServer = null;
    }
  });

  app.on('window-all-closed', () => {
    if (process.platform !== 'darwin') {
      app.quit();
    }
  });
}
