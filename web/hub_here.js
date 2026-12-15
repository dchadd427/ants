// Game page hub presence socket (docs/HOME_SCREEN.md, docs/HUB.md). ES5, no modules: browser gets AntsHubHere, node gets module.exports.
// Opens /hub/ws for room and solo matches (never replays, live views, iframes, test maps, or logged-out visitors); sends only {"t":"here",...}.
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsHubHere = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var PATH = '/hub/ws', KEY = 'ants.here', VERSION = 1, LOBBIES = '/lobbies';
    var BACKOFF = { min: 1000, max: 60000, low: 0.5, high: 1.5 };
    var MS = { tell: 3000, connect: 15000, stable: 10000, lobbies: 8000, watch: 2000, joinGrace: 15000, startGrace: 95000, waitIdle: 300000 };
    var ORIGINALS = { 'TINY.LVL': 1, 'SMALL.LVL': 1, 'MEDIUM.LVL': 1, 'GAUNTLET.LVL': 1, 'TREASURE.LVL': 1, 'ISLANDS.LVL': 1 };
    var ROOM = /^[A-Za-z0-9_-]{1,32}$/, FRAME = /^\s*\{\s*"t"\s*:\s*"(welcome|bye|err)"/;

    function whole(v, low, high) { return typeof v === 'number' && v === Math.floor(v) && v >= low && v <= high; }
    function validMap(name) {
        return typeof name === 'string' && name.length >= 5 && name.length <= 64 && /^[\x20-\x7e]*$/.test(name) && !/[\/\\:*?"<>|]/.test(name) && name.charAt(0) !== '.' && /\.(lvl|LVL)$/.test(name);
    }
    function hashOf(code) {
        var h = 0x811c9dc5, i;
        for (i = 0; i < code.length; i++) { h ^= code.charCodeAt(i) & 255; h = (h + ((h << 1) + (h << 4) + (h << 7) + (h << 8) + (h << 24))) >>> 0; }
        return ('00000000' + h.toString(16)).slice(-8);
    }
    function noteOf(text, code) {
        var m;
        try { m = JSON.parse(text); } catch (e) { return null; }
        if (!m || typeof m !== 'object' || m.v !== VERSION || (m.named !== 0 && m.named !== 1) || typeof m.pub !== 'boolean' || m.r !== hashOf(code)) return null;
        var out = { named: m.named, pub: m.pub };
        if (m.pub) {
            if (validMap(m.map)) out.map = m.map;
            if (whole(m.n, 0, 4) && whole(m.of, 1, 4) && m.n <= m.of) { out.n = m.n; out.of = m.of; }
        }
        return out;
    }
    // Lookup room visibility in GET /lobbies (handles full/starting/reserved public rows and skips private rows).
    function listed(data, code) {
        var out = { pub: false }, rows = data && data.format === 1 && Array.isArray(data.lobbies) ? data.lobbies : [], i, r;
        for (i = 0; i < rows.length && i < 200; i++) {
            r = rows[i];
            if (!r || typeof r !== 'object' || r.private === true || typeof r.code !== 'string' || r.code !== code) continue;
            out = { pub: true };
            if (validMap(r.map)) out.map = r.map;
            if (whole(r.people, 0, 4) && whole(r.bots, 0, 4) && whole(r.size, 1, 4) && r.people + r.bots <= r.size) { out.n = r.people + r.bots; out.of = r.size; }
            break;
        }
        return out;
    }
    function modeOf(args, replay, test) {
        if (replay || test || !Array.isArray(args)) return null;
        var at = function (name) { var i = args.indexOf(name); return i === -1 || i + 1 >= args.length ? null : args[i + 1]; };
        if (args.indexOf('--join-url') !== -1) {
            var code = at('--room');
            return typeof code === 'string' && ROOM.test(code) ? { kind: 'room', code: code } : null;
        }
        if (args.indexOf('--bot') === -1) return null;
        var file = String(at('--map') || '').replace(/^.*\//, '').toUpperCase();
        return { kind: 'solo', map: ORIGINALS[file] === 1 ? file : '' };
    }
    function delayOf(attempt, random) {
        var base = Math.min(BACKOFF.max, BACKOFF.min * Math.pow(2, Math.min(attempt, 12)));
        var low = Math.max(BACKOFF.min, base * BACKOFF.low), high = Math.min(BACKOFF.max, base * BACKOFF.high);
        return Math.round(low + (high - low) * (random >= 0 && random <= 1 ? random : 0.5));
    }
    // Build `here` frame: `play` while active, `wait` (no code/seats) on room results with a rematch seat, `look` when idle/ended/solo-over.
    function frameOf(details, over, pingMs) {
        var f = { t: 'here' }, k;
        if (over === 'look' || (over && details && details.solo === true)) { f.at = 'look'; }
        else if (!over) {
            f.at = 'play';
            for (k in details) f[k] = details[k];
        } else {
            f.at = 'wait';
            f.pub = details.pub === true;
            if (f.pub && details.map) f.map = details.map;
        }
        if (whole(pingMs, 0, 9999)) f.ping = pingMs;
        return f;
    }

    function begin(env) {
        var win = env.win, mode;
        try { if (win && win.top && win.top !== win) return null; } catch (e) { return null; }
        try { mode = modeOf(env.args, env.replay, env.test); } catch (e) { return null; }
        if (!mode) return null;
        var Socket = env.WebSocket || win.WebSocket, now = env.now || function () { return Date.now(); }, rnd = env.random || Math.random;
        var later = env.setTimeout || function (f, ms) { return win.setTimeout(f, ms); }, drop = env.clearTimeout || function (t) { win.clearTimeout(t); };
        var details = null, note = null;
        if (typeof Socket !== 'function') return null;
        if (mode.kind === 'room') {
            try { note = noteOf((env.session || win.sessionStorage).getItem(KEY), mode.code); } catch (e) { note = null; }
            if (note && note.named === 0) return null;
            if (note) { details = { pub: note.pub }; copy(note, details, ['map', 'n', 'of']); }
        } else details = mode.map ? { solo: true, map: mode.map } : { solo: true };
        var sock = null, stopped = false, done = false, welcomed = false, attempt = 0, sentSig = null, lastSent = -1e15;
        var over = false, overCalled = false, rematchEnded = false, idleTimedOut = false, sawRunning = false, seatKnown = false, readyAt = -1;
        var pingMs = null, connectPerfAt = 0;
        var timers = { retry: 0, connect: 0, stable: 0, tell: 0, lobbies: 0, watch: 0, idle: 0 };

        function stopTimer(name) { if (timers[name]) { drop(timers[name]); timers[name] = 0; } }
        function guard(fn) { return function () { try { return fn.apply(this, arguments); } catch (e) { return undefined; } }; }
        function copy(from, to, keys) { keys.forEach(function (k) { if (from[k] !== undefined) to[k] = from[k]; }); }
        function close() { var s = sock; sock = null; welcomed = false; connectPerfAt = 0; if (s) { s.onmessage = s.onclose = s.onerror = null; try { s.close(); } catch (e) {} } }
        function stop() { stopped = true; ['retry', 'connect', 'stable', 'tell', 'lobbies', 'watch', 'idle'].forEach(stopTimer); close(); }
        function flush() {
            stopTimer('tell');
            if (stopped || !sock || !welcomed || (!details && over !== 'look')) return;
            var frame = frameOf(details || {}, over, pingMs), sig = JSON.stringify(frame), wait = lastSent + MS.tell - now();
            if (sig === sentSig) return;
            if (wait > 0) { timers.tell = later(guard(flush), wait); return; }
            try { sock.send(sig); sentSig = sig; lastSent = now(); } catch (e) {}
        }
        function lost() {
            close(); ['connect', 'stable', 'tell'].forEach(stopTimer);
            if (stopped) return;
            timers.retry = later(guard(go), delayOf(attempt, rnd()));
            attempt++;
        }
        function take(data) {
            if (typeof data !== 'string' || !FRAME.test(data.slice(0, 40))) return;
            var m;
            try { m = JSON.parse(data); } catch (e) { return; }
            if (!m || typeof m !== 'object') return;
            if (m.t === 'bye') { stop(); return; }
            if (m.t !== 'welcome' || welcomed) return;
            if (m.v !== VERSION || !m.you || typeof m.you !== 'object') { stop(); return; }       // (no login or another kind of hub: nothing to say, for good)
            if (connectPerfAt > 0 && win.performance && typeof win.performance.now === 'function') {
                var rtt = Math.round(win.performance.now() - connectPerfAt);
                if (whole(rtt, 1, 9999)) pingMs = rtt;
            }
            welcomed = true; sentSig = null; stopTimer('connect');
            timers.stable = later(guard(function () { timers.stable = 0; attempt = 0; }), MS.stable);
            flush();
        }
        function go() {
            timers.retry = 0;
            if (stopped || sock) return;
            var s, scheme = win.location.protocol === 'https:' ? 'wss://' : 'ws://';
            connectPerfAt = (win.performance && typeof win.performance.now === 'function') ? win.performance.now() : 0;
            try { s = new Socket(scheme + win.location.host + PATH); } catch (e) { lost(); return; }
            sock = s;
            s.onmessage = guard(function (ev) { if (s === sock) take(ev && ev.data); });
            s.onerror = s.onclose = guard(function () { if (s === sock) lost(); });
            timers.connect = later(guard(function () { timers.connect = 0; if (s === sock && !welcomed) lost(); }), MS.connect);
        }
        function known(found) { if (stopped || done || details) return; done = true; stopTimer('lobbies'); details = found; flush(); }
        function armIdle() {
            stopTimer('idle');
            if (stopped || idleTimedOut || over !== true) return;
            timers.idle = later(guard(function () { timers.idle = 0; idleTimedOut = true; if (over === true) lookNow(); }), MS.waitIdle);
        }
        function lookNow() { stopTimer('idle'); if (over === 'look') return; over = 'look'; flush(); }
        function overNow() {
            overCalled = true;
            if (mode.kind === 'solo' || rematchEnded || idleTimedOut) { lookNow(); return; }
            if (over === true) return;
            over = true;
            armIdle();
            flush();
        }
        function rematchNow(state, info) {
            if (mode.kind !== 'room') return;
            if (state === 'none') { rematchEnded = true; lookNow(); return; }
            if (state === 'wait') {
                rematchEnded = false;
                if (idleTimedOut) return;
                if (info && typeof info === 'object' && typeof info.pub === 'boolean') {
                    var next = { pub: info.pub };
                    if (info.pub && validMap(info.map)) next.map = info.map;
                    else if (info.pub && details && details.map) next.map = details.map;
                    details = next;
                }
                if (over !== true) { over = true; armIdle(); }
                flush();
            }
        }
        function probeRunning() {
            try {
                if (typeof env.matchRunning === 'function') return env.matchRunning();
                if (!win.isReadyToPlay || !win.Module || typeof win.Module._ants_match_running !== 'function') return -1;
                return win.Module._ants_match_running();
            } catch (e) {
                return sawRunning ? 0 : -1;
            }
        }
        function watch() {
            timers.watch = 0;
            if (stopped) return;
            if (over === false && win && win.__antsMatchOver === true) {
                overNow();
            } else {
                var r = probeRunning();
                if (r === 1) {
                    sawRunning = true; readyAt = -1;
                    if (over === 'look' && !overCalled && !rematchEnded) { over = false; flush(); }
                } else if (r === 0) {
                    if (readyAt < 0) readyAt = now();
                    if (mode.kind === 'solo') {
                        if (sawRunning || now() - readyAt >= MS.watch) lookNow();
                    } else if (over === false) {
                        if (sawRunning) lookNow();
                        else if (now() - readyAt >= (seatKnown ? MS.startGrace : MS.joinGrace)) lookNow();
                    }
                }
            }
            timers.watch = later(guard(watch), MS.watch);
        }

        if (!details) {
            var fetcher = env.fetch || win.fetch;
            timers.lobbies = later(guard(function () { timers.lobbies = 0; known({ pub: false }); }), MS.lobbies);
            try {
                fetcher.call(win, LOBBIES, { credentials: 'omit', cache: 'no-store' }).then(function (r) { return r && r.ok ? r.json() : null; }).then(guard(function (data) { known(listed(data, mode.code)); }), guard(function () { known({ pub: false }); }));
            } catch (e) { known({ pub: false }); }
        }
        if (mode.kind === 'room') {                                      // the match over: the results screen holds a seat in the room's lobby
            var previous = win.antsMatchOver;
            win.antsMatchOver = function () {
                try { if (typeof previous === 'function') return previous.apply(this, arguments); } finally { guard(overNow)(); }
                return undefined;
            };
            var prevSeat = win.antsSeatKnown;
            win.antsSeatKnown = function () {
                seatKnown = true;
                if (typeof prevSeat === 'function') return prevSeat.apply(this, arguments);
                return undefined;
            };
            win.antsHubHereRematch = guard(rematchNow);
        }
        win.antsHubHereLook = guard(lookNow);
        if (win.addEventListener) win.addEventListener('pagehide', guard(stop));
        go();
        timers.watch = later(guard(watch), MS.watch);
        return { state: function () { return { stopped: stopped, welcomed: welcomed, socket: !!sock, mode: mode.kind, attempt: attempt, details: details, phase: over === false ? 'play' : over === true ? 'wait' : 'look' }; }, over: guard(overNow), look: guard(lookNow), rematch: guard(rematchNow), stop: guard(stop) };
    }

    return { KEY: KEY, PATH: PATH, MS: MS, BACKOFF: BACKOFF, hashOf: hashOf, validMap: validMap, noteOf: noteOf, listed: listed, modeOf: modeOf, delayOf: delayOf, frameOf: frameOf, begin: begin };
});
