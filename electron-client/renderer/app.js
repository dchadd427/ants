(function () {
  'use strict';

  const platform = window.AntsPlatform;
  const POLL_INTERVAL_MS = 5000;
  const POOL_PAGE_SIZE = 12;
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
    poolPage: 0,
    sidebarFilter: 'all',
    chatExpanded: true,
    activeChatTab: 'global',
    chatUnread: 0,
    roomChatUnread: 0,
    chatScrollTop: { global: null, room: null },
    discordUser: null,
    updaterStatus: { status: 'idle', version: '' },
    settingsOpen: false,
    settingsTab: 'display',
    gameRunning: false,
    platformInfo: { os: 'web', displays: [], binaryPath: '', replaysDir: '' },
    settings: { ...platform.DEFAULT_SETTINGS },
    settingsDraft: { ...platform.DEFAULT_SETTINGS },
    maps: [],
    mapCategory: 'official',
    replays: [],
    hub: {
      online: false,
      serverUrl: platform.DEFAULT_SETTINGS.serverUrl,
      lobbies: [],
      live: [],
      stats: null,
      pool: platform.computeLobbyPool(0, POOL_BATCH_SIZE),
      error: '',
    },
    lobby: {
      visibility: 'solo',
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

  function formatBytes(bytes) {
    const n = Number(bytes) || 0;
    if (n < 1024) return `${n} B`;
    if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`;
    return `${(n / (1024 * 1024)).toFixed(2)} MB`;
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
      if (previewPath.startsWith('http') || previewPath.startsWith('file://') || previewPath.startsWith('../')) return previewPath;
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

  // ==================== STARTUP SPLASH (~1s) ====================
  function runStartupSplash() {
    const overlay = $('splashOverlay');
    $('splashServerLabel').textContent = formatHostFromUrl(state.settings.serverUrl);
    requestAnimationFrame(() => { $('splashBar').style.width = '100%'; });
    setTimeout(() => {
      overlay.classList.add('fade-out');
      setTimeout(() => overlay.classList.add('hidden'), 360);
    }, 1000);
  }

  // ==================== NAVIGATION & VIEWS ====================
  function setActiveView(view) {
    if (view === 'settings') { openSettingsModal(); return; }
    state.activeView = view;
    $('viewHub').classList.toggle('hidden', view !== 'hub');
    $('viewLobby').classList.toggle('hidden', view !== 'lobby');
    $('viewReplays').classList.toggle('hidden', view !== 'replays');
    $('tabLobbies').classList.toggle('active', view === 'hub');
    $('tabReplays').classList.toggle('active', view === 'replays');
    $('btnPlay').classList.toggle('active-gold', view === 'lobby');

    if (view === 'lobby') {
      renderLobbyView();
      setActiveChatTab('room');
    } else {
      setActiveChatTab('global');
    }
    if (view === 'replays') refreshReplays();
    updateChatDockVisibility();
    updateProfileHeader();
  }

  function updateProfileHeader() {
    const signedIn = Boolean(state.wsAuthenticated && state.discordUser && state.discordUser.name);
    const name = signedIn ? state.discordUser.name : (state.settings.playerName || 'Player');
    $('profileName').textContent = name;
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
    $('btnChatDiscordLogin').classList.toggle('hidden', signedIn);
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
      if (typeof state.chatScrollTop[nextTab] === 'number') {
        nextFeed.scrollTop = state.chatScrollTop[nextTab];
      } else {
        nextFeed.scrollTop = nextFeed.scrollHeight;
      }
    }
  }

  function updateChatDockVisibility() {
    const inLobby = state.activeView === 'lobby';
    if (!inLobby && state.activeChatTab === 'room') {
      state.activeChatTab = 'global';
    }
    const isRoom = state.activeChatTab === 'room' && inLobby;

    $('chatFull').classList.toggle('hidden', !state.chatExpanded);
    $('chatCompact').classList.toggle('hidden', state.chatExpanded);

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
    $('globalChatHint').classList.toggle('hidden', isRoom);

    const gBadge = $('badgeGlobalUnread');
    if (state.chatUnread > 0 && isRoom) {
      gBadge.textContent = String(state.chatUnread);
      gBadge.classList.remove('hidden');
    } else {
      gBadge.classList.add('hidden');
    }

    const rBadge = $('badgeRoomUnread');
    if (state.roomChatUnread > 0 && !isRoom && inLobby) {
      rBadge.textContent = String(state.roomChatUnread);
      rBadge.classList.remove('hidden');
    } else {
      rBadge.classList.add('hidden');
    }

    const totalUnread = state.chatUnread + (inLobby ? state.roomChatUnread : 0);
    const badge = $('chatUnreadBadge');
    if (totalUnread > 0 && !state.chatExpanded) {
      badge.textContent = `${totalUnread} Unread`;
      badge.classList.remove('hidden');
    } else {
      badge.classList.add('hidden');
    }
  }

  // ==================== HUB POLLING & RENDERING ====================
  async function pollHubState() {
    try {
      const result = await platform.fetchHubState({ serverUrl: state.settings.serverUrl });
      const lobbies = Array.isArray(result.lobbies) ? result.lobbies : [];
      const live = Array.isArray(result.live) ? result.live : [];
      const pool = result.pool || platform.computeLobbyPool(lobbies.length + live.length, POOL_BATCH_SIZE);
      state.hub = {
        online: Boolean(result.online),
        serverUrl: result.serverUrl || state.settings.serverUrl,
        lobbies,
        live,
        stats: result.stats || null,
        pool,
        error: result.error || '',
      };
      const maxPages = Math.max(1, Math.ceil(pool.emptySlots / POOL_PAGE_SIZE));
      if (state.poolPage >= maxPages) state.poolPage = maxPages - 1;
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

    const host = formatHostFromUrl(state.settings.serverUrl);
    $('openGamesNote').textContent = state.hub.online
      ? `Live via ${host}/lobbies \u00b7 updates every 5s`
      : `${host} unreachable \u00b7 Solo & local matches available`;
  }

  function renderHubView() {
    const { lobbies, live, pool } = state.hub;
    $('countOpenPill').textContent = String(lobbies.length);
    $('countLivePill').textContent = String(live.length);
    $('countEmptyPill').textContent = String(pool.emptySlots);

    const f = state.hubFilter;
    $('openGamesSection').classList.toggle('hidden', f !== 'all' && f !== 'open');
    $('liveGamesSection').classList.toggle('hidden', f !== 'all' && f !== 'live');
    $('emptyRoomsSection').classList.toggle('hidden', f !== 'all' && f !== 'empty');

    renderOpenGames(lobbies);
    renderLiveGames(live);
    renderEmptyRoomsPool(pool);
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
    const grid = $('openGamesGrid');
    clearNode(grid);

    if (!lobbies.length) {
      const box = el('div', 'empty-state-box');
      box.style.gridColumn = '1 / -1';
      box.appendChild(el('span', '', state.hub.online
        ? 'No public rooms waiting right now. Host a game in any empty slot below or click PLAY!'
        : 'Hub server is currently offline. Click PLAY or any empty slot below to start a Solo match with bots.'));
      const btn = el('button', 'btn-sm btn-emerald', '+ Host Now');
      btn.type = 'button';
      btn.addEventListener('click', () => openUnifiedLobby({ visibility: state.hub.online ? 'public' : 'solo' }));
      box.appendChild(btn);
      grid.appendChild(box);
      return;
    }

    const colors = ['g', 'r', 'b', 'k'];
    for (const room of lobbies) {
      const isPrivate = room && room.private === true;
      const card = el('div', isPrivate ? 'lobby-card locked-card' : 'lobby-card open-card');
      card.appendChild(buildMapThumb(room.map));

      const body = el('div', 'card-body');
      const top = el('div', 'card-top');
      top.appendChild(el('span', 'card-map', formatMapLabel(room.map)));

      const people = Number(room.people) || 0;
      const bots = Number(room.bots) || 0;
      const size = Number(room.size) || 4;
      const filled = Math.min(size, people + bots);

      if (isPrivate) top.appendChild(el('span', 'badge locked', 'Invite Only'));
      else if (room.mode === '187') top.appendChild(el('span', 'badge mode', '187'));
      else top.appendChild(el('span', 'badge open', `${filled}/${size} Open`));
      body.appendChild(top);

      const meta = el('div', 'card-meta');
      const hostSpan = el('span');
      hostSpan.appendChild(document.createTextNode('Host: '));
      hostSpan.appendChild(el('b', '', room.host || 'Player'));
      meta.appendChild(hostSpan);
      meta.appendChild(document.createTextNode(' \u00b7 '));
      const modeLabel = room.mode === '187' ? 'Mode 187' : room.mode || 'Highest Score';
      meta.appendChild(el('span', '', room.fog ? `${modeLabel} \u00b7 Fog` : modeLabel));
      body.appendChild(meta);

      const bottom = el('div', 'card-bottom');
      const pips = el('div', 'seat-pips');
      for (let i = 0; i < size; i++) {
        const cls = i < people ? `pip ${colors[i % 4]}` : i < people + bots ? `pip ${colors[i % 4]} bot` : 'pip empty';
        pips.appendChild(el('span', cls));
      }
      bottom.appendChild(pips);

      if (isPrivate) {
        const note = el('span', '', 'Code required');
        note.style.cssText = 'font-size:10px;color:var(--text-muted);';
        bottom.appendChild(note);
      } else {
        const joinBtn = el('button', 'btn-sm btn-emerald', 'Join');
        joinBtn.type = 'button';
        joinBtn.style.cssText = 'height:24px;padding:0 10px;font-size:10px;';
        joinBtn.addEventListener('click', () => joinOnlineRoom(room.code));
        bottom.appendChild(joinBtn);
      }
      body.appendChild(bottom);
      card.appendChild(body);
      grid.appendChild(card);
    }
  }

  function renderLiveGames(liveList) {
    const grid = $('liveGamesGrid');
    clearNode(grid);

    if (!liveList.length) {
      const box = el('div', 'empty-state-box');
      box.style.gridColumn = '1 / -1';
      box.appendChild(el('span', '', state.hub.online
        ? 'No live matches in progress right now.'
        : 'Connect to the hub server to browse and spectate live matches.'));
      grid.appendChild(box);
      return;
    }

    const scoreCls = ['sc-g', 'sc-r', 'sc-b', 'sc-k'];
    for (const match of liveList) {
      const card = el('div', 'lobby-card live-card');
      card.appendChild(buildMapThumb(match.map));

      const body = el('div', 'card-body');
      const top = el('div', 'card-top');
      top.appendChild(el('span', 'card-map', formatMapLabel(match.map)));

      const liveBadge = el('span', 'badge live');
      liveBadge.appendChild(el('span', 'dot-red'));
      const secs = typeof match.seconds === 'number' ? match.seconds : typeof match.turns === 'number' ? match.turns / 20 : 0;
      liveBadge.appendChild(document.createTextNode(formatMatchClock(secs)));
      top.appendChild(liveBadge);
      body.appendChild(top);

      const players = Array.isArray(match.players) ? match.players : [];
      body.appendChild(el('div', 'card-meta', `${players.length || 2} Players \u00b7 ${match.mode === '187' ? 'Mode 187' : 'Highest Score'}`));

      const bottom = el('div', 'card-bottom');
      const scoresWrap = el('div', 'score-strip');
      if (Array.isArray(match.scores) && match.scores.length) {
        match.scores.slice(0, 4).forEach((sc, idx) => {
          const val = typeof sc === 'number' ? sc.toLocaleString() : '-';
          scoresWrap.appendChild(el('span', scoreCls[idx % 4], match.mode === '187' ? `${val} K` : val));
        });
      } else {
        scoresWrap.appendChild(el('span', '', 'Live match'));
      }
      bottom.appendChild(scoresWrap);

      const specBtn = el('button', 'btn-sm btn-spectate');
      specBtn.type = 'button';
      specBtn.style.cssText = 'height:26px;padding:0 10px;font-size:10px;';
      specBtn.appendChild(createEyeIconSvg());
      specBtn.appendChild(document.createTextNode('Spectate'));
      specBtn.addEventListener('click', () => spectateLiveMatch(match));
      bottom.appendChild(specBtn);

      body.appendChild(bottom);
      card.appendChild(body);
      grid.appendChild(card);
    }
  }

  function renderEmptyRoomsPool(pool) {
    const grid = $('emptyRoomsGrid');
    clearNode(grid);

    const { totalSlots, emptySlots, takenCount } = pool;
    $('emptySlotCounter').textContent = `${emptySlots} / ${totalSlots} open slots`;

    const totalPages = Math.max(1, Math.ceil(emptySlots / POOL_PAGE_SIZE));
    const page = Math.min(state.poolPage, totalPages - 1);
    state.poolPage = page;

    $('poolPageLabel').textContent = `Page ${page + 1} of ${totalPages}`;
    $('poolPrevBtn').disabled = page <= 0;
    $('poolNextBtn').disabled = page >= totalPages - 1;

    const startOffset = page * POOL_PAGE_SIZE;
    const endOffset = Math.min(emptySlots, startOffset + POOL_PAGE_SIZE);

    for (let i = startOffset; i < endOffset; i++) {
      const slotNumber = takenCount + i + 1;
      const slot = el('div', 'empty-slot');
      slot.tabIndex = 0;
      slot.setAttribute('role', 'button');
      slot.setAttribute('aria-label', `Host in Open Lobby ${slotNumber}`);

      const left = el('div', 'empty-slot-left');
      left.appendChild(el('div', 'plus-circle', '+'));
      const textWrap = el('div');
      textWrap.style.minWidth = '0';
      textWrap.appendChild(el('div', 'empty-title', `Open Lobby #${slotNumber}`));
      textWrap.appendChild(el('div', 'empty-sub', 'Empty \u00b7 Public / Private / Solo'));
      left.appendChild(textWrap);
      slot.appendChild(left);

      const hostBadge = el('span', 'btn-sm btn-ghost', 'Host here');
      hostBadge.style.cssText = 'height:24px;padding:0 8px;font-size:10px;color:#7cd8a3;border-color:rgba(22,138,74,0.45);';
      slot.appendChild(hostBadge);

      const openHandler = () => openUnifiedLobby({ visibility: state.hub.online ? 'public' : 'solo', slotNumber });
      slot.addEventListener('click', openHandler);
      slot.addEventListener('keydown', (ev) => {
        if (ev.key === 'Enter' || ev.key === ' ') { ev.preventDefault(); openHandler(); }
      });
      grid.appendChild(slot);
    }
  }

  // ==================== UNIFIED GAME LOBBY ====================
  function openUnifiedLobby(opts) {
    const options = opts || {};
    state.lobby.visibility = options.visibility || state.lobby.visibility || 'solo';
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
    const playerName = state.settings.playerName || 'Player';
    const vis = state.lobby.visibility;
    const slotSuffix = state.lobby.slotNumber ? ` (Slot #${state.lobby.slotNumber})` : '';
    $('lobbyTitle').textContent = `${playerName}'s Game Lobby${slotSuffix}`;

    const visBadge = $('lobbyVisBadge');
    if (vis === 'solo') {
      visBadge.className = 'badge open';
      visBadge.textContent = 'Solo';
      $('lobbySubtitle').textContent = 'Play offline immediately against bots or explore solo.';
      $('roomCodePill').classList.add('hidden');
      $('roomChatSub').textContent = 'Offline match log in Solo mode';
    } else if (vis === 'public') {
      visBadge.className = 'badge open';
      visBadge.textContent = 'Public Online';
      $('lobbySubtitle').textContent = 'Listed in Open Games so online players can join, or fill seats with bots.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Public Online`;
    } else {
      visBadge.className = 'badge locked';
      visBadge.textContent = 'Invite Only';
      $('lobbySubtitle').textContent = 'Share the room code or invite link so friends can join.';
      $('roomCodePill').classList.remove('hidden');
      $('roomCodeText').textContent = `CODE: ${state.lobby.roomCode}`;
      $('roomChatSub').textContent = `Room ${state.lobby.roomCode} \u00b7 Invite Only`;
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
    const playerName = state.settings.playerName || 'Player';
    const isSolo = state.lobby.visibility === 'solo';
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
      if (isSolo && seat.role === 'open') seat.role = 'empty';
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
        { value: 'open', label: 'Open Seat (Online Player)', hidden: isSolo },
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
    const viewLabel = state.settings.viewMode === '2d' ? 'Classic 2D' : '3D';
    $('launchSummaryText').textContent = `${mapLabel} \u00b7 ${dispLabel} \u00b7 ${viewLabel}`;
    $('btnStartGame').disabled = state.gameRunning;
  }

  // ==================== GAME LAUNCH ACTIONS ====================
  function buildCommonDisplayLaunchOpts() {
    return {
      name: state.settings.playerName || 'Player',
      fullscreen: state.settings.displayMode !== 'windowed',
      windowed: state.settings.displayMode === 'windowed',
      windowSize: state.settings.resolution,
      display: Number(state.settings.displayIndex) || 0,
      view: state.settings.viewMode === '2d' ? '2d' : '3d',
      hudArt: state.settings.hudArt === 'classic' ? 'classic' : 'new',
      showFps: Boolean(state.settings.showFps),
      showPing: Boolean(state.settings.showPing),
      autoMinimize: state.settings.autoMinimizeOnLaunch !== false,
    };
  }

  async function launchFromLobby() {
    const mapObj = state.maps.find((m) => m.name.toLowerCase() === state.lobby.selectedMapName.toLowerCase());
    const mapArg = mapObj ? mapObj.path || mapObj.name : state.lobby.selectedMapName;

    let playerSeat = 0;
    const bots = [];
    state.lobby.seats.forEach((seat, idx) => {
      if (seat.role === 'you') playerSeat = idx;
      else if (seat.role.startsWith('bot-')) bots.push({ seat: idx, level: seat.role.slice(4) });
    });

    const opts = { ...buildCommonDisplayLaunchOpts(), map: mapArg, player: playerSeat, startCardSeconds: Number(state.lobby.countdown) };
    if (state.lobby.visibility === 'solo') {
      opts.teams = state.lobby.teams === '2v2' ? '0+1' : 'ffa';
      opts.gameMode = state.lobby.gameMode;
      if (bots.length === 0) opts.alone = true;
      else opts.bots = bots;
    } else {
      opts.server = platform.normalizeServerUrl(state.settings.serverUrl);
      opts.room = state.lobby.roomCode || generateRoomCode();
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
      server: platform.normalizeServerUrl(state.settings.serverUrl),
      room: clean,
    });
    if (!res || !res.ok) showToast((res && res.error) || `Could not join room ${clean}.`, true);
    else showToast(`Joining room ${clean}...`);
  }

  async function spectateLiveMatch(match) {
    if (!match || !match.id) return;
    const watchUrl = `${platform.normalizeServerUrl(state.settings.serverUrl)}/play?live=${encodeURIComponent(match.id)}`;
    if (!platform.isElectron) {
      window.open(watchUrl, '_blank', 'noopener,noreferrer');
      showToast(`Opening live match ${formatMapLabel(match.map)}...`);
      return;
    }
    const res = await platform.launchGame({
      ...buildCommonDisplayLaunchOpts(),
      liveId: match.id,
      serverUrl: state.settings.serverUrl,
    });
    if (!res || !res.ok) {
      showToast((res && res.error) || `Live match stream unavailable for ${formatMapLabel(match.map)}.`, true);
    } else {
      showToast(`Spectating ${formatMapLabel(match.map)}...`);
    }
  }

  // ==================== REPLAYS VIEW ====================
  async function refreshReplays() {
    try { state.replays = (await platform.listReplays()) || []; } catch (_err) { state.replays = []; }
    renderReplaysView();
  }

  function renderReplaysView() {
    const list = $('replaysList');
    clearNode(list);
    if (state.platformInfo.replaysDir) $('replaysDirNote').textContent = state.platformInfo.replaysDir;

    if (!state.replays.length) {
      const box = el('div', 'empty-state-box');
      box.appendChild(el('span', '', platform.isElectron
        ? 'No saved .antsrep replay files found yet. Finish a match to record a replay.'
        : 'Local replay scanning is available in the Ants & Uncles desktop client.'));
      list.appendChild(box);
      return;
    }

    for (const rep of state.replays) {
      const row = el('div', 'replay-row');
      const meta = el('div', 'replay-meta');
      meta.appendChild(el('div', 'replay-title', rep.displayName || rep.name));
      const dateStr = rep.mtimeMs ? new Date(rep.mtimeMs).toLocaleString() : '';
      meta.appendChild(el('div', 'replay-sub', `${rep.name} \u00b7 ${formatBytes(rep.size)}${dateStr ? ` \u00b7 ${dateStr}` : ''}`));
      row.appendChild(meta);

      const watchBtn = el('button', 'btn-sm btn-emerald', 'Watch Replay');
      watchBtn.type = 'button';
      watchBtn.addEventListener('click', async () => {
        const res = await platform.launchGame({ ...buildCommonDisplayLaunchOpts(), replay: rep.path });
        if (!res || !res.ok) showToast((res && res.error) || 'Failed to launch replay.', true);
        else showToast(`Watching ${rep.displayName || rep.name}...`);
      });
      row.appendChild(watchBtn);
      list.appendChild(row);
    }
  }

  // ==================== GLOBAL CHAT & ONLINE PLAYERS ====================
  function buildHubWsUrl() {
    return platform.normalizeServerUrl(state.settings.serverUrl).replace(/^http:\/\//i, 'ws://').replace(/^https:\/\//i, 'wss://') + '/hub/ws';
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
      : [{ ts: formatTime(Date.now()), author: 'System', text: 'Welcome to Ants & Uncles Main Global Chat.', kind: 'sys' }];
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
    $('globalChatStatus').textContent = `Connecting to ${formatHostFromUrl(state.settings.serverUrl)}...`;
    let ws;
    try { ws = new WebSocket(buildHubWsUrl()); } catch (_err) {
      $('globalChatStatus').textContent = 'Chat offline';
      scheduleChatReconnect();
      return;
    }
    state.ws = ws;

    ws.onopen = () => {
      state.wsConnected = true;
      state.wsBackoffMs = 1500;
      $('globalChatStatus').textContent = `${formatHostFromUrl(state.settings.serverUrl)} \u00b7 connected`;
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
        } else {
          state.discordUser = null;
        }
        $('globalChatHint').textContent = state.wsAuthenticated ? `Signed in as ${msg.you.name}` : 'Guest read-only';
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
        updateProfileHeader();
        updateNavStats();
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
        const errText = msg.code === 'login' ? 'Guest mode is read-only. Sign in on beta.playants.org to send chat.' : `Chat notice: ${msg.code || 'not sent'}`;
        appendGlobalChatLine('System', errText, 'sys');
      }
    };

    ws.onclose = () => {
      state.wsConnected = false;
      state.wsAuthenticated = false;
      state.discordUser = null;
      $('globalChatStatus').textContent = 'Chat offline \u00b7 reconnecting...';
      updateProfileHeader();
      updateNavStats();
      scheduleChatReconnect();
    };
  }

  async function handleDiscordLogin() {
    const res = await platform.loginDiscord({ serverUrl: state.settings.serverUrl });
    if (res && res.ok) {
      showToast('Signed in with Discord! Reconnecting chat...');
      connectGlobalChat();
    } else if (res && !res.canceled && res.error) {
      showToast(res.error, true);
    }
  }

  async function handleDiscordLogout() {
    await platform.logoutDiscord({ serverUrl: state.settings.serverUrl });
    state.wsAuthenticated = false;
    state.discordUser = null;
    updateProfileHeader();
    showToast('Signed out of Discord.');
    connectGlobalChat();
  }

  function applyUpdaterStatus(payload) {
    if (!payload || typeof payload !== 'object') return;
    state.updaterStatus = payload;
    const statusLabel = $('updaterStatusLabel');
    const pill = $('btnUpdateReady');
    const st = payload.status || 'idle';
    if (st === 'checking') {
      if (statusLabel) statusLabel.textContent = 'Checking for updates...';
    } else if (st === 'available') {
      if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} found. Downloading...`;
    } else if (st === 'downloading') {
      if (statusLabel) statusLabel.textContent = `Downloading update (${payload.percent || 0}%)...`;
    } else if (st === 'downloaded') {
      if (statusLabel) statusLabel.textContent = `Update v${payload.version || ''} ready to install.`;
      if (pill) pill.classList.remove('hidden');
      showToast(`Update v${payload.version || ''} ready — click Update Ready to restart.`);
    } else if (st === 'not-available') {
      if (statusLabel) statusLabel.textContent = `You are up to date (v${payload.version || state.platformInfo.appVersion || '0.1.0'}).`;
    } else if (st === 'dev') {
      if (statusLabel) statusLabel.textContent = `Development build (v${payload.version || state.platformInfo.appVersion || '0.1.0'}) — auto-updates run in packaged releases.`;
    } else if (st === 'error') {
      if (statusLabel) statusLabel.textContent = payload.error || 'Could not check for updates.';
    }
  }

  function renderSidebarPlayers() {
    const list = $('playerList');
    clearNode(list);
    const playing = [];
    const waiting = [];
    const looking = [];

    if (state.onlinePlayers.length > 0) {
      for (const p of state.onlinePlayers) {
        if (!p || typeof p.name !== 'string') continue;
        const st = String(p.state || p.status || 'look').toLowerCase();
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
          detail: room.private ? 'Invite-only room' : `${formatMapLabel(room.map)} \u00b7 ${room.people || 1}/${room.size || 4}`,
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

      for (const item of items.slice(0, 20)) {
        const row = el('div', 'p-row');
        const av = el('div', 'p-av', (item.name || '?').charAt(0).toUpperCase());
        av.appendChild(el('span', `p-dot ${dotCls}`));
        row.appendChild(av);

        const info = el('div', 'p-info');
        const nameEl = el('div', 'p-name', item.name || 'Player');
        if (item.role === 'mod' || item.role === 'admin') nameEl.appendChild(el('span', 'tag', item.role.toUpperCase()));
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

    renderGroup('Playing', playing, 'play', 'play');
    renderGroup('Waiting', waiting, 'wait', 'wait');
    if (state.sidebarFilter !== 'active') renderGroup('Looking', looking, 'look', '');

    if (!list.firstChild) {
      const empty = el('div', 'p-status', state.hub.online || state.wsConnected ? 'No players listed right now.' : 'Offline — start a Solo match anytime.');
      empty.style.padding = '12px 4px';
      list.appendChild(empty);
    }
  }

  // ==================== SETTINGS MODAL ====================
  function openSettingsModal() {
    state.settingsOpen = true;
    state.settingsDraft = { ...state.settings };
    populateSettingsForm();
    $('settingsOverlay').classList.remove('hidden');
    $('tabSettings').classList.add('active');
    $('btnSettingsIcon').classList.add('active');
  }

  function closeSettingsModal() {
    state.settingsOpen = false;
    $('settingsOverlay').classList.add('hidden');
    $('tabSettings').classList.remove('active');
    $('btnSettingsIcon').classList.remove('active');
  }

  function setSettingsTab(tab) {
    const safeTab = tab === 'binary' ? 'display' : tab;
    state.settingsTab = safeTab;
    $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => btn.classList.toggle('active', btn.dataset.stab === safeTab));
    $('stabDisplay').classList.toggle('hidden', safeTab !== 'display');
    $('stabAccount').classList.toggle('hidden', safeTab !== 'account');
    $('stabCredits').classList.toggle('hidden', safeTab !== 'credits');
  }

  function setSwitchVisual(btn, on) {
    btn.classList.toggle('on', Boolean(on));
    btn.setAttribute('aria-checked', on ? 'true' : 'false');
  }

  function populateSettingsForm() {
    const d = state.settingsDraft;
    $('setDisplayModeGroup').querySelectorAll('.seg-btn').forEach((b) => b.classList.toggle('active', b.dataset.value === (d.displayMode || 'fullscreen')));
    $('setResolution').value = d.resolution || '1920x1080';

    const monSelect = $('setMonitor');
    clearNode(monSelect);
    const displays = state.platformInfo && Array.isArray(state.platformInfo.displays) && state.platformInfo.displays.length
      ? state.platformInfo.displays
      : [{ index: 0, label: 'Display 1', width: 1920, height: 1080, primary: true }];
    for (const disp of displays) {
      const opt = el('option', '', `${disp.label || `Display ${disp.index + 1}`} (${disp.width}\u00d7${disp.height}${disp.primary ? ' \u00b7 Primary' : ''})`);
      opt.value = String(disp.index);
      if (Number(d.displayIndex) === disp.index) opt.selected = true;
      monSelect.appendChild(opt);
    }

    $('setViewModeGroup').querySelectorAll('.seg-btn').forEach((b) => b.classList.toggle('active', b.dataset.value === (d.viewMode || '3d')));
    $('setHudArtGroup').querySelectorAll('.seg-btn').forEach((b) => b.classList.toggle('active', b.dataset.value === (d.hudArt || 'new')));
    setSwitchVisual($('toggleShowFps'), Boolean(d.showFps));
    setSwitchVisual($('toggleShowPing'), Boolean(d.showPing));
    setSwitchVisual($('toggleAutoMinimize'), d.autoMinimizeOnLaunch !== false);

    $('setPlayerName').value = d.playerName || '';
    $('setServerUrl').value = d.serverUrl || platform.DEFAULT_SETTINGS.serverUrl;
    $('settingsAppVersion').textContent = `v${(state.platformInfo && state.platformInfo.appVersion) || '0.1.0'}`;
  }

  async function saveSettingsModal() {
    const prevServer = state.settings.serverUrl;
    const patch = {
      ...state.settingsDraft,
      resolution: $('setResolution').value,
      displayIndex: Number($('setMonitor').value) || 0,
      playerName: $('setPlayerName').value.trim() || 'Player',
      serverUrl: platform.normalizeServerUrl($('setServerUrl').value),
    };
    const saved = await platform.saveSettings(patch);
    state.settings = { ...platform.DEFAULT_SETTINGS, ...(saved || patch) };
    state.platformInfo = (await platform.getPlatformInfo()) || state.platformInfo;

    closeSettingsModal();
    updateProfileHeader();
    updateLaunchSummary();
    if (state.activeView === 'lobby') renderLobbyView();
    if (prevServer !== state.settings.serverUrl) { pollHubState(); connectGlobalChat(); }
    showToast('Settings saved.');
  }

  // ==================== EVENT WIRING ====================
  function wireEvents() {
    $('brandHome').addEventListener('click', () => setActiveView('hub'));
    $('btnPlay').addEventListener('click', () => openUnifiedLobby({ visibility: 'solo' }));
    $('tabLobbies').addEventListener('click', () => setActiveView('hub'));
    $('tabReplays').addEventListener('click', () => setActiveView('replays'));
    $('tabSettings').addEventListener('click', openSettingsModal);
    $('btnSettingsIcon').addEventListener('click', openSettingsModal);
    $('profilePill').addEventListener('click', () => { openSettingsModal(); setSettingsTab('account'); });

    $('hubFilterPills').querySelectorAll('.pill').forEach((pill) => {
      pill.addEventListener('click', () => {
        state.hubFilter = pill.dataset.filter || 'all';
        $('hubFilterPills').querySelectorAll('.pill').forEach((p) => p.classList.toggle('active', p === pill));
        renderHubView();
      });
    });

    $('btnQuickJoin').addEventListener('click', () => {
      const code = $('joinCodeInput').value.trim();
      if (code) joinOnlineRoom(code);
      else {
        const firstOpen = state.hub.lobbies.find((r) => !r.private && r.code);
        if (firstOpen) joinOnlineRoom(firstOpen.code);
        else showToast('No open public rooms to quick-join. Enter a room code or host a game!', true);
      }
    });
    $('joinCodeInput').addEventListener('keydown', (ev) => { if (ev.key === 'Enter') { ev.preventDefault(); $('btnQuickJoin').click(); } });
    $('btnQuickHost').addEventListener('click', () => openUnifiedLobby({ visibility: state.hub.online ? 'public' : 'solo' }));

    $('poolPrevBtn').addEventListener('click', () => { if (state.poolPage > 0) { state.poolPage--; renderEmptyRoomsPool(state.hub.pool); } });
    $('poolNextBtn').addEventListener('click', () => {
      const totalPages = Math.max(1, Math.ceil(state.hub.pool.emptySlots / POOL_PAGE_SIZE));
      if (state.poolPage < totalPages - 1) { state.poolPage++; renderEmptyRoomsPool(state.hub.pool); }
    });

    $('lobbyVisToggle').querySelectorAll('.vis-opt').forEach((btn) => {
      btn.addEventListener('click', () => {
        state.lobby.visibility = btn.dataset.vis || 'solo';
        if (state.lobby.visibility !== 'solo' && !state.lobby.roomCode) state.lobby.roomCode = generateRoomCode();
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
      appendRoomChatLine(state.settings.playerName || 'Player', text, 'gold');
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
    $('btnChatDiscordLogin').addEventListener('click', handleDiscordLogin);
    $('btnDiscordLogout').addEventListener('click', handleDiscordLogout);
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
        appendGlobalChatLine('System', 'Global chat is read-only for guests. Sign in on beta.playants.org to send messages.', 'sys');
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

    $('btnRefreshReplays').addEventListener('click', refreshReplays);

    $('btnCloseSettings').addEventListener('click', closeSettingsModal);
    $('btnCancelSettings').addEventListener('click', closeSettingsModal);
    $('btnSaveSettings').addEventListener('click', saveSettingsModal);
    $('btnResetSettings').addEventListener('click', () => { state.settingsDraft = { ...platform.DEFAULT_SETTINGS }; populateSettingsForm(); });
    $('settingsOverlay').addEventListener('click', (ev) => { if (ev.target === $('settingsOverlay')) closeSettingsModal(); });
    $('settingsNav').querySelectorAll('.s-nav-item').forEach((btn) => btn.addEventListener('click', () => setSettingsTab(btn.dataset.stab || 'display')));

    const wireSeg = (id, key) => {
      $(id).querySelectorAll('.seg-btn').forEach((btn) => {
        btn.addEventListener('click', () => { state.settingsDraft[key] = btn.dataset.value; populateSettingsForm(); });
      });
    };
    wireSeg('setDisplayModeGroup', 'displayMode');
    wireSeg('setViewModeGroup', 'viewMode');
    wireSeg('setHudArtGroup', 'hudArt');

    $('toggleShowFps').addEventListener('click', () => { state.settingsDraft.showFps = !state.settingsDraft.showFps; setSwitchVisual($('toggleShowFps'), state.settingsDraft.showFps); });
    $('toggleShowPing').addEventListener('click', () => { state.settingsDraft.showPing = !state.settingsDraft.showPing; setSwitchVisual($('toggleShowPing'), state.settingsDraft.showPing); });
    $('toggleAutoMinimize').addEventListener('click', () => {
      state.settingsDraft.autoMinimizeOnLaunch = !(state.settingsDraft.autoMinimizeOnLaunch !== false);
      setSwitchVisual($('toggleAutoMinimize'), state.settingsDraft.autoMinimizeOnLaunch);
    });

    window.addEventListener('keydown', (ev) => { if (ev.key === 'Escape' && state.settingsOpen) closeSettingsModal(); });

    platform.onGameStatus((payload) => {
      if (!payload || typeof payload !== 'object') return;
      if (payload.state === 'running') {
        state.gameRunning = true;
        $('launchStatusBadge').textContent = 'Game running...';
      } else if (payload.state === 'exited') {
        state.gameRunning = false;
        $('launchStatusBadge').textContent = 'Returns to hub on exit';
        showToast('Returned to Ants & Uncles hub.');
        refreshReplays();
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
    wireEvents();
    const [info, loadedSettings, maps] = await Promise.all([
      platform.getPlatformInfo().catch(() => state.platformInfo),
      platform.loadSettings().catch(() => platform.DEFAULT_SETTINGS),
      platform.listMaps().catch(() => []),
    ]);

    state.platformInfo = info || state.platformInfo;
    state.settings = { ...platform.DEFAULT_SETTINGS, ...(loadedSettings || {}) };
    state.lobby.countdown = Number.isInteger(state.settings.startCardSeconds) ? state.settings.startCardSeconds : 10;
    state.maps = Array.isArray(maps) ? maps : [];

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
