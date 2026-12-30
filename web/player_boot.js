/* ==========================================================================
   Ants & Uncles — Web Player Bootstrap, URL Args, GPU Detection & WASM Module
   Public script (export/allowlist.txt). Loaded after companion libraries and
   before player_viewport.js, player_leave.js, and player_replay.js.
   ========================================================================== */

var _bodyDs = (document.body && document.body.dataset) || {};
var ANTS_BUILD_VER = window.ANTS_BUILD_VER || _bodyDs.buildVer || String(Date.now());
if (ANTS_BUILD_VER.indexOf('@') !== -1) ANTS_BUILD_VER = String(Date.now());
var antsSite = window.AntsSite || {};

var statusElement = document.getElementById('status-text');
var progressContainer = document.getElementById('progress-container');
var progressFill = document.getElementById('progress-fill');
var splashOverlay = document.getElementById('splash-overlay');
var canvas = document.getElementById('canvas');
var isReadyToPlay = false;
var antsDataPackage = null;
var ANTS_DATA_SIZE = parseInt(String(window.ANTS_DATA_SIZE || _bodyDs.dataSize || '0'), 10) || 0;
window.__antsMatchOver = false;

// ANTS_PAGE_BEGIN
var ANTS_PAGE = (function () {
    function resolveAspect(fromAddress, remembered, automatic) {
        var a = AntsShapes.parse(fromAddress);
        if (a) return { aspect: a, source: 'address' };
        a = AntsShapes.parse(remembered);
        if (a) return { aspect: a, source: 'remembered' };
        return { aspect: AntsShapes.parse(automatic) || AntsShapes.FALLBACK, source: 'default' };
    }

    function slotVars(aspect) {
        var row = AntsShapes.rowOf(AntsShapes.parse(aspect) || '16:9');
        return { '--ar-w': String(row.stepW), '--ar-h': String(row.stepH), '--stage-max': row.slot ? (row.slot + 'px') : '100%' };
    }

    function cssFor(px, dpr) {
        var exact = px / dpr;
        var binary = dpr * 64 === Math.round(dpr * 64);
        if (binary && exact * 64 === Math.round(exact * 64)) return exact;
        return (px + 0.25) / dpr;
    }

    function fitBox(availW, availH, dpr, aspect) {
        var shape = AntsShapes.rowOf(AntsShapes.parse(aspect) || '16:9');
        var ratio = dpr > 0 && isFinite(dpr) ? dpr : 1;
        var k = Math.floor(Math.min(availW * ratio / shape.stepW, availH * ratio / shape.stepH));
        if (!(k >= 1)) k = 1;
        var bw = k * shape.stepW;
        var bh = k * shape.stepH;
        return { k: k, bw: bw, bh: bh, cssW: cssFor(bw, ratio), cssH: cssFor(bh, ratio) };
    }

    function snapOffset(pos, size) {
        var whole = Math.abs(size - Math.round(size)) < 1 / 128;
        var target = whole ? Math.round(pos) : Math.round(pos + 1 / 64) - 1 / 64;
        return target - pos;
    }

    function edgePixel(left, top, width, height, clientX, clientY) {
        var w = Math.max(1, Math.floor(width));
        var h = Math.max(1, Math.floor(height));
        var x = Math.trunc(clientX - Math.trunc(left));
        var y = Math.trunc(clientY - Math.trunc(top));
        if (!isFinite(x)) x = 0;
        if (!isFinite(y)) y = 0;
        return { x: Math.min(Math.max(x, 0), w - 1), y: Math.min(Math.max(y, 0), h - 1) };
    }

    function clientFor(left, top, pixel) {
        var lx = left > Math.trunc(left) ? left : Math.trunc(left);
        var ty = top > Math.trunc(top) ? top : Math.trunc(top);
        return { clientX: lx + pixel.x, clientY: ty + pixel.y };
    }

    function marginPixel(left, top, width, height, clientX, clientY, margin) {
        if (!(isFinite(clientX) && isFinite(clientY) && isFinite(left) && isFinite(top) && width > 0 && height > 0 && margin > 0)) return null;
        var right = left + width;
        var bottom = top + height;
        if (clientX >= left && clientX < right && clientY >= top && clientY < bottom) return null;
        var dx = clientX < left ? left - clientX : (clientX >= right ? clientX - right : 0);
        var dy = clientY < top ? top - clientY : (clientY >= bottom ? clientY - bottom : 0);
        if (dx > margin || dy > margin) return null;
        return edgePixel(left, top, width, height, clientX, clientY);
    }

    var CONTROLS = 'a, button, input, select, textarea, summary, label, [role="radio"], [role="button"], [role="slider"], [role="option"], .pick-list, .rbar, .topnav, .replay-strip, .gm-scrim, .gm-panel, .leave-scrim, .gpu-warn-banner, .tk, .tk-shield';
    function overControl(target) {
        return !!(target && typeof target.closest === 'function' && target.closest(CONTROLS));
    }

    function overTouchKeys(target) {
        return !!(target && typeof target.closest === 'function' && target.closest('.tk, .tk-shield'));
    }

    function lockStart(width, height) {
        return { x: width / 2, y: height / 2 };
    }

    function moveLocked(pos, dx, dy, width, height) {
        var w = Math.max(1, Math.floor(width));
        var h = Math.max(1, Math.floor(height));
        var x = pos.x + (isFinite(dx) ? dx : 0);
        var y = pos.y + (isFinite(dy) ? dy : 0);
        return { x: Math.min(Math.max(x, 0), w - 0.001), y: Math.min(Math.max(y, 0), h - 0.001) };
    }

    function lockSetting(stored) { return stored !== 'off'; }

    function releasesMouseLock(e) {
        if (!e || !e.ctrlKey || !e.altKey || !e.key || e.metaKey || e.shiftKey) return false;
        var key = String(e.key).toLowerCase();
        return key === 'control' || key === 'alt' || key === 'altgraph';
    }

    function makeFrameLimiter(periodMs) {
        var WINDOW = 24;
        var gaps = [], next = 0, last = 0, due = 0, capped = false, measured = false, lastTs = -1, lastAnswer = true;
        function median() {
            var sorted = gaps.slice().sort(function (a, b) { return a - b; });
            return sorted[sorted.length >> 1];
        }
        function decide(ts) {
            if (last) {
                if (gaps.length < WINDOW) gaps.push(ts - last);
                else { gaps[next] = ts - last; next = (next + 1) % WINDOW; }
                if (gaps.length >= WINDOW) {
                    var fast = median() < periodMs * 0.62;
                    if (!measured || fast !== capped) {
                        measured = true;
                        capped = fast;
                        due = ts + periodMs;
                        last = ts;
                        return true;
                    }
                }
            }
            last = ts;
            if (!measured || !capped) return true;
            if (ts + 1.5 < due) return false;
            due = (ts - due > periodMs) ? ts + periodMs : due + periodMs;
            return true;
        }
        function accept(ts) {
            if (ts !== lastTs) { lastTs = ts; lastAnswer = decide(ts); }
            return lastAnswer;
        }
        accept.isCapped = function () { return capped; };
        accept.isMeasured = function () { return measured; };
        return accept;
    }

    // ANTS_FILL_BEGIN
    function antsFillArg(value) {
        var word = typeof value === 'string' ? value.toLowerCase() : '';
        return /^(easy|medium|hard)$/.test(word) ? word : '';
    }
    function antsFillPlanArg(value) {
        var words = typeof value === 'string' ? value.toLowerCase().split(',') : [];
        if (words.length === 1) return antsFillArg(words[0]);
        if (words.length !== 4) return '';
        var levels = [];
        for (var i = 0; i < 4; i++) {
            if (words[i] === 'none') levels.push('none');
            else if (antsFillArg(words[i])) levels.push(words[i]);
            else return '';
        }
        return levels.every(function (l) { return l === 'none'; }) ? '' : levels.join(',');
    }
    function antsTeamsArg(value) {
        if (typeof value !== 'string') return '';
        var m = /^([0-3])[+ ]([0-3])(-)?$/.exec(value);
        if (m && m[1] !== m[2]) {
            return (m[1] < m[2] ? m[1] + '+' + m[2] : m[2] + '+' + m[1]) + (m[3] || '');
        }
        var t = /^t:([0-2]{4})$/i.exec(value);
        if (t) {
            var d = t[1], c1 = 0, c2 = 0, i;
            for (i = 0; i < 4; i++) { if (d.charAt(i) === '1') c1++; else if (d.charAt(i) === '2') c2++; }
            if (c1 <= 2 && c2 <= 2 && (c1 > 0 || c2 > 0)) return 't:' + d;
        }
        return '';
    }
    function antsStartArg(value) {
        return typeof value === 'string' && /^[1-4]$/.test(value) ? value : '';
    }
    function antsRoomMapArg(value) {
        var word = typeof value === 'string' ? value.toLowerCase() : '';
        return /^(tiny|small|medium|gauntlet|treasure|islands)$/.test(word) ? word : '';
    }
    function antsRoomSeatsArg(value) {
        return typeof value === 'string' && /^[2-4]$/.test(value) ? value : '';
    }
    function antsRoomLeaderStartArg(value) {
        return value === '1';
    }
    function antsPlatformArg(value) {
        var word = typeof value === 'string' ? value.toLowerCase() : '';
        return /^(browser-)?(windows|macos|linux|android|ios|other)$/.test(word) ? word : '';
    }
    // ANTS_FILL_END

    function joinArguments(search, secure, host) {
        var out = { args: [] };
        var q;
        try { q = new URLSearchParams(search); } catch (e) { return out; }
        var join = q.get('join');
        var room = q.get('room');
        var roomMap = antsRoomMapArg(q.get('roommap'));
        var roomSeats = antsRoomSeatsArg(q.get('roomseats'));
        var roomTeams = antsTeamsArg(q.get('roomteams'));
        var roomLeaderStart = antsRoomLeaderStartArg(q.get('roomleaderstart'));
        var platform = antsPlatformArg(q.get('platform'));
        var seat = q.get('seat');
        var name = q.get('name');
        var fill = antsFillPlanArg(q.get('fill'));
        var teams = antsTeamsArg(q.get('teams'));
        var start = antsStartArg(q.get('start'));
        var launchSync = q.get('launchsync') === '1';
        if (join && /^\/ws(\/[A-Za-z0-9._~\/-]*)?$/.test(join) && join.indexOf('//') === -1 && join.indexOf('..') === -1) {
            out.args.push('--join-url', (secure ? 'wss://' : 'ws://') + host + join);
            if (room && /^[A-Za-z0-9_-]{1,32}$/.test(room)) {
                out.args.push('--room', room);
                if (roomMap) out.args.push('--room-map', roomMap);
                if (roomSeats) out.args.push('--room-seats', roomSeats);
                if (roomTeams) out.args.push('--room-teams', roomTeams);
                if (roomLeaderStart) out.args.push('--room-leader-start');
            }
            if (platform) out.args.push('--platform', platform);
            if (seat && /^[0-3]$/.test(seat)) out.args.push('--seat', seat);
            if (fill) out.args.push('--fill-bots', fill);
            if (teams) out.args.push('--teams', teams);
            if (start) out.args.push('--start-when', start);
            if (launchSync) out.args.push('--launch-sync');
            if (name) {
                name = AntsNameLetters.wireOnly(name, 32).trim();
                if (name) out.args.push('--name', name);
            }
        }
        return out;
    }

    var LOCAL_MAPS = { tiny: 'TINY.LVL', small: 'SMALL.LVL', medium: 'MEDIUM.LVL', gauntlet: 'GAUNTLET.LVL', treasure: 'TREASURE.LVL', islands: 'ISLANDS.LVL' };
    function localBots(value) {
        if (typeof value !== 'string') return null;
        var words = value.toLowerCase().split(',');
        if (words.length === 1) {
            var one = antsFillArg(words[0]);
            return one ? [one, one, one] : null;
        }
        if (words.length !== 3) return null;
        var levels = [];
        for (var i = 0; i < 3; i++) {
            if (words[i] === 'none') levels.push('');
            else if (antsFillArg(words[i])) levels.push(words[i]);
            else return null;
        }
        return levels;
    }

    function localArguments(search) {
        var out = { args: [], map: '', file: '', bots: '', teams: '', name: '', test: null, nameless: false, tutorial: false }, q;
        try { q = new URLSearchParams(search); } catch (e) { return out; }
        var rawTutorial = (q.get('tutorial') || '').trim().toLowerCase();
        if (rawTutorial === '1' || rawTutorial === 'true') {
            out.tutorial = true;
            out.args.push('--tutorial');
            var tutName = q.has('name') ? q.get('name') : '';
            tutName = typeof tutName === 'string' ? AntsNameLetters.wireOnly(tutName, 32).trim() : '';
            if (tutName) {
                out.name = tutName;
                out.args.push('--name', tutName);
            }
            return out;
        }
        var map = (q.get('map') || '').toLowerCase();
        if (Object.prototype.hasOwnProperty.call(LOCAL_MAPS, map)) {
            out.map = map;
            out.args.push('--map', 'assets/maps/' + LOCAL_MAPS[map], '--play');
        }
        if (!out.map && window.AntsMapFiles && (out.file = window.AntsMapFiles.communityFile(q.get('mapfile')))) {
            out.args.push('--map', 'assets/maps/' + out.file, '--play');
        }
        var test = !out.map && !out.file && window.AntsTestGame ? window.AntsTestGame.fromAddress(q.get('testmap'), q.get('seats')) : null;
        if (test) { out.test = test; test.args.forEach(function (a) { out.args.push(a); }); }
        var levels = test ? null : localBots(q.get('bots'));
        if (levels) {
            if (levels[0] || levels[1] || levels[2]) out.bots = levels[0] === levels[1] && levels[1] === levels[2] ? levels[0] : levels.map(function (l) { return l || 'none'; }).join(',');
            for (var seat = 1; seat <= 3; seat++) if (levels[seat - 1]) out.args.push('--bot', seat + ':' + levels[seat - 1]);
        }
        if ((out.map || out.file) && !out.bots) out.args.push('--alone');
        var rawTeams = q.get('teams') || '';
        var teams = levels ? /^0[+ ]([1-3])(-)?$/.exec(rawTeams) : null;
        if (teams && levels[Number(teams[1]) - 1]) {
            out.teams = '0+' + teams[1] + (teams[2] || '');
            out.args.push('--teams', out.teams);
        } else if (levels) {
            var tSpec = antsTeamsArg(rawTeams);
            if (tSpec && tSpec.indexOf('t:') === 0) {
                out.teams = tSpec;
                out.args.push('--teams', out.teams);
            }
        }
        var name = q.has('name') ? q.get('name') : '';
        out.nameless = !q.has('name') && !!(q.has('map') || q.has('mapfile') || q.has('bots') || test);
        name = typeof name === 'string' ? AntsNameLetters.wireOnly(name, 32).trim() : '';
        if (name) {
            out.name = name;
            out.args.push('--name', name);
        }
        return out;
    }

    function startCardArguments(args) {
        return args.indexOf('--join-url') === -1 && args.indexOf('--replay') === -1 && args.indexOf('--tutorial') === -1 ? ['--start-card-seconds', '10'] : [];
    }

    function asksForName(search) {
        var q;
        try { q = new URLSearchParams(search); } catch (e) { return false; }
        var join = q.get('join');
        var room = q.get('room');
        if (!(join && /^\/ws(\/[A-Za-z0-9._~\/-]*)?$/.test(join) && join.indexOf('//') === -1 && join.indexOf('..') === -1)) return false;
        if (!(room && /^[A-Za-z0-9_-]{1,32}$/.test(room))) return false;
        return !q.has('name');
    }

    function codeText(code) {
        var text = typeof code === 'string' ? code : '';
        return text.length === 6 ? text.slice(0, 3) + ' ' + text.slice(3) : text;
    }

    function withoutName(search) {
        var text = String(search);
        if (text.charAt(0) !== '?') return text;
        var kept = text.slice(1).split('&').filter(function (part) {
            var key = part.split('=')[0];
            try { key = decodeURIComponent(key.replace(/\+/g, ' ')); } catch (e) {}
            return key !== 'name';
        });
        return kept.length ? '?' + kept.join('&') : '';
    }

    function vouched(search, storage) {
        var text = String(search), given = null, kept = null;
        try { given = new URLSearchParams(text).get('name'); } catch (e) { return withoutName(text); }
        if (given === null) return text;
        try { kept = storage.getItem('ants.joinas'); storage.removeItem('ants.joinas'); } catch (e) { kept = null; }
        return typeof kept === 'string' && kept === given ? text : withoutName(text);
    }

    function withSeat(search, seat) {
        var text = String(search);
        if (!(typeof seat === 'number' && seat >= 0 && seat <= 3 && Math.floor(seat) === seat)) return text;
        var parts = text.charAt(0) === '?' ? text.slice(1).split('&') : [];
        var kept = parts.filter(function (part) {
            var key = part.split('=')[0];
            try { key = decodeURIComponent(key.replace(/\+/g, ' ')); } catch (e) {}
            return part !== '' && key !== 'seat';
        });
        kept.push('seat=' + seat);
        return '?' + kept.join('&');
    }

    function cancelsBrowserKey(e, customChords) {
        var key = (e.key || '').toLowerCase();
        var ctrlOnly = e.ctrlKey && !e.altKey && !e.metaKey && !e.shiftKey;
        var gameCtrlKey = ctrlOnly && key.length === 1 && 'ahlnopqs'.indexOf(key) !== -1;
        var pageScrollKey = !e.ctrlKey && !e.altKey && !e.metaKey &&
            (key === 'arrowup' || key === 'arrowdown' || key === 'arrowleft' || key === 'arrowright' ||
             key === 'pageup' || key === 'pagedown' || key === 'home' || key === 'end');
        if (gameCtrlKey || key === 'f1' || key === 'f2' || key === 'f3' || pageScrollKey) return true;
        var activeCustom = customChords || (typeof window !== 'undefined' && window.antsCustomChords) || null;
        if (!activeCustom || !activeCustom.length) return false;
        if (key === 'f5' || key === 'f12') return false;
        var code = (e.code || '').toLowerCase();
        if (e.altKey && (key === 'f4' || code === 'f4')) return false;
        var hasCtrl = !!(e.ctrlKey || e.metaKey);
        if (hasCtrl && !e.altKey && !e.shiftKey && 'wtnr'.indexOf(key) !== -1) return false;
        var base = key === ' ' ? 'space' : key;
        if (/^key[a-z]$/.test(code)) base = code.slice(3);
        else if (/^digit[0-9]$/.test(code)) base = code.slice(5);
        else if (/^arrow(up|down|left|right)$/.test(code)) base = code.slice(5);
        else if (/^(space|tab|backquote|minus|equal|bracketleft|bracketright|backslash|semicolon|quote|comma|period|slash|insert|delete|home|end|pageup|pagedown)$/.test(code)) base = code;
        else if (/^arrow(up|down|left|right)$/.test(base)) base = base.slice(5);
        else if (base === '`') base = 'backquote';
        else if (base === '-') base = 'minus';
        else if (base === '=' || base === '+') base = 'equal';
        else if (base === '[') base = 'bracketleft';
        else if (base === ']') base = 'bracketright';
        else if (base === '\\') base = 'backslash';
        else if (base === ';') base = 'semicolon';
        else if (base === "'") base = 'quote';
        else if (base === ',') base = 'comma';
        else if (base === '.') base = 'period';
        else if (base === '/') base = 'slash';
        var want = (hasCtrl ? 'ctrl+' : '') + (e.altKey ? 'alt+' : '') + (e.shiftKey ? 'shift+' : '') + base;
        var browserRisk = hasCtrl || e.altKey || /^f([1-9]|1[01])$/.test(base) || base === 'tab';
        if (!browserRisk) return false;
        for (var i = 0; i < activeCustom.length; i++) {
            if (activeCustom[i] === want) return true;
        }
        return false;
    }

    function badDownload(contentType, got, expected) {
        if (/^\s*text\/html/i.test(contentType || '')) return 'the server sent a web page, not the game data';
        if (typeof got !== 'number') return null;
        if (expected > 0 && got !== expected) return 'the download has ' + got + ' bytes, the data package has ' + expected;
        if (!(expected > 0) && got < 1000000) return 'the download is too small to be the game data (' + got + ' bytes)';
        return null;
    }

    function declaredStreamLength(contentLength, contentEncoding, isCrossOrigin, expectedSize) {
        if (contentEncoding || isCrossOrigin) return 0;
        var parsed = parseInt(contentLength, 10) || 0;
        if (!(parsed > 0)) return 0;
        if (expectedSize > 0 && parsed !== expectedSize) return 0;
        return parsed;
    }

    function downloadWithRetries(fetchOnce, delays, wait, report) {
        var attempt = 0;
        function go() {
            return fetchOnce(attempt).catch(function (error) {
                if (attempt >= delays.length) throw error;
                if (report) report(attempt, error);
                var pause = delays[attempt];
                attempt++;
                return wait(pause).then(go);
            });
        }
        return go();
    }

    function sanitizeAssetOrigin(raw) {
        if (typeof raw !== 'string') return '';
        var value = raw.trim();
        if (!value || value.indexOf('@') !== -1 || /\s/.test(value)) return '';
        var m = /^(https?):\/\/(\[[0-9A-Fa-f:.]+\]|[A-Za-z0-9.-]+)(?::([1-9][0-9]{0,4}))?$/.exec(value);
        if (!m) return '';
        if (m[3]) {
            var port = parseInt(m[3], 10);
            if (!(port >= 1 && port <= 65535)) return '';
        }
        var host = m[2];
        if (host.charAt(0) !== '[') {
            if (host.length > 253 || host.charAt(0) === '.' || host.charAt(host.length - 1) === '.' || host.indexOf('..') !== -1) return '';
            if (/^[0-9.]+$/.test(host)) {
                var octets = host.split('.');
                if (octets.length !== 4) return '';
                for (var oi = 0; oi < 4; oi++) {
                    if (!octets[oi] || (octets[oi].length > 1 && octets[oi].charAt(0) === '0') || parseInt(octets[oi], 10) > 255) return '';
                }
            } else {
                var labels = host.split('.');
                for (var i = 0; i < labels.length; i++) {
                    if (!/^[A-Za-z0-9](?:[A-Za-z0-9-]{0,61}[A-Za-z0-9])?$/.test(labels[i])) return '';
                }
            }
        }
        return value;
    }

    function sanitizeAssetHash(raw) {
        if (typeof raw !== 'string') return '';
        var value = raw.trim();
        return /^[0-9a-f]{8}$/i.test(value) ? value.toLowerCase() : '';
    }

    var HASHED_ASSETS = { 'index.data': 'data', 'index.wasm': 'wasm', 'index.js': 'js' };
    function assetUrl(path, prefix, hashes, origin, buildVer) {
        var rawPath = String(path || '');
        var cleanPrefix = typeof prefix === 'string' ? prefix : '';
        var slash = rawPath.lastIndexOf('/');
        var base = slash === -1 ? rawPath : rawPath.slice(slash + 1);
        var hashKey = Object.prototype.hasOwnProperty.call(HASHED_ASSETS, base) ? HASHED_ASSETS[base] : '';
        var digest = hashKey && hashes ? sanitizeAssetHash(hashes[hashKey]) : '';
        if (digest) {
            var cleanOrigin = sanitizeAssetOrigin(origin);
            return (cleanOrigin ? cleanOrigin : '') + '/assets/' + digest + '/' + base;
        }
        if (rawPath.endsWith('.wasm') || rawPath.endsWith('.data') || rawPath.endsWith('.js')) {
            return cleanPrefix + rawPath + '?v=' + buildVer;
        }
        return cleanPrefix + rawPath;
    }

    return {
        parseAspect: AntsShapes.parse, shapeNumber: AntsShapes.placeOf, shapeForScreen: AntsShapes.forScreen,
        slotVars: slotVars, resolveAspect: resolveAspect, cssFor: cssFor, fitBox: fitBox, snapOffset: snapOffset,
        edgePixel: edgePixel, clientFor: clientFor, marginPixel: marginPixel, overControl: overControl,
        overTouchKeys: overTouchKeys, lockStart: lockStart, moveLocked: moveLocked, lockSetting: lockSetting,
        releasesMouseLock: releasesMouseLock, makeFrameLimiter: makeFrameLimiter, joinArguments: joinArguments,
        localArguments: localArguments, startCardArguments: startCardArguments, asksForName: asksForName,
        codeText: codeText, withoutName: withoutName, vouched: vouched, withSeat: withSeat,
        cancelsBrowserKey: cancelsBrowserKey, badDownload: badDownload, declaredStreamLength: declaredStreamLength,
        downloadWithRetries: downloadWithRetries, sanitizeAssetOrigin: sanitizeAssetOrigin, sanitizeAssetHash: sanitizeAssetHash, assetUrl: assetUrl
    };
})();

var _antsAssetDs = (typeof _bodyDs !== 'undefined' && _bodyDs)
    ? _bodyDs
    : ((typeof document !== 'undefined' && document && document.body && document.body.dataset) || {});
var ANTS_ASSET_ORIGIN = ANTS_PAGE.sanitizeAssetOrigin(
    typeof window.ANTS_ASSET_ORIGIN === 'string' ? window.ANTS_ASSET_ORIGIN : _antsAssetDs.assetOrigin
);
var ANTS_ASSET_HASHES = {
    data: ANTS_PAGE.sanitizeAssetHash((window.ANTS_ASSET_HASHES && window.ANTS_ASSET_HASHES.data) || _antsAssetDs.dataHash),
    wasm: ANTS_PAGE.sanitizeAssetHash((window.ANTS_ASSET_HASHES && window.ANTS_ASSET_HASHES.wasm) || _antsAssetDs.wasmHash),
    js: ANTS_PAGE.sanitizeAssetHash((window.ANTS_ASSET_HASHES && window.ANTS_ASSET_HASHES.js) || _antsAssetDs.jsHash)
};

var ANTS_ARGS = [], ANTS_LOCAL_FILE = '', ANTS_TEST = null, ANTS_TUTORIAL = false, ANTS_OWN_NAME = false;
var ANTS_REPLAY_MODE = /(^|[?&])(replay|spectate|live|local)=/.test(window.location.search);
var ANTS_OWN_MODE = ANTS_REPLAY_MODE && /(^|[?&])local=/.test(window.location.search) && !/(^|[?&])replay=/.test(window.location.search);
var ANTS_REPLAY_FILE = ANTS_REPLAY_MODE ? window.AntsReplay.fileOf(window.location.search) : null;
var ANTS_LIVE_MODE = ANTS_REPLAY_MODE && !ANTS_OWN_MODE && !/(^|[?&])replay=/.test(window.location.search);
var ANTS_EMBED = ANTS_REPLAY_MODE && !ANTS_OWN_MODE && /(^|[?&])embed=1(&|$)/.test(window.location.search);
var ANTS_LIVE_ID = ANTS_LIVE_MODE ? window.AntsReplay.liveIdOf(window.location.search) : null;

(function () {
    var storage = { getItem: function () { return null; }, removeItem: function () {} };
    try { storage = window.sessionStorage || storage; } catch (e) {}
    var search = ANTS_PAGE.vouched(window.location.search, storage);
    if (search !== window.location.search) {
        try { window.history.replaceState(null, '', window.location.pathname + search + window.location.hash); } catch (e) {}
    }
})();

(function () {
    if (ANTS_REPLAY_MODE) return;
    var joined = ANTS_PAGE.joinArguments(window.location.search, window.location.protocol === 'https:', window.location.host);
    joined.args.forEach(function (a) { ANTS_ARGS.push(a); });
    if (joined.args.indexOf('--join-url') === -1) {
        var local = ANTS_PAGE.localArguments(window.location.search);
        local.args.forEach(function (a) { ANTS_ARGS.push(a); });
        ANTS_LOCAL_FILE = local.file;
        ANTS_TEST = local.test;
        ANTS_TUTORIAL = !!local.tutorial;
        ANTS_OWN_NAME = local.nameless;
        ANTS_PAGE.startCardArguments(local.args).forEach(function (a) { ANTS_ARGS.push(a); });
    }
})();

function antsShowShape(stage, shape) {
    if (!stage) return;
    stage.setAttribute('data-aspect', shape);
    var vars = ANTS_PAGE.slotVars(shape);
    Object.keys(vars).forEach(function (name) { document.body.style.setProperty(name, vars[name]); });
}

var ANTS_ASPECT_KEY = 'ants.aspect.v3';
var ANTS_ASPECT = '16:9';
var ANTS_ASPECT_SOURCE = 'default';
var ANTS_ADDRESS_OWN = '';

(function () {
    var fromAddress = null, remembered = null;
    try { fromAddress = new URLSearchParams(window.location.search).get('aspect'); } catch (e) {}
    try { remembered = AntsShapes.pickFor(window.localStorage.getItem(ANTS_ASPECT_KEY), AntsShapes.wayOf(window)); } catch (e) {}
    var chosen = ANTS_PAGE.resolveAspect(fromAddress, remembered, AntsShapes.automatic(window));
    if (chosen.source === 'address' && chosen.aspect === remembered) {
        chosen.source = 'remembered';
        ANTS_ADDRESS_OWN = chosen.aspect;
    }
    ANTS_ASPECT = chosen.aspect;
    ANTS_ASPECT_SOURCE = chosen.source;
    ANTS_ARGS.push('--aspect', ANTS_ASPECT);
    antsShowShape(document.getElementById('game-stage'), ANTS_ASPECT);
})();

window.antsSeatKnown = function (seat) {
    if (ANTS_ARGS.indexOf('--join-url') === -1) return;
    var changed = ANTS_PAGE.withSeat(window.location.search, seat);
    if (changed === window.location.search) return;
    try { window.history.replaceState(null, '', window.location.pathname + changed + window.location.hash); } catch (e) {}
};
// ANTS_PAGE_END

function antsReadIniSetting(key) {
    try {
        var raw = window.localStorage.getItem('ants.settings') || '';
        var re = new RegExp('^\\s*' + key.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '\\s*=\\s*([^\\r\\n#;]+)', 'm');
        var m = raw.match(re);
        return m ? m[1].trim() : '';
    } catch (e) {
        return '';
    }
}

function antsWriteIniSetting(key, val) {
    try {
        var raw = window.localStorage.getItem('ants.settings') || '';
        var lines = raw ? raw.split(/\r?\n/) : [];
        var re = new RegExp('^\\s*' + key.replace(/[.*+?^${}()|[\]\\]/g, '\\$&') + '\\s*=');
        var out = [], found = false;
        for (var i = 0; i < lines.length; i++) {
            var ln = lines[i];
            if (re.test(ln)) {
                if (!found) { out.push(key + '=' + val); found = true; }
            } else if (ln.length) {
                out.push(ln);
            }
        }
        if (!found) out.push(key + '=' + val);
        window.localStorage.setItem('ants.settings', out.join('\n') + '\n');
    } catch (e) {}
}

function antsWriteIniAspect(val) {
    antsWriteIniSetting('aspect', val);
}

(function () {
    if (ANTS_ASPECT_SOURCE !== 'default') return;
    var iniAspect = ANTS_PAGE.parseAspect(antsReadIniSetting('aspect'));
    if (iniAspect) {
        ANTS_ASPECT = iniAspect;
        ANTS_ASPECT_SOURCE = 'remembered';
        var idx = ANTS_ARGS.indexOf('--aspect');
        if (idx !== -1 && idx + 1 < ANTS_ARGS.length) ANTS_ARGS[idx + 1] = ANTS_ASPECT;
        antsShowShape(document.getElementById('game-stage'), ANTS_ASPECT);
    }
})();

(function () {
    var q = null;
    try { q = new URLSearchParams(window.location.search); } catch (e) {}
    var rawLighting = q ? String(q.get('lighting') || q.get('ambience') || '').trim().toLowerCase() : '';
    var rawFog = q ? String(q.get('fog') || q.get('fog_mode') || '').trim().toLowerCase() : '';
    var rawQuality = q ? String(q.get('quality') || '').trim().toLowerCase() : '';
    var rawShadows = q ? String(q.get('shadows') || '').trim().toLowerCase() : '';
    var rawFpsLimit = q ? String(q.get('fps_limit') || '').trim().toLowerCase() : '';
    var rawZoomEnabled = q ? String(q.get('zoom_enabled') || '').trim().toLowerCase() : '';
    if (ANTS_REPLAY_MODE) {
        rawQuality = rawQuality || antsReadIniSetting('graphics_quality').toLowerCase();
        rawShadows = rawShadows || antsReadIniSetting('shadows').toLowerCase();
        rawFpsLimit = rawFpsLimit || antsReadIniSetting('fps_limit').toLowerCase();
        rawZoomEnabled = rawZoomEnabled || antsReadIniSetting('zoom_enabled').toLowerCase();
    }
    var rawTeamColors = q ? String(q.get('team_colors') || '').trim() : '';
    if (!ANTS_TUTORIAL && /^(day|sunset|night|twilight|overcast|storm|snow)$/.test(rawLighting)) {
        ANTS_ARGS.push('--lighting', rawLighting);
    }
    if (!ANTS_TUTORIAL && /^(1|true|on|tactical|3state)$/.test(rawFog)) {
        ANTS_ARGS.push('--fog');
    } else if (!ANTS_TUTORIAL && rawFog === 'explored') {
        ANTS_ARGS.push('--explored-start');
    } else if (!ANTS_TUTORIAL && /^(classic|2state)$/.test(rawFog)) {
        ANTS_ARGS.push('--fog-mode', 'classic');
    }
    if (/^(low|medium|high|ultra)$/.test(rawQuality)) {
        ANTS_ARGS.push('--quality', rawQuality);
    }
    if (/^(off|0|false|no)$/.test(rawShadows)) {
        ANTS_ARGS.push('--no-shadows');
    } else if (/^(on|1|true|yes)$/.test(rawShadows)) {
        ANTS_ARGS.push('--shadows', 'on');
    }
    if (/^(unlimited|0|30|60|120|144)$/.test(rawFpsLimit)) {
        ANTS_ARGS.push('--fps-limit', rawFpsLimit === '0' ? 'unlimited' : rawFpsLimit);
    }
    if (/^(off|0|false|no)$/.test(rawZoomEnabled)) {
        ANTS_ARGS.push('--no-zoom');
    } else if (/^(on|1|true|yes)$/.test(rawZoomEnabled)) {
        ANTS_ARGS.push('--zoom-enabled', 'on');
    }
    if (!ANTS_TUTORIAL && rawTeamColors && /^([0-9a-fA-F]{6})?(,([0-9a-fA-F]{6})?){0,3}$/.test(rawTeamColors) && /[0-9a-fA-F]{6}/.test(rawTeamColors)) {
        ANTS_ARGS.push('--team-colors', rawTeamColors);
    }
})();

if (window.AntsRematch) AntsRematch.gamePage({ win: window, doc: document, Net: window.AntsLobbyNet, host: document.getElementById('rematch') });
if (antsSite.onPageStart) antsSite.onPageStart({ win: window, args: ANTS_ARGS, replay: ANTS_REPLAY_MODE, test: !!ANTS_TEST });

// NAME_BEGIN
var NAME_MAX = 32;
function readsAsBot(name) {
    var s = name.toLowerCase().replace(/0/g, 'o');
    return /^[^a-z0-9()\[\]{}<>]*(?:bot|b[^a-z0-9()\[\]{}<>]+o[^a-z0-9()\[\]{}<>]+t)[^a-z0-9()\[\]{}<>]*[(\[{<]/.test(s) ||
        /[(\[{<][^a-z0-9()\[\]{}<>]*(?:bot(?=[^a-z0-9])|b[^a-z0-9()\[\]{}<>]+o[^a-z0-9()\[\]{}<>]+t(?=[^a-z0-9])(?! +[a-z0-9]))/.test(s);
}
function nameCheck(text) {
    var raw = typeof text === 'string' ? text.replace(/[\t\r\n]/g, '') : '';
    var points = AntsNameLetters.codePoints(raw), i;
    for (i = 0; points && i < points.length; i++) { if (!AntsNameLetters.isWireCodePoint(points[i])) points = null; }
    if (!points) return { ok: false, why: 'A name can hold Latin and Cyrillic letters, digits and signs: the game cannot draw other letters yet.' };
    var name = raw.replace(/^ +/, '').replace(/ +$/, '');
    if (AntsNameLetters.codePoints(name).length > NAME_MAX) return { ok: false, why: 'A name has at most ' + NAME_MAX + ' characters.' };
    if (readsAsBot(name)) return { ok: false, why: 'A name like "Bot (...)" or "Pip (bot)" is for computer players. Please choose another name.' };
    return { ok: true, name: name };
}
var NAME_HINT = {
    login: 'This is your Discord name. The other players see it.',
    nick: 'This is your nickname. The other players see it.',
    swap: ' The chat menu switches it between your display name and your username.',
    other: ' Your display name has characters that the game cannot show, so your username is used.',
    guest: 'A guest cannot chat in the lobby or get messages. Log in with Discord to play under your own name.'
};
function runNameStep(ui, person, onDone) {
    var done = false, pressed = false, chosen = null, chosenPass = '', hide = ui.hide;
    ui.hide = function () { done = true; hide.apply(ui, arguments); };
    function go() { if (done || !pressed || chosen === null) return; ui.message.textContent = ''; ui.hide(); onDone(chosen, chosenPass); }
    ui.input.value = '';
    ui.show();
    person.ready(function (name, kind, swap, how, pass) {
        chosen = name; chosenPass = pass || ''; ui.input.value = name;
        ui.said(kind === 'guest' ? 'You join as ' + name + '. ' + NAME_HINT.guest : how === 'nick' ? NAME_HINT.nick : NAME_HINT[kind] + (kind !== 'login' ? '' : how === 'other' ? NAME_HINT.other : swap ? NAME_HINT.swap : ''), how === 'login');
        go();
    });
    function confirm() { pressed = true; go(); }
    ui.button.addEventListener('click', confirm);
    ui.input.addEventListener('keydown', function (e) { if (e.key === 'Enter') { if (e.preventDefault) e.preventDefault(); confirm(); } });
    return confirm;
}
// NAME_END

// REJOINKEY_BEGIN
function rejoinOffer(storage, now, server, room, seat) {
    return window.AntsRejoinKey ? window.AntsRejoinKey.offer(storage, now, server, room, seat) : null;
}
// REJOINKEY_END

// NAMEGATE_BEGIN
function makeNameGate(pending, args, ui, person, own) {
    var open = !pending && !own;
    var waiting = [];
    var gate = {
        pending: function () { return pending && !open; },
        when: function (fn) { if (open) fn(); else waiting.push(fn); },
        open: function () { open = true; var run = waiting; waiting = []; run.forEach(function (fn) { fn(); }); }
    };
    if (pending) {
        runNameStep(ui, person, function (name, pass) {
            args.push('--name', name);
            if (pass) args.push('--name-pass', pass);
            gate.open();
        });
    } else if (own) {
        person.ready(function (name, kind, swap, how, pass) {
            args.push('--name', name);
            if (pass) args.push('--name-pass', pass);
            gate.open();
        });
    }
    return gate;
}
function holdsThisSeat(search, args, storage, now) {
    var at = args.indexOf('--join-url');
    var q;
    try { q = new URLSearchParams(search); } catch (e) { return false; }
    var seat = q.get('seat');
    return at !== -1 && rejoinOffer(storage, now, args[at + 1], q.get('room') || '', /^[0-3]$/.test(seat || '') ? Number(seat) : -1) !== null;
}
// NAMEGATE_END

var ANTS_NAME_GATE = (function () {
    var asks = ANTS_PAGE.asksForName(window.location.search);
    if (asks) {
        try { asks = !holdsThisSeat(window.location.search, ANTS_ARGS, window.localStorage, Date.now()); } catch (e) {}
    }
    var stripped = ANTS_PAGE.withoutName(window.location.search);
    if (stripped !== window.location.search) {
        try { window.history.replaceState(null, '', window.location.pathname + stripped + window.location.hash); } catch (e) {}
    }
    var card = document.getElementById('name-step');
    var ui = {
        input: document.getElementById('name-step-input'),
        button: document.getElementById('name-step-go'),
        message: document.getElementById('name-step-msg'),
        said: function (text, login) {
            var h = document.getElementById('name-step-hint');
            var l = document.getElementById('name-step-login');
            if (h) h.textContent = text;
            if (l) l.hidden = !login;
        },
        show: function () {
            var room = '';
            try { room = new URLSearchParams(window.location.search).get('room') || ''; } catch (e) {}
            var t = document.getElementById('name-step-title');
            if (t) t.textContent = 'Join the match ' + ANTS_PAGE.codeText(room);
            if (card) card.hidden = false;
            try { if (ui.button) ui.button.focus(); } catch (e) {}
        },
        hide: function () { if (card) card.hidden = true; }
    };
    var PN = window.AntsPlayerName, own = !asks && ANTS_OWN_NAME;
    return makeNameGate(asks, ANTS_ARGS, ui, asks || own ? (PN ? PN.forWindow(window, nameCheck, { later: setTimeout, cancel: clearTimeout, random: Math.random }) : { ready: function (fn) { fn('Guest', 'guest', false, ''); } }) : null, own);
})();

// ANTS_REPORT_BEGIN
function antsReportLocalGame() {
    try {
        if (typeof ANTS_TEST !== 'undefined' && ANTS_TEST) return;
        if (typeof ANTS_TUTORIAL !== 'undefined' && ANTS_TUTORIAL) return;
        if (antsSite.localGameReport) antsSite.localGameReport();
    } catch (e) {}
}
// ANTS_REPORT_END

// GPU capability & SwiftShader software renderer detection (sets window.__antsGpuInfo)
function antsIsMobileDevice() {
    try {
        return /android|iphone|ipad|ipod|mobile/i.test(navigator.userAgent || '') ||
            !!(window.matchMedia && window.matchMedia('(pointer: coarse)').matches);
    } catch (e) {
        return false;
    }
}

function antsClassifyGpu(gl) {
    var renderer = '', vendor = '';
    try {
        var dbg = gl.getExtension('WEBGL_debug_renderer_info');
        if (dbg) {
            renderer = String(gl.getParameter(dbg.UNMASKED_RENDERER_WEBGL) || '');
            vendor = String(gl.getParameter(dbg.UNMASKED_VENDOR_WEBGL) || '');
        }
        if (!renderer) renderer = String(gl.getParameter(gl.RENDERER) || '');
        if (!vendor) vendor = String(gl.getParameter(gl.VENDOR) || '');
    } catch (e) {}
    var isSoftware = /swiftshader|software|llvmpipe|basic render|mesa offscreen|warp/i.test(renderer);
    var isMobile = antsIsMobileDevice();
    var isDiscrete = !isMobile && /rtx|gtx|geforce|radeon rx|radeon pro|arc |quadro|titan|apple m[1-9]/i.test(renderer);
    var tier = 1;
    if (isSoftware || isMobile) tier = 0;
    else if (isDiscrete) tier = 3;
    else if (!isMobile) tier = 2;
    var info = { renderer: renderer, vendor: vendor, tier: tier, isSoftware: isSoftware, isMobile: isMobile };
    window.__antsGpuInfo = info;
    if (isSoftware) antsShowSoftwareGpuBanner(renderer);
    return info;
}

function antsShowSoftwareGpuBanner(renderer) {
    var banner = document.getElementById('gpu-warn-banner');
    if (!banner || ANTS_EMBED) return;
    var label = document.getElementById('gpu-warn-renderer');
    if (label && renderer) label.textContent = ' (' + renderer + ')';
    banner.hidden = false;
    var closeBtn = document.getElementById('gpu-warn-close');
    if (closeBtn && !closeBtn.dataset.wired) {
        closeBtn.dataset.wired = '1';
        closeBtn.addEventListener('click', function () { banner.hidden = true; focusGame(); });
    }
}

window.antsMapFiles = window.AntsMapFiles ? window.AntsMapFiles.forPage(window, function () { return typeof Module !== 'undefined' ? Module : null; }, document.getElementById('toast')) : null;

// The downloader holds the existing seat until the game takes it over. Never send Leave.
// LAUNCH_REPORTER_BEGIN
function launchReporter(args, win, list) {
    var net = win.AntsLobbyNet;
    function arg(flag) { var i = args.indexOf(flag); return i < 0 ? '' : args[i + 1]; }
    var url = arg('--join-url'), room = arg('--room'), seat = arg('--seat');
    if (!net || !list || args.indexOf('--launch-sync') < 0 || !url || !room || !/^[0-3]$/.test(seat)) return null;
    function storedKey(storage) {
        if (!rejoinOffer(storage, Date.now(), url, room, Number(seat))) return null;
        return net.bytesOfHex(JSON.parse(storage.getItem('ants.rejoin.' + room + '.' + seat)).k);
    }
    var key;
    try { key = storedKey(win.sessionStorage); } catch (e) {}
    try { if (!key) key = storedKey(win.localStorage); } catch (e) {}
    if (!key) return null;
    var client = new net.LobbyClient({ url: url, code: room, name: arg('--name') || 'Player',
        kind: 'loader', platform: net.PLATFORM_BROWSER, key: key, join: true, keyOnly: true });
    var progress = [0, 0, 0, 0], latest = 0, sent = -5;
    function render() {
        list.textContent = '';
        var state = client.room;
        if (!state || !state.starting) return;
        var fills = net.fillOfPlan(state.plan);
        state.slots.forEach(function (slot, i) {
            var bot = slot.state === net.SLOT.Bot || (slot.state === net.SLOT.Empty && fills[i] !== net.FILL.None);
            if (!bot && slot.state === net.SLOT.Empty) return;
            var pct = bot || (state.inGame & (1 << i)) ? 100 : progress[i];
            var label = pct === 100 ? 'Ready' : pct >= 85 ? 'Initializing' :
                (pct || (slot.platform & net.PLATFORM_BROWSER)) ? 'Downloading' : 'Launching';
            var row = list.ownerDocument.createElement('div');
            function cell(tag, text) {
                var el = list.ownerDocument.createElement(tag);
                el.textContent = text;
                row.appendChild(el);
                return el;
            }
            cell('b', 'P' + (i + 1));
            cell('span', slot.name || 'Bot');
            var bar = cell('progress', pct + '%');
            bar.max = 100;
            bar.value = pct;
            cell('small', label + ' ' + pct + '%');
            list.appendChild(row);
        });
    }
    function report(pct) {
        latest = Math.max(latest, pct);
        if (latest === sent || (latest - sent < 5 && latest !== 85 && latest !== 99)) return;
        if (client.sendBytes(new Uint8Array([net.MSG.LaunchProgress, latest]))) sent = latest;
    }
    client.on('welcome', function () { sent = -5; report(latest); });
    client.on('room', render);
    client.on('progress', function (values) { progress = values; render(); });
    client.connect();
    return { report: report, close: function () { client.drop(); } };
}

// LAUNCH_REPORTER_END
var antsLaunch = launchReporter(ANTS_ARGS, window, document.getElementById('launch-players'));
var Module = {
    arguments: ANTS_ARGS,
    preRun: [],
    postRun: [function () {
        if (antsLaunch) antsLaunch.close();
        isReadyToPlay = true;
        if (typeof antsSyncAspect === 'function') antsSyncAspect();
        if (typeof layoutBox === 'function') layoutBox(true);
        if (window.antsInputDevice && typeof window.antsInputDevice.syncModule === 'function') window.antsInputDevice.syncModule(Module);
        if (typeof antsLoadGameMenu === 'function') antsLoadGameMenu();
        clearTimeout(window.antsStartWatchdog);
        if (progressContainer) progressContainer.style.display = 'none';
        hideLoadingScreen();
        if (antsSite.gameStarted && window.performance && performance.now) antsSite.gameStarted(performance.now());
    }],
    getPreloadedPackage: function (name, size) {
        var bytes = antsDataPackage;
        if (bytes && /(?:^|\/)index\.data(?:\?|$)/.test(String(name)) && (!(size > 0) || bytes.byteLength === size)) {
            antsDataPackage = null;
            return bytes;
        }
        return null;
    },
    locateFile: function (path, prefix) {
        return ANTS_PAGE.assetUrl(path, prefix, ANTS_ASSET_HASHES, ANTS_ASSET_ORIGIN, ANTS_BUILD_VER);
    },
    onAbort: function (what) {
        console.error('[Emscripten Abort]:', what);
        showCacheError();
    },
    print: function (text) { console.log(text); },
    printErr: function (text) {
        console.error(text);
        if (text && (text.indexOf('null function') !== -1 || text.indexOf('RuntimeError') !== -1 ||
            text.indexOf('ASM_CONSTS') !== -1 || text.indexOf('is not a function') !== -1)) {
            showCacheError();
        }
    },
    canvas: (function () {
        var c = document.getElementById('canvas');
        if (c && typeof c.getContext === 'function') {
            var origGetContext = c.getContext;
            c.getContext = function (type, attrs) {
                if (type === 'webgl2' || type === 'webgl') {
                    var merged = {};
                    if (attrs && typeof attrs === 'object') {
                        for (var k in attrs) {
                            if (Object.prototype.hasOwnProperty.call(attrs, k)) merged[k] = attrs[k];
                        }
                    }
                    // Disable 4x MSAA on WebGL2 default FBO 0: FXAA / linear blit handles AA cleanly
                    // without paying 4x MSAA color+depth+resolve bandwidth on every pixel.
                    merged.powerPreference = 'high-performance';
                    merged.antialias = false;
                    merged.alpha = false;
                    // Keep desynchronized false on all browsers to prevent compositor black flashes
                    // when frame times cross vsync (ANGLE/D3D11 on Windows, Android, macOS, iOS, Firefox).
                    merged.desynchronized = false;
                    var ctx = origGetContext.call(this, type, merged);
                    if (ctx && !window.__antsGpuInfo) antsClassifyGpu(ctx);
                    return ctx;
                }
                return origGetContext.apply(this, arguments);
            };
        }
        if (c) {
            c.addEventListener('webglcontextlost', function (e) {
                antsQuietly(function () { alert('WebGL context lost. Please reload the page.'); });
                e.preventDefault();
            }, false);
        }
        return c;
    })(),
    setStatus: function (text) {
        if (!statusElement) return;
        var m = text.match(/([^(]+)\((\d+(\.\d+)?)\/(\d+)\)/);
        if (m) {
            var current = parseFloat(m[2]), total = parseFloat(m[4]);
            var pct = Math.round((current / total) * 100);
            if (progressContainer) progressContainer.style.display = 'block';
            if (progressFill) progressFill.style.width = pct + '%';
            statusElement.textContent = 'Downloading data (' + pct + '%)...';
        } else if (text) {
            statusElement.textContent = text;
        }
    },
    totalDependencies: 0,
    monitorRunDependencies: function (left) {
        this.totalDependencies = Math.max(this.totalDependencies, left);
        if (antsLaunch && this.totalDependencies) antsLaunch.report(90 + Math.floor(9 * (1 - left / this.totalDependencies)));
        if (left) Module.setStatus('Preparing dependencies (' + (this.totalDependencies - left) + '/' + this.totalDependencies + ')...');
    }
};

function clearCacheAndReload() {
    if (window.antsPlayerLeave && typeof window.antsPlayerLeave.disarm === 'function') window.antsPlayerLeave.disarm();
    if ('caches' in window) {
        caches.keys().then(function (names) { names.forEach(function (name) { caches.delete(name); }); });
    }
    try { localStorage.clear(); sessionStorage.clear(); } catch (e) {}
    window.location.href = '/?clear_cache=' + Date.now();
}

function showCacheError() {
    if (typeof window.antsHubHereLook === 'function') window.antsHubHereLook();
    if (progressContainer) progressContainer.style.display = 'none';
    if (splashOverlay) splashOverlay.classList.add('failed');
    if (statusElement) {
        while (statusElement.firstChild) statusElement.removeChild(statusElement.firstChild);
        var box = document.createElement('div');
        box.className = 'load-failure';
        var title = document.createElement('div');
        title.className = 'load-failure-title';
        title.textContent = 'Browser Cache Mismatch Detected';
        var detail = document.createElement('div');
        detail.className = 'load-failure-detail';
        detail.textContent = 'Your browser loaded an older script from disk cache that mismatches the new game binary.';
        var btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'btn sm';
        btn.textContent = 'Clear Cache & Update';
        btn.addEventListener('click', clearCacheAndReload);
        box.appendChild(title);
        box.appendChild(detail);
        box.appendChild(btn);
        statusElement.appendChild(box);
    }
}

function showDownloadError(error, what, gone) {
    if (isReadyToPlay) return;
    if (typeof window.antsHubHereLook === 'function') window.antsHubHereLook();
    if (progressContainer) progressContainer.style.display = 'none';
    if (splashOverlay) {
        splashOverlay.classList.add('failed');
        splashOverlay.style.display = 'flex';
        splashOverlay.style.opacity = '1';
    }
    if (!statusElement) return;
    while (statusElement.firstChild) statusElement.removeChild(statusElement.firstChild);
    var program = what === 'program', map = what === 'map';
    var box = document.createElement('div');
    box.id = 'load-failure';
    box.className = 'load-failure';
    var title = document.createElement('div');
    title.className = 'load-failure-title';
    title.textContent = program ? 'The game could not be started' : map ? 'The map could not be downloaded' : "The game's data could not be downloaded";
    var detail = document.createElement('div');
    detail.className = 'load-failure-detail';
    detail.textContent = map
        ? String(error && error.message || '').substring(0, 200) + (gone ? ' Choose another map.' : ' Loading the page again usually helps.')
        : (program ? 'A file of the game could not be loaded or it did not start' : 'The connection failed or the browser could not keep the file') +
          (error && error.message ? ' (' + String(error.message).substring(0, 120) + ')' : '') + '. Loading the page again usually helps.';
    var button = document.createElement('button');
    button.type = 'button';
    button.className = 'btn sm';
    button.textContent = gone ? 'Menu' : 'Reload';
    button.addEventListener('click', function () { if (gone) window.location.assign('/'); else window.location.reload(); });
    box.appendChild(title);
    box.appendChild(detail);
    box.appendChild(button);
    statusElement.appendChild(box);
}

window.addEventListener('error', function (e) {
    var msg = (e && e.message) ? e.message : String(e);
    if (msg.indexOf('NetworkError for:') !== -1) { showDownloadError(new Error('NetworkError'), 'data'); return; }
    if (msg.indexOf('null function') !== -1 || msg.indexOf('RuntimeError') !== -1 ||
        msg.indexOf('ASM_CONSTS') !== -1 || msg.indexOf('is not a function') !== -1 || msg.indexOf('TypeError') !== -1) {
        showCacheError();
    }
});

window.addEventListener('unhandledrejection', function (e) {
    var reason = e && e.reason;
    console.error('[page] unhandled promise rejection:', reason);
    if (isReadyToPlay || (splashOverlay && splashOverlay.classList.contains('failed'))) return;
    showDownloadError(reason && reason.message ? reason : new Error(String(reason)), 'program');
});

Module.setStatus('Downloading game data package...');

function focusGame() {
    try { if (canvas) canvas.focus({ preventScroll: true }); } catch (e) {}
}

function hideLoadingScreen() {
    if (!splashOverlay) return;
    splashOverlay.classList.remove('failed');
    splashOverlay.style.opacity = '0';
    setTimeout(function () { splashOverlay.style.display = 'none'; }, 300);
    focusGame();
}

(function () {
    var box = document.getElementById('game-container');
    if (!box) return;
    ['pointerdown', 'mousedown'].forEach(function (name) {
        box.addEventListener(name, focusGame, { capture: true, once: true });
    });
})();

// Prevent browser Tab focus-theft while the game canvas is active so Hold-Tab scoreboard works on Web.
(function () {
    window.addEventListener('keydown', function (e) {
        if (e.key !== 'Tab' || e.ctrlKey || e.altKey || e.metaKey) return;
        var active = document.activeElement;
        if (active) {
            var tag = (active.tagName || '').toUpperCase();
            if (tag === 'INPUT' || tag === 'TEXTAREA' || tag === 'SELECT' || active.isContentEditable) return;
        }
        var canvas = document.getElementById('canvas');
        if (!canvas || canvas.offsetParent === null) return;
        e.preventDefault();
    }, true);
})();

// Web Audio autoplay unlock
// ANTS_UNLOCK_BEGIN
(function () {
    var events = ['pointerdown', 'mousedown', 'touchend', 'click', 'keydown'];
    var armed = false, watched = null;
    function audioContext() { return (typeof Module !== 'undefined' && Module.SDL2 && Module.SDL2.audioContext) || null; }
    function arm() { if (armed) return; armed = true; events.forEach(function (name) { window.addEventListener(name, onPress, true); }); }
    function disarm() { armed = false; events.forEach(function (name) { window.removeEventListener(name, onPress, true); }); }
    function check() {
        var ctx = audioContext();
        if (ctx && ctx !== watched && ctx.addEventListener) { watched = ctx; ctx.addEventListener('statechange', check); }
        if (ctx && ctx.state === 'running') disarm(); else arm();
    }
    function onPress() {
        var ctx = audioContext();
        if (ctx && ctx.state !== 'running') {
            try { var r = ctx.resume(); if (r && r.then) r.then(check, check); } catch (e) {}
        }
        check();
    }
    arm();
    // Back from another tab, a minimised window or the back/forward cache: a browser may have stopped the context meanwhile. Ask for it at once (the piece goes on where
    // it stopped); a browser that wants a gesture refuses, and the next press does it
    function onReturn() {
        if (document.hidden) return;
        var ctx = audioContext();
        if (ctx && ctx.state !== 'running' && ctx.state !== 'closed') {
            try { var r = ctx.resume(); if (r && r.then) r.then(check, check); } catch (e) {}
        }
        check();
    }
    document.addEventListener('visibilitychange', onReturn);
    window.addEventListener('pageshow', onReturn);
})();
// ANTS_UNLOCK_END

// ANTS_QUIET_BEGIN
function antsQuietly(ask) {
    var ctx = null, paused = false;
    try { ctx = (typeof Module !== 'undefined' && Module.SDL2 && Module.SDL2.audioContext) || null; } catch (e) { ctx = null; }
    if (ctx && ctx.state === 'running' && ctx.suspend) {
        try { var stop = ctx.suspend(); paused = true; if (stop && stop.catch) stop.catch(function () {}); } catch (e) {}
    }
    try { return ask(); } finally {
        if (paused) { try { var go = ctx.resume(); if (go && go.catch) go.catch(function () {}); } catch (e) {} }
    }
}
// ANTS_QUIET_END

// Background Web Worker pump (keeps lockstep networking alive when tab is hidden)
(function () {
    function wake() {
        try {
            if (document.hidden && isReadyToPlay && typeof Module !== 'undefined' && Module._ants_background_pump) {
                Module._ants_background_pump();
            }
        } catch (e) { stop(); }
    }
    function stop() {
        if (window.antsBackgroundWorker) { window.antsBackgroundWorker.terminate(); window.antsBackgroundWorker = null; }
        if (window.antsBackgroundTimer) { clearInterval(window.antsBackgroundTimer); window.antsBackgroundTimer = null; }
    }
    try {
        var source = 'setInterval(function () { postMessage(0); }, 250);';
        window.antsBackgroundWorker = new Worker(URL.createObjectURL(new Blob([source], { type: 'text/javascript' })));
        window.antsBackgroundWorker.onmessage = wake;
    } catch (e) {
        window.antsBackgroundWorker = null;
        window.antsBackgroundTimer = setInterval(wake, 250);
    }
})();

// ANTS_UPDATE_BEGIN
(function () {
    var over = false, previous = window.antsMatchOver;
    window.antsMatchOver = function () {
        try { if (typeof previous === 'function') return previous.apply(this, arguments); } finally { over = true; window.__antsMatchOver = true; }
        return undefined;
    };
    if (window.AntsUpdate) window.AntsUpdate.page({
        quiet: function () {
            var playing = false;
            try { playing = typeof Module !== 'undefined' && !!Module._ants_match_running && Module._ants_match_running() === 1; } catch (err) {}
            return !isReadyToPlay || ANTS_LIVE_MODE || playing || (ANTS_ARGS.indexOf('--join-url') !== -1 && !over);
        },
        moved: function () { if (typeof relayout === 'function') relayout(false); }
    });
})();
// ANTS_UPDATE_END

// ALERTS_BEGIN
try {
    if (window.AntsAlertCore && !ANTS_REPLAY_MODE) {
        window.AntsAlertCore.watchMatch({
            win: window, doc: document,
            ask: function (what) { return Module._ants_probe ? Module._ants_probe(what) : -1; },
            ready: function () { return isReadyToPlay; },
            every: function (look) {
                var w = window.antsBackgroundWorker;
                if (!w || !w.addEventListener) throw new Error('no worker');
                w.addEventListener('message', look);
            }
        });
    }
} catch (err) {}
// ALERTS_END

// WAKE_LOCK_BEGIN
try {
    if (window.AntsWakeLock) {
        window.AntsWakeLock.forPage({
            win: window, doc: document, nav: navigator, replay: ANTS_REPLAY_MODE,
            ready: function () { return isReadyToPlay; },
            matchRunning: function () { return Module._ants_match_running ? Module._ants_match_running() : -1; },
            replayState: function () { return Module._ants_replay_get ? Module._ants_replay_get(0) : -1; }
        });
    }
} catch (err) { /* the page goes on without it: what follows must not wait for a screen lock */ }
// WAKE_LOCK_END

window.antsCustomChords = [];
function antsRefreshCustomChords() {
    var list = [];
    try {
        var raw = window.localStorage.getItem('ants.settings') || '';
        raw.split('\n').forEach(function (line) {
            var clean = line.replace(/\r$/, '');
            if (clean.indexOf('hotkey_') !== 0) return;
            var eq = clean.indexOf('=');
            if (eq <= 0) return;
            var val = clean.slice(eq + 1).trim().toLowerCase();
            if (val) list.push(val);
        });
    } catch (e) {}
    window.antsCustomChords = list;
}
antsRefreshCustomChords();

function antsResetWebGamePrefs() {
    try {
        if (typeof antsLock !== 'undefined' && antsLock && antsLock.set) antsLock.set(true);
        if (window.antsVirtualPad) window.antsVirtualPad.set(false);
        if (window.antsInputDevice && typeof window.antsInputDevice.set === 'function') window.antsInputDevice.set('kbm', false);
        if (typeof antsTouchKeys !== 'undefined' && antsTouchKeys && antsTouchKeys.set) antsTouchKeys.set(true);
        if (window.AntsShapes && typeof antsPickShape === 'function') antsPickShape(window.AntsShapes.AUTO);
        if (typeof window.antsPickWebResolution === 'function') {
            var defWebRes = (window.AntsShapes && window.AntsShapes.DEFAULT_WEB_RESOLUTION) || 'auto';
            window.antsPickWebResolution(defWebRes, false);
        }
        var st = window.localStorage;
        if (st) {
            var aspectKey = typeof ANTS_ASPECT_KEY === 'string' ? ANTS_ASPECT_KEY : 'ants.aspect.v3';
            ['ants_uncles_game_settings_v1', 'ants_chat_chime_muted_v1', 'ants_chat_sound_pack_v1', 'ants_sidebar_width', 'ants_chat_height', 'ants.chat.animate', 'ants.alerts.v1', 'ants.cam', 'ants.mapview', 'ants.lobby.gameType', 'ants.web_res.v1', aspectKey].forEach(function (k) {
                st.removeItem(k);
            });
            var rawClient = st.getItem('ants_uncles_settings_v2');
            if (rawClient) {
                var parsed = JSON.parse(rawClient);
                var kept = {};
                if (parsed && typeof parsed.playerName === 'string' && parsed.playerName.trim()) kept.playerName = parsed.playerName;
                if (parsed && parsed.usernameConfigured !== undefined) kept.usernameConfigured = Boolean(parsed.usernameConfigured);
                if (Object.keys(kept).length) st.setItem('ants_uncles_settings_v2', JSON.stringify(kept));
                else st.removeItem('ants_uncles_settings_v2');
            }
        }
    } catch (e) {}
    try {
        if (window.location && typeof window.location.search === 'string' && window.history && typeof window.history.replaceState === 'function') {
            var qs = new URLSearchParams(window.location.search);
            var changed = false;
            ['quality', 'shadows', 'fps_limit', 'zoom_enabled'].forEach(function (param) {
                if (qs.has(param)) {
                    qs.delete(param);
                    changed = true;
                }
            });
            if (changed) {
                var nextSearch = qs.toString();
                window.history.replaceState(
                    window.history.state || null,
                    '',
                    (window.location.pathname || '') + (nextSearch ? '?' + nextSearch : '') + (window.location.hash || '')
                );
            }
        }
    } catch (e) {}
    antsRefreshCustomChords();
}

function antsOnMenuSettingChanged(key, value) {
    var param = key === 'graphics_quality' ? 'quality' : (key === 'shadows' ? 'shadows' : (key === 'fps_limit' ? 'fps_limit' : (key === 'zoom_enabled' ? 'zoom_enabled' : '')));
    if (param) {
        try {
            var qs = new URLSearchParams(window.location.search);
            var hadParam = qs.has(param);
            var hadShadows = key === 'graphics_quality' && qs.has('shadows');
            if (hadParam || hadShadows) {
                qs.delete(param);
                if (key === 'graphics_quality') qs.delete('shadows');
                var nextSearch = qs.toString();
                window.history.replaceState(null, '', window.location.pathname + (nextSearch ? '?' + nextSearch : '') + window.location.hash);
            }
        } catch (e) {}
    }
    // Keep the web lobby JSON mirror and authenticated cloud settings (/hub/settings) in sync with
    // in-game menu edits (e.g. Map scroll speed) so returning to the lobby never reverts them.
    if (value === undefined || value === null) return;
    var patch = null;
    var num = Number(value);
    if (key === 'scroll' && isFinite(num)) patch = { scrollSpeed: Math.max(0, Math.min(99, Math.round(num))) };
    else if (key === 'cursor_size' && isFinite(num)) patch = { cursorSize: Math.max(0, Math.min(99, Math.round(num))) };
    else if (key === 'master' && isFinite(num)) patch = { master: Math.max(0, Math.min(100, Math.round(num))) };
    else if (key === 'effects' && isFinite(num)) patch = { soundVolume: Math.max(0, Math.min(100, Math.round(num))) };
    else if (key === 'music' && isFinite(num)) patch = { musicVolume: Math.max(0, Math.min(100, Math.round(num))) };
    else if (key === 'weather_volume' && isFinite(num)) patch = { weatherVolume: Math.max(0, Math.min(100, Math.round(num))) };
    else if (key === 'cant_go_volume' && isFinite(num)) patch = { cantGoVolume: Math.max(0, Math.min(100, Math.round(num))) };
    else if (key === 'mute') patch = { mute: !!value };
    else if (key === 'zoom_enabled') patch = { zoomEnabled: !!value };
    else if (key === 'show_fps') patch = { showFps: !!value };
    else if (key === 'show_ping') patch = { showPing: !!value };
    else if (key === 'health_changes') patch = { healthChanges: !!value };
    else if (key === 'auto_play_potg') patch = { autoPlayPotg: !!value };
    else if (key === 'attack_alerts') patch = { attackAlerts: !!value };
    else if (key === 'hide_tutorial_banner') patch = { hideTutorialBanner: !value };
    else if (key === 'chat') patch = { chat: !!value };
    else if (key === 'ant_health' && ['hurt', 'all', 'off'][num]) patch = { antHealth: ['hurt', 'all', 'off'][num] };
    else if (key === 'ant_health_style' && ['bar', 'number'][num]) patch = { antHealthStyle: ['bar', 'number'][num] };
    else if (key === 'chat_filter' && ['all', 'team'][num]) patch = { chatFilter: ['all', 'team'][num] };
    if (!patch) return;
    try {
        if (window.localStorage) {
            var rawMirror = window.localStorage.getItem('ants_uncles_game_settings_v1');
            if (rawMirror) {
                var parsedMirror = JSON.parse(rawMirror);
                if (parsedMirror && typeof parsedMirror === 'object' && !Array.isArray(parsedMirror)) {
                    for (var pk in patch) if (Object.prototype.hasOwnProperty.call(patch, pk)) parsedMirror[pk] = patch[pk];
                    window.localStorage.setItem('ants_uncles_game_settings_v1', JSON.stringify(parsedMirror));
                }
            }
        }
    } catch (e) {}
    try {
        if (typeof window.fetch === 'function') {
            window.fetch('/hub/settings', {
                method: 'PUT',
                credentials: 'same-origin',
                cache: 'no-store',
                keepalive: true,
                headers: { 'Accept': 'application/json', 'Content-Type': 'application/json' },
                body: JSON.stringify(patch)
            }).catch(function () {});
        }
    } catch (e) {}
}

function antsLoadGameMenu(again) {
    var script = document.createElement('script'), toast = document.getElementById('toast');
    script.src = 'game_menu.js?v=' + ANTS_BUILD_VER;
    script.onload = function () {
        if (!window.AntsGameMenu) return;
        window.AntsGameMenu.forPage({
            doc: document, win: window, shapes: window.AntsShapes,
            picker: function (opts) { return window.AntsShapePicker.create(window.AntsShapes, opts); },
            isAutomatic: function () { return ANTS_ASPECT_SOURCE === 'default'; },
            automatic: antsAutomatic, onShape: antsOnShape, pickShape: antsPickShape,
            getWebResolution: window.antsGetWebResolution, pickWebResolution: window.antsPickWebResolution,
            onWebResolution: window.antsOnWebResolution, webResolutionState: window.antsGetWebResolutionState,
            lock: antsLock, stage: stageElement, canvas: canvas, toast: toast,
            query: '?v=' + ANTS_BUILD_VER, module: function () { return Module; },
            ready: function () { return isReadyToPlay; }, replay: ANTS_REPLAY_MODE,
            live: ANTS_LIVE_MODE, online: ANTS_ARGS.indexOf('--join-url') !== -1,
            version: (document.getElementById('game-version') || {}).textContent || '',
            isFullscreen: isFullscreen, enter: enterFullscreen, leave: leaveFullscreen,
            isLocked: isLocked, releaseLock: releaseLock, requestLock: requestLock,
            onHotkeysChanged: antsRefreshCustomChords, onSettingChanged: antsOnMenuSettingChanged,
            resetPagePrefs: antsResetWebGamePrefs, touchKeys: antsTouchKeys,
            inputDevice: window.antsInputDevice,
            cancelsKey: ANTS_PAGE.cancelsBrowserKey
        });
    };
    script.onerror = function () {
        script.remove();
        if (again) {
            if (toast) { toast.textContent = 'The settings menu could not load. Reload the page to try again.'; toast.hidden = false; }
        } else {
            setTimeout(function () { antsLoadGameMenu(true); }, 2500);
        }
    };
    document.head.appendChild(script);
}

// Stamp formatting for hidden build metadata
(function () {
    var ver = document.getElementById('game-version');
    if (ver && ver.textContent.indexOf('@') !== -1) {
        var line = document.getElementById('game-version-line');
        if (line) line.style.display = 'none';
    }
    var buildId = document.getElementById('game-build-id'), buildDate = document.getElementById('game-build-date');
    if (buildId && buildId.textContent.indexOf('@') !== -1) {
        var build = document.getElementById('game-build');
        if (build) build.style.display = 'none';
    } else if (buildDate && buildDate.textContent.indexOf('@') !== -1) {
        buildDate.style.display = 'none';
    } else if (buildDate && window.AntsTime) {
        AntsTime.stampNode(buildDate);
    }
})();

// index.data resilient download + retry + captive-portal validation + index.js bootstrap
window.antsStartDataDownload = function () {
    var DATA_URL = Module.locateFile('index.data', '');
    var RETRY_DELAYS = [400, 1200, 3000];
    var DEFAULT_SIZE = 55600000;
    var START_TIMEOUT_MS = (typeof window.ANTS_START_TIMEOUT_MS === 'number' && window.ANTS_START_TIMEOUT_MS > 0) ? window.ANTS_START_TIMEOUT_MS : 60000;
    var SCRIPT_URL = Module.locateFile('index.js', '');
    var SAME_ORIGIN_DATA_URL = ANTS_PAGE.assetUrl('index.data', '', ANTS_ASSET_HASHES, '', ANTS_BUILD_VER);
    var SAME_ORIGIN_SCRIPT_URL = ANTS_PAGE.assetUrl('index.js', '', ANTS_ASSET_HASHES, '', ANTS_BUILD_VER);
    var IS_CROSS_ORIGIN_ASSET = !!(ANTS_ASSET_ORIGIN && ANTS_ASSET_ORIGIN !== window.location.origin);
    function isCrossOriginUrl(url) {
        return IS_CROSS_ORIGIN_ASSET && String(url || '').indexOf(ANTS_ASSET_ORIGIN + '/') === 0;
    }

    var scriptFallbackTried = false;
    function loadGameScript(url) {
        var s = document.createElement('script');
        s.async = true;
        if (isCrossOriginUrl(url)) s.crossOrigin = 'anonymous';
        s.onerror = function () {
            if (!scriptFallbackTried && isCrossOriginUrl(url) && SAME_ORIGIN_SCRIPT_URL && SAME_ORIGIN_SCRIPT_URL !== url) {
                scriptFallbackTried = true;
                loadGameScript(SAME_ORIGIN_SCRIPT_URL);
                return;
            }
            showDownloadError(new Error('index.js could not be loaded'), 'program');
        };
        s.setAttribute('src', url);
        document.body.appendChild(s);
    }

    function startGame() {
        if (antsLaunch) antsLaunch.report(85);
        loadGameScript(SCRIPT_URL);
        if (statusElement && !isReadyToPlay) statusElement.textContent = 'Starting the game...';
        window.antsStartWatchdog = setTimeout(function () {
            if (!isReadyToPlay) showDownloadError(new Error('the game did not start within ' + Math.round(START_TIMEOUT_MS / 1000) + ' s'), 'program');
        }, START_TIMEOUT_MS);
    }

    function begin() {
        if (ANTS_REPLAY_MODE && typeof window.antsAfterReplay === 'function') {
            window.antsAfterReplay(function () { ANTS_NAME_GATE.when(startGame); });
        } else if (ANTS_TEST && window.AntsTestGame && !window.AntsTestGame.begin(ANTS_TEST, window, function () { return Module; })) {
            /* test_game card explains why it cannot start */
        } else if (window.AntsMapFiles) {
            window.AntsMapFiles.beforeLocalGame(window.antsMapFiles, ANTS_LOCAL_FILE, function () { return Module; },
                function (text, gone) { showDownloadError(new Error(text), 'map', gone); },
                function () { ANTS_NAME_GATE.when(startGame); });
        } else {
            ANTS_NAME_GATE.when(startGame);
        }
    }

    if (!window.fetch || !window.Promise || !window.Uint8Array) { begin(); return; }

    function rememberedSize() {
        if (ANTS_DATA_SIZE > 0) return ANTS_DATA_SIZE;
        try {
            var n = parseInt(window.localStorage.getItem('ants.datasize'), 10);
            if (n > 1000000 && n < 400000000) return n;
        } catch (e) {}
        return DEFAULT_SIZE;
    }
    function remember(size) {
        try { window.localStorage.setItem('ants.datasize', String(size)); } catch (e) {}
    }
    // Reserve ten points for the parallel WASM fetch, the rest for the streamed data package.
    var dataPoints = 0, wasmPoints = 0;
    function showProgress(got, total) {
        dataPoints = Math.floor(74 * got / total);
        if (antsLaunch) antsLaunch.report(dataPoints + wasmPoints);
        var pct = Math.max(0, Math.min(99, Math.floor(got * 100 / total)));
        if (progressContainer) progressContainer.style.display = 'block';
        if (progressFill) progressFill.style.width = pct + '%';
        if (statusElement) statusElement.textContent = 'Downloading data (' + pct + '%)...';
    }
    function join(chunks, total) {
        var out = new Uint8Array(total), at = 0;
        chunks.forEach(function (c) { out.set(c, at); at += c.length; });
        return out.buffer;
    }
    function fetchOnce(attempt) {
        var url = (isCrossOriginUrl(DATA_URL) && attempt >= 2 && SAME_ORIGIN_DATA_URL) ? SAME_ORIGIN_DATA_URL : DATA_URL;
        var crossOrigin = isCrossOriginUrl(url);
        return fetch(url, { cache: attempt === 0 ? 'default' : 'no-store', credentials: crossOrigin ? 'omit' : 'same-origin' }).then(function (response) {
            if (!response.ok) throw new Error('HTTP ' + response.status);
            var contentType = response.headers.get('content-type') || '';
            var early = ANTS_PAGE.badDownload(contentType, null, ANTS_DATA_SIZE);
            if (early) throw new Error(early);
            var declared = ANTS_PAGE.declaredStreamLength(
                response.headers.get('content-length'),
                response.headers.get('content-encoding'),
                crossOrigin,
                ANTS_DATA_SIZE
            );
            var total = declared || rememberedSize();
            function checked(bytes) {
                var bad = ANTS_PAGE.badDownload(contentType, bytes.byteLength, ANTS_DATA_SIZE);
                if (bad) throw new Error(bad);
                return bytes;
            }
            if (!response.body || !response.body.getReader) return response.arrayBuffer().then(checked);
            var reader = response.body.getReader(), chunks = [], got = 0;
            function pump() {
                return reader.read().then(function (r) {
                    if (r.done) {
                        if (got === 0 || (declared && got !== declared)) throw new Error('the download ended early (' + got + ' bytes)');
                        return checked(join(chunks, got));
                    }
                    chunks.push(r.value);
                    got += r.value.length;
                    showProgress(got, Math.max(total, got + 1));
                    return pump();
                });
            }
            return pump();
        });
    }
    function warm(url) {
        try { fetch(url, { credentials: isCrossOriginUrl(url) ? 'omit' : 'same-origin' }).then(function (r) { if (r.ok) return r.arrayBuffer(); }).then(function (bytes) {
            if (bytes && antsLaunch) { wasmPoints = 10; antsLaunch.report(dataPoints + wasmPoints); }
        }).catch(function () {}); } catch (e) {}
    }
    function preloadScript(url) {
        try {
            var link = document.createElement('link');
            link.rel = 'preload';
            link.as = 'script';
            if (isCrossOriginUrl(url)) link.crossOrigin = 'anonymous';
            link.href = url;
            document.head.appendChild(link);
        } catch (e) {}
    }

    var log = window.antsDownloadLog = [];
    warm(Module.locateFile('index.wasm', ''));
    preloadScript(SCRIPT_URL);
    ANTS_PAGE.downloadWithRetries(
        function (attempt) {
            return fetchOnce(attempt).then(
                function (bytes) { log.push({ attempt: attempt, ok: true, bytes: bytes.byteLength }); return bytes; },
                function (error) { log.push({ attempt: attempt, ok: false, error: String(error && error.message ? error.message : error) }); throw error; }
            );
        },
        RETRY_DELAYS,
        function (ms) { return new Promise(function (resolve) { setTimeout(resolve, ms); }); },
        function (attempt, error) {
            console.warn('[download] the game data failed (try ' + (attempt + 1) + ' of ' + (RETRY_DELAYS.length + 1) + '): ' + (error && error.message ? error.message : error));
            if (progressContainer) progressContainer.style.display = 'none';
            if (statusElement) statusElement.textContent = 'The download failed, trying again (' + (attempt + 2) + ' of ' + (RETRY_DELAYS.length + 1) + ')...';
        }
    ).then(function (bytes) {
        remember(bytes.byteLength);
        if (progressFill) progressFill.style.width = '100%';
        antsDataPackage = bytes;
        if (ANTS_NAME_GATE.pending() && statusElement) statusElement.textContent = 'The game is ready. Choose your name to join the match.';
        begin();
    }, function (error) {
        console.error('[download] the game data could not be downloaded:', error);
        showDownloadError(error, 'data');
    });
};

// Account-tied cross-device active match rejoin sync (Issue #90).
// Triggered by WASM Application::hook_rejoin_store when a seat key is saved or forgotten.
// Guests receive 401 from /hub/active-match, which is silently ignored; seat keys are never logged.
(function () {
    var ROOM_RE = /^[A-Za-z0-9_-]{1,32}$/;
    var KEY_RE = /^[0-9a-fA-F]{32}$/;

    window.antsRejoinKeySaved = function (room, seat, server, mapName) {
        try {
            if (typeof window.fetch !== 'function' || !window.localStorage) return;
            var r = typeof room === 'string' ? room.trim() : '';
            var s = Number(seat);
            if (!ROOM_RE.test(r) || !isFinite(s) || Math.floor(s) !== s || s < 0 || s > 3) return;
            var raw = window.localStorage.getItem('ants.rejoin.' + r + '.' + s);
            if (!raw) return;
            try {
                if (window.sessionStorage) {
                    window.sessionStorage.setItem('ants.rejoin.' + r + '.' + s, raw);
                }
            } catch (e) {}
            var parsed = JSON.parse(raw);
            if (!parsed || typeof parsed.k !== 'string' || !KEY_RE.test(parsed.k) || /^0+$/.test(parsed.k)) return;
            var payload = {
                room: r,
                seat: s,
                seat_key: parsed.k.toLowerCase(),
                server: typeof server === 'string' && server ? server : (typeof parsed.s === 'string' ? parsed.s : '/ws'),
                map: typeof mapName === 'string' ? mapName.trim().slice(0, 64) : ''
            };
            window.fetch('/hub/active-match', {
                method: 'POST',
                credentials: 'same-origin',
                cache: 'no-store',
                keepalive: true,
                headers: {
                    'Content-Type': 'application/json',
                    'X-Ants-Active-Match': '1'
                },
                body: JSON.stringify(payload)
            }).catch(function () {});
        } catch (e) {}
    };

    window.antsRejoinKeyForgotten = function (room, seat) {
        try {
            if (typeof window.fetch !== 'function') return;
            var r = typeof room === 'string' ? room.trim() : '';
            if (!ROOM_RE.test(r)) return;
            var s = Number(seat);
            if (isFinite(s) && Math.floor(s) === s && s >= 0 && s <= 3) {
                try {
                    if (window.sessionStorage) {
                        window.sessionStorage.removeItem('ants.rejoin.' + r + '.' + s);
                    }
                } catch (e) {}
            }
            window.fetch('/hub/active-match', {
                method: 'DELETE',
                credentials: 'same-origin',
                cache: 'no-store',
                keepalive: true,
                headers: {
                    'Content-Type': 'application/json',
                    'X-Ants-Active-Match': '1'
                },
                body: JSON.stringify({ room: r })
            }).catch(function () {});
        } catch (e) {}
    };
})();
