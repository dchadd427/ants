(function (root) {
  'use strict';

  const APP_VERSION = '0.30.7';
  const DEFAULT_SERVER_URL = 'https://play.playants.org';
  const IS_HTTP_ORIGIN = Boolean(root.location && /^https?:$/i.test(root.location.protocol) && root.location.origin);
  const WEB_SERVER_URL = IS_HTTP_ORIGIN ? root.location.origin.replace(/\/+$/, '') : DEFAULT_SERVER_URL;
  const IS_LOCAL_WEB_DEV = IS_HTTP_ORIGIN && /^(127\.0\.0\.1|localhost|10\.\d+\.\d+\.\d+|192\.168\.\d+\.\d+|172\.(?:1[6-9]|2\d|3[01])\.\d+\.\d+|[^.]+\.local)$/i.test(root.location.hostname || '');
  const SETTINGS_STORAGE_KEY = 'ants_uncles_settings_v2';
  const GAME_SETTINGS_STORAGE_KEY = 'ants_uncles_game_settings_v1';
  const ANTS_SETTINGS_INI_KEY = 'ants.settings';
  const ANTS_ASPECT_KEY = 'ants.aspect.v3';
  const ANTS_WEB_RES_KEY = 'ants.web_res.v1';
  const DEFAULT_WEB_RESOLUTION = '1920x1080';
  const VALID_WEB_ASPECTS = new Set(['4:3', '3:2', '16:10', '16:9', '20:9', '21:9', '32:9']);
  const SHARD_WS_PATH_RE = /^\/ws(?:\/[a-z0-9_-]{1,32})?$/;

  function normalizeShardWsPath(raw) {
    const s = typeof raw === 'string' ? raw.trim() : '';
    return SHARD_WS_PATH_RE.test(s) ? s : '/ws';
  }

  function openUrlInNewTabOrSelf(url) {
    const win = typeof root.open === 'function' ? root.open(url, '_blank') : null;
    if (win) {
      try { win.opener = null; } catch (_err) {}
      return true;
    }
    root.location.href = url;
    return false;
  }

  function isMobileWebBrowser() {
    try {
      const ua = root.navigator && typeof root.navigator.userAgent === 'string' ? root.navigator.userAgent : '';
      if (/android|iphone|ipad|ipod|mobile/i.test(ua)) return true;
      if (typeof root.matchMedia === 'function' && root.matchMedia('(pointer: coarse)').matches) return true;
    } catch (_err) {}
    return false;
  }

  function defaultWebResolution() {
    return isMobileWebBrowser() ? '1280x720' : DEFAULT_WEB_RESOLUTION;
  }

  function parseExplicitWebResolution(raw) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase().replace(',', 'x');
    if (!val) return '';
    if (val === 'auto') return 'auto';
    const m = /^(\d{3,5})x(\d{3,5})$/.exec(val);
    if (!m) return '';
    const w = Number(m[1]);
    const h = Number(m[2]);
    if (!Number.isSafeInteger(w) || !Number.isSafeInteger(h) || w < 640 || h < 480 || w > 100000 || h > 100000) {
      return '';
    }
    return `${w}x${h}`;
  }

  function normalizeWebResolution(raw, fallback) {
    const parsed = parseExplicitWebResolution(raw);
    if (parsed) return parsed;
    return fallback !== undefined ? fallback : defaultWebResolution();
  }

  function parseIniBool(raw, fallback) {
    if (typeof raw !== 'string') return fallback;
    const v = raw.trim().toLowerCase();
    if (!v) return fallback;
    return v !== 'off' && v !== '0' && v !== 'false';
  }

  function webViewportOrientation() {
    if (root.AntsShapes && typeof root.AntsShapes.wayOf === 'function') {
      return root.AntsShapes.wayOf(root);
    }
    try {
      const type = root.screen && root.screen.orientation && root.screen.orientation.type;
      if (typeof type === 'string' && /^(portrait|landscape)/.test(type)) {
        return type.indexOf('portrait') === 0 ? 'upright' : 'sideways';
      }
    } catch (_err) {}
    try {
      if (typeof root.orientation === 'number') {
        return Math.abs(root.orientation) === 90 ? 'sideways' : 'upright';
      }
    } catch (_err) {}
    try {
      if (typeof root.matchMedia === 'function') {
        return root.matchMedia('(orientation: landscape)').matches ? 'sideways' : 'upright';
      }
    } catch (_err) {}
    return 'sideways';
  }

  function readWebResolutionPick() {
    try {
      if (!root.localStorage) return null;
      const raw = root.localStorage.getItem(ANTS_WEB_RES_KEY);
      if (typeof raw === 'string' && raw.trim()) {
        return parseExplicitWebResolution(raw) || null;
      }
    } catch (_err) {}
    return null;
  }

  function writeWebResolutionPick(resVal) {
    try {
      if (!root.localStorage) return;
      const norm = parseExplicitWebResolution(resVal);
      if (!norm) return;
      root.localStorage.setItem(ANTS_WEB_RES_KEY, norm);
    } catch (_err) {}
  }

  function readWebAspectPick() {
    try {
      if (!root.localStorage) return null;
      const raw = root.localStorage.getItem(ANTS_ASPECT_KEY);
      if (!raw) return null;
      const data = JSON.parse(raw);
      const way = webViewportOrientation();
      if (data && typeof data[way] === 'string' && VALID_WEB_ASPECTS.has(data[way])) {
        return data[way];
      }
    } catch (_err) {}
    return null;
  }

  function writeWebAspectPick(aspectVal) {
    try {
      if (!root.localStorage) return;
      const norm = String(aspectVal || '').trim().toLowerCase();
      const way = webViewportOrientation();
      let data = {};
      try {
        const parsed = JSON.parse(root.localStorage.getItem(ANTS_ASPECT_KEY) || '{}');
        if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) data = parsed;
      } catch (_err) {}
      if (VALID_WEB_ASPECTS.has(norm)) {
        data[way] = norm;
      } else {
        delete data[way];
      }
      if (data.sideways || data.upright) {
        root.localStorage.setItem(ANTS_ASPECT_KEY, JSON.stringify(data));
      } else {
        root.localStorage.removeItem(ANTS_ASPECT_KEY);
      }
    } catch (_err) {}
  }
  const RESET_WEB_STORAGE_KEYS = [
    'ants_chat_chime_muted_v1', 'ants_chat_sound_pack_v1',
    'ants_sidebar_width',
    'ants_chat_height',
    'ants.chat.animate',
    'ants.aspect.v3',
    'ants.web_res.v1',
    'ants.pointerlock',
    'ants.touchkeys',
    'ants.alerts.v1',
    'ants.cam',
    'ants.mapview',
    'ants.lobby.gameType',
  ];
  const HAS_ELECTRON_BRIDGE =
    typeof root.antsBridge === 'object' &&
    root.antsBridge !== null &&
    typeof root.antsBridge.getPlatformInfo === 'function';
  const DEFAULT_GRAPHICS_QUALITY = HAS_ELECTRON_BRIDGE ? 'high' : 'medium';

  const FALLBACK_DEFAULT_HOTKEYS = Object.freeze({
    select_all: 'Ctrl+A',
    home_hill: 'Ctrl+H',
    next_ant: 'Ctrl+N',
    prev_ant: 'Ctrl+P',
    stop: 'Ctrl+S',
    health_marks: 'Ctrl+L',
    quick_ping: 'G',
    open_settings: 'Ctrl+O',
    quit_dialog: 'Ctrl+Q',
    vote_wait: 'F2',
    vote_continue: 'F3',
    jump_alert: 'Space',
  });

  function cloneDefaultHotkeys() {
    if (root.AntsSettingsIni && typeof root.AntsSettingsIni.cloneDefaultHotkeys === 'function') {
      return root.AntsSettingsIni.cloneDefaultHotkeys();
    }
    return { ...FALLBACK_DEFAULT_HOTKEYS };
  }

  function normalizeHotkeys(raw) {
    if (root.AntsSettingsIni && typeof root.AntsSettingsIni.normalizeHotkeysMap === 'function') {
      return root.AntsSettingsIni.normalizeHotkeysMap(raw);
    }
    const base = cloneDefaultHotkeys();
    if (raw && typeof raw === 'object') {
      for (const k of Object.keys(base)) {
        if (typeof raw[k] === 'string' && raw[k].trim()) base[k] = raw[k].trim();
      }
    }
    return base;
  }

  function clearUiPreferenceStorage() {
    try {
      if (!root.localStorage) return;
      for (const key of RESET_WEB_STORAGE_KEYS) {
        root.localStorage.removeItem(key);
      }
    } catch (_err) {}
  }

  const DEFAULT_SETTINGS = {
    playerName: 'Player',
    usernameConfigured: false,
    lobbyViewMode: 'tiles',
    theme: 'colony-obsidian',
    serverUrl: DEFAULT_SERVER_URL,
    devMode: false,
    gameBinaryPath: '',
    displayMode: HAS_ELECTRON_BRIDGE ? 'borderless' : 'windowed',
    resolution: '',
    webResolution: DEFAULT_WEB_RESOLUTION,
    displayIndex: 0,
    graphicsQuality: DEFAULT_GRAPHICS_QUALITY,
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
    lobbySoundPack: 'classic',
    uiAudioVolume: 70,
    uiAudioMuted: false,
    notifyJoinSound: true,
    notifyLeaveSound: true,
    notifyLobbyChatSound: true,
  };

  const DEFAULT_GAME_SETTINGS = {
    master: 100,
    mute: false,
    soundVolume: 100,
    musicVolume: 65,
    weatherVolume: 50,
    cantGoVolume: 50,
    displayMode: HAS_ELECTRON_BRIDGE ? 'borderless' : 'windowed',
    monitor: 0,
    resolution: '',
    webResolution: DEFAULT_WEB_RESOLUTION,
    fullscreen: HAS_ELECTRON_BRIDGE,
    aspect: 'auto',
    graphicsQuality: DEFAULT_GRAPHICS_QUALITY,
    shadows: true,
    fpsLimit: 'unlimited',
    zoomEnabled: true,
    showFps: false,
    showPing: false,
    scrollSpeed: 50,
    cursorSize: 50,
    antHealth: 'hurt',
    antHealthStyle: 'bar',
    healthChanges: true,
    autoPlayPotg: true,
    attackAlerts: true,
    chatFilter: 'all',
    hideTutorialBanner: false,
    inputDevice: 'kbm',
    gamepadDeadzone: 15,
    gamepadSensitivity: 50,
    gamepadGlyphs: 'auto',
    chat: true,
    hotkeys: cloneDefaultHotkeys(),
  };

  const PREVIEW_BASE = IS_HTTP_ORIGIN ? '/web/front/' : '../../web/front/';
  const PREVIEW_3D_BASE = IS_HTTP_ORIGIN ? '/maps/previews_3d/' : '../../assets/ui_3d/map_previews_3d/';
  const OFFICIAL_MAPS_FALLBACK = [
    { file: 'TREASURE.LVL', name: 'TREASURE.LVL', displayName: 'Treasure', path: 'TREASURE.LVL', category: 'official', original: true, width: 60, height: 60, minutes: 20, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}TREASURE.LVL` : `${PREVIEW_3D_BASE}preview_treasure.png`, thumb: `${PREVIEW_BASE}preview_treasure.png` },
    { file: 'GAUNTLET.LVL', name: 'GAUNTLET.LVL', displayName: 'Gauntlet', path: 'GAUNTLET.LVL', category: 'official', original: true, width: 60, height: 60, minutes: 20, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}GAUNTLET.LVL` : `${PREVIEW_3D_BASE}preview_gauntlet.png`, thumb: `${PREVIEW_BASE}preview_gauntlet.png` },
    { file: 'ISLANDS.LVL', name: 'ISLANDS.LVL', displayName: 'Islands', path: 'ISLANDS.LVL', category: 'official', original: true, width: 60, height: 60, minutes: 20, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}ISLANDS.LVL` : `${PREVIEW_3D_BASE}preview_islands.png`, thumb: `${PREVIEW_BASE}preview_islands.png` },
    { file: 'MEDIUM.LVL', name: 'MEDIUM.LVL', displayName: 'Medium', path: 'MEDIUM.LVL', category: 'official', original: true, width: 40, height: 40, minutes: 15, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}MEDIUM.LVL` : `${PREVIEW_3D_BASE}preview_medium.png`, thumb: `${PREVIEW_BASE}preview_medium.png` },
    { file: 'SMALL.LVL', name: 'SMALL.LVL', displayName: 'Small', path: 'SMALL.LVL', category: 'official', original: true, width: 31, height: 31, minutes: 12, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}SMALL.LVL` : `${PREVIEW_3D_BASE}preview_small.png`, thumb: `${PREVIEW_BASE}preview_small.png` },
    { file: 'TINY.LVL', name: 'TINY.LVL', displayName: 'Tiny', path: 'TINY.LVL', category: 'official', original: true, width: 20, height: 20, minutes: 10, players: 4, plays: 0, previewPath: IS_HTTP_ORIGIN ? `${PREVIEW_3D_BASE}TINY.LVL` : `${PREVIEW_3D_BASE}preview_tiny.png`, thumb: `${PREVIEW_BASE}preview_tiny.png` },
  ];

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

  function formatDisplayFromFile(fileName, isOriginal) {
    const base = String(fileName || '').replace(/^.*[\\/]/, '').replace(/\.lvl$/i, '').trim();
    if (!base) return 'Unknown Map';
    if (isOriginal || (base === base.toUpperCase() && /^[A-Z0-9 _-]+$/.test(base))) {
      return base
        .toLowerCase()
        .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
    }
    return base;
  }

  function mapServerEntryToClient(raw, baseUrl) {
    if (!raw || typeof raw !== 'object') return null;
    const file = typeof raw.file === 'string' ? raw.file : typeof raw.name === 'string' ? raw.name : '';
    if (!file) return null;
    const isOriginal = raw.original === true;
    const maker = typeof raw.maker === 'string' ? raw.maker : '';
    const rawThumb = typeof raw.thumb === 'string' ? raw.thumb.trim() : '';
    let resolvedThumb = '';
    if (rawThumb) {
      if (/^https?:\/\//i.test(rawThumb)) {
        try {
          const parsedThumb = new URL(rawThumb);
          if (!parsedThumb.username && !parsedThumb.password) {
            resolvedThumb = parsedThumb.href;
          }
        } catch (_err) {}
      } else if (/^\/(?!\/)/.test(rawThumb)) {
        resolvedThumb = baseUrl ? `${baseUrl}${rawThumb}` : rawThumb;
      }
    }
    const rawHash = typeof raw.hash === 'string' ? raw.hash.trim().toLowerCase() : '';
    const hash = /^[0-9a-f]{16}$/.test(rawHash) && !/^0{16}$/.test(rawHash) ? rawHash : '';
    const size = typeof raw.size === 'number' && Number.isFinite(raw.size) && raw.size > 0 ? Math.floor(raw.size) : 0;
    const stem = file.replace(/\.lvl$/i, '');
    const preview3d = baseUrl ? `${baseUrl}/maps/previews_3d/${percentEncodeMapParam(stem)}.png` : resolvedThumb;
    return {
      file,
      name: file,
      displayName: formatDisplayFromFile(file, isOriginal),
      path: file,
      hash,
      size,
      category: isOriginal ? 'official' : maker ? 'approved' : 'community',
      original: isOriginal,
      approved: Boolean(maker),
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
      thumb: resolvedThumb,
      previewPath: preview3d || resolvedThumb,
    };
  }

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

  function computeLobbyPool(takenCount, baseSize, stepSize) {
    if (root.AntsLobbyPool && typeof root.AntsLobbyPool.computeLobbyPool === 'function') {
      return root.AntsLobbyPool.computeLobbyPool(takenCount, baseSize, stepSize);
    }
    const base = Number.isInteger(baseSize) && baseSize > 0 ? baseSize : 25;
    const step = Number.isInteger(stepSize) && stepSize > 0 ? stepSize : 10;
    const taken = typeof takenCount === 'number' && Number.isFinite(takenCount) && takenCount > 0 ? Math.floor(takenCount) : 0;
    const totalSlots = taken < base ? base : base + (Math.floor((taken - base) / step) + 1) * step;
    return { totalSlots, takenCount: taken, emptySlots: totalSlots - taken };
  }

  function parseRoomSlot(code) {
    if (root.AntsLobbyPool && typeof root.AntsLobbyPool.parseRoomSlot === 'function') {
      return root.AntsLobbyPool.parseRoomSlot(code);
    }
    if (typeof code !== 'string') return 0;
    const s = code.trim().toLowerCase();
    const m = /^(?:room|bot)-([1-9][0-9]{0,5})$/.exec(s) || /^p([1-9][0-9]{0,5})-[a-z0-9_-]+$/.exec(s);
    return m ? Number(m[1]) || 0 : 0;
  }

  function roomCodeForSlot(slotNumber, isPrivate) {
    if (root.AntsLobbyPool && typeof root.AntsLobbyPool.roomCodeForSlot === 'function') {
      return root.AntsLobbyPool.roomCodeForSlot(slotNumber, isPrivate);
    }
    const slot = Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : 1;
    if (!isPrivate) return `room-${slot}`;
    const chars = 'abcdefghjkmnpqrstuvwxyz23456789';
    const maxUnbiased = Math.floor(256 / chars.length) * chars.length;
    const buf = new Uint8Array(24);
    let suffix = '';
    while (suffix.length < 12) {
      root.crypto.getRandomValues(buf);
      for (let i = 0; i < buf.length && suffix.length < 12; i++) {
        if (buf[i] < maxUnbiased) suffix += chars[buf[i] % chars.length];
      }
    }
    return `p${slot}-${suffix}`;
  }

  function computeSlotLayout(lobbies, live, baseSize, stepSize) {
    if (root.AntsLobbyPool && typeof root.AntsLobbyPool.computeSlotLayout === 'function') {
      return root.AntsLobbyPool.computeSlotLayout(lobbies, live, baseSize, stepSize);
    }
    const lobbyList = Array.isArray(lobbies) ? lobbies : [];
    const liveList = Array.isArray(live) ? live : [];
    const pool = computeLobbyPool(lobbyList.length + liveList.length, baseSize, stepSize);
    const assignedLobbies = lobbyList.map((r, i) => ({ ...r, slot: i + 1 }));
    const assignedLive = liveList.map((m, i) => ({ ...m, slot: lobbyList.length + i + 1 }));
    const emptySlotNumbers = [];
    const slots = [];
    for (const room of assignedLobbies) slots.push({ slot: room.slot, kind: 'open', item: room });
    for (const match of assignedLive) slots.push({ slot: match.slot, kind: 'live', item: match });
    for (let n = pool.takenCount + 1; n <= pool.totalSlots; n++) {
      emptySlotNumbers.push(n);
      slots.push({ slot: n, kind: 'empty', item: null });
    }
    return {
      ...pool,
      emptySlotNumbers,
      occupiedSlots: [],
      firstAvailableSlot: pool.takenCount + 1,
      lobbies: assignedLobbies,
      live: assignedLive,
      slots,
    };
  }

  function normalizeLightingPreset(raw) {
    if (typeof raw !== 'string') return '';
    const v = raw.trim().toLowerCase();
    return v === 'day' || v === 'sunset' || v === 'night' || v === 'twilight' || v === 'overcast' || v === 'storm' || v === 'snow' ? v : '';
  }

  function normalizeGraphicsQuality(raw) {
    if (typeof raw !== 'string' && typeof raw !== 'number') return '';
    const v = String(raw).trim().toLowerCase();
    if (v === 'low' || v === '0') return 'low';
    if (v === 'medium' || v === '1') return 'medium';
    if (v === 'high' || v === '2') return 'high';
    if (v === 'ultra' || v === '3') return 'ultra';
    return '';
  }

  function normalizeTeamColorsSpec(teamColors) {
    let rawSlots = null;
    if (Array.isArray(teamColors)) {
      rawSlots = teamColors.slice(0, 4);
    } else if (typeof teamColors === 'string' && teamColors.trim()) {
      rawSlots = teamColors.split(',').slice(0, 4);
    } else {
      return '';
    }
    const slots = ['', '', '', ''];
    let any = false;
    for (let i = 0; i < 4; i++) {
      const raw = typeof rawSlots[i] === 'string' ? rawSlots[i].trim() : '';
      if (!raw) continue;
      const stripped = raw.startsWith('#') ? raw.slice(1) : raw;
      if (/^[0-9a-fA-F]{6}$/.test(stripped)) {
        slots[i] = stripped.toLowerCase();
        any = true;
      }
    }
    return any ? slots.join(',') : '';
  }

  function subscribeDeeplinkEvent(callback) {
    if (typeof callback !== 'function') return () => {};
    const onEvent = (ev) => {
      const detail = ev && ev.detail;
      const room = typeof detail === 'string' ? detail : detail && typeof detail.room === 'string' ? detail.room : '';
      if (room) callback(room);
    };
    if (typeof root.addEventListener === 'function') {
      root.addEventListener('ants:deeplink-join', onEvent);
      return () => root.removeEventListener('ants:deeplink-join', onEvent);
    }
    return () => {};
  }

  function normalizeTheme(raw) {
    if (root.AntsThemes && typeof root.AntsThemes.normalizeThemeId === 'function') {
      return root.AntsThemes.normalizeThemeId(raw);
    }
    return typeof raw === 'string' && raw.trim() ? raw.trim() : 'colony-obsidian';
  }

  function normalizeCloseAction(raw) {
    if (typeof raw === 'string') {
      const clean = raw.trim().toLowerCase();
      if (clean === 'ask' || clean === 'tray' || clean === 'quit') return clean;
    }
    return 'ask';
  }

  function normalizeServerUrl(raw) {
    const fallback = IS_HTTP_ORIGIN ? WEB_SERVER_URL : DEFAULT_SERVER_URL;
    const text = typeof raw === 'string' && raw.trim() ? raw.trim() : fallback;
    return text.replace(/\/+$/, '');
  }

  function viewerUrl(kind, id, serverUrl) {
    const base = IS_HTTP_ORIGIN ? WEB_SERVER_URL : normalizeServerUrl(serverUrl);
    const url = new URL('/play', base);
    url.searchParams.set(kind === 'spectate' ? 'spectate' : 'replay', id);
    return url.href;
  }

  function createWebBridge() {
    const statusListeners = new Set();
    let verifiedRejoinOffer = null;
    const SHARDS_PROBE_STORAGE_KEY = 'ants.hub.shardsProbe.v1';
    const SHARDS_ON_PROBE_TTL_MS = 60 * 1000;
    const SHARDS_OFF_PROBE_TTL_MS = 10 * 60 * 1000;

    function readShardsProbe(memProbe, baseUrl, now) {
      const isFresh = (entry) => {
        if (!entry || entry.baseUrl !== baseUrl || typeof entry.multi !== 'boolean' || typeof entry.checkedAt !== 'number') {
          return false;
        }
        const ttl = entry.multi ? SHARDS_ON_PROBE_TTL_MS : SHARDS_OFF_PROBE_TTL_MS;
        return now >= entry.checkedAt && (now - entry.checkedAt) < ttl;
      };
      if (isFresh(memProbe)) return memProbe;
      try {
        if (root.localStorage) {
          const raw = root.localStorage.getItem(SHARDS_PROBE_STORAGE_KEY);
          if (raw) {
            const parsed = JSON.parse(raw);
            if (isFresh(parsed)) return parsed;
          }
        }
      } catch (_err) {}
      return null;
    }

    function writeShardsProbe(baseUrl, multi, now) {
      const entry = { baseUrl, multi: Boolean(multi), checkedAt: now };
      try {
        if (root.localStorage) {
          root.localStorage.setItem(SHARDS_PROBE_STORAGE_KEY, JSON.stringify(entry));
        }
      } catch (_err) {}
      return entry;
    }

    const REJOIN_PREFIX = 'ants.rejoin.';
    const REJOIN_MAX_AGE_MS = 3 * 60 * 60 * 1000;
    const REJOIN_FUTURE_MS = 60 * 1000;
    const REJOIN_KEY_NAME_RE = /^ants\.rejoin\.([A-Za-z0-9_-]{1,32})\.([0-3])$/;
    const REJOIN_HEX_RE = /^[0-9a-fA-F]{32}$/;

    function normalizeRejoinWsUrl(raw, fallbackBase) {
      const text = typeof raw === 'string' ? raw.trim() : '';
      if (!text) {
        return fallbackBase ? normalizeRejoinWsUrl(fallbackBase, '') : '';
      }
      if (text.startsWith('/')) {
        if (!fallbackBase) return text;
        const base = normalizeRejoinWsUrl(fallbackBase, '');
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
      try {
        const parsed = new URL(text);
        if (parsed.username || parsed.password) return '';
        if (parsed.protocol === 'http:') parsed.protocol = 'ws:';
        else if (parsed.protocol === 'https:') parsed.protocol = 'wss:';
        else if (parsed.protocol !== 'ws:' && parsed.protocol !== 'wss:') return '';
        const cleanPath = parsed.pathname.replace(/\/+$/, '');
        parsed.pathname = cleanPath && cleanPath !== '/' ? cleanPath : '/ws';
        parsed.search = '';
        parsed.hash = '';
        return parsed.toString();
      } catch (_err) {
        return text.toLowerCase();
      }
    }

    function extractRejoinWsPath(raw) {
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

    function rejoinServersMatch(entryServer, targetBase) {
      const normTarget = normalizeRejoinWsUrl(targetBase, '');
      if (!normTarget) return false;
      const normEntry = normalizeRejoinWsUrl(entryServer, targetBase);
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

    function readLocalRejoinEntries(targetBase) {
      const entries = [];
      for (const area of ['sessionStorage', 'localStorage']) {
        try { entries.push(...readRejoinStorage(root[area], targetBase)); } catch (_err) {}
      }
      return entries.sort((a, b) => b.writtenMs - a.writtenMs);
    }

    function readRejoinStorage(storage, targetBase) {
      if (!storage) return [];
      const now = Date.now();
      const names = [];
      try {
        for (let i = 0; i < storage.length; i++) {
          const k = storage.key(i);
          if (typeof k === 'string' && k.indexOf(REJOIN_PREFIX) === 0) names.push(k);
        }
      } catch (_err) {
        return [];
      }
      const out = [];
      for (const storageName of names) {
        const m = REJOIN_KEY_NAME_RE.exec(storageName);
        if (!m) continue;
        let raw = null;
        try { raw = storage.getItem(storageName); } catch (_err) { continue; }
        if (typeof raw !== 'string') continue;
        let v = null;
        try { v = JSON.parse(raw); } catch (_err) { continue; }
        if (!v || typeof v !== 'object' || Array.isArray(v)) continue;
        if (typeof v.k !== 'string' || !REJOIN_HEX_RE.test(v.k) || /^0+$/.test(v.k)) continue;
        if (typeof v.s !== 'string' || !/^[\x20-\x7e]{1,255}$/.test(v.s)) continue;
        if (typeof v.t !== 'number' || !Number.isFinite(v.t) || Math.floor(v.t) !== v.t || v.t < 0) continue;
        if (now - v.t > REJOIN_MAX_AGE_MS) {
          try { storage.removeItem(storageName); } catch (_err) {}
          continue;
        }
        if (v.t - now > REJOIN_FUTURE_MS) continue;
        if (!rejoinServersMatch(v.s, targetBase)) continue;
        out.push({
          storageName,
          room: m[1],
          seat: Number(m[2]),
          key: v.k.toLowerCase(),
          server: v.s,
          map: '',
          writtenMs: v.t,
          source: 'local',
        });
      }
      return out;
    }

    function removeLocalRejoinEntry(storageName, expectedKey) {
      if (!REJOIN_KEY_NAME_RE.test(storageName)) return;
      for (const area of ['sessionStorage', 'localStorage']) {
        try {
          const storage = root[area];
          const parsed = JSON.parse(storage.getItem(storageName));
          if (parsed && typeof parsed.k === 'string' && parsed.k.toLowerCase() === expectedKey) {
            storage.removeItem(storageName);
          }
        } catch (_err) {}
      }
    }

    async function probeWebRejoinCheck(baseUrl, room, keyHex) {
      const controller = typeof AbortController === 'function' ? new AbortController() : null;
      const timer = controller ? setTimeout(() => controller.abort(), 3000) : null;
      try {
        const res = await fetch(`${baseUrl}/rejoin-check`, {
          method: 'POST',
          credentials: 'omit',
          cache: 'no-store',
          headers: {
            Accept: 'application/json',
            'Content-Type': 'application/json',
          },
          body: JSON.stringify({ room, key: keyHex }),
          signal: controller ? controller.signal : undefined,
        });
        if (!res.ok) return { authoritative: false, status: res.status, data: null };
        const data = await res.json();
        if (!data || typeof data !== 'object' || typeof data.rejoinable !== 'boolean') {
          return { authoritative: false, status: res.status, data: null };
        }
        return { authoritative: true, status: res.status, data };
      } catch (_err) {
        return { authoritative: false, status: 0, data: null };
      } finally {
        if (timer) clearTimeout(timer);
      }
    }

    function readRawJsonStorage(key) {
      try {
        const raw = root.localStorage ? root.localStorage.getItem(key) : null;
        if (!raw) return null;
        const parsed = JSON.parse(raw);
        if (parsed && typeof parsed === 'object' && !Array.isArray(parsed)) {
          return parsed;
        }
      } catch (_err) {}
      return null;
    }

    function readJsonStorage(key, defaults) {
      const parsed = readRawJsonStorage(key);
      return parsed ? { ...defaults, ...parsed } : { ...defaults };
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
          credentials: 'same-origin',
          cache: 'no-store',
          headers: { Accept: 'application/json' },
          signal: controller ? controller.signal : undefined,
        });
        if (!res.ok) {
          let errData = null;
          if (typeof res.json === 'function') {
            try { errData = await res.json(); } catch (_e) {}
          }
          return { ok: false, status: res.status, data: errData };
        }
        return { ok: true, status: res.status, data: await res.json() };
      } catch (err) {
        return { ok: false, status: 0, data: null, error: err && err.message ? err.message : String(err) };
      } finally {
        if (timer) clearTimeout(timer);
      }
    }

    return {
      isElectron: false,
      async getPlatformInfo() {
        const dpr = (typeof root.devicePixelRatio === 'number' && Number.isFinite(root.devicePixelRatio) && root.devicePixelRatio > 0)
          ? root.devicePixelRatio
          : 1;
        const cssW = (root.screen && root.screen.width) || 1920;
        const cssH = (root.screen && root.screen.height) || 1080;
        const w = Math.max(640, Math.round(cssW * dpr));
        const h = Math.max(480, Math.round(cssH * dpr));
        let devUser = '';
        if (IS_LOCAL_WEB_DEV) {
          const me = await fetchJson(`${WEB_SERVER_URL}/hub/me`, 2000);
          if (me.ok && me.data && me.data.you && me.data.you.name) {
            devUser = String(me.data.you.name);
          }
        }
        const buildApi = root.AntsBuildInfo;
        const buildInfo = buildApi && typeof buildApi.readDomBuildInfo === 'function'
          ? buildApi.readDomBuildInfo(root.document)
          : { buildNumber: '', buildId: '', buildDate: '' };
        const clientProtocol = (root.AntsLobbyNet && Number.isInteger(root.AntsLobbyNet.PROTOCOL))
          ? root.AntsLobbyNet.PROTOCOL
          : null;
        return {
          os: 'web',
          arch: 'browser',
          displays: [{ index: 0, id: 0, label: 'Browser Display', width: w, height: h, cssWidth: cssW, cssHeight: cssH, scaleFactor: dpr, primary: true }],
          binaryPath: '',
          dataRoot: '',
          settingsIniPath: '',
          serverUrl: WEB_SERVER_URL,
          devMode: IS_LOCAL_WEB_DEV,
          devUser,
          appVersion: APP_VERSION,
          buildInfo,
          clientProtocol,
          gameRunning: false,
        };
      },
      async listMaps() {
        const baseUrl = WEB_SERVER_URL;
        let res = await fetchJson(`${baseUrl}/maps/all`, 4500);
        if (!res.ok || !res.data || !Array.isArray(res.data.maps)) {
          res = await fetchJson(`${baseUrl}/maps`, 4500);
        }
        if (res.ok && res.data && Array.isArray(res.data.maps) && res.data.maps.length > 0) {
          const out = [];
          for (const raw of res.data.maps) {
            const entry = mapServerEntryToClient(raw, baseUrl);
            if (entry) out.push(entry);
          }
          if (out.length > 0) return out;
        }
        return OFFICIAL_MAPS_FALLBACK.map((m) => ({ ...m }));
      },
      async cacheMapThumb() {
        return { ok: false };
      },
      onMapsUpdated() {
        return () => {};
      },
      async loadSettings() {
        const rawClient = readRawJsonStorage(SETTINGS_STORAGE_KEY);
        const s = { ...DEFAULT_SETTINGS, webResolution: defaultWebResolution(), ...(rawClient || {}) };
        if (root.AntsLobbyAudio) {
          const audio = root.AntsLobbyAudio;
          let saved = rawClient?.lobbySoundPack;
          try { saved ??= root.localStorage.getItem(audio.storageKey); } catch (_err) {}
          s.lobbySoundPack = audio.normalizePack(saved);
        }
        delete s.pointerLock;
        s.theme = normalizeTheme(s.theme);
        s.closeAction = normalizeCloseAction(s.closeAction);
        s.hideTutorialBanner = Boolean(s.hideTutorialBanner);
        s.graphicsQualityExplicit = Boolean(s.graphicsQualityExplicit);
        s.showFps = Boolean(s.showFps);
        s.showPing = Boolean(s.showPing);
        let iniHasWebRes = false;
        const iniApi = root.AntsSettingsIni;
        if (iniApi && root.localStorage) {
          try {
            const rawIni = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY);
            if (typeof rawIni === 'string' && rawIni.trim()) {
              const iniMap = iniApi.parseIniText(rawIni);
              const fromIni = iniApi.mapToGameSettings(iniMap);
              if (iniMap.has('hide_tutorial_banner')) s.hideTutorialBanner = Boolean(fromIni.hideTutorialBanner);
              if (iniMap.has('graphics_quality')) {
                const normQ = normalizeGraphicsQuality(iniMap.get('graphics_quality'));
                if (normQ) {
                  s.graphicsQuality = normQ;
                  s.graphicsQualityExplicit = true;
                }
              }
              if (iniMap.has('web_resolution')) {
                const explicitRes = parseExplicitWebResolution(iniMap.get('web_resolution'));
                if (explicitRes) {
                  iniHasWebRes = true;
                  s.webResolution = explicitRes;
                }
              }
              if (iniMap.has('shadows')) s.shadows = fromIni.shadows !== false;
              if (iniMap.has('fps_limit')) s.fpsLimit = fromIni.fpsLimit || 'unlimited';
              if (iniMap.has('zoom_enabled')) s.zoomEnabled = fromIni.zoomEnabled !== false;
              if (iniMap.has('show_fps')) s.showFps = Boolean(fromIni.showFps);
              if (iniMap.has('show_ping')) s.showPing = Boolean(fromIni.showPing);
            }
          } catch (_err) {}
        }
        if (!iniHasWebRes) {
          const storedWebRes = readWebResolutionPick();
          if (storedWebRes) {
            s.webResolution = storedWebRes;
          } else {
            s.webResolution = parseExplicitWebResolution(rawClient && rawClient.webResolution) || defaultWebResolution();
          }
        }
        s.webResolution = normalizeWebResolution(s.webResolution);
        s.serverUrl = WEB_SERVER_URL;
        s.devMode = IS_LOCAL_WEB_DEV;
        return s;
      },
      async saveSettings(patch) {
        const clean = patch && typeof patch === 'object' ? { ...patch } : {};
        if (clean.theme !== undefined) clean.theme = normalizeTheme(clean.theme);
        if (clean.closeAction !== undefined) {
          const normClose = typeof clean.closeAction === 'string' ? clean.closeAction.trim().toLowerCase() : '';
          if (normClose === 'ask' || normClose === 'tray' || normClose === 'quit') {
            clean.closeAction = normClose;
          } else {
            delete clean.closeAction;
          }
        }
        if (clean.hideTutorialBanner !== undefined) {
          clean.hideTutorialBanner = Boolean(clean.hideTutorialBanner);
        }
        delete clean.serverUrl;
        delete clean.devMode;
        delete clean.gameBinaryPath;
        delete clean.pointerLock;
        const base = readJsonStorage(SETTINGS_STORAGE_KEY, { ...DEFAULT_SETTINGS, webResolution: defaultWebResolution() });
        delete base.pointerLock;
        const saved = { ...base, ...clean };
        try {
          if (root.localStorage) root.localStorage.setItem(SETTINGS_STORAGE_KEY, JSON.stringify(saved));
        } catch (_err) {}
        if (clean.hideTutorialBanner !== undefined && root.AntsSettingsIni && root.localStorage) {
          try {
            const existingRaw = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY) || '';
            const iniMap = root.AntsSettingsIni.parseIniText(existingRaw);
            root.AntsSettingsIni.applyGameSettingsToMap(iniMap, { hideTutorialBanner: Boolean(clean.hideTutorialBanner) });
            root.localStorage.setItem(ANTS_SETTINGS_INI_KEY, root.AntsSettingsIni.serializeIniMap(iniMap));
          } catch (_err) {}
        }
        saved.theme = normalizeTheme(saved.theme);
        saved.closeAction = normalizeCloseAction(saved.closeAction);
        saved.hideTutorialBanner = Boolean(saved.hideTutorialBanner);
        saved.serverUrl = WEB_SERVER_URL;
        saved.devMode = IS_LOCAL_WEB_DEV;
        return saved;
      },
      async loadGameSettings() {
        const rawJsonStored = readRawJsonStorage(GAME_SETTINGS_STORAGE_KEY);
        const jsonStored = {
          ...DEFAULT_GAME_SETTINGS,
          webResolution: defaultWebResolution(),
          hotkeys: cloneDefaultHotkeys(),
          ...(rawJsonStored || {}),
        };
        let loaded = { ...jsonStored };
        let iniHasWebRes = false;
        const iniApi = root.AntsSettingsIni;
        if (iniApi && root.localStorage) {
          try {
            const rawIni = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY);
            if (typeof rawIni === 'string') {
              const iniMap = iniApi.parseIniText(rawIni);
              const fromIni = iniApi.mapToGameSettings(iniMap);
              const iniWebRes = iniMap.has('web_resolution') ? parseExplicitWebResolution(iniMap.get('web_resolution')) : '';
              const iniQuality = iniMap.has('graphics_quality') ? normalizeGraphicsQuality(iniMap.get('graphics_quality')) : '';
              iniHasWebRes = Boolean(iniWebRes);
              loaded = {
                ...fromIni,
                graphicsQuality: iniQuality
                  ? iniQuality
                  : (normalizeGraphicsQuality(rawJsonStored && rawJsonStored.graphicsQuality) || DEFAULT_GRAPHICS_QUALITY),
                graphicsQualityExplicit: Boolean(iniQuality) || (rawJsonStored && rawJsonStored.graphicsQualityExplicit === true),
                webResolution: iniHasWebRes
                  ? iniWebRes
                  : (parseExplicitWebResolution(rawJsonStored && rawJsonStored.webResolution) || defaultWebResolution()),
                hotkeys: normalizeHotkeys(fromIni.hotkeys),
              };
            }
          } catch (_err) {}
        }
        loaded.chatFilter = String(loaded.chatFilter || '').trim().toLowerCase() === 'team' ? 'team' : 'all';
        loaded.hideTutorialBanner = Boolean(loaded.hideTutorialBanner);
        loaded.inputDevice =
          iniApi && typeof iniApi.normalizeInputDevice === 'function'
            ? iniApi.normalizeInputDevice(loaded.inputDevice, 'kbm')
            : 'kbm';
        loaded.graphicsQualityExplicit = Boolean(loaded.graphicsQualityExplicit);
        loaded.hotkeys = normalizeHotkeys(loaded.hotkeys);
        const webPick = readWebAspectPick();
        if (webPick) {
          loaded.aspect = webPick;
        }
        if (!iniHasWebRes) {
          const webResPick = readWebResolutionPick();
          if (webResPick) loaded.webResolution = webResPick;
        }
        loaded.webResolution = normalizeWebResolution(loaded.webResolution);
        return loaded;
      },
      async saveGameSettings(patch) {
        const clean = patch && typeof patch === 'object' ? { ...patch } : {};
        if (clean.chatFilter !== undefined) {
          clean.chatFilter = String(clean.chatFilter || '').trim().toLowerCase() === 'team' ? 'team' : 'all';
        }
        if (clean.hideTutorialBanner !== undefined) {
          clean.hideTutorialBanner = Boolean(clean.hideTutorialBanner);
        }
        if (clean.inputDevice !== undefined && root.AntsSettingsIni && typeof root.AntsSettingsIni.normalizeInputDevice === 'function') {
          clean.inputDevice = root.AntsSettingsIni.normalizeInputDevice(clean.inputDevice, 'kbm');
        }
        if (clean.webResolution !== undefined) {
          clean.webResolution = normalizeWebResolution(clean.webResolution);
        }
        if (clean.graphicsQuality !== undefined) {
          const normQ = normalizeGraphicsQuality(clean.graphicsQuality);
          if (normQ) {
            clean.graphicsQuality = normQ;
            clean.graphicsQualityExplicit = true;
          } else {
            delete clean.graphicsQuality;
          }
        }
        if (clean.hotkeys !== undefined) {
          clean.hotkeys = normalizeHotkeys(clean.hotkeys);
        }
        // Web builds never use desktop display_mode / fullscreen / resolution keys (browser owns viewport/fullscreen).
        const iniClean = { ...clean };
        delete iniClean.displayMode;
        delete iniClean.fullscreen;
        delete iniClean.monitor;
        delete iniClean.resolution;
        delete iniClean.graphicsQualityExplicit;

        // Merge onto live loadGameSettings() state (which reflects ants.settings) so partial patches
        // such as { name } or { hideTutorialBanner } never overwrite the JSON mirror with factory defaults.
        const currentLive = await this.loadGameSettings();
        const saved = {
          ...currentLive,
          ...clean,
        };
        saved.hotkeys = normalizeHotkeys(saved.hotkeys);
        saved.webResolution = normalizeWebResolution(saved.webResolution);
        try {
          if (root.localStorage) {
            root.localStorage.setItem(GAME_SETTINGS_STORAGE_KEY, JSON.stringify(saved));
          }
        } catch (_err) {}
        if (clean.aspect !== undefined) {
          writeWebAspectPick(clean.aspect);
        }
        if (clean.webResolution !== undefined) {
          writeWebResolutionPick(clean.webResolution);
        }
        const iniApi = root.AntsSettingsIni;
        if (iniApi && root.localStorage) {
          try {
            const existingRaw = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY) || '';
            const iniMap = iniApi.parseIniText(existingRaw);
            iniApi.applyGameSettingsToMap(iniMap, iniClean);
            // Strip any stale desktop display_mode/fullscreen keys so Emscripten SDL never enters desktop fullscreen.
            iniMap.delete('display_mode');
            iniMap.delete('fullscreen');
            root.localStorage.setItem(ANTS_SETTINGS_INI_KEY, iniApi.serializeIniMap(iniMap));
          } catch (_err) {}
        }
        return saved;
      },
      async resetAllSettings() {
        const current = readJsonStorage(SETTINGS_STORAGE_KEY, DEFAULT_SETTINGS);
        const preservedName = typeof current.playerName === 'string' ? current.playerName : 'Player';
        const preservedConfigured = Boolean(current.usernameConfigured);
        clearUiPreferenceStorage();

        const resetWebRes = defaultWebResolution();
        const resetClient = {
          ...DEFAULT_SETTINGS,
          webResolution: resetWebRes,
          graphicsQualityExplicit: false,
          playerName: preservedName,
          usernameConfigured: preservedConfigured,
          serverUrl: WEB_SERVER_URL,
          devMode: IS_LOCAL_WEB_DEV,
        };
        delete resetClient.pointerLock;
        const resetGame = {
          ...DEFAULT_GAME_SETTINGS,
          webResolution: resetWebRes,
          graphicsQualityExplicit: false,
          hotkeys: cloneDefaultHotkeys(),
        };
        try {
          if (root.localStorage) {
            root.localStorage.setItem(SETTINGS_STORAGE_KEY, JSON.stringify(resetClient));
            root.localStorage.removeItem(GAME_SETTINGS_STORAGE_KEY);
            const iniApi = root.AntsSettingsIni;
            const existingIni = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY) || '';
            if (iniApi && typeof iniApi.resetIniText === 'function') {
              const res = iniApi.resetIniText(existingIni, { preserveKeys: ['name', 'server'] });
              if (res.text) root.localStorage.setItem(ANTS_SETTINGS_INI_KEY, res.text);
              else root.localStorage.removeItem(ANTS_SETTINGS_INI_KEY);
            } else if (existingIni) {
              const kept = existingIni
                .split('\n')
                .filter((line) => /^(?:name|server)=/.test(line.replace(/\r$/, '')))
                .join('\n');
              if (kept) root.localStorage.setItem(ANTS_SETTINGS_INI_KEY, `${kept}\n`);
              else root.localStorage.removeItem(ANTS_SETTINGS_INI_KEY);
            }
          }
        } catch (_err) {}
        return {
          settings: resetClient,
          gameSettings: resetGame,
        };
      },
      async fetchHubState() {
        const baseUrl = WEB_SERVER_URL;
        const now = Date.now();
        const cachedProbe = readShardsProbe(this._shardsProbe, baseUrl, now);
        if (cachedProbe) this._shardsProbe = cachedProbe;
        let useShards = cachedProbe ? Boolean(cachedProbe.multi) : true;
        let lobbiesRes = null;

        if (useShards) {
          lobbiesRes = await fetchJson(`${baseUrl}/hub/shards/lobbies`, 4000);
          if (lobbiesRes.ok && lobbiesRes.data && Array.isArray(lobbiesRes.data.lobbies)) {
            this._shardsProbe = writeShardsProbe(baseUrl, true, now);
          } else if (lobbiesRes.status === 404 || lobbiesRes.status === 503) {
            this._shardsProbe = writeShardsProbe(baseUrl, false, now);
            useShards = false;
            lobbiesRes = null;
          } else if (!lobbiesRes.ok && lobbiesRes.status === 0) {
            return {
              online: false,
              serverUrl: baseUrl,
              devMode: IS_LOCAL_WEB_DEV,
              lobbies: [],
              live: [],
              stats: null,
              pool: computeLobbyPool(0, 25, 10),
              fetchedAt: Date.now(),
              error: lobbiesRes.error || 'Offline',
            };
          }
        }

        if (!lobbiesRes) {
          lobbiesRes = await fetchJson(`${baseUrl}/lobbies`, 4000);
        }
        // Short-circuit /live and /stats when /lobbies fails with a network/timeout error
        // so hung requests never exhaust the browser's 6-connection-per-origin pool.
        if (!lobbiesRes.ok && lobbiesRes.status === 0) {
          return {
            online: false,
            serverUrl: baseUrl,
            devMode: IS_LOCAL_WEB_DEV,
            lobbies: [],
            live: [],
            stats: null,
            pool: computeLobbyPool(0, 25, 10),
            fetchedAt: Date.now(),
            error: lobbiesRes.error || 'Offline',
          };
        }
        const [liveRes, statsRes] = await Promise.all([
          fetchJson(`${baseUrl}${useShards ? '/hub/shards/live' : '/live'}`, 4000),
          fetchJson(`${baseUrl}${useShards ? '/hub/shards/stats' : '/stats'}`, 4000),
        ]);
        const online = lobbiesRes.ok || liveRes.ok || statsRes.ok;
        const lobbies = lobbiesRes.ok && lobbiesRes.data && Array.isArray(lobbiesRes.data.lobbies) ? lobbiesRes.data.lobbies : [];
        const live = liveRes.ok && liveRes.data && Array.isArray(liveRes.data.live) ? liveRes.data.live : [];
        const stats = statsRes.ok && statsRes.data && typeof statsRes.data === 'object' ? statsRes.data : null;
        const guardApi = root.AntsProtocolGuard;
        const serverProtocol = guardApi && typeof guardApi.extractServerProtocol === 'function'
          ? guardApi.extractServerProtocol({
              live: liveRes.ok ? liveRes.data : null,
              lobbies: lobbiesRes.ok ? lobbiesRes.data : null,
              stats,
            })
          : ((liveRes.ok && liveRes.data && Number.isInteger(liveRes.data.protocol)) ? liveRes.data.protocol : null);
        const serverAppVersion = guardApi && typeof guardApi.extractServerAppVersion === 'function'
          ? guardApi.extractServerAppVersion({
              live: liveRes.ok ? liveRes.data : null,
              lobbies: lobbiesRes.ok ? lobbiesRes.data : null,
              stats,
            })
          : null;
        return {
          online,
          serverUrl: baseUrl,
          devMode: IS_LOCAL_WEB_DEV,
          lobbies,
          live,
          stats,
          serverProtocol,
          serverAppVersion,
          pool: computeLobbyPool(lobbies.length + live.length, 25, 10),
          fetchedAt: Date.now(),
          error: online ? '' : lobbiesRes.error || liveRes.error || statsRes.error || 'Offline',
        };
      },
      async assignShard() {
        const res = await fetchJson(`${WEB_SERVER_URL}/hub/shards/assign`, 3500);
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
      },
      async fetchHubPlayIdentity() {
        const res = await fetchJson(`${WEB_SERVER_URL}/hub/me`, 3000);
        if (!res.ok || !res.data || typeof res.data !== 'object') {
          return { ok: false, authed: false, name: '', pass: '', you: null };
        }
        const you = res.data.you && typeof res.data.you === 'object' && !Array.isArray(res.data.you) ? res.data.you : null;
        const play = res.data.play && typeof res.data.play === 'object' && !Array.isArray(res.data.play) ? res.data.play : null;
        const youName = you && typeof you.name === 'string' ? you.name.trim() : '';
        const name = play
          ? (typeof play.name === 'string' ? play.name.trim() : '')
          : youName;
        const rawPass = play && typeof play.pass === 'string' ? play.pass.trim() : '';
        const pass = /^[0-9]{1,12}\.[0-9a-f]{32}$/.test(rawPass) ? rawPass : '';
        return {
          ok: true,
          authed: Boolean(you && youName),
          name,
          pass,
          you,
        };
      },
      async saveActiveMatch(payload) {
        const data = payload && typeof payload === 'object' ? payload : {};
        const room = typeof data.room === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(data.room.trim()) ? data.room.trim() : '';
        const seat = Number.isInteger(data.seat) && data.seat >= 0 && data.seat <= 3 ? data.seat : -1;
        const rawKey = typeof (data.seatKey || data.seat_key) === 'string' ? String(data.seatKey || data.seat_key).trim() : '';
        const seatKey = REJOIN_HEX_RE.test(rawKey) && !/^0+$/.test(rawKey) ? rawKey.toLowerCase() : '';
        if (!room || seat < 0 || !seatKey) return { ok: false };
        const server = typeof data.server === 'string' && data.server.trim()
          ? data.server.trim().slice(0, 255)
          : normalizeRejoinWsUrl(WEB_SERVER_URL, '');
        const mapName = typeof data.map === 'string' ? data.map.trim().slice(0, 64) : '';
        try {
          const res = await fetch(`${WEB_SERVER_URL}/hub/active-match`, {
            method: 'POST',
            credentials: 'same-origin',
            cache: 'no-store',
            keepalive: true,
            headers: {
              Accept: 'application/json',
              'Content-Type': 'application/json',
              'X-Ants-Active-Match': '1',
            },
            body: JSON.stringify({ room, seat, seat_key: seatKey, server, map: mapName }),
          });
          return { ok: res.ok };
        } catch (_err) {
          return { ok: false };
        }
      },
      async clearActiveMatch(payload) {
        const data = payload && typeof payload === 'object' ? payload : {};
        const bodyObj = {};
        if (typeof data.room === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(data.room.trim())) {
          bodyObj.room = data.room.trim();
        }
        const rawKey = typeof (data.seatKey || data.seat_key) === 'string' ? String(data.seatKey || data.seat_key).trim() : '';
        if (REJOIN_HEX_RE.test(rawKey) && !/^0+$/.test(rawKey)) {
          bodyObj.seat_key = rawKey.toLowerCase();
        }
        const hasBody = Object.keys(bodyObj).length > 0;
        try {
          const headers = {
            Accept: 'application/json',
            'X-Ants-Active-Match': '1',
          };
          if (hasBody) headers['Content-Type'] = 'application/json';
          const res = await fetch(`${WEB_SERVER_URL}/hub/active-match`, {
            method: 'DELETE',
            credentials: 'same-origin',
            cache: 'no-store',
            keepalive: true,
            headers,
            body: hasBody ? JSON.stringify(bodyObj) : undefined,
          });
          return { ok: res.ok };
        } catch (_err) {
          return { ok: false };
        }
      },
      async checkActiveMatch(options) {
        const opts = options && typeof options === 'object' ? options : {};
        const baseUrl = WEB_SERVER_URL;
        const localEntries = readLocalRejoinEntries(baseUrl);
        let remoteEntry = null;
        if (opts.authed === true) {
          const res = await fetchJson(`${baseUrl}/hub/active-match`, 3000);
          const m = res.ok && res.data && typeof res.data === 'object' && res.data.match && typeof res.data.match === 'object'
            ? res.data.match
            : null;
          if (m) {
            const room = typeof m.room === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(m.room) ? m.room : '';
            const seat = Number.isInteger(m.seat) && m.seat >= 0 && m.seat <= 3 ? m.seat : -1;
            const key = typeof m.seat_key === 'string' && REJOIN_HEX_RE.test(m.seat_key) && !/^0+$/.test(m.seat_key)
              ? m.seat_key.toLowerCase()
              : '';
            if (room && seat >= 0 && key) {
              remoteEntry = {
                storageName: '',
                room,
                seat,
                key,
                server: typeof m.server === 'string' ? m.server : '',
                map: typeof m.map === 'string' ? m.map : '',
                writtenMs: typeof m.updated === 'number' && Number.isFinite(m.updated) ? m.updated * 1000 : Date.now(),
                source: 'account',
              };
            }
          }
        }

        const combined = [];
        const seenKeys = new Map();
        const addCandidate = (cand) => {
          if (!cand || !cand.room || !cand.key) return;
          if (cand.server && !rejoinServersMatch(cand.server, baseUrl)) return;
          const sig = `${cand.room}:${cand.key}`;
          const existing = seenKeys.get(sig);
          if (existing) {
            if (cand.source === 'local') {
              existing.hasLocal = true;
              existing.storageName = existing.storageName || cand.storageName;
            }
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

        const skipRoom = typeof opts.skipRoom === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(opts.skipRoom.trim())
          ? opts.skipRoom.trim()
          : '';
        combined.sort((a, b) => b.writtenMs - a.writtenMs);
        for (const cand of combined.slice(0, 4)) {
          if (skipRoom && cand.room === skipRoom) continue;
          const probe = await probeWebRejoinCheck(baseUrl, cand.room, cand.key);
          if (!probe.authoritative) continue;
          const resolvedWsPath = extractRejoinWsPath(cand.server);
          if (probe.data.rejoinable === true) {
            const resolvedSeat = Number.isInteger(probe.data.seat) && probe.data.seat >= 0 && probe.data.seat <= 3
              ? probe.data.seat
              : cand.seat;
            const resolvedMap = typeof probe.data.map === 'string' && probe.data.map.trim()
              ? probe.data.map.trim()
              : cand.map || '';
            const resolvedMode = typeof probe.data.mode === 'string' ? probe.data.mode : '';
            const source = cand.hasLocal ? 'local' : 'account';
            verifiedRejoinOffer = {
              room: cand.room,
              seat: resolvedSeat,
              key: cand.key,
              wsPath: resolvedWsPath,
              server: normalizeRejoinWsUrl(resolvedWsPath, baseUrl),
              map: resolvedMap,
              mode: resolvedMode,
              inGame: Boolean(probe.data.in_game),
              starting: Boolean(probe.data.starting),
              lobby: Boolean(probe.data.lobby),
              restoring: Boolean(probe.data.restoring),
              source,
              storageName: cand.storageName || '',
              hasLocal: Boolean(cand.hasLocal),
              hasAccount: Boolean(cand.hasAccount),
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
          if (cand.hasLocal && cand.storageName) {
            removeLocalRejoinEntry(cand.storageName, cand.key);
          }
          if (cand.hasAccount) {
            this.clearActiveMatch({ room: cand.room, seatKey: cand.key }).catch(() => {});
          }
        }

        verifiedRejoinOffer = null;
        return { ok: true, match: null };
      },
      async rejoinActiveMatch(options) {
        const opts = options && typeof options === 'object' ? options : {};
        const offer = verifiedRejoinOffer;
        if (!offer || !offer.room || !offer.key) {
          return { ok: false, error: 'No active match available to rejoin.' };
        }
        if (typeof opts.room === 'string' && opts.room && opts.room !== offer.room) {
          return { ok: false, error: 'Match offer changed; please refresh.' };
        }
        return this.launchGame({
          ...opts,
          wsPath: offer.wsPath || opts.wsPath || '/ws',
          room: offer.room,
          seat: offer.seat,
          seatKey: offer.key,
          roomMap: offer.map || opts.roomMap || '',
          ...(offer.starting ? { launchSync: true } : {}),
        });
      },
      takeLobbyReturnKey(room) {
        const want = typeof room === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(room.trim())
          ? room.trim().toLowerCase()
          : '';
        if (!want) return { ok: false };
        if (verifiedRejoinOffer && verifiedRejoinOffer.room && verifiedRejoinOffer.room.toLowerCase() === want && verifiedRejoinOffer.key) {
          return {
            ok: true,
            room: verifiedRejoinOffer.room,
            seat: verifiedRejoinOffer.seat,
            seatKey: verifiedRejoinOffer.key,
            wsPath: verifiedRejoinOffer.wsPath || '/ws',
            map: verifiedRejoinOffer.map || '',
          };
        }
        const localEntries = readLocalRejoinEntries(WEB_SERVER_URL);
        for (const e of localEntries) {
          if (e.room && e.room.toLowerCase() === want && e.key) {
            return {
              ok: true,
              room: e.room,
              seat: e.seat,
              seatKey: e.key,
              wsPath: extractRejoinWsPath(e.server),
              map: e.map || '',
            };
          }
        }
        return { ok: false };
      },
      forgetRejoinOffer(room) {
        const want = typeof room === 'string' && /^[A-Za-z0-9_-]{1,32}$/.test(room.trim())
          ? room.trim().toLowerCase()
          : '';
        if (!want) return { ok: false };
        let keyToClear = '';
        if (verifiedRejoinOffer && verifiedRejoinOffer.room && verifiedRejoinOffer.room.toLowerCase() === want) {
          keyToClear = verifiedRejoinOffer.key || '';
          if (verifiedRejoinOffer.storageName && keyToClear) {
            removeLocalRejoinEntry(verifiedRejoinOffer.storageName, keyToClear);
          }
          verifiedRejoinOffer = null;
        }
        if (keyToClear) {
          this.clearActiveMatch({ room: room.trim(), seatKey: keyToClear }).catch(() => {});
        }
        return { ok: true };
      },
      async fetchMatchHistory(options) {
        if (options?.action === 'slayers') return fetchJson(WEB_SERVER_URL + '/hub/bot-challenge/leaderboard', 6000);
        const baseUrl = WEB_SERVER_URL;
        const limit = options && Number.isInteger(options.limit) && options.limit >= 1 && options.limit <= 100 ? options.limit : 50;
        const params = new URLSearchParams();
        params.set('limit', String(limit));
        if (options && typeof options === 'object') {
          if (Number.isInteger(options.offset) && options.offset >= 0 && options.offset <= 1000000) {
            params.set('offset', String(options.offset));
          }
          if (options.who === 'challenge') params.set('bot_challenge', '1');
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
        const historyRes = await fetchJson(`${baseUrl}/history?${params.toString()}`, 6000);
        if (historyRes.ok && historyRes.data && Array.isArray(historyRes.data.history)) {
          return { ok: true, source: 'history', serverUrl: baseUrl, items: historyRes.data.history, count: historyRes.data.count, total: historyRes.data.total || historyRes.data.history.length, error: '' };
        }
        // Only older servers without /history need the replay list.
        if (historyRes.status !== 404) {
          const message = historyRes.data && historyRes.data.error;
          const error = typeof message === 'string' && message.trim()
            ? message.slice(0, 200)
            : historyRes.error || 'Match history is unavailable.';
          return { ok: false, source: 'none', serverUrl: baseUrl, items: [], total: 0, error };
        }
        const replaysRes = await fetchJson(`${baseUrl}/replays`, 6000);
        if (replaysRes.ok && replaysRes.data && Array.isArray(replaysRes.data.replays)) {
          return { ok: true, source: 'replays', serverUrl: baseUrl, items: replaysRes.data.replays, total: replaysRes.data.count || replaysRes.data.replays.length, error: '' };
        }
        return { ok: false, source: 'none', serverUrl: baseUrl, items: [], total: 0, error: 'Match history is unavailable.' };
      },
      async fetchMatchDetail(matchId) {
        const baseUrl = WEB_SERVER_URL;
        const cleanId = typeof matchId === 'string' ? matchId.trim() : '';
        if (!cleanId) return { ok: false, status: 400, serverUrl: baseUrl, record: null, error: 'Missing match ID.' };
        const res = await fetchJson(`${baseUrl}/history/${encodeURIComponent(cleanId)}`, 6000);
        if (res.ok && res.data && typeof res.data === 'object') {
          return { ok: true, status: 200, serverUrl: baseUrl, data: res.data, record: res.data, error: '' };
        }
        return { ok: false, status: 0, serverUrl: baseUrl, data: null, record: null, error: res.error || 'Match stats are unavailable.' };
      },
      async fetchDeathMap(mapName) {
        const baseUrl = WEB_SERVER_URL;
        const cleanMap = typeof mapName === 'string' ? mapName.trim() : '';
        if (!cleanMap) return { ok: false, status: 400, serverUrl: baseUrl, deaths: null, error: 'Missing map name.' };
        const res = await fetchJson(`${baseUrl}/history/deaths?map=${percentEncodeMapParam(cleanMap)}`, 6000);
        if (res.ok && res.data && typeof res.data === 'object') {
          return { ok: true, status: 200, serverUrl: baseUrl, deaths: res.data, data: res.data, error: '' };
        }
        return { ok: false, status: 0, serverUrl: baseUrl, deaths: null, data: null, error: res.error || 'Death map data is unavailable.' };
      },
      async launchGame(options) {
        const baseUrl = WEB_SERVER_URL;
        const opts = options && typeof options === 'object' ? options : {};
        const rawStoredGame = readRawJsonStorage(GAME_SETTINGS_STORAGE_KEY);
        const lighting = normalizeLightingPreset(opts.lighting);
        const iniApi = root.AntsSettingsIni;
        let rawIniVal = null;
        let existingIniMap = null;
        if (root.localStorage) {
          try {
            rawIniVal = root.localStorage.getItem(ANTS_SETTINGS_INI_KEY);
          } catch (_err) {}
        }
        const hasIniStorage = typeof rawIniVal === 'string';
        if (iniApi && root.localStorage) {
          try {
            existingIniMap = iniApi.parseIniText(rawIniVal || '');
          } catch (_err) {}
        }

        // Single source of truth on Web: localStorage['ants.settings'] (`existingIniMap`) takes precedence
        // over both legacy JSON caches and potentially stale in-memory opts.* from app.js.
        const iniQuality =
          existingIniMap && existingIniMap.has('graphics_quality')
            ? normalizeGraphicsQuality(existingIniMap.get('graphics_quality'))
            : '';
        const legacyQuality =
          !hasIniStorage && rawStoredGame && rawStoredGame.graphicsQualityExplicit === true
            ? normalizeGraphicsQuality(rawStoredGame.graphicsQuality)
            : '';
        const optsQuality =
          opts.graphicsQuality !== undefined ? normalizeGraphicsQuality(opts.graphicsQuality) : '';
        const graphicsQuality = iniQuality || legacyQuality || optsQuality || '';

        const iniHasShadows = Boolean(existingIniMap && existingIniMap.has('shadows'));
        const shadowsEnabled = iniHasShadows
          ? parseIniBool(existingIniMap.get('shadows'), true)
          : (typeof opts.shadows === 'boolean'
              ? opts.shadows
              : (!hasIniStorage && rawStoredGame && typeof rawStoredGame.shadows === 'boolean'
                  ? rawStoredGame.shadows
                  : true));

        const normalizeFpsLimitVal = (raw) => {
          const v = String(raw == null ? '' : raw).trim().toLowerCase().replace(/\s*fps$/, '');
          if (v === 'unlimited' || v === 'off' || v === 'none' || v === '0') return 'unlimited';
          if (v === '30' || v === '60' || v === '120' || v === '144') return v;
          return '';
        };
        const iniFpsLimit =
          existingIniMap && existingIniMap.has('fps_limit')
            ? normalizeFpsLimitVal(existingIniMap.get('fps_limit'))
            : '';
        const fpsLimitVal =
          iniFpsLimit ||
          normalizeFpsLimitVal(opts.fpsLimit) ||
          (!hasIniStorage && rawStoredGame ? normalizeFpsLimitVal(rawStoredGame.fpsLimit) : '') ||
          'unlimited';

        const iniHasZoom = Boolean(existingIniMap && existingIniMap.has('zoom_enabled'));
        const zoomEnabled = iniHasZoom
          ? parseIniBool(existingIniMap.get('zoom_enabled'), true)
          : (typeof opts.zoomEnabled === 'boolean'
              ? opts.zoomEnabled
              : (!hasIniStorage && rawStoredGame && typeof rawStoredGame.zoomEnabled === 'boolean'
                  ? rawStoredGame.zoomEnabled
                  : true));

        const iniWebRes =
          existingIniMap && existingIniMap.has('web_resolution')
            ? parseExplicitWebResolution(existingIniMap.get('web_resolution'))
            : '';
        const pickedWebRes = readWebResolutionPick() || '';
        const resolvedWebRes = iniWebRes || pickedWebRes;

        // Preserve live `ants.settings` without flushing factory defaults or stale JSON mirror keys over it.
        // Only perform legacy migration from raw `ants_uncles_game_settings_v1` when `ants.settings` does not exist yet
        // (once `ants.settings` exists, an absent key means default — e.g., a hotkey reset in `/play`).
        if (iniApi && root.localStorage) {
          try {
            const iniMap = existingIniMap || iniApi.parseIniText(rawIniVal || '');
            let dirty = false;
            if (!hasIniStorage && rawStoredGame) {
              const legacyPatch = { ...rawStoredGame };
              delete legacyPatch.displayMode;
              delete legacyPatch.fullscreen;
              delete legacyPatch.monitor;
              delete legacyPatch.resolution;
              delete legacyPatch.webResolution;
              delete legacyPatch.graphicsQualityExplicit;
              if (rawStoredGame.graphicsQualityExplicit !== true) {
                delete legacyPatch.graphicsQuality;
              }
              iniApi.applyGameSettingsToMap(iniMap, legacyPatch);
              dirty = true;
            }
            // Keep `ants.settings` (`web_resolution`) and `ants.web_res.v1` synced ONLY when explicitly set;
            // leave both unset otherwise so `/play` chooses desktop (1920x1080) vs mobile (1280x720) default cleanly.
            if (resolvedWebRes) {
              if (iniMap.get('web_resolution') !== resolvedWebRes) {
                iniMap.set('web_resolution', resolvedWebRes);
                dirty = true;
              }
              writeWebResolutionPick(resolvedWebRes);
            }
            if (iniMap.delete('display_mode')) dirty = true;
            if (iniMap.delete('fullscreen')) dirty = true;
            if (dirty) {
              const serialized = iniApi.serializeIniMap(iniMap);
              if (serialized) root.localStorage.setItem(ANTS_SETTINGS_INI_KEY, serialized);
              else root.localStorage.removeItem(ANTS_SETTINGS_INI_KEY);
            }
          } catch (_err) {}
        }
        const appendGraphicsParams = (params) => {
          if (graphicsQuality) params.set('quality', graphicsQuality);
          params.set('shadows', shadowsEnabled ? 'on' : 'off');
          if (fpsLimitVal && fpsLimitVal !== 'unlimited') params.set('fps_limit', fpsLimitVal);
          params.set('zoom_enabled', zoomEnabled ? 'on' : 'off');
        };
        const teamColorsSpec = normalizeTeamColorsSpec(opts.teamColors);
        const teamColorsSuffix = teamColorsSpec ? `&team_colors=${encodeURIComponent(teamColorsSpec)}` : '';
        if (opts.tutorial === true) {
          const params = new URLSearchParams();
          params.set('tutorial', '1');
          if (opts.name) {
            const cleanName = String(opts.name).trim();
            if (cleanName) {
              params.set('name', cleanName);
              try { if (root.sessionStorage) root.sessionStorage.setItem('ants.joinas', cleanName); } catch (_err) {}
            }
          }
          appendGraphicsParams(params);
          params.set('view', '3d');
          const tutorialUrl = `${baseUrl}/play?${params.toString()}`;
          root.location.href = tutorialUrl;
          return { ok: true, mode: 'browser', url: tutorialUrl };
        }
        if (opts.liveId || opts.replayFile) {
          const url = viewerUrl(opts.liveId ? 'spectate' : 'replay', opts.liveId || opts.replayFile);
          return { ok: true, mode: 'inline', url };
        }
        if (opts.room || opts.joinUrl) {
          if (
            opts.rejoinEntry &&
            typeof opts.rejoinEntry === 'object' &&
            typeof opts.rejoinEntry.name === 'string' &&
            typeof opts.rejoinEntry.text === 'string'
          ) {
            try {
              if (root.localStorage) {
                root.localStorage.setItem(opts.rejoinEntry.name, opts.rejoinEntry.text);
              }
            } catch (_err) {}
            try {
              if (root.sessionStorage) {
                root.sessionStorage.setItem(opts.rejoinEntry.name, opts.rejoinEntry.text);
              }
            } catch (_err) {}
          } else if (
            typeof opts.seatKey === 'string' &&
            /^[0-9a-fA-F]{32}$/.test(opts.seatKey.trim()) &&
            !/^0+$/.test(opts.seatKey.trim()) &&
            typeof opts.room === 'string' &&
            opts.room.trim() &&
            Number.isInteger(opts.seat) &&
            opts.seat >= 0 &&
            opts.seat <= 3
          ) {
            const joinPath = normalizeShardWsPath(opts.wsPath);
            const wsAddr = baseUrl.replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + joinPath;
            const keyName = `ants.rejoin.${opts.room.trim()}.${opts.seat}`;
            const keyPayload = JSON.stringify({
              k: opts.seatKey.trim().toLowerCase(),
              s: wsAddr,
              t: Date.now(),
            });
            try {
              if (root.localStorage) {
                root.localStorage.setItem(keyName, keyPayload);
              }
            } catch (_err) {}
            try {
              if (root.sessionStorage) {
                root.sessionStorage.setItem(keyName, keyPayload);
              }
            } catch (_err) {}
          }
          const params = new URLSearchParams();
          params.set('join', normalizeShardWsPath(opts.wsPath));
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
          if (opts.launchSync === true) {
            params.set('launchsync', '1');
          }
          if (opts.name) {
            const cleanName = String(opts.name).trim();
            if (cleanName) {
              params.set('name', cleanName);
              try { if (root.sessionStorage) root.sessionStorage.setItem('ants.joinas', cleanName); } catch (_err) {}
            }
          }
          if (lighting) params.set('lighting', lighting);
          appendGraphicsParams(params);
          params.set('view', '3d');
          const playUrl = `${baseUrl}/play?${params.toString()}${teamColorsSuffix}`;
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
        if (lighting) params.set('lighting', lighting);
        if (opts.fog === true) params.set('fog', opts.exploredStart === true ? 'explored' : 'on');
        appendGraphicsParams(params);
        params.set('view', '3d');
        const localUrl = `${baseUrl}/play?${params.toString()}${teamColorsSuffix}`;
        root.location.href = localUrl;
        return { ok: true, mode: 'browser', url: localUrl };
      },
      async loginDiscord() {
        const popupUrl = `${WEB_SERVER_URL}/hub/auth/account?next=popup`;
        const fallbackUrl = `${WEB_SERVER_URL}/hub/auth/account?next=home`;
        const popup = root.open(popupUrl, 'ants_discord_login', 'width=520,height=740,menubar=no,toolbar=no,status=no');
        if (!popup) {
          root.location.href = fallbackUrl;
          return { ok: true, mode: 'browser' };
        }
        return new Promise((resolve) => {
          let settled = false;
          let checking = false;
          let bc = null;
          let pollTimer = null;
          let timeoutTimer = null;
          let cancelTimer = null;

          const cleanup = () => {
            if (pollTimer) { clearInterval(pollTimer); pollTimer = null; }
            if (timeoutTimer) { clearTimeout(timeoutTimer); timeoutTimer = null; }
            if (cancelTimer) { clearTimeout(cancelTimer); cancelTimer = null; }
            try { root.removeEventListener('storage', onStorage); } catch (_err) {}
            try { root.removeEventListener('focus', onFocusOrVisible); } catch (_err) {}
            try { if (root.document) root.document.removeEventListener('visibilitychange', onFocusOrVisible); } catch (_err) {}
            if (bc) {
              try { bc.close(); } catch (_err) {}
              bc = null;
            }
          };

          const finish = (result) => {
            if (settled) return;
            settled = true;
            cleanup();
            resolve(result);
          };

          const checkAuth = async () => {
            if (settled || checking) return false;
            checking = true;
            try {
              const me = await fetchJson(`${WEB_SERVER_URL}/hub/me`, 2500);
              const devUser = me.ok && me.data && me.data.you && me.data.you.name ? String(me.data.you.name) : '';
              const authed = Boolean(devUser && me.data.authenticated !== false);
              if (authed) {
                finish({ ok: true, devUser, mode: 'browser' });
                return true;
              }
              return false;
            } finally {
              checking = false;
            }
          };

          const onStorage = (ev) => {
            if (ev && ev.key === 'ants_hub_auth_ts') {
              checkAuth();
            }
          };

          const onFocusOrVisible = async () => {
            if (settled) return;
            if (root.document && root.document.visibilityState === 'hidden') return;
            const ok = await checkAuth();
            if (ok || settled) return;
            // Discord's Cross-Origin-Opener-Policy severs popup.closed immediately while the user is still
            // authorizing, so only treat focus return as canceled after a short grace re-check.
            if (!popup || popup.closed) {
              if (cancelTimer) clearTimeout(cancelTimer);
              cancelTimer = setTimeout(async () => {
                cancelTimer = null;
                if (settled) return;
                const finalOk = await checkAuth();
                if (!finalOk && !settled && (!popup || popup.closed)) {
                  finish({ ok: false, canceled: true, mode: 'browser' });
                }
              }, 1200);
            }
          };

          try {
            if (typeof root.BroadcastChannel === 'function') {
              bc = new root.BroadcastChannel('ants_hub_auth');
              bc.onmessage = (ev) => {
                if (ev && ev.data && ev.data.t === 'auth-done') {
                  checkAuth();
                }
              };
            }
          } catch (_err) {
            bc = null;
          }

          try { root.addEventListener('storage', onStorage); } catch (_err) {}
          try { root.addEventListener('focus', onFocusOrVisible); } catch (_err) {}
          try { if (root.document) root.document.addEventListener('visibilitychange', onFocusOrVisible); } catch (_err) {}

          // Background /hub/me poll catches OAuth completion even when COOP severs popup.closed and storage is restricted.
          pollTimer = setInterval(() => {
            checkAuth();
          }, 1000);

          timeoutTimer = setTimeout(() => {
            finish({ ok: false, canceled: true, mode: 'browser' });
          }, 180000);
        });
      },
      async logoutDiscord() {
        const postLogout = async () => {
          try {
            const res = await fetch(`${WEB_SERVER_URL}/hub/logout`, {
              method: 'POST',
              credentials: 'include',
              cache: 'no-store',
            });
            return { res, err: null };
          } catch (err) {
            return { res: null, err };
          }
        };
        let attempt = await postLogout();
        if (attempt.res && attempt.res.ok) {
          return { ok: true, status: attempt.res.status };
        }
        const firstStatus = attempt.res ? Number(attempt.res.status) || 0 : 0;
        const isTransient = !attempt.res || firstStatus === 429 || firstStatus >= 500;
        if (isTransient) {
          let delayMs = 350;
          try {
            const ra = attempt.res && attempt.res.headers && typeof attempt.res.headers.get === 'function'
              ? attempt.res.headers.get('Retry-After')
              : null;
            const sec = ra !== null ? Number(ra) : NaN;
            if (Number.isFinite(sec) && sec > 0) {
              delayMs = Math.min(1500, Math.max(250, Math.round(sec * 1000)));
            }
          } catch (_err) {}
          await new Promise((resolve) => setTimeout(resolve, delayMs));
          attempt = await postLogout();
          if (attempt.res && attempt.res.ok) {
            return { ok: true, status: attempt.res.status, retried: true };
          }
        }
        const finalStatus = attempt.res ? Number(attempt.res.status) || 0 : 0;
        return {
          ok: false,
          status: finalStatus,
          error: finalStatus === 429
            ? 'Sign out was rate-limited. Please try again in a moment.'
            : 'Could not sign out right now. Please try again.',
        };
      },
      async openAdminPage() {
        const adminUrl = `${WEB_SERVER_URL}/admin`;
        openUrlInNewTabOrSelf(adminUrl);
        return { ok: true, mode: 'browser', url: adminUrl };
      },
      uploadChatImage(blobOrBytes, onProgress, signal) {
        return new Promise((resolve) => {
          const xhr = new XMLHttpRequest();
          let settled = false;
          const finish = (res) => {
            if (settled) return;
            settled = true;
            if (signal && onAbort) {
              try { signal.removeEventListener('abort', onAbort); } catch (_err) {}
            }
            resolve(res);
          };
          const onAbort = () => {
            try { xhr.abort(); } catch (_err) {}
            finish({ ok: false, status: 0, error: 'aborted', aborted: true });
          };
          if (signal) {
            if (signal.aborted) {
              finish({ ok: false, status: 0, error: 'aborted', aborted: true });
              return;
            }
            signal.addEventListener('abort', onAbort, { once: true });
          }
          xhr.open('POST', `${WEB_SERVER_URL}/hub/img/up`, true);
          xhr.withCredentials = true;
          xhr.timeout = 45000;
          xhr.setRequestHeader('Content-Type', 'application/octet-stream');
          xhr.setRequestHeader('X-Ants-Image', '1');
          if (xhr.upload && typeof onProgress === 'function') {
            xhr.upload.onprogress = (ev) => {
              if (ev && ev.lengthComputable && ev.total > 0) {
                onProgress(Math.max(0, Math.min(100, Math.round((ev.loaded / ev.total) * 100))));
              }
            };
          }
          xhr.onload = () => {
            let data = null;
            try { data = JSON.parse(xhr.responseText || ''); } catch (_err) {}
            if (xhr.status >= 200 && xhr.status < 300 && data && typeof data.id === 'string') {
              if (typeof onProgress === 'function') onProgress(100);
              finish({ ok: true, status: xhr.status, data });
            } else {
              const code = data && typeof data.error === 'string' ? data.error : '';
              finish({ ok: false, status: xhr.status || 0, error: code || 'wrong' });
            }
          };
          xhr.onerror = () => finish({ ok: false, status: 0, error: 'wrong' });
          xhr.ontimeout = () => finish({ ok: false, status: 0, error: 'wrong' });
          xhr.onabort = () => finish({ ok: false, status: 0, error: 'aborted', aborted: true });
          try {
            xhr.send(blobOrBytes);
          } catch (_err) {
            finish({ ok: false, status: 0, error: 'wrong' });
          }
        });
      },
      async saveChatImage(imgPath, suggestedName) {
        if (typeof imgPath !== 'string' || !/^\/hub\/img\/[0-9a-f]{32}\.(?:jpg|png|gif)$/.test(imgPath.trim())) {
          return { ok: false, error: 'Invalid image path.' };
        }
        const cleanPath = imgPath.trim();
        try {
          const res = await fetch(`${WEB_SERVER_URL}${cleanPath}`, {
            method: 'GET',
            credentials: 'same-origin',
            cache: 'no-store',
          });
          if (!res.ok) return { ok: false, error: 'Could not download image.' };
          const blob = await res.blob();
          const objUrl = root.URL.createObjectURL(blob);
          try {
            const a = root.document.createElement('a');
            a.href = objUrl;
            a.download = typeof suggestedName === 'string' && suggestedName.trim()
              ? suggestedName.trim()
              : cleanPath.slice('/hub/img/'.length);
            a.style.display = 'none';
            root.document.body.appendChild(a);
            a.click();
            root.document.body.removeChild(a);
          } finally {
            setTimeout(() => {
              try { root.URL.revokeObjectURL(objUrl); } catch (_err) {}
            }, 1500);
          }
          return { ok: true, saved: true };
        } catch (_err) {
          return { ok: false, error: 'Could not save image.' };
        }
      },
      async checkForUpdates() { return { ok: true, status: 'web', version: APP_VERSION }; },
      async installUpdate() { return { ok: false, error: 'Desktop updates require the installed client.' }; },
      async openExternal(url) {
        if (typeof url === 'string' && /^https?:\/\//i.test(url.trim())) {
          if (typeof root.open === 'function') root.open(url.trim(), '_blank', 'noopener,noreferrer');
          return { ok: true };
        }
        return { ok: false };
      },
      onUpdaterStatus() { return () => {}; },
      onGameStatus(callback) {
        if (typeof callback !== 'function') return () => {};
        statusListeners.add(callback);
        return () => statusListeners.delete(callback);
      },
      onDeeplinkJoin(callback) {
        return subscribeDeeplinkEvent(callback);
      },
      onSystemWake() {
        return () => {};
      },
      onCloseRequested() {
        return () => {};
      },
      async resolveWindowClose() {
        return { ok: false, action: 'cancel' };
      },
      async getLoginItemSettings() {
        return { ok: true, supported: false, openAtLogin: false };
      },
      async setLoginItemSettings() {
        return { ok: false, supported: false, openAtLogin: false };
      },
      async setDiscordPresence() {
        return { ok: false };
      },
      async loadCloudSettings() {
        try {
          const res = await fetch(`${WEB_SERVER_URL}/hub/settings`, {
            method: 'GET',
            credentials: 'same-origin',
            cache: 'no-store',
            headers: { Accept: 'application/json' },
          });
          if (!res.ok) return { ok: false, status: res.status, settings: null, updated: 0 };
          const data = await res.json();
          if (!data || typeof data !== 'object' || !data.settings || typeof data.settings !== 'object') {
            return { ok: true, status: res.status, settings: {}, updated: 0 };
          }
          return {
            ok: true,
            status: res.status,
            settings: data.settings,
            updated: typeof data.updated === 'number' ? data.updated : 0,
          };
        } catch (_err) {
          return { ok: false, status: 0, settings: null, updated: 0 };
        }
      },
      async saveCloudSettings(patch) {
        if (!patch || typeof patch !== 'object' || Array.isArray(patch)) {
          return { ok: false, status: 400, settings: null, updated: 0 };
        }
        try {
          const res = await fetch(`${WEB_SERVER_URL}/hub/settings`, {
            method: 'PUT',
            credentials: 'same-origin',
            cache: 'no-store',
            headers: {
              Accept: 'application/json',
              'Content-Type': 'application/json',
            },
            body: JSON.stringify(patch),
          });
          if (!res.ok) return { ok: false, status: res.status, settings: null, updated: 0 };
          const data = await res.json();
          return {
            ok: true,
            status: res.status,
            settings: data && data.settings && typeof data.settings === 'object' ? data.settings : {},
            updated: data && typeof data.updated === 'number' ? data.updated : 0,
          };
        } catch (_err) {
          return { ok: false, status: 0, settings: null, updated: 0 };
        }
      },
      async requestAttention() {
        return { ok: true, flashed: false };
      },
      async startVoiceDictation() {
        return { ok: false, unsupported: true };
      },
    };
  }

  function createElectronAdapter(bridge) {
    return {
      isElectron: true,
      getPlatformInfo: () => bridge.getPlatformInfo(),
      listMaps: () => bridge.listMaps(),
      cacheMapThumb: (mapName, hash) =>
        typeof bridge.cacheMapThumb === 'function'
          ? bridge.cacheMapThumb(mapName, hash)
          : Promise.resolve({ ok: false }),
      onMapsUpdated: (callback) =>
        typeof bridge.onMapsUpdated === 'function' ? bridge.onMapsUpdated(callback) : () => {},
      fetchMatchHistory: (options) => bridge.fetchMatchHistory(options),
      fetchMatchDetail: (id) =>
        typeof bridge.fetchMatchDetail === 'function'
          ? bridge.fetchMatchDetail(id)
          : bridge.fetchMatchHistory({ action: 'detail', id }),
      fetchDeathMap: (mapName) =>
        typeof bridge.fetchDeathMap === 'function'
          ? bridge.fetchDeathMap(mapName)
          : bridge.fetchMatchHistory({ action: 'deaths', map: mapName }),
      loadSettings: () => bridge.loadSettings(),
      saveSettings: (patch) => bridge.saveSettings(patch),
      loadGameSettings: () => bridge.loadGameSettings(),
      saveGameSettings: (patch) => bridge.saveGameSettings(patch),
      async resetAllSettings() {
        clearUiPreferenceStorage();
        if (typeof bridge.resetAllSettings === 'function') {
          return bridge.resetAllSettings();
        }
        const savedGame = await bridge.saveGameSettings({
          ...DEFAULT_GAME_SETTINGS,
          hotkeys: cloneDefaultHotkeys(),
        });
        const savedClient = await bridge.saveSettings({
          ...DEFAULT_SETTINGS,
        });
        return { settings: savedClient, gameSettings: savedGame };
      },
      fetchHubState: () => bridge.fetchHubState(),
      assignShard() {
        if (typeof bridge.assignShard !== 'function') {
          return Promise.resolve({ ok: true, shard: 'default', wsPath: '/ws', singleShard: true, noReadyShard: false });
        }
        return Promise.resolve(bridge.assignShard())
          .then((res) => {
            if (!res || typeof res !== 'object') {
              return { ok: true, shard: 'default', wsPath: '/ws', singleShard: true, noReadyShard: false };
            }
            if (res.noReadyShard) {
              return {
                ok: false,
                shard: '',
                wsPath: '/ws',
                singleShard: false,
                noReadyShard: true,
                error: typeof res.error === 'string' && res.error ? res.error : 'All game servers are currently draining. Please try again shortly.',
              };
            }
            return {
              ok: Boolean(res.ok !== false),
              shard: typeof res.shard === 'string' && res.shard ? res.shard : 'default',
              wsPath: normalizeShardWsPath(res.wsPath),
              singleShard: Boolean(res.singleShard),
              noReadyShard: false,
            };
          })
          .catch(() => ({ ok: true, shard: 'default', wsPath: '/ws', singleShard: true, noReadyShard: false }));
      },
      fetchHubPlayIdentity() {
        if (typeof bridge.fetchHubPlayIdentity !== 'function') {
          return Promise.resolve({ ok: false, authed: false, name: '', pass: '', you: null });
        }
        return Promise.resolve(bridge.fetchHubPlayIdentity())
          .then((res) => {
            if (!res || typeof res !== 'object') {
              return { ok: false, authed: false, name: '', pass: '', you: null };
            }
            const name = typeof res.name === 'string' ? res.name.trim() : '';
            const rawPass = typeof res.pass === 'string' ? res.pass.trim() : '';
            const pass = /^[0-9]{1,12}\.[0-9a-f]{32}$/.test(rawPass) ? rawPass : '';
            return {
              ok: true,
              authed: Boolean(res.authed || name),
              name,
              pass,
              you: res.you && typeof res.you === 'object' ? res.you : null,
            };
          })
          .catch(() => ({ ok: false, authed: false, name: '', pass: '', you: null }));
      },
      checkActiveMatch: (options) =>
        typeof bridge.checkActiveMatch === 'function'
          ? bridge.checkActiveMatch(options)
          : Promise.resolve({ ok: true, match: null }),
      takeLobbyReturnKey: (room) =>
        typeof bridge.takeLobbyReturnKey === 'function'
          ? bridge.takeLobbyReturnKey(room)
          : Promise.resolve({ ok: false }),
      forgetRejoinOffer: (room) =>
        typeof bridge.forgetRejoinOffer === 'function'
          ? bridge.forgetRejoinOffer(room)
          : Promise.resolve({ ok: false }),
      saveActiveMatch: (payload) =>
        typeof bridge.saveActiveMatch === 'function'
          ? bridge.saveActiveMatch(payload)
          : Promise.resolve({ ok: false }),
      clearActiveMatch: (payload) =>
        typeof bridge.clearActiveMatch === 'function'
          ? bridge.clearActiveMatch(payload)
          : Promise.resolve({ ok: false }),
      rejoinActiveMatch: (options) =>
        typeof bridge.rejoinActiveMatch === 'function'
          ? bridge.rejoinActiveMatch(options)
          : Promise.resolve({ ok: false, error: 'Rejoin is unavailable.' }),
      loginDiscord: () => (typeof bridge.loginDiscord === 'function' ? bridge.loginDiscord() : Promise.resolve({ ok: false })),
      logoutDiscord: () => (typeof bridge.logoutDiscord === 'function' ? bridge.logoutDiscord() : Promise.resolve({ ok: false })),
      openAdminPage: () =>
        typeof bridge.openAdminWindow === 'function'
          ? bridge.openAdminWindow()
          : Promise.resolve({ ok: false, error: 'Admin window is unavailable.' }),
      async uploadChatImage(blobOrBytes, onProgress) {
        if (typeof bridge.uploadChatImage !== 'function') {
          return { ok: false, status: 503, error: 'off' };
        }
        let payload = blobOrBytes;
        if (blobOrBytes && typeof blobOrBytes.arrayBuffer === 'function') {
          payload = new Uint8Array(await blobOrBytes.arrayBuffer());
        } else if (blobOrBytes instanceof ArrayBuffer) {
          payload = new Uint8Array(blobOrBytes);
        }
        if (typeof onProgress === 'function') onProgress(20);
        const res = await bridge.uploadChatImage(payload);
        if (res && res.ok && typeof onProgress === 'function') onProgress(100);
        return res || { ok: false, status: 0, error: 'wrong' };
      },
      saveChatImage: (imgPath, suggestedName) =>
        typeof bridge.saveChatImage === 'function'
          ? bridge.saveChatImage(imgPath, suggestedName)
          : Promise.resolve({ ok: false, error: 'Save is unavailable.' }),
      checkForUpdates: () => (typeof bridge.checkForUpdates === 'function' ? bridge.checkForUpdates() : Promise.resolve({ ok: true, status: 'dev' })),
      installUpdate: () => (typeof bridge.installUpdate === 'function' ? bridge.installUpdate() : Promise.resolve({ ok: false })),
      onUpdaterStatus: (callback) => (typeof bridge.onUpdaterStatus === 'function' ? bridge.onUpdaterStatus(callback) : () => {}),
      leaveOnlineGame: () => bridge.leaveOnlineGame(),
      launchGame: (options) => bridge.launchGame(options),
      onGameStatus: (callback) => bridge.onGameStatus(callback),
      onDeeplinkJoin: (callback) => {
        if (typeof callback !== 'function') return () => {};
        return typeof bridge.onDeeplinkJoin === 'function'
          ? bridge.onDeeplinkJoin((payload) => {
              const room = typeof payload === 'string' ? payload : payload && typeof payload.room === 'string' ? payload.room : '';
              if (room) callback(room);
            })
          : () => {};
      },
      onSystemWake: (callback) =>
        typeof bridge.onSystemWake === 'function' ? bridge.onSystemWake(callback) : () => {},
      onCloseRequested: (callback) =>
        typeof bridge.onCloseRequested === 'function' ? bridge.onCloseRequested(callback) : () => {},
      resolveWindowClose: (payload) =>
        typeof bridge.resolveWindowClose === 'function'
          ? bridge.resolveWindowClose(payload)
          : Promise.resolve({ ok: false, action: 'cancel' }),
      getLoginItemSettings: () =>
        typeof bridge.getLoginItemSettings === 'function'
          ? bridge.getLoginItemSettings()
          : Promise.resolve({ ok: true, supported: false, openAtLogin: false }),
      setLoginItemSettings: (enabled) =>
        typeof bridge.setLoginItemSettings === 'function'
          ? bridge.setLoginItemSettings(Boolean(enabled))
          : Promise.resolve({ ok: false, supported: false, openAtLogin: false }),
      setDiscordPresence: (presence) =>
        typeof bridge.setDiscordPresence === 'function'
          ? bridge.setDiscordPresence(presence)
          : Promise.resolve({ ok: false }),
      openExternal: (url) =>
        typeof bridge.openExternal === 'function'
          ? bridge.openExternal(url)
          : Promise.resolve({ ok: false }),
      loadCloudSettings: () =>
        typeof bridge.loadCloudSettings === 'function'
          ? bridge.loadCloudSettings()
          : Promise.resolve({ ok: false, status: 0, settings: null, updated: 0 }),
      saveCloudSettings: (patch) =>
        typeof bridge.saveCloudSettings === 'function'
          ? bridge.saveCloudSettings(patch)
          : Promise.resolve({ ok: false, status: 0, settings: null, updated: 0 }),
      requestAttention: () =>
        typeof bridge.requestAttention === 'function'
          ? bridge.requestAttention()
          : Promise.resolve({ ok: false, flashed: false }),
      startVoiceDictation: () =>
        typeof bridge.startVoiceDictation === 'function'
          ? Promise.resolve(bridge.startVoiceDictation()).catch(() => ({ ok: false }))
          : Promise.resolve({ ok: false, unsupported: true }),
    };
  }

  const adapter = HAS_ELECTRON_BRIDGE ? createElectronAdapter(root.antsBridge) : createWebBridge();
  adapter.viewerUrl = viewerUrl;
  adapter.APP_VERSION = APP_VERSION;
  adapter.computeLobbyPool = computeLobbyPool;
  adapter.parseRoomSlot = parseRoomSlot;
  adapter.roomCodeForSlot = roomCodeForSlot;
  adapter.computeSlotLayout = computeSlotLayout;
  adapter.normalizeShardWsPath = normalizeShardWsPath;
  adapter.lobbyPool = root.AntsLobbyPool || null;
  adapter.normalizeServerUrl = normalizeServerUrl;
  adapter.normalizeCloseAction = normalizeCloseAction;
  adapter.normalizeTeamColorsSpec = normalizeTeamColorsSpec;
  adapter.DEFAULT_SETTINGS = { ...DEFAULT_SETTINGS };
  adapter.DEFAULT_GAME_SETTINGS = { ...DEFAULT_GAME_SETTINGS, hotkeys: cloneDefaultHotkeys() };
  adapter.RESET_WEB_STORAGE_KEYS = RESET_WEB_STORAGE_KEYS.slice();

  root.AntsPlatform = adapter;
})(window);
