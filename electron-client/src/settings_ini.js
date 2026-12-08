'use strict';

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const VALID_ASPECTS = new Set(['16:9', '16:10', '3:2', '4:3', '20:9', '21:9', '32:9']);
const VALID_ANT_HEALTH = new Set(['hurt', 'all', 'off']);
const VALID_HEALTH_STYLE = new Set(['bar', 'number']);
const VALID_GRAPHICS_QUALITY = new Set(['low', 'medium', 'high']);
const VALID_DISPLAY_MODES = new Set(['windowed', 'borderless', 'fullscreen']);
const VALID_CHAT_FILTERS = new Set(['all', 'team']);

function normalizeGraphicsQuality(raw, fallback) {
  const val = String(raw == null ? '' : raw).trim().toLowerCase();
  if (val === '0' || val === 'low') return 'low';
  if (val === '1' || val === 'medium') return 'medium';
  if (val === '2' || val === 'high') return 'high';
  return fallback;
}

function normalizeDisplayMode(raw, fallback) {
  const val = String(raw == null ? '' : raw).trim().toLowerCase();
  if (val === '0' || val === 'windowed') return 'windowed';
  if (val === '1' || val === 'borderless') return 'borderless';
  if (val === '2' || val === 'fullscreen') return 'fullscreen';
  return fallback;
}

function normalizeChatFilter(raw, fallback) {
  const val = String(raw == null ? '' : raw).trim().toLowerCase();
  if (val === '0' || val === 'all') return 'all';
  if (val === '1' || val === 'team') return 'team';
  return fallback;
}

function normalizeResolution(raw, fallback) {
  const val = String(raw == null ? '' : raw).trim().toLowerCase().replace(',', 'x');
  const m = /^(\d{3,5})x(\d{3,5})$/.exec(val);
  if (!m) return fallback;
  const w = Number(m[1]);
  const h = Number(m[2]);
  if (!Number.isSafeInteger(w) || !Number.isSafeInteger(h) || w < 640 || h < 480 || w > 100000 || h > 100000) {
    return fallback;
  }
  return `${w}x${h}`;
}

const DEFAULT_GAME_SETTINGS = {
  // Audio
  master: 100,
  mute: false,
  soundVolume: 100,
  musicVolume: 65,
  weatherVolume: 100,
  cantGoVolume: 50,
  // Video
  displayMode: 'borderless',
  monitor: 0,
  resolution: '',
  fullscreen: true,
  aspect: '16:9',
  graphicsQuality: 'high',
  shadows: true,
  // Interface
  showFps: false,
  showPing: false,
  scrollSpeed: 50,
  cursorSize: 50,
  zoomEnabled: true,
  antHealth: 'hurt',
  antHealthStyle: 'bar',
  healthChanges: true,
  chatFilter: 'all',
  // Game
  chat: true,
};

function sanitizePrintable(value, maxLen) {
  const str = String(value == null ? '' : value);
  let out = '';
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code >= 0x20 && code <= 0x7e) {
      out += str[i];
      if (maxLen && out.length >= maxLen) break;
    }
  }
  return out;
}

function clampInt(val, def, min, max) {
  const n = typeof val === 'number' ? Math.round(val) : parseInt(String(val), 10);
  if (!Number.isFinite(n)) return def;
  return Math.max(min, Math.min(max, n));
}

function sanitizeIniKey(key) {
  const str = String(key == null ? '' : key);
  let out = '';
  for (let i = 0; i < str.length; i += 1) {
    const code = str.charCodeAt(i);
    if (code >= 0x20 && code <= 0x7e && str[i] !== '=') {
      out += str[i];
      if (out.length >= 128) break;
    }
  }
  return out.trim();
}

function parseIniText(text) {
  const map = new Map();
  if (typeof text !== 'string' || !text) return map;
  const lines = text.split('\n');
  for (const rawLine of lines) {
    const line = rawLine.endsWith('\r') ? rawLine.slice(0, -1) : rawLine;
    const eq = line.indexOf('=');
    if (eq <= 0) continue;
    const key = sanitizeIniKey(line.slice(0, eq));
    if (!key) continue;
    map.set(key, line.slice(eq + 1));
  }
  return map;
}

function serializeIniMap(map) {
  const keys = Array.from(map.keys()).sort();
  let out = '';
  for (const rawKey of keys) {
    const key = sanitizeIniKey(rawKey);
    if (!key) continue;
    out += `${key}=${sanitizePrintable(map.get(rawKey))}\n`;
  }
  return out;
}

function getIniInt(map, key, def, min, maxExclusive) {
  if (!map.has(key)) return def;
  const raw = map.get(key);
  if (!/^\d{1,10}$/.test(raw)) return def;
  const v = Number(raw);
  if (!Number.isSafeInteger(v) || v < min || v >= maxExclusive) return def;
  return v;
}

function mapToGameSettings(map) {
  const antHealthRaw = map.get('ant_health');
  let antHealth = DEFAULT_GAME_SETTINGS.antHealth;
  if (VALID_ANT_HEALTH.has(antHealthRaw)) {
    antHealth = antHealthRaw;
  } else if (!map.has('ant_health') && map.get('hp_numbers') === 'off') {
    antHealth = 'off';
  }

  const styleRaw = map.get('ant_health_style');
  const antHealthStyle = VALID_HEALTH_STYLE.has(styleRaw) ? styleRaw : DEFAULT_GAME_SETTINGS.antHealthStyle;

  const aspectRaw = map.get('aspect');
  const aspect = VALID_ASPECTS.has(aspectRaw) ? aspectRaw : DEFAULT_GAME_SETTINGS.aspect;

  const graphicsQuality = normalizeGraphicsQuality(
    map.get('graphics_quality'),
    DEFAULT_GAME_SETTINGS.graphicsQuality
  );
  const shadowsRaw = map.has('shadows') ? String(map.get('shadows') || '').trim().toLowerCase() : '';
  const shadows = map.has('shadows')
    ? shadowsRaw !== 'off' && shadowsRaw !== '0' && shadowsRaw !== 'false'
    : DEFAULT_GAME_SETTINGS.shadows;
  const zoomEnabledRaw = map.has('zoom_enabled') ? String(map.get('zoom_enabled') || '').trim().toLowerCase() : '';
  const zoomEnabled = map.has('zoom_enabled')
    ? zoomEnabledRaw !== 'off' && zoomEnabledRaw !== '0' && zoomEnabledRaw !== 'false'
    : DEFAULT_GAME_SETTINGS.zoomEnabled;

  const soundVolume = getIniInt(map, 'Sound Volume', DEFAULT_GAME_SETTINGS.soundVolume, 0, 101);
  const musicVolume = getIniInt(map, 'Music Volume', DEFAULT_GAME_SETTINGS.musicVolume, 0, 101);
  const weatherVolume = getIniInt(map, 'weather_volume', DEFAULT_GAME_SETTINGS.weatherVolume, 0, 101);
  const cantGoVolume = getIniInt(map, 'cant_go_volume', DEFAULT_GAME_SETTINGS.cantGoVolume, 0, 101);

  const legacyFullscreen = map.has('fullscreen') ? map.get('fullscreen') !== 'off' : DEFAULT_GAME_SETTINGS.fullscreen;
  let displayMode = legacyFullscreen ? 'borderless' : 'windowed';
  if (map.has('display_mode')) {
    displayMode = normalizeDisplayMode(map.get('display_mode'), displayMode);
  }
  const fullscreen = displayMode !== 'windowed';
  const monitor = getIniInt(map, 'monitor', DEFAULT_GAME_SETTINGS.monitor, 0, 16);
  const resolution = normalizeResolution(map.get('resolution'), DEFAULT_GAME_SETTINGS.resolution);
  const chatFilter = normalizeChatFilter(map.get('chat_filter'), DEFAULT_GAME_SETTINGS.chatFilter);

  return {
    master: getIniInt(map, 'master', DEFAULT_GAME_SETTINGS.master, 0, 101),
    mute: map.get('mute') === 'on',
    soundVolume,
    musicVolume,
    weatherVolume,
    cantGoVolume,
    displayMode,
    monitor,
    resolution,
    fullscreen,
    aspect,
    graphicsQuality,
    shadows,
    showFps: map.get('show_fps') === 'on',
    showPing: map.get('show_ping') === 'on',
    scrollSpeed: getIniInt(map, 'Scroll Speed', DEFAULT_GAME_SETTINGS.scrollSpeed, 0, 100),
    cursorSize: getIniInt(map, 'cursor_size', DEFAULT_GAME_SETTINGS.cursorSize, 0, 100),
    zoomEnabled,
    antHealth,
    antHealthStyle,
    healthChanges: map.has('health_changes') ? map.get('health_changes') !== 'off' : DEFAULT_GAME_SETTINGS.healthChanges,
    chatFilter,
    chat: map.has('Participate In Chat') ? map.get('Participate In Chat') !== '0' : DEFAULT_GAME_SETTINGS.chat,
  };
}

function applyGameSettingsToMap(map, patch) {
  if (!patch || typeof patch !== 'object') return;
  if (patch.master !== undefined) map.set('master', String(clampInt(patch.master, 100, 0, 100)));
  if (patch.mute !== undefined) map.set('mute', patch.mute ? 'on' : 'off');
  if (patch.soundVolume !== undefined) {
    map.set('Sound Volume', String(clampInt(patch.soundVolume, 100, 0, 100)));
  }
  if (patch.musicVolume !== undefined) {
    map.set('Music Volume', String(clampInt(patch.musicVolume, 65, 0, 100)));
  }
  if (patch.weatherVolume !== undefined) {
    map.set('weather_volume', String(clampInt(patch.weatherVolume, 100, 0, 100)));
  }
  if (patch.cantGoVolume !== undefined) {
    map.set('cant_go_volume', String(clampInt(patch.cantGoVolume, 50, 0, 100)));
  }
  if (patch.displayMode !== undefined) {
    const dm = normalizeDisplayMode(patch.displayMode, '');
    if (VALID_DISPLAY_MODES.has(dm)) {
      map.set('display_mode', dm);
      map.set('fullscreen', dm === 'windowed' ? 'off' : 'on');
    }
  } else if (patch.fullscreen !== undefined) {
    map.set('fullscreen', patch.fullscreen ? 'on' : 'off');
    if (map.has('display_mode')) {
      const cur = normalizeDisplayMode(map.get('display_mode'), 'borderless');
      map.set('display_mode', patch.fullscreen ? (cur === 'windowed' ? 'borderless' : cur) : 'windowed');
    }
  }
  if (patch.monitor !== undefined) {
    map.set('monitor', String(clampInt(patch.monitor, 0, 0, 15)));
  }
  if (patch.resolution !== undefined) {
    if (patch.resolution === '') {
      map.delete('resolution');
    } else {
      const res = normalizeResolution(patch.resolution, '');
      if (res) map.set('resolution', res);
    }
  }
  if (patch.aspect !== undefined && VALID_ASPECTS.has(patch.aspect)) map.set('aspect', patch.aspect);
  if (patch.graphicsQuality !== undefined) {
    const q = normalizeGraphicsQuality(patch.graphicsQuality, '');
    if (VALID_GRAPHICS_QUALITY.has(q)) map.set('graphics_quality', q);
  }
  if (patch.shadows !== undefined) map.set('shadows', patch.shadows ? 'on' : 'off');
  if (patch.showFps !== undefined) map.set('show_fps', patch.showFps ? 'on' : 'off');
  if (patch.showPing !== undefined) map.set('show_ping', patch.showPing ? 'on' : 'off');
  if (patch.scrollSpeed !== undefined) map.set('Scroll Speed', String(clampInt(patch.scrollSpeed, 50, 0, 99)));
  if (patch.cursorSize !== undefined) map.set('cursor_size', String(clampInt(patch.cursorSize, 50, 0, 99)));
  if (patch.zoomEnabled !== undefined) map.set('zoom_enabled', patch.zoomEnabled ? 'on' : 'off');
  if (patch.antHealth !== undefined && VALID_ANT_HEALTH.has(patch.antHealth)) map.set('ant_health', patch.antHealth);
  if (patch.antHealthStyle !== undefined && VALID_HEALTH_STYLE.has(patch.antHealthStyle)) {
    map.set('ant_health_style', patch.antHealthStyle);
  }
  if (patch.healthChanges !== undefined) map.set('health_changes', patch.healthChanges ? 'on' : 'off');
  if (patch.chatFilter !== undefined) {
    const cf = normalizeChatFilter(patch.chatFilter, '');
    if (VALID_CHAT_FILTERS.has(cf)) map.set('chat_filter', cf);
  }
  if (patch.chat !== undefined) map.set('Participate In Chat', patch.chat ? '1' : '0');
  if (typeof patch.name === 'string' && patch.name.trim()) {
    map.set('name', sanitizePrintable(patch.name.trim(), 32));
  }
}

function loadGameSettingsIni(iniPath) {
  let raw = '';
  try {
    if (iniPath && fs.existsSync(iniPath)) {
      raw = fs.readFileSync(iniPath, 'utf8');
    }
  } catch (_err) {
    raw = '';
  }
  return mapToGameSettings(parseIniText(raw));
}

function saveGameSettingsIni(iniPath, patch) {
  if (!iniPath) return { ...DEFAULT_GAME_SETTINGS, ...(patch || {}) };
  let raw = '';
  try {
    if (fs.existsSync(iniPath)) {
      raw = fs.readFileSync(iniPath, 'utf8');
    }
  } catch (_err) {
    raw = '';
  }
  const map = parseIniText(raw);
  applyGameSettingsToMap(map, patch);

  fs.mkdirSync(path.dirname(iniPath), { recursive: true });
  const suffix = crypto.randomBytes(4).toString('hex');
  const tmpPath = `${iniPath}.${suffix}.tmp`;
  try {
    fs.writeFileSync(tmpPath, serializeIniMap(map), 'utf8');
    fs.renameSync(tmpPath, iniPath);
  } catch (err) {
    try {
      if (fs.existsSync(tmpPath)) fs.unlinkSync(tmpPath);
    } catch (_cleanupErr) {}
    throw err;
  }

  return mapToGameSettings(map);
}

module.exports = {
  DEFAULT_GAME_SETTINGS,
  normalizeGraphicsQuality,
  normalizeDisplayMode,
  normalizeChatFilter,
  normalizeResolution,
  parseIniText,
  serializeIniMap,
  mapToGameSettings,
  applyGameSettingsToMap,
  loadGameSettingsIni,
  saveGameSettingsIni,
};
