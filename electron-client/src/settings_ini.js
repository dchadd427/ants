(function (root, factory) {
  'use strict';
  const api = factory();
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else if (root) {
    root.AntsSettingsIni = api;
  }
})(typeof self !== 'undefined' ? self : typeof globalThis !== 'undefined' ? globalThis : this, function () {
  'use strict';

  const isNode = typeof process === 'object' && process !== null && Boolean(process.versions && process.versions.node) && typeof require === 'function';
  const fs = isNode ? require('fs') : null;
  const path = isNode ? require('path') : null;
  const crypto = isNode ? require('crypto') : null;

  const VALID_ASPECTS = new Set(['auto', '16:9', '16:10', '3:2', '4:3', '20:9', '21:9', '32:9']);
  const VALID_ANT_HEALTH = new Set(['hurt', 'all', 'off']);
  const VALID_HEALTH_STYLE = new Set(['bar', 'number']);
  const VALID_GRAPHICS_QUALITY = new Set(['low', 'medium', 'high', 'ultra']);
  const VALID_FPS_LIMITS = new Set(['unlimited', '30', '60', '120', '144']);
  const VALID_DISPLAY_MODES = new Set(['windowed', 'borderless', 'fullscreen']);
  const VALID_CHAT_FILTERS = new Set(['all', 'team']);
  const VALID_GAMEPAD_GLYPHS = new Set(['auto', 'xbox', 'playstation', 'nintendo']);

  // Canonical 13-action hotkey contract shared across C++ engine, Electron, and Web.
  const HOTKEY_ACTIONS = Object.freeze([
    Object.freeze({ id: 0, action: 'select_all', iniKey: 'hotkey_select_all', label: 'Select all ants', group: 'units', defaultChord: 'Ctrl+A', playOnly: true }),
    Object.freeze({ id: 1, action: 'home_hill', iniKey: 'hotkey_home_hill', label: 'Home anthill', group: 'units', defaultChord: 'Ctrl+H', playOnly: true }),
    Object.freeze({ id: 2, action: 'next_ant', iniKey: 'hotkey_next_ant', label: 'Next ant', group: 'units', defaultChord: 'Ctrl+N', playOnly: true }),
    Object.freeze({ id: 3, action: 'prev_ant', iniKey: 'hotkey_prev_ant', label: 'Previous ant', group: 'units', defaultChord: 'Ctrl+P', playOnly: true }),
    Object.freeze({ id: 4, action: 'stop', iniKey: 'hotkey_stop', label: 'Stop ants', group: 'units', defaultChord: 'Ctrl+S', playOnly: true }),
    Object.freeze({ id: 5, action: 'health_marks', iniKey: 'hotkey_health_marks', label: 'Health marks', group: 'hud', defaultChord: 'Ctrl+L', playOnly: false }),
    Object.freeze({ id: 6, action: 'quick_ping', iniKey: 'hotkey_quick_ping', label: 'Quick tactical ping', group: 'hud', defaultChord: 'G', playOnly: true }),
    Object.freeze({ id: 7, action: 'open_settings', iniKey: 'hotkey_open_settings', label: 'Open settings', group: 'system', defaultChord: 'Ctrl+O', playOnly: false }),
    Object.freeze({ id: 8, action: 'quit_dialog', iniKey: 'hotkey_quit_dialog', label: 'Quit / Leave dialog', group: 'system', defaultChord: 'Ctrl+Q', playOnly: false }),
    Object.freeze({ id: 9, action: 'vote_wait', iniKey: 'hotkey_vote_wait', label: 'Vote: Wait for player', group: 'system', defaultChord: 'F2', playOnly: true }),
    Object.freeze({ id: 10, action: 'vote_continue', iniKey: 'hotkey_vote_continue', label: 'Vote: Continue match', group: 'system', defaultChord: 'F3', playOnly: true }),
    Object.freeze({ id: 11, action: 'jump_alert', iniKey: 'hotkey_jump_alert', label: 'Jump to attack alert', group: 'hud', defaultChord: 'Space', playOnly: true }),
    Object.freeze({ id: 12, action: 'screenshot', iniKey: 'hotkey_screenshot', label: 'Take screenshot', group: 'hud', defaultChord: 'F12', playOnly: false }),
  ]);

  const DEFAULT_HOTKEYS = Object.freeze(
    HOTKEY_ACTIONS.reduce((acc, item) => {
      acc[item.action] = item.defaultChord;
      return acc;
    }, {})
  );

  // All engine settings.ini keys erased during Master Reset All Settings (preserving name & server).
  const ENGINE_RESET_KEYS = Object.freeze([
    // Audio (6)
    'master', 'Music Volume', 'Sound Volume', 'weather_volume', 'cant_go_volume', 'mute',
    // Video (9)
    'display_mode', 'fullscreen', 'monitor', 'resolution', 'web_resolution', 'graphics_quality', 'shadows', 'video_custom',
    'visual_style', 'terrain_detail', 'lighting', 'particles', 'ant_sheen', 'resolution_scale', 'fps_limit', 'aspect',
    // Interface (17)
    'ant_health', 'hp_numbers', 'ant_health_style', 'health_changes', 'show_fps', 'show_ping',
    'Scroll Speed', 'zoom_enabled', 'zoom', 'cursor_size', 'chat_filter', 'hide_tutorial_banner',
    'input_device', 'gamepad_deadzone', 'gamepad_sensitivity', 'gamepad_glyphs', 'auto_play_potg', 'attack_alerts',
    // Game (6)
    'Participate In Chat', 'Show Quick Help at Startup',
    'Quick Chat F9', 'Quick Chat F10', 'Quick Chat F11', 'Quick Chat F12',
    // Hotkeys (13)
    ...HOTKEY_ACTIONS.map((item) => item.iniKey),
  ]);

  const ALLOWED_BASE_KEYS = new Map([
    ['space', 'Space'],
    [' ', 'Space'],
    ['spacebar', 'Space'],
    ['tab', 'Tab'],
    ['backquote', 'Backquote'],
    ['`', 'Backquote'],
    ['~', 'Backquote'],
    ['minus', 'Minus'],
    ['-', 'Minus'],
    ['_', 'Minus'],
    ['equal', 'Equal'],
    ['=', 'Equal'],
    ['bracketleft', 'BracketLeft'],
    ['[', 'BracketLeft'],
    ['{', 'BracketLeft'],
    ['bracketright', 'BracketRight'],
    [']', 'BracketRight'],
    ['}', 'BracketRight'],
    ['backslash', 'Backslash'],
    ['\\', 'Backslash'],
    ['|', 'Backslash'],
    ['semicolon', 'Semicolon'],
    [';', 'Semicolon'],
    [':', 'Semicolon'],
    ['quote', 'Quote'],
    ["'", 'Quote'],
    ['"', 'Quote'],
    ['comma', 'Comma'],
    [',', 'Comma'],
    ['<', 'Comma'],
    ['period', 'Period'],
    ['.', 'Period'],
    ['>', 'Period'],
    ['slash', 'Slash'],
    ['/', 'Slash'],
    ['?', 'Slash'],
    ['insert', 'Insert'],
    ['ins', 'Insert'],
    ['delete', 'Delete'],
    ['del', 'Delete'],
    ['home', 'Home'],
    ['end', 'End'],
    ['pageup', 'PageUp'],
    ['pgup', 'PageUp'],
    ['pagedown', 'PageDown'],
    ['pgdn', 'PageDown'],
    ['up', 'Up'],
    ['arrowup', 'Up'],
    ['down', 'Down'],
    ['arrowdown', 'Down'],
    ['left', 'Left'],
    ['arrowleft', 'Left'],
    ['right', 'Right'],
    ['arrowright', 'Right'],
    ['mouse3', 'Mouse3'],
    ['middleclick', 'Mouse3'],
    ['mousemiddle', 'Mouse3'],
    ['m3', 'Mouse3'],
    ['mouse4', 'Mouse4'],
    ['mouseback', 'Mouse4'],
    ['mousex1', 'Mouse4'],
    ['m4', 'Mouse4'],
    ['mouse5', 'Mouse5'],
    ['mouseforward', 'Mouse5'],
    ['mousex2', 'Mouse5'],
    ['m5', 'Mouse5'],
  ]);

  const RESERVED_BASE_KEYS = new Set([
    'escape', 'esc', 'enter', 'return', 'numpadenter', 'backspace',
    'printscreen', 'prtsc', 'sysreq', 'capslock', 'numlock', 'scrolllock',
    'contextmenu', 'pause',
  ]);

  const BARE_MODIFIER_KEYS = new Set([
    'control', 'ctrl', 'controlleft', 'controlright',
    'shift', 'shiftleft', 'shiftright',
    'alt', 'altleft', 'altright', 'altgraph', 'option',
    'meta', 'metaleft', 'metaright', 'os', 'osleft', 'osright', 'cmd', 'command', 'super',
  ]);

  function normalizeBaseKeyToken(rawToken) {
    if (typeof rawToken !== 'string') return '';
    const trimmed = rawToken === ' ' ? ' ' : rawToken.trim();
    if (!trimmed) return '';
    const lower = trimmed.toLowerCase();
    if (BARE_MODIFIER_KEYS.has(lower) || RESERVED_BASE_KEYS.has(lower)) return '';
    if (/^[a-z]$/i.test(trimmed)) return trimmed.toUpperCase();
    if (/^key([a-z])$/i.test(trimmed)) return trimmed.slice(3).toUpperCase();
    if (/^[0-9]$/.test(trimmed)) return trimmed;
    if (/^digit([0-9])$/i.test(trimmed)) return trimmed.slice(5);
    if (/^f([1-9]|1[0-2])$/i.test(trimmed)) return trimmed.toUpperCase();
    return ALLOWED_BASE_KEYS.get(lower) || '';
  }

  function isReservedChord(ctrl, alt, shift, baseKey) {
    if (!baseKey) return true;
    if (alt && baseKey === 'F4') return true;
    if (ctrl && alt && !shift && baseKey === 'Delete') return true;
    return false;
  }

  function normalizeHotkeyChord(raw, fallback) {
    const fb = typeof fallback === 'string' ? fallback : '';
    if (typeof raw !== 'string') return fb;
    const text = raw === ' ' ? ' ' : raw.trim();
    if (!text) return fb;
    const parts = text === ' ' ? [' '] : text.split('+');
    let ctrl = false;
    let alt = false;
    let shift = false;
    let baseKey = '';

    for (let i = 0; i < parts.length; i += 1) {
      const part = parts[i] === ' ' ? ' ' : parts[i].trim();
      if (!part) return fb;
      const lower = part.toLowerCase();
      if (lower === 'ctrl' || lower === 'control' || lower === 'cmd' || lower === 'command' || lower === 'meta' || lower === 'super') {
        ctrl = true;
      } else if (lower === 'alt' || lower === 'option') {
        alt = true;
      } else if (lower === 'shift') {
        shift = true;
      } else {
        if (baseKey) return fb;
        baseKey = normalizeBaseKeyToken(part);
        if (!baseKey) return fb;
      }
    }

    if (!baseKey || isReservedChord(ctrl, alt, shift, baseKey)) return fb;
    const out = [];
    if (ctrl) out.push('Ctrl');
    if (alt) out.push('Alt');
    if (shift) out.push('Shift');
    out.push(baseKey);
    return out.join('+');
  }

  function eventToHotkeyChord(ev) {
    if (!ev || typeof ev !== 'object') return { ok: false, chord: '', reason: 'unsupported' };
    const rawKey = typeof ev.key === 'string' ? ev.key : '';
    const rawCode = typeof ev.code === 'string' ? ev.code : '';
    const keyLower = rawKey.trim().toLowerCase();
    const codeLower = rawCode.trim().toLowerCase();

    if (keyLower === 'escape' || keyLower === 'esc' || codeLower === 'escape') {
      return { ok: false, chord: '', reason: 'cancel' };
    }
    if (BARE_MODIFIER_KEYS.has(keyLower) || BARE_MODIFIER_KEYS.has(codeLower)) {
      return { ok: false, chord: '', reason: 'modifier' };
    }
    if (RESERVED_BASE_KEYS.has(keyLower) || RESERVED_BASE_KEYS.has(codeLower)) {
      return { ok: false, chord: '', reason: 'reserved' };
    }

    const ctrl = Boolean(ev.ctrlKey || ev.metaKey);
    const alt = Boolean(ev.altKey);
    const shift = Boolean(ev.shiftKey);

    // Prefer physical e.code for letters/digits/punctuation so Shift/Alt dead-keys capture cleanly.
    let baseKey = normalizeBaseKeyToken(rawCode);
    if (!baseKey) baseKey = normalizeBaseKeyToken(rawKey);
    if (!baseKey) {
      return { ok: false, chord: '', reason: 'unsupported' };
    }
    if (isReservedChord(ctrl, alt, shift, baseKey)) {
      return { ok: false, chord: '', reason: 'reserved' };
    }

    const parts = [];
    if (ctrl) parts.push('Ctrl');
    if (alt) parts.push('Alt');
    if (shift) parts.push('Shift');
    parts.push(baseKey);
    return { ok: true, chord: parts.join('+'), reason: '' };
  }

  function mouseEventToHotkeyChord(ev) {
    if (!ev || typeof ev !== 'object') return { ok: false, chord: '', reason: 'unsupported' };
    const btn = Number(ev.button);
    let baseKey = '';
    if (btn === 1) baseKey = 'Mouse3';
    else if (btn === 3) baseKey = 'Mouse4';
    else if (btn === 4) baseKey = 'Mouse5';
    else return { ok: false, chord: '', reason: 'reserved' };
    const parts = [];
    if (ev.ctrlKey || ev.metaKey) parts.push('Ctrl');
    if (ev.altKey) parts.push('Alt');
    if (ev.shiftKey) parts.push('Shift');
    parts.push(baseKey);
    return { ok: true, chord: parts.join('+'), reason: '' };
  }

  function cloneDefaultHotkeys() {
    return { ...DEFAULT_HOTKEYS };
  }

  function normalizeHotkeysMap(raw) {
    const result = cloneDefaultHotkeys();
    if (!raw || typeof raw !== 'object') return result;
    const assigned = new Map();
    for (const item of HOTKEY_ACTIONS) {
      const candidate = raw[item.action] !== undefined ? raw[item.action] : raw[item.iniKey];
      const norm = normalizeHotkeyChord(candidate, item.defaultChord);
      result[item.action] = norm;
      assigned.set(item.action, norm);
    }
    // Resolve accidental duplicate chords in persisted files by reverting later duplicates to free defaults or unique slots.
    const seen = new Set();
    for (const item of HOTKEY_ACTIONS) {
      const chord = assigned.get(item.action);
      if (!seen.has(chord)) {
        seen.add(chord);
        continue;
      }
      if (!seen.has(item.defaultChord)) {
        result[item.action] = item.defaultChord;
        seen.add(item.defaultChord);
      }
    }
    return result;
  }

  function bindHotkeyWithSwap(currentHotkeys, actionKey, nextChord) {
    const normalized = normalizeHotkeyChord(nextChord, '');
    if (!normalized) return { ok: false, status: 'invalid', hotkeys: normalizeHotkeysMap(currentHotkeys), swappedWith: null };
    const next = normalizeHotkeysMap(currentHotkeys);
    if (!Object.prototype.hasOwnProperty.call(next, actionKey)) {
      return { ok: false, status: 'invalid', hotkeys: next, swappedWith: null };
    }
    const prevChord = next[actionKey];
    let swappedWith = null;
    for (const item of HOTKEY_ACTIONS) {
      if (item.action !== actionKey && next[item.action] === normalized) {
        next[item.action] = prevChord;
        swappedWith = item;
        break;
      }
    }
    next[actionKey] = normalized;
    return {
      ok: true,
      status: swappedWith ? 'swapped' : 'bound',
      chord: normalized,
      hotkeys: next,
      swappedWith,
    };
  }

  function normalizeGraphicsQuality(raw, fallback) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase();
    if (val === '0' || val === 'low') return 'low';
    if (val === '1' || val === 'medium') return 'medium';
    if (val === '2' || val === 'high') return 'high';
    if (val === '3' || val === 'ultra') return 'ultra';
    return fallback;
  }

  function normalizeFpsLimit(raw, fallback) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase().replace(/\s*fps$/, '');
    if (val === 'unlimited' || val === 'off' || val === 'none' || val === '0') return 'unlimited';
    if (val === '30' || val === '60' || val === '120' || val === '144') return val;
    return fallback;
  }

  function normalizeWebResolution(raw, fallback) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase().replace(',', 'x');
    if (val === 'auto') return 'auto';
    const res = normalizeResolution(val, '');
    return res || fallback;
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

  function normalizeGamepadGlyphs(raw, fallback) {
    const val = String(raw == null ? '' : raw).trim().toLowerCase();
    if (val === '0' || val === 'auto') return 'auto';
    if (val === '1' || val === 'xbox') return 'xbox';
    if (val === '2' || val === 'playstation' || val === 'ps' || val === 'ps4' || val === 'ps5') return 'playstation';
    if (val === '3' || val === 'nintendo' || val === 'switch') return 'nintendo';
    return fallback;
  }

  function normalizeInputDevice(raw, fallback) {
    const fb = fallback !== undefined ? fallback : 'kbm';
    if (typeof raw !== 'string') return fb;
    const trimmed = raw.trim();
    if (!trimmed) return fb;
    const lower = trimmed.toLowerCase();
    if (lower === 'kbm' || lower === 'keyboard' || lower === 'keyboard_mouse' ||
        lower === 'none' || lower === 'off' || lower === '0') {
      return 'kbm';
    }
    if (lower === 'auto' || lower === 'controller' || lower === 'gamepad' || lower === '1') {
      return 'auto';
    }
    if (lower.startsWith('device:')) {
      const name = trimmed.slice(7).trim();
      if (name && name.length <= 128 && /^[\x20-\x7e]+$/.test(name)) {
        return `device:${name}`;
      }
    }
    return fb;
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

  function videoPreset(quality) {
    const tier = quality === 'low' ? 0 : quality === 'medium' ? 1 : 2;
    return {
      visual_style: tier, shadows: tier, terrain_detail: tier, lighting: tier,
      particles: tier, ant_sheen: tier ? 1 : 0, resolution_scale: tier,
    };
  }

  const DEFAULT_GAME_SETTINGS = {
    // Audio
    master: 100,
    mute: false,
    soundVolume: 100,
    musicVolume: 65,
    weatherVolume: 50,
    cantGoVolume: 50,
    // Video
    displayMode: 'borderless',
    monitor: 0,
    resolution: '',
    webResolution: '1920x1080',
    fullscreen: true,
    aspect: 'auto',
    graphicsQuality: 'high',
    video: videoPreset('high'),
    customVideo: false,
    shadows: true,
    fpsLimit: 'unlimited',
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
    hideTutorialBanner: false,
    inputDevice: 'kbm',
    gamepadDeadzone: 15,
    gamepadSensitivity: 50,
    gamepadGlyphs: 'auto',
    autoPlayPotg: true,
    attackAlerts: true,
    // Game
    chat: true,
    // Hotkeys
    hotkeys: cloneDefaultHotkeys(),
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

    const aspectRaw = typeof map.get('aspect') === 'string' ? map.get('aspect').trim().toLowerCase() : '';
    const aspect = VALID_ASPECTS.has(aspectRaw) ? aspectRaw : DEFAULT_GAME_SETTINGS.aspect;

    const graphicsQuality = normalizeGraphicsQuality(
      map.get('graphics_quality'),
      DEFAULT_GAME_SETTINGS.graphicsQuality
    );
    const shadowsRaw = map.has('shadows') ? String(map.get('shadows') || '').trim().toLowerCase() : '';
    const shadows = map.has('shadows')
      ? shadowsRaw !== 'off' && shadowsRaw !== '0' && shadowsRaw !== 'false'
      : DEFAULT_GAME_SETTINGS.shadows;
    const video = videoPreset(graphicsQuality);
    const defaultShadows = video.shadows;
    if (map.has('shadows')) {
      video.shadows = !shadows ? 0 : shadowsRaw === 'low' ? 1 : shadowsRaw === 'high' ? 2 : Math.max(1, defaultShadows);
    }
    for (const key of Object.keys(video)) {
      const value = map.get(key);
      if (key !== 'shadows' && /^[012]$/.test(value) && (key !== 'ant_sheen' || value !== '2')) {
        video[key] = Number(value);
      }
    }
    const fpsLimit = normalizeFpsLimit(map.get('fps_limit'), DEFAULT_GAME_SETTINGS.fpsLimit);
    const zoomEnabledRaw = map.has('zoom_enabled') ? String(map.get('zoom_enabled') || '').trim().toLowerCase() : '';
    const zoomEnabled = map.has('zoom_enabled')
      ? zoomEnabledRaw !== 'off' && zoomEnabledRaw !== '0' && zoomEnabledRaw !== 'false'
      : DEFAULT_GAME_SETTINGS.zoomEnabled;
    const hideTutorialRaw = map.has('hide_tutorial_banner')
      ? String(map.get('hide_tutorial_banner') || '').trim().toLowerCase()
      : '';
    const hideTutorialBanner = map.has('hide_tutorial_banner')
      ? hideTutorialRaw === 'on' || hideTutorialRaw === '1' || hideTutorialRaw === 'true'
      : DEFAULT_GAME_SETTINGS.hideTutorialBanner;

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
    const webResolution = normalizeWebResolution(map.get('web_resolution'), DEFAULT_GAME_SETTINGS.webResolution);
    const chatFilter = normalizeChatFilter(map.get('chat_filter'), DEFAULT_GAME_SETTINGS.chatFilter);
    const inputDevice = normalizeInputDevice(map.get('input_device'), DEFAULT_GAME_SETTINGS.inputDevice);
    const gamepadDeadzone = getIniInt(map, 'gamepad_deadzone', DEFAULT_GAME_SETTINGS.gamepadDeadzone, 5, 46);
    const gamepadSensitivity = getIniInt(map, 'gamepad_sensitivity', DEFAULT_GAME_SETTINGS.gamepadSensitivity, 10, 101);
    const gamepadGlyphs = normalizeGamepadGlyphs(map.get('gamepad_glyphs'), DEFAULT_GAME_SETTINGS.gamepadGlyphs);

    const rawHotkeys = {};
    for (const item of HOTKEY_ACTIONS) {
      if (map.has(item.iniKey)) {
        rawHotkeys[item.action] = map.get(item.iniKey);
      }
    }
    const hotkeys = normalizeHotkeysMap(rawHotkeys);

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
      webResolution,
      fullscreen,
      aspect,
      graphicsQuality,
      video,
      customVideo: map.get('video_custom') === '1' || video.shadows !== defaultShadows,
      shadows: video.shadows !== 0,
      fpsLimit,
      showFps: map.get('show_fps') === 'on',
      showPing: map.get('show_ping') === 'on',
      scrollSpeed: getIniInt(map, 'Scroll Speed', DEFAULT_GAME_SETTINGS.scrollSpeed, 0, 100),
      cursorSize: getIniInt(map, 'cursor_size', DEFAULT_GAME_SETTINGS.cursorSize, 0, 100),
      zoomEnabled,
      antHealth,
      antHealthStyle,
      healthChanges: map.has('health_changes') ? map.get('health_changes') !== 'off' : DEFAULT_GAME_SETTINGS.healthChanges,
      chatFilter,
      hideTutorialBanner,
      inputDevice,
      gamepadDeadzone,
      gamepadSensitivity,
      gamepadGlyphs,
      autoPlayPotg: map.has('auto_play_potg')
        ? !['off', '0', 'false'].includes(String(map.get('auto_play_potg') || '').trim().toLowerCase())
        : DEFAULT_GAME_SETTINGS.autoPlayPotg,
      attackAlerts: map.has('attack_alerts')
        ? !['off', '0', 'false'].includes(String(map.get('attack_alerts') || '').trim().toLowerCase())
        : DEFAULT_GAME_SETTINGS.attackAlerts,
      chat: map.has('Participate In Chat') ? map.get('Participate In Chat') !== '0' : DEFAULT_GAME_SETTINGS.chat,
      hotkeys,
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
      map.set('weather_volume', String(clampInt(patch.weatherVolume, 50, 0, 100)));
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
    if (patch.webResolution !== undefined) {
      const wr = normalizeWebResolution(patch.webResolution, '');
      if (wr) map.set('web_resolution', wr);
    }
    if (patch.aspect !== undefined) {
      const aspectVal = typeof patch.aspect === 'string' ? patch.aspect.trim().toLowerCase() : '';
      if (VALID_ASPECTS.has(aspectVal)) map.set('aspect', aspectVal);
    }
    if (patch.graphicsQuality !== undefined) {
      const q = normalizeGraphicsQuality(patch.graphicsQuality, '');
      if (VALID_GRAPHICS_QUALITY.has(q)) map.set('graphics_quality', q);
    }
    if (patch.video && typeof patch.video === 'object') {
      for (const key of Object.keys(videoPreset('high'))) {
        const value = patch.video[key];
        if (!Number.isInteger(value) || value < 0 || value > (key === 'ant_sheen' ? 1 : 2)) continue;
        map.set(key, key === 'shadows' ? ['off', 'low', 'high'][value] : String(value));
      }
      map.set('video_custom', patch.customVideo ? '1' : '0');
    } else if (patch.shadows !== undefined &&
               !(patch.shadows && ['low', 'high'].includes(map.get('shadows')))) {
      map.set('shadows', patch.shadows ? 'on' : 'off');
    }
    if (patch.fpsLimit !== undefined) {
      const fl = normalizeFpsLimit(patch.fpsLimit, '');
      if (VALID_FPS_LIMITS.has(fl)) map.set('fps_limit', fl);
    }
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
    if (patch.hideTutorialBanner !== undefined) {
      map.set('hide_tutorial_banner', patch.hideTutorialBanner ? 'on' : 'off');
    }
    if (patch.inputDevice !== undefined) {
      const idv = normalizeInputDevice(patch.inputDevice, '');
      if (idv) map.set('input_device', idv);
    }
    if (patch.gamepadDeadzone !== undefined) {
      map.set('gamepad_deadzone', String(clampInt(patch.gamepadDeadzone, 15, 5, 45)));
    }
    if (patch.gamepadSensitivity !== undefined) {
      map.set('gamepad_sensitivity', String(clampInt(patch.gamepadSensitivity, 50, 10, 100)));
    }
    if (patch.gamepadGlyphs !== undefined) {
      const gg = normalizeGamepadGlyphs(patch.gamepadGlyphs, '');
      if (VALID_GAMEPAD_GLYPHS.has(gg)) map.set('gamepad_glyphs', gg);
    }
    if (patch.autoPlayPotg !== undefined) map.set('auto_play_potg', patch.autoPlayPotg ? 'on' : 'off');
    if (patch.attackAlerts !== undefined) map.set('attack_alerts', patch.attackAlerts ? 'on' : 'off');
    if (patch.chat !== undefined) map.set('Participate In Chat', patch.chat ? '1' : '0');
    if (typeof patch.name === 'string' && patch.name.trim()) {
      map.set('name', sanitizePrintable(patch.name.trim(), 32));
    }

    if (patch.hotkeys && typeof patch.hotkeys === 'object') {
      const cleanHotkeys = normalizeHotkeysMap(patch.hotkeys);
      for (const item of HOTKEY_ACTIONS) {
        map.set(item.iniKey, cleanHotkeys[item.action]);
      }
    } else {
      for (const item of HOTKEY_ACTIONS) {
        if (patch[item.iniKey] !== undefined) {
          const chord = normalizeHotkeyChord(patch[item.iniKey], '');
          if (chord) map.set(item.iniKey, chord);
        }
      }
    }
  }

  function resetIniText(rawText, options) {
    const opts = options && typeof options === 'object' ? options : {};
    const preserve = new Set(Array.isArray(opts.preserveKeys) ? opts.preserveKeys : ['name', 'server']);
    const map = parseIniText(typeof rawText === 'string' ? rawText : '');
    for (const key of ENGINE_RESET_KEYS) {
      if (!preserve.has(key)) map.delete(key);
    }
    for (const existingKey of Array.from(map.keys())) {
      if (existingKey.startsWith('hotkey_') && !preserve.has(existingKey)) {
        map.delete(existingKey);
      }
    }
    return {
      text: serializeIniMap(map),
      settings: mapToGameSettings(map),
    };
  }

  function isTransientFsError(err) {
    const code = err && typeof err.code === 'string' ? err.code : '';
    return code === 'EBUSY' || code === 'EPERM' || code === 'EACCES' || code === 'EMFILE';
  }

  function readIniStrict(iniPath) {
    const maxAttempts = 5;
    for (let attempt = 0; attempt < maxAttempts; attempt += 1) {
      try {
        return fs.readFileSync(iniPath, 'utf8');
      } catch (err) {
        if (err && err.code === 'ENOENT') {
          return '';
        }
        if (isTransientFsError(err) && attempt + 1 < maxAttempts) {
          continue;
        }
        throw err;
      }
    }
    return '';
  }

  function writeIniAtomic(iniPath, content) {
    if (!fs || !path || !crypto) return;
    fs.mkdirSync(path.dirname(iniPath), { recursive: true });
    const suffix = crypto.randomBytes(4).toString('hex');
    const tmpPath = `${iniPath}.${suffix}.tmp`;
    try {
      fs.writeFileSync(tmpPath, content, 'utf8');
      const maxAttempts = 5;
      for (let attempt = 0; attempt < maxAttempts; attempt += 1) {
        try {
          fs.renameSync(tmpPath, iniPath);
          break;
        } catch (err) {
          if (isTransientFsError(err) && attempt + 1 < maxAttempts) {
            continue;
          }
          throw err;
        }
      }
    } catch (err) {
      try {
        if (fs.existsSync(tmpPath)) fs.unlinkSync(tmpPath);
      } catch (_cleanupErr) {}
      throw err;
    }
  }

  function loadGameSettingsIni(iniPath) {
    let raw = '';
    try {
      if (fs && iniPath) {
        raw = readIniStrict(iniPath);
      }
    } catch (_err) {
      raw = '';
    }
    return mapToGameSettings(parseIniText(raw));
  }

  function saveGameSettingsIni(iniPath, patch) {
    if (!iniPath || !fs) return { ...DEFAULT_GAME_SETTINGS, hotkeys: cloneDefaultHotkeys(), ...(patch || {}) };
    // Never fall back to an empty base map if an existing settings.ini cannot be read:
    // doing so would silently wipe unrelated persisted keys (fps_limit, graphics_quality, zoom, etc.).
    const raw = readIniStrict(iniPath);
    const map = parseIniText(raw);
    applyGameSettingsToMap(map, patch);
    writeIniAtomic(iniPath, serializeIniMap(map));
    return mapToGameSettings(map);
  }

  function resetGameSettingsIni(iniPath, options) {
    if (!iniPath || !fs) {
      return { ...DEFAULT_GAME_SETTINGS, hotkeys: cloneDefaultHotkeys() };
    }
    const raw = readIniStrict(iniPath);
    const res = resetIniText(raw, options);
    writeIniAtomic(iniPath, res.text);
    return res.settings;
  }

  return {
    HOTKEY_ACTIONS,
    DEFAULT_HOTKEYS,
    ENGINE_RESET_KEYS,
    DEFAULT_GAME_SETTINGS,
    videoPreset,
    cloneDefaultHotkeys,
    normalizeHotkeyChord,
    eventToHotkeyChord,
    mouseEventToHotkeyChord,
    normalizeHotkeysMap,
    bindHotkeyWithSwap,
    normalizeGraphicsQuality,
    normalizeFpsLimit,
    normalizeDisplayMode,
    normalizeChatFilter,
    normalizeInputDevice,
    normalizeGamepadGlyphs,
    normalizeResolution,
    normalizeWebResolution,
    parseIniText,
    serializeIniMap,
    mapToGameSettings,
    applyGameSettingsToMap,
    resetIniText,
    loadGameSettingsIni,
    saveGameSettingsIni,
    resetGameSettingsIni,
  };
});
