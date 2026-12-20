'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const RENDERER_DIR = path.resolve(__dirname, '..', 'renderer');
const APP_JS = fs.readFileSync(path.join(RENDERER_DIR, 'app.js'), 'utf8');
const CHAT_PLUS_JS = fs.readFileSync(path.join(RENDERER_DIR, 'chat_plus.js'), 'utf8');
const STYLES_CSS = fs.readFileSync(path.join(RENDERER_DIR, 'styles.css'), 'utf8');
const CHAT_PLUS_CSS = fs.readFileSync(path.join(RENDERER_DIR, 'chat_plus.css'), 'utf8');

class FakeEl {
  constructor(tag, className) {
    this.tagName = String(tag || 'div').toUpperCase();
    this.className = className || '';
    this.children = [];
    this.parentNode = null;
    this.attrs = {};
    this.dataset = {};
    this.style = {};
    this.listeners = {};
    this.title = '';
    this.type = '';
    this._text = '';
    this._rect = { left: 320, top: 20, right: 342, bottom: 33, width: 22, height: 13 };
  }
  get textContent() {
    if (this.children.length === 0) return this._text;
    return this._text + this.children.map((c) => c.textContent).join('');
  }
  set textContent(v) {
    this._text = String(v);
    this.children = [];
  }
  appendChild(child) {
    child.parentNode = this;
    this.children.push(child);
    return child;
  }
  removeChild(child) {
    const i = this.children.indexOf(child);
    if (i >= 0) this.children.splice(i, 1);
    child.parentNode = null;
    return child;
  }
  contains(node) {
    if (node === this) return true;
    return this.children.some((c) => typeof c.contains === 'function' && c.contains(node));
  }
  setAttribute(k, v) {
    this.attrs[k] = String(v);
  }
  getAttribute(k) {
    return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null;
  }
  addEventListener(ev, fn) {
    if (!this.listeners[ev]) this.listeners[ev] = [];
    this.listeners[ev].push(fn);
  }
  removeEventListener(ev, fn) {
    if (!this.listeners[ev]) return;
    this.listeners[ev] = this.listeners[ev].filter((f) => f !== fn);
  }
  dispatch(ev, payload) {
    const list = (this.listeners[ev] || []).slice();
    for (const fn of list) fn(payload || {});
  }
  focus() {}
  getBoundingClientRect() {
    return this._rect;
  }
  querySelectorAll(cls) {
    const out = [];
    const target = cls.replace(/^\./, '');
    const walk = (n) => {
      if (n.className && n.className.split(/\s+/).includes(target)) out.push(n);
      for (const c of n.children || []) walk(c);
    };
    walk(this);
    return out;
  }
}

function extractFn(src, name) {
  const sig = `function ${name}(`;
  const start = src.indexOf(sig);
  assert.ok(start !== -1, `could not find ${sig}`);
  let brace = src.indexOf('{', start);
  let depth = 0;
  for (let i = brace; i < src.length; i++) {
    if (src[i] === '{') depth++;
    else if (src[i] === '}') {
      depth--;
      if (depth === 0) return src.slice(start, i + 1);
    }
  }
  throw new Error(`unclosed function ${name}`);
}

test('Issue #241: tapping ping bars opens compact latency popover, clamps on mobile, toggles, and auto-dismisses', () => {
  const body = new FakeEl('body');
  const docListeners = {};
  const winListeners = {};
  let nextTimerId = 1;
  const timers = new Map();

  const fakeDoc = {
    body,
    createElement: (tag) => new FakeEl(tag),
    createTextNode: (t) => {
      const n = new FakeEl('#text');
      n.textContent = t;
      return n;
    },
    addEventListener: (ev, fn) => {
      if (!docListeners[ev]) docListeners[ev] = [];
      docListeners[ev].push(fn);
    },
    removeEventListener: (ev, fn) => {
      if (!docListeners[ev]) return;
      docListeners[ev] = docListeners[ev].filter((f) => f !== fn);
    },
  };

  const sandbox = {
    document: fakeDoc,
    window: {
      innerWidth: 375,
      innerHeight: 667,
      addEventListener: (ev, fn) => {
        if (!winListeners[ev]) winListeners[ev] = [];
        winListeners[ev].push(fn);
      },
      removeEventListener: (ev, fn) => {
        if (!winListeners[ev]) return;
        winListeners[ev] = winListeners[ev].filter((f) => f !== fn);
      },
    },
    el: (tag, cls, text) => {
      const node = new FakeEl(tag, cls);
      if (text !== undefined) node.textContent = text;
      return node;
    },
    setTimeout: (fn, ms) => {
      const id = nextTimerId++;
      timers.set(id, { fn, ms });
      return id;
    },
    clearTimeout: (id) => timers.delete(id),
    normalizePingMs: (v) => (typeof v === 'number' && Number.isFinite(v) && v >= 0 && v <= 9999 ? Math.round(v) : null),
  };

  const snippet = [
    extractFn(APP_JS, 'pingBarTier'),
    extractFn(APP_JS, 'pingQualityLabel'),
    extractFn(APP_JS, 'formatPingPopoverText'),
    'const PING_POPOVER_AUTO_DISMISS_MS = 3500; let activePingPopover = null;',
    extractFn(APP_JS, 'closePingPopover'),
    extractFn(APP_JS, 'togglePingPopover'),
    extractFn(APP_JS, 'buildPingBars'),
    'this.api = { pingBarTier, pingQualityLabel, formatPingPopoverText, buildPingBars, closePingPopover };',
  ].join('\n');

  vm.runInNewContext(snippet, sandbox);
  const { api } = sandbox;

  assert.equal(api.formatPingPopoverText(0), '<1 ms \u00b7 Good');
  assert.equal(api.formatPingPopoverText(42), '42 ms \u00b7 Good');
  assert.equal(api.formatPingPopoverText(88), '88 ms \u00b7 OK');
  assert.equal(api.formatPingPopoverText(145), '145 ms \u00b7 Fair');
  assert.equal(api.formatPingPopoverText(260), '260 ms \u00b7 Poor');
  assert.equal(api.formatPingPopoverText(null), 'Ping unavailable');

  const { node: btn } = api.buildPingBars(42, 'Ping unavailable', { playerName: 'Alice' });
  assert.equal(btn.tagName, 'BUTTON');
  assert.equal(btn.type, 'button');
  assert.equal(btn.className, 'ping-bars ping-good');
  assert.equal(btn.getAttribute('aria-expanded'), 'false');

  // Tap ping bars -> popover opens cleanly inside viewport
  let stopped = false;
  btn.dispatch('click', {
    preventDefault: () => {},
    stopPropagation: () => { stopped = true; },
  });
  assert.equal(stopped, true, 'tap must stop propagation so row menu does not double-open');
  assert.equal(btn.getAttribute('aria-expanded'), 'true');
  const pops = body.querySelectorAll('.ping-popover');
  assert.equal(pops.length, 1);
  assert.match(pops[0].className, /\bping-good\b/);
  assert.equal(pops[0].textContent, 'Alice: 42 ms \u00b7 Good');
  const leftPx = parseInt(pops[0].style.left, 10);
  const topPx = parseInt(pops[0].style.top, 10);
  assert.ok(leftPx >= 8 && leftPx <= 375 - 8, `popover left clamped: ${leftPx}`);
  assert.ok(topPx >= 8 && topPx <= 667 - 8, `popover top clamped: ${topPx}`);

  // Run the 0ms listener attach timer, then tap outside -> popover closes
  for (const [id, t] of Array.from(timers.entries())) {
    if (t.ms === 0) {
      timers.delete(id);
      t.fn();
    }
  }
  const outsideNode = new FakeEl('div');
  (docListeners.pointerdown || []).forEach((fn) => fn({ target: outsideNode }));
  assert.equal(body.querySelectorAll('.ping-popover').length, 0);
  assert.equal(btn.getAttribute('aria-expanded'), 'false');

  // Tap unknown ping -> opens with fallback label, then auto-dismisses after 3500ms
  const { node: unkBtn } = api.buildPingBars(null, 'Ping unavailable', { playerName: 'Bob' });
  assert.equal(unkBtn.className, 'ping-bars ping-unknown');
  unkBtn.dispatch('click', { preventDefault: () => {}, stopPropagation: () => {} });
  assert.equal(body.querySelectorAll('.ping-popover')[0].textContent, 'Bob: Ping unavailable');
  for (const [id, t] of Array.from(timers.entries())) {
    if (t.ms === 3500) {
      timers.delete(id);
      t.fn();
    }
  }
  assert.equal(body.querySelectorAll('.ping-popover').length, 0);

  // Tapping the same button twice toggles popover off
  unkBtn.dispatch('click', { preventDefault: () => {}, stopPropagation: () => {} });
  assert.equal(body.querySelectorAll('.ping-popover').length, 1);
  unkBtn.dispatch('click', { preventDefault: () => {}, stopPropagation: () => {} });
  assert.equal(body.querySelectorAll('.ping-popover').length, 0);
});

test('Issue #241: player action menu displays exact ping (ms + tier) for online players and lobby seats', () => {
  const body = new FakeEl('body');
  const doc = {
    body,
    createElement: (tag) => new FakeEl(tag),
    createTextNode: (t) => {
      const n = new FakeEl('#text');
      n.textContent = t;
      return n;
    },
    getElementById: () => null,
    addEventListener: () => {},
    removeEventListener: () => {},
  };
  const sandbox = {
    innerWidth: 390,
    innerHeight: 844,
    document: doc,
    addEventListener: () => {},
    removeEventListener: () => {},
    localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    sessionStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    navigator: { clipboard: { writeText: async () => {} } },
    console,
    setTimeout: () => 1,
    clearTimeout: () => {},
    URL,
    Date,
    Math,
  };
  sandbox.window = sandbox;
  sandbox.self = sandbox;
  sandbox.globalThis = sandbox;
  vm.runInNewContext(CHAT_PLUS_JS, sandbox);
  const ctrl = sandbox.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: 'Me', role: 'none', authenticated: true, k: 'selfk' }),
    getLobbyInfo: () => ({ inLobby: false, roomCode: '', visibility: 'public', isLeader: false }),
    getOnlinePlayers: () => [{ name: 'Maple', role: 'none', state: 'wait', detail: 'In Lobby', ping: 132, rowId: 7 }],
    getOnlineGuests: () => [],
    showToast: () => {},
  });

  // 1. Direct pingMs passed from sidebar / lobby seat
  ctrl.openPlayerMenu({ name: 'Alice', state: 'wait', detail: 'In your lobby', isLobbySeat: true, pingMs: 37 });
  let pingNodes = body.querySelectorAll('.player-ctx-ping');
  assert.equal(pingNodes.length, 1);
  assert.match(pingNodes[0].className, /\bping-good\b/);
  assert.equal(pingNodes[0].textContent, 'Ping: 37 ms \u00b7 Good');

  // 2. Hydrated from online players list when pingMs omitted
  ctrl.openPlayerMenu({ name: 'Maple' });
  pingNodes = body.querySelectorAll('.player-ctx-ping');
  assert.equal(pingNodes.length, 1);
  assert.match(pingNodes[0].className, /\bping-fair\b/);
  assert.equal(pingNodes[0].textContent, 'Ping: 132 ms \u00b7 Fair');

  // 3. Online player with null ping shows Ping: unavailable
  ctrl.openPlayerMenu({ name: 'Guest 123456', isGuest: true, isOnline: true, pingMs: null });
  pingNodes = body.querySelectorAll('.player-ctx-ping');
  assert.equal(pingNodes.length, 1);
  assert.match(pingNodes[0].className, /\bping-unknown\b/);
  assert.equal(pingNodes[0].textContent, 'Ping: unavailable');
  ctrl.closePlayerMenu();
});

test('Issue #241: touch-action manipulation is set on all interactive ping/player targets in styles.css and chat_plus.css', () => {
  assert.match(STYLES_CSS, /button\.ping-bars\s*\{[^}]*touch-action:\s*manipulation;/s);
  assert.match(STYLES_CSS, /\.p-row\.is-interactive[\s\S]*?touch-action:\s*manipulation;/);
  assert.match(STYLES_CSS, /\.ping-popover\s*\{/);
  assert.match(CHAT_PLUS_CSS, /\.player-ctx-ping\s*\{/);
  assert.match(CHAT_PLUS_CSS, /\.player-ctx-item\s*\{[^}]*touch-action:\s*manipulation;/s);
  assert.match(APP_JS, /pingMs:\s*r\.pingVal/);
  assert.match(APP_JS, /pingMs:\s*seatPingVal/);
});
