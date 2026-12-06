(function () {
  'use strict';

  const platform = window.AntsPlatform;
  const POLL_INTERVAL_MS = 5000;
  const POOL_BATCH_SIZE = 50;
  const MAX_CHAT_LINES = 100;

  const SEAT_META = [
    { index: 0, name: 'Green Colony', cls: 'green', swatch: 'g' },
    { index: 1, name: 'Red Colony', cls: 'red', swatch: 'r' },
    { index: 2, name: 'Blue Colony', cls: 'blue', swatch: 'b' },
    { index: 3, name: 'Black Colony', cls: 'black', swatch: 'k' },
  ];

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
    mapCategory: 'official',
    hub: {
      online: false,
      serverUrl: platform.DEFAULT_SETTINGS.serverUrl,
      devMode: false,
      lobbies: [],
      live: [],
      stats: null,
      pool: platform.computeLobbyPool(0, POOL_BATCH_SIZE),
      error: '',
    },
    lobby: {
      visibility: 'public',
      roomCode: '',
      slotNumber: null,
      teams: 'ffa',
      gameMode: 'highest-score',
      countdown: 10,
      selectedMapName: 'TREASURE.LVL',
      seats: [{ role: 'you' }, { role: 'bot-medium' }, { role: 'empty' }, { role: 'empty' }],
      chatLines: [],
    },
    ws: null,
    wsConnected: false,
    wsAuthenticated: false,
    wsReconnectTimer: null,
    wsBackoffMs: 1500,
    wsPingTimer: null,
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

  function toImageSrc(previewPath, mapName) {
    if (previewPath) {
      if (previewPath.startsWith('http') || previewPath.startsWith('file://') || previewPath.startsWith('../') || previewPath.startsWith('/')) return previewPath;
      const normalized = previewPath.replace(/\\/g, '/');
      return normalized.startsWith('/') ? `file://${normalized}` : `file:///${normalized}`;
    }
    return OFFICIAL_PREVIEW_FALLBACK[String(mapName || '').toLowerCase()] || '';
  }

  function formatMapLabel(mapFile) {
    const found = state.maps.find((m) => m.name.toLowerCase() === String(mapFile || '').toLowerCase());
    if (found) return found.displayName;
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
  });

  function applyTheme(themeId) {
    const themesApi = window.AntsThemes;
    const normalized = themesApi && typeof themesApi.normalizeThemeId === 'function'
      ? themesApi.normalizeThemeId(themeId)
      : (typeof themeId === 'string' && themeId.trim() ? themeId.trim() : 'colony-obsidian');
    document.documentElement.dataset.theme = normalized;
    return normalized;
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
    state.activeView = view;
    $('viewHub').classList.toggle('hidden', view !== 'hub');
    $('viewLobby').classList.toggle('hidden', view !== 'lobby');
    $('viewHistory').classList.toggle('hidden', view !== 'history');
    $('tabLobbies').classList.toggle('active', view === 'hub');
    $('tabHistory').classList.toggle('active', view === 'history');
    $('btnPlay').classList.toggle('active-gold', view === 'lobby');

    if (view === 'lobby') {
      renderLobbyView();
      setActiveChatTab('room');
    } else {
      setActiveChatTab('global');
    }
    if (view === 'history') historyCtrl.refresh();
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
      const pool = result.pool || platform.computeLobbyPool(lobbies.length + live.length, POOL_BATCH_SIZE);
      state.hub = {
        online: Boolean(result.online),
        serverUrl: result.serverUrl || state.settings.serverUrl,
        devMode: Boolean(result.devMode),
        lobbies,
        live,
        stats: result.stats || null,
        pool,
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
    $('sidebarConnLabel').textContent = connected ? 'Connected' : 'Offline';
    $('sidebarConnLabel').style.color = connected ? '#7cd8a3' : '#94a3b8';
  }

  function renderHubView() {
    const { lobbies, live, pool } = state.hub;
    $('countOpenPill').textContent = String(lobbies.length);
    $('countEmptyPill').textContent = String(pool.emptySlots);
    $('countLivePill').textContent = String(live.length);

    const f = state.hubFilter;
    const showOpen = (f === 'all' && lobbies.length > 0) || f === 'open';
    const showEmpty = f === 'all' || f === 'empty';
    const showLive = (f === 'all' && live.length > 0) || f === 'live';
    $('openGamesSection').classList.toggle('hidden', !showOpen);
    $('emptyRoomsSection').classList.toggle('hidden', !showEmpty);
    $('liveGamesSection').classList.toggle('hidden', !showLive);

    renderOpenGames(lobbies);
    renderEmptyRoomsPool(pool);
    renderLiveGames(live);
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
      const card = el('div', isPrivate ? 'lobby-card locked-card' : 'lobby-card open-card');
      card.appendChild(buildMapThumb(room.map));

      const body = el('div', 'card-body');
      const primary = el('div', 'card-primary');
      const top = el('div', 'card-top');
      top.appendChild(el('span', 'card-map', formatMapLabel(room.map)));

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
        joinBtn.addEventListener('click', () => joinOnlineRoom(room.code));
        right.appendChild(joinBtn);
      }
      body.appendChild(right);
      card.appendChild(body);
      container.appendChild(card);
    }
  }

  function renderEmptyRoomsPool(pool) {
    const container = $('emptyRoomsGrid');
    clearNode(container);

    const { emptySlots, takenCount } = pool;
    for (let i = 0; i < emptySlots; i++) {
      const slotNumber = takenCount + i + 1;
      const slot = el('div', 'empty-slot');
      slot.tabIndex = 0;
      slot.setAttribute('role', 'button');
      slot.setAttribute('aria-label', `Host in Lobby ${slotNumber}`);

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
      const card = el('div', 'lobby-card live-card');
      card.appendChild(buildMapThumb(match.map));

      const body = el('div', 'card-body');
      const primary = el('div', 'card-primary');
      const top = el('div', 'card-top');
      top.appendChild(el('span', 'card-map', formatMapLabel(match.map)));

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

  // ==================== UNIFIED GAME LOBBY ====================
  function openUnifiedLobby(opts) {
    const options = opts || {};
    state.lobby.visibility = options.visibility === 'invite' ? 'invite' : (options.visibility === 'public' ? 'public' : (state.lobby.visibility === 'invite' ? 'invite' : 'public'));
    state.lobby.slotNumber = options.slotNumber || null;
    if (!state.lobby.roomCode) state.lobby.roomCode = generateRoomCode();
    if (state.lobby.chatLines.length === 0) {
      appendRoomChatLine('System', 'Lobby ready. Pick your seats, rules, and map, then click START GAME.', 'sys');
    }
    setActiveView('lobby');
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
    const playerName = getActivePlayerName();
    const vis = state.lobby.visibility;
    const slotSuffix = state.lobby.slotNumber ? ` (Room #${state.lobby.slotNumber})` : '';
    $('lobbyTitle').textContent = `${playerName}'s Game Lobby${slotSuffix}`;

    const visBadge = $('lobbyVisBadge');
    if (vis === 'public') {
      visBadge.className = 'badge open';
      visBadge.textContent = 'Public Game';
      $('lobbySubtitle').textContent = 'Listed in Open & Waiting Rooms so players can join, or fill seats with bots.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Public`;
    } else {
      visBadge.className = 'badge locked';
      visBadge.textContent = 'Private Game';
      $('lobbySubtitle').textContent = 'Share the room code or invite link so friends can join, or fill seats with bots.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Private`;
    }

    $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => btn.classList.toggle('active', btn.dataset.vis === vis));
    $('lobbyTeamsSelect').value = state.lobby.teams;
    $('lobbyModeSelect').value = state.lobby.gameMode;
    $('lobbyCountdownSelect').value = String(state.lobby.countdown);

    renderSeatCards();
    renderMapPicker();
    renderRoomChat();
    updateLaunchSummary();
  }

  function renderSeatCards() {
    const grid = $('seatGrid');
    clearNode(grid);
    const playerName = getActivePlayerName();
    let humanCount = 0;
    let botCount = 0;

    const badgeMap = {
      you: ['badge open', 'You'],
      open: ['badge open', 'Open'],
      'bot-easy': ['badge mode', 'Bot \u00b7 Easy'],
      'bot-medium': ['badge mode', 'Bot \u00b7 Med'],
      'bot-hard': ['badge mode', 'Bot \u00b7 Hard'],
      empty: ['badge locked', 'Empty'],
    };

    SEAT_META.forEach((meta, idx) => {
      const seat = state.lobby.seats[idx];
      if (seat.role === 'you') humanCount++;
      else if (seat.role.startsWith('bot-')) botCount++;

      const card = el('div', `seat-card ${meta.cls}${seat.role === 'empty' || seat.role === 'open' ? ' is-empty' : ''}`);
      const head = el('div', 'seat-head');
      const colorWrap = el('div', 'seat-color');
      colorWrap.appendChild(el('span', `swatch ${meta.swatch}`));
      colorWrap.appendChild(document.createTextNode(meta.name));
      head.appendChild(colorWrap);

      const [bCls, bLbl] = badgeMap[seat.role] || badgeMap.empty;
      head.appendChild(el('span', bCls, bLbl));
      card.appendChild(head);

      const sel = el('select', 'ui-select');
      sel.setAttribute('aria-label', `${meta.name} occupant`);
      const options = [
        { value: 'you', label: `${playerName} (You)` },
        { value: 'open', label: 'Open Seat (Online Player)' },
        { value: 'bot-easy', label: 'Bot (Easy)' },
        { value: 'bot-medium', label: 'Bot (Medium)' },
        { value: 'bot-hard', label: 'Bot (Hard)' },
        { value: 'empty', label: 'Empty' },
      ];
      for (const opt of options) {
        if (opt.hidden) continue;
        const o = el('option', '', opt.label);
        o.value = opt.value;
        if (seat.role === opt.value) o.selected = true;
        sel.appendChild(o);
      }

      sel.addEventListener('change', () => {
        const nextVal = sel.value;
        if (nextVal === 'you') {
          state.lobby.seats.forEach((s, otherIdx) => { if (otherIdx !== idx && s.role === 'you') s.role = 'empty'; });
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

    $('seatSummaryNote').textContent = `${humanCount} Human \u00b7 ${botCount} Bot${botCount === 1 ? '' : 's'}`;
  }

  function renderMapPicker() {
    const grid = $('mapGrid');
    clearNode(grid);
    const filtered = state.maps.filter((m) => m.category === state.mapCategory);
    const list = filtered.length ? filtered : state.maps;

    if (!list.length) {
      grid.appendChild(el('div', 'empty-state-box', 'No maps found.'));
      return;
    }
    if (!state.maps.some((m) => m.name.toLowerCase() === state.lobby.selectedMapName.toLowerCase())) {
      state.lobby.selectedMapName = list[0].name;
    }

    for (const map of list) {
      const isSelected = map.name.toLowerCase() === state.lobby.selectedMapName.toLowerCase();
      const tile = el('button', isSelected ? 'map-tile selected' : 'map-tile');
      tile.type = 'button';

      const src = toImageSrc(map.previewPath, map.name);
      if (src) {
        const img = el('img');
        img.src = src;
        img.alt = map.displayName;
        img.onerror = () => {
          const ph = el('div', 'map-tile-placeholder', map.displayName.slice(0, 2).toUpperCase());
          if (img.parentNode) img.parentNode.replaceChild(ph, img);
        };
        tile.appendChild(img);
      } else {
        tile.appendChild(el('div', 'map-tile-placeholder', map.displayName.slice(0, 2).toUpperCase()));
      }

      const nameRow = el('div', 'map-tile-name');
      nameRow.appendChild(el('span', '', map.displayName));
      if (isSelected) {
        const star = el('span', '', '\u2605');
        star.style.color = 'var(--gold)';
        nameRow.appendChild(star);
      }
      tile.appendChild(nameRow);
      tile.appendChild(el('div', 'map-tile-sub', map.category === 'official' ? 'Official Map' : 'Community Map'));
      tile.addEventListener('click', () => {
        state.lobby.selectedMapName = map.name;
        renderMapPicker();
        updateLaunchSummary();
      });
      grid.appendChild(tile);
    }
  }

  function updateLaunchSummary() {
    const mapObj = state.maps.find((m) => m.name.toLowerCase() === state.lobby.selectedMapName.toLowerCase());
    const mapLabel = mapObj ? mapObj.displayName : formatMapLabel(state.lobby.selectedMapName);
    const dispLabel = state.settings.displayMode === 'windowed' ? `Windowed ${state.settings.resolution}` : 'Fullscreen';
    $('launchSummaryText').textContent = `${mapLabel} \u00b7 ${dispLabel}`;
    $('btnStartGame').disabled = state.gameRunning;
  }

  // ==================== GAME LAUNCH ACTIONS ====================
  async function launchFromLobby() {
    const mapObj = state.maps.find((m) => m.name.toLowerCase() === state.lobby.selectedMapName.toLowerCase());
    const mapArg = mapObj ? mapObj.path || mapObj.name : state.lobby.selectedMapName;

    let playerSeat = 0;
    const bots = [];
    state.lobby.seats.forEach((seat, idx) => {
      if (seat.role === 'you') playerSeat = idx;
      else if (seat.role.startsWith('bot-')) bots.push({ seat: idx, level: seat.role.slice(4) });
    });

    const opts = { ...buildCommonDisplayLaunchOpts() };
    const hasOpenSeats = state.lobby.seats.some((s) => s.role === 'open');
    const serverOffline = !state.hub.online && !state.wsConnected;
    if (serverOffline && !hasOpenSeats) {
      opts.map = mapArg;
      opts.player = playerSeat;
      opts.startCardSeconds = Number(state.lobby.countdown);
      opts.teams = state.lobby.teams === '2v2' ? '0+1' : 'ffa';
      opts.gameMode = state.lobby.gameMode;
      if (bots.length === 0) opts.alone = true;
      else opts.bots = bots;
    } else {
      const activeSeats = state.lobby.seats.filter((s) => s.role !== 'empty').length;
      const humanSeats = state.lobby.seats.filter((s) => s.role === 'you' || s.role === 'open').length;
      opts.joinUrl = platform.normalizeServerUrl(state.settings.serverUrl);
      opts.room = state.lobby.roomCode || generateRoomCode();
      opts.seat = playerSeat;
      opts.roomMap = mapObj ? mapObj.name : state.lobby.selectedMapName;
      opts.roomSeats = Math.max(2, Math.min(4, activeSeats));
      opts.roomTeams = state.lobby.teams === '2v2' ? '0+1' : 'ffa';
      opts.roomLeaderStart = true;
      opts.startWhen = Math.max(1, Math.min(4, humanSeats));
      if (bots.length > 0) opts.bots = bots;
    }

    appendRoomChatLine('System', `Launching ${formatMapLabel(state.lobby.selectedMapName)}...`, 'sys');
    const res = await platform.launchGame(opts);
    if (!res || !res.ok) showToast((res && res.error) || 'Failed to launch game.', true);
    else showToast('Match launched!');
  }

  async function joinOnlineRoom(code) {
    const clean = String(code || '').trim().toLowerCase().replace(/\s+/g, '-');
    if (!clean) { showToast('Enter a room code to join.', true); return; }
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      joinUrl: platform.normalizeServerUrl(state.settings.serverUrl),
      room: clean,
    });
    if (!res || !res.ok) showToast((res && res.error) || `Could not join room ${clean}.`, true);
    else showToast(`Joining room ${clean}...`);
  }

  async function spectateLiveMatch(match) {
    if (!match || !match.id) return;
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      liveId: match.id,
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

  function connectGlobalChat() {
    disconnectGlobalChat();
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
      state.wsPingTimer = setInterval(() => {
        if (state.ws && state.ws.readyState === WebSocket.OPEN) {
          try { state.ws.send(JSON.stringify({ t: 'ping' })); } catch (_err) {}
        }
      }, 25000);
    };

    ws.onmessage = (ev) => {
      if (typeof ev.data !== 'string' || ev.data.length > 240000) return;
      let msg;
      try { msg = JSON.parse(ev.data); } catch (_err) { return; }
      if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') return;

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
        if (isAdminRole(p.role)) { admins.push(p); continue; }
        if (isModRole(p.role)) { mods.push(p); continue; }
        const st = String(p.state || p.status || p.at || 'look').toLowerCase();
        if (st.includes('play') || st.includes('game')) playing.push(p);
        else if (st.includes('wait') || st.includes('room') || st.includes('lobby')) waiting.push(p);
        else looking.push(p);
      }
    } else {
      for (const match of state.hub.live) {
        const mapLabel = formatMapLabel(match.map);
        for (const raw of Array.isArray(match.players) ? match.players : []) {
          const m = /^(Green|Red|Blue|Black)(?: \((.*)\))?$/.exec(String(raw));
          const name = m ? m[2] || m[1] : String(raw);
          if (!/\(bot/i.test(name)) playing.push({ name, detail: `Playing \u00b7 ${mapLabel}` });
        }
      }
      for (const room of state.hub.lobbies) {
        waiting.push({
          name: room.host || 'Host',
          detail: room.private ? 'Private room' : `${formatMapLabel(room.map)} \u00b7 ${room.people || 1}/${room.size || 4}`,
          code: room.private ? '' : room.code,
        });
      }
    }

    const renderGroup = (title, items, dotCls, statusCls) => {
      if (!items.length) return;
      const group = el('div');
      const head = el('div', 'p-group-label');
      head.appendChild(el('span', '', title));
      head.appendChild(el('span', '', String(items.length)));
      group.appendChild(head);

      const baseUrl = platform.normalizeServerUrl(state.settings.serverUrl);
      for (const item of items.slice(0, 20)) {
        const row = el('div', 'p-row');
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
        av.appendChild(el('span', `p-dot ${dotCls}`));
        row.appendChild(av);

        const info = el('div', 'p-info');
        const nameEl = el('div', 'p-name');
        nameEl.appendChild(document.createTextNode(item.name || 'Player'));
        appendRoleBadge(nameEl, item.role);
        info.appendChild(nameEl);
        info.appendChild(el('div', `p-status ${statusCls}`.trim(), item.detail || item.map || (dotCls === 'look' ? 'Looking for a game' : title)));
        row.appendChild(info);

        if (item.code) {
          const joinBtn = el('button', 'p-join', 'Join');
          joinBtn.type = 'button';
          joinBtn.addEventListener('click', () => joinOnlineRoom(item.code));
          row.appendChild(joinBtn);
        }
        group.appendChild(row);
      }
      list.appendChild(group);
    };

    renderGroup('Administrators', admins, 'play', 'play');
    renderGroup('Moderators', mods, 'wait', 'wait');
    renderGroup('Playing', playing, 'play', 'play');
    renderGroup('Waiting', waiting, 'wait', 'wait');
    if (state.sidebarFilter !== 'active') renderGroup('Looking', looking, 'look', '');

    if (!list.firstChild) {
      const empty = el('div', 'p-status', state.hub.online || state.wsConnected ? 'No players listed right now.' : 'Offline — Bot matches available.');
      empty.style.padding = '12px 4px';
      list.appendChild(empty);
    }
  }

  // ==================== EVENT WIRING ====================
  function wireEvents() {
    $('brandHome').addEventListener('click', () => setActiveView('hub'));
    $('btnPlay').addEventListener('click', () => modalsCtrl.openHostPrompt(null));
    $('tabLobbies').addEventListener('click', () => setActiveView('hub'));
    $('tabHistory').addEventListener('click', () => setActiveView('history'));
    $('profilePill').addEventListener('click', () => modalsCtrl.openSettingsModal('appearance'));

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
        const firstOpen = state.hub.lobbies.find((r) => !r.private && r.code);
        if (firstOpen) joinOnlineRoom(firstOpen.code);
        else showToast('No open rooms to quick-join. Enter a room code or host a game!', true);
      }
    });
    $('joinCodeInput').addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); $('btnQuickJoin').click(); } });
    $('btnQuickHost').addEventListener('click', () => modalsCtrl.openHostPrompt(null));

    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.addEventListener('click', () => {
        state.lobby.visibility = btn.dataset.vis === 'invite' ? 'invite' : 'public';
        if (!state.lobby.roomCode) state.lobby.roomCode = generateRoomCode();
        renderLobbyView();
      });
    });
    $('btnLeaveLobby').addEventListener('click', () => setActiveView('hub'));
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

    $('lobbyTeamsSelect').addEventListener('change', (ev) => { state.lobby.teams = ev.target.value; });
    $('lobbyModeSelect').addEventListener('change', (ev) => {
      state.lobby.gameMode = ev.target.value;
      $('lobbyModeBadge').textContent = state.lobby.gameMode === '187' ? '187' : 'Highest Score';
    });
    $('lobbyCountdownSelect').addEventListener('change', (ev) => { state.lobby.countdown = Number(ev.target.value); });

    $('mapCategoryTabs').querySelectorAll('button').forEach((btn) => {
      btn.addEventListener('click', () => {
        state.mapCategory = btn.dataset.cat || 'official';
        $('mapCategoryTabs').querySelectorAll('button').forEach((b) => b.classList.toggle('active', b === btn));
        renderMapPicker();
      });
    });
    $('btnStartGame').addEventListener('click', launchFromLobby);

    $('roomChatForm').addEventListener('submit', (ev) => {
      ev.preventDefault();
      const text = $('roomChatInput').value.trim();
      if (!text) return;
      $('roomChatInput').value = '';
      appendRoomChatLine(getActivePlayerName(), text, 'gold');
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
      } else if (payload.state === 'exited') {
        state.gameRunning = false;
        $('launchStatusBadge').textContent = 'Returns to hub on exit';
        if (payload.code && payload.code !== 0) {
          showToast(payload.error || `Game exited unexpectedly (code ${payload.code}).`, true);
        } else {
          showToast('Returned to Ants & Uncles hub.');
        }
        if (state.activeView === 'history') historyCtrl.refresh();
      } else if (payload.state === 'error') {
        state.gameRunning = false;
        $('launchStatusBadge').textContent = 'Launch failed';
        showToast(payload.error || 'Game launch error.', true);
      }
      updateProfileHeader();
      updateLaunchSummary();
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

    updateDevBadge();
    applyLobbyViewMode(state.settings.lobbyViewMode || 'tiles', false);
    updateProfileHeader();
    renderGlobalChat();
    renderHubView();
    renderSidebarPlayers();
    runStartupSplash();

    pollHubState();
    state.pollTimer = setInterval(pollHubState, POLL_INTERVAL_MS);
    connectGlobalChat();
  }

  init();
})();
