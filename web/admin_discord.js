// Owner-only "Discord Bridge" section of /admin (docs/DISCORD_BRIDGE.md).
// Never rendered or called for non-owner Admins or Moderators: web/admin_page.js only registers this tab when me.role === 'owner',
// and hub/discorddoor.py independently rejects any non-owner with 403 owner_only.
// ES5, no innerHTML, all user/channel text written via textContent.
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsAdminDiscord = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var BASE = '/hub/discord/manage/';

    function render(host, h) {
        var doc = h.doc, env = h.env, el = h.el, add = h.add, button = h.button, panel = h.panel, message = h.message, typed = h.typed, toast = h.toast, refused = h.refused;
        var csrf = '';
        var revealedKey = null;

        function req(method, path, body) {
            var init = { method: method, credentials: 'same-origin', headers: {} };
            if (method === 'POST') {
                if (!csrf) return Promise.resolve({ status: 0, json: {} });
                init.headers['Content-Type'] = 'application/json';
                init.headers['X-Ants-Csrf'] = csrf;
                init.body = JSON.stringify(body || {});
            }
            return env.fetch(BASE + path, init).then(function (r) {
                return r.json().then(function (j) { return { status: r.status, json: j }; }, function () { return { status: r.status, json: {} }; });
            });
        }

        function draw(state) {
            host.textContent = '';
            var top = panel('Discord MCP + REST Bridge (Owner only)');
            var badge = el('p', 'small', state.configured
                ? (state.active ? 'Status: Active (DISCORD_BOT_TOKEN configured, runtime switch ON).' : 'Status: Paused (DISCORD_BOT_TOKEN configured, runtime switch OFF).')
                : 'Status: Disabled on server (DISCORD_BOT_TOKEN is not set in the hub environment).');
            add(top, badge);
            var toggleBtn = button(state.enabled ? 'Pause bridge (Kill switch OFF)' : 'Enable bridge (Kill switch ON)', state.enabled ? 'bad' : 'ok', function () {
                req('POST', 'toggle', { enabled: !state.enabled }).then(function (r) {
                    if (refused(r)) return;
                    if (r.status === 200) { toast(r.json.enabled ? 'Discord bridge enabled.' : 'Discord bridge paused.'); load(); }
                    else toast('Could not update bridge state.');
                });
            });
            add(top, add(el('div', 'btnrow'), toggleBtn));
            add(host, top);

            if (revealedKey) {
                var box = panel('New API key — copy now (shown once)');
                add(box, el('p', 'small', 'Store this bearer token safely. It will never be shown again:'));
                var code = el('code', 'refn', revealedKey);
                add(box, add(el('div', 'row'), code, button('Dismiss', 'ghost', function () { revealedKey = null; draw(state); })));
                add(host, box);
            }

            // Allowlisted channels panel
            var chPanel = panel('Allowlisted Channels (' + state.channels.length + ' / ' + state.max_channels + ')');
            var chIdIn = el('input');
            chIdIn.type = 'text';
            chIdIn.placeholder = 'Channel ID (17-20 digits)';
            var chLabelIn = el('input');
            chLabelIn.type = 'text';
            chLabelIn.placeholder = 'Label (e.g. #announcements)';
            var chWriteLbl = el('label', 'small');
            var chWriteIn = el('input');
            chWriteIn.type = 'checkbox';
            add(chWriteLbl, chWriteIn, doc.createTextNode(' Allow write (post_message)'));
            var chMsg = el('div');
            var chAddBtn = button('Save channel', 'ok', function () {
                chMsg.textContent = '';
                req('POST', 'channels', { channel_id: chIdIn.value.trim(), label: chLabelIn.value.trim(), allow_write: !!chWriteIn.checked }).then(function (r) {
                    if (refused(r)) return;
                    if (r.status === 200) { chIdIn.value = ''; chLabelIn.value = ''; chWriteIn.checked = false; toast('Channel allowlist updated.'); load(); }
                    else add(chMsg, message('Could not save channel (' + (r.json && r.json.error || r.status) + ').'));
                });
            });
            add(chPanel, add(el('div', 'inw'), chIdIn, chLabelIn), add(el('div', 'btnrow'), chWriteLbl, chAddBtn), chMsg);
            if (!state.channels.length) {
                add(chPanel, el('p', 'small', 'No channels allowlisted yet. AI agents cannot access any channel until you add one.'));
            } else {
                state.channels.forEach(function (c) {
                    var row = el('div', 'row');
                    add(row, el('code', 'refn', c.channel_id), doc.createTextNode(' '), typed('span', null, c.label || '(no label)'),
                        el('span', 'small', c.allow_write ? ' [read + write]' : ' [read only]'),
                        button('Remove', 'bad ghost', function () {
                            req('POST', 'channels/remove', { channel_id: c.channel_id }).then(function (r) {
                                if (refused(r)) return;
                                if (r.status === 200) { toast('Channel removed.'); load(); }
                                else toast('Could not remove channel.');
                            });
                        }));
                    add(chPanel, row);
                });
            }
            add(host, chPanel);

            // Agent API keys panel
            var keyPanel = panel('AI Agent API Keys (' + state.keys.length + ' / ' + state.max_keys + ')');
            var kNameIn = el('input');
            kNameIn.type = 'text';
            kNameIn.placeholder = 'Agent name (e.g. Antigravity, Claude, Cursor)';
            var kScopeSel = el('select');
            [['read', 'Read only (list/read/search)'], ['write', 'Read + Write (post to write-allowed channels)']].forEach(function (pair) {
                var o = el('option', null, pair[1]);
                o.value = pair[0];
                add(kScopeSel, o);
            });
            var kDaysSel = el('select');
            (state.days || [7, 30, 90]).forEach(function (d) {
                var o = el('option', null, d + ' days');
                o.value = String(d);
                if (d === 30) o.selected = true;
                add(kDaysSel, o);
            });
            var kMsg = el('div');
            var kAddBtn = button('Create key', 'ok', function () {
                kMsg.textContent = '';
                req('POST', 'keys', { name: kNameIn.value.trim(), scope: kScopeSel.value, days: parseInt(kDaysSel.value, 10) }).then(function (r) {
                    if (refused(r)) return;
                    if (r.status === 200 && r.json && r.json.key) {
                        revealedKey = r.json.key;
                        kNameIn.value = '';
                        toast('API key created.');
                        load();
                    } else add(kMsg, message('Could not create key (' + (r.json && r.json.error || r.status) + ').'));
                });
            });
            add(keyPanel, add(el('div', 'inw'), kNameIn, kScopeSel, kDaysSel), add(el('div', 'btnrow'), kAddBtn), kMsg);
            if (!state.keys.length) {
                add(keyPanel, el('p', 'small', 'No active API keys.'));
            } else {
                state.keys.forEach(function (k) {
                    var row = el('div', 'row');
                    add(row, el('code', 'refn', k.id), doc.createTextNode(' '), typed('b', null, k.name),
                        el('span', 'small', ' [' + k.scope + '] · ' + k.calls + ' calls'),
                        button('Revoke', 'bad ghost', function () {
                            req('POST', 'keys/revoke', { id: k.id }).then(function (r) {
                                if (refused(r)) return;
                                if (r.status === 200) { toast('Key revoked.'); load(); }
                                else toast('Could not revoke key.');
                            });
                        }));
                    add(keyPanel, row);
                });
            }
            add(host, keyPanel);
        }

        function load() {
            req('GET', 'status').then(function (r) {
                if (refused(r)) return;
                if (r.status === 200 && r.json && r.json.ok) {
                    csrf = r.json.csrf || '';
                    draw(r.json);
                } else {
                    host.textContent = '';
                    add(host, message('Could not load Discord Bridge settings (' + (r.json && r.json.error || r.status) + ').'));
                }
            }, function () {
                host.textContent = '';
                add(host, message('Could not reach the hub.'));
            });
        }

        load();
    }

    return { render: render };
});
