'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

const guards = require(path.join(CLIENT_DIR, 'src', 'security_guards.js'));
const chatPlus = require(path.join(CLIENT_DIR, 'renderer', 'chat_plus.js'));
const chatTalk = require(path.join(CLIENT_DIR, 'renderer', 'chat_talk.js'));
const hubHere = require(path.join(REPO_ROOT, 'web', 'hub_here.js'));
const devStack = require(path.join(CLIENT_DIR, 'scripts', 'dev_stack.js'));

function readFile(relFromRepo) {
  return fs.readFileSync(path.join(REPO_ROOT, relFromRepo), 'utf8');
}

function extractFunctionSource(src, fnName) {
  const sig = `function ${fnName}(`;
  const start = src.indexOf(sig);
  if (start < 0) throw new Error(`Function ${fnName} not found`);
  let depth = 0;
  let inBrace = false;
  for (let i = start; i < src.length; i++) {
    const ch = src[i];
    if (ch === '{') { depth++; inBrace = true; }
    else if (ch === '}') {
      depth--;
      if (inBrace && depth === 0) return src.slice(start, i + 1);
    }
  }
  throw new Error(`Unclosed function ${fnName}`);
}

function httpRequest(port, reqPath, opts = {}) {
  return new Promise((resolve, reject) => {
    const method = opts.method || 'GET';
    const body = opts.body !== undefined ? opts.body : null;
    const headers = { ...(opts.headers || {}) };
    if (body !== null && headers['Content-Length'] === undefined) {
      headers['Content-Length'] = Buffer.byteLength(body);
    }
    const req = http.request({ host: '127.0.0.1', port, path: reqPath, method, headers }, (res) => {
      const chunks = [];
      res.on('data', (c) => chunks.push(c));
      res.on('end', () => {
        const text = Buffer.concat(chunks).toString('utf8');
        let json = null;
        try { json = JSON.parse(text); } catch (_e) {}
        resolve({ status: res.statusCode, headers: res.headers, text, json });
      });
    });
    req.on('error', reject);
    if (body !== null) req.write(body);
    req.end();
  });
}

// ==================== #103: Context Menus, Chat Bar Parity & Centered Jump Button ====================

test('#103: buildTextContextMenuTemplate returns Cut/Copy/Paste/SelectAll for inputs & selection only', () => {
  const editableSelected = guards.buildTextContextMenuTemplate({
    isEditable: true,
    selectionText: 'hello',
    editFlags: { canCut: true, canCopy: true, canPaste: true, canSelectAll: true },
  });
  assert.deepEqual(
    editableSelected.map((i) => i.role || i.type),
    ['cut', 'copy', 'paste', 'separator', 'selectAll']
  );
  assert.equal(editableSelected[0].enabled, true);
  assert.equal(editableSelected[2].enabled, true);

  const editableEmpty = guards.buildTextContextMenuTemplate({
    isEditable: true,
    selectionText: '',
    editFlags: { canCut: false, canCopy: false, canPaste: true, canSelectAll: false },
  });
  assert.equal(editableEmpty[0].enabled, false);
  assert.equal(editableEmpty[1].enabled, false);
  assert.equal(editableEmpty[2].enabled, true);

  const selectionOnly = guards.buildTextContextMenuTemplate({
    isEditable: false,
    selectionText: 'selected chat text',
  });
  assert.deepEqual(
    selectionOnly.map((i) => i.role),
    ['copy', 'selectAll']
  );

  const emptyBg = guards.buildTextContextMenuTemplate({
    isEditable: false,
    selectionText: '   ',
  });
  assert.deepEqual(emptyBg, []);
});

test('#103: isPermissionAllowed permits audio-only media on mainWindow while blocking video/camera', () => {
  const rendererUrl = 'file:///app/renderer/index.html';
  const fakeWc = { getURL: () => rendererUrl };
  const fakeWin = { isDestroyed: () => false, webContents: fakeWc };

  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaTypes: ['audio'] }), true);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaTypes: ['video'] }), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, { mediaTypes: ['audio', 'video'] }), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl, {}), false);
  assert.equal(guards.isPermissionAllowed(fakeWc, 'media', fakeWin, rendererUrl), false);
});

test('#103: buildMessageContextActions exposes Copy, Reply, and Admin/Mod Delete, Pin, Mute, Kick, Ban', () => {
  const line = { id: 42, author: 'Alice', text: 'gg wp!', role: 'none', u: 'alice' };

  const userSecs = chatPlus.buildMessageContextActions(line, {
    channel: 'global',
    selfName: 'Bob',
    selfRole: 'none',
    selectedText: 'gg',
  });
  const userIds = userSecs.flatMap((s) => s.items.map((i) => i.id));
  assert.ok(userIds.includes('copy-selection'));
  assert.ok(userIds.includes('copy-message'));
  assert.ok(userIds.includes('reply'));
  assert.ok(userIds.includes('react'));
  assert.ok(!userIds.includes('delete-message'));
  assert.ok(!userIds.includes('pin-message'));
  assert.ok(!userIds.includes('mute-5'));

  const adminSecs = chatPlus.buildMessageContextActions(line, {
    channel: 'global',
    selfName: 'Owner',
    selfRole: 'admin',
    selectedText: '',
  });
  const adminIds = adminSecs.flatMap((s) => s.items.map((i) => i.id));
  assert.ok(!adminIds.includes('copy-selection'));
  assert.ok(adminIds.includes('copy-message'));
  assert.ok(adminIds.includes('reply'));
  assert.ok(adminIds.includes('delete-message'));
  assert.ok(adminIds.includes('pin-message'));
  assert.ok(adminIds.includes('mute-5'));
  assert.ok(adminIds.includes('kick'));
  assert.ok(adminIds.includes('ban'));

  // Mod cannot moderate higher-rank admin
  const modOnAdmin = chatPlus.buildMessageContextActions(
    { id: 99, author: 'Boss', text: 'hi', role: 'admin' },
    { channel: 'global', selfName: 'Helper', selfRole: 'mod', selectedText: '' }
  );
  const modOnAdminIds = modOnAdmin.flatMap((s) => s.items.map((i) => i.id));
  assert.ok(!modOnAdminIds.includes('delete-message'));
  assert.ok(!modOnAdminIds.includes('mute-5'));
  assert.ok(!modOnAdminIds.includes('ban'));
});

test('#103 & #464: Electron mic button uses native OS dictation guidance (bypassing keyless webkitSpeechRecognition) & Jump to latest button is centered horizontally in CSS', () => {
  function FakeSpeech() {}
  const electronWin = {
    isSecureContext: true,
    webkitSpeechRecognition: FakeSpeech,
    location: { protocol: 'file:' },
    navigator: { userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Electron/45.0' },
  };
  assert.equal(chatTalk.recognition(electronWin), null);
  assert.equal(chatTalk.nativeDictationHint(electronWin).os, 'windows');

  const css = readFile('electron-client/renderer/chat_plus.css');
  assert.match(css, /\.chat-jump-btn\s*\{[\s\S]*?left:\s*50%;[\s\S]*?transform:\s*translateX\(-50%\);/);
  assert.match(css, /\.chat-jump-btn:hover\s*\{[\s\S]*?transform:\s*translateX\(-50%\)\s+translateY\(-1px\);/);

  const mainJs = readFile('electron-client/main.js');
  assert.ok(mainJs.includes("webContents.on('context-menu'"));
  assert.ok(mainJs.includes('buildTextContextMenuTemplate'));
});

// ==================== #109: Boosted Lobby SFX Gain & Unfocused Attention Flash ====================

test('#109: Lobby SFX gain curve is boosted cleanly and includes all_ready & invite profiles', () => {
  const join = chatPlus.resolveSoundProfile('join', 100);
  const leave = chatPlus.resolveSoundProfile('leave', 100);
  const chat = chatPlus.resolveSoundProfile('lobby_chat', 100);
  const whisper = chatPlus.resolveSoundProfile('whisper', 100);
  const mention = chatPlus.resolveSoundProfile('mention', 100);
  const allReady = chatPlus.resolveSoundProfile('all_ready', 100);
  const invite = chatPlus.resolveSoundProfile('invite', 100);

  assert.ok(join.peakGain >= 0.25 && join.peakGain <= 0.4, `join peakGain=${join.peakGain}`);
  assert.ok(leave.peakGain >= 0.18 && leave.peakGain <= 0.35);
  assert.ok(chat.peakGain >= 0.15 && chat.peakGain <= 0.3);
  assert.ok(whisper.peakGain >= 0.25 && whisper.peakGain <= 0.4);
  assert.ok(mention.peakGain >= 0.25 && mention.peakGain <= 0.4);
  assert.ok(allReady && allReady.peakGain >= 0.28 && allReady.f2 > allReady.f1);
  assert.ok(invite && invite.peakGain >= 0.25 && invite.f2 > invite.f1);
  assert.equal(chatPlus.resolveSoundProfile('all_ready', 0), null);
});

test('#109: createAttentionNotifier flashes Web tab title & favicon when unfocused and delegates on Electron', () => {
  let focused = true;
  let intervalCb = null;
  let cleared = false;
  let favHref = '/favicon.png';
  const listeners = { win: {}, doc: {} };
  const fakeLink = {
    getAttribute: () => favHref,
    setAttribute: (_k, v) => { favHref = v; },
  };
  const fakeDoc = {
    title: 'Ants & Uncles',
    hidden: false,
    hasFocus: () => focused,
    querySelector: (sel) => (sel.includes('icon') ? fakeLink : null),
    addEventListener: (t, fn) => { listeners.doc[t] = fn; },
  };
  const fakeWin = {
    addEventListener: (t, fn) => { listeners.win[t] = fn; },
  };

  const webNotifier = chatPlus.createAttentionNotifier({
    doc: fakeDoc,
    win: fakeWin,
    isElectron: false,
    setInterval: (fn) => { intervalCb = fn; return 77; },
    clearInterval: (id) => { if (id === 77) cleared = true; },
  });

  // Focused: no flash
  assert.equal(webNotifier.notify('all_ready'), false);
  assert.equal(fakeDoc.title, 'Ants & Uncles');

  // Unfocused: flashes title + sets SVG badge favicon
  focused = false;
  fakeDoc.hidden = true;
  assert.equal(webNotifier.notify('all_ready'), true);
  assert.ok(fakeDoc.title.includes('(1) All Ready!'));
  assert.ok(favHref.startsWith('data:image/svg+xml,'));
  assert.equal(typeof intervalCb, 'function');
  intervalCb();
  assert.equal(fakeDoc.title, '(1) Ants & Uncles');

  // Regaining focus clears title, favicon, and timer
  focused = true;
  fakeDoc.hidden = false;
  listeners.win.focus();
  assert.equal(fakeDoc.title, 'Ants & Uncles');
  assert.equal(favHref, '/favicon.png');
  assert.equal(cleared, true);

  // Electron delegates to desktop IPC instead of mutating title
  let desktopCalls = 0;
  const elecNotifier = chatPlus.createAttentionNotifier({
    doc: fakeDoc,
    win: fakeWin,
    isElectron: true,
    isUnfocused: () => true,
    requestDesktopAttention: () => { desktopCalls++; },
  });
  assert.equal(elecNotifier.notify('whisper', 'Whisper from Alice'), true);
  assert.equal(desktopCalls, 1);
  assert.equal(fakeDoc.title, 'Ants & Uncles');
});

// ==================== #97: Cloud Settings API, Tutorial Dismissal & Host-Only Controls ====================

test('#97: dev_stack.js GET/PUT /hub/settings enforces auth, CSRF, allowlist, merge & replace', async () => {
  const hub = devStack.createDevHub({
    allowDevBypass: true,
  });
  const port = await new Promise((resolve) => {
    const srv = http.createServer((req, res) => {
      const parsed = new URL(req.url, `http://127.0.0.1:${srv.address().port}`);
      hub.handleHttp(req, res, parsed).then((handled) => {
        if (!handled) { res.writeHead(404); res.end(); }
      });
    });
    srv.listen(0, '127.0.0.1', () => {
      hub._testSrv = srv;
      resolve(srv.address().port);
    });
  });

  try {
    // 1. Unauthenticated -> 401
    const unauth = await httpRequest(port, '/hub/settings', {
      headers: { Origin: `http://127.0.0.1:${port}`, 'Sec-Fetch-Site': 'same-origin' },
    });
    assert.equal(unauth.status, 401);

    // 2. Evil origin -> 403
    const evilOrigin = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { Origin: 'https://evil.example', 'Content-Type': 'application/json' },
      body: JSON.stringify({ hideTutorialBanner: true }),
    });
    assert.equal(evilOrigin.status, 403);

    // 3. Sign in via dev login cookie (POST /hub/login)
    const loginRes = await httpRequest(port, '/hub/login', {
      method: 'POST',
      headers: {
        Origin: `http://127.0.0.1:${port}`,
        'Sec-Fetch-Site': 'same-origin',
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: 'user=DevAlice&next=home',
    });
    const rawSetCookie = loginRes.headers['set-cookie'];
    const cookieList = Array.isArray(rawSetCookie) ? rawSetCookie : [String(rawSetCookie || '')];
    const cookieVal = (cookieList.find((c) => c.includes('=')) || '').split(';')[0];
    assert.ok(cookieVal.includes('='), `expected session cookie (status=${loginRes.status})`);
    const authHeaders = {
      Cookie: cookieVal,
      Origin: `http://127.0.0.1:${port}`,
      'Sec-Fetch-Site': 'same-origin',
    };

    // 4. Empty initial settings
    const initial = await httpRequest(port, '/hub/settings', { headers: authHeaders });
    assert.equal(initial.status, 200);
    assert.deepEqual(initial.json.settings, {});
    assert.equal(initial.json.updated, 0);

    // 5. PUT valid settings + unknown keys stripped
    const put1 = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'application/json' },
      body: JSON.stringify({
        theme: 'meadow-morning',
        hideTutorialBanner: true,
        master: 85,
        gameBinaryPath: 'C:/evil.exe',
        unknownKey: 'dropped',
      }),
    });
    assert.equal(put1.status, 200);
    assert.deepEqual(put1.json.settings, {
      theme: 'meadow-morning',
      hideTutorialBanner: true,
      master: 85,
    });
    assert.ok(put1.json.updated > 0);

    // 6. Partial PUT merges without erasing prior keys
    const put2 = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'application/json' },
      body: JSON.stringify({ uiAudioVolume: 90 }),
    });
    assert.equal(put2.status, 200);
    assert.deepEqual(put2.json.settings, {
      theme: 'meadow-morning',
      hideTutorialBanner: true,
      master: 85,
      uiAudioVolume: 90,
    });

    // 7. Invalid type/bounds -> 400, oversized -> 413, wrong Content-Type -> 415
    const badVal = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'application/json' },
      body: JSON.stringify({ master: 999 }),
    });
    assert.equal(badVal.status, 400);

    const badType = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'text/plain' },
      body: '{}',
    });
    assert.equal(badType.status, 415);

    const tooBig = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'application/json' },
      body: JSON.stringify({ theme: 'a'.repeat(5000) }),
    });
    assert.equal(tooBig.status, 413);

    // 7b. Malformed non-object `settings` with `replace: true` MUST return 400 and NOT wipe saved preferences
    for (const badSettings of ['bad', null, ['not-obj'], 42]) {
      const badWrap = await httpRequest(port, '/hub/settings', {
        method: 'PUT',
        headers: { ...authHeaders, 'Content-Type': 'application/json' },
        body: JSON.stringify({ replace: true, settings: badSettings }),
      });
      assert.equal(badWrap.status, 400);
    }
    const stillIntact = await httpRequest(port, '/hub/settings', { headers: authHeaders });
    assert.equal(stillIntact.status, 200);
    assert.deepEqual(stillIntact.json.settings, {
      theme: 'meadow-morning',
      hideTutorialBanner: true,
      master: 85,
      uiAudioVolume: 90,
    });

    // 8. Replace flag resets cleanly
    const putReset = await httpRequest(port, '/hub/settings', {
      method: 'PUT',
      headers: { ...authHeaders, 'Content-Type': 'application/json' },
      body: JSON.stringify({ replace: true, settings: { hideTutorialBanner: false } }),
    });
    assert.equal(putReset.status, 200);
    assert.deepEqual(putReset.json.settings, { hideTutorialBanner: false });
  } finally {
    await new Promise((r) => hub._testSrv.close(r));
  }
});

test('#97: Host modal hides Try Interactive Tutorial when dismissed & Advertise/Private Copy Link are host-only', () => {
  const appJs = readFile('electron-client/renderer/app.js');
  const uiModalsJs = readFile('electron-client/renderer/ui_modals.js');

  assert.ok(appJs.includes("state.gameSettings = { ...state.gameSettings, hideTutorialBanner: true }"));
  assert.ok(appJs.includes("const hostTutBtn = $('btnHostTutorial')"));
  assert.ok(uiModalsJs.includes("tutBtn.classList.toggle('hidden', hideTut)"));
  assert.ok(appJs.includes("advBtn.classList.toggle('hidden', !isLeader)"));
  assert.ok(appJs.includes("const hideCopyInvite = !isLeader && vis !== 'public'"));
  assert.ok(appJs.includes('Only the lobby host can advertise this game.'));
  assert.ok(appJs.includes('Only the lobby host can copy a private room invite link.'));
});

// ==================== #113: Stuck Playing Reconciliation & Lobby/Slot # Display ====================

test('#113: resolvePlayerPresence shows Lobby/Slot # and reconciles stuck Playing status', () => {
  const appJs = readFile('electron-client/renderer/app.js');
  const startIdx = appJs.indexOf('function extractBarePlayerName(');
  const endIdx = appJs.indexOf('function renderSidebarPlayers()');
  assert.ok(startIdx > 0 && endIdx > startIdx, 'presence helper functions found in app.js');
  const snippet = appJs.slice(startIdx, endIdx);

  let fakeNow = 100000;
  const state = {
    hub: {
      online: true,
      live: [{ id: 'm1', map: 'TREASURE.LVL', slot: 7, players: ['Green (Alice)', 'Red (Bob)'] }],
      lobbies: [{ code: 'room-12', slot: 12, host: 'Charlie', map: 'ISLANDS.LVL', private: false }],
    },
    gameRunning: false,
    gameLaunching: false,
    unmatchedPlaySince: new Map(),
  };

  const sandbox = {
    state,
    window: {},
    Date: { now: () => fakeNow },
    formatMapLabel: (m) => String(m || '').replace(/\.lvl$/i, '').replace(/^./, (c) => c.toUpperCase()).toLowerCase().replace(/^./, (c) => c.toUpperCase()),
    parseRoomSlotSafe: (code) => {
      const m = /^room-([1-9]\d*)$/i.exec(String(code || ''));
      return m ? parseInt(m[1], 10) : 0;
    },
  };
  vm.runInNewContext(`${snippet}\nthis.resolvePlayerPresence = resolvePlayerPresence;`, sandbox);
  const resolve = sandbox.resolvePlayerPresence;

  // 1. Active player in live match #7 gets slot enriched even without row.slot
  const activeAlice = resolve({ rowId: 1, name: 'Alice', at: 'play', pub: true, map: 'TREASURE.LVL' });
  assert.equal(activeAlice.dotCls, 'play');
  assert.equal(activeAlice.detail, 'Playing \u00b7 Treasure (#7)');
  assert.equal(activeAlice.slot, 7);

  // 2. Waiting player with slot #12 and no map shows "Lobby #12 · Waiting"
  const waitNoMap = resolve({ rowId: 2, name: 'Dave', at: 'wait', pub: true, slot: 12 });
  assert.equal(waitNoMap.dotCls, 'wait');
  assert.equal(waitNoMap.detail, 'Lobby #12 \u00b7 Waiting');

  // 3. Stuck player when In-Progress (0): idle self reconciles immediately + triggers resync callback
  state.hub.live = [];
  let resynced = false;
  const stuckSelf = resolve(
    { rowId: 1, name: 'Alice', at: 'play', pub: true, map: 'TREASURE.LVL' },
    { isSelfRow: true, onSelfStalePlay: () => { resynced = true; } }
  );
  assert.equal(stuckSelf.dotCls, 'look');
  assert.equal(stuckSelf.detail, 'Looking for a game');
  assert.equal(resynced, true);

  // 4. Other player stuck in Playing when In-Progress (0): grace window first, then reconciles to Looking
  const peerBeforeGrace = resolve({ rowId: 5, name: 'Zoe', at: 'play', pub: true, map: 'TREASURE.LVL' });
  assert.equal(peerBeforeGrace.dotCls, 'play');
  fakeNow += 11000;
  const peerAfterGrace = resolve({ rowId: 5, name: 'Zoe', at: 'play', pub: true, map: 'TREASURE.LVL' });
  assert.equal(peerAfterGrace.dotCls, 'look');
  assert.equal(peerAfterGrace.detail, 'Looking for a game');

  // 5. Private match & Solo game are NEVER falsely reconciled when public /live is empty
  const privMatch = resolve({ rowId: 6, name: 'Eve', at: 'play', priv: true });
  assert.equal(privMatch.dotCls, 'play');
  assert.equal(privMatch.detail, 'Private Match');

  const soloMatch = resolve({ rowId: 7, name: 'Frank', at: 'play', solo: true, map: 'TREASURE.LVL' });
  assert.equal(soloMatch.dotCls, 'play');
  assert.equal(soloMatch.detail, 'Playing Solo \u00b7 Treasure');

  // 6. Issue #740: idle self row stuck on solo:true (or priv:true) triggers bounded onSelfStalePlay() once per episode without touching peers
  let soloResyncCount = 0;
  const selfSolo1 = resolve(
    { rowId: 1, name: 'Alice', at: 'play', solo: true, map: 'TREASURE.LVL' },
    { isSelfRow: true, onSelfStalePlay: () => { soloResyncCount += 1; } }
  );
  assert.equal(soloResyncCount, 1, 'idle self stuck on Playing Solo must trigger resync to overwrite stale socket presence');
  assert.equal(selfSolo1.detail, 'Playing Solo \u00b7 Treasure');
  // Repeated renders of the same signature do not loop/spam while another device may genuinely own the solo match
  resolve(
    { rowId: 1, name: 'Alice', at: 'play', solo: true, map: 'TREASURE.LVL' },
    { isSelfRow: true, onSelfStalePlay: () => { soloResyncCount += 1; } }
  );
  assert.equal(soloResyncCount, 1, 'same stale solo signature must not spam resync in a loop');
  // Returning to look clears the dedupe signature so a future stale solo episode heals again
  resolve({ rowId: 1, name: 'Alice', at: 'look' }, { isSelfRow: true });
  resolve(
    { rowId: 1, name: 'Alice', at: 'play', solo: true, map: 'TREASURE.LVL' },
    { isSelfRow: true, onSelfStalePlay: () => { soloResyncCount += 1; } }
  );
  assert.equal(soloResyncCount, 2, 'subsequent stale solo episode after returning to look triggers resync again');

  // While this client IS actively running a solo match, self solo row must NOT trigger resync
  resolve({ rowId: 1, name: 'Alice', at: 'look' }, { isSelfRow: true });
  state.gameRunning = true;
  resolve(
    { rowId: 1, name: 'Alice', at: 'play', solo: true, map: 'TREASURE.LVL' },
    { isSelfRow: true, onSelfStalePlay: () => { soloResyncCount += 1; } }
  );
  assert.equal(soloResyncCount, 2, 'active local match must not trigger stale solo resync');
  state.gameRunning = false;
});

test('#113: web/hub_here.js emits slot for public room-N matches and omits for private/look', () => {
  const listed = hubHere.listed(
    { format: 1, lobbies: [{ code: 'room-7', map: 'TREASURE.LVL', people: 2, bots: 0, size: 4, private: false }] },
    'room-7'
  );
  assert.equal(listed.pub, true);
  assert.equal(listed.slot, 7);

  const playFrame = hubHere.frameOf(listed, false);
  assert.equal(playFrame.at, 'play');
  assert.equal(playFrame.slot, 7);

  const waitFrame = hubHere.frameOf(listed, true);
  assert.equal(waitFrame.at, 'wait');
  assert.equal(waitFrame.slot, 7);

  const lookFrame = hubHere.frameOf(listed, 'look');
  assert.equal(lookFrame.at, 'look');
  assert.equal('slot' in lookFrame, false);
});

test('#113: lobby leave messages fire cleanly after away grace/gone/full diff and startup reconnect joins are suppressed', () => {
  const appSrc = readFile('electron-client/renderer/app.js');
  const applyWhoSrc = extractFunctionSource(appSrc, 'applyWhoRowsMessage');
  const clearDiscSrc = extractFunctionSource(appSrc, 'clearOnlinePresenceOnDisconnect');
  const lines = [];
  let fakeNow = 200000;
  let nextTimerId = 1;
  const timers = new Map();
  const state = {
    discordUser: { name: 'Me' },
    whoInitialized: false,
    whoRowsById: new Map(),
    whoKnownNames: new Map(),
    whoPendingLeaves: new Map(),
    hubJoinSuppressUntilMs: 0,
    onlinePlayers: [],
    onlineGuests: 0,
    onlineCount: 0,
    activeView: 'home',
    colorPopover: { el: null },
  };
  const sandbox = {
    state,
    LOBBY_LEAVE_GRACE_MS: 15000,
    HUB_STARTUP_JOIN_SUPPRESS_MS: 60000,
    Date: { now: () => fakeNow },
    Map,
    Set,
    Array,
    Number,
    String,
    Math,
    setTimeout: (fn, ms) => {
      const id = nextTimerId++;
      timers.set(id, { fn, at: fakeNow + ms });
      return id;
    },
    clearTimeout: (id) => { timers.delete(id); },
    normalizePingMs: () => null,
    appendGlobalChatLine: (_who, text) => lines.push(text),
    updateNavStats: () => {},
    renderSidebarPlayers: () => {},
    renderSeatCards: () => {},
    updateProfileHeader: () => {},
  };
  vm.runInNewContext(
    `${applyWhoSrc}\n${clearDiscSrc}\nthis.applyWhoRowsMessage = applyWhoRowsMessage;\nthis.clearOnlinePresenceOnDisconnect = clearOnlinePresenceOnDisconnect;`,
    sandbox
  );

  // 0. Source defaults to 60s startup grace and honors Hub welcome.join_leave_grace
  assert.match(appSrc, /const HUB_STARTUP_JOIN_SUPPRESS_MS = 60000;/);
  assert.match(appSrc, /msg\.join_leave_grace/);

  // 1. Hub just started (60s grace, uptime 5s -> suppress next 55s): reconnect flood produces zero join/leave spam while presence updates live
  state.hubJoinSuppressUntilMs = fakeNow + 55000;
  sandbox.applyWhoRowsMessage({ t: 'who', full: true, quiet: true, n: 1, g: 0, rows: [{ i: 1, name: 'Me', at: 'look' }] });
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, quiet: true, n: 3, g: 0, rows: [{ i: 2, name: 'Alice', at: 'look' }, { i: 3, name: 'Bob', at: 'look' }], gone: [] });
  assert.equal(state.onlineCount, 3, 'online count updates live during startup grace');
  assert.deepEqual(state.onlinePlayers.map((p) => p.name).sort(), ['Alice', 'Bob', 'Me'], 'online player list updates live during startup grace');
  // Temporary disconnect (away + gone) inside quiet grace emits no leave notice and schedules no timer
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, quiet: true, n: 3, g: 0, rows: [{ i: 9, name: 'TempUser', at: 'look' }], gone: [] });
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, quiet: true, n: 3, g: 0, rows: [{ i: 9, name: 'TempUser', at: 'away' }], gone: [] });
  assert.equal(timers.size, 0, 'away during startup grace does not schedule a leave timer');
  assert.deepEqual(lines, [], 'reconnect wave during Hub startup grace window must not spam join/leave messages');

  // 2. After startup window expires, normal joins appear AND delayed gone for TempUser (who went away during grace) does not emit phantom leave
  fakeNow += 60000;
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 3, g: 0, rows: [], gone: [9] });
  assert.deepEqual(lines, [], 'delayed gone for player who went away during grace must not emit phantom leave');
  // Even if client timer expired early, a server-flagged quiet:true frame still suppresses chat spam while updating presence
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, quiet: true, n: 4, g: 0, rows: [{ i: 10, name: 'QuietJoin', at: 'look' }], gone: [] });
  assert.deepEqual(lines, [], 'server quiet:true frame suppresses join notice');
  assert.equal(state.onlineCount, 4);
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, quiet: true, n: 3, g: 0, rows: [], gone: [10] });
  assert.deepEqual(lines, [], 'server quiet:true frame suppresses leave notice');

  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 4, g: 0, rows: [{ i: 4, name: 'Carol', at: 'look' }], gone: [] });
  assert.deepEqual(lines, ['Carol joined the lobby.']);

  // 3. Player briefly goes away (e.g. reload) and comes back within 15s -> NO leave/join flap!
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 3, g: 0, rows: [{ i: 2, name: 'Alice', at: 'away' }], gone: [] });
  assert.equal(timers.size, 1);
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 4, g: 0, rows: [{ i: 2, name: 'Alice', at: 'look' }], gone: [] });
  assert.equal(timers.size, 0, 'returning within grace cancels pending leave timer');
  assert.deepEqual(lines, ['Carol joined the lobby.']);

  // 4. Player actually leaves (away -> grace expires) -> emits clean leave ONCE, and subsequent gone does not duplicate
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 3, g: 0, rows: [{ i: 3, name: 'Bob', at: 'away' }], gone: [] });
  assert.equal(timers.size, 1);
  for (const [id, entry] of Array.from(timers.entries())) {
    fakeNow = entry.at;
    timers.delete(id);
    entry.fn();
  }
  assert.deepEqual(lines, ['Carol joined the lobby.', 'Bob left the lobby.']);
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 3, g: 0, rows: [], gone: [3] });
  assert.deepEqual(lines, ['Carol joined the lobby.', 'Bob left the lobby.'], 'later gone frame must not emit duplicate leave');

  // 5. Subsequent full:true snapshot (like dev_stack or large Hub diff) detects departed player cleanly
  sandbox.applyWhoRowsMessage({ t: 'who', full: true, n: 2, g: 0, rows: [{ i: 1, name: 'Me', at: 'look' }, { i: 2, name: 'Alice', at: 'look' }] });
  assert.deepEqual(lines, ['Carol joined the lobby.', 'Bob left the lobby.', 'Carol left the lobby.']);

  // 6. Disconnect clears pending leave timers cleanly
  sandbox.applyWhoRowsMessage({ t: 'who', full: false, n: 1, g: 0, rows: [{ i: 2, name: 'Alice', at: 'away' }], gone: [] });
  assert.equal(timers.size, 1);
  sandbox.clearOnlinePresenceOnDisconnect();
  assert.equal(timers.size, 0);
  assert.equal(state.whoInitialized, false);
});
