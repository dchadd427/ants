'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const {
  WS_BACKOFF_MS,
  POLL_BACKOFF_MS,
  WS_CONNECT_TIMEOUT_MS,
  WS_LIVENESS_TIMEOUT_MS,
  WS_PING_INTERVAL_MS,
  WS_STABILITY_WINDOW_MS,
  computeWsBackoffMs,
  computePollBackoffMs,
  isTransportFailure,
  createHubWsController,
  createPollScheduler,
} = require('../src/hub_reconnect');

function createFakeClock() {
  let now = 10000;
  let nextId = 1;
  const tasks = new Map();

  function setTimer(fn, ms) {
    const id = nextId++;
    const delay = Math.max(0, Number(ms) || 0);
    tasks.set(id, { id, fn, at: now + delay, interval: null });
    return id;
  }

  function clearTimer(id) {
    tasks.delete(id);
  }

  function setIntervalFn(fn, ms) {
    const id = nextId++;
    const interval = Math.max(1, Number(ms) || 1);
    tasks.set(id, { id, fn, at: now + interval, interval });
    return id;
  }

  function clearIntervalFn(id) {
    tasks.delete(id);
  }

  function advance(ms) {
    const target = now + ms;
    while (true) {
      let nextTask = null;
      for (const t of tasks.values()) {
        if (t.at <= target && (!nextTask || t.at < nextTask.at || (t.at === nextTask.at && t.id < nextTask.id))) {
          nextTask = t;
        }
      }
      if (!nextTask) break;
      now = nextTask.at;
      if (nextTask.interval !== null) {
        nextTask.at = now + nextTask.interval;
      } else {
        tasks.delete(nextTask.id);
      }
      nextTask.fn();
    }
    now = target;
  }

  return {
    now: () => now,
    setTimeout: setTimer,
    clearTimeout: clearTimer,
    setInterval: setIntervalFn,
    clearInterval: clearIntervalFn,
    advance,
    activeTimerCount: () => tasks.size,
  };
}

class FakeWebSocket {
  constructor() {
    this.readyState = 0; // CONNECTING
    this.sent = [];
    this.closed = false;
    this.onopen = null;
    this.onmessage = null;
    this.onerror = null;
    this.onclose = null;
  }

  send(data) {
    this.sent.push(data);
  }

  close() {
    this.closed = true;
    this.readyState = 3;
  }

  triggerOpen() {
    this.readyState = 1;
    if (this.onopen) this.onopen();
  }

  triggerMessage(objOrStr) {
    const data = typeof objOrStr === 'string' ? objOrStr : JSON.stringify(objOrStr);
    if (this.onmessage) this.onmessage({ data });
  }

  triggerError() {
    if (this.onerror) this.onerror(new Error('network error'));
  }

  triggerClose() {
    this.readyState = 3;
    if (this.onclose) this.onclose();
  }
}

test('computeWsBackoffMs follows 2s->4s->8s->15s->30s->60s ladder with +/-25% jitter and never gives up', () => {
  assert.deepEqual([...WS_BACKOFF_MS], [2000, 4000, 8000, 15000, 30000, 60000]);
  const expectedNoJitter = [2000, 4000, 8000, 15000, 30000, 60000, 60000, 60000];
  for (let i = 0; i < expectedNoJitter.length; i++) {
    assert.equal(computeWsBackoffMs(i, { randomFn: () => 0.5 }), expectedNoJitter[i]);
  }
  // Jitter bounds at extremes [0.0 -> 0.75x, 1.0 -> 1.25x], clamped to [1000, 60000]
  assert.equal(computeWsBackoffMs(0, { randomFn: () => 0.0 }), 1500);
  assert.equal(computeWsBackoffMs(0, { randomFn: () => 1.0 }), 2500);
  assert.equal(computeWsBackoffMs(5, { randomFn: () => 0.0 }), 45000);
  assert.equal(computeWsBackoffMs(5, { randomFn: () => 1.0 }), 60000);

  // Never gives up across 60+ failures
  for (let attempt = 0; attempt < 65; attempt++) {
    const delay = computeWsBackoffMs(attempt, { randomFn: () => 0.5 });
    assert.ok(delay >= 1000 && delay <= 60000, `attempt ${attempt} delay out of bounds: ${delay}`);
  }
});

test('computePollBackoffMs follows 4s->8s->15s->30s->60s ladder with jitter and isTransportFailure classifies status 0', () => {
  assert.deepEqual([...POLL_BACKOFF_MS], [4000, 8000, 15000, 30000, 60000]);
  assert.equal(computePollBackoffMs(0, 2000, { randomFn: () => 0.5 }), 2000);
  assert.equal(computePollBackoffMs(1, 2000, { randomFn: () => 0.5 }), 4000);
  assert.equal(computePollBackoffMs(2, 2000, { randomFn: () => 0.5 }), 8000);
  assert.equal(computePollBackoffMs(3, 2000, { randomFn: () => 0.5 }), 15000);
  assert.equal(computePollBackoffMs(4, 2000, { randomFn: () => 0.5 }), 30000);
  assert.equal(computePollBackoffMs(5, 2000, { randomFn: () => 0.5 }), 60000);
  assert.equal(computePollBackoffMs(50, 2000, { randomFn: () => 0.5 }), 60000);
  assert.equal(computePollBackoffMs(1, 2000, { randomFn: () => 0.0 }), 3000);
  assert.equal(computePollBackoffMs(1, 2000, { randomFn: () => 1.0 }), 5000);

  assert.equal(isTransportFailure({ ok: false, status: 0, error: 'Failed to fetch' }), true);
  assert.equal(isTransportFailure({ ok: false, status: 503 }), false);
  assert.equal(isTransportFailure({ ok: true, status: 200 }), false);
});

test('HubWsController never gives up across 55 failures, resets backoff ONLY after welcome + 10s stability', () => {
  const clock = createFakeClock();
  const sockets = [];
  const delays = [];
  const ctrl = createHubWsController({
    createSocket: () => {
      const ws = new FakeWebSocket();
      sockets.push(ws);
      return ws;
    },
    now: clock.now,
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    setInterval: clock.setInterval,
    clearInterval: clock.clearInterval,
    randomFn: () => 0.5,
    onClose: (info) => delays.push(info.delayMs),
  });

  ctrl.connect();
  assert.equal(sockets.length, 1);

  // Simulate 55 consecutive failures (mix of immediate closes and opens-then-closes before 10s stability)
  for (let i = 0; i < 55; i++) {
    const ws = sockets[sockets.length - 1];
    if (i === 2) {
      // Open + welcome, then drop after 5s (< 10s stability window) -> must NOT reset backoff!
      ws.triggerOpen();
      ws.triggerMessage({ t: 'welcome', online: 4 });
      clock.advance(5000);
      ws.triggerClose();
    } else {
      ws.triggerClose();
    }
    assert.equal(ctrl.getState().hasReconnectTimer, true, `must schedule retry at failure ${i}`);
    assert.equal(ctrl.getState().hasPingTimer, false, 'ping timer must be cleared on close');
    clock.advance(delays[delays.length - 1]);
  }

  assert.equal(sockets.length, 56);
  assert.deepEqual(delays.slice(0, 7), [2000, 4000, 8000, 15000, 30000, 60000, 60000]);
  assert.equal(delays[54], 60000);

  // Now connect, receive welcome, wait 10s stability window -> attempt resets to 0!
  const goodWs = sockets[sockets.length - 1];
  goodWs.triggerOpen();
  assert.ok(ctrl.getState().attempt > 0, 'onopen alone must NOT reset backoff attempt');
  goodWs.triggerMessage({ t: 'welcome', online: 8 });
  clock.advance(WS_STABILITY_WINDOW_MS - 1);
  assert.ok(ctrl.getState().attempt > 0, 'attempt must not reset before 10s stability window');
  clock.advance(1);
  assert.equal(ctrl.getState().attempt, 0, 'attempt resets to 0 after welcome + 10s stability');

  // Next failure starts fresh at 2000ms
  goodWs.triggerClose();
  assert.equal(delays[delays.length - 1], 2000);

  ctrl.disconnect();
  assert.equal(clock.activeTimerCount(), 0, 'disconnect cleans up all timers');
});

test('HubWsController enforces 15s connect timeout and 45s liveness watchdog for both prod online and dev pong', () => {
  const clock = createFakeClock();
  const sockets = [];
  const closeReasons = [];
  let pings = 0;

  const ctrl = createHubWsController({
    createSocket: () => {
      const ws = new FakeWebSocket();
      sockets.push(ws);
      return ws;
    },
    now: clock.now,
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    setInterval: clock.setInterval,
    clearInterval: clock.clearInterval,
    randomFn: () => 0.5,
    onPing: () => { pings += 1; },
    onClose: (info) => closeReasons.push(info.reason),
  });

  // 1. Hung CONNECTING socket times out at 15s and schedules reconnect
  ctrl.connect();
  clock.advance(WS_CONNECT_TIMEOUT_MS - 1);
  assert.equal(closeReasons.length, 0);
  clock.advance(1);
  assert.equal(closeReasons[0], 'connect-timeout');
  assert.equal(sockets[0].closed, true);

  // Advance backoff (2s) -> second socket connects
  clock.advance(2000);
  assert.equal(sockets.length, 2);
  const ws2 = sockets[1];
  ws2.triggerOpen();

  // 2. Prod {"t":"online","n":3} and dev {"t":"pong","ts":...} replies both keep socket alive past 45s!
  clock.advance(20000);
  ws2.triggerMessage({ t: 'online', n: 3 });
  clock.advance(30000);
  assert.equal(ctrl.getState().connected, true, 'prod online frame must refresh liveness watchdog');
  ws2.triggerMessage({ t: 'pong', ts: clock.now() });
  clock.advance(30000);
  assert.equal(ctrl.getState().connected, true, 'dev pong frame must refresh liveness watchdog');
  assert.ok(pings >= 5);

  // 3. Complete silence for 45s trips liveness watchdog and triggers reconnect
  clock.advance(WS_LIVENESS_TIMEOUT_MS - 30000 - 1);
  assert.equal(ctrl.getState().connected, true);
  clock.advance(1);
  assert.equal(ctrl.getState().connected, false);
  assert.equal(closeReasons[1], 'liveness-timeout');
  assert.equal(ws2.closed, true);
  assert.equal(ctrl.getState().hasPingTimer, false);

  ctrl.disconnect();
});

test('HubWsController isolates stale-socket callbacks and handles immediate wake', () => {
  const clock = createFakeClock();
  const sockets = [];
  const received = [];
  let closes = 0;

  const ctrl = createHubWsController({
    createSocket: () => {
      const ws = new FakeWebSocket();
      sockets.push(ws);
      return ws;
    },
    now: clock.now,
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    setInterval: clock.setInterval,
    clearInterval: clock.clearInterval,
    randomFn: () => 0.5,
    onMessage: (msg) => received.push(msg),
    onClose: () => { closes += 1; },
  });

  ctrl.connect();
  const staleWs = sockets[0];
  const savedOnClose = staleWs.onclose;
  const savedOnMessage = staleWs.onmessage;

  // Replace with a brand-new connection
  ctrl.connect();
  const activeWs = sockets[1];
  activeWs.triggerOpen();
  activeWs.triggerMessage({ t: 'welcome', online: 2 });

  // Stale socket firing late close/message must NOT disrupt the active socket
  if (savedOnClose) savedOnClose();
  if (savedOnMessage) savedOnMessage({ data: JSON.stringify({ t: 'online', n: 999 }) });
  assert.equal(ctrl.getState().connected, true);
  assert.equal(closes, 0);
  assert.equal(received.length, 1);

  // Error on active socket disconnects cleanly and schedules 2s backoff; wake() reconnects immediately!
  activeWs.triggerError();
  assert.equal(closes, 1);
  assert.equal(ctrl.getState().hasReconnectTimer, true);
  assert.equal(ctrl.wake('online', { force: true }), true);
  assert.equal(sockets.length, 3);
  assert.equal(ctrl.getState().connecting, true);

  ctrl.disconnect();
});

test('createPollScheduler is strictly single-flight, backs off offline, and wakes + triggers recovery callback', async () => {
  const clock = createFakeClock();
  let inFlightNow = 0;
  let maxConcurrent = 0;
  let pollCalls = 0;
  let recoverCount = 0;
  let serverOnline = false;
  let pendingResolve = null;

  const scheduler = createPollScheduler({
    pollFn: () => {
      pollCalls += 1;
      inFlightNow += 1;
      maxConcurrent = Math.max(maxConcurrent, inFlightNow);
      return new Promise((resolve) => {
        pendingResolve = () => {
          inFlightNow -= 1;
          resolve({ online: serverOnline });
        };
      });
    },
    baseIntervalMs: 2000,
    now: clock.now,
    setTimeout: clock.setTimeout,
    clearTimeout: clock.clearTimeout,
    randomFn: () => 0.5,
    onRecovery: () => { recoverCount += 1; },
  });

  const flush = () => new Promise((r) => setImmediate(r));

  scheduler.start();
  assert.equal(pollCalls, 1);

  // Calling wake/triggerNow while poll #1 is in-flight must NOT start a concurrent poll!
  scheduler.triggerNow();
  scheduler.wake({ force: true });
  assert.equal(pollCalls, 1);
  assert.equal(maxConcurrent, 1);

  // Resolve poll #1 (offline) -> pendingImmediate runs poll #2 after 0ms
  pendingResolve();
  await flush();
  clock.advance(0);
  assert.equal(pollCalls, 2);

  // Resolve poll #2 (offline, consecutiveFailures=2 -> 8000ms backoff)
  pendingResolve();
  await flush();
  assert.equal(scheduler.getState().consecutiveFailures, 2);
  clock.advance(7999);
  assert.equal(pollCalls, 2);
  clock.advance(1);
  assert.equal(pollCalls, 3);

  // Resolve poll #3 (offline, consecutiveFailures=3 -> 15000ms backoff)
  pendingResolve();
  await flush();
  assert.equal(scheduler.getState().consecutiveFailures, 3);

  // Server returns and visibility/online wake fires immediately (without waiting 15s) -> triggers onRecovery!
  serverOnline = true;
  assert.equal(scheduler.wake({ force: true }), true);
  assert.equal(pollCalls, 4);
  pendingResolve();
  await flush();
  assert.equal(recoverCount, 1);
  assert.equal(scheduler.getState().consecutiveFailures, 0);

  // Healthy poll resumes 2000ms cadence
  clock.advance(1999);
  assert.equal(pollCalls, 4);
  clock.advance(1);
  assert.equal(pollCalls, 5);
  pendingResolve();
  await flush();
  assert.equal(recoverCount, 1, 'staying online must not re-fire onRecovery');
  assert.equal(maxConcurrent, 1);

  scheduler.stop();
});

test('createHubWsController.nudgeIfOverdue recovers throttled background-tab timers once nextRetryAt has passed', () => {
  let wallNow = 50000;
  let scheduledTimerId = 1;
  const timers = new Map();
  const sockets = [];

  const ctrl = createHubWsController({
    createSocket: () => {
      const ws = new FakeWebSocket();
      sockets.push(ws);
      return ws;
    },
    now: () => wallNow,
    setTimeout: (fn, ms) => {
      const id = scheduledTimerId++;
      timers.set(id, { fn, at: wallNow + ms });
      return id;
    },
    clearTimeout: (id) => timers.delete(id),
    setInterval: (fn, ms) => {
      const id = scheduledTimerId++;
      timers.set(id, { fn, at: wallNow + ms });
      return id;
    },
    clearInterval: (id) => timers.delete(id),
    randomFn: () => 0.5, // zero jitter -> exact 2000ms first backoff
  });

  ctrl.connect();
  assert.equal(sockets.length, 1);
  // First socket drops immediately -> enters reconnect wait with nextRetryAt = wallNow + 2000
  sockets[0].triggerClose();
  assert.equal(ctrl.getState().connected, false);
  assert.equal(ctrl.getState().connecting, false);
  assert.ok(ctrl.getState().nextRetryAt > wallNow);
  assert.equal(ctrl.nudgeIfOverdue(), false, 'must not nudge before nextRetryAt');

  // Simulate background tab throttling: wall clock jumps 5000ms forward, but setTimeout never fired!
  wallNow += 5000;
  assert.equal(ctrl.nudgeIfOverdue(), true, 'must reconnect immediately when nextRetryAt is overdue');
  assert.equal(sockets.length, 2, 'second socket must be opened by nudgeIfOverdue');
  assert.equal(ctrl.getState().connecting, true);

  // Calling nudgeIfOverdue while already connecting/open is a no-op
  assert.equal(ctrl.nudgeIfOverdue(), false);
  ctrl.disconnect();
});

test('Issue #233: renderer hydrates signed-in user from /hub/me before WS welcome and renders Offline/Private lobby badges clearly', () => {
  const fs = require('node:fs');
  const path = require('node:path');
  const appSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');
  const cssSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'styles.css'), 'utf8');

  // 1. probeInitialHubAuth hydrates state.discordUser from res.you and updates profile/chat lock immediately
  const probeIdx = appSrc.indexOf('async function probeInitialHubAuth()');
  assert.ok(probeIdx !== -1);
  const probeEnd = appSrc.indexOf('// ==================== STARTUP SPLASH', probeIdx);
  const probeBody = appSrc.slice(probeIdx, probeEnd !== -1 ? probeEnd : probeIdx + 2500);
  assert.match(probeBody, /parseHubYouPayload\(res\.you,\s*state\.discordUser\)/);
  assert.match(probeBody, /updateProfileHeader\(\)/);

  // 2. isKnownSignedIn keeps profile header & chat composer signed-in during connecting/reconnecting WS
  assert.match(appSrc, /function isKnownSignedIn\(\)/);
  assert.match(appSrc, /state\.wsAuthenticated \|\| state\.wsReconnecting \|\| state\.initialAuthSignedIn/);
  assert.match(appSrc, /Connecting to chat\.\.\./);
  assert.match(appSrc, /Reconnecting to chat\.\.\./);

  // 3. Offline and Private lobby header badges are distinct and unmistakable
  assert.match(appSrc, /visBadge\.className = 'badge offline'/);
  assert.match(appSrc, /Offline \\u00b7 Local Only/);
  assert.match(appSrc, /visBadge\.className = 'badge private'/);
  assert.match(appSrc, /Private \\u00b7 Unlisted/);
  assert.match(cssSrc, /\.badge\.private\s*\{/);
  assert.match(cssSrc, /\.badge\.offline\s*\{/);
});

test('#553 hidden timers and resume before queued messages cannot kill a healthy hub socket', () => {
  const clock = createFakeClock();
  let hidden = false;
  const ws = new FakeWebSocket();
  const ctrl = createHubWsController({
    ...clock, createSocket: () => ws, isHidden: () => hidden,
  });
  ctrl.connect();
  ws.triggerOpen();
  clock.advance(44000);
  hidden = true;
  ctrl.visibilityChanged();
  clock.advance(180000);
  assert.equal(ws.closed, false);
  hidden = false;
  ctrl.visibilityChanged();
  ctrl.wake('visibility');
  clock.advance(2000);
  assert.equal(ws.closed, false);
  ws.triggerMessage({ t: 'online', n: 1 });
  clock.advance(WS_LIVENESS_TIMEOUT_MS);
  assert.equal(ws.closed, true);
});

test('#553 inline lobby suspends its watchdog and gives queued replies time after visibility returns', () => {
  const source = require('node:fs').readFileSync(require.resolve('../renderer/app.js'), 'utf8');
  const clock = createFakeClock();
  const state = {};
  const document = { hidden: false };
  const context = {
    ...clock, state, document, WebSocket: FakeWebSocket,
    HUB_WS_CONNECT_TIMEOUT_MS: WS_CONNECT_TIMEOUT_MS,
    HUB_WS_LIVENESS_TIMEOUT_MS: WS_LIVENESS_TIMEOUT_MS,
    HUB_PING_INTERVAL_MS: WS_PING_INTERVAL_MS,
    HUB_MIN_WAKE_GAP_MS: 1000,
    ensureWsController: () => null, disconnectGlobalChat() {}, buildHubWsUrl: () => '',
    renderGlobalChatStatus() {}, onGlobalChatOpen() { state.wsConnected = true; },
    sendHubPingOn() {}, refreshRejoinMatchOffer() {}, handleGlobalChatMessage() {},
    clearHubWsTimers() {}, clearOnlinePresenceOnDisconnect() {}, scheduleChatReconnect() {},
  };
  const start = source.indexOf('  function connectGlobalChat(');
  const end = source.indexOf('  function notifyBrowserAuthPopupComplete(', start);
  require('node:vm').runInNewContext(source.slice(start, end), context);
  context.connectGlobalChat();
  const ws = state.ws;
  ws.triggerOpen();
  document.hidden = true;
  state.wsRefreshWatchdog();
  clock.advance(180000);
  assert.equal(ws.closed, false);
  document.hidden = false;
  state.wsRefreshWatchdog();
  context.wakeOnlineConnections('visibility');
  clock.advance(10000);
  assert.equal(state.ws, ws);
  ws.triggerMessage({ t: 'online', n: 1 });
  clock.advance(WS_LIVENESS_TIMEOUT_MS);
  assert.equal(ws.closed, true);
});

test('a guest welcome retries the current socket only once after verified login', async () => {
  const app = require('node:fs').readFileSync(require('node:path').join(__dirname, '../renderer/app.js'), 'utf8');
  let retries = 0;
  const noop = () => {};
  const ctx = {
    state: { ws: {} }, window: {},
    platform: { fetchHubPlayIdentity: async () => ({ ok: true, authed: true }) },
    connectGlobalChat: () => { retries++; },
    markInitialAuthResolved: noop, hydrateGlobalChat: noop, renderPinnedBanner: noop,
    updateProfileHeader: noop, updateNavStats: noop, chatImagesCtrl: null,
    nameSheetCtrl: null, sendHubPresence: noop, refreshRejoinMatchOffer: noop,
  };
  require('node:vm').runInNewContext(app.slice(app.indexOf('function handleGlobalChatMessage('),
    app.indexOf('function onGlobalChatOpen(')), ctx);
  const welcome = () => ctx.handleGlobalChatMessage({ t: 'welcome', me: 8 });
  welcome();
  ctx.state.ws = {};
  await Promise.resolve();
  assert.equal(retries, 0, 'an obsolete socket cannot replace its successor');
  welcome();
  await Promise.resolve();
  welcome();
  await Promise.resolve();
  assert.equal(retries, 1);
  assert.equal(ctx.state.wsAuthenticated, false, 'the new socket must authenticate itself');
});

test('Issue #740: HubWsController.wake reconnects bfcache-closed socket whose readyState is no longer OPEN', () => {
  const clock = createFakeClock();
  const sockets = [];
  let pings = 0;

  const ctrl = createHubWsController({
    createSocket: () => {
      const ws = new FakeWebSocket();
      sockets.push(ws);
      return ws;
    },
    ...clock,
    randomFn: () => 0.5,
    onPing: () => { pings += 1; },
  });

  ctrl.connect();
  assert.equal(sockets.length, 1);
  sockets[0].triggerOpen();
  sockets[0].triggerMessage({ t: 'welcome', online: 1 });
  assert.equal(ctrl.getState().connected, true);

  // Healthy OPEN socket wakes via ping without opening a new socket
  assert.equal(ctrl.wake('pageshow', { force: true }), true);
  assert.equal(sockets.length, 1);
  assert.equal(pings, 1);

  // Simulate bfcache-closed socket where readyState became CLOSED (3) without delivering onclose
  sockets[0].readyState = 3;
  assert.equal(ctrl.wake('pageshow', { force: true }), true);
  assert.equal(sockets.length, 2, 'must reconnect immediately instead of pinging a closed socket');
  assert.equal(ctrl.getState().connecting, true);
  assert.equal(pings, 1, 'must not call onPing on a non-OPEN socket');

  ctrl.disconnect();
});
