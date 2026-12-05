'use strict';

const path = require('path');
const fs = require('fs');
const os = require('os');
const { spawn } = require('child_process');
const { app, BrowserWindow, ipcMain, dialog, screen } = require('electron');
const { computeLobbyPool } = require('./src/lobby_pool');

const REPO_ROOT = path.resolve(__dirname, '..');
const ICON_PATH = path.join(REPO_ROOT, 'assets', 'ui_3d', 'app_icon_3d.png');
const DEFAULT_SERVER_URL = 'https://beta.playants.org';
const FETCH_TIMEOUT_MS = 4000;

const DEFAULT_SETTINGS = {
  playerName: (() => {
    try {
      return os.userInfo().username || 'Player';
    } catch (_err) {
      return 'Player';
    }
  })(),
  serverUrl: DEFAULT_SERVER_URL,
  gameBinaryPath: '',
  displayMode: 'fullscreen',
  resolution: '1920x1080',
  displayIndex: 0,
  viewMode: '3d',
  hudArt: 'new',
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

function isExistingFile(filePath) {
  if (!filePath || typeof filePath !== 'string') return false;
  try {
    return fs.statSync(filePath).isFile();
  } catch (_err) {
    return false;
  }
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
  return { ...DEFAULT_SETTINGS, ...stored };
}

function saveSettings(patch) {
  const current = loadSettings();
  const next =
    patch && typeof patch === 'object' && !Array.isArray(patch)
      ? { ...current, ...patch }
      : current;
  const filePath = getSettingsPath();
  fs.mkdirSync(path.dirname(filePath), { recursive: true });
  fs.writeFileSync(filePath, JSON.stringify(next, null, 2), 'utf8');
  return next;
}

function findGameBinary(configuredPath) {
  if (isExistingFile(configuredPath)) {
    return path.resolve(configuredPath);
  }

  const winCandidates = [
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

function listReplays() {
  const prefDir = getSdlPrefDir();
  const dirs = [path.join(prefDir, 'replays'), prefDir];
  const seen = new Set();
  const replays = [];

  for (const dirPath of dirs) {
    if (!fs.existsSync(dirPath)) continue;
    let entries = [];
    try {
      entries = fs.readdirSync(dirPath, { withFileTypes: true });
    } catch (_err) {
      continue;
    }
    for (const entry of entries) {
      if (!entry.isFile() || !/\.antsrep$/i.test(entry.name)) continue;
      const fullPath = path.join(dirPath, entry.name);
      if (seen.has(fullPath)) continue;
      seen.add(fullPath);
      try {
        const stat = fs.statSync(fullPath);
        replays.push({
          name: entry.name,
          displayName: entry.name.replace(/\.antsrep$/i, ''),
          path: fullPath,
          size: stat.size,
          mtimeMs: stat.mtimeMs,
        });
      } catch (_err) {
        // Skip unreadable entries
      }
    }
  }

  replays.sort((a, b) => b.mtimeMs - a.mtimeMs);
  return replays;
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

function normalizeServerUrl(raw) {
  const text = typeof raw === 'string' && raw.trim() ? raw.trim() : DEFAULT_SERVER_URL;
  return text.replace(/\/+$/, '');
}

async function fetchHubState(options) {
  const settings = loadSettings();
  const baseUrl = normalizeServerUrl((options && options.serverUrl) || settings.serverUrl);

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
  const pool = computeLobbyPool(takenCount, 50);

  return {
    online,
    serverUrl: baseUrl,
    lobbies,
    live,
    stats,
    pool,
    fetchedAt: Date.now(),
    error: online ? '' : lobbiesRes.error || liveRes.error || statsRes.error || 'Offline',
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

  const viewMode = opts.view || settings.viewMode || '3d';
  if (viewMode === '3d' || viewMode === '2d') {
    args.push('--view', viewMode);
  }

  const hudArt = opts.hudArt || settings.hudArt;
  if (hudArt === 'new' || hudArt === 'classic') {
    args.push('--hud-art', hudArt);
  }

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

function launchGame(options) {
  if (activeGameChild) {
    return { ok: false, error: 'A game instance is already running.' };
  }

  const settings = loadSettings();
  const binaryPath = findGameBinary(settings.gameBinaryPath);
  if (!binaryPath) {
    return {
      ok: false,
      error: 'Game executable not found. Configure its path in Settings.',
    };
  }

  const args = buildGameArgs(options, settings);
  const autoMinimize =
    options && typeof options.autoMinimize === 'boolean'
      ? options.autoMinimize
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
    const message = err && err.message ? err.message : String(err);
    sendGameStatus({ state: 'error', error: message });
    return { ok: false, error: message };
  }

  activeGameChild = child;
  sendGameStatus({ state: 'running', pid: child.pid, binaryPath, args });

  if (autoMinimize && mainWindow && !mainWindow.isDestroyed()) {
    mainWindow.minimize();
  }

  child.on('error', (err) => {
    activeGameChild = null;
    restoreMainWindow();
    sendGameStatus({
      state: 'error',
      error: err && err.message ? err.message : String(err),
    });
  });

  child.on('exit', (code, signal) => {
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
    replaysDir: path.join(getSdlPrefDir(), 'replays'),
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

function registerIpcHandlers() {
  ipcMain.handle('platform:info', () => getPlatformInfo());
  ipcMain.handle('maps:list', () => listMaps());
  ipcMain.handle('replays:list', () => listReplays());
  ipcMain.handle('settings:load', () => loadSettings());
  ipcMain.handle('settings:save', (_event, patch) => saveSettings(patch));
  ipcMain.handle('hub:fetchState', (_event, options) => fetchHubState(options));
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

  app.whenReady().then(() => {
    registerIpcHandlers();
    createWindow();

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
