// Node test harness for web/admin_discord.js (Owner-only Discord Bridge + AI Agent History audit log viewer).
// Usage: node tests/scripts/web_admin_discord_check.js web/admin_discord.js
'use strict';

const fs = require('fs');
const path = require('path');

const scriptPath = process.argv[2] || path.join(__dirname, '..', '..', 'web', 'admin_discord.js');
const DiscordAdmin = require(path.resolve(scriptPath));

let failures = 0;
function check(label, cond) {
    if (!cond) {
        console.error('FAIL:', label);
        failures++;
    }
}
function same(label, actual, expected) {
    const a = JSON.stringify(actual), b = JSON.stringify(expected);
    if (a !== b) {
        console.error('FAIL:', label, '\n  actual:  ', a, '\n  expected:', b);
        failures++;
    }
}

// Minimal fake DOM matching web_admin_check.js conventions
class FakeNode {
    constructor(tag) {
        this.tagName = tag;
        this.className = '';
        this.attrs = {};
        this.children = [];
        this.parentNode = null;
        this.listeners = {};
        this.disabled = false;
        this.value = '';
        this.type = '';
        this.placeholder = '';
        this.selected = false;
        this._text = '';
    }
    get textContent() {
        if (this.children.length === 0) return this._text;
        return this.children.map((c) => c.textContent).join('');
    }
    set textContent(v) {
        this._text = String(v == null ? '' : v);
        this.children = [];
    }
    appendChild(child) {
        child.parentNode = this;
        this.children.push(child);
        if (this.tagName === 'select' && child.tagName === 'option' && (child.selected || this.children.length === 1)) {
            this.value = child.value;
        }
        return child;
    }
    setAttribute(k, v) { this.attrs[k] = String(v); }
    getAttribute(k) { return Object.prototype.hasOwnProperty.call(this.attrs, k) ? this.attrs[k] : null; }
    addEventListener(ev, fn) { (this.listeners[ev] = this.listeners[ev] || []).push(fn); }
    dispatch(ev, evtObj) {
        const list = this.listeners[ev] || [];
        list.forEach((fn) => fn(evtObj || { type: ev, target: this, preventDefault: () => {} }));
    }
}

function makeDoc() {
    return {
        createElement: (tag) => new FakeNode(tag.toLowerCase()),
        createTextNode: (text) => { const n = new FakeNode('#text'); n._text = String(text); return n; },
    };
}

function walk(node, pred, out = []) {
    if (pred(node)) out.push(node);
    for (const c of node.children) walk(c, pred, out);
    return out;
}
function byClass(root, cls) {
    return walk(root, (n) => (' ' + n.className + ' ').indexOf(' ' + cls + ' ') >= 0);
}
function byTag(root, tag) {
    return walk(root, (n) => n.tagName === tag);
}
function byAria(root, label) {
    return walk(root, (n) => n.getAttribute('aria-label') === label)[0] || null;
}
function buttonNamed(root, text) {
    return byTag(root, 'button').find((b) => b.textContent === text) || null;
}

function makeHelpers(doc, env, toasts, refusals) {
    function el(tag, cls, text) {
        const n = doc.createElement(tag);
        if (cls) n.className = cls;
        if (text !== undefined && text !== null) n.textContent = text;
        return n;
    }
    function typed(tag, cls, text) {
        const n = el(tag, cls, text);
        n.setAttribute('data-untrusted', 'typed-text');
        return n;
    }
    function add(parent) {
        for (let i = 1; i < arguments.length; i++) if (arguments[i]) parent.appendChild(arguments[i]);
        return parent;
    }
    function button(label, cls, onclick) {
        const b = el('button', 'btn ' + cls, label);
        b.type = 'button';
        if (onclick) b.addEventListener('click', onclick);
        return b;
    }
    function panel(title) {
        const p = el('div', 'panel');
        add(p, el('h2', null, title));
        return p;
    }
    function message(text, cls) {
        return el('div', 'msg ' + (cls || 'bad'), text);
    }
    return {
        doc, env, el, add, button, panel, message, typed,
        toast: (t) => toasts.push(t),
        refused: (r) => {
            if (r.status === 401 || (r.status === 403 && r.json && r.json.error === 'owner_only')) {
                refusals.push(r);
                return true;
            }
            return false;
        },
    };
}

function flush() {
    return new Promise((resolve) => setImmediate(() => setImmediate(resolve)));
}

async function run() {
    // 1. Static safety audit on web/admin_discord.js
    const src = fs.readFileSync(path.resolve(scriptPath), 'utf8');
    for (const bad of ['innerHTML', 'outerHTML', 'insertAdjacentHTML', 'document.write', 'eval(', 'new Function', 'localStorage', 'sessionStorage', 'document.cookie']) {
        check('static: no ' + bad, src.indexOf(bad) < 0);
    }

    // 2. Helper unit checks
    check('parseDateEpoch empty -> 0', DiscordAdmin.parseDateEpoch('', false) === 0);
    check('parseDateEpoch invalid -> NaN', Number.isNaN(DiscordAdmin.parseDateEpoch('2026-02-30', false)));
    check('parseDateEpoch start < end', DiscordAdmin.parseDateEpoch('2026-12-15', false) < DiscordAdmin.parseDateEpoch('2026-12-15', true));
    same(
        'discordMessageUrl builds safe thread link',
        DiscordAdmin.discordMessageUrl('111222333444555666', '222333444555666777', '555666777888999001', '810000000000000001'),
        'https://discord.com/channels/111222333444555666/555666777888999001/810000000000000001'
    );
    same(
        'discordMessageUrl rejects non-snowflakes',
        DiscordAdmin.discordMessageUrl('111222333444555666', '222333444555666777', '', 'javascript:alert(1)'),
        null
    );

    // 3. Full render, untrusted text handling, filtering, date validation, and pagination
    const calls = [];
    const statusPayload = {
        ok: true,
        configured: true,
        enabled: true,
        active: true,
        guild_configured: true,
        guild_id: '111222333444555666',
        channel_policy: 'denylist',
        keys: [
            { id: 'a1b2c3d4', name: 'Antigravity', scope: 'write', made: 1700000000, ends: 1702592000, used: 1700000500, calls: 7 },
            { id: 'deadbeef', name: 'Claude', scope: 'read', made: 1700000000, ends: 1702592000, used: 1700000400, calls: 3 },
        ],
        channels: [],
        recent_log: [],
        log_total: 2,
        tools: ['list_channels', 'list_threads', 'post_message', 'read_messages', 'search_messages', 'update_thread'],
        max_keys: 10,
        max_channels: 50,
        days: [7, 30, 90],
        csrf: 'csrf-token-hex-1234',
    };
    const historyPages = {
        1: {
            ok: true,
            page: 1,
            page_size: 25,
            total: 28,
            total_pages: 2,
            tools: statusPayload.tools,
            guild_id: '111222333444555666',
            entries: [
                {
                    id: 28,
                    at: 1700000500,
                    key_id: 'a1b2c3d4',
                    key_name: 'Antigravity <img src=x onerror=alert(1)>',
                    tool: 'post_message',
                    channel_id: '333444555666777888',
                    channel_name: 'whats-new',
                    thread_id: '',
                    thread_name: '',
                    message_id: '810000000000000001',
                    ok: true,
                    status: 'ok',
                    summary: 'Posted "<script>alert(1)</script>" · msg 810000000000000001',
                    ms: 142,
                },
                {
                    id: 27,
                    at: 1700000400,
                    key_id: 'deadbeef',
                    key_name: 'Claude',
                    tool: 'read_messages',
                    channel_id: '222333444555666777',
                    channel_name: 'bug-reports',
                    thread_id: '555666777888999001',
                    thread_name: 'Hill pathing bug',
                    message_id: '',
                    ok: false,
                    status: 'channel_not_allowed',
                    summary: 'channel_not_allowed: Blocked by disallow list',
                    ms: 4,
                },
            ],
        },
        2: {
            ok: true,
            page: 2,
            page_size: 25,
            total: 28,
            total_pages: 2,
            tools: statusPayload.tools,
            guild_id: '111222333444555666',
            entries: [
                {
                    id: 3,
                    at: 1700000100,
                    key_id: 'a1b2c3d4',
                    key_name: 'Antigravity',
                    tool: 'list_channels',
                    channel_id: '',
                    channel_name: '',
                    thread_id: '',
                    thread_name: '',
                    message_id: '',
                    ok: true,
                    status: 'ok',
                    summary: 'Listed 3 channels',
                    ms: 19,
                },
            ],
        },
    };

    const doc = makeDoc();
    const host = doc.createElement('div');
    const toasts = [];
    const refusals = [];
    const env = {
        now: () => 1700000600000,
        fetch: (url, init) => {
            const body = init && init.body ? JSON.parse(init.body) : null;
            calls.push({ url, method: init.method, headers: init.headers || {}, body });
            if (url === '/hub/discord/manage/status') {
                return Promise.resolve({ status: 200, json: () => Promise.resolve(statusPayload) });
            }
            if (url === '/hub/discord/manage/history') {
                const pg = (body && body.page) || 1;
                const resp = historyPages[pg] || historyPages[1];
                return Promise.resolve({ status: 200, json: () => Promise.resolve(resp) });
            }
            return Promise.resolve({ status: 404, json: () => Promise.resolve({ error: 'not_found' }) });
        },
    };

    DiscordAdmin.render(host, makeHelpers(doc, env, toasts, refusals));
    await flush();

    same('initial calls: status then history', calls.map((c) => [c.method, c.url]), [
        ['GET', '/hub/discord/manage/status'],
        ['POST', '/hub/discord/manage/history'],
    ]);
    same('history call sends CSRF header and default paging', [calls[1].headers['X-Ants-Csrf'], calls[1].body], [
        'csrf-token-hex-1234',
        { page: 1, page_size: 25 },
    ]);

    const rows = byClass(host, 'dc-hrow');
    same('renders 2 history rows', rows.length, 2);
    check('error row has dc-herr class', rows[1].className.indexOf('dc-herr') >= 0);
    check('untrusted XSS text stays textContent with data-untrusted', byClass(rows[0], 'dc-hagent')[0].getAttribute('data-untrusted') === 'typed-text');
    check('summary stays textContent with data-untrusted', byClass(rows[0], 'dc-hsumm')[0].getAttribute('data-untrusted') === 'typed-text');
    check('no img or script element created from untrusted payloads', byTag(host, 'img').length === 0 && byTag(host, 'script').length === 0);

    const links = byClass(rows[0], 'dc-mlink');
    same('message link rendered safely', [links.length, links[0].getAttribute('href'), links[0].getAttribute('rel'), links[0].getAttribute('target')], [
        1,
        'https://discord.com/channels/111222333444555666/333444555666777888/810000000000000001',
        'noopener noreferrer',
        '_blank',
    ]);
    check('thread target shown on row 2', rows[1].textContent.indexOf('Hill pathing bug') >= 0 && rows[1].textContent.indexOf('555666777888999001') >= 0);

    // Pagination: Previous disabled on page 1, Next enabled -> click Next loads page 2
    const prevBtn = buttonNamed(host, 'Previous');
    const nextBtn = buttonNamed(host, 'Next');
    check('Previous disabled on page 1', prevBtn && prevBtn.disabled === true);
    check('Next enabled on page 1 of 2', nextBtn && nextBtn.disabled === false);
    nextBtn.dispatch('click');
    await flush();
    same('Next fetches page 2', calls[2].body, { page: 2, page_size: 25 });
    same('page 2 renders 1 entry', byClass(host, 'dc-hrow').length, 1);

    // Apply combined filters
    byAria(host, 'Filter by action').value = 'post_message';
    byAria(host, 'Filter by status').value = 'ok';
    byAria(host, 'Filter by agent key').value = 'a1b2c3d4';
    byAria(host, 'Filter by channel or thread').value = 'whats-new';
    byAria(host, 'Filter from date').value = '2026-12-01';
    byAria(host, 'Filter to date').value = '2026-12-15';
    byAria(host, 'Search audit history').value = 'release';
    buttonNamed(host, 'Apply filters').dispatch('click');
    await flush();
    same('Apply filters resets page to 1 and sends all filters', {
        page: calls[3].body.page,
        page_size: calls[3].body.page_size,
        tool: calls[3].body.tool,
        status: calls[3].body.status,
        key_id: calls[3].body.key_id,
        channel: calls[3].body.channel,
        search: calls[3].body.search,
        hasRange: calls[3].body.since > 0 && calls[3].body.until > calls[3].body.since,
    }, {
        page: 1,
        page_size: 25,
        tool: 'post_message',
        status: 'ok',
        key_id: 'a1b2c3d4',
        channel: 'whats-new',
        search: 'release',
        hasRange: true,
    });

    // Inverted date range blocked client-side with zero extra fetch
    const callsBeforeInvalid = calls.length;
    byAria(host, 'Filter from date').value = '2026-12-20';
    byAria(host, 'Filter to date').value = '2026-12-10';
    buttonNamed(host, 'Apply filters').dispatch('click');
    await flush();
    same('inverted date range does not fetch', calls.length, callsBeforeInvalid);
    check('inverted date range shows error message', host.textContent.indexOf('start date must not be after the end date') >= 0);

    // Clear resets all filters
    buttonNamed(host, 'Clear').dispatch('click');
    await flush();
    same('Clear fetches default unfiltered page 1', calls[calls.length - 1].body, { page: 1, page_size: 25 });

    // 403 owner_only triggers refused handler
    const host2 = doc.createElement('div');
    const refusals2 = [];
    const env403 = {
        now: () => 1700000600000,
        fetch: () => Promise.resolve({ status: 403, json: () => Promise.resolve({ error: 'owner_only' }) }),
    };
    DiscordAdmin.render(host2, makeHelpers(doc, env403, [], refusals2));
    await flush();
    same('403 owner_only forwarded to refused()', refusals2.length, 1);

    if (failures > 0) {
        console.error(failures + ' check(s) failed.');
        process.exit(1);
    }
    console.log('web_admin_discord_check: all checks passed.');
}

run().catch((err) => {
    console.error(err);
    process.exit(1);
});
