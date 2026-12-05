'use strict';

const DEFAULT_THEME_ID = 'colony-obsidian';

const THEMES = Object.freeze([
  Object.freeze({
    id: 'colony-obsidian',
    name: 'Colony Obsidian',
    tagline: 'Deep obsidian slate & warm amber gold',
    isLight: false,
    swatches: Object.freeze(['#070b10', '#101823', '#f0bc56', '#168a4a']),
  }),
  Object.freeze({
    id: 'amber-anthill',
    name: 'Amber Anthill',
    tagline: 'Warm espresso earth, burnt honey & crimson',
    isLight: false,
    swatches: Object.freeze(['#120b07', '#21140d', '#f5a623', '#c83e2b']),
  }),
  Object.freeze({
    id: 'emerald-canopy',
    name: 'Emerald Canopy',
    tagline: 'Deep forest pine, jade & glowing moss',
    isLight: false,
    swatches: Object.freeze(['#05110c', '#0c2017', '#34d399', '#a3e635']),
  }),
  Object.freeze({
    id: 'crimson-swarm',
    name: 'Crimson Swarm',
    tagline: 'Volcanic charcoal, blood ruby & ember gold',
    isLight: false,
    swatches: Object.freeze(['#110709', '#1f0e12', '#f43f5e', '#f59e0b']),
  }),
  Object.freeze({
    id: 'arctic-tundra',
    name: 'Arctic Tundra',
    tagline: 'Midnight frost, glacier cyan & ice silver',
    isLight: false,
    swatches: Object.freeze(['#060d17', '#0e1b2d', '#38bdf8', '#cbd5e1']),
  }),
  Object.freeze({
    id: 'neon-cyber',
    name: 'Neon Cyber',
    tagline: 'Obsidian indigo, electric violet & cyber cyan',
    isLight: false,
    swatches: Object.freeze(['#090714', '#141029', '#a855f7', '#22d3ee']),
  }),
  Object.freeze({
    id: 'sunlit-sandstone',
    name: 'Sunlit Sandstone',
    tagline: 'Warm parchment sandstone, deep ink & terracotta',
    isLight: true,
    swatches: Object.freeze(['#f5efe2', '#ebe2cf', '#b84a1e', '#1e6f43']),
  }),
]);

const THEME_MAP = new Map(THEMES.map((theme) => [theme.id, theme]));

function normalizeThemeId(raw) {
  if (typeof raw !== 'string') return DEFAULT_THEME_ID;
  const candidate = raw.trim().toLowerCase();
  return THEME_MAP.has(candidate) ? candidate : DEFAULT_THEME_ID;
}

function getThemeById(raw) {
  return THEME_MAP.get(normalizeThemeId(raw));
}

const AntsThemes = Object.freeze({
  DEFAULT_THEME_ID,
  THEMES,
  normalizeThemeId,
  getThemeById,
});

if (typeof module !== 'undefined' && module.exports) {
  module.exports = AntsThemes;
}
if (typeof window !== 'undefined') {
  window.AntsThemes = AntsThemes;
}
