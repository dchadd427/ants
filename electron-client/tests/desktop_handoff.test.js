'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const ROOT = path.resolve(__dirname, '..', '..');
const APP_JS_PATH = path.join(__dirname, '..', 'renderer', 'app.js');
const INDEX_HTML_PATH = path.join(__dirname, '..', 'renderer', 'index.html');
const TOPNAV_JS_PATH = path.join(ROOT, 'web', 'site', 'site_topnav.js');

function extractFunctionSource(src, signature) {
  const start = src.indexOf(signature);
  assert.ok(start >= 0, `Could not find ${signature}`);
  const braceStart = src.indexOf('{', start);
  let depth = 0;
  let inSingle = false;
  let inDouble = false;
  let inTemplate = false;
  let inLineComment = false;
  let inBlockComment = false;
  let escaped = false;
  for (let i = braceStart; i < src.length; i++) {
    const ch = src[i];
    const next = src[i + 1];
    if (inLineComment) {
      if (ch === '\n') inLineComment = false;
      continue;
    }
    if (inBlockComment) {
      if (ch === '*' && next === '/') {
        inBlockComment = false;
        i++;
      }
      continue;
    }
    if (inSingle) {
      if (!escaped && ch === "'") inSingle = false;
      escaped = !escaped && ch === '\\';
      continue;
    }
    if (inDouble) {
      if (!escaped && ch === '"') inDouble = false;
      escaped = !escaped && ch === '\\';
      continue;
    }
    if (inTemplate) {
      if (!escaped && ch === '`') inTemplate = false;
      escaped = !escaped && ch === '\\';
      continue;
    }
    if (ch === '/' && next === '/') {
      inLineComment = true;
      i++;
      continue;
    }
    if (ch === '/' && next === '*') {
      inBlockComment = true;
      i++;
      continue;
    }
    if (ch === "'") { inSingle = true; escaped = false; continue; }
    if (ch === '"') { inDouble = true; escaped = false; continue; }
    if (ch === '`') { inTemplate = true; escaped = false; continue; }
    if (ch === '{') depth++;
    else if (ch === '}') {
      depth--;
      if (depth === 0) return src.slice(start, i + 1);
    }
  }
  throw new Error(`Unterminated function: ${signature}`);
}

function makeClassList(initial = []) {
  const set = new Set(initial);
  return {
    add: (...cls) => cls.forEach((c) => set.add(c)),
    remove: (...cls) => cls.forEach((c) => set.delete(c)),
    contains: (c) => set.has(c),
    toggle: (c, force) => {
      if (force === undefined) {
        if (set.has(c)) { set.delete(c); return false; }
        set.add(c);
        return true;
      }
      if (force) set.add(c);
      else set.delete(c);
      return Boolean(force);
    },
  };
}

function makeFakeElement(id, initialClasses = []) {
  const attrs = {};
  const listeners = {};
  return {
    id,
    classList: makeClassList(initialClasses),
    textContent: '',
    attrs,
    setAttribute(k, v) { attrs[k] = String(v); },
    getAttribute(k) { return Object.prototype.hasOwnProperty.call(attrs, k) ? attrs[k] : null; },
    removeAttribute(k) { delete attrs[k]; },
    addEventListener(type, fn) { (listeners[type] = listeners[type] || []).push(fn); },
    click() { (listeners.click || []).forEach((fn) => fn()); },
  };
}

function loadDesktopHandoffHarness(options = {}) {
  const appJs = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'desktop_handoff.js'), 'utf8');
  const fns = [
    extractFunctionSource(appJs, 'function computeDesktopHandoffPlan('),
    extractFunctionSource(appJs, 'function renderDesktopHandoffBar('),
    extractFunctionSource(appJs, 'function clearDesktopHandoffBar('),
    extractFunctionSource(appJs, 'function renderWebDesktopAppCta('),
    extractFunctionSource(appJs, 'async function openInstalledDesktopApp('),
  ].join('\n\n');

  const elements = {
    webDesktopAppCta: makeFakeElement('webDesktopAppCta', ['web-app-cta', 'hidden']),
    btnOpenDesktopApp: makeFakeElement('btnOpenDesktopApp', ['btn-sm', 'hidden']),
    btnDownloadDesktopApp: makeFakeElement('btnDownloadDesktopApp', ['btn-sm']),
    btnLaunchInstalledApp: makeFakeElement('btnLaunchInstalledApp', ['btn-app-link']),
    desktopHandoffBar: makeFakeElement('desktopHandoffBar', ['active-room-bar', 'desktop-handoff-bar', 'hidden']),
    desktopHandoffRoomPill: makeFakeElement('desktopHandoffRoomPill', ['active-room-slot-pill']),
    desktopHandoffNote: makeFakeElement('desktopHandoffNote', ['desktop-handoff-note']),
  };

  const events = [];
  const toasts = [];
  const state = {
    activeView: options.activeView || 'lobby',
    gameRunning: Boolean(options.gameRunning),
    desktopAppDetected: Boolean(options.desktopAppDetected),
    desktopHandoff: null,
    lobby: {
      roomCode: options.roomCode || '',
      slotNumber: options.slotNumber || null,
      connected: Boolean(options.roomCode),
      ...(options.lobby || {}),
    },
  };

  const win = {
    location: {
      _href: 'https://play.playants.org/',
      get href() { return this._href; },
      set href(val) {
        this._href = val;
        events.push({ type: 'navigate', href: val });
      },
    },
  };

  const sandbox = {
    DESKTOP_BEACON_URL: 'http://127.0.0.1:41998',
    platform: { isElectron: Boolean(options.isElectron) },
    state,
    window: win,
    $: (id) => elements[id] || null,
    syncLegalLinks: () => { events.push({ type: 'syncLegalLinks' }); },
    detectWebDownloadLabel: () => 'Download App (Windows)',
    parseRoomSlotSafe: (code) => {
      const m = /^room-(\d+)$/i.exec(String(code || '').trim());
      return m ? Number(m[1]) : 0;
    },
    leaveLobby: () => {
      events.push({ type: 'leaveLobby', roomCode: state.lobby.roomCode });
      state.lobby.roomCode = '';
      state.lobby.slotNumber = null;
      state.lobby.connected = false;
      state.activeView = 'hub';
      state.desktopHandoff = null;
    },
    showToast: (msg, isError) => {
      toasts.push({ msg, isError: Boolean(isError) });
      events.push({ type: 'toast', msg });
    },
    fetch: async (url, init) => {
      events.push({ type: 'fetch', url, body: init && init.body ? JSON.parse(init.body) : null });
      if (typeof options.fetchImpl === 'function') {
        return options.fetchImpl(url, init);
      }
      throw new Error('beacon unreachable');
    },
    AbortController,
    setTimeout,
    clearTimeout,
    Date,
    encodeURIComponent,
  };

  vm.createContext(sandbox);
  vm.runInContext(
    `${fns}\nthis.__exports = { computeDesktopHandoffPlan, renderDesktopHandoffBar, clearDesktopHandoffBar, renderWebDesktopAppCta, openInstalledDesktopApp };`,
    sandbox
  );

  return {
    api: sandbox.__exports,
    state,
    elements,
    events,
    toasts,
    win,
  };
}

test('#147: Electron hides webDesktopAppCta / Open Installed App and ignores handoff calls', async () => {
  const h = loadDesktopHandoffHarness({
    isElectron: true,
    roomCode: 'room-4',
    slotNumber: 4,
    activeView: 'lobby',
  });
  // Simulate CTA accidentally unhidden before renderWebDesktopAppCta runs
  h.elements.webDesktopAppCta.classList.remove('hidden');
  h.elements.btnLaunchInstalledApp.classList.remove('hidden');

  h.api.renderWebDesktopAppCta();

  assert.equal(h.elements.webDesktopAppCta.classList.contains('hidden'), true);
  assert.equal(h.elements.webDesktopAppCta.getAttribute('aria-hidden'), 'true');
  assert.equal(h.elements.btnOpenDesktopApp.classList.contains('hidden'), true);
  assert.equal(h.elements.btnDownloadDesktopApp.classList.contains('hidden'), true);
  assert.equal(h.elements.btnLaunchInstalledApp.classList.contains('hidden'), true);

  // Calling openInstalledDesktopApp inside Electron must be a complete no-op
  await h.api.openInstalledDesktopApp({ tryBeacon: false });
  assert.equal(h.state.lobby.roomCode, 'room-4', 'Electron must not leave its own lobby');
  assert.equal(h.events.filter((e) => e.type === 'leaveLobby' || e.type === 'navigate').length, 0);
});

test('#147: Web Open Installed App leaves lobby BEFORE ants3d:// deep link and shows Rejoin banner', async () => {
  const h = loadDesktopHandoffHarness({
    isElectron: false,
    roomCode: 'room-5',
    slotNumber: 5,
    activeView: 'lobby',
  });

  await h.api.openInstalledDesktopApp({ tryBeacon: false });

  // Web tab must leave the lobby BEFORE navigating to ants3d:// so the seat is released first
  const leaveIdx = h.events.findIndex((e) => e.type === 'leaveLobby');
  const navIdx = h.events.findIndex((e) => e.type === 'navigate');
  assert.ok(leaveIdx >= 0, 'leaveLobby must be called');
  assert.ok(navIdx > leaveIdx, 'ants3d:// navigation must happen after leaveLobby releases seat');
  assert.equal(h.events[leaveIdx].roomCode, 'room-5');
  assert.equal(h.events[navIdx].href, 'ants3d://join/room-5');

  // Room state cleared; handoff banner visible with Lobby #5
  assert.equal(h.state.lobby.roomCode, '');
  assert.equal(h.state.activeView, 'hub');
  assert.deepEqual(
    { roomCode: h.state.desktopHandoff.roomCode, slotNumber: h.state.desktopHandoff.slotNumber },
    { roomCode: 'room-5', slotNumber: 5 }
  );
  assert.equal(h.elements.desktopHandoffBar.classList.contains('hidden'), false);
  assert.equal(h.elements.desktopHandoffRoomPill.textContent, 'Lobby #5');

  // Dismiss hides and clears banner
  h.api.clearDesktopHandoffBar();
  assert.equal(h.state.desktopHandoff, null);
  assert.equal(h.elements.desktopHandoffBar.classList.contains('hidden'), true);
});

test('#147: Web handoff works even when seated in an open lobby while browsing Hub/History', async () => {
  const h = loadDesktopHandoffHarness({
    isElectron: false,
    roomCode: 'p2-deadbeef1234',
    slotNumber: null,
    activeView: 'history',
  });

  await h.api.openInstalledDesktopApp({ tryBeacon: false });

  assert.equal(h.events.some((e) => e.type === 'leaveLobby' && e.roomCode === 'p2-deadbeef1234'), true);
  assert.equal(h.win.location.href, 'ants3d://join/p2-deadbeef1234');
  assert.equal(h.elements.desktopHandoffBar.classList.contains('hidden'), false);
  assert.equal(h.elements.desktopHandoffRoomPill.textContent, 'Room p2-deadbeef1234');
});

test('#147: Web Open Desktop App (beacon) leaves lobby BEFORE POST /open and skips ants3d:// when ok', async () => {
  const h = loadDesktopHandoffHarness({
    isElectron: false,
    desktopAppDetected: true,
    roomCode: 'room-2',
    slotNumber: 2,
    activeView: 'lobby',
    fetchImpl: async () => ({ ok: true }),
  });

  await h.api.openInstalledDesktopApp({ tryBeacon: true });

  const leaveIdx = h.events.findIndex((e) => e.type === 'leaveLobby');
  const fetchIdx = h.events.findIndex((e) => e.type === 'fetch');
  assert.ok(leaveIdx >= 0 && fetchIdx > leaveIdx, 'leaveLobby must execute before POST /open');
  assert.equal(h.events[fetchIdx].url, 'http://127.0.0.1:41998/open');
  assert.deepEqual(h.events[fetchIdx].body, { room: 'room-2' });
  assert.equal(h.events.some((e) => e.type === 'navigate'), false, 'no ants3d:// fallback when beacon succeeded');
  assert.equal(h.elements.desktopHandoffBar.classList.contains('hidden'), false);
});

test('#147: Web Open Installed App outside any room opens ants3d://open without leaving or showing banner', async () => {
  const h = loadDesktopHandoffHarness({
    isElectron: false,
    roomCode: '',
    activeView: 'hub',
  });

  await h.api.openInstalledDesktopApp({ tryBeacon: false });

  assert.equal(h.events.some((e) => e.type === 'leaveLobby'), false);
  assert.equal(h.win.location.href, 'ants3d://open');
  assert.equal(h.state.desktopHandoff, null);
  assert.equal(h.elements.desktopHandoffBar.classList.contains('hidden'), true);
});

test('#147: site_topnav.js hides webDesktopAppCta & Open Installed App inside Electron contexts', () => {
  const topnavApi = require(TOPNAV_JS_PATH);

  function runTopnav({ ua, antsApi, isElectronPlatform }) {
    const cta = makeFakeElement('webDesktopAppCta', ['web-app-cta', 'hidden']);
    const launchBtn = makeFakeElement('btnLaunchInstalledApp', ['btn-app-link']);
    const header = {
      classList: makeClassList(['topnav']),
      getAttribute: (k) => (k === 'data-topnav-page' ? 'play' : null),
      querySelector: () => null,
      appendChild: () => {},
    };
    const byId = { webDesktopAppCta: cta, btnLaunchInstalledApp: launchBtn };
    const makeDomNode = (tag) => {
      const node = makeFakeElement('', []);
      node.tagName = String(tag || '').toUpperCase();
      node.children = [];
      node.appendChild = (c) => { node.children.push(c); return c; };
      node.querySelector = () => null;
      return node;
    };
    const doc = {
      body: { classList: makeClassList([]) },
      createElement: makeDomNode,
      createTextNode: (t) => ({ nodeValue: String(t || '') }),
      querySelector: (sel) => (sel === 'header.topnav' ? header : null),
      getElementById: (id) => byId[id] || null,
      addEventListener: () => {},
    };
    const win = {
      navigator: { userAgent: ua },
      location: { hostname: 'play.playants.org', host: 'play.playants.org', search: '', href: 'https://play.playants.org/play' },
      antsApi: antsApi || undefined,
      AntsPlatform: isElectronPlatform ? { isElectron: true } : undefined,
      document: doc,
      addEventListener: () => {},
      setInterval: () => 0,
      clearInterval: () => {},
      fetch: () => Promise.resolve({ ok: false }),
    };
    topnavApi.init(win, doc);
    launchBtn.click();
    return { cta, launchBtn, href: win.location.href };
  }

  const desktopBrowser = runTopnav({ ua: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Chrome/130.0.0.0' });
  assert.equal(desktopBrowser.cta.classList.contains('hidden'), false, 'Desktop browser shows CTA');
  assert.equal(desktopBrowser.href, 'ants3d://open', 'Desktop browser button triggers ants3d://open');

  const electronUa = runTopnav({ ua: 'Mozilla/5.0 Ants/1.2.15 Electron/33.0.0 Chrome/130.0.0.0' });
  assert.equal(electronUa.cta.classList.contains('hidden'), true, 'Electron UA hides CTA');
  assert.equal(electronUa.launchBtn.classList.contains('hidden'), true, 'Electron UA hides Open Installed App');
  assert.equal(electronUa.href, 'https://play.playants.org/play', 'Electron click is a no-op');

  const electronBridge = runTopnav({ ua: 'Mozilla/5.0 Chrome/130.0.0.0', antsApi: {} });
  assert.equal(electronBridge.cta.classList.contains('hidden'), true, 'window.antsApi hides CTA');
  assert.equal(electronBridge.href, 'https://play.playants.org/play');

  const electronPlatform = runTopnav({ ua: 'Mozilla/5.0 Chrome/130.0.0.0', isElectronPlatform: true });
  assert.equal(electronPlatform.cta.classList.contains('hidden'), true, 'AntsPlatform.isElectron hides CTA');
  assert.equal(electronPlatform.href, 'https://play.playants.org/play');
});

test('#147: index.html includes #desktopHandoffBar with Rejoin/Dismiss controls and app.js wires them', () => {
  const html = fs.readFileSync(INDEX_HTML_PATH, 'utf8');
  const appJs = fs.readFileSync(APP_JS_PATH, 'utf8');
  assert.match(html, /id="desktopHandoffBar"/);
  assert.match(html, /id="btnDesktopHandoffRejoin"/);
  assert.match(html, /id="btnDesktopHandoffDismiss"/);
  assert.match(appJs, /btnDesktopHandoffRejoin/);
  assert.match(appJs, /joinOnlineRoom\(handoff\.roomCode,\s*handoff\.slotNumber\)/);
  assert.match(appJs, /btnLaunchInstalledApp[\s\S]*openInstalledDesktopApp\(\{\s*tryBeacon:\s*false\s*\}\)/);
});
