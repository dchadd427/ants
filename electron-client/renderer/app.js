(function () {
  'use strict';

  const platform = window.AntsPlatform;
  const POLL_INTERVAL_MS = 2000;
  const POOL_BASE_SIZE = 50;
  const POOL_STEP_SIZE = 10;
  const MAX_CHAT_LINES = 100;
  const HUB_PING_INTERVAL_MS = 10000;
  const DESKTOP_BEACON_URL = 'http://127.0.0.1:41998';

  const SEAT_META = [
    { index: 0, name: 'Green Colony', cls: 'green', swatch: 'g' },
    { index: 1, name: 'Red Colony', cls: 'red', swatch: 'r' },
    { index: 2, name: 'Blue Colony', cls: 'blue', swatch: 'b' },
    { index: 3, name: 'Black Colony', cls: 'black', swatch: 'k' },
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

  const LIGHTING_LABELS = {
    day: 'Daylight',
    sunset: 'Golden Sunset',
    night: 'Moonlit Night',
    twilight: 'Dusk & Twilight',
    overcast: 'Overcast Morning',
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
    const emptySlotNumbers = [];
    for (let n = pool.takenCount + 1; n <= pool.totalSlots; n++) emptySlotNumbers.push(n);
    return {
      ...pool,
      emptySlotNumbers,
      occupiedSlots: [],
      firstAvailableSlot: pool.takenCount + 1,
      lobbies: (lobbies || []).map((r, i) => ({ ...r, slot: i + 1 })),
      live: (live || []).map((m, i) => ({ ...m, slot: (lobbies || []).length + i + 1 })),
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
    if (typeof platform.roomCodeForSlot === 'function') {
      return platform.roomCodeForSlot(slotNumber, isPrivate);
    }
    return isPrivate ? `p${slotNumber || 1}-${generateRoomCode().replace(/-/g, '')}` : `room-${slotNumber || 1}`;
  }

  function lobbyArtSrcForFile(file) {
    return `${platform.isElectron ? '../../assets/ui_3d/lobby_art/' : '/assets/ui_3d/lobby_art/'}${file}`;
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

  function toGameWsUrl(rawUrl) {
    const base = platform.normalizeServerUrl(rawUrl);
    if (!base) return '';
    return base.replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + '/ws';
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

  function buildPingBars(pingMs) {
    const valid = typeof pingMs === 'number' && Number.isFinite(pingMs) && pingMs >= 0;
    const rounded = valid ? Math.round(pingMs) : null;
    let cls = 'ping-unknown';
    if (rounded !== null) {
      if (rounded <= 50) cls = 'ping-good';
      else if (rounded <= 100) cls = 'ping-ok';
      else if (rounded <= 180) cls = 'ping-fair';
      else cls = 'ping-poor';
    }
    const wrap = el('span', `ping-bars ${cls}`);
    const tooltip = rounded !== null ? `Ping: ${rounded} ms` : 'Ping: --';
    wrap.title = tooltip;
    wrap.setAttribute('aria-label', tooltip);
    for (let i = 0; i < 4; i++) wrap.appendChild(document.createElement('i'));
    return { node: wrap, tooltip };
  }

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
    updaterStatus: { status: 'idle', version: '' },
    gameRunning: false,
    platformInfo: { os: 'web', displays: [], binaryPath: '', serverUrl: platform.DEFAULT_SETTINGS.serverUrl, devMode: false },
    settings: { ...platform.DEFAULT_SETTINGS },
    maps: [],
    lastMapsRefreshAt: 0,
    mapPickerCtrl: null,
    sidebarShowcaseIdx: 0,
    sidebarShowcaseTimer: null,
    hub: {
      online: false,
      serverUrl: platform.DEFAULT_SETTINGS.serverUrl,
      devMode: false,
      lobbies: [],
      live: [],
      stats: null,
      pool: platform.computeLobbyPool(0, POOL_BASE_SIZE, POOL_STEP_SIZE),
      layout: computeSlotLayoutSafe([], []),
      error: '',
    },
    lobby: {
      visibility: 'public',
      pendingVisibility: '',
      roomCode: '',
      slotNumber: null,
      teams: 'ffa',
      gameMode: 'highest-score',
      lighting: 'day',
      countdown: 10,
      selectedMapName: 'TREASURE.LVL',
      seats: createDefaultSeats(),
      chatLines: [],
      connected: false,
      connecting: false,
      isLeader: true,
      youSeat: 0,
      leaderSeat: 0,
      ready: false,
      serverRoom: null,
      joinMode: false,
      starting: false,
    },
    lobbyClient: null,
    planSyncTimer: null,
    mapMakerLoadedUrl: '',
    ws: null,
    wsConnected: false,
    wsAuthenticated: false,
    wsReconnectTimer: null,
    wsBackoffMs: 1500,
    wsPingTimer: null,
    wsPingSentAt: 0,
    myPingMs: null,
    lastPresenceKey: '',
    desktopAppDetected: false,
    lastBeaconProbeAt: 0,
    globalChatLines: [],
    onlinePlayers: [],
    onlineCount: 0,
    pollTimer: null,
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
      return String(url || 'beta.playants.org').replace(/^https?:\/\//i, '');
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

  function toImageSrc(previewPath, mapName) {
    let raw = typeof previewPath === 'string' ? previewPath.trim() : '';
    if (!raw && mapName) {
      const found = findMapInCatalog(mapName);
      if (found) raw = String(found.previewPath || found.thumb || '').trim();
    }
    if (raw) {
      if (/^(?:https?:\/\/|file:\/\/)/i.test(raw)) return raw;
      if (raw.startsWith('../')) return raw;
      if (raw.startsWith('/')) {
        if (platform.isElectron && (/^\/(?:maps|front|web)\//i.test(raw))) {
          const base = platform.normalizeServerUrl(state.settings.serverUrl);
          return base ? `${base}${raw}` : raw;
        }
        return raw;
      }
      const normalized = raw.replace(/\\/g, '/');
      return normalized.startsWith('/') ? `file://${normalized}` : `file:///${normalized}`;
    }
    const fb = OFFICIAL_PREVIEW_FALLBACK[String(mapName || '').toLowerCase()] || '';
    if (fb) return platform.isElectron ? fb : fb.replace(/^\.\.\/\.\.\//, '/');
    return '';
  }

  function formatMapLabel(mapFile) {
    const found = findMapInCatalog(mapFile);
    if (found && found.displayName) return found.displayName;
    const base = String(mapFile || 'Unknown').replace(/\.lvl$/i, '');
    return base === base.toUpperCase()
      ? base.toLowerCase().replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase())
      : base;
  }

  function generateRoomCode() {
    const chars = 'abcdefghjkmnpqrstuvwxyz23456789';
    const part = (len) => Array.from({ length: len }, () => chars[Math.floor(Math.random() * chars.length)]).join('');
    return `${part(3)}-${part(3)}`;
  }

  function showToast(message, isError) {
    const toast = el('div', isError ? 'toast error' : 'toast', message);
    $('toastContainer').appendChild(toast);
    setTimeout(() => { if (toast.parentNode) toast.parentNode.removeChild(toast); }, 3600);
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

  function getActivePlayerName() {
    if (state.wsAuthenticated && state.discordUser && state.discordUser.name) {
      return state.discordUser.name;
    }
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) {
      return state.devUser;
    }
    return state.settings.playerName || 'Player';
  }

  function buildCommonDisplayLaunchOpts() {
    return {
      name: getActivePlayerName(),
      fullscreen: state.settings.displayMode !== 'windowed',
      windowed: state.settings.displayMode === 'windowed',
      windowSize: state.settings.resolution,
      display: Number(state.settings.displayIndex) || 0,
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
    buildDisplayLaunchOpts: buildCommonDisplayLaunchOpts,
    getServerUrl: () => platform.normalizeServerUrl(state.settings.serverUrl),
    getMaps: () => state.maps,
  });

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
    try {
      frame.contentWindow.postMessage({ type: 'ants-theme', theme: themeId }, '*');
    } catch (_err) {}
  }

  const modalsCtrl = window.AntsModals.createModalsController({
    platform,
    showToast,
    getSettings: () => state.settings,
    getPlatformInfo: () => state.platformInfo,
    isHubOnline: () => state.hub.online,
    isDiscordSignedIn: () => Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name),
    openUnifiedLobby: (opts) => openUnifiedLobby(opts),
    triggerDiscordLogin: () => handleDiscordLogin(),
    onSettingsSaved: (nextSettings) => {
      state.settings = { ...platform.DEFAULT_SETTINGS, ...(nextSettings || {}) };
      state.settings.theme = applyTheme(state.settings.theme);
      if (state.lobbyClient && state.lobbyClient.canAct()) {
        state.lobbyClient.rename(getActivePlayerName());
      }
      updateProfileHeader();
      updateLaunchSummary();
      if (state.activeView === 'lobby') renderLobbyView();
    },
  });

  // ==================== STARTUP SPLASH (~1s) ====================
  function runStartupSplash() {
    const overlay = $('splashOverlay');
    requestAnimationFrame(() => { $('splashBar').style.width = '100%'; });
    setTimeout(() => {
      overlay.classList.add('fade-out');
      setTimeout(() => {
        overlay.classList.add('hidden');
        modalsCtrl.maybePromptFirstUsername();
      }, 360);
    }, 950);
  }

  // ==================== DEV INDICATOR & NAVIGATION ====================
  function updateDevBadge() {
    const badge = $('devServerBadge');
    const isDev = Boolean(state.platformInfo.devMode || state.settings.devMode);
    if (isDev) {
      badge.textContent = `DEV \u00b7 ${formatHostFromUrl(state.settings.serverUrl)}`;
      badge.classList.remove('hidden');
    } else {
      badge.classList.add('hidden');
    }
  }

  function applyLobbyViewMode(mode, persist) {
    const next = mode === 'tiles' ? 'tiles' : 'list';
    state.lobbyViewMode = next;
    const hub = $('viewHub');
    hub.classList.toggle('view-list', next === 'list');
    hub.classList.toggle('view-tiles', next === 'tiles');
    $('hubViewToggle').querySelectorAll('.view-toggle-btn').forEach((b) => {
      b.classList.toggle('active', b.dataset.vmode === next);
    });
    if (persist) {
      platform.saveSettings({ lobbyViewMode: next }).catch(() => {});
    }
  }

  function setActiveView(view) {
    if (view === 'mapmaker' && !platform.isElectron) {
      window.location.href = '/mapmaker';
      return;
    }

    state.activeView = view;
    $('viewHub').classList.toggle('hidden', view !== 'hub');
    $('viewLobby').classList.toggle('hidden', view !== 'lobby');
    $('viewHistory').classList.toggle('hidden', view !== 'history');
    const mmView = $('viewMapMaker');
    if (mmView) mmView.classList.toggle('hidden', view !== 'mapmaker');

    $('tabLobbies').classList.toggle('active', view === 'hub');
    $('tabHistory').classList.toggle('active', view === 'history');
    const mmTab = $('tabMapMaker');
    if (mmTab) mmTab.classList.toggle('active', view === 'mapmaker');
    $('btnPlay').classList.toggle('active-gold', view === 'lobby');

    if (view === 'lobby') {
      renderLobbyView();
      setActiveChatTab('room');
      if (state.maps.length <= 6 || Date.now() - state.lastMapsRefreshAt > 30000) {
        refreshMapCatalog();
      }
    } else {
      setActiveChatTab('global');
    }
    if (view === 'history') historyCtrl.refresh();
    if (view === 'mapmaker') {
      const frame = $('mapMakerFrame');
      const base = platform.normalizeServerUrl(state.settings.serverUrl);
      const themeParam = encodeURIComponent(state.settings.theme || 'colony-obsidian');
      const targetUrl = `${base}/mapmaker?theme=${themeParam}`;
      if (frame && state.mapMakerLoadedUrl !== base) {
        state.mapMakerLoadedUrl = base;
        frame.src = targetUrl;
      }
      syncThemeToMapMakerFrame(state.settings.theme);
    }
    updateChatDockVisibility();
    updateProfileHeader();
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
    if (isAdminRole(role)) {
      parent.appendChild(el('span', 'role-badge admin', 'ADMIN'));
    } else if (isModRole(role)) {
      parent.appendChild(el('span', 'role-badge mod', 'MOD'));
    }
  }

  function updateProfileHeader() {
    const signedIn = Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name);
    const name = getActivePlayerName();
    const role = signedIn ? (state.discordUser.role || 'none') : 'none';
    const nameEl = $('profileName');
    clearNode(nameEl);
    nameEl.appendChild(document.createTextNode(name));
    appendRoleBadge(nameEl, role);
    const adminBtn = $('btnAdminPanel');
    if (adminBtn) adminBtn.classList.toggle('hidden', !isAdminRole(role));
    const avatarEl = $('profileAvatar');
    clearNode(avatarEl);
    if (signedIn && state.discordUser.avatarUrl) {
      const img = el('img');
      img.src = state.discordUser.avatarUrl;
      img.alt = name;
      img.onerror = () => {
        clearNode(avatarEl);
        avatarEl.textContent = name.charAt(0).toUpperCase() || 'P';
      };
      avatarEl.appendChild(img);
    } else {
      avatarEl.textContent = name.charAt(0).toUpperCase() || 'P';
    }
    let statusText = signedIn ? 'Discord' : 'Online';
    if (state.gameRunning) statusText = 'In Match';
    else if (state.activeView === 'lobby') statusText = 'In Lobby';
    else if (!state.hub.online && !state.wsConnected) statusText = 'Offline';
    $('profileStatus').textContent = statusText;

    $('btnDiscordLogin').classList.toggle('hidden', signedIn);
    $('btnDiscordLogout').classList.toggle('hidden', !signedIn);
    $('globalChatSendBtn').classList.toggle('hidden', !signedIn);
    $('globalChatInput').disabled = !signedIn;
    $('globalChatInput').placeholder = signedIn
      ? `Message Ants & Uncles as ${name}...`
      : 'Sign in with Discord to send messages...';
  }

  function setActiveChatTab(tab) {
    const nextTab = tab === 'room' && state.activeView === 'lobby' ? 'room' : 'global';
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
    const inLobby = state.activeView === 'lobby';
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
    $('globalChatForm').classList.toggle('hidden', isRoom);
    $('roomChatForm').classList.toggle('hidden', !isRoom);
    $('globalChatStatus').classList.toggle('hidden', isRoom);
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
  async function pollHubState() {
    try {
      const result = await platform.fetchHubState();
      const lobbies = Array.isArray(result.lobbies) ? result.lobbies : [];
      const live = Array.isArray(result.live) ? result.live : [];
      const layout = computeSlotLayoutSafe(lobbies, live);
      const pool = {
        totalSlots: layout.totalSlots,
        takenCount: layout.takenCount,
        emptySlots: layout.emptySlots,
      };
      state.hub = {
        online: Boolean(result.online),
        serverUrl: result.serverUrl || state.settings.serverUrl,
        devMode: Boolean(result.devMode),
        lobbies,
        live,
        stats: result.stats || null,
        pool,
        layout,
        error: result.error || '',
      };
    } catch (_err) {
      state.hub.online = false;
    }
    renderHubView();
    renderSidebarPlayers();
    updateNavStats();
    updateProfileHeader();
  }

  function updateNavStats() {
    const statsOnline = state.hub.stats && typeof state.hub.stats.online === 'number' ? state.hub.stats.online : 0;
    const displayOnline = state.onlineCount > 0 ? state.onlineCount : statsOnline;
    const connected = state.hub.online || state.wsConnected;

    $('navMatchesCount').textContent = String(state.hub.live.length);
    $('navOnlineCount').textContent = String(displayOnline);
    $('navConnDot').classList.toggle('offline', !connected);
    $('sidebarOnlineBadge').textContent = String(displayOnline);
    const connLabel = $('sidebarConnLabel');
    if (connLabel) {
      connLabel.textContent = connected ? 'Connected' : 'Offline';
      connLabel.style.color = connected ? '#7cd8a3' : '#94a3b8';
    }
  }

  function renderHubView() {
    const layout = computeSlotLayoutSafe(state.hub.lobbies, state.hub.live);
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
    const showOpen = (f === 'all' && layout.lobbies.length > 0) || f === 'open';
    const showEmpty = f === 'all' || f === 'empty';
    const showLive = (f === 'all' && layout.live.length > 0) || f === 'live';
    $('openGamesSection').classList.toggle('hidden', !showOpen);
    $('emptyRoomsSection').classList.toggle('hidden', !showEmpty);
    $('liveGamesSection').classList.toggle('hidden', !showLive);

    renderOpenGames(layout.lobbies);
    renderEmptyRoomsPool(layout);
    renderLiveGames(layout.live);
  }

  function buildMapThumb(mapName) {
    const src = toImageSrc('', mapName);
    if (src) {
      const img = el('img', 'map-thumb');
      img.src = src;
      img.alt = formatMapLabel(mapName);
      img.onerror = () => {
        const fb = el('div', 'map-thumb-fallback', formatMapLabel(mapName).slice(0, 2).toUpperCase());
        if (img.parentNode) img.parentNode.replaceChild(fb, img);
      };
      return img;
    }
    return el('div', 'map-thumb-fallback', formatMapLabel(mapName).slice(0, 2).toUpperCase());
  }

  function renderOpenGames(lobbies) {
    const container = $('openGamesGrid');
    clearNode(container);

    if (!lobbies.length) {
      const box = el('div', 'empty-state-box');
      box.style.gridColumn = '1 / -1';
      box.appendChild(el('span', '', state.hub.online
        ? 'No open rooms waiting right now. Host one in an empty room below!'
        : 'Server offline — host a Private game with bots below.'));
      const btn = el('button', 'btn-sm btn-emerald', '+ Host Game');
      btn.type = 'button';
      btn.addEventListener('click', () => modalsCtrl.openHostPrompt(null));
      box.appendChild(btn);
      container.appendChild(box);
      return;
    }

    const colors = ['g', 'r', 'b', 'k'];
    for (const room of lobbies) {
      const isPrivate = room && room.private === true;
      const slotNum = Number.isInteger(room.slot) && room.slot >= 1 ? room.slot : 1;
      const card = el('div', isPrivate ? 'lobby-card locked-card' : 'lobby-card open-card');
      card.appendChild(buildTileArtImg(slotNum));
      card.appendChild(buildMapThumb(room.map));

      const body = el('div', 'card-body');
      const primary = el('div', 'card-primary');
      const top = el('div', 'card-top');
      const titleGroup = el('div', 'card-title-group');
      titleGroup.appendChild(el('span', 'slot-num-pill', `Lobby #${slotNum}`));
      titleGroup.appendChild(el('span', 'card-map', formatMapLabel(room.map)));
      top.appendChild(titleGroup);

      const people = Number(room.people) || 0;
      const bots = Number(room.bots) || 0;
      const size = Number(room.size) || 4;
      const filled = Math.min(size, people + bots);

      if (isPrivate) top.appendChild(el('span', 'badge locked', 'Private'));
      else if (room.mode === '187') top.appendChild(el('span', 'badge mode', '187'));
      else top.appendChild(el('span', 'badge open', `${filled}/${size}`));
      primary.appendChild(top);

      const meta = el('div', 'card-meta');
      const hostSpan = el('span');
      hostSpan.appendChild(el('b', '', room.host || 'Player'));
      meta.appendChild(hostSpan);
      meta.appendChild(document.createTextNode(' \u00b7 '));
      const modeLabel = room.mode === '187' ? 'Mode 187' : 'Highest Score';
      meta.appendChild(el('span', '', room.fog ? `${modeLabel} \u00b7 Fog` : modeLabel));
      primary.appendChild(meta);
      body.appendChild(primary);

      const right = el('div', 'card-right');
      const pips = el('div', 'seat-pips');
      for (let i = 0; i < size; i++) {
        const cls = i < people ? `pip ${colors[i % 4]}` : i < people + bots ? `pip ${colors[i % 4]} bot` : 'pip empty';
        pips.appendChild(el('span', cls));
      }
      right.appendChild(pips);

      if (isPrivate) {
        right.appendChild(el('span', 'section-note', 'Code required'));
      } else {
        const joinBtn = el('button', 'btn-sm btn-emerald', 'Join');
        joinBtn.type = 'button';
        joinBtn.style.cssText = 'height:24px;padding:0 10px;font-size:10px;';
        joinBtn.addEventListener('click', () => joinOnlineRoom(room.code, slotNum));
        right.appendChild(joinBtn);
      }
      body.appendChild(right);
      card.appendChild(body);
      container.appendChild(card);
    }
  }

  function renderEmptyRoomsPool(layout) {
    const container = $('emptyRoomsGrid');
    clearNode(container);

    const slotNumbers = Array.isArray(layout && layout.emptySlotNumbers) ? layout.emptySlotNumbers : [];
    for (const slotNumber of slotNumbers) {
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

      // Big square card (shown in Tiles view)
      const tileHead = el('div', 'empty-slot-tile-head');
      const titleWrap = el('div', 'empty-slot-tile-title-wrap');
      titleWrap.appendChild(el('span', 'slot-num-pill', `#${slotNumber}`));
      titleWrap.appendChild(el('span', 'empty-title', `Lobby ${slotNumber}`));
      tileHead.appendChild(titleWrap);
      tileHead.appendChild(el('span', 'slot-dormant-pill', '\u2022 OPEN'));
      slot.appendChild(tileHead);

      const tileCenter = el('div', 'empty-slot-tile-center');
      tileCenter.appendChild(el('div', 'slot-colony-label', 'OPEN COLONY'));
      tileCenter.appendChild(el('div', 'slot-colony-sub', '4 Ant Slots Available'));
      const hoverCta = el('div', 'slot-hover-cta');
      hoverCta.appendChild(el('span', '', 'HOST LOBBY'));
      tileCenter.appendChild(hoverCta);
      slot.appendChild(tileCenter);

      const tileFoot = el('div', 'empty-slot-tile-foot');
      const pips = el('div', 'seat-pips');
      for (let s = 0; s < 4; s++) pips.appendChild(el('span', 'pip empty'));
      tileFoot.appendChild(pips);
      tileFoot.appendChild(el('span', 'slot-ants-count', '0/4 ANTS'));
      slot.appendChild(tileFoot);

      const openHandler = () => modalsCtrl.openHostPrompt(slotNumber);
      slot.addEventListener('click', openHandler);
      slot.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); openHandler(); }
      });
      container.appendChild(slot);
    }
  }

  function renderLiveGames(liveList) {
    const container = $('liveGamesGrid');
    clearNode(container);

    if (!liveList.length) {
      const box = el('div', 'empty-state-box');
      box.style.gridColumn = '1 / -1';
      box.appendChild(el('span', '', 'No live matches in progress right now.'));
      container.appendChild(box);
      return;
    }

    const scoreCls = ['sc-g', 'sc-r', 'sc-b', 'sc-k'];
    for (const match of liveList) {
      const slotNum = Number.isInteger(match.slot) && match.slot >= 1 ? match.slot : 1;
      const card = el('div', 'lobby-card live-card');
      card.appendChild(buildTileArtImg(slotNum));
      card.appendChild(buildMapThumb(match.map));

      const body = el('div', 'card-body');
      const primary = el('div', 'card-primary');
      const top = el('div', 'card-top');
      const titleGroup = el('div', 'card-title-group');
      titleGroup.appendChild(el('span', 'slot-num-pill', `Lobby #${slotNum}`));
      titleGroup.appendChild(el('span', 'card-map', formatMapLabel(match.map)));
      top.appendChild(titleGroup);

      const liveBadge = el('span', 'badge live');
      liveBadge.appendChild(el('span', 'dot-red'));
      const secs = typeof match.seconds === 'number' ? match.seconds : typeof match.turns === 'number' ? match.turns / 20 : 0;
      liveBadge.appendChild(document.createTextNode(formatMatchClock(secs)));
      top.appendChild(liveBadge);
      primary.appendChild(top);

      const players = Array.isArray(match.players) ? match.players : [];
      const is187 = match.mode === '187';
      primary.appendChild(el('div', 'card-meta', `${players.length || 2} Players \u00b7 ${is187 ? 'Mode 187' : 'Highest Score'}`));
      body.appendChild(primary);

      const right = el('div', 'card-right');
      const scoresWrap = el('div', 'score-strip');
      if (is187) {
        const activeCount = players.length || (Array.isArray(match.scores) ? match.scores.length : 2);
        scoresWrap.appendChild(el('span', 'score-status-187', `Last Colony Standing \u00b7 ${activeCount} active`));
      } else if (Array.isArray(match.scores) && match.scores.length) {
        match.scores.slice(0, 4).forEach((sc, idx) => {
          const val = typeof sc === 'number' ? sc.toLocaleString() : '-';
          scoresWrap.appendChild(el('span', scoreCls[idx % 4], val));
        });
      } else {
        scoresWrap.appendChild(el('span', '', 'In progress'));
      }
      right.appendChild(scoresWrap);

      const specBtn = el('button', 'btn-sm btn-spectate');
      specBtn.type = 'button';
      specBtn.style.cssText = 'height:24px;padding:0 10px;font-size:10px;';
      specBtn.appendChild(createEyeIconSvg());
      specBtn.appendChild(document.createTextNode('Spectate'));
      specBtn.addEventListener('click', () => spectateLiveMatch(match));
      right.appendChild(specBtn);

      body.appendChild(right);
      card.appendChild(body);
      container.appendChild(card);
    }
  }

  // ==================== UNIFIED GAME LOBBY (REAL-TIME /ws SYNC) ====================
  function disconnectLobbyClient(mode) {
    if (state.planSyncTimer) {
      clearTimeout(state.planSyncTimer);
      state.planSyncTimer = null;
    }
    const client = state.lobbyClient;
    state.lobbyClient = null;
    if (client) {
      try {
        if (mode === 'drop') client.drop();
        else client.leave();
      } catch (_err) {}
    }
    state.lobby.connected = false;
    state.lobby.connecting = false;
    state.lobby.serverRoom = null;
    state.lobby.starting = false;
    state.lobby.pendingVisibility = '';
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

  function pushLobbyPlan(overrides) {
    const NET = window.AntsLobbyNet;
    const client = state.lobbyClient;
    if (!NET || !client || !client.canAct() || !client.isLeader()) return false;

    const patch = overrides && typeof overrides === 'object' ? overrides : {};
    const mapRaw = patch.map !== undefined ? patch.map : state.lobby.selectedMapName;
    const mapFile = NET.validMapName(mapRaw) ? mapRaw : '';
    const kinds = Array.isArray(patch.kinds) ? patch.kinds : buildPlanKindsFromSeats();
    const teamsMode = patch.teams !== undefined ? patch.teams : state.lobby.teams;
    const room = state.lobby.serverRoom;
    let teamA = NET.NO_TEAM;
    let teamB = NET.NO_TEAM;
    if (teamsMode === '2v2') {
      if (room && room.teamA !== NET.NO_TEAM && room.teamB !== NET.NO_TEAM && patch.teams === undefined) {
        teamA = room.teamA;
        teamB = room.teamB;
      } else {
        teamA = 0;
        teamB = 1;
      }
    }
    const gameMode = (patch.gameMode !== undefined ? patch.gameMode : state.lobby.gameMode) === '187' ? 1 : 0;
    const hasBots = kinds.some((k) => k >= NET.PLAN.Easy && k <= NET.PLAN.Hard);
    const fog = hasBots ? false : Boolean(room && room.fog);

    const ok = client.setPlan({ map: mapFile, kinds, teamA, teamB, mode: gameMode, fog });
    if (!ok && !state.planSyncTimer) {
      state.planSyncTimer = setTimeout(() => {
        state.planSyncTimer = null;
        pushLobbyPlan();
      }, 360);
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
    if (!state.lobby.pendingVisibility || state.lobby.pendingVisibility === serverVis) {
      state.lobby.visibility = serverVis;
      state.lobby.pendingVisibility = '';
    }

    if (room.map) {
      state.lobby.selectedMapName = room.map;
    }
    state.lobby.gameMode = room.mode === 1 ? '187' : 'highest-score';
    state.lobby.teams = room.teamA !== NET.NO_TEAM && room.teamB !== NET.NO_TEAM ? '2v2' : 'ffa';

    const nextSeats = [];
    for (let s = 0; s < 4; s++) {
      const slot = room.slots[s];
      const planKind = room.plan[s];
      if (slot && (slot.state === NET.SLOT.Client || slot.state === NET.SLOT.Host)) {
        const isYou = s === room.you;
        nextSeats.push({
          role: isYou ? 'you' : 'human',
          name: slot.name || (isYou ? getActivePlayerName() : SEAT_META[s].name),
          rtt: typeof slot.rtt === 'number' && slot.rtt > 0 ? slot.rtt : null,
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
  }

  function connectLobbyClient({ code, visibility, isJoining }) {
    const NET = window.AntsLobbyNet;
    if (!NET) return;

    const wsUrl = toGameWsUrl(state.settings.serverUrl);
    if (!wsUrl) return;

    const client = new NET.LobbyClient({
      url: wsUrl,
      code,
      map: state.lobby.selectedMapName,
      name: getActivePlayerName(),
      join: Boolean(isJoining),
      platform: getLocalPlatformByte(),
    });
    state.lobbyClient = client;
    state.lobby.connecting = true;
    state.lobby.pendingVisibility = isJoining ? '' : visibility;

    let createdOnServer = false;
    let initialSyncSent = false;

    const syncNewRoomIfLeader = () => {
      if (initialSyncSent || isJoining || !createdOnServer) return;
      if (!client.canAct() || !client.isLeader()) return;
      initialSyncSent = true;
      client.setPublic(visibility === 'public');
      pushLobbyPlan();
      setTimeout(() => pollHubState(), 250);
    };

    client.on('welcome', (info) => {
      if (client !== state.lobbyClient) return;
      createdOnServer = Boolean(info && info.created);
      state.lobby.connected = true;
      state.lobby.connecting = false;
      if (info && typeof info.seat === 'number' && info.seat >= 0) {
        state.lobby.youSeat = info.seat;
      }
      if (client.isLeader() && createdOnServer) {
        syncNewRoomIfLeader();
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
    });

    client.on('room', (room) => {
      if (client !== state.lobbyClient) return;
      syncNewRoomIfLeader();
      applyServerRoomToState(room);
      if (state.activeView === 'lobby') {
        renderLobbyView();
      }
      sendHubPresence();
    });

    client.on('joined', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      const color = SEAT_META[ev.seat] ? SEAT_META[ev.seat].name : `Seat ${ev.seat + 1}`;
      appendRoomChatLine('System', `${ev.name || 'Player'} joined ${color}.`, 'sys');
      pollHubState();
    });

    client.on('left', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      appendRoomChatLine('System', `${ev.name || 'Player'} left the lobby.`, 'sys');
      pollHubState();
    });

    client.on('host', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      appendRoomChatLine('System', ev.you ? 'You are now the lobby leader.' : `${ev.name || 'Player'} is now the lobby leader.`, 'sys');
    });

    client.on('chat', (ev) => {
      if (client !== state.lobbyClient || !ev) return;
      const r = state.lobby.serverRoom;
      const author = (r && r.slots && r.slots[ev.sender] && r.slots[ev.sender].name) || (SEAT_META[ev.sender] && SEAT_META[ev.sender].name) || 'Player';
      const kind = ev.sender === state.lobby.youSeat ? 'gold' : 'blue';
      appendRoomChatLine(author, ev.text, kind);
    });

    client.on('notice', (ev) => {
      if (client !== state.lobbyClient || !ev || !ev.text) return;
      appendRoomChatLine('Room', ev.text, 'sys');
    });

    client.on('starting', async () => {
      if (client !== state.lobbyClient || state.lobby.starting) return;
      state.lobby.starting = true;
      const seat = client.seat;
      const seatKey = client.keyBytes ? NET.hexOf(client.keyBytes) : '';
      const rejoinEntry = client.rejoinEntry();
      const roomCode = client.code || state.lobby.roomCode;
      const launchMap = state.lobby.selectedMapName;
      const launchSlot = state.lobby.slotNumber;
      const launchPub = state.lobby.visibility === 'public';
      const launchLighting = state.lobby.lighting;

      // Quiet disconnect so ants_server holds the reserved seat for our key.
      disconnectLobbyClient('drop');

      appendRoomChatLine('System', `Match starting on ${formatMapLabel(launchMap)}...`, 'sys');
      sendCustomPresence({
        at: 'play',
        map: launchMap,
        slot: launchSlot,
        pub: launchPub,
      });

      const res = await platform.launchGame({
        ...buildCommonDisplayLaunchOpts(),
        joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
        room: roomCode,
        seat,
        seatKey,
        rejoinEntry,
        lighting: launchLighting,
        name: getActivePlayerName(),
      });
      if (!res || !res.ok) {
        showToast((res && res.error) || 'Failed to launch game.', true);
      } else {
        showToast('Match launched!');
      }
      pollHubState();
    });

    client.on('removed', () => {
      if (client !== state.lobbyClient) return;
      disconnectLobbyClient('drop');
      state.lobby.roomCode = '';
      state.lobby.slotNumber = null;
      showToast('You were removed from the lobby by the host.', true);
      setActiveView('hub');
      sendHubPresence(true);
      pollHubState();
    });

    client.on('refused', (ev) => {
      if (client !== state.lobbyClient) return;
      const reason = ev && typeof ev.reason === 'number' ? ev.reason : 0;
      disconnectLobbyClient('drop');

      if (isJoining && reason === NET.REJECT.MatchRunning) {
        showToast(`Match in ${code} is already running — launching game to join/rejoin...`);
        platform.launchGame({
          ...buildCommonDisplayLaunchOpts(),
          joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
          room: code,
          lighting: state.lobby.lighting,
          name: getActivePlayerName(),
        });
        state.lobby.roomCode = '';
        state.lobby.slotNumber = null;
        setActiveView('hub');
        sendHubPresence(true);
        return;
      }

      const reasonMessages = {
        [NET.REJECT.Full]: `Room "${code}" is full.`,
        [NET.REJECT.NoSuchRoom]: `Room "${code}" was not found.`,
        [NET.REJECT.VersionMismatch]: 'Client protocol version does not match the server.',
        [NET.REJECT.BadRequest]: 'Room request was rejected by the server.',
        [NET.REJECT.MatchRunning]: `Match in "${code}" is already in progress.`,
      };
      const errMsg = reasonMessages[reason] || (ev && ev.error) || `Could not connect to room ${code}.`;
      showToast(errMsg, true);
      if (isJoining) {
        state.lobby.roomCode = '';
        state.lobby.slotNumber = null;
        setActiveView('hub');
      } else {
        renderLobbyView();
      }
      sendHubPresence(true);
    });

    client.on('status', (st) => {
      if (client !== state.lobbyClient) return;
      if (st === 'offline' && state.activeView === 'lobby') {
        $('roomChatSub').textContent = `Room ${code} \u00b7 Reconnecting...`;
      }
    });

    client.connect();
  }

  function openUnifiedLobby(opts) {
    const options = opts || {};
    const joinCode = typeof options.joinCode === 'string' ? options.joinCode.trim().toLowerCase() : '';
    const isJoining = Boolean(joinCode);
    // Fail closed to private ('invite') whenever joining until server Room confirms room.isPublic === true.
    const vis = isJoining ? 'invite' : (options.visibility === 'invite' ? 'invite' : 'public');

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

    state.lobby.visibility = vis;
    state.lobby.pendingVisibility = '';
    state.lobby.slotNumber = slot;
    state.lobby.roomCode = code;
    state.lobby.joinMode = isJoining;
    state.lobby.teams = 'ffa';
    state.lobby.gameMode = 'highest-score';
    state.lobby.seats = createDefaultSeats();
    state.lobby.chatLines = [];
    state.lobby.connected = false;
    state.lobby.connecting = false;
    state.lobby.isLeader = !isJoining;
    state.lobby.youSeat = 0;
    state.lobby.leaderSeat = 0;
    state.lobby.ready = false;
    state.lobby.serverRoom = null;
    state.lobby.starting = false;

    const canConnectOnline = Boolean(window.AntsLobbyNet) && (state.hub.online || state.wsConnected || isJoining);
    if (canConnectOnline) {
      connectLobbyClient({ code, visibility: vis, isJoining });
    } else {
      appendRoomChatLine('System', 'Offline lobby ready. Pick bots, rules, and map, then click START GAME.', 'sys');
    }

    setActiveView('lobby');
    sendHubPresence(true);
  }

  function leaveLobby() {
    disconnectLobbyClient('leave');
    state.lobby.roomCode = '';
    state.lobby.slotNumber = null;
    state.lobby.joinMode = false;
    state.lobby.isLeader = true;
    state.lobby.ready = false;
    state.lobby.seats = createDefaultSeats();
    setActiveView('hub');
    sendHubPresence(true);
    setTimeout(() => pollHubState(), 200);
  }

  function appendRoomChatLine(author, text, kind) {
    state.lobby.chatLines.push({ ts: formatTime(Date.now()), author, text, kind: kind || '' });
    if (state.lobby.chatLines.length > MAX_CHAT_LINES) state.lobby.chatLines.shift();
    if (!state.chatExpanded || state.activeChatTab !== 'room') {
      state.roomChatUnread++;
      updateChatDockVisibility();
    }
    renderRoomChat();
  }

  function renderRoomChat() {
    const feed = $('roomChatFeed');
    clearNode(feed);
    for (const line of state.lobby.chatLines) {
      const row = el('div', 'chat-line');
      row.appendChild(el('span', 'chat-ts', line.ts));
      row.appendChild(el('span', `chat-author ${line.kind || ''}`.trim(), line.author));
      row.appendChild(el('span', 'chat-text', line.text));
      feed.appendChild(row);
    }
    feed.scrollTop = feed.scrollHeight;
  }

  function renderLobbyView() {
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const room = state.lobby.serverRoom;
    let hostName = getActivePlayerName();
    if (isConnected && room && room.leader !== 255 && room.slots[room.leader] && room.slots[room.leader].name) {
      hostName = room.slots[room.leader].name;
    }

    const vis = state.lobby.visibility;
    const slotSuffix = state.lobby.slotNumber ? ` (Room #${state.lobby.slotNumber})` : '';
    $('lobbyTitle').textContent = `${hostName}'s Game Lobby${slotSuffix}`;

    const visBadge = $('lobbyVisBadge');
    const connStateTag = state.lobby.connecting ? ' \u00b7 Connecting...' : (isConnected ? '' : ' \u00b7 Offline');
    if (vis === 'public') {
      visBadge.className = 'badge open';
      visBadge.textContent = 'Public Game';
      $('lobbySubtitle').textContent = isLeader
        ? 'Listed in Open & Waiting Rooms so players can join, or fill seats with bots.'
        : 'Joined public lobby — click READY when you are ready for the host to start.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Public${connStateTag}`;
    } else {
      visBadge.className = 'badge locked';
      visBadge.textContent = 'Private Game';
      $('lobbySubtitle').textContent = isLeader
        ? 'Share the room code or invite link so friends can join, or fill seats with bots.'
        : 'Joined private lobby — click READY when you are ready for the host to start.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Private${connStateTag}`;
    }

    $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.classList.toggle('active', btn.dataset.vis === vis);
      btn.disabled = !isLeader;
    });
    $('lobbyTeamsSelect').value = state.lobby.teams;
    $('lobbyTeamsSelect').disabled = !isLeader;
    $('lobbyModeSelect').value = state.lobby.gameMode;
    $('lobbyModeSelect').disabled = !isLeader;
    const lightSel = $('lobbyLightingSelect');
    if (lightSel) lightSel.value = state.lobby.lighting || 'day';
    $('lobbyCountdownSelect').value = String(state.lobby.countdown);
    $('lobbyCountdownSelect').disabled = isConnected;

    renderSeatCards();
    renderMapPicker();
    renderRoomChat();
    updateLaunchSummary();
  }

  function renderSeatCards() {
    const grid = $('seatGrid');
    clearNode(grid);
    const playerName = getActivePlayerName();
    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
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

    SEAT_META.forEach((meta, idx) => {
      const seat = state.lobby.seats[idx] || { role: 'open' };
      if (seat.role === 'you' || seat.role === 'human') humanCount++;
      else if (seat.role.startsWith('bot-')) botCount++;
      else if (seat.role === 'open') openCount++;

      const card = el('div', `seat-card ${meta.cls}${seat.role === 'empty' || seat.role === 'open' ? ' is-empty' : ''}`);
      const head = el('div', 'seat-head');
      const colorWrap = el('div', 'seat-color');
      colorWrap.appendChild(el('span', `swatch ${meta.swatch}`));
      colorWrap.appendChild(document.createTextNode(meta.name));
      head.appendChild(colorWrap);

      const headRight = el('div', 'seat-head-right');
      if (seat.role === 'you' || seat.role === 'human') {
        const pingVal = typeof seat.rtt === 'number' ? seat.rtt : (seat.role === 'you' ? state.myPingMs : null);
        if (pingVal !== null) {
          const { node: bars, tooltip } = buildPingBars(pingVal);
          card.title = tooltip;
          headRight.appendChild(bars);
        }
        if (seat.isLeader && isConnected) {
          headRight.appendChild(el('span', 'badge mode', seat.role === 'you' ? 'Host \u00b7 You' : 'Host'));
        } else if (seat.ready) {
          headRight.appendChild(el('span', 'badge open', 'Ready \u2713'));
        } else if (seat.mustReady) {
          headRight.appendChild(el('span', 'badge locked', 'Not Ready'));
        } else {
          const [bCls, bLbl] = badgeMap[seat.role] || badgeMap.empty;
          headRight.appendChild(el('span', bCls, bLbl));
        }
      } else {
        const [bCls, bLbl] = badgeMap[seat.role] || badgeMap.empty;
        headRight.appendChild(el('span', bCls, bLbl));
      }
      head.appendChild(headRight);
      card.appendChild(head);

      // Occupied by another online human player
      if (seat.role === 'human') {
        const bar = el('div', 'seat-occupant-bar');
        const nameSpan = el('span', 'seat-occupant-name', seat.name || 'Player');
        if (typeof seat.rtt === 'number') nameSpan.title = `Ping: ${Math.round(seat.rtt)} ms`;
        bar.appendChild(nameSpan);

        if (isLeader && state.lobbyClient && state.lobbyClient.canAct()) {
          const actions = el('div', 'seat-occupant-actions');
          const swapBtn = el('button', 'seat-mini-btn', 'Swap');
          swapBtn.type = 'button';
          swapBtn.title = `Swap seats with ${seat.name || 'Player'}`;
          swapBtn.addEventListener('click', () => {
            if (!state.lobbyClient) return;
            state.lobbyClient.move(state.lobby.youSeat, idx, state.lobbyClient.guardNow());
          });
          actions.appendChild(swapBtn);

          const kickBtn = el('button', 'seat-mini-btn danger', 'Kick');
          kickBtn.type = 'button';
          kickBtn.title = `Remove ${seat.name || 'Player'} from lobby`;
          kickBtn.addEventListener('click', () => {
            if (!state.lobbyClient) return;
            state.lobbyClient.remove(idx, state.lobbyClient.guardNow());
          });
          actions.appendChild(kickBtn);
          bar.appendChild(actions);
        }
        card.appendChild(bar);
        grid.appendChild(card);
        return;
      }

      // Non-leader guest sees read-only occupant summary for all seats
      if (!isLeader) {
        const labelMap = {
          you: `${seat.name || playerName} (You)`,
          open: 'Open Seat (Online Player)',
          'bot-easy': 'Bot (Easy)',
          'bot-medium': 'Bot (Medium)',
          'bot-hard': 'Bot (Hard)',
          empty: 'None',
        };
        const bar = el('div', 'seat-occupant-bar');
        bar.appendChild(el('span', 'seat-occupant-name', labelMap[seat.role] || 'None'));
        card.appendChild(bar);
        grid.appendChild(card);
        return;
      }

      const sel = el('select', 'ui-select');
      sel.setAttribute('aria-label', `${meta.name} occupant`);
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

      sel.addEventListener('change', () => {
        const nextVal = sel.value;
        if (isConnected && state.lobbyClient && state.lobbyClient.canAct()) {
          if (nextVal === 'you') {
            state.lobbyClient.move(state.lobby.youSeat, idx, state.lobbyClient.guardNow());
            return;
          }
          if (seat.role === 'you') {
            const targetSeat = state.lobby.seats.findIndex((s, i) => i !== idx && s.role !== 'human');
            if (targetSeat >= 0) {
              state.lobbyClient.move(idx, targetSeat, state.lobbyClient.guardNow());
            } else {
              renderSeatCards();
            }
            return;
          }
          seat.role = nextVal;
          pushLobbyPlan();
          renderSeatCards();
          updateLaunchSummary();
          return;
        }

        // Offline local seat editing
        if (nextVal === 'you') {
          state.lobby.seats.forEach((s, otherIdx) => { if (otherIdx !== idx && s.role === 'you') s.role = 'open'; });
        } else if (seat.role === 'you') {
          state.lobby.seats[idx === 0 ? 1 : 0].role = 'you';
        }
        seat.role = nextVal;
        renderSeatCards();
        updateLaunchSummary();
      });

      card.appendChild(sel);
      grid.appendChild(card);
    });

    const parts = [`${humanCount} Human${humanCount === 1 ? '' : 's'}`];
    if (botCount > 0) parts.push(`${botCount} Bot${botCount === 1 ? '' : 's'}`);
    if (openCount > 0) parts.push(`${openCount} Open`);
    $('seatSummaryNote').textContent = parts.join(' \u00b7 ');
  }

  function ensureMapPicker() {
    if (state.mapPickerCtrl) return state.mapPickerCtrl;
    const mount = $('mapPickerMount');
    if (!mount || !window.AntsMapPicker || typeof window.AntsMapPicker.create !== 'function') {
      return null;
    }
    state.mapPickerCtrl = window.AntsMapPicker.create({
      container: mount,
      getImageSrc: (map) => toImageSrc(map && (map.previewPath || map.thumb), map && (map.file || map.name)),
      onSelect: (map) => {
        if (!map) return;
        const isLeader = !state.lobby.connected || state.lobby.isLeader;
        if (!isLeader) return;
        const nextFile = map.file || map.name;
        if (!nextFile) return;
        state.lobby.selectedMapName = nextFile;
        pushLobbyPlan({ map: nextFile });
        updateLaunchSummary();
        sendHubPresence();
      },
    });
    return state.mapPickerCtrl;
  }

  function syncMapPickerCatalog() {
    const badge = $('mapCatalogCountBadge');
    if (badge) {
      badge.textContent = `${state.maps.length} ${state.maps.length === 1 ? 'map' : 'maps'}`;
    }
    const picker = ensureMapPicker();
    if (!picker) return;
    picker.setMaps(state.maps);
    if (!findMapInCatalog(state.lobby.selectedMapName) && state.maps.length > 0) {
      state.lobby.selectedMapName = state.maps[0].file || state.maps[0].name;
    }
    picker.setSelected(state.lobby.selectedMapName);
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
    const mapObj = findMapInCatalog(state.lobby.selectedMapName);
    const mapLabel = mapObj ? mapObj.displayName : formatMapLabel(state.lobby.selectedMapName);
    const lightLabel = LIGHTING_LABELS[state.lobby.lighting] || 'Daylight';
    const dispLabel = state.settings.displayMode === 'windowed' ? `Windowed ${state.settings.resolution}` : 'Fullscreen';
    $('launchSummaryText').textContent = `${mapLabel} \u00b7 ${lightLabel} \u00b7 ${dispLabel}`;

    const isConnected = state.lobby.connected;
    const isLeader = !isConnected || state.lobby.isLeader;
    const startBtn = $('btnStartGame');
    const readyBtn = $('btnLobbyReady');
    const readyLbl = $('lobbyReadyLabel');

    if (isConnected && !isLeader) {
      startBtn.classList.add('hidden');
      if (readyBtn) {
        readyBtn.classList.remove('hidden');
        readyBtn.disabled = state.gameRunning || state.lobby.starting;
        readyBtn.classList.toggle('is-ready', Boolean(state.lobby.ready));
        if (readyLbl) readyLbl.textContent = state.lobby.ready ? 'READY \u2713' : 'READY';
      }
      if (!state.gameRunning) {
        $('launchStatusBadge').textContent = state.lobby.ready ? 'Waiting for host to start...' : 'Click READY to signal host';
      }
    } else {
      startBtn.classList.remove('hidden');
      if (readyBtn) readyBtn.classList.add('hidden');
      let waitingNames = [];
      if (isConnected && window.AntsLobbyNet && state.lobby.serverRoom) {
        const waitSeats = window.AntsLobbyNet.waitingFor(state.lobby.serverRoom);
        waitingNames = waitSeats.map((s) => (state.lobby.serverRoom.slots[s] && state.lobby.serverRoom.slots[s].name) || SEAT_META[s].name);
      }
      startBtn.disabled = state.gameRunning || state.lobby.starting || state.lobby.connecting;
      if (!state.gameRunning) {
        $('launchStatusBadge').textContent = waitingNames.length
          ? `Waiting for Ready: ${waitingNames.join(', ')}`
          : 'Returns to hub on exit';
      }
    }
  }

  // ==================== GAME LAUNCH ACTIONS ====================
  async function launchFromLobby() {
    const NET = window.AntsLobbyNet;
    const mapObj = findMapInCatalog(state.lobby.selectedMapName);
    const mapArg = mapObj ? mapObj.path || mapObj.file || mapObj.name : state.lobby.selectedMapName;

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
      if (!state.lobbyClient.isLeader()) {
        showToast('Only the lobby leader can start the match.', true);
        return;
      }
      const totalPlayers = humanCount + bots.length;
      if (totalPlayers >= 2) {
        if (NET && state.lobby.serverRoom) {
          const unready = NET.waitingFor(state.lobby.serverRoom);
          if (unready.length > 0) {
            const names = unready.map((s) => (state.lobby.serverRoom.slots[s] && state.lobby.serverRoom.slots[s].name) || SEAT_META[s].name);
            showToast(`Waiting for ${names.join(', ')} to Ready up.`, true);
            return;
          }
        }
        const sent = state.lobbyClient.start();
        if (!sent) {
          showToast('Unable to start match right now — wait a moment and try again.', true);
        } else {
          appendRoomChatLine('System', 'Starting match for all players...', 'sys');
        }
        return;
      }

      // Single player with no bots/opponents: leave the online room and run a solo practice match locally.
      disconnectLobbyClient('leave');
      sendCustomPresence({ at: 'play', map: state.lobby.selectedMapName, slot: state.lobby.slotNumber, pub: false });
      const soloRes = await platform.launchGame({
        ...buildCommonDisplayLaunchOpts(),
        map: mapArg,
        player: playerSeat,
        alone: true,
        teams: 'ffa',
        gameMode: state.lobby.gameMode,
        startCardSeconds: Number(state.lobby.countdown),
        lighting: state.lobby.lighting,
      });
      if (!soloRes || !soloRes.ok) showToast((soloRes && soloRes.error) || 'Failed to launch game.', true);
      else showToast('Solo match launched!');
      pollHubState();
      return;
    }

    // Offline local solo / bots fallback
    const opts = {
      ...buildCommonDisplayLaunchOpts(),
      map: mapArg,
      player: playerSeat,
      startCardSeconds: Number(state.lobby.countdown),
      teams: state.lobby.teams === '2v2' ? '0+1' : 'ffa',
      gameMode: state.lobby.gameMode,
      lighting: state.lobby.lighting,
    };
    if (bots.length === 0) opts.alone = true;
    else opts.bots = bots;

    appendRoomChatLine('System', `Launching ${formatMapLabel(state.lobby.selectedMapName)}...`, 'sys');
    const res = await platform.launchGame(opts);
    if (!res || !res.ok) showToast((res && res.error) || 'Failed to launch game.', true);
    else showToast('Match launched!');
  }

  async function joinOnlineRoom(code, slotNumber) {
    const clean = String(code || '').trim().toLowerCase().replace(/\s+/g, '-');
    if (!clean) { showToast('Enter a room code to join.', true); return; }
    if (window.AntsLobbyNet) {
      openUnifiedLobby({
        visibility: 'invite',
        joinCode: clean,
        slotNumber: Number.isInteger(slotNumber) && slotNumber >= 1 ? slotNumber : (parseRoomSlotSafe(clean) || null),
      });
      return;
    }
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
      room: clean,
      lighting: state.lobby.lighting,
    });
    if (!res || !res.ok) showToast((res && res.error) || `Could not join room ${clean}.`, true);
    else showToast(`Joining room ${clean}...`);
  }

  async function spectateLiveMatch(match) {
    if (!match || !match.id) return;
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      liveId: match.id,
      lighting: state.lobby.lighting,
    });
    if (!res || !res.ok) {
      showToast((res && res.error) || `Live match stream unavailable for ${formatMapLabel(match.map)}.`, true);
    } else {
      showToast(`Spectating ${formatMapLabel(match.map)}...`);
    }
  }

  // ==================== GLOBAL CHAT & ONLINE PLAYERS ====================
  function buildHubWsUrl() {
    const base = platform.normalizeServerUrl(state.settings.serverUrl).replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + '/hub/ws';
    if (state.platformInfo && state.platformInfo.devMode && state.devUser) {
      return `${base}?user=${encodeURIComponent(state.devUser)}`;
    }
    return base;
  }

  function appendGlobalChatLine(author, text, kind, tsMs, skipUnread) {
    const entry = { ts: formatTime(tsMs || Date.now()), author: String(author || 'System'), text: String(text || ''), kind: kind || '' };
    state.globalChatLines.push(entry);
    if (state.globalChatLines.length > MAX_CHAT_LINES) state.globalChatLines.shift();
    if (!skipUnread && (!state.chatExpanded || state.activeChatTab !== 'global')) {
      state.chatUnread++;
      updateChatDockVisibility();
    }
    $('chatCompactPreview').textContent = `${entry.author}: ${entry.text}`;
    renderGlobalChat();
  }

  function renderGlobalChat() {
    const feed = $('globalChatFeed');
    clearNode(feed);
    const lines = state.globalChatLines.length
      ? state.globalChatLines
      : [{ ts: formatTime(Date.now()), author: 'System', text: 'Welcome to Ants & Uncles Global Chat.', kind: 'sys' }];
    for (const line of lines) {
      const row = el('div', 'chat-line');
      row.appendChild(el('span', 'chat-ts', line.ts));
      row.appendChild(el('span', `chat-author ${line.kind || ''}`.trim(), line.author));
      row.appendChild(el('span', 'chat-text', line.text));
      feed.appendChild(row);
    }
    feed.scrollTop = feed.scrollHeight;
  }

  function disconnectGlobalChat() {
    if (state.wsReconnectTimer) { clearTimeout(state.wsReconnectTimer); state.wsReconnectTimer = null; }
    if (state.wsPingTimer) { clearInterval(state.wsPingTimer); state.wsPingTimer = null; }
    if (state.ws) {
      try { state.ws.onopen = state.ws.onmessage = state.ws.onclose = state.ws.onerror = null; state.ws.close(); } catch (_err) {}
      state.ws = null;
    }
    state.wsConnected = false;
    state.wsAuthenticated = false;
  }

  function scheduleChatReconnect() {
    if (state.wsReconnectTimer) return;
    const wait = state.wsBackoffMs;
    state.wsBackoffMs = Math.min(30000, Math.floor(state.wsBackoffMs * 1.6));
    state.wsReconnectTimer = setTimeout(() => { state.wsReconnectTimer = null; connectGlobalChat(); }, wait);
  }

  function sendHubPing() {
    if (state.ws && state.ws.readyState === WebSocket.OPEN) {
      state.wsPingSentAt = Date.now();
      try {
        state.ws.send(JSON.stringify({ t: 'ping', ts: state.wsPingSentAt }));
      } catch (_err) {}
    }
  }

  function sendCustomPresence(patch, force) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const payload = { t: 'here', at: (patch && patch.at) || 'home' };
    if (patch && typeof patch.pub === 'boolean') payload.pub = patch.pub;
    if (patch && typeof patch.map === 'string' && patch.map) payload.map = patch.map;
    if (patch && Number.isInteger(patch.slot) && patch.slot > 0) payload.slot = patch.slot;
    if (patch && typeof patch.code === 'string' && patch.code && payload.pub === true) payload.code = patch.code;
    if (typeof state.myPingMs === 'number' && Number.isFinite(state.myPingMs)) {
      payload.ping = Math.max(0, Math.min(9999, Math.round(state.myPingMs)));
    }
    const serialized = JSON.stringify(payload);
    if (!force && serialized === state.lastPresenceKey) return;
    state.lastPresenceKey = serialized;
    try { state.ws.send(serialized); } catch (_err) {}
  }

  function sendHubPresence(force) {
    if (!state.ws || state.ws.readyState !== WebSocket.OPEN) return;
    const isConfirmedPublic = Boolean(
      state.lobby.connected &&
      state.lobby.serverRoom &&
      state.lobby.serverRoom.isPublic === true
    );
    if (state.gameRunning) {
      sendCustomPresence({
        at: 'play',
        map: state.lobby.selectedMapName || '',
        slot: state.lobby.slotNumber || 0,
        pub: isConfirmedPublic,
      }, force);
      return;
    }
    if ((state.lobbyClient || state.activeView === 'lobby') && state.lobby.roomCode) {
      sendCustomPresence({
        at: 'wait',
        map: state.lobby.selectedMapName || '',
        slot: state.lobby.slotNumber || 0,
        pub: isConfirmedPublic,
        code: isConfirmedPublic ? state.lobby.roomCode : '',
      }, force);
      return;
    }
    sendCustomPresence({ at: 'home' }, force);
  }

  function connectGlobalChat() {
    disconnectGlobalChat();
    state.lastPresenceKey = '';
    $('globalChatStatus').textContent = 'Connecting...';
    let ws;
    try { ws = new WebSocket(buildHubWsUrl()); } catch (_err) {
      $('globalChatStatus').textContent = 'Offline';
      scheduleChatReconnect();
      return;
    }
    state.ws = ws;

    ws.onopen = () => {
      state.wsConnected = true;
      state.wsBackoffMs = 1500;
      $('globalChatStatus').textContent = 'Connected';
      updateNavStats();
      sendHubPing();
      sendHubPresence(true);
      state.wsPingTimer = setInterval(sendHubPing, HUB_PING_INTERVAL_MS);
    };

    ws.onmessage = (ev) => {
      if (typeof ev.data !== 'string' || ev.data.length > 240000) return;
      let msg;
      try { msg = JSON.parse(ev.data); } catch (_err) { return; }
      if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') return;

      if (msg.t === 'pong') {
        const sent = typeof msg.ts === 'number' && msg.ts > 0 ? msg.ts : state.wsPingSentAt;
        if (sent > 0) {
          const rtt = Math.max(0, Math.min(9999, Math.round(Date.now() - sent)));
          const prev = state.myPingMs;
          state.myPingMs = rtt;
          if (prev === null || Math.abs(rtt - prev) >= 5) {
            sendHubPresence(true);
          }
          renderSidebarPlayers();
        }
        return;
      }

      if (msg.t === 'welcome') {
        state.wsAuthenticated = Boolean(msg.you && msg.you.name);
        if (state.wsAuthenticated) {
          const base = platform.normalizeServerUrl(state.settings.serverUrl);
          const pic = msg.you.pic || msg.you.avatar || '';
          const avatarUrl = pic
            ? (String(pic).startsWith('http') ? String(pic) : `${base}/hub/pic/${encodeURIComponent(String(pic))}.png`)
            : '';
          state.discordUser = { name: msg.you.name, role: msg.you.role || 'none', avatarUrl };
          modalsCtrl.closeUsernameModal();
        } else {
          state.discordUser = null;
        }
        if (typeof msg.online === 'number') state.onlineCount = msg.online;
        if (Array.isArray(msg.history)) {
          state.globalChatLines = [];
          for (const h of msg.history.slice(-50)) {
            if (h && typeof h.text === 'string') {
              appendGlobalChatLine(h.name || 'Player', h.text, h.sys ? 'sys' : h.mod ? 'gold' : '', typeof h.at === 'number' ? h.at * 1000 : Date.now(), true);
            }
          }
        }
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
        sendHubPresence(true);
        if (state.activeView === 'lobby') renderLobbyView();
      } else if (msg.t === 'you') {
        if (msg.you && msg.you.name) {
          state.wsAuthenticated = true;
          const base = platform.normalizeServerUrl(state.settings.serverUrl);
          const pic = msg.you.pic || msg.you.avatar || '';
          const avatarUrl = pic
            ? (/^https?:\/\//i.test(String(pic)) ? String(pic) : `${base}/hub/pic/${encodeURIComponent(String(pic))}.png`)
            : (state.discordUser && state.discordUser.avatarUrl) || '';
          state.discordUser = { name: msg.you.name, role: msg.you.role || 'none', avatarUrl };
        } else {
          state.wsAuthenticated = false;
          state.discordUser = null;
        }
        renderPinnedBanner();
        updateProfileHeader();
        renderSidebarPlayers();
      } else if (msg.t === 'cmds' && Array.isArray(msg.rows)) {
        state.hubCommands = msg.rows;
      } else if (msg.t === 'pin') {
        state.pinnedAnnouncement = msg.text ? { text: msg.text, by: msg.by || 'Staff' } : null;
        state.pinDismissedText = '';
        renderPinnedBanner();
      } else if (msg.t === 'del' && typeof msg.id === 'number') {
        state.globalChatLines = state.globalChatLines.filter((l) => l.id !== msg.id);
        renderGlobalChat();
      } else if (msg.t === 'reply') {
        const text = msg.text || (msg.c === 'help' ? 'Commands: /help, /pin TEXT, /unpin, /mute NAME MIN, /unmute NAME, /kick NAME, /ban NAME, /unban NAME, /mutes, /bans' : `/${msg.c || 'cmd'}: ${msg.r || 'done'}`);
        appendGlobalChatLine('System', text, 'sys');
      } else if (msg.t === 'ok') {
        appendGlobalChatLine('System', msg.text || `Done (${msg.action || 'ok'}).`, 'sys');
      } else if (msg.t === 'line' && typeof msg.text === 'string') {
        appendGlobalChatLine(msg.name || 'Player', msg.text, msg.sys ? 'sys' : msg.mod ? 'gold' : '', typeof msg.at === 'number' ? msg.at * 1000 : Date.now());
      } else if (msg.t === 'online') {
        if (typeof msg.count === 'number') state.onlineCount = msg.count;
        else if (typeof msg.online === 'number') state.onlineCount = msg.online;
        if (Array.isArray(msg.players)) { state.onlinePlayers = msg.players; renderSidebarPlayers(); }
        updateNavStats();
      } else if (msg.t === 'players' && Array.isArray(msg.players)) {
        state.onlinePlayers = msg.players;
        renderSidebarPlayers();
      } else if (msg.t === 'err') {
        const errText = msg.code === 'login' ? 'Sign in with Discord to send messages.' : `Chat notice: ${msg.code || 'not sent'}`;
        appendGlobalChatLine('System', errText, 'sys');
      }
    };

    ws.onclose = () => {
      state.wsConnected = false;
      state.wsAuthenticated = false;
      state.discordUser = null;
      $('globalChatStatus').textContent = 'Reconnecting...';
      updateProfileHeader();
      updateNavStats();
      scheduleChatReconnect();
    };
  }

  async function handleDiscordLogin() {
    const res = await platform.loginDiscord();
    if (res && res.ok) {
      if (res.devUser) state.devUser = res.devUser;
      showToast(res.devUser ? `Signed in as ${res.devUser}!` : 'Signed in with Discord!');
      updateProfileHeader();
      if (state.activeView === 'lobby') renderLobbyView();
      connectGlobalChat();
      return true;
    }
    if (res && !res.canceled && res.error) showToast(res.error, true);
    return false;
  }

  async function handleDiscordLogout() {
    await platform.logoutDiscord();
    state.devUser = '';
    state.wsAuthenticated = false;
    state.discordUser = null;
    updateProfileHeader();
    if (state.activeView === 'lobby') renderLobbyView();
    showToast('Signed out.');
    connectGlobalChat();
  }

  function applyUpdaterStatus(payload) {
    if (!payload || typeof payload !== 'object') return;
    state.updaterStatus = payload;
    const statusLabel = $('updaterStatusLabel');
    const pill = $('btnUpdateReady');
    const st = payload.status || 'idle';
    if (st === 'checking' && statusLabel) statusLabel.textContent = 'Checking for updates...';
    else if (st === 'available' && statusLabel) statusLabel.textContent = `Update v${payload.version || ''} found. Downloading...`;
    else if (st === 'downloading' && statusLabel) statusLabel.textContent = `Downloading update (${payload.percent || 0}%)...`;
    else if (st === 'downloaded') {
      if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} ready to install.`;
      if (pill) pill.classList.remove('hidden');
      showToast(`Update v${payload.version || ''} ready — click Update Ready to restart.`);
    } else if (st === 'not-available' && statusLabel) {
      statusLabel.textContent = `Up to date (v${payload.version || state.platformInfo.appVersion || '0.1.0'}).`;
    } else if (st === 'dev' && statusLabel) {
      statusLabel.textContent = `Development build (v${payload.version || state.platformInfo.appVersion || '0.1.0'}).`;
    } else if (st === 'error' && statusLabel) {
      statusLabel.textContent = payload.error || 'Could not check for updates.';
    }
  }

  function resolvePlayerPresence(p) {
    const st = String((p && (p.state || p.status || p.at)) || 'look').toLowerCase();
    const mapLabel = p && p.map ? formatMapLabel(p.map) : '';
    const slotNum = p && Number.isInteger(p.slot) && p.slot > 0 ? p.slot : 0;

    if (st.includes('play') || st.includes('game')) {
      return {
        dotCls: 'play',
        statusCls: 'play',
        isActive: true,
        detail: (p && p.detail) || (mapLabel ? `Playing \u00b7 ${mapLabel}` : 'Playing'),
        joinCode: '',
        slot: slotNum,
      };
    }
    if (st.includes('wait') || st.includes('room') || st.includes('lobby')) {
      const isPrivate = p && p.pub === false;
      let detail = (p && p.detail) || '';
      if (!detail) {
        if (isPrivate) detail = 'Private Lobby';
        else if (slotNum > 0 && mapLabel) detail = `Lobby #${slotNum} \u00b7 ${mapLabel}`;
        else if (slotNum > 0) detail = `Lobby #${slotNum}`;
        else if (mapLabel) detail = `In Lobby \u00b7 ${mapLabel}`;
        else detail = 'In Lobby';
      }
      return {
        dotCls: 'wait',
        statusCls: 'wait',
        isActive: true,
        detail,
        joinCode: !isPrivate && p && typeof p.code === 'string' && p.code ? p.code : '',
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
    clearNode(list);
    const admins = [];
    const mods = [];
    const playing = [];
    const waiting = [];
    const looking = [];

    if (state.onlinePlayers.length > 0) {
      for (const p of state.onlinePlayers) {
        if (!p || typeof p.name !== 'string') continue;
        const pres = resolvePlayerPresence(p);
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
        else if (pres.dotCls === 'wait') waiting.push(enriched);
        else looking.push(enriched);
      }
    } else {
      for (const match of state.hub.live) {
        const mapLabel = formatMapLabel(match.map);
        for (const raw of Array.isArray(match.players) ? match.players : []) {
          const m = /^(Green|Red|Blue|Black)(?: \((.*)\))?$/.exec(String(raw));
          const name = m ? m[2] || m[1] : String(raw);
          if (!/\(bot/i.test(name)) {
            playing.push({
              name,
              state: 'play',
              map: match.map,
              detail: `Playing \u00b7 ${mapLabel}`,
              _pres: { dotCls: 'play', statusCls: 'play', isActive: true, detail: `Playing \u00b7 ${mapLabel}`, joinCode: '', slot: match.slot || 0 },
            });
          }
        }
      }
      for (const room of state.hub.lobbies) {
        const slotNum = Number.isInteger(room.slot) && room.slot > 0 ? room.slot : parseRoomSlotSafe(room.code);
        const detail = room.private
          ? 'Private Lobby'
          : (slotNum > 0 ? `Lobby #${slotNum} \u00b7 ${formatMapLabel(room.map)}` : `${formatMapLabel(room.map)} \u00b7 ${room.people || 1}/${room.size || 4}`);
        waiting.push({
          name: room.host || 'Host',
          state: 'wait',
          pub: !room.private,
          slot: slotNum,
          detail,
          code: room.private ? '' : room.code,
          _pres: { dotCls: 'wait', statusCls: 'wait', isActive: true, detail, joinCode: room.private ? '' : room.code, slot: slotNum },
        });
      }
    }

    const myNameLower = getActivePlayerName().toLowerCase();

    const renderGroup = (title, items) => {
      if (!items.length) return;
      const group = el('div');
      const head = el('div', 'p-group-label');
      head.appendChild(el('span', '', title));
      head.appendChild(el('span', '', String(items.length)));
      group.appendChild(head);

      const baseUrl = platform.normalizeServerUrl(state.settings.serverUrl);
      for (const item of items.slice(0, 30)) {
        const pres = item._pres || resolvePlayerPresence(item);
        const row = el('div', 'p-row');
        const pingVal = typeof item.ping === 'number' && Number.isFinite(item.ping)
          ? item.ping
          : (item.name && item.name.toLowerCase() === myNameLower ? state.myPingMs : null);
        const { node: pingBars, tooltip: pingTooltip } = buildPingBars(pingVal);
        row.title = pingTooltip;

        const initial = (item.name || '?').charAt(0).toUpperCase();
        const av = el('div', 'p-av');
        const rawPic = item.pic || item.avatar || (state.discordUser && state.discordUser.name === item.name ? state.discordUser.avatarUrl : '');
        const avatarUrl = rawPic
          ? (/^https?:\/\//i.test(String(rawPic)) ? String(rawPic) : `${baseUrl}/hub/pic/${encodeURIComponent(String(rawPic))}.png`)
          : '';
        if (avatarUrl) {
          const img = el('img');
          img.src = avatarUrl;
          img.alt = item.name || '';
          img.onerror = () => {
            img.remove();
            av.insertBefore(document.createTextNode(initial), av.firstChild);
          };
          av.appendChild(img);
        } else {
          av.appendChild(document.createTextNode(initial));
        }
        av.appendChild(el('span', `p-dot ${pres.dotCls}`));
        row.appendChild(av);

        const info = el('div', 'p-info');
        const nameEl = el('div', 'p-name');
        nameEl.title = pingTooltip;
        nameEl.appendChild(document.createTextNode(item.name || 'Player'));
        appendRoleBadge(nameEl, item.role);
        info.appendChild(nameEl);
        info.appendChild(el('div', `p-status ${pres.statusCls}`.trim(), pres.detail));
        row.appendChild(info);

        const rightMeta = el('div', 'p-right-meta');
        rightMeta.appendChild(pingBars);

        const canJoinRoom = Boolean(pres.joinCode) && !(state.activeView === 'lobby' && state.lobby.roomCode === pres.joinCode);
        if (canJoinRoom) {
          const joinBtn = el('button', 'p-join', 'Join');
          joinBtn.type = 'button';
          joinBtn.addEventListener('click', () => joinOnlineRoom(pres.joinCode, pres.slot || null));
          rightMeta.appendChild(joinBtn);
        }
        row.appendChild(rightMeta);
        group.appendChild(row);
      }
      list.appendChild(group);
    };

    renderGroup('Administrators', admins);
    renderGroup('Moderators', mods);
    renderGroup('Playing', playing);
    renderGroup('Waiting', waiting);
    if (state.sidebarFilter !== 'active') renderGroup('Looking', looking);

    if (!list.firstChild) {
      const empty = el('div', 'p-status', state.hub.online || state.wsConnected ? 'No players listed right now.' : 'Offline — Bot matches available.');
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
    flankImg.onerror = () => { flankImg.style.display = 'none'; };
    stage.appendChild(flankImg);

    const primaryImg = el('img', 'sidebar-ant-primary');
    primaryImg.src = lobbyArtSrcForFile(item.primary);
    primaryImg.alt = '';
    primaryImg.loading = 'lazy';
    primaryImg.setAttribute('aria-hidden', 'true');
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

  // ==================== WEB DESKTOP APP DETECTION ====================
  function detectWebDownloadLabel() {
    const ua = (navigator.userAgent || '').toLowerCase();
    if (ua.includes('mac os') || ua.includes('macintosh')) return 'Download for macOS';
    if (ua.includes('win')) return 'Download for Windows';
    if (ua.includes('linux') && !ua.includes('android')) return 'Download for Linux';
    return 'Download App';
  }

  function renderWebDesktopAppCta() {
    const wrap = $('webDesktopAppCta');
    if (!wrap || platform.isElectron) return;
    wrap.classList.remove('hidden');
    const openBtn = $('btnOpenDesktopApp');
    const dlBtn = $('btnDownloadDesktopApp');
    const installedBtn = $('btnLaunchInstalledApp');
    if (dlBtn) dlBtn.textContent = detectWebDownloadLabel();
    if (openBtn) openBtn.classList.toggle('hidden', !state.desktopAppDetected);
    if (dlBtn) dlBtn.classList.toggle('hidden', state.desktopAppDetected);
    if (installedBtn) installedBtn.classList.toggle('hidden', state.desktopAppDetected);
  }

  async function probeLocalDesktopApp(force) {
    if (platform.isElectron) return;
    const now = Date.now();
    if (!force && now - state.lastBeaconProbeAt < 5000) return;
    state.lastBeaconProbeAt = now;

    const controller = typeof AbortController === 'function' ? new AbortController() : null;
    const timer = controller ? setTimeout(() => controller.abort(), 800) : null;
    try {
      const res = await fetch(`${DESKTOP_BEACON_URL}/ping`, {
        method: 'GET',
        mode: 'cors',
        cache: 'no-store',
        signal: controller ? controller.signal : undefined,
      });
      if (res && res.ok) {
        const data = await res.json().catch(() => null);
        state.desktopAppDetected = Boolean(data && data.ok);
      } else {
        state.desktopAppDetected = false;
      }
    } catch (_err) {
      state.desktopAppDetected = false;
    } finally {
      if (timer) clearTimeout(timer);
    }
    renderWebDesktopAppCta();
  }

  async function openInstalledDesktopApp() {
    const currentRoom = state.activeView === 'lobby' && state.lobby.roomCode ? state.lobby.roomCode : '';
    const deepLink = currentRoom ? `ants3d://join/${encodeURIComponent(currentRoom)}` : 'ants3d://open';
    const openEndpoint = currentRoom
      ? `${DESKTOP_BEACON_URL}/open?room=${encodeURIComponent(currentRoom)}`
      : `${DESKTOP_BEACON_URL}/open`;

    const controller = typeof AbortController === 'function' ? new AbortController() : null;
    const timer = controller ? setTimeout(() => controller.abort(), 1000) : null;
    try {
      const res = await fetch(openEndpoint, {
        method: 'POST',
        mode: 'cors',
        cache: 'no-store',
        signal: controller ? controller.signal : undefined,
      });
      if (res && res.ok) {
        showToast('Switched to Ants & Uncles Desktop App.');
        return;
      }
    } catch (_err) {
      // Fall back to custom URL scheme below.
    } finally {
      if (timer) clearTimeout(timer);
    }
    window.location.href = deepLink;
  }

  // ==================== EVENT WIRING ====================
  function wireEvents() {
    $('brandHome').addEventListener('click', () => setActiveView('hub'));
    $('btnPlay').addEventListener('click', () => {
      if (state.lobbyClient && state.lobby.roomCode && state.activeView !== 'lobby') {
        setActiveView('lobby');
        return;
      }
      if (state.activeView === 'lobby' && state.lobbyClient) return;
      modalsCtrl.openHostPrompt(null);
    });
    $('tabLobbies').addEventListener('click', () => setActiveView('hub'));
    $('tabHistory').addEventListener('click', () => {
      if (state.activeView === 'history' && typeof historyCtrl.closeMatch === 'function' && typeof historyCtrl.getActiveMatchId === 'function' && historyCtrl.getActiveMatchId()) {
        historyCtrl.closeMatch();
        return;
      }
      setActiveView('history');
    });
    const tabMapMaker = $('tabMapMaker');
    if (tabMapMaker) tabMapMaker.addEventListener('click', () => setActiveView('mapmaker'));
    const mmFrame = $('mapMakerFrame');
    if (mmFrame) {
      mmFrame.addEventListener('load', () => syncThemeToMapMakerFrame(state.settings.theme));
    }
    $('profilePill').addEventListener('click', () => modalsCtrl.openSettingsModal('appearance'));

    const openDesktopBtn = $('btnOpenDesktopApp');
    if (openDesktopBtn) openDesktopBtn.addEventListener('click', openInstalledDesktopApp);
    const launchInstalledBtn = $('btnLaunchInstalledApp');
    if (launchInstalledBtn) {
      launchInstalledBtn.addEventListener('click', () => {
        const currentRoom = state.activeView === 'lobby' && state.lobby.roomCode ? state.lobby.roomCode : '';
        window.location.href = currentRoom ? `ants3d://join/${encodeURIComponent(currentRoom)}` : 'ants3d://open';
      });
    }

    $('hubFilterPills').querySelectorAll('.pill').forEach((pill) => {
      pill.addEventListener('click', () => {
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
        const firstOpen = list.find((r) => !r.private && r.code);
        if (firstOpen) joinOnlineRoom(firstOpen.code, firstOpen.slot || null);
        else showToast('No open rooms to quick-join. Enter a room code or host a game!', true);
      }
    });
    $('joinCodeInput').addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); $('btnQuickJoin').click(); } });
    $('btnQuickHost').addEventListener('click', () => modalsCtrl.openHostPrompt(null));

    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.addEventListener('click', () => {
        if (state.lobby.connected && !state.lobby.isLeader) return;
        const nextVis = btn.dataset.vis === 'invite' ? 'invite' : 'public';
        state.lobby.visibility = nextVis;
        if (state.lobbyClient && state.lobbyClient.canAct() && state.lobbyClient.isLeader()) {
          state.lobby.pendingVisibility = nextVis;
          state.lobbyClient.setPublic(nextVis === 'public');
          setTimeout(() => pollHubState(), 250);
        } else if (!state.lobby.roomCode) {
          state.lobby.roomCode = roomCodeForSlotSafe(state.lobby.slotNumber || 1, nextVis === 'invite');
        }
        renderLobbyView();
        sendHubPresence(true);
      });
    });
    $('btnLeaveLobby').addEventListener('click', leaveLobby);
    $('btnCopyInvite').addEventListener('click', async () => {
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

    $('lobbyTeamsSelect').addEventListener('change', (ev) => {
      if (state.lobby.connected && !state.lobby.isLeader) return;
      state.lobby.teams = ev.target.value;
      pushLobbyPlan({ teams: state.lobby.teams });
    });
    $('lobbyModeSelect').addEventListener('change', (ev) => {
      if (state.lobby.connected && !state.lobby.isLeader) return;
      state.lobby.gameMode = ev.target.value;
      $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
      pushLobbyPlan({ gameMode: state.lobby.gameMode });
    });
    const lightingSel = $('lobbyLightingSelect');
    if (lightingSel) {
      lightingSel.addEventListener('change', (ev) => {
        state.lobby.lighting = ev.target.value || 'day';
        updateLaunchSummary();
      });
    }
    $('lobbyCountdownSelect').addEventListener('change', (ev) => { state.lobby.countdown = Number(ev.target.value); });

    $('btnStartGame').addEventListener('click', launchFromLobby);
    const readyBtn = $('btnLobbyReady');
    if (readyBtn) {
      readyBtn.addEventListener('click', () => {
        if (!state.lobbyClient || !state.lobbyClient.canAct()) return;
        const ok = state.lobbyClient.setReady(!state.lobby.ready);
        if (!ok) showToast('Wait a moment before toggling Ready again.', true);
      });
    }

    $('roomChatForm').addEventListener('submit', (ev) => {
      ev.preventDefault();
      const raw = $('roomChatInput').value.trim();
      if (!raw) return;
      $('roomChatInput').value = '';
      if (state.lobbyClient && state.lobbyClient.canAct()) {
        const asciiText = raw.replace(/[^\x20-\x7e]/g, ' ').trim().slice(0, 100);
        if (!asciiText) return;
        const ok = state.lobbyClient.say(asciiText);
        if (!ok) showToast('Message throttled — please wait a second.', true);
        return;
      }
      appendRoomChatLine(getActivePlayerName(), raw, 'gold');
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
    $('btnDiscordLogin').addEventListener('click', handleDiscordLogin);
    $('btnDiscordLogout').addEventListener('click', handleDiscordLogout);
    const adminBtn = $('btnAdminPanel');
    if (adminBtn) {
      adminBtn.addEventListener('click', () => {
        const base = platform.normalizeServerUrl(state.settings.serverUrl);
        if (state.platformInfo && state.platformInfo.devMode) {
          appendGlobalChatLine('System', 'Admin commands: /help, /pin TEXT, /unpin, /mute NAME MIN, /unmute NAME, /kick NAME, /ban NAME, /unban NAME, /mutes, /bans', 'sys');
          state.chatExpanded = true;
          updateChatDockVisibility();
          $('globalChatInput').focus();
          showToast('Admin commands listed in Global Chat.');
        } else {
          window.open(`${base}/admin`, '_blank', 'noopener,noreferrer');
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
        const savedCh = Number(localStorage.getItem('ants_chat_height'));
        if (chatDock && savedCh >= 120 && savedCh <= 440) chatDock.style.height = `${savedCh}px`;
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

      if (chHandle && chatDock) {
        chHandle.addEventListener('mousedown', (ev) => {
          ev.preventDefault();
          chHandle.classList.add('dragging');
          const startY = ev.clientY;
          const startH = chatDock.getBoundingClientRect().height;
          const onMove = (e) => {
            const nextH = Math.max(120, Math.min(440, Math.round(startH - (e.clientY - startY))));
            chatDock.style.height = `${nextH}px`;
          };
          const onUp = () => {
            chHandle.classList.remove('dragging');
            window.removeEventListener('mousemove', onMove);
            window.removeEventListener('mouseup', onUp);
            try { localStorage.setItem('ants_chat_height', String(Math.round(chatDock.getBoundingClientRect().height))); } catch (_err) {}
          };
          window.addEventListener('mousemove', onMove);
          window.addEventListener('mouseup', onUp);
        });
      }
    })();
    $('btnCheckUpdates').addEventListener('click', async () => {
      const res = await platform.checkForUpdates();
      if (res) applyUpdaterStatus(res);
    });
    $('btnUpdateReady').addEventListener('click', () => { platform.installUpdate(); });
    platform.onUpdaterStatus(applyUpdaterStatus);

    $('globalChatForm').addEventListener('submit', (ev) => {
      ev.preventDefault();
      const text = $('globalChatInput').value.trim();
      if (!text) return;
      $('globalChatInput').value = '';
      if (state.ws && state.ws.readyState === WebSocket.OPEN && state.wsAuthenticated) {
        try { state.ws.send(JSON.stringify({ t: 'say', text })); } catch (_err) { showToast('Could not send message.', true); }
      } else if (state.wsConnected && !state.wsAuthenticated) {
        appendGlobalChatLine('System', 'Sign in with Discord to send messages.', 'sys');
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

    platform.onGameStatus((payload) => {
      if (!payload || typeof payload !== 'object') return;
      if (payload.state === 'running') {
        state.gameRunning = true;
        $('launchStatusBadge').textContent = 'Game running...';
        sendHubPresence(true);
      } else if (payload.state === 'exited') {
        state.gameRunning = false;
        $('launchStatusBadge').textContent = 'Returns to hub on exit';
        if (state.activeView === 'lobby' && !state.lobbyClient) {
          state.lobby.roomCode = '';
          state.lobby.slotNumber = null;
          setActiveView('hub');
        }
        sendHubPresence(true);
        pollHubState();
        if (payload.code && payload.code !== 0) {
          showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
        } else {
          showToast('Returned to Ants & Uncles hub.');
        }
        if (state.activeView === 'history') historyCtrl.refresh();
        refreshMapCatalog();
      } else if (payload.state === 'error') {
        state.gameRunning = false;
        $('launchStatusBadge').textContent = 'Launch failed';
        sendHubPresence(true);
        showToast(payload.error || 'Game launch error.', true);
      }
      updateProfileHeader();
      updateLaunchSummary();
    });

    if (typeof platform.onDeeplinkJoin === 'function') {
      platform.onDeeplinkJoin((room) => {
        if (room) joinOnlineRoom(room);
      });
    }

    if (!platform.isElectron) {
      window.addEventListener('focus', () => probeLocalDesktopApp(false));
    }

    window.addEventListener('beforeunload', () => {
      if (state.lobbyClient && !state.lobby.starting) {
        disconnectLobbyClient('leave');
      }
    });
  }

  // ==================== BOOTSTRAP ====================
  async function init() {
    applyTheme(state.settings.theme);
    wireEvents();
    const [info, loadedSettings, maps] = await Promise.all([
      platform.getPlatformInfo().catch(() => state.platformInfo),
      platform.loadSettings().catch(() => platform.DEFAULT_SETTINGS),
      platform.listMaps().catch(() => []),
    ]);

    state.platformInfo = info || state.platformInfo;
    state.devUser = (state.platformInfo && state.platformInfo.devUser) || '';
    state.settings = { ...platform.DEFAULT_SETTINGS, ...(loadedSettings || {}) };
    state.settings.theme = applyTheme(state.settings.theme);
    state.lobby.countdown = Number.isInteger(state.settings.startCardSeconds) ? state.settings.startCardSeconds : 10;
    state.maps = Array.isArray(maps) ? maps : [];
    state.lastMapsRefreshAt = Date.now();
    syncMapPickerCatalog();

    updateDevBadge();
    applyLobbyViewMode(state.settings.lobbyViewMode || 'tiles', false);
    updateProfileHeader();
    renderGlobalChat();
    renderHubView();
    renderSidebarPlayers();
    initSidebarAntShowcase();
    runStartupSplash();

    if (!platform.isElectron) {
      renderWebDesktopAppCta();
      probeLocalDesktopApp(true);
    }

    pollHubState();
    state.pollTimer = setInterval(pollHubState, POLL_INTERVAL_MS);
    connectGlobalChat();

    if (!platform.isElectron && window.location && window.location.search) {
      try {
        const params = new URLSearchParams(window.location.search);
        const roomParam = (params.get('room') || '').trim();
        if (roomParam) {
          joinOnlineRoom(roomParam);
        }
      } catch (_err) {}
    }
  }

  init();
})();
