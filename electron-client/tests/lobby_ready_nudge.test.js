'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const teams = require('../src/lobby_teams');

const read = (rel) => fs.readFileSync(path.join(__dirname, '..', rel), 'utf8');

test('buildReadyNudgeText names the host and the waiting people in printable ASCII within the room limit', () => {
  const one = teams.buildReadyNudgeText('Ada', ['Wren']);
  assert.equal(one, '[READY?] Ada wants to start - waiting on Wren. Click READY UP!');
  assert.ok(teams.isReadyNudgeText(one));
  const two = teams.buildReadyNudgeText('Ada', ['Wren', 'Sam']);
  assert.match(two, /waiting on Wren, Sam\./);
  for (const t of [one, two]) {
    assert.ok(t.length <= teams.READY_NUDGE_LIMIT);
    assert.match(t, /^[\x20-\x7e]+$/);
  }
});

test('buildReadyNudgeText sanitizes names and shortens long lists to fit', () => {
  const dirty = teams.buildReadyNudgeText('Ad<a>\u{1F41C}', ['@Wren[x]', '', null]);
  assert.equal(dirty, '[READY?] Ada wants to start - waiting on Wrenx. Click READY UP!');
  const many = teams.buildReadyNudgeText('HostWithAVeryLongName', ['Alexandria Quill', 'Bartholomew Finch', 'Cornelius Vane', 'Dorothea Pike']);
  assert.ok(many.length <= 100, many);
  assert.match(many, /\+\d more|waiting on/);
  assert.ok(many.startsWith('[READY?] '));
  const none = teams.buildReadyNudgeText('', []);
  assert.equal(none, '[READY?] Host wants to start - not everyone is ready. Click READY UP!');
  assert.equal(teams.buildReadyNudgeText('Ada', ['Wren'], 30).length <= 30, true);
});

test('canSendReadyNudge rate-limits the host and shouldShowReadyNudge limits guest banners', () => {
  assert.equal(teams.canSendReadyNudge(0, 1000), true);
  assert.equal(teams.canSendReadyNudge(undefined, 1000), true);
  assert.equal(teams.canSendReadyNudge(1000, 1000 + teams.READY_NUDGE_SEND_GAP_MS - 1), false);
  assert.equal(teams.canSendReadyNudge(1000, 1000 + teams.READY_NUDGE_SEND_GAP_MS), true);
  assert.equal(teams.canSendReadyNudge(5000, 1000), true, 'a clock that went back never blocks forever');
  assert.equal(teams.canSendReadyNudge(1000, NaN), false);

  const text = teams.buildReadyNudgeText('Ada', ['Wren']);
  const base = { text, author: 'Ada', leaderName: 'ada', isLeader: false, isReady: false, mustReady: true, lastShownAt: 0, now: 50000 };
  assert.equal(teams.shouldShowReadyNudge(base), true, 'the leader\'s tagged line shows a banner to an unready guest');
  assert.equal(teams.shouldShowReadyNudge({ ...base, isReady: true }), false, 'a ready guest is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, isLeader: true }), false, 'the host is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, mustReady: false }), false, 'a seat nobody waits for is not nudged');
  assert.equal(teams.shouldShowReadyNudge({ ...base, author: 'Mallory' }), false, 'a line from anyone but the leader is only chat');
  assert.equal(teams.shouldShowReadyNudge({ ...base, leaderName: '' }), false);
  assert.equal(teams.shouldShowReadyNudge({ ...base, text: 'hello [READY?] there' }), false, 'only the tagged start of a line counts');
  assert.equal(teams.shouldShowReadyNudge({ ...base, lastShownAt: 49000 }), false, 'a banner per few seconds at most');
  assert.equal(teams.shouldShowReadyNudge({ ...base, lastShownAt: 40000 }), true);
});

test('app.js wires the nudge: host START press says it in room chat, unready guests get banner, chime and pulse', () => {
  const app = read('renderer/app.js');
  assert.ok(app.includes('sendReadyNudge(names)'), 'the START press sends a nudge');
  assert.ok(app.includes("markReadyNudge('host')"), 'the host card marks who is awaited');
  assert.match(app, /const nudged = handleReadyNudgeChat\(author, ev\.text, isSelf\);\s*if \(nudged\) return;/, 'a nudge replaces the plain chat chime');
  assert.ok(app.includes('playInviteChime') && app.includes("markReadyNudge('guest')"));
  assert.ok(app.includes("readyBtn.setAttribute('aria-pressed'"), 'the big READY button is a labelled switch');
  assert.ok(app.includes('is-nudged'));
  assert.ok(app.includes('buildReadyNudgeText'), 'the text comes from the shared helper');
});

test('styles give READY UP one clear call to action and a pulse that respects reduced motion', () => {
  const css = read('renderer/styles.css');
  assert.match(css, /@keyframes ready-nudge-pulse/);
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
