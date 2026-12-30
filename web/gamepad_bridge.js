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

  function createVirtualPad(win, doc, replay, overlay, startLoop) {
    var stage = doc.getElementById('game-stage');
    if (replay || !stage) return null;

    var key = 'ants.virtualGamepad';
    var enabled = false;
    var axes = [0, 0, 0, 0];
    var held = 0, taps = 0;
    var owners = new Map();
    var menu = null;
    var chatOpen = false;
    var chatVisible = false;
    var pad = doc.createElement('div');
    pad.className = 'virtual-pad';
    pad.id = 'virtual-pad';
    pad.setAttribute('data-chat', 'off');
    stage.appendChild(pad);

    function button(parent, label, name) {
      var b = doc.createElement('button');
      b.type = 'button';
      b.textContent = label;
      b.setAttribute('aria-label', name);
      parent.appendChild(b);
      return b;
    }

    function release(id, cancel) {
      var control = owners.get(id);
      if (!control) return;
      owners.delete(id);
      control.element.classList.remove('pressed');
      if (control.axis != null) {
        axes[control.axis] = axes[control.axis + 1] = 0;
        control.element.style.setProperty('--x', '0px');
        control.element.style.setProperty('--y', '0px');
      } else {
        held &= ~control.bit;
        if (cancel) taps &= ~control.bit;
      }
    }

    function clear() {
      owners.forEach(function (_, id) { release(id, true); });
      taps = 0;
    }

    function bind(b, index, axis) {
      function move(e) {
        var owner = owners.get(e.pointerId);
        if (axis == null || !owner || owner.element !== b) return;
        var rect = b.getBoundingClientRect();
        var radius = rect.width / 2;
        var x = e.clientX - rect.left - radius, y = e.clientY - rect.top - radius;
        var scale = Math.max(radius, Math.hypot(x, y), 1);
        axes[axis] = x / scale;
        axes[axis + 1] = y / scale;
        b.style.setProperty('--x', x / scale * radius * 0.58 + 'px');
        b.style.setProperty('--y', y / scale * radius * 0.58 + 'px');
      }
      b.addEventListener('pointerdown', function (e) {
        e.preventDefault();
        if (!enabled || e.button !== 0 || b.classList.contains('pressed')) return;
        // Start belongs to the web menu. Never also send it to SDL.
        var root = syncMenu();
        if (index === 9 && !root && typeof win.antsGameMenuAsk === 'function') {
          win.antsGameMenuAsk();
          syncMenu();
          return;
        }
        b.setPointerCapture(e.pointerId);
        var bit = axis == null ? 1 << index : 0;
        owners.set(e.pointerId, { element: b, axis: axis, bit: bit });
        b.classList.add('pressed');
        if (bit && e.pointerType === 'touch' && win.navigator.vibrate) {
          try { win.navigator.vibrate(8); } catch (_) {}
        }
        held |= bit;
        taps |= bit; // Keep short presses until the next game or menu frame.
        move(e);
      });
      b.addEventListener('pointermove', move);
      ['pointerup', 'pointercancel', 'lostpointercapture', 'pointerleave'].forEach(function (type) {
        b.addEventListener(type, function (e) { release(e.pointerId, type !== 'pointerup'); });
      });
    }

    function group(cls, indices) {
      var box = doc.createElement('div');
      box.className = cls;
      pad.appendChild(box);
      indices.forEach(function (i) {
        var labels = ['A', 'B', 'X', 'Y', 'LB', 'RB', 'LT', 'RT', 'Select', 'Start', 'L3', 'R3', '▲', '▼', '◀', '▶'];
        var names = ['Select', 'Cancel', 'Stop', 'Special ability', 'Previous ant', 'Next ant',
          'Order', 'Box select', 'Ping wheel', 'Menu', 'Left stick click', 'Right stick click',
          'Up / zoom in', 'Down / zoom out', 'Left', 'Right'];
        bind(button(box, labels[i], labels[i] + ' · ' + names[i]), i);
      });
      return box;
    }

    group('pad-left pad-shoulders', [6, 4, 10]);
    group('pad-right pad-shoulders', [11, 5, 7]);
    group('pad-left pad-diamond', [12, 14, 15, 13]);
    group('pad-right pad-diamond', [3, 2, 1, 0]);
    var centerBox = doc.createElement('div');
    centerBox.className = 'pad-center';
    pad.appendChild(centerBox);
    var selectBtn = button(centerBox, 'Select', 'Select · Ping wheel');
    selectBtn.className = 'pad-select';
    bind(selectBtn, 8);
    var chatBtn = button(centerBox, 'Chat', 'Open Chat');
    chatBtn.className = 'pad-chat';
    chatBtn.hidden = true;
    chatBtn.addEventListener('click', function () {
      if (!enabled || chatBtn.hidden) return;
      clear();
      if (typeof win.antsOpenMobileChat === 'function') {
        win.antsOpenMobileChat();
      }
    });
    var startBtn = button(centerBox, 'Start', 'Start · Menu');
    startBtn.className = 'pad-start';
    bind(startBtn, 9);
    [0, 2].forEach(function (axis) {
      var stick = button(pad, '', axis ? 'Pan camera' : 'Move cursor');
      stick.className = 'pad-stick ' + (axis ? 'pad-right' : 'pad-left');
      bind(stick, null, axis);
    });
    // WebKit otherwise synthesizes a tap that blurs the selected menu item.
    // Let the dedicated Chat pill keep native touch->click focus so mobile keyboards open in 1 tap.
    pad.addEventListener('touchstart', function (e) {
      if (e.target === chatBtn || (e.target && typeof e.target.closest === 'function' && e.target.closest('.pad-chat'))) return;
      e.preventDefault();
    }, { passive: false });
    pad.addEventListener('contextmenu', function (e) { e.preventDefault(); });
    win.addEventListener('blur', clear);
    win.addEventListener('pagehide', clear);
    win.addEventListener('resize', clear);
    doc.addEventListener('visibilitychange', clear);

    function syncChatPill() {
      chatBtn.hidden = !(enabled && chatVisible && !menu && !chatOpen);
    }

    function syncMenu() {
      var next = overlay();
      if (menu !== next) {
        clear();
        menu = next;
        pad.setAttribute('data-menu', menu ? 'on' : 'off');
        syncChatPill();
      }
      return menu;
    }

    function setChatVisible(on) {
      chatVisible = !!on;
      syncChatPill();
    }

    function setChatOpen(on) {
      var next = !!on;
      if (chatOpen !== next) {
        chatOpen = next;
        if (chatOpen) clear();
        pad.setAttribute('data-chat', chatOpen ? 'on' : 'off');
      }
      syncChatPill();
    }

    function set(on, initial) {
      clear();
      enabled = !!on;
      if (!enabled && chatOpen) {
        chatOpen = false;
        pad.setAttribute('data-chat', 'off');
      }
      pad.hidden = !enabled;
      syncMenu();
      syncChatPill();
      if (enabled) startLoop();
      if (!initial && win.antsTouchKeys) win.antsTouchKeys.refresh();
      if (!initial && typeof win.antsSyncMobileChatUi === 'function') win.antsSyncMobileChatUi();
      if (initial) return;
      try { win.localStorage.setItem(key, enabled ? 'on' : 'off'); } catch (_) {}
    }

    var saved = false;
    try { saved = win.localStorage.getItem(key) === 'on'; } catch (_) {}
    set(saved, true);
    return {
      get: function () { return enabled; },
      set: set,
      setChatVisible: setChatVisible,
      setChatOpen: setChatOpen,
      sample: function (heap, offset) {
        if (!enabled || chatOpen || syncMenu() || doc.hidden) return -1;
        heap.set(axes, offset);
        var mask = held | taps;
        taps = 0;
        return mask;
      },
      menuPad: function () {
        if (!enabled || chatOpen || !syncMenu()) return null;
        var mask = held | taps;
        taps = 0;
        var buttons = [];
        for (var i = 0; i < 16; i++) buttons.push({ pressed: !!(mask & (1 << i)) });
        return { id: 'Virtual Xbox', axes: axes, buttons: buttons };
      }
    };
  }


  function attach(win, doc) {
    if (!win || !doc || !win.navigator) return null;
    var rafId = 0;
    var prev = {};

    var virtual = createVirtualPad(win, doc, win.ANTS_REPLAY_MODE, openOverlayRoot, startLoop);
    win.antsVirtualPad = virtual;

    function readPad() {
      if (virtual && virtual.get()) return virtual.menuPad() || { id: 'Virtual Xbox' };
      if (typeof win.navigator.getGamepads !== 'function') return null;
      var pads;
      try { pads = win.navigator.getGamepads(); } catch (_) { return null; }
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
      ['keydown', 'keyup'].forEach(function (type) {
        doc.dispatchEvent(new win.KeyboardEvent(type, { key: key, code: code || key, bubbles: true, cancelable: true }));
      });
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
        var focusables = Array.prototype.filter.call(
          root.querySelectorAll('button:not([disabled]), input:not([disabled]), a[href]'),
          function (el) { return !el.closest('[inert], [hidden]') && el.getClientRects().length; }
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
        if (cur.a && !prev.a && idx >= 0 && active && typeof active.click === 'function') {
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
    createVirtualPad: createVirtualPad,
    attach: attach,
  };
});
