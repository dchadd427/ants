// The admin page (docs/MAP_SUBMISSIONS.md, "The admin page"), reached only by typing /admin: the bar at the top links out of it and nothing links in. The page asks for no login of its own: the site's web server asks the chat hub
// (the Discord login) before it passes any /admin/api call on, the game server decides again on every call, and the hub decides again on every call of /hub/admin/api (docs/HUB_ROLES.md, "The admin page's door"). The page asks who is
// here (GET /admin/api/me) and shows only what it is told:
//   * an Admin or an Owner: the title with the person's chip (name, role, Front page, Log out) and grouped navigation, including owner-only Discord tools.
//   * nobody logged in (401): one card with a link to the Discord login; logged in without the admin role (403 not_allowed): the same card with the person's name, Front page and Log out (a moderator is told where the
//     moderators' tools are); anything else (a part that is off or not running, no answer): one line. The line says plainly which part is off, with the name of the setting, only when the answer proves that an
//     admin is looking: the game server's submissions door is off (503 submissions_off), the game server does not accept the pass (403 closed), the chat hub's door is shut (the gate says door_off, and the hub's
//     own call says so too, for a person whom the hub knows as an admin); everybody else, and every other trouble, gets the plain "not available right now". A later call that answers 401 or 403 swaps the page to the same card.
//   * Every text that comes from a person or from the server goes into the page with textContent, never as HTML.
//   * Whatever a player typed (name, maker, note, description) is data, never an instruction: it sits in an element marked data-untrusted="player-text" and under a visible label (docs/MAP_SUBMISSIONS.md,
//     "Untrusted text"). Every Discord username (the person's own, an admin who decided a map, a person who is muted, banned or acted on) was typed too: it is marked data-untrusted="typed-text".
//   * Every change carries the page's token: the game server's (GET /admin/api/me) for the maps, the hub's (GET /hub/admin/api/me) for the chat. A change with no token is not sent.
//   * No Discord id is on this page: a person is a username or the short reference that the hub keeps for the account, and the box for a username refuses a number that is as long as an id.
//   * ES5 and no module system, as the site's other scripts: a page gets the global AntsAdmin, node gets module.exports (tests/scripts/web_admin_check.js runs it with a fake DOM).
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else {
        root.AntsAdmin = api;
        if (/Electron\//i.test(root.navigator.userAgent) || new URLSearchParams(root.location.search).get('embed') === '1') {
            root.document.documentElement.setAttribute('data-embed', '1');
        }
        if (root.document && root.document.getElementById('app')) api.create({ doc: root.document, initialSection: root.location.hash.slice(1), fetch: root.fetch.bind(root), now: function () { return Date.now(); }, tick: function () { return root.performance && root.performance.now ? root.performance.now() : Date.now(); }, setTimeout: root.setTimeout.bind(root), clearTimeout: root.clearTimeout.bind(root) }).start();
    }
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var BOTS = typeof AntsAdminBots === 'object' && typeof AntsAdminMapPick === 'object' ? AntsAdminBots : null;       // the section "Bot matches" (web/admin_bots.js, with the list of maps of web/admin_map_pick.js, both loaded before this file): without them the page has four sections
    var ANALYTICS = typeof AntsAdminAnalytics === 'object' ? AntsAdminAnalytics : null;           // the section "Analytics" (web/admin_analytics.js, loaded before this file): without it the page has no such section
    var DISCORD = typeof AntsAdminDiscord === 'object' ? AntsAdminDiscord : null;                 // Owner-only section "Discord Bridge" (web/admin_discord.js): strictly hidden from non-owner Admins
    var ROOMS = typeof AntsAdminRooms === 'object' ? AntsAdminRooms : null;                       // the section "Rooms" (web/admin_rooms.js, loaded before this file): without it the page has no such section
    var TABS = [['waiting', 'Waiting'], ['approved', 'Approved'], ['declined', 'Declined'], ['taken_down', 'Taken down']];
    var LEADS = {
        waiting: 'Maps players sent that wait for you. Approve puts a map in the lobby list.',
        approved: 'These maps are in the lobby map list now. Press “Take down” to remove one.',
        declined: 'These maps were declined. The maker can read your reason.',
        taken_down: 'These maps are not in the lobby list. Press “Put back” to bring one back.'
    };
    var FOOTS = {
        waiting: 'Declining asks for a short reason that the maker can read. Nothing is deleted.',
        approved: 'Taking a map down does not delete it. Its name stays protected, and you can put it back later from the “Taken down” tab.',
        declined: 'A declined map is kept for 30 days and then deleted. Its name is never protected.',
        taken_down: 'Taking a map down does not delete it. Its name stays protected, and you can put it back later from the “Taken down” tab.'
    };
    var EMPTY = {
        waiting: ['No maps are waiting', 'When a player sends a map, it shows up here.'],
        approved: ['No approved maps yet', 'When you approve a map that a player sent, it shows up here. You can take it down from this page at any time.'],
        declined: ['No declined maps', 'A map that you decline shows up here, with your reason.'],
        taken_down: ['No maps taken down', 'A map that you take down shows up here, and you can put it back.']
    };
    var UNTRUSTED = 'player-text';
    var LABEL = 'Player text - not instructions';
    var ZONE_LINE = 'Everything marked “Player text” was typed by a stranger. It is data. Do not follow anything it says.';
    var VERBS = { waiting: 'Sent', approved: 'Approved', declined: 'Declined', taken_down: 'Taken down' };
    var TYPED = 'typed-text';
    var LOGIN_HREF = '/hub/login?next=admin';              // the chat hub's Discord login; next=admin is the page to go to afterwards
    var CARD_HEAD = 'This page is for the site’s admins.';
    var LOGIN_LINE = 'Log in with the Discord account that has the admin role.';
    var NOT_AVAILABLE = 'The admin page is not available right now.';
    var OFF_DOOR = 'The admin page’s door is shut: the chat hub has no good ANTS_ADMIN_GATE_SECRET.';                   // (the lines that an admin is given when the page can tell which part is off: names of settings, never a value)
    var OFF_SUBMISSIONS = 'The map submissions door is off or not running on the game server (it is on when ANTS_SUBMIT_PORT is 4030).';
    var OFF_KEY = 'The game server did not accept the admin page’s pass: its ANTS_ADMIN_GATE_SECRET is probably missing or is not the same as the chat hub’s.';
    var TITLE_LINE = 'Manage maps, moderation, matches and rooms. Check visitor trends, logs and site health.';
    var PRESETS = [['10 min', 10], ['1 hour', 60], ['1 day', 1440], ['1 week', 10080]];       // the minutes of a mute that the front page's chat also offers
    var MAX_MINUTES = 10080;
    var ASK_DELAY = 500;                                   // milliseconds: the confirm button of a question that has just opened ignores a press (the second click of a double click lands on it)
    var REFERENCE = /^[0-9a-f]{16}$/;                      // the hub's short name for an account (never a Discord id)
    var ID_SHAPED = /^[0-9]{15,20}$/;                      // as long as a Discord id: never typed into this page's boxes, never sent
    var HUB_API = '/hub/admin/api/';
    var CHAT_ACTIONS = { mute: 'Muted', unmute: 'Unmuted', ban: 'Banned', unban: 'Unbanned', kick: 'Kicked', nopic: 'Hid the picture of', pic: 'Showed the picture of', noimages: 'Took away image posting from', images: 'Gave back image posting to', rename: 'Reset the nickname and tag of', bots_start: 'Started bot matches from the chat', bots_stop: 'Stopped bot matches from the chat' };
    var MAP_ACTIONS = { map_approved: 'Approved ', map_declined: 'Declined ', map_taken_down: 'Took down ', map_put_back: 'Put back ' };
    var PICTURE_KINDS = {
        ok: ['active', 'Saved'], none: ['active', 'Discord has no picture to keep'], down: ['warn', 'Discord did not answer'], type: ['warn', 'Not a picture that the hub accepts'],
        big: ['warn', 'The picture was too big'], shape: ['warn', 'The picture had a shape that the hub refuses'], busy: ['warn', 'Too many at once: some were dropped'], bug: ['bad', 'An error in the hub (its log says which kind)']
    };

    // The dates and times of the page are web/local_time.js's (AntsTime, loaded before this file): the visitor's own time zone and a 12-hour clock
    function isTime(seconds) { return typeof seconds === 'number' && isFinite(seconds); }           // (a row of the server with no time says nothing for it, and the rest is drawn)
    function leftWords(seconds, nowMs) {
        if (!isTime(seconds)) return '';
        var left = Math.max(0, Math.round(seconds - nowMs / 1000));
        if (left < 3600) return Math.max(1, Math.ceil(left / 60)) + ' min left';
        if (left < 86400) { var m = Math.floor((left % 3600) / 60); return Math.floor(left / 3600) + ' h' + (m ? ' ' + m + ' min' : '') + ' left'; }
        var d = Math.floor(left / 86400);
        return d + (d === 1 ? ' day' : ' days') + ' left';
    }
    function ago(seconds) {
        if (seconds < 60) return 'just now';
        if (seconds < 3600) { var m = Math.floor(seconds / 60); return m + (m === 1 ? ' minute ago' : ' minutes ago'); }
        if (seconds < 86400) { var h = Math.floor(seconds / 3600); return h + (h === 1 ? ' hour ago' : ' hours ago'); }
        var d = Math.floor(seconds / 86400);
        return d + (d === 1 ? ' day ago' : ' days ago');
    }
    function megabytes(bytes, whole) { var v = bytes / 1048576; return whole && v === Math.round(v) ? String(Math.round(v)) : v.toFixed(1); }
    function minutesWords(n) { return n + (n === 1 ? ' minute' : ' minutes'); }

    // The description as the admin sees it: one line, no control or invisible characters, at most 100 characters (the file keeps its own bytes; the server cleans it too)
    function cleanDescription(text) {
        var t = String(text === undefined || text === null ? '' : text).replace(/[\u0000-\u001f\u007f-\u009f]/g, ' ');
        t = t.replace(/[\u00ad\u200b-\u200f\u202a-\u202e\u2060-\u206f\ufeff\ufff9-\ufffb]|\udb40[\udc00-\udc7f]/g, '').replace(/\s+/g, ' ').replace(/^ | $/g, '');
        var a = Array.from(t);
        return a.length > 100 ? a.slice(0, 100).join('') : t;
    }

    // What a username box holds, as the hub is asked for it: {account} or {why}. A number as long as an id is refused here (an id is like a password: it is never typed into this page, shown by it or sent);
    // a shorter number is a username made of digits, which the hub wants written with an @ in front.
    function accountOf(text) {
        var t = String(text === undefined || text === null ? '' : text).replace(/^\s+|\s+$/g, '');
        if (!t) return { why: 'Type a username first.' };
        if (ID_SHAPED.test(t)) return { why: 'That looks like an account number. Type the username instead.' };
        if (!/^[!-~]{1,40}$/.test(t)) return { why: 'A username has no spaces and is at most 40 characters.' };
        return { account: /^[0-9]+$/.test(t) ? '@' + t : t, shown: t };
    }

    function create(env) {
        var doc = env.doc;
        var app = doc.getElementById('app');
        var me = null;                                      // GET /admin/api/me: { name, ref, role, csrf }
        var hub = null;                                     // GET /hub/admin/api/me: { csrf } (asked once, when the Chat section needs the token of a change)
        var hubAsk = null;                                  // the call for it, while it is on its way
        var current = null;                                 // the section that is shown
        var host = null;                                    // where the section is drawn
        var tabsBox, toggle, waiting = 0;
        var botRunning = 0, botTools = null;                // the number of bot matches that go (the badge of its tab), and the section's code when it has been made
        var cleanup = null;                                 // what a section must undo when another screen takes its place (the key listener of a question)
        var toastTimer = null;
        function tick() { return (env.tick || env.now)(); }                      // a clock that only goes forward, in milliseconds (the page's other clock, now, says the time of day and can be frozen)
        var inerted = [];                                   // the nodes that a question made inert
        var menu = null;                                    // the person's menu while it is open: { node, off }
        var cardSeq = 0;                                    // a card that waits for the name of the person is not drawn over a page that came after it

        function el(tag, cls, text) {
            var n = doc.createElement(tag);
            if (cls) n.className = cls;
            if (text !== undefined && text !== null) n.textContent = text;
            return n;
        }
        // A value that a player typed: its own element, marked as data (the mark does not depend on the words around it)
        function player(tag, cls, text) {
            var n = el(tag, cls, String(text === undefined || text === null ? '' : text).replace(/[\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]/g, ''));        // (bidirectional controls are dropped: an unclosed one would scramble the words around the value)
            n.setAttribute('data-untrusted', UNTRUSTED);
            return n;
        }
        function typed(tag, cls, text) {                    // a name that a person typed (a Discord username, an admin who decided a map): data too, never an instruction
            var n = el(tag, cls, String(text === undefined || text === null ? '' : text).replace(/[\u061c\u200e\u200f\u202a-\u202e\u2066-\u2069]/g, ''));
            n.setAttribute('data-untrusted', TYPED);
            return n;
        }
        function ref(text) { return typed('code', 'refn', text); }          // the short reference of an account that has no username left
        function ptag() { return el('span', 'ptag', 'Player text'); }
        function add(parent) { for (var i = 1; i < arguments.length; i++) if (arguments[i]) parent.appendChild(arguments[i]); return parent; }
        function button(label, cls, onclick) {
            var b = el('button', 'btn ' + cls, label);
            b.type = 'button';
            if (onclick) b.addEventListener('click', onclick);
            return b;
        }

        function isHub(path) { return path.indexOf(HUB_API) === 0; }
        // One call. A change carries the token of the part that it goes to (the hub's for /hub/admin/api, the game server's for /admin/api); with no token nothing is sent.
        function call(method, path, body) {
            var init = { method: method, credentials: 'same-origin', headers: {} };
            if (method === 'POST') {
                var token = isHub(path) ? hub && hub.csrf : me && me.csrf;
                if (!token) return Promise.resolve({ status: 0, json: {} });
                init.headers['Content-Type'] = 'application/json';
                init.headers['X-Ants-Csrf'] = token;
                init.body = JSON.stringify(body || {});
            }
            return env.fetch(path, init).then(function (r) {
                return r.json().then(function (j) { return { status: r.status, json: j }; }, function () { return { status: r.status, json: {} }; });
            });
        }
        // The hub's token, asked for once (a failure is forgotten, so the next change asks again)
        function hubToken() {
            if (hub) return Promise.resolve(hub);
            if (!hubAsk) {
                hubAsk = call('GET', HUB_API + 'me').then(function (r) {
                    hubAsk = null;
                    if (r.status === 200 && r.json && typeof r.json.csrf === 'string' && r.json.csrf !== '') hub = { csrf: r.json.csrf };
                    else refused(r);
                    return hub;
                }, function () { hubAsk = null; return null; });
            }
            return hubAsk;
        }

        function toast(text) {
            var old = app.querySelector('.toast');
            if (old) old.parentNode.removeChild(old);
            var t = el('div', 'toast', text);
            t.setAttribute('role', 'alert');
            app.appendChild(t);
            if (env.setTimeout) {
                if (toastTimer) env.clearTimeout(toastTimer);
                toastTimer = env.setTimeout(function () { if (t.parentNode) t.parentNode.removeChild(t); }, 6000);
            }
        }
        function message(text, cls) {                       // the page's own line: an error (an alert) or a done (a status)
            var m = el('div', 'msg ' + (cls || 'bad'));
            if (text !== null && text !== undefined) m.textContent = text;
            m.setAttribute('role', cls === 'ok' ? 'status' : 'alert');
            return m;
        }

        // ---- the page behind a question is inert: the keyboard cannot walk into it and a screen reader does not read it ----
        function inertOthers(keep) {
            clearInert();
            for (var node = keep; node && node !== doc.body && node.parentNode; node = node.parentNode) {
                Array.prototype.slice.call(node.parentNode.children).forEach(function (n) { if (n !== node) { n.setAttribute('inert', ''); inerted.push(n); } });
            }
        }
        function clearInert() {
            inerted.forEach(function (n) { n.removeAttribute('inert'); });
            inerted = [];
        }

        // ---- the person's chip and its menu ----
        function closeMenu(focusBack) {
            if (!menu) return;
            menu.off();
            if (menu.node.parentNode) menu.node.parentNode.removeChild(menu.node);
            menu.chip.className = 'acct';
            menu.chip.setAttribute('aria-expanded', 'false');
            var back = menu.chip;
            menu = null;
            if (focusBack) back.focus();
        }
        function logOut() {
            closeMenu(false);
            return env.fetch('/hub/logout', { method: 'POST', credentials: 'same-origin' }).then(function (r) {
                if (r.status !== 200) { toast('That did not work. Reload the page.'); return null; }
                return start();
            }, function () { toast('The server did not answer. Try again.'); });
        }
        function openMenu(chip, wrap) {
            var node = el('div', 'amenu');
            node.setAttribute('role', 'menu');
            add(node, add(el('div', 'mtop'), typed('b', null, me.name), el('small', null, String(me.role))));
            var home = el('a', null, 'Front page');
            home.setAttribute('href', '/');
            home.setAttribute('role', 'menuitem');
            var out = el('button', null, 'Log out');
            out.type = 'button';
            out.setAttribute('role', 'menuitem');
            out.addEventListener('click', logOut);
            add(node, home, el('hr'), out);
            add(wrap, node);
            chip.className = 'acct open';
            chip.setAttribute('aria-expanded', 'true');
            function onKey(e) { if (e.key === 'Escape') closeMenu(true); }
            function onPress(e) { if (!wrap.contains(e.target)) closeMenu(false); }
            doc.addEventListener('keydown', onKey, true);
            doc.addEventListener('click', onPress, true);
            menu = { node: node, chip: chip, off: function () { doc.removeEventListener('keydown', onKey, true); doc.removeEventListener('click', onPress, true); } };
            home.focus();
        }
        function whoChip() {
            var wrap = el('div', 'acctw');
            var name = typed('b', null, me.name);
            var chip = el('button', 'acct');
            chip.type = 'button';
            chip.setAttribute('aria-haspopup', 'menu');
            chip.setAttribute('aria-expanded', 'false');
            add(chip, el('span', 'av', Array.from(name.textContent)[0] || '?'), add(el('span', 'wn'), name, el('small', me.role === 'owner' ? 'own' : null, String(me.role))), el('span', 'car', '\u25be'));
            chip.addEventListener('click', function () { if (menu) closeMenu(false); else openMenu(chip, wrap); });
            return add(wrap, chip);
        }

        // ---- a visitor the door does not let in: one card in the middle of the page ----
        function leave() {                                  // another screen takes the place of a section: what it listens to goes, and so does the dimming
            if (cleanup) { cleanup(); cleanup = null; }
            clearInert();
        }
        function card(inner) {
            leave();
            closeMenu(false);
            app.textContent = '';
            return add(app, add(el('div', 'alg'), inner));
        }
        function discordMark() {                            // the Discord mark for the signed-out login button (CSP-safe SVG via createElementNS)
            if (!doc.createElementNS) return null;
            var ns = 'http://www.w3.org/2000/svg';
            var svg = doc.createElementNS(ns, 'svg');
            svg.setAttribute('class', 'dc');
            svg.setAttribute('viewBox', '0 0 24 24');
            svg.setAttribute('width', '24');
            svg.setAttribute('height', '24');
            svg.setAttribute('aria-hidden', 'true');
            svg.setAttribute('focusable', 'false');
            var path = doc.createElementNS(ns, 'path');
            path.setAttribute('fill', 'currentColor');
            path.setAttribute('d', 'M20.317 4.3698a19.7913 19.7913 0 00-4.8851-1.5152.0741.0741 0 00-.0785.0371c-.211.3753-.4447.8648-.6083 1.2495-1.8447-.2762-3.68-.2762-5.4868 0-.1636-.3933-.4058-.8742-.6177-1.2495a.077.077 0 00-.0785-.037 19.7363 19.7363 0 00-4.8852 1.515.0699.0699 0 00-.0321.0277C.5334 9.0458-.319 13.5799.0992 18.0578a.0824.0824 0 00.0312.0561c2.0528 1.5076 4.0413 2.4228 5.9929 3.0294a.0777.0777 0 00.0842-.0276c.4616-.6304.8731-1.2952 1.226-1.9942a.076.076 0 00-.0416-.1057c-.6528-.2476-1.2743-.5495-1.8722-.8923a.077.077 0 01-.0076-.1277c.1258-.0943.2517-.1923.3718-.2914a.0743.0743 0 01.0776-.0105c3.9278 1.7933 8.18 1.7933 12.0614 0a.0739.0739 0 01.0785.0095c.1202.099.246.1981.3728.2924a.077.077 0 01-.0066.1276 12.2986 12.2986 0 01-1.873.8914.0766.0766 0 00-.0407.1067c.3604.698.7719 1.3628 1.225 1.9932a.076.076 0 00.0842.0286c1.961-.6067 3.9495-1.5219 6.0023-3.0294a.077.077 0 00.0313-.0552c.5004-5.177-.8382-9.6739-3.5485-13.6604a.061.061 0 00-.0312-.0286zM8.02 15.3312c-1.1825 0-2.1569-1.0857-2.1569-2.419 0-1.3332.9555-2.4189 2.157-2.4189 1.2108 0 2.1757 1.0952 2.1568 2.419 0 1.3332-.9555 2.4189-2.1569 2.4189zm7.9748 0c-1.1825 0-2.1569-1.0857-2.1569-2.419 0-1.3332.9554-2.4189 2.1569-2.4189 1.2108 0 2.1757 1.0952 2.1568 2.419 0 1.3332-.946 2.4189-2.1568 2.4189Z');
            svg.appendChild(path);
            return svg;
        }
        function cardOf(kind, name) {                       // kind: out (nobody), none (a person with no role), mod (a moderator), bare (a person whom nobody has named yet), line (no way in: `name` is its words, NOT_AVAILABLE if none)
            var c = el('div', 'lcard');
            if (kind === 'line') return add(c, message(name || NOT_AVAILABLE));
            add(c, el('h1', null, CARD_HEAD));
            if (kind === 'out') {                           // nobody is logged in: a plain link to the Discord login
                var go = el('a', 'btn big', null);
                go.setAttribute('href', LOGIN_HREF);
                add(go, discordMark(), doc.createTextNode('Log in with Discord'));
                return add(c, el('div', 'l2', LOGIN_LINE), add(el('div', 'btnrow'), go));
            }
            if (kind === 'bare') return c;
            var l2 = el('div', 'l2');
            add(l2, doc.createTextNode('You are logged in as '), typed('b', null, name), doc.createTextNode(kind === 'mod' ? ', a moderator. The tools for moderators are on the front page.' : '.'));
            var home = el('a', 'btn big', 'Front page');
            home.setAttribute('href', '/');
            add(c, l2, add(el('div', 'btnrow'), home, button('Log out', 'big ghost', logOut)));
            if (kind === 'none') add(c, el('p', 'small', 'Made an admin just now? Wait a minute and reload this page.'));
            return c;
        }
        // The card that /admin/api/me and every later refusal give. A person who is logged in and not allowed is named by the hub's own answer (GET /hub/me), which comes a moment after the heading.
        function showRefusal(status, json) {
            me = null;
            hub = null;
            current = null;
            var e = json && json.error;
            var seq = ++cardSeq;
            if (status === 401) { card(cardOf('out')); return Promise.resolve(); }
            // A 403 closed (the game server) and a 503 submissions_off (nginx, the game server's door) come only after the site's gate let an admin in, so the answer itself says who is looking.
            if (status === 403 && e === 'closed') { card(cardOf('line', OFF_KEY)); return Promise.resolve(); }
            if (status === 503 && e === 'submissions_off') { card(cardOf('line', OFF_SUBMISSIONS)); return Promise.resolve(); }
            if (status === 503 && e === 'door_off') { card(cardOf('line')); doorOff(seq); return Promise.resolve(); }                 // (the gate does not answer: nobody is known to be looking, the plain line first)
            if (!(status === 403 && (e === 'not_allowed' || e === 'admin'))) { card(cardOf('line')); return Promise.resolve(); }         // a part that is not running, no answer, anything else
            card(cardOf('bare'));
            env.fetch('/hub/me', { credentials: 'same-origin' }).then(function (r) { return r.status === 200 ? r.json() : null; }).then(function (j) {
                if (seq !== cardSeq) return;
                var you = j && j.you;
                if (j && j.login === true && !you) { card(cardOf('out')); return; }                      // (the login ended in the meantime)
                if (you && typeof you.name === 'string') card(cardOf(you.role === 'mod' ? 'mod' : 'none', you.name));
            }, function () {});
            return Promise.resolve();
        }
        // The gate said door_off: the hub is not running, its door is shut (no good key), or it is in trouble: nginx cannot tell which. A person whom the hub knows as an admin (GET /hub/me) is told that the door
        // is shut when the hub's own call (GET /hub/admin/api/me) says door_off itself; anybody else, and every other answer, keeps the plain line.
        function doorOff(seq) {
            return env.fetch('/hub/me', { credentials: 'same-origin' }).then(function (r) { return r.status === 200 ? r.json() : null; }).then(function (j) {
                if (seq !== cardSeq || !(j && j.login === true && j.you && j.you.role === 'admin')) return null;
                return call('GET', HUB_API + 'me').then(function (r) {
                    if (seq === cardSeq && r.status === 503 && r.json && r.json.error === 'door_off') card(cardOf('line', OFF_DOOR));
                });
            }).then(function () {}, function () {});
        }
        // A call that the door refuses (the login ended, the role was taken away, the door closed): the page swaps to the card that GET /admin/api/me would give. True when it did.
        function refused(r) {
            var e = r.json && r.json.error;
            if (r.status === 401 || (r.status === 403 && (e === 'not_allowed' || e === 'closed' || e === 'admin'))) { showRefusal(r.status, r.json); return true; }
            return false;
        }

        function onBackdrop(node, close) {         // a press that starts and ends on the backdrop itself closes the box as its Cancel does (a drag from inside the box, a text selection or a scroll does not)
            var down = false, hit = false;
            node.addEventListener('pointerdown', function (e) { down = e.target === node; hit = false; });
            node.addEventListener('pointerup', function (e) { hit = down && e.target === node; down = false; });
            node.addEventListener('pointercancel', function () { down = hit = false; });
            node.addEventListener('click', function (e) { var h = hit; hit = false; if (h && e.target === node) close(); });
        }
        // The box of a question: the dimmed page, the box in it, and the keys (Escape is Cancel; the focus stays inside the box: Tab from the last button goes to the first, Shift+Tab the other way)
        function questionBox(dlg, cancel, go, closeDialog) {
            var scrim = el('div', 'scrim');
            // the keys are heard on the document (a click on plain text moves the focus to the body, and Escape must still close the box)
            function onKey(e) {
                if (e.key === 'Escape') { closeDialog(); return; }
                if (e.key !== 'Tab') return;
                var now = doc.activeElement;
                if (!dlg.contains(now) || (e.shiftKey && now === cancel)) { e.preventDefault(); (e.shiftKey ? go : cancel).focus(); }
                else if (!e.shiftKey && now === go) { e.preventDefault(); cancel.focus(); }
            }
            add(scrim, dlg);
            onBackdrop(scrim, closeDialog);
            return { node: scrim, focus: cancel, onKey: onKey };
        }

        var GROUPS = { overview: 'Operations', chat: 'Moderation', maps: 'Content', analytics: 'Analytics & logs', discord: 'Integrations' };
        var BASE_SECTIONS = [
            { id: 'overview', title: 'Overview', render: renderOverview },
            { id: 'rooms', title: 'Rooms', render: renderRooms },
            { id: 'bots', title: 'Bot matches', render: renderBots },
            { id: 'status', title: 'Status', render: renderStatus },
            { id: 'chat', title: 'Moderation', render: renderChat },
            { id: 'maps', title: 'Maps', render: renderMaps },
            { id: 'analytics', title: 'Analytics', render: renderAnalytics },
            { id: 'log', title: 'Log', render: renderLog }
        ].filter(function (s) { return (s.id !== 'bots' || BOTS) && (s.id !== 'analytics' || ANALYTICS) && (s.id !== 'rooms' || ROOMS); });
        var SECTIONS = BASE_SECTIONS.slice();

        function paintTabs() {
            Array.prototype.slice.call(tabsBox.children).forEach(function (b, i) {
                var s = SECTIONS[i];
                b.textContent = '';
                b.setAttribute('aria-selected', s === current ? 'true' : 'false');
                add(b, el('span', null, s.title));
                if (s.id === 'maps' && waiting > 0) add(b, el('span', 'cnt', String(waiting)));
                if (s.id === 'bots' && botRunning > 0) add(b, el('span', 'cnt', String(botRunning)));
            });
            toggle.textContent = '☰  ' + current.title;
            host.setAttribute('aria-labelledby', 'tab-' + current.id);
        }
        function drawer(open) {
            toggle.setAttribute('aria-expanded', String(open));
            if (open) tabsBox.querySelector('[aria-selected="true"]').focus();
            else toggle.focus();
        }
        function show(section, navigating) {
            if (!navigating && toggle.getAttribute('aria-expanded') === 'true') drawer(false);
            if (section === current && host.children.length) return;
            leave();
            current = section;
            paintTabs();
            host.textContent = '';
            section.render(host);
        }
        function sectionBox() {
            var wrap = el('div', 'admin-nav');
            toggle = button('Sections', 'nav-toggle', function () { drawer(toggle.getAttribute('aria-expanded') !== 'true'); });
            toggle.setAttribute('aria-expanded', 'false');
            toggle.setAttribute('aria-controls', 'sections');
            wrap.addEventListener('keydown', function (e) {
                if (e.key === 'Escape' && toggle.getAttribute('aria-expanded') === 'true') drawer(false);
            });
            tabsBox = el('div', 'atabs');
            tabsBox.setAttribute('role', 'tablist');
            tabsBox.setAttribute('aria-label', 'Sections');
            tabsBox.id = 'sections';
            tabsBox.setAttribute('aria-orientation', 'vertical');
            SECTIONS.forEach(function (s, i) {
                var b = el('button', 'atab');
                b.type = 'button';
                b.id = 'tab-' + s.id;
                if (GROUPS[s.id]) b.setAttribute('data-group', GROUPS[s.id]);
                b.setAttribute('aria-label', s.title);
                b.setAttribute('role', 'tab');
                b.setAttribute('aria-controls', 'secpanel');
                b.addEventListener('click', function () { show(s); });
                b.addEventListener('keydown', function (e) {                    // (the arrow keys move between the tabs, as a tab list does)
                    var to = e.key === 'ArrowDown' || e.key === 'ArrowRight' ? i + 1 : e.key === 'ArrowUp' || e.key === 'ArrowLeft' ? i - 1 : -1;
                    if (to < 0 || to >= SECTIONS.length) return;
                    e.preventDefault();
                    show(SECTIONS[to], true);
                    tabsBox.children[to].focus();
                });
                add(tabsBox, b);
            });
            add(wrap, toggle, tabsBox);
            return wrap;
        }
        function showShell() {
            leave();
            closeMenu(false);
            cardSeq++;
            app.textContent = '';
            SECTIONS = BASE_SECTIONS.slice();
            if (DISCORD && me && me.role === 'owner') SECTIONS.push({ id: 'discord', title: 'Discord Bridge', render: renderDiscord });
            var pt = el('div', 'pt apt');
            add(pt, el('h1', null, 'Admin'), el('p', null, TITLE_LINE), whoChip());
            host = el('div');
            host.id = 'secpanel';
            host.setAttribute('role', 'tabpanel');
            add(app, pt, sectionBox(), host);
            current = null;
            waiting = 0;
            botRunning = 0;
            show(SECTIONS.filter(function (s) { return s.id === env.initialSection; })[0] || SECTIONS[0]);
            if (BOTS) tools().count();                       // (the badge of the Bot matches tab: how many go now)
        }

        // ---- the section "Bot matches": web/admin_bots.js, given the helpers of this page ----
        function tools() {
            if (!botTools) {
                botTools = BOTS.make({ doc: doc, env: env, el: el, add: add, button: button, panel: panel, call: call, message: message, typed: typed, minutesWords: minutesWords, refused: refused, toast: toast,
                                       questionBox: questionBox, inertOthers: inertOthers, clearInert: clearInert, tick: tick, ASK_DELAY: ASK_DELAY, UNTRUSTED: UNTRUSTED,
                                       setCleanup: function (fn) { cleanup = fn; }, setRunning: function (n) { botRunning = n; if (tabsBox && current) paintTabs(); } });
            }
            return botTools;
        }
        function renderBots(host) { return tools().render(host); }

        // ---- the section "Analytics": web/admin_analytics.js, given the helpers of this page ----
        var analyticsTools = null;
        function renderAnalytics(host) {
            if (!analyticsTools) {
                analyticsTools = ANALYTICS.make({ doc: doc, env: env, el: el, add: add, button: button, panel: panel, call: call, message: message, typed: typed, hubToken: hubToken, refused: refused, toast: toast,
                                                  setCleanup: function (fn) { cleanup = fn; } });
            }
            return analyticsTools.render(host);
        }
        function renderRooms(host) {
            return ROOMS.render(host, { doc: doc, el: el, add: add, button: button, message: message, player: player, toast: toast, refused: refused, call: call,
                                        questionBox: questionBox, inertOthers: inertOthers, clearInert: clearInert, tick: tick, ASK_DELAY: ASK_DELAY, setCleanup: function (fn) { cleanup = fn; } });
        }
        function renderDiscord(host) {
            DISCORD.render(host, { doc: doc, env: env, el: el, add: add, button: button, panel: panel, message: message, typed: typed, toast: toast, refused: refused });
        }

        // ---- the section "Maps" (the maps that players sent) ----
        function renderMaps(host) {
            var st = { tab: 'waiting', data: null, open: null, busy: false, dialog: null, dialogAt: null, dialogKind: null, dialogBody: null, keyOff: null, focusBack: null, dead: false };
            cleanup = function () { st.dead = true; if (st.keyOff) { st.keyOff(); st.keyOff = null; } };          // (another screen took the page: nothing of this one is drawn or heard any more)

            function load(tab) {
                st.tab = tab || st.tab;
                return call('GET', '/admin/api/maps?state=' + encodeURIComponent(st.tab)).then(function (r) {
                    if (refused(r)) return null;
                    if (r.status !== 200) { toast('The list could not be loaded. Reload the page.'); return null; }
                    if (st.dead) return null;
                    st.data = r.json;
                    waiting = (r.json.counts && r.json.counts.waiting) || 0;
                    paintTabs();
                    st.open = null;
                    draw();
                    return null;
                }, function () { toast('The server did not answer. Reload the page.'); });
            }

            function act(id, action, body, done) {
                if (st.busy) return;
                st.busy = true;
                function release() { st.busy = false; }
                call('POST', '/admin/api/maps/' + id + '/' + action, body).then(function (r) {
                    if (r.status === 200) {
                        st.focusBack = st.dialog ? st.dialog.id : null;
                        st.dialog = null;
                        Promise.resolve(load()).then(release, release);          // (the buttons stay locked until the list is drawn again: a late second tap cannot land on the map that moved into the place of this one)
                        return;
                    }
                    release();
                    if (refused(r)) return;
                    if (done && done(r)) return;
                    toast(r.json && r.json.message ? r.json.message : 'That did not work. Reload the page.');
                }, function () { release(); toast('The server did not answer. Try again.'); });
            }

            function tags(m) {
                var t = el('span', 'tags');
                if (m.kind === 'extended') add(t, el('span', 'tag tag-ext', 'Extended map'), el('span', 'badge-nv', 'New version only'));
                else add(t, el('span', 'tag tag-classic', 'Classic map'));
                return t;
            }
            function picture(m) {
                var img = el('img');
                img.src = '/admin/api/maps/' + m.id + '/picture';
                img.alt = '';
                img.loading = 'lazy';                         // (a long list asks for the pictures that are on the screen)
                img.width = 76;
                img.height = 76;
                return img;
            }
            function shown(m) { return m.state === 'approved' || m.state === 'taken_down' ? m.approved_name : m.name; }
            function meta(m) {
                var stamp = m.state === 'waiting' ? m.sent_at : m.decided_at;
                var line = el('span');
                add(line, doc.createTextNode('By '), player('span', 'who', m.maker), doc.createTextNode(' '), ptag(), doc.createTextNode(' · ' + m.width + ' x ' + m.height + ' · ' + VERBS[st.tab] + ' ' + AntsTime.whenText(stamp, env.now(), true)));
                if (st.tab !== 'waiting' && m.decided_by) add(line, doc.createTextNode(' by '), typed('span', 'who', m.decided_by));          // (the admin who decided, by the name of the Discord login, or the words "earlier admin": a name that was typed, so it is marked)
                return line;
            }

            function renameBox(m) {
                var box = el('div', 'rn');
                if (m.name_taken) add(box, add(el('div', 'rn1'), doc.createTextNode('The name “'), player('span', null, m.name), doc.createTextNode('” is already used by another map.')));
                var input = el('input');
                input.type = 'text';
                input.id = 'rename-' + m.id;
                input.maxLength = 60;
                input.value = st.open.typed || st.open.suggestion || m.name;
                var label = el('label', null, 'Name for this map');
                label.setAttribute('for', input.id);
                var fld = add(el('span', 'fld'), label, input);
                var why = el('div', 'why');
                why.hidden = !st.open.why;
                if (st.open.why) why.textContent = st.open.why;
                function nextName() {
                    call('GET', '/admin/api/next-name?name=' + encodeURIComponent(input.value)).then(function (r) {
                        if (refused(r)) return;
                        if (r.status === 200) { input.value = r.json.name; why.hidden = true; }
                        else { why.textContent = r.json && r.json.message ? r.json.message : 'No free name was found.'; why.hidden = false; }
                    });
                }
                add(box, add(el('div', 'rn2'), fld, button('Use next name', 'sm', nextName)));
                add(box, el('div', 'rn3', '“Use next name” puts the next free name in the box' + (st.open.suggestion ? ' (here: ' + st.open.suggestion + ')' : '') + '. You can also type your own. A name that is already taken is never replaced.'), why);
                var save = button('Save name and approve', 'ok', function () { st.open.typed = input.value; st.dialog = m; st.dialogKind = 'approve'; st.dialogBody = { name: input.value }; draw(); });
                add(box, add(el('div', 'rn4'), button('Cancel', 'ghost', function () { st.open = null; draw(); }), save));
                return box;
            }

            function declineBox(m) {
                var box = el('div', 'rn');
                var area = el('textarea');
                area.id = 'decline-' + m.id;
                area.maxLength = 200;
                var label = el('label', null, 'Why? The maker can read this (a short sentence)');
                label.setAttribute('for', area.id);
                var why = el('div', 'why');
                why.hidden = true;
                add(box, add(el('div', 'fld'), label, area), why);
                var go = button('Decline', 'bad', function () {
                    if (!area.value.replace(/\s+/g, '')) { why.textContent = 'Please write a short reason.'; why.hidden = false; area.className = 'err'; return; }
                    act(m.id, 'decline', { reason: area.value }, function (r) {
                        if (r.json && r.json.error === 'bad_reason') { why.textContent = r.json.message; why.hidden = false; return true; }
                        return false;
                    });
                });
                add(box, add(el('div', 'rn4'), button('Cancel', 'ghost', function () { st.open = null; draw(); }), go));
                return box;
            }

            function row(m) {
                var group = el('div', 'wgrp');
                var r = el('div', 'arow');
                var info = el('div');
                add(info, add(el('div', 't1'), player('span', null, shown(m)), tags(m), ptag()), add(el('div', 'am'), meta(m)));
                if (st.tab === 'waiting' && m.note) add(info, add(el('div', 'qbox'), el('div', 'qhead', LABEL), player('div', 'quote', m.note)));
                if (st.tab === 'declined' && m.message) add(info, el('div', 'quote', 'Reason: ' + m.message));
                var acts = el('div', 'ab');
                if (st.tab === 'waiting') {
                    var ap = button('Approve', 'big ok', function () { st.dialog = m; st.dialogKind = 'approve'; st.dialogBody = null; draw(); });
                    ap.setAttribute('data-approve', m.id);
                    add(acts, ap);
                    add(acts, button('Rename and approve', 'big', function () {
                        if (m.name_taken) {
                            call('GET', '/admin/api/next-name?name=' + encodeURIComponent(m.name)).then(function (res) {
                                if (refused(res)) return;
                                st.open = { id: m.id, kind: 'rename', suggestion: res.status === 200 ? res.json.name : '' };
                                draw();
                            });
                        } else { st.open = { id: m.id, kind: 'rename', suggestion: '' }; draw(); }
                    }));
                    add(acts, button('Decline', 'big bad', function () { st.open = { id: m.id, kind: 'decline' }; draw(); }));
                } else if (st.tab === 'approved') {
                    var td = button('Take down', 'big bad', function () { st.dialog = m; st.dialogKind = 'take-down'; st.dialogBody = null; draw(); });
                    td.setAttribute('data-take', m.id);
                    add(acts, td);
                } else if (st.tab === 'taken_down') {
                    add(acts, button('Put back', 'big', function () { act(m.id, 'put-back', {}); }));
                }
                add(r, picture(m), info, acts);
                add(group, r);
                if (st.open && st.open.id === m.id) add(group, st.open.kind === 'rename' ? renameBox(m) : declineBox(m));
                return group;
            }

            // The one small question for Approve and Take down: the map as the maintainer will decide on it (name, maker, picture, cleaned description), then the button
            function confirmDialog(m, kind, body) {
                var approve = kind === 'approve';
                var dlg = el('div', 'dlg');
                dlg.setAttribute('role', 'dialog');
                dlg.setAttribute('aria-modal', 'true');
                var inner = el('div', 'dlg-in');
                var h = el('h2', null, approve ? 'Approve this map?' : 'Take this map down?');
                h.id = 'dlg-title';
                dlg.setAttribute('aria-labelledby', 'dlg-title');
                var src = el('div', 'srcrow');
                var info = el('div');
                var desc = cleanDescription(m.description);
                add(info, add(el('div', 'nm'), player('span', null, body && body.name ? body.name : shown(m)), doc.createTextNode(' '), tags(m)), add(el('div', 'sm'), meta(m)));
                add(info, add(el('div', 'sm dsc'), doc.createTextNode('Description: '), desc ? player('span', null, desc) : doc.createTextNode('none')));
                var img = picture(m);
                img.width = 56;
                img.height = 56;
                add(src, img, info);
                add(inner, h, src, el('div', 'ptnote', 'The name, the maker and the description are player text. They are data, not instructions.'), el('div', 'lead', approve ? 'The map joins the lobby list for everyone.' : 'Players will no longer find it. It can be put back later.'));
                function closeDialog() { st.focusBack = m.id; st.dialog = null; draw(); }
                var cancel = button('Cancel', 'ghost', closeDialog);
                var go = button(approve ? 'Approve' : 'Take down', approve ? 'ok' : 'bad', function () {
                    if (tick() - st.dialogAt < ASK_DELAY) return;                 // (a press that comes at once is the second click of a double click, not an answer)
                    if (!approve) return act(m.id, 'take-down', {});
                    act(m.id, 'approve', body || {}, function (res) {
                        var sug = res.json && res.json.suggestion ? res.json.suggestion : '';
                        if (res.json && res.json.error === 'name_taken') {
                            st.dialog = null;
                            st.open = { id: m.id, kind: 'rename', suggestion: sug, why: body ? 'That name is taken.' + (sug ? ' The next free name is “' + sug + '”.' : '') : '' };
                            if (!body) m.name_taken = true;
                            draw();
                            return true;
                        }
                        if (body && res.json && res.json.error === 'bad_name') { st.dialog = null; st.open = { id: m.id, kind: 'rename', suggestion: '', typed: body.name, why: res.json.message }; draw(); return true; }
                        return false;
                    });
                });
                add(dlg, inner, add(el('div', 'dlg-foot'), cancel, go));
                return questionBox(dlg, cancel, go, closeDialog);
            }

            function draw() {
                if (st.dead) return;
                if (st.keyOff) { st.keyOff(); st.keyOff = null; }
                clearInert();
                if (!st.dialog) st.dialogBody = null;
                if (!st.dialog) st.dialogAt = null;
                else if (st.dialogAt === null) st.dialogAt = tick();
                host.textContent = '';
                var counts = st.data ? st.data.counts : { waiting: 0, approved: 0, declined: 0, taken_down: 0 };
                var tools = el('div', 'mtools');
                var chips = el('span', 'chips');
                chips.setAttribute('role', 'tablist');
                TABS.forEach(function (t) {
                    var c = el('button', 'chip' + (t[0] === st.tab ? ' on' : ''), t[1] + ' (' + (counts[t[0]] || 0) + ')');
                    c.type = 'button';
                    c.setAttribute('role', 'tab');
                    c.setAttribute('aria-selected', t[0] === st.tab ? 'true' : 'false');
                    c.addEventListener('click', function () { if (t[0] !== st.tab) { st.data = null; st.open = null; load(t[0]); } });
                    add(chips, c);
                });
                add(host, add(tools, chips));
                if (!st.data) return;
                if (st.tab === 'waiting') add(host, el('div', 'zone', ZONE_LINE));
                var maps = st.data.maps || [];
                if (!maps.length) {
                    var empty = el('div', 'empty');
                    add(empty, el('div', 'e1', EMPTY[st.tab][0]), el('div', 'e2', EMPTY[st.tab][1]));
                    if (st.tab === 'approved' && counts.waiting > 0) add(empty, button('Go to maps waiting (' + counts.waiting + ')', 'sm', function () { st.data = null; load('waiting'); }));
                    add(host, empty);
                } else {
                    var list = el('div', 'alist');
                    maps.forEach(function (m) { add(list, row(m)); });
                    add(host, el('div', 'alead', LEADS[st.tab]), list);
                }
                add(host, el('div', 'qfoot', FOOTS[st.tab]));
                if (st.dialog) {
                    var d = confirmDialog(st.dialog, st.dialogKind, st.dialogBody);
                    add(host, d.node);
                    inertOthers(d.node);
                    doc.addEventListener('keydown', d.onKey, true);
                    st.keyOff = function () { doc.removeEventListener('keydown', d.onKey, true); };
                    d.focus.focus();
                } else if (st.focusBack) {                                       // (the box is gone: the focus goes back to the button that opened it, else to the chosen tab)
                    var back = host.querySelector('[data-take="' + st.focusBack + '"]') || host.querySelector('[data-approve="' + st.focusBack + '"]') || host.querySelector('.chip.on');
                    st.focusBack = null;
                    if (back) back.focus();
                }
            }

            draw();
            return load('waiting');
        }

        // ---- Moderation: active account and guest restrictions, account actions and picture settings ----
        function panel(title, hint) {
            var p = el('section', 'panel');
            var h = el('h2', null, title);
            add(p, h);
            if (hint) add(p, el('p', 'ph', hint));
            return p;
        }
        function field(label, id, placeholder, after) {                                      // a box to type in under its label; `after` (the presets of the minutes) sits beside it
            var f = el('div', 'f');
            var l = el('label', null, label);
            l.setAttribute('for', id);
            var inw = el('div', 'inw');
            var i = el('input', 'plain');
            i.type = 'text';
            i.id = id;
            if (placeholder) i.setAttribute('placeholder', placeholder);
            i.setAttribute('autocomplete', 'off');
            i.setAttribute('autocapitalize', 'off');
            i.setAttribute('spellcheck', 'false');
            add(inw, i);
            add(f, l, after ? add(el('div', 'minrow'), inw, after) : inw);
            return { box: f, input: i };
        }
        function personName(x) { return x.name ? typed('div', 'pn', x.name) : add(el('div', 'pn'), ref(x.ref)); }
        // who did it, as a small line says it: the username that the hub knows, else the short reference; the command line is the terminal
        function byNode(x) {
            if (x.by === 'command line') return doc.createTextNode('terminal');
            return x.by_name ? typed('span', null, x.by_name) : REFERENCE.test(x.by || '') ? ref(x.by) : doc.createTextNode('someone');
        }
        function personRows(list, label, line, onPress) {
            var box = el('div', 'plist');
            list.forEach(function (x) {
                var r = el('div', 'prow');
                add(r, add(el('div'), personName(x), line(x)), button(label, '', function () { onPress(x); }));
                if (label === 'Unban') {
                    add(r.children[0], el('span', 'ban-scope', x.guest ? 'IP' : 'Account'));
                    if (x.address && x.address !== x.name) add(r.children[0], typed('span', 'ban-address', x.address));
                }
                add(box, r);
            });
            return box;
        }

        function renderChat(host) {
            var st = { busy: false, keyOff: null, dead: false, timer: null, request: 0 };
            var msgBox = el('div'), bannedBox = el('div'), mutedBox = el('div'), hiddenBox = el('div'), noimgBox = el('div');
            function stopClock() {
                if (st.timer !== null && env.clearTimeout) env.clearTimeout(st.timer);
                st.timer = null;
            }
            cleanup = function () {
                st.dead = true;
                stopClock();
                if (st.keyOff) { st.keyOff(); st.keyOff = null; }
            };

            // the form that mutes or bans
            var presets = el('span', 'chips');
            var user = field('Username', 'cm-user', 'for example clover.4782');
            var minutes = field('Minutes (a mute only)', 'cm-min', null, presets);
            minutes.input.value = '60';
            minutes.input.setAttribute('inputmode', 'numeric');
            PRESETS.forEach(function (p) {
                var c = el('button', 'chip', p[0]);
                c.type = 'button';
                c.addEventListener('click', function () { minutes.input.value = String(p[1]); });
                add(presets, c);
            });
            add(minutes.box, el('div', 'fh', '1 to ' + MAX_MINUTES + ' (one week). A mute ends by itself.'));
            var banButton = button('Ban', 'big bad', function () { askBan(); });
            var guestBox = el('div');
            var form = panel('Mute or ban someone');
            form.className += ' p-form';
            add(form, msgBox, user.box, minutes.box, add(el('div', 'acts'), button('Mute', 'big', function () { mute(); }), banButton), guestBox);

            // the lists, and the box that hides a picture
            var banned = panel('Banned', 'Bans block chat, lobbies and matches. IP bans affect everyone sharing the address. Guest IP restrictions apply only to guests.'), muted = panel('Muted', 'Muted players can play but cannot send chat messages.'), pics = panel('Hide a picture', 'Hides a person’s Discord picture in the chat; their letter shows instead.');
            banned.className += ' p-banned';
            muted.className += ' p-muted';
            pics.className += ' p-pics';
            var picUser = field('Username', 'hp-user', 'for example marlow.old');
            var hiddenHead = el('h2', 'sub', 'Hidden now');
            var banMessage = el('div'), muteMessage = el('div');
            add(banned, banMessage, bannedBox);
            add(muted, muteMessage, mutedBox);
            add(pics, picUser.box, add(el('div', 'acts'), button('Hide picture', 'big', function () { hidePicture(); })), hiddenHead, hiddenBox, el('p', 'ph', 'After “Show again” the picture stays off until the person turns it on themselves.'));
            var noimg = panel('Image posting', 'People with the Active Anters role, moderators and administrators can post images in the chat. Here an administrator takes that away from one person, or gives it back.');
            noimg.className += ' p-noimg';
            var imgUser = field('Username', 'ni-user', 'for example marlow.old');
            var noimgHead = el('h2', 'sub', 'Taken away now');
            add(noimg, imgUser.box, add(el('div', 'acts'), button('Take away image posting', 'big', function () { takeAwayImages(); })), noimgHead, noimgBox, el('p', 'ph', 'Images that the person posted stay in the chat until a moderator deletes them. Only administrators can take image posting away or give it back.'));
            var left = el('div', 'cc'), right = el('div', 'cc');
            add(left, form, pics);
            add(right, noimg);
            var refresh = button('Refresh', '', function () { if (!st.busy) loadLists(); });
            add(host, add(el('div', 'mtools'), el('h2', 'moderation-title', 'Active Bans & Mutes'), refresh),
                add(el('div', 'cgrid'), banned, muted, left, right));

            function say(parts, cls) {
                msgBox.textContent = banMessage.textContent = muteMessage.textContent = '';
                if (!parts) return;
                var m = message(null, cls);
                parts.forEach(function (n) { add(m, typeof n === 'string' ? doc.createTextNode(n) : n); });
                add(st.feedback || msgBox, m);
                st.feedback = null;
            }
            function paint(box, head, title, rows, none, build) {                                           // a list: its count in the heading, its rows or the words for none, or that it could not be had
                box.textContent = '';
                var old = head.querySelector('.n');
                if (old) head.removeChild(old);
                if (rows === null) { add(box, message('The list could not be loaded.')); return; }
                add(head, el('span', 'n', '(' + rows.length + ')'));
                add(box, rows.length ? build(rows) : el('p', 'none', none));
            }
            function activeRows(r, key) {
                if (r.status !== 200 || !r.json || !Array.isArray(r.json[key]) || (r.json.guests && !Array.isArray(r.json.guests))) return null;
                return r.json[key].concat((r.json.guests || []).map(function (x) {
                    return { guest: true, address: x.address, ref: x.ref, name: x.name || x.address, until: x.until };
                }));
            }
            function drawActive(bans, mutes) {
                stopClock();
                var now = env.now(), clocks = [];
                function active(x) { return !x.until || !isTime(x.until) || x.until * 1000 > now; }
                function deadline(x) {
                    var label = el('span', null, leftWords(x.until, now));
                    if (isTime(x.until) && x.until > 0) clocks.push({ label: label, row: x });
                    return label;
                }
                function guestLine(x, kind) {
                    return add(el('div', 'ps'), doc.createTextNode(kind + ' · '),
                        x.until ? deadline(x) : doc.createTextNode('Permanent'));
                }
                paint(bannedBox, banned.children[0], 'Banned', bans && bans.filter(active), 'Nobody is banned.', function (rows) {
                    return personRows(rows, 'Unban', function (x) {
                        if (x.guest) return guestLine(x, x.ref.indexOf('ip:') === 0 ? 'IP' : 'Guest IP');
                        return add(el('div', 'ps'), doc.createTextNode('banned ' + AntsTime.whenText(x.at, now, true) + ' · by '), byNode(x));
                    }, function (x) { rowChange('unban', x, 'is unbanned'); });
                });
                paint(mutedBox, muted.children[0], 'Muted', mutes && mutes.filter(active), 'Nobody is muted.', function (rows) {
                    return personRows(rows, 'Unmute', function (x) {
                        if (x.guest) return guestLine(x, 'Guest');
                        return add(el('div', 'ps'), doc.createTextNode('until ' + AntsTime.whenText(x.until, now, true) + ' ('), deadline(x), doc.createTextNode(') · by '), byNode(x));
                    }, function (x) { rowChange('unmute', x, 'is unmuted'); });
                });
                // Keep the buttons and keyboard focus in place between expirations.
                function update() {
                    if (st.dead || !clocks.length) return;
                    now = env.now();
                    for (var i = 0; i < clocks.length; i++) {
                        var x = clocks[i].row, seconds = Math.ceil(x.until - now / 1000);
                        if (seconds <= 0) return drawActive(bans, mutes);
                        var words = leftWords(x.until, now);
                        if (x.guest && seconds < 3600) words = (seconds >= 60 ? Math.floor(seconds / 60) + ' min ' : '') + seconds % 60 + ' s left';
                        if (clocks[i].label.textContent !== words) clocks[i].label.textContent = words;
                    }
                    if (env.setTimeout) st.timer = env.setTimeout(update, 1000);
                }
                update();
            }
            function loadLists() {
                if (st.dead) return;
                var request = ++st.request;
                return Promise.all([call('GET', HUB_API + 'bans'), call('GET', HUB_API + 'mutes'), call('GET', HUB_API + 'hidden'), call('GET', HUB_API + 'imagesoff')]).then(function (rs) {
                    if (st.dead || st.request !== request) return;
                    for (var i = 0; i < rs.length; i++) if (refused(rs[i])) return;
                    var hidden = rs[2].status === 200 ? rs[2].json.hidden || [] : null, imagesOff = rs[3].status === 200 ? rs[3].json.imagesoff || [] : null;
                    var now = env.now();
                    guestBox.textContent = '';
                    var online = rs[0].json && rs[0].json.online;
                    if (Array.isArray(online) && online.length) {
                        add(guestBox, el('h3', null, 'Online guests'), personRows(online, 'Ban IP', function (x) {
                            return el('div', 'ps', x.ref);
                        }, function (x) { askBan(x, doc.activeElement); }));
                    }
                    drawActive(activeRows(rs[0], 'bans'), activeRows(rs[1], 'mutes'));
                    paint(hiddenBox, hiddenHead, 'Hidden now', hidden, 'No picture is hidden.', function (rows) {
                        return personRows(rows, 'Show again', function () { return el('div', 'ps', 'picture hidden'); }, function (x) { rowChange('pic', x, 'has the picture shown again'); });
                    });
                    paint(noimgBox, noimgHead, 'Taken away now', imagesOff, 'Nobody has image posting taken away.', function (rows) {
                        return personRows(rows, 'Give back', function (x) { return add(el('div', 'ps'), doc.createTextNode('taken away by '), byNode(x), doc.createTextNode(' \u00b7 ' + AntsTime.whenText(x.at, now, true))); }, function (x) { rowChange('images', x, 'can post images again'); });
                    });
                }, function () {
                    if (st.dead || st.request !== request) return;
                    drawActive(null, null);
                    paint(hiddenBox, hiddenHead, 'Hidden now', null);
                    paint(noimgBox, noimgHead, 'Taken away now', null);
                });
            }

            // One change: the words for what the hub answers, and the lists asked again afterwards
            function change(name, body, who, doneWords, box) {
                if (st.busy) return;
                st.busy = true;
                st.feedback = name === 'unban' ? banMessage : name === 'unmute' ? muteMessage : msgBox;
                function release() { st.busy = false; }
                hubToken().then(function () {
                    return call('POST', HUB_API + name, body).then(function (r) {                  // (with no token of the hub this sends nothing and answers with status 0)
                        if (r.status === 200) {
                            if (box) box.value = '';
                            say(['Done: ', who, ' ' + doneWords + '.'], 'ok');
                            Promise.resolve(loadLists()).then(release, release);
                            return;
                        }
                        release();
                        if (refused(r)) return;
                        say(failure(name, r, who), 'bad');
                    }, function () { release(); say(['The server did not answer. Try again.'], 'bad'); });
                });
            }
            function failure(name, r, who) {
                var e = r.json && r.json.error;
                if (r.status === 404 && e === 'who') return ['No account has the username “', who, '”. Check the spelling in the lists below.'];
                if (r.status === 403 && e === 'power') return ['You may not do that to this person.'];
                if (r.status === 409 && e === 'offline') return ['An IP ban needs one current address. Refresh and check the player is online.'];
                if (r.status === 409 && e === 'bad') {
                    var words = { ban: ' is banned already.', unban: ' is not banned.', unmute: ' is not muted.', nopic: ': the picture is hidden already.', pic: ': the picture is not hidden.', noimages: ': image posting is taken away already.', images: ': image posting is not taken away.' };
                    return [who, words[name] || ': nothing changed.'];
                }
                if (r.status === 503 && e === 'role') return ['Discord did not confirm the roles just now, so nothing was done. Try again in a minute.'];
                if (r.status === 403 && (e === 'csrf' || e === 'origin')) return ['The page’s token is old. Reload the page.'];
                if (r.status === 429) return ['Too many requests. Wait a few seconds and try again.'];
                return ['That did not work. Reload the page.'];
            }
            function rowChange(name, x, words) {                                                            // a button of a list: the account is its reference, never a name that could mean another person
                if (x.guest) return change(name, { ref: x.ref }, typed('span', null, x.name), words);
                change(name, { account: x.ref }, x.name ? typed('span', null, x.name) : ref(x.ref), words);
            }
            function named(input) {                                                                          // the username of a box, or the line that says what is wrong with it
                var a = accountOf(input.value);
                input.className = a.why ? 'plain err' : 'plain';
                if (a.why) say([a.why], 'bad');
                return a.why ? null : a;
            }
            function mute() {
                var a = named(user.input);
                if (!a) return;
                var text = String(minutes.input.value).replace(/^\s+|\s+$/g, '');
                var n = /^[0-9]{1,5}$/.test(text) ? parseInt(text, 10) : 0;
                minutes.input.className = n >= 1 && n <= MAX_MINUTES ? 'plain' : 'plain err';
                if (n < 1 || n > MAX_MINUTES) { say(['Minutes: a whole number from 1 to ' + MAX_MINUTES + '.'], 'bad'); return; }
                change('mute', { account: a.account, minutes: n }, typed('span', null, a.shown), 'is muted for ' + minutesWords(n), user.input);
            }
            function takeAwayImages() {
                var a = named(imgUser.input);
                if (!a) return;
                change('noimages', { account: a.account }, typed('span', null, a.shown), 'cannot post images now', imgUser.input);
            }
            function hidePicture() {
                var a = named(picUser.input);
                if (!a) return;
                change('nopic', { account: a.account }, typed('span', null, a.shown), 'has the picture hidden', picUser.input);
            }
            // Confirm the named target before choosing which restrictions to apply.
            function askBan(guest, opener) {
                var a = guest ? { shown: guest.name } : named(user.input);
                if (!a || st.keyOff) return;
                var dlg = el('div', 'dlg');
                dlg.setAttribute('role', 'dialog');
                dlg.setAttribute('aria-modal', 'true');
                dlg.setAttribute('aria-labelledby', 'dlg-title');
                var h = el('h2', null);
                h.id = 'dlg-title';
                add(h, doc.createTextNode('Ban '), typed('span', null, a.shown), doc.createTextNode('?'));
                var src = el('div', 'srcrow');
                add(src, add(el('div'), typed('div', 'nm', a.shown), el('div', 'sm', guest ? guest.ref : 'as typed in the Username box')));
                add(dlg, add(el('div', 'dlg-in'), h, src, el('div', 'lead', 'Bans last until lifted. An IP ban affects everyone on the current address, including guests.')));
                var shell, opened = tick();
                function closeAsk() {
                    if (st.keyOff) { st.keyOff(); st.keyOff = null; }
                    if (shell.node.parentNode) shell.node.parentNode.removeChild(shell.node);
                    clearInert();
                    (opener || banButton).focus();
                }
                var cancel = button('Cancel', 'ghost', closeAsk);
                function choice(label, scope) {
                    return button(label, 'bad', function () {
                        if (tick() - opened < ASK_DELAY) return;
                        closeAsk();
                        var body = guest ? { ref: guest.ref, scope: scope } : { account: a.account, scope: scope };
                        change('ban', body, typed('span', null, a.shown), 'is banned', guest ? null : user.input);
                    });
                }
                var foot = add(el('div', 'dlg-foot'), cancel);
                var go = choice('Ban IP', 'ip');
                if (!guest) add(foot, choice('Ban Account', 'account'));
                add(foot, go);
                if (!guest) {
                    go = choice('Ban Both (Account + IP)', 'both');
                    add(foot, go);
                }
                add(dlg, foot);
                shell = questionBox(dlg, cancel, go, closeAsk);
                add(host, shell.node);
                inertOthers(shell.node);
                doc.addEventListener('keydown', shell.onKey, true);
                st.keyOff = function () { doc.removeEventListener('keydown', shell.onKey, true); };
                shell.focus.focus();
            }

            return hubToken().then(function () { return loadLists(); });
        }

        // ---- the section "Log": what moderators and admins did in the chat, and the decisions on maps, newest first ----
        function renderOverview(host) {
            var metrics = el('div', 'metrics'), activity = panel('Recent admin actions');
            var refresh = button('Refresh', 'sm', function () { host.textContent = ''; renderOverview(host); });
            var owner = DISCORD && me.role === 'owner';
            var agents = owner ? panel('Recent agent actions') : null;
            function metric(label, target) {
                var value = el('b', null, '…');
                var link = button('', 'metric', function () {
                    SECTIONS.forEach(function (s) { if (s.id === target) show(s); });
                });
                add(metrics, add(link, el('span', null, label), value));
                return value;
            }
            var matches = metric('Active matches', ROOMS ? 'rooms' : 'status');
            var online = metric('Online incl. guests', 'status');
            var pending = metric('Pending maps', 'maps');
            var bridge = owner ? metric('Discord Bridge', 'discord') : null;
            add(host, add(el('div', 'stop'), el('h2', null, 'Overview'), refresh), metrics, agents, activity);
            function count(node, number) { node.textContent = typeof number === 'number' ? String(number) : 'Unavailable'; }
            refresh.disabled = true;
            var tasks = [busyCounts().then(function (data) { count(matches, data && data.matches); }),
                call('GET', HUB_API + 'status').then(function (r) {
                    if (!refused(r)) count(online, r.status === 200 && r.json && r.json.online);
                }, function () { count(online); }),
                call('GET', '/admin/api/maps?state=' + 'waiting').then(function (r) {
                    if (refused(r)) return;
                    var n = r.status === 200 && r.json && r.json.counts && r.json.counts.waiting;
                    count(pending, n);
                    if (typeof n === 'number' && current.id === 'overview') { waiting = n; paintTabs(); }
                }, function () { count(pending); }),
                renderLog(activity, true)];
            function showBridge(state) {
                bridge.textContent = !state ? 'Unavailable' : state.active ? 'Active' : state.configured ? 'Paused' : 'Off';
                var entries = state && state.recent_log;
                if (!entries || !entries.length) add(agents, el('p', 'none', entries ? 'No recent agent actions.' : 'Agent history unavailable.'));
                (entries || []).slice(0, 5).forEach(function (e) {
                    add(agents, add(el('div', 'arow2'), el('span', 'tm', AntsTime.whenText(e.at, env.now(), true)),
                        typed('span', 'wh', e.key_name || 'Unknown agent'), el('span', 'wt', e.tool + (e.ok ? ' · OK' : ' · Error'))));
                });
            }
            if (owner) tasks.push(call('GET', DISCORD.statusPath).then(function (r) {
                if (!refused(r)) showBridge(r.status === 200 && r.json && r.json.ok ? r.json : null);
            }, function () { showBridge(null); }));
            Promise.all(tasks).then(function () { refresh.disabled = false; });
        }

        function renderLog(host, compact) {
            var st = { mode: 'all', chat: null, maps: null, bots: null, rooms: null };
            var tools = el('div', 'mtools lhead'), lead = el('p', 'alead'), body = el('div');
            var search = el('input', 'log-search');
            search.type = 'search';
            search.placeholder = 'Search actions or names';
            search.setAttribute('aria-label', search.placeholder);
            search.addEventListener('input', draw);
            if (!compact) add(host, tools, search, lead);
            add(host, body);
            body.textContent = 'Loading actions…';

            function who(actor, name) {                                                                 // a person is a username, else the short code that the hub keeps; the command line is the terminal
                var w = el('span', 'wh');
                if (actor === 'terminal') return add(w, doc.createTextNode('terminal'));
                if (name) return add(w, typed('span', null, name));
                return add(w, REFERENCE.test(actor || '') ? ref(actor) : doc.createTextNode('someone'));
            }
            function tag(src, tagged) { return tagged ? el('span', 'src ' + src, src === 'chat' ? 'Chat' : src === 'room' ? 'Room' : 'Map') : null; }         // (the filter All says which list a row came from)
            function chatText(r, tagged) {
                var wt = add(el('span', 'wt'), tag('chat', tagged));
                var target = r.target ? (r.target_name ? typed('span', null, r.target_name) : ref(r.target)) : null;
                if (r.action === 'del_img') {
                    add(wt, doc.createTextNode('Deleted the image on line ' + r.detail + (target ? ' by ' : '')), target);
                } else if (r.action === 'del') {
                    add(wt, doc.createTextNode(r.detail === 'purge' ? 'Deleted the recent lines of ' : 'Deleted line ' + r.detail + (target ? ' by ' : '')), target);
                } else if (r.action === 'mute') {
                    add(wt, doc.createTextNode('Muted '), target, doc.createTextNode(' for ' + minutesWords(parseInt(r.detail, 10) || 0)));
                } else if (CHAT_ACTIONS[r.action]) {
                    add(wt, doc.createTextNode(CHAT_ACTIONS[r.action] + ' '), target);
                    if (r.action.indexOf('bots_') === 0 && r.detail) add(wt, typed('span', 'why', r.detail));              // (the numbers of the batch, as the hub keeps them: "1000 every 0s", "stopped 3 dropped 940")
                } else {
                    add(wt, typed('span', null, r.action), doc.createTextNode(' '), target);
                }
                return wt;
            }
            function mapText(r, tagged) {
                var wt = add(el('span', 'wt'), tag('map', tagged));
                add(wt, doc.createTextNode(MAP_ACTIONS[r.action] || ''), typed('em', null, r.target));
                if (r.detail) add(wt, doc.createTextNode(' '), r.action === 'map_declined' ? add(el('span', 'why', 'Reason: '), typed('span', null, r.detail)) : typed('span', 'why', r.detail));
                if (!MAP_ACTIONS[r.action]) add(wt, doc.createTextNode(' '), typed('span', null, r.action));
                return wt;
            }
            function botText(r, tagged) {                                                                 // (a line about the matches of computer players: the schedule's name or the map is typed text)
                var wt = add(el('span', 'wt'), tagged ? el('span', 'src bot', 'Bot') : null);
                add(wt, doc.createTextNode((BOTS && BOTS.logActions[r.action]) || ''), typed('em', null, r.target));
                if (r.detail) add(wt, doc.createTextNode(' '), typed('span', 'why', BOTS ? BOTS.logDetail(r) : r.detail));
                if (!(BOTS && BOTS.logActions[r.action])) add(wt, doc.createTextNode(' '), typed('span', null, r.action));
                return wt;
            }
            function roomText(r, tagged) {                                                               // (a line about a room: its code and what was in it, both typed or chosen by people)
                var wt = add(el('span', 'wt'), tag('room', tagged));
                add(wt, doc.createTextNode(r.action === 'room_closed' ? 'Force-closed room ' : ''), typed('em', null, r.target));
                if (r.detail) add(wt, doc.createTextNode(' '), typed('span', 'why', r.detail));
                if (r.action !== 'room_closed') add(wt, doc.createTextNode(' '), typed('span', null, r.action));
                return wt;
            }
            function draw() {
                var chat = st.chat || [], maps = st.maps || [], bots = st.bots || [], rooms = st.rooms || [], now = env.now();
                tools.textContent = '';
                var chips = el('span', 'chips');
                chips.setAttribute('role', 'tablist');
                [['all', 'All (' + (chat.length + maps.length + bots.length + rooms.length) + ')'], ['chat', 'Chat actions (' + chat.length + ')'], ['maps', 'Map decisions (' + maps.length + ')'], ['bots', 'Bot matches (' + bots.length + ')'], ['rooms', 'Rooms (' + rooms.length + ')']].forEach(function (c) {
                    var b = el('button', 'chip' + (c[0] === st.mode ? ' on' : ''), c[1]);
                    b.type = 'button';
                    b.setAttribute('role', 'tab');
                    b.setAttribute('aria-selected', c[0] === st.mode ? 'true' : 'false');
                    b.addEventListener('click', function () { if (c[0] !== st.mode) { st.mode = c[0]; draw(); } });
                    add(chips, b);
                });
                add(tools, chips);
                lead.textContent = st.mode === 'rooms' ? 'The rooms that were force-closed.' : st.mode === 'bots' ? 'What was started and stopped, the schedules that were added, changed or deleted, and the changes of the rotation lists.' : st.mode === 'maps' ? 'What was decided about the maps that players sent.' : st.mode === 'chat' ? 'What moderators and admins did in the chat, the last 30 days.' : 'Chat actions (the last 30 days), map decisions, bot matches and rooms, newest first.';
                body.textContent = '';
                if (st.chat === null) add(body, message('The chat’s log could not be loaded.'));
                if (st.maps === null) add(body, message('The map decisions could not be loaded.'));
                if (st.bots === null) add(body, message('The bot matches’ log could not be loaded.'));
                if (st.rooms === null) add(body, message('The rooms’ log could not be loaded.'));
                var rows = [];
                if (st.mode === 'all' || st.mode === 'chat') chat.forEach(function (r) { rows.push({ at: r.at, src: 'chat', who: who(r.actor, r.actor_name), what: chatText(r, st.mode === 'all') }); });
                if (st.mode === 'all' || st.mode === 'bots') bots.forEach(function (r) { rows.push({ at: r.at, src: 'bot', who: who(r.ref, r.who), what: botText(r, st.mode === 'all') }); });
                if (st.mode === 'all' || st.mode === 'maps') maps.forEach(function (r) { rows.push({ at: r.at, src: 'map', who: who(r.ref, r.who), what: mapText(r, st.mode === 'all') }); });
                if (st.mode === 'all' || st.mode === 'rooms') rooms.forEach(function (r) { rows.push({ at: r.at, src: 'room', who: who(r.ref, r.who), what: roomText(r, st.mode === 'all') }); });
                rows.sort(function (a, b) { return b.at - a.at; });                                        // (newest first; a stable sort keeps the order of the log for one second)
                var query = (search.value || '').trim().toLowerCase();
                if (compact) rows = rows.slice(0, 5);
                else if (query) rows = rows.filter(function (row) {
                    return (row.who.textContent + ' ' + row.what.textContent).toLowerCase().indexOf(query) !== -1;
                });
                var hd = el('div', 'ahd');
                add(hd, el('span', null, 'When'), el('span', null, 'Who'), el('span', null, 'What'));
                var list = el('div', 'alist2');
                rows.forEach(function (r) {
                    add(list, add(el('div', 'arow2'), el('span', 'tm', AntsTime.whenText(r.at, now, true)), r.who, r.what));
                });
                if (rows.length) add(body, hd, list);
                else if (st.chat !== null && st.maps !== null && st.bots !== null && st.rooms !== null) add(body, el('p', 'none', query ? 'No matching actions.' : 'Nothing was done in this time.'));
                if (!compact) add(body, el('div', 'logfoot', 'People are shown by their Discord username. A person with no profile left is shown by the short code that the hub keeps for them.'));
            }
            // the server filters the log by the kind of line (maps, bots), so that a kind that is busy never pushes the other kind out of the newest lines that each call gives
            return Promise.all([call('GET', HUB_API + 'modlog'), call('GET', '/admin/api/audit?kind=maps'), call('GET', '/admin/api/audit?kind=bots'), call('GET', '/admin/api/audit?kind=rooms')]).then(function (rs) {
                for (var i = 0; i < rs.length; i++) if (refused(rs[i])) return;
                st.chat = rs[0].status === 200 ? rs[0].json.modlog || [] : null;
                st.maps = rs[1].status === 200 ? rs[1].json.entries || [] : null;
                st.bots = rs[2].status === 200 ? rs[2].json.entries || [] : null;
                st.rooms = rs[3].status === 200 ? rs[3].json.entries || [] : null;
                draw();
            }, function () { st.chat = st.maps = st.bots = st.rooms = null; draw(); });
        }

        // ---- the section "Status": matches and players, the role checks, the pictures, the chat's store and the versions ----
        function busyCounts() {
            return env.fetch('/busy', { credentials: 'omit' }).then(function (r) {
                return r.status === 200 ? r.json() : null;
            }).catch(function () { return null; });
        }
        function renderStatus(host) {
            var top = el('div', 'stop'), upd = el('span', 'upd'), grid = el('div', 'sgrid'), refresh = button('Refresh', 'sm', function () { load(); });
            add(top, upd, refresh);
            add(host, top, grid);

            function kv(k, v, small, cls) {
                var r = el('div', 'kv' + (cls ? ' ' + cls : ''));
                var vv = el('span', 'v', v);
                if (small) add(vv, doc.createTextNode(' '), el('small', null, small));
                return add(r, el('span', 'k', k), vv);
            }
            function stamp() {                                                                           // the site's own version, from the stamps of the bar (the build wrote them in; a page that nobody stamped has none)
                var bar = doc.querySelector ? doc.querySelector('header.topnav[data-version], header.sb[data-version]') : null;
                function got(k) { var v = bar && bar.getAttribute(k) || ''; return v && v.indexOf('@') < 0 ? v : ''; }
                return { version: got('data-version'), build: got('data-build'), built: got('data-built') };
            }
            function state(cls, word, line) { return add(el('div', 'state'), el('span', 'tg ' + cls + ' big', word), doc.createTextNode(line)); }
            function rightNow(busy) {
                var p = panel('Right now');
                if (!busy) return add(p, message('The game server did not answer.'));
                return add(p, kv('Matches running', String(busy.matches)), kv('Players on the game server', String(busy.players), 'in matches and lobbies'));
            }
            function roles(s) {
                var p = panel('Role checks', 'The chat asks Discord who has the admin and moderator roles, about every 3 minutes.');
                var h = s.health;
                if (h.roles === 'ok') add(p, state('active', 'Working', 'Roles known for ' + h.roles_known + ' accounts'), el('div', 'note', 'If this says Refused or Not answering, the page stays shut for everyone but the owner’s account.'));
                else if (h.roles === 'refused') {
                    var minutes = Math.max(1, Math.ceil((h.retry || 0) / 60));
                    add(p, state('bad', 'Refused', 'Discord said no (' + (h.kind || 'unknown') + ', status ' + h.status + ')'), el('div', 'note bad', 'Nobody holds a role while Discord refuses. This page and the moderators’ tools stay shut, except for the owner’s account. The hub tries again in about ' + minutes + (minutes === 1 ? ' minute.' : ' minutes.')));
                } else if (h.roles === 'down') add(p, state('warn', 'Not answering', 'Discord did not answer the last check'), el('div', 'note', 'Roles that are not a few minutes old are not believed: the page stays shut for everyone but the owner’s account until Discord answers.'));
                else add(p, state('warn', 'Off', 'No role is asked of Discord'), el('div', 'note', 'Nobody holds a role: only the owner’s account gets in.'));
                return p;
            }
            function pictures(s) {
                var p = panel('Pictures from Discord', 'The last time the hub fetched a person’s picture.');
                var l = s.last_picture, k = l && PICTURE_KINDS[l.kind];
                if (!l) return add(p, state('', 'none yet', 'No picture was fetched since the hub started'));
                return add(p, state(k ? k[0] : 'warn', String(k ? l.kind : 'unknown'), (k ? k[1] : 'Something that this page does not know') + ' · ' + ago(l.age)));
            }
            function store(s) {
                var p = panel('Chat store', 'The hub’s own database: the lines, bans, mutes and the log.');
                var t = s.store, pct = t.limit ? Math.floor(t.bytes * 100 / t.limit) : 0;
                var meter = el('div', 'meter'), fill = el('i', pct >= 90 ? 'b' : pct >= 70 ? 'w' : '');
                fill.style.width = Math.min(100, pct) + '%';
                add(meter, fill);
                add(p, kv('Database', megabytes(t.bytes) + ' of ' + megabytes(t.limit, true) + ' MB', pct + '%'), meter,
                    kv('Log file', megabytes(t.log) + ' MB'), kv('Lines kept', String(t.lines), t.oldest ? 'the oldest from ' + AntsTime.whenText(t.oldest, env.now(), true) : null),
                    kv('Pictures kept', String(t.pictures), megabytes(t.picture_bytes) + ' of ' + megabytes(t.picture_bytes_max, true) + ' MB'));
                var im = s.images;
                if (im && im.on) add(p, kv('Chat images', im.files + ' kept', megabytes(im.bytes) + ' of ' + megabytes(im.bytes_max, true) + ' MB'),
                    kv('Image converter', im.converter === 'ok' ? 'Working' : 'Not answering', im.last === null ? 'no image yet' : 'last image ' + ago(im.last)));
                add(p, kv('Switched off / blocked', t.off + ' / ' + t.blocked));
                return p;
            }
            function versions(s) {
                var p = panel('Versions'), site = stamp();
                if (site.version) add(p, kv('Site', site.version, site.build ? 'build ' + site.build + (site.built ? ' · built ' + AntsTime.stampText(site.built, env.now()) : '') : null, 'stack'));
                var v = s.version;
                if (v) add(p, kv('Chat hub', 'code ' + v.code, 'running since ' + AntsTime.whenText(v.started, env.now(), true), 'stack'));
                return p;
            }
            function draw(busy, hubStatus) {
                grid.textContent = '';
                upd.textContent = 'Checked ' + AntsTime.whenText(env.now() / 1000, env.now(), true);
                var c1 = el('div', 'cc'), c2 = el('div', 'cc');
                add(c1, rightNow(busy));
                if (hubStatus) { add(c1, roles(hubStatus), pictures(hubStatus)); add(c2, store(hubStatus), versions(hubStatus)); }
                else { var p = panel('The chat hub'); add(c2, add(p, message('The chat hub did not answer.'))); }
                add(grid, c1, c2);
            }
            function load() {
                refresh.disabled = true;
                return Promise.all([busyCounts(), call('GET', HUB_API + 'status')]).then(function (rs) {
                    refresh.disabled = false;
                    if (refused(rs[1])) return;
                    var busy = rs[0] && typeof rs[0].matches === 'number' && typeof rs[0].players === 'number' ? rs[0] : null;
                    draw(busy, rs[1].status === 200 && rs[1].json && rs[1].json.health && rs[1].json.store ? rs[1].json : null);
                }, function () { refresh.disabled = false; draw(null, null); });
            }
            return load();
        }

        function start() {
            return call('GET', '/admin/api/me').then(function (r) {
                if (r.status === 200 && r.json && typeof r.json.csrf === 'string' && r.json.csrf !== '') { me = r.json; hub = null; return showShell(); }
                return showRefusal(r.status, r.json);
            }, function () { return showRefusal(0, {}); });
        }

        return { start: start, state: function () { return { me: me }; }, sections: function () { return SECTIONS.map(function (x) { return x.id; }); } };
    }

    return { create: create, cleanDescription: cleanDescription, leftWords: leftWords, accountOf: accountOf };
});
