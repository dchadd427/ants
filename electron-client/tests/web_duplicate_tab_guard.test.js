'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const tabGuard = require('../src/web_tab_guard');

const ROOT = path.resolve(__dirname, '..');
const REPO = path.resolve(ROOT, '..');
const INDEX_HTML = fs.readFileSync(path.join(ROOT, 'renderer', 'index.html'), 'utf8');
const STYLES_CSS = fs.readFileSync(path.join(ROOT, 'renderer', 'styles.css'), 'utf8');
const APP_JS = fs.readFileSync(path.join(ROOT, 'renderer', 'app.js'), 'utf8');
const TOPNAV = require(path.join(REPO, 'web', 'site', 'site_topnav.js'));

function createBroadcastBus() {
  const peersByName = new Map();
  class FakeBroadcastChannel {
    constructor(name) {
      this.name = String(name);
      this.onmessage = null;
      this.closed = false;
      if (!peersByName.has(this.name)) peersByName.set(this.name, new Set());
      peersByName.get(this.name).add(this);
    }
    postMessage(data) {
      if (this.closed) throw new Error('BroadcastChannel is closed');
      const clone = JSON.parse(JSON.stringify(data));
      const set = peersByName.get(this.name);
      if (!set) return;
      for (const peer of Array.from(set)) {
        if (peer !== this && !peer.closed && typeof peer.onmessage === 'function') {
          setImmediate(() => {
            if (!peer.closed && typeof peer.onmessage === 'function') {
              peer.onmessage({ data: clone });
            }
          });
        }
      }
    }
    close() {
      this.closed = true;
      const set = peersByName.get(this.name);
      if (set) set.delete(this);
    }
  }
  return {
    BroadcastChannel: FakeBroadcastChannel,
    countOpen(name) {
      const set = peersByName.get(name);
      return set ? set.size : 0;
    },
  };
}

function createSharedStorageHub() {
  const map = new Map();
  const windows = new Set();
  function makeWindow(extra = {}) {
    const listeners = new Map();
    const win = {
      name: '',
      setTimeout(fn, ms) {
        const h = setTimeout(fn, ms);
        if (h && typeof h.unref === 'function') h.unref();
        return h;
      },
      clearTimeout,
      setInterval(fn, ms) {
        const h = setInterval(fn, ms);
        if (h && typeof h.unref === 'function') h.unref();
        return h;
      },
      clearInterval,
      addEventListener(type, fn) {
        if (!listeners.has(type)) listeners.set(type, new Set());
        listeners.get(type).add(fn);
      },
      removeEventListener(type, fn) {
        const set = listeners.get(type);
        if (set) set.delete(fn);
      },
      dispatch(type, ev) {
        const set = listeners.get(type);
        if (!set) return;
        for (const fn of Array.from(set)) fn(ev);
      },
      localStorage: {
        getItem(k) {
          return map.has(k) ? map.get(k) : null;
        },
        setItem(k, v) {
          const key = String(k);
          const next = String(v);
          const oldValue = map.has(key) ? map.get(key) : null;
          map.set(key, next);
          for (const other of windows) {
            if (other !== win) {
              other.dispatch('storage', { key, oldValue, newValue: next });
            }
          }
        },
        removeItem(k) {
          const key = String(k);
          const oldValue = map.has(key) ? map.get(key) : null;
          map.delete(key);
          for (const other of windows) {
            if (other !== win) {
              other.dispatch('storage', { key, oldValue, newValue: null });
            }
          }
        },
      },
      ...extra,
    };
    win.top = extra.top || win;
    win.self = win;
    windows.add(win);
    return win;
  }
  return { map, makeWindow };
}

function extractAppFunction(src, name) {
  const marker = `function ${name}(`;
  const start = src.indexOf(marker);
  assert.notEqual(start, -1, `Expected function ${name} in renderer/app.js`);
  let depth = 0;
  let began = false;
  for (let i = start; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') {
      depth++;
      began = true;
    } else if (ch === '}') {
      depth--;
      if (began && depth === 0) {
        return src.slice(start, i + 1);
      }
    }
  }
  throw new Error(`Unclosed function ${name}`);
}

function makeFakeElement(id) {
  const classes = new Set();
  return {
    id,
    textContent: '',
    title: '',
    offsetWidth: 100,
    classList: {
      add(...names) { names.forEach((n) => classes.add(n)); },
      remove(...names) { names.forEach((n) => classes.delete(n)); },
      toggle(name, force) {
        const shouldHave = force === undefined ? !classes.has(name) : Boolean(force);
        if (shouldHave) classes.add(name);
        else classes.delete(name);
        return shouldHave;
      },
      contains(name) { return classes.has(name); },
    },
  };
}

test('#474: createWebTabGuard is a complete no-op inside Electron desktop, iframes, and OAuth popups', async () => {
  const bus = createBroadcastBus();
  const storageHub = createSharedStorageHub();

  const electronWin = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const electronGuard = tabGuard.createWebTabGuard({
    window: electronWin,
    isElectron: true,
  });
  const eSnap = await electronGuard.start();
  assert.equal(electronGuard.isEnabled(), false);
  assert.equal(electronGuard.ownsSession(), true);
  assert.equal(electronGuard.isParked(), false);
  assert.equal(eSnap.mode, 'disabled');
  assert.equal(bus.countOpen(tabGuard.CHANNEL_NAME), 0);
  assert.equal(storageHub.map.size, 0);

  const iframeWin = storageHub.makeWindow({ top: {}, BroadcastChannel: bus.BroadcastChannel });
  const iframeGuard = tabGuard.createWebTabGuard({ window: iframeWin, isElectron: false });
  assert.equal(iframeGuard.isEnabled(), false);
  assert.equal(iframeGuard.ownsSession(), true);

  const popupWin = storageHub.makeWindow({ name: 'ants_discord_login', BroadcastChannel: bus.BroadcastChannel });
  const popupGuard = tabGuard.createWebTabGuard({ window: popupWin, isElectron: false });
  assert.equal(popupGuard.isEnabled(), false);
  assert.equal(popupGuard.ownsSession(), true);
});

test('#474: multi-tab detection outside a match prompts cleanly, supports Keep Original Tab, and executes safe session takeover + return', async () => {
  const bus = createBroadcastBus();
  const storageHub = createSharedStorageHub();

  let tab1Superseded = 0;
  let tab1Activated = 0;
  let tab2Superseded = 0;
  let tab2Activated = 0;

  const win1 = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const g1 = tabGuard.createWebTabGuard({
    window: win1,
    isElectron: false,
    probeWaitMs: 40,
    heartbeatMs: 5000,
    getSessionInfo: () => ({ inMatch: false, roomCode: 'room-7' }),
    onSuperseded: () => { tab1Superseded++; },
    onActivated: () => { tab1Activated++; },
  });

  const s1 = await g1.start();
  assert.equal(s1.mode, 'active');
  assert.equal(s1.ownsSession, true);
  assert.equal(tab1Activated, 1);

  const win2 = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const g2 = tabGuard.createWebTabGuard({
    window: win2,
    isElectron: false,
    probeWaitMs: 40,
    heartbeatMs: 5000,
    getSessionInfo: () => ({ inMatch: false, roomCode: '' }),
    onSuperseded: () => { tab2Superseded++; },
    onActivated: () => { tab2Activated++; },
  });

  const s2 = await g2.start();
  assert.equal(s2.mode, 'prompt_duplicate');
  assert.equal(s2.ownsSession, false);
  assert.equal(s2.canTransfer, true);
  assert.equal(s2.peer.tabId, g1.tabId);
  assert.equal(s2.peer.roomCode, 'room-7');
  assert.equal(s2.banner.detail, 'You already have Ants open in another tab. Move your session over here?');
  assert.equal(s2.banner.showMoveHere, true);
  assert.equal(s2.banner.moveHereLabel, 'Move Session Here');
  assert.equal(s2.banner.showKeepOriginal, true);
  assert.equal(s2.banner.keepOriginalLabel, 'Keep Original Tab');
  assert.equal(tab2Activated, 0);

  // Keep Original Tab leaves Tab 1 active and keeps Tab 2 parked
  const parked = g2.keepOriginal();
  assert.equal(parked.mode, 'parked');
  assert.equal(g2.ownsSession(), false);
  assert.equal(g1.ownsSession(), true);
  assert.equal(tab1Superseded, 0);

  // Move Session Here hands off cleanly to Tab 2 and supersedes Tab 1
  const taken = await g2.takeover();
  await new Promise((r) => setImmediate(r));
  assert.equal(taken.mode, 'active');
  assert.equal(g2.ownsSession(), true);
  assert.equal(tab2Activated, 1);
  assert.equal(tab1Superseded, 1);
  assert.equal(g1.ownsSession(), false);
  assert.equal(g1.getState().mode, 'superseded');
  assert.equal(g1.getState().banner.detail, 'Session moved to another tab \u2014 Click to return here');
  assert.equal(g1.getState().banner.clickableBannerReturn, true);

  // Clicking to return on Tab 1 moves session back to Tab 1 and supersedes Tab 2
  const returned = await g1.takeover();
  await new Promise((r) => setImmediate(r));
  assert.equal(returned.mode, 'active');
  assert.equal(g1.ownsSession(), true);
  assert.equal(tab2Superseded, 1);
  assert.equal(g2.getState().mode, 'superseded');

  g1.stop();
  g2.stop();
});

test('#474: mid-match safety lock NEVER allows session transfer when existing tab reports inMatch === true (including race before takeover)', async () => {
  const bus = createBroadcastBus();
  const storageHub = createSharedStorageHub();

  let tab1InMatch = true;
  let tab1Superseded = 0;

  const win1 = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const g1 = tabGuard.createWebTabGuard({
    window: win1,
    isElectron: false,
    probeWaitMs: 40,
    heartbeatMs: 5000,
    getSessionInfo: () => ({ inMatch: tab1InMatch, roomCode: 'room-1' }),
    onSuperseded: () => { tab1Superseded++; },
  });
  await g1.start();

  // Tab 2 opens while Tab 1 is mid-match -> hard safety lock with NO transfer button
  const win2 = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const g2 = tabGuard.createWebTabGuard({
    window: win2,
    isElectron: false,
    probeWaitMs: 40,
    heartbeatMs: 5000,
  });
  const locked = await g2.start();
  assert.equal(locked.mode, 'locked_in_match');
  assert.equal(locked.ownsSession, false);
  assert.equal(locked.canTransfer, false);
  assert.equal(
    locked.banner.detail,
    'You already have an active match running in another tab \u2014 switch back to that tab to keep playing.'
  );
  assert.equal(locked.banner.showMoveHere, false);
  assert.equal(locked.banner.showKeepOriginal, false);

  // Explicit takeover() call is refused while peer is inMatch
  const refused = await g2.takeover();
  assert.equal(refused.mode, 'locked_in_match');
  assert.equal(g2.ownsSession(), false);
  assert.equal(g1.ownsSession(), true);
  assert.equal(tab1Superseded, 0);

  // Forged takeover message on BroadcastChannel is also refused by Tab 1 while inMatch
  const rogue = new bus.BroadcastChannel(tabGuard.CHANNEL_NAME);
  rogue.postMessage({ type: 'takeover', newTabId: 'tab-rogue-9999', ts: Date.now() });
  await new Promise((r) => setImmediate(r));
  assert.equal(g1.ownsSession(), true);
  assert.equal(tab1Superseded, 0);
  rogue.close();

  // Race check: Tab 1 finishes match (inMatch -> false), Tab 3 opens in prompt_duplicate, then Tab 1 starts match 2 before Tab 3 clicks Move Session Here
  tab1InMatch = false;
  g1.notifySessionUpdated();
  await new Promise((r) => setImmediate(r));
  assert.equal(g2.getState().mode, 'prompt_duplicate');

  tab1InMatch = true;
  const raceRefused = await g2.takeover();
  assert.equal(raceRefused.mode, 'locked_in_match');
  assert.equal(g2.ownsSession(), false);
  assert.equal(g1.ownsSession(), true);
  assert.equal(tab1Superseded, 0);

  g1.stop();
  g2.stop();
});

test('#474: localStorage heartbeat fallback detects duplicate tabs without BroadcastChannel and single-tab reload clears own lease', async () => {
  const storageHub = createSharedStorageHub();
  let tab1Superseded = 0;

  const win1 = storageHub.makeWindow({ BroadcastChannel: null });
  const g1 = tabGuard.createWebTabGuard({
    window: win1,
    isElectron: false,
    BroadcastChannel: null,
    probeWaitMs: 10,
    heartbeatMs: 5000,
    getSessionInfo: () => ({ inMatch: false, roomCode: 'room-2' }),
    onSuperseded: () => { tab1Superseded++; },
  });
  const s1 = await g1.start();
  assert.equal(s1.mode, 'active');

  const win2 = storageHub.makeWindow({ BroadcastChannel: null });
  const g2 = tabGuard.createWebTabGuard({
    window: win2,
    isElectron: false,
    BroadcastChannel: null,
    probeWaitMs: 10,
    heartbeatMs: 5000,
  });
  const s2 = await g2.start();
  assert.equal(s2.mode, 'prompt_duplicate');
  assert.equal(s2.peer.roomCode, 'room-2');

  const taken = await g2.takeover();
  assert.equal(taken.mode, 'active');
  assert.equal(tab1Superseded, 1);
  assert.equal(g1.getState().mode, 'superseded');

  // Single-tab reload: stopping g2 on pagehide clears lease so reloaded tab starts active immediately
  win2.dispatch('pagehide', {});
  const win2Reloaded = storageHub.makeWindow({ BroadcastChannel: null });
  const g2Reloaded = tabGuard.createWebTabGuard({
    window: win2Reloaded,
    isElectron: false,
    BroadcastChannel: null,
    probeWaitMs: 10,
  });
  const reloadedSnap = await g2Reloaded.start();
  assert.equal(reloadedSnap.mode, 'active');
  g2Reloaded.stop();
});

test('#474: site_topnav.js /play active match locks duplicate lobby tabs while spectator /play?live= tabs do not lock and cooperate with ants-watch', async () => {
  const bus = createBroadcastBus();
  const storageHub = createSharedStorageHub();

  function makeMinimalTopnavDoc() {
    const header = {
      tagName: 'header',
      className: 'topnav',
      attrs: { 'class': 'topnav' },
      children: [],
      listeners: {},
      classList: makeFakeElement('topnav').classList,
      getAttribute(k) { return this.attrs[k] || null; },
      setAttribute(k, v) { this.attrs[k] = String(v); },
      appendChild(c) { c.parentNode = this; this.children.push(c); return c; },
      querySelector() { return null; },
      addEventListener(t, f) { (this.listeners[t] = this.listeners[t] || []).push(f); },
    };
    return {
      hidden: false,
      body: { classList: makeFakeElement('body').classList },
      querySelector(sel) { return sel === 'header.topnav' ? header : null; },
      getElementById() { return null; },
      createElement(tag) {
        return {
          tagName: tag,
          attrs: {},
          children: [],
          classList: makeFakeElement(tag).classList,
          setAttribute(k, v) { this.attrs[k] = String(v); },
          getAttribute(k) { return this.attrs[k] || null; },
          appendChild(c) { c.parentNode = this; this.children.push(c); return c; },
          addEventListener() {},
        };
      },
      createElementNS(_ns, tag) { return this.createElement(tag); },
      createTextNode(t) { return { textContent: t }; },
      addEventListener() {},
    };
  }

  // 1. Active match tab on /play?join=/ws&room=alpha9
  const playWin = storageHub.makeWindow({
    BroadcastChannel: bus.BroadcastChannel,
    ANTS_ARGS: ['--join-url', 'wss://play.playants.org/ws', '--room', 'alpha9'],
    location: { protocol: 'https:', host: 'play.playants.org', hostname: 'play.playants.org', search: '?join=/ws&room=alpha9' },
    navigator: { userAgent: 'Mozilla/5.0' },
    fetch: async () => ({ ok: false }),
  });
  TOPNAV.init(playWin, makeMinimalTopnavDoc());

  const lobbyWin = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const lobbyGuard = tabGuard.createWebTabGuard({
    window: lobbyWin,
    isElectron: false,
    probeWaitMs: 40,
  });
  const lobbySnap = await lobbyGuard.start();
  assert.equal(lobbySnap.mode, 'locked_in_match');
  assert.equal(lobbySnap.peer.roomCode, 'alpha9');
  assert.equal(lobbySnap.canTransfer, false);

  // Clean up /play match tab
  playWin.dispatch('pagehide', {});
  lobbyGuard.stop();

  // 2. Spectator tab on /play?live=CLASSIC-20261219-010203Z must NOT lock lobby tabs!
  const specWin = storageHub.makeWindow({
    BroadcastChannel: bus.BroadcastChannel,
    location: { protocol: 'https:', host: 'play.playants.org', hostname: 'play.playants.org', search: '?live=CLASSIC-20261219-010203Z' },
    history: { length: 1 },
    navigator: { userAgent: 'Mozilla/5.0' },
    fetch: async () => ({ ok: false }),
  });
  TOPNAV.init(specWin, makeMinimalTopnavDoc());

  const lobbyWin2 = storageHub.makeWindow({ BroadcastChannel: bus.BroadcastChannel });
  const lobbyGuard2 = tabGuard.createWebTabGuard({
    window: lobbyWin2,
    isElectron: false,
    probeWaitMs: 40,
  });
  const lobbySnap2 = await lobbyGuard2.start();
  assert.equal(lobbySnap2.mode, 'active');
  lobbyGuard2.stop();
});

test('#474: app.js renderWebTabGuardBanner, parkWebLobbySession, ants-watch responder, and web packaging invariants', () => {
  assert.match(INDEX_HTML, /id="duplicateTabBar"/);
  assert.match(INDEX_HTML, /id="btnTabGuardMoveHere"/);
  assert.match(INDEX_HTML, /id="btnTabGuardKeepOriginal"/);
  assert.match(INDEX_HTML, /src="\.\.\/src\/web_tab_guard\.js"/);
  assert.match(STYLES_CSS, /\.duplicate-tab-bar\s*\{/);
  assert.match(STYLES_CSS, /\.duplicate-tab-bar\.is-match-locked/);

  const dockerfile = fs.readFileSync(path.join(REPO, 'Dockerfile'), 'utf8');
  assert.match(dockerfile, /electron-client\/src\/web_tab_guard\.js/);
  const buildSite = fs.readFileSync(path.join(REPO, 'build_site.sh'), 'utf8');
  assert.match(buildSite, /electron-client\/src\/web_tab_guard\.js/);
  const devStack = fs.readFileSync(path.join(ROOT, 'scripts', 'dev_stack.js'), 'utf8');
  assert.match(devStack, /\/src\/web_tab_guard\.js/);
  const ciYml = fs.readFileSync(path.join(REPO, '.github', 'workflows', 'ci.yml'), 'utf8');
  assert.match(ciYml, /src\/web_tab_guard\.js/);

  const dom = new Map();
  for (const id of [
    'duplicateTabBar',
    'duplicateTabTitle',
    'duplicateTabDetail',
    'btnTabGuardMoveHere',
    'btnTabGuardKeepOriginal',
  ]) {
    const el = makeFakeElement(id);
    if (id === 'duplicateTabBar') el.classList.add('hidden');
    dom.set(id, el);
  }

  let disconnectedChat = 0;
  let disconnectedLobby = 0;
  let stoppedPoller = 0;
  let chatStatusMode = '';

  const ctx = {
    window: { AntsWebTabGuard: tabGuard },
    $: (id) => dom.get(id) || null,
    platform: { isElectron: false },
    clearTimeout,
    setTimeout,
    state: {
      gameLaunchKind: '',
      gameRunning: false,
      gameLaunching: false,
      pollScheduler: { stop() { stoppedPoller++; } },
      pollTimer: null,
      activeView: 'lobby',
      lobbyClient: {},
      lobby: { roomCode: 'room-4', starting: false, seats: [] },
      webTabGuard: {
        enabled: true,
        mode: 'superseded',
        ownsSession: false,
        banner: tabGuard.describeBannerForState({ mode: 'superseded' }),
      },
      onlinePlayers: [{ name: 'Alice' }],
      onlineGuestRows: [{ name: 'Guest' }],
      onlineCount: 5,
    },
    closeColorPopover() {},
    closeMapPickerModal() {},
    clearLobbyReturnRetryTimer() {},
    disconnectLobbyClient() { disconnectedLobby++; },
    createDefaultSeats: () => [],
    setActiveView(v) { ctx.state.activeView = v; },
    syncActiveRoomBar() {},
    disconnectGlobalChat() { disconnectedChat++; },
    clearOnlinePresenceOnDisconnect() {},
    renderGlobalChatStatus(m) { chatStatusMode = m; },
    renderSidebarPlayers() {},
    updateNavStats() {},
    updateProfileHeader() {},
  };

  const fnCode = [
    'isCurrentTabInActiveMatch',
    'isWebTabSessionParked',
    'renderWebTabGuardBanner',
    'parkWebLobbySession',
  ].map((n) => extractAppFunction(APP_JS, n)).join('\n');
  vm.runInNewContext(fnCode, ctx);

  ctx.parkWebLobbySession();
  assert.equal(stoppedPoller, 1);
  assert.equal(disconnectedLobby, 1);
  assert.equal(disconnectedChat, 1);
  assert.equal(chatStatusMode, 'paused');
  assert.equal(ctx.state.lobby.roomCode, '');
  assert.equal(ctx.state.activeView, 'hub');
  assert.equal(dom.get('duplicateTabBar').classList.contains('hidden'), false);
  assert.equal(dom.get('duplicateTabDetail').textContent, 'Session moved to another tab \u2014 Click to return here');
  assert.equal(dom.get('duplicateTabDetail').classList.contains('is-clickable'), true);
});
