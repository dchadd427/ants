'use strict';

const crypto = require('crypto');
const http = require('http');
const path = require('path');
const fs = require('fs');
const os = require('os');
const { pathToFileURL } = require('url');
const { spawn, spawnSync, execFile } = require('child_process');
const { app, BrowserWindow, ipcMain, dialog, Menu, nativeImage, powerMonitor, screen, session, shell, Tray } = require('electron');
const { computeLobbyPool, DEFAULT_BASE_SIZE, DEFAULT_STEP_SIZE } = require('./src/lobby_pool');
const {
  loadGameSettingsIni,
  saveGameSettingsIni,
  resetGameSettingsIni,
  normalizeGraphicsQuality,
  normalizeFpsLimit,
  parseIniText,
} = require('./src/settings_ini');
const { buildGameArgs, redactSensitiveArgs } = require('./src/launch_args');
const {
  isValidRoomCode,
  normalizeSeatKeyHex,
  normalizeRejoinServerUrl,
  extractShardWsPath,
  serversMatch,
  rejoinFilePathForSettings,
  readRejoinFile,
  putRejoinFileEntry,
  removeRejoinFileEntry,
} = require('./src/rejoin_store');
const { DEFAULT_SERVER_URL, isLoopbackUrl, isPinnedOriginUrl, resolveServerPolicy } = require('./src/server_policy');
const { DEFAULT_THEME_ID, normalizeThemeId } = require('./src/themes');
const { normalizeBuildInfo } = require('./src/build_info');
const { parseBinaryProtocolVersion, extractServerProtocol, extractServerAppVersion } = require('./src/protocol_guard');
const {
  THUMB_SIZE,
  validMapName,
  normalizeHash16,
  extractReplayMapInfo,
  ensureMapAvailable: ensureMapAvailableInDir,
  ensureThumbCached,
} = require('./src/map_cache');
const {
  resolveUnifiedMapPreviewPath,
  scanLocalDiskMaps,
  createUnifiedCatalogManager,
} = require('./src/map_catalog_cache');
const {
  normalizeCloseAction,
  resolveCloseBehavior,
  sanitizeSettingsPatch,
  isSafeExternalUrl,
  isAllowlistedExternalUrl,
  isAllowedAuthNavUrl,
  isAllowedAdminNavUrl,
  isAllowedMainRendererUrl,
  isAuthorizedIpcEvent,
  isPermissionAllowed,
  buildTextContextMenuTemplate,
  validateCompanionHost,
  isSameOriginAsBase,
  sanitizeDeepLinkRoomStrict,
  parseDeepLinkUrlSafe,
  HUB_CHAT_FULL_IMAGE_PATH_RE,
  HUB_CHAT_IMAGE_MAX_UPLOAD_BYTES,
  hasValidChatImageMagic,
  applyDesktopWsBeforeSendHeaders,
  applyDesktopResponseHeaders,
  findGameBinarySafe,
  parseCodesignHasDeveloperId,
  buildValidatedReleaseUrl,
  isAllowedReleaseDownloadUrl,
  shouldUseManualMacUpdate,
} = require('./src/security_guards');
const {
  createDiscordRpcClient,
  createPresenceController,
  createClientIdDiscovery,
  isValidClientId,
} = require('./src/discord_rpc');
const {
  PERIODIC_UPDATE_CHECK_INTERVAL_MS,
  AUTO_UPDATE_CHECK_TIMEOUT_MS,
  checkGithubLatestReleaseFallback,
  createPeriodicUpdateChecker,
  runAutoUpdaterCheck,
} = require('./src/updater_fallback');
const {
  createLaunchSplashController,
  formatLaunchMapName,
  formatLaunchStatus,
  isGameReadyLine,
} = require('./src/launch_splash');
const { createVoiceDictationStarter } = require('./src/voice_dictation');

const REPO_ROOT = path.resolve(__dirname, '..');
const RENDERER_INDEX_PATH = path.join(__dirname, 'renderer', 'index.html');
const RENDERER_INDEX_URL = pathToFileURL(RENDERER_INDEX_PATH).href;
const FETCH_TIMEOUT_MS = 4000;
const MAX_REPLAY_BYTES = 32 * 1024 * 1024; // 32 MiB streaming cap
const COMPANION_MAX_BODY_BYTES = 4096;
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
  displayMode: 'borderless',
  resolution: '',
  displayIndex: 0,
  graphicsQuality: 'high',
  shadows: true,
  fpsLimit: 'unlimited',
  zoomEnabled: true,
  showFps: false,
  showPing: false,
  autoMinimizeOnLaunch: true,
  launchAtLogin: false,
  closeAction: 'ask',
  startCardSeconds: 10,
  hideTutorialBanner: false,
  uiAudioVolume: 70,
  uiAudioMuted: false,
  notifyJoinSound: true,
  notifyLeaveSound: true,
  notifyLobbyChatSound: true,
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

function getIconPath() {
  if (process.platform === 'win32') {
    const icoPath = resolveResourcePath('assets', 'ui_3d', 'ants_3d.ico');
    if (isExistingFile(icoPath)) return icoPath;
  }
  return resolveResourcePath('assets', 'ui_3d', 'app_icon_3d.png');
}

function createTrayIcon() {
  const iconPath = getIconPath();
  if (!isExistingFile(iconPath)) {
    return nativeImage.createEmpty();
  }
  let img = nativeImage.createFromPath(iconPath);
  if (process.platform !== 'win32' && img && !img.isEmpty()) {
    const size = process.platform === 'darwin' ? 18 : 22;
    img = img.resize({ width: size, height: size, quality: 'best' });
  }
  return img;
}

function isCompanionOriginAllowed(originHeader) {
  if (typeof originHeader !== 'string' || !originHeader.trim()) return false;
  return COMPANION_ALLOWED_ORIGINS.has(originHeader.trim());
}

let mainWindow = null;
let tray = null;
let isQuitting = false;
let hiddenForGame = false;
let activeGameChild = null;
let activeOnlineChild = null;
let authWindow = null;
let adminWindow = null;
let adminWindowOrigin = '';
let autoUpdaterInstance = null;
let autoUpdaterLoadError = null;
let updaterWired = false;
let periodicUpdateChecker = null;
let activeUpdateCheckPromise = null;
let cachedMacHasDeveloperId = null;
let pendingManualReleaseUrl = '';
let companionServer = null;
let pendingDeepLinkRoom = '';
let lastExternalDeepLink = { room: '', at: 0 };
let discordRpc = null;
let discordPresence = null;
let discordClientIdDiscovery = null;
let launchSplash = null;
const devWatchers = [];

function getLaunchSplash() {
  if (!launchSplash) {
    launchSplash = createLaunchSplashController({
      BrowserWindow,
      screen,
      splashHtmlPath: path.join(__dirname, 'renderer', 'launch_splash.html'),
      splashPreloadPath: path.join(__dirname, 'src', 'launch_splash_preload.js'),
      splashLogoPath: resolveResourcePath('assets', 'ui_3d', 'ants_logo.png'),
    });
  }
  return launchSplash;
}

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
  const override = typeof process.env.ANTS_SDL_PREF_DIR === 'string' ? process.env.ANTS_SDL_PREF_DIR.trim() : '';
  if (override) {
    return override;
  }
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

function getTempReplaysDir() {
  const dir = path.join(app.getPath('userData'), 'temp-replays');
  try {
    fs.mkdirSync(dir, { recursive: true, mode: 0o700 });
    if (process.platform !== 'win32') {
      fs.chmodSync(dir, 0o700);
    }
  } catch (_err) {}
  return dir;
}

function stageTempReplayPath(prefix, rawStem) {
  const safeStem = String(rawStem || 'match')
    .replace(/\.antsrep$/i, '')
    .replace(/[^A-Za-z0-9._-]/g, '_')
    .slice(0, 32) || 'match';
  const rand = crypto.randomBytes(8).toString('hex');
  return path.join(getTempReplaysDir(), `${prefix}-${safeStem}-${rand}.antsrep`);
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
  merged.fpsLimit = normalizeFpsLimit(merged.fpsLimit, DEFAULT_SETTINGS.fpsLimit);
  merged.zoomEnabled = merged.zoomEnabled !== false;
  merged.closeAction = normalizeCloseAction(merged.closeAction);
  merged.launchAtLogin = Boolean(merged.launchAtLogin);
  merged.hideTutorialBanner = Boolean(merged.hideTutorialBanner);
  const rawUiVol = Number(merged.uiAudioVolume);
  merged.uiAudioVolume = Number.isFinite(rawUiVol)
    ? Math.max(0, Math.min(100, Math.round(rawUiVol)))
    : DEFAULT_SETTINGS.uiAudioVolume;
  merged.uiAudioMuted = Boolean(merged.uiAudioMuted);
  merged.notifyJoinSound = merged.notifyJoinSound !== false;
  merged.notifyLeaveSound = merged.notifyLeaveSound !== false;
  merged.notifyLobbyChatSound = merged.notifyLobbyChatSound !== false;
  try {
    const iniPath = getGameSettingsIniPath();
    if (fs.existsSync(iniPath)) {
      const rawIni = fs.readFileSync(iniPath, 'utf8');
      const iniMap = parseIniText(rawIni);
      if (
        iniMap.has('graphics_quality') ||
        iniMap.has('shadows') ||
        iniMap.has('fps_limit') ||
        iniMap.has('zoom_enabled') ||
        iniMap.has('hide_tutorial_banner') ||
        iniMap.has('display_mode') ||
        iniMap.has('monitor') ||
        iniMap.has('resolution') ||
        iniMap.has('show_fps') ||
        iniMap.has('show_ping')
      ) {
        const ini = loadGameSettingsIni(iniPath);
        if (iniMap.has('graphics_quality')) {
          merged.graphicsQuality = normalizeGraphicsQuality(ini.graphicsQuality, merged.graphicsQuality);
        }
        if (iniMap.has('shadows')) {
          merged.shadows = ini.shadows !== false;
        }
        if (iniMap.has('fps_limit')) {
          merged.fpsLimit = normalizeFpsLimit(ini.fpsLimit, merged.fpsLimit);
        }
        if (iniMap.has('zoom_enabled')) {
          merged.zoomEnabled = ini.zoomEnabled !== false;
        }
        if (iniMap.has('hide_tutorial_banner')) {
          merged.hideTutorialBanner = Boolean(ini.hideTutorialBanner);
        }
        if (iniMap.has('display_mode')) {
          merged.displayMode = ini.displayMode;
        }
        if (iniMap.has('monitor')) {
          merged.displayIndex = ini.monitor;
        }
        if (iniMap.has('resolution')) {
          merged.resolution = ini.resolution;
        }
        if (iniMap.has('show_fps')) {
          merged.showFps = Boolean(ini.showFps);
        }
        if (iniMap.has('show_ping')) {
          merged.showPing = Boolean(ini.showPing);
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
  if (IS_PACKAGED) {
    merged.gameBinaryPath = '';
  }
  delete merged.viewMode;
  delete merged.hudArt;
  return merged;
}

function isLoginItemSupported() {
  return (
    (process.platform === 'win32' || process.platform === 'darwin') &&
    typeof app.getLoginItemSettings === 'function' &&
    typeof app.setLoginItemSettings === 'function'
  );
}

function getLoginItemState() {
  if (!isLoginItemSupported()) {
    return { ok: true, supported: false, openAtLogin: false };
  }
  try {
    const info = app.getLoginItemSettings() || {};
    return { ok: true, supported: true, openAtLogin: Boolean(info.openAtLogin) };
  } catch (err) {
    return {
      ok: false,
      supported: true,
      openAtLogin: false,
      error: err && err.message ? err.message : String(err),
    };
  }
}

function applyLoginItemSetting(enabled) {
  const want = Boolean(enabled);
  if (!isLoginItemSupported()) {
    return { ok: true, supported: false, openAtLogin: false };
  }
  try {
    app.setLoginItemSettings({ openAtLogin: want });
    const info = app.getLoginItemSettings() || {};
    return { ok: true, supported: true, openAtLogin: Boolean(info.openAtLogin) };
  } catch (err) {
    return {
      ok: false,
      supported: true,
      openAtLogin: false,
      error: err && err.message ? err.message : String(err),
    };
  }
}

function saveSettings(patch, opts = {}) {
  const current = loadSettings();
  const safePatch = sanitizeSettingsPatch(patch);
  const next = { ...current, ...safePatch };

  const toPersist = sanitizeSettingsPatch(next);
  if (!IS_PACKAGED && typeof current.gameBinaryPath === 'string' && current.gameBinaryPath) {
    toPersist.gameBinaryPath = current.gameBinaryPath;
  }
  toPersist.theme = normalizeThemeId(toPersist.theme);
  toPersist.graphicsQuality = normalizeGraphicsQuality(toPersist.graphicsQuality, DEFAULT_SETTINGS.graphicsQuality);
  toPersist.shadows = toPersist.shadows !== false;
  toPersist.fpsLimit = normalizeFpsLimit(toPersist.fpsLimit, DEFAULT_SETTINGS.fpsLimit);
  toPersist.zoomEnabled = toPersist.zoomEnabled !== false;
  toPersist.closeAction = normalizeCloseAction(toPersist.closeAction);
  toPersist.launchAtLogin = Boolean(toPersist.launchAtLogin);
  toPersist.hideTutorialBanner = Boolean(toPersist.hideTutorialBanner);
  const nextUiVol = Number(toPersist.uiAudioVolume);
  toPersist.uiAudioVolume = Number.isFinite(nextUiVol)
    ? Math.max(0, Math.min(100, Math.round(nextUiVol)))
    : DEFAULT_SETTINGS.uiAudioVolume;
  toPersist.uiAudioMuted = Boolean(toPersist.uiAudioMuted);
  toPersist.notifyJoinSound = toPersist.notifyJoinSound !== false;
  toPersist.notifyLeaveSound = toPersist.notifyLeaveSound !== false;
  toPersist.notifyLobbyChatSound = toPersist.notifyLobbyChatSound !== false;

  const filePath = getSettingsPath();
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, JSON.stringify(toPersist, null, 2), 'utf8');

  if (
    !opts.skipLoginItemApply &&
    Object.prototype.hasOwnProperty.call(safePatch, 'launchAtLogin') &&
    toPersist.launchAtLogin !== Boolean(current.launchAtLogin)
  ) {
    applyLoginItemSetting(toPersist.launchAtLogin);
  }

  // Keep overlapping settings.ini keys in sync with Electron config.
  try {
    const iniPatch = {};
    if (typeof safePatch.displayMode === 'string') {
      iniPatch.displayMode = safePatch.displayMode;
      iniPatch.fullscreen = safePatch.displayMode !== 'windowed';
    }
    if (typeof safePatch.resolution === 'string') {
      iniPatch.resolution = safePatch.resolution;
    }
    if (Number.isInteger(safePatch.displayIndex) && safePatch.displayIndex >= 0 && safePatch.displayIndex <= 15) {
      iniPatch.monitor = safePatch.displayIndex;
    }
    if (safePatch.graphicsQuality !== undefined) {
      const q = normalizeGraphicsQuality(safePatch.graphicsQuality, '');
      if (q) iniPatch.graphicsQuality = q;
    }
    if (typeof safePatch.shadows === 'boolean') iniPatch.shadows = safePatch.shadows;
    if (safePatch.fpsLimit !== undefined) {
      const fl = normalizeFpsLimit(safePatch.fpsLimit, '');
      if (fl) iniPatch.fpsLimit = fl;
    }
    if (typeof safePatch.zoomEnabled === 'boolean') iniPatch.zoomEnabled = safePatch.zoomEnabled;
    if (typeof safePatch.showFps === 'boolean') iniPatch.showFps = safePatch.showFps;
    if (typeof safePatch.showPing === 'boolean') iniPatch.showPing = safePatch.showPing;
    if (typeof safePatch.hideTutorialBanner === 'boolean') iniPatch.hideTutorialBanner = safePatch.hideTutorialBanner;
    if (typeof safePatch.playerName === 'string' && safePatch.playerName.trim()) {
      iniPatch.name = safePatch.playerName.trim();
    }
    if (Object.keys(iniPatch).length > 0) {
      saveGameSettingsIni(getGameSettingsIniPath(), iniPatch);
    }
  } catch (_err) {
    // Non-fatal if settings.ini directory is temporarily unavailable.
  }

  return loadSettings();
}

function resetAllSettings() {
  const current = loadSettings();
  const preservedName = typeof current.playerName === 'string' ? current.playerName : 'Player';
  const preservedConfigured = Boolean(current.usernameConfigured);
  const preservedBinary = !IS_PACKAGED && typeof current.gameBinaryPath === 'string' ? current.gameBinaryPath : '';

  const resetClient = {
    ...DEFAULT_SETTINGS,
    playerName: preservedName,
    usernameConfigured: preservedConfigured,
  };
  const toPersist = sanitizeSettingsPatch(resetClient);
  toPersist.theme = normalizeThemeId(DEFAULT_SETTINGS.theme);
  toPersist.graphicsQuality = normalizeGraphicsQuality(DEFAULT_SETTINGS.graphicsQuality, 'high');
  toPersist.shadows = true;
  toPersist.fpsLimit = DEFAULT_SETTINGS.fpsLimit;
  toPersist.zoomEnabled = true;
  toPersist.closeAction = 'ask';
  toPersist.launchAtLogin = false;
  toPersist.hideTutorialBanner = false;
  if (preservedBinary) {
    toPersist.gameBinaryPath = preservedBinary;
  }

  const filePath = getSettingsPath();
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, JSON.stringify(toPersist, null, 2), 'utf8');
  if (isLoginItemSupported()) {
    applyLoginItemSetting(false);
  }

  let gameSettings = null;
  try {
    gameSettings = resetGameSettingsIni(getGameSettingsIniPath(), { preserveKeys: ['name', 'server'] });
  } catch (_err) {
    gameSettings = loadGameSettingsIni(getGameSettingsIniPath());
  }

  return {
    settings: loadSettings(),
    gameSettings,
  };
}

function findGameBinary(configuredPath) {
  return findGameBinarySafe({
    configuredPath: IS_PACKAGED ? '' : configuredPath,
    isPackaged: IS_PACKAGED,
    resourcesPath: process.resourcesPath || '',
    repoRoot: REPO_ROOT,
    platform: process.platform,
    isFileFn: isExistingFile,
  });
}

function resolveMapPreviewPath(fileName, options) {
  const opts = options && typeof options === 'object' ? options : {};
  return resolveUnifiedMapPreviewPath(fileName, {
    cacheDir: opts.cacheDir || getMapsCacheDir(),
    hash: opts.hash || '',
    previews3DDir: opts.previews3DDir || resolveResourcePath('assets', 'ui_3d', 'map_previews_3d'),
    webFrontDir: opts.webFrontDir || resolveResourcePath('web', 'front'),
    baseUrl: typeof opts.baseUrl === 'string' ? opts.baseUrl : '',
    serverThumb: typeof opts.serverThumb === 'string' ? opts.serverThumb : '',
  });
}

function getMapResourceDirs() {
  return {
    assetsMapsDir: resolveResourcePath('assets', 'maps'),
    originalMapsDir: resolveResourcePath('Original-Ants', 'Maps'),
    communityDir: resolveResourcePath('Community-Maps'),
    previews3DDir: resolveResourcePath('assets', 'ui_3d', 'map_previews_3d'),
    webFrontDir: resolveResourcePath('web', 'front'),
  };
}

function listLocalDiskMaps() {
  return scanLocalDiskMaps({
    ...getMapResourceDirs(),
    cacheDir: getMapsCacheDir(),
    baseUrl: getActiveServerUrl(),
  });
}

const unifiedCatalog = createUnifiedCatalogManager({
  getBaseUrl: () => getActiveServerUrl(),
  getCacheDir: () => getMapsCacheDir(),
  getDirs: () => getMapResourceDirs(),
  fetchJson: (url, timeoutMs) => fetchJsonWithTimeout(url, timeoutMs),
  onUpdated: (maps) => {
    if (mainWindow && !mainWindow.isDestroyed() && Array.isArray(maps) && maps.length > 0) {
      mainWindow.webContents.send('maps:updated', maps);
    }
  },
});

// Unified catalog queries `${baseUrl}/maps/all` (persisted atomically to `<userData>/maps-cache/catalog.json`
// for instant startup/offline UI + async background refresh, shared with native C++ `--map-cache`).
async function listMaps() {
  return unifiedCatalog.listMaps();
}

async function cacheMapThumb(mapName, hash) {
  const cleanName = typeof mapName === 'string' ? mapName.trim() : '';
  if (!validMapName(cleanName)) {
    return { ok: false, error: 'Invalid map name.' };
  }
  const cleanHash = normalizeHash16(hash) || unifiedCatalog.findCatalogHash(cleanName);
  if (!cleanHash) {
    return { ok: false, error: 'Map hash unavailable.' };
  }
  const result = await ensureThumbCached(cleanName, cleanHash, getActiveServerUrl(), {
    cacheDir: getMapsCacheDir(),
    size: THUMB_SIZE,
    ext: 'png',
  });
  if (!result.ok || !result.path) {
    return { ok: false, error: result.error || 'Could not cache map thumbnail.' };
  }
  return {
    ok: true,
    fileUrl: pathToFileURL(result.path).href,
    cached: !result.downloaded,
    hash: result.hash,
    width: result.width,
    height: result.height,
  };
}

async function fetchJsonWithTimeout(url, timeoutMs = FETCH_TIMEOUT_MS) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs);
  try {
    const response = await fetch(url, {
      method: 'GET',
      cache: 'no-store',
      redirect: 'error',
      headers: { Accept: 'application/json' },
      signal: controller.signal,
    });
    if (!response.ok) {
      let errData = null;
      if (response.status === 503 && typeof response.json === 'function') {
        try { errData = await response.json(); } catch (_e) {}
      }
      return { ok: false, status: response.status, data: errData };
    }
    const data = await response.json();
    return { ok: true, status: response.status, data };
  } catch (err) {
    return { ok: false, status: 0, data: null, error: err && err.message ? err.message : String(err) };
  } finally {
    clearTimeout(timer);
  }
}

const SHARD_WS_PATH_RE = /^\/ws(?:\/[a-z0-9_-]{1,32})?$/;
const SHARD_LIVE_ID_RE = /^([a-z0-9_-]{1,32})\/([A-Za-z0-9_]{1,24}-[0-9]{8}-[0-9]{6}Z(?:-[0-9]{1,4})?)$/;

function normalizeShardWsPath(raw) {
  const s = typeof raw === 'string' ? raw.trim() : '';
  return SHARD_WS_PATH_RE.test(s) ? s : '/ws';
}

let shardsEndpointProbeState = { baseUrl: '', multi: null, checkedAt: 0 };

async function assignShard() {
  const baseUrl = getActiveServerUrl();
  const res = await fetchJsonWithTimeout(`${baseUrl}/hub/shards/assign`, 3500);
  if (res.ok && res.data && typeof res.data === 'object') {
    return {
      ok: true,
      shard: typeof res.data.shard === 'string' && res.data.shard ? res.data.shard : 'default',
      wsPath: normalizeShardWsPath(res.data.ws_path),
      singleShard: Boolean(res.data.single_shard),
      noReadyShard: false,
    };
  }
  if (res.status === 503 && res.data && res.data.error === 'no_ready_shard') {
    return {
      ok: false,
      shard: '',
      wsPath: '/ws',
      singleShard: false,
      noReadyShard: true,
      error: 'All game servers are currently draining. Please try again shortly.',
    };
  }
  return { ok: true, shard: 'default', wsPath: '/ws', singleShard: true, noReadyShard: false };
}

async function fetchHubState() {
  const baseUrl = getActiveServerUrl();
  const now = Date.now();
  const shardsProbeTtlMs = shardsEndpointProbeState.multi ? 60000 : 10 * 60 * 1000;
  const probeFresh = shardsEndpointProbeState.baseUrl === baseUrl && (now - shardsEndpointProbeState.checkedAt) < shardsProbeTtlMs;
  let useShards = probeFresh ? Boolean(shardsEndpointProbeState.multi) : true;
  let lobbiesRes = null;

  if (useShards) {
    lobbiesRes = await fetchJsonWithTimeout(`${baseUrl}/hub/shards/lobbies`);
    if (lobbiesRes.ok && lobbiesRes.data && Array.isArray(lobbiesRes.data.lobbies)) {
      shardsEndpointProbeState = { baseUrl, multi: true, checkedAt: now };
    } else if (lobbiesRes.status === 503 && lobbiesRes.data && lobbiesRes.data.error === 'shards_off') {
      shardsEndpointProbeState = { baseUrl, multi: false, checkedAt: now };
      useShards = false;
      lobbiesRes = null;
    } else if (lobbiesRes.status === 404 || lobbiesRes.status === 503) {
      shardsEndpointProbeState = { baseUrl, multi: false, checkedAt: now };
      useShards = false;
      lobbiesRes = null;
    } else if (!lobbiesRes.ok && lobbiesRes.status === 0) {
      return {
        online: false,
        serverUrl: baseUrl,
        devMode: IS_DEV_SERVER,
        lobbies: [],
        live: [],
        stats: null,
        pool: computeLobbyPool(0, DEFAULT_BASE_SIZE || 25, DEFAULT_STEP_SIZE || 10),
        fetchedAt: Date.now(),
        error: lobbiesRes.error || 'Offline',
      };
    }
  }

  if (!lobbiesRes) {
    lobbiesRes = await fetchJsonWithTimeout(`${baseUrl}/lobbies`);
  }
  if (!lobbiesRes.ok && lobbiesRes.status === 0) {
    return {
      online: false,
      serverUrl: baseUrl,
      devMode: IS_DEV_SERVER,
      lobbies: [],
      live: [],
      stats: null,
      pool: computeLobbyPool(0, DEFAULT_BASE_SIZE || 25, DEFAULT_STEP_SIZE || 10),
      fetchedAt: Date.now(),
      error: lobbiesRes.error || 'Offline',
    };
  }

  const [liveRes, statsRes] = await Promise.all([
    fetchJsonWithTimeout(`${baseUrl}${useShards ? '/hub/shards/live' : '/live'}`),
    fetchJsonWithTimeout(`${baseUrl}${useShards ? '/hub/shards/stats' : '/stats'}`),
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
  const serverProtocol = extractServerProtocol({
    live: liveRes.ok ? liveRes.data : null,
    lobbies: lobbiesRes.ok ? lobbiesRes.data : null,
    stats,
  });
  const serverAppVersion = extractServerAppVersion({
    live: liveRes.ok ? liveRes.data : null,
    lobbies: lobbiesRes.ok ? lobbiesRes.data : null,
    stats,
  });

  const takenCount = lobbies.length + live.length;
  const pool = computeLobbyPool(takenCount, DEFAULT_BASE_SIZE || 25, DEFAULT_STEP_SIZE || 10);

  if (online && discordClientIdDiscovery) {
    discordClientIdDiscovery.discover().catch(() => {});
  }

  return {
    online,
    serverUrl: baseUrl,
    devMode: IS_DEV_SERVER,
    lobbies,
    live,
    stats,
    serverProtocol,
    serverAppVersion,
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
  const params = new URLSearchParams();
  params.set('limit', String(limit));
  if (options && typeof options === 'object') {
    if (options.who === 'people' || options.who === 'computers') params.set('who', options.who);
    if (options.mode === 'highest-score' || options.mode === '187') params.set('mode', options.mode);
    if (options.format === '1v1' || options.format === 'team' || options.format === 'ffa') params.set('format', options.format);
    if (options.result === 'decided' || options.result === 'draw' || options.result === 'cut') params.set('result', options.result);
    if (['old', 'score', 'kills', 'hatched', 'long', 'short', 'plays', 'likes'].includes(options.sort)) {
      params.set('sort', options.sort);
    }
    if (typeof options.q === 'string') {
      const cleanQ = options.q.replace(/[^\x20-\x7e]/g, '').replace(/\s+/g, ' ').trim().slice(0, 40);
      if (cleanQ) params.set('q', cleanQ);
    }
  }

  const historyRes = await fetchJsonWithTimeout(`${baseUrl}/history?${params.toString()}`, 6000);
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

function restoreMainWindow(wakeReason) {
  hiddenForGame = false;
  if (!mainWindow || mainWindow.isDestroyed()) {
    if (app.isReady() && !isQuitting) {
      createWindow();
    }
    return;
  }
  if (mainWindow.isMinimized()) mainWindow.restore();
  mainWindow.show();
  if (process.platform === 'win32') {
    mainWindow.setAlwaysOnTop(true);
    mainWindow.setAlwaysOnTop(false);
  }
  mainWindow.focus();
  notifyRendererWake(wakeReason || 'restore');
}

function destroySystemTray() {
  if (!tray) return;
  try {
    if (typeof tray.isDestroyed !== 'function' || !tray.isDestroyed()) {
      tray.destroy();
    }
  } catch (_err) {}
  tray = null;
}

function ensureSystemTray() {
  if (tray && (typeof tray.isDestroyed !== 'function' || !tray.isDestroyed())) {
    return tray;
  }
  try {
    const icon = createTrayIcon();
    tray = new Tray(icon);
    tray.setToolTip('Ants & Uncles');
    const contextMenu = Menu.buildFromTemplate([
      { label: 'Ants & Uncles', enabled: false },
      {
        label: 'Open Ants & Uncles',
        click: () => {
          restoreMainWindow('tray');
        },
      },
      { type: 'separator' },
      {
        label: 'Quit Ants & Uncles',
        click: () => {
          quitApplication();
        },
      },
    ]);
    tray.setContextMenu(contextMenu);
    tray.on('click', () => {
      if (process.platform !== 'darwin') {
        restoreMainWindow('tray');
      }
    });
    tray.on('double-click', () => {
      restoreMainWindow('tray');
    });
  } catch (_err) {
    tray = null;
  }
  return tray;
}

function hideMainWindowToTray() {
  ensureSystemTray();
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.hide();
  }
}

function closeChildWindows() {
  if (authWindow && !authWindow.isDestroyed()) {
    try { authWindow.close(); } catch (_err) {}
  }
  if (adminWindow && !adminWindow.isDestroyed()) {
    try { adminWindow.close(); } catch (_err) {}
  }
}

function quitApplication() {
  isQuitting = true;
  hiddenForGame = false;
  destroyDiscordRpc();
  destroySystemTray();
  closeChildWindows();
  app.quit();
}

function ensureDiscordRpc() {
  if (discordRpc) return discordRpc;
  const envClientId = !IS_PACKAGED && isValidClientId(process.env.ANTS_DISCORD_CLIENT_ID)
    ? process.env.ANTS_DISCORD_CLIENT_ID.trim()
    : '';
  const rpc = createDiscordRpcClient({
    clientId: envClientId,
    pid: process.pid,
    serverUrl: getActiveServerUrl(),
    onActivityJoin: (roomCode) => {
      if (roomCode) {
        dispatchDeepLinkRoom(roomCode);
      }
    },
  });
  discordRpc = rpc;
  discordPresence = createPresenceController(rpc, { selfPid: process.pid });
  discordClientIdDiscovery = createClientIdDiscovery({
    fetchClientId: () => requestHubDiscordClientId(getActiveServerUrl()),
    hasClientId: () => Boolean(rpc.getClientId()),
    onClientId: (clientId) => rpc.setClientId(clientId),
  });
  if (envClientId) {
    rpc.start();
  }
  return rpc;
}

function destroyDiscordRpc() {
  const rpc = discordRpc;
  discordRpc = null;
  discordPresence = null;
  discordClientIdDiscovery = null;
  if (!rpc) return;
  try {
    rpc.destroy();
  } catch (_err) {}
}

// The application's public Discord client id, as the hub says it in /hub/me: '' when the hub has none, an error when the hub cannot be asked.
async function requestHubDiscordClientId(baseUrl) {
  const targetOrigin = new URL(baseUrl).origin;
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  try {
    const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
    const response = await fetch(`${baseUrl}/hub/me`, {
      method: 'GET',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Accept: 'application/json',
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        ...(cookieHeader ? { Cookie: cookieHeader } : {}),
      },
      signal: controller.signal,
    });
    if (!response.ok) throw new Error(`hub answered ${response.status}`);
    const data = await response.json();
    const clientId = data && typeof data.discord_client_id === 'string' ? data.discord_client_id.trim() : '';
    return isValidClientId(clientId) ? clientId : '';
  } finally {
    clearTimeout(timer);
  }
}

function sanitizeDeepLinkRoom(raw) {
  return sanitizeDeepLinkRoomStrict(raw);
}

function parseDeepLinkUrl(rawUrl) {
  return parseDeepLinkUrlSafe(rawUrl);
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
  lastExternalDeepLink = { room: cleanRoom, at: Date.now() };
  if (mainWindow && !mainWindow.isDestroyed() && !mainWindow.webContents.isLoadingMainFrame()) {
    mainWindow.webContents.send('deeplink:join', { room: cleanRoom });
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
      res.setHeader('Access-Control-Allow-Methods', 'GET, POST, OPTIONS');
      res.setHeader('Access-Control-Allow-Headers', 'Content-Type, Accept');
      if (req.headers['access-control-request-private-network'] === 'true') {
        res.setHeader('Access-Control-Allow-Private-Network', 'true');
      }
    }
  };

  const replyJson = (req, res, statusCode, payload) => {
    if (res.writableEnded || res.destroyed) return;
    applyCors(req, res);
    const body = JSON.stringify(payload);
    res.writeHead(statusCode, {
      'Content-Type': 'application/json; charset=utf-8',
      'Cache-Control': 'no-store',
      'X-Content-Type-Options': 'nosniff',
      'Content-Length': Buffer.byteLength(body),
    });
    res.end(body);
  };

  const server = http.createServer((req, res) => {
    if (!validateCompanionHost(req.headers.host, COMPANION_PORT)) {
      replyJson(req, res, 403, { ok: false, error: 'Forbidden host' });
      return;
    }

    const origin = typeof req.headers.origin === 'string' ? req.headers.origin.trim() : '';

    if (req.method === 'OPTIONS') {
      if (!isCompanionOriginAllowed(origin)) {
        replyJson(req, res, 403, { ok: false, error: 'Forbidden origin' });
        return;
      }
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
      if (!isCompanionOriginAllowed(origin)) {
        replyJson(req, res, 403, { ok: false, error: 'Forbidden origin' });
        return;
      }
      replyJson(req, res, 200, {
        ok: true,
        app: 'ants-and-uncles',
        version: app.getVersion(),
        platform: process.platform,
      });
      return;
    }

    if (pathname === '/open') {
      if (!isCompanionOriginAllowed(origin)) {
        replyJson(req, res, 403, { ok: false, error: 'Forbidden origin' });
        return;
      }
      if (req.method !== 'POST') {
        res.setHeader('Allow', 'POST, OPTIONS');
        replyJson(req, res, 405, { ok: false, error: 'Method not allowed' });
        return;
      }
      const ctype = String(req.headers['content-type'] || '').split(';')[0].trim().toLowerCase();
      if (ctype !== 'application/json') {
        replyJson(req, res, 415, { ok: false, error: 'Content-Type must be application/json' });
        return;
      }

      const queryRoom = sanitizeDeepLinkRoom(parsedUrl.searchParams.get('room') || '');
      const chunks = [];
      let total = 0;
      let aborted = false;

      req.on('data', (chunk) => {
        if (aborted) return;
        total += chunk.length;
        if (total > COMPANION_MAX_BODY_BYTES) {
          aborted = true;
          replyJson(req, res, 413, { ok: false, error: 'Payload too large' });
          req.destroy();
          return;
        }
        chunks.push(chunk);
      });
      req.on('end', () => {
        if (aborted) return;
        let bodyRoom = '';
        try {
          const raw = Buffer.concat(chunks).toString('utf8').trim();
          if (raw) {
            const data = JSON.parse(raw);
            if (data && typeof data.room === 'string') {
              bodyRoom = sanitizeDeepLinkRoom(data.room);
            }
          }
        } catch (_err) {
          replyJson(req, res, 400, { ok: false, error: 'Invalid JSON body' });
          return;
        }
        const room = bodyRoom || queryRoom;
        if (room) dispatchDeepLinkRoom(room);
        else restoreMainWindow();
        replyJson(req, res, 200, { ok: true, focused: true, room });
      });
      req.on('error', () => {
        aborted = true;
        if (!res.writableEnded && !res.destroyed) {
          try { res.destroy(); } catch (_err) {}
        }
      });
      return;
    }

    replyJson(req, res, 404, { ok: false, error: 'Not found' });
  });

  server.requestTimeout = 5000;
  server.headersTimeout = 3000;
  server.keepAliveTimeout = 2000;
  server.maxConnections = 16;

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

async function fetchBinaryBytes(url, timeoutMs, maxBytes, extraHeaders) {
  const limit = typeof maxBytes === 'number' && maxBytes > 0 ? maxBytes : MAX_REPLAY_BYTES;
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), timeoutMs || 8000);
  try {
    const fetchOpts = {
      method: 'GET',
      cache: 'no-store',
      redirect: 'error',
      signal: controller.signal,
    };
    if (extraHeaders && typeof extraHeaders === 'object') {
      fetchOpts.headers = extraHeaders;
    }
    const res = await fetch(url, fetchOpts);
    if (!res.ok) {
      return { ok: false, status: res.status, buffer: null, error: `HTTP ${res.status}` };
    }
    const clRaw = res.headers && typeof res.headers.get === 'function' ? res.headers.get('content-length') || '' : '';
    const announced = parseInt(clRaw, 10);
    if (Number.isFinite(announced) && announced > limit) {
      return { ok: false, status: res.status, buffer: null, error: `Payload exceeds maximum size (${limit} bytes)` };
    }
    if (res.body && typeof res.body.getReader === 'function') {
      const reader = res.body.getReader();
      const chunks = [];
      let total = 0;
      while (true) {
        const { done, value } = await reader.read();
        if (done) break;
        if (!value || value.byteLength === 0) continue;
        total += value.byteLength;
        if (total > limit) {
          try { await reader.cancel(); } catch (_err) {}
          return { ok: false, status: res.status, buffer: null, error: `Payload exceeds maximum size (${limit} bytes)` };
        }
        chunks.push(Buffer.from(value.buffer, value.byteOffset, value.byteLength));
      }
      return { ok: true, status: res.status, buffer: Buffer.concat(chunks, total), error: '' };
    }
    const arr = await res.arrayBuffer();
    if (arr.byteLength > limit) {
      return { ok: false, status: res.status, buffer: null, error: `Payload exceeds maximum size (${limit} bytes)` };
    }
    return { ok: true, status: res.status, buffer: Buffer.from(arr), error: '' };
  } catch (err) {
    return { ok: false, status: 0, buffer: null, error: err && err.message ? err.message : String(err) };
  } finally {
    clearTimeout(timer);
  }
}

function writeFileAtomic(targetPath, buffer) {
  const partPath = `${targetPath}.${crypto.randomBytes(4).toString('hex')}.part`;
  try {
    fs.writeFileSync(partPath, buffer, { mode: 0o600 });
    fs.renameSync(partPath, targetPath);
  } catch (err) {
    try {
      if (fs.existsSync(partPath)) fs.unlinkSync(partPath);
    } catch (_cleanupErr) {}
    throw err;
  }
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
    return { ok: false, alreadyRunning: true, error: 'A game instance is already running.' };
  }

  const settings = loadSettings();
  const binaryPath = findGameBinary(IS_PACKAGED ? '' : settings.gameBinaryPath);
  if (!binaryPath) {
    return {
      ok: false,
      error: 'Game executable not found.',
    };
  }

  const opts = options && typeof options === 'object' ? { ...options } : {};
  // Never accept raw local replay paths or renderer-supplied hub namePass over IPC.
  delete opts.replay;
  delete opts.replayLive;
  delete opts.namePass;

  const isTutorialLaunch = opts.tutorial === true;
  if (isTutorialLaunch) {
    delete opts.joinUrl;
    delete opts.server;
    delete opts.room;
    delete opts.liveId;
    delete opts.replayFile;
    delete opts.map;
    delete opts.roomMap;
    delete opts.prefetchMap;
    delete opts.bots;
    delete opts.fillBots;
    delete opts.teams;
    delete opts.roomTeams;
    delete opts.teamColors;
    delete opts.mapServer;
    delete opts.mapCache;
    delete opts.fromDeepLink;
  }

  const baseUrl = getActiveServerUrl();
  if (IS_PACKAGED) {
    if (
      (typeof opts.joinUrl === 'string' && isLoopbackUrl(opts.joinUrl)) ||
      (typeof opts.server === 'string' && isLoopbackUrl(opts.server)) ||
      (typeof opts.mapServer === 'string' && isLoopbackUrl(opts.mapServer))
    ) {
      return { ok: false, error: 'Local server connections are disabled in packaged builds.' };
    }
    if (
      (typeof opts.joinUrl === 'string' && opts.joinUrl.trim() && !isPinnedOriginUrl(opts.joinUrl, baseUrl, { allowWs: true })) ||
      (typeof opts.server === 'string' && opts.server.trim() && !isPinnedOriginUrl(opts.server, baseUrl, { allowWs: true })) ||
      (typeof opts.mapServer === 'string' && opts.mapServer.trim() && !isPinnedOriginUrl(opts.mapServer, baseUrl, { allowWs: false }))
    ) {
      return { ok: false, error: 'Only official server connections are permitted in packaged builds.' };
    }
    opts.allowLoopback = false;
  }

  const cleanRoomForConfirm = typeof opts.room === 'string' ? sanitizeDeepLinkRoom(opts.room) : '';
  const isRecentExternalDeepLink =
    Boolean(lastExternalDeepLink.room) &&
    cleanRoomForConfirm === lastExternalDeepLink.room &&
    Date.now() - lastExternalDeepLink.at < 15000;
  if (opts.fromDeepLink === true || isRecentExternalDeepLink) {
    lastExternalDeepLink = { room: '', at: 0 };
    const confirmTarget = cleanRoomForConfirm ? `room "${cleanRoomForConfirm}"` : 'this match';
    const choice = await dialog.showMessageBox(mainWindow && !mainWindow.isDestroyed() ? mainWindow : undefined, {
      type: 'question',
      buttons: ['Launch Game', 'Cancel'],
      defaultId: 1,
      cancelId: 1,
      noLink: true,
      title: 'Confirm Game Launch',
      message: `Launch Ants & Uncles to join ${confirmTarget}?`,
      detail: 'An external link or browser request asked to launch the native game.',
    });
    if (!choice || choice.response !== 0) {
      return { ok: false, canceled: true, error: 'Launch canceled by user.' };
    }
  } else if (opts.userInitiated === true) {
    lastExternalDeepLink = { room: '', at: 0 };
  }

  const splashLaunchKind = isTutorialLaunch
    ? 'tutorial'
    : typeof opts.liveId === 'string' && opts.liveId.trim()
    ? 'spectate'
    : typeof opts.replayFile === 'string' && opts.replayFile.trim()
    ? 'replay'
    : (typeof opts.joinUrl === 'string' && opts.joinUrl.trim().length > 0) ||
      (typeof opts.server === 'string' &&
        opts.server.trim().length > 0 &&
        typeof opts.room === 'string' &&
        opts.room.trim().length > 0)
    ? 'online'
    : 'local';
  const splashInitialMap = isTutorialLaunch
    ? 'Interactive Tutorial'
    : (typeof opts.prefetchMap === 'string' && opts.prefetchMap.trim()) ||
      (typeof opts.roomMap === 'string' && opts.roomMap.trim()) ||
      (typeof opts.spectateMap === 'string' && opts.spectateMap.trim()) ||
      (typeof opts.replayMap === 'string' && opts.replayMap.trim()) ||
      (typeof opts.map === 'string' && opts.map.trim()) ||
      '';
  const splashDisplayIndex = Number.isInteger(opts.displayIndex)
    ? opts.displayIndex
    : Number.isInteger(settings.displayIndex)
    ? settings.displayIndex
    : 0;
  const formattedInitialMap = formatLaunchMapName(splashInitialMap, splashLaunchKind);
  const initialSplashStatus = formatLaunchStatus(formattedInitialMap, splashLaunchKind);

  const splashCtrl = getLaunchSplash();
  splashCtrl.show({
    mapName: splashInitialMap,
    launchKind: splashLaunchKind,
    status: initialSplashStatus,
    progress: 15,
    displayIndex: splashDisplayIndex,
  });
  sendGameStatus({
    state: 'launching',
    launchKind: splashLaunchKind,
    mapName: splashInitialMap,
    status: initialSplashStatus,
  });

  const failPreSpawn = (result) => {
    splashCtrl.hide('error');
    sendGameStatus({
      state: 'launch-aborted',
      error: result && typeof result.error === 'string' ? result.error : '',
    });
    return result;
  };

  const mapsCacheDir = getMapsCacheDir();
  let tempReplayPath = '';
  let stagedReplayBuffer = null;
  let liveStreamUrl = '';
  let liveLastBytes = 0;

  if (typeof opts.liveId === 'string' && opts.liveId.trim()) {
    const cleanLiveId = opts.liveId.trim();
    const shardLiveMatch = SHARD_LIVE_ID_RE.exec(cleanLiveId);
    const plainLiveValid = /^[A-Za-z0-9._-]{1,80}$/.test(cleanLiveId) && !cleanLiveId.includes('..');
    if (!shardLiveMatch && !plainLiveValid) {
      return failPreSpawn({ ok: false, error: 'Invalid live match ID.' });
    }
    splashCtrl.update({ status: 'Connecting to live match...', progress: 30 });
    liveStreamUrl = shardLiveMatch
      ? `${baseUrl}/hub/shards/live/${encodeURIComponent(shardLiveMatch[1])}/${encodeURIComponent(shardLiveMatch[2])}`
      : `${baseUrl}/live/${encodeURIComponent(cleanLiveId)}`;
    const initial = await fetchBinaryBytes(liveStreamUrl, 5000);
    if (!initial.ok || !initial.buffer || initial.buffer.length === 0) {
      return failPreSpawn({
        ok: false,
        error: initial.status
          ? `Live match stream unavailable (HTTP ${initial.status})`
          : `Live match stream unavailable (${initial.error || 'network error'})`,
      });
    }
    tempReplayPath = stageTempReplayPath('ants-live', cleanLiveId.replace('/', '_'));
    try {
      writeFileAtomic(tempReplayPath, initial.buffer);
      stagedReplayBuffer = initial.buffer;
      liveLastBytes = initial.buffer.length;
    } catch (err) {
      cleanupTempReplayFiles(tempReplayPath);
      return failPreSpawn({ ok: false, error: `Failed to stage live stream: ${err && err.message ? err.message : String(err)}` });
    }
    opts.replay = tempReplayPath;
    opts.replayLive = true;
    delete opts.joinUrl;
    delete opts.server;
    delete opts.room;
  } else if (typeof opts.replayFile === 'string' && opts.replayFile.trim()) {
    const rawFile = opts.replayFile.trim();
    if (!/^[A-Za-z0-9._-]{1,120}$/.test(rawFile) || rawFile.includes('..') || rawFile.startsWith('.')) {
      return failPreSpawn({ ok: false, error: 'Invalid replay filename.' });
    }
    splashCtrl.update({ status: 'Downloading replay...', progress: 30 });
    const fileName = /\.antsrep$/i.test(rawFile) ? rawFile : `${rawFile}.antsrep`;
    const downloadUrl = `${baseUrl}/replays/${encodeURIComponent(fileName)}`;
    const downloaded = await fetchBinaryBytes(downloadUrl, 12000);
    if (!downloaded.ok || !downloaded.buffer || downloaded.buffer.length === 0) {
      return failPreSpawn({
        ok: false,
        error: downloaded.status
          ? `Replay file unavailable on server (HTTP ${downloaded.status})`
          : `Could not download replay (${downloaded.error || 'network error'})`,
      });
    }
    tempReplayPath = stageTempReplayPath('ants-replay', fileName);
    try {
      writeFileAtomic(tempReplayPath, downloaded.buffer);
      stagedReplayBuffer = downloaded.buffer;
    } catch (err) {
      cleanupTempReplayFiles(tempReplayPath);
      return failPreSpawn({ ok: false, error: `Failed to save replay file: ${err && err.message ? err.message : String(err)}` });
    }
    opts.replay = tempReplayPath;
    delete opts.replayLive;
    delete opts.joinUrl;
    delete opts.server;
    delete opts.room;
  }

  // Always pass map server & persistent cache dir to native ants on non-tutorial launch modes.
  if (!isTutorialLaunch) {
    opts.mapServer = baseUrl;
    opts.mapCache = mapsCacheDir;
  }

  // Pre-fetch community/server maps into maps-cache before spawning native ants.
  const isReplayLaunch = !isTutorialLaunch && Boolean(tempReplayPath && opts.replay === tempReplayPath);
  const isOnlineLaunch =
    !isTutorialLaunch &&
    !isReplayLaunch &&
    ((typeof opts.joinUrl === 'string' && opts.joinUrl.trim().length > 0) ||
      (typeof opts.server === 'string' &&
        opts.server.trim().length > 0 &&
        typeof opts.room === 'string' &&
        opts.room.trim().length > 0));

  if (isTutorialLaunch) {
    // Offline interactive tutorial uses bundled assets/tutorial/TUTORIAL.LVL and zero server connections.
  } else if (isReplayLaunch) {
    const replayInfo = extractReplayMapInfo(stagedReplayBuffer || tempReplayPath);
    if (replayInfo && replayInfo.name) {
      splashCtrl.update({ mapName: replayInfo.name, status: 'Preparing map...', progress: 50 });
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
        splashCtrl.update({ mapName: roomMapBase, status: 'Preparing map...', progress: 50 });
        const expectedHash = unifiedCatalog.findCatalogHash(roomMapBase);
        await ensureMapAvailable(roomMapBase, baseUrl, expectedHash ? { expectedHash } : undefined);
        if (expectedHash) {
          ensureThumbCached(roomMapBase, expectedHash, baseUrl, { cacheDir: mapsCacheDir, size: THUMB_SIZE }).catch(() => {});
        }
      }
    }
  } else if (typeof opts.map === 'string' && opts.map.trim()) {
    const rawMap = opts.map.trim();
    if (!validMapName(rawMap)) {
      return failPreSpawn({ ok: false, error: `Invalid map name "${rawMap}".` });
    }
    splashCtrl.update({ mapName: rawMap, status: 'Preparing map...', progress: 50 });
    const expectedHash = unifiedCatalog.findCatalogHash(rawMap);
    const ensured = await ensureMapAvailable(rawMap, baseUrl, expectedHash ? { expectedHash } : undefined);
    if (ensured.ok && ensured.path) {
      opts.map = ensured.path;
      const thumbHash = normalizeHash16(ensured.hash) || expectedHash;
      if (thumbHash) {
        ensureThumbCached(rawMap, thumbHash, baseUrl, { cacheDir: mapsCacheDir, size: THUMB_SIZE }).catch(() => {});
      }
    } else {
      return failPreSpawn({
        ok: false,
        error: ensured.error || `Map "${rawMap}" is not available on this computer or the server.`,
      });
    }
  }

  const effectiveJoinTarget =
    typeof opts.joinUrl === 'string' && opts.joinUrl.trim()
      ? opts.joinUrl.trim()
      : typeof opts.server === 'string' && opts.server.trim()
      ? opts.server.trim()
      : '';
  if (isOnlineLaunch && isSameOriginAsBase(effectiveJoinTarget, baseUrl)) {
    splashCtrl.update({ status: 'Connecting...', progress: 68 });
    const playIdentity = await fetchHubPlayIdentity(baseUrl);
    if (playIdentity) {
      if (playIdentity.name) {
        opts.name = playIdentity.name;
      }
      if (playIdentity.pass) {
        opts.namePass = playIdentity.pass;
      }
    }
  }

  if (!isTutorialLaunch && IS_DEV_SERVER && !isReplayLaunch && !isOnlineLaunch && !opts.server) {
    opts.server = baseUrl;
  }

  const args = buildGameArgs(opts, settings, {
    allowLoopback: SERVER_POLICY.allowLoopback,
    pinnedOrigin: SERVER_POLICY.pinnedOrigin,
  });
  const safeArgs = redactSensitiveArgs(args);
  const autoMinimize =
    typeof opts.autoMinimize === 'boolean'
      ? opts.autoMinimize
      : settings.autoMinimizeOnLaunch !== false;

  const launchKind = isTutorialLaunch ? 'tutorial' : isReplayLaunch ? 'replay' : isOnlineLaunch ? 'online' : 'local';
  const launchRoom = isOnlineLaunch && typeof opts.room === 'string' ? opts.room.trim() : '';
  const iniPathForSync = getGameSettingsIniPath();
  let iniRawBeforeGame = null;
  let iniMapBeforeGame = new Map();
  try {
    if (settings.hideTutorialBanner) {
      const existingRaw = fs.existsSync(iniPathForSync) ? fs.readFileSync(iniPathForSync, 'utf8') : '';
      const existingMap = parseIniText(existingRaw);
      if (!existingMap.has('hide_tutorial_banner')) {
        saveGameSettingsIni(iniPathForSync, { hideTutorialBanner: true });
      }
    }
    if (fs.existsSync(iniPathForSync)) {
      iniRawBeforeGame = fs.readFileSync(iniPathForSync, 'utf8');
      iniMapBeforeGame = parseIniText(iniRawBeforeGame);
    }
  } catch (_err) {}

  // Let the splash BrowserWindow complete its initial Chromium paint (`ready-to-show` -> `showInactive`)
  // before spawning native ants and auto-minimizing mainWindow so players always see the painted card (#479).
  await splashCtrl.waitForFirstPaint();

  let child;
  let stderrChunks = '';
  let stderrLineBuf = '';
  let exitAction = '';
  const parseExitActionLine = (rawLine) => {
    const line = String(rawLine || '').trim();
    const match = /^\[ANTS_EXIT_ACTION\]\s+(back_to_lobby|back_to_hub)\s*$/i.exec(line);
    if (match) {
      exitAction = match[1].toLowerCase();
      return true;
    }
    return false;
  };
  try {
    const launchCwd = IS_PACKAGED ? app.getPath('userData') : REPO_ROOT;
    child = spawn(binaryPath, args, {
      cwd: launchCwd,
      env: {
        ...process.env,
        ANTS_EXTERNAL_LOBBY: isReplayLaunch ? '0' : '1',
      },
      detached: false,
      stdio: ['ignore', 'ignore', 'pipe'],
      windowsHide: false,
    });
    if (child.stderr) {
      child.stderr.on('data', (chunk) => {
        const text = String(chunk);
        stderrLineBuf += text;
        const parts = stderrLineBuf.split(/\r?\n/);
        stderrLineBuf = parts.pop() || '';
        for (const part of parts) {
          if (isGameReadyLine(part)) {
            splashCtrl.markReady();
          } else {
            parseExitActionLine(part);
          }
        }
        if (stderrChunks.length < 4096) {
          stderrChunks += text;
        }
      });
    }
  } catch (err) {
    cleanupTempReplayFiles(tempReplayPath);
    splashCtrl.hide('error');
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
  if (isOnlineLaunch) activeOnlineChild = child;
  const gamePresence = isTutorialLaunch
    ? { mode: 'tutorial' }
    : opts.replayLive && typeof opts.liveId === 'string' && opts.liveId.trim()
    ? {
        mode: 'spectate',
        liveId: opts.liveId.trim(),
        map: typeof opts.spectateMap === 'string' ? opts.spectateMap : '',
      }
    : isReplayLaunch
    ? {
        mode: 'replay',
        map: typeof opts.replayMap === 'string' ? opts.replayMap : '',
      }
    : {
        mode: 'match',
        map:
          (typeof opts.prefetchMap === 'string' && opts.prefetchMap) ||
          (typeof opts.roomMap === 'string' && opts.roomMap) ||
          (typeof opts.map === 'string' && opts.map) ||
          '',
        roomCode: launchRoom,
        gameMode: typeof opts.gameMode === 'string' ? opts.gameMode : 'highest-score',
        alone: opts.alone === true,
        online: isOnlineLaunch,
      };
  if (discordPresence) {
    discordPresence.gameStarted(child.pid, gamePresence);
  }
  sendGameStatus({
    state: 'running',
    pid: child.pid,
    binaryPath,
    args: safeArgs,
    launchKind: opts.replayLive ? 'spectate' : launchKind,
  });
  const activeSplashMap = splashCtrl.getState().mapName || formattedInitialMap;
  splashCtrl.update({
    status: isOnlineLaunch ? `Starting ${activeSplashMap} — connecting...` : `Starting ${activeSplashMap}...`,
    progress: 84,
  });
  splashCtrl.scheduleReadyFallback();

  if (autoMinimize && mainWindow && !mainWindow.isDestroyed()) {
    hiddenForGame = true;
    if (typeof mainWindow.isVisible !== 'function' || mainWindow.isVisible()) {
      mainWindow.minimize();
    }
  }

  child.on('error', (err) => {
    stopTempReplay(true);
    if (activeOnlineChild === child) activeOnlineChild = null;
    activeGameChild = null;
    splashCtrl.hide('error');
    if (discordPresence) {
      discordPresence.gameEnded();
    }
    restoreMainWindow('game-error');
    sendGameStatus({
      state: 'error',
      error: err && err.message ? err.message : String(err),
    });
  });

  let exitFinalized = false;
  let exitDrainTimer = null;
  const finalizeChildExit = (code, signal) => {
    if (exitFinalized) return;
    exitFinalized = true;
    if (exitDrainTimer) {
      clearTimeout(exitDrainTimer);
      exitDrainTimer = null;
    }
    stopTempReplay(true);
    if (activeOnlineChild === child) activeOnlineChild = null;
    activeGameChild = null;
    splashCtrl.hide('exit');
    if (discordPresence) {
      discordPresence.gameEnded();
    }
    if (child && child.stderr && typeof child.stderr.read === 'function') {
      try {
        const rest = child.stderr.read();
        if (rest) {
          const text = String(rest);
          stderrLineBuf += text;
          const parts = stderrLineBuf.split(/\r?\n/);
          stderrLineBuf = parts.pop() || '';
          for (const part of parts) parseExitActionLine(part);
        }
      } catch (_err) {}
    }
    if (stderrLineBuf) {
      parseExitActionLine(stderrLineBuf);
      stderrLineBuf = '';
    }
    try {
      const iniRawAfterGame = fs.existsSync(iniPathForSync) ? fs.readFileSync(iniPathForSync, 'utf8') : null;
      if (iniRawAfterGame !== iniRawBeforeGame) {
        const ini = loadGameSettingsIni(iniPathForSync);
        const iniMapAfterGame = parseIniText(iniRawAfterGame || '');
        let stored = {};
        const settingsPath = getSettingsPath();
        try {
          if (fs.existsSync(settingsPath)) {
            const parsed = JSON.parse(fs.readFileSync(settingsPath, 'utf8'));
            if (parsed && typeof parsed === 'object') stored = parsed;
          }
        } catch (_err) {}
        const beforeHideRaw = iniMapBeforeGame.has('hide_tutorial_banner') ? iniMapBeforeGame.get('hide_tutorial_banner') : null;
        const afterHideRaw = iniMapAfterGame.has('hide_tutorial_banner') ? iniMapAfterGame.get('hide_tutorial_banner') : null;
        const nextHideTutorialBanner =
          afterHideRaw !== beforeHideRaw
            ? Boolean(ini.hideTutorialBanner)
            : Boolean(stored.hideTutorialBanner);
        const synced = sanitizeSettingsPatch({
          ...DEFAULT_SETTINGS,
          ...stored,
          displayMode: ini.displayMode,
          displayIndex: ini.monitor,
          resolution: ini.resolution,
          graphicsQuality: normalizeGraphicsQuality(ini.graphicsQuality, DEFAULT_SETTINGS.graphicsQuality),
          shadows: ini.shadows !== false,
          fpsLimit: normalizeFpsLimit(ini.fpsLimit, DEFAULT_SETTINGS.fpsLimit),
          zoomEnabled: ini.zoomEnabled !== false,
          showFps: Boolean(ini.showFps),
          showPing: Boolean(ini.showPing),
          hideTutorialBanner: nextHideTutorialBanner,
        });
        if (!IS_PACKAGED && typeof stored.gameBinaryPath === 'string' && stored.gameBinaryPath) {
          synced.gameBinaryPath = stored.gameBinaryPath;
        }
        writeFileAtomic(settingsPath, `${JSON.stringify(synced, null, 2)}\n`);
      }
    } catch (_err) {
      // Non-fatal if settings sync fails on exit.
    }
    restoreMainWindow('game-exit');
    if (isOnlineLaunch && launchRoom) {
      try {
        const rejoinPath = rejoinFilePathForSettings(iniPathForSync);
        const stillLocal = readRejoinFile(rejoinPath).some((e) => e.room === launchRoom);
        if (!stillLocal) {
          clearHubActiveMatch({ room: launchRoom }).catch(() => {});
        }
      } catch (_err) {}
    }
    const exitCode = code === null ? 0 : code;
    let errorDetail = '';
    if (exitCode !== 0 && stderrChunks.trim()) {
      const lines = stderrChunks
        .split(/\r?\n/)
        .map((line) => line.trim())
        .filter(
          (line) =>
            line &&
            !/^Failed to initialize Ants Application$/i.test(line) &&
            !/^\[ANTS_EXIT_ACTION\]\s+/i.test(line) &&
            !/^\[ANTS_WINDOW_READY\]\s*$/i.test(line),
        );
      errorDetail = lines.length > 0 ? lines[0] : stderrChunks.trim().slice(0, 240);
    }
    sendGameStatus({
      state: 'exited',
      code: exitCode,
      signal: signal || null,
      error: errorDetail,
      exitAction,
      launchKind,
      room: launchRoom,
    });
  };

  child.on('close', (code, signal) => {
    finalizeChildExit(code, signal);
  });

  child.on('exit', (code, signal) => {
    activeGameChild = null;
    if (
      !exitAction &&
      child.stderr &&
      typeof child.stderr.readableEnded === 'boolean' &&
      !child.stderr.readableEnded
    ) {
      exitDrainTimer = setTimeout(() => finalizeChildExit(code, signal), 120);
      if (exitDrainTimer && typeof exitDrainTimer.unref === 'function') exitDrainTimer.unref();
      return;
    }
    finalizeChildExit(code, signal);
  });

  return { ok: true, pid: child.pid, binaryPath, args: safeArgs };
}

// Standard physical display resolutions used to correct fractional Windows/Linux DPI rounding
// (e.g. 2560x1600 at 150% reports 1707x1067 DIPs -> 1707*1.5 = 2561, 1067*1.5 = 1601).
const KNOWN_PHYSICAL_RESOLUTIONS = [
  [1280, 720], [1280, 800], [1366, 768], [1440, 900],
  [1600, 900], [1600, 1000], [1680, 1050],
  [1920, 1080], [1920, 1200], [2048, 1280], [2256, 1504],
  [2560, 1080], [2560, 1440], [2560, 1600],
  [2880, 1620], [2880, 1800], [3000, 2000], [3072, 1920],
  [3200, 1800], [3200, 2000], [3440, 1440],
  [3840, 1600], [3840, 2160], [3840, 2400],
  [5120, 1440], [5120, 2160], [5120, 2880], [6016, 3384],
];

function resolveNativeDisplayResolution(rawW, rawH, scaleFactor, platform) {
  const sf =
    typeof scaleFactor === 'number' && Number.isFinite(scaleFactor) && scaleFactor > 0
      ? scaleFactor
      : 1;
  // Match SDL2 SDL_GetDesktopDisplayMode() on each platform:
  // macOS reports logical display points; Windows/Linux report physical pixel modes.
  if (platform === 'darwin') {
    return { width: Math.round(rawW), height: Math.round(rawH) };
  }
  const exactW = rawW * sf;
  const exactH = rawH * sf;
  let width = Math.round(exactW);
  let height = Math.round(exactH);
  if (Math.abs(sf - 1) > 1e-6) {
    let best = null;
    let bestDist = Infinity;
    for (const [kw, kh] of KNOWN_PHYSICAL_RESOLUTIONS) {
      for (const [candW, candH] of [[kw, kh], [kh, kw]]) {
        const dw = Math.abs(width - candW);
        const dh = Math.abs(height - candH);
        if (dw <= 2 && dh <= 2) {
          const dist = dw + dh;
          if (dist < bestDist) {
            bestDist = dist;
            best = { width: candW, height: candH };
          }
        }
      }
    }
    if (best) return best;
    if (Math.abs(sf - Math.round(sf)) > 1e-6) {
      if (width % 2 !== 0) width = Math.round(exactW / 2) * 2;
      if (height % 2 !== 0) height = Math.round(exactH / 2) * 2;
    }
  }
  return { width, height };
}

let cachedBuildInfo = null;
function getBuildInfo() {
  if (cachedBuildInfo) return cachedBuildInfo;
  try {
    const metaPath = path.join(__dirname, 'build_info.json');
    if (fs.existsSync(metaPath)) {
      const parsed = JSON.parse(fs.readFileSync(metaPath, 'utf8'));
      const norm = normalizeBuildInfo(parsed);
      if (norm.buildNumber || norm.buildId || norm.buildDate) {
        cachedBuildInfo = norm;
        return cachedBuildInfo;
      }
    }
  } catch (_err) {}

  let gitNumber = '';
  let gitId = '';
  if (!IS_PACKAGED) {
    try {
      const c = spawnSync('git', ['rev-list', '--count', 'HEAD'], { cwd: REPO_ROOT, encoding: 'utf8', timeout: 2500 });
      if (c && c.status === 0 && c.stdout) gitNumber = c.stdout.trim();
    } catch (_err) {}
    try {
      const s = spawnSync('git', ['rev-parse', '--short', 'HEAD'], { cwd: REPO_ROOT, encoding: 'utf8', timeout: 2500 });
      if (s && s.status === 0 && s.stdout) gitId = s.stdout.trim();
    } catch (_err) {}
  }

  cachedBuildInfo = normalizeBuildInfo({
    buildNumber: process.env.ANTS_BUILD_NUMBER || process.env.GITHUB_RUN_NUMBER || gitNumber,
    buildId: process.env.ANTS_BUILD_ID || process.env.GITHUB_SHA || gitId,
    buildDate: process.env.ANTS_BUILD_DATE || (!IS_PACKAGED && (gitNumber || gitId) ? new Date().toISOString() : ''),
  });
  return cachedBuildInfo;
}

const binaryProtocolCache = { key: '', value: null };
function probeBinaryProtocol(binPath) {
  return new Promise((resolve) => {
    if (!binPath || !isExistingFile(binPath)) {
      resolve(null);
      return;
    }
    let cacheKey = binPath;
    try {
      const st = fs.statSync(binPath);
      cacheKey = `${binPath}|${st.size}|${st.mtimeMs}`;
    } catch (_err) {
      resolve(null);
      return;
    }
    if (binaryProtocolCache.key === cacheKey) {
      resolve(binaryProtocolCache.value);
      return;
    }
    try {
      execFile(binPath, ['--version'], { timeout: 2500, windowsHide: true, maxBuffer: 16384 }, (_err, stdout, stderr) => {
        const parsed = parseBinaryProtocolVersion(`${stdout || ''}\n${stderr || ''}`);
        if (parsed !== null) {
          binaryProtocolCache.key = cacheKey;
          binaryProtocolCache.value = parsed;
        }
        resolve(parsed);
      });
    } catch (_err) {
      resolve(null);
    }
  });
}

async function getPlatformInfo() {
  const settings = loadSettings();
  const primaryDisplay = screen.getPrimaryDisplay();
  const displays = screen.getAllDisplays().map((d, index) => {
    const sf =
      typeof d.scaleFactor === 'number' && Number.isFinite(d.scaleFactor) && d.scaleFactor > 0
        ? d.scaleFactor
        : 1;
    const rawW = (d.size && d.size.width) || (d.bounds && d.bounds.width) || 0;
    const rawH = (d.size && d.size.height) || (d.bounds && d.bounds.height) || 0;
    const { width: nativeWidth, height: nativeHeight } = resolveNativeDisplayResolution(
      rawW,
      rawH,
      sf,
      process.platform
    );
    return {
      index,
      id: d.id,
      label: d.label || `Display ${index + 1}`,
      width: nativeWidth,
      height: nativeHeight,
      scaleFactor: sf,
      primary: d.id === primaryDisplay.id,
    };
  });

  const serverUrl = getActiveServerUrl();
  const devUser = IS_DEV_SERVER ? await getDevAuthUser(serverUrl) : '';
  const binaryPath = findGameBinary(IS_PACKAGED ? '' : settings.gameBinaryPath);
  const clientProtocol = await probeBinaryProtocol(binaryPath);

  return {
    os: process.platform,
    arch: process.arch,
    displays,
    binaryPath,
    dataRoot: IS_PACKAGED ? app.getPath('userData') : REPO_ROOT,
    settingsIniPath: getGameSettingsIniPath(),
    serverUrl,
    devMode: IS_DEV_SERVER,
    devUser,
    appVersion: app.getVersion(),
    buildInfo: getBuildInfo(),
    clientProtocol,
    gameRunning: Boolean(activeGameChild),
  };
}

function openExternalWithPrompt(url, parentWin) {
  if (!isSafeExternalUrl(url, { isPackaged: IS_PACKAGED })) return;
  if (!IS_PACKAGED || isAllowlistedExternalUrl(url, { isPackaged: IS_PACKAGED })) {
    shell.openExternal(url).catch(() => {});
    return;
  }
  let host = url;
  try { host = new URL(url).hostname; } catch (_) {}
  const owner = parentWin && !parentWin.isDestroyed() ? parentWin : (mainWindow && !mainWindow.isDestroyed() ? mainWindow : undefined);
  dialog.showMessageBox(owner, {
    type: 'question',
    buttons: ['Open in Browser', 'Cancel'],
    defaultId: 1,
    cancelId: 1,
    noLink: true,
    title: 'Open External Link?',
    message: `Open external link on ${host}?`,
    detail: `You are about to open an external website in your browser:\n\n${url}\n\nOnly continue if you trust this host.`,
  }).then(({ response }) => {
    if (response === 0) shell.openExternal(url).catch(() => {});
  }).catch(() => {});
}

function createWindow() {
  const iconPath = getIconPath();
  mainWindow = new BrowserWindow({
    width: 1440,
    height: 900,
    minWidth: 1100,
    minHeight: 700,
    title: 'Ants & Uncles',
    backgroundColor: '#070b0f',
    autoHideMenuBar: true,
    icon: isExistingFile(iconPath) ? iconPath : undefined,
    webPreferences: {
      preload: path.join(__dirname, 'preload.js'),
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webSecurity: true,
      allowRunningInsecureContent: false,
      webviewTag: false,
      backgroundThrottling: false,
    },
  });

  mainWindow.webContents.on('will-navigate', (event, url) => {
    if (!isAllowedMainRendererUrl(url, RENDERER_INDEX_URL)) {
      event.preventDefault();
    }
  });
  mainWindow.webContents.on('will-attach-webview', (event) => {
    event.preventDefault();
  });
  mainWindow.webContents.setWindowOpenHandler(({ url }) => {
    openExternalWithPrompt(url, mainWindow);
    return { action: 'deny' };
  });
  attachNativeTextContextMenu(mainWindow.webContents, mainWindow);

  mainWindow.loadFile(RENDERER_INDEX_PATH);
  mainWindow.webContents.on('did-finish-load', () => {
    if (pendingDeepLinkRoom) {
      const room = pendingDeepLinkRoom;
      pendingDeepLinkRoom = '';
      dispatchDeepLinkRoom(room);
    }
  });
  mainWindow.on('close', (event) => {
    if (isQuitting) return;
    if (
      mainWindow &&
      mainWindow.webContents &&
      typeof mainWindow.webContents.isCrashed === 'function' &&
      mainWindow.webContents.isCrashed()
    ) {
      isQuitting = true;
      hiddenForGame = false;
      destroySystemTray();
      closeChildWindows();
      return;
    }
    const settings = loadSettings();
    const decision = resolveCloseBehavior({
      isQuitting,
      closeAction: settings.closeAction,
    });
    if (!decision.preventDefault) {
      if (decision.shouldQuit) {
        isQuitting = true;
        hiddenForGame = false;
        destroySystemTray();
        closeChildWindows();
        setImmediate(() => {
          try { app.quit(); } catch (_err) {}
        });
      }
      return;
    }
    event.preventDefault();
    if (decision.shouldHideToTray) {
      hideMainWindowToTray();
      return;
    }
    if (decision.shouldPrompt) {
      restoreMainWindow('restore');
      if (mainWindow && !mainWindow.isDestroyed() && !mainWindow.webContents.isDestroyed()) {
        mainWindow.webContents.send('window:close-requested');
      }
    }
  });
  mainWindow.on('restore', () => {
    notifyRendererWake('restore');
  });
  mainWindow.on('focus', () => {
    clearWindowAttention();
    notifyRendererWake('focus');
  });
  mainWindow.on('closed', () => {
    mainWindow = null;
  });
}

function attachNativeTextContextMenu(webContents, win) {
  if (!webContents || typeof webContents.on !== 'function') return;
  webContents.on('context-menu', (_event, params) => {
    const template = buildTextContextMenuTemplate(params);
    if (!template.length) return;
    try {
      const menu = Menu.buildFromTemplate(template);
      menu.popup({ window: win && !win.isDestroyed() ? win : undefined });
    } catch (_err) {}
  });
}

function clearWindowAttention() {
  if (!mainWindow || mainWindow.isDestroyed()) return;
  try {
    if (typeof mainWindow.flashFrame === 'function') {
      mainWindow.flashFrame(false);
    }
  } catch (_err) {}
}

function requestWindowAttention() {
  if (!mainWindow || mainWindow.isDestroyed()) return { ok: false, flashed: false };
  const focused = typeof mainWindow.isFocused === 'function' ? mainWindow.isFocused() : false;
  const minimized = typeof mainWindow.isMinimized === 'function' ? mainWindow.isMinimized() : false;
  const visible = typeof mainWindow.isVisible === 'function' ? mainWindow.isVisible() : true;
  if (focused && !minimized && visible) {
    return { ok: true, flashed: false };
  }
  let flashed = false;
  try {
    if (process.platform === 'darwin') {
      if (app && app.dock && typeof app.dock.bounce === 'function') {
        app.dock.bounce('informational');
        flashed = true;
      }
    } else if (typeof mainWindow.flashFrame === 'function') {
      mainWindow.flashFrame(true);
      flashed = true;
    }
  } catch (_err) {}
  return { ok: true, flashed };
}

function notifyRendererWake(reason) {
  if (mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.webContents.send('system:wake', {
      reason: String(reason || 'wake'),
      at: Date.now(),
    });
  }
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
    if (autoUpdaterInstance) {
      autoUpdaterLoadError = null;
    } else {
      autoUpdaterLoadError = 'electron-updater module did not export autoUpdater.';
    }
  } catch (err) {
    autoUpdaterInstance = null;
    autoUpdaterLoadError = err && err.message ? err.message : String(err);
  }
  return autoUpdaterInstance;
}

async function runUpdateCheck({ interactive = false } = {}) {
  if (activeUpdateCheckPromise) {
    const res = await activeUpdateCheckPromise;
    if (interactive && res) sendUpdaterStatus(res);
    return res;
  }

  const exec = (async () => {
    const currentVersion = app.getVersion();
    if (!app.isPackaged) {
      const payload = { ok: true, status: 'dev', version: currentVersion };
      if (interactive) sendUpdaterStatus(payload);
      return payload;
    }
    const updater = setupAutoUpdater();
    if (updater) {
      const manualMacUpdate = isManualMacUpdateMode();
      const res = await runAutoUpdaterCheck({
        updater,
        currentVersion,
        manualMacUpdate,
        timeoutMs: AUTO_UPDATE_CHECK_TIMEOUT_MS,
        onStatus: (payload) => {
          if (interactive || payload.status === 'available' || payload.status === 'downloaded') {
            sendUpdaterStatus(payload);
          }
        },
      });
      if (res.status === 'available' && res.manualDownload && res.releaseUrl && isAllowedReleaseDownloadUrl(res.releaseUrl)) {
        pendingManualReleaseUrl = res.releaseUrl;
      } else if (res.status === 'not-available' && manualMacUpdate) {
        pendingManualReleaseUrl = '';
      }
      return res;
    }
    if (interactive) {
      sendUpdaterStatus({ status: 'checking', version: currentVersion });
    }
    const fallback = await checkGithubLatestReleaseFallback({ currentVersion });
    if (fallback.status === 'available' && fallback.releaseUrl && isAllowedReleaseDownloadUrl(fallback.releaseUrl)) {
      pendingManualReleaseUrl = fallback.releaseUrl;
      sendUpdaterStatus(fallback);
      return fallback;
    }
    if (fallback.status === 'not-available') {
      pendingManualReleaseUrl = '';
      if (interactive) sendUpdaterStatus(fallback);
      return fallback;
    }
    const errMsg = fallback.error || autoUpdaterLoadError || 'Auto-updater unavailable.';
    const errPayload = { ok: false, status: 'error', error: errMsg };
    if (interactive) sendUpdaterStatus(errPayload);
    return errPayload;
  })();

  activeUpdateCheckPromise = exec;
  try {
    return await exec;
  } finally {
    if (activeUpdateCheckPromise === exec) {
      activeUpdateCheckPromise = null;
    }
  }
}

function stopPeriodicUpdateChecker() {
  if (periodicUpdateChecker) {
    try { periodicUpdateChecker.stop(); } catch (_err) {}
    periodicUpdateChecker = null;
  }
}

function detectMacHasDeveloperIdCert() {
  if (cachedMacHasDeveloperId !== null) return cachedMacHasDeveloperId;
  if (process.platform !== 'darwin' || !app.isPackaged) {
    cachedMacHasDeveloperId = false;
    return false;
  }
  try {
    const appBundlePath = path.resolve(process.execPath, '..', '..', '..');
    // codesign -dv writes signature details to stderr on exit 0; spawnSync captures both streams.
    const res = spawnSync('codesign', ['-dv', appBundlePath], {
      encoding: 'utf8',
      stdio: ['ignore', 'pipe', 'pipe'],
      timeout: 3000,
    });
    if (res && !res.error && res.status === 0) {
      const combined = `${res.stdout || ''}\n${res.stderr || ''}`;
      cachedMacHasDeveloperId = parseCodesignHasDeveloperId(combined);
    } else {
      cachedMacHasDeveloperId = false;
    }
  } catch (_err) {
    cachedMacHasDeveloperId = false;
  }
  return cachedMacHasDeveloperId;
}

function isManualMacUpdateMode() {
  if (process.platform !== 'darwin' || !app.isPackaged) return false;
  return shouldUseManualMacUpdate({
    platform: process.platform,
    isPackaged: app.isPackaged,
    hasDeveloperIdCert: detectMacHasDeveloperIdCert(),
  });
}

function setupAutoUpdater() {
  if (updaterWired) return getAutoUpdater();
  const updater = getAutoUpdater();
  if (!updater) return null;
  updaterWired = true;
  const manualMacUpdate = isManualMacUpdateMode();
  if (manualMacUpdate) {
    updater.autoDownload = false;
    updater.autoInstallOnAppQuit = false;
  } else {
    updater.autoDownload = true;
    updater.autoInstallOnAppQuit = true;
  }

  updater.on('checking-for-update', () => {
    sendUpdaterStatus({ status: 'checking', version: app.getVersion() });
  });
  updater.on('update-available', (info) => {
    const version = (info && info.version) || '';
    if (manualMacUpdate) {
      pendingManualReleaseUrl = buildValidatedReleaseUrl(version);
      sendUpdaterStatus({
        status: 'available',
        version,
        manualDownload: true,
        releaseUrl: pendingManualReleaseUrl,
      });
      return;
    }
    sendUpdaterStatus({ status: 'available', version });
  });
  updater.on('update-not-available', (info) => {
    if (manualMacUpdate) pendingManualReleaseUrl = '';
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
      (c) =>
        c &&
        c.value &&
        (c.name === '__Host-ants_hub' || c.name === 'ants_hub' || c.name === 'ants_dev_user')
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
      redirect: 'error',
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
    if (typeof data.discord_client_id === 'string' && isValidClientId(data.discord_client_id)) {
      ensureDiscordRpc().setClientId(data.discord_client_id.trim());
    }
    const you = data.you && typeof data.you === 'object' && !Array.isArray(data.you) ? data.you : null;
    const play = data.play && typeof data.play === 'object' && !Array.isArray(data.play) ? data.play : null;
    const youName = you && typeof you.name === 'string' ? you.name.trim() : '';
    const playName = play
      ? (typeof play.name === 'string' ? play.name.trim() : '')
      : youName;
    const rawPass = play && typeof play.pass === 'string' ? play.pass.trim() : '';
    const playPass = /^[0-9]{1,12}\.[0-9a-f]{32}$/.test(rawPass) ? rawPass : '';
    if (!you && !playName && !playPass) return null;
    return { authed: Boolean(you && youName), name: playName, pass: playPass, you };
  } catch (_err) {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

let verifiedRejoinOffer = null;

async function fetchHubActiveMatch(baseUrl) {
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
    const response = await fetch(`${baseUrl}/hub/active-match`, {
      method: 'GET',
      cache: 'no-store',
      redirect: 'error',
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
    const m = data && typeof data === 'object' && data.match && typeof data.match === 'object' ? data.match : null;
    if (!m) return null;
    const room = isValidRoomCode(m.room) ? m.room : '';
    const seat = Number.isInteger(m.seat) && m.seat >= 0 && m.seat <= 3 ? m.seat : -1;
    const key = normalizeSeatKeyHex(m.seat_key);
    if (!room || seat < 0 || !key) return null;
    return {
      room,
      seat,
      key,
      server: typeof m.server === 'string' ? m.server : '',
      map: typeof m.map === 'string' ? m.map : '',
      writtenMs: typeof m.updated === 'number' && Number.isFinite(m.updated) ? m.updated * 1000 : Date.now(),
      source: 'account',
    };
  } catch (_err) {
    return null;
  } finally {
    clearTimeout(timer);
  }
}

async function saveHubActiveMatch(payload) {
  const data = payload && typeof payload === 'object' ? payload : {};
  const room = isValidRoomCode(data.room) ? data.room : '';
  const seat = Number.isInteger(data.seat) && data.seat >= 0 && data.seat <= 3 ? data.seat : -1;
  const seatKey = normalizeSeatKeyHex(data.seatKey || data.seat_key);
  if (!room || seat < 0 || !seatKey) return { ok: false };

  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) return { ok: false };

  const server = typeof data.server === 'string' && data.server.trim()
    ? data.server.trim().slice(0, 255)
    : normalizeRejoinServerUrl(baseUrl, '');
  const mapName = typeof data.map === 'string' ? data.map.trim().slice(0, 64) : '';

  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  try {
    const response = await fetch(`${baseUrl}/hub/active-match`, {
      method: 'POST',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Accept: 'application/json',
        'Content-Type': 'application/json',
        'X-Ants-Active-Match': '1',
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: cookieHeader,
      },
      body: JSON.stringify({
        room,
        seat,
        seat_key: seatKey,
        server,
        map: mapName,
      }),
      signal: controller.signal,
    });
    return { ok: response.ok };
  } catch (_err) {
    return { ok: false };
  } finally {
    clearTimeout(timer);
  }
}

async function clearHubActiveMatch(payload) {
  const data = payload && typeof payload === 'object' ? payload : {};
  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) return { ok: false };

  const bodyObj = {};
  if (isValidRoomCode(data.room)) bodyObj.room = data.room;
  const cleanKey = normalizeSeatKeyHex(data.seatKey || data.seat_key);
  if (cleanKey) bodyObj.seat_key = cleanKey;
  const hasBody = Object.keys(bodyObj).length > 0;

  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  try {
    const headers = {
      Accept: 'application/json',
      'X-Ants-Active-Match': '1',
      Origin: targetOrigin,
      'Sec-Fetch-Site': 'same-origin',
      Cookie: cookieHeader,
    };
    if (hasBody) headers['Content-Type'] = 'application/json';
    const response = await fetch(`${baseUrl}/hub/active-match`, {
      method: 'DELETE',
      cache: 'no-store',
      redirect: 'error',
      headers,
      body: hasBody ? JSON.stringify(bodyObj) : undefined,
      signal: controller.signal,
    });
    return { ok: response.ok };
  } catch (_err) {
    return { ok: false };
  } finally {
    clearTimeout(timer);
  }
}

async function probeServerRejoinCheck(baseUrl, room, keyHex) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 3000);
  try {
    const response = await fetch(`${baseUrl}/rejoin-check`, {
      method: 'POST',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Accept: 'application/json',
        'Content-Type': 'application/json',
      },
      body: JSON.stringify({ room, key: keyHex }),
      signal: controller.signal,
    });
    if (!response.ok) return { authoritative: false, status: response.status, data: null };
    const data = await response.json();
    if (!data || typeof data !== 'object' || typeof data.rejoinable !== 'boolean') {
      return { authoritative: false, status: response.status, data: null };
    }
    return { authoritative: true, status: response.status, data };
  } catch (_err) {
    return { authoritative: false, status: 0, data: null };
  } finally {
    clearTimeout(timer);
  }
}

async function checkActiveMatchForLobby(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const skipRoom = typeof opts.skipRoom === 'string' && isValidRoomCode(opts.skipRoom.trim())
    ? opts.skipRoom.trim()
    : '';
  const baseUrl = getActiveServerUrl();
  const rejoinPath = rejoinFilePathForSettings(getGameSettingsIniPath());
  const localEntries = readRejoinFile(rejoinPath)
    .filter((e) => serversMatch(e.server, baseUrl))
    .map((e) => ({ ...e, map: '', source: 'local' }));
  const remoteEntry = await fetchHubActiveMatch(baseUrl);

  const combined = [];
  const seenKeys = new Map();
  const addCandidate = (cand) => {
    if (!cand || !cand.room || !cand.key) return;
    if (cand.server && !serversMatch(cand.server, baseUrl)) return;
    const sig = `${cand.room}:${cand.key}`;
    const existing = seenKeys.get(sig);
    if (existing) {
      if (cand.source === 'local') existing.hasLocal = true;
      if (cand.source === 'account') {
        existing.hasAccount = true;
        if (!existing.map && cand.map) existing.map = cand.map;
      }
      if (cand.writtenMs > existing.writtenMs) existing.writtenMs = cand.writtenMs;
      return;
    }
    const item = {
      ...cand,
      hasLocal: cand.source === 'local',
      hasAccount: cand.source === 'account',
    };
    seenKeys.set(sig, item);
    combined.push(item);
  };
  for (const e of localEntries) addCandidate(e);
  if (remoteEntry) addCandidate(remoteEntry);

  if (combined.length === 0) {
    verifiedRejoinOffer = null;
    return { ok: true, match: null };
  }

  combined.sort((a, b) => b.writtenMs - a.writtenMs);
  for (const cand of combined.slice(0, 4)) {
    if (skipRoom && cand.room === skipRoom) continue;
    const probe = await probeServerRejoinCheck(baseUrl, cand.room, cand.key);
    if (!probe.authoritative) {
      // Do NOT prune on transient network/5xx/404 errors.
      continue;
    }
    if (probe.data.rejoinable === true) {
      const resolvedSeat = Number.isInteger(probe.data.seat) && probe.data.seat >= 0 && probe.data.seat <= 3
        ? probe.data.seat
        : cand.seat;
      const resolvedMap = typeof probe.data.map === 'string' && probe.data.map.trim()
        ? probe.data.map.trim()
        : cand.map || '';
      const resolvedMode = typeof probe.data.mode === 'string' ? probe.data.mode : '';
      const resolvedWsPath = extractShardWsPath(cand.server);
      const source = cand.hasLocal ? 'local' : 'account';
      verifiedRejoinOffer = {
        room: cand.room,
        seat: resolvedSeat,
        key: cand.key,
        wsPath: resolvedWsPath,
        server: normalizeRejoinServerUrl(resolvedWsPath, baseUrl),
        map: resolvedMap,
        mode: resolvedMode,
        inGame: Boolean(probe.data.in_game),
        starting: Boolean(probe.data.starting),
        lobby: Boolean(probe.data.lobby),
        restoring: Boolean(probe.data.restoring),
        source,
        updatedAt: cand.writtenMs,
      };
      return {
        ok: true,
        match: {
          room: verifiedRejoinOffer.room,
          seat: verifiedRejoinOffer.seat,
          wsPath: verifiedRejoinOffer.wsPath,
          map: verifiedRejoinOffer.map,
          mode: verifiedRejoinOffer.mode,
          inGame: verifiedRejoinOffer.inGame,
          starting: verifiedRejoinOffer.starting,
          lobby: verifiedRejoinOffer.lobby,
          restoring: verifiedRejoinOffer.restoring,
          source: verifiedRejoinOffer.source,
          updatedAt: verifiedRejoinOffer.updatedAt,
        },
      };
    }
    // Authoritative rejoinable: false -> silently prune stale local & account entries.
    if (cand.hasLocal) {
      removeRejoinFileEntry(rejoinPath, { room: cand.room, seat: cand.seat, key: cand.key });
    }
    if (cand.hasAccount) {
      clearHubActiveMatch({ room: cand.room, seat_key: cand.key }).catch(() => {});
    }
  }

  verifiedRejoinOffer = null;
  return { ok: true, match: null };
}

async function launchVerifiedActiveMatch(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const offer = verifiedRejoinOffer;
  if (!offer || !offer.room || !offer.key) {
    return { ok: false, error: 'No active match available to rejoin.' };
  }
  if (typeof opts.room === 'string' && opts.room && opts.room !== offer.room) {
    return { ok: false, error: 'Match offer changed; please refresh.' };
  }
  const baseUrl = getActiveServerUrl();
  // Stage into local rejoin.txt too so cross-device rejoin from Device 2 also survives local reconnects.
  try {
    const rejoinPath = rejoinFilePathForSettings(getGameSettingsIniPath());
    putRejoinFileEntry(rejoinPath, {
      server: offer.server || normalizeRejoinServerUrl(baseUrl, ''),
      room: offer.room,
      seat: offer.seat,
      key: offer.key,
      writtenMs: Date.now(),
    });
  } catch (_err) {}
  return launchGame({
    ...opts,
    joinUrl: normalizeRejoinServerUrl(offer.wsPath || '/ws', baseUrl),
    launchSync: Boolean(offer.starting),
    room: offer.room,
    seat: offer.seat,
    seatKey: offer.key,
    prefetchMap: offer.map || opts.prefetchMap || '',
    userInitiated: true,
  });
}

async function verifyAuthenticatedHubSession(baseUrl) {
  try {
    const identity = await fetchHubPlayIdentity(baseUrl);
    if (identity && (identity.authed || identity.name)) {
      const displayName = identity.name || (identity.you && typeof identity.you.name === 'string' ? identity.you.name.trim() : '');
      if (displayName) return { authed: true, name: displayName };
    }
  } catch (_err) {}
  return { authed: false, name: '' };
}

async function getDevAuthUser(baseUrl) {
  const verified = await verifyAuthenticatedHubSession(baseUrl);
  return verified.authed ? verified.name : '';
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

// Use the same Chromium cookie jar as OAuth. Never send a token back over IPC.
async function loginLocal(register, username, password) {
  if (typeof register !== 'boolean' || typeof username !== 'string' || typeof password !== 'string' ||
      username.length > 16 || password.length > 256) return { ok: false };
  try {
    const base = new URL(getActiveServerUrl());
    if (base.protocol !== 'https:') return { ok: false };
    const cookie = await fetchHubSessionCookieHeader(base.origin);
    const response = await fetch(base.origin + (register ? '/hub/register' : '/hub/login/local'), {
      method: 'POST', redirect: 'error', cache: 'no-store', signal: AbortSignal.timeout(12000),
      headers: {
        'Content-Type': 'application/json', Origin: base.origin, 'Sec-Fetch-Site': 'same-origin',
        ...(cookie ? { Cookie: cookie } : {}),
      },
      body: JSON.stringify({ username, password }),
    });
    if (response.status === 429) return { ok: false, error: 'rate' };
    const body = await response.json();
    if (!response.ok || body.ok !== true) return { ok: false, error: body.error };
    const match = /^__Host-ants_hub=([a-f0-9]{32}); Path=\/; Max-Age=(\d+); Secure; HttpOnly; SameSite=Strict$/i
      .exec(response.headers.get('set-cookie') || '');
    if (!match) return { ok: false };
    await session.defaultSession.cookies.set({
      url: base.origin, name: '__Host-ants_hub', value: match[1], path: '/',
      secure: true, httpOnly: true, sameSite: 'strict', expirationDate: Date.now() / 1000 + Number(match[2]),
    });
    return { ok: true };
  } catch (_) {
    return { ok: false };
  }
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
    let checking = false;
    let win = null;
    const finish = (result) => {
      if (settled) return;
      settled = true;
      const toClose = win || authWindow;
      win = null;
      if (authWindow === toClose) authWindow = null;
      // Defer teardown off Chromium's navigation callback stack to avoid native Windows modal/commit crashes.
      if (toClose && !toClose.isDestroyed()) {
        setTimeout(() => {
          try {
            if (!toClose.isDestroyed()) toClose.close();
          } catch (_err) {}
        }, 60);
      }
      resolve(result);
    };

    const chromeUa = getCleanChromeUserAgent();
    win = new BrowserWindow({
      width: 520,
      height: 740,
      parent: mainWindow && !mainWindow.isDestroyed() ? mainWindow : undefined,
      minimizable: false,
      maximizable: false,
      title: 'Sign in with Discord — Ants & Uncles',
      backgroundColor: '#0c121a',
      autoHideMenuBar: true,
      webPreferences: {
        nodeIntegration: false,
        contextIsolation: true,
        sandbox: true,
      },
    });
    authWindow = win;
    win.webContents.setUserAgent(chromeUa);
    win.webContents.on('will-attach-webview', (event) => {
      event.preventDefault();
    });
    win.webContents.on('will-navigate', (event, url) => {
      if (!isAllowedAuthNavUrl(url, targetOrigin, { isPackaged: IS_PACKAGED })) {
        event.preventDefault();
      }
    });
    win.webContents.on('will-redirect', (event, url) => {
      if (!isAllowedAuthNavUrl(url, targetOrigin, { isPackaged: IS_PACKAGED })) {
        event.preventDefault();
      }
    });
    win.webContents.setWindowOpenHandler(({ url }) => {
      openExternalWithPrompt(url, win);
      return { action: 'deny' };
    });
    win.webContents.on('render-process-gone', () => {
      finish({ ok: false, error: 'Sign-in window closed unexpectedly.' });
    });

    const checkUrlCompleted = async (urlStr) => {
      if (settled || checking || !urlStr) return;
      let parsed;
      try {
        parsed = new URL(urlStr);
      } catch (_err) {
        return;
      }
      if (parsed.origin !== targetOrigin) return;
      const p = parsed.pathname || '/';
      if (p.startsWith('/hub/login') || p.startsWith('/hub/callback')) return;
      checking = true;
      try {
        if (p === '/' || p.startsWith('/hub/')) {
          const verified = await verifyAuthenticatedHubSession(baseUrl);
          if (verified.authed) {
            finish({ ok: true, devUser: IS_DEV_SERVER ? verified.name : '' });
          }
        }
      } finally {
        checking = false;
      }
    };

    win.webContents.on('did-navigate', (_ev, url) => { checkUrlCompleted(url); });
    win.webContents.on('did-finish-load', () => {
      if (win && !win.isDestroyed()) {
        checkUrlCompleted(win.webContents.getURL());
      }
    });

    win.on('closed', async () => {
      if (authWindow === win) authWindow = null;
      win = null;
      if (!settled) {
        const verified = await verifyAuthenticatedHubSession(baseUrl);
        finish(
          verified.authed
            ? { ok: true, devUser: IS_DEV_SERVER ? verified.name : '' }
            : { ok: false, canceled: true }
        );
      }
    });

    win.loadURL(`${baseUrl}/hub/login?next=home`, { userAgent: chromeUa }).catch((err) => {
      // Ignore benign ERR_ABORTED (-3) when OAuth redirects or closes after completing sign-in.
      if (settled || (err && (err.code === 'ERR_ABORTED' || err.errno === -3))) return;
      finish({ ok: false, error: err && err.message ? err.message : String(err) });
    });
  });
}

async function logoutDiscord() {
  const baseUrl = getActiveServerUrl();
  try {
    const targetOrigin = new URL(baseUrl).origin;
    const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
    if (cookieHeader && targetOrigin) {
      const controller = new AbortController();
      const timer = setTimeout(() => controller.abort(), 3000);
      try {
        await fetch(`${baseUrl}/hub/logout`, {
          method: 'POST',
          cache: 'no-store',
          redirect: 'error',
          headers: {
            Origin: targetOrigin,
            'Sec-Fetch-Site': 'same-origin',
            Cookie: cookieHeader,
          },
          signal: controller.signal,
        });
      } catch (_err) {
        // Always proceed to clear local cookies even if server is offline.
      } finally {
        clearTimeout(timer);
      }
    }
  } catch (_err) {}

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

async function openAdminWindow() {
  const baseUrl = getActiveServerUrl();
  let serverOrigin = '';
  try {
    serverOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, error: 'Invalid server URL.' };
  }
  const adminUrl = `${serverOrigin}/admin?embed=1`;
  if (!isSafeExternalUrl(adminUrl, { isPackaged: IS_PACKAGED })) {
    return { ok: false, error: 'Admin page URL is not permitted.' };
  }

  if (adminWindow && !adminWindow.isDestroyed()) {
    if (adminWindowOrigin === serverOrigin) {
      if (adminWindow.isMinimized()) adminWindow.restore();
      adminWindow.show();
      adminWindow.focus();
      return { ok: true, focused: true, url: adminUrl };
    }
    try { adminWindow.destroy(); } catch (_err) {}
    adminWindow = null;
    adminWindowOrigin = '';
  }

  const iconPath = getIconPath();
  const chromeUa = getCleanChromeUserAgent();
  const win = new BrowserWindow({
    width: 1200,
    height: 820,
    minWidth: 860,
    minHeight: 600,
    title: 'Admin — Ants & Uncles',
    backgroundColor: '#070b10',
    autoHideMenuBar: true,
    icon: isExistingFile(iconPath) ? iconPath : undefined,
    webPreferences: {
      contextIsolation: true,
      nodeIntegration: false,
      sandbox: true,
      webSecurity: true,
      allowRunningInsecureContent: false,
      webviewTag: false,
    },
  });
  adminWindow = win;
  adminWindowOrigin = serverOrigin;
  win.webContents.setUserAgent(chromeUa);
  win.webContents.on('will-attach-webview', (event) => {
    event.preventDefault();
  });
  win.webContents.on('will-navigate', (event, url) => {
    if (!isAllowedAdminNavUrl(url, serverOrigin, { isPackaged: IS_PACKAGED })) {
      event.preventDefault();
    }
  });
  win.webContents.on('will-redirect', (event, url) => {
    if (!isAllowedAdminNavUrl(url, serverOrigin, { isPackaged: IS_PACKAGED })) {
      event.preventDefault();
    }
  });
  win.webContents.on('dom-ready', () => {
    try {
      const current = new URL(win.webContents.getURL());
      if (current.origin === serverOrigin && (current.pathname === '/admin' || current.pathname === '/admin/')) {
        win.webContents.insertCSS('header.topnav { display: none !important; }', { cssOrigin: 'user' }).catch(() => {});
      }
    } catch (_err) {}
  });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.on('closed', () => {
    if (adminWindow === win) {
      adminWindow = null;
      adminWindowOrigin = '';
    }
  });

  win.loadURL(adminUrl, { userAgent: chromeUa }).catch(() => {});
  return { ok: true, url: adminUrl };
}

const MAX_CHAT_IMAGE_SAVE_BYTES = 2 * 1024 * 1024; // 2 MiB max download cap for saved chat images

async function uploadChatImage(rawBytes) {
  let buf = null;
  if (Buffer.isBuffer(rawBytes)) {
    buf = rawBytes;
  } else if (rawBytes instanceof Uint8Array) {
    buf = Buffer.from(rawBytes.buffer, rawBytes.byteOffset, rawBytes.byteLength);
  } else if (rawBytes instanceof ArrayBuffer) {
    buf = Buffer.from(rawBytes);
  } else if (ArrayBuffer.isView(rawBytes)) {
    buf = Buffer.from(rawBytes.buffer, rawBytes.byteOffset, rawBytes.byteLength);
  }
  if (!buf || buf.byteLength < 1) {
    return { ok: false, status: 411, error: 'length' };
  }
  if (buf.byteLength > HUB_CHAT_IMAGE_MAX_UPLOAD_BYTES) {
    return { ok: false, status: 413, error: 'big' };
  }
  if (!hasValidChatImageMagic(buf)) {
    return { ok: false, status: 415, error: 'type' };
  }

  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, status: 0, error: 'down' };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) {
    return { ok: false, status: 401, error: 'login' };
  }

  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 45000);
  try {
    const response = await fetch(`${baseUrl}/hub/img/up`, {
      method: 'POST',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Cookie: cookieHeader,
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        'Content-Type': 'application/octet-stream',
        'X-Ants-Image': '1',
        'Content-Length': String(buf.byteLength),
      },
      body: buf,
      signal: controller.signal,
    });
    const text = await response.text();
    let data = null;
    try {
      data = JSON.parse(text);
    } catch (_err) {}
    if (response.ok && data && typeof data === 'object' && typeof data.id === 'string') {
      return { ok: true, status: response.status, data };
    }
    const errCode = data && typeof data.error === 'string' ? data.error : '';
    return { ok: false, status: response.status || 0, error: errCode || 'wrong' };
  } catch (_err) {
    return { ok: false, status: 0, error: 'wrong' };
  } finally {
    clearTimeout(timer);
  }
}

async function saveChatImage(rawPath, suggestedName) {
  if (typeof rawPath !== 'string') {
    return { ok: false, error: 'Invalid image path.' };
  }
  const cleanPath = rawPath.trim();
  const match = HUB_CHAT_FULL_IMAGE_PATH_RE.exec(cleanPath);
  if (!match) {
    return { ok: false, error: 'Invalid image path.' };
  }
  const extMatch = /\.(jpg|png|gif)$/.exec(cleanPath);
  const ext = extMatch ? extMatch[1] : 'png';

  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, error: 'Invalid server URL.' };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  const headers = {
    Origin: targetOrigin,
    'Sec-Fetch-Site': 'same-origin',
    ...(cookieHeader ? { Cookie: cookieHeader } : {}),
  };
  const fetched = await fetchBinaryBytes(`${targetOrigin}${cleanPath}`, 20000, MAX_CHAT_IMAGE_SAVE_BYTES, headers);
  if (!fetched.ok || !fetched.buffer) {
    return { ok: false, error: fetched.error || 'Could not download image.' };
  }

  const cleanSuggested =
    typeof suggestedName === 'string' && suggestedName.trim()
      ? suggestedName.trim().replace(/[^A-Za-z0-9._-]/g, '_').replace(/^\.+/, '').slice(0, 64)
      : '';
  const defaultFile = cleanSuggested && cleanSuggested.toLowerCase().endsWith(`.${ext}`)
    ? cleanSuggested
    : `ants-chat-${cleanPath.slice('/hub/img/'.length, '/hub/img/'.length + 10)}.${ext}`;

  const parentWin = mainWindow && !mainWindow.isDestroyed() ? mainWindow : undefined;
  const { canceled, filePath } = await dialog.showSaveDialog(parentWin, {
    title: 'Save Chat Image',
    defaultPath: path.join(app.getPath('downloads'), defaultFile),
    filters: [{ name: `${ext.toUpperCase()} Image`, extensions: [ext] }],
  });
  if (canceled || !filePath) {
    return { ok: true, canceled: true };
  }
  try {
    writeFileAtomic(filePath, fetched.buffer);
    return { ok: true, saved: true };
  } catch (err) {
    return { ok: false, error: err && err.message ? err.message : 'Could not save image.' };
  }
}

async function fetchCloudSettings() {
  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, status: 0, settings: null, updated: 0 };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) {
    return { ok: false, status: 401, settings: null, updated: 0 };
  }
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 4000);
  try {
    const response = await fetch(`${baseUrl}/hub/settings`, {
      method: 'GET',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Accept: 'application/json',
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: cookieHeader,
      },
      signal: controller.signal,
    });
    if (!response.ok) {
      return { ok: false, status: response.status, settings: null, updated: 0 };
    }
    const data = await response.json();
    if (!data || typeof data !== 'object' || !data.settings || typeof data.settings !== 'object') {
      return { ok: true, status: response.status, settings: {}, updated: 0 };
    }
    return {
      ok: true,
      status: response.status,
      settings: data.settings,
      updated: typeof data.updated === 'number' ? data.updated : 0,
    };
  } catch (_err) {
    return { ok: false, status: 0, settings: null, updated: 0 };
  } finally {
    clearTimeout(timer);
  }
}

async function saveCloudSettings(patch) {
  if (!patch || typeof patch !== 'object' || Array.isArray(patch)) {
    return { ok: false, status: 400, settings: null, updated: 0 };
  }
  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return { ok: false, status: 0, settings: null, updated: 0 };
  }
  const cookieHeader = await fetchHubSessionCookieHeader(baseUrl);
  if (!cookieHeader) {
    return { ok: false, status: 401, settings: null, updated: 0 };
  }
  let body = '';
  try {
    body = JSON.stringify(patch);
  } catch (_err) {
    return { ok: false, status: 400, settings: null, updated: 0 };
  }
  if (Buffer.byteLength(body, 'utf8') > 4096) {
    return { ok: false, status: 413, settings: null, updated: 0 };
  }
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 4000);
  try {
    const response = await fetch(`${baseUrl}/hub/settings`, {
      method: 'PUT',
      cache: 'no-store',
      redirect: 'error',
      headers: {
        Accept: 'application/json',
        'Content-Type': 'application/json',
        Origin: targetOrigin,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: cookieHeader,
      },
      body,
      signal: controller.signal,
    });
    if (!response.ok) {
      return { ok: false, status: response.status, settings: null, updated: 0 };
    }
    const data = await response.json();
    return {
      ok: true,
      status: response.status,
      settings: data && data.settings && typeof data.settings === 'object' ? data.settings : {},
      updated: data && typeof data.updated === 'number' ? data.updated : 0,
    };
  } catch (_err) {
    return { ok: false, status: 0, settings: null, updated: 0 };
  } finally {
    clearTimeout(timer);
  }
}

function configureSessionSecurity() {
  if (!session || !session.defaultSession) return;
  session.defaultSession.setPermissionRequestHandler((webContents, permission, callback, details) => {
    callback(isPermissionAllowed(webContents, permission, mainWindow, RENDERER_INDEX_URL, details));
  });
  session.defaultSession.setPermissionCheckHandler((webContents, permission, _requestingOrigin, details) => {
    return isPermissionAllowed(webContents, permission, mainWindow, RENDERER_INDEX_URL, details);
  });
  if (IS_PACKAGED && session.defaultSession.webRequest) {
    session.defaultSession.webRequest.onBeforeRequest((details, callback) => {
      if (details && typeof details.url === 'string' && isLoopbackUrl(details.url)) {
        callback({ cancel: true });
        return;
      }
      callback({});
    });
  }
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

  // Single combined onHeadersReceived listener scoped strictly to mainWindow:
  // - /mapmaker* and embedded /play (subFrame): strip X-Frame-Options & frame-ancestors so the file:// renderer can embed Map Maker while keeping all other CSP/COEP/COOP headers intact.
  // - /hub/img/<32hex>(.t)?.<jpg|png|gif> & /hub/pic/<32hex>.png (mainFrame image/xhr): allow CORP cross-origin for file:// renderer while preserving sandbox CSP & nosniff.
  session.defaultSession.webRequest.onHeadersReceived(
    { urls: [`${serverOrigin}/play?*`, `${serverOrigin}/mapmaker*`, `${serverOrigin}/hub/img/*`, `${serverOrigin}/hub/pic/*`], types: ['subFrame', 'image', 'xhr'] },
    (details, callback) => {
      const alive = Boolean(mainWindow && !mainWindow.isDestroyed());
      const headers = applyDesktopResponseHeaders(details, {
        mainWindowId: alive ? mainWindow.webContents.id : null,
        mainFrame: alive ? mainWindow.webContents.mainFrame : null,
        serverOrigin,
      });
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

  // Single combined onBeforeSendHeaders listener scoped strictly to mainWindow:
  // - /ws and /ws/<shard> (mainFrame only): strip the pseudo-origin and identify the lobby user to the same-origin moderation gate.
  // - /hub/ws (mainFrame only): rewrite file:// or null pseudo-origin to server origin + Sec-Fetch-Site: same-origin,
  //   and attach the stored HttpOnly hub session cookie (Chromium omits SameSite cookies on
  //   cross-site file:// -> ws(s):// WebSocket handshakes).
  // - /hub/img/<32hex>(.t)?.<jpg|png|gif> & /hub/pic/<32hex>.png (mainFrame only): set Sec-Fetch-Site: same-origin so nginx serves chat images and avatars.
  // - /hub/ai/keys, /hub/ai/keys/revoke, /hub/ai/ws (embedded /mapmaker subFrame only): set Sec-Fetch-Site: same-origin
  //   and attach the stored HttpOnly hub session cookie so Map Maker's "Connect an AI" works inside Electron.
  session.defaultSession.webRequest.onBeforeSendHeaders(
    {
      urls: [
        `${wsOrigin}/ws`,
        `${httpOrigin}/ws`,
        `${wsOrigin}/ws/*`,
        `${httpOrigin}/ws/*`,
        `${wsOrigin}/hub/ws`,
        `${httpOrigin}/hub/ws`,
        `${httpOrigin}/hub/img/*`,
        `${httpOrigin}/hub/pic/*`,
        `${httpOrigin}/hub/ai/keys`,
        `${httpOrigin}/hub/ai/keys/revoke`,
        `${wsOrigin}/hub/ai/ws`,
        `${httpOrigin}/hub/ai/ws`,
      ],
      types: ['webSocket', 'image', 'xhr'],
    },
    (details, callback) => {
      const alive = Boolean(mainWindow && !mainWindow.isDestroyed());
      const opts = {
        mainWindowId: alive ? mainWindow.webContents.id : null,
        mainFrame: alive ? mainWindow.webContents.mainFrame : null,
        httpOrigin,
      };
      let needsHubCookie = false;
      try {
        const parsed = new URL(details.url);
        needsHubCookie =
          parsed.pathname === '/hub/ws' ||
          SHARD_WS_PATH_RE.test(parsed.pathname) ||
          (!parsed.search &&
            (parsed.pathname === '/hub/ai/ws' ||
              parsed.pathname === '/hub/ai/keys' ||
              parsed.pathname === '/hub/ai/keys/revoke'));
      } catch (_err) {}
      if (needsHubCookie && alive && details.webContentsId === opts.mainWindowId) {
        fetchHubSessionCookieHeader(httpOrigin)
          .then((cookieHeader) => {
            const headers = applyDesktopWsBeforeSendHeaders(details, { ...opts, cookieHeader });
            callback({ requestHeaders: headers });
          })
          .catch(() => {
            callback({ requestHeaders: applyDesktopWsBeforeSendHeaders(details, opts) });
          });
        return;
      }
      const headers = applyDesktopWsBeforeSendHeaders(details, opts);
      callback({ requestHeaders: headers });
    }
  );
}

function assertAuthorizedIpc(event) {
  if (!isAuthorizedIpcEvent(event, mainWindow, RENDERER_INDEX_URL)) {
    throw new Error('Unauthorized IPC sender.');
  }
}

const startDesktopVoiceDictation = createVoiceDictationStarter({
  platform: process.platform,
  getMainWindow: () => mainWindow,
  menu: Menu,
  execFileFn: execFile,
});

function registerIpcHandlers() {
  ipcMain.handle('platform:info', (event) => {
    assertAuthorizedIpc(event);
    return getPlatformInfo();
  });
  ipcMain.handle('maps:list', (event) => {
    assertAuthorizedIpc(event);
    return listMaps();
  });
  ipcMain.handle('maps:cacheThumb', (event, mapName, hash) => {
    assertAuthorizedIpc(event);
    return cacheMapThumb(mapName, hash);
  });
  ipcMain.handle('history:fetch', (event, options) => {
    assertAuthorizedIpc(event);
    return fetchMatchHistory(options);
  });
  ipcMain.handle('history:detail', (event, id) => {
    assertAuthorizedIpc(event);
    return fetchMatchDetail(id);
  });
  ipcMain.handle('history:deaths', (event, mapName) => {
    assertAuthorizedIpc(event);
    return fetchDeathMap(mapName);
  });
  ipcMain.handle('settings:load', (event) => {
    assertAuthorizedIpc(event);
    return loadSettings();
  });
  ipcMain.handle('settings:save', (event, patch) => {
    assertAuthorizedIpc(event);
    return saveSettings(patch);
  });
  ipcMain.handle('gameSettings:load', (event) => {
    assertAuthorizedIpc(event);
    return loadGameSettingsIni(getGameSettingsIniPath());
  });
  ipcMain.handle('gameSettings:save', (event, patch) => {
    assertAuthorizedIpc(event);
    return saveGameSettingsIni(getGameSettingsIniPath(), patch);
  });
  ipcMain.handle('settings:resetAll', (event) => {
    assertAuthorizedIpc(event);
    return resetAllSettings();
  });
  ipcMain.handle('system:getLoginItemSettings', (event) => {
    assertAuthorizedIpc(event);
    return getLoginItemState();
  });
  ipcMain.handle('system:setLoginItemSettings', (event, enabled) => {
    assertAuthorizedIpc(event);
    const want = Boolean(enabled && typeof enabled === 'object' ? enabled.openAtLogin : enabled);
    const res = applyLoginItemSetting(want);
    if (res.ok && res.supported) {
      saveSettings({ launchAtLogin: res.openAtLogin }, { skipLoginItemApply: true });
    }
    return res;
  });
  ipcMain.handle('hub:fetchState', (event) => {
    assertAuthorizedIpc(event);
    return fetchHubState();
  });
  ipcMain.handle('hub:assignShard', (event) => {
    assertAuthorizedIpc(event);
    return assignShard();
  });
  ipcMain.handle('hub:fetchPlayIdentity', (event) => {
    assertAuthorizedIpc(event);
    return fetchHubPlayIdentity(getActiveServerUrl());
  });
  ipcMain.handle('rejoin:checkActiveMatch', (event, options) => {
    assertAuthorizedIpc(event);
    return checkActiveMatchForLobby(options);
  });
  ipcMain.handle('rejoin:takeLobbyReturnKey', (event, room) => {
    assertAuthorizedIpc(event);
    const want = typeof room === 'string' && isValidRoomCode(room.trim()) ? room.trim().toLowerCase() : '';
    if (!want) return { ok: false };
    if (verifiedRejoinOffer && serversMatch(verifiedRejoinOffer.server, getActiveServerUrl()) && verifiedRejoinOffer.room.toLowerCase() === want && verifiedRejoinOffer.key) {
      return {
        ok: true,
        room: verifiedRejoinOffer.room,
        seat: verifiedRejoinOffer.seat,
        seatKey: verifiedRejoinOffer.key,
        wsPath: verifiedRejoinOffer.wsPath || '/ws',
        map: verifiedRejoinOffer.map || '',
      };
    }
    const baseUrl = getActiveServerUrl();
    const rejoinPath = rejoinFilePathForSettings(getGameSettingsIniPath());
    const localEntries = readRejoinFile(rejoinPath).filter((e) => serversMatch(e.server, baseUrl));
    for (const e of localEntries) {
      if (e.room && e.room.toLowerCase() === want && e.key) {
        return {
          ok: true,
          room: e.room,
          seat: e.seat,
          seatKey: e.key,
          wsPath: extractShardWsPath(e.server),
          map: '',
        };
      }
    }
    return { ok: false };
  });
  ipcMain.handle('rejoin:forgetRejoinOffer', (event, room) => {
    assertAuthorizedIpc(event);
    const clean = typeof room === 'string' && isValidRoomCode(room.trim()) ? room.trim() : '';
    if (!clean) return { ok: false };
    const want = clean.toLowerCase();
    let keyToClear = '';
    if (verifiedRejoinOffer && serversMatch(verifiedRejoinOffer.server, getActiveServerUrl()) && verifiedRejoinOffer.room.toLowerCase() === want) {
      keyToClear = verifiedRejoinOffer.key || '';
      verifiedRejoinOffer = null;
    }
    const rejoinPath = rejoinFilePathForSettings(getGameSettingsIniPath());
    removeRejoinFileEntry(rejoinPath, { room: clean, key: keyToClear, server: getActiveServerUrl() });
    if (keyToClear) {
      clearHubActiveMatch({ room: clean, seat_key: keyToClear }).catch(() => {});
    }
    return { ok: true };
  });
  ipcMain.handle('rejoin:saveActiveMatch', (event, payload) => {
    assertAuthorizedIpc(event);
    return saveHubActiveMatch(payload);
  });
  ipcMain.handle('rejoin:clearActiveMatch', (event, payload) => {
    assertAuthorizedIpc(event);
    return clearHubActiveMatch(payload);
  });
  ipcMain.handle('rejoin:launchActiveMatch', (event, options) => {
    assertAuthorizedIpc(event);
    return launchVerifiedActiveMatch(options);
  });
  ipcMain.handle('hub:loadCloudSettings', (event) => {
    assertAuthorizedIpc(event);
    return fetchCloudSettings();
  });
  ipcMain.handle('hub:saveCloudSettings', (event, patch) => {
    assertAuthorizedIpc(event);
    return saveCloudSettings(patch);
  });
  ipcMain.handle('window:requestAttention', (event) => {
    assertAuthorizedIpc(event);
    return requestWindowAttention();
  });
  ipcMain.handle('ants:start-voice-dictation', (event) => {
    assertAuthorizedIpc(event);
    return startDesktopVoiceDictation();
  });
  ipcMain.handle('hub:uploadImage', (event, rawBytes) => {
    assertAuthorizedIpc(event);
    return uploadChatImage(rawBytes);
  });
  ipcMain.handle('hub:saveChatImage', (event, imgPath, suggestedName) => {
    assertAuthorizedIpc(event);
    return saveChatImage(imgPath, suggestedName);
  });
  ipcMain.handle('hub:openAdminWindow', (event) => {
    assertAuthorizedIpc(event);
    return openAdminWindow();
  });
  ipcMain.handle('auth:loginLocal', (event, register, username, password) => {
    assertAuthorizedIpc(event);
    return loginLocal(register, username, password);
  });
  ipcMain.handle('auth:loginDiscord', (event) => {
    assertAuthorizedIpc(event);
    return loginDiscord();
  });
  ipcMain.handle('auth:logoutDiscord', (event) => {
    assertAuthorizedIpc(event);
    return logoutDiscord();
  });
  ipcMain.handle('updater:check', async (event) => {
    assertAuthorizedIpc(event);
    return runUpdateCheck({ interactive: true });
  });
  ipcMain.handle('shell:openExternal', (event, rawUrl) => {
    assertAuthorizedIpc(event);
    if (typeof rawUrl !== 'string' || !isSafeExternalUrl(rawUrl, { isPackaged: IS_PACKAGED })) {
      return { ok: false, error: 'Blocked unsafe external URL.' };
    }
    openExternalWithPrompt(rawUrl, mainWindow);
    return { ok: true };
  });
  ipcMain.handle('updater:install', (event) => {
    assertAuthorizedIpc(event);
    if (pendingManualReleaseUrl && isAllowedReleaseDownloadUrl(pendingManualReleaseUrl)) {
      shell.openExternal(pendingManualReleaseUrl);
      return { ok: true, manualDownload: true, releaseUrl: pendingManualReleaseUrl };
    }
    if (isManualMacUpdateMode()) {
      return { ok: false, error: 'No update release available.' };
    }
    const updater = getAutoUpdater();
    if (updater && app.isPackaged) {
      isQuitting = true;
      destroySystemTray();
      updater.quitAndInstall();
      return { ok: true };
    }
    return { ok: false, error: 'No downloaded update ready.' };
  });
  ipcMain.handle('window:resolveClose', (event, payload) => {
    assertAuthorizedIpc(event);
    const data = payload && typeof payload === 'object' ? payload : {};
    const decision = resolveCloseBehavior({
      isQuitting: false,
      promptAction: data.action,
      remember: Boolean(data.remember),
    });
    if (!decision.ok) {
      return { ok: false, error: 'Invalid close action.' };
    }
    if (decision.action === 'cancel') {
      return { ok: true, action: 'cancel' };
    }
    let saved = null;
    if (decision.persistCloseAction) {
      saved = saveSettings({ closeAction: decision.persistCloseAction });
    }
    if (decision.shouldHideToTray) {
      hideMainWindowToTray();
      return {
        ok: true,
        action: 'tray',
        ...(saved ? { closeAction: saved.closeAction } : {}),
      };
    }
    if (decision.shouldQuit) {
      quitApplication();
      return {
        ok: true,
        action: 'quit',
        ...(saved ? { closeAction: saved.closeAction } : {}),
      };
    }
    return { ok: true, action: decision.action };
  });
  ipcMain.handle('game:leaveOnline', (event) => {
    assertAuthorizedIpc(event);
    // Only our active multiplayer child. No process identifiers from the renderer.
    if (activeOnlineChild && !activeOnlineChild.killed) activeOnlineChild.kill();
  });
  ipcMain.handle('game:launch', (event, options) => {
    assertAuthorizedIpc(event);
    return launchGame(options);
  });
  ipcMain.handle('discord:setPresence', (event, payload) => {
    assertAuthorizedIpc(event);
    if (discordPresence) {
      discordPresence.rendererPresence(payload);
    }
    return { ok: true };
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
        isQuitting = true;
        destroySystemTray();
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
    configureSessionSecurity();
    configureMapMakerEmbedHeaders();
    configureDesktopGameWsHeaders();
    registerIpcHandlers();
    createWindow();
    ensureSystemTray();
    startCompanionServer();
    ensureDiscordRpc();
    discordClientIdDiscovery.discover().catch(() => {});
    setupDevAutoReload();
    unifiedCatalog.refreshFromServer(true).catch(() => {});

    if (powerMonitor && typeof powerMonitor.on === 'function') {
      powerMonitor.on('resume', () => notifyRendererWake('resume'));
      powerMonitor.on('unlock-screen', () => notifyRendererWake('unlock-screen'));
    }

    const initialDeepLink = extractDeepLinkFromArgv(process.argv);
    if (initialDeepLink) {
      handleDeepLinkUrl(initialDeepLink);
    }

    if (app.isPackaged) {
      runUpdateCheck({ interactive: false }).catch(() => {});
      periodicUpdateChecker = createPeriodicUpdateChecker({
        intervalMs: PERIODIC_UPDATE_CHECK_INTERVAL_MS,
        isMatchRunning: () => activeGameChild !== null,
        checkUpdate: () => runUpdateCheck({ interactive: false }),
      });
    }

    app.on('activate', () => {
      if (!mainWindow || mainWindow.isDestroyed()) {
        createWindow();
      } else {
        restoreMainWindow('activate');
      }
    });
  });

  app.on('before-quit', () => {
    isQuitting = true;
    stopPeriodicUpdateChecker();
    if (launchSplash) launchSplash.dispose();
  });

  app.on('will-quit', () => {
    isQuitting = true;
    stopPeriodicUpdateChecker();
    if (launchSplash) launchSplash.dispose();
    destroyDiscordRpc();
    destroySystemTray();
    if (companionServer) {
      try { companionServer.close(); } catch (_err) {}
      companionServer = null;
    }
  });

  app.on('window-all-closed', () => {
    if (isQuitting || (process.platform !== 'darwin' && !tray)) {
      app.quit();
    }
  });
}
