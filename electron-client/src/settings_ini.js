'use strict';

const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const VALID_ASPECTS = new Set(['16:9', '16:10', '3:2', '4:3', '20:9', '21:9', '32:9']);
const VALID_ANT_HEALTH = new Set(['hurt', 'all', 'off']);
const VALID_HEALTH_STYLE = new Set(['bar', 'number']);
const VALID_GRAPHICS_QUALITY = new Set(['low', 'medium', 'high']);

function normalizeGraphicsQuality(raw, fallback) {
  const val = String(raw == null ? '' : raw).trim().toLowerCase();
  if (val === '0' || val === 'low') return 'low';
  if (val === '1' || val === 'medium') return 'medium';
  if (val === '2' || val === 'high') return 'high';
  return fallback;
}

const DEFAULT_GAME_SETTINGS = {
  // Audio
  master: 100,
  mute: false,
  soundVolume: 100,
  musicVolume: 65,
  // Video
  fullscreen: true,
  aspect: '16:9',
  graphicsQuality: 'high',
  shadows: true,
  showFps: false,
  showPing: false,
  // Gameplay & Controls
  scrollSpeed: 50,
  cursorSize: 50,
  zoomEnabled: true,
  antHealth: 'hurt',
  antHealthStyle: 'bar',
  healthChanges: true,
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

  const soundRaw = map.get('Sound Volume');
  const soundVolume = soundRaw === '100' ? 100 : getIniInt(map, 'Sound Volume', DEFAULT_GAME_SETTINGS.soundVolume, 0, 100);
  const musicRaw = map.get('Music Volume');
  const musicVolume = musicRaw === '100' ? 100 : getIniInt(map, 'Music Volume', DEFAULT_GAME_SETTINGS.musicVolume, 0, 100);

  return {
    master: getIniInt(map, 'master', DEFAULT_GAME_SETTINGS.master, 0, 101),
    mute: map.get('mute') === 'on',
    soundVolume,
    musicVolume,
    fullscreen: map.has('fullscreen') ? map.get('fullscreen') !== 'off' : DEFAULT_GAME_SETTINGS.fullscreen,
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
    chat: map.has('Participate In Chat') ? map.get('Participate In Chat') !== '0' : DEFAULT_GAME_SETTINGS.chat,
  };
}

function applyGameSettingsToMap(map, patch) {
  if (!patch || typeof patch !== 'object') return;
  if (patch.master !== undefined) map.set('master', String(clampInt(patch.master, 100, 0, 100)));
  if (patch.mute !== undefined) map.set('mute', patch.mute ? 'on' : 'off');
  if (patch.soundVolume !== undefined) {
    const v = clampInt(patch.soundVolume, 100, 0, 100);
    map.set('Sound Volume', String(v >= 100 ? 99 : v));
  }
  if (patch.musicVolume !== undefined) {
    const v = clampInt(patch.musicVolume, 65, 0, 100);
    map.set('Music Volume', String(v >= 100 ? 99 : v));
  }
  if (patch.fullscreen !== undefined) map.set('fullscreen', patch.fullscreen ? 'on' : 'off');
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
  parseIniText,
  serializeIniMap,
  mapToGameSettings,
  applyGameSettingsToMap,
  loadGameSettingsIni,
  saveGameSettingsIni,
};
