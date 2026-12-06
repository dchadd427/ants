'use strict';

const path = require('path');
const { isLoopbackUrl } = require('./server_policy');

const VALID_LIGHTING_PRESETS = new Set(['day', 'sunset', 'night', 'twilight', 'overcast']);
const NAME_PASS_RE = /^[1-9][0-9]{0,11}\.[0-9a-f]{32}$/;

function normalizeNamePass(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  return NAME_PASS_RE.test(trimmed) ? trimmed : '';
}

function normalizeGraphicsQuality(raw) {
  if (typeof raw !== 'string' && typeof raw !== 'number') return '';
  const v = String(raw).trim().toLowerCase();
  if (v === 'low' || v === '0') return 'low';
  if (v === 'medium' || v === '1') return 'medium';
  if (v === 'high' || v === '2') return 'high';
  return '';
}

/**
 * Normalize custom colony colors (array of up to 4 '#RRGGBB'/'RRGGBB'/'' strings, or CSV string)
 * into a lowercase 6-hex CSV without leading '#' (e.g. ",,9b59b6,f59e0b").
 * Returns empty string if no valid custom colors are set.
 */
function normalizeTeamColorsSpec(teamColors) {
  let rawSlots = null;
  if (Array.isArray(teamColors)) {
    rawSlots = teamColors.slice(0, 4);
  } else if (typeof teamColors === 'string' && teamColors.trim()) {
    rawSlots = teamColors.split(',').slice(0, 4);
  } else {
    return '';
  }

  const slots = ['', '', '', ''];
  let any = false;
  for (let i = 0; i < 4; i++) {
    const raw = typeof rawSlots[i] === 'string' ? rawSlots[i].trim() : '';
    if (!raw) continue;
    const stripped = raw.startsWith('#') ? raw.slice(1) : raw;
    if (/^[0-9a-fA-F]{6}$/.test(stripped)) {
      slots[i] = stripped.toLowerCase();
      any = true;
    }
  }
  return any ? slots.join(',') : '';
}

/**
 * Normalize an HTTP(S) map server base URL for `--map-server`.
 * Returns empty string for missing, non-HTTP(S), or malformed URLs.
 */
function normalizeMapServerUrl(rawUrl, policyOpts) {
  if (typeof rawUrl !== 'string') return '';
  const trimmed = rawUrl.trim();
  if (!trimmed) return '';
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return '';
  }
  if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') {
    return '';
  }
  const allowLoopback = !(policyOpts && policyOpts.allowLoopback === false);
  if (!allowLoopback && isLoopbackUrl(parsed.toString())) {
    return '';
  }
  parsed.search = '';
  parsed.hash = '';
  return parsed.toString().replace(/\/+$/, '');
}

/**
 * Convert an HTTP(S) or WS(S) server base URL into the ants_server WebSocket door URL
 * expected by `ants.exe --join-url` or `--server`.
 *
 * Examples:
 *   http://127.0.0.1:8080     -> ws://127.0.0.1:8080/ws
 *   https://beta.playants.org -> wss://beta.playants.org/ws
 *   ws://127.0.0.1:8080/ws    -> ws://127.0.0.1:8080/ws
 */
function toGameWsUrl(rawUrl, policyOpts) {
  if (typeof rawUrl !== 'string') return '';
  const trimmed = rawUrl.trim();
  if (!trimmed) return '';

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return '';
  }

  if (parsed.protocol === 'http:') {
    parsed.protocol = 'ws:';
  } else if (parsed.protocol === 'https:') {
    parsed.protocol = 'wss:';
  } else if (parsed.protocol !== 'ws:' && parsed.protocol !== 'wss:') {
    return '';
  }

  const allowLoopback = !(policyOpts && policyOpts.allowLoopback === false);
  if (!allowLoopback && isLoopbackUrl(parsed.toString())) {
    return '';
  }

  const cleanPath = parsed.pathname.replace(/\/+$/, '');
  parsed.pathname = cleanPath && cleanPath !== '/' ? cleanPath : '/ws';
  parsed.search = '';
  parsed.hash = '';
  return parsed.toString();
}

/**
 * Build a 4-seat `--fill-bots` plan string (e.g. "none,hard,none,none") from a list
 * of `{ seat, level }` bot descriptors. Returns empty string if no bots are configured.
 */
function buildFillBotsPlan(bots) {
  if (!Array.isArray(bots) || bots.length === 0) return '';
  const slots = ['none', 'none', 'none', 'none'];
  let any = false;
  for (const bot of bots) {
    if (!bot || typeof bot !== 'object') continue;
    if (!Number.isInteger(bot.seat) || bot.seat < 0 || bot.seat > 3) continue;
    const level = typeof bot.level === 'string' ? bot.level.trim().toLowerCase() : '';
    if (level === 'easy' || level === 'medium' || level === 'hard') {
      slots[bot.seat] = level;
      any = true;
    }
  }
  return any ? slots.join(',') : '';
}

/**
 * Build the CLI argument list for launching native `ants` / `ants.exe`.
 */
function buildGameArgs(options, settings, policyOpts) {
  const opts = options && typeof options === 'object' ? options : {};
  const cfg = settings && typeof settings === 'object' ? settings : {};
  const allowLoopback = !(
    (policyOpts && policyOpts.allowLoopback === false) ||
    opts.allowLoopback === false ||
    cfg.allowLoopback === false
  );
  const urlPolicy = { allowLoopback };
  const args = [];

  const isReplay = typeof opts.replay === 'string' && opts.replay.trim().length > 0;
  let joinUrl = typeof opts.joinUrl === 'string' && opts.joinUrl.trim() ? toGameWsUrl(opts.joinUrl, urlPolicy) : '';
  if (!joinUrl && !isReplay && typeof opts.server === 'string' && opts.server.trim() && typeof opts.room === 'string' && opts.room.trim()) {
    joinUrl = toGameWsUrl(opts.server, urlPolicy);
  }
  const isOnline = !isReplay && Boolean(joinUrl);

  if (isReplay) {
    args.push('--replay', opts.replay.trim());
    if (opts.replayLive === true) args.push('--replay-live');
  } else if (isOnline) {
    args.push('--join-url', joinUrl);
    if (typeof opts.room === 'string' && opts.room.trim()) {
      args.push('--room', opts.room.trim());
    }
    const seat = Number.isInteger(opts.seat)
      ? opts.seat
      : Number.isInteger(opts.player)
      ? opts.player
      : null;
    if (seat !== null && seat >= 0 && seat <= 3) {
      args.push('--seat', String(seat));
    }
    if (typeof opts.token === 'string' && opts.token.trim()) {
      args.push('--token', opts.token.trim());
    }
    if (typeof opts.seatKey === 'string') {
      const cleanKey = opts.seatKey.trim().toLowerCase();
      if (/^[0-9a-f]{32}$/.test(cleanKey) && !/^0{32}$/.test(cleanKey)) {
        args.push('--seat-key', cleanKey);
      }
    }
    const validNamePass = normalizeNamePass(opts.namePass);
    if (validNamePass) {
      args.push('--name-pass', validNamePass);
    }
    if (typeof opts.roomMap === 'string' && opts.roomMap.trim()) {
      const baseName = path.win32.basename(opts.roomMap.trim());
      if (baseName) args.push('--room-map', baseName);
    }
    if (Number.isInteger(opts.roomSeats) && opts.roomSeats >= 2 && opts.roomSeats <= 4) {
      args.push('--room-seats', String(opts.roomSeats));
    }
    if (typeof opts.roomTeams === 'string' && opts.roomTeams.trim()) {
      args.push('--room-teams', opts.roomTeams.trim());
    }
    if (opts.roomLeaderStart === true) {
      args.push('--room-leader-start');
    }
    const fillPlan =
      typeof opts.fillBots === 'string' && opts.fillBots.trim()
        ? opts.fillBots.trim()
        : buildFillBotsPlan(opts.bots);
    if (fillPlan) {
      args.push('--fill-bots', fillPlan);
    }
    if (Number.isInteger(opts.startWhen) && opts.startWhen >= 1 && opts.startWhen <= 4) {
      args.push('--start-when', String(opts.startWhen));
    }
  } else {
    if (typeof opts.server === 'string' && opts.server.trim()) {
      const menuServerUrl = toGameWsUrl(opts.server, urlPolicy);
      if (menuServerUrl) {
        args.push('--server', menuServerUrl);
      }
    }
    if (typeof opts.map === 'string' && opts.map.trim()) {
      args.push('--map', opts.map.trim());
    }
    if (typeof opts.player === 'number' && Number.isInteger(opts.player) && opts.player >= 0 && opts.player <= 3) {
      args.push('--player', String(opts.player));
    }
    if (opts.alone === true) {
      args.push('--alone');
    } else if (Array.isArray(opts.bots)) {
      for (const bot of opts.bots) {
        if (typeof bot === 'string' && bot.trim()) {
          args.push('--bot', bot.trim());
        } else if (bot && typeof bot === 'object' && Number.isInteger(bot.seat)) {
          const spec = bot.level ? `${bot.seat}:${bot.level}` : String(bot.seat);
          args.push('--bot', spec);
        }
      }
    }
    if (typeof opts.teams === 'string' && opts.teams.trim()) {
      args.push('--teams', opts.teams.trim());
    }
    if (typeof opts.gameMode === 'string' && opts.gameMode.trim()) {
      args.push('--game-mode', opts.gameMode.trim());
    }
    const countdown =
      typeof opts.startCardSeconds === 'number'
        ? opts.startCardSeconds
        : cfg.startCardSeconds;
    if (Number.isInteger(countdown) && countdown >= 0 && countdown <= 60) {
      args.push('--start-card-seconds', String(countdown));
    }
  }

  const playerName =
    typeof opts.name === 'string' && opts.name.trim()
      ? opts.name.trim()
      : cfg.playerName;
  if (playerName) {
    args.push('--name', playerName);
  }

  const mapServer = normalizeMapServerUrl(
    typeof opts.mapServer === 'string' && opts.mapServer.trim()
      ? opts.mapServer
      : typeof cfg.mapServer === 'string'
      ? cfg.mapServer
      : '',
    urlPolicy
  );
  if (mapServer) {
    args.push('--map-server', mapServer);
  }

  const mapCache =
    typeof opts.mapCache === 'string' && opts.mapCache.trim()
      ? opts.mapCache.trim()
      : typeof cfg.mapCache === 'string' && cfg.mapCache.trim()
      ? cfg.mapCache.trim()
      : '';
  if (mapCache) {
    args.push('--map-cache', mapCache);
  }

  // Always launch in 3D mode with Modern HUD.
  args.push('--view', '3d');
  args.push('--hud-art', 'new');

  if (typeof opts.lighting === 'string') {
    const preset = opts.lighting.trim().toLowerCase();
    if (VALID_LIGHTING_PRESETS.has(preset)) {
      args.push('--lighting', preset);
    }
  }

  const graphicsQuality = normalizeGraphicsQuality(
    opts.graphicsQuality !== undefined ? opts.graphicsQuality : cfg.graphicsQuality
  );
  if (graphicsQuality) {
    args.push('--quality', graphicsQuality);
  }

  const shadows =
    typeof opts.shadows === 'boolean'
      ? opts.shadows
      : typeof cfg.shadows === 'boolean'
      ? cfg.shadows
      : true;
  if (!shadows) {
    args.push('--no-shadows');
  }

  const zoomEnabled =
    typeof opts.zoomEnabled === 'boolean'
      ? opts.zoomEnabled
      : typeof cfg.zoomEnabled === 'boolean'
      ? cfg.zoomEnabled
      : true;
  if (!zoomEnabled) {
    args.push('--no-zoom');
  }

  const teamColorsSpec = normalizeTeamColorsSpec(opts.teamColors);
  if (teamColorsSpec) {
    args.push('--team-colors', teamColorsSpec);
  }

  const wantFullscreen =
    opts.fullscreen === true
      ? true
      : opts.windowed === true
      ? false
      : cfg.displayMode !== 'windowed';

  if (wantFullscreen) {
    args.push('--fullscreen');
  } else {
    args.push('--windowed');
    const winSize = opts.windowSize || cfg.resolution;
    if (typeof winSize === 'string' && /^\d{3,5}[x,]\d{3,5}$/i.test(winSize.trim())) {
      args.push('--window-size', winSize.trim().toLowerCase());
    }
  }

  const displayIdx =
    typeof opts.display === 'number' ? opts.display : cfg.displayIndex;
  if (Number.isInteger(displayIdx) && displayIdx >= 0) {
    args.push('--display', String(displayIdx));
  }

  const showFps = typeof opts.showFps === 'boolean' ? opts.showFps : Boolean(cfg.showFps);
  args.push('--show-fps', showFps ? 'on' : 'off');

  const showPing = typeof opts.showPing === 'boolean' ? opts.showPing : Boolean(cfg.showPing);
  args.push('--show-ping', showPing ? 'on' : 'off');

  return args;
}

module.exports = {
  toGameWsUrl,
  normalizeMapServerUrl,
  normalizeTeamColorsSpec,
  normalizeGraphicsQuality,
  normalizeNamePass,
  buildFillBotsPlan,
  buildGameArgs,
};
