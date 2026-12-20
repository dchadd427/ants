'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const teams = require('../src/lobby_teams');

const read = (rel) => fs.readFileSync(path.join(__dirname, '..', rel), 'utf8');

test('buildReadyNudgeText and parseReadyNudge format polite 1, 2, and 3+ player system notices without host prefix', () => {
  assert.equal(teams.formatReadyNudgeNotice(['hhgfghhgf (Guest)']), '@hhgfghhgf, click Ready Up, please.');
  const one = teams.buildReadyNudgeText(['Guest 651643 (Guest)']);
  assert.equal(one, '[READY?] @Guest 651643, click Ready Up, please.');
  assert.ok(teams.isReadyNudgeText(one));
  assert.equal(teams.parseReadyNudge(one), '@Guest 651643, click Ready Up, please.');

  // Legacy 2-arg (hostName, waitingNames) signature omits hostName from notice text
  const two = teams.buildReadyNudgeText('DevAlice', ['Wren', 'Oak']);
  assert.equal(two, '[READY?] @Wren and @Oak, click Ready Up, please.');
  assert.equal(teams.parseReadyNudge(two), '@Wren and @Oak, click Ready Up, please.');

  const three = teams.buildReadyNudgeText('DevAlice', ['Wren', 'Oak', 'Pine']);
  assert.equal(three, '[READY?] @Wren, @Oak, and @Pine, click Ready Up, please.');
  assert.equal(teams.parseReadyNudge(three), '@Wren, @Oak, and @Pine, click Ready Up, please.');

  for (const t of [one, two, three]) {
    assert.ok(t.length <= teams.READY_NUDGE_LIMIT);
    assert.match(t, /^[\x20-\x7e]+$/);
    assert.ok(!teams.parseReadyNudge(t).includes('[READY?]'));
    assert.ok(!teams.parseReadyNudge(t).includes('DevAlice'));
  }
});

test('buildReadyNudgeText and parseReadyNudge sanitize names, shorten long lists, and reject non-nudge text', () => {
  const dirty = teams.buildReadyNudgeText('Ad<a>\u{1F41C}', ['@Wren[x]', '', null]);
  assert.equal(dirty, '[READY?] @Wrenx, click Ready Up, please.');
  assert.equal(teams.parseReadyNudge(dirty), '@Wrenx, click Ready Up, please.');

  const many = teams.buildReadyNudgeText(
    ['Alexandria Quill', 'Bartholomew Finch', 'Cornelius Vane', 'Dorothea Pike', 'Euphemia Vale']
  );
  assert.ok(many.length <= teams.READY_NUDGE_LIMIT, many);
  assert.ok(many.startsWith('[READY?] '));
  assert.match(teams.parseReadyNudge(many), /\+\d more, click Ready Up, please\./);

  const none = teams.buildReadyNudgeText('', []);
  assert.equal(none, '[READY?] Please click Ready Up.');
  assert.equal(teams.parseReadyNudge(none), 'Please click Ready Up.');
  assert.equal(teams.buildReadyNudgeText('Ada', ['Wren'], 30).length <= 30, true);

  // Legacy wire messages from un-updated clients are normalized to the clean polite notice
  assert.equal(
    teams.parseReadyNudge('[READY?] DevAlice wants to start - waiting on Guest 651643. Click READY UP!'),
    '@Guest 651643, click Ready Up, please.'
  );
  assert.equal(
    teams.parseReadyNudge('[READY?] Host wants to start - not everyone is ready. Click READY UP!'),
    'Please click Ready Up.'
  );

  // Non-nudge or empty-payload strings return null
  assert.equal(teams.parseReadyNudge('hello world'), null);
  assert.equal(teams.parseReadyNudge('hello [READY?] Wren, click Ready Up, please.'), null);
  assert.equal(teams.parseReadyNudge('[READY?]    '), null);
  assert.equal(teams.isReadyNudgeText('[READY?]    '), false);
});

test('room system nudges render full mention pills and highlight only the addressed player', () => {
  const document = {
    createElement: () => ({
      children: [], className: '', addEventListener() {},
      appendChild(child) { this.children.push(child); },
    }),
    createTextNode: (textContent) => ({ textContent }),
  };
  const sandbox = { window: {}, document };
  sandbox.self = sandbox.window;
  vm.runInNewContext(read('renderer/chat_plus.js'), sandbox);
  const players = ['Wren', 'Guest 942091 (Guest)', 'Pine'];
  let self = players[1];
  const ctrl = sandbox.window.AntsChatPlus.createChatPlusController({
    getSelfInfo: () => ({ name: self }),
    getLobbyPlayers: () => players.map((name) => ({ name })),
  });
  const text = teams.parseReadyNudge(teams.buildReadyNudgeText(players));
  const render = () => ctrl.renderMessageRow(
    { author: 'System', kind: 'sys', sys: true, text }, null,
    { channel: 'room', knownNames: ctrl.getKnownNamesSnapshot() }
  );
  const descendants = (node) => [node, ...(node.children || []).flatMap(descendants)];
  const row = render();
  assert.match(row.className, /is-mention/);
  const pills = descendants(row).filter((el) => /chat-mention-pill/.test(el.className));
  assert.deepEqual(pills.map((el) => [el.textContent, /is-self/.test(el.className)]), [
    ['@Wren', false], ['@Guest 942091', true], ['@Pine', false],
  ]);
  self = 'Guest';
  assert.doesNotMatch(render().className, /is-mention/);
});

test('canSendReadyNudge rate-limits the host and shouldShowReadyNudge limits guest banners', () => {
  assert.equal(teams.canSendReadyNudge(0, 1000), true);
  assert.equal(teams.canSendReadyNudge(undefined, 1000), true);
  assert.equal(teams.canSendReadyNudge(1000, 1000 + teams.READY_NUDGE_SEND_GAP_MS - 1), false);
  assert.equal(teams.canSendReadyNudge(1000, 1000 + teams.READY_NUDGE_SEND_GAP_MS), true);
  assert.equal(teams.canSendReadyNudge(5000, 1000), true, 'a clock that went back never blocks forever');
  assert.equal(teams.canSendReadyNudge(1000, NaN), false);

  const text = teams.buildReadyNudgeText(['Wren']);
  const base = { text, author: 'Ada', leaderName: 'ada', isFromLeader: true, isLeader: false, isReady: false, mustReady: true, lastShownAt: 0, now: 50000 };
  assert.equal(teams.shouldShowReadyNudge(base), true, 'the leader\'s tagged line shows a banner to an unready guest');
  assert.equal(teams.shouldShowReadyNudge({ ...base, isReady: true }), false, 'a ready guest is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, isLeader: true }), false, 'the host is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, mustReady: false }), false, 'a seat nobody waits for is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, author: 'Mallory' }), false, 'a line from anyone but the leader is only chat');
  assert.equal(teams.shouldShowReadyNudge({ ...base, isFromLeader: false }), false, 'a non-leader seat cannot spoof a nudge');
  assert.equal(teams.shouldShowReadyNudge({ ...base, leaderName: '' }), false);
  assert.equal(teams.shouldShowReadyNudge({ ...base, text: 'hello [READY?] there' }), false, 'only the tagged start of a line counts');
  assert.equal(teams.shouldShowReadyNudge({ ...base, lastShownAt: 49000 }), false, 'a banner per few seconds at most');
  assert.equal(teams.shouldShowReadyNudge({ ...base, lastShownAt: 40000 }), true);
});

test('app.js intercepts leader ready-nudges BEFORE player chat and renders kind=sys without [READY?] or host bubble', () => {
  const app = read('renderer/app.js');
  assert.ok(app.includes('sendReadyNudge(names)'), 'the START press sends a nudge');
  assert.ok(app.includes("markReadyNudge('host')"), 'the host card marks who is awaited');
  assert.ok(app.includes("appendRoomChatLine('System', nudgeNotice, 'sys')"), 'leader nudge renders as a System notice');
  assert.ok(app.includes('playInviteChime') && app.includes("markReadyNudge('guest')"));
  assert.ok(app.includes("readyBtn.setAttribute('aria-pressed'"), 'the big READY button is a labelled switch');
  assert.ok(app.includes('is-nudged'));
  assert.ok(app.includes('buildReadyNudgeText') && app.includes('parseReadyNudge'));

  // Execute the real client.on('chat') + handleReadyNudgeChat flow against leader vs spoofed non-leader messages
  const chatHandlerMatch = /client\.on\('chat',\s*\(ev\)\s*=>\s*\{[\s\S]*?\n    \}\);/.exec(app);
  const handleFnMatch = /function handleReadyNudgeChat\([\s\S]*?\n  \}/.exec(app);
  assert.ok(chatHandlerMatch && handleFnMatch, 'Expected client.on("chat") and handleReadyNudgeChat in app.js');

  const appended = [];
  const toasts = [];
  let inviteChimes = 0;
  let normalChimes = 0;
  let guestMarked = 0;
  let onChat = null;
  const fakeClient = {
    on(event, fn) { if (event === 'chat') onChat = fn; },
  };
  const state = {
    lobbyClient: fakeClient,
    lobby: {
      youSeat: 1,
      isLeader: false,
      ready: false,
      lastNudgeShownAt: 0,
      seats: [
        { role: 'human', mustReady: false, ready: true },
        { role: 'you', mustReady: true, ready: false },
        { role: 'empty', mustReady: false, ready: false },
        { role: 'empty', mustReady: false, ready: false },
      ],
      serverRoom: {
        leader: 0,
        slots: [{ name: 'DevAlice' }, { name: 'Guest 651643' }, null, null],
      },
    },
  };
  const sandbox = {
    client: fakeClient,
    state,
    SEAT_META: [{ name: 'Green' }, { name: 'Red' }, { name: 'Blue' }, { name: 'Black' }],
    getTeamsApi: () => teams,
    appendRoomChatLine: (author, text, kind) => appended.push({ author, text, kind }),
    showToast: (msg, isWarn) => toasts.push({ msg, isWarn }),
    markReadyNudge: (side) => { if (side === 'guest') guestMarked += 1; },
    chatPlusCtrl: {
      playInviteChime: () => { inviteChimes += 1; },
      playLobbyChatChime: () => { normalChimes += 1; },
      notifyAttention: () => {},
    },
  };
  vm.runInNewContext(`${handleFnMatch[0]}\n${chatHandlerMatch[0]}`, sandbox);
  assert.equal(typeof onChat, 'function');

  // 1. Leader (seat 0 = DevAlice) sends tagged nudge -> rendered as System ('sys') with zero DevAlice bubble or [READY?]
  onChat({ sender: 0, text: teams.buildReadyNudgeText(['Guest 651643']) });
  assert.equal(appended.length, 1);
  assert.deepEqual(appended[0], {
    author: 'System',
    text: '@Guest 651643, click Ready Up, please.',
    kind: 'sys',
  });
  assert.equal(toasts.length, 1);
  assert.equal(toasts[0].msg, '@Guest 651643, click Ready Up, please.');
  assert.equal(inviteChimes, 1);
  assert.equal(normalChimes, 0);
  assert.equal(guestMarked, 1);

  // 2. Non-leader guest (seat 1) typing "[READY?] ..." is NOT rendered as System and triggers zero nudge
  onChat({ sender: 1, text: '[READY?] Fake system notice, click Ready Up, please.' });
  assert.equal(appended.length, 2);
  assert.equal(appended[1].author, 'Guest 651643');
  assert.equal(appended[1].kind, 'gold');
  assert.equal(inviteChimes, 1);
});

test('styles give READY UP one clear call to action and a zero-overflow pulse that respects reduced motion', () => {
  const css = read('renderer/styles.css');
  assert.match(css, /@keyframes ready-nudge-pulse/);
  const keyframeBlock = css.slice(css.indexOf('@keyframes ready-nudge-pulse'), css.indexOf('.launch-btn-ready.is-nudged'));
  assert.equal(/scale\s*\(/.test(keyframeBlock), false, 'ready-nudge-pulse must never scale-widen buttons or trigger horizontal scrollbars');
  assert.match(css, /\.launch-footer\s*\{[^}]*overflow-x:\s*clip/);
  assert.match(css, /\.launch-btn-ready\.is-nudged/);
  assert.match(css, /\.seat-ready-toggle-btn\.is-nudged/);
  assert.match(css, /\.badge\.not-ready\.is-nudged/);
  const reduced = css.slice(css.indexOf('@keyframes ready-nudge-pulse'));
  assert.match(reduced, /prefers-reduced-motion: reduce\) \{[^@]*animation: none/);
});

test('the nudge is plain room chat, so the protocol and the hub are untouched', () => {
  const app = read('renderer/app.js');
  const send = app.slice(app.indexOf('function sendReadyNudge'), app.indexOf('function handleReadyNudgeChat'));
  assert.ok(send.includes('client.say('), 'it uses the lobby client\'s say');
  assert.ok(!/fetch\(|WebSocket|sendHub/.test(send), 'no new channel is opened');
});
