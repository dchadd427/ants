// Runs the game page's OWN code that keeps Web Audio running (the block of web/player_boot.js between ANTS_UNLOCK_BEGIN and ANTS_UNLOCK_END) on a page of fakes, and checks:
//   * a context that was stopped while the page was away is resumed when the page is shown again (visibilitychange, pageshow), without a press;
//   * a hidden page, a running context and a closed one are left alone (nothing is suspended, nothing restarted), and no context at all raises nothing;
//   * a browser that refuses the resume keeps the press listeners, and the next press resumes it.
// tests/scripts/test_web_audio_unlock.py runs this with node. usage: node web_audio_unlock_check.js web/player_boot.js
'use strict';

const fs = require('fs');
const vm = require('vm');

let failed = 0;
let checks = 0;
function expect(label, got, want) {
    checks++;
    if (JSON.stringify(got) !== JSON.stringify(want)) {
        console.log('FAIL ' + label + ': ' + JSON.stringify(got) + ', wanted ' + JSON.stringify(want));
        failed++;
    }
}

const file = process.argv[2];
if (!file) { console.log('usage: web_audio_unlock_check.js player_boot.js'); process.exit(2); }
const text = fs.readFileSync(file, 'utf8');
const begin = text.indexOf('// ANTS_UNLOCK_BEGIN');
const end = text.indexOf('// ANTS_UNLOCK_END');
if (begin < 0 || end < begin) { console.log('FAIL the ANTS_UNLOCK block is not in ' + file); process.exit(1); }
const block = text.slice(begin, end);

function target() {
    const listeners = {};
    return {
        addEventListener(name, fn) { (listeners[name] = listeners[name] || []).indexOf(fn) < 0 && listeners[name].push(fn); },
        removeEventListener(name, fn) { listeners[name] = (listeners[name] || []).filter((f) => f !== fn); },
        fire(name) { (listeners[name] || []).slice().forEach((f) => f({})); },
        count(name) { return (listeners[name] || []).length; },
    };
}

// resume() answers synchronously so that the checks need no promises
function context(state, refuses) {
    const c = target();
    c.state = state;
    c.refuses = !!refuses;
    c.resumes = 0;
    c.resume = () => {
        c.resumes++;
        if (!c.refuses) c.state = 'running';
        return { then(ok) { ok(); } };
    };
    return c;
}

function page(ctx) {
    const window = target();
    const document = target();
    document.hidden = false;
    vm.runInNewContext(block, { window, document, Module: ctx ? { SDL2: { audioContext: ctx } } : {} });
    return { window, document };
}

['visibilitychange', 'pageshow'].forEach((name) => {
    ['suspended', 'interrupted'].forEach((state) => {
        const ctx = context('running');
        const p = page(ctx);
        const on = name === 'pageshow' ? p.window : p.document;
        ctx.state = state;
        p.document.hidden = true;
        on.fire(name);
        expect(name + ' ' + state + ' while hidden: no resume', ctx.resumes, 0);
        p.document.hidden = false;
        on.fire(name);
        expect(name + ' ' + state + ' shown: resumed', [ctx.resumes, ctx.state], [1, 'running']);
    });
});

['running', 'closed'].forEach((state) => {
    const ctx = context(state);
    const p = page(ctx);
    p.document.fire('visibilitychange');
    p.window.fire('pageshow');
    expect(state + ' context is left alone', ctx.resumes, 0);
});

{
    const p = page(null);
    p.document.fire('visibilitychange');
    p.window.fire('pageshow');
    expect('no context: the press listeners stay', p.window.count('click'), 1);
}

{
    const ctx = context('suspended', true);
    const p = page(ctx);
    p.document.fire('visibilitychange');
    expect('refused: still suspended, the press listeners stay', [ctx.state, p.window.count('click')], ['suspended', 1]);
    ctx.refuses = false;
    p.window.fire('click');
    expect('the next press resumes it', ctx.state, 'running');
    expect('and takes the listeners off', p.window.count('click'), 0);
}

console.log('audio_unlock: ' + checks + ' checks, ' + failed + ' failed');
process.exit(failed ? 1 : 0);
