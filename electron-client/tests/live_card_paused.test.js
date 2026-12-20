'use strict';

// The "Paused" badge of a live match card (GET /live carries "paused" for each match): the card shows it while the match is paused,
// and the card's signature changes with it, so a card that is already on the screen is built again.
const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const APP_SRC = fs.readFileSync(path.join(__dirname, '..', 'renderer', 'app.js'), 'utf8');

function extractFunctionSource(src, name) {
  const start = src.indexOf(`function ${name}(`);
  assert.ok(start !== -1, `Expected to find ${name} in app.js`);
  let depth = 0;
  for (let i = src.indexOf('{', start); i < src.length; i++) {
    if (src[i] === '{') depth++;
    else if (src[i] === '}' && --depth === 0) return src.slice(start, i + 1);
  }
  throw new Error(`Unterminated function ${name}`);
}

function node(tag, className = '', text = '') {
  return {
    tag, className, textContent: text, children: [], style: {}, dataset: {},
    appendChild(child) { this.children.push(child); return child; },
    addEventListener() {},
    setAttribute() {},
  };
}

const all = (root) => [root, ...root.children.flatMap(all)];

function sandbox() {
  const context = {
    window: { AntsLobbyPool: require('../src/lobby_pool') },
    state: { hub: { online: true }, hubViewMode: '', hubFilter: '' },
    el: node,
    document: { createTextNode: (text) => node('#text', '', text) },
    buildTileArtImg: () => node('img'),
    bindLiveStats: () => {},
    parseLivePlayerEntry: (rawName, idx) => ({ seat: idx, name: String(rawName || 'Player'), bot: false }),
    createEyeIconSvg: () => node('svg'),
    buildMapThumb: () => node('img'),
    appendNameWithTagSafe: (name, text) => { name.textContent = text; },
    formatMapLabel: (map) => map || '',
    formatMatchClock: (seconds) => String(seconds),
  };
  vm.createContext(context);
  for (const name of ['appendSeatIdentity', 'liveMatchStats', 'buildLiveMatchCard', 'buildLiveMatchCardSig']) {
    vm.runInContext(extractFunctionSource(APP_SRC, name), context);
  }
  return context;
}

const match = (extra) => ({ id: 'a1', slot: 2, map: 'TREASURE', mode: 'score', seconds: 90, players: ['Dave', 'Bot (bot)'], scores: [1, 2], ...extra });
const badges = (card) => all(card).filter((n) => /(^| )badge( |$)/.test(n.className)).map((n) => [n.className, n.textContent]);

test('a paused match has a Paused badge next to the clock', () => {
  const app = sandbox();
  assert.deepEqual(badges(app.buildLiveMatchCard(match({ paused: true }))).map((b) => b[0]), ['badge paused', 'badge live']);
  assert.equal(badges(app.buildLiveMatchCard(match({ paused: true })))[0][1], 'Paused');
});

test('a match that runs, or that an older server describes, has no Paused badge', () => {
  const app = sandbox();
  for (const extra of [{ paused: false }, {}, { paused: 'yes' }]) {
    assert.deepEqual(badges(app.buildLiveMatchCard(match(extra))).map((b) => b[0]), ['badge live']);
  }
});

test('the card signature changes when the match is paused or resumed', () => {
  const app = sandbox();
  assert.notEqual(app.buildLiveMatchCardSig(match({ paused: true })), app.buildLiveMatchCardSig(match({ paused: false })));
  assert.equal(app.buildLiveMatchCardSig(match({})), app.buildLiveMatchCardSig(match({ paused: false })));
});
