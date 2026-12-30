'use strict';
const { test } = require('node:test');
const assert = require('node:assert/strict');
const { attach } = require('../../web/gamepad_bridge');

class Element extends EventTarget {
    children = [];
    style = { setProperty() {} };
    classList = new Set();
    constructor() {
        super();
        this.classList.contains = this.classList.has;
        this.classList.remove = this.classList.delete;
    }
    appendChild(child) { this.children.push(child); }
    setAttribute(name, value) { this[name] = value; }
    setPointerCapture() {}
    blur() {}
    getBoundingClientRect() { return { left: 0, top: 0, width: 100 }; }
    pointer(type, pointerId, clientX = 50, clientY = 50) {
        this.dispatchEvent(Object.assign(new Event(type), { pointerId, clientX, clientY, button: 0 }));
    }
}

function page(storage = new Map(), replay = false, touch = true) {
    const stage = new Element();
    const win = Object.assign(new EventTarget(), {
        ANTS_REPLAY_MODE: replay,
        navigator: { maxTouchPoints: touch ? 5 : 0 },
        localStorage: { getItem: k => storage.get(k), setItem: (k, v) => storage.set(k, v) }
    });
    const doc = Object.assign(new EventTarget(), {
        createElement: () => new Element(),
        getElementById: id => id === 'game-stage' ? stage : id === 'game-menu' ? doc.menu : null
    });
    attach(win, doc);
    const [overlay] = stage.children;
    const pad = win.antsVirtualPad;
    const buttons = overlay && overlay.children.flatMap(group => group.children.length ? group.children : [group]);
    const axes = new Float32Array(4);
    return { win, doc, stage, overlay, pad, axes, buttons, sample: () => pad.sample(axes, 0) };
}

test('hidden initially, only Settings enables the pad, replay never mounts', () => {
    const saved = new Map();
    const p = page(saved);
    assert.equal(p.stage.children.length, 1);
    assert.equal(p.overlay.hidden, true);
    assert.equal(p.sample(), -1);
    p.pad.set(true);
    assert.equal(p.overlay.hidden, false);
    assert.equal(page(saved).pad.get(), true);
    const watch = page(saved, true);
    assert.equal(watch.pad, null);
    assert.equal(watch.overlay, undefined);
    page(saved).pad.set(false);
    assert.equal(page(saved).pad.get(), false);
    assert.equal(page(saved, false, false).stage.children.length, 1);
});

test('Start switches to Settings immediately and closing restores gameplay', () => {
    const p = page();
    p.pad.set(true);
    p.win.antsGameMenuAsk = () => { p.doc.menu = { id: 'game-menu' }; };
    const start = p.buttons.find(b => b.textContent === 'Start');
    start.pointer('pointerdown', 1);
    assert.equal(p.overlay['data-settings'], 'on');
    assert.equal(p.pad.menuPad().buttons[9].pressed, false);
    p.doc.menu = null;
    p.pad.syncMenu();
    assert.equal(p.overlay['data-settings'], 'off');
    assert.equal(p.sample(), 0);
});

test('standard button indices and taps shorter than a game frame', () => {
    const p = page();
    p.pad.set(true);
    ['A','B','X','Y','LB','RB','LT','RT','Select','Start','L3','R3','▲','▼','◀','▶'].forEach((label, i) => {
        const b = p.buttons.find(el => el.textContent === label);
        b.pointer('pointerdown', 4);
        b.pointer('pointerup', 4);
        assert.equal(p.sample(), 1 << i);
        assert.equal(p.sample(), 0);
    });
});

test('independent sticks, held triggers, cancellation and menu isolation', () => {
    const p = page();
    p.pad.set(true);
    const [left, right] = p.buttons.slice(-2);
    const [lt, rt] = ['LT','RT'].map(label => p.buttons.find(el => el.textContent === label));
    left.pointer('pointerdown', 1, 150, 50);
    right.pointer('pointerdown', 2, 50, 25);
    lt.pointer('pointerdown', 3);
    rt.pointer('pointerdown', 4);
    assert.equal(p.sample(), 192);
    assert.deepEqual([...p.axes], [1, 0, 0, -0.5]);
    left.pointer('pointermove', 1, 100, 100);
    lt.pointer('pointercancel', 3);
    right.pointer('lostpointercapture', 2);
    assert.equal(p.sample(), 128);
    assert(Math.abs(p.axes[0] - Math.SQRT1_2) < 1e-6);
    assert.equal(p.axes[3], 0);
    rt.pointer('pointerleave', 4);
    assert.equal(p.sample(), 0);
    p.doc.menu = {};
    assert.equal(p.sample(), -1);
    lt.pointer('pointerdown', 5);
    assert(p.pad.menuPad().buttons[6].pressed);
    p.doc.menu = null;
    assert.equal(p.sample(), 0);
    assert.deepEqual([...p.axes], [0, 0, 0, 0]);
    lt.pointer('pointerdown', 6);
    p.win.dispatchEvent(new Event('blur'));
    assert.equal(p.sample(), 0);
    rt.pointer('pointerdown', 7);
    p.pad.set(false);
    p.pad.set(true);
    assert.equal(p.sample(), 0);
});

test('fullscreen center Chat pill placement, 1-tap trigger, touchstart pass-through, and keyboard-open hide', () => {
    let openCalls = 0;
    let syncCalls = 0;
    const p = page();
    p.win.antsOpenMobileChat = () => { openCalls++; return true; };
    p.win.antsSyncMobileChatUi = () => { syncCalls++; };

    const center = p.overlay.children.find(el => el.className === 'pad-center');
    assert.ok(center, 'pad-center exists');
    assert.deepEqual(center.children.map(el => el.textContent), ['Select', 'Chat', 'Start']);
    assert.deepEqual(center.children.map(el => el.className), ['pad-select', 'pad-chat', 'pad-start']);

    const chatBtn = center.children[1];
    assert.equal(chatBtn.hidden, true);
    assert.equal(p.overlay['data-chat'], 'off');

    p.pad.set(true);
    assert.equal(syncCalls, 1);
    assert.equal(chatBtn.hidden, true);

    p.pad.setChatVisible(true);
    assert.equal(chatBtn.hidden, false);

    // Touchstart on .pad-chat does NOT call preventDefault (required for iOS/Android 1-tap focus),
    // while touchstart on regular pad buttons DOES call preventDefault.
    const chatTouch = new Event('touchstart', { cancelable: true });
    Object.defineProperty(chatTouch, 'target', { value: chatBtn });
    p.overlay.dispatchEvent(chatTouch);
    assert.equal(chatTouch.defaultPrevented, false);

    const selectTouch = new Event('touchstart', { cancelable: true });
    Object.defineProperty(selectTouch, 'target', { value: center.children[0] });
    p.overlay.dispatchEvent(selectTouch);
    assert.equal(selectTouch.defaultPrevented, true);

    // Clicking .pad-chat clears active holds and invokes antsOpenMobileChat()
    const lt = p.buttons.find(el => el.textContent === 'LT');
    lt.pointer('pointerdown', 9);
    chatBtn.dispatchEvent(new Event('click'));
    assert.equal(openCalls, 1);
    assert.equal(p.sample(), 0);

    // While keyboard/chat is open, virtual pad sets data-chat="on", hides .pad-chat, and blocks sample()
    p.pad.setChatOpen(true);
    assert.equal(p.overlay['data-chat'], 'on');
    assert.equal(chatBtn.hidden, true);
    assert.equal(p.sample(), -1);
    p.pad.setChatOpen(false);
    assert.equal(p.overlay['data-chat'], 'off');
    assert.equal(chatBtn.hidden, false);
    assert.equal(p.sample(), 0);

    // Menu mode hides .pad-chat and restores it when menu closes
    p.doc.menu = {};
    assert.equal(p.sample(), -1);
    assert.equal(chatBtn.hidden, true);
    p.doc.menu = null;
    assert.equal(p.sample(), 0);
    assert.equal(chatBtn.hidden, false);

    p.pad.setChatVisible(false);
    assert.equal(chatBtn.hidden, true);
    p.pad.set(false);
    assert.equal(syncCalls, 2);
});
