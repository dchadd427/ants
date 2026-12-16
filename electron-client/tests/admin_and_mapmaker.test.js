'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const vm = require('node:vm');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

const guards = require('../src/security_guards');
const devStack = require('../scripts/dev_stack');

function readRepo(...parts) {
  return fs.readFileSync(path.join(REPO_ROOT, ...parts), 'utf8');
}

function readClient(...parts) {
  return fs.readFileSync(path.join(CLIENT_DIR, ...parts), 'utf8');
}

test('Track 17 app.js & bridge: Map Maker stays embedded with unified top bar and Admin button opens real /admin (no chat dump)', async () => {
  const appJs = readClient('renderer', 'app.js');
  const bridgeJs = readClient('renderer', 'platform_bridge.js');
  const preloadJs = readClient('preload.js');
  const mainJs = readClient('main.js');

  // 1. Web Map Maker must NOT navigate away or hijack #viewMapMaker
  assert.ok(!appJs.includes("window.location.href = '/mapmaker'"), 'app.js must not redirect away to /mapmaker');
  assert.ok(!appJs.includes("view === 'mapmaker' && !platform.isElectron"), 'app.js must not split Web vs Electron Map Maker navigation');
  assert.ok(appJs.includes('/mapmaker?embed=1&theme=${themeParam}'), 'app.js must embed Map Maker with ?embed=1&theme=');
  assert.ok(appJs.includes('state.mapMakerPendingUrl = base'), 'app.js must defer committing mapMakerLoadedUrl until load completes');
  assert.ok(appJs.includes("mmFrame.addEventListener('error'"), 'app.js must clear mapMakerLoadedUrl on iframe error so retry works');
  assert.ok(mainJs.includes('`${httpOrigin}/hub/ai/keys`'), 'main.js must wire /hub/ai/keys for embedded Map Maker Connect an AI');
  assert.ok(mainJs.includes('`${wsOrigin}/hub/ai/ws`'), 'main.js must wire /hub/ai/ws for embedded Map Maker Connect an AI');

  // 2. Admin button must NEVER dump Admin command tips into Global Chat
  assert.ok(!appJs.includes('Admin commands: /help'), 'app.js must not dump admin commands into Global Chat');
  assert.ok(!appJs.includes('Admin commands listed in Global Chat.'), 'app.js must not toast chat-dumped admin commands');
  assert.ok(appJs.includes('platform.openAdminPage()'), 'btnAdminPanel must call platform.openAdminPage()');

  // 3. Electron IPC & hardened adminWindow wiring
  assert.ok(preloadJs.includes("openAdminWindow: () => ipcRenderer.invoke('hub:openAdminWindow')"), 'preload.js must expose openAdminWindow');
  assert.ok(mainJs.includes("ipcMain.handle('hub:openAdminWindow'"), 'main.js must register authorized hub:openAdminWindow IPC');
  assert.ok(mainJs.includes('isAllowedAdminNavUrl('), 'main.js must restrict adminWindow navigation via isAllowedAdminNavUrl');
  assert.ok(mainJs.includes('const adminUrl = `${serverOrigin}/admin?embed=1`;'), 'Electron adminWindow must open /admin?embed=1 to hide redundant outer web topbar');
  assert.ok(mainJs.includes("win.webContents.on('dom-ready'"), 'Electron adminWindow must enforce hiding header.topnav on dom-ready');
  assert.ok(mainJs.includes("header.topnav { display: none !important; }"), 'Electron adminWindow dom-ready CSS guard must hide header.topnav');
  assert.ok(mainJs.includes("win.webContents.on('will-redirect'"), 'adminWindow must restrict redirects via isAllowedAdminNavUrl');
  assert.ok(mainJs.includes("win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }))"), 'adminWindow must deny popups');
  assert.ok(mainJs.includes('if (adminWindow === win)'), 'adminWindow must clean up reference on closed');

  // 4. Web platform_bridge.openAdminPage() opens same-origin /admin tab with noopener and falls back if blocked
  const openedCalls = [];
  let openedChild = null;
  const fakeWin = {
    location: { protocol: 'http:', origin: 'http://127.0.0.1:8080', hostname: '127.0.0.1', href: 'http://127.0.0.1:8080/' },
    screen: { width: 1920, height: 1080 },
    devicePixelRatio: 1,
    open(url, target, features) {
      openedCalls.push({ url, target, features });
      if (openedCalls.length === 1) {
        openedChild = { closed: false, opener: 'parent' };
        return openedChild;
      }
      return null;
    },
    localStorage: { getItem: () => null, setItem() {} },
    URL,
    URLSearchParams,
    AbortController,
  };
  fakeWin.window = fakeWin;
  vm.runInNewContext(bridgeJs, fakeWin);
  const res1 = await fakeWin.AntsPlatform.openAdminPage();
  assert.equal(res1.ok, true);
  assert.equal(res1.url, 'http://127.0.0.1:8080/admin');
  assert.deepEqual(openedCalls[0], { url: 'http://127.0.0.1:8080/admin', target: '_blank', features: undefined });
  assert.equal(openedChild.opener, null);
  assert.equal(fakeWin.location.href, 'http://127.0.0.1:8080/');

  const res2 = await fakeWin.AntsPlatform.openAdminPage();
  assert.equal(res2.ok, true);
  assert.equal(fakeWin.location.href, 'http://127.0.0.1:8080/admin', 'popup-blocked fallback navigates current tab to /admin');

  // 5. Electron platform_bridge.openAdminPage() delegates to antsBridge.openAdminWindow()
  let ipcCalled = 0;
  const fakeElectronWin = {
    location: { protocol: 'file:', origin: 'null', hostname: '', href: 'file:///app/index.html' },
    antsBridge: {
      getPlatformInfo: async () => ({}),
      openAdminWindow: async () => {
        ipcCalled++;
        return { ok: true, url: 'https://play.playants.org/admin' };
      },
    },
    URL,
    URLSearchParams,
  };
  fakeElectronWin.window = fakeElectronWin;
  vm.runInNewContext(bridgeJs, fakeElectronWin);
  assert.equal(fakeElectronWin.AntsPlatform.isElectron, true);
  const res3 = await fakeElectronWin.AntsPlatform.openAdminPage();
  assert.equal(ipcCalled, 1);
  assert.equal(res3.ok, true);
});

test('web/site_theme_sync.js & site_theme.css: ?embed=1 sets data-embed="1" and hides duplicate header.sb while standalone stays untouched', () => {
  const syncSrc = readRepo('web', 'site_theme_sync.js');
  const cssSrc = readRepo('web', 'site_theme.css');

  function runSync(search, stored) {
    const doc = {
      documentElement: { dataset: {} },
      querySelector: () => null,
    };
    const win = {
      location: { search },
      localStorage: { getItem: () => stored || null },
      addEventListener() {},
      parent: {},
      opener: null,
    };
    vm.runInNewContext(syncSrc, { window: win, document: doc, URLSearchParams });
    return doc.documentElement.dataset;
  }

  const embedded = runSync('?embed=1&theme=sunlit-sandstone');
  assert.equal(embedded.embed, '1', '?embed=1 must set data-embed="1"');
  assert.equal(embedded.theme, 'sunlit-sandstone');
  assert.equal(embedded.themeMode, 'light');

  const standalone = runSync('?theme=emerald-canopy');
  assert.equal(standalone.embed, undefined, 'standalone /mapmaker without ?embed=1 must not set data-embed');
  assert.equal(standalone.theme, 'emerald-canopy');

  const falseEmbed = runSync('?embed=0');
  assert.equal(falseEmbed.embed, undefined, '?embed=0 must not set data-embed');

  assert.match(cssSrc, /html\[data-embed="1"\]\s+header\.sb\s*\{[^}]*display:\s*none\s*!important;/);
  assert.match(cssSrc, /html\[data-embed="1"\]\s+\.screen\.ed\s*\{[^}]*height:\s*100vh;/);
});

test('security_guards: /mapmaker* subFrame relaxes both frame-ancestors none & self while /admin stays strictly untouched; adminWindow nav is locked', () => {
  const mainFrame = { id: 'main' };
  const subFrame = { id: 'sub' };
  const origin = 'https://play.playants.org';

  // /mapmaker with frame-ancestors 'none' + X-Frame-Options DENY
  const mmNone = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: subFrame,
      resourceType: 'subFrame',
      url: `${origin}/mapmaker?embed=1&theme=colony-obsidian`,
      responseHeaders: {
        'X-Frame-Options': ['DENY'],
        'Content-Security-Policy': ["default-src 'self'; frame-ancestors 'none'"],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: origin }
  );
  assert.equal('X-Frame-Options' in mmNone, false);
  assert.equal(mmNone['Content-Security-Policy'][0], "default-src 'self'");
  assert.ok(!/frame-ancestors/i.test(mmNone['Content-Security-Policy'][0]));

  // /mapmaker with frame-ancestors 'self' + X-Frame-Options SAMEORIGIN
  const mmSelf = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 10,
      frame: subFrame,
      resourceType: 'subFrame',
      url: `${origin}/mapmaker?embed=1&theme=amber-anthill`,
      responseHeaders: {
        'X-Frame-Options': ['SAMEORIGIN'],
        'Content-Security-Policy': ["default-src 'self'; script-src 'self' 'wasm-unsafe-eval'; frame-ancestors 'self'"],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: origin }
  );
  assert.equal('X-Frame-Options' in mmSelf, false);
  assert.equal(mmSelf['Content-Security-Policy'][0], "default-src 'self'; script-src 'self' 'wasm-unsafe-eval'");
  assert.ok(!/frame-ancestors/i.test(mmSelf['Content-Security-Policy'][0]));

  // /admin MUST stay completely untouched even on mainWindow subFrame or mainFrame
  for (const rtype of ['subFrame', 'mainFrame']) {
    const adminResp = guards.applyDesktopResponseHeaders(
      {
        webContentsId: 10,
        frame: subFrame,
        resourceType: rtype,
        url: `${origin}/admin`,
        responseHeaders: {
          'X-Frame-Options': ['DENY'],
          'Content-Security-Policy': ["default-src 'none'; frame-ancestors 'none'"],
        },
      },
      { mainWindowId: 10, mainFrame, serverOrigin: origin }
    );
    assert.deepEqual(adminResp['X-Frame-Options'], ['DENY'], `/admin ${rtype} X-Frame-Options must stay DENY`);
    assert.deepEqual(
      adminResp['Content-Security-Policy'],
      ["default-src 'none'; frame-ancestors 'none'"],
      `/admin ${rtype} CSP must stay frame-ancestors 'none'`
    );
  }

  // Non-mainWindow webContents must NEVER get /mapmaker relaxation
  const mmOtherWin = guards.applyDesktopResponseHeaders(
    {
      webContentsId: 77,
      frame: subFrame,
      resourceType: 'subFrame',
      url: `${origin}/mapmaker?embed=1`,
      responseHeaders: {
        'X-Frame-Options': ['SAMEORIGIN'],
        'Content-Security-Policy': ["default-src 'self'; frame-ancestors 'self'"],
      },
    },
    { mainWindowId: 10, mainFrame, serverOrigin: origin }
  );
  assert.deepEqual(mmOtherWin['X-Frame-Options'], ['SAMEORIGIN']);
  assert.ok(mmOtherWin['Content-Security-Policy'][0].includes("frame-ancestors 'self'"));

  // isAllowedAdminNavUrl restricts adminWindow strictly to /admin*, /hub/login*, /hub/callback, and HTTPS Discord OAuth
  assert.equal(guards.isAllowedAdminNavUrl(`${origin}/admin`, origin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAdminNavUrl(`${origin}/admin?embed=1`, origin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAdminNavUrl(`${origin}/admin/`, origin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAdminNavUrl(`${origin}/hub/login?next=admin`, origin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAdminNavUrl(`${origin}/hub/callback?code=1&state=2`, origin, { isPackaged: true }), true);
  assert.equal(guards.isAllowedAdminNavUrl('https://discord.com/oauth2/authorize?client_id=1', origin, { isPackaged: true }), true);

  for (const blocked of [
    `${origin}/`,
    `${origin}/play`,
    `${origin}/mapmaker`,
    `${origin}/admin2`,
    'https://evil.example/admin',
    'http://discord.com/oauth2/authorize',
    'file:///etc/passwd',
    'javascript:alert(1)',
    'http://play.playants.org/admin',
  ]) {
    assert.equal(guards.isAllowedAdminNavUrl(blocked, origin, { isPackaged: true }), false, `admin nav must block ${blocked}`);
  }
});

test('dev_stack.js live /admin HTML, /admin.html 404, /admin/api/* and /hub/admin/api/* auth, CSRF, and moderation state', async () => {
  assert.equal(devStack.isSafeWebUpstreamPath('/admin/api/ban'), false, 'isSafeWebUpstreamPath must remain false for /admin/api/ban');

  const hub = devStack.createDevHub({
    persistProfiles: false,
    defaultRole: 'none',
    roles: {
      SiteOwner: 'owner',
      SiteAdmin: 'admin',
      SiteMod: 'mod',
      RegularUser: 'none',
      TargetUser: 'none',
    },
  });

  const srv = http.createServer(async (req, res) => {
    const parsedUrl = new URL(req.url, 'http://127.0.0.1');
    const handled = await hub.handleHttp(req, res, parsedUrl);
    if (!handled) {
      res.writeHead(404);
      res.end('Not found');
    }
  });
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const base = `http://127.0.0.1:${srv.address().port}`;

  try {
    // 1. GET /admin (200, placeholders replaced, strict framing/cache headers) & /admin.html (404) & /admin/ (301)
    const adminRes = await fetch(`${base}/admin`);
    assert.equal(adminRes.status, 200);
    assert.equal(adminRes.headers.get('cache-control'), 'no-store');
    assert.equal(adminRes.headers.get('x-frame-options'), 'DENY');
    assert.ok((adminRes.headers.get('content-security-policy') || '').includes("frame-ancestors 'none'"));
    assert.equal(adminRes.headers.get('x-robots-tag'), 'noindex, nofollow');
    const adminHtml = await adminRes.text();
    assert.ok(adminHtml.includes('admin_page.js'));
    assert.ok(!adminHtml.includes('@@GAME_VERSION@@') && !adminHtml.includes('@@BUILD_ID@@') && !adminHtml.includes('@@BUILD_DATE@@'));

    const adminHtmlDirect = await fetch(`${base}/admin.html`);
    assert.equal(adminHtmlDirect.status, 404, '/admin.html must return 404 matching nginx');

    const adminSlash = await fetch(`${base}/admin/`, { redirect: 'manual' });
    assert.equal(adminSlash.status, 301);
    assert.equal(adminSlash.headers.get('location'), '/admin');

    for (const asset of ['/admin.css', '/admin_analytics.css', '/admin_page.js', '/admin_bots.js', '/admin_rooms.js', '/admin_analytics.js', '/admin_map_pick.js', '/site_topnav.js', '/front/topnav.css']) {
      const aRes = await fetch(`${base}${asset}`);
      assert.equal(aRes.status, 200, `${asset} must return 200`);
      if (asset === '/site_topnav.js') {
        assert.match(aRes.headers.get('content-type') || '', /javascript/i, '/site_topnav.js must be served as JavaScript');
      }
    }

    // 2. Unauthenticated requests -> 401
    assert.equal((await fetch(`${base}/admin/api/me`)).status, 401);
    assert.equal((await fetch(`${base}/hub/admin/api/me`)).status, 401);
    assert.equal((await fetch(`${base}/hub/admin/api/status`)).status, 401);

    // 3. Regular user and moderator -> 403
    const regularCookie = hub.issueSignedCookie('RegularUser');
    const modCookie = hub.issueSignedCookie('SiteMod');
    assert.equal((await fetch(`${base}/admin/api/me`, { headers: { Cookie: regularCookie } })).status, 403);
    assert.equal((await fetch(`${base}/hub/admin/api/me`, { headers: { Cookie: regularCookie } })).status, 403);
    assert.equal((await fetch(`${base}/admin/api/me`, { headers: { Cookie: modCookie } })).status, 403);
    assert.equal((await fetch(`${base}/hub/admin/api/me`, { headers: { Cookie: modCookie } })).status, 403);

    // 4. Admin & Owner -> 200 + distinct per-session CSRF tokens
    const adminCookie = hub.issueSignedCookie('SiteAdmin');
    const ownerCookie = hub.issueSignedCookie('SiteOwner');

    const adminMeRes = await fetch(`${base}/admin/api/me`, { headers: { Cookie: adminCookie } });
    assert.equal(adminMeRes.status, 200);
    const adminMe = await adminMeRes.json();
    assert.equal(adminMe.name, 'SiteAdmin');
    assert.equal(adminMe.role, 'admin');
    assert.match(adminMe.ref, /^[0-9a-f]{16}$/);
    assert.ok(typeof adminMe.csrf === 'string' && adminMe.csrf.length >= 32);

    const hubMeRes = await fetch(`${base}/hub/admin/api/me`, { headers: { Cookie: adminCookie } });
    assert.equal(hubMeRes.status, 200);
    const hubMe = await hubMeRes.json();
    assert.equal(hubMe.name, 'SiteAdmin');
    assert.equal(hubMe.role, 'admin');
    assert.ok(typeof hubMe.csrf === 'string' && hubMe.csrf.length >= 32);
    assert.notEqual(hubMe.csrf, adminMe.csrf, 'hub and server CSRF tokens must be distinct');

    const ownerMeRes = await fetch(`${base}/admin/api/me`, { headers: { Cookie: ownerCookie } });
    assert.equal(ownerMeRes.status, 200);
    const ownerMe = await ownerMeRes.json();
    assert.equal(ownerMe.role, 'owner');

    // 5. All GET /admin/api/* endpoints return valid JSON shapes
    const mapsRes = await (await fetch(`${base}/admin/api/maps?state=waiting`, { headers: { Cookie: adminCookie } })).json();
    assert.deepEqual(mapsRes.maps, []);
    assert.equal(mapsRes.counts.waiting, 0);

    const auditRes = await (await fetch(`${base}/admin/api/audit?kind=maps`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(Array.isArray(auditRes.entries));

    const botMatches = await (await fetch(`${base}/admin/api/bot-matches`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(Array.isArray(botMatches.matches) && Array.isArray(botMatches.queues));

    const botSchedules = await (await fetch(`${base}/admin/api/bot-schedules`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(Array.isArray(botSchedules.schedules));

    const botOptions = await (await fetch(`${base}/admin/api/bot-options`, { headers: { Cookie: adminCookie } })).json();
    assert.equal(botOptions.maps.length, 6);

    const botRotation = await (await fetch(`${base}/admin/api/bot-rotation`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(Array.isArray(botRotation.lists['highest-score']) && Array.isArray(botRotation.lists['187']));

    // 6. CSRF & Sec-Fetch-Site enforcement on POST /hub/admin/api/*
    const noCsrfBan = await fetch(`${base}/hub/admin/api/ban`, {
      method: 'POST',
      headers: { Cookie: adminCookie, Origin: base, 'Sec-Fetch-Site': 'same-origin', 'Content-Type': 'application/json' },
      body: JSON.stringify({ account: 'TargetUser' }),
    });
    assert.equal(noCsrfBan.status, 403);

    const wrongCsrfBan = await fetch(`${base}/hub/admin/api/ban`, {
      method: 'POST',
      headers: {
        Cookie: adminCookie,
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        'Content-Type': 'application/json',
        'X-Ants-Csrf': adminMe.csrf, // server token must NOT work on hub door
      },
      body: JSON.stringify({ account: 'TargetUser' }),
    });
    assert.equal(wrongCsrfBan.status, 403);

    const crossSiteBan = await fetch(`${base}/hub/admin/api/ban`, {
      method: 'POST',
      headers: {
        Cookie: adminCookie,
        Origin: base,
        'Sec-Fetch-Site': 'cross-site',
        'Content-Type': 'application/json',
        'X-Ants-Csrf': hubMe.csrf,
      },
      body: JSON.stringify({ account: 'TargetUser' }),
    });
    assert.equal(crossSiteBan.status, 403);

    // 7. Live moderation writes + reads (/hub/admin/api/bans, mutes, imagesoff, modlog, status, analytics)
    const hubPost = (name, payload) =>
      fetch(`${base}/hub/admin/api/${name}`, {
        method: 'POST',
        headers: {
          Cookie: adminCookie,
          Origin: base,
          'Sec-Fetch-Site': 'same-origin',
          'Content-Type': 'application/json',
          'X-Ants-Csrf': hubMe.csrf,
        },
        body: JSON.stringify(payload),
      });

    assert.equal((await hubPost('ban', { account: 'TargetUser' })).status, 200);
    const bansJson = await (await fetch(`${base}/hub/admin/api/bans`, { headers: { Cookie: adminCookie } })).json();
    assert.equal(bansJson.bans.length, 1);
    assert.equal(bansJson.bans[0].name, 'TargetUser');
    assert.equal((await hubPost('unban', { account: bansJson.bans[0].ref })).status, 200);
    assert.equal((await (await fetch(`${base}/hub/admin/api/bans`, { headers: { Cookie: adminCookie } })).json()).bans.length, 0);

    assert.equal((await hubPost('mute', { account: 'TargetUser', minutes: 15 })).status, 200);
    const mutesJson = await (await fetch(`${base}/hub/admin/api/mutes`, { headers: { Cookie: adminCookie } })).json();
    assert.equal(mutesJson.mutes.length, 1);
    assert.equal(mutesJson.mutes[0].name, 'TargetUser');
    assert.equal((await hubPost('unmute', { account: mutesJson.mutes[0].ref })).status, 200);

    assert.equal((await hubPost('noimages', { account: 'TargetUser' })).status, 200);
    const imgOffJson = await (await fetch(`${base}/hub/admin/api/imagesoff`, { headers: { Cookie: adminCookie } })).json();
    assert.equal(imgOffJson.imagesoff.length, 1);
    assert.equal(imgOffJson.imagesoff[0].name, 'TargetUser');
    assert.equal((await hubPost('images', { account: imgOffJson.imagesoff[0].ref })).status, 200);

    assert.equal((await hubPost('nopic', { account: 'TargetUser' })).status, 200);
    const hiddenJson = await (await fetch(`${base}/hub/admin/api/hidden`, { headers: { Cookie: adminCookie } })).json();
    assert.equal(hiddenJson.hidden.length, 1);
    assert.equal(hiddenJson.hidden[0].name, 'TargetUser');
    assert.equal((await hubPost('pic', { account: hiddenJson.hidden[0].ref })).status, 200);
    assert.equal((await (await fetch(`${base}/hub/admin/api/hidden`, { headers: { Cookie: adminCookie } })).json()).hidden.length, 0);

    assert.equal((await hubPost('del', { line: 999999 })).status, 404);
    assert.equal((await hubPost('del', { line: -1 })).status, 400);

    const modlogJson = await (await fetch(`${base}/hub/admin/api/modlog`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(modlogJson.modlog.length >= 8, 'modlog must record ban/unban/mute/unmute/noimages/images/nopic/pic actions');

    const statusJson = await (await fetch(`${base}/hub/admin/api/status`, { headers: { Cookie: adminCookie } })).json();
    assert.ok(statusJson.store && typeof statusJson.store.lines === 'number');
    assert.ok(statusJson.images && statusJson.images.on === true);
    assert.ok(statusJson.health && typeof statusJson.health.roles === 'string');
    assert.ok(statusJson.version && statusJson.version.code === 'devlocal');

    const analyticsRes = await hubPost('analytics', { from: '2026-12-01', to: '2026-12-07' });
    assert.equal(analyticsRes.status, 200);
    const analyticsJson = await analyticsRes.json();
    assert.equal(analyticsJson.days.length, 7);
    assert.ok(analyticsJson.counter && analyticsJson.lists);
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }
});
