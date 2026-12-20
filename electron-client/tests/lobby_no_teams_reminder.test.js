'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const lobbyTeams = require('../src/lobby_teams');

const ROOT = path.resolve(__dirname, '..');
const INDEX_HTML = fs.readFileSync(path.join(ROOT, 'renderer', 'index.html'), 'utf8');
const STYLES_CSS = fs.readFileSync(path.join(ROOT, 'renderer', 'styles.css'), 'utf8');
const APP_JS = fs.readFileSync(path.join(ROOT, 'renderer', 'app.js'), 'utf8');

function createMemoryStorage() {
  const map = new Map();
  return {
    getItem(k) { return map.has(k) ? map.get(k) : null; },
    setItem(k, v) { map.set(String(k), String(v)); },
    removeItem(k) { map.delete(String(k)); },
    clear() { map.clear(); },
  };
}

class SimClassList {
  constructor() { this._set = new Set(); }
  add(...names) { names.forEach((n) => this._set.add(n)); }
  remove(...names) { names.forEach((n) => this._set.delete(n)); }
  contains(n) { return this._set.has(n); }
  toggle(n, force) {
    const next = force === undefined ? !this._set.has(n) : Boolean(force);
    if (next) this._set.add(n);
    else this._set.delete(n);
    return next;
  }
}

class SimNode {
  constructor(id, tag = 'div') {
    this.id = id;
    this.tagName = tag.toUpperCase();
    this.classList = new SimClassList();
    this.attrs = new Map();
    this.listeners = new Map();
    this.checked = false;
    this.disabled = false;
    this.textContent = '';
    this.title = '';
    this.offsetWidth = 100;
    this.focused = false;
    this.scrolled = 0;
    this._firstButton = null;
  }
  setAttribute(k, v) { this.attrs.set(k, String(v)); }
  getAttribute(k) { return this.attrs.has(k) ? this.attrs.get(k) : null; }
  addEventListener(type, fn) {
    if (!this.listeners.has(type)) this.listeners.set(type, []);
    this.listeners.get(type).push(fn);
  }
  dispatch(type, ev = {}) {
    const list = this.listeners.get(type) || [];
    for (const fn of list) fn({ target: this, preventDefault() {}, ...ev });
  }
  focus() { this.focused = true; }
  scrollIntoView() { this.scrolled += 1; }
  querySelector(sel) {
    if (sel === 'button:not(:disabled)') return this._firstButton;
    return null;
  }
}

function extractFn(src, name) {
  const marker = new RegExp(`(?:async\\s+)?function\\s+${name}\\s*\\(`);
  const m = marker.exec(src);
  assert.ok(m, `Expected function ${name} in app.js`);
  let depth = 0;
  let started = false;
  for (let i = m.index; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') {
      depth++;
      started = true;
    } else if (ch === '}') {
      depth--;
      if (started && depth === 0) {
        return src.slice(m.index, i + 1);
      }
    }
  }
  throw new Error(`Unclosed function ${name}`);
}

test('Issue #486 Case 1: skips FFA reminder when fewer than 3 seats are occupied (solo or 1v1)', () => {
  const storage = createMemoryStorage();
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      seats: [
        { role: 'you' },
        { role: 'human' },
        { role: 'empty' },
        { role: 'empty' },
      ],
      seatTeams: 0,
      isLeader: true,
      storage,
    }),
    false,
    '1v1 (2 occupied seats) must never prompt'
  );
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0],
      seatTeams: 0,
      isLeader: true,
      storage,
    }),
    false,
    'Solo (1 occupied seat) must never prompt'
  );
});

test('Issue #486 Case 2: prompts when 3+ occupied seats (humans + bots) have no paired teams', () => {
  const storage = createMemoryStorage();
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      seats: [
        { role: 'you' },
        { role: 'human' },
        { role: 'bot-normal' },
        { role: 'empty' },
      ],
      seatTeams: 0,
      isLeader: true,
      storage,
    }),
    true,
    '3 occupied seats in FFA mode must prompt'
  );
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: 0,
      isLeader: true,
      storage,
    }),
    true,
    '4 occupied seats in FFA mode must prompt'
  );
  // Incomplete 1-colony selection (only seat 0 marked Team 1, nobody paired with seat 0) is still pure FFA!
  const singleUnpaired = lobbyTeams.setSeatTeam(0, 0, lobbyTeams.SEAT_TEAM.TEAM1);
  assert.equal(lobbyTeams.hasAnyPairedTeam(singleUnpaired, [0, 1, 2, 3]), false);
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: singleUnpaired,
      isLeader: true,
      storage,
    }),
    true,
    'Single unpaired colony in Team 1 must still prompt as Free-For-All'
  );
  // Non-leader guests never prompt
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: 0,
      isLeader: false,
      storage,
    }),
    false
  );
});

test('Issue #486 Case 3: skips FFA reminder whenever ANY two occupied seats share a team', () => {
  const storage = createMemoryStorage();
  const pair2v1 = lobbyTeams.packSinglePair(0, 2);
  assert.equal(lobbyTeams.hasAnyPairedTeam(pair2v1, [0, 1, 2]), true);
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2],
      seatTeams: pair2v1,
      isLeader: true,
      storage,
    }),
    false,
    '2v1 team pairing must skip prompt'
  );

  const pair2v2 = lobbyTeams.packPair2v2(0, 1);
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: pair2v2,
      isLeader: true,
      storage,
    }),
    false,
    '2v2 team pairing must skip prompt'
  );

  const trio3v1 = lobbyTeams.packTrio(0, 1, 3, lobbyTeams.SEAT_TEAM.TEAM2);
  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: trio3v1,
      isLeader: true,
      storage,
    }),
    false,
    '3v1 team pairing must skip prompt'
  );
});

test('Issue #486 Case 4: persists "Don\'t ask again" opt-out in localStorage', () => {
  const storage = createMemoryStorage();
  assert.equal(lobbyTeams.isFfaConfirmOptedOut(storage), false);
  lobbyTeams.setFfaConfirmOptOut(storage, true);
  assert.equal(storage.getItem(lobbyTeams.FFA_CONFIRM_OPT_OUT_KEY), '1');
  assert.equal(lobbyTeams.isFfaConfirmOptedOut(storage), true);

  assert.equal(
    lobbyTeams.shouldPromptNoTeamsFfaStart({
      activeSeats: [0, 1, 2, 3],
      seatTeams: 0,
      isLeader: true,
      storage,
    }),
    false,
    'Opted-out host must skip FFA prompt'
  );

  lobbyTeams.setFfaConfirmOptOut(storage, false);
  assert.equal(lobbyTeams.isFfaConfirmOptedOut(storage), false);
});

test('Issue #486 markup, CSS, and interactive Start Free-For-All / Set Teams First modal flow', async () => {
  assert.ok(INDEX_HTML.includes('id="ffaConfirmOverlay"'), 'index.html must include #ffaConfirmOverlay');
  assert.match(
    INDEX_HTML,
    /No teams are set\s*(?:&mdash;|\u2014)\s*this match will start as Free-For-All\.\s*Are you sure\?/,
    'Modal copy must display the exact Free-For-All reminder prompt'
  );
  assert.ok(INDEX_HTML.includes('id="btnFfaConfirmStart"'));
  assert.ok(INDEX_HTML.includes('>Start Free-For-All</button>'));
  assert.ok(INDEX_HTML.includes('id="btnFfaConfirmSetTeams"'));
  assert.ok(INDEX_HTML.includes('>Set Teams First</button>'));
  assert.ok(INDEX_HTML.includes('id="chkFfaConfirmDontAsk"'));
  assert.ok(STYLES_CSS.includes('.ffa-confirm-btn-teams'));
  assert.ok(STYLES_CSS.includes('.team-controls-highlight'));

  const storage = createMemoryStorage();
  const nodes = {
    ffaConfirmOverlay: new SimNode('ffaConfirmOverlay'),
    ffaConfirmModal: new SimNode('ffaConfirmModal'),
    chkFfaConfirmDontAsk: new SimNode('chkFfaConfirmDontAsk', 'input'),
    btnFfaConfirmStart: new SimNode('btnFfaConfirmStart', 'button'),
    btnFfaConfirmSetTeams: new SimNode('btnFfaConfirmSetTeams', 'button'),
    btnFfaConfirmDismiss: new SimNode('btnFfaConfirmDismiss', 'button'),
    btnStartGame: new SimNode('btnStartGame', 'button'),
    lobbyTeamsToggle: new SimNode('lobbyTeamsToggle'),
    btnLobbyTeamsFfa: new SimNode('btnLobbyTeamsFfa', 'button'),
    btnLobbyTeamsOn: new SimNode('btnLobbyTeamsOn', 'button'),
    customTeamsBar: new SimNode('customTeamsBar'),
    customTeamsSwatches: new SimNode('customTeamsSwatches'),
    customTeamsSummary: new SimNode('customTeamsSummary'),
  };
  nodes.ffaConfirmOverlay.classList.add('hidden');
  nodes.customTeamsBar.classList.add('hidden');
  const swatchBtn = new SimNode('swatch0', 'button');
  nodes.customTeamsBar._firstButton = swatchBtn;

  let startCalls = 0;
  const state = {
    lobby: {
      connected: true,
      isLeader: true,
      starting: false,
      selectedMapName: 'TREASURE.LVL',
      seatTeams: 0,
      teamsExpanded: false,
      pendingPlan: null,
      startAfterPlanSync: false,
      serverRoom: { slots: [{ name: 'Host' }, { name: 'P2' }, { name: 'P3' }, null] },
      seats: [
        { role: 'you' },
        { role: 'human' },
        { role: 'bot-normal' },
        { role: 'empty' },
      ],
    },
    lobbyClient: {
      canAct: () => true,
      isLeader: () => true,
      start: () => { startCalls += 1; return true; },
    },
  };

  const sandbox = {
    state,
    SEAT_META: [{ name: 'Green' }, { name: 'Red' }, { name: 'Blue' }, { name: 'Black' }],
    window: {
      AntsLobbyTeams: lobbyTeams,
      AntsLobbyNet: { waitingFor: () => [] },
      localStorage: storage,
    },
    $: (id) => nodes[id] || null,
    clearNode: () => {},
    getTeamsApi: () => lobbyTeams,
    getActiveSeatIndices: () => lobbyTeams.activeSeatsFromSeats(state.lobby.seats),
    maskLobbySeatTeams: (active) => lobbyTeams.maskSeatTeamsToActive(state.lobby.seatTeams, active),
    findMapInCatalog: (n) => ({ file: n, name: n }),
    pushLobbyPlan: () => true,
    renderSeatCards: () => {},
    renderCustomTeamsBar: () => {
      nodes.customTeamsBar.classList.toggle('hidden', !state.lobby.teamsExpanded);
    },
    updateLaunchSummary: () => {},
    showToast: () => {},
    appendRoomChatLine: () => {},
    setTimeout: (fn) => { fn(); return 1; },
    clearTimeout: () => {},
  };

  const code = [
    'let teamControlsHighlightTimer = null;',
    extractFn(APP_JS, 'setLobbyTeamsMode'),
    extractFn(APP_JS, 'isFfaStartConfirmOpen'),
    extractFn(APP_JS, 'closeFfaStartConfirmModal'),
    extractFn(APP_JS, 'focusAndHighlightLobbyTeamControls'),
    extractFn(APP_JS, 'maybeOpenFfaStartConfirmModal'),
    extractFn(APP_JS, 'launchFromLobby'),
    'this.api = { launchFromLobby, closeFfaStartConfirmModal, focusAndHighlightLobbyTeamControls, isFfaStartConfirmOpen };',
  ].join('\n');
  vm.runInNewContext(code, sandbox);

  // 1. Host clicks Start Game in 3-seat FFA room -> intercepts launch and opens modal
  await sandbox.api.launchFromLobby({});
  assert.equal(startCalls, 0, 'Start request must hold while FFA confirmation modal is open');
  assert.equal(nodes.ffaConfirmOverlay.classList.contains('hidden'), false);
  assert.equal(nodes.btnFfaConfirmStart.focused, true);

  // 2. Host clicks "Set Teams First" -> closes modal, expands Teams bar, scrolls & focuses team controls
  sandbox.api.closeFfaStartConfirmModal();
  sandbox.api.focusAndHighlightLobbyTeamControls();
  assert.equal(nodes.ffaConfirmOverlay.classList.contains('hidden'), true);
  assert.equal(state.lobby.teamsExpanded, true);
  assert.equal(nodes.customTeamsBar.classList.contains('hidden'), false);
  assert.equal(nodes.customTeamsBar.scrolled, 1);
  assert.equal(swatchBtn.focused, true);

  // 3. Host clicks Start Game again (still no paired teams), checks "Don't ask again", and clicks "Start Free-For-All"
  await sandbox.api.launchFromLobby({});
  assert.equal(startCalls, 0);
  assert.equal(nodes.ffaConfirmOverlay.classList.contains('hidden'), false);
  nodes.chkFfaConfirmDontAsk.checked = true;
  lobbyTeams.setFfaConfirmOptOut(storage, nodes.chkFfaConfirmDontAsk.checked);
  sandbox.api.closeFfaStartConfirmModal();
  await sandbox.api.launchFromLobby({ skipFfaConfirm: true });
  assert.equal(startCalls, 1, 'Start Free-For-All must immediately launch the match');

  // 4. Subsequent 3+ FFA Start Game skips the modal automatically due to persisted opt-out
  await sandbox.api.launchFromLobby({});
  assert.equal(startCalls, 2);
  assert.equal(nodes.ffaConfirmOverlay.classList.contains('hidden'), true);
});
