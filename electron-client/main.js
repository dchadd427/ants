'use strict';

const path = require('path');
const fs = require('fs');
const os = require('os');
const { spawn } = require('child_process');
const { app, BrowserWindow, ipcMain, dialog, screen, session } = require('electron');
const { computeLobbyPool, DEFAULT_BATCH_SIZE } = require('./src/lobby_pool');
const { loadGameSettingsIni, saveGameSettingsIni } = require('./src/settings_ini');

const REPO_ROOT = path.resolve(__dirname, '..');
const ICON_PATH = path.join(REPO_ROOT, 'assets', 'ui_3d', 'app_icon_3d.png');
const DEFAULT_SERVER_URL = 'https://beta.playants.org';
const FETCH_TIMEOUT_MS = 4000;

const IS_DEV_SERVER =
  process.env.ANTS_DEV_MODE === '1' &&
  typeof process.env.ANTS_SERVER_URL === 'string' &&
  process.env.ANTS_SERVER_URL.trim().length > 0;

const DEFAULT_SETTINGS = {
  playerName: 'Player',
  usernameConfigured: false,
  lobbyViewMode: 'list',
  gameBinaryPath: '',
  displayMode: 'fullscreen',
  resolution: '1920x1080',
  displayIndex: 0,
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

let mainWindow = null;
let activeGameChild = null;
let authWindow = null;
let autoUpdaterInstance = null;
let updaterWired = false;
const devWatchers = [];

function normalizeServerUrl(raw) {
  const text = typeof raw === 'string' && raw.trim() ? raw.trim() : DEFAULT_SERVER_URL;
  return text.replace(/\/+$/, '');
}

function getActiveServerUrl() {
  return normalizeServerUrl(IS_DEV_SERVER ? process.env.ANTS_SERVER_URL : DEFAULT_SERVER_URL);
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

function listMaps() {
  const results = [];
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
      const previewFile = OFFICIAL_PREVIEW_MAP[lower] || '';
      const previewAbs = previewFile
        ? path.join(REPO_ROOT, 'web', 'front', previewFile)
        : '';
      results.push({
        name: entry.name,
        displayName: formatMapDisplayName(entry.name),
        path: path.join(dirPath, entry.name),
        category,
        previewPath: isExistingFile(previewAbs) ? previewAbs : '',
      });
    }
  };

  scanDir(path.join(REPO_ROOT, 'Original-Ants', 'Maps'), 'official');
  scanDir(path.join(REPO_ROOT, 'Community-Maps'), 'community');

  const officialOrder = ['treasure.lvl', 'gauntlet.lvl', 'islands.lvl', 'medium.lvl', 'small.lvl', 'tiny.lvl'];
  results.sort((a, b) => {
    if (a.category !== b.category) return a.category === 'official' ? -1 : 1;
    if (a.category === 'official') {
      const ia = officialOrder.indexOf(a.name.toLowerCase());
      const ib = officialOrder.indexOf(b.name.toLowerCase());
      if (ia !== -1 || ib !== -1) {
        return (ia === -1 ? 999 : ia) - (ib === -1 ? 999 : ib);
      }
    }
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
  const pool = computeLobbyPool(takenCount, DEFAULT_BATCH_SIZE);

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

async function fetchMatchHistory(options) {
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

function buildGameArgs(options, settings) {
  const opts = options && typeof options === 'object' ? options : {};
  const args = [];

  if (typeof opts.replay === 'string' && opts.replay.trim()) {
    args.push('--replay', opts.replay.trim());
    if (opts.replayLive === true) args.push('--replay-live');
  } else {
    if (typeof opts.map === 'string' && opts.map.trim()) {
      args.push('--map', opts.map.trim());
    }
    if (typeof opts.player === 'number' && Number.isInteger(opts.player) && opts.player >= 0 && opts.player <= 3) {
      args.push('--player', String(opts.player));
    }
    if (opts.alone === true) {
      args.push('--alone');
    } else if (Array.isArray(opts.bots)) {
      for (const bot of opts.bots) {
        if (typeof bot === 'string' && bot.trim()) {
          args.push('--bot', bot.trim());
        } else if (bot && typeof bot === 'object' && Number.isInteger(bot.seat)) {
          const spec = bot.level ? `${bot.seat}:${bot.level}` : String(bot.seat);
          args.push('--bot', spec);
        }
      }
    }
    if (typeof opts.teams === 'string' && opts.teams.trim()) {
      args.push('--teams', opts.teams.trim());
    }
    if (typeof opts.gameMode === 'string' && opts.gameMode.trim()) {
      args.push('--game-mode', opts.gameMode.trim());
    }
    const countdown =
      typeof opts.startCardSeconds === 'number'
        ? opts.startCardSeconds
        : settings.startCardSeconds;
    if (Number.isInteger(countdown) && countdown >= 0 && countdown <= 60) {
      args.push('--start-card-seconds', String(countdown));
    }
  }

  const playerName =
    typeof opts.name === 'string' && opts.name.trim()
      ? opts.name.trim()
      : settings.playerName;
  if (playerName) {
    args.push('--name', playerName);
  }

  if (typeof opts.server === 'string' && opts.server.trim()) {
    args.push('--server', opts.server.trim());
  }
  if (typeof opts.joinUrl === 'string' && opts.joinUrl.trim()) {
    args.push('--join-url', opts.joinUrl.trim());
  }
  if (typeof opts.room === 'string' && opts.room.trim()) {
    args.push('--room', opts.room.trim());
  }
  if (typeof opts.seat === 'number' && Number.isInteger(opts.seat) && opts.seat >= 0 && opts.seat <= 3) {
    args.push('--seat', String(opts.seat));
  }
  if (typeof opts.token === 'string' && opts.token.trim()) {
    args.push('--token', opts.token.trim());
  }

  // Always launch in 3D mode with Modern HUD.
  args.push('--view', '3d');
  args.push('--hud-art', 'new');

  const wantFullscreen =
    opts.fullscreen === true
      ? true
      : opts.windowed === true
      ? false
      : settings.displayMode !== 'windowed';

  if (wantFullscreen) {
    args.push('--fullscreen');
  } else {
    args.push('--windowed');
    const winSize = opts.windowSize || settings.resolution;
    if (typeof winSize === 'string' && /^\d{3,5}[x,]\d{3,5}$/i.test(winSize.trim())) {
      args.push('--window-size', winSize.trim().toLowerCase());
    }
  }

  const displayIdx =
    typeof opts.display === 'number' ? opts.display : settings.displayIndex;
  if (Number.isInteger(displayIdx) && displayIdx >= 0) {
    args.push('--display', String(displayIdx));
  }

  const showFps = typeof opts.showFps === 'boolean' ? opts.showFps : Boolean(settings.showFps);
  args.push('--show-fps', showFps ? 'on' : 'off');

  const showPing = typeof opts.showPing === 'boolean' ? opts.showPing : Boolean(settings.showPing);
  args.push('--show-ping', showPing ? 'on' : 'off');

  return args;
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
  let tempReplayPath = '';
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

  const args = buildGameArgs(opts, settings);
  const autoMinimize =
    typeof opts.autoMinimize === 'boolean'
      ? opts.autoMinimize
      : settings.autoMinimizeOnLaunch !== false;

  let child;
  try {
    child = spawn(binaryPath, args, {
      cwd: REPO_ROOT,
      detached: false,
      stdio: 'ignore',
      windowsHide: false,
    });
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
    sendGameStatus({
      state: 'exited',
      code: code === null ? 0 : code,
      signal: signal || null,
    });
  });

  return { ok: true, pid: child.pid, binaryPath, args };
}

function getPlatformInfo() {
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

  return {
    os: process.platform,
    arch: process.arch,
    displays,
    binaryPath: findGameBinary(settings.gameBinaryPath),
    dataRoot: REPO_ROOT,
    settingsIniPath: getGameSettingsIniPath(),
    serverUrl: getActiveServerUrl(),
    devMode: IS_DEV_SERVER,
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

async function hasHubAuthCookie(baseUrl) {
  try {
    const cookies = await session.defaultSession.cookies.get({ url: baseUrl });
    return cookies.some((c) => c && (c.name === '__Host-ants_hub' || c.name === 'ants_hub'));
  } catch (_err) {
    return false;
  }
}

function loginDiscord() {
  const baseUrl = getActiveServerUrl();
  let targetOrigin = '';
  try {
    targetOrigin = new URL(baseUrl).origin;
  } catch (_err) {
    return Promise.resolve({ ok: false, error: 'Invalid server URL.' });
  }

  if (authWindow && !authWindow.isDestroyed()) {
    authWindow.focus();
    return Promise.resolve({ ok: false, error: 'Sign-in window is already open.' });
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
        finish({ ok: true });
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
        finish(authed ? { ok: true } : { ok: false, canceled: true });
      }
    });

    authWindow.loadURL(`${baseUrl}/hub/login?next=home`).catch((err) => {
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

function registerIpcHandlers() {
  ipcMain.handle('platform:info', () => getPlatformInfo());
  ipcMain.handle('maps:list', () => listMaps());
  ipcMain.handle('history:fetch', (_event, options) => fetchMatchHistory(options));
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
  app.on('second-instance', () => {
    restoreMainWindow();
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
        app.relaunch();
        app.exit(0);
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
    registerIpcHandlers();
    createWindow();
    setupDevAutoReload();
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

  app.on('window-all-closed', () => {
    if (process.platform !== 'darwin') {
      app.quit();
    }
  });
}
