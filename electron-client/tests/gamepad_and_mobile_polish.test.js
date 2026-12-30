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
  assert.equal(settingsIni.mapToGameSettings(map).inputDevice, 'kbm', 'defaults to Keyboard & Mouse Only');
  settingsIni.applyGameSettingsToMap(map, {
    inputDevice: 'device:DualSense Wireless Controller',
    gamepadDeadzone: 28,
    gamepadSensitivity: 82,
    gamepadGlyphs: 'ps5',
  });
  const parsed = settingsIni.mapToGameSettings(map);
  assert.equal(parsed.inputDevice, 'device:DualSense Wireless Controller');
  assert.equal(parsed.gamepadDeadzone, 28);
  assert.equal(parsed.gamepadSensitivity, 82);
  assert.equal(parsed.gamepadGlyphs, 'playstation');

  // Clamping out-of-range values
  settingsIni.applyGameSettingsToMap(map, {
    inputDevice: 'auto',
    gamepadDeadzone: 1,
    gamepadSensitivity: 999,
    gamepadGlyphs: 'switch',
  });
  const clamped = settingsIni.mapToGameSettings(map);
  assert.equal(clamped.inputDevice, 'auto');
  assert.equal(clamped.gamepadDeadzone, 5);
  assert.equal(clamped.gamepadSensitivity, 100);
  assert.equal(clamped.gamepadGlyphs, 'nintendo');

  // Reset restores defaults and strips gamepad keys while preserving name
  map.set('name', 'PlayerOne');
  const resetRes = settingsIni.resetIniText(settingsIni.serializeIniMap(map));
  assert.equal(resetRes.settings.inputDevice, 'kbm');
  assert.equal(resetRes.settings.gamepadDeadzone, 15);
  assert.equal(resetRes.settings.gamepadSensitivity, 50);
  assert.equal(resetRes.settings.gamepadGlyphs, 'auto');
  assert.match(resetRes.text, /name=PlayerOne/);
  assert.doesNotMatch(resetRes.text, /input_device=/);
  assert.doesNotMatch(resetRes.text, /gamepad_deadzone=/);
});

test('security_guards sanitizes inputDevice, gamepadDeadzone, gamepadSensitivity, and gamepadGlyphs', () => {
  const clean = securityGuards.sanitizeSettingsPatch({
    inputDevice: 'device:Xbox Wireless Controller',
    gamepadDeadzone: 3,
    gamepadSensitivity: 120,
    gamepadGlyphs: 'PlayStation',
    unknownKey: 'drop-me',
  });
  assert.equal(clean.inputDevice, 'device:Xbox Wireless Controller');
  assert.equal(clean.gamepadDeadzone, 5);
  assert.equal(clean.gamepadSensitivity, 100);
  assert.equal(clean.gamepadGlyphs, 'playstation');
  assert.equal(clean.unknownKey, undefined);

  const badGlyph = securityGuards.sanitizeSettingsPatch({ gamepadGlyphs: 'atari', inputDevice: 'device:bad\nctl' });
  assert.equal(badGlyph.gamepadGlyphs, undefined);
  assert.equal(badGlyph.inputDevice, undefined);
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
  assert.equal(ctrl.getStatus().inputDevice, 'kbm', 'defaults to Keyboard & Mouse Only');
  assert.equal(rafCount, 0, 'must not start RAF loop when no gamepad is connected');

  // Connect PlayStation controller while in default kbm mode -> MUST be 100% ignored!
  const fakePad = {
    index: 0,
    id: 'DualSense Wireless Controller',
    mapping: 'standard',
    connected: true,
    axes: [0, 0, 0, 0],
    buttons: Array.from({ length: 16 }, () => ({ pressed: false, value: 0 })),
  };
  pads = [fakePad];
  ctrl.onGamepadConnected({ gamepad: fakePad });
  assert.equal(rafCount, 0, 'default kbm mode must ignore connected controllers with 0 RAF loops');
  assert.equal(ctrl.getStatus().connected, false);
  assert.deepEqual(ctrl.listConnectedGamepads(), ['DualSense Wireless Controller']);

  // Enable Auto (Controller) mode -> standard gamepad activates cleanly
  ctrl.setSettings({ inputDevice: 'auto' });
  assert.equal(rafCount, 1);
  assert.equal(ctrl.getStatus().connected, true);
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

test('Issue #721: gamepad_ui filters flight sticks, unmapped devices, resting-axis drift, and locks to specific devices', () => {
  assert.equal(gamepadUI.isNonGamepadPeripheral('Thrustmaster T.16000M FCS HOTAS'), true);
  assert.equal(gamepadUI.isNonGamepadPeripheral('TWCS Throttle'), true);
  assert.equal(gamepadUI.isNonGamepadPeripheral('Logitech G29 Driving Force Racing Wheel'), true);
  assert.equal(gamepadUI.isNonGamepadPeripheral('VKB-Sim Gladiator NXT'), true);
  assert.equal(gamepadUI.isNonGamepadPeripheral('vJoy Device'), true);
  assert.equal(gamepadUI.isNonGamepadPeripheral('Xbox Wireless Controller'), false);
  assert.equal(gamepadUI.isNonGamepadPeripheral('DualSense Wireless Controller'), false);
  assert.equal(gamepadUI.isNonGamepadPeripheral('Nintendo Switch Pro Controller'), false);

  let rafCount = 0;
  let cancelCount = 0;
  let focused = [];
  const btn = {
    tagName: 'BUTTON',
    id: 'btnOne',
    hidden: false,
    disabled: false,
    classList: { contains: () => false },
    getAttribute: () => null,
    getBoundingClientRect: () => ({ left: 0, top: 0, width: 80, height: 32 }),
    closest: () => null,
    focus: () => focused.push('btnOne'),
  };
  const body = {
    classList: { toggle() {}, contains: () => false },
    dataset: {},
    querySelectorAll: () => [btn],
  };
  let pads = [];
  const doc = {
    body,
    activeElement: null,
    querySelectorAll: (sel) => (sel.includes('.modal-backdrop') ? [] : [btn]),
    dispatchEvent: () => {},
  };
  const win = {
    document: doc,
    navigator: { getGamepads: () => pads },
    requestAnimationFrame: () => (++rafCount),
    cancelAnimationFrame: () => { cancelCount += 1; },
    addEventListener: () => {},
    removeEventListener: () => {},
    dispatchEvent: () => {},
  };

  const hotas = {
    index: 0,
    id: 'Thrustmaster T.16000M FCS HOTAS',
    mapping: 'standard',
    connected: true,
    axes: [-1, 1, 0, 0],
    buttons: Array.from({ length: 16 }, () => ({ pressed: false, value: 0 })),
  };
  const unmapped = {
    index: 1,
    id: 'Generic Raw HID Stick',
    mapping: '',
    connected: true,
    axes: [1, 0, 0, 0],
    buttons: Array.from({ length: 16 }, () => ({ pressed: false, value: 0 })),
  };
  const xbox = {
    index: 2,
    id: 'Xbox Wireless Controller',
    mapping: 'standard',
    connected: true,
    axes: [0.95, 0, 0, 0], // Drifted / parked axis at connect time
    buttons: Array.from({ length: 16 }, () => ({ pressed: false, value: 0 })),
  };

  // 1. Auto mode ignores HOTAS and unmapped HID devices when they are the only devices plugged in.
  pads = [hotas, unmapped];
  const ctrl = gamepadUI.createController({ win, doc, navigator: win.navigator, inputDevice: 'auto' });
  ctrl.start();
  assert.equal(ctrl.getStatus().connected, false, 'Auto ignores flight sticks and unmapped HID devices');
  assert.equal(rafCount, 0);

  // 2. Auto mode accepts standard Xbox pad, and guards against static resting-axis drift until genuine movement/button.
  pads = [hotas, unmapped, xbox];
  ctrl.onGamepadConnected();
  assert.equal(ctrl.getStatus().connected, true);
  assert.equal(ctrl.getStatus().controllerName, 'Xbox Wireless Controller');
  assert.equal(rafCount, 1);
  ctrl.stepFrame(xbox, 0.016);
  ctrl.stepFrame(xbox, 0.016);
  assert.equal(focused.length, 0, 'static resting-axis deflection must not hijack focus');
  assert.equal(ctrl.getStatus().active, false);

  // Genuine button press wakes the controller cleanly.
  xbox.buttons[13] = { pressed: true, value: 1 };
  ctrl.stepFrame(xbox, 0.016);
  assert.equal(ctrl.getStatus().active, true);
  assert.equal(focused.length, 1);

  // 3. Specific device mode locks exclusively to the chosen device name.
  ctrl.setSettings({ inputDevice: 'device:Thrustmaster T.16000M FCS HOTAS' });
  assert.equal(ctrl.getStatus().connected, true);
  assert.equal(ctrl.getStatus().controllerName, 'Thrustmaster T.16000M FCS HOTAS');

  // Switching back to kbm immediately disconnects & cancels RAF.
  ctrl.setSettings({ inputDevice: 'kbm' });
  assert.equal(ctrl.getStatus().connected, false);
  assert.ok(cancelCount >= 1);
  ctrl.stop();
});

test('web/gamepad_bridge defaults to kbm (0 physical polling), filters flight sticks, and forwards inputDevice to WASM', () => {
  const calls = [];
  const mod = {
    _ants_menu_set: (id, val, save) => calls.push(['menu', id, val, save]),
    _ants_input_device_set: (spec, save) => calls.push(['dev', spec, save]),
  };
  const ok = webGamepadBridge.applySettingsToModule(mod, {
    inputDevice: 'device:DualSense Wireless Controller',
    gamepadDeadzone: 22,
    gamepadSensitivity: 64,
    gamepadGlyphs: 'nintendo',
  });
  assert.equal(ok, true);
  assert.deepEqual(calls, [
    ['dev', 'device:DualSense Wireless Controller', 0],
    ['menu', 40, 22, 0],
    ['menu', 41, 64, 0],
    ['menu', 42, 3, 0],
  ]);
  assert.equal(webGamepadBridge.detectGlyphStyle('Sony DualSense'), 'playstation');

  // Physical selection gate checks
  const hotas = { id: 'HOTAS Warthog Throttle', mapping: 'standard', connected: true };
  const unmapped = { id: 'Raw Stick', mapping: '', connected: true };
  const xbox = { id: 'Xbox Wireless Controller', mapping: 'standard', connected: true };
  assert.equal(webGamepadBridge.selectPhysicalGamepad([xbox], 'kbm'), null);
  assert.equal(webGamepadBridge.selectPhysicalGamepad([hotas, unmapped], 'auto'), null);
  assert.equal(webGamepadBridge.selectPhysicalGamepad([hotas, unmapped, xbox], 'auto'), xbox);
  assert.equal(webGamepadBridge.selectPhysicalGamepad([hotas, xbox], 'device:HOTAS Warthog Throttle'), hotas);

  // Live attach() starts 0 RAF loops in default kbm mode even with Xbox + HOTAS connected, and updates storage on set().
  let rafCount = 0;
  const store = new Map();
  const listeners = new Map();
  const fakeWin = {
    ANTS_REPLAY_MODE: true,
    navigator: { getGamepads: () => [hotas, xbox] },
    localStorage: { getItem: (k) => store.get(k) || '', setItem: (k, v) => store.set(k, v) },
    requestAnimationFrame: () => (++rafCount),
    cancelAnimationFrame: () => {},
    addEventListener: (t, fn) => listeners.set(t, fn),
    removeEventListener: () => {},
  };
  const fakeDoc = { body: { dataset: {} }, getElementById: () => null };
  const bridge = webGamepadBridge.attach(fakeWin, fakeDoc);
  assert.equal(bridge.getInputDevice(), 'kbm');
  assert.equal(rafCount, 0, 'web/gamepad_bridge must not start RAF loop in default kbm mode');
  listeners.get('gamepadconnected')();
  assert.equal(rafCount, 0, 'gamepadconnected in kbm mode must still not start RAF loop');
  assert.deepEqual(bridge.listGamepads(), ['HOTAS Warthog Throttle', 'Xbox Wireless Controller']);

  bridge.setInputDevice('auto', true);
  assert.equal(rafCount, 1);
  assert.match(store.get('ants.settings'), /input_device=auto/);
  bridge.setInputDevice('kbm', true);
  assert.match(store.get('ants.settings'), /input_device=kbm/);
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
  assert.match(html, /id="setInputDevice"/);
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
