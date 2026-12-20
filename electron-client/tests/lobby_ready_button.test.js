'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const { THEMES } = require('../src/themes');

const CLIENT_DIR = path.resolve(__dirname, '..');
const STYLES_PATH = path.join(CLIENT_DIR, 'renderer', 'styles.css');
const THEMES_CSS_PATH = path.join(CLIENT_DIR, 'renderer', 'themes.css');
const APP_JS_PATH = path.join(CLIENT_DIR, 'renderer', 'app.js');

function parseHexRgb(hex) {
  const clean = hex.trim().replace(/^#/, '');
  const full = clean.length === 3
    ? clean.split('').map((c) => c + c).join('')
    : clean;
  return [
    parseInt(full.slice(0, 2), 16),
    parseInt(full.slice(2, 4), 16),
    parseInt(full.slice(4, 6), 16),
  ];
}

function parseRgba(rgbaStr) {
  const m = /rgba?\(\s*([\d.]+)\s*,\s*([\d.]+)\s*,\s*([\d.]+)(?:\s*,\s*([\d.]+))?\s*\)/i.exec(rgbaStr);
  assert.ok(m, `expected rgba/rgb value, got: ${rgbaStr}`);
  return [Number(m[1]), Number(m[2]), Number(m[3]), m[4] === undefined ? 1 : Number(m[4])];
}

function compositeOver(fgRgba, bgRgb) {
  const a = fgRgba[3];
  return [
    fgRgba[0] * a + bgRgb[0] * (1 - a),
    fgRgba[1] * a + bgRgb[1] * (1 - a),
    fgRgba[2] * a + bgRgb[2] * (1 - a),
  ];
}

function relativeLuminance([r, g, b]) {
  const chan = (v) => {
    const s = v / 255;
    return s <= 0.03928 ? s / 12.92 : ((s + 0.055) / 1.055) ** 2.4;
  };
  return 0.2126 * chan(r) + 0.7152 * chan(g) + 0.0722 * chan(b);
}

function contrastRatio(rgbA, rgbB) {
  const l1 = relativeLuminance(rgbA);
  const l2 = relativeLuminance(rgbB);
  const hi = Math.max(l1, l2);
  const lo = Math.min(l1, l2);
  return (hi + 0.05) / (lo + 0.05);
}

function extractCssRule(css, exactSelector) {
  const escaped = exactSelector.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
  const re = new RegExp(`(?:^|\\n)${escaped}\\s*\\{([^}]*)\\}`);
  const m = re.exec(css);
  assert.ok(m, `CSS rule not found for selector: ${exactSelector}`);
  return m[1];
}

test('Issue #463: Ready button visual hierarchy makes unready READY UP the bright green primary CTA and .is-ready a calm settled confirmation', () => {
  const css = fs.readFileSync(STYLES_PATH, 'utf8');

  const mainUnready = extractCssRule(css, '.launch-btn-ready');
  const mainReady = extractCssRule(css, '.launch-btn-ready.is-ready');
  const mainReadyHover = extractCssRule(css, '.launch-btn-ready.is-ready:hover:not(:disabled)');

  const seatUnready = extractCssRule(css, '.seat-ready-toggle-btn');
  const seatReady = extractCssRule(css, '.seat-ready-toggle-btn.is-ready');
  const seatReadyHover = extractCssRule(css, '.seat-ready-toggle-btn.is-ready:hover:not(:disabled)');

  // 1. Unready state (:not(.is-ready)) must be the solid green primary CTA with white text and crisp #52df8f border
  for (const [label, block] of [['.launch-btn-ready', mainUnready], ['.seat-ready-toggle-btn', seatUnready]]) {
    assert.match(
      block,
      /background:\s*linear-gradient\(180deg,\s*#21b060\s+0%,\s*#168a4a\s+60%,\s*#106a38\s+100%\)/i,
      `${label} unready state must use the primary solid green CTA gradient`
    );
    assert.match(block, /border:\s*1\.5px\s+solid\s+#52df8f/i, `${label} unready state must have crisp #52df8f border`);
    assert.match(block, /color:\s*#fff(?:fff)?\b/i, `${label} unready state must use white text`);
    assert.match(block, /box-shadow:\s*[^;]*rgba\(22,\s*138,\s*74/i, `${label} unready state must carry subtle emerald CTA glow`);
    assert.doesNotMatch(block, /245,\s*158,\s*11|#fde68a|--gold/i, `${label} unready state must not render as subdued amber`);
  }

  // 2. Settled .is-ready state must be calm translucent emerald glass, muted #86efac text, subtle border, zero loud CTA glow
  for (const [label, block] of [['.launch-btn-ready.is-ready', mainReady], ['.seat-ready-toggle-btn.is-ready', seatReady]]) {
    assert.match(block, /background:\s*rgba\(33,\s*176,\s*96,\s*0\.14\)/i, `${label} must use calm emerald-tinted glass background`);
    assert.match(block, /border-color:\s*rgba\(82,\s*223,\s*143,\s*0\.45\)/i, `${label} must use settled outlined border`);
    assert.match(block, /color:\s*#86efac\b/i, `${label} must use calm #86efac confirmation text`);
    assert.match(block, /box-shadow:\s*none\b/i, `${label} must remove loud CTA glow`);
    assert.doesNotMatch(block, /linear-gradient/i, `${label} must not look like a glowing primary CTA`);
  }

  // 3. Hovering .is-ready hints click-to-unready with subtle amber tint
  for (const [label, block] of [
    ['.launch-btn-ready.is-ready:hover:not(:disabled)', mainReadyHover],
    ['.seat-ready-toggle-btn.is-ready:hover:not(:disabled)', seatReadyHover],
  ]) {
    assert.match(block, /background:\s*rgba\(245,\s*158,\s*11,\s*0\.16\)/i, `${label} hints click-to-unready`);
    assert.match(block, /color:\s*#fde68a\b/i, `${label} uses high-contrast warm amber hover text`);
    assert.match(block, /box-shadow:\s*none\b/i, `${label} keeps settled zero-glow outline on hover`);
  }

  // 4. Seat status badges (.badge.not-ready amber / .badge.open green) remain distinct
  const notReadyBadge = extractCssRule(css, '.badge.not-ready');
  assert.match(notReadyBadge, /rgba\(245,\s*158,\s*11,\s*0\.16\)/i, '.badge.not-ready stays amber');
  assert.match(css, /\.badge\.open\s*\{[^}]*rgba\(22,\s*138,\s*74/i, '.badge.open stays green');
});

test('Issue #463: Light-theme overrides preserve WCAG AA (>= 4.5:1) contrast in both unready CTA and settled .is-ready states across all 6 light themes', () => {
  const css = fs.readFileSync(STYLES_PATH, 'utf8');
  const themesCss = fs.readFileSync(THEMES_CSS_PATH, 'utf8');
  const lightThemes = THEMES.filter((t) => t.isLight);
  assert.equal(lightThemes.length, 6);

  // Ensure light-theme amber override no longer hijacks :not(.is-ready) buttons with brown text over green CTA
  const amberBlockMatch = /:is\([^)]*sunlit-sandstone[^)]*\)\s+\.badge\.not-ready,[\s\S]*?\{([^}]*)\}/.exec(css);
  assert.ok(amberBlockMatch, 'light-theme .badge.not-ready rule must exist');
  const amberFullRule = amberBlockMatch[0];
  assert.ok(!amberFullRule.includes('.launch-btn-ready:not(.is-ready)'), 'light-theme amber text rule must NOT target .launch-btn-ready:not(.is-ready)');
  assert.ok(!amberFullRule.includes('.seat-ready-toggle-btn:not(.is-ready)'), 'light-theme amber text rule must NOT target .seat-ready-toggle-btn:not(.is-ready)');

  // Verify light-theme unready CTA stops all satisfy WCAG AA (>= 4.5:1) against white #ffffff text
  const ltUnreadyMatch = /\.seat-ready-toggle-btn:not\(\.is-ready\),\s*:is\([^)]+\)\s+\.launch-btn-ready:not\(\.is-ready\)\s*\{([^}]*)\}/.exec(css);
  assert.ok(ltUnreadyMatch, 'light-theme :not(.is-ready) CTA rule must exist');
  assert.match(ltUnreadyMatch[1], /color:\s*#ffffff/i);
  const stopMatches = [...ltUnreadyMatch[1].matchAll(/#([0-9a-f]{6})\s+\d+%/gi)].map((m) => `#${m[1]}`);
  assert.equal(stopMatches.length, 3, 'light-theme CTA gradient has 3 stops');
  const white = parseHexRgb('#ffffff');
  for (const stopHex of stopMatches) {
    const ratio = contrastRatio(white, parseHexRgb(stopHex));
    assert.ok(ratio >= 4.5, `light-theme unready CTA gradient stop ${stopHex} must meet WCAG AA 4.5:1 with white text (got ${ratio.toFixed(2)}:1)`);
  }

  // Verify dark-theme settled .is-ready (#86efac over rgba(33,176,96,0.14) on dark panel #0e1318) meets WCAG AA
  const darkReadyBg = compositeOver(parseRgba('rgba(33, 176, 96, 0.14)'), parseHexRgb('#0e1318'));
  const darkReadyRatio = contrastRatio(parseHexRgb('#86efac'), darkReadyBg);
  assert.ok(darkReadyRatio >= 4.5, `dark-theme .is-ready contrast must be >= 4.5:1 (got ${darkReadyRatio.toFixed(2)}:1)`);

  // Verify light-theme settled .is-ready rule exists and every light theme's --lt-emerald-text / --lt-emerald-bg meets WCAG AA
  const ltReadyMatch = /\.seat-ready-toggle-btn\.is-ready,\s*:is\([^)]+\)\s+\.launch-btn-ready\.is-ready\s*\{([^}]*)\}/.exec(css);
  assert.ok(ltReadyMatch, 'light-theme .is-ready rule must exist');
  assert.match(ltReadyMatch[1], /var\(--lt-emerald-bg/);
  assert.match(ltReadyMatch[1], /var\(--lt-emerald-text/);
  assert.match(ltReadyMatch[1], /box-shadow:\s*none/);

  for (const lt of lightThemes) {
    const blockRe = new RegExp(`\\[data-theme="${lt.id}"\\]\\s*\\{([\\s\\S]*?)\\n\\}`);
    const m = blockRe.exec(themesCss);
    assert.ok(m, `themes.css must define [data-theme="${lt.id}"]`);
    const textHex = /--lt-emerald-text:\s*(#[0-9a-fA-F]{6})/.exec(m[1]);
    const bgRgba = /--lt-emerald-bg:\s*(rgba\([^)]+\))/.exec(m[1]);
    assert.ok(textHex && bgRgba, `${lt.id} must define --lt-emerald-text and --lt-emerald-bg`);
    // Swatch[0] is each light theme's primary light surface
    const surfaceRgb = parseHexRgb(lt.swatches[0]);
    const blendedBg = compositeOver(parseRgba(bgRgba[1]), surfaceRgb);
    const ratio = contrastRatio(parseHexRgb(textHex[1]), blendedBg);
    assert.ok(ratio >= 4.5, `${lt.id} settled .is-ready contrast must meet WCAG AA 4.5:1 (got ${ratio.toFixed(2)}:1)`);
  }
});

test('Issue #463: app.js keeps READY UP / READY ✓ labels, .is-ready class, aria-pressed, and clear waiting-for-host tooltips in sync', () => {
  const appJs = fs.readFileSync(APP_JS_PATH, 'utf8');

  assert.ok(
    appJs.includes("rowReadyBtn.setAttribute('aria-pressed', seat.ready ? 'true' : 'false')"),
    'inline seat Ready button updates aria-pressed'
  );
  assert.ok(
    appJs.includes("readyBtn.setAttribute('aria-pressed', isReady ? 'true' : 'false')"),
    'footer Ready button updates aria-pressed'
  );
  assert.ok(
    appJs.includes('Ready and waiting for host \\u2014 click to unready'),
    'ready tooltip explains player is already ready and clicking unreadies'
  );
  assert.ok(
    appJs.includes("isReady ? 'READY \\u2713' : 'READY UP'"),
    'footer Ready button label toggles between READY UP and READY ✓'
  );
});
