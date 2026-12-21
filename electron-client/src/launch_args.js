'use strict';

const path = require('path');
const { isLoopbackUrl, isPinnedOriginUrl } = require('./server_policy');
const { validMapName } = require('./map_cache');

const VALID_LIGHTING_PRESETS = new Set(['day', 'sunset', 'night', 'twilight', 'overcast', 'storm', 'snow']);
const VALID_GAME_MODES = new Set(['highest-score', '187']);
const NAME_PASS_RE = /^[1-9][0-9]{0,11}\.[0-9a-f]{32}$/;
const ROOM_CODE_RE = /^[A-Za-z0-9][A-Za-z0-9_-]{0,31}$/;
const TOKEN_RE = /^[A-Za-z0-9._~+/=][A-Za-z0-9._~+/=-]{0,127}$/;
const TEAMS_SINGLE_RE = /^([0-3])\+([0-3])(-)?$/;
const TEAMS_TWO_PAIR_RE = /^([0-3])\+([0-3]),([0-3])\+([0-3])$/;
const TEAMS_PACKED_RE = /^t:([0-2]{4})$/;
const FILL_BOTS_RE = /^(?:none|easy|medium|hard)(?:,(?:none|easy|medium|hard)){3}$/i;
const BOT_STR_RE = /^[0-3](?::(?:easy|medium|hard))?$/i;
const SENSITIVE_VALUE_FLAGS = new Set(['--name-pass', '--seat-key', '--token']);

function hasControlChars(str) {
  return /[\x00-\x1f\x7f]/.test(str);
}

function normalizeNamePass(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  return NAME_PASS_RE.test(trimmed) ? trimmed : '';
}

function normalizeRoomCode(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  return ROOM_CODE_RE.test(trimmed) ? trimmed : '';
}

function normalizeTeamsSpec(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim().toLowerCase();
  if (trimmed === 'ffa') return 'ffa';
  let match = TEAMS_SINGLE_RE.exec(trimmed);
  if (match) {
    if (match[1] === match[2]) return '';
    return trimmed;
  }
  match = TEAMS_TWO_PAIR_RE.exec(trimmed);
  if (match) {
    const seats = new Set([match[1], match[2], match[3], match[4]]);
    return seats.size === 4 ? trimmed : '';
  }
  match = TEAMS_PACKED_RE.exec(trimmed);
  if (match) {
    const digits = match[1];
    let c1 = 0;
    let c2 = 0;
    for (let i = 0; i < 4; i++) {
      if (digits[i] === '1') c1++;
      else if (digits[i] === '2') c2++;
    }
    return c1 <= 2 && c2 <= 2 ? trimmed : '';
  }
  return '';
}

function normalizeGameMode(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim().toLowerCase();
  return VALID_GAME_MODES.has(trimmed) ? trimmed : '';
}

function normalizeToken(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  if (!trimmed || trimmed.startsWith('-') || hasControlChars(trimmed)) return '';
  return TOKEN_RE.test(trimmed) ? trimmed : '';
}

function normalizePlayerName(raw) {
  if (typeof raw !== 'string') return '';
  const stripped = raw.replace(/[\x00-\x1f\x7f]/g, '').trim().replace(/^-+/, '').trim().slice(0, 32);
  return stripped;
}

function normalizeSafePathArg(raw, requireLvlExt) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim();
  if (!trimmed || trimmed.startsWith('-') || hasControlChars(trimmed)) return '';
  if (requireLvlExt && !/\.lvl$/i.test(trimmed)) return '';
  return trimmed;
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
 * Returns empty string for missing, non-HTTP(S), userinfo-bearing, or policy-disallowed URLs.
 */
function normalizeMapServerUrl(rawUrl, policyOpts) {
  if (typeof rawUrl !== 'string') return '';
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || hasControlChars(trimmed)) return '';
  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return '';
  }
  if (parsed.username || parsed.password) return '';
  if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') {
    return '';
  }
  const allowLoopback = !(policyOpts && policyOpts.allowLoopback === false);
  const pinnedOrigin = policyOpts && typeof policyOpts.pinnedOrigin === 'string' ? policyOpts.pinnedOrigin.trim() : '';
  if (pinnedOrigin) {
    if (!isPinnedOriginUrl(parsed.toString(), pinnedOrigin, { allowWs: false })) {
      return '';
    }
  } else if (!allowLoopback && (isLoopbackUrl(parsed.toString()) || parsed.protocol !== 'https:')) {
    return '';
  }
  parsed.search = '';
  parsed.hash = '';
  return parsed.toString().replace(/\/+$/, '');
}

/**
 * Convert an HTTP(S) or WS(S) server base URL into the ants_server WebSocket door URL
 * expected by `ants.exe --join-url` or `--server`.
 */
function toGameWsUrl(rawUrl, policyOpts) {
  if (typeof rawUrl !== 'string') return '';
  const trimmed = rawUrl.trim();
  if (!trimmed || trimmed.includes('\\') || hasControlChars(trimmed)) return '';

  let parsed;
  try {
    parsed = new URL(trimmed);
  } catch (_err) {
    return '';
  }
  if (parsed.username || parsed.password) return '';

  if (parsed.protocol === 'http:') {
    parsed.protocol = 'ws:';
  } else if (parsed.protocol === 'https:') {
    parsed.protocol = 'wss:';
  } else if (parsed.protocol !== 'ws:' && parsed.protocol !== 'wss:') {
    return '';
  }

  const allowLoopback = !(policyOpts && policyOpts.allowLoopback === false);
  const pinnedOrigin = policyOpts && typeof policyOpts.pinnedOrigin === 'string' ? policyOpts.pinnedOrigin.trim() : '';
  if (pinnedOrigin) {
    if (!isPinnedOriginUrl(parsed.toString(), pinnedOrigin, { allowWs: true })) {
      return '';
    }
  } else if (!allowLoopback && (isLoopbackUrl(parsed.toString()) || parsed.protocol !== 'wss:')) {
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

function normalizeFillBotsSpec(raw) {
  if (typeof raw !== 'string') return '';
  const trimmed = raw.trim().toLowerCase();
  return FILL_BOTS_RE.test(trimmed) ? trimmed : '';
}

/**
 * Return a copy of CLI args with sensitive secret values (`--name-pass`, `--seat-key`, `--token`)
 * replaced by `[REDACTED]` before sending across IPC or logging.
 */
function redactSensitiveArgs(args) {
  if (!Array.isArray(args)) return [];
  const out = [];
  for (let i = 0; i < args.length; i++) {
    const cur = String(args[i]);
    out.push(cur);
    if (SENSITIVE_VALUE_FLAGS.has(cur) && i + 1 < args.length) {
      out.push('[REDACTED]');
      i += 1;
    }
  }
  return out;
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
  const pinnedOrigin =
    policyOpts && typeof policyOpts.pinnedOrigin === 'string' ? policyOpts.pinnedOrigin.trim() : '';
  const urlPolicy = { allowLoopback, pinnedOrigin };
  const args = [];

  const isTutorial = opts.tutorial === true;
  const safeReplayPath = isTutorial ? '' : normalizeSafePathArg(opts.replay, false);
  const isReplay = safeReplayPath.length > 0;
  const cleanRoom = isTutorial ? '' : normalizeRoomCode(opts.room);

  let joinUrl = !isTutorial && typeof opts.joinUrl === 'string' && opts.joinUrl.trim() ? toGameWsUrl(opts.joinUrl, urlPolicy) : '';
  if (!isTutorial && !joinUrl && !isReplay && typeof opts.server === 'string' && opts.server.trim() && cleanRoom) {
    joinUrl = toGameWsUrl(opts.server, urlPolicy);
  }
  const isOnline = !isTutorial && !isReplay && Boolean(joinUrl);

  if (isTutorial) {
    args.push('--tutorial');
  } else if (isReplay) {
    args.push('--replay', safeReplayPath);
    if (opts.replayLive === true) args.push('--replay-live');
  } else if (isOnline) {
    args.push('--join-url', joinUrl);
    if (cleanRoom) {
      args.push('--room', cleanRoom);
    }
    const seat = Number.isInteger(opts.seat)
      ? opts.seat
      : Number.isInteger(opts.player)
      ? opts.player
      : null;
    if (seat !== null && seat >= 0 && seat <= 3) {
      args.push('--seat', String(seat));
    }
    const cleanToken = normalizeToken(opts.token);
    if (cleanToken) {
      args.push('--token', cleanToken);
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
      if (baseName && !baseName.startsWith('-') && validMapName(baseName)) {
        args.push('--room-map', baseName);
      }
    }
    if (Number.isInteger(opts.roomSeats) && opts.roomSeats >= 2 && opts.roomSeats <= 4) {
      args.push('--room-seats', String(opts.roomSeats));
    }
    const cleanRoomTeams = normalizeTeamsSpec(opts.roomTeams);
    if (cleanRoomTeams) {
      args.push('--room-teams', cleanRoomTeams);
    }
    if (opts.roomLeaderStart === true) {
      args.push('--room-leader-start');
    }
    const fillPlan =
      typeof opts.fillBots === 'string' && opts.fillBots.trim()
        ? normalizeFillBotsSpec(opts.fillBots)
        : buildFillBotsPlan(opts.bots);
    if (fillPlan) {
      args.push('--fill-bots', fillPlan);
    }
    if (Number.isInteger(opts.startWhen) && opts.startWhen >= 1 && opts.startWhen <= 4) {
      args.push('--start-when', String(opts.startWhen));
    }
    if (opts.launchSync === true) {
      args.push('--launch-sync');
    }
  } else {
    if (typeof opts.server === 'string' && opts.server.trim()) {
      const menuServerUrl = toGameWsUrl(opts.server, urlPolicy);
      if (menuServerUrl) {
        args.push('--server', menuServerUrl);
      }
    }
    const safeMapPath = normalizeSafePathArg(opts.map, true);
    if (safeMapPath) {
      args.push('--map', safeMapPath);
    }
    if (typeof opts.player === 'number' && Number.isInteger(opts.player) && opts.player >= 0 && opts.player <= 3) {
      args.push('--player', String(opts.player));
    }
    if (opts.alone === true) {
      args.push('--alone');
    } else if (Array.isArray(opts.bots)) {
      for (const bot of opts.bots.slice(0, 4)) {
        if (typeof bot === 'string') {
          const cleanBot = bot.trim().toLowerCase();
          if (BOT_STR_RE.test(cleanBot)) {
            args.push('--bot', cleanBot);
          }
        } else if (bot && typeof bot === 'object' && Number.isInteger(bot.seat) && bot.seat >= 0 && bot.seat <= 3) {
          const lvl = typeof bot.level === 'string' ? bot.level.trim().toLowerCase() : '';
          if (!lvl) {
            args.push('--bot', String(bot.seat));
          } else if (lvl === 'easy' || lvl === 'medium' || lvl === 'hard') {
            args.push('--bot', `${bot.seat}:${lvl}`);
          }
        }
      }
    }
    const cleanTeams = normalizeTeamsSpec(opts.teams);
    if (cleanTeams) {
      args.push('--teams', cleanTeams);
    }
    const cleanGameMode = normalizeGameMode(opts.gameMode);
    if (cleanGameMode) {
      args.push('--game-mode', cleanGameMode);
    }
    const countdown =
      typeof opts.startCardSeconds === 'number'
        ? opts.startCardSeconds
        : cfg.startCardSeconds;
    if (Number.isInteger(countdown) && countdown >= 0 && countdown <= 60) {
      args.push('--start-card-seconds', String(countdown));
    }
  }

  const playerName = normalizePlayerName(
    typeof opts.name === 'string' && opts.name.trim()
      ? opts.name
      : cfg.playerName
  );
  if (playerName) {
    args.push('--name', playerName);
  }

  if (!isTutorial) {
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

    const mapCache = normalizeSafePathArg(
      typeof opts.mapCache === 'string' && opts.mapCache.trim()
        ? opts.mapCache
        : typeof cfg.mapCache === 'string' && cfg.mapCache.trim()
        ? cfg.mapCache
        : '',
      false
    );
    if (mapCache) {
      args.push('--map-cache', mapCache);
    }
  }

  // 3D mode is the unconditional default in ants (no --view flag needed).

  if (!isTutorial && typeof opts.lighting === 'string') {
    const preset = opts.lighting.trim().toLowerCase();
    if (VALID_LIGHTING_PRESETS.has(preset)) {
      args.push('--lighting', preset);
    }
  }

  if (!isTutorial && !isOnline && opts.fog === true) {
    args.push(opts.exploredStart === true ? '--explored-start' : '--fog');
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

  const rawFpsLimit = opts.fpsLimit !== undefined ? opts.fpsLimit : cfg.fpsLimit;
  const cleanFpsLimit = String(rawFpsLimit == null ? '' : rawFpsLimit).trim().toLowerCase().replace(/\s*fps$/, '');
  if (cleanFpsLimit === '30' || cleanFpsLimit === '60' || cleanFpsLimit === '120' || cleanFpsLimit === '144') {
    args.push('--fps-limit', cleanFpsLimit);
  } else if (cleanFpsLimit === 'unlimited' || cleanFpsLimit === '0') {
    if (opts.fpsLimit !== undefined || cfg.fpsLimit !== undefined) {
      args.push('--fps-limit', 'unlimited');
    }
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

  const teamColorsSpec = isTutorial ? '' : normalizeTeamColorsSpec(opts.teamColors);
  if (teamColorsSpec) {
    args.push('--team-colors', teamColorsSpec);
  }

  const validDisplayModes = new Set(['windowed', 'borderless', 'fullscreen']);
  const optDispMode = typeof opts.displayMode === 'string' ? opts.displayMode.trim().toLowerCase() : '';
  const cfgDispMode = typeof cfg.displayMode === 'string' ? cfg.displayMode.trim().toLowerCase() : '';
  let displayMode = 'borderless';
  if (validDisplayModes.has(optDispMode)) {
    displayMode = optDispMode;
  } else if (opts.windowed === true && opts.fullscreen !== true) {
    displayMode = 'windowed';
  } else if (opts.fullscreen === true) {
    displayMode = cfgDispMode === 'borderless' || cfgDispMode === 'fullscreen' ? cfgDispMode : 'borderless';
  } else if (validDisplayModes.has(cfgDispMode)) {
    displayMode = cfgDispMode;
  }

  const winSize = opts.windowSize || cfg.resolution;
  const validWinSize =
    typeof winSize === 'string' && /^\d{3,5}[x,]\d{3,5}$/i.test(winSize.trim())
      ? winSize.trim().toLowerCase().replace(',', 'x')
      : '';

  if (displayMode === 'windowed') {
    args.push('--windowed');
    if (validWinSize) {
      args.push('--window-size', validWinSize);
    }
  } else if (displayMode === 'fullscreen') {
    args.push('--display-mode', 'fullscreen');
    if (validWinSize) {
      args.push('--window-size', validWinSize);
    }
  } else {
    args.push('--display-mode', 'borderless');
  }

  const displayIdx =
    typeof opts.display === 'number' ? opts.display : cfg.displayIndex;
  if (Number.isInteger(displayIdx) && displayIdx >= 0 && displayIdx <= 32) {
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
  normalizeRoomCode,
  normalizeTeamsSpec,
  normalizeGameMode,
  normalizeToken,
  normalizePlayerName,
  normalizeFillBotsSpec,
  buildFillBotsPlan,
  redactSensitiveArgs,
  buildGameArgs,
};
