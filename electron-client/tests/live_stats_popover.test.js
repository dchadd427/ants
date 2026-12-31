'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const vm = require('node:vm');
const src = require('node:fs').readFileSync(require.resolve('../renderer/app.js'), 'utf8').replace(/\r\n/g, '\n');

class Element {
  constructor(tag) {
    this.tag = tag;
    this.children = [];
    this.dataset = {};
    this.style = {};
    this.attrs = {};
    this.events = {};
    this.isConnected = true;
  }
  set innerHTML(_) { assert.fail('Unsafe HTML write'); }
  get textContent() { return (this.text || '') + this.children.map(n => n.textContent).join(''); }
  set textContent(value) { this.text = String(value); }
  get firstChild() { return this.children[0]; }
  setAttribute(k, v) { this.attrs[k] = v; }
  removeAttribute(k) { delete this.attrs[k]; }
  addEventListener(k, fn) { this.events[k] = fn; }
  appendChild(n) { n.parentNode = this; this.children.push(n); return n; }
  replaceChildren(...nodes) { this.children = nodes; }
  insertBefore(n, ref) { assert.ok(!ref); this.appendChild(n); }
  removeChild(n) { this.children.splice(this.children.indexOf(n), 1); n.isConnected = false; }
  matches() { return this.hover || this.focused; }
  closest() { return this; }
  getBoundingClientRect() { return { left: 600, right: 800, top: 470, bottom: 570, width: 400, height: 190 }; }
}

function setup() {
  const grid = new Element('div');
  const document = Object.assign(new Element('document'), {
    body: new Element('body'), createElement: tag => new Element(tag),
    createTextNode: text => Object.assign(new Element('text'), { text }),
  });
  const window = Object.assign(new Element('window'), { AntsLobbyPool: require('../src/lobby_pool'), innerWidth: 820, innerHeight: 600 });
  const timers = new Map();
  const ctx = {
    window, document, grid, state: { hub: {}, lobby: {} }, $: () => grid,
    setTimeout: (fn, delay) => { timers.set(fn, delay); return fn; },
    clearTimeout: fn => timers.delete(fn),
    fire(delay) {
      for (const [fn, ms] of [...timers]) if (ms === delay) { timers.delete(fn); fn(); }
    },
    getTeamsApi: () => null,
    formatMapLabel: s => s, appendNameWithTagSafe: (n, s) => { n.textContent = s; },
    buildMapThumb: document.createElement, buildTileArtImg: document.createElement,
    createEyeIconSvg: document.createElement,
  };
  const fn = name => {
    const start = src.indexOf('  function ' + name + '(');
    assert.ok(start > 0);
    return src.slice(start, src.indexOf('\n  }', start) + 4);
  };
  vm.runInNewContext(['el', 'formatMatchClock', 'appendSeatIdentity', 'buildEmptySlotCard', 'renderLiveGames',
    'buildFowBadge', 'buildOpenRoomCardSig',
    'buildLobbyRosterGrid', 'isListedLobbyJoinableSafe', 'describeListedLobbyStatusSafe', 'buildOpenRoomCard',
    'renderAllRoomsUnified', 'buildLiveMatchCardSig', 'reconcileCards'].map(fn).join('\n') +
    '\n' + src.slice(src.indexOf('  function parseLivePlayerEntry('), src.indexOf('  function reconcileCards(')), ctx);
  return ctx;
}

const match = {
  id: 'one', map: 'TREASURE.LVL', seconds: 125, mode: 'highest-score',
  players: ['Green (Alice)', 'Red (Pip (bot, Hard))', 'Blue (Bot (Medium))', 'Black'],
  scores: [5, 10, null, 0], sides: [0, 1, 0, 1], kills: [9, 3, 1, 0],
  deaths: [0, 1, 2, 3], hatches: [4, 5, 6, 7], ants: [8, 9, 10, 11],
};

test('seat prefixes, nested names, named and generic bots, and fallback seats', () => {
  const { parseLivePlayerEntry: parse } = setup();
  for (const [raw, seat, colorName, name, botDifficulty = '', bot = !!botDifficulty] of [
    [match.players[0], 0, 'Green', 'Alice'], [match.players[1], 1, 'Red', 'Pip', 'Hard'],
    [match.players[2], 2, 'Blue', 'Bot', 'Medium'], ['Black', 3, 'Black', 'Black'],
    ['Alice', 1, 'Red', 'Alice'], ['Pip (bot, Easy)', 1, 'Red', 'Pip', 'Easy'],
    ['Bot (Medium)', 1, 'Red', 'Bot', 'Medium'], ['Red (Pip (bot))', 1, 'Red', 'Pip', '', true],
    ['Blue (Å (botany) 🐜)', 2, 'Blue', 'Å (botany) 🐜'],
  ]) assert.deepEqual({ ...parse(raw, 5) }, { seat, colorName, name, bot, botDifficulty, raw });
});

test('each parallel array independently invalidates polling signatures', () => {
  const { buildLiveMatchCardSig: sig } = setup();
  for (const key of ['scores', 'individual_scores', 'sides', 'kills', 'deaths', 'hatches', 'ants']) {
    assert.notEqual(sig(match), sig({ ...match, [key]: [99] }), key);
  }
});

test('semantic table, leaders, alliances, drops, and 187 columns', () => {
  const { renderLiveStatsPopoverContent: render } = setup();
  const portal = new Element('div');
  for (const mode of ['highest-score', '187']) {
    render(portal, { ...match, mode });
    const [head, table] = portal.children;
    assert.match(head.textContent, /Allies02:05/);
    assert.equal(table.tag, 'table');
    const cols = table.children[0].children[0].children;
    assert.ok(cols.every(c => c.tag === 'th' && c.scope === 'col'));
    assert.equal(cols.map(c => c.textContent).join(' '),
      mode === '187' ? 'Player Kills Deaths Hatches Ants' : 'Player Score Kills Deaths Hatches Ants');
    const rows = table.children[1].children;
    // Grouped by team: [Team 1 header, Alice, Bot], [Team 2 header, Pip, Black]
    assert.equal(rows.length, 6);
    assert.match(rows[0].className, /lsp-team-row/);
    assert.match(rows[3].className, /lsp-team-row/);
    assert.equal(rows.findIndex(r => r.className.includes('lsp-leader')), mode === '187' ? 0 : 3);
    assert.match(rows[2].textContent, /BotBOT · MediumT1Left/);
    assert.match(rows[4].textContent, /PipBOT · HardT2/);
    assert.deepEqual(rows[2].children.slice(1).map(c => c.textContent),
      mode === '187' ? ['1', '2', '6', '10'] : ['—', '1', '2', '6', '10']);
  }
});

test('2v2 team match popover displays both individual player scores and combined team totals (#160)', () => {
  const { renderLiveStatsPopoverContent: render, buildLiveMatchCard: build } = setup();
  const match2v2 = {
    id: 'team2v2', map: 'TREASURE.LVL', seconds: 300, mode: 'highest-score',
    players: ['Green (Alice)', 'Red (Cara)', 'Blue (Bob)', 'Black (Dan)'],
    scores: [1000, 1200, 1000, 1200],
    individual_scores: [600, 750, 400, 450],
    sides: [0, 1, 0, 1],
    kills: [5, 8, 3, 4], deaths: [1, 2, 2, 1], hatches: [3, 4, 2, 2], ants: [12, 14, 9, 11],
  };
  const portal = new Element('div');
  render(portal, match2v2);
  const [head, table] = portal.children;
  assert.match(head.textContent, /Allies/);
  const rows = table.children[1].children;
  assert.equal(rows.length, 6);
  // Team 1 header + Alice (600) + Bob (400)
  assert.equal(rows[0].children[0].scope, 'rowgroup');
  assert.match(rows[0].textContent, /Team 1Combined/);
  assert.deepEqual(rows[0].children.slice(1).map(c => c.textContent), ['1,000', '8', '3', '5', '21']);
  assert.match(rows[1].textContent, /AliceT1/);
  assert.equal(rows[1].children[1].textContent, '600');
  assert.match(rows[2].textContent, /BobT1/);
  assert.equal(rows[2].children[1].textContent, '400');
  // Team 2 header (leader) + Cara (750) + Dan (450)
  assert.match(rows[3].className, /lsp-leader/);
  assert.match(rows[3].textContent, /Team 2Combined/);
  assert.deepEqual(rows[3].children.slice(1).map(c => c.textContent), ['1,200', '12', '3', '6', '25']);
  assert.match(rows[4].textContent, /CaraT2/);
  assert.equal(rows[4].children[1].textContent, '750');
  assert.match(rows[5].textContent, /DanT2/);
  assert.equal(rows[5].children[1].textContent, '450');
  // Card seat chip tooltip mentions both individual and combined team score
  const card = build(match2v2);
  assert.equal(find(card, 'matchup-member')[0].title, 'Alice — Score: 600 (Team: 1,000)');
});

test('2v1 team match popover shows team total + individual scores for allies and plain score for solo (#160)', () => {
  const { renderLiveStatsPopoverContent: render } = setup();
  const match2v1 = {
    id: 'team2v1', map: 'MEDIUM.LVL', seconds: 210, mode: 'highest-score',
    players: ['Green (Alice)', 'Red (Bob)', 'Blue (Cara)'],
    scores: [1000, 1000, 1150],
    individual_scores: [600, 400, 1150],
    sides: [0, 0, 2],
    kills: [4, 2, 9], deaths: [2, 3, 1], hatches: [2, 1, 5], ants: [8, 6, 15],
  };
  const portal = new Element('div');
  render(portal, match2v1);
  const rows = portal.children[1].children[1].children;
  // Team 1 header + Alice + Bob + solo Cara = 4 rows
  assert.equal(rows.length, 4);
  assert.match(rows[0].className, /lsp-team-row/);
  assert.doesNotMatch(rows[0].className, /lsp-leader/);
  assert.equal(rows[0].children[1].textContent, '1,000');
  assert.equal(rows[1].children[1].textContent, '600');
  assert.equal(rows[2].children[1].textContent, '400');
  // Solo Cara leads with 1,150 and has no team header or T-pill
  assert.match(rows[3].className, /lsp-leader/);
  assert.doesNotMatch(rows[3].className, /lsp-team-member/);
  assert.doesNotMatch(rows[3].textContent, /Team|T1|T2/);
  assert.equal(rows[3].children[1].textContent, '1,150');
});

test('FFA match popover remains flat and uncluttered without team headers or labels (#160)', () => {
  const { renderLiveStatsPopoverContent: render, buildLiveMatchCard: build } = setup();
  const matchFfa = {
    id: 'ffa4', map: 'GAUNTLET.LVL', seconds: 180, mode: 'highest-score',
    players: ['Green (Alice)', 'Red (Bob)', 'Blue (Cara)', 'Black (Dan)'],
    scores: [450, 900, 300, 600],
    individual_scores: [450, 900, 300, 600],
    sides: [0, 1, 2, 3],
    kills: [2, 6, 1, 4], deaths: [3, 1, 4, 2], hatches: [2, 3, 1, 2], ants: [9, 13, 7, 10],
  };
  const portal = new Element('div');
  render(portal, matchFfa);
  const [head, table] = portal.children;
  assert.doesNotMatch(head.textContent, /Allies/);
  const rows = table.children[1].children;
  assert.equal(rows.length, 4);
  assert.ok(rows.every(r => !(r.className || '').includes('lsp-team-row') && !(r.className || '').includes('lsp-team-member')));
  assert.doesNotMatch(table.textContent, /Team|Combined|T1|T2/);
  assert.equal(rows.findIndex(r => (r.className || '').includes('lsp-leader')), 1);
  assert.deepEqual(rows.map(r => r.children[1].textContent), ['450', '900', '300', '600']);
  const card = build(matchFfa);
  assert.equal(card.children[2].children[1].title, 'Bob — Score: 900');
});

test('starting matches retain long literal untrusted names and missing stats', () => {
  const ctx = setup();
  const name = '<img src=x onerror=alert(1)>' + 'abc'.repeat(120);
  const portal = new Element('div');
  ctx.renderLiveStatsPopoverContent(portal, { players: ['Blue (' + name + ')'], title: '<script>' });
  assert.ok(portal.textContent.includes(name + '—————'));
  assert.match(portal.textContent, /Starting — waiting for first stats…/);
  assert.doesNotMatch(portal.textContent, /Allies/);
  const card = ctx.buildLiveMatchCard({ ...match, players: [match.players[1]] });
  const chip = card.children[2].firstChild;
  assert.equal(chip.title, 'Pip (BOT · Hard) — Score: 5');
  assert.match(chip.firstChild.firstChild.className, /dot-r/);
});

test('delayed hover, portal transfer, immediate switching, Escape, focus and scroll', () => {
  const { document, window, buildLiveMatchCard: build, fire } = setup();
  const card = build(match);
  const next = build({ ...match, title: 'Next' });
  card.events.mouseenter();
  assert.equal(document.body.children.length, 0);
  fire(120);
  const portal = document.body.firstChild;
  assert.equal(portal.attrs.role, 'tooltip');
  assert.equal(portal.style.left, '408px');
  assert.equal(portal.style.top, '274px');
  assert.equal(card.attrs['aria-describedby'], portal.id);
  card.events.mouseleave();
  portal.events.mouseenter();
  fire(140);
  assert.equal(portal.hidden, false);
  portal.events.mouseleave();
  next.events.mouseenter();
  assert.match(portal.textContent, /Next/);
  assert.equal(card.attrs['aria-describedby'], undefined);
  document.events.keydown({ key: 'Escape' });
  assert.equal(portal.hidden, true);
  assert.equal(next.attrs['aria-describedby'], undefined);
  card.events.focusin();
  assert.equal(portal.hidden, false);
  card.events.focusout();
  fire(140);
  assert.equal(portal.hidden, true);
  next.events.focusin();
  window.events.scroll({ target: window });
  assert.equal(portal.hidden, true);
  assert.equal(document.body.children.length, 1);
});

for (const unified of [false, true]) test('polling refreshes and removes the active match, unified=' + unified, () => {
  const ctx = setup();
  const poll = live => {
    ctx.state.hub.live = live;
    if (unified) ctx.renderAllRoomsUnified({ slots: live.map(item => ({ item, kind: 'live', slot: 1 })) });
    else ctx.renderLiveGames(live);
  };
  poll([match]);
  const old = ctx.grid.firstChild;
  old.events.focusin();
  const portal = ctx.document.body.firstChild;
  poll([{ ...match, kills: [987, 3, 1, 0] }]);
  assert.match(portal.textContent, /987/);
  assert.equal(portal.hidden, false);
  assert.equal(old.attrs['aria-describedby'], undefined);
  assert.equal(ctx.grid.firstChild.attrs['aria-describedby'], portal.id);
  assert.equal(ctx.document.body.children.length, 1);
  poll([]);
  assert.equal(portal.hidden, true);
});

test('polling restores keyboard focus without undoing Escape', () => {
  const ctx = setup();
  const poll = seconds => ctx.renderLiveGames([{ ...match, seconds }]);
  poll(1);
  const card = ctx.grid.firstChild;
  ctx.document.activeElement = card;
  card.events.focusin();
  ctx.document.events.keydown({ key: 'Escape' });
  const create = ctx.document.createElement;
  ctx.document.createElement = tag => {
    const node = create(tag);
    node.focus = () => {
      ctx.document.activeElement = node;
      node.events.focusin();
    };
    return node;
  };
  poll(2);
  assert.notEqual(ctx.grid.firstChild, card);
  assert.equal(ctx.document.activeElement, ctx.grid.firstChild);
  assert.equal(ctx.document.body.firstChild.hidden, true);
  assert.equal(ctx.grid.firstChild.attrs['aria-describedby'], undefined);
});

test('Mode 187 live cards display unambiguous kills, living ants, elimination status, and readable pods (#98, #148)', () => {
  const ctx = setup();
  const match187 = {
    id: 'm187', map: 'GAUNTLET.LVL', seconds: 90, mode: '187',
    players: ['Green (Alice)', 'Red (Pip (bot, Hard))', 'Blue (Bob)', 'Black (Cara)'],
    scores: [9, 3, 1, null],
    sides: [0, 1, 2, 3],
    kills: [9, 3, 1, 0],
    deaths: [2, 5, 10, 4],
    hatches: [1, 2, 0, 0],
    ants: [7, 4, 0, 0],
  };
  const card = ctx.buildLiveMatchCard(match187);
  assert.match(card.className, /\bmode-187-card\b/);
  const roster = card.children[2];
  const chips = roster.children;
  assert.equal(chips.length, 4);
  assert.match(chips[0].textContent, /Alice.*9 kills · 7 ants/);
  assert.match(chips[1].textContent, /Pip.*3 kills · 4 ants/);
  assert.match(chips[2].textContent, /Bob.*1 kill · OUT/);
  assert.match(chips[2].className, /eliminated-seat/);
  assert.match(chips[3].textContent, /Cara.*Left/);
  assert.match(chips[3].className, /eliminated-seat/);
  for (const chip of chips) {
    assert.doesNotMatch(chip.textContent, /\b\d+K\b/, 'Mode 187 chips must not use deceiving K suffix');
  }
  const footer = card.children[3];
  assert.match(footer.textContent, /Last Colony · 2\/4 active/);

  // Singular/zero kill & ant grammar check
  const single187 = {
    id: 'm187-one', map: 'TINY.LVL', seconds: 30, mode: '187',
    players: ['Green (Turtle (bot, Medium))', 'Red (Bumble (bot, Hard))'],
    scores: [0, 1], sides: [0, 1], kills: [0, 1], deaths: [0, 0], hatches: [0, 0], ants: [1, 2],
  };
  const singleCard = ctx.buildLiveMatchCard(single187);
  assert.match(singleCard.children[2].children[0].textContent, /Turtle.*0 kills · 1 ant/);
  assert.match(singleCard.children[2].children[2].textContent, /Bumble.*1 kill · 2 ants/);

  // Popover shows Out badge for eliminated seat and falls back to scores when kills omitted
  const portal = new Element('div');
  ctx.renderLiveStatsPopoverContent(portal, match187);
  const rows = portal.children[1].children[1].children;
  assert.match(rows[2].textContent, /BobOut/);
  assert.match(rows[2].className, /lsp-out/);

  const legacy187 = { id: 'old187', map: 'TINY.LVL', seconds: 45, mode: '187', players: ['Green (Alice)', 'Red (Bob)'], scores: [6, 2] };
  const legacyCard = ctx.buildLiveMatchCard(legacy187);
  assert.match(legacyCard.children[2].children[0].textContent, /Alice.*6 kills/);
  assert.doesNotMatch(legacyCard.children[2].children[0].textContent, /\b6K\b/);
  ctx.renderLiveStatsPopoverContent(portal, legacy187);
  assert.equal(portal.children[1].children[1].children[0].children[1].textContent, '6');
});

function find(node, cls) {
  const matches = (node.className || '').split(' ').includes(cls) ? [node] : [];
  return matches.concat(node.children.flatMap(n => find(n, cls)));
}
const texts = (node, cls) => find(node, cls).map(n => n.textContent);

function checkFog(card, enabled) {
  const footer = find(card, 'card-footer')[0];
  const badges = find(card, 'fow-on').concat(find(card, 'fow-off'));
  assert.equal(badges.length, enabled === undefined ? 0 : 1);
  assert.doesNotMatch(texts(card, 'card-meta').join(''), /Fog of War|FOW/i);
  if (enabled === undefined) return;
  const [badge] = badges;
  assert.equal(footer.firstChild, badge);
  assert.equal(badge.className, enabled ? 'badge fow-on' : 'badge fow-off');
  assert.equal(badge.textContent, enabled ? 'FOW ON' : 'FOW OFF');
  const label = enabled ? 'Fog of War: On' : 'Fog of War: Off';
  assert.equal(badge.attrs.title, label);
  assert.equal(badge.attrs['aria-label'], label);
}

test('waiting footers show FOW for every room state and default missing fog to off', () => {
  const { buildOpenRoomCard: build, buildOpenRoomCardSig: sig } = setup();
  for (const room of [{}, { private: true }, { free: 0 }, { starting: true }, { reserved: true }]) {
    for (const mine of ['', 'abc']) {
      for (const flags of [{}, { fog: false }, { fog: true }]) {
        checkFog(build({ code: 'ABC', title: 'A long room title', ...room, ...flags }, mine), !!flags.fog);
      }
    }
  }
  assert.equal(sig({}), sig({ fog: false }));
  assert.notEqual(sig({ fog: true }), sig({ fog: false }));
});

test('live footers distinguish missing fog from off and on, including paused matches', () => {
  const { buildLiveMatchCard: build, buildLiveMatchCardSig: sig } = setup();
  for (const paused of [true, false]) {
    for (const mode of ['187', 'highest-score']) {
      for (const flags of [{}, { fog: null }, { fog: 'false' }, { fog: false }, { fog: true }]) {
        checkFog(build({ ...match, mode, paused, ...flags }), typeof flags.fog === 'boolean' ? flags.fog : undefined);
      }
    }
  }
  assert.equal(new Set([undefined, false, true].map(fog => sig({ ...match, fog }))).size, 3);
  assert.equal(sig(match), sig({ ...match, fog: null }));
});

test('two sides keep allies first and center VS between labelled player groups', () => {
  const { buildLiveMatchCard: build } = setup();
  for (const [sides, format] of [[[1, 0], '1v1'], [[0, 1, 1], '2v1'], [[1, 0, 1, 0], '2v2'], [[0, 1, 1, 1], '3v1']]) {
    const card = build({ players: match.players.slice(0, sides.length), sides });
    assert.deepEqual(texts(card, 'card-meta'), ['Highest Score · ' + format]);
    assert.equal(card.children.length, 4);
    const body = card.children[2];
    assert.equal(body.className, 'live-matchup');
    assert.deepEqual(body.children.map(n => n.className), ['matchup-side side-left', 'matchup-vs', 'matchup-side side-right']);
    assert.deepEqual(texts(body, 'matchup-vs'), ['VS']);
    assert.deepEqual(texts(body, 'matchup-side-label'), [format === '1v1' ? 'SOLO' : 'TEAM 1', format === '2v2' ? 'TEAM 2' : 'SOLO']);
    assert.deepEqual(texts(body, 'matchup-side-score'), ['—', '—']);
    assert.equal(find(body, 'matchup-side-rows').map(n => n.children.length).join('v'), format);
    assert.equal(texts(body, 'seat-name')[0], ['2v1', '3v1'].includes(format) ? 'Pip' : 'Alice');
    for (const bot of find(body, 'seat-bot-tag')) {
      assert.equal(bot.parentNode.children[1].className, 'seat-name');
      assert.equal(bot.parentNode.children[2], bot);
    }
  }
});

test('team numbers follow second occurrences in both card and popover, without double counting', () => {
  const ctx = setup();
  const data = { ...match, sides: [8, 3, 3, 8], scores: [900, 1420, 1420, 900], individual_scores: [300, 820, 600, 600] };
  const card = ctx.buildLiveMatchCard(data);
  assert.deepEqual(texts(card, 'matchup-side-score'), ['1,420', '900']);
  assert.deepEqual(texts(card, 'seat-score'), ['820', '600', '300', '600']);
  assert.deepEqual(texts(find(card, 'side-left')[0], 'seat-name'), ['Pip', 'Bot']);
  const portal = new Element('div');
  ctx.renderLiveStatsPopoverContent(portal, data);
  assert.deepEqual(texts(portal, 'lsp-team-row').map(t => t.slice(0, 6)), ['Team 2', 'Team 1']);
  assert.match(texts(portal, 'lsp-team-member').find(t => t.includes('Pip')), /T1/);
});

test('Mode 187 combines kills and living ants and distinguishes OUT from Left', () => {
  const { buildLiveMatchCard: build } = setup();
  const data = { ...match, mode: '187', sides: [1, 1, 2, 2], scores: [9, 3, 1, null], ants: [7, 4, 0, 0] };
  const card = build(data);
  assert.deepEqual(texts(card, 'card-meta'), ['Mode 187 · 2v2']);
  assert.deepEqual(texts(card, 'matchup-side-score'), ['12 kills · 11 ants', 'OUT']);
  assert.deepEqual(texts(card, 'seat-score'), ['9 kills · 7 ants', '3 kills · 4 ants', '1 kill · OUT', 'Left']);
  assert.equal(find(card, 'eliminated-seat').length, 2);
  assert.doesNotMatch(card.textContent, /\b\d+K\b/);
  assert.deepEqual(texts(build({ ...data, ants: undefined, scores: [9, 3, null, null] }), 'matchup-side-score'), ['12 kills', 'Left']);
});

test('FFA pods keep BOT beside the name and team tags only on allies', () => {
  const { buildLiveMatchCard: build } = setup();
  for (const sides of [[0, 1, 2], [0, 1, 2, 3], [1, 2, 2, 3]]) {
    const card = build({ ...match, sides, players: match.players.slice(0, sides.length) });
    const allied = sides[1] === sides[2];
    assert.deepEqual(texts(card, 'card-meta'), ['Highest Score · ' + (allied ? '2v1v1' : 'FFA')]);
    assert.equal(card.children[2].className, 'card-roster live-ffa-grid');
    assert.equal(find(card, 'live-ffa-pod').length, sides.length);
    assert.deepEqual(texts(card, 'seat-team-tag'), allied ? ['T1', 'T1'] : []);
    for (const pod of find(card, 'bot-seat')) {
      const [top, sub] = pod.children;
      assert.equal(top.className, 'seat-chip-top');
      assert.equal(top.children[1].className, 'seat-name');
      assert.equal(top.children[2].className, 'seat-bot-tag');
      assert.equal(sub.className, 'seat-chip-sub');
      assert.doesNotMatch(sub.textContent, /BOT/);
    }
  }
});

test('shared web and Electron cards show compact bot levels with full hover labels', () => {
  const { buildOpenRoomCard, buildLiveMatchCard } = setup();
  const levels = ['Easy Bot', 'Medium Bot', 'Hard Bot', 'Bot'];
  const open = buildOpenRoomCard({
    code: 'abc', size: 4, bots: 4, players: levels.map(name => ({ name, bot: true })),
  }, '');
  const players = ['Green (Scout (bot, Easy))', 'Red (Bot (Medium))', 'Blue (Pip (bot, Hard))', 'Black (Bot)'];
  for (const card of [open, buildLiveMatchCard({ ...match, players, sides: [0, 0, 1, 1] }),
    buildLiveMatchCard({ ...match, players, sides: [0, 1, 2, 3] })]) {
    const badges = find(card, 'seat-bot-tag');
    assert.deepEqual(badges.map(b => b.textContent), ['BOT · E', 'BOT · M', 'BOT · H', 'BOT']);
    assert.deepEqual(badges.map(b => b.title), ['Easy Bot', 'Medium Bot', 'Hard Bot', undefined]);
  }
});

test('waiting tiles keep the four seat grid, host marker, inline bot and Join action', () => {
  const card = setup().buildOpenRoomCard({
    code: 'abc', people: 1, bots: 1, size: 4,
    players: [{ name: 'Anna', host: true }, { name: 'Pip', bot: true }],
  }, '');
  assert.equal(card.children[2].className, 'card-roster');
  assert.equal(find(card, 'seat-chip').length, 4);
  assert.equal(find(card, 'empty-seat').length, 2);
  assert.equal(find(card, 'seat-host-star').length, 1);
  assert.deepEqual(texts(card, 'bot-seat'), ['PipBOT']);
  assert.deepEqual(texts(card, 'btn-sm'), ['Join']);
});

test('open slot keeps the list action and a capacity-independent tile CTA', () => {
  const ctx = setup();
  const hosted = [];
  ctx.modalsCtrl = { openHostPrompt: n => hosted.push(n) };
  const slot = ctx.buildEmptySlotCard(7);
  assert.deepEqual(texts(slot, 'empty-slot-list-row'), ['+Lobby #7+ Host here']);
  assert.deepEqual(texts(slot, 'empty-slot-tile-head'), ['#7Lobby 7• OPEN']);
  assert.equal(find(slot, 'open-colony-crest')[0].attrs['aria-hidden'], 'true');
  assert.deepEqual(texts(slot, 'slot-colony-label'), ['CLAIM THIS COLONY']);
  assert.deepEqual(texts(slot, 'empty-slot-tile-foot'), ['Open lobby+ HOST']);
  assert.equal(find(slot, 'seat-pips').length, 0);
  assert.doesNotMatch(slot.textContent, /4 Ant Slots|0\/4/i);
  slot.events.click();
  slot.events.keydown({ key: 'Enter', preventDefault() {} });
  assert.deepEqual(hosted, [7, 7]);
});

test('#781: 1-player solo live match card keeps name and score on one line and uses singular "1 player in match"', () => {
  const { buildLiveMatchCard: build } = setup();
  const soloMatch = {
    ...match,
    players: ['Green ([bLiNd] dAwGy)'],
    sides: [0],
    scores: [0],
    individual_scores: [0],
    kills: [0],
    deaths: [0],
    hatches: [0],
    ants: [6],
  };
  const card = build(soloMatch);
  assert.equal(card.children[2].className, 'card-roster live-ffa-grid live-solo-grid');
  const pods = find(card, 'live-solo-pod');
  assert.equal(pods.length, 1);
  assert.equal(find(pods[0], 'seat-chip-sub').length, 0, 'solo pod must not split score onto a second sub-line');
  assert.equal(find(pods[0], 'seat-name').length, 1);
  assert.equal(find(pods[0], 'seat-score').length, 1);
  assert.equal(find(pods[0], 'seat-score')[0].textContent, '0');
  assert.deepEqual(texts(card, 'card-foot-note'), ['1 player in match']);

  const duoCard = build({ ...match, players: match.players.slice(0, 2), sides: [0, 1] });
  assert.deepEqual(texts(duoCard, 'card-foot-note'), ['2 players in match']);
});
