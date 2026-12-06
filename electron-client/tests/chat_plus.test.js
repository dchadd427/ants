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
  for (const adminOnly of ['ban', 'unban', 'bans']) {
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
  assert.ok(hostSeatIds.includes('lobby-kick'));

  // Mod clicking normal user sees mod actions (no ban), but NOT on another Mod
  const modOnUser = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'Bob', role: 'none' },
      { selfName: 'ModOne', selfRole: 'mod' }
    )
  );
  assert.ok(modOnUser.includes('mute-5') && modOnUser.includes('kick') && modOnUser.includes('inspect'));
  assert.ok(!modOnUser.includes('ban'), 'mod must not see ban');

  const modOnMod = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'ModTwo', role: 'mod' },
      { selfName: 'ModOne', selfRole: 'mod' }
    )
  );
  assert.ok(!modOnMod.includes('mute-5') && !modOnMod.includes('kick'), 'mod must not moderate peer mod');

  // Admin clicking Mod sees mod actions + ban
  const adminOnMod = flatten(
    chatPlus.buildPlayerContextActions(
      { name: 'ModTwo', role: 'mod' },
      { selfName: 'Boss', selfRole: 'admin' }
    )
  );
  assert.ok(adminOnMod.includes('mute-15') && adminOnMod.includes('ban'));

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
  const hub = devStack.createDevHub();
  const srv = http.createServer();
  srv.on('upgrade', (req, socket, head) => hub.handleUpgrade(req, socket, head));
  await new Promise((resolve) => srv.listen(0, '127.0.0.1', resolve));
  const port = srv.address().port;

  const connect = (user) =>
    new Promise((resolve, reject) => {
      const ws = new WebSocket(`ws://127.0.0.1:${port}/hub/ws?user=${encodeURIComponent(user)}`);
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

    // 2. Normal message + replyTo sanitization + reaction toggle & rejection
    alice.ws.send(JSON.stringify({
      t: 'say',
      text: 'GG everyone!',
      replyTo: { id: 99, author: 'Bob\u0007', text: 'Nice match\n!' },
    }));
    await sleep(50);

    const lineMsg = bob.msgs.find((m) => m.t === 'line' && m.text === 'GG everyone!');
    assert.ok(lineMsg && Number.isInteger(lineMsg.id) && lineMsg.id > 0, 'broadcast line carries numeric id');
    assert.equal(lineMsg.replyTo.author, 'Bob');
    assert.equal(lineMsg.replyTo.text, 'Nice match !');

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

  // LAN dev origin recognition & dev_stack LISTEN_HOST preservation
  assert.ok(bridgeJs.includes('172\\.(?:1[6-9]|2\\d|3[01])'), 'platform_bridge.js must recognize RFC1918 LAN dev origins');
  assert.ok(devStackJs.includes("process.env.ANTS_DEV_LISTEN_HOST || '0.0.0.0'"), 'dev_stack.js must preserve LISTEN_HOST');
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
