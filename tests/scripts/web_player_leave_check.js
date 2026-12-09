#!/usr/bin/env node
'use strict';

const assert = require('assert');
const path = require('path');

const leavePath = path.resolve(process.argv[2] || 'web/player_leave.js');
const PlayerLeave = require(leavePath);

let checks = 0;
function ok(cond, msg) {
    assert.ok(cond, msg);
    checks++;
}

// 1. Verdict matrix across all 6 LeaveKind values + waiting room + post-match + replay + tutorial + idle
(function testVerdicts() {
    const K = PlayerLeave.LEAVE_KIND;

    // No warning for replay, tutorial, post-match scorecard, Watch(4), Tutorial(5), or idle
    ok(!PlayerLeave.verdict({ replay: true, matchRunning: true, online: true, leaveKind: K.FORFEIT }).warn, 'replay never warns');
    ok(!PlayerLeave.verdict({ tutorial: true, matchRunning: true, online: false, leaveKind: K.TUTORIAL }).warn, 'tutorial never warns');
    ok(!PlayerLeave.verdict({ matchOver: true, matchRunning: false, online: true, leaveKind: K.FORFEIT }).warn, 'post-match scorecard never warns');
    ok(!PlayerLeave.verdict({ matchRunning: true, online: true, leaveKind: K.WATCH }).warn, 'LeaveKind.WATCH never warns');
    ok(!PlayerLeave.verdict({ matchRunning: true, online: false, leaveKind: K.TUTORIAL }).warn, 'LeaveKind.TUTORIAL never warns');
    ok(!PlayerLeave.verdict({ matchRunning: false, online: false, leaveKind: -1 }).warn, 'idle menu never warns');

    // LeaveKind.FORFEIT (2) — 1v1 online
    const forfeit = PlayerLeave.verdict({ matchRunning: true, online: true, leaveKind: K.FORFEIT, targetLabel: 'Match History', targetUrl: '/?view=history' });
    ok(forfeit.warn === true, 'forfeit warns');
    ok(forfeit.title === 'Forfeit and leave?', 'forfeit title');
    ok(forfeit.subtitle === 'Online 1v1 · Leaving for Match History', 'forfeit online subtitle');
    ok(forfeit.confirmLabel === 'Forfeit & Leave', 'forfeit confirm button');
    ok(forfeit.allowNewTab === true, 'forfeit allows Open in New Tab for link');
    ok(forfeit.liveRunning === true, 'forfeit notes live background');
    ok(/counts as a loss/i.test(forfeit.consequence), 'forfeit explains loss');

    // LeaveKind.FORFEIT (2) — local bot match (online === false)
    const localForfeit = PlayerLeave.verdict({ matchRunning: true, online: false, leaveKind: K.FORFEIT, targetLabel: 'Match History', targetUrl: '/?view=history' });
    ok(localForfeit.warn === true && localForfeit.title === 'Leave local match?', 'local forfeit title');
    ok(localForfeit.subtitle === 'Local match · Leaving for Match History', 'local forfeit subtitle never says Online 1v1');
    ok(/forfeit your current match/i.test(localForfeit.copySuffix) && !/online/i.test(localForfeit.copySuffix), 'local forfeit copy never claims online match');

    // LeaveKind.DROP_OUT (1) — 3-4p online
    const drop = PlayerLeave.verdict({ matchRunning: true, online: true, leaveKind: K.DROP_OUT, targetLabel: 'Map Maker', targetUrl: '/?view=mapmaker' });
    ok(drop.warn === true && drop.title === 'Drop out and leave?' && drop.confirmLabel === 'Drop Out & Leave', 'drop-out verdict');
    ok(/ants are lost/i.test(drop.consequence), 'drop-out explains consequence');

    // LeaveKind.HELD (3) — held/paused/countdown online
    const held = PlayerLeave.verdict({ matchRunning: true, online: true, leaveKind: K.HELD, targetLabel: 'Lobbies', targetUrl: '/?view=lobbies' });
    ok(held.warn === true && held.title === 'Leave this match?' && held.confirmLabel === 'Leave Match', 'held verdict');
    ok(/match is held/i.test(held.consequence), 'held explains consequence');

    // LeaveKind.ENDS_MATCH (0) — local match
    const local = PlayerLeave.verdict({ matchRunning: true, online: false, leaveKind: K.ENDS_MATCH, targetLabel: 'Lobbies', targetUrl: '/?view=lobbies' });
    ok(local.warn === true && local.title === 'Leave local match?' && local.confirmLabel === 'Leave Game', 'local match verdict');
    ok(/not saved/i.test(local.consequence), 'local match explains unsaved');

    // Pre-match online waiting room
    const waiting = PlayerLeave.verdict({ matchRunning: false, online: true, leaveKind: -1, targetLabel: 'Lobbies', targetUrl: '/?view=lobbies' });
    ok(waiting.warn === true && waiting.title === 'Leave the waiting room?' && waiting.confirmLabel === 'Leave Room', 'waiting room verdict');
    ok(waiting.liveRunning === false, 'waiting room never claims a match is running live');

    // Action (e.g. Sign Out) disallows Open in New Tab
    const signOut = PlayerLeave.verdict({ matchRunning: true, online: true, leaveKind: K.FORFEIT, targetLabel: 'Sign Out', isAction: true });
    ok(signOut.warn === true && signOut.allowNewTab === false, 'sign out action hides Open in New Tab');
})();

// 2. Interactive fake DOM test: top-bar click interception, Open in New Tab, Stay, Confirmed Leave + _ants_leave_match() gating, and beforeunload rejoin-key safety
(function testInteractiveLifecycle() {
    const byId = {};
    function makeEl(tag, id) {
        const listeners = {};
        const classes = new Set();
        const attrs = {};
        const el = {
            tagName: tag.toUpperCase(),
            id: id || '',
            hidden: false,
            textContent: '',
            children: [],
            parentNode: null,
            classList: {
                add(c) { classes.add(c); },
                remove(c) { classes.delete(c); },
                contains(c) { return classes.has(c); },
                toggle(c, on) { if (on) classes.add(c); else classes.delete(c); }
            },
            setAttribute(k, v) { attrs[k] = String(v); },
            getAttribute(k) { return k in attrs ? attrs[k] : null; },
            appendChild(child) {
                child.parentNode = el;
                el.children.push(child);
                if (child.id) byId[child.id] = child;
                return child;
            },
            addEventListener(ev, fn) { (listeners[ev] = listeners[ev] || []).push(fn); },
            dispatch(ev, evt) {
                (listeners[ev] || []).forEach(fn => fn(evt || { target: el, preventDefault() {}, stopImmediatePropagation() {} }));
            },
            closest(sel) {
                if (sel === '[data-nav-href]' && attrs['data-nav-href']) return el;
                return null;
            },
            focus() { el._focused = true; },
            set innerHTML(html) {
                // Wire all modal element IDs referenced by player_leave.js
                const ids = [
                    'leave-modal-title', 'leave-modal-sub', 'leave-modal-copy',
                    'leave-modal-conseq', 'leave-modal-live',
                    'leave-btn-close', 'leave-btn-stay', 'leave-btn-newtab', 'leave-btn-confirm'
                ];
                ids.forEach(cid => { byId[cid] = makeEl('div', cid); });
            }
        };
        if (id) byId[id] = el;
        return el;
    }

    const stage = makeEl('div', 'game-stage');
    const topnav = makeEl('header', 'topnav');
    const tabHistory = makeEl('a', 'tabHistory');
    tabHistory.setAttribute('data-nav-href', '/?view=history');
    tabHistory.setAttribute('data-nav-label', 'Match History');
    const tabLobbies = makeEl('a', 'tabLobbies');
    tabLobbies.setAttribute('data-nav-href', '/?view=lobbies');
    tabLobbies.setAttribute('data-nav-label', 'Lobbies');

    const winListeners = {};
    let leftMatchCalls = 0;
    let releaseLockCalls = 0;
    let focusGameCalls = 0;
    const assignedUrls = [];
    const openedTabs = [];

    const doc = {
        body: makeEl('body', 'body'),
        fullscreenElement: null,
        getElementById(id) { return byId[id] || null; },
        querySelector(sel) { return sel === 'header.topnav' ? topnav : null; },
        createElement(tag) { return makeEl(tag); },
        createTextNode(t) { return { nodeType: 3, textContent: String(t) }; }
    };

    const mockState = { running: 1, leaveKind: 2, matchOver: false };
    const win = {
        document: doc,
        isReadyToPlay: true,
        ANTS_ARGS: ['--join-url', 'wss://example/ws', '--room', 'abc123'],
        ANTS_REPLAY_MODE: false,
        ANTS_TUTORIAL: false,
        get __antsMatchOver() { return mockState.matchOver; },
        Module: {
            _ants_match_running() { return mockState.running; },
            _ants_menu_get(what) { return what === 100 ? 0 : what === 102 ? mockState.leaveKind : -1; }
        },
        antsLeaveMatch() { leftMatchCalls++; },
        releaseLock() { releaseLockCalls++; },
        focusGame() { focusGameCalls++; },
        location: { assign(u) { assignedUrls.push(u); } },
        open(u, target, feat) { openedTabs.push({ u, target, feat }); },
        addEventListener(ev, fn) { (winListeners[ev] = winListeners[ev] || []).push(fn); }
    };

    const ctrl = PlayerLeave.start(win);
    ok(!!ctrl && !!byId['leave-modal'], 'modal mounted on stage');
    ok(byId['leave-modal'].hidden === true, 'modal starts hidden');

    // Clicking topnav Match History during active 1v1 match opens non-blocking modal without navigating or leaving
    let prevented = false;
    topnav.dispatch('click', { target: tabHistory, button: 0, preventDefault() { prevented = true; } });
    ok(prevented === true, 'active match click prevents default navigation');
    ok(byId['leave-modal'].hidden === false, 'modal opens on nav click');
    ok(byId['leave-modal-title'].textContent === 'Forfeit and leave?', 'modal shows forfeit title');
    ok(tabHistory.classList.contains('pending-target'), 'clicked tab marked pending-target');
    ok(releaseLockCalls === 1, 'pointer lock released when modal opens');
    ok(leftMatchCalls === 0 && assignedUrls.length === 0, 'match NOT left before confirmation');

    // Pressing Escape dismisses modal and returns focus without leaving
    (winListeners.keydown || []).forEach(fn => fn({ key: 'Escape', preventDefault() {}, stopImmediatePropagation() {} }));
    ok(byId['leave-modal'].hidden === true, 'Escape closes modal');
    ok(!tabHistory.classList.contains('pending-target'), 'pending-target cleared on close');
    ok(focusGameCalls === 1, 'focus restored to game canvas');
    ok(leftMatchCalls === 0, 'Escape does not leave match');

    // Open in New Tab opens Match History in _blank without leaving active match
    topnav.dispatch('click', { target: tabHistory, button: 0, preventDefault() {} });
    byId['leave-btn-newtab'].dispatch('click');
    ok(openedTabs.length === 1 && openedTabs[0].u === '/?view=history' && openedTabs[0].target === '_blank', 'Open in New Tab opens target in _blank');
    ok(byId['leave-modal'].hidden === true, 'modal closes after Open in New Tab');
    ok(leftMatchCalls === 0 && assignedUrls.length === 0, 'Open in New Tab keeps active match running');

    // beforeunload warns during active match and NEVER calls _ants_leave_match (preserves rejoin key!)
    const unloadEvt = { defaultPrevented: false, returnValue: undefined, preventDefault() { this.defaultPrevented = true; } };
    (winListeners.beforeunload || []).forEach(fn => fn(unloadEvt));
    ok(unloadEvt.defaultPrevented === true && unloadEvt.returnValue === '', 'beforeunload warns during active match');
    ok(leftMatchCalls === 0, 'beforeunload NEVER calls _ants_leave_match (preserves rejoin key)');

    // Confirmed Forfeit & Leave calls _ants_leave_match, disarms beforeunload, and navigates
    topnav.dispatch('click', { target: tabLobbies, button: 0, preventDefault() {} });
    byId['leave-btn-confirm'].dispatch('click');
    ok(leftMatchCalls === 1, 'confirmed leave calls _ants_leave_match exactly once');
    ok(assignedUrls.length === 1 && assignedUrls[0] === '/?view=lobbies', 'confirmed leave navigates to target');

    // After confirmed leave, beforeunload does NOT nag again
    const unloadAfter = { defaultPrevented: false, returnValue: undefined, preventDefault() { this.defaultPrevented = true; } };
    (winListeners.beforeunload || []).forEach(fn => fn(unloadAfter));
    ok(unloadAfter.defaultPrevented === false, 'beforeunload disarmed after confirmed leave');

    // Post-match scorecard navigates directly with zero warning and zero _ants_leave_match
    const ctrl2 = PlayerLeave.start(win);
    mockState.running = 0;
    mockState.matchOver = true;
    const prevLeft = leftMatchCalls;
    topnav.dispatch('click', { target: tabHistory, button: 0, preventDefault() {} });
    ok(leftMatchCalls === prevLeft, 'post-match does not call _ants_leave_match');
    ok(assignedUrls[assignedUrls.length - 1] === '/?view=history', 'post-match navigates immediately');
    ok(ctrl2.isOpen() === false, 'post-match shows no modal');

    // Pre-load (not ready) online page never warns on nav click or beforeunload
    win.isReadyToPlay = false;
    mockState.matchOver = false;
    const preLoadUnload = { defaultPrevented: false, returnValue: undefined, preventDefault() { this.defaultPrevented = true; } };
    (winListeners.beforeunload || []).forEach(fn => fn(preLoadUnload));
    ok(preLoadUnload.defaultPrevented === false, 'beforeunload does not warn before WASM is ready');
    win.isReadyToPlay = true;
})();

// 3. beforeunload audio suspend, Cancel 150ms resume, pagehide cancel, rapid double-beforeunload,
//    already-suspended/closed no-op, and throwing/rejecting suspend/resume
let unhandledRejections = 0;
process.on('unhandledRejection', () => { unhandledRejections++; });

function makeAudioCtx(state, opts) {
    opts = opts || {};
    const c = { state: state, log: [] };
    c.suspend = () => {
        c.log.push('suspend');
        if (opts.suspend === 'throw') throw new Error('InvalidStateError');
        if (opts.suspend === 'reject') return Promise.reject(new Error('refused'));
        c.state = 'suspended';
        return Promise.resolve();
    };
    c.resume = () => {
        c.log.push('resume');
        if (opts.resume === 'throw') throw new Error('InvalidStateError');
        if (opts.resume === 'reject') return Promise.reject(new Error('refused'));
        c.state = 'running';
        return Promise.resolve();
    };
    return c;
}

function makeAudioHarness(moduleVal, opts) {
    opts = opts || {};
    const byId = {};
    function makeEl(tag, id) {
        const el = {
            tagName: tag.toUpperCase(),
            id: id || '',
            hidden: false,
            textContent: '',
            children: [],
            parentNode: null,
            classList: { add() {}, remove() {}, contains() { return false; } },
            setAttribute() {},
            getAttribute() { return null; },
            appendChild(child) { child.parentNode = el; el.children.push(child); if (child.id) byId[child.id] = child; return child; },
            addEventListener() {},
            focus() {},
            set innerHTML(_) {
                [
                    'leave-modal-title', 'leave-modal-sub', 'leave-modal-copy',
                    'leave-modal-conseq', 'leave-modal-live',
                    'leave-btn-close', 'leave-btn-stay', 'leave-btn-newtab', 'leave-btn-confirm'
                ].forEach(cid => { byId[cid] = makeEl('div', cid); });
            }
        };
        if (id) byId[id] = el;
        return el;
    }
    makeEl('div', 'game-stage');
    const winListeners = {};
    const timers = [];
    const cleared = [];
    const mockState = { running: 1, leaveKind: 2, matchOver: false };
    const doc = {
        body: makeEl('body', 'body'),
        fullscreenElement: null,
        getElementById(id) { return byId[id] || null; },
        querySelector() { return null; },
        createElement(tag) { return makeEl(tag); },
        createTextNode(t) { return { nodeType: 3, textContent: String(t) }; }
    };
    const win = {
        document: doc,
        isReadyToPlay: true,
        ANTS_ARGS: ['--join-url', 'wss://example/ws', '--room', 'abc123'],
        ANTS_REPLAY_MODE: false,
        ANTS_TUTORIAL: false,
        get __antsMatchOver() { return mockState.matchOver; },
        Module: moduleVal,
        location: { assign() {} },
        open() {},
        addEventListener(ev, fn) { (winListeners[ev] = winListeners[ev] || []).push(fn); }
    };
    if (moduleVal && typeof moduleVal === 'object' && !opts.rawModule) {
        moduleVal._ants_match_running = () => mockState.running;
        moduleVal._ants_menu_get = (what) => (what === 100 ? 0 : what === 102 ? mockState.leaveKind : -1);
    }
    if (!opts.noTimers) {
        win.setTimeout = (fn, ms) => {
            if (opts.syncTimers) {
                fn();
                return timers.length + 1;
            }
            const entry = { id: timers.length + 1, fn, ms, active: true };
            timers.push(entry);
            return entry.id;
        };
        if (!opts.noClearTimeout) {
            win.clearTimeout = (id) => {
                cleared.push(id);
                const found = timers.find(t => t.id === id);
                if (found) found.active = false;
            };
        }
    }
    const ctrl = PlayerLeave.start(win);
    // Flush startup setTimeout(wrapLeaveHooks, 0) so only dialog timers remain tracked
    timers.forEach(t => { if (t.active && t.ms === 0) { t.active = false; t.fn(); } });
    timers.length = 0;
    cleared.length = 0;

    return {
        win,
        ctrl,
        mockState,
        timers,
        cleared,
        activeTimers() { return timers.filter(t => t.active); },
        fireBeforeUnload() {
            const evt = { defaultPrevented: false, returnValue: undefined, preventDefault() { this.defaultPrevented = true; } };
            (winListeners.beforeunload || []).forEach(fn => fn(evt));
            return evt;
        },
        firePageHide() {
            (winListeners.pagehide || []).forEach(fn => fn({}));
        },
        fireActiveTimers() {
            const run = timers.filter(t => t.active);
            run.forEach(t => { t.active = false; t.fn(); });
        }
    };
}

async function testBeforeUnloadAudio() {
    // 3a. Running context: beforeunload suspends synchronously and schedules 150ms Cancel resume
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true && evt.returnValue === '', 'audio suspend: beforeunload still warns');
        assert.deepStrictEqual(ctx.log, ['suspend'], 'audio suspend: suspends synchronously during beforeunload');
        checks++;
        ok(ctx.state === 'suspended', 'audio suspend: context becomes suspended');
        const pending = h.activeTimers();
        ok(pending.length === 1 && pending[0].ms === 150, 'audio suspend: schedules 150ms resume timer');
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend', 'resume'], 'audio cancel: 150ms timer resumes audio');
        checks++;
        ok(ctx.state === 'running', 'audio cancel: context running again');
    }

    // 3b. Leave confirmed (pagehide): cancels 150ms timer and keeps audio silent
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        ok(h.activeTimers().length === 1, 'pagehide cancel: timer armed before pagehide');
        h.firePageHide();
        ok(h.activeTimers().length === 0 && h.cleared.length === 1, 'pagehide cancel: clearTimeout cancels resume timer');
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend'], 'pagehide cancel: resume never called');
        checks++;
        ok(ctx.state === 'suspended', 'pagehide cancel: context stays suspended');
    }

    // 3c. pagehide without win.clearTimeout still prevents resume if timer runs later
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } }, { noClearTimeout: true });
        h.fireBeforeUnload();
        h.firePageHide();
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend'], 'pagehide without clearTimeout: late timer still does not resume');
        checks++;
    }

    // 3d. User gesture resumes context before 150ms timer fires: timer does not call resume redundantly
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        ctx.state = 'running';
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend'], 'gesture resume before timer: no redundant resume()');
        checks++;
    }

    // 3e. Already suspended / closed / interrupted context: complete no-op
    for (const state of ['suspended', 'closed', 'interrupted']) {
        const ctx = makeAudioCtx(state);
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true, state + ' context: beforeunload still warns');
        assert.deepStrictEqual(ctx.log, [], state + ' context: neither suspended nor resumed');
        checks++;
        ok(ctx.state === state && h.activeTimers().length === 0, state + ' context: state untouched and no timer');
    }

    // 3f. Missing SDL2 / null audioContext / throwing audioContext getter: beforeunload warns cleanly
    for (const mod of [{}, { SDL2: {} }, { SDL2: { audioContext: null } }]) {
        const h = makeAudioHarness(mod);
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true && h.activeTimers().length === 0, 'missing audioContext: warns without error');
    }
    {
        const throwingMod = {
            _ants_match_running() { return 1; },
            _ants_menu_get(what) { return what === 102 ? 2 : 0; },
            get SDL2() { throw new Error('unavailable'); }
        };
        const h = makeAudioHarness(throwingMod, { rawModule: true });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true && h.activeTimers().length === 0, 'throwing SDL2 getter: warns without error');
    }

    // 3g. Non-warning beforeunload (disarmed or matchOver) never touches running audio
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.ctrl.disarm();
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === false && ctx.log.length === 0 && h.activeTimers().length === 0, 'disarmed beforeunload leaves running audio alone');
    }
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.mockState.running = 0;
        h.mockState.matchOver = true;
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === false && ctx.log.length === 0 && h.activeTimers().length === 0, 'matchOver beforeunload leaves running audio alone');
    }

    // 3h. Rapid double-beforeunload before 150ms timer fires: reschedules timer without double-suspending
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        const firstId = h.activeTimers()[0].id;
        const evt2 = h.fireBeforeUnload();
        ok(evt2.defaultPrevented === true, 'rapid double-beforeunload: second event still warns');
        assert.deepStrictEqual(ctx.log, ['suspend'], 'rapid double-beforeunload: suspend called once');
        checks++;
        ok(h.cleared.indexOf(firstId) !== -1, 'rapid double-beforeunload: first timer cleared');
        const active = h.activeTimers();
        ok(active.length === 1 && active[0].id !== firstId && active[0].ms === 150, 'rapid double-beforeunload: fresh 150ms timer scheduled');
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend', 'resume'], 'rapid double-beforeunload: Cancel resumes cleanly');
        checks++;
        ok(ctx.state === 'running', 'rapid double-beforeunload: context running after Cancel');
    }

    // 3i. Rapid double-beforeunload followed by pagehide stays silent
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        h.fireBeforeUnload();
        h.firePageHide();
        ok(h.activeTimers().length === 0, 'rapid double-beforeunload + pagehide: timer canceled');
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend'], 'rapid double-beforeunload + pagehide: stays silent');
        checks++;
    }

    // 3j. Context closed between rapid double-beforeunload clears pending timer
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        ctx.state = 'closed';
        h.fireBeforeUnload();
        ok(h.activeTimers().length === 0 && h.cleared.length === 1, 'closed between double-beforeunload: pending timer cleared');
        assert.deepStrictEqual(ctx.log, ['suspend'], 'closed between double-beforeunload: no resume or extra suspend');
        checks++;
    }

    // 3k. Throwing suspend: beforeunload still warns and schedules no resume
    {
        const ctx = makeAudioCtx('running', { suspend: 'throw' });
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true, 'throwing suspend: beforeunload still warns');
        assert.deepStrictEqual(ctx.log, ['suspend'], 'throwing suspend: suspend attempted once, nothing resumed');
        checks++;
        ok(h.activeTimers().length === 0, 'throwing suspend: no resume timer scheduled');
    }

    // 3l. Rejecting suspend: rejection swallowed, no unhandledRejection
    {
        const ctx = makeAudioCtx('running', { suspend: 'reject' });
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true, 'rejecting suspend: beforeunload still warns');
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend'], 'rejecting suspend: no resume when still running');
        checks++;
    }

    // 3m. Throwing and rejecting resume: errors swallowed cleanly
    for (const mode of ['throw', 'reject']) {
        const ctx = makeAudioCtx('running', { resume: mode });
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } });
        h.fireBeforeUnload();
        h.fireActiveTimers();
        assert.deepStrictEqual(ctx.log, ['suspend', 'resume'], mode + ' resume: attempted cleanly without throwing');
        checks++;
    }

    // 3n. Sync setTimeout without clearTimeout (legacy fake win compatibility)
    {
        const ctx = makeAudioCtx('running');
        const h = makeAudioHarness({ SDL2: { audioContext: ctx } }, { syncTimers: true, noClearTimeout: true });
        const evt = h.fireBeforeUnload();
        ok(evt.defaultPrevented === true, 'sync setTimeout without clearTimeout: beforeunload warns');
        assert.deepStrictEqual(ctx.log, ['suspend', 'resume'], 'sync setTimeout without clearTimeout: suspends and resumes cleanly');
        checks++;
        h.firePageHide();
        ok(ctx.state === 'running', 'sync setTimeout without clearTimeout: pagehide does not crash');
    }

    await new Promise(resolve => setImmediate(resolve));
    await new Promise(resolve => setTimeout(resolve, 10));
    ok(unhandledRejections === 0, 'no unhandled promise rejections from suspend/resume');
}

testBeforeUnloadAudio().then(
    () => { console.log('ok: ' + checks + ' checks'); },
    (err) => { console.error(err); process.exit(1); }
);
