'use strict';

const fs = require('fs');
const path = require('path');

const SPLASH_WIDTH = 480;
const SPLASH_HEIGHT = 310;
const DEFAULT_READY_FALLBACK_MS = 2600;
const DEFAULT_FADE_OUT_MS = 320;
const DEFAULT_MAX_TIMEOUT_MS = 12000;
const DEFAULT_FIRST_PAINT_WAIT_MS = 220;
const DEFAULT_DID_LOAD_REVEAL_MS = 48;

const MODE_LABELS = Object.freeze({
  online: 'ONLINE MATCH',
  local: 'LOCAL MATCH',
  spectate: 'SPECTATING',
  replay: 'REPLAY',
  tutorial: 'TUTORIAL',
});

function formatLaunchMapName(rawMap, launchKind) {
  if (launchKind === 'tutorial') {
    return 'Interactive Tutorial';
  }
  const raw = typeof rawMap === 'string' ? rawMap.trim() : '';
  if (!raw) return 'Ants & Uncles';
  // Strip directory prefixes (Windows or POSIX) and .lvl extension.
  const base = path.win32.basename(raw).replace(/\.lvl$/i, '').trim();
  if (!base) return 'Ants & Uncles';
  const cleaned = base.replace(/[_-]+/g, ' ').replace(/\s+/g, ' ').trim();
  if (cleaned === cleaned.toUpperCase()) {
    return cleaned.toLowerCase().replace(/(^|\s)([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
  }
  return cleaned;
}

function formatLaunchModeLabel(launchKind) {
  const key = typeof launchKind === 'string' ? launchKind.trim().toLowerCase() : '';
  return MODE_LABELS[key] || 'MATCH';
}

function formatLaunchStatus(mapName, launchKind) {
  const cleanMap = typeof mapName === 'string' && mapName.trim() ? mapName.trim() : 'Ants & Uncles';
  const key = typeof launchKind === 'string' ? launchKind.trim().toLowerCase() : '';
  if (key === 'spectate') return `Starting ${cleanMap} live stream...`;
  if (key === 'replay') return `Loading ${cleanMap} replay...`;
  return `Starting ${cleanMap}...`;
}

function clampProgress(value, fallback) {
  if (typeof value !== 'number' || !Number.isFinite(value)) {
    return typeof fallback === 'number' ? fallback : 0;
  }
  return Math.max(0, Math.min(100, Math.round(value)));
}

function isGameReadyLine(rawLine) {
  const line = String(rawLine || '').trim();
  return /^\[ANTS_WINDOW_READY\]\s*$/i.test(line);
}

function computeSplashBounds(workArea, width = SPLASH_WIDTH, height = SPLASH_HEIGHT) {
  const area = workArea && typeof workArea === 'object' ? workArea : {};
  const ax = typeof area.x === 'number' && Number.isFinite(area.x) ? area.x : 0;
  const ay = typeof area.y === 'number' && Number.isFinite(area.y) ? area.y : 0;
  const aw = typeof area.width === 'number' && Number.isFinite(area.width) && area.width > 0 ? area.width : 1280;
  const ah = typeof area.height === 'number' && Number.isFinite(area.height) && area.height > 0 ? area.height : 720;
  const x = Math.round(ax + (aw - width) / 2);
  const y = Math.round(ay + (ah - height) / 2);
  return { x, y, width, height };
}

function resolveTargetDisplayWorkArea(screenApi, displayIndex) {
  if (!screenApi || typeof screenApi !== 'object') return null;
  try {
    const displays = typeof screenApi.getAllDisplays === 'function' ? screenApi.getAllDisplays() : [];
    const idx = Number.isInteger(displayIndex) && displayIndex >= 0 ? displayIndex : 0;
    if (Array.isArray(displays) && displays.length > 0) {
      const picked = displays[idx] || displays[0];
      if (picked && picked.workArea) return picked.workArea;
      if (picked && picked.bounds) return picked.bounds;
    }
    if (typeof screenApi.getPrimaryDisplay === 'function') {
      const primary = screenApi.getPrimaryDisplay();
      if (primary && primary.workArea) return primary.workArea;
      if (primary && primary.bounds) return primary.bounds;
    }
  } catch (_err) {}
  return null;
}

function createLaunchSplashController(deps) {
  const cfg = deps && typeof deps === 'object' ? deps : {};
  const BrowserWindowCtor = cfg.BrowserWindow;
  const screenApi = cfg.screen || null;
  const splashHtmlPath = cfg.splashHtmlPath || path.join(__dirname, '..', 'renderer', 'launch_splash.html');
  const splashPreloadPath = cfg.splashPreloadPath || path.join(__dirname, 'launch_splash_preload.js');
  const splashLogoPath =
    cfg.splashLogoPath || path.resolve(__dirname, '..', '..', 'assets', 'ui_3d', 'ants_logo.png');
  const readyFallbackMs =
    typeof cfg.readyFallbackMs === 'number' && cfg.readyFallbackMs >= 0
      ? cfg.readyFallbackMs
      : DEFAULT_READY_FALLBACK_MS;
  const fadeOutMs =
    typeof cfg.fadeOutMs === 'number' && cfg.fadeOutMs >= 0 ? cfg.fadeOutMs : DEFAULT_FADE_OUT_MS;
  const maxTimeoutMs =
    typeof cfg.maxTimeoutMs === 'number' && cfg.maxTimeoutMs >= 0
      ? cfg.maxTimeoutMs
      : DEFAULT_MAX_TIMEOUT_MS;
  const firstPaintWaitMs =
    typeof cfg.firstPaintWaitMs === 'number' && cfg.firstPaintWaitMs >= 0
      ? cfg.firstPaintWaitMs
      : DEFAULT_FIRST_PAINT_WAIT_MS;
  const didLoadRevealMs =
    typeof cfg.didLoadRevealMs === 'number' && cfg.didLoadRevealMs >= 0
      ? cfg.didLoadRevealMs
      : DEFAULT_DID_LOAD_REVEAL_MS;
  const setTimer = typeof cfg.setTimeout === 'function' ? cfg.setTimeout : setTimeout;
  const clearTimer = typeof cfg.clearTimeout === 'function' ? cfg.clearTimeout : clearTimeout;
  const onStateChange = typeof cfg.onStateChange === 'function' ? cfg.onStateChange : null;

  let splashWindow = null;
  let readyFallbackTimer = null;
  let fadeOutTimer = null;
  let maxTimeoutTimer = null;
  let didLoadRevealTimer = null;
  let windowLoaded = false;
  let windowShown = false;
  let cachedLogoDataUri = null;
  let paintWaitResolvers = [];

  function getLogoDataUri() {
    if (cachedLogoDataUri !== null) return cachedLogoDataUri;
    try {
      if (splashLogoPath && fs.existsSync(splashLogoPath)) {
        const bytes = fs.readFileSync(splashLogoPath);
        if (bytes && bytes.length > 0 && bytes.length <= 1024 * 1024) {
          cachedLogoDataUri = `data:image/png;base64,${bytes.toString('base64')}`;
          return cachedLogoDataUri;
        }
      }
    } catch (_err) {}
    cachedLogoDataUri = '';
    return cachedLogoDataUri;
  }

  function resolvePaintWaiters() {
    if (!paintWaitResolvers.length) return;
    const pending = paintWaitResolvers.slice();
    paintWaitResolvers = [];
    for (const fn of pending) {
      try {
        fn();
      } catch (_err) {}
    }
  }

  const state = {
    visible: false,
    phase: 'idle',
    launchKind: '',
    mapName: '',
    modeLabel: '',
    status: '',
    progress: 0,
    fadingOut: false,
    lastHideReason: '',
  };

  function clearAllTimers() {
    if (readyFallbackTimer !== null) {
      clearTimer(readyFallbackTimer);
      readyFallbackTimer = null;
    }
    if (fadeOutTimer !== null) {
      clearTimer(fadeOutTimer);
      fadeOutTimer = null;
    }
    if (maxTimeoutTimer !== null) {
      clearTimer(maxTimeoutTimer);
      maxTimeoutTimer = null;
    }
    if (didLoadRevealTimer !== null) {
      clearTimer(didLoadRevealTimer);
      didLoadRevealTimer = null;
    }
  }

  function snapshot() {
    return { ...state };
  }

  function notifyChange() {
    if (onStateChange) {
      try {
        onStateChange(snapshot());
      } catch (_err) {}
    }
  }

  function pushToWindow() {
    if (!splashWindow || (typeof splashWindow.isDestroyed === 'function' && splashWindow.isDestroyed())) {
      return;
    }
    const wc = splashWindow.webContents;
    if (!wc || (typeof wc.isDestroyed === 'function' && wc.isDestroyed())) {
      return;
    }
    if (typeof wc.send === 'function') {
      try {
        const logoSrc = getLogoDataUri();
        wc.send('splash:update', {
          mapName: state.mapName,
          modeLabel: state.modeLabel,
          launchKind: state.launchKind,
          status: state.status,
          progress: state.progress,
          fadingOut: state.fadingOut,
          ...(logoSrc ? { logoSrc } : {}),
        });
      } catch (_err) {}
    }
  }

  function revealActiveWindow() {
    if (didLoadRevealTimer !== null) {
      clearTimer(didLoadRevealTimer);
      didLoadRevealTimer = null;
    }
    const win = splashWindow;
    if (!win || !state.visible || (typeof win.isDestroyed === 'function' && win.isDestroyed())) {
      resolvePaintWaiters();
      return false;
    }
    if (!windowShown) {
      windowShown = true;
      try {
        if (typeof win.showInactive === 'function') {
          win.showInactive();
        } else if (typeof win.show === 'function') {
          win.show();
        }
      } catch (_err) {}
      if (typeof win.setIgnoreMouseEvents === 'function') {
        try { win.setIgnoreMouseEvents(true); } catch (_err) {}
      }
      if (typeof win.setAlwaysOnTop === 'function') {
        try { win.setAlwaysOnTop(true, 'screen-saver'); } catch (_err) {}
      }
    }
    resolvePaintWaiters();
    return true;
  }

  function destroyWindowNow() {
    const win = splashWindow;
    splashWindow = null;
    windowLoaded = false;
    windowShown = false;
    resolvePaintWaiters();
    if (!win) return;
    try {
      if (typeof win.isDestroyed !== 'function' || !win.isDestroyed()) {
        if (typeof win.destroy === 'function') {
          win.destroy();
        } else if (typeof win.close === 'function') {
          win.close();
        }
      }
    } catch (_err) {}
  }

  function hide(reason) {
    clearAllTimers();
    const wasVisible = state.visible || splashWindow !== null;
    destroyWindowNow();
    state.visible = false;
    state.phase = 'idle';
    state.fadingOut = false;
    state.lastHideReason = typeof reason === 'string' && reason ? reason : 'hidden';
    if (wasVisible) {
      notifyChange();
    }
    return snapshot();
  }

  function show(options) {
    const opts = options && typeof options === 'object' ? options : {};
    clearAllTimers();
    destroyWindowNow();

    const launchKind = typeof opts.launchKind === 'string' ? opts.launchKind.trim().toLowerCase() : 'local';
    state.launchKind = launchKind;
    state.mapName = formatLaunchMapName(opts.mapName || opts.map, launchKind);
    state.modeLabel = formatLaunchModeLabel(launchKind);
    state.status =
      typeof opts.status === 'string' && opts.status.trim()
        ? opts.status.trim()
        : formatLaunchStatus(state.mapName, launchKind);
    state.progress = clampProgress(opts.progress, 15);
    state.fadingOut = false;
    state.visible = true;
    state.phase = 'showing';
    state.lastHideReason = '';

    if (typeof BrowserWindowCtor === 'function') {
      const workArea = resolveTargetDisplayWorkArea(screenApi, opts.displayIndex);
      const bounds = computeSplashBounds(workArea, SPLASH_WIDTH, SPLASH_HEIGHT);
      try {
        // Keep hidden (`show: false`) until Chromium finishes painting (`ready-to-show`) so
        // Windows DWM never flashes an unpainted solid `#080d14` black box (#479), and disable
        // Windows `WS_THICKFRAME` / non-client border chrome (`thickFrame: false`, `useContentSize: true`)
        // so the splash card fills the window 100% edge-to-edge with zero outer border ring.
        const win = new BrowserWindowCtor({
          width: bounds.width,
          height: bounds.height,
          x: bounds.x,
          y: bounds.y,
          useContentSize: true,
          frame: false,
          thickFrame: false,
          roundedCorners: false,
          autoHideMenuBar: true,
          transparent: false,
          backgroundColor: '#080d14',
          resizable: false,
          movable: false,
          minimizable: false,
          maximizable: false,
          fullscreenable: false,
          skipTaskbar: true,
          alwaysOnTop: true,
          focusable: false,
          show: false,
          hasShadow: false,
          webPreferences: {
            preload: splashPreloadPath,
            contextIsolation: true,
            nodeIntegration: false,
            sandbox: true,
            webSecurity: true,
            allowRunningInsecureContent: false,
            webviewTag: false,
            zoomFactor: 1,
            backgroundThrottling: false,
            paintWhenInitiallyHidden: true,
          },
        });
        splashWindow = win;
        win.webContents.on('will-navigate', (event) => event.preventDefault());
        win.webContents.on('will-redirect', (event) => event.preventDefault());
        win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
        windowLoaded = false;
        windowShown = false;

        if (typeof win.setMenuBarVisibility === 'function') {
          try { win.setMenuBarVisibility(false); } catch (_err) {}
        }
        if (typeof win.setContentSize === 'function') {
          try { win.setContentSize(bounds.width, bounds.height); } catch (_err) {}
        }
        if (typeof win.setIgnoreMouseEvents === 'function') {
          try { win.setIgnoreMouseEvents(true); } catch (_err) {}
        }
        if (typeof win.setAlwaysOnTop === 'function') {
          try { win.setAlwaysOnTop(true, 'screen-saver'); } catch (_err) {}
        }

        const onReadyToShow = () => {
          if (splashWindow !== win) return;
          revealActiveWindow();
        };
        if (typeof win.once === 'function') {
          win.once('ready-to-show', onReadyToShow);
        } else if (typeof win.on === 'function') {
          win.on('ready-to-show', onReadyToShow);
        }

        const wc = win.webContents;
        if (wc && typeof wc.setZoomFactor === 'function') {
          try { wc.setZoomFactor(1); } catch (_err) {}
        }
        if (wc && typeof wc.on === 'function') {
          wc.on('did-finish-load', () => {
            if (splashWindow !== win) return;
            windowLoaded = true;
            pushToWindow();
            if (!windowShown) {
              if (didLoadRevealMs <= 0) {
                revealActiveWindow();
              } else if (didLoadRevealTimer === null) {
                didLoadRevealTimer = setTimer(() => {
                  didLoadRevealTimer = null;
                  if (splashWindow === win && !windowShown) {
                    revealActiveWindow();
                  }
                }, didLoadRevealMs);
              }
            }
          });
        }
        if (typeof win.on === 'function') {
          win.on('closed', () => {
            if (splashWindow === win) {
              splashWindow = null;
              windowLoaded = false;
              windowShown = false;
              resolvePaintWaiters();
            }
          });
        }

        const query = {
          map: state.mapName,
          mode: state.modeLabel,
          status: state.status,
          progress: String(state.progress),
        };
        if (typeof win.loadFile === 'function') {
          const maybePromise = win.loadFile(splashHtmlPath, { query });
          if (maybePromise && typeof maybePromise.catch === 'function') {
            maybePromise.catch(() => {});
          }
        }
      } catch (_err) {
        splashWindow = null;
      }
    }

    if (maxTimeoutMs > 0) {
      maxTimeoutTimer = setTimer(() => {
        maxTimeoutTimer = null;
        if (state.visible) {
          hide('timeout');
        }
      }, maxTimeoutMs);
    }

    notifyChange();
    return snapshot();
  }

  function update(patch) {
    if (!state.visible || state.phase === 'idle') return snapshot();
    const p = patch && typeof patch === 'object' ? patch : {};
    if (typeof p.launchKind === 'string' && p.launchKind.trim()) {
      state.launchKind = p.launchKind.trim().toLowerCase();
      state.modeLabel = formatLaunchModeLabel(state.launchKind);
    }
    if (typeof p.mapName === 'string' && p.mapName.trim()) {
      state.mapName = formatLaunchMapName(p.mapName, state.launchKind);
    }
    if (typeof p.status === 'string' && p.status.trim()) {
      state.status = p.status.trim();
    }
    if (typeof p.progress === 'number' && Number.isFinite(p.progress)) {
      state.progress = clampProgress(p.progress, state.progress);
    }
    if (windowLoaded || splashWindow) {
      pushToWindow();
    }
    notifyChange();
    return snapshot();
  }

  function markReady(statusText) {
    if (!state.visible || state.phase === 'idle' || state.phase === 'ready') {
      return snapshot();
    }
    if (readyFallbackTimer !== null) {
      clearTimer(readyFallbackTimer);
      readyFallbackTimer = null;
    }
    if (maxTimeoutTimer !== null) {
      clearTimer(maxTimeoutTimer);
      maxTimeoutTimer = null;
    }
    state.phase = 'ready';
    state.progress = 100;
    state.status = typeof statusText === 'string' && statusText.trim() ? statusText.trim() : 'Match ready!';
    state.fadingOut = true;
    pushToWindow();
    notifyChange();

    if (fadeOutMs <= 0) {
      return hide('ready');
    }

    fadeOutTimer = setTimer(() => {
      fadeOutTimer = null;
      hide('ready');
    }, fadeOutMs);

    return snapshot();
  }

  function scheduleReadyFallback(delayMs) {
    if (!state.visible || state.phase !== 'showing') return;
    if (readyFallbackTimer !== null) {
      clearTimer(readyFallbackTimer);
      readyFallbackTimer = null;
    }
    const ms = typeof delayMs === 'number' && delayMs >= 0 ? delayMs : readyFallbackMs;
    readyFallbackTimer = setTimer(() => {
      readyFallbackTimer = null;
      markReady();
    }, ms);
  }

  function waitForFirstPaint(maxWaitMs) {
    if (!state.visible || !splashWindow || windowShown) {
      return Promise.resolve(windowShown);
    }
    if (typeof splashWindow.isDestroyed === 'function' && splashWindow.isDestroyed()) {
      return Promise.resolve(false);
    }
    const capMs =
      typeof maxWaitMs === 'number' && Number.isFinite(maxWaitMs) && maxWaitMs >= 0
        ? maxWaitMs
        : firstPaintWaitMs;
    if (capMs <= 0) {
      return Promise.resolve(windowShown);
    }
    return new Promise((resolve) => {
      let settled = false;
      let timerId = null;
      const done = () => {
        if (settled) return;
        settled = true;
        if (timerId !== null) {
          clearTimer(timerId);
          timerId = null;
        }
        resolve(windowShown);
      };
      paintWaitResolvers.push(done);
      timerId = setTimer(() => {
        timerId = null;
        const idx = paintWaitResolvers.indexOf(done);
        if (idx !== -1) paintWaitResolvers.splice(idx, 1);
        if (windowLoaded && !windowShown && splashWindow) {
          revealActiveWindow();
        }
        done();
      }, capMs);
    });
  }

  function dispose() {
    return hide('dispose');
  }

  return {
    show,
    update,
    markReady,
    scheduleReadyFallback,
    waitForFirstPaint,
    hide,
    dispose,
    getState: snapshot,
    getWindow: () => splashWindow,
    isWindowShown: () => windowShown,
  };
}

module.exports = {
  SPLASH_WIDTH,
  SPLASH_HEIGHT,
  DEFAULT_READY_FALLBACK_MS,
  DEFAULT_FADE_OUT_MS,
  DEFAULT_MAX_TIMEOUT_MS,
  DEFAULT_FIRST_PAINT_WAIT_MS,
  DEFAULT_DID_LOAD_REVEAL_MS,
  formatLaunchMapName,
  formatLaunchModeLabel,
  formatLaunchStatus,
  isGameReadyLine,
  computeSplashBounds,
  createLaunchSplashController,
};
