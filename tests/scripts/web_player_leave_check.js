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

console.log('ok: ' + checks + ' checks');
