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
  const opened = [];
  const context = { state, getTeamsApi: () => teams, Date,
    refreshPlayIdentity: async () => ({ pass: true, fetchedAt: Date.now() }),
    openUnifiedLobby: opts => { opened.push(opts); lobby.selectedMapName = opts.map; lobby.visibility = opts.visibility; },
    pushLobbyPlan: () => {}, renderLobbyView: () => {}, sendHubPresence: () => {}, showToast: () => {} };
  vm.runInNewContext(app.slice(app.indexOf('  const challengeTitle'), app.indexOf('  async function showSlayers')), context);
  return { lobby, context, opened, click: dataset => context.configureChallenge({ target: { dataset } }) };
}

test('Rated launch prioritizes TREASURE, defaults to Public visibility, accepts ISLANDS and ignores all other maps', async () => {
  const { lobby, context, opened, click } = room();
  await context.challengeBot();
  assert.equal(opened[0].visibility, 'public');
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
  assert.equal(roles(), 'you,bot-hard,bot-hard,open');
  assert.equal(lobby.seatTeams, teams.packPair2v2(0, 3));
  assert.ok(!context.challengeReady());
  lobby.seats[3] = { role: 'human', name: 'Bob (Guest)' };
  assert.ok(!context.challengeReady());
  lobby.seats[3].name = 'Bob';
  assert.ok(context.challengeReady());
  click({ format: '1v1' });
  assert.equal(roles(), 'you,bot-hard,bot-hard,human');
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

const slayerScript = app.slice(app.indexOf('  async function showSlayers'), app.indexOf('  function openUnifiedLobby'));
const slayerHtml = html.match(/<dialog id="slayers"[\s\S]*?<\/dialog>/)[0];
const treasure = 'TREASURE.LVL';
const islands = 'ISLANDS.LVL';
const player = (name, rating = 1342, wins = 14, losses = 3, streak = 5) =>
  ({ name, bot_challenge_rating: rating, wins, losses, streak });
const bot = (format, map, wins, losses, mode = 'highest-score') =>
  ({ format, map, wins, losses, mode, bot_tier: 'Hard', win_rate: 100 * wins / (wins + losses) });
const match = (id, format = '1v1', map = treasure, human_won = true) => ({
  id, file: id + '.antsrep', format, map, mode: 'highest-score', human_won, bot_challenge: true,
  bot_tier: 'Hard', recording: 'ok', ended: Math.floor(Date.now() / 1000) - 240, seconds: 185,
  seats: [{ name: '[ANT] Viper', score: 1320, winner: human_won },
    { name: 'CommanderBot', bot: 'Hard', score: 975, winner: !human_won }],
});

// Exercise the real renderer and click handlers against the filter values shipped in the dialog.
function element(tag, cls = '', text) {
  const children = [];
  const listeners = {};
  const attrs = {};
  const classes = new Set(cls.split(' '));
  const node = {
    tag, children, dataset: {}, open: false, parentNode: null,
    classList: { add: name => classes.add(name), contains: name => classes.has(name),
      toggle: (name, on) => on ? classes.add(name) : classes.delete(name) },
    append: (...nodes) => {
      for (const n of nodes) {
        if (n && typeof n === 'object') n.parentNode = node;
        children.push(n);
      }
    },
    appendChild: child => {
      if (child && typeof child === 'object') child.parentNode = node;
      children.push(child);
      return child;
    },
    prepend: child => {
      if (child && typeof child === 'object') child.parentNode = node;
      children.unshift(child);
    },
    replaceChild: (nextNode, oldNode) => {
      const idx = children.indexOf(oldNode);
      if (idx >= 0) {
        if (nextNode && typeof nextNode === 'object') nextNode.parentNode = node;
        if (oldNode && typeof oldNode === 'object') oldNode.parentNode = null;
        children[idx] = nextNode;
      }
      return oldNode;
    },
    replaceChildren: (...nodes) => {
      for (const c of children) if (c && typeof c === 'object') c.parentNode = null;
      children.splice(0, children.length);
      for (const n of nodes) {
        if (n && typeof n === 'object') n.parentNode = node;
        children.push(n);
      }
    },
    get textContent() {
      return String(text ?? '') + children.map(c => typeof c === 'string' ? c : c.textContent).join('');
    },
    setAttribute: (name, value) => { attrs[name] = value; },
    getAttribute: name => attrs[name],
    addEventListener(type, callback) { (listeners[type] ||= []).push(callback); },
    async dispatch(type) {
      for (const fn of listeners[type] || []) await fn({ target: node });
    },
    async click() {
      if (!this.disabled) for (const fn of listeners.click || []) await fn({ target: this });
    },
  };
  return node;
}

function findNodes(root, test) {
  const nodes = [];
  if (test(root)) nodes.push(root);
  for (const child of root.children) {
    if (typeof child !== 'string') nodes.push(...findNodes(child, test));
  }
  return nodes;
}
const byClass = (root, cls) => findNodes(root, node => node.classList.contains(cls));
const first = (root, cls) => byClass(root, cls)[0];
const action = (root, name) => findNodes(root, node => node.getAttribute('data-slayer-action') === name)[0];

function board({ players = [], bots = [], brackets, items = [], user = '', fetch, login } = {}) {
  const dialog = element('dialog');
  const body = element('div');
  const actions = element('div');
  const refresh = element('button');
  const filters = [...slayerHtml.matchAll(/data-slayer-(format|map)="([^"]+)"/g)].map(([, kind, value]) => {
    const button = element('button');
    button.dataset[kind === 'format' ? 'slayerFormat' : 'slayerMap'] = value;
    return button;
  });
  const events = [];
  const requests = [];
  dialog.showModal = () => { assert.equal(dialog.open, false); dialog.open = true; };
  dialog.close = () => { dialog.open = false; events.push('close'); };
  dialog.querySelectorAll = () => filters;
  dialog.append(refresh, ...filters, actions, body);
  const ids = { slayers: dialog, slayerResults: body, slayerActions: actions, btnRefreshSlayers: refresh };
  const state = { wsAuthenticated: Boolean(user), activeView: 'hub', settings: { serverUrl: 'https://play.example.invalid' } };
  const failedAvatars = new Set();
  const ctx = {
    state, el: element, $: id => ids[id],
    document: { createElementNS(ns, tag) { assert.equal(ns, 'http://www.w3.org/2000/svg'); return element(tag); } },
    formatMapLabel: file => file === treasure ? 'Treasure' : 'Islands',
    getActivePlayDisplayName: () => user,
    isKnownSignedIn: () => Boolean(user),
    resolveRenderableAvatarUrl: (pic, base) => {
      if (!pic || !/^[A-Za-z0-9._-]{1,64}$/.test(String(pic))) return '';
      const url = `${base}/hub/pic/${encodeURIComponent(String(pic))}.png`;
      return failedAvatars.has(url) ? '' : url;
    },
    markAvatarUrlFailed: url => failedAvatars.add(url),
    platform: {
      normalizeServerUrl: u => String(u || '').replace(/\/+$/, ''),
      fetchMatchHistory(options) {
        requests.push({ ...options });
        if (fetch) return fetch(options);
        return Promise.resolve(options.action ? { ok: true, data: { players, bots, brackets } } : { ok: true, items });
      },
    },
    showToast: () => events.push('toast'),
    handleDiscordLogin: async () => {
      events.push('login');
      user = login ? await login() : '[ANT] Viper';
      state.wsAuthenticated = Boolean(user);
      return state.wsAuthenticated;
    },
    challengeBot: () => events.push('challenge'),
    openViewer: (kind, file) => events.push([kind, file]),
    setActiveView: view => events.push(view),
    historyCtrl: {
      openMatch: (id, item) => events.push([id, item]),
      setWhoFilter: who => events.push(['filter', who]),
    },
  };
  vm.runInNewContext(slayerScript, ctx);
  const filter = async (key, value) => {
    const button = filters.find(b => b.dataset[key] === value);
    assert.ok(button, 'Missing filter ' + value);
    await button.click();
    assert.equal(button.getAttribute('aria-pressed'), 'true');
    assert.equal(filters.filter(b => b.dataset[key] && b.getAttribute('aria-pressed') === 'true').length, 1);
  };
  return { dialog, body, actions, refresh, events, requests, state, ctx, show: ctx.showSlayers,
    format: value => filter('slayerFormat', value), map: value => filter('slayerMap', value) };
}

test('Podium, signed-in identity, player records, percentages and streaks render as safe nodes', async () => {
  const user = '[ANT] Viper';
  const players = [player('Captain Red', 1500, 24, 5, 1), player(user),
    player('Viper', 1200, 4, 4, 0), player('<img src=x>', 1100, 2, 8, 2)];
  const { show, body, actions } = board({ players, user });
  await show();
  const rows = byClass(body, 'slayer-row');
  assert.equal(rows.length, 4);
  ['gold', 'silver', 'bronze', 'neutral'].forEach((metal, i) => {
    assert.equal(first(rows[i], 'rank-' + metal).textContent, '#' + (i + 1));
  });
  assert.equal(first(rows[0], 'slayer-emblem').textContent, 'CR');
  const me = rows[1];
  assert.deepEqual(byClass(body, 'is-current-user'), [me]);
  assert.equal(first(me, 'slayer-clan').textContent, '[ANT]');
  assert.equal(first(me, 'slayer-name').textContent, 'Viper');
  assert.equal(first(me, 'slayer-you').textContent, 'YOU');
  assert.equal(first(me, 'slayer-rating').textContent, '1342 ELO');
  assert.equal(first(me, 'slayer-record').textContent, '14W \u2013 3L');
  assert.equal(first(me, 'slayer-percent').textContent, '82%');
  assert.equal(first(me, 'slayer-bar').value, 82);
  assert.equal(first(rows[2], 'rate-even').textContent, '50%');
  assert.equal(first(rows[3], 'rate-loss').textContent, '20%');
  assert.equal(first(rows[3], 'slayer-name').textContent, '<img src=x>');
  assert.equal(findNodes(body, n => n.tag === 'img').length, 0);
  assert.equal(first(me, 'is-hot').textContent, '5W');
  assert.equal(findNodes(me, n => n.tag === 'svg').length, 1);
  assert.equal(first(rows[0], 'slayer-streak').textContent, '1W');
  assert.equal(first(rows[2], 'slayer-streak').textContent, '\u2014');
  assert.equal(byClass(body, 'is-hot').length, 2);
  assert.equal(first(actions, 'slayer-self').textContent, 'Your Rank #2 \u00b7 1342');
});

test('All 12 format and map combinations use the exact ranking and weighted Hard Bot totals without refetching', async () => {
  const bots = [bot('1v1', treasure, 18, 12), bot('1v1', treasure, 0, 1, '187'),
    bot('1v1', islands, 6, 1), bot('2v2', treasure, 5, 4), bot('2v2', islands, 3, 8),
    bot('1v2', treasure, 15, 1), bot('1v2', islands, 9, 0)];
  const formats = ['all', '1v1', '2v2', '1v2'];
  const maps = ['all', treasure, islands];
  const brackets = {};
  for (const f of formats) for (const m of maps) brackets[f + '|' + m] = [player(f + '|' + m)];
  const b = board({ players: [player('Champion')], user: 'Champion', brackets,
    bots: [...bots, { ...bots[0], bot_tier: 'Easy' }] });
  await b.show();
  for (const f of formats) {
    await b.format(f);
    for (const m of maps) {
      await b.map(m);
      const overall = f === 'all' && m === 'all';
      assert.equal(first(b.body, 'slayer-name').textContent, overall ? 'Champion' : f + '|' + m);
      assert.equal(first(b.actions, 'slayer-self').textContent, overall ? 'Your Rank #1 \u00b7 1342' : 'Unranked');
      const filtered = bots.filter(row => (f === 'all' || f === row.format) && (m === 'all' || m === row.map));
      const wins = filtered.reduce((n, row) => n + row.wins, 0);
      const losses = filtered.reduce((n, row) => n + row.losses, 0);
      const total = wins + losses;
      const summary = first(b.body, 'slayer-bots');
      const tiles = byClass(summary, 'slayer-metric');
      assert.equal(tiles[0].textContent, 'Bot Win Rate' + Math.round(wins / total * 100) + '%');
      assert.equal(tiles[1].textContent, 'Bot Record' + wins + 'W \u2013 ' + losses + 'L');
      assert.equal(tiles[2].textContent, 'Human Victories' + losses);
      assert.equal(tiles[3].textContent, 'Council Replays Logged' + total);
      assert.ok(summary.textContent.includes(total + ' Matches Logged for Bot Council'));
      assert.equal(byClass(summary, 'slayer-breakdown').length, filtered.length);
      if (f !== 'all') assert.ok(b.body.textContent.includes(f === '1v2' ? 'vs 1350 Elo' : 'vs 1200 Elo'));
    }
  }
  assert.equal(b.requests.length, 2);
  assert.match(b.body.textContent, /Top Bot Slayers \u00b7 1v2 \u00b7 Islands/);
  await b.refresh.click();
  assert.equal(b.requests.length, 4);
  assert.equal(first(b.body, 'slayer-name').textContent, '1v2|ISLANDS.LVL');
});

test('Recent matches filter both dimensions, cap at six, and close before opening replay or stats', async () => {
  const item = { ...match('coop', '2v2', islands, false), file: 'coop-watch.antsrep', mode: '187',
    seconds: undefined, turns: 2240 };
  const items = [...Array.from({ length: 7 }, (_, i) => match(String(i))), match('other', '2v2'), item];
  const b = board({ items });
  await b.show();
  assert.deepEqual(b.requests, [{ action: 'slayers' }, { who: 'challenge', limit: 24, offset: 0 }]);
  assert.equal(byClass(b.body, 'slayer-match').length, 6);
  assert.match(first(b.body, 'slayer-match').textContent, /Human Win1v1TreasureHighest Score4m ago .*3:05/);
  await b.format('2v2');
  assert.equal(byClass(b.body, 'slayer-match').length, 2);
  await b.map(islands);
  const rows = byClass(b.body, 'slayer-match');
  assert.equal(rows.length, 1);
  assert.match(rows[0].textContent, /Bot Win2v2Islands1874m ago .*1:52/);
  assert.deepEqual(first(rows[0], 'slayer-scores').children.map(c => c.textContent), ['[ANT] Viper1,320', 'vs', 'CommanderBot975']);
  await action(rows[0], 'replay').click();
  assert.deepEqual(b.events, ['close', ['replay', item.file]]);
  assert.equal(b.dialog.open, false);
  await b.show();
  await b.format('1v2');
  assert.match(first(b.body, 'slayer-fallback').textContent, /Showing all formats and maps/);
  assert.equal(byClass(b.body, 'slayer-match').length, 6);
  await action(b.body, 'stats').click();
  assert.deepEqual(b.events.slice(-3), ['close', 'history', [items[0].id, items[0]]]);
  assert.equal(b.dialog.open, false);
  await b.show();
  await b.refresh.click();
  assert.equal(b.requests.length, 8, 'Reopening must not duplicate listeners');
});

function assertScorePills(row, labels, values) {
  const scores = first(row, 'slayer-scores');
  const pills = byClass(scores, 'slayer-score');
  const vs = first(scores, 'slayer-vs');
  assert.equal(pills.length, 2);
  assert.deepEqual(scores.children, [pills[0], vs, pills[1]]);
  assert.equal(vs.textContent, 'vs');
  assert.equal(vs.getAttribute('aria-hidden'), 'true');
  assert.deepEqual(pills.map(pill => first(pill, 'slayer-score-label').textContent), labels);
  assert.deepEqual(pills.map(pill => first(pill, 'slayer-score-value').textContent), values);
  return pills;
}

function assertBreakdown(pill, text) {
  const tip = first(pill, 'slayer-score-tip');
  assert.equal(pill.classList.contains('is-team-score'), Boolean(text));
  assert.equal(pill.getAttribute('tabindex'), text ? '0' : undefined);
  assert.equal(pill.title, text);
  assert.equal(tip?.textContent, text);
  if (text) {
    assert.equal(tip.getAttribute('role'), 'tooltip');
    const label = first(pill, 'slayer-score-label').textContent;
    const score = first(pill, 'slayer-score-value').textContent;
    assert.equal(pill.getAttribute('aria-label'), label + ' ' + score + ' (' + text + ')');
  }
}

test('1v2 resolves ranked rows by seat ID, puts the human first and explains the winning bot total', async () => {
  const item = { ...match('solo', '1v2', treasure, false),
    seats: [{ seat: 2, name: 'Cicada', bot: 'Hard', score: 475 },
      { seat: 0, name: 'dAwGy', bot: '', score: 2695 },
      { seat: 1, name: 'Gusty', bot: 'Hard', score: 2470 }],
    rows: [{ seats: [1, 2], score: 2945, winner: true }, { seats: [0], score: 2695, winner: false }] };
  const b = board({ items: [item] });
  await b.show();
  const [human, bots] = assertScorePills(b.body, ['dAwGy', 'Hard Bots'], ['2,695', '2,945']);
  assertBreakdown(human);
  assertBreakdown(bots, 'Gusty 2,470 \u00b7 Cicada 475');
  assert.equal(first(human, 'slayer-win'), undefined);
  assert.equal(first(bots, 'slayer-win'), first(bots, 'slayer-score-value'));
});

test('2v2 Co-op shows both breakdowns, sums omitted scores and explains adjusted team totals', async () => {
  const item = { ...match('coop', '2v2'),
    seats: [{ name: 'PlayerA', score: 3200, winner: true }, { name: 'Gusty', bot: 'Hard', score: 2800 },
      { name: 'Cicada', bot: 'Hard', score: 2010 }, { name: 'PlayerB', score: 2000, winner: true }],
    rows: [{ seats: [0, 3], score: 5200, winner: true }, { seats: [1, 2], score: 4810, winner: false }] };
  const adjusted = { ...item, id: 'adjusted', rows: [{ seats: [0, 3] }, { seats: [1, 2], score: 4830 }] };
  const b = board({ items: [item, adjusted] });
  await b.show();
  const [normal, shared] = byClass(b.body, 'slayer-match');
  const names = ['PlayerA + PlayerB', 'Hard Bots'];
  const [humans, bots] = assertScorePills(normal, names, ['5,200', '4,810']);
  assertBreakdown(humans, 'PlayerA 3,200 \u00b7 PlayerB 2,000');
  assertBreakdown(bots, 'Gusty 2,800 \u00b7 Cicada 2,010');
  const [summed, adjustedBots] = assertScorePills(shared, names, ['5,200', '4,830']);
  assertBreakdown(summed, humans.title);
  assert.equal(first(summed, 'slayer-win'), first(summed, 'slayer-score-value'));
  assertBreakdown(adjustedBots, 'Gusty 2,800 \u00b7 Cicada 2,010 \u00b7 Team total 4,830');
});

test('Missing or invalid team rows group legacy seats by side and supply missing names', async () => {
  const item = { ...match('legacy', '1v2'),
    seats: [{ name: '', bot: 'Hard', color: 'Red', score: 175 }, { name: '', color: 'Blue', score: 3100 },
      { name: 'Cicada', bot: 'Hard', score: 820 }] };
  const b = board({ items: [item, { ...item, id: 'invalid', rows: [{ seats: [] }, { seats: [0, 2] }] }] });
  await b.show();
  const rows = byClass(b.body, 'slayer-match');
  assert.equal(rows.length, 2);
  for (const row of rows) {
    const [human, bots] = assertScorePills(row, ['Blue', 'Hard Bots'], ['3,100', '995']);
    assertBreakdown(human);
    assertBreakdown(bots, 'CommanderBot 175 \u00b7 Cicada 820');
  }
});

test('1v1 keeps individual scores and no team tooltips even with bots listed first', async () => {
  const item = match('duel');
  item.seats.reverse();
  item.rows = [{ seats: [0], score: 975 }, { seats: [1], score: 1320 }];
  const b = board({ items: [item] });
  await b.show();
  const pills = assertScorePills(b.body, ['[ANT] Viper', 'CommanderBot'], ['1,320', '975']);
  for (const pill of pills) assertBreakdown(pill);
  assert.equal(first(pills[0], 'slayer-win'), first(pills[0], 'slayer-score-value'));
});

const matches = count => Array.from({ length: count }, (_, i) => {
  const item = match('game-' + i);
  item.seats[0].name = 'Player ' + (i + 1);
  return item;
});
const historyBoard = fetchPage => board({ fetch: opts => opts.action
  ? { ok: true, data: { players: [], bots: [] } } : fetchPage(opts) });
const pageInfo = b => first(b.body, 'slayer-pager-info').textContent;
const nextPage = b => action(b.body, 'next-page').click();
const prevPage = b => action(b.body, 'prev-page').click();

test('Six-match pages follow raw offsets, preserve scroll and reuse buffered matches for Prev and filters', async () => {
  const items = matches(14);
  const b = historyBoard(({ offset }) => ({ ok: true, items: items.slice(offset, offset + 6), count: items.length }));
  await b.show();
  assert.equal(pageInfo(b), 'Showing 1\u20136 of 14 \u00b7 Page 1 of 3');
  assert.equal(action(b.body, 'prev-page').disabled, true);
  assert.equal(action(b.body, 'next-page').disabled, false);
  assert.equal(byClass(b.body, 'slayer-match').length, 6);
  b.body.scrollTop = 345;
  await nextPage(b);
  assert.equal(b.body.scrollTop, 345);
  assert.equal(pageInfo(b), 'Showing 7\u201312 of 14 \u00b7 Page 2 of 3');
  assert.equal(first(b.body, 'slayer-score-label').textContent, 'Player 7');
  assert.equal(action(b.body, 'prev-page').disabled, false);
  await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 13\u201314 of 14 \u00b7 Page 3 of 3');
  assert.equal(byClass(b.body, 'slayer-match').length, 2);
  assert.equal(action(b.body, 'next-page').disabled, true);
  assert.equal(b.body.scrollTop, 345);
  assert.deepEqual(b.requests.slice(1), [0, 6, 12].map(offset =>
    ({ who: 'challenge', limit: 24, offset })));
  b.body.scrollTop = 215;
  await prevPage(b);
  assert.equal(b.body.scrollTop, 215);
  assert.equal(pageInfo(b), 'Showing 7\u201312 of 14 \u00b7 Page 2 of 3');
  await b.format('1v1');
  assert.equal(pageInfo(b), 'Showing 1\u20136 of 14 \u00b7 Page 1 of 3');
  await nextPage(b);
  await b.map(treasure);
  assert.equal(pageInfo(b), 'Showing 1\u20136 of 14 \u00b7 Page 1 of 3');
  assert.equal(b.requests.length, 4);
});

test('A full batch supports four pages locally before Next requests the remaining matches', async () => {
  const items = matches(29);
  const b = historyBoard(({ offset, limit }) => ({ ok: true, items: items.slice(offset, offset + limit), count: 29 }));
  await b.show();
  for (let page = 1; page < 4; page++) await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 19\u201324 of 29 \u00b7 Page 4 of 5');
  assert.equal(b.requests.length, 2);
  await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 25\u201329 of 29 \u00b7 Page 5 of 5');
  assert.equal(b.requests[2].offset, 24);
  assert.equal(action(b.body, 'next-page').disabled, true);
});

test('Sparse brackets hide unknown totals and fetch at most three batches per Next click', async () => {
  const items = matches(31);
  for (const [i, item] of items.entries()) if (i === 0 || i >= 24) item.map = islands;
  const b = historyBoard(({ offset }) => ({ ok: true, items: items.slice(offset, offset + 6), count: items.length }));
  await b.show();
  await b.map(islands);
  assert.equal(pageInfo(b), 'Showing 1\u20131 \u00b7 Page 1');
  assert.equal(b.requests.length, 2);
  await nextPage(b);
  assert.deepEqual(b.requests.slice(1).map(req => req.offset), [0, 6, 12, 18]);
  assert.equal(pageInfo(b), 'Showing 1\u20131 \u00b7 Page 1');
  assert.equal(action(b.body, 'next-page').disabled, false);
  await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 7\u20138 of 8 \u00b7 Page 2 of 2');
  assert.equal(action(b.body, 'next-page').disabled, true);
  assert.equal(first(b.body, 'slayer-score-label').textContent, 'Player 30');
});

test('Raw offsets include duplicates and ineligible rows while the buffer keeps only unique decided Hard matches', async () => {
  const items = matches(8);
  items[1].id = '';
  const raw = [...items.slice(0, 6), items[0], items[1], { ...match('easy'), bot_tier: 'Easy' },
    { ...match('draw'), human_won: null }, { ...match('casual'), bot_challenge: false }, ...items.slice(6)];
  const b = historyBoard(({ offset }) => ({ ok: true, items: raw.slice(offset, offset + 6), count: raw.length }));
  await b.show();
  await nextPage(b);
  assert.deepEqual(b.requests.slice(1).map(req => req.offset), [0, 6, 12]);
  assert.equal(pageInfo(b), 'Showing 7\u20138 of 8 \u00b7 Page 2 of 2');
  assert.equal(first(b.body, 'slayer-score-label').textContent, 'Player 7');
});

test('Repeated or empty batches stop pagination, and an absent count allows only local paging', async () => {
  const items = matches(6);
  for (const older of [items, []]) {
    const b = historyBoard(({ offset }) => ({ ok: true, items: offset ? older : items, count: 80 }));
    await b.show();
    await nextPage(b);
    assert.equal(b.requests.length, 3);
    assert.equal(pageInfo(b), 'Showing 1\u20136 of 6 \u00b7 Page 1 of 1');
    assert.equal(action(b.body, 'next-page').disabled, true);
  }
  const local = board({ items: matches(8) });
  await local.show();
  await nextPage(local);
  assert.equal(byClass(local.body, 'slayer-match').length, 2);
  assert.equal(action(local.body, 'next-page').disabled, true);
  assert.equal(local.requests.length, 2);
});

test('Loading disables both controls, failed pages retain the buffer and Next retries the same offset', async () => {
  const items = matches(15);
  let rejectPage;
  const pending = new Promise((resolve, reject) => { rejectPage = reject; });
  let fail = true;
  const b = historyBoard(({ offset }) => offset && fail ? pending
    : { ok: true, items: items.slice(offset, offset + 12), count: items.length });
  await b.show();
  await nextPage(b);
  b.body.scrollTop = 182;
  const loading = nextPage(b);
  assert.equal(pageInfo(b), 'Loading older matches\u2026');
  assert.equal(b.body.scrollTop, 182);
  assert.equal(action(b.body, 'prev-page').disabled, true);
  assert.equal(action(b.body, 'next-page').disabled, true);
  rejectPage(new Error('offline'));
  await loading;
  assert.match(pageInfo(b), /retry/i);
  assert.equal(first(b.body, 'slayer-score-label').textContent, 'Player 7');
  assert.equal(action(b.body, 'next-page').disabled, false);
  fail = false;
  await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 13\u201315 of 15 \u00b7 Page 3 of 3');
  assert.deepEqual(b.requests.slice(1).map(req => req.offset), [0, 12, 12]);
  assert.equal(b.body.scrollTop, 182);
});

test('A late page cannot change the selected bracket, a refreshed board or a closed dialog', async () => {
  for (const change of ['filter', 'refresh', 'close']) {
    const items = matches(12);
    let resolvePage;
    const pending = new Promise(resolve => { resolvePage = resolve; });
    const b = historyBoard(({ offset }) => offset ? pending : { ok: true, items: items.slice(0, 6), count: 12 });
    await b.show();
    const loading = nextPage(b);
    if (change === 'filter') await b.format('1v1');
    if (change === 'refresh') await b.refresh.click();
    if (change === 'close') b.dialog.close();
    const before = b.body.textContent;
    resolvePage({ ok: true, items: items.slice(6), count: 12 });
    await loading;
    assert.equal(b.body.textContent, before);
    assert.equal(first(b.body, 'slayer-score-label').textContent, 'Player 1');
    if (change !== 'close') assert.equal(action(b.body, 'next-page').disabled, false);
  }
});

test('View all in Match History closes the leaderboard and applies the challenge filter before navigation', async () => {
  const b = board({ items: [match('one')] });
  await b.show();
  const heading = first(first(b.body, 'slayer-history'), 'slayer-heading');
  const viewAll = action(heading, 'view-all-history');
  assert.equal(viewAll.textContent, 'View all in Match History');
  assert.equal(viewAll.disabled, false);
  await viewAll.click();
  assert.equal(b.dialog.open, false);
  assert.deepEqual(b.events, ['close', ['filter', 'challenge'], 'history']);

  const unavailable = board();
  delete unavailable.ctx.setActiveView;
  await unavailable.show();
  assert.equal(action(unavailable.body, 'view-all-history').disabled, true);
});

test('Match History setWhoFilter clears searches, resets pagination and closes the active detail', async () => {
  const requests = [];
  const challenge = element('button');
  challenge.setAttribute('data-who', 'challenge');
  const field = () => ({ addEventListener(type, handler) { this[type] = handler; } });
  const ids = {
    historyFilterControls: element('div'), historyNext: element('button'), historyDetail: element('div'),
    historyWhoTabs: { ...field(), querySelectorAll: () => [challenge] },
    historySearchInput: field(), historyModeSelect: field(), historyFormatSelect: field(), historySortSelect: field(),
  };
  let timer;
  let destroyed = false;
  const ctx = {
    document: { getElementById: id => ids[id], addEventListener() {} },
    setTimeout: fn => { timer = fn; return 1; },
    clearTimeout: id => { assert.equal(id, 1); timer = null; },
    AntsMatchDetail: { renderMatchDetail: () => ({ destroy() { destroyed = true; } }) },
  };
  vm.runInNewContext(read('match_history.js'), ctx);
  const ctrl = ctx.AntsMatchHistory.createMatchHistoryController({
    platform: { fetchMatchHistory(opts) { requests.push({ ...opts }); return { ok: true, items: [], count: 105 }; } },
  });
  await ctrl.refresh();
  for (const [input, value] of [[ids.historyModeSelect, '187'], [ids.historyFormatSelect, 'team'], [ids.historySortSelect, 'old']]) {
    input.value = value;
    input.change();
  }
  ctrl.setPlayerFilter('Viper');
  await ids.historyNext.click();
  assert.equal(requests.at(-1).offset, 50);
  assert.equal(requests.at(-1).q, 'Viper');
  await ctrl.openMatch('previous', match('previous'));
  assert.equal(ctrl.getActiveMatchId(), 'previous');
  ids.historySearchInput.value = 'pending';
  ids.historySearchInput.input();
  assert.equal(typeof timer, 'function');
  const before = requests.length;
  ctrl.setWhoFilter('challenge');
  const expected = { who: 'challenge', q: '', mode: 'all', format: 'all', sort: 'new' };
  assert.equal(requests.length, before, 'Navigation owns the next refresh');
  assert.deepEqual({ ...ctrl.getFilters() }, expected);
  assert.equal(ctrl.getPlayerFilter(), '');
  assert.equal(ctrl.getActiveMatchId(), '');
  assert.equal(destroyed, true);
  assert.equal(timer, null);
  assert.equal(ids.historySearchInput.value, '');
  assert.equal(challenge.getAttribute('aria-pressed'), 'true');
  await ctrl.refresh();
  assert.deepEqual(requests.at(-1), { limit: 50, offset: 0, ...expected });
  for (const who of ['people', 'computers', 'all', 'unknown']) {
    ctrl.setWhoFilter(who);
    assert.equal(ctrl.getFilters().who, who === 'unknown' ? 'all' : who);
  }
});

test('Old and removed recordings keep stats, missing filenames use the canonical replay name', async () => {
  const b = board({ items: [{ ...match('old'), recording: 'old' }, { ...match('gone'), recording: 'removed' },
    { ...match('ready'), file: '' }, { ...match('unrated'), bot_challenge: false }] });
  await b.show();
  const rows = byClass(b.body, 'slayer-match');
  assert.equal(rows.length, 3);
  for (const row of rows.slice(0, 2)) {
    assert.equal(action(row, 'replay').disabled, true);
    assert.equal(action(row, 'stats').disabled, false);
  }
  await action(rows[2], 'replay').click();
  assert.deepEqual(b.events, ['close', ['replay', 'ready.antsrep']]);
});

test('Sign-in CTAs open login directly and refresh the same bracket with the signed-in rank', async () => {
  const b = board({ brackets: { '1v2|all': [player('[ANT] Viper')] } });
  await b.show();
  assert.equal(action(b.actions, 'signin').textContent, 'Sign in');
  assert.equal(action(b.body, 'signin').textContent, 'Sign in to Play Rated');
  assert.equal(action(first(b.body, 'slayer-ranks'), 'signin').textContent, 'Sign in to Compete');
  assert.equal(action(first(b.body, 'slayer-history'), 'signin').textContent, 'Sign in');
  await b.format('1v2');
  await action(b.body, 'signin').click();
  assert.deepEqual(b.events, ['close', 'login']);
  assert.equal(b.dialog.open, true);
  assert.equal(action(b.body, 'signin'), undefined);
  assert.equal(first(b.actions, 'slayer-self').textContent, 'Your Rank #1 \u00b7 1342');
  await action(b.actions, 'challenge').click();
  assert.deepEqual(b.events.slice(-2), ['close', 'challenge']);
  const canceled = board({ login: () => '' });
  await canceled.show();
  await action(canceled.actions, 'signin').click();
  assert.equal(canceled.dialog.open, true);
  assert.ok(action(canceled.body, 'signin'));
  assert.deepEqual(canceled.events, ['close', 'login']);
});

test('Signed-out Challenge the Bots calls login directly and only launches on success', async () => {
  const { context, lobby } = room();
  const events = [];
  context.showToast = () => events.push('toast');
  context.state.wsAuthenticated = false;
  context.handleDiscordLogin = async () => { events.push('login'); return events.length === 2; };
  await context.challengeBot();
  assert.deepEqual(events, ['login']);
  assert.equal(lobby.selectedMapName, undefined);
  await context.challengeBot();
  assert.deepEqual(events, ['login', 'login']);
  assert.equal(lobby.selectedMapName, treasure);
});

test('Missing brackets stay empty, offer Overall and let a signed-in player start the first match', async () => {
  const b = board({ players: [player('Ava')], user: 'Ace' });
  await b.show();
  await b.map(islands);
  assert.equal(byClass(b.body, 'slayer-row').length, 0);
  assert.match(b.body.textContent, /No rankings in this bracket/);
  assert.equal(first(b.body, 'rate-empty').textContent, '\u2014');
  assert.doesNotMatch(b.body.textContent, /NaN|Infinity/);
  assert.equal(action(b.body, 'overall').textContent, 'Show Overall Standings');
  await action(b.body, 'overall').click();
  assert.equal(first(b.body, 'slayer-name').textContent, 'Ava');
  assert.equal(action(b.body, 'overall'), undefined);
  const empty = board({ user: 'Ace' });
  await empty.show();
  assert.match(empty.body.textContent, /No ranked players yet/);
  assert.equal(action(first(empty.body, 'slayer-ranks'), 'challenge').textContent, 'Challenge the Bots');
  assert.equal(action(first(empty.body, 'slayer-history'), 'challenge').textContent, 'Challenge the Bots');
  await action(first(empty.body, 'slayer-history'), 'challenge').click();
  assert.deepEqual(empty.events, ['close', 'challenge']);
});

test('Requests start together, errors are inline and Retry works even when match history fails', async () => {
  let resolve;
  const pending = new Promise(done => { resolve = done; });
  let attempts = 0;
  const b = board({ fetch: options => {
    if (!options.action) throw new Error('history offline');
    if (++attempts === 1) return pending;
    return { ok: true, data: { players: [player('Back online')], bots: [] } };
  } });
  const loading = b.show();
  assert.equal(b.requests.length, 2);
  assert.equal(b.body.getAttribute('aria-busy'), 'true');
  assert.match(b.body.textContent, /Loading standings/);
  assert.equal(b.refresh.disabled, true);
  resolve({ ok: false });
  await loading;
  assert.match(b.body.textContent, /Standings unavailable/);
  assert.equal(action(b.body, 'retry').textContent, 'Retry');
  await action(b.body, 'retry').click();
  assert.equal(first(b.body, 'slayer-name').textContent, 'Back online');
  assert.match(b.body.textContent, /Recent matches unavailable/);
  assert.equal(b.body.getAttribute('aria-busy'), 'false');
  assert.equal(b.refresh.disabled, false);
  assert.deepEqual(b.events, []);
});

test('Closing and reopening ignores stale standings even when the first request resolves last', async () => {
  let resolve;
  const pending = new Promise(done => { resolve = done; });
  const result = name => ({ ok: true, data: { players: [player(name)], bots: [] } });
  let count = 0;
  const b = board({ fetch: opts => opts.action && ++count === 1 ? pending : result('Latest') });
  const firstLoad = b.show();
  b.dialog.close();
  await b.show();
  resolve(result('Stale'));
  await firstLoad;
  assert.equal(first(b.body, 'slayer-name').textContent, 'Latest');
  assert.match(b.body.textContent, /Recent matches unavailable/);
});

test('Flexible challengeFormat allows arbitrary valid human-vs-Hard-bot seat and color layouts while blocking invalid teams', () => {
  const seat = role => ({ role });
  const t2Pair = (a, b) => teams.setSeatTeam(teams.setSeatTeam(0, a, 2), b, 2);

  // 1v1 in arbitrary seats (Blue vs Black, Red vs Green)
  assert.equal(teams.challengeFormat([seat('empty'), seat('empty'), seat('you'), seat('bot-hard')], 0), '1v1');
  assert.equal(teams.challengeFormat([seat('bot-hard'), seat('you'), seat('empty'), seat('empty')], 0), '1v1');
  assert.equal(teams.challengeFormat([seat('bot-hard'), seat('you'), seat('empty'), seat('empty')], teams.packSinglePair(0, 1)), '');
  assert.equal(teams.challengeFormat([seat('you'), seat('bot-medium'), seat('empty'), seat('empty')], 0), '');
  assert.equal(teams.challengeFormat([seat('you'), seat('bot-hard'), seat('open'), seat('empty')], 0), '');

  // 1v2 in arbitrary seats (e.g. Red human vs Green + Black bots on Team 1 or Team 2)
  const redVsGreenBlack = [seat('bot-hard'), seat('you'), seat('empty'), seat('bot-hard')];
  assert.equal(teams.challengeFormat(redVsGreenBlack, teams.packSinglePair(0, 3)), '1v2');
  assert.equal(teams.challengeFormat(redVsGreenBlack, t2Pair(0, 3)), '1v2');
  assert.equal(teams.challengeFormat(redVsGreenBlack, 0), '', '1v2 FFA must be rejected');
  assert.equal(teams.challengeFormat(redVsGreenBlack, teams.packSinglePair(0, 1)), '', 'human teamed with bot must be rejected');
  assert.equal(teams.challengeFormat(redVsGreenBlack, teams.packTrio(0, 1, 3)), '', 'trio must be rejected');

  // 2v2 Co-op in arbitrary seats (Red + Blue humans vs Green + Black bots, either team slot, open partner allowed)
  const redBlueCoop = [seat('bot-hard'), seat('you'), seat('human'), seat('bot-hard')];
  assert.equal(teams.challengeFormat(redBlueCoop, teams.packPair2v2(1, 2)), '2v2');
  assert.equal(teams.challengeFormat(redBlueCoop, teams.packPair2v2(0, 3)), '2v2');
  assert.equal(teams.challengeFormat([seat('bot-hard'), seat('you'), seat('open'), seat('bot-hard')], teams.packPair2v2(1, 2)), '2v2');
  assert.equal(teams.challengeFormat(redBlueCoop, 0), '', '2v2 FFA must be rejected');
  assert.equal(teams.challengeFormat(redBlueCoop, teams.packPair2v2(0, 1)), '', 'mixed human+bot teams must be rejected');

  // 2v2 with Hard Bot teammate (1 human + 1 Hard bot vs 2 Hard bots)
  const botAlly2v2 = [seat('bot-hard'), seat('you'), seat('bot-hard'), seat('bot-hard')];
  assert.equal(teams.challengeFormat(botAlly2v2, teams.packPair2v2(1, 3)), '2v2');
  assert.equal(teams.challengeFormat(botAlly2v2, teams.packPair2v2(0, 2)), '2v2');
  assert.equal(teams.challengeFormat(botAlly2v2, teams.packTrio(0, 2, 3)), '', '3v1 trio must be rejected');
  assert.equal(teams.challengeFormat(botAlly2v2, teams.packSinglePair(1, 3)), '', '2v1v1 must be rejected');
  assert.equal(teams.challengeFormat(botAlly2v2, 0), '', '4-seat FFA with 3 bots must be rejected');
  assert.equal(
    teams.challengeFormat([seat('bot-hard'), seat('you'), seat('bot-hard'), seat('bot-medium')], teams.packPair2v2(1, 3)),
    '',
    'Medium bot teammate must be rejected'
  );
});

test('#780 clicking inactive Black swatch in 1v2 enables Red vs Green + Black and 2v2 Bot Ally renders team breakdown', async () => {
  const seat = role => ({ role });
  // 1. 1v2 direct 1-click swap: Red (you) vs Green + Blue (Team 1), Black inactive -> click Black in Team 1 -> Red vs Green + Black
  const seats1v2 = [seat('bot-hard'), seat('you'), seat('bot-hard'), seat('empty')];
  const swapped = teams.activateSeatForTeam(seats1v2, teams.packSinglePair(0, 2), 3, teams.SEAT_TEAM.TEAM1, { defaultRole: 'bot-hard' });
  assert.equal(swapped.action, 'swap');
  assert.equal(swapped.sourceSeat, 2);
  assert.deepEqual(swapped.seats.map(s => s.role), ['bot-hard', 'you', 'empty', 'bot-hard']);
  assert.equal(teams.challengeFormat(swapped.seats, swapped.seatTeams), '1v2');

  // 2. 1v2 move unassigned solo bot: Green on Team 1, Blue unchecked (solo bot), click Black in Team 1 -> Red vs Green + Black
  const moved = teams.activateSeatForTeam(seats1v2, teams.setSeatTeam(0, 0, teams.SEAT_TEAM.TEAM1), 3, teams.SEAT_TEAM.TEAM1, { defaultRole: 'bot-hard' });
  assert.equal(moved.action, 'move');
  assert.equal(moved.sourceSeat, 2);
  assert.deepEqual(moved.seats.map(s => s.role), ['bot-hard', 'you', 'empty', 'bot-hard']);
  assert.equal(teams.challengeFormat(moved.seats, moved.seatTeams), '1v2');

  // 3. Expanding 1v2 -> 2v2 with Hard Bot teammate by clicking Black in Team 2 (with Red on Team 2)
  const packedT2Red = teams.setSeatTeam(teams.packSinglePair(0, 2), 1, teams.SEAT_TEAM.TEAM2);
  const expanded = teams.activateSeatForTeam(seats1v2, packedT2Red, 3, teams.SEAT_TEAM.TEAM2, { defaultRole: 'bot-hard' });
  assert.equal(expanded.action, 'activate');
  assert.equal(expanded.sourceSeat, -1);
  assert.deepEqual(expanded.seats.map(s => s.role), ['bot-hard', 'you', 'bot-hard', 'bot-hard']);
  assert.equal(teams.challengeFormat(expanded.seats, expanded.seatTeams), '2v2');

  // 4. Recent Rated Matches renders 1 Human + 1 Hard Bot vs 2 Hard Bots with team scores + individual hover breakdown
  const botAllyMatch = {
    id: 'ally-2v2',
    file: 'ally-2v2.antsrep',
    format: '2v2',
    map: treasure,
    mode: 'highest-score',
    human_won: true,
    bot_challenge: true,
    bot_tier: 'Hard',
    ended: Math.floor(Date.now() / 1000) - 90,
    seconds: 410,
    seats: [
      { seat: 1, name: 'Ace', bot: '', score: 1120, winner: true },
      { seat: 3, name: 'Bot (Hard)', bot: 'Hard', score: 980, winner: true },
      { seat: 0, name: 'Bot (Hard)', bot: 'Hard', score: 850, winner: false },
      { seat: 2, name: 'Bot (Hard)', bot: 'Hard', score: 900, winner: false },
    ],
    rows: [
      { seats: [1, 3], score: 2100, winner: true },
      { seats: [0, 2], score: 1750, winner: false },
    ],
  };
  const b = board({ items: [botAllyMatch] });
  await b.show();
  const chips = byClass(first(b.body, 'slayer-match'), 'slayer-score');
  assert.equal(chips.length, 2);
  assert.equal(first(chips[0], 'slayer-score-label').textContent, 'Ace + Bot (Hard)');
  assert.equal(first(chips[0], 'slayer-score-value').textContent, '2,100');
  assert.equal(chips[0].title, 'Ace 1,120 \u00b7 Bot (Hard) 980');
  assert.equal(first(chips[1], 'slayer-score-label').textContent, 'Hard Bots');
  assert.equal(first(chips[1], 'slayer-score-value').textContent, '1,750');
  assert.equal(chips[1].title, 'Bot (Hard) 850 \u00b7 Bot (Hard) 900');

  // 5. All 3 button labels use 'Challenge the Bots' while mode title stays 'Rated Bot Challenge'
  assert.match(html, /id="btnChallenge"[^>]*>Challenge the Bots<\/button>/);
  assert.doesNotMatch(html + app, /Challenge the Bot(?!s)/);
  assert.match(html, /<h2>Rated Bot Challenge<\/h2>/);
});

test('#780 leaderboard renders 187 mode badge and human forfeit losses while filtering non-forfeit cuts', async () => {
  const decided187 = { ...match('win-187', '1v1', treasure, true), mode: '187', result: 'decided' };
  const forfeit187 = {
    ...match('quit-187', '1v1', treasure, false),
    mode: '187',
    result: 'cut',
    quitter: 0,
    turns: 700,
    seconds: 35,
    seats: [
      { seat: 0, name: 'Ace', bot: '', left: true, score: 3, winner: false },
      { seat: 1, name: 'Bot (Hard)', bot: 'Hard', left: false, score: 6, winner: true },
    ],
  };
  const earlyCut = { ...forfeit187, id: 'early-cut', turns: 100, seconds: 5 };
  const crashCut = {
    ...forfeit187,
    id: 'crash-cut',
    quitter: null,
    seats: [
      { seat: 0, name: 'Ace', bot: '', left: false, score: 3, winner: false },
      { seat: 1, name: 'Bot (Hard)', bot: 'Hard', left: false, score: 6, winner: true },
    ],
  };
  const drawMatch = { ...match('draw-187', '1v1', treasure, false), mode: '187', result: 'draw' };

  const b = board({
    bots: [bot('1v1', treasure, 3, 2, '187')],
    items: [decided187, forfeit187, earlyCut, crashCut, drawMatch],
  });
  await b.show();
  assert.equal(first(b.body, 'slayer-mode-187').textContent, '187');
  const rows = byClass(b.body, 'slayer-match');
  assert.equal(rows.length, 2, 'only decided 187 and valid human forfeit appear in Recent Rated Matches');
  assert.equal(first(rows[0], 'slayer-mode-187').textContent, '187');
  assert.equal(first(rows[0], 'slayer-forfeit'), undefined);
  assert.equal(first(rows[1], 'slayer-mode-187').textContent, '187');
  assert.equal(first(rows[1], 'slayer-forfeit').textContent, 'Forfeit');
});

test('In-room Rated Bot Challenge toggle applies defaults, keeps Public visibility, preserves custom sides, and restores title on off', async () => {
  const { lobby, context, opened } = room();
  lobby.roomTitle = 'Friday Casual';
  lobby.visibility = 'public';
  lobby.selectedMapName = 'SMALL.LVL';
  lobby.fog = true;
  lobby.exploredStart = true;
  lobby.gameMode = '187';
  lobby.seatTeams = 0;

  assert.equal(await context.toggleRatedChallenge(true), true);
  assert.equal(lobby.roomTitle, 'Rated Bot Challenge');
  assert.equal(lobby.visibility, 'public');
  assert.equal(lobby.selectedMapName, 'TREASURE.LVL');
  assert.equal(lobby.fog, false);
  assert.equal(lobby.exploredStart, false);
  assert.equal(lobby.gameMode, 'highest-score');
  assert.equal(teams.challengeFormat(lobby.seats, lobby.seatTeams), '1v1');
  assert.equal(context.challengeReady(), true);

  // Turning off restores the original room title without wiping visibility or seats
  assert.equal(await context.toggleRatedChallenge(false), true);
  assert.equal(lobby.roomTitle, 'Friday Casual');
  assert.equal(lobby.visibility, 'public');

  // Custom valid 1v2 setup (Red vs Green + Black on ISLANDS) is preserved when toggled back on
  lobby.selectedMapName = 'ISLANDS.LVL';
  lobby.seats = [{ role: 'bot-hard' }, { role: 'you' }, { role: 'empty' }, { role: 'bot-hard' }];
  lobby.seatTeams = teams.packSinglePair(0, 3);
  assert.equal(await context.toggleRatedChallenge(true), true);
  assert.equal(lobby.selectedMapName, 'ISLANDS.LVL');
  assert.equal(teams.challengeFormat(lobby.seats, lobby.seatTeams), '1v2');
  assert.equal(context.challengeReady(), true);

  // Calling challengeBot while already host inside the lobby toggles in-place without opening a second room
  context.state.activeView = 'lobby';
  lobby.roomTitle = '';
  await context.challengeBot();
  assert.equal(opened.length, 0);
  assert.equal(lobby.roomTitle, 'Rated Bot Challenge');

  // Signed-out in-room toggle opens login directly without a corner toast
  const events = [];
  context.showToast = () => events.push('toast');
  context.state.wsAuthenticated = false;
  lobby.roomTitle = '';
  context.handleDiscordLogin = async () => { events.push('login'); return false; };
  assert.equal(await context.toggleRatedChallenge(true), false);
  assert.deepEqual(events, ['login']);
  assert.equal(lobby.roomTitle, '');

  // Rooms with 3+ humans refuse Rated Bot Challenge cleanly without clobbering seats
  context.state.wsAuthenticated = true;
  lobby.seats = [{ role: 'you' }, { role: 'human', name: 'P2' }, { role: 'human', name: 'P3' }, { role: 'open' }];
  assert.equal(await context.toggleRatedChallenge(true), false);
  assert.equal(lobby.roomTitle, '');
  assert.equal(events.at(-1), 'toast');

  // Leaderboard sign-in launched from Match History reopens cleanly in Match History
  const histBoard = board({ brackets: { '1v1|all': [player('[ANT] Viper')] } });
  histBoard.state.activeView = 'history';
  await histBoard.show();
  await action(histBoard.actions, 'signin').click();
  assert.equal(histBoard.dialog.open, true);
  assert.equal(action(histBoard.body, 'signin'), undefined);
});

test('Challenge surfaces keep the Cedar/Gold Lobbies strip, in-room toggle, Match History entry, and top-level leaderboard dialog', async () => {
  const hubMarkup = html.slice(html.indexOf('<main id="viewHub"'), html.indexOf('<!-- ==================== VIEW 2: UNIFIED GAME LOBBY'));
  assert.match(hubMarkup, /<div class="challenge-actions">/);
  assert.match(hubMarkup, /id="btnChallenge"/);
  assert.match(hubMarkup, /id="btnSlayers"[^>]*aria-controls="slayers"/);
  assert.doesNotMatch(hubMarkup, /<dialog id="slayers"/, 'Leaderboard dialog must live outside viewHub so it opens from lobby and history');
  const lobbyMarkup = html.slice(html.indexOf('<div id="challengeRoomBar"'), html.indexOf('<div class="split-2 lobby-grid">'));
  const historyHead = html.slice(html.indexOf('<div id="historyListHeader"'), html.indexOf('<div id="historyFilterControls"'));
  assert.match(lobbyMarkup, /id="btnToggleRatedChallenge"[^>]*role="switch"/);
  assert.match(lobbyMarkup, /id="btnRoomSlayers"[^>]*aria-controls="slayers"/);
  assert.match(historyHead, /id="btnHistorySlayers"[^>]*aria-controls="slayers"/);
  const hostPrompt = html.slice(html.indexOf('id="hostPromptOverlay"'), html.indexOf('id="closePromptOverlay"'));
  assert.match(hostPrompt, /id="btnHostPublic"[\s\S]*id="btnHostPrivate"[\s\S]*id="btnHostRatedChallenge"[^>]*>[\s\S]*Rated Bot Challenge/);
  const uiModals = read('ui_modals.js');
  assert.match(uiModals, /btnHostRatedChallenge[\s\S]*launchBotChallenge/);
  const { context: hostCtx, opened: hostOpened } = room();
  await hostCtx.challengeBot({ slotNumber: 4 });
  assert.equal(hostOpened[0].visibility, 'public');
  assert.equal(hostOpened[0].slotNumber, 4);
  assert.equal(hostOpened[0].bot_challenge, true);
  const markup = hubMarkup.slice(hubMarkup.indexOf('<div class="challenge-actions">'), hubMarkup.indexOf('<section id="allRoomsSection"'))
    + lobbyMarkup + historyHead + slayerHtml;
  const styles = read('styles.css');
  const css = styles.slice(styles.indexOf('.challenge-actions,'), styles.indexOf('.hub-toolbar {'));
  const script = app.slice(app.indexOf('  const challengeTitle'), app.indexOf('  function openUnifiedLobby'));
  assert.doesNotMatch(script + markup + css, /(?:inner|outer)HTML|insertAdjacent(?:HTML)|document\s*\.\s*write|\p{Extended_Pictographic}/u);
  assert.doesNotMatch(slayerScript, /showToast/);
  assert.match(markup, /<svg /);
  assert.match(slayerHtml, /closedby="any"/);
  assert.match(slayerHtml, /<form method="dialog"><button class="modal-close"/);
  assert.doesNotMatch(slayerHtml, /data-map=/);
  assert.doesNotMatch(css, /float:\s*right/);
  const modal = css.match(/#slayers\[open\]\s*\{([^}]+)/)[1];
  for (const rule of ['margin: auto', 'width: min(880px, 94vw)', 'max-height: min(88dvh, 840px)',
    'display: flex', 'flex-direction: column', 'overflow: hidden']) assert.ok(modal.includes(rule), rule);
  assert.match(css, /#slayers:modal\s*\{[^}]*overscroll-behavior: contain/);
  assert.match(css, /#slayers::backdrop\s*\{[^}]*backdrop-filter: blur\(8px\)[^}]*overscroll-behavior: contain/);
  assert.match(css, /#slayerResults\s*\{[^}]*flex: 1;[^}]*min-height: 0;[^}]*overflow-y: auto/);
  assert.match(css, /\.slayer-score > \.slayer-score-label\s*\{[^}]*text-overflow: ellipsis/);
  assert.doesNotMatch(css, /\.slayer-score\s+span\s*\{[^}]*overflow: hidden/);
  assert.match(css, /\.slayer-score-tip\s*\{[^}]*white-space: normal;[^}]*visibility: hidden/);
  assert.match(css, /\.is-team-score:is\(:hover, :focus-visible\) \.slayer-score-tip\s*\{[^}]*visibility: visible/);
  assert.match(css, /\.is-team-score:first-child \.slayer-score-tip\s*\{[^}]*left: 0;/);
  assert.match(css, /@media \(max-width: 540px\)[\s\S]*?\.is-team-score \.slayer-score-tip\s*\{[^}]*left: 0;/);
  assert.match(css, /@media \(max-width: 768px\)[\s\S]*?width: 96vw;[^}]*92dvh/);
  assert.match(css, /grid-template-areas: "rank player player rating" "rank record rate streak"/);
  assert.match(css, /@media \(max-width: 540px\)[\s\S]*?\.slayer-row\s*\{[^}]*grid-template-columns/);
  for (const theme of ['sunlit-sandstone', 'meadow-morning', 'picnic-linen', 'glacier-daylight', 'honeycomb-ivory', 'lavender-mist']) {
    assert.ok(css.includes('[data-theme="' + theme + '"]'));
  }
  assert.match(css, /\.slayer-avatar\s*\{[^}]*border-radius:\s*50%[^}]*object-fit:\s*cover/);
});

test('Top Bot Slayers renders Discord avatars when pic is present and falls back to emblem on error', async () => {
  const picToken = '0123456789abcdef0123456789abcdef';
  const players = [
    { ...player('[ANT] Maple', 1350, 9, 3, 2), pic: picToken },
    { ...player('NoPic', 1200, 1, 1, 0) },
    { ...player('BadPic', 1180, 0, 2, 0), pic: 'javascript:alert(1)' },
  ];
  const { show, body } = board({ players, user: '[ANT] Maple' });
  await show();
  const rows = byClass(body, 'slayer-row');
  assert.equal(rows.length, 3);
  const avatarImg = first(rows[0], 'slayer-avatar');
  assert.ok(avatarImg, 'Expected slayer-avatar img for player with valid pic');
  assert.equal(avatarImg.tag, 'img');
  assert.equal(avatarImg.src, `https://play.example.invalid/hub/pic/${picToken}.png`);
  assert.equal(first(rows[0], 'slayer-emblem'), undefined);
  assert.equal(first(rows[1], 'slayer-avatar'), undefined);
  assert.equal(first(rows[1], 'slayer-emblem').textContent, 'N');
  assert.equal(first(rows[2], 'slayer-avatar'), undefined);
  assert.equal(first(rows[2], 'slayer-emblem').textContent, 'B');

  // Image error falls back cleanly to initial emblem without breaking the row
  await avatarImg.dispatch('error');
  assert.equal(first(rows[0], 'slayer-avatar'), undefined);
  assert.equal(first(rows[0], 'slayer-emblem').textContent, 'M');
});

test('#789 Recent Rated Matches filters by outcome, game mode, format, and map with pagination reset, server params, and empty state', async () => {
  const mkForfeit = (id, format = '1v1', map = treasure, mode = '187') => ({
    ...match(id, format, map, false),
    mode,
    result: 'cut',
    quitter: 0,
    turns: 640,
    seconds: 32,
    seats: [
      { seat: 0, name: 'Ace', bot: '', left: true, score: 2, winner: false },
      { seat: 1, name: 'Bot (Hard)', bot: 'Hard', left: false, score: 5, winner: true },
    ],
  });
  const allItems = [
    { ...match('h-1v1-score', '1v1', treasure, true), mode: 'highest-score', result: 'decided' },
    { ...match('b-1v1-score', '1v1', treasure, false), mode: 'highest-score', result: 'decided' },
    { ...match('h-1v1-187', '1v1', islands, true), mode: '187', result: 'decided' },
    { ...match('b-2v2-187', '2v2', islands, false), mode: '187', result: 'decided' },
    { ...match('b-1v2-score', '1v2', treasure, false), mode: 'highest-score', result: 'decided' },
    mkForfeit('f-1v1-187', '1v1', treasure, '187'),
    { ...match('h-2v2-score', '2v2', treasure, true), mode: 'highest-score', result: 'decided' },
    { ...match('b-1v1-isl', '1v1', islands, false), mode: 'highest-score', result: 'decided' },
  ];

  const b = board({
    bots: [bot('1v1', treasure, 3, 2), bot('2v2', islands, 1, 0, '187')],
    fetch: opts => {
      if (opts.action) return { ok: true, data: { players: [player('Ace')], bots: [bot('1v1', treasure, 3, 2), bot('2v2', islands, 1, 0, '187')] } };
      let rows = allItems.slice();
      if (opts.mode) rows = rows.filter(m => m.mode === opts.mode);
      if (opts.result) rows = rows.filter(m => m.result === opts.result);
      if (opts.format === '1v1') rows = rows.filter(m => m.format === '1v1');
      if (opts.format === 'team') rows = rows.filter(m => m.format === '1v2' || m.format === '2v2');
      return { ok: true, items: rows.slice(opts.offset, opts.offset + opts.limit), count: rows.length };
    },
  });

  const outcomeBtn = val => findNodes(b.body, n => n.getAttribute('data-match-outcome') === val)[0];
  const modeBtn = val => findNodes(b.body, n => n.getAttribute('data-match-mode') === val)[0];
  const filterSelect = kind => findNodes(b.body, n => n.getAttribute('data-match-filter') === kind)[0];
  const matchCount = () => byClass(b.body, 'slayer-match').length;

  await b.show();
  assert.equal(matchCount(), 6);
  assert.equal(pageInfo(b), 'Showing 1\u20136 of 8 \u00b7 Page 1 of 2');
  assert.equal(action(b.body, 'reset-match-filters'), undefined, 'Reset button hidden when no match filter active');

  // Move to page 2, then filter to Bot Wins -> resets to page 1 with accurate 5-match total (no extra fetch needed!)
  await nextPage(b);
  assert.equal(pageInfo(b), 'Showing 7\u20138 of 8 \u00b7 Page 2 of 2');
  const reqBeforeOutcome = b.requests.length;
  await outcomeBtn('bot').click();
  assert.equal(b.requests.length, reqBeforeOutcome, 'Bot Wins filters already-loaded full buffer without refetch');
  assert.equal(matchCount(), 5);
  assert.equal(pageInfo(b), 'Showing 1\u20135 of 5 \u00b7 Page 1 of 1');
  assert.ok(byClass(b.body, 'slayer-match').every(r => first(r, 'slayer-outcome').textContent === 'Bot Win'));
  assert.ok(action(b.body, 'reset-match-filters'), 'Reset button shown when filter active');

  // Switch to Human Wins -> 3 matches
  await outcomeBtn('human').click();
  assert.equal(matchCount(), 3);
  assert.ok(byClass(b.body, 'slayer-match').every(r => first(r, 'slayer-outcome').textContent === 'Human Win'));

  // Combine with 187 game mode -> sends server-side mode=187 query and shows only 1 matching Human Win 187 match
  await modeBtn('187').click();
  assert.equal(b.requests.at(-1).mode, '187');
  assert.equal(matchCount(), 1);
  assert.equal(first(b.body, 'slayer-mode-187').textContent, '187');

  // Switch Outcome to Forfeits while mode=187 -> sends server-side result=cut + mode=187 -> 1 forfeit match
  await outcomeBtn('forfeit').click();
  assert.equal(b.requests.at(-1).result, 'cut');
  assert.equal(b.requests.at(-1).mode, '187');
  assert.equal(matchCount(), 1);
  assert.equal(first(b.body, 'slayer-forfeit').textContent, 'Forfeit');

  // Combine with Map dropdown = Islands -> 0 matches -> shows explicit empty state (never silent fallback!) + Reset button
  const mapSel = filterSelect('map');
  mapSel.value = islands;
  await mapSel.dispatch('change');
  assert.equal(matchCount(), 0);
  assert.match(first(b.body, 'slayer-history').textContent, /No rated matches match these filters/);
  assert.equal(first(b.body, 'slayer-fallback'), undefined);

  // Clicking Reset Filters restores full unfiltered list on Page 1
  await action(b.body, 'reset-match-filters').click();
  assert.equal(matchCount(), 6);
  assert.equal(pageInfo(b), 'Showing 1\u20136 of 8 \u00b7 Page 1 of 2');
  assert.equal(action(b.body, 'reset-match-filters'), undefined);

  // Format dropdown sends format=team for 1v2/2v2 and narrows client-side to 1v2 only
  const fmtSel = filterSelect('format');
  fmtSel.value = '1v2';
  await fmtSel.dispatch('change');
  assert.equal(b.requests.at(-1).format, 'team');
  assert.equal(matchCount(), 1);
  assert.equal(first(b.body, 'slayer-match').textContent.includes('1v2'), true);

  // Top-bar bracket selection re-syncs format/map dropdowns cleanly
  await b.format('2v2');
  assert.equal(filterSelect('format').value, '2v2');
  assert.equal(matchCount(), 2);
});

test('#789 Bot Wins filter auto-fetches older batches when first batch has fewer than 6 matching matches', async () => {
  const raw = Array.from({ length: 14 }, (_, i) =>
    ({ ...match('m' + i, '1v1', treasure, i < 10), result: 'decided' }));
  const b = historyBoard(({ offset }) => ({ ok: true, items: raw.slice(offset, offset + 6), count: raw.length }));
  await b.show();
  const outcomeBtn = val => findNodes(b.body, n => n.getAttribute('data-match-outcome') === val)[0];
  await outcomeBtn('bot').click();
  assert.deepEqual(b.requests.slice(1).map(r => r.offset), [0, 6, 12], 'auto-fetches subsequent batches to populate Bot Wins');
  assert.equal(byClass(b.body, 'slayer-match').length, 4);
  assert.equal(pageInfo(b), 'Showing 1\u20134 of 4 \u00b7 Page 1 of 1');
});
