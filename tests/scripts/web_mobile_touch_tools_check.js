// Runs web/player_viewport.js with fakes to verify Issue #759 mobile touch fixes:
//   1. Global touch tracking sets window.antsFinger on touchstart / pointerdown(touch), releases active pointer lock,
//      and blocks requestLock() on canvas mousedown, enterFullscreen(), fullscreenchange, and coarse/no-hover devices.
//   2. Real mouse pointerdown after cooldown clears window.antsFinger so desktop/hybrid pointer lock still works.
//   3. Side-docked Touch Tools rail (#touch-tools) creates Box Select & Paint outside the canvas, toggles ONCE on tap,
//      locks on 400ms hold, reveals Paint only when canPaint bit is set, mirrors on touch_left, and switches between
//      landscape side-rail (tt-side) and portrait bottom-bar (tt-up) while reporting antsTouchToolsHosted().
'use strict';
const fs = require('fs');
const vm = require('vm');

const vpPath = process.argv[2];
if (!vpPath) { console.log('usage: web_mobile_touch_tools_check.js web/player_viewport.js'); process.exit(2); }

let checks = 0, failed = 0;
function expect(label, got, want) {
    checks++;
    if (JSON.stringify(got) !== JSON.stringify(want)) {
        console.log('FAIL ' + label + ': ' + JSON.stringify(got) + ', wanted ' + JSON.stringify(want));
        failed++;
    }
}

function makeEl(tag, id) {
    const attrs = {}, listeners = [], classes = new Set(), props = {};
    const el = {
        tag, id: id || '', className: '', children: [], parent: null, hidden: false,
        innerHTML: '', textContent: '', type: '', clientWidth: 844, clientHeight: 336, offsetHeight: 52,
        style: { setProperty(k, v) { props[k] = v; }, get props() { return props; } },
        classList: {
            add(c) { classes.add(c); },
            remove(c) { classes.delete(c); },
            contains(c) { return classes.has(c); },
            toggle(c, on) { const v = on === undefined ? !classes.has(c) : !!on; if (v) classes.add(c); else classes.delete(c); return v; },
            list() { return Array.from(classes).sort(); },
        },
        setAttribute(k, v) { attrs[k] = String(v); },
        getAttribute(k) { return k in attrs ? attrs[k] : null; },
        addEventListener(type, fn, opts) { listeners.push({ type, fn, cap: typeof opts === 'object' ? !!opts.capture : !!opts }); },
        dispatchEvent(e) { listeners.forEach((l) => { if (l.type === e.type) l.fn(e); }); return true; },
        appendChild(c) { c.parent = el; el.children.push(c); return c; },
        contains(t) { for (let n = t; n; n = n.parent) if (n === el) return true; return false; },
        getBoundingClientRect() { return { left: 72, top: 54, width: 700, height: 336, right: 772, bottom: 390 }; },
        querySelector(sel) {
            if (sel === '.tt-tag') {
                if (!el._tag) el._tag = { textContent: '' };
                return el._tag;
            }
            return null;
        },
        blur() {},
        listeners,
    };
    return el;
}

function bootHarness(opts) {
    opts = opts || {};
    let nowMs = 10000;
    const timers = [];
    let nextTimer = 1;
    let lockCalls = 0, exitLockCalls = 0, lockEl = null;
    const stage = makeEl('div', 'game-stage');
    const box = makeEl('div', 'game-container');
    const canvas = makeEl('canvas', 'canvas');
    const chatKeys = makeEl('input', 'chat-keys');
    const mobileChatBtn = makeEl('button', 'btnMobileChat');
    mobileChatBtn.hidden = true;
    box.appendChild(canvas);
    box.appendChild(chatKeys);
    stage.appendChild(box);
    canvas.requestPointerLock = () => { lockCalls++; lockEl = canvas; };
    stage.requestFullscreen = () => Promise.resolve();

    const winListeners = [], docListeners = [];
    const media = { coarse: !!opts.coarse, hoverNone: !!opts.hoverNone };
    const toolState = { mask: opts.mask !== undefined ? opts.mask : 0, setCalls: [] };
    const touchUiCalls = [];
    const touchKeysState = { on: true, room: true };
    const FakeDate = function () { return new Date(nowMs); };
    FakeDate.now = () => nowMs;

    const doc = {
        body: makeEl('body', 'body'),
        documentElement: makeEl('html', 'html'),
        activeElement: null,
        hidden: false,
        get pointerLockElement() { return lockEl; },
        get fullscreenElement() { return opts.fullscreen ? stage : null; },
        exitPointerLock() { exitLockCalls++; lockEl = null; },
        createElement(tag) { return makeEl(tag); },
        getElementById(id) {
            if (id === 'game-stage') return stage;
            if (id === 'game-container') return box;
            if (id === 'canvas') return canvas;
            if (id === 'chat-keys') return chatKeys;
            if (id === 'btnMobileChat') return mobileChatBtn;
            if (id === 'game-menu') return opts.menuOpen ? makeEl('div', 'game-menu') : null;
            return null;
        },
        querySelector() { return null; },
        querySelectorAll() { return []; },
        addEventListener(type, fn, opts2) { docListeners.push({ type, fn, cap: typeof opts2 === 'object' ? !!opts2.capture : !!opts2 }); },
    };

    const win = {
        innerWidth: opts.width || 844,
        innerHeight: opts.height || 390,
        devicePixelRatio: opts.dpr || 3,
        location: { href: 'https://example.test/play', search: '', protocol: 'https:', host: 'example.test' },
        history: { replaceState() {} },
        localStorage: { getItem() { return null; }, setItem() {} },
        matchMedia(q) {
            if (q === '(hover: none) and (pointer: coarse)') return { matches: media.coarse };
            if (q === '(pointer: coarse)') return { matches: media.coarse };
            if (q === '(hover: none)') return { matches: media.hoverNone || media.coarse };
            return { matches: false };
        },
        getComputedStyle() { return { paddingLeft: '72px', paddingRight: '72px', paddingTop: '0px', paddingBottom: '0px' }; },
        addEventListener(type, fn, opts2) { winListeners.push({ type, fn, cap: typeof opts2 === 'object' ? !!opts2.capture : !!opts2 }); },
        dispatchEvent() { return true; },
        requestAnimationFrame: null,
        AntsTouchKeys: {
            forPage() {
                return {
                    refresh() {},
                    get() { return touchKeysState.on; },
                    room() { return touchKeysState.room; },
                };
            },
        },
    };
    win.window = win;

    const Module = {
        _ants_match_running() { return 1; },
        _ants_probe(n) { return n === 60 ? -1 : 0; },
        _ants_menu_get() { return 0; },
        _ants_chat_probe(what) { return what === 6 ? 1 : 0; },
        _ants_set_touch_ui(t, v) { touchUiCalls.push([t, v]); },
        _ants_touch_cancel() {},
        _ants_touch_tool_probe() { return toolState.mask; },
        _ants_touch_tool_set(tool, locked) {
            toolState.setCalls.push([tool, locked]);
            if (tool === 0) toolState.mask = (toolState.mask & 24);
            else if (tool === 2 && !(toolState.mask & 8)) toolState.mask = (toolState.mask & 24);
            else toolState.mask = (toolState.mask & 24) | (tool & 3) | (locked ? 4 : 0);
            return toolState.mask;
        },
    };

    const ctx = vm.createContext({
        window: win, document: doc, navigator: { userAgent: 'Mozilla/5.0 Android Chrome', maxTouchPoints: 5 },
        screen: { orientation: null }, Date: FakeDate, Math, Object, Array, String, Number, Boolean, RegExp, Error, Promise, URL,
        Event: function Event(t) { this.type = t; },
        MouseEvent: function MouseEvent(t, i) { Object.assign(this, { type: t }, i || {}); },
        WheelEvent: function WheelEvent(t, i) { Object.assign(this, { type: t }, i || {}); },
        setTimeout(fn, ms) { const h = nextTimer++; timers.push({ h, at: nowMs + (ms || 0), fn }); return h; },
        clearTimeout(h) { for (let i = timers.length - 1; i >= 0; i--) if (timers[i].h === h) timers.splice(i, 1); },
        setInterval() { return 1; }, clearInterval() {},
        ANTS_REPLAY_MODE: false, ANTS_ARGS: [], ANTS_ASPECT: '20:9', ANTS_ADDRESS_OWN: '',
        ANTS_PAGE: {
            fitBox(w, h) { return { bw: w, bh: h, cssW: w, cssH: h }; },
            snapOffset() { return 0; },
            lockSetting() { return true; },
            lockStart(w, h) { return { x: w / 2, y: h / 2 }; },
            moveLocked(p, dx, dy, w, h) { return { x: Math.max(0, Math.min(w - 1, p.x + dx)), y: Math.max(0, Math.min(h - 1, p.y + dy)) }; },
            clientFor(l, t, p) { return { clientX: l + p.x, clientY: t + p.y }; },
            edgePixel() { return { x: 0, y: 0 }; },
            marginPixel() { return null; },
            overControl() { return false; },
            overTouchKeys(t) { return !!(t && t.classList && t.classList.contains('tk')); },
            releasesMouseLock() { return false; },
            makeFrameLimiter() { return {}; },
            cancelsBrowserKey() { return false; },
            shapeNumber() { return 0; },
            parseAspect(v) { return v; },
        },
        stageElement: stage, boxElement: box, viewportElement: null, canvas, isReadyToPlay: true,
        webResolution: 'auto', webMaxDpr: 3, lastAutoBacking: { w: 0, h: 0, capped: false },
        computeTargetBackingSize(w, h) { return { w, h }; },
        computeWeb3DRenderResolutionTarget() { return { w: 0, h: 0 }; },
        notifyWebResWatchers() {}, focusGame() {},
        Module,
    });

    const src = fs.readFileSync(vpPath, 'utf8');
    vm.runInContext(src, ctx);

    function fireWin(type, ev) { winListeners.forEach((l) => { if (l.type === type) l.fn(Object.assign({ type }, ev || {})); }); }
    function fireDoc(type, ev) { docListeners.forEach((l) => { if (l.type === type) l.fn(Object.assign({ type }, ev || {})); }); }
    function fireCanvas(type, ev) { canvas.dispatchEvent(Object.assign({ type, isTrusted: true, button: 0, clientX: 200, clientY: 200, stopPropagation() {}, preventDefault() {} }, ev || {})); }
    function advance(ms) {
        nowMs += ms;
        for (let i = 0; i < timers.length; ) {
            if (timers[i].at <= nowMs) { const t = timers.splice(i, 1)[0]; t.fn(); }
            else i++;
        }
    }
    return {
        win, doc, stage, box, canvas, chatKeys, mobileChatBtn, ctx, media, toolState, touchUiCalls, touchKeysState,
        fireWin, fireDoc, fireCanvas, advance,
        getLockCalls: () => lockCalls,
        getExitLockCalls: () => exitLockCalls,
        getLockEl: () => lockEl,
        setLockEl: (v) => { lockEl = v; },
    };
}

try {
    // 1. Mobile coarse/no-hover blocks pointer lock immediately (mousedown, enterFullscreen, fullscreenchange)
    {
        const h = bootHarness({ coarse: true, hoverNone: true });
        h.fireCanvas('mousedown');
        expect('coarse/no-hover: canvas mousedown never requests pointer lock', h.getLockCalls(), 0);
        h.ctx.enterFullscreen();
        expect('coarse/no-hover: enterFullscreen never requests pointer lock', h.getLockCalls(), 0);
        h.fireDoc('fullscreenchange');
        expect('coarse/no-hover: fullscreenchange never requests pointer lock', h.getLockCalls(), 0);
    }

    // 2. Live touchstart / pointerdown(touch) sets window.antsFinger, releases active lock, blocks follow-up compatibility mousedown
    {
        const h = bootHarness({ coarse: false, hoverNone: false });
        h.fireCanvas('mousedown');
        expect('desktop mouse: canvas mousedown acquires pointer lock', [h.getLockCalls(), h.getLockEl() === h.canvas], [1, true]);
        h.fireWin('touchstart', { changedTouches: [{ identifier: 1 }] });
        expect('touchstart sets window.antsFinger and releases active pointer lock', [h.win.antsFinger, h.getExitLockCalls(), h.getLockEl()], [true, 1, null]);
        h.fireCanvas('mousedown');
        expect('compatibility mousedown after touchstart never re-locks pointer', h.getLockCalls(), 1);
        h.ctx.enterFullscreen();
        expect('enterFullscreen after touchstart never locks pointer', h.getLockCalls(), 1);
        // Real mouse after > 800ms cooldown restores pointer lock on hybrid devices
        h.advance(1200);
        h.fireWin('pointerdown', { pointerType: 'mouse' });
        expect('real mouse pointerdown after cooldown clears window.antsFinger', h.win.antsFinger, false);
        h.fireCanvas('mousedown');
        expect('real mouse after cooldown can acquire pointer lock again', h.getLockCalls(), 2);
        // pointerdown(touch) also releases lock and sets antsFinger
        h.fireWin('pointerdown', { pointerType: 'touch' });
        expect('pointerdown(touch) sets antsFinger and exits pointer lock', [h.win.antsFinger, h.getLockEl()], [true, null]);
    }

    // 3. Side-docked #touch-tools rail: landscape right rail, tap ONCE, 400ms hold LOCKED, Paint visibility, touch_left mirror, portrait bottom bar
    {
        const h = bootHarness({ coarse: true, hoverNone: true, width: 844, height: 390, mask: 0 });
        h.ctx.relayout(true);
        const rail = h.stage.children.find((c) => c.id === 'touch-tools');
        expect('#touch-tools rail mounted outside #game-container on #game-stage', !!rail && rail.parent === h.stage, true);
        expect('antsTouchToolsHosted() is true while hosted on touch', h.win.antsTouchToolsHosted(), true);
        expect('landscape stage classes include tt-on & tt-side (right rail)', [h.stage.classList.contains('tt-on'), h.stage.classList.contains('tt-side'), h.stage.classList.contains('tt-left')], [true, true, false]);
        expect('landscape sets --tt-rail to 72px', h.stage.style.props['--tt-rail'], '72px');
        const boxBtn = rail.children.find((c) => c.getAttribute('data-tool') === 'box');
        const paintBtn = rail.children.find((c) => c.getAttribute('data-tool') === 'paint');
        expect('Box Select visible and Paint hidden when canPaint bit is 0', [boxBtn.hidden, paintBtn.hidden], [false, true]);

        // Tap Box Select -> ONCE
        boxBtn.dispatchEvent({ type: 'click' });
        expect('tap Box Select calls _ants_touch_tool_set(1, 0) -> ONCE', [h.toolState.setCalls[0], boxBtn.getAttribute('data-state'), boxBtn.getAttribute('aria-pressed'), boxBtn._tag.textContent], [[1, 0], 'once', 'true', 'ONCE']);
        // Tap Box Select again -> OFF
        boxBtn.dispatchEvent({ type: 'click' });
        expect('second tap turns Box Select off', [h.toolState.setCalls[1], boxBtn.getAttribute('data-state'), boxBtn.getAttribute('aria-pressed')], [[0, 0], 'off', 'false']);
        // Long-press 400ms -> LOCKED (follow-up click ignored)
        boxBtn.dispatchEvent({ type: 'pointerdown' });
        h.advance(400);
        boxBtn.dispatchEvent({ type: 'pointerup' });
        boxBtn.dispatchEvent({ type: 'click' });
        expect('400ms hold locks Box Select and swallows lift click', [h.toolState.setCalls.slice(2), boxBtn.getAttribute('data-state'), boxBtn._tag.textContent], [[[1, 1]], 'locked', 'LOCK']);

        // Selecting Bombers sets bit 8 -> Paint appears; touch_left sets bit 16 -> tt-left mirrors side rails
        h.toolState.mask = 8 | 16;
        h.ctx.relayout(false);
        expect('canPaint bit reveals Paint button and touch_left bit sets tt-left', [paintBtn.hidden, h.stage.classList.contains('tt-left')], [false, true]);
        paintBtn.dispatchEvent({ type: 'click' });
        expect('tap Paint arms Paint ONCE', [paintBtn.getAttribute('data-state'), paintBtn._tag.textContent], ['once', 'ONCE']);

        // Portrait orientation switches cleanly to tt-up horizontal bottom bar
        h.win.innerWidth = 390; h.win.innerHeight = 844;
        h.ctx.relayout(true);
        expect('portrait switches to tt-up (no tt-side / tt-left) with --tt-row', [h.stage.classList.contains('tt-up'), h.stage.classList.contains('tt-side'), h.stage.classList.contains('tt-left'), h.stage.style.props['--tt-row']], [true, false, false, '52px']);

        // Focusing #chat-keys hides HTML #touch-tools rail cleanly while keeping antsTouchToolsHosted() === true
        // so C++ never pops in its fallback canvas Box Select pill over the minimap while typing.
        h.doc.activeElement = h.chatKeys;
        h.win.antsSyncMobileChatUi();
        expect('while #chat-keys is focused, #touch-tools hides (tk-gone) yet antsTouchToolsHosted() stays true', [rail.classList.contains('tk-gone'), h.win.antsTouchToolsHosted()], [true, true]);
        h.doc.activeElement = null;
        h.win.antsSyncMobileChatUi();
        expect('blurring #chat-keys restores #touch-tools visibility', [rail.classList.contains('tk-gone'), h.win.antsTouchToolsHosted()], [false, true]);

        // Turning off Touch buttons hides #touch-tools and hands fallback back to C++
        h.touchKeysState.on = false;
        h.ctx.relayout(true);
        expect('Touch buttons off hides #touch-tools and clears antsTouchToolsHosted()', [h.stage.classList.contains('tt-on'), h.win.antsTouchToolsHosted()], [false, false]);
    }

    // 4. Non-touch desktop where Chrome reports (hover: none) but (pointer: coarse) is false suppresses all touch UI (#775)
    {
        const h = bootHarness({ coarse: false, hoverNone: true, width: 1440, height: 900, dpr: 1, mask: 0 });
        h.win.antsSyncMobileChatUi();
        h.ctx.relayout(true);
        expect('desktop with bare (hover: none) keeps #btnMobileChat hidden and reports touch_ui=0 to C++', [h.mobileChatBtn.hidden, h.touchUiCalls.slice(-1)[0]], [true, [0, 0]]);
        expect('desktop with bare (hover: none) suppresses #touch-tools and antsTouchToolsHosted()', [h.stage.classList.contains('tt-on'), h.win.antsTouchToolsHosted()], [false, false]);
    }
} catch (e) {
    console.log('ERROR ' + (e && e.stack ? e.stack : e));
    failed++;
}

console.log('web mobile touch tools: ' + checks + ' checks, ' + failed + ' failures');
process.exit(failed ? 1 : 0);
