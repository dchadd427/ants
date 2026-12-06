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
    'href="chat_plus.css"',
    'src="../src/lobby_teams.js"',
    'src="../src/map_catalog.js"',
    'src="map_picker.js"',
    'src="match_detail.js"',
    'src="match_history.js"',
    'src="chat_plus.js"',
  ]) {
    assert.ok(html.includes(asset), `index.html must include ${asset}`);
  }

  assert.ok(html.indexOf('src="match_detail.js"') < html.indexOf('src="match_history.js"'), 'match_detail.js must load before match_history.js');
  assert.ok(html.indexOf('src="../src/map_catalog.js"') < html.indexOf('src="map_picker.js"'), 'map_catalog.js must load before map_picker.js');

  assert.ok(html.includes('id="mapPickerMount"'), 'index.html must mount AntsMapPicker via #mapPickerMount');
  assert.ok(html.includes('id="customTeamsBar"'), 'index.html must include #customTeamsBar');
  assert.ok(html.includes('id="lobbyReadySummaryPill"'), 'index.html must include #lobbyReadySummaryPill');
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
    "'/chat_plus.css'",
    "'/chat_plus.js'",
    "'/src/lobby_teams.js'",
    "'/src/map_catalog.js'",
    "ANTS_DEV_LISTEN_HOST || '0.0.0.0'",
    "'/matches'",
    "'/match'",
    "'/maps/files/'",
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
    'src/launch_args.js',
    'src/lobby_teams.js',
    'src/map_cache.js',
    'src/map_catalog.js',
    'renderer/app.js',
    'renderer/chat_plus.js',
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
    'renderer/chat_plus.js',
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

  for (const cssRel of ['renderer/chat_plus.css', 'renderer/map_picker.css', 'renderer/match_detail.css', 'renderer/styles.css']) {
    const css = readText(cssRel);
    assert.ok(!forbiddenRe.test(css), `${cssRel} must not contain forbidden brand string`);
    assert.ok(!/#db4b13/i.test(css), `${cssRel} must not contain legacy #db4b13 orange`);
  }
});

test('#63 & #64 & #66: Host colony color matrix, /hub/ws room_colors sync, 0xFFFF RTT filter, Custom Teams, and Ready Up', async () => {
  const appJs = readText('renderer/app.js');
  const bridgeJs = readText('renderer/platform_bridge.js');
  const devStackMod = require('../scripts/dev_stack');

  // #63: 4 classic presets + custom color button to the right + 8 curated swatches + native color input + Reset Preset + lobbyClient.move
  for (const hex of ['#22c55e', '#ef4444', '#3b82f6', '#3a3f4a']) {
    assert.ok(appJs.includes(hex), `app.js must define classic preset ${hex}`);
  }
  for (const hex of ['#9b59b6', '#06b6d4', '#f59e0b', '#ec4899', '#14b8a6', '#f97316', '#84cc16', '#cbd5e1']) {
    assert.ok(appJs.includes(hex), `app.js must define curated custom swatch ${hex}`);
  }
  assert.ok(appJs.includes('color-preset-btn'), 'app.js renders classic preset swatch buttons');
  assert.ok(appJs.includes('color-custom-btn'), 'app.js renders custom color button to the right of presets');
  assert.ok(appJs.includes("nativeInput.type = 'color'"), 'app.js includes full-spectrum native color input');
  assert.ok(appJs.includes('Reset Preset'), 'app.js includes Reset Preset button');
  assert.ok(appJs.includes('Host controls colony colors'), 'app.js shows read-only guest tooltip');
  assert.ok(appJs.includes('state.lobbyClient.move('), 'app.js wires host seat swap via lobbyClient.move');
  assert.ok(appJs.includes("t: 'room_colors'"), 'app.js broadcasts room_colors over /hub/ws');
  assert.ok(appJs.includes("t: 'room_colors_sync'"), 'app.js requests room_colors_sync on join');
  assert.ok(appJs.includes('teamColors:'), 'app.js forwards teamColors on launch paths');
  assert.ok(bridgeJs.includes('&team_colors='), 'platform_bridge.js appends &team_colors= to web /play launches');

  // #63: dev_stack.js sanitizeRoomColors strict validation
  assert.deepEqual(
    devStackMod.sanitizeRoomColors(['#9B59B6', 'nothex', '#06b6d4', '123456']),
    ['#9b59b6', '', '#06b6d4', '']
  );
  assert.equal(devStackMod.sanitizeRoomColors('bad'), null);

  // #63: Live /hub/ws room_colors scoping check (echoes to room peers ONLY, never leaks private rooms to outsiders)
  const http = require('node:http');
  const { WebSocket } = require('ws');
  const hub = devStackMod.createDevHub();
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;

  const connectClient = (user) =>
    new Promise((resolve, reject) => {
      const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws?user=${user}`);
      const msgs = [];
      ws.on('message', (d) => {
        try { msgs.push(JSON.parse(String(d))); } catch (_err) {}
      });
      ws.once('open', () => resolve({ ws, msgs }));
      ws.once('error', reject);
    });

  try {
    const host = await connectClient('HostAlice');
    const guest = await connectClient('GuestBob');
    const outsider = await connectClient('OutsiderEve');

    guest.ws.send(JSON.stringify({ t: 'room_colors_sync', room: 'p1-secret' }));
    await new Promise((r) => setTimeout(r, 40));

    host.ws.send(JSON.stringify({
      t: 'room_colors',
      room: 'p1-secret',
      colors: ['#9B59B6', 'evil<script>', '#06b6d4', ''],
    }));
    await new Promise((r) => setTimeout(r, 60));

    const guestColorMsg = guest.msgs.filter((m) => m.t === 'room_colors').pop();
    assert.ok(guestColorMsg, 'guest subscribed to room must receive room_colors');
    assert.deepEqual(guestColorMsg.colors, ['#9b59b6', '', '#06b6d4', '']);

    // Outsider in another room (or home) must NEVER receive p1-secret's room_colors
    const leakedToOutsider = outsider.msgs.some((m) => m.t === 'room_colors' && m.room === 'p1-secret');
    assert.equal(leakedToOutsider, false, 'room_colors must never leak to unrelated hub clients');

    // Late joiner syncing room gets stored colors
    const lateJoiner = await connectClient('LateCara');
    lateJoiner.ws.send(JSON.stringify({ t: 'room_colors_sync', room: 'p1-secret' }));
    await new Promise((r) => setTimeout(r, 50));
    const lateMsg = lateJoiner.msgs.filter((m) => m.t === 'room_colors').pop();
    assert.deepEqual(lateMsg && lateMsg.colors, ['#9b59b6', '', '#06b6d4', '']);

    host.ws.close();
    guest.ws.close();
    outsider.ws.close();
    lateJoiner.ws.close();
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }

  // #64: RTT 0xFFFF (65535) sentinel filtered cleanly while allowing 0 ms (<1 ms) + hub fallback + measuring label
  assert.match(appJs, /RTT_UNKNOWN_SENTINEL\s*=\s*0xffff/i, 'app.js defines RTT_UNKNOWN_SENTINEL = 0xffff');
  assert.match(appJs, /function normalizePingMs\(/, 'app.js defines normalizePingMs');
  assert.match(appJs, /raw >= RTT_UNKNOWN_SENTINEL \|\| raw > 9999/, 'normalizePingMs filters out 0xFFFF and >9999');
  assert.ok(appJs.includes("Ping: measuring..."), 'lobby seat rows show Ping: measuring... when unknown');
  assert.ok(appJs.includes('lookupHubPlayerPing('), 'lobby seat rows fall back to live /hub/ws ping');
  assert.ok(appJs.includes('rtt: normalizePingMs(slot.rtt)'), 'applyServerRoomToState uses normalizePingMs on slot.rtt');

  // Evaluate normalizePingMs semantics directly
  const normMatch = /function normalizePingMs\(raw\) \{[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(normMatch, 'extract normalizePingMs body');
  const normalizePingMs = new Function('RTT_UNKNOWN_SENTINEL', `${normMatch[0]}; return normalizePingMs;`)(0xffff);
  assert.equal(normalizePingMs(0xffff), null, '0xFFFF sentinel must map to null');
  assert.equal(normalizePingMs(65535), null, '65535 must map to null');
  assert.equal(normalizePingMs(10000), null, '>9999 must map to null');
  assert.equal(normalizePingMs(-1), null, 'negative ping must map to null');
  assert.equal(normalizePingMs(NaN), null, 'NaN must map to null');
  assert.equal(normalizePingMs(0), 0, 'valid 0 ms localhost ping must be preserved');
  assert.equal(normalizePingMs(42.4), 42, 'normal ping rounds cleanly');

  // #66: Public visibility recovery + Custom Teams + Prominent Ready Up controls
  assert.ok(appJs.includes('shouldForcePublicSync'), 'app.js uses shouldForcePublicSync for public lobby recovery');
  assert.ok(appJs.includes('seat-team-pill'), 'app.js renders per-seat team pills');
  assert.ok(appJs.includes('seat-ready-toggle-btn'), 'app.js renders inline guest READY UP button on seat row');
  assert.ok(appJs.includes('toggleGuestReady'), 'app.js wires guest ready toggle to setReady');
  assert.ok(appJs.includes('lobbyReadySummaryPill'), 'app.js updates Ready X / Y summary pill');
});

test('#77 & #85: Mobile responsive layout, slide-over Players drawer, safe-area 100dvh, and LAN origin support', () => {
  const html = readText('renderer/index.html');
  const stylesCss = readText('renderer/styles.css');
  const mapPickerCss = readText('renderer/map_picker.css');
  const matchDetailCss = readText('renderer/match_detail.css');
  const chatPlusCss = readText('renderer/chat_plus.css');
  const bridgeJs = readText('renderer/platform_bridge.js');
  const appJs = readText('renderer/app.js');

  // Mobile viewport & drawer controls in index.html
  assert.ok(html.includes('viewport-fit=cover'), 'index.html enables viewport-fit=cover for mobile safe areas');
  assert.ok(html.includes('id="btnMobilePlayers"'), 'index.html includes mobile Players drawer toggle');
  assert.ok(html.includes('id="mobileOnlineCount"'), 'index.html includes live mobile online counter');
  assert.ok(html.includes('id="mobileDrawerBackdrop"'), 'index.html includes mobile drawer backdrop');
  assert.ok(html.includes('id="btnCloseMobileSidebar"'), 'index.html includes mobile drawer close button');
  assert.ok(html.includes('id="historyPlayerFilterBar"'), 'index.html includes Match History player filter bar');
  assert.ok(html.includes('id="btnChatJumpLatest"'), 'index.html includes scroll-up jump button');
  assert.ok(html.includes('id="chatReplyBar"'), 'index.html includes reply quote bar');

  // Responsive breakpoints & safe-area layout rules
  assert.ok(stylesCss.includes('100dvh'), 'styles.css uses 100dvh for mobile browser chrome safety');
  assert.ok(stylesCss.includes('env(safe-area-inset-bottom'), 'styles.css respects bottom safe-area inset');
  assert.ok(stylesCss.includes('@media (max-width: 960px)'), 'styles.css defines <= 960px tablet/mobile drawer layout');
  assert.ok(stylesCss.includes('@media (max-width: 640px)'), 'styles.css defines <= 640px phone layout');
  assert.ok(stylesCss.includes('.sidebar.drawer-open'), 'styles.css styles slide-over Players drawer');

  assert.ok(mapPickerCss.includes('@media (max-width: 960px)'), 'map_picker.css defines mobile responsive rules');
  assert.ok(mapPickerCss.includes('overflow-x: auto'), 'map_picker.css makes filter chips horizontally scrollable on mobile');
  assert.ok(matchDetailCss.includes('@media (max-width: 640px)'), 'match_detail.css adapts match stats for phones');
  assert.ok(chatPlusCss.includes('@media (max-width: 640px)'), 'chat_plus.css clamps popups & menus on phones');

  // LAN origin support (RFC1918 private IPs + window.location.origin)
  assert.ok(bridgeJs.includes('root.location.origin'), 'platform_bridge.js uses window.location.origin for web server URLs');
  assert.ok(bridgeJs.includes('192\\.168\\.'), 'platform_bridge.js recognizes RFC1918 LAN dev hosts');
  assert.ok(appJs.includes('setMobilePlayersDrawer'), 'app.js wires mobile slide-over Players drawer');
});
