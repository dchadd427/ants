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

test('Section 34: applyWhoRowsMessage & renderSidebarPlayers show/hide GUESTS section', () => {
  const applyWhoSrc = extractFunctionSource(APP_SRC, 'applyWhoRowsMessage');
  const renderSidebarSrc = extractFunctionSource(APP_SRC, 'renderSidebarPlayers');

  const playerList = new FakeNode('div');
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
    wsAuthenticated: false,
    discordUser: null,
    lobby: { roomCode: '' },
    settings: { serverUrl: 'https://beta.playants.org' },
    myPingMs: null,
  };

  let navStatsCalls = 0;
  const ctx = {
    state,
    $: (id) => (id === 'playerList' ? playerList : null),
    el: (tag, cls, text) => new FakeNode(tag, cls || '', text || ''),
    document: { createTextNode: (t) => new FakeNode('#text', '', String(t)) },
    clearNode: (n) => { n.children = []; },
    normalizePingMs: (v) => (typeof v === 'number' ? v : null),
    updateNavStats: () => { navStatsCalls++; },
    renderSeatCards: () => {},
    resolvePlayerPresence: (p) => ({
      dotCls: p.at === 'play' ? 'play' : 'look',
      statusCls: p.at === 'play' ? 'play' : '',
      isActive: p.at === 'play',
      detail: p.at === 'play' ? 'Playing' : 'Looking',
      joinCode: '',
      slot: 0,
    }),
    isAdminRole: () => false,
    isModRole: () => false,
    getActivePlayerName: () => 'Alice',
    platform: { normalizeServerUrl: (u) => u },
    chatPlusCtrl: null,
    isSelfWhoRow: () => false,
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

  // 1. who frame with 1 signed-in player and 3 guests
  ctx.applyWhoRowsMessage({
    t: 'who',
    full: true,
    n: 1,
    g: 3,
    rows: [{ i: 1, name: 'Bob', at: 'look' }],
  });
  assert.equal(state.onlineGuests, 3);
  assert.equal(state.onlineCount, 4);
  assert.ok(navStatsCalls >= 1);

  const guestGroup = playerList.children.find((c) => c.className === 'p-group-guests');
  assert.ok(guestGroup, 'Expected GUESTS group to render when onlineGuests > 0');
  const headSpans = guestGroup.children[0].children;
  assert.equal(headSpans[0].textContent, 'Guests');
  assert.equal(headSpans[1].textContent, '3');
  const guestRow = guestGroup.children[1];
  assert.equal(guestRow.className, 'p-row p-row-guest');
  assert.equal(guestRow.attrs.tabindex, undefined, 'Guest summary row must be non-clickable');
  const infoNode = guestRow.children[1];
  assert.equal(infoNode.children[0].children[0].textContent, '3 guests online');
  assert.equal(infoNode.children[1].textContent, 'Browsing \u00b7 Not signed in');

  // 2. who_d delta updates guests to 1 (singular)
  ctx.applyWhoRowsMessage({ t: 'who_d', n: 1, g: 1 });
  assert.equal(state.onlineGuests, 1);
  const guestGroupSingular = playerList.children.find((c) => c.className === 'p-group-guests');
  assert.ok(guestGroupSingular);
  assert.equal(guestGroupSingular.children[1].children[1].children[0].children[0].textContent, '1 guest online');

  // 3. Active filter hides GUESTS group
  state.sidebarFilter = 'active';
  ctx.renderSidebarPlayers();
  assert.equal(playerList.children.find((c) => c.className === 'p-group-guests'), undefined);

  // 4. Back to all filter, guests drop to 0 -> GUESTS group hidden
  state.sidebarFilter = 'all';
  ctx.applyWhoRowsMessage({ t: 'who_d', n: 1, g: 0 });
  assert.equal(state.onlineGuests, 0);
  assert.equal(playerList.children.find((c) => c.className === 'p-group-guests'), undefined);
});
