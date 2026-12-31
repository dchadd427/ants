'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const APP_JS_PATH = path.join(__dirname, '..', 'renderer', 'app.js');
const APP_SRC = fs.readFileSync(APP_JS_PATH, 'utf8');

function extractFunctionSource(src, fnName) {
  const marker = `function ${fnName}(`;
  const start = src.indexOf(marker);
  assert.ok(start !== -1, `Expected to find ${marker} in app.js`);
  const braceStart = src.indexOf('{', start);
  let depth = 0;
  for (let i = braceStart; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') depth++;
    else if (ch === '}') {
      depth--;
      if (depth === 0) {
        return src.slice(start, i + 1);
      }
    }
  }
  throw new Error(`Unterminated function ${fnName}`);
}

class FakeNode {
  constructor(tag, className = '', text = '') {
    this.tagName = tag.toUpperCase();
    this.className = className;
    this.textContent = text;
    this.dataset = {};
    this.style = {};
    this.attrs = {};
    this.children = [];
    this.parentNode = null;
    this.listeners = {};
    this.removeCount = 0;
    this.insertCount = 0;
  }
  append(...nodes) { nodes.forEach((node) => this.appendChild(node)); }
  showModal() { this.open = true; }
  close() { this.open = false; }
  remove() { this.parentNode.removeChild(this); }
  select() {}
  get firstChild() {
    return this.children[0] || null;
  }
  get firstElementChild() {
    return this.children[0] || null;
  }
  get nextSibling() {
    if (!this.parentNode) return null;
    const idx = this.parentNode.children.indexOf(this);
    return idx >= 0 ? this.parentNode.children[idx + 1] || null : null;
  }
  get nextElementSibling() {
    return this.nextSibling;
  }
  setAttribute(k, v) {
    this.attrs[k] = String(v);
  }
  addEventListener(type, fn) {
    if (!this.listeners[type]) this.listeners[type] = [];
    this.listeners[type].push(fn);
  }
  appendChild(child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.children.push(child);
    return child;
  }
  removeChild(child) {
    const idx = this.children.indexOf(child);
    if (idx === -1) throw new Error('Child not found');
    this.children.splice(idx, 1);
    child.parentNode = null;
    this.removeCount++;
    return child;
  }
  insertBefore(child, ref) {
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    if (!ref) {
      this.children.push(child);
    } else {
      const idx = this.children.indexOf(ref);
      if (idx === -1) this.children.push(child);
      else this.children.splice(idx, 0, child);
    }
    this.insertCount++;
    return child;
  }
}

test('Section 33: reconcileCards preserves unchanged card DOM nodes across polls', () => {
  const fnSrc = extractFunctionSource(APP_SRC, 'reconcileCards');
  const ctx = {};
  vm.runInNewContext(`${fnSrc}; this.reconcileCards = reconcileCards;`, ctx);
  const { reconcileCards } = ctx;

  const container = new FakeNode('div');
  let buildCount = 0;
  const makeEntry = (slot, sig) => ({
    key: `slot:${slot}`,
    sig,
    build: () => {
      buildCount++;
      return new FakeNode('div', 'lobby-card', `Lobby #${slot} (${sig})`);
    },
  });

  // Initial render: 5 slots
  reconcileCards(container, [
    makeEntry(1, 'open:a'),
    makeEntry(2, 'empty'),
    makeEntry(3, 'empty'),
    makeEntry(4, 'empty'),
    makeEntry(5, 'open:b'),
  ]);
  assert.equal(container.children.length, 5);
  assert.equal(buildCount, 5);
  const initialNodes = container.children.slice();
  const slot5Node = initialNodes[4];

  // Reset mutation counters
  container.removeCount = 0;
  container.insertCount = 0;

  // Poll 2: nothing changed -> zero DOM mutations, all nodes identical
  reconcileCards(container, [
    makeEntry(1, 'open:a'),
    makeEntry(2, 'empty'),
    makeEntry(3, 'empty'),
    makeEntry(4, 'empty'),
    makeEntry(5, 'open:b'),
  ]);
  assert.equal(buildCount, 5);
  assert.equal(container.removeCount, 0);
  assert.equal(container.insertCount, 0);
  for (let i = 0; i < 5; i++) {
    assert.strictEqual(container.children[i], initialNodes[i]);
  }

  // Poll 3: Slot 1 changes, Slot 5 stays identical -> Slot 5 DOM node is never detached or rebuilt
  reconcileCards(container, [
    makeEntry(1, 'open:a:2players'),
    makeEntry(2, 'empty'),
    makeEntry(3, 'empty'),
    makeEntry(4, 'empty'),
    makeEntry(5, 'open:b'),
  ]);
  assert.equal(buildCount, 6);
  assert.notStrictEqual(container.children[0], initialNodes[0]);
  assert.strictEqual(container.children[1], initialNodes[1]);
  assert.strictEqual(container.children[2], initialNodes[2]);
  assert.strictEqual(container.children[3], initialNodes[3]);
  assert.strictEqual(container.children[4], slot5Node);
  assert.equal(container.removeCount, 1);
  assert.equal(container.insertCount, 1);
});

test('Section 34: applyWhoRowsMessage & renderSidebarPlayers list each guest individually without collapsing', () => {
  const applyWhoSrc = extractFunctionSource(APP_SRC, 'applyWhoRowsMessage');
  const renderSidebarSrc = extractFunctionSource(APP_SRC, 'renderSidebarPlayers');

  const playerList = new FakeNode('div');
  const chatLines = [];
  const state = {
    whoRowsById: new Map(),
    whoKnownNames: new Map(),
    onlinePlayers: [],
    onlineCount: 0,
    onlineGuests: 0,
    myWhoRowId: 12,
    sidebarFilter: 'all',
    lastSidebarPlayersSig: '',
    activeView: 'hub',
    colorPopover: { el: null },
    hub: { online: true, live: [], lobbies: [] },
    wsConnected: true,
    wsAuthenticated: false,
    discordUser: null,
    lobby: { roomCode: '' },
    settings: { serverUrl: 'https://beta.playants.org' },
    myPingMs: null,
  };

  let navStatsCalls = 0;
  const ctx = {
    state,
    window: {},
    $: (id) => (id === 'playerList' ? playerList : null),
    el: (tag, cls, text) => new FakeNode(tag, cls || '', text || ''),
    document: { createTextNode: (t) => new FakeNode('#text', '', String(t)) },
    clearNode: (n) => { n.children = []; },
    normalizePingMs: (v) => (typeof v === 'number' ? v : null),
    updateNavStats: () => { navStatsCalls++; },
    renderSeatCards: () => {},
    appendGlobalChatLine: (who, text, kind) => { chatLines.push({ who, text, kind }); },
    resolvePlayerPresence: (p) => ({
      dotCls: p.at === 'play' ? 'play' : p.at === 'wait' ? 'wait' : p.at === 'watch' ? 'watch' : 'look',
      statusCls: p.at === 'play' ? 'play' : p.at === 'wait' ? 'wait' : p.at === 'watch' ? 'watch' : '',
      isActive: p.at === 'play' || p.at === 'wait' || p.at === 'watch',
      detail: p.at === 'play' ? 'Playing' : p.at === 'wait' ? 'In Lobby' : p.at === 'watch' ? 'Spectating' : 'Looking for a game',
      joinCode: '',
      slot: 0,
    }),
    isAdminRole: () => false,
    isModRole: () => false,
    getActivePlayerName: () => 'Wren (Guest)',
    platform: { normalizeServerUrl: (u) => u },
    chatPlusCtrl: null,
    isSelfWhoRow: (item) => Boolean(item && item.rowId === state.myWhoRowId),
    lookupActiveLobbySeatPing: () => null,
    resolveRenderableAvatarUrl: () => '',
    getAvatarInitialSafe: (n) => String(n || '?').slice(0, 1).toUpperCase(),
    buildPingBars: () => ({ node: new FakeNode('span'), tooltip: 'Ping' }),
    appendNameWithTagSafe: (parent, name) => parent.appendChild(new FakeNode('#text', '', name)),
    appendRoleBadge: () => {},
    formatMapLabel: (m) => m || '',
    parseRoomSlotSafe: () => 0,
  };

  vm.runInNewContext(
    `${applyWhoSrc}\n${renderSidebarSrc}\nthis.applyWhoRowsMessage = applyWhoRowsMessage;\nthis.renderSidebarPlayers = renderSidebarPlayers;`,
    ctx
  );

  // 1. who frame with 1 signed-in player and 3 individual guests (custom-named + auto-numbered, mixed activities)
  ctx.applyWhoRowsMessage({
    t: 'who',
    full: true,
    n: 4,
    g: 3,
    rows: [
      { i: 1, name: 'Bob', at: 'look' },
      { i: 10, name: 'Guest 482913', at: 'look', guest: true, ping: 24 },
      { i: 11, name: 'Scout (Guest)', at: 'play', guest: true, mod: true, code: 'spoof-code' },
      { i: 12, name: 'Wren (Guest)', at: 'wait', guest: true },
    ],
  });
  assert.equal(state.onlineGuests, 3);
  assert.equal(state.onlineCount, 4, 'onlineCount must not double-count listed guests');
  assert.ok(navStatsCalls >= 1);

  // Must NEVER render collapsed "guests online" / "p-group-guests" summary row
  assert.equal(playerList.children.find((c) => c.className === 'p-group-guests'), undefined);
  const allText = collectNodes(playerList, () => true).map((n) => n.textContent).join(' ');
  assert.equal(/guests? (?:online|browsing)/i.test(allText), false, 'must not collapse guests into a summary row');

  // Every guest renders individually with p-row-guest + Guest pill badge
  const guestRows = collectNodes(playerList, (n) => /\bp-row-guest\b/.test(n.className));
  assert.equal(guestRows.length, 3, 'all 3 guests should render as individual rows');
  const guestBadges = collectNodes(playerList, (n) => n.className === 'p-guest-badge');
  assert.equal(guestBadges.length, 3);
  assert.ok(guestBadges.every((b) => b.textContent === 'Guest'));

  // Custom-named guests strip redundant " (Guest)" suffix in displayed text and get clean initial
  const displayedNames = collectNodes(playerList, (n) => n.className === 'p-name-text').map((n) =>
    n.children.map((c) => c.textContent).join('')
  );
  assert.deepEqual(displayedNames.sort(), ['Bob', 'Guest 482913', 'Scout', 'Wren']);

  // Own guest row (rowId 12) gets YOU badge
  const youBadges = collectNodes(playerList, (n) => n.className === 'p-you-badge');
  assert.equal(youBadges.length, 1);

  // Spoofed mod/code fields on guest rows are stripped
  const scoutEntry = state.onlinePlayers.find((p) => p.rowId === 11);
  assert.equal(scoutEntry.role, 'none');
  assert.equal('code' in scoutEntry, false);

  // 2. Delta join/leave for guests updates sidebar live without spamming Global Chat
  ctx.applyWhoRowsMessage({
    t: 'who',
    full: false,
    n: 4,
    g: 3,
    rows: [{ i: 13, name: 'Guest 901234', at: 'look', guest: true }],
    gone: [10],
  });
  assert.equal(chatLines.length, 0, 'guest join/leave must not spam global chat');
  const updatedNames = collectNodes(playerList, (n) => n.className === 'p-name-text').map((n) =>
    n.children.map((c) => c.textContent).join('')
  );
  assert.deepEqual(updatedNames.sort(), ['Bob', 'Guest 901234', 'Scout', 'Wren']);

  // 3. Active filter keeps Playing/Waiting guests and hides Looking rows (including browsing guests)
  state.sidebarFilter = 'active';
  ctx.renderSidebarPlayers();
  const activeNames = collectNodes(playerList, (n) => n.className === 'p-name-text').map((n) =>
    n.children.map((c) => c.textContent).join('')
  );
  assert.deepEqual(activeNames.sort(), ['Scout', 'Wren']);

  // 4. All guests leave -> only Bob remains
  state.sidebarFilter = 'all';
  ctx.applyWhoRowsMessage({ t: 'who', full: false, n: 1, g: 0, rows: [], gone: [11, 12, 13] });
  assert.equal(state.onlineGuests, 0);
  assert.equal(state.onlineCount, 1);
  assert.equal(collectNodes(playerList, (n) => /\bp-row-guest\b/.test(n.className)).length, 0);
});

function extractAsyncOrSyncFn(src, fnName) {
  const re = new RegExp(`(?:async )?function ${fnName}\\([\\s\\S]*?\\) \\{[\\s\\S]*?\\n  \\}`);
  const m = re.exec(src);
  assert.ok(m, `Expected to find ${fnName} in app.js`);
  return m[0];
}

function collectNodes(root, pred, out = []) {
  if (!root || typeof root !== 'object') return out;
  if (pred(root)) out.push(root);
  if (Array.isArray(root.children)) {
    for (const c of root.children) collectNodes(c, pred, out);
  }
  return out;
}

test('Presence matrix: sendHubPresence emits valid hub/presence.py payloads and never advertises disconnected or unjoinable room codes', () => {
  const lobbyTeams = require('../src/lobby_teams');
  const sent = [];
  const empty = () => ({ state: 0, name: '' });
  const human = (name) => ({ state: 2, name });

  const state = {
    ws: { readyState: 1, send: (s) => sent.push(JSON.parse(s)) },
    wsAuthenticated: true,
    activeView: 'lobby',
    gameRunning: false,
    gameLaunchKind: '',
    spectateMap: '',
    activeMatchMeta: null,
    myPingMs: null,
    lastHubReportedPingMs: null,
    lastPresenceKey: '',
    lobbyClient: null,
    lobby: {
      connected: false,
      serverRoom: null,
      roomCode: 'room-1',
      slotNumber: 1,
      selectedMapName: 'TREASURE.LVL',
      visibility: 'public',
    },
  };

  const sandbox = {
    WebSocket: { OPEN: 1 },
    state,
    normalizePingMs: () => null,
    pingBarTier: () => 'ping-unknown',
    syncDiscordPresence: () => {},
    getTeamsApi: () => lobbyTeams,
  };

  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'validHubMapFile'),
      extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
      extractFunctionSource(APP_SRC, 'sendCustomPresence'),
      extractFunctionSource(APP_SRC, 'sendHubPresence'),
      'this.out = { validHubMapFile, sendCustomPresence, sendHubPresence };',
    ].join('\n'),
    sandbox
  );

  // 1. Disconnected / offline lobby view MUST report at:'look', never ghost at:'wait'
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'look' });

  // 2. Live public joinable lobby -> includes pub:true, map, n, of, slot, code
  state.lobbyClient = { canAct: () => true };
  state.lobby.connected = true;
  state.lobby.serverRoom = {
    isPublic: true,
    starting: false,
    leader: 0,
    inGame: 0,
    map: 'TREASURE.LVL',
    slots: [human('Alice'), empty(), empty(), empty()],
    plan: [0, 2, 0, 0],
  };
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), {
    t: 'here',
    at: 'wait',
    pub: true,
    map: 'TREASURE.LVL',
    n: 2,
    of: 4,
    slot: 1,
    code: 'room-1',
  });

  // 3. Full public lobby (0 open seats) -> pub:true + map + n/of + slot, NO join code
  state.lobby.serverRoom = {
    isPublic: true,
    starting: false,
    leader: 0,
    inGame: 0,
    map: 'TREASURE.LVL',
    slots: [human('Alice'), human('Bob'), empty(), empty()],
    plan: [0, 0, 1, 3],
  };
  sandbox.out.sendHubPresence(true);
  const fullPayload = sent.pop();
  assert.deepEqual(fullPayload, { t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', n: 4, of: 4, slot: 1 });
  assert.equal('code' in fullPayload, false);

  // 4. Reopened post-match public lobby with open slots IS joinable immediately (Issue #476: zero post-match seat lock) -> advertises join code
  state.lobby.serverRoom = {
    isPublic: true,
    starting: false,
    leader: 0,
    inGame: 0b0010,
    map: 'TREASURE.LVL',
    slots: [human('Alice'), human('Bob'), empty(), empty()],
    plan: [0, 0, 0, 0],
  };
  sandbox.out.sendHubPresence(true);
  const reopenedPayload = sent.pop();
  assert.deepEqual(reopenedPayload, { t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', n: 2, of: 4, slot: 1, code: 'room-1' });

  // 5. Private room -> bare pub:false (no map, no code, no n/of/slot)
  state.lobby.serverRoom = {
    isPublic: false,
    starting: false,
    leader: 0,
    inGame: 0,
    map: 'TREASURE.LVL',
    slots: [human('Alice'), empty(), empty(), empty()],
    plan: [0, 0, 0, 0],
  };
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'wait', pub: false });

  // 6. Running public match preserves activeMatchMeta after lobbyClient/serverRoom are cleared
  state.lobbyClient = null;
  state.lobby.connected = false;
  state.lobby.serverRoom = null;
  state.gameRunning = true;
  state.gameLaunchKind = 'online';
  state.activeMatchMeta = { pub: true, solo: false, map: 'ISLANDS.LVL', slot: 3, n: 2 };
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'play', pub: true, map: 'ISLANDS.LVL', n: 2, slot: 3 });

  // 7. Running solo/local match sends solo:true WITHOUT pub:false (so hub/presence.py keeps solo + map)
  state.activeMatchMeta = { pub: false, solo: true, map: 'GAUNTLET.LVL', slot: 0, n: null };
  sandbox.out.sendHubPresence(true);
  const soloPayload = sent.pop();
  assert.deepEqual(soloPayload, { t: 'here', at: 'play', solo: true, map: 'GAUNTLET.LVL' });
  assert.equal('pub' in soloPayload, false);

  // 8. Reserved Windows names & mixed-case extensions are rejected by validHubMapFile
  assert.equal(sandbox.out.validHubMapFile('CON.LVL'), '');
  assert.equal(sandbox.out.validHubMapFile('bad.Lvl'), '');
  assert.equal(sandbox.out.validHubMapFile('TREASURE.LVL'), 'TREASURE.LVL');

  // 9. Guest presence (wsAuthenticated=false) sends activity + guest name and omits public room codes/maps
  let storedGuestNick = '';
  sandbox.loadStoredGuestName = () => storedGuestNick;
  sandbox.getDefaultGuestName = () => 'Guest 482913';
  state.wsAuthenticated = false;
  state.gameRunning = false;
  state.lobbyClient = { canAct: () => true };
  state.lobby.connected = true;
  state.lobby.serverRoom = {
    isPublic: true,
    starting: false,
    leader: 0,
    inGame: 0,
    map: 'TREASURE.LVL',
    slots: [human('Guest 482913'), empty(), empty(), empty()],
    plan: [0, 0, 0, 0],
  };
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'wait', name: 'Guest 482913' });

  storedGuestNick = 'Wren';
  state.lobby.serverRoom.isPublic = false;
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'wait', pub: false, name: 'Wren' });
});

test('connectLobbyClient lifecycle: superseded, gone, offline, AFK unlist, failed launchGame, and public match metadata preservation', async () => {
  const lobbyTeams = require('../src/lobby_teams');
  const empty = () => ({ state: 0, name: '' });
  const human = (name) => ({ state: 2, name });

  let lastClient = null;
  class FakeLobbyClient {
    constructor(opts) {
      this.opts = opts;
      this.code = opts.code;
      this.handlers = {};
      this.status = 'idle';
      this.room = null;
      this.seat = 0;
      this.keyBytes = new Uint8Array(16).fill(0xab);
      this.publicCalls = [];
      this.dropped = false;
      this.left = false;
      lastClient = this;
    }
    on(ev, fn) {
      (this.handlers[ev] = this.handlers[ev] || []).push(fn);
      return this;
    }
    emit(ev, data) {
      for (const fn of (this.handlers[ev] || []).slice()) fn(data);
    }
    connect() { this.status = 'connecting'; }
    canAct() { return this.status === 'online' && Boolean(this.room); }
    isLeader() { return Boolean(this.room && this.room.you !== 255 && this.room.leader === this.room.you); }
    setPublic(flag) { this.publicCalls.push(flag); return true; }
    rejoinEntry() { return { name: `ants.rejoin.${this.code}.0`, text: '{}' }; }
    drop() { this.dropped = true; this.status = 'closed'; }
    leave() { this.left = true; this.status = 'closed'; }
  }

  const sentHere = [];
  const toasts = [];
  let startChimes = 0;
  let launchResult = { ok: false, error: 'Game executable not found.' };
  const domNodes = {
    roomChatSub: new FakeNode('div'),
  };
  const sessionMap = new Map();

  const state = {
    ws: { readyState: 1, send: (s) => sentHere.push(JSON.parse(s)) },
    wsAuthenticated: true,
    discordUser: null,
    playIdentity: { name: 'Alice', pass: '', fetchedAt: Date.now() },
    activeView: 'lobby',
    gameRunning: false,
    gameLaunchKind: '',
    spectateMap: '',
    activeMatchMeta: null,
    myPingMs: null,
    lastHubReportedPingMs: null,
    lastPresenceKey: '',
    lobbyConnectSeq: 0,
    lobbyClient: null,
    planSyncTimer: null,
    settings: { serverUrl: 'https://beta.playants.org' },
    lobby: {
      visibility: 'public',
      pendingVisibility: '',
      roomCode: 'room-1',
      roomTitle: '',
      titleDebounceTimer: null,
      slotNumber: 1,
      seatTeams: 0,
      teamsExpanded: false,
      gameMode: 'highest-score',
      lighting: 'day',
      selectedMapName: 'TREASURE.LVL',
      seats: [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
      customColors: ['', '', '', ''],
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
      wasEverPublic: true,
      fromExternal: false,
      lastMatchReturn: null,
      returnRetryTimer: null,
    },
  };

  const sandbox = {
    WebSocket: { OPEN: 1 },
    Date,
    setTimeout: () => 1,
    clearTimeout: () => {},
    Promise,
    Uint8Array,
    SEAT_META: [
      { name: 'Green Colony' },
      { name: 'Red Colony' },
      { name: 'Blue Colony' },
      { name: 'Black Colony' },
    ],
    state,
    window: {
      AntsLobbyTeams: lobbyTeams,
      AntsLobbyNet: {
        LobbyClient: FakeLobbyClient,
        SLOT: { Empty: 0, Host: 1, Client: 2, Bot: 3 },
        PLAN: { Open: 0, Easy: 1, Medium: 2, Hard: 3, Nobody: 4 },
        REJECT: { Full: 1, VersionMismatch: 2, MatchRunning: 3, Kicked: 4, BadRequest: 5, NoSuchRoom: 6, Superseded: 9 },
        LIGHTING_NAMES: ['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow'],
        validSeatTeams: () => true,
        mustReady: () => false,
        hexOf: () => 'ab'.repeat(16),
      },
      sessionStorage: {
        setItem: (k, v) => sessionMap.set(k, v),
        getItem: (k) => (sessionMap.has(k) ? sessionMap.get(k) : null),
        removeItem: (k) => sessionMap.delete(k),
      },
    },
    platform: {
      isElectron: false,
      normalizeServerUrl: (u) => u,
      launchGame: async () => launchResult,
    },
    $: (id) => domNodes[id] || new FakeNode('div'),
    toGameWsUrl: () => 'wss://beta.playants.org/ws',
    clearLobbyReturnRetryTimer: () => {},
    stopLobbyPassRefreshTimer: () => {},
    startLobbyPassRefreshTimer: () => {},
    getActivePlayDisplayName: () => 'Alice',
    getActivePlayerName: () => 'Alice',
    getLocalPlatformByte: () => 0,
    getTeamsApi: () => lobbyTeams,
    getActiveSeatIndices: () => [0, 1, 2, 3],
    createDefaultSeats: () => [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
    sanitizeCustomColorHex: () => '',
    normalizePingMs: () => null,
    pingBarTier: () => 'ping-unknown',
    pushLobbyPlan: () => true,
    pollHubState: () => {},
    sendRoomColorsSync: () => {},
    broadcastRoomColors: () => {},
    appendRoomChatLine: () => {},
    renderLobbyView: () => {},
    syncActiveRoomBar: () => {},
    renderSidebarPlayers: () => {},
    updateLaunchSummary: () => {},
    updateProfileHeader: () => {},
    updateChatDockVisibility: () => {},
    updateMobileTabLabels: () => {},
    syncDiscordPresence: () => {},
    closeColorPopover: () => {},
    closeMapPickerModal: () => {},
    buildCommonDisplayLaunchOpts: () => ({}),
    formatMapLabel: (m) => m,
    showToast: (msg, isErr) => toasts.push({ msg, isErr: Boolean(isErr) }),
    setActiveView: (v) => { state.activeView = v; },
    captureLobbyReturnSnapshot: (mode, code, seatKey) => ({ mode, code, seatKey }),
  };

  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'validHubMapFile'),
      extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
      extractFunctionSource(APP_SRC, 'sendCustomPresence'),
      extractFunctionSource(APP_SRC, 'sendHubPresence'),
      extractFunctionSource(APP_SRC, 'disconnectLobbyClient'),
      extractFunctionSource(APP_SRC, 'applyServerRoomToState'),
      extractAsyncOrSyncFn(APP_SRC, 'connectLobbyClient'),
      'this.out = { connectLobbyClient, sendHubPresence };',
    ].join('\n'),
    sandbox
  );

  const openPublicRoom = (isPublic = true) => ({
    isPublic,
    starting: false,
    leader: 0,
    you: 0,
    inGame: 0,
    ready: 0,
    mode: 0,
    seatTeams: 0,
    map: 'TREASURE.LVL',
    title: '',
    lighting: 0,
    customColors: ['', '', '', ''],
    slots: [human('Alice'), empty(), empty(), empty()],
    plan: [0, 0, 0, 0],
  });

  // Scenario 1: connect -> server confirms public -> AFK 30-min watch_idle unlists -> MUST NOT re-publish!
  sandbox.chatPlusCtrl = { playStartChime: () => { startChimes += 1; } };
  await sandbox.out.connectLobbyClient({ code: 'room-1', visibility: 'public', isJoining: false });
  const c1 = lastClient;
  c1.status = 'online';
  c1.emit('welcome', { seat: 0, created: true });
  c1.room = openPublicRoom(false);
  c1.emit('room', c1.room);
  assert.deepEqual(c1.publicCalls, [true], 'initial room creation syncs public once');

  c1.room = openPublicRoom(true);
  c1.emit('room', c1.room);
  assert.equal(sentHere[sentHere.length - 1].code, 'room-1');

  // Server unlists after 30 min idle
  c1.room = openPublicRoom(false);
  c1.emit('room', c1.room);
  assert.deepEqual(c1.publicCalls, [true], 'AFK server unlist must NOT trigger another setPublic(true)');
  assert.equal(state.lobby.visibility, 'invite');
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'wait', pub: false });

  // Scenario 2: status 'offline' clears serverRoom/connected and immediately reports at:'look'
  c1.room = openPublicRoom(true);
  c1.emit('room', c1.room);
  assert.equal(sentHere[sentHere.length - 1].code, 'room-1');
  c1.emit('status', 'offline');
  assert.equal(state.lobby.connected, false);
  assert.equal(state.lobby.serverRoom, null);
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'look' });

  // Scenario 3: 'gone' clears connected/serverRoom, sends at:'look', and allows recreating public on recovery
  c1.room = openPublicRoom(true);
  c1.emit('room', c1.room);
  c1.emit('gone', {});
  assert.equal(state.lobby.connected, false);
  assert.equal(state.lobby.serverRoom, null);
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'look' });
  c1.status = 'online';
  c1.emit('welcome', { seat: 0, created: true });
  c1.room = openPublicRoom(false);
  c1.emit('room', c1.room);
  assert.deepEqual(c1.publicCalls, [true, true], 'gone -> recreated room may re-sync initial public once');

  // Scenario 4: 'superseded' detaches lobbyClient, returns to hub, and stops broadcasting wait forever
  c1.room = openPublicRoom(true);
  c1.emit('room', c1.room);
  assert.equal(sentHere[sentHere.length - 1].code, 'room-1');
  c1.emit('status', 'superseded');
  c1.emit('superseded', {});
  assert.equal(state.lobbyClient, null);
  assert.equal(state.lobby.connected, false);
  assert.equal(state.lobby.serverRoom, null);
  assert.equal(state.lobby.roomCode, '');
  assert.equal(state.activeView, 'hub');
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'look' });
  // Subsequent forced presence push (e.g. ping refresh) stays at:'look'
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'look' });

  // Scenario 5: 'starting' when launchGame fails resets starting/gameRunning/activeMatchMeta and reverts to at:'look'
  state.activeView = 'lobby';
  state.lobby.roomCode = 'room-2';
  state.lobby.slotNumber = 2;
  state.lobby.visibility = 'public';
  await sandbox.out.connectLobbyClient({ code: 'room-2', visibility: 'public', isJoining: false });
  const c2 = lastClient;
  c2.status = 'online';
  c2.room = openPublicRoom(true);
  c2.emit('room', c2.room);
  launchResult = { ok: false, error: 'Game executable not found.' };
  await c2.handlers.starting[0]();
  assert.equal(state.lobby.starting, false);
  assert.equal(state.gameRunning, false);
  assert.equal(state.activeMatchMeta, null);
  assert.equal(sessionMap.has('ants.here'), false, 'failed launch clears ants.here browser note');
  assert.deepEqual(sentHere[sentHere.length - 1], { t: 'here', at: 'look' });

  // Scenario 6: 'starting' when launchGame succeeds preserves public metadata across drop + writes ants.here
  state.lobby.roomCode = 'room-3';
  state.lobby.slotNumber = 3;
  await sandbox.out.connectLobbyClient({ code: 'room-3', visibility: 'public', isJoining: false });
  const c3 = lastClient;
  c3.status = 'online';
  c3.room = openPublicRoom(true);
  c3.emit('room', c3.room);
  launchResult = { ok: true };
  await c3.handlers.starting[0]();
  assert.equal(startChimes, 2);
  assert.equal(state.lobby.serverRoom, null, 'lobby dropped quietly on launch');
  assert.deepEqual({ ...state.activeMatchMeta }, {
    pub: true,
    solo: false,
    map: 'TREASURE.LVL',
    slot: 3,
    n: 1,
  });
  const savedHere = JSON.parse(sessionMap.get('ants.here'));
  assert.equal(savedHere.v, 1);
  assert.equal(savedHere.pub, true);
  assert.equal(savedHere.map, 'TREASURE.LVL');
  assert.equal(savedHere.n, 1);
  assert.equal(savedHere.of, 4);
  // Simulated onGameStatus('running') -> sendHubPresence(true) keeps pub:true + map!
  state.gameRunning = true;
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sentHere[sentHere.length - 1], {
    t: 'here',
    at: 'play',
    pub: true,
    map: 'TREASURE.LVL',
    n: 1,
    slot: 3,
  });

  // Scenario 7: Issue #781 — connected 1-human 0-bot room stays on ants_server (calls lobbyClient.start() instead of leaving!);
  // disconnected offline solo fallback sends solo:true (no pub:false) and resets cleanly on launch failure
  const soloSent = [];
  let soloLaunchResult = { ok: false, error: 'Map missing.' };
  let soloStartCalls = 0;
  let soloDisconnectCalls = 0;
  let soloOfflineLaunchCalls = 0;
  const soloState = {
    ws: { readyState: 1, send: (s) => soloSent.push(JSON.parse(s)) },
    wsAuthenticated: true,
    activeView: 'lobby',
    gameRunning: false,
    gameOnScorecard: false,
    gameLaunchKind: '',
    spectateMap: '',
    activeMatchMeta: null,
    myPingMs: null,
    lastHubReportedPingMs: null,
    lastPresenceKey: '',
    lobbyClient: {
      canAct: () => true,
      isLeader: () => true,
      start: () => { soloStartCalls++; return true; },
      leave: () => {},
    },
    lobby: {
      connected: true,
      serverRoom: openPublicRoom(true),
      roomCode: 'room-5',
      slotNumber: 5,
      selectedMapName: 'GAUNTLET.LVL',
      seats: [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
      customColors: ['', '', '', ''],
      gameMode: 'highest-score',
      countdown: 10,
      lighting: 'day',
      seatTeams: 0,
      starting: false,
      lastMatchReturn: null,
    },
  };
  const soloSandbox = {
    WebSocket: { OPEN: 1 },
    state: soloState,
    window: { AntsLobbyPool: require('../src/lobby_pool'), AntsLobbyNet: { waitingFor: () => [] } },
    SEAT_META: [{ name: 'Green' }, { name: 'Red' }, { name: 'Blue' }, { name: 'Black' }],
    platform: { launchGame: async () => { soloOfflineLaunchCalls++; return soloLaunchResult; } },
    findMapInCatalog: () => ({ file: 'GAUNTLET.LVL' }),
    captureLobbyReturnSnapshot: (m, c) => ({ mode: m, code: c }),
    closeColorPopover: () => {},
    disconnectLobbyClient: () => {
      soloDisconnectCalls++;
      soloState.lobbyClient = null;
      soloState.lobby.connected = false;
      soloState.lobby.serverRoom = null;
    },
    buildCommonDisplayLaunchOpts: () => ({}),
    getTeamsApi: () => lobbyTeams,
    getActiveSeatIndices: () => [0],
    formatMapLabel: (m) => m,
    appendRoomChatLine: () => {},
    normalizePingMs: () => null,
    pingBarTier: () => 'ping-unknown',
    syncDiscordPresence: () => {},
    updateProfileHeader: () => {},
    updateLaunchSummary: () => {},
    syncActiveRoomBar: () => {},
    showToast: () => {},
    pollHubState: () => {},
  };
  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'validHubMapFile'),
      extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
      extractFunctionSource(APP_SRC, 'sendCustomPresence'),
      extractFunctionSource(APP_SRC, 'sendHubPresence'),
      extractAsyncOrSyncFn(APP_SRC, 'launchFromLobby'),
      'this.out = { launchFromLobby, sendHubPresence };',
    ].join('\n'),
    soloSandbox
  );

  // Connected 1-human 0-bot room stays on server and calls state.lobbyClient.start()!
  await soloSandbox.out.launchFromLobby();
  assert.equal(soloStartCalls, 1, 'connected 1-human 0-bot room must start on server via lobbyClient.start()');
  assert.equal(soloDisconnectCalls, 0, 'connected solo room must NOT disconnect from ants_server');
  assert.equal(soloOfflineLaunchCalls, 0, 'connected solo room must NOT fall back to offline launchGame');

  // Disconnected offline local solo launch -> failed launch reverts cleanly to at:'look'; successful launch keeps solo:true + map
  soloState.lobbyClient = null;
  soloState.lobby.connected = false;
  soloState.lobby.serverRoom = null;
  soloState.lobby.roomCode = '';
  soloState.lobby.slotNumber = null;
  await soloSandbox.out.launchFromLobby();
  assert.equal(soloOfflineLaunchCalls, 1);
  assert.deepEqual(soloSent[soloSent.length - 1], { t: 'here', at: 'look' });
  assert.equal(soloState.gameRunning, false);
  assert.equal(soloState.activeMatchMeta, null);

  soloLaunchResult = { ok: true };
  await soloSandbox.out.launchFromLobby();
  soloState.gameRunning = true;
  soloSandbox.out.sendHubPresence(true);
  assert.deepEqual(soloSent[soloSent.length - 1], { t: 'here', at: 'play', solo: true, map: 'GAUNTLET.LVL' });

  // Electron online scorecard presence reports at:'wait' (not at:'play') while gameOnScorecard is true
  soloState.gameLaunchKind = 'online';
  soloState.gameOnScorecard = true;
  soloState.activeMatchMeta = { pub: true, solo: false, map: 'TREASURE.LVL', slot: 5, n: 1 };
  soloSandbox.out.sendHubPresence(true);
  assert.deepEqual(soloSent[soloSent.length - 1], { t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', slot: 5 });
  soloState.activeMatchMeta = { pub: false, solo: false, map: 'TREASURE.LVL', slot: 5, n: 1 };
  soloSandbox.out.sendHubPresence(true);
  assert.deepEqual(soloSent[soloSent.length - 1], { t: 'here', at: 'wait', pub: false });

  // Scenario 8: alreadyRunning duplicate launches (spectateLiveMatch, launchFromLobby, starting) MUST preserve active presence!
  const dupSent = [];
  const dupToasts = [];
  let dupLaunchRes = { ok: false, alreadyRunning: true, error: 'A game instance is already running.' };
  const dupState = {
    ws: { readyState: 1, send: (s) => dupSent.push(JSON.parse(s)) },
    wsAuthenticated: true,
    activeView: 'hub',
    gameRunning: true,
    gameLaunchKind: 'online',
    spectateMap: '',
    activeMatchMeta: { pub: true, solo: false, map: 'ISLANDS.LVL', slot: 2, n: 4 },
    myPingMs: null,
    lastHubReportedPingMs: null,
    lastPresenceKey: '',
    lobbyClient: null,
    lobby: {
      connected: false,
      serverRoom: null,
      roomCode: '',
      slotNumber: null,
      selectedMapName: 'TINY.LVL',
      seats: [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
      customColors: ['', '', '', ''],
      gameMode: 'highest-score',
      countdown: 10,
      lighting: 'day',
      seatTeams: 0,
      starting: false,
      lastMatchReturn: null,
    },
  };
  const dupSandbox = {
    WebSocket: { OPEN: 1 },
    state: dupState,
    window: { AntsLobbyPool: require('../src/lobby_pool'), AntsLobbyNet: { waitingFor: () => [] } },
    SEAT_META: [{ name: 'Green' }, { name: 'Red' }, { name: 'Blue' }, { name: 'Black' }],
    platform: { launchGame: async () => dupLaunchRes },
    findMapInCatalog: () => ({ file: 'TINY.LVL' }),
    captureLobbyReturnSnapshot: (m, c) => ({ mode: m, code: c }),
    closeColorPopover: () => {},
    disconnectLobbyClient: () => {},
    buildCommonDisplayLaunchOpts: () => ({}),
    getTeamsApi: () => lobbyTeams,
    getActiveSeatIndices: () => [0],
    formatMapLabel: (m) => m,
    appendRoomChatLine: () => {},
    normalizePingMs: () => null,
    pingBarTier: () => 'ping-unknown',
    syncDiscordPresence: () => {},
    updateProfileHeader: () => {},
    updateLaunchSummary: () => {},
    syncActiveRoomBar: () => {},
    showToast: (m) => dupToasts.push(m),
    pollHubState: () => {},
  };
  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'validHubMapFile'),
      extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
      extractFunctionSource(APP_SRC, 'sendCustomPresence'),
      extractFunctionSource(APP_SRC, 'sendHubPresence'),
      extractAsyncOrSyncFn(APP_SRC, 'launchFromLobby'),
      extractAsyncOrSyncFn(APP_SRC, 'openViewer'),
      extractAsyncOrSyncFn(APP_SRC, 'spectateLiveMatch'),
      'this.out = { openViewer, launchFromLobby, spectateLiveMatch, sendHubPresence };',
    ].join('\n'),
    dupSandbox
  );

  // Clicking Spectate while gameRunning === true early-returns without touching gameLaunchKind or spectateMap
  await dupSandbox.out.spectateLiveMatch({ id: 'live-9', map: 'TREASURE.LVL' });
  assert.equal(dupState.gameLaunchKind, 'online');
  assert.equal(dupState.spectateMap, '');
  assert.deepEqual(dupState.activeMatchMeta, { pub: true, solo: false, map: 'ISLANDS.LVL', slot: 2, n: 4 });

  // Replay also respects an active game without changing the lobby or launching a second game.
  dupSandbox.out.openViewer('replay', 'match.antsrep');
  assert.equal(dupState.gameLaunchKind, 'online');
  assert.equal(dupState.spectateMap, '');

  // Duplicate launchFromLobby returning alreadyRunning restores activeMatchMeta & keeps public play presence
  dupState.gameRunning = true;
  dupState.gameLaunchKind = 'online';
  dupState.activeMatchMeta = { pub: true, solo: false, map: 'ISLANDS.LVL', slot: 2, n: 4 };
  await dupSandbox.out.launchFromLobby();
  assert.equal(dupState.gameLaunchKind, 'online');
  assert.deepEqual(dupState.activeMatchMeta, { pub: true, solo: false, map: 'ISLANDS.LVL', slot: 2, n: 4 });
  assert.deepEqual(dupSent[dupSent.length - 1], { t: 'here', at: 'play', pub: true, map: 'ISLANDS.LVL', n: 4, slot: 2 });

});

test('Sidebar reconciliation, priv/solo fidelity, and Hub full/starting/reserved/private room cards', () => {
  const lobbyTeams = require('../src/lobby_teams');
  const lobbyPool = require('../src/lobby_pool');
  const playerList = new FakeNode('div');
  const openedMenus = [];

  const state = {
    whoRowsById: new Map(),
    onlinePlayers: [],
    onlineCount: 0,
    onlineGuests: 0,
    sidebarFilter: 'all',
    lastSidebarPlayersSig: '',
    activeView: 'hub',
    colorPopover: { el: null },
    hub: { online: true, live: [], lobbies: [] },
    wsConnected: true,
    wsAuthenticated: true,
    discordUser: null,
    lobby: { roomCode: '' },
    settings: { serverUrl: 'https://beta.playants.org' },
    myPingMs: null,
  };

  const ctx = {
    state,
    window: {},
    $: (id) => (id === 'playerList' ? playerList : null),
    el: (tag, cls, text) => new FakeNode(tag, cls || '', text || ''),
    document: { createTextNode: (t) => new FakeNode('#text', '', String(t)) },
    clearNode: (n) => { n.children = []; },
    normalizePingMs: (v) => (typeof v === 'number' ? v : null),
    updateNavStats: () => {},
    renderSeatCards: () => {},
    isAdminRole: () => false,
    isModRole: () => false,
    getActivePlayerName: () => 'Viewer',
    platform: { normalizeServerUrl: (u) => u },
    chatPlusCtrl: { openPlayerMenu: (payload) => openedMenus.push(payload) },
    isSelfWhoRow: () => false,
    lookupActiveLobbySeatPing: () => null,
    resolveRenderableAvatarUrl: () => '',
    getAvatarInitialSafe: (n) => String(n || '?').slice(0, 1).toUpperCase(),
    buildPingBars: () => ({ node: new FakeNode('span'), tooltip: 'Ping' }),
    appendNameWithTagSafe: (parent, name) => parent.appendChild(new FakeNode('#text', '', name)),
    appendRoleBadge: () => {},
    formatMapLabel: (m) => String(m || '').replace(/\.lvl$/i, ''),
    parseRoomSlotSafe: (code) => lobbyPool.parseRoomSlot(code),
    getTeamsApi: () => lobbyTeams,
    buildTileArtImg: () => new FakeNode('img'),
    buildMapThumb: () => new FakeNode('img'),
    buildLobbyRosterGrid: () => new FakeNode('div'),
    setActiveView: () => {},
    joinOnlineRoom: () => {},
  };

  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'extractBarePlayerName'),
      extractFunctionSource(APP_SRC, 'findLiveMatchForPresence'),
      extractFunctionSource(APP_SRC, 'findLobbyForPresence'),
      extractFunctionSource(APP_SRC, 'applyWhoRowsMessage'),
      extractFunctionSource(APP_SRC, 'resolvePlayerPresence'),
      extractFunctionSource(APP_SRC, 'renderSidebarPlayers'),
      extractFunctionSource(APP_SRC, 'isListedLobbyJoinableSafe'),
      extractFunctionSource(APP_SRC, 'describeListedLobbyStatusSafe'),
      extractFunctionSource(APP_SRC, 'buildFowBadge'),
      extractFunctionSource(APP_SRC, 'buildOpenRoomCard'),
      extractFunctionSource(APP_SRC, 'buildOpenRoomCardSig'),
      'this.out = { applyWhoRowsMessage, resolvePlayerPresence, renderSidebarPlayers, buildOpenRoomCard, buildOpenRoomCardSig };',
    ].join('\n'),
    ctx
  );

  // 1. applyWhoRowsMessage preserves priv:true and solo:true; resolvePlayerPresence renders them accurately
  ctx.out.applyWhoRowsMessage({
    t: 'who',
    full: true,
    n: 5,
    g: 0,
    rows: [
      { i: 1, name: 'mclwhmr', at: 'wait', pub: true, map: 'TREASURE.LVL', code: 'room-1' },
      { i: 2, name: 'GhostFull', at: 'wait', pub: true, map: 'ISLANDS.LVL', code: 'room-2' },
      { i: 3, name: 'SecretHost', at: 'wait', priv: true },
      { i: 4, name: 'SoloBot', at: 'play', solo: true, map: 'GAUNTLET.LVL' },
      { i: 5, name: 'PrivateDuel', at: 'play', priv: true },
    ],
  });

  const byName = Object.fromEntries(state.onlinePlayers.map((p) => [p.name, p]));
  assert.equal(byName.SecretHost.priv, true);
  assert.equal(byName.SoloBot.solo, true);
  assert.equal(byName.PrivateDuel.priv, true);

  assert.equal(ctx.out.resolvePlayerPresence(byName.SecretHost).detail, 'Private Lobby');
  assert.equal(ctx.out.resolvePlayerPresence(byName.SecretHost).joinCode, '');
  assert.equal(ctx.out.resolvePlayerPresence(byName.SoloBot).detail, 'Playing Solo \u00b7 GAUNTLET');
  assert.equal(ctx.out.resolvePlayerPresence(byName.PrivateDuel).detail, 'Private Match');
  const mclPres = ctx.out.resolvePlayerPresence(byName.mclwhmr);
  assert.equal(mclPres.slot, 1, 'slot derived from room-1 code when prod hub omits slot');
  assert.equal(mclPres.detail, 'Lobby #1 \u00b7 TREASURE');

  // 2. With state.hub.online === true and Open & Waiting (0), mclwhmr MUST NOT get a Join button!
  assert.equal(collectNodes(playerList, (n) => n.className === 'p-join').length, 0);

  // 3. When room-2 is FULL (free: 0) and room-1 is OPEN (free: 2), ONLY mclwhmr gets Join!
  state.hub.lobbies = [
    { code: 'room-1', host: 'mclwhmr', map: 'TREASURE.LVL', people: 2, bots: 0, free: 2, size: 4, slot: 1 },
    { code: 'room-2', host: 'GhostFull', map: 'ISLANDS.LVL', people: 2, bots: 2, free: 0, size: 4, slot: 2 },
  ];
  ctx.out.renderSidebarPlayers();
  const joinBtns = collectNodes(playerList, (n) => n.className === 'p-join');
  assert.equal(joinBtns.length, 1, 'only open joinable room-1 should render Join button');

  // Context menu for GhostFull has empty joinCode while mclwhmr has room-1
  const moreBtns = collectNodes(playerList, (n) => n.className === 'p-more-btn');
  for (const btn of moreBtns) btn.listeners.click[0]({ stopPropagation() {} });
  const mclMenu = openedMenus.find((m) => m.name === 'mclwhmr');
  const fullMenu = openedMenus.find((m) => m.name === 'GhostFull');
  assert.equal(mclMenu.joinCode, 'room-1');
  assert.equal(fullMenu.joinCode, '');

  // 4. Hub room cards disable Join for full / starting public rooms, NEVER lock post-match rooms with open slots (Issue #476), and keep private cards locked
  const fullCard = ctx.out.buildOpenRoomCard(state.hub.lobbies[1], '');
  const fullButtons = collectNodes(fullCard, (n) => n.tagName === 'BUTTON');
  assert.equal(fullButtons.length, 1);
  assert.equal(fullButtons[0].textContent, 'Full');
  assert.equal(fullButtons[0].disabled, true);

  const startingRoom = { code: 'room-3', host: 'Cara', map: 'TINY.LVL', people: 2, bots: 0, free: 2, size: 4, slot: 3, starting: true };
  const startingCard = ctx.out.buildOpenRoomCard(startingRoom, '');
  const startingBtn = collectNodes(startingCard, (n) => n.tagName === 'BUTTON')[0];
  assert.equal(startingBtn.textContent, 'Starting');
  assert.equal(startingBtn.disabled, true);

  const reopenedRoom = { code: 'room-4', host: 'Dan', map: 'SMALL.LVL', people: 1, bots: 0, free: 3, size: 4, slot: 4, reserved: true };
  const reopenedCard = ctx.out.buildOpenRoomCard(reopenedRoom, '');
  const reopenedBtn = collectNodes(reopenedCard, (n) => n.tagName === 'BUTTON')[0];
  assert.equal(reopenedBtn.textContent, 'Join');
  assert.equal(Boolean(reopenedBtn.disabled), false);

  // buildOpenRoomCardSig changes when free/starting/post_match change so reconcileCards updates the button
  const postMatchRoom = { code: 'room-5', host: 'Fay', map: 'TREASURE.LVL', people: 1, bots: 0, free: 3, size: 4, slot: 5, post_match: true };
  const postMatchCard = ctx.out.buildOpenRoomCard(postMatchRoom, '');
  const postMatchBtn = collectNodes(postMatchCard, (n) => n.tagName === 'BUTTON')[0];
  assert.equal(postMatchBtn.textContent, 'Scorecard');
  assert.equal(postMatchBtn.disabled, true);

  // Online true solo (at:'play', pub:true, n:1, slot:2) renders "Playing Solo · TREASURE (#2)"
  state.hub.live = [{ id: 'solo-1', map: 'TREASURE.LVL', slot: 2, players: ['Green (SoloOnline)'] }];
  const onlineSoloPres = ctx.out.resolvePlayerPresence({ rowId: 9, name: 'SoloOnline', at: 'play', pub: true, map: 'TREASURE.LVL', n: 1, slot: 2 });
  assert.equal(onlineSoloPres.dotCls, 'play');
  assert.equal(onlineSoloPres.detail, 'Playing Solo \u00b7 TREASURE (#2)');
  state.hub.live = [];

  const sigOpen = ctx.out.buildOpenRoomCardSig({ code: 'room-1', people: 2, bots: 0, free: 2, size: 4, slot: 1 }, '');
  const sigStarting = ctx.out.buildOpenRoomCardSig({ code: 'room-1', people: 2, bots: 0, free: 2, size: 4, slot: 1, starting: true }, '');
  const sigPostMatch = ctx.out.buildOpenRoomCardSig({ code: 'room-1', people: 2, bots: 0, free: 2, size: 4, slot: 1, post_match: true }, '');
  const sigFull = ctx.out.buildOpenRoomCardSig({ code: 'room-1', people: 4, bots: 0, free: 0, size: 4, slot: 1 }, '');
  assert.notEqual(sigOpen, sigStarting);
  assert.notEqual(sigOpen, sigPostMatch);
  assert.notEqual(sigOpen, sigFull);
});

test('dev_stack.js /hub/ws presence matches hub/presence.py: priv, solo, watch, code-less full wait, strict parse_here, and seq tie-break', async () => {
  const http = require('node:http');
  const { WebSocket } = require('ws');
  const { createDevHub } = require('../scripts/dev_stack');

  const hub = createDevHub();
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;

  async function openAuthedWs(user) {
    const token = hub.issueSessionToken(user);
    const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
      headers: { Authorization: `Bearer ${token}` },
    });
    const msgs = [];
    const waiters = [];
    ws.on('message', (raw) => {
      const m = JSON.parse(String(raw));
      msgs.push(m);
      for (let i = waiters.length - 1; i >= 0; i--) {
        if (waiters[i].pred(m)) {
          const w = waiters.splice(i, 1)[0];
          w.resolve(m);
        }
      }
    });
    const nextFor = (pred) => new Promise((resolve, reject) => {
      const hit = msgs.find(pred);
      if (hit) return resolve(hit);
      const timer = setTimeout(() => reject(new Error('timeout waiting for ws frame')), 3000);
      waiters.push({ pred, resolve: (m) => { clearTimeout(timer); resolve(m); } });
    });
    await nextFor((m) => m.t === 'welcome');
    return { ws, msgs, nextFor };
  }

  const sockets = [];
  try {
    const alice1 = await openAuthedWs('DevAlice');
    const alice2 = await openAuthedWs('DevAlice');
    const bob = await openAuthedWs('DevBob');
    sockets.push(alice1.ws, alice2.ws, bob.ws);

    // 1. Invalid here frames (at:'home', uppercase code, invalid map) -> err:'here'
    const err1P = alice1.nextFor((m) => m.t === 'err' && m.code === 'here');
    alice1.ws.send(JSON.stringify({ t: 'here', at: 'home' }));
    await err1P;

    alice1.msgs.length = 0;
    const err2P = alice1.nextFor((m) => m.t === 'err' && m.code === 'here');
    alice1.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'not-a-map' }));
    await err2P;

    alice1.msgs.length = 0;
    const err3P = alice1.nextFor((m) => m.t === 'err' && m.code === 'here');
    alice1.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', code: 'ROOM-1' }));
    await err3P;

    // 2. Private wait emits priv:true with NO pub/map/code
    bob.msgs.length = 0;
    const privWhoP = bob.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.name === 'DevAlice' && r.priv === true));
    alice1.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: false, map: 'TREASURE.LVL', code: 'secret-1' }));
    const privWho = await privWhoP;
    const alicePriv = privWho.rows.find((r) => r.name === 'DevAlice');
    assert.equal(alicePriv.at, 'wait');
    assert.equal(alicePriv.priv, true);
    assert.equal('pub' in alicePriv, false);
    assert.equal('map' in alicePriv, false);
    assert.equal('code' in alicePriv, false);

    // 3. Equal-priority multi-socket tie-break picks newer seq (alice2 wait beats older alice1 wait)
    bob.msgs.length = 0;
    const newerWaitP = bob.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.name === 'DevAlice' && r.pub === true && r.map === 'ISLANDS.LVL'));
    alice2.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'ISLANDS.LVL', n: 4, of: 4 }));
    const newerWait = await newerWaitP;
    const aliceWait = newerWait.rows.find((r) => r.name === 'DevAlice');
    assert.equal(aliceWait.pub, true);
    assert.equal(aliceWait.n, 4);
    assert.equal(aliceWait.of, 4);
    assert.equal('code' in aliceWait, false);

    // 4. Solo play emits solo:true + map without pub
    bob.msgs.length = 0;
    const soloWhoP = bob.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.name === 'DevAlice' && r.solo === true));
    alice2.ws.send(JSON.stringify({ t: 'here', at: 'play', solo: true, map: 'GAUNTLET.LVL' }));
    const soloWho = await soloWhoP;
    const aliceSolo = soloWho.rows.find((r) => r.name === 'DevAlice');
    assert.equal(aliceSolo.at, 'play');
    assert.equal(aliceSolo.solo, true);
    assert.equal(aliceSolo.map, 'GAUNTLET.LVL');
    assert.equal('pub' in aliceSolo, false);

    // 4b. Issue #740: newer wait supersedes older play (matches hub/presence.py WEIGHT wait == play == 2)
    bob.msgs.length = 0;
    const newerLobbyWaitP = bob.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.name === 'DevAlice' && r.at === 'wait' && r.map === 'TREASURE.LVL'));
    alice1.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', n: 1, of: 4, code: 'room-1' }));
    const newerLobbyWait = await newerLobbyWaitP;
    const aliceNewWait = newerLobbyWait.rows.find((r) => r.name === 'DevAlice');
    assert.equal(aliceNewWait.at, 'wait');
    assert.equal(aliceNewWait.map, 'TREASURE.LVL');
    assert.equal('solo' in aliceNewWait, false);

    // 5. Watch emits at:'watch', pub:true, map (NOT 'look')
    alice1.msgs.length = 0;
    const watchWhoP = alice1.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.name === 'DevBob' && r.at === 'watch'));
    bob.ws.send(JSON.stringify({ t: 'here', at: 'watch', pub: true, map: 'SMALL.LVL' }));
    const watchWho = await watchWhoP;
    const bobWatch = watchWho.rows.find((r) => r.name === 'DevBob');
    assert.equal(bobWatch.at, 'watch');
    assert.equal(bobWatch.pub, true);
    assert.equal(bobWatch.map, 'SMALL.LVL');

    // 6. Guest connections receive welcome.me, appear individually with guest:true, can set sanitized name & activity, and have room details stripped
    const guestWs = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`);
    sockets.push(guestWs);
    const guestMsgs = [];
    const guestWaiters = [];
    guestWs.on('message', (raw) => {
      const m = JSON.parse(String(raw));
      guestMsgs.push(m);
      for (let i = guestWaiters.length - 1; i >= 0; i--) {
        if (guestWaiters[i].pred(m)) {
          guestWaiters.splice(i, 1)[0].resolve(m);
        }
      }
    });
    const guestNext = (pred) => new Promise((resolve, reject) => {
      const hit = guestMsgs.find(pred);
      if (hit) return resolve(hit);
      const timer = setTimeout(() => reject(new Error('timeout waiting for guest ws frame')), 3000);
      guestWaiters.push({ pred, resolve: (m) => { clearTimeout(timer); resolve(m); } });
    });
    const guestWelcome = await guestNext((m) => m.t === 'welcome');
    assert.equal(guestWelcome.you, null);
    assert.ok(Number.isInteger(guestWelcome.me) && guestWelcome.me > 0, 'guest welcome includes own row id');
    const initialGuestRow = guestWelcome.players.find((p) => p.rowId === guestWelcome.me);
    assert.ok(initialGuestRow && initialGuestRow.guest === true && /^Guest [1-9][0-9]{5}$/.test(initialGuestRow.name), 'unnamed guest gets default 6-digit Guest label');

    alice1.msgs.length = 0;
    const guestJoinedP = alice1.nextFor((m) => m.t === 'who' && m.rows.some((r) => r.i === guestWelcome.me && r.name === 'Wren (Guest)'));
    guestWs.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', code: 'secret1', name: 'Wren', ping: 29 }));
    const guestWho = await guestJoinedP;
    const guestRow = guestWho.rows.find((r) => r.i === guestWelcome.me);
    assert.equal(guestRow.name, 'Wren (Guest)');
    assert.equal(guestRow.guest, true);
    assert.equal(guestRow.at, 'wait');
    assert.equal(guestRow.ping, 29);
    assert.equal('pub' in guestRow, false, 'guest row must strip pub');
    assert.equal('map' in guestRow, false, 'guest row must strip map');
    assert.equal('code' in guestRow, false, 'guest row must strip room code');
    assert.equal(guestWho.g, 1);
    assert.equal(guestWho.n, 3);
  } finally {
    for (const s of sockets) {
      try { s.close(); } catch (_err) {}
    }
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('Issue #231: guest rename updates Online Players sidebar live on who diff, guest ack, settings save, and WS open order', () => {
  const applyWhoSrc = extractFunctionSource(APP_SRC, 'applyWhoRowsMessage');
  const renderSidebarSrc = extractFunctionSource(APP_SRC, 'renderSidebarPlayers');
  const onOpenSrc = extractFunctionSource(APP_SRC, 'onGlobalChatOpen');

  // 1. onGlobalChatOpen sends client hello and presence BEFORE who so initial snapshot has custom guest name
  const idxHello = onOpenSrc.indexOf('sendClientHello(ws)');
  const idxPresence = onOpenSrc.indexOf('sendHubPresence(true)');
  const idxWho = onOpenSrc.indexOf("t: 'who'");
  assert.ok(idxHello !== -1 && idxPresence !== -1 && idxWho !== -1);
  assert.ok(idxHello < idxWho && idxPresence < idxWho, 'client + here must be sent before who on WS open');

  // 2. onSettingsSaved clears ants.guestname when empty and sends BOTH sendClientHello() and sendHubPresence(true)
  const settingsBlockStart = APP_SRC.indexOf('onSettingsSaved: (nextSettings, nextGameSettings) => {');
  assert.ok(settingsBlockStart !== -1);
  const settingsBlock = APP_SRC.slice(settingsBlockStart, settingsBlockStart + 1200);
  assert.ok(settingsBlock.includes('localStorage.removeItem(GUEST_NAME_STORAGE_KEY)'));
  assert.ok(settingsBlock.includes('sendClientHello()'));
  assert.ok(settingsBlock.includes('sendHubPresence(true)'));

  // 3. Sidebar updates existing guest row live from "Guest 609181" -> "Sgeo" [GUEST] on non-full who diff
  const playerList = new FakeNode('div');
  const state = {
    whoRowsById: new Map(),
    whoKnownNames: new Map(),
    onlinePlayers: [],
    onlineCount: 0,
    onlineGuests: 0,
    myWhoRowId: 21,
    sidebarFilter: 'all',
    lastSidebarPlayersSig: '',
    activeView: 'hub',
    colorPopover: { el: null },
    hub: { online: true, live: [], lobbies: [] },
    wsConnected: true,
    wsAuthenticated: false,
    discordUser: null,
    lobby: { roomCode: '' },
    settings: { serverUrl: 'https://play.playants.org' },
    myPingMs: null,
  };
  const ctx = {
    state,
    window: {},
    $: (id) => (id === 'playerList' ? playerList : null),
    el: (tag, cls, text) => new FakeNode(tag, cls || '', text || ''),
    document: { createTextNode: (t) => new FakeNode('#text', '', String(t)) },
    clearNode: (n) => { n.children = []; },
    normalizePingMs: (v) => (typeof v === 'number' ? v : null),
    updateNavStats: () => {},
    renderSeatCards: () => {},
    appendGlobalChatLine: () => {},
    resolvePlayerPresence: (p) => ({
      dotCls: p.at === 'wait' ? 'wait' : 'look',
      statusCls: p.at === 'wait' ? 'wait' : '',
      isActive: p.at === 'wait',
      detail: p.at === 'wait' ? 'In Lobby' : 'Looking for a game',
      joinCode: '',
      slot: 0,
    }),
    isAdminRole: () => false,
    isModRole: () => false,
    getActivePlayerName: () => 'Sgeo (Guest)',
    platform: { normalizeServerUrl: (u) => u },
    chatPlusCtrl: null,
    isSelfWhoRow: (item) => Boolean(item && item.rowId === state.myWhoRowId),
    lookupActiveLobbySeatPing: () => null,
    resolveRenderableAvatarUrl: () => '',
    getAvatarInitialSafe: (n) => String(n || '?').slice(0, 1).toUpperCase(),
    buildPingBars: () => ({ node: new FakeNode('span'), tooltip: 'Ping' }),
    appendNameWithTagSafe: (parent, name) => parent.appendChild(new FakeNode('#text', '', name)),
    appendRoleBadge: () => {},
    formatMapLabel: (m) => m || '',
    parseRoomSlotSafe: () => 0,
  };
  vm.runInNewContext(
    `${applyWhoSrc}\n${renderSidebarSrc}\nthis.applyWhoRowsMessage = applyWhoRowsMessage;\nthis.renderSidebarPlayers = renderSidebarPlayers;`,
    ctx
  );

  ctx.applyWhoRowsMessage({
    t: 'who',
    full: true,
    n: 1,
    g: 1,
    rows: [{ i: 21, name: 'Guest 609181', at: 'look', guest: true }],
  });
  let textBefore = collectNodes(playerList, () => true).map((n) => n.textContent).join(' ');
  assert.ok(textBefore.includes('Guest 609181'));

  ctx.applyWhoRowsMessage({
    t: 'who',
    full: false,
    n: 1,
    g: 1,
    rows: [{ i: 21, name: 'Sgeo (Guest)', at: 'wait', guest: true }],
    gone: [],
  });
  let textAfter = collectNodes(playerList, () => true).map((n) => n.textContent).join(' ');
  assert.ok(textAfter.includes('Sgeo'), 'sidebar must display custom guest name after diff');
  assert.equal(textAfter.includes('Guest 609181'), false, 'stale Guest XXXXXX label must be replaced');
});

test('#515 guest mute blocks room chat and a staff bye releases the lobby seat', () => {
  const calls = [];
  const state = {
    wsAuthenticated: false,
    lobby: { roomCode: 'room-7' },
    lobbyClient: { canAct: () => true, say: (text) => calls.push(text) },
  };
  const ctx = vm.createContext({
    state,
    window: {},
    platform: {},
    showModerationNotice: () => calls.push('notice'),
    showMuteNotice: () => {},
    showToast: () => {},
    disconnectGlobalChat: () => calls.push('disconnect'),
    clearOnlinePresenceOnDisconnect: () => calls.push('clear'),
    leaveLobby: () => calls.push('leave'),
  });
  for (const name of ['handleGlobalChatMessage', 'sendRoomChatTextDirect']) {
    vm.runInContext(extractFunctionSource(APP_SRC, name), ctx);
  }
  ctx.handleGlobalChatMessage({ t: 'guest_mute', seconds: 300 });
  ctx.sendRoomChatTextDirect('blocked');
  ctx.handleGlobalChatMessage({ t: 'guest_mute', seconds: 0 });
  ctx.sendRoomChatTextDirect('allowed');
  ctx.handleGlobalChatMessage({ t: 'bye', why: 'kicked' });
  assert.deepEqual(calls, ['allowed', 'disconnect', 'clear', 'leave', 'notice']);
});

test('#515 lobby moderation uses a unique guest row and never falls back to a name', () => {
  const src = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const rows = [{ name: 'Guest 651643', guest: true, rowId: 42 }];
  const sent = [];
  const ctx = vm.createContext({
    root: {},
    ctx: { getOnlinePlayers: () => rows, sendWsFrame: (frame) => sent.push(frame.text) },
    findLiveMatchForPlayer: () => null,
  });
  for (const name of ['stripNameDecorations', 'normalizeMenuPingMs', 'enrichPlayer',
    'resolveModerationTargetToken', 'executePlayerAction', 'sendHubSlash']) {
    vm.runInContext(extractFunctionSource(src, name), ctx);
  }
  const seat = { name: rows[0].name, isLobbySeat: true, seatIndex: 1 };
  const player = ctx.enrichPlayer(seat);
  assert.equal(player.guestHandle, 'g42');
  for (const action of ['mute-5', 'mute-15', 'mute-60', 'unmute', 'kick', 'ban']) {
    ctx.executePlayerAction(action, player);
  }
  assert.deepEqual(sent, ['/mute guest:g42 5', '/mute guest:g42 15', '/mute guest:g42 60',
    '/unmute guest:g42', '/kick guest:g42', '/ban guest:g42']);
  rows.push({ ...rows[0], rowId: 43 });
  assert.equal(ctx.resolveModerationTargetToken(ctx.enrichPlayer(seat)), '');
});

test('#525 mute opens a dismissible duration dialog before any chat attempt', () => {
  for (const authenticated of [false, true]) {
    const body = new FakeNode('body');
    const state = { wsAuthenticated: authenticated };
    const ctx = vm.createContext({
      state, document: { body }, el: (...args) => new FakeNode(...args),
      setTimeout: () => 1, clearTimeout: () => {}, showToast: () => {},
    });
    for (const name of ['showMuteNotice', 'handleGlobalChatMessage']) {
      vm.runInContext(extractFunctionSource(APP_SRC, name), ctx);
    }
    const t = authenticated ? 'account_mute' : 'guest_mute';
    ctx.handleGlobalChatMessage({ t, seconds: authenticated ? 60 : 300 });
    const dialog = body.firstChild;
    assert.equal(dialog.open, true);
    assert.equal(dialog.attrs.role, 'alertdialog');
    assert.equal(dialog.children[0].textContent, 'You have been muted');
    assert.match(dialog.children[1].textContent, authenticated ? /1 minute[.]/ : /5 minutes[.]/);
    dialog.children[2].listeners.click[0]();
    assert.equal(dialog.open, false);
    dialog.listeners.close[0]();
    assert.equal(body.firstChild, null);
    ctx.handleGlobalChatMessage({ t, seconds: 300 });
    ctx.handleGlobalChatMessage({ t, seconds: 0 });
    assert.equal(body.firstChild.open, false);
    assert.equal(state.wsAuthenticated, authenticated);
  }
});

test('#518 kicked accounts stay signed out and disconnected until a deliberate sign-in', async () => {
  const body = new FakeNode('body');
  const state = { wsAuthenticated: true, lobby: { roomCode: 'room-2' }, playIdentity: { pass: 'old' } };
  const calls = [];
  let now = 10000;
  let tick;
  const ctx = vm.createContext({
    state, document: { body }, el: (...args) => new FakeNode(...args),
    Date: { now: () => now }, setTimeout: (callback) => { tick = callback; },
    platform: {
      logoutDiscord: async () => calls.push('logout'),
      leaveOnlineGame: async () => calls.push('exit'),
    },
    handleDiscordLogin: async () => { calls.push('login'); return true; },
    disconnectGlobalChat: () => calls.push('disconnect'),
    clearOnlinePresenceOnDisconnect: () => { state.wsAuthenticated = false; },
    leaveLobby: () => calls.push('leave'),
    ensureWsController: () => ({ connect: () => calls.push('connect') }),
  });
  for (const name of ['showModerationNotice', 'handleGlobalChatMessage', 'connectGlobalChat', 'wakeOnlineConnections']) {
    vm.runInContext(extractFunctionSource(APP_SRC, name), ctx);
  }
  ctx.handleGlobalChatMessage({ t: 'bye', why: 'kicked', seconds: 60, guest: false });
  const dialog = body.firstChild;
  assert.equal(dialog.open, true);
  assert.equal(dialog.attrs.role, 'alertdialog');
  const [heading, , status, retry] = dialog.children;
  assert.equal(heading.textContent, 'You have been kicked from the server');
  assert.equal(retry.textContent, 'Sign Back In');
  assert.equal(state.playIdentity.pass, '');
  ctx.connectGlobalChat();
  ctx.wakeOnlineConnections('focus', { force: true });
  now += 59999;
  tick();
  assert.equal(status.textContent, '1s remaining');
  assert.equal(retry.disabled, true);
  await retry.listeners.click[0]();
  assert.deepEqual(calls, ['disconnect', 'leave', 'logout', 'exit']);
  now++;
  tick();
  await retry.listeners.click[0]();
  assert.deepEqual(calls.slice(-2), ['login', 'connect']);
  assert.equal(body.firstChild, null);
  ctx.handleGlobalChatMessage({ t: 'bye', why: 'banned', guest: true, seconds: 7200, reason: 'Spam' });
  const [title, reason, remaining, reconnect] = body.firstChild.children;
  assert.equal(title.textContent, 'Access suspended');
  assert.equal(reason.textContent, 'Your access to Ants & Uncles has been suspended.');
  assert.equal(remaining.textContent, '2h 0m 0s remaining');
  assert.equal(reconnect.textContent, 'Reconnect');
  assert.equal(reconnect.disabled, true);
  now += 7200000;
  tick();
  await reconnect.listeners.click[0]();
  assert.deepEqual(calls.slice(-2), ['exit', 'connect']);
  const css = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'styles.css'), 'utf8');
  assert.match(css, /dialog\.moderation-dialog\s*\{[^}]*position: fixed; inset: 0; margin: auto;/);
});

test('#518 custom guest ban dialog sends whole minutes or permanent for the selected guest', () => {
  const src = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const body = new FakeNode('body');
  const sent = [];
  const ctx = vm.createContext({
    document: { body }, createEl: (...args) => new FakeNode(...args),
    sendHubSlash: (text) => sent.push(text),
  });
  for (const name of ['resolveModerationTargetToken', 'executePlayerAction', 'customGuestBan']) {
    vm.runInContext(extractFunctionSource(src, name), ctx);
  }
  for (const unit of ['Minutes', 'Hours', 'Permanent']) {
    ctx.executePlayerAction('ban-custom', { guest: true, guestHandle: 'g42', name: 'Scout' });
    const form = body.children.at(-1).firstChild;
    const [amount, units] = form.children[2].children;
    amount.value = '3';
    units.value = unit;
    units.listeners.change[0]();
    assert.equal(amount.disabled, unit === 'Permanent');
    form.reportValidity = () => false;
    form.listeners.submit[0]({ preventDefault() {} });
    form.reportValidity = () => true;
    form.listeners.submit[0]({ preventDefault() {} });
  }
  assert.deepEqual(sent, ['/ban guest:g42 3', '/ban guest:g42 180', '/ban guest:g42 permanent']);
});

test('Issue #740: idle Web lobby heals stale Playing Solo via sidebar self-resync, setActiveView(hub), pagehide disconnect, and launch-aborted', () => {
  // 1. renderSidebarPlayers clears stale solo activeMatchMeta and forces sendHubPresence(true) when idle self row says Playing Solo
  const playerList = new FakeNode('div');
  const sent = [];
  const state = {
    ws: { readyState: 1, send: (s) => sent.push(JSON.parse(s)) },
    wsConnected: true,
    wsAuthenticated: true,
    activeView: 'hub',
    sidebarFilter: 'all',
    lastSidebarPlayersSig: '',
    lastPresenceKey: JSON.stringify({ t: 'here', at: 'play', solo: true, map: 'TREASURE.LVL' }),
    lastHubReportedPingMs: null,
    myPingMs: null,
    gameRunning: false,
    gameLaunching: false,
    rejoinLaunching: false,
    gameLaunchKind: 'local',
    activeMatchMeta: { pub: false, solo: true, map: 'TREASURE.LVL', slot: 0, n: null },
    lastSelfOpaquePlayResyncSig: '',
    unmatchedPlaySince: new Map(),
    hub: { online: true, live: [], lobbies: [] },
    lobbyClient: null,
    lobby: { connected: false, serverRoom: null, roomCode: '', starting: false },
    discordUser: { name: 'dAwGy' },
    myWhoRowId: 1,
    settings: { serverUrl: 'https://play.playants.org' },
    onlinePlayers: [{ rowId: 1, name: 'dAwGy', at: 'play', solo: true, map: 'TREASURE.LVL' }],
  };
  const ctx = {
    WebSocket: { OPEN: 1 },
    state,
    $: (id) => (id === 'playerList' ? playerList : null),
    el: (tag, cls, text) => new FakeNode(tag, cls || '', text || ''),
    document: { createTextNode: (t) => new FakeNode('#text', '', String(t)) },
    clearNode: (n) => { n.children = []; },
    normalizePingMs: () => null,
    pingBarTier: () => 'ping-unknown',
    syncDiscordPresence: () => {},
    isAdminRole: () => false,
    isModRole: () => false,
    getActivePlayerName: () => 'dAwGy',
    platform: { normalizeServerUrl: (u) => u, isElectron: false },
    chatPlusCtrl: null,
    isSelfWhoRow: (p) => p && p.rowId === 1,
    lookupActiveLobbySeatPing: () => null,
    resolveRenderableAvatarUrl: () => '',
    getAvatarInitialSafe: (n) => String(n || '?').slice(0, 1).toUpperCase(),
    buildPingBars: () => ({ node: new FakeNode('span'), tooltip: 'Ping' }),
    appendNameWithTagSafe: (parent, name) => parent.appendChild(new FakeNode('#text', '', name)),
    appendRoleBadge: () => {},
    formatMapLabel: (m) => String(m || '').replace(/\.lvl$/i, ''),
    parseRoomSlotSafe: () => 0,
    setActiveView: () => {},
    joinOnlineRoom: () => {},
  };
  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'validHubMapFile'),
      extractFunctionSource(APP_SRC, 'sendCustomPresence'),
      extractFunctionSource(APP_SRC, 'sendHubPresence'),
      extractFunctionSource(APP_SRC, 'findLiveMatchForPresence'),
      extractFunctionSource(APP_SRC, 'findLobbyForPresence'),
      'const STALE_PLAY_RECONCILE_GRACE_MS = 10000;',
      extractFunctionSource(APP_SRC, 'resolvePlayerPresence'),
      extractFunctionSource(APP_SRC, 'renderSidebarPlayers'),
      'this.out = { renderSidebarPlayers, sendHubPresence };',
    ].join('\n'),
    ctx
  );

  ctx.out.renderSidebarPlayers();
  assert.equal(state.activeMatchMeta, null, 'stale solo activeMatchMeta cleared on idle self resync');
  assert.equal(state.gameLaunchKind, '');
  assert.deepEqual(sent, [{ t: 'here', at: 'look' }], 'idle self stuck on Playing Solo immediately sends at:look');

  // 2. Source-level lifecycle guards: pagehide closes Web hub WS, pageshow passes event, launch-aborted clears activeMatchMeta, setActiveView('hub') clears stale match meta
  assert.match(APP_SRC, /window\.addEventListener\('pageshow', \(ev\) => \{\s*restoreWebLobbyAfterPlay\(ev\);/);
  assert.match(APP_SRC, /window\.addEventListener\('pagehide', \(\) => teardownOnPageExit\(true\)\)/);
  assert.match(APP_SRC, /if \(isPageHide && !platform\.isElectron\)[\s\S]*disconnectGlobalChat\(\);/);
  const abortIdx = APP_SRC.indexOf("else if (payload.state === 'launch-aborted')");
  assert.ok(abortIdx !== -1);
  const abortBlock = APP_SRC.slice(abortIdx, abortIdx + 450);
  assert.match(abortBlock, /state\.activeMatchMeta = null;/);
  assert.match(abortBlock, /sendHubPresence\(true\);/);
});

test('#781 Electron scorecard hold lifecycle: opens kind:game keyOnly client on match-over, retries on rejoin/MatchRunning, drops on Back to Lobby, leaves on Back to Ants & Uncles', () => {
  const created = [];
  const timers = [];
  class FakeHoldClient {
    constructor(opts) {
      this.opts = opts;
      this.handlers = {};
      this.connected = false;
      this.dropped = false;
      this.left = false;
      created.push(this);
    }
    on(ev, fn) { (this.handlers[ev] = this.handlers[ev] || []).push(fn); return this; }
    emit(ev, data) { for (const fn of (this.handlers[ev] || []).slice()) fn(data); }
    connect() { this.connected = true; }
    drop() { this.dropped = true; }
    leave() { this.left = true; }
  }
  const state = {
    moderated: false,
    gameRunning: true,
    gameOnScorecard: true,
    lobbyClient: null,
    scorecardHoldClient: null,
    scorecardHoldRetryTimer: null,
    scorecardHoldSeq: 0,
    activeMatchMeta: { pub: true, solo: false, map: 'TREASURE.LVL', slot: 3, n: 1 },
    settings: { serverUrl: 'https://beta.playants.org' },
    lobby: {
      lastMatchReturn: { mode: 'online', code: 'room-3', seatKey: 'ab'.repeat(16), wsPath: '/ws/s1' },
    },
  };
  let presenceUpdates = 0;
  let polls = 0;
  const ctx = vm.createContext({
    state,
    window: {
      AntsLobbyNet: {
        LobbyClient: FakeHoldClient,
        REJECT: { MatchRunning: 3, NoSuchRoom: 6 },
        bytesOfHex: (h) => new Uint8Array(16).fill(h ? 0xab : 0),
      },
    },
    setTimeout: (fn, ms) => { timers.push({ fn, ms }); return timers.length; },
    clearTimeout: () => {},
    toGameWsUrl: (base, ws) => `wss://beta.playants.org${ws}`,
    getActivePlayDisplayName: () => 'SoloAce',
    getLocalPlatformByte: () => 1,
    validHubMapFile: (m) => m,
    sendHubPresence: () => { presenceUpdates++; },
    pollHubState: () => { polls++; },
  });
  vm.runInContext(
    [
      extractFunctionSource(APP_SRC, 'clearScorecardHold'),
      extractFunctionSource(APP_SRC, 'startScorecardHold'),
    ].join('\n'),
    ctx
  );

  ctx.startScorecardHold('room-3');
  assert.equal(created.length, 1);
  assert.equal(created[0].opts.kind, 'game');
  assert.equal(created[0].opts.keyOnly, true);
  assert.equal(created[0].opts.code, 'room-3');
  assert.equal(created[0].opts.url, 'wss://beta.playants.org/ws/s1');

  // Rejoin Welcome (server still finishing match) drops quietly and retries after 600ms
  created[0].emit('welcome', { seat: 0, rejoin: true });
  assert.equal(created[0].dropped, true);
  assert.equal(created[0].left, false);
  assert.equal(timers.length, 1);
  assert.equal(timers[0].ms, 600);
  timers.shift().fn();
  assert.equal(created.length, 2);

  // MatchRunning refusal also retries
  created[1].emit('refused', { reason: 3 });
  assert.equal(timers.length, 1);
  timers.shift().fn();
  assert.equal(created.length, 3);

  // Room event refreshes presence & hub poll
  created[2].emit('room', { isPublic: true, map: 'ISLANDS.LVL' });
  assert.equal(state.activeMatchMeta.map, 'ISLANDS.LVL');
  assert.equal(presenceUpdates, 1);
  assert.equal(polls, 1);

  // Back to Lobby calls clearScorecardHold('drop') (NO Leave!)
  ctx.clearScorecardHold('drop');
  assert.equal(created[2].dropped, true);
  assert.equal(created[2].left, false);
  assert.equal(state.scorecardHoldClient, null);

  // Back to Ants & Uncles calls clearScorecardHold('leave') (sends Leave!)
  ctx.startScorecardHold('room-3');
  assert.equal(created.length, 4);
  ctx.clearScorecardHold('leave');
  assert.equal(created[3].left, true);
  assert.equal(created[3].dropped, false);
});

test('#781: reconcileStartingBridgeLobbies prevents solo room start-transition flicker across /lobbies vs /live polls', () => {
  const state = {
    hub: { startingBridge: new Map() },
  };
  const ctx = vm.createContext({
    state,
    STARTING_BRIDGE_GRACE_MS: 3500,
    STARTING_BRIDGE_REPOLL_MS: 750,
    VANISH_VERIFY_GRACE_MS: 1200,
    VANISH_VERIFY_REPOLL_MS: 1250,
    parseRoomSlotSafe: (c) => {
      const m = /^room-(\d+)$/i.exec(String(c || ''));
      return m ? Number(m[1]) : 0;
    },
  });
  vm.runInContext(
    [
      extractFunctionSource(APP_SRC, 'startingBridgeKeyOf'),
      extractFunctionSource(APP_SRC, 'reconcileStartingBridgeLobbies'),
    ].join('\n'),
    ctx
  );

  const startingSolo = { code: 'room-1', slot: 1, host: 'dAwGy', map: 'TREASURE.LVL', people: 1, bots: 0, free: 0, size: 1, starting: true };
  // Poll 1: /lobbies reports starting:true, /live is empty -> caches starting room
  const p1 = ctx.reconcileStartingBridgeLobbies([startingSolo], [], 1000, true);
  assert.equal(p1.lobbies.length, 1);
  assert.equal(p1.bridged, false);

  // Stale cached /lobbies row (starting:false) shortly after starting does NOT downgrade a freshly cached starting entry
  ctx.reconcileStartingBridgeLobbies([{ ...startingSolo, starting: false }], [], 1300, true);

  // Poll 2 (1.2s later): /lobbies dropped room on begin_match while /live still returns cached [] -> bridged seamlessly!
  const p2 = ctx.reconcileStartingBridgeLobbies([], [], 2200, true);
  assert.equal(p2.lobbies.length, 1);
  assert.equal(p2.lobbies[0].code, 'room-1');
  assert.equal(p2.lobbies[0].starting, true);
  assert.equal(p2.bridged, true);
  assert.equal(p2.repollMs, 750);

  // Poll 3 (2.0s later): /live now returns slot 1 -> bridge clears immediately so IN MATCH takes over without duplication
  const p3 = ctx.reconcileStartingBridgeLobbies([], [{ id: 'TREASURE-20261230-150000Z', slot: 1, map: 'TREASURE.LVL' }], 3000, true);
  assert.equal(p3.lobbies.length, 0);
  assert.equal(p3.bridged, false);
  assert.equal(state.hub.startingBridge.size, 0);

  // Fast solo start where observer never even saw starting:true before begin_match() + stale 1s /live cache:
  const openSolo = { code: 'room-2', slot: 2, host: 'dAwGy', map: 'TREASURE.LVL', people: 1, bots: 0, free: 3, size: 4, starting: false };
  ctx.reconcileStartingBridgeLobbies([openSolo], [], 5000, true);
  const pFast = ctx.reconcileStartingBridgeLobbies([], [], 6500, true);
  assert.equal(pFast.lobbies.length, 1);
  assert.equal(pFast.lobbies[0].slot, 2);
  assert.equal(pFast.lobbies[0].starting, false, 'waiting-room vanish hold must not flash a false STARTING badge');
  assert.equal(pFast.bridged, true);
  assert.equal(pFast.repollMs, 1250);
  // Once /live cache refreshes at +1.25s, slot 2 flips cleanly to IN MATCH
  const pLive = ctx.reconcileStartingBridgeLobbies([], [{ id: 'TREASURE-20261230-150010Z', slot: 2, map: 'TREASURE.LVL' }], 7750, true);
  assert.equal(pLive.lobbies.length, 0);
  assert.equal(state.hub.startingBridge.size, 0);

  // Genuine room close (not starting): clears on the single verify repoll (+1250ms >= VANISH_VERIFY_GRACE_MS)
  ctx.reconcileStartingBridgeLobbies([openSolo], [], 9000, true);
  ctx.reconcileStartingBridgeLobbies([], [], 10000, true);
  const pGone = ctx.reconcileStartingBridgeLobbies([], [], 11250, true);
  assert.equal(pGone.lobbies.length, 0);
  assert.equal(pGone.bridged, false);
  assert.equal(state.hub.startingBridge.size, 0);

  // Aborted start: if /live never arrives, starting bridge expires cleanly after STARTING_BRIDGE_GRACE_MS (3500ms)
  ctx.reconcileStartingBridgeLobbies([startingSolo], [], 15000, true);
  const p4 = ctx.reconcileStartingBridgeLobbies([], [], 18600, true);
  assert.equal(p4.lobbies.length, 0);
  assert.equal(p4.bridged, false);
  assert.equal(state.hub.startingBridge.size, 0);
});
