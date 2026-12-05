(function (root) {
  'use strict';

  const DEFAULT_SERVER_URL = 'https://beta.playants.org';
  const SETTINGS_STORAGE_KEY = 'ants_uncles_settings_v1';

  const DEFAULT_SETTINGS = {
    playerName: 'Player',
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

  const OFFICIAL_MAPS_FALLBACK = [
    { name: 'TREASURE.LVL', displayName: 'Treasure', path: 'TREASURE.LVL', category: 'official', previewPath: '../../web/front/preview_treasure.png' },
    { name: 'GAUNTLET.LVL', displayName: 'Gauntlet', path: 'GAUNTLET.LVL', category: 'official', previewPath: '../../web/front/preview_gauntlet.png' },
    { name: 'ISLANDS.LVL', displayName: 'Islands', path: 'ISLANDS.LVL', category: 'official', previewPath: '../../web/front/preview_islands.png' },
    { name: 'MEDIUM.LVL', displayName: 'Medium', path: 'MEDIUM.LVL', category: 'official', previewPath: '../../web/front/preview_medium.png' },
    { name: 'SMALL.LVL', displayName: 'Small', path: 'SMALL.LVL', category: 'official', previewPath: '../../web/front/preview_small.png' },
    { name: 'TINY.LVL', displayName: 'Tiny', path: 'TINY.LVL', category: 'official', previewPath: '../../web/front/preview_tiny.png' },
  ];

  function computeLobbyPool(takenCount, batchSize) {
    const size = Number.isInteger(batchSize) && batchSize > 0 ? batchSize : 50;
    const taken = typeof takenCount === 'number' && Number.isFinite(takenCount) && takenCount > 0 ? Math.floor(takenCount) : 0;
    const totalSlots = (Math.floor(taken / size) + 1) * size;
    return { totalSlots, takenCount: taken, emptySlots: totalSlots - taken };
  }

  function normalizeServerUrl(raw) {
    const text = typeof raw === 'string' && raw.trim() ? raw.trim() : DEFAULT_SERVER_URL;
    return text.replace(/\/+$/, '');
  }

  function createWebBridge() {
    const statusListeners = new Set();

    function readStoredSettings() {
      try {
        const raw = root.localStorage ? root.localStorage.getItem(SETTINGS_STORAGE_KEY) : null;
        if (!raw) return { ...DEFAULT_SETTINGS };
        const parsed = JSON.parse(raw);
        if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
          return { ...DEFAULT_SETTINGS, ...parsed };
        }
      } catch (_err) {
        // Ignore storage errors in restricted browser contexts.
      }
      return { ...DEFAULT_SETTINGS };
    }

    function writeStoredSettings(patch) {
      const next = { ...readStoredSettings(), ...(patch && typeof patch === 'object' ? patch : {}) };
      try {
        if (root.localStorage) root.localStorage.setItem(SETTINGS_STORAGE_KEY, JSON.stringify(next));
      } catch (_err) {
        // Ignore quota errors.
      }
      return next;
    }

    async function fetchJson(url, timeoutMs) {
      const controller = typeof AbortController === 'function' ? new AbortController() : null;
      const timer = controller ? setTimeout(() => controller.abort(), timeoutMs || 4000) : null;
      try {
        const res = await fetch(url, {
          method: 'GET',
          cache: 'no-store',
          headers: { Accept: 'application/json' },
          signal: controller ? controller.signal : undefined,
        });
        if (!res.ok) return { ok: false, data: null };
        return { ok: true, data: await res.json() };
      } catch (err) {
        return { ok: false, data: null, error: err && err.message ? err.message : String(err) };
      } finally {
        if (timer) clearTimeout(timer);
      }
    }

    return {
      isElectron: false,
      async getPlatformInfo() {
        const w = (root.screen && root.screen.width) || 1920;
        const h = (root.screen && root.screen.height) || 1080;
        return {
          os: 'web',
          arch: 'browser',
          displays: [{ index: 0, id: 0, label: 'Browser Viewport', width: w, height: h, scaleFactor: root.devicePixelRatio || 1, primary: true }],
          binaryPath: '',
          dataRoot: '',
          replaysDir: '',
          appVersion: '0.1.0',
          gameRunning: false,
        };
      },
      async listMaps() { return OFFICIAL_MAPS_FALLBACK.map((m) => ({ ...m })); },
      async listReplays() { return []; },
      async loadSettings() { return readStoredSettings(); },
      async saveSettings(patch) { return writeStoredSettings(patch); },
      async fetchHubState(options) {
        const settings = readStoredSettings();
        const baseUrl = normalizeServerUrl((options && options.serverUrl) || settings.serverUrl);
        const [lobbiesRes, liveRes, statsRes] = await Promise.all([
          fetchJson(`${baseUrl}/lobbies`, 4000),
          fetchJson(`${baseUrl}/live`, 4000),
          fetchJson(`${baseUrl}/stats`, 4000),
        ]);
        const online = lobbiesRes.ok || liveRes.ok || statsRes.ok;
        const lobbies = lobbiesRes.ok && lobbiesRes.data && Array.isArray(lobbiesRes.data.lobbies) ? lobbiesRes.data.lobbies : [];
        const live = liveRes.ok && liveRes.data && Array.isArray(liveRes.data.live) ? liveRes.data.live : [];
        const stats = statsRes.ok && statsRes.data && typeof statsRes.data === 'object' ? statsRes.data : null;
        return {
          online,
          serverUrl: baseUrl,
          lobbies,
          live,
          stats,
          pool: computeLobbyPool(lobbies.length + live.length, 50),
          fetchedAt: Date.now(),
          error: online ? '' : lobbiesRes.error || liveRes.error || statsRes.error || 'Offline',
        };
      },
      async launchGame(options) {
        const settings = readStoredSettings();
        const baseUrl = normalizeServerUrl((options && options.server) || settings.serverUrl);
        if (options && options.liveId) {
          const watchUrl = `${baseUrl}/play?live=${encodeURIComponent(options.liveId)}`;
          root.open(watchUrl, '_blank', 'noopener,noreferrer');
          return { ok: true, mode: 'browser', url: watchUrl };
        }
        if (options && options.joinUrl) {
          root.open(options.joinUrl, '_blank', 'noopener,noreferrer');
          return { ok: true, mode: 'browser', url: options.joinUrl };
        }
        if (options && options.room) {
          const roomUrl = `${baseUrl}/?room=${encodeURIComponent(options.room)}`;
          root.open(roomUrl, '_blank', 'noopener,noreferrer');
          return { ok: true, mode: 'browser', url: roomUrl };
        }
        const msg = 'Desktop binary launch requires the Ants & Uncles desktop client.';
        statusListeners.forEach((fn) => fn({ state: 'error', error: msg }));
        return { ok: false, error: msg };
      },
      async pickBinary() { return { canceled: true, path: '' }; },
      async loginDiscord(options) {
        const settings = readStoredSettings();
        const baseUrl = normalizeServerUrl((options && options.serverUrl) || settings.serverUrl);
        root.open(`${baseUrl}/hub/login?next=home`, '_blank', 'noopener,noreferrer');
        return { ok: true, mode: 'browser' };
      },
      async logoutDiscord(options) {
        const settings = readStoredSettings();
        const baseUrl = normalizeServerUrl((options && options.serverUrl) || settings.serverUrl);
        try {
          await fetch(`${baseUrl}/hub/logout`, { method: 'POST', credentials: 'include' });
        } catch (_err) {}
        return { ok: true };
      },
      async checkForUpdates() { return { ok: true, status: 'dev', version: '0.1.0' }; },
      async installUpdate() { return { ok: false, error: 'Desktop updates require the installed client.' }; },
      onUpdaterStatus() { return () => {}; },
      onGameStatus(callback) {
        if (typeof callback !== 'function') return () => {};
        statusListeners.add(callback);
        return () => statusListeners.delete(callback);
      },
      windowControl() {},
    };
  }

  function createElectronAdapter(bridge) {
    return {
      isElectron: true,
      getPlatformInfo: () => bridge.getPlatformInfo(),
      listMaps: () => bridge.listMaps(),
      listReplays: () => bridge.listReplays(),
      loadSettings: () => bridge.loadSettings(),
      saveSettings: (patch) => bridge.saveSettings(patch),
      fetchHubState: (options) => bridge.fetchHubState(options),
      loginDiscord: (options) => (typeof bridge.loginDiscord === 'function' ? bridge.loginDiscord(options) : Promise.resolve({ ok: false })),
      logoutDiscord: (options) => (typeof bridge.logoutDiscord === 'function' ? bridge.logoutDiscord(options) : Promise.resolve({ ok: false })),
      checkForUpdates: () => (typeof bridge.checkForUpdates === 'function' ? bridge.checkForUpdates() : Promise.resolve({ ok: true, status: 'dev' })),
      installUpdate: () => (typeof bridge.installUpdate === 'function' ? bridge.installUpdate() : Promise.resolve({ ok: false })),
      onUpdaterStatus: (callback) => (typeof bridge.onUpdaterStatus === 'function' ? bridge.onUpdaterStatus(callback) : () => {}),
      launchGame: (options) => bridge.launchGame(options),
      pickBinary: () => bridge.pickBinary(),
      onGameStatus: (callback) => bridge.onGameStatus(callback),
      windowControl: (action) => (typeof bridge.windowControl === 'function' ? bridge.windowControl(action) : undefined),
    };
  }

  const hasElectronBridge = typeof root.antsBridge === 'object' && root.antsBridge !== null && typeof root.antsBridge.getPlatformInfo === 'function';
  const adapter = hasElectronBridge ? createElectronAdapter(root.antsBridge) : createWebBridge();
  adapter.computeLobbyPool = computeLobbyPool;
  adapter.normalizeServerUrl = normalizeServerUrl;
  adapter.DEFAULT_SETTINGS = { ...DEFAULT_SETTINGS };

  root.AntsPlatform = adapter;
})(window);
