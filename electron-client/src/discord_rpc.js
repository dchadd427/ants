'use strict';

const crypto = require('crypto');
const fs = require('fs');
const net = require('net');
const path = require('path');
const { sanitizeDeepLinkRoomStrict } = require('./security_guards');
const { isLoopbackHost } = require('./server_policy');

const OP_HANDSHAKE = 0;
const OP_FRAME = 1;
const OP_CLOSE = 2;
const OP_PING = 3;
const OP_PONG = 4;

const MAX_FRAME_BYTES = 1024 * 1024;
const CLIENT_ID_RE = /^[0-9]{5,30}$/;
const LIVE_ID_RE = /^[A-Za-z0-9._-]{1,80}$/;
const ALLOWED_MODES = new Set(['hub', 'lobby', 'match', 'spectate', 'replay', 'tutorial']);
const ALLOWED_VIEWS = new Set(['hub', 'lobby', 'history', 'mapmaker']);
const ALLOWED_VISIBILITIES = new Set(['public', 'invite', 'offline']);
const ALLOWED_GAME_MODES = new Set(['highest-score', '187']);

const DEFAULT_MIN_RECONNECT_MS = 5000;
const DEFAULT_MAX_RECONNECT_MS = 60000;
const DEFAULT_HANDSHAKE_TIMEOUT_MS = 5000;
const DEFAULT_CLIENT_ID_MISS_COOLDOWN_MS = 5 * 60 * 1000;
const DEFAULT_CLIENT_ID_ERROR_COOLDOWN_MS = 30 * 1000;

function isValidClientId(raw) {
  return typeof raw === 'string' && CLIENT_ID_RE.test(raw.trim());
}

function isValidLiveId(raw) {
  if (typeof raw !== 'string') return false;
  const clean = raw.trim();
  return LIVE_ID_RE.test(clean) && !clean.includes('..');
}

function isSafeDiscordButtonUrl(rawUrl) {
  if (typeof rawUrl !== 'string') return false;
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.length > 512) return false;
  if (trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return false;
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return false;
  }
  if (parsed.protocol !== 'https:') return false;
  if (parsed.username || parsed.password) return false;
  if (!parsed.hostname || isLoopbackHost(parsed.hostname)) return false;
  return true;
}

function normalizeDiscordOrigin(serverUrl) {
  if (typeof serverUrl !== 'string' || !serverUrl.trim()) return '';
  let parsed;
  try {
    parsed = new URL(serverUrl.trim());
  } catch (_err) {
    return '';
  }
  const origin = parsed.origin;
  return isSafeDiscordButtonUrl(`${origin}/`) ? origin : '';
}

function cleanDiscordText(raw, maxLen = 128) {
  if (typeof raw !== 'string') return '';
  const cleaned = raw
    .replace(/[\x00-\x1f\x7f]+/g, ' ')
    .replace(/\s+/g, ' ')
    .trim();
  if (!cleaned) return '';
  return cleaned.length > maxLen ? cleaned.slice(0, maxLen).trim() : cleaned;
}

function formatMapLabel(raw) {
  if (typeof raw !== 'string') return '';
  const base = raw
    .replace(/^.*[\\/]/, '')
    .replace(/\.lvl$/i, '')
    .trim();
  const safe = cleanDiscordText(base, 48);
  if (!safe) return '';
  if (safe === safe.toUpperCase() && /^[A-Z0-9 _-]+$/.test(safe)) {
    return safe
      .toLowerCase()
      .replace(/(^|\s|[_-])([a-z])/g, (_m, sep, ch) => sep + ch.toUpperCase());
  }
  return safe;
}

function buildPartyId(roomCode) {
  const clean = sanitizeDeepLinkRoomStrict(roomCode);
  if (!clean) return '';
  const digest = crypto.createHash('sha256').update(clean, 'utf8').digest('hex').slice(0, 24);
  return `ants_${digest}`;
}

function buildJoinSecret(roomCode) {
  const clean = sanitizeDeepLinkRoomStrict(roomCode);
  if (!clean) return '';
  return `ants3d:join:${clean}`;
}

function parseJoinSecret(rawSecret) {
  if (typeof rawSecret !== 'string') return '';
  const trimmed = rawSecret.trim();
  if (!trimmed || trimmed.length > 128) return '';
  if (trimmed.includes('\\') || /[\x00-\x1f\x7f\s]/.test(trimmed)) return '';

  let candidate = trimmed;
  if (/^ants3d:join:/i.test(trimmed)) {
    candidate = trimmed.slice('ants3d:join:'.length);
  } else if (/^room:/i.test(trimmed)) {
    candidate = trimmed.slice('room:'.length);
  } else if (/^ants3d:\/\/join\//i.test(trimmed)) {
    candidate = trimmed.slice('ants3d://join/'.length).split(/[?#]/)[0].replace(/\/$/, '');
  }
  return sanitizeDeepLinkRoomStrict(candidate);
}

function encodeFrame(opcode, payload) {
  const body = Buffer.isBuffer(payload)
    ? payload
    : Buffer.from(typeof payload === 'string' ? payload : JSON.stringify(payload), 'utf8');
  const out = Buffer.allocUnsafe(8 + body.length);
  out.writeUInt32LE(opcode >>> 0, 0);
  out.writeUInt32LE(body.length >>> 0, 4);
  body.copy(out, 8);
  return out;
}

function createFrameParser(onFrame, onError) {
  let buf = Buffer.alloc(0);

  return function feed(chunk) {
    if (!chunk || chunk.length === 0) return;
    const incoming = Buffer.isBuffer(chunk) ? chunk : Buffer.from(chunk);
    buf = buf.length === 0 ? incoming : Buffer.concat([buf, incoming]);

    while (buf.length >= 8) {
      const opcode = buf.readUInt32LE(0);
      const length = buf.readUInt32LE(4);
      if (length > MAX_FRAME_BYTES) {
        buf = Buffer.alloc(0);
        if (typeof onError === 'function') {
          onError(new Error(`Discord IPC frame exceeds limit (${length} bytes)`));
        }
        return;
      }
      if (buf.length < 8 + length) return;

      const rawPayload = buf.subarray(8, 8 + length);
      buf = buf.length === 8 + length ? Buffer.alloc(0) : Buffer.from(buf.subarray(8 + length));

      let data = null;
      if (length > 0) {
        try {
          data = JSON.parse(rawPayload.toString('utf8'));
        } catch (err) {
          if (typeof onError === 'function') {
            onError(err);
          }
          return;
        }
      }
      if (typeof onFrame === 'function') {
        onFrame({ opcode, data, rawPayload });
      }
    }
  };
}

function getIpcCandidatePaths(platform = process.platform, env = process.env) {
  if (platform === 'win32') {
    const pipes = [];
    for (let i = 0; i < 10; i++) {
      pipes.push(`\\\\.\\pipe\\discord-ipc-${i}`);
    }
    return pipes;
  }

  const e = env && typeof env === 'object' ? env : {};
  const dirs = [];
  const seenDirs = new Set();
  const addDir = (raw) => {
    if (typeof raw !== 'string') return;
    const trimmed = raw.trim();
    if (!trimmed) return;
    const normalized = trimmed.length > 1 ? trimmed.replace(/\/+$/, '') : trimmed;
    if (!normalized || seenDirs.has(normalized)) return;
    seenDirs.add(normalized);
    dirs.push(normalized);
  };

  addDir(e.XDG_RUNTIME_DIR);
  if (platform === 'linux' && typeof e.XDG_RUNTIME_DIR === 'string' && e.XDG_RUNTIME_DIR.trim()) {
    const xdg = e.XDG_RUNTIME_DIR.trim().replace(/\/+$/, '');
    addDir(`${xdg}/app/com.discordapp.Discord`);
    addDir(`${xdg}/snap.discord`);
    addDir(`${xdg}/app/com.discordapp.DiscordCanary`);
    addDir(`${xdg}/app/com.discordapp.DiscordPTB`);
  }
  addDir(e.TMPDIR);
  addDir(e.TMP);
  addDir(e.TEMP);
  addDir('/tmp');

  const paths = [];
  for (const dir of dirs) {
    for (let i = 0; i < 10; i++) {
      paths.push(path.posix.join(dir, `discord-ipc-${i}`));
    }
  }
  return paths;
}

function sanitizeRendererPresence(raw) {
  const input = raw && typeof raw === 'object' && !Array.isArray(raw) ? raw : {};
  const rawMode = typeof input.mode === 'string' ? input.mode.trim().toLowerCase() : 'hub';
  const mode = ALLOWED_MODES.has(rawMode) ? rawMode : 'hub';
  const rawView = typeof input.view === 'string' ? input.view.trim().toLowerCase() : 'hub';
  const view = ALLOWED_VIEWS.has(rawView) ? rawView : 'hub';
  const rawVis = typeof input.visibility === 'string' ? input.visibility.trim().toLowerCase() : '';
  const visibility = ALLOWED_VISIBILITIES.has(rawVis) ? rawVis : '';
  const rawGameMode = typeof input.gameMode === 'string' ? input.gameMode.trim().toLowerCase() : '';
  const gameMode = ALLOWED_GAME_MODES.has(rawGameMode) ? rawGameMode : 'highest-score';

  const slotNumber =
    Number.isInteger(input.slotNumber) && input.slotNumber >= 1 && input.slotNumber <= 999999
      ? input.slotNumber
      : 0;
  const maxPlayers =
    Number.isInteger(input.maxPlayers) && input.maxPlayers >= 1 && input.maxPlayers <= 4
      ? input.maxPlayers
      : 4;
  const rawPlayers = Number.isInteger(input.playerCount) ? input.playerCount : 1;
  const playerCount = Math.max(1, Math.min(maxPlayers, rawPlayers));

  return {
    mode,
    view,
    map: formatMapLabel(typeof input.map === 'string' ? input.map : ''),
    roomCode: sanitizeDeepLinkRoomStrict(typeof input.roomCode === 'string' ? input.roomCode : ''),
    slotNumber,
    visibility,
    playerCount,
    maxPlayers,
    gameMode,
    liveId: isValidLiveId(input.liveId) ? input.liveId.trim() : '',
    online: input.online !== false,
    alone: input.alone === true,
  };
}

function presenceSessionKey(p) {
  if (!p || typeof p !== 'object') return 'hub';
  const mode = p.mode || 'hub';
  if (mode === 'lobby') return `lobby:${p.roomCode || 'offline'}`;
  if (mode === 'match') return `match:${p.roomCode || p.liveId || p.map || 'local'}`;
  if (mode === 'spectate') return `spectate:${p.liveId || p.map || 'live'}`;
  if (mode === 'replay') return `replay:${p.map || 'file'}`;
  if (mode === 'tutorial') return 'tutorial';
  return 'hub';
}

function buildDiscordActivity(rawPresence, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const p = sanitizeRendererPresence(rawPresence);
  const origin = normalizeDiscordOrigin(opts.serverUrl);
  const nowSec = Math.floor(
    (typeof opts.startedAt === 'number' && Number.isFinite(opts.startedAt) && opts.startedAt > 0
      ? opts.startedAt
      : Date.now()) / 1000
  );

  const activity = {
    timestamps: { start: nowSec },
    assets: {
      large_image: 'ants_logo',
      large_text: 'Ants & Uncles',
    },
  };

  const playOnWebButton = origin ? { label: 'Play on Web', url: `${origin}/` } : null;

  if (p.mode === 'lobby') {
    const mapPart = p.map ? ` — ${p.map}` : '';
    const lobbyHeading = p.slotNumber > 0 ? `Lobby #${p.slotNumber}` : 'Game Lobby';
    activity.details = cleanDiscordText(`${lobbyHeading}${mapPart}`, 128);
    if (!p.online || !p.roomCode) {
      activity.state = 'Offline Lobby';
      if (playOnWebButton) {
        activity.buttons = [playOnWebButton];
      }
    } else if (p.visibility === 'public') {
      activity.state = 'In Public Lobby';
      activity.party = {
        id: buildPartyId(p.roomCode),
        size: [p.playerCount, p.maxPlayers],
      };
      const buttons = [];
      if (origin && p.playerCount < p.maxPlayers) {
        const joinUrl = `${origin}/?room=${encodeURIComponent(p.roomCode)}`;
        if (isSafeDiscordButtonUrl(joinUrl)) {
          buttons.push({ label: 'Join Lobby', url: joinUrl });
        }
      }
      if (playOnWebButton) {
        buttons.push(playOnWebButton);
      }
      if (buttons.length > 0) {
        activity.buttons = buttons.slice(0, 2);
      }
    } else {
      activity.state = 'In Private Lobby';
      activity.party = {
        id: buildPartyId(p.roomCode),
        size: [p.playerCount, p.maxPlayers],
      };
      activity.secrets = {
        join: buildJoinSecret(p.roomCode),
      };
      activity.instance = true;
    }
    return activity;
  }

  if (p.mode === 'match') {
    activity.details = cleanDiscordText(p.map ? `Playing ${p.map}` : 'Playing Match', 128);
    if (p.alone) {
      activity.state = 'Solo Practice';
    } else {
      activity.state = p.gameMode === '187' ? 'In Match — Mode 187' : 'In Match — Highest Score';
    }
    const buttons = [];
    if (origin && p.online && !p.alone && p.visibility !== 'invite' && p.liveId) {
      const watchUrl = `${origin}/play?live=${encodeURIComponent(p.liveId)}`;
      if (isSafeDiscordButtonUrl(watchUrl)) {
        buttons.push({ label: 'Watch Live', url: watchUrl });
      }
    }
    if (playOnWebButton) {
      buttons.push(playOnWebButton);
    }
    if (buttons.length > 0) {
      activity.buttons = buttons.slice(0, 2);
    }
    return activity;
  }

  if (p.mode === 'spectate') {
    activity.details = cleanDiscordText(p.map ? `Spectating ${p.map}` : 'Spectating Live Match', 128);
    activity.state = 'Watching Live';
    const buttons = [];
    if (origin && p.liveId) {
      const watchUrl = `${origin}/play?live=${encodeURIComponent(p.liveId)}`;
      if (isSafeDiscordButtonUrl(watchUrl)) {
        buttons.push({ label: 'Watch Live', url: watchUrl });
      }
    }
    if (playOnWebButton) {
      buttons.push(playOnWebButton);
    }
    if (buttons.length > 0) {
      activity.buttons = buttons.slice(0, 2);
    }
    return activity;
  }

  if (p.mode === 'replay') {
    activity.details = cleanDiscordText(p.map ? `Watching Replay — ${p.map}` : 'Watching Replay', 128);
    activity.state = 'Reviewing Match';
    if (playOnWebButton) {
      activity.buttons = [playOnWebButton];
    }
    return activity;
  }

  if (p.mode === 'tutorial') {
    activity.details = 'Interactive Tutorial';
    activity.state = 'Learning the Colony';
    if (playOnWebButton) {
      activity.buttons = [playOnWebButton];
    }
    return activity;
  }

  if (p.view === 'mapmaker') {
    activity.details = 'Map Maker';
    activity.state = 'Designing a Map';
  } else if (p.view === 'history') {
    activity.details = 'Match History';
    activity.state = 'Reviewing Matches';
  } else {
    activity.details = 'In Hub';
    activity.state = 'Browsing Lobbies';
  }
  if (playOnWebButton) {
    activity.buttons = [playOnWebButton];
  }
  return activity;
}

function nextNonce() {
  if (typeof crypto.randomUUID === 'function') {
    return crypto.randomUUID();
  }
  return crypto.randomBytes(16).toString('hex');
}

// A socket that is let go keeps one listener for 'error', so that a late error of the pipe is never an uncaught exception of the main process.
function quietlyDestroy(sock) {
  if (!sock) return;
  try {
    sock.removeAllListeners();
    sock.on('error', () => {});
    sock.destroy();
  } catch (_err) {}
}

class DiscordRpcClient {
  constructor(options) {
    const opts = options && typeof options === 'object' ? options : {};
    this._clientId = isValidClientId(opts.clientId) ? opts.clientId.trim() : '';
    this._pid = Number.isInteger(opts.pid) && opts.pid > 0 ? opts.pid : process.pid;
    this._serverUrl = typeof opts.serverUrl === 'string' ? opts.serverUrl : '';
    this._platform = typeof opts.platform === 'string' ? opts.platform : process.platform;
    this._env = opts.env && typeof opts.env === 'object' ? opts.env : process.env;
    this._hasCustomConnect = typeof opts.connectFn === 'function';
    this._connectFn = this._hasCustomConnect ? opts.connectFn : (ipcPath) => net.createConnection(ipcPath);
    this._fs = opts.fs && typeof opts.fs.lstatSync === 'function' ? opts.fs : (this._hasCustomConnect ? null : fs);
    this._getUidFn =
      typeof opts.getUidFn === 'function'
        ? opts.getUidFn
        : (typeof process.getuid === 'function' ? () => process.getuid() : null);
    this._onActivityJoin = typeof opts.onActivityJoin === 'function' ? opts.onActivityJoin : null;
    this._onReady = typeof opts.onReady === 'function' ? opts.onReady : null;
    this._minReconnectMs =
      typeof opts.minReconnectMs === 'number' && opts.minReconnectMs >= 10
        ? opts.minReconnectMs
        : DEFAULT_MIN_RECONNECT_MS;
    this._maxReconnectMs =
      typeof opts.maxReconnectMs === 'number' && opts.maxReconnectMs >= this._minReconnectMs
        ? opts.maxReconnectMs
        : DEFAULT_MAX_RECONNECT_MS;
    this._handshakeTimeoutMs =
      typeof opts.handshakeTimeoutMs === 'number' && opts.handshakeTimeoutMs >= 10
        ? opts.handshakeTimeoutMs
        : DEFAULT_HANDSHAKE_TIMEOUT_MS;
    this._nowFn = typeof opts.nowFn === 'function' ? opts.nowFn : () => Date.now();

    this._socket = null;
    this._ready = false;
    this._connecting = false;
    this._destroyed = false;
    this._reconnectTimer = null;
    this._handshakeTimer = null;
    this._reconnectDelayMs = this._minReconnectMs;
    this._presence = sanitizeRendererPresence({ mode: 'hub' });
    this._presenceSessionKey = presenceSessionKey(this._presence);
    this._presenceStartedAt = this._nowFn();
    this._cleared = false;
    this._lastSentKey = '';
  }

  getClientId() {
    return this._clientId;
  }

  getPid() {
    return this._pid;
  }

  isReady() {
    return Boolean(this._ready && !this._destroyed && this._socket);
  }

  setClientId(rawClientId) {
    if (this._destroyed) return false;
    if (!isValidClientId(rawClientId)) return false;
    const clean = rawClientId.trim();
    if (clean === this._clientId) {
      if (!this._ready && !this._connecting && !this._reconnectTimer) {
        this.start();
      }
      return true;
    }
    this._clientId = clean;
    if (this._socket) {
      this._teardownSocket(false);
    }
    this._clearReconnectTimer();
    this._reconnectDelayMs = this._minReconnectMs;
    this.start();
    return true;
  }

  start() {
    if (this._destroyed || !this._clientId) return false;
    if (this._ready || this._connecting) return true;
    this._clearReconnectTimer();
    this._probeNext(getIpcCandidatePaths(this._platform, this._env), 0);
    return true;
  }

  setPresence(rawPresence) {
    if (this._destroyed) return false;
    const next = sanitizeRendererPresence(rawPresence);
    const nextKey = presenceSessionKey(next);
    if (nextKey !== this._presenceSessionKey || this._cleared) {
      this._presenceSessionKey = nextKey;
      this._presenceStartedAt = this._nowFn();
    }
    this._presence = next;
    this._cleared = false;
    return this._flushActivity(false);
  }

  setPid(newPid, nextPresence) {
    if (this._destroyed) return false;
    if (!Number.isInteger(newPid) || newPid <= 0) return false;
    const pidChanged = newPid !== this._pid;
    this._pid = newPid;
    if (nextPresence && typeof nextPresence === 'object') {
      const next = sanitizeRendererPresence(nextPresence);
      const nextKey = presenceSessionKey(next);
      if (nextKey !== this._presenceSessionKey || this._cleared) {
        this._presenceSessionKey = nextKey;
        this._presenceStartedAt = this._nowFn();
      }
      this._presence = next;
      this._cleared = false;
    }
    return this._flushActivity(pidChanged);
  }

  clearActivity() {
    if (this._destroyed) return false;
    this._cleared = true;
    this._lastSentKey = '';
    if (!this.isReady()) return false;
    return this._sendFrame(OP_FRAME, {
      cmd: 'SET_ACTIVITY',
      args: { pid: this._pid, activity: null },
      nonce: nextNonce(),
    });
  }

  destroy() {
    if (this._destroyed) return;
    this._destroyed = true;
    this._clearReconnectTimer();
    this._clearHandshakeTimer();
    this._teardownSocket(true);
  }

  _clearReconnectTimer() {
    if (this._reconnectTimer) {
      clearTimeout(this._reconnectTimer);
      this._reconnectTimer = null;
    }
  }

  _clearHandshakeTimer() {
    if (this._handshakeTimer) {
      clearTimeout(this._handshakeTimer);
      this._handshakeTimer = null;
    }
  }

  _scheduleReconnect() {
    if (this._destroyed || !this._clientId || this._reconnectTimer) return;
    const delay = this._reconnectDelayMs;
    this._reconnectDelayMs = Math.min(this._maxReconnectMs, Math.round(delay * 2));
    this._reconnectTimer = setTimeout(() => {
      this._reconnectTimer = null;
      if (this._destroyed || !this._clientId) return;
      this.start();
    }, delay);
    if (this._reconnectTimer && typeof this._reconnectTimer.unref === 'function') {
      this._reconnectTimer.unref();
    }
  }

  _teardownSocket(sendClose) {
    const sock = this._socket;
    this._socket = null;
    this._ready = false;
    this._connecting = false;
    this._lastSentKey = '';
    this._clearHandshakeTimer();
    if (!sock) return;
    try {
      if (sendClose && !sock.destroyed && sock.writable) {
        sock.write(encodeFrame(OP_CLOSE, {}));
      }
    } catch (_err) {}
    quietlyDestroy(sock);
  }

  _probeNext(candidates, index) {
    if (this._destroyed || !this._clientId) {
      this._connecting = false;
      return;
    }
    if (!Array.isArray(candidates) || index >= candidates.length) {
      this._connecting = false;
      this._scheduleReconnect();
      return;
    }

    this._connecting = true;
    const ipcPath = candidates[index];
    if (this._platform !== 'win32' && this._fs && this._getUidFn) {
      let stat;
      try {
        stat = this._fs.lstatSync(ipcPath);
      } catch (_err) {
        this._probeNext(candidates, index + 1);
        return;
      }
      if (!stat || typeof stat.isSocket !== 'function' || !stat.isSocket() || stat.uid !== this._getUidFn()) {
        this._probeNext(candidates, index + 1);
        return;
      }
    }
    let sock;
    try {
      sock = this._connectFn(ipcPath);
    } catch (_err) {
      this._probeNext(candidates, index + 1);
      return;
    }
    if (!sock || typeof sock.on !== 'function') {
      this._probeNext(candidates, index + 1);
      return;
    }

    this._socket = sock;
    let settled = false;
    let connected = false;

    const failProbe = () => {
      if (settled) return;
      settled = true;
      if (this._socket === sock) {
        this._teardownSocket(false);
      } else {
        quietlyDestroy(sock);
      }
      if (!this._destroyed) {
        this._probeNext(candidates, index + 1);
      }
    };

    const handleDisconnect = () => {
      if (this._socket !== sock) return;
      this._teardownSocket(false);
      if (!this._destroyed) {
        this._scheduleReconnect();
      }
    };

    const parser = createFrameParser(
      (frame) => {
        if (this._socket !== sock || this._destroyed) return;
        this._handleFrame(
          frame,
          () => {
            if (settled) return;
            settled = true;
            this._clearHandshakeTimer();
            this._connecting = false;
            this._ready = true;
            this._reconnectDelayMs = this._minReconnectMs;
            this._sendFrame(OP_FRAME, {
              cmd: 'SUBSCRIBE',
              evt: 'ACTIVITY_JOIN',
              args: {},
              nonce: nextNonce(),
            });
            if (!this._cleared) {
              this._flushActivity(true);
            }
            if (this._onReady) {
              try {
                this._onReady();
              } catch (_err) {}
            }
          },
          () => {
            if (!settled) failProbe();
            else handleDisconnect();
          }
        );
      },
      () => {
        if (!settled) failProbe();
        else handleDisconnect();
      }
    );

    this._clearHandshakeTimer();
    this._handshakeTimer = setTimeout(() => {
      if (!settled) failProbe();
    }, this._handshakeTimeoutMs);
    if (this._handshakeTimer && typeof this._handshakeTimer.unref === 'function') {
      this._handshakeTimer.unref();
    }

    sock.on('connect', () => {
      if (this._socket !== sock || this._destroyed || settled) return;
      connected = true;
      try {
        sock.write(encodeFrame(OP_HANDSHAKE, { v: 1, client_id: this._clientId }));
      } catch (_err) {
        failProbe();
      }
    });

    sock.on('data', (chunk) => {
      if (this._socket !== sock || this._destroyed) return;
      parser(chunk);
    });

    sock.on('error', () => {
      if (!settled) failProbe();
      else handleDisconnect();
    });

    sock.on('close', () => {
      if (!settled) {
        failProbe();
      } else {
        handleDisconnect();
      }
    });
  }

  _handleFrame(frame, markReady, onRemoteClose) {
    if (!frame) return;
    if (frame.opcode === OP_PING) {
      this._sendFrame(OP_PONG, frame.rawPayload && frame.rawPayload.length > 0 ? frame.rawPayload : {});
      return;
    }
    if (frame.opcode === OP_CLOSE) {
      if (typeof onRemoteClose === 'function') {
        onRemoteClose();
      } else {
        this._teardownSocket(false);
        this._scheduleReconnect();
      }
      return;
    }
    if (frame.opcode !== OP_FRAME || !frame.data || typeof frame.data !== 'object') return;

    const msg = frame.data;
    if (msg.cmd === 'DISPATCH' && msg.evt === 'READY') {
      if (typeof markReady === 'function') markReady();
      return;
    }
    if (msg.cmd === 'DISPATCH' && msg.evt === 'ACTIVITY_JOIN') {
      const rawSecret = msg.data && typeof msg.data.secret === 'string' ? msg.data.secret : '';
      const roomCode = parseJoinSecret(rawSecret);
      if (roomCode && this._onActivityJoin) {
        try {
          this._onActivityJoin(roomCode, rawSecret);
        } catch (_err) {}
      }
    }
  }

  _flushActivity(force) {
    if (!this.isReady() || this._cleared) return false;
    const activity = buildDiscordActivity(this._presence, {
      serverUrl: this._serverUrl,
      startedAt: this._presenceStartedAt,
    });
    const args = { pid: this._pid, activity };
    const serialized = JSON.stringify(args);
    if (!force && serialized === this._lastSentKey) {
      return true;
    }
    this._lastSentKey = serialized;
    return this._sendFrame(OP_FRAME, {
      cmd: 'SET_ACTIVITY',
      args,
      nonce: nextNonce(),
    });
  }

  _sendFrame(opcode, payload) {
    if (!this._socket || this._socket.destroyed) return false;
    try {
      this._socket.write(encodeFrame(opcode, payload));
      return true;
    } catch (_err) {
      this._teardownSocket(false);
      this._scheduleReconnect();
      return false;
    }
  }
}

// The presence of the whole app on one connection: the hub's own (what the window shows) and, while the native game runs, the game's (the connection then speaks for the game's process id).
// `rpc` is a DiscordRpcClient (or anything with setPresence and setPid).
function createPresenceController(rpc, options) {
  const opts = options && typeof options === 'object' ? options : {};
  const selfPid = Number.isInteger(opts.selfPid) && opts.selfPid > 0 ? opts.selfPid : process.pid;
  let renderer = sanitizeRendererPresence({ mode: 'hub', view: 'hub' });
  let game = null;

  return {
    isGameActive: () => game !== null,

    // What the window says it is doing. While a game runs, only what the game itself shows is taken in (a live match's id, the map, the mode); the rest is kept for the game's end.
    rendererPresence(raw) {
      const clean = sanitizeRendererPresence(raw);
      if (!game) {
        renderer = clean;
        return rpc.setPresence(clean);
      }
      const inMatch = game.presence.mode === 'match' || game.presence.mode === 'spectate';
      if (inMatch && clean.mode === game.presence.mode) {
        const merged = { ...game.presence };
        if (clean.map) merged.map = clean.map;
        if (game.presence.mode === 'match' && game.presence.online && !game.presence.alone && clean.liveId) {
          merged.liveId = clean.liveId;
          merged.gameMode = clean.gameMode;
        }
        game.presence = sanitizeRendererPresence(merged);
        return rpc.setPid(game.pid, game.presence);
      }
      renderer = clean;
      return false;
    },

    gameStarted(pid, presence) {
      if (!Number.isInteger(pid) || pid <= 0) return false;
      game = { pid, presence: sanitizeRendererPresence(presence) };
      return rpc.setPid(pid, game.presence);
    },

    gameEnded() {
      if (!game) return false;
      game = null;
      return rpc.setPid(selfPid, renderer);
    },
  };
}

// Finds the application's public client id (what the hub's /hub/me says) without asking at every poll of the hub: an answer that has none is asked again after `missCooldownMs`, a failed ask after `errorCooldownMs`,
// and one ask at a time is open. fetchClientId() gives the id ('' when the hub has none) or throws.
function createClientIdDiscovery(options) {
  const opts = options && typeof options === 'object' ? options : {};
  const nowFn = typeof opts.nowFn === 'function' ? opts.nowFn : () => Date.now();
  const missCooldownMs = Number.isFinite(opts.missCooldownMs) && opts.missCooldownMs >= 0 ? opts.missCooldownMs : DEFAULT_CLIENT_ID_MISS_COOLDOWN_MS;
  const errorCooldownMs = Number.isFinite(opts.errorCooldownMs) && opts.errorCooldownMs >= 0 ? opts.errorCooldownMs : DEFAULT_CLIENT_ID_ERROR_COOLDOWN_MS;
  let inFlight = false;
  let notBefore = 0;

  return {
    async discover() {
      if (inFlight || typeof opts.fetchClientId !== 'function' || typeof opts.hasClientId !== 'function' || typeof opts.onClientId !== 'function') return '';
      if (opts.hasClientId() || nowFn() < notBefore) return '';
      inFlight = true;
      try {
        const id = await opts.fetchClientId();
        if (isValidClientId(id)) {
          notBefore = 0;
          opts.onClientId(id.trim());
          return id.trim();
        }
        notBefore = nowFn() + missCooldownMs;
        return '';
      } catch (_err) {
        notBefore = nowFn() + errorCooldownMs;
        return '';
      } finally {
        inFlight = false;
      }
    },
  };
}

function createDiscordRpcClient(options) {
  return new DiscordRpcClient(options);
}

module.exports = {
  OP_HANDSHAKE,
  OP_FRAME,
  OP_CLOSE,
  OP_PING,
  OP_PONG,
  MAX_FRAME_BYTES,
  CLIENT_ID_RE,
  LIVE_ID_RE,
  isValidClientId,
  isValidLiveId,
  isSafeDiscordButtonUrl,
  normalizeDiscordOrigin,
  cleanDiscordText,
  formatMapLabel,
  buildPartyId,
  buildJoinSecret,
  parseJoinSecret,
  encodeFrame,
  createFrameParser,
  getIpcCandidatePaths,
  sanitizeRendererPresence,
  buildDiscordActivity,
  DiscordRpcClient,
  createDiscordRpcClient,
  createPresenceController,
  createClientIdDiscovery,
};
