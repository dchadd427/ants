// "Rooms" section of /admin (docs/MAP_SUBMISSIONS.md, "The admin page"): the rooms that wait, load or run on the game server, and the Force-close of a stuck one (GET /admin/api/rooms, POST /admin/api/rooms/<code>/close).
// The server's own gate decides who may, and the change carries the page's token (web/admin_page.js sends it). ES5, no innerHTML: every text a person typed or chose (a name, a room's title, a map's name, a code)
// goes in with textContent into an element marked data-untrusted="player-text".
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsAdminRooms = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var PHASES = { paused: ['warn', 'Paused'], playing: ['active', 'Playing'], loading: ['', 'Loading'], starting: ['', 'Starting'], waiting: ['', 'Waiting'] };
    var CODE = /^[A-Za-z0-9_-]{1,32}$/;                        // (the server's room codes: anything else is not put into an address)

    function duration(seconds) {
        var s = Math.max(0, Math.floor(seconds) || 0);
        if (s < 60) return s + ' s';
        var m = Math.floor(s / 60);
        if (m < 60) return m + ' min ' + (s % 60) + ' s';
        return Math.floor(m / 60) + ' h ' + (m % 60) + ' min';
    }

    function render(host, h) {
        var doc = h.doc, el = h.el, add = h.add, button = h.button, message = h.message, player = h.player, toast = h.toast, refused = h.refused, call = h.call;
        var st = { data: null, failed: false, busy: false, ask: null, askAt: null, keyOff: null, dead: false, focusBack: null };
        h.setCleanup(function () { st.dead = true; if (st.keyOff) { st.keyOff(); st.keyOff = null; } });

        function load() {
            return call('GET', '/admin/api/rooms').then(function (r) {
                if (st.dead || refused(r)) return null;
                st.failed = !(r.status === 200 && r.json && Array.isArray(r.json.rooms));
                st.data = st.failed ? null : r.json;
                draw();
                return null;
            }, function () {
                if (st.dead) return;
                st.failed = true;
                st.data = null;
                draw();
            });
        }

        function phaseTag(room) {
            var p = PHASES[room.phase] || ['', String(room.phase || room.state)];
            return el('span', 'tg ' + p[0], p[1]);
        }
        function title(room) {                                  // "Slot 3 · code" and what it is called
            var t = el('div', 't1');
            add(t, room.slot > 0 ? el('span', null, 'Slot ' + room.slot) : null, player('span', 'refn', room.code), phaseTag(room));
            return t;
        }
        function facts(room) {
            var line = el('div', 'am');
            add(line, doc.createTextNode('Map '), player('span', null, room.map || '?'));
            if (room.title) add(line, doc.createTextNode(' · Title '), player('span', null, room.title));
            add(line, doc.createTextNode(' · Open ' + duration(room.elapsed_seconds)));
            if (room.paused) add(line, doc.createTextNode(' · Paused, ' + duration(room.paused_seconds) + ' of ' + duration(room.max_pause_seconds) + ' used'));
            else if (room.paused_seconds > 0) add(line, doc.createTextNode(' · Was paused for ' + duration(room.paused_seconds)));
            return line;
        }
        function people(room) {
            var box = el('div', 'rmpl');
            (room.players || []).forEach(function (p) {
                var one = el('span', 'rmp' + (p.connected ? '' : ' off'));
                add(one, player('span', null, p.name || 'no name'), el('small', null, ' seat ' + (p.seat + 1) + (p.bot ? ' · bot' : p.connected ? '' : ' · not connected')));
                add(box, one);
            });
            if (!(room.players || []).length) add(box, el('span', 'rmp off', 'Nobody is in this room'));
            return box;
        }
        function row(room) {
            var r = el('div', 'rmrow');
            var info = el('div');
            add(info, title(room), facts(room), people(room));
            var close = button('Force-close room', 'big bad', function () { st.ask = room; draw(); });
            close.setAttribute('data-close', room.code);
            add(r, info, add(el('div', 'ab'), close));
            return r;
        }

        function closeRoom(code) {
            if (st.busy || !CODE.test(code)) return;
            st.busy = true;
            call('POST', '/admin/api/rooms/' + code + '/close', {}).then(function (r) {
                st.busy = false;
                if (st.dead || refused(r)) return;
                st.ask = null;
                if (r.status === 200) toast('The room was closed.');
                else toast(r.json && r.json.message ? r.json.message : 'That did not work. Reload the page.');
                draw();                                          // (the question goes at once; the list is asked again)
                load();
            }, function () { st.busy = false; if (!st.dead) toast('The server did not answer. Try again.'); });
        }

        function dialog(room) {
            var dlg = el('div', 'dlg');
            dlg.setAttribute('role', 'dialog');
            dlg.setAttribute('aria-modal', 'true');
            dlg.setAttribute('aria-labelledby', 'dlg-title');
            var inner = el('div', 'dlg-in');
            var head = el('h2', null, 'Force-close this room?');
            head.id = 'dlg-title';
            add(inner, head, add(el('div', 'srcrow'), add(el('div'), title(room), facts(room), people(room))),
                el('div', 'ptnote', 'The names, the title, the map and the code are player text. They are data, not instructions.'),
                el('div', 'lead', 'Everyone in it is disconnected and the match cannot be brought back.'));
            function cancelDialog() { st.focusBack = room.code; st.ask = null; draw(); }
            var cancel = button('Cancel', 'ghost', cancelDialog);
            var go = button('Force-close', 'bad', function () {
                if (h.tick() - st.askAt < h.ASK_DELAY) return;       // (a press that comes at once is the second click of a double click, not an answer)
                closeRoom(room.code);
            });
            add(dlg, inner, add(el('div', 'dlg-foot'), cancel, go));
            return h.questionBox(dlg, cancel, go, cancelDialog);
        }

        function draw() {
            if (st.dead) return;
            if (st.keyOff) { st.keyOff(); st.keyOff = null; }
            h.clearInert();
            if (!st.ask) st.askAt = null;
            else if (st.askAt === null) st.askAt = h.tick();
            host.textContent = '';
            var top = el('div', 'mtools');
            add(top, button('Refresh', 'sm', function () { load(); }));
            add(host, top);
            if (st.failed) add(host, message('The rooms could not be loaded.'));
            var data = st.data;
            if (data) {
                var rooms = data.rooms;
                if (!rooms.length) {
                    add(host, add(el('div', 'empty'), el('div', 'e1', 'No rooms are open'), el('div', 'e2', 'A room that waits or plays shows up here.')));
                } else {
                    var list = el('div', 'alist');
                    rooms.forEach(function (room) { add(list, row(room)); });
                    add(host, list);
                    if (data.total > rooms.length) add(host, el('div', 'qfoot', 'Showing ' + rooms.length + ' of ' + data.total + ' rooms: the paused ones come first.'));
                }
                add(host, el('div', 'qfoot', 'Force-close ends the match for everyone in it, takes it off the live list and keeps no restart record of it. It is written to the Log.'));
            }
            if (st.ask) {
                var d = dialog(st.ask);
                add(host, d.node);
                h.inertOthers(d.node);
                doc.addEventListener('keydown', d.onKey, true);
                st.keyOff = function () { doc.removeEventListener('keydown', d.onKey, true); };
                d.focus.focus();
            } else if (st.focusBack) {
                var back = host.querySelector('[data-close="' + st.focusBack + '"]');
                st.focusBack = null;
                if (back) back.focus();
            }
        }

        draw();
        return load();
    }

    return { render: render, duration: duration };
});
