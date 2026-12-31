(function () {
  'use strict';

  const platform = window.AntsPlatform;
  const POLL_INTERVAL_MS = 2000;
  const POOL_BASE_SIZE = 25;
  const POOL_STEP_SIZE = 10;
  const MAX_CHAT_LINES = 100;
  const HUB_PING_INTERVAL_MS = 10000;
  const DESKTOP_BEACON_URL = 'http://127.0.0.1:41998';

  const RTT_UNKNOWN_SENTINEL = 0xffff;

  const SEAT_META = [
    { index: 0, name: 'Green Colony', shortName: 'Green', cls: 'green', swatch: 'g', hex: '#22c55e' },
    { index: 1, name: 'Red Colony', shortName: 'Red', cls: 'red', swatch: 'r', hex: '#ef4444' },
    { index: 2, name: 'Blue Colony', shortName: 'Blue', cls: 'blue', swatch: 'b', hex: '#3b82f6' },
    { index: 3, name: 'Black Colony', shortName: 'Black', cls: 'black', swatch: 'k', hex: '#3a3f4a' },
  ];

  const CUSTOM_COLOR_SWATCHES = [
    { name: 'Royal Purple', hex: '#9b59b6' },
    { name: 'Cyan', hex: '#06b6d4' },
    { name: 'Gold', hex: '#f59e0b' },
    { name: 'Hot Pink', hex: '#ec4899' },
    { name: 'Teal', hex: '#14b8a6' },
    { name: 'Tangerine', hex: '#f97316' },
    { name: 'Lime', hex: '#84cc16' },
    { name: 'Silver', hex: '#cbd5e1' },
  ];

  const LOBBY_TILE_ART = [
    'ant_worker_green_l.png',
    'ant_worker_blue_r.png',
    'ant_combat_red_r.png',
    'ant_combat_black_l.png',
    'ant_thief_blue_l.png',
    'ant_thief_green_r.png',
    'ant_bomber_black_r.png',
    'ant_bomber_red_l.png',
    'ant_swimmer_blue_r.png',
    'ant_swimmer_green_l.png',
    'ant_fire_red_l.png',
    'ant_fire_black_r.png',
  ];

  const SIDEBAR_ANT_SHOWCASE = [
    { primary: 'ant_fire_red_l.png', flank: 'ant_worker_blue_r.png', tag: 'Colony Vanguard', label: 'Red Fire \u00b7 Blue Worker' },
    { primary: 'ant_combat_black_l.png', flank: 'ant_thief_green_r.png', tag: 'Raid Squad', label: 'Black Combat \u00b7 Green Thief' },
    { primary: 'ant_bomber_red_l.png', flank: 'ant_swimmer_blue_r.png', tag: 'Siege Specialists', label: 'Red Bomber \u00b7 Blue Swimmer' },
    { primary: 'ant_thief_blue_l.png', flank: 'ant_fire_black_r.png', tag: 'Shadow Strike', label: 'Blue Thief \u00b7 Black Fire' },
    { primary: 'ant_swimmer_green_l.png', flank: 'ant_combat_red_r.png', tag: 'River Assault', label: 'Green Swimmer \u00b7 Red Combat' },
    { primary: 'ant_worker_green_l.png', flank: 'ant_bomber_black_r.png', tag: 'Colony Core', label: 'Green Worker \u00b7 Black Bomber' },
  ];

  // Per-sprite optical scale normalization for the bottom-right sidebar showcase (Preview 11)
  const SIDEBAR_ANT_OPTICAL_SCALE = Object.freeze({
    'ant_worker_green_l.png': 0.97,
    'ant_worker_blue_r.png': 0.97,
    'ant_bomber_black_r.png': 1.07,
    'ant_bomber_red_l.png': 1.05,
    'ant_combat_black_l.png': 1.05,
    'ant_combat_red_r.png': 1.09,
    'ant_fire_red_l.png': 1.01,
    'ant_fire_black_r.png': 1.01,
    'ant_swimmer_blue_r.png': 1.00,
    'ant_swimmer_green_l.png': 1.04,
    'ant_thief_blue_l.png': 1.01,
    'ant_thief_green_r.png': 1.02,
  });

  const LIGHTING_LABELS = {
    day: 'Daylight',
    sunset: 'Golden Sunset',
    night: 'Moonlit Night',
    twilight: 'Dusk & Twilight',
    overcast: 'Overcast Morning',
    storm: 'Rain Storm',
    snow: 'Snow Storm',
  };

  function createDefaultSeats() {
    return [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }];
  }

  function computeSlotLayoutSafe(lobbies, live) {
    if (window.AntsLobbyPool && typeof window.AntsLobbyPool.computeSlotLayout === 'function') {
      return window.AntsLobbyPool.computeSlotLayout(lobbies, live, POOL_BASE_SIZE, POOL_STEP_SIZE);
    }
    if (typeof platform.computeSlotLayout === 'function') {
      return platform.computeSlotLayout(lobbies, live, POOL_BASE_SIZE, POOL_STEP_SIZE);
    }
    const pool = platform.computeLobbyPool((lobbies ? lobbies.length : 0) + (live ? live.length : 0), POOL_BASE_SIZE, POOL_STEP_SIZE);
    const assignedLobbies = (lobbies || []).map((r, i) => ({ ...r, slot: i + 1 }));
    const assignedLive = (live || []).map((m, i) => ({ ...m, slot: assignedLobbies.length + i + 1 }));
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

  function parseRoomSlotSafe(code) {
    if (window.AntsLobbyPool && typeof window.AntsLobbyPool.parseRoomSlot === 'function') {
      return window.AntsLobbyPool.parseRoomSlot(code);
    }
    if (typeof platform.parseRoomSlot === 'function') return platform.parseRoomSlot(code);
    return 0;
  }

  function roomCodeForSlotSafe(slotNumber, isPrivate) {
    if (window.AntsLobbyPool && typeof window.AntsLobbyPool.roomCodeForSlot === 'function') {
      return window.AntsLobbyPool.roomCodeForSlot(slotNumber, isPrivate);
    }
    return platform.roomCodeForSlot(slotNumber, isPrivate);
  }

  const SAFE_LOBBY_ART_FILES = Object.freeze(new Set(LOBBY_TILE_ART));

  function lobbyArtSrcForFile(file) {
    const safeFile = typeof file === 'string' && SAFE_LOBBY_ART_FILES.has(file) ? file : LOBBY_TILE_ART[0];
    return `${platform.isElectron ? '../../assets/ui_3d/lobby_art/' : '/assets/ui_3d/lobby_art/'}${safeFile}`;
  }

  function lobbyArtSrcForSlot(slotNumber) {
    const num = Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : 1;
    const file = LOBBY_TILE_ART[(num - 1) % LOBBY_TILE_ART.length];
    return lobbyArtSrcForFile(file);
  }

  function buildTileArtImg(slotNumber) {
    const img = el('img', 'tile-art-bg');
    img.src = lobbyArtSrcForSlot(slotNumber);
    img.alt = '';
    img.loading = 'lazy';
    img.setAttribute('aria-hidden', 'true');
    img.onerror = () => { img.style.display = 'none'; };
    return img;
  }

  const SHARD_WS_PATH_RE = /^\/ws(?:\/[a-z0-9_-]{1,32})?$/;

  function normalizeShardWsPath(raw) {
    if (platform && typeof platform.normalizeShardWsPath === 'function') {
      return platform.normalizeShardWsPath(raw);
    }
    const s = typeof raw === 'string' ? raw.trim() : '';
    return SHARD_WS_PATH_RE.test(s) ? s : '/ws';
  }

  function toGameWsUrl(rawUrl, wsPath) {
    const base = platform.normalizeServerUrl(rawUrl);
    if (!base) return '';
    const path = normalizeShardWsPath(wsPath !== undefined ? wsPath : (state && state.lobby ? state.lobby.wsPath : '/ws'));
    return base.replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + path;
  }

  function getLocalPlatformByte() {
    const NET = window.AntsLobbyNet;
    if (!NET || !NET.OS) return 0;
    const osInfo = state.platformInfo && state.platformInfo.os ? String(state.platformInfo.os).toLowerCase() : '';
    if (platform.isElectron) {
      if (osInfo === 'win32') return NET.OS.Windows;
      if (osInfo === 'darwin') return NET.OS.Macos;
      if (osInfo === 'linux') return NET.OS.Linux;
      return NET.OS.Other;
    }
    const ua = (navigator.userAgent || '').toLowerCase();
    let baseOs = NET.OS.Other;
    if (ua.includes('win')) baseOs = NET.OS.Windows;
    else if (ua.includes('mac')) baseOs = NET.OS.Macos;
    else if (ua.includes('linux')) baseOs = NET.OS.Linux;
    return baseOs | (NET.PLATFORM_BROWSER || 0x10);
  }

  function normalizePingMs(raw) {
    if (typeof raw !== 'number' || !Number.isFinite(raw)) return null;
    if (raw < 0 || raw >= RTT_UNKNOWN_SENTINEL || raw > 9999) return null;
    return Math.round(raw);
  }

  function sanitizeCustomColorHex(raw) {
    if (typeof raw !== 'string') return '';
    const v = raw.trim();
    return /^#[0-9a-fA-F]{6}$/.test(v) ? v.toLowerCase() : '';
  }

  function sanitizeCustomColorsArray(raw) {
    const out = ['', '', '', ''];
    if (!Array.isArray(raw)) return out;
    for (let i = 0; i < 4; i++) {
      out[i] = sanitizeCustomColorHex(raw[i]);
    }
    return out;
  }

  function hexToRgba(hex, alpha) {
    const clean = sanitizeCustomColorHex(hex);
    if (!clean) return '';
    const r = parseInt(clean.slice(1, 3), 16);
    const g = parseInt(clean.slice(3, 5), 16);
    const b = parseInt(clean.slice(5, 7), 16);
    return `rgba(${r}, ${g}, ${b}, ${alpha})`;
  }

  function describeColorName(hex) {
    const clean = sanitizeCustomColorHex(hex);
    if (!clean) return '';
    const r = parseInt(clean.slice(1, 3), 16) / 255;
    const g = parseInt(clean.slice(3, 5), 16) / 255;
    const b = parseInt(clean.slice(5, 7), 16) / 255;
    const max = Math.max(r, g, b);
    const min = Math.min(r, g, b);
    const d = max - min;
    const l = (max + min) / 2;
    const s = d === 0 ? 0 : d / (1 - Math.abs(2 * l - 1));

    if (s < 0.12 || d < 0.09) {
      if (l < 0.14) return 'Black';
      if (l < 0.30) return 'Charcoal';
      if (l < 0.62) return 'Gray';
      if (l < 0.86) return 'Silver';
      return 'White';
    }

    let h = 0;
    if (max === r) h = ((g - b) / d) % 6;
    else if (max === g) h = (b - r) / d + 2;
    else h = (r - g) / d + 4;
    h *= 60;
    if (h < 0) h += 360;

    if (h >= 12 && h < 48 && l < 0.38 && s < 0.65) return 'Brown';
    if (h < 12 || h >= 346) return l > 0.66 ? 'Pink' : (l < 0.36 ? 'Crimson' : 'Red');
    if (h < 22) return l > 0.60 ? 'Coral' : 'Orange';
    if (h < 36) return 'Orange';
    if (h < 50) return 'Gold';
    if (h < 68) return 'Yellow';
    if (h < 95) return 'Lime';
    if (h < 152) return l > 0.68 ? 'Mint' : 'Green';
    if (h < 178) return 'Teal';
    if (h < 200) return 'Cyan';
    if (h < 222) return 'Sky';
    if (h < 248) return 'Blue';
    if (h < 268) return 'Indigo';
    if (h < 296) return l > 0.62 ? 'Violet' : 'Purple';
    if (h < 326) return 'Magenta';
    return 'Pink';
  }

  function getSeatColorShortName(seatIdx) {
    const meta = SEAT_META[seatIdx] || SEAT_META[0];
    const customHex = sanitizeCustomColorHex(state.lobby && state.lobby.customColors && state.lobby.customColors[seatIdx]);
    if (customHex) {
      return describeColorName(customHex) || meta.shortName;
    }
    return meta.shortName;
  }

  function getSeatColonyName(seatIdx) {
    const meta = SEAT_META[seatIdx] || SEAT_META[0];
    const customHex = sanitizeCustomColorHex(state.lobby && state.lobby.customColors && state.lobby.customColors[seatIdx]);
    if (customHex) {
      const label = describeColorName(customHex);
      if (label) return `${label} Colony`;
    }
    return meta.name;
  }

  function isLightHexColor(hex) {
    const clean = sanitizeCustomColorHex(hex);
    if (!clean) return false;
    const r = parseInt(clean.slice(1, 3), 16);
    const g = parseInt(clean.slice(3, 5), 16);
    const b = parseInt(clean.slice(5, 7), 16);
    return (0.299 * r + 0.587 * g + 0.114 * b) > 170;
  }

  function getSeatColorInitial(seatIdx) {
    const label = getSeatColorShortName(seatIdx);
    const api = window.AntsLobbyTeams;
    if (api && typeof api.getSeatShortInitial === 'function') {
      return api.getSeatShortInitial(label, seatIdx);
    }
    if (label && label.toLowerCase() === 'black') return 'K';
    return label ? label.charAt(0).toUpperCase() : (['G', 'R', 'B', 'K'][seatIdx] || '?');
  }

  function pingBarTier(pingMs) {
    const rounded = normalizePingMs(pingMs);
    if (rounded === null) return 'ping-unknown';
    if (rounded <= 50) return 'ping-good';
    if (rounded <= 100) return 'ping-ok';
    if (rounded <= 180) return 'ping-fair';
    return 'ping-poor';
  }

  function pingQualityLabel(pingMs) {
    const rounded = normalizePingMs(pingMs);
    if (rounded === null) return '';
    if (rounded <= 50) return 'Good';
    if (rounded <= 100) return 'OK';
    if (rounded <= 180) return 'Fair';
    return 'Poor';
  }

  function formatPingPopoverText(pingMs, unknownLabel) {
    const rounded = normalizePingMs(pingMs);
    if (rounded === null) {
      return unknownLabel || 'Ping unavailable';
    }
    const msText = rounded === 0 ? '<1 ms' : `${rounded} ms`;
    return `${msText} \u00b7 ${pingQualityLabel(rounded)}`;
  }

  const PING_POPOVER_AUTO_DISMISS_MS = 3500;
  let activePingPopover = null;

  function closePingPopover() {
    if (!activePingPopover) return;
    const prev = activePingPopover;
    activePingPopover = null;
    if (prev.timer && typeof clearTimeout === 'function') clearTimeout(prev.timer);
    if (typeof prev.cleanup === 'function') {
      try { prev.cleanup(); } catch (_err) {}
    }
    if (prev.anchor && prev.anchor.setAttribute) {
      try { prev.anchor.setAttribute('aria-expanded', 'false'); } catch (_err) {}
    }
    if (prev.el && prev.el.parentNode) {
      try { prev.el.parentNode.removeChild(prev.el); } catch (_err) {}
    }
  }

  function togglePingPopover(anchorEl, info) {
    if (activePingPopover && activePingPopover.anchor === anchorEl) {
      closePingPopover();
      return;
    }
    closePingPopover();
    if (!anchorEl || typeof document === 'undefined' || !document.body) return;
    const opts = info && typeof info === 'object' ? info : {};
    const rounded = normalizePingMs(opts.pingMs);
    const tier = pingBarTier(rounded);
    const pop = el('div', `ping-popover ${tier}`);
    pop.setAttribute('role', 'status');
    pop.setAttribute('aria-live', 'polite');

    const dot = el('span', 'ping-popover-dot');
    dot.setAttribute('aria-hidden', 'true');
    pop.appendChild(dot);

    const textWrap = el('span', 'ping-popover-text');
    const cleanName = typeof opts.playerName === 'string' ? opts.playerName.trim() : '';
    const latencyLabel = formatPingPopoverText(rounded, opts.unknownLabel || 'Ping unavailable');
    textWrap.textContent = cleanName ? `${cleanName}: ${latencyLabel}` : latencyLabel;
    pop.appendChild(textWrap);

    document.body.appendChild(pop);
    if (anchorEl.setAttribute) anchorEl.setAttribute('aria-expanded', 'true');

    // Anchor cleanly above (or below if near top) the tapped ping bars, clamped inside viewport.
    if (typeof anchorEl.getBoundingClientRect === 'function' && pop.style) {
      const rect = anchorEl.getBoundingClientRect();
      const popRect = typeof pop.getBoundingClientRect === 'function' ? pop.getBoundingClientRect() : { width: 150, height: 28 };
      const vw = (typeof window !== 'undefined' && window.innerWidth) || 360;
      const vh = (typeof window !== 'undefined' && window.innerHeight) || 640;
      const pad = 8;
      const popW = popRect.width || 150;
      const popH = popRect.height || 28;
      let left = rect.left + rect.width / 2 - popW / 2;
      if (left + popW > vw - pad) left = vw - popW - pad;
      if (left < pad) left = pad;
      let top = rect.top - popH - 8;
      if (top < pad) top = rect.bottom + 8;
      if (top + popH > vh - pad) top = Math.max(pad, vh - popH - pad);
      pop.style.left = `${Math.round(left)}px`;
      pop.style.top = `${Math.round(top)}px`;
    }

    const onOutside = (ev) => {
      if (!activePingPopover) return;
      const target = ev && ev.target;
      if (target && (pop.contains(target) || (anchorEl.contains && anchorEl.contains(target)))) return;
      closePingPopover();
    };
    const onKey = (ev) => {
      if (ev && ev.key === 'Escape') closePingPopover();
    };
    const onDismiss = () => closePingPopover();
    const attachTimer = setTimeout(() => {
      if (!activePingPopover || activePingPopover.el !== pop) return;
      document.addEventListener('pointerdown', onOutside, true);
      document.addEventListener('click', onOutside, true);
      document.addEventListener('keydown', onKey, true);
      window.addEventListener('scroll', onDismiss, true);
      window.addEventListener('resize', onDismiss);
      window.addEventListener('blur', onDismiss);
    }, 0);
    const autoTimer = setTimeout(() => {
      if (activePingPopover && activePingPopover.el === pop) closePingPopover();
    }, PING_POPOVER_AUTO_DISMISS_MS);

    activePingPopover = {
      el: pop,
      anchor: anchorEl,
      timer: autoTimer,
      cleanup: () => {
        clearTimeout(attachTimer);
        document.removeEventListener('pointerdown', onOutside, true);
        document.removeEventListener('click', onOutside, true);
        document.removeEventListener('keydown', onKey, true);
        window.removeEventListener('scroll', onDismiss, true);
        window.removeEventListener('resize', onDismiss);
        window.removeEventListener('blur', onDismiss);
      },
    };
  }

  function buildPingBars(pingMs, unknownLabel, opts) {
    const rounded = normalizePingMs(pingMs);
    const cls = pingBarTier(rounded);
    const wrap = el('button', `ping-bars ${cls}`);
    wrap.type = 'button';
    const tooltip =
      rounded !== null
        ? rounded === 0
          ? 'Ping: <1 ms'
          : `Ping: ${rounded} ms`
        : unknownLabel || 'Measuring ping...';
    wrap.title = tooltip;
    wrap.setAttribute('aria-label', `${tooltip} (tap for latency details)`);
    wrap.setAttribute('aria-expanded', 'false');
    for (let i = 0; i < 4; i++) wrap.appendChild(document.createElement('i'));
    if (typeof wrap.addEventListener === 'function') {
      const playerName = opts && typeof opts.playerName === 'string' ? opts.playerName : '';
      const fallbackUnknown = unknownLabel || 'Ping unavailable';
      wrap.addEventListener('click', (ev) => {
        if (ev && typeof ev.preventDefault === 'function') ev.preventDefault();
        if (ev && typeof ev.stopPropagation === 'function') ev.stopPropagation();
        if (typeof togglePingPopover === 'function') {
          togglePingPopover(wrap, { pingMs: rounded, playerName, unknownLabel: fallbackUnknown });
        }
      });
    }
    return { node: wrap, tooltip };
  }

  const OFFICIAL_PREVIEW_3D_MAP = {
    'treasure.lvl': 'preview_treasure.png',
    'gauntlet.lvl': 'preview_gauntlet.png',
    'islands.lvl': 'preview_islands.png',
    'medium.lvl': 'preview_medium.png',
    'small.lvl': 'preview_small.png',
    'tiny.lvl': 'preview_tiny.png',
  };

  const OFFICIAL_PREVIEW_FALLBACK = {
    'treasure.lvl': '../../web/front/preview_treasure.png',
    'gauntlet.lvl': '../../web/front/preview_gauntlet.png',
    'islands.lvl': '../../web/front/preview_islands.png',
    'medium.lvl': '../../web/front/preview_medium.png',
    'small.lvl': '../../web/front/preview_small.png',
    'tiny.lvl': '../../web/front/preview_tiny.png',
  };

  const state = {
    activeView: 'hub',
    hubFilter: 'all',
    lobbyViewMode: 'list',
    sidebarFilter: 'all',
    chatExpanded: true,
    activeChatTab: 'global',
    chatUnread: 0,
    roomChatUnread: 0,
    chatScrollTop: { global: null, room: null },
    discordUser: null,
    playIdentity: { name: '', pass: '', fetchedAt: 0 },
    lobbyPassTimer: null,
    lobbyConnectSeq: 0,
    updaterStatus: { status: 'idle', version: '' },
    protocolGuard: {
      status: 'unknown',
      mismatch: false,
      reason: 'unknown',
      clientProtocol: null,
      serverProtocol: null,
      binaryProtocol: null,
      lobbyProtocol: null,
      headline: '',
      detail: '',
      shortBadge: '',
      canHostOnline: true,
      canJoinOnline: true,
      canReadyOrStartOnline: true,
    },
    protocolRejectedMismatch: false,
    protocolAutoUpdateKey: '',
    hubSupportsClientProto: false,
    hubGameProtocol: null,
    versionGuard: {
      status: 'unknown',
      outdated: false,
      visible: false,
      suppressedByProtocolMismatch: false,
      reason: 'unknown',
      clientVersion: null,
      serverVersion: null,
      headline: '',
      detail: '',
      shortBadge: '',
    },
    versionAutoUpdateKey: '',
    hubGameVersion: null,
    webTabGuardCtrl: null,
    webTabGuard: {
      enabled: false,
      mode: 'active',
      ownsSession: true,
      canTransfer: false,
      peer: null,
      banner: null,
    },
    webTabInitialDeepLinksApplied: false,
    webWatchChannel: null,
    gameLaunching: false,
    gameRunning: false,
    gameOnScorecard: false,
    gameLaunchKind: '',
    spectateMap: '',
    activeMatchMeta: null,
    rejoinMatchOffer: null,
    rejoinCheckInFlight: false,
    rejoinRecheckQueued: false,
    rejoinLastCheckAt: 0,
    rejoinLaunching: false,
    dismissedRejoinSig: '',
    rejoinRefreshTimer: null,
    platformInfo: { os: 'web', displays: [], binaryPath: '', serverUrl: platform.DEFAULT_SETTINGS.serverUrl, devMode: false },
    settings: { ...platform.DEFAULT_SETTINGS },
    maps: [],
    lastMapsRefreshAt: 0,
    mapPickerCtrl: null,
    selectedMapImgSeq: 0,
    sidebarShowcaseIdx: 0,
    sidebarShowcaseTimer: null,
    hub: {
      online: false,
      serverUrl: platform.DEFAULT_SETTINGS.serverUrl,
      devMode: false,
      lobbies: [],
      live: [],
      stats: null,
      serverProtocol: null,
      serverAppVersion: null,
      pool: platform.computeLobbyPool(0, POOL_BASE_SIZE, POOL_STEP_SIZE),
      layout: computeSlotLayoutSafe([], []),
      startingBridge: new Map(),
      startingBridgeTimer: null,
      error: '',
    },
    lobby: {
      visibility: 'public',
      pendingVisibility: '',
      roomCode: '',
      roomTitle: '',
      titleDebounceTimer: null,
      slotNumber: null,
      seatTeams: 0,
      teamsExpanded: false,
      gameMode: 'highest-score',
      fog: false,
      exploredStart: false,
      lighting: 'day',
      countdown: 10,
      selectedMapName: 'TREASURE.LVL',
      seats: createDefaultSeats(),
      customColors: ['', '', '', ''],
      chatLines: [],
      connected: false,
      connecting: false,
      isLeader: true,
      youSeat: 0,
      leaderSeat: 0,
      ready: false,
      wasAllGuestsReady: false,
      serverRoom: null,
      joinMode: false,
      starting: false,
      wasEverPublic: false,
      fromExternal: false,
      wsPath: '/ws',
      lastMatchReturn: null,
      returnRetryTimer: null,
      pendingPlan: null,
      startAfterPlanSync: false,
    },
    colorPopover: { seatIdx: -1, el: null, anchor: null, onOutside: null, onKey: null, broadcastTimer: null },
    lobbyClient: null,
    scorecardHoldClient: null,
    scorecardHoldRetryTimer: null,
    scorecardHoldSeq: 0,
    planSyncTimer: null,
    toastTimer: null,
    toastFadeTimer: null,
    wsChatStatusMode: 'connecting',
    mapMakerLoadedUrl: '',
    mapMakerPendingUrl: '',
    ws: null,
    wsConnected: false,
    wsAuthenticated: false,
    wsReconnectTimer: null,
    wsConnectTimer: null,
    wsLivenessTimer: null,
    wsStabilityTimer: null,
    wsBackoffAttempt: 0,
    wsBackoffMs: 2000,
    wsRefreshWatchdog: null,
    wsConnectStartedAt: 0,
    wsNextRetryAt: 0,
    wsRetryStatusTimer: null,
    wsSawWelcome: false,
    guestAuthRetry: false,
    cloudSettingsSyncedFor: '',
    unmatchedPlaySince: new Map(),
    lastSelfOpaquePlayResyncSig: '',
    wsReconnecting: false,
    splashDone: false,
    initialAuthResolved: false,
    initialAuthSignedIn: false,
    initialAuthProbePromise: null,
    hubLoginDisabled: false,
    welcomeFallbackTimer: null,
    wsController: null,
    wsPingTimer: null,
    wsPingSentAt: 0,
    wsPingSentHidden: false,
    wsPingHiddenSinceSend: false,
    wsPingWarmupTimer: null,
    wsPingSamplesCount: 0,
    wsPingWarmupFirstMs: null,
    wsPingSpikePendingMs: null,
    myPingMs: null,
    lastHubReportedPingMs: null,
    myWhoRowId: null,
    lastPresenceKey: '',
    desktopAppDetected: false,
    desktopHandoff: null,
    lastBeaconProbeAt: 0,
    globalChatLines: [],
    pendingUiDeleteCount: 0,
    onlinePlayers: [],
    onlineGuestRows: [],
    myGuestHandle: '',
    guestMuteUntil: 0,
    muteDialog: null,
    discordChannels: { guild: '', list: [] },
    lastSidebarPlayersSig: '',
    onlineCount: 0,
    onlineGuests: 0,
    chatChimeMuted: false,
    mobilePlayersDrawerOpen: false,
    mobileNavDrawerOpen: false,
    mobileTab: 'games',
    mobileChatUnread: 0,
    mobileRoomUnread: 0,
    pollTimer: null,
    pollScheduler: null,
    pollInFlight: false,
    pollPendingImmediate: false,
    pollConsecutiveFailures: 0,
    pollSawOffline: false,
    lastWakeAt: 0,
  };

  const $ = (id) => document.getElementById(id);

  function el(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearNode(node) {
    while (node.firstChild) node.removeChild(node.firstChild);
  }

  function formatTime(ms) {
    const d = ms ? new Date(ms) : new Date();
    return `${String(d.getHours()).padStart(2, '0')}:${String(d.getMinutes()).padStart(2, '0')}`;
  }

  function formatMatchClock(seconds) {
    const s = Math.max(0, Math.floor(Number(seconds) || 0));
    return `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`;
  }

  function formatHostFromUrl(url) {
    try {
      return new URL(url).host;
    } catch (_err) {
      return String(url || 'play.playants.org').replace(/^https?:\/\//i, '');
    }
  }

  function findMapInCatalog(mapName) {
    const key = String(mapName || '').trim().toLowerCase();
    if (!key) return null;
    for (let i = 0; i < state.maps.length; i++) {
      const m = state.maps[i];
      if (!m) continue;
      const mf = String(m.file || m.name || '').toLowerCase();
      if (mf === key || mf === `${key}.lvl`) return m;
    }
    return null;
  }

  const {
    resolveSafeAvatarUrl, isAvatarUrlFailed, markAvatarUrlFailed, resolveRenderableAvatarUrl,
    toFallbackImageSrc, toImageSrc, formatMapLabel,
  } = window.createProfileImages({
    state, platform, findMapInCatalog, OFFICIAL_PREVIEW_FALLBACK, OFFICIAL_PREVIEW_3D_MAP,
  });

  function showToast(message, isError) {
    const container = $('toastContainer');
    if (!container) return;
    const text = String(message == null ? '' : message);
    if (state.toastTimer) {
      clearTimeout(state.toastTimer);
      state.toastTimer = null;
    }
    if (state.toastFadeTimer) {
      clearTimeout(state.toastFadeTimer);
      state.toastFadeTimer = null;
    }

    let toast = null;
    const children = container.children || [];
    for (let i = 0; i < children.length; i++) {
      const child = children[i];
      if (!toast && child && child.classList && child.classList.contains('toast')) {
        toast = child;
      }
    }
    for (let i = children.length - 1; i >= 0; i--) {
      if (children[i] !== toast) {
        container.removeChild(children[i]);
      }
    }

    const dismissNow = () => {
      if (state.toastTimer) {
        clearTimeout(state.toastTimer);
        state.toastTimer = null;
      }
      if (state.toastFadeTimer) {
        clearTimeout(state.toastFadeTimer);
        state.toastFadeTimer = null;
      }
      if (toast && toast.parentNode) toast.parentNode.removeChild(toast);
    };

    if (toast) {
      toast.className = isError ? 'toast error' : 'toast';
      toast.textContent = text;
      toast.setAttribute('role', isError ? 'alert' : 'status');
      toast.title = text;
      if (typeof toast.offsetWidth === 'number') {
        void toast.offsetWidth;
      }
      toast.classList.add('is-updated');
    } else {
      toast = el('div', isError ? 'toast error' : 'toast', text);
      toast.setAttribute('role', isError ? 'alert' : 'status');
      toast.title = text;
      toast.addEventListener('click', dismissNow);
      container.appendChild(toast);
    }

    state.toastTimer = setTimeout(() => {
      state.toastTimer = null;
      if (!toast || !toast.parentNode) return;
      toast.classList.remove('is-updated');
      toast.classList.add('is-leaving');
      state.toastFadeTimer = setTimeout(() => {
        state.toastFadeTimer = null;
        if (toast && toast.parentNode) toast.parentNode.removeChild(toast);
      }, 220);
    }, 3400);
  }

  function showLobbyInviteToast({ from, text, inviteCode }) {
    const code = typeof inviteCode === 'string' ? inviteCode.trim().toLowerCase() : '';
    if (!code) return;
    const container = $('toastContainer');
    if (!container) return;
    const toast = el('div', 'toast toast-invite');
    toast.setAttribute('role', 'status');
    const body = el('div', 'toast-invite-body');
    body.appendChild(el('div', 'toast-invite-title', `Lobby Invite from ${from || 'Player'}`));
    body.appendChild(el('div', 'toast-invite-sub', text || 'Invited you to join their lobby.'));
    toast.appendChild(body);
    const joinBtn = el('button', 'toast-invite-join', 'Join Lobby');
    joinBtn.type = 'button';
    const dismiss = () => { if (toast.parentNode) toast.parentNode.removeChild(toast); };
    joinBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      dismiss();
      setMobilePlayersDrawer(false);
      joinOnlineRoom(code, null);
    });
    toast.appendChild(joinBtn);
    const closeBtn = el('button', 'toast-invite-dismiss', '\u00d7');
    closeBtn.type = 'button';
    closeBtn.title = 'Dismiss';
    closeBtn.setAttribute('aria-label', 'Dismiss invite');
    closeBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      dismiss();
    });
    toast.appendChild(closeBtn);
    container.appendChild(toast);
    setTimeout(dismiss, 20000);
  }

  function createEyeIconSvg() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('viewBox', '0 0 24 24');
    svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '2.2');
    const path = document.createElementNS(ns, 'path');
    path.setAttribute('d', 'M2 12s3.8-6.5 10-6.5S22 12 22 12s-3.8 6.5-10 6.5S2 12 2 12z');
    const circle = document.createElementNS(ns, 'circle');
    circle.setAttribute('cx', '12');
    circle.setAttribute('cy', '12');
    circle.setAttribute('r', '3');
    svg.appendChild(path);
    svg.appendChild(circle);
    return svg;
  }

  function createCheckIconSvg() {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('class', 'team-swatch-ico');
    svg.setAttribute('viewBox', '0 0 16 16');
    svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '2.6');
    svg.setAttribute('stroke-linecap', 'round');
    svg.setAttribute('stroke-linejoin', 'round');
    svg.setAttribute('aria-hidden', 'true');
    const path = document.createElementNS(ns, 'path');
    path.setAttribute('d', 'M3.2 8.4L6.5 11.6L12.8 4.6');
    svg.appendChild(path);
    return svg;
  }

  function createLockIconSvg(cls) {
    const ns = 'http://www.w3.org/2000/svg';
    const svg = document.createElementNS(ns, 'svg');
    svg.setAttribute('class', cls || 'team-swatch-ico');
    svg.setAttribute('viewBox', '0 0 16 16');
    svg.setAttribute('fill', 'none');
    svg.setAttribute('stroke', 'currentColor');
    svg.setAttribute('stroke-width', '1.8');
    svg.setAttribute('stroke-linecap', 'round');
    svg.setAttribute('stroke-linejoin', 'round');
    svg.setAttribute('aria-hidden', 'true');
    const rect = document.createElementNS(ns, 'rect');
    rect.setAttribute('x', '3.5');
    rect.setAttribute('y', '7.2');
    rect.setAttribute('width', '9');
    rect.setAttribute('height', '6.3');
    rect.setAttribute('rx', '1.4');
    const shackle = document.createElementNS(ns, 'path');
    shackle.setAttribute('d', 'M5.5 7.2V5.3a2.5 2.5 0 0 1 5 0v1.9');
    svg.appendChild(rect);
    svg.appendChild(shackle);
    return svg;
  }

  const GUEST_NAME_STORAGE_KEY = 'ants.guestname';
  const PLAY_PASS_REFRESH_MS = 90000;
  const WELCOME_AUTH_FALLBACK_MS = 2200;

  function cleanCustomGuestNameSafe(raw) {
    if (window.AntsNameSheet && typeof window.AntsNameSheet.cleanCustomGuestName === 'function') {
      return window.AntsNameSheet.cleanCustomGuestName(raw);
    }
    let s = typeof raw === 'string' ? raw.trim() : '';
    if (!s) return '';
    s = s.replace(/\s+\(Guest\)$/i, '').trim();
    if (!s || /^player$/i.test(s) || /^guest\s+[0-9]{6}$/i.test(s)) return '';
    return s;
  }

  function getGuestDigitsSafe() {
    if (window.AntsNameSheet && typeof window.AntsNameSheet.getOrCreateGuestDigits === 'function') {
      let store = null;
      try { store = typeof localStorage !== 'undefined' ? localStorage : null; } catch (_err) {}
      return window.AntsNameSheet.getOrCreateGuestDigits(store);
    }
    return '482913';
  }

  function getDefaultGuestName() {
    const digits = getGuestDigitsSafe();
    if (window.AntsNameSheet && typeof window.AntsNameSheet.formatDefaultGuestName === 'function') {
      return window.AntsNameSheet.formatDefaultGuestName(digits);
    }
    return `Guest ${digits}`;
  }

  function resolveGuestDisplayNameSafe(customNick) {
    const digits = getGuestDigitsSafe();
    if (window.AntsNameSheet && typeof window.AntsNameSheet.resolveGuestDisplayName === 'function') {
      return window.AntsNameSheet.resolveGuestDisplayName(customNick, digits);
    }
    const clean = cleanCustomGuestNameSafe(customNick);
    return clean ? `${clean} (Guest)` : `Guest ${digits}`;
  }

  function getAvatarInitialSafe(name) {
    if (window.AntsNameSheet && typeof window.AntsNameSheet.getAvatarInitial === 'function') {
      return window.AntsNameSheet.getAvatarInitial(name);
    }
    if (window.AntsNameLetters && typeof window.AntsNameLetters.initial === 'function') {
      return window.AntsNameLetters.initial(name);
    }
    const stripped = String(name || '').trim().replace(/^\[[^\]\s]{2,5}\]\s+/, '').trim();
    return stripped ? stripped.charAt(0).toUpperCase() : '?';
  }

  function appendNameWithTagSafe(container, rawName, explicitTag) {
    if (window.AntsNameSheet && typeof window.AntsNameSheet.appendFormattedName === 'function') {
      window.AntsNameSheet.appendFormattedName(document, container, rawName, explicitTag);
      return;
    }
    const cleanTag = typeof explicitTag === 'string' ? explicitTag.trim() : '';
    if (cleanTag) {
      container.appendChild(el('span', 'nm-tag', `[${cleanTag}]`));
      container.appendChild(document.createTextNode(' '));
    }
    if (!cleanTag && window.AntsNameLetters && typeof window.AntsNameLetters.paint === 'function') {
      const tmp = document.createElement('span');
      window.AntsNameLetters.paint(document, tmp, String(rawName || ''));
      while (tmp.firstChild) container.appendChild(tmp.firstChild);
      return;
    }
    container.appendChild(document.createTextNode(String(rawName || '')));
  }

  function loadStoredGuestName() {
    try {
      const stored = localStorage.getItem(GUEST_NAME_STORAGE_KEY);
      const cleanStored = cleanCustomGuestNameSafe(stored);
      if (cleanStored) return cleanStored;
    } catch (_err) {}
    return cleanCustomGuestNameSafe(state.settings && state.settings.playerName);
  }

  function saveStoredGuestName(nick) {
    const clean = cleanCustomGuestNameSafe(nick);
    try {
      if (clean) localStorage.setItem(GUEST_NAME_STORAGE_KEY, clean);
      else localStorage.removeItem(GUEST_NAME_STORAGE_KEY);
    } catch (_err) {}
    if (clean) {
      if (modalsCtrl && typeof modalsCtrl.markGuestWelcomeSeen === 'function') {
        modalsCtrl.markGuestWelcomeSeen();
      }
      state.settings.playerName = clean;
      state.settings.usernameConfigured = true;
      const playName = resolveGuestDisplayNameSafe(clean);
      platform.saveSettings({ playerName: clean, usernameConfigured: true }).catch(() => {});
      platform.saveGameSettings({ name: playName }).catch(() => {});
    } else {
      state.settings.playerName = '';
      platform.saveSettings({ playerName: '' }).catch(() => {});
    }
  }

  function parseHubYouPayload(you, prevUser) {
    if (!you || typeof you !== 'object' || !you.name) return null;
    const base = platform.normalizeServerUrl(state.settings.serverUrl);
    const pic = you.pic || you.avatar || '';
    const hasAuthoritativePics = Object.prototype.hasOwnProperty.call(you, 'pics');
    const samePrevUser = Boolean(prevUser && prevUser.name === String(you.name));
    const resolvedPic = resolveSafeAvatarUrl(pic, base);
    const avatarUrl =
      resolvedPic || (!hasAuthoritativePics && samePrevUser && prevUser.avatarUrl ? prevUser.avatarUrl : '');
    const prevK = prevUser && prevUser.k ? prevUser.k : '';
    return {
      name: String(you.name),
      nick: typeof you.nick === 'string' ? you.nick : '',
      tag: typeof you.tag === 'string' ? you.tag : '',
      nickat: typeof you.nickat === 'number' && Number.isFinite(you.nickat) ? you.nickat : 0,
      nickfree: typeof you.nickfree === 'number' && Number.isFinite(you.nickfree) ? you.nickfree : 0,
      role: you.role || 'none',
      avatarUrl,
      k: typeof you.k === 'string' ? you.k : prevK,
      img: typeof you.img === 'string' ? you.img : '',
    };
  }

  function isKnownSignedIn() {
    return Boolean(
      (state.wsAuthenticated || state.wsReconnecting || state.initialAuthSignedIn) &&
      state.discordUser &&
      state.discordUser.name
    );
  }

  function getActivePlayerName() {
    if (isKnownSignedIn()) {
      return state.discordUser.nick || state.discordUser.name;
    }
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) {
      return state.devUser;
    }
    return resolveGuestDisplayNameSafe(loadStoredGuestName());
  }

  function getActivePlayDisplayName() {
    if (isKnownSignedIn()) {
      if (state.playIdentity && state.playIdentity.name) {
        return state.playIdentity.name;
      }
      const nick = state.discordUser.nick || state.discordUser.name;
      const tag = state.discordUser.tag || '';
      return tag ? `[${tag}] ${nick}` : nick;
    }
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) {
      return state.devUser;
    }
    return resolveGuestDisplayNameSafe(loadStoredGuestName());
  }

  function stopLobbyPassRefreshTimer() {
    if (state.lobbyPassTimer) {
      clearInterval(state.lobbyPassTimer);
      state.lobbyPassTimer = null;
    }
  }

  async function refreshPlayIdentity(opts) {
    const options = opts && typeof opts === 'object' ? opts : {};
    const signedIn = isKnownSignedIn();
    if (!signedIn && !options.allowGuest) {
      state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
      if (options.renameLobby && state.lobbyClient && state.lobbyClient.canAct()) {
        state.lobbyClient.rename(getActivePlayDisplayName(), '');
      }
      return state.playIdentity;
    }
    if (typeof platform.fetchHubPlayIdentity !== 'function') {
      return state.playIdentity;
    }
    try {
      const res = await platform.fetchHubPlayIdentity();
      if (!state.moderated && res && res.ok) {
        state.playIdentity = {
          name: typeof res.name === 'string' ? res.name : '',
          pass: typeof res.pass === 'string' ? res.pass : '',
          fetchedAt: Date.now(),
        };
        if (state.lobbyClient) {
          if (typeof state.lobbyClient.setPass === 'function') {
            state.lobbyClient.setPass(state.playIdentity.pass);
          }
          if (options.renameLobby && state.lobbyClient.canAct()) {
            const targetName = state.playIdentity.name || getActivePlayDisplayName();
            state.lobbyClient.rename(targetName, state.playIdentity.pass);
          }
        }
      }
    } catch (_err) {}
    return state.playIdentity;
  }

  function startLobbyPassRefreshTimer() {
    stopLobbyPassRefreshTimer();
    state.lobbyPassTimer = setInterval(() => {
      if (!state.lobbyClient) {
        stopLobbyPassRefreshTimer();
        return;
      }
      if (state.wsAuthenticated && state.discordUser && state.discordUser.name) {
        refreshPlayIdentity({ renameLobby: false });
      }
    }, PLAY_PASS_REFRESH_MS);
  }

  function buildCommonDisplayLaunchOpts() {
    const signedIn = Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name);
    const freshPass =
      signedIn &&
      state.playIdentity &&
      state.playIdentity.pass &&
      Date.now() - state.playIdentity.fetchedAt < 110000
        ? state.playIdentity.pass
        : '';
    const includeGraphicsQuality = platform.isElectron || state.settings.graphicsQualityExplicit === true;
    return {
      name: getActivePlayDisplayName(),
      ...(freshPass ? { namePass: freshPass } : {}),
      fullscreen: state.settings.displayMode !== 'windowed',
      windowed: state.settings.displayMode === 'windowed',
      windowSize: state.settings.resolution,
      ...(platform.isElectron || !state.settings.webResolution ? {} : { webResolution: state.settings.webResolution }),
      display: Number(state.settings.displayIndex) || 0,
      ...(includeGraphicsQuality
        ? { graphicsQuality: state.settings.graphicsQuality || platform.DEFAULT_SETTINGS.graphicsQuality }
        : {}),
      shadows: state.settings.shadows !== false,
      fpsLimit: state.settings.fpsLimit || 'unlimited',
      zoomEnabled: state.settings.zoomEnabled !== false,
      showFps: Boolean(state.settings.showFps),
      showPing: Boolean(state.settings.showPing),
      autoMinimize: state.settings.autoMinimizeOnLaunch !== false,
    };
  }

  const historyCtrl = window.AntsMatchHistory.createMatchHistoryController({
    platform,
    toImageSrc,
    formatMapLabel,
    showToast,
    getServerUrl: () => platform.normalizeServerUrl(state.settings.serverUrl),
    getMaps: () => state.maps,
    onWatchReplay: (file) => openViewer('replay', file),
    onPlayerContextMenu: (playerInfo, ev) => {
      if (chatPlusCtrl) chatPlusCtrl.openPlayerMenu(playerInfo, ev);
    },
  });

  function sendHubWsFrame(obj) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return false;
    try {
      state.ws.send(JSON.stringify(obj));
      return true;
    } catch (_err) {
      return false;
    }
  }

  function applyLocalReactionToggle(msgId, emoji) {
    const line = state.globalChatLines.find((l) => l && l.id === msgId);
    if (!line) return;
    const me = getActivePlayerName();
    if (!line.reactions || typeof line.reactions !== 'object') line.reactions = {};
    const list = Array.isArray(line.reactions[emoji]) ? line.reactions[emoji].slice() : [];
    const idx = list.findIndex((u) => String(u).toLowerCase() === me.toLowerCase());
    if (idx >= 0) list.splice(idx, 1);
    else list.push(me);
    if (list.length > 0) line.reactions[emoji] = list;
    else delete line.reactions[emoji];
    renderGlobalChat(false);
  }

  function sendRoomChatTextDirect(rawText) {
    if (!state.wsAuthenticated && state.guestMuteUntil > Date.now()) {
      showToast('A moderator has muted you.', true);
      return;
    }
    const clean = String(rawText || '').trim();
    if (!clean) return;
    const normalized = (window.AntsChatPlus && typeof window.AntsChatPlus.replaceUnicodeEmojisWithShortcodes === 'function')
      ? window.AntsChatPlus.replaceUnicodeEmojisWithShortcodes(clean)
      : clean;
    if (state.lobbyClient && state.lobbyClient.canAct()) {
      const asciiText = normalized.replace(/[^\x20-\x7e]/g, ' ').trim().slice(0, 100);
      if (!asciiText) return;
      const ok = state.lobbyClient.say(asciiText);
      if (!ok) showToast('Message throttled — please wait a second.', true);
      return;
    }
    appendRoomChatLine(getActivePlayerName(), normalized, 'gold');
  }

  const {
    isMobileTabMode, updateMobileTabLabels, updateMobileTabBadges, setMobileTab,
    setMobileNavDrawer, setMobilePlayersDrawer, loadChatChimePref, syncChatChimeButton,
  } = window.createMobileNavigation({
    state, platform, $, updateChatDockVisibility,
  });

  const chatImagesCtrl = window.AntsChatImages
    ? window.AntsChatImages.createChatImagesController({
        getSelfInfo: () => ({
          name: getActivePlayerName(),
          role: state.wsAuthenticated && state.discordUser ? state.discordUser.role || 'none' : 'none',
          k: state.wsAuthenticated && state.discordUser ? state.discordUser.k || '' : '',
          img: state.wsAuthenticated && state.discordUser ? state.discordUser.img || '' : '',
          authenticated: Boolean(state.wsAuthenticated),
          devMode: Boolean(state.platformInfo && state.platformInfo.devMode),
        }),
        getBaseOrigin: () => platform.normalizeServerUrl(state.settings.serverUrl),
        getPlatform: () => platform,
        sendWsFrame: sendHubWsFrame,
        showToast,
        getFeedEl: () => $('globalChatFeed'),
        getChatDockEl: () => $('chatFull'),
        getComposerFormEl: () => $('globalChatForm'),
        getComposerInputEl: () => $('globalChatInput'),
        getSendBtnEl: () => $('globalChatSendBtn'),
        getAttachBtnEl: () => $('btnAttachChatImage'),
        getGifToggleBtnEl: () => $('btnToggleChatGifs'),
        getPreviewHostEl: () => $('chatImagePreviewHost'),
        getDropOverlayEl: () => $('chatImageDropOverlay'),
        getActiveChatTab: () => state.activeChatTab,
        peekActiveReply: () => (chatPlusCtrl && typeof chatPlusCtrl.peekActiveReply === 'function' ? chatPlusCtrl.peekActiveReply('global') : null),
        clearActiveReply: () => {
          if (chatPlusCtrl && typeof chatPlusCtrl.clearActiveReply === 'function') chatPlusCtrl.clearActiveReply();
        },
      })
    : null;

  const chatPlusCtrl = window.AntsChatPlus
    ? window.AntsChatPlus.createChatPlusController({
        getSelfInfo: () => ({
          name: getActivePlayerName(),
          role: (state.wsAuthenticated || state.wsReconnecting) && state.discordUser ? state.discordUser.role || 'none' : 'none',
          k: (state.wsAuthenticated || state.wsReconnecting) && state.discordUser ? state.discordUser.k || '' : '',
          img: (state.wsAuthenticated || state.wsReconnecting) && state.discordUser ? state.discordUser.img || '' : '',
          guestHandle: state.myGuestHandle || '',
          authenticated: Boolean(state.wsAuthenticated),
          devMode: Boolean(state.platformInfo && state.platformInfo.devMode),
        }),
        getLobbyInfo: () => ({
          inLobby: Boolean(state.lobby.roomCode),
          roomCode: state.lobby.roomCode || '',
          visibility: state.lobby.visibility || 'invite',
          isLeader: Boolean(!state.lobby.connected || state.lobby.isLeader),
        }),
        getOnlinePlayers: () => state.onlinePlayers,
        getOnlineGuests: () => state.onlineGuestRows,
        getDiscordChannels: () => state.discordChannels,
        openExternalUrl: (url) => {
          if (typeof platform.openExternal === 'function') {
            Promise.resolve(platform.openExternal(url)).catch(() => {});
          } else if (typeof window !== 'undefined' && typeof window.open === 'function') {
            window.open(url, '_blank', 'noopener,noreferrer');
          }
        },
        getLobbyPlayers: () => {
          const out = [];
          const selfName = getActivePlayerName();
          for (const seat of state.lobby.seats) {
            if (!seat) continue;
            if (seat.role === 'human' && seat.name) out.push({ name: seat.name, state: 'wait' });
            else if (seat.role === 'you') out.push({ name: seat.name || selfName, state: 'wait' });
          }
          return out;
        },
        getRecentChatAuthors: () => {
          const names = [];
          for (const l of state.globalChatLines.slice(-40)) {
            if (l && l.author && !l.sys && l.kind !== 'sys') names.push(l.author);
          }
          for (const l of state.lobby.chatLines.slice(-20)) {
            if (l && l.author && l.kind !== 'sys') names.push(l.author);
          }
          return names;
        },
        getLiveMatches: () => state.hub.live,
        getPublicLobbies: () => state.hub.lobbies.filter((r) => isListedLobbyJoinableSafe(r)),
        getLobbySnapshot: (code) => {
          const norm = String(code || '').trim().toLowerCase();
          const isYourRoom = Boolean(state.lobby.roomCode && state.lobby.roomCode.toLowerCase() === norm && state.lobby.connected);
          const all = (state.hub.layout && Array.isArray(state.hub.layout.lobbies) && state.hub.layout.lobbies.length)
            ? state.hub.layout.lobbies
            : (Array.isArray(state.hub.lobbies) ? state.hub.lobbies : []);
          const room = all.find((r) => r && typeof r.code === 'string' && r.code.toLowerCase() === norm);
          if (!room) return { found: false, isYourRoom };
          const status = describeListedLobbyStatusSafe(room);
          return {
            found: true,
            isYourRoom,
            mapLabel: typeof formatMapLabel === 'function' ? formatMapLabel(room.map) : (room.map || ''),
            modeLabel: room.mode === '187' ? '187' : 'Highest Score',
            filled: status.filled,
            size: status.size,
            joinable: status.joinable,
            isFull: status.isFull,
            isStarting: status.isStarting,
            badgeText: status.badgeText,
          };
        },
        getServerUrl: () => platform.normalizeServerUrl(state.settings.serverUrl),
        getActiveChatTab: () => state.activeChatTab,
        isWsConnected: () => Boolean(state.wsConnected && state.ws && state.ws.readyState === WebSocket.OPEN),
        isSoundMuted: () => Boolean(state.chatChimeMuted || (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked())),
        getUiAudioSettings: () => ({
          lobbySoundPack: state.settings.lobbySoundPack,
          uiAudioVolume: state.settings.uiAudioVolume,
          uiAudioMuted: Boolean(state.settings.uiAudioMuted),
          notifyJoinSound: state.settings.notifyJoinSound !== false,
          notifyLeaveSound: state.settings.notifyLeaveSound !== false,
          notifyLobbyChatSound: state.settings.notifyLobbyChatSound !== false,
        }),
        isLobbyChatInputFocused: () => {
          const inputEl = $('roomChatInput');
          return Boolean(
            inputEl &&
            (document.activeElement === inputEl || (inputEl._antsRichInput && document.activeElement === inputEl._antsRichInput))
          );
        },
        ensureChatExpanded: (tab) => {
          setMobilePlayersDrawer(false);
          state.chatExpanded = true;
          if (tab === 'global' || (tab === 'room' && roomChatAvailable())) {
            setActiveChatTab(tab);
          } else {
            updateChatDockVisibility();
          }
          if (isMobileTabMode()) setMobileTab('chat');
        },
        sendWsFrame: sendHubWsFrame,
        sendRoomChatText: sendRoomChatTextDirect,
        appendGlobalSystemLine: (text) => appendGlobalChatLine('System', text, 'sys'),
        appendRoomSystemLine: (text) => appendRoomChatLine('System', text, 'sys'),
        clearChatFeed: (channel) => {
          if (channel === 'room') {
            state.lobby.chatLines = [];
            renderRoomChat(false);
          } else {
            state.globalChatLines = [];
            renderGlobalChat(false);
          }
        },
        openPlayerHistory: (playerName) => {
          setMobilePlayersDrawer(false);
          if (typeof historyCtrl.setPlayerFilter === 'function') {
            historyCtrl.setPlayerFilter(playerName);
          }
          setActiveView('history');
        },
        openMatchById: (matchId) => {
          setMobilePlayersDrawer(false);
          setActiveView('history');
          if (typeof historyCtrl.openMatch === 'function') {
            historyCtrl.openMatch(matchId);
          }
        },
        joinRoom: (code, slot) => {
          setMobilePlayersDrawer(false);
          const norm = String(code || '').trim().toLowerCase();
          if (state.lobby.connected && state.lobby.roomCode && state.lobby.roomCode.toLowerCase() === norm) {
            setActiveView('lobby');
            return;
          }
          joinOnlineRoom(code, slot);
        },
        spectateLiveMatch: (match) => {
          setMobilePlayersDrawer(false);
          spectateLiveMatch(match);
        },
        hostLobby: (visibility) => {
          setMobilePlayersDrawer(false);
          const nextSlot = (state.hub.layout && state.hub.layout.firstAvailableSlot) || 1;
          openUnifiedLobby({ visibility: visibility === 'invite' ? 'invite' : 'public', slotNumber: nextSlot });
        },
        switchTheme: (themeId) => {
          state.settings.theme = applyTheme(themeId);
          platform.saveSettings({ theme: state.settings.theme }).catch(() => {});
          pushCloudSettingsPatch({ theme: state.settings.theme });
        },
        toggleReaction: (msgId, emoji) => {
          if (state.wsAuthenticated && sendHubWsFrame({ t: 'react', id: msgId, emoji })) {
            return;
          }
          applyLocalReactionToggle(msgId, emoji);
        },
        onIgnoreListChanged: () => {
          renderGlobalChat(false);
          renderRoomChat(false);
        },
        renderMessageImage: (line, opts) => (chatImagesCtrl ? chatImagesCtrl.renderMessageImage(line, opts) : null),
        getImageDeleteMode: (line) => (chatImagesCtrl ? chatImagesCtrl.getImageDeleteMode(line) : ''),
        requestDeleteImage: (line, triggerEl) => {
          if (chatImagesCtrl) chatImagesCtrl.requestDeleteImage(line, triggerEl);
        },
        requestDeleteMessage: (line) => {
          if (!line || !Number.isInteger(line.id) || line.id <= 0) return false;
          if (!state.wsAuthenticated) {
            showToast('Sign in to moderate chat.', true);
            return false;
          }
          const ok = sendHubWsFrame({ t: 'say', text: `/del ${line.id}` });
          if (!ok) {
            showToast('Global chat is offline right now.', true);
            return false;
          }
          state.pendingUiDeleteCount = Math.min(50, (state.pendingUiDeleteCount || 0) + 1);
          return true;
        },
        isElectron: Boolean(platform.isElectron),
        requestDesktopAttention: () => {
          if (typeof platform.requestAttention === 'function') {
            platform.requestAttention().catch(() => {});
          }
        },
        showToast,
      })
    : null;

  let globalComposerCtrl = null;
  let roomComposerCtrl = null;
  let globalTalkCtrl = null;
  let roomTalkCtrl = null;

  function applyTheme(themeId) {
    const themesApi = window.AntsThemes;
    const normalized = themesApi && typeof themesApi.normalizeThemeId === 'function'
      ? themesApi.normalizeThemeId(themeId)
      : (typeof themeId === 'string' && themeId.trim() ? themeId.trim() : 'colony-obsidian');
    document.documentElement.dataset.theme = normalized;
    syncThemeToMapMakerFrame(normalized);
    return normalized;
  }

  function syncThemeToMapMakerFrame(themeId) {
    const frame = $('mapMakerFrame');
    if (!frame || !frame.contentWindow || !state.mapMakerLoadedUrl) return;
    let targetOrigin = '';
    try {
      targetOrigin = new URL(state.mapMakerLoadedUrl).origin;
    } catch (_err) {
      return;
    }
    if (!targetOrigin || targetOrigin === 'null') return;
    try {
      frame.contentWindow.postMessage({ type: 'ants-theme', theme: themeId }, targetOrigin);
    } catch (_err) {}
  }

  const nameSheetCtrl = window.AntsNameSheet
    ? window.AntsNameSheet.createNameSheetController({
        getUser: () => {
          const signedIn = Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name);
          if (!signedIn) return { signedIn: false };
          return {
            signedIn: true,
            name: state.discordUser.name || '',
            nick: state.discordUser.nick || '',
            tag: state.discordUser.tag || '',
            role: state.discordUser.role || 'none',
            avatarUrl:
              state.discordUser.avatarUrl && !isAvatarUrlFailed(state.discordUser.avatarUrl)
                ? state.discordUser.avatarUrl
                : '',
            nickat: state.discordUser.nickat || 0,
            nickfree: state.discordUser.nickfree || 0,
          };
        },
        getGuestName: () => loadStoredGuestName(),
        getDefaultGuestName: () => getDefaultGuestName(),
        onGuestSheetOpened: () => {
          if (modalsCtrl && typeof modalsCtrl.markGuestWelcomeSeen === 'function') {
            modalsCtrl.markGuestWelcomeSeen();
          }
        },
        isWsOpen: () => Boolean(state.ws && state.ws.readyState === WebSocket.OPEN),
        sendWsFrame: sendHubWsFrame,
        onSaveGuest: (nick, guestShown) => {
          saveStoredGuestName(nick);
          if (state.lobbyClient && state.lobbyClient.canAct()) {
            state.lobbyClient.rename(guestShown || getActivePlayDisplayName(), '');
          }
          sendClientHello();
          updateProfileHeader();
          updateLaunchSummary();
          sendHubPresence(true);
          if (state.activeView === 'lobby') renderLobbyView();
        },
        onSavedSignedIn: () => {
          // Server broadcasts fresh `you` which triggers play.pass refresh & lobby rename;
          // also eagerly kick off refresh here so lobby rename happens with minimal delay.
          refreshPlayIdentity({ renameLobby: Boolean(state.lobbyClient && state.lobbyClient.canAct()) });
        },
        onTriggerDiscordLogin: () => {
          if (nameSheetCtrl) nameSheetCtrl.close();
          handleDiscordLogin();
        },
        onStartTutorial: () => {
          launchTutorial();
        },
        showToast,
      })
    : null;

  function isDiscordSignedIn() {
    if (state.wsAuthenticated && state.discordUser && state.discordUser.name) return true;
    if (state.initialAuthSignedIn) return true;
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) return true;
    return false;
  }

  const modalsCtrl = window.AntsModals.createModalsController({
    platform,
    showToast,
    getSettings: () => state.settings,
    getPlatformInfo: () => state.platformInfo,
    isHubOnline: () => state.hub.online,
    getProtocolGuard: () => state.protocolGuard,
    isDiscordSignedIn,
    getSignedInProfile: () => {
      if (isKnownSignedIn()) {
        const rawAvatarUrl = state.discordUser.avatarUrl ? String(state.discordUser.avatarUrl) : '';
        const avatarFailed =
          typeof isAvatarUrlFailed === 'function' && rawAvatarUrl ? isAvatarUrlFailed(rawAvatarUrl) : false;
        return {
          signedIn: true,
          provider: 'discord',
          name: state.discordUser.name || '',
          nick: state.discordUser.nick || state.discordUser.name || '',
          tag: state.discordUser.tag || '',
          role: state.discordUser.role || 'none',
          avatarUrl: rawAvatarUrl && !avatarFailed ? rawAvatarUrl : '',
        };
      }
      if (state.platformInfo && state.platformInfo.devMode && state.devUser) {
        return {
          signedIn: true,
          provider: 'dev',
          name: state.devUser,
          nick: state.devUser,
          tag: '',
          role: 'none',
          avatarUrl: '',
        };
      }
      return { signedIn: false };
    },
    previewUiAudio: (volumePercent, pack) => {
      if (chatPlusCtrl && typeof chatPlusCtrl.previewUiAudio === 'function') {
        chatPlusCtrl.previewUiAudio(volumePercent, pack);
      }
    },
    getDefaultGuestName: () => getDefaultGuestName(),
    getActivePlayName: () => getActivePlayDisplayName(),
    hasCustomGuestName: () => Boolean(loadStoredGuestName()),
    canShowGuestWelcome: () => {
      if (!platform.isElectron && window.name === 'ants_discord_login') return false;
      if (state.hubLoginDisabled) return false;
      if (state.activeView !== 'hub') return false;
      if (state.lobby.roomCode || state.lobbyClient) return false;
      if (nameSheetCtrl && nameSheetCtrl.isOpen()) return false;
      const mp = $('mapPickerModal');
      if (mp && mp.open) return false;
      return true;
    },
    openUnifiedLobby: (opts) => openUnifiedLobby(opts),
    launchBotChallenge: (opts) => challengeBot(opts),
    openNameSheet: (opts) => { if (nameSheetCtrl) nameSheetCtrl.open(opts); },
    launchTutorial: () => { launchTutorial(); },
    triggerDiscordLogin: () => handleDiscordLogin(),
    onCloseActionRemembered: (action) => {
      if (action === 'tray' || action === 'quit' || action === 'ask') {
        state.settings.closeAction = action;
      }
    },
    onSettingsSaved: (nextSettings, nextGameSettings) => {
      state.settings = { ...platform.DEFAULT_SETTINGS, ...(nextSettings || {}) };
      syncLobbySoundPack();
      state.settings.theme = applyTheme(state.settings.theme);
      state.gameSettings = {
        ...state.gameSettings,
        ...(nextGameSettings && typeof nextGameSettings === 'object' ? nextGameSettings : {}),
        hideTutorialBanner: Boolean(state.settings.hideTutorialBanner),
      };
      syncGamepadUiFromGameSettings();
      const customGuest = !state.wsAuthenticated ? cleanCustomGuestNameSafe(state.settings.playerName) : '';
      if (!state.wsAuthenticated) {
        try {
          if (customGuest) localStorage.setItem(GUEST_NAME_STORAGE_KEY, customGuest);
          else localStorage.removeItem(GUEST_NAME_STORAGE_KEY);
        } catch (_err) {}
        if (customGuest && modalsCtrl && typeof modalsCtrl.markGuestWelcomeSeen === 'function') {
          modalsCtrl.markGuestWelcomeSeen();
        }
        sendClientHello();
        sendHubPresence(true);
      }
      if (state.lobbyClient && state.lobbyClient.canAct()) {
        state.lobbyClient.rename(getActivePlayDisplayName(), state.wsAuthenticated ? (state.playIdentity.pass || '') : '');
      }
      updateProfileHeader();
      updateLaunchSummary();
      syncTutorialNavBanner();
      if (state.activeView === 'lobby') renderLobbyView();
      pushCloudSettingsPatch(buildCloudSettingsSnapshot());
    },
    onAllSettingsReset: (res) => {
      const nextSettings = res && res.settings ? res.settings : platform.DEFAULT_SETTINGS;
      const nextGame = res && res.gameSettings ? res.gameSettings : platform.DEFAULT_GAME_SETTINGS;
      state.settings = { ...platform.DEFAULT_SETTINGS, ...nextSettings };
      syncLobbySoundPack();
      state.gameSettings = { ...platform.DEFAULT_GAME_SETTINGS, ...nextGame };
      syncGamepadUiFromGameSettings();
      state.settings.theme = applyTheme(state.settings.theme);
      state.chatChimeMuted = false;
      syncChatChimeButton();
      const sidebarEl = $('sidebar');
      if (sidebarEl && sidebarEl.style) {
        sidebarEl.style.width = '';
        sidebarEl.style.flexBasis = '';
      }
      const chatDockEl = $('chatDock');
      if (chatDockEl && chatDockEl.style) {
        chatDockEl.style.height = '';
      }
      updateProfileHeader();
      updateLaunchSummary();
      syncTutorialNavBanner();
      if (state.activeView === 'lobby') renderLobbyView();
      pushCloudSettingsPatch(buildCloudSettingsSnapshot(), { replace: true });
    },
  });

  function clearWelcomeFallbackTimer() {
    if (state.welcomeFallbackTimer) {
      clearTimeout(state.welcomeFallbackTimer);
      state.welcomeFallbackTimer = null;
    }
  }

  function tryShowGuestWelcomeWhenReady() {
    if (!state.splashDone || !state.initialAuthResolved) return;
    clearWelcomeFallbackTimer();
    if (modalsCtrl && typeof modalsCtrl.maybeShowGuestWelcome === 'function') {
      modalsCtrl.maybeShowGuestWelcome();
    }
  }

  function markInitialAuthResolved(isAuthed) {
    state.initialAuthResolved = true;
    clearWelcomeFallbackTimer();
    if (isAuthed) {
      state.initialAuthSignedIn = true;
      if (modalsCtrl && typeof modalsCtrl.onSignedIn === 'function') {
        modalsCtrl.onSignedIn();
      }
      return;
    }
    tryShowGuestWelcomeWhenReady();
  }

  async function probeInitialHubAuth() {
    if (state.wsAuthenticated && state.discordUser && state.discordUser.name) { markInitialAuthResolved(true); return; }
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) { markInitialAuthResolved(true); return; }
    if (state.initialAuthProbePromise) return state.initialAuthProbePromise;
    if (typeof platform.fetchHubPlayIdentity !== 'function') return;
    let resolveProbe;
    const probePromise = new Promise((r) => { resolveProbe = r; });
    state.initialAuthProbePromise = probePromise;
    try {
      const res = await platform.fetchHubPlayIdentity();
      // A late HTTP response must not override welcome.
      if (state.moderated || state.myWhoRowId || !res || !res.ok) return;
      if (res.authed) {
        state.playIdentity = {
          name: typeof res.name === 'string' ? res.name : '',
          pass: typeof res.pass === 'string' ? res.pass : '',
          fetchedAt: Date.now(),
        };
        if (res.you && typeof res.you === 'object' && typeof res.you.name === 'string' && res.you.name.trim()) {
          state.discordUser = parseHubYouPayload(res.you, state.discordUser);
          state.myGuestHandle = '';
        }
        markInitialAuthResolved(true);
        updateProfileHeader();
        if (state.lobbyClient) {
          const prevClientPass = typeof state.lobbyClient.pass === 'string' ? state.lobbyClient.pass : '';
          if (typeof state.lobbyClient.setPass === 'function') {
            state.lobbyClient.setPass(state.playIdentity.pass);
          }
          if (state.lobbyClient.canAct() && typeof state.lobbyClient.rename === 'function') {
            const targetName = state.playIdentity.name || getActivePlayDisplayName();
            if (targetName && (state.lobbyClient.name !== targetName || (!prevClientPass && state.playIdentity.pass))) {
              state.lobbyClient.rename(targetName, state.playIdentity.pass);
            }
          }
        }
        if (nameSheetCtrl) nameSheetCtrl.onYouUpdated();
        refreshRejoinMatchOffer(true);
      } else if (!state.wsAuthenticated) {
        markInitialAuthResolved(false);
      }
    } catch (_err) {} finally {
      if (state.initialAuthProbePromise === probePromise) {
        state.initialAuthProbePromise = null;
      }
      resolveProbe();
    }
  }

  // ==================== STARTUP SPLASH (~1s) ====================
  function runStartupSplash() {
    const overlay = $('splashOverlay');
    requestAnimationFrame(() => { $('splashBar').style.width = '100%'; });
    setTimeout(() => {
      overlay.classList.add('fade-out');
      setTimeout(() => {
        overlay.classList.add('hidden');
        state.splashDone = true;
        if (state.initialAuthResolved || state.wsSawWelcome) {
          state.initialAuthResolved = true;
          tryShowGuestWelcomeWhenReady();
        } else {
          clearWelcomeFallbackTimer();
          state.welcomeFallbackTimer = setTimeout(() => {
            state.welcomeFallbackTimer = null;
            if (!state.initialAuthResolved) {
              state.initialAuthResolved = true;
              tryShowGuestWelcomeWhenReady();
            }
          }, WELCOME_AUTH_FALLBACK_MS);
        }
      }, 360);
    }, 950);
  }

  // ==================== DEV INDICATOR & NAVIGATION ====================
  function updateDevBadge() {
    const badge = $('devServerBadge');
    const isDev = Boolean(state.platformInfo.devMode || state.settings.devMode);
    if (isDev) {
      badge.title = `Development server: ${formatHostFromUrl(state.settings.serverUrl)}`;
      badge.classList.remove('hidden');
    } else {
      badge.classList.add('hidden');
    }
  }

  function syncGamepadUiFromGameSettings() {
    if (!window.AntsGamepadUI || typeof window.AntsGamepadUI.setSettings !== 'function') return;
    const g = state.gameSettings || {};
    window.AntsGamepadUI.setSettings({
      inputDevice: typeof g.inputDevice === 'string' ? g.inputDevice : 'kbm',
      deadzone: g.gamepadDeadzone !== undefined ? g.gamepadDeadzone : 15,
      sensitivity: g.gamepadSensitivity !== undefined ? g.gamepadSensitivity : 50,
      glyphs: typeof g.gamepadGlyphs === 'string' ? g.gamepadGlyphs : 'auto',
    });
  }

  function syncLobbySoundPack() {
    const audio = window.AntsLobbyAudio;
    if (!audio) return;
    state.settings.lobbySoundPack = audio.normalizePack(state.settings.lobbySoundPack);
    try { localStorage.setItem(audio.storageKey, state.settings.lobbySoundPack); } catch (_err) {}
  }

  function buildCloudSettingsSnapshot() {
    const s = state.settings || {};
    const g = state.gameSettings || {};
    const snap = {
      theme: typeof s.theme === 'string' && s.theme ? s.theme : 'colony-obsidian',
      lobbyViewMode: state.lobbyViewMode === 'list' ? 'list' : 'tiles',
      hideTutorialBanner: Boolean(s.hideTutorialBanner || g.hideTutorialBanner),
      lobbySoundPack: s.lobbySoundPack,
      uiAudioVolume: Number.isFinite(Number(s.uiAudioVolume)) ? Math.max(0, Math.min(100, Math.round(Number(s.uiAudioVolume)))) : 70,
      uiAudioMuted: Boolean(s.uiAudioMuted),
      notifyJoinSound: s.notifyJoinSound !== false,
      notifyLeaveSound: s.notifyLeaveSound !== false,
      notifyLobbyChatSound: s.notifyLobbyChatSound !== false,
      chatChimeMuted: Boolean(state.chatChimeMuted),
      startCardSeconds: Number.isInteger(s.startCardSeconds) ? Math.max(0, Math.min(30, s.startCardSeconds)) : 10,
      zoomEnabled: s.zoomEnabled !== false,
      showFps: Boolean(s.showFps),
      showPing: Boolean(s.showPing),
    };
    const intGameKeys = [
      ['master', 0, 100],
      ['soundVolume', 0, 100],
      ['musicVolume', 0, 100],
      ['weatherVolume', 0, 100],
      ['cantGoVolume', 0, 100],
      ['scrollSpeed', 0, 99],
      ['cursorSize', 0, 99],
    ];
    for (const [k, lo, hi] of intGameKeys) {
      if (g[k] !== undefined && Number.isFinite(Number(g[k]))) {
        snap[k] = Math.max(lo, Math.min(hi, Math.round(Number(g[k]))));
      }
    }
    if (typeof g.mute === 'boolean') snap.mute = g.mute;
    if (typeof g.healthChanges === 'boolean') snap.healthChanges = g.healthChanges;
    if (typeof g.autoPlayPotg === 'boolean') snap.autoPlayPotg = g.autoPlayPotg;
    if (typeof g.attackAlerts === 'boolean') snap.attackAlerts = g.attackAlerts;
    if (typeof g.chat === 'boolean') snap.chat = g.chat;
    if (g.antHealth === 'hurt' || g.antHealth === 'all' || g.antHealth === 'off') snap.antHealth = g.antHealth;
    if (g.antHealthStyle === 'bar' || g.antHealthStyle === 'number') snap.antHealthStyle = g.antHealthStyle;
    if (g.chatFilter === 'all' || g.chatFilter === 'team') snap.chatFilter = g.chatFilter;
    if (typeof g.inputDevice === 'string' && g.inputDevice.trim()) {
      const normInput = window.AntsSettingsIni && typeof window.AntsSettingsIni.normalizeInputDevice === 'function'
        ? window.AntsSettingsIni.normalizeInputDevice(g.inputDevice, 'kbm')
        : (g.inputDevice === 'auto' ? 'auto' : 'kbm');
      snap.inputDevice = normInput;
    }
    if (g.hotkeys && typeof g.hotkeys === 'object' && !Array.isArray(g.hotkeys)) {
      snap.hotkeys = { ...g.hotkeys };
    }
    return snap;
  }

  function pushCloudSettingsPatch(patch, opts) {
    if (!state.wsAuthenticated || typeof platform.saveCloudSettings !== 'function') return;
    if (!patch || typeof patch !== 'object' || Array.isArray(patch)) return;
    const payload = opts && opts.replace ? { replace: true, settings: patch } : patch;
    platform.saveCloudSettings(payload).catch(() => {});
  }

  async function syncCloudSettingsOnLogin() {
    if (!state.wsAuthenticated || !state.discordUser || !state.discordUser.name) return;
    if (typeof platform.loadCloudSettings !== 'function') return;
    const accountKey = String(state.discordUser.username || state.discordUser.name || '').toLowerCase();
    if (!accountKey || state.cloudSettingsSyncedFor === accountKey) return;
    state.cloudSettingsSyncedFor = accountKey;
    try {
      const res = await platform.loadCloudSettings();
      if (!res || !res.ok) {
        state.cloudSettingsSyncedFor = '';
        return;
      }
      const cloud = res.settings && typeof res.settings === 'object' ? res.settings : {};
      const keys = Object.keys(cloud);
      if (!keys.length || !res.updated) {
        pushCloudSettingsPatch(buildCloudSettingsSnapshot());
        return;
      }
      const clientPatch = {};
      const gamePatch = {};
      const CLIENT_KEYS = [
        'theme', 'lobbyViewMode', 'hideTutorialBanner', 'uiAudioVolume', 'lobbySoundPack', 'uiAudioMuted',
        'notifyJoinSound', 'notifyLeaveSound', 'notifyLobbyChatSound', 'startCardSeconds',
        'zoomEnabled', 'showFps', 'showPing',
      ];
      const GAME_KEYS = [
        'master', 'mute', 'soundVolume', 'musicVolume', 'weatherVolume', 'cantGoVolume',
        'scrollSpeed', 'cursorSize', 'zoomEnabled', 'showFps', 'showPing', 'antHealth',
        'antHealthStyle', 'healthChanges', 'autoPlayPotg', 'attackAlerts', 'chatFilter', 'chat', 'hideTutorialBanner', 'inputDevice', 'hotkeys',
      ];
      for (const k of CLIENT_KEYS) {
        if (cloud[k] !== undefined) clientPatch[k] = cloud[k];
      }
      for (const k of GAME_KEYS) {
        if (cloud[k] !== undefined) gamePatch[k] = cloud[k];
      }
      if (typeof cloud.chatChimeMuted === 'boolean') {
        state.chatChimeMuted = cloud.chatChimeMuted;
        try { localStorage.setItem('ants_chat_chime_muted_v1', state.chatChimeMuted ? '1' : '0'); } catch (_err) {}
        syncChatChimeButton();
      }
      if (Object.keys(clientPatch).length > 0) {
        state.settings = { ...state.settings, ...clientPatch };
        syncLobbySoundPack();
        if (clientPatch.theme) state.settings.theme = applyTheme(clientPatch.theme);
        if (clientPatch.lobbyViewMode) applyLobbyViewMode(clientPatch.lobbyViewMode, false);
        if (Number.isInteger(clientPatch.startCardSeconds)) state.lobby.countdown = clientPatch.startCardSeconds;
        platform.saveSettings(clientPatch).catch(() => {});
      }
      if (Object.keys(gamePatch).length > 0) {
        state.gameSettings = { ...state.gameSettings, ...gamePatch };
        syncGamepadUiFromGameSettings();
        if (typeof platform.saveGameSettings === 'function') {
          platform.saveGameSettings(gamePatch).catch(() => {});
        }
      }
      syncTutorialNavBanner();
      updateLaunchSummary();
    } catch (_err) {
      state.cloudSettingsSyncedFor = '';
    }
  }

  function syncTutorialNavBanner() {
    const hidden = Boolean(state.settings.hideTutorialBanner);
    const pill = $('tutorialNavPill');
    if (pill) {
      pill.classList.toggle('hidden', hidden);
    }
    const hostTutBtn = $('btnHostTutorial');
    if (hostTutBtn) {
      hostTutBtn.classList.toggle('hidden', hidden);
    }
  }

  function hideTutorialNavBanner() {
    state.settings.hideTutorialBanner = true;
    state.gameSettings = { ...state.gameSettings, hideTutorialBanner: true };
    syncTutorialNavBanner();
    platform.saveSettings({ hideTutorialBanner: true }).catch(() => {});
    if (typeof platform.saveGameSettings === 'function') {
      platform.saveGameSettings({ hideTutorialBanner: true }).catch(() => {});
    }
    pushCloudSettingsPatch({ hideTutorialBanner: true });
    showToast('Tutorial button hidden. Re-enable anytime in Settings \u2192 Interface.');
  }

  function applyLobbyViewMode(mode, persist) {
    const next = mode === 'tiles' ? 'tiles' : 'list';
    if (state.lobbyViewMode !== next) hideLiveStats();
    state.lobbyViewMode = next;
    const hub = $('viewHub');
    hub.classList.toggle('view-list', next === 'list');
    hub.classList.toggle('view-tiles', next === 'tiles');
    $('hubViewToggle').querySelectorAll('.view-toggle-btn').forEach((b) => {
      b.classList.toggle('active', b.dataset.vmode === next);
    });
    if (persist) {
      platform.saveSettings({ lobbyViewMode: next }).catch(() => {});
      pushCloudSettingsPatch({ lobbyViewMode: next });
    }
  }

  function computeActiveRoomBannerModel(lobbyState, activeView, gameRunning, formatMapFn) {
    const lobby = lobbyState && typeof lobbyState === 'object' ? lobbyState : {};
    const roomCode = typeof lobby.roomCode === 'string' ? lobby.roomCode.trim() : '';
    const hasActiveRoom = Boolean(roomCode && !gameRunning);
    const showBanner = Boolean(hasActiveRoom && activeView !== 'lobby');
    const slotNum = Number.isInteger(lobby.slotNumber) && lobby.slotNumber >= 1
      ? lobby.slotNumber
      : parseRoomSlotSafe(roomCode);
    const isLeader = Boolean(!lobby.connected || lobby.isLeader);
    const seats = Array.isArray(lobby.seats) ? lobby.seats : [];
    let seatedCount = 0;
    for (const seat of seats) {
      if (!seat || typeof seat.role !== 'string') continue;
      if (seat.role === 'you' || seat.role === 'human' || seat.role.startsWith('bot-')) {
        seatedCount++;
      }
    }
    if (hasActiveRoom && seatedCount === 0) seatedCount = 1;
    seatedCount = Math.min(4, seatedCount);
    const customTitle = typeof lobby.roomTitle === 'string' ? lobby.roomTitle.trim() : '';
    const mapLabel = typeof formatMapFn === 'function'
      ? formatMapFn(lobby.selectedMapName || 'TREASURE.LVL')
      : String(lobby.selectedMapName || 'Treasure');
    return {
      hasActiveRoom,
      showBanner,
      navPillActive: showBanner,
      navLabel: hasActiveRoom ? (slotNum >= 1 ? `IN LOBBY #${slotNum}` : 'IN LOBBY') : 'PLAY',
      slotNum,
      slotBadgeText: slotNum >= 1 ? `Lobby #${slotNum}` : (lobby.visibility === 'public' ? 'Open Room' : 'Private Room'),
      isLeader,
      customTitle,
      mapText: `Map: ${mapLabel}`,
      playersText: `${seatedCount}/4 Players`,
      leaveButtonLabel: isLeader ? 'Close Room' : 'Leave Room',
    };
  }

  function syncActiveRoomBar() {
    const model = computeActiveRoomBannerModel(state.lobby, state.activeView, state.gameRunning, formatMapLabel);
    const playBtn = $('btnPlay');
    const playIcon = $('btnPlayIcon');
    const playLabel = $('btnPlayLabel');
    if (playBtn) {
      playBtn.classList.toggle('is-in-lobby', model.navPillActive);
      playBtn.classList.toggle('active-gold', state.activeView === 'lobby');
      playBtn.title = model.navPillActive
        ? 'Return to your open lobby'
        : (model.hasActiveRoom ? 'Your active lobby' : 'Host a new game lobby');
    }
    if (playIcon) {
      playIcon.classList.toggle('play-cta-live-dot', model.hasActiveRoom);
      playIcon.textContent = model.hasActiveRoom ? '' : '\u25b6';
    }
    if (playLabel) {
      playLabel.textContent = model.navLabel;
    }

    const bar = $('activeRoomBar');
    if (!bar) return;
    bar.classList.toggle('hidden', !model.showBanner);
    if (!model.showBanner) return;

    const slotPill = $('activeRoomSlotPill');
    if (slotPill) slotPill.textContent = model.slotBadgeText;
    const hostBadge = $('activeRoomHostBadge');
    if (hostBadge) hostBadge.classList.toggle('hidden', !model.isLeader);
    const titleEl = $('activeRoomTitle');
    if (titleEl) {
      titleEl.textContent = model.customTitle;
      titleEl.classList.toggle('hidden', !model.customTitle);
    }
    const mapEl = $('activeRoomMap');
    if (mapEl) mapEl.textContent = model.mapText;
    const playersEl = $('activeRoomPlayers');
    if (playersEl) playersEl.textContent = model.playersText;
    const leaveBtn = $('btnActiveRoomLeave');
    if (leaveBtn) leaveBtn.textContent = model.leaveButtonLabel;
    renderRejoinMatchBar();
  }

  const REJOIN_DISMISSED_STORAGE_KEY = 'ants.rejoin.dismissed';
  const REJOIN_CHECK_THROTTLE_MS = 5000;
  const REJOIN_POLL_INTERVAL_MS = 15000;

  function loadDismissedRejoinSig() {
    try {
      const val = window.sessionStorage ? window.sessionStorage.getItem(REJOIN_DISMISSED_STORAGE_KEY) : '';
      return typeof val === 'string' ? val.trim() : '';
    } catch (_err) {
      return '';
    }
  }

  function saveDismissedRejoinSig(sig) {
    state.dismissedRejoinSig = typeof sig === 'string' ? sig : '';
    try {
      if (!window.sessionStorage) return;
      if (state.dismissedRejoinSig) {
        window.sessionStorage.setItem(REJOIN_DISMISSED_STORAGE_KEY, state.dismissedRejoinSig);
      } else {
        window.sessionStorage.removeItem(REJOIN_DISMISSED_STORAGE_KEY);
      }
    } catch (_err) {}
  }

  function rejoinOfferSignature(offer) {
    if (!offer || typeof offer !== 'object' || !offer.room) return '';
    const seat = Number.isInteger(offer.seat) ? offer.seat : 0;
    return `${offer.room}:${seat}`;
  }

  function stopRejoinOfferRefreshTimer() {
    if (state.rejoinRefreshTimer) {
      clearInterval(state.rejoinRefreshTimer);
      state.rejoinRefreshTimer = null;
    }
  }

  function syncRejoinOfferRefreshTimer(shouldPoll) {
    if (!shouldPoll) {
      stopRejoinOfferRefreshTimer();
      return;
    }
    if (state.rejoinRefreshTimer) return;
    state.rejoinRefreshTimer = setInterval(() => {
      if (document.hidden || state.gameRunning || state.gameLaunching || !state.rejoinMatchOffer) return;
      refreshRejoinMatchOffer(false);
    }, REJOIN_POLL_INTERVAL_MS);
  }

  function renderRejoinMatchBar() {
    const bar = $('rejoinMatchBar');
    if (!bar) return;
    const offer = state.rejoinMatchOffer;
    const sig = rejoinOfferSignature(offer);
    const dismissed = Boolean(sig && !offer.lobby && !offer.starting && state.dismissedRejoinSig && sig === state.dismissedRejoinSig);
    const shouldShow = Boolean(
      offer &&
      offer.room &&
      !dismissed &&
      !state.gameRunning &&
      !state.gameLaunching &&
      state.activeView === 'hub'
    );
    bar.classList.toggle('hidden', !shouldShow);
    syncRejoinOfferRefreshTimer(shouldShow);
    if (!shouldShow) return;

    const isLobbyHold = Boolean(offer.lobby && !offer.starting);
    const isStartingHold = Boolean(offer.starting);

    const statusEl = $('rejoinMatchStatus');
    if (statusEl) {
      statusEl.textContent = isLobbyHold
        ? 'Your seat in this room is still held'
        : isStartingHold
          ? 'Match starting \u2014 your seat is waiting'
          : 'You have a match in progress';
    }

    const roomEl = $('rejoinMatchRoom');
    if (roomEl) roomEl.textContent = `Room ${offer.room}`;

    const seatEl = $('rejoinMatchSeat');
    if (seatEl) {
      const seatIdx = Number.isInteger(offer.seat) && offer.seat >= 0 && offer.seat < SEAT_META.length ? offer.seat : -1;
      const meta = seatIdx >= 0 ? SEAT_META[seatIdx] : null;
      seatEl.className = meta ? `rejoin-match-seat-badge seat-${meta.cls}` : 'rejoin-match-seat-badge hidden';
      seatEl.textContent = meta ? meta.name : '';
    }

    const mapEl = $('rejoinMatchMap');
    if (mapEl) {
      const mapRaw = typeof offer.map === 'string' ? offer.map.trim() : '';
      if (mapRaw) {
        mapEl.textContent = `Map: ${formatMapLabel(mapRaw)}`;
        mapEl.classList.remove('hidden');
      } else {
        mapEl.textContent = '';
        mapEl.classList.add('hidden');
      }
    }

    const sourceEl = $('rejoinMatchSource');
    if (sourceEl) {
      sourceEl.classList.toggle('hidden', offer.source !== 'account');
    }

    const btnReturnRoom = $('btnReturnLobbyRoom');
    if (btnReturnRoom) {
      btnReturnRoom.classList.toggle('hidden', !isStartingHold);
      btnReturnRoom.disabled = state.rejoinLaunching;
    }

    const btnRejoin = $('btnRejoinMatch');
    if (btnRejoin) {
      btnRejoin.disabled = state.rejoinLaunching;
      btnRejoin.textContent = state.rejoinLaunching
        ? 'Rejoining...'
        : isLobbyHold
          ? 'Return to Room'
          : isStartingHold
            ? 'Launch Game'
            : 'Rejoin Match';
    }
    const btnDismiss = $('btnDismissRejoinMatch');
    if (btnDismiss) {
      btnDismiss.disabled = state.rejoinLaunching;
      btnDismiss.textContent = (isLobbyHold || isStartingHold) ? 'Leave Room' : 'Dismiss';
    }
  }

  async function refreshRejoinMatchOffer(force) {
    if (typeof platform.checkActiveMatch !== 'function') return null;
    if (state.gameRunning || state.gameLaunching) {
      renderRejoinMatchBar();
      return null;
    }
    const now = Date.now();
    if (!force && state.rejoinLastCheckAt > 0 && now - state.rejoinLastCheckAt < REJOIN_CHECK_THROTTLE_MS) {
      return state.rejoinMatchOffer;
    }
    if (state.rejoinCheckInFlight) {
      if (force) state.rejoinRecheckQueued = true;
      return state.rejoinMatchOffer;
    }
    state.rejoinCheckInFlight = true;
    state.rejoinLastCheckAt = now;
    try {
      const authed = Boolean(state.wsAuthenticated || state.discordUser || state.initialAuthSignedIn);
      const skipRoom = state.activeView === 'lobby' && state.lobbyClient && state.lobby.roomCode ? state.lobby.roomCode : '';
      const res = await platform.checkActiveMatch({ authed, skipRoom });
      const nextOffer = res && res.ok && res.match && typeof res.match === 'object' && res.match.room
        ? res.match
        : null;
      state.rejoinMatchOffer = nextOffer;
      if (!nextOffer && state.dismissedRejoinSig) {
        saveDismissedRejoinSig('');
      }
      renderRejoinMatchBar();
      return nextOffer;
    } catch (_err) {
      return state.rejoinMatchOffer;
    } finally {
      state.rejoinCheckInFlight = false;
      if (state.rejoinRecheckQueued) {
        state.rejoinRecheckQueued = false;
        refreshRejoinMatchOffer(true);
      }
    }
  }

  // A browser history restore can resume the pre-launch page with its old flags.
  function restoreWebLobbyAfterPlay(ev) {
    const persisted = Boolean(ev && ev.persisted);
    const hasStalePlayState = Boolean(
      state.gameRunning || state.gameLaunching || state.rejoinLaunching ||
      state.activeMatchMeta || state.gameLaunchKind || state.lobby.starting
    );
    const hasOrphanedLobby = Boolean(state.activeView === 'lobby' && !state.lobbyClient);
    if (!persisted && !hasStalePlayState && !hasOrphanedLobby) return;
    if (hasStalePlayState) {
      state.gameRunning = false;
      state.gameLaunching = false;
      state.rejoinLaunching = false;
      state.gameLaunchKind = '';
      state.spectateMap = '';
      state.activeMatchMeta = null;
      state.lobby.starting = false;
      state.lastSelfOpaquePlayResyncSig = '';
      updateProfileHeader();
      updateLaunchSummary();
    }
    if (hasOrphanedLobby) {
      state.lobby.roomCode = '';
      state.lobby.slotNumber = null;
      state.lobby.connected = false;
      state.lobby.connecting = false;
      state.lobby.serverRoom = null;
      state.lobby.starting = false;
      setActiveView('hub');
    }
    if (persisted || hasStalePlayState) {
      sendHubPresence(true);
    }
    wakeOnlineConnections('pageshow', { force: true, reconnectIfStopped: true });
    if (typeof startHubPolling === 'function') startHubPolling();
    else pollHubState();
    refreshRejoinMatchOffer(true);
  }

  async function handleReturnToHeldRoom() {
    const offer = state.rejoinMatchOffer;
    if (!offer || !offer.room || state.rejoinLaunching || state.gameRunning || state.gameLaunching) return;
    let held = null;
    if (typeof platform.takeLobbyReturnKey === 'function') {
      try {
        held = await Promise.resolve(platform.takeLobbyReturnKey(offer.room));
      } catch (_err) {
        held = null;
      }
    }
    const code = String((held && held.room) || offer.room).trim().toLowerCase();
    const seatKey = held && typeof held.seatKey === 'string' ? held.seatKey : '';
    if (offer !== state.rejoinMatchOffer || !seatKey) {
      refreshRejoinMatchOffer(true);
      return;
    }
    const wsPath = (held && held.wsPath) || offer.wsPath || '/ws';
    const snap = state.lobby.lastMatchReturn;
    const wasPublic = snap && snap.code && snap.code.toLowerCase() === code
      ? snap.visibility === 'public'
      : false;
    state.rejoinMatchOffer = null;
    renderRejoinMatchBar();
    openUnifiedLobby({
      visibility: wasPublic ? 'public' : 'invite',
      joinCode: code,
      seatKey,
      wsPath,
      returningFromMatch: true,
    });
  }

  function releaseHeldLobbySeatOnServer(held) {
    const NET = window.AntsLobbyNet;
    if (!NET || !held || !held.ok || !held.room || !held.seatKey || typeof NET.bytesOfHex !== 'function') return;
    const keyHex = String(held.seatKey).trim().toLowerCase();
    if (!/^[0-9a-f]{32}$/.test(keyHex) || /^0{32}$/.test(keyHex)) return;
    const wsUrl = toGameWsUrl(state.settings.serverUrl, held.wsPath || '/ws');
    if (!wsUrl) return;
    let settled = false;
    const tmp = new NET.LobbyClient({
      url: wsUrl,
      code: String(held.room).trim().toLowerCase(),
      name: getActivePlayDisplayName(),
      key: NET.bytesOfHex(keyHex),
      join: true,
      platform: getLocalPlatformByte(),
    });
    const finish = (sendLeave) => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      try {
        if (sendLeave) tmp.leave();
        else tmp.drop();
      } catch (_err) {}
      setTimeout(() => pollHubState(), 150);
    };
    const timer = setTimeout(() => finish(false), 2500);
    tmp.on('welcome', () => finish(true));
    tmp.on('refused', () => finish(false));
    tmp.on('removed', () => finish(false));
    tmp.on('superseded', () => finish(false));
    tmp.connect();
  }

  async function handleRejoinActiveMatch() {
    const offer = state.rejoinMatchOffer;
    if (!offer || !offer.room || state.rejoinLaunching || state.gameRunning || state.gameLaunching) return;
    if (offer.lobby && !offer.starting) {
      await handleReturnToHeldRoom();
      return;
    }
    if (typeof platform.rejoinActiveMatch !== 'function') return;
    state.rejoinLaunching = true;
    renderRejoinMatchBar();
    let res = null;
    try {
      res = await platform.rejoinActiveMatch({
        ...buildCommonDisplayLaunchOpts(),
        room: offer.room,
        seat: offer.seat,
        wsPath: offer.wsPath || '/ws',
        name: getActivePlayDisplayName(),
        lighting: state.lobby.lighting,
        teamColors: state.lobby.customColors.slice(),
      });
    } catch (err) {
      res = { ok: false, error: err && err.message ? err.message : 'Failed to rejoin match.' };
    }
    if (!res || !res.ok) {
      state.rejoinLaunching = false;
      renderRejoinMatchBar();
      showToast((res && res.error) || 'Could not rejoin match.', true);
      refreshRejoinMatchOffer(true);
      return;
    }
    if (platform.isElectron) {
      showToast(`Rejoining Room ${offer.room}...`);
    }
  }

  function handleDismissRejoinMatch() {
    const offer = state.rejoinMatchOffer;
    if (offer && (offer.lobby || offer.starting)) {
      const roomCode = offer.room;
      state.rejoinMatchOffer = null;
      saveDismissedRejoinSig('');
      renderRejoinMatchBar();
      if (typeof platform.takeLobbyReturnKey === 'function') {
        Promise.resolve(platform.takeLobbyReturnKey(roomCode))
          .then((held) => {
            if (held && held.ok) releaseHeldLobbySeatOnServer(held);
          })
          .catch(() => {})
          .finally(() => {
            if (typeof platform.forgetRejoinOffer === 'function') {
              Promise.resolve(platform.forgetRejoinOffer(roomCode)).catch(() => {});
            }
          });
      } else if (typeof platform.forgetRejoinOffer === 'function') {
        Promise.resolve(platform.forgetRejoinOffer(roomCode)).catch(() => {});
      }
      return;
    }
    const sig = rejoinOfferSignature(offer);
    if (sig) saveDismissedRejoinSig(sig);
    renderRejoinMatchBar();
  }

  function roomChatAvailable() {
    return state.activeView === 'lobby' ||
      ((state.activeView === 'history' || state.activeView === 'watch') && Boolean(state.lobby.roomCode));
  }

  let viewerThemeObserver = null;

  async function openViewer(kind, id) {
    if (!id) return;
    if (state.gameRunning) {
      showToast('A game instance is already running.', true);
      return;
    }
    if (platform.isElectron && state.settings.inlineViewer !== true) {
      if (state.gameLaunching) return;
      state.gameLaunching = true;
      try {
        const res = await platform.launchGame({
          ...buildCommonDisplayLaunchOpts(),
          ...(kind === 'spectate' ? { liveId: id } : { replayFile: id }),
          userInitiated: true,
        });
        if (!res || !res.ok) showToast((res && res.error) || 'Could not start the viewer.', true);
      } catch (err) {
        showToast(err.message || 'Could not start the viewer.', true);
      } finally {
        state.gameLaunching = false;
      }
      return;
    }
    const url = platform.viewerUrl(kind, id, state.settings.serverUrl);
    const frame = document.createElement('iframe');
    frame.id = 'watchFrame';
    frame.title = kind === 'spectate' ? 'Live Spectate' : 'Match Replay';
    frame.allow = 'fullscreen; autoplay; cross-origin-isolated';
    // Keep /play's strict two-parameter embed contract. The fragment is
    // available before first paint without sending the skin to the server.
    const root = document.documentElement;
    const currentTheme = () => window.AntsThemes.normalizeThemeId(root.dataset.theme);
    const origin = new URL(url).origin;
    const syncTheme = () => {
      if (frame.contentWindow && origin !== 'null') {
        frame.contentWindow.postMessage({ type: 'ants-theme', theme: currentTheme() }, origin);
      }
    };
    frame.src = url + '&embed=1' + (platform.isElectron ? '#theme=' + currentTheme() : '');
    frame.addEventListener('load', syncTheme);
    // Settings previews and cancellation also change data-theme directly.
    if (viewerThemeObserver) viewerThemeObserver.disconnect();
    viewerThemeObserver = new MutationObserver(syncTheme);
    viewerThemeObserver.observe(root, { attributes: true, attributeFilter: ['data-theme'] });
    $('watchPopOut').href = url;
    $('watchStage').replaceChildren(frame);
    setActiveView('watch');
  }

  function backToHistory() {
    historyCtrl.closeMatch();
    setActiveView('history');
    $('tabHistory').focus();
  }

  function setActiveView(view) {
    if (state.activeView === 'watch' && view !== 'watch') {
      if (viewerThemeObserver) viewerThemeObserver.disconnect();
      viewerThemeObserver = null;
      $('watchStage').replaceChildren();
      $('watchPopOut').removeAttribute('href');
    }
    if (view !== state.activeView) hideLiveStats();
    if (view !== 'lobby') {
      closeColorPopover();
      closeMapPickerModal();
    }
    setMobilePlayersDrawer(false);
    if (chatPlusCtrl) chatPlusCtrl.closePlayerMenu();
    closePingPopover();
    state.activeView = view;
    $('viewHub').classList.toggle('hidden', view !== 'hub');
    $('viewLobby').classList.toggle('hidden', view !== 'lobby');
    $('viewHistory').classList.toggle('hidden', view !== 'history');
    $('viewWatch').classList.toggle('hidden', view !== 'watch');
    const mmView = $('viewMapMaker');
    if (mmView) mmView.classList.toggle('hidden', view !== 'mapmaker');

    $('tabLobbies').classList.toggle('active', view === 'hub');
    $('tabHistory').classList.toggle('active', view === 'history' || view === 'watch');
    const mmTab = $('tabMapMaker');
    if (mmTab) mmTab.classList.toggle('active', view === 'mapmaker');
    $('btnPlay').classList.toggle('active-gold', view === 'lobby');

    if (view === 'lobby') {
      renderLobbyView();
      setActiveChatTab('room');
      if (state.maps.length <= 6 || Date.now() - state.lastMapsRefreshAt > 30000) {
        refreshMapCatalog();
      }
    } else if (!roomChatAvailable()) {
      setActiveChatTab('global');
    }
    if (view === 'hub') {
      if (!state.gameRunning && !state.gameLaunching && !state.rejoinLaunching && !(state.lobby && state.lobby.starting)) {
        if (state.activeMatchMeta || state.gameLaunchKind) {
          state.activeMatchMeta = null;
          state.gameLaunchKind = '';
        }
        if (typeof sendHubPresence === 'function') sendHubPresence();
      }
      renderHubView();
    }
    if (view === 'history') historyCtrl.refresh();
    if (view === 'mapmaker') {
      const frame = $('mapMakerFrame');
      const base = platform.normalizeServerUrl(state.settings.serverUrl);
      const themeParam = encodeURIComponent(state.settings.theme || 'colony-obsidian');
      const targetUrl = `${base}/mapmaker?embed=1&theme=${themeParam}`;
      if (frame && state.mapMakerLoadedUrl !== base) {
        state.mapMakerPendingUrl = base;
        frame.src = targetUrl;
      }
      syncThemeToMapMakerFrame(state.settings.theme);
    }
    updateChatDockVisibility();
    updateProfileHeader();
    updateMobileTabLabels();
    syncActiveRoomBar();
    syncDiscordPresence();
    if (isMobileTabMode()) {
      setMobileTab('games');
    }
  }

  function isAdminRole(role) {
    const r = String(role || '').toLowerCase();
    return r === 'admin' || r === 'owner';
  }

  function isModRole(role) {
    const r = String(role || '').toLowerCase();
    return r === 'mod' || r === 'moderator' || isAdminRole(r);
  }

  function appendRoleBadge(parent, role) {
    if (isModRole(role) && !isAdminRole(role)) {
      parent.appendChild(el('span', 'role-badge mod', 'MOD'));
    }
  }

  function ensureGlobalChatAuthLock() {
    let lockBar = $('globalChatAuthLock');
    if (lockBar) return lockBar;
    const form = $('globalChatForm');
    if (!form || !form.parentNode) return null;
    lockBar = el('div', 'chat-input-bar chat-auth-lock hidden');
    lockBar.id = 'globalChatAuthLock';

    const left = el('div', 'chat-auth-lock-left');
    left.appendChild(createLockIconSvg('chat-auth-lock-ico'));

    const copy = el('div', 'chat-auth-lock-copy');
    const title = el('span', 'chat-auth-lock-title', 'Sign in to chat in the main lobby');
    const sub = el('span', 'chat-auth-lock-sub', 'You can still play and watch without signing in \u00b7 Room chat is open to guests');

    copy.appendChild(title);
    copy.appendChild(sub);
    left.appendChild(copy);

    const signInBtn = el('button', 'btn-sm btn-discord chat-auth-lock-btn', 'Sign in');
    signInBtn.id = 'btnGlobalChatDiscordSignIn';
    signInBtn.type = 'button';
    signInBtn.addEventListener('click', handleDiscordLogin);

    lockBar.appendChild(left);
    lockBar.appendChild(signInBtn);
    form.parentNode.insertBefore(lockBar, form.nextSibling);
    return lockBar;
  }

  function syncGlobalChatAuthLock() {
    const signedIn = Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name);
    const pendingAuth = Boolean(!signedIn && isKnownSignedIn());
    const showComposer = signedIn || pendingAuth;
    const inLobby = roomChatAvailable();
    const isRoom = state.activeChatTab === 'room' && inLobby;
    const form = $('globalChatForm');
    const input = $('globalChatInput');
    const roomInput = $('roomChatInput');
    const sendBtn = $('globalChatSendBtn');
    const lockBar = ensureGlobalChatAuthLock();
    const w = (typeof window !== 'undefined' && typeof window.innerWidth === 'number' && window.innerWidth > 0)
      ? window.innerWidth
      : 1200;

    if (input) {
      input.disabled = !signedIn;
      if (pendingAuth) {
        input.placeholder = navigator.onLine === false
          ? 'Chat offline...'
          : (state.wsReconnecting ? 'Reconnecting to chat...' : 'Connecting to chat...');
      } else if (w <= 560) {
        input.placeholder = signedIn ? 'Message...' : 'Sign in to chat';
      } else if (w <= 860) {
        input.placeholder = signedIn
          ? `Message as ${getActivePlayerName()}...`
          : 'Sign in to chat';
      } else {
        input.placeholder = signedIn
          ? `Message Ants & Uncles as ${getActivePlayerName()}... (/ commands, @ mention, # channel)`
          : 'Sign in to chat in the main lobby';
      }
    }
    if (roomInput) {
      roomInput.placeholder = w <= 860
        ? 'Message room...'
        : 'Message room... (/ commands, @ mention)';
    }
    if (sendBtn) {
      sendBtn.disabled = !signedIn;
      sendBtn.classList.toggle('hidden', !showComposer);
    }
    if (form) {
      form.classList.toggle('hidden', isRoom || !showComposer);
    }
    if (lockBar) {
      lockBar.classList.toggle('hidden', isRoom || showComposer);
    }
    if (chatImagesCtrl) chatImagesCtrl.syncControls();
    if (typeof chatPlusCtrl !== 'undefined' && chatPlusCtrl && typeof chatPlusCtrl.syncReplyBar === 'function') chatPlusCtrl.syncReplyBar();
    if (typeof globalTalkCtrl !== 'undefined' && globalTalkCtrl) globalTalkCtrl.sync();
  }

  function updateProfileHeader() {
    if (typeof modalsCtrl !== 'undefined' && modalsCtrl && typeof modalsCtrl.refreshProfileCard === 'function') {
      modalsCtrl.refreshProfileCard();
    }
    const signedIn = isKnownSignedIn();
    const reconnectingAuth = Boolean(signedIn && !state.wsAuthenticated);
    const name = getActivePlayerName();
    const role = signedIn ? (state.discordUser.role || 'none') : 'none';
    const nameEl = $('profileName');
    clearNode(nameEl);
    if (signedIn) {
      nameEl.appendChild(document.createTextNode(name));
      appendRoleBadge(nameEl, role);
    } else {
      appendNameWithTagSafe(nameEl, name, '');
    }
    const adminBtn = $('btnAdminPanel');
    if (adminBtn) adminBtn.classList.toggle('hidden', !isAdminRole(role));
    const avatarEl = $('profileAvatar');
    avatarEl.classList.toggle('is-guest', !signedIn);
    const avatarInitial = getAvatarInitialSafe(name);
    const rawAvatarUrl = signedIn && state.discordUser.avatarUrl ? String(state.discordUser.avatarUrl) : '';
    const avatarFailed =
      typeof isAvatarUrlFailed === 'function' && rawAvatarUrl ? isAvatarUrlFailed(rawAvatarUrl) : false;
    const desiredAvatarUrl = rawAvatarUrl && !avatarFailed ? rawAvatarUrl : '';
    const desiredAvatarKey = desiredAvatarUrl ? `img:${desiredAvatarUrl}` : `txt:${avatarInitial}`;
    const currentAvatarKey = avatarEl.dataset ? avatarEl.dataset.avatarKey : '';
    const hasRenderedContent = Boolean(avatarEl.firstChild || avatarEl.textContent);
    if (currentAvatarKey !== desiredAvatarKey || !hasRenderedContent) {
      clearNode(avatarEl);
      if (avatarEl.dataset) avatarEl.dataset.avatarKey = desiredAvatarKey;
      if (desiredAvatarUrl) {
        const fallbackText = document.createTextNode(avatarInitial);
        avatarEl.appendChild(fallbackText);
        const img = el('img');
        img.alt = name;
        if (img.style) {
          img.style.position = 'absolute';
          img.style.inset = '0';
          img.style.opacity = '0';
        }
        const revealImg = () => {
          if (avatarEl.dataset && avatarEl.dataset.avatarKey !== desiredAvatarKey) return;
          if (img.style) {
            img.style.opacity = '';
            img.style.position = '';
            img.style.inset = '';
          }
          if (fallbackText.parentNode === avatarEl) avatarEl.removeChild(fallbackText);
        };
        img.onload = revealImg;
        img.onerror = () => {
          if (typeof markAvatarUrlFailed === 'function') markAvatarUrlFailed(desiredAvatarUrl);
          if (avatarEl.dataset && avatarEl.dataset.avatarKey !== desiredAvatarKey) return;
          const latestInitial = getAvatarInitialSafe(getActivePlayerName());
          clearNode(avatarEl);
          avatarEl.textContent = latestInitial;
          if (avatarEl.dataset) avatarEl.dataset.avatarKey = `txt:${latestInitial}`;
        };
        img.src = desiredAvatarUrl;
        avatarEl.appendChild(img);
        if (img.complete && img.naturalWidth > 0) {
          revealImg();
        }
      } else {
        avatarEl.textContent = avatarInitial;
      }
    } else if (desiredAvatarUrl && avatarEl.childNodes) {
      for (let i = 0; i < avatarEl.childNodes.length; i++) {
        const ch = avatarEl.childNodes[i];
        if (ch && ch.tagName === 'IMG' && ch.alt !== name) ch.alt = name;
        else if (ch && ch.nodeType === 3 && ch.textContent !== avatarInitial) ch.textContent = avatarInitial;
      }
    }
    let statusText = signedIn
      ? (reconnectingAuth ? (navigator.onLine === false ? 'Offline' : (state.wsReconnecting ? 'Reconnecting...' : 'Connecting...')) : 'Online')
      : 'Guest';
    if (state.gameRunning) {
      statusText = (state.gameLaunchKind === 'spectate' || state.gameLaunchKind === 'replay') ? 'Spectating' : 'In Match';
    }
    else if (state.activeView === 'lobby') statusText = 'In Lobby';
    else if (!state.hub.online && !state.wsConnected && !reconnectingAuth) statusText = 'Offline';
    $('profileStatus').textContent = statusText;

    const pill = $('profilePill');
    if (pill) {
      const pillLabel = signedIn ? 'Edit Name & Clan Tag' : 'Edit Your Name';
      pill.title = pillLabel;
      pill.setAttribute('aria-label', pillLabel);
    }

    $('btnDiscordLogin').classList.toggle('hidden', signedIn);
    $('btnDiscordLogout').classList.toggle('hidden', !signedIn);
    syncGlobalChatAuthLock();
  }

  function setActiveChatTab(tab) {
    const nextTab = tab === 'room' && roomChatAvailable() ? 'room' : 'global';
    const prevTab = state.activeChatTab;
    const prevFeed = prevTab === 'room' ? $('roomChatFeed') : $('globalChatFeed');
    if (prevFeed) state.chatScrollTop[prevTab] = prevFeed.scrollTop;

    state.activeChatTab = nextTab;
    if (nextTab === 'global') state.chatUnread = 0;
    else state.roomChatUnread = 0;

    updateChatDockVisibility();
    const nextFeed = nextTab === 'room' ? $('roomChatFeed') : $('globalChatFeed');
    if (nextFeed) {
      if (typeof state.chatScrollTop[nextTab] === 'number') nextFeed.scrollTop = state.chatScrollTop[nextTab];
      else nextFeed.scrollTop = nextFeed.scrollHeight;
    }
  }

  function renderPinnedBanner() {
    const banner = $('chatPinnedBanner');
    if (!banner) return;
    const pin = state.pinnedAnnouncement;
    if (!pin || !pin.text || state.pinDismissedText === pin.text) {
      banner.classList.add('hidden');
      return;
    }
    const role = state.wsAuthenticated && state.discordUser ? state.discordUser.role : 'none';
    $('chatPinnedMeta').textContent = pin.by ? `${pin.by} (Pinned)` : 'Pinned Announcement';
    $('chatPinnedText').textContent = pin.text;
    $('btnUnpinChat').classList.toggle('hidden', !isModRole(role));
    banner.classList.remove('hidden');
  }

  function updateChatDockVisibility() {
    const inLobby = roomChatAvailable();
    if (!inLobby && state.activeChatTab === 'room') state.activeChatTab = 'global';
    const isRoom = state.activeChatTab === 'room' && inLobby;

    $('chatFull').classList.toggle('hidden', !state.chatExpanded);
    $('chatCompact').classList.toggle('hidden', state.chatExpanded);
    const handle = $('chatResizeHandle');
    if (handle) handle.classList.toggle('hidden', !state.chatExpanded);
    $('chatTabRoom').classList.toggle('hidden', !inLobby);
    $('chatTabGlobal').classList.toggle('active', !isRoom);
    $('chatTabGlobal').setAttribute('aria-selected', !isRoom ? 'true' : 'false');
    $('chatTabRoom').classList.toggle('active', isRoom);
    $('chatTabRoom').setAttribute('aria-selected', isRoom ? 'true' : 'false');

    $('globalChatFeed').classList.toggle('hidden', isRoom);
    $('roomChatFeed').classList.toggle('hidden', !isRoom);
    syncGlobalChatAuthLock();
    $('roomChatForm').classList.toggle('hidden', !isRoom);
    if (typeof roomTalkCtrl !== 'undefined' && roomTalkCtrl) roomTalkCtrl.sync();
    if (!state.chatExpanded) {
      if (typeof globalTalkCtrl !== 'undefined' && globalTalkCtrl) globalTalkCtrl.close(false);
      if (typeof roomTalkCtrl !== 'undefined' && roomTalkCtrl) roomTalkCtrl.close(false);
    } else if (isRoom) {
      if (typeof globalTalkCtrl !== 'undefined' && globalTalkCtrl) globalTalkCtrl.close(false);
    } else if (typeof roomTalkCtrl !== 'undefined' && roomTalkCtrl) {
      roomTalkCtrl.close(false);
    }
    const globalStatusEl = $('globalChatStatus');
    if (globalStatusEl) {
      const hideGlobalStatus = isRoom || state.wsChatStatusMode === 'connected' || (!state.wsChatStatusMode && state.wsConnected);
      globalStatusEl.classList.toggle('hidden', hideGlobalStatus);
    }
    $('roomChatSub').classList.toggle('hidden', !isRoom);

    const gBadge = $('badgeGlobalUnread');
    if (state.chatUnread > 0 && isRoom) { gBadge.textContent = String(state.chatUnread); gBadge.classList.remove('hidden'); }
    else gBadge.classList.add('hidden');

    const rBadge = $('badgeRoomUnread');
    if (state.roomChatUnread > 0 && !isRoom && inLobby) { rBadge.textContent = String(state.roomChatUnread); rBadge.classList.remove('hidden'); }
    else rBadge.classList.add('hidden');

    const totalUnread = state.chatUnread + (inLobby ? state.roomChatUnread : 0);
    const badge = $('chatUnreadBadge');
    if (totalUnread > 0 && !state.chatExpanded) { badge.textContent = `${totalUnread} Unread`; badge.classList.remove('hidden'); }
    else badge.classList.add('hidden');
  }

  // ==================== HUB POLLING & RENDERING ====================
  const HUB_RECONNECT_WS_LADDER = [2000, 4000, 8000, 15000, 30000, 60000];
  const HUB_RECONNECT_POLL_LADDER = [4000, 8000, 15000, 30000, 60000];
  const HUB_WS_CONNECT_TIMEOUT_MS = 15000;
  const HUB_WS_LIVENESS_TIMEOUT_MS = 45000;
  const HUB_WS_STABILITY_WINDOW_MS = 10000;
  const HUB_MIN_WAKE_GAP_MS = 1000;
  const HUB_STARTUP_JOIN_SUPPRESS_MS = 60000;
  const LOBBY_LEAVE_GRACE_MS = 15000;
  const STARTING_BRIDGE_GRACE_MS = 3500;
  const STARTING_BRIDGE_REPOLL_MS = 750;
  const VANISH_VERIFY_GRACE_MS = 1200;
  const VANISH_VERIFY_REPOLL_MS = 1250;

  function startingBridgeKeyOf(item) {
    if (!item || typeof item !== 'object') return '';
    const slot = Number.isInteger(item.slot) && item.slot >= 1 ? item.slot : parseRoomSlotSafe(item.code);
    const shard = typeof item.shard === 'string' ? item.shard : '';
    if (slot >= 1) return `slot:${shard}:${slot}`;
    const code = typeof item.code === 'string' ? item.code.trim().toLowerCase() : '';
    return code ? `code:${shard}:${code}` : '';
  }

  function clearStartingBridgeForRoom(roomCode, slotNum) {
    const bridge = state.hub && state.hub.startingBridge;
    if (!bridge || typeof bridge.delete !== 'function') return;
    const key = startingBridgeKeyOf({ slot: slotNum, code: roomCode });
    if (key) bridge.delete(key);
  }

  function primeStartingBridgeFromRoom(roomSnapshot, roomCode, slotNum, isPublic) {
    const bridge = state.hub && state.hub.startingBridge;
    if (!bridge || typeof bridge.set !== 'function') return;
    const slot = Number.isInteger(slotNum) && slotNum >= 1 ? slotNum : parseRoomSlotSafe(roomCode);
    const key = startingBridgeKeyOf({ slot, code: roomCode });
    if (!key) return;
    const players = [];
    if (isPublic && roomSnapshot && Array.isArray(roomSnapshot.slots)) {
      const NET = window.AntsLobbyNet;
      for (let s = 0; s < 4; s++) {
        const sl = roomSnapshot.slots[s];
        if (sl && NET && (sl.state === NET.SLOT.Client || sl.state === NET.SLOT.Host)) {
          players.push({ seat: s, name: sl.name || `Player ${s + 1}`, bot: false, host: s === roomSnapshot.leader });
        }
      }
    }
    const hostName = players.find((p) => p.host)?.name || (players[0] && players[0].name) || getActivePlayerName();
    const synthetic = isPublic
      ? {
          code: roomCode,
          slot,
          host: hostName,
          map: (roomSnapshot && roomSnapshot.map) || state.lobby.selectedMapName || '',
          mode: (roomSnapshot && roomSnapshot.mode === 1) ? '187' : (state.lobby.gameMode === '187' ? '187' : 'highest-score'),
          fog: Boolean(roomSnapshot ? roomSnapshot.fog : state.lobby.fog),
          people: Math.max(1, players.length),
          bots: 0,
          free: 0,
          size: Math.max(1, players.length),
          starting: true,
          players,
        }
      : {
          private: true,
          slot,
          host: hostName,
          map: (roomSnapshot && roomSnapshot.map) || state.lobby.selectedMapName || '',
          mode: (roomSnapshot && roomSnapshot.mode === 1) ? '187' : (state.lobby.gameMode === '187' ? '187' : 'highest-score'),
          fog: Boolean(roomSnapshot ? roomSnapshot.fog : state.lobby.fog),
          people: Math.max(1, players.length),
          bots: 0,
          free: 0,
          size: Math.max(1, players.length),
          starting: true,
        };
    bridge.set(key, { room: synthetic, kind: 'starting', seenAt: Date.now(), missingSince: 0 });
  }

  function reconcileStartingBridgeLobbies(rawLobbies, rawLive, nowMs, online = true) {
    const lobbies = Array.isArray(rawLobbies) ? rawLobbies.slice() : [];
    const live = Array.isArray(rawLive) ? rawLive : [];
    const existingBridge = state.hub && state.hub.startingBridge;
    const bridge = (existingBridge && typeof existingBridge.get === 'function' && typeof existingBridge.entries === 'function')
      ? existingBridge
      : new Map();
    if (!online) {
      bridge.clear();
      return { lobbies, bridged: false, repollMs: 0, bridge };
    }
    const now = Number.isFinite(nowMs) ? nowMs : Date.now();
    const liveKeys = new Set();
    for (const m of live) {
      const k = startingBridgeKeyOf(m);
      if (k) liveKeys.add(k);
    }
    const lobbyKeys = new Set();
    for (const r of lobbies) {
      const k = startingBridgeKeyOf(r);
      if (!k) continue;
      lobbyKeys.add(k);
      if (liveKeys.has(k)) {
        bridge.delete(k);
      } else if (r && r.starting === true) {
        bridge.set(k, { room: { ...r, starting: true }, kind: 'starting', seenAt: now, missingSince: 0 });
      } else if (r && r.post_match !== true) {
        // Track active waiting rooms so a fast solo start that crosses Waiting -> Running between
        // independent /lobbies (2s) and /live (1s) caches never blinks empty for one poll.
        // Preserve a freshly primed 'starting' entry if /lobbies serves a briefly stale cached row.
        const existing = bridge.get(k);
        if (!(existing && existing.kind === 'starting' && now - existing.seenAt < STARTING_BRIDGE_GRACE_MS)) {
          bridge.set(k, { room: { ...r }, kind: 'waiting', seenAt: now, missingSince: 0 });
        }
      } else {
        bridge.delete(k);
      }
    }
    let bridged = false;
    let repollMs = 0;
    for (const [k, entry] of bridge.entries()) {
      if (liveKeys.has(k)) {
        bridge.delete(k);
        continue;
      }
      if (lobbyKeys.has(k)) continue;
      if (!entry || !entry.room) {
        bridge.delete(k);
        continue;
      }
      if (entry.kind === 'starting') {
        if (now - entry.seenAt >= STARTING_BRIDGE_GRACE_MS) {
          bridge.delete(k);
          continue;
        }
        lobbies.push(entry.room);
        bridged = true;
        repollMs = repollMs ? Math.min(repollMs, STARTING_BRIDGE_REPOLL_MS) : STARTING_BRIDGE_REPOLL_MS;
      } else {
        // Fast-start cross-endpoint skew guard: keep waiting card for one verify pass (> 1s /live cache)
        // before dropping it as genuinely closed, without flashing a false STARTING badge on closed rooms.
        const missingSince = entry.missingSince || now;
        if (!entry.missingSince) {
          entry.missingSince = missingSince;
          lobbies.push(entry.room);
          bridged = true;
          repollMs = repollMs ? Math.min(repollMs, VANISH_VERIFY_REPOLL_MS) : VANISH_VERIFY_REPOLL_MS;
        } else if (now - missingSince < VANISH_VERIFY_GRACE_MS) {
          lobbies.push(entry.room);
          bridged = true;
          repollMs = repollMs ? Math.min(repollMs, VANISH_VERIFY_REPOLL_MS) : VANISH_VERIFY_REPOLL_MS;
        } else {
          bridge.delete(k);
        }
      }
    }
    return { lobbies, bridged, repollMs, bridge };
  }

  function hubReconnectRandomUnit() {
    if (window.crypto && typeof window.crypto.getRandomValues === 'function') {
      const buf = new Uint32Array(1);
      window.crypto.getRandomValues(buf);
      return buf[0] / 0x100000000;
    }
    return 0.5;
  }

  function hubReconnectJitter(baseMs) {
    const u = hubReconnectRandomUnit();
    const factor = 0.75 + 0.5 * u;
    return Math.max(1000, Math.min(60000, Math.round(baseMs * factor)));
  }

  function computeHubWsDelayMs(attempt) {
    if (window.AntsHubReconnect && typeof window.AntsHubReconnect.computeWsBackoffMs === 'function') {
      return window.AntsHubReconnect.computeWsBackoffMs(attempt);
    }
    const idx = Math.min(Math.max(0, Math.floor(attempt || 0)), HUB_RECONNECT_WS_LADDER.length - 1);
    return hubReconnectJitter(HUB_RECONNECT_WS_LADDER[idx]);
  }

  function computeHubPollDelayMs(consecutiveFailures) {
    if (window.AntsHubReconnect && typeof window.AntsHubReconnect.computePollBackoffMs === 'function') {
      return window.AntsHubReconnect.computePollBackoffMs(consecutiveFailures, POLL_INTERVAL_MS);
    }
    if (!consecutiveFailures || consecutiveFailures <= 0) return POLL_INTERVAL_MS;
    const idx = Math.min(Math.floor(consecutiveFailures) - 1, HUB_RECONNECT_POLL_LADDER.length - 1);
    return hubReconnectJitter(HUB_RECONNECT_POLL_LADDER[idx]);
  }

  async function pollHubStateOnce() {
    try {
      const result = await platform.fetchHubState();
      const rawLobbies = Array.isArray(result.lobbies) ? result.lobbies : [];
      const live = Array.isArray(result.live) ? result.live : [];
      const nowMs = Date.now();
      const bridgedRes = reconcileStartingBridgeLobbies(rawLobbies, live, nowMs, Boolean(result.online));
      const lobbies = bridgedRes.lobbies;
      const layout = computeSlotLayoutSafe(lobbies, live);
      const pool = {
        totalSlots: layout.totalSlots,
        takenCount: layout.takenCount,
        emptySlots: layout.emptySlots,
      };
      const serverProtocol =
        (window.AntsProtocolGuard && typeof window.AntsProtocolGuard.extractServerProtocol === 'function')
          ? window.AntsProtocolGuard.extractServerProtocol(result)
          : (Number.isInteger(result.serverProtocol) ? result.serverProtocol : null);
      const serverAppVersion =
        (window.AntsProtocolGuard && typeof window.AntsProtocolGuard.extractServerAppVersion === 'function')
          ? window.AntsProtocolGuard.extractServerAppVersion(result)
          : (typeof result.serverAppVersion === 'string' && result.serverAppVersion ? result.serverAppVersion : null);
      const prevBridgeTimer = state.hub && state.hub.startingBridgeTimer ? state.hub.startingBridgeTimer : null;
      if (prevBridgeTimer) clearTimeout(prevBridgeTimer);
      let nextBridgeTimer = null;
      if (bridgedRes.bridged && result.online) {
        nextBridgeTimer = setTimeout(() => {
          if (state.hub) state.hub.startingBridgeTimer = null;
          pollHubState();
        }, bridgedRes.repollMs || STARTING_BRIDGE_REPOLL_MS);
      }
      state.hub = {
        online: Boolean(result.online),
        serverUrl: result.serverUrl || state.settings.serverUrl,
        devMode: Boolean(result.devMode),
        lobbies,
        live,
        stats: result.stats || null,
        serverProtocol,
        serverAppVersion,
        pool,
        layout,
        startingBridge: bridgedRes.bridge,
        startingBridgeTimer: nextBridgeTimer,
        fetchedAt: Number.isFinite(result.fetchedAt) ? result.fetchedAt : nowMs,
        error: result.error || '',
      };
    } catch (_err) {
      state.hub.online = false;
    }
    syncProtocolMismatchGuard();
    syncAppVersionGuard();
    if (modalsCtrl && typeof modalsCtrl.syncHostPromptOnline === 'function') {
      modalsCtrl.syncHostPromptOnline();
    }
    renderHubView();
    renderSidebarPlayers();
    if (chatPlusCtrl && typeof chatPlusCtrl.refreshLobbyTiles === 'function') {
      chatPlusCtrl.refreshLobbyTiles();
    }
    updateNavStats();
    updateProfileHeader();
    if (!state.wsConnected && state.wsController && typeof state.wsController.nudgeIfOverdue === 'function') {
      state.wsController.nudgeIfOverdue();
    }
    if (state.gameRunning) {
      syncDiscordPresence();
    }
    return { online: Boolean(state.hub.online) };
  }

  function ensurePollScheduler() {
    if (state.pollScheduler) return state.pollScheduler;
    if (window.AntsHubReconnect && typeof window.AntsHubReconnect.createPollScheduler === 'function') {
      state.pollScheduler = window.AntsHubReconnect.createPollScheduler({
        pollFn: pollHubStateOnce,
        baseIntervalMs: POLL_INTERVAL_MS,
        onRecovery: () => wakeOnlineConnections('http-recovery'),
      });
      return state.pollScheduler;
    }
    const scheduleNext = (delayMs) => {
      if (state.pollTimer) {
        clearTimeout(state.pollTimer);
        state.pollTimer = null;
      }
      state.pollTimer = setTimeout(() => {
        state.pollTimer = null;
        runFallbackPoll();
      }, delayMs);
    };
    const runFallbackPoll = async () => {
      if (state.pollInFlight) {
        state.pollPendingImmediate = true;
        return null;
      }
      if (state.pollTimer) {
        clearTimeout(state.pollTimer);
        state.pollTimer = null;
      }
      state.pollInFlight = true;
      let online = false;
      try {
        const res = await pollHubStateOnce();
        online = Boolean(res && res.online);
      } catch (_err) {
        online = false;
      } finally {
        state.pollInFlight = false;
      }
      if (online) {
        const recovered = state.pollConsecutiveFailures > 0 || state.pollSawOffline;
        state.pollConsecutiveFailures = 0;
        state.pollSawOffline = false;
        if (recovered) wakeOnlineConnections('http-recovery');
      } else {
        state.pollConsecutiveFailures += 1;
        state.pollSawOffline = true;
      }
      if (state.pollPendingImmediate) {
        state.pollPendingImmediate = false;
        scheduleNext(0);
      } else {
        scheduleNext(computeHubPollDelayMs(state.pollConsecutiveFailures));
      }
      return { online };
    };
    state.pollScheduler = {
      start: () => runFallbackPoll(),
      stop: () => {
        if (state.pollTimer) {
          clearTimeout(state.pollTimer);
          state.pollTimer = null;
        }
      },
      wake: (opts) => {
        state.pollConsecutiveFailures = 0;
        if (opts && opts.force) return runFallbackPoll();
        return runFallbackPoll();
      },
      triggerNow: () => runFallbackPoll(),
    };
    return state.pollScheduler;
  }

  function startHubPolling() {
    if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) return null;
    return ensurePollScheduler().start();
  }

  function pollHubState() {
    if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) return null;
    return ensurePollScheduler().triggerNow();
  }

  function updateNavStats() {
    const statsOnline = state.hub.stats && typeof state.hub.stats.online === 'number' ? state.hub.stats.online : 0;
    const displayOnline = state.onlineCount > 0 ? state.onlineCount : statsOnline;
    const connected = state.hub.online || state.wsConnected;

    $('navMatchesCount').textContent = String(state.hub.live.length);
    $('navOnlineCount').textContent = String(displayOnline);
    $('navConnDot').classList.toggle('offline', !connected);
    $('sidebarOnlineBadge').textContent = String(displayOnline);
    const mobCount = $('mobileOnlineCount');
    if (mobCount) mobCount.textContent = String(displayOnline);
    updateMobileTabBadges();
  }

  let handoffServer;
  let handoff;
  let handoffTimer;

  function renderHubView() {
    const { serverUrl, lobbies, live } = state.hub;
    if (!handoff || handoffServer !== serverUrl) {
      handoffServer = serverUrl;
      handoff = window.AntsLobbyPool?.createLobbyHandoff?.(POOL_BASE_SIZE, POOL_STEP_SIZE);
    }
    // Keep raw hub data intact. Only the grid and host slot picker see held rooms.
    const now = performance.now();
    const { layout, expiresAt } = handoff
      ? handoff(lobbies, live, now)
      : { layout: computeSlotLayoutSafe(lobbies, live) };
    clearTimeout(handoffTimer);
    if (Number.isFinite(expiresAt)) handoffTimer = setTimeout(renderHubView, expiresAt - now);
    state.hub.layout = layout;
    state.hub.pool = {
      totalSlots: layout.totalSlots,
      takenCount: layout.takenCount,
      emptySlots: layout.emptySlots,
    };

    $('countOpenPill').textContent = String(layout.lobbies.length);
    $('countEmptyPill').textContent = String(layout.emptySlots);
    $('countLivePill').textContent = String(layout.live.length);

    const f = state.hubFilter;
    const showAll = f === 'all';
    const showOpen = f === 'open';
    const showEmpty = f === 'empty';
    const showLive = f === 'live';
    const allSection = $('allRoomsSection');
    if (allSection) allSection.classList.toggle('hidden', !showAll);
    $('openGamesSection').classList.toggle('hidden', !showOpen);
    $('emptyRoomsSection').classList.toggle('hidden', !showEmpty);
    $('liveGamesSection').classList.toggle('hidden', !showLive);

    if (showAll) {
      renderAllRoomsUnified(layout);
    } else if (showOpen) {
      renderOpenGames(layout.lobbies);
    } else if (showEmpty) {
      renderEmptyRoomsPool(layout);
    } else if (showLive) {
      renderLiveGames(layout.live);
    }
    // Refresh the label between normal hub polls. Only a new server response can unlock it.
    clearTimeout(state.liveDelayTickTimer);
    if ((showAll || showLive) && state.hub.online && layout.live.some(
      m => m.spectatable === false && !m.paused && m.turns > 0 && m.live_delay_remaining_s > 1
    )) {
      state.liveDelayTickTimer = setTimeout(renderHubView, 1000);
    }
  }

  function buildMapThumb(mapName) {
    const primarySrc = toImageSrc('', mapName);
    const fallbackSrc = toFallbackImageSrc('', mapName);
    const initialSrc = primarySrc || fallbackSrc;
    if (initialSrc) {
      const img = el('img', 'map-thumb');
      img.src = initialSrc;
      img.alt = formatMapLabel(mapName);
      let triedFallback = initialSrc === fallbackSrc;
      img.onerror = () => {
        if (!triedFallback && fallbackSrc && fallbackSrc !== initialSrc) {
          triedFallback = true;
          img.src = fallbackSrc;
          return;
        }
        const fb = el('div', 'map-thumb-fallback', formatMapLabel(mapName).slice(0, 2).toUpperCase());
        if (img.parentNode) img.parentNode.replaceChild(fb, img);
      };
      return img;
    }
    return el('div', 'map-thumb-fallback', formatMapLabel(mapName).slice(0, 2).toUpperCase());
  }

  function appendSeatIdentity(container, player, color) {
    container.appendChild(el('span', 'seat-dot dot-' + color));
    const name = container.appendChild(el('span', 'seat-name'));
    appendNameWithTagSafe(name, player.name || 'Player', '');
    if (player.bot) {
      const badge = container.appendChild(el('span', 'seat-bot-tag', 'BOT'));
      const level = player.botDifficulty;
      if (level) {
        badge.title = level + ' Bot';
        badge.appendChild(el('span', 'seat-level-' + level.toLowerCase(), ' · ' + level[0]));
      }
    }
  }

  function buildLobbyRosterGrid(entries, maxSlots) {
    const roster = el('div', 'card-roster');
    const total = Math.max(entries.length, Math.min(4, maxSlots || 0));
    for (let i = 0; i < total; i++) {
      const entry = entries[i] || null;
      if (!entry) {
        const emptyChip = el('div', 'seat-chip empty-seat');
        emptyChip.appendChild(el('span', 'seat-dot empty'));
        emptyChip.appendChild(el('span', 'seat-name', 'Open slot'));
        roster.appendChild(emptyChip);
        continue;
      }
      const seatIdx = Number.isInteger(entry.seat) && entry.seat >= 0 ? entry.seat : i;
      const chip = el('div', entry.bot ? 'seat-chip bot-seat' : 'seat-chip');
      chip.title = entry.bot ? entry.name + ' (BOT)' : entry.name || 'Player';
      appendSeatIdentity(chip, entry, 'grbk'[seatIdx % 4]);
      if (!entry.bot && entry.host) {
        const star = el('span', 'seat-host-star', '\u2605');
        star.title = 'Host';
        chip.appendChild(star);
      }
      roster.appendChild(chip);
    }
    return roster;
  }

  function isListedLobbyJoinableSafe(room) {
    const api = getTeamsApi();
    if (api && typeof api.isListedLobbyJoinable === 'function') {
      return api.isListedLobbyJoinable(room);
    }
    if (!room || typeof room !== 'object') return false;
    if (room.private === true) return false;
    if (typeof room.code !== 'string' || !room.code.trim()) return false;
    if (room.starting === true) return false;
    if (room.post_match === true) return false;
    if (typeof room.free === 'number' && Number.isFinite(room.free)) return room.free > 0;
    const people = Number(room.people) || 0;
    const bots = Number(room.bots) || 0;
    const size = Math.max(1, Math.min(4, Number(room.size) || 4));
    return size - (people + bots) > 0;
  }

  function describeListedLobbyStatusSafe(room) {
    const api = getTeamsApi();
    if (api && typeof api.describeListedLobbyStatus === 'function') {
      return api.describeListedLobbyStatus(room);
    }
    const isPrivate = Boolean(room && room.private === true);
    const isStarting = Boolean(room && room.starting === true);
    const isPostMatch = Boolean(room && room.post_match === true);
    const isReserved = false;
    const people = Number(room && room.people) || 0;
    const bots = Number(room && room.bots) || 0;
    const size = Math.max(1, Math.min(4, Number(room && room.size) || 4));
    const filled = Math.min(size, people + bots);
    const freeSeats =
      room && typeof room.free === 'number' && Number.isFinite(room.free)
        ? Math.max(0, Math.floor(room.free))
        : Math.max(0, size - filled);
    const isFull = freeSeats === 0;
    const joinable = isListedLobbyJoinableSafe(room);
    let badgeText = `${filled}/${size} OPEN`;
    let badgeCls = 'badge open';
    let footerNote = freeSeats === 1 ? '1 open seat' : `${freeSeats} open seats`;
    let actionLabel = 'Join';
    if (isPrivate) {
      badgeCls = 'badge locked';
      if (isStarting) { badgeText = 'Private \u00b7 Starting'; footerNote = 'Match starting'; }
      else if (isPostMatch) { badgeText = 'Private \u00b7 Post-Match'; footerNote = 'Viewing scorecard'; }
      else if (isFull) { badgeText = 'Private \u00b7 Full'; footerNote = 'Room full'; }
      else badgeText = 'Private';
    } else if (isStarting) {
      badgeCls = 'badge locked'; badgeText = 'STARTING'; footerNote = 'Match starting'; actionLabel = 'Starting';
    } else if (isPostMatch) {
      badgeCls = 'badge locked'; badgeText = 'POST-MATCH'; footerNote = 'Viewing scorecard'; actionLabel = 'Scorecard';
    } else if (isFull) {
      badgeCls = 'badge locked'; badgeText = `${filled}/${size} FULL`; footerNote = 'Room full'; actionLabel = 'Full';
    }
    return { isPrivate, isStarting, isPostMatch, isReserved, isFull, freeSeats, filled, size, joinable, badgeText, badgeCls, footerNote, actionLabel };
  }

  function buildFowBadge(enabled) {
    const badge = el('span', enabled ? 'badge fow-on' : 'badge fow-off', enabled ? 'FOW ON' : 'FOW OFF');
    const label = enabled ? 'Fog of War: On' : 'Fog of War: Off';
    badge.setAttribute('role', 'img');
    badge.setAttribute('title', label);
    badge.setAttribute('aria-label', label);
    return badge;
  }

  function buildOpenRoomCard(room, myRoomCodeLower) {
    const status = describeListedLobbyStatusSafe(room);
    const isPrivate = status.isPrivate;
    const isYourRoom = Boolean(
      myRoomCodeLower &&
      room &&
      typeof room.code === 'string' &&
      room.code.trim().toLowerCase() === myRoomCodeLower
    );
    const slotNum = Number.isInteger(room.slot) && room.slot >= 1 ? room.slot : 1;
    const cardCls = isPrivate
      ? (isYourRoom ? 'lobby-card locked-card your-room-card' : 'lobby-card locked-card')
      : (isYourRoom ? 'lobby-card open-card your-room-card' : 'lobby-card open-card');
    const card = el('div', cardCls);
    card.appendChild(buildTileArtImg(slotNum));

    const people = Number(room.people) || 0;
    const bots = Number(room.bots) || 0;
    const size = status.size;

    const header = el('div', 'card-header');
    header.appendChild(buildMapThumb(room.map));

    const headText = el('div', 'card-head-text');
    const top = el('div', 'card-top');
    const titleGroup = el('div', 'card-title-group');
    titleGroup.appendChild(el('span', 'slot-num-pill', `#${slotNum}`));
    const customTitle = !isPrivate && typeof room.title === 'string' ? room.title.trim() : '';
    if (customTitle) {
      titleGroup.appendChild(el('span', 'card-room-title', customTitle));
    } else {
      titleGroup.appendChild(el('span', 'card-map', formatMapLabel(room.map)));
    }
    top.appendChild(titleGroup);
    headText.appendChild(top);

    const modeLabel = room.mode === '187' ? 'Mode 187' : 'Highest Score';
    const subParts = [];
    if (customTitle) subParts.push(formatMapLabel(room.map));
    subParts.push(modeLabel);
    headText.appendChild(el('div', 'card-meta', subParts.join(' \u00b7 ')));
    header.appendChild(headText);

    const badges = el('div', 'card-badges');
    if (isYourRoom) badges.appendChild(el('span', 'badge your-room', 'YOUR ROOM'));
    badges.appendChild(el('span', status.badgeCls, status.badgeText));
    header.appendChild(badges);
    card.appendChild(header);

    // Build 2x2 seated player roster (public GET /lobbies provides `room.players`; fallback gracefully for private/legacy)
    const rosterEntries = [];
    if (!isPrivate && Array.isArray(room.players) && room.players.length > 0) {
      for (const p of room.players.slice(0, 4)) {
        if (!p || typeof p.name !== 'string') continue;
        rosterEntries.push({
          seat: Number.isInteger(p.seat) ? p.seat : rosterEntries.length,
          name: p.name,
          bot: Boolean(p.bot),
          // Public /lobbies supplies planned bot seats as "Easy Bot", etc.
          botDifficulty: p.bot && /^(Easy|Medium|Hard) Bot$/.exec(p.name)?.[1],
          host: Boolean(p.host),
        });
      }
    } else {
      if (people > 0 || room.host) {
        rosterEntries.push({ seat: 0, name: room.host || 'Player', bot: false, host: Boolean(room.host) });
      }
      for (let i = 1; i < people && rosterEntries.length < size; i++) {
        rosterEntries.push({ seat: rosterEntries.length, name: isPrivate ? 'Private Player' : `Player ${i + 1}`, bot: false, host: false });
      }
      for (let i = 0; i < bots && rosterEntries.length < size; i++) {
        rosterEntries.push({ seat: rosterEntries.length, name: 'Bot', bot: true, host: false });
      }
    }
    card.appendChild(buildLobbyRosterGrid(rosterEntries, size));

    const footer = el('div', 'card-footer');
    footer.appendChild(buildFowBadge(room.fog));
    footer.appendChild(el('span', 'card-foot-note', status.footerNote));

    if (isYourRoom) {
      const returnBtn = el('button', 'btn-sm btn-gold-outline btn-return-room', 'RETURN');
      returnBtn.type = 'button';
      returnBtn.addEventListener('click', () => setActiveView('lobby'));
      footer.appendChild(returnBtn);
    } else if (isPrivate) {
      footer.appendChild(el('span', 'section-note', 'Code required'));
    } else if (!status.joinable) {
      const statusBtn = el('button', 'btn-sm btn-ghost', status.actionLabel);
      statusBtn.type = 'button';
      statusBtn.disabled = true;
      footer.appendChild(statusBtn);
    } else {
      const joinBtn = el('button', 'btn-sm btn-emerald', 'Join');
      joinBtn.type = 'button';
      joinBtn.addEventListener('click', () => joinOnlineRoom(room.code, slotNum, { wsPath: room.ws_path || '' }));
      footer.appendChild(joinBtn);
    }
    card.appendChild(footer);
    return card;
  }

  function buildEmptySlotCard(slotNumber) {
    const slot = el('div', 'empty-slot');
    slot.tabIndex = 0;
    slot.setAttribute('role', 'button');
    slot.setAttribute('aria-label', `Host in Lobby ${slotNumber}`);
    slot.appendChild(buildTileArtImg(slotNumber));

    // Compact row (shown in List view)
    const listRow = el('div', 'empty-slot-list-row');
    const left = el('div', 'empty-slot-left');
    left.appendChild(el('div', 'plus-circle', '+'));
    left.appendChild(el('div', 'empty-title', `Lobby #${slotNumber}`));
    listRow.appendChild(left);
    listRow.appendChild(el('span', 'host-here-tag', '+ Host here'));
    slot.appendChild(listRow);

    // Tiles view
    const tileHead = el('div', 'empty-slot-tile-head');
    const titleWrap = el('div', 'empty-slot-tile-title-wrap');
    titleWrap.appendChild(el('span', 'slot-num-pill', `#${slotNumber}`));
    titleWrap.appendChild(el('span', 'empty-title', `Lobby ${slotNumber}`));
    tileHead.appendChild(titleWrap);
    tileHead.appendChild(el('span', 'slot-dormant-pill', '\u2022 OPEN'));
    slot.appendChild(tileHead);

    const tileCenter = el('div', 'empty-slot-tile-center open-crest-center');
    const crest = el('span', 'open-colony-crest');
    crest.setAttribute('aria-hidden', 'true');
    tileCenter.appendChild(crest);
    tileCenter.appendChild(el('div', 'slot-colony-label', 'CLAIM THIS COLONY'));
    tileCenter.appendChild(el('div', 'slot-colony-sub', 'Open room · Host a match'));
    slot.appendChild(tileCenter);

    const tileFoot = el('div', 'empty-slot-tile-foot');
    tileFoot.appendChild(el('span', 'card-foot-note', 'Open lobby'));
    tileFoot.appendChild(el('span', 'open-host-pill', '+ HOST'));
    slot.appendChild(tileFoot);

    const openHandler = () => modalsCtrl.openHostPrompt(slotNumber);
    slot.addEventListener('click', openHandler);
    slot.addEventListener('keydown', (ev) => {
      if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); openHandler(); }
    });
    return slot;
  }

  function parseLivePlayerEntry(rawName, fallbackIdx) {
    const colors = ['Green', 'Red', 'Blue', 'Black'];
    const raw = typeof rawName === 'string' ? rawName : '';
    const prefix = /^(Green|Red|Blue|Black)(?: \(([\s\S]*)\))?$/.exec(raw.trim());
    const seat = prefix ? colors.indexOf(prefix[1]) : (fallbackIdx || 0) % 4;
    const label = (prefix ? prefix[2] || prefix[1] : raw.trim()) || 'Player';
    const named = /^(.+?)\s+\(bot(?:,\s*(Easy|Medium|Hard))?\)$/i.exec(label);
    const generic = /^Bot(?: \((Easy|Medium|Hard)\))?$/i.exec(label);
    const level = named?.[2] || generic?.[1] || '';
    return {
      seat, colorName: colors[seat], raw,
      name: named ? named[1] : generic ? 'Bot' : label,
      bot: Boolean(named || generic),
      botDifficulty: level ? level[0].toUpperCase() + level.slice(1).toLowerCase() : '',
    };
  }

  function liveMatchStats(match) {
    const players = Array.isArray(match.players) ? match.players : [];
    const sides = Array.isArray(match.sides) ? match.sides.slice(0, players.length) : [];
    const teams = [...new Set(sides.filter((side, i) =>
      Number.isInteger(side) && sides.indexOf(side) !== i))];
    const hasTeams = teams.length > 0;
    const is187 = match.mode === '187';
    const hasIndividual = Array.isArray(match.individual_scores);
    const statOf = (key, i) => {
      let stat = match[key]?.[i];
      if (is187 && key === 'kills' && !Number.isFinite(stat) && Number.isFinite(match.scores?.[i])) {
        stat = match.scores[i];
      }
      return Number.isFinite(stat) ? stat : null;
    };

    const scoreOf = (i, allied) => {
      if (match.scores?.[i] === null) return null;
      if (allied && hasIndividual) {
        const indiv = match.individual_scores[i];
        if (indiv === null) return null;
        if (Number.isFinite(indiv)) return indiv;
      }
      const fallback = match.scores?.[i];
      return Number.isFinite(fallback) ? fallback : null;
    };

    const teamCombinedScore = (indices) => {
      for (const idx of indices) {
        if (Number.isFinite(match.scores?.[idx])) return match.scores[idx];
      }
      return null;
    };

    const sumStat = (key, indices) => {
      let total = 0;
      let any = false;
      for (const idx of indices) {
        const val = statOf(key, idx);
        if (val !== null) {
          total += val;
          any = true;
        }
      }
      return any ? total : null;
    };

    const bySide = new Map();
    const playerGroups = [];
    players.forEach((_, i) => {
      const side = Number.isInteger(sides[i]) ? sides[i] : 'solo:' + i;
      if (!bySide.has(side)) bySide.set(side, { side, teamIdx: teams.indexOf(side), indices: [] });
      playerGroups[i] = bySide.get(side);
      playerGroups[i].indices.push(i);
    });
    const groups = [...bySide.values()];
    const spectate = window.AntsLobbyPool.describeLiveMatchSpectate(match, {
      fetchedAtMs: state.hub.fetchedAt,
      nowMs: Date.now(),
    });
    return { players, groups, playerGroups, hasTeams, is187, statOf, scoreOf, teamCombinedScore, sumStat, spectate };
  }

  function renderLiveStatsPopoverContent(portal, match) {
    const { players, groups, hasTeams, is187, statOf, scoreOf, teamCombinedScore, sumStat, spectate } = liveMatchStats(match);
    const head = el('div', 'lsp-head');
    head.appendChild(el('strong', '', match.title?.trim() || formatMapLabel(match.map)));
    head.appendChild(el('span', 'lsp-pill', is187 ? 'Mode 187' : 'Highest Score'));
    if (hasTeams) head.appendChild(el('span', 'lsp-pill lsp-team', 'Allies'));
    const clock = el('span', 'lsp-clock', formatMatchClock(match.seconds ?? match.turns / 20));
    head.appendChild(clock);

    const table = el('table', 'lsp-table');
    const headers = table.appendChild(el('thead')).appendChild(el('tr'));
    const columns = ['Kills', 'Deaths', 'Hatches', 'Ants'];
    if (!is187) columns.unshift('Score');
    for (const label of ['Player', ...columns]) {
      headers.appendChild(el('th', '', label)).scope = 'col';
    }
    const body = table.appendChild(el('tbody'));

    const groupLeaderVal = (grp) => {
      if (is187) {
        const val = sumStat('kills', grp.indices);
        return val !== null ? val : 0;
      }
      const val = teamCombinedScore(grp.indices);
      return val !== null ? val : 0;
    };
    const best = Math.max(0, ...groups.map(groupLeaderVal));

    const appendPlayerRow = (i, teamIdx, isLeader) => {
      const player = parseLivePlayerEntry(players[i], i);
      const isLeft = match.scores?.[i] === null;
      const isOut = is187 && !isLeft && match.ants?.[i] === 0 && Number(match.deaths?.[i]) > 0;
      const allied = teamIdx !== -1;
      const rowCls = [
        allied ? 'lsp-team-member' : '',
        isLeader ? 'lsp-leader' : '',
        isOut || isLeft ? 'lsp-out' : '',
      ].filter(Boolean).join(' ');
      const row = body.appendChild(el('tr', rowCls));
      const cell = row.appendChild(el('th'));
      cell.scope = 'row';
      const identity = cell.appendChild(el('div', 'lsp-player'));
      identity.appendChild(el('span', 'seat-dot dot-' + 'grbk'[player.seat]));
      const nameEl = el('span', 'lsp-name');
      appendNameWithTagSafe(nameEl, player.name, '');
      identity.appendChild(nameEl);
      if (player.bot) identity.appendChild(el('span', 'lsp-pill',
        player.botDifficulty ? 'BOT · ' + player.botDifficulty : 'BOT'));
      if (allied) identity.appendChild(el('span', 'lsp-pill lsp-team', 'T' + (teamIdx + 1)));
      if (isLeft) identity.appendChild(el('span', 'lsp-pill', 'Left'));
      else if (isOut) identity.appendChild(el('span', 'lsp-pill lsp-eliminated', 'Out'));
      for (const label of columns) {
        const key = label === 'Score' ? 'scores' : label.toLowerCase();
        const stat = key === 'scores' ? scoreOf(i, allied) : statOf(key, i);
        row.appendChild(el('td', '', stat !== null ? stat.toLocaleString() : '—'));
      }
    };

    for (const grp of groups) {
      const isLeader = best > 0 && groupLeaderVal(grp) === best;
      if (grp.teamIdx !== -1 && grp.indices.length > 1) {
        const teamRowCls = ['lsp-team-row', isLeader ? 'lsp-leader' : ''].filter(Boolean).join(' ');
        const teamRow = body.appendChild(el('tr', teamRowCls));
        const teamCell = teamRow.appendChild(el('th'));
        teamCell.scope = 'rowgroup';
        const teamHead = teamCell.appendChild(el('div', 'lsp-player lsp-team-head'));
        teamHead.appendChild(el('span', 'lsp-pill lsp-team', 'Team ' + (grp.teamIdx + 1)));
        teamHead.appendChild(el('span', 'lsp-team-total-label', 'Combined'));
        for (const label of columns) {
          const key = label === 'Score' ? 'scores' : label.toLowerCase();
          const stat = key === 'scores' ? teamCombinedScore(grp.indices) : sumStat(key, grp.indices);
          teamRow.appendChild(el('td', 'lsp-team-val', stat !== null ? stat.toLocaleString() : '—'));
        }
        for (const idx of grp.indices) appendPlayerRow(idx, grp.teamIdx, false);
      } else {
        for (const idx of grp.indices) appendPlayerRow(idx, grp.teamIdx, isLeader);
      }
    }

    portal.replaceChildren(head, table);
    if (!Array.isArray(match.scores)) {
      portal.appendChild(el('div', 'lsp-wait',
        match.fog === true ? 'Fog of War \u2014 live stats hidden during match.' : 'Starting — waiting for first stats…'));
    }
    portal.appendChild(el('div', 'lsp-hint',
      spectate.spectatable
        ? 'Click Spectate to watch live'
        : spectate.delayed
          ? `Live spectate unlocks in ${spectate.delayRemainingS}s`
          : 'Live spectating unavailable while match is in progress'));
  }

  function positionLiveStats(portal, card) {
    const rect = card.getBoundingClientRect();
    const { width, height } = portal.getBoundingClientRect();
    const maxX = window.innerWidth - width - 12;
    const maxY = window.innerHeight - height - 12;
    let left = (rect.left + rect.right - width) / 2;
    let top = rect.bottom + 6;
    if (top > maxY) {
      if (rect.top - height - 6 >= 12) top = rect.top - height - 6;
      else if (rect.right + 6 <= maxX || rect.left >= width + 18) {
        left = rect.right + 6 <= maxX ? rect.right + 6 : rect.left - width - 6;
        top = rect.top;
      } else if (rect.top > window.innerHeight - rect.bottom) top = rect.top - height - 6;
    }
    portal.style.left = Math.max(12, Math.min(left, maxX)) + 'px';
    portal.style.top = Math.max(12, Math.min(top, maxY)) + 'px';
  }

  const liveMatches = new WeakMap();
  let livePortal, liveAnchor, liveOpenTimer, liveHideTimer;

  function hideLiveStats() {
    clearTimeout(liveOpenTimer);
    clearTimeout(liveHideTimer);
    liveAnchor?.removeAttribute('aria-describedby');
    liveAnchor = null;
    if (livePortal) livePortal.hidden = true;
  }

  function scheduleLiveStatsHide() {
    clearTimeout(liveHideTimer);
    liveHideTimer = setTimeout(() => {
      if (!liveAnchor?.matches(':hover, :focus-within') && !livePortal?.matches(':hover')) hideLiveStats();
    }, 140);
  }

  function showLiveStats(card, refreshing = false) {
    if (!refreshing) clearTimeout(liveHideTimer);
    clearTimeout(liveOpenTimer);
    if (!card.isConnected) return;
    if (!livePortal) {
      livePortal = el('div', 'live-stats-popover');
      livePortal.id = 'liveStatsPopover';
      livePortal.hidden = true;
      livePortal.setAttribute('role', 'tooltip');
      document.body.appendChild(livePortal);
      livePortal.addEventListener('mouseenter', () => clearTimeout(liveHideTimer));
      livePortal.addEventListener('mouseleave', scheduleLiveStatsHide);
      window.addEventListener('resize', hideLiveStats);
    }
    liveAnchor?.removeAttribute('aria-describedby');
    liveAnchor = card;
    renderLiveStatsPopoverContent(livePortal, liveMatches.get(card));
    livePortal.hidden = false;
    positionLiveStats(livePortal, card);
    card.setAttribute('aria-describedby', livePortal.id);
  }

  function bindLiveStats(card, match) {
    liveMatches.set(card, match);
    card.dataset.liveId = String(match.id || match.code || 'slot:' + (match.slot || 1));
    card.tabIndex = 0;
    card.addEventListener('mouseenter', () => {
      clearTimeout(liveHideTimer);
      clearTimeout(liveOpenTimer);
      if (liveAnchor) showLiveStats(card);
      else liveOpenTimer = setTimeout(() => showLiveStats(card), 120);
    });
    card.addEventListener('mouseleave', () => {
      clearTimeout(liveOpenTimer);
      scheduleLiveStatsHide();
    });
    card.addEventListener('focusin', () => {
      if (!restoringLiveFocus) showLiveStats(card);
    });
    card.addEventListener('focusout', scheduleLiveStatsHide);
  }

  document.addEventListener('keydown', (ev) => {
    if (ev.key === 'Escape') hideLiveStats();
  }, true);
  window.addEventListener('scroll', (ev) => {
    if (ev.target !== livePortal) hideLiveStats();
  }, true);

  let restoringLiveFocus = false;

  function reconcileLiveCards(container, entries) {
    const focused = document.activeElement;
    const focusedCard = focused?.closest('.live-card');
    const activeKey = liveAnchor?.dataset.liveId;
    const focusKey = focusedCard?.dataset.liveId;
    reconcileCards(container, entries);
    let anchor;
    for (const [index, entry] of entries.entries()) {
      if (!entry.match) continue;
      const card = container.children[index];
      liveMatches.set(card, entry.match);
      if (card.dataset.liveId === activeKey) anchor = card;
      if (card.dataset.liveId === focusKey && card !== focusedCard) {
        const target = focused === focusedCard ? card : card.querySelector('.btn-spectate');
        // Restoring focus must not reopen a dismissed tooltip or override a different hovered card.
        if (target && typeof target.focus === 'function') {
          restoringLiveFocus = true;
          try { target.focus({ preventScroll: true }); }
          finally { restoringLiveFocus = false; }
        }
      }
    }
    if (!activeKey) return;
    if (!anchor) hideLiveStats();
    else if (anchor !== liveAnchor) showLiveStats(anchor, true);
    else positionLiveStats(livePortal, anchor);
  }

  function buildLiveMatchCard(match) {
    const slotNum = Number.isInteger(match.slot) && match.slot >= 1 ? match.slot : 1;
    const { players, groups, playerGroups, hasTeams, is187, statOf, teamCombinedScore, sumStat, spectate } = liveMatchStats(match);
    // Repeated sides use the popover's numbering. Stable sort keeps solos in seat order.
    const teamOrder = group => group.teamIdx < 0 ? groups.length : group.teamIdx;
    groups.sort((a, b) => teamOrder(a) - teamOrder(b));
    const format = groups.length === 2 || hasTeams ? groups.map(g => g.indices.length).join('v') : 'FFA';
    const card = el('div', is187 ? 'lobby-card live-card mode-187-card' : 'lobby-card live-card');
    bindLiveStats(card, match);
    card.appendChild(buildTileArtImg(slotNum));

    const header = el('div', 'card-header');
    header.appendChild(buildMapThumb(match.map));

    const headText = el('div', 'card-head-text');
    const top = el('div', 'card-top');
    const titleGroup = el('div', 'card-title-group');
    titleGroup.appendChild(el('span', 'slot-num-pill', `#${slotNum}`));
    const liveTitle = typeof match.title === 'string' ? match.title.trim() : '';
    if (liveTitle) {
      titleGroup.appendChild(el('span', 'card-room-title', liveTitle));
    } else {
      titleGroup.appendChild(el('span', 'card-map', formatMapLabel(match.map)));
    }
    top.appendChild(titleGroup);
    headText.appendChild(top);

    const subParts = [];
    if (liveTitle) subParts.push(formatMapLabel(match.map));
    subParts.push(is187 ? 'Mode 187' : 'Highest Score', format);
    headText.appendChild(el('div', 'card-meta', subParts.join(' \u00b7 ')));
    header.appendChild(headText);

    const liveBadge = el('span', 'badge live');
    liveBadge.appendChild(el('span', 'dot-red'));
    const secs = typeof match.seconds === 'number' ? match.seconds : typeof match.turns === 'number' ? match.turns / 20 : 0;
    liveBadge.appendChild(document.createTextNode(`IN MATCH \u00b7 ${formatMatchClock(secs)}`));
    if (match.paused === true) header.appendChild(el('span', 'badge paused', 'Paused'));
    header.appendChild(liveBadge);
    card.appendChild(header);

    const left = i => match.scores?.[i] === null;
    const out = i => is187 && !left(i) && match.ants?.[i] === 0 && Number(match.deaths?.[i]) > 0;
    const inactive = i => left(i) || out(i);
    const count = (n, unit) => n === null ? '' : n.toLocaleString() + ' ' + unit + (n === 1 ? '' : 's');
    const combat = (kills, ants, eliminated = false) =>
      [count(kills, 'kill'), eliminated ? 'OUT' : count(ants, 'ant')].filter(Boolean).join(' · ') || '—';

    function sideScore(indices) {
      if (!is187) return teamCombinedScore(indices)?.toLocaleString() ?? '—';
      if (indices.every(inactive)) return indices.every(left) ? 'Left' : 'OUT';
      return combat(sumStat('kills', indices), sumStat('ants', indices.filter(i => !left(i))));
    }

    function member(i, group, pod) {
      const player = parseLivePlayerEntry(players[i], i);
      const color = 'grbk'[player.seat];
      const allied = group.teamIdx >= 0;
      let value, detail;
      if (left(i)) {
        value = 'Left';
        detail = 'Left match';
      } else if (is187) {
        const ants = statOf('ants', i);
        value = combat(statOf('kills', i), ants, out(i));
        detail = out(i) ? value.replace('OUT', 'Eliminated') : value + (ants !== null ? ' alive' : '');
      } else {
        const individual = allied ? statOf('individual_scores', i) : null;
        value = (individual ?? statOf('scores', i))?.toLocaleString() ?? '—';
        detail = 'Score: ' + value;
        if (individual !== null) detail += ' (Team: ' + sideScore(group.indices) + ')';
      }

      const soloRow = pod && players.length === 1;
      const cls = soloRow ? 'seat-chip live-solo-pod' : (pod ? 'seat-chip live-ffa-pod' : 'matchup-member');
      const row = el('div', cls + (inactive(i) ? ' eliminated-seat' : '') + (player.bot ? ' bot-seat' : ''));
      const bot = player.botDifficulty ? ' (BOT · ' + player.botDifficulty + ')' : ' (BOT)';
      row.title = player.name + (player.bot ? bot : '') + ' — ' + detail;
      const top = pod ? row.appendChild(el('div', 'seat-chip-top')) : row;
      appendSeatIdentity(top, player, color);
      if (pod && allied) top.appendChild(el('span', 'seat-team-tag', 'T' + (group.teamIdx + 1)));
      const bottom = (pod && !soloRow) ? row.appendChild(el('div', 'seat-chip-sub')) : row;
      bottom.appendChild(el('span', 'seat-score sc-' + color, value));
      return row;
    }

    if (groups.length === 2) {
      const matchup = card.appendChild(el('div', 'live-matchup'));
      groups.forEach((group, index) => {
        if (index) matchup.appendChild(el('span', 'matchup-vs', 'VS'));
        const side = matchup.appendChild(el('div', 'matchup-side ' + (index ? 'side-right' : 'side-left')));
        const head = side.appendChild(el('div', 'matchup-side-head'));
        const label = group.teamIdx < 0 ? 'SOLO' : 'TEAM ' + (group.teamIdx + 1);
        head.appendChild(el('span', 'matchup-side-label', label));
        head.appendChild(el('strong', 'matchup-side-score', sideScore(group.indices)));
        const rows = side.appendChild(el('div', 'matchup-side-rows'));
        for (const i of group.indices) rows.appendChild(member(i, group, false));
      });
    } else {
      const grid = card.appendChild(el('div', players.length === 1 ? 'card-roster live-ffa-grid live-solo-grid' : 'card-roster live-ffa-grid'));
      players.forEach((_, i) => grid.appendChild(member(i, playerGroups[i], true)));
    }

    const footer = el('div', 'card-footer');
    if (typeof match.fog === 'boolean') footer.appendChild(buildFowBadge(match.fog));
    if (is187) {
      const totalCount = players.length || match.scores?.length || 2;
      const activeCount = totalCount - players.filter((_, i) => inactive(i)).length;
      const statusText = activeCount < totalCount
        ? `Last Colony \u00b7 ${activeCount}/${totalCount} active`
        : `Last Colony \u00b7 ${activeCount} active`;
      footer.appendChild(el('span', 'score-status-187', statusText));
    } else {
      const countInMatch = players.length || 2;
      footer.appendChild(el('span', 'card-foot-note', `${countInMatch} ${countInMatch === 1 ? 'player' : 'players'} in match`));
    }

    const specBtn = el('button', spectate.spectatable ? 'btn-sm btn-spectate' : 'btn-sm btn-spectate is-delayed');
    specBtn.type = 'button';
    specBtn.appendChild(createEyeIconSvg());
    specBtn.appendChild(document.createTextNode(spectate.label));
    if (spectate.spectatable) {
      specBtn.addEventListener('click', () => spectateLiveMatch(match));
    } else {
      specBtn.disabled = true;
      specBtn.setAttribute('aria-disabled', 'true');
      specBtn.title = spectate.delayed
        ? `Live spectate unlocks in ${spectate.delayRemainingS}s`
        : spectate.fogLocked
          ? 'Fog of War active \u2014 live spectating is disabled during the match'
          : 'Match in progress \u2014 live spectating unavailable';
    }
    footer.appendChild(specBtn);

    card.appendChild(footer);
    return card;
  }

  function reconcileCards(container, entries) {
    if (!container) return;
    const existingByKey = new Map();
    const children = Array.from(container.children || []);
    for (let i = 0; i < children.length; i++) {
      const ch = children[i];
      const key = ch && ch.dataset ? ch.dataset.cardKey : '';
      if (key && !existingByKey.has(key)) {
        existingByKey.set(key, ch);
      }
    }
    const desired = [];
    const keptSet = new Set();
    for (let i = 0; i < entries.length; i++) {
      const entry = entries[i];
      const existing = existingByKey.get(entry.key);
      if (existing && existing.dataset && existing.dataset.cardSig === entry.sig) {
        desired.push(existing);
        keptSet.add(existing);
      } else {
        const node = entry.build();
        if (node && node.dataset) {
          node.dataset.cardKey = entry.key;
          node.dataset.cardSig = entry.sig;
        }
        desired.push(node);
      }
    }
    for (let i = 0; i < children.length; i++) {
      const ch = children[i];
      if (!keptSet.has(ch) && ch.parentNode === container) {
        container.removeChild(ch);
      }
    }
    let cursor = container.firstElementChild || container.firstChild || null;
    for (let i = 0; i < desired.length; i++) {
      const node = desired[i];
      if (node === cursor) {
        cursor = cursor.nextElementSibling || cursor.nextSibling || null;
      } else {
        container.insertBefore(node, cursor);
      }
    }
  }

  function buildOpenRoomCardSig(room, myRoomCodeLower) {
    const slotNum = Number.isInteger(room.slot) && room.slot >= 1 ? room.slot : 1;
    const isPrivate = room && room.private === true;
    const code = room && typeof room.code === 'string' ? room.code : '';
    const isYourRoom = Boolean(myRoomCodeLower && code && code.trim().toLowerCase() === myRoomCodeLower);
    const title = !isPrivate && typeof room.title === 'string' ? room.title.trim() : '';
    const seatsSig = Array.isArray(room.seats)
      ? room.seats.map((s) => `${(s && s.name) || ''}:${(s && s.kind) || ''}`).join(',')
      : '';
    const playersSig = Array.isArray(room.players)
      ? room.players.map((p) => `${p && p.seat}:${(p && p.name) || ''}:${p && p.bot ? 1 : 0}:${p && p.host ? 1 : 0}`).join(',')
      : '';
    return [
      'open',
      slotNum,
      code,
      title,
      room.map || '',
      room.host || '',
      room.mode || '',
      room.fog ? 1 : 0,
      Number(room.people) || 0,
      Number(room.bots) || 0,
      typeof room.free === 'number' ? room.free : -1,
      Number(room.size) || 4,
      room.starting === true ? 1 : 0,
      room.post_match === true ? 1 : 0,
      isPrivate ? 1 : 0,
      isYourRoom ? 1 : 0,
      seatsSig,
      playersSig,
      state.hub.online ? 1 : 0,
      state.hubViewMode || '',
      state.hubFilter || '',
    ].join('\x1f');
  }

  function buildLiveMatchCardSig(match) {
    const slotNum = Number.isInteger(match.slot) && match.slot >= 1 ? match.slot : 1;
    const title = typeof match.title === 'string' ? match.title.trim() : '';
    const secs = typeof match.seconds === 'number' ? match.seconds : typeof match.turns === 'number' ? match.turns / 20 : 0;
    const { spectate } = liveMatchStats(match);
    const stats = JSON.stringify([match.players, match.scores, match.individual_scores, match.sides,
      match.kills, match.deaths, match.hatches, match.ants]);
    return [
      'live',
      slotNum,
      match.id || match.code || '',
      title,
      match.map || '',
      match.mode || '',
      typeof match.fog === 'boolean' ? (match.fog ? 1 : 0) : -1,
      formatMatchClock(secs),
      match.paused === true ? 1 : 0,
      spectate.spectatable ? 1 : 0,
      spectate.label,
      stats,
      state.hub.online ? 1 : 0,
      state.hubViewMode || '',
      state.hubFilter || '',
    ].join('\x1f');
  }

  function buildEmptySlotCardSig(slotNumber) {
    return ['empty', slotNumber, state.hub.online ? 1 : 0, state.hubViewMode || '', state.hubFilter || ''].join('\x1f');
  }

  function renderAllRoomsUnified(layout) {
    const container = $('allRoomsGrid');
    if (!container) return;

    const myRoomCodeLower = state.lobby.roomCode ? state.lobby.roomCode.trim().toLowerCase() : '';
    const slots = Array.isArray(layout && layout.slots) ? layout.slots : [];
    const entries = [];
    for (const entry of slots) {
      if (entry.kind === 'open' && entry.item) {
        const room = entry.item;
        const slotNum = Number.isInteger(room.slot) && room.slot >= 1 ? room.slot : entry.slot;
        entries.push({
          key: `open:${slotNum}:${room.code || slotNum}`,
          sig: buildOpenRoomCardSig(room, myRoomCodeLower),
          build: () => buildOpenRoomCard(room, myRoomCodeLower),
        });
      } else if (entry.kind === 'live' && entry.item) {
        const match = entry.item;
        const slotNum = Number.isInteger(match.slot) && match.slot >= 1 ? match.slot : entry.slot;
        entries.push({
          key: `live:${slotNum}:${match.id || match.code || slotNum}`,
          match,
          sig: buildLiveMatchCardSig(match),
          build: () => buildLiveMatchCard(match),
        });
      } else {
        const slotNum = entry.slot;
        entries.push({
          key: `empty:${slotNum}`,
          sig: buildEmptySlotCardSig(slotNum),
          build: () => buildEmptySlotCard(slotNum),
        });
      }
    }
    reconcileLiveCards(container, entries);
  }

  function renderOpenGames(lobbies) {
    const container = $('openGamesGrid');
    if (!container) return;

    if (!lobbies.length) {
      const onlineFlag = state.hub.online ? '1' : '0';
      reconcileCards(container, [{
        key: 'empty-state:open',
        sig: `empty-state:open:${onlineFlag}`,
        build: () => {
          const box = el('div', 'empty-state-box');
          box.style.gridColumn = '1 / -1';
          box.appendChild(el('span', '', state.hub.online
            ? 'No open rooms waiting right now. Host one in an empty room below!'
            : 'Server offline — host a Private game with bots below.'));
          const btn = el('button', 'btn-sm btn-emerald', '+ Quick Host');
          btn.type = 'button';
          btn.addEventListener('click', () => modalsCtrl.openHostPrompt(null));
          box.appendChild(btn);
          return box;
        },
      }]);
      return;
    }

    const myRoomCodeLower = state.lobby.roomCode ? state.lobby.roomCode.trim().toLowerCase() : '';
    const entries = lobbies.map((room) => {
      const slotNum = Number.isInteger(room.slot) && room.slot >= 1 ? room.slot : 1;
      return {
        key: `open:${slotNum}:${room.code || slotNum}`,
        sig: buildOpenRoomCardSig(room, myRoomCodeLower),
        build: () => buildOpenRoomCard(room, myRoomCodeLower),
      };
    });
    reconcileCards(container, entries);
  }

  function renderEmptyRoomsPool(layout) {
    const container = $('emptyRoomsGrid');
    if (!container) return;

    const slotNumbers = Array.isArray(layout && layout.emptySlotNumbers) ? layout.emptySlotNumbers : [];
    const entries = slotNumbers.map((slotNumber) => ({
      key: `empty:${slotNumber}`,
      sig: buildEmptySlotCardSig(slotNumber),
      build: () => buildEmptySlotCard(slotNumber),
    }));
    reconcileCards(container, entries);
  }

  function renderLiveGames(liveList) {
    const container = $('liveGamesGrid');
    if (!container) return;

    if (!liveList.length) {
      reconcileLiveCards(container, [{
        key: 'empty-state:live',
        sig: 'empty-state:live',
        build: () => {
          const box = el('div', 'empty-state-box');
          box.style.gridColumn = '1 / -1';
          box.appendChild(el('span', '', 'No live matches in progress right now.'));
          return box;
        },
      }]);
      return;
    }

    const entries = liveList.map((match) => {
      const slotNum = Number.isInteger(match.slot) && match.slot >= 1 ? match.slot : 1;
      return {
        key: `live:${slotNum}:${match.id || match.code || slotNum}`,
        match,
        sig: buildLiveMatchCardSig(match),
        build: () => buildLiveMatchCard(match),
      };
    });
    reconcileLiveCards(container, entries);
  }

  // ==================== UNIFIED GAME LOBBY (REAL-TIME /ws SYNC) ====================
  function clearLobbyReturnRetryTimer() {
    if (state.lobby.returnRetryTimer) {
      clearTimeout(state.lobby.returnRetryTimer);
      state.lobby.returnRetryTimer = null;
    }
  }

  function captureLobbyReturnSnapshot(mode, codeOverride, seatKeyOverride) {
    return {
      mode,
      code: codeOverride || state.lobby.roomCode || '',
      wsPath: normalizeShardWsPath(state.lobby.wsPath),
      seatKey: typeof seatKeyOverride === 'string' ? seatKeyOverride : '',
      slotNumber: state.lobby.slotNumber,
      visibility: state.lobby.visibility || 'public',
      wasLeader: Boolean(state.lobby.isLeader),
      map: state.lobby.selectedMapName || 'TREASURE.LVL',
      title: state.lobby.roomTitle || '',
      gameMode: state.lobby.gameMode || 'highest-score',
      fog: Boolean(state.lobby.fog), exploredStart: state.lobby.exploredStart,
      seatTeams: state.lobby.seatTeams || 0,
      seats: Array.isArray(state.lobby.seats)
        ? state.lobby.seats.map((s) => ({ ...s }))
        : createDefaultSeats(),
      customColors: Array.isArray(state.lobby.customColors)
        ? state.lobby.customColors.slice(0, 4)
        : ['', '', '', ''],
      lighting: state.lobby.lighting || 'day',
      countdown: normalizeLobbyCountdown(state.lobby.countdown),
    };
  }

  function clearScorecardHold(mode) {
    state.scorecardHoldSeq = (state.scorecardHoldSeq || 0) + 1;
    if (state.scorecardHoldRetryTimer) {
      clearTimeout(state.scorecardHoldRetryTimer);
      state.scorecardHoldRetryTimer = null;
    }
    const holdClient = state.scorecardHoldClient;
    state.scorecardHoldClient = null;
    if (holdClient) {
      try {
        if (mode === 'drop') holdClient.drop();
        else holdClient.leave();
      } catch (_err) {}
    }
  }

  function startScorecardHold(roomHint, retryCount = 0) {
    const NET = window.AntsLobbyNet;
    if (!NET || typeof NET.LobbyClient !== 'function' || state.moderated) return;
    if (!state.gameRunning || state.lobbyClient) return;
    const snap = state.lobby && state.lobby.lastMatchReturn;
    if (!snap || snap.mode !== 'online' || !snap.code || !snap.seatKey) return;
    const targetCode = String(snap.code).trim().toLowerCase();
    const hintCode = typeof roomHint === 'string' ? roomHint.trim().toLowerCase() : '';
    if (hintCode && hintCode !== targetCode) return;
    const keyBytes = typeof NET.bytesOfHex === 'function' ? NET.bytesOfHex(snap.seatKey) : null;
    if (!keyBytes) return;
    const wsUrl = toGameWsUrl(state.settings.serverUrl, snap.wsPath || '/ws');
    if (!wsUrl) return;

    clearScorecardHold('drop');
    const holdSeq = state.scorecardHoldSeq;
    const holdClient = new NET.LobbyClient({
      url: wsUrl,
      code: targetCode,
      name: getActivePlayDisplayName(),
      key: keyBytes,
      join: true,
      kind: 'game',
      keyOnly: true,
      platform: getLocalPlatformByte(),
    });
    state.scorecardHoldClient = holdClient;
    const scheduleRetry = () => {
      if (holdSeq !== state.scorecardHoldSeq || !state.gameRunning || state.lobbyClient || retryCount >= 6) return;
      state.scorecardHoldRetryTimer = setTimeout(() => {
        state.scorecardHoldRetryTimer = null;
        if (holdSeq !== state.scorecardHoldSeq || !state.gameRunning || state.lobbyClient) return;
        startScorecardHold(targetCode, retryCount + 1);
      }, 600);
    };
    holdClient.on('welcome', (w) => {
      if (holdClient !== state.scorecardHoldClient) return;
      if (w && w.rejoin) {
        try { holdClient.drop(); } catch (_err) {}
        state.scorecardHoldClient = null;
        scheduleRetry();
      }
    });
    holdClient.on('room', (room) => {
      if (holdClient !== state.scorecardHoldClient) return;
      if (state.activeMatchMeta && typeof state.activeMatchMeta === 'object') {
        state.activeMatchMeta = {
          ...state.activeMatchMeta,
          pub: room.isPublic === true,
          map: validHubMapFile(room.map || state.activeMatchMeta.map || ''),
        };
      }
      sendHubPresence(true);
      pollHubState();
    });
    holdClient.on('refused', (ev) => {
      if (holdClient !== state.scorecardHoldClient) return;
      state.scorecardHoldClient = null;
      if (ev && ev.reason === NET.REJECT.MatchRunning) {
        scheduleRetry();
      }
    });
    holdClient.on('removed', () => {
      if (holdClient === state.scorecardHoldClient) state.scorecardHoldClient = null;
    });
    holdClient.on('superseded', () => {
      if (holdClient === state.scorecardHoldClient) state.scorecardHoldClient = null;
    });
    holdClient.connect();
  }

  function disconnectLobbyClient(mode) {
    state.lobbyConnectSeq++;
    clearLobbyReturnRetryTimer();
    stopLobbyPassRefreshTimer();
    if (state.planSyncTimer) {
      clearTimeout(state.planSyncTimer);
      state.planSyncTimer = null;
    }
    const client = state.lobbyClient;
    state.lobbyClient = null;
    if (client) {
      try {
        if (mode === 'drop') client.drop();
        else {
          if (typeof clearStartingBridgeForRoom === 'function') {
            clearStartingBridgeForRoom(client.code || state.lobby.roomCode, state.lobby.slotNumber);
          }
          client.leave();
        }
      } catch (_err) {}
    }
    state.lobby.connected = false;
    state.lobby.connecting = false;
    state.lobby.serverRoom = null;
    state.lobby.starting = false;
    state.lobby.pendingVisibility = '';
    state.lobby.pendingPlan = null;
    state.lobby.startAfterPlanSync = false;
  }

  function buildPlanKindsFromSeats() {
    const NET = window.AntsLobbyNet;
    const PLAN = NET ? NET.PLAN : { Open: 0, Easy: 1, Medium: 2, Hard: 3, Nobody: 4 };
    return state.lobby.seats.map((seat) => {
      if (!seat) return PLAN.Open;
      if (seat.role === 'bot-easy') return PLAN.Easy;
      if (seat.role === 'bot-medium') return PLAN.Medium;
      if (seat.role === 'bot-hard') return PLAN.Hard;
      if (seat.role === 'empty') return PLAN.Nobody;
      return PLAN.Open;
    });
  }

  function getTeamsApi() {
    return window.AntsLobbyTeams || null;
  }

  function getActiveSeatIndices() {
    const api = getTeamsApi();
    if (api && typeof api.activeSeatsFromSeats === 'function') {
      return api.activeSeatsFromSeats(state.lobby.seats);
    }
    const out = [];
    for (let i = 0; i < 4; i++) {
      const s = state.lobby.seats[i];
      if (!s || s.role !== 'empty') out.push(i);
    }
    return out;
  }

  function sanitizeRoomTitleSafe(raw) {
    const nl = window.AntsNameLetters;
    if (nl && typeof nl.sanitizeRoomTitle === 'function') return nl.sanitizeRoomTitle(raw || '');
    return String(raw || '').replace(/[\x00-\x1f\x7f<>]/g, '').replace(/\s+/g, ' ').trim().slice(0, 40);
  }

  function maskLobbySeatTeams(activeSeats) {
    const api = getTeamsApi();
    const active = Array.isArray(activeSeats) ? activeSeats : getActiveSeatIndices();
    const masked = api && typeof api.maskSeatTeamsToActive === 'function'
      ? api.maskSeatTeamsToActive(state.lobby.seatTeams, active)
      : 0;
    state.lobby.seatTeams = masked;
    if (active.length < 3) {
      state.lobby.teamsExpanded = false;
    }
    return masked;
  }

  function normalizeLobbyCountdown(raw) {
    const n = Number(raw);
    if (!Number.isFinite(n)) return 10;
    const whole = Math.round(n);
    if (whole < 0) return 0;
    if (whole > 60) return 60;
    return whole;
  }

  function pushLobbyPlan(overrides) {
    const NET = window.AntsLobbyNet;
    const client = state.lobbyClient;
    if (!NET || !client || !client.canAct() || !client.isLeader()) return false;

    const patch = overrides && typeof overrides === 'object' ? overrides : {};
    const mapRaw = patch.map !== undefined ? patch.map : state.lobby.selectedMapName;
    const mapFile = NET.validMapName(mapRaw) ? mapRaw : '';
    const kinds = Array.isArray(patch.kinds) ? patch.kinds.slice(0, 4) : buildPlanKindsFromSeats();
    const room = state.lobby.serverRoom;
    const api = getTeamsApi();
    const active = getActiveSeatIndices();
    const candTeams = patch.seatTeams !== undefined ? patch.seatTeams : state.lobby.seatTeams;
    const seatTeams = api && typeof api.maskSeatTeamsToActive === 'function'
      ? api.maskSeatTeamsToActive(candTeams, active)
      : (NET.validSeatTeams(candTeams) ? candTeams : 0);
    state.lobby.seatTeams = seatTeams;

    const gameMode = patch.mode !== undefined
      ? (patch.mode === 1 ? 1 : 0)
      : ((patch.gameMode !== undefined ? patch.gameMode : state.lobby.gameMode) === '187' ? 1 : 0);
    const fog = patch.fog !== undefined ? Boolean(patch.fog) : Boolean(state.lobby.fog);
    const exploredStart = fog && state.lobby.exploredStart;
    state.lobby.exploredStart = exploredStart;
    state.lobby.fog = fog;
    const title = sanitizeRoomTitleSafe(patch.title !== undefined ? patch.title : state.lobby.roomTitle);
    state.lobby.roomTitle = title;

    const lightingNames = Array.isArray(NET.LIGHTING_NAMES) ? NET.LIGHTING_NAMES : ['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow'];
    let lighting = 0;
    if (typeof patch.lighting === 'number' && patch.lighting >= 0 && patch.lighting < lightingNames.length) {
      lighting = patch.lighting;
    } else {
      const lightStr = String(patch.lighting !== undefined ? patch.lighting : (state.lobby.lighting || 'day')).toLowerCase();
      const lightIdx = lightingNames.indexOf(lightStr);
      lighting = lightIdx >= 0 ? lightIdx : 0;
    }
    const customColors = Array.isArray(patch.customColors)
      ? patch.customColors.slice(0, 4).map((c) => sanitizeCustomColorHex(c))
      : state.lobby.customColors.slice(0, 4).map((c) => sanitizeCustomColorHex(c));
    const rawCountdown = Number(patch.countdown !== undefined ? patch.countdown : state.lobby.countdown);
    const countdown = Number.isFinite(rawCountdown) ? Math.max(0, Math.min(60, Math.round(rawCountdown))) : 10;
    state.lobby.countdown = countdown;

    const desired = {
      map: mapFile,
      kinds: kinds.slice(0, 4),
      seatTeams,
      mode: gameMode,
      fog,
      exploredStart,
      title,
      lighting,
      customColors: customColors.slice(0, 4),
      countdown,
      sentAt: Date.now(),
      needsSend: false,
    };
    state.lobby.pendingPlan = desired;

    const ok = client.setPlan({ map: mapFile, kinds, seatTeams, mode: gameMode, fog, exploredStart, title, lighting, customColors, countdown });
    if (ok) {
      if (state.planSyncTimer) {
        clearTimeout(state.planSyncTimer);
        state.planSyncTimer = null;
      }
      desired.needsSend = false;
      desired.sentAt = Date.now();
    } else {
      desired.needsSend = true;
      if (!state.planSyncTimer) {
        state.planSyncTimer = setTimeout(() => {
          state.planSyncTimer = null;
          const queued = state.lobby.pendingPlan;
          if (!queued) return;
          const retryOk = pushLobbyPlan(queued);
          if (retryOk && state.lobby.startAfterPlanSync) {
            state.lobby.startAfterPlanSync = false;
            launchFromLobby({ skipFfaConfirm: true });
          }
        }, 360);
      }
    }
    return ok;
  }

  function applyServerRoomToState(room) {
    const NET = window.AntsLobbyNet;
    if (!NET || !room) return;
    state.lobby.connected = true;
    state.lobby.connecting = false;
    state.lobby.serverRoom = room;
    state.lobby.youSeat = room.you !== 255 ? room.you : state.lobby.youSeat;
    state.lobby.leaderSeat = room.leader;
    state.lobby.isLeader = room.you !== 255 && room.leader === room.you;
    state.lobby.ready = room.you !== 255 && ((room.ready >> room.you) & 1) === 1;

    const serverVis = room.isPublic ? 'public' : 'invite';
    if (room.isPublic === true) {
      state.lobby.wasEverPublic = true;
    }
    if (!state.lobby.pendingVisibility || state.lobby.pendingVisibility === serverVis) {
      state.lobby.visibility = serverVis;
      state.lobby.pendingVisibility = '';
    }

    const isLeaderNow = state.lobby.isLeader;
    if (!isLeaderNow || room.starting) {
      state.lobby.pendingPlan = null;
      state.lobby.startAfterPlanSync = false;
    }
    const pending = state.lobby.pendingPlan;
    const lightingNames = Array.isArray(NET.LIGHTING_NAMES) ? NET.LIGHTING_NAMES : ['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow'];
    let keepPendingPlan = false;
    if (pending && isLeaderNow && !room.starting) {
      let planMatches = true;
      for (let s = 0; s < 4; s++) {
        const slot = room.slots && room.slots[s];
        const occupiedByHuman = Boolean(slot && (slot.state === NET.SLOT.Client || slot.state === NET.SLOT.Host));
        if (!occupiedByHuman && room.plan[s] !== pending.kinds[s]) {
          planMatches = false;
          break;
        }
      }
      if (planMatches && pending.map && room.map && room.map !== pending.map) planMatches = false;
      const srvTeams = NET.validSeatTeams(room.seatTeams) ? room.seatTeams : 0;
      if (planMatches && srvTeams !== pending.seatTeams) planMatches = false;
      if (planMatches && (room.mode === 1 ? 1 : 0) !== pending.mode) planMatches = false;
      if (planMatches && Boolean(room.exploredStart) !== pending.exploredStart) planMatches = false;
      if (planMatches && Boolean(room.fog) !== Boolean(pending.fog)) planMatches = false;
      if (planMatches && (typeof room.title === 'string' ? room.title : '') !== pending.title) planMatches = false;
      if (planMatches && typeof room.lighting === 'number' && room.lighting !== pending.lighting) planMatches = false;
      if (planMatches && typeof room.countdown === 'number' && typeof pending.countdown === 'number' && room.countdown !== pending.countdown) planMatches = false;
      if (planMatches && Array.isArray(room.customColors) && room.customColors.length === 4 && Array.isArray(pending.customColors)) {
        for (let s = 0; s < 4; s++) {
          if (sanitizeCustomColorHex(room.customColors[s]) !== sanitizeCustomColorHex(pending.customColors[s])) {
            planMatches = false;
            break;
          }
        }
      }
      if (planMatches) {
        state.lobby.pendingPlan = null;
      } else if (!pending.needsSend && (Date.now() - pending.sentAt) > 2500) {
        state.lobby.pendingPlan = null;
      } else {
        keepPendingPlan = true;
      }
    }

    if (keepPendingPlan) {
      if (pending.map) {
        state.lobby.selectedMapName = pending.map;
      } else if (room.map) {
        state.lobby.selectedMapName = room.map;
      }
      state.lobby.gameMode = pending.mode === 1 ? '187' : 'highest-score';
      state.lobby.fog = Boolean(pending.fog);
      state.lobby.exploredStart = Boolean(pending.exploredStart);
      state.lobby.roomTitle = typeof pending.title === 'string' ? pending.title : '';
      if (typeof pending.lighting === 'number' && pending.lighting >= 0 && pending.lighting < lightingNames.length) {
        state.lobby.lighting = lightingNames[pending.lighting];
      }
      if (Array.isArray(pending.customColors) && pending.customColors.length === 4) {
        state.lobby.customColors = pending.customColors.map((c) => sanitizeCustomColorHex(c));
      }
      if (typeof pending.countdown === 'number' && Number.isFinite(pending.countdown)) {
        state.lobby.countdown = Math.max(0, Math.min(60, Math.round(pending.countdown)));
      }
    } else {
      if (room.map) {
        state.lobby.selectedMapName = room.map;
      }
      state.lobby.gameMode = room.mode === 1 ? '187' : 'highest-score';
      state.lobby.fog = Boolean(room.fog);
      state.lobby.exploredStart = Boolean(room.exploredStart);
      state.lobby.roomTitle = typeof room.title === 'string' ? room.title : '';
      if (typeof room.lighting === 'number' && room.lighting >= 0 && room.lighting < lightingNames.length) {
        state.lobby.lighting = lightingNames[room.lighting];
      }
      if (Array.isArray(room.customColors) && room.customColors.length === 4) {
        state.lobby.customColors = room.customColors.map((c) => sanitizeCustomColorHex(c));
      }
      if (typeof room.countdown === 'number' && Number.isFinite(room.countdown)) {
        state.lobby.countdown = Math.max(0, Math.min(60, Math.round(room.countdown)));
      }
    }
    const rawSeatTeams = keepPendingPlan
      ? (NET.validSeatTeams(pending.seatTeams) ? pending.seatTeams : 0)
      : (NET.validSeatTeams(room.seatTeams) ? room.seatTeams : 0);

    const nextSeats = [];
    for (let s = 0; s < 4; s++) {
      const slot = room.slots[s];
      const planKind = keepPendingPlan ? pending.kinds[s] : room.plan[s];
      if (slot && (slot.state === NET.SLOT.Client || slot.state === NET.SLOT.Host)) {
        const isYou = s === room.you;
        nextSeats.push({
          role: isYou ? 'you' : 'human',
          name: slot.name || (isYou ? getActivePlayerName() : SEAT_META[s].name),
          rtt: normalizePingMs(slot.rtt),
          isLeader: s === room.leader,
          ready: ((room.ready >> s) & 1) === 1,
          inGame: ((room.inGame >> s) & 1) === 1,
          mustReady: NET.mustReady(room, s),
        });
      } else if (planKind === NET.PLAN.Easy) {
        nextSeats.push({ role: 'bot-easy' });
      } else if (planKind === NET.PLAN.Medium) {
        nextSeats.push({ role: 'bot-medium' });
      } else if (planKind === NET.PLAN.Hard) {
        nextSeats.push({ role: 'bot-hard' });
      } else if (planKind === NET.PLAN.Nobody) {
        nextSeats.push({ role: 'empty' });
      } else {
        nextSeats.push({ role: 'open' });
      }
    }
    state.lobby.seats = nextSeats;
    const teamsApi = getTeamsApi();
    const activeSeats = getActiveSeatIndices();
    state.lobby.seatTeams = teamsApi && typeof teamsApi.maskSeatTeamsToActive === 'function'
      ? teamsApi.maskSeatTeamsToActive(rawSeatTeams, activeSeats)
      : rawSeatTeams;
    state.lobby.teamsExpanded = teamsApi && typeof teamsApi.syncTeamsExpandedFromServer === 'function'
      ? teamsApi.syncTeamsExpandedFromServer(state.lobby.teamsExpanded, state.lobby.seatTeams, state.lobby.isLeader, activeSeats)
      : Boolean(activeSeats.length >= 3 && (state.lobby.seatTeams !== 0 || (state.lobby.isLeader && state.lobby.teamsExpanded)));
  }

  async function connectLobbyClient({
    code,
    visibility,
    isJoining,
    seatKey = '',
    returningFromMatch = false,
    returnPublic = false,
    allowRetry = false,
    returnRetryCount = 0,
    wsPath = '',
  }) {
    const NET = window.AntsLobbyNet;
    if (!NET || state.moderated) return;

    clearLobbyReturnRetryTimer();
    if (typeof clearScorecardHold === 'function') clearScorecardHold('drop');
    const connectSeq = ++state.lobbyConnectSeq;
    state.lobby.connecting = true;

    const normWs = (v) => {
      const s = typeof v === 'string' ? v.trim() : '';
      return /^\/ws(?:\/[a-z0-9_-]{1,32})?$/.test(s) ? s : '/ws';
    };

    if (!returningFromMatch && !seatKey && !state.lobby.starting && window.AntsTurnstile) {
      const allowed = await window.AntsTurnstile.ensure(platform.isElectron);
      if (connectSeq !== state.lobbyConnectSeq) return;
      if (!allowed) {
        state.lobby.connecting = false;
        showToast('Verification failed. Please try again.', true);
        return;
      }
    }
    let effectiveSeatKey = seatKey;
    let savedReturnWsPath = '';
    if (!effectiveSeatKey && code && typeof platform.takeLobbyReturnKey === 'function') {
      try {
        let saved = platform.takeLobbyReturnKey(code);
        if (saved && typeof saved.then === 'function') {
          saved = await saved;
          if (connectSeq !== state.lobbyConnectSeq) return;
        }
        if (saved && saved.ok && typeof saved.seatKey === 'string' && saved.seatKey) {
          effectiveSeatKey = saved.seatKey;
          if (typeof saved.wsPath === 'string' && /^\/ws(?:\/[a-z0-9_-]{1,32})?$/.test(saved.wsPath.trim())) {
            savedReturnWsPath = saved.wsPath.trim();
          }
        }
      } catch (_err) {}
    }

    let resolvedWsPath = '';
    if (typeof wsPath === 'string' && /^\/ws(?:\/[a-z0-9_-]{1,32})?$/.test(wsPath.trim())) {
      resolvedWsPath = wsPath.trim();
    } else if (savedReturnWsPath) {
      resolvedWsPath = savedReturnWsPath;
    } else if (isJoining && code && state.hub && Array.isArray(state.hub.lobbies)) {
      const listed = state.hub.lobbies.find((r) => r && typeof r.code === 'string' && r.code.toLowerCase() === String(code).toLowerCase());
      if (listed && typeof listed.ws_path === 'string') {
        resolvedWsPath = normWs(listed.ws_path);
      }
    } else if (!isJoining && !returningFromMatch && typeof platform.assignShard === 'function') {
      try {
        const assigned = await Promise.race([
          platform.assignShard(),
          new Promise((resolve) => setTimeout(() => resolve({ ok: true, wsPath: '/ws', singleShard: true }), 2000)),
        ]);
        if (connectSeq !== state.lobbyConnectSeq) return;
        if (assigned && assigned.noReadyShard) {
          state.lobby.connecting = false;
          showToast(assigned.error || 'All game servers are currently draining. Please try again shortly.', true);
          return;
        }
        resolvedWsPath = normWs(assigned && assigned.wsPath);
      } catch (_err) {
        resolvedWsPath = '/ws';
      }
    }
    state.lobby.wsPath = normWs(resolvedWsPath || state.lobby.wsPath);
    const wsUrl = toGameWsUrl(state.settings.serverUrl, state.lobby.wsPath);
    if (!wsUrl) {
      state.lobby.connecting = false;
      return;
    }
    if (!state.initialAuthResolved && state.initialAuthProbePromise) {
      let authWaitTimer = null;
      await Promise.race([
        state.initialAuthProbePromise,
        new Promise((resolve) => { authWaitTimer = setTimeout(resolve, 1500); }),
      ]);
      if (authWaitTimer) clearTimeout(authWaitTimer);
      if (connectSeq !== state.lobbyConnectSeq) return;
    }
    if (isKnownSignedIn()) {
      const stale = !state.playIdentity || !state.playIdentity.pass || Date.now() - state.playIdentity.fetchedAt > 45000;
      if (stale) {
        let passWaitTimer = null;
        await Promise.race([
          refreshPlayIdentity({ renameLobby: false }),
          new Promise((resolve) => { passWaitTimer = setTimeout(resolve, 1500); }),
        ]);
        if (passWaitTimer) clearTimeout(passWaitTimer);
      }
      if (connectSeq !== state.lobbyConnectSeq) return;
    }

    const playName = getActivePlayDisplayName();
    const playPass = isKnownSignedIn() && state.playIdentity && state.playIdentity.pass ? state.playIdentity.pass : '';
    const keyHex = typeof effectiveSeatKey === 'string' ? effectiveSeatKey.trim().toLowerCase() : '';
    const keyBytes =
      /^[0-9a-f]{32}$/.test(keyHex) && !/^0{32}$/.test(keyHex) && typeof NET.bytesOfHex === 'function'
        ? NET.bytesOfHex(keyHex)
        : null;
    const client = new NET.LobbyClient({
      url: wsUrl,
      code,
      map: state.lobby.selectedMapName,
      title: state.lobby.roomTitle,
      name: playName,
      pass: playPass,
      key: keyBytes,
      // Do not let NoSuchRoom discard a return key and create a new room.
      keyOnly: Boolean(returningFromMatch && keyBytes),
      join: Boolean(isJoining),
      platform: getLocalPlatformByte(),
    });
    state.lobbyClient = client;
    startLobbyPassRefreshTimer();
    state.lobby.connecting = true;
    state.lobby.pendingVisibility = isJoining ? '' : visibility;
    const connectUnlockTimer = setTimeout(() => {
      if (client === state.lobbyClient && state.lobby.connecting) {
        state.lobby.connecting = false;
        if (state.activeView === 'lobby') updateLaunchSummary();
      }
    }, 3500);

    let createdOnServer = false;
    let initialSyncSent = false;
    let serverConfirmedPublic = false;
    let lastPublicSyncAt = 0;

    const wantReturnPublic = Boolean(returningFromMatch && (visibility === 'public' || returnPublic));

    const syncNewRoomIfLeader = (room) => {
      if (room && room.isPublic === true) {
        serverConfirmedPublic = true;
      }
      if ((isJoining && !wantReturnPublic) || !client.canAct() || !client.isLeader()) return;
      if (!initialSyncSent && createdOnServer) {
        initialSyncSent = true;
        client.setPublic(visibility === 'public' || wantReturnPublic);
        pushLobbyPlan();
        setTimeout(() => pollHubState(), 250);
        return;
      }
      // Recover public visibility only before the server has confirmed isPublic === true
      // (e.g. reclaiming an unexpired numbered slot or returning from an aborted/finished public match),
      // so we never fight the server's 30-minute AFK public idle unlist (HostLobby::watch_idle).
      const api = getTeamsApi();
      const desiredVis = wantReturnPublic ? 'public' : state.lobby.visibility;
      const needPublic = api && typeof api.shouldForcePublicSync === 'function'
        ? api.shouldForcePublicSync({
            isJoining: isJoining && !wantReturnPublic,
            canAct: client.canAct(),
            isLeader: client.isLeader(),
            desiredVisibility: desiredVis,
            pendingVisibility: state.lobby.pendingVisibility,
            serverRoom: room,
            serverConfirmedPublic,
          })
        : Boolean(
            !serverConfirmedPublic &&
            desiredVis === 'public' &&
            room &&
            !room.isPublic &&
            state.lobby.pendingVisibility !== 'invite'
          );
      if (needPublic && Date.now() - lastPublicSyncAt > 1200) {
        lastPublicSyncAt = Date.now();
        initialSyncSent = true;
        state.lobby.pendingVisibility = 'public';
        client.setPublic(true);
        setTimeout(() => pollHubState(), 250);
      }
    };

    client.on('welcome', (info) => {
      if (client !== state.lobbyClient) return;
      clearTimeout(connectUnlockTimer);
      if (returningFromMatch && keyBytes) {
        client.keyOnly = false;
        clearWebReturn(code, keyHex);
      }
      createdOnServer = Boolean(info && info.created);
      state.lobby.connected = true;
      state.lobby.connecting = false;
      if (info && typeof info.seat === 'number' && info.seat >= 0) {
        state.lobby.youSeat = info.seat;
      }
      if (
        state.rejoinMatchOffer &&
        state.rejoinMatchOffer.room &&
        String(state.rejoinMatchOffer.room).toLowerCase() === String(code).toLowerCase()
      ) {
        state.rejoinMatchOffer = null;
        renderRejoinMatchBar();
      }
      if (client.isLeader() && createdOnServer) {
        syncNewRoomIfLeader(client.room);
      }
      if (state.activeView === 'lobby') {
        $('roomChatSub').textContent = `Room ${code} \u00b7 Live`;
        updateLaunchSummary();
      }
      appendRoomChatLine(
        'System',
        createdOnServer
          ? `Lobby ${code} is live. Waiting for players or configure bots, then click START GAME.`
          : `Joined lobby ${code}.`,
        'sys'
      );
      pollHubState();
      sendHubPresence(true);
      if (isJoining) sendRoomColorsSync(code);
      else if (state.lobby.customColors.some(Boolean)) broadcastRoomColors();
      else sendRoomColorsSync(code);
    });

    client.on('room', (room) => {
      if (client !== state.lobbyClient) return;
      const prevSeatRtts = Array.isArray(state.lobby.seats)
        ? state.lobby.seats.map((s) => (s && (s.role === 'you' || s.role === 'human') ? `${s.role}:${s.name || ''}:${normalizePingMs(s.rtt)}` : ''))
        : [];
      if (!initialSyncSent && createdOnServer) {
        syncNewRoomIfLeader(room);
        applyServerRoomToState(room);
      } else {
        applyServerRoomToState(room);
        syncNewRoomIfLeader(room);
      }
      const nextSeatRtts = Array.isArray(state.lobby.seats)
        ? state.lobby.seats.map((s) => (s && (s.role === 'you' || s.role === 'human') ? `${s.role}:${s.name || ''}:${normalizePingMs(s.rtt)}` : ''))
        : [];
      const seatRttChanged =
        prevSeatRtts.length !== nextSeatRtts.length ||
        nextSeatRtts.some((sig, i) => sig !== prevSeatRtts[i]);
      if (state.activeView === 'lobby') {
        renderLobbyView();
      } else {
        syncActiveRoomBar();
      }
      if (seatRttChanged) {
        renderSidebarPlayers();
      }
      sendHubPresence();
    });

    client.on('joined', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      const color = SEAT_META[ev.seat] ? SEAT_META[ev.seat].name : `Seat ${ev.seat + 1}`;
      const whoName = ev.name || 'Player';
      appendRoomChatLine('System', `${whoName} joined ${color}.`, 'sys');
      showToast(`${whoName} joined your room (${color})`);
      if (chatPlusCtrl && typeof chatPlusCtrl.playJoinChime === 'function') {
        chatPlusCtrl.playJoinChime();
      }
      if (chatPlusCtrl && typeof chatPlusCtrl.notifyAttention === 'function') {
        chatPlusCtrl.notifyAttention('join', `${whoName} joined your lobby`);
      }
      pollHubState();
    });

    client.on('left', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      appendRoomChatLine('System', `${ev.name || 'Player'} left the lobby.`, 'sys');
      if (chatPlusCtrl && typeof chatPlusCtrl.playLeaveChime === 'function') {
        chatPlusCtrl.playLeaveChime();
      }
      pollHubState();
    });

    client.on('host', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      appendRoomChatLine('System', ev.you ? 'You are now the lobby leader.' : `${ev.name || 'Player'} is now the lobby leader.`, 'sys');
      // A public lobby stays public when leadership transfers to another player — never rotate a public room to private.
      const keepPublicRoom = Boolean(
        (state.lobby.serverRoom && state.lobby.serverRoom.isPublic === true) ||
        (!serverConfirmedPublic && wantReturnPublic && state.lobby.pendingVisibility !== 'invite')
      );
      if (ev.you && state.lobby.isLeader && keepPublicRoom) {
        state.lobby.visibility = 'public';
        state.lobby.wasEverPublic = true;
        if (client.canAct() && state.lobby.pendingVisibility !== 'public' && (!state.lobby.serverRoom || !state.lobby.serverRoom.isPublic)) {
          state.lobby.pendingVisibility = 'public';
          client.setPublic(true);
        }
        if (state.activeView === 'lobby') renderLobbyView();
        return;
      }
      // When taking over solo leadership of a never-public private room that uses a numbered public-style code,
      // rotate immediately to a random private code (p<N>-<rand>).
      if (ev.you && state.lobby.isLeader && !state.lobby.wasEverPublic && state.lobby.visibility === 'invite' && typeof roomCodeForSlotSafe === 'function') {
        const curCode = state.lobby.roomCode || '';
        const hasOtherHuman = Array.isArray(state.lobby.seats) && state.lobby.seats.some((s) => s && s.role === 'human');
        const isRandomPrivateCode = /^p[1-9][0-9]{0,5}-[a-z0-9]{8,}$/i.test(curCode);
        if (!hasOtherHuman && !isRandomPrivateCode) {
          const parsedSlot = typeof parseRoomSlotSafe === 'function' ? parseRoomSlotSafe(curCode) : 0;
          const slot = state.lobby.slotNumber || parsedSlot || 1;
          const freshCode = roomCodeForSlotSafe(slot, true);
          disconnectLobbyClient('leave');
          sendRoomColorsSync('');
          state.lobby.slotNumber = slot;
          state.lobby.visibility = 'invite';
          state.lobby.wasEverPublic = false;
          state.lobby.roomCode = freshCode;
          connectLobbyClient({ code: freshCode, visibility: 'invite', isJoining: false });
          if (state.activeView === 'lobby') renderLobbyView();
          showToast(`Private room code rotated (${freshCode}).`);
        }
      }
    });

    client.on('chat', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      const r = state.lobby.serverRoom;
      const author = (r && r.slots && r.slots[ev.sender] && r.slots[ev.sender].name) || (SEAT_META[ev.sender] && SEAT_META[ev.sender].name) || 'Player';
      const isSelf = ev.sender === state.lobby.youSeat;
      const isFromLeader = Boolean(r && Number.isInteger(r.leader) && ev.sender === r.leader);
      const teamsApi = getTeamsApi();
      const nudgeNotice = isFromLeader && teamsApi && typeof teamsApi.parseReadyNudge === 'function'
        ? teamsApi.parseReadyNudge(ev.text)
        : null;
      if (nudgeNotice) {
        appendRoomChatLine('System', nudgeNotice, 'sys');
        handleReadyNudgeChat(author, ev.text, isSelf, nudgeNotice, isFromLeader);
        return;
      }
      const kind = isSelf ? 'gold' : 'blue';
      appendRoomChatLine(author, ev.text, kind);
      if (!isSelf && chatPlusCtrl && typeof chatPlusCtrl.playLobbyChatChime === 'function') {
        chatPlusCtrl.playLobbyChatChime({ isSelf: false });
      }
      if (!isSelf && chatPlusCtrl && typeof chatPlusCtrl.notifyAttention === 'function') {
        chatPlusCtrl.notifyAttention('lobby_chat', `Room Chat · ${author}`);
      }
    });

    client.on('notice', (ev) => {
      if (client !== state.lobbyClient || !ev || !ev.text) return;
      appendRoomChatLine('Room', ev.text, 'sys');
    });

    client.on('starting', async () => {
      if (client !== state.lobbyClient || state.lobby.starting) return;
      state.lobby.starting = true;
      chatPlusCtrl?.playStartChime?.();
      const fromExternal = Boolean(state.lobby.fromExternal);
      state.lobby.fromExternal = false;
      const seat = client.seat;
      const seatKey = client.keyBytes ? NET.hexOf(client.keyBytes) : '';
      const rejoinEntry = client.rejoinEntry();
      const roomCode = client.code || state.lobby.roomCode;
      const serverRoomSnapshot = state.lobby.serverRoom;
      const launchMap = (serverRoomSnapshot && serverRoomSnapshot.map) || state.lobby.selectedMapName;
      const launchSlot = state.lobby.slotNumber;
      const launchPub = Boolean(serverRoomSnapshot && serverRoomSnapshot.isPublic === true);
      const teamsApi = getTeamsApi();
      const roomInfo =
        teamsApi && typeof teamsApi.analyzeServerRoomPresence === 'function'
          ? teamsApi.analyzeServerRoomPresence(serverRoomSnapshot)
          : null;
      const launchN =
        roomInfo && Number.isInteger(roomInfo.occupiedSeats) && roomInfo.occupiedSeats >= 0 && roomInfo.occupiedSeats <= 4
          ? roomInfo.occupiedSeats
          : null;
      const launchLighting = state.lobby.lighting;
      const launchTeamColors = state.lobby.customColors.slice();

      // Save lobby snapshot so post-match "Back to Lobby" returns cleanly to this room with our seat key.
      state.lobby.lastMatchReturn = captureLobbyReturnSnapshot('online', roomCode, seatKey);
      // Snapshot active match metadata before mutating so an alreadyRunning rejection never corrupts it.
      const wasRunningBeforeLaunch = state.gameRunning;
      const prevLaunchKind = state.gameLaunchKind;
      const prevActiveMatchMeta = state.activeMatchMeta;
      // Preserve match launch metadata across disconnectLobbyClient('drop') so onGameStatus('running')
      // continues reporting accurate public/private match presence.
      const safeLaunchMap = validHubMapFile(launchMap);
      const nextMatchMeta = {
        pub: launchPub,
        solo: false,
        map: safeLaunchMap,
        slot: Number.isInteger(launchSlot) && launchSlot > 0 ? launchSlot : 0,
        n: launchN,
      };
      if (!wasRunningBeforeLaunch) {
        state.activeMatchMeta = nextMatchMeta;
        state.gameLaunchKind = 'online';
      }

      // Quiet disconnect so ants_server holds the reserved seat for our key.
      if (typeof primeStartingBridgeFromRoom === 'function') {
        primeStartingBridgeFromRoom(serverRoomSnapshot, roomCode, launchSlot, launchPub);
      }
      closeColorPopover();
      closeMapPickerModal();
      disconnectLobbyClient('drop');
      syncActiveRoomBar();
      if (typeof notifyWebTabGuardSessionChanged === 'function') notifyWebTabGuardSessionChanged();

      appendRoomChatLine('System', `Match starting on ${formatMapLabel(launchMap)}...`, 'sys');
      if (!wasRunningBeforeLaunch) {
        if (launchPub) {
          sendCustomPresence({
            at: 'play',
            pub: true,
            map: safeLaunchMap,
            slot: nextMatchMeta.slot,
            ...(launchN !== null ? { n: launchN } : {}),
          }, true);
        } else {
          sendCustomPresence({ at: 'play', pub: false }, true);
        }
      }

      if (!platform.isElectron && roomCode) {
        try {
          if (window.sessionStorage) {
            let h = 0x811c9dc5;
            for (let i = 0; i < roomCode.length; i++) {
              h ^= roomCode.charCodeAt(i) & 0xff;
              h = (h + ((h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24))) >>> 0;
            }
            const note = {
              v: 1,
              named: state.wsAuthenticated ? 1 : 0,
              r: ('00000000' + h.toString(16)).slice(-8),
              pub: launchPub,
            };
            if (launchPub) {
              if (safeLaunchMap) note.map = safeLaunchMap;
              if (roomInfo && roomInfo.totalSeats >= 1 && roomInfo.totalSeats <= 4 && launchN !== null && launchN <= roomInfo.totalSeats) {
                note.n = launchN;
                note.of = roomInfo.totalSeats;
              }
            }
            window.sessionStorage.setItem('ants.here', JSON.stringify(note));
          }
        } catch (_err) {}
      }

      if (
        seatKey &&
        roomCode &&
        Number.isInteger(seat) &&
        seat >= 0 &&
        seat <= 3 &&
        (state.wsAuthenticated || state.discordUser || state.initialAuthSignedIn) &&
        typeof platform.saveActiveMatch === 'function'
      ) {
        const activeMatchPayload = {
          room: roomCode,
          seat,
          seatKey,
          server: toGameWsUrl(state.settings.serverUrl, state.lobby.wsPath),
          map: safeLaunchMap,
        };
        const savePromise = platform.saveActiveMatch(activeMatchPayload).catch(() => {});
        if (!platform.isElectron) {
          await Promise.race([savePromise, new Promise((resolve) => setTimeout(resolve, 350))]);
        }
      }

      let res = null;
      const launchWsPath = normWs(state.lobby.wsPath);
      const launchBaseUrl = platform.normalizeServerUrl(state.settings.serverUrl);
      const launchJoinUrl = launchWsPath !== '/ws' ? `${launchBaseUrl}${launchWsPath}` : launchBaseUrl;
      try {
        res = await platform.launchGame({
          ...buildCommonDisplayLaunchOpts(),
          joinUrl: launchJoinUrl,
          wsPath: launchWsPath,
          room: roomCode,
          seat,
          seatKey,
          rejoinEntry,
          prefetchMap: launchMap,
          gameMode: state.lobby.gameMode,
          lighting: launchLighting,
          teamColors: launchTeamColors,
          name: getActivePlayDisplayName(),
          launchSync: true,
          fromDeepLink: fromExternal,
          userInitiated: !fromExternal,
        });
      } catch (err) {
        res = { ok: false, error: err && err.message ? err.message : 'Failed to launch game.' };
      }
      if (!res || !res.ok) {
        state.lobby.starting = false;
        if (wasRunningBeforeLaunch || (res && res.alreadyRunning)) {
          state.gameLaunchKind = prevLaunchKind;
          state.activeMatchMeta = prevActiveMatchMeta;
        } else {
          state.gameRunning = false;
          state.gameLaunchKind = '';
          state.activeMatchMeta = null;
        }
        if (!platform.isElectron) {
          try { if (window.sessionStorage) window.sessionStorage.removeItem('ants.here'); } catch (_err) {}
        }
        sendHubPresence(true);
        updateProfileHeader();
        updateLaunchSummary();
        syncActiveRoomBar();
        showToast((res && res.error) || 'Failed to launch game.', true);
      } else {
        showToast('Match launched!');
      }
      pollHubState();
    });

    client.on('superseded', () => {
      if (client !== state.lobbyClient) return;
      if (returningFromMatch) clearWebReturn(code, keyHex);
      closeColorPopover();
      closeMapPickerModal();
      disconnectLobbyClient('drop');
      sendRoomColorsSync('');
      if (state.lobby.titleDebounceTimer) {
        clearTimeout(state.lobby.titleDebounceTimer);
        state.lobby.titleDebounceTimer = null;
      }
      state.lobby.roomCode = '';
      state.lobby.roomTitle = '';
      state.lobby.slotNumber = null;
      state.lobby.joinMode = false;
      state.lobby.wasEverPublic = false;
      state.lobby.fromExternal = false;
      state.lobby.customColors = ['', '', '', ''];
      showToast('This lobby seat was taken over by another window.', true);
      if (state.activeView === 'lobby') {
        setActiveView('hub');
      } else {
        syncActiveRoomBar();
        updateChatDockVisibility();
        updateProfileHeader();
        updateMobileTabLabels();
      }
      renderSidebarPlayers();
      sendHubPresence(true);
      pollHubState();
    });

    client.on('gone', () => {
      if (client !== state.lobbyClient) return;
      serverConfirmedPublic = false;
      initialSyncSent = false;
      state.lobby.connected = false;
      state.lobby.connecting = true;
      state.lobby.serverRoom = null;
      state.lobby.starting = false;
      state.lobby.ready = false;
      if (state.activeView === 'lobby') {
        $('roomChatSub').textContent = `Room ${code} \u00b7 Reconnecting...`;
        updateLaunchSummary();
      }
      sendHubPresence(true);
    });

    client.on('removed', () => {
      if (client !== state.lobbyClient) return;
      if (returningFromMatch) clearWebReturn(code, keyHex);
      closeColorPopover();
      closeMapPickerModal();
      disconnectLobbyClient('drop');
      sendRoomColorsSync('');
      state.lobby.roomCode = '';
      state.lobby.slotNumber = null;
      state.lobby.customColors = ['', '', '', ''];
      setActiveView('hub');
      // Keep the reason visible even if a hub status toast arrives immediately.
      $('lobbyKickNotice')?.remove();
      const notice = el('div', 'toast error lobby-kick-notice', 'You were kicked from the lobby by the host.');
      notice.id = 'lobbyKickNotice';
      notice.setAttribute('role', 'alert');
      notice.addEventListener('click', () => notice.remove());
      document.body.appendChild(notice);
      setTimeout(() => notice.remove(), 7000);
      sendHubPresence(true);
      pollHubState();
    });

    client.on('refused', (ev) => {
      if (client !== state.lobbyClient) return;
      const reason = ev && typeof ev.reason === 'number' ? ev.reason : 0;
      disconnectLobbyClient('drop');

      if (returningFromMatch && (reason === NET.REJECT.MatchRunning || (keyBytes && reason === NET.REJECT.NoSuchRoom))) {
        if (allowRetry && returnRetryCount < 6) {
          const nextAttempt = returnRetryCount + 1;
          state.lobby.connecting = true;
          state.lobby.returnRetryTimer = setTimeout(() => {
            state.lobby.returnRetryTimer = null;
            if (state.activeView !== 'lobby' || state.lobbyClient || state.gameRunning) return;
            connectLobbyClient({
              code,
              visibility,
              isJoining: Boolean(isJoining),
              seatKey: effectiveSeatKey,
              returnPublic,
              wsPath: resolvedWsPath,
              returningFromMatch: true,
              allowRetry: true,
              returnRetryCount: nextAttempt,
            });
          }, 900);
          if (state.activeView === 'lobby') {
            $('roomChatSub').textContent = `Room ${code} \u00b7 Reconnecting...`;
            renderLobbyView();
          }
        } else {
          state.lobby.connecting = false;
          state.lobby.roomCode = '';
          state.lobby.slotNumber = null;
          clearWebReturn(code, keyHex);
          showToast(`Could not return to room "${code}".`, true);
          setActiveView('hub');
        }
        sendHubPresence(true);
        return;
      }

      if (isJoining && reason === NET.REJECT.MatchRunning) {
        const fromExternal = Boolean(state.lobby.fromExternal);
        state.lobby.fromExternal = false;
        if (fromExternal && !platform.isElectron) {
          const ok = typeof window.confirm === 'function'
            ? window.confirm(`Match in "${code}" is already running. Launch the game to join/rejoin?`)
            : false;
          if (!ok) {
            state.lobby.roomCode = '';
            state.lobby.slotNumber = null;
            setActiveView('hub');
            sendHubPresence(true);
            return;
          }
        }
        showToast(`Match in ${code} is already running — launching game to join/rejoin...`);
        const wasRunningBeforeRejoin = state.gameRunning;
        const prevRejoinLaunchKind = state.gameLaunchKind;
        const prevRejoinMatchMeta = state.activeMatchMeta;
        if (!wasRunningBeforeRejoin) {
          state.activeMatchMeta = {
            pub: false,
            solo: false,
            map: validHubMapFile(state.lobby.selectedMapName || ''),
            slot: state.lobby.slotNumber || 0,
            n: null,
          };
          state.gameLaunchKind = 'online';
        }
        state.lobby.roomCode = '';
        state.lobby.slotNumber = null;
        setActiveView('hub');
        sendHubPresence(true);
        Promise.resolve(platform.launchGame({
          ...buildCommonDisplayLaunchOpts(),
          joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
          room: code,
          ...(state.lobby.selectedMapName ? { prefetchMap: state.lobby.selectedMapName } : {}),
          lighting: state.lobby.lighting,
          teamColors: state.lobby.customColors.slice(),
          name: getActivePlayDisplayName(),
          launchSync: true,
          fromDeepLink: fromExternal,
          userInitiated: !fromExternal,
        })).then((res) => {
          if (!res || !res.ok) {
            if (wasRunningBeforeRejoin || (res && res.alreadyRunning)) {
              state.gameLaunchKind = prevRejoinLaunchKind;
              state.activeMatchMeta = prevRejoinMatchMeta;
            } else {
              state.gameRunning = false;
              state.gameLaunchKind = '';
              state.activeMatchMeta = null;
            }
            sendHubPresence(true);
            showToast((res && res.error) || 'Failed to launch game.', true);
          }
        }).catch(() => {
          if (wasRunningBeforeRejoin) {
            state.gameLaunchKind = prevRejoinLaunchKind;
            state.activeMatchMeta = prevRejoinMatchMeta;
          } else {
            state.gameRunning = false;
            state.gameLaunchKind = '';
            state.activeMatchMeta = null;
          }
          sendHubPresence(true);
        });
        return;
      }

      if (returningFromMatch) clearWebReturn(code, keyHex);
      const reasonMessages = {
        [NET.REJECT.Full]: `Room "${code}" is full.`,
        [NET.REJECT.NoSuchRoom]: `Room "${code}" was not found.`,
        [NET.REJECT.VersionMismatch]: 'Update required: your client version does not match the server. Click Check for Updates in Settings.',
        [NET.REJECT.BadRequest]: 'Room request was rejected by the server.',
        [NET.REJECT.MatchRunning]: `Match in "${code}" is already in progress.`,
      };
      const isVersionMismatch = reason === NET.REJECT.VersionMismatch;
      if (isVersionMismatch) {
        state.protocolRejectedMismatch = true;
        if (typeof syncProtocolMismatchGuard === 'function') syncProtocolMismatchGuard();
      }
      const errMsg = reasonMessages[reason] || (ev && ev.error) || `Could not connect to room ${code}.`;
      showToast(errMsg, true);
      if (isJoining || isVersionMismatch) {
        state.lobby.roomCode = '';
        state.lobby.slotNumber = null;
        setActiveView('hub');
      } else {
        renderLobbyView();
      }
      sendHubPresence(true);
      if (isVersionMismatch) {
        if (typeof focusProtocolMismatchBanner === 'function') focusProtocolMismatchBanner();
        if (typeof triggerUpdateCheck === 'function') {
          triggerUpdateCheck({ openSettings: false }).catch(() => {});
        } else if (platform && typeof platform.checkForUpdates === 'function') {
          Promise.resolve(platform.checkForUpdates())
            .then((res) => { if (res && typeof applyUpdaterStatus === 'function') applyUpdaterStatus(res); })
            .catch(() => {});
        }
      }
    });

    client.on('status', (st) => {
      if (client !== state.lobbyClient) return;
      if (st === 'offline') {
        clearTimeout(connectUnlockTimer);
        state.lobby.connected = false;
        state.lobby.connecting = false;
        state.lobby.serverRoom = null;
        if (state.activeView === 'lobby') {
          renderLobbyView();
          $('roomChatSub').textContent = `Room ${code} \u00b7 Offline (Local launch ready)`;
        }
        sendHubPresence(true);
      } else if (st === 'online') {
        clearTimeout(connectUnlockTimer);
        state.lobby.connecting = false;
        if (state.activeView === 'lobby') {
          renderLobbyView();
          $('roomChatSub').textContent = `Room ${code} \u00b7 Live`;
        }
      } else if (st === 'closed' || st === 'refused' || st === 'removed' || st === 'superseded') {
        clearTimeout(connectUnlockTimer);
        state.lobby.connected = false;
        state.lobby.connecting = false;
        state.lobby.serverRoom = null;
        state.lobby.starting = false;
        if (state.activeView === 'lobby') renderLobbyView();
        sendHubPresence(true);
      }
    });

    client.connect();
  }

  const challengeTitle = 'Rated Bot Challenge';

  function challengeMaps() {
    return ['TREASURE.LVL', 'ISLANDS.LVL'].filter(file =>
      state.maps.some(m => m && m.online !== false && (m.file || m.name) === file));
  }

  function challengeReady() {
    const l = state.lobby;
    return state.wsAuthenticated && l.connected && challengeMaps().includes(l.selectedMapName) &&
      getTeamsApi().challengeFormat(l.seats, l.seatTeams) &&
      !l.seats.some(s => s.role === 'open' || (s.role === 'human' && /\(Guest\)$/.test(s.name)));
  }

  function configureChallenge(event) {
    const l = state.lobby;
    if (l.roomTitle !== challengeTitle || !l.connected || !l.isLeader || l.starting) return;
    const target = event?.target?.closest?.('button[data-format], button[data-map]') || event?.target;
    const { format, map } = target?.dataset || {};
    if (format) {
      const plan = getTeamsApi().challengePlan(format, l.seats);
      if (!plan) return showToast('Your teammate must leave before switching to solo play.', true);
      Object.assign(l, plan);
      l.teamsExpanded = l.seatTeams !== 0;
    } else if (challengeMaps().includes(map)) {
      l.selectedMapName = map;
    } else return;
    pushLobbyPlan();
    renderLobbyView();
    sendHubPresence();
  }

  function challengeStatusText(l, fmt, ready) {
    if (ready) return fmt === '1v2' ? 'Opponent Elo 1350' : 'Opponent Elo 1200';
    if (!l.connected) return 'Connect online to play a rated challenge';
    if (!state.wsAuthenticated) return 'Sign in to play a rated challenge';
    if (!challengeMaps().includes(l.selectedMapName)) return 'Select TREASURE or ISLANDS';
    if (l.seats.some(s => s.role === 'human' && /\(Guest\)$/.test(s.name))) return 'All human seats must be signed in';
    if (fmt === '2v2' && l.seats.some(s => s.role === 'open')) return 'Invite a signed-in teammate or set seat to Hard Bot';
    return 'Pair humans (or 1 + Hard bot) vs Hard bots (1v1, 2v2, or 1v2)';
  }

  function renderChallenge() {
    const l = state.lobby;
    const rated = l.roomTitle === challengeTitle;
    const isLeader = !l.connected || l.isLeader;
    const ready = rated && challengeReady();
    const fmt = getTeamsApi().challengeFormat(l.seats, l.seatTeams);
    const hintText = challengeStatusText(l, fmt, ready);
    const bar = $('challengeRoomBar');
    const toggleBtn = $('btnToggleRatedChallenge');
    const toggleSub = $('challengeToggleSub');
    const controls = $('challengeOptions');
    $('ratedBadge')?.classList.toggle('hidden', !ready);
    if (bar) {
      bar.classList.toggle('hidden', !rated && !isLeader);
      bar.classList.toggle('is-rated', rated);
    }
    if (toggleBtn) {
      toggleBtn.setAttribute('aria-checked', String(rated));
      toggleBtn.disabled = !isLeader || Boolean(l.starting);
    }
    if (toggleSub) {
      const fmtLabel = fmt === '2v2'
        ? (l.seats.filter(s => s.role === 'bot-hard').length === 3 ? '2v2 (Bot Ally)' : '2v2 Co-op')
        : fmt;
      toggleSub.textContent = rated
        ? (isLeader
          ? (ready ? `On \u00b7 ${fmtLabel} \u00b7 Any custom seats & colors allowed` : `On \u00b7 ${hintText}`)
          : `Active \u00b7 ${hintText}`)
        : 'Off \u00b7 Enable for rated Hard CommanderBot standings';
    }
    if (!controls) return;
    controls.classList.toggle('hidden', !rated || !isLeader);
    if (!rated || !isLeader) return;
    controls.querySelectorAll('button').forEach(btn => {
      const { format, map } = btn.dataset;
      btn.disabled = !l.connected || l.starting || Boolean(map && !challengeMaps().includes(map));
      btn.setAttribute('aria-pressed', String(map ? map === l.selectedMapName : format === fmt));
    });
    const hint = $('challengeHint');
    if (hint) {
      hint.classList.toggle('is-ready', Boolean(ready));
      hint.textContent = hintText;
    }
  }

  async function toggleRatedChallenge(nextRated) {
    const l = state.lobby;
    const isLeader = !l.connected || l.isLeader;
    if (!isLeader || l.starting) return false;
    const enable = typeof nextRated === 'boolean' ? nextRated : l.roomTitle !== challengeTitle;
    if (!enable) {
      if (l.roomTitle !== challengeTitle) return true;
      const prev = l.previousRoomTitle && l.previousRoomTitle !== challengeTitle ? l.previousRoomTitle : '';
      l.roomTitle = prev;
      l.previousRoomTitle = '';
      pushLobbyPlan({ title: l.roomTitle });
      renderLobbyView();
      sendHubPresence();
      if (typeof syncActiveRoomBar === 'function') syncActiveRoomBar();
      return true;
    }
    if (!state.wsAuthenticated) {
      const signedIn = typeof handleDiscordLogin === 'function' ? await handleDiscordLogin() : false;
      if (!signedIn) return false;
    }
    const identity = await refreshPlayIdentity();
    if (!identity.pass || Date.now() - identity.fetchedAt > 90000) {
      showToast('A verified game name is required. Check your profile and connection.', true);
      return false;
    }
    const maps = challengeMaps();
    if (!maps.length) {
      showToast('Waiting for challenge maps. Try again shortly.', true);
      return false;
    }
    const extraHumans = l.seats.filter(s => s.role === 'human').length;
    if (extraHumans > 1) {
      showToast('Rated Bot Challenge supports 1 or 2 human players (1v1, 1v2, or 2v2 Co-op).', true);
      return false;
    }
    const teamsApi = getTeamsApi();
    if (!teamsApi.challengeFormat(l.seats, l.seatTeams)) {
      const plan = teamsApi.challengePlan(extraHumans === 1 ? '2v2' : '1v1', l.seats);
      if (!plan) {
        showToast('Could not configure rated teams for the current seats.', true);
        return false;
      }
      Object.assign(l, plan);
      l.teamsExpanded = l.seatTeams !== 0;
    }
    if (l.roomTitle && l.roomTitle !== challengeTitle) l.previousRoomTitle = l.roomTitle;
    l.roomTitle = challengeTitle;
    if (!maps.includes(l.selectedMapName)) l.selectedMapName = maps[0];
    l.fog = false;
    l.exploredStart = false;
    l.gameMode = 'highest-score';
    pushLobbyPlan({
      title: l.roomTitle,
      map: l.selectedMapName,
      fog: false,
      exploredStart: false,
      gameMode: l.gameMode,
      seatTeams: l.seatTeams,
    });
    renderLobbyView();
    sendHubPresence();
    if (typeof syncActiveRoomBar === 'function') syncActiveRoomBar();
    return true;
  }

  async function challengeBot(opts) {
    if (state.activeView === 'lobby' && (!state.lobby.connected || state.lobby.isLeader)) {
      return toggleRatedChallenge(true);
    }
    if (!state.wsAuthenticated) {
      const signedIn = await handleDiscordLogin();
      if (!signedIn) return;
    }
    const identity = await refreshPlayIdentity();
    if (!identity.pass || Date.now() - identity.fetchedAt > 90000) {
      return showToast('A verified game name is required. Check your profile and connection.', true);
    }
    const maps = challengeMaps();
    if (!maps.length) return showToast('Waiting for challenge maps. Try again shortly.', true);
    const slotNumber = opts && Number.isInteger(opts.slotNumber) && opts.slotNumber >= 1 ? opts.slotNumber : null;
    openUnifiedLobby({
      visibility: 'public',
      ...(slotNumber ? { slotNumber } : {}),
      title: challengeTitle,
      bot_challenge: true,
      map: maps[0],
    });
  }

  async function showSlayers() {
    const dialog = $('slayers');
    const body = $('slayerResults');
    if (!dialog || !body) return;
    // Bind the persistent controls once. Each visit starts on Overall.
    if (!openSlayerBoard) openSlayerBoard = createSlayerBoard(dialog, body);
    return openSlayerBoard();
  }

  let openSlayerBoard;

  function createSlayerBoard(dialog, body) {
    const MATCH_PAGE_SIZE = 6;
    const MATCH_BATCH_SIZE = 24;
    const actions = $('slayerActions');
    const refresh = $('btnRefreshSlayers');
    const filters = dialog?.querySelectorAll?.('[data-slayer-format], [data-slayer-map]') || [];
    const history = el('section', 'slayer-history');
    const recentIds = new Set();
    let format = 'all';
    let map = 'all';
    let matchOutcome = 'all';
    let matchMode = 'all';
    let matchFormat = null;
    let matchMap = null;
    let recentQueryKey = '';
    let data;
    let recent;
    let recentOffset;
    let recentServerCount;
    let recentHasMore;
    let matchPage;
    let loadingMore;
    let loadingRecent;
    let loadMoreError;
    let request = 0;
    let recentTicket = 0;

    const signedIn = () => Boolean((typeof state !== 'undefined' && state?.wsAuthenticated) ||
      (typeof isKnownSignedIn === 'function' && isKnownSignedIn()));
    const matches = item => (format === 'all' || item.format === format) && (map === 'all' || item.map === map);
    const effectiveMatchFormat = () => (matchFormat === null ? format : matchFormat);
    const effectiveMatchMap = () => (matchMap === null ? map : matchMap);
    const hasCustomMatchFilter = () => matchOutcome !== 'all' || matchMode !== 'all' || matchFormat !== null || matchMap !== null;

    function matchesRecent(item) {
      const effFormat = effectiveMatchFormat();
      const effMap = effectiveMatchMap();
      if (effFormat !== 'all' && item.format !== effFormat) return false;
      if (effMap !== 'all' && item.map !== effMap) return false;
      const itemMode = item.mode === '187' ? '187' : 'highest-score';
      if (matchMode !== 'all' && itemMode !== matchMode) return false;
      if (matchOutcome === 'bot' && item.human_won !== false) return false;
      if (matchOutcome === 'human' && item.human_won !== true) return false;
      if (matchOutcome === 'forfeit' && !(item.result === 'cut' && item.human_won === false)) return false;
      return true;
    }

    function recentQueryParams(offset) {
      const opts = { who: 'challenge', limit: MATCH_BATCH_SIZE, offset };
      if (matchMode === '187' || matchMode === 'highest-score') opts.mode = matchMode;
      if (matchOutcome === 'forfeit') opts.result = 'cut';
      if (matchFormat === '1v1') opts.format = '1v1';
      else if (matchFormat === '1v2' || matchFormat === '2v2') opts.format = 'team';
      return opts;
    }

    function currentRecentQueryKey() {
      const p = recentQueryParams(0);
      return [p.mode || '', p.result || '', p.format || ''].join('|');
    }

    function select(nextFormat, nextMap) {
      if (loadingMore || loadingRecent) {
        ++recentTicket;
        loadingMore = false;
        loadingRecent = false;
      }
      format = nextFormat;
      map = nextMap;
      matchFormat = null;
      matchMap = null;
      matchPage = 0;
      loadMoreError = false;
      for (const button of filters) {
        const { slayerFormat, slayerMap } = button.dataset;
        button?.setAttribute?.('aria-pressed', String(slayerFormat ? slayerFormat === format : slayerMap === map));
      }
      if (data) {
        if (recent !== null && currentRecentQueryKey() !== recentQueryKey) {
          render();
          reloadRecent();
        } else {
          render();
        }
      }
    }

    for (const button of filters) {
      button?.addEventListener?.('click', () => {
        select(button.dataset.slayerFormat || format, button.dataset.slayerMap || map);
      });
    }
    refresh?.addEventListener?.('click', load);

    async function signIn() {
      // The login flow owns its own UI. Give it the top layer until it returns.
      const ticket = ++request;
      const originView = typeof state !== 'undefined' ? state?.activeView : '';
      dialog.close?.();
      let failed = false;
      try {
        const ok = typeof handleDiscordLogin === 'function' && await handleDiscordLogin();
        // The authenticated welcome can arrive just after the login window closes.
        if (ok && typeof setTimeout === 'function') {
          for (let i = 0; i < 20 && !signedIn() && ticket === request; i++) {
            await new Promise(resolve => setTimeout(resolve, 100));
          }
        }
      } catch (_) {
        failed = true;
      }
      if (ticket !== request || (originView && typeof state !== 'undefined' && state?.activeView && state.activeView !== originView)) return;
      dialog.showModal?.();
      if (failed) {
        body.replaceChildren(slayerNotice('Sign-in unavailable', 'Please try signing in again.',
          slayerButton('Retry', 'signin', signIn)));
        return;
      }
      return load();
    }

    function challenge() {
      dialog.close?.();
      if (typeof challengeBot === 'function') return challengeBot();
    }

    function render() {
      const overall = format === 'all' && map === 'all';
      const players = overall ? data.players : (data.brackets && data.brackets[format + '|' + map]) || [];
      const bots = data.bots.filter(b => b.bot_tier === 'Hard' && matches(b));
      const playing = signedIn();
      const name = playing && typeof getActivePlayDisplayName === 'function' ? getActivePlayDisplayName() : '';
      const self = name ? players.findIndex(p => p.name === name) : -1;
      const compete = () => playing ? slayerButton('Challenge the Bots', 'challenge', challenge)
        : slayerButton('Sign in to Compete', 'signin', signIn);

      body.replaceChildren();
      body.scrollTop = 0;
      if (playing) {
        const rank = self < 0 ? 'Unranked' : `Your Rank #${self + 1} \u00b7 ${players[self].bot_challenge_rating}`;
        actions?.replaceChildren?.(el('span', 'slayer-chip slayer-self', rank), slayerButton('Challenge', 'challenge', challenge));
      } else {
        actions?.replaceChildren?.(slayerButton('Sign in', 'signin', signIn));
        body.appendChild(slayerNotice('Play for a spot on the board',
          'Sign in with a verified game name to earn a rating. Both co-op players must sign in.',
          slayerButton('Sign in to Play Rated', 'signin', signIn)));
      }
      body.appendChild(slayerBotCard(bots));

      const bracket = [format === 'all' ? 'Overall' : format === '2v2' ? '2v2 Co-op' : format];
      if (map !== 'all') bracket.push(formatMapLabel(map));
      const opponent = format === 'all' ? 'vs 1200 Elo \u00b7 1350 in 1v2' : format === '1v2' ? 'vs 1350 Elo' : 'vs 1200 Elo';
      const ranks = el('section', 'slayer-ranks');
      ranks.appendChild(slayerHeading('Top Bot Slayers \u00b7 ' + bracket.join(' \u00b7 '), opponent, players.length + ' ranked'));
      if (players.length) {
        const labels = el('div', 'slayer-columns');
        for (const label of ['Rank', 'Player', 'Rating', 'Record', 'Win Rate', 'Streak']) {
          labels.appendChild(el('span', '', label));
        }
        ranks.appendChild(labels);
        players.forEach((p, index) => ranks.appendChild(slayerPlayer(p, index, index === self)));
      } else {
        const empty = slayerNotice(overall ? 'No ranked players yet' : 'No rankings in this bracket',
          'Finish a rated challenge to claim a spot.', compete());
        if (!overall && data.players.length) {
          empty.appendChild(slayerButton('Show Overall Standings', 'overall', () => select('all', 'all'), 'btn-gold-outline'));
        }
        ranks.appendChild(empty);
      }
      body.appendChild(ranks);
      body.appendChild(history);
      renderRecent();
    }

    function resetMatchFilters() {
      return applyMatchFilters({ outcome: 'all', mode: 'all', format: null, map: null });
    }

    function applyMatchFilters(patch) {
      if (!patch || typeof patch !== 'object') return;
      if (patch.outcome !== undefined) matchOutcome = patch.outcome;
      if (patch.mode !== undefined) matchMode = patch.mode;
      if (patch.format !== undefined) matchFormat = patch.format;
      if (patch.map !== undefined) matchMap = patch.map;
      matchPage = 0;
      loadMoreError = false;
      const nextKey = currentRecentQueryKey();
      if (nextKey !== recentQueryKey) {
        return reloadRecent();
      }
      renderRecent();
      if (recent && hasCustomMatchFilter() && recent.filter(matchesRecent).length < MATCH_PAGE_SIZE && recentHasMore) {
        return fillFilteredRecent();
      }
    }

    function buildMatchFilterBar() {
      const bar = el('div', 'slayer-match-filters');
      bar?.setAttribute?.('role', 'region');
      bar?.setAttribute?.('aria-label', 'Filter recent rated matches');

      const outcomeGroup = el('div', 'challenge-segments slayer-match-seg');
      outcomeGroup?.setAttribute?.('role', 'group');
      outcomeGroup?.setAttribute?.('aria-label', 'Outcome');
      for (const [value, label] of [
        ['all', 'All Outcomes'],
        ['bot', 'Bot Wins'],
        ['human', 'Human Wins'],
        ['forfeit', 'Forfeits'],
      ]) {
        const btn = el('button', '', label);
        btn.type = 'button';
        btn?.setAttribute?.('data-match-outcome', value);
        btn?.setAttribute?.('aria-pressed', String(matchOutcome === value));
        btn.disabled = Boolean(loadingRecent);
        btn?.addEventListener?.('click', () => applyMatchFilters({ outcome: value }));
        outcomeGroup.appendChild(btn);
      }
      bar.appendChild(outcomeGroup);

      const modeGroup = el('div', 'challenge-segments slayer-match-seg');
      modeGroup?.setAttribute?.('role', 'group');
      modeGroup?.setAttribute?.('aria-label', 'Game Type');
      for (const [value, label] of [
        ['all', 'All Modes'],
        ['highest-score', 'Highest Score'],
        ['187', '187'],
      ]) {
        const btn = el('button', '', label);
        btn.type = 'button';
        btn?.setAttribute?.('data-match-mode', value);
        btn?.setAttribute?.('aria-pressed', String(matchMode === value));
        btn.disabled = Boolean(loadingRecent);
        btn?.addEventListener?.('click', () => applyMatchFilters({ mode: value }));
        modeGroup.appendChild(btn);
      }
      bar.appendChild(modeGroup);

      const selects = el('div', 'slayer-match-selects');
      const effFormat = effectiveMatchFormat();
      const fmtSelect = el('select', 'slayer-filter-select');
      fmtSelect?.setAttribute?.('data-match-filter', 'format');
      fmtSelect?.setAttribute?.('aria-label', 'Filter matches by format');
      fmtSelect.disabled = Boolean(loadingRecent);
      for (const [value, label] of [
        ['all', 'All Formats'],
        ['1v1', '1v1'],
        ['2v2', '2v2 Co-op'],
        ['1v2', '1v2'],
      ]) {
        const opt = el('option', '', label);
        opt.value = value;
        if (value === effFormat) opt.selected = true;
        fmtSelect.appendChild(opt);
      }
      fmtSelect.value = effFormat;
      fmtSelect?.addEventListener?.('change', () => applyMatchFilters({ format: fmtSelect.value }));
      selects.appendChild(fmtSelect);

      const effMap = effectiveMatchMap();
      const mapOptions = ['TREASURE.LVL', 'ISLANDS.LVL'];
      for (const b of data?.bots || []) {
        if (b?.map && !mapOptions.includes(b.map)) mapOptions.push(b.map);
      }
      for (const item of recent || []) {
        if (item?.map && !mapOptions.includes(item.map)) mapOptions.push(item.map);
      }
      if (effMap !== 'all' && !mapOptions.includes(effMap)) mapOptions.push(effMap);
      const mapSelect = el('select', 'slayer-filter-select');
      mapSelect?.setAttribute?.('data-match-filter', 'map');
      mapSelect?.setAttribute?.('aria-label', 'Filter matches by map');
      mapSelect.disabled = Boolean(loadingRecent);
      const allMapOpt = el('option', '', 'All Maps');
      allMapOpt.value = 'all';
      if (effMap === 'all') allMapOpt.selected = true;
      mapSelect.appendChild(allMapOpt);
      for (const m of mapOptions) {
        const opt = el('option', '', formatMapLabel(m));
        opt.value = m;
        if (m === effMap) opt.selected = true;
        mapSelect.appendChild(opt);
      }
      mapSelect.value = effMap;
      mapSelect?.addEventListener?.('change', () => applyMatchFilters({ map: mapSelect.value }));
      selects.appendChild(mapSelect);

      if (hasCustomMatchFilter()) {
        const resetBtn = slayerButton('Reset Filters', 'reset-match-filters', resetMatchFilters, 'btn-ghost slayer-filter-reset');
        resetBtn.disabled = Boolean(loadingRecent);
        selects.appendChild(resetBtn);
      }
      bar.appendChild(selects);
      return bar;
    }

    function renderRecent() {
      const scrollTop = body.scrollTop;
      const custom = hasCustomMatchFilter();
      const effFormat = effectiveMatchFormat();
      const effMap = effectiveMatchMap();
      const filtered = recent?.filter(matchesRecent) || [];
      const list = (filtered.length || custom) ? filtered : recent || [];
      const exactServerScope = matchOutcome === 'all' && effMap === 'all' && effFormat === 'all';
      const total = !recentHasMore ? list.length : exactServerScope ? recentServerCount : null;
      const heading = slayerHeading('Recent Rated Matches');
      if (total) heading.appendChild(el('span', 'slayer-chip', total + (total === 1 ? ' match' : ' matches')));
      const viewAll = slayerButton('View all in Match History', 'view-all-history', () => {
        dialog.close?.();
        if (typeof historyCtrl !== 'undefined') historyCtrl?.setWhoFilter?.('challenge');
        if (typeof setActiveView === 'function') setActiveView('history');
      }, 'btn-gold-outline slayer-all-history');
      viewAll.disabled = typeof setActiveView !== 'function';
      heading.appendChild(viewAll);
      history.replaceChildren(heading);
      if (loadingRecent) {
        history.appendChild(buildMatchFilterBar());
        history.appendChild(el('p', 'slayer-loading slayer-recent-loading', 'Loading matching rated matches\u2026'));
        body.scrollTop = scrollTop;
        return;
      }
      if (!recent) {
        history.appendChild(slayerNotice('Recent matches unavailable', 'Refresh to check for replays.',
          slayerButton('Retry', 'retry', load, 'btn-gold-outline')));
      } else if (!recent.length && !recentHasMore && !custom) {
        history.appendChild(slayerNotice('No recent matches', 'Play the first rated match and watch it here.',
          signedIn() ? slayerButton('Challenge the Bots', 'challenge', challenge) : slayerButton('Sign in', 'signin', signIn)));
      } else {
        history.appendChild(buildMatchFilterBar());
        if (custom && !filtered.length) {
          history.appendChild(slayerNotice('No rated matches match these filters.',
            'Try adjusting the outcome, game mode, format, or map filter.',
            slayerButton('Reset Filters', 'reset-match-filters', resetMatchFilters, 'btn-gold-outline')));
          body.scrollTop = scrollTop;
          return;
        }
        if (!custom && recent.length && !filtered.length) {
          history.appendChild(el('p', 'slayer-fallback', 'No recent matches in this bracket. Showing all formats and maps.'));
        }
        const start = matchPage * MATCH_PAGE_SIZE;
        const pageItems = list.slice(start, start + MATCH_PAGE_SIZE);
        for (const item of pageItems) history.appendChild(slayerMatch(dialog, item));
        const end = start + pageItems.length;
        history.appendChild(matchPager(start, end, total, end < list.length));
      }
      body.scrollTop = scrollTop;
    }

    function pageStatus(start, end, total) {
      if (loadingMore) return 'Loading older matches\u2026';
      if (loadMoreError) return 'Could not load older matches. Select Next to retry.';
      if (!end) return 'No rated matches in this batch.';
      const range = 'Showing ' + (start + 1) + '\u2013' + end;
      const page = ' \u00b7 Page ' + (matchPage + 1);
      if (total === null) return range + page;
      return range + ' of ' + total + page + ' of ' + Math.ceil(total / MATCH_PAGE_SIZE);
    }

    function matchPager(start, end, total, hasNextLocal) {
      const pager = el('footer', 'slayer-pager');
      const controls = el('div', 'slayer-pager-controls');
      const prev = slayerButton('Prev', 'prev-page', () => {
        matchPage--;
        loadMoreError = false;
        renderRecent();
      }, 'btn-gold-outline');
      const next = slayerButton('Next', 'next-page', nextPage, 'btn-gold-outline');
      prev.disabled = matchPage === 0 || loadingMore || loadingRecent;
      next.disabled = loadingMore || loadingRecent || (!hasNextLocal && !recentHasMore);
      controls.append(prev, next);
      pager.append(el('span', 'slayer-pager-info', pageStatus(start, end, total)), controls);
      return pager;
    }

    async function fetchRecentPage(offset) {
      try {
        const res = await platform.fetchMatchHistory(recentQueryParams(offset));
        if (res?.ok && Array.isArray(res.items)) return res;
      } catch (_) {
        // Older hubs can serve standings without match history.
      }
      return null;
    }

    function isRatedChallengeRecent(item) {
      if (!item?.bot_challenge || item.bot_tier !== 'Hard' || typeof item.human_won !== 'boolean') return false;
      if (!item.result || item.result === 'decided') return true;
      if (item.result !== 'cut' || item.human_won !== false) return false;
      if (typeof item.turns === 'number' && item.turns < 200) return false;
      if (typeof item.seconds === 'number' && item.seconds < 10) return false;
      const seats = Array.isArray(item.seats) ? item.seats : [];
      const humans = seats.filter(s => s && !s.bot);
      return humans.some(s => s.left === true || (Number.isInteger(item.quitter) && s.seat === item.quitter));
    }

    function appendRecentPage(res) {
      // Offsets count raw server rows, including duplicates and ineligible records.
      recentOffset += res.items.length;
      recentServerCount = Number.isFinite(res.count) ? res.count : null;
      let duplicateBatch = true;
      for (const item of res.items) {
        const key = item?.id || item?.file;
        if (key && recentIds.has(key)) continue;
        duplicateBatch = false;
        if (key) recentIds.add(key);
        if (isRatedChallengeRecent(item)) recent.push(item);
      }
      recentHasMore = !duplicateBatch && recentServerCount !== null && recentOffset < recentServerCount;
    }

    async function fillFilteredRecent() {
      if (loadingMore || loadingRecent || !recent) return;
      const ticket = request;
      const rTicket = ++recentTicket;
      loadMoreError = false;
      let filtered = recent.filter(matchesRecent);
      for (let attempt = 0; attempt < 3 && filtered.length < MATCH_PAGE_SIZE && recentHasMore; attempt++) {
        if (!loadingMore) {
          loadingMore = true;
          renderRecent();
        }
        const res = await fetchRecentPage(recentOffset);
        if (ticket !== request || rTicket !== recentTicket || dialog.open === false) return;
        if (!res) {
          loadMoreError = true;
          break;
        }
        appendRecentPage(res);
        filtered = recent.filter(matchesRecent);
      }
      loadingMore = false;
      renderRecent();
    }

    async function reloadRecent() {
      const ticket = request;
      const rTicket = ++recentTicket;
      const nextKey = currentRecentQueryKey();
      loadingMore = false;
      loadingRecent = true;
      loadMoreError = false;
      renderRecent();
      const page = await fetchRecentPage(0);
      if (ticket !== request || rTicket !== recentTicket || dialog.open === false) return;
      recentQueryKey = nextKey;
      recentIds.clear();
      recentOffset = 0;
      recentServerCount = null;
      recentHasMore = false;
      matchPage = 0;
      if (page) {
        recent = [];
        appendRecentPage(page);
      } else {
        recent = null;
      }
      loadingRecent = false;
      renderRecent();
      if (recent && hasCustomMatchFilter() && recent.filter(matchesRecent).length < MATCH_PAGE_SIZE && recentHasMore) {
        return fillFilteredRecent();
      }
    }

    async function nextPage() {
      if (loadingMore || loadingRecent) return;
      const ticket = request;
      const rTicket = ++recentTicket;
      const targetPage = matchPage + 1;
      const needed = (targetPage + 1) * MATCH_PAGE_SIZE;
      loadMoreError = false;
      let filtered = recent.filter(matchesRecent);
      // A sparse bracket may need several batches. Bound the work per click.
      for (let attempt = 0; attempt < 3 && filtered.length < needed && recentHasMore; attempt++) {
        if (!loadingMore) {
          loadingMore = true;
          renderRecent();
        }
        const res = await fetchRecentPage(recentOffset);
        if (ticket !== request || rTicket !== recentTicket || dialog.open === false) return;
        if (!res) {
          loadMoreError = true;
          break;
        }
        appendRecentPage(res);
        filtered = recent.filter(matchesRecent);
      }
      loadingMore = false;
      const activeList = (filtered.length || hasCustomMatchFilter()) ? filtered : recent;
      if (targetPage * MATCH_PAGE_SIZE < activeList.length) matchPage = targetPage;
      else if (matchPage * MATCH_PAGE_SIZE >= activeList.length) matchPage = 0;
      renderRecent();
    }

    async function load() {
      const ticket = ++request;
      ++recentTicket;
      data = null;
      recent = null;
      recentIds.clear();
      recentOffset = 0;
      recentServerCount = null;
      recentHasMore = false;
      recentQueryKey = currentRecentQueryKey();
      matchPage = 0;
      loadingMore = false;
      loadingRecent = false;
      loadMoreError = false;
      if (refresh) refresh.disabled = true;
      actions?.replaceChildren?.();
      body?.setAttribute?.('aria-busy', 'true');
      body.replaceChildren(el('p', 'slayer-loading', 'Loading standings\u2026'));
      body.scrollTop = 0;
      try {
        const [res, page] = await Promise.all([platform.fetchMatchHistory({ action: 'slayers' }), fetchRecentPage(0)]);
        if (ticket !== request || dialog.open === false) return;
        if (!res?.ok || !Array.isArray(res.data?.players) || !Array.isArray(res.data?.bots)) throw new Error();
        data = res.data;
        if (page) {
          recent = [];
          appendRecentPage(page);
        }
        render();
      } catch (_) {
        if (ticket !== request || dialog.open === false) return;
        data = null;
        body.replaceChildren(slayerNotice('Standings unavailable', 'Check your connection and try again.',
          slayerButton('Retry', 'retry', load)));
      } finally {
        if (ticket === request) {
          body?.setAttribute?.('aria-busy', 'false');
          if (refresh) refresh.disabled = false;
        }
      }
    }

    return () => {
      data = null;
      matchOutcome = 'all';
      matchMode = 'all';
      matchFormat = null;
      matchMap = null;
      recentQueryKey = '';
      select('all', 'all');
      if (!dialog.open) dialog.showModal?.();
      return load();
    };
  }

  function slayerButton(label, action, handler, style = 'btn-emerald') {
    const button = el('button', 'btn-sm ' + style, label);
    button.type = 'button';
    button?.setAttribute?.('data-slayer-action', action);
    button?.addEventListener?.('click', handler);
    return button;
  }

  function slayerNotice(title, message, action) {
    const card = el('div', 'slayer-notice');
    const copy = el('div', 'slayer-copy');
    copy.append(el('strong', '', title), el('p', '', message));
    card.append(copy, action);
    return card;
  }

  function slayerHeading(title, ...chips) {
    const heading = el('div', 'slayer-heading');
    heading.appendChild(el('h3', '', title));
    for (const text of chips) heading.appendChild(el('span', 'slayer-chip', text));
    return heading;
  }

  function slayerRate(wins, games, bot = false) {
    const rate = games ? Math.round(100 * wins / games) : 0;
    const tone = !games ? 'empty' : bot ? 'bot' : rate > 50 ? 'win' : rate === 50 ? 'even' : 'loss';
    const wrap = el('span', 'slayer-rate rate-' + tone);
    const bar = el('progress', 'slayer-bar');
    bar.max = 100;
    bar.value = rate;
    bar?.setAttribute?.('aria-hidden', 'true');
    wrap.append(bar, el('span', 'slayer-percent', games ? rate + '%' : '\u2014'));
    return wrap;
  }

  function slayerBotCard(bots) {
    const wins = bots.reduce((sum, b) => sum + b.wins, 0);
    const losses = bots.reduce((sum, b) => sum + b.losses, 0);
    const count = wins + losses;
    const card = el('section', 'slayer-bots');
    card.appendChild(slayerHeading('Hard Bot Standings', 'CommanderBot', count + ' Matches Logged for Bot Council'));
    const metrics = el('div', 'slayer-metrics');
    const metric = (label, value) => {
      const tile = el('div', 'slayer-metric');
      tile.append(el('span', '', label), value);
      metrics.appendChild(tile);
    };
    metric('Bot Win Rate', slayerRate(wins, count, true));
    metric('Bot Record', el('strong', '', wins + 'W \u2013 ' + losses + 'L'));
    metric('Human Victories', el('strong', 'slayer-win', losses));
    metric('Council Replays Logged', el('strong', '', count));
    card.appendChild(metrics);
    for (const b of bots) {
      const row = el('div', 'slayer-breakdown');
      row.append(el('span', 'badge mode', b.format), el('strong', '', formatMapLabel(b.map)),
        el('span', b.mode === '187' ? 'slayer-chip slayer-mode-187' : 'slayer-chip', b.mode === '187' ? '187' : 'Highest Score'),
        el('span', 'slayer-bot-record', b.wins + 'W \u2013 ' + b.losses + 'L'),
        slayerRate(b.wins, b.wins + b.losses, true));
      card.appendChild(row);
    }
    return card;
  }

  function slayerIcon(node, pathData) {
    if (typeof document === 'undefined' || !document?.createElementNS) return;
    const svg = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
    const path = document.createElementNS('http://www.w3.org/2000/svg', 'path');
    svg?.setAttribute?.('viewBox', '0 0 24 24');
    svg?.setAttribute?.('aria-hidden', 'true');
    path?.setAttribute?.('fill', 'currentColor');
    path?.setAttribute?.('d', pathData);
    svg?.appendChild?.(path);
    node?.prepend?.(svg);
  }

  function slayerPlayer(p, index, current) {
    const row = el('div', 'slayer-row');
    const medal = ['rank-gold', 'rank-silver', 'rank-bronze'][index] || 'rank-neutral';
    const name = String(p.name || '').trim();
    const clan = /^\[([^\]\s]+)\]\s+(.+)$/.exec(name);
    const player = clan ? clan[2] : name;
    const initials = player.split(/\s+/).slice(0, 2).map(word => Array.from(word)[0]).join('').toUpperCase();
    const identity = el('span', 'slayer-player');
    identity.title = name;
    const emblem = el('span', 'slayer-emblem', initials);
    emblem?.setAttribute?.('aria-hidden', 'true');
    const baseUrl = (typeof platform?.normalizeServerUrl === 'function'
      ? platform.normalizeServerUrl(state?.settings?.serverUrl)
      : '') || (typeof window !== 'undefined' && window.location && /^https?:$/i.test(window.location.protocol)
      ? window.location.origin : '');
    const rawPic = p.pic || (current && state?.wsAuthenticated && state?.discordUser?.avatarUrl
      ? state.discordUser.avatarUrl : '');
    const avatarUrl = (rawPic && typeof resolveRenderableAvatarUrl === 'function')
      ? resolveRenderableAvatarUrl(rawPic, baseUrl)
      : '';
    if (avatarUrl) {
      const img = el('img', 'slayer-avatar');
      img.src = avatarUrl;
      img.alt = '';
      img.loading = 'lazy';
      img.decoding = 'async';
      img?.setAttribute?.('aria-hidden', 'true');
      const onErr = () => {
        if (typeof markAvatarUrlFailed === 'function') markAvatarUrlFailed(avatarUrl);
        if (img.parentNode && typeof img.parentNode.replaceChild === 'function') {
          img.parentNode.replaceChild(emblem, img);
        }
      };
      if (typeof img.addEventListener === 'function') img.addEventListener('error', onErr, { once: true });
      else img.onerror = onErr;
      identity.appendChild(img);
    } else {
      identity.appendChild(emblem);
    }
    if (clan) identity.appendChild(el('span', 'slayer-clan', '[' + clan[1] + ']'));
    identity.appendChild(el('strong', 'slayer-name', player));
    if (current) {
      row?.classList?.add?.('is-current-user');
      identity.appendChild(el('span', 'slayer-you', 'YOU'));
    }

    const rating = el('span', 'slayer-rating', p.bot_challenge_rating);
    rating.appendChild(el('small', '', ' ELO'));
    const record = el('span', 'slayer-record');
    record.append(el('span', 'slayer-win', p.wins + 'W'), ' \u2013 ', el('span', 'slayer-loss', p.losses + 'L'));
    const streak = el('span', 'slayer-streak', p.streak ? p.streak + 'W' : '\u2014');
    streak?.setAttribute?.('aria-label', 'Win streak: ' + (p.streak || 0));
    if (p.streak >= 2) {
      streak?.classList?.add?.('is-hot');
      slayerIcon(streak, 'M12 1C14 7 5 9 8 14c-2-1-3-3-3-5-5 9 2 14 7 14-4-3-2-6 1-9 0 3 4 5 1 9 9-2 9-12 4-16 0 2-1 3-2 4C17 6 15 3 12 1Z');
    }
    row.append(el('span', 'slayer-rank ' + medal, '#' + (index + 1)), identity, rating, record,
      slayerRate(p.wins, p.wins + p.losses), streak);
    return row;
  }

  function formatSlayerScore(value) {
    return Number(value || 0).toLocaleString('en-US');
  }

  function slayerMatchSides(item) {
    const seats = Array.isArray(item.seats) ? item.seats : [];
    const memberName = m => m.name || (m.bot ? 'CommanderBot' : (m.color || 'Player'));

    function side(members, row = {}) {
      const allBots = members.length > 0 && members.every(m => Boolean(m.bot));
      const memberSum = members.reduce((sum, m) => sum + (Number(m.score) || 0), 0);
      const score = Number.isFinite(row.score) ? row.score : memberSum;
      const winner = Boolean(row.winner ?? members.some(m => m.winner));
      const label = members.length === 1 ? memberName(members[0])
        : allBots ? (item.bot_tier || 'Hard') + ' Bots'
          : members.map(memberName).join(' + ');
      let breakdown = '';
      if (members.length > 1) {
        const parts = members.map(m => memberName(m) + ' ' + formatSlayerScore(m.score ?? 0));
        if (memberSum !== score) parts.push('Team total ' + formatSlayerScore(score));
        breakdown = parts.join(' \u00b7 ');
      }
      return { allBots, label, score, winner, breakdown };
    }

    let sides;
    const rows = item.rows;
    if (item.format !== '1v1' && Array.isArray(rows) && rows.length === 2 &&
        rows.every(r => Array.isArray(r?.seats) && r.seats.length > 0) && rows.some(r => r.seats.length > 1)) {
      // Rows are ranked by result and reference seat numbers, not array positions.
      const seatMap = new Map(seats.map((s, index) => [Number.isInteger(s?.seat) ? s.seat : index, s]));
      const groups = rows.map(row => row.seats.map(idx => seatMap.get(idx)).filter(Boolean));
      if (groups.every(group => group.length)) sides = groups.map((group, i) => side(group, rows[i]));
    }
    if (!sides && item.format !== '1v1' && seats.length >= 3) {
      const humans = seats.filter(s => s && !s.bot);
      const bots = seats.filter(s => s?.bot);
      if (humans.length && bots.length) sides = [side(humans), side(bots)];
    }
    if (!sides) sides = seats.filter(Boolean).map(s => side([s]));
    if (sides.length === 2 && sides[0].allBots && !sides[1].allBots) sides.reverse();
    return sides;
  }

  function slayerMatch(dialog, item) {
    const row = el('article', 'slayer-match');
    const info = el('div', 'slayer-match-info');
    const minutes = Math.floor((Date.now() / 1000 - item.ended) / 60);
    const ago = minutes < 1 ? 'Just now' : minutes < 60 ? minutes + 'm ago'
      : minutes < 1440 ? Math.floor(minutes / 60) + 'h ago' : Math.floor(minutes / 1440) + 'd ago';
    const seconds = Math.floor(item.seconds ?? item.turns / 20) || 0;
    const duration = typeof formatMatchClock === 'function' ? formatMatchClock(seconds)
      : Math.floor(seconds / 60) + ':' + String(seconds % 60).padStart(2, '0');
    info.append(el('span', 'slayer-outcome ' + (item.human_won ? 'human' : 'bot'), item.human_won ? 'Human Win' : 'Bot Win'),
      el('span', 'badge mode', item.format), el('strong', '', formatMapLabel(item.map)),
      el('span', item.mode === '187' ? 'slayer-chip slayer-mode-187' : 'slayer-chip', item.mode === '187' ? '187' : 'Highest Score'));
    if (item.result === 'cut' && item.human_won === false) {
      info.appendChild(el('span', 'slayer-chip slayer-forfeit', 'Forfeit'));
    }
    info.appendChild(el('span', 'slayer-time', (item.ended ? ago + ' \u00b7 ' : '') + duration));
    const scores = el('div', 'slayer-scores');
    const sides = slayerMatchSides(item);
    for (const [index, side] of sides.entries()) {
      if (sides.length === 2 && index === 1) {
        const vs = el('span', 'slayer-vs', 'vs');
        vs.setAttribute('aria-hidden', 'true');
        scores.appendChild(vs);
      }
      const formattedScore = formatSlayerScore(side.score);
      const chip = el('span', side.breakdown ? 'slayer-score is-team-score' : 'slayer-score');
      chip.append(el('span', 'slayer-score-label', side.label),
        el('strong', 'slayer-score-value' + (side.winner ? ' slayer-win' : ''), formattedScore));
      if (side.breakdown) {
        chip.title = side.breakdown;
        chip.setAttribute('tabindex', '0');
        chip.setAttribute('role', 'group');
        chip.setAttribute('aria-label', side.label + ' ' + formattedScore + ' (' + side.breakdown + ')');
        const tip = el('span', 'slayer-score-tip', side.breakdown);
        tip.setAttribute('role', 'tooltip');
        chip.appendChild(tip);
      }
      scores.appendChild(chip);
    }

    const controls = el('div', 'slayer-match-actions');
    const matchId = item.id || item.file?.replace(/\.antsrep$/, '');
    const replayFile = item.file || (matchId && matchId + '.antsrep');
    const playable = replayFile && item.recording !== 'removed' && item.recording !== 'old';
    const watch = slayerButton(playable ? 'Watch Replay' : 'Replay unavailable', 'replay', () => {
      dialog.close?.();
      if (typeof openViewer === 'function') return openViewer('replay', replayFile);
    }, 'btn-gold-outline');
    watch.disabled = !playable || typeof openViewer !== 'function';
    if (playable) slayerIcon(watch, 'M5 3v18l16-9Z');
    const stats = slayerButton('Stats', 'stats', () => {
      dialog.close?.();
      if (typeof setActiveView === 'function') setActiveView('history');
      if (typeof historyCtrl !== 'undefined') return historyCtrl?.openMatch?.(matchId, item);
    }, 'btn-ghost');
    stats.disabled = !matchId || typeof historyCtrl === 'undefined' || !historyCtrl?.openMatch;
    controls.append(watch, stats);
    row.append(info, scores, controls);
    return row;
  }

  function openUnifiedLobby(opts) {
    if (state.moderated) return;
    const options = opts || {};
    const joinCode = typeof options.joinCode === 'string' ? options.joinCode.trim().toLowerCase() : '';
    const isJoining = Boolean(joinCode);
    const returnPublic = Boolean(
      options.returningFromMatch &&
      options.visibility === 'public'
    );
    // Fail closed to private ('invite') whenever joining until server Room confirms room.isPublic === true.
    const vis = isJoining ? 'invite' : (options.visibility === 'invite' ? 'invite' : 'public');

    closeColorPopover();
    closeMapPickerModal();
    clearLobbyReturnRetryTimer();
    if (typeof clearScorecardHold === 'function') clearScorecardHold('leave');
    clearDesktopHandoffBar();
    state.lobby.lastMatchReturn = null;
    state.lobby.wasAllGuestsReady = false;
    disconnectLobbyClient('leave');

    const layout = state.hub.layout || computeSlotLayoutSafe(state.hub.lobbies, state.hub.live);
    let slot = Number.isInteger(options.slotNumber) && options.slotNumber >= 1 ? options.slotNumber : null;
    if (!slot && isJoining) {
      const parsed = parseRoomSlotSafe(joinCode);
      if (parsed >= 1) slot = parsed;
    }
    if (!slot && !isJoining) {
      slot = layout.firstAvailableSlot || 1;
    }

    const code = isJoining ? joinCode : roomCodeForSlotSafe(slot, vis === 'invite');

    if (state.lobby.titleDebounceTimer) {
      clearTimeout(state.lobby.titleDebounceTimer);
      state.lobby.titleDebounceTimer = null;
    }
    state.lobby.visibility = vis;
    state.lobby.pendingVisibility = '';
    state.lobby.wasEverPublic = vis === 'public';
    state.lobby.fromExternal = Boolean(options.fromExternal);
    state.lobby.slotNumber = slot;
    state.lobby.roomCode = code;
    state.lobby.roomTitle = isJoining ? '' : sanitizeRoomTitleSafe(options.title || '');
    state.lobby.previousRoomTitle = '';
    state.lobby.joinMode = isJoining;
    state.lobby.seatTeams = 0;
    state.lobby.teamsExpanded = false;
    state.lobby.gameMode = 'highest-score';
    state.lobby.seats = createDefaultSeats();
    if (options.bot_challenge) {
      state.lobby.selectedMapName = options.map;
      state.lobby.fog = false;
      state.lobby.exploredStart = false;
      Object.assign(state.lobby, getTeamsApi().challengePlan('1v1', state.lobby.seats));
      state.lobby.teamsExpanded = state.lobby.seatTeams !== 0;
    }
    state.lobby.customColors = ['', '', '', ''];
    state.lobby.countdown = normalizeLobbyCountdown(Number.isInteger(state.settings.startCardSeconds) ? state.settings.startCardSeconds : 10);
    state.lobby.chatLines = [];
    state.lobby.connected = false;
    state.lobby.connecting = false;
    state.lobby.isLeader = !isJoining;
    state.lobby.youSeat = 0;
    state.lobby.leaderSeat = 0;
    state.lobby.ready = false;
    state.lobby.serverRoom = null;
    state.lobby.starting = false;
    state.lobby.pendingPlan = null;
    state.lobby.startAfterPlanSync = false;
    state.lobby.wsPath = typeof options.wsPath === 'string' && /^\/ws(?:\/[a-z0-9_-]{1,32})?$/.test(options.wsPath.trim()) ? options.wsPath.trim() : '/ws';

    const canConnectOnline = Boolean(window.AntsLobbyNet) && (state.hub.online || state.wsConnected || isJoining);
    if (canConnectOnline && typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) {
      const locked = state.webTabGuard && state.webTabGuard.mode === 'locked_in_match';
      showToast(
        locked
          ? 'You already have an active match running in another tab \u2014 switch back to that tab to keep playing.'
          : 'Click Move Session Here first to use Ants in this browser tab.',
        true
      );
      if (typeof focusDuplicateTabBanner === 'function') focusDuplicateTabBanner();
      return;
    }
    if (canConnectOnline && typeof isOnlineProtocolMismatched === 'function' && isOnlineProtocolMismatched()) {
      const msg = (state.protocolGuard && state.protocolGuard.detail)
        || 'Update required — your client protocol does not match the live server.';
      showToast(msg, true);
      if (typeof focusProtocolMismatchBanner === 'function') focusProtocolMismatchBanner();
      if (platform && platform.isElectron && typeof triggerUpdateCheck === 'function') {
        triggerUpdateCheck({ openSettings: false }).catch(() => {});
      }
      return;
    }
    if (canConnectOnline) {
      connectLobbyClient({
        code,
        visibility: vis,
        isJoining,
        seatKey: typeof options.seatKey === 'string' ? options.seatKey : '',
        returningFromMatch: Boolean(options.returningFromMatch),
        returnPublic,
        allowRetry: Boolean(options.returningFromMatch),
        wsPath: typeof options.wsPath === 'string' ? options.wsPath : '',
      });
    } else {
      appendRoomChatLine('System', 'Offline lobby ready. Pick bots, rules, and map, then click START GAME.', 'sys');
    }

    setActiveView('lobby');
    sendHubPresence(true);
    if (typeof notifyWebTabGuardSessionChanged === 'function') notifyWebTabGuardSessionChanged();
    if (code) {
      if (isJoining) sendRoomColorsSync(code);
      else broadcastRoomColors();
    }
  }

  function leaveLobby(opts) {
    if (state.lobby.roomCode) clearWebReturn(state.lobby.roomCode);
    const stayOnCurrentView = Boolean(opts && opts.stayOnCurrentView && state.activeView !== 'lobby');
    closeColorPopover();
    closeMapPickerModal();
    clearLobbyReturnRetryTimer();
    if (typeof clearScorecardHold === 'function') clearScorecardHold('leave');
    clearDesktopHandoffBar();
    state.lobby.lastMatchReturn = null;
    state.lobby.wasAllGuestsReady = false;
    disconnectLobbyClient('leave');
    sendRoomColorsSync('');
    if (state.lobby.titleDebounceTimer) {
      clearTimeout(state.lobby.titleDebounceTimer);
      state.lobby.titleDebounceTimer = null;
    }
    state.lobby.roomCode = '';
    state.lobby.roomTitle = '';
    state.lobby.slotNumber = null;
    state.lobby.joinMode = false;
    state.lobby.wasEverPublic = false;
    state.lobby.fromExternal = false;
    state.lobby.wsPath = '/ws';
    state.lobby.isLeader = true;
    state.lobby.ready = false;
    state.lobby.seatTeams = 0;
    state.lobby.teamsExpanded = false;
    state.lobby.seats = createDefaultSeats();
    state.lobby.customColors = ['', '', '', ''];
    state.lobby.countdown = normalizeLobbyCountdown(Number.isInteger(state.settings.startCardSeconds) ? state.settings.startCardSeconds : 10);
    state.lobby.chatLines = [];
    if (stayOnCurrentView) {
      syncActiveRoomBar();
      updateChatDockVisibility();
      updateProfileHeader();
      updateMobileTabLabels();
      if (state.activeView === 'hub') renderHubView();
    } else {
      setActiveView('hub');
    }
    renderSidebarPlayers();
    sendHubPresence(true);
    if (typeof notifyWebTabGuardSessionChanged === 'function') notifyWebTabGuardSessionChanged();
    setTimeout(() => pollHubState(), 200);
  }

  function appendRoomChatLine(author, text, kind) {
    const now = Date.now();
    state.lobby.chatLines.push({ ts: formatTime(now), tsMs: now, author, text, kind: kind || '', sys: kind === 'sys' });
    if (state.lobby.chatLines.length > MAX_CHAT_LINES) state.lobby.chatLines.shift();
    if (!state.chatExpanded || state.activeChatTab !== 'room') {
      state.roomChatUnread++;
      updateChatDockVisibility();
    }
    if (state.mobileTab !== 'chat') {
      state.mobileRoomUnread++;
      updateMobileTabBadges();
    }
    renderRoomChat(true);
  }

  function renderRoomChat(hadNewMessage) {
    const feed = $('roomChatFeed');
    clearNode(feed);
    const knownNames = chatPlusCtrl ? chatPlusCtrl.getKnownNamesSnapshot() : [];
    let prevVisible = null;
    for (const line of state.lobby.chatLines) {
      if (chatPlusCtrl) {
        const row = chatPlusCtrl.renderMessageRow(line, prevVisible, { channel: 'room', knownNames });
        if (row) {
          feed.appendChild(row);
          prevVisible = line;
        }
      } else {
        const row = el('div', 'chat-line');
        row.appendChild(el('span', 'chat-ts', line.ts));
        const authorSpan = el('span', `chat-author ${line.kind || ''}`.trim());
        appendNameWithTagSafe(authorSpan, line.author, line.tag || '');
        row.appendChild(authorSpan);
        row.appendChild(el('span', 'chat-text', line.text));
        feed.appendChild(row);
      }
    }
    if (chatPlusCtrl) chatPlusCtrl.afterFeedRendered(feed, Boolean(hadNewMessage));
    else feed.scrollTop = feed.scrollHeight;
  }

  function trackSelectInputModality(sel, onBlur) {
    if (!sel || sel._antsModalityTracked) return;
    sel._antsModalityTracked = true;
    sel._antsLastNavWasKeyboard = false;
    sel.addEventListener('pointerdown', () => { sel._antsLastNavWasKeyboard = false; });
    sel.addEventListener('mousedown', () => { sel._antsLastNavWasKeyboard = false; });
    sel.addEventListener('keydown', (ev) => {
      const k = ev && ev.key;
      if (k === 'ArrowUp' || k === 'ArrowDown' || k === 'ArrowLeft' || k === 'ArrowRight' ||
          k === 'Home' || k === 'End' || k === 'PageUp' || k === 'PageDown') {
        sel._antsLastNavWasKeyboard = true;
      } else if (k === 'Enter' || k === 'Escape') {
        sel._antsLastNavWasKeyboard = false;
      }
    });
    sel.addEventListener('blur', () => {
      sel._antsLastNavWasKeyboard = false;
      if (typeof onBlur === 'function') setTimeout(onBlur, 0);
    });
  }

  function syncLobbyRuleSelects() {
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const modeSel = $('lobbyModeSelect');
    if (modeSel) {
      const modeDisabled = !isLeader;
      if (modeSel.disabled !== modeDisabled) modeSel.disabled = modeDisabled;
      if ((document.activeElement !== modeSel || modeDisabled) && modeSel.value !== state.lobby.gameMode) {
        modeSel.value = state.lobby.gameMode;
      }
    }
    const lightSel = $('lobbyLightingSelect');
    if (lightSel) {
      const nextLight = state.lobby.lighting || 'day';
      const lightDisabled = !isLeader;
      if (lightSel.disabled !== lightDisabled) lightSel.disabled = lightDisabled;
      if ((document.activeElement !== lightSel || lightDisabled) && lightSel.value !== nextLight) {
        lightSel.value = nextLight;
      }
      lightSel.title = isLeader ? 'Choose shared match ambience for all players' : 'Host controls game ambience';
    }
    const fogSel = $('lobbyFogSelect');
    if (fogSel) {
      const nextFog = state.lobby.fog ? 'on' : 'off';
      const fogDisabled = !isLeader;
      if (fogSel.disabled !== fogDisabled) fogSel.disabled = fogDisabled;
      if ((document.activeElement !== fogSel || fogDisabled) && fogSel.value !== nextFog) {
        fogSel.value = nextFog;
      }
      fogSel.title = !isLeader
        ? 'Host controls Fog of War'
        : 'On shows the starting layout under fog. Scout to see units and changes.';
    }
    const cdSel = $('lobbyCountdownSelect');
    if (cdSel) {
      const nextCd = String(normalizeLobbyCountdown(state.lobby.countdown));
      const cdDisabled = !isLeader;
      if (cdSel.disabled !== cdDisabled) cdSel.disabled = cdDisabled;
      if ((document.activeElement !== cdSel || cdDisabled) && cdSel.value !== nextCd) {
        let hasOpt = false;
        if (cdSel.options && typeof cdSel.options.length === 'number') {
          for (let i = 0; i < cdSel.options.length; i++) {
            if (cdSel.options[i].value === nextCd) { hasOpt = true; break; }
          }
        }
        if (!hasOpt && typeof document.createElement === 'function') {
          const extraOpt = document.createElement('option');
          extraOpt.value = nextCd;
          extraOpt.textContent = nextCd === '0' ? 'Instant (0s)' : `${nextCd} seconds`;
          cdSel.appendChild(extraOpt);
        }
        cdSel.value = nextCd;
      }
      cdSel.title = isLeader
        ? 'Choose pre-match countdown before the first turn for all players'
        : 'Host controls countdown';
    }
  }

  function renderLobbyView() {
    renderChallenge();
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const room = state.lobby.serverRoom;
    const leaderSeat = isConnected && room ? room.leader : (state.lobby.youSeat >= 0 ? state.lobby.youSeat : 0);
    const hasAssignedHost = !isConnected || (room && leaderSeat !== 255 && room.slots[leaderSeat] && room.slots[leaderSeat].name);
    let hostName = getActivePlayerName();
    if (isConnected && room) {
      hostName = hasAssignedHost ? room.slots[leaderSeat].name : 'Waiting for host...';
    }
    const hostCard = $('lobbyHostCard');
    const hostNameEl = $('lobbyHostName');
    const hostSwatchEl = $('lobbyHostSwatch');
    if (hostCard && hostNameEl) {
      hostCard.classList.toggle('is-waiting', !hasAssignedHost);
      const youHostSuffix = hasAssignedHost && isLeader ? ' (You)' : '';
      hostNameEl.textContent = `${hostName}${youHostSuffix}`;
      hostCard.title = hasAssignedHost
        ? `Lobby Host: ${hostName}${youHostSuffix}`
        : 'Waiting for a returning player to take host';
      if (hostSwatchEl) {
        if (hasAssignedHost && leaderSeat >= 0 && leaderSeat < 4) {
          const customHostHex = sanitizeCustomColorHex(state.lobby.customColors[leaderSeat]);
          const fallbackColors = ['#22c55e', '#ef4444', '#3b82f6', '#6b7280'];
          hostSwatchEl.style.background = customHostHex ? `#${customHostHex}` : fallbackColors[leaderSeat];
          hostSwatchEl.classList.remove('hidden');
        } else {
          hostSwatchEl.classList.add('hidden');
        }
      }
    }

    const vis = state.lobby.visibility;
    const slotSuffix = state.lobby.slotNumber ? ` (Room #${state.lobby.slotNumber})` : '';
    const fallbackTitle = hasAssignedHost ? `${hostName}'s Game Lobby${slotSuffix}` : `Game Lobby${slotSuffix}`;
    const titleEl = $('lobbyTitle');
    const titleInput = $('lobbyTitleInput');
    if (isLeader && titleInput) {
      if (titleEl) titleEl.classList.add('hidden');
      titleInput.classList.remove('hidden');
      titleInput.disabled = Boolean(state.lobby.starting);
      if (document.activeElement !== titleInput) {
        titleInput.value = state.lobby.roomTitle || '';
      }
      titleInput.placeholder = fallbackTitle;
    } else {
      if (titleInput) titleInput.classList.add('hidden');
      if (titleEl) {
        titleEl.classList.remove('hidden');
        titleEl.textContent = state.lobby.roomTitle || fallbackTitle;
      }
    }

    const visBadge = $('lobbyVisBadge');
    const isOfflineRoom = !isConnected && !state.lobby.connecting;
    const connStateTag = state.lobby.connecting ? ' \u00b7 Connecting...' : (isConnected ? '' : ' \u00b7 Offline');
    if (isOfflineRoom) {
      visBadge.className = 'badge offline';
      visBadge.textContent = vis === 'public' ? 'Offline \u00b7 Local Only' : 'Offline \u00b7 Private';
      $('lobbySubtitle').textContent = 'Not connected to game server — this room is NOT listed in Public Lobbies. Launch locally with bots or reconnect.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 ${vis === 'public' ? 'Public' : 'Private'}${connStateTag}`;
    } else if (vis === 'public') {
      visBadge.className = 'badge open';
      visBadge.textContent = state.lobby.connecting ? 'Public \u00b7 Connecting...' : 'Public Game';
      $('lobbySubtitle').textContent = isLeader
        ? 'Listed in Open & Waiting Rooms so players can join, or fill seats with bots.'
        : 'Joined public lobby — click READY when you are ready for the host to start.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Public${connStateTag}`;
    } else {
      visBadge.className = 'badge private';
      visBadge.textContent = state.lobby.connecting ? 'Private \u00b7 Connecting...' : 'Private \u00b7 Unlisted';
      $('lobbySubtitle').textContent = isLeader
        ? 'Private room (hidden from Public Lobbies) — share the room code or invite link so friends can join, or switch to Public.'
        : 'Joined private unlisted lobby — click READY when you are ready for the host to start.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Private${connStateTag}`;
    }

    const advBtn = $('btnAdvertiseRoom');
    if (advBtn) {
      advBtn.classList.toggle('hidden', !isLeader);
      advBtn.disabled = !isLeader;
    }
    const copyInviteBtn = $('btnCopyInvite');
    if (copyInviteBtn) {
      const hideCopyInvite = !isLeader && vis !== 'public';
      copyInviteBtn.classList.toggle('hidden', hideCopyInvite);
      copyInviteBtn.disabled = hideCopyInvite;
    }

    $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.vis === vis);
      btn.disabled = !isLeader;
    });
    syncLobbyRuleSelects();

    renderSeatCards();
    renderCustomTeamsBar();
    renderSelectedMapCard();
    renderMapPicker();
    renderRoomChat();
    updateLaunchSummary();
    syncActiveRoomBar();
  }

  // ---- Ready-up nudge (#234): see docs/READY_UP.md. The host's START press with people not ready says so in the room chat;
  // the unready people's clients show a banner, a chime and a pulsing READY button.
  const READY_NUDGE_PULSE_MS = 8000;

  function readyNudgeActive(side) {
    return Date.now() < Number(state.lobby[side === 'host' ? 'hostNudgeUntil' : 'guestNudgeUntil'] || 0);
  }

  function markReadyNudge(side) {
    state.lobby[side === 'host' ? 'hostNudgeUntil' : 'guestNudgeUntil'] = Date.now() + READY_NUDGE_PULSE_MS;
    const repaint = () => {
      if (state.activeView !== 'lobby') return;
      renderSeatCards();
      updateLaunchSummary();
    };
    repaint();
    setTimeout(repaint, READY_NUDGE_PULSE_MS + 50);
  }

  function sendReadyNudge(waitingNames) {
    const api = getTeamsApi();
    const client = state.lobbyClient;
    if (!api || typeof api.buildReadyNudgeText !== 'function' || !client || !client.canAct()) return 'unsupported';
    const now = Date.now();
    if (!api.canSendReadyNudge(state.lobby.lastNudgeSentAt, now)) return 'throttled';
    if (!client.say(api.buildReadyNudgeText(waitingNames))) return 'failed';
    state.lobby.lastNudgeSentAt = now;
    return 'sent';
  }

  function handleReadyNudgeChat(author, text, isSelf, parsedNotice, isFromLeader) {
    if (isSelf) return false;
    const api = getTeamsApi();
    if (!api || typeof api.isReadyNudgeText !== 'function' || !api.isReadyNudgeText(text)) return false;
    const room = state.lobby.serverRoom;
    const leaderSlot = room && room.slots ? room.slots[room.leader] : null;
    const me = state.lobby.seats[state.lobby.youSeat];
    const now = Date.now();
    const show = api.shouldShowReadyNudge({
      text,
      author,
      leaderName: leaderSlot ? leaderSlot.name : '',
      isFromLeader,
      isLeader: state.lobby.isLeader,
      isReady: state.lobby.ready,
      mustReady: Boolean(me && me.mustReady),
      lastShownAt: state.lobby.lastNudgeShownAt,
      now,
    });
    if (!show) return false;
    state.lobby.lastNudgeShownAt = now;
    const cleanNotice = parsedNotice || (typeof api.parseReadyNudge === 'function' && api.parseReadyNudge(text)) || 'Please click Ready Up.';
    showToast(cleanNotice, true);
    if (chatPlusCtrl && typeof chatPlusCtrl.playInviteChime === 'function') chatPlusCtrl.playInviteChime();
    if (chatPlusCtrl && typeof chatPlusCtrl.notifyAttention === 'function') chatPlusCtrl.notifyAttention('invite', cleanNotice);
    markReadyNudge('guest');
    return true;
  }

  function toggleGuestReady() {
    if (!state.lobbyClient || !state.lobbyClient.canAct()) return;
    if (isOnlineProtocolMismatched()) {
      showToast((state.protocolGuard && state.protocolGuard.detail) || 'Update required before readying up for online matches.', true);
      focusProtocolMismatchBanner();
      return;
    }
    const ok = state.lobbyClient.setReady(!state.lobby.ready);
    if (!ok) showToast('Wait a moment before toggling Ready again.', true);
  }

  function handleSeatTeamToggle(seatIdx) {
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    if (!isLeader) return;
    const api = getTeamsApi();
    const active = getActiveSeatIndices();
    if (!api || active.length < 3) return;
    const nextPacked = api.cycleSeatTeam(state.lobby.seatTeams, seatIdx, active);
    state.lobby.seatTeams = nextPacked;
    if (nextPacked !== 0) state.lobby.teamsExpanded = true;
    pushLobbyPlan({ seatTeams: nextPacked });
    if (typeof renderChallenge === 'function') renderChallenge();
    renderSeatCards();
    renderCustomTeamsBar();
    updateLaunchSummary();
  }

  function setLobbyTeamsMode(mode) {
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    if (!isLeader || state.lobby.starting) return;
    const api = getTeamsApi();
    const active = getActiveSeatIndices();
    if (mode === 'teams' && active.length < 3) {
      showToast('Need 3\u20134 active seats for Teams.', true);
      return;
    }
    const prevSeatTeams = state.lobby.seatTeams;
    const nextState = api && typeof api.applyTeamsModeToggle === 'function'
      ? api.applyTeamsModeToggle(mode, state.lobby.teamsExpanded, state.lobby.seatTeams, active)
      : {
          teamsExpanded: mode === 'teams' && active.length >= 3,
          seatTeams: mode === 'teams' ? state.lobby.seatTeams : 0,
          changed: true,
        };
    state.lobby.teamsExpanded = nextState.teamsExpanded;
    state.lobby.seatTeams = nextState.seatTeams;
    if (mode === 'ffa' && prevSeatTeams !== 0) {
      pushLobbyPlan({ seatTeams: 0 });
    }
    if (nextState.changed || prevSeatTeams !== state.lobby.seatTeams) {
      if (typeof renderChallenge === 'function') renderChallenge();
      renderSeatCards();
      renderCustomTeamsBar();
      updateLaunchSummary();
    }
  }

  let teamControlsHighlightTimer = null;

  function isFfaStartConfirmOpen() {
    const overlay = $('ffaConfirmOverlay');
    return Boolean(overlay && !overlay.classList.contains('hidden'));
  }

  function closeFfaStartConfirmModal(opts) {
    const overlay = $('ffaConfirmOverlay');
    if (overlay) overlay.classList.add('hidden');
    if (opts && opts.restoreFocus) {
      const startBtn = $('btnStartGame');
      if (startBtn && typeof startBtn.focus === 'function') startBtn.focus();
    }
  }

  function focusAndHighlightLobbyTeamControls() {
    setLobbyTeamsMode('teams');
    const toggleEl = $('lobbyTeamsToggle');
    const barEl = $('customTeamsBar');
    const targetScrollEl = barEl && !barEl.classList.contains('hidden') ? barEl : toggleEl;
    if (targetScrollEl && typeof targetScrollEl.scrollIntoView === 'function') {
      try {
        targetScrollEl.scrollIntoView({ behavior: 'smooth', block: 'nearest' });
      } catch (_err) {
        targetScrollEl.scrollIntoView();
      }
    }
    if (teamControlsHighlightTimer) {
      clearTimeout(teamControlsHighlightTimer);
      teamControlsHighlightTimer = null;
    }
    for (const el of [toggleEl, barEl]) {
      if (!el) continue;
      el.classList.remove('team-controls-highlight');
      void el.offsetWidth;
      el.classList.add('team-controls-highlight');
    }
    teamControlsHighlightTimer = setTimeout(() => {
      teamControlsHighlightTimer = null;
      if (toggleEl) toggleEl.classList.remove('team-controls-highlight');
      if (barEl) barEl.classList.remove('team-controls-highlight');
    }, 1700);
    const firstSwatch = barEl && typeof barEl.querySelector === 'function'
      ? barEl.querySelector('button:not(:disabled)')
      : null;
    const teamsBtn = $('btnLobbyTeamsOn');
    if (firstSwatch && typeof firstSwatch.focus === 'function') firstSwatch.focus();
    else if (teamsBtn && typeof teamsBtn.focus === 'function') teamsBtn.focus();
  }

  function maybeOpenFfaStartConfirmModal(launchOpts) {
    if (launchOpts && typeof launchOpts === 'object' && launchOpts.skipFfaConfirm === true) {
      return false;
    }
    const overlay = $('ffaConfirmOverlay');
    if (!overlay) return false;
    const api = getTeamsApi();
    if (!api || typeof api.shouldPromptNoTeamsFfaStart !== 'function') return false;
    const activeSeats = getActiveSeatIndices();
    const isLeader = !state.lobby.connected || Boolean(state.lobby.isLeader);
    const storage = typeof window !== 'undefined' && window.localStorage ? window.localStorage : null;
    const shouldPrompt = api.shouldPromptNoTeamsFfaStart({
      activeSeats,
      seatTeams: state.lobby.seatTeams,
      isLeader,
      storage,
    });
    if (!shouldPrompt) return false;
    const chk = $('chkFfaConfirmDontAsk');
    if (chk) chk.checked = false;
    overlay.classList.remove('hidden');
    const startFfaBtn = $('btnFfaConfirmStart');
    const modal = $('ffaConfirmModal');
    if (startFfaBtn && typeof startFfaBtn.focus === 'function') startFfaBtn.focus();
    else if (modal && typeof modal.focus === 'function') modal.focus();
    return true;
  }

  function renderCustomTeamsBar() {
    const bar = $('customTeamsBar');
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const api = getTeamsApi();
    const active = getActiveSeatIndices();
    const packed = maskLobbySeatTeams(active);
    if (packed !== 0 && active.length >= 3) {
      state.lobby.teamsExpanded = true;
    }
    const isTeamsOpen = Boolean((state.lobby.teamsExpanded || packed !== 0) && active.length >= 3);

    const ffaBtn = $('btnLobbyTeamsFfa');
    if (ffaBtn) {
      ffaBtn.classList.toggle('active', !isTeamsOpen);
      ffaBtn.setAttribute('aria-pressed', !isTeamsOpen ? 'true' : 'false');
      ffaBtn.disabled = !isLeader || state.lobby.starting;
      ffaBtn.title = !isLeader ? 'Host controls team mode' : 'Free-for-All (clears Team 1 and Team 2)';
    }
    const teamsBtn = $('btnLobbyTeamsOn');
    if (teamsBtn) {
      teamsBtn.classList.toggle('active', isTeamsOpen);
      teamsBtn.setAttribute('aria-pressed', isTeamsOpen ? 'true' : 'false');
      teamsBtn.disabled = !isLeader || state.lobby.starting || active.length < 3;
      teamsBtn.title = !isLeader
        ? 'Host controls team mode'
        : active.length < 3
        ? 'Need 3\u20134 active seats for Teams'
        : 'Configure Team 1 and Team 2';
    }

    if (!bar) return;
    bar.classList.toggle('hidden', !isTeamsOpen);

    const summaryEl = $('customTeamsSummary');
    const swatchesEl = $('customTeamsSwatches');
    if (!isTeamsOpen) {
      if (swatchesEl) clearNode(swatchesEl);
      if (summaryEl) {
        summaryEl.textContent = 'Free-for-All';
        summaryEl.classList.remove('is-active');
      }
      return;
    }

    const labels = SEAT_META.map((_, i) => getSeatColorShortName(i));
    const modeLabel = api ? api.getTeamsModeLabel(packed, active) : 'FFA';
    const hasActivePair = modeLabel === '2v2' || modeLabel === '2v1v1' || modeLabel === '2v1';
    if (summaryEl) {
      summaryEl.classList.toggle('is-active', hasActivePair);
      summaryEl.textContent = packed !== 0 && api
        ? api.formatSeatTeamsSummary(packed, active, labels)
        : (isLeader ? 'Pick 2 colonies for Team 1 (optional Team 2)' : 'Free-for-All');
    }

    if (!swatchesEl) return;
    clearNode(swatchesEl);
    if (!api) return;

    const swatchClasses = ['swatch-g', 'swatch-r', 'swatch-b', 'swatch-k'];
    const teamsEditable = isLeader && active.length >= 3 && !state.lobby.starting;

    const rows = [
      { id: api.SEAT_TEAM.TEAM1, label: 'Team 1', cls: 'team-1' },
      { id: api.SEAT_TEAM.TEAM2, label: 'Team 2', cls: 'team-2' },
    ];
    for (const def of rows) {
      const members = [];
      for (let s = 0; s < 4; s++) {
        if (api.seatTeamAt(packed, s) === def.id) members.push(s);
      }
      const maxTeamSize = typeof api.getMaxTeamSize === 'function'
        ? api.getMaxTeamSize(active)
        : (active.length >= 4 ? 3 : 2);
      const teamFull = typeof api.isTeamFull === 'function'
        ? api.isTeamFull(packed, def.id, active)
        : members.length >= maxTeamSize;

      const row = el(
        'div',
        `team-selector-row ${def.cls}${members.length > 0 ? ' has-members' : ''}${teamFull ? ' is-full' : ''}`
      );
      row.dataset.team = String(def.id);

      const main = el('div', 'team-selector-main');
      main.appendChild(el('span', 'team-selector-label', def.label));
      main.appendChild(el('span', 'team-selector-count', `${members.length}/${maxTeamSize}`));

      const swWrap = el('div', 'team-selector-swatches');
      for (const c of [0, 3, 1, 2]) {
        const isActiveSeat = active.includes(c);
        const curTeam = api.seatTeamAt(packed, c);
        const selected = curTeam === def.id;
        const isLocked = isActiveSeat && !selected && teamFull;
        const isOtherTeam = isActiveSeat && !selected && !isLocked && curTeam !== 0;
        const canToggle = typeof api.canToggleSeatInTeam === 'function'
          ? api.canToggleSeatInTeam(packed, c, def.id, active)
          : (isActiveSeat && (selected || !teamFull));
        const defaultRole = state.lobby.roomTitle === 'Rated Bot Challenge' ? 'bot-hard' : undefined;
        const inactivePlan = !isActiveSeat && teamsEditable && typeof api.activateSeatForTeam === 'function'
          ? api.activateSeatForTeam(state.lobby.seats, packed, c, def.id, { defaultRole })
          : null;
        const canClick = teamsEditable && (isActiveSeat ? canToggle : Boolean(inactivePlan));
        const customHex = sanitizeCustomColorHex(state.lobby.customColors[c]);
        const activeHex = customHex || SEAT_META[c].hex;
        const initial = getSeatColorInitial(c);

        const btn = el(
          'button',
          `team-swatch-btn ${swatchClasses[c]}${selected ? ' is-selected' : ''}${isLocked ? ' is-locked' : ''}${isOtherTeam ? ' is-other-team' : ''}${!isActiveSeat ? ' is-inactive' : ''}`
        );
        btn.type = 'button';
        btn.dataset.seat = String(c);
        btn.dataset.team = String(def.id);
        btn.style.background = activeHex;
        btn.style.color = isLightHexColor(activeHex) ? '#0b1119' : '#ffffff';
        if (selected) {
          btn.appendChild(createCheckIconSvg());
        } else if (isLocked) {
          btn.appendChild(createLockIconSvg('team-swatch-ico'));
        } else {
          btn.textContent = initial;
        }
        btn.disabled = !canClick;
        btn.setAttribute('aria-pressed', selected ? 'true' : 'false');
        btn.setAttribute('aria-disabled', !canClick ? 'true' : 'false');
        btn.title = !isActiveSeat
          ? (inactivePlan
            ? (inactivePlan.sourceSeat >= 0
              ? `Move ${labels[inactivePlan.sourceSeat]} bot to ${labels[c]} in ${def.label}`
              : `Activate ${labels[c]} (Bot) in ${def.label}`)
            : `${labels[c]} is inactive`)
          : selected
          ? `Remove ${labels[c]} from ${def.label}`
          : isLocked
          ? `${def.label} is full (${maxTeamSize}/${maxTeamSize}) \u2014 Max ${maxTeamSize} per team. Uncheck one to swap.`
          : !isLeader
          ? 'Host controls team assignments'
          : `Assign ${labels[c]} to ${def.label}`;
        btn.setAttribute('aria-label', btn.title);
        btn.addEventListener('click', () => {
          if (!canClick) return;
          if (!isActiveSeat) {
            if (typeof api.activateSeatForTeam !== 'function') return;
            const liveRole = state.lobby.roomTitle === 'Rated Bot Challenge' ? 'bot-hard' : undefined;
            const activation = api.activateSeatForTeam(state.lobby.seats, maskLobbySeatTeams(), c, def.id, { defaultRole: liveRole });
            if (!activation) return;
            state.lobby.seats = activation.seats;
            state.lobby.seatTeams = activation.seatTeams;
            if (activation.seatTeams !== 0) state.lobby.teamsExpanded = true;
            pushLobbyPlan({ seatTeams: activation.seatTeams });
            renderSeatCards({ force: true });
            renderCustomTeamsBar();
            updateLaunchSummary();
            return;
          }
          const activeNow = getActiveSeatIndices();
          const next = api.toggleSeatInTeam(state.lobby.seatTeams, c, def.id, activeNow);
          if (next === state.lobby.seatTeams) return;
          state.lobby.seatTeams = next;
          if (next !== 0) state.lobby.teamsExpanded = true;
          pushLobbyPlan({ seatTeams: next });
          renderSeatCards();
          renderCustomTeamsBar();
          updateLaunchSummary();
        });
        swWrap.appendChild(btn);
      }
      main.appendChild(swWrap);

      const pairTxt = members.length > 0 ? members.map((s) => getSeatColorInitial(s)).join(' + ') : 'Optional';
      main.appendChild(el('span', 'team-selector-pair', pairTxt));
      row.appendChild(main);

      if (teamFull) {
        const hint = el('div', 'team-row-limit-hint');
        hint.appendChild(createLockIconSvg('team-limit-lock-ico'));
        hint.appendChild(el('span', '', `Max ${maxTeamSize} per team \u00b7 Uncheck one to swap`));
        row.appendChild(hint);
      }
      swatchesEl.appendChild(row);
    }
  }

  function stripPlayerNameDecoration(rawName) {
    if (typeof rawName !== 'string' || !rawName.trim()) return '';
    const trimmed = rawName.trim();
    const stripped = window.AntsNameLetters && typeof window.AntsNameLetters.split === 'function'
      ? (window.AntsNameLetters.split(trimmed).name || trimmed)
      : trimmed.replace(/^\[[^\]\s]{2,5}\]\s+/, '').replace(/ \(Guest\)$/, '');
    return stripped.trim().toLowerCase();
  }

  function lookupHubPlayerPing(playerName) {
    const target = stripPlayerNameDecoration(playerName);
    if (!target) return null;
    const lists = [state.onlinePlayers, state.hub && state.hub.players];
    for (const list of lists) {
      if (!Array.isArray(list)) continue;
      for (const p of list) {
        if (p && typeof p.name === 'string' && p.name.trim().toLowerCase() === target) {
          const val = normalizePingMs(p.ping);
          if (val !== null) return val;
        }
      }
    }
    return null;
  }

  function lookupHubPlayerProtocol(playerName) {
    const target = stripPlayerNameDecoration(playerName);
    if (!target) return null;
    const guardApi = window.AntsProtocolGuard;
    const norm = guardApi && typeof guardApi.normalizeProtocolNumber === 'function'
      ? guardApi.normalizeProtocolNumber
      : (v) => (Number.isInteger(v) && v >= 1 && v <= 65535 ? v : null);
    const lists = [state.onlinePlayers, state.hub && state.hub.players];
    for (const list of lists) {
      if (!Array.isArray(list)) continue;
      for (const p of list) {
        if (p && typeof p.name === 'string' && stripPlayerNameDecoration(p.name) === target) {
          const proto = norm(p.proto !== undefined ? p.proto : p.protocol);
          if (proto !== null) return proto;
        }
      }
    }
    return null;
  }

  function getClientProtocolSnapshot() {
    const guardApi = window.AntsProtocolGuard;
    const lobbyProtocol = (window.AntsLobbyNet && Number.isInteger(window.AntsLobbyNet.PROTOCOL))
      ? window.AntsLobbyNet.PROTOCOL
      : null;
    const rawInfoProto = state.platformInfo && state.platformInfo.clientProtocol !== undefined
      ? state.platformInfo.clientProtocol
      : null;
    if (guardApi && typeof guardApi.resolveClientProtocol === 'function') {
      return guardApi.resolveClientProtocol({
        isElectron: Boolean(platform && platform.isElectron),
        binaryProtocol: platform && platform.isElectron ? rawInfoProto : null,
        lobbyProtocol,
      });
    }
    const protocol = (platform && platform.isElectron && Number.isInteger(rawInfoProto)) ? rawInfoProto : lobbyProtocol;
    return {
      protocol,
      binaryProtocol: platform && platform.isElectron && Number.isInteger(rawInfoProto) ? rawInfoProto : null,
      lobbyProtocol,
      binaryLobbyMismatch: false,
    };
  }

  function getEffectiveServerProtocol() {
    const guardApi = window.AntsProtocolGuard;
    const norm = guardApi && typeof guardApi.normalizeProtocolNumber === 'function'
      ? guardApi.normalizeProtocolNumber
      : (v) => (Number.isInteger(v) && v >= 1 && v <= 65535 ? v : null);
    const fromHub = norm(state.hub && state.hub.serverProtocol);
    if (fromHub !== null) return fromHub;
    return norm(state.hubGameProtocol);
  }

  function isOnlineProtocolMismatched() {
    return Boolean(state.protocolGuard && state.protocolGuard.mismatch);
  }

  function getSeatProtocolForDisplay(seat) {
    if (!seat || (seat.role !== 'you' && seat.role !== 'human')) return null;
    if (seat.role === 'you') {
      return getClientProtocolSnapshot().protocol;
    }
    return lookupHubPlayerProtocol(seat.name || '');
  }

  function getLobbySeatProtocolMismatches() {
    const serverProto = getEffectiveServerProtocol();
    const guardApi = window.AntsProtocolGuard;
    if (!guardApi || typeof guardApi.findMismatchedLobbySeats !== 'function' || serverProto === null) {
      return [];
    }
    return guardApi.findMismatchedLobbySeats(state.lobby.seats, serverProto, (seat) => getSeatProtocolForDisplay(seat));
  }

  function renderProtocolMismatchBanner() {
    const bar = $('protocolMismatchBar');
    if (!bar) return;
    const guard = state.protocolGuard;
    if (!guard || !guard.mismatch) {
      bar.classList.add('hidden');
      bar.classList.remove('is-pulse');
      return;
    }
    const titleEl = $('protocolMismatchTitle');
    const detailEl = $('protocolMismatchDetail');
    const actionBtn = $('btnProtocolUpdateAction');
    const webBtn = $('btnProtocolPlayWeb');
    if (titleEl) titleEl.textContent = guard.headline || 'Update required';
    if (detailEl) detailEl.textContent = guard.detail || 'Your client protocol does not match the live server.';
    if (actionBtn) {
      actionBtn.classList.remove('is-ready');
      if (!platform || !platform.isElectron) {
        actionBtn.disabled = false;
        actionBtn.textContent = '\u21bb Reload Page';
        actionBtn.title = 'Reload this page to get the latest web client';
      } else {
        const up = state.updaterStatus || { status: 'idle' };
        if (up.status === 'downloaded') {
          actionBtn.disabled = false;
          actionBtn.textContent = '\u21bb Update & Restart';
          actionBtn.title = 'Restart now to install the downloaded update';
          actionBtn.classList.add('is-ready');
        } else if (up.status === 'available' && up.manualDownload) {
          actionBtn.disabled = false;
          actionBtn.textContent = 'Download Update';
          actionBtn.title = 'Download the latest release from GitHub';
          actionBtn.classList.add('is-ready');
        } else if (up.status === 'downloading') {
          const pct = Number.isFinite(Number(up.percent)) ? Math.max(0, Math.min(100, Math.round(Number(up.percent)))) : 0;
          actionBtn.disabled = true;
          actionBtn.textContent = `Downloading Update (${pct}%)...`;
          actionBtn.title = 'Downloading update in the background';
        } else if (up.status === 'checking' || up.status === 'available') {
          actionBtn.disabled = true;
          actionBtn.textContent = 'Checking for Updates...';
          actionBtn.title = 'Checking for desktop client updates';
        } else {
          actionBtn.disabled = false;
          actionBtn.textContent = 'Check for Updates';
          actionBtn.title = 'Check for desktop client updates now';
        }
      }
    }
    if (webBtn) {
      webBtn.classList.toggle('hidden', !(platform && platform.isElectron));
    }
    bar.classList.remove('hidden');
  }

  let protocolBannerPulseTimer = null;
  function focusProtocolMismatchBanner() {
    renderProtocolMismatchBanner();
    const bar = $('protocolMismatchBar');
    if (!bar || bar.classList.contains('hidden')) return;
    bar.classList.remove('is-pulse');
    void bar.offsetWidth;
    bar.classList.add('is-pulse');
    if (protocolBannerPulseTimer) clearTimeout(protocolBannerPulseTimer);
    protocolBannerPulseTimer = setTimeout(() => {
      protocolBannerPulseTimer = null;
      bar.classList.remove('is-pulse');
    }, 1600);
  }

  function syncProtocolMismatchGuard() {
    const guardApi = window.AntsProtocolGuard;
    const snap = getClientProtocolSnapshot();
    const serverProtocol = getEffectiveServerProtocol();
    if (
      state.protocolRejectedMismatch &&
      snap.protocol !== null &&
      serverProtocol !== null &&
      snap.protocol === serverProtocol &&
      !snap.binaryLobbyMismatch
    ) {
      state.protocolRejectedMismatch = false;
    }
    const prevMismatch = Boolean(state.protocolGuard && state.protocolGuard.mismatch);
    const nextGuard = (guardApi && typeof guardApi.evaluateProtocolCompatibility === 'function')
      ? guardApi.evaluateProtocolCompatibility({
          isElectron: Boolean(platform && platform.isElectron),
          online: Boolean(state.hub.online || state.wsConnected || state.lobby.connected),
          clientProtocol: snap.protocol,
          binaryProtocol: snap.binaryProtocol,
          lobbyProtocol: snap.lobbyProtocol,
          serverProtocol,
          rejectedVersionMismatch: state.protocolRejectedMismatch,
        })
      : {
          status: 'unknown',
          mismatch: false,
          reason: 'unknown',
          clientProtocol: snap.protocol,
          serverProtocol,
          binaryProtocol: snap.binaryProtocol,
          lobbyProtocol: snap.lobbyProtocol,
          headline: '',
          detail: '',
          shortBadge: '',
          canHostOnline: true,
          canJoinOnline: true,
          canReadyOrStartOnline: true,
        };
    state.protocolGuard = nextGuard;
    renderProtocolMismatchBanner();
    if (modalsCtrl && typeof modalsCtrl.syncHostPromptOnline === 'function') {
      modalsCtrl.syncHostPromptOnline();
    }
    if (nextGuard.mismatch && platform && platform.isElectron) {
      const triggerKey = `${nextGuard.clientProtocol || 'none'}:${nextGuard.serverProtocol || 'none'}:${nextGuard.reason}`;
      if (state.protocolAutoUpdateKey !== triggerKey) {
        state.protocolAutoUpdateKey = triggerKey;
        triggerUpdateCheck({ openSettings: false }).catch(() => {});
      }
    } else if (!nextGuard.mismatch) {
      state.protocolAutoUpdateKey = '';
    }
    if (state.activeView === 'lobby' && (prevMismatch !== nextGuard.mismatch || nextGuard.mismatch)) {
      if (!state.colorPopover.el) renderSeatCards();
      updateLaunchSummary();
    }
    if (typeof syncAppVersionGuard === 'function') {
      syncAppVersionGuard();
    }
    return nextGuard;
  }

  function getEffectiveServerAppVersion() {
    const guardApi = window.AntsProtocolGuard;
    const norm = guardApi && typeof guardApi.normalizeAppVersion === 'function'
      ? guardApi.normalizeAppVersion
      : (v) => (typeof v === 'string' && v.trim() ? v.trim().replace(/^v/i, '') : null);
    const fromHub = norm(state.hub && state.hub.serverAppVersion);
    if (fromHub !== null) return fromHub;
    return norm(state.hubGameVersion);
  }

  function renderOutdatedVersionBanner() {
    const bar = $('outdatedVersionBar');
    if (!bar) return;
    const vGuard = state.versionGuard;
    if (!vGuard || !vGuard.outdated || isOnlineProtocolMismatched()) {
      bar.classList.add('hidden');
      return;
    }
    const titleEl = $('outdatedVersionTitle');
    const detailEl = $('outdatedVersionDetail');
    const actionBtn = $('btnOutdatedVersionAction');
    const releasesBtn = $('btnOutdatedVersionReleases');
    const isElectron = Boolean(platform && platform.isElectron);
    if (titleEl) titleEl.textContent = vGuard.headline || (isElectron ? 'Update available' : 'New version live');
    if (detailEl) {
      detailEl.textContent = vGuard.detail || (isElectron
        ? 'A newer desktop client release is available.'
        : 'A newer web version is live — click Refresh to update.');
    }
    const guardApi = window.AntsProtocolGuard;
    const cta = (guardApi && typeof guardApi.resolveOutdatedBannerCta === 'function')
      ? guardApi.resolveOutdatedBannerCta({ isElectron, updaterStatus: state.updaterStatus })
      : {
          primaryLabel: isElectron ? 'Check & Update' : 'Refresh Now',
          primaryTitle: isElectron ? 'Check for desktop client updates now' : 'Refresh this browser tab to update',
          primaryDisabled: false,
          primaryReady: !isElectron,
          primaryAction: isElectron ? 'check' : 'reload',
          showReleasesLink: false,
        };
    if (actionBtn) {
      actionBtn.disabled = Boolean(cta.primaryDisabled);
      actionBtn.textContent = cta.primaryLabel;
      actionBtn.title = cta.primaryTitle || '';
      actionBtn.classList.toggle('is-ready', Boolean(cta.primaryReady));
    }
    if (releasesBtn) {
      releasesBtn.classList.toggle('hidden', !cta.showReleasesLink);
    }
    bar.classList.remove('hidden');
  }

  function syncAppVersionGuard() {
    const guardApi = window.AntsProtocolGuard;
    const clientVersion = getCurrentAppVersion();
    const serverVersion = getEffectiveServerAppVersion();
    const isElectron = Boolean(platform && platform.isElectron);
    const online = Boolean(state.hub.online || state.wsConnected || state.lobby.connected);
    const protocolMismatch = isOnlineProtocolMismatched();
    const nextVersionGuard = (guardApi && typeof guardApi.evaluateAppVersionFreshness === 'function')
      ? guardApi.evaluateAppVersionFreshness({
          isElectron,
          online,
          clientVersion,
          serverVersion,
          protocolMismatch,
        })
      : {
          status: 'unknown',
          outdated: false,
          visible: false,
          suppressedByProtocolMismatch: false,
          reason: 'unknown',
          clientVersion,
          serverVersion,
          headline: '',
          detail: '',
          shortBadge: '',
        };
    state.versionGuard = nextVersionGuard;
    renderOutdatedVersionBanner();
    if (nextVersionGuard.outdated && !protocolMismatch && isElectron) {
      const triggerKey = `${nextVersionGuard.clientVersion || 'none'}:${nextVersionGuard.serverVersion || 'none'}`;
      if (state.versionAutoUpdateKey !== triggerKey) {
        state.versionAutoUpdateKey = triggerKey;
        triggerUpdateCheck({ openSettings: false }).catch(() => {});
      }
    } else if (!nextVersionGuard.outdated) {
      state.versionAutoUpdateKey = '';
    }
    return nextVersionGuard;
  }

  function isSelfWhoRow(item, myNameLower) {
    if (!item || typeof item !== 'object') return false;
    const hasMyRowId = Number.isInteger(state.myWhoRowId) && state.myWhoRowId > 0;
    const hasItemRowId = Number.isInteger(item.rowId) && item.rowId > 0;
    if (hasMyRowId && hasItemRowId) {
      return item.rowId === state.myWhoRowId;
    }
    return Boolean(myNameLower && typeof item.name === 'string' && item.name.trim().toLowerCase() === myNameLower);
  }

  function lookupActiveLobbySeatPing(item, isSelfRow) {
    if (!state.lobby || !state.lobby.connected || !Array.isArray(state.lobby.seats)) return null;
    if (isSelfRow) {
      const selfSeat = state.lobby.seats.find((s) => s && s.role === 'you');
      return selfSeat ? normalizePingMs(selfSeat.rtt) : null;
    }
    const target = stripPlayerNameDecoration(item && item.name);
    if (!target) return null;
    for (const seat of state.lobby.seats) {
      if (!seat || seat.role !== 'human') continue;
      if (stripPlayerNameDecoration(seat.name) === target) {
        const rtt = normalizePingMs(seat.rtt);
        if (rtt !== null) return rtt;
      }
    }
    return null;
  }

  function sendRoomColorsSync(roomCode) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const clean = typeof roomCode === 'string' ? roomCode.trim() : '';
    try {
      state.ws.send(JSON.stringify({ t: 'room_colors_sync', room: clean }));
    } catch (_err) {}
  }

  function broadcastRoomColors() {
    if (state.lobby.connected && state.lobby.isLeader) {
      pushLobbyPlan({ customColors: state.lobby.customColors.slice(0, 4) });
    }
    const room = state.lobby.roomCode;
    if (!room || !state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const isLeader = !state.lobby.connected || state.lobby.isLeader;
    if (!isLeader) return;
    const colors = sanitizeCustomColorsArray(state.lobby.customColors);
    try {
      state.ws.send(JSON.stringify({ t: 'room_colors', room, colors }));
    } catch (_err) {}
  }

  function scheduleBroadcastRoomColors() {
    if (state.colorPopover.broadcastTimer) {
      clearTimeout(state.colorPopover.broadcastTimer);
    }
    state.colorPopover.broadcastTimer = setTimeout(() => {
      state.colorPopover.broadcastTimer = null;
      broadcastRoomColors();
    }, 80);
  }

  function closeColorPopover() {
    const pop = state.colorPopover;
    if (pop.broadcastTimer) {
      clearTimeout(pop.broadcastTimer);
      pop.broadcastTimer = null;
    }
    if (pop.onOutside) {
      document.removeEventListener('mousedown', pop.onOutside, true);
      pop.onOutside = null;
    }
    if (pop.onKey) {
      document.removeEventListener('keydown', pop.onKey, true);
      pop.onKey = null;
    }
    if (pop.el && pop.el.parentNode) {
      pop.el.parentNode.removeChild(pop.el);
    }
    pop.el = null;
    pop.anchor = null;
    pop.seatIdx = -1;
  }

  function applySeatCardAccentStyle(card, idx) {
    const meta = SEAT_META[idx];
    const customHex = sanitizeCustomColorHex(state.lobby.customColors[idx]);
    const activeHex = customHex || meta.hex;
    card.style.setProperty('--seat-accent', activeHex);
    card.style.setProperty('--seat-accent-border', hexToRgba(activeHex, customHex ? 0.65 : 0.48));
    card.style.setProperty('--seat-accent-glow', hexToRgba(activeHex, customHex ? 0.14 : 0.08));
    card.classList.toggle('has-custom-color', Boolean(customHex));

    const swatch = card.querySelector('.seat-color .swatch');
    if (swatch) {
      swatch.style.background = activeHex;
      swatch.style.borderColor = customHex ? 'rgba(255, 255, 255, 0.35)' : '';
    }
    const colonyNameEl = card.querySelector('.seat-colony-name');
    if (colonyNameEl) {
      colonyNameEl.textContent = getSeatColonyName(idx);
    }
    const teamPill = card.querySelector('.seat-team-pill');
    if (teamPill) {
      const isLeaderNow = !state.lobby.connected || state.lobby.isLeader;
      teamPill.title = isLeaderNow ? `Click to switch ${getSeatColorShortName(idx)} team` : 'Host controls team assignments';
      teamPill.setAttribute('aria-label', `${getSeatColonyName(idx)}: ${teamPill.textContent || ''}`);
    }
    const hexTag = card.querySelector('.seat-custom-hex');
    if (hexTag) {
      if (customHex) {
        hexTag.textContent = customHex.toUpperCase();
        hexTag.classList.remove('hidden');
      } else {
        hexTag.textContent = '';
        hexTag.classList.add('hidden');
      }
    }
    const presetBtns = card.querySelectorAll('.color-preset-btn');
    presetBtns.forEach((b) => {
      const target = Number(b.dataset.target);
      b.classList.toggle('active', !customHex && target === idx);
    });
    const customBtn = card.querySelector('.color-custom-btn');
    if (customBtn) {
      customBtn.classList.toggle('is-custom', Boolean(customHex));
      customBtn.classList.toggle('active', Boolean(customHex));
      customBtn.style.setProperty('--custom-color', customHex || '');
    }
  }

  function setSeatCustomColor(seatIdx, hexValue, immediateBroadcast) {
    const isLeader = !state.lobby.connected || state.lobby.isLeader;
    if (!isLeader || seatIdx < 0 || seatIdx > 3) return;
    const clean = sanitizeCustomColorHex(hexValue);
    state.lobby.customColors[seatIdx] = clean;

    const card = $('seatGrid') ? $('seatGrid').querySelector(`.seat-card[data-seat="${seatIdx}"]`) : null;
    if (card) {
      applySeatCardAccentStyle(card, seatIdx);
      renderCustomTeamsBar();
    } else {
      renderSeatCards();
      renderCustomTeamsBar();
    }

    if (immediateBroadcast) {
      if (state.colorPopover.broadcastTimer) {
        clearTimeout(state.colorPopover.broadcastTimer);
        state.colorPopover.broadcastTimer = null;
      }
      broadcastRoomColors();
    } else {
      scheduleBroadcastRoomColors();
    }
  }

  function swapCustomColors(a, b) {
    const tmp = state.lobby.customColors[a] || '';
    state.lobby.customColors[a] = state.lobby.customColors[b] || '';
    state.lobby.customColors[b] = tmp;
  }

  function swapPendingPlanSeats(a, b) {
    const pending = state.lobby.pendingPlan;
    if (!pending) return;
    if (Array.isArray(pending.kinds) && pending.kinds.length === 4) {
      const kTmp = pending.kinds[a];
      pending.kinds[a] = pending.kinds[b];
      pending.kinds[b] = kTmp;
    }
    if (Array.isArray(pending.customColors) && pending.customColors.length === 4) {
      const cTmp = pending.customColors[a] || '';
      pending.customColors[a] = pending.customColors[b] || '';
      pending.customColors[b] = cTmp;
    }
  }

  function handleSeatPresetClick(seatIdx, targetSeat) {
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    if (!isLeader) return;
    closeColorPopover();

    // Clicking the seat's own current classic preset resets any custom color override back to default.
    if (targetSeat === seatIdx) {
      if (state.lobby.customColors[seatIdx]) {
        state.lobby.customColors[seatIdx] = '';
        broadcastRoomColors();
        renderSeatCards();
        renderCustomTeamsBar();
      }
      return;
    }

    if (isConnected && state.lobbyClient && state.lobbyClient.canAct()) {
      const fromSeat = state.lobby.seats[seatIdx];
      const toSeat = state.lobby.seats[targetSeat];
      const fromIsHuman = fromSeat && (fromSeat.role === 'you' || fromSeat.role === 'human');
      const toIsHuman = toSeat && (toSeat.role === 'you' || toSeat.role === 'human');

      if (fromIsHuman) {
        const ok = state.lobbyClient.move(seatIdx, targetSeat, state.lobbyClient.guardNow());
        if (ok) {
          swapCustomColors(seatIdx, targetSeat);
          swapPendingPlanSeats(seatIdx, targetSeat);
          broadcastRoomColors();
        } else {
          showToast('Wait a moment before moving seats again.', true);
        }
        return;
      }
      if (toIsHuman) {
        const ok = state.lobbyClient.move(targetSeat, seatIdx, state.lobbyClient.guardNow());
        if (ok) {
          swapCustomColors(seatIdx, targetSeat);
          swapPendingPlanSeats(seatIdx, targetSeat);
          broadcastRoomColors();
        } else {
          showToast('Wait a moment before moving seats again.', true);
        }
        return;
      }

      // Neither seat holds an online human: swap bot/open/empty seat plan + custom colors.
      const tmpSeat = state.lobby.seats[seatIdx];
      state.lobby.seats[seatIdx] = state.lobby.seats[targetSeat];
      state.lobby.seats[targetSeat] = tmpSeat;
      swapCustomColors(seatIdx, targetSeat);
      pushLobbyPlan();
      broadcastRoomColors();
      renderSeatCards();
      renderCustomTeamsBar();
      updateLaunchSummary();
      return;
    }

    // Offline/local room: swap seat entries and custom colors directly.
    const tmpSeat = state.lobby.seats[seatIdx];
    state.lobby.seats[seatIdx] = state.lobby.seats[targetSeat];
    state.lobby.seats[targetSeat] = tmpSeat;
    swapCustomColors(seatIdx, targetSeat);
    renderSeatCards();
    renderCustomTeamsBar();
    updateLaunchSummary();
  }

  function openColorPopover(seatIdx, anchorBtn) {
    const isLeader = !state.lobby.connected || state.lobby.isLeader;
    if (!isLeader || !anchorBtn) return;

    if (state.colorPopover.seatIdx === seatIdx && state.colorPopover.el) {
      closeColorPopover();
      return;
    }
    closeColorPopover();

    const meta = SEAT_META[seatIdx];
    const currentCustom = sanitizeCustomColorHex(state.lobby.customColors[seatIdx]);
    const pop = el('div', 'color-popover');
    pop.setAttribute('role', 'dialog');
    pop.setAttribute('aria-label', `${meta.name} custom color picker`);

    const head = el('div', 'color-popover-head');
    const popTitle = el('span', 'color-popover-title', `${getSeatColonyName(seatIdx)} Color`);
    head.appendChild(popTitle);
    const closeBtn = el('button', 'color-popover-close', '\u00d7');
    closeBtn.type = 'button';
    closeBtn.setAttribute('aria-label', 'Close color picker');
    closeBtn.addEventListener('click', closeColorPopover);
    head.appendChild(closeBtn);
    pop.appendChild(head);

    const swatchGrid = el('div', 'color-popover-swatches');
    const swatchBtns = [];

    const pickerRow = el('div', 'color-popover-picker-row');
    const nativeInput = el('input', 'color-native-input');
    nativeInput.type = 'color';
    nativeInput.value = currentCustom || meta.hex;
    nativeInput.setAttribute('aria-label', `Pick any RGB color for ${getSeatColonyName(seatIdx)}`);

    const hexReadout = el('span', 'color-hex-readout', (currentCustom || meta.hex).toUpperCase());

    const syncPopoverUi = (activeHex) => {
      const normalized = sanitizeCustomColorHex(activeHex);
      const displayHex = normalized || meta.hex;
      const dynamicName = normalized ? `${describeColorName(normalized) || meta.shortName} Colony` : meta.name;
      popTitle.textContent = `${dynamicName} Color`;
      nativeInput.value = displayHex;
      hexReadout.textContent = normalized ? normalized.toUpperCase() : `Classic (${meta.shortName})`;
      swatchBtns.forEach(({ btn, hex }) => {
        btn.classList.toggle('active', normalized === hex);
      });
    };

    for (const sw of CUSTOM_COLOR_SWATCHES) {
      const b = el('button', 'color-popover-swatch');
      b.type = 'button';
      b.style.background = sw.hex;
      b.title = `${sw.name} (${sw.hex.toUpperCase()})`;
      b.setAttribute('aria-label', `${sw.name} ${sw.hex}`);
      if (currentCustom === sw.hex) b.classList.add('active');
      b.addEventListener('click', () => {
        setSeatCustomColor(seatIdx, sw.hex, true);
        syncPopoverUi(sw.hex);
      });
      swatchBtns.push({ btn: b, hex: sw.hex });
      swatchGrid.appendChild(b);
    }
    pop.appendChild(swatchGrid);

    nativeInput.addEventListener('input', () => {
      const nextHex = sanitizeCustomColorHex(nativeInput.value);
      if (!nextHex) return;
      setSeatCustomColor(seatIdx, nextHex, false);
      syncPopoverUi(nextHex);
    });
    nativeInput.addEventListener('change', () => {
      const nextHex = sanitizeCustomColorHex(nativeInput.value);
      if (!nextHex) return;
      setSeatCustomColor(seatIdx, nextHex, true);
      syncPopoverUi(nextHex);
    });

    pickerRow.appendChild(nativeInput);
    pickerRow.appendChild(hexReadout);
    pop.appendChild(pickerRow);

    const foot = el('div', 'color-popover-foot');
    const resetBtn = el('button', 'color-reset-btn', `Reset to ${meta.shortName}`);
    resetBtn.type = 'button';
    resetBtn.title = `Reset Preset to classic ${meta.shortName}`;
    resetBtn.addEventListener('click', () => {
      setSeatCustomColor(seatIdx, '', true);
      closeColorPopover();
    });
    foot.appendChild(resetBtn);
    pop.appendChild(foot);

    syncPopoverUi(currentCustom);
    document.body.appendChild(pop);

    const rect = anchorBtn.getBoundingClientRect();
    const popRect = pop.getBoundingClientRect();
    let left = rect.right + 10;
    if (left + popRect.width > window.innerWidth - 12) {
      left = Math.max(12, rect.left - popRect.width - 10);
    }
    let top = rect.top - 10;
    if (top + popRect.height > window.innerHeight - 12) {
      top = Math.max(12, window.innerHeight - popRect.height - 12);
    }
    if (top < 12) top = 12;
    pop.style.left = `${Math.round(left)}px`;
    pop.style.top = `${Math.round(top)}px`;

    const onOutside = (ev) => {
      if (!pop.contains(ev.target) && !anchorBtn.contains(ev.target)) {
        closeColorPopover();
      }
    };
    const onKey = (ev) => {
      if (ev.key === 'Escape') {
        ev.preventDefault();
        closeColorPopover();
      }
    };
    document.addEventListener('mousedown', onOutside, true);
    document.addEventListener('keydown', onKey, true);

    state.colorPopover.seatIdx = seatIdx;
    state.colorPopover.el = pop;
    state.colorPopover.anchor = anchorBtn;
    state.colorPopover.onOutside = onOutside;
    state.colorPopover.onKey = onKey;
  }

  function buildSeatColorControlBar(seatIdx, isLeader) {
    const customHex = sanitizeCustomColorHex(state.lobby.customColors[seatIdx]);
    const bar = el('div', 'seat-color-bar');
    bar.setAttribute('role', 'group');
    bar.setAttribute('aria-label', `${SEAT_META[seatIdx].name} color controls`);

    for (const preset of SEAT_META) {
      const btn = el('button', `color-preset-btn swatch-${preset.swatch}`);
      btn.type = 'button';
      btn.dataset.seat = String(seatIdx);
      btn.dataset.target = String(preset.index);
      btn.style.background = preset.hex;
      const isActive = !customHex && preset.index === seatIdx;
      if (isActive) btn.classList.add('active');
      if (!isLeader) {
        btn.disabled = true;
        btn.title = 'Host controls colony colors';
      } else if (preset.index === seatIdx) {
        btn.title = customHex ? `Reset to classic ${preset.shortName}` : `${preset.name} (active)`;
      } else {
        btn.title = `Move seat to ${preset.name}`;
      }
      btn.setAttribute('aria-label', btn.title);
      btn.addEventListener('click', (ev) => {
        ev.stopPropagation();
        handleSeatPresetClick(seatIdx, preset.index);
      });
      bar.appendChild(btn);
    }

    bar.appendChild(el('span', 'color-bar-sep'));

    const customBtn = el('button', `color-custom-btn${customHex ? ' is-custom active' : ''}`);
    customBtn.type = 'button';
    customBtn.dataset.seat = String(seatIdx);
    if (customHex) {
      customBtn.style.setProperty('--custom-color', customHex);
    }
    if (!isLeader) {
      customBtn.disabled = true;
      customBtn.title = customHex
        ? `Host controls colony colors (Custom ${customHex.toUpperCase()})`
        : 'Host controls colony colors';
    } else {
      customBtn.title = customHex
        ? `Custom color ${customHex.toUpperCase()} — click to change`
        : 'Choose custom colony color';
    }
    customBtn.setAttribute('aria-label', customBtn.title);
    customBtn.appendChild(el('span', 'color-custom-dot'));
    customBtn.addEventListener('click', (ev) => {
      ev.stopPropagation();
      openColorPopover(seatIdx, customBtn);
    });
    bar.appendChild(customBtn);

    return bar;
  }

  let seatCardsDeferred = false;
  let seatCardsDeferredEl = null;
  function flushDeferredSeatCards() {
    if (!seatCardsDeferred) return;
    seatCardsDeferred = false;
    seatCardsDeferredEl = null;
    if (state.activeView === 'lobby') {
      renderSeatCards();
      if (typeof syncLobbyRuleSelects === 'function') syncLobbyRuleSelects();
      renderCustomTeamsBar();
      updateLaunchSummary();
    }
  }

  function renderSeatCards(opts) {
    const force = Boolean(opts && opts.force);
    const restoreFocusSeat = (opts && Number.isInteger(opts.restoreFocusSeat)) ? opts.restoreFocusSeat : null;
    const grid = $('seatGrid');
    if (!grid) return;
    if (force) {
      seatCardsDeferred = false;
      seatCardsDeferredEl = null;
    }
    const playerName = getActivePlayDisplayName();
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    if (!isLeader && state.colorPopover.el) {
      closeColorPopover();
    }
    let humanCount = 0;
    let botCount = 0;
    let openCount = 0;

    const badgeMap = {
      you: ['badge open', 'You'],
      human: ['badge open', 'Player'],
      open: ['badge open', 'Open'],
      'bot-easy': ['badge mode', 'Bot \u00b7 Easy'],
      'bot-medium': ['badge mode', 'Bot \u00b7 Med'],
      'bot-hard': ['badge mode', 'Bot \u00b7 Hard'],
      empty: ['badge locked', 'None'],
    };

    const populateHeadRight = (headRight, card, idx, seat, isHostSeat) => {
      clearNode(headRight);
      const teamsApi = getTeamsApi();
      const activeSeatIndices = getActiveSeatIndices();
      if (state.lobby.seatTeams !== 0 && seat.role !== 'empty' && teamsApi && activeSeatIndices.length >= 3) {
        const assignment = teamsApi.getSeatTeamRole(state.lobby.seatTeams, idx, activeSeatIndices);
        if (assignment !== 'none') {
          const teamText = assignment === 'team1' ? 'T1' : assignment === 'solo' ? 'Solo' : 'T2';
          const teamCls = assignment === 'team1' ? 'team-1' : assignment === 'solo' ? 'team-solo' : 'team-2';
          const teamPill = el('button', `seat-team-pill ${teamCls}`, teamText);
          teamPill.type = 'button';
          teamPill.disabled = !isLeader;
          teamPill.title = isLeader ? `Click to switch ${getSeatColorShortName(idx)} team` : 'Host controls team assignments';
          teamPill.setAttribute('aria-label', `${getSeatColonyName(idx)}: ${teamText}`);
          teamPill.addEventListener('click', (ev) => {
            ev.stopPropagation();
            handleSeatTeamToggle(idx);
          });
          headRight.appendChild(teamPill);
        }
      }

      let seatPingTooltip = '';
      let seatPingVal = null;
      if (seat.role === 'you' || seat.role === 'human') {
        const directPing = normalizePingMs(seat.rtt);
        const ownPing = seat.role === 'you' ? normalizePingMs(state.myPingMs) : null;
        const hubPing = lookupHubPlayerPing(seat.name || (seat.role === 'you' ? playerName : ''));
        const pingVal = directPing !== null ? directPing : (ownPing !== null ? ownPing : hubPing);
        seatPingVal = pingVal;
        const seatLabelName = seat.name || (seat.role === 'you' ? playerName : '');
        const { node: bars, tooltip } = buildPingBars(pingVal, 'Ping: measuring...', { playerName: seatLabelName });
        seatPingTooltip = tooltip;
        card.title = tooltip;
        if (card.dataset) card.dataset.pingMs = pingVal !== null ? String(pingVal) : '';
        headRight.appendChild(bars);
        const seatServerProto = (isConnected && typeof getEffectiveServerProtocol === 'function') ? getEffectiveServerProtocol() : null;
        const protoGuardApi = typeof window !== 'undefined' && window ? window.AntsProtocolGuard : null;
        const seatProtoCheck = (protoGuardApi && typeof protoGuardApi.evaluateSeatProtocol === 'function' && seatServerProto !== null && typeof getSeatProtocolForDisplay === 'function')
          ? protoGuardApi.evaluateSeatProtocol(getSeatProtocolForDisplay(seat), seatServerProto)
          : { mismatch: false, badgeText: '', tooltip: '' };
        const ownProtoBlocked = typeof isOnlineProtocolMismatched === 'function' && isOnlineProtocolMismatched();
        if (seatProtoCheck.mismatch) {
          const protoBadge = el('span', 'badge proto-mismatch seat-proto-mismatch-badge', `\u26a0 ${seatProtoCheck.badgeText}`);
          protoBadge.title = seatProtoCheck.tooltip;
          headRight.appendChild(protoBadge);
          card.title = seatProtoCheck.tooltip;
        }
        if (isHostSeat) {
          headRight.appendChild(el('span', 'badge host-crown seat-status-badge', seat.role === 'you' ? '\u2655 Host \u00b7 You' : '\u2655 Host'));
        } else if (seat.role === 'you' && isConnected && !isLeader && seat.mustReady) {
          const rowReadyBtn = el(
            'button',
            `seat-ready-toggle-btn${seat.ready ? ' is-ready' : ''}${!seat.ready && readyNudgeActive('guest') ? ' is-nudged' : ''}`,
            seat.ready ? 'READY \u2713' : 'READY UP'
          );
          rowReadyBtn.type = 'button';
          if (typeof rowReadyBtn.setAttribute === 'function') {
            rowReadyBtn.setAttribute('aria-pressed', seat.ready ? 'true' : 'false');
          }
          rowReadyBtn.disabled = state.gameRunning || state.gameLaunching || state.lobby.starting || ownProtoBlocked;
          rowReadyBtn.title = ownProtoBlocked
            ? ((state.protocolGuard && state.protocolGuard.detail) || 'Update required before readying up')
            : (seat.ready ? 'Ready and waiting for host \u2014 click to unready' : 'Click to signal the host you are ready');
          rowReadyBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            toggleGuestReady();
          });
          headRight.appendChild(rowReadyBtn);
        } else if (seat.ready) {
          headRight.appendChild(el('span', 'badge open seat-status-badge is-ready', 'Ready \u2713'));
        } else if (seat.mustReady) {
          headRight.appendChild(el('span', `badge not-ready seat-status-badge${readyNudgeActive('host') ? ' is-nudged' : ''}`, 'Not Ready'));
        } else {
          const [bCls, bLbl] = badgeMap[seat.role] || badgeMap.empty;
          headRight.appendChild(el('span', `${bCls} seat-status-badge`, bLbl));
        }
      } else {
        card.title = '';
        if (card.dataset) card.dataset.pingMs = '';
        const [bCls, bLbl] = badgeMap[seat.role] || badgeMap.empty;
        headRight.appendChild(el('span', `${bCls} seat-status-badge`, bLbl));
      }
      return { tooltip: seatPingTooltip, pingVal: seatPingVal };
    };

    const existingCards = Array.from(grid.children || []);
    const mountCard = (idx, card) => {
      const existing = existingCards[idx];
      if (existing && existing.parentNode === grid) {
        if (existing !== card) grid.replaceChild(card, existing);
      } else {
        grid.appendChild(card);
      }
    };

    SEAT_META.forEach((meta, idx) => {
      const seat = state.lobby.seats[idx] || { role: 'open' };
      const customHex = sanitizeCustomColorHex(state.lobby.customColors[idx]);
      if (seat.role === 'you' || seat.role === 'human') humanCount++;
      else if (seat.role.startsWith('bot-')) botCount++;
      else if (seat.role === 'open') openCount++;

      const isHostSeat = (seat.role === 'you' || seat.role === 'human') && (isConnected ? Boolean(seat.isLeader) : seat.role === 'you');
      const cardCls = `seat-card ${meta.cls}${seat.role === 'empty' || seat.role === 'open' ? ' is-empty' : ''}${isHostSeat ? ' is-host' : ''}`;
      const mode = seat.role === 'human' ? 'human' : (!isLeader ? 'readonly' : 'select');
      const existing = existingCards[idx];

      // Reuse existing select-mode seat card in place so active <select> keeps focus & never closes
      // its dropdown on background room updates while badges/summary/options update immediately.
      if (
        mode === 'select' &&
        existing &&
        existing.parentNode === grid &&
        existing.dataset &&
        existing.dataset.seat === String(idx) &&
        existing.dataset.mode === 'select'
      ) {
        existing.className = `${cardCls}${seat.role === 'you' && chatPlusCtrl ? ' has-player-menu' : ''}`;
        const colonyNameEl = existing.querySelector ? existing.querySelector('.seat-colony-name') : null;
        if (colonyNameEl) colonyNameEl.textContent = getSeatColonyName(idx);
        const hexTagEl = existing.querySelector ? existing.querySelector('.seat-custom-hex') : null;
        if (hexTagEl) {
          hexTagEl.className = `seat-custom-hex${customHex ? '' : ' hidden'}`;
          hexTagEl.textContent = customHex ? customHex.toUpperCase() : '';
        }
        const headRightEl = existing.querySelector ? existing.querySelector('.seat-head-right') : null;
        if (headRightEl) {
          populateHeadRight(headRightEl, existing, idx, seat, isHostSeat);
        }
        const sel = existing.querySelector ? existing.querySelector('select.ui-select') : null;
        if (sel) {
          sel.setAttribute('aria-label', `${getSeatColonyName(idx)} occupant`);
          const youOpt = sel.querySelector ? sel.querySelector('option[value="you"]') : null;
          if (youOpt) {
            const nextYouLabel = `${playerName} (You)`;
            if (youOpt.textContent !== nextYouLabel) youOpt.textContent = nextYouLabel;
          }
          if (sel.value !== seat.role) {
            if (force || typeof document === 'undefined' || document.activeElement !== sel) {
              sel.value = seat.role;
            } else {
              seatCardsDeferred = true;
              if (seatCardsDeferredEl !== sel) {
                seatCardsDeferredEl = sel;
                const onBlur = () => {
                  sel.removeEventListener('blur', onBlur);
                  setTimeout(flushDeferredSeatCards, 0);
                };
                sel.addEventListener('blur', onBlur);
              }
            }
          }
        }
        const controlRowEl = existing.querySelector ? existing.querySelector('.seat-controls-row') : null;
        const oldColorBar = controlRowEl && controlRowEl.querySelector ? controlRowEl.querySelector('.seat-color-bar') : null;
        if (controlRowEl) {
          const nextColorBar = buildSeatColorControlBar(idx, isLeader);
          if (oldColorBar && oldColorBar.parentNode === controlRowEl) {
            controlRowEl.replaceChild(nextColorBar, oldColorBar);
          } else {
            controlRowEl.appendChild(nextColorBar);
          }
        }
        applySeatCardAccentStyle(existing, idx);
        return;
      }

      const card = el('div', cardCls);
      card.dataset.seat = String(idx);
      card.dataset.mode = mode;

      const head = el('div', 'seat-head');
      const colorWrap = el('div', 'seat-color');
      colorWrap.appendChild(el('span', `swatch ${meta.swatch}`));
      colorWrap.appendChild(el('span', 'seat-colony-name', getSeatColonyName(idx)));
      const hexTag = el('span', `seat-custom-hex${customHex ? '' : ' hidden'}`, customHex ? customHex.toUpperCase() : '');
      colorWrap.appendChild(hexTag);
      head.appendChild(colorWrap);

      const headRight = el('div', 'seat-head-right');
      const seatPingInfo = populateHeadRight(headRight, card, idx, seat, isHostSeat);
      const seatPingTooltip = seatPingInfo && typeof seatPingInfo === 'object' ? seatPingInfo.tooltip : (seatPingInfo || '');
      const seatPingVal = seatPingInfo && typeof seatPingInfo === 'object' ? seatPingInfo.pingVal : null;
      head.appendChild(headRight);
      card.appendChild(head);

      const controlRow = el('div', 'seat-controls-row');
      const colorBar = buildSeatColorControlBar(idx, isLeader);

      // Occupied by another online human player
      if (mode === 'human') {
        const occupantName = seat.name || 'Player';
        const client = state.lobbyClient;
        const guard = isLeader && client && client.canAct() ? client.guardNow() : null;
        const seatPlayerInfo = {
          onSeatAction(action) {
            // The menu can outlive a room update or a leadership change.
            if (guard === null || client !== state.lobbyClient || !client.canAct() ||
                !client.isLeader() || client.guardNow() !== guard) return;
            const from = state.lobby.youSeat;
            if (action === 'lobby-swap' && client.move(from, idx, guard)) {
              swapCustomColors(from, idx);
              broadcastRoomColors();
            } else if (action === 'lobby-host') {
              client.transferLeader(idx, guard);
            } else if (action === 'lobby-kick') {
              client.remove(idx, guard);
            }
          },
          name: occupantName,
          state: 'wait',
          detail: 'In your lobby',
          isLobbySeat: true,
          seatIndex: idx,
          pingMs: seatPingVal,
        };
        card.classList.add('has-player-menu');
        card.addEventListener('contextmenu', (ev) => {
          if (chatPlusCtrl) {
            ev.preventDefault();
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu(seatPlayerInfo, ev);
          }
        });

        const bar = el('div', 'seat-occupant-bar');
        const nameSpan = el('span', 'seat-occupant-name');
        appendNameWithTagSafe(nameSpan, occupantName, '');
        nameSpan.title = seatPingTooltip ? `${seatPingTooltip} \u00b7 Right-click for options` : 'Right-click for player options';
        bar.appendChild(nameSpan);

        if (chatPlusCtrl) {
          const menuBtn = el('button', 'seat-mini-btn', '\u22ef');
          menuBtn.type = 'button';
          menuBtn.title = `Player actions for ${occupantName}`;
          menuBtn.setAttribute('aria-label', `Player actions for ${occupantName}`);
          menuBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu(seatPlayerInfo, menuBtn);
          });
          bar.appendChild(menuBtn);
        }

        controlRow.appendChild(bar);
        controlRow.appendChild(colorBar);
        card.appendChild(controlRow);
        applySeatCardAccentStyle(card, idx);
        mountCard(idx, card);
        return;
      }

      // Non-leader guest sees read-only occupant summary + read-only color bar for all seats
      if (mode === 'readonly') {
        if (seat.role === 'you' && chatPlusCtrl) {
          const selfSeatName = seat.name || playerName;
          card.classList.add('has-player-menu');
          card.addEventListener('contextmenu', (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu({ name: selfSeatName, state: 'wait', detail: 'In your lobby (You)', isLobbySeat: true, seatIndex: idx, pingMs: seatPingVal }, ev);
          });
        }
        const labelMap = {
          you: `${seat.name || playerName} (You)`,
          open: 'Open Seat (Online Player)',
          'bot-easy': 'Bot (Easy)',
          'bot-medium': 'Bot (Medium)',
          'bot-hard': 'Bot (Hard)',
          empty: 'None',
        };
        const bar = el('div', 'seat-occupant-bar');
        const nameSpan = el('span', 'seat-occupant-name');
        if (seat.role === 'you') {
          appendNameWithTagSafe(nameSpan, seat.name || playerName, '');
          nameSpan.appendChild(document.createTextNode(' (You)'));
        } else {
          nameSpan.textContent = labelMap[seat.role] || 'None';
        }
        if (seatPingTooltip) nameSpan.title = seatPingTooltip;
        bar.appendChild(nameSpan);
        controlRow.appendChild(bar);
        controlRow.appendChild(colorBar);
        card.appendChild(controlRow);
        applySeatCardAccentStyle(card, idx);
        mountCard(idx, card);
        return;
      }

      // Select mode (leader editing this seat)
      if (seat.role === 'you' && chatPlusCtrl) {
        card.classList.add('has-player-menu');
      }
      card.addEventListener('contextmenu', (ev) => {
        const curSeat = state.lobby.seats[idx];
        if (!curSeat || curSeat.role !== 'you' || !chatPlusCtrl) return;
        ev.preventDefault();
        ev.stopPropagation();
        const selfSeatName = curSeat.name || getActivePlayDisplayName();
        const rawDatasetPing = card.dataset && card.dataset.pingMs !== '' ? Number(card.dataset.pingMs) : null;
        const selfSeatPing = normalizePingMs(rawDatasetPing !== null ? rawDatasetPing : state.myPingMs);
        chatPlusCtrl.openPlayerMenu({ name: selfSeatName, state: 'wait', detail: 'In your lobby (You)', isLobbySeat: true, seatIndex: idx, pingMs: selfSeatPing }, ev);
      });

      const sel = el('select', 'ui-select');
      sel.dataset.seatSelect = String(idx);
      sel.setAttribute('aria-label', `${getSeatColonyName(idx)} occupant`);
      if (typeof trackSelectInputModality === 'function') trackSelectInputModality(sel);
      const options = [
        { value: 'you', label: `${playerName} (You)` },
        { value: 'open', label: 'Open Seat (Online Player)' },
        { value: 'bot-easy', label: 'Bot (Easy)' },
        { value: 'bot-medium', label: 'Bot (Medium)' },
        { value: 'bot-hard', label: 'Bot (Hard)' },
        { value: 'empty', label: 'None' },
      ];
      for (const opt of options) {
        const o = el('option', '', opt.label);
        o.value = opt.value;
        if (seat.role === opt.value) o.selected = true;
        sel.appendChild(o);
      }
      sel.value = seat.role;

      // Always read live state.lobby.* inside the listener (never stale render-time closures!)
      sel.addEventListener('change', () => {
        const nextVal = sel.value;
        const curSeat = state.lobby.seats[idx] || { role: 'open' };
        const connectedNow = Boolean(state.lobby.connected && state.lobbyClient && state.lobbyClient.canAct());
        const leaderNow = !state.lobby.connected || state.lobby.isLeader;
        const keepKeyboardFocus = Boolean(sel._antsLastNavWasKeyboard);
        if (!keepKeyboardFocus && typeof sel.blur === 'function') {
          sel.blur();
        }
        const renderOpts = { force: true, restoreFocusSeat: keepKeyboardFocus ? idx : null };
        if (!leaderNow) {
          renderSeatCards(renderOpts);
          return;
        }
        if (connectedNow) {
          if (nextVal === 'you') {
            const ok = state.lobbyClient.move(state.lobby.youSeat, idx, state.lobbyClient.guardNow());
            if (ok) {
              swapCustomColors(state.lobby.youSeat, idx);
              swapPendingPlanSeats(state.lobby.youSeat, idx);
              if (typeof sel.blur === 'function') sel.blur();
            } else {
              renderSeatCards(renderOpts);
            }
            return;
          }
          if (curSeat.role === 'you') {
            const targetSeat = state.lobby.seats.findIndex((s, i) => i !== idx && s && s.role !== 'human');
            if (targetSeat >= 0) {
              const ok = state.lobbyClient.move(idx, targetSeat, state.lobbyClient.guardNow());
              if (ok) {
                swapCustomColors(idx, targetSeat);
                swapPendingPlanSeats(idx, targetSeat);
                if (typeof sel.blur === 'function') sel.blur();
              } else {
                renderSeatCards(renderOpts);
              }
            } else {
              renderSeatCards(renderOpts);
            }
            return;
          }
          state.lobby.seats[idx] = { ...curSeat, role: nextVal };
          maskLobbySeatTeams();
          pushLobbyPlan();
          if (typeof syncLobbyRuleSelects === 'function') syncLobbyRuleSelects();
          renderSeatCards(renderOpts);
          renderCustomTeamsBar();
          updateLaunchSummary();
          return;
        }

        // Offline local seat editing
        const prevRole = curSeat.role;
        if (nextVal === 'you') {
          state.lobby.seats.forEach((s, otherIdx) => {
            if (otherIdx !== idx && s && s.role === 'you') {
              state.lobby.seats[otherIdx] = { ...s, role: prevRole && prevRole !== 'you' ? prevRole : 'open' };
            }
          });
        } else if (curSeat.role === 'you') {
          const fallbackIdx = idx === 0 ? 1 : 0;
          const fb = state.lobby.seats[fallbackIdx] || { role: 'open' };
          state.lobby.seats[fallbackIdx] = { ...fb, role: 'you' };
        }
        state.lobby.seats[idx] = { ...curSeat, role: nextVal };
        maskLobbySeatTeams();
        if (typeof syncLobbyRuleSelects === 'function') syncLobbyRuleSelects();
        renderSeatCards(renderOpts);
        renderCustomTeamsBar();
        updateLaunchSummary();
      });

      controlRow.appendChild(sel);
      controlRow.appendChild(colorBar);
      card.appendChild(controlRow);
      applySeatCardAccentStyle(card, idx);
      mountCard(idx, card);
    });

    while (grid.children && grid.children.length > SEAT_META.length) {
      grid.removeChild(grid.children[grid.children.length - 1]);
    }

    const parts = [`${humanCount} Human${humanCount === 1 ? '' : 's'}`];
    if (botCount > 0) parts.push(`${botCount} Bot${botCount === 1 ? '' : 's'}`);
    if (openCount > 0) parts.push(`${openCount} Open`);
    $('seatSummaryNote').textContent = parts.join(' \u00b7 ');
    if (restoreFocusSeat !== null && grid) {
      const nextSel = grid.querySelector(`select[data-seat-select="${restoreFocusSeat}"]`);
      if (nextSel && typeof nextSel.focus === 'function') {
        nextSel._antsLastNavWasKeyboard = true;
        nextSel.focus();
      }
    }
  }

  function getSelectedMapMetadata() {
    const raw = findMapInCatalog(state.lobby.selectedMapName);
    const catalog = window.AntsMapCatalog;
    if (raw && catalog && typeof catalog.normalizeMapEntry === 'function') {
      const norm = catalog.normalizeMapEntry(raw);
      if (norm) return norm;
    }
    if (raw) return raw;
    const file = state.lobby.selectedMapName || 'TREASURE.LVL';
    return {
      file,
      name: file,
      displayName: formatMapLabel(file),
      category: 'official',
      original: true,
      width: 0,
      height: 0,
      sizeTier: 'unknown',
      players: 4,
      minutes: 0,
      plays: 0,
      maker: '',
      description: '',
      online: true,
      onlineWhy: '',
      heavy: false,
      thumb: '',
      previewPath: '',
    };
  }

  const warmedThumbHashes = new Set();

  function warmMapThumbCache(map) {
    if (!platform.isElectron || typeof platform.cacheMapThumb !== 'function') return;
    if (!map || typeof map !== 'object') return;
    const file = typeof map.file === 'string' ? map.file : typeof map.name === 'string' ? map.name : '';
    const hash = typeof map.hash === 'string' ? map.hash.trim().toLowerCase() : '';
    if (!file || !/^[0-9a-f]{16}$/.test(hash) || /^0{16}$/.test(hash)) return;
    if (typeof map.previewPath === 'string' && /^file:\/\//i.test(map.previewPath)) return;
    if (warmedThumbHashes.has(hash)) return;
    if (warmedThumbHashes.size >= 512) warmedThumbHashes.clear();
    warmedThumbHashes.add(hash);
    platform.cacheMapThumb(file, hash).then((res) => {
      if (res && res.ok && typeof res.fileUrl === 'string' && res.fileUrl) {
        const found = findMapInCatalog(file);
        if (found) found.previewPath = res.fileUrl;
      }
    }).catch(() => {});
  }

  function renderSelectedMapCard() {
    const card = $('lobbySelectedMapCard');
    if (!card) return;
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const map = getSelectedMapMetadata();
    const catalog = window.AntsMapCatalog;

    card.classList.toggle('is-interactive', isLeader);
    card.classList.toggle('is-readonly', !isLeader);
    card.setAttribute('tabindex', isLeader ? '0' : '-1');
    card.setAttribute('aria-label', isLeader ? `Selected map ${map.displayName}. Click to change map.` : `Selected map ${map.displayName}. Host chooses the map.`);

    const openBtn = $('btnOpenMapPicker');
    const openLbl = $('btnOpenMapPickerLabel');
    const rated = state.lobby.roomTitle === 'Rated Bot Challenge';
    if (openBtn) openBtn.classList.toggle('hidden', rated);
    if (openLbl) openLbl.textContent = isLeader ? 'Change Map' : 'Browse Maps';
    if (openBtn) openBtn.title = isLeader ? 'Open map picker' : 'Browse available maps (read-only)';

    const randBtn = $('btnQuickRandomMap');
    if (randBtn) {
      randBtn.classList.toggle('hidden', !isLeader || rated);
      randBtn.disabled = !isLeader || state.maps.length <= 1;
    }
    const guestHint = $('lobbyMapGuestHint');
    if (guestHint) guestHint.classList.toggle('hidden', isLeader);

    const titleEl = $('lobbySelectedMapTitle');
    if (titleEl) {
      titleEl.textContent = map.displayName || formatMapLabel(map.file);
      titleEl.title = map.file || '';
    }

    const catEl = $('lobbySelectedMapCatBadge');
    if (catEl) {
      const cat = map.category === 'official' ? 'official' : map.category === 'approved' ? 'approved' : 'community';
      catEl.className = `selected-map-cat-badge is-${cat}`;
      catEl.textContent = cat === 'official' ? 'Official' : cat === 'approved' ? 'Approved' : 'Community';
    }

    const playsEl = $('lobbySelectedMapPlaysBadge');
    if (playsEl) {
      const plays = typeof map.plays === 'number' && Number.isFinite(map.plays) ? Math.max(0, Math.floor(map.plays)) : 0;
      playsEl.className = plays >= 10
        ? 'selected-map-plays-badge is-hot'
        : plays > 0
          ? 'selected-map-plays-badge is-played'
          : 'selected-map-plays-badge';
      const playsText = catalog && typeof catalog.formatPlaysLabel === 'function'
        ? catalog.formatPlaysLabel(plays)
        : (plays === 1 ? '1 play' : `${plays} plays`);
      playsEl.textContent = `\u25b6 ${playsText}`;
    }

    const warnEl = $('lobbySelectedMapWarnBadge');
    if (warnEl) {
      if (map.online === false) {
        warnEl.textContent = 'Offline Only';
        warnEl.title = map.onlineWhy ? `Not eligible for online rooms (${map.onlineWhy})` : 'Offline only';
        warnEl.classList.remove('hidden');
      } else if (map.heavy) {
        warnEl.textContent = 'Heavy';
        warnEl.title = 'High starting ant count';
        warnEl.classList.remove('hidden');
      } else {
        warnEl.textContent = '';
        warnEl.classList.add('hidden');
      }
    }

    const specsEl = $('lobbySelectedMapSpecs');
    if (specsEl) {
      clearNode(specsEl);
      const tierLabel = catalog && typeof catalog.sizeTierLabel === 'function'
        ? catalog.sizeTierLabel(map.sizeTier)
        : '';
      if (map.width > 0 && map.height > 0) {
        const dimLabel = tierLabel && tierLabel !== 'Unknown'
          ? `${map.width}\u00d7${map.height} \u00b7 ${tierLabel}`
          : `${map.width}\u00d7${map.height}`;
        specsEl.appendChild(el('span', 'selected-map-spec-pill', dimLabel));
      } else if (tierLabel && tierLabel !== 'Unknown') {
        specsEl.appendChild(el('span', 'selected-map-spec-pill', tierLabel));
      }
      if (map.players > 0) {
        specsEl.appendChild(el('span', 'selected-map-spec-pill', `${map.players}P`));
      }
      if (map.minutes > 0) {
        specsEl.appendChild(el('span', 'selected-map-spec-pill', `${map.minutes} min`));
      }
      if (map.maker) {
        specsEl.appendChild(el('span', 'selected-map-spec-pill is-maker', `by ${map.maker}`));
      }
    }

    const descEl = $('lobbySelectedMapDesc');
    if (descEl) {
      const desc = typeof map.description === 'string' ? map.description.trim() : '';
      if (desc) {
        descEl.textContent = desc;
        descEl.title = desc;
        descEl.classList.remove('hidden');
      } else {
        descEl.textContent = '';
        descEl.classList.add('hidden');
      }
    }

    const img = $('lobbySelectedMapImg');
    const fb = $('lobbySelectedMapFallback');
    const fbInit = $('lobbySelectedMapInitials');
    const fbDims = $('lobbySelectedMapDimsFb');
    if (img && fb) {
      const cleanName = String(map.displayName || map.file || '??').replace(/[^A-Za-z0-9 ]+/g, ' ').trim();
      const parts = cleanName.split(/\s+/).filter(Boolean);
      const initials = parts.length >= 2 ? (parts[0][0] + parts[1][0]).toUpperCase() : (cleanName.slice(0, 2).toUpperCase() || '??');
      if (fbInit) fbInit.textContent = initials;
      if (fbDims) fbDims.textContent = map.width > 0 && map.height > 0 ? `${map.width}\u00d7${map.height}` : '';

      const seq = ++state.selectedMapImgSeq;
      const primarySrc = toImageSrc(map.previewPath, map.file || map.name);
      const fallbackSrc = toFallbackImageSrc(map.thumb, map.file || map.name);
      const initialSrc = primarySrc || fallbackSrc;

      if (!initialSrc) {
        img.classList.add('hidden');
        fb.classList.remove('hidden');
      } else {
        let triedFallback = initialSrc === fallbackSrc;
        img.onload = () => {
          if (seq !== state.selectedMapImgSeq) return;
          img.classList.remove('hidden');
          fb.classList.add('hidden');
        };
        img.onerror = () => {
          if (seq !== state.selectedMapImgSeq) return;
          if (!triedFallback && fallbackSrc && fallbackSrc !== initialSrc) {
            triedFallback = true;
            img.src = fallbackSrc;
            return;
          }
          img.classList.add('hidden');
          fb.classList.remove('hidden');
        };
        img.alt = map.displayName || formatMapLabel(map.file);
        img.classList.remove('hidden');
        fb.classList.add('hidden');
        if (img.getAttribute('src') !== initialSrc) {
          img.src = initialSrc;
        }
      }
      warmMapThumbCache(map);
    }
  }

  function openMapPickerModal() {
    if (state.lobby.roomTitle === challengeTitle) return showToast('Choose TREASURE or ISLANDS in the challenge controls.');
    const modal = $('mapPickerModal');
    if (!modal) return;
    closeColorPopover();

    const isLeader = !state.lobby.connected || state.lobby.isLeader;
    const titleEl = $('mapPickerModalTitle');
    const subEl = $('mapPickerModalSubtitle');
    if (titleEl) titleEl.textContent = isLeader ? 'Choose Map' : 'Browse Maps';
    if (subEl) {
      subEl.textContent = isLeader
        ? 'Select a map to update your lobby and close automatically'
        : 'Host controls map selection \u2014 browsing catalog in read-only mode';
    }

    const picker = ensureMapPicker();
    if (picker) {
      picker.setDisabled(!isLeader);
      picker.setSelected(state.lobby.selectedMapName);
    }

    if (!modal.open) {
      if (typeof modal.showModal === 'function') {
        modal.showModal();
      } else {
        modal.setAttribute('open', '');
      }
    }

    if (picker && typeof picker.focusSearch === 'function' && window.innerWidth > 960) {
      requestAnimationFrame(() => picker.focusSearch());
    }
  }

  function closeMapPickerModal() {
    const modal = $('mapPickerModal');
    if (!modal) return;
    if (modal.open) {
      if (typeof modal.close === 'function') modal.close();
      else modal.removeAttribute('open');
    }
  }

  function pickQuickRandomMap() {
    if (state.lobby.roomTitle === challengeTitle) return showToast('Choose TREASURE or ISLANDS in the challenge controls.');
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    if (!isLeader || !state.maps.length) return;
    const currentKey = String(state.lobby.selectedMapName || '').toLowerCase();
    let pool = isConnected ? state.maps.filter((m) => m && m.online !== false) : state.maps.slice();
    if (!pool.length) pool = state.maps.slice();
    const others = pool.length > 1
      ? pool.filter((m) => String(m.file || m.name || '').toLowerCase() !== currentKey)
      : pool;
    const chosen = others[Math.floor(Math.random() * others.length)] || pool[0];
    if (!chosen) return;
    const nextFile = chosen.file || chosen.name;
    if (!nextFile) return;
    state.lobby.selectedMapName = nextFile;
    if (state.mapPickerCtrl) state.mapPickerCtrl.setSelected(nextFile);
    pushLobbyPlan({ map: nextFile });
    renderSelectedMapCard();
    updateLaunchSummary();
    sendHubPresence();
    showToast(`Map set to ${chosen.displayName || formatMapLabel(nextFile)}`);
  }

  function ensureMapPicker() {
    if (state.mapPickerCtrl) return state.mapPickerCtrl;
    const mount = $('mapPickerMount');
    if (!mount || !window.AntsMapPicker || typeof window.AntsMapPicker.create !== 'function') {
      return null;
    }
    state.mapPickerCtrl = window.AntsMapPicker.create({
      container: mount,
      getImageSrc: (map) => toImageSrc(map && map.previewPath, map && (map.file || map.name)),
      getFallbackImageSrc: (map) => toFallbackImageSrc(map && map.thumb, map && (map.file || map.name)),
      onSelect: (map) => {
        if (!map || state.lobby.roomTitle === challengeTitle) return;
        const isLeader = !state.lobby.connected || state.lobby.isLeader;
        if (!isLeader) return;
        const nextFile = map.file || map.name;
        if (!nextFile) return;
        state.lobby.selectedMapName = nextFile;
        pushLobbyPlan({ map: nextFile });
        renderSelectedMapCard();
        updateLaunchSummary();
        sendHubPresence();
        closeMapPickerModal();
      },
    });
    return state.mapPickerCtrl;
  }

  function syncMapPickerCatalog() {
    const countLabel = `${state.maps.length} ${state.maps.length === 1 ? 'map' : 'maps'}`;
    const badge = $('mapCatalogCountBadge');
    if (badge) badge.textContent = countLabel;
    const lobbyBadge = $('lobbyMapCountBadge');
    if (lobbyBadge) lobbyBadge.textContent = countLabel;
    const picker = ensureMapPicker();
    if (picker) {
      picker.setMaps(state.maps);
    }
    if (!findMapInCatalog(state.lobby.selectedMapName) && state.maps.length > 0) {
      state.lobby.selectedMapName = state.maps[0].file || state.maps[0].name;
    }
    if (picker) picker.setSelected(state.lobby.selectedMapName);
    renderSelectedMapCard();
  }

  async function refreshMapCatalog() {
    try {
      const maps = await platform.listMaps();
      if (Array.isArray(maps) && maps.length > 0) {
        state.maps = maps;
        state.lastMapsRefreshAt = Date.now();
        syncMapPickerCatalog();
        updateLaunchSummary();
      }
    } catch (_err) {}
  }

  function renderMapPicker() {
    const picker = ensureMapPicker();
    if (!picker) return;
    const isLeader = !state.lobby.connected || state.lobby.isLeader;
    if (state.maps.length > 0 && !findMapInCatalog(state.lobby.selectedMapName)) {
      state.lobby.selectedMapName = state.maps[0].file || state.maps[0].name;
    }
    picker.setDisabled(!isLeader);
    picker.setSelected(state.lobby.selectedMapName);
  }

  function updateLaunchSummary() {
    if (typeof renderChallenge === 'function') renderChallenge();
    const lightLabel = LIGHTING_LABELS[state.lobby.lighting] || 'Daylight';
    const fogPart = state.lobby.fog ? ' \u00b7 Fog of War' : '';
    const dispLabel = state.settings.displayMode === 'windowed' ? `Windowed ${state.settings.resolution}` : 'Fullscreen';
    $('launchSummaryText').textContent = dispLabel;
    $('launchSummaryText').title = `${lightLabel}${fogPart} \u00b7 ${dispLabel}`;

    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const startBtn = $('btnStartGame');
    const readyBtn = $('btnLobbyReady');
    const readyLbl = $('lobbyReadyLabel');
    const readyPill = $('lobbyReadySummaryPill');
    const teamsApi = getTeamsApi();
    const readyInfo = teamsApi && typeof teamsApi.computeReadySummary === 'function'
      ? teamsApi.computeReadySummary(state.lobby.seats, isConnected, SEAT_META.map((_, i) => getSeatColorShortName(i)))
      : { totalGuests: 0, readyGuests: 0, waitingNames: [], allReady: true };

    if (readyPill) {
      if (isConnected && readyInfo.totalGuests > 0) {
        readyPill.classList.remove('hidden');
        readyPill.classList.toggle('all-ready', readyInfo.allReady);
        readyPill.classList.toggle('waiting', !readyInfo.allReady);
        readyPill.textContent = readyInfo.allReady
          ? `Ready: ${readyInfo.readyGuests} / ${readyInfo.totalGuests} \u2713`
          : `Ready: ${readyInfo.readyGuests} / ${readyInfo.totalGuests}`;
        readyPill.title = readyInfo.allReady
          ? 'All players are ready to launch'
          : `Waiting for: ${readyInfo.waitingNames.join(', ')}`;
      } else {
        readyPill.classList.add('hidden');
      }
    }

    const ownProtoMismatch = isConnected && typeof isOnlineProtocolMismatched === 'function' && isOnlineProtocolMismatched();
    const seatProtoMismatches = (isConnected && typeof getLobbySeatProtocolMismatches === 'function') ? getLobbySeatProtocolMismatches() : [];
    const anyProtoMismatch = ownProtoMismatch || seatProtoMismatches.length > 0;

    if (isConnected && !isLeader) {
      startBtn.classList.add('hidden');
      if (readyBtn) {
        const isReady = Boolean(state.lobby.ready);
        readyBtn.classList.remove('hidden');
        readyBtn.disabled = state.gameRunning || state.gameLaunching || state.lobby.starting || ownProtoMismatch;
        readyBtn.classList.toggle('is-ready', isReady);
        readyBtn.classList.toggle('is-nudged', !isReady && readyNudgeActive('guest'));
        if (typeof readyBtn.setAttribute === 'function') {
          readyBtn.setAttribute('aria-pressed', isReady ? 'true' : 'false');
        }
        readyBtn.title = ownProtoMismatch
          ? ((state.protocolGuard && state.protocolGuard.detail) || 'Update required before readying up')
          : (isReady ? 'Ready and waiting for host \u2014 click to unready' : 'Click to signal the host you are ready');
        if (readyLbl) readyLbl.textContent = isReady ? 'READY \u2713' : 'READY UP';
      }
      if (!state.gameRunning && !state.gameLaunching) {
        $('launchStatusBadge').textContent = ownProtoMismatch
          ? `Update required (${(state.protocolGuard && state.protocolGuard.shortBadge) || 'Protocol mismatch'})`
          : (state.lobby.ready ? 'Ready! Waiting for host to start...' : 'Click READY UP to signal host');
      }
    } else {
      startBtn.classList.remove('hidden');
      if (readyBtn) readyBtn.classList.add('hidden');
      let waitingNames = readyInfo.waitingNames.slice();
      if (waitingNames.length === 0 && isConnected && window.AntsLobbyNet && state.lobby.serverRoom) {
        const waitSeats = window.AntsLobbyNet.waitingFor(state.lobby.serverRoom);
        waitingNames = waitSeats.map((s) => (state.lobby.serverRoom.slots[s] && state.lobby.serverRoom.slots[s].name) || SEAT_META[s].name);
      }
      const needsNudge = isConnected && waitingNames.length > 0 && !anyProtoMismatch;
      startBtn.classList.toggle('needs-nudge', needsNudge);
      $('lobbyStartLabel').textContent = needsNudge ? 'NUDGE PLAYERS' : 'START GAME';
      startBtn.title = needsNudge ? `Remind ${waitingNames.join(', ')} to Ready Up` : '';
      const nowAllReady = Boolean(isConnected && isLeader && readyInfo.totalGuests > 0 && readyInfo.allReady && !anyProtoMismatch);
      if (nowAllReady && !state.lobby.wasAllGuestsReady) {
        if (chatPlusCtrl && typeof chatPlusCtrl.playAllReadyChime === 'function') {
          chatPlusCtrl.playAllReadyChime();
        }
        if (chatPlusCtrl && typeof chatPlusCtrl.notifyAttention === 'function') {
          chatPlusCtrl.notifyAttention('all_ready', 'All Players Ready!');
        }
      }
      state.lobby.wasAllGuestsReady = nowAllReady;

      startBtn.disabled =
        state.gameRunning ||
        state.gameLaunching ||
        state.lobby.starting ||
        state.lobby.connecting ||
        Boolean(state.lobby.returnRetryTimer) ||
        anyProtoMismatch;
      if (!state.gameRunning && !state.gameLaunching) {
        if (ownProtoMismatch) {
          $('launchStatusBadge').textContent = `Update required (${(state.protocolGuard && state.protocolGuard.shortBadge) || 'Protocol mismatch'})`;
        } else if (seatProtoMismatches.length > 0) {
          const names = seatProtoMismatches.map((m) => `${m.name} (v${m.peerProtocol})`).join(', ');
          $('launchStatusBadge').textContent = `Blocked \u2014 outdated client: ${names}`;
        } else {
          $('launchStatusBadge').textContent = waitingNames.length
            ? `Waiting for Ready: ${waitingNames.join(', ')}`
            : (isConnected && readyInfo.totalGuests > 0 ? 'All players Ready \u2014 click START GAME!' : 'Returns to lobby on exit');
        }
      }
    }
  }

  // ==================== GAME LAUNCH ACTIONS ====================
  async function launchFromLobby(launchOpts) {
    if (state.lobby.roomTitle && state.lobby.roomTitle === challengeTitle && !challengeReady()) {
      return showToast('Choose a rated setup and make sure all human seats are signed in.', true);
    }
    const NET = window.AntsLobbyNet;
    const mapObj = findMapInCatalog(state.lobby.selectedMapName);
    const mapArg = mapObj ? mapObj.file || mapObj.name : state.lobby.selectedMapName;

    let playerSeat = 0;
    let humanCount = 0;
    const bots = [];
    state.lobby.seats.forEach((seat, idx) => {
      if (seat.role === 'you') { playerSeat = idx; humanCount++; }
      else if (seat.role === 'human') humanCount++;
      else if (seat.role.startsWith('bot-')) bots.push({ seat: idx, level: seat.role.slice(4) });
    });

    // Connected to live server lobby over /ws
    if (state.lobbyClient && state.lobbyClient.canAct()) {
      if (typeof isOnlineProtocolMismatched === 'function' && isOnlineProtocolMismatched()) {
        showToast((state.protocolGuard && state.protocolGuard.detail) || 'Update required before starting online matches.', true);
        if (typeof focusProtocolMismatchBanner === 'function') focusProtocolMismatchBanner();
        return;
      }
      const seatMismatches = typeof getLobbySeatProtocolMismatches === 'function' ? getLobbySeatProtocolMismatches() : [];
      if (seatMismatches.length > 0) {
        const summary = seatMismatches.map((m) => `${m.name} (Protocol v${m.peerProtocol})`).join(', ');
        showToast(`Cannot start — outdated client in lobby: ${summary}.`, true);
        return;
      }
      if (!state.lobbyClient.isLeader()) {
        showToast('Only the lobby leader can start the match.', true);
        return;
      }
      // A room update can arrive before the seat controls have caught up.
      // Never leave a server room for local practice while its plan has bots.
      const plan = state.lobby.pendingPlan?.kinds || state.lobby.serverRoom?.plan;
      const plannedBots = Array.isArray(plan) && NET?.PLAN
        ? plan.filter(kind => [NET.PLAN.Easy, NET.PLAN.Medium, NET.PLAN.Hard].includes(kind)).length
        : 0;
      const totalPlayers = humanCount + Math.max(bots.length, plannedBots);
      if (totalPlayers >= 1) {
        if (NET && state.lobby.serverRoom) {
          const unready = NET.waitingFor(state.lobby.serverRoom);
          if (unready.length > 0) {
            const names = unready.map((s) => (state.lobby.serverRoom.slots[s] && state.lobby.serverRoom.slots[s].name) || SEAT_META[s].name);
            const nudge = sendReadyNudge(names);
            const note = nudge === 'sent' ? ' They have been nudged.' : nudge === 'throttled' ? ' (Nudged a moment ago.)' : '';
            markReadyNudge('host');
            showToast(`Waiting for ${names.join(', ')} to Ready up.${note}`, true);
            return;
          }
        }
        if (totalPlayers >= 3 && typeof maybeOpenFfaStartConfirmModal === 'function' && maybeOpenFfaStartConfirmModal(launchOpts)) {
          return;
        }
        if (state.lobby.pendingPlan && state.lobby.pendingPlan.needsSend) {
          if (state.planSyncTimer) {
            clearTimeout(state.planSyncTimer);
            state.planSyncTimer = null;
          }
          const flushed = pushLobbyPlan(state.lobby.pendingPlan);
          if (!flushed) {
            state.lobby.startAfterPlanSync = true;
            showToast('Syncing lobby settings before starting...');
            return;
          }
        }
        state.lobby.startAfterPlanSync = false;
        const sent = state.lobbyClient.start();
        if (!sent) {
          showToast('Unable to start match right now — wait a moment and try again.', true);
        } else {
          appendRoomChatLine('System', 'Starting match for all players...', 'sys');
        }
        return;
      }

      // Single player with no bots/opponents: leave the online room and run a solo practice match locally.
      const launchTeamColors = state.lobby.customColors.slice();
      const soloMap = validHubMapFile(state.lobby.selectedMapName || '');
      const wasRunningBeforeSolo = state.gameRunning;
      const prevSoloLaunchKind = state.gameLaunchKind;
      const prevSoloMatchMeta = state.activeMatchMeta;
      state.lobby.lastMatchReturn = captureLobbyReturnSnapshot('online-solo', state.lobby.roomCode);
      if (!wasRunningBeforeSolo) {
        state.activeMatchMeta = { pub: false, solo: true, map: soloMap, slot: 0, n: null };
        state.gameLaunchKind = 'local';
      }
      closeColorPopover();
      disconnectLobbyClient('leave');
      if (!wasRunningBeforeSolo) {
        sendCustomPresence({ at: 'play', solo: true, map: soloMap }, true);
      }
      let soloRes = null;
      try {
        soloRes = await platform.launchGame({
          ...buildCommonDisplayLaunchOpts(),
          map: mapArg,
          player: playerSeat,
          alone: true,
          teams: 'ffa',
          gameMode: state.lobby.gameMode,
          fog: Boolean(state.lobby.fog), exploredStart: state.lobby.exploredStart,
          startCardSeconds: Number(state.lobby.countdown),
          lighting: state.lobby.lighting,
          teamColors: launchTeamColors,
          userInitiated: true,
        });
      } catch (err) {
        soloRes = { ok: false, error: err && err.message ? err.message : 'Failed to launch game.' };
      }
      if (!soloRes || !soloRes.ok) {
        state.lobby.starting = false;
        if (wasRunningBeforeSolo || (soloRes && soloRes.alreadyRunning)) {
          state.gameLaunchKind = prevSoloLaunchKind;
          state.activeMatchMeta = prevSoloMatchMeta;
        } else {
          state.gameRunning = false;
          state.gameLaunchKind = '';
          state.activeMatchMeta = null;
        }
        sendHubPresence(true);
        updateProfileHeader();
        updateLaunchSummary();
        syncActiveRoomBar();
        showToast((soloRes && soloRes.error) || 'Failed to launch game.', true);
      } else {
        showToast('Solo match launched!');
      }
      pollHubState();
      return;
    }

    // Never silently launch an offline solo match while an online room socket is connecting or reconnecting
    if (
      state.lobby.roomCode &&
      (state.lobbyClient || state.lobby.returnRetryTimer || state.lobby.connecting)
    ) {
      showToast('Reconnecting to lobby \u2014 wait a moment and try again.', true);
      return;
    }

    // Offline local solo / bots fallback
    if ((humanCount + bots.length) >= 3 && typeof maybeOpenFfaStartConfirmModal === 'function' && maybeOpenFfaStartConfirmModal(launchOpts)) {
      return;
    }
    const localMap = validHubMapFile(state.lobby.selectedMapName || '');
    const wasRunningBeforeLocal = state.gameRunning;
    const prevLocalLaunchKind = state.gameLaunchKind;
    const prevLocalMatchMeta = state.activeMatchMeta;
    state.lobby.lastMatchReturn = captureLobbyReturnSnapshot('local', state.lobby.roomCode);
    if (!wasRunningBeforeLocal) {
      state.activeMatchMeta = { pub: false, solo: true, map: localMap, slot: 0, n: null };
      state.gameLaunchKind = 'local';
    }
    closeColorPopover();
    const teamsApi = getTeamsApi();
    const activeForLaunch = getActiveSeatIndices();
    const localTeamsArg = teamsApi
      ? teamsApi.formatSeatTeamsCliArg(state.lobby.seatTeams, activeForLaunch)
      : 'ffa';
    const opts = {
      ...buildCommonDisplayLaunchOpts(),
      map: mapArg,
      player: playerSeat,
      startCardSeconds: Number(state.lobby.countdown),
      teams: localTeamsArg,
      gameMode: state.lobby.gameMode,
      fog: Boolean(state.lobby.fog), exploredStart: state.lobby.exploredStart,
      lighting: state.lobby.lighting,
      teamColors: state.lobby.customColors.slice(),
      userInitiated: true,
    };
    if (bots.length === 0) opts.alone = true;
    else opts.bots = bots;

    appendRoomChatLine('System', `Launching ${formatMapLabel(state.lobby.selectedMapName)}...`, 'sys');
    let res = null;
    try {
      res = await platform.launchGame(opts);
    } catch (err) {
      res = { ok: false, error: err && err.message ? err.message : 'Failed to launch game.' };
    }
    if (!res || !res.ok) {
      state.lobby.starting = false;
      if (wasRunningBeforeLocal || (res && res.alreadyRunning)) {
        state.gameLaunchKind = prevLocalLaunchKind;
        state.activeMatchMeta = prevLocalMatchMeta;
      } else {
        state.gameRunning = false;
        state.gameLaunchKind = '';
        state.activeMatchMeta = null;
      }
      sendHubPresence(true);
      updateProfileHeader();
      updateLaunchSummary();
      syncActiveRoomBar();
      showToast((res && res.error) || 'Failed to launch game.', true);
    } else {
      showToast('Match launched!');
    }
  }

  async function joinOnlineRoom(code, slotNumber, joinOpts) {
    const clean = String(code || '').trim().toLowerCase().replace(/\s+/g, '-');
    if (!clean) { showToast('Enter a room code to join.', true); return; }
    if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) {
      const locked = state.webTabGuard && state.webTabGuard.mode === 'locked_in_match';
      showToast(
        locked
          ? 'You already have an active match running in another tab \u2014 switch back to that tab to keep playing.'
          : 'Click Move Session Here first to join a room in this tab.',
        true
      );
      if (typeof focusDuplicateTabBanner === 'function') focusDuplicateTabBanner();
      return;
    }
    if (isOnlineProtocolMismatched()) {
      showToast((state.protocolGuard && state.protocolGuard.detail) || 'Update required before joining online rooms.', true);
      focusProtocolMismatchBanner();
      if (platform && platform.isElectron) {
        triggerUpdateCheck({ openSettings: false }).catch(() => {});
      }
      return;
    }
    const fromExternal = Boolean(joinOpts && joinOpts.fromExternal);
    const joinWsPath = joinOpts && typeof joinOpts.wsPath === 'string' ? joinOpts.wsPath : '';
    if (window.AntsLobbyNet) {
      openUnifiedLobby({
        visibility: 'invite',
        joinCode: clean,
        slotNumber: Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : (parseRoomSlotSafe(clean) || null),
        fromExternal,
        wsPath: joinWsPath,
      });
      return;
    }
    if (fromExternal && !platform.isElectron) {
      const ok = typeof window.confirm === 'function'
        ? window.confirm(`Launch Ants & Uncles to join room "${clean}"?`)
        : false;
      if (!ok) return;
    }
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
      room: clean,
      lighting: state.lobby.lighting,
      fromDeepLink: fromExternal,
      userInitiated: !fromExternal,
    });
    if (!res || !res.ok) showToast((res && res.error) || `Could not join room ${clean}.`, true);
    else showToast(`Joining room ${clean}...`);
  }

  function spectateLiveMatch(match) {
    if (!match || !match.id || !window.AntsLobbyPool.describeLiveMatchSpectate(match).spectatable) return;
    openViewer('spectate', match.id);
  }

  async function launchTutorial() {
    if (state.gameRunning) {
      showToast('A game instance is already running.', true);
      return;
    }
    closeColorPopover();
    const prevLaunchKind = state.gameLaunchKind;
    const prevActiveMatchMeta = state.activeMatchMeta;
    state.gameLaunchKind = 'tutorial';
    state.activeMatchMeta = { pub: false, solo: true, map: '', slot: 0, n: null };
    let res = null;
    try {
      res = await platform.launchGame({
        ...buildCommonDisplayLaunchOpts(),
        tutorial: true,
        userInitiated: true,
      });
    } catch (err) {
      res = { ok: false, error: err && err.message ? err.message : 'Failed to launch Interactive Tutorial.' };
    }
    if (!res || !res.ok) {
      if (state.gameRunning || (res && res.alreadyRunning)) {
        state.gameLaunchKind = prevLaunchKind;
        state.activeMatchMeta = prevActiveMatchMeta;
      } else {
        state.gameRunning = false;
        state.gameLaunchKind = '';
        state.activeMatchMeta = null;
      }
      sendHubPresence(true);
      showToast((res && res.error) || 'Failed to launch Interactive Tutorial.', true);
    } else if (platform.isElectron) {
      showToast('Interactive Tutorial launched!');
    }
  }

  // ==================== GLOBAL CHAT & ONLINE PLAYERS ====================
  function buildHubWsUrl() {
    return platform.normalizeServerUrl(state.settings.serverUrl).replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + '/hub/ws';
  }

  function applyWhoRowsMessage(msg) {
    const isInitialSnapshot = !state.whoInitialized || !(state.whoRowsById instanceof Map);
    const isFull = isInitialSnapshot || msg.full === true;
    const prevActive = state.whoRowsById instanceof Map ? state.whoRowsById : new Map();
    if (!(state.whoPendingLeaves instanceof Map)) {
      state.whoPendingLeaves = new Map();
    }
    if (isInitialSnapshot) {
      for (const pending of state.whoPendingLeaves.values()) {
        if (pending && pending.timer && typeof clearTimeout === 'function') clearTimeout(pending.timer);
      }
      state.whoPendingLeaves.clear();
      state.whoRowsById = new Map();
      state.whoKnownNames = new Map();
    } else if (isFull) {
      state.whoRowsById = new Map();
      if (!(state.whoKnownNames instanceof Map)) state.whoKnownNames = new Map();
    } else if (!(state.whoKnownNames instanceof Map)) {
      state.whoKnownNames = new Map();
    }
    const selfNameLower = String((state.discordUser && state.discordUser.name) || '').trim().toLowerCase();
    const nowMs = Date.now();
    const suppressNotices = isInitialSnapshot || msg.quiet === true || (typeof state.hubJoinSuppressUntilMs === 'number' && state.hubJoinSuppressUntilMs > nowMs);
    const leaveGraceMs = typeof LOBBY_LEAVE_GRACE_MS === 'number' ? LOBBY_LEAVE_GRACE_MS : 15000;

    const cancelPendingLeave = (key) => {
      const pending = state.whoPendingLeaves.get(key);
      if (pending) {
        if (pending.timer && typeof clearTimeout === 'function') clearTimeout(pending.timer);
        state.whoPendingLeaves.delete(key);
      }
      return pending || null;
    };

    const emitLeave = (leftName) => {
      if (!leftName || leftName.toLowerCase() === selfNameLower) return;
      if (typeof state.hubJoinSuppressUntilMs === 'number' && state.hubJoinSuppressUntilMs > Date.now()) return;
      appendGlobalChatLine('System', `${leftName} left the lobby.`, 'sys');
    };

    const scheduleGraceLeave = (key, leftName) => {
      if (!leftName || leftName.toLowerCase() === selfNameLower) return;
      if (state.whoPendingLeaves.has(key)) return;
      if (typeof setTimeout !== 'function' || leaveGraceMs <= 0) {
        state.whoKnownNames.delete(key);
        emitLeave(leftName);
        return;
      }
      const timer = setTimeout(() => {
        state.whoPendingLeaves.delete(key);
        if (state.whoRowsById instanceof Map && state.whoRowsById.has(key)) return;
        if (state.whoKnownNames instanceof Map) state.whoKnownNames.delete(key);
        emitLeave(leftName);
      }, leaveGraceMs);
      if (timer && typeof timer.unref === 'function') timer.unref();
      state.whoPendingLeaves.set(key, { name: leftName, timer });
    };

    if (Array.isArray(msg.gone)) {
      for (const id of msg.gone) {
        const prevRow = state.whoRowsById.get(id);
        state.whoRowsById.delete(id);
        const pending = cancelPendingLeave(id);
        const leftName = (pending && pending.name) || state.whoKnownNames.get(id);
        state.whoKnownNames.delete(id);
        if (
          !suppressNotices &&
          leftName &&
          !(prevRow && prevRow.guest) &&
          id !== state.myWhoRowId
        ) {
          emitLeave(leftName);
        }
      }
    }
    const seenKeys = isFull ? new Set() : null;
    if (Array.isArray(msg.rows)) {
      for (const row of msg.rows) {
        if (!row || typeof row !== 'object' || typeof row.name !== 'string') continue;
        const key = row.i !== undefined ? row.i : row.name.toLowerCase();
        if (seenKeys) seenKeys.add(key);
        const at = typeof row.at === 'string' ? row.at.toLowerCase() : 'look';
        const isGuest = row.guest === true || row.signed_in === false;
        if (at === 'away') {
          const prevRow = prevActive.get(key);
          const wasActive = Boolean(prevRow);
          state.whoRowsById.delete(key);
          if (!isInitialSnapshot && wasActive && !isGuest && !prevRow.guest && key !== state.myWhoRowId) {
            if (suppressNotices) {
              state.whoKnownNames.delete(key);
            } else {
              state.whoKnownNames.set(key, row.name);
              scheduleGraceLeave(key, row.name);
            }
          }
          continue;
        }
        cancelPendingLeave(key);
        const wasKnown = state.whoKnownNames.has(key);
        state.whoKnownNames.set(key, row.name);
        if (
          !suppressNotices &&
          !wasKnown &&
          !isGuest &&
          row.name.toLowerCase() !== selfNameLower &&
          key !== state.myWhoRowId
        ) {
          appendGlobalChatLine('System', `${row.name} joined the lobby.`, 'sys');
        }
        const rowPing = normalizePingMs(row.ping);
        state.whoRowsById.set(key, {
          ...(Number.isInteger(row.i) && row.i > 0 ? { rowId: row.i } : {}),
          name: row.name,
          ...(isGuest ? { guest: true } : {}),
          ...(!isGuest && typeof row.tag === 'string' && row.tag ? { tag: row.tag } : {}),
          role: isGuest ? 'none' : (row.role || (row.mod ? 'mod' : 'none')),
          at,
          state: at,
          ...(!isGuest ? (row.avatar ? { avatar: row.avatar } : row.pic ? { pic: row.pic } : {}) : {}),
          ...(!isGuest && typeof row.pub === 'boolean' ? { pub: row.pub } : {}),
          ...(row.priv === true ? { priv: true } : {}),
          ...(!isGuest && row.solo === true ? { solo: true } : {}),
          ...(!isGuest && typeof row.map === 'string' && row.map ? { map: row.map } : {}),
          ...(!isGuest && Number.isInteger(row.n) && row.n >= 0 && row.n <= 4 ? { n: row.n } : {}),
          ...(!isGuest && Number.isInteger(row.of) && row.of >= 1 && row.of <= 4 ? { of: row.of } : {}),
          ...(!isGuest && Number.isInteger(row.slot) && row.slot > 0 ? { slot: row.slot } : {}),
          ...(!isGuest && typeof row.code === 'string' && row.code ? { code: row.code } : {}),
          ...(typeof row.client === 'string' && row.client ? { client: row.client } : {}),
          ...(typeof row.client_ver === 'string' && row.client_ver ? { client_ver: row.client_ver } : {}),
          ...(Number.isInteger(row.proto) && row.proto >= 1 && row.proto <= 65535 ? { proto: row.proto } : {}),
          ...(rowPing !== null ? { ping: rowPing } : {}),
        });
      }
    }
    if (isFull && !isInitialSnapshot) {
      for (const [prevKey, prevRow] of prevActive.entries()) {
        if (seenKeys && seenKeys.has(prevKey)) continue;
        const pending = cancelPendingLeave(prevKey);
        const leftName = (pending && pending.name) || state.whoKnownNames.get(prevKey) || (prevRow && prevRow.name);
        state.whoKnownNames.delete(prevKey);
        if (
          !suppressNotices &&
          leftName &&
          !(prevRow && prevRow.guest) &&
          prevKey !== state.myWhoRowId
        ) {
          emitLeave(leftName);
        }
      }
    }
    state.whoInitialized = true;
    state.onlinePlayers = Array.from(state.whoRowsById.values());
    if (Array.isArray(msg.guests)) {
      state.onlineGuestRows = msg.guests
        .filter((g) => g && typeof g === 'object' && typeof g.h === 'string' && typeof g.name === 'string')
        .map((g) => ({
          h: g.h,
          name: g.name,
          ...(typeof g.client === 'string' && g.client ? { client: g.client } : {}),
          ...(typeof g.client_ver === 'string' && g.client_ver ? { client_ver: g.client_ver } : {}),
        }));
    } else if (isFull) {
      state.onlineGuestRows = [];
    }
    if (typeof msg.g === 'number') {
      state.onlineGuests = Math.max(0, Math.floor(msg.g));
    }
    if (typeof msg.n === 'number') {
      const listedGuests = state.onlinePlayers.reduce((acc, p) => acc + (p && p.guest ? 1 : 0), 0);
      const unlistedGuests = typeof msg.g === 'number' ? Math.max(0, state.onlineGuests - listedGuests) : 0;
      state.onlineCount = Math.max(state.onlinePlayers.length + unlistedGuests, msg.n);
      updateNavStats();
    }
    renderSidebarPlayers();
    if (state.activeView === 'lobby' && !state.colorPopover.el) renderSeatCards();
  }

  function describeHubError(code) {
    switch (String(code || '')) {
      case 'login': return 'Sign in to send messages.';
      case 'rate': return 'Slow down — you are sending messages too quickly.';
      case 'quota': return 'You reached your hourly or daily chat limit.';
      case 'muted': return 'You are currently muted in global chat.';
      case 'banned': return 'Your access to Ants & Uncles has been suspended.';
      case 'young': return 'Your account must be at least 7 days old to chat.';
      case 'long': return 'That message is too long.';
      case 'empty': return 'Cannot send an empty message.';
      case 'img': return 'You cannot post images in global chat right now.';
      case 'imgid': return 'That uploaded image expired or could not be used. Attach it again.';
      case 'power': return 'You do not have permission to run that command on that user.';
      case 'role': return 'Your Discord role could not be confirmed for that command.';
      case 'who': return 'Could not find that player.';
      case 'bad': return 'That command or request could not be completed.';
      default: return `Chat notice: ${code || 'not sent'}`;
    }
  }

  function describeHubOk(code) {
    switch (String(code || '')) {
      case 'noimages': return 'Image posting revoked for that player.';
      case 'images': return 'Image posting restored for that player.';
      case 'del': return 'Message deleted.';
      default: return `Done (${code || 'ok'}).`;
    }
  }

  function hydrateGlobalChat(history) {
    state.chatUnread = 0;
    state.mobileChatUnread = 0;
    state.chatScrollTop.global = null;
    if (Array.isArray(history)) {
      state.globalChatLines = [];
      $('chatCompactPreview').textContent = '';
      for (const h of history.slice(-50)) {
        if (!h || (typeof h.text !== 'string' && !(h.img && typeof h.img === 'object'))) continue;
        appendGlobalChatLine(
          h.who || h.name || 'Player', typeof h.text === 'string' ? h.text : '',
          h.sys ? 'sys' : h.mod ? 'gold' : '',
          typeof h.at === 'number' ? h.at * 1000 : Date.now(), true, h
        );
      }
    }
    updateChatDockVisibility();
    updateMobileTabBadges();
    renderGlobalChat(false);
    if (chatPlusCtrl) chatPlusCtrl.scrollFeedToBottom($('globalChatFeed'));
  }

  function appendGlobalChatLine(author, text, kind, tsMs, skipUnread, extra) {
    const resolvedMs = typeof tsMs === 'number' && Number.isFinite(tsMs) ? tsMs : Date.now();
    const meta = extra && typeof extra === 'object' ? extra : {};
    const rawReply = meta.replyTo && typeof meta.replyTo === 'object' ? meta.replyTo : null;
    const replyAuthor = rawReply && typeof rawReply.author === 'string' ? rawReply.author.trim().slice(0, 32) : '';
    const replyTo = replyAuthor
      ? {
          ...(Number.isInteger(rawReply.id) && rawReply.id > 0 ? { id: rawReply.id } : {}),
          author: replyAuthor,
          text: typeof rawReply.text === 'string' ? rawReply.text.slice(0, 140) : '',
        }
      : null;
    const entry = {
      id: Number.isInteger(meta.id) && meta.id > 0 ? meta.id : undefined,
      ts: formatTime(resolvedMs),
      tsMs: resolvedMs,
      author: String(author || 'System'),
      tag: typeof meta.tag === 'string' ? meta.tag : '',
      text: String(text || ''),
      kind: kind || '',
      role: meta.role || '',
      mod: Boolean(meta.mod),
      sys: Boolean(meta.sys || kind === 'sys'),
      emote: Boolean(meta.emote),
      replyTo,
      reactions: meta.reactions && typeof meta.reactions === 'object' ? meta.reactions : {},
      whisper: Boolean(meta.whisper),
      from: meta.from || '',
      to: meta.to || '',
      inviteCode: meta.inviteCode || '',
      img: meta.img && typeof meta.img === 'object' ? meta.img : null,
      k: typeof meta.k === 'string' ? meta.k : '',
      u: typeof meta.u === 'string' ? meta.u : '',
    };
    state.globalChatLines.push(entry);
    if (state.globalChatLines.length > MAX_CHAT_LINES) state.globalChatLines.shift();
    if (!skipUnread) {
      if (chatPlusCtrl) {
        if (entry.whisper) chatPlusCtrl.noteIncomingWhisper(entry.from, { inviteCode: entry.inviteCode });
        else chatPlusCtrl.noteIncomingLine(entry);
      }
      if (!state.chatExpanded || state.activeChatTab !== 'global') {
        state.chatUnread++;
        updateChatDockVisibility();
      }
      if (state.mobileTab !== 'chat') {
        state.mobileChatUnread++;
        updateMobileTabBadges();
      }
    }
    const previewBody = entry.img
      ? (entry.text ? `[Image] ${entry.text}` : '[Image]')
      : entry.text;
    const previewLabel = entry.whisper
      ? `Whisper (${entry.from || entry.author}): ${previewBody}`
      : `${entry.author}: ${previewBody}`;
    $('chatCompactPreview').textContent = previewLabel;
    // The welcome snapshot renders once after the entire batch is loaded.
    if (!skipUnread) renderGlobalChat(true);
  }

  function renderGlobalChat(hadNewMessage) {
    const feed = $('globalChatFeed');
    clearNode(feed);
    const lines = state.globalChatLines.length
      ? state.globalChatLines
      : [{ ts: formatTime(Date.now()), tsMs: Date.now(), author: 'System', text: 'Welcome to Ants & Uncles Global Chat. Type / for commands or @ to mention a player.', kind: 'sys', sys: true }];
    const knownNames = chatPlusCtrl ? chatPlusCtrl.getKnownNamesSnapshot() : [];
    let prevVisible = null;
    for (const line of lines) {
      if (chatPlusCtrl) {
        const row = chatPlusCtrl.renderMessageRow(line, prevVisible, { channel: 'global', knownNames });
        if (row) {
          feed.appendChild(row);
          prevVisible = line;
        }
      } else {
        const row = el('div', 'chat-line');
        row.appendChild(el('span', 'chat-ts', line.ts));
        const authorSpan = el('span', `chat-author ${line.kind || ''}`.trim());
        appendNameWithTagSafe(authorSpan, line.author, line.tag || '');
        row.appendChild(authorSpan);
        row.appendChild(el('span', 'chat-text', line.text));
        feed.appendChild(row);
      }
    }
    if (chatPlusCtrl) chatPlusCtrl.afterFeedRendered(feed, Boolean(hadNewMessage));
    else feed.scrollTop = feed.scrollHeight;
  }

  function clearGlobalChatStatusCountdown() {
    if (state.wsRetryStatusTimer) {
      clearInterval(state.wsRetryStatusTimer);
      state.wsRetryStatusTimer = null;
    }
  }

  function renderGlobalChatStatus(mode, nextRetryAt) {
    state.wsChatStatusMode = mode;
    const statusEl = $('globalChatStatus');
    if (!statusEl) return;
    clearGlobalChatStatusCountdown();
    const isRetryable = mode === 'reconnecting' || mode === 'offline';
    const isRoomTab = state.activeChatTab === 'room' && roomChatAvailable();
    statusEl.dataset.retryable = isRetryable ? '1' : '0';
    statusEl.style.cursor = isRetryable ? 'pointer' : '';
    if (isRetryable) {
      statusEl.setAttribute('role', 'button');
      statusEl.setAttribute('tabindex', '0');
      statusEl.title = 'Click to reconnect now';
    } else {
      statusEl.removeAttribute('role');
      statusEl.removeAttribute('tabindex');
      statusEl.title = '';
    }
    if (mode === 'connected') {
      statusEl.textContent = '';
      statusEl.classList.add('hidden');
      return;
    }
    statusEl.classList.toggle('hidden', isRoomTab);
    if (mode === 'connecting') {
      statusEl.textContent = 'Connecting...';
      return;
    }
    if (mode === 'paused') {
      statusEl.textContent = 'Paused \u00b7 Active in another tab';
      return;
    }
    const updateCountdown = () => {
      const remainMs = typeof nextRetryAt === 'number' && nextRetryAt > 0 ? Math.max(0, nextRetryAt - Date.now()) : 0;
      const remainSec = Math.ceil(remainMs / 1000);
      if (mode === 'offline') {
        statusEl.textContent = remainSec > 0 ? `Offline (${remainSec}s) · Retry` : 'Offline · Retry';
      } else {
        statusEl.textContent = remainSec > 0 ? `Reconnecting (${remainSec}s) · Retry` : 'Reconnecting... · Retry';
      }
    };
    updateCountdown();
    if (typeof nextRetryAt === 'number' && nextRetryAt > Date.now()) {
      state.wsRetryStatusTimer = setInterval(() => {
        if (state.wsConnected || !state.wsNextRetryAt) {
          clearGlobalChatStatusCountdown();
          return;
        }
        if (Date.now() >= state.wsNextRetryAt && state.wsController && typeof state.wsController.nudgeIfOverdue === 'function') {
          state.wsController.nudgeIfOverdue();
        }
        updateCountdown();
      }, 1000);
    }
  }

  function clearHubWsTimers() {
    state.wsRefreshWatchdog = null;
    if (state.wsReconnectTimer) { clearTimeout(state.wsReconnectTimer); state.wsReconnectTimer = null; }
    if (state.wsConnectTimer) { clearTimeout(state.wsConnectTimer); state.wsConnectTimer = null; }
    if (state.wsPingTimer) { clearInterval(state.wsPingTimer); state.wsPingTimer = null; }
    if (state.wsLivenessTimer) { clearTimeout(state.wsLivenessTimer); state.wsLivenessTimer = null; }
    if (state.wsStabilityTimer) { clearTimeout(state.wsStabilityTimer); state.wsStabilityTimer = null; }
    clearGlobalChatStatusCountdown();
  }

  function disconnectGlobalChat() {
    clearHubWsTimers();
    if (state.wsController) {
      state.wsController.disconnect();
    }
    if (state.ws) {
      try { state.ws.onopen = state.ws.onmessage = state.ws.onclose = state.ws.onerror = null; state.ws.close(); } catch (_err) {}
      state.ws = null;
    }
    state.wsConnected = false;
    state.wsAuthenticated = false;
    state.wsSawWelcome = false;
    state.wsNextRetryAt = 0;
  }

  function clearOnlinePresenceOnDisconnect(opts) {
    const preserveAuth = !(opts && opts.preserveAuth === false);
    state.wsConnected = false;
    state.wsAuthenticated = false;
    state.wsSawWelcome = false;
    if (preserveAuth && state.discordUser && state.discordUser.name) {
      state.wsReconnecting = true;
    } else {
      state.wsReconnecting = false;
      state.initialAuthSignedIn = false;
      state.discordUser = null;
    }
    state.myWhoRowId = null;
    state.myGuestHandle = '';
    state.lastSelfOpaquePlayResyncSig = '';
    state.myPingMs = null;
    state.lastHubReportedPingMs = null;
    state.wsPingSentAt = 0;
    state.wsPingSentHidden = false;
    state.wsPingHiddenSinceSend = false;
    if (state.wsPingWarmupTimer) { clearTimeout(state.wsPingWarmupTimer); state.wsPingWarmupTimer = null; }
    state.wsPingSamplesCount = 0;
    state.wsPingWarmupFirstMs = null;
    state.wsPingSpikePendingMs = null;
    if (state.whoPendingLeaves instanceof Map) {
      for (const pending of state.whoPendingLeaves.values()) {
        if (pending && pending.timer && typeof clearTimeout === 'function') clearTimeout(pending.timer);
      }
      state.whoPendingLeaves.clear();
    }
    state.whoInitialized = false;
    state.whoRowsById = new Map();
    state.whoKnownNames = new Map();
    state.hubJoinSuppressUntilMs = 0;
    state.onlineCount = 0;
    state.onlineGuests = 0;
    state.onlineGuestRows = [];
    state.onlinePlayers = [];
    renderSidebarPlayers();
    if (state.activeView === 'lobby' && !state.colorPopover.el) renderSeatCards();
    updateProfileHeader();
    updateNavStats();
  }

  function buildClientHelloPayload() {
    const version = (state.platformInfo && typeof state.platformInfo.appVersion === 'string' && state.platformInfo.appVersion)
      || (platform && typeof platform.APP_VERSION === 'string' ? platform.APP_VERSION : '');
    let clientPlatform = 'web';
    if (platform && platform.isElectron) {
      const osName = state.platformInfo && state.platformInfo.os ? String(state.platformInfo.os).toLowerCase() : '';
      if (osName === 'win32') clientPlatform = 'electron-windows';
      else if (osName === 'darwin') clientPlatform = 'electron-macos';
      else clientPlatform = 'electron-linux';
    } else {
      try {
        const ua = typeof navigator !== 'undefined' && typeof navigator.userAgent === 'string' ? navigator.userAgent : '';
        if (/android|iphone|ipad|ipod|mobile/i.test(ua)) clientPlatform = 'web-mobile';
      } catch (_err) {}
    }
    const payload = { t: 'client', platform: clientPlatform };
    if (version && /^[0-9A-Za-z._-]{1,24}$/.test(version)) payload.version = version;
    if (state.hubSupportsClientProto) {
      const clientProto = getClientProtocolSnapshot().protocol;
      if (Number.isInteger(clientProto) && clientProto >= 1 && clientProto <= 65535) {
        payload.protocol = clientProto;
      }
    }
    if (!state.wsAuthenticated && !state.discordUser) {
      const gname = resolveGuestDisplayNameSafe(loadStoredGuestName());
      if (gname) payload.guestName = gname;
    }
    return payload;
  }

  function sendClientHello(ws) {
    const target = ws || state.ws;
    if (!target || target.readyState !== WebSocket.OPEN) return false;
    try {
      target.send(JSON.stringify(buildClientHelloPayload()));
      return true;
    } catch (_err) {
      return false;
    }
  }

  function scheduleChatReconnect() {
    if (state.moderated) return;
    if (state.wsReconnectTimer) return;
    const wait = computeHubWsDelayMs(state.wsBackoffAttempt);
    state.wsBackoffAttempt += 1;
    state.wsBackoffMs = wait;
    state.wsNextRetryAt = Date.now() + wait;
    renderGlobalChatStatus(navigator.onLine === false ? 'offline' : 'reconnecting', state.wsNextRetryAt);
    state.wsReconnectTimer = setTimeout(() => {
      state.wsReconnectTimer = null;
      state.wsNextRetryAt = 0;
      connectGlobalChat();
    }, wait);
  }

  function sendHubPingOn(ws) {
    const target = ws || state.ws;
    if (target && target.readyState === WebSocket.OPEN) {
      state.wsPingSentAt = Date.now();
      state.wsPingSentHidden = typeof document !== 'undefined' && Boolean(document.hidden);
      state.wsPingHiddenSinceSend = state.wsPingSentHidden;
      try {
        target.send(JSON.stringify({ t: 'ping', ts: state.wsPingSentAt }));
      } catch (_err) {}
    }
  }

  function sendHubPing() {
    sendHubPingOn(state.ws);
  }

  function sendCustomPresence(patch, force) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const isGuest = !state.wsAuthenticated;
    const rawAt = (patch && typeof patch.at === 'string' ? patch.at.trim().toLowerCase() : '') || 'look';
    const at = rawAt === 'home' ? 'look' : (rawAt === 'wait' || rawAt === 'play' || rawAt === 'watch' ? rawAt : 'look');
    const payload = { t: 'here', at };
    const sanitizeMap = (raw) => {
      if (typeof raw !== 'string' || !raw) return '';
      if (typeof validHubMapFile === 'function') return validHubMapFile(raw);
      const trimmed = raw.trim();
      if (trimmed.length < 5 || trimmed.length > 64) return '';
      if (trimmed[0] === '.' || !/\.(?:lvl|LVL)$/.test(trimmed)) return '';
      if (/[^ -~]/.test(trimmed) || /[\/\\:*?"<>|]/.test(trimmed)) return '';
      const stem = trimmed.split('.')[0].trim().toUpperCase();
      if (/^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/.test(stem)) return '';
      return trimmed;
    };
    const sanitizeCode = (raw) => {
      if (typeof raw !== 'string' || !raw) return '';
      const clean = raw.trim().toLowerCase();
      return /^[a-z0-9_-]{1,32}$/.test(clean) ? clean : '';
    };
    if (at !== 'look') {
      if (isGuest) {
        if (patch && patch.pub === false) payload.pub = false;
      } else {
        if (patch && typeof patch.pub === 'boolean') payload.pub = patch.pub;
        if (payload.pub === true) {
          const safeMap = patch ? sanitizeMap(patch.map) : '';
          if (safeMap) payload.map = safeMap;
          if (at === 'wait') {
            if (
              patch &&
              Number.isInteger(patch.n) && patch.n >= 0 && patch.n <= 4 &&
              Number.isInteger(patch.of) && patch.of >= 1 && patch.of <= 4 &&
              patch.n <= patch.of
            ) {
              payload.n = patch.n;
              payload.of = patch.of;
            }
            if (patch && Number.isInteger(patch.slot) && patch.slot > 0) payload.slot = patch.slot;
            const safeCode = patch ? sanitizeCode(patch.code) : '';
            if (safeCode && payload.pub === true) payload.code = safeCode;
          } else if (at === 'play') {
            if (patch && Number.isInteger(patch.n) && patch.n >= 0 && patch.n <= 4) payload.n = patch.n;
            if (patch && Number.isInteger(patch.slot) && patch.slot > 0) payload.slot = patch.slot;
          }
        } else if (payload.pub !== false && at === 'play' && patch && patch.solo === true) {
          payload.solo = true;
          const safeMap = sanitizeMap(patch.map);
          if (safeMap) payload.map = safeMap;
        }
      }
    }
    if (isGuest) {
      const customNick = typeof loadStoredGuestName === 'function' ? loadStoredGuestName() : '';
      const guestLabel = customNick || (typeof getDefaultGuestName === 'function' ? getDefaultGuestName() : '');
      if (guestLabel) payload.name = guestLabel;
    }
    const normalizedPing = normalizePingMs(state.myPingMs);
    let reportedPing = normalizedPing;
    if (
      !force &&
      normalizedPing !== null &&
      state.lastHubReportedPingMs !== null &&
      state.lastHubReportedPingMs !== undefined &&
      pingBarTier(normalizedPing) === pingBarTier(state.lastHubReportedPingMs) &&
      Math.abs(normalizedPing - state.lastHubReportedPingMs) < 15
    ) {
      reportedPing = state.lastHubReportedPingMs;
    }
    if (reportedPing !== null) {
      payload.ping = reportedPing;
    }
    const serialized = JSON.stringify(payload);
    if (!force && serialized === state.lastPresenceKey) return;
    state.lastPresenceKey = serialized;
    try {
      state.ws.send(serialized);
      if (reportedPing !== null) state.lastHubReportedPingMs = reportedPing;
    } catch (_err) {}
  }

  function findActiveLiveMatchForDiscord() {
    const liveList = state.hub && Array.isArray(state.hub.live) ? state.hub.live : [];
    if (!liveList.length) return null;
    const myName = String(getActivePlayDisplayName() || '').trim().toLowerCase();
    if (myName) {
      const byName = liveList.find(
        (m) =>
          m &&
          typeof m.id === 'string' &&
          Array.isArray(m.players) &&
          m.players.some((p) => typeof p === 'string' && p.trim().toLowerCase() === myName)
      );
      if (byName) return byName;
    }
    const snap = state.lobby && state.lobby.lastMatchReturn;
    if (snap && snap.mode === 'online' && Number.isInteger(snap.slotNumber) && snap.slotNumber > 0) {
      const bySlot = liveList.find((m) => m && typeof m.id === 'string' && m.slot === snap.slotNumber);
      if (bySlot) return bySlot;
    }
    return null;
  }

  function syncDiscordPresence(force) {
    if (!platform.isElectron || typeof platform.setDiscordPresence !== 'function') return;
    let payload;
    if (state.gameRunning) {
      const liveMatch = findActiveLiveMatchForDiscord();
      if (!liveMatch) return;
      payload = {
        mode: 'match',
        liveId: liveMatch.id,
        map: typeof liveMatch.map === 'string' ? liveMatch.map : (state.lobby.selectedMapName || ''),
        gameMode: liveMatch.mode === '187' ? '187' : (state.lobby.gameMode || 'highest-score'),
        online: true,
      };
    } else if ((state.lobbyClient || state.activeView === 'lobby') && state.lobby.roomCode) {
      const seats = Array.isArray(state.lobby.seats) ? state.lobby.seats : [];
      const openOrFilled = seats.filter((s) => s && s.role !== 'empty').length;
      const occupied = seats.filter((s) => {
        if (!s) return false;
        const role = typeof s.role === 'string' ? s.role : '';
        return role === 'you' || role === 'human' || role.startsWith('bot-');
      }).length;
      const online = Boolean(state.lobbyClient && state.lobby.connected);
      const maxPlayers = Math.max(2, Math.min(4, openOrFilled || 4));
      payload = {
        mode: 'lobby',
        map: state.lobby.selectedMapName || '',
        roomCode: state.lobby.roomCode,
        slotNumber: Number.isInteger(state.lobby.slotNumber) ? state.lobby.slotNumber : 0,
        visibility: online ? (state.lobby.visibility === 'public' ? 'public' : 'invite') : 'offline',
        playerCount: Math.max(1, Math.min(maxPlayers, occupied)),
        maxPlayers,
        gameMode: state.lobby.gameMode || 'highest-score',
        online,
      };
    } else {
      payload = {
        mode: 'hub',
        view: state.activeView || 'hub',
      };
    }
    const serialized = JSON.stringify(payload);
    if (!force && serialized === state.lastDiscordPresenceKey) return;
    state.lastDiscordPresenceKey = serialized;
    platform.setDiscordPresence(payload).catch(() => {});
  }

  function validHubMapFile(name) {
    if (typeof name !== 'string') return '';
    const trimmed = name.trim();
    if (trimmed.length < 5 || trimmed.length > 64) return '';
    if (trimmed[0] === '.' || !/\.(?:lvl|LVL)$/.test(trimmed)) return '';
    if (/[^ -~]/.test(trimmed) || /[\/\\:*?"<>|]/.test(trimmed)) return '';
    const stem = trimmed.split('.')[0].trim().toUpperCase();
    if (/^(?:CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])$/.test(stem)) return '';
    return trimmed;
  }

  function sendHubPresence(force) {
    syncDiscordPresence(force);
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const isConfirmedPublic = Boolean(
      state.lobby.connected &&
      state.lobby.serverRoom &&
      state.lobby.serverRoom.isPublic === true
    );
    if (state.gameRunning) {
      if (state.gameLaunchKind === 'spectate' || state.gameLaunchKind === 'replay') {
        sendCustomPresence({
          at: 'watch',
          pub: true,
          map: validHubMapFile(state.spectateMap),
        }, force);
        return;
      }
      const meta = state.activeMatchMeta && typeof state.activeMatchMeta === 'object' ? state.activeMatchMeta : null;
      if (meta && meta.solo === true) {
        sendCustomPresence({
          at: 'play',
          solo: true,
          map: validHubMapFile(meta.map),
        }, force);
        return;
      }
      const matchPub = meta ? meta.pub === true : isConfirmedPublic;
      if (state.gameOnScorecard && state.gameLaunchKind === 'online') {
        if (matchPub) {
          const matchMap = validHubMapFile((meta && meta.map) || state.lobby.selectedMapName || '');
          const matchSlot = meta && Number.isInteger(meta.slot) && meta.slot > 0 ? meta.slot : (state.lobby.slotNumber || 0);
          sendCustomPresence({
            at: 'wait',
            pub: true,
            map: matchMap,
            ...(matchSlot > 0 ? { slot: matchSlot } : {}),
          }, force);
        } else {
          sendCustomPresence({
            at: 'wait',
            pub: false,
          }, force);
        }
        return;
      }
      if (matchPub) {
        const matchMap = validHubMapFile((meta && meta.map) || state.lobby.selectedMapName || '');
        const matchSlot = meta && Number.isInteger(meta.slot) && meta.slot > 0 ? meta.slot : (state.lobby.slotNumber || 0);
        const matchN = meta && Number.isInteger(meta.n) && meta.n >= 0 && meta.n <= 4 ? meta.n : undefined;
        sendCustomPresence({
          at: 'play',
          pub: true,
          map: matchMap,
          slot: matchSlot,
          ...(matchN !== undefined ? { n: matchN } : {}),
        }, force);
      } else {
        sendCustomPresence({
          at: 'play',
          pub: false,
        }, force);
      }
      return;
    }
    if (state.lobbyClient && state.lobby.connected && state.lobby.serverRoom && state.lobby.roomCode) {
      const room = state.lobby.serverRoom;
      const teamsApi = typeof getTeamsApi === 'function' ? getTeamsApi() : null;
      const roomInfo =
        teamsApi && typeof teamsApi.analyzeServerRoomPresence === 'function'
          ? teamsApi.analyzeServerRoomPresence(room)
          : (() => {
              const slots = Array.isArray(room.slots) ? room.slots : null;
              const plan = Array.isArray(room.plan) ? room.plan : null;
              const starting = room.starting === true;
              const hasLeader = Number.isInteger(room.leader) && room.leader >= 0 && room.leader < 4;
              let openSeats = 0;
              let occupiedSeats = 0;
              let totalSeats = 0;
              if (slots && slots.length >= 4 && plan && plan.length >= 4) {
                for (let s = 0; s < 4; s++) {
                  const slot = slots[s];
                  const st = slot && Number.isInteger(slot.state) ? slot.state : 0;
                  const pk = Number.isInteger(plan[s]) ? plan[s] : 0;
                  if (st === 1 || st === 2 || st === 3) {
                    occupiedSeats++;
                    totalSeats++;
                  } else if (pk === 0) {
                    openSeats++;
                    totalSeats++;
                  } else if (pk >= 1 && pk <= 3) {
                    occupiedSeats++;
                    totalSeats++;
                  }
                }
              }
              return {
                openSeats,
                occupiedSeats,
                totalSeats,
                joinable: Boolean(isConfirmedPublic && !starting && hasLeader && openSeats > 0),
              };
            })();
      if (isConfirmedPublic) {
        const waitMap = validHubMapFile(room.map || state.lobby.selectedMapName || '');
        const waitPatch = {
          at: 'wait',
          pub: true,
          map: waitMap,
        };
        if (
          roomInfo.totalSeats >= 1 &&
          roomInfo.totalSeats <= 4 &&
          roomInfo.occupiedSeats >= 0 &&
          roomInfo.occupiedSeats <= roomInfo.totalSeats
        ) {
          waitPatch.n = roomInfo.occupiedSeats;
          waitPatch.of = roomInfo.totalSeats;
        }
        if (Number.isInteger(state.lobby.slotNumber) && state.lobby.slotNumber > 0) {
          waitPatch.slot = state.lobby.slotNumber;
        }
        if (roomInfo.joinable) {
          waitPatch.code = state.lobby.roomCode;
        }
        sendCustomPresence(waitPatch, force);
      } else {
        sendCustomPresence({
          at: 'wait',
          pub: false,
        }, force);
      }
      return;
    }
    sendCustomPresence({ at: 'look' }, force);
  }

  function recordHubPingSample(sentTs) {
    if (typeof sentTs !== 'number' || !Number.isFinite(sentTs) || sentTs <= 0) return false;
    const rawRtt = Math.max(0, Math.min(9999, Math.round(Date.now() - sentTs)));
    const isHiddenNow = typeof document !== 'undefined' && Boolean(document.hidden);
    const wasHiddenDuringPing = isHiddenNow || Boolean(state.wsPingSentHidden) || Boolean(state.wsPingHiddenSinceSend);
    state.wsPingSentHidden = false;
    state.wsPingHiddenSinceSend = false;
    // Background/occluded windows and browser tabs throttle JS timers and WS callbacks by 200-1000+ ms.
    // Ignore hidden-window client RTT readings when we already have a clean foreground ping (or on an
    // inflated initial hidden sample); Hub RFC 6455 PING/PONG measures live IO-thread RTT server-side.
    if (wasHiddenDuringPing && (state.myPingMs !== null || rawRtt > 140)) {
      return false;
    }
    state.wsPingSamplesCount = (state.wsPingSamplesCount || 0) + 1;
    // If the very first ping after connecting is inflated by initial welcome/render congestion,
    // keep the measuring animation up and re-probe quickly instead of flashing a fake high ping for 10s.
    if (state.wsPingSamplesCount === 1 && rawRtt > 140) {
      state.wsPingWarmupFirstMs = rawRtt;
      const wsRef = state.ws;
      if (state.wsPingWarmupTimer) clearTimeout(state.wsPingWarmupTimer);
      state.wsPingWarmupTimer = setTimeout(() => {
        state.wsPingWarmupTimer = null;
        if (wsRef && wsRef === state.ws && state.wsConnected) sendHubPingOn(wsRef);
      }, 450);
      return true;
    }
    // While an active match is running on a visible window, confirm sudden one-off high-RTT spikes
    // with a fast re-probe so a single 3D launch/CPU stall never publishes a fake 300-570ms ping.
    if (
      state.gameRunning &&
      state.myPingMs !== null &&
      rawRtt > 140 &&
      rawRtt >= state.myPingMs + 80 &&
      typeof state.wsPingSpikePendingMs !== 'number'
    ) {
      state.wsPingSpikePendingMs = rawRtt;
      const wsRef = state.ws;
      if (state.wsPingWarmupTimer) clearTimeout(state.wsPingWarmupTimer);
      state.wsPingWarmupTimer = setTimeout(() => {
        state.wsPingWarmupTimer = null;
        if (wsRef && wsRef === state.ws && state.wsConnected) sendHubPingOn(wsRef);
      }, 450);
      return false;
    }
    let rtt =
      state.wsPingSamplesCount === 2 && typeof state.wsPingWarmupFirstMs === 'number'
        ? Math.min(rawRtt, state.wsPingWarmupFirstMs)
        : rawRtt;
    if (typeof state.wsPingSpikePendingMs === 'number') {
      rtt = Math.min(rtt, state.wsPingSpikePendingMs);
      state.wsPingSpikePendingMs = null;
    }
    state.wsPingWarmupFirstMs = null;
    const prev = state.myPingMs;
    const baseline = state.lastHubReportedPingMs === undefined ? prev : state.lastHubReportedPingMs;
    state.myPingMs = rtt;
    const shouldPush =
      prev === null ||
      baseline === null ||
      pingBarTier(rtt) !== pingBarTier(baseline) ||
      Math.abs(rtt - baseline) >= 15;
    if (shouldPush) {
      sendHubPresence(true);
    }
    renderSidebarPlayers();
    if (state.activeView === 'lobby' && !state.colorPopover.el) renderSeatCards();
    return true;
  }

  function showModerationNotice(msg, signBackIn) {
    const kicked = msg.why === 'kicked';
    const seconds = Number.isInteger(msg.seconds) && msg.seconds >= 0 ? msg.seconds : (kicked ? 60 : 0);
    const deadline = Date.now() + seconds * 1000;
    const dialog = el('dialog', 'moderation-dialog');
    const heading = el('h2', '', kicked ? 'You have been kicked from the server' : 'Access suspended');
    heading.id = 'moderationNoticeTitle';
    dialog.setAttribute('aria-labelledby', heading.id);
    dialog.setAttribute('role', 'alertdialog');
    const reason = el('p', '', kicked
      ? (msg.reason || (signBackIn ? 'A moderator signed you out.' : 'A moderator ended your guest session.'))
      : 'Your access to Ants & Uncles has been suspended.');
    const status = el('p');
    const retry = el('button', 'btn-sm btn-gold-outline prompt-btn-full', signBackIn ? 'Sign Back In' : 'Reconnect');
    const tick = () => {
      const left = Math.max(0, Math.ceil((deadline - Date.now()) / 1000));
      retry.disabled = left > 0;
      if (!left) {
        status.textContent = seconds ? 'You can try again now.' : 'Reconnect once your access is restored.';
        return;
      }
      const hours = Math.floor(left / 3600);
      const mins = Math.floor((left % 3600) / 60);
      status.textContent = (hours ? hours + 'h ' : '') + (mins || hours ? mins + 'm ' : '') + (left % 60) + 's remaining';
      setTimeout(tick, 1000);
    };
    retry.addEventListener('click', async () => {
      if (retry.disabled || Date.now() < deadline) return;
      retry.disabled = true;
      if (signBackIn) {
        // Keep the reconnect guard during OAuth, including popup broadcast events.
        let signedIn = false;
        try { signedIn = await handleDiscordLogin(); } catch (_err) {}
        if (!signedIn) {
          retry.disabled = false;
          status.textContent = 'Sign-in did not finish. Please try again.';
          return;
        }
      }
      dialog.close();
      dialog.remove();
      state.moderated = false;
      connectGlobalChat();
    });
    dialog.addEventListener('cancel', (event) => event.preventDefault());
    dialog.append(heading, reason, status, retry);
    document.body.appendChild(dialog);
    tick();
    dialog.showModal();
  }

  function showMuteNotice(seconds) {
    if (state.muteDialog) state.muteDialog.close();
    if (!seconds) {
      showToast('You have been unmuted.');
      return;
    }
    const dialog = el('dialog', 'moderation-dialog');
    const heading = el('h2', '', 'You have been muted');
    heading.id = 'muteNoticeTitle';
    dialog.setAttribute('role', 'alertdialog');
    dialog.setAttribute('aria-labelledby', heading.id);
    const minutes = seconds / 60;
    const detail = el('p', '', 'You can keep playing. Chat is muted for ' + minutes + (minutes === 1 ? ' minute.' : ' minutes.'));
    detail.id = 'muteNoticeDetail';
    dialog.setAttribute('aria-describedby', detail.id);
    const ok = el('button', 'btn-sm btn-gold-outline prompt-btn-full', 'OK');
    ok.addEventListener('click', () => dialog.close());
    const timer = setTimeout(() => dialog.close(), seconds * 1000);
    dialog.addEventListener('close', () => {
      clearTimeout(timer);
      dialog.remove();
      if (state.muteDialog === dialog) state.muteDialog = null;
    });
    dialog.append(heading, detail, ok);
    document.body.appendChild(dialog);
    state.muteDialog = dialog;
    dialog.showModal();
  }

  function handleGlobalChatMessage(msg) {
    if ((msg.t === 'guest_mute' && !state.wsAuthenticated) || (msg.t === 'account_mute' && state.wsAuthenticated)) {
      if (!Number.isInteger(msg.seconds) || msg.seconds < 0) return;
      if (msg.t === 'guest_mute') state.guestMuteUntil = Date.now() + msg.seconds * 1000;
      showMuteNotice(msg.seconds);
      return;
    }
    if (msg.t === 'bye' && (msg.why === 'kicked' || msg.why === 'banned')) {
      if (state.muteDialog) state.muteDialog.close();
      const signBackIn = msg.why === 'kicked' && (msg.guest === false || state.wsAuthenticated);
      state.moderated = true;
      disconnectGlobalChat();
      state.devUser = '';
      state.cloudSettingsSyncedFor = '';
      state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
      state.rejoinMatchOffer = null;
      clearOnlinePresenceOnDisconnect({ preserveAuth: false });
      // A deliberate leave releases the seat. A dropped connection can reserve it for rejoining.
      if (state.lobbyClient || state.lobby.roomCode || state.lobby.connecting || state.lobby.lastMatchReturn) {
        leaveLobby({ stayOnCurrentView: true });
      }
      if (signBackIn) platform.logoutDiscord().catch(() => {});
      if (platform.leaveOnlineGame) platform.leaveOnlineGame().catch(() => {});
      showModerationNotice(msg, signBackIn);
      return;
    }
    if (msg.t === 'pong') {
      const sent = typeof msg.ts === 'number' && msg.ts > 0 ? msg.ts : state.wsPingSentAt;
      recordHubPingSample(sent);
      return;
    }

    if (msg.t === 'welcome') {
      // A handshake can race cookie installation. Only a fresh server check
      // can justify replacing a guest socket. Retry once per login.
      if (msg.you && msg.you.name) state.guestAuthRetry = false;
      else if (!state.guestAuthRetry && typeof platform.fetchHubPlayIdentity === 'function') {
        const socket = state.ws;
        platform.fetchHubPlayIdentity().then(res => {
          if (socket !== state.ws || state.wsAuthenticated || state.moderated || !res?.ok || !res.authed) return;
          state.guestAuthRetry = true;
          connectGlobalChat();
        }).catch(() => {});
      }
      state.pendingUiDeleteCount = 0;
      if (state.whoPendingLeaves instanceof Map) {
        for (const pending of state.whoPendingLeaves.values()) {
          if (pending && pending.timer && typeof clearTimeout === 'function') clearTimeout(pending.timer);
        }
        state.whoPendingLeaves.clear();
      }
      state.whoInitialized = false;
      state.whoRowsById = new Map();
      state.whoKnownNames = new Map();
      const defaultGraceMs = typeof HUB_STARTUP_JOIN_SUPPRESS_MS === 'number' ? HUB_STARTUP_JOIN_SUPPRESS_MS : 60000;
      const suppressWindowMs = (typeof msg.join_leave_grace === 'number' && Number.isFinite(msg.join_leave_grace) && msg.join_leave_grace >= 0)
        ? Math.floor(msg.join_leave_grace * 1000)
        : defaultGraceMs;
      if (suppressWindowMs > 0 && typeof msg.uptime === 'number' && Number.isFinite(msg.uptime) && msg.uptime >= 0) {
        const remainMs = Math.max(0, suppressWindowMs - Math.floor(msg.uptime * 1000));
        state.hubJoinSuppressUntilMs = remainMs > 0 ? Date.now() + remainMs : 0;
      } else {
        state.hubJoinSuppressUntilMs = 0;
      }
      if (msg.login === false) state.hubLoginDisabled = true;
      else if (msg.login === true) state.hubLoginDisabled = false;
      state.hubSupportsClientProto = msg.client_proto === true;
      state.hubGameProtocol = (Number.isInteger(msg.game_protocol) && msg.game_protocol >= 1 && msg.game_protocol <= 65535)
        ? msg.game_protocol
        : null;
      state.hubGameVersion = (window.AntsProtocolGuard && typeof window.AntsProtocolGuard.normalizeAppVersion === 'function')
        ? window.AntsProtocolGuard.normalizeAppVersion(msg.game_version)
        : (typeof msg.game_version === 'string' && msg.game_version.trim() ? msg.game_version.trim().replace(/^v/i, '') : null);
      if (typeof syncProtocolMismatchGuard === 'function') syncProtocolMismatchGuard();
      if (typeof syncAppVersionGuard === 'function') syncAppVersionGuard();
      if (state.hubSupportsClientProto && typeof sendClientHello === 'function' && state.ws && state.ws.readyState === WebSocket.OPEN) {
        sendClientHello(state.ws);
      }
      state.wsReconnecting = false;
      state.myWhoRowId = Number.isInteger(msg.me) && msg.me > 0 ? msg.me : null;
      state.wsAuthenticated = Boolean(msg.you && msg.you.name);
      if (state.wsAuthenticated) {
        state.myGuestHandle = '';
        state.discordUser = parseHubYouPayload(msg.you, state.discordUser);
        markInitialAuthResolved(true);
        notifyBrowserAuthPopupComplete();
      } else {
        state.discordUser = null;
        state.initialAuthSignedIn = false;
        state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
        markInitialAuthResolved(false);
      }
      if (msg.channels && typeof msg.channels === 'object') {
        state.discordChannels = {
          guild: typeof msg.channels.guild === 'string' ? msg.channels.guild : '',
          list: Array.isArray(msg.channels.list) ? msg.channels.list : [],
        };
      }
      if (typeof msg.online === 'number') state.onlineCount = msg.online;
      hydrateGlobalChat(msg.history);
      if (Array.isArray(msg.players)) { state.onlinePlayers = msg.players; renderSidebarPlayers(); }
      if (msg.pin && typeof msg.pin.text === 'string') {
        state.pinnedAnnouncement = msg.pin;
        state.pinDismissedText = '';
      } else if (msg.pin === null) {
        state.pinnedAnnouncement = null;
      }
      renderPinnedBanner();
      updateProfileHeader();
      updateNavStats();
      if (chatImagesCtrl) chatImagesCtrl.syncControls();
      if (nameSheetCtrl) nameSheetCtrl.onYouUpdated();
      sendHubPresence(true);
      if (state.wsAuthenticated) {
        refreshPlayIdentity({ renameLobby: Boolean(state.lobbyClient && state.lobbyClient.canAct()) });
        if (typeof syncCloudSettingsOnLogin === 'function') syncCloudSettingsOnLogin();
      } else {
        state.cloudSettingsSyncedFor = '';
      }
      refreshRejoinMatchOffer(true);
      if (state.activeView === 'lobby') renderLobbyView();
    } else if (msg.t === 'you') {
      const prev = state.discordUser;
      const prevAuth = Boolean(state.wsAuthenticated);
      const prevRole = prev ? prev.role || 'none' : 'none';
      const prevK = prev ? prev.k || '' : '';
      const prevSig = prev ? `${prev.name}|${prev.nick || ''}|${prev.tag || ''}` : '';
      if (msg.you && msg.you.name) {
        state.wsAuthenticated = true;
        state.discordUser = parseHubYouPayload(msg.you, prev);
        markInitialAuthResolved(true);
      } else {
        state.wsAuthenticated = false;
        state.initialAuthSignedIn = false;
        state.myWhoRowId = null;
        state.discordUser = null;
        state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
      }
      const next = state.discordUser;
      const nextAuth = Boolean(state.wsAuthenticated);
      const nextRole = next ? next.role || 'none' : 'none';
      const nextK = next ? next.k || '' : '';
      const nextSig = next ? `${next.name}|${next.nick || ''}|${next.tag || ''}` : '';
      const identityChanged = prevSig !== nextSig;
      const modPrivChanged = prevAuth !== nextAuth || prevRole !== nextRole || prevK !== nextK;
      if (identityChanged) {
        state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
        if (state.wsAuthenticated) {
          refreshPlayIdentity({ renameLobby: Boolean(state.lobbyClient && state.lobbyClient.canAct()) });
        } else if (state.lobbyClient && state.lobbyClient.canAct()) {
          state.lobbyClient.rename(getActivePlayDisplayName(), '');
        }
        refreshRejoinMatchOffer(true);
      }
      renderPinnedBanner();
      updateProfileHeader();
      renderSidebarPlayers();
      if (modPrivChanged) renderGlobalChat(false);
      if (state.activeView === 'lobby') renderLobbyView();
      if (chatImagesCtrl) chatImagesCtrl.syncControls();
      if (nameSheetCtrl) nameSheetCtrl.onYouUpdated();
    } else if (msg.t === 'name') {
      if (nameSheetCtrl) nameSheetCtrl.onNameFrame(msg);
    } else if (msg.t === 'cmds' && Array.isArray(msg.rows)) {
      state.hubCommands = msg.rows;
    } else if (msg.t === 'pin') {
      state.pinnedAnnouncement = msg.text ? { text: msg.text, by: msg.by || 'Staff' } : null;
      state.pinDismissedText = '';
      renderPinnedBanner();
    } else if (msg.t === 'del' && typeof msg.id === 'number') {
      state.globalChatLines = state.globalChatLines.filter((l) => l.id !== msg.id);
      for (const l of state.globalChatLines) {
        if (l && l.replyTo && l.replyTo.id === msg.id) {
          l.replyTo = null;
        }
      }
      if (chatImagesCtrl) chatImagesCtrl.onLineDeleted(msg.id);
      if (chatPlusCtrl) chatPlusCtrl.onLineDeleted(msg.id);
      renderGlobalChat(false);
    } else if (msg.t === 'reply') {
      let text = msg.text || '';
      if (!text && msg.c === 'bots') {
        const r = msg.r || '';
        if (r === 'started') {
          const held = msg.held ? ` (waiting: ${msg.held})` : '';
          const every = msg.every_s ? ` every ${msg.every_s}s` : '';
          text = `/bots: started ${msg.started || 0}, queued ${msg.queued || 0} of ${msg.asked || 0}${every}${held}.`;
        } else if (r === 'stopped') {
          text = `/bots: stopped ${msg.stopped || 0} running, dropped ${msg.dropped || 0} queued.`;
        } else if (r === 'status') {
          const qs = Array.isArray(msg.queues) ? msg.queues : [];
          const summary = `/bots status: ${msg.running || 0} running, ${msg.waiting || 0} queued (cap ${msg.at_once || 0}, busy ${msg.busy || 0}).`;
          if (qs.length > 0) {
            const parts = qs.map((q) => `${q.by || 'admin'}: ${q.running || 0} run / ${q.remaining || 0} left / ${q.finished || 0} done${q.held ? ` [${q.held}]` : ''}`);
            text = `${summary} Queues: ${parts.join('; ')}`;
          } else {
            text = summary;
          }
        } else if (r === 'usage') {
          text = 'Usage: /bots COUNT [every MIN] [rules highest|187] [bots 2|3|4] [levels easy|medium|hard|mixed|any] [teams free|12-34|...] [map NAME] | /bots status | /bots stop';
        } else if (r === 'off') {
          text = '/bots: game server admin door is not enabled on this hub.';
        } else if (r === 'rate') {
          text = '/bots: slow down — wait a moment before running another /bots command.';
        } else if (r === 'queue_full') {
          text = `/bots: queue is full (${msg.waiting || 0}/${msg.max || 0} waiting).`;
        } else if (r === 'bad_map' && Array.isArray(msg.close) && msg.close.length > 0) {
          text = `/bots: map not found. Did you mean: ${msg.close.join(', ')}?`;
        } else {
          text = `/bots: ${r || 'done'}`;
        }
      } else if (!text) {
        text = msg.c === 'help'
          ? 'Commands: /help, /bots, /pin TEXT, /unpin, /mute NAME MIN, /unmute NAME, /kick NAME, /del ID, /noimages NAME, /images NAME, /ban NAME, /unban NAME, /mutes, /bans'
          : `/${msg.c || 'cmd'}: ${msg.r || 'done'}`;
      }
      appendGlobalChatLine('System', text, 'sys');
    } else if (msg.t === 'ok') {
      const okCode = msg.c || msg.action || 'ok';
      if (okCode === 'del' && state.pendingUiDeleteCount > 0) {
        state.pendingUiDeleteCount = Math.max(0, state.pendingUiDeleteCount - 1);
        showToast('Message deleted.');
      } else {
        appendGlobalChatLine('System', msg.text || describeHubOk(okCode), 'sys');
      }
    } else if (msg.t === 'line' && (typeof msg.text === 'string' || (msg.img && typeof msg.img === 'object'))) {
      appendGlobalChatLine(
        msg.who || msg.name || 'Player',
        typeof msg.text === 'string' ? msg.text : '',
        msg.sys ? 'sys' : msg.mod ? 'gold' : '',
        typeof msg.at === 'number' ? msg.at * 1000 : Date.now(),
        false,
        {
          id: msg.id,
          tag: typeof msg.tag === 'string' ? msg.tag : '',
          role: msg.role || '',
          mod: Boolean(msg.mod),
          sys: Boolean(msg.sys),
          emote: Boolean(msg.emote),
          replyTo: msg.replyTo || null,
          reactions: msg.reactions || {},
          img: msg.img || null,
          k: typeof msg.k === 'string' ? msg.k : '',
          u: typeof msg.u === 'string' ? msg.u : '',
        }
      );
      if (chatImagesCtrl) chatImagesCtrl.onLineReceived(msg);
    } else if (msg.t === 'guest' && typeof msg.h === 'string') {
      state.myGuestHandle = msg.h;
      if (Number.isInteger(msg.i) && msg.i > 0) state.myWhoRowId = msg.i;
      if (
        typeof msg.name === 'string' &&
        msg.name &&
        Number.isInteger(state.myWhoRowId) &&
        state.myWhoRowId > 0 &&
        state.whoRowsById instanceof Map
      ) {
        const existing = state.whoRowsById.get(state.myWhoRowId);
        if (existing && existing.name !== msg.name) {
          state.whoRowsById.set(state.myWhoRowId, { ...existing, name: msg.name });
          state.whoKnownNames.set(state.myWhoRowId, msg.name);
          state.onlinePlayers = Array.from(state.whoRowsById.values());
        }
      }
      renderSidebarPlayers();
    } else if (msg.t === 'channels' && typeof msg.guild === 'string' && Array.isArray(msg.list)) {
      state.discordChannels = { guild: msg.guild, list: msg.list };
      renderGlobalChat(false);
    } else if (msg.t === 'whisper' && typeof msg.text === 'string') {
      const fromName = msg.from || 'Player';
      const myNameLower = getActivePlayerName().toLowerCase();
      const isOutgoing = Boolean(state.wsAuthenticated && myNameLower && fromName.toLowerCase() === myNameLower);
      appendGlobalChatLine(
        fromName,
        msg.text,
        'whisper',
        typeof msg.at === 'number' ? msg.at * 1000 : Date.now(),
        false,
        {
          id: msg.id,
          whisper: true,
          from: fromName,
          to: msg.to || getActivePlayerName(),
          inviteCode: msg.inviteCode || '',
        }
      );
      if (msg.inviteCode && !isOutgoing) {
        showLobbyInviteToast({ from: fromName, text: msg.text, inviteCode: msg.inviteCode });
      }
    } else if (msg.t === 'react' && Number.isInteger(msg.id) && msg.reactions && typeof msg.reactions === 'object') {
      const targetLine = state.globalChatLines.find((l) => l && l.id === msg.id);
      if (targetLine) {
        targetLine.reactions = msg.reactions;
        renderGlobalChat(false);
      }
    } else if (msg.t === 'online') {
      if (typeof msg.n === 'number') state.onlineCount = msg.n;
      else if (typeof msg.count === 'number') state.onlineCount = msg.count;
      else if (typeof msg.online === 'number') state.onlineCount = msg.online;
      let rendered = false;
      if (Array.isArray(msg.players)) {
        state.onlinePlayers = msg.players;
      }
      if (typeof msg.ts === 'number' && Number.isFinite(msg.ts) && msg.ts > 0) {
        rendered = recordHubPingSample(msg.ts);
      }
      if (!rendered && Array.isArray(msg.players)) {
        renderSidebarPlayers();
        if (state.activeView === 'lobby' && !state.colorPopover.el) renderSeatCards();
      }
      updateNavStats();
    } else if (msg.t === 'who' || msg.t === 'who_d') {
      applyWhoRowsMessage(msg);
    } else if (msg.t === 'players' && Array.isArray(msg.players)) {
      state.onlinePlayers = msg.players;
      renderSidebarPlayers();
      if (state.activeView === 'lobby' && !state.colorPopover.el) renderSeatCards();
    } else if (msg.t === 'room_colors' && typeof msg.room === 'string' && Array.isArray(msg.colors)) {
      if (state.lobby.roomCode && msg.room === state.lobby.roomCode) {
        const nextColors = sanitizeCustomColorsArray(msg.colors);
        const changed = nextColors.some((c, i) => c !== (state.lobby.customColors[i] || ''));
        if (changed) {
          state.lobby.customColors = nextColors;
          if (state.activeView === 'lobby') {
            const grid = $('seatGrid');
            if (state.colorPopover.el && grid) {
              for (let i = 0; i < 4; i++) {
                const card = grid.querySelector(`.seat-card[data-seat="${i}"]`);
                if (card) applySeatCardAccentStyle(card, i);
              }
              renderCustomTeamsBar();
            } else {
              renderSeatCards();
              renderCustomTeamsBar();
            }
          }
        }
      }
    } else if (msg.t === 'err') {
      if (chatImagesCtrl) chatImagesCtrl.onWsError(msg.code);
      if (state.pendingUiDeleteCount > 0) {
        state.pendingUiDeleteCount = Math.max(0, state.pendingUiDeleteCount - 1);
        renderGlobalChat(false);
      }
      appendGlobalChatLine('System', describeHubError(msg.code), 'sys');
    }
  }

  function onGlobalChatOpen(ws) {
    state.ws = ws;
    state.wsConnected = true;
    state.wsNextRetryAt = 0;
    state.lastSelfOpaquePlayResyncSig = '';
    renderGlobalChatStatus('connected');
    updateNavStats();
    if (modalsCtrl && typeof modalsCtrl.syncHostPromptOnline === 'function') {
      modalsCtrl.syncHostPromptOnline();
    }
    if (state.wsPingWarmupTimer) clearTimeout(state.wsPingWarmupTimer);
    state.wsPingSamplesCount = 0;
    state.wsPingWarmupFirstMs = null;
    state.wsPingSpikePendingMs = null;
    state.wsPingSentHidden = false;
    state.wsPingHiddenSinceSend = false;
    // Wait briefly for the initial welcome payload & render to settle before measuring RTT
    state.wsPingWarmupTimer = setTimeout(() => {
      state.wsPingWarmupTimer = null;
      if (ws === state.ws && state.wsConnected) sendHubPingOn(ws);
    }, 450);
    sendClientHello(ws);
    sendHubPresence(true);
    try { ws.send(JSON.stringify({ t: 'who' })); } catch (_err) {}
    if (state.activeView === 'lobby' && state.lobby.roomCode) {
      if ((!state.lobby.connected || state.lobby.isLeader) && state.lobby.customColors.some(Boolean)) {
        broadcastRoomColors();
      } else {
        sendRoomColorsSync(state.lobby.roomCode);
      }
    }
  }

  function ensureWsController() {
    if (state.wsController) return state.wsController;
    if (!window.AntsHubReconnect || typeof window.AntsHubReconnect.createHubWsController !== 'function') {
      return null;
    }
    state.wsController = window.AntsHubReconnect.createHubWsController({
      beforeConnect: platform.isElectron || !window.AntsTurnstile ? null
        : () => state.lobby.starting || window.AntsTurnstile.ensure(false),
      createSocket: () => new WebSocket(buildHubWsUrl()),
      connectTimeoutMs: HUB_WS_CONNECT_TIMEOUT_MS,
      livenessTimeoutMs: HUB_WS_LIVENESS_TIMEOUT_MS,
      isHidden: () => document.hidden,
      pingIntervalMs: HUB_PING_INTERVAL_MS,
      stabilityWindowMs: HUB_WS_STABILITY_WINDOW_MS,
      minWakeGapMs: HUB_MIN_WAKE_GAP_MS,
      onConnecting: () => {
        state.lastPresenceKey = '';
        state.lastHubReportedPingMs = null;
        state.myWhoRowId = null;
        state.ws = null;
        state.wsConnected = false;
        state.wsAuthenticated = false;
        state.wsNextRetryAt = 0;
        updateProfileHeader();
        renderGlobalChatStatus('connecting');
      },
      onOpen: (ws) => onGlobalChatOpen(ws),
      onMessage: (msg) => handleGlobalChatMessage(msg),
      onPing: (ws) => sendHubPingOn(ws),
      onClose: (info) => {
        state.ws = null;
        state.wsNextRetryAt = (info && info.nextRetryAt) || 0;
        clearOnlinePresenceOnDisconnect();
        renderGlobalChatStatus(navigator.onLine === false ? 'offline' : 'reconnecting', state.wsNextRetryAt);
      },
      onStatusChange: (status, info) => {
        if (status === 'offline' || status === 'reconnecting') {
          state.wsNextRetryAt = (info && info.nextRetryAt) || state.wsNextRetryAt;
          renderGlobalChatStatus(status, state.wsNextRetryAt);
        }
      },
    });
    return state.wsController;
  }

  function connectGlobalChat(verified = false) {
    if (state.moderated) return;
    if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) {
      renderGlobalChatStatus('paused', 0);
      return;
    }
    const ctrl = ensureWsController();
    if (ctrl) {
      ctrl.connect();
      return;
    }
    if (!verified && typeof window !== 'undefined' && window.AntsTurnstile && !platform.isElectron && !state.lobby.starting) {
      window.AntsTurnstile.ensure(false).then(ok => {
        if (ok) connectGlobalChat(true);
        else scheduleChatReconnect();
      });
      return;
    }
    disconnectGlobalChat();
    state.lastPresenceKey = '';
    renderGlobalChatStatus('connecting');
    let ws;
    try { ws = new WebSocket(buildHubWsUrl()); } catch (_err) {
      clearOnlinePresenceOnDisconnect();
      scheduleChatReconnect();
      return;
    }
    state.ws = ws;
    state.wsConnectStartedAt = Date.now();
    state.wsSawWelcome = false;

    const failSocket = () => {
      if (ws !== state.ws) return;
      clearHubWsTimers();
      try { ws.onopen = ws.onmessage = ws.onclose = ws.onerror = null; ws.close(); } catch (_err) {}
      state.ws = null;
      clearOnlinePresenceOnDisconnect();
      scheduleChatReconnect();
    };

    const armLiveness = () => {
      if (state.wsLivenessTimer) { clearTimeout(state.wsLivenessTimer); state.wsLivenessTimer = null; }
      if (ws !== state.ws || !state.wsConnected || document.hidden) return;
      state.wsLivenessTimer = setTimeout(() => {
        state.wsLivenessTimer = null;
        if (ws !== state.ws || !state.wsConnected || document.hidden) return;
        failSocket();
      }, HUB_WS_LIVENESS_TIMEOUT_MS);
    };

    state.wsConnectTimer = setTimeout(() => {
      state.wsConnectTimer = null;
      if (ws !== state.ws || state.wsConnected) return;
      failSocket();
    }, HUB_WS_CONNECT_TIMEOUT_MS);

    ws.onopen = () => {
      if (ws !== state.ws) return;
      if (state.wsConnectTimer) { clearTimeout(state.wsConnectTimer); state.wsConnectTimer = null; }
      state.wsSawWelcome = false;
      onGlobalChatOpen(ws);
      state.wsRefreshWatchdog = armLiveness;
      armLiveness();
      state.wsPingTimer = setInterval(() => {
        if (ws !== state.ws || !state.wsConnected) return;
        if (!document.hidden) sendHubPingOn(ws);
      }, HUB_PING_INTERVAL_MS);
    };

    ws.onmessage = (ev) => {
      if (ws !== state.ws) return;
      armLiveness();
      if (typeof ev.data !== 'string' || ev.data.length > 240000) return;
      let msg;
      try { msg = JSON.parse(ev.data); } catch (_err) { return; }
      if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') return;
      if ((msg.t === 'welcome' || msg.t === 'hello' || msg.t === 'init') && !state.wsSawWelcome) {
        state.wsSawWelcome = true;
        if (state.wsStabilityTimer) clearTimeout(state.wsStabilityTimer);
        state.wsStabilityTimer = setTimeout(() => {
          state.wsStabilityTimer = null;
          if (ws === state.ws && state.wsConnected && state.wsSawWelcome) {
            state.wsBackoffAttempt = 0;
          }
        }, HUB_WS_STABILITY_WINDOW_MS);
      }
      handleGlobalChatMessage(msg);
    };

    ws.onerror = () => {
      if (ws !== state.ws) return;
      failSocket();
    };

    ws.onclose = () => {
      if (ws !== state.ws) return;
      failSocket();
    };
  }

  function wakeOnlineConnections(reason, opts) {
    if (state.moderated) return;
    if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) return;
    const force = Boolean(opts && opts.force);
    const reconnectIfStopped = Boolean(opts && opts.reconnectIfStopped);
    const now = Date.now();
    if (!force && state.lastWakeAt > 0 && now - state.lastWakeAt < HUB_MIN_WAKE_GAP_MS) {
      return;
    }
    state.lastWakeAt = now;

    if (state.wsController) {
      const woke = state.wsController.wake(reason, { force });
      if (!woke && reconnectIfStopped) {
        const wsState = typeof state.wsController.getState === 'function' ? state.wsController.getState() : null;
        if (!wsState || (!wsState.connected && !wsState.connecting)) {
          connectGlobalChat();
        }
      }
    } else if (state.wsReconnectTimer || (!state.ws && !state.wsConnected)) {
      if (state.wsReconnectTimer) { clearTimeout(state.wsReconnectTimer); state.wsReconnectTimer = null; }
      state.wsBackoffAttempt = 0;
      state.wsNextRetryAt = 0;
      connectGlobalChat();
    } else if (state.ws && !state.wsConnected && (force || now - state.wsConnectStartedAt >= HUB_WS_CONNECT_TIMEOUT_MS)) {
      state.wsBackoffAttempt = 0;
      connectGlobalChat();
    } else if (state.ws && state.wsConnected) {
      if (!document.hidden) sendHubPingOn(state.ws);
    }

    if (reason !== 'http-recovery' && state.pollScheduler && (force || !state.hub.online)) {
      state.pollScheduler.wake({ force });
    }

    if (state.lobbyClient && typeof state.lobbyClient.wake === 'function') {
      try { state.lobbyClient.wake(); } catch (_err) {}
    }
    refreshRejoinMatchOffer(false);
  }

  function notifyBrowserAuthPopupComplete() {
    if (platform.isElectron || window.name !== 'ants_discord_login') return;
    try {
      if (typeof BroadcastChannel === 'function') {
        const bc = new BroadcastChannel('ants_hub_auth');
        bc.postMessage({ t: 'auth-done' });
        bc.close();
      }
    } catch (_err) {}
    try { localStorage.setItem('ants_hub_auth_ts', String(Date.now())); } catch (_err) {}
    try { window.close(); } catch (_err) {}
  }

  function installWebAuthBroadcastListener() {
    if (platform.isElectron || window.name === 'ants_discord_login') return;
    const clearAuthFromOtherTab = () => {
      if (!state.wsAuthenticated && !state.discordUser && !state.devUser) return;
      state.devUser = '';
      state.wsAuthenticated = false;
      state.cloudSettingsSyncedFor = '';
      state.wsReconnecting = false;
      state.initialAuthSignedIn = false;
      state.discordUser = null;
      state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
      if (state.rejoinMatchOffer && state.rejoinMatchOffer.source === 'account') {
        state.rejoinMatchOffer = null;
        renderRejoinMatchBar();
      }
      if (nameSheetCtrl && nameSheetCtrl.isOpen()) nameSheetCtrl.close();
      updateProfileHeader();
      if (state.activeView === 'lobby') renderLobbyView();
      connectGlobalChat();
    };
    const onAuthCompleted = () => {
      if (typeof isWebTabSessionParked === 'function' && isWebTabSessionParked()) return;
      if (!state.wsAuthenticated) {
        state.guestAuthRetry = false;
        connectGlobalChat();
        probeInitialHubAuth();
        return;
      }
      if (typeof platform.fetchHubPlayIdentity === 'function') {
        platform.fetchHubPlayIdentity().then((res) => {
          if (!res || !res.ok) return;
          if (!res.authed) {
            clearAuthFromOtherTab();
            return;
          }
          state.playIdentity = {
            name: typeof res.name === 'string' ? res.name : '',
            pass: typeof res.pass === 'string' ? res.pass : '',
            fetchedAt: Date.now(),
          };
          if (res.you && typeof res.you === 'object' && typeof res.you.name === 'string' && res.you.name.trim()) {
            state.discordUser = parseHubYouPayload(res.you, state.discordUser);
          }
          updateProfileHeader();
          if (nameSheetCtrl) nameSheetCtrl.onYouUpdated();
        }).catch(() => {});
      }
    };
    try {
      if (typeof BroadcastChannel === 'function') {
        const bc = new BroadcastChannel('ants_hub_auth');
        bc.onmessage = (ev) => {
          const t = ev && ev.data && ev.data.t;
          if (t === 'auth-done') onAuthCompleted();
          else if (t === 'auth-out') clearAuthFromOtherTab();
        };
      }
    } catch (_err) {}
    try {
      window.addEventListener('storage', (ev) => {
        if (ev && ev.key === 'ants_hub_auth_ts') onAuthCompleted();
      });
    } catch (_err) {}
  }

  async function handleDiscordLogin() {
    const res = await platform.loginDiscord();
    if (res && res.ok) {
      state.guestAuthRetry = false;
      if (res.devUser) state.devUser = res.devUser;
      markInitialAuthResolved(true);
      showToast(res.devUser ? `Signed in as ${res.devUser}!` : 'Signed in!');
      updateProfileHeader();
      if (state.activeView === 'lobby') renderLobbyView();
      connectGlobalChat();
      return true;
    }
    if (res && !res.canceled && res.error) showToast(res.error, true);
    return false;
  }

  async function handleDiscordLogout() {
    const res = await platform.logoutDiscord();
    if (res && typeof res === 'object' && res.ok === false) {
      showToast(res.error || 'Could not sign out right now. Please try again.', true);
      return false;
    }
    state.devUser = '';
    state.wsAuthenticated = false;
    state.cloudSettingsSyncedFor = '';
    state.wsReconnecting = false;
    state.initialAuthSignedIn = false;
    state.discordUser = null;
    state.playIdentity = { name: '', pass: '', fetchedAt: 0 };
    if (state.rejoinMatchOffer && state.rejoinMatchOffer.source === 'account') {
      state.rejoinMatchOffer = null;
      renderRejoinMatchBar();
    }
    if (nameSheetCtrl && nameSheetCtrl.isOpen()) nameSheetCtrl.close();
    if (state.lobbyClient && state.lobbyClient.canAct()) {
      state.lobbyClient.rename(getActivePlayDisplayName(), '');
    }
    updateProfileHeader();
    if (state.activeView === 'lobby') renderLobbyView();
    showToast('Signed out.');
    connectGlobalChat();
    refreshRejoinMatchOffer(true);
  }

  function getCurrentAppVersion() {
    return (state.platformInfo && state.platformInfo.appVersion) || platform.APP_VERSION || '0.30.3';
  }

  const {
    updateFooterVersionDisplay, applyUpdaterStatus, triggerUpdateCheck,
  } = window.createClientUpdater({
    state, platform, $, getCurrentAppVersion, showToast, renderProtocolMismatchBanner,
    renderOutdatedVersionBanner, modalsCtrl,
  });

  function extractBarePlayerName(raw) {
    const s = String(raw || '').trim();
    if (!s) return '';
    const seatMatch = /^(?:Green|Red|Blue|Black)\s*\((.*)\)$/i.exec(s);
    const inner = (seatMatch ? seatMatch[1] : s).trim();
    if (window.AntsNameLetters && typeof window.AntsNameLetters.split === 'function') {
      const parts = window.AntsNameLetters.split(inner);
      if (parts && parts.name) return parts.name.trim().toLowerCase();
    }
    return inner.replace(/^\[[^\]\s]{2,5}\]\s+/, '').trim().toLowerCase();
  }

  function findLiveMatchForPresence(p) {
    const liveList = state.hub && Array.isArray(state.hub.live) ? state.hub.live : [];
    if (!liveList.length || !p) return null;
    const bare = extractBarePlayerName(p.name);
    if (bare) {
      for (let i = 0; i < liveList.length; i++) {
        const match = liveList[i];
        if (!match || !Array.isArray(match.players)) continue;
        for (let j = 0; j < match.players.length; j++) {
          if (extractBarePlayerName(match.players[j]) === bare) return match;
        }
      }
    }
    if (Number.isInteger(p.slot) && p.slot > 0) {
      for (let i = 0; i < liveList.length; i++) {
        const match = liveList[i];
        if (match && Number.isInteger(match.slot) && match.slot === p.slot) return match;
      }
    }
    return null;
  }

  function findLobbyForPresence(p) {
    const lobbies = state.hub && Array.isArray(state.hub.lobbies) ? state.hub.lobbies : [];
    if (!lobbies.length || !p) return null;
    const rawCode = typeof p.code === 'string' ? p.code.trim().toLowerCase() : '';
    const bare = extractBarePlayerName(p.name);
    for (let i = 0; i < lobbies.length; i++) {
      const room = lobbies[i];
      if (!room || room.private === true) continue;
      if (rawCode && typeof room.code === 'string' && room.code.trim().toLowerCase() === rawCode) return room;
      if (bare && typeof room.host === 'string' && extractBarePlayerName(room.host) === bare) return room;
    }
    return null;
  }

  const STALE_PLAY_RECONCILE_GRACE_MS = 10000;

  function resolvePlayerPresence(p, opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const st = String((p && (p.state || p.status || p.at)) || 'look').toLowerCase();
    const isPrivate = Boolean(p && (p.priv === true || p.pub === false));
    const isSolo = Boolean(p && p.solo === true && !isPrivate);
    const mapLabel = !isPrivate && p && p.map ? formatMapLabel(p.map) : '';
    const rawCode = !isPrivate && p && typeof p.code === 'string' && p.code ? p.code : '';
    const explicitSlot = !isPrivate && p && Number.isInteger(p.slot) && p.slot > 0 ? p.slot : 0;
    let derivedSlot = 0;
    if (!explicitSlot && rawCode && !isPrivate) {
      if (typeof parseRoomSlotSafe === 'function') {
        derivedSlot = parseRoomSlotSafe(rawCode) || 0;
      } else {
        const m = /^room-([1-9]\d*)$/i.exec(rawCode);
        derivedSlot = m ? parseInt(m[1], 10) : 0;
      }
    }
    let slotNum = isPrivate ? 0 : (explicitSlot || derivedSlot);
    const trackKey = p && (p.rowId ? `id:${p.rowId}` : `n:${String(p.name || '').toLowerCase()}`);

    if (st.includes('play') || st.includes('game')) {
      const isSelfIdle = Boolean(
        o.isSelfRow &&
        !state.gameRunning &&
        !state.gameLaunching &&
        !state.rejoinLaunching &&
        !(state.lobby && state.lobby.starting)
      );
      const matchedLive = !isPrivate && !isSolo ? findLiveMatchForPresence(p) : null;
      if (matchedLive && !slotNum && Number.isInteger(matchedLive.slot) && matchedLive.slot > 0) {
        slotNum = matchedLive.slot;
      }
      if ((isPrivate || isSolo) && isSelfIdle && typeof o.onSelfStalePlay === 'function') {
        const selfPlaySig = `${isSolo ? 'solo' : 'priv'}|${p && p.map ? p.map : ''}`;
        if (state.lastSelfOpaquePlayResyncSig !== selfPlaySig) {
          state.lastSelfOpaquePlayResyncSig = selfPlaySig;
          o.onSelfStalePlay();
        }
      }
      if (!isPrivate && !isSolo && state.hub && state.hub.online === true) {
        if (matchedLive) {
          if (trackKey && state.unmatchedPlaySince) state.unmatchedPlaySince.delete(trackKey);
        } else {
          const nowMs = Date.now();
          let firstAt = nowMs;
          if (trackKey && state.unmatchedPlaySince) {
            if (state.unmatchedPlaySince.has(trackKey)) {
              firstAt = state.unmatchedPlaySince.get(trackKey);
            } else {
              state.unmatchedPlaySince.set(trackKey, nowMs);
            }
          }
          const hasZeroLiveMatches = Array.isArray(state.hub.live) && state.hub.live.length === 0;
          const staleExceeded = isSelfIdle || (nowMs - firstAt >= STALE_PLAY_RECONCILE_GRACE_MS);
          if (staleExceeded && (isSelfIdle || hasZeroLiveMatches || !matchedLive)) {
            if (isSelfIdle && typeof o.onSelfStalePlay === 'function') {
              o.onSelfStalePlay();
            }
            const fallbackLobby = findLobbyForPresence(p);
            if (fallbackLobby) {
              const fbSlot = Number.isInteger(fallbackLobby.slot) && fallbackLobby.slot > 0
                ? fallbackLobby.slot
                : (typeof parseRoomSlotSafe === 'function' ? parseRoomSlotSafe(fallbackLobby.code) : 0);
              const fbMap = fallbackLobby.map ? formatMapLabel(fallbackLobby.map) : '';
              const fbDetail = fbSlot > 0
                ? (fbMap ? `Lobby #${fbSlot} \u00b7 ${fbMap}` : `Lobby #${fbSlot} \u00b7 Waiting`)
                : (fbMap ? `In Lobby \u00b7 ${fbMap}` : 'In Lobby');
              return {
                dotCls: 'wait',
                statusCls: 'wait',
                isActive: true,
                detail: fbDetail,
                joinCode: fallbackLobby.code || '',
                slot: fbSlot,
              };
            }
            return {
              dotCls: 'look',
              statusCls: '',
              isActive: false,
              detail: 'Looking for a game',
              joinCode: '',
              slot: 0,
            };
          }
        }
      }

      const effectiveMapLabel = mapLabel || (matchedLive && matchedLive.map ? formatMapLabel(matchedLive.map) : '');
      const isOnlineSolo = !isPrivate && !isSolo && Number(p && p.n) === 1;
      let detail = (p && p.detail) || '';
      if (!detail) {
        if (isPrivate) detail = 'Private Match';
        else if (isSolo || isOnlineSolo) {
          if (effectiveMapLabel && slotNum > 0) detail = `Playing Solo \u00b7 ${effectiveMapLabel} (#${slotNum})`;
          else if (effectiveMapLabel) detail = `Playing Solo \u00b7 ${effectiveMapLabel}`;
          else if (slotNum > 0) detail = `Playing Solo (#${slotNum})`;
          else detail = 'Playing Solo';
        }
        else if (effectiveMapLabel && slotNum > 0) detail = `Playing \u00b7 ${effectiveMapLabel} (#${slotNum})`;
        else if (effectiveMapLabel) detail = `Playing \u00b7 ${effectiveMapLabel}`;
        else if (slotNum > 0) detail = `Playing (#${slotNum})`;
        else detail = 'Playing';
      }
      return {
        dotCls: 'play',
        statusCls: 'play',
        isActive: true,
        detail,
        joinCode: '',
        slot: slotNum,
      };
    }
    if (o.isSelfRow && state.lastSelfOpaquePlayResyncSig) {
      state.lastSelfOpaquePlayResyncSig = '';
    }
    if (trackKey && state.unmatchedPlaySince) {
      state.unmatchedPlaySince.delete(trackKey);
    }
    if (st === 'watch' || st.includes('spectat')) {
      return {
        dotCls: 'watch',
        statusCls: 'watch',
        isActive: true,
        detail: (p && p.detail) || (mapLabel ? `Spectating \u00b7 ${mapLabel}` : 'Spectating'),
        joinCode: '',
        slot: 0,
      };
    }
    if (st.includes('wait') || st.includes('room') || st.includes('lobby')) {
      if (!isPrivate && !slotNum) {
        const matchedLobby = findLobbyForPresence(p);
        if (matchedLobby) {
          slotNum = Number.isInteger(matchedLobby.slot) && matchedLobby.slot > 0
            ? matchedLobby.slot
            : (typeof parseRoomSlotSafe === 'function' ? parseRoomSlotSafe(matchedLobby.code) : 0);
        }
      }
      let detail = (p && p.detail) || '';
      if (!detail) {
        if (isPrivate) detail = 'Private Lobby';
        else if (slotNum > 0 && mapLabel) detail = `Lobby #${slotNum} \u00b7 ${mapLabel}`;
        else if (slotNum > 0) detail = `Lobby #${slotNum} \u00b7 Waiting`;
        else if (mapLabel) detail = `In Lobby \u00b7 ${mapLabel}`;
        else detail = 'In Lobby';
      }
      return {
        dotCls: 'wait',
        statusCls: 'wait',
        isActive: true,
        detail,
        joinCode: !isPrivate && rawCode ? rawCode : '',
        slot: slotNum,
      };
    }
    return {
      dotCls: 'look',
      statusCls: '',
      isActive: false,
      detail: (p && p.detail) || 'Looking for a game',
      joinCode: '',
      slot: 0,
    };
  }

  function renderSidebarPlayers() {
    const list = $('playerList');
    if (!list) return;
    const checkJoinableRoom =
      typeof isListedLobbyJoinableSafe === 'function'
        ? isListedLobbyJoinableSafe
        : (room) =>
            Boolean(
              room &&
              room.private !== true &&
              typeof room.code === 'string' &&
              room.code.trim() &&
              room.starting !== true &&
              (typeof room.free === 'number' && Number.isFinite(room.free)
                ? room.free > 0
                : Math.max(1, Math.min(4, Number(room.size) || 4)) - ((Number(room.people) || 0) + (Number(room.bots) || 0)) > 0)
            );
    const admins = [];
    const mods = [];
    const playing = [];
    const spectating = [];
    const waiting = [];
    const looking = [];

    const myNameLowerForResolve = getActivePlayerName().toLowerCase();
    let needSelfPresenceResync = false;
    if (state.onlinePlayers.length > 0) {
      for (const p of state.onlinePlayers) {
        if (!p || typeof p.name !== 'string') continue;
        const isSelfRow = isSelfWhoRow(p, myNameLowerForResolve);
        const pres = resolvePlayerPresence(p, {
          isSelfRow,
          onSelfStalePlay: () => { needSelfPresenceResync = true; },
        });
        const enriched = { ...p, _pres: pres };
        if (isAdminRole(p.role)) {
          if (state.sidebarFilter !== 'active' || pres.isActive) admins.push(enriched);
          continue;
        }
        if (isModRole(p.role)) {
          if (state.sidebarFilter !== 'active' || pres.isActive) mods.push(enriched);
          continue;
        }
        if (pres.dotCls === 'play') playing.push(enriched);
        else if (pres.dotCls === 'watch') spectating.push(enriched);
        else if (pres.dotCls === 'wait') waiting.push(enriched);
        else looking.push(enriched);
      }
      if (needSelfPresenceResync) {
        if (!state.gameRunning && !state.gameLaunching && !state.rejoinLaunching && !(state.lobby && state.lobby.starting)) {
          state.activeMatchMeta = null;
          state.gameLaunchKind = '';
        }
        sendHubPresence(true);
      }
    } else {
      for (const match of state.hub.live) {
        const mapLabel = formatMapLabel(match.map);
        const matchSlot = Number.isInteger(match.slot) && match.slot > 0 ? match.slot : 0;
        const playDetail = matchSlot > 0 ? `Playing \u00b7 ${mapLabel} (#${matchSlot})` : `Playing \u00b7 ${mapLabel}`;
        for (const raw of Array.isArray(match.players) ? match.players : []) {
          const m = /^(Green|Red|Blue|Black)(?: \((.*)\))?$/.exec(String(raw));
          const name = m ? m[2] || m[1] : String(raw);
          if (!/\(bot/i.test(name)) {
            playing.push({
              name,
              state: 'play',
              map: match.map,
              slot: matchSlot,
              detail: playDetail,
              _pres: { dotCls: 'play', statusCls: 'play', isActive: true, detail: playDetail, joinCode: '', slot: matchSlot },
            });
          }
        }
      }
      for (const room of state.hub.lobbies) {
        const slotNum = Number.isInteger(room.slot) && room.slot > 0 ? room.slot : parseRoomSlotSafe(room.code);
        const roomJoinable = checkJoinableRoom(room);
        const detail = room.private
          ? 'Private Lobby'
          : (slotNum > 0 ? `Lobby #${slotNum} \u00b7 ${formatMapLabel(room.map)}` : `${formatMapLabel(room.map)} \u00b7 ${room.people || 1}/${room.size || 4}`);
        waiting.push({
          name: room.host || 'Host',
          state: 'wait',
          pub: !room.private,
          slot: slotNum,
          detail,
          code: roomJoinable ? room.code : '',
          _pres: { dotCls: 'wait', statusCls: 'wait', isActive: true, detail, joinCode: roomJoinable ? room.code : '', slot: slotNum },
        });
      }
    }

    const myNameLower = getActivePlayerName().toLowerCase();
    const baseUrl = platform.normalizeServerUrl(state.settings.serverUrl);
    const activeRoomLower = state.lobby && state.lobby.roomCode ? state.lobby.roomCode.toLowerCase() : '';
    const hasChatMenu = Boolean(chatPlusCtrl);
    const isOnlineState = Boolean(state.hub.online || state.wsConnected);
    const reconcileWithHubLobbies = Boolean(state.hub && state.hub.online === true);
    const listedPublicCodes = new Set();
    const hubLobbies = state.hub && Array.isArray(state.hub.lobbies) ? state.hub.lobbies : [];
    for (let i = 0; i < hubLobbies.length; i++) {
      const room = hubLobbies[i];
      if (checkJoinableRoom(room)) {
        listedPublicCodes.add(room.code.toLowerCase());
      }
    }

    const sortSignedInFirst = (arr) => arr.slice().sort((a, b) => Number(Boolean(a && a.guest)) - Number(Boolean(b && b.guest)));
    const groupSpecs = [
      ['Administrators', admins],
      ['Moderators', mods],
      ['Playing', sortSignedInFirst(playing)],
      ['Spectating', sortSignedInFirst(spectating)],
      ['Waiting', sortSignedInFirst(waiting)],
    ];
    if (state.sidebarFilter !== 'active') groupSpecs.push(['Looking', sortSignedInFirst(looking)]);

    const preparedGroups = [];
    const sigParts = [hasChatMenu ? '1' : '0', isOnlineState ? '1' : '0'];
    for (let g = 0; g < groupSpecs.length; g++) {
      const title = groupSpecs[g][0];
      const items = groupSpecs[g][1];
      if (!items.length) continue;
      const slice = items.slice(0, 60);
      const rows = [];
      sigParts.push(`G:${title}:${items.length}`);
      for (let i = 0; i < slice.length; i++) {
        const item = slice[i];
        const pres = item._pres || resolvePlayerPresence(item);
        const isGuest = Boolean(item && item.guest === true);
        const rawName = item.name || 'Player';
        const displayName = isGuest ? (rawName.replace(/\s+\(Guest\)$/i, '').trim() || rawName) : rawName;
        const isSelfRow = isSelfWhoRow(item, myNameLower);
        const seatPing = lookupActiveLobbySeatPing(item, isSelfRow);
        const selfPing = isSelfRow ? normalizePingMs(state.myPingMs) : null;
        const directPing = normalizePingMs(item.ping);
        // During a game the lobby seat and minimized renderer can both be stale.
        const inGame = item.at === 'play' || item.at === 'watch' || (isSelfRow && state.gameRunning);
        const pingVal = inGame && directPing !== null ? directPing : (seatPing ?? selfPing ?? directPing);
        const selfAvatarFallback =
          !isGuest &&
          state.wsAuthenticated &&
          state.discordUser &&
          (state.discordUser.name === item.name ||
            (state.discordUser.nick && state.discordUser.nick === item.name))
            ? state.discordUser.avatarUrl
            : '';
        const rawPic = isGuest ? '' : (item.pic || item.avatar || selfAvatarFallback);
        const avatarUrl = rawPic
          ? (typeof resolveRenderableAvatarUrl === 'function'
            ? resolveRenderableAvatarUrl(rawPic, baseUrl)
            : resolveSafeAvatarUrl(rawPic, baseUrl))
          : '';
        const initial = getAvatarInitialSafe(displayName || '?');
        const tag = !isGuest && typeof item.tag === 'string' ? item.tag : '';
        const role = isGuest ? 'none' : (item.role || 'none');
        const rowId = Number.isInteger(item.rowId) && item.rowId > 0 ? item.rowId : 0;
        const joinCode = isGuest ? '' : (pres.joinCode || '');
        const slot = isGuest ? 0 : (pres.slot || 0);
        const joinCodeLower = joinCode ? joinCode.toLowerCase() : '';
        const isListedPublicRoom = !reconcileWithHubLobbies || (Boolean(joinCodeLower) && listedPublicCodes.has(joinCodeLower));
        const canJoinRoom = Boolean(joinCode) && isListedPublicRoom && !(activeRoomLower && activeRoomLower === joinCodeLower);
        const clientPlatform = typeof item.client === 'string' ? item.client : '';
        const clientVersion = typeof item.client_ver === 'string' ? item.client_ver : '';
        sigParts.push(
          `${rowId}\x1f${isGuest ? 1 : 0}\x1f${displayName}\x1f${tag}\x1f${role}\x1f${isSelfRow ? 1 : 0}\x1f${initial}\x1f${avatarUrl}\x1f${pres.dotCls}\x1f${pres.statusCls}\x1f${pres.detail}\x1f${joinCode}\x1f${slot}\x1f${canJoinRoom ? 1 : 0}\x1f${pingVal === null ? '' : pingVal}\x1f${clientPlatform}\x1f${clientVersion}`
        );
        rows.push({
          item,
          pres,
          isGuest,
          displayName,
          isSelfRow,
          pingVal,
          avatarUrl,
          initial,
          tag,
          role,
          rowId,
          joinCode,
          slot,
          canJoinRoom,
          clientPlatform,
          clientVersion,
        });
      }
      preparedGroups.push({ title, total: items.length, rows });
    }

    const sidebarSig = sigParts.join('\x1e');
    if (list.firstChild && state.lastSidebarPlayersSig === sidebarSig) {
      return;
    }
    state.lastSidebarPlayersSig = sidebarSig;
    clearNode(list);

    for (let g = 0; g < preparedGroups.length; g++) {
      const grp = preparedGroups[g];
      const group = el('div');
      const head = el('div', 'p-group-label');
      head.appendChild(el('span', '', grp.title));
      head.appendChild(el('span', '', String(grp.total)));
      group.appendChild(head);

      for (let i = 0; i < grp.rows.length; i++) {
        const r = grp.rows[i];
        const rowInteractive = Boolean(!r.isGuest || chatPlusCtrl);
        const rowCls = [
          'p-row',
          r.isGuest ? 'p-row-guest' : '',
          rowInteractive ? 'is-interactive' : '',
        ].filter(Boolean).join(' ');
        const row = el('div', rowCls);
        if (rowInteractive) {
          row.setAttribute('tabindex', '0');
        }
        const { node: pingBars, tooltip: pingTooltip } = buildPingBars(r.pingVal, 'Ping unavailable', { playerName: r.displayName });
        row.title = rowInteractive
          ? `${r.pres.detail} \u00b7 ${pingTooltip} \u00b7 Right-click for options`
          : `${r.pres.detail} \u00b7 ${pingTooltip}`;
        const playerMenuPayload = {
          name: r.displayName,
          tag: r.tag,
          role: r.role,
          isOnline: true,
          pingMs: r.pingVal,
          ...(r.isSelfRow ? { isSelf: true } : {}),
          ...(r.isGuest ? { guest: true, isGuest: true, ...(r.rowId > 0 ? { guestHandle: `g${r.rowId}` } : {}) } : {}),
          state: r.pres.dotCls,
          detail: r.pres.detail,
          joinCode: r.canJoinRoom ? r.joinCode : '',
          slot: r.canJoinRoom ? r.slot : 0,
          ...(r.rowId > 0 ? { rowId: r.rowId } : {}),
          ...(r.clientPlatform ? { clientPlatform: r.clientPlatform } : {}),
          ...(r.clientVersion ? { clientVersion: r.clientVersion } : {}),
        };
        if (chatPlusCtrl) {
          row.addEventListener('contextmenu', (ev) => {
            ev.preventDefault();
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu(playerMenuPayload, ev);
          });
          row.addEventListener('click', (ev) => {
            if (ev && ev.target && typeof ev.target.closest === 'function' && ev.target.closest('button, a')) return;
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu(playerMenuPayload, row);
          });
          row.addEventListener('keydown', (ev) => {
            if ((ev.shiftKey && ev.key === 'F10') || ev.key === 'ContextMenu') {
              ev.preventDefault();
              chatPlusCtrl.openPlayerMenu(playerMenuPayload, row);
            }
          });
        }

        const av = el('div', r.isGuest ? 'p-av p-av-guest' : 'p-av');
        if (r.avatarUrl) {
          const fallbackText = document.createTextNode(r.initial);
          av.appendChild(fallbackText);
          const img = el('img');
          img.alt = r.item.name || '';
          if (img.style) {
            img.style.position = 'absolute';
            img.style.inset = '0';
            img.style.opacity = '0';
          }
          const revealImg = () => {
            if (img.style) {
              img.style.opacity = '';
              img.style.position = '';
              img.style.inset = '';
            }
            if (fallbackText.parentNode === av) av.removeChild(fallbackText);
          };
          img.onload = revealImg;
          img.onerror = () => {
            if (typeof markAvatarUrlFailed === 'function') markAvatarUrlFailed(r.avatarUrl);
            if (img.parentNode === av) av.removeChild(img);
            if (fallbackText.parentNode !== av) {
              av.insertBefore(fallbackText, av.firstChild);
            }
            state.lastSidebarPlayersSig = '';
          };
          img.src = r.avatarUrl;
          av.appendChild(img);
          if (img.complete && img.naturalWidth > 0) {
            revealImg();
          }
        } else {
          av.appendChild(document.createTextNode(r.initial));
        }
        av.appendChild(el('span', `p-dot ${r.pres.dotCls}`));
        row.appendChild(av);

        const info = el('div', 'p-info');
        const nameEl = el('div', 'p-name');
        nameEl.title = pingTooltip;
        const nameText = el('span', 'p-name-text');
        appendNameWithTagSafe(nameText, r.displayName, r.tag);
        nameEl.appendChild(nameText);
        if (r.isSelfRow) {
          nameEl.appendChild(el('span', 'p-you-badge', 'YOU'));
        }
        if (r.isGuest) {
          nameEl.appendChild(el('span', 'p-guest-badge', 'Guest'));
        } else {
          appendRoleBadge(nameEl, r.item.role);
        }
        info.appendChild(nameEl);
        info.appendChild(el('div', `p-status ${r.pres.statusCls}`.trim(), r.pres.detail));
        row.appendChild(info);

        const rightMeta = el('div', 'p-right-meta');
        if (r.canJoinRoom) {
          const joinBtn = el('button', 'p-join', 'Join');
          joinBtn.type = 'button';
          joinBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            setMobilePlayersDrawer(false);
            joinOnlineRoom(r.joinCode, r.slot || null);
          });
          rightMeta.appendChild(joinBtn);
        }
        rightMeta.appendChild(pingBars);
        if (chatPlusCtrl) {
          const moreBtn = el('button', 'p-more-btn', '\u22ef');
          moreBtn.type = 'button';
          moreBtn.title = `Player actions for ${r.displayName}`;
          moreBtn.setAttribute('aria-label', `Player actions for ${r.displayName}`);
          moreBtn.addEventListener('click', (ev) => {
            ev.stopPropagation();
            chatPlusCtrl.openPlayerMenu(playerMenuPayload, moreBtn);
          });
          rightMeta.appendChild(moreBtn);
        }
        row.appendChild(rightMeta);
        group.appendChild(row);
      }
      list.appendChild(group);
    }

    if (!list.firstChild) {
      const empty = el('div', 'p-status', isOnlineState ? 'No players listed right now.' : 'Offline — Bot matches available.');
      empty.style.padding = '12px 4px';
      list.appendChild(empty);
    }
  }

  function renderSidebarAntShowcase() {
    const stage = $('sidebarShowcaseStage');
    const tagEl = $('sidebarShowcaseTag');
    const labelEl = $('sidebarShowcaseLabel');
    if (!stage || !SIDEBAR_ANT_SHOWCASE.length) return;
    const item = SIDEBAR_ANT_SHOWCASE[state.sidebarShowcaseIdx % SIDEBAR_ANT_SHOWCASE.length];
    clearNode(stage);

    const flankImg = el('img', 'sidebar-ant-flank');
    flankImg.src = lobbyArtSrcForFile(item.flank);
    flankImg.alt = '';
    flankImg.loading = 'lazy';
    flankImg.setAttribute('aria-hidden', 'true');
    flankImg.style.setProperty('--ant-scale', String(SIDEBAR_ANT_OPTICAL_SCALE[item.flank] || 1));
    flankImg.onerror = () => { flankImg.style.display = 'none'; };
    stage.appendChild(flankImg);

    const primaryImg = el('img', 'sidebar-ant-primary');
    primaryImg.src = lobbyArtSrcForFile(item.primary);
    primaryImg.alt = '';
    primaryImg.loading = 'lazy';
    primaryImg.setAttribute('aria-hidden', 'true');
    primaryImg.style.setProperty('--ant-scale', String(SIDEBAR_ANT_OPTICAL_SCALE[item.primary] || 1));
    primaryImg.onerror = () => { primaryImg.style.display = 'none'; };
    stage.appendChild(primaryImg);

    if (tagEl) tagEl.textContent = item.tag;
    if (labelEl) labelEl.textContent = item.label;
  }

  function initSidebarAntShowcase() {
    renderSidebarAntShowcase();
    const box = $('sidebarAntShowcase');
    const cycleNext = () => {
      state.sidebarShowcaseIdx = (state.sidebarShowcaseIdx + 1) % SIDEBAR_ANT_SHOWCASE.length;
      renderSidebarAntShowcase();
    };
    if (box) {
      box.addEventListener('click', cycleNext);
      box.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter' || ev.key === ' ') {
          ev.preventDefault();
          cycleNext();
        }
      });
    }
    if (state.sidebarShowcaseTimer) clearInterval(state.sidebarShowcaseTimer);
    state.sidebarShowcaseTimer = setInterval(() => {
      if (!document.hidden) cycleNext();
    }, 16000);
  }

  const {
    getLegalOrigin, syncLegalLinks, clearDesktopHandoffBar, renderWebDesktopAppCta,
    probeLocalDesktopApp, openInstalledDesktopApp,
  } = window.createDesktopHandoff({
    state, platform, $, DESKTOP_BEACON_URL, parseRoomSlotSafe, leaveLobby, showToast,
  });

  // ==================== EVENT WIRING ====================
  function wireChatResize(handle, dock) {
    const key = 'ants_chat_height';
    let drag = null;
    // CSS caps the preferred height for the current viewport and room.
    // Keep the preference intact when the window temporarily gets smaller.
    try {
      const saved = Number(localStorage.getItem(key));
      if (Number.isFinite(saved) && saved > 0) dock.style.height = `${saved}px`;
    } catch (_err) {}

    function bounds() {
      const style = getComputedStyle(dock);
      return { min: parseFloat(style.minHeight), max: Math.floor(parseFloat(style.maxHeight)) };
    }
    function syncRange() {
      if (!handle.offsetHeight) return;
      const { min, max } = bounds();
      handle.setAttribute('aria-valuemin', min);
      handle.setAttribute('aria-valuemax', max);
      handle.setAttribute('aria-valuenow', Math.min(max, dock.offsetHeight));
    }
    function resize(height, { min, max }) {
      dock.style.height = `${Math.max(min, Math.min(max, Math.round(height)))}px`;
    }
    function save() {
      try { localStorage.setItem(key, String(parseFloat(dock.style.height))); } catch (_err) {}
    }
    const observer = new ResizeObserver(syncRange);
    observer.observe(dock);
    // Entering a room can change the maximum without changing the dock size.
    observer.observe($('viewLobby'));
    window.addEventListener('resize', syncRange);

    handle.addEventListener('pointerdown', (event) => {
      if (drag || !event.isPrimary || event.button !== 0) return;
      handle.setPointerCapture(event.pointerId);
      drag = { id: event.pointerId, y: event.clientY, height: dock.offsetHeight,
        previous: dock.style.height, limits: bounds() };
      handle.classList.add('dragging');
    });
    handle.addEventListener('pointermove', (event) => {
      if (drag && event.pointerId === drag.id) {
        resize(drag.height + drag.y - event.clientY, drag.limits);
      }
    });
    function finish(event) {
      if (!drag || event.pointerId !== drag.id) return;
      if (event.type === 'pointerup' && event.clientY !== drag.y) {
        resize(drag.height + drag.y - event.clientY, drag.limits);
        save();
      } else {
        dock.style.height = drag.previous;
      }
      drag = null;
      handle.classList.remove('dragging');
    }
    for (const type of ['pointerup', 'pointercancel', 'lostpointercapture']) {
      handle.addEventListener(type, finish);
    }
    handle.addEventListener('keydown', (event) => {
      if (drag) return;
      const limits = bounds();
      const heights = { ArrowUp: dock.offsetHeight + 16, ArrowDown: dock.offsetHeight - 16,
        Home: limits.min, End: limits.max };
      if (!Object.hasOwn(heights, event.key)) return;
      event.preventDefault();
      event.stopPropagation();
      resize(heights[event.key], limits);
      save();
    });
  }

  function wireEvents() {
    $('brandHome').addEventListener('click', () => setActiveView('hub'));
    $('btnPlay').addEventListener('click', () => {
      if (state.lobby.roomCode && state.activeView !== 'lobby') {
        setActiveView('lobby');
        return;
      }
      if (state.activeView === 'lobby' && state.lobby.roomCode) return;
      modalsCtrl.openHostPrompt(null);
    });
    const navTutorialBtn = $('btnNavTutorial');
    if (navTutorialBtn) {
      navTutorialBtn.addEventListener('click', () => launchTutorial());
    }
    const hideNavTutorialBtn = $('btnHideNavTutorial');
    if (hideNavTutorialBtn) {
      hideNavTutorialBtn.addEventListener('click', () => hideTutorialNavBanner());
    }
    const activeRoomReturnBtn = $('btnActiveRoomReturn');
    if (activeRoomReturnBtn) {
      activeRoomReturnBtn.addEventListener('click', () => setActiveView('lobby'));
    }
    const activeRoomLeaveBtn = $('btnActiveRoomLeave');
    if (activeRoomLeaveBtn) {
      activeRoomLeaveBtn.addEventListener('click', () => leaveLobby({ stayOnCurrentView: true }));
    }
    const returnLobbyRoomBtn = $('btnReturnLobbyRoom');
    if (returnLobbyRoomBtn) {
      returnLobbyRoomBtn.addEventListener('click', () => handleReturnToHeldRoom());
    }
    const rejoinMatchBtn = $('btnRejoinMatch');
    if (rejoinMatchBtn) {
      rejoinMatchBtn.addEventListener('click', () => handleRejoinActiveMatch());
    }
    const dismissRejoinBtn = $('btnDismissRejoinMatch');
    if (dismissRejoinBtn) {
      dismissRejoinBtn.addEventListener('click', () => handleDismissRejoinMatch());
    }
    $('tabLobbies').addEventListener('click', () => setActiveView('hub'));
    $('watchBack').addEventListener('click', backToHistory);
    window.addEventListener('message', (event) => {
      const frame = $('watchFrame');
      if (!frame || event.source !== frame.contentWindow || event.origin !== new URL(frame.src).origin) return;
      if (event.data?.ants === 'replay-leave') backToHistory();
      if (typeof event.data?.file !== 'string') return;
      if (event.data.ants === 'watch-replay') openViewer('replay', event.data.file);
      if (event.data.ants === 'replay-kept') {
        $('watchPopOut').href = platform.viewerUrl('replay', event.data.file, state.settings.serverUrl);
      }
    });
    $('tabHistory').addEventListener('click', () => {
      if (state.activeView === 'watch') return backToHistory();
      if (state.activeView === 'history' && typeof historyCtrl.closeMatch === 'function' && typeof historyCtrl.getActiveMatchId === 'function' && historyCtrl.getActiveMatchId()) {
        historyCtrl.closeMatch();
        return;
      }
      if (typeof historyCtrl.setPlayerFilter === 'function') {
        const selfName = String(getActivePlayerName() || '').trim();
        if (selfName) historyCtrl.setPlayerFilter(selfName);
      }
      setActiveView('history');
    });
    const tabMapMaker = $('tabMapMaker');
    if (tabMapMaker) tabMapMaker.addEventListener('click', () => setActiveView('mapmaker'));
    const mmFrame = $('mapMakerFrame');
    if (mmFrame) {
      mmFrame.addEventListener('load', () => {
        if (state.mapMakerPendingUrl) {
          state.mapMakerLoadedUrl = state.mapMakerPendingUrl;
          state.mapMakerPendingUrl = '';
        }
        syncThemeToMapMakerFrame(state.settings.theme);
      });
      mmFrame.addEventListener('error', () => {
        state.mapMakerLoadedUrl = '';
        state.mapMakerPendingUrl = '';
      });
    }
    $('profilePill').addEventListener('click', () => {
      if (nameSheetCtrl) nameSheetCtrl.open();
      else modalsCtrl.openSettingsModal('account');
    });
    const settingsBtn = $('btnOpenSettings');
    if (settingsBtn) {
      settingsBtn.addEventListener('click', () => modalsCtrl.openSettingsModal('appearance'));
    }

    const openDesktopBtn = $('btnOpenDesktopApp');
    if (openDesktopBtn) openDesktopBtn.addEventListener('click', () => openInstalledDesktopApp({ tryBeacon: true }));
    const launchInstalledBtn = $('btnLaunchInstalledApp');
    if (launchInstalledBtn) {
      launchInstalledBtn.addEventListener('click', () => openInstalledDesktopApp({ tryBeacon: false }));
    }
    const handoffRejoinBtn = $('btnDesktopHandoffRejoin');
    if (handoffRejoinBtn) {
      handoffRejoinBtn.addEventListener('click', () => {
        const handoff = state.desktopHandoff;
        clearDesktopHandoffBar();
        if (handoff && handoff.roomCode) {
          joinOnlineRoom(handoff.roomCode, handoff.slotNumber);
        }
      });
    }
    const handoffDismissBtn = $('btnDesktopHandoffDismiss');
    if (handoffDismissBtn) {
      handoffDismissBtn.addEventListener('click', () => clearDesktopHandoffBar());
    }

    $('hubFilterPills').querySelectorAll('.pill').forEach((pill) => {
      pill.addEventListener('click', () => {
        hideLiveStats();
        state.hubFilter = pill.dataset.filter || 'all';
        $('hubFilterPills').querySelectorAll('.pill').forEach((p) => p.classList.toggle('active', p === pill));
        renderHubView();
      });
    });

    $('hubViewToggle').querySelectorAll('.view-toggle-btn').forEach((btn) => {
      btn.addEventListener('click', () => applyLobbyViewMode(btn.dataset.vmode, true));
    });

    $('btnQuickJoin').addEventListener('click', () => {
      const code = $('joinCodeInput').value.trim();
      if (code) joinOnlineRoom(code);
      else {
        const list = (state.hub.layout && state.hub.layout.lobbies) || state.hub.lobbies;
        const firstOpen = list.find((r) => isListedLobbyJoinableSafe(r));
        if (firstOpen) joinOnlineRoom(firstOpen.code, firstOpen.slot || null, { wsPath: firstOpen.ws_path || '' });
        else showToast('No open rooms to quick-join. Enter a room code or host a game!', true);
      }
    });
    $('joinCodeInput').addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); $('btnQuickJoin').click(); } });
    $('challengeOptions')?.addEventListener('click', configureChallenge);
    $('btnChallenge')?.addEventListener('click', () => challengeBot());
    $('btnToggleRatedChallenge')?.addEventListener('click', () => toggleRatedChallenge());
    $('btnSlayers')?.addEventListener('click', showSlayers);
    $('btnRoomSlayers')?.addEventListener('click', showSlayers);
    $('btnHistorySlayers')?.addEventListener('click', showSlayers);
    $('btnQuickHost').addEventListener('click', () => modalsCtrl.openHostPrompt(null));

    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.addEventListener('click', () => {
        if (state.lobby.connected && !state.lobby.isLeader) return;
        const nextVis = btn.dataset.vis === 'invite' ? 'invite' : 'public';
        const prevVis = state.lobby.visibility;
        const curCode = state.lobby.roomCode || '';
        const isRandomPrivateCode = /^p[1-9][0-9]{0,5}-[a-z0-9]{8,}$/i.test(curCode);
        const needsPrivateRotation =
          nextVis === 'invite' &&
          (prevVis === 'public' || state.lobby.wasEverPublic || !isRandomPrivateCode);

        if (needsPrivateRotation) {
          const slot = state.lobby.slotNumber || parseRoomSlotSafe(curCode) || 1;
          const freshCode = roomCodeForSlotSafe(slot, true);
          const wasConnected = Boolean(state.lobbyClient);
          if (wasConnected) {
            disconnectLobbyClient('leave');
            sendRoomColorsSync('');
          }
          state.lobby.slotNumber = slot;
          state.lobby.visibility = 'invite';
          state.lobby.wasEverPublic = false;
          state.lobby.roomCode = freshCode;
          if (wasConnected && window.AntsLobbyNet) {
            connectLobbyClient({ code: freshCode, visibility: 'invite', isJoining: false });
          }
          showToast(`Private room code rotated (${freshCode}).`);
        } else {
          state.lobby.visibility = nextVis;
          if (nextVis === 'public') state.lobby.wasEverPublic = true;
          if (state.lobbyClient && state.lobbyClient.canAct() && state.lobbyClient.isLeader()) {
            state.lobby.pendingVisibility = nextVis;
            state.lobbyClient.setPublic(nextVis === 'public');
            setTimeout(() => pollHubState(), 250);
          } else if (!state.lobby.roomCode) {
            state.lobby.roomCode = roomCodeForSlotSafe(state.lobby.slotNumber || 1, nextVis === 'invite');
          }
        }
        renderLobbyView();
        sendHubPresence(true);
      });
    });
    $('btnLeaveLobby').addEventListener('click', () => leaveLobby());
    $('btnCopyInvite').addEventListener('click', async () => {
      if (state.lobby.connected && !state.lobby.isLeader && state.lobby.visibility !== 'public') {
        showToast('Only the lobby host can copy a private room invite link.', true);
        return;
      }
      const url = `${platform.normalizeServerUrl(state.settings.serverUrl)}/?room=${encodeURIComponent(state.lobby.roomCode)}`;
      try {
        if (navigator.clipboard && navigator.clipboard.writeText) {
          await navigator.clipboard.writeText(url);
          showToast(`Invite link copied (${state.lobby.roomCode})`);
          return;
        }
      } catch (_err) {}
      showToast(`Room code: ${state.lobby.roomCode}`);
    });
    const advBtn = $('btnAdvertiseRoom');
    if (advBtn) {
      const ADVERTISE_COOLDOWN_MS = 120000;
      advBtn.addEventListener('click', () => {
        if (state.lobby.connected && !state.lobby.isLeader) {
          showToast('Only the lobby host can advertise this game.', true);
          return;
        }
        if (!state.lobby.roomCode) return;
        if (!state.ws || state.ws.readyState !== WebSocket.OPEN || !state.wsAuthenticated) {
          showToast('Sign in to main chat to advertise your game.', true);
          return;
        }
        const now = Date.now();
        const leftMs = (state.lastAdvertiseAt || 0) + ADVERTISE_COOLDOWN_MS - now;
        if (leftMs > 0) {
          const secs = Math.ceil(leftMs / 1000);
          showToast(`You can advertise again in ${secs}s.`, true);
          return;
        }
        const url = `${platform.normalizeServerUrl(state.settings.serverUrl)}/?room=${encodeURIComponent(state.lobby.roomCode)}`;
        try {
          state.ws.send(JSON.stringify({ t: 'say', text: url }));
          state.lastAdvertiseAt = now;
          showToast('Posted lobby invite to main chat!');
          if (chatPlusCtrl && typeof chatPlusCtrl.scrollFeedToBottom === 'function') {
            chatPlusCtrl.scrollFeedToBottom($('globalChatFeed'));
          }
        } catch (_err) {
          showToast('Could not advertise game right now.', true);
        }
      });
    }

    const teamsFfaBtn = $('btnLobbyTeamsFfa');
    if (teamsFfaBtn) {
      teamsFfaBtn.addEventListener('click', () => setLobbyTeamsMode('ffa'));
    }
    const teamsOnBtn = $('btnLobbyTeamsOn');
    if (teamsOnBtn) {
      teamsOnBtn.addEventListener('click', () => setLobbyTeamsMode('teams'));
    }
    const ffaConfirmOverlay = $('ffaConfirmOverlay');
    if (ffaConfirmOverlay) {
      ffaConfirmOverlay.addEventListener('click', (ev) => {
        if (ev.target === ffaConfirmOverlay) {
          closeFfaStartConfirmModal({ restoreFocus: true });
        }
      });
    }
    const ffaConfirmDismissBtn = $('btnFfaConfirmDismiss');
    if (ffaConfirmDismissBtn) {
      ffaConfirmDismissBtn.addEventListener('click', () => {
        closeFfaStartConfirmModal({ restoreFocus: true });
      });
    }
    const ffaConfirmStartBtn = $('btnFfaConfirmStart');
    if (ffaConfirmStartBtn) {
      ffaConfirmStartBtn.addEventListener('click', () => {
        const chk = $('chkFfaConfirmDontAsk');
        if (chk && chk.checked) {
          const api = getTeamsApi();
          const storage = typeof window !== 'undefined' && window.localStorage ? window.localStorage : null;
          if (api && typeof api.setFfaConfirmOptOut === 'function') {
            api.setFfaConfirmOptOut(storage, true);
          }
        }
        closeFfaStartConfirmModal();
        launchFromLobby({ skipFfaConfirm: true });
      });
    }
    const ffaConfirmSetTeamsBtn = $('btnFfaConfirmSetTeams');
    if (ffaConfirmSetTeamsBtn) {
      ffaConfirmSetTeamsBtn.addEventListener('click', () => {
        closeFfaStartConfirmModal();
        focusAndHighlightLobbyTeamControls();
      });
    }
    const lobbyTitleInput = $('lobbyTitleInput');
    if (lobbyTitleInput) {
      const commitLobbyTitle = () => {
        if (state.lobby.titleDebounceTimer) {
          clearTimeout(state.lobby.titleDebounceTimer);
          state.lobby.titleDebounceTimer = null;
        }
        if (state.lobby.connected && !state.lobby.isLeader) return;
        const clean = sanitizeRoomTitleSafe(lobbyTitleInput.value);
        if (lobbyTitleInput.value !== clean) lobbyTitleInput.value = clean;
        if (clean === state.lobby.roomTitle) return;
        state.lobby.roomTitle = clean;
        pushLobbyPlan({ title: clean });
        if (typeof renderChallenge === 'function') renderChallenge();
        syncActiveRoomBar();
      };
      lobbyTitleInput.addEventListener('input', () => {
        if (state.lobby.connected && !state.lobby.isLeader) return;
        if (state.lobby.titleDebounceTimer) clearTimeout(state.lobby.titleDebounceTimer);
        state.lobby.titleDebounceTimer = setTimeout(commitLobbyTitle, 500);
      });
      lobbyTitleInput.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter') {
          ev.preventDefault();
          commitLobbyTitle();
          lobbyTitleInput.blur();
        } else if (ev.key === 'Escape') {
          ev.preventDefault();
          if (state.lobby.titleDebounceTimer) {
            clearTimeout(state.lobby.titleDebounceTimer);
            state.lobby.titleDebounceTimer = null;
          }
          lobbyTitleInput.value = state.lobby.roomTitle || '';
          lobbyTitleInput.blur();
        }
      });
      lobbyTitleInput.addEventListener('blur', commitLobbyTitle);
    }
    const syncRulesOnBlur = () => {
      if (state.activeView === 'lobby') syncLobbyRuleSelects();
    };
    const modeSel = $('lobbyModeSelect');
    if (modeSel) {
      trackSelectInputModality(modeSel, syncRulesOnBlur);
      modeSel.addEventListener('change', (ev) => {
        const nextVal = ev.target.value;
        const keepKeyboardFocus = Boolean(modeSel._antsLastNavWasKeyboard);
        if (!keepKeyboardFocus && typeof modeSel.blur === 'function') modeSel.blur();
        if (state.lobby.connected && !state.lobby.isLeader) {
          modeSel.value = state.lobby.gameMode;
          return;
        }
        state.lobby.gameMode = nextVal;
        $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
        updateLaunchSummary();
        pushLobbyPlan({ gameMode: state.lobby.gameMode });
      });
    }
    const lightingSel = $('lobbyLightingSelect');
    if (lightingSel) {
      trackSelectInputModality(lightingSel, syncRulesOnBlur);
      lightingSel.addEventListener('change', (ev) => {
        const nextVal = ev.target.value;
        const keepKeyboardFocus = Boolean(lightingSel._antsLastNavWasKeyboard);
        if (!keepKeyboardFocus && typeof lightingSel.blur === 'function') lightingSel.blur();
        if (state.lobby.connected && !state.lobby.isLeader) {
          lightingSel.value = state.lobby.lighting || 'day';
          return;
        }
        state.lobby.lighting = nextVal || 'day';
        updateLaunchSummary();
        if (state.lobby.connected && state.lobby.isLeader) {
          pushLobbyPlan({ lighting: state.lobby.lighting });
        }
      });
    }
    const fogSel = $('lobbyFogSelect');
    if (fogSel) {
      trackSelectInputModality(fogSel, syncRulesOnBlur);
      fogSel.addEventListener('change', (ev) => {
        const nextVal = ev.target.value;
        const keepKeyboardFocus = Boolean(fogSel._antsLastNavWasKeyboard);
        if (!keepKeyboardFocus && typeof fogSel.blur === 'function') fogSel.blur();
        const nextEnabled = nextVal === 'on';
        if (state.lobby.connected && !state.lobby.isLeader) {
          fogSel.value = state.lobby.fog ? 'on' : 'off';
          return;
        }
        state.lobby.exploredStart = nextEnabled;
        state.lobby.fog = nextEnabled;
        fogSel.value = state.lobby.fog ? 'on' : 'off';
        updateLaunchSummary();
        if (state.lobby.connected && state.lobby.isLeader) {
          pushLobbyPlan({ fog: state.lobby.fog });
        }
      });
    }
    const countdownSel = $('lobbyCountdownSelect');
    if (countdownSel) {
      trackSelectInputModality(countdownSel, syncRulesOnBlur);
      countdownSel.addEventListener('change', (ev) => {
        const nextVal = ev.target.value;
        const keepKeyboardFocus = Boolean(countdownSel._antsLastNavWasKeyboard);
        if (!keepKeyboardFocus && typeof countdownSel.blur === 'function') countdownSel.blur();
        if (state.lobby.connected && !state.lobby.isLeader) {
          countdownSel.value = String(normalizeLobbyCountdown(state.lobby.countdown));
          return;
        }
        state.lobby.countdown = normalizeLobbyCountdown(nextVal);
        countdownSel.value = String(state.lobby.countdown);
        updateLaunchSummary();
        if (state.lobby.connected && state.lobby.isLeader) {
          pushLobbyPlan({ countdown: state.lobby.countdown });
        }
      });
    }

    $('btnStartGame').addEventListener('click', launchFromLobby);
    const readyBtn = $('btnLobbyReady');
    if (readyBtn) {
      readyBtn.addEventListener('click', toggleGuestReady);
    }

    // Compact Selected Map Card + Click-to-Open / Auto-Close Map Picker Modal
    const selectedMapCard = $('lobbySelectedMapCard');
    if (selectedMapCard) {
      selectedMapCard.addEventListener('click', () => {
        const isLeader = !state.lobby.connected || state.lobby.isLeader;
        if (isLeader) openMapPickerModal();
      });
      selectedMapCard.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter' || ev.key === ' ') {
          const isLeader = !state.lobby.connected || state.lobby.isLeader;
          if (!isLeader) return;
          ev.preventDefault();
          openMapPickerModal();
        }
      });
    }
    const openMapPickerBtn = $('btnOpenMapPicker');
    if (openMapPickerBtn) {
      openMapPickerBtn.addEventListener('click', () => openMapPickerModal());
    }
    const quickRandomMapBtn = $('btnQuickRandomMap');
    if (quickRandomMapBtn) {
      quickRandomMapBtn.addEventListener('click', () => pickQuickRandomMap());
    }
    const closeMapPickerBtn = $('btnCloseMapPicker');
    if (closeMapPickerBtn) {
      closeMapPickerBtn.addEventListener('click', () => closeMapPickerModal());
    }
    const mapPickerModal = $('mapPickerModal');
    if (mapPickerModal) {
      mapPickerModal.addEventListener('cancel', (ev) => {
        const active = document.activeElement;
        if (active && active.classList && active.classList.contains('amp-search-input') && active.value) {
          ev.preventDefault();
          active.value = '';
          active.dispatchEvent(new Event('input', { bubbles: true }));
        }
      });
      // Fallback light-dismiss for browsers without native <dialog closedby="any">
      if (typeof HTMLDialogElement !== 'undefined' && !('closedBy' in HTMLDialogElement.prototype)) {
        let pressedOutside = false;
        const isOutside = (ev) => {
          const r = mapPickerModal.getBoundingClientRect();
          return ev.clientX < r.left || ev.clientX > r.right || ev.clientY < r.top || ev.clientY > r.bottom;
        };
        mapPickerModal.addEventListener('pointerdown', (ev) => {
          pressedOutside = mapPickerModal.open && isOutside(ev);
        });
        mapPickerModal.addEventListener('pointerup', (ev) => {
          if (pressedOutside && mapPickerModal.open && isOutside(ev)) {
            closeMapPickerModal();
          }
          pressedOutside = false;
        });
      }
    }

    const autoResizeChatInput = (el) => {
      if (!el || el.tagName !== 'TEXTAREA' || el._antsRichInput) return;
      el.style.height = 'auto';
      const maxH = window.innerWidth <= 768 ? 132 : 120;
      const nextH = Math.min(el.scrollHeight || 0, maxH);
      if (nextH > 0) el.style.height = `${nextH}px`;
      el.style.overflowY = (el.scrollHeight || 0) > maxH ? 'auto' : 'hidden';
    };

    const gChatIn = $('globalChatInput');
    const rChatIn = $('roomChatInput');
    if (gChatIn) gChatIn.addEventListener('input', () => autoResizeChatInput(gChatIn));
    if (rChatIn) rChatIn.addEventListener('input', () => autoResizeChatInput(rChatIn));

    // Keep chat input visible above mobile virtual keyboards (Android Chrome & iOS Safari)
    if (window.visualViewport) {
      const syncViewportHeight = () => {
        const vv = window.visualViewport;
        if (!vv || !vv.height) return;
        const h = Math.round(vv.height);
        document.documentElement.style.setProperty('--app-vvh', `${h}px`);
        const kbOpen = window.innerHeight - vv.height > 120;
        document.documentElement.classList.toggle('kb-open', kbOpen);
        if (kbOpen) {
          const activeFeed = state.activeChatTab === 'room' ? $('roomChatFeed') : $('globalChatFeed');
          if (activeFeed) activeFeed.scrollTop = activeFeed.scrollHeight;
        }
      };
      window.visualViewport.addEventListener('resize', syncViewportHeight);
      window.visualViewport.addEventListener('scroll', syncViewportHeight);
      syncViewportHeight();
    }

    $('roomChatForm').addEventListener('submit', (ev) => {
      ev.preventDefault();
      const raw = $('roomChatInput').value.replace(/[\r\n]+/g, ' ').trim();
      if (!raw) return;
      $('roomChatInput').value = '';
      autoResizeChatInput($('roomChatInput'));
      if (roomComposerCtrl) roomComposerCtrl.recordHistory(raw);
      if (chatPlusCtrl && typeof chatPlusCtrl.scrollFeedToBottom === 'function') {
        chatPlusCtrl.scrollFeedToBottom($('roomChatFeed'));
      }
      if (chatPlusCtrl) {
        chatPlusCtrl.handleComposerSubmit('room', raw);
        return;
      }
      sendRoomChatTextDirect(raw);
    });

    if (chatPlusCtrl) {
      globalComposerCtrl = chatPlusCtrl.attachComposer({
        input: $('globalChatInput'),
        form: $('globalChatForm'),
        channel: 'global',
        charCountEl: $('globalChatCharCount'),
      });
      roomComposerCtrl = chatPlusCtrl.attachComposer({
        input: $('roomChatInput'),
        form: $('roomChatForm'),
        channel: 'room',
        charCountEl: $('roomChatCharCount'),
      });
      chatPlusCtrl.bindFeedScroll($('globalChatFeed'), $('btnChatJumpLatest'));
      chatPlusCtrl.bindFeedScroll($('roomChatFeed'), null);
    }

    if (chatImagesCtrl) {
      chatImagesCtrl.wireDomEvents();
    }

    if (window.AntsChatTalk && typeof window.AntsChatTalk.mount === 'function') {
      const chatRoot = $('chatFull') || $('chatDock');
      const globalInput = $('globalChatInput');
      if (globalInput) {
        globalTalkCtrl = window.AntsChatTalk.mount({
          doc: document,
          win: window,
          dock: { root: chatRoot, field: globalInput },
          feed: $('globalChatFeed'),
          send: $('globalChatSendBtn'),
          limit: 300,
          emoji: true,
          pickId: 'gt-pick-global',
        });
      }
      const roomInput = $('roomChatInput');
      if (roomInput) {
        roomTalkCtrl = window.AntsChatTalk.mount({
          doc: document,
          win: window,
          dock: { root: chatRoot, field: roomInput },
          feed: $('roomChatFeed'),
          send: $('roomChatSendBtn'),
          limit: 100,
          emoji: true,
          reactions: false,
          pickId: 'gt-pick-room',
          asciiOnly: true,
        });
      }
    }

    const chimeBtn = $('btnToggleChatChime');
    if (chimeBtn) {
      chimeBtn.addEventListener('click', () => {
        state.chatChimeMuted = !state.chatChimeMuted;
        try { localStorage.setItem('ants_chat_chime_muted_v1', state.chatChimeMuted ? '1' : '0'); } catch (_err) {}
        syncChatChimeButton();
        pushCloudSettingsPatch({ chatChimeMuted: state.chatChimeMuted });
        showToast(state.chatChimeMuted ? 'Mention & whisper chime muted.' : 'Mention & whisper chime enabled.');
      });
    }

    const mobBottomTabs = $('mobileBottomTabs');
    if (mobBottomTabs) {
      mobBottomTabs.querySelectorAll('[data-mobile-tab]').forEach((btn) => {
        btn.addEventListener('click', () => setMobileTab(btn.dataset.mobileTab || 'games'));
      });
    }
    const mobNavToggle = $('btnMobileNavToggle');
    if (mobNavToggle) {
      mobNavToggle.addEventListener('click', () => setMobileNavDrawer(!state.mobileNavDrawerOpen));
    }
    const mobNavBackdrop = $('mobileNavBackdrop');
    if (mobNavBackdrop) {
      mobNavBackdrop.addEventListener('click', () => setMobileNavDrawer(false));
    }
    const mobNavDrawer = $('mobileNavDrawer');
    if (mobNavDrawer) {
      mobNavDrawer.addEventListener('click', (ev) => {
        if (!state.mobileNavDrawerOpen || !ev.target || typeof ev.target.closest !== 'function') return;
        const trigger = ev.target.closest('a, button');
        if (trigger && trigger.id !== 'btnHideNavTutorial') {
          setMobileNavDrawer(false);
        }
      });
    }
    const brandHomeEl = $('brandHome');
    if (brandHomeEl) {
      brandHomeEl.addEventListener('click', () => {
        if (state.mobileNavDrawerOpen) setMobileNavDrawer(false);
      });
    }
    const btnPlayEl = $('btnPlay');
    if (btnPlayEl) {
      btnPlayEl.addEventListener('click', () => {
        if (state.mobileNavDrawerOpen) setMobileNavDrawer(false);
      });
    }

    const mobPlayersBtn = $('btnMobilePlayers');
    if (mobPlayersBtn) {
      mobPlayersBtn.addEventListener('click', () => setMobilePlayersDrawer(!state.mobilePlayersDrawerOpen));
    }
    const closeMobBtn = $('btnCloseMobileSidebar');
    if (closeMobBtn) {
      closeMobBtn.addEventListener('click', () => setMobilePlayersDrawer(false));
    }
    const mobBackdrop = $('mobileDrawerBackdrop');
    if (mobBackdrop) {
      mobBackdrop.addEventListener('click', () => setMobilePlayersDrawer(false));
    }
    document.addEventListener('keydown', (ev) => {
      if (ev.key === 'Escape' && isFfaStartConfirmOpen()) {
        if (typeof ev.preventDefault === 'function') ev.preventDefault();
        closeFfaStartConfirmModal({ restoreFocus: true });
        return;
      }
      if (ev.key === 'Escape' && state.mobileNavDrawerOpen) {
        setMobileNavDrawer(false);
        const btn = $('btnMobileNavToggle');
        if (btn && typeof btn.focus === 'function') btn.focus();
      }
      if (ev.key === 'Escape' && state.mobilePlayersDrawerOpen) {
        setMobilePlayersDrawer(false);
      }
    });
    window.addEventListener('resize', () => {
      if (state.mobileNavDrawerOpen && (window.innerWidth > 768 || window.innerHeight <= 500)) {
        setMobileNavDrawer(false);
      }
      if (state.mobilePlayersDrawerOpen && window.innerWidth > 960) {
        setMobilePlayersDrawer(false);
      }
      syncGlobalChatAuthLock();
    });

    $('btnCollapseChat').addEventListener('click', () => { state.chatExpanded = false; updateChatDockVisibility(); });
    $('btnExpandChat').addEventListener('click', () => {
      state.chatExpanded = true;
      if (state.activeChatTab === 'room') state.roomChatUnread = 0;
      else state.chatUnread = 0;
      updateChatDockVisibility();
    });
    $('chatTabGlobal').addEventListener('click', () => setActiveChatTab('global'));
    $('chatTabRoom').addEventListener('click', () => setActiveChatTab('room'));
    $('btnLinkedMethods')?.addEventListener('click', () => platform.loginDiscord());
    $('btnDiscordLogin').addEventListener('click', handleDiscordLogin);
    $('btnDiscordLogout').addEventListener('click', handleDiscordLogout);
    const adminBtn = $('btnAdminPanel');
    if (adminBtn) {
      adminBtn.addEventListener('click', () => {
        if (typeof platform.openAdminPage === 'function') {
          Promise.resolve(platform.openAdminPage())
            .then((res) => {
              if (res && res.ok === false && res.error) {
                showToast(res.error, true);
              }
            })
            .catch(() => {
              showToast('Could not open the Admin page.', true);
            });
        } else {
          const base = platform.normalizeServerUrl(state.settings.serverUrl);
          const opened = window.open(`${base}/admin`, '_blank');
          if (opened) {
            try { opened.opener = null; } catch (_err) {}
          } else {
            window.location.href = `${base}/admin`;
          }
        }
      });
    }
    const unpinBtn = $('btnUnpinChat');
    if (unpinBtn) {
      unpinBtn.addEventListener('click', () => {
        if (state.ws && state.ws.readyState === WebSocket.OPEN) {
          try { state.ws.send(JSON.stringify({ t: 'say', text: '/unpin' })); } catch (_err) {}
        }
      });
    }
    const dismissPinBtn = $('btnDismissPin');
    if (dismissPinBtn) {
      dismissPinBtn.addEventListener('click', () => {
        if (state.pinnedAnnouncement) state.pinDismissedText = state.pinnedAnnouncement.text;
        renderPinnedBanner();
      });
    }

    // Resizable sidebar & chat dock
    (function wireResizeHandles() {
      const sidebar = $('rightSidebar');
      const sbHandle = $('sidebarResizeHandle');
      const chatDock = $('chatFull');
      const chHandle = $('chatResizeHandle');

      try {
        const savedSb = Number(localStorage.getItem('ants_sidebar_width'));
        if (sidebar && savedSb >= 200 && savedSb <= 460) sidebar.style.width = `${savedSb}px`;
      } catch (_err) {}

      if (sbHandle && sidebar) {
        sbHandle.addEventListener('mousedown', (ev) => {
          ev.preventDefault();
          sbHandle.classList.add('dragging');
          const startX = ev.clientX;
          const startW = sidebar.getBoundingClientRect().width;
          const onMove = (e) => {
            const nextW = Math.max(200, Math.min(460, Math.round(startW - (e.clientX - startX))));
            sidebar.style.width = `${nextW}px`;
          };
          const onUp = () => {
            sbHandle.classList.remove('dragging');
            window.removeEventListener('mousemove', onMove);
            window.removeEventListener('mouseup', onUp);
            try { localStorage.setItem('ants_sidebar_width', String(Math.round(sidebar.getBoundingClientRect().width))); } catch (_err) {}
          };
          window.addEventListener('mousemove', onMove);
          window.addEventListener('mouseup', onUp);
        });
      }

      if (chHandle && chatDock) wireChatResize(chHandle, chatDock);
    })();
    $('btnCheckUpdates').addEventListener('click', () => {
      triggerUpdateCheck({ openSettings: false });
    });
    const footerVersionBtn = $('btnFooterVersion');
    if (footerVersionBtn) {
      footerVersionBtn.addEventListener('click', () => {
        triggerUpdateCheck({ openSettings: true });
      });
    }
    if (platform.isElectron) {
      document.querySelectorAll('a.legal-link[data-legal-path]').forEach((a) => {
        a.addEventListener('click', (ev) => {
          ev.preventDefault();
          const relPath = a.getAttribute('data-legal-path') || '/legal';
          const targetUrl = `${getLegalOrigin()}${relPath}`;
          if (typeof platform.openExternal === 'function') {
            Promise.resolve(platform.openExternal(targetUrl)).catch(() => {});
          }
        });
      });
    }
    $('btnUpdateReady').addEventListener('click', () => { platform.installUpdate(); });
    const settingsInstallBtn = $('btnSettingsInstallUpdate');
    if (settingsInstallBtn) settingsInstallBtn.addEventListener('click', () => { platform.installUpdate(); });
    const protoActionBtn = $('btnProtocolUpdateAction');
    if (protoActionBtn) {
      protoActionBtn.addEventListener('click', () => {
        if (!platform || !platform.isElectron) {
          if (typeof window !== 'undefined' && window.location && typeof window.location.reload === 'function') {
            window.location.reload();
          }
          return;
        }
        const up = state.updaterStatus || { status: 'idle' };
        if (up.status === 'downloaded' || (up.status === 'available' && up.manualDownload)) {
          platform.installUpdate();
        } else {
          triggerUpdateCheck({ openSettings: false }).catch(() => {});
        }
      });
    }
    const protoWebBtn = $('btnProtocolPlayWeb');
    if (protoWebBtn) {
      protoWebBtn.addEventListener('click', () => {
        const target = (state.settings && state.settings.serverUrl)
          || (state.platformInfo && state.platformInfo.serverUrl)
          || 'https://play.playants.org';
        if (platform && typeof platform.openExternal === 'function') {
          Promise.resolve(platform.openExternal(target)).catch(() => {});
        }
      });
    }
    const outdatedActionBtn = $('btnOutdatedVersionAction');
    if (outdatedActionBtn) {
      outdatedActionBtn.addEventListener('click', () => {
        if (!platform || !platform.isElectron) {
          if (typeof window !== 'undefined' && window.location && typeof window.location.reload === 'function') {
            window.location.reload();
          }
          return;
        }
        const up = state.updaterStatus || { status: 'idle' };
        if (up.status === 'downloaded' || (up.status === 'available' && up.manualDownload)) {
          platform.installUpdate();
        } else {
          triggerUpdateCheck({ openSettings: false }).catch(() => {});
        }
      });
    }
    const outdatedReleasesBtn = $('btnOutdatedVersionReleases');
    if (outdatedReleasesBtn) {
      outdatedReleasesBtn.addEventListener('click', () => {
        const releasesUrl = 'https://github.com/dchadd427/ants/releases/latest';
        if (platform && typeof platform.openExternal === 'function') {
          Promise.resolve(platform.openExternal(releasesUrl)).catch(() => {});
        }
      });
    }
    platform.onUpdaterStatus(applyUpdaterStatus);

    const tabGuardMoveBtn = $('btnTabGuardMoveHere');
    if (tabGuardMoveBtn) {
      tabGuardMoveBtn.addEventListener('click', () => {
        if (state.webTabGuardCtrl && typeof state.webTabGuardCtrl.takeover === 'function') {
          Promise.resolve(state.webTabGuardCtrl.takeover()).catch(() => {});
        }
      });
    }
    const tabGuardKeepBtn = $('btnTabGuardKeepOriginal');
    if (tabGuardKeepBtn) {
      tabGuardKeepBtn.addEventListener('click', () => {
        if (state.webTabGuardCtrl && typeof state.webTabGuardCtrl.keepOriginal === 'function') {
          state.webTabGuardCtrl.keepOriginal();
        }
      });
    }
    const duplicateTabDetailEl = $('duplicateTabDetail');
    if (duplicateTabDetailEl) {
      duplicateTabDetailEl.addEventListener('click', () => {
        const banner = state.webTabGuard && state.webTabGuard.banner;
        if (banner && banner.clickableBannerReturn && state.webTabGuardCtrl && typeof state.webTabGuardCtrl.takeover === 'function') {
          Promise.resolve(state.webTabGuardCtrl.takeover()).catch(() => {});
        }
      });
    }

    $('globalChatForm').addEventListener('submit', (ev) => {
      ev.preventDefault();
      if (!state.wsAuthenticated || !state.discordUser || !state.discordUser.name) {
        return;
      }
      const text = $('globalChatInput').value.trim();
      if (chatImagesCtrl && chatImagesCtrl.hasPendingImage()) {
        chatImagesCtrl.submitPendingImage(text);
        return;
      }
      if (!text) return;
      $('globalChatInput').value = '';
      autoResizeChatInput($('globalChatInput'));
      if (globalComposerCtrl) globalComposerCtrl.recordHistory(text);
      if (chatPlusCtrl && typeof chatPlusCtrl.scrollFeedToBottom === 'function') {
        chatPlusCtrl.scrollFeedToBottom($('globalChatFeed'));
      }
      if (chatPlusCtrl) {
        chatPlusCtrl.handleComposerSubmit('global', text);
        return;
      }
      if (state.ws && state.ws.readyState === WebSocket.OPEN && state.wsAuthenticated) {
        try { state.ws.send(JSON.stringify({ t: 'say', text })); } catch (_err) { showToast('Could not send message.', true); }
      } else if (state.wsConnected && !state.wsAuthenticated) {
        appendGlobalChatLine('System', 'Sign in to send messages.', 'sys');
      } else {
        appendGlobalChatLine('System', 'Chat is offline right now.', 'sys');
      }
    });

    $('sidebarFilterTabs').querySelectorAll('button').forEach((btn) => {
      btn.addEventListener('click', () => {
        state.sidebarFilter = btn.dataset.pfilter || 'all';
        $('sidebarFilterTabs').querySelectorAll('button').forEach((b) => b.classList.toggle('active', b === btn));
        renderSidebarPlayers();
      });
    });

    $('btnRefreshHistory').addEventListener('click', () => historyCtrl.refresh());
    modalsCtrl.wireModalEvents();
    if (nameSheetCtrl) nameSheetCtrl.wireEvents();

    platform.onGameStatus((payload) => {
      if (!payload || typeof payload !== 'object') return;
      if (payload.state === 'launching') {
        state.gameLaunching = true;
        $('launchStatusBadge').textContent = payload.status || 'Launching match...';
      } else if (payload.state === 'launch-aborted') {
        state.gameLaunching = false;
        state.rejoinLaunching = false;
        if (!state.gameRunning) {
          state.gameLaunchKind = '';
          state.spectateMap = '';
          state.activeMatchMeta = null;
          state.lobby.starting = false;
          sendHubPresence(true);
        }
        $('launchStatusBadge').textContent = 'Returns to lobby on exit';
      } else if (payload.state === 'running') {
        state.gameLaunching = false;
        state.rejoinLaunching = false;
        state.gameRunning = true;
        state.gameOnScorecard = false;
        clearScorecardHold('drop');
        if (state.moderated && platform.leaveOnlineGame) platform.leaveOnlineGame().catch(() => {});
        if (!state.gameLaunchKind && typeof payload.launchKind === 'string' && payload.launchKind) {
          state.gameLaunchKind = payload.launchKind;
        }
        $('launchStatusBadge').textContent =
          (state.gameLaunchKind === 'spectate' || state.gameLaunchKind === 'replay')
            ? 'Spectating...'
            : 'Game running...';
        updateProfileHeader();
        sendHubPresence(true);
      } else if (payload.state === 'match-over') {
        if (state.gameRunning) {
          state.gameOnScorecard = true;
          startScorecardHold(typeof payload.room === 'string' ? payload.room : '');
          sendHubPresence(true);
          pollHubState();
        }
      } else if (payload.state === 'exited') {
        state.gameLaunching = false;
        state.gameRunning = false;
        state.gameOnScorecard = false;
        state.rejoinLaunching = false;
        state.gameLaunchKind = '';
        state.spectateMap = '';
        state.activeMatchMeta = null;
        state.lobby.starting = false;
        $('launchStatusBadge').textContent = 'Returns to lobby on exit';

        if (platform.isElectron && typeof platform.loadSettings === 'function') {
          platform.loadSettings().then((reloaded) => {
            if (!reloaded || typeof reloaded !== 'object') return;
            state.settings = { ...state.settings, ...reloaded };
            state.gameSettings = {
              ...state.gameSettings,
              hideTutorialBanner: Boolean(reloaded.hideTutorialBanner),
            };
            syncTutorialNavBanner();
          }).catch(() => {});
          if (typeof platform.loadGameSettings === 'function') {
            platform.loadGameSettings().then((reloadedGame) => {
              if (!reloadedGame || typeof reloadedGame !== 'object') return;
              state.gameSettings = { ...state.gameSettings, ...reloadedGame };
              syncGamepadUiFromGameSettings();
            }).catch(() => {});
          }
        }

        const exitAction = typeof payload.exitAction === 'string' ? payload.exitAction : '';
        const launchKind = typeof payload.launchKind === 'string' ? payload.launchKind : '';
        const unexpectedError = Boolean(payload.code && payload.code !== 0 && !exitAction);

        if (launchKind === 'replay' || launchKind === 'tutorial') {
          clearScorecardHold('leave');
          if (unexpectedError) {
            showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
          } else {
            showToast('Returned to Ants & Uncles.');
          }
        } else if (exitAction === 'back_to_hub') {
          clearScorecardHold('leave');
          clearLobbyReturnRetryTimer();
          state.lobby.lastMatchReturn = null;
          if (state.activeView === 'lobby' || state.lobbyClient || state.lobby.roomCode) {
            leaveLobby();
          } else if (state.activeView !== 'hub') {
            setActiveView('hub');
          }
          if (unexpectedError) {
            showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
          } else {
            showToast('Returned to Ants & Uncles.');
          }
        } else if (
          state.activeView === 'lobby' ||
          state.lobby.lastMatchReturn ||
          (exitAction === 'back_to_lobby' && typeof payload.room === 'string' && payload.room.trim())
        ) {
          clearScorecardHold('drop');
          const snap = state.lobby.lastMatchReturn;
          const fallbackRoomCode =
            !snap && exitAction === 'back_to_lobby' && typeof payload.room === 'string'
              ? payload.room.trim().toLowerCase()
              : '';
          if (
            snap &&
            (snap.mode === 'online' || snap.mode === 'online-solo') &&
            snap.code &&
            window.AntsLobbyNet &&
            !state.lobbyClient
          ) {
            state.lobby.roomCode = snap.code;
            state.lobby.slotNumber = snap.slotNumber;
            state.lobby.visibility = snap.visibility || 'public';
            state.lobby.selectedMapName = snap.map || state.lobby.selectedMapName;
            state.lobby.roomTitle = snap.title || '';
            state.lobby.gameMode = snap.gameMode || 'highest-score';
            state.lobby.fog = Boolean(snap.fog);
            state.lobby.exploredStart = Boolean(snap.exploredStart);
            state.lobby.seatTeams = snap.seatTeams || 0;
            state.lobby.seats = Array.isArray(snap.seats)
              ? snap.seats.map((s) =>
                  s && s.role === 'human'
                    ? { role: 'open', name: 'Open Slot', ready: false, inGame: false }
                    : { ...s, ready: false, inGame: false }
                )
              : createDefaultSeats();
            state.lobby.customColors = Array.isArray(snap.customColors)
              ? snap.customColors.slice(0, 4)
              : ['', '', '', ''];
            state.lobby.lighting = snap.lighting || 'day';
            if (snap.countdown !== undefined) state.lobby.countdown = normalizeLobbyCountdown(snap.countdown);
            state.lobby.starting = false;
            state.lobby.connected = false;
            state.lobby.ready = false;
            state.lobby.isLeader = Boolean(snap.wasLeader);

            if (state.activeView !== 'lobby') setActiveView('lobby');
            else renderLobbyView();

            connectLobbyClient({
              code: snap.code,
              visibility: state.lobby.visibility,
              isJoining: false,
              seatKey: snap.seatKey || '',
              wsPath: snap.wsPath || '/ws',
              returningFromMatch: true,
              allowRetry: exitAction === 'back_to_lobby' || (!exitAction && !unexpectedError),
              returnRetryCount: 0,
            });
          } else if (fallbackRoomCode && window.AntsLobbyNet && !state.lobbyClient) {
            openUnifiedLobby({
              visibility: 'invite',
              joinCode: fallbackRoomCode,
              returningFromMatch: true,
            });
          } else {
            if (state.activeView !== 'lobby') setActiveView('lobby');
            else renderLobbyView();
          }

          if (unexpectedError) {
            showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
          } else {
            showToast('Returned to game lobby.');
          }
        } else {
          clearScorecardHold('leave');
          if (unexpectedError) {
            showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
          } else {
            showToast('Returned to Ants & Uncles.');
          }
        }

        state.wsPingSpikePendingMs = null;
        sendHubPresence(true);
        if (state.ws && state.wsConnected && (typeof document === 'undefined' || !document.hidden)) {
          sendHubPingOn(state.ws);
        }
        pollHubState();
        refreshRejoinMatchOffer(true);
        if (state.activeView === 'history') historyCtrl.refresh();
        refreshMapCatalog();
      } else if (payload.state === 'error') {
        state.gameLaunching = false;
        state.gameRunning = false;
        state.gameOnScorecard = false;
        clearScorecardHold('leave');
        state.rejoinLaunching = false;
        state.gameLaunchKind = '';
        state.spectateMap = '';
        state.activeMatchMeta = null;
        state.lobby.starting = false;
        $('launchStatusBadge').textContent = 'Launch failed';
        sendHubPresence(true);
        refreshRejoinMatchOffer(true);
        showToast(payload.error || 'Game launch error.', true);
      }
      updateProfileHeader();
      updateLaunchSummary();
      syncActiveRoomBar();
    });

    if (typeof platform.onDeeplinkJoin === 'function') {
      platform.onDeeplinkJoin((room) => {
        if (room) joinOnlineRoom(room, null, { fromExternal: true });
      });
    }

    if (typeof platform.onSystemWake === 'function') {
      platform.onSystemWake((payload) => {
        wakeOnlineConnections((payload && payload.reason) || 'resume');
      });
    }

    if (typeof platform.onCloseRequested === 'function') {
      platform.onCloseRequested(() => {
        if (modalsCtrl && typeof modalsCtrl.openClosePrompt === 'function') {
          modalsCtrl.openClosePrompt();
        }
      });
    }

    window.addEventListener('online', () => {
      wakeOnlineConnections('online', { force: true });
    });
    window.addEventListener('offline', () => {
      if (state.wsController) state.wsController.noteOffline();
      else if (!state.wsConnected) renderGlobalChatStatus('offline', state.wsNextRetryAt);
    });
    document.addEventListener('visibilitychange', () => {
      // Control frames keep hidden tabs alive. Reset before wake throttling or queued callbacks.
      if (state.wsController) state.wsController.visibilityChanged();
      else if (state.wsRefreshWatchdog) state.wsRefreshWatchdog();
      if (document.hidden) {
        state.wsPingHiddenSinceSend = true;
      } else {
        wakeOnlineConnections('visibility');
      }
    });
    window.addEventListener('focus', () => {
      wakeOnlineConnections('focus');
      if (!platform.isElectron) probeLocalDesktopApp(false);
    });

    if (!platform.isElectron && typeof platform.loadSettings === 'function') {
      const WEB_SETTINGS_STORAGE_KEYS = new Set([
        'ants.settings',
        'ants_uncles_settings_v2',
        'ants.web_res.v1',
        'ants.pointerlock',
      ]);
      const refreshWebSettingsFromStorage = () => {
        platform.loadSettings().then((reloaded) => {
          if (!reloaded || typeof reloaded !== 'object') return;
          const prevTheme = state.settings.theme;
          state.settings = { ...platform.DEFAULT_SETTINGS, ...reloaded };
          if (state.settings.theme !== prevTheme) {
            state.settings.theme = applyTheme(state.settings.theme);
          }
          syncTutorialNavBanner();
          updateLaunchSummary();
        }).catch(() => {});
        if (typeof platform.loadGameSettings === 'function') {
          platform.loadGameSettings().then((reloadedGame) => {
            if (!reloadedGame || typeof reloadedGame !== 'object') return;
            state.gameSettings = { ...state.gameSettings, ...reloadedGame };
            syncGamepadUiFromGameSettings();
          }).catch(() => {});
        }
      };
      window.addEventListener('pageshow', (ev) => {
        restoreWebLobbyAfterPlay(ev);
        refreshWebSettingsFromStorage();
      });
      window.addEventListener('storage', (ev) => {
        if (!ev || ev.key === null || WEB_SETTINGS_STORAGE_KEYS.has(ev.key)) {
          refreshWebSettingsFromStorage();
        }
      });
    }

    const chatStatusEl = $('globalChatStatus');
    if (chatStatusEl) {
      const retryFromStatus = () => {
        if (chatStatusEl.dataset.retryable === '1' || !state.wsConnected) {
          wakeOnlineConnections('retry', { force: true });
        }
      };
      chatStatusEl.addEventListener('click', retryFromStatus);
      chatStatusEl.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter' || ev.key === ' ') {
          ev.preventDefault();
          retryFromStatus();
        }
      });
    }

    const teardownOnPageExit = (isPageHide) => {
      if (state.webTabGuardCtrl && typeof state.webTabGuardCtrl.stop === 'function') {
        state.webTabGuardCtrl.stop();
      }
      if (state.webWatchChannel) {
        try { state.webWatchChannel.close(); } catch (_err) {}
        state.webWatchChannel = null;
      }
      if (state.pollScheduler) state.pollScheduler.stop();
      clearScorecardHold('leave');
      if (state.lobbyClient && !state.lobby.starting) {
        disconnectLobbyClient('leave');
      }
      if (isPageHide && !platform.isElectron) {
        if (!state.gameRunning && !state.gameLaunching && !state.lobby.starting && !state.activeMatchMeta) {
          sendCustomPresence({ at: 'look' }, true);
        }
        disconnectGlobalChat();
      }
    };
    window.addEventListener('beforeunload', () => teardownOnPageExit(false));
    if (!platform.isElectron) {
      window.addEventListener('pagehide', () => teardownOnPageExit(true));
    }
  }

  function isCurrentTabInActiveMatch() {
    if (state.gameLaunchKind === 'spectate' || state.gameLaunchKind === 'replay') {
      return false;
    }
    return Boolean(state.gameRunning || state.gameLaunching || state.lobby.starting);
  }

  function isWebTabSessionParked() {
    if (platform && platform.isElectron) return false;
    return Boolean(state.webTabGuard && state.webTabGuard.enabled && !state.webTabGuard.ownsSession);
  }

  function renderWebTabGuardBanner() {
    const bar = $('duplicateTabBar');
    if (!bar) return;
    if (platform && platform.isElectron) {
      bar.classList.add('hidden');
      bar.classList.remove('is-match-locked', 'is-pulse');
      return;
    }
    const guardApi = window.AntsWebTabGuard;
    const snap = state.webTabGuard;
    const banner = (snap && snap.banner)
      || (guardApi && typeof guardApi.describeBannerForState === 'function' ? guardApi.describeBannerForState(snap) : null);
    if (!banner || !banner.visible) {
      bar.classList.add('hidden');
      bar.classList.remove('is-match-locked', 'is-pulse');
      return;
    }
    bar.classList.toggle('is-match-locked', Boolean(banner.isMatchLocked));
    const titleEl = $('duplicateTabTitle');
    const detailEl = $('duplicateTabDetail');
    const moveBtn = $('btnTabGuardMoveHere');
    const keepBtn = $('btnTabGuardKeepOriginal');
    if (titleEl) titleEl.textContent = banner.headline || 'Duplicate tab detected';
    if (detailEl) {
      detailEl.textContent = banner.detail || '';
      detailEl.classList.toggle('is-clickable', Boolean(banner.clickableBannerReturn));
      detailEl.title = banner.clickableBannerReturn ? 'Click to move your active Ants session back to this tab' : '';
    }
    if (moveBtn) {
      moveBtn.classList.toggle('hidden', !banner.showMoveHere);
      if (banner.showMoveHere) {
        moveBtn.textContent = banner.moveHereLabel || 'Move Session Here';
      }
    }
    if (keepBtn) {
      keepBtn.classList.toggle('hidden', !banner.showKeepOriginal);
      if (banner.showKeepOriginal) {
        keepBtn.textContent = banner.keepOriginalLabel || 'Keep Original Tab';
      }
    }
    bar.classList.remove('hidden');
  }

  let duplicateTabPulseTimer = null;
  function focusDuplicateTabBanner() {
    renderWebTabGuardBanner();
    const bar = $('duplicateTabBar');
    if (!bar || bar.classList.contains('hidden')) return;
    bar.classList.remove('is-pulse');
    void bar.offsetWidth;
    bar.classList.add('is-pulse');
    if (duplicateTabPulseTimer) clearTimeout(duplicateTabPulseTimer);
    duplicateTabPulseTimer = setTimeout(() => {
      duplicateTabPulseTimer = null;
      bar.classList.remove('is-pulse');
    }, 1600);
  }

  function notifyWebTabGuardSessionChanged() {
    if (state.webTabGuardCtrl && typeof state.webTabGuardCtrl.notifySessionUpdated === 'function') {
      state.webTabGuardCtrl.notifySessionUpdated();
    }
  }

  function parkWebLobbySession() {
    if (platform && platform.isElectron) return;
    if (state.pollScheduler && typeof state.pollScheduler.stop === 'function') {
      state.pollScheduler.stop();
    }
    if (state.pollTimer) {
      clearTimeout(state.pollTimer);
      state.pollTimer = null;
    }
    if ((state.lobbyClient || state.lobby.roomCode) && !isCurrentTabInActiveMatch()) {
      closeColorPopover();
      closeMapPickerModal();
      clearLobbyReturnRetryTimer();
      disconnectLobbyClient('leave');
      state.lobby.roomCode = '';
      state.lobby.roomTitle = '';
      state.lobby.slotNumber = null;
      state.lobby.connected = false;
      state.lobby.connecting = false;
      state.lobby.ready = false;
      state.lobby.seats = createDefaultSeats();
      if (state.activeView === 'lobby') {
        setActiveView('hub');
      } else {
        syncActiveRoomBar();
      }
    }
    disconnectGlobalChat();
    clearOnlinePresenceOnDisconnect({ preserveAuth: true });
    state.wsReconnecting = false;
    state.onlinePlayers = [];
    state.onlineGuestRows = [];
    state.onlineCount = 0;
    renderGlobalChatStatus('paused', 0);
    renderSidebarPlayers();
    updateNavStats();
    updateProfileHeader();
    renderWebTabGuardBanner();
  }

  function activateWebLobbySession(opts) {
    const runInitialDeepLinks = Boolean(opts && opts.runInitialDeepLinks && !state.webTabInitialDeepLinksApplied);
    renderWebTabGuardBanner();
    startHubPolling();
    // The game page has already closed its socket and the kicked login was revoked.
    if (!platform.isElectron) {
      try {
        const kickedUntil = Number(sessionStorage.getItem('ants.kickedUntil'));
        sessionStorage.removeItem('ants.kickedUntil');
        const remaining = Math.ceil((kickedUntil - Date.now()) / 1000);
        if (remaining > 0 && remaining <= 60) {
          handleGlobalChatMessage({ t: 'bye', why: 'kicked', guest: false, seconds: remaining });
          return;
        }
      } catch (_err) {}
    }
    connectGlobalChat();
    probeInitialHubAuth();
    refreshRejoinMatchOffer(true);
    if (runInitialDeepLinks) {
      state.webTabInitialDeepLinksApplied = true;
      applyInitialDeepLinks();
    }
  }

  function installWebWatchBroadcastListener() {
    if (platform.isElectron || typeof BroadcastChannel !== 'function') return;
    if (state.webWatchChannel) return;
    try {
      const bc = new BroadcastChannel('ants-watch');
      bc.onmessage = (ev) => {
        const msg = ev && ev.data;
        if (!msg || typeof msg !== 'object' || msg.t !== 'back' || typeof msg.token !== 'string' || !msg.token) {
          return;
        }
        if (isWebTabSessionParked() || state.lobby.starting) {
          return;
        }
        try {
          bc.postMessage({ t: 'here', token: msg.token });
        } catch (_err) {}
      };
      state.webWatchChannel = bc;
    } catch (_err) {
      state.webWatchChannel = null;
    }
  }

  async function initWebDuplicateTabGuard() {
    if (platform.isElectron || !window.AntsWebTabGuard || typeof window.AntsWebTabGuard.createWebTabGuard !== 'function') {
      return true;
    }
    const ctrl = window.AntsWebTabGuard.createWebTabGuard({
      window,
      isElectron: Boolean(platform.isElectron),
      getSessionInfo: () => ({
        inMatch: isCurrentTabInActiveMatch(),
        roomCode: state.lobby && state.lobby.roomCode ? state.lobby.roomCode : '',
      }),
      onStateChange: (snap) => {
        state.webTabGuard = snap;
        renderWebTabGuardBanner();
      },
      onSuperseded: () => {
        parkWebLobbySession();
      },
      onActivated: () => {
        if (state.webTabGuardBooted) {
          activateWebLobbySession({ runInitialDeepLinks: !state.webTabInitialDeepLinksApplied });
        }
      },
    });
    state.webTabGuardCtrl = ctrl;
    const initialSnap = await ctrl.start();
    state.webTabGuard = initialSnap;
    state.webTabGuardBooted = true;
    renderWebTabGuardBanner();
    if (!initialSnap.ownsSession) {
      renderGlobalChatStatus('paused', 0);
      return false;
    }
    return true;
  }

  function clearWebReturn(code, key) {
    if (platform.isElectron) return;
    try {
      const saved = JSON.parse(window.sessionStorage.getItem('ants.lobby'));
      if (saved && saved.c.toLowerCase() === code && (!key || saved.k.toLowerCase() === key)) {
        window.sessionStorage.removeItem('ants.lobby');
      }
    } catch (_err) {}
  }

  function applyInitialDeepLinks() {
    if (!platform.isElectron) {
      // Check post-match "Back to the room" handoff written by web/front/rematch.js (sessionStorage['ants.lobby']).
      try {
        const rawHandover = window.sessionStorage ? window.sessionStorage.getItem('ants.lobby') : null;
        if (rawHandover) {
          let parsed;
          try { parsed = JSON.parse(rawHandover); } catch (_err) { parsed = null; }
          const handCode = parsed && typeof parsed.c === 'string' ? parsed.c.trim().toLowerCase() : '';
          const handKey = parsed && typeof parsed.k === 'string' ? parsed.k.trim().toLowerCase() : '';
          const handWsPath = parsed && typeof parsed.w === 'string' ? normalizeShardWsPath(parsed.w) : '';
          const requested = new URLSearchParams(window.location.search).get('room');
          if (!/^[a-z0-9_-]{1,32}$/.test(handCode) || !/^[0-9a-f]{32}$/.test(handKey) || /^0+$/.test(handKey) ||
              (requested && requested.toLowerCase() !== handCode) ||
              (parsed.t !== undefined && (!Number.isFinite(parsed.t) || Math.abs(Date.now() - parsed.t) > 3 * 60 * 60 * 1000))) {
            window.sessionStorage.removeItem('ants.lobby');
          } else {
            openUnifiedLobby({
              visibility: 'invite',
              joinCode: handCode,
              seatKey: handKey,
              wsPath: handWsPath,
              returningFromMatch: true,
            });
            return;
          }
        }
      } catch (_err) {}
    }
    if (!platform.isElectron && window.location && window.location.search) {
      try {
        const params = new URLSearchParams(window.location.search);
        const roomParam = (params.get('room') || '').trim();
        const viewParam = (params.get('view') || '').trim().toLowerCase();
        const actionParam = (params.get('action') || '').trim().toLowerCase();
        if (roomParam) {
          joinOnlineRoom(roomParam);
        } else if (actionParam === 'tutorial') {
          launchTutorial();
        } else {
          if (viewParam === 'history') {
            setActiveView('history');
          } else if (viewParam === 'mapmaker') {
            setActiveView('mapmaker');
          } else if (viewParam === 'lobbies' || viewParam === 'hub') {
            setActiveView('hub');
          }
          if (actionParam === 'play') {
            modalsCtrl.openHostPrompt(null);
          } else if (actionParam === 'settings') {
            modalsCtrl.openSettingsModal('appearance');
          } else if (actionParam === 'profile') {
            if (nameSheetCtrl) nameSheetCtrl.open();
            else modalsCtrl.openSettingsModal('account');
          }
        }
        if ((viewParam || actionParam) && window.history && typeof window.history.replaceState === 'function') {
          params.delete('view');
          params.delete('action');
          const nextQuery = params.toString();
          const nextUrl = window.location.pathname + (nextQuery ? `?${nextQuery}` : '') + (window.location.hash || '');
          window.history.replaceState(window.history.state, '', nextUrl);
        }
      } catch (_err) {}
    }
  }

  // ==================== BOOTSTRAP ====================
  async function init() {
    applyTheme(state.settings.theme);
    loadChatChimePref();
    state.dismissedRejoinSig = loadDismissedRejoinSig();
    wireEvents();
    updateMobileTabLabels();
    setMobileTab('games');
    updateChatDockVisibility();
    syncActiveRoomBar();
    const [info, loadedSettings, loadedGameSettings, maps] = await Promise.all([
      platform.getPlatformInfo().catch(() => state.platformInfo),
      platform.loadSettings().catch(() => platform.DEFAULT_SETTINGS),
      typeof platform.loadGameSettings === 'function'
        ? platform.loadGameSettings().catch(() => platform.DEFAULT_GAME_SETTINGS)
        : Promise.resolve(platform.DEFAULT_GAME_SETTINGS),
      platform.listMaps().catch(() => []),
    ]);

    state.platformInfo = info || state.platformInfo;
    state.devUser = (state.platformInfo && state.platformInfo.devUser) || '';
    syncProtocolMismatchGuard();
    state.settings = { ...platform.DEFAULT_SETTINGS, ...(loadedSettings || {}) };
    state.gameSettings = { ...platform.DEFAULT_GAME_SETTINGS, ...(loadedGameSettings || {}) };
    syncGamepadUiFromGameSettings();
    syncLobbySoundPack();
    state.settings.theme = applyTheme(state.settings.theme);
    state.lobby.countdown = Number.isInteger(state.settings.startCardSeconds) ? state.settings.startCardSeconds : 10;
    state.maps = Array.isArray(maps) ? maps : [];
    state.lastMapsRefreshAt = Date.now();
    syncMapPickerCatalog();

    if (typeof platform.onMapsUpdated === 'function') {
      platform.onMapsUpdated((updatedMaps) => {
        if (Array.isArray(updatedMaps) && updatedMaps.length > 0) {
          state.maps = updatedMaps;
          state.lastMapsRefreshAt = Date.now();
          syncMapPickerCatalog();
          updateLaunchSummary();
        }
      });
    }

    updateDevBadge();
    updateFooterVersionDisplay();
    syncLegalLinks();
    syncTutorialNavBanner();
    applyLobbyViewMode(state.settings.lobbyViewMode || 'tiles', false);
    updateProfileHeader();
    renderGlobalChat();
    renderHubView();
    renderSidebarPlayers();
    initSidebarAntShowcase();
    runStartupSplash();

    renderWebDesktopAppCta();
    if (!platform.isElectron) {
      installWebAuthBroadcastListener();
      installWebWatchBroadcastListener();
      probeLocalDesktopApp(true);
    }

    const ownsWebSession = await initWebDuplicateTabGuard();
    if (ownsWebSession) {
      activateWebLobbySession({ runInitialDeepLinks: true });
    }
  }

  init();
})();
