'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const APP_JS_PATH = path.resolve(__dirname, '..', 'renderer', 'app.js');
const APP_SRC = fs.readFileSync(APP_JS_PATH, 'utf8');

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

function createFakeTimers() {
  let nextId = 1;
  const timers = new Map();
  return {
    setTimeout(fn, ms) {
      const id = nextId++;
      timers.set(id, { id, fn, ms: Number(ms) || 0, cleared: false });
      return id;
    },
    clearTimeout(id) {
      const entry = timers.get(id);
      if (entry) entry.cleared = true;
      timers.delete(id);
    },
    fireAll(predicate = () => true) {
      const entries = Array.from(timers.values()).filter(predicate);
      for (const entry of entries) {
        if (!entry.cleared && timers.has(entry.id)) {
          timers.delete(entry.id);
          entry.fn();
        }
      }
      return entries.length;
    },
    pending() {
      return Array.from(timers.values()).filter((e) => !e.cleared);
    },
  };
}

function createDeferred() {
  let resolve;
  let reject;
  const promise = new Promise((res, rej) => {
    resolve = res;
    reject = rej;
  });
  return { promise, resolve, reject };
}

function flushMicrotasks(rounds = 8) {
  let p = Promise.resolve();
  for (let i = 0; i < rounds; i++) {
    p = p.then(() => undefined);
  }
  return p;
}

function makeAuthLobbyHarness(opts = {}) {
  const timers = createFakeTimers();
  const createdClients = [];
  const fetchCalls = [];
  let profileUpdates = 0;
  let rejoinRefreshes = 0;

  class FakeLobbyClient {
    constructor(cfg) {
      this.cfg = cfg;
      this.code = cfg.code;
      this.name = cfg.name;
      this.pass = cfg.pass || '';
      this.status = 'connecting';
      this.room = null;
      this.handlers = {};
      this.setPassCalls = [];
      this.renameCalls = [];
      this.left = false;
      this.dropped = false;
      createdClients.push(this);
    }
    on(ev, fn) {
      if (!this.handlers[ev]) this.handlers[ev] = [];
      this.handlers[ev].push(fn);
    }
    canAct() {
      return this.status === 'online';
    }
    isLeader() {
      return Boolean(this.room && this.room.leader === this.room.you);
    }
    setPass(pass) {
      this.setPassCalls.push(pass);
      this.pass = typeof pass === 'string' ? pass : '';
    }
    rename(name, pass) {
      this.renameCalls.push({ name, pass });
      this.name = name;
      if (typeof pass === 'string') this.pass = pass;
      return true;
    }
    setPublic() { return true; }
    connect() { this.connected = true; }
    start() { return true; }
    leave() { this.left = true; this.status = 'closed'; }
    drop() { this.dropped = true; this.status = 'closed'; }
  }

  const state = {
    moderated: false,
    platformInfo: { devMode: false },
    devUser: '',
    settings: { serverUrl: 'wss://play.example.test' },
    wsAuthenticated: false,
    wsReconnecting: false,
    myWhoRowId: null,
    discordUser: null,
    myGuestHandle: 'Guest 725211',
    initialAuthResolved: false,
    initialAuthSignedIn: false,
    initialAuthProbePromise: null,
    playIdentity: { name: '', pass: '', fetchedAt: 0 },
    hub: { online: true, lobbies: [], live: [] },
    lobbyConnectSeq: 0,
    lobbyClient: null,
    lobby: {
      connecting: false,
      connected: false,
      starting: false,
      wsPath: '/ws',
      selectedMapName: 'map.lvl',
      roomTitle: '',
      visibility: 'invite',
      pendingVisibility: '',
      roomCode: 'room-1',
    },
    activeView: 'lobby',
  };

  const sessionStore = new Map(Object.entries(opts.sessionStorage || {}));
  const windowObj = {
    location: { search: opts.search || '', pathname: '/live', hash: '' },
    sessionStorage: {
      getItem: (k) => (sessionStore.has(k) ? sessionStore.get(k) : null),
      setItem: (k, v) => sessionStore.set(k, String(v)),
      removeItem: (k) => sessionStore.delete(k),
    },
    history: { state: null, replaceState() {} },
    AntsLobbyNet: {
      LobbyClient: FakeLobbyClient,
      bytesOfHex: (hex) => {
        const out = new Uint8Array(hex.length / 2);
        for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.slice(i * 2, i * 2 + 2), 16);
        return out;
      },
      REJECT: { Full: 1, VersionMismatch: 2, MatchRunning: 3, Kicked: 4, BadRequest: 5, NoSuchRoom: 6, Superseded: 9 },
    },
    AntsTurnstile: null,
  };

  const openUnifiedLobbyCalls = [];
  const context = {
    console,
    Date,
    Math,
    Number,
    String,
    Boolean,
    Array,
    Object,
    JSON,
    URLSearchParams,
    Uint8Array,
    Promise,
    setTimeout: timers.setTimeout,
    clearTimeout: timers.clearTimeout,
    state,
    window: windowObj,
    platform: {
      isElectron: Boolean(opts.isElectron),
      fetchHubPlayIdentity: async () => {
        fetchCalls.push(Date.now());
        return opts.fetchHubPlayIdentity ? opts.fetchHubPlayIdentity(fetchCalls.length) : { ok: true, authed: false };
      },
    },
    modalsCtrl: null,
    nameSheetCtrl: null,
    clearWelcomeFallbackTimer() {},
    tryShowGuestWelcomeWhenReady() {},
    updateProfileHeader() { profileUpdates++; },
    refreshRejoinMatchOffer() { rejoinRefreshes++; },
    parseHubYouPayload(you, prev) {
      return { ...(prev || {}), ...you };
    },
    loadStoredGuestName: () => 'Guest 725211',
    resolveGuestDisplayNameSafe: (name) => name || 'Guest 725211',
    normalizeShardWsPath: (p) => (typeof p === 'string' && /^\/ws(?:\/[a-z0-9_-]{1,32})?$/.test(p.trim()) ? p.trim() : '/ws'),
    toGameWsUrl: (_base, wsPath) => `wss://play.example.test${wsPath}`,
    getLocalPlatformByte: () => 0,
    clearLobbyReturnRetryTimer() {},
    startLobbyPassRefreshTimer() {},
    stopLobbyPassRefreshTimer() {},
    getTeamsApi: () => null,
    pushLobbyPlan() {},
    pollHubState() {},
    showToast() {},
    updateLaunchSummary() {},
    renderLobbyView() {},
    appendLobbyNotice() {},
    applyServerRoomToState() {},
    clearWebReturn() {},
    handleLobbyRoomEvent() {},
    saveLobbyReturnKey() {},
    renderSidebarPlayers() {},
    sendHubPresence() {},
    joinOnlineRoom() {},
    launchTutorial() {},
    setActiveView() {},
    openUnifiedLobby(arg) {
      openUnifiedLobbyCalls.push(arg);
      return context.out.connectLobbyClient({
        code: arg.joinCode,
        visibility: arg.visibility,
        isJoining: Boolean(arg.joinCode),
        seatKey: arg.seatKey || '',
        returningFromMatch: Boolean(arg.returningFromMatch),
        wsPath: arg.wsPath || '',
      });
    },
  };

  const script = [
    extractFunctionSource(APP_SRC, 'isKnownSignedIn'),
    extractFunctionSource(APP_SRC, 'getActivePlayDisplayName'),
    extractFunctionSource(APP_SRC, 'markInitialAuthResolved'),
    extractFunctionSource(APP_SRC, 'probeInitialHubAuth'),
    extractFunctionSource(APP_SRC, 'refreshPlayIdentity'),
    extractFunctionSource(APP_SRC, 'disconnectLobbyClient'),
    extractFunctionSource(APP_SRC, 'connectLobbyClient'),
    extractFunctionSource(APP_SRC, 'applyInitialDeepLinks'),
    'this.out = { isKnownSignedIn, getActivePlayDisplayName, markInitialAuthResolved, probeInitialHubAuth, refreshPlayIdentity, disconnectLobbyClient, connectLobbyClient, applyInitialDeepLinks };',
  ].join('\n\n');

  vm.createContext(context);
  vm.runInContext(script, context, { filename: 'app.js#post-match-guest-flash' });

  return {
    state,
    timers,
    createdClients,
    fetchCalls,
    openUnifiedLobbyCalls,
    getProfileUpdates: () => profileUpdates,
    getRejoinRefreshes: () => rejoinRefreshes,
    ...context.out,
  };
}

test('Issue #726: post-match return waits for probeInitialHubAuth before sending Hello', async () => {
  const authDeferred = createDeferred();
  const seatKey = 'ab'.repeat(16);
  const h = makeAuthLobbyHarness({
    sessionStorage: {
      'ants.lobby': JSON.stringify({ c: 'room-7', k: seatKey, w: '/ws/s2', t: Date.now() }),
    },
    fetchHubPlayIdentity: () => authDeferred.promise,
  });

  // Simulate activateWebLobbySession order: probe starts, then deep link runs synchronously.
  const probePromise = h.probeInitialHubAuth();
  const probeDupPromise = h.probeInitialHubAuth();
  assert.equal(h.fetchCalls.length, 1, 'concurrent probeInitialHubAuth calls must deduplicate');

  h.applyInitialDeepLinks();
  await flushMicrotasks();

  assert.equal(h.openUnifiedLobbyCalls.length, 1);
  assert.equal(h.openUnifiedLobbyCalls[0].returningFromMatch, true);
  assert.equal(h.createdClients.length, 0, 'connectLobbyClient must wait for in-flight auth probe before instantiating LobbyClient');

  // HTTP /hub/me resolves BEFORE WS welcome (wsAuthenticated is still false).
  authDeferred.resolve({
    ok: true,
    authed: true,
    name: 'Dethcon',
    pass: 'verified-pass-1',
    you: { name: 'Dethcon', nick: 'Dethcon', tag: '' },
  });

  await Promise.all([probePromise, probeDupPromise]);
  await flushMicrotasks();

  assert.equal(h.state.initialAuthProbePromise, null, 'initialAuthProbePromise must be cleared in finally');
  assert.equal(h.state.initialAuthResolved, true);
  assert.equal(h.state.initialAuthSignedIn, true);
  assert.equal(h.state.wsAuthenticated, false);
  assert.equal(h.createdClients.length, 1);
  assert.equal(h.createdClients[0].cfg.name, 'Dethcon', 'first Hello must use real account name, never Guest');
  assert.equal(h.createdClients[0].cfg.pass, 'verified-pass-1', 'first Hello must include verified playPass from HTTP auth');
  assert.equal(h.createdClients[0].cfg.keyOnly, true);
  assert.equal(h.timers.pending().some((t) => t.ms === 1500), false, 'auth wait timer must be cleared once probe resolves');
});

test('Issue #726: refreshPlayIdentity recognizes HTTP-resolved auth via isKnownSignedIn', async () => {
  const h = makeAuthLobbyHarness({
    fetchHubPlayIdentity: async () => ({
      ok: true,
      authed: true,
      name: 'Dethcon',
      pass: 'refreshed-pass-2',
      you: { name: 'Dethcon' },
    }),
  });
  h.state.initialAuthSignedIn = true;
  h.state.discordUser = { name: 'Dethcon', nick: 'Dethcon' };
  h.state.wsAuthenticated = false;

  const identity = await h.refreshPlayIdentity({ renameLobby: false });
  assert.equal(identity.name, 'Dethcon');
  assert.equal(identity.pass, 'refreshed-pass-2');
  assert.equal(h.fetchCalls.length, 1);
});

test('Issue #726: timeout fallback proceeds as guest and late auth arrival renames active seat', async () => {
  const authDeferred = createDeferred();
  const h = makeAuthLobbyHarness({
    fetchHubPlayIdentity: () => authDeferred.promise,
  });

  const probePromise = h.probeInitialHubAuth();
  const connectPromise = h.connectLobbyClient({
    code: 'room-8',
    visibility: 'invite',
    isJoining: true,
    returningFromMatch: true,
    seatKey: 'cd'.repeat(16),
  });

  await flushMicrotasks();
  assert.equal(h.createdClients.length, 0, 'should wait while auth probe is still pending');

  // Trigger the 1500ms timeout fallback.
  assert.equal(h.timers.fireAll((t) => t.ms === 1500), 1);
  await connectPromise;

  assert.equal(h.createdClients.length, 1, 'must proceed cleanly after auth timeout');
  const client = h.createdClients[0];
  assert.equal(client.cfg.name, 'Guest 725211');
  assert.equal(client.cfg.pass, '');

  // Seat becomes online with the fallback guest name before auth finishes.
  client.status = 'online';

  // Late HTTP /hub/me resolves with authenticated leader identity.
  authDeferred.resolve({
    ok: true,
    authed: true,
    name: 'Dethcon',
    pass: 'late-pass-9',
    you: { name: 'Dethcon', nick: 'Dethcon' },
  });
  await probePromise;

  assert.deepEqual(client.setPassCalls, ['late-pass-9']);
  assert.deepEqual(client.renameCalls, [{ name: 'Dethcon', pass: 'late-pass-9' }]);
  assert.equal(client.name, 'Dethcon');
  assert.equal(client.pass, 'late-pass-9');
  assert.equal(h.state.initialAuthProbePromise, null);
});

test('Issue #726: stale connectLobbyClient aborts cleanly if disconnected while awaiting auth probe', async () => {
  const authDeferred = createDeferred();
  const h = makeAuthLobbyHarness({
    fetchHubPlayIdentity: () => authDeferred.promise,
  });

  const probePromise = h.probeInitialHubAuth();
  const staleConnect = h.connectLobbyClient({
    code: 'room-9',
    visibility: 'invite',
    isJoining: true,
    returningFromMatch: true,
    seatKey: 'ef'.repeat(16),
  });

  await flushMicrotasks();
  assert.equal(h.createdClients.length, 0);

  // User leaves or disconnects while auth probe is still in flight.
  h.disconnectLobbyClient('leave');

  authDeferred.resolve({
    ok: true,
    authed: true,
    name: 'Dethcon',
    pass: 'pass-after-leave',
    you: { name: 'Dethcon' },
  });

  await probePromise;
  await staleConnect;
  await flushMicrotasks();

  assert.equal(h.createdClients.length, 0, 'cancelled connect must not create a LobbyClient after auth resolves');
  assert.equal(h.state.lobbyClient, null);
});
