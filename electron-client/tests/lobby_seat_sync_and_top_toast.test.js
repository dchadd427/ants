'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const APP_JS_PATH = path.join(CLIENT_DIR, 'renderer', 'app.js');
const INDEX_HTML_PATH = path.join(CLIENT_DIR, 'renderer', 'index.html');
const STYLES_CSS_PATH = path.join(CLIENT_DIR, 'renderer', 'styles.css');

const APP_SRC = fs.readFileSync(APP_JS_PATH, 'utf8');
const INDEX_HTML = fs.readFileSync(INDEX_HTML_PATH, 'utf8');
const STYLES_CSS = fs.readFileSync(STYLES_CSS_PATH, 'utf8');
const lobbyTeams = require('../src/lobby_teams');
const lobbyPool = require('../src/lobby_pool');

function extractFunctionSource(src, fnName) {
  const asyncMarker = `async function ${fnName}(`;
  const syncMarker = `function ${fnName}(`;
  let start = src.indexOf(asyncMarker);
  if (start === -1) start = src.indexOf(syncMarker);
  assert.ok(start !== -1, `Expected to find function ${fnName} in app.js`);
  const openParen = src.indexOf('(', start);
  let pDepth = 0;
  let parenEnd = -1;
  for (let i = openParen; i < src.length; i++) {
    if (src[i] === '(') pDepth++;
    else if (src[i] === ')') {
      pDepth--;
      if (pDepth === 0) { parenEnd = i; break; }
    }
  }
  const braceStart = src.indexOf('{', parenEnd);
  let depth = 0;
  for (let i = braceStart; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') depth++;
    else if (ch === '}') {
      depth--;
      if (depth === 0) return src.slice(start, i + 1);
    }
  }
  throw new Error(`Unterminated function ${fnName}`);
}

class FakeElement {
  constructor(tag, className = '', text = '') {
    this.tagName = tag.toUpperCase();
    this._className = className;
    this.textContent = text;
    this.title = '';
    this.value = '';
    this.disabled = false;
    this.type = '';
    this.selected = false;
    this.dataset = {};
    this.attrs = {};
    this.style = {
      setProperty: (k, v) => { this.style[k] = v; },
      removeProperty: (k) => { delete this.style[k]; },
    };
    this.children = [];
    this.parentNode = null;
    this.listeners = {};
    this.offsetWidth = 100;
    this.classList = {
      contains: (c) => this._classList().includes(c),
      add: (...cs) => {
        const cur = this._classList();
        for (const c of cs) if (c && !cur.includes(c)) cur.push(c);
        this._className = cur.join(' ');
      },
      remove: (...cs) => {
        this._className = this._classList().filter((c) => !cs.includes(c)).join(' ');
      },
      toggle: (c, force) => {
        const cur = this._classList();
        const has = cur.includes(c);
        const on = force === undefined ? !has : Boolean(force);
        if (on && !has) cur.push(c);
        if (!on && has) cur.splice(cur.indexOf(c), 1);
        this._className = cur.join(' ');
      },
    };
  }
  _classList() {
    return String(this._className || '').split(/\s+/).filter(Boolean);
  }
  get className() {
    return this._className;
  }
  set className(v) {
    this._className = String(v || '');
  }
  get firstChild() {
    return this.children[0] || null;
  }
  setAttribute(k, v) {
    this.attrs[k] = String(v);
  }
  getAttribute(k) {
    return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null;
  }
  removeAttribute(k) {
    delete this.attrs[k];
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
    return child;
  }
  replaceChild(newChild, oldChild) {
    const idx = this.children.indexOf(oldChild);
    if (idx === -1) throw new Error('Old child not found');
    if (newChild.parentNode) newChild.parentNode.removeChild(newChild);
    oldChild.parentNode = null;
    newChild.parentNode = this;
    this.children[idx] = newChild;
    return oldChild;
  }
  contains(node) {
    if (node === this) return true;
    for (const c of this.children) {
      if (typeof c.contains === 'function' && c.contains(node)) return true;
    }
    return false;
  }
  addEventListener(type, fn) {
    if (!this.listeners[type]) this.listeners[type] = [];
    this.listeners[type].push(fn);
  }
  removeEventListener(type, fn) {
    if (!this.listeners[type]) return;
    this.listeners[type] = this.listeners[type].filter((f) => f !== fn);
  }
  remove() { this.parentNode?.removeChild(this); }
  dispatch(type, ev = {}) {
    const list = (this.listeners[type] || []).slice();
    for (const fn of list) fn({ target: this, stopPropagation() {}, preventDefault() {}, ...ev });
  }
  _matchesSimple(sel) {
    if (sel === 'select.ui-select') return this.tagName === 'SELECT' && this.classList.contains('ui-select');
    if (sel === 'option[value="you"]') return this.tagName === 'OPTION' && this.value === 'you';
    if (sel.startsWith('.')) return this.classList.contains(sel.slice(1));
    return this.tagName === sel.toUpperCase();
  }
  querySelector(sel) {
    for (const c of this.children) {
      if (c._matchesSimple(sel)) return c;
      const found = c.querySelector(sel);
      if (found) return found;
    }
    return null;
  }
}

function createFakeClock() {
  let now = 50000;
  let nextId = 1;
  const timers = new Map();
  return {
    now: () => now,
    setTimeout: (fn, ms) => {
      const id = nextId++;
      timers.set(id, { id, fn, at: now + Math.max(0, Number(ms) || 0) });
      return id;
    },
    clearTimeout: (id) => { timers.delete(id); },
    advance: (ms) => {
      const target = now + ms;
      while (true) {
        let pick = null;
        for (const t of timers.values()) {
          if (t.at <= target && (!pick || t.at < pick.at || (t.at === pick.at && t.id < pick.id))) {
            pick = t;
          }
        }
        if (!pick) break;
        now = pick.at;
        timers.delete(pick.id);
        pick.fn();
      }
      now = target;
    },
    pendingCount: () => timers.size,
  };
}

function makeLobbyHarness(opts = {}) {
  const clock = createFakeClock();
  const seatGrid = new FakeElement('div', 'seat-grid');
  const seatSummaryNote = new FakeElement('span', 'seat-summary-note');
  const toastContainer = new FakeElement('div', 'toast-container');
  const roomChatSub = new FakeElement('span', 'chat-sub');
  const domNodes = {
    seatGrid,
    seatSummaryNote,
    toastContainer,
    roomChatSub,
  };
  const doc = {
    body: new FakeElement('body'),
    activeElement: null,
    createTextNode: (t) => new FakeElement('#text', '', String(t)),
  };

  const setPlanCalls = [];
  const startCalls = [];
  const moveCalls = [];
  const toasts = [];
  let setPlanReturn = true;

  const NET = {
    SLOT: { Empty: 0, Host: 1, Client: 2, Bot: 3 },
    PLAN: { Open: 0, Easy: 1, Medium: 2, Hard: 3, Nobody: 4 },
    REJECT: { Full: 1, VersionMismatch: 2, MatchRunning: 3, Kicked: 4, BadRequest: 5, NoSuchRoom: 6, Superseded: 9 },
    LIGHTING_NAMES: ['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow'],
    validMapName: (m) => typeof m === 'string' && /\.lvl$/i.test(m),
    validSeatTeams: (st) => lobbyTeams.validSeatTeams(st),
    mustReady: () => false,
    waitingFor: () => [],
    hexOf: () => 'ab'.repeat(16),
    bytesOfHex: () => new Uint8Array(16).fill(0xab),
  };

  class FakeLobbyClient {
    constructor(cfg) {
      this.cfg = cfg;
      this.code = cfg.code;
      this.handlers = {};
      this.status = 'idle';
      this.room = null;
      this.seat = 0;
      this.keyBytes = new Uint8Array(16).fill(0xcd);
      this.publicCalls = [];
      this.planCalls = [];
      this.started = 0;
      this.connected = false;
      this.dropped = false;
      this.left = false;
      createdClients.push(this);
    }
    on(ev, fn) { (this.handlers[ev] = this.handlers[ev] || []).push(fn); }
    emit(ev, data) { (this.handlers[ev] || []).forEach((fn) => fn(data)); }
    connect() { this.connected = true; }
    canAct() { return this.status === 'online' && Boolean(this.room); }
    isLeader() { return Boolean(this.room && this.room.you !== 255 && this.room.leader === this.room.you); }
    guardNow() { return 12345; }
    setPublic(v) { this.publicCalls.push(v); return true; }
    setPlan(plan) {
      this.planCalls.push(plan);
      setPlanCalls.push(plan);
      return typeof setPlanReturn === 'function' ? setPlanReturn(plan) : setPlanReturn;
    }
    move(from, to, guard) {
      moveCalls.push({ from, to, guard });
      return true;
    }
    start() {
      this.started++;
      startCalls.push(this.room ? this.room.plan.slice() : null);
      return true;
    }
    rejoinEntry() { return null; }
    drop() { this.dropped = true; this.status = 'closed'; }
    leave() { this.left = true; this.status = 'closed'; }
  }
  NET.LobbyClient = FakeLobbyClient;
  const createdClients = [];

  const SEAT_META = [
    { index: 0, cls: 'green', swatch: 'g', name: 'Green Colony', shortName: 'Green', hex: '#22c55e' },
    { index: 1, cls: 'red', swatch: 'r', name: 'Red Colony', shortName: 'Red', hex: '#ef4444' },
    { index: 2, cls: 'blue', swatch: 'b', name: 'Blue Colony', shortName: 'Blue', hex: '#3b82f6' },
    { index: 3, cls: 'black', swatch: 'k', name: 'Black Colony', shortName: 'Black', hex: '#6b7280' },
  ];

  const state = {
    activeView: 'lobby',
    gameRunning: false,
    gameLaunching: false,
    gameLaunchKind: '',
    activeMatchMeta: null,
    myPingMs: 24,
    wsConnected: true,
    wsAuthenticated: false,
    lobbyConnectSeq: 0,
    lobbyClient: null,
    planSyncTimer: null,
    toastTimer: null,
    toastFadeTimer: null,
    wsChatStatusMode: 'connecting',
    settings: { serverUrl: 'https://play.playants.org' },
    colorPopover: { el: null },
    maps: [{ file: 'TREASURE.LVL', name: 'TREASURE.LVL', online: true }],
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
      countdown: 10,
      selectedMapName: 'TREASURE.LVL',
      seats: opts.seats || [{ role: 'you', isLeader: true }, { role: 'bot-hard' }, { role: 'bot-hard' }, { role: 'bot-hard' }],
      customColors: ['', '', '', ''],
      chatLines: [],
      connected: Boolean(opts.connected),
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
      pendingPlan: null,
      startAfterPlanSync: false,
    },
  };

  const sandbox = {
    Date: { now: () => clock.now() },
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    Promise,
    Uint8Array,
    Array,
    document: doc,
    window: {
      AntsLobbyNet: NET,
      AntsLobbyTeams: lobbyTeams,
      AntsLobbyPool: lobbyPool,
    },
    platform: {
      isElectron: false,
      normalizeServerUrl: (u) => u,
    },
    SEAT_META,
    state,
    chatPlusCtrl: opts.chatPlusCtrl || null,
    $: (id) => domNodes[id] || new FakeElement('div'),
    el: (tag, cls, text) => new FakeElement(tag, cls, text),
    clearNode: (n) => { while (n.children.length > 0) n.removeChild(n.children[0]); },
    getActivePlayDisplayName: () => 'Alice',
    getActivePlayerName: () => 'Alice',
    getSeatColonyName: (idx) => SEAT_META[idx].name,
    getSeatColorShortName: (idx) => SEAT_META[idx].shortName,
    sanitizeCustomColorHex: (c) => (typeof c === 'string' && /^[0-9a-f]{6}$/i.test(c) ? c.toLowerCase() : ''),
    normalizePingMs: (v) => (typeof v === 'number' && v >= 0 && v < 60000 ? v : null),
    lookupHubPlayerPing: () => null,
    buildPingBars: () => ({ node: new FakeElement('span', 'ping-bars'), tooltip: 'Ping: 24 ms' }),
    buildSeatColorControlBar: () => new FakeElement('div', 'seat-color-bar'),
    applySeatCardAccentStyle: () => {},
    appendNameWithTagSafe: (node, name) => { node.textContent = name; },
    closeColorPopover: () => {},
    closeMapPickerModal: () => {},
    renderCustomTeamsBar: () => {},
    updateLaunchSummary: () => {},
    renderLobbyView: () => { sandbox.out.renderSeatCards(); },
    syncActiveRoomBar: () => {},
    renderSidebarPlayers: () => {},
    sendHubPresence: () => {},
    pollHubState: () => {},
    sendRoomColorsSync: () => {},
    broadcastRoomColors: () => {},
    appendRoomChatLine: () => {},
    stopLobbyPassRefreshTimer: () => {},
    startLobbyPassRefreshTimer: () => {},
    clearLobbyReturnRetryTimer: () => {
      if (state.lobby.returnRetryTimer) {
        clock.clearTimeout(state.lobby.returnRetryTimer);
        state.lobby.returnRetryTimer = null;
      }
    },
    parseRoomSlotSafe: (c) => lobbyPool.parseRoomSlot(c),
    roomCodeForSlotSafe: (slot, priv) => lobbyPool.roomCodeForSlot(slot, priv),
    toGameWsUrl: (_u, p) => `wss://play.playants.org${p || '/ws'}`,
    getLocalPlatformByte: () => 0x11,
    findMapInCatalog: (m) => ({ file: m, name: m }),
    showToast: (msg, isErr) => toasts.push({ msg, isErr: Boolean(isErr) }),
    setActiveView: (v) => { state.activeView = v; },
    captureLobbyReturnSnapshot: (mode, code, key) => ({ mode, code, seatKey: key, seats: state.lobby.seats.map((s) => ({ ...s })) }),
    createDefaultSeats: () => [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
    handleSeatTeamToggle: () => {},
    toggleGuestReady: () => {},
    validHubMapFile: (m) => m,
    buildCommonDisplayLaunchOpts: () => ({}),
    formatMapLabel: (m) => m,
    sendCustomPresence: () => {},
    updateProfileHeader: () => {},
    updateChatDockVisibility: () => {},
    updateMobileTabLabels: () => {},
  };

  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'buildPlanKindsFromSeats'),
      extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
      extractFunctionSource(APP_SRC, 'getTeamsApi'),
      extractFunctionSource(APP_SRC, 'getActiveSeatIndices'),
      extractFunctionSource(APP_SRC, 'sanitizeRoomTitleSafe'),
      extractFunctionSource(APP_SRC, 'maskLobbySeatTeams'),
      extractFunctionSource(APP_SRC, 'disconnectLobbyClient'),
      extractFunctionSource(APP_SRC, 'pushLobbyPlan'),
      extractFunctionSource(APP_SRC, 'applyServerRoomToState'),
      extractFunctionSource(APP_SRC, 'restoreWebLobbyAfterPlay'),
      extractFunctionSource(APP_SRC, 'handleReturnToHeldRoom'),
      extractFunctionSource(APP_SRC, 'clearWebReturn'),
      extractFunctionSource(APP_SRC, 'connectLobbyClient'),
      extractFunctionSource(APP_SRC, 'swapCustomColors'),
      extractFunctionSource(APP_SRC, 'swapPendingPlanSeats'),
      extractFunctionSource(APP_SRC, 'renderSeatCards'),
      extractFunctionSource(APP_SRC, 'launchFromLobby'),
      'this.out = { restoreWebLobbyAfterPlay, handleReturnToHeldRoom, disconnectLobbyClient, pushLobbyPlan, applyServerRoomToState, connectLobbyClient, renderSeatCards, launchFromLobby };',
    ].join('\n'),
    sandbox
  );

  return {
    clock,
    doc,
    domNodes,
    state,
    NET,
    createdClients,
    setPlanCalls,
    startCalls,
    moveCalls,
    toasts,
    sandbox,
    platform: sandbox.platform,
    setPlanReturnValue: (v) => { setPlanReturn = v; },
    out: sandbox.out,
  };
}

function makeRoomMsg({
  isPublic = true,
  starting = false,
  leader = 0,
  you = 0,
  plan = [0, 3, 3, 3],
  map = 'TREASURE.LVL',
  mode = 0,
  seatTeams = 0,
  title = '',
  lighting = 0,
  customColors = ['', '', '', ''],
  slots = null,
} = {}) {
  return {
    isPublic,
    starting,
    leader,
    you,
    inGame: 0,
    ready: 0,
    mode,
    seatTeams,
    map,
    title,
    lighting,
    customColors,
    plan: plan.slice(),
    slots: slots || [
      { state: 2, name: 'Alice', rtt: 22, platform: 0x11 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
    ],
  };
}

test('Issue #101 (Live Repro): changing a focused seat <select> updates badge & header immediately without blur or DOM loss', () => {
  const h = makeLobbyHarness({ connected: true });
  const client = new h.NET.LobbyClient({ code: 'room-1' });
  client.status = 'online';
  client.room = makeRoomMsg({ plan: [0, 3, 3, 3] });
  h.state.lobbyClient = client;
  h.state.lobby.serverRoom = client.room;

  h.out.renderSeatCards();
  assert.equal(h.domNodes.seatSummaryNote.textContent, '1 Human · 3 Bots');

  const redCard = h.domNodes.seatGrid.children[1];
  const redSelect = redCard.querySelector('select.ui-select');
  assert.equal(redSelect.value, 'bot-hard');
  assert.equal(redCard.querySelector('.seat-status-badge').textContent, 'Bot · Hard');

  // Simulate user clicking RED COLONY dropdown -> element has focus when change fires
  h.doc.activeElement = redSelect;
  redSelect.value = 'open';
  redSelect.dispatch('change');

  // MUST stay the exact same <select> node, and badge + header MUST update immediately BEFORE blur!
  assert.equal(h.domNodes.seatGrid.children[1].querySelector('select.ui-select'), redSelect, 'focused <select> node must be preserved in place');
  assert.equal(redSelect.value, 'open');
  assert.equal(h.domNodes.seatGrid.children[1].querySelector('.seat-status-badge').textContent, 'Open', 'badge must update immediately on change while focused');
  assert.equal(h.domNodes.seatSummaryNote.textContent, '1 Human · 2 Bots · 1 Open', 'summary header must update immediately on change while focused');
  assert.equal(h.setPlanCalls.length, 1);
  assert.deepEqual([...h.setPlanCalls[0].kinds], [0, 0, 3, 3]);
});

test('Issue #101 (Stale Closure Fix): background server room tick while <select> is open never causes change to mutate dead seat object', () => {
  const h = makeLobbyHarness({
    connected: true,
    seats: [{ role: 'you', isLeader: true }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
  });
  const client = new h.NET.LobbyClient({ code: 'room-1' });
  client.status = 'online';
  client.room = makeRoomMsg({ plan: [0, 0, 0, 0] });
  h.state.lobbyClient = client;
  h.state.lobby.serverRoom = client.room;

  h.out.renderSeatCards();
  const redSelect = h.domNodes.seatGrid.children[1].querySelector('select.ui-select');
  assert.equal(redSelect.value, 'open');

  // User opens dropdown (focused). Meanwhile, a periodic RTT room message replaces state.lobby.seats!
  h.doc.activeElement = redSelect;
  h.out.applyServerRoomToState(makeRoomMsg({ plan: [0, 0, 0, 0] }));
  h.out.renderSeatCards();
  assert.equal(h.domNodes.seatGrid.children[1].querySelector('select.ui-select'), redSelect, 'dropdown node preserved across room update');

  // User now picks Bot (Hard) on that preserved <select>
  redSelect.value = 'bot-hard';
  redSelect.dispatch('change');

  assert.equal(h.state.lobby.seats[1].role, 'bot-hard', 'change listener must write to LIVE state.lobby.seats[1]');
  assert.equal(h.setPlanCalls.length, 1);
  assert.deepEqual([...h.setPlanCalls[0].kinds], [0, 3, 0, 0], 'pushLobbyPlan must send the newly chosen bot role');
  assert.equal(h.domNodes.seatGrid.children[1].querySelector('.seat-status-badge').textContent, 'Bot · Hard');
  assert.equal(h.domNodes.seatSummaryNote.textContent, '1 Human · 1 Bot · 2 Open');
});

test('Issue #101 (Race & Rate Limit): stale server room echoes never clobber in-flight 3-bot edits and START flushes queued plan first', async () => {
  const h = makeLobbyHarness({
    connected: true,
    seats: [{ role: 'you', isLeader: true }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
  });
  const client = new h.NET.LobbyClient({ code: 'room-1' });
  client.status = 'online';
  client.room = makeRoomMsg({ plan: [0, 0, 0, 0] });
  h.state.lobbyClient = client;
  h.state.lobby.serverRoom = client.room;

  h.out.renderSeatCards();

  // Rapidly set Red -> Hard (sent), Blue -> Medium (sent), Black -> Easy (rate limited!)
  const redSel = h.domNodes.seatGrid.children[1].querySelector('select.ui-select');
  redSel.value = 'bot-hard';
  redSel.dispatch('change');

  const blueSel = h.domNodes.seatGrid.children[2].querySelector('select.ui-select');
  blueSel.value = 'bot-medium';
  blueSel.dispatch('change');

  h.setPlanReturnValue(false); // simulate rate limit on 3rd rapid change
  const blackSel = h.domNodes.seatGrid.children[3].querySelector('select.ui-select');
  blackSel.value = 'bot-easy';
  blackSel.dispatch('change');
  assert.equal(h.state.lobby.pendingPlan.needsSend, true);

  // Stale server echo from Plan #1 arrives (only 1 bot!) before the 360ms retry timer fires
  h.out.applyServerRoomToState(makeRoomMsg({ plan: [0, 3, 0, 0] }));
  h.out.renderSeatCards();

  // All 3 bots MUST remain intact (NOT snapped back to 1 bot!)
  assert.deepEqual([...h.state.lobby.seats].map((s) => s.role), ['you', 'bot-hard', 'bot-medium', 'bot-easy']);
  assert.equal(h.domNodes.seatSummaryNote.textContent, '1 Human · 3 Bots');

  // Leader clicks START GAME while rate-limited plan is still queued -> must defer start until plan flushes!
  await h.out.launchFromLobby();
  assert.equal(h.startCalls.length, 0, 'must not start match with stale server plan while needsSend is true');
  assert.equal(h.state.lobby.startAfterPlanSync, true);

  // Budget refills, 360ms timer fires -> sends FULL 3-bot plan AND automatically calls start()!
  h.setPlanReturnValue(true);
  h.clock.advance(400);
  const lastPlan = h.setPlanCalls[h.setPlanCalls.length - 1];
  assert.deepEqual([...lastPlan.kinds], [0, 3, 2, 1], 'retry must push full 3-bot plan');
  assert.equal(h.startCalls.length, 1, 'start() must run automatically once queued plan flushes');

  // Server echoes matching 3-bot room -> pendingPlan clears cleanly
  h.out.applyServerRoomToState(makeRoomMsg({ plan: [0, 3, 2, 1] }));
  assert.equal(h.state.lobby.pendingPlan, null);

  // If a human player later joins seat 3 while leader has a pending bot edit, human slot always takes precedence
  h.state.lobby.seats[3] = { role: 'bot-hard' };
  h.out.pushLobbyPlan();
  h.out.applyServerRoomToState(makeRoomMsg({
    plan: [0, 3, 2, 0],
    slots: [
      { state: 2, name: 'Alice', rtt: 22, platform: 0x11 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 2, name: 'Bob', rtt: 35, platform: 0x11 },
    ],
  }));
  assert.equal(h.state.lobby.seats[3].role, 'human');
  assert.equal(h.state.lobby.seats[3].name, 'Bob');
  assert.equal(h.state.lobby.pendingPlan, null);
});

test('solo host starts the server plan even before bot seats render', async () => {
  const h = makeLobbyHarness({ connected: false });
  await h.out.connectLobbyClient({ code: 'room-1', visibility: 'public', isJoining: false });
  const client = h.createdClients[0];
  client.status = 'online';
  client.room = h.state.lobby.serverRoom = makeRoomMsg({ plan: [0, 2, 0, 0] });
  h.state.lobby.seats = [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }];
  await h.out.launchFromLobby();
  assert.equal(client.started, 1);
  assert.equal(client.left, false);
});

test('Issue #101 (Rematch Return): returning to reopened 3-bot lobby never overwrites server plan with default seats', async () => {
  // 1. Reopened room on server (created: false) with 3 bots, isPublic: false, while local client starts with default seats & visibility 'public'
  const h = makeLobbyHarness({
    connected: false,
    seats: [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
  });
  h.state.lobby.visibility = 'public';
  await h.out.connectLobbyClient({
    code: 'room-1',
    visibility: 'public',
    isJoining: false,
    seatKey: 'ab'.repeat(16),
    returningFromMatch: true,
    allowRetry: true,
  });
  const c1 = h.createdClients[0];
  c1.status = 'online';
  c1.emit('welcome', { seat: 0, created: false, rejoin: false });
  c1.room = makeRoomMsg({ isPublic: false, plan: [0, 3, 2, 1] });
  c1.emit('room', c1.room);

  // Server's preserved 3 bots MUST be hydrated, public visibility recovered, and pushLobbyPlan MUST NOT clobber server plan!
  assert.deepEqual([...h.state.lobby.seats].map((s) => s.role), ['you', 'bot-hard', 'bot-medium', 'bot-easy']);
  assert.deepEqual([...c1.publicCalls], [true]);
  assert.equal(c1.planCalls.length, 0, 'reopened room must NEVER have its preserved 3-bot plan overwritten by pushLobbyPlan()');

  // 2. Recreated room on server (created: true) when Electron restored 3-bot snapshot after room expired:
  // initial empty room broadcast MUST NOT wipe restored 3-bot seats before server echoes our pushLobbyPlan!
  const h2 = makeLobbyHarness({
    connected: false,
    seats: [{ role: 'you' }, { role: 'bot-hard' }, { role: 'bot-hard' }, { role: 'bot-hard' }],
  });
  await h2.out.connectLobbyClient({
    code: 'room-2',
    visibility: 'public',
    isJoining: false,
    returningFromMatch: true,
  });
  const c2 = h2.createdClients[0];
  c2.status = 'online';
  c2.emit('welcome', { seat: 0, created: true });
  c2.room = makeRoomMsg({ isPublic: false, plan: [0, 0, 0, 0] });
  c2.emit('room', c2.room);

  assert.equal(c2.planCalls.length, 1);
  assert.deepEqual([...c2.planCalls[0].kinds], [0, 3, 3, 3], 'recreated room pushes restored 3-bot snapshot');
  assert.deepEqual([...h2.state.lobby.seats].map((s) => s.role), ['you', 'bot-hard', 'bot-hard', 'bot-hard'], 'initial empty creation room must not wipe restored 3 bots');

  // 3. Web/Electron returningFromMatch receiving REJECT.MatchRunning preserves isJoining AND wsPath across retries,
  // and keeps START GAME disabled / blocks accidental offline-solo fallback during reconnect (Issue #476)!
  const h3 = makeLobbyHarness({ connected: false });
  h3.state.activeView = 'lobby';
  let held = JSON.stringify({ c: 'room-3', k: 'ef'.repeat(16) });
  h3.sandbox.window.sessionStorage = {
    getItem: () => held,
    removeItem: () => { held = null; },
  };
  await h3.out.connectLobbyClient({
    code: 'room-3',
    visibility: 'invite',
    isJoining: true,
    seatKey: 'ef'.repeat(16),
    wsPath: '/ws/s2',
    returningFromMatch: true,
    allowRetry: true,
  });
  assert.equal(h3.createdClients.length, 1);
  assert.equal(h3.createdClients[0].cfg.keyOnly, true);
  assert.equal(h3.createdClients[0].cfg.join, true);
  assert.match(h3.createdClients[0].cfg.url, /\/ws\/s2$/);
  h3.createdClients[0].emit('refused', { reason: h3.NET.REJECT.MatchRunning });
  assert.equal(h3.state.lobby.connecting, true, 'connecting stays true during 900ms MatchRunning retry so START GAME cannot misfire offline solo');
  h3.clock.advance(950);
  assert.equal(h3.createdClients.length, 2, 'MatchRunning retry reconnects after 900ms');
  assert.equal(h3.createdClients[1].cfg.join, true, 'retry must preserve isJoining: true so Web handoff never creates an empty room');
  assert.match(h3.createdClients[1].cfg.url, /\/ws\/s2$/, 'retry must preserve shard wsPath');
  h3.createdClients[1].emit('refused', { reason: h3.NET.REJECT.NoSuchRoom });
  h3.clock.advance(950);
  assert.deepEqual(h3.createdClients[2].cfg.key, h3.createdClients[0].cfg.key);
  assert.equal(h3.createdClients[2].cfg.keyOnly, true);
  assert.equal(h3.createdClients[2].cfg.join, true);
  assert.ok(held);
  h3.createdClients[2].emit('welcome', { seat: 0, created: false });
  assert.equal(held, null);
});

test('Issue #476 & #101: host handover of a public room-12 keeps room-12 public (never rotates to p12-<rand>), while a never-public private room-12 still rotates', async () => {
  // 1. Public room-12: Host leaves -> leadership transfers to Alice -> room-12 STAYS public and NEVER rotates to p12-<rand>
  const pub = makeLobbyHarness({
    connected: false,
    seats: [{ role: 'you' }, { role: 'bot-hard' }, { role: 'bot-medium' }, { role: 'open' }],
  });
  pub.state.lobby.roomCode = 'room-12';
  pub.state.lobby.slotNumber = 12;
  pub.state.lobby.visibility = 'public';
  pub.state.lobby.wasEverPublic = true;
  await pub.out.connectLobbyClient({
    code: 'room-12',
    visibility: 'invite',
    isJoining: true,
  });
  const cp = pub.createdClients[0];
  cp.status = 'online';
  cp.emit('welcome', { seat: 0, created: false });
  cp.room = makeRoomMsg({ isPublic: true, leader: 0, you: 0, plan: [0, 3, 2, 0] });
  cp.emit('room', cp.room);
  cp.emit('host', { seat: 0, name: 'Alice', you: true });

  assert.equal(pub.createdClients.length, 1, 'host handover of public room-12 must NEVER disconnect or rotate to private');
  assert.equal(pub.state.lobby.roomCode, 'room-12');
  assert.equal(pub.state.lobby.visibility, 'public');

  // 2. Never-public private room-12 (wasEverPublic = false, isPublic = false): solo host takeover rotates to p12-<rand>
  const h = makeLobbyHarness({
    connected: false,
    seats: [{ role: 'you' }, { role: 'bot-hard' }, { role: 'bot-medium' }, { role: 'open' }],
  });
  h.state.lobby.roomCode = 'room-12';
  h.state.lobby.slotNumber = null;
  h.state.lobby.visibility = 'invite';
  h.state.lobby.wasEverPublic = false;
  await h.out.connectLobbyClient({
    code: 'room-12',
    visibility: 'invite',
    isJoining: true,
  });
  const c1 = h.createdClients[0];
  c1.status = 'online';
  c1.emit('welcome', { seat: 0, created: false });
  c1.room = makeRoomMsg({ isPublic: false, leader: 0, you: 0, plan: [0, 3, 2, 0] });
  c1.emit('room', c1.room);
  c1.emit('host', { seat: 0, name: 'Alice', you: true });

  assert.equal(h.createdClients.length, 2, 'solo host takeover of never-public private room-12 rotates to random private code');
  assert.match(h.state.lobby.roomCode, /^p12-[a-z0-9]{12}$/, 'rotated private room code must preserve slot 12 with 12-char random suffix');
  assert.equal(h.state.lobby.slotNumber, 12);
  assert.deepEqual([...h.state.lobby.seats].map((s) => s.role), ['you', 'bot-hard', 'bot-medium', 'open'], 'seats/bots preserved across private rotation');

  // If another human IS still in room-12, host takeover must NOT auto-disconnect/strand them
  const h2 = makeLobbyHarness({ connected: false });
  h2.state.lobby.roomCode = 'room-12';
  h2.state.lobby.slotNumber = 12;
  await h2.out.connectLobbyClient({ code: 'room-12', visibility: 'invite', isJoining: true });
  const c2 = h2.createdClients[0];
  c2.status = 'online';
  c2.emit('welcome', { seat: 0, created: false });
  c2.room = makeRoomMsg({
    isPublic: false,
    leader: 0,
    you: 0,
    plan: [0, 0, 0, 0],
    slots: [
      { state: 2, name: 'Alice', rtt: 22, platform: 0x11 },
      { state: 2, name: 'Bob', rtt: 30, platform: 0x11 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
    ],
  });
  c2.emit('room', c2.room);
  c2.emit('host', { seat: 0, name: 'Alice', you: true });
  assert.equal(h2.createdClients.length, 1, 'must not strand another human player by auto-rotating room code');
  assert.equal(h2.state.lobby.roomCode, 'room-12');
});

test('Issue #513: one accessible toast region outside navigation and above minimized chat', () => {
  const header = INDEX_HTML.match(/<header class="topnav">([\s\S]*?)<\/header>/)[1];
  assert.doesNotMatch(header, /\bstyle\s*=|id="toastContainer"/);
  const slots = INDEX_HTML.match(/<div id="toastContainer"[^>]*>/g);
  assert.equal(slots.length, 1);
  assert.match(slots[0], /role="region"/);
  assert.match(slots[0], /aria-live="polite"/);
  const pos = INDEX_HTML.indexOf(slots[0]);
  assert.ok(INDEX_HTML.indexOf('id="chatFull"') < pos && pos < INDEX_HTML.indexOf('id="chatCompact"'));
  assert.match(STYLES_CSS, /@media\s*\(prefers-reduced-motion:\s*reduce\)/);
});

test('Issue #96: showToast enforces strictly 1 toast in place, resets dismiss timer, supports click-dismiss, and hides redundant "Connected" label', () => {
  const clock = createFakeClock();
  const toastContainer = new FakeElement('div', 'toast-container');
  const globalChatStatus = new FakeElement('span', 'chat-sub', 'Connecting...');
  const roomChatSub = new FakeElement('span', 'chat-sub hidden');
  const nodes = {
    toastContainer,
    globalChatStatus,
    roomChatSub,
    chatFull: new FakeElement('section'),
    chatCompact: new FakeElement('div'),
    chatResizeHandle: new FakeElement('div'),
    chatTabRoom: new FakeElement('button'),
    chatTabGlobal: new FakeElement('button'),
    globalChatFeed: new FakeElement('div'),
    roomChatFeed: new FakeElement('div'),
    roomChatForm: new FakeElement('form'),
    badgeGlobalUnread: new FakeElement('span'),
    badgeRoomUnread: new FakeElement('span'),
    chatUnreadBadge: new FakeElement('span'),
  };

  const state = {
    activeView: 'hub',
    activeChatTab: 'global',
    chatExpanded: true,
    chatUnread: 0,
    roomChatUnread: 0,
    wsConnected: false,
    wsNextRetryAt: 0,
    wsRetryStatusTimer: null,
    wsChatStatusMode: 'connecting',
    toastTimer: null,
    toastFadeTimer: null,
  };

  const sandbox = {
    Date: { now: () => clock.now() },
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    setInterval: () => 1,
    clearInterval: () => {},
    state,
    $: (id) => nodes[id] || new FakeElement('div'),
    el: (tag, cls, text) => new FakeElement(tag, cls, text),
    syncGlobalChatAuthLock: () => {},
  };

  vm.runInNewContext(
    [
      extractFunctionSource(APP_SRC, 'showToast'),
      extractFunctionSource(APP_SRC, 'clearGlobalChatStatusCountdown'),
      extractFunctionSource(APP_SRC, 'renderGlobalChatStatus'),
      extractFunctionSource(APP_SRC, 'roomChatAvailable'),
      extractFunctionSource(APP_SRC, 'updateChatDockVisibility'),
      'this.out = { showToast, renderGlobalChatStatus, updateChatDockVisibility };',
    ].join('\n'),
    sandbox
  );

  // Rapidly firing 8 toasts (e.g. clicking Random repeatedly) keeps strictly 1 toast in place
  for (let i = 1; i <= 8; i++) {
    sandbox.out.showToast(`Map set to Arena ${i}`);
    assert.equal(toastContainer.children.length, 1, `toast count must remain 1 after call #${i}`);
    assert.equal(toastContainer.children[0].textContent, `Map set to Arena ${i}`);
  }
  const activeToast = toastContainer.children[0];
  assert.equal(activeToast.classList.contains('is-updated'), true);

  // Advance 2500ms (still alive), fire error toast -> resets timer and updates same node in place
  clock.advance(2500);
  sandbox.out.showToast('Room full', true);
  assert.equal(toastContainer.children.length, 1);
  assert.equal(toastContainer.children[0], activeToast);
  assert.equal(activeToast.classList.contains('error'), true);
  assert.equal(activeToast.getAttribute('role'), 'alert');

  // After another 2500ms (< 3400ms from reset), toast MUST still be visible!
  clock.advance(2500);
  assert.equal(toastContainer.children.length, 1, 'timer reset must keep updated toast visible');

  // After remaining 900ms -> enters leaving state; after 220ms fade -> removed cleanly
  clock.advance(900);
  assert.equal(activeToast.classList.contains('is-leaving'), true);
  clock.advance(220);
  assert.equal(toastContainer.children.length, 0, 'toast must be removed after fade transition');

  // Clicking an active toast dismisses it immediately
  sandbox.out.showToast('Settings saved');
  assert.equal(toastContainer.children.length, 1);
  toastContainer.children[0].dispatch('click');
  assert.equal(toastContainer.children.length, 0);

  // Redundant "Connected" text label next to "Ants & Uncles" is hidden when connected
  state.wsConnected = true;
  sandbox.out.renderGlobalChatStatus('connected');
  assert.equal(globalChatStatus.textContent, '');
  assert.equal(globalChatStatus.classList.contains('hidden'), true);

  // Switching chat tabs while connected MUST NOT unhide globalChatStatus
  state.activeView = 'lobby';
  state.activeChatTab = 'room';
  sandbox.out.updateChatDockVisibility();
  assert.equal(globalChatStatus.classList.contains('hidden'), true);
  state.activeChatTab = 'global';
  sandbox.out.updateChatDockVisibility();
  assert.equal(globalChatStatus.classList.contains('hidden'), true);

  // Disconnected / offline / reconnecting states DO show the retryable status indicator
  state.wsConnected = false;
  sandbox.out.renderGlobalChatStatus('offline', clock.now() + 5000);
  assert.equal(globalChatStatus.classList.contains('hidden'), false);
  assert.match(globalChatStatus.textContent, /Offline/);
  assert.equal(globalChatStatus.dataset.retryable, '1');
});

test('Issue #476: returningFromMatch to a public room-1 restores public visibility on host takeover and never rotates to p1-<rand>', async () => {
  const h = makeLobbyHarness({
    connected: false,
    seats: [{ role: 'open' }, { role: 'you' }, { role: 'open' }, { role: 'open' }],
  });
  h.state.lobby.roomCode = 'room-1';
  h.state.lobby.slotNumber = 1;
  h.state.lobby.visibility = 'public';
  await h.out.connectLobbyClient({
    code: 'room-1',
    visibility: 'public',
    isJoining: false,
    seatKey: '11223344556677889900aabbccddeeff',
    returningFromMatch: true,
  });
  const c1 = h.createdClients[0];
  c1.status = 'online';
  c1.emit('welcome', { seat: 1, created: false });
  c1.room = makeRoomMsg({
    isPublic: false,
    leader: 1,
    you: 1,
    plan: [0, 0, 0, 0],
    slots: [
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 2, name: 'DevAlice', rtt: 18, platform: 0x01 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
      { state: 0, name: '', rtt: 0xffff, platform: 0 },
    ],
  });
  c1.emit('room', c1.room);
  c1.emit('host', { seat: 1, name: 'DevAlice', you: true });

  assert.equal(h.createdClients.length, 1, 'returning public room-1 must NEVER disconnect and rotate to p1-<rand>');
  assert.equal(h.state.lobby.roomCode, 'room-1');
  assert.equal(h.state.lobby.visibility, 'public');
  assert.ok(c1.publicCalls.includes(true), 'returning leader must restore setPublic(true)');
});

test('Issue #476: connectLobbyClient automatically reclaims saved held-seat key and shard wsPath via platform.takeLobbyReturnKey', async () => {
  const savedHex = 'aabbccddeeff00112233445566778899';
  const h = makeLobbyHarness({ connected: false });
  h.platform.takeLobbyReturnKey = (code) => {
    if (code === 'room-1') {
      return { ok: true, room: 'room-1', seat: 1, seatKey: savedHex, wsPath: '/ws/s2' };
    }
    return { ok: false };
  };
  await h.out.connectLobbyClient({
    code: 'room-1',
    visibility: 'invite',
    isJoining: true,
  });
  assert.equal(h.createdClients.length, 1);
  assert.match(h.createdClients[0].cfg.url, /\/ws\/s2$/, 'must connect to saved shard wsPath');
  assert.ok(h.createdClients[0].cfg.key, 'must pass reclaimed keyBytes in Hello');
  assert.deepEqual(h.createdClients[0].cfg.key, h.NET.bytesOfHex(savedHex));
});

test('Browser Back from /play clears launch state and immediately offers the held room', async () => {
  const h = makeLobbyHarness({ connected: false });
  const calls = [];
  const offer = { room: 'room-1', lobby: true, seat: 1 };
  Object.assign(h.sandbox, {
    wakeOnlineConnections: (reason) => calls.push(reason),
    refreshRejoinMatchOffer: (force) => {
      calls.push(force);
      h.state.rejoinMatchOffer = offer;
    },
    renderRejoinMatchBar: () => {},
    openUnifiedLobby: (options) => calls.push(options),
  });
  Object.assign(h.state, { activeView: 'lobby', gameRunning: true, rejoinLaunching: true });
  h.state.lobby.starting = true;
  h.state.lobby.roomCode = offer.room;
  h.out.restoreWebLobbyAfterPlay();
  assert.equal(h.state.activeView, 'hub');
  assert.equal(h.state.gameRunning || h.state.rejoinLaunching || h.state.lobby.starting, false);
  assert.deepEqual(calls, ['pageshow', true]);
  const key = '11223344556677889900aabbccddeeff';
  h.platform.takeLobbyReturnKey = async () => ({ ok: true, seatKey: key, wsPath: '/ws/s2' });
  await h.out.handleReturnToHeldRoom();
  assert.equal(calls[2].joinCode, offer.room);
  assert.equal(calls[2].seatKey, key);
  assert.equal(calls[2].wsPath, '/ws/s2');
  assert.equal(calls[2].returningFromMatch, true);
});

test('#519 host menu targets the displayed human and rejects stale actions', () => {
  let player;
  const h = makeLobbyHarness({
    connected: true,
    seats: [{ role: 'you' }, { role: 'human', name: 'LongPlayerName' }],
    chatPlusCtrl: { openPlayerMenu: (p) => { player = p; } },
  });
  const client = new h.NET.LobbyClient({ code: 'room-1' });
  client.status = 'online';
  client.room = makeRoomMsg();
  const calls = [];
  client.remove = (...args) => calls.push(['kick', ...args]);
  client.transferLeader = (...args) => calls.push(['host', ...args]);
  h.state.lobbyClient = client;
  h.state.lobby.serverRoom = client.room;
  h.state.lobby.customColors = ['aa2233', 'ff4455', '', ''];
  h.out.renderSeatCards();
  const card = h.domNodes.seatGrid.children[1];
  const bar = card.querySelector('.seat-occupant-bar');
  assert.equal(bar.children.length, 2);
  assert.equal(bar.children[0].textContent, 'LongPlayerName');
  assert.ok(card.querySelector('.seat-color-bar'));
  bar.querySelector('button').dispatch('click');
  player.onSeatAction('lobby-swap');
  assert.deepEqual(h.moveCalls, [{ from: 0, to: 1, guard: 12345 }]);
  assert.equal(h.state.lobby.customColors[0], 'ff4455');
  player.onSeatAction('lobby-host');
  player.onSeatAction('lobby-kick');
  client.room.leader = 1;
  player.onSeatAction('lobby-kick');
  client.room.leader = 0;
  client.guardNow = () => 999;
  player.onSeatAction('lobby-host');
  assert.deepEqual(calls, [['host', 1, 12345], ['kick', 1, 12345]]);
});

test('#519 Kicked rejection returns to the hub with a dedicated dismissible alert', async () => {
  globalThis.AntsNameLetters = require('../../web/front/name_letters.js');
  const net = require('../../web/front/lobby_net.js');
  const h = makeLobbyHarness();
  h.NET.LobbyClient = class extends net.LobbyClient {
    connect() { this.status = 'online'; }
  };
  h.state.lobby.roomCode = 'room-1';
  await h.out.connectLobbyClient({ code: 'room-1', visibility: 'public', isJoining: true });
  h.state.lobbyClient.onReject(net.REJECT.Kicked);
  assert.equal(h.state.activeView, 'hub');
  assert.equal(h.state.lobby.roomCode, '');
  assert.equal(h.state.lobbyClient, null);
  const notice = h.doc.body.querySelector('.lobby-kick-notice');
  assert.equal(notice.getAttribute('role'), 'alert');
  assert.equal(notice.textContent, 'You were kicked from the lobby by the host.');
  h.clock.advance(4000);
  assert.equal(h.doc.body.children.length, 1);
  notice.dispatch('click');
  assert.equal(h.doc.body.children.length, 0);
});

test('Issue #740: bfcache pageshow clears solo activeMatchMeta, restarts polling, reconnects stopped WS, and sends look presence', () => {
  const h = makeLobbyHarness({ connected: false });
  const events = [];
  let presenceCalls = 0;
  Object.assign(h.sandbox, {
    sendHubPresence: (force) => {
      presenceCalls += 1;
      events.push(['presence', Boolean(force), h.state.activeMatchMeta, h.state.gameLaunchKind]);
    },
    wakeOnlineConnections: (reason, opts) => events.push(['wake', reason, Boolean(opts && opts.force), Boolean(opts && opts.reconnectIfStopped)]),
    startHubPolling: () => events.push(['startHubPolling']),
    refreshRejoinMatchOffer: (force) => events.push(['rejoin', Boolean(force)]),
  });

  // 1. Returning from online-solo launch via bfcache clears activeMatchMeta + gameLaunchKind, resends presence, reconnects WS, and restarts polling
  h.state.activeView = 'lobby';
  h.state.activeMatchMeta = { pub: false, solo: true, map: 'TREASURE.LVL', slot: 0, n: null };
  h.state.gameLaunchKind = 'local';
  h.state.lastSelfOpaquePlayResyncSig = 'solo|TREASURE.LVL';
  h.out.restoreWebLobbyAfterPlay({ persisted: true });

  assert.equal(h.state.activeView, 'hub');
  assert.equal(h.state.activeMatchMeta, null);
  assert.equal(h.state.gameLaunchKind, '');
  assert.equal(h.state.lastSelfOpaquePlayResyncSig, '');
  assert.equal(presenceCalls, 1);
  assert.deepEqual(events, [
    ['presence', true, null, ''],
    ['wake', 'pageshow', true, true],
    ['startHubPolling'],
    ['rejoin', true],
  ]);

  // 2. Persisted bfcache pageshow still resends presence, wakes WS, and restarts polling even when activeMatchMeta was already null
  events.length = 0;
  h.out.restoreWebLobbyAfterPlay({ persisted: true });
  assert.deepEqual(events, [
    ['presence', true, null, ''],
    ['wake', 'pageshow', true, true],
    ['startHubPolling'],
    ['rejoin', true],
  ]);

  // 3. Non-persisted initial pageshow with clean idle state remains a no-op
  events.length = 0;
  h.out.restoreWebLobbyAfterPlay({ persisted: false });
  assert.deepEqual(events, []);
});
