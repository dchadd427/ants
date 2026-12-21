'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');
const { buildGameArgs } = require('../src/launch_args');

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

function readRepo(rel) {
  return fs.readFileSync(path.join(REPO_ROOT, rel), 'utf8');
}

test('Issue #146: lobby Fog of War control uses plain Off / On label without 3-State or Tactical jargon', () => {
  const html = readClient('renderer/index.html');
  const fogBlockMatch = html.match(/<label[^>]*for="lobbyFogSelect"[^>]*>([\s\S]*?)<\/select>/);
  assert.ok(fogBlockMatch, 'index.html must contain the lobbyFogSelect rule box');
  const block = fogBlockMatch[0];
  assert.match(block, />Fog of War<\/label>/);
  assert.match(block, /<option value="off"[^>]*>Off<\/option>/);
  assert.match(block, /<option value="on"[^>]*>On<\/option>/);
  assert.doesNotMatch(block, /3-State|Tactical/i);

  const appJs = readClient('renderer/app.js');
  assert.doesNotMatch(appJs, /3-State Tactical Fog/i, 'app.js must not display 3-State Tactical Fog tooltips');
  assert.doesNotMatch(appJs, /Tactical Fog/, 'app.js must display plain Fog of War instead of Tactical Fog');
  assert.ok(appJs.includes("const nextFog = state.lobby.exploredStart ? 'explored' : state.lobby.fog ? 'on' : 'off';"), 'renderLobbyView must map fog boolean to on/off');
  assert.doesNotMatch(appJs, /subParts\.push\('Fog of War'\)/);
  assert.match(appJs, /footer\.appendChild\(buildFowBadge\(room\.fog\)\)/);
  assert.match(appJs, /'FOW ON' : 'FOW OFF'/);
  assert.match(appJs, /'Fog of War: On' : 'Fog of War: Off'/);
  assert.ok(appJs.includes("state.lobby.fog ? ' \\u00b7 Fog of War' : '';"), 'launch summary must display plain Fog of War');
  assert.ok(
    appJs.includes("fogSel.addEventListener('change'") && appJs.includes('pushLobbyPlan({ fog: state.lobby.fog });'),
    'lobbyFogSelect change listener must immediately push lobby plan without requiring blur'
  );
});

test('FOW badge palettes have AA contrast and stay blue or neutral across all 15 themes', () => {
  const { THEMES } = require('../src/themes');
  const css = (readClient('renderer/styles.css') + readClient('renderer/themes.css')).replace(/\/\*[\s\S]*?\*\//g, '');
  function luminance(rgb) {
    const [r, g, b] = rgb.map(c => c / 255).map(c => c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055) ** 2.4);
    return 0.2126 * r + 0.7152 * g + 0.0722 * b;
  }
  assert.equal(THEMES.length, 15);
  for (const theme of THEMES) {
    const selectors = [':root', '[data-theme]', '[data-theme="' + theme.id + '"]'];
    const colors = {};
    for (const [, group, body] of css.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
      if (!group.split(',').some(s => selectors.includes(s.trim()))) continue;
      for (const [, key, value] of body.matchAll(/--fow-([\w-]+):\s*([^;]+);/g)) {
        assert.match(value, /^#[\da-f]{6}$/i);
        colors[key] = value.slice(1).match(/../g).map(hex => parseInt(hex, 16));
      }
    }
    for (const state of ['on', 'off']) {
      for (const part of ['text', 'bg', 'border']) {
        const key = state + '-' + part;
        assert.ok(colors[key] && css.includes('var(--fow-' + key + ')'), theme.id + ' ' + key);
        const [r, g, b] = colors[key];
        assert.ok(r <= g && g <= b, theme.id + ' ' + key);
      }
      const text = luminance(colors[state + '-text']);
      const bg = luminance(colors[state + '-bg']);
      assert.equal(text < bg, theme.isLight, theme.id);
      assert.ok((Math.max(text, bg) + 0.05) / (Math.min(text, bg) + 0.05) >= 4.5, theme.id + ' ' + state);
    }
    assert.notDeepEqual(colors['on-bg'], colors['off-bg']);
  }
});

test('Issue #146 & #74: Web platform_bridge.js propagates fog=on on /play launches (with or without bots) and player_boot.js parses it', async () => {
  function runWebLaunch(opts) {
    let navigatedUrl = '';
    const sandbox = {
      console,
      URL,
      URLSearchParams,
      setTimeout,
      clearTimeout,
      location: {
        protocol: 'https:',
        origin: 'https://play.playants.org',
        hostname: 'play.playants.org',
        href: 'https://play.playants.org/',
      },
      navigator: { userAgent: 'Mozilla/5.0' },
      screen: { width: 1920, height: 1080 },
      devicePixelRatio: 1,
      document: { querySelector: () => null },
      localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
      sessionStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
      fetch: async () => ({ ok: false, status: 404, json: async () => ({}) }),
    };
    Object.defineProperty(sandbox.location, 'href', {
      get: () => navigatedUrl || 'https://play.playants.org/',
      set: (v) => { navigatedUrl = String(v); },
      enumerable: true,
      configurable: true,
    });
    sandbox.window = sandbox;
    sandbox.globalThis = sandbox;
    vm.runInNewContext(readClient('renderer/platform_bridge.js'), sandbox);
    return sandbox.AntsPlatform.launchGame(opts);
  }

  const fogOn = await runWebLaunch({ map: 'TREASURE.LVL', fog: true, userInitiated: true });
  assert.equal(fogOn.ok, true);
  assert.equal(new URL(fogOn.url).searchParams.get('fog'), 'on');

  const explored = await runWebLaunch({ map: 'TREASURE.LVL', fog: true, exploredStart: true, userInitiated: true });
  assert.equal(new URL(explored.url).searchParams.get('fog'), 'explored');

  const fogOff = await runWebLaunch({ map: 'TREASURE.LVL', fog: false, userInitiated: true });
  assert.equal(fogOff.ok, true);
  assert.equal(new URL(fogOff.url).searchParams.get('fog'), null);

  const fogWithBots = await runWebLaunch({
    map: 'TREASURE.LVL',
    fog: true,
    bots: [{ seat: 1, level: 'hard' }],
    userInitiated: true,
  });
  assert.equal(fogWithBots.ok, true);
  assert.equal(new URL(fogWithBots.url).searchParams.get('fog'), 'on');

  // Confirm web/player_boot.js accepts fog=on and emits --fog
  const bootJs = readRepo('web/player_boot.js');
  const fogMatch = bootJs.match(/if\s*\(!ANTS_TUTORIAL\s*&&\s*\/\^\(([^)]+)\)\$\/\.test\(rawFog\)\)/);
  assert.ok(fogMatch, 'web/player_boot.js must parse rawFog query parameter');
  const allowed = fogMatch[1].split('|');
  assert.ok(allowed.includes('on'), 'web/player_boot.js must accept fog=on');

  // Confirm desktop launch_args.js emits --fog for solo launches (with or without bots)
  const desktopExplored = buildGameArgs(
    { map: 'TREASURE.LVL', player: 0, fog: true, exploredStart: true, bots: [{ seat: 1, level: 'hard' }] },
    { resolution: '1920x1080', displayMode: 'borderless' }
  );
  assert.ok(desktopExplored.includes('--explored-start'));
  assert.ok(!desktopExplored.includes('--fog'));
  const desktopFog = buildGameArgs({ map: 'TREASURE.LVL', player: 0, fog: true }, { resolution: '1920x1080', displayMode: 'borderless' });
  assert.ok(desktopFog.includes('--fog'), 'Electron desktop solo launch must pass --fog');
  const desktopFogBots = buildGameArgs(
    { map: 'TREASURE.LVL', player: 0, fog: true, bots: [{ seat: 1, level: 'hard' }] },
    { resolution: '1920x1080', displayMode: 'borderless' }
  );
  assert.ok(desktopFogBots.includes('--fog'), 'Electron desktop solo+bot launch must pass --fog');
});
