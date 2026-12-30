'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { WebSocket } = require('ws');

const CLIENT_DIR = path.resolve(__dirname, '..');
const chatImages = require('../renderer/chat_images');
const devStack = require('../scripts/dev_stack');

function readClient(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

// Minimal valid binary fixtures for pure-Node parser & upload integration tests
function makePng(width, height) {
  const buf = Buffer.alloc(33);
  Buffer.from([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]).copy(buf, 0);
  buf.writeUInt32BE(13, 8);
  buf.write('IHDR', 12, 'ascii');
  buf.writeUInt32BE(width, 16);
  buf.writeUInt32BE(height, 20);
  buf[24] = 8; // bit depth
  buf[25] = 6; // RGBA
  return buf;
}

function makeJpeg(width, height) {
  // SOI + SOF0 segment + EOI
  const buf = Buffer.alloc(2 + 2 + 11 + 2);
  buf[0] = 0xff; buf[1] = 0xd8; // SOI
  buf[2] = 0xff; buf[3] = 0xc0; // SOF0
  buf.writeUInt16BE(11, 4);
  buf[6] = 8; // precision
  buf.writeUInt16BE(height, 7);
  buf.writeUInt16BE(width, 9);
  buf[11] = 3; // components
  buf[15] = 0xff; buf[16] = 0xd9; // EOI
  return buf;
}

function makeGif(width, height, frameCount) {
  const parts = [];
  const hdr = Buffer.alloc(13);
  hdr.write('GIF89a', 0, 'ascii');
  hdr.writeUInt16LE(width, 6);
  hdr.writeUInt16LE(height, 8);
  hdr[10] = 0x00; // no GCT
  parts.push(hdr);
  for (let i = 0; i < frameCount; i++) {
    const desc = Buffer.alloc(12);
    desc[0] = 0x2c; // image descriptor
    desc.writeUInt16LE(width, 5);
    desc.writeUInt16LE(height, 7);
    desc[9] = 0x00; // no LCT
    desc[10] = 0x02; // LZW min code size
    desc[11] = 0x00; // empty sub-block terminator
    parts.push(desc);
  }
  parts.push(Buffer.from([0x3b])); // trailer
  return Buffer.concat(parts);
}

function makeWebpVp8x(width, height, animated) {
  const buf = Buffer.alloc(30);
  buf.write('RIFF', 0, 'ascii');
  buf.writeUInt32LE(22, 4);
  buf.write('WEBP', 8, 'ascii');
  buf.write('VP8X', 12, 'ascii');
  buf.writeUInt32LE(10, 16);
  buf[20] = animated ? 0x02 : 0x00;
  const w1 = width - 1;
  const h1 = height - 1;
  buf[24] = w1 & 0xff; buf[25] = (w1 >> 8) & 0xff; buf[26] = (w1 >> 16) & 0xff;
  buf[27] = h1 & 0xff; buf[28] = (h1 >> 8) & 0xff; buf[29] = (h1 >> 16) & 0xff;
  return buf;
}

test('Part A: Active-Room Banner & live IN LOBBY #N nav pill state model and UI wiring', () => {
  const html = readClient('renderer/index.html');
  const css = readClient('renderer/styles.css') + '\n' + fs.readFileSync(path.join(CLIENT_DIR, '..', 'web', 'front', 'topnav.css'), 'utf8');
  const appJs = readClient('renderer/app.js');

  // 1. Markup & IDs
  for (const id of [
    'id="btnPlayIcon"',
    'id="btnPlayLabel"',
    'id="activeRoomBar"',
    'id="activeRoomSlotPill"',
    'id="activeRoomHostBadge"',
    'id="activeRoomTitle"',
    'id="activeRoomMap"',
    'id="activeRoomPlayers"',
    'id="btnActiveRoomReturn"',
    'id="btnActiveRoomLeave"',
  ]) {
    assert.ok(html.includes(id), `index.html must include ${id}`);
  }

  // 2. CSS styling (live pill, dark-glass emerald banner, light themes, responsive wrap, your-room card)
  for (const snippet of [
    '.play-cta.is-in-lobby',
    '.play-cta-live-dot',
    '.active-room-bar',
    '.active-room-dot',
    '.badge.your-room',
    '.lobby-card.your-room-card',
  ]) {
    assert.ok(css.includes(snippet), `styles.css must define ${snippet}`);
  }

  // 3. app.js wiring (YOUR ROOM badge, RETURN button, unified embedded Map Maker keeping top bar & lobby alive)
  assert.ok(appJs.includes("'YOUR ROOM'"), 'renderOpenGames highlights own room with YOUR ROOM badge');
  assert.ok(appJs.includes("'RETURN'"), 'renderOpenGames replaces Join with RETURN button on own room');
  assert.ok(appJs.includes('/mapmaker?embed=1&theme=${themeParam}'), 'Map Maker embeds with ?embed=1&theme= keeping top bar and open lobby alive');
  assert.ok(!appJs.includes("window.location.href = '/mapmaker'"), 'Web Map Maker must not navigate away from the unified shell');
  assert.ok(appJs.includes('function syncActiveRoomBar('), 'app.js defines syncActiveRoomBar');

  // 4. Directly evaluate computeActiveRoomBannerModel across online/offline, host/guest, slot/custom, running states
  const fnMatch = /function computeActiveRoomBannerModel\([\s\S]*?\n  \}/.exec(appJs);
  assert.ok(fnMatch, 'extract computeActiveRoomBannerModel from app.js');
  const parseRoomSlotSafe = (code) => {
    const m = /^(?:room|bot)-([1-9][0-9]*)$/.exec(String(code || '').toLowerCase()) ||
      /^p([1-9][0-9]*)-[a-z0-9_-]+$/.exec(String(code || '').toLowerCase());
    return m ? Number(m[1]) : 0;
  };
  const computeModel = new Function('parseRoomSlotSafe', `${fnMatch[0]}; return computeActiveRoomBannerModel;`)(parseRoomSlotSafe);
  const fmt = (m) => String(m || 'Treasure').replace(/\.lvl$/i, '');

  const noRoom = computeModel({ roomCode: '' }, 'hub', false, fmt);
  assert.equal(noRoom.hasActiveRoom, false);
  assert.equal(noRoom.showBanner, false);
  assert.equal(noRoom.navLabel, 'PLAY');

  const hostBrowsing = computeModel(
    {
      roomCode: 'room-4',
      slotNumber: 4,
      connected: true,
      isLeader: true,
      roomTitle: 'Friendly 2v2 <script>',
      selectedMapName: 'ISLANDS.LVL',
      seats: [{ role: 'you' }, { role: 'human' }, { role: 'bot-hard' }, { role: 'open' }],
    },
    'hub',
    false,
    fmt
  );
  assert.equal(hostBrowsing.hasActiveRoom, true);
  assert.equal(hostBrowsing.showBanner, true);
  assert.equal(hostBrowsing.navPillActive, true);
  assert.equal(hostBrowsing.navLabel, 'IN LOBBY #4');
  assert.equal(hostBrowsing.slotBadgeText, 'Lobby #4');
  assert.equal(hostBrowsing.isLeader, true);
  assert.equal(hostBrowsing.customTitle, 'Friendly 2v2 <script>');
  assert.equal(hostBrowsing.mapText, 'Map: ISLANDS');
  assert.equal(hostBrowsing.playersText, '3/4 Players');
  assert.equal(hostBrowsing.leaveButtonLabel, 'Close Room');

  const offlineRoom = computeModel(
    {
      roomCode: 'p7-abc123def456',
      slotNumber: null,
      connected: false,
      isLeader: true,
      visibility: 'invite',
      selectedMapName: 'TREASURE.LVL',
      seats: [{ role: 'you' }, { role: 'open' }, { role: 'open' }, { role: 'open' }],
    },
    'history',
    false,
    fmt
  );
  assert.equal(offlineRoom.showBanner, true);
  assert.equal(offlineRoom.navLabel, 'IN LOBBY #7');
  assert.equal(offlineRoom.playersText, '1/4 Players');
  assert.equal(offlineRoom.leaveButtonLabel, 'Close Room');

  const customNoSlot = computeModel(
    {
      roomCode: 'secretroom',
      slotNumber: null,
      connected: true,
      isLeader: false,
      visibility: 'invite',
      selectedMapName: 'TINY.LVL',
      seats: [{ role: 'human' }, { role: 'you' }, { role: 'open' }, { role: 'empty' }],
    },
    'history',
    false,
    fmt
  );
  assert.equal(customNoSlot.showBanner, true);
  assert.equal(customNoSlot.navLabel, 'IN LOBBY');
  assert.equal(customNoSlot.slotBadgeText, 'Private Room');
  assert.equal(customNoSlot.isLeader, false);
  assert.equal(customNoSlot.playersText, '2/4 Players');
  assert.equal(customNoSlot.leaveButtonLabel, 'Leave Room');

  const onLobbyView = computeModel({ roomCode: 'room-4', slotNumber: 4, seats: [{ role: 'you' }] }, 'lobby', false, fmt);
  assert.equal(onLobbyView.hasActiveRoom, true);
  assert.equal(onLobbyView.showBanner, false);
  assert.equal(onLobbyView.navPillActive, false);

  const duringGame = computeModel({ roomCode: 'room-4', slotNumber: 4, seats: [{ role: 'you' }] }, 'hub', true, fmt);
  assert.equal(duringGame.hasActiveRoom, false);
  assert.equal(duringGame.showBanner, false);
  assert.equal(duringGame.navLabel, 'PLAY');
});

test('chat_images.js validates metadata, pins URLs strictly, checks magic bytes, and covers all upload/permission errors', () => {
  const validHex = '0123456789abcdef0123456789abcdef';
  const urls = chatImages.buildChatImageUrls(
    { n: validHex, x: 'png', w: 1280, h: 720, tw: 360, th: 203 },
    'https://play.playants.org/'
  );
  assert.ok(urls);
  assert.equal(urls.thumbPath, `/hub/img/${validHex}.t.jpg`);
  assert.equal(urls.fullPath, `/hub/img/${validHex}.png`);
  assert.equal(urls.thumbUrl, `https://play.playants.org/hub/img/${validHex}.t.jpg`);
  assert.equal(urls.fullUrl, `https://play.playants.org/hub/img/${validHex}.png`);
  assert.equal(urls.meta.a, false);

  const gifUrls = chatImages.buildChatImageUrls(
    { n: validHex, x: 'gif', w: 400, h: 300, tw: 360, th: 270, a: 1 },
    ''
  );
  assert.ok(gifUrls && gifUrls.meta.a === true);
  assert.equal(gifUrls.fullUrl, `/hub/img/${validHex}.gif`);

  // Reject every malformed metadata or unsafe origin
  const badMetaCases = [
    null,
    { n: '0123456789ABCDEF0123456789abcdef', x: 'png', w: 100, h: 100, tw: 100, th: 100 }, // uppercase hex
    { n: '../etc/passwd', x: 'png', w: 100, h: 100, tw: 100, th: 100 },
    { n: validHex, x: 'svg', w: 100, h: 100, tw: 100, th: 100 },
    { n: validHex, x: 'webp', w: 100, h: 100, tw: 100, th: 100 },
    { n: validHex, x: 'png', w: 0, h: 100, tw: 100, th: 100 },
    { n: validHex, x: 'png', w: 8193, h: 100, tw: 100, th: 100 },
    { n: validHex, x: 'png', w: 100, h: 100, tw: 401, th: 100 },
    { n: validHex, x: 'png', w: 100.5, h: 100, tw: 100, th: 100 },
  ];
  for (const bad of badMetaCases) {
    assert.equal(chatImages.buildChatImageUrls(bad, 'https://play.playants.org'), null);
  }
  for (const badOrigin of ['javascript:alert(1)', 'data:text/html,x', 'file:///etc/passwd', 'https://u:p@play.playants.org']) {
    assert.equal(
      chatImages.buildChatImageUrls({ n: validHex, x: 'jpg', w: 10, h: 10, tw: 10, th: 10 }, badOrigin),
      null,
      `must reject unsafe origin ${badOrigin}`
    );
  }

  // Magic-byte verification
  assert.equal(chatImages.hasValidImageMagicBytes(makePng(32, 32)), true);
  assert.equal(chatImages.hasValidImageMagicBytes(makeJpeg(32, 32)), true);
  assert.equal(chatImages.hasValidImageMagicBytes(makeGif(32, 32, 1)), true);
  assert.equal(chatImages.hasValidImageMagicBytes(makeWebpVp8x(32, 32, false)), true);
  assert.equal(chatImages.hasValidImageMagicBytes(Buffer.from('<svg xmlns="http://www.w3.org/2000/svg"></svg>')), false);
  assert.equal(chatImages.hasValidImageMagicBytes(Buffer.from('<html><script>alert(1)</script></html>')), false);
  assert.equal(chatImages.hasValidImageMagicBytes(Buffer.from('PK\x03\x04notanimage123')), false);
  assert.equal(chatImages.hasValidImageMagicBytes(Buffer.alloc(5)), false);

  // All 12+ upload error codes + permission refusal notes
  for (const code of ['big', 'type', 'pixels', 'bad', 'frames', 'rate', 'busy', 'off', 'full', 'down', 'images', 'login']) {
    const msg = chatImages.describeUploadError(400, code);
    assert.ok(typeof msg === 'string' && msg.length > 10 && msg !== chatImages.UPLOAD_ERROR_TEXT.wrong, `error copy for ${code}`);
  }
  assert.equal(chatImages.describeUploadError(401, 'login'), 'Sign in to post images.');
  assert.ok(chatImages.describeImgPermissionRefusal('off').includes('turned off'));
  assert.ok(chatImages.describeImgPermissionRefusal('role').includes('Discord role'));
  assert.ok(chatImages.describeImgPermissionRefusal('wait').includes('Could not check'));

  // Delete privileges (staff beats author so staff always uses audited /del)
  const imgLine = { id: 42, k: 'aabbccddeeff', img: { n: validHex, x: 'png', w: 100, h: 100, tw: 100, th: 100 } };
  assert.equal(chatImages.describeDeletePrivilege(imgLine, { authenticated: true, role: 'none', k: 'aabbccddeeff' }), 'author');
  assert.equal(chatImages.describeDeletePrivilege(imgLine, { authenticated: true, role: 'none', k: '112233445566' }), '');
  assert.equal(chatImages.describeDeletePrivilege(imgLine, { authenticated: true, role: 'mod', k: 'aabbccddeeff' }), 'staff');
  assert.equal(chatImages.describeDeletePrivilege(imgLine, { authenticated: true, role: 'admin', k: '112233445566' }), 'staff');
  assert.equal(chatImages.describeDeletePrivilege(imgLine, { authenticated: false, role: 'admin', k: 'aabbccddeeff' }), '');

  // Animate preference storage round-trip & fault tolerance
  const mem = new Map();
  const storage = { getItem: (k) => (mem.has(k) ? mem.get(k) : null), setItem: (k, v) => mem.set(k, String(v)) };
  assert.equal(chatImages.readAnimatePref(storage), true);
  chatImages.writeAnimatePref(false, storage);
  assert.equal(mem.get('ants.chat.animate'), '0');
  assert.equal(chatImages.readAnimatePref(storage), false);
  chatImages.writeAnimatePref(true, storage);
  assert.equal(chatImages.readAnimatePref(storage), true);
  const brokenStorage = { getItem() { throw new Error('blocked'); }, setItem() { throw new Error('blocked'); } };
  assert.equal(chatImages.readAnimatePref(brokenStorage), true);
  assert.doesNotThrow(() => chatImages.writeAnimatePref(false, brokenStorage));

  // Zero XSS sinks, zero forbidden terms, zero legacy orange in chat_images.*
  const imgJs = readClient('renderer/chat_images.js');
  const imgCss = readClient('renderer/chat_images.css');
  const forbiddenRe = new RegExp(['m', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't'].join(''), 'i');
  assert.ok(!/\b(?:innerHTML|outerHTML|insertAdjacentHTML|document\.write)\b/.test(imgJs), 'chat_images.js must have zero XSS sinks');
  assert.ok(!forbiddenRe.test(imgJs) && !forbiddenRe.test(imgCss), 'chat_images assets must contain zero forbidden brand terms');
  assert.ok(!/#db4b13/i.test(imgCss), 'chat_images.css must contain zero legacy #db4b13 orange');
});

test('dev_stack.js parseImageBuffer parses PNG, JPEG, still/animated GIF, WebP and rejects bombs/non-images', () => {
  const png = devStack.parseImageBuffer(makePng(800, 400));
  assert.equal(png.ok, true);
  assert.equal(png.ext, 'png');
  assert.equal(png.w, 800);
  assert.equal(png.h, 400);
  assert.equal(png.tw, 360);
  assert.equal(png.th, 180);
  assert.equal(png.anim, false);

  const jpg = devStack.parseImageBuffer(makeJpeg(300, 200));
  assert.equal(jpg.ok, true);
  assert.equal(jpg.ext, 'jpg');
  assert.equal(jpg.w, 300);
  assert.equal(jpg.h, 200);
  assert.equal(jpg.tw, 300);
  assert.equal(jpg.th, 200);

  const stillGif = devStack.parseImageBuffer(makeGif(200, 150, 1));
  assert.equal(stillGif.ok, true);
  assert.equal(stillGif.ext, 'gif');
  assert.equal(stillGif.anim, false);

  const animGif = devStack.parseImageBuffer(makeGif(200, 150, 3));
  assert.equal(animGif.ok, true);
  assert.equal(animGif.ext, 'gif');
  assert.equal(animGif.anim, true);

  const animWebp = devStack.parseImageBuffer(makeWebpVp8x(500, 300, true));
  assert.equal(animWebp.ok, true);
  assert.equal(animWebp.ext, 'png');
  assert.equal(animWebp.anim, false);
  assert.equal(animWebp.still, true);

  const bomb = devStack.parseImageBuffer(makePng(6000, 5000));
  assert.equal(bomb.ok, false);
  assert.equal(bomb.status, 422);
  assert.equal(bomb.error, 'pixels');

  const svg = devStack.parseImageBuffer(Buffer.from('<svg xmlns="http://www.w3.org/2000/svg"></svg>'));
  assert.equal(svg.ok, false);
  assert.equal(svg.status, 415);
  assert.equal(svg.error, 'type');
});

test('Live dev_stack.js full chat-image flow: upload -> say.img -> GET /hub/img -> delimg -> 404, /del, /noimages, /images, hierarchy & #id/row:N targeting', async () => {
  let fakeNow = 1_800_000_000_000;
  const hub = devStack.createDevHub({
    now: () => fakeNow,
    roles: {
      AdminOne: 'admin',
      AdminTwo: 'admin',
      ModOne: 'mod',
      Poster: 'none',
      Viewer: 'none',
    },
    rateLimits: { chatBurst: 30, chatRefillMs: 100, dupWindowMs: 0, frameBurst: 60, violations: 50 },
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
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  const connectWebWs = (cookie) =>
    new Promise((resolve, reject) => {
      const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, {
        headers: { Origin: base, Cookie: cookie },
      });
      const msgs = [];
      ws.on('message', (d) => {
        try { msgs.push(JSON.parse(String(d))); } catch (_err) {}
      });
      ws.once('open', () => resolve({ ws, msgs }));
      ws.once('error', reject);
    });

  const upload = (cookie, bytes, extraHeaders) =>
    fetch(`${base}/hub/img/up`, {
      method: 'POST',
      headers: {
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        'Content-Type': 'application/octet-stream',
        'X-Ants-Image': '1',
        ...(cookie ? { Cookie: cookie } : {}),
        ...(extraHeaders || {}),
      },
      body: bytes,
    });

  try {
    const posterCookie = hub.issueSignedCookie('Poster');
    const viewerCookie = hub.issueSignedCookie('Viewer');
    const modCookie = hub.issueSignedCookie('ModOne');
    const adminCookie = hub.issueSignedCookie('AdminOne');
    const adminTwoCookie = hub.issueSignedCookie('AdminTwo');

    const poster = await connectWebWs(posterCookie);
    const viewer = await connectWebWs(viewerCookie);
    const mod = await connectWebWs(modCookie);
    const admin = await connectWebWs(adminCookie);
    const adminTwo = await connectWebWs(adminTwoCookie);
    await sleep(60);

    // 1. welcome.you includes k (12-hex) and img: 'on'
    const posterWelcome = poster.msgs.find((m) => m.t === 'welcome');
    assert.ok(posterWelcome && posterWelcome.you);
    assert.match(posterWelcome.you.k, /^[0-9a-f]{12}$/);
    assert.equal(posterWelcome.you.img, 'on');

    // 2. Pre-body upload validation checks
    const pngBytes = makePng(640, 360);
    assert.equal((await fetch(`${base}/hub/img/up?x=1`, { method: 'POST' })).status, 404);
    assert.equal((await fetch(`${base}/hub/img/up`, { method: 'GET' })).status, 405);
    assert.equal((await upload(posterCookie, pngBytes, { Origin: 'https://evil.example' })).status, 403);
    assert.equal((await upload(posterCookie, pngBytes, { 'Sec-Fetch-Site': 'cross-site' })).status, 403);
    assert.equal((await upload(posterCookie, pngBytes, { 'X-Ants-Image': '0' })).status, 415);
    assert.equal((await upload('', pngBytes)).status, 401);
    assert.equal((await upload(posterCookie, Buffer.from('<svg>bad</svg>'))).status, 415);

    // 3. Valid PNG upload -> 200 { id, w, h, x, anim, still }
    const upRes = await upload(posterCookie, pngBytes);
    assert.equal(upRes.status, 200);
    const upData = await upRes.json();
    assert.match(upData.id, /^[0-9a-f]{32}$/);
    assert.equal(upData.w, 640);
    assert.equal(upData.h, 360);
    assert.equal(upData.x, 'png');
    assert.equal(upData.anim, false);

    // 4. Reject single '/' command with img AND reject another user stealing the pending id
    poster.ws.send(JSON.stringify({ t: 'say', text: '/help', img: upData.id }));
    viewer.ws.send(JSON.stringify({ t: 'say', text: 'stolen', img: upData.id }));
    await sleep(50);
    assert.ok(poster.msgs.some((m) => m.t === 'err' && m.code === 'bad'), 'single slash with img must return err:bad');
    assert.ok(viewer.msgs.some((m) => m.t === 'err' && m.code === 'imgid'), 'foreign pending img id must return err:imgid');

    // 5. Poster sends captionless image line -> broadcast with img + k; staff gets u, non-staff does not
    poster.ws.send(JSON.stringify({ t: 'say', text: '', img: upData.id }));
    await sleep(60);
    const viewerLine = viewer.msgs.find((m) => m.t === 'line' && m.img && m.img.n === upData.id);
    const modLine = mod.msgs.find((m) => m.t === 'line' && m.img && m.img.n === upData.id);
    assert.ok(viewerLine, 'viewer must receive broadcast image line');
    assert.equal(viewerLine.text, '');
    assert.equal(viewerLine.k, posterWelcome.you.k);
    assert.equal(viewerLine.u, undefined, 'non-staff must NOT receive u field');
    assert.equal(modLine && modLine.u, 'Poster', 'staff must receive u field');
    assert.deepEqual(viewerLine.img, { n: upData.id, x: 'png', w: 640, h: 360, tw: 360, th: 203 });

    // Reusing consumed img id fails with err:imgid
    poster.ws.send(JSON.stringify({ t: 'say', text: 'replay', img: upData.id }));
    await sleep(40);
    assert.ok(poster.msgs.some((m) => m.t === 'err' && m.code === 'imgid'), 'reused img id must return err:imgid');

    // 6. GET & HEAD /hub/img/<id> returns security headers; query -> 404; cross-site -> 403
    const getImg = await fetch(`${base}/hub/img/${upData.id}.png`);
    assert.equal(getImg.status, 200);
    assert.equal(getImg.headers.get('x-content-type-options'), 'nosniff');
    assert.equal(getImg.headers.get('content-security-policy'), "default-src 'none'; sandbox");
    assert.equal(getImg.headers.get('cache-control'), 'private, no-cache');
    assert.equal((await fetch(`${base}/hub/img/${upData.id}.t.jpg`, { method: 'HEAD' })).status, 200);
    assert.equal((await fetch(`${base}/hub/img/${upData.id}.png?v=1`)).status, 404);
    assert.equal((await fetch(`${base}/hub/img/${upData.id}.png`, { headers: { 'Sec-Fetch-Site': 'cross-site' } })).status, 403);

    // 7. Author self-delete via delimg (non-author fails, author deletes -> broadcast del + immediate 404)
    viewer.ws.send(JSON.stringify({ t: 'delimg', id: viewerLine.id }));
    await sleep(40);
    assert.ok(viewer.msgs.some((m) => m.t === 'err' && m.code === 'bad'), 'non-author delimg must fail');

    poster.ws.send(JSON.stringify({ t: 'delimg', id: viewerLine.id }));
    await sleep(50);
    assert.ok(viewer.msgs.some((m) => m.t === 'del' && m.id === viewerLine.id), 'delimg must broadcast del');
    assert.equal((await fetch(`${base}/hub/img/${upData.id}.png`)).status, 404, 'deleted image must 404 immediately');
    assert.equal((await fetch(`${base}/hub/img/${upData.id}.t.jpg`)).status, 404, 'deleted thumbnail must 404 immediately');

    // 8. Upload animated GIF -> say -> Mod /del -> ok.c === 'del' + immediate 404
    const gifRes = await upload(posterCookie, makeGif(200, 120, 3));
    assert.equal(gifRes.status, 200);
    const gifData = await gifRes.json();
    assert.equal(gifData.anim, true);
    assert.equal(gifData.x, 'gif');
    poster.ws.send(JSON.stringify({ t: 'say', text: 'check this gif', img: gifData.id }));
    await sleep(50);
    const gifLine = mod.msgs.find((m) => m.t === 'line' && m.img && m.img.n === gifData.id);
    assert.ok(gifLine && gifLine.img.a === 1, 'animated GIF line must carry a: 1');

    mod.ws.send(JSON.stringify({ t: 'say', text: `/del ${gifLine.id}` }));
    await sleep(50);
    assert.ok(mod.msgs.some((m) => m.t === 'ok' && m.c === 'del'), '/del must reply ok with c:del');
    assert.equal((await fetch(`${base}/hub/img/${gifData.id}.gif`)).status, 404, 'mod /del must delete image immediately');

    // 9. Post a fresh text line from Poster so we can target via #LINE_ID
    poster.ws.send(JSON.stringify({ t: 'say', text: 'hello for line target' }));
    await sleep(50);
    const posterTextLine = admin.msgs.find((m) => m.t === 'line' && m.text === 'hello for line target');
    assert.ok(posterTextLine);

    // 10. Role hierarchy & admin-only enforcement for /noimages & /images
    mod.ws.send(JSON.stringify({ t: 'say', text: '/noimages Poster' }));
    admin.ws.send(JSON.stringify({ t: 'say', text: '/noimages AdminOne' })); // self -> power
    admin.ws.send(JSON.stringify({ t: 'say', text: '/noimages AdminTwo' })); // peer admin -> power
    admin.ws.send(JSON.stringify({ t: 'say', text: '/noimages NobodyAtAll' })); // unknown -> who
    await sleep(60);
    assert.ok(mod.msgs.some((m) => m.t === 'reply' && m.c === 'unknown'), 'mod typing /noimages must receive reply unknown');
    const powerErrs = admin.msgs.filter((m) => m.t === 'err' && m.code === 'power');
    assert.equal(powerErrs.length, 2, 'self and peer admin must both return err:power');
    assert.ok(admin.msgs.some((m) => m.t === 'err' && m.code === 'who'), 'unknown user must return err:who');

    // 11. Admin revokes Poster's image posting via #LINE_ID -> live you.img="off", upload -> 403 images, say.img -> err img
    admin.ws.send(JSON.stringify({ t: 'say', text: `/noimages #${posterTextLine.id}` }));
    await sleep(60);
    assert.ok(admin.msgs.some((m) => m.t === 'ok' && m.c === 'noimages'), 'admin /noimages #id must return ok c:noimages');
    assert.ok(
      poster.msgs.some((m) => m.t === 'you' && m.you && m.you.img === 'off'),
      'target must receive live you.img="off"'
    );

    // Duplicate /noimages -> err:bad
    admin.ws.send(JSON.stringify({ t: 'say', text: '/noimages Poster' }));
    await sleep(40);
    assert.ok(admin.msgs.some((m) => m.t === 'err' && m.code === 'bad'), 'already-revoked /noimages must return err:bad');

    // Upload blocked with 403 images & WS say.img blocked with err img
    const blockedUp = await upload(posterCookie, pngBytes);
    assert.equal(blockedUp.status, 403);
    assert.equal((await blockedUp.json()).error, 'images');
    poster.ws.send(JSON.stringify({ t: 'say', text: 'nope', img: 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa' }));
    await sleep(40);
    assert.ok(poster.msgs.some((m) => m.t === 'err' && m.code === 'img'), 'revoked user say.img must return err:img');

    // 12. Admin restores Poster via row:N from who snapshot -> live you.img="on" & uploads work again!
    admin.ws.send(JSON.stringify({ t: 'who' }));
    await sleep(40);
    const whoSnap = admin.msgs.filter((m) => m.t === 'who' && Array.isArray(m.rows)).pop();
    const posterRow = whoSnap && whoSnap.rows.find((r) => r.name === 'Poster');
    assert.ok(posterRow && Number.isInteger(posterRow.i) && posterRow.i >= 1, 'who row for Poster has positive integer i');

    admin.ws.send(JSON.stringify({ t: 'say', text: `/images row:${posterRow.i}` }));
    await sleep(60);
    assert.ok(admin.msgs.some((m) => m.t === 'ok' && m.c === 'images'), 'admin /images row:N must return ok c:images');
    assert.ok(
      poster.msgs.filter((m) => m.t === 'you' && m.you && m.you.img === 'on').length >= 1,
      'target must receive live you.img="on" on restore'
    );
    const restoredUp = await upload(posterCookie, pngBytes);
    assert.equal(restoredUp.status, 200);
    const restoredData = await restoredUp.json();

    // 13. Admin can revoke ModOne (admin > mod)
    admin.ws.send(JSON.stringify({ t: 'say', text: '/noimages ModOne' }));
    await sleep(50);
    assert.ok(mod.msgs.some((m) => m.t === 'you' && m.you && m.you.img === 'off'), 'admin can revoke mod image posting');

    // 14. Pending upload TTL expiry (advance clock > 10m -> say.img returns err:imgid)
    fakeNow += 11 * 60 * 1000;
    const prevImgIdErrs = poster.msgs.filter((m) => m.t === 'err' && m.code === 'imgid').length;
    poster.ws.send(JSON.stringify({ t: 'say', text: 'expired', img: restoredData.id }));
    await sleep(40);
    const nextImgIdErrs = poster.msgs.filter((m) => m.t === 'err' && m.code === 'imgid').length;
    assert.equal(nextImgIdErrs, prevImgIdErrs + 1, 'expired pending upload (>10m) must fail with err:imgid');

    poster.ws.close();
    viewer.ws.close();
    mod.ws.close();
    admin.ws.close();
    adminTwo.ws.close();
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('chat_images controller renders pinned thumbnails, GIF badge, safe textContent, and auto-closes lightbox on WS del', () => {
  function makeMockEl(tag) {
    const el = {
      tagName: String(tag || 'div').toUpperCase(),
      className: '',
      textContent: '',
      style: {},
      dataset: {},
      attrs: Object.create(null),
      children: [],
      parentNode: null,
      listeners: Object.create(null),
      classList: {
        add(...cls) {
          const set = new Set(String(el.className || '').split(/\s+/).filter(Boolean));
          for (const c of cls) set.add(c);
          el.className = Array.from(set).join(' ');
        },
        remove(...cls) {
          const set = new Set(String(el.className || '').split(/\s+/).filter(Boolean));
          for (const c of cls) set.delete(c);
          el.className = Array.from(set).join(' ');
        },
        toggle(c, force) {
          const set = new Set(String(el.className || '').split(/\s+/).filter(Boolean));
          const has = set.has(c);
          const next = force === undefined ? !has : Boolean(force);
          if (next) set.add(c); else set.delete(c);
          el.className = Array.from(set).join(' ');
          return next;
        },
        contains(c) {
          return String(el.className || '').split(/\s+/).includes(c);
        },
      },
      setAttribute(k, v) { el.attrs[k] = String(v); },
      getAttribute(k) { return Object.prototype.hasOwnProperty.call(el.attrs, k) ? el.attrs[k] : null; },
      appendChild(child) {
        child.parentNode = el;
        el.children.push(child);
        return child;
      },
      removeChild(child) {
        const idx = el.children.indexOf(child);
        if (idx >= 0) el.children.splice(idx, 1);
        child.parentNode = null;
        return child;
      },
      addEventListener(type, fn) {
        if (!el.listeners[type]) el.listeners[type] = [];
        el.listeners[type].push(fn);
      },
      removeEventListener() {},
      querySelectorAll() { return []; },
      closest() { return null; },
      focus() {},
      get firstChild() { return el.children[0] || null; },
    };
    return el;
  }

  const body = makeMockEl('body');
  const prevDoc = global.document;
  global.document = {
    hidden: false,
    body,
    activeElement: null,
    createElement: makeMockEl,
    contains: (node) => Boolean(node && (node === body || body.children.includes(node))),
    addEventListener() {},
    removeEventListener() {},
  };

  try {
    const sentFrames = [];
    const toasts = [];
    const ctrl = chatImages.createChatImagesController({
      getSelf: () => ({ authenticated: true, role: 'none', k: 'abcdef123456', img: 'on' }),
      getBaseOrigin: () => 'https://play.playants.org',
      getActiveChatTab: () => 'global',
      sendWsFrame: (f) => { sentFrames.push(f); return true; },
      showToast: (t) => toasts.push(t),
    });

    const hex = 'fedcba9876543210fedcba9876543210';
    // Malformed metadata returns null
    assert.equal(ctrl.renderMessageImage({ id: 1, img: { n: 'bad', x: 'png', w: 10, h: 10, tw: 10, th: 10 } }), null);

    // Valid animated GIF renders pinned thumb URL + GIF badge + safe caption alt
    const line = {
      id: 77,
      author: '<img src=x onerror=alert(1)>',
      text: '<script>alert(1)</script>',
      k: 'abcdef123456',
      img: { n: hex, x: 'gif', w: 320, h: 240, tw: 320, th: 240, a: 1 },
    };
    const wrap = ctrl.renderMessageImage(line);
    assert.ok(wrap && wrap.className === 'chat-img-wrap');
    const btn = wrap.children[0];
    const imgEl = btn.children[0];
    const badge = btn.children[1];
    assert.equal(imgEl.getAttribute('src'), `https://play.playants.org/hub/img/${hex}.t.jpg`);
    assert.equal(imgEl.getAttribute('loading'), 'lazy');
    assert.equal(imgEl.getAttribute('alt'), '<script>alert(1)</script>');
    assert.equal(imgEl.dataset.animSrc, `https://play.playants.org/hub/img/${hex}.gif`);
    assert.equal(badge.textContent, 'GIF');

    // Lightbox opens into document.body and auto-closes when WS del arrives for line 77
    ctrl.openLightbox(line, null, btn, false);
    assert.equal(body.children.length, 1, 'lightbox backdrop appended to document.body');
    assert.equal(body.children[0].getAttribute('role'), 'dialog');
    assert.equal(body.children[0].getAttribute('aria-modal'), 'true');
    ctrl.onLineDeleted(77);
    assert.equal(body.children.length, 0, 'lightbox must auto-close on WS del for its line id');
    assert.ok(toasts.some((t) => t.includes('deleted')));

    ctrl.destroy();
  } finally {
    global.document = prevDoc;
  }
});
