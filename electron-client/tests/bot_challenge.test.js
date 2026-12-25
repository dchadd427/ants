'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');
const teams = require('../src/lobby_teams');
const read = file => fs.readFileSync(path.join(__dirname, '../renderer', file), 'utf8');
const app = read('app.js');
const html = read('index.html');

function room() {
  const lobby = { roomTitle: 'Rated Bot Challenge', isLeader: true, connected: true,
    seats: ['you', 'open', 'open', 'open'].map(role => ({ role })) };
  const state = { lobby, wsAuthenticated: true,
    maps: ['SMALL.LVL', 'ISLANDS.LVL', 'TREASURE.LVL'].map(file => ({ file })) };
  const context = { state, getTeamsApi: () => teams, Date,
    refreshPlayIdentity: async () => ({ pass: true, fetchedAt: Date.now() }),
    openUnifiedLobby: opts => { lobby.selectedMapName = opts.map; },
    pushLobbyPlan: () => {}, renderLobbyView: () => {}, sendHubPresence: () => {}, showToast: () => {} };
  vm.runInNewContext(app.slice(app.indexOf('  const challengeTitle'), app.indexOf('  async function showSlayers')), context);
  return { lobby, context, click: dataset => context.configureChallenge({ target: { dataset } }) };
}

test('Rated launch prioritizes TREASURE, accepts ISLANDS and ignores all other maps', async () => {
  const { lobby, context, click } = room();
  await context.challengeBot();
  assert.equal(lobby.selectedMapName, 'TREASURE.LVL');
  click({ map: 'ISLANDS.LVL' });
  click({ map: 'SMALL.LVL' });
  assert.equal(lobby.selectedMapName, 'ISLANDS.LVL');
  lobby.isLeader = false;
  click({ map: 'TREASURE.LVL' });
  assert.equal(lobby.selectedMapName, 'ISLANDS.LVL');
  assert.deepEqual([...html.matchAll(/data-map="([^"]+\.LVL)"/g)].map(m => m[1]), ['TREASURE.LVL', 'ISLANDS.LVL']);
});

test('Challenge controls set both sides and wait for a signed-in co-op partner', async () => {
  const { lobby, context, click } = room();
  await context.challengeBot();
  const roles = () => lobby.seats.map(s => s.role).join(',');
  click({ format: '1v1' });
  assert.equal(roles(), 'you,bot-hard,empty,empty');
  assert.equal(lobby.seatTeams, 0);
  assert.ok(context.challengeReady());
  click({ format: '1v2' });
  assert.equal(roles(), 'you,bot-hard,bot-hard,empty');
  assert.equal(lobby.seatTeams, teams.packSinglePair(1, 2));
  assert.ok(context.challengeReady());
  click({ format: '2v2' });
  assert.equal(roles(), 'you,open,bot-hard,bot-hard');
  assert.equal(lobby.seatTeams, teams.packPair2v2(0, 1));
  assert.ok(!context.challengeReady());
  lobby.seats[1] = { role: 'human', name: 'Bob (Guest)' };
  assert.ok(!context.challengeReady());
  lobby.seats[1].name = 'Bob';
  assert.ok(context.challengeReady());
  click({ format: '1v1' });
  assert.equal(roles(), 'you,human,bot-hard,bot-hard');
  assert.ok(html.includes('1v2 (Solo vs 2 Bots)'));
  assert.ok(html.includes('2v2 Co-op'));
});

test('Standings render a badge for each format on the same map', async () => {
  const formats = ['1v1', '2v2', '1v2'];
  const badges = [];
  const el = (_, cls, text) => {
    if (cls === 'badge mode') badges.push(text);
    return { append() {}, appendChild() {}, replaceChildren() {}, showModal() {} };
  };
  const bots = formats.map(format => ({ format, map: 'TREASURE.LVL', mode: '187',
    bot_tier: 'Hard', wins: 1, losses: 1, win_rate: 50 }));
  const context = { el, $: el, formatMapLabel: file => file,
    platform: { fetchMatchHistory: async () => ({ ok: true, data: { bots, players: [] } }) } };
  vm.runInNewContext(app.slice(app.indexOf('  async function showSlayers'), app.indexOf('  function openUnifiedLobby')), context);
  await context.showSlayers();
  assert.deepEqual(badges, formats);
});
