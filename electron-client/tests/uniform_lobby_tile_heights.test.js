'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const css = require('node:fs').readFileSync(require.resolve('../renderer/styles.css'), 'utf8')
  .replace(/\/\*[\s\S]*?\*\//g, '');

// Include every declaration in source order so a later media override can't
// silently undo the shared desktop rules.
function values(selector, property, source = css) {
  const found = [];
  for (const [, selectors, body] of source.matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
    if (!selectors.split(',').some(s => s.trim() === selector)) continue;
    for (const declaration of body.split(';')) {
      const [key, value] = declaration.split(':');
      if (key.trim() === property) found.push(value.trim());
    }
  }
  return found;
}

test('both grids keep all lobby tiles at exactly 168px', () => {
  for (const grid of ['.view-tiles .lobby-list-container', '.view-tiles .empty-list-container']) {
    assert.deepEqual(values(grid, 'grid-auto-rows'), ['1fr']);
  }
  for (const card of ['.view-tiles .lobby-card', '.view-tiles .empty-slot']) {
    assert.deepEqual(values(card, 'min-height'), ['168px']);
    assert.deepEqual(values(card, 'min-block-size'), []);
    assert.deepEqual(values(card, 'height'), ['168px']);
    assert.ok(values(card, 'align-items').every(value => value === 'stretch'));
  }
});

test('the tile budget leaves 88px for a centered roster, including three 15px rows', () => {
  for (const tile of ['.view-tiles .lobby-card', '.view-tiles .empty-slot']) {
    assert.deepEqual(values(tile, 'padding'), ['7px 9px']);
    assert.deepEqual(values(tile, 'gap'), ['4px']);
    assert.deepEqual(values(tile, 'box-sizing'), ['border-box']);
  }
  for (const head of ['.view-tiles .card-header', '.empty-slot-tile-head']) {
    assert.deepEqual(values(head, 'flex'), ['0 0 29px']);
  }
  for (const foot of ['.view-tiles .card-footer', '.empty-slot-tile-foot']) {
    assert.deepEqual(values(foot, 'flex'), ['0 0 27px']);
    assert.deepEqual(values(foot, 'padding-top'), ['4px']);
  }
  for (const button of ['.card-footer .btn-sm', '.open-host-pill']) {
    assert.deepEqual(values(button, 'height'), ['22px']);
  }
  assert.deepEqual(values('.view-tiles .card-roster', 'align-content'), ['center']);
  assert.deepEqual(values('.matchup-side-head', 'flex'), ['0 0 20px']);
  assert.deepEqual(values('.matchup-member', 'line-height'), ['15px']);
  assert.deepEqual(values('.matchup-side-rows', 'gap'), ['2px']);
});

test('two sides flank VS, pods use two columns, both have centered rows and flexible list layouts', () => {
  assert.deepEqual(values('.live-matchup', 'grid-template-columns'), ['minmax(0, 1fr) auto minmax(0, 1fr)']);
  assert.deepEqual(values('.live-card .live-ffa-grid', 'grid-template-columns'), ['repeat(2, minmax(0, 1fr))']);
  assert.deepEqual(values('.live-card .live-ffa-grid', 'align-content'), ['stretch']);
  for (const body of ['.matchup-side-rows', '.seat-chip.live-ffa-pod']) {
    assert.deepEqual(values(body, 'flex-direction'), ['column']);
    assert.deepEqual(values(body, 'justify-content'), ['center']);
  }
  for (const cls of ['.live-matchup', '.live-ffa-grid']) {
    assert.deepEqual(values('.view-list .live-card ' + cls, 'flex'), ['1 1 340px']);
  }
  assert.deepEqual(values('.seat-name', 'white-space'), ['nowrap']);
  assert.deepEqual(values('.seat-name', 'text-overflow'), ['ellipsis']);
  assert.deepEqual(values('.seat-score', 'margin-left'), ['auto']);
});

test('all 15 themes resolve gold and cyan independently of theme accents', () => {
  const { THEMES } = require('../src/themes');
  const themes = require('node:fs').readFileSync(require.resolve('../renderer/themes.css'), 'utf8')
    .replace(/\/\*[\s\S]*?\*\//g, '');
  const tokens = [
    ...['left', 'right'].flatMap(side => ['accent', 'bg', 'border', 'tag-bg'].map(key => 'team-' + side + '-' + key)),
    'matchup-vs-bg', 'matchup-vs-border', 'matchup-vs-text', 'matchup-divider', 'live-pod-bg', 'live-pod-border',
    'open-crest-bg', 'open-crest-border', 'open-crest-icon', 'open-cta-text',
    'open-host-pill-bg', 'open-host-pill-border', 'open-host-pill-text',
  ];
  assert.equal(THEMES.length, 15);
  for (const theme of THEMES) {
    const selector = '[data-theme="' + theme.id + '"]';
    const resolved = {};
    for (const [, selectors, body] of (css + themes).matchAll(/([^{}]+)\{([^{}]*)\}/g)) {
      if (!selectors.split(',').some(s => [':root', '[data-theme]', selector].includes(s.trim()))) continue;
      for (const [, key, value] of body.matchAll(/--([\w-]+):\s*([^;]+);/g)) resolved[key] = value;
    }
    assert.equal(resolved['team-left-accent'], theme.isLight ? '#854d08' : '#ffd166', theme.id);
    assert.equal(resolved['team-right-accent'], theme.isLight ? '#0369a1' : '#38bdf8', theme.id);
    for (const key of tokens) {
      assert.ok(resolved[key], theme.id + ' missing ' + key);
      assert.ok(css.includes('var(--' + key + ')'), key + ' is unused');
    }
  }
});

test('both grids switch columns together on tablets, phones and short screens', () => {
  const tablet = css.indexOf('@media (max-width: 960px)');
  const mobile = css.indexOf('@media (max-width: 768px), (max-height: 500px)');
  assert.ok(tablet > 0 && mobile > tablet);
  for (const grid of ['.view-tiles .lobby-list-container', '.view-tiles .empty-list-container']) {
    assert.deepEqual(values(grid, 'grid-template-columns', css.slice(tablet, mobile)),
      ['repeat(2, minmax(0, 1fr))']);
    assert.deepEqual(values(grid, 'grid-template-columns', css.slice(mobile)),
      ['minmax(0, 1fr)', 'repeat(2, minmax(0, 1fr))']);
  }
});
