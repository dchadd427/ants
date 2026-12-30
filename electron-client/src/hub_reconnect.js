(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (root && typeof root === 'object') {
    root.AntsHubReconnect = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : typeof window !== 'undefined' ? window : this, function () {
  'use strict';

  const WS_BACKOFF_MS = Object.freeze([2000, 4000, 8000, 15000, 30000, 60000]);
  const POLL_BACKOFF_MS = Object.freeze([4000, 8000, 15000, 30000, 60000]);
  const WS_CONNECT_TIMEOUT_MS = 15000;
  const WS_LIVENESS_TIMEOUT_MS = 45000;
  const WS_PING_INTERVAL_MS = 10000;
  const WS_STABILITY_WINDOW_MS = 10000;
  const MIN_WAKE_GAP_MS = 1000;
  const MIN_BACKOFF_MS = 1000;
  const MAX_BACKOFF_MS = 60000;

  let jitterCounter = 0;

  function defaultRandomUnit() {
    if (typeof globalThis !== 'undefined' && globalThis.crypto && typeof globalThis.crypto.getRandomValues === 'function') {
      const buf = new Uint32Array(1);
      globalThis.crypto.getRandomValues(buf);
      return buf[0] / 0x100000000;
    }
    if (typeof require === 'function') {
      try {
        const nodeCrypto = require('crypto');
        if (nodeCrypto && typeof nodeCrypto.randomBytes === 'function') {
          return nodeCrypto.randomBytes(4).readUInt32BE(0) / 0x100000000;
        }
      } catch (_err) {}
    }
    jitterCounter = (jitterCounter * 1664525 + 1013904223) >>> 0;
    return jitterCounter / 0x100000000;
  }

  function computeJitteredDelay(baseMs, opts) {
    const o = opts && typeof opts === 'object' ? opts : {};
    const minMs = typeof o.minMs === 'number' && o.minMs > 0 ? o.minMs : MIN_BACKOFF_MS;
    const maxMs = typeof o.maxMs === 'number' && o.maxMs >= minMs ? o.maxMs : MAX_BACKOFF_MS;
    const jitterRatio = typeof o.jitterRatio === 'number' && o.jitterRatio >= 0 ? o.jitterRatio : 0.25;
    const rng = typeof o.randomFn === 'function' ? o.randomFn : defaultRandomUnit;
    const rawU = Number(rng());
    const u = Number.isFinite(rawU) ? Math.max(0, Math.min(1, rawU)) : 0.5;
    const factor = (1 - jitterRatio) + (2 * jitterRatio) * u;
    const ms = Math.round(baseMs * factor);
    return Math.max(minMs, Math.min(maxMs, ms));
  }

  function computeWsBackoffMs(attempt, opts) {
    const n = typeof attempt === 'number' && Number.isFinite(attempt) && attempt > 0 ? Math.floor(attempt) : 0;
    const idx = Math.min(n, WS_BACKOFF_MS.length - 1);
    return computeJitteredDelay(WS_BACKOFF_MS[idx], opts);
  }

  function computePollBackoffMs(consecutiveFailures, baseIntervalMs, opts) {
    const base = typeof baseIntervalMs === 'number' && Number.isFinite(baseIntervalMs) && baseIntervalMs > 0
      ? baseIntervalMs
      : 2000;
    const fails = typeof consecutiveFailures === 'number' && Number.isFinite(consecutiveFailures) && consecutiveFailures > 0
      ? Math.floor(consecutiveFailures)
      : 0;
    if (fails <= 0) return base;
    const idx = Math.min(fails - 1, POLL_BACKOFF_MS.length - 1);
    return computeJitteredDelay(POLL_BACKOFF_MS[idx], opts);
  }

  function isTransportFailure(res) {
    if (!res || typeof res !== 'object') return true;
    if (res.ok) return false;
    return res.status === 0 || res.status === undefined || res.status === null;
  }

  function createHubWsController(deps) {
    const cfg = deps && typeof deps === 'object' ? deps : {};
    const createSocket = cfg.createSocket;
    const now = typeof cfg.now === 'function' ? cfg.now : () => Date.now();
    const setTimer = typeof cfg.setTimeout === 'function' ? cfg.setTimeout : (fn, ms) => setTimeout(fn, ms);
    const clearTimer = typeof cfg.clearTimeout === 'function' ? cfg.clearTimeout : (id) => clearTimeout(id);
    const setIntervalFn = typeof cfg.setInterval === 'function' ? cfg.setInterval : (fn, ms) => setInterval(fn, ms);
    const clearIntervalFn = typeof cfg.clearInterval === 'function' ? cfg.clearInterval : (id) => clearInterval(id);
    const randomFn = typeof cfg.randomFn === 'function' ? cfg.randomFn : undefined;
    const connectTimeoutMs = typeof cfg.connectTimeoutMs === 'number' && cfg.connectTimeoutMs > 0
      ? cfg.connectTimeoutMs
      : WS_CONNECT_TIMEOUT_MS;
    const livenessTimeoutMs = typeof cfg.livenessTimeoutMs === 'number' && cfg.livenessTimeoutMs > 0
      ? cfg.livenessTimeoutMs
      : WS_LIVENESS_TIMEOUT_MS;
    const pingIntervalMs = typeof cfg.pingIntervalMs === 'number' && cfg.pingIntervalMs > 0
      ? cfg.pingIntervalMs
      : WS_PING_INTERVAL_MS;
    const stabilityWindowMs = typeof cfg.stabilityWindowMs === 'number' && cfg.stabilityWindowMs >= 0
      ? cfg.stabilityWindowMs
      : WS_STABILITY_WINDOW_MS;
    const minWakeGapMs = typeof cfg.minWakeGapMs === 'number' && cfg.minWakeGapMs >= 0
      ? cfg.minWakeGapMs
      : MIN_WAKE_GAP_MS;

    const onConnecting = typeof cfg.onConnecting === 'function' ? cfg.onConnecting : null;
    const onOpen = typeof cfg.onOpen === 'function' ? cfg.onOpen : null;
    const onMessage = typeof cfg.onMessage === 'function' ? cfg.onMessage : null;
    const onClose = typeof cfg.onClose === 'function' ? cfg.onClose : null;
    const onPing = typeof cfg.onPing === 'function' ? cfg.onPing : null;
    const onStable = typeof cfg.onStable === 'function' ? cfg.onStable : null;
    const onStatusChange = typeof cfg.onStatusChange === 'function' ? cfg.onStatusChange : null;

    let activeWs = null;
    let connected = false;
    let connecting = false;
    let sawWelcome = false;
    let attempt = 0;
    let connectStartedAt = 0;
    let lastRxAt = 0;
    let nextRetryAt = 0;
    let lastWakeAt = 0;
    let stopped = false;
    let connectionId = 0;

    let reconnectTimer = null;
    let connectTimer = null;
    let pingTimer = null;
    let livenessTimer = null;
    let stabilityTimer = null;

    function clearSocketTimers() {
      if (connectTimer !== null) {
        clearTimer(connectTimer);
        connectTimer = null;
      }
      if (pingTimer !== null) {
        clearIntervalFn(pingTimer);
        pingTimer = null;
      }
      if (livenessTimer !== null) {
        clearTimer(livenessTimer);
        livenessTimer = null;
      }
      if (stabilityTimer !== null) {
        clearTimer(stabilityTimer);
        stabilityTimer = null;
      }
    }

    function detachSocket(ws, closeSocket) {
      if (!ws) return;
      try {
        ws.onopen = null;
        ws.onmessage = null;
        ws.onerror = null;
        ws.onclose = null;
      } catch (_err) {}
      if (closeSocket) {
        try {
          ws.close();
        } catch (_err) {}
      }
    }

    const isHidden = cfg.isHidden || (() => false);

    function armLivenessTimer(ws) {
      if (livenessTimer !== null) {
        clearTimer(livenessTimer);
        livenessTimer = null;
      }
      if (stopped || ws !== activeWs || !connected || isHidden()) return;
      livenessTimer = setTimer(() => {
        livenessTimer = null;
        if (ws !== activeWs || !connected) return;
        if (!isHidden()) handleSocketDead(ws, 'liveness-timeout');
      }, livenessTimeoutMs);
    }

    function scheduleNextAttempt(reason, notifyClose) {
      if (stopped) return;
      const delayMs = computeWsBackoffMs(attempt, randomFn ? { randomFn } : undefined);
      attempt += 1;
      nextRetryAt = now() + delayMs;
      const info = { attempt, delayMs, nextRetryAt, reason };
      if (notifyClose && onClose) onClose(info);
      if (onStatusChange) onStatusChange('reconnecting', info);
      if (reconnectTimer === null) {
        reconnectTimer = setTimer(() => {
          reconnectTimer = null;
          nextRetryAt = 0;
          if (!stopped) connect();
        }, delayMs);
      }
    }

    function handleSocketDead(ws, reason) {
      if (ws !== activeWs) return;
      clearSocketTimers();
      detachSocket(ws, true);
      activeWs = null;
      connected = false;
      connecting = false;
      sawWelcome = false;
      scheduleNextAttempt(reason, true);
    }

    function disconnect() {
      connectionId += 1;
      stopped = true;
      if (reconnectTimer !== null) {
        clearTimer(reconnectTimer);
        reconnectTimer = null;
      }
      clearSocketTimers();
      if (activeWs) {
        const prev = activeWs;
        activeWs = null;
        detachSocket(prev, true);
      }
      connected = false;
      connecting = false;
      sawWelcome = false;
      nextRetryAt = 0;
    }

    async function connect() {
      const id = ++connectionId;
      stopped = false;
      if (reconnectTimer !== null) {
        clearTimer(reconnectTimer);
        reconnectTimer = null;
      }
      nextRetryAt = 0;
      clearSocketTimers();
      if (activeWs) {
        const prev = activeWs;
        activeWs = null;
        detachSocket(prev, true);
      }
      connected = false;
      connecting = true;
      sawWelcome = false;
      connectStartedAt = now();
      if (onConnecting) onConnecting();
      if (onStatusChange) onStatusChange('connecting', { attempt });

      let ws = null;
      try {
        if (cfg.beforeConnect) {
          const allowed = await cfg.beforeConnect();
          if (id !== connectionId) return;
          if (!allowed) {
            connecting = false;
            scheduleNextAttempt('verification', true);
            return;
          }
          connectStartedAt = now();
        }
        ws = typeof createSocket === 'function' ? createSocket() : null;
      } catch (_err) {
        ws = null;
      }
      if (id !== connectionId) return;
      if (!ws) {
        connecting = false;
        scheduleNextAttempt('create-error', true);
        return;
      }
      activeWs = ws;

      connectTimer = setTimer(() => {
        connectTimer = null;
        if (ws !== activeWs || connected) return;
        handleSocketDead(ws, 'connect-timeout');
      }, connectTimeoutMs);

      ws.onopen = () => {
        if (ws !== activeWs) return;
        if (connectTimer !== null) {
          clearTimer(connectTimer);
          connectTimer = null;
        }
        connecting = false;
        connected = true;
        sawWelcome = false;
        lastRxAt = now();
        if (onStatusChange) onStatusChange('connected', { attempt });
        if (onOpen) onOpen(ws);
        armLivenessTimer(ws);
        pingTimer = setIntervalFn(() => {
          if (ws !== activeWs || !connected) return;
          if (onPing && !isHidden()) onPing(ws, now());
        }, pingIntervalMs);
      };

      ws.onmessage = (ev) => {
        if (ws !== activeWs) return;
        lastRxAt = now();
        armLivenessTimer(ws);
        const data = ev && ev.data;
        if (typeof data !== 'string' || data.length > 240000) return;
        let msg;
        try {
          msg = JSON.parse(data);
        } catch (_err) {
          return;
        }
        if (!msg || typeof msg !== 'object' || typeof msg.t !== 'string') return;
        if ((msg.t === 'welcome' || msg.t === 'hello' || msg.t === 'init') && !sawWelcome) {
          sawWelcome = true;
          if (stabilityTimer !== null) {
            clearTimer(stabilityTimer);
            stabilityTimer = null;
          }
          stabilityTimer = setTimer(() => {
            stabilityTimer = null;
            if (ws === activeWs && connected && sawWelcome) {
              attempt = 0;
              if (onStable) onStable();
            }
          }, stabilityWindowMs);
        }
        if (onMessage) onMessage(msg, data, ws);
      };

      ws.onerror = () => {
        if (ws !== activeWs) return;
        handleSocketDead(ws, 'error');
      };

      ws.onclose = () => {
        if (ws !== activeWs) return;
        handleSocketDead(ws, 'close');
      };
    }

    function wake(reason, opts) {
      if (stopped) return false;
      const force = Boolean(opts && opts.force);
      const t = now();
      if (!force && lastWakeAt > 0 && t - lastWakeAt < minWakeGapMs) {
        return false;
      }
      lastWakeAt = t;

      if (reconnectTimer !== null || (!activeWs && !connecting && !connected)) {
        attempt = 0;
        connect();
        return true;
      }
      if (connecting && activeWs) {
        if (force || t - connectStartedAt >= connectTimeoutMs) {
          attempt = 0;
          connect();
          return true;
        }
        return false;
      }
      if (connected && activeWs) {
        if (typeof activeWs.readyState === 'number' && activeWs.readyState !== 1) {
          attempt = 0;
          connect();
          return true;
        }
        if (onPing && !isHidden()) onPing(activeWs, t);
        return true;
      }
      return false;
    }

    function noteOffline() {
      if (!connected && onStatusChange) {
        onStatusChange('offline', { attempt, nextRetryAt });
      }
    }

    function nudgeIfOverdue() {
      if (stopped || connected || connecting) return false;
      if (nextRetryAt > 0 && now() >= nextRetryAt) {
        connect();
        return true;
      }
      return false;
    }

    function getSocket() {
      return activeWs;
    }

    function getState() {
      return {
        connected,
        connecting,
        sawWelcome,
        attempt,
        lastRxAt,
        nextRetryAt,
        hasSocket: Boolean(activeWs),
        hasReconnectTimer: reconnectTimer !== null,
        hasPingTimer: pingTimer !== null,
        hasLivenessTimer: livenessTimer !== null,
        hasConnectTimer: connectTimer !== null,
        hasStabilityTimer: stabilityTimer !== null,
      };
    }

    return {
      connect,
      disconnect,
      wake,
      visibilityChanged: () => armLivenessTimer(activeWs),
      nudgeIfOverdue,
      noteOffline,
      getSocket,
      getState,
    };
  }

  function createPollScheduler(deps) {
    const cfg = deps && typeof deps === 'object' ? deps : {};
    const pollFn = cfg.pollFn;
    const baseIntervalMs = typeof cfg.baseIntervalMs === 'number' && cfg.baseIntervalMs > 0
      ? cfg.baseIntervalMs
      : 2000;
    const now = typeof cfg.now === 'function' ? cfg.now : () => Date.now();
    const setTimer = typeof cfg.setTimeout === 'function' ? cfg.setTimeout : (fn, ms) => setTimeout(fn, ms);
    const clearTimer = typeof cfg.clearTimeout === 'function' ? cfg.clearTimeout : (id) => clearTimeout(id);
    const randomFn = typeof cfg.randomFn === 'function' ? cfg.randomFn : undefined;
    const onRecovery = typeof cfg.onRecovery === 'function' ? cfg.onRecovery : null;
    const minWakeGapMs = typeof cfg.minWakeGapMs === 'number' && cfg.minWakeGapMs >= 0
      ? cfg.minWakeGapMs
      : MIN_WAKE_GAP_MS;

    let inFlight = false;
    let pendingImmediate = false;
    let stopped = false;
    let consecutiveFailures = 0;
    let sawOffline = false;
    let nextPollAt = 0;
    let lastWakeAt = 0;
    let timer = null;

    function schedule(delayMs) {
      if (stopped) return;
      if (timer !== null) {
        clearTimer(timer);
        timer = null;
      }
      nextPollAt = now() + delayMs;
      timer = setTimer(() => {
        timer = null;
        nextPollAt = 0;
        runOnce();
      }, delayMs);
    }

    async function runOnce() {
      if (stopped) return null;
      if (inFlight) {
        pendingImmediate = true;
        return null;
      }
      if (timer !== null) {
        clearTimer(timer);
        timer = null;
      }
      nextPollAt = 0;
      inFlight = true;
      let online = false;
      try {
        const res = typeof pollFn === 'function' ? await pollFn() : null;
        online = Boolean(res && res.online);
      } catch (_err) {
        online = false;
      } finally {
        inFlight = false;
      }
      if (stopped) return { online };

      if (online) {
        const recovered = consecutiveFailures > 0 || sawOffline;
        consecutiveFailures = 0;
        sawOffline = false;
        if (recovered && onRecovery) {
          try {
            onRecovery();
          } catch (_err) {}
        }
      } else {
        consecutiveFailures += 1;
        sawOffline = true;
      }

      if (pendingImmediate) {
        pendingImmediate = false;
        schedule(0);
      } else {
        const delay = computePollBackoffMs(
          consecutiveFailures,
          baseIntervalMs,
          randomFn ? { randomFn } : undefined
        );
        schedule(delay);
      }
      return { online };
    }

    function start() {
      stopped = false;
      return runOnce();
    }

    function stop() {
      stopped = true;
      pendingImmediate = false;
      if (timer !== null) {
        clearTimer(timer);
        timer = null;
      }
      nextPollAt = 0;
    }

    function wake(opts) {
      if (stopped) return false;
      const force = Boolean(opts && opts.force);
      const t = now();
      if (!force && lastWakeAt > 0 && t - lastWakeAt < minWakeGapMs) {
        return false;
      }
      lastWakeAt = t;
      consecutiveFailures = 0;
      if (timer !== null) {
        clearTimer(timer);
        timer = null;
      }
      runOnce();
      return true;
    }

    function triggerNow() {
      if (stopped) return null;
      if (timer !== null) {
        clearTimer(timer);
        timer = null;
      }
      return runOnce();
    }

    function getState() {
      return {
        inFlight,
        consecutiveFailures,
        sawOffline,
        nextPollAt,
        hasTimer: timer !== null,
      };
    }

    return {
      start,
      stop,
      wake,
      triggerNow,
      getState,
    };
  }

  return {
    WS_BACKOFF_MS,
    POLL_BACKOFF_MS,
    WS_CONNECT_TIMEOUT_MS,
    WS_LIVENESS_TIMEOUT_MS,
    WS_PING_INTERVAL_MS,
    WS_STABILITY_WINDOW_MS,
    MIN_WAKE_GAP_MS,
    computeJitteredDelay,
    computeWsBackoffMs,
    computePollBackoffMs,
    isTransportFailure,
    createHubWsController,
    createPollScheduler,
  };
});
