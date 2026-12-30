'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const { WebSocket } = require('ws');

const CLIENT_DIR = path.resolve(__dirname, '..');
const chatPlus = require('../renderer/chat_plus');
const matchHistory = require('../renderer/match_history');
const devStack = require('../scripts/dev_stack');

function readClientFile(rel) {
  return fs.readFileSync(path.join(CLIENT_DIR, rel), 'utf8');
}

test('Slash command catalog enforces role visibility and ranks prefix matches first', () => {
  const userCmds = chatPlus.getVisibleCommands('none').map((c) => c.name);
  const modCmds = chatPlus.getVisibleCommands('mod').map((c) => c.name);
  const adminCmds = chatPlus.getVisibleCommands('admin').map((c) => c.name);

  for (const base of ['help', 'me', 'w', 'msg', 'r', 'history', 'who', 'online', 'roll', 'flip', 'shrug', 'clear', 'ignore', 'unignore', 'ignored', 'invite', 'host', 'join', 'theme']) {
    assert.ok(userCmds.includes(base), `normal user must see /${base}`);
  }
  for (const modOnly of ['mute', 'unmute', 'kick', 'announce', 'pin', 'unpin', 'mutes', 'rename', 'inspect', 'del']) {
    assert.ok(!userCmds.includes(modOnly), `normal user must NOT see /${modOnly}`);
    assert.ok(modCmds.includes(modOnly), `mod must see /${modOnly}`);
    assert.ok(adminCmds.includes(modOnly), `admin must see /${modOnly}`);
  }
  for (const adminOnly of ['ban', 'unban', 'bans', 'noimages', 'images']) {
    assert.ok(!userCmds.includes(adminOnly), `normal user must NOT see /${adminOnly}`);
    assert.ok(!modCmds.includes(adminOnly), `mod must NOT see /${adminOnly}`);
    assert.ok(adminCmds.includes(adminOnly), `admin must see /${adminOnly}`);
  }

  const hiMatches = chatPlus.filterCommands('hi', 'none').map((c) => c.name);
  assert.equal(hiMatches[0], 'history', 'prefix match /history must rank first for "hi"');

  const mMod = chatPlus.filterCommands('mu', 'mod').map((c) => c.name);
  assert.ok(mMod.includes('mute') && mMod.includes('mutes'), 'mod filter for "mu" includes mute & mutes');
  const banMatchesForMod = chatPlus.filterCommands('ban', 'mod').map((c) => c.name);
  assert.ok(
    !banMatchesForMod.includes('ban') && !banMatchesForMod.includes('unban') && !banMatchesForMod.includes('bans'),
    'mod filter must never expose admin /ban, /unban, or /bans'
  );
});

test('parseSlashCommand, splitTargetAndRest, and formatPlayerTarget handle quotes and @ prefixes', () => {
  assert.equal(chatPlus.parseSlashCommand('hello world'), null);
  assert.equal(chatPlus.parseSlashCommand('//escaped'), null);
  assert.deepEqual(chatPlus.parseSlashCommand('/W Alice hello there'), {
    cmd: 'w',
    args: 'Alice hello there',
    raw: '/W Alice hello there',
  });

  assert.deepEqual(chatPlus.splitTargetAndRest('"Captain Ant" meet in room-4'), {
    target: 'Captain Ant',
    rest: 'meet in room-4',
  });
  assert.deepEqual(chatPlus.splitTargetAndRest('@Bob ready up!'), {
    target: 'Bob',
    rest: 'ready up!',
  });
  assert.equal(chatPlus.formatPlayerTarget('Alice'), 'Alice');
  assert.equal(chatPlus.formatPlayerTarget('Captain Ant'), '"Captain Ant"');
});

test('rollDiceSpec and flipCoin produce bounded, deterministic results', () => {
  const zeroRng = () => 0;
  const highRng = () => 0.999999;

  const d100Low = chatPlus.rollDiceSpec('', zeroRng);
  assert.equal(d100Low.total, 1);
  assert.equal(d100Low.label, 'd100');

  const d20High = chatPlus.rollDiceSpec('20', highRng);
  assert.equal(d20High.total, 20);
  assert.equal(d20High.label, 'd20');

  const twoD6 = chatPlus.rollDiceSpec('2d6', () => 0.5);
  assert.equal(twoD6.count, 2);
  assert.equal(twoD6.sides, 6);
  assert.deepEqual(twoD6.rolls, [4, 4]);
  assert.equal(twoD6.total, 8);
  assert.match(twoD6.text, /rolled 8 \(2d6: 4 \+ 4\)/);

  assert.ok(chatPlus.rollDiceSpec('0d6').error);
  assert.ok(chatPlus.rollDiceSpec('99d6').error);
  assert.ok(chatPlus.rollDiceSpec('notdice').error);

  assert.equal(chatPlus.flipCoin(zeroRng).result, 'Heads');
  assert.equal(chatPlus.flipCoin(highRng).result, 'Tails');
});

test('detectAutocompleteContext and matchMentionCandidates support /, player args, /theme, and @mentions', () => {
  assert.deepEqual(chatPlus.detectAutocompleteContext('/', 1, 'none'), {
    kind: 'command',
    query: '',
    replaceStart: 0,
    replaceEnd: 1,
  });
  assert.deepEqual(chatPlus.detectAutocompleteContext('/his', 4, 'none'), {
    kind: 'command',
    query: 'his',
    replaceStart: 0,
    replaceEnd: 4,
  });
  assert.equal(chatPlus.detectAutocompleteContext('//notcmd', 8, 'none'), null);

  assert.deepEqual(chatPlus.detectAutocompleteContext('/w Al', 5, 'none'), {
    kind: 'cmd-player',
    cmd: 'w',
    query: 'Al',
    replaceStart: 3,
    replaceEnd: 5,
  });
  assert.equal(chatPlus.detectAutocompleteContext('/mute Al', 8, 'none'), null, 'non-mod must not autocomplete /mute');
  assert.equal(chatPlus.detectAutocompleteContext('/mute Al', 8, 'mod').kind, 'cmd-player');

  assert.deepEqual(chatPlus.detectAutocompleteContext('/theme cyb', 10, 'none'), {
    kind: 'cmd-theme',
    cmd: 'theme',
    query: 'cyb',
    replaceStart: 7,
    replaceEnd: 10,
  });

  assert.deepEqual(chatPlus.detectAutocompleteContext('hey @bo', 7, 'none'), {
    kind: 'mention',
    query: 'bo',
    replaceStart: 4,
    replaceEnd: 7,
  });

  const matched = chatPlus.matchMentionCandidates(
    'al',
    [
      { name: 'System', state: 'look', isOnline: true },
      { name: 'AlexOld', state: 'recent', isOnline: false },
      { name: 'Alice', state: 'play', isOnline: true },
      { name: 'alice', state: 'recent', isOnline: false },
      { name: 'Malcolm', state: 'wait', isOnline: true },
    ],
    'Bob'
  );
  assert.deepEqual(
    matched.map((m) => m.name),
    ['Alice', 'AlexOld', 'Malcolm'],
    'deduplicates case-insensitively, excludes System, ranks prefix + online first'
  );
});

test('tokenizeMessageText safely parses @mentions, public room codes, match links, and http(s) URLs only', () => {
  const segs = chatPlus.tokenizeMessageText(
    'Hey @Alice join room-12 (not p1-secret) or see /match?id=m_2026_99 and https://example.com/a(b). javascript:alert(1) https://u:p@bad.test',
    ['Alice', 'Bob'],
    'Alice'
  );

  const mention = segs.find((s) => s.type === 'mention');
  assert.ok(mention && mention.name === 'Alice' && mention.isSelf === true);
  assert.equal(chatPlus.textMentionsUser('gg @alice!', 'Alice'), true);
  assert.equal(chatPlus.textMentionsUser('gg @bob!', 'Alice'), false);

  const rooms = segs.filter((s) => s.type === 'room');
  assert.deepEqual(rooms.map((r) => r.code), ['room-12'], 'only public room-N codes become room links');

  const matches = segs.filter((s) => s.type === 'match');
  assert.deepEqual(matches.map((m) => m.matchId), ['m_2026_99']);

  const urls = segs.filter((s) => s.type === 'url');
  assert.deepEqual(urls.map((u) => u.href), ['https://example.com/a(b)'], 'only safe credential-free http(s) URLs linkify');
});

test('match_history matchInvolvesPlayer matches seats, clan tags, and legacy players[] strings cleanly', () => {
  const match1 = {
    id: 'm1',
    seats: [
      { name: '[PRO] Alice', color: 'Green', score: 1200, winner: true },
      { name: 'Bot', color: 'Red', bot: 'hard', score: 800 },
    ],
  };
  const match2 = {
    id: 'm2',
    players: ['Green (Bob)', 'Red (Charlie)', 'Blue (Bot)'],
  };

  assert.equal(matchHistory.matchInvolvesPlayer(match1, 'alice'), true);
  assert.equal(matchHistory.matchInvolvesPlayer(match1, '[PRO] Alice'), true);
  assert.equal(matchHistory.matchInvolvesPlayer(match1, 'Bot'), false, 'bot seats must not falsely match');
  assert.equal(matchHistory.matchInvolvesPlayer(match1, 'Bob'), false);

  assert.equal(matchHistory.matchInvolvesPlayer(match2, 'bob'), true);
  assert.equal(matchHistory.matchInvolvesPlayer(match2, 'Charlie'), true);
  assert.equal(matchHistory.matchInvolvesPlayer(match2, 'Alice'), false);
});

test('buildPlayerContextActions enforces self, lobby, presence, ignore, and mod/admin hierarchy rules', () => {
  const flatten = (sections) => sections.flatMap((s) => s.items.map((i) => i.id));

  // Self menu: History + Copy only
  const selfIds = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Alice', role: 'admin', state: 'look' },
      { selfName: 'Alice', selfRole: 'admin', inLobby: true, lobbyRoomCode: 'room-1' }
    )
  );
  assert.deepEqual(selfIds, ['history', 'copy']);

  // Normal user clicking waiting + live peer while viewer is in a lobby
  const peerIds = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Bob', role: 'none', state: 'wait', joinCode: 'room-5', slot: 5, liveMatch: { id: 'live1' } },
      { selfName: 'Alice', selfRole: 'none', inLobby: true, lobbyRoomCode: 'room-1', isIgnored: false }
    )
  );
  for (const expected of ['history', 'mention', 'whisper', 'invite', 'join', 'spectate', 'copy', 'ignore']) {
    assert.ok(peerIds.includes(expected), `peer menu must include ${expected}`);
  }
  assert.ok(!peerIds.includes('mute-5') && !peerIds.includes('ban'), 'normal user must not see mod/admin items');

  // Ignored peer flips ignore -> unignore
  const unigIds = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Bob', role: 'none' },
      { selfName: 'Alice', selfRole: 'none', isIgnored: true }
    )
  );
  assert.ok(unigIds.includes('unignore') && !unigIds.includes('ignore'));

  // Lobby leader right-clicking human guest seat
  const hostSeatIds = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Bob', isLobbySeat: true, seatIndex: 1 },
      { selfName: 'Alice', selfRole: 'none', inLobby: true, lobbyRoomCode: 'room-1', lobbyIsLeader: true }
    )
  );
  assert.deepEqual(hostSeatIds.filter(id => id.startsWith('lobby-')), ['lobby-swap', 'lobby-host', 'lobby-kick']);
  for (const isGuest of [true, false]) {
    const seat = { name: 'Bob', isGuest, isLobbySeat: true, seatIndex: 1 };
    const viewer = { selfName: 'Alice', inLobby: true, lobbyIsLeader: true };
    const hostItems = (p, v) => chatPlus.buildPlayerContextActions(p, v).find(section => section.id === 'lobby')?.items;
    const items = hostItems(seat, viewer);
    assert.deepEqual(items.map(item => item.label), ['Swap Seat', 'Make Host', 'Kick from Lobby']);
    assert.equal(items[2].danger, true);
    assert.equal(hostItems(seat, { ...viewer, lobbyIsLeader: false }), undefined);
    assert.equal(hostItems({ ...seat, isSelf: true }, viewer), undefined);
    assert.equal(hostItems({ ...seat, isLobbySeat: false }, viewer), undefined);
  }

  // Mod clicking normal user sees mod actions (no ban), but NOT on another Mod
  const modOnUser = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Bob', role: 'none' },
      { selfName: 'ModOne', selfRole: 'mod' }
    )
  );
  assert.ok(modOnUser.includes('mute-5') && modOnUser.includes('kick') && modOnUser.includes('inspect'));
  assert.ok(!modOnUser.includes('ban') && !modOnUser.includes('noimages') && !modOnUser.includes('images'), 'mod must not see admin-only ban/noimages/images');

  const modOnMod = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'ModTwo', role: 'mod' },
      { selfName: 'ModOne', selfRole: 'mod' }
    )
  );
  assert.ok(!modOnMod.includes('mute-5') && !modOnMod.includes('kick'), 'mod must not moderate peer mod');

  // Admin clicking Mod sees mod actions + noimages + images + ban
  const adminOnMod = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'ModTwo', role: 'mod' },
      { selfName: 'Boss', selfRole: 'admin' }
    )
  );
  assert.ok(adminOnMod.includes('mute-15') && adminOnMod.includes('noimages') && adminOnMod.includes('images') && adminOnMod.includes('ban'));

  // resolveModerationTargetToken prefers #LINE_ID > row:ROW_ID > username > name
  assert.equal(chatPlus.resolveModerationTargetToken({ name: 'Display Name', lineId: 42, rowId: 7, username: 'actualuser' }), '#42');
  assert.equal(chatPlus.resolveModerationTargetToken({ name: 'Display Name', rowId: 7, username: 'actualuser' }), 'row:7');
  assert.equal(chatPlus.resolveModerationTargetToken({ name: 'Display Name', username: 'actualuser' }), 'actualuser');
  assert.equal(chatPlus.resolveModerationTargetToken({ name: 'Display Name' }), '"Display Name"');

  // Guest rows without live handles expose only safe actions.
  const guestIdsInLobby = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Guest 482913', guest: true, role: 'none', state: 'look' },
      { selfName: 'Boss', selfRole: 'admin', inLobby: true, lobbyRoomCode: 'room-1' }
    )
  );
  assert.deepEqual(guestIdsInLobby, ['invite', 'copy']);
  const guestIdsOutsideLobby = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Guest 482913', guest: true, role: 'none', state: 'look' },
      { selfName: 'Boss', selfRole: 'admin' }
    )
  );
  assert.deepEqual(guestIdsOutsideLobby, ['copy']);

  const liveGuestIds = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Wren', guest: true, role: 'none', state: 'play', liveMatch: { id: 'live2' } },
      { selfName: 'Boss', selfRole: 'admin' }
    )
  );
  assert.deepEqual(liveGuestIds, ['spectate', 'copy']);

  // Bots produce empty menu
  assert.deepEqual(chatPlus.buildPlayerContextActions({ name: 'Bot', isBot: true }, { selfName: 'Alice' }), []);
});

test('Ignore list storage round-trips safely and survives malformed JSON', () => {
  const mem = new Map();
  const storage = {
    getItem: (k) => (mem.has(k) ? mem.get(k) : null),
    setItem: (k, v) => mem.set(k, String(v)),
  };
  const set = new Set(['alice', 'bob']);
  chatPlus.saveIgnoredPlayers(set, storage);
  const loaded = chatPlus.loadIgnoredPlayers(storage);
  assert.equal(chatPlus.isPlayerIgnored('Alice', loaded), true);
  assert.equal(chatPlus.isPlayerIgnored('Charlie', loaded), false);

  storage.setItem(chatPlus.IGNORED_STORAGE_KEY, '{not-valid-json');
  assert.equal(chatPlus.loadIgnoredPlayers(storage).size, 0);
});

test('Live dev_stack.js /hub/ws enforces whisper privacy, reaction toggles, emote/replyTo sanitization, and mod commands', async () => {
  const hub = devStack.createDevHub({ roles: { Alice: 'admin' } });
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;

  const connect = (user) =>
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

  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  try {
    const alice = await connect('Alice');
    const bob = await connect('Bob');
    const eve = await connect('Eve');
    await sleep(50);

    // 1. Private whisper with private lobby inviteCode — MUST NOT leak to Eve or public history!
    alice.ws.send(JSON.stringify({
      t: 'whisper',
      to: 'Bob',
      text: 'Come join my private game!',
      inviteCode: 'p7-secret9',
    }));
    await sleep(60);

    const aliceWhisper = alice.msgs.find((m) => m.t === 'whisper');
    const bobWhisper = bob.msgs.find((m) => m.t === 'whisper');
    const eveWhisper = eve.msgs.find((m) => m.t === 'whisper');
    assert.ok(aliceWhisper && aliceWhisper.inviteCode === 'p7-secret9', 'sender receives whisper echo');
    assert.ok(bobWhisper && bobWhisper.from === 'Alice' && bobWhisper.inviteCode === 'p7-secret9', 'recipient receives whisper + inviteCode');
    assert.equal(eveWhisper, undefined, 'unrelated third party must NEVER receive private whisper or inviteCode');

    // Self-whisper & offline whisper handled gracefully
    alice.ws.send(JSON.stringify({ t: 'whisper', to: 'Alice', text: 'hi me' }));
    alice.ws.send(JSON.stringify({ t: 'whisper', to: 'NobodyOnline', text: 'hello' }));
    await sleep(50);
    assert.ok(alice.msgs.some((m) => m.t === 'reply' && m.r === 'self'), 'self-whisper rejected cleanly');
    assert.ok(alice.msgs.some((m) => m.t === 'reply' && m.r === 'nobody'), 'offline whisper returns nobody');

    // 2. Normal message + authoritative replyTo anti-spoofing + reaction toggle & rejection
    bob.ws.send(JSON.stringify({ t: 'say', text: 'Nice match!' }));
    await sleep(40);
    const bobOrig = alice.msgs.find((m) => m.t === 'line' && m.text === 'Nice match!');
    assert.ok(bobOrig && Number.isInteger(bobOrig.id) && bobOrig.id > 0);

    alice.ws.send(JSON.stringify({
      t: 'say',
      text: 'GG everyone!',
      replyTo: { id: bobOrig.id, author: 'AdminSpoof\u0007', text: 'Fake quote\n!' },
    }));
    alice.ws.send(JSON.stringify({
      t: 'say',
      text: 'Unknown reply target',
      replyTo: { id: 999999, author: 'Bob', text: 'Missing' },
    }));
    await sleep(50);

    const lineMsg = bob.msgs.find((m) => m.t === 'line' && m.text === 'GG everyone!');
    assert.ok(lineMsg && Number.isInteger(lineMsg.id) && lineMsg.id > 0, 'broadcast line carries numeric id');
    assert.deepEqual(lineMsg.replyTo, { id: bobOrig.id, author: 'Bob', text: 'Nice match!' });
    const unknownReplyLine = bob.msgs.find((m) => m.t === 'line' && m.text === 'Unknown reply target');
    assert.ok(unknownReplyLine && unknownReplyLine.replyTo === undefined, 'non-existent target id omits replyTo');

    // Bob reacts with 🔥 (allowed) and attempts invalid emoji (ignored)
    bob.ws.send(JSON.stringify({ t: 'react', id: lineMsg.id, emoji: '\ud83d\udd25' }));
    bob.ws.send(JSON.stringify({ t: 'react', id: lineMsg.id, emoji: '<script>' }));
    await sleep(50);
    const reactAdd = alice.msgs.filter((m) => m.t === 'react' && m.id === lineMsg.id).pop();
    assert.deepEqual(reactAdd.reactions, { '\ud83d\udd25': ['Bob'] });

    // Bob toggles 🔥 off
    bob.ws.send(JSON.stringify({ t: 'react', id: lineMsg.id, emoji: '\ud83d\udd25' }));
    await sleep(50);
    const reactRemove = alice.msgs.filter((m) => m.t === 'react' && m.id === lineMsg.id).pop();
    assert.deepEqual(reactRemove.reactions, {});

    // 3. Emote /me + Mod /announce + /inspect + /del
    alice.ws.send(JSON.stringify({ t: 'say', text: '/me celebrates victory' }));
    alice.ws.send(JSON.stringify({ t: 'say', text: '/announce Tournament starts in 5m!' }));
    alice.ws.send(JSON.stringify({ t: 'say', text: '/inspect Bob' }));
    alice.ws.send(JSON.stringify({ t: 'say', text: `/del ${lineMsg.id}` }));
    await sleep(60);

    assert.ok(bob.msgs.some((m) => m.t === 'line' && m.emote === true && m.text === 'celebrates victory'));
    assert.ok(bob.msgs.some((m) => m.t === 'pin' && m.text === 'Tournament starts in 5m!'));
    assert.ok(alice.msgs.some((m) => m.t === 'reply' && m.c === 'inspect' && m.text.includes('Bob')));
    assert.ok(bob.msgs.some((m) => m.t === 'del' && m.id === lineMsg.id));

    // Unconfigured users fail closed to role "none" and cannot run admin/mod commands
    const bobWelcome = bob.msgs.find((m) => m.t === 'welcome');
    assert.equal(bobWelcome && bobWelcome.you && bobWelcome.you.role, 'none', 'unconfigured users must fail closed to role none');
    bob.ws.send(JSON.stringify({ t: 'say', text: '/announce Unauthorized pin' }));
    await sleep(50);
    assert.equal(
      alice.msgs.some((m) => m.t === 'pin' && m.text === 'Unauthorized pin'),
      false,
      'unconfigured user must not be able to run admin /announce'
    );

    // 4. Late joiner history NEVER leaks private whispers or deleted messages
    const late = await connect('LateDave');
    await sleep(50);
    const welcome = late.msgs.find((m) => m.t === 'welcome');
    assert.ok(welcome && Array.isArray(welcome.history));
    assert.equal(
      welcome.history.some((h) => String(h.text || '').includes('p7-secret9') || String(h.text || '').includes('Come join my private')),
      false,
      'private whispers must NEVER enter public chatHistory'
    );
    assert.equal(
      welcome.history.some((h) => h.id === lineMsg.id),
      false,
      'deleted message must be purged from chatHistory'
    );

    alice.ws.close();
    bob.ws.close();
    eve.ws.close();
    late.ws.close();
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('Live dev_stack.js enforces desktop OAuth handoff, rejects ?user= spoof & forged cookies, issues Protocol 29 name_pass, and rate-limits chat/frames', async () => {
  let fakeNow = 1_800_000_000_000;
  const hub = devStack.createDevHub({
    now: () => fakeNow,
    discordCfg: { enabled: false, rolesConfigured: false },
    rateLimits: { chatBurst: 3, chatRefillMs: 500, dupWindowMs: 30000, frameBurst: 10, frameRefillMs: 200, violations: 4, desktopStartBurst: 2 },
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

  const openWs = (urlPath, headers) =>
    new Promise((resolve, reject) => {
      const ws = new WebSocket(`ws://127.0.0.1:${port}${urlPath}`, headers ? { headers } : undefined);
      const msgs = [];
      ws.on('message', (d) => {
        try { msgs.push(JSON.parse(String(d))); } catch (_err) {}
      });
      ws.once('open', () => resolve({ ws, msgs }));
      ws.once('error', reject);
    });

  try {
    // 1. ?user= query spoof & unsigned/forged cookies MUST stay read-only guest and get err:login on say
    const spoof = await openWs('/hub/ws?user=AdminSpoof');
    const forgedCookie = await openWs('/hub/ws', {
      Origin: base,
      Cookie: 'ants_dev_user=AdminSpoof',
    });
    await sleep(40);
    assert.equal(spoof.msgs.find((m) => m.t === 'welcome').you, null, '?user= query must NOT authenticate');
    assert.equal(forgedCookie.msgs.find((m) => m.t === 'welcome').you, null, 'unsigned cookie must NOT authenticate');
    spoof.ws.send(JSON.stringify({ t: 'say', text: 'spoofed!' }));
    forgedCookie.ws.send(JSON.stringify({ t: 'say', text: 'forged!' }));
    await sleep(40);
    assert.ok(spoof.msgs.some((m) => m.t === 'err' && m.code === 'login'), 'guest say must return err:login');
    assert.ok(forgedCookie.msgs.some((m) => m.t === 'err' && m.code === 'login'), 'forged cookie say must return err:login');

    // 2. /hub/desktop/* rejects browser headers (Origin, Sec-Fetch-Site, Cookie) with 403
    for (const badHeaders of [
      { Origin: base },
      { 'Sec-Fetch-Site': 'same-origin' },
      { Cookie: 'ants_dev_user=abc' },
    ]) {
      const r = await fetch(`${base}/hub/desktop/start`, { method: 'POST', headers: badHeaders });
      assert.equal(r.status, 403);
    }

    // 3. Full RFC 8628 desktop handoff: start (with user_code) -> poll(pending) -> GET /hub/login?desktop= (200 HTML + CSRF cookie)
    //    -> POST /hub/login/confirm (Origin + CSRF + single-use code) -> poll(done ONCE) -> /hub/desktop/me
    const startRes = await fetch(`${base}/hub/desktop/start`, { method: 'POST' });
    assert.equal(startRes.status, 200);
    const started = await startRes.json();
    assert.match(started.poll_token, /^[0-9a-f]{64}$/);
    assert.match(started.user_code, /^[2-9A-HJ-NP-Z]{4}-[2-9A-HJ-NP-Z]{4}$/);
    assert.equal(started.expires_in, 300);
    assert.ok(started.login_url.startsWith(`${base}/hub/login?desktop=`));

    const pendingRes = await fetch(`${base}/hub/desktop/poll`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ poll_token: started.poll_token }),
    });
    assert.equal(pendingRes.status, 200);
    assert.deepEqual(await pendingRes.json(), { done: false });

    const loginUrl = new URL(started.login_url);
    const desktopCode = loginUrl.searchParams.get('desktop');

    // Direct GET ?user= spoof MUST NOT authenticate or set session cookies
    const getUserRes = await fetch(`${base}/hub/login?user=DevAlice`, { redirect: 'manual' });
    assert.equal(getUserRes.status, 200);
    assert.equal(getUserRes.headers.get('set-cookie'), null);

    // Direct POST /hub/login without Origin MUST fail with 403
    const noOriginPost = await fetch(`${base}/hub/login`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/x-www-form-urlencoded' },
      body: `desktop=${encodeURIComponent(desktopCode)}&user=DevAlice`,
    });
    assert.equal(noOriginPost.status, 403);

    // GET /hub/login?desktop= serves confirmation page (never auto-redirects) showing user_code + CSRF cookie
    const confirmPageRes = await fetch(started.login_url, {
      redirect: 'manual',
      headers: { 'Sec-Fetch-Site': 'none' },
    });
    assert.equal(confirmPageRes.status, 200);
    assert.equal(confirmPageRes.headers.get('x-frame-options'), 'DENY');
    const confirmHtml = await confirmPageRes.text();
    assert.ok(confirmHtml.includes(started.user_code), 'confirmation HTML must display user_code');
    assert.ok(confirmHtml.includes('action="/hub/login/confirm"'), 'confirmation HTML must POST to /hub/login/confirm');
    const setCookieHdr = confirmPageRes.headers.get('set-cookie') || '';
    const csrfCookieMatch = /ants_dev_oauth_state=([0-9a-f]{32})/.exec(setCookieHdr);
    assert.ok(csrfCookieMatch, 'confirmation page must set ants_dev_oauth_state CSRF cookie');
    const csrfToken = csrfCookieMatch[1];

    // POST /hub/login/confirm with bad Origin MUST be rejected with 403
    const badOriginConfirm = await fetch(`${base}/hub/login/confirm`, {
      method: 'POST',
      headers: {
        Origin: 'https://evil.example',
        Cookie: `ants_dev_oauth_state=${csrfToken}`,
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: `code=${encodeURIComponent(desktopCode)}&csrf=${encodeURIComponent(csrfToken)}&user=DevAlice`,
    });
    assert.equal(badOriginConfirm.status, 403);

    // Valid POST /hub/login/confirm with same-origin + double-submit CSRF completes desktop handoff
    const completeRes = await fetch(`${base}/hub/login/confirm`, {
      method: 'POST',
      headers: {
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: `ants_dev_oauth_state=${csrfToken}`,
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: `code=${encodeURIComponent(desktopCode)}&csrf=${encodeURIComponent(csrfToken)}&user=DevAlice`,
    });
    assert.equal(completeRes.status, 200);
    const completeHtml = await completeRes.text();
    assert.ok(completeHtml.includes('Signed in — return to Ants'));

    // Replaying /hub/login/confirm with same CSRF/code MUST fail
    const replayConfirm = await fetch(`${base}/hub/login/confirm`, {
      method: 'POST',
      headers: {
        Origin: base,
        'Sec-Fetch-Site': 'same-origin',
        Cookie: `ants_dev_oauth_state=${csrfToken}`,
        'Content-Type': 'application/x-www-form-urlencoded',
      },
      body: `code=${encodeURIComponent(desktopCode)}&csrf=${encodeURIComponent(csrfToken)}&user=DevAlice`,
    });
    assert.equal(replayConfirm.status, 403);

    const doneRes = await fetch(`${base}/hub/desktop/poll`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ poll_token: started.poll_token }),
    });
    assert.equal(doneRes.status, 200);
    const doneData = await doneRes.json();
    assert.equal(doneData.done, true);
    assert.match(doneData.token, /^[0-9a-f]{32}$/);
    assert.equal(doneData.you.name, 'DevAlice');
    assert.equal(doneData.play.name, 'DevAlice');
    assert.match(doneData.play.pass, /^[1-9][0-9]{0,11}\.[0-9a-f]{32}$/);
    assert.ok(!completeHtml.includes(doneData.token), 'raw session token must never appear in HTML');

    // Second poll MUST fail (single-use handoff wiped)
    const replayPoll = await fetch(`${base}/hub/desktop/poll`, {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify({ poll_token: started.poll_token }),
    });
    assert.equal(replayPoll.status, 404);

    // /hub/desktop/me requires Bearer and emits matching Protocol 29 name_pass
    const unauthMe = await fetch(`${base}/hub/desktop/me`);
    assert.equal(unauthMe.status, 401);
    const meRes = await fetch(`${base}/hub/desktop/me`, {
      headers: { Authorization: `Bearer ${doneData.token}` },
    });
    assert.equal(meRes.status, 200);
    const meData = await meRes.json();
    assert.equal(meData.you.name, 'DevAlice');
    assert.equal(meData.play.pass, devStack.makeNamePass('DevAlice', hub.gateSecret, Math.floor(fakeNow / 1000)));

    // 4. Native desktop Bearer /hub/ws + prod wire fields (who, online.n, t:who, here look) + rate limits
    const desktopWs = await openWs('/hub/ws', { Authorization: `Bearer ${doneData.token}` });
    await sleep(40);
    const welcome = desktopWs.msgs.find((m) => m.t === 'welcome');
    assert.equal(welcome.you.name, 'DevAlice');

    desktopWs.ws.send(JSON.stringify({ t: 'here', at: 'look', ping: 37 }));
    desktopWs.ws.send(JSON.stringify({ t: 'who' }));
    desktopWs.ws.send(JSON.stringify({ t: 'say', text: 'msg one' }));
    desktopWs.ws.send(JSON.stringify({ t: 'say', text: 'msg one' })); // 30s duplicate -> err:rate
    desktopWs.ws.send(JSON.stringify({ t: 'say', text: 'msg two' }));
    desktopWs.ws.send(JSON.stringify({ t: 'say', text: 'msg three' }));
    desktopWs.ws.send(JSON.stringify({ t: 'say', text: 'msg four over burst' })); // over burst 3 -> err:rate
    await sleep(60);

    const lineOne = desktopWs.msgs.find((m) => m.t === 'line' && m.text === 'msg one');
    assert.ok(lineOne && lineOne.who === 'DevAlice' && lineOne.name === 'DevAlice', 'line emits both who and name');
    assert.ok(
      desktopWs.msgs.some(
        (m) => m.t === 'who' && m.full === true && Array.isArray(m.rows) && m.rows.some((r) => r.name === 'DevAlice' && r.ping === 37)
      ),
      'emits prod t:who with row ping'
    );
    assert.ok(desktopWs.msgs.some((m) => m.t === 'online' && typeof m.n === 'number'), 'emits prod online.n');
    const rateErrors = desktopWs.msgs.filter((m) => m.t === 'err' && m.code === 'rate');
    assert.ok(rateErrors.length >= 2, `expected duplicate + burst rate errors, got ${rateErrors.length}`);

    // 5. /hub/desktop/logout revokes session and closes open /hub/ws socket
    const closedPromise = new Promise((resolve) => desktopWs.ws.once('close', (code) => resolve(code)));
    const logoutRes = await fetch(`${base}/hub/desktop/logout`, {
      method: 'POST',
      headers: { Authorization: `Bearer ${doneData.token}` },
    });
    assert.equal(logoutRes.status, 200);
    assert.equal(await closedPromise, 1000);
    const afterLogoutMe = await fetch(`${base}/hub/desktop/me`, {
      headers: { Authorization: `Bearer ${doneData.token}` },
    });
    assert.equal(afterLogoutMe.status, 401);

    // 6. Frame flood strikes close socket with 1008; /hub/desktop/start rate limits at 429
    const floodClose = new Promise((resolve) => spoof.ws.once('close', (code) => resolve(code)));
    for (let i = 0; i < 12; i++) {
      spoof.ws.send(JSON.stringify({ t: 'say', text: `spam ${i}` }));
    }
    assert.equal(await floodClose, 1008, 'repeated violations/frame flood must close socket 1008');

    // Burst=2 on /hub/desktop/start: 1 already spent, 2nd succeeds, 3rd gets 429
    const s2 = await fetch(`${base}/hub/desktop/start`, { method: 'POST' });
    assert.equal(s2.status, 200);
    const s3 = await fetch(`${base}/hub/desktop/start`, { method: 'POST' });
    assert.equal(s3.status, 429);

    forgedCookie.ws.close();
  } finally {
    hub.close();
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('#77 & #85 integration: chat_plus wiring, responsive mobile CSS, LAN origin handling, and zero XSS/forbidden terms', () => {
  const html = readClientFile('renderer/index.html');
  const styles = readClientFile('renderer/styles.css');
  const mapPickerCss = readClientFile('renderer/map_picker.css');
  const matchDetailCss = readClientFile('renderer/match_detail.css');
  const chatPlusCss = readClientFile('renderer/chat_plus.css');
  const chatPlusJs = readClientFile('renderer/chat_plus.js');
  const bridgeJs = readClientFile('renderer/platform_bridge.js');
  const devStackJs = readClientFile('scripts/dev_stack.js');

  // HTML hooks & viewport-fit=cover
  assert.ok(html.includes('viewport-fit=cover'), 'index.html viewport must include viewport-fit=cover');
  for (const id of [
    'id="btnMobilePlayers"',
    'id="mobileOnlineCount"',
    'id="mobileDrawerBackdrop"',
    'id="btnCloseMobileSidebar"',
    'id="historyPlayerFilterBar"',
    'id="btnToggleChatChime"',
    'id="btnChatJumpLatest"',
    'id="chatReplyBar"',
    'id="globalChatCharCount"',
    'id="roomChatCharCount"',
    'href="chat_plus.css"',
    'src="chat_plus.js"',
  ]) {
    assert.ok(html.includes(id), `index.html must include ${id}`);
  }

  // Responsive mobile media queries & safe-area + drawer + horizontal scroll chips
  assert.ok(styles.includes('@media (max-width: 960px)'), 'styles.css must define tablet/mobile <= 960px layout');
  assert.ok(styles.includes('@media (max-width: 640px)'), 'styles.css must define phone <= 640px layout');
  assert.ok(styles.includes('100dvh'), 'styles.css must use 100dvh for mobile viewport height');
  assert.ok(styles.includes('env(safe-area-inset-bottom'), 'styles.css must respect safe-area insets');
  assert.ok(styles.includes('.sidebar.drawer-open'), 'styles.css must style mobile slide-over players drawer');
  assert.ok(mapPickerCss.includes('@media (max-width: 960px)') && mapPickerCss.includes('overflow-x: auto'), 'map_picker.css must make filter chips horizontally scrollable on mobile');
  assert.ok(matchDetailCss.includes('.md-tbl-wrap') && matchDetailCss.includes('overflow-x: auto'), 'match_detail.css must allow horizontal scrolling on narrow tables');
  assert.ok(chatPlusCss.includes('@media (max-width: 640px)'), 'chat_plus.css must adapt popups cleanly on narrow phones');

  // LAN dev origin recognition & dev_stack loopback default LISTEN_HOST preservation
  assert.ok(bridgeJs.includes('172\\.(?:1[6-9]|2\\d|3[01])'), 'platform_bridge.js must recognize RFC1918 LAN dev origins');
  assert.ok(devStackJs.includes("process.env.ANTS_DEV_LISTEN_HOST || '127.0.0.1'"), 'dev_stack.js must default LISTEN_HOST to 127.0.0.1');
  assert.ok(devStackJs.includes("'/chat_plus.css'") && devStackJs.includes("'/chat_plus.js'"), 'dev_stack.js must serve chat_plus assets');

  // Zero XSS sinks, zero forbidden terms, zero legacy orange in new files
  const forbiddenRe = new RegExp(['m', 'i', 'c', 'r', 'o', 's', 'o', 'f', 't'].join(''), 'i');
  for (const [name, src] of [
    ['renderer/chat_plus.js', chatPlusJs],
    ['renderer/chat_plus.css', chatPlusCss],
  ]) {
    assert.ok(!forbiddenRe.test(src), `${name} must not contain forbidden brand string`);
  }
  assert.ok(!/\b(?:innerHTML|outerHTML|insertAdjacentHTML|document\.write)\b/.test(chatPlusJs), 'chat_plus.js must have zero XSS sinks');
  assert.ok(!/#db4b13/i.test(chatPlusCss), 'chat_plus.css must have zero legacy #db4b13 orange');
});

test('Section 26: Mobile long-press reveals out-of-flow actions, cancels on move/release, and consecutive messages retain author color', async () => {
  const vm = require('vm');
  const chatPlusSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'chat_plus.js'), 'utf8');
  const chatPlusCss = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'chat_plus.css'), 'utf8');

  // Out-of-flow absolute actions + no always-visible mobile actions
  assert.ok(chatPlusCss.includes('position: absolute;') && chatPlusCss.includes('right: 6px;'), 'chat-msg-actions must be out-of-flow absolute');
  assert.ok(!/\.chat-msg-actions\s*\{\s*opacity:\s*0\.88;/m.test(chatPlusCss), 'mobile CSS must not force chat-msg-actions always visible');
  assert.ok(chatPlusCss.includes('.chat-line-rich.is-actions-open .chat-msg-actions'), 'mobile CSS must reveal actions only on .is-actions-open');

  // Lightweight DOM harness with timers & event dispatch
  let nowMs = 10000;
  let nextTimerId = 1;
  const timers = new Map();
  const fakeSetTimeout = (fn, ms) => {
    const id = nextTimerId++;
    timers.set(id, { fn, at: nowMs + ms });
    return id;
  };
  const fakeClearTimeout = (id) => { timers.delete(id); };
  const advanceTime = (ms) => {
    nowMs += ms;
    for (const [id, entry] of [...timers.entries()]) {
      if (entry.at <= nowMs) {
        timers.delete(id);
        entry.fn();
      }
    }
  };

  function makeEl(tag) {
    const listeners = {};
    const cls = new Set();
    const attrs = {};
    const node = {
      tagName: String(tag || 'div').toUpperCase(),
      nodeType: 1,
      children: [],
      childNodes: [],
      parentNode: null,
      dataset: {},
      style: {},
      textContent: '',
      type: '',
      title: '',
      get className() { return [...cls].join(' '); },
      set className(v) {
        cls.clear();
        String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c));
      },
      classList: {
        add: (...names) => names.forEach((n) => cls.add(n)),
        remove: (...names) => names.forEach((n) => cls.delete(n)),
        contains: (n) => cls.has(n),
        toggle: (n, force) => (force === undefined ? (cls.has(n) ? cls.delete(n) : cls.add(n)) : (force ? cls.add(n) : cls.delete(n))),
      },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => attrs[k] ?? null,
      appendChild: (c) => {
        if (!c) return c;
        c.parentNode = node;
        node.childNodes.push(c);
        if (c.nodeType === 1) node.children.push(c);
        return c;
      },
      get firstChild() { return node.childNodes[0] || null; },
      removeChild: (c) => {
        const i = node.childNodes.indexOf(c);
        if (i >= 0) node.childNodes.splice(i, 1);
        const j = node.children.indexOf(c);
        if (j >= 0) node.children.splice(j, 1);
        if (c) c.parentNode = null;
        return c;
      },
      contains: (target) => {
        let cur = target;
        while (cur) {
          if (cur === node) return true;
          cur = cur.parentNode;
        }
        return false;
      },
      closest: (sel) => {
        const parts = String(sel || '').split(',').map((s) => s.trim().toLowerCase());
        let cur = node;
        while (cur) {
          for (const p of parts) {
            if (p.startsWith('.') && cur.classList && cur.classList.contains(p.slice(1))) return cur;
            if (!p.startsWith('.') && cur.tagName && cur.tagName.toLowerCase() === p) return cur;
          }
          cur = cur.parentNode;
        }
        return null;
      },
      addEventListener: (ev, fn) => {
        if (!listeners[ev]) listeners[ev] = [];
        listeners[ev].push(fn);
      },
      dispatch: (evName, evObj = {}) => {
        const e = { target: node, stopPropagation() { e._stopped = true; }, preventDefault() { e._prevented = true; }, ...evObj };
        for (const fn of listeners[evName] || []) fn(e);
        return e;
      },
    };
    return node;
  }

  const docListeners = {};
  const fakeDoc = {
    createElement: (t) => makeEl(t),
    createTextNode: (t) => ({ nodeType: 3, textContent: String(t), parentNode: null }),
    addEventListener: (ev, fn) => {
      if (!docListeners[ev]) docListeners[ev] = [];
      docListeners[ev].push(fn);
    },
    dispatchDoc: (evName, evObj = {}) => {
      for (const fn of docListeners[evName] || []) fn(evObj);
    },
  };

  let vibrated = 0;
  const sandbox = {
    window: {},
    document: fakeDoc,
    navigator: { vibrate: (ms) => { vibrated = ms; } },
    Date: { now: () => nowMs },
    setTimeout: fakeSetTimeout,
    clearTimeout: fakeClearTimeout,
    localStorage: { getItem: () => null, setItem: () => {} },
    console,
  };
  sandbox.self = sandbox.window;
  vm.runInNewContext(chatPlusSrc, sandbox);
  const ctrl = sandbox.window.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: 'Tester', role: 'none', authenticated: true }),
    getLobbyInfo: () => ({ inLobby: false }),
  });

  const findClass = (rootNode, name, out = []) => {
    if (rootNode.classList && rootNode.classList.contains(name)) out.push(rootNode);
    for (const c of rootNode.children || []) findClass(c, name, out);
    return out;
  };

  // Consecutive messages from same author within 2 min MUST keep colored author button & role badge
  const line1 = { id: 101, ts: '12:01', tsMs: 1000, author: 'Alice', kind: 'gold', role: 'admin', text: 'First line' };
  const line2 = { id: 102, ts: '12:01', tsMs: 2000, author: 'Alice', kind: 'gold', role: 'admin', text: 'Second line' };
  const row1 = ctrl.renderMessageRow(line1, null, { channel: 'global', knownNames: [] });
  const row2 = ctrl.renderMessageRow(line2, line1, { channel: 'global', knownNames: [] });

  assert.equal(row2.classList.contains('is-grouped'), true, 'consecutive message keeps compact is-grouped class');
  const row2Author = findClass(row2, 'chat-author')[0];
  assert.ok(row2Author, 'consecutive message must still render colored .chat-author');
  assert.equal(row2Author.classList.contains('gold'), true, 'consecutive message author must retain gold color class');
  assert.equal(findClass(row1, 'admin').length, 0, 'admin message must not render inline ADMIN badge');
  assert.equal(findClass(row2, 'admin').length, 0, 'consecutive admin message must not render inline ADMIN badge');

  const modLine1 = { id: 103, ts: '12:02', tsMs: 3000, author: 'Bob', kind: 'gold', role: 'mod', text: 'Mod first' };
  const modLine2 = { id: 104, ts: '12:02', tsMs: 4000, author: 'Bob', kind: 'gold', role: 'mod', text: 'Mod second' };
  const modRow2 = ctrl.renderMessageRow(modLine2, modLine1, { channel: 'global', knownNames: [] });
  assert.equal(findClass(modRow2, 'mod').length, 1, 'consecutive mod message must retain MOD badge');

  // Long-press 400ms opens actions; >10px move cancels; Escape dismisses
  row1.dispatch('pointerdown', { isPrimary: true, button: 0, clientX: 50, clientY: 50, target: row1 });
  advanceTime(130);
  assert.equal(row1.classList.contains('is-long-pressing'), true, '120ms hold shows subtle press feedback');
  row1.dispatch('pointermove', { clientX: 65, clientY: 50 }); // 15px > 10px tolerance
  assert.equal(row1.classList.contains('is-long-pressing'), false, '>10px move cancels press feedback');
  advanceTime(400);
  assert.equal(row1.classList.contains('is-actions-open'), false, '>10px move cancels long-press open');

  // Clean 400ms hold opens actions + vibrates + suppresses immediate synthetic click
  row1.dispatch('pointerdown', { isPrimary: true, button: 0, clientX: 50, clientY: 50, target: row1 });
  advanceTime(400);
  assert.equal(row1.classList.contains('is-actions-open'), true, '400ms hold reveals actions');
  assert.equal(vibrated, 12, 'long-press triggers optional 12ms vibration');
  const liftClick = row1.dispatch('click', { target: row1 });
  assert.equal(liftClick._prevented, true, 'synthetic lift click within 350ms is suppressed');

  // Outside tap dismisses open actions
  fakeDoc.dispatchDoc('pointerdown', { target: row2 });
  assert.equal(row1.classList.contains('is-actions-open'), false, 'outside tap dismisses open actions');

  // Escape dismisses open actions
  row1.dispatch('pointerdown', { isPrimary: true, button: 0, clientX: 20, clientY: 20, target: row1 });
  advanceTime(400);
  assert.equal(row1.classList.contains('is-actions-open'), true);
  fakeDoc.dispatchDoc('keydown', { key: 'Escape' });
  assert.equal(row1.classList.contains('is-actions-open'), false, 'Escape dismisses open actions');
});

test('Section 26: chat_talk.js 61-icon golden-glass pack + voice-to-text mount, ASCII room limit, and mic hiding', () => {
  const talk = require(path.join(CLIENT_DIR, 'renderer', 'chat_talk.js'));
  const tab = talk.table();
  assert.equal(tab.all.length, 61, 'chat_talk must carry all 61 custom Nano Banana golden-glass emojis');
  assert.equal(tab.groups.length, 3, 'chat_talk must have 3 golden-glass emoji categories (ants, reactions, hype)');

  const antResults = talk.search(tab, 'ant');
  assert.ok(antResults.some((e) => e.id === 'ant') && antResults.some((e) => e.id === 'thiefant'), 'keyword search finds all ant-class golden-glass emojis');

  // Room chat ASCII-only speak strips non-ASCII and respects 100-char limit
  const spoken = talk.speak('hi', 'hello \u{1F41C} world <script>', '', 100, true);
  assert.equal(spoken.value, 'hi hello world script', 'ASCII-only room voice strips non-ASCII & angle brackets');

  // Mic recognition gate: Web SpeechRecognition enabled on secure web contexts; Electron skips keyless Chromium SpeechRecognition and uses native OS dictation guidance (#464)
  function FakeRec() {}
  assert.equal(talk.recognition({ isSecureContext: true, SpeechRecognition: FakeRec, location: { protocol: 'https:' }, navigator: { userAgent: 'Chrome/130' } }), FakeRec);
  assert.equal(talk.recognition({ isSecureContext: false, SpeechRecognition: FakeRec, location: { protocol: 'http:' } }), null);
  assert.equal(talk.recognition({ isSecureContext: true, SpeechRecognition: FakeRec, location: { protocol: 'file:' }, navigator: { userAgent: 'Mozilla/5.0 Electron/45.0' } }), null);
  assert.ok(talk.nativeDictationHint({ isSecureContext: true, location: { protocol: 'file:' }, navigator: { userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64) Electron/45.0' } }));
  assert.equal(talk.recognition({ isSecureContext: true, location: { protocol: 'https:' } }), null);

  // Mount order check: global gets [Emoji, Mic] before Send; room gets [Mic] only before Send
  function makeSimpleEl(tag) {
    const cls = new Set();
    const attrs = {};
    const n = {
      tagName: String(tag || 'div').toUpperCase(),
      children: [],
      parentNode: null,
      hidden: false,
      disabled: false,
      value: '',
      textContent: '',
      type: '',
      style: {},
      get className() { return [...cls].join(' '); },
      set className(v) { cls.clear(); String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c)); },
      classList: {
        add: (c) => cls.add(c),
        remove: (c) => cls.delete(c),
        contains: (c) => cls.has(c),
      },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => attrs[k] ?? null,
      appendChild: (c) => { c.parentNode = n; n.children.push(c); return c; },
      insertBefore: (c, ref) => {
        c.parentNode = n;
        const idx = ref ? n.children.indexOf(ref) : -1;
        if (idx === -1) n.children.push(c);
        else n.children.splice(idx, 0, c);
        return c;
      },
      contains: () => false,
      addEventListener: () => {},
      getBoundingClientRect: () => ({ top: 500, left: 0, width: 400 }),
    };
    return n;
  }
  const fakeDoc = {
    createElement: (t) => makeSimpleEl(t),
    createElementNS: (_ns, t) => makeSimpleEl(t),
    addEventListener: () => {},
    documentElement: makeSimpleEl('html'),
  };
  const fakeWin = {
    isSecureContext: true,
    SpeechRecognition: FakeRec,
    location: { protocol: 'https:' },
    navigator: { userAgent: 'Chrome/130', language: 'en-US' },
    addEventListener: () => {},
    innerWidth: 1280,
    innerHeight: 800,
  };

  const gForm = makeSimpleEl('form');
  const gInput = makeSimpleEl('input');
  const gSend = makeSimpleEl('button'); gSend.type = 'submit';
  gForm.appendChild(gInput); gForm.appendChild(gSend);
  const gMount = talk.mount({ doc: fakeDoc, win: fakeWin, dock: { root: gForm, field: gInput }, send: gSend, limit: 300, emoji: true });
  assert.ok(gMount.emoji && gMount.mic, 'global chat mounts both emoji and mic');
  assert.ok(gForm.children.indexOf(gMount.root) < gForm.children.indexOf(gSend), 'tools insert before Send button');

  const rForm = makeSimpleEl('form');
  const rInput = makeSimpleEl('input');
  const rSend = makeSimpleEl('button'); rSend.type = 'submit';
  rForm.appendChild(rInput); rForm.appendChild(rSend);
  const rMount = talk.mount({ doc: fakeDoc, win: fakeWin, dock: { root: rForm, field: rInput }, send: rSend, limit: 100, emoji: true, reactions: false, pickId: 'gt-pick-room', asciiOnly: true });
  assert.ok(rMount.emoji && rMount.mic, 'room chat mounts both unified emoji picker (#478) and mic when SpeechRecognition is available');
  assert.equal(rMount.pick.id, 'gt-pick-room');
  assert.equal(rMount.react({ onPick() {} }), false, 'room chat picker is composer-only (not a global reaction host)');
});

test('Issue #71: canDeleteChatMessage role hierarchy, subtle two-step delete button, and app.js wiring', () => {
  const vm = require('vm');
  const chatPlusSrc = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'chat_plus.js'), 'utf8');
  const chatPlusCss = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'chat_plus.css'), 'utf8');
  const appJs = fs.readFileSync(path.join(CLIENT_DIR, 'renderer', 'app.js'), 'utf8');

  // Permission matrix
  const userLine = { id: 10, author: 'Alice', k: 'k_alice', role: 'none', text: 'hello' };
  const modLine = { id: 11, author: 'Molly', k: 'k_molly', role: 'mod', text: 'mod note' };
  const adminLine = { id: 12, author: 'Adam', k: 'k_adam', role: 'admin', text: 'admin note' };
  const sysLine = { id: 13, author: 'System', kind: 'sys', text: 'server msg' };
  const whisperLine = { id: 14, author: 'Alice', kind: 'whisper', role: 'none', text: 'psst' };

  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: false, role: 'admin', k: 'k_adam' }), false);
  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: true, role: 'none', k: 'k_alice' }), false);
  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: true, role: 'none', k: 'k_bob' }), false);
  assert.equal(chatPlus.canDeleteChatMessage(sysLine, { authenticated: true, role: 'admin', k: 'k_adam' }), false);
  assert.equal(chatPlus.canDeleteChatMessage(whisperLine, { authenticated: true, role: 'admin', k: 'k_adam' }), false);
  assert.equal(chatPlus.canDeleteChatMessage({ id: 0, author: 'Alice', role: 'none' }, { authenticated: true, role: 'admin', k: 'k_adam' }), false);

  // Mod: can delete regular user and own messages, not peer mod or admin
  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: true, role: 'mod', k: 'k_molly' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(modLine, { authenticated: true, role: 'mod', k: 'k_molly' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(modLine, { authenticated: true, role: 'mod', k: 'k_other_mod' }), false);
  assert.equal(chatPlus.canDeleteChatMessage(adminLine, { authenticated: true, role: 'mod', k: 'k_molly' }), false);

  // Admin: can delete regular user, mod, and own messages, not peer admin
  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: true, role: 'admin', k: 'k_adam' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(modLine, { authenticated: true, role: 'admin', k: 'k_adam' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(adminLine, { authenticated: true, role: 'admin', k: 'k_adam' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(adminLine, { authenticated: true, role: 'admin', k: 'k_ada' }), false);

  // Owner: can delete regular user, mod, and admin messages
  assert.equal(chatPlus.canDeleteChatMessage(userLine, { authenticated: true, role: 'owner', k: 'k_owner' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(modLine, { authenticated: true, role: 'owner', k: 'k_owner' }), true);
  assert.equal(chatPlus.canDeleteChatMessage(adminLine, { authenticated: true, role: 'owner', k: 'k_owner' }), true);

  // Context menu includes delete-message only with valid lineId and eligible staff
  const flatItems = (sections) => sections.flatMap((s) => s.items || []);
  const adminActions = flatItems(chatPlus.buildPlayerContextActions(
    { name: 'Alice', role: 'none', lineId: 10, k: 'k_alice' },
    { selfName: 'Adam', selfRole: 'admin', selfK: 'k_adam', authenticated: true, inLobby: false }
  ));
  assert.ok(adminActions.some((a) => a.id === 'delete-message' && a.danger === true), 'admin context menu gets delete-message');

  const selfAdminActions = flatItems(chatPlus.buildPlayerContextActions(
    { name: 'Adam', role: 'admin', lineId: 12, k: 'k_adam' },
    { selfName: 'Adam', selfRole: 'admin', selfK: 'k_adam', authenticated: true, inLobby: false }
  ));
  assert.ok(selfAdminActions.some((a) => a.id === 'delete-message'), 'admin can delete own line from context menu');

  const userActions = flatItems(chatPlus.buildPlayerContextActions(
    { name: 'Alice', role: 'none', lineId: 10, k: 'k_alice' },
    { selfName: 'Bob', selfRole: 'none', selfK: 'k_bob', authenticated: true, inLobby: false }
  ));
  assert.ok(!userActions.some((a) => a.id === 'delete-message'), 'regular user never gets delete-message');

  // Lightweight DOM harness for button visibility, two-step confirmation, auto-revert, and onLineDeleted
  let nowMs = 50000;
  let nextTimerId = 1;
  const timers = new Map();
  const fakeSetTimeout = (fn, ms) => {
    const id = nextTimerId++;
    timers.set(id, { fn, at: nowMs + ms });
    return id;
  };
  const fakeClearTimeout = (id) => { timers.delete(id); };
  const advanceTime = (ms) => {
    nowMs += ms;
    for (const [id, entry] of [...timers.entries()]) {
      if (entry.at <= nowMs) {
        timers.delete(id);
        entry.fn();
      }
    }
  };
  function makeEl(tag) {
    const listeners = {};
    const cls = new Set();
    const attrs = {};
    const node = {
      tagName: String(tag || 'div').toUpperCase(),
      nodeType: 1,
      children: [],
      childNodes: [],
      parentNode: null,
      dataset: {},
      style: {},
      textContent: '',
      type: '',
      title: '',
      hidden: false,
      disabled: false,
      get className() { return [...cls].join(' '); },
      set className(v) { cls.clear(); String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c)); },
      classList: {
        add: (...names) => names.forEach((n) => cls.add(n)),
        remove: (...names) => names.forEach((n) => cls.delete(n)),
        contains: (n) => cls.has(n),
        toggle: (n, force) => (force === undefined ? (cls.has(n) ? cls.delete(n) : cls.add(n)) : (force ? cls.add(n) : cls.delete(n))),
      },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => attrs[k] ?? null,
      appendChild: (c) => {
        if (!c) return c;
        c.parentNode = node;
        node.childNodes.push(c);
        if (c.nodeType === 1) node.children.push(c);
        return c;
      },
      get firstChild() { return node.childNodes[0] || null; },
      removeChild: (c) => {
        const i = node.childNodes.indexOf(c);
        if (i >= 0) node.childNodes.splice(i, 1);
        const j = node.children.indexOf(c);
        if (j >= 0) node.children.splice(j, 1);
        if (c) c.parentNode = null;
        return c;
      },
      contains: (target) => {
        let cur = target;
        while (cur) { if (cur === node) return true; cur = cur.parentNode; }
        return false;
      },
      closest: (sel) => {
        const parts = String(sel || '').split(',').map((s) => s.trim().toLowerCase());
        let cur = node;
        while (cur) {
          for (const p of parts) {
            if (p.startsWith('.') && cur.classList && cur.classList.contains(p.slice(1))) return cur;
            if (!p.startsWith('.') && cur.tagName && cur.tagName.toLowerCase() === p) return cur;
          }
          cur = cur.parentNode;
        }
        return null;
      },
      addEventListener: (ev, fn) => { (listeners[ev] ||= []).push(fn); },
      dispatch: (evName, evObj = {}) => {
        const e = { target: node, stopPropagation() { e._stopped = true; }, preventDefault() { e._prevented = true; }, ...evObj };
        for (const fn of listeners[evName] || []) fn(e);
        return e;
      },
    };
    return node;
  }
  const replyBar = makeEl('div');
  replyBar.classList.add('hidden');
  const replyAuthor = makeEl('span');
  const replyText = makeEl('span');
  const docListeners = {};
  const fakeDoc = {
    createElement: (t) => makeEl(t),
    createTextNode: (t) => ({ nodeType: 3, textContent: String(t), parentNode: null }),
    getElementById: (id) => ({ chatReplyBar: replyBar, chatReplyAuthor: replyAuthor, chatReplyText: replyText }[id] || null),
    addEventListener: (ev, fn) => { (docListeners[ev] ||= []).push(fn); },
    dispatchDoc: (evName, evObj = {}) => { for (const fn of docListeners[evName] || []) fn(evObj); },
  };
  const findClass = (rootNode, name, out = []) => {
    if (rootNode.classList && rootNode.classList.contains(name)) out.push(rootNode);
    for (const c of rootNode.children || []) findClass(c, name, out);
    return out;
  };

  const sandbox = {
    window: {},
    document: fakeDoc,
    navigator: {},
    Date: { now: () => nowMs },
    setTimeout: fakeSetTimeout,
    clearTimeout: fakeClearTimeout,
    localStorage: { getItem: () => null, setItem: () => {} },
    console,
  };
  sandbox.self = sandbox.window;
  vm.runInNewContext(chatPlusSrc, sandbox);

  let currentSelf = { name: 'Bob', role: 'none', k: 'k_bob', authenticated: true };
  const requestedDeletes = [];
  const ctrl = sandbox.window.AntsChatPlus.createChatPlusController({
    replyBarEl: replyBar,
    replyAuthorEl: replyAuthor,
    replyTextEl: replyText,
    getSelfInfo: () => currentSelf,
    getLobbyInfo: () => ({ inLobby: false }),
    getImageDeleteMode: (l) => (l && l.img && currentSelf.authenticated && currentSelf.role !== 'none' ? 'mod' : null),
    requestDeleteMessage: (line) => { requestedDeletes.push(line.id); },
  });

  // Regular user & guest see zero delete buttons
  const userRow = ctrl.renderMessageRow(userLine, null, { channel: 'global', knownNames: [] });
  assert.equal(findClass(userRow, 'chat-msg-del-btn').length, 0, 'regular user must not see delete button');
  currentSelf = { name: '', role: 'none', k: '', authenticated: false };
  const guestRow = ctrl.renderMessageRow(userLine, null, { channel: 'global', knownNames: [] });
  assert.equal(findClass(guestRow, 'chat-msg-del-btn').length, 0, 'guest must not see delete button');

  // Admin sees subtle delete button on regular user & mod lines, not on peer admin or system lines
  currentSelf = { name: 'Adam', role: 'admin', k: 'k_adam', authenticated: true };
  const adminRowOnUser = ctrl.renderMessageRow(userLine, null, { channel: 'global', knownNames: [] });
  const delBtns = findClass(adminRowOnUser, 'chat-msg-del-btn');
  assert.equal(delBtns.length, 1, 'admin sees single delete button on regular user message');
  const delBtn = delBtns[0];
  assert.equal(delBtn.dataset.action, 'delete-message');
  assert.equal(delBtn.getAttribute('onclick'), null, 'must never attach inline onclick');

  const peerAdminLine = { id: 15, author: 'Ada', k: 'k_ada', role: 'admin', text: 'peer admin' };
  const adminRowOnPeer = ctrl.renderMessageRow(peerAdminLine, null, { channel: 'global', knownNames: [] });
  assert.equal(findClass(adminRowOnPeer, 'chat-msg-del-btn').length, 0, 'admin must not see delete button on peer admin line');

  // Image line keeps its single dedicated image delete button (no duplicate .chat-msg-del-btn)
  const imgLine = { id: 16, author: 'Alice', k: 'k_alice', role: 'none', img: 'deadbeef.webp', text: '' };
  const imgRow = ctrl.renderMessageRow(imgLine, null, { channel: 'global', knownNames: [] });
  assert.equal(findClass(imgRow, 'chat-msg-del-btn').length, 0, 'image message must not render duplicate text delete button');
  assert.equal(findClass(imgRow, 'is-danger').length, 1, 'image message retains single danger delete button');

  // Two-step confirmation: 1st click arms; 4s auto-reverts; 2nd click dispatches delete
  delBtn.dispatch('click', { target: delBtn });
  assert.equal(requestedDeletes.length, 0, 'first click must arm confirmation without deleting');
  assert.equal(delBtn.classList.contains('is-confirming'), true);
  assert.equal(delBtn.textContent, 'Delete?');
  assert.equal(adminRowOnUser.classList.contains('is-delete-confirming'), true);

  advanceTime(4000);
  assert.equal(delBtn.classList.contains('is-confirming'), false, 'confirmation auto-reverts after 4s');
  assert.equal(adminRowOnUser.classList.contains('is-delete-confirming'), false);

  delBtn.dispatch('click', { target: delBtn });
  assert.equal(delBtn.classList.contains('is-confirming'), true);
  delBtn.dispatch('click', { target: delBtn });
  assert.deepEqual(requestedDeletes, [10], 'second click dispatches requestDeleteMessage');
  assert.equal(delBtn.disabled, true, 'button disables while delete is in flight');

  // onLineDeleted clears active reply targeting deleted line
  ctrl.setActiveReply(userLine, 'global');
  assert.equal(replyBar.classList.contains('hidden'), false);
  ctrl.onLineDeleted(10);
  assert.equal(replyBar.classList.contains('hidden'), true, 'onLineDeleted clears active reply to deleted message');

  // CSS & app.js wiring invariants
  assert.ok(chatPlusCss.includes('.chat-msg-del-btn.is-confirming'), 'chat_plus.css must style confirming delete button');
  assert.ok(appJs.includes('requestDeleteMessage'), 'app.js must wire requestDeleteMessage into chatPlusCtrl');
  assert.ok(appJs.includes('chatPlusCtrl.onLineDeleted'), 'app.js must notify chatPlusCtrl on live del frames');
  assert.ok(appJs.includes('modPrivChanged'), 'app.js must re-render chat when Discord role arrives via you frame');
});

test('Issue #71: dev_stack /hub/ws live delete permissions, broadcast, and persistence across reconnect', async () => {
  const hub = devStack.createDevHub({
    roles: { AdminOne: 'admin', ModOne: 'mod' },
  });

  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;
  const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

  const openSockets = [];
  const openWs = (user = null) => new Promise((resolve, reject) => {
    const headers = user ? { Authorization: `Bearer ${hub.issueSessionToken(user)}` } : {};
    const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, { headers });
    openSockets.push(ws);
    const msgs = [];
    ws.on('message', (d) => {
      try { msgs.push(JSON.parse(d.toString('utf8'))); } catch (_) {}
    });
    ws.once('open', () => resolve({ ws, msgs }));
    ws.once('error', reject);
  });

  try {
    const guest = await openWs(null);
    const user = await openWs('PlayerOne');
    const mod = await openWs('ModOne');
    const admin = await openWs('AdminOne');
    await sleep(40);

    user.ws.send(JSON.stringify({ t: 'say', text: 'user lobby msg' }));
    admin.ws.send(JSON.stringify({ t: 'say', text: 'admin lobby msg' }));
    await sleep(40);

    const userMsg = user.msgs.find((m) => m.t === 'line' && m.text === 'user lobby msg');
    const adminMsg = admin.msgs.find((m) => m.t === 'line' && m.text === 'admin lobby msg');
    assert.ok(userMsg && adminMsg, 'messages must be broadcast with ids');

    // Guest -> err login; regular user -> err power; mod deleting admin line -> err power
    guest.ws.send(JSON.stringify({ t: 'del', id: userMsg.id }));
    user.ws.send(JSON.stringify({ t: 'del', id: userMsg.id }));
    mod.ws.send(JSON.stringify({ t: 'del', id: adminMsg.id }));
    await sleep(40);

    assert.ok(guest.msgs.some((m) => m.t === 'err' && m.code === 'login'), 'guest delete rejected with login');
    assert.ok(user.msgs.some((m) => m.t === 'err' && m.code === 'power'), 'regular user delete rejected with power');
    assert.ok(mod.msgs.some((m) => m.t === 'err' && m.code === 'power'), 'mod cannot delete admin line');

    // Admin deletes user message via structured {t:'del', id} -> live del broadcast to all peers
    admin.ws.send(JSON.stringify({ t: 'del', id: userMsg.id }));
    await sleep(40);
    for (const peer of [guest, user, mod, admin]) {
      assert.ok(peer.msgs.some((m) => m.t === 'del' && m.id === userMsg.id), 'all connected peers must receive live del event');
    }

    // Repeat delete -> err bad
    admin.ws.send(JSON.stringify({ t: 'del', id: userMsg.id }));
    await sleep(30);
    assert.ok(admin.msgs.some((m) => m.t === 'err' && m.code === 'bad'), 'repeat delete must fail with bad');

    // Reconnecting client never sees deleted line in welcome.history
    const late = await openWs(null);
    await sleep(40);
    const lateWelcome = late.msgs.find((m) => m.t === 'welcome');
    assert.ok(!lateWelcome.history.some((h) => h.id === userMsg.id), 'deleted message must not reappear in history');
    assert.ok(lateWelcome.history.some((h) => h.id === adminMsg.id), 'non-deleted message must remain in history');
  } finally {
    for (const ws of openSockets) {
      try { ws.terminate(); } catch (_) {}
    }
    hub.close();
    if (typeof srv.closeAllConnections === 'function') srv.closeAllConnections();
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('#102 Discord public #channel pills, allowlisted URL matching, and # autocomplete', () => {
  const guild = '111111111111111111';
  const cfg = chatPlus.normalizeDiscordChannels({
    guild,
    list: [
      { name: 'bug-report', id: '200000000000000002' },
      { name: 'whats-new', id: '200000000000000001' },
      { name: 'feature-request', id: '200000000000000003' },
      { name: 'bad slug!', id: 'not-a-snowflake' },
    ],
  });
  assert.equal(cfg.guild, guild);
  assert.equal(cfg.list.length, 3, 'invalid channel entries must be dropped');

  // # autocomplete detection
  assert.deepEqual(chatPlus.detectAutocompleteContext('check #bug', 10, 'none'), {
    kind: 'channel',
    query: 'bug',
    replaceStart: 6,
    replaceEnd: 10,
  });
  assert.equal(chatPlus.detectAutocompleteContext('foo#bar', 7, 'none'), null, 'mid-word # must not trigger channel autocomplete');

  const cand = chatPlus.matchChannelCandidates('fe', cfg);
  assert.deepEqual(cand.map((c) => c.name), ['feature-request']);

  // Tokenize allowlisted #channel + allowlisted Discord URL; reject unknown #channel & non-allowlisted guild URL
  const segs = chatPlus.tokenizeMessageText(
    'Post in #bug-report or #staff-secret and check https://discord.com/channels/111111111111111111/200000000000000001 and https://discord.com/channels/999999999999999999/200000000000000001',
    [],
    '',
    cfg
  );
  const pills = segs.filter((s) => s.type === 'discord-channel');
  assert.deepEqual(
    pills.map((p) => ({ name: p.name, href: p.href })),
    [
      { name: 'bug-report', href: 'https://discord.com/channels/111111111111111111/200000000000000002' },
      { name: 'whats-new', href: 'https://discord.com/channels/111111111111111111/200000000000000001' },
    ]
  );
  assert.ok(!pills.some((p) => p.name === 'staff-secret'), 'non-allowlisted #channel must stay plain text');
});

test('#95 & #107 client platform formatter, guest menu actions, and wiring checks', () => {
  assert.equal(chatPlus.formatClientPlatform('web'), 'Web');
  assert.equal(chatPlus.formatClientPlatform('web-mobile'), 'Web (Mobile)');
  assert.equal(chatPlus.formatClientPlatform('electron-windows', '1.2.3'), 'Desktop (Windows v1.2.3)');
  assert.equal(chatPlus.formatClientPlatform('electron-macos', '1.2.3'), 'Desktop (macOS v1.2.3)');
  assert.equal(chatPlus.formatClientPlatform('electron-linux'), 'Desktop (Linux)');
  assert.equal(chatPlus.formatClientPlatform('evil-os'), '');

  // Without an authenticated viewer, a cached admin role grants no powers.
  const guestMenuInLobby = chatPlus
    .buildPlayerContextActions(
      { name: 'GuestFox (Guest)', isGuest: true, guestHandle: 'g4' },
      { selfName: 'Alice', selfRole: 'admin', inLobby: true, lobbyRoomCode: 'room-7' }
    )
    .flatMap((s) => s.items.map((i) => i.id));
  assert.deepEqual(guestMenuInLobby, ['invite', 'copy']);

  const chatPlusSrc = readClientFile('renderer/chat_plus.js');
  assert.ok(chatPlusSrc.includes('chat-react-more-btn') && chatPlusSrc.includes('openReaction') && !chatPlusSrc.includes('openFullReactEmojiPicker'), '#105 expanded reaction picker wired to the one unified picker (#363)');
  assert.ok(chatPlusSrc.includes('player-ctx-client'), '#95 Admin/Mod-only client platform header wired');

  const appSrc = readClientFile('renderer/app.js');
  assert.ok(appSrc.includes('wsReconnecting') && appSrc.includes('nudgeIfOverdue'), '#107 transient reconnect state + background-tab nudge wired');
  assert.ok(appSrc.includes('showLobbyInviteToast') && appSrc.includes('buildClientHelloPayload'), '#107 invite toast + #95 client hello wired');
});

test('#105, #107, #95 live dev_stack.js /hub/ws: expanded emojis, guest invite whispers, and Admin/Mod-only client platform', async () => {
  const hub = devStack.createDevHub({ roles: { AdminOne: 'admin' } });
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const { port } = srv.address();

  const openSockets = [];
  const openWs = async (user) => {
    const msgs = [];
    const headers = user ? { Authorization: `Bearer ${hub.issueSessionToken(user)}` } : {};
    const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, { headers });
    openSockets.push(ws);
    ws.on('message', (d) => {
      try { msgs.push(JSON.parse(String(d))); } catch (_e) {}
    });
    await new Promise((resolve, reject) => {
      ws.once('open', resolve);
      ws.once('error', reject);
    });
    const waitFor = (pred, timeoutMs = 2000) =>
      new Promise((resolve, reject) => {
        const hit = msgs.find(pred);
        if (hit) return resolve(hit);
        const timer = setTimeout(() => reject(new Error('timeout waiting for WS frame')), timeoutMs);
        const onMsg = () => {
          const found = msgs.find(pred);
          if (found) {
            clearTimeout(timer);
            ws.off('message', onMsg);
            resolve(found);
          }
        };
        ws.on('message', onMsg);
      });
    return { ws, msgs, waitFor };
  };

  try {
    const admin = await openWs('AdminOne');
    const alice = await openWs('AliceTwo');
    const guest = await openWs('');

    await Promise.all([
      admin.waitFor((m) => m.t === 'welcome'),
      alice.waitFor((m) => m.t === 'welcome'),
      guest.waitFor((m) => m.t === 'welcome'),
    ]);

    // #95 report platforms for alice & guest
    alice.ws.send(JSON.stringify({ t: 'client', platform: 'electron-windows', version: '1.2.3' }));
    guest.ws.send(JSON.stringify({ t: 'client', platform: 'web-mobile', guestName: 'GuestFox' }));
    const guestFrame = await guest.waitFor((m) => m.t === 'guest');
    assert.ok(guestFrame.h && guestFrame.h.startsWith('g'));

    // Request fresh `who`: admin sees client metadata; alice & guest NEVER do
    admin.msgs.length = 0;
    alice.msgs.length = 0;
    guest.msgs.length = 0;
    admin.ws.send(JSON.stringify({ t: 'who' }));
    alice.ws.send(JSON.stringify({ t: 'who' }));
    guest.ws.send(JSON.stringify({ t: 'who' }));
    const [adminWho, aliceWho, guestWho] = await Promise.all([
      admin.waitFor((m) => m.t === 'who'),
      alice.waitFor((m) => m.t === 'who'),
      guest.waitFor((m) => m.t === 'who'),
    ]);
    const adminAliceRow = adminWho.rows.find((r) => r.name === 'AliceTwo');
    assert.equal(adminAliceRow.client, 'electron-windows');
    assert.equal(adminAliceRow.client_ver, '1.2.3');
    const adminGuestRow = adminWho.rows.find((r) => r.guest === true);
    assert.ok(adminGuestRow, 'admin who must include individual guest row');
    assert.equal(adminGuestRow.client, 'web-mobile');
    for (const pubWho of [aliceWho, guestWho]) {
      for (const r of pubWho.rows) {
        assert.equal(r.client, undefined);
        assert.equal(r.client_ver, undefined);
      }
    }

    // #105 expanded emoji reaction beyond old 6-emoji cap
    alice.ws.send(JSON.stringify({ t: 'say', text: 'rocket reaction test' }));
    const lineMsg = await guest.waitFor((m) => m.t === 'line' && m.text === 'rocket reaction test');
    alice.ws.send(JSON.stringify({ t: 'react', id: lineMsg.id, emoji: '\u{1F680}' }));
    const reactMsg = await guest.waitFor((m) => m.t === 'react' && m.id === lineMsg.id);
    assert.deepEqual(reactMsg.reactions['\u{1F680}'], ['AliceTwo']);

    // #107 guest Lobby Invite whisper
    alice.ws.send(JSON.stringify({ t: 'whisper', toGuest: guestFrame.h, text: 'Join room-8!', inviteCode: 'room-8' }));
    const gWhisper = await guest.waitFor((m) => m.t === 'whisper' && m.inviteCode === 'room-8');
    assert.equal(gWhisper.from, 'AliceTwo');
    assert.equal(gWhisper.toGuest, guestFrame.h);

    const token = chatPlus.resolveModerationTargetToken({ guest: true, guestHandle: guestFrame.h });
    const say = (peer, text) => peer.ws.send(JSON.stringify({ t: 'say', text }));
    say(alice, '/kick ' + token);
    await alice.waitFor((m) => m.t === 'err' && m.code === 'power');
    say(admin, '/mute ' + token + ' 5');
    await guest.waitFor((m) => m.t === 'guest_mute' && m.seconds === 300);
    say(guest, 'hello');
    await guest.waitFor((m) => m.t === 'err' && m.code === 'muted');
    say(admin, '/unmute ' + token);
    await guest.waitFor((m) => m.t === 'guest_mute' && m.seconds === 0);
    say(admin, '/kick ' + token);
    await guest.waitFor((m) => m.t === 'bye' && m.why === 'kicked');
    await alice.waitFor((m) => m.t === 'line' && m.sys && m.text.endsWith(' was kicked.'));
  } finally {
    for (const s of openSockets) {
      try { s.terminate(); } catch (_e) {}
    }
    try { hub.close(); } catch (_e) {}
    try { srv.closeAllConnections?.(); } catch (_e) {}
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('#515 guest actions require authenticated staff and target the exact live row', () => {
  const guest = { name: 'Guest 651643', guest: true, guestHandle: 'g42', rowId: 42 };
  const actions = (selfRole, extra = {}, player = guest) => chatPlus.buildPlayerContextActions(
    player, { authenticated: true, selfName: 'DevAdmin', selfRole, ...extra }
  ).filter((s) => s.id === 'moderation').flatMap((s) => s.items.map((item) => item.id));
  const mod = ['mute-5', 'mute-15', 'mute-60', 'unmute', 'kick'];
  assert.deepEqual(actions('mod'), mod);
  assert.deepEqual(actions('admin'), [...mod, 'ban', 'ban-custom']);
  assert.deepEqual(actions('none'), []);
  assert.deepEqual(actions('admin', { authenticated: false }), []);
  assert.deepEqual(actions('admin', { selfGuestHandle: 'g42' }), []);
  assert.deepEqual(actions('mod', {}, { ...guest, guestHandle: '' }), []);
  assert.equal(chatPlus.resolveModerationTargetToken(guest), 'guest:g42');
});

test('Issue #729: replyTo composer bar, image-only snippet, quote click flash, Room tab hiding, and app.js hydration/deletion scrub', () => {
  const vm = require('vm');
  const chatPlusSrc = readClientFile('renderer/chat_plus.js');
  const appSrc = readClientFile('renderer/app.js');

  // Verify buildMessageContextActions only offers reply when channel === 'global' and line has a positive int id
  const idsOf = (line, viewer) =>
    chatPlus.buildMessageContextActions(line, viewer).flatMap((s) => s.items.map((i) => i.id));
  assert.ok(idsOf({ id: 7, author: 'Alice', text: 'hi' }, { channel: 'global', selfName: 'Bob' }).includes('reply'));
  assert.ok(!idsOf({ author: 'Alice', text: 'no id' }, { channel: 'global', selfName: 'Bob' }).includes('reply'));
  assert.ok(!idsOf({ id: 7, author: 'Alice', text: 'room msg' }, { channel: 'room', selfName: 'Bob' }).includes('reply'));

  // Lightweight DOM harness for Reply button -> reply bar -> sendWsFrame -> quote render & flash -> tab switch
  let activeTab = 'global';
  const sentFrames = [];
  const toasts = [];
  let focusedNode = null;
  let scrolledNode = null;
  const timers = new Map();
  let nextTid = 1;

  function makeEl(tag) {
    const listeners = {};
    const cls = new Set();
    const attrs = {};
    const node = {
      tagName: String(tag || 'div').toUpperCase(),
      nodeType: 1,
      children: [],
      childNodes: [],
      parentNode: null,
      dataset: {},
      style: {},
      textContent: '',
      value: '',
      type: '',
      title: '',
      get className() { return [...cls].join(' '); },
      set className(v) { cls.clear(); String(v || '').split(/\s+/).filter(Boolean).forEach((c) => cls.add(c)); },
      classList: {
        add: (...names) => names.forEach((n) => cls.add(n)),
        remove: (...names) => names.forEach((n) => cls.delete(n)),
        contains: (n) => cls.has(n),
        toggle: (n, force) => (force === undefined ? (cls.has(n) ? cls.delete(n) : cls.add(n)) : (force ? cls.add(n) : cls.delete(n))),
      },
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getAttribute: (k) => attrs[k] ?? null,
      appendChild: (c) => {
        if (!c) return c;
        c.parentNode = node;
        node.childNodes.push(c);
        if (c.nodeType === 1) node.children.push(c);
        return c;
      },
      get firstChild() { return node.childNodes[0] || null; },
      removeChild: (c) => {
        const i = node.childNodes.indexOf(c);
        if (i >= 0) node.childNodes.splice(i, 1);
        const j = node.children.indexOf(c);
        if (j >= 0) node.children.splice(j, 1);
        if (c) c.parentNode = null;
        return c;
      },
      focus: () => { focusedNode = node; },
      scrollIntoView: () => { scrolledNode = node; },
      addEventListener: (ev, fn) => { (listeners[ev] ||= []).push(fn); },
      dispatch: (evName, evObj = {}) => {
        const e = { target: node, stopPropagation() {}, preventDefault() {}, ...evObj };
        for (const fn of listeners[evName] || []) fn(e);
        return e;
      },
    };
    return node;
  }

  const replyBar = makeEl('div');
  replyBar.classList.add('hidden');
  const globalInput = makeEl('textarea');
  const richComposer = makeEl('div');
  globalInput._antsRichInput = richComposer;
  const feedEl = makeEl('div');

  const fakeDoc = {
    createElement: (t) => makeEl(t),
    createTextNode: (t) => ({ nodeType: 3, textContent: String(t), parentNode: null }),
    getElementById: (id) => ({ chatReplyBar: replyBar, globalChatInput: globalInput }[id] || null),
    addEventListener: () => {},
    contains: (target) => {
      let cur = target;
      while (cur) {
        if (cur === feedEl) return true;
        cur = cur.parentNode;
      }
      return false;
    },
  };
  const findClass = (rootNode, name, out = []) => {
    if (rootNode.classList && rootNode.classList.contains(name)) out.push(rootNode);
    for (const c of rootNode.children || []) findClass(c, name, out);
    return out;
  };
  const collectText = (n) =>
    n.nodeType === 3
      ? n.textContent
      : (n.childNodes && n.childNodes.length ? n.childNodes.map(collectText).join('') : (n.textContent || ''));

  const sandbox = {
    window: {},
    document: fakeDoc,
    navigator: {},
    Date,
    setTimeout: (fn, ms) => { const id = nextTid++; timers.set(id, { fn, ms }); return id; },
    clearTimeout: (id) => { timers.delete(id); },
    localStorage: { getItem: () => null, setItem: () => {} },
    console,
  };
  sandbox.self = sandbox.window;
  vm.runInNewContext(chatPlusSrc, sandbox);

  const ctrl = sandbox.window.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: 'Bob', role: 'none', k: 'k_bob', authenticated: true }),
    getLobbyInfo: () => ({ inLobby: true, roomCode: 'room-1' }),
    getActiveChatTab: () => activeTab,
    sendWsFrame: (frame) => { sentFrames.push(frame); return true; },
    showToast: (msg) => { toasts.push(msg); },
  });

  // 1. Room chat line never shows Reply button; Global chat line with id shows Reply button
  const roomRow = ctrl.renderMessageRow({ id: 5, author: 'Alice', text: 'in room' }, null, { channel: 'room', knownNames: [] });
  assert.ok(!findClass(roomRow, 'chat-msg-act-btn').some((b) => b.getAttribute('aria-label') === 'Reply to Alice'));

  const origLine = { id: 21, author: 'Alice', text: 'Ready for 2v2?', ts: '9:00 PM', tsMs: 1000 };
  const origRow = ctrl.renderMessageRow(origLine, null, { channel: 'global', knownNames: [] });
  feedEl.appendChild(origRow);
  const replyBtn = findClass(origRow, 'chat-msg-act-btn').find((b) => b.getAttribute('aria-label') === 'Reply to Alice');
  assert.ok(replyBtn, 'Global chat line with positive id renders Reply button');

  // 2. Clicking Reply focuses rich composer, shows reply bar, hides on Room tab, restores on Global tab, and sends replyTo
  replyBtn.dispatch('click');
  assert.equal(focusedNode, richComposer, 'clicking Reply focuses rich emoji composer');
  assert.equal(replyBar.classList.contains('hidden'), false);
  assert.ok(collectText(replyBar).includes('Alice') && collectText(replyBar).includes('Ready for 2v2?'));

  activeTab = 'room';
  ctrl.syncReplyBar();
  assert.equal(replyBar.classList.contains('hidden'), true, 'reply bar hides while viewing Room Chat tab');
  activeTab = 'global';
  ctrl.syncReplyBar();
  assert.equal(replyBar.classList.contains('hidden'), false, 'reply bar restores when returning to Global Chat tab');

  ctrl.handleComposerSubmit('global', 'Let us go!');
  assert.equal(sentFrames.length, 1);
  assert.deepEqual(JSON.parse(JSON.stringify(sentFrames[0])), {
    t: 'say',
    text: 'Let us go!',
    replyTo: { id: 21, author: 'Alice', text: 'Ready for 2v2?' },
  });
  assert.equal(replyBar.classList.contains('hidden'), true, 'reply bar clears after send succeeds');

  // 3. Image-only target message shows [image] in reply bar and peekActiveReply exposes payload for chat_images.js
  ctrl.setActiveReply({ id: 22, author: 'Carol', text: '', img: { n: 'a'.repeat(32), x: 'png', w: 64, h: 64, tw: 32, th: 32 } }, 'global');
  assert.ok(collectText(replyBar).includes('[image]'));
  assert.deepEqual(JSON.parse(JSON.stringify(ctrl.peekActiveReply('global'))), { id: 22, author: 'Carol', text: '[image]' });
  ctrl.clearActiveReply();

  // 4. Rendering incoming line / welcome history entry with replyTo renders clickable .chat-reply-quote that flashes target row
  const replyLine = {
    id: 23,
    author: 'Bob',
    text: 'Let us go!',
    ts: '9:01 PM',
    tsMs: 2000,
    replyTo: { id: 21, author: 'Alice', text: 'Ready for 2v2?' },
  };
  const replyRow = ctrl.renderMessageRow(replyLine, origLine, { channel: 'global', knownNames: [] });
  feedEl.appendChild(replyRow);
  const quotes = findClass(replyRow, 'chat-reply-quote');
  assert.equal(quotes.length, 1, 'rendered reply row contains .chat-reply-quote');
  assert.equal(findClass(quotes[0], 'chat-reply-quote-author')[0].textContent, 'Alice');
  assert.equal(collectText(findClass(quotes[0], 'chat-reply-quote-text')[0]), 'Ready for 2v2?');

  quotes[0].dispatch('click');
  assert.equal(scrolledNode, origRow, 'clicking quote scrolls target row into view');
  assert.equal(origRow.classList.contains('is-flash'), true, 'clicking quote highlights target row');
  for (const { fn } of timers.values()) fn();
  assert.equal(origRow.classList.contains('is-flash'), false, 'flash highlight clears after timeout');

  // 5. Runtime-execute app.js hydrateGlobalChat + live msg.t === 'line' + msg.t === 'del' with chatPlusCtrl
  const extractFn = (src, sig) => {
    const start = src.indexOf(sig);
    assert.ok(start >= 0, `must find ${sig} in app.js`);
    let depth = 0;
    let opened = false;
    for (let i = start; i < src.length; i++) {
      if (src[i] === '{') { depth++; opened = true; }
      else if (src[i] === '}') {
        depth--;
        if (opened && depth === 0) return src.slice(start, i + 1);
      }
    }
    throw new Error(`unclosed function ${sig}`);
  };

  const appFeedEl = makeEl('div');
  const compactPreviewEl = makeEl('div');
  const appState = {
    globalChatLines: [],
    chatUnread: 0,
    mobileChatUnread: 0,
    chatScrollTop: { global: null },
    chatExpanded: true,
    activeChatTab: 'global',
    mobileTab: 'chat',
  };
  const appHarness = {
    state: appState,
    MAX_CHAT_LINES: 200,
    chatPlusCtrl: ctrl,
    $: (id) => ({ globalChatFeed: appFeedEl, chatCompactPreview: compactPreviewEl }[id] || null),
    clearNode: (n) => { if (n) { n.children.length = 0; n.childNodes.length = 0; } },
    el: (tag, cls, txt) => {
      const node = makeEl(tag);
      if (cls) node.className = cls;
      if (txt !== undefined) node.textContent = String(txt);
      return node;
    },
    appendNameWithTagSafe: (elNode, name) => { elNode.textContent = String(name || ''); },
    formatTime: () => '9:05 PM',
    updateChatDockVisibility: () => {},
    updateMobileTabBadges: () => {},
    Date,
    Number,
    String,
    Boolean,
    Array,
  };
  const appSnippet = [
    extractFn(appSrc, 'function hydrateGlobalChat('),
    extractFn(appSrc, 'function appendGlobalChatLine('),
    extractFn(appSrc, 'function renderGlobalChat('),
  ].join('\n');
  vm.runInNewContext(appSnippet, appHarness);

  // Hydrate welcome.history containing an authoritative replyTo -> renders .chat-reply-quote
  appHarness.hydrateGlobalChat([
    { id: 101, who: 'Alice', text: 'Welcome target', at: 1700000000 },
    {
      id: 102,
      who: 'Bob',
      text: 'Hydrated reply',
      at: 1700000005,
      replyTo: { id: 101, author: 'Alice', text: 'Welcome target' },
    },
  ]);
  assert.equal(appState.globalChatLines.length, 2);
  assert.deepEqual(JSON.parse(JSON.stringify(appState.globalChatLines[1].replyTo)), { id: 101, author: 'Alice', text: 'Welcome target' });
  assert.equal(findClass(appFeedEl, 'chat-reply-quote').length, 1, 'hydrateGlobalChat renders .chat-reply-quote');

  // Receive live msg.t === 'line' with replyTo -> preserves replyTo and renders second .chat-reply-quote
  const liveMsg = {
    t: 'line',
    id: 103,
    who: 'Carol',
    text: 'Live reply!',
    at: 1700000010,
    replyTo: { id: 101, author: 'Alice', text: 'Welcome target' },
  };
  appHarness.appendGlobalChatLine(
    liveMsg.who || liveMsg.name || 'Player',
    typeof liveMsg.text === 'string' ? liveMsg.text : '',
    '',
    liveMsg.at * 1000,
    false,
    { id: liveMsg.id, replyTo: liveMsg.replyTo || null }
  );
  assert.deepEqual(JSON.parse(JSON.stringify(appState.globalChatLines[2].replyTo)), { id: 101, author: 'Alice', text: 'Welcome target' });
  assert.equal(findClass(appFeedEl, 'chat-reply-quote').length, 2, 'live line frame renders .chat-reply-quote');

  // Deleting target line 101 scrubs replyTo from remaining lines and removes rendered quotes
  assert.ok(appSrc.includes('if (l && l.replyTo && l.replyTo.id === msg.id)'), 'app.js scrubs deleted replyTo quotes on live del frames');
  appState.globalChatLines = appState.globalChatLines.filter((l) => l.id !== 101);
  for (const l of appState.globalChatLines) {
    if (l && l.replyTo && l.replyTo.id === 101) l.replyTo = null;
  }
  appHarness.renderGlobalChat(false);
  assert.equal(findClass(appFeedEl, 'chat-reply-quote').length, 0, 'scrubbed deleted target removes .chat-reply-quote');

  assert.ok(appSrc.includes('peekActiveReply: () =>'), 'app.js wires active reply forwarding into chatImagesCtrl');
});

test('Issue #729: chat_images.js forwards active replyTo on image say and dev_stack.js enforces authoritative anti-spoofing', async () => {
  const chatImages = require('../renderer/chat_images.js');

  // 1. chat_images.js submitPendingImage forwards peekActiveReply() and calls clearActiveReply() once sent
  const imgSentFrames = [];
  let activeReply = { id: 77, author: 'Alice', text: 'Post a map screenshot' };
  let clearedCount = 0;
  const pngBytes = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0, 0, 0, 13, 0x49, 0x48, 0x44, 0x52]);
  const fakeBlob = {
    size: pngBytes.byteLength,
    type: 'image/png',
    name: 'shot.png',
    slice: (s, e) => ({
      arrayBuffer: async () => pngBytes.slice(s, e).buffer,
    }),
  };
  const uploadedHex = 'f'.repeat(32);
  const imgCtrl = chatImages.createChatImagesController({
    getSelfInfo: () => ({ name: 'Bob', authenticated: true, img: 'on', role: 'none', k: 'k_bob' }),
    getActiveChatTab: () => 'global',
    getPlatform: () => ({
      uploadChatImage: async () => ({ ok: true, status: 200, data: { id: uploadedHex } }),
    }),
    peekActiveReply: () => activeReply,
    clearActiveReply: () => { activeReply = null; clearedCount++; },
    sendWsFrame: (frame) => { imgSentFrames.push(frame); return true; },
  });
  await imgCtrl.stageFile(fakeBlob);
  assert.equal(imgCtrl.hasPendingImage(), true);
  await imgCtrl.submitPendingImage('Here is the map!');
  assert.equal(imgSentFrames.length, 1);
  assert.deepEqual(imgSentFrames[0], {
    t: 'say',
    text: 'Here is the map!',
    img: uploadedHex,
    replyTo: { id: 77, author: 'Alice', text: 'Post a map screenshot' },
  });
  assert.equal(clearedCount, 1, 'clearActiveReply called after image say frame sent');
  imgCtrl.destroy();

  // 2. Live dev_stack.js /hub/ws enforces server-authoritative replyTo (ignores spoofed author/text & scrubs on del)
  const hub = devStack.createDevHub({ roles: { AdminMod: 'admin' } });
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const { port } = srv.address();
  const sockets = [];
  const connectPeer = async (user) => {
    const msgs = [];
    const headers = user ? { Authorization: `Bearer ${hub.issueSessionToken(user)}` } : {};
    const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws`, { headers });
    sockets.push(ws);
    ws.on('message', (d) => { try { msgs.push(JSON.parse(String(d))); } catch (_e) {} });
    await new Promise((resolve, reject) => { ws.once('open', resolve); ws.once('error', reject); });
    const waitFor = (pred, timeoutMs = 2000) =>
      new Promise((resolve, reject) => {
        const hit = msgs.find(pred);
        if (hit) return resolve(hit);
        const timer = setTimeout(() => reject(new Error('timeout waiting for dev_stack WS frame')), timeoutMs);
        const onMsg = () => {
          const found = msgs.find(pred);
          if (found) {
            clearTimeout(timer);
            ws.off('message', onMsg);
            resolve(found);
          }
        };
        ws.on('message', onMsg);
      });
    return { ws, msgs, waitFor };
  };

  try {
    const alice = await connectPeer('Alice');
    const bob = await connectPeer('Bob');
    const admin = await connectPeer('AdminMod');
    await Promise.all([
      alice.waitFor((m) => m.t === 'welcome'),
      bob.waitFor((m) => m.t === 'welcome'),
      admin.waitFor((m) => m.t === 'welcome'),
    ]);

    alice.ws.send(JSON.stringify({ t: 'say', text: 'Real target text' }));
    const target = await bob.waitFor((m) => m.t === 'line' && m.text === 'Real target text');

    bob.ws.send(JSON.stringify({
      t: 'say',
      text: 'Replying via dev_stack',
      replyTo: { id: target.id, author: 'SPOOFED_AUTHOR', text: 'SPOOFED_TEXT' },
    }));
    const replyBroadcast = await alice.waitFor((m) => m.t === 'line' && m.text === 'Replying via dev_stack');
    assert.deepEqual(replyBroadcast.replyTo, {
      id: target.id,
      author: 'Alice',
      text: 'Real target text',
    });

    // Missing target id is omitted cleanly
    bob.ws.send(JSON.stringify({
      t: 'say',
      text: 'Reply to missing',
      replyTo: { id: 999999, author: 'Ghost', text: 'Ghost' },
    }));
    const missingBroadcast = await alice.waitFor((m) => m.t === 'line' && m.text === 'Reply to missing');
    assert.equal(missingBroadcast.replyTo, undefined);

    // Deleting target scrubs replyTo from subsequent welcome.history
    admin.ws.send(JSON.stringify({ t: 'del', id: target.id }));
    await alice.waitFor((m) => m.t === 'del' && m.id === target.id);

    const late = await connectPeer('');
    const lateWelcome = await late.waitFor((m) => m.t === 'welcome');
    const lateReply = lateWelcome.history.find((h) => h.text === 'Replying via dev_stack');
    assert.ok(lateReply, 'reply message remains in history');
    assert.equal(lateReply.replyTo, undefined, 'deleted target text never leaks in welcome.history');
  } finally {
    for (const s of sockets) { try { s.terminate(); } catch (_e) {} }
    try { hub.close(); } catch (_e) {}
    await new Promise((resolve) => srv.close(resolve));
  }
});

test('#769 unauthenticated chat and whisper prompts use unified Sign in copy', () => {
  const vm = require('node:vm');
  const fs = require('node:fs');
  const path = require('node:path');
  const chatPlusSrc = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'chat_plus.js'), 'utf8');
  const mainSrc = fs.readFileSync(path.join(__dirname, '..', 'main.js'), 'utf8');
  const lobbyAudio = require('../renderer/lobby_audio');

  const sandbox = {
    window: { AntsLobbyAudio: lobbyAudio },
    document: {
      getElementById: () => null,
      addEventListener: () => {},
      createElement: () => ({ className: '', style: {}, setAttribute() {}, appendChild() {}, addEventListener() {} }),
    },
    localStorage: { getItem: () => null, setItem: () => {} },
    setTimeout,
    clearTimeout,
    URL,
  };
  sandbox.self = sandbox.window;
  sandbox.globalThis = sandbox.window;
  vm.runInNewContext(chatPlusSrc, sandbox);

  const systemLines = [];
  const ctrl = sandbox.window.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: 'Guest', role: 'none', authenticated: false }),
    getLobbyInfo: () => ({ inLobby: false }),
    isWsConnected: () => true,
    appendGlobalSystemLine: (text) => systemLines.push({ channel: 'global', text }),
    appendRoomSystemLine: (text) => systemLines.push({ channel: 'room', text }),
  });

  ctrl.handleComposerSubmit('global', 'hello world');
  ctrl.handleComposerSubmit('global', '/w Alice hey there');
  ctrl.noteIncomingWhisper('Alice');
  ctrl.handleComposerSubmit('global', '/r hi back');

  assert.ok(systemLines.some((m) => m.text === 'Sign in to send messages.'), 'unauthenticated send uses unified Sign in copy');
  assert.equal(
    systemLines.filter((m) => m.text === 'Sign in to send private whispers.').length,
    2,
    'unauthenticated /w and /r use unified Sign in copy'
  );
  assert.ok(systemLines.every((m) => !/Sign in with Discord/i.test(m.text)), 'no leftover Sign in with Discord chat prompts');
  assert.ok(!mainSrc.includes("title: 'Sign in with Discord"), 'Electron auth window title uses unified Sign in copy');
});
