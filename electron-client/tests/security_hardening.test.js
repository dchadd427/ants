'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { pathToFileURL } = require('node:url');
const { WebSocket } = require('ws');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

const guards = require('../src/security_guards');
const devStack = require('../scripts/dev_stack');

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

test('security_guards: sanitizeSettingsPatch allowlists keys and drops gameBinaryPath & prototype pollution keys', () => {
  const dirty = Object.assign(Object.create(null), {
    playerName: 'Alice',
    theme: 'colony-obsidian',
    closeAction: 'tray',
    gameBinaryPath: '\\\\evil\\share\\pwn.exe',
    serverUrl: 'http://127.0.0.1:8080',
    devMode: true,
    arbitraryKey: 'nope',
    __proto__: { polluted: true },
  });
  const clean = guards.sanitizeSettingsPatch(dirty);
  assert.deepEqual(clean, { playerName: 'Alice', theme: 'colony-obsidian', closeAction: 'tray' });
  assert.equal('gameBinaryPath' in clean, false);
  assert.equal('serverUrl' in clean, false);
  assert.equal('arbitraryKey' in clean, false);
  assert.deepEqual(guards.sanitizeSettingsPatch({ closeAction: 'invalid-mode' }), {});
});

test('security_guards: isSafeExternalUrl blocks dangerous schemes, UNC, userinfo, and packaged cleartext/loopback', () => {
  assert.equal(guards.isSafeExternalUrl('https://github.com/dchadd427/ants', { isPackaged: true }), true);
  assert.equal(guards.isSafeExternalUrl('https://github.com/dchadd427/ants-dist/releases/latest', { isPackaged: true }), true);
  assert.equal(guards.isSafeExternalUrl('http://127.0.0.1:8080/admin', { isPackaged: false }), true);

  const alwaysBlocked = [
    'file:///C:/Windows/System32/calc.exe',
    'javascript:alert(1)',
    'ms-msdt:/id PCWDiagnostic',
    'data:text/html,<script>alert(1)</script>',
    '\\\\attacker\\share\\evil.exe',
    'https://user:pass@example.com/a',
    'https://example.com\\evil',
    'https://example.com/\r\nInjected',
    '//evil.example/path',
    '',
    null,
  ];
  for (const url of alwaysBlocked) {
    assert.equal(guards.isSafeExternalUrl(url, { isPackaged: false }), false, `dev must block ${String(url)}`);
    assert.equal(guards.isSafeExternalUrl(url, { isPackaged: true }), false, `packaged must block ${String(url)}`);
  }

  assert.equal(guards.isSafeExternalUrl('http://example.com', { isPackaged: true }), false);
  assert.equal(guards.isSafeExternalUrl('https://127.0.0.1:8443', { isPackaged: true }), false);

  // L4: allowlisted external hosts open directly; arbitrary https hosts require confirmation prompt
  assert.equal(guards.isAllowlistedExternalUrl('https://playants.org/', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://play.playants.org/matches', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/dchadd427/ants-dist/releases/latest', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/dchadd427/ants/pull/80', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/dchadd427/ants/issues/139', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/dchadd427/ants/releases/tag/v0.29.0', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://discord.gg/example', { isPackaged: true }), true);
  assert.equal(guards.isAllowlistedExternalUrl('https://evil.example.com/phish', { isPackaged: true }), false);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/other/repo', { isPackaged: true }), false);
  assert.equal(guards.isAllowlistedExternalUrl('https://github.com/other/repo/pull/80', { isPackaged: true }), false);
  assert.equal(guards.isAllowlistedExternalUrl('https://playants.org.evil.com/', { isPackaged: true }), false);
  assert.equal(guards.isSafeExternalUrl('https://localhost/test', { isPackaged: true }), false);
});

test('security_guards: isAllowedAuthNavUrl restricts authWindow to server origin + HTTPS Discord hosts', () => {
  const prodOrigin = 'https://play.playants.org';
  assert.equal(guards.isAllowedAuthNavUrl('https://play.playants.org/hub/login?next=home', prodOrigin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAuthNavUrl('https://discord.com/oauth2/authorize?client_id=1', prodOrigin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAuthNavUrl('https://discordapp.com/oauth2/authorize', prodOrigin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAuthNavUrl('https://ptb.discord.com/login', prodOrigin, { isPackaged: true }), true);

  for (const bad of [
    'https://evil.example/phish',
    'https://notdiscord.com/login',
    'https://discord.com.evil.example/oauth2',
    'http://discord.com/oauth2/authorize',
    'https://u:p@discord.com/login',
    'file:///etc/passwd',
    'javascript:alert(1)',
  ]) {
    assert.equal(guards.isAllowedAuthNavUrl(bad, prodOrigin, { isPackaged: true }), false, `auth nav must block ${bad}`);
  }
});

test('security_guards: IPC origin validation, permission handler, companion Host check, and play.pass origin pinning', () => {
  const rendererUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;
  const mainFrame = { url: rendererUrl };
  const subFrame = { url: 'https://play.playants.org/mapmaker' };
  const fakeWebContents = {
    mainFrame,
    getURL: () => rendererUrl,
  };
  const fakeMainWindow = {
    isDestroyed: () => false,
    webContents: fakeWebContents,
  };

  assert.equal(
    guards.isAuthorizedIpcEvent({ sender: fakeWebContents, senderFrame: mainFrame }, fakeMainWindow, rendererUrl),
    true
  );
  assert.equal(
    guards.isAuthorizedIpcEvent({ sender: fakeWebContents, senderFrame: subFrame }, fakeMainWindow, rendererUrl),
    false,
    'subFrame must not be authorized for IPC'
  );
  assert.equal(
    guards.isAuthorizedIpcEvent({ sender: {}, senderFrame: mainFrame }, fakeMainWindow, rendererUrl),
    false,
    'other webContents must not be authorized for IPC'
  );
  assert.equal(
    guards.isAuthorizedIpcEvent(
      { sender: fakeWebContents, senderFrame: { url: `${rendererUrl}?evil=1` } },
      fakeMainWindow,
      rendererUrl
    ),
    false,
    'query-bearing renderer URL must be rejected'
  );

  // Default-deny permissions except clipboard-sanitized-write on mainWindow
  assert.equal(guards.isPermissionAllowed(fakeWebContents, 'clipboard-sanitized-write', fakeMainWindow, rendererUrl), true);
  for (const denied of ['media', 'geolocation', 'notifications', 'clipboard-read', 'openExternal', 'midi']) {
    assert.equal(guards.isPermissionAllowed(fakeWebContents, denied, fakeMainWindow, rendererUrl), false);
  }
  assert.equal(guards.isPermissionAllowed({}, 'clipboard-sanitized-write', fakeMainWindow, rendererUrl), false);

  // Companion Host allowlist prevents DNS rebinding
  assert.equal(guards.validateCompanionHost('127.0.0.1:41998', 41998), true);
  assert.equal(guards.validateCompanionHost('localhost:41998', 41998), true);
  assert.equal(guards.validateCompanionHost('rebind.evil.example:41998', 41998), false);
  assert.equal(guards.validateCompanionHost('127.0.0.1:8080', 41998), false);
  assert.equal(guards.validateCompanionHost('', 41998), false);

  // play.pass exact-origin check
  assert.equal(guards.isSameOriginAsBase('wss://play.playants.org/ws', 'https://play.playants.org'), true);
  assert.equal(guards.isSameOriginAsBase('ws://127.0.0.1:8080/ws', 'http://127.0.0.1:8080'), true);
  assert.equal(guards.isSameOriginAsBase('ws://attacker.example/ws', 'https://play.playants.org'), false);
  assert.equal(guards.isSameOriginAsBase('ws://play.playants.org/ws', 'https://play.playants.org'), false);
  assert.equal(guards.isSameOriginAsBase('wss://u:p@play.playants.org/ws', 'https://play.playants.org'), false);

  // Deep-link room sanitization rejects leading hyphens
  assert.equal(guards.sanitizeDeepLinkRoomStrict('room-7'), 'room-7');
  assert.equal(guards.sanitizeDeepLinkRoomStrict('p3-abcdef123456'), 'p3-abcdef123456');
  assert.equal(guards.sanitizeDeepLinkRoomStrict('--server'), '');
  assert.equal(guards.sanitizeDeepLinkRoomStrict('-flag'), '');
  assert.equal(guards.sanitizeDeepLinkRoomStrict('room 1'), '');
});

test('security_guards: combined webRequest handlers scope strictly to mainWindow & mainFrame', () => {
  const mainFrame = { id: 'main' };
  const subFrame = { id: 'sub' };

  // Only the launcher's actual same-origin WebSocket may carry the moderation cookie.
  const wsMain = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, url: 'wss://play.playants.org/ws', requestHeaders: { Origin: 'file://' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal('Origin' in wsMain, false, '/ws must strip file:// Origin for mainWindow');
  assert.equal('Cookie' in wsMain, false, 'a non-websocket request must never receive hub session cookie');

  for (const frame of [mainFrame, subFrame, null]) {
    const req = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame, resourceType: 'webSocket', url: 'wss://play.playants.org/ws', requestHeaders: { Origin: 'null' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
    );
    assert.equal(req.Cookie, frame === mainFrame ? '__Host-ants_hub=secret' : undefined);
  }

  // The same rules apply to the strictly validated shard suffix.
  for (const shardPath of ['/ws/s1', '/ws/us-east_1', `/ws/${'a'.repeat(32)}`]) {
    const shardMain = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame: mainFrame, resourceType: 'webSocket', url: `wss://play.playants.org${shardPath}`, requestHeaders: { Origin: 'file://' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
    );
    assert.equal('Origin' in shardMain, false, `${shardPath} must strip file:// Origin on pinned origin`);
    assert.equal(shardMain.Cookie, '__Host-ants_hub=secret');
  }

  // Invalid /ws/ subpaths (nested slash, uppercase, trailing slash, dots, >32 chars) must NOT be modified
  for (const badPath of ['/ws/', '/ws/a/b', '/ws/S1', '/ws/s1/', '/ws/a..b', `/ws/${'a'.repeat(33)}`]) {
    const badWs = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame: mainFrame, url: `wss://play.playants.org${badPath}`, requestHeaders: { Origin: 'file://' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
    );
    assert.equal(badWs.Origin, 'file://', `${badPath} must not strip Origin`);
    assert.equal('Cookie' in badWs, false, `${badPath} must never receive hub session cookie`);
  }

  // Foreign origin or scheme downgrade on /ws or /ws/<shard> must NOT strip Origin
  for (const foreignUrl of [
    'wss://evil.example/ws/s1',
    'wss://evil.example/ws',
    'ws://play.playants.org/ws/s1',
    'wss://u:p@play.playants.org/ws/s1',
  ]) {
    const foreignWs = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame: mainFrame, url: foreignUrl, requestHeaders: { Origin: 'file://' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
    );
    assert.equal(foreignWs.Origin, 'file://', `${foreignUrl} must not strip Origin for foreign/downgraded origin`);
    assert.equal('Cookie' in foreignWs, false, `${foreignUrl} must never receive hub session cookie`);
  }

  // /hub/ws stays exact (no /hub/ws/<shard>) and strictly origin-pinned
  for (const badHubUrl of ['wss://play.playants.org/hub/ws/s1', 'wss://evil.example/hub/ws']) {
    const badHub = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame: mainFrame, url: badHubUrl, requestHeaders: { Origin: 'file://' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
    );
    assert.equal(badHub.Origin, 'file://', `${badHubUrl} must not forge Origin`);
    assert.equal(badHub['Sec-Fetch-Site'], undefined, `${badHubUrl} must not forge Sec-Fetch-Site`);
    assert.equal(badHub.Cookie, undefined, `${badHubUrl} must never receive hub session cookie`);
  }

  // /hub/ws rewrites file:// Origin + attaches hub session cookie ONLY for mainWindow + mainFrame
  const hubMain = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, url: 'wss://play.playants.org/hub/ws', requestHeaders: { Origin: 'file://' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(hubMain.Origin, 'https://play.playants.org');
  assert.equal(hubMain['Sec-Fetch-Site'], 'same-origin');
  assert.equal(hubMain.Cookie, '__Host-ants_hub=secret');

  // Other webContents or subFrame must NOT get forged Origin, Cookie, or X-Frame-Options stripping
  const hubOtherWc = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 99, frame: mainFrame, url: 'wss://play.playants.org/hub/ws', requestHeaders: { Origin: 'null' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(hubOtherWc.Origin, 'null');
  assert.equal(hubOtherWc['Sec-Fetch-Site'], undefined);
  assert.equal(hubOtherWc.Cookie, undefined);

  const hubSubFrame = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: subFrame, url: 'wss://play.playants.org/hub/ws', requestHeaders: { Origin: 'null' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(hubSubFrame.Origin, 'null');
  assert.equal(hubSubFrame.Cookie, undefined);

  const mmMain = guards.applyMapMakerEmbedResponseHeaders(
    {
      webContentsId: 10,
      responseHeaders: {
        'X-Frame-Options': ['DENY'],
        'Content-Security-Policy': [
          "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; frame-ancestors 'none'",
        ],
        'Cross-Origin-Embedder-Policy': ['require-corp'],
        'Cross-Origin-Opener-Policy': ['same-origin'],
      },
    },
    { mainWindowId: 10 }
  );
  assert.equal('X-Frame-Options' in mmMain, false);
  assert.equal(
    mmMain['Content-Security-Policy'][0],
    "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'",
    'frame-ancestors must be stripped cleanly (not rewritten to * which excludes file://)'
  );
  assert.ok(!/frame-ancestors/i.test(mmMain['Content-Security-Policy'][0]));
  assert.deepEqual(mmMain['Cross-Origin-Embedder-Policy'], ['require-corp']);
  assert.deepEqual(mmMain['Cross-Origin-Opener-Policy'], ['same-origin']);

  // CSP containing only frame-ancestors is removed cleanly without leaving an empty header
  const mmOnlyFa = guards.applyMapMakerEmbedResponseHeaders(
    {
      webContentsId: 10,
      responseHeaders: {
        'Content-Security-Policy': ["frame-ancestors 'self'"],
      },
    },
    { mainWindowId: 10 }
  );
  assert.equal('Content-Security-Policy' in mmOnlyFa, false);

  const mmOther = guards.applyMapMakerEmbedResponseHeaders(
    {
      webContentsId: 99,
      responseHeaders: {
        'X-Frame-Options': ['DENY'],
        'Content-Security-Policy': ["default-src 'self'; frame-ancestors 'none'"],
      },
    },
    { mainWindowId: 10 }
  );
  assert.deepEqual(mmOther['X-Frame-Options'], ['DENY']);
  assert.ok(mmOther['Content-Security-Policy'][0].includes("frame-ancestors 'none'"));

  // /hub/img/<32hex>(.t)?.<jpg|png|gif> before-send & response headers scope strictly to mainWindow + mainFrame + serverOrigin
  const imgUrl = 'https://play.playants.org/hub/img/0123456789abcdef0123456789abcdef.t.jpg';
  const imgReqMain = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, resourceType: 'image', url: imgUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(imgReqMain['Sec-Fetch-Site'], 'same-origin');

  const imgReqSubFrame = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: subFrame, resourceType: 'image', url: imgUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(imgReqSubFrame['Sec-Fetch-Site'], 'cross-site', 'subFrame must not get same-origin rewrite for /hub/img');

  const imgReqForeign = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, resourceType: 'image', url: 'https://evil.example/hub/img/0123456789abcdef0123456789abcdef.png', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(imgReqForeign['Sec-Fetch-Site'], 'cross-site', 'foreign origin /hub/img must never be rewritten');

  const imgReqQuery = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, resourceType: 'image', url: `${imgUrl}?x=1`, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(imgReqQuery['Sec-Fetch-Site'], 'cross-site', 'query-bearing /hub/img must never be rewritten');

  const imgRespMain = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: mainFrame,
      resourceType: 'image',
      url: imgUrl,
      responseHeaders: {
        'Cross-Origin-Resource-Policy': ['same-origin'],
        'Content-Security-Policy': ["default-src 'none'; sandbox"],
        'X-Content-Type-Options': ['nosniff'],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: 'https://play.playants.org' }
  );
  assert.deepEqual(imgRespMain['Cross-Origin-Resource-Policy'], ['cross-origin']);
  assert.deepEqual(imgRespMain['Content-Security-Policy'], ["default-src 'none'; sandbox"], 'sandbox CSP on /hub/img must stay intact');
  assert.deepEqual(imgRespMain['X-Content-Type-Options'], ['nosniff'], 'nosniff on /hub/img must stay intact');

  const imgRespSubFrame = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: subFrame,
      resourceType: 'image',
      url: imgUrl,
      responseHeaders: { 'Cross-Origin-Resource-Policy': ['same-origin'] },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: 'https://play.playants.org' }
  );
  assert.deepEqual(imgRespSubFrame['Cross-Origin-Resource-Policy'], ['same-origin'], 'subFrame CORP must stay same-origin');

  const mmCombinedMain = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: subFrame,
      resourceType: 'subFrame',
      url: 'https://play.playants.org/mapmaker?theme=colony-obsidian',
      responseHeaders: {
        'X-Frame-Options': ['SAMEORIGIN'],
        'Content-Security-Policy': ["default-src 'self'; object-src 'none'; frame-ancestors 'self'"],
        'Cross-Origin-Embedder-Policy': ['require-corp'],
        'Cross-Origin-Opener-Policy': ['same-origin'],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: 'https://play.playants.org' }
  );
  assert.equal('X-Frame-Options' in mmCombinedMain, false);
  assert.equal(mmCombinedMain['Content-Security-Policy'][0], "default-src 'self'; object-src 'none'");
  assert.ok(!/frame-ancestors/i.test(mmCombinedMain['Content-Security-Policy'][0]));
  assert.deepEqual(mmCombinedMain['Cross-Origin-Embedder-Policy'], ['require-corp']);
  assert.deepEqual(mmCombinedMain['Cross-Origin-Opener-Policy'], ['same-origin']);

  // Map Maker "Connect an AI" (/hub/ai/keys, /hub/ai/keys/revoke, /hub/ai/ws) scoped strictly
  // to the embedded /mapmaker subFrame in mainWindow on serverOrigin
  const mmSubFrame = { url: 'https://play.playants.org/mapmaker?embed=1&theme=colony-obsidian' };
  const otherSameOriginSubFrame = { url: 'https://play.playants.org/play' };
  const foreignSubFrame = { url: 'https://evil.example/mapmaker?embed=1' };

  const aiKeysReq = guards.applyDesktopWsBeforeSendHeaders(
    {
      webContentsId: 10,
      frame: mmSubFrame,
      resourceType: 'xhr',
      url: 'https://play.playants.org/hub/ai/keys',
      requestHeaders: { Origin: 'https://play.playants.org', 'Sec-Fetch-Site': 'cross-site' },
    },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(aiKeysReq['Sec-Fetch-Site'], 'same-origin');
  assert.equal(aiKeysReq.Cookie, '__Host-ants_hub=secret');

  const aiRevokeReq = guards.applyDesktopWsBeforeSendHeaders(
    {
      webContentsId: 10,
      frame: mmSubFrame,
      resourceType: 'xhr',
      url: 'https://play.playants.org/hub/ai/keys/revoke',
      requestHeaders: { Origin: 'https://play.playants.org', 'Sec-Fetch-Site': 'cross-site' },
    },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(aiRevokeReq['Sec-Fetch-Site'], 'same-origin');
  assert.equal(aiRevokeReq.Cookie, '__Host-ants_hub=secret');

  const aiWsReq = guards.applyDesktopWsBeforeSendHeaders(
    {
      webContentsId: 10,
      frame: mmSubFrame,
      resourceType: 'webSocket',
      url: 'wss://play.playants.org/hub/ai/ws',
      requestHeaders: { Origin: 'https://play.playants.org', 'Sec-Fetch-Site': 'cross-site' },
    },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(aiWsReq['Sec-Fetch-Site'], 'same-origin');
  assert.equal(aiWsReq.Cookie, '__Host-ants_hub=secret');

  // Security guardrails: /hub/ai/* must NOT rewrite or attach cookies for mainFrame, non-mapmaker subFrame,
  // foreign subFrame, other webContents, query-bearing URLs, wrong Origin, or wrong resourceType
  for (const [label, details] of [
    ['mainFrame', { webContentsId: 10, frame: mainFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
    ['non-mapmaker subFrame', { webContentsId: 10, frame: otherSameOriginSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
    ['foreign subFrame', { webContentsId: 10, frame: foreignSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
    ['other webContents', { webContentsId: 99, frame: mmSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
    ['query-bearing URL', { webContentsId: 10, frame: mmSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys?x=1', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
    ['foreign Origin', { webContentsId: 10, frame: mmSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/keys', requestHeaders: { Origin: 'https://evil.example', 'Sec-Fetch-Site': 'cross-site' } }],
    ['wrong resourceType on ws', { webContentsId: 10, frame: mmSubFrame, resourceType: 'xhr', url: 'https://play.playants.org/hub/ai/ws', requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } }],
  ]) {
    const blocked = guards.applyDesktopWsBeforeSendHeaders(details, {
      mainWindowId: 10,
      mainFrame,
      httpOrigin: 'https://play.playants.org',
      cookieHeader: '__Host-ants_hub=secret',
    });
    assert.equal(blocked['Sec-Fetch-Site'], 'cross-site', `${label}: must not rewrite Sec-Fetch-Site`);
    assert.equal(blocked.Cookie, undefined, `${label}: must not attach hub session cookie`);
  }

  assert.equal(guards.isHubChatImageUrl(imgUrl, 'https://play.playants.org', false), true);
  assert.equal(guards.isHubChatImageUrl(imgUrl, 'https://play.playants.org', true), false, 'fullOnly must reject .t.jpg');
  assert.equal(guards.isHubChatImageUrl('https://play.playants.org/hub/img/0123456789abcdef0123456789abcdef.png', 'https://play.playants.org', true), true);
  assert.equal(guards.isHubChatImageUrl('https://play.playants.org/hub/img/0123456789abcdef0123456789abcdef.svg', 'https://play.playants.org', false), false);

  // /hub/pic/<32hex>.png Discord avatar before-send & response headers scope strictly to mainWindow + mainFrame + serverOrigin
  const picUrl = 'https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.png';
  assert.equal(guards.HUB_PIC_PATH_RE.test('/hub/pic/0123456789abcdef0123456789abcdef.png'), true);
  assert.equal(guards.isHubPictureUrl(picUrl, 'https://play.playants.org'), true);
  assert.equal(guards.isHubPictureUrl('https://play.playants.org/hub/pic/0123456789abcdef0123456789abcde.png', 'https://play.playants.org'), false, '31-hex pic must fail');
  assert.equal(guards.isHubPictureUrl('https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef0.png', 'https://play.playants.org'), false, '33-hex pic must fail');
  assert.equal(guards.isHubPictureUrl('https://play.playants.org/hub/pic/0123456789ABCDEF0123456789abcdef.png', 'https://play.playants.org'), false, 'uppercase hex pic must fail');
  assert.equal(guards.isHubPictureUrl('https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.jpg', 'https://play.playants.org'), false, 'non-.png pic must fail');
  assert.equal(guards.isHubPictureUrl('https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.svg', 'https://play.playants.org'), false, 'svg pic must fail');
  assert.equal(guards.isHubPictureUrl(`${picUrl}?x=1`, 'https://play.playants.org'), false, 'query-bearing pic must fail');
  assert.equal(guards.isHubPictureUrl(`${picUrl}#frag`, 'https://play.playants.org'), false, 'hash-bearing pic must fail');
  assert.equal(guards.isHubPictureUrl('https://user:pass@play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.png', 'https://play.playants.org'), false, 'userinfo pic must fail');
  assert.equal(guards.isHubPictureUrl('https://evil.example/hub/pic/0123456789abcdef0123456789abcdef.png', 'https://play.playants.org'), false, 'foreign origin pic must fail');

  const picReqMain = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: mainFrame, resourceType: 'image', url: picUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org', cookieHeader: '__Host-ants_hub=secret' }
  );
  assert.equal(picReqMain['Sec-Fetch-Site'], 'same-origin');
  assert.equal(picReqMain.Cookie, undefined, '/hub/pic must never attach session cookies');

  const picReqSubFrame = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 10, frame: subFrame, resourceType: 'image', url: picUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(picReqSubFrame['Sec-Fetch-Site'], 'cross-site', 'subFrame must not get same-origin rewrite for /hub/pic');

  const picReqOtherWin = guards.applyDesktopWsBeforeSendHeaders(
    { webContentsId: 99, frame: mainFrame, resourceType: 'image', url: picUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
    { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
  );
  assert.equal(picReqOtherWin['Sec-Fetch-Site'], 'cross-site', 'non-mainWindow must not get same-origin rewrite for /hub/pic');

  for (const badPicUrl of [
    'https://evil.example/hub/pic/0123456789abcdef0123456789abcdef.png',
    `${picUrl}?v=1`,
    'https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.jpg',
    'https://play.playants.org/hub/pic/0123456789abcdef.png',
  ]) {
    const req = guards.applyDesktopWsBeforeSendHeaders(
      { webContentsId: 10, frame: mainFrame, resourceType: 'image', url: badPicUrl, requestHeaders: { 'Sec-Fetch-Site': 'cross-site' } },
      { mainWindowId: 10, mainFrame, httpOrigin: 'https://play.playants.org' }
    );
    assert.equal(req['Sec-Fetch-Site'], 'cross-site', `invalid /hub/pic URL must not be rewritten: ${badPicUrl}`);
  }

  const picRespMain = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: mainFrame,
      resourceType: 'image',
      url: picUrl,
      responseHeaders: {
        'Cross-Origin-Resource-Policy': ['same-origin'],
        'Content-Security-Policy': ["default-src 'none'; sandbox"],
        'X-Content-Type-Options': ['nosniff'],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: 'https://play.playants.org' }
  );
  assert.deepEqual(picRespMain['Cross-Origin-Resource-Policy'], ['cross-origin']);
  assert.deepEqual(picRespMain['Content-Security-Policy'], ["default-src 'none'; sandbox"], 'sandbox CSP on /hub/pic must stay intact');
  assert.deepEqual(picRespMain['X-Content-Type-Options'], ['nosniff'], 'nosniff on /hub/pic must stay intact');

  for (const badCase of [
    { frame: subFrame, webContentsId: 10, url: picUrl, why: 'subFrame' },
    { frame: mainFrame, webContentsId: 99, url: picUrl, why: 'other window' },
    { frame: mainFrame, webContentsId: 10, url: 'https://evil.example/hub/pic/0123456789abcdef0123456789abcdef.png', why: 'foreign origin' },
    { frame: mainFrame, webContentsId: 10, url: `${picUrl}?x=1`, why: 'query string' },
    { frame: mainFrame, webContentsId: 10, url: 'https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.jpg', why: 'wrong extension' },
  ]) {
    const resp = guards.applyDesktopResponseHeaders(
      {
        webContentsId: badCase.webContentsId,
        frame: badCase.frame,
        resourceType: 'image',
        url: badCase.url,
        responseHeaders: { 'Cross-Origin-Resource-Policy': ['same-origin'] },
      },
      { mainWindowId: 10, mainFrame, serverOrigin: 'https://play.playants.org' }
    );
    assert.deepEqual(resp['Cross-Origin-Resource-Policy'], ['same-origin'], `/hub/pic CORP must stay same-origin for ${badCase.why}`);
  }
});

test('security_guards: findGameBinarySafe ignores configuredPath in packaged mode and includes resources/bin/ants on POSIX', () => {
  const existingWin = new Set([
    path.join('C:\\Evil', 'pwn.exe'),
    path.join('C:\\App\\resources', 'bin', 'ants.exe'),
  ]);
  assert.equal(
    guards.findGameBinarySafe({
      configuredPath: path.join('C:\\Evil', 'pwn.exe'),
      isPackaged: true,
      resourcesPath: 'C:\\App\\resources',
      repoRoot: 'C:\\Repo',
      platform: 'win32',
      isFileFn: (p) => existingWin.has(p),
    }),
    path.join('C:\\App\\resources', 'bin', 'ants.exe')
  );

  const macBin = path.join('/Applications/Ants.app/Contents/Resources', 'bin', 'ants');
  const existingMac = new Set(['/tmp/evil', macBin]);
  assert.equal(
    guards.findGameBinarySafe({
      configuredPath: '/tmp/evil',
      isPackaged: true,
      resourcesPath: '/Applications/Ants.app/Contents/Resources',
      repoRoot: '/repo',
      platform: 'darwin',
      isFileFn: (p) => existingMac.has(p),
    }),
    macBin
  );
});

test('dev_stack.js security: loopback default, CORS/WS origin enforcement, X-Client-Address non-trust, room_colors auth/ownership, session scope, and real OAuth non-bypass', async () => {
  assert.equal(devStack.LISTEN_HOST, '127.0.0.1');
  assert.equal(devStack.clientAddressOf({ headers: { 'x-client-address': '9.9.9.9' }, socket: { remoteAddress: '127.0.0.1' } }), '127.0.0.1');
  assert.equal(devStack.isSafeWebUpstreamPath('/play'), true);
  assert.equal(devStack.isSafeWebUpstreamPath('/index.wasm'), true);
  assert.equal(devStack.isSafeWebUpstreamPath('/../secret'), false);
  assert.equal(devStack.isSafeWebUpstreamPath('/admin/api/ban'), false);
  assert.equal(devStack.isSafeWebUpstreamPath('/test_3d'), false);
  assert.equal(devStack.isSafeWebUpstreamPath('/test_3d/'), false);

  // 1. Test real Discord OAuth mode: ?dev=1 bypass is blocked and /hub/login/confirm redirects with prompt=consent
  const oauthHub = devStack.createDevHub({
    discordCfg: {
      enabled: true,
      clientId: '123456',
      clientSecret: 'super-secret-value',
      redirectUri: 'http://127.0.0.1:8080/hub/callback',
      rolesConfigured: false,
    },
  });
  const oauthSrv = http.createServer(async (req, res) => {
    const parsedUrl = new URL(req.url, 'http://127.0.0.1');
    const handled = await oauthHub.handleHttp(req, res, parsedUrl);
    if (!handled) {
      res.writeHead(404);
      res.end();
    }
  });
  oauthSrv.on('upgrade', (req, socket, head) => oauthHub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => oauthSrv.listen(0, '127.0.0.1', resolve));
  const port = oauthSrv.address().port;
  const base = `http://127.0.0.1:${port}`;

  try {
    // Dead /hub/auth-poll removed
    const deadPoll = await fetch(`${base}/hub/auth-poll?nonce=abc`);
    assert.equal(deadPoll.status, 404);

    // Untrusted Origin does NOT receive reflected CORS headers
    const evilCors = await fetch(`${base}/hub/me`, { headers: { Origin: 'https://evil.example' } });
    assert.equal(evilCors.headers.get('access-control-allow-origin'), null);
    assert.equal(evilCors.headers.get('access-control-allow-credentials'), null);

    // Loopback Origin DOES receive exact CORS header + public discord_client_id (never clientSecret)
    const goodCors = await fetch(`${base}/hub/me`, { headers: { Origin: base } });
    assert.equal(goodCors.headers.get('access-control-allow-origin'), base);
    assert.equal(goodCors.headers.get('access-control-allow-credentials'), 'true');
    const meRaw = await goodCors.text();
    const meJson = JSON.parse(meRaw);
    assert.equal(meJson.discord_client_id, '123456');
    assert.ok(!meRaw.includes('super-secret-value'), '/hub/me must never leak clientSecret');

    // ?dev=1 bypass must NOT render dev presets when Discord OAuth is configured (redirects to Discord)
    const bypassGet = await fetch(`${base}/hub/login?dev=1`, { redirect: 'manual' });
    assert.equal(bypassGet.status, 302);
    assert.ok((bypassGet.headers.get('location') || '').startsWith('https://discord.com/oauth2/authorize'));

    // POST /hub/login dev bypass rejected with 403 when Discord OAuth is configured
    const bypassPost = await fetch(`${base}/hub/login`, {
      method: 'POST',
      headers: { Origin: base, 'Content-Type': 'application/x-www-form-urlencoded' },
      body: 'user=AdminBypass',
    });
    assert.equal(bypassPost.status, 403);

    // Desktop OAuth confirmation flow: CSP allows 302 redirect to https://discord.com, reload is idempotent,
    // and expired/invalid confirm returns a real error page (never "Signed in as" or window.close()).
    const startRes = await fetch(`${base}/hub/desktop/start`, { method: 'POST' });
    assert.equal(startRes.status, 200);
    const started = await startRes.json();
    const confirmGet = await fetch(started.login_url, { redirect: 'manual' });
    assert.equal(confirmGet.status, 200);
    const confirmCsp = confirmGet.headers.get('content-security-policy') || '';
    assert.ok(confirmCsp.includes("base-uri 'none'"), `confirm CSP must include base-uri 'none': ${confirmCsp}`);
    assert.ok(
      confirmCsp.includes("form-action 'self' https://discord.com"),
      `confirm CSP must permit https://discord.com redirect: ${confirmCsp}`
    );
    const csrfMatch = /ants_dev_oauth_state=([0-9a-f]{32})/.exec(confirmGet.headers.get('set-cookie') || '');
    assert.ok(csrfMatch);
    const desktopCode = new URL(started.login_url).searchParams.get('desktop');

    // Reopening / reloading confirmation page with existing cookie reuses the same confirm token.
    const confirmReload = await fetch(started.login_url, {
      redirect: 'manual',
      headers: { Cookie: `ants_dev_oauth_state=${csrfMatch[1]}` },
    });
    assert.equal(confirmReload.status, 200);
    const reloadCsrf = /ants_dev_oauth_state=([0-9a-f]{32})/.exec(confirmReload.headers.get('set-cookie') || '');
    assert.ok(reloadCsrf);
    assert.equal(reloadCsrf[1], csrfMatch[1], 'confirm reload must reuse valid confirm token cookie');

    const confirmPost = await fetch(`${base}/hub/login/confirm`, {
      method: 'POST',
      redirect: 'manual',
      headers: {
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: `ants_dev_oauth_state=${csrfMatch[1]}`,
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: `code=${encodeURIComponent(desktopCode)}&csrf=${encodeURIComponent(csrfMatch[1])}`,
    });
    assert.equal(confirmPost.status, 302);
    const redirectLoc = new URL(confirmPost.headers.get('location'));
    assert.equal(redirectLoc.hostname, 'discord.com');
    assert.equal(redirectLoc.searchParams.get('prompt'), 'consent');
    assert.ok(confirmCsp.includes(redirectLoc.origin), `confirm CSP form-action must permit ${redirectLoc.origin}`);

    // Replaying consumed confirmation returns 403 error HTML (NOT "Signed in as", NO window.close(), strict CSP).
    const replayConfirm = await fetch(`${base}/hub/login/confirm`, {
      method: 'POST',
      redirect: 'manual',
      headers: {
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: `ants_dev_oauth_state=${csrfMatch[1]}`,
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: `code=${encodeURIComponent(desktopCode)}&csrf=${encodeURIComponent(csrfMatch[1])}`,
    });
    assert.equal(replayConfirm.status, 403);
    const replayHtml = await replayConfirm.text();
    assert.ok(!replayHtml.includes('Signed in as'), 'error HTML must never render "Signed in as"');
    assert.ok(!replayHtml.includes('window.close'), 'error HTML must never call window.close()');
    const replayCsp = replayConfirm.headers.get('content-security-policy') || '';
    assert.ok(replayCsp.includes("form-action 'none'"), `error HTML must use strict form-action 'none': ${replayCsp}`);

    // clientAddressOf normalizes IPv6/mapped loopback addresses to 127.0.0.1.
    assert.equal(devStack.clientAddressOf({ socket: { remoteAddress: '::1' }, headers: {} }), '127.0.0.1');
    assert.equal(devStack.clientAddressOf({ socket: { remoteAddress: '::ffff:127.0.0.1' }, headers: {} }), '127.0.0.1');
    assert.equal(devStack.clientAddressOf({ socket: { remoteAddress: '127.0.0.1' }, headers: {} }), '127.0.0.1');

    // Regression: when discordCfg.enabled AND allowDevBypass=true, confirming without user field still redirects to Discord
    const bypassOAuthHub = devStack.createDevHub({
      allowDevBypass: true,
      discordCfg: {
        enabled: true,
        clientId: '123456',
        clientSecret: 'super-secret-value',
        redirectUri: 'http://127.0.0.1:8080/hub/callback',
        rolesConfigured: false,
      },
    });
    const bypassSrv = http.createServer(async (req, res) => {
      const parsedUrl = new URL(req.url, 'http://127.0.0.1');
      if (!(await bypassOAuthHub.handleHttp(req, res, parsedUrl))) {
        res.writeHead(404);
        res.end();
      }
    });
    await new Promise((resolve) => bypassSrv.listen(0, '127.0.0.1', resolve));
    const bypassBase = `http://127.0.0.1:${bypassSrv.address().port}`;
    try {
      const bStart = await (await fetch(`${bypassBase}/hub/desktop/start`, { method: 'POST' })).json();
      const bGet = await fetch(bStart.login_url, { redirect: 'manual' });
      assert.equal(bGet.status, 200);
      const bCsrf = /ants_dev_oauth_state=([0-9a-f]{32})/.exec(bGet.headers.get('set-cookie') || '');
      assert.ok(bCsrf);
      const bCode = new URL(bStart.login_url).searchParams.get('desktop');
      const bPost = await fetch(`${bypassBase}/hub/login/confirm`, {
        method: 'POST',
        redirect: 'manual',
        headers: {
          Origin: bypassBase,
          'Sec-Fetch-Site': 'same-origin',
          Cookie: `ants_dev_oauth_state=${bCsrf[1]}`,
          'Content-Type': 'application/x-www-form-urlencoded',
        },
        body: `code=${encodeURIComponent(bCode)}&csrf=${encodeURIComponent(bCsrf[1])}`,
      });
      assert.equal(bPost.status, 302);
      const bLoc = new URL(bPost.headers.get('location'));
      assert.equal(bLoc.hostname, 'discord.com');
      assert.equal(bLoc.searchParams.get('prompt'), 'consent');
    } finally {
      bypassOAuthHub.close();
      await new Promise((resolve) => bypassSrv.close(resolve));
    }

    // Session scope isolation: web cookie token rejected on /hub/desktop/me; desktop Bearer rejected as web cookie
    const webToken = oauthHub.issueWebSessionToken('WebUser');
    const webAsBearer = await fetch(`${base}/hub/desktop/me`, {
      headers: { Authorization: `Bearer ${webToken}` },
    });
    assert.equal(webAsBearer.status, 401, 'web session token must not work as desktop Bearer');

    // /hub/ws rejects foreign Origin with HTTP 403
    await assert.rejects(
      () =>
        new Promise((resolve, reject) => {
          const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
            headers: { Origin: 'https://evil.example' },
          });
          ws.once('open', () => {
            ws.close();
            resolve();
          });
          ws.once('error', reject);
        }),
      /403/
    );

    // room_colors rejects unauthenticated guests and non-owner overwrites
    const connectWs = (headers) =>
      new Promise((resolve, reject) => {
        const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, headers ? { headers } : undefined);
        const msgs = [];
        ws.on('message', (d) => {
          try { msgs.push(JSON.parse(String(d))); } catch (_err) {}
        });
        ws.once('open', () => resolve({ ws, msgs }));
        ws.once('error', reject);
      });

    const guest = await connectWs();
    const owner = await connectWs({ Authorization: `Bearer ${oauthHub.issueSessionToken('OwnerOne')}` });
    const intruder = await connectWs({ Authorization: `Bearer ${oauthHub.issueSessionToken('IntruderTwo')}` });
    const sleep = (ms) => new Promise((r) => setTimeout(r, ms));
    await sleep(40);

    guest.ws.send(JSON.stringify({ t: 'room_colors', room: 'p5-secret123456', colors: ['#9b59b6', '', '', ''] }));
    owner.ws.send(JSON.stringify({ t: 'room_colors', room: 'p5-secret123456', colors: ['#06b6d4', '', '', ''] }));
    await sleep(50);
    assert.ok(guest.msgs.some((m) => m.t === 'err' && m.code === 'login'), 'unauthenticated room_colors must return err:login');

    intruder.ws.send(JSON.stringify({ t: 'room_colors', room: 'p5-secret123456', colors: ['#ff0000', '', '', ''] }));
    await sleep(50);
    assert.ok(intruder.msgs.some((m) => m.t === 'err' && m.code === 'forbidden'), 'non-owner room_colors write must return err:forbidden');

    guest.ws.close();
    owner.ws.close();
    intruder.ws.close();
  } finally {
    oauthHub.close();
    await new Promise((resolve) => oauthSrv.close(resolve));
  }
});

test('packaging, version sync, main.js, preload.js, and renderer hardening checks', () => {
  const rootVersion = fs.readFileSync(path.join(REPO_ROOT, 'VERSION'), 'utf8').trim();
  const pkg = JSON.parse(readClient('package.json'));
  const mainJs = readClient('main.js');
  const preloadJs = readClient('preload.js');
  const indexHtml = readClient('renderer/index.html');
  const appJs = readClient('renderer/app.js');
  const bridgeJs = readClient('renderer/platform_bridge.js');
  const detailJs = readClient('renderer/match_detail.js');
  const lobbyPoolJs = readClient('src/lobby_pool.js');

  // Packaging & VERSION sync
  assert.equal(pkg.version, rootVersion, 'package.json version must match repo root VERSION');
  assert.equal(pkg.dependencies && pkg.dependencies.ws, undefined, 'ws must not be in production dependencies');
  assert.ok(pkg.devDependencies && pkg.devDependencies.ws, 'ws must be in devDependencies');
  assert.ok(pkg.devDependencies && pkg.devDependencies['electron-builder'], 'electron-builder must be in devDependencies');
  assert.ok(pkg.build.files.includes('!src/preview_cache_3d.js'), 'build.files must exclude preview_cache_3d.js');
  assert.equal(pkg.build.publish && pkg.build.publish[0] && pkg.build.publish[0].owner, 'dchadd427', 'publish[0].owner must be dchadd427');
  assert.equal(pkg.build.publish && pkg.build.publish[0] && pkg.build.publish[0].repo, 'ants', 'publish[0].repo must be ants');
  const winExtraTargets = (pkg.build.win && pkg.build.win.extraResources ? pkg.build.win.extraResources : []).map((e) => e && e.to);
  for (const binFile of ['bin/ants.exe', 'bin/SDL2.dll', 'bin/SDL2_ttf.dll']) {
    assert.ok(winExtraTargets.includes(binFile), `build.win.extraResources must include ${binFile}`);
  }
  const rootExtra = Array.isArray(pkg.build.extraResources) ? pkg.build.extraResources : [];
  const assetsExtra = rootExtra.find((e) => e && e.from === '../assets' && e.to === 'assets');
  assert.ok(assetsExtra, 'build.extraResources must stage ../assets to assets');
  assert.ok(
    Array.isArray(assetsExtra.filter) && assetsExtra.filter.includes('!models_3d/*.gz'),
    'build.extraResources assets filter must exclude !models_3d/*.gz'
  );
  assert.equal(pkg.build.nsis && pkg.build.nsis.oneClick, false, 'build.nsis.oneClick must be false for assisted setup wizard');
  assert.equal(pkg.build.nsis && pkg.build.nsis.allowToChangeInstallationDirectory, true, 'build.nsis.allowToChangeInstallationDirectory must be true');
  assert.equal(pkg.build.nsis && pkg.build.nsis.perMachine, false, 'build.nsis.perMachine must be false (default per-user)');
  assert.equal(pkg.build.nsis && pkg.build.nsis.createDesktopShortcut, false, 'build.nsis.createDesktopShortcut must be false so installer.nsh controls both desktop shortcuts');
  assert.equal(pkg.build.nsis && pkg.build.nsis.createStartMenuShortcut, true, 'build.nsis.createStartMenuShortcut must remain true');
  assert.equal(pkg.build.nsis && pkg.build.nsis.runAfterFinish, true, 'build.nsis.runAfterFinish must remain true for silent updater compatibility');
  assert.equal(pkg.build.nsis && pkg.build.nsis.include, 'build/installer.nsh', 'build.nsis.include must reference build/installer.nsh');
  const installerNsh = readClient('build/installer.nsh');
  assert.ok(installerNsh.includes('!macro customInit'), 'installer.nsh must define customInit macro');
  assert.ok(installerNsh.includes('!macro customPageAfterChangeDir'), 'installer.nsh must define customPageAfterChangeDir macro');
  assert.ok(installerNsh.includes('!macro customInstall'), 'installer.nsh must define customInstall macro');
  assert.ok(installerNsh.includes('!macro customFinishPage'), 'installer.nsh must define customFinishPage macro');
  assert.ok(installerNsh.includes('!macro customUnInstall'), 'installer.nsh must define customUnInstall macro');
  assert.ok(
    installerNsh.includes('CreateShortcut "$DESKTOP\\Ants.lnk" "$INSTDIR\\resources\\bin\\ants.exe" \'--data-root "$INSTDIR\\resources"\' "$INSTDIR\\resources\\assets\\ui_3d\\ants_3d.ico"'),
    'installer.nsh must create Desktop Ants.lnk targeting ants.exe with --data-root'
  );
  assert.ok(
    installerNsh.includes('CreateShortcut "$SMPROGRAMS\\Ants.lnk" "$INSTDIR\\resources\\bin\\ants.exe" \'--data-root "$INSTDIR\\resources"\' "$INSTDIR\\resources\\assets\\ui_3d\\ants_3d.ico"'),
    'installer.nsh must create Start Menu Ants.lnk targeting ants.exe with --data-root'
  );
  assert.ok(installerNsh.includes('Delete "$DESKTOP\\Ants.lnk"'), 'installer.nsh must remove Desktop Ants.lnk on uninstall');
  assert.ok(installerNsh.includes('Delete "$SMPROGRAMS\\Ants.lnk"'), 'installer.nsh must remove Start Menu Ants.lnk on uninstall');
  assert.ok(indexHtml.includes('href="https://github.com/dchadd427/ants/releases/latest"'), 'index.html Download App link must point to dchadd427/ants');
  assert.ok(indexHtml.includes(`v${rootVersion}`), 'index.html version chip must match VERSION');
  assert.ok(bridgeJs.includes(`APP_VERSION = '${rootVersion}'`), 'platform_bridge.js APP_VERSION must match VERSION');

  // main.js & preload.js hardening
  assert.ok(mainJs.includes('sandbox: true'), 'mainWindow must enable sandbox: true');
  assert.ok(!mainJs.includes('sandbox: false'), 'main.js must not disable sandbox');
  assert.ok(mainJs.includes("on('will-navigate'"), 'main.js must guard will-navigate');
  assert.ok(mainJs.includes("on('will-attach-webview'"), 'main.js must block webview attachment');
  assert.ok(mainJs.includes('setWindowOpenHandler'), 'main.js must register setWindowOpenHandler');
  assert.ok(mainJs.includes('setPermissionRequestHandler'), 'main.js must register setPermissionRequestHandler');
  assert.ok(mainJs.includes('setPermissionCheckHandler'), 'main.js must register setPermissionCheckHandler');
  assert.ok(mainJs.includes('assertAuthorizedIpc(event)'), 'main.js must validate IPC sender origin');
  assert.ok(!mainJs.includes('dialog:pickBinary'), 'dead dialog:pickBinary IPC must be removed');
  assert.ok(!mainJs.includes('window:control'), 'dead window:control IPC must be removed');
  assert.ok(!preloadJs.includes('pickBinary'), 'preload.js must not expose pickBinary');
  assert.ok(!preloadJs.includes('windowControl'), 'preload.js must not expose windowControl');
  assert.ok(!mainJs.includes('executeJavaScript('), 'double deep-link executeJavaScript dispatch must be removed');
  assert.ok(mainJs.includes('/hub/logout'), 'logoutDiscord must call POST /hub/logout');
  assert.ok(mainJs.includes('temp-replays'), 'temp replays must be staged in private userData/temp-replays');
  assert.ok(mainJs.includes('redactSensitiveArgs'), 'main.js must redact sensitive CLI args');
  assert.ok(mainJs.includes("powerMonitor.on('resume'"), 'main.js must wake renderer on powerMonitor resume');
  assert.ok(mainJs.includes("mainWindow.on('restore'"), 'main.js must wake renderer on window restore');
  assert.ok(preloadJs.includes('onSystemWake'), 'preload.js must expose onSystemWake');

  // Verify only ONE webRequest.onBeforeSendHeaders and ONE webRequest.onHeadersReceived registration in main.js
  const beforeSendMatches = mainJs.match(/\.webRequest\.onBeforeSendHeaders\(/g) || [];
  assert.equal(beforeSendMatches.length, 1, 'main.js must register a single combined onBeforeSendHeaders listener');
  assert.ok(mainJs.includes('`${wsOrigin}/ws/*`'), 'main.js must include /ws/* in onBeforeSendHeaders filter for shard routing');
  assert.ok(mainJs.includes('`${httpOrigin}/ws/*`'), 'main.js must include http /ws/* in onBeforeSendHeaders filter for shard routing');
  assert.ok(!mainJs.includes('/hub/ws/*'), 'main.js must keep /hub/ws exact (never /hub/ws/*)');
  const headersReceivedMatches = mainJs.match(/\.webRequest\.onHeadersReceived\(/g) || [];
  assert.equal(headersReceivedMatches.length, 1, 'main.js must register a single combined onHeadersReceived listener');
  assert.ok(mainJs.includes("ipcMain.handle('hub:uploadImage'"), 'main.js must register authorized hub:uploadImage IPC');
  assert.ok(mainJs.includes("ipcMain.handle('hub:saveChatImage'"), 'main.js must register authorized hub:saveChatImage IPC');
  assert.ok(mainJs.includes("ipcMain.handle('hub:fetchPlayIdentity'"), 'main.js must register authorized hub:fetchPlayIdentity IPC');
  assert.ok(mainJs.includes("ipcMain.handle('window:resolveClose'"), 'main.js must register authorized window:resolveClose IPC');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('hub:uploadImage'"), 'preload.js must expose uploadChatImage');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('hub:saveChatImage'"), 'preload.js must expose saveChatImage');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('hub:fetchPlayIdentity'"), 'preload.js must expose fetchHubPlayIdentity');
  assert.ok(preloadJs.includes("ipcRenderer.invoke('window:resolveClose'"), 'preload.js must expose resolveWindowClose');
  assert.ok(preloadJs.includes('onCloseRequested'), 'preload.js must expose onCloseRequested');

  // Renderer CSP, iframe sandbox, postMessage origin, room code rotation, dead code cleanup
  assert.match(indexHtml, /<meta\s+http-equiv="Content-Security-Policy"\s+content="[^"]*script-src 'self'[^"]*img-src 'self' data: blob: https:\/\/play\.playants\.org[^"]*connect-src 'self' https:\/\/play\.playants\.org wss:\/\/play\.playants\.org[^"]*frame-src 'self' https:\/\/play\.playants\.org[^"]*object-src 'none'[^"]*base-uri 'none'/, 'index.html must define strict CSP pinned to play.playants.org with blob: in img-src and frame-src self');
  assert.ok(!indexHtml.includes('beta.playants.org'), 'index.html CSP must not reference beta.playants.org');
  assert.ok(!indexHtml.includes('*.playants.org'), 'index.html CSP must not widen to wildcard *.playants.org');
  const iframeMatch = /<iframe\b[^>]*id="mapMakerFrame"[^>]*>/i.exec(indexHtml);
  assert.ok(iframeMatch, '#mapMakerFrame must exist');
  assert.match(iframeMatch[0], /sandbox="allow-scripts allow-same-origin allow-forms allow-downloads"/i);
  assert.ok(!/allow-top-navigation/i.test(iframeMatch[0]), '#mapMakerFrame must not enable allow-top-navigation');

  assert.ok(!appJs.includes("postMessage({ type: 'ants-theme', theme: themeId }, '*')"), 'postMessage must not use wildcard targetOrigin');
  assert.ok(!appJs.includes('function generateRoomCode('), 'duplicate generateRoomCode must be removed from app.js');
  assert.ok(!appJs.includes("$('sidebarConnLabel')"), 'dead sidebarConnLabel lookup must be removed');
  assert.ok(!detailJs.includes('opts.platform.fetchMapDeaths'), 'dead opts.platform.fetchMapDeaths fallback must be removed');
  assert.ok(!lobbyPoolJs.includes('Math.random'), 'lobby_pool.js must not use Math.random');
  assert.ok(!bridgeJs.includes('Math.random'), 'platform_bridge.js must not use Math.random');
  assert.ok(appJs.includes('needsPrivateRotation'), 'app.js must rotate private room code on Public -> Private');
  assert.ok(appJs.includes("'Content-Type': 'application/json'"), 'companion /open call must send Content-Type: application/json');
});

test('browser loginDiscord survives COOP-severed popup.closed and completes via BroadcastChannel + /hub/me', async () => {
  const vm = require('vm');
  const src = readClient('renderer/platform_bridge.js');
  let authed = false;
  let channelHandler = null;
  const listeners = new Map();
  class FakeBroadcastChannel {
    constructor(name) { this.name = name; this.onmessage = null; }
    set onmessage(fn) { channelHandler = fn; }
    get onmessage() { return channelHandler; }
    close() {}
  }
  let openedUrl = '';
  const fakeWindow = {
    location: { protocol: 'http:', origin: 'http://127.0.0.1:8080', hostname: '127.0.0.1', href: 'http://127.0.0.1:8080/' },
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 1,
    BroadcastChannel: FakeBroadcastChannel,
    document: {
      visibilityState: 'visible',
      addEventListener() {},
      removeEventListener() {},
    },
    addEventListener(ev, fn) { listeners.set(ev, fn); },
    removeEventListener(ev) { listeners.delete(ev); },
    // Simulate Discord's COOP header severing popup.closed = true immediately!
    open(url) { openedUrl = url; return { closed: true }; },
    localStorage: { getItem: () => null, setItem() {} },
    fetch: async (url) => {
      assert.ok(String(url).endsWith('/hub/me'));
      return {
        ok: true,
        status: 200,
        json: async () => (authed
          ? { authenticated: true, you: { name: 'WebPlayer' } }
          : { authenticated: false, you: null }),
      };
    },
    setTimeout,
    clearTimeout,
    setInterval,
    clearInterval,
    URL,
    URLSearchParams,
    AbortController,
  };
  fakeWindow.window = fakeWindow;
  vm.runInNewContext(src, fakeWindow);
  const platform = fakeWindow.AntsPlatform;
  assert.equal(platform.isElectron, false);

  const loginPromise = platform.loginDiscord();
  assert.equal(openedUrl, 'http://127.0.0.1:8080/hub/login?next=popup', 'popup must open /hub/login?next=popup');
  // Wait 300ms while popup.closed is already true (old buggy code canceled at 250ms!).
  await new Promise((r) => setTimeout(r, 300));
  authed = true;
  assert.equal(typeof channelHandler, 'function', 'loginDiscord must listen on BroadcastChannel ants_hub_auth');
  channelHandler({ data: { t: 'auth-done' } });

  const result = await loginPromise;
  assert.equal(result.ok, true);
  assert.equal(result.devUser, 'WebPlayer');
  assert.equal(result.mode, 'browser');
});

test('browser loginDiscord falls back to /hub/login?next=home when popup is blocked', async () => {
  const vm = require('vm');
  const src = readClient('renderer/platform_bridge.js');
  const fakeWindow = {
    location: { protocol: 'https:', origin: 'https://beta.playants.org', hostname: 'beta.playants.org', href: 'https://beta.playants.org/' },
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 1,
    open() { return null; },
    localStorage: { getItem: () => null, setItem() {} },
    URL,
    URLSearchParams,
  };
  fakeWindow.window = fakeWindow;
  vm.runInNewContext(src, fakeWindow);

  const result = await fakeWindow.AntsPlatform.loginDiscord();
  assert.equal(result.ok, true);
  assert.equal(result.mode, 'browser');
  assert.equal(fakeWindow.location.href, 'https://beta.playants.org/hub/login?next=home');
});

test('auth_popup_done.js notifies BroadcastChannel and localStorage, auto-closes, and wires Close button', () => {
  const vm = require('vm');
  const src = readClient('renderer/auth_popup_done.js');
  const posted = [];
  let bcClosed = false;
  const stored = new Map();
  let closeCalls = 0;
  let clickHandler = null;

  class FakeBroadcastChannel {
    constructor(name) { this.name = name; }
    postMessage(msg) { posted.push({ name: this.name, msg }); }
    close() { bcClosed = true; }
  }

  const fakeWindow = {
    BroadcastChannel: FakeBroadcastChannel,
    localStorage: { setItem(k, v) { stored.set(k, v); } },
    close() { closeCalls += 1; },
    document: {
      readyState: 'complete',
      getElementById(id) {
        if (id !== 'close-btn') return null;
        return {
          addEventListener(ev, fn) {
            if (ev === 'click') clickHandler = fn;
          },
        };
      },
    },
    Date,
  };
  fakeWindow.window = fakeWindow;
  vm.runInNewContext(src, fakeWindow);

  assert.equal(posted.length, 1);
  assert.equal(posted[0].name, 'ants_hub_auth');
  assert.equal(posted[0].msg && posted[0].msg.t, 'auth-done');
  assert.equal(bcClosed, true);
  assert.match(stored.get('ants_hub_auth_ts') || '', /^[0-9]+$/);
  assert.equal(closeCalls, 1, 'should attempt window.close() automatically');
  assert.equal(typeof clickHandler, 'function', 'should wire #close-btn click handler');

  clickHandler();
  assert.equal(closeCalls, 2, 'clicking #close-btn must call window.close()');
});

test('security_guards: parseCodesignHasDeveloperId detects Developer ID and rejects ad-hoc/unsigned', () => {
  const validDevId = [
    'Executable=/Applications/Ants & Uncles.app/Contents/MacOS/Ants & Uncles',
    'Identifier=org.playants.ants3d',
    'Format=app bundle with Mach-O universal (x86_64 arm64)',
    'Authority=Developer ID Application: Ants Studio LLC (ABCDE12345)',
    'Authority=Developer ID Certification Authority',
    'Authority=Apple Root CA',
  ].join('\n');
  assert.equal(guards.parseCodesignHasDeveloperId(validDevId), true);
  assert.equal(guards.parseCodesignHasDeveloperId(validDevId.replace(/\n/g, '\r\n')), true);

  const adhocOutput = [
    'Executable=/Applications/Ants & Uncles.app/Contents/MacOS/Ants & Uncles',
    'Identifier=org.playants.ants3d',
    'Signature=adhoc',
    'Info.plist=not bound',
  ].join('\n');
  assert.equal(guards.parseCodesignHasDeveloperId(adhocOutput), false);

  const adhocSpoofed = 'Signature=adhoc\nAuthority=Developer ID Application: Spoofed\n';
  assert.equal(guards.parseCodesignHasDeveloperId(adhocSpoofed), false);

  const devCert = 'Authority=Apple Development: Dev Name (XYZ123)\n';
  assert.equal(guards.parseCodesignHasDeveloperId(devCert), false);

  assert.equal(guards.parseCodesignHasDeveloperId('code object is not signed at all'), false);
  assert.equal(guards.parseCodesignHasDeveloperId(''), false);
  assert.equal(guards.parseCodesignHasDeveloperId(null), false);
});

test('security_guards: buildValidatedReleaseUrl and isAllowedReleaseDownloadUrl strictly pin GitHub releases', () => {
  assert.equal(
    guards.buildValidatedReleaseUrl('0.24.5'),
    'https://github.com/dchadd427/ants/releases/tag/v0.24.5'
  );
  assert.equal(
    guards.buildValidatedReleaseUrl('v1.2.3-beta.1'),
    'https://github.com/dchadd427/ants/releases/tag/v1.2.3-beta.1'
  );
  assert.equal(
    guards.buildValidatedReleaseUrl('  0.24.4  '),
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4'
  );

  for (const badVer of ['', null, undefined, 123, '../evil', '0.24.5?x=1', '0.24.5#frag', '0.24', 'latest']) {
    const built = guards.buildValidatedReleaseUrl(badVer);
    assert.equal(built, 'https://github.com/dchadd427/ants/releases/latest');
    assert.equal(guards.isAllowedReleaseDownloadUrl(built), true);
  }

  const allowed = [
    'https://github.com/dchadd427/ants/releases/latest',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4',
    'https://github.com/dchadd427/ants/releases/tag/v1.0.0-rc.2',
  ];
  for (const url of allowed) {
    assert.equal(guards.isAllowedReleaseDownloadUrl(url), true, `must allow ${url}`);
  }

  const blocked = [
    'http://github.com/dchadd427/ants/releases/latest',
    'https://evil.com/dchadd427/ants/releases/latest',
    'https://github.com/other/ants/releases/latest',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4?download=1',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4?',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4#top',
    'https://user:pass@github.com/dchadd427/ants/releases/latest',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4/../evil',
    'https://github.com/dchadd427/ants/releases/tag/v0.24.4/extra',
    'https://github.com/dchadd427/ants/releases/download/v0.24.4/Ants.dmg',
    'https://github.com\\dchadd427/ants/releases/latest',
    'https://github.com/dchadd427/ants/releases/latest\n',
    'https://github.com/dchadd427/ants-dist/releases/latest',
    '',
    null,
  ];
  for (const url of blocked) {
    assert.equal(guards.isAllowedReleaseDownloadUrl(url), false, `must reject ${String(url)}`);
  }
});

test('security_guards: shouldUseManualMacUpdate triggers only for packaged unsigned darwin builds', () => {
  assert.equal(guards.shouldUseManualMacUpdate({ platform: 'darwin', isPackaged: true, hasDeveloperIdCert: false }), true);
  assert.equal(guards.shouldUseManualMacUpdate({ platform: 'darwin', isPackaged: true, hasDeveloperIdCert: true }), false);
  assert.equal(guards.shouldUseManualMacUpdate({ platform: 'darwin', isPackaged: false, hasDeveloperIdCert: false }), false);
  assert.equal(guards.shouldUseManualMacUpdate({ platform: 'win32', isPackaged: true, hasDeveloperIdCert: false }), false);
  assert.equal(guards.shouldUseManualMacUpdate({ platform: 'linux', isPackaged: true, hasDeveloperIdCert: false }), false);
  assert.equal(guards.shouldUseManualMacUpdate(null), false);
});

async function withMainUpdaterHarness({ platform, codesignStderr, codesignStatus = 0 }, fn) {
  const { EventEmitter } = require('node:events');
  const Module = require('node:module');
  const os = require('node:os');
  const childProcess = require('node:child_process');

  const userDataDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-updater-test-'));
  const rendererFileUrl = pathToFileURL(path.join(CLIENT_DIR, 'renderer', 'index.html')).href;
  const ipcHandlers = new Map();
  const sentMessages = [];
  const externalOpens = [];
  let quitAndInstallCalls = 0;
  let codesignCalls = 0;

  const mainFrame = { url: rendererFileUrl };
  const fakeWebContents = Object.assign(new EventEmitter(), {
    id: 1,
    mainFrame,
    isDestroyed: () => false,
    getURL: () => rendererFileUrl,
    send: (channel, payload) => sentMessages.push({ channel, payload }),
    setWindowOpenHandler: () => {},
    openDevTools: () => {},
  });

  class FakeBrowserWindow extends EventEmitter {
    constructor() {
      super();
      this.webContents = fakeWebContents;
    }
    loadFile() { return Promise.resolve(); }
    isDestroyed() { return false; }
    isMinimized() { return false; }
    isVisible() { return true; }
    show() {}
    hide() {}
    focus() {}
    restore() {}
    minimize() {}
    setMenuBarVisibility() {}
    setTitle() {}
  }

  class FakeTray extends EventEmitter {
    setToolTip() {}
    setContextMenu() {}
    destroy() {}
    isDestroyed() { return false; }
  }

  const fakeApp = Object.assign(new EventEmitter(), {
    isPackaged: true,
    getVersion: () => '0.24.4',
    getPath: () => userDataDir,
    requestSingleInstanceLock: () => true,
    setAsDefaultProtocolClient: () => true,
    whenReady: () => Promise.resolve(),
    quit: () => {},
    exit: () => {},
    dock: { show: () => {}, hide: () => {} },
  });

  const fakeUpdater = Object.assign(new EventEmitter(), {
    autoDownload: false,
    autoInstallOnAppQuit: false,
    checkForUpdates: async () => {},
    quitAndInstall: () => { quitAndInstallCalls += 1; },
  });

  const fakeElectron = {
    app: fakeApp,
    BrowserWindow: FakeBrowserWindow,
    ipcMain: { handle: (ch, handler) => ipcHandlers.set(ch, handler), on: () => {} },
    dialog: { showOpenDialog: async () => ({ canceled: true, filePaths: [] }) },
    Menu: { setApplicationMenu: () => {}, buildFromTemplate: () => ({}) },
    nativeImage: { createEmpty: () => ({ isEmpty: () => true }), createFromPath: () => ({ isEmpty: () => true }) },
    powerMonitor: new EventEmitter(),
    screen: { getAllDisplays: () => [], getPrimaryDisplay: () => ({ id: 1, bounds: { width: 1920, height: 1080 } }) },
    session: {
      defaultSession: {
        setPermissionRequestHandler: () => {},
        setPermissionCheckHandler: () => {},
        cookies: { get: async () => [], remove: async () => {} },
        webRequest: { onBeforeRequest: () => {}, onHeadersReceived: () => {}, onBeforeSendHeaders: () => {} },
      },
    },
    shell: { openExternal: async (url) => { externalOpens.push(url); } },
    Tray: FakeTray,
  };

  const fakeChildProcess = {
    ...childProcess,
    spawnSync: (cmd, args, opts) => {
      if (cmd === 'codesign') {
        codesignCalls += 1;
        return { status: codesignStatus, stdout: '', stderr: codesignStderr, error: null };
      }
      return childProcess.spawnSync(cmd, args, opts);
    },
  };

  const mainPath = path.join(CLIENT_DIR, 'main.js');
  const origLoad = Module._load;
  const origPlatformDesc = Object.getOwnPropertyDescriptor(process, 'platform');
  const prevNoWatch = process.env.ANTS_NO_WATCH;
  const origSetTimeout = global.setTimeout;
  const origFetch = global.fetch;
  const scheduledTimers = [];
  global.setTimeout = (cb, ms, ...rest) => {
    const t = origSetTimeout(cb, ms, ...rest);
    if (typeof t.unref === 'function') t.unref();
    scheduledTimers.push(t);
    return t;
  };
  global.fetch = async () => ({ ok: false, status: 503, json: async () => ({}) });
  process.env.ANTS_NO_WATCH = '1';
  delete require.cache[mainPath];
  Object.defineProperty(process, 'platform', { value: platform, configurable: true });
  Module._load = function patchedLoad(request) {
    if (request === 'electron') return fakeElectron;
    if (request === 'electron-updater') return { autoUpdater: fakeUpdater };
    if (request === 'child_process') return fakeChildProcess;
    return origLoad.apply(this, arguments);
  };

  try {
    require(mainPath);
    await new Promise((r) => origSetTimeout(r, 20));
    await fn({
      ipcHandlers,
      fakeUpdater,
      sentMessages,
      externalOpens,
      authEvent: { sender: fakeWebContents, senderFrame: mainFrame },
      getQuitAndInstallCalls: () => quitAndInstallCalls,
      getCodesignCalls: () => codesignCalls,
    });
  } finally {
    try { fakeApp.emit('before-quit'); } catch (_err) {}
    try { fakeApp.emit('will-quit'); } catch (_err) {}
    for (const t of scheduledTimers) clearTimeout(t);
    global.setTimeout = origSetTimeout;
    global.fetch = origFetch;
    Module._load = origLoad;
    if (origPlatformDesc) Object.defineProperty(process, 'platform', origPlatformDesc);
    if (prevNoWatch === undefined) delete process.env.ANTS_NO_WATCH;
    else process.env.ANTS_NO_WATCH = prevNoWatch;
    delete require.cache[mainPath];
    fs.rmSync(userDataDir, { recursive: true, force: true });
  }
}

test('main.js updater: unsigned packaged macOS disables autoDownload and opens validated GitHub Releases URL', async () => {
  await withMainUpdaterHarness(
    { platform: 'darwin', codesignStderr: 'Signature=adhoc\n', codesignStatus: 0 },
    async ({ ipcHandlers, fakeUpdater, sentMessages, externalOpens, authEvent, getQuitAndInstallCalls, getCodesignCalls }) => {
      const checkRes = await ipcHandlers.get('updater:check')(authEvent);
      assert.equal(checkRes.ok, true);
      assert.equal(fakeUpdater.autoDownload, false);
      assert.equal(fakeUpdater.autoInstallOnAppQuit, false);
      assert.equal(getCodesignCalls(), 1, 'codesign check should be cached after first invocation');

      fakeUpdater.emit('update-available', { version: '0.25.0' });
      const availMsg = sentMessages.find((m) => m.channel === 'updater:status' && m.payload.status === 'available');
      assert.ok(availMsg, 'must emit updater:status available');
      assert.equal(availMsg.payload.manualDownload, true);
      assert.equal(availMsg.payload.releaseUrl, 'https://github.com/dchadd427/ants/releases/tag/v0.25.0');

      const installRes = await ipcHandlers.get('updater:install')(authEvent);
      assert.equal(installRes.ok, true);
      assert.equal(installRes.manualDownload, true);
      assert.equal(installRes.releaseUrl, 'https://github.com/dchadd427/ants/releases/tag/v0.25.0');
      assert.deepEqual(externalOpens, ['https://github.com/dchadd427/ants/releases/tag/v0.25.0']);
      assert.equal(getQuitAndInstallCalls(), 0);
      assert.equal(getCodesignCalls(), 1, 'codesign result remains cached across install');

      fakeUpdater.emit('update-not-available', { version: '0.24.4' });
      const noUpdateInstall = await ipcHandlers.get('updater:install')(authEvent);
      assert.equal(noUpdateInstall.ok, false);
      assert.equal(getQuitAndInstallCalls(), 0);
    }
  );
});

test('main.js updater: Developer ID signed packaged macOS keeps native autoDownload and quitAndInstall', async () => {
  await withMainUpdaterHarness(
    { platform: 'darwin', codesignStderr: 'Authority=Developer ID Application: Ants Studio LLC (TEAM123)\n', codesignStatus: 0 },
    async ({ ipcHandlers, fakeUpdater, sentMessages, externalOpens, authEvent, getQuitAndInstallCalls }) => {
      const checkRes = await ipcHandlers.get('updater:check')(authEvent);
      assert.equal(checkRes.ok, true);
      assert.equal(fakeUpdater.autoDownload, true);
      assert.equal(fakeUpdater.autoInstallOnAppQuit, true);

      fakeUpdater.emit('update-available', { version: '0.25.0' });
      const availMsg = sentMessages.find((m) => m.channel === 'updater:status' && m.payload.status === 'available');
      assert.ok(availMsg);
      assert.equal(availMsg.payload.manualDownload, undefined);

      const installRes = await ipcHandlers.get('updater:install')(authEvent);
      assert.equal(installRes.ok, true);
      assert.equal(getQuitAndInstallCalls(), 1);
      assert.deepEqual(externalOpens, []);
    }
  );
});

test('desktop viewer accepts only embedded player subframes and preserves isolation headers', () => {
  const serverOrigin = 'https://play.playants.org';
  const responseHeaders = {
    'Content-Security-Policy': ["default-src 'self'; frame-ancestors 'self'"],
    'X-Frame-Options': ['SAMEORIGIN'],
    'Cross-Origin-Opener-Policy': ['same-origin'],
    'Cross-Origin-Embedder-Policy': ['require-corp'],
  };
  const headers = (path, overrides = {}) => guards.applyDesktopResponseHeaders({
    responseHeaders, webContentsId: 42, resourceType: 'subFrame', url: serverOrigin + path, ...overrides,
  }, { serverOrigin, mainWindowId: 42 });
  for (const mode of ['spectate', 'replay']) {
    const path = '/play?' + mode + '=abc&embed=1';
    const result = headers(path);
    assert.deepEqual(result['Content-Security-Policy'], ["default-src 'self'"]);
    assert.equal(result['X-Frame-Options'], undefined);
    for (const key of ['Cross-Origin-Opener-Policy', 'Cross-Origin-Embedder-Policy']) {
      assert.deepEqual(result[key], responseHeaders[key]);
    }
    assert.deepEqual(headers(path, { resourceType: 'mainFrame' }), responseHeaders);
    assert.deepEqual(headers(path, { webContentsId: 43 }), responseHeaders);
    assert.deepEqual(headers(path, { url: 'https://example.org' + path }), responseHeaders);
    assert.deepEqual(headers(path + '&join=1'), responseHeaders);
  }
  assert.deepEqual(headers('/play?replay=abc'), responseHeaders);
  assert.deepEqual(headers('/play?join=1&embed=1'), responseHeaders);
});


test('browser local login and registration use same-origin JSON and surface account errors', async () => {
  const calls = [];
  const win = {
    location: new URL('https://example.org/'), URL, URLSearchParams, AbortSignal,
    fetch: async (url, options) => {
      calls.push({ url, options });
      return calls.length === 1
        ? { ok: true, json: async () => ({ ok: true }) }
        : { ok: false, json: async () => ({ error: 'credentials' }) };
    },
  };
  win.window = win;
  require('vm').runInNewContext(readClient('renderer/platform_bridge.js'), win);
  const api = win.AntsPlatform;
  assert.equal((await api.loginLocal(true, 'Fern', 'test phrase with spaces')).ok, true);
  assert.equal((await api.loginLocal(false, 'Fern', 'different test phrase')).error, 'credentials');
  assert.deepEqual(calls.map(c => c.url), ['/hub/register', '/hub/login/local']);
  assert.deepEqual(JSON.parse(calls[0].options.body), { username: 'Fern', password: 'test phrase with spaces' });
  for (const { options } of calls) {
    assert.equal(options.method, 'POST');
    assert.equal(options.credentials, 'same-origin');
    assert.equal(options.redirect, 'error');
  }
  assert.equal(typeof api.loginDiscord, 'function');
});

test('desktop local login only persists a valid hub cookie and returns no token', async () => {
  const main = readClient('main.js');
  const source = main.slice(main.indexOf('async function loginLocal('), main.indexOf('async function loginDiscord('));
  const cookies = [];
  const token = 'f'.repeat(32);
  const context = {
    getActiveServerUrl: () => 'https://example.org', URL, AbortSignal,
    fetchHubSessionCookieHeader: async () => '',
    session: { defaultSession: { cookies: { set: async c => cookies.push(c) } } },
    fetch: async (url, options) => {
      assert.equal(url, 'https://example.org/hub/login/local');
      assert.equal(options.redirect, 'error');
      return {
        ok: true, json: async () => ({ ok: true }),
        headers: { get: () => '__Host-ants_hub=' + token + '; Path=/; Max-Age=600; Secure; HttpOnly; SameSite=Strict' },
      };
    },
  };
  require('vm').runInNewContext(source, context);
  const result = await context.loginLocal(false, 'Fern', 'test password');
  assert.equal(JSON.stringify(result), '{"ok":true}');
  assert.equal(cookies.length, 1);
  assert.equal(cookies[0].value, token);
  assert.ok(cookies[0].secure && cookies[0].httpOnly && cookies[0].sameSite === 'strict');
  context.fetch = async () => ({ ok: false, json: async () => ({ error: 'credentials' }) });
  assert.equal((await context.loginLocal(false, 'Fern', 'wrong password')).error, 'credentials');
  assert.equal(cookies.length, 1);
});

test('shared sign-in dialog supports retry, account creation, Discord and guest cancellation', async () => {
  const app = readClient('renderer/app.js');
  const html = readClient('renderer/index.html');
  const nodes = {};
  const input = () => ({ value: '', focus() {}, setAttribute() {} });
  for (const [, id] of html.matchAll(/id="(account[A-Za-z]+)"/g)) nodes[id] = input();
  const dialog = nodes.accountDialog;
  dialog.showModal = () => { dialog.open = true; };
  dialog.close = () => { dialog.open = false; dialog.onclose(); };
  const form = nodes.accountForm;
  const username = input(), password = input();
  form.elements = Object.assign([username, password, nodes.accountSubmit], { username, password });
  form.reset = () => { username.value = password.value = ''; };
  const calls = [];
  const ctx = {
    $: id => nodes[id],
    platform: {
      loginLocal: async (register, name, phrase) => {
        calls.push([register, name, phrase]);
        return register ? { ok: true } : { ok: false, error: 'credentials' };
      },
      loginDiscord: async () => { calls.push('discord'); return { ok: true }; },
    },
    finishLogin: result => result.ok,
  };
  require('vm').runInNewContext(app.slice(app.indexOf('function openAccountDialog()'), app.indexOf('function finishLogin(')), ctx);
  const submitted = ctx.openAccountDialog();
  username.value = 'Fern';
  password.value = 'wrong test password';
  await form.onsubmit({ preventDefault() {} });
  assert.equal(dialog.open, true);
  assert.equal(nodes.accountError.hidden, false);
  assert.equal(password.value, '');
  nodes.accountRegister.onclick();
  assert.equal(password.autocomplete, 'new-password');
  password.value = 'a new test password';
  await form.onsubmit({ preventDefault() {} });
  assert.equal(await submitted, true);
  assert.equal(password.value, '');
  const discord = ctx.openAccountDialog();
  nodes.accountDiscord.onclick();
  assert.equal(await discord, true);
  const guest = ctx.openAccountDialog();
  nodes.accountCancel.onclick();
  assert.equal(await guest, false);
  assert.deepEqual(calls, [[false, 'Fern', 'wrong test password'], [true, 'Fern', 'a new test password'], 'discord']);
});
