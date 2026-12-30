// Checks the Web Replay / Live Spectate Solo Vision controls (Issue #224, #756):
//   - web/shell.html declares #vision-bar (role="radiogroup", All + seats 0..3) starting hidden and keeps protected script tags intact;
//   - web/player_replay.js bridges VALUE.vision (14) and DO.vision (10) matching include/ants_app/replay_view.hpp;
//   - when fog is false (or before report), #vision-bar stays hidden and clicks / Shift+0..4 / V emit zero DO.vision commands;
//   - when fog is true, antsReplayReport reveals #vision-bar, populates active seat names safely via textContent (zero innerHTML),
//     hides absent seats, and clicking a seat or pressing Shift+1..4 / Shift+0 / V toggles Solo Vision without colliding with Follow Player (1..4 / 0).
// usage: node tests/scripts/web_replay_vision_check.js web/shell.html web/player_replay.js include/ants_app/replay_view.hpp
'use strict';
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const [shellPath, replayPath, headerPath] = process.argv.slice(2);
if (!shellPath || !replayPath || !headerPath) {
    console.log('usage: web_replay_vision_check.js web/shell.html web/player_replay.js include/ants_app/replay_view.hpp');
    process.exit(2);
}

const shellHtml = fs.readFileSync(path.resolve(shellPath), 'utf8');
const replayJs = fs.readFileSync(path.resolve(replayPath), 'utf8');
const headerHpp = fs.readFileSync(path.resolve(headerPath), 'utf8');

let checks = 0, failures = 0;
function check(label, ok, detail) {
    checks++;
    if (!ok) {
        failures++;
        console.log('FAIL ' + label + (detail === undefined ? '' : ' (' + detail + ')'));
    }
}
function same(label, got, want) {
    const a = JSON.stringify(got), b = JSON.stringify(want);
    check(label, a === b, 'got ' + a + ', wanted ' + b);
}

// 1. Markup & C++ bridge constant parity
check('shell.html has #vision-bar radiogroup starting hidden', /<div[^>]*class="seg vision"[^>]*role="radiogroup"[^>]*id="vision-bar"[^>]*\bhidden\b/.test(shellHtml));
check('player_replay.js omits Simulated FoW fallback', !/Simulated FoW/.test(replayJs));
for (const v of ['-1', '0', '1', '2', '3']) {
    check('shell.html has vision radio data-v="' + v + '"', shellHtml.indexOf('data-v="' + v + '"') !== -1);
}
check('shell.html keeps protected script sequence', shellHtml.indexOf('<script src="shape_picker.js"></script><script src="replay_page.js">') !== -1);

const cppVisionVal = /\bVisionSeat\s*=\s*(\d+)/.exec(headerHpp);
const cppVisionCtrl = /\bSetVisionSeat\s*=\s*(\d+)/.exec(headerHpp);
const jsVisionVal = /VALUE\s*=\s*\{[^}]*\bvision\s*:\s*(\d+)/.exec(replayJs);
const jsVisionCtrl = /DO\s*=\s*\{[^}]*\bvision\s*:\s*(\d+)/.exec(replayJs);
same('VALUE.vision matches ReplayValue::VisionSeat', jsVisionVal && Number(jsVisionVal[1]), cppVisionVal && Number(cppVisionVal[1]));
same('DO.vision matches ReplayControl::SetVisionSeat', jsVisionCtrl && Number(jsVisionCtrl[1]), cppVisionCtrl && Number(cppVisionCtrl[1]));
same('exact bridge numbers (14 / 10)', [jsVisionVal && Number(jsVisionVal[1]), jsVisionCtrl && Number(jsVisionCtrl[1])], [14, 10]);

// 2. Runtime behavior in a minimal fake DOM harness
function makeEl(tag, id) {
    const attrs = {};
    const classes = new Set();
    const listeners = {};
    let text = '';
    let htmlWrites = 0;
    const el = {
        tagName: tag.toUpperCase(),
        id: id || '',
        hidden: false,
        disabled: false,
        title: '',
        dataset: {},
        style: {},
        children: [],
        parentNode: null,
        get textContent() { return text; },
        set textContent(v) { text = String(v); },
        get innerHTML() { return ''; },
        set innerHTML(v) { htmlWrites++; if (v === '') this.children = []; },
        get _htmlWrites() { return htmlWrites; },
        get nextSibling() {
            if (!this.parentNode) return null;
            const i = this.parentNode.children.indexOf(this);
            return i >= 0 && i + 1 < this.parentNode.children.length ? this.parentNode.children[i + 1] : null;
        },
        appendChild(c) { c.parentNode = this; this.children.push(c); return c; },
        insertBefore(c, ref) { c.parentNode = this; const idx = this.children.indexOf(ref); if (idx >= 0) this.children.splice(idx, 0, c); else this.children.push(c); return c; },
        after(...nodes) { if (this.parentNode) { const idx = this.parentNode.children.indexOf(this); nodes.forEach((n, i) => { n.parentNode = this.parentNode; this.parentNode.children.splice(idx + 1 + i, 0, n); }); } },
        remove() { if (this.parentNode) { const idx = this.parentNode.children.indexOf(this); if (idx >= 0) this.parentNode.children.splice(idx, 1); this.parentNode = null; } },
        replaceChildren(...nodes) { this.children = []; nodes.forEach((n) => this.appendChild(n)); },
        setAttribute(k, v) {
            attrs[k] = String(v);
            if (k.startsWith('data-')) {
                const camel = k.slice(5).replace(/-([a-z])/g, (_, ch) => ch.toUpperCase());
                this.dataset[camel] = String(v);
            }
        },
        getAttribute(k) { return k in attrs ? attrs[k] : null; },
        removeAttribute(k) { delete attrs[k]; },
        hasAttribute(k) { return k in attrs; },
        addEventListener(type, fn) { (listeners[type] = listeners[type] || []).push(fn); },
        dispatch(type, ev) { (listeners[type] || []).forEach((fn) => fn(ev)); },
        closest(sel) {
            if (sel === 'button[data-v]' && this.tagName === 'BUTTON' && 'v' in this.dataset) return this;
            if (sel === 'button[data-f]' && this.tagName === 'BUTTON' && 'f' in this.dataset) return this;
            if (this.parentNode && this.parentNode.closest) return this.parentNode.closest(sel);
            return null;
        },
        contains(other) {
            if (other === this) return true;
            return this.children.some((c) => c.contains && c.contains(other));
        },
        querySelector(sel) {
            if (sel === '.vision-name') return this.children.find((c) => c.className === 'vision-name') || null;
            if (sel === '.follow-name') return this.children.find((c) => c.className === 'follow-name') || null;
            return null;
        },
        querySelectorAll(sel) {
            if (sel === 'button[data-v]') return this.children.filter((c) => c.tagName === 'BUTTON' && 'v' in c.dataset);
            if (sel === 'button') return this.children.filter((c) => c.tagName === 'BUTTON');
            return [];
        },
        classList: {
            add: (...cs) => cs.forEach((c) => classes.add(c)),
            remove: (...cs) => cs.forEach((c) => classes.delete(c)),
            contains: (c) => classes.has(c),
            toggle: (c, on) => { if (on === undefined) { if (classes.has(c)) classes.delete(c); else classes.add(c); } else if (on) classes.add(c); else classes.delete(c); },
        },
        getBoundingClientRect: () => ({ left: 0, right: 800, top: 0, bottom: 40, width: 800, height: 40 }),
        focus() {},
        blur() {},
    };
    return el;
}

const byId = {};
const getEl = (id) => (byId[id] = byId[id] || makeEl('div', id));
for (const id of [
    'r-title', 'r-meta', 'all-btn', 'copy-btn', 'fullscreen-btn', 'own-hold', 'rtag', 'rtag-b', 'rtag-s',
    'endnote', 'veil', 'veil-t', 'veil-f', 'standby', 'standby-t', 'standby-s', 'standby-f', 'rm', 'rm-title',
    'rm-body', 'rbar', 'b-play', 'tl', 'rail', 'tl-fill', 'tl-ticks', 'tl-thumb', 'clock', 't-now', 't-all',
    'speed', 'livebox', 'livenow', 'b-live', 'picwrap', 'picbtn', 'picpop', 'b-full', 'b-fsx', 'toast', 'b-tab',
    'b-handle', 'redge', 'rnote', 'b-cam', 'b-lock', 'cam-lbl', 'camnote', 'follow-bar', 'vision-bar', 'game-stage', 'game-container', 'canvas', 'tabHistory'
]) {
    getEl(id);
}
const mainEl = makeEl('main');
mainEl.appendChild(byId['game-stage']);
mainEl.appendChild(byId['rbar']);

for (const id of ['b-play', 'tl', 'clock', 'b-cam', 'follow-bar', 'vision-bar', 'livebox', 'speed', 'picwrap', 'b-fsx', 'b-tab']) {
    byId['rbar'].appendChild(byId[id]);
}

const visionButtons = [];
for (const v of ['-1', '0', '1', '2', '3']) {
    const btn = makeEl('button');
    btn.setAttribute('data-v', v);
    btn.setAttribute('aria-checked', v === '-1' ? 'true' : 'false');
    if (v !== '-1') {
        btn.hidden = true;
        const nm = makeEl('span');
        nm.className = 'vision-name';
        btn.appendChild(nm);
    }
    byId['vision-bar'].appendChild(btn);
    visionButtons.push(btn);
}

const followButtons = [];
for (const f of ['-1', '0', '1', '2', '3']) {
    const btn = makeEl('button');
    btn.setAttribute('data-f', f);
    btn.setAttribute('aria-checked', f === '-1' ? 'true' : 'false');
    if (f !== '-1') {
        const nm = makeEl('span');
        nm.className = 'follow-name';
        btn.appendChild(nm);
    }
    byId['follow-bar'].appendChild(btn);
    followButtons.push(btn);
}

const speedButtons = ['0.5', '1', '2', '4', '8'].map((s) => {
    const btn = makeEl('button');
    btn.setAttribute('data-s', s);
    btn.setAttribute('aria-checked', s === '1' ? 'true' : 'false');
    byId['speed'].appendChild(btn);
    return btn;
});

const winListeners = {};
const docListeners = {};
const bodyEl = makeEl('body');
const docEl = makeEl('html');
const documentMock = {
    body: bodyEl,
    documentElement: docEl,
    title: 'Ants!',
    getElementById: (id) => byId[id] || null,
    createElement: (tag) => makeEl(tag),
    createElementNS: (_ns, tag) => makeEl(tag),
    createTextNode: (t) => makeEl('#text'),
    querySelector: () => null,
    querySelectorAll: (sel) => {
        if (sel === '#vision-bar button') return visionButtons;
        if (sel === '#follow-bar button') return followButtons;
        if (sel === '#speed button') return speedButtons;
        return [];
    },
    addEventListener(type, fn) { (docListeners[type] = docListeners[type] || []).push(fn); },
};

const state = { 0: 2, 1: 40, 2: 200, 3: 100, 4: 0, 5: 0, 6: 0, 7: 0, 8: 200, 9: 1, 10: 1, 11: 0, 12: -1, 13: 0, 14: -1 };
const commands = [];
const AntsReplay = require(path.resolve(path.dirname(replayPath), 'replay_page.js'));
globalThis.AntsTime = require('./quiet_time.js').real;

const layouts = [];
const sandbox = {
    console,
    Date,
    Math,
    Number,
    String,
    Array,
    Object,
    RegExp,
    Uint8Array,
    Promise,
    URLSearchParams,
    encodeURIComponent,
    parseInt,
    setTimeout: () => 1,
    clearTimeout: () => {},
    setInterval: () => 1,
    clearInterval: () => {},
    ANTS_REPLAY_MODE: true,
    ANTS_LIVE_MODE: false,
    ANTS_OWN_MODE: false,
    ANTS_REPLAY_FILE: 'ants-TREASURE-20261008-143200Z.antsrep',
    ANTS_LIVE_ID: '',
    ANTS_BUILD_VER: 'v0.0.0',
    ANTS_EMBED: false,
    ANTS_ARGS: [],
    isReadyToPlay: true,
    pageFullscreen: false,
    barLock: { hideMark() {} },
    enterFullscreen() {},
    layoutBox(force) { layouts.push([force, bodyEl.classList.contains('replay-clear')]); },
    isFullscreen: () => false,
    stageElement: byId['game-stage'],
    boxElement: byId['game-container'],
    releaseLock: () => {},
    isLocked: () => false,
    Module: {
        preRun: [],
        _ants_replay_get: (what) => (what in state ? state[what] : 0),
        _ants_replay_do: (what, val) => {
            commands.push([what, val]);
            if (what === 8) state[12] = val;
            if (what === 9) state[13] = val;
            if (what === 10) state[14] = val;
        },
    },
    antsSite: {},
    AntsReplay,
    AntsTime: globalThis.AntsTime,
    document: documentMock,
    navigator: { userAgent: '' },
    location: { origin: 'https://play.playants.org', pathname: '/play', search: '?replay=ants-TREASURE-20261008-143200Z.antsrep' },
    history: { replaceState() {} },
    fetch: () => new Promise(() => {}),
    addEventListener(type, fn) { (winListeners[type] = winListeners[type] || []).push(fn); },
    antsReplayPlaceBar: () => {},
    antsCanRunMatch: () => true,
};
sandbox.window = sandbox;
sandbox.self = sandbox;

vm.runInNewContext(replayJs, sandbox);

// Keyboard shortcut helper
function sendKey(opts) {
    let prevented = false, stopped = false;
    const ev = Object.assign({
        key: '', code: '', shiftKey: false, ctrlKey: false, altKey: false, metaKey: false, repeat: false,
        target: bodyEl,
        preventDefault() { prevented = true; },
        stopImmediatePropagation() { stopped = true; },
    }, opts);
    (winListeners.keydown || []).forEach((fn) => fn(ev));
    return { prevented, stopped };
}

// 2a. Before antsReplayReport: #vision-bar is hidden and Vision clicks/shortcuts are disabled
same('pre-report #vision-bar starts hidden', byId['vision-bar'].hidden, true);
const preCount = commands.length;
byId['vision-bar'].dispatch('click', { target: visionButtons[0] });
const preV = sendKey({ key: 'v', code: 'KeyV' });
const preS1 = sendKey({ key: '!', code: 'Digit1', shiftKey: true });
same('pre-report Vision click, V, and Shift+1 emit zero commands', [commands.length, preV.prevented, preV.stopped, preS1.prevented, preS1.stopped], [preCount, false, false, false, false]);

// 2b. Non-FoW match (fog: false): #vision-bar stays hidden and Vision clicks/hotkeys are completely disabled (#756)
const xssName = '<img src=x onerror=alert(1)>';
sandbox.antsReplayReport({
    failure: 0,
    text: '',
    version: 'v0.30.0',
    rules: 24,
    map: 'TREASURE.LVL',
    game: 'v0.30.0',
    roster: 0x05, // seats 0 and 2 active; seats 1 and 3 absent
    fog: false,
    turns: 200,
    complete: true,
    over: true,
    names: ['Alice', '', xssName, ''],
});

same('non-FoW match keeps #vision-bar hidden', byId['vision-bar'].hidden, true);
same('non-FoW match hides all seat vision buttons', visionButtons.slice(1).map((b) => b.hidden), [true, true, true, true]);
const noFogCount = commands.length;
byId['vision-bar'].dispatch('click', { target: visionButtons[0] });
byId['vision-bar'].dispatch('click', { target: visionButtons[1] });
const nfS1 = sendKey({ key: '!', code: 'Digit1', shiftKey: true });
const nfS1Raw = sendKey({ key: '1', code: 'Digit1', shiftKey: true });
const nfS3 = sendKey({ key: '#', code: 'Digit3', shiftKey: true });
const nfS0 = sendKey({ key: ')', code: 'Digit0', shiftKey: true });
const nfV = sendKey({ key: 'v', code: 'KeyV' });
same('non-FoW match ignores Vision clicks, Shift+0..4, and V without calling DO.vision or Follow',
    [commands.length, state[12], state[14], nfS1.stopped, nfS1Raw.stopped, nfS3.stopped, nfS0.stopped, nfV.stopped],
    [noFogCount, -1, -1, false, false, false, false, false]);
sendKey({ key: '1', code: 'Digit1' });
same('non-FoW match keeps plain Follow Player (1) working', [state[12], state[14]], [0, -1]);
sendKey({ key: '0', code: 'Digit0' });
same('non-FoW match keeps plain Follow All (0) working', [state[12], state[14]], [-1, -1]);

// 2c. FoW-ON match (fog: true): #vision-bar shown, seat names XSS-safe, clicks & Shift+0..4 / V work identically
sandbox.antsReplayReport({
    failure: 0,
    text: '',
    version: 'v0.30.0',
    rules: 24,
    map: 'TREASURE.LVL',
    game: 'v0.30.0',
    roster: 0x05, // seats 0 and 2 active; seats 1 and 3 absent
    fog: true,
    turns: 200,
    complete: true,
    over: true,
    names: ['Alice', '', xssName, ''],
});

same('FoW match shows #vision-bar', byId['vision-bar'].hidden, false);
same('active seats shown, absent seats hidden', visionButtons.slice(1).map((b) => b.hidden), [false, true, false, true]);
same('seat 0 name populated safely', visionButtons[1].querySelector('.vision-name').textContent, 'Alice');
same('seat 2 XSS name stored as plain text', visionButtons[3].querySelector('.vision-name').textContent, xssName);
same('zero innerHTML writes on vision-name spans', visionButtons.slice(1).map((b) => b.querySelector('.vision-name')._htmlWrites), [0, 0, 0, 0]);
same('FoW match tooltip uses clean Solo Vision text', visionButtons[1].title, 'Solo Vision: Alice (Shift+1)');

// Clicking seat 0 toggles Solo Vision on -> clicking seat 0 again restores All Vision (-1)
byId['vision-bar'].dispatch('click', { target: visionButtons[1] });
same('click seat 0 sends DO.vision=0', commands[commands.length - 1], [10, 0]);
same('seat 0 aria-checked=true and data-solo=0', [visionButtons[1].getAttribute('aria-checked'), byId['vision-bar'].dataset.solo], ['true', '0']);

byId['vision-bar'].dispatch('click', { target: visionButtons[1] });
same('click active seat 0 again restores All (-1)', commands[commands.length - 1], [10, -1]);
same('All aria-checked=true and data-solo cleared', [visionButtons[0].getAttribute('aria-checked'), byId['vision-bar'].dataset.solo], ['true', '']);

byId['picpop'].hidden = true;
byId['b-tab'].dispatch('click', {});
check('hide exposes the floating handle', !byId['b-handle'].hidden && bodyEl.classList.contains('replay-clear'));
byId['b-handle'].dispatch('click', {});
check('restore returns the dock', byId['b-handle'].hidden && !bodyEl.classList.contains('replay-clear'));
check('H captures the replay shortcut', sendKey({ key: 'h' }).stopped);
sendKey({ key: 'h', repeat: true });
sendKey({ key: 'h', ctrlKey: true });
sendKey({ key: 'h', target: { tagName: 'INPUT' } });
sendKey({ key: 'H' });
same('each toggle forces one canvas layout after changing the mode', layouts,
    [[true, true], [true, false], [true, true], [true, false]]);

sendKey({ key: '1', code: 'Digit1' });
same('plain 1 follows seat 0 without changing vision', [state[12], state[14]], [0, -1]);

const s3 = sendKey({ key: '#', code: 'Digit3', shiftKey: true });
check('Shift+3 stops propagation so SDL does not double-toggle', s3.prevented && s3.stopped);
same('Shift+3 enables Solo Vision seat 2 without disturbing Follow 0', [state[12], state[14]], [0, 2]);

const repCount = commands.length;
sendKey({ key: '#', code: 'Digit3', shiftKey: true, repeat: true });
same('key repeat on Shift+3 does not flicker vision', commands.length, repCount);

// Pressing V while following Seat 0 and soloing Seat 2 switches Solo Vision to followed Seat 0; V again restores All (-1)
sendKey({ key: 'v', code: 'KeyV' });
same('V switches Solo Vision to followed Seat 0', state[14], 0);
sendKey({ key: 'v', code: 'KeyV' });
same('V again restores All Vision (-1)', state[14], -1);

// Shift+1 -> Seat 0; Shift+0 -> All Vision
sendKey({ key: '!', code: 'Digit1', shiftKey: true });
same('Shift+1 enables Solo Vision seat 0', state[14], 0);
sendKey({ key: ')', code: 'Digit0', shiftKey: true });
same('Shift+0 restores All Vision (-1)', state[14], -1);

console.log(checks + ' checks, ' + failures + ' failures');
process.exit(failures ? 1 : 0);
