// The settings menu of the game page (docs/GAME_MENU.md; the game's side: src/ants_app/application_game_menu.cpp and its one table of rows, game_menu.hpp).
// Esc with nothing to cancel, Ctrl+O, the game's Options button or a Settings button open a panel over the running game: Sound, Video, Controls, Game, Resume and Leave game.
//   * The rows come from the game as one JSON text (Module._ants_menu_describe): this script draws what the table says. A row's value is read with Module._ants_menu_get and changed with Module._ants_menu_set;
//     Fullscreen, Picture shape and Fullscreen mouse are the page's own (the mouse is its object `lock`, and the shape is its function `pickShape`: one function for the selector, the address and the stored choice). The Picture shape is the page's
//     picker (`page.picker`, web/shape_picker.js: the game's own row only says how many shapes there are); a choice changes the running game's picture at once and the panel stays open. The Controls list is data of this file.
//   * The panel is a child of the stage (it goes fullscreen with it), fixed over the window. The pointer lock is let go while it is up and asked for again when it closes; the page behind it is inert; Tab stays
//     inside; Esc closes it (in the question of Leave game it means stay, and with the picture's list open it closes the list; a held key does nothing); the game is told (Module._ants_menu_open) and takes no input meanwhile; a click on the dimmed area does nothing;
//     a dialog that needs an answer closes it (ask 101). Leave game asks in the words of what it will do (ask 102). A recording has no Game section.
//   * Outside a match (the opening picture, the quick help, the setup and room screens, the results, a match under a dialog) the same panel opens in a small form with only the page's own rows (Fullscreen, Picture shape,
//     Fullscreen mouse), one line saying where the rest is, and Close. It calls nothing of the game's rows, and it keeps every key press and all typed text from the game (the game's own gate is for a match).
//   * It makes its own Settings buttons and fetches its own stylesheet; every text goes in with textContent. ES5, no module system: a page gets the global AntsGameMenu, node gets module.exports
//     (tests/scripts/web_game_menu_check.js runs it on a strict fake of the DOM).
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsGameMenu = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var POLL_MS = 250;
    var FOCUSABLE = 'button:not([disabled]), input:not([disabled])';
    var CSS_FILE = 'game_menu.css';
    var USED = /^(Tab|Enter| |Spacebar|Arrow(Left|Right|Up|Down)|Home|End)$/; // the keys of the panel's own controls (Esc is handled before)
    var MODIFIER = /^(Shift|Control|Alt|AltGraph|Meta|OS|CapsLock|NumLock|ScrollLock|Fn)$/; // a bare modifier press passes the small panel (the game's window system keeps count of what is held)
    var FULL_TITLE = 'Settings: sound, picture, controls and Leave game', SMALL_TITLE = 'Settings: picture shape and fullscreen mouse';
    var SMALL_NOTE = 'Sound, ant health, controls and the game\'s own settings are here during a match.', SMALL_NOTE_REPLAY = 'Sound, ant health and controls are here while the recording plays.', SMALL_NOTE_LIVE = 'Sound, ant health and controls are here while the match plays.', SMALL_CLOSE = 'Close';

    function forPage(page) {
        var doc = page.doc, win = page.win || (doc && doc.defaultView) || {}, stage = page.stage, canvas = page.canvas;
        var info = null; // the game's table, once read
        var scrim = null, panel = null, ask = null, state = null;
        var kept = {}, watching = false; // the keys whose press the panel kept from the game (by code): they are the panel's until their lift
        var dimmed = [], opener = null, opening = false, styleReady = false, styleFailed = 0, wasLocked = false, behind = [], removers = [], shown = { askKind: -1 };
        var buttons = [], externalButtons = [];

        // ---- the game's side: every call is guarded (a game that is not there answers -1) ----
        function mod() { try { return page.module ? page.module() : null; } catch (e) { return null; } }
        function call(name, a, b, c) {
            var m = mod();
            if (!m || typeof m[name] !== 'function') return -1;
            try { return m[name](a, b, c); } catch (e) { return -1; }
        }
        function get(what) { return call('_ants_menu_get', what); }
        function hasHk() { var m = mod(); return !!(info && info.hotkeys && info.hotkeys.length && m && typeof m._ants_hotkey_set === 'function'); }
        function getHk(id, fb) { var m = mod(); try { var p = m && m._ants_hotkey_get && m._ants_hotkey_get(id); return (p && m.UTF8ToString && m.UTF8ToString(p)) || fb || ''; } catch (e) { return fb || ''; } }
        function setHk(id, s) {
            var m = mod();
            if (!m || typeof m._ants_hotkey_set !== 'function') return 0;
            try {
                if (m.ccall) return m.ccall('ants_hotkey_set', 'number', ['number', 'string'], [id, s]);
                if (m._malloc && m._free && m.stringToUTF8) { var n = (m.lengthBytesUTF8 ? m.lengthBytesUTF8(s) : s.length * 4) + 1, p = m._malloc(n); try { m.stringToUTF8(s, p, n); return m._ants_hotkey_set(id, p); } finally { m._free(p); } }
                return m._ants_hotkey_set(id, s);
            } catch (e) { return 0; }
        }
        function evChord(e) {
            var k = (e.key || '').trim(), c = (e.code || '').trim(), kl = k.toLowerCase(), cl = c.toLowerCase();
            if (kl === 'escape' || cl === 'escape') return { r: 'cancel' };
            if (MODIFIER.test(k) || /^(Control|Shift|Alt|Meta|OS)/.test(c)) return { r: 'mod' };
            if (/^(enter|return|numpadenter|backspace|printscreen|capslock|numlock|scrolllock|pause)$/.test(kl)) return { r: 'no' };
            var b = /^Key[A-Z]$/.test(c) ? c.slice(3) : /^Digit[0-9]$/.test(c) ? c.slice(5) : /^F([1-9]|1[0-2])$/i.test(c) ? c.toUpperCase() : /^Arrow(Up|Down|Left|Right)$/.test(c) ? c.slice(5) : /^(Space|Tab|Backquote|Minus|Equal|BracketLeft|BracketRight|Backslash|Semicolon|Quote|Comma|Period|Slash|Insert|Delete|Home|End|PageUp|PageDown)$/.test(c) ? c : /^[a-z0-9]$/i.test(k) ? k.toUpperCase() : '';
            if (!b || (e.altKey && b === 'F4') || ((e.ctrlKey || e.metaKey) && e.altKey && !e.shiftKey && b === 'Delete')) return { r: 'no' };
            return { ok: true, c: (e.ctrlKey || e.metaKey ? 'Ctrl+' : '') + (e.altKey ? 'Alt+' : '') + (e.shiftKey ? 'Shift+' : '') + b };
        }
        function mouseChord(e) {
            var b = e.button === 1 ? 'Mouse3' : e.button === 3 ? 'Mouse4' : e.button === 4 ? 'Mouse5' : '';
            if (!b) return null;
            return (e.ctrlKey || e.metaKey ? 'Ctrl+' : '') + (e.altKey ? 'Alt+' : '') + (e.shiftKey ? 'Shift+' : '') + b;
        }
        function describe() {
            var m = mod();
            if (!m || typeof m._ants_menu_describe !== 'function' || typeof m.UTF8ToString !== 'function') return null;
            try { var text = m.UTF8ToString(m._ants_menu_describe()), d = text ? JSON.parse(text) : null; if (d) withTouchRow(d); return d; } catch (e) { return null; }
        }
        // The page's own row that the game's table does not hold: Touch buttons (the hotkey buttons of web/touch_keys.js), on a touch screen, in Interface
        function withTouchRow(d) {
            if (!page.touchKeys || !d.rows) return;
            var at = -1, i;
            for (i = 0; i < d.rows.length; i++) { if (d.rows[i].key === 'touchkeys') return; if (d.rows[i].sec === 'interface') at = i; }
            if (at >= 0) d.rows.splice(at + 1, 0, { id: -1, key: 'touchkeys', sec: 'interface', kind: 'choice', label: 'Touch buttons', hint: 'Buttons for the game keys during a match', words: ['Off', 'On'], page: 1 });
        }
        function ready() { return !!(page.ready ? page.ready() : true); }

        function el(tag, cls, text) { var n = doc.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; }
        function touchy() { return !!win.antsFinger || !!(win.matchMedia && win.matchMedia('(hover: none)').matches); }
        function listen(target, type, fn, capture) { target.addEventListener(type, fn, !!capture); removers.push(function () { target.removeEventListener(type, fn, !!capture); }); }

        // ---- what the game says now ----
        function where() { return get(100); } // -1: no match screen, 0: a match, 1: watched
        function answered() { return get(101) === 0; } // nothing needs an answer first
        function available() { return ready() && styleReady && where() >= 0 && answered(); } // (the full menu: a match with nothing waiting)

        // ---- the page's own rows: its functions, by name ----
        function shapeNow() { return stage.getAttribute('data-aspect'); } // (a shape's name: the dropdown's entries are made from the page's one table of shapes, web/shapes.js, and the page's function takes a name)
        function pickWebResFn() {
            if (typeof page.pickWebResolution === 'function') return page.pickWebResolution;
            if (win && typeof win.antsPickWebResolution === 'function') return win.antsPickWebResolution;
            return null;
        }
        function getWebResFn() {
            if (typeof page.getWebResolution === 'function') return page.getWebResolution;
            if (win && typeof win.antsGetWebResolution === 'function') return win.antsGetWebResolution;
            return null;
        }
        function webResTable(aspectName) {
            if (page.shapes && typeof page.shapes.webResolutionTable === 'function') return page.shapes.webResolutionTable(aspectName);
            var list = (win && Array.isArray(win.ANTS_WEB_RESOLUTIONS)) ? win.ANTS_WEB_RESOLUTIONS : null;
            if (!list || list.length < 2) return null;
            var rows = [], byName = {};
            for (var i = 0; i < list.length; i++) {
                var r = list[i];
                if (!r || r.id === 'auto' || r.name === 'auto') continue;
                var row = { name: r.name || r.id, label: r.label || r.name || r.id, text: r.label || r.name || r.id, place: rows.length };
                rows.push(row);
                byName[row.name] = row;
            }
            return { AUTO: 'auto', rows: rows, rowOf: function (n) { return byName[n] || null; } };
        }
        function webResStateFn() {
            if (typeof page.webResolutionState === 'function') return page.webResolutionState;
            if (win && typeof win.antsGetWebResolutionState === 'function') return win.antsGetWebResolutionState;
            return null;
        }
        function normalizeWebRes(raw) {
            if (page.shapes && typeof page.shapes.normalizeWebResolution === 'function') return page.shapes.normalizeWebResolution(raw);
            return raw || 'auto';
        }
        var PAGE_ROWS = {
            picture: {
                dropdown: 'shape',
                has: function () { return typeof page.pickShape === 'function'; },
                read: shapeNow,
                write: function (name) { page.pickShape(name); }
            },
            web_resolution: {
                dropdown: 'resolution',
                has: function () { return typeof getWebResFn() === 'function' && typeof pickWebResFn() === 'function' && !!webResTable(shapeNow()); },
                read: function () { var fn = getWebResFn(); return normalizeWebRes(fn ? fn() : ''); },
                write: function (val) { var fn = pickWebResFn(); if (fn) fn(val); }
            },
            video_view: {
                has: function () { return true; },
                read: function () { return Number(state.advancedVideo); },
                write: function (v) { state.advancedVideo = !!v; }
            },
            touchkeys: {
                has: function () { return !!page.touchKeys && page.touchKeys.available(); },
                read: function () { return page.touchKeys.get() ? 1 : 0; },
                write: function (i) { page.touchKeys.set(i === 1); }
            },
            lockmouse: {
                has: function () { return !!page.lock && page.lock.available() && !touchy(); },
                read: function () { return page.lock.get() ? 0 : 1; },
                write: function (i) { page.lock.set(i === 0); }
            }
        };

        // The small form (outside a match): there when the game runs, the style is here and the page can serve one of its own rows
        function small() { return ready() && styleReady && (PAGE_ROWS.picture.has() || PAGE_ROWS.web_resolution.has() || PAGE_ROWS.lockmouse.has()) && !!(info || (info = describe())); }

        // ---- the Settings buttons: the page's own look, made here ----
        function show(node, on) { node.hidden = !on; node.style.display = on ? '' : 'none'; } // (the page's .btn has a display of its own, which hidden alone does not beat)
        function wireTrigger(b) {
            b.setAttribute('aria-haspopup', 'dialog');
            b.addEventListener('keydown', function (e) { // (Enter and Space press the gear here: the game's window system would take the key, which is START on its setup screen, and cancel the browser's own press)
                if (e.key !== 'Enter' && e.key !== ' ') return;
                e.preventDefault();
                e.stopPropagation();
                if (!e.repeat && !b.disabled && open(b)) keep(e);
            });
            b.addEventListener('click', function (e) { open(e && e.detail === 0 ? b : null); }); // (a press with the keyboard has the focus given back to the button; a click or a tap gives it to the game)
        }
        function makeButton(cls, id) {
            var b = el('button', 'btn sm gm-btn ' + cls);
            b.appendChild(el('span', 'gm-txt', 'Settings'));      // (the word goes where the bar is narrow: the gear stays, and the name for a screen reader)
            b.type = 'button';
            b.setAttribute('aria-label', 'Settings');
            b.id = id;
            show(b, false);
            wireTrigger(b);
            buttons.push(b);
            return b;
        }
        function placeButtons() {
            var topGear = doc.getElementById('btnOpenSettings');
            var fullscreen = doc.getElementById('fullscreen-btn'), picwrap = doc.getElementById('picwrap');
            if (topGear) {
                externalButtons.push(topGear);
                wireTrigger(topGear);
                buttons.push(topGear);
            }
            if (page.replay) {
                if (picwrap && picwrap.parentNode) picwrap.parentNode.insertBefore(makeButton('gm-bar', 'settings-btn-bar'), picwrap);
                return;
            }
            if (topGear) return;
            if (fullscreen && fullscreen.parentNode) fullscreen.parentNode.insertBefore(makeButton('gm-top', 'settings-btn'), fullscreen);      // (in the bar, before Fullscreen)
        }

        function refresh() {
            var up = available(), less = !up && small();
            for (var i = 0; i < buttons.length; i++) {
                var b = buttons[i];
                if (externalButtons.indexOf(b) < 0) show(b, styleReady && ready());
                b.disabled = !(up || less);
                b.title = up ? FULL_TITLE : less ? SMALL_TITLE : 'Not now';
            }
            if (state && state.small && up) close({ relock: false }); // a match has the screen now: the full menu is for it (the next press opens that)
            else if (state && !state.small && (where() < 0 || !answered())) close({ relock: false }); // a dialog needs its answer, or the match is over
            else if (state) {
                keepPointerFree(); // (a lock that came while the panel is up: the page's own handler stops the event before the panel's listener, so the poll catches it too)
                if (ask && get(102) !== shown.askKind) showAsk(false); // (the question follows Leave game: it may be redrawn here, it never leaves by itself)
            }
            if (state && state.fsButton) state.fsButton.textContent = state.fsWords[page.isFullscreen && page.isFullscreen() ? 1 : 0];
        }

        // ---- the panel ----
        function slider(row, labelId) {
            var wrap = el('div', 'gm-ctl gm-slide'), input = el('input'), out = el('span', 'gm-val');
            input.type = 'range';
            input.min = String(row.min);
            input.max = String(row.max);
            input.step = '1';
            input.setAttribute('aria-labelledby', labelId);
            var now = Math.max(row.min, Math.min(row.max, get(row.id)));
            input.value = String(now);
            out.textContent = String(now);
            out.setAttribute('aria-hidden', 'true');
            function fill() { input.setAttribute('style', '--f:' + (input.value - row.min) * 100 / (row.max - row.min) + '%'); }
            var dirty = false;
            fill();
            input.addEventListener('input', function () {
                fill();
                out.textContent = String(input.value);
                dirty = true;
                if (row.live) call('_ants_menu_set', row.id, parseInt(input.value, 10), 0); // (heard while it is dragged, kept at the release)
            });
            input.addEventListener('change', function () { out.textContent = String(input.value); call('_ants_menu_set', row.id, parseInt(input.value, 10), 1); });
            input.addEventListener('change', function () {
                dirty = false;
                var val = parseInt(input.value, 10);
                if (!isNaN(val) && page.onSettingChanged) page.onSettingChanged(row.key, val);
            });
            if (state && state.sliders) {
                state.sliders.push(function () {
                    if (!dirty) return;
                    dirty = false;
                    var val = parseInt(input.value, 10);
                    if (isNaN(val)) return;
                    out.textContent = String(val);
                    call('_ants_menu_set', row.id, val, 1);
                    if (page.onSettingChanged) page.onSettingChanged(row.key, val);
                });
            }
            wrap.appendChild(input);
            wrap.appendChild(out);
            return wrap;
        }

        // Off / On (value 0 is the first word) or a choice of words: radio buttons, as the page's selector has them
        function choice(row, labelId, read, write, values) {
            var group = el('div', 'gm-ctl gm-seg'), items = [];
            if (row.sec === 'video') state.videoMarks.push(mark);
            group.setAttribute('role', 'radiogroup');
            group.setAttribute('aria-labelledby', labelId);
            function mark() {
                var now = read();
                if (row.key === 'graphics_quality' && items[3]) show(items[3], state.advancedVideo || now === 3);
                for (var i = 0; i < items.length; i++) {
                    var on = values[i] === now;
                    items[i].setAttribute('aria-checked', on ? 'true' : 'false');
                    items[i].classList.toggle('on', on);
                }
            }
            row.words.forEach(function (word, i) {
                var b = el('button', 'btn gm-opt', word);
                b.type = 'button';
                b.setAttribute('role', 'radio');
                b.addEventListener('click', function () {
                    write(values[i]);
                    if (row.key === 'graphics_quality' && i === 3) state.advancedVideo = true;
                    if (row.sec === 'video' && state) {
                        state.videoMarks.forEach(function (refresh) { refresh(); });
                        if (state.refreshRes) state.refreshRes(false);
                    } else mark();
                    if (row.key !== 'video_view' && page.onSettingChanged) page.onSettingChanged(row.key, values[i]);
                });
                items.push(b);
                group.appendChild(b);
            });
            mark();
            return group;
        }

        // The picture's shape: the page's picker (a button and a list of the page's table, inside the panel), the quiet line under it that names the shape that fills the screen
        function dropdown(row, labelId, own) {
            var wrap = el('div', 'gm-ctl gm-pick'), host = wrap.appendChild(el('span', 'pick')), line = '';
            function auto() { return !!(page.isAutomatic && page.isAutomatic()); }
            function picLabel(r) { return page.shapes && typeof page.shapes.labelFor === 'function' ? page.shapes.labelFor(r, false) : (r.label || r.text); }
            function picAutoLabel() {
                var now = ''; try { now = page.automatic ? page.automatic() : ''; } catch (e) { /* no shape */ }
                if (page.shapes && typeof page.shapes.autoLabel === 'function') return page.shapes.autoLabel(now, false);
                var named = page.shapes && page.shapes.rowOf ? page.shapes.rowOf(now) : null;
                var lbl = named ? named.label : now;
                return lbl ? ('Automatic (Match Screen \u00b7 ' + lbl + ')') : 'Automatic (Match Screen)';
            }
            var picker = page.picker({ doc: doc, win: win, host: host, id: 'gm-picture', labelledBy: labelId, className: 'gm-select', automatic: page.automatic, auto: auto(), labelFor: picLabel, autoLabel: page.automatic ? picAutoLabel : undefined, value: own.read(), onPick: function (name) { own.write(name); picker.set(own.read(), auto()); } });
            if (page.onShape) removers.push(page.onShape(function () { picker.set(own.read(), auto()); }));       // (the page says when the picture's shape or its source was settled: Automatic follows a turn of the phone while the panel is open, also when the shape stays the same)
            state.picker = picker;
            state.pickers.push(picker);
            try { line = page.shapes.fillsLine(win.screen.width, win.screen.height); } catch (e) { /* no screen to ask */ }
            if (line) { var fits = wrap.appendChild(el('div', 'gm-fits', line)); fits.id = labelId + '-fits'; picker.button.setAttribute('aria-describedby', fits.id); }
            return wrap;
        }

        // The web 3D internal render resolution dropdown: Auto (Native - W x H) plus aspect-matched height tiers (720p..4K)
        function resolutionDropdown(row, resLabelId, own) {
            if (!webResTable(shapeNow())) return null;
            var wrap = el('div', 'gm-ctl gm-pick'), resHost = wrap.appendChild(el('span', 'pick'));
            var resNote = wrap.appendChild(el('div', 'gm-fits', ''));
            resNote.id = resLabelId + '-fits';
            var defRes = (page.shapes && page.shapes.DEFAULT_WEB_RESOLUTION) || 'auto';
            var resPicker = null, mountedShape = '';

            function readState() {
                var fn = webResStateFn();
                if (!fn) return null;
                try { return fn(); } catch (e) { return null; }
            }
            function qualityCap(st) {
                var q = !state.small ? get(26) : -1;
                if (q === 0) return { name: 'Low', cap: '720p', uncapped: false };
                if (q === 1) return { name: 'Medium', cap: '1080p', uncapped: false };
                if (q === 2) return { name: 'High', cap: '1440p', uncapped: false };
                // Custom retains its base cap. Read the applied backing limits below.
                if (st && st.scaleSet !== false && typeof st.maxPixels === 'number') {
                    if (st.maxPixels <= 0) return { name: 'Ultra', cap: '', uncapped: true };
                    if (st.maxPixels <= 1280 * 720) return { name: 'Low', cap: '720p', uncapped: false };
                    if (st.maxPixels <= 1920 * 1080) return { name: 'Medium', cap: '1080p', uncapped: false };
                    return { name: 'High', cap: '1440p', uncapped: false };
                }
                return null;
            }
            function noteFor(cur, table) {
                var sh = shapeNow() || '';
                var shRow = page.shapes && page.shapes.rowOf ? page.shapes.rowOf(sh) : null;
                var shLbl = shRow ? shRow.label : sh;
                var st = readState();
                if (cur === 'auto') {
                    var q = qualityCap(st);
                    if (!q) return 'Auto follows screen resolution and Graphics quality';
                    if (q.uncapped) return 'Auto uses native pixels (' + q.name + ' \u2014 uncapped)';
                    if (st && st.autoCapped) return 'Auto capped by ' + q.name + ' quality (up to ' + q.cap + ')';
                    return 'Auto uses native pixels (' + q.name + ' cap: up to ' + q.cap + ')';
                }
                var tRow = table.rowOf(cur);
                var tLbl = tRow ? tRow.label : cur;
                return 'Fixed at ' + tLbl + ' for ' + shLbl + ' (overrides quality cap)';
            }
            function autoLabel() {
                if (typeof win.antsDescribeWebResolution === 'function') {
                    var described = ''; try { described = win.antsDescribeWebResolution('auto'); } catch (e) { /* fallback */ }
                    if (described) return described;
                }
                var st = readState();
                var backing = (st && st.autoW > 0 && st.autoH > 0) ? { w: st.autoW, h: st.autoH } : null;
                if (page.shapes && typeof page.shapes.webResolutionAutoLabel === 'function') {
                    return page.shapes.webResolutionAutoLabel(win, shapeNow(), backing);
                }
                var dpr = (win && win.devicePixelRatio) || 1;
                var sw = win && win.screen ? Math.round(win.screen.width * dpr) : 0;
                var sh = win && win.screen ? Math.round(win.screen.height * dpr) : 0;
                return (sw > 0 && sh > 0) ? ('Auto (Native \u2014 ' + sw + ' \u00d7 ' + sh + ')') : 'Auto (Native)';
            }
            function mount(rebuild) {
                var sh = shapeNow() || '';
                var table = webResTable(sh);
                if (!table) return;
                var cur = own.read() || defRes;
                if (cur !== 'auto' && !table.rowOf(cur)) cur = defRes;
                if (resPicker && !rebuild && sh === mountedShape) {
                    resPicker.set(cur, cur === 'auto');
                    resNote.textContent = noteFor(cur, table);
                    return;
                }
                if (resPicker) {
                    var idx = state.pickers.indexOf(resPicker);
                    if (idx !== -1) state.pickers.splice(idx, 1);
                    resPicker.destroy();
                    resPicker = null;
                }
                mountedShape = sh;
                var createPicker = (win && win.AntsShapePicker && typeof win.AntsShapePicker.create === 'function')
                    ? function (opts) { return win.AntsShapePicker.create(table, opts); }
                    : function (opts) { return page.picker(opts); };
                resPicker = createPicker({
                    doc: doc, win: win, host: resHost, id: 'gm-web-resolution', labelledBy: resLabelId, describedBy: resNote.id, className: 'gm-select',
                    rows: table.rows.slice(), autoLabel: autoLabel, auto: cur === 'auto', value: cur,
                    onPick: function (val) {
                        own.write(val);
                        var next = own.read() || defRes;
                        resPicker.set(next, next === 'auto');
                        resNote.textContent = noteFor(next, table);
                        if (page.onSettingChanged) page.onSettingChanged(row.key, next);
                    }
                });
                resNote.textContent = noteFor(cur, table);
                state.pickers.push(resPicker);
            }
            mount(true);
            state.refreshRes = mount;
            if (page.onShape) removers.push(page.onShape(function () { mount(true); }));
            var onRes = typeof page.onWebResolution === 'function' ? page.onWebResolution : (win && typeof win.antsOnWebResolution === 'function' ? win.antsOnWebResolution : null);
            if (onRes) removers.push(onRes(function () { mount(false); }));
            return wrap;
        }

        // Dynamic cycle selector (e.g. Input device: Keyboard & Mouse default, Auto Controller, or a specific connected controller)
        function cycleDropdown(row, devLabelId) {
            var wrap = el('div', 'gm-ctl gm-pick'), devHost = wrap.appendChild(el('span', 'pick'));
            var devApi = page.inputDevice || (win && win.antsInputDevice) || null;
            var picker = null;
            var domId = 'gm-' + String(row.key || 'cycle').replace(/_/g, '-');

            function readVal() {
                if (devApi && typeof devApi.get === 'function') return String(devApi.get() || 'kbm');
                return get(row.id) === 1 ? 'auto' : 'kbm';
            }
            function writeVal(val) {
                if (devApi && typeof devApi.set === 'function') {
                    devApi.set(val, true);
                    return;
                }
                call('_ants_menu_set', row.id, val === 'auto' ? 1 : 0, 1);
            }
            function buildRows(cur) {
                var rows = [
                    { name: 'kbm', text: 'Keyboard & Mouse (Default)', place: 0 },
                    { name: 'auto', text: 'Auto (Controller)', place: 1 }
                ];
                var seen = { kbm: true, auto: true };
                var devices = (devApi && typeof devApi.list === 'function') ? devApi.list() : [];
                for (var i = 0; i < devices.length; i++) {
                    var name = String(devices[i] || '').trim();
                    if (!name) continue;
                    var key = 'device:' + name;
                    if (seen[key]) continue;
                    seen[key] = true;
                    rows.push({ name: key, text: name, place: rows.length });
                }
                if (cur && cur.indexOf('device:') === 0 && !seen[cur]) {
                    rows.push({ name: cur, text: cur.slice(7) + ' (Disconnected)', place: rows.length });
                }
                return rows;
            }
            function mount() {
                var cur = readVal();
                var rows = buildRows(cur);
                if (picker) {
                    var idx = state.pickers.indexOf(picker);
                    if (idx !== -1) state.pickers.splice(idx, 1);
                    picker.destroy();
                    picker = null;
                }
                var table = { AUTO: 'auto', rows: rows };
                var createPicker = (win && win.AntsShapePicker && typeof win.AntsShapePicker.create === 'function')
                    ? function (opts) { return win.AntsShapePicker.create(table, opts); }
                    : (typeof page.picker === 'function' ? function (opts) { return page.picker(opts); } : null);
                if (!createPicker) {
                    devHost.textContent = '';
                    devHost.appendChild(choice(
                        { key: row.key, words: rows.map(function (r) { return r.text; }) },
                        devLabelId,
                        readVal,
                        function (val) { writeVal(val); if (page.onSettingChanged) page.onSettingChanged(row.key, val); },
                        rows.map(function (r) { return r.name; })
                    ));
                    return;
                }
                picker = createPicker({
                    doc: doc, win: win, host: devHost, id: domId, labelledBy: devLabelId, className: 'gm-select',
                    rows: rows, auto: false, value: cur,
                    onPick: function (val) {
                        writeVal(val);
                        mount();
                        if (page.onSettingChanged) page.onSettingChanged(row.key, val);
                    }
                });
                state.pickers.push(picker);
            }
            mount();
            if (devApi && typeof devApi.onChange === 'function') {
                removers.push(devApi.onChange(function () { if (state && state.tab === row.sec) mount(); }));
            }
            return wrap;
        }

        function action(row, labelId) {
            var b = el('button', 'btn gm-act', row.words[0]);
            b.type = 'button';
            b.setAttribute('aria-labelledby', labelId);
            if (row.key === 'fullscreen') {
                state.fsButton = b;
                state.fsWords = row.words;
                b.textContent = row.words[page.isFullscreen && page.isFullscreen() ? 1 : 0];
                b.addEventListener('click', function () { if (page.isFullscreen()) page.leave(); else page.enter(); });
            }
            return b;
        }

        function rowOf(row, n) {
            var line = el('div', 'gm-row gm-k-' + row.key + (row.kind === 'button' && !row.hint ? ' gm-btnrow' : '')), lab = el('div', 'gm-lab'), name = el('span', 'gm-name', row.label), id = 'gm-l-' + n, control;
            name.id = id;
            lab.appendChild(name);
            if (row.new) lab.appendChild(el('span', 'gm-new', 'NEW'));
            if (row.hint) lab.appendChild(el('div', 'gm-hint', row.hint));
            line.appendChild(lab);
            var own = row.page ? PAGE_ROWS[row.key] : null;
            if (row.page && (!own && row.kind !== 'button')) return null;
            if (own && !own.has()) return null;
            var mine = { read: function () { return get(row.id); }, write: function (v) { call('_ants_menu_set', row.id, v, 1); } };
            if (row.kind === 'slider') control = slider(row, id);
            else if (row.kind === 'switch') control = choice(row, id, mine.read, mine.write, [0, 1]);
            else if (row.kind === 'choice') control = own && own.dropdown === 'resolution' ? resolutionDropdown(row, id, own) : (own && own.dropdown ? dropdown(row, id, own) : choice(row, id, (own || mine).read, (own || mine).write, row.words.map(function (w, i) { return i; })));
            else if (row.kind === 'cycle') control = cycleDropdown(row, id);
            else if (row.kind === 'button') control = action(row, id);
            else { control = el('div', 'gm-ctl gm-info', row.key === 'version' ? (page.version || '') : ''); }
            if (!control) return null;
            line.appendChild(control);
            return line;
        }

        // The Controls list is the game's table (info.controls: docs/CONTROLS.md "Camera & Hotkeys"): [keys, what, play_only] for each group. The mouse and touch lines name their input in words; a key line is its keys
        // separated by "|" (a part that starts with "~" is the text between two keys); play_only leaves out what a recording ignores
        function controlsList(watching) {
            var box = el('div', 'gm-keys'), touch = touchy(), c = info.controls || {};
            function group(title, list, keys) {
                var grid = el('div', 'gm-kgrid'); // (two columns on a wide panel, the lines in pairs under one heading, as the picture has them)
                box.appendChild(el('h3', 'gm-gh', title));
                box.appendChild(grid);
                (list || []).forEach(function (item) {
                    if (watching && item[2]) return;
                    var line = el('div', 'gm-row gm-krow'), cell = el('div', 'gm-lab');
                    if (!keys) cell.appendChild(el('span', 'gm-input', item[0]));
                    else item[0].split('|').forEach(function (part) { cell.appendChild(part.charAt(0) === '~' ? el('span', 'gm-plus', part.slice(1)) : el('kbd', 'gm-kbd', part)); });
                    line.appendChild(cell);
                    line.appendChild(el('div', 'gm-ctl gm-what', item[1]));
                    grid.appendChild(line);
                });
            }
            if (touch) group('TOUCH', watching ? c.touchWatch : c.touch, false);
            else group('MOUSE', watching ? c.mouseWatch : c.mouse, false);
            if (c.gamepad && c.gamepad.length) group('GAMEPAD', watching ? (c.gamepadWatch || c.gamepad) : c.gamepad, false);
            if (hasHk()) {
                var hr = el('div', 'gm-hkh'), ra = el('button', 'btn gm-hk-reset-all', 'Reset Hotkeys');
                ra.type = 'button';
                ra.addEventListener('click', function () { state.cap = -1; state.hm = 'Hotkeys reset.'; call('_ants_menu_do', 7); info = describe() || info; if (page.onHotkeysChanged) page.onHotkeysChanged(); fillPane('controls'); });
                hr.appendChild(el('h3', 'gm-gh', 'KEYS')); hr.appendChild(ra); box.appendChild(hr);
                if (state.hm) box.appendChild(el('p', 'gm-hkm', state.hm));
                var hg = el('div', 'gm-kgrid'); box.appendChild(hg);
                info.hotkeys.forEach(function (hk) {
                    if (watching && hk.playOnly) return;
                    var ch = getHk(hk.id, hk.chord || hk.def), cap = state.cap === hk.id, ln = el('div', 'gm-row gm-krow'), ctl = el('div', 'gm-ctl gm-hkc');
                    var kb = el('button', 'btn gm-hk-btn' + (cap ? ' on' : ''), cap ? 'Press key / mouse...' : ch);
                    kb.type = 'button';
                    kb.addEventListener('click', function () { state.cap = cap ? -1 : hk.id; state.hm = cap ? 'Canceled.' : 'Press key or Mouse3/4/5 (Esc cancels).'; fillPane('controls'); });
                    var rs = el('button', 'btn gm-hk-reset', '\u21ba'); rs.type = 'button'; rs.disabled = !hk.def || ch === hk.def;
                    rs.addEventListener('click', function () { state.cap = -1; setHk(hk.id, hk.def); info = describe() || info; if (page.onHotkeysChanged) page.onHotkeysChanged(); state.hm = 'Reset to ' + hk.def; fillPane('controls'); });
                    ctl.appendChild(kb); ctl.appendChild(rs); ln.appendChild(el('div', 'gm-lab', hk.label)); ln.appendChild(ctl); hg.appendChild(ln);
                });
                box.appendChild(el('p', 'gm-fine', 'Click a key to rebind. ' + (c.note || '')));
            } else {
                group('KEYS', c.keys, true);
                box.appendChild(el('p', 'gm-fine', 'View only. ' + (c.note || '')));
            }
            return box;
        }

        function dropPicker() {
            if (!state) return;
            state.refreshRes = null;
            state.videoMarks = [];
            if (state.pickers && state.pickers.length) {
                for (var i = 0; i < state.pickers.length; i++) state.pickers[i].destroy();
                state.pickers = [];
            } else if (state.picker) {
                state.picker.destroy();
            }
            state.picker = null;
        }
        function flushSliders() {
            if (!state || !state.sliders) return;
            var pending = state.sliders;
            state.sliders = [];
            for (var i = 0; i < pending.length; i++) pending[i]();
        }
        function fillPane(id) {
            flushSliders();
            var pane = state.pane, watching = state.watching;
            dropPicker();
            pane.textContent = '';
            state.fsButton = null;
            state.tab = id;
            var n = 0;
            if (id === 'controls') {
                if (!watching && !page.replay && win.antsVirtualPad) {
                    var pad = win.antsVirtualPad;
                    var line = el('div', 'gm-row');
                    var label = el('span', 'gm-name', 'Control Type');
                    label.id = 'gm-control-type';
                    line.appendChild(label);
                    line.appendChild(choice({ key: 'control_type', words: ['Classic Touch', 'Virtual Gamepad'] },
                        label.id, pad.get, pad.set, [false, true]));
                    pane.appendChild(line);
                }
                pane.appendChild(controlsList(watching));
                var ctrlRows = info.rows.filter(function (row) { return row.sec === 'controls'; });
                if (ctrlRows.length) {
                    pane.appendChild(el('h3', 'gm-gh', 'MAP & CONTROLLER'));
                    ctrlRows.forEach(function (row) { var line = rowOf(row, ++n); if (line) pane.appendChild(line); });
                }
                return;
            }
            info.rows.forEach(function (row) {
                if (row.sec !== id) return;
                if (row.key === 'graphics_quality') {
                    if (state.advancedVideo === undefined) state.advancedVideo = get(row.id) === 3;
                    pane.appendChild(rowOf({ key: 'video_view', page: 1, sec: 'video', kind: 'choice', label: 'Graphics Controls',
                        words: ['Simple', 'Advanced'] }, ++n));
                }
                var line = rowOf(row, ++n);
                if (!line) return;
                if (['shadows', 'terrain_detail', 'lighting', 'particles', 'ant_sheen', 'resolution_scale'].indexOf(row.key) >= 0) {
                    var refresh = function () { show(line, state.advancedVideo); };
                    state.videoMarks.push(refresh);
                    refresh();
                }
                pane.appendChild(line);
            });
        }

        function selectTab(id, focus) {
            if (state && id !== 'controls') { state.cap = -1; state.hm = ''; }
            state.tabs.forEach(function (t) {
                var on = t.section === id;
                t.button.setAttribute('aria-selected', on ? 'true' : 'false');
                t.button.setAttribute('tabindex', on ? '0' : '-1');
                t.button.classList.toggle('on', on);
                if (on) { state.pane.setAttribute('aria-labelledby', t.button.id); if (focus) t.button.focus(); }
            });
            fillPane(id);
        }

        // the small form's rows: the table's rows that the page serves itself, in the table's order, under the heading of their section (never a row of the game: nothing here calls the game's rows)
        function fillSmall() {
            var n = 0, last = '';
            info.rows.forEach(function (row) {
                if (row.key === 'touchkeys') return; // (the hotkey buttons' row is for the full menu: it changes nothing outside a match)
                if (!row.page || !(PAGE_ROWS[row.key] || row.key === 'fullscreen')) return;
                var line = rowOf(row, ++n);
                if (!line) return;
                if (row.sec !== last) { last = row.sec; info.sections.forEach(function (s) { if (s.id === row.sec) state.pane.appendChild(el('h3', 'gm-gh', s.label)); }); }
                state.pane.appendChild(line);
            });
        }

        function onBackdrop(node, close) {         // a press that starts and ends on the backdrop itself closes the box as its Cancel does (a drag from inside the box, a text selection or a scroll does not)
            var down = false, hit = false;
            node.addEventListener('pointerdown', function (e) { down = e.target === node; hit = false; });
            node.addEventListener('pointerup', function (e) { hit = down && e.target === node; down = false; });
            node.addEventListener('pointercancel', function () { down = hit = false; });
            node.addEventListener('click', function (e) { var h = hit; hit = false; if (h && e.target === node) close(); });
        }

        function build(lite) {
            var w = info.words, watching = where() === 1;
            if (lite) watching = false;
            state = { videoMarks: [], small: !!lite, watching: watching, tabs: [], pickers: [], sliders: [], pane: null, fsButton: null, fsWords: ['', ''], tab: '', cap: -1, hm: '' };
            scrim = el('div', 'gm-scrim');
            scrim.id = 'game-menu';
            panel = el('div', 'gm-panel' + (lite ? ' gm-small' : ''));
            panel.setAttribute('role', 'dialog');
            panel.setAttribute('aria-modal', 'true');
            panel.setAttribute('aria-labelledby', 'gm-title');
            var head = el('div', 'gm-head'), title = el('h2', 'gm-title banner', w.title);
            title.id = 'gm-title';
            head.appendChild(title);
            if (watching) head.appendChild(el('span', 'gm-tag', page.live ? w.tagLive : w.tagReplay));
            var esc = el('span', 'gm-esc'), kbd = el('kbd', 'gm-kbd', 'Esc');
            esc.appendChild(kbd);
            esc.appendChild(doc.createTextNode(' ' + w.esc));
            head.appendChild(esc);
            var x = el('button', 'btn gm-x', '\u00d7');
            x.type = 'button';
            x.setAttribute('aria-label', w.close);
            x.addEventListener('click', function () { close(); });
            head.appendChild(x);
            panel.appendChild(head);
            var tabs = el('div', 'gm-tabs');
            tabs.setAttribute('role', 'tablist');
            tabs.setAttribute('aria-orientation', touchy() ? 'horizontal' : 'vertical');
            if (!lite) info.sections.forEach(function (s, i) {
                var b = el('button', 'btn gm-tab', s.label);
                b.type = 'button';
                b.id = 'gm-tab-' + s.id;
                b.setAttribute('role', 'tab');
                b.setAttribute('aria-controls', 'gm-pane');
                b.addEventListener('click', function () { selectTab(s.id, false); });
                state.tabs.push({ section: s.id, button: b });
                tabs.appendChild(b);
            });
            if (!lite) panel.appendChild(tabs);
            state.pane = el('div', 'gm-pane');
            state.pane.id = 'gm-pane';
            if (!lite) state.pane.setAttribute('role', 'tabpanel');
            panel.appendChild(state.pane);
            var note = el('div', 'gm-note'), clock = el('span', 'gm-clock');
            clock.setAttribute('aria-hidden', 'true');
            if (!lite) note.appendChild(clock);
            if (lite) { note.id = 'gm-note'; panel.setAttribute('aria-describedby', 'gm-note'); }
            note.appendChild(el('span', '', lite ? (page.replay ? (page.live ? SMALL_NOTE_LIVE : SMALL_NOTE_REPLAY) : SMALL_NOTE) : watching ? (page.live ? w.noteLive : w.noteReplay) : w.note));
            if (!lite && hasHk()) {
                var rb = el('button', 'btn gm-reset-all', 'Reset Defaults');
                rb.type = 'button'; rb.addEventListener('click', function () { showAsk(true, true); });
                note.appendChild(rb);
            }
            panel.appendChild(note);
            var btns = el('div', 'gm-btns');
            state.resume = el('button', 'btn gm-resume', lite ? SMALL_CLOSE : w.resume);
            state.resume.type = 'button';
            state.resume.addEventListener('click', function () { close(); });
            state.leave = el('button', 'btn gm-leave' + (watching ? ' gm-back' : ''), watching ? w.back : w.leave);
            state.leave.type = 'button';
            state.leave.addEventListener('click', function () { showAsk(true); });
            btns.appendChild(state.resume);
            if (!lite) btns.appendChild(state.leave);
            panel.appendChild(btns);
            scrim.appendChild(panel);
            onBackdrop(scrim, function () { if (ask) hideAsk(); else close(); });       // (as Esc)
            if (lite) fillSmall(); else selectTab(info.sections[0].id, false);
        }

        // ---- Leave game ----
        function leaveNow() { close({ relock: false }); call('_ants_menu_do', 1); }
        // the table says which kinds ask ("asks") and in what words; a kind that asks nothing leaves when Leave game is clicked, and a poll never leaves: a question that is up stays as it is (or is drawn again) when the kind changes
        function showAsk(clicked, isReset) {
            if (!clicked && shown.askKind === -2) return;
            var kind = isReset ? -2 : get(102), words = info.words, found = isReset ? { asks: 1, title: 'Reset all settings?', body: 'Resets sound, video, interface, game, and hotkeys to defaults. Your player name is kept.', go: 'Reset all' } : null;
            if (!isReset) words.ask.forEach(function (a) { if (a.kind === kind) found = a; });
            if (!found || !found.asks) { if (clicked) leaveNow(); return; }
            hideAsk(true);
            shown.askKind = kind;
            ask = el('div', 'gm-ask');
            ask.setAttribute('role', 'alertdialog');
            ask.setAttribute('aria-modal', 'true');
            ask.setAttribute('aria-labelledby', 'gm-ask-t');
            ask.setAttribute('aria-describedby', 'gm-ask-b');
            var t = el('h3', 'gm-ask-t', found.title), b = el('p', 'gm-ask-b', found.body), n = el('p', 'gm-ask-n'), clock = el('span', 'gm-clock');
            t.id = 'gm-ask-t';
            b.id = 'gm-ask-b';
            clock.setAttribute('aria-hidden', 'true');
            n.appendChild(clock);
            n.appendChild(el('span', '', words.deciding));
            var row = el('div', 'gm-ask-btns'), stay = el('button', 'btn gm-stay', isReset ? 'Cancel' : words.stay), go = el('button', 'btn gm-leave', found.go);
            stay.type = 'button';
            go.type = 'button';
            stay.addEventListener('click', function () { hideAsk(); });
            go.addEventListener('click', isReset ? function () { hideAsk(true); if (state) { state.advancedVideo = false; state.sliders = []; } call('_ants_menu_do', 6); if (page.resetPagePrefs) page.resetPagePrefs(); if (page.onHotkeysChanged) page.onHotkeysChanged(); info = describe() || info; if (state && state.tab) fillPane(state.tab); say('All settings reset to defaults.'); } : leaveNow);
            row.appendChild(stay);
            row.appendChild(go);
            [t, b, n, row].forEach(function (c) { ask.appendChild(c); });
            panel.appendChild(ask);
            for (var c = 0; c < panel.children.length; c++) if (panel.children[c] !== ask) { panel.children[c].setAttribute('inert', ''); dimmed.push(panel.children[c]); } // (the rest of the panel waits for the answer)
            panel.setAttribute('data-asking', '1');
            stay.focus();
        }
        function hideAsk(quiet) {
            if (!ask) return;
            panel.removeChild(ask);
            ask = null;
            for (var d = 0; d < dimmed.length; d++) dimmed[d].removeAttribute('inert');
            dimmed = [];
            shown.askKind = -1;
            panel.removeAttribute('data-asking');
            if (!quiet) state.leave.focus();
        }

        // ---- open and close ----
        // The rest of the page takes no keyboard or pointer while the panel is up: every sibling on the way from the panel up to the body is inert
        function inertBehind() {
            behind = [];
            for (var node = scrim; node && node.parentNode && node !== doc.body; node = node.parentNode) {
                var kids = node.parentNode.children;
                for (var i = 0; i < kids.length; i++) {
                    var k = kids[i];
                    if (k.id === 'virtual-pad' || k === node || /^(script|link|style)$/i.test(k.tagName || '') || (k.hasAttribute && k.hasAttribute('inert'))) continue;
                    k.setAttribute('inert', '');
                    behind.push(k);
                }
            }
        }

        function focusables() {
            var root = ask || panel, found = [], all = root.querySelectorAll(FOCUSABLE);
            for (var i = 0; i < all.length; i++) {
                var n = all[i];
                if (n.getAttribute && n.getAttribute('tabindex') === '-1') continue;
                if (n.offsetParent !== null || n === doc.activeElement) found.push(n);
            }
            return found;
        }

        // A key whose press the panel kept stays the panel's until its lift: its repeats (a held key goes on repeating after the panel has closed, and the game's window system takes a repeat it never saw the press of
        // for a new press), the text of its press and its lift stop at the document too, whether the panel is still up or not. The lift is the panel's as well: the game would cancel it, and a browser presses a focused
        // button at Space's lift. A fresh press of the key (no repeat) ends it; nothing else is held back from the game after the panel has closed, and a key that went down before the panel opened keeps its lift.
        function keep(e) { if (e.repeat) return; kept[e.code || e.key] = true; watchKeys(); } // (only a press that the panel saw: a key that went down before the panel opened and repeats under it is the game's, and so is its lift)
        function anyKept() { for (var k in kept) if (kept[k]) return true; return false; }
        function watchKeys() {
            if (watching) return;
            watching = true;
            doc.addEventListener('keydown', onKey, true);
            doc.addEventListener('keypress', onPress, true);
            doc.addEventListener('keyup', onLift, true);
        }
        function unwatchKeys() {
            if (!watching) return;
            watching = false;
            doc.removeEventListener('keydown', onKey, true);
            doc.removeEventListener('keypress', onPress, true);
            doc.removeEventListener('keyup', onLift, true);
        }
        function onLift(e) {
            var id = e.code || e.key;
            if (!kept[id]) return;
            delete kept[id];
            e.stopPropagation();
            if (!state && !anyKept()) unwatchKeys();
        }

        function onKey(e) {
            var key = e.key, id = e.code || key;
            if (kept[id] && !e.repeat) { delete kept[id]; if (!state && !anyKept()) { unwatchKeys(); return; } } // (a fresh press: the lift of the one before was lost)
            else if (kept[id]) { // (a repeat of a key that the panel kept)
                e.stopPropagation();
                if (key === 'Enter' || key === ' ') e.preventDefault(); // (the browser would press the focused button again, and make a keypress)
                if (!state) return;
            }
            if (!state) return;
            if (state.cap >= 0 && !ask) {
                keep(e); e.preventDefault(); e.stopPropagation();
                if (e.repeat) return;
                var p = evChord(e);
                if (p.r === 'mod') return;
                if (p.r === 'cancel') { state.cap = -1; state.hm = 'Canceled.'; fillPane('controls'); return; }
                if (!p.ok) { state.hm = 'Reserved key (Esc cancels).'; fillPane('controls'); return; }
                var rc = setHk(state.cap, p.c);
                state.cap = -1;
                if (rc) { info = describe() || info; if (page.onHotkeysChanged) page.onHotkeysChanged(); state.hm = rc === 2 ? 'Bound ' + p.c + ' (swapped).' : 'Bound ' + p.c + '.'; }
                else state.hm = 'Could not bind.';
                fillPane('controls');
                return;
            }
            if (key === 'Escape') {
                keep(e);
                e.preventDefault();
                e.stopPropagation();
                if (e.repeat) return; // (a held Esc is not a second press)
                if (ask) hideAsk(); else close();
                return;
            }
            if (USED.test(key)) { keep(e); e.stopPropagation(); } // (only the keys that the panel uses are its own; the others reach the page, which keeps the browser's reactions to Ctrl+S, F1 and the like off, and the game, which takes none while the panel is up; the lifts are left alone, or the game's window system reads the next press as a repeat)
            else if (state.small && !MODIFIER.test(key)) { // (the small form: the game takes keys on its setup and opening screens, so nothing but a bare modifier goes on: the page's own cancelling of the browser's keys is done here, as it cannot see the key)
                if (page.cancelsKey && page.cancelsKey(e)) e.preventDefault();
                keep(e);
                e.stopPropagation();
            }
            if (key === 'Tab') {
                var items = focusables();
                if (!items.length) return;
                var first = items[0], last = items[items.length - 1], root = ask || panel;
                if (e.shiftKey && (doc.activeElement === first || !root.contains(doc.activeElement))) { e.preventDefault(); last.focus(); }
                else if (!e.shiftKey && (doc.activeElement === last || !root.contains(doc.activeElement))) { e.preventDefault(); first.focus(); }
                return;
            }
            var at = -1;
            state.tabs.forEach(function (t, i) { if (t.button === doc.activeElement) at = i; });
            if (at >= 0 && !ask && /^(ArrowLeft|ArrowRight|ArrowUp|ArrowDown|Home|End)$/.test(key)) {
                var step = key === 'ArrowLeft' || key === 'ArrowUp' ? -1 : key === 'ArrowRight' || key === 'ArrowDown' ? 1 : 0, n = state.tabs.length;
                var to = key === 'Home' ? 0 : key === 'End' ? n - 1 : (at + step + n) % n;
                e.preventDefault();
                selectTab(state.tabs[to].section, true);
            }
        }

        // Typed text: the game makes it from the key's `keypress`, and cancels that event, which stops a native press of Enter on a button. The panel's own keys never reach it, in either form; the small form keeps all of them
        function onPress(e) { if (kept[e.code || e.key] || (state && (state.small || USED.test(e.key)))) e.stopPropagation(); }

        // Fullscreen begins while the panel is up (its own row): the page asks for the lock then; the panel needs the free pointer
        function keepPointerFree() { if (page.isLocked && page.isLocked()) page.releaseLock(); }

        function open(from, fullOnly) {
            if (state || opening) return false;
            var lite = !available();
            if (lite && (fullOnly || !small())) return false; // (the game's Esc asks for the full menu only: the small form is for the button)
            info = info || describe();
            if (!info || !info.rows || !info.sections || !info.sections.length) return false;
            opening = true;
            opener = from || null;
            try {
                wasLocked = !!(page.isLocked && page.isLocked());
                build(lite);
                var fsEl = (doc && (doc.fullscreenElement || doc.webkitFullscreenElement)) || null;
                if (fsEl && String(fsEl.tagName || '').toUpperCase() !== 'CANVAS' && typeof fsEl.appendChild === 'function') fsEl.appendChild(scrim);
                else stage.appendChild(scrim);
                // Update touch controls before the first paint, even when opened via the gear.
                if (win.antsVirtualPad) win.antsVirtualPad.syncMenu();
                inertBehind();
                call('_ants_menu_open', 1);
                if (page.releaseLock) page.releaseLock();
                watchKeys();
                listen(doc, 'mousedown', function (e) {
                    if (!state || state.cap < 0 || ask) return;
                    var mc = mouseChord(e);
                    if (!mc) return;
                    e.preventDefault(); e.stopPropagation();
                    var rc = setHk(state.cap, mc);
                    state.cap = -1;
                    if (rc) { info = describe() || info; if (page.onHotkeysChanged) page.onHotkeysChanged(); state.hm = rc === 2 ? 'Bound ' + mc + ' (swapped).' : 'Bound ' + mc + '.'; }
                    else state.hm = 'Could not bind.';
                    fillPane('controls');
                }, true);
                listen(doc, 'auxclick', function (e) {
                    if (!state || state.cap < 0 || ask) return;
                    if (mouseChord(e)) { e.preventDefault(); e.stopPropagation(); }
                }, true);
                ['pointerlockchange', 'webkitpointerlockchange', 'mozpointerlockchange'].forEach(function (name) { if (win.addEventListener) listen(win, name, keepPointerFree, true); }); // (the window in the capture phase, as the page's own handler: it stops the event before the document's)
                ['fullscreenchange', 'webkitfullscreenchange', 'mozfullscreenchange'].forEach(function (name) { listen(doc, name, function () { refresh(); }, false); });
                state.resume.focus();
            } finally { opening = false; }
            return true;
        }

        function close(opts) {
            if (!state) return;
            flushSliders();
            var usingPad = win.antsVirtualPad && win.antsVirtualPad.get();
            var again = !usingPad && !(opts && opts.relock === false);
            hideAsk(true);
            dropPicker();
            for (var i = 0; i < removers.length; i++) removers[i]();
            removers = [];
            if (scrim.parentNode) scrim.parentNode.removeChild(scrim);
            if (win.antsVirtualPad) win.antsVirtualPad.syncMenu();
            for (var j = 0; j < behind.length; j++) behind[j].removeAttribute('inert');
            behind = [];
            scrim = panel = state = null;
            if (!anyKept()) unwatchKeys(); // (a key still held goes on being the panel's until its lift)
            call('_ants_menu_open', 0);
            if (again && page.requestLock && (wasLocked || (page.isFullscreen && page.isFullscreen()))) page.requestLock(); // (Resume is a click: the gesture that the browser wants)
            try {
                var back = !usingPad && opener && !opener.disabled && !opener.hidden ? opener : canvas;
                opener = null;
                if (back && back.focus) back.focus();
            } catch (e) { /* no focus to give */ }
        }

        function say(text) { var t = page.toast; if (!t) return; t.textContent = text; t.hidden = false; setTimeout(function () { t.hidden = true; }, 5000); }

        // ---- the style: fetched with the script, retried once; the buttons stay hidden until it is there ----
        function loadStyle() {
            if (!doc.head || !doc.createElement) { styleReady = true; return; }
            var link = doc.createElement('link');
            link.rel = 'stylesheet';
            link.href = CSS_FILE + (page.query || '');
            link.onload = function () { styleReady = true; refresh(); };
            link.onerror = function () {
                if (link.parentNode) link.parentNode.removeChild(link);
                if (++styleFailed < 2) setTimeout(loadStyle, 2000);
                else say('The settings menu could not load its style. Open the Menu and press Reload page to try again.');
            };
            doc.head.appendChild(link);
        }

        placeButtons();
        win.antsGameMenuAsk = function () { open(null, true); }; // (the game's Esc with nothing to cancel: src/ants_app/application_game_menu.cpp)
        (page.every || function (fn, ms) { return setInterval(fn, ms); })(refresh, POLL_MS);
        loadStyle();
        return { open: open, close: close, isOpen: function () { return !!state; }, refresh: refresh, buttons: buttons, onKey: onKey };
    }

    return { forPage: forPage, POLL_MS: POLL_MS };
});
