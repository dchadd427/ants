'use strict';

const test = require('node:test');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');

const settingsIni = require('../src/settings_ini');
const securityGuards = require('../src/security_guards');
const gamepadUI = require('../renderer/gamepad_ui');
const webGamepadBridge = require('../../web/gamepad_bridge');

test('settings_ini persists, clamps, normalizes, and resets gamepad settings', () => {
  const map = settingsIni.parseIniText('');
  settingsIni.applyGameSettingsToMap(map, {
    gamepadDeadzone: 28,
    gamepadSensitivity: 82,
    gamepadGlyphs: 'ps5',
  });
  const parsed = settingsIni.mapToGameSettings(map);
  assert.equal(parsed.gamepadDeadzone, 28);
  assert.equal(parsed.gamepadSensitivity, 82);
  assert.equal(parsed.gamepadGlyphs, 'playstation');

  // Clamping out-of-range values
  settingsIni.applyGameSettingsToMap(map, {
    gamepadDeadzone: 1,
    gamepadSensitivity: 999,
    gamepadGlyphs: 'switch',
  });
  const clamped = settingsIni.mapToGameSettings(map);
  assert.equal(clamped.gamepadDeadzone, 5);
  assert.equal(clamped.gamepadSensitivity, 100);
  assert.equal(clamped.gamepadGlyphs, 'nintendo');

  // Reset restores defaults and strips gamepad keys while preserving name
  map.set('name', 'PlayerOne');
  const resetRes = settingsIni.resetIniText(settingsIni.serializeIniMap(map));
  assert.equal(resetRes.settings.gamepadDeadzone, 15);
  assert.equal(resetRes.settings.gamepadSensitivity, 50);
  assert.equal(resetRes.settings.gamepadGlyphs, 'auto');
  assert.match(resetRes.text, /name=PlayerOne/);
  assert.doesNotMatch(resetRes.text, /gamepad_deadzone=/);
});

test('security_guards sanitizes gamepadDeadzone, gamepadSensitivity, and gamepadGlyphs', () => {
  const clean = securityGuards.sanitizeSettingsPatch({
    gamepadDeadzone: 3,
    gamepadSensitivity: 120,
    gamepadGlyphs: 'PlayStation',
    unknownKey: 'drop-me',
  });
  assert.equal(clean.gamepadDeadzone, 5);
  assert.equal(clean.gamepadSensitivity, 100);
  assert.equal(clean.gamepadGlyphs, 'playstation');
  assert.equal(clean.unknownKey, undefined);

  const badGlyph = securityGuards.sanitizeSettingsPatch({ gamepadGlyphs: 'atari' });
  assert.equal(badGlyph.gamepadGlyphs, undefined);
});

test('gamepad_ui glyph detection and radial deadzone math match C++ engine rules', () => {
  assert.equal(gamepadUI.detectGlyphStyle('DualSense Wireless Controller'), 'playstation');
  assert.equal(gamepadUI.detectGlyphStyle('Nintendo Switch Pro Controller'), 'nintendo');
  assert.equal(gamepadUI.detectGlyphStyle('Xbox Wireless Controller'), 'xbox');
  assert.equal(gamepadUI.resolveGlyphStyle('auto', 'DualShock 4'), 'playstation');
  assert.equal(gamepadUI.resolveGlyphStyle('xbox', 'DualShock 4'), 'xbox');
  assert.equal(gamepadUI.promptsForStyle('playstation', '').confirm, 'Cross');
  assert.equal(gamepadUI.promptsForStyle('nintendo', '').pause, '+');

  assert.deepEqual(gamepadUI.applyRadialDeadzone(0.10, -0.05, 15), { x: 0, y: 0 });
  const full = gamepadUI.applyRadialDeadzone(1.0, 0.0, 15);
  assert.ok(Math.abs(full.x - 1.0) < 1e-4);
  assert.equal(full.y, 0);
});

test('gamepad_ui handles connect/disconnect, idle RAF discipline, slider step, tabs, and modals', () => {
  let rafCount = 0;
  let cancelCount = 0;
  const listeners = new Map();
  let clicked = [];
  let activeEl = null;

  function makeEl(tag, opts = {}) {
    const classSet = new Set(opts.classes || []);
    const attrs = { ...(opts.attrs || {}) };
    const el = {
      tagName: tag.toUpperCase(),
      id: opts.id || '',
      type: opts.type || '',
      min: opts.min !== undefined ? String(opts.min) : '',
      max: opts.max !== undefined ? String(opts.max) : '',
      step: opts.step !== undefined ? String(opts.step) : '1',
      value: opts.value !== undefined ? String(opts.value) : '',
      hidden: Boolean(opts.hidden),
      disabled: false,
      dispatched: [],
      classList: {
        contains: (c) => classSet.has(c),
        toggle: (c, force) => {
          if (force === undefined) {
            if (classSet.has(c)) classSet.delete(c);
            else classSet.add(c);
          } else if (force) classSet.add(c);
          else classSet.delete(c);
        },
        add: (c) => classSet.add(c),
        remove: (c) => classSet.delete(c),
      },
      getAttribute: (k) => (Object.prototype.hasOwnProperty.call(attrs, k) ? attrs[k] : null),
      setAttribute: (k, v) => { attrs[k] = String(v); },
      getBoundingClientRect: () => opts.rect || { left: 0, top: 0, width: 80, height: 32 },
      focus: () => { activeEl = el; },
      click: () => { clicked.push(el.id || tag); },
      dispatchEvent: (ev) => { el.dispatched.push(ev.type); },
      closest: () => null,
    };
    return el;
  }

  const btn1 = makeEl('button', { id: 'btnCreate', rect: { left: 10, top: 10, width: 100, height: 36 } });
  const slider = makeEl('input', {
    id: 'sliderDeadzone',
    type: 'range',
    min: 5,
    max: 45,
    value: 15,
    rect: { left: 10, top: 60, width: 160, height: 24 },
  });
  const tab1 = makeEl('button', { id: 'tabAudio', classes: ['settings-nav-btn', 'active'] });
  const tab2 = makeEl('button', { id: 'tabControls', classes: ['settings-nav-btn'] });
  const closeBtn = makeEl('button', { id: 'btnCloseSettings' });
  const modal = makeEl('div', { id: 'settingsOverlay', classes: ['modal-backdrop'] });
  modal.querySelectorAll = (sel) => {
    if (sel.includes('.settings-nav-btn')) return [tab1, tab2];
    return [btn1, slider, closeBtn];
  };
  modal.querySelector = () => closeBtn;

  const body = {
    classList: {
      classes: new Set(),
      toggle(c, on) { if (on) this.classes.add(c); else this.classes.delete(c); },
      contains(c) { return this.classes.has(c); },
    },
    dataset: {},
    querySelectorAll: () => [btn1, slider],
  };

  let pads = [];
  const doc = {
    body,
    get activeElement() { return activeEl; },
    getElementById: (id) => (id === 'settingsOverlay' ? modal : null),
    querySelectorAll: (sel) => {
      if (sel.includes('.modal-backdrop')) return modal.hidden ? [] : [modal];
      if (sel.includes('.settings-nav-btn')) return [tab1, tab2];
      return [btn1, slider];
    },
    dispatchEvent: () => {},
  };
  const win = {
    document: doc,
    navigator: { getGamepads: () => pads },
    Event: function (type) { this.type = type; },
    KeyboardEvent: function (type, init) { this.type = type; Object.assign(this, init || {}); },
    CustomEvent: function (type, init) { this.type = type; this.detail = init && init.detail; },
    requestAnimationFrame: () => { rafCount += 1; return rafCount; },
    cancelAnimationFrame: () => { cancelCount += 1; },
    addEventListener: (ev, fn) => listeners.set(ev, fn),
    removeEventListener: (ev) => listeners.delete(ev),
    dispatchEvent: () => {},
  };

  const ctrl = gamepadUI.createController({ win, doc, navigator: win.navigator });
  ctrl.start();
  assert.equal(rafCount, 0, 'must not start RAF loop when no gamepad is connected');

  // Connect PlayStation controller
  const fakePad = {
    id: 'DualSense Wireless Controller',
    connected: true,
    axes: [0, 0, 0, 0],
    buttons: Array.from({ length: 16 }, () => ({ pressed: false, value: 0 })),
  };
  pads = [fakePad];
  ctrl.onGamepadConnected({ gamepad: fakePad });
  assert.equal(rafCount, 1);
  assert.equal(ctrl.getStatus().resolvedGlyphs, 'playstation');
  assert.equal(body.dataset.gamepadGlyphs, 'playstation');

  // Step down focuses btn1, then slider
  fakePad.buttons[13] = { pressed: true, value: 1 }; // D-pad Down
  ctrl.stepFrame(fakePad, 0.016);
  assert.equal(activeEl, btn1);
  assert.equal(body.classList.contains('is-gamepad-active'), true);

  fakePad.buttons[13] = { pressed: false, value: 0 };
  ctrl.stepFrame(fakePad, 0.016);
  fakePad.buttons[13] = { pressed: true, value: 1 };
  ctrl.stepFrame(fakePad, 0.016);
  assert.equal(activeEl, slider);

  // Right on range slider increments value & fires input/change
  fakePad.buttons[13] = { pressed: false, value: 0 };
  fakePad.buttons[15] = { pressed: true, value: 1 }; // D-pad Right
  ctrl.stepFrame(fakePad, 0.016);
  assert.ok(Number(slider.value) > 15);
  assert.ok(slider.dispatched.includes('input'));

  // RB switches Settings tab
  fakePad.buttons[15] = { pressed: false, value: 0 };
  fakePad.buttons[5] = { pressed: true, value: 1 }; // RB
  ctrl.stepFrame(fakePad, 0.016);
  assert.ok(clicked.includes('tabControls'));

  // B closes open modal
  fakePad.buttons[5] = { pressed: false, value: 0 };
  fakePad.buttons[1] = { pressed: true, value: 1 }; // East / B
  ctrl.stepFrame(fakePad, 0.016);
  assert.ok(clicked.includes('btnCloseSettings'));

  // Pointer input clears active focus styling
  ctrl.onPointerInput();
  assert.equal(body.classList.contains('is-gamepad-active'), false);

  // Disconnect cancels RAF cleanly
  pads = [];
  ctrl.onGamepadDisconnected();
  assert.equal(ctrl.getStatus().connected, false);
  assert.equal(cancelCount, 1);
  ctrl.stop();
});

test('web/gamepad_bridge forwards settings to Module._ants_menu_set and detects glyphs', () => {
  const calls = [];
  const mod = { _ants_menu_set: (id, val, save) => calls.push([id, val, save]) };
  const ok = webGamepadBridge.applySettingsToModule(mod, {
    gamepadDeadzone: 22,
    gamepadSensitivity: 64,
    gamepadGlyphs: 'nintendo',
  });
  assert.equal(ok, true);
  assert.deepEqual(calls, [
    [40, 22, 0],
    [41, 64, 0],
    [42, 3, 0],
  ]);
  assert.equal(webGamepadBridge.detectGlyphStyle('Sony DualSense'), 'playstation');
});

test('mobile portrait/landscape polish and gamepad assets are wired across renderer and build scripts', () => {
  const rootDir = path.resolve(__dirname, '..', '..');
  const styles = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'styles.css'), 'utf8');
  const chatCss = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'chat_plus.css'), 'utf8');
  const html = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'index.html'), 'utf8');
  const shell = fs.readFileSync(path.join(rootDir, 'web', 'shell.html'), 'utf8');
  const buildWeb = fs.readFileSync(path.join(rootDir, 'scripts/build_web.sh'), 'utf8');
  const buildSite = fs.readFileSync(path.join(rootDir, 'scripts/build_site.sh'), 'utf8');

  assert.match(styles, /\.gp-status-badge/);
  assert.match(styles, /body\.is-gamepad-active/);
  assert.match(styles, /@media \(max-width: 1024px\) and \(min-width: 769px\)/);
  assert.match(styles, /env\(safe-area-inset-bottom/);
  assert.match(chatCss, /@media \(max-height: 500px\)/);
  assert.match(chatCss, /\.chat-emoji-picker/);
  assert.match(html, /id="sliderGamepadDeadzone"/);
  assert.match(html, /id="sliderGamepadSensitivity"/);
  assert.match(html, /id="setGamepadGlyphsGroup"/);
  assert.match(html, /<script src="gamepad_ui\.js"><\/script>/);
  assert.match(shell, /<script src="gamepad_bridge\.js"><\/script>/);
  assert.match(buildWeb, /gamepad_bridge\.js/);
  assert.match(buildSite, /gamepad_ui\.js/);
});

test('Issue #249: No controller detected badge wraps without clipping and Window/Launcher lifecycle moves to desktop-only Client tab', () => {
  const rootDir = path.resolve(__dirname, '..', '..');
  const styles = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'styles.css'), 'utf8');
  const html = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'index.html'), 'utf8');
  const modalsSrc = fs.readFileSync(path.join(rootDir, 'electron-client', 'renderer', 'ui_modals.js'), 'utf8');

  // 1. Non-clipping badge & wrapping card header
  assert.match(styles, /\.s-card-head\s*\{[^}]*flex-wrap:\s*wrap;/);
  assert.match(styles, /\.s-card-head\s*>\s*div:first-child\s*\{[^}]*min-width:\s*0;/);
  assert.match(styles, /\.gp-status-badge\s*\{[^}]*flex-shrink:\s*0;[^}]*white-space:\s*normal;[^}]*max-width:\s*100%;/s);
  assert.doesNotMatch(styles, /\.gp-status-badge\s*\{[^}]*text-overflow:\s*ellipsis;/s);

  // 2. Controller card lives in stabControls (not stabInterface)
  const ifaceSlice = html.slice(html.indexOf('id="stabInterface"'), html.indexOf('id="stabControls"'));
  const ctrlSlice = html.slice(html.indexOf('id="stabControls"'), html.indexOf('id="stabGameplay"'));
  assert.doesNotMatch(ifaceSlice, /gamepadStatusBadge|sliderGamepadDeadzone/);
  assert.match(ctrlSlice, /id="gamepadStatusBadge"/);
  assert.match(ctrlSlice, /id="sliderGamepadDeadzone"/);

  // 3. Window & Launcher (close action, auto-minimize, launchAtLogin) lives in stabClient, NOT stabGameplay
  const gameplaySlice = html.slice(html.indexOf('id="stabGameplay"'), html.indexOf('id="stabClient"'));
  const clientSlice = html.slice(html.indexOf('id="stabClient"'), html.indexOf('id="stabAccount"'));
  assert.doesNotMatch(gameplaySlice, /gameplayWindowCard|toggleLaunchAtLogin|setCloseActionGroup/);
  for (const id of [
    'gameplayWindowCard',
    'gameplayCloseActionRow',
    'setCloseActionGroup',
    'toggleAutoMinimize',
    'gameplayLaunchAtLoginRow',
    'launchAtLoginTitle',
    'launchAtLoginDesc',
    'toggleLaunchAtLogin',
  ]) {
    assert.ok(clientSlice.includes(`id="${id}"`), `expected ${id} inside #stabClient`);
  }
  assert.match(html, /id="sNavClient"[^>]*data-stab="client"/);
  assert.match(modalsSrc, /'client'/);
  assert.match(modalsSrc, /sNavClient/);
});
