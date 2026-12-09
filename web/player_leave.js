/* ==========================================================================
   Ants & Uncles — Web Player Leave-Game Warning Modal & beforeunload Guard
   Public script (export/allowlist.txt). Intercepts top-bar navigation clicks
   during active matches with a non-blocking themed confirmation modal backed
   by C++ LeaveKind (_ants_menu_get(102)), and guards accidental tab close /
   reload via beforeunload WITHOUT calling _ants_leave_match().
   ========================================================================== */

(function (root, factory) {
    'use strict';
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else {
        root.AntsPlayerLeave = api;
        if (root.document) api.start(root);
    }
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    // Matches game_menu::LeaveKind in include/ants_app/game_menu.hpp
    var LEAVE_KIND = {
        ENDS_MATCH: 0,
        DROP_OUT: 1,
        FORFEIT: 2,
        HELD: 3,
        WATCH: 4,
        TUTORIAL: 5
    };

    function verdict(state) {
        if (!state || state.replay || state.tutorial || state.matchOver || state.ready === false) {
            return { warn: false };
        }
        var kind = typeof state.leaveKind === 'number' ? state.leaveKind : -1;
        if (kind === LEAVE_KIND.WATCH || kind === LEAVE_KIND.TUTORIAL) {
            return { warn: false };
        }
        var running = !!state.matchRunning;
        var online = !!state.online;
        if (!running && !online) {
            return { warn: false };
        }

        var target = state.targetLabel || 'another page';
        var isAction = !!state.isAction;
        var allowNewTab = !isAction && !!state.targetUrl;

        if (running) {
            if (kind === LEAVE_KIND.FORFEIT) {
                return {
                    warn: true,
                    title: online ? 'Forfeit and leave?' : 'Leave local match?',
                    subtitle: (online ? 'Online 1v1' : 'Local match') + ' · Leaving for ' + target,
                    copyPrefix: isAction ? 'Signing out' : 'Leaving this page to open',
                    copyTarget: isAction ? '' : target,
                    copySuffix: online ? 'will end your active online match.' : 'will forfeit your current match.',
                    consequence: online
                        ? 'You give up this match. It ends now for everybody and counts as a loss for you. You cannot rejoin once you leave.'
                        : 'Your current match is still in progress. Leaving now will forfeit and discard this match.',
                    confirmLabel: online ? 'Forfeit & Leave' : 'Leave Match',
                    allowNewTab: allowNewTab,
                    liveRunning: true
                };
            }
            if (kind === LEAVE_KIND.DROP_OUT) {
                return {
                    warn: true,
                    title: 'Drop out and leave?',
                    subtitle: 'Online match · Leaving for ' + target,
                    copyPrefix: isAction ? 'Signing out' : 'Leaving this page to open',
                    copyTarget: isAction ? '' : target,
                    copySuffix: 'will remove you from the active online match.',
                    consequence: 'You will drop out. Your ants are lost, the others play on, and you cannot come back to this match.',
                    confirmLabel: 'Drop Out & Leave',
                    allowNewTab: allowNewTab,
                    liveRunning: true
                };
            }
            if (kind === LEAVE_KIND.HELD) {
                return {
                    warn: true,
                    title: 'Leave this match?',
                    subtitle: 'Online match (held) · Leaving for ' + target,
                    copyPrefix: isAction ? 'Signing out' : 'Leaving this page to open',
                    copyTarget: isAction ? '' : target,
                    copySuffix: 'will leave the held match permanently.',
                    consequence: 'The match is held. You leave it for good and cannot come back to this match.',
                    confirmLabel: 'Leave Match',
                    allowNewTab: allowNewTab,
                    liveRunning: true
                };
            }
            return {
                warn: true,
                title: 'Leave local match?',
                subtitle: 'Local match · Leaving for ' + target,
                copyPrefix: isAction ? 'Signing out' : 'Leaving this page to open',
                copyTarget: isAction ? '' : target,
                copySuffix: 'will end your current game.',
                consequence: 'This match ends. Your game is not saved.',
                confirmLabel: 'Leave Game',
                allowNewTab: allowNewTab,
                liveRunning: true
            };
        }

        // Pre-match online waiting room
        return {
            warn: true,
            title: 'Leave the waiting room?',
            subtitle: 'Online room · Leaving for ' + target,
            copyPrefix: isAction ? 'Signing out' : 'Leaving this page to open',
            copyTarget: isAction ? '' : target,
            copySuffix: 'will leave your current online room.',
            consequence: 'Your seat in this online room will be released.',
            confirmLabel: 'Leave Room',
            allowNewTab: allowNewTab,
            liveRunning: false
        };
    }

    function readLiveState(win) {
        var mod = win.Module;
        var ready = !!win.isReadyToPlay;
        var doc = win.document;
        var ns = doc && typeof doc.getElementById === 'function' ? doc.getElementById('name-step') : null;
        var nameStepOpen = !!(ns && !ns.hidden);
        var active = ready && !nameStepOpen;
        var args = Array.isArray(win.ANTS_ARGS) ? win.ANTS_ARGS : [];
        var replay = !!win.ANTS_REPLAY_MODE;
        var tutorial = !!win.ANTS_TUTORIAL;
        var matchOver = !!win.__antsMatchOver;
        var online = active && args.indexOf('--join-url') !== -1;
        var matchRunning = false;
        var where = -1;
        var leaveKind = -1;
        if (active && mod) {
            try { if (typeof mod._ants_match_running === 'function') matchRunning = mod._ants_match_running() === 1; } catch (e) {}
            try { if (typeof mod._ants_menu_get === 'function') where = mod._ants_menu_get(100); } catch (e) {}
            try { if (typeof mod._ants_menu_get === 'function') leaveKind = mod._ants_menu_get(102); } catch (e) {}
        }
        return {
            ready: active,
            replay: replay,
            tutorial: tutorial,
            matchOver: matchOver,
            online: online,
            matchRunning: matchRunning,
            where: where,
            leaveKind: leaveKind
        };
    }

    function buildModal(doc) {
        var scrim = doc.createElement('div');
        scrim.id = 'leave-modal';
        scrim.className = 'leave-scrim';
        scrim.setAttribute('role', 'dialog');
        scrim.setAttribute('aria-modal', 'true');
        scrim.setAttribute('aria-labelledby', 'leave-modal-title');
        scrim.hidden = true;
        scrim.innerHTML =
            '<div class="leave-modal">' +
              '<div class="leave-head">' +
                '<div class="leave-head-left">' +
                  '<div class="leave-icon-badge" aria-hidden="true">' +
                    '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round">' +
                      '<path d="M10.29 3.86L1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z"></path>' +
                      '<line x1="12" y1="9" x2="12" y2="13"></line>' +
                      '<line x1="12" y1="17" x2="12.01" y2="17"></line>' +
                    '</svg>' +
                  '</div>' +
                  '<div>' +
                    '<div id="leave-modal-title" class="leave-title">Leave game?</div>' +
                    '<div id="leave-modal-sub" class="leave-subtitle"></div>' +
                  '</div>' +
                '</div>' +
                '<button id="leave-btn-close" class="leave-close" type="button" aria-label="Close">&times;</button>' +
              '</div>' +
              '<div class="leave-body">' +
                '<p id="leave-modal-copy" class="leave-copy"></p>' +
                '<div id="leave-modal-conseq" class="leave-consequence"></div>' +
                '<div id="leave-modal-live" class="leave-live-note">' +
                  '<span class="dot-live" aria-hidden="true"></span>' +
                  '<span>Your match is still running live in the background while you choose.</span>' +
                '</div>' +
              '</div>' +
              '<div class="leave-foot">' +
                '<button id="leave-btn-stay" class="btn-modal btn-stay" type="button"><span>Stay in Game</span><span class="kbd">Esc</span></button>' +
                '<button id="leave-btn-newtab" class="btn-modal btn-newtab" type="button">' +
                  '<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2.2" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">' +
                    '<path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6"></path>' +
                    '<polyline points="15 3 21 3 21 9"></polyline>' +
                    '<line x1="10" y1="14" x2="21" y2="3"></line>' +
                  '</svg>' +
                  '<span>Open in New Tab</span>' +
                '</button>' +
                '<button id="leave-btn-confirm" class="btn-modal btn-forfeit" type="button">Leave Game</button>' +
              '</div>' +
            '</div>';
        return scrim;
    }

    function start(win) {
        var doc = win.document;
        var confirmedLeave = false;
        var pending = null;
        var menuHeld = false;
        var keptKeys = {};
        var MODIFIER_KEY = /^(Shift|Control|Alt|AltGraph|Meta|OS|CapsLock|NumLock|ScrollLock|Fn)$/;
        var modal = buildModal(doc);
        var host = doc.getElementById('game-stage') || doc.body;
        if (host) host.appendChild(modal);

        var titleEl = doc.getElementById('leave-modal-title');
        var subEl = doc.getElementById('leave-modal-sub');
        var copyEl = doc.getElementById('leave-modal-copy');
        var conseqEl = doc.getElementById('leave-modal-conseq');
        var liveEl = doc.getElementById('leave-modal-live');
        var stayBtn = doc.getElementById('leave-btn-stay');
        var newTabBtn = doc.getElementById('leave-btn-newtab');
        var confirmBtn = doc.getElementById('leave-btn-confirm');
        var closeBtn = doc.getElementById('leave-btn-close');

        function tellMenuOpen(on) {
            var mod = win.Module;
            if (!mod || typeof mod._ants_menu_open !== 'function') return;
            if (on) {
                if (menuHeld || doc.getElementById('game-menu')) return;
                try { mod._ants_menu_open(1); menuHeld = true; } catch (e) {}
            } else if (menuHeld) {
                menuHeld = false;
                if (!doc.getElementById('game-menu')) {
                    try { mod._ants_menu_open(0); } catch (e) {}
                }
            }
        }

        function modalButtons() {
            return [closeBtn, stayBtn, newTabBtn, confirmBtn].filter(function (b) {
                return b && !b.hidden && !b.disabled;
            });
        }

        function clearHighlight() {
            if (pending && pending.trigger && pending.trigger.classList) {
                pending.trigger.classList.remove('pending-target');
            }
        }

        function closeModal(restoreFocus) {
            clearHighlight();
            pending = null;
            modal.hidden = true;
            tellMenuOpen(false);
            if (restoreFocus && typeof win.focusGame === 'function') win.focusGame();
        }

        function mountToTopLayer() {
            var fsEl = doc.fullscreenElement || doc.webkitFullscreenElement;
            var targetHost = fsEl || doc.getElementById('game-stage') || doc.body;
            if (targetHost && modal.parentNode !== targetHost) targetHost.appendChild(modal);
        }

        function proceedNow(req, dropMatch) {
            confirmedLeave = true;
            if (dropMatch && typeof win.antsLeaveMatch === 'function') win.antsLeaveMatch();
            closeModal(false);
            if (typeof req.onConfirm === 'function') {
                req.onConfirm();
            } else if (req.url) {
                win.location.assign(req.url);
            }
        }

        function requestNavigation(req) {
            var state = readLiveState(win);
            state.targetLabel = req.label || '';
            state.targetUrl = req.url || '';
            state.isAction = !!req.isAction;
            var v = verdict(state);
            if (!v.warn) {
                if (state.matchOver && state.online && !req.isAction && typeof win.antsLeaveToHub === 'function' && req.url === '/') {
                    confirmedLeave = true;
                    win.antsLeaveToHub();
                    return;
                }
                proceedNow(req, false);
                return;
            }
            if (typeof win.releaseLock === 'function') win.releaseLock();
            clearHighlight();
            pending = req;
            if (req.trigger && req.trigger.classList) req.trigger.classList.add('pending-target');
            mountToTopLayer();

            titleEl.textContent = v.title;
            subEl.textContent = v.subtitle;
            copyEl.textContent = '';
            copyEl.appendChild(doc.createTextNode(v.copyPrefix + ' '));
            if (v.copyTarget) {
                var strong = doc.createElement('strong');
                strong.textContent = v.copyTarget;
                copyEl.appendChild(strong);
                copyEl.appendChild(doc.createTextNode(' '));
            }
            copyEl.appendChild(doc.createTextNode(v.copySuffix));
            conseqEl.textContent = v.consequence;
            liveEl.hidden = !v.liveRunning;
            newTabBtn.hidden = !v.allowNewTab;
            confirmBtn.textContent = v.confirmLabel;

            modal.hidden = false;
            tellMenuOpen(true);
            try { stayBtn.focus(); } catch (e) {}
        }

        stayBtn.addEventListener('click', function () { closeModal(true); });
        closeBtn.addEventListener('click', function () { closeModal(true); });
        modal.addEventListener('click', function (e) { if (e.target === modal) closeModal(true); });

        newTabBtn.addEventListener('click', function () {
            if (!pending || !pending.url) return;
            var url = pending.url;
            closeModal(true);
            win.open(url, '_blank', 'noopener,noreferrer');
        });

        confirmBtn.addEventListener('click', function () {
            if (!pending) return;
            var req = pending;
            proceedNow(req, true);
        });

        function stopKey(e) {
            if (e.stopImmediatePropagation) e.stopImmediatePropagation();
            else if (e.stopPropagation) e.stopPropagation();
        }

        win.addEventListener('keydown', function (e) {
            var id = e.code || e.key || '';
            if (modal.hidden) {
                if (id && keptKeys[id]) {
                    if (!e.repeat) {
                        delete keptKeys[id];
                    } else {
                        if (e.preventDefault) e.preventDefault();
                        stopKey(e);
                    }
                }
                return;
            }
            if (e.key === 'Escape') {
                if (id && !e.repeat) keptKeys[id] = true;
                if (e.preventDefault) e.preventDefault();
                stopKey(e);
                if (!e.repeat) closeModal(true);
                return;
            }
            if (e.key === 'Tab') {
                if (id && !e.repeat) keptKeys[id] = true;
                var items = modalButtons();
                if (items.length) {
                    var first = items[0], last = items[items.length - 1];
                    var activeEl = doc.activeElement;
                    if (e.shiftKey && (activeEl === first || items.indexOf(activeEl) < 0)) {
                        if (e.preventDefault) e.preventDefault();
                        try { last.focus(); } catch (err) {}
                    } else if (!e.shiftKey && (activeEl === last || items.indexOf(activeEl) < 0)) {
                        if (e.preventDefault) e.preventDefault();
                        try { first.focus(); } catch (err) {}
                    }
                }
                stopKey(e);
                return;
            }
            var btns = modalButtons();
            if ((e.key === 'Enter' || e.key === ' ') && btns.indexOf(doc.activeElement) !== -1) {
                if (id && !e.repeat) keptKeys[id] = true;
                stopKey(e);
                return;
            }
            if (!MODIFIER_KEY.test(e.key || '')) {
                if (id && !e.repeat) keptKeys[id] = true;
                if (e.preventDefault) e.preventDefault();
                stopKey(e);
            }
        }, true);

        win.addEventListener('keypress', function (e) {
            var id = e.code || e.key || '';
            if (modal.hidden && !(id && keptKeys[id])) return;
            var btns = modalButtons();
            if (!modal.hidden && btns.indexOf(doc.activeElement) === -1 && e.preventDefault) e.preventDefault();
            stopKey(e);
        }, true);

        win.addEventListener('keyup', function (e) {
            var id = e.code || e.key || '';
            if (!(id && keptKeys[id])) return;
            delete keptKeys[id];
            stopKey(e);
        }, true);

        // Intercept clicks on all guarded topnav links/buttons
        var topnav = doc.querySelector('header.topnav');
        if (topnav) {
            topnav.addEventListener('click', function (e) {
                var el = e.target && typeof e.target.closest === 'function' ? e.target.closest('[data-nav-href]') : null;
                if (!el) return;
                // Modified clicks (Ctrl/Cmd/Shift) open in new tab natively without disturbing the match
                if (e.ctrlKey || e.metaKey || e.shiftKey || e.button === 1) return;
                var url = el.getAttribute('data-nav-href');
                if (!url) return;
                e.preventDefault();
                requestNavigation({
                    url: url,
                    label: el.getAttribute('data-nav-label') || (el.textContent || '').trim() || 'Lobby',
                    trigger: el
                });
            });
        }

        // Wrap intentional WASM leave/rematch/replay transitions (including hooks defined after player_leave.js)
        function wrapLeaveHooks() {
            ['antsLeaveToRoom', 'antsLeaveToHub', 'antsReplayLeave'].forEach(function (name) {
                var prev = win[name];
                if (typeof prev === 'function' && !prev.__antsLeaveWrapped) {
                    var wrapped = function () {
                        confirmedLeave = true;
                        return prev.apply(this, arguments);
                    };
                    wrapped.__antsLeaveWrapped = true;
                    win[name] = wrapped;
                }
            });
        }
        wrapLeaveHooks();
        if (typeof doc.addEventListener === 'function') doc.addEventListener('DOMContentLoaded', wrapLeaveHooks);
        if (typeof win.setTimeout === 'function') win.setTimeout(wrapLeaveHooks, 0);

        var quietTimer = null;
        var quietCtx = null;

        function audioContext() {
            try {
                return (win.Module && win.Module.SDL2 && win.Module.SDL2.audioContext) || null;
            } catch (e) {
                return null;
            }
        }

        function clearQuietResume() {
            if (quietTimer !== null) {
                if (typeof win.clearTimeout === 'function') {
                    try { win.clearTimeout(quietTimer); } catch (e) {}
                }
                quietTimer = null;
            }
            quietCtx = null;
        }

        function resumeAfterDialog() {
            var ctx = quietCtx;
            quietTimer = null;
            quietCtx = null;
            if (!ctx || ctx.state === 'running' || ctx.state === 'closed' || typeof ctx.resume !== 'function') return;
            try {
                var go = ctx.resume();
                if (go && typeof go.catch === 'function') go.catch(function () {});
            } catch (e) {}
        }

        function silenceForUnloadDialog() {
            var ctx = audioContext();
            if (!ctx || ctx.state === 'closed') {
                clearQuietResume();
                return;
            }
            var paused = false;
            if (ctx.state === 'running' && typeof ctx.suspend === 'function') {
                try {
                    var stop = ctx.suspend();
                    paused = true;
                    if (stop && typeof stop.catch === 'function') stop.catch(function () {});
                } catch (e) {
                    paused = false;
                }
            } else if (ctx === quietCtx) {
                paused = true;
            }
            if (!paused) {
                clearQuietResume();
                return;
            }
            if (quietTimer !== null) {
                if (typeof win.clearTimeout === 'function') {
                    try { win.clearTimeout(quietTimer); } catch (e) {}
                }
                quietTimer = null;
            }
            quietCtx = ctx;
            if (typeof win.setTimeout === 'function') {
                var timer = win.setTimeout(resumeAfterDialog, 150);
                if (quietCtx === ctx) quietTimer = timer;
            }
        }

        // Accidental close / refresh / back-button guard (NEVER calls _ants_leave_match() so rejoin key survives!)
        win.addEventListener('beforeunload', function (e) {
            if (confirmedLeave) return;
            var state = readLiveState(win);
            var v = verdict(state);
            if (!v.warn) return;
            silenceForUnloadDialog();
            e.preventDefault();
            e.returnValue = '';
            return '';
        });

        win.addEventListener('pagehide', clearQuietResume);

        var controller = {
            requestNavigation: requestNavigation,
            disarm: function () { confirmedLeave = true; },
            isOpen: function () { return !modal.hidden; }
        };
        win.antsPlayerLeave = controller;
        return controller;
    }

    return { LEAVE_KIND: LEAVE_KIND, verdict: verdict, start: start };
});
