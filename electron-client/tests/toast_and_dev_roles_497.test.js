'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const WebSocket = require('ws');

const devStack = require('../scripts/dev_stack');

const ROOT = path.resolve(__dirname, '..');
const STYLES_CSS = fs.readFileSync(path.join(ROOT, 'renderer', 'styles.css'), 'utf8');

function extractCookieHeader(res) {
  const raw = typeof res.headers.getSetCookie === 'function'
    ? res.headers.getSetCookie()
    : [res.headers.get('set-cookie')].filter(Boolean);
  return raw.map((c) => String(c).split(';')[0]).filter(Boolean).join('; ');
}

function connectWsWithMessages(url, headers) {
  return new Promise((resolve, reject) => {
    const ws = new WebSocket(url, { headers });
    const inbox = [];
    const waiters = [];
    ws.on('message', (buf) => {
      let parsed = null;
      try { parsed = JSON.parse(String(buf)); } catch (_err) { return; }
      for (let i = 0; i < waiters.length; i++) {
        if (waiters[i].pred(parsed)) {
          const w = waiters.splice(i, 1)[0];
          clearTimeout(w.timer);
          w.resolve(parsed);
          return;
        }
      }
      inbox.push(parsed);
    });
    ws.once('open', () => {
      resolve({
        ws,
        nextFor(pred, timeoutMs = 4000) {
          for (let i = 0; i < inbox.length; i++) {
            if (pred(inbox[i])) return Promise.resolve(inbox.splice(i, 1)[0]);
          }
          return new Promise((resWait, rejWait) => {
            const timer = setTimeout(() => rejWait(new Error('WS message timeout')), timeoutMs);
            waiters.push({ pred, resolve: resWait, timer });
          });
        },
        close() {
          try { ws.close(); } catch (_err) {}
        },
      });
    });
    ws.once('error', reject);
  });
}

test('Issue #497 Part 1: toast-container floats below topnav across all widths without stealing flex space or clipping nav links', () => {
  const blockMatch = /\.toast-container\s*\{([^}]*)\}/.exec(STYLES_CSS);
  assert.ok(blockMatch, 'Expected .toast-container rule in styles.css');
  const rule = blockMatch[1];

  assert.match(rule, /position:\s*fixed\s*;/, 'toast-container must be out-of-flow fixed so it never squeezes .nav-left');
  assert.match(rule, /top:\s*calc\(var\(--topbar-h,\s*62px\)\s*\+\s*10px/, 'toast-container must sit cleanly below the 62px topnav bar');
  assert.match(rule, /left:\s*50%\s*;/);
  assert.match(rule, /transform:\s*translateX\(-50%\)\s*;/);
  assert.match(rule, /max-width:\s*min\(92vw,\s*560px\)\s*;/);
  assert.equal(/flex:\s*1\b/.test(rule), false, 'toast-container must not compete for horizontal flex width inside header.topnav');

  // Verify responsive tablet/mobile overrides do not set conflicting left+right offsets against translateX(-50%)
  const allToastContainerBlocks = [...STYLES_CSS.matchAll(/\.toast-container\s*\{([^}]*)\}/g)].map((m) => m[1]);
  assert.ok(allToastContainerBlocks.length >= 3);
  for (const b of allToastContainerBlocks) {
    assert.equal(/\bright\s*:/.test(b), false, 'responsive .toast-container overrides must not set right: alongside translateX(-50%)');
  }

  const toastMatch = /\.toast\s*\{([^}]*)\}/.exec(STYLES_CSS);
  assert.ok(toastMatch, 'Expected .toast rule in styles.css');
  assert.match(toastMatch[1], /white-space:\s*normal\s*;/);
  assert.match(toastMatch[1], /overflow-wrap:\s*anywhere\s*;/);
});

test('Issue #497 Part 2: dev_stack /hub/login renders DevAdmin/DevMod/DevAlice/DevBob presets and enforces live Admin, Mod, and User permissions', async () => {
  const savedEnvRole = process.env.ANTS_HUB_DEV_ROLE;
  delete process.env.ANTS_HUB_DEV_ROLE;
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-dev-roles-497-'));
  const hub = devStack.createDevHub({
    dataDir: tmpDir,
    discordCfg: { enabled: false, rolesConfigured: false },
  });
  const srv = http.createServer(async (req, res) => {
    const parsedUrl = new URL(req.url, 'http://127.0.0.1');
    const handled = await hub.handleHttp(req, res, parsedUrl);
    if (!handled) {
      res.writeHead(404);
      res.end();
    }
  });
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;
  const base = `http://127.0.0.1:${port}`;
  const openSockets = [];

  try {
    // 1. GET /hub/login displays the 4 labeled role preset buttons
    const loginPage = await fetch(`${base}/hub/login`);
    assert.equal(loginPage.status, 200);
    const loginHtml = await loginPage.text();
    assert.match(loginHtml, /name="user"\s+value="DevAdmin"[^>]*>DevAdmin \(Admin\)<\/button>/);
    assert.match(loginHtml, /name="user"\s+value="DevMod"[^>]*>DevMod \(Moderator\)<\/button>/);
    assert.match(loginHtml, /name="user"\s+value="DevAlice"[^>]*>DevAlice \(User\)<\/button>/);
    assert.match(loginHtml, /name="user"\s+value="DevBob"[^>]*>DevBob \(User\)<\/button>/);

    // Helper to sign into /hub/login as a username and return cookie + /hub/me payload
    async function signInAs(username) {
      const res = await fetch(`${base}/hub/login`, {
        method: 'POST',
        headers: {
          'Content-Type': 'application/x-www-form-urlencoded',
          Origin: base,
        },
        body: `user=${encodeURIComponent(username)}`,
        redirect: 'manual',
      });
      assert.equal(res.status, 302);
      const cookie = extractCookieHeader(res);
      assert.ok(cookie.length > 0, `Expected session cookie for ${username}`);
      const meRes = await fetch(`${base}/hub/me`, { headers: { Cookie: cookie } });
      assert.equal(meRes.status, 200);
      const me = await meRes.json();
      return { cookie, me };
    }

    const adminAuth = await signInAs('DevAdmin');
    const modAuth = await signInAs('DevMod');
    const aliceAuth = await signInAs('DevAlice');
    const bobAuth = await signInAs('DevBob');

    // 2. /admin HTTP console + /admin/api/me: accessible to DevAdmin, forbidden (403) to DevMod & DevAlice
    const adminPageAsAdmin = await fetch(`${base}/admin`, { headers: { Cookie: adminAuth.cookie }, redirect: 'manual' });
    assert.equal(adminPageAsAdmin.status, 200);
    const adminMeAsAdmin = await fetch(`${base}/admin/api/me`, { headers: { Cookie: adminAuth.cookie } });
    assert.equal(adminMeAsAdmin.status, 200);
    const adminMeJson = await adminMeAsAdmin.json();
    assert.equal(adminMeJson.name, 'DevAdmin');
    assert.equal(adminMeJson.role, 'admin');

    const adminMeAsMod = await fetch(`${base}/admin/api/me`, { headers: { Cookie: modAuth.cookie } });
    assert.equal(adminMeAsMod.status, 403);
    const adminMeAsAlice = await fetch(`${base}/admin/api/me`, { headers: { Cookie: aliceAuth.cookie } });
    assert.equal(adminMeAsAlice.status, 403);

    // 3. /hub/ws welcome roles + live Admin/Mod/User chat slash commands
    const wsUrl = `ws://127.0.0.1:${port}/hub/ws`;
    const adminWs = await connectWsWithMessages(wsUrl, { Cookie: adminAuth.cookie, Origin: base });
    openSockets.push(adminWs);
    const adminWelcome = await adminWs.nextFor((m) => m.t === 'welcome');
    assert.equal(adminWelcome.you.name, 'DevAdmin');
    assert.equal(adminWelcome.you.role, 'admin');

    const modWs = await connectWsWithMessages(wsUrl, { Cookie: modAuth.cookie, Origin: base });
    openSockets.push(modWs);
    const modWelcome = await modWs.nextFor((m) => m.t === 'welcome');
    assert.equal(modWelcome.you.name, 'DevMod');
    assert.equal(modWelcome.you.role, 'mod');

    const aliceWs = await connectWsWithMessages(wsUrl, { Cookie: aliceAuth.cookie, Origin: base });
    openSockets.push(aliceWs);
    const aliceWelcome = await aliceWs.nextFor((m) => m.t === 'welcome');
    assert.equal(aliceWelcome.you.name, 'DevAlice');
    assert.equal(aliceWelcome.you.role, 'none');

    const bobWs = await connectWsWithMessages(wsUrl, { Cookie: bobAuth.cookie, Origin: base });
    openSockets.push(bobWs);
    const bobWelcome = await bobWs.nextFor((m) => m.t === 'welcome');
    assert.equal(bobWelcome.you.name, 'DevBob');
    assert.equal(bobWelcome.you.role, 'none');

    // Verify /help command catalog strictly reflects User vs Moderator vs Admin roles
    aliceWs.ws.send(JSON.stringify({ t: 'say', text: '/help' }));
    const aliceHelp = await aliceWs.nextFor((m) => m.t === 'reply' && m.c === 'help');
    assert.equal(aliceHelp.text.includes('/mute'), false, 'DevAlice (User) must not see mod commands');
    assert.equal(aliceHelp.text.includes('/ban'), false, 'DevAlice (User) must not see admin commands');

    modWs.ws.send(JSON.stringify({ t: 'say', text: '/help' }));
    const modHelp = await modWs.nextFor((m) => m.t === 'reply' && m.c === 'help');
    assert.equal(modHelp.text.includes('/mute NAME MIN'), true, 'DevMod (Moderator) sees mod commands');
    assert.equal(modHelp.text.includes('/ban NAME'), false, 'DevMod (Moderator) must not see admin-only /ban');

    adminWs.ws.send(JSON.stringify({ t: 'say', text: '/help' }));
    const adminHelp = await adminWs.nextFor((m) => m.t === 'reply' && m.c === 'help');
    assert.equal(adminHelp.text.includes('/ban NAME'), true, 'DevAdmin (Admin) sees admin-only /ban');
    assert.equal(adminHelp.text.includes('/noimages NAME'), true, 'DevAdmin (Admin) sees admin-only /noimages');

    // DevMod can execute live moderator /inspect and /announce commands, while DevAlice cannot pin announcements
    aliceWs.ws.send(JSON.stringify({ t: 'say', text: '/announce Unauthorized Alice pin' }));
    modWs.ws.send(JSON.stringify({ t: 'say', text: '/inspect DevBob' }));
    const modInspectReply = await modWs.nextFor((m) => m.t === 'reply' && m.c === 'inspect');
    assert.match(modInspectReply.text, /DevBob: online .* role=none/);

    modWs.ws.send(JSON.stringify({ t: 'say', text: '/announce Official Mod Notice' }));
    const modPin = await bobWs.nextFor((m) => m.t === 'pin');
    assert.equal(modPin.text, 'Official Mod Notice', 'Unauthorized Alice pin must be ignored while Mod pin succeeds');

    // DevAdmin can execute live admin-only /noimages command
    adminWs.ws.send(JSON.stringify({ t: 'say', text: '/noimages DevBob' }));
    const adminNoImgOk = await adminWs.nextFor((m) => (m.t === 'ok' || m.t === 'reply') && JSON.stringify(m).includes('DevBob'));
    assert.ok(adminNoImgOk);
  } finally {
    if (savedEnvRole === undefined) delete process.env.ANTS_HUB_DEV_ROLE;
    else process.env.ANTS_HUB_DEV_ROLE = savedEnvRole;
    for (const s of openSockets) s.close();
    if (typeof hub.close === 'function') hub.close();
    await new Promise((resolve) => srv.close(resolve));
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
