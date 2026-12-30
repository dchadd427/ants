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

test('QA #2 (MEDIUM) & Bundle Slimming: package.json keeps 6 official .LVL + web/front scripts/font and strips Community-Maps, mapmaker_atlas_3d, and duplicate preview_*.png', () => {
  const pkg = JSON.parse(readText('package.json'));
  const extras = pkg.build && Array.isArray(pkg.build.extraResources) ? pkg.build.extraResources : [];

  // 1. ../assets keeps 6 official .LVL + 640x640 map_previews_3d, while excluding unused mapmaker_atlas_3d (and retired assets/hud_art no longer exists)
  const assetsRes = extras.find((entry) => entry && entry.from === '../assets' && entry.to === 'assets');
  assert.ok(assetsRes, 'extraResources must include ../assets -> assets');
  assert.ok(Array.isArray(assetsRes.filter), 'assets extraResources must define filter array');
  assert.equal(fs.existsSync(path.join(REPO_ROOT, 'assets', 'hud_art')), false, 'retired assets/hud_art must be absent on disk');
  assert.ok(assetsRes.filter.includes('!ui_3d/mapmaker_atlas_3d/**'), 'assets filter must exclude unused mapmaker_atlas_3d');

  // 2. Community-Maps (534 maps + maps.json) must NOT be bundled (~15.6 MiB saved)
  const commRes = extras.find((entry) => entry && /Community-Maps/i.test(String(entry.from || '') + String(entry.to || '')));
  assert.equal(commRes, undefined, 'extraResources must NOT bundle Community-Maps');

  // 3. ../web/front keeps scripts + font only, excluding duplicate 300px preview_*.png (~0.6 MiB saved)
  const webFront = extras.find((entry) => entry && entry.from === '../web/front' && entry.to === 'web/front');
  assert.ok(webFront, 'extraResources must include ../web/front -> web/front');
  assert.ok(Array.isArray(webFront.filter), 'web/front extraResources must define filter array');
  for (const required of ['name_letters.js', 'lobby_net.js', 'LibreFranklin-Medium.ttf']) {
    assert.ok(webFront.filter.includes(required), `web/front filter must include ${required}`);
  }
  assert.equal(webFront.filter.includes('preview_*.png'), false, 'web/front filter must exclude duplicate preview_*.png');

  // 4. Verify the 6 official .LVL maps and required web/front files exist on disk
  for (const lvl of ['TINY.LVL', 'SMALL.LVL', 'MEDIUM.LVL', 'GAUNTLET.LVL', 'TREASURE.LVL', 'ISLANDS.LVL']) {
    assert.ok(fs.existsSync(path.join(REPO_ROOT, 'assets', 'maps', lvl)), `assets/maps/${lvl} must exist on disk`);
  }
  for (const file of ['name_letters.js', 'lobby_net.js', 'LibreFranklin-Medium.ttf']) {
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
  assert.match(mainJs, /\/mapmaker\*/, 'configureMapMakerEmbedHeaders must scope /mapmaker*');
  assert.match(mainJs, /\/hub\/img\/\*/, 'configureMapMakerEmbedHeaders must scope /hub/img/* in the same single listener');
  assert.match(mainJs, /\$\{serverOrigin\}\/hub\/pic\/\*/, 'configureMapMakerEmbedHeaders must scope /hub/pic/* in the same single listener');
  assert.match(mainJs, /\$\{httpOrigin\}\/hub\/pic\/\*/, 'configureDesktopGameWsHeaders must scope /hub/pic/* in the same single listener');
  assert.match(mainJs, /types:\s*\['subFrame',\s*'image',\s*'xhr'\]/, 'combined onHeadersReceived must scope strictly to subFrame, image, xhr');
  assert.match(mainJs, /configureMapMakerEmbedHeaders\(\);/, 'configureMapMakerEmbedHeaders must be invoked on startup');
});

test('index.html loads Map Picker & Match Detail modules, preserves 32 px cursor placeholder, and has unique DOM IDs', () => {
  const html = readText('renderer/index.html');

  for (const asset of [
    'href="map_picker.css"',
    'href="match_detail.css"',
    'href="chat_plus.css"',
    'href="chat_images.css"',
    'src="../src/lobby_teams.js"',
    'src="../src/map_catalog.js"',
    'src="map_picker.js"',
    'src="match_detail.js"',
    'src="match_history.js"',
    'src="chat_images.js"',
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
    "'/chat_images.css'",
    "'/chat_images.js'",
    "'/name_sheet.js'",
    "'/src/lobby_teams.js'",
    "'/src/map_catalog.js'",
    "ANTS_DEV_LISTEN_HOST || '127.0.0.1'",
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
  assert.ok(preloadJs.includes("ipcRenderer.invoke('maps:cacheThumb'"), 'preload.js exposes cacheMapThumb');
  assert.ok(preloadJs.includes("ipcRenderer.on('maps:updated'"), 'preload.js exposes onMapsUpdated');
  assert.ok(mainJs.includes("ipcMain.handle('history:detail'"), 'main.js registers history:detail IPC');
  assert.ok(mainJs.includes("ipcMain.handle('history:deaths'"), 'main.js registers history:deaths IPC');
  assert.ok(mainJs.includes("ipcMain.handle('maps:cacheThumb'"), 'main.js registers maps:cacheThumb IPC');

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

  // Also verify Map Maker iframe URL passes ?embed=1&theme= alongside postMessage (#28, Track 17)
  assert.match(appJs, /\/mapmaker\?embed=1&theme=\$\{themeParam\}/, 'app.js must pass ?embed=1&theme= when loading #mapMakerFrame');
});

test('Security & workspace policy: zero forbidden brand terms, zero XSS sinks, zero legacy orange', () => {
  const forbidden = ['m', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't'].join('');
  const forbiddenRe = new RegExp(forbidden, 'i');

  const jsFiles = [
    'main.js',
    'preload.js',
    'scripts/dev_stack.js',
    'src/launch_args.js',
    'src/server_policy.js',
    'src/lobby_teams.js',
    'src/map_cache.js',
    'src/map_catalog_cache.js',
    'src/map_catalog.js',
    'renderer/app.js',
    'renderer/chat_images.js',
    'renderer/chat_plus.js',
    'renderer/map_picker.js',
    'renderer/match_detail.js',
    'renderer/match_history.js',
    'renderer/name_sheet.js',
    'renderer/platform_bridge.js',
    'renderer/ui_modals.js',
  ];

  for (const rel of jsFiles) {
    const src = readText(rel);
    assert.ok(!forbiddenRe.test(src), `${rel} must not contain forbidden brand string`);
  }

  const rendererJsFiles = [
    'renderer/app.js',
    'renderer/chat_images.js',
    'renderer/chat_plus.js',
    'renderer/map_picker.js',
    'renderer/match_detail.js',
    'renderer/match_history.js',
    'renderer/name_sheet.js',
    'renderer/platform_bridge.js',
    'renderer/ui_modals.js',
  ];
  for (const rel of rendererJsFiles) {
    const src = readText(rel);
    assert.ok(!/\b(?:innerHTML|outerHTML|insertAdjacentHTML|document\.write)\b/.test(src), `${rel} must have zero HTML injection sinks`);
  }

  for (const cssRel of ['renderer/chat_images.css', 'renderer/chat_plus.css', 'renderer/map_picker.css', 'renderer/match_detail.css', 'renderer/styles.css']) {
    const css = readText(cssRel);
    assert.ok(!forbiddenRe.test(css), `${cssRel} must not contain forbidden brand string`);
    assert.ok(!/#db4b13/i.test(css), `${cssRel} must not contain legacy #db4b13 orange`);
  }
});

test('#63 & #64 & #66: Host colony color matrix, /hub/ws room_colors sync, 0xFFFF RTT filter, Custom Teams, and Ready Up', async () => {
  const appJs = readText('renderer/app.js');
  const bridgeJs = readText('renderer/platform_bridge.js');
  const devStackMod = require('../scripts/dev_stack');

  // #63: 4 classic presets + custom color button to the right + 8 curated swatches + native color input + Reset to classic + lobbyClient.move
  for (const hex of ['#22c55e', '#ef4444', '#3b82f6', '#3a3f4a']) {
    assert.ok(appJs.includes(hex), `app.js must define classic preset ${hex}`);
  }
  for (const hex of ['#9b59b6', '#06b6d4', '#f59e0b', '#ec4899', '#14b8a6', '#f97316', '#84cc16', '#cbd5e1']) {
    assert.ok(appJs.includes(hex), `app.js must define curated custom swatch ${hex}`);
  }
  assert.ok(appJs.includes('color-preset-btn'), 'app.js renders classic preset swatch buttons');
  assert.ok(appJs.includes('color-custom-btn'), 'app.js renders custom color button to the right of presets');
  assert.ok(appJs.includes("nativeInput.type = 'color'"), 'app.js includes full-spectrum native color input');
  assert.ok(appJs.includes('Reset to ${meta.shortName}'), 'app.js includes Reset to classic color button');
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
      const token = hub.issueSessionToken(user);
      const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
        headers: { Authorization: `Bearer ${token}` },
      });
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

  // Prod Hub wire schema fixes, locked guest Hub composer, and Electron --name-pass wiring
  assert.ok(appJs.includes("h.who || h.name || 'Player'"), 'app.js history reads prod msg.who || msg.name');
  assert.ok(appJs.includes("msg.who || msg.name || 'Player'"), 'app.js lines read prod msg.who || msg.name');
  assert.ok(appJs.includes("typeof msg.n === 'number'"), 'app.js online handler reads prod msg.n');
  assert.ok(appJs.includes("msg.t === 'who'"), 'app.js handles prod t:who presence snapshots/diffs');
  assert.ok(appJs.includes("sendCustomPresence({ at: 'look' }"), 'app.js sends valid prod at:look instead of at:home');
  assert.ok(!appJs.includes('?user=${encodeURIComponent(state.devUser)}'), 'app.js no longer passes ?user= query spoof');
  assert.ok(appJs.includes('globalChatAuthLock') && appJs.includes('Sign in to chat'), 'app.js visibly locks Hub chat for unauthenticated guests');
  const mainJs = readText('main.js');
  assert.ok(mainJs.includes('fetchHubPlayIdentity') && mainJs.includes('opts.namePass'), 'main.js fetches /hub/me play.pass for online launches');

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

test('Compact Zero-Scroll Lobby, Click-to-Open / Auto-Close Map Picker Modal, and START GAME offline unlock', () => {
  const html = readText('renderer/index.html');
  const stylesCss = readText('renderer/styles.css');
  const appJs = readText('renderer/app.js');
  const mainJs = readText('main.js');

  // Compact Selected Map Card + Click-to-Open Map Picker Modal in index.html
  for (const id of [
    'lobbySelectedMapCard',
    'lobbySelectedMapImg',
    'lobbySelectedMapTitle',
    'btnOpenMapPicker',
    'btnQuickRandomMap',
    'lobbyMapGuestHint',
    'mapPickerModal',
    'btnCloseMapPicker',
    'mapPickerMount',
    'mapCatalogCountBadge',
  ]) {
    assert.ok(html.includes(`id="${id}"`), `index.html must define #${id}`);
  }

  // #mapPickerModal must be collapsed/hidden by default (native <dialog> without open attribute)
  const dialogTagMatch = /<dialog\b[^>]*id="mapPickerModal"[^>]*>/i.exec(html);
  assert.ok(dialogTagMatch, 'index.html must define <dialog id="mapPickerModal">');
  assert.ok(!/\bopen\b/i.test(dialogTagMatch[0]), '#mapPickerModal must be closed/collapsed by default');
  assert.match(dialogTagMatch[0], /closedby="any"/i, '#mapPickerModal must enable light-dismiss via closedby="any"');

  // Compact layout & modal CSS rules
  assert.ok(stylesCss.includes('.lobby-grid'), 'styles.css styles compact .lobby-grid');
  assert.ok(stylesCss.includes('@container (min-width: 550px)'), 'styles.css adapts seats to 2x2 and rules to 4-col on desktop');
  assert.ok(stylesCss.includes('width: min(1060px, 94vw);'), 'styles.css sizes map picker modal spaciously');
  assert.ok(stylesCss.includes('height: min(760px, 88vh);'), 'styles.css bounds map picker modal height');
  assert.ok(stylesCss.includes('overscroll-behavior: contain'), 'styles.css prevents scroll chaining under modal dialog');

  // Auto-close on map selection + Safari light-dismiss fallback + START GAME offline unlock in app.js
  const pickerCreateBlock = /function ensureMapPicker\(\) \{[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(pickerCreateBlock, 'ensureMapPicker function found in app.js');
  assert.ok(pickerCreateBlock[0].includes('closeMapPickerModal()'), 'Selecting a map inside AntsMapPicker must auto-close #mapPickerModal');
  assert.ok(pickerCreateBlock[0].includes('renderSelectedMapCard()'), 'Selecting a map must immediately update #lobbySelectedMapCard');
  assert.ok(pickerCreateBlock[0].includes('getFallbackImageSrc:'), 'AntsMapPicker must wire 2D fallback image resolver');
  assert.ok(appJs.includes('openMapPickerModal'), 'app.js implements openMapPickerModal');
  assert.ok(appJs.includes('pickQuickRandomMap'), 'app.js implements quick random map button');
  assert.ok(appJs.includes("'closedBy' in HTMLDialogElement.prototype"), 'app.js includes Safari fallback for dialog closedby');

  // Preserve START GAME offline unlock fix in app.js + configureDesktopGameWsHeaders in main.js
  assert.ok(appJs.includes('connectUnlockTimer'), 'app.js preserves connectUnlockTimer unlock guard for START GAME');
  assert.match(
    appJs,
    /st === ['"]offline['"][\s\S]{0,200}state\.lobby\.connecting = false/,
    'app.js clears state.lobby.connecting on offline status so START GAME stays unlocked'
  );
  assert.match(mainJs, /function configureDesktopGameWsHeaders\(/, 'main.js preserves configureDesktopGameWsHeaders()');
  assert.match(mainJs, /configureDesktopGameWsHeaders\(\);/, 'main.js invokes configureDesktopGameWsHeaders() on startup');
});

test('On-demand cached 3D map previews (/maps/previews_3d/) in dev_stack.js, main.js, platform_bridge.js, app.js, and map_picker.js', async () => {
  const os = require('node:os');
  const devStackSrc = readText('scripts/dev_stack.js');
  const mainJs = readText('main.js');
  const bridgeJs = readText('renderer/platform_bridge.js');
  const appJs = readText('renderer/app.js') + '\n' + readText('renderer/profile_images.js');
  const devStackMod = require('../scripts/dev_stack');

  // Route & cleanup wiring checks
  const idx3d = devStackSrc.indexOf("p.startsWith('/maps/previews_3d/')");
  const idxProxy = devStackSrc.indexOf("p === '/maps' || p.startsWith('/maps/')");
  assert.ok(idx3d > 0 && idxProxy > idx3d, 'dev_stack.js must handle /maps/previews_3d/ before /maps/ proxy');
  assert.ok(devStackSrc.includes('closePreviewCache3D();'), 'dev_stack.js cleans up preview cache worker on shutdown()');
  assert.ok(mainJs.includes('function resolveMapPreviewPath('), 'main.js defines resolveMapPreviewPath');
  assert.ok(mainJs.includes("'map_previews_3d'"), 'main.js checks assets/ui_3d/map_previews_3d first');
  assert.ok(bridgeJs.includes('/maps/previews_3d/'), 'platform_bridge.js prefers /maps/previews_3d/');
  assert.ok(appJs.includes('/maps/previews_3d/'), 'app.js prefers /maps/previews_3d/');
  assert.ok(appJs.includes('toFallbackImageSrc'), 'app.js defines legacy 2D fallback resolver');

  // Exercise servePreview3DRequest directly (traversal rejection, static official serve, on-demand cache, clean 404 fallback)
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-prev3d-test-'));
  const official3DDir = path.join(tmpDir, 'official3d');
  const renderedDir = path.join(tmpDir, 'cache');
  fs.mkdirSync(official3DDir, { recursive: true });
  fs.mkdirSync(renderedDir, { recursive: true });

  const fakeOfficialPng = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3]);
  const fakeCommunityPng = Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 4, 5, 6, 7]);
  fs.writeFileSync(path.join(official3DDir, 'preview_treasure.png'), fakeOfficialPng);
  const renderedPath = path.join(renderedDir, 'CustomArena.png');
  fs.writeFileSync(renderedPath, fakeCommunityPng);

  const makeMockRes = () => {
    const out = { status: 0, headers: {}, body: null };
    return {
      out,
      setHeader(k, v) { out.headers[k.toLowerCase()] = v; },
      writeHead(code, hdrs) {
        out.status = code;
        if (hdrs) {
          for (const [k, v] of Object.entries(hdrs)) out.headers[k.toLowerCase()] = v;
        }
      },
      end(data) { out.body = data === undefined ? null : Buffer.isBuffer(data) ? data : Buffer.from(String(data)); },
    };
  };

  try {
    // 1. Path traversal rejected with 404 + no-store
    const rTrav = makeMockRes();
    await devStackMod.servePreview3DRequest({ method: 'GET', headers: {} }, rTrav, '..%2Fsecret.png', {
      official3DDir,
      previewCache: { async getOrRenderPreview() { throw new Error('must not be called'); } },
    });
    assert.equal(rTrav.out.status, 404);
    assert.equal(rTrav.out.headers['cache-control'], 'no-store');

    // 2. Official static 3D PNG served directly with immutable Cache-Control
    const rOff = makeMockRes();
    await devStackMod.servePreview3DRequest({ method: 'GET', headers: {} }, rOff, 'TREASURE.LVL', {
      official3DDir,
      previewCache: { async getOrRenderPreview() { throw new Error('must not call renderer for official pre-rendered PNG'); } },
    });
    assert.equal(rOff.out.status, 200);
    assert.equal(rOff.out.headers['content-type'], 'image/png');
    assert.equal(rOff.out.headers['cache-control'], 'public, max-age=31536000, immutable');
    assert.deepEqual(rOff.out.body, fakeOfficialPng);

    // 3. Community map calls previewCache.getOrRenderPreview and serves immutable PNG
    const seenCalls = [];
    const rComm = makeMockRes();
    await devStackMod.servePreview3DRequest({ method: 'GET', headers: {} }, rComm, 'CustomArena.lvl', {
      official3DDir,
      previewCache: {
        async getOrRenderPreview(name) {
          seenCalls.push(name);
          return { ok: true, filePath: renderedPath, cached: false, contentType: 'image/png' };
        },
      },
    });
    assert.deepEqual(seenCalls, ['CustomArena.lvl']);
    assert.equal(rComm.out.status, 200);
    assert.equal(rComm.out.headers['cache-control'], 'public, max-age=31536000, immutable');
    assert.deepEqual(rComm.out.body, fakeCommunityPng);

    // 4. Failed render cleanly returns 404 + no-store (never immutable)
    const rFail = makeMockRes();
    await devStackMod.servePreview3DRequest({ method: 'GET', headers: {} }, rFail, 'MissingMap.lvl', {
      official3DDir,
      previewCache: { async getOrRenderPreview() { return { ok: false }; } },
    });
    assert.equal(rFail.out.status, 404);
    assert.equal(rFail.out.headers['cache-control'], 'no-store');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }

  // Exercise AntsMapPicker 3D -> 2D -> initials automatic <img onerror> fallback chain
  const MapPicker = require('../renderer/map_picker');
  const mockListeners = [];
  class MiniNode {
    constructor(tag, doc) {
      this.tagName = String(tag || 'DIV').toUpperCase();
      this.ownerDocument = doc;
      this.childNodes = [];
      this.parentNode = null;
      this.dataset = {};
      this.listeners = {};
      this.textContent = '';
      this.className = '';
      this.src = '';
      this.classList = {
        set: new Set(),
        add(...ns) { ns.forEach((n) => n && this.set.add(n)); },
        remove(...ns) { ns.forEach((n) => this.set.delete(n)); },
        toggle(n, f) { const on = f !== undefined ? Boolean(f) : !this.set.has(n); if (on) this.set.add(n); else this.set.delete(n); return on; },
        contains(n) { return this.set.has(n); },
      };
    }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(c) {
      if (c.tagName === '#FRAGMENT') { c.childNodes.slice().forEach((n) => this.appendChild(n)); c.childNodes = []; return c; }
      c.parentNode = this; this.childNodes.push(c); return c;
    }
    removeChild(c) { const i = this.childNodes.indexOf(c); if (i !== -1) { this.childNodes.splice(i, 1); c.parentNode = null; } return c; }
    replaceChild(n, o) { const i = this.childNodes.indexOf(o); if (i !== -1) { this.childNodes[i] = n; n.parentNode = this; o.parentNode = null; } return o; }
    setAttribute() {}
    removeAttribute() {}
    addEventListener(t, fn) { (this.listeners[t] = this.listeners[t] || []).push(fn); mockListeners.push([this, t, fn]); }
    removeEventListener() {}
    findAll(pred, out = []) { if (pred(this)) out.push(this); this.childNodes.forEach((c) => c.findAll(pred, out)); return out; }
  }
  const doc = {
    createElement(t) { return new MiniNode(t, doc); },
    createElementNS(_ns, t) { return new MiniNode(t, doc); },
    createDocumentFragment() { return new MiniNode('#FRAGMENT', doc); },
  };
  const mount = doc.createElement('div');
  const picker = MapPicker.create({
    container: mount,
    getImageSrc: (m) => `http://127.0.0.1:8080/maps/previews_3d/${encodeURIComponent(m.file)}`,
    getFallbackImageSrc: (m) => m.thumb,
  });
  picker.setMaps([{ file: 'TestMap.lvl', width: 40, height: 40, thumb: 'http://127.0.0.1:8080/maps/previews/TestMap.webp' }]);
  const cardImgs = mount.findAll((n) => n.tagName === 'IMG' && n.className === 'amp-card-img');
  assert.equal(cardImgs.length, 1);
  assert.equal(cardImgs[0].src, 'http://127.0.0.1:8080/maps/previews_3d/TestMap.lvl');
  // First error falls back to 2D thumb
  cardImgs[0].listeners.error.forEach((fn) => fn());
  assert.equal(cardImgs[0].src, 'http://127.0.0.1:8080/maps/previews/TestMap.webp');
  assert.ok(cardImgs[0].parentNode, 'img stays mounted after switching to 2D fallback');
  // Second error falls back to stylized initials tile
  cardImgs[0].listeners.error.forEach((fn) => fn());
  assert.equal(cardImgs[0].parentNode, null, 'img replaced with initials fallback after both 3D and 2D fail');
  picker.destroy();
});

test('Custom colony colors dynamically update seat & team labels instead of classic Red/Blue/Black Colony', () => {
  const appJs = readText('renderer/app.js');

  assert.match(appJs, /function describeColorName\(hex\)/, 'app.js defines describeColorName');
  assert.match(appJs, /function getSeatColorShortName\(seatIdx\)/, 'app.js defines getSeatColorShortName');
  assert.match(appJs, /function getSeatColonyName\(seatIdx\)/, 'app.js defines getSeatColonyName');
  assert.ok(appJs.includes("el('span', 'seat-colony-name', getSeatColonyName(idx))"), 'renderSeatCards uses dynamic getSeatColonyName(idx)');
  assert.ok(appJs.includes('colonyNameEl.textContent = getSeatColonyName(idx)'), 'applySeatCardAccentStyle live-updates .seat-colony-name');
  assert.ok(appJs.includes('SEAT_META.map((_, i) => getSeatColorShortName(i))'), 'renderCustomTeamsBar uses dynamic custom color names');
  assert.ok(appJs.includes('popTitle.textContent = `${dynamicName} Color`'), 'color popover title dynamically updates with custom color name');

  const sanitizeMatch = /function sanitizeCustomColorHex\(raw\) \{[\s\S]*?\n  \}/.exec(appJs);
  const describeMatch = /function describeColorName\(hex\) \{[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(sanitizeMatch && describeMatch, 'extract sanitizeCustomColorHex and describeColorName');
  const describeColorName = new Function(`${sanitizeMatch[0]}\n${describeMatch[0]}\nreturn describeColorName;`)();

  // Verify all 8 curated custom swatches map to accurate human color names (never stale classic names)
  const expectedSwatches = [
    ['#9b59b6', 'Purple'],
    ['#06b6d4', 'Cyan'],
    ['#f59e0b', 'Gold'],
    ['#ec4899', 'Pink'],
    ['#14b8a6', 'Teal'],
    ['#f97316', 'Orange'],
    ['#84cc16', 'Lime'],
    ['#cbd5e1', 'Silver'],
  ];
  for (const [hex, expected] of expectedSwatches) {
    assert.equal(describeColorName(hex), expected, `${hex} must resolve to ${expected}`);
  }

  // Verify additional HSL buckets (achromatic, brown, crimson, mint, blue, indigo, violet, magenta, yellow)
  assert.equal(describeColorName('#000000'), 'Black');
  assert.equal(describeColorName('#2b2b2b'), 'Charcoal');
  assert.equal(describeColorName('#808080'), 'Gray');
  assert.equal(describeColorName('#ffffff'), 'White');
  assert.equal(describeColorName('#5c3a21'), 'Brown');
  assert.equal(describeColorName('#8b0000'), 'Crimson');
  assert.equal(describeColorName('#98ff98'), 'Mint');
  assert.equal(describeColorName('#1d4ed8'), 'Blue');
  assert.equal(describeColorName('#5b21b6'), 'Indigo');
  assert.equal(describeColorName('#d8b4fe'), 'Violet');
  assert.equal(describeColorName('#ff00ff'), 'Magenta');
  assert.equal(describeColorName('#facc15'), 'Gold');
  assert.equal(describeColorName('#ffff00'), 'Yellow');
});

test('Mobile 3-tab bottom bar (#mobileBottomTabs) & single-pane phone layout (<= 768px / <= 500px height)', () => {
  const html = readText('renderer/index.html');
  const stylesCss = readText('renderer/styles.css');
  const appJs = readText('renderer/app.js') + '\n' + readText('renderer/mobile_navigation.js');

  // 1. Markup: #mobileBottomTabs with 3 equal tabs, dynamic games label, unread chat badge, live players count badge
  for (const snippet of [
    'id="mobileBottomTabs"',
    'role="tablist"',
    'id="mobileTabGames"',
    'data-mobile-tab="games"',
    'id="mobileTabGamesLabel"',
    'id="mobileTabChat"',
    'data-mobile-tab="chat"',
    'id="mobileTabChatBadge"',
    'id="mobileTabPlayers"',
    'data-mobile-tab="players"',
    'id="mobileTabPlayersBadge"',
  ]) {
    assert.ok(html.includes(snippet), `index.html must include ${snippet}`);
  }

  // 2. CSS: hidden on desktop, single-pane switching on <= 768px or <= 500px height, safe-area inset, >= 48px targets, zero overlap wrapping
  assert.match(stylesCss, /\.mobile-tab-bar\s*\{\s*display:\s*none;/, 'mobile bottom tab bar must stay hidden on desktop');
  assert.ok(stylesCss.includes('@media (max-width: 768px), (max-height: 500px)'), 'styles.css defines beta-style phone & landscape breakpoint');
  assert.ok(stylesCss.includes('body[data-mobile-tab="chat"] #chatFull'), 'styles.css expands #chatFull full-height when Chat tab active');
  assert.ok(stylesCss.includes('body[data-mobile-tab="players"] #rightSidebar'), 'styles.css shows #rightSidebar full-height when Players tab active');
  assert.ok(stylesCss.includes('body:not([data-mobile-tab="chat"]):not([data-mobile-tab="players"]) #chatFull'), 'styles.css hides chat & sidebar when Games tab active');
  assert.ok(stylesCss.includes('min-height: 48px;'), 'styles.css enforces >= 48px touch target height on mobile bottom tabs');
  assert.ok(stylesCss.includes('max(6px, env(safe-area-inset-bottom'), 'styles.css pads mobile bottom bar above safe-area inset');
  assert.ok(stylesCss.includes('.mobile-tab-bar {'), 'styles.css styles .mobile-tab-bar');
  assert.ok(stylesCss.includes('@media (max-height: 500px)'), 'styles.css compacts top & bottom bars on landscape phones');

  // 3. JS: setMobileTab, dynamic Games/Room/History/Maps label, unread chat counter + reset, players badge sync
  assert.match(appJs, /function isMobileTabMode\(/, 'app.js defines isMobileTabMode()');
  assert.match(appJs, /function updateMobileTabLabels\(/, 'app.js defines updateMobileTabLabels()');
  assert.match(appJs, /function updateMobileTabBadges\(/, 'app.js defines updateMobileTabBadges()');
  assert.match(appJs, /function setMobileTab\(tab\)/, 'app.js defines setMobileTab(tab)');
  assert.ok(appJs.includes('document.body.dataset.mobileTab = next;'), 'setMobileTab syncs document.body.dataset.mobileTab');
  assert.ok(appJs.includes("lbl.textContent = 'Room'"), 'mobile Games tab switches label to Room inside lobby');
  assert.ok(appJs.includes("lbl.textContent = 'History'"), 'mobile Games tab switches label to History inside match history');
  assert.ok(appJs.includes("lbl.textContent = 'Maps'"), 'mobile Games tab switches label to Maps inside map maker');
  assert.ok(appJs.includes('state.mobileChatUnread++'), 'incoming chat increments mobile unread counter when not on chat tab');
  assert.ok(appJs.includes('state.mobileChatUnread = 0;'), 'tapping Chat tab resets mobile unread counter to 0');
  assert.ok(appJs.includes("const mobBottomTabs = $('mobileBottomTabs');"), 'wireEvents binds click handlers on #mobileBottomTabs');
});

test('Track 12: Lobby FFA|Teams toggle hides/shows Team 1/2 rows, enforces strict 2/2 lock visual, and live-syncs custom colony colors', () => {
  const vm = require('node:vm');
  const html = readText('renderer/index.html');
  const stylesCss = readText('renderer/styles.css');
  const appJs = readText('renderer/app.js');
  const lobbyTeams = require('../src/lobby_teams');

  // 1. Markup: 2-button FFA (left) | Teams (right) toggle replaces Clear/FFA pill, and #customTeamsBar starts hidden
  const ffaIdx = html.indexOf('id="btnLobbyTeamsFfa"');
  const teamsIdx = html.indexOf('id="btnLobbyTeamsOn"');
  assert.ok(html.includes('id="lobbyTeamsToggle"'), 'index.html must include #lobbyTeamsToggle');
  assert.ok(ffaIdx > 0 && teamsIdx > ffaIdx, 'FFA button must appear to the left of Teams button');
  assert.equal(html.includes('id="btnLobbyTeamsClear"'), false, 'legacy Clear / FFA button must be removed');
  assert.equal(html.includes('id="lobbyTeamsModePill"'), false, 'legacy teams mode pill must be removed');
  assert.match(html, /id="customTeamsBar"[^>]*class="[^"]*\bhidden\b/, '#customTeamsBar must start hidden in default FFA mode');

  // 2. CSS: segmented FFA|Teams toggle, locked 2/2 swatch visual, Max 2 per team hint, and active summary bar
  for (const rule of ['.teams-mode-toggle', '.teams-toggle-btn.active', '.team-swatch-btn.is-locked', '.team-row-limit-hint', '.custom-teams-summary-bar.is-active']) {
    assert.ok(stylesCss.includes(rule), `styles.css must style ${rule}`);
  }

  // 3. Behavioral execution of real app.js team toggle + swatch renderer on a simulated DOM
  class SimNode {
    constructor(tag) {
      this.tagName = String(tag || 'DIV').toUpperCase();
      this.childNodes = [];
      this.parentNode = null;
      this.dataset = {};
      this.attributes = {};
      this.style = {};
      this.listeners = {};
      this.disabled = false;
      this.title = '';
      this.textContent = '';
      this._classes = new Set();
      this.classList = {
        add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
        remove: (...ns) => ns.forEach((n) => this._classes.delete(n)),
        toggle: (n, force) => {
          const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
          if (on) this._classes.add(n);
          else this._classes.delete(n);
          return on;
        },
        contains: (n) => this._classes.has(n),
      };
    }
    set className(v) {
      this._classes = new Set(String(v || '').split(/\s+/).filter(Boolean));
    }
    get className() {
      return Array.from(this._classes).join(' ');
    }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(child) { child.parentNode = this; this.childNodes.push(child); return child; }
    removeChild(child) {
      const i = this.childNodes.indexOf(child);
      if (i >= 0) { this.childNodes.splice(i, 1); child.parentNode = null; }
      return child;
    }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    click() {
      if (this.disabled) return;
      (this.listeners.click || []).forEach((fn) => fn({ target: this }));
    }
    findAll(pred, out = []) {
      if (pred(this)) out.push(this);
      for (const c of this.childNodes) c.findAll(pred, out);
      return out;
    }
  }

  const fnSnippets = [
    /function sanitizeCustomColorHex\(raw\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function describeColorName\(hex\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getSeatColorShortName\(seatIdx\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function isLightHexColor\(hex\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getSeatColorInitial\(seatIdx\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function createCheckIconSvg\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function createLockIconSvg\(cls\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function maskLobbySeatTeams\(activeSeats\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function setLobbyTeamsMode\(mode\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function renderCustomTeamsBar\(\) \{[\s\S]*?\n  \}/.exec(appJs),
  ];
  assert.ok(fnSnippets.every(Boolean), 'app.js must define all Track 12 lobby teams helper and render functions');

  const ids = {
    btnLobbyTeamsFfa: new SimNode('button'),
    btnLobbyTeamsOn: new SimNode('button'),
    customTeamsBar: new SimNode('div'),
    customTeamsSwatches: new SimNode('div'),
    customTeamsSummary: new SimNode('div'),
  };
  ids.customTeamsBar.classList.add('hidden');

  const pushedPlans = [];
  const state = {
    lobby: {
      connected: true,
      isLeader: true,
      starting: false,
      seatTeams: 0,
      teamsExpanded: false,
      seats: [{ role: 'you' }, { role: 'bot-hard' }, { role: 'bot-hard' }, { role: 'bot-hard' }],
      customColors: ['#9b59b6', '#ff9977', '', ''],
    },
  };
  const sandbox = {
    window: { AntsLobbyTeams: lobbyTeams },
    document: {
      createElement: (t) => new SimNode(t),
      createElementNS: (_ns, t) => new SimNode(t),
    },
    $: (id) => ids[id] || null,
    el: (tag, cls, text) => {
      const n = new SimNode(tag);
      if (cls) n.className = cls;
      if (text !== undefined && text !== null) n.textContent = String(text);
      return n;
    },
    clearNode: (n) => { while (n.firstChild) n.removeChild(n.firstChild); },
    SEAT_META: [
      { index: 0, name: 'Green Colony', shortName: 'Green', cls: 'green', swatch: 'g', hex: '#22c55e' },
      { index: 1, name: 'Red Colony', shortName: 'Red', cls: 'red', swatch: 'r', hex: '#ef4444' },
      { index: 2, name: 'Blue Colony', shortName: 'Blue', cls: 'blue', swatch: 'b', hex: '#3b82f6' },
      { index: 3, name: 'Black Colony', shortName: 'Black', cls: 'black', swatch: 'k', hex: '#3a3f4a' },
    ],
    state,
    getTeamsApi: () => lobbyTeams,
    getActiveSeatIndices: () => lobbyTeams.activeSeatsFromSeats(state.lobby.seats),
    pushLobbyPlan: (patch) => { pushedPlans.push({ ...patch }); return true; },
    renderSeatCards: () => {},
    updateLaunchSummary: () => {},
    showToast: () => {},
  };
  vm.runInNewContext(`${fnSnippets.map((m) => m[0]).join('\n')}\nthis.api = { setLobbyTeamsMode, renderCustomTeamsBar };`, sandbox);

  // Default FFA: #customTeamsBar is hidden, FFA button active, Teams button inactive
  sandbox.api.renderCustomTeamsBar();
  assert.equal(ids.customTeamsBar.classList.contains('hidden'), true, 'Team 1/2 bar must be hidden in default FFA mode');
  assert.equal(ids.btnLobbyTeamsFfa.classList.contains('active'), true);
  assert.equal(ids.btnLobbyTeamsOn.classList.contains('active'), false);

  // Clicking Teams expands Team 1 & Team 2 rows with custom Purple & Coral swatch backgrounds
  sandbox.api.setLobbyTeamsMode('teams');
  assert.equal(state.lobby.teamsExpanded, true);
  assert.equal(ids.customTeamsBar.classList.contains('hidden'), false, 'Team 1/2 bar must show when Teams clicked');
  assert.equal(ids.btnLobbyTeamsOn.classList.contains('active'), true);
  assert.equal(ids.btnLobbyTeamsFfa.classList.contains('active'), false);

  let team1Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  const team2Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '2');
  assert.equal(team1Swatches.length, 4);
  assert.deepEqual(
    team1Swatches.map((n) => n.dataset.seat),
    ['0', '3', '1', '2'],
    'Team 1 swatches must be ordered Green (0), Black (3), Red (1), Blue (2)'
  );
  assert.deepEqual(
    team2Swatches.map((n) => n.dataset.seat),
    ['0', '3', '1', '2'],
    'Team 2 swatches must be ordered Green (0), Black (3), Red (1), Blue (2)'
  );
  const bySeat = (list, seatId) => list.find((n) => n.dataset.seat === String(seatId));
  assert.equal(bySeat(team1Swatches, 0).style.background, '#9b59b6', 'Seat 0 swatch must reflect custom Purple hex');
  assert.equal(bySeat(team1Swatches, 1).style.background, '#ff9977', 'Seat 1 swatch must reflect custom Coral hex');

  // Check Purple (0), Coral (1), and Blue (2) on Team 1 -> 3/3 (3v1) locks Black (3) with aria-disabled="true" & Max 3 per team hint
  bySeat(team1Swatches, 0).click();
  team1Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  bySeat(team1Swatches, 1).click();
  team1Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  assert.equal(ids.customTeamsSummary.textContent, '2v1v1: Team 1 (Purple + Coral) vs Blue vs Black');

  bySeat(team1Swatches, 2).click();
  team1Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');

  assert.equal(bySeat(team1Swatches, 0).classList.contains('is-selected'), true);
  assert.equal(bySeat(team1Swatches, 1).classList.contains('is-selected'), true);
  assert.equal(bySeat(team1Swatches, 2).classList.contains('is-selected'), true);
  assert.equal(bySeat(team1Swatches, 3).disabled, true);
  assert.equal(bySeat(team1Swatches, 3).getAttribute('aria-disabled'), 'true');
  assert.equal(bySeat(team1Swatches, 3).classList.contains('is-locked'), true);

  const team1Row = ids.customTeamsSwatches.childNodes[0];
  const pairLabel = team1Row.findAll((n) => n.classList.contains('team-selector-pair'))[0];
  assert.equal(pairLabel.textContent, 'P + C + B', 'Team 1 label must live-update to P + C + B for Purple + Coral + Blue');
  const limitHint = team1Row.findAll((n) => n.classList.contains('team-row-limit-hint'))[0];
  assert.ok(limitHint && limitHint.findAll((n) => n.textContent.includes('Max 3 per team')).length === 1, 'Full 3/3 row must show Max 3 per team hint');
  assert.equal(ids.customTeamsSummary.textContent, '3v1: Team 1 (Purple + Coral + Blue) vs Black');

  // Clicking a locked 4th swatch does NOTHING (even if click handler is invoked directly)
  const packedAtFull = state.lobby.seatTeams;
  (bySeat(team1Swatches, 3).listeners.click || []).forEach((fn) => fn());
  assert.equal(state.lobby.seatTeams, packedAtFull, '4th swatch click on full 3/3 team must be strictly blocked');

  // Unchecking Seat 2 unlocks Seat 3
  bySeat(team1Swatches, 2).click();
  team1Swatches = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  assert.equal(bySeat(team1Swatches, 3).disabled, false, 'Unchecking 1 color must unlock remaining swatches');
  assert.equal(bySeat(team1Swatches, 3).getAttribute('aria-disabled'), 'false');

  // Clicking FFA hides Team 1/2 rows and syncs seatTeams: 0 to server
  pushedPlans.length = 0;
  sandbox.api.setLobbyTeamsMode('ffa');
  assert.equal(state.lobby.teamsExpanded, false);
  assert.equal(state.lobby.seatTeams, 0);
  assert.equal(ids.customTeamsBar.classList.contains('hidden'), true, 'Clicking FFA must hide Team 1/2 rows');
  assert.deepEqual(pushedPlans, [{ seatTeams: 0 }], 'Clicking FFA as leader must sync cleared seatTeams to server');

  // Joining/receiving non-zero seatTeams from server auto-expands Teams and renders swatches
  assert.ok(appJs.includes('syncTeamsExpandedFromServer('), 'applyServerRoomToState must sync teamsExpanded from server room snapshots');
  state.lobby.isLeader = false;
  state.lobby.seatTeams = lobbyTeams.packSinglePair(0, 1);
  state.lobby.teamsExpanded = lobbyTeams.syncTeamsExpandedFromServer(false, state.lobby.seatTeams, false, [0, 1, 2, 3]);
  sandbox.api.renderCustomTeamsBar();
  assert.equal(state.lobby.teamsExpanded, true);
  assert.equal(ids.customTeamsBar.classList.contains('hidden'), false, 'Non-zero server seatTeams must auto-show Team 1/2 rows');
  assert.equal(ids.btnLobbyTeamsOn.classList.contains('active'), true);
  assert.equal(ids.btnLobbyTeamsOn.disabled, true, 'Non-leader guest sees read-only active Teams toggle');

  // #780: Host clicking inactive Black swatch in 1v2 (Red vs Green + Blue) swaps Blue bot -> Black for Red vs Green + Black; guest stays disabled
  state.lobby.isLeader = false;
  state.lobby.roomTitle = 'Rated Bot Challenge';
  state.lobby.seats = [{ role: 'bot-hard' }, { role: 'you' }, { role: 'bot-hard' }, { role: 'empty' }];
  state.lobby.seatTeams = lobbyTeams.packSinglePair(0, 2);
  state.lobby.teamsExpanded = true;
  sandbox.api.renderCustomTeamsBar();
  let t1Btns = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  assert.equal(bySeat(t1Btns, 3).disabled, true, 'Non-leader cannot activate inactive Black swatch');
  assert.equal(bySeat(t1Btns, 3).title, 'Black is inactive');

  state.lobby.isLeader = true;
  pushedPlans.length = 0;
  sandbox.api.renderCustomTeamsBar();
  t1Btns = ids.customTeamsSwatches.findAll((n) => n.tagName === 'BUTTON' && n.dataset.team === '1');
  assert.equal(bySeat(t1Btns, 3).disabled, false, 'Host can click inactive Black swatch to move bot into Black');
  assert.equal(bySeat(t1Btns, 3).title, 'Move Blue bot to Black in Team 1');
  bySeat(t1Btns, 3).click();
  assert.deepEqual(state.lobby.seats.map((s) => s.role), ['bot-hard', 'you', 'empty', 'bot-hard']);
  assert.equal(lobbyTeams.challengeFormat(state.lobby.seats, state.lobby.seatTeams), '1v2');
  assert.equal(pushedPlans.length, 1);
  assert.equal(pushedPlans[0].seatTeams, lobbyTeams.packSinglePair(0, 3));
});

test('Track 13: Settings Interface -> Match chat (All chat | Team only) and Sound -> Ant Can\'t-Go hint match C++ and persist cleanly', async () => {
  const os = require('node:os');
  const vm = require('node:vm');
  const html = readText('renderer/index.html');
  const bridgeSrc = readText('renderer/platform_bridge.js');
  const modalsSrc = readText('renderer/ui_modals.js');
  const settingsIni = require('../src/settings_ini');

  // 1. Markup verification: exact hint text in Sound tab and Match chat segmented toggle in Interface tab
  const audioSection = /id="stabAudio"[\s\S]*?id="stabVideo"/.exec(html);
  assert.ok(audioSection, '#stabAudio pane found');
  assert.ok(
    audioSection[0].includes("Volume when a single unit says can't go multiple times in a row (0 mutes)"),
    'Sound tab Ant Can\'t-Go hint must match C++ exact string'
  );

  const interfaceSection = /id="stabInterface"[\s\S]*?id="stabGameplay"/.exec(html);
  assert.ok(interfaceSection, '#stabInterface pane found');
  assert.ok(interfaceSection[0].includes('Match chat'), 'Interface tab must show Match chat title');
  assert.ok(
    interfaceSection[0].includes('Show all match chat or only messages with your team'),
    'Interface tab Match chat hint must match C++ exact string'
  );
  assert.ok(interfaceSection[0].includes('id="setChatFilterGroup"'), 'Interface tab must define #setChatFilterGroup');
  const allBtnPos = interfaceSection[0].indexOf('data-value="all"');
  const teamBtnPos = interfaceSection[0].indexOf('data-value="team"');
  assert.ok(allBtnPos > 0 && teamBtnPos > allBtnPos, 'All chat must appear before Team only');
  assert.ok(interfaceSection[0].includes('>All chat<'), 'All chat option label present');
  assert.ok(interfaceSection[0].includes('>Team only<'), 'Team only option label present');

  // 2. Execute real platform_bridge.js in web mode to verify DEFAULT_GAME_SETTINGS.chatFilter & storage persistence
  const memStorage = new Map();
  const bridgeWin = {
    location: { protocol: 'http:', origin: 'http://127.0.0.1:8080', hostname: '127.0.0.1' },
    localStorage: {
      getItem: (k) => (memStorage.has(k) ? memStorage.get(k) : null),
      setItem: (k, v) => memStorage.set(k, String(v)),
    },
    screen: { width: 1920, height: 1080 },
    addEventListener: () => {},
    removeEventListener: () => {},
  };
  bridgeWin.window = bridgeWin;
  vm.runInNewContext(bridgeSrc, bridgeWin);
  const webPlatform = bridgeWin.AntsPlatform;
  assert.equal(webPlatform.DEFAULT_GAME_SETTINGS.chatFilter, 'all', 'platform_bridge DEFAULT_GAME_SETTINGS must default chatFilter to all');
  assert.equal((await webPlatform.loadGameSettings()).chatFilter, 'all');
  assert.equal((await webPlatform.saveGameSettings({ chatFilter: 'team' })).chatFilter, 'team');
  assert.equal((await webPlatform.loadGameSettings()).chatFilter, 'team');
  assert.equal((await webPlatform.saveGameSettings({ chatFilter: 'bogus' })).chatFilter, 'all');

  // 3. Execute real ui_modals.js wired to settings_ini.js on disk to verify open, toggle, save, reload, and reset
  class ModalNode {
    constructor(id, tag = 'div') {
      this.id = id;
      this.tagName = tag.toUpperCase();
      this.value = '';
      this.textContent = '';
      this.disabled = false;
      this.dataset = {};
      this.attributes = {};
      this.style = {};
      this.listeners = {};
      this.childNodes = [];
      this._classes = new Set();
      this.classList = {
        add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
        remove: (...ns) => ns.forEach((n) => this._classes.delete(n)),
        toggle: (n, force) => {
          const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
          if (on) this._classes.add(n);
          else this._classes.delete(n);
          return on;
        },
        contains: (n) => this._classes.has(n),
      };
    }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(c) { this.childNodes.push(c); return c; }
    removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    click() { (this.listeners.click || []).forEach((fn) => fn({ target: this, preventDefault: () => {} })); }
    querySelectorAll(sel) {
      const cls = sel.startsWith('.') ? sel.slice(1) : '';
      return this.childNodes.filter((c) => !cls || c.classList.contains(cls));
    }
  }

  const domById = new Map();
  const ensureNode = (id, tag) => {
    if (!domById.has(id)) domById.set(id, new ModalNode(id, tag));
    return domById.get(id);
  };
  for (const id of [
    'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
    'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
    'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
    'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
    'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize', 'toggleMapZoom',
    'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'toggleInGameChat', 'setPlayerName', 'settingsAppVersion',
    'settingsOverlay', 'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings', 'btnResetSettings',
    'guestWelcomeOverlay', 'guestWelcomeModal', 'guestWelcomeAvatar', 'guestWelcomeName', 'guestWelcomeContinueName',
    'btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeContinue', 'btnCloseHostPrompt',
    'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'hostRoomTitleInput',
  ]) {
    ensureNode(id);
  }
  const chatGroup = ensureNode('setChatFilterGroup');
  const btnAll = new ModalNode('btnChatAll', 'button');
  btnAll.classList.add('seg-btn', 'active');
  btnAll.dataset.value = 'all';
  const btnTeam = new ModalNode('btnChatTeam', 'button');
  btnTeam.classList.add('seg-btn');
  btnTeam.dataset.value = 'team';
  chatGroup.appendChild(btnAll);
  chatGroup.appendChild(btnTeam);

  const modalsWin = {
    document: {
      documentElement: { dataset: {} },
      getElementById: (id) => domById.get(id) || null,
      createElement: (tag) => new ModalNode('', tag),
    },
    addEventListener: () => {},
  };
  modalsWin.window = modalsWin;
  vm.runInNewContext(modalsSrc, modalsWin);

  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-chat-filter-modal-'));
  const iniPath = path.join(tmpDir, 'settings.ini');
  try {
    let savedSettings = { ...webPlatform.DEFAULT_SETTINGS };
    const ctrl = modalsWin.AntsModals.createModalsController({
      platform: {
        APP_VERSION: webPlatform.APP_VERSION,
        DEFAULT_SETTINGS: webPlatform.DEFAULT_SETTINGS,
        DEFAULT_GAME_SETTINGS: webPlatform.DEFAULT_GAME_SETTINGS,
        loadGameSettings: async () => settingsIni.loadGameSettingsIni(iniPath),
        saveGameSettings: async (patch) => settingsIni.saveGameSettingsIni(iniPath, patch),
        saveSettings: async (patch) => { savedSettings = { ...savedSettings, ...patch }; return savedSettings; },
      },
      showToast: () => {},
      getSettings: () => savedSettings,
      getPlatformInfo: () => ({ appVersion: webPlatform.APP_VERSION, displays: [] }),
      isHubOnline: () => true,
      isDiscordSignedIn: () => false,
      openUnifiedLobby: () => {},
      triggerDiscordLogin: async () => false,
      onSettingsSaved: () => {},
    });
    ctrl.wireModalEvents();

    // Open fresh: defaults to All chat ('all')
    await ctrl.openSettingsModal('interface');
    assert.equal(btnAll.classList.contains('active'), true);
    assert.equal(btnAll.getAttribute('aria-pressed'), 'true');
    assert.equal(btnTeam.classList.contains('active'), false);
    assert.equal(btnTeam.getAttribute('aria-pressed'), 'false');

    // Change another Interface dropdown before clicking Team only -> must NOT clobber unsaved dropdown
    ensureNode('setAntHealth').value = 'all';
    btnTeam.click();
    assert.equal(btnTeam.classList.contains('active'), true);
    assert.equal(btnTeam.getAttribute('aria-pressed'), 'true');
    assert.equal(btnAll.classList.contains('active'), false);
    assert.equal(ensureNode('setAntHealth').value, 'all', 'Toggling Match chat must preserve unsaved edits on Interface tab');

    // Save -> writes chat_filter=team to settings.ini
    await ensureNode('btnSaveSettings').listeners.click[0]();
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).chatFilter, 'team');
    assert.equal(settingsIni.parseIniText(fs.readFileSync(iniPath, 'utf8')).get('chat_filter'), 'team');

    // Reopen -> loads Team only ('team') cleanly
    await ctrl.openSettingsModal('interface');
    assert.equal(btnTeam.classList.contains('active'), true);
    assert.equal(btnAll.classList.contains('active'), false);

    // Reset to Defaults -> switches back to All chat ('all'), and Save persists chat_filter=all
    ensureNode('btnResetSettings').click();
    assert.equal(btnAll.classList.contains('active'), true);
    assert.equal(btnTeam.classList.contains('active'), false);
    await ensureNode('btnSaveSettings').listeners.click[0]();
    assert.equal(settingsIni.loadGameSettingsIni(iniPath).chatFilter, 'all');
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('Track 16: First-Load Guest Welcome Card (Preview 10), auth-resolution gating, and read-only guest Global Chat', async () => {
  const vm = require('node:vm');
  const html = readText('renderer/index.html');
  const stylesCss = readText('renderer/styles.css');
  const themesCss = readText('renderer/themes.css');
  const modalsSrc = readText('renderer/ui_modals.js');
  const appJs = readText('renderer/app.js');
  const NameLetters = require(path.join(REPO_ROOT, 'web', 'front', 'name_letters.js'));
  const NameSheet = require(path.join(CLIENT_DIR, 'renderer', 'name_sheet.js'));

  // 1. Markup & styling parity with Preview 10 across dark + all 6 light themes
  assert.equal(html.includes('id="usernameOverlay"'), false, 'legacy #usernameOverlay must be replaced');
  assert.equal(html.includes('id="firstUsernameForm"'), false, 'legacy #firstUsernameForm must be replaced');
  for (const snippet of [
    'id="guestWelcomeOverlay"',
    'id="guestWelcomeModal"',
    'id="guestWelcomeTitle"',
    'Welcome to Ants &amp; Uncles',
    'Chatting in the main lobby needs a Discord sign-in. You can play and watch without one.',
    'id="guestWelcomeAvatar"',
    'id="guestWelcomeName"',
    'Assigned guest name',
    'id="btnGuestWelcomeDiscord"',
    'Sign in to chat',
    'id="btnGuestWelcomeSetName"',
    'Set a Guest Nickname',
    'Play as Name (Guest)',
    'id="btnGuestWelcomeContinue"',
    'id="guestWelcomeContinueName"',
    'or press <kbd class="gw-kbd">Esc</kbd>',
  ]) {
    assert.ok(html.includes(snippet), `index.html must include Preview 10 snippet: ${snippet}`);
  }
  assert.ok(!html.includes('>Player<'), 'index.html must not default profile or preview nick to Player');
  assert.ok(stylesCss.includes('.guest-welcome-modal'), 'styles.css must style .guest-welcome-modal');
  assert.ok(stylesCss.includes('.chat-auth-lock'), 'styles.css must style .chat-auth-lock');
  assert.ok(themesCss.includes('.guest-welcome-modal'), 'themes.css must bind light/dark theme overrides for .guest-welcome-modal');
  assert.ok(themesCss.includes('.chat-auth-lock'), 'themes.css must bind light-theme overrides for .chat-auth-lock');

  // 2. App wiring checks: auth-resolution gating + guest global chat lock + no Player fallback
  assert.ok(appJs.includes('WELCOME_AUTH_FALLBACK_MS = 2200'), 'app.js must define bounded offline fallback timer');
  assert.ok(appJs.includes('async function probeInitialHubAuth()'), 'app.js must probe initial /hub/me auth state');
  assert.ok(appJs.includes('function markInitialAuthResolved('), 'app.js must gate welcome card on resolved auth');
  assert.ok(appJs.includes('Sign in to chat in the main lobby'), 'app.js global chat lock must match Preview 10 copy');
  assert.ok(appJs.includes('resolveGuestDisplayNameSafe('), 'app.js must resolve guest names via resolveGuestDisplayNameSafe');
  assert.equal(appJs.includes("return state.settings.playerName || 'Player'"), false, 'app.js must never fall back to Player');

  // 3. Execute real ui_modals.js controller in VM to verify EVERY gating, dismiss, OAuth cancel/success, and private-browsing rule
  class GwNode {
    constructor(id, tag = 'div') {
      this.id = id;
      this.tagName = tag.toUpperCase();
      this.value = '';
      this.textContent = '';
      this.placeholder = '';
      this.disabled = false;
      this.dataset = {};
      this.attributes = {};
      this.style = {};
      this.listeners = {};
      this.childNodes = [];
      this._focused = false;
      this._classes = new Set();
      this.classList = {
        add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
        remove: (...ns) => ns.forEach((n) => this._classes.delete(n)),
        toggle: (n, force) => {
          const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
          if (on) this._classes.add(n);
          else this._classes.delete(n);
          return on;
        },
        contains: (n) => this._classes.has(n),
      };
    }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(c) { this.childNodes.push(c); return c; }
    removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
    focus() { this._focused = true; }
    click(ev) {
      if (this.disabled) return;
      const results = [];
      for (const fn of this.listeners.click || []) results.push(fn({ target: this, preventDefault: () => {}, ...(ev || {}) }));
      return results;
    }
    querySelectorAll() { return []; }
  }

  function makeModalsHarness(opts = {}) {
    const domById = new Map();
    const ids = [
      'settingsNav', 'stabAppearance', 'stabAudio', 'stabVideo', 'stabInterface', 'stabGameplay', 'stabAccount', 'stabCredits',
      'themeGrid', 'activeThemeBadge', 'toggleAudioMute', 'sliderMasterVol', 'valMasterVol', 'sliderSoundVol', 'valSoundVol',
      'sliderMusicVol', 'valMusicVol', 'sliderCantGoVol', 'valCantGoVol', 'setDisplayModeGroup', 'setResolution', 'lblResolution',
      'setAspectRatio', 'setMonitor', 'setGraphicsQualityGroup', 'toggleShadows', 'toggleShowFps', 'toggleShowPing',
      'toggleAutoMinimize', 'sliderScrollSpeed', 'valScrollSpeed', 'sliderCursorSize', 'valCursorSize', 'toggleMapZoom',
      'setAntHealth', 'setHealthStyle', 'toggleHealthChanges', 'setChatFilterGroup', 'toggleInGameChat', 'setPlayerName',
      'settingsAppVersion', 'settingsOverlay', 'profilePill', 'btnCloseSettings', 'btnCancelSettings', 'btnSaveSettings',
      'btnResetSettings', 'guestWelcomeOverlay', 'guestWelcomeModal', 'guestWelcomeAvatar', 'guestWelcomeName',
      'guestWelcomeContinueName', 'btnGuestWelcomeDiscord', 'btnGuestWelcomeSetName', 'btnGuestWelcomeContinue',
      'btnCloseHostPrompt', 'hostPromptOverlay', 'btnHostPublic', 'btnHostPrivate', 'hostRoomTitleInput',
    ];
    for (const id of ids) {
      const node = new GwNode(id);
      if (id.endsWith('Overlay')) node.classList.add('hidden');
      domById.set(id, node);
    }
    const winListeners = {};
    const storeMap = opts.storeMap || new Map();
    const storage = opts.storage || {
      getItem: (k) => (storeMap.has(k) ? storeMap.get(k) : null),
      setItem: (k, v) => { storeMap.set(k, String(v)); },
    };
    const modalsWin = {
      AntsNameLetters: NameLetters,
      AntsNameSheet: NameSheet,
      localStorage: storage,
      document: {
        activeElement: null,
        documentElement: { dataset: {} },
        getElementById: (id) => domById.get(id) || null,
        createElement: (tag) => new GwNode('', tag),
      },
      addEventListener: (type, fn) => { (winListeners[type] = winListeners[type] || []).push(fn); },
      dispatchKey: (ev) => {
        for (const fn of winListeners.keydown || []) fn({ preventDefault: () => {}, ...(ev || {}) });
      },
    };
    modalsWin.window = modalsWin;
    vm.runInNewContext(modalsSrc, modalsWin);

    let signedIn = Boolean(opts.signedIn);
    let hasCustom = Boolean(opts.hasCustomGuestName);
    let canShow = opts.canShow !== undefined ? Boolean(opts.canShow) : true;
    let nameSheetOpened = 0;
    let discordCalls = 0;
    let discordResult = Boolean(opts.discordResult);

    const ctrl = modalsWin.AntsModals.createModalsController({
      platform: {
        APP_VERSION: '0.24.3',
        DEFAULT_SETTINGS: { playerName: 'Player', theme: 'colony-obsidian', usernameConfigured: false },
        DEFAULT_GAME_SETTINGS: { chatFilter: 'all' },
        loadGameSettings: async () => ({ chatFilter: 'all' }),
        saveGameSettings: async () => ({}),
        saveSettings: async (p) => p,
      },
      showToast: () => {},
      getSettings: () => ({ playerName: 'Player', theme: 'colony-obsidian' }),
      getPlatformInfo: () => ({ appVersion: '0.24.3', displays: [] }),
      isHubOnline: () => true,
      isDiscordSignedIn: () => signedIn,
      getDefaultGuestName: () => opts.guestName || 'Guest 482913',
      hasCustomGuestName: () => hasCustom,
      canShowGuestWelcome: () => canShow,
      openUnifiedLobby: () => {},
      openNameSheet: () => { nameSheetOpened++; },
      triggerDiscordLogin: async () => {
        discordCalls++;
        if (discordResult) signedIn = true;
        return discordResult;
      },
      onSettingsSaved: () => {},
    });
    ctrl.wireModalEvents();
    return {
      ctrl,
      storeMap,
      $: (id) => domById.get(id),
      win: modalsWin,
      setSignedIn: (v) => { signedIn = v; },
      setHasCustom: (v) => { hasCustom = v; },
      setCanShow: (v) => { canShow = v; },
      setDiscordResult: (v) => { discordResult = v; },
      getCounts: () => ({ nameSheetOpened, discordCalls }),
    };
  }

  // Case A: NEVER shown when signed in, when custom guest nickname exists, or when in lobby/room/other view
  const hSigned = makeModalsHarness({ signedIn: true });
  assert.equal(hSigned.ctrl.maybeShowGuestWelcome(), false, 'must NEVER show when signed in');
  assert.equal(hSigned.$('guestWelcomeOverlay').classList.contains('hidden'), true);

  const hCustom = makeModalsHarness({ hasCustomGuestName: true });
  assert.equal(hCustom.ctrl.maybeShowGuestWelcome(), false, 'must NEVER show when custom guest nickname exists');

  const hInRoom = makeModalsHarness({ canShow: false });
  assert.equal(hInRoom.ctrl.maybeShowGuestWelcome(), false, 'must NEVER show when in lobby/room/modal');

  // Case B: First-time guest -> opens with live Guest 482913, cancelled Discord OAuth does NOT set ants.guestwelcome,
  // and subsequent sign-in closes immediately & persists ants.guestwelcome = '1'
  const hOAuth = makeModalsHarness({ guestName: 'Guest 482913', discordResult: false });
  assert.equal(hOAuth.ctrl.maybeShowGuestWelcome(), true);
  assert.equal(hOAuth.ctrl.isGuestWelcomeOpen(), true);
  assert.equal(hOAuth.$('guestWelcomeOverlay').classList.contains('hidden'), false);
  assert.equal(hOAuth.$('guestWelcomeName').textContent, 'Guest 482913');
  assert.equal(hOAuth.$('guestWelcomeContinueName').textContent, 'Guest 482913');
  assert.equal(hOAuth.$('guestWelcomeAvatar').textContent, 'G');
  assert.equal(hOAuth.$('guestWelcomeModal')._focused, true);

  await Promise.all(hOAuth.$('btnGuestWelcomeDiscord').click() || []);
  assert.equal(hOAuth.getCounts().discordCalls, 1);
  assert.equal(hOAuth.storeMap.get('ants.guestwelcome'), undefined, 'cancelled OAuth must NOT persist ants.guestwelcome');
  assert.equal(hOAuth.ctrl.isGuestWelcomeOpen(), true, 'cancelled OAuth keeps welcome card open');

  // Sign in via WS welcome (`onSignedIn()`) closes immediately & writes ants.guestwelcome = '1'
  hOAuth.ctrl.onSignedIn();
  assert.equal(hOAuth.ctrl.isGuestWelcomeOpen(), false);
  assert.equal(hOAuth.$('guestWelcomeOverlay').classList.contains('hidden'), true);
  assert.equal(hOAuth.storeMap.get('ants.guestwelcome'), '1');

  // Case C: Set a Guest Nickname marks ants.guestwelcome='1', closes welcome card, and opens guest Name Sheet
  const sharedStore = new Map();
  const hSetNick = makeModalsHarness({ storeMap: sharedStore });
  assert.equal(hSetNick.ctrl.maybeShowGuestWelcome(), true);
  hSetNick.$('btnGuestWelcomeSetName').click();
  assert.equal(hSetNick.ctrl.isGuestWelcomeOpen(), false);
  assert.equal(sharedStore.get('ants.guestwelcome'), '1');
  assert.equal(hSetNick.getCounts().nameSheetOpened, 1, 'Set a Guest Nickname must open the hub-validated Name Sheet');

  // Fresh reload with ants.guestwelcome === '1' NEVER repeats
  const hReload = makeModalsHarness({ storeMap: sharedStore });
  assert.equal(hReload.ctrl.maybeShowGuestWelcome(), false, 'welcome card must NOT repeat after ants.guestwelcome=1');

  // Case D: Escape closes, persists ants.guestwelcome='1', and returns focus to #profilePill
  const hEsc = makeModalsHarness();
  assert.equal(hEsc.ctrl.maybeShowGuestWelcome(), true);
  hEsc.win.dispatchKey({ key: 'Escape' });
  assert.equal(hEsc.ctrl.isGuestWelcomeOpen(), false);
  assert.equal(hEsc.storeMap.get('ants.guestwelcome'), '1');
  assert.equal(hEsc.$('profilePill')._focused, true, 'Escape dismissal must return focus to #profilePill');

  // Case E: Continue button & backdrop click dismiss and persist
  const hCont = makeModalsHarness();
  assert.equal(hCont.ctrl.maybeShowGuestWelcome(), true);
  hCont.$('btnGuestWelcomeContinue').click();
  assert.equal(hCont.ctrl.isGuestWelcomeOpen(), false);
  assert.equal(hCont.storeMap.get('ants.guestwelcome'), '1');

  const hBackdrop = makeModalsHarness();
  assert.equal(hBackdrop.ctrl.maybeShowGuestWelcome(), true);
  hBackdrop.$('guestWelcomeOverlay').click();
  assert.equal(hBackdrop.ctrl.isGuestWelcomeOpen(), false);
  assert.equal(hBackdrop.storeMap.get('ants.guestwelcome'), '1');

  // Case F: Private browsing (throwing localStorage) never shows twice in the same session
  const throwingStorage = {
    getItem() { throw new Error('blocked'); },
    setItem() { throw new Error('blocked'); },
  };
  const hThrow = makeModalsHarness({ storage: throwingStorage });
  assert.equal(hThrow.ctrl.maybeShowGuestWelcome(), true, 'first call shows once');
  hThrow.$('btnGuestWelcomeContinue').click();
  assert.equal(hThrow.ctrl.maybeShowGuestWelcome(), false, 'must NEVER show twice in same session even when localStorage throws');

  // 4. Execute real app.js guest identity + top bar chip + global chat lock functions in a VM
  const appFnMatches = [
    /function createLockIconSvg\(cls\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getAvatarInitialSafe\(name\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function appendNameWithTagSafe\(container, rawName, explicitTag\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function cleanCustomGuestNameSafe\(raw\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getGuestDigitsSafe\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getDefaultGuestName\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function resolveGuestDisplayNameSafe\(customNick\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function loadStoredGuestName\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function isKnownSignedIn\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getActivePlayerName\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getActivePlayDisplayName\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function ensureGlobalChatAuthLock\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function roomChatAvailable\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function syncGlobalChatAuthLock\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function updateProfileHeader\(\) \{[\s\S]*?\n  \}/.exec(appJs),
  ];
  assert.ok(appFnMatches.every(Boolean), 'all Track 16 app.js guest identity and chat lock functions found');

  const appDom = new Map();
  const makeAppNode = (id, tag = 'div') => {
    const n = new GwNode(id, tag);
    n.parentNode = null;
    n.nextSibling = null;
    n.insertBefore = (child, ref) => {
      child.parentNode = n;
      const idx = ref ? n.childNodes.indexOf(ref) : -1;
      if (idx >= 0) n.childNodes.splice(idx, 0, child);
      else n.childNodes.push(child);
      if (child.id) appDom.set(child.id, child);
      return child;
    };
    const origAppend = n.appendChild.bind(n);
    n.appendChild = (c) => {
      if (c && typeof c === 'object') c.parentNode = n;
      if (c && c.id) appDom.set(c.id, c);
      return origAppend(c);
    };
    if (id) appDom.set(id, n);
    return n;
  };
  const chatDock = makeAppNode('chatFull', 'section');
  const globalForm = makeAppNode('globalChatForm', 'form');
  const globalInput = makeAppNode('globalChatInput', 'input');
  const globalSendBtn = makeAppNode('globalChatSendBtn', 'button');
  chatDock.appendChild(globalForm);
  makeAppNode('profileName', 'span');
  makeAppNode('profileAvatar', 'div');
  makeAppNode('profileStatus', 'span');
  makeAppNode('profilePill', 'button');
  makeAppNode('btnAdminPanel', 'button');
  makeAppNode('btnDiscordLogin', 'button');
  makeAppNode('btnDiscordLogout', 'button');

  const appStore = new Map([['ants.guest', '482913']]);
  const appLocalStorage = {
    getItem: (k) => (appStore.has(k) ? appStore.get(k) : null),
    setItem: (k, v) => { appStore.set(k, String(v)); },
    removeItem: (k) => { appStore.delete(k); },
  };
  const appState = {
    wsAuthenticated: false,
    wsConnected: true,
    discordUser: null,
    playIdentity: { name: '', pass: '', fetchedAt: 0 },
    platformInfo: { devMode: false },
    devUser: '',
    settings: { playerName: 'Player' },
    hub: { online: true },
    activeView: 'hub',
    activeChatTab: 'global',
    gameRunning: false,
  };
  const appSandbox = {
    GUEST_NAME_STORAGE_KEY: 'ants.guestname',
    state: appState,
    chatImagesCtrl: null,
    localStorage: appLocalStorage,
    window: { AntsNameLetters: NameLetters, AntsNameSheet: NameSheet },
    document: {
      getElementById: (id) => appDom.get(id) || null,
      createElement: (tag) => makeAppNode('', tag),
      createElementNS: (_ns, tag) => makeAppNode('', tag),
      createTextNode: (txt) => ({ nodeType: 3, textContent: String(txt) }),
    },
    $: (id) => appDom.get(id) || null,
    el: (tag, cls, text) => {
      const n = makeAppNode('', tag);
      if (cls) {
        for (const c of String(cls).split(/\s+/).filter(Boolean)) n.classList.add(c);
        n.className = cls;
      }
      if (text !== undefined && text !== null) n.textContent = String(text);
      return n;
    },
    clearNode: (n) => { n.childNodes.length = 0; n.textContent = ''; },
    isAdminRole: (r) => r === 'admin' || r === 'owner',
    appendRoleBadge: () => {},
    handleDiscordLogin: () => {},
  };
  vm.runInNewContext(
    `${appFnMatches.map((m) => m[0]).join('\n')}\nthis.api = { getActivePlayerName, getActivePlayDisplayName, updateProfileHeader, syncGlobalChatAuthLock };`,
    appSandbox
  );
  const textOf = (node) => {
    if (!node) return '';
    if (node.nodeType === 3) return node.textContent || '';
    if (node.childNodes && node.childNodes.length) return node.childNodes.map(textOf).join('');
    return node.textContent || '';
  };

  // Row A: Default guest -> "Guest 482913", initial G, dashed .is-guest ring, global chat locked
  appSandbox.api.updateProfileHeader();
  assert.equal(appSandbox.api.getActivePlayerName(), 'Guest 482913');
  assert.equal(appSandbox.api.getActivePlayDisplayName(), 'Guest 482913');
  assert.equal(textOf(appDom.get('profileName')), 'Guest 482913');
  assert.equal(appDom.get('profileName').childNodes.some((c) => c.className === 'nm-guest'), false);
  assert.equal(appDom.get('profileAvatar').textContent, 'G');
  assert.equal(appDom.get('profileAvatar').classList.contains('is-guest'), true);
  assert.equal(appDom.get('profileStatus').textContent, 'Guest');
  assert.equal(globalForm.classList.contains('hidden'), true, 'guest global chat composer must be hidden');
  assert.equal(globalInput.disabled, true, 'guest global chat input must be disabled');
  assert.equal(globalSendBtn.disabled, true);
  const lockBar = appDom.get('globalChatAuthLock');
  assert.ok(lockBar, 'globalChatAuthLock must be mounted');
  assert.equal(lockBar.classList.contains('hidden'), false, 'guest global chat lock bar must be visible');
  assert.ok(textOf(lockBar).includes('Sign in to chat in the main lobby'));

  // Row B: Custom guest nickname "Wren" -> "Wren (Guest)" with dimmer .nm-guest span, initial W, global chat still locked
  appStore.set('ants.guestname', 'Wren');
  appSandbox.api.updateProfileHeader();
  assert.equal(appSandbox.api.getActivePlayerName(), 'Wren (Guest)');
  assert.equal(appSandbox.api.getActivePlayDisplayName(), 'Wren (Guest)');
  assert.equal(textOf(appDom.get('profileName')), 'Wren (Guest)');
  assert.equal(appDom.get('profileName').childNodes.some((c) => c.className === 'nm-guest' && c.textContent === ' (Guest)'), true);
  assert.equal(appDom.get('profileAvatar').textContent, 'W');
  assert.equal(appDom.get('profileAvatar').classList.contains('is-guest'), true);
  assert.equal(lockBar.classList.contains('hidden'), false, 'custom guest nickname still cannot chat in main lobby');

  // Signed in -> unlocks global chat, drops .is-guest, shows Online (never stale Discord), nickname & [TAG] Nickname
  appState.wsAuthenticated = true;
  appState.discordUser = { name: 'Kestrel', nick: 'Kestrel', tag: 'ANT', role: 'none', avatarUrl: '' };
  appSandbox.api.updateProfileHeader();
  assert.equal(appSandbox.api.getActivePlayerName(), 'Kestrel');
  assert.equal(appSandbox.api.getActivePlayDisplayName(), '[ANT] Kestrel');
  assert.equal(appDom.get('profileAvatar').classList.contains('is-guest'), false);
  assert.equal(appDom.get('profileStatus').textContent, 'Online');
  assert.equal(globalForm.classList.contains('hidden'), false);
  assert.equal(globalInput.disabled, false);
  assert.equal(lockBar.classList.contains('hidden'), true);
});

test('Track 16: Bottom-Right Sidebar Ant Showcase balanced 118px box & Preview 11 per-sprite optical scales', () => {
  const vm = require('node:vm');
  const stylesCss = readText('renderer/styles.css');
  const appJs = readText('renderer/app.js');

  // 1. CSS checks: balanced 118px box, shared ground plane, symmetric 14px, high opacity, --ant-scale transform & hover lift
  const showcaseCssMatch = /\.sidebar-ant-primary,\s*\.sidebar-ant-flank\s*\{[\s\S]*?\.sidebar-showcase-meta/.exec(stylesCss);
  assert.ok(showcaseCssMatch, 'sidebar ant showcase CSS block found');
  const cssBlock = showcaseCssMatch[0];
  for (const rule of [
    'bottom: 4px;',
    'width: 118px;',
    'height: 118px;',
    'transform-origin: bottom center;',
    'transform: scale(var(--ant-scale, 1));',
    'right: 14px;',
    'left: 14px;',
    'opacity: 0.96;',
    'opacity: 0.94;',
    'calc(var(--ant-scale, 1) * 1.04)',
    'calc(var(--ant-scale, 1) * 1.03)',
  ]) {
    assert.ok(cssBlock.includes(rule), `styles.css sidebar showcase must include: ${rule}`);
  }
  assert.match(stylesCss, /\.sidebar-ant-flank\s*\{\s*filter:\s*drop-shadow\(0 6px 12px var\(--lt-shadow-md/, 'light-theme drop-shadow rule preserved');

  // 2. Execute real SIDEBAR_ANT_SHOWCASE + SIDEBAR_ANT_OPTICAL_SCALE + renderSidebarAntShowcase from app.js in VM
  const showcaseDecl = /const SIDEBAR_ANT_SHOWCASE = \[[\s\S]*?\];/.exec(appJs);
  const scaleDecl = /const SIDEBAR_ANT_OPTICAL_SCALE = Object\.freeze\(\{[\s\S]*?\}\);/.exec(appJs);
  const renderDecl = /function renderSidebarAntShowcase\(\) \{[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(showcaseDecl && scaleDecl && renderDecl, 'app.js must define SIDEBAR_ANT_SHOWCASE, SIDEBAR_ANT_OPTICAL_SCALE, and renderSidebarAntShowcase');

  const expectedScales = {
    'ant_worker_green_l.png': 0.97,
    'ant_worker_blue_r.png': 0.97,
    'ant_bomber_black_r.png': 1.07,
    'ant_bomber_red_l.png': 1.05,
    'ant_combat_black_l.png': 1.05,
    'ant_combat_red_r.png': 1.09,
    'ant_fire_red_l.png': 1.01,
    'ant_fire_black_r.png': 1.01,
    'ant_swimmer_blue_r.png': 1.00,
    'ant_swimmer_green_l.png': 1.04,
    'ant_thief_blue_l.png': 1.01,
    'ant_thief_green_r.png': 1.02,
  };

  const makeImgNode = (tag, cls) => {
    const vars = {};
    return {
      tagName: tag.toUpperCase(),
      className: cls || '',
      src: '',
      alt: '',
      loading: '',
      childNodes: [],
      attrs: {},
      style: {
        setProperty(k, v) { vars[k] = String(v); },
        getPropertyValue(k) { return vars[k] || ''; },
      },
      get firstChild() { return this.childNodes[0] || null; },
      appendChild(c) { this.childNodes.push(c); return c; },
      removeChild(c) { const i = this.childNodes.indexOf(c); if (i >= 0) this.childNodes.splice(i, 1); return c; },
      setAttribute(k, v) { this.attrs[k] = String(v); },
    };
  };

  const stage = makeImgNode('div', 'sidebar-showcase-stage');
  const tagEl = makeImgNode('span', 'sidebar-showcase-tag');
  const labelEl = makeImgNode('span', 'sidebar-showcase-label');
  const state = { sidebarShowcaseIdx: 0 };
  const sandbox = {
    state,
    $: (id) => ({ sidebarShowcaseStage: stage, sidebarShowcaseTag: tagEl, sidebarShowcaseLabel: labelEl }[id] || null),
    el: (tag, cls) => makeImgNode(tag, cls),
    clearNode: (n) => { n.childNodes.length = 0; },
    lobbyArtSrcForFile: (f) => `../../assets/ui_3d/lobby_art/${f}`,
  };

  vm.runInNewContext(
    `${showcaseDecl[0]}\n${scaleDecl[0]}\n${renderDecl[0]}\nthis.out = { SIDEBAR_ANT_SHOWCASE, SIDEBAR_ANT_OPTICAL_SCALE, renderSidebarAntShowcase };`,
    sandbox
  );

  assert.deepEqual({ ...sandbox.out.SIDEBAR_ANT_OPTICAL_SCALE }, expectedScales, 'optical scale map must match Preview 11 values');
  assert.equal(sandbox.out.SIDEBAR_ANT_SHOWCASE.length, 6, 'all 6 showcase pairs must be present');

  for (let i = 0; i < sandbox.out.SIDEBAR_ANT_SHOWCASE.length; i++) {
    state.sidebarShowcaseIdx = i;
    const pair = sandbox.out.SIDEBAR_ANT_SHOWCASE[i];
    sandbox.out.renderSidebarAntShowcase();
    assert.equal(stage.childNodes.length, 2, `pair ${i} must render 2 ant sprites`);
    const [flankImg, primaryImg] = stage.childNodes;
    assert.equal(flankImg.className, 'sidebar-ant-flank');
    assert.equal(primaryImg.className, 'sidebar-ant-primary');
    assert.equal(flankImg.style.getPropertyValue('--ant-scale'), String(expectedScales[pair.flank]));
    assert.equal(primaryImg.style.getPropertyValue('--ant-scale'), String(expectedScales[pair.primary]));
  }
});

test('Track 19: ants publish target, Windows SDL2 DLL bundling, intact macOS/Linux binaries, and Download App CTA link', () => {
  const pkg = JSON.parse(readText('package.json'));
  const html = readText('renderer/index.html');

  // 1. electron-updater / electron-builder publish target points to dchadd427/ants
  assert.ok(pkg.build && Array.isArray(pkg.build.publish) && pkg.build.publish.length >= 1, 'build.publish[0] must be configured');
  assert.deepEqual(pkg.build.publish[0], {
    provider: 'github',
    owner: 'dchadd427',
    repo: 'ants',
  });

  // 2. Windows installer bundles ants.exe alongside both SDL3 runtime DLLs into bin/
  const winExtras = pkg.build.win && Array.isArray(pkg.build.win.extraResources) ? pkg.build.win.extraResources : [];
  assert.deepEqual(winExtras, [
    { from: '../build/src/ants_app/Release/ants.exe', to: 'bin/ants.exe' },
    { from: '../build/src/ants_app/Release/SDL3.dll', to: 'bin/SDL3.dll' },
    { from: '../build/src/ants_app/Release/SDL3_ttf.dll', to: 'bin/SDL3_ttf.dll' },
  ]);

  // 3. macOS and Linux extraResources remain intact
  assert.deepEqual(pkg.build.mac && pkg.build.mac.extraResources, [
    { from: '../build/src/ants_app/ants', to: 'bin/ants' },
  ]);
  assert.deepEqual(pkg.build.linux && pkg.build.linux.extraResources, [
    { from: '../build/src/ants_app/ants', to: 'bin/ants' },
  ]);

  // 4. #btnDownloadDesktopApp points to dchadd427/ants releases/latest
  const downloadMatch = /<a\b[^>]*id="btnDownloadDesktopApp"[^>]*>/i.exec(html);
  assert.ok(downloadMatch, '#btnDownloadDesktopApp anchor must exist in index.html');
  assert.match(
    downloadMatch[0],
    /href="https:\/\/github\.com\/dchadd427\/ants\/releases\/latest"/,
    '#btnDownloadDesktopApp must point to https://github.com/dchadd427/ants/releases/latest'
  );
  assert.ok(!html.includes('github.com/dchadd427/ants-dist/releases'), 'index.html must not reference legacy ants-dist release URL');
});

test('Discord avatars: non-teardown of unchanged #profileAvatar & sidebar .p-av, failed-URL cache suppression, and authoritative pics clearing', () => {
  const vm = require('node:vm');
  const appJs = readText('renderer/app.js') + '\n' + readText('renderer/profile_images.js');

  const snippets = [
    /function resolveSafeAvatarUrl\(pic, baseUrl\) \{[\s\S]*?\n  \}/.exec(appJs),
    /const AVATAR_FAIL_MAX = [\s\S]*?function resolveRenderableAvatarUrl\(rawPic, baseUrl\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getAvatarInitialSafe\(name\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function appendNameWithTagSafe\(container, rawName, explicitTag\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function parseHubYouPayload\(you, prevUser\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function isKnownSignedIn\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function getActivePlayerName\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function updateProfileHeader\(\) \{[\s\S]*?\n  \}/.exec(appJs),
    /function renderSidebarPlayers\(\) \{[\s\S]*?\n  \}/.exec(appJs),
  ];
  assert.ok(snippets.every(Boolean), 'all avatar helper & render functions must be found in app.js');

  class MockNode {
    constructor(id, tag = 'div') {
      this.id = id || '';
      this.tagName = tag.toUpperCase();
      this.className = '';
      this.textContent = '';
      this.title = '';
      this.src = '';
      this.alt = '';
      this.complete = false;
      this.naturalWidth = 0;
      this.parentNode = null;
      this.dataset = {};
      this.attributes = {};
      this.style = {};
      this.childNodes = [];
      this._classes = new Set();
      this.classList = {
        add: (...ns) => ns.forEach((n) => n && this._classes.add(n)),
        remove: (...ns) => ns.forEach((n) => n && this._classes.delete(n)),
        toggle: (n, force) => {
          const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
          if (on) this._classes.add(n);
          else this._classes.delete(n);
          return on;
        },
        contains: (n) => this._classes.has(n),
      };
    }
    get firstChild() { return this.childNodes[0] || null; }
    appendChild(c) {
      if (c && typeof c === 'object') c.parentNode = this;
      this.childNodes.push(c);
      return c;
    }
    insertBefore(c, ref) {
      if (c && typeof c === 'object') c.parentNode = this;
      const idx = ref ? this.childNodes.indexOf(ref) : -1;
      if (idx >= 0) this.childNodes.splice(idx, 0, c);
      else this.childNodes.push(c);
      return c;
    }
    removeChild(c) {
      const idx = this.childNodes.indexOf(c);
      if (idx >= 0) {
        this.childNodes.splice(idx, 1);
        if (c && typeof c === 'object') c.parentNode = null;
      }
      return c;
    }
    setAttribute(k, v) { this.attributes[k] = String(v); }
    getAttribute(k) { return this.attributes[k]; }
    addEventListener() {}
  }

  const domById = new Map();
  for (const [id, tag] of [
    ['profileName', 'span'],
    ['profileAvatar', 'div'],
    ['profileStatus', 'span'],
    ['profilePill', 'button'],
    ['btnAdminPanel', 'button'],
    ['btnDiscordLogin', 'button'],
    ['btnDiscordLogout', 'button'],
    ['playerList', 'div'],
  ]) {
    domById.set(id, new MockNode(id, tag));
  }

  let imgCreateCount = 0;
  let nowMs = 1700000000000;
  const state = {
    wsAuthenticated: true,
    wsConnected: true,
    discordUser: null,
    platformInfo: { devMode: false },
    devUser: '',
    settings: { serverUrl: 'https://play.playants.org', playerName: 'Player' },
    hub: { online: true, live: [], lobbies: [] },
    lobby: { roomCode: '' },
    activeView: 'hub',
    gameRunning: false,
    sidebarFilter: 'all',
    myPingMs: 28,
    onlinePlayers: [],
    lastSidebarPlayersSig: '',
  };

  const sandbox = {
    Date: { now: () => nowMs },
    URL,
    encodeURIComponent,
    Map,
    state,
    chatPlusCtrl: null,
    window: {},
    platform: { normalizeServerUrl: (u) => String(u || 'https://play.playants.org').replace(/\/+$/, '') },
    document: {
      getElementById: (id) => domById.get(id) || null,
      createElement: (tag) => {
        const node = new MockNode('', tag);
        if (String(tag).toLowerCase() === 'img') imgCreateCount += 1;
        return node;
      },
      createTextNode: (txt) => ({ nodeType: 3, textContent: String(txt), parentNode: null }),
    },
    $: (id) => domById.get(id) || null,
    el: (tag, cls, text) => {
      const node = new MockNode('', tag);
      if (String(tag).toLowerCase() === 'img') imgCreateCount += 1;
      if (cls) {
        node.className = cls;
        for (const c of String(cls).split(/\s+/).filter(Boolean)) node.classList.add(c);
      }
      if (text !== undefined && text !== null) node.textContent = String(text);
      return node;
    },
    clearNode: (n) => {
      while (n.childNodes.length) n.removeChild(n.childNodes[0]);
      n.textContent = '';
    },
    isAdminRole: (r) => r === 'admin' || r === 'owner',
    isModRole: (r) => r === 'mod' || r === 'moderator',
    appendRoleBadge: () => {},
    syncGlobalChatAuthLock: () => {},
    resolveGuestDisplayNameSafe: () => 'Guest 482913',
    loadStoredGuestName: () => '',
    normalizePingMs: (v) => (typeof v === 'number' && Number.isFinite(v) ? Math.round(v) : null),
    isSelfWhoRow: (item, myNameLower) => Boolean(item && item.name && item.name.toLowerCase() === myNameLower),
    lookupActiveLobbySeatPing: () => null,
    buildPingBars: (v) => ({ node: new MockNode('', 'span'), tooltip: v !== null ? `Ping: ${v} ms` : 'Ping: --' }),
    resolvePlayerPresence: (p) => ({
      dotCls: p.at || 'look',
      statusCls: p.at === 'play' ? 'play' : '',
      isActive: p.at === 'play' || p.at === 'wait',
      detail: p.detail || 'Looking for a game',
      joinCode: p.code || '',
      slot: p.slot || 0,
    }),
    formatMapLabel: (m) => String(m || 'Unknown'),
    parseRoomSlotSafe: () => 0,
    setMobilePlayersDrawer: () => {},
    joinOnlineRoom: () => {},
  };

  vm.runInNewContext(
    `${snippets.map((m) => m[0]).join('\n')}\nthis.api = { resolveSafeAvatarUrl, isAvatarUrlFailed, markAvatarUrlFailed, resolveRenderableAvatarUrl, failedAvatarUrls, AVATAR_FAIL_MAX, AVATAR_FAIL_TTL_MS, parseHubYouPayload, updateProfileHeader, renderSidebarPlayers };`,
    sandbox
  );
  const { api } = sandbox;

  // 1. parseHubYouPayload clears stale avatarUrl when authoritative `pics` omits `pic`
  const picHex1 = '0123456789abcdef0123456789abcdef';
  const picHex2 = 'fedcba9876543210fedcba9876543210';
  const picUrl1 = `https://play.playants.org/hub/pic/${picHex1}.png`;
  const picUrl2 = `https://play.playants.org/hub/pic/${picHex2}.png`;

  const parsedWithPic = api.parseHubYouPayload({ name: 'dAwGy', role: 'admin', pics: 'on', pic: picHex1 }, null);
  assert.equal(parsedWithPic.avatarUrl, picUrl1);

  const parsedPicsOff = api.parseHubYouPayload({ name: 'dAwGy', role: 'admin', pics: 'off' }, parsedWithPic);
  assert.equal(parsedPicsOff.avatarUrl, '', 'pics:"off" without pic must clear stale avatarUrl');

  const parsedPicsBlocked = api.parseHubYouPayload({ name: 'dAwGy', role: 'admin', pics: 'blocked' }, parsedWithPic);
  assert.equal(parsedPicsBlocked.avatarUrl, '', 'pics:"blocked" without pic must clear stale avatarUrl');

  const parsedLegacySame = api.parseHubYouPayload({ name: 'dAwGy', role: 'admin' }, parsedWithPic);
  assert.equal(parsedLegacySame.avatarUrl, picUrl1, 'legacy payload without pics keeps same-user avatarUrl');

  const parsedLegacyOther = api.parseHubYouPayload({ name: 'OtherUser', role: 'none' }, parsedWithPic);
  assert.equal(parsedLegacyOther.avatarUrl, '', 'different user must never inherit previous user avatarUrl');

  // 2. updateProfileHeader preserves unchanged <img> across repeated 2s polls & suppresses failed retries
  state.discordUser = parsedWithPic;
  api.updateProfileHeader();
  assert.equal(imgCreateCount, 1);
  const profileAvatar = domById.get('profileAvatar');
  const firstProfileImg = profileAvatar.childNodes.find((n) => n.tagName === 'IMG');
  assert.ok(firstProfileImg, '#profileAvatar must contain an <img>');
  assert.equal(firstProfileImg.src, picUrl1);
  assert.equal(firstProfileImg.style.opacity, '0', 'img stays hidden over fallback initial until loaded');
  firstProfileImg.onload();
  assert.equal(firstProfileImg.style.opacity, '');
  assert.equal(profileAvatar.childNodes.length, 1, 'fallback initial is removed after img onload');

  // Repeated 2-second poll ticks must NOT recreate <img>
  api.updateProfileHeader();
  api.updateProfileHeader();
  assert.equal(imgCreateCount, 1, 'unchanged polls must not recreate #profileAvatar <img>');
  assert.equal(profileAvatar.childNodes[0], firstProfileImg, 'exact same <img> instance must stay mounted');

  // Nickname change with same avatarUrl updates alt without tearing down <img>
  state.discordUser = { ...parsedWithPic, nick: 'Kestrel' };
  api.updateProfileHeader();
  assert.equal(imgCreateCount, 1, 'nickname update with same avatarUrl must not recreate <img>');
  assert.equal(firstProfileImg.alt, 'Kestrel');

  // Failing avatar URL triggers fallback initial and suppresses retries on subsequent polls
  state.discordUser = { ...parsedWithPic, nick: '', avatarUrl: picUrl2 };
  api.updateProfileHeader();
  assert.equal(imgCreateCount, 2);
  const failingImg = profileAvatar.childNodes.find((n) => n.tagName === 'IMG');
  failingImg.onerror();
  assert.equal(profileAvatar.textContent, 'D');
  assert.equal(api.isAvatarUrlFailed(picUrl2), true);

  api.updateProfileHeader();
  api.updateProfileHeader();
  assert.equal(imgCreateCount, 2, 'failed avatar URL must not be re-requested on subsequent polls');
  assert.equal(profileAvatar.textContent, 'D');

  // 3. renderSidebarPlayers preserves DOM across unchanged 2s polls & suppresses failed avatar retries
  state.discordUser = parsedWithPic;
  state.onlinePlayers = [
    { rowId: 1, name: 'dAwGy', tag: 'bLiNd', role: 'admin', at: 'look', pic: picHex1 },
  ];
  const countBeforeSidebar = imgCreateCount;
  api.renderSidebarPlayers();
  assert.equal(imgCreateCount, countBeforeSidebar + 1, 'initial sidebar render creates 1 avatar <img>');
  const listEl = domById.get('playerList');
  const firstGroup = listEl.firstChild;
  const firstRow = firstGroup.childNodes[1];
  const firstAv = firstRow.childNodes[0];
  const sidebarImg = firstAv.childNodes.find((n) => n.tagName === 'IMG');
  assert.ok(sidebarImg, 'sidebar .p-av must mount <img>');
  assert.equal(sidebarImg.src, picUrl1);
  sidebarImg.onload();
  assert.equal(sidebarImg.style.opacity, '');

  // Repeated unchanged 2s polls must skip clearNode(list) and preserve exact DOM nodes
  api.renderSidebarPlayers();
  api.renderSidebarPlayers();
  api.renderSidebarPlayers();
  assert.equal(imgCreateCount, countBeforeSidebar + 1, 'unchanged sidebar polls must create zero new <img> nodes');
  assert.equal(listEl.firstChild, firstGroup, 'exact same group DOM node must be preserved');
  assert.equal(listEl.firstChild.childNodes[1], firstRow, 'exact same player row DOM node must be preserved');
  assert.equal(firstAv.childNodes[0], sidebarImg, 'exact same sidebar <img> node must be preserved');

  // Switching to a player whose avatar fails: suppresses re-fetching on subsequent redraws
  const picHex3 = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa';
  const picUrl3 = `https://play.playants.org/hub/pic/${picHex3}.png`;
  state.onlinePlayers = [
    { rowId: 2, name: 'Rook', tag: '', role: 'admin', at: 'look', pic: picHex3 },
  ];
  api.renderSidebarPlayers();
  assert.equal(imgCreateCount, countBeforeSidebar + 2);
  const rookAv = listEl.firstChild.childNodes[1].childNodes[0];
  const rookImg = rookAv.childNodes.find((n) => n.tagName === 'IMG');
  rookImg.onerror();
  assert.equal(api.isAvatarUrlFailed(picUrl3), true);
  assert.equal(rookAv.childNodes.some((n) => n.tagName === 'IMG'), false, 'failed <img> must be removed');
  assert.equal(rookAv.childNodes[0].textContent, 'R', 'fallback initial R must remain');

  // Next poll / redraw sees failed cache and never creates another <img> for picUrl3
  api.renderSidebarPlayers();
  api.renderSidebarPlayers();
  assert.equal(imgCreateCount, countBeforeSidebar + 2, 'failed sidebar avatar URL must not retry on subsequent polls');

  // 4. Bounded failed-URL cache evicts above 200 entries and expires after TTL
  for (let i = 0; i < 225; i++) {
    api.markAvatarUrlFailed(`https://play.playants.org/hub/pic/${String(i).padStart(32, '0')}.png`, nowMs + i);
  }
  assert.equal(api.failedAvatarUrls.size, api.AVATAR_FAIL_MAX, 'failed avatar cache must be capped at 200 entries');
  assert.equal(
    api.isAvatarUrlFailed(`https://play.playants.org/hub/pic/${'0'.repeat(32)}.png`, nowMs + 500),
    false,
    'oldest entries must be evicted past AVATAR_FAIL_MAX'
  );
  const newestUrl = `https://play.playants.org/hub/pic/${String(224).padStart(32, '0')}.png`;
  assert.equal(api.isAvatarUrlFailed(newestUrl, nowMs + 500), true);
  assert.equal(api.isAvatarUrlFailed(newestUrl, nowMs + 224 + api.AVATAR_FAIL_TTL_MS), false, 'cache entry must expire after TTL');
});

test('Sidebar ping pipeline: online+ts RTT, presence throttling, who row ping, welcome.me disambiguation, lobby seat RTT cross-population, and dev_stack parity', async () => {
  const vm = require('node:vm');
  const http = require('node:http');
  const { WebSocket } = require('ws');
  const devStackMod = require('../scripts/dev_stack');
  const appJs = readText('renderer/app.js');

  // 1. Live dev_stack.js /hub/ws emits ping in t:"who" rows for dev/prod parity
  const hub = devStackMod.createDevHub();
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;
  try {
    const connectClient = (user, autoPong = false) =>
      new Promise((resolve, reject) => {
        const token = hub.issueSessionToken(user);
        const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
          headers: { Authorization: `Bearer ${token}` },
          autoPong, // Exercise client fallback before a server measurement arrives.
        });
        const msgs = [];
        ws.on('message', (d) => {
          try { msgs.push(JSON.parse(String(d))); } catch (_err) {}
        });
        ws.once('open', () => resolve({ ws, msgs }));
        ws.once('error', reject);
      });
    const alice = await connectClient('PingAlice');
    const bob = await connectClient('PingBob');
    alice.ws.send(JSON.stringify({ t: 'here', at: 'look', ping: 24 }));
    bob.ws.send(JSON.stringify({ t: 'here', at: 'wait', pub: true, map: 'TREASURE.LVL', ping: 0 }));
    await new Promise((r) => setTimeout(r, 50));

    const lastWho = alice.msgs.filter((m) => m.t === 'who').pop();
    assert.ok(lastWho && Array.isArray(lastWho.rows), 'dev_stack must emit t:who frames');
    const aliceRow = lastWho.rows.find((r) => r.name === 'PingAlice');
    const bobRow = lastWho.rows.find((r) => r.name === 'PingBob');
    assert.equal(aliceRow && aliceRow.ping, 24, 'dev_stack who row must preserve numeric ping');
    assert.equal(bobRow && bobRow.ping, 0, 'dev_stack who row must preserve 0 ms localhost ping');
    // #559: a native socket sends no JSON RTT and echoes only control probes.
    const game = await connectClient('NativeGame', true);
    const measured = new Promise((resolve, reject) => {
      const timeout = setTimeout(() => reject(new Error('Missing play RTT')), 2500);
      alice.ws.on('message', function read(data) {
        const msg = JSON.parse(data);
        const row = msg.t === 'who' && msg.rows.find(r => r.name === 'NativeGame');
        if (!row || row.at !== 'play' || !Number.isInteger(row.ping)) return;
        clearTimeout(timeout);
        alice.ws.off('message', read);
        resolve(row.ping);
      });
    });
    game.ws.send(JSON.stringify({ t: 'here', at: 'play', pub: false }));
    assert.ok(await measured >= 0);
    game.ws.close();
    alice.ws.close();
    bob.ws.close();
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }

  // 2. Behavioral VM execution of app.js ping, who, welcome.me, and sidebar rendering logic
  const extractFn = (name) => {
    const re = new RegExp(`function ${name}\\([^)]*\\) \\{[\\s\\S]*?\\n  \\}`);
    const m = re.exec(appJs);
    assert.ok(m, `extract ${name} from app.js`);
    return m[0];
  };

  const makeNode = (tag, cls = '', text = '') => {
    const node = {
      tagName: tag.toUpperCase(),
      className: cls || '',
      textContent: text || '',
      title: '',
      attrs: {},
      style: {},
      childNodes: [],
      get firstChild() { return this.childNodes[0] || null; },
      appendChild(c) { this.childNodes.push(c); return c; },
      setAttribute(k, v) { this.attrs[k] = String(v); },
      addEventListener() {},
    };
    return node;
  };
  const findByClass = (root, clsSub) => {
    const out = [];
    const walk = (n) => {
      if (!n || typeof n !== 'object') return;
      if (typeof n.className === 'string' && n.className.split(/\s+/).includes(clsSub)) out.push(n);
      for (const c of n.childNodes || []) walk(c);
    };
    walk(root);
    return out;
  };

  const playerListNode = makeNode('div');
  let fakeNow = 1_700_000_000_000;
  let presenceCalls = 0;
  let seatCardRenders = 0;
  let sidebarRenders = 0;
  const sentFrames = [];

  const state = {
    activeView: 'lobby',
    sidebarFilter: 'all',
    ws: { readyState: 1, send: (s) => sentFrames.push(JSON.parse(s)) },
    wsConnected: true,
    wsAuthenticated: true,
    wsSawWelcome: false,
    wsPingSentAt: 0,
    myPingMs: null,
    lastHubReportedPingMs: null,
    myWhoRowId: null,
    lastPresenceKey: '',
    discordUser: { name: 'Maple Leaf', nick: 'Maple Leaf', tag: '' },
    playIdentity: { name: '', pass: '', fetchedAt: 0 },
    onlinePlayers: [],
    onlineCount: 0,
    whoRowsById: new Map(),
    globalChatLines: [],
    colorPopover: { el: null },
    settings: { serverUrl: 'https://beta.playants.org' },
    hub: { online: true, lobbies: [], live: [] },
    lobby: {
      connected: true,
      roomCode: 'r1',
      seats: [
        { role: 'you', name: 'Maple Leaf', rtt: 18 },
        { role: 'human', name: '[ANT] Bob', rtt: 46 },
        { role: 'open' },
        { role: 'open' },
      ],
    },
    lobbyClient: null,
  };

  const sandbox = {
    RTT_UNKNOWN_SENTINEL: 0xffff,
    WebSocket: { OPEN: 1 },
    Date: { now: () => fakeNow },
    window: { AntsNameLetters: null },
    document: { createElement: (t) => makeNode(t), createTextNode: (t) => ({ textContent: String(t) }) },
    platform: { normalizeServerUrl: (u) => u },
    chatPlusCtrl: null,
    chatImagesCtrl: null,
    nameSheetCtrl: null,
    state,
    $: (id) => (id === 'playerList' ? playerListNode : makeNode('div')),
    el: (tag, cls, text) => makeNode(tag, cls, text),
    clearNode: (n) => { n.childNodes.length = 0; },
    getActivePlayerName: () => 'Maple Leaf',
    isAdminRole: (r) => r === 'admin',
    isModRole: (r) => r === 'mod',
    resolvePlayerPresence: (p) => ({
      dotCls: p.state || 'look',
      statusCls: p.state === 'look' ? '' : p.state || '',
      isActive: p.state === 'wait' || p.state === 'play',
      detail: p.state === 'wait' ? 'In lobby' : 'Looking for a game',
      joinCode: '',
      slot: 0,
    }),
    getAvatarInitialSafe: (n) => String(n || '?').charAt(0).toUpperCase(),
    resolveSafeAvatarUrl: () => '',
    appendNameWithTagSafe: (elNode, name, tag) => {
      elNode.textContent += tag ? `[${tag}] ${name}` : name;
    },
    appendRoleBadge: () => {},
    parseHubYouPayload: (y) => ({ name: y.name, nick: y.name, tag: '' }),
    markInitialAuthResolved: () => {},
    notifyBrowserAuthPopupComplete: () => {},
    renderPinnedBanner: () => {},
    updateProfileHeader: () => {},
    updateNavStats: () => {},
    refreshPlayIdentity: () => {},
    refreshRejoinMatchOffer: () => {},
    renderLobbyView: () => {},
    renderSeatCards: () => { seatCardRenders++; },
    sendHubPresence: (force) => {
      presenceCalls++;
      sandbox.out.sendCustomPresence({ at: 'look' }, force);
    },
    renderSidebarPlayers: () => {
      sidebarRenders++;
      sandbox.out.renderSidebarPlayersReal();
    },
  };

  const script = [
    extractFn('normalizePingMs'),
    extractFn('pingBarTier'),
    extractFn('buildPingBars'),
    extractFn('stripPlayerNameDecoration'),
    extractFn('isSelfWhoRow'),
    extractFn('lookupActiveLobbySeatPing'),
    extractFn('applyWhoRowsMessage'),
    extractFn('clearOnlinePresenceOnDisconnect'),
    extractFn('sendCustomPresence'),
    extractFn('recordHubPingSample'),
    'function hydrateGlobalChat() {}',
    extractFn('handleGlobalChatMessage'),
    extractFn('renderSidebarPlayers').replace('function renderSidebarPlayers()', 'function renderSidebarPlayersReal()'),
    'this.out = { normalizePingMs, pingBarTier, buildPingBars, stripPlayerNameDecoration, isSelfWhoRow, lookupActiveLobbySeatPing, applyWhoRowsMessage, clearOnlinePresenceOnDisconnect, sendCustomPresence, recordHubPingSample, handleGlobalChatMessage, renderSidebarPlayersReal };',
  ].join('\n');
  vm.runInNewContext(script, sandbox);

  // Welcome captures authoritative row id `me`
  sandbox.out.handleGlobalChatMessage({ t: 'welcome', login: true, you: { name: 'Maple Leaf' }, me: 7, online: 4 });
  assert.equal(state.myWhoRowId, 7, 'welcome.me must set state.myWhoRowId');

  // Unsolicited `online` broadcast without `ts` must NEVER touch myPingMs
  presenceCalls = 0;
  sandbox.out.handleGlobalChatMessage({ t: 'online', n: 5 });
  assert.equal(state.myPingMs, null, 'unsolicited online without ts must not set myPingMs');
  assert.equal(presenceCalls, 0, 'unsolicited online must not push presence');

  // Direct reply `online` WITH `ts` measures RTT, pushes presence on first reading, and refreshes sidebar + seat cards
  seatCardRenders = 0;
  sidebarRenders = 0;
  sandbox.out.handleGlobalChatMessage({ t: 'online', n: 5, ts: fakeNow - 24 });
  assert.equal(state.myPingMs, 24, 'online with ts must measure myPingMs');
  assert.equal(presenceCalls, 1, 'first ping reading must push presence');
  assert.equal(sentFrames[sentFrames.length - 1].ping, 24, 'here frame must include measured ping');
  assert.ok(sidebarRenders >= 1 && seatCardRenders >= 1, 'ping update must refresh sidebar and lobby seat cards');

  // Small jitter within < 15 ms & same bar tier must NOT churn sendHubPresence
  presenceCalls = 0;
  sandbox.out.handleGlobalChatMessage({ t: 'online', n: 5, ts: fakeNow - 31 });
  assert.equal(state.myPingMs, 31);
  assert.equal(presenceCalls, 0, 'small delta within same tier must not trigger here churn');

  // Crossing ping bar bucket (<=50 ping-good -> 54 ping-ok) MUST push presence
  sandbox.out.handleGlobalChatMessage({ t: 'online', n: 5, ts: fakeNow - 54 });
  assert.equal(state.myPingMs, 54);
  assert.equal(presenceCalls, 1, 'bar tier change must push presence');

  // Delta >= 15 ms within same tier (54 -> 72) MUST push presence (also verifies pong path)
  presenceCalls = 0;
  sandbox.out.handleGlobalChatMessage({ t: 'pong', n: 5, ts: fakeNow - 72 });
  assert.equal(state.myPingMs, 72);
  assert.equal(presenceCalls, 1, '>= 15 ms delta must push presence');

  // applyWhoRowsMessage preserves valid ping (including 0 ms), drops invalid sentinels, and removes away rows
  sandbox.out.handleGlobalChatMessage({
    t: 'who',
    full: true,
    n: 5,
    g: 0,
    more: 0,
    rows: [
      { i: 7, name: 'Maple Leaf', at: 'wait', ping: 72 },
      { i: 8, name: 'Maple Leaf', at: 'look', ping: 135 }, // same display name, different account!
      { i: 9, name: 'Bob', tag: 'ANT', at: 'wait', ping: 95 },
      { i: 10, name: 'Carol', at: 'look', ping: 0 },
      { i: 11, name: 'Legacy', at: 'look', ping: 65535 },
      { i: 12, name: 'GoneAway', at: 'away', ping: 20 },
    ],
  });

  const byId = Object.fromEntries(state.onlinePlayers.map((p) => [p.rowId, p]));
  assert.equal(byId[7].ping, 72);
  assert.equal(byId[8].ping, 135);
  assert.equal(byId[9].ping, 95);
  assert.equal(byId[10].ping, 0, 'applyWhoRowsMessage must preserve 0 ms ping');
  assert.equal(byId[11].ping, undefined, 'applyWhoRowsMessage must filter 0xFFFF sentinel');
  assert.equal(byId[12], undefined, 'away row must be dropped');

  // Sidebar ping priority: seatPing ?? (isSelfRow ? myPingMs : null) ?? directHubPing
  const renderedRows = findByClass(playerListNode, 'p-row');
  assert.equal(renderedRows.length, 5);
  const rowInfo = renderedRows.map((r) => {
    const nameEl = findByClass(r, 'p-name-text')[0] || findByClass(r, 'p-name')[0];
    const bars = findByClass(r, 'ping-bars')[0];
    const youBadge = findByClass(r, 'p-you-badge');
    return { text: nameEl.textContent, isYou: youBadge.length > 0, barsCls: bars.className, title: bars.title };
  });

  const selfRendered = rowInfo.find((r) => r.text === 'Maple Leaf' && r.isYou);
  const otherMaple = rowInfo.find((r) => r.text === 'Maple Leaf' && !r.isYou);
  const bobRendered = rowInfo.find((r) => r.text === '[ANT] Bob');
  const carolRendered = rowInfo.find((r) => r.text === 'Carol');
  const legacyRendered = rowInfo.find((r) => r.text === 'Legacy');

  assert.equal(selfRendered && selfRendered.title, 'Ping: 18 ms', 'self row in connected room must match seat.rtt (18 ms)');
  assert.equal(selfRendered && selfRendered.barsCls, 'ping-bars ping-good');
  assert.equal(otherMaple && otherMaple.title, 'Ping: 135 ms', 'duplicate display name with different rowId must keep its own hub ping and not YOU badge');
  assert.equal(otherMaple && otherMaple.barsCls, 'ping-bars ping-fair');
  assert.equal(bobRendered && bobRendered.title, 'Ping: 46 ms', 'room peer row (with clan tag) must cross-populate active lobby seat.rtt (46 ms)');
  assert.equal(bobRendered && bobRendered.barsCls, 'ping-bars ping-good');
  assert.equal(carolRendered && carolRendered.title, 'Ping: <1 ms', '0 ms hub ping renders as <1 ms green');
  assert.equal(legacyRendered && legacyRendered.barsCls, 'ping-bars ping-unknown', 'player without ping renders ping-unknown');

  // Disconnecting from lobby falls back to self myPingMs (72 ms) and Bob direct hub ping (95 ms)
  state.lobby.connected = false;
  sandbox.out.renderSidebarPlayersReal();
  const afterLeaveRows = findByClass(playerListNode, 'p-row').map((r) => ({
    text: (findByClass(r, 'p-name-text')[0] || findByClass(r, 'p-name')[0]).textContent,
    isYou: findByClass(r, 'p-you-badge').length > 0,
    title: findByClass(r, 'ping-bars')[0].title,
  }));
  assert.equal(afterLeaveRows.find((r) => r.text === 'Maple Leaf' && r.isYou).title, 'Ping: 72 ms');
  assert.equal(afterLeaveRows.find((r) => r.text === '[ANT] Bob').title, 'Ping: 95 ms');

  // #559: a minimized launcher's cached 72 ms must yield to live hub updates.
  state.gameRunning = true;
  for (const ping of [33, 0]) {
    sandbox.out.handleGlobalChatMessage({ t: 'who_d', rows: [{ i: 7, name: 'Maple Leaf', at: 'play', ping }] });
    sandbox.out.renderSidebarPlayersReal();
    const self = findByClass(playerListNode, 'p-row').find(r => findByClass(r, 'p-you-badge').length);
    assert.equal(findByClass(self, 'ping-bars')[0].title, ping ? 'Ping: 33 ms' : 'Ping: <1 ms');
  }

  // clearOnlinePresenceOnDisconnect resets authoritative row id and cached ping state
  sandbox.out.clearOnlinePresenceOnDisconnect();
  assert.equal(state.myWhoRowId, null);
  assert.equal(state.myPingMs, null);
  assert.equal(state.lastHubReportedPingMs, null);

  // client.on('room') refreshes sidebar when seat RTT changes
  const roomHandlerMatch = /client\.on\('room', \(room\) => \{[\s\S]*?\n    \}\);/.exec(appJs);
  assert.ok(roomHandlerMatch && roomHandlerMatch[0].includes('renderSidebarPlayers()'), "client.on('room') must refresh sidebar on seat RTT updates");
});

test('Issue #134: Lobby ping resists background/minimized throttling, in-game launch spikes, and Electron disables mainWindow backgroundThrottling', () => {
  const vm = require('node:vm');
  const mainJs = readText('main.js');
  const appJs = readText('renderer/app.js');

  // 1. Electron mainWindow explicitly disables Chromium backgroundThrottling so minimized/occluded lobby stays responsive
  const createWinMatch = /mainWindow = new BrowserWindow\(\{[\s\S]*?webPreferences: \{[\s\S]*?\}\s*,\s*\}\);/.exec(mainJs);
  assert.ok(createWinMatch, 'createWindow mainWindow BrowserWindow config must exist');
  assert.match(
    createWinMatch[0],
    /backgroundThrottling:\s*false/,
    'mainWindow webPreferences must set backgroundThrottling: false'
  );

  // 2. Behavioral VM execution of sendHubPingOn + recordHubPingSample under hidden/throttled & in-game spike conditions
  function extractFn(name) {
    const start = appJs.indexOf(`  function ${name}(`);
    assert.ok(start !== -1, `missing function ${name} in renderer/app.js`);
    let depth = 0;
    let opened = false;
    for (let i = start; i < appJs.length; i++) {
      if (appJs[i] === '{') {
        depth++;
        opened = true;
      } else if (appJs[i] === '}') {
        depth--;
        if (opened && depth === 0) return appJs.slice(start, i + 1);
      }
    }
    throw new Error(`unterminated function ${name}`);
  }

  let fakeNow = 100000;
  let presenceCalls = 0;
  const sentFrames = [];
  const timers = [];
  const doc = { hidden: false };
  const state = {
    ws: { readyState: 1, send(s) { sentFrames.push(JSON.parse(s)); } },
    wsConnected: true,
    wsPingSentAt: 0,
    wsPingSentHidden: false,
    wsPingHiddenSinceSend: false,
    wsPingWarmupTimer: null,
    wsPingSamplesCount: 0,
    wsPingWarmupFirstMs: null,
    wsPingSpikePendingMs: null,
    myPingMs: null,
    lastHubReportedPingMs: null,
    gameRunning: false,
    activeView: 'hub',
    colorPopover: { el: null },
  };
  const sandbox = {
    Date: { now: () => fakeNow },
    Math,
    Number,
    JSON,
    RTT_UNKNOWN_SENTINEL: 0xffff,
    WebSocket: { OPEN: 1 },
    document: doc,
    state,
    setTimeout(fn, ms) {
      const id = timers.length + 1;
      timers.push({ id, fn, ms, cleared: false });
      return id;
    },
    clearTimeout(id) {
      const t = timers.find((x) => x.id === id);
      if (t) t.cleared = true;
    },
    sendHubPresence() { presenceCalls += 1; state.lastHubReportedPingMs = state.myPingMs; },
    renderSidebarPlayers() {},
    renderSeatCards() {},
  };
  const script = [
    extractFn('normalizePingMs'),
    extractFn('pingBarTier'),
    extractFn('sendHubPingOn'),
    extractFn('recordHubPingSample'),
    'this.out = { sendHubPingOn, recordHubPingSample };',
  ].join('\n');
  vm.runInNewContext(script, sandbox);

  // Clean foreground baseline: 28 ms
  sandbox.out.sendHubPingOn(state.ws);
  fakeNow += 28;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), true);
  assert.equal(state.myPingMs, 28);
  assert.equal(presenceCalls, 1);

  // Case A: Window minimized/hidden during ping (e.g. minimized behind fullscreen game or backgrounded browser tab)
  doc.hidden = true;
  sandbox.out.sendHubPingOn(state.ws);
  fakeNow += 540;
  presenceCalls = 0;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), false, 'hidden-window 540ms throttled reading must be ignored');
  assert.equal(state.myPingMs, 28, 'clean foreground baseline must be preserved while hidden');
  assert.equal(presenceCalls, 0, 'inflated hidden-window ping must never be pushed to hub');

  // Case B: Ping sent while visible, then window became hidden mid-flight and visible again before reply
  doc.hidden = false;
  sandbox.out.sendHubPingOn(state.ws);
  state.wsPingHiddenSinceSend = true;
  fakeNow += 470;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), false, 'mid-flight hidden transition must discard throttled sample');
  assert.equal(state.myPingMs, 28);
  assert.equal(presenceCalls, 0);

  // Case C: Active match on a visible window (dual monitor) — single 3D launch/CPU stall spike triggers fast re-probe instead of publishing 480ms
  state.gameRunning = true;
  doc.hidden = false;
  sandbox.out.sendHubPingOn(state.ws);
  fakeNow += 480;
  const beforeTimers = timers.length;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), false, 'one-off in-game spike must wait for confirmation re-probe');
  assert.equal(state.myPingMs, 28, 'myPingMs must not spike on unconfirmed single in-game stall');
  assert.equal(presenceCalls, 0);
  assert.equal(timers.length, beforeTimers + 1, 'confirmation re-probe timer must be scheduled');

  // Re-probe fires and returns clean 34 ms -> keeps normal green ping
  timers[timers.length - 1].fn();
  fakeNow += 34;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), true);
  assert.equal(state.myPingMs, 34);
  assert.equal(state.wsPingSpikePendingMs, null);

  // Sustained real latency spike in-game (260 ms followed by 240 ms) IS published accurately (240 ms)
  sandbox.out.sendHubPingOn(state.ws);
  fakeNow += 260;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), false);
  timers[timers.length - 1].fn();
  fakeNow += 240;
  assert.equal(sandbox.out.recordHubPingSample(state.wsPingSentAt), true);
  assert.equal(state.myPingMs, 240);
  assert.equal(presenceCalls, 1);
});

test('Unified topnav deep links: /?action=settings and /?action=profile open Settings and Name Editor cleanly', () => {
  const vm = require('node:vm');
  const appJs = readText('renderer/app.js');
  const fnMatch = /function applyInitialDeepLinks\(\) \{[\s\S]*?\n  \}/.exec(appJs);
  assert.ok(fnMatch, 'applyInitialDeepLinks() must exist in renderer/app.js');

  function runDeepLink(search, withNameSheet = true) {
    const calls = [];
    const replaced = [];
    const sandbox = {
      URLSearchParams,
      platform: { isElectron: false },
      window: {
        location: { pathname: '/', search, hash: '' },
        history: {
          state: null,
          replaceState: (_st, _title, url) => replaced.push(url),
        },
      },
      historyCtrl: { setPlayerFilter: (name) => calls.push(['historyFilter', name]) },
      getActivePlayerName: () => 'Basil',
      joinOnlineRoom: (code) => calls.push(['joinRoom', code]),
      launchTutorial: () => calls.push(['tutorial']),
      setActiveView: (v) => calls.push(['view', v]),
      modalsCtrl: {
        openHostPrompt: (arg) => calls.push(['hostPrompt', arg]),
        openSettingsModal: (tab) => calls.push(['settings', tab]),
      },
      nameSheetCtrl: withNameSheet ? { open: () => calls.push(['nameSheet']) } : null,
    };
    vm.runInNewContext(`${fnMatch[0]}\napplyInitialDeepLinks();`, sandbox);
    return { calls, replaced };
  }

  const settingsRes = runDeepLink('?action=settings');
  assert.deepEqual(settingsRes.calls, [['settings', 'appearance']]);
  assert.deepEqual(settingsRes.replaced, ['/']);

  const profileRes = runDeepLink('?action=profile', true);
  assert.deepEqual(profileRes.calls, [['nameSheet']]);
  assert.deepEqual(profileRes.replaced, ['/']);

  const profileFallback = runDeepLink('?action=profile', false);
  assert.deepEqual(profileFallback.calls, [['settings', 'account']]);
  assert.deepEqual(profileFallback.replaced, ['/']);

  const playRes = runDeepLink('?action=play');
  assert.deepEqual(playRes.calls, [['hostPrompt', null]]);
  assert.deepEqual(playRes.replaced, ['/']);

  const viewMap = runDeepLink('?view=mapmaker');
  assert.deepEqual(viewMap.calls, [['view', 'mapmaker']]);
  assert.deepEqual(viewMap.replaced, ['/']);
});

test('Spectate presence: at:watch sends Spectating with valid map and renders in Spectating group', () => {
  const vm = require('node:vm');
  const appJs = readText('renderer/app.js');
  const devStackJs = readText('scripts/dev_stack.js');
  assert.match(devStackJs, /VALID_HERE_AT\s*=\s*new Set\([^)]*'watch'/, 'dev_stack VALID_HERE_AT must allow watch');

  const extractFn = (name) => {
    const m = new RegExp(`function ${name}\\([^)]*\\) \\{[\\s\\S]*?\\n  \\}`).exec(appJs);
    assert.ok(m, `${name} must exist in renderer/app.js`);
    return m[0];
  };

  const sent = [];
  const state = {
    ws: { readyState: 1, send: (s) => sent.push(JSON.parse(s)) },
    wsAuthenticated: true,
    gameRunning: true,
    gameLaunchKind: 'spectate',
    spectateMap: 'ISLANDS.LVL',
    myPingMs: null,
    lastHubReportedPingMs: null,
    lastPresenceKey: '',
    activeView: 'hub',
    lobbyClient: null,
    lobby: { connected: false, serverRoom: null, selectedMapName: 'TINY.LVL', slotNumber: 0, roomCode: '' },
  };
  const sandbox = {
    WebSocket: { OPEN: 1 },
    state,
    normalizePingMs: () => null,
    pingBarTier: () => 0,
    syncDiscordPresence: () => {},
    formatMapLabel: (m) => String(m || '').replace(/\.lvl$/i, ''),
  };
  const script = [
    extractFn('validHubMapFile'),
    extractFn('sendCustomPresence'),
    extractFn('sendHubPresence'),
    extractFn('resolvePlayerPresence'),
    'this.out = { sendHubPresence, resolvePlayerPresence };',
  ].join('\n');
  vm.runInNewContext(script, sandbox);

  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'watch', pub: true, map: 'ISLANDS.LVL' });

  state.gameLaunchKind = 'replay';
  state.spectateMap = 'not-a-valid-map';
  sandbox.out.sendHubPresence(true);
  assert.deepEqual(sent.pop(), { t: 'here', at: 'watch', pub: true });

  const withMap = sandbox.out.resolvePlayerPresence({ name: 'Ada', at: 'watch', pub: true, map: 'ISLANDS.LVL' });
  assert.equal(withMap.dotCls, 'watch');
  assert.equal(withMap.statusCls, 'watch');
  assert.equal(withMap.isActive, true);
  assert.equal(withMap.detail, 'Spectating \u00b7 ISLANDS');

  const bare = sandbox.out.resolvePlayerPresence({ name: 'Ada', at: 'watch' });
  assert.equal(bare.dotCls, 'watch');
  assert.equal(bare.detail, 'Spectating');
});

test('Section 26 integration: sidebar [joinBtn?, pingBars, moreBtn] order, chat_talk web/dev_stack wiring, and 3D HUD wrapped chat color', () => {
  const readClient = (rel) => fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
  const html = readClient('renderer/index.html');
  const styles = readClient('renderer/styles.css');
  const appJs = readClient('renderer/app.js');
  const talkJs = readClient('renderer/chat_talk.js');
  const talkCss = readClient('renderer/chat_talk.css');
  const devStack = readClient('scripts/dev_stack.js');
  const dockerfile = fs.readFileSync(path.join(REPO_ROOT, 'Dockerfile'), 'utf8');
  const hudCpp = fs.readFileSync(path.join(REPO_ROOT, 'src', 'ants_app', 'hud_3d_render.cpp'), 'utf8');

  // Web & dev_stack asset wiring + CSP/security checks
  assert.ok(html.includes('href="chat_talk.css"') && html.includes('src="chat_talk.js"'), 'index.html must load chat_talk assets');
  assert.ok(dockerfile.includes('electron-client/renderer/chat_talk.css') && dockerfile.includes('electron-client/renderer/chat_talk.js'), 'Dockerfile must copy chat_talk assets');
  assert.ok(devStack.includes("'/chat_talk.css'") && devStack.includes("'/chat_talk.js'"), 'dev_stack.js must serve chat_talk assets');
  assert.ok(!/\b(?:innerHTML|outerHTML|insertAdjacentHTML|document\.write)\b/.test(talkJs), 'chat_talk.js must have zero XSS sinks');
  assert.ok(!/#db4b13/i.test(talkCss), 'chat_talk.css must have zero legacy #db4b13 orange');

  // Sidebar ping column CSS & DOM order [joinBtn?, pingBars, moreBtn]
  assert.ok(styles.includes('.p-right-meta') && styles.includes('margin-left: auto;'), '.p-right-meta must align right with margin-left: auto');
  assert.ok(styles.includes('width: 22px;') && styles.includes('justify-content: flex-end;'), '.ping-bars must have fixed width 22px');
  const rightMetaIdx = appJs.indexOf("const rightMeta = el('div', 'p-right-meta');");
  const rightMetaBlock = appJs.slice(rightMetaIdx, rightMetaIdx + 1200);
  const joinPos = rightMetaBlock.indexOf('rightMeta.appendChild(joinBtn);');
  const pingPos = rightMetaBlock.indexOf('rightMeta.appendChild(pingBars);');
  const morePos = rightMetaBlock.indexOf('rightMeta.appendChild(moreBtn);');
  assert.ok(joinPos > 0 && pingPos > joinPos && morePos > pingPos, '.p-right-meta must append in exact order [joinBtn?, pingBars, moreBtn]');

  // 3D HUD wrapped chat lines keep team/amber color (no li == 0 gate)
  assert.ok(!hudCpp.includes('li == 0 && item.color'), 'hud_3d_render.cpp must not gate chat color on li == 0');
});
