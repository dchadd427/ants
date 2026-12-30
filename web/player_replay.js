/* ==========================================================================
   Ants & Uncles — Web Player Replay & Live Spectator Controller
   Public script (export/allowlist.txt). Loaded after player_leave.js, then
   triggers window.antsStartDataDownload() once replay hooks are wired.
   ========================================================================== */

(function () {
    'use strict';
    if (!ANTS_REPLAY_MODE) {
        if (typeof window.antsStartDataDownload === 'function') window.antsStartDataDownload();
        return;
    }

    var R = window.AntsReplay;
    var $ = function (id) { return document.getElementById(id); };
    var STATE = { playing: 2, paused: 3, jumping: 4, ended: 5, cut: 6, failed: 7 };
    var VALUE = { state: 0, turn: 1, total: 2, speed: 3, jump: 4, failure: 5, target: 6, live: 7, limit: 8, complete: 9, camera: 10, taken: 11, follow: 12, lock: 13, vision: 14 };
    var DO = { toggle: 0, paused: 1, speed: 2, seek: 3, again: 4, extend: 5, liveOver: 6, camera: 7, follow: 8, lock: 9, vision: 10 };
    var FAIL = { unreadable: 1, older: 2, newer: 3, nomap: 4, diverged: 5 };
    var TPS = 20;

    var FILE = ANTS_REPLAY_FILE;
    var LIVE_ID = ANTS_LIVE_ID;
    var OWN = ANTS_OWN_MODE ? R.ownPageOf(window, {
        say: function (text) { say(text); },
        infoOf: function (bytes) { return window.AntsMapFiles ? window.AntsMapFiles.infoOfReplay(bytes) : null; }
    }) : null;

    var info = null;
    var shown = null;
    var liveOn = ANTS_LIVE_MODE && !!LIVE_ID;
    var atNow = false;
    var waitingNow = false;
    var feedFailed = false;
    var liveInfo = null, liveInfoAt = 0;
    var nextFeedAt = 0, limitSeen = -1, limitMovedAt = 0;
    var startingNow = false;
    var overNote = '';
    var overFile = '', overEntry = null;
    var latest = null, applied = null;
    var overToSend = false;
    var headPending = false;
    var startSeek = ANTS_LIVE_MODE;
    var lastKey = '';

    var cam = R.cameraControl({
        doc: document,
        storage: (function () { try { return window.localStorage; } catch (e) { return null; } })(),
        get: get, command: command, VALUE: VALUE, DO: DO, setTimeout: setTimeout
    });
    var camLock = R.lockControl({
        doc: document,
        storage: (function () { try { return window.localStorage; } catch (e) { return null; } })(),
        get: get, command: command, VALUE: VALUE, DO: DO,
        onToggle: function (locked) {
            if (locked && typeof releaseLock === 'function') releaseLock();
            say(locked ? 'Auto-Follow locked — cursor free for dual monitors' : 'Auto-Follow unlocked');
        }
    });
    window.antsReplayCameraLocked = function () { return isReadyToPlay && get(VALUE.lock) === 1; };
    window.antsReplayEdgeGuarded = function () { return isReadyToPlay && (get(VALUE.lock) === 1 || get(VALUE.camera) === 1); };
    var rew = R.rewindControl({
        doc: document,
        turn: function () { return get(VALUE.state) === STATE.jumping ? get(VALUE.target) : get(VALUE.turn); },
        seek: function (seconds) { seek(seconds); }
    });

    var dragging = false, dragTurn = 0, idleTimer = 0, toastTimer = 0, jumpSince = 0, wokeState = -1;
    var zone = R.barZone({
        setTimeout: function (f, ms) { return window.setTimeout(f, ms); },
        clearTimeout: function (t) { window.clearTimeout(t); },
        zone: function () { var c = $('canvas'), r = c.getBoundingClientRect(); return r.width ? { left: r.left, right: r.right, bottom: r.bottom, height: r.height, rows: (function () { try { var n = Module._ants_probe(41); return n > 0 ? n : c.height; } catch (e) { return c.height; } })() } : null; },
        bar: function () { var a = $('rbar').getBoundingClientRect(), t = $('b-tab').getBoundingClientRect(), h = $('b-handle').hidden ? null : $('b-handle').getBoundingClientRect(); return { left: Math.min(a.left, t.left, h ? h.left : a.left), right: Math.max(a.right, t.right, h ? h.right : a.right), top: Math.min(a.top, t.top, h ? h.top : a.top), bottom: Math.max(a.bottom, t.bottom, h ? h.bottom : a.bottom) }; },
        busy: function () { return dragging || !$('picpop').hidden; },
        change: function (m) { applyZone(m); }
    });

    var ICON = {
        play: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M6 3.5v17l14-8.5z"/></svg>',
        pause: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M5.5 3.5h5v17h-5zM13.5 3.5h5v17h-5z"/></svg>',
        again: '<svg viewBox="0 0 24 24" aria-hidden="true"><path d="M12 3.5a8.5 8.5 0 1 0 8.2 10.7l-2.6-.7A5.9 5.9 0 1 1 12 6.1c1.6 0 3 .6 4.1 1.6L13 10.8h8V2.8l-2.8 2.8A8.5 8.5 0 0 0 12 3.5z"/></svg>'
    };

    function get(what) {
        try { return Module._ants_replay_get ? Module._ants_replay_get(what) : -1; } catch (e) { return -1; }
    }
    function command(what, value) {
        try { if (Module._ants_replay_do) Module._ants_replay_do(what, value || 0); } catch (e) {}
    }
    function el(tag, className, text) {
        var node = document.createElement(tag);
        if (className) node.className = className;
        if (text !== undefined) node.textContent = text;
        return node;
    }
    function say(text) {
        var toast = $('toast');
        if (!toast) return;
        toast.textContent = text;
        toast.hidden = false;
        clearTimeout(toastTimer);
        toastTimer = setTimeout(function () { toast.hidden = true; }, 2400);
    }
    function pageVersion() {
        var text = ($('game-version') || {}).textContent || '';
        return text.indexOf('@') === -1 && text ? text : (info && info.version ? 'v' + info.version : 'this version');
    }

    function lengthSeconds() { return info && info.turns ? Math.floor(info.turns / TPS) : 0; }
    function headLength() { return info && info.turns ? lengthSeconds() : (!headPending && isReadyToPlay && get(VALUE.complete) === 1 ? Math.floor(get(VALUE.total) / TPS) : 0); }

    function syncFollowUi(curFollow) {
        function press(button, active) {
            button.setAttribute('aria-pressed', String(active));
            button.classList.toggle('is-focused', active);
        }
        [].forEach.call(document.querySelectorAll('#r-meta .chip[data-seat]'), function (chip) {
            var seat = Number(chip.dataset.seat);
            press(chip, seat === curFollow);
        });
        var all = document.querySelector('#r-meta .focus-all');
        if (all) press(all, curFollow === -1);
    }

    function hasVisionFog() { return !!(info && info.fog === true); }

    function syncVisionNames() {
        var colors = ['Green', 'Red', 'Blue', 'Black'];
        var roster = info ? info.roster : 0;
        var fog = hasVisionFog();
        var bar = $('vision-bar');
        if (bar) bar.hidden = !fog;
        [].forEach.call(document.querySelectorAll('#vision-bar button'), function (btn) {
            var seat = Number(btn.dataset.v);
            if (seat < 0) return;
            btn.hidden = !fog || !(roster & (1 << seat));
            var name = info && info.names && info.names[seat] || colors[seat];
            btn.querySelector('.vision-name').textContent = name;
            btn.title = 'Solo Vision: ' + name + ' (Shift+' + (seat + 1) + ')';
        });
    }

    function setHeader() {
        syncVisionNames();
        populateHeader();
        var meta = $('r-meta');
        if (shown !== 'over' && meta && meta.querySelector('.chip[data-seat]')) {
            var all = el('button', 'focus-all', 'All');
            all.type = 'button';
            all.dataset.f = '-1';
            all.setAttribute('aria-pressed', 'true');
            all.title = 'Follow all players (key 0)';
            meta.appendChild(all);
        }
        syncFollowUi(isReadyToPlay ? get(VALUE.follow) : -1);
    }

    function populateHeader() {
        if (OWN) { OWN.header(info, headLength(), !!(info && info.turns && !info.over)); return; }
        var title = $('r-title'), meta = $('r-meta');
        if (!title || !meta) return;
        title.textContent = '';
        meta.textContent = '';
        var file = shown === 'over' ? overFile : FILE;
        if (!file && (!LIVE_ID || shown === 'notlive' || shown === 'short')) { title.textContent = 'A match to watch'; return; }
        var map = shown === 'over' && overEntry && overEntry.map ? overEntry.map : info && info.map ? info.map : file ? (/^ants-([A-Za-z0-9_]+)-/.exec(file) || [])[1] || '' : R.liveMap(LIVE_ID);
        title.appendChild(document.createTextNode(R.mapTitle(map) || 'A match to watch'));
        var small = el('small');
        if (!file) {
            if (liveOn) { small.appendChild(el('span', 'pill lv', 'Live')); small.appendChild(document.createTextNode(' ')); }
            small.appendChild(document.createTextNode(R.startedText(R.startedOf(LIVE_ID), new Date())));
        } else {
            var when = AntsTime.whenText(R.endedOf(file), new Date());
            var parts = [];
            if (when) parts.push(when);
            var seconds = shown === 'over' ? (overEntry ? overEntry.seconds : 0) : headLength();
            if (seconds) parts.push(R.lengthText(seconds));
            small.appendChild(document.createTextNode(parts.join(' · ')));
            if (shown !== 'over' && info && info.turns && !info.over) {
                small.appendChild(document.createTextNode(' '));
                small.appendChild(el('span', 'pill cut', 'Cut short'));
            }
        }
        title.appendChild(small);
        if (shown === 'over') { if (overEntry) meta.appendChild(R.chipsOf(document, overEntry.players)); }
        else if (info && typeof info.roster === 'number') meta.appendChild(R.chipsOf(document, R.playersOf(info.roster, info.names)));
        if (file) [].forEach.call(document.querySelectorAll('[data-dl]'), function (a) {
            a.setAttribute('href', '/replays/' + encodeURIComponent(file));
            a.setAttribute('download', file);
        });
    }

    function liveClasses() {
        document.body.classList.toggle('live', liveOn);
        $('rbar').classList.toggle('islive', liveOn);
        document.body.classList.toggle('nodl', ANTS_LIVE_MODE && !FILE && shown !== 'over');
    }

    function card(kind, why) {
        var title, body = $('rm-body');
        liveOn = false;
        stopFeed();
        liveClasses();
        body.textContent = '';
        var paragraph = function (parts, className) {
            var p = el('p', className);
            parts.forEach(function (part) { p.appendChild(typeof part === 'string' ? document.createTextNode(part) : part); });
            body.appendChild(p);
        };
        var bold = function (text) { return el('b', '', text); };
        var buttons = el('div', 'rm-btns');
        var download = function () {
            var a = el('a', 'btn', 'Download the file');
            a.href = '/replays/' + encodeURIComponent(FILE);
            a.setAttribute('download', FILE);
            buttons.appendChild(a);
        };
        var all = function () {
            var a = el('a', 'btn', '‹ All matches');
            a.href = '/?view=history';
            if (ANTS_EMBED) a.addEventListener('click', function (ev) {
                ev.preventDefault();
                window.antsReplayLeave();
            });
            buttons.appendChild(a);
        };
        var made = info && info.game ? info.game : 'a version of the game';
        var plan = OWN ? OWN.card(kind, { made: made, version: pageVersion(), map: info && info.map ? info.map : OWN.map(), why: why }) : null;
        if (plan) { title = plan.title; plan.body.forEach(function (node) { body.appendChild(node); }); plan.buttons.forEach(function (node) { buttons.appendChild(node); }); } else if (kind === 'older') {
            title = 'Recorded by an older version';
            paragraph(['This match was played on ', bold(made), '. The rules of the game have changed since, and a replay only plays on a version with the same rules, so this version (', bold(pageVersion()), ') can’t show it.']);
            paragraph(['You can still download the file.'], 'rm-sub');
            download(); all();
        } else if (kind === 'newer') {
            title = 'Recorded by a newer version';
            paragraph(['This match was played on ', bold(made), ', and this page is ', bold(pageVersion()), '. Load the page again to get the newer version.']);
            var again = el('a', 'btn', 'Load the page again');
            again.href = '#';
            again.addEventListener('click', function (ev) { ev.preventDefault(); window.location.reload(); });
            buttons.appendChild(again);
            all();
        } else if (kind === 'gone') {
            title = 'That replay is gone';
            paragraph(['Matches are kept for up to 90 days. This one is older than that, or it was taken away.']);
            all();
        } else if (kind === 'over') {
            title = 'This match is over';
            paragraph(['The match you were watching has ended. It is kept in the list for up to 90 days, and you can watch all of it.']);
            var watch = el('a', 'btn', 'Watch the replay');
            watch.href = '/play?replay=' + encodeURIComponent(why);
            if (ANTS_EMBED) watch.addEventListener('click', function (ev) {
                ev.preventDefault();
                window.parent.postMessage({ ants: 'watch-replay', file: why }, '*');
            });
            buttons.appendChild(watch);
            all();
        } else if (kind === 'short') {
            title = 'Too short to keep';
            paragraph(['It ended within its first 30 seconds, and a match that short is not kept, so there is no replay. The matches that are being played now are listed on the front page.']);
            all();
        } else if (kind === 'notlive') {
            title = 'That match isn’t live';
            paragraph(['It has ended without being kept (a match that ran 30 seconds or more is kept for up to 90 days), or the link is not right. The matches that are being played now are listed on the front page.']);
            all();
        } else {
            title = 'This replay can’t be played here';
            paragraph(['The match could not be set up on this page.']);
            if (why) paragraph([why.charAt(0).toUpperCase() + why.slice(1) + (/[.!?]$/.test(why) ? '' : '.')], 'rm-why');
            if (FILE) { paragraph(['You can still download the file.'], 'rm-sub'); download(); }
            all();
        }
        body.appendChild(buttons);
        $('rm-title').textContent = title;
        $('rm').hidden = false;
        if (zone.mode() === 'hidden') zone.open();
        shown = kind;
        $('rbar').hidden = true;
        $('splash-overlay').classList.add('quiet');
        if (kind === 'over') overFile = why;
        liveClasses();
        setHeader();
        if (kind === 'over') overHeader(2);
    }

    function overHeader(tries) {
        var done = function (found) {
            if (shown !== 'over') return;
            if (found) { overEntry = found; setHeader(); }
            else if (tries > 1) setTimeout(function () { overHeader(tries - 1); }, 4000);
        };
        try { if (antsSite.replayEntry) antsSite.replayEntry(overFile, done); } catch (e) {}
    }

    function cardFor(failure, text) {
        if (failure === FAIL.older) card('older');
        else if (failure === FAIL.newer) card('newer');
        else card(OWN && failure === FAIL.nomap && OWN.lacks(text) ? 'nomap' : 'cant', text);
    }

    function ticks(total) {
        var h = '', step = total > 540 ? 60 : 30;
        for (var s = step; s < total; s += step) h += '<i class="tick' + (s % 300 === 0 ? ' m5' : '') + '" style="left:' + (100 * s / total) + '%"></i>';
        $('tl-ticks').innerHTML = h; // numbers only
    }

    function paint(seconds, total, limit) {
        var p = total > 0 ? Math.min(1, seconds / total) * 100 : 0;
        $('tl-fill').style.width = p + '%';
        $('tl-thumb').style.left = p + '%';
        if (window.antsReplayCurve) window.antsReplayCurve.played(p);
        $('t-now').textContent = R.lengthText(seconds);
        $('t-all').textContent = liveOn ? (atNow ? '' : '/ ' + R.lengthText(limit)) : '/ ' + R.lengthText(total);
        var tl = $('tl');
        tl.setAttribute('aria-valuenow', String(Math.floor(seconds)));
        tl.setAttribute('aria-valuemax', String(total));
        tl.setAttribute('aria-valuetext', R.lengthText(seconds) + (liveOn ? (atNow ? ', live' : ' of ' + R.lengthText(total) + ' so far') : ' of ' + R.lengthText(total)));
    }

    function limitTurn() {
        var limit = get(VALUE.limit);
        return limit >= 0 ? limit : get(VALUE.total);
    }

    var ticked = -1;
    function tick() {
        var ready = isReadyToPlay && get(VALUE.state) !== -1;
        if (ready) sync();
        cam.look(ready);
        camLock.look(ready);
        var state = ready ? get(VALUE.state) : 0;
        var total = ready ? Math.floor(get(VALUE.total) / TPS) : lengthSeconds();
        if (ready && state === STATE.failed && !shown) { cardFor(get(VALUE.failure), info && info.text); return; }
        if (shown) return;
        if (liveOn && ready && get(VALUE.live) === 0) endLive();
        if (liveOn && ready && startSeek) {
            startSeek = false;
            if (limitTurn() - get(VALUE.turn) >= R.AT_LIVE * TPS) command(DO.seek, limitTurn());
        }
        if (headPending && ready && get(VALUE.complete) === 1) { headPending = false; setHeader(); }
        if (total !== ticked) { ticked = total; ticks(total || 1); }
        var turn = ready ? get(VALUE.turn) : 0;
        var jumping = state === STATE.jumping;
        var seconds = dragging ? dragTurn / TPS : jumping ? get(VALUE.target) / TPS : turn / TPS;
        var speed = ready ? get(VALUE.speed) : 100;
        var done = state === STATE.ended || state === STATE.cut;
        var playing = state === STATE.playing;
        var limit = ready ? limitTurn() / TPS : total;
        var gap = Math.max(0, limit - seconds);
        if (liveOn) atNow = R.atLive(atNow, gap, playing && !dragging);
        var sinceMs = Date.now() - liveInfoAt, limitNow = ready ? limitTurn() : 0;
        if (limitNow !== limitSeen) { limitSeen = limitNow; limitMovedAt = Date.now(); }
        startingNow = liveOn && ready && limitNow <= 0;
        var stalled = liveOn && !startingNow && playing && !dragging && gap < 0.5 && !feedFailed && Date.now() - limitMovedAt > R.STALL_MS;
        waitingNow = liveOn && !startingNow && playing && gap < 0.5 && (feedFailed || stalled);
        var waitS = stalled ? Math.max(0, (nextFeedAt - Date.now()) / 1000) : undefined;
        var behindS = liveOn ? R.liveBehind(liveInfo, sinceMs, seconds * TPS) : null;
        var fogOn = hasVisionFog();
        var visionSeat = ready && fogOn ? get(VALUE.vision) : -1;
        var key = [ready, state, speed, fogOn, visionSeat, Math.floor(seconds * 4), total, jumping ? get(VALUE.jump) : '', dragging, liveOn, atNow, waitingNow, feedFailed, Math.floor(limit), overNote, startingNow, startingNow ? Math.floor(sinceMs / 500) : '', Math.floor(behindS === null ? -1 : behindS), waitS === undefined ? '' : Math.ceil(waitS)].join('|');
        if (key === lastKey) return;
        lastKey = key;
        paint(seconds, total, limit);
        var running = playing && !(waitingNow && feedFailed);
        $('b-play').innerHTML = done ? ICON.again + '<span class="lbl">Watch again</span>' : running ? ICON.pause : ICON.play;
        $('b-play').setAttribute('aria-label', done ? 'Watch again' : running ? 'Pause' : 'Play');
        $('rtag').classList.toggle('lv', liveOn);
        $('rtag-b').textContent = liveOn ? 'LIVE' : 'REPLAY';
        $('rtag-s').textContent = liveOn
            ? R.liveTag({ gap: gap, at: atNow, paused: state === STATE.paused, waiting: waitingNow, starting: startingNow, wait: waitS, behind: behindS === null ? undefined : behindS, delay: liveInfo ? liveInfo.delay / TPS : 0, speed: R.speedText(speed) })
            : state === STATE.paused ? 'Paused' : R.speedText(speed);
        $('rtag').hidden = !ready || done;
        var note = state === STATE.cut ? 'The recording ends here. The match was left or closed before it ended.'
            : liveOn && feedFailed ? 'The live feed stopped. Trying again…'
            : liveOn && waitingNow ? 'Waiting for the next part…'
            : overNote === 'kept' ? 'The match is over. It is now in the list as a replay.'
            : overNote === 'plain' ? 'The match is over.' : '';
        $('endnote').hidden = !note;
        if (note) $('endnote').textContent = note;
        $('standby').hidden = !startingNow;
        if (startingNow) {
            var standby = R.standbyOf(liveInfo, sinceMs);
            $('standby-t').textContent = standby.title;
            $('standby-s').textContent = standby.line;
            $('standby-f').style.width = Math.round(standby.fill * 100) + '%';
        }
        $('livenow').hidden = !(liveOn && atNow);
        $('b-live').hidden = !(liveOn && !atNow);
        rew.show(!liveOn);
        [].forEach.call($('speed').querySelectorAll('button'), function (b) {
            b.setAttribute('aria-checked', String(Math.round(parseFloat(b.dataset.s) * 100) === speed));
        });
        syncFollowUi(ready ? get(VALUE.follow) : -1);
        if (visionBar) {
            visionBar.hidden = !fogOn;
            visionBar.dataset.solo = fogOn && visionSeat >= 0 ? String(visionSeat) : '';
            [].forEach.call(visionBar.querySelectorAll('button[data-v]'), function (btn) {
                btn.setAttribute('aria-checked', String(Number(btn.dataset.v) === visionSeat));
            });
        }
        $('rbar').style.opacity = ready ? '' : '.55';
        $('rbar').style.pointerEvents = ready ? '' : 'none';
        if (jumping) {
            if (!jumpSince) jumpSince = Date.now();
            if (Date.now() - jumpSince > 300 && !$('veil').dataset.on) { $('veil').dataset.on = '1'; $('veil').hidden = false; }
            if (!$('veil').hidden) {
                $('veil-t').textContent = 'Jumping to ' + R.lengthText(get(VALUE.target) / TPS) + '…';
                $('veil-f').style.width = Math.max(0, Math.min(100, get(VALUE.jump))) + '%';
            }
        } else {
            jumpSince = 0;
            delete $('veil').dataset.on;
            $('veil').hidden = true;
        }
        var st = get(VALUE.state);
        if (st !== wokeState) { wokeState = st; wake(); }
    }

    function toggle() {
        var state = get(VALUE.state);
        if (state === STATE.ended || state === STATE.cut) { overNote = ''; command(DO.again); }
        else if (waitingNow && feedFailed) return;
        else if (state === STATE.playing || state === STATE.paused) command(DO.toggle);
        lastKey = '';
        tick();
    }

    function seek(seconds) {
        var total = get(VALUE.total);
        var turn = Math.max(0, Math.min(total, Math.round(seconds * TPS)));
        overNote = '';
        atNow = false;
        command(DO.seek, turn);
        lastKey = '';
        tick();
    }

    function turnAt(ev) {
        var r = $('rail').getBoundingClientRect();
        if (ev.pointerType === 'touch' && isLocked() && ev.clientX <= r.left) return -1;
        var turn = Math.round(get(VALUE.total) * Math.max(0, Math.min(1, (ev.clientX - r.left) / Math.max(1, r.width))));
        return liveOn ? Math.min(turn, limitTurn()) : turn;
    }

    function jumpToLive() {
        if (!liveOn || shown) return;
        if (get(VALUE.state) === STATE.paused) command(DO.toggle);
        seek(limitTurn() / TPS);
    }

    var EDGE_SWIPE = 24, BAR_SWIPE = 36;
    var touchSeen = false, noteShown = false, noteTimer = 0, swiped = -1;

    // Embedded players have no header. Keep the same controls in their playback bar.
    var controls = $('view-controls');
    if (controls && ANTS_EMBED) $('rbar').appendChild(controls);
    var controlsHome = controls && controls.parentNode;
    window.antsReplayPlaceBar = function () {
        var bar = $('rbar');
        var over = isFullscreen(), home = over ? (isLocked() ? boxElement : stageElement) : null;
        cam.fullscreen(over);
        if (dragging && bar.parentNode !== home) return;
        if (over && bar.parentNode !== home) {
            home.appendChild(bar);
            if (controls) bar.appendChild(controls);
            bar.classList.add('over');
            wake();
        } else if (!over && (bar.parentNode === stageElement || bar.parentNode === boxElement)) {
            stageElement.parentNode.insertBefore(bar, stageElement.nextSibling);
            if (controlsHome) controlsHome.appendChild(controls);
            bar.classList.remove('over');
            bar.classList.remove('idle');
            zone.settle(); wake(); }
    };

    function syncEdge() {
        var bar = $('rbar');
        var gone = bar.classList.contains('over') && zone.mode() === 'hidden';
        $('redge').hidden = !(touchSeen && bar.classList.contains('over') && bar.classList.contains('idle') && !gone);
        $('b-handle').hidden = zone.mode() !== 'hidden';
    }

    function applyZone(m) {
        var bar = $('rbar'), fromHandle = document.activeElement === $('b-handle');
        bar.classList.toggle('gone', m === 'hidden');
        document.body.classList.toggle('replay-clear', m === 'hidden');
        // Recompute both the CSS box and the WebGL backing size before the next frame.
        layoutBox(true);
        $('b-tab').setAttribute('aria-expanded', m === 'hidden' ? 'false' : 'true'); if (m !== 'hidden' && fromHandle) $('b-tab').focus();
        syncEdge();
        if (m === 'hidden') {
            clearTimeout(idleTimer);
            barLock.hideMark();
            if (bar.contains(document.activeElement)) $('b-handle').focus();
            if (touchSeen && !noteShown) { noteShown = true; $('rnote').textContent = 'Tap the handle, or swipe it up, to bring the bar back'; $('rnote').hidden = false; clearTimeout(noteTimer); noteTimer = setTimeout(function () { $('rnote').hidden = true; }, 3000); }       // (a finger is told once how to bring it back)
        } else {
            wake();
        }
    }

    function showBar(focus) { var from = document.activeElement === $('b-handle'); zone.open(); if (focus || from) $('b-tab').focus(); }
    function toggleBar() { if (zone.mode() === 'hidden') showBar(false); else zone.hide(); }
    function wake() {
        var bar = $('rbar');
        if (bar.classList.contains('over') && zone.mode() === 'hidden') { syncEdge(); return; }
        bar.classList.remove('idle');
        clearTimeout(idleTimer);
        clearTimeout(noteTimer);
        $('rnote').hidden = true;
        swiped = -1;
        if (bar.classList.contains('over') && zone.mode() === 'open' && get(VALUE.state) === STATE.playing) idleTimer = setTimeout(hideBar, 3000);
        syncEdge();
    }
    function hideBar() {
        var bar = $('rbar');
        if (!bar.classList.contains('over') || zone.mode() !== 'open') return;
        clearTimeout(idleTimer);
        if (dragging || !$('picpop').hidden) { idleTimer = setTimeout(hideBar, 1000); return; }
        bar.classList.add('idle');
        barLock.hideMark();
        syncEdge();
        if (touchSeen && !noteShown) {
            noteShown = true;
            $('rnote').textContent = 'Swipe up from the bottom edge to bring the bar back';
            $('rnote').hidden = false;
            clearTimeout(noteTimer);
            noteTimer = setTimeout(function () { $('rnote').hidden = true; }, 3000);
        }
    }

    window.antsReplayReport = function (report) {
        if (!report || typeof report !== 'object') return;
        info = Object.assign({}, report, { fog: typeof report.fog === 'boolean' ? report.fog : undefined });
        headPending = false;
        lastKey = '';
        setHeader();
        if (report.failure) cardFor(report.failure, report.text);
    };

    window.antsReplayLeave = function () {
        if (window.antsPlayerLeave) window.antsPlayerLeave.disarm();
        if (ANTS_EMBED && window.parent !== window) {
            try { window.parent.postMessage({ ants: 'replay-leave' }, '*'); } catch (e) {}
            return;
        }
        window.location.assign('/?view=history');
    };

    $('b-play').addEventListener('click', toggle);
    $('b-live').addEventListener('click', jumpToLive);
    rew.wire(function () { lastKey = ''; tick(); });
    cam.wire(function () { lastKey = ''; tick(); });
    camLock.wire(function () { lastKey = ''; tick(); });
    $('speed').addEventListener('click', function (ev) {
        var b = ev.target.closest('button');
        if (b) { command(DO.speed, Math.round(parseFloat(b.dataset.s) * 100)); lastKey = ''; tick(); }
    });

    // COPY_LINK_BEGIN
    function copyAddress() { return window.location.origin + (FILE ? '/play?replay=' + encodeURIComponent(FILE) : '/play?spectate=' + encodeURIComponent(LIVE_ID || '')); }
    function copyPhone() { try { return !!window.matchMedia && window.matchMedia('(max-width: 700px), (max-height: 500px)').matches; } catch (e) { return false; } }
    function copyByHand(url) { antsQuietly(function () { return window.prompt('Copy the link to this match:', url); }); }
    function copyField(url) {
        var box = document.createElement('input'), copied = false;
        box.value = url; box.setAttribute('readonly', ''); box.style.position = 'fixed'; box.style.opacity = '0';
        document.body.appendChild(box);
        try { box.select(); copied = document.execCommand('copy') === true; } catch (e) { copied = false; }
        document.body.removeChild(box);
        return copied;
    }
    function copyLink() {
        var url = copyAddress();
        var done = function () { say('Copied!'); };
        var oldWay = function () { if (copyField(url)) done(); else copyByHand(url); };
        var copyIt = function () {
            try { if (navigator.clipboard && navigator.clipboard.writeText) { navigator.clipboard.writeText(url).then(done, oldWay); return; } } catch (e) { /* the old way */ }
            oldWay();
        };
        if (copyPhone() && typeof navigator.share === 'function') {
            try {
                var sheet = navigator.share({ url: url });
                if (sheet && sheet.catch) sheet.catch(function (e) { if (!e || e.name !== 'AbortError') copyIt(); });
                return;
            } catch (e) { /* no share sheet: copy it */ }
        }
        copyIt();
    }
    $('copy-btn').addEventListener('click', copyLink);
    // COPY_LINK_END

    $('b-full').addEventListener('click', enterFullscreen);
    $('b-fsx').addEventListener('click', function () { $('fullscreen-btn').click(); });

    // PICTURE_POPOVER_BEGIN
    var picWrap = $('picwrap'), picBtn = $('picbtn'), picPop = $('picpop');
    function picOpen() { return !picPop.hidden; }
    function picShow(open, focusBack) {
        picPop.hidden = !open;
        picBtn.setAttribute('aria-expanded', open ? 'true' : 'false');
        if (!open && focusBack) picBtn.focus();
        wake();
    }
    picBtn.addEventListener('click', function () { picShow(!picOpen(), false); });
    document.addEventListener('click', function (ev) { if (picOpen() && !picWrap.contains(ev.target)) picShow(false, false); });
    picWrap.addEventListener('focusout', function (ev) { if (picOpen() && ev.relatedTarget && !picWrap.contains(ev.relatedTarget)) picShow(false, false); });
    picWrap.addEventListener('keydown', function (ev) {
        if ((ev.key !== 'Enter' && ev.key !== ' ') || !ev.target || ev.target.tagName !== 'BUTTON') return;
        ev.preventDefault();
        if (!ev.repeat) ev.target.click();
    });
    picWrap.addEventListener('keyup', function (ev) { if (ev.key === ' ') ev.preventDefault(); });
    window.addEventListener('keydown', function (ev) {
        if (ev.key !== 'Escape' || !picOpen()) return;
        ev.preventDefault();
        ev.stopImmediatePropagation();
        picShow(false, true);
    }, true);
    // PICTURE_POPOVER_END

    var tl = $('tl');
    tl.addEventListener('pointerdown', function (ev) {
        if (!isReadyToPlay || shown) return;
        if (ev.pointerType === 'touch') releaseLock();
        if ((dragTurn = turnAt(ev)) < 0) return;
        dragging = true;
        try { tl.setPointerCapture(ev.pointerId); } catch (e) {}
        lastKey = '';
        tick();
    });
    tl.addEventListener('pointermove', function (ev) { if (dragging && turnAt(ev) >= 0) { dragTurn = turnAt(ev); lastKey = ''; tick(); } });
    tl.addEventListener('pointerup', function (ev) {
        if (!dragging) return;
        dragging = false;
        if (turnAt(ev) >= 0) seek(turnAt(ev) / TPS);
        window.antsReplayPlaceBar();
        wake();
    });
    tl.addEventListener('pointercancel', function () { dragging = false; lastKey = ''; window.antsReplayPlaceBar(); });
    tl.addEventListener('keydown', function (ev) {
        var now = get(VALUE.turn) / TPS, total = get(VALUE.total) / TPS;
        var to = ev.key === 'ArrowRight' ? now + 10 : ev.key === 'ArrowLeft' ? now - 10 : ev.key === 'Home' ? 0 : ev.key === 'End' ? total : null;
        if (to === null) return;
        ev.preventDefault();
        seek(to);
    });

    window.addEventListener('keydown', function (ev) {
        var barKey = (ev.key === 'b' || ev.key === 'B' || ev.code === 'KeyB') && $('rbar').classList.contains('over');
        var hideKey = ev.key === 'h' || ev.key === 'H';
        if ((hideKey || barKey) && !shown && !dragging && !ev.isComposing && !(ev.target && ev.target.isContentEditable) && !ev.ctrlKey && !ev.altKey && !ev.metaKey && !/^(INPUT|TEXTAREA|SELECT)$/.test((ev.target && ev.target.tagName) || '') && !document.querySelector('[role="dialog"]:not([hidden]), [role="alertdialog"]:not([hidden])') && $('picpop').hidden) {
            ev.preventDefault(); ev.stopImmediatePropagation(); if (!ev.repeat) toggleBar(); return;
        }
        wake();
        if (!shown && isReadyToPlay && !ev.ctrlKey && !ev.altKey && !ev.metaKey &&
            !/^(INPUT|TEXTAREA|SELECT)$/.test((ev.target && ev.target.tagName) || '')) {
            var roster = info ? info.roster : 0;
            if (hasVisionFog()) {
                if (ev.shiftKey) {
                    var digit = /^(?:Digit|Numpad)[0-4]$/.test(ev.code || '') ? Number(ev.code.slice(-1)) :
                        /^[0-4]$/.test(ev.key) ? Number(ev.key) : [')', '!', '@', '#', '$'].indexOf(ev.key);
                    if (digit >= 0) {
                        if (digit === 0 || (roster & (1 << (digit - 1)))) {
                            ev.preventDefault();
                            ev.stopImmediatePropagation();
                            if (!ev.repeat) selectVision(digit - 1);
                        }
                        return;
                    }
                }
                if (ev.key === 'v' || ev.key === 'V') {
                    ev.preventDefault();
                    ev.stopImmediatePropagation();
                    if (!ev.repeat) {
                        var curV = get(VALUE.vision), curF = get(VALUE.follow);
                        var target = curF >= 0 && curF !== curV ? curF : -1;
                        if (curV < 0 && curF < 0) {
                            for (var seat = 0; seat < 4; seat++) {
                                if (roster & (1 << seat)) { target = seat; break; }
                            }
                        }
                        setVision(target);
                    }
                    return;
                }
            }
            if (/^(BUTTON|A|SUMMARY)$/.test((ev.target && ev.target.tagName) || '')) return;
            if (ev.key === ' ') {
                ev.preventDefault();
                ev.stopImmediatePropagation();
                toggle();
            } else if (!ev.shiftKey && ev.key >= '1' && ev.key <= '4') {
                command(DO.follow, parseInt(ev.key, 10) - 1);
                lastKey = '';
                tick();
            } else if (!ev.shiftKey && ev.key === '0') {
                command(DO.follow, -1);
                lastKey = '';
                tick();
            } else if (ev.key === 'k' || ev.key === 'K') {
                ev.preventDefault();
                ev.stopImmediatePropagation();
                if (!ev.repeat) {
                    camLock.press();
                    lastKey = '';
                    tick();
                }
            }
        }
    }, true);

    var metaEl = $('r-meta');
    if (metaEl) metaEl.addEventListener('click', function (ev) {
        if (!isReadyToPlay || shown) return;
        var button = ev.target.closest('.chip[data-seat], .focus-all');
        if (!button) return;
        var seat = button.classList.contains('focus-all') ? -1 : Number(button.dataset.seat);
        var cur = get(VALUE.follow);
        var target = seat === cur ? -1 : seat;
        command(DO.follow, target);
        lastKey = '';
        tick();
    });

    function setVision(target) {
        if (!hasVisionFog()) return;
        command(DO.vision, target);
        lastKey = '';
        tick();
    }

    function selectVision(targetSeat) {
        if (!hasVisionFog()) return;
        setVision(targetSeat < 0 || targetSeat === get(VALUE.vision) ? -1 : targetSeat);
    }

    var visionBar = $('vision-bar');
    if (visionBar) {
        visionBar.hidden = !hasVisionFog();
        visionBar.addEventListener('click', function (ev) {
            if (!hasVisionFog()) return;
            var b = ev.target.closest('button[data-v]');
            if (!b || b.hidden || !isReadyToPlay || shown) return;
            var targetSeat = parseInt(b.dataset.v, 10);
            selectVision(targetSeat);
        });
    }

    ['pointermove', 'pointerdown', 'touchstart'].forEach(function (name) {
        document.addEventListener(name, function (ev) {
            var touch = ev.type === 'touchstart' || ev.pointerType === 'touch';
            if (ev.type === 'pointermove' && ev.movementX === 0 && ev.movementY === 0 && isLocked()) return;
            if (touch !== touchSeen && (touch || ev.pointerType === 'mouse')) {
                touchSeen = window.antsFinger = touch; syncEdge(); if (touch) releaseLock();
            }
            if (touch && window.PointerEvent && $('rbar').classList.contains('over') && !$('rbar').contains(ev.target)) return;
            if (touch && swiped !== -1 && (ev.pointerId === undefined || ev.pointerId === swiped)) return;
            wake();
        }, { passive: true });
    });

    ['pointerup', 'pointercancel'].forEach(function (name) {
        document.addEventListener(name, function (ev) { if (ev.pointerId === swiped) swiped = -1; }, { passive: true });
    });

    var edgeFrom = null;
    $('redge').addEventListener('pointerdown', function (ev) {
        edgeFrom = { id: ev.pointerId, x: ev.clientX, y: ev.clientY };
        try { $('redge').setPointerCapture(ev.pointerId); } catch (e) {}
    });
    $('redge').addEventListener('pointermove', function (ev) { if (edgeFrom && ev.pointerId === edgeFrom.id && edgeFrom.y - ev.clientY >= EDGE_SWIPE) { edgeFrom = null; wake(); } });
    $('redge').addEventListener('pointerup', function () { edgeFrom = null; });
    $('redge').addEventListener('pointercancel', function () { edgeFrom = null; });
    $('redge').addEventListener('click', wake);

    var barFrom = null;
    $('rbar').addEventListener('pointerdown', function (ev) {
        barFrom = ev.pointerType === 'touch' && $('rbar').classList.contains('over') && !$('tl').contains(ev.target) ? { id: ev.pointerId, x: ev.clientX, y: ev.clientY } : null;
    });
    $('rbar').addEventListener('pointermove', function (ev) {
        if (!barFrom || ev.pointerId !== barFrom.id) return;
        var down = ev.clientY - barFrom.y;
        if (down >= BAR_SWIPE && down > 1.5 * Math.abs(ev.clientX - barFrom.x)) { barFrom = null; zone.hide(); swiped = ev.pointerId; }
    });
    ['pointerup', 'pointercancel'].forEach(function (name) { $('rbar').addEventListener(name, function () { barFrom = null; }); });
    $('b-tab').addEventListener('click', function () { zone.hide(); });
    $('b-handle').addEventListener('click', function () { showBar(false); });
    var handleFrom = null;
    $('b-handle').addEventListener('pointerdown', function (ev) { handleFrom = ev.pointerType === 'touch' ? { id: ev.pointerId, y: ev.clientY } : null; });
    $('b-handle').addEventListener('pointermove', function (ev) { if (handleFrom && ev.pointerId === handleFrom.id && handleFrom.y - ev.clientY >= EDGE_SWIPE) { handleFrom = null; showBar(false); } });
    ['pointerup', 'pointercancel'].forEach(function (name) { $('b-handle').addEventListener(name, function () { handleFrom = null; }); });

    document.addEventListener('pointermove', function (ev) { if (ev.pointerType !== 'touch' && !isLocked() && $('rbar').classList.contains('over')) zone.pointer(ev.clientX, ev.clientY, ev.buttons); }, { passive: true });
    document.documentElement.addEventListener('mouseleave', function () { if (!isLocked()) zone.gone(); });
    window.antsReplayZone = function (x, y, buttons) { if ($('rbar').classList.contains('over')) zone.pointer(x, y, buttons); };

    // Live match feed
    var feedTimer = 0, notLiveLooks = 0;
    function same(a, b) {
        if (a === b) return true;
        if (!a || !b || a.length !== b.length) return false;
        for (var i = 0; i < a.length; i++) if (a[i] !== b[i]) return false;
        return true;
    }
    function snapshot() {
        var req = LIVE_ID.indexOf('/') !== -1
            ? fetch('/hub/shards/live/' + LIVE_ID, { cache: 'no-store', credentials: 'same-origin' })
            : fetch('/live/' + LIVE_ID, { cache: 'no-store', credentials: 'same-origin' });
        return req.then(function (response) {
            if (response.status === 200) {
                if (/^\s*text\/html/i.test(response.headers.get('content-type') || '')) return { kind: 'error' };
                var told = R.liveInfoOf(response.headers.get('X-Ants-Live'));
                return response.arrayBuffer().then(function (buffer) { return buffer.byteLength ? { kind: 'running', bytes: new Uint8Array(buffer), info: told } : { kind: 'error' }; });
            }
            if (response.status === 404) return response.json().then(function (body) { return R.liveVerdict(404, body); }, function () { return R.liveVerdict(404, null); });
            return R.liveVerdict(response.status, null);
        }).catch(function () { return { kind: 'error' }; });
    }
    function takeInfo(told) { liveInfo = told; liveInfoAt = Date.now(); }
    function askAgain() { nextFeedAt = Date.now() + R.FEED_MS; feedTimer = setTimeout(feed, R.FEED_MS); }
    function firstSnapshot() {
        var tries = 0;
        return (function go() {
            return snapshot().then(function (got) {
                if (got.kind === 'running') return { bytes: got.bytes, info: got.info };
                if (got.kind === 'ended') return got.replay ? { error: 'over', replay: got.replay } : { error: R.tooShort(got) ? 'short' : 'notlive' };
                if (got.kind === 'notlive') return { error: 'notlive' };
                if (++tries >= 3) return { error: 'load', text: 'the match could not be loaded: check the connection and try again' };
                return new Promise(function (resolve) { setTimeout(resolve, 1500); }).then(go);
            });
        })();
    }
    function stopFeed() { clearTimeout(feedTimer); feedTimer = 0; }
    function feed() {
        feedTimer = 0;
        if (!liveOn || shown) return;
        snapshot().then(function (got) {
            if (!liveOn || shown) return;
            if (got.kind === 'ended') { if (!got.replay && R.tooShort(got)) card('short'); else matchOver(got.replay); return; }
            if (got.kind === 'running') { feedFailed = false; notLiveLooks = 0; takeInfo(got.info); if (!same(latest, got.bytes)) latest = got.bytes; }
            else {
                feedFailed = true;
                if (got.kind === 'notlive' && ++notLiveLooks >= 8) { endLive(); return; }
            }
            lastKey = '';
            askAgain();
        });
    }
    function sync() {
        if (latest && latest !== applied) {
            try { Module.FS.writeFile('/replay.antsrep', latest); applied = latest; command(DO.extend, 0); } catch (e) {}
        }
        if (overToSend) { overToSend = false; command(DO.liveOver, 0); }
    }
    function fetchKept(file, tries) {
        return fetch('/replays/' + file, { cache: 'no-store', credentials: 'same-origin' }).then(function (response) {
            if (!response.ok || /^\s*text\/html/i.test(response.headers.get('content-type') || '')) return null;
            return response.arrayBuffer().then(function (buffer) { return buffer.byteLength ? new Uint8Array(buffer) : null; });
        }, function () { return null; }).then(function (bytes) {
            if (bytes || tries <= 1) return bytes;
            return new Promise(function (resolve) { setTimeout(resolve, 1500); }).then(function () { return fetchKept(file, tries - 1); });
        });
    }
    function matchOver(file) {
        if (!file) { endLive(); return; }
        fetchKept(file, 5).then(function (bytes) { if (bytes && liveOn && !shown) keepAsReplay(file, bytes); else if (liveOn && !shown) endLive(); });
    }
    function keepAsReplay(file, bytes) {
        stopFeed();
        FILE = file;
        ANTS_REPLAY_FILE = file;
        liveOn = false;
        feedFailed = false;
        overNote = 'kept';
        headPending = true;
        info = info ? { map: info.map, roster: info.roster, names: info.names, fog: info.fog, version: info.version, game: info.game } : null;
        latest = bytes;
        if (ANTS_EMBED) window.parent.postMessage({ ants: 'replay-kept', file: file }, '*');
        try { window.history.replaceState(null, '', window.location.pathname + '?replay=' + encodeURIComponent(file) + (ANTS_EMBED ? '&embed=1' : '')); } catch (e) {}
        setHeader();
        liveClasses();
        lastKey = '';
        tick();
    }
    function endLive() {
        stopFeed();
        liveOn = false;
        feedFailed = false;
        overNote = 'plain';
        overToSend = true;
        setHeader();
        liveClasses();
        lastKey = '';
        tick();
    }

    var fetched;
    if (ANTS_LIVE_MODE) {
        if (!LIVE_ID) fetched = Promise.resolve({ error: 'notlive' });
        else if (!window.fetch || !window.Promise) fetched = Promise.resolve({ error: 'load', text: 'this browser cannot fetch the match' });
        else fetched = firstSnapshot();
    } else if (!FILE) {
        fetched = OWN ? OWN.read() : Promise.resolve({ error: 'gone' });
    } else if (!window.fetch || !window.Promise) {
        fetched = Promise.resolve({ error: 'load', text: 'this browser cannot fetch the recording' });
    } else {
        fetched = fetch('/replays/' + FILE, { cache: 'no-store', credentials: 'same-origin' }).then(function (response) {
            if (response.status === 404 || response.status === 410) return { error: 'gone' };
            if (!response.ok) return { error: 'load', text: 'the server answered ' + response.status + ' for the recording' };
            return response.arrayBuffer().then(function (buffer) { return { bytes: new Uint8Array(buffer) }; });
        }, function () { return { error: 'load', text: 'the recording could not be loaded: check the connection and try again' }; });
    }

    window.antsAfterReplay = function (start) {
        fetched.then(function (got) {
            if (got.error) return;                    // (its card is up already)
            var seen = ANTS_LIVE_MODE ? latest : got.bytes;
            var carried = window.AntsMapFiles ? window.AntsMapFiles.embeddedMapOfReplay(seen) : null;
            var need = carried || (window.AntsMapFiles ? window.AntsMapFiles.mapOfReplay(seen) : null);
            (carried ? Promise.resolve(window.AntsMapFiles.carriedVerdict(carried)) : need ? window.antsMapFiles.fetchOnly(need.name, need.hash) : Promise.resolve({ ok: true })).then(function (map) {
                if (!map.ok) { card(OWN && map.mismatch ? 'changed' : OWN && map.gone ? 'nomap' : 'cant', map.text); return; }
                if (map.bytes) Module.preRun.push(window.AntsMapFiles.writer(function () { return Module.FS; }, need.name, map.bytes));
                if (ANTS_LIVE_MODE) {
                    Module.preRun.push(function () { Module.FS.writeFile('/replay.antsrep', latest); applied = latest; });
                    ANTS_ARGS.push('--replay', '/replay.antsrep', '--replay-live');
                } else {
                    Module.preRun.push(function () { Module.FS.writeFile('/replay.antsrep', got.bytes); });
                    ANTS_ARGS.push('--replay', '/replay.antsrep');
                }
                start();
            });
        });
    };

    fetched.then(function (got) {
        if (got.error === 'gone' || got.error === 'again') card(got.error);
        else if (got.error === 'notlive') card('notlive');
        else if (got.error === 'short') card('short');
        else if (got.error === 'over') card('over', got.replay);
        else if (got.error) card('cant', got.text);
        else if (ANTS_LIVE_MODE) { latest = got.bytes; takeInfo(got.info); askAgain(); }
        else if (OWN) setHeader();
    });

    setHeader();
    liveClasses();
    var histTab = $('tabHistory');
    if (histTab) { histTab.classList.add('active'); histTab.setAttribute('aria-current', 'page'); }
    window.antsReplayPlaceBar();
    if (OWN) OWN.chrome();
    if (!ANTS_LIVE_MODE && !ANTS_OWN_MODE && antsSite.playCounter) antsSite.playCounter({ file: FILE, version: ANTS_BUILD_VER, playing: function () { return get(VALUE.state) === STATE.playing; } });
    if (ANTS_REPLAY_MODE && !ANTS_LIVE_MODE && ANTS_REPLAY_FILE && antsSite.replayStats) antsSite.replayStats({ file: ANTS_REPLAY_FILE, embed: ANTS_EMBED });
    setInterval(tick, 100);
    tick();

    if (typeof window.antsStartDataDownload === 'function') window.antsStartDataDownload();
})();
