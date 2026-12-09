'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const os = require('node:os');
const path = require('node:path');
const { WebSocket } = require('ws');

const CLIENT_DIR = path.resolve(__dirname, '..');
const REPO_ROOT = path.resolve(CLIENT_DIR, '..');

// Provide AntsNameLetters globally before loading name_sheet.js (same load order as index.html)
const NameLetters = require(path.join(REPO_ROOT, 'web', 'front', 'name_letters.js'));
globalThis.AntsNameLetters = NameLetters;

const NameSheet = require(path.join(CLIENT_DIR, 'renderer', 'name_sheet.js'));
const devStack = require(path.join(CLIENT_DIR, 'scripts', 'dev_stack.js'));

class StubNode {
  constructor(id, tagName) {
    this.id = id || '';
    this.tagName = (tagName || 'div').toUpperCase();
    this.className = '';
    this.textContent = '';
    this.value = '';
    this.disabled = false;
    this.readOnly = false;
    this.title = '';
    this.src = '';
    this.alt = '';
    this.childNodes = [];
    this.attributes = {};
    this.listeners = {};
    this._classes = new Set();
    this.classList = {
      add: (...ns) => {
        for (const n of ns) if (n) this._classes.add(n);
        this.className = Array.from(this._classes).join(' ');
      },
      remove: (...ns) => {
        for (const n of ns) this._classes.delete(n);
        this.className = Array.from(this._classes).join(' ');
      },
      toggle: (n, force) => {
        const on = force !== undefined ? Boolean(force) : !this._classes.has(n);
        if (on) this._classes.add(n);
        else this._classes.delete(n);
        this.className = Array.from(this._classes).join(' ');
        return on;
      },
      contains: (n) => this._classes.has(n),
    };
  }
  get firstChild() { return this.childNodes[0] || null; }
  appendChild(c) { this.childNodes.push(c); return c; }
  removeChild(c) {
    const i = this.childNodes.indexOf(c);
    if (i >= 0) this.childNodes.splice(i, 1);
    return c;
  }
  setAttribute(k, v) { this.attributes[k] = String(v); }
  getAttribute(k) { return this.attributes[k]; }
  addEventListener(type, fn) { (this.listeners[type] = this.listeners[type] || []).push(fn); }
  dispatch(type, ev) {
    const payload = { target: this, preventDefault: () => {}, ...(ev || {}) };
    for (const fn of this.listeners[type] || []) fn(payload);
  }
  focus() { this._focused = true; }
  select() { this._selected = true; }
}

function createSheetDom() {
  const byId = new Map();
  const ids = [
    'nameSheetOverlay', 'nameSheetModal', 'nameSheetTitle', 'nameSheetSubtitle',
    'btnCloseNameSheet', 'nameSheetBanner', 'nameSheetPreviewAvatar', 'nameSheetPreviewAvatarDot',
    'nameSheetPreviewTag', 'nameSheetPreviewNick', 'nameSheetPreviewGuest', 'nameSheetPreviewRole',
    'nameSheetPreviewNote', 'nameSheetNickLabel', 'nameSheetCooldownBadge', 'nameSheetNickCount',
    'nameSheetNickWrap', 'nameSheetNickInput', 'nameSheetNickLockedPill', 'nameSheetNickStateIcon',
    'nameSheetNickStatus', 'nameSheetTagSection', 'nameSheetTagEditablePill', 'nameSheetTagCount',
    'nameSheetTagWrap', 'nameSheetTagInput', 'nameSheetTagPreviewPill', 'btnClearNameSheetTag',
    'nameSheetTagStatus', 'nameSheetGuestNotice', 'btnNameSheetDiscordSignIn',
    'btnCancelNameSheet', 'btnSaveNameSheet', 'profilePill',
  ];
  for (const id of ids) {
    const node = new StubNode(id);
    if (id === 'nameSheetOverlay') node.classList.add('hidden');
    byId.set(id, node);
  }
  const winListeners = {};
  const doc = {
    getElementById: (id) => byId.get(id) || null,
    createElement: (tag) => new StubNode('', tag),
    createElementNS: (_ns, tag) => new StubNode('', tag),
    createTextNode: (txt) => ({ nodeType: 3, textContent: String(txt) }),
  };
  const win = {
    addEventListener: (type, fn) => { (winListeners[type] = winListeners[type] || []).push(fn); },
    dispatch: (type, ev) => {
      const payload = { preventDefault: () => {}, ...(ev || {}) };
      for (const fn of winListeners[type] || []) fn(payload);
    },
  };
  return { byId, doc, win, $: (id) => byId.get(id) };
}

function collectText(node) {
  if (!node) return '';
  if (node.nodeType === 3) return node.textContent || '';
  if (node.childNodes && node.childNodes.length > 0) {
    return node.childNodes.map(collectText).join('');
  }
  return node.textContent || '';
}

test('name_sheet pure helpers: all 17 refusal words, cooldown formatting, avatar initial never [, and safe DOM formatting', () => {
  const expectedWords = [
    'empty', 'short', 'long', 'chars', 'script', 'alphabets', 'reserved',
    'rude', 'staff', 'bot', 'taken', 'lookalike', 'soon', 'rate', 'busy',
    'nick', 'banned',
  ];
  assert.deepEqual(Array.from(NameSheet.REFUSAL_WORDS), expectedWords);

  const nowSec = 1700000000;
  for (const word of expectedWords) {
    const msgNick = NameSheet.describeNameRefusal(word, 'nick', nowSec + 3600, nowSec);
    assert.equal(typeof msgNick, 'string');
    assert.ok(msgNick.length >= 12, `nick refusal for "${word}" must be a clear human sentence`);
    assert.ok(!msgNick.includes('undefined'), `nick refusal for "${word}" must not contain undefined`);
  }
  // Distinct tag messaging for length/chars/reserved/staff/bot/nick
  assert.match(NameSheet.describeNameRefusal('short', 'tag'), /2[\u2013-]5/);
  assert.match(NameSheet.describeNameRefusal('staff', 'tag'), /staff/i);
  assert.match(NameSheet.describeNameRefusal('bot', 'tag'), /bot/i);
  assert.match(NameSheet.describeNameRefusal('nick', 'tag'), /nickname first/i);

  // Cooldown formatting matches Preview 9 ("Next change in Xh Ym")
  assert.equal(NameSheet.formatCooldownRemaining(nowSec + 18 * 3600 + 42 * 60, nowSec), 'Next change in 18h 42m');
  assert.equal(NameSheet.formatCooldownRemaining(nowSec + 15 * 60, nowSec), 'Next change in 15m');
  assert.equal(NameSheet.formatCooldownRemaining(nowSec + 20, nowSec), 'Next change in <1m');
  assert.equal(NameSheet.formatCooldownRemaining(nowSec - 5, nowSec), '');

  // Avatar initial ALWAYS uses nickname first letter, never '['
  assert.equal(NameSheet.getAvatarInitial('[ANT] Kestrel'), 'K');
  assert.equal(NameSheet.getAvatarInitial('[Bee] wren'), 'W');
  assert.equal(NameSheet.getAvatarInitial('Wren (Guest)'), 'W');
  assert.equal(NameSheet.getAvatarInitial('[\u041a\u041e\u0422] \u041b\u0438\u0441'), '\u041b');
  assert.equal(NameSheet.getAvatarInitial(''), '?');

  // appendFormattedName builds pure DOM nodes with dimmer .nm-tag and .nm-guest
  const { doc } = createSheetDom();
  const c1 = doc.createElement('span');
  NameSheet.appendFormattedName(doc, c1, 'Kestrel', 'Ant');
  assert.equal(c1.childNodes[0].className, 'nm-tag');
  assert.equal(c1.childNodes[0].textContent, '[Ant]');
  assert.equal(collectText(c1), '[Ant] Kestrel');

  const c2 = doc.createElement('span');
  NameSheet.appendFormattedName(doc, c2, '[PRO] <script>alert(1)</script>', '');
  assert.equal(c2.childNodes[0].className, 'nm-tag');
  assert.equal(c2.childNodes[0].textContent, '[PRO]');
  assert.equal(collectText(c2), '[PRO] <script>alert(1)</script>');

  const c3 = doc.createElement('span');
  NameSheet.appendFormattedName(doc, c3, 'Wren (Guest)', '');
  assert.equal(c3.childNodes[1].className, 'nm-guest');
  assert.equal(c3.childNodes[1].textContent, ' (Guest)');
  assert.equal(collectText(c3), 'Wren (Guest)');

  // Guest offline validator
  assert.equal(NameSheet.validateGuestOffline('Wren').ok, true);
  assert.equal(NameSheet.validateGuestOffline('Wren').shown, 'Wren (Guest)');
  assert.equal(NameSheet.validateGuestOffline('ab').why, 'short');
  assert.equal(NameSheet.validateGuestOffline('A'.repeat(17)).why, 'long');
  assert.equal(NameSheet.validateGuestOffline('12345').why, 'chars');
  assert.equal(NameSheet.validateGuestOffline('A--B').why, 'chars');
  assert.equal(NameSheet.validateGuestOffline('A\u0430bc').why, 'alphabets');
  assert.equal(NameSheet.validateGuestOffline('\u03b1\u03b2\u03b3').why, 'script');
  assert.equal(NameSheet.validateGuestOffline('Guest 123456').why, 'reserved');
  assert.equal(NameSheet.validateGuestOffline('admin').why, 'reserved');
});

test('name_sheet DOM controller: signed-in flow, debounce, stale seqs, 24h cooldown tag-only save, guest offline fallback, Esc & Enter', async () => {
  const dom = createSheetDom();
  let now = 1700000000 * 1000;
  let user = {
    signedIn: true,
    name: 'DevAlice',
    nick: '',
    tag: '',
    role: 'admin',
    avatarUrl: '',
    nickat: 0,
    nickfree: 0,
  };
  let guestName = 'Wren';
  let wsOpen = true;
  const sentFrames = [];
  const toasts = [];
  let savedGuest = null;
  let savedSigned = null;

  const ctrl = NameSheet.createNameSheetController({
    document: dom.doc,
    window: dom.win,
    nowMs: () => now,
    debounceMs: 25,
    getUser: () => user,
    getGuestName: () => guestName,
    isWsOpen: () => wsOpen,
    sendWsFrame: (frame) => {
      sentFrames.push(frame);
      return true;
    },
    onSaveGuest: (nick, shown) => {
      guestName = nick;
      savedGuest = { nick, shown };
    },
    onSavedSignedIn: (shown, nick, tag) => {
      savedSigned = { shown, nick, tag };
    },
    showToast: (msg, isErr) => toasts.push({ msg, isErr: Boolean(isErr) }),
  });
  ctrl.wireEvents();

  // 1. Open signed-in first-time sheet -> prefills Discord name and runs immediate check
  ctrl.open();
  assert.equal(ctrl.isOpen(), true);
  assert.equal(dom.$('nameSheetTitle').textContent, 'Your Name & Clan Tag');
  assert.equal(dom.$('nameSheetTagSection').classList.contains('hidden'), false);
  assert.equal(dom.$('nameSheetPreviewRole').textContent, 'ADMIN');
  assert.equal(sentFrames.length, 1);
  assert.equal(sentFrames[0].t, 'name');
  assert.equal(sentFrames[0].save, false);

  // User types new nickname + mixed-case clan tag -> debounced check
  dom.$('nameSheetNickInput').value = 'Kestrel';
  dom.$('nameSheetNickInput').dispatch('input');
  dom.$('nameSheetTagInput').value = 'Ant';
  dom.$('nameSheetTagInput').dispatch('input');
  assert.equal(dom.$('nameSheetPreviewAvatar').childNodes[0].textContent, 'K');
  assert.equal(dom.$('nameSheetPreviewTag').textContent, '[Ant]');
  assert.equal(dom.$('nameSheetPreviewNick').textContent, 'Kestrel');
  assert.equal(dom.$('btnSaveNameSheet').disabled, true, 'Save stays disabled while debounce is pending');

  await new Promise((r) => setTimeout(r, 45));
  assert.equal(sentFrames.length, 2);
  const checkReq = sentFrames[1];
  assert.deepEqual(checkReq, { t: 'name', r: checkReq.r, nick: 'Kestrel', tag: 'Ant', save: false });

  // Stale reply for r=1 must be ignored
  ctrl.onNameFrame({ t: 'name', r: 1, ok: false, nick: { ok: false, why: 'taken' }, tag: { ok: true }, saved: false });
  assert.equal(ctrl.getState().checkInFlight, true, 'stale check reply must be ignored');

  // Matching reply enables Save
  ctrl.onNameFrame({ t: 'name', r: checkReq.r, ok: true, nick: { ok: true }, tag: { ok: true }, shown: '[Ant] Kestrel', saved: false });
  assert.equal(dom.$('btnSaveNameSheet').disabled, false);
  assert.match(dom.$('nameSheetNickStatus').textContent, /First nickname is free/);

  // Enter saves -> sends save:true, disables button while in-flight, closes cleanly on saved:true
  dom.$('nameSheetTagInput').dispatch('keydown', { key: 'Enter' });
  assert.equal(sentFrames.length, 3);
  const saveReq = sentFrames[2];
  assert.deepEqual(saveReq, { t: 'name', r: saveReq.r, nick: 'Kestrel', tag: 'Ant', save: true });
  assert.equal(dom.$('btnSaveNameSheet').disabled, true, 'Save disabled while in-flight');
  assert.equal(dom.$('btnSaveNameSheet').textContent, 'Saving...');

  ctrl.onNameFrame({ t: 'name', r: saveReq.r, ok: true, nick: { ok: true }, tag: { ok: true }, shown: '[Ant] Kestrel', saved: true });
  assert.equal(ctrl.isOpen(), false, 'Sheet closes cleanly on saved:true');
  assert.deepEqual(savedSigned, { shown: '[Ant] Kestrel', nick: 'Kestrel', tag: 'Ant' });
  assert.match(toasts[toasts.length - 1].msg, /\[Ant\] Kestrel/);

  // 2. 24h Cooldown state: nickname locked with amber badge, Clan Tag remains editable and Save reads "Save Tag"
  user = {
    signedIn: true,
    name: 'Kestrel',
    nick: 'Kestrel',
    tag: 'Ant',
    role: 'none',
    avatarUrl: '',
    nickat: Math.floor(now / 1000) - 3600,
    nickfree: Math.floor(now / 1000) + 18 * 3600 + 42 * 60,
  };
  sentFrames.length = 0;
  ctrl.open();
  assert.equal(dom.$('nameSheetNickInput').disabled, true, 'Nickname input must be locked during 24h cooldown');
  assert.equal(dom.$('nameSheetCooldownBadge').classList.contains('hidden'), false);
  assert.equal(dom.$('nameSheetCooldownBadge').textContent, 'Next change in 18h 42m');
  assert.equal(dom.$('nameSheetNickLockedPill').classList.contains('hidden'), false);
  assert.equal(dom.$('nameSheetTagEditablePill').classList.contains('hidden'), false);
  assert.equal(dom.$('btnSaveNameSheet').textContent, 'Save Tag');

  // Clear tag button triggers immediate check with empty tag & unchanged nick
  dom.$('btnClearNameSheetTag').dispatch('click');
  const clearCheck = sentFrames[sentFrames.length - 1];
  assert.equal(clearCheck.nick, 'Kestrel');
  assert.equal(clearCheck.tag, '');
  assert.equal(clearCheck.save, false);
  ctrl.onNameFrame({ t: 'name', r: clearCheck.r, ok: true, nick: { ok: true }, tag: { ok: true }, shown: 'Kestrel', saved: false });
  assert.equal(dom.$('btnSaveNameSheet').disabled, false, 'Save Tag enabled after clearing tag during nick cooldown');
  assert.equal(dom.$('btnSaveNameSheet').textContent, 'Save Tag');

  // Esc closes cleanly
  dom.win.dispatch('keydown', { key: 'Escape' });
  assert.equal(ctrl.isOpen(), false);

  // 3. Guest mode: WS check when open, graceful offline fallback when WS closed
  user = { signedIn: false };
  wsOpen = true;
  sentFrames.length = 0;
  ctrl.open();
  assert.equal(dom.$('nameSheetTitle').textContent, 'Your Name');
  assert.equal(dom.$('nameSheetTagSection').classList.contains('hidden'), true);
  assert.equal(dom.$('nameSheetPreviewAvatar').classList.contains('is-guest'), true);
  assert.equal(dom.$('nameSheetPreviewGuest').textContent, '(Guest)');
  assert.equal(sentFrames[0].guest, true);
  assert.equal(sentFrames[0].save, undefined);

  // Offline guest fallback
  wsOpen = false;
  dom.$('nameSheetNickInput').value = 'Bramble';
  dom.$('nameSheetNickInput').dispatch('input');
  await new Promise((r) => setTimeout(r, 45));
  assert.equal(dom.$('btnSaveNameSheet').disabled, false, 'Offline guest check enables Save Name');
  assert.equal(dom.$('btnSaveNameSheet').textContent, 'Save Name');
  dom.$('btnSaveNameSheet').dispatch('click');
  assert.equal(ctrl.isOpen(), false);
  assert.deepEqual(savedGuest, { nick: 'Bramble', shown: 'Bramble (Guest)' });
});

test('dev_stack.js Track 15 parity: WS name check/save, 24h cooldown, case-preserving tags, lookalikes, chat/presence tags, /hub/me play.pass, /rename reset, and profile persistence', async () => {
  let fakeNowMs = 1700000000 * 1000;
  const tmpDir = fs.mkdtempSync(path.join(os.tmpdir(), 'ants-dev-nick-'));
  const profilesPath = path.join(tmpDir, 'dev-profiles.json');
  const gateSecret = 'a'.repeat(64);

  const hub = devStack.createDevHub({
    now: () => fakeNowMs,
    profilesPath,
    adminGateSecret: gateSecret,
    roles: { ModUser: 'mod', AliceAcct: 'none', BobAcct: 'none', BannedAcct: 'none' },
    banned: ['BannedAcct'],
    rateLimits: { frameBurst: 60, nameCheckBurst: 60, nameSaveBurst: 20 },
  });

  const srv = http.createServer((req, res) => {
    const parsed = new URL(req.url, 'http://127.0.0.1');
    hub.handleHttp(req, res, parsed).then((handled) => {
      if (!handled) { res.writeHead(404); res.end(); }
    });
  });
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;

  const openWs = (userName) => new Promise((resolve, reject) => {
    const headers = {};
    if (userName) {
      const token = hub.issueSessionToken(userName);
      headers.Authorization = `Bearer ${token}`;
    }
    const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, { headers });
    const msgs = [];
    const waiters = [];
    ws.on('message', (raw) => {
      const parsed = JSON.parse(String(raw));
      msgs.push(parsed);
      for (let i = waiters.length - 1; i >= 0; i--) {
        if (waiters[i].pred(parsed)) {
          const w = waiters.splice(i, 1)[0];
          clearTimeout(w.timer);
          w.resolve(parsed);
        }
      }
    });
    const waitFor = (pred, timeoutMs = 2000) => {
      const existing = msgs.find(pred);
      if (existing) return Promise.resolve(existing);
      return new Promise((res, rej) => {
        const timer = setTimeout(() => rej(new Error('Timed out waiting for WS frame')), timeoutMs);
        waiters.push({ pred, resolve: res, timer });
      });
    };
    const nextFor = (pred, timeoutMs = 2000) => new Promise((res, rej) => {
      const timer = setTimeout(() => rej(new Error('Timed out waiting for next WS frame')), timeoutMs);
      waiters.push({ pred, resolve: res, timer });
    });
    ws.once('open', async () => {
      await waitFor((m) => m.t === 'welcome');
      resolve({ ws, msgs, waitFor, nextFor, token: headers.Authorization ? headers.Authorization.slice(7) : '' });
    });
    ws.once('error', reject);
  });

  const httpGetJson = (urlPath, headers = {}) => new Promise((resolve, reject) => {
    const req = http.request({ hostname: '127.0.0.1', port, path: urlPath, method: 'GET', headers }, (res) => {
      let body = '';
      res.on('data', (c) => { body += c; });
      res.on('end', () => {
        try { resolve({ status: res.statusCode, json: JSON.parse(body) }); }
        catch (err) { reject(err); }
      });
    });
    req.on('error', reject);
    req.end();
  });

  try {
    const alice1 = await openWs('AliceAcct');
    const alice2 = await openWs('AliceAcct');
    const bob = await openWs('BobAcct');
    const mod = await openWs('ModUser');
    const guest = await openWs('');
    const banned = await openWs('BannedAcct');

    // 1. Tag without nickname -> tag.why = 'nick'
    const noNickReplyP = alice1.nextFor((m) => m.t === 'name' && m.r === 1);
    alice1.ws.send(JSON.stringify({ t: 'name', r: 1, nick: '', tag: 'ANT', save: false }));
    const noNickReply = await noNickReplyP;
    assert.equal(noNickReply.ok, false);
    assert.equal(noNickReply.nick.why, 'empty');
    assert.equal(noNickReply.tag.why, 'nick');

    // 2. Save nickname + case-preserving clan tag -> broadcasts `you` to BOTH Alice tabs + presence
    const tab2YouP = alice2.nextFor((m) => m.t === 'you' && m.you && m.you.nick === 'Kestrel');
    const bobWhoP = bob.nextFor((m) => m.t === 'who' && Array.isArray(m.rows) && m.rows.some((r) => r.name === 'Kestrel' && r.tag === 'Ant'));
    const save1P = alice1.nextFor((m) => m.t === 'name' && m.r === 2);
    alice1.ws.send(JSON.stringify({ t: 'name', r: 2, nick: '  Kestrel  ', tag: 'Ant', save: true }));
    const save1 = await save1P;
    assert.equal(save1.ok, true);
    assert.equal(save1.saved, true);
    assert.equal(save1.shown, '[Ant] Kestrel');

    const tab2You = await tab2YouP;
    assert.equal(tab2You.you.name, 'Kestrel');
    assert.equal(tab2You.you.nick, 'Kestrel');
    assert.equal(tab2You.you.tag, 'Ant');
    assert.equal(tab2You.you.nickat, 1700000000);
    assert.equal(tab2You.you.nickfree, 1700000000 + 86400);
    await bobWhoP;

    // 3. 24h cooldown blocks nick change (`soon` + `until`), while tag change & clear work immediately!
    const soonP = alice1.nextFor((m) => m.t === 'name' && m.r === 3);
    alice1.ws.send(JSON.stringify({ t: 'name', r: 3, nick: 'Falcon', tag: 'Ant', save: false }));
    const soonRes = await soonP;
    assert.equal(soonRes.ok, false);
    assert.equal(soonRes.nick.why, 'soon');
    assert.equal(soonRes.nick.until, 1700000000 + 86400);

    const tagChangeP = alice1.nextFor((m) => m.t === 'name' && m.r === 4);
    alice1.ws.send(JSON.stringify({ t: 'name', r: 4, nick: 'Kestrel', tag: 'Bee', save: true }));
    const tagChange = await tagChangeP;
    assert.equal(tagChange.ok, true);
    assert.equal(tagChange.saved, true);
    assert.equal(tagChange.shown, '[Bee] Kestrel');

    // 4. Chat line & /hub/desktop/me carry `[Bee] Kestrel` and fresh signed Protocol 29 play.pass
    const lineP = bob.nextFor((m) => m.t === 'line' && m.who === 'Kestrel');
    alice1.ws.send(JSON.stringify({ t: 'say', text: 'Hello tagged world!' }));
    const chatLine = await lineP;
    assert.equal(chatLine.tag, 'Bee');

    const desktopMe = await httpGetJson('/hub/desktop/me', { Authorization: `Bearer ${alice1.token}` });
    assert.equal(desktopMe.status, 200);
    assert.equal(desktopMe.json.you.nick, 'Kestrel');
    assert.equal(desktopMe.json.you.tag, 'Bee');
    assert.equal(desktopMe.json.play.name, '[Bee] Kestrel');
    assert.equal(
      desktopMe.json.play.pass,
      devStack.makeNamePass('[Bee] Kestrel', gateSecret, Math.floor(fakeNowMs / 1000))
    );

    // 5. Uniqueness & lookalikes (taken vs lookalike) + rule checks (staff, bot, reserved, rude, script, alphabets)
    const takenP = bob.nextFor((m) => m.t === 'name' && m.r === 10);
    bob.ws.send(JSON.stringify({ t: 'name', r: 10, nick: 'kestrel', tag: '', save: false }));
    assert.equal((await takenP).nick.why, 'taken');

    const lookP = bob.nextFor((m) => m.t === 'name' && m.r === 11);
    bob.ws.send(JSON.stringify({ t: 'name', r: 11, nick: 'K3strel', tag: '', save: false }));
    assert.equal((await lookP).nick.why, 'lookalike');

    const staffTagP = bob.nextFor((m) => m.t === 'name' && m.r === 12);
    bob.ws.send(JSON.stringify({ t: 'name', r: 12, nick: 'Sparrow', tag: 'M0D', save: false }));
    assert.equal((await staffTagP).tag.why, 'staff');

    const botTagP = bob.nextFor((m) => m.t === 'name' && m.r === 13);
    bob.ws.send(JSON.stringify({ t: 'name', r: 13, nick: 'Sparrow', tag: 'B0T', save: false }));
    assert.equal((await botTagP).tag.why, 'bot');

    const scriptP = bob.nextFor((m) => m.t === 'name' && m.r === 14);
    bob.ws.send(JSON.stringify({ t: 'name', r: 14, nick: '\u03b1\u03b2\u03b3', tag: '', save: false }));
    assert.equal((await scriptP).nick.why, 'script');

    const alphaP = bob.nextFor((m) => m.t === 'name' && m.r === 15);
    bob.ws.send(JSON.stringify({ t: 'name', r: 15, nick: 'A\u0430bc', tag: '', save: false }));
    assert.equal((await alphaP).nick.why, 'alphabets');

    // 6. Guest checks against active nicknames & refuses guest+save as protocol mistake
    const guestTakenP = guest.nextFor((m) => m.t === 'name' && m.r === 20);
    guest.ws.send(JSON.stringify({ t: 'name', r: 20, guest: true, nick: 'Kestrel' }));
    assert.equal((await guestTakenP).nick.why, 'lookalike');

    const guestOkP = guest.nextFor((m) => m.t === 'name' && m.r === 21);
    guest.ws.send(JSON.stringify({ t: 'name', r: 21, guest: true, nick: 'Wren' }));
    const guestOk = await guestOkP;
    assert.equal(guestOk.ok, true);
    assert.equal(guestOk.shown, 'Wren (Guest)');

    const guestBadSaveP = guest.nextFor((m) => m.t === 'err' && m.code === 'bad');
    guest.ws.send(JSON.stringify({ t: 'name', r: 22, guest: true, nick: 'Wren', save: true }));
    await guestBadSaveP;

    // 7. Banned user cannot save (`why: 'banned'`) and gets `play: { name: null }` with no pass
    const bannedSaveP = banned.nextFor((m) => m.t === 'name' && m.r === 30);
    banned.ws.send(JSON.stringify({ t: 'name', r: 30, nick: 'Shadow', tag: '', save: true }));
    const bannedSave = await bannedSaveP;
    assert.equal(bannedSave.ok, false);
    assert.equal(bannedSave.why, 'banned');
    assert.equal(bannedSave.saved, false);

    const bannedMe = await httpGetJson('/hub/desktop/me', { Authorization: `Bearer ${banned.token}` });
    assert.equal(bannedMe.status, 200);
    assert.deepEqual(bannedMe.json.play, { name: null });

    // 8. Mod /rename clears Alice's nick & tag, broadcasts `you`, and removes cooldown
    const aliceResetYouP = alice1.nextFor((m) => m.t === 'you' && m.you && m.you.name === 'AliceAcct' && !m.you.nick);
    const modOkP = mod.nextFor((m) => m.t === 'ok' && m.c === 'rename');
    mod.ws.send(JSON.stringify({ t: 'say', text: '/rename Kestrel' }));
    await modOkP;
    const aliceResetYou = await aliceResetYouP;
    assert.equal(aliceResetYou.you.tag, undefined);
    assert.equal(aliceResetYou.you.nickfree, undefined);

    // Alice can immediately pick a new nick after /rename!
    const immediateNewP = alice1.nextFor((m) => m.t === 'name' && m.r === 40);
    alice1.ws.send(JSON.stringify({ t: 'name', r: 40, nick: 'Osprey', tag: 'SKY', save: true }));
    const immediateNew = await immediateNewP;
    assert.equal(immediateNew.ok, true);
    assert.equal(immediateNew.saved, true);
    assert.equal(immediateNew.shown, '[SKY] Osprey');

    // 9. Persisted dev-profiles.json contains nick, tag, nickat
    const persisted = JSON.parse(fs.readFileSync(profilesPath, 'utf8'));
    assert.equal(persisted.AliceAcct.nick, 'Osprey');
    assert.equal(persisted.AliceAcct.tag, 'SKY');
    assert.equal(persisted.AliceAcct.nickat, 1700000000);

    for (const c of [alice1, alice2, bob, mod, guest, banned]) c.ws.close();
  } finally {
    srv.close();
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});

test('Track 15 wiring: index.html, app.js, platform_bridge.js, main.js, and preload.js wire Name Sheet & Protocol 29 sync', () => {
  const indexHtml = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'index.html'), 'utf8');
  const appJs = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'app.js'), 'utf8');
  const bridgeJs = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'platform_bridge.js'), 'utf8');

  assert.ok(indexHtml.includes('<script src="name_sheet.js"></script>'), 'index.html must load name_sheet.js');
  assert.ok(indexHtml.includes('id="nameSheetOverlay"'), 'index.html must include #nameSheetOverlay');
  assert.ok(indexHtml.includes('id="btnOpenSettings"'), 'index.html must include dedicated #btnOpenSettings button');
  assert.ok(indexHtml.includes('class="profile-edit-ico"'), 'index.html #profilePill must include hover pencil icon');
  assert.ok(appJs.includes('AntsNameSheet.createNameSheetController'), 'app.js must create NameSheet controller');
  assert.ok(appJs.includes("msg.t === 'name'"), 'app.js must route WS name frames to nameSheetCtrl');
  assert.ok(appJs.includes('PLAY_PASS_REFRESH_MS = 90000'), 'app.js must refresh Protocol 29 play.pass every 90s while lobby open');
  assert.ok(appJs.includes('state.lobbyClient.rename('), 'app.js must call lobbyClient.rename on name/tag update');
  assert.ok(appJs.includes('state.lobbyClient.setPass('), 'app.js must update lobbyClient pass on refresh');
  assert.ok(bridgeJs.includes('async fetchHubPlayIdentity()'), 'platform_bridge.js must implement fetchHubPlayIdentity on web & Electron');
});

test('Track 16 guest identity helpers: crypto-random ants.guest persistence, Guest XXXXXX vs Wren (Guest), and guest sheet preview without Player', () => {
  // 1. Rejection sampling + persistence to ants.guest via crypto.getRandomValues (never Math.random)
  const mem1 = new Map();
  const store1 = {
    getItem: (k) => (mem1.has(k) ? mem1.get(k) : null),
    setItem: (k, v) => { mem1.set(k, String(v)); },
  };
  let cryptoCalls = 0;
  const seqVals = [0xffffffff, 382913]; // first value >= rejection limit, second produces 100000 + 382913 = 482913
  const fakeCrypto = {
    getRandomValues(arr) {
      arr[0] = seqVals[Math.min(cryptoCalls, seqVals.length - 1)];
      cryptoCalls++;
      return arr;
    },
  };

  const digits1 = NameSheet.getOrCreateGuestDigits(store1, fakeCrypto);
  assert.equal(digits1, '482913');
  assert.equal(cryptoCalls, 2, 'rejection sampling must skip biased top bucket and re-draw');
  assert.equal(mem1.get('ants.guest'), '482913', 'digits must persist under localStorage key ants.guest');

  // Subsequent reads reuse persisted digits without re-rolling
  const digits1Again = NameSheet.getOrCreateGuestDigits(store1, fakeCrypto);
  assert.equal(digits1Again, '482913');
  assert.equal(cryptoCalls, 2, 'persisted ants.guest must not re-roll');

  // Corrupt/out-of-range stored values are replaced with valid 6 digits (100000..999999)
  for (const bad of ['', 'Player', '012345', '99999', '1000000', 'abcdef']) {
    const m = new Map([['ants.guest', bad]]);
    const s = { getItem: (k) => m.get(k) ?? null, setItem: (k, v) => m.set(k, String(v)) };
    const d = NameSheet.getOrCreateGuestDigits(s, { getRandomValues: (a) => { a[0] = 234567; return a; } });
    assert.match(d, /^[1-9][0-9]{5}$/, `bad stored value "${bad}" must regenerate valid 6 digits`);
    assert.equal(m.get('ants.guest'), d);
  }

  // Deterministic fallback when Web Crypto is unavailable, plus throwing localStorage survival
  const brokenStorage = {
    getItem() { throw new Error('SecurityError'); },
    setItem() { throw new Error('QuotaExceededError'); },
  };
  const fallbackA = NameSheet.getOrCreateGuestDigits(brokenStorage, null);
  const fallbackB = NameSheet.getOrCreateGuestDigits(brokenStorage, null);
  assert.match(fallbackA, /^[1-9][0-9]{5}$/);
  assert.equal(fallbackA, fallbackB, 'throwing storage must keep consistent per-session guest digits');

  // 2. formatDefaultGuestName & resolveGuestDisplayName: NEVER "Player", NEVER double "(Guest)"
  assert.equal(NameSheet.formatDefaultGuestName('482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('', '482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('Player', '482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('  player  ', '482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('Guest 999111', '482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('Guest 999111 (Guest)', '482913'), 'Guest 482913');
  assert.equal(NameSheet.resolveGuestDisplayName('Wren', '482913'), 'Wren (Guest)');
  assert.equal(NameSheet.resolveGuestDisplayName('Wren (Guest)', '482913'), 'Wren (Guest)');

  // Avatar initial and dimmer (Guest) formatting parity
  assert.equal(NameSheet.getAvatarInitial('Guest 482913'), 'G');
  assert.equal(NameSheet.getAvatarInitial('Wren (Guest)'), 'W');
  const { doc } = createSheetDom();
  const defaultSpan = doc.createElement('span');
  NameSheet.appendFormattedName(doc, defaultSpan, 'Guest 482913', '');
  assert.equal(collectText(defaultSpan), 'Guest 482913');
  assert.equal(defaultSpan.childNodes.some((n) => n.className === 'nm-guest'), false, 'Guest 482913 must NOT append dimmer (Guest) span');

  const customSpan = doc.createElement('span');
  NameSheet.appendFormattedName(doc, customSpan, 'Wren (Guest)', '');
  assert.equal(collectText(customSpan), 'Wren (Guest)');
  assert.equal(customSpan.childNodes[1].className, 'nm-guest');
  assert.equal(customSpan.childNodes[1].textContent, ' (Guest)');

  // 3. Name Sheet guest mode with no custom nickname: previews "Guest 482913" (never "Player", no double "(Guest)")
  const dom = createSheetDom();
  let guestOpenedCount = 0;
  const ctrl = NameSheet.createNameSheetController({
    document: dom.doc,
    window: dom.win,
    debounceMs: 10,
    getUser: () => ({ signedIn: false }),
    getGuestName: () => 'Player',
    getDefaultGuestName: () => 'Guest 482913',
    onGuestSheetOpened: () => { guestOpenedCount++; },
    isWsOpen: () => false,
    sendWsFrame: () => false,
  });
  ctrl.wireEvents();
  ctrl.open();
  assert.equal(guestOpenedCount, 1, 'opening guest sheet must notify onGuestSheetOpened');
  assert.equal(dom.$('nameSheetNickInput').value, '', 'placeholder "Player" must NOT prefill guest input');
  assert.equal(dom.$('nameSheetPreviewNick').textContent, 'Guest 482913');
  assert.equal(dom.$('nameSheetPreviewGuest').classList.contains('hidden'), true, 'Guest 482913 preview must hide separate (Guest) suffix');
  assert.equal(dom.$('nameSheetPreviewAvatar').childNodes[0].textContent, 'G');
  assert.equal(dom.$('nameSheetPreviewAvatar').classList.contains('is-guest'), true);

  // Typing custom nickname "Wren" updates live preview to "Wren" + dimmer "(Guest)" + avatar "W"
  dom.$('nameSheetNickInput').value = 'Wren';
  dom.$('nameSheetNickInput').dispatch('input');
  assert.equal(dom.$('nameSheetPreviewNick').textContent, 'Wren');
  assert.equal(dom.$('nameSheetPreviewGuest').textContent, '(Guest)');
  assert.equal(dom.$('nameSheetPreviewGuest').classList.contains('hidden'), false);
  assert.equal(dom.$('nameSheetPreviewAvatar').childNodes[0].textContent, 'W');
});

test('name_sheet preview avatar: preserves <img> across keystrokes and suppresses failed-URL retries until URL changes', () => {
  const dom = createSheetDom();
  let imgCreated = 0;
  const origCreateElement = dom.doc.createElement;
  dom.doc.createElement = (tag) => {
    if (String(tag).toLowerCase() === 'img') imgCreated += 1;
    return origCreateElement(tag);
  };

  const url1 = 'https://play.playants.org/hub/pic/0123456789abcdef0123456789abcdef.png';
  const url2 = 'https://play.playants.org/hub/pic/fedcba9876543210fedcba9876543210.png';
  let user = {
    signedIn: true,
    name: 'dAwGy',
    nick: 'dAwGy',
    tag: 'bLiNd',
    role: 'admin',
    avatarUrl: url1,
    nickat: 0,
    nickfree: 0,
  };

  const ctrl = NameSheet.createNameSheetController({
    document: dom.doc,
    window: dom.win,
    debounceMs: 50,
    getUser: () => user,
    getGuestName: () => '',
    isWsOpen: () => true,
    sendWsFrame: () => true,
  });
  ctrl.wireEvents();
  ctrl.open();

  const av = dom.$('nameSheetPreviewAvatar');
  assert.equal(imgCreated, 1, 'opening signed-in sheet with avatarUrl creates 1 <img>');
  const firstImg = av.firstChild;
  assert.equal(firstImg.tagName, 'IMG');
  assert.equal(firstImg.src, url1);

  // Typing nickname and clan tag characters must NOT wipe or recreate <img>
  for (const [nick, tag] of [['K', 'A'], ['Ke', 'An'], ['Kes', 'Ant'], ['Kestrel', 'Ant']]) {
    dom.$('nameSheetNickInput').value = nick;
    dom.$('nameSheetNickInput').dispatch('input');
    dom.$('nameSheetTagInput').value = tag;
    dom.$('nameSheetTagInput').dispatch('input');
  }
  assert.equal(imgCreated, 1, 'keystrokes must not recreate preview avatar <img> when URL is unchanged');
  assert.equal(av.firstChild, firstImg, 'exact same <img> instance must stay mounted across keystrokes');
  assert.equal(firstImg.alt, 'Kestrel', 'alt text updates to current preview nickname');

  // If avatar fails to load, falls back to current initial and never retries that URL on keystrokes
  firstImg.onerror();
  assert.equal(av.childNodes[0].textContent, 'K');
  dom.$('nameSheetNickInput').value = 'Wren';
  dom.$('nameSheetNickInput').dispatch('input');
  assert.equal(imgCreated, 1, 'typing after onerror must not retry failed preview avatar URL');
  assert.equal(av.childNodes[0].textContent, 'W', 'fallback initial updates to W while typing');

  // When hub delivers a brand-new avatarUrl, preview mounts the new <img>
  user = { ...user, avatarUrl: url2 };
  ctrl.onYouUpdated();
  assert.equal(imgCreated, 2, 'new avatarUrl must mount a fresh <img>');
  assert.equal(av.firstChild.tagName, 'IMG');
  assert.equal(av.firstChild.src, url2);
});
