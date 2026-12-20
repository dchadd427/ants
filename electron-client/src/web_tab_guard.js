(function (root, factory) {
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  }
  if (root && typeof root === 'object') {
    root.AntsWebTabGuard = api;
  }
})(typeof globalThis !== 'undefined' ? globalThis : (typeof window !== 'undefined' ? window : this), function () {
  'use strict';

  const CHANNEL_NAME = 'ants_lobby_tab_guard_v1';
  const LEASE_STORAGE_KEY = 'ants_lobby_tab_guard_lease_v1';
  const CMD_STORAGE_KEY = 'ants_lobby_tab_guard_cmd_v1';
  const DEFAULT_PROBE_WAIT_MS = 90;
  const DEFAULT_HEARTBEAT_MS = 2500;
  const DEFAULT_STALE_LEASE_MS = 9000;
  const AUTH_POPUP_NAMES = new Set(['ants_discord_login', 'antsDiscordLogin']);

  function sanitizeTabId(raw) {
    if (typeof raw !== 'string') return '';
    const trimmed = raw.trim();
    return /^[A-Za-z0-9_.:-]{4,80}$/.test(trimmed) ? trimmed : '';
  }

  function sanitizeRoomCode(raw) {
    if (typeof raw !== 'string') return '';
    const trimmed = raw.trim();
    return /^[A-Za-z0-9_-]{1,32}$/.test(trimmed) ? trimmed : '';
  }

  function generateTabId(nowFn, randomFn) {
    const now = typeof nowFn === 'function' ? nowFn() : Date.now();
    const rnd = typeof randomFn === 'function' ? randomFn() : Math.random();
    const randPart = Math.floor(rnd * 0xffffffff).toString(16).padStart(8, '0');
    const randPart2 = Math.floor((typeof randomFn === 'function' ? randomFn() : Math.random()) * 0xffffffff)
      .toString(16)
      .padStart(8, '0');
    return `tab-${now.toString(36)}-${randPart}${randPart2}`;
  }

  function normalizePresenceRecord(raw, selfTabId) {
    if (!raw || typeof raw !== 'object' || Array.isArray(raw)) return null;
    const tabId = sanitizeTabId(raw.tabId);
    if (!tabId || (selfTabId && tabId === selfTabId)) return null;
    const ts = typeof raw.ts === 'number' && Number.isFinite(raw.ts) && raw.ts > 0 ? Math.floor(raw.ts) : 0;
    if (!ts) return null;
    return {
      tabId,
      inMatch: raw.inMatch === true,
      roomCode: sanitizeRoomCode(raw.roomCode),
      ts,
    };
  }

  function describeBannerForState(stateObj) {
    const st = stateObj && typeof stateObj === 'object' ? stateObj : { mode: 'active' };
    const mode = st.mode || 'active';
    if (mode === 'locked_in_match') {
      return {
        visible: true,
        mode: 'locked_in_match',
        isMatchLocked: true,
        isSuperseded: false,
        headline: 'Active match in another tab',
        detail: 'You already have an active match running in another tab \u2014 switch back to that tab to keep playing.',
        showMoveHere: false,
        moveHereLabel: '',
        showKeepOriginal: false,
        keepOriginalLabel: '',
        clickableBannerReturn: false,
      };
    }
    if (mode === 'prompt_duplicate') {
      return {
        visible: true,
        mode: 'prompt_duplicate',
        isMatchLocked: false,
        isSuperseded: false,
        headline: 'Duplicate tab detected',
        detail: 'You already have Ants open in another tab. Move your session over here?',
        showMoveHere: true,
        moveHereLabel: 'Move Session Here',
        showKeepOriginal: true,
        keepOriginalLabel: 'Keep Original Tab',
        clickableBannerReturn: false,
      };
    }
    if (mode === 'parked') {
      return {
        visible: true,
        mode: 'parked',
        isMatchLocked: false,
        isSuperseded: false,
        headline: 'Active in another tab',
        detail: 'Keeping your active Ants session in the original tab so duplicate connections stay paused here.',
        showMoveHere: true,
        moveHereLabel: 'Move Session Here',
        showKeepOriginal: false,
        keepOriginalLabel: '',
        clickableBannerReturn: false,
      };
    }
    if (mode === 'superseded') {
      return {
        visible: true,
        mode: 'superseded',
        isMatchLocked: false,
        isSuperseded: true,
        headline: 'Session moved',
        detail: 'Session moved to another tab \u2014 Click to return here',
        showMoveHere: true,
        moveHereLabel: 'Return Here',
        showKeepOriginal: false,
        keepOriginalLabel: '',
        clickableBannerReturn: true,
      };
    }
    return {
      visible: false,
      mode,
      isMatchLocked: false,
      isSuperseded: false,
      headline: '',
      detail: '',
      showMoveHere: false,
      moveHereLabel: '',
      showKeepOriginal: false,
      keepOriginalLabel: '',
      clickableBannerReturn: false,
    };
  }

  function isBypassedContext(win, isElectron) {
    if (isElectron) return true;
    if (!win || typeof win !== 'object') return true;
    try {
      if (win.top && win.self && win.top !== win.self) return true;
    } catch (_err) {
      return true;
    }
    if (typeof win.name === 'string' && AUTH_POPUP_NAMES.has(win.name.trim())) {
      return true;
    }
    return false;
  }

  function createWebTabGuard(options) {
    const opts = options && typeof options === 'object' ? options : {};
    const win = opts.window || (typeof window !== 'undefined' ? window : null);
    const isElectron = Boolean(
      opts.isElectron ||
      (win && win.antsApi) ||
      (win && win.AntsPlatform && win.AntsPlatform.isElectron)
    );
    const nowFn = typeof opts.now === 'function' ? opts.now : () => Date.now();
    const randomFn = typeof opts.random === 'function' ? opts.random : () => Math.random();
    const setTimeoutFn = typeof opts.setTimeout === 'function'
      ? opts.setTimeout
      : (win && typeof win.setTimeout === 'function' ? win.setTimeout.bind(win) : setTimeout);
    const clearTimeoutFn = typeof opts.clearTimeout === 'function'
      ? opts.clearTimeout
      : (win && typeof win.clearTimeout === 'function' ? win.clearTimeout.bind(win) : clearTimeout);
    const setIntervalFn = typeof opts.setInterval === 'function'
      ? opts.setInterval
      : (win && typeof win.setInterval === 'function' ? win.setInterval.bind(win) : setInterval);
    const clearIntervalFn = typeof opts.clearInterval === 'function'
      ? opts.clearInterval
      : (win && typeof win.clearInterval === 'function' ? win.clearInterval.bind(win) : clearInterval);

    const probeWaitMs = Number.isInteger(opts.probeWaitMs) && opts.probeWaitMs >= 0
      ? opts.probeWaitMs
      : DEFAULT_PROBE_WAIT_MS;
    const heartbeatMs = Number.isInteger(opts.heartbeatMs) && opts.heartbeatMs > 0
      ? opts.heartbeatMs
      : DEFAULT_HEARTBEAT_MS;
    const staleLeaseMs = Number.isInteger(opts.staleLeaseMs) && opts.staleLeaseMs > 0
      ? opts.staleLeaseMs
      : DEFAULT_STALE_LEASE_MS;

    const getSessionInfo = typeof opts.getSessionInfo === 'function'
      ? opts.getSessionInfo
      : () => ({ inMatch: false, roomCode: '' });
    const onStateChange = typeof opts.onStateChange === 'function' ? opts.onStateChange : () => {};
    const onSuperseded = typeof opts.onSuperseded === 'function' ? opts.onSuperseded : () => {};
    const onActivated = typeof opts.onActivated === 'function' ? opts.onActivated : () => {};

    const tabId = sanitizeTabId(opts.tabId) || generateTabId(nowFn, randomFn);

    // No-op completely inside Electron desktop, embedded frames, or OAuth popups.
    if (isBypassedContext(win, isElectron)) {
      const disabledState = {
        enabled: false,
        tabId,
        mode: 'disabled',
        ownsSession: true,
        canTransfer: false,
        peer: null,
        banner: describeBannerForState({ mode: 'disabled' }),
      };
      return {
        tabId,
        isEnabled: () => false,
        getState: () => disabledState,
        ownsSession: () => true,
        isParked: () => false,
        start: async () => disabledState,
        takeover: async () => disabledState,
        keepOriginal: () => disabledState,
        notifySessionUpdated: () => {},
        stop: () => {},
      };
    }

    const storage = opts.localStorage !== undefined
      ? opts.localStorage
      : (() => { try { return win && win.localStorage ? win.localStorage : null; } catch (_err) { return null; } })();
    const BC = opts.BroadcastChannel !== undefined
      ? opts.BroadcastChannel
      : (win && typeof win.BroadcastChannel === 'function' ? win.BroadcastChannel : null);

    let channel = null;
    let heartbeatTimer = null;
    let started = false;
    let stopped = false;
    let mode = 'probing'; // 'probing' | 'active' | 'prompt_duplicate' | 'parked' | 'superseded' | 'locked_in_match'
    let peer = null;
    let pendingProbe = null;

    function readOwnInfo() {
      let raw = null;
      try { raw = getSessionInfo(); } catch (_err) { raw = null; }
      return {
        inMatch: Boolean(raw && raw.inMatch),
        roomCode: sanitizeRoomCode(raw && raw.roomCode),
      };
    }

    function buildStateSnapshot() {
      const ownsSession = mode === 'active';
      const canTransfer = (mode === 'prompt_duplicate' || mode === 'parked' || mode === 'superseded') &&
        !(peer && peer.inMatch);
      const snap = {
        enabled: true,
        tabId,
        mode,
        ownsSession,
        canTransfer,
        peer: peer ? { ...peer } : null,
      };
      snap.banner = describeBannerForState(snap);
      return snap;
    }

    function emitStateChange() {
      const snap = buildStateSnapshot();
      try { onStateChange(snap); } catch (_err) {}
      return snap;
    }

    function readFreshLease() {
      if (!storage || typeof storage.getItem !== 'function') return null;
      try {
        const raw = storage.getItem(LEASE_STORAGE_KEY);
        if (!raw) return null;
        const parsed = JSON.parse(raw);
        const rec = normalizePresenceRecord(parsed, tabId);
        if (!rec) return null;
        if (nowFn() - rec.ts > staleLeaseMs) return null;
        return rec;
      } catch (_err) {
        return null;
      }
    }

    function writeOwnLease() {
      if (stopped || mode !== 'active' || !storage || typeof storage.setItem !== 'function') return;
      const own = readOwnInfo();
      const payload = {
        tabId,
        inMatch: own.inMatch,
        roomCode: own.roomCode,
        ts: nowFn(),
      };
      try {
        storage.setItem(LEASE_STORAGE_KEY, JSON.stringify(payload));
      } catch (_err) {}
    }

    function clearOwnLeaseIfHeld() {
      if (!storage || typeof storage.getItem !== 'function' || typeof storage.removeItem !== 'function') return;
      try {
        const raw = storage.getItem(LEASE_STORAGE_KEY);
        if (!raw) return;
        const parsed = JSON.parse(raw);
        if (parsed && parsed.tabId === tabId) {
          storage.removeItem(LEASE_STORAGE_KEY);
        }
      } catch (_err) {}
    }

    function postBroadcast(msg) {
      if (!channel) return false;
      try {
        channel.postMessage(msg);
        return true;
      } catch (_err) {
        return false;
      }
    }

    function buildPresencePayload(extra) {
      const own = readOwnInfo();
      return {
        type: 'presence',
        tabId,
        inMatch: own.inMatch,
        roomCode: own.roomCode,
        ts: nowFn(),
        ...(extra || {}),
      };
    }

    function startHeartbeat() {
      stopHeartbeat();
      writeOwnLease();
      postBroadcast(buildPresencePayload());
      heartbeatTimer = setIntervalFn(() => {
        if (stopped || mode !== 'active') return;
        writeOwnLease();
      }, heartbeatMs);
    }

    function stopHeartbeat() {
      if (heartbeatTimer !== null) {
        clearIntervalFn(heartbeatTimer);
        heartbeatTimer = null;
      }
    }

    function supersedeSelf(newOwnerTabId) {
      const own = readOwnInfo();
      // Hard mid-match safety lock: NEVER surrender an active match!
      if (own.inMatch) {
        writeOwnLease();
        postBroadcast(buildPresencePayload());
        return false;
      }
      stopHeartbeat();
      clearOwnLeaseIfHeld();
      peer = {
        tabId: sanitizeTabId(newOwnerTabId) || 'other',
        inMatch: false,
        roomCode: '',
        ts: nowFn(),
      };
      mode = 'superseded';
      const snap = emitStateChange();
      try { onSuperseded(snap); } catch (_err) {}
      return true;
    }

    function handleIncomingPeerPresence(rec) {
      if (!rec) return;
      const shouldReplacePeer = !peer || rec.inMatch || !peer.inMatch || peer.tabId === rec.tabId || rec.ts >= peer.ts;
      if (shouldReplacePeer) {
        peer = rec;
      }
      if (pendingProbe) {
        pendingProbe.record(rec);
      }
      if (mode !== 'active' && mode !== 'probing') {
        if (rec.inMatch && mode !== 'locked_in_match') {
          mode = 'locked_in_match';
          emitStateChange();
        } else if (!rec.inMatch && mode === 'locked_in_match') {
          // Match in the other tab finished into waiting lobby; allow normal prompt/parked handoff.
          mode = 'prompt_duplicate';
          emitStateChange();
        }
      }
    }

    function handleIncomingMessage(data) {
      if (stopped || !data || typeof data !== 'object' || Array.isArray(data)) return;
      const msgType = typeof data.type === 'string' ? data.type : '';
      if (msgType === 'probe') {
        const fromId = sanitizeTabId(data.fromTabId);
        if (!fromId || fromId === tabId) return;
        const own = readOwnInfo();
        if (mode === 'active' || own.inMatch) {
          writeOwnLease();
          postBroadcast(buildPresencePayload({
            toTabId: fromId,
            probeId: typeof data.probeId === 'string' ? data.probeId.slice(0, 40) : '',
          }));
        }
        return;
      }
      if (msgType === 'presence') {
        const rec = normalizePresenceRecord(data, tabId);
        if (!rec) return;
        if (data.toTabId && sanitizeTabId(data.toTabId) && sanitizeTabId(data.toTabId) !== tabId) {
          // Still observe inMatch announcements broadcast to others if we are parked.
          if (mode === 'active') return;
        }
        handleIncomingPeerPresence(rec);
        return;
      }
      if (msgType === 'takeover') {
        const newTabId = sanitizeTabId(data.newTabId);
        if (!newTabId || newTabId === tabId) return;
        if (mode === 'active') {
          supersedeSelf(newTabId);
        } else if (peer && peer.tabId !== newTabId) {
          peer = { tabId: newTabId, inMatch: false, roomCode: '', ts: nowFn() };
          emitStateChange();
        }
        return;
      }
      if (msgType === 'release') {
        const releasedId = sanitizeTabId(data.tabId);
        if (!releasedId || releasedId === tabId) return;
        if (peer && peer.tabId === releasedId) {
          peer = null;
          if (mode === 'locked_in_match') {
            mode = 'prompt_duplicate';
            emitStateChange();
          }
        }
      }
    }

    function onStorageEvent(ev) {
      if (stopped || !ev) return;
      if (ev.key === CMD_STORAGE_KEY && typeof ev.newValue === 'string' && ev.newValue) {
        try {
          const cmd = JSON.parse(ev.newValue);
          handleIncomingMessage(cmd);
        } catch (_err) {}
        return;
      }
      if (ev.key === LEASE_STORAGE_KEY) {
        if (!ev.newValue) {
          if (mode === 'locked_in_match') {
            peer = null;
            mode = 'prompt_duplicate';
            emitStateChange();
          }
          return;
        }
        try {
          const rec = normalizePresenceRecord(JSON.parse(ev.newValue), tabId);
          if (rec) handleIncomingPeerPresence(rec);
        } catch (_err) {}
      }
    }

    function onPageUnload() {
      stop();
    }

    function openTransports() {
      if (BC && !channel) {
        try {
          channel = new BC(CHANNEL_NAME);
          channel.onmessage = (ev) => handleIncomingMessage(ev && ev.data);
        } catch (_err) {
          channel = null;
        }
      }
      if (win && typeof win.addEventListener === 'function') {
        win.addEventListener('storage', onStorageEvent);
        win.addEventListener('pagehide', onPageUnload);
        win.addEventListener('beforeunload', onPageUnload);
      }
    }

    function runPresenceProbe() {
      return new Promise((resolve) => {
        let timer = null;
        let best = readFreshLease();
        const probeId = `p-${Math.floor(randomFn() * 0xffffff).toString(16)}`;
        const finish = () => {
          if (timer !== null) {
            clearTimeoutFn(timer);
            timer = null;
          }
          if (pendingProbe && pendingProbe.id === probeId) {
            pendingProbe = null;
          }
          const latestLease = readFreshLease();
          if (latestLease && (!best || latestLease.inMatch || (!best.inMatch && latestLease.ts >= best.ts))) {
            best = latestLease;
          }
          resolve(best);
        };
        pendingProbe = {
          id: probeId,
          record(rec) {
            if (!best || rec.inMatch || (!best.inMatch && rec.ts >= best.ts)) {
              best = rec;
            }
            // If a live tab reports an active match, we know immediately we must lock.
            // If a live tab reports lobby presence via BroadcastChannel, resolve promptly after micro-coalescing.
            if (rec.inMatch) {
              finish();
            } else if (timer !== null) {
              clearTimeoutFn(timer);
              timer = setTimeoutFn(finish, Math.min(20, probeWaitMs));
            }
          },
        };
        const sent = postBroadcast({
          type: 'probe',
          fromTabId: tabId,
          probeId,
          ts: nowFn(),
        });
        if (!sent || probeWaitMs <= 0) {
          finish();
          return;
        }
        timer = setTimeoutFn(finish, probeWaitMs);
      });
    }

    function claimActiveSession(broadcastTakeover) {
      if (broadcastTakeover) {
        const takeoverMsg = {
          type: 'takeover',
          newTabId: tabId,
          ts: nowFn(),
        };
        postBroadcast(takeoverMsg);
        if (storage && typeof storage.setItem === 'function') {
          try {
            storage.setItem(CMD_STORAGE_KEY, JSON.stringify(takeoverMsg));
          } catch (_err) {}
        }
      }
      peer = null;
      mode = 'active';
      startHeartbeat();
      const snap = emitStateChange();
      try { onActivated(snap); } catch (_err) {}
      return snap;
    }

    async function start() {
      if (started) return buildStateSnapshot();
      started = true;
      openTransports();
      const detected = await runPresenceProbe();
      if (stopped) return buildStateSnapshot();
      if (detected) {
        peer = detected;
        mode = detected.inMatch ? 'locked_in_match' : 'prompt_duplicate';
        return emitStateChange();
      }
      return claimActiveSession(false);
    }

    async function takeover() {
      if (stopped) return buildStateSnapshot();
      if (mode === 'active') return buildStateSnapshot();
      if (peer && peer.inMatch) {
        mode = 'locked_in_match';
        return emitStateChange();
      }
      // Re-probe quickly to ensure the other tab did not enter an active match since the prompt rendered.
      const recheck = await runPresenceProbe();
      if (stopped) return buildStateSnapshot();
      if (recheck && recheck.inMatch) {
        peer = recheck;
        mode = 'locked_in_match';
        return emitStateChange();
      }
      return claimActiveSession(true);
    }

    function keepOriginal() {
      if (stopped || mode === 'active' || mode === 'locked_in_match') {
        return buildStateSnapshot();
      }
      mode = 'parked';
      return emitStateChange();
    }

    function notifySessionUpdated() {
      if (stopped) return;
      const own = readOwnInfo();
      if (mode === 'active' || own.inMatch) {
        writeOwnLease();
        postBroadcast(buildPresencePayload());
      }
    }

    function stop() {
      if (stopped) return;
      const wasActive = mode === 'active';
      stopped = true;
      pendingProbe = null;
      stopHeartbeat();
      if (wasActive) {
        clearOwnLeaseIfHeld();
        postBroadcast({ type: 'release', tabId, ts: nowFn() });
      }
      if (channel) {
        try {
          channel.onmessage = null;
          if (typeof channel.close === 'function') channel.close();
        } catch (_err) {}
        channel = null;
      }
      if (win && typeof win.removeEventListener === 'function') {
        win.removeEventListener('storage', onStorageEvent);
        win.removeEventListener('pagehide', onPageUnload);
        win.removeEventListener('beforeunload', onPageUnload);
      }
    }

    return {
      tabId,
      isEnabled: () => true,
      getState: buildStateSnapshot,
      ownsSession: () => mode === 'active',
      isParked: () => mode !== 'active',
      start,
      takeover,
      keepOriginal,
      notifySessionUpdated,
      stop,
    };
  }

  return {
    CHANNEL_NAME,
    LEASE_STORAGE_KEY,
    CMD_STORAGE_KEY,
    DEFAULT_PROBE_WAIT_MS,
    DEFAULT_HEARTBEAT_MS,
    DEFAULT_STALE_LEASE_MS,
    sanitizeTabId,
    sanitizeRoomCode,
    generateTabId,
    normalizePresenceRecord,
    describeBannerForState,
    createWebTabGuard,
  };
});
