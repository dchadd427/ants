'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const RENDERER_DIR = path.join(__dirname, '..', 'renderer');
const PLATFORM_BRIDGE_SRC = fs.readFileSync(path.join(RENDERER_DIR, 'platform_bridge.js'), 'utf8');
const APP_SRC = fs.readFileSync(path.join(RENDERER_DIR, 'app.js'), 'utf8');
const NAME_SHEET_SRC = fs.readFileSync(path.join(RENDERER_DIR, 'name_sheet.js'), 'utf8');

function createBrowserPlatform(fetchImpl) {
  const timers = [];
  const win = {
    location: { origin: 'https://play.playants.org', href: 'https://play.playants.org/', protocol: 'https:', host: 'play.playants.org', search: '' },
    localStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    sessionStorage: { getItem: () => null, setItem: () => {}, removeItem: () => {} },
    navigator: { userAgent: 'Mozilla/5.0', onLine: true },
    document: { querySelector: () => null, getElementById: () => null, addEventListener: () => {} },
    addEventListener: () => {},
    removeEventListener: () => {},
    fetch: fetchImpl,
    setTimeout: (fn, ms) => { timers.push(ms); fn(); return timers.length; },
    clearTimeout: () => {},
    setInterval: () => 1,
    clearInterval: () => {},
    URL,
    URLSearchParams,
    console,
  };
  win.window = win;
  win.self = win;
  win.globalThis = win;
  vm.runInNewContext(PLATFORM_BRIDGE_SRC, win);
  return { platform: win.AntsPlatform, timers };
}

test('Issue #780: platform_bridge logoutDiscord succeeds on 200 and retries once on transient 429/5xx/network error', async () => {
  // 1. Clean 200 OK
  {
    const calls = [];
    const { platform } = createBrowserPlatform(async (url, init) => {
      calls.push({ url, init });
      return { ok: true, status: 200 };
    });
    const res = await platform.logoutDiscord();
    assert.deepEqual({ ...res }, { ok: true, status: 200 });
    assert.equal(calls.length, 1);
    assert.equal(calls[0].url, 'https://play.playants.org/hub/logout');
    assert.equal(calls[0].init.method, 'POST');
    assert.equal(calls[0].init.credentials, 'include');
    assert.equal(calls[0].init.cache, 'no-store');
  }

  // 2. Transient 429 with Retry-After -> retries once -> 200 OK
  {
    let n = 0;
    const { platform, timers } = createBrowserPlatform(async () => {
      n += 1;
      if (n === 1) {
        return {
          ok: false,
          status: 429,
          headers: { get: (k) => (k.toLowerCase() === 'retry-after' ? '5' : null) },
        };
      }
      return { ok: true, status: 200 };
    });
    const res = await platform.logoutDiscord();
    assert.deepEqual({ ...res }, { ok: true, status: 200, retried: true });
    assert.equal(n, 2);
    assert.deepEqual(timers, [1500]); // capped at 1500ms
  }

  // 3. Transient network throw -> retries once -> 200 OK
  {
    let n = 0;
    const { platform, timers } = createBrowserPlatform(async () => {
      n += 1;
      if (n === 1) throw new Error('network hiccup');
      return { ok: true, status: 200 };
    });
    const res = await platform.logoutDiscord();
    assert.deepEqual({ ...res }, { ok: true, status: 200, retried: true });
    assert.equal(n, 2);
    assert.deepEqual(timers, [350]);
  }

  // 4. Persistent 429 -> retries once -> NEVER pretends { ok: true }
  {
    let n = 0;
    const { platform } = createBrowserPlatform(async () => {
      n += 1;
      return { ok: false, status: 429 };
    });
    const res = await platform.logoutDiscord();
    assert.equal(n, 2);
    assert.equal(res.ok, false);
    assert.equal(res.status, 429);
    assert.match(res.error, /rate-limited/i);
  }

  // 5. Persistent network failure -> retries once -> NEVER pretends { ok: true }
  {
    let n = 0;
    const { platform } = createBrowserPlatform(async () => {
      n += 1;
      throw new Error('offline');
    });
    const res = await platform.logoutDiscord();
    assert.equal(n, 2);
    assert.equal(res.ok, false);
    assert.equal(res.status, 0);
    assert.match(res.error, /Could not sign out/i);
  }

  // 6. Non-transient 403 -> does not retry, returns ok: false
  {
    let n = 0;
    const { platform } = createBrowserPlatform(async () => {
      n += 1;
      return { ok: false, status: 403 };
    });
    const res = await platform.logoutDiscord();
    assert.equal(n, 1);
    assert.equal(res.ok, false);
    assert.equal(res.status, 403);
  }
});

test('Issue #780: app.js handleDiscordLogout refuses to clear local auth state if /hub/logout failed', async () => {
  const fnMatch = APP_SRC.match(/async function handleDiscordLogout\(\)\s*\{[\s\S]*?\n  \}/);
  assert.ok(fnMatch, 'handleDiscordLogout must exist in app.js');

  const toasts = [];
  let reconnected = 0;
  let updatedHeader = 0;
  const state = {
    devUser: '',
    wsAuthenticated: true,
    cloudSettingsSyncedFor: 'acct-1',
    wsReconnecting: false,
    initialAuthSignedIn: true,
    discordUser: { name: 'EmailOnlyUser', nick: 'EmailOnlyUser', tag: '', role: 'none', avatarUrl: '' },
    playIdentity: { name: 'EmailOnlyUser', pass: 'secret', fetchedAt: 100 },
    rejoinMatchOffer: null,
    lobbyClient: null,
    activeView: 'hub',
  };
  let nextLogoutRes = { ok: false, status: 429, error: 'Sign out was rate-limited. Please try again in a moment.' };
  const sandbox = {
    state,
    platform: { logoutDiscord: async () => nextLogoutRes },
    nameSheetCtrl: null,
    showToast: (msg, isErr) => toasts.push({ msg, isErr: Boolean(isErr) }),
    updateProfileHeader: () => { updatedHeader += 1; },
    renderLobbyView: () => {},
    connectGlobalChat: () => { reconnected += 1; },
    refreshRejoinMatchOffer: () => {},
    renderRejoinMatchBar: () => {},
    getActivePlayDisplayName: () => 'Guest',
  };
  vm.runInNewContext(`${fnMatch[0]}\nthis.handleDiscordLogout = handleDiscordLogout;`, sandbox);

  // Failed server logout keeps user signed in and surfaces error toast.
  const failed = await sandbox.handleDiscordLogout();
  assert.equal(failed, false);
  assert.equal(state.wsAuthenticated, true);
  assert.equal(state.discordUser.name, 'EmailOnlyUser');
  assert.equal(reconnected, 0);
  assert.equal(updatedHeader, 0);
  assert.equal(toasts.length, 1);
  assert.equal(toasts[0].isErr, true);
  assert.match(toasts[0].msg, /rate-limited/i);

  // Successful server logout clears local session state and reconnects as guest.
  nextLogoutRes = { ok: true, status: 200 };
  await sandbox.handleDiscordLogout();
  assert.equal(state.wsAuthenticated, false);
  assert.equal(state.discordUser, null);
  assert.equal(reconnected, 1);
  assert.equal(updatedHeader, 1);
  assert.equal(toasts[1].msg, 'Signed out.');
  assert.equal(toasts[1].isErr, false);
});

test('Issue #780: unlinked / email-only signed-in accounts never display stale Discord sublabel in app.js or name_sheet.js', () => {
  assert.doesNotMatch(
    APP_SRC.match(/function updateProfileHeader\(\)\s*\{[\s\S]*?\n  \}/)[0],
    /['"]Discord['"]/,
    'updateProfileHeader must never hardcode Discord as the signed-in status sublabel'
  );
  assert.doesNotMatch(
    NAME_SHEET_SRC.match(/const subEl = \$\('nameSheetSubtitle'\);[\s\S]*?const tagSection =/)[0],
    /['"]Discord['"]/,
    'nameSheetSubtitle must not hardcode Discord for signed-in accounts'
  );
});
