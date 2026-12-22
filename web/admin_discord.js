// Owner-only "Discord Bridge" section of /admin (docs/DISCORD_BRIDGE.md).
// Never rendered or called for non-owner Admins or Moderators: web/admin_page.js only registers this tab when me.role === 'owner',
// and hub/discorddoor.py independently rejects any non-owner with 403 owner_only.
// ES5, DOM-safe textContent only with data-untrusted markers (never builds HTML from strings).
(function (root, factory) {
    var api = factory();
    if (typeof module === 'object' && module.exports) module.exports = api;
    else root.AntsAdminDiscord = api;
})(typeof self !== 'undefined' ? self : this, function () {
    'use strict';

    var BASE = '/hub/discord/manage/';
    var SNOWFLAKE = /^[1-9][0-9]{4,19}$/;
    var DATE_RE = /^(\d{4})-(\d{2})-(\d{2})$/;
    var WRITE_TOOLS = { post_message: true, update_thread: true, edit_message: true, delete_message: true, create_thread: true };
    var PAGE_SIZES = [25, 50, 100];

    function parseDateEpoch(value, endOfDay) {
        if (!value) return 0;
        var m = DATE_RE.exec(String(value).replace(/^\s+|\s+$/g, ''));
        if (!m) return NaN;
        var y = parseInt(m[1], 10), mo = parseInt(m[2], 10), d = parseInt(m[3], 10);
        var dt = new Date(y, mo - 1, d, endOfDay ? 23 : 0, endOfDay ? 59 : 0, endOfDay ? 59 : 0, endOfDay ? 999 : 0);
        if (dt.getFullYear() !== y || dt.getMonth() !== mo - 1 || dt.getDate() !== d) return NaN;
        return Math.max(0, Math.floor(dt.getTime() / 1000));
    }

    function formatStamp(sec, nowMs) {
        if (typeof sec !== 'number' || !isFinite(sec) || sec <= 0) return '';
        if (typeof AntsTime === 'object' && AntsTime && typeof AntsTime.whenText === 'function') {
            return AntsTime.whenText(sec, nowMs, true);
        }
        return String(Math.floor(sec));
    }

    function isoTooltip(sec) {
        if (typeof sec !== 'number' || !isFinite(sec) || sec <= 0) return '';
        if (typeof AntsTime === 'object' && AntsTime && typeof AntsTime.fullText === 'function') {
            return AntsTime.fullText(sec);
        }
        return String(Math.floor(sec));
    }

    function discordMessageUrl(guildId, channelId, threadId, messageId) {
        var target = threadId && SNOWFLAKE.test(threadId) ? threadId : channelId;
        if (!guildId || !SNOWFLAKE.test(guildId) || !target || !SNOWFLAKE.test(target) || !messageId || !SNOWFLAKE.test(messageId)) {
            return null;
        }
        return 'https://discord.com/channels/' + guildId + '/' + target + '/' + messageId;
    }

    function render(host, h) {
        var doc = h.doc, env = h.env, el = h.el, add = h.add, button = h.button, panel = h.panel, message = h.message, typed = h.typed, toast = h.toast, refused = h.refused;
        var csrf = '';
        var revealedKey = null;
        var currentState = null;
        var histHost = null;
        var hist = {
            page: 1,
            pageSize: 25,
            tool: '',
            status: '',
            keyId: '',
            channel: '',
            fromDate: '',
            toDate: '',
            search: '',
            loading: false,
            error: '',
            data: null,
            seq: 0
        };

        function nowMs() {
            return env && typeof env.now === 'function' ? env.now() : Date.now();
        }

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

        function hasActiveFilters() {
            return !!(hist.tool || hist.status || hist.keyId || hist.channel || hist.fromDate || hist.toDate || hist.search);
        }

        function buildHistoryPayload() {
            var since = parseDateEpoch(hist.fromDate, false);
            var until = parseDateEpoch(hist.toDate, true);
            if (isNaN(since) || isNaN(until)) {
                return { error: 'Pick valid calendar dates for the date range.' };
            }
            if (since > 0 && until > 0 && since > until) {
                return { error: 'The start date must not be after the end date.' };
            }
            var payload = { page: hist.page, page_size: hist.pageSize };
            if (hist.tool) payload.tool = hist.tool;
            if (hist.status) payload.status = hist.status;
            if (hist.keyId) payload.key_id = hist.keyId;
            if (hist.channel) payload.channel = hist.channel;
            if (since > 0) payload.since = since;
            if (until > 0) payload.until = until;
            if (hist.search) payload.search = hist.search;
            return { payload: payload };
        }

        function loadHistory() {
            if (!histHost) return Promise.resolve();
            var built = buildHistoryPayload();
            if (built.error) {
                hist.error = built.error;
                hist.loading = false;
                drawHistory();
                return Promise.resolve();
            }
            hist.error = '';
            hist.loading = true;
            var seq = ++hist.seq;
            drawHistory();
            return req('POST', 'history', built.payload).then(function (r) {
                if (seq !== hist.seq) return;
                hist.loading = false;
                if (refused(r)) return;
                if (r.status === 200 && r.json && r.json.ok) {
                    hist.data = r.json;
                    if (r.json.page) hist.page = r.json.page;
                } else {
                    hist.error = 'Could not load AI Agent History (' + (r.json && r.json.error || r.status) + ').';
                }
                drawHistory();
            }, function () {
                if (seq !== hist.seq) return;
                hist.loading = false;
                hist.error = 'Could not reach the hub.';
                drawHistory();
            });
        }

        function drawHistory() {
            if (!histHost) return;
            histHost.textContent = '';

            var data = hist.data;
            var total = data && typeof data.total === 'number' ? data.total : (currentState && typeof currentState.log_total === 'number' ? currentState.log_total : 0);
            var totalPages = data && typeof data.total_pages === 'number' ? data.total_pages : 1;
            var entries = data && Array.isArray(data.entries) ? data.entries : [];
            var guildId = (data && data.guild_id) || (currentState && currentState.guild_id) || '';

            var hPanel = panel('AI Agent History (' + total + (total === 1 ? ' action' : ' actions') + ')');
            hPanel.className += ' dc-hpanel';

            var lead = el('p', 'small dc-hlead', 'Chronological audit trail of every Discord bridge tool call (reads, searches, posts, thread updates, and refused attempts). Secrets and bearer tokens are never stored.');
            add(hPanel, lead);

            // Filter controls
            var filters = el('div', 'dc-hfilters');

            // Action / Tool select
            var toolWrap = el('div', 'dc-hf');
            var toolLab = el('label', null, 'Action');
            var toolSel = el('select');
            toolSel.setAttribute('aria-label', 'Filter by action');
            var allToolOpt = el('option', null, 'All actions');
            allToolOpt.value = '';
            add(toolSel, allToolOpt);
            var toolList = (data && Array.isArray(data.tools) && data.tools.length)
                ? data.tools
                : ((currentState && Array.isArray(currentState.tools) && currentState.tools.length)
                    ? currentState.tools
                    : ['list_channels', 'list_threads', 'post_message', 'read_messages', 'search_messages']);
            toolList.forEach(function (t) {
                var o = el('option', null, t);
                o.value = t;
                if (hist.tool === t) o.selected = true;
                add(toolSel, o);
            });
            toolSel.value = hist.tool;
            add(toolWrap, toolLab, toolSel);

            // Status select
            var stWrap = el('div', 'dc-hf');
            var stLab = el('label', null, 'Status');
            var stSel = el('select');
            stSel.setAttribute('aria-label', 'Filter by status');
            [['', 'All statuses'], ['ok', 'OK only'], ['error', 'Errors only']].forEach(function (pair) {
                var o = el('option', null, pair[1]);
                o.value = pair[0];
                if (hist.status === pair[0]) o.selected = true;
                add(stSel, o);
            });
            stSel.value = hist.status;
            add(stWrap, stLab, stSel);

            // Agent / Key select
            var keyWrap = el('div', 'dc-hf');
            var keyLab = el('label', null, 'Agent / Key');
            var keySel = el('select');
            keySel.setAttribute('aria-label', 'Filter by agent key');
            var allKeyOpt = el('option', null, 'All agents');
            allKeyOpt.value = '';
            add(keySel, allKeyOpt);
            var knownKeys = (currentState && Array.isArray(currentState.keys)) ? currentState.keys : [];
            var seenKeyIds = {};
            knownKeys.forEach(function (k) {
                seenKeyIds[k.id] = true;
                var o = el('option', null, (k.name || k.id) + ' (' + k.id + ')');
                o.value = k.id;
                if (hist.keyId === k.id) o.selected = true;
                add(keySel, o);
            });
            if (hist.keyId && !seenKeyIds[hist.keyId]) {
                var curKeyOpt = el('option', null, hist.keyId);
                curKeyOpt.value = hist.keyId;
                curKeyOpt.selected = true;
                add(keySel, curKeyOpt);
            }
            keySel.value = hist.keyId;
            add(keyWrap, keyLab, keySel);

            // Channel / Thread filter
            var chWrap = el('div', 'dc-hf');
            var chLab = el('label', null, 'Channel / Thread');
            var chIn = el('input');
            chIn.type = 'text';
            chIn.placeholder = 'Name or ID (e.g. whats-new)';
            chIn.value = hist.channel;
            chIn.setAttribute('aria-label', 'Filter by channel or thread');
            add(chWrap, chLab, chIn);

            // From date
            var fromWrap = el('div', 'dc-hf');
            var fromLab = el('label', null, 'From date');
            var fromIn = el('input');
            fromIn.type = 'date';
            fromIn.value = hist.fromDate;
            fromIn.setAttribute('aria-label', 'Filter from date');
            add(fromWrap, fromLab, fromIn);

            // To date
            var toWrap = el('div', 'dc-hf');
            var toLab = el('label', null, 'To date');
            var toIn = el('input');
            toIn.type = 'date';
            toIn.value = hist.toDate;
            toIn.setAttribute('aria-label', 'Filter to date');
            add(toWrap, toLab, toIn);

            // Search
            var qWrap = el('div', 'dc-hf dc-hf-wide');
            var qLab = el('label', null, 'Search');
            var qIn = el('input');
            qIn.type = 'search';
            qIn.placeholder = 'Search summary, query, message ID, agent, or error…';
            qIn.value = hist.search;
            qIn.setAttribute('aria-label', 'Search audit history');
            add(qWrap, qLab, qIn);

            add(filters, toolWrap, stWrap, keyWrap, chWrap, fromWrap, toWrap, qWrap);

            function applyFilters() {
                hist.tool = toolSel.value;
                hist.status = stSel.value;
                hist.keyId = keySel.value;
                hist.channel = chIn.value.replace(/^\s+|\s+$/g, '');
                hist.fromDate = fromIn.value;
                hist.toDate = toIn.value;
                hist.search = qIn.value.replace(/^\s+|\s+$/g, '');
                hist.page = 1;
                loadHistory();
            }

            function onEnter(e) {
                if (e.key === 'Enter') {
                    e.preventDefault();
                    applyFilters();
                }
            }
            chIn.addEventListener('keydown', onEnter);
            qIn.addEventListener('keydown', onEnter);

            var filterBtns = el('div', 'btnrow dc-hbtns');
            var applyBtn = button('Apply filters', 'ok', applyFilters);
            var clearBtn = button('Clear', 'ghost', function () {
                hist.tool = '';
                hist.status = '';
                hist.keyId = '';
                hist.channel = '';
                hist.fromDate = '';
                hist.toDate = '';
                hist.search = '';
                hist.page = 1;
                loadHistory();
            });
            var refreshBtn = button('Refresh', 'ghost', function () { loadHistory(); });
            if (hist.loading) {
                applyBtn.disabled = true;
                refreshBtn.disabled = true;
            }
            add(filterBtns, applyBtn, clearBtn, refreshBtn);

            add(hPanel, filters, filterBtns);

            if (hist.error) {
                add(hPanel, message(hist.error));
            }

            if (hist.loading && !data) {
                add(hPanel, el('p', 'small', 'Loading AI Agent History…'));
            } else if (!entries.length) {
                add(hPanel, el('p', 'none', hasActiveFilters()
                    ? 'No AI agent actions match the current filters.'
                    : 'No AI agent actions have been recorded yet.'));
            } else {
                var list = el('div', 'dc-hlist');
                var now = nowMs();
                entries.forEach(function (e) {
                    var row = el('div', 'dc-hrow' + (e.ok ? '' : ' dc-herr'));

                    // Header line: time, agent, tool, status, latency
                    var topLine = el('div', 'dc-htop');
                    var tm = el('span', 'dc-htm', formatStamp(e.at, now));
                    var tip = isoTooltip(e.at);
                    if (tip) tm.setAttribute('title', tip);

                    var agentWrap = el('span', 'dc-hwho');
                    add(agentWrap, typed('b', 'dc-hagent', e.key_name || 'Unknown agent'), doc.createTextNode(' '), el('code', 'refn', e.key_id || ''));

                    var toolCls = WRITE_TOOLS[e.tool] ? 'dc-tool write' : 'dc-tool read';
                    var toolBadge = el('span', toolCls, e.tool || '');
                    var stBadge = el('span', 'tg ' + (e.ok ? 'active' : 'bad'), e.status || (e.ok ? 'ok' : 'error'));
                    var msEl = el('span', 'dc-hms', String(typeof e.ms === 'number' ? e.ms : 0) + ' ms');

                    add(topLine, tm, agentWrap, toolBadge, stBadge, msEl);
                    add(row, topLine);

                    // Target channel / thread line
                    if (e.channel_id || e.channel_name || e.thread_id || e.thread_name) {
                        var tgt = el('div', 'dc-htgt');
                        if (e.channel_name || e.channel_id) {
                            add(tgt, el('span', 'dc-hlbl', 'Channel: '));
                            if (e.channel_name) {
                                add(tgt, doc.createTextNode('#'), typed('span', 'dc-hch', e.channel_name), doc.createTextNode(' '));
                            }
                            if (e.channel_id) {
                                add(tgt, el('code', 'refn', e.channel_id));
                            }
                        }
                        if (e.thread_name || e.thread_id) {
                            add(tgt, el('span', 'dc-hlbl', ' ↳ Thread: '));
                            if (e.thread_name) {
                                add(tgt, typed('span', 'dc-hth', e.thread_name), doc.createTextNode(' '));
                            }
                            if (e.thread_id) {
                                add(tgt, el('code', 'refn', e.thread_id));
                            }
                        }
                        add(row, tgt);
                    }

                    // Summary / payload & message link line
                    var bodyLine = el('div', 'dc-hbody');
                    add(bodyLine, typed('span', 'dc-hsumm', e.summary || '(no summary)'));
                    if (e.message_id) {
                        var mWrap = el('span', 'dc-hmsg');
                        add(mWrap, doc.createTextNode(' · msg '), el('code', 'refn', e.message_id));
                        var url = discordMessageUrl(guildId, e.channel_id, e.thread_id, e.message_id);
                        if (url) {
                            var a = el('a', 'dc-mlink', 'Open in Discord');
                            a.setAttribute('href', url);
                            a.setAttribute('target', '_blank');
                            a.setAttribute('rel', 'noopener noreferrer');
                            add(mWrap, doc.createTextNode(' '), a);
                        }
                        add(bodyLine, mWrap);
                    }
                    add(row, bodyLine);

                    add(list, row);
                });
                add(hPanel, list);
            }

            // Pagination footer
            var pager = el('div', 'dc-hpager');
            var startIdx = total === 0 ? 0 : ((hist.page - 1) * hist.pageSize + 1);
            var endIdx = Math.min(total, (hist.page - 1) * hist.pageSize + entries.length);
            var info = el('span', 'small dc-hpinfo', total === 0
                ? 'Page 1 of 1 (0 actions)'
                : ('Showing ' + startIdx + '–' + endIdx + ' of ' + total + ' · Page ' + hist.page + ' of ' + totalPages));

            var sizeWrap = el('span', 'dc-hpsize');
            var sizeLab = el('label', 'small', 'Per page ');
            var sizeSel = el('select');
            sizeSel.setAttribute('aria-label', 'Rows per page');
            PAGE_SIZES.forEach(function (n) {
                var o = el('option', null, String(n));
                o.value = String(n);
                if (hist.pageSize === n) o.selected = true;
                add(sizeSel, o);
            });
            sizeSel.value = String(hist.pageSize);
            sizeSel.addEventListener('change', function () {
                var nextSize = parseInt(sizeSel.value, 10);
                if (nextSize > 0) {
                    hist.pageSize = nextSize;
                    hist.page = 1;
                    loadHistory();
                }
            });
            add(sizeWrap, sizeLab, sizeSel);

            var navBtns = el('div', 'dc-hpnav');
            var prevBtn = button('Previous', 'ghost', function () {
                if (hist.page > 1) {
                    hist.page -= 1;
                    loadHistory();
                }
            });
            var nextBtn = button('Next', 'ghost', function () {
                if (hist.page < totalPages) {
                    hist.page += 1;
                    loadHistory();
                }
            });
            prevBtn.disabled = hist.loading || hist.page <= 1;
            nextBtn.disabled = hist.loading || hist.page >= totalPages;
            add(navBtns, prevBtn, nextBtn);

            add(pager, info, sizeWrap, navBtns);
            add(hPanel, pager);
            add(histHost, hPanel);
        }

        function draw(state) {
            currentState = state;
            host.textContent = '';
            var top = panel('Discord MCP + REST Bridge (Owner only)');
            var badge = el('p', 'small', state.configured
                ? (state.active ? 'Status: Active (DISCORD_BOT_TOKEN configured, runtime switch ON).' : 'Status: Paused (DISCORD_BOT_TOKEN configured, runtime switch OFF).')
                : 'Status: Disabled on server (DISCORD_BOT_TOKEN is not set in the hub environment).');
            add(top, badge);
            add(top, state.guild_configured
                ? el('p', 'small', 'Channel policy: All visible channels in the configured Discord guild are allowed by default unless restricted in the Disallow List below.')
                : message('Warning: No Discord guild ID is configured (ANTS_DISCORD_BRIDGE_GUILD / ANTS_HUB_DISCORD_GUILD). Channel access is blocked until configured.'));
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

            // AI Agent History container (rendered & updated independently)
            histHost = el('div', 'dc-hhost');
            add(host, histHost);
            drawHistory();

            // Disallowed channels (blocklist) panel
            var chPanel = panel('Disallowed Channels (Blocklist: ' + state.channels.length + ' / ' + state.max_channels + ')');
            add(chPanel, el('p', 'small', 'All channels in the configured guild that the bot can see are allowed by default (read + write for write-scoped keys). Add sensitive or private channel IDs below to block AI access completely, or restrict them to read-only.'));
            var chIdIn = el('input');
            chIdIn.type = 'text';
            chIdIn.placeholder = 'Channel ID to block (17-20 digits)';
            var chLabelIn = el('input');
            chLabelIn.type = 'text';
            chLabelIn.placeholder = 'Label / reason (e.g. #staff-only)';
            var chModeSel = el('select');
            [
                ['block_all', 'Block read + write (hide completely)'],
                ['block_write', 'Block writes only (read-only)']
            ].forEach(function (pair) {
                var o = el('option', null, pair[1]);
                o.value = pair[0];
                add(chModeSel, o);
            });
            var chMsg = el('div');
            var chAddBtn = button('Add to blocklist', 'ok', function () {
                chMsg.textContent = '';
                req('POST', 'channels', { channel_id: chIdIn.value.trim(), label: chLabelIn.value.trim(), mode: chModeSel.value }).then(function (r) {
                    if (refused(r)) return;
                    if (r.status === 200) { chIdIn.value = ''; chLabelIn.value = ''; chModeSel.value = 'block_all'; toast('Channel disallow list updated.'); load(); }
                    else add(chMsg, message('Could not save channel rule (' + (r.json && r.json.error || r.status) + ').'));
                });
            });
            add(chPanel, add(el('div', 'inw'), chIdIn, chLabelIn, chModeSel), add(el('div', 'btnrow'), chAddBtn), chMsg);
            if (!state.channels.length) {
                add(chPanel, el('p', 'small', 'No channels are blocked. All visible channels in the configured guild are currently allowed by default.'));
            } else {
                state.channels.forEach(function (c) {
                    var isWriteOnly = c.mode === 'block_write';
                    var nextMode = isWriteOnly ? 'block_all' : 'block_write';
                    var row = el('div', 'row');
                    add(row, el('code', 'refn', c.channel_id), doc.createTextNode(' '), typed('span', null, c.label || '(no label)'),
                        el('span', 'small', isWriteOnly ? ' [read-only: writes blocked]' : ' [blocked: no read or write]'),
                        button(isWriteOnly ? 'Block all' : 'Read only', 'ghost', function () {
                            req('POST', 'channels', { channel_id: c.channel_id, label: c.label || '', mode: nextMode }).then(function (r) {
                                if (refused(r)) return;
                                if (r.status === 200) { toast('Channel restriction updated.'); load(); }
                                else toast('Could not update channel rule.');
                            });
                        }),
                        button('Unblock', 'bad ghost', function () {
                            req('POST', 'channels/remove', { channel_id: c.channel_id }).then(function (r) {
                                if (refused(r)) return;
                                if (r.status === 200) { toast('Channel unblocked.'); load(); }
                                else toast('Could not unblock channel.');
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
            [['read', 'Read only (list/read/search)'], ['write', 'Read + Write (post to non-blocked guild channels)']].forEach(function (pair) {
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
            return req('GET', 'status').then(function (r) {
                if (refused(r)) return;
                if (r.status === 200 && r.json && r.json.ok) {
                    csrf = r.json.csrf || '';
                    draw(r.json);
                    loadHistory();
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

    return { statusPath: BASE + 'status', render: render, parseDateEpoch: parseDateEpoch, discordMessageUrl: discordMessageUrl };
});
