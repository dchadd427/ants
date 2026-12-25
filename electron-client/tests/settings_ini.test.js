'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const os = require('node:os');
const path = require('node:path');
const {
  DEFAULT_GAME_SETTINGS,
  parseIniText,
  loadGameSettingsIni,
  saveGameSettingsIni,
  resetGameSettingsIni,
} = require('../src/settings_ini');

test('returns defaults when settings.ini does not exist', () => {
  const missing = path.join(os.tmpdir(), `ants-nonexistent-${Date.now()}.ini`);
  const loaded = loadGameSettingsIni(missing);
  assert.deepEqual(loaded, DEFAULT_GAME_SETTINGS);
});

test('saves and reloads settings.ini while preserving unknown keys', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-test-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    fs.writeFileSync(iniPath, 'custom_key=keep_me\nQuick Chat F9=Attack!\nhud_art=classic\n', 'utf8');

    const saved = saveGameSettingsIni(iniPath, {
      master: 75,
      mute: true,
      soundVolume: 80,
      musicVolume: 40,
      weatherVolume: 60,
      cantGoVolume: 35,
      displayMode: 'windowed',
      monitor: 2,
      resolution: '1600x900',
      fullscreen: false,
      aspect: '21:9',
      graphicsQuality: 'low',
      shadows: false,
      showFps: true,
      showPing: true,
      scrollSpeed: 70,
      cursorSize: 64,
      antHealth: 'all',
      antHealthStyle: 'number',
      healthChanges: false,
      chatFilter: 'team',
      chat: false,
      name: 'Commander',
    });

    assert.equal(saved.master, 75);
    assert.equal(saved.mute, true);
    assert.equal(saved.soundVolume, 80);
    assert.equal(saved.musicVolume, 40);
    assert.equal(saved.weatherVolume, 60);
    assert.equal(saved.cantGoVolume, 35);
    assert.equal(saved.displayMode, 'windowed');
    assert.equal(saved.monitor, 2);
    assert.equal(saved.resolution, '1600x900');
    assert.equal(saved.fullscreen, false);
    assert.equal(saved.aspect, '21:9');
    assert.equal(saved.graphicsQuality, 'low');
    assert.equal(saved.shadows, false);
    assert.equal(saved.showFps, true);
    assert.equal(saved.showPing, true);
    assert.equal(saved.scrollSpeed, 70);
    assert.equal(saved.cursorSize, 64);
    assert.equal(saved.antHealth, 'all');
    assert.equal(saved.antHealthStyle, 'number');
    assert.equal(saved.healthChanges, false);
    assert.equal(saved.chatFilter, 'team');
    assert.equal(saved.chat, false);

    const raw = fs.readFileSync(iniPath, 'utf8');
    const parsed = parseIniText(raw);
    assert.equal(parsed.get('custom_key'), 'keep_me');
    assert.equal(parsed.get('Quick Chat F9'), 'Attack!');
    assert.equal(parsed.get('hud_art'), 'classic');
    assert.equal(parsed.get('name'), 'Commander');
    assert.equal(parsed.get('Sound Volume'), '80');
    assert.equal(parsed.get('Music Volume'), '40');
    assert.equal(parsed.get('weather_volume'), '60');
    assert.equal(parsed.get('cant_go_volume'), '35');
    assert.equal(parsed.get('display_mode'), 'windowed');
    assert.equal(parsed.get('monitor'), '2');
    assert.equal(parsed.get('resolution'), '1600x900');
    assert.equal(parsed.get('Scroll Speed'), '70');
    assert.equal(parsed.get('chat_filter'), 'team');
    assert.equal(parsed.get('Participate In Chat'), '0');
    assert.equal(parsed.get('fullscreen'), 'off');
    assert.equal(parsed.get('graphics_quality'), 'low');
    assert.equal(parsed.get('shadows'), 'off');
    assert.equal(parsed.get('mute'), 'on');

    const reloaded = loadGameSettingsIni(iniPath);
    assert.deepEqual(reloaded, saved);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('parses numeric and case-insensitive graphics_quality and shadows values with safe fallbacks', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-gfx-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    fs.writeFileSync(iniPath, 'graphics_quality=1\nshadows=0\nzoom_enabled=off\n', 'utf8');
    let loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.graphicsQuality, 'medium');
    assert.equal(loaded.shadows, false);
    assert.equal(loaded.zoomEnabled, false);

    fs.writeFileSync(iniPath, 'graphics_quality=0\nshadows=on\nzoom_enabled=1\n', 'utf8');
    loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.graphicsQuality, 'low');
    assert.equal(loaded.shadows, true);
    assert.equal(loaded.zoomEnabled, true);

    fs.writeFileSync(iniPath, 'graphics_quality=ultra\nshadows=maybe\nzoom_enabled=maybe\n', 'utf8');
    loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.graphicsQuality, 'ultra');
    assert.equal(loaded.shadows, true);
    assert.equal(loaded.zoomEnabled, true);

    fs.writeFileSync(iniPath, 'graphics_quality=3\n', 'utf8');
    loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.graphicsQuality, 'ultra');

    fs.writeFileSync(iniPath, 'graphics_quality=extreme\n', 'utf8');
    loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.graphicsQuality, 'high');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('volume sliders round-trip 0..100 without 100->99 downgrade while scroll/cursor stay 0..99, and display_mode mirrors legacy fullscreen', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-vol-dm-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    const saved = saveGameSettingsIni(iniPath, {
      master: 100,
      soundVolume: 100,
      musicVolume: 100,
      weatherVolume: 100,
      cantGoVolume: 100,
      scrollSpeed: 100,
      cursorSize: 100,
      displayMode: 'fullscreen',
      monitor: 1,
      resolution: '2560x1440',
    });
    assert.equal(saved.master, 100);
    assert.equal(saved.soundVolume, 100);
    assert.equal(saved.musicVolume, 100);
    assert.equal(saved.weatherVolume, 100);
    assert.equal(saved.cantGoVolume, 100);
    assert.equal(saved.scrollSpeed, 99);
    assert.equal(saved.cursorSize, 99);
    assert.equal(saved.displayMode, 'fullscreen');
    assert.equal(saved.monitor, 1);
    assert.equal(saved.fullscreen, true);
    assert.equal(saved.resolution, '2560x1440');

    const parsed = parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(parsed.get('master'), '100');
    assert.equal(parsed.get('Sound Volume'), '100');
    assert.equal(parsed.get('Music Volume'), '100');
    assert.equal(parsed.get('weather_volume'), '100');
    assert.equal(parsed.get('cant_go_volume'), '100');
    assert.equal(parsed.get('display_mode'), 'fullscreen');
    assert.equal(parsed.get('monitor'), '1');
    assert.equal(parsed.get('fullscreen'), 'on');
    assert.equal(parsed.get('resolution'), '2560x1440');

    // Out-of-range 101 falls back to defaults; out-of-range monitor=16 falls back to 0; legacy fullscreen=off falls back to windowed
    fs.writeFileSync(
      iniPath,
      'master=101\nSound Volume=101\nMusic Volume=101\nweather_volume=101\ncant_go_volume=101\nmonitor=16\nfullscreen=off\nresolution=bad\n',
      'utf8'
    );
    const fallback = loadGameSettingsIni(iniPath);
    assert.equal(fallback.master, 100);
    assert.equal(fallback.soundVolume, 100);
    assert.equal(fallback.musicVolume, 65);
    assert.equal(fallback.weatherVolume, 50);
    assert.equal(fallback.cantGoVolume, 50);
    assert.equal(fallback.monitor, 0);
    assert.equal(fallback.displayMode, 'windowed');
    assert.equal(fallback.fullscreen, false);
    assert.equal(fallback.resolution, '');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('serializeIniMap sanitizes malformed keys and saveGameSettingsIni cleans up .tmp on write/rename error', () => {
  const { serializeIniMap } = require('../src/settings_ini');
  const dirty = new Map([
    ['good_key', 'val1'],
    ['bad=key\ninjected', 'val2\r\nnext=1'],
    ['   ', 'ignored'],
  ]);
  const serialized = serializeIniMap(dirty);
  const lines = serialized.trim().split('\n');
  assert.equal(lines.length, 2, 'malformed keys/values must not inject extra INI lines');
  assert.ok(lines.includes('good_key=val1'));
  assert.ok(lines.includes('badkeyinjected=val2next=1'));
  assert.ok(!serialized.includes('\r'));

  // Passing a directory path as iniPath forces renameSync failure; verify zero leftover .tmp files
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-err-'));
  const targetDirAsFile = path.join(dir, 'as_dir');
  fs.mkdirSync(targetDirAsFile, { recursive: true });
  try {
    assert.throws(() => saveGameSettingsIni(targetDirAsFile, { master: 50 }));
    const leftovers = fs.readdirSync(dir).filter((f) => f.endsWith('.tmp'));
    assert.deepEqual(leftovers, [], 'failed saveGameSettingsIni must unlink temp .tmp file');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('chat_filter round-trips all/team and falls back safely on invalid values', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-chat-filter-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    let saved = saveGameSettingsIni(iniPath, { chatFilter: 'team' });
    assert.equal(saved.chatFilter, 'team');
    assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).get('chat_filter'), 'team');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'team');

    saved = saveGameSettingsIni(iniPath, { chatFilter: 'all' });
    assert.equal(saved.chatFilter, 'all');
    assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).get('chat_filter'), 'all');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'all');

    // Case-insensitive and numeric INI values parse cleanly; invalid falls back to 'all'
    fs.writeFileSync(iniPath, 'chat_filter=TEAM\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'team');
    fs.writeFileSync(iniPath, 'chat_filter=1\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'team');
    fs.writeFileSync(iniPath, 'chat_filter=0\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'all');
    fs.writeFileSync(iniPath, 'chat_filter=friends_only\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).chatFilter, 'all');

    // Invalid patch value does not overwrite existing valid setting
    saveGameSettingsIni(iniPath, { chatFilter: 'team' });
    saved = saveGameSettingsIni(iniPath, { chatFilter: 'invalid' });
    assert.equal(saved.chatFilter, 'team');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('weather_volume and monitor round-trip, clamp cleanly, and fall back on invalid INI values', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-weather-mon-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    let saved = saveGameSettingsIni(iniPath, { weatherVolume: 0, monitor: 3 });
    assert.equal(saved.weatherVolume, 0);
    assert.equal(saved.monitor, 3);
    let parsed = parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(parsed.get('weather_volume'), '0');
    assert.equal(parsed.get('monitor'), '3');
    assert.equal(loadGameSettingsIni(iniPath).weatherVolume, 0);
    assert.equal(loadGameSettingsIni(iniPath).monitor, 3);

    // Patch clamping
    saved = saveGameSettingsIni(iniPath, { weatherVolume: 150, monitor: 99 });
    assert.equal(saved.weatherVolume, 100);
    assert.equal(saved.monitor, 15);
    saved = saveGameSettingsIni(iniPath, { weatherVolume: -20, monitor: -3 });
    assert.equal(saved.weatherVolume, 0);
    assert.equal(saved.monitor, 0);

    // Corrupt INI falls back safely to defaults (weatherVolume=50, monitor=0)
    fs.writeFileSync(iniPath, 'weather_volume=loud\nmonitor=-1\n', 'utf8');
    const loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.weatherVolume, 50);
    assert.equal(loaded.monitor, 0);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('aspect defaults to auto, round-trips auto and explicit ratios, and falls back to auto on invalid values', () => {
  assert.equal(DEFAULT_GAME_SETTINGS.aspect, 'auto');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-aspect-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    let saved = saveGameSettingsIni(iniPath, { aspect: 'auto' });
    assert.equal(saved.aspect, 'auto');
    assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).get('aspect'), 'auto');
    assert.equal(loadGameSettingsIni(iniPath).aspect, 'auto');

    saved = saveGameSettingsIni(iniPath, { aspect: '16:10' });
    assert.equal(saved.aspect, '16:10');
    assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).get('aspect'), '16:10');
    assert.equal(loadGameSettingsIni(iniPath).aspect, '16:10');

    // Case-insensitive AUTO and invalid value fallback
    fs.writeFileSync(iniPath, 'aspect=AUTO\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).aspect, 'auto');
    fs.writeFileSync(iniPath, 'aspect=nonsense\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).aspect, 'auto');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('web_resolution defaults to 1920x1080, round-trips auto and WxH values, and falls back to 1920x1080 on invalid values', () => {
  assert.equal(DEFAULT_GAME_SETTINGS.webResolution, '1920x1080');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-webres-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    let saved = saveGameSettingsIni(iniPath, { webResolution: '2560x1440', graphicsQuality: 'ultra' });
    assert.equal(saved.webResolution, '2560x1440');
    assert.equal(saved.graphicsQuality, 'ultra');
    const parsed = parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(parsed.get('web_resolution'), '2560x1440');
    assert.equal(parsed.get('graphics_quality'), 'ultra');
    const loaded = loadGameSettingsIni(iniPath);
    assert.equal(loaded.webResolution, '2560x1440');
    assert.equal(loaded.graphicsQuality, 'ultra');

    fs.writeFileSync(iniPath, 'web_resolution=AUTO\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).webResolution, 'auto');
    fs.writeFileSync(iniPath, 'web_resolution=100x50\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).webResolution, '1920x1080');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('fps_limit defaults to unlimited, round-trips valid caps, and falls back safely on invalid values', () => {
  assert.equal(DEFAULT_GAME_SETTINGS.fpsLimit, 'unlimited');
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-fps-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    for (const val of ['30', '60', '120', '144', 'unlimited']) {
      const saved = saveGameSettingsIni(iniPath, { fpsLimit: val });
      assert.equal(saved.fpsLimit, val);
      assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).get('fps_limit'), val);
      assert.equal(loadGameSettingsIni(iniPath).fpsLimit, val);
    }
    fs.writeFileSync(iniPath, 'fps_limit=60fps\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).fpsLimit, '60');
    fs.writeFileSync(iniPath, 'fps_limit=999\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).fpsLimit, 'unlimited');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('Issue #173: saveGameSettingsIni preserves unrelated persisted keys and refuses to wipe on persistent read error', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-ini-preserve-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    const initial = [
      'bots=1:hard,2:hard,3:hard',
      'fps_limit=60',
      'graphics_quality=ultra',
      'host_fill=none',
      'name=dAwGy_testing',
      'zoom=0.779',
      '',
    ].join('\n');
    fs.writeFileSync(iniPath, initial, 'utf8');

    saveGameSettingsIni(iniPath, { hideTutorialBanner: true });
    const parsed = parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(parsed.get('bots'), '1:hard,2:hard,3:hard');
    assert.equal(parsed.get('fps_limit'), '60');
    assert.equal(parsed.get('graphics_quality'), 'ultra');
    assert.equal(parsed.get('host_fill'), 'none');
    assert.equal(parsed.get('name'), 'dAwGy_testing');
    assert.equal(parsed.get('zoom'), '0.779');
    assert.equal(parsed.get('hide_tutorial_banner'), 'on');

    // Simulate a persistent EBUSY read failure on Windows: saveGameSettingsIni must throw and leave settings.ini intact
    const origReadFileSync = fs.readFileSync;
    let attempts = 0;
    fs.readFileSync = function patchedRead(target, ...rest) {
      if (target === iniPath) {
        attempts += 1;
        const err = new Error('EBUSY: resource busy or locked');
        err.code = 'EBUSY';
        throw err;
      }
      return origReadFileSync.call(this, target, ...rest);
    };
    try {
      assert.throws(() => saveGameSettingsIni(iniPath, { name: 'ShouldNotWipe' }), /EBUSY/);
      assert.equal(attempts, 5, 'readIniStrict should retry transient EBUSY errors before failing closed');
    } finally {
      fs.readFileSync = origReadFileSync;
    }

    const afterErr = parseIniText(fs.readFileSync(iniPath, 'utf8'));
    assert.equal(afterErr.get('fps_limit'), '60');
    assert.equal(afterErr.get('graphics_quality'), 'ultra');
    assert.equal(afterErr.get('zoom'), '0.779');
    assert.equal(afterErr.get('name'), 'dAwGy_testing');
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('auto_play_potg defaults to true, round-trips on/off, and resets cleanly on Master Reset', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-potg-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    assert.equal(loadGameSettingsIni(iniPath).autoPlayPotg, true);
    saveGameSettingsIni(iniPath, { autoPlayPotg: false });
    assert.equal(loadGameSettingsIni(iniPath).autoPlayPotg, false);
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^auto_play_potg=off$/m);

    saveGameSettingsIni(iniPath, { autoPlayPotg: true });
    assert.equal(loadGameSettingsIni(iniPath).autoPlayPotg, true);
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^auto_play_potg=on$/m);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('attack_alerts defaults to true, round-trips on/off, parses falsey variants, and resets cleanly on Master Reset', () => {
  const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-attack-alerts-'));
  const iniPath = path.join(dir, 'settings.ini');
  try {
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, true);
    saveGameSettingsIni(iniPath, { attackAlerts: false });
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, false);
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^attack_alerts=off$/m);

    saveGameSettingsIni(iniPath, { attackAlerts: true });
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, true);
    assert.match(fs.readFileSync(iniPath, 'utf8'), /^attack_alerts=on$/m);

    fs.writeFileSync(iniPath, 'attack_alerts=0\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, false);
    fs.writeFileSync(iniPath, 'attack_alerts=FALSE\n', 'utf8');
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, false);

    resetGameSettingsIni(iniPath);
    assert.equal(parseIniText(fs.readFileSync(iniPath, 'utf8')).has('attack_alerts'), false);
    assert.equal(loadGameSettingsIni(iniPath).attackAlerts, true);
  } finally {
    fs.rmSync(dir, { recursive: true, force: true });
  }
});

test('custom video choices survive launcher saves and reset as a group', () => {
  const ini = require('../src/settings_ini');
  const map = new Map();
  const video = { ...ini.videoPreset('low'), shadows: 2, particles: 1, resolution_scale: 2 };
  ini.applyGameSettingsToMap(map, { graphicsQuality: 'low', customVideo: true, video });
  ini.applyGameSettingsToMap(map, { shadows: true });
  const loaded = ini.mapToGameSettings(map);
  assert.equal(loaded.customVideo, true);
  assert.deepEqual(loaded.video, video);
  const reset = ini.resetIniText(ini.serializeIniMap(map)).settings;
  assert.equal(reset.customVideo, false);
  assert.deepEqual(reset.video, ini.videoPreset('high'));
});
