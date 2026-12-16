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

test('all tile rows follow the tallest card and share a single minimum', () => {
  for (const grid of ['.view-tiles .lobby-list-container', '.view-tiles .empty-list-container']) {
    assert.deepEqual(values(grid, 'grid-auto-rows'), ['1fr']);
  }
  for (const card of ['.view-tiles .lobby-card', '.view-tiles .empty-slot']) {
    assert.deepEqual(values(card, 'min-height'), ['178px']);
    assert.deepEqual(values(card, 'min-block-size'), []);
    assert.deepEqual(values(card, 'height'), []);
    assert.ok(values(card, 'align-items').every(value => value === 'stretch'));
  }
});

test('four live seats stay compact with full-width, readable names', () => {
  const live = '.view-tiles .live-card';
  assert.deepEqual(values(live, 'padding'), ['8px 10px']);
  assert.deepEqual(values(live, 'gap'), ['5px']);
  assert.deepEqual(values(live + ' .card-header', 'gap'), ['6px']);
  for (const thumb of [' .map-thumb', ' .map-thumb-fallback']) {
    assert.deepEqual(values(live + thumb, 'height'), ['30px']);
  }
  assert.deepEqual(values(live + ' .card-roster', 'grid-template-columns'), ['minmax(0, 1fr)']);
  assert.deepEqual(values(live + ' .card-roster', 'gap'), ['2px']);
  assert.deepEqual(values(live + ' .seat-chip', 'padding'), ['1px 5px']);
  assert.deepEqual(values(live + ' .seat-chip', 'line-height'), ['1.3']);
  assert.deepEqual(values(live + ' .seat-chip', 'gap'), ['4px']);
  assert.deepEqual(values('.seat-name', 'flex'), ['1 1 auto']);
  assert.deepEqual(values(live + ' .seat-name', 'overflow-wrap'), ['anywhere']);
  assert.deepEqual(values(live + ' .seat-name', 'white-space'), ['normal']);
  assert.deepEqual(values(live + ' .card-footer', 'padding-top'), ['3px']);
  assert.deepEqual(values(live + ' .card-footer', 'gap'), ['5px']);
});

test('both grids switch columns together on tablets, phones and short screens', () => {
  const tablet = css.indexOf('@media (max-width: 960px)');
  const mobile = css.indexOf('@media (max-width: 768px), (max-height: 500px)');
  assert.ok(tablet > 0 && mobile > tablet);
  for (const grid of ['.view-tiles .lobby-list-container', '.view-tiles .empty-list-container']) {
    assert.deepEqual(values(grid, 'grid-template-columns', css.slice(tablet, mobile)),
      ['repeat(2, minmax(0, 1fr))']);
    assert.deepEqual(values(grid, 'grid-template-columns', css.slice(mobile)), ['minmax(0, 1fr)']);
  }
});
