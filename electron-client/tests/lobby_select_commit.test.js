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

function extractRuleSelectWiringSource(src) {
  const startMarker = 'const syncRulesOnBlur = () => {';
  const endMarker = "$('btnStartGame').addEventListener('click', launchFromLobby);";
  const start = src.indexOf(startMarker);
  const end = src.indexOf(endMarker, start);
  assert.ok(start !== -1, 'Expected to find lobby rule select wiring start in app.js');
  assert.ok(end !== -1, 'Expected to find lobby rule select wiring end in app.js');
  return src.slice(start, end);
}

class FakeClassList {
  constructor(owner) {
    this.owner = owner;
  }
  _tokens() {
    return String(this.owner.className || '').trim().split(/\s+/).filter(Boolean);
  }
  add(...cls) {
    const set = new Set(this._tokens());
    for (const c of cls) if (c) set.add(c);
    this.owner.className = Array.from(set).join(' ');
  }
  remove(...cls) {
    const drop = new Set(cls);
    this.owner.className = this._tokens().filter((t) => !drop.has(t)).join(' ');
  }
  contains(c) {
    return this._tokens().includes(c);
  }
  toggle(c, force) {
    const has = this.contains(c);
    const shouldAdd = force === undefined ? !has : Boolean(force);
    if (shouldAdd) this.add(c);
    else this.remove(c);
    return shouldAdd;
  }
}

class FakeElement {
  constructor(doc, tag, className = '', text = '') {
    this._doc = doc;
    this.tagName = String(tag).toUpperCase();
    this.className = className;
    this.textContent = text;
    this.dataset = {};
    this.style = {};
    this.attrs = {};
    this.children = [];
    this.parentNode = null;
    this.listeners = {};
    this.disabled = false;
    this.title = '';
    this.type = '';
    this._value = '';
    this.selected = false;
    this.classList = new FakeClassList(this);
  }
  get value() {
    if (this.tagName === 'SELECT') {
      if (this._value) return this._value;
      const selOpt = this.children.find((c) => c.tagName === 'OPTION' && c.selected);
      if (selOpt) return selOpt.value;
      return this.children[0] ? this.children[0].value : '';
    }
    return this._value;
  }
  set value(v) {
    this._value = String(v);
    if (this.tagName === 'SELECT') {
      for (const c of this.children) {
        if (c.tagName === 'OPTION') c.selected = c.value === this._value;
      }
    }
  }
  get firstChild() {
    return this.children[0] || null;
  }
  setAttribute(k, v) {
    this.attrs[k] = String(v);
  }
  getAttribute(k) {
    return this.attrs[k];
  }
  addEventListener(type, fn) {
    if (!this.listeners[type]) this.listeners[type] = [];
    this.listeners[type].push(fn);
  }
  removeEventListener(type, fn) {
    if (!this.listeners[type]) return;
    this.listeners[type] = this.listeners[type].filter((f) => f !== fn);
  }
  dispatchEvent(type, extra = {}) {
    const fns = (this.listeners[type] || []).slice();
    const ev = {
      type,
      target: this,
      preventDefault() {},
      stopPropagation() {},
      ...extra,
    };
    for (const fn of fns) fn(ev);
    return ev;
  }
  appendChild(child) {
    if (child.parentNode) child.parentNode.removeChild(child);
    child.parentNode = this;
    this.children.push(child);
    if (this.tagName === 'SELECT' && child.tagName === 'OPTION' && child.selected) {
      this._value = child.value;
    }
    return child;
  }
  removeChild(child) {
    const idx = this.children.indexOf(child);
    if (idx === -1) throw new Error('Child not found');
    this.children.splice(idx, 1);
    child.parentNode = null;
    return child;
  }
  replaceChild(next, old) {
    const idx = this.children.indexOf(old);
    if (idx === -1) throw new Error('Old child not found');
    if (next.parentNode) next.parentNode.removeChild(next);
    this.children[idx] = next;
    old.parentNode = null;
    next.parentNode = this;
    return old;
  }
  contains(node) {
    let cur = node;
    while (cur) {
      if (cur === this) return true;
      cur = cur.parentNode;
    }
    return false;
  }
  focus() {
    if (this._doc.activeElement === this) return;
    const prev = this._doc.activeElement;
    this._doc.activeElement = this;
    if (prev && prev !== this) prev.dispatchEvent('blur');
    this.dispatchEvent('focus');
  }
  blur() {
    if (this._doc.activeElement === this) {
      this._doc.activeElement = this._doc.body;
      this.dispatchEvent('blur');
    }
  }
  querySelectorAll(selector) {
    const out = [];
    const match = (node) => {
      const mSeat = selector.match(/^select\[data-seat-select="(\d+)"\]$/);
      if (mSeat) {
        return node.tagName === 'SELECT' && node.dataset.seatSelect === mSeat[1];
      }
      if (selector === 'select.ui-select') {
        return node.tagName === 'SELECT' && node.classList.contains('ui-select');
      }
      const mOptVal = selector.match(/^option\[value="([^"]+)"\]$/);
      if (mOptVal) {
        return node.tagName === 'OPTION' && node.value === mOptVal[1];
      }
      if (selector.startsWith('.')) {
        return node.classList.contains(selector.slice(1));
      }
      return node.tagName === selector.toUpperCase();
    };
    const walk = (node) => {
      for (const child of node.children) {
        if (match(child)) out.push(child);
        walk(child);
      }
    };
    walk(this);
    return out;
  }
  querySelector(selector) {
    return this.querySelectorAll(selector)[0] || null;
  }
}

function createHarness(overrides = {}) {
  const doc = {
    activeElement: null,
    createTextNode(txt) {
      return new FakeElement(doc, '#text', '', txt);
    },
  };
  doc.body = new FakeElement(doc, 'body');
  doc.activeElement = doc.body;

  const elements = {
    seatGrid: new FakeElement(doc, 'div', 'seat-grid'),
    seatSummaryNote: new FakeElement(doc, 'div', 'seat-summary-note'),
    lobbyModeBadge: new FakeElement(doc, 'span', 'badge'),
    lobbyModeSelect: new FakeElement(doc, 'select', 'ui-select'),
    lobbyLightingSelect: new FakeElement(doc, 'select', 'ui-select'),
    lobbyFogSelect: new FakeElement(doc, 'select', 'ui-select'),
    lobbyCountdownSelect: new FakeElement(doc, 'select', 'ui-select'),
  };
  for (const v of ['highest', '187']) {
    const o = new FakeElement(doc, 'option', '', v);
    o.value = v;
    elements.lobbyModeSelect.appendChild(o);
  }
  elements.lobbyModeSelect.value = 'highest';
  for (const v of ['day', 'sunset', 'night']) {
    const o = new FakeElement(doc, 'option', '', v);
    o.value = v;
    elements.lobbyLightingSelect.appendChild(o);
  }
  elements.lobbyLightingSelect.value = 'day';
  for (const v of ['off', 'on']) {
    const o = new FakeElement(doc, 'option', '', v);
    o.value = v;
    elements.lobbyFogSelect.appendChild(o);
  }
  elements.lobbyFogSelect.value = 'off';
  for (const v of ['0', '3', '5']) {
    const o = new FakeElement(doc, 'option', '', v);
    o.value = v;
    elements.lobbyCountdownSelect.appendChild(o);
  }
  elements.lobbyCountdownSelect.value = '3';

  const queuedTimers = [];
  const calls = {
    maskLobbySeatTeams: 0,
    pushLobbyPlan: [],
    renderCustomTeamsBar: 0,
    updateLaunchSummary: 0,
    swapCustomColors: [],
    moves: [],
    toasts: [],
  };

  let moveResult = overrides.moveResult !== undefined ? overrides.moveResult : true;

  const state = {
    activeView: 'lobby',
    gameRunning: false,
    gameLaunching: false,
    myPingMs: 25,
    colorPopover: { el: null },
    lobbyClient: overrides.connected ? {
      canAct: () => true,
      guardNow: () => 42,
      move: (from, to, guard) => {
        calls.moves.push({ from, to, guard });
        return moveResult;
      },
      transferLeader: () => {},
      remove: () => {},
    } : null,
    lobby: {
      connected: Boolean(overrides.connected),
      isLeader: overrides.isLeader !== undefined ? overrides.isLeader : true,
      starting: false,
      youSeat: 0,
      gameMode: 'highest',
      lighting: 'day',
      fog: Boolean(overrides.fog),
      countdown: 3,
      seatTeams: 0,
      customColors: ['', '', '', ''],
      seats: overrides.seats || [
        { role: 'you', name: 'Host', isLeader: true },
        { role: 'open' },
        { role: 'open' },
        { role: 'open' },
      ],
    },
  };

  const SEAT_META = [
    { cls: 'green', swatch: 'green', name: 'Green' },
    { cls: 'red', swatch: 'red', name: 'Red' },
    { cls: 'blue', swatch: 'blue', name: 'Blue' },
    { cls: 'black', swatch: 'black', name: 'Black' },
  ];

  const fnTrack = extractFunctionSource(APP_SRC, 'trackSelectInputModality');
  const fnSync = extractFunctionSource(APP_SRC, 'syncLobbyRuleSelects');
  const fnNormCd = extractFunctionSource(APP_SRC, 'normalizeLobbyCountdown');
  const fnFlush = extractFunctionSource(APP_SRC, 'flushDeferredSeatCards');
  const fnRender = extractFunctionSource(APP_SRC, 'renderSeatCards');
  const wiringSrc = extractRuleSelectWiringSource(APP_SRC);

  const ctx = {
    document: doc,
    state,
    SEAT_META,
    chatPlusCtrl: null,
    $: (id) => elements[id] || null,
    el: (tag, cls = '', txt = '') => new FakeElement(doc, tag, cls, txt),
    clearNode: (node) => {
      while (node.children.length > 0) node.removeChild(node.children[0]);
    },
    getActivePlayDisplayName: () => 'Host',
    closeColorPopover: () => {},
    sanitizeCustomColorHex: () => '',
    getSeatColonyName: (idx) => `${SEAT_META[idx].name} Colony`,
    getSeatColorShortName: (idx) => SEAT_META[idx].name,
    getTeamsApi: () => null,
    getActiveSeatIndices: () => [],
    handleSeatTeamToggle: () => {},
    normalizePingMs: (v) => (typeof v === 'number' ? v : null),
    lookupHubPlayerPing: () => null,
    buildPingBars: () => ({ node: new FakeElement(doc, 'span', 'ping'), tooltip: 'Ping: 25ms' }),
    toggleGuestReady: () => {},
    buildSeatColorControlBar: () => new FakeElement(doc, 'div', 'seat-color-bar'),
    appendNameWithTagSafe: (elNode, name) => { elNode.textContent = name; },
    applySeatCardAccentStyle: () => {},
    swapCustomColors: (a, b) => calls.swapCustomColors.push([a, b]),
    swapPendingPlanSeats: () => {},
    broadcastRoomColors: () => {},
    maskLobbySeatTeams: () => { calls.maskLobbySeatTeams++; },
    pushLobbyPlan: (patch) => { calls.pushLobbyPlan.push(patch ? { ...patch } : null); },
    renderCustomTeamsBar: () => { calls.renderCustomTeamsBar++; },
    updateLaunchSummary: () => { calls.updateLaunchSummary++; },
    showToast: (msg, isErr) => { calls.toasts.push({ msg, isErr }); },
    setTimeout: (fn) => {
      queuedTimers.push(fn);
      return queuedTimers.length;
    },
  };

  const script = `
    let seatCardsDeferred = false;
    let seatCardsDeferredEl = null;
    ${fnNormCd}
    ${fnTrack}
    ${fnSync}
    ${fnFlush}
    ${fnRender}
    function wireRuleSelects() {
      ${wiringSrc}
    }
    this.trackSelectInputModality = trackSelectInputModality;
    this.syncLobbyRuleSelects = syncLobbyRuleSelects;
    this.flushDeferredSeatCards = flushDeferredSeatCards;
    this.renderSeatCards = renderSeatCards;
    this.wireRuleSelects = wireRuleSelects;
    this.getDeferredFlag = () => seatCardsDeferred;
  `;
  vm.runInNewContext(script, ctx);

  return {
    doc,
    elements,
    state,
    calls,
    setMoveResult: (val) => { moveResult = val; },
    flushTimers: () => {
      while (queuedTimers.length > 0) {
        const fn = queuedTimers.shift();
        fn();
      }
    },
    renderSeatCards: ctx.renderSeatCards,
    syncLobbyRuleSelects: ctx.syncLobbyRuleSelects,
    flushDeferredSeatCards: ctx.flushDeferredSeatCards,
    wireRuleSelects: ctx.wireRuleSelects,
    getDeferredFlag: ctx.getDeferredFlag,
  };
}

test('Explored Start keeps fog enabled and clears on either ordinary selection', () => {
  const h = createHarness({ connected: true });
  h.wireRuleSelects();
  const select = h.elements.lobbyFogSelect;
  for (const value of ['explored', 'on', 'explored', 'off']) {
    select.value = value;
    select.dispatchEvent('change');
    assert.equal(h.state.lobby.fog, value !== 'off');
    assert.equal(h.state.lobby.exploredStart, value === 'explored');
    h.syncLobbyRuleSelects();
    assert.equal(select.value, value);
  }
});

test('Issue #158: seat select pointer change immediately commits and updates card, summary, and FoW without external blur', () => {
  const h = createHarness({ connected: true, fog: true });
  h.syncLobbyRuleSelects();
  assert.equal(h.elements.lobbyFogSelect.value, 'on');
  assert.equal(h.elements.lobbyFogSelect.disabled, false);

  h.renderSeatCards();
  const seat1Sel = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  assert.ok(seat1Sel, 'Seat 1 select should exist');

  // Simulate user clicking the dropdown (focus + pointerdown) and picking Bot (Hard)
  seat1Sel.focus();
  assert.equal(h.doc.activeElement, seat1Sel);
  seat1Sel.dispatchEvent('pointerdown');
  seat1Sel.value = 'bot-hard';
  seat1Sel.dispatchEvent('change');

  // Without ANY external click/blur, state and DOM must already be updated
  assert.equal(h.state.lobby.seats[1].role, 'bot-hard');
  const cards = h.elements.seatGrid.children;
  const seat1Badge = cards[1].querySelector('.seat-status-badge');
  assert.equal(seat1Badge.textContent, 'Bot \u00b7 Hard');
  assert.equal(cards[1].classList.contains('is-empty'), false);
  assert.equal(h.elements.seatSummaryNote.textContent, '1 Human \u00b7 1 Bot \u00b7 2 Open');

  // Fair Fog-of-War Bots (#74): adding a bot keeps Fog of War enabled and editable
  assert.equal(h.state.lobby.fog, true);
  assert.equal(h.elements.lobbyFogSelect.disabled, false);
  assert.equal(h.elements.lobbyFogSelect.value, 'on');

  assert.equal(h.calls.pushLobbyPlan.length, 1);
  assert.equal(h.calls.renderCustomTeamsBar, 1);
  assert.equal(h.calls.updateLaunchSummary, 1);

  // Pointer commit blurred the select so subsequent 1s RoomMsg updates are not stuck deferred
  assert.notEqual(h.doc.activeElement, seat1Sel);
  assert.equal(h.getDeferredFlag(), false);

  // Verify a subsequent background RoomMsg render applies immediately
  h.state.lobby.seats[2].role = 'bot-easy';
  h.renderSeatCards();
  assert.equal(h.elements.seatGrid.children[2].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Easy');
});

test('Issue #158: seat select change still commits immediately via { force: true } even if activeElement stays on select', () => {
  const h = createHarness({ connected: false });
  h.renderSeatCards();
  const seat2Sel = h.elements.seatGrid.querySelector('select[data-seat-select="2"]');
  seat2Sel.focus();
  // Simulate a browser/environment where blur() is ignored or delayed so activeElement === seat2Sel
  seat2Sel.blur = () => {};
  assert.equal(h.doc.activeElement, seat2Sel);

  seat2Sel.value = 'bot-medium';
  seat2Sel.dispatchEvent('change');

  assert.equal(h.state.lobby.seats[2].role, 'bot-medium');
  assert.equal(h.elements.seatGrid.children[2].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Med');
  assert.equal(h.elements.seatSummaryNote.textContent, '1 Human \u00b7 1 Bot \u00b7 2 Open');
});

test('Issue #158: background RoomMsg renderSeatCards preserves open select in place, defers overwriting its value until blur, and updates other seats live', () => {
  const h = createHarness({ connected: true });
  h.renderSeatCards();
  const seat1Sel = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  seat1Sel.focus();
  seat1Sel.dispatchEvent('pointerdown');

  // Background 1s RoomMsg updates seat 1 & seat 3 while host has seat 1 dropdown open
  h.state.lobby.seats[1].role = 'bot-medium';
  h.state.lobby.seats[3].role = 'bot-hard';
  h.renderSeatCards();

  assert.equal(h.getDeferredFlag(), true);
  // Original select node must remain intact (dropdown not snapped shut!) and its value not stomped mid-pick
  assert.equal(h.elements.seatGrid.querySelector('select[data-seat-select="1"]'), seat1Sel);
  assert.equal(seat1Sel.value, 'open');
  // Other seats still update live in place
  assert.equal(h.elements.seatGrid.children[3].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Hard');

  // Closing the dropdown without changing value triggers blur -> deferred value sync flushes
  seat1Sel.blur();
  h.flushTimers();
  assert.equal(h.getDeferredFlag(), false);
  assert.equal(seat1Sel.value, 'bot-medium');
});

test('Issue #158: keyboard arrow navigation on seat select commits immediately AND preserves focus for continuous cycling', () => {
  const h = createHarness({ connected: false });
  h.renderSeatCards();
  const initialSel = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  initialSel.focus();

  // First ArrowDown -> Bot (Easy)
  initialSel.dispatchEvent('keydown', { key: 'ArrowDown' });
  initialSel.value = 'bot-easy';
  initialSel.dispatchEvent('change');

  assert.equal(h.elements.seatGrid.children[1].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Easy');
  const activeSel1 = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  assert.ok(activeSel1);
  assert.equal(h.doc.activeElement, activeSel1, 'Focus must remain on seat select during keyboard arrow nav');
  assert.equal(activeSel1._antsLastNavWasKeyboard, true);

  // Second ArrowDown -> Bot (Medium) works without re-focusing
  activeSel1.dispatchEvent('keydown', { key: 'ArrowDown' });
  activeSel1.value = 'bot-medium';
  activeSel1.dispatchEvent('change');

  assert.equal(h.elements.seatGrid.children[1].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Med');
  const activeSel2 = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  assert.equal(h.doc.activeElement, activeSel2);

  // Pressing Enter commits and blurs cleanly
  activeSel2.dispatchEvent('keydown', { key: 'Enter' });
  activeSel2.value = 'bot-hard';
  activeSel2.dispatchEvent('change');

  assert.equal(h.elements.seatGrid.children[1].querySelector('.seat-status-badge').textContent, 'Bot \u00b7 Hard');
  assert.notEqual(h.doc.activeElement, activeSel2);
});

test('Issue #158: online seat swap blurs on accepted move (unblocking RoomMsg) and rolls back immediately if move fails', () => {
  const h = createHarness({ connected: true, moveResult: true });
  h.renderSeatCards();
  const seat1Sel = h.elements.seatGrid.querySelector('select[data-seat-select="1"]');
  seat1Sel.focus();
  seat1Sel.dispatchEvent('keydown', { key: 'ArrowUp' });
  seat1Sel.value = 'you';
  seat1Sel.dispatchEvent('change');

  assert.equal(h.calls.moves.length, 1);
  assert.deepEqual(h.calls.moves[0], { from: 0, to: 1, guard: 42 });
  // Must blur so server's RoomMsg confirming the seat move is not deferred
  assert.notEqual(h.doc.activeElement, seat1Sel);

  // Now simulate server rejecting move (ok === false) -> immediately re-renders back to real role
  h.setMoveResult(false);
  const seat2Sel = h.elements.seatGrid.querySelector('select[data-seat-select="2"]');
  seat2Sel.focus();
  seat2Sel.dispatchEvent('pointerdown');
  seat2Sel.value = 'you';
  seat2Sel.dispatchEvent('change');

  const restoredSeat2Sel = h.elements.seatGrid.querySelector('select[data-seat-select="2"]');
  assert.equal(restoredSeat2Sel.value, 'open');
  assert.notEqual(h.doc.activeElement, seat2Sel);
});

test('Issue #158: lobby rule selects (mode, lighting, FoW, countdown) commit immediately, blur on pointer, keep focus on keyboard arrows, and resync on blur', () => {
  const h = createHarness({ connected: true, isLeader: true });
  h.wireRuleSelects();

  const { lobbyModeSelect, lobbyLightingSelect, lobbyFogSelect, lobbyCountdownSelect, lobbyModeBadge } = h.elements;

  // 1. Mode select via pointer
  lobbyModeSelect.focus();
  lobbyModeSelect.dispatchEvent('pointerdown');
  lobbyModeSelect.value = '187';
  lobbyModeSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.gameMode, '187');
  assert.equal(lobbyModeBadge.textContent, '187');
  assert.notEqual(h.doc.activeElement, lobbyModeSelect);
  assert.equal(h.calls.updateLaunchSummary, 1);
  assert.deepEqual(h.calls.pushLobbyPlan.at(-1), { gameMode: '187' });

  // 2. Mode select via keyboard ArrowDown keeps focus while still committing immediately
  lobbyModeSelect.focus();
  lobbyModeSelect.dispatchEvent('keydown', { key: 'ArrowDown' });
  lobbyModeSelect.value = 'highest';
  lobbyModeSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.gameMode, 'highest');
  assert.equal(lobbyModeBadge.textContent, 'Highest Score');
  assert.equal(h.doc.activeElement, lobbyModeSelect);
  assert.equal(h.calls.updateLaunchSummary, 2);

  // 3. Lighting select via pointer
  lobbyLightingSelect.focus();
  lobbyLightingSelect.dispatchEvent('pointerdown');
  lobbyLightingSelect.value = 'night';
  lobbyLightingSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.lighting, 'night');
  assert.notEqual(h.doc.activeElement, lobbyLightingSelect);
  assert.deepEqual(h.calls.pushLobbyPlan.at(-1), { lighting: 'night' });

  // 4. Fog of War select via pointer
  lobbyFogSelect.focus();
  lobbyFogSelect.dispatchEvent('pointerdown');
  lobbyFogSelect.value = 'on';
  lobbyFogSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.fog, true);
  assert.equal(lobbyFogSelect.value, 'on');
  assert.notEqual(h.doc.activeElement, lobbyFogSelect);
  assert.deepEqual(h.calls.pushLobbyPlan.at(-1), { fog: true });

  // 5. Countdown select via pointer
  lobbyCountdownSelect.focus();
  lobbyCountdownSelect.dispatchEvent('pointerdown');
  lobbyCountdownSelect.value = '5';
  lobbyCountdownSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.countdown, 5);
  assert.notEqual(h.doc.activeElement, lobbyCountdownSelect);
  assert.equal(h.calls.updateLaunchSummary, 5);

  // 6. Background server lighting update while lighting select is focused defers until blur, then syncs immediately
  lobbyLightingSelect.focus();
  h.state.lobby.lighting = 'sunset';
  h.syncLobbyRuleSelects();
  assert.equal(lobbyLightingSelect.value, 'night', 'Open lighting select must not be overwritten mid-pick');
  lobbyLightingSelect.blur();
  h.flushTimers();
  assert.equal(lobbyLightingSelect.value, 'sunset', 'Lighting select must sync immediately after blur');

  // 7. Enabling Fog of War when a bot is present succeeds (#74 fair Fog-of-War bots)
  h.state.lobby.seats[1].role = 'bot-hard';
  h.state.lobby.fog = false;
  lobbyFogSelect.focus();
  lobbyFogSelect.dispatchEvent('pointerdown');
  lobbyFogSelect.value = 'on';
  lobbyFogSelect.dispatchEvent('change');
  assert.equal(h.state.lobby.fog, true);
  assert.equal(lobbyFogSelect.value, 'on');
  assert.notEqual(h.doc.activeElement, lobbyFogSelect);

  // 8. Even if lobbyFogSelect is focused, losing host privileges forces syncLobbyRuleSelects to disable and snap it
  h.state.lobby.connected = true;
  h.state.lobby.isLeader = false;
  h.state.lobby.fog = false;
  lobbyFogSelect.value = 'on';
  lobbyFogSelect.focus();
  h.syncLobbyRuleSelects();
  assert.equal(lobbyFogSelect.disabled, true);
  assert.equal(lobbyFogSelect.value, 'off');
});
