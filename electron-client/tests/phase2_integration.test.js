'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');
const RENDERER_DIR = path.join(CLIENT_DIR, 'renderer');

function readText(relFromClient) {
  return fs.readFileSync(path.join(CLIENT_DIR, relFromClient), 'utf8');
}

const EXPECTED_12_ALL_ANT_FILES = [
  'ant_worker_green_l.png',
  'ant_worker_blue_r.png',
  'ant_combat_red_r.png',
  'ant_combat_black_l.png',
  'ant_thief_blue_l.png',
  'ant_thief_green_r.png',
  'ant_bomber_black_r.png',
  'ant_bomber_red_l.png',
  'ant_swimmer_blue_r.png',
  'ant_swimmer_green_l.png',
  'ant_fire_red_l.png',
  'ant_fire_black_r.png',
];

test('QA #1 (HIGH): app.js fails closed when joining rooms and only broadcasts code for server-confirmed public rooms', () => {
  const appJs = readText('renderer/app.js');

  // joinOnlineRoom must pass visibility: 'invite' (fail-closed)
  const joinMatch = /async function joinOnlineRoom[\s\S]*?openUnifiedLobby\(\{([\s\S]*?)\}\);/.exec(appJs);
  assert.ok(joinMatch, 'joinOnlineRoom -> openUnifiedLobby call found');
  assert.match(joinMatch[1], /visibility:\s*['"]invite['"]/, 'joinOnlineRoom must fail closed with visibility: invite');

  // openUnifiedLobby must force invite when isJoining is true
  const openMatch = /function openUnifiedLobby[\s\S]*?const vis = ([^;]+);/.exec(appJs);
  assert.ok(openMatch, 'openUnifiedLobby visibility computation found');
  assert.match(openMatch[1], /isJoining\s*\?\s*['"]invite['"]/, 'openUnifiedLobby must force invite while joining');

  // sendHubPresence must gate code strictly on serverRoom.isPublic === true
  const presenceMatch = /function sendHubPresence[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(presenceMatch, 'sendHubPresence found');
  assert.match(
    presenceMatch[0],
    /state\.lobby\.connected\s*&&\s*state\.lobby\.serverRoom\s*&&\s*state\.lobby\.serverRoom\.isPublic\s*===\s*true/,
    'sendHubPresence must confirm state.lobby.connected && state.lobby.serverRoom && state.lobby.serverRoom.isPublic === true'
  );

  // sendCustomPresence must require payload.pub === true before emitting code
  const customMatch = /function sendCustomPresence[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(customMatch, 'sendCustomPresence found');
  assert.match(customMatch[0], /payload\.pub\s*===\s*true/, 'sendCustomPresence must require payload.pub === true to attach code');
});

test('QA #2 (MEDIUM): package.json bundles web/front scripts, font, and previews in extraResources', () => {
  const pkg = JSON.parse(readText('package.json'));
  const extras = pkg.build && Array.isArray(pkg.build.extraResources) ? pkg.build.extraResources : [];
  const webFront = extras.find((entry) => entry && entry.from === '../web/front' && entry.to === 'web/front');
  assert.ok(webFront, 'extraResources must include ../web/front -> web/front');
  assert.ok(Array.isArray(webFront.filter), 'web/front extraResources must define filter array');
  for (const required of ['name_letters.js', 'lobby_net.js', 'LibreFranklin-Medium.ttf', 'preview_*.png']) {
    assert.ok(webFront.filter.includes(required), `web/front filter must include ${required}`);
  }

  for (const file of ['name_letters.js', 'lobby_net.js', 'LibreFranklin-Medium.ttf', 'preview_treasure.png']) {
    assert.ok(fs.existsSync(path.join(REPO_ROOT, 'web', 'front', file)), `web/front/${file} must exist on disk`);
  }
});

test('QA #3 (LOW) & #28: main.js enforces POST-only + origin check on /open and embeds /mapmaker cleanly', () => {
  const mainJs = readText('main.js');

  const openBlock = /if \(pathname === ['"]\/open['"]\) \{[\s\S]*?replyJson\(req, res, 404/.exec(mainJs);
  assert.ok(openBlock, '/open companion route found');
  assert.match(openBlock[0], /403/, '/open must reject disallowed origins with HTTP 403');
  assert.match(openBlock[0], /req\.method !== ['"]POST['"]/, '/open must be POST-only');
  assert.match(openBlock[0], /405/, '/open must return HTTP 405 for non-POST methods');

  assert.match(mainJs, /function configureMapMakerEmbedHeaders\(/, 'main.js must define configureMapMakerEmbedHeaders');
  assert.match(mainJs, /\/mapmaker\*/, 'configureMapMakerEmbedHeaders must scope strictly to /mapmaker*');
  assert.match(mainJs, /types:\s*\['subFrame'\]/, 'configureMapMakerEmbedHeaders must scope strictly to subFrame');
  assert.match(mainJs, /configureMapMakerEmbedHeaders\(\);/, 'configureMapMakerEmbedHeaders must be invoked on startup');
});

test('index.html loads Map Picker & Match Detail modules, preserves 32 px cursor placeholder, and has unique DOM IDs', () => {
  const html = readText('renderer/index.html');

  for (const asset of [
    'href="map_picker.css"',
    'href="match_detail.css"',
    'src="../src/map_catalog.js"',
    'src="map_picker.js"',
    'src="match_detail.js"',
    'src="match_history.js"',
  ]) {
    assert.ok(html.includes(asset), `index.html must include ${asset}`);
  }

  assert.ok(html.indexOf('src="match_detail.js"') < html.indexOf('src="match_history.js"'), 'match_detail.js must load before match_history.js');
  assert.ok(html.indexOf('src="../src/map_catalog.js"') < html.indexOf('src="map_picker.js"'), 'map_catalog.js must load before map_picker.js');

  assert.ok(html.includes('id="mapPickerMount"'), 'index.html must mount AntsMapPicker via #mapPickerMount');
  assert.ok(html.includes('id="historyDetail"'), 'index.html must provide #historyDetail host');
  assert.ok(html.includes('id="sidebarAntShowcase"'), 'index.html must provide #sidebarAntShowcase');
  assert.match(html, /id="valCursorSize"[^>]*>32 px</, 'valCursorSize placeholder must remain 32 px');

  // Verify zero duplicate DOM IDs
  const idRegex = /\bid="([^"]+)"/g;
  const seen = new Set();
  const duplicates = [];
  let match;
  while ((match = idRegex.exec(html)) !== null) {
    if (seen.has(match[1])) duplicates.push(match[1]);
    seen.add(match[1]);
  }
  assert.deepEqual(duplicates, [], `index.html has duplicate IDs: ${duplicates.join(', ')}`);
});

test('dev_stack.js serves Map Picker, Match Detail, /matches, /match, /front/, and /maps/previews/ (.webp)', () => {
  const devStack = readText('scripts/dev_stack.js');
  for (const route of [
    "'.webp': 'image/webp'",
    "'/map_picker.css'",
    "'/map_picker.js'",
    "'/match_detail.css'",
    "'/match_detail.js'",
    "'/src/map_catalog.js'",
    "'/matches'",
    "'/match'",
    "'/maps/previews/'",
    "'/front/'",
  ]) {
    assert.ok(devStack.includes(route), `dev_stack.js must support ${route}`);
  }
});

test('main.js, preload.js, platform_bridge.js, and match_detail.js share compatible fetchMatchDetail & fetchDeathMap bridges', () => {
  const preloadJs = readText('preload.js');
  const mainJs = readText('main.js');
  const bridgeJs = readText('renderer/platform_bridge.js');
  const detailJs = readText('renderer/match_detail.js');

  assert.ok(preloadJs.includes("ipcRenderer.invoke('history:detail'"), 'preload.js exposes fetchMatchDetail');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('history:deaths'"), 'preload.js exposes fetchDeathMap');
  assert.ok(mainJs.includes("ipcMain.handle('history:detail'"), 'main.js registers history:detail IPC');
  assert.ok(mainJs.includes("ipcMain.handle('history:deaths'"), 'main.js registers history:deaths IPC');

  assert.ok(bridgeJs.includes('async fetchMatchDetail('), 'platform_bridge.js web bridge implements fetchMatchDetail');
  assert.ok(bridgeJs.includes('async fetchDeathMap('), 'platform_bridge.js web bridge implements fetchDeathMap');
  assert.ok(bridgeJs.includes('/maps/all'), 'platform_bridge.js web bridge queries /maps/all');
  assert.ok(mainJs.includes('/maps/all'), 'main.js listMaps queries /maps/all');

  assert.ok(detailJs.includes('opts.platform.fetchMatchDetail'), 'match_detail.js integrates platform.fetchMatchDetail');
  assert.ok(detailJs.includes('opts.platform.fetchDeathMap'), 'match_detail.js integrates platform.fetchDeathMap');
});

test('Lobby tiles and right-hand sidebar showcase use ONLY the 12 all-ant 3D renders with zero props', () => {
  const appJs = readText('renderer/app.js');

  const tileBlock = /const LOBBY_TILE_ART = \[([\s\S]*?)\];/.exec(appJs);
  assert.ok(tileBlock, 'LOBBY_TILE_ART array found in app.js');
  const tileFiles = Array.from(tileBlock[1].matchAll(/'([^']+\.png)'/g), (m) => m[1]);
  assert.deepEqual(tileFiles, EXPECTED_12_ALL_ANT_FILES, 'LOBBY_TILE_ART must match exact 12 all-ant filenames');
  assert.ok(!tileFiles.some((f) => f.startsWith('prop_')), 'LOBBY_TILE_ART must contain zero prop images');

  const showcaseBlock = /const SIDEBAR_ANT_SHOWCASE = \[([\s\S]*?)\];/.exec(appJs);
  assert.ok(showcaseBlock, 'SIDEBAR_ANT_SHOWCASE found in app.js');
  const showcaseFiles = Array.from(showcaseBlock[1].matchAll(/'([^']+\.png)'/g), (m) => m[1]);
  assert.ok(showcaseFiles.length >= 4, 'SIDEBAR_ANT_SHOWCASE must define multiple contrasting ant pairs');
  for (const f of showcaseFiles) {
    assert.ok(EXPECTED_12_ALL_ANT_FILES.includes(f), `Sidebar showcase references valid all-ant file ${f}`);
  }

  const artDir = path.join(REPO_ROOT, 'assets', 'ui_3d', 'lobby_art');
  if (fs.existsSync(artDir)) {
    const diskFiles = fs.readdirSync(artDir).filter((f) => f.endsWith('.png'));
    for (const f of EXPECTED_12_ALL_ANT_FILES) {
      assert.ok(diskFiles.includes(f), `assets/ui_3d/lobby_art/${f} must exist on disk`);
    }
    assert.deepEqual(
      diskFiles.filter((f) => f.startsWith('prop_')),
      [],
      'zero prop_*.png files may remain in assets/ui_3d/lobby_art/'
    );
  }

  // Also verify Map Maker iframe URL passes ?theme= alongside postMessage (#28)
  assert.match(appJs, /\/mapmaker\?theme=\$\{themeParam\}/, 'app.js must pass ?theme= when loading #mapMakerFrame');
});

test('Security & workspace policy: zero forbidden brand terms, zero XSS sinks, zero legacy orange', () => {
  const forbidden = ['m', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't'].join('');
  const forbiddenRe = new RegExp(forbidden, 'i');

  const jsFiles = [
    'main.js',
    'preload.js',
    'scripts/dev_stack.js',
    'src/map_catalog.js',
    'renderer/app.js',
    'renderer/map_picker.js',
    'renderer/match_detail.js',
    'renderer/match_history.js',
    'renderer/platform_bridge.js',
    'renderer/ui_modals.js',
  ];

  for (const rel of jsFiles) {
    const src = readText(rel);
    assert.ok(!forbiddenRe.test(src), `${rel} must not contain forbidden brand string`);
  }

  const rendererJsFiles = [
    'renderer/app.js',
    'renderer/map_picker.js',
    'renderer/match_detail.js',
    'renderer/match_history.js',
    'renderer/platform_bridge.js',
    'renderer/ui_modals.js',
  ];
  for (const rel of rendererJsFiles) {
    const src = readText(rel);
    assert.ok(!/\b(?:innerHTML|outerHTML|insertAdjacentHTML|document\.write)\b/.test(src), `${rel} must have zero HTML injection sinks`);
  }

  for (const cssRel of ['renderer/map_picker.css', 'renderer/match_detail.css', 'renderer/styles.css']) {
    const css = readText(cssRel);
    assert.ok(!forbiddenRe.test(css), `${cssRel} must not contain forbidden brand string`);
    assert.ok(!/#db4b13/i.test(css), `${cssRel} must not contain legacy #db4b13 orange`);
  }
});
