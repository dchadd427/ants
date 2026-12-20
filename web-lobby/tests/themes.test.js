'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const { DEFAULT_THEME_ID, THEMES, normalizeThemeId, getThemeById } = require('../src/themes');

const HEX_COLOR_RE = /^#[0-9a-fA-F]{6}$/;
const EXPECTED_IDS = [
  'colony-obsidian',
  'amber-anthill',
  'emerald-canopy',
  'crimson-swarm',
  'arctic-tundra',
  'neon-cyber',
  'royal-sapphire',
  'volcanic-basalt',
  'mossy-hollow',
  'sunlit-sandstone',
  'meadow-morning',
  'picnic-linen',
  'glacier-daylight',
  'honeycomb-ivory',
  'lavender-mist',
];

const EXPECTED_LIGHT_IDS = [
  'sunlit-sandstone',
  'meadow-morning',
  'picnic-linen',
  'glacier-daylight',
  'honeycomb-ivory',
  'lavender-mist',
];

test('exports 15 distinct themes with colony-obsidian as default', () => {
  assert.equal(DEFAULT_THEME_ID, 'colony-obsidian');
  assert.equal(THEMES.length, 15);

  const ids = THEMES.map((t) => t.id);
  assert.equal(new Set(ids).size, 15);
  assert.deepEqual(ids, EXPECTED_IDS);
});

test('every theme has valid metadata, light flag, and 4 hex swatches', () => {
  for (const theme of THEMES) {
    assert.equal(typeof theme.id, 'string');
    assert.ok(theme.id.length > 0);
    assert.equal(typeof theme.name, 'string');
    assert.ok(theme.name.trim().length > 0, `theme ${theme.id} must have a non-empty name`);
    assert.equal(typeof theme.tagline, 'string');
    assert.ok(theme.tagline.trim().length > 0, `theme ${theme.id} must have a non-empty tagline`);
    assert.equal(typeof theme.isLight, 'boolean');
    assert.ok(Array.isArray(theme.swatches), `theme ${theme.id} swatches must be an array`);
    assert.equal(theme.swatches.length, 4, `theme ${theme.id} must define 4 swatches`);
    for (const swatch of theme.swatches) {
      assert.match(swatch, HEX_COLOR_RE, `theme ${theme.id} has invalid hex swatch ${swatch}`);
    }
  }

  const lightThemes = THEMES.filter((t) => t.isLight).map((t) => t.id);
  const darkThemes = THEMES.filter((t) => !t.isLight).map((t) => t.id);
  assert.equal(darkThemes.length, 9);
  assert.ok(lightThemes.length >= 6, 'must define at least 6 light themes');
  assert.deepEqual(lightThemes, EXPECTED_LIGHT_IDS);
});

test('normalizeThemeId accepts valid IDs and trims/lowercases them', () => {
  for (const id of EXPECTED_IDS) {
    assert.equal(normalizeThemeId(id), id);
    assert.equal(normalizeThemeId(`  ${id.toUpperCase()}  `), id);
  }
});

test('normalizeThemeId falls back to default for invalid, empty, and non-string inputs', () => {
  const invalidInputs = [
    '',
    '   ',
    'unknown-theme',
    'dark',
    null,
    undefined,
    42,
    {},
    [],
    true,
  ];
  for (const input of invalidInputs) {
    assert.equal(normalizeThemeId(input), DEFAULT_THEME_ID);
  }
});

test('getThemeById returns the matching theme or default fallback', () => {
  assert.equal(getThemeById('arctic-tundra').name, 'Arctic Tundra');
  assert.equal(getThemeById('royal-sapphire').name, 'Royal Sapphire');
  assert.equal(getThemeById('meadow-morning').isLight, true);
  assert.equal(getThemeById('lavender-mist').name, 'Lavender Mist');
  assert.equal(getThemeById('not-a-theme').id, DEFAULT_THEME_ID);
});
