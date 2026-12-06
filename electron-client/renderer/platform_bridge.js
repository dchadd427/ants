(function (root) {
  'use strict';

  const DEFAULT_SERVER_URL = 'https://beta.playants.org';
  const IS_HTTP_ORIGIN = Boolean(root.location && /^https?:$/i.test(root.location.protocol) && root.location.origin);
  const WEB_SERVER_URL = IS_HTTP_ORIGIN ? root.location.origin.replace(/\/+$/, '') : DEFAULT_SERVER_URL;
  const IS_LOCAL_WEB_DEV = IS_HTTP_ORIGIN && /^(127\.0\.0\.1|localhost)$/i.test(root.location.hostname || '');
  const SETTINGS_STORAGE_KEY = 'ants_uncles_settings_v2';
  const GAME_SETTINGS_STORAGE_KEY = 'ants_uncles_game_settings_v1';

  const DEFAULT_SETTINGS = {
    playerName: 'Player',
    usernameConfigured: false,
    lobbyViewMode: 'tiles',
    theme: 'colony-obsidian',
    serverUrl: DEFAULT_SERVER_URL,
    devMode: false,
    gameBinaryPath: '',
    displayMode: 'fullscreen',
    resolution: '1920x1080',
    displayIndex: 0,
    showFps: false,
    showPing: true,
    autoMinimizeOnLaunch: true,
    startCardSeconds: 10,
  };

  const DEFAULT_GAME_SETTINGS = {
    master: 100,
    mute: false,
    soundVolume: 100,
    musicVolume: 65,
    fullscreen: true,
    aspect: '16:9',
    showFps: false,
    showPing: false,
    scrollSpeed: 50,
    cursorSize: 50,
    antHealth: 'hurt',
    antHealthStyle: 'bar',
    healthChanges: true,
    chat: true,
    quickHelp: true,
  };

  const PREVIEW_BASE = IS_HTTP_ORIGIN ? '/web/front/' : '../../web/front/';
  const OFFICIAL_MAPS_FALLBACK = [
    { name: 'TREASURE.LVL', displayName: 'Treasure', path: 'TREASURE.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_treasure.png` },
    { name: 'GAUNTLET.LVL', displayName: 'Gauntlet', path: 'GAUNTLET.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_gauntlet.png` },
    { name: 'ISLANDS.LVL', displayName: 'Islands', path: 'ISLANDS.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_islands.png` },
    { name: 'MEDIUM.LVL', displayName: 'Medium', path: 'MEDIUM.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_medium.png` },
    { name: 'SMALL.LVL', displayName: 'Small', path: 'SMALL.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_small.png` },
    { name: 'TINY.LVL', displayName: 'Tiny', path: 'TINY.LVL', category: 'official', previewPath: `${PREVIEW_BASE}preview_tiny.png` },
  ];

  function buildBrowserFillBotsPlan(bots) {
    if (!Array.isArray(bots) || bots.length === 0) return '';
    const slots = ['none', 'none', 'none', 'none'];
    let any = false;
    for (const bot of bots) {
      if (!bot || typeof bot !== 'object') continue;
      if (!Number.isInteger(bot.seat) || bot.seat < 0 || bot.seat > 3) continue;
      const lvl = typeof bot.level === 'string' ? bot.level.trim().toLowerCase() : '';
      if (lvl === 'easy' || lvl === 'medium' || lvl === 'hard') {
        slots[bot.seat] = lvl;
        any = true;
      }
    }
    return any ? slots.join(',') : '';
  }

  function buildBrowserLocalBotsPlan(bots) {
    if (typeof bots === 'string') {
      const words = bots.trim().toLowerCase().split(',');
      if (words.length === 1) {
        return /^(easy|medium|hard)$/.test(words[0]) ? words[0] : '';
      }
      if (words.length === 3 && words.every((w) => /^(none|easy|medium|hard)$/.test(w)) && words.some((w) => w !== 'none')) {
        return words.join(',');
      }
      return '';
    }
    if (!Array.isArray(bots) || bots.length === 0) return '';
    const slots = ['none', 'none', 'none'];
    const overflow = [];
    let any = false;
    for (const bot of bots) {
      if (!bot || typeof bot !== 'object') continue;
      const lvl = typeof bot.level === 'string' ? bot.level.trim().toLowerCase() : '';
      if (lvl !== 'easy' && lvl !== 'medium' && lvl !== 'hard') continue;
      if (Number.isInteger(bot.seat) && bot.seat >= 1 && bot.seat <= 3) {
        slots[bot.seat - 1] = lvl;
        any = true;
      } else if (bot.seat === 0) {
        overflow.push(lvl);
      }
    }
    for (const lvl of overflow) {
      const idx = slots.indexOf('none');
      if (idx === -1) break;
      slots[idx] = lvl;
      any = true;
    }
    return any ? slots.join(',') : '';
  }

  function mapKeyForWeb(mapName) {
    const base = String(mapName || '').replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '').toLowerCase();
    if (base === 'tiny' || base === 'small' || base === 'medium' || base === 'gauntlet' || base === 'treasure' || base === 'islands') {
      return base;
    }
    return '';
  }

  function computeLobbyPool(takenCount, batchSize) {
    const size = Number.isInteger(batchSize) && batchSize > 0 ? batchSize : 50;
    const taken = typeof takenCount === 'number' && Number.isFinite(takenCount) && takenCount > 0 ? Math.floor(takenCount) : 0;
    const totalSlots = (Math.floor(taken / size) + 1) * size;
    return { totalSlots, takenCount: taken, emptySlots: totalSlots - taken };
  }

  function normalizeTheme(raw) {
    if (root.AntsThemes && typeof root.AntsThemes.normalizeThemeId === 'function') {
      return root.AntsThemes.normalizeThemeId(raw);
    }
    return typeof raw === 'string' && raw.trim() ? raw.trim() : 'colony-obsidian';
  }

  function normalizeServerUrl(raw) {
    const text = typeof raw === 'string' && raw.trim() ? raw.trim() : DEFAULT_SERVER_URL;
    return text.replace(/\/+$/, '');
  }

  function createWebBridge() {
    const statusListeners = new Set();

    function readJsonStorage(key, defaults) {
      try {
        const raw = root.localStorage ? root.localStorage.getItem(key) : null;
        if (!raw) return { ...defaults };
        const parsed = JSON.parse(raw);
        if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
          return { ...defaults, ...parsed };
        }
      } catch (_err) {}
      return { ...defaults };
    }

    function writeJsonStorage(key, defaults, patch) {
      const next = { ...readJsonStorage(key, defaults), ...(patch && typeof patch === 'object' ? patch : {}) };
      try {
        if (root.localStorage) root.localStorage.setItem(key, JSON.stringify(next));
      } catch (_err) {}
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
        let devUser = '';
        if (IS_LOCAL_WEB_DEV) {
          const me = await fetchJson(`${WEB_SERVER_URL}/hub/me`, 2000);
          if (me.ok && me.data && me.data.you && me.data.you.name) {
            devUser = String(me.data.you.name);
          }
        }
        return {
          os: 'web',
          arch: 'browser',
          displays: [{ index: 0, id: 0, label: 'Browser Viewport', width: w, height: h, scaleFactor: root.devicePixelRatio || 1, primary: true }],
          binaryPath: '',
          dataRoot: '',
          settingsIniPath: '',
          serverUrl: WEB_SERVER_URL,
          devMode: IS_LOCAL_WEB_DEV,
          devUser,
          appVersion: '0.1.0',
          gameRunning: false,
        };
      },
      async listMaps() { return OFFICIAL_MAPS_FALLBACK.map((m) => ({ ...m })); },
      async loadSettings() {
        const s = readJsonStorage(SETTINGS_STORAGE_KEY, DEFAULT_SETTINGS);
        s.theme = normalizeTheme(s.theme);
        s.serverUrl = WEB_SERVER_URL;
        s.devMode = IS_LOCAL_WEB_DEV;
        return s;
      },
      async saveSettings(patch) {
        const clean = patch && typeof patch === 'object' ? { ...patch } : {};
        if (clean.theme !== undefined) clean.theme = normalizeTheme(clean.theme);
        delete clean.serverUrl;
        delete clean.devMode;
        const saved = writeJsonStorage(SETTINGS_STORAGE_KEY, DEFAULT_SETTINGS, clean);
        saved.theme = normalizeTheme(saved.theme);
        saved.serverUrl = WEB_SERVER_URL;
        saved.devMode = IS_LOCAL_WEB_DEV;
        return saved;
      },
      async loadGameSettings() { return readJsonStorage(GAME_SETTINGS_STORAGE_KEY, DEFAULT_GAME_SETTINGS); },
      async saveGameSettings(patch) { return writeJsonStorage(GAME_SETTINGS_STORAGE_KEY, DEFAULT_GAME_SETTINGS, patch); },
      async fetchHubState() {
        const baseUrl = WEB_SERVER_URL;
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
          devMode: IS_LOCAL_WEB_DEV,
          lobbies,
          live,
          stats,
          pool: computeLobbyPool(lobbies.length + live.length, 50),
          fetchedAt: Date.now(),
          error: online ? '' : lobbiesRes.error || liveRes.error || statsRes.error || 'Offline',
        };
      },
      async fetchMatchHistory(options) {
        const baseUrl = WEB_SERVER_URL;
        const limit = options && Number.isInteger(options.limit) ? options.limit : 50;
        const historyRes = await fetchJson(`${baseUrl}/history?limit=${limit}`, 6000);
        if (historyRes.ok && historyRes.data && Array.isArray(historyRes.data.history)) {
          return { ok: true, source: 'history', serverUrl: baseUrl, items: historyRes.data.history, total: historyRes.data.total || historyRes.data.history.length, error: '' };
        }
        const replaysRes = await fetchJson(`${baseUrl}/replays`, 6000);
        if (replaysRes.ok && replaysRes.data && Array.isArray(replaysRes.data.replays)) {
          return { ok: true, source: 'replays', serverUrl: baseUrl, items: replaysRes.data.replays, total: replaysRes.data.count || replaysRes.data.replays.length, error: '' };
        }
        return { ok: false, source: 'none', serverUrl: baseUrl, items: [], total: 0, error: 'Match history is unavailable.' };
      },
      async launchGame(options) {
        const baseUrl = WEB_SERVER_URL;
        const opts = options && typeof options === 'object' ? options : {};
        if (opts.liveId) {
          const watchUrl = `${baseUrl}/play?live=${encodeURIComponent(opts.liveId)}&view=3d&hud-art=new`;
          root.open(watchUrl, '_blank', 'noopener,noreferrer');
          return { ok: true, mode: 'browser', url: watchUrl };
        }
        if (opts.replayFile) {
          const replayUrl = `${baseUrl}/play?replay=${encodeURIComponent(opts.replayFile)}&view=3d&hud-art=new`;
          root.open(replayUrl, '_blank', 'noopener,noreferrer');
          return { ok: true, mode: 'browser', url: replayUrl };
        }
        if (opts.room || opts.joinUrl) {
          const params = new URLSearchParams();
          params.set('join', '/ws');
          if (opts.room) params.set('room', String(opts.room));
          const mapKey = mapKeyForWeb(opts.roomMap || opts.map);
          if (mapKey) params.set('roommap', mapKey);
          if (Number.isInteger(opts.roomSeats) && opts.roomSeats >= 2 && opts.roomSeats <= 4) {
            params.set('roomseats', String(opts.roomSeats));
          }
          if (opts.roomTeams && opts.roomTeams !== 'ffa') params.set('roomteams', String(opts.roomTeams));
          if (opts.roomLeaderStart) params.set('roomleaderstart', '1');
          if (Number.isInteger(opts.seat) && opts.seat >= 0 && opts.seat <= 3) params.set('seat', String(opts.seat));
          const fillPlan = typeof opts.fillBots === 'string' && opts.fillBots.trim()
            ? opts.fillBots.trim()
            : buildBrowserFillBotsPlan(opts.bots);
          if (fillPlan) params.set('fill', fillPlan);
          if (Number.isInteger(opts.startWhen) && opts.startWhen >= 1 && opts.startWhen <= 4) {
            params.set('start', String(opts.startWhen));
          }
          if (opts.name) {
            const cleanName = String(opts.name).trim();
            if (cleanName) {
              params.set('name', cleanName);
              try { if (root.sessionStorage) root.sessionStorage.setItem('ants.joinas', cleanName); } catch (_err) {}
            }
          }
          params.set('view', '3d');
          params.set('hud-art', 'new');
          const playUrl = `${baseUrl}/play?${params.toString()}`;
          root.location.href = playUrl;
          return { ok: true, mode: 'browser', url: playUrl };
        }
        const mapKey = mapKeyForWeb(opts.map) || 'treasure';
        const params = new URLSearchParams();
        params.set('map', mapKey);
        const localBots = buildBrowserLocalBotsPlan(opts.bots);
        if (localBots) params.set('bots', localBots);
        if (opts.teams && opts.teams !== 'ffa') params.set('teams', String(opts.teams));
        if (opts.name) {
          const cleanName = String(opts.name).trim();
          if (cleanName) {
            params.set('name', cleanName);
            try { if (root.sessionStorage) root.sessionStorage.setItem('ants.joinas', cleanName); } catch (_err) {}
          }
        }
        params.set('view', '3d');
        params.set('hud-art', 'new');
        const localUrl = `${baseUrl}/play?${params.toString()}`;
        root.location.href = localUrl;
        return { ok: true, mode: 'browser', url: localUrl };
      },
      async pickBinary() { return { canceled: true, path: '' }; },
      async loginDiscord() {
        const loginUrl = `${WEB_SERVER_URL}/hub/login?next=home`;
        const popup = root.open(loginUrl, 'ants_discord_login', 'width=520,height=740,menubar=no,toolbar=no,status=no');
        if (!popup) {
          root.location.href = loginUrl;
          return { ok: true, mode: 'browser' };
        }
        return new Promise((resolve) => {
          const timer = setInterval(async () => {
            if (!popup || popup.closed) {
              clearInterval(timer);
              const me = await fetchJson(`${WEB_SERVER_URL}/hub/me`, 2500);
              const devUser = me.ok && me.data && me.data.you && me.data.you.name ? String(me.data.you.name) : '';
              resolve({ ok: Boolean(devUser || (me.ok && me.data && me.data.authenticated)), devUser, mode: 'browser' });
            }
          }, 250);
        });
      },
      async logoutDiscord() {
        try {
          await fetch(`${WEB_SERVER_URL}/hub/logout`, { method: 'POST', credentials: 'include' });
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
      fetchMatchHistory: (options) => bridge.fetchMatchHistory(options),
      loadSettings: () => bridge.loadSettings(),
      saveSettings: (patch) => bridge.saveSettings(patch),
      loadGameSettings: () => bridge.loadGameSettings(),
      saveGameSettings: (patch) => bridge.saveGameSettings(patch),
      fetchHubState: () => bridge.fetchHubState(),
      loginDiscord: () => (typeof bridge.loginDiscord === 'function' ? bridge.loginDiscord() : Promise.resolve({ ok: false })),
      logoutDiscord: () => (typeof bridge.logoutDiscord === 'function' ? bridge.logoutDiscord() : Promise.resolve({ ok: false })),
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
  adapter.DEFAULT_GAME_SETTINGS = { ...DEFAULT_GAME_SETTINGS };

  root.AntsPlatform = adapter;
})(window);
