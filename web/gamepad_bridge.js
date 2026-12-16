// Browser Gamepad API bridge for the /play web stage:
//  - Lets connected controllers navigate web overlays (AntsGameMenu settings panel, rematch/name modals, replay bar)
//    while the WASM SDL2 GameController subsystem drives in-match gameplay.
//  - Syncs controller settings (deadzone, sensitivity, glyph prompts) between localStorage and Module._ants_menu_set.
(function (root, factory) {
  'use strict';
  var api = factory();
  if (typeof module === 'object' && module.exports) module.exports = api;
  else root.AntsWebGamepadBridge = api;
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  var ROW_DEADZONE = 40;
  var ROW_SENSITIVITY = 41;
  var ROW_GLYPHS = 42;
  var GLYPH_INDEX = { auto: 0, xbox: 1, playstation: 2, nintendo: 3 };

  function detectGlyphStyle(name) {
    var lower = String(name || '').toLowerCase();
    if (lower.indexOf('xbox') >= 0 || lower.indexOf('xinput') >= 0 || lower.indexOf('microsoft') >= 0) {
      return 'xbox';
    }
    if (lower.indexOf('playstation') >= 0 || lower.indexOf('dualsense') >= 0 || lower.indexOf('dualshock') >= 0 ||
        lower.indexOf('sony') >= 0 || lower.indexOf('ps5') >= 0 || lower.indexOf('ps4') >= 0 ||
        lower.indexOf('wireless controller') >= 0) {
      return 'playstation';
    }
    if (lower.indexOf('nintendo') >= 0 || lower.indexOf('switch') >= 0 || lower.indexOf('joy-con') >= 0 ||
        lower.indexOf('joycon') >= 0 || lower.indexOf('pro controller') >= 0) {
      return 'nintendo';
    }
    return 'xbox';
  }

  function applySettingsToModule(mod, settings) {
    if (!mod || typeof mod._ants_menu_set !== 'function' || !settings) return false;
    try {
      if (typeof settings.gamepadDeadzone === 'number') {
        mod._ants_menu_set(ROW_DEADZONE, Math.max(5, Math.min(45, Math.round(settings.gamepadDeadzone))), 0);
      }
      if (typeof settings.gamepadSensitivity === 'number') {
        mod._ants_menu_set(ROW_SENSITIVITY, Math.max(10, Math.min(100, Math.round(settings.gamepadSensitivity))), 0);
      }
      if (typeof settings.gamepadGlyphs === 'string') {
        var idx = GLYPH_INDEX[settings.gamepadGlyphs.toLowerCase()];
        if (typeof idx === 'number') mod._ants_menu_set(ROW_GLYPHS, idx, 0);
      }
      return true;
    } catch (_e) {
      return false;
    }
  }

  function attach(win, doc) {
    if (!win || !doc || !win.navigator) return null;
    var rafId = 0;
    var prev = {};

    function readPad() {
      if (typeof win.navigator.getGamepads !== 'function') return null;
      var pads = win.navigator.getGamepads();
      if (!pads) return null;
      for (var i = 0; i < pads.length; i++) {
        if (pads[i] && pads[i].connected !== false) return pads[i];
      }
      return null;
    }

    function pressed(pad, idx) {
      var b = pad && pad.buttons && pad.buttons[idx];
      return !!(b && (b.pressed || (typeof b.value === 'number' && b.value >= 0.5)));
    }

    function openOverlayRoot() {
      var menu = doc.getElementById('game-menu');
      if (menu && !menu.hidden) return menu;
      var nameStep = doc.getElementById('name-step');
      if (nameStep && !nameStep.hidden) return nameStep;
      var rm = doc.getElementById('rm');
      if (rm && !rm.hidden) return rm;
      return null;
    }

    function dispatchKey(key, code) {
      if (typeof win.KeyboardEvent !== 'function') return;
      doc.dispatchEvent(new win.KeyboardEvent('keydown', { key: key, code: code || key, bubbles: true, cancelable: true }));
    }

    function tick() {
      rafId = 0;
      var pad = readPad();
      if (!pad) {
        prev = {};
        if (doc.body && doc.body.dataset) doc.body.dataset.gamepadConnected = '0';
        return;
      }
      if (doc.body && doc.body.dataset) {
        doc.body.dataset.gamepadConnected = '1';
        doc.body.dataset.gamepadGlyphs = detectGlyphStyle(pad.id);
      }
      var cur = {
        a: pressed(pad, 0),
        b: pressed(pad, 1),
        lb: pressed(pad, 4),
        rb: pressed(pad, 5),
        start: pressed(pad, 9),
        up: pressed(pad, 12) || (pad.axes && pad.axes[1] < -0.55),
        down: pressed(pad, 13) || (pad.axes && pad.axes[1] > 0.55),
        left: pressed(pad, 14) || (pad.axes && pad.axes[0] < -0.55),
        right: pressed(pad, 15) || (pad.axes && pad.axes[0] > 0.55),
      };
      var root = openOverlayRoot();
      if (root) {
        var focusables = Array.prototype.slice.call(
          root.querySelectorAll('button:not([disabled]), input:not([disabled]), a[href]')
        );
        var active = doc.activeElement;
        var idx = focusables.indexOf(active);
        if (cur.down && !prev.down && focusables.length) {
          focusables[(idx + 1 + focusables.length) % focusables.length].focus();
        } else if (cur.up && !prev.up && focusables.length) {
          focusables[(idx - 1 + focusables.length) % focusables.length].focus();
        } else if (cur.left && !prev.left) {
          if (active && active.tagName === 'INPUT' && active.type === 'range') {
            active.stepDown();
            active.dispatchEvent(new win.Event('input', { bubbles: true }));
            active.dispatchEvent(new win.Event('change', { bubbles: true }));
          } else if (focusables.length) {
            focusables[(idx - 1 + focusables.length) % focusables.length].focus();
          }
        } else if (cur.right && !prev.right) {
          if (active && active.tagName === 'INPUT' && active.type === 'range') {
            active.stepUp();
            active.dispatchEvent(new win.Event('input', { bubbles: true }));
            active.dispatchEvent(new win.Event('change', { bubbles: true }));
          } else if (focusables.length) {
            focusables[(idx + 1 + focusables.length) % focusables.length].focus();
          }
        }
        if (cur.lb && !prev.lb) {
          var tabsL = Array.prototype.slice.call(root.querySelectorAll('.gm-tab'));
          if (tabsL.length > 1) {
            var tiL = tabsL.findIndex(function (t) { return t.classList.contains('on'); });
            tabsL[(tiL - 1 + tabsL.length) % tabsL.length].click();
          }
        }
        if (cur.rb && !prev.rb) {
          var tabsR = Array.prototype.slice.call(root.querySelectorAll('.gm-tab'));
          if (tabsR.length > 1) {
            var tiR = tabsR.findIndex(function (t) { return t.classList.contains('on'); });
            tabsR[(tiR + 1 + tabsR.length) % tabsR.length].click();
          }
        }
        if (cur.a && !prev.a && active && typeof active.click === 'function') {
          active.click();
        }
        if ((cur.b && !prev.b) || (cur.start && !prev.start)) {
          dispatchKey('Escape', 'Escape');
        }
      } else if (cur.start && !prev.start) {
        if (typeof win.antsGameMenuAsk === 'function') {
          try { win.antsGameMenuAsk(); } catch (_e) {}
        }
      }
      prev = cur;
      if (typeof win.requestAnimationFrame === 'function') {
        rafId = win.requestAnimationFrame(tick);
      }
    }

    function startLoop() {
      if (!rafId && typeof win.requestAnimationFrame === 'function') {
        rafId = win.requestAnimationFrame(tick);
      }
    }

    win.addEventListener('gamepadconnected', startLoop);
    win.addEventListener('gamepaddisconnected', function () {
      if (!readPad() && rafId && typeof win.cancelAnimationFrame === 'function') {
        win.cancelAnimationFrame(rafId);
        rafId = 0;
      }
    });
    if (readPad()) startLoop();

    return { startLoop: startLoop };
  }

  if (typeof window !== 'undefined' && typeof document !== 'undefined') {
    if (document.readyState === 'loading') {
      document.addEventListener('DOMContentLoaded', function () { attach(window, document); }, { once: true });
    } else {
      attach(window, document);
    }
  }

  return {
    ROW_DEADZONE: ROW_DEADZONE,
    ROW_SENSITIVITY: ROW_SENSITIVITY,
    ROW_GLYPHS: ROW_GLYPHS,
    detectGlyphStyle: detectGlyphStyle,
    applySettingsToModule: applySettingsToModule,
    attach: attach,
  };
});
