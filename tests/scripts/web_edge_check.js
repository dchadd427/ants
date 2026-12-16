// Runs the game page's OWN code for the pointer of a FULLSCREEN page and of a WINDOWED one (web/shell.html), without a browser:
//   * ANTS_PAGE.edgePixel / clientFor: the pixel of the canvas that the game must read for a pointer over a bar (the nearest pixel of the picture), and the client position that the
//     game's window system (Emscripten's SDL) reads as exactly that pixel;
//   * ANTS_PAGE.lockStart / moveLocked: the game's cursor while the browser holds the pointer for the game (the pointer lock): it moves by the distance of the mouse's motion and is held to
//     the picture, so every edge and corner scrolls the map and a click goes where the cursor is;
//   * ANTS_PAGE.marginPixel / overControl: the pixel that the game must read for a pointer of a WINDOWED page that is just outside the game's box (within the margin: a band of 96 CSS pixels
//     around the box, corners included), and whether a pointer is over one of the page's own controls (a button, a link, a field: never at the game's edge);
//   * ANTS_PAGE.lockSetting and the block of the control "Fullscreen mouse: Locked / Free" (everything between ANTS_LOCK_BEGIN and ANTS_LOCK_END): the choice that the browser remembers
//     under `ants.pointerlock`, which only "off" turns off.
// tests/scripts/test_web_edge.py runs this with node (the quick tier); tests/scripts/web_edge_check.py is the opt-in check of the same things in a real browser.
// usage: node web_edge_check.js web/shell.html     (exit 0: every check holds; every failure is printed)
'use strict';
const fs = require('fs');
// the pages load web/shapes.js (the one table of the shapes) before their own code: it is the global AntsShapes of the code that is run here
globalThis.AntsShapes = require(require('path').resolve(__dirname, '..', '..', 'web', 'shapes.js'));
globalThis.AntsNameLetters = require(require('path').resolve(__dirname, '..', '..', 'web', 'front', 'name_letters.js'));       // (the page's name block reads the letters of a name: front/name_letters.js, a script tag of the page)

// The lines between the line of `begin` and the line of `end`
function between(text, begin, end, path) {
    const at = text.indexOf(begin);
    if (at < 0) throw new Error(path + ': the marker ' + begin + ' is missing');
    const from = text.indexOf('\n', at) + 1;
    const stop = text.indexOf(end, from);
    if (stop < 0) throw new Error(path + ': the marker ' + end + ' is missing');
    return text.slice(from, text.lastIndexOf('\n', stop - 1) + 1);
}

const THROWS = 'THROWS';
function makeStorage(initial) {
    const data = initial === THROWS ? {} : Object.assign({}, initial);
    const writes = [];
    const has = (key) => Object.prototype.hasOwnProperty.call(data, key);
    return {
        data,
        writes,
        getItem(key) { if (initial === THROWS) throw new Error('storage is blocked'); return has(key) ? data[key] : null; },
        setItem(key, value) { if (initial === THROWS) throw new Error('storage is blocked'); writes.push([key, String(value)]); data[key] = String(value); },
    };
}

function element(attributes) {
    const el = {
        attributes: Object.assign({}, attributes || {}),
        listeners: {},
        style: {},
        getAttribute(name) { return Object.prototype.hasOwnProperty.call(el.attributes, name) ? el.attributes[name] : null; },
        setAttribute(name, value) { el.attributes[name] = String(value); },
        addEventListener(type, fn) { el.listeners[type] = fn; },
        classList: { add() {}, contains() { return false; } },
    };
    return el;
}

let failed = 0;
let checks = 0;
function expect(label, got, want) {
    checks++;
    if (JSON.stringify(got) !== JSON.stringify(want)) {
        console.log('FAIL ' + label + ': ' + JSON.stringify(got) + ', wanted ' + JSON.stringify(want));
        failed++;
    }
}

const shellPath = process.argv[2];
const viewportPath = process.argv[3];
if (!shellPath) { console.log('usage: web_edge_check.js player_boot.js [player_viewport.js]'); process.exit(2); }
function readCombined(p1, p2) {
    if (p2) return fs.readFileSync(p1, 'utf8') + '\n' + fs.readFileSync(p2, 'utf8');
    const raw = fs.readFileSync(p1, 'utf8');
    if (raw.indexOf('ANTS_PAGE_BEGIN') >= 0 && raw.indexOf('ANTS_LOCK_BEGIN') >= 0) return raw;
    const dir = require('path').dirname(p1);
    return fs.readFileSync(require('path').join(dir, 'player_boot.js'), 'utf8') + '\n' + fs.readFileSync(require('path').join(dir, 'player_viewport.js'), 'utf8');
}

// ---- ANTS_PAGE: the block that the other check runs, with the same fakes (it reads the address, the storage and two elements while it runs)
function loadPage(text) {
    const page = between(text, 'ANTS_PAGE_BEGIN', 'ANTS_PAGE_END', shellPath);
    const storage = makeStorage({});
    const win = { location: { search: '', protocol: 'https:', host: 'example.test', href: 'https://example.test/', assign() {} }, localStorage: storage, confirm() { return true; } };
    const stage = element({ 'data-aspect': '16:9' });
    const doc = {
        body: Object.assign(element(), { style: { setProperty() {} } }),       // (the page sets the slot's custom properties on it)
        getElementById(id) { if (id === 'game-stage') return stage; throw new Error('the page asked for #' + id); },
        querySelectorAll(selectorText) { if (selectorText === '.pick-select' || selectorText === '.fit-note') return []; throw new Error('the page asked for ' + selectorText); },
    };
    return new Function('window', 'document', page + '\nreturn ANTS_PAGE;')(win, doc);
}

// What Emscripten's SDL reads for a pointer (library_html5.js, fillMouseEventData): HEAP32 of clientX - (rect.left | 0), i.e. the truncation of the difference to a whole number
function reading(left, client) {
    return Math.trunc(client - (left | 0));
}

try {
    const text = readCombined(shellPath, viewportPath);
    const P = loadPage(text);

    // ---- edgePixel: the pointer's own pixel on the picture, the nearest edge pixel over a bar
    const box = { left: 0, top: 45, width: 1440, height: 810 };        // a 16:10 screen of 1440 x 900: the picture 1440 x 810 with bars of 45 px above and below
    const edge = (cx, cy, b) => { b = b || box; return P.edgePixel(b.left, b.top, b.width, b.height, cx, cy); };
    expect('on the picture: the pointer\'s own pixel', edge(700, 300), { x: 700, y: 255 });
    expect('the top bar: y is the first row', edge(700, 10), { x: 700, y: 0 });
    expect('the top bar, its last row', edge(700, 44), { x: 700, y: 0 });
    expect('the first row of the picture is itself', edge(700, 45), { x: 700, y: 0 });
    expect('the bottom bar: y is the last row', edge(700, 880), { x: 700, y: 809 });
    expect('the last row of the picture is itself', edge(700, 854), { x: 700, y: 809 });
    expect('the first row of the bottom bar', edge(700, 855), { x: 700, y: 809 });
    expect('the bottom left corner of the bars', edge(0, 899), { x: 0, y: 809 });
    expect('the top right corner of the bars', edge(1439, 0), { x: 1439, y: 0 });
    expect('beyond the screen (a position that is not on it at all)', edge(-50, 5000), { x: 0, y: 809 });
    expect('beyond the screen, the other corner', edge(99999, -99999), { x: 1439, y: 0 });
    const pillar = { left: 160, top: 0, width: 1200, height: 900 };     // a 4:3 picture on a 1520 x 900 screen: bars of 160 px at the sides
    expect('the left bar of a pillarbox', edge(20, 450, pillar), { x: 0, y: 450 });
    expect('the right bar of a pillarbox', edge(1500, 450, pillar), { x: 1199, y: 450 });
    expect('the corner of a pillarbox', edge(3, 2, pillar), { x: 0, y: 2 });
    expect('a fractional position over the picture is cut like the game cuts it', edge(700.9, 300.9), { x: 700, y: 255 });
    expect('a box that stands 1/64 short of a whole pixel (the page puts it there: snapOffset) reads from the whole pixel', P.edgePixel(99.984375, 45.984375, 1280.1875, 720.1875, 100, 46), { x: 1, y: 1 });
    expect('a box of a size that is not whole: the last pixel is floor(size) - 1', P.edgePixel(0, 0, 1280.1875, 720.1875, 5000, 5000), { x: 1279, y: 719 });
    expect('a box that has no size is one pixel', P.edgePixel(0, 0, 0, 0, 30, 30), { x: 0, y: 0 });
    expect('a position that is not a number is the corner', P.edgePixel(0, 0, 100, 100, NaN, NaN), { x: 0, y: 0 });
    expect('a box left of the window (negative left, cut toward zero like Emscripten)', P.edgePixel(-3.5, 0, 100, 100, 10, 10), { x: 13, y: 10 });

    // clientFor: the position that the game reads as exactly that pixel, for every pixel of boxes at fractional places and sizes
    {
        let wrong = 0;
        let sample = '';
        const lefts = [0, 1, 68.984375, 99.984375, 127.90625, 0.015625, -3.5, 1520.5];
        const widths = [1, 2, 960, 1280, 1280.1875, 1440];
        for (const left of lefts) {
            for (const width of widths) {
                for (let x = 0; x < Math.floor(width); x += Math.max(1, Math.floor(width / 97))) {
                    const at = P.clientFor(left, left + 7, { x, y: x });
                    if (reading(left, at.clientX) !== x || reading(left + 7, at.clientY) !== x) { wrong++; if (!sample) sample = left + ' / ' + width + ' / ' + x; }
                }
                const last = Math.floor(width) - 1;
                const at = P.clientFor(left, left, { x: last, y: last });
                if (reading(left, at.clientX) !== last) { wrong++; if (!sample) sample = 'last ' + left + ' / ' + width; }
            }
        }
        expect('clientFor: the game reads exactly the pixel that was asked for (' + sample + ')', wrong, 0);
    }
    // ... and the two together: whatever the pointer's position, the game reads a pixel of the picture, and the pointer's own where it is on it
    {
        let wrong = 0;
        let sample = '';
        for (const left of [0, 68.984375, 99.984375, 400.5]) {
            for (const width of [960, 1280, 1280.1875, 1440]) {
                const height = Math.round(width * 9 / 16);
                for (let cx = left - 60; cx < left + width + 60; cx += 7) {
                    for (let cy = 10 - 60; cy < 10 + height + 60; cy += 11) {
                        const pixel = P.edgePixel(left, 10, width, height, cx, cy);
                        const inside = cx >= left && cx < left + Math.floor(width) && cy >= 10 && cy < 10 + Math.floor(height);
                        const back = P.clientFor(left, 10, pixel);
                        const ok = pixel.x >= 0 && pixel.x <= Math.floor(width) - 1 && pixel.y >= 0 && pixel.y <= Math.floor(height) - 1 &&
                            reading(left, back.clientX) === pixel.x && Math.trunc(back.clientY - 10) === pixel.y &&
                            (!inside || (pixel.x === reading(left, cx) && pixel.y === Math.trunc(cy - 10)));
                        if (!ok) { wrong++; if (!sample) sample = JSON.stringify([left, width, cx, cy, pixel]); }
                    }
                }
            }
        }
        expect('edgePixel with clientFor: always a pixel of the picture, the pointer\'s own over it (' + sample + ')', wrong, 0);
    }

    // ---- marginPixel: the pointer of a WINDOWED page just outside the box (within `margin` CSS pixels on each axis: a band around the box, its corners squares)
    const wbox = { left: 260, top: 66, width: 1280, height: 720 };      // the game's box in a window of 1800 x 1000: right edge 1540, bottom edge 786
    const MARGIN = 96;                                                  // (the page's own constant, ANTS_EDGE_MARGIN, is 96: a test of the page's text pins it)
    const marginAt = (cx, cy, b, m) => { b = b || wbox; return P.marginPixel(b.left, b.top, b.width, b.height, cx, cy, m === undefined ? MARGIN : m); };
    expect('margin: a pointer on the box is the browser\'s own (nothing is handed over)', [marginAt(700, 400), marginAt(260, 66), marginAt(1539.9, 785.9)], [null, null, null]);
    expect('margin, left: 1 px beyond the edge is the edge pixel of its row', marginAt(259, 400), { x: 0, y: 334 });
    expect('margin, left: 40 px', marginAt(220, 400), { x: 0, y: 334 });
    expect('margin, left: 90 px', marginAt(170, 400), { x: 0, y: 334 });
    expect('margin, left: the whole band (96 px) still counts', marginAt(164, 400), { x: 0, y: 334 });
    expect('margin, left: 97 px is beyond it', marginAt(163, 400), null);
    expect('margin, left: 120 px is beyond it', marginAt(140, 400), null);
    expect('margin, right: the first pixel outside (the edge is exclusive) is the last column', marginAt(1540, 400), { x: 1279, y: 334 });
    expect('margin, right: 40 and 90 px', [marginAt(1580, 400), marginAt(1630, 400)], [{ x: 1279, y: 334 }, { x: 1279, y: 334 }]);
    expect('margin, right: 96 px counts, 97 and 120 do not', [marginAt(1636, 400), marginAt(1637, 400), marginAt(1660, 400)], [{ x: 1279, y: 334 }, null, null]);
    expect('margin, top: 1, 40 and 90 px are the first row of their column', [marginAt(900, 65), marginAt(900, 26), marginAt(900, -24)], [{ x: 640, y: 0 }, { x: 640, y: 0 }, { x: 640, y: 0 }]);
    expect('margin, top: 96 px counts, 97 and 120 do not', [marginAt(900, -30), marginAt(900, -31), marginAt(900, -54)], [{ x: 640, y: 0 }, null, null]);
    expect('margin, bottom: the first pixel outside is the last row', marginAt(900, 786), { x: 640, y: 719 });
    expect('margin, bottom: 40 and 90 px', [marginAt(900, 826), marginAt(900, 876)], [{ x: 640, y: 719 }, { x: 640, y: 719 }]);
    expect('margin, bottom: 96 px counts, 97 and 120 do not', [marginAt(900, 882), marginAt(900, 883), marginAt(900, 906)], [{ x: 640, y: 719 }, null, null]);
    expect('margin, the corners: 90 px on both axes is the corner pixel', [marginAt(170, -24), marginAt(1630, -24), marginAt(170, 876), marginAt(1630, 876)],
           [{ x: 0, y: 0 }, { x: 1279, y: 0 }, { x: 0, y: 719 }, { x: 1279, y: 719 }]);
    expect('margin, a corner is a square: 96 px on both axes counts, 97 on one axis does not', [marginAt(164, -30), marginAt(163, -30), marginAt(164, -31)], [{ x: 0, y: 0 }, null, null]);
    expect('margin, beside the box but farther than the margin on the other axis: null', [marginAt(170, -60), marginAt(1630, 900)], [null, null]);
    expect('margin: a position that is not a number is nothing', [marginAt(NaN, 400), marginAt(170, Infinity), marginAt(undefined, 400), marginAt('x', 400)], [null, null, null, null]);
    expect('margin: no margin, a negative one or one that is not a number is nothing', [marginAt(259, 400, wbox, 0), marginAt(259, 400, wbox, -5), marginAt(259, 400, wbox, NaN), marginAt(259, 400, wbox, null)], [null, null, null, null]);
    expect('margin: a box that has no size is nothing', [P.marginPixel(260, 66, 0, 720, 259, 400, MARGIN), P.marginPixel(260, 66, 1280, 0, 259, 400, MARGIN), P.marginPixel(260, 66, NaN, 720, 259, 400, MARGIN)], [null, null, null]);
    expect('margin: the pixel is the one the game reads, for a box at a fractional place (the page puts it 1/64 short of a whole pixel)', P.marginPixel(99.984375, 45.984375, 1280.1875, 720.1875, 90, 300, MARGIN), { x: 0, y: 255 });
    expect('margin: a box of a size that is not whole: the last column is floor(size) - 1', P.marginPixel(100, 45, 1280.1875, 720.1875, 1450, 300, MARGIN), { x: 1279, y: 255 });
    {
        // an independent copy of the rule against a sweep: outside the rectangle and within the band on both axes, else nothing; the pixel is always a pixel of the picture
        let wrong = 0;
        let sample = '';
        for (const b of [wbox, { left: 0, top: 0, width: 960, height: 540 }, { left: 99.984375, top: 45.984375, width: 1280.1875, height: 720.1875 }, { left: 16, top: 170, width: 358, height: 201.375 }]) {
            for (const m of [1, 20, 96, 200]) {
                for (let cx = b.left - m - 12; cx < b.left + b.width + m + 12; cx += 9.5) {
                    for (let cy = b.top - m - 12; cy < b.top + b.height + m + 12; cy += 8.25) {
                        const got = P.marginPixel(b.left, b.top, b.width, b.height, cx, cy, m);
                        const onBox = cx >= b.left && cx < b.left + b.width && cy >= b.top && cy < b.top + b.height;
                        const dx = cx < b.left ? b.left - cx : cx >= b.left + b.width ? cx - (b.left + b.width) : 0;
                        const dy = cy < b.top ? b.top - cy : cy >= b.top + b.height ? cy - (b.top + b.height) : 0;
                        const want = !onBox && dx <= m && dy <= m;
                        const fine = want ? (got !== null && got.x >= 0 && got.x <= Math.floor(b.width) - 1 && got.y >= 0 && got.y <= Math.floor(b.height) - 1 &&
                            (cx < b.left ? got.x === 0 : cx >= b.left + b.width ? got.x === Math.floor(b.width) - 1 : true) && (cy < b.top ? got.y === 0 : cy >= b.top + b.height ? got.y === Math.floor(b.height) - 1 : true)) : got === null;
                        if (!fine) { wrong++; if (!sample) sample = JSON.stringify([b, m, cx, cy, got]); }
                    }
                }
            }
        }
        expect('margin: a sweep of four boxes and four margins agrees with an independent copy of the rule (' + sample + ')', wrong, 0);
    }

    // ---- overControl: the page's own controls (a pointer over one is on the page, never at the game's edge)
    {
        const matches = (el, part) => {
            const attr = /^\[(\w+)="([^"]*)"\]$/.exec(part);
            if (part.charAt(0) === '.') return (el.attrs.class || '').split(' ').indexOf(part.slice(1)) >= 0;
            return attr ? el.attrs[attr[1]] === attr[2] : el.tag === part;
        };
        const closestOf = (el) => function (selectorText) {
            const parts = selectorText.split(',').map((x) => x.trim());
            for (let n = el; n; n = n.parent) if (parts.some((part) => matches(n, part))) return n;
            return null;
        };
        const make = (tag, attrs, parent) => { const el = { tag, attrs: attrs || {}, parent: parent || null }; el.closest = closestOf(el); return el; };
        const body = make('body');
        for (const tag of ['a', 'button', 'input', 'select', 'textarea', 'summary', 'label']) expect('control: <' + tag + '> is a control', P.overControl(make(tag, {}, body)), true);
        expect('control: a radio of the page is a control (the picture\'s and the mouse\'s selectors)', P.overControl(make('div', { role: 'radio' }, body)), true);
        expect('control: a role="button" is a control', P.overControl(make('div', { role: 'button' }, body)), true);
        // the open list of the picture's dropdown (web/shape_picker.js) lies over the page, within the margin of a windowed game: its rows and its box are the page's, not the game's edge
        const pickList = make('ul', { class: 'pick-list', role: 'listbox' }, body);
        expect('control: a row of the picture dropdown\'s open list is a control (hovering it must not scroll the map)', P.overControl(make('li', { class: 'pick-opt', role: 'option' }, pickList)), true);
        expect('control: ...so is a bare row (role option) and the list\'s box and padding (class pick-list)', [P.overControl(make('li', {}, make('div', { role: 'option' }, body))), P.overControl(pickList), P.overControl(make('span', {}, pickList))], [true, true, true]);
        expect('control: the replay bar (class rbar) is a control, and a div with another class is not', [P.overControl(make('div', {}, make('div', { class: 'rbar' }, body))), P.overControl(make('div', { class: 'pick' }, body))], [true, false]);
        expect('control: the bar at the top (class topnav) and modals/strips (leave-scrim, replay-strip) are controls: a pointer on their blank parts never scrolls the map', [P.overControl(make('div', {}, make('header', { class: 'topnav' }, body))), P.overControl(make('p', {}, make('div', { class: 'leave-scrim' }, body))), P.overControl(make('div', {}, make('div', { class: 'replay-strip' }, body)))], [true, true, true]);
        expect('control: the hotkey buttons\' rail (class tk) and the layer under their open list (class tk-shield) are controls: a mouse or a pen on the rail\'s gaps or padding never scrolls the map', [P.overControl(make('div', {}, make('div', { class: 'tk' }, body))), P.overControl(make('div', { class: 'tk-shield' }, body)), P.overControl(make('div', { class: 'tkx' }, body))], [true, true, false]);
        expect('overTouchKeys (the fullscreen rule: a pointer over them is no edge of the picture): the rail, what is in it and the layer, and nothing else', [P.overTouchKeys(make('div', { class: 'tk' }, body)), P.overTouchKeys(make('span', {}, make('div', { class: 'tk' }, body))), P.overTouchKeys(make('div', { class: 'tk-shield' }, body)), P.overTouchKeys(make('button', {}, body)), P.overTouchKeys(make('div', { class: 'rbar' }, body)), P.overTouchKeys(null), P.overTouchKeys({})], [true, true, true, false, false, false, false]);
        expect('control: what is inside a control counts (the icon of a button, the text of a link)', [P.overControl(make('span', {}, make('button', {}, body))), P.overControl(make('svg', {}, make('a', {}, body)))], [true, true]);
        for (const tag of ['div', 'span', 'h1', 'p', 'canvas', 'header', 'footer', 'section', 'details', 'ul']) expect('control: <' + tag + '> is not one', P.overControl(make(tag, {}, body)), false);
        expect('control: the page itself, nothing at all, and an object that cannot answer are not controls', [P.overControl(body), P.overControl(null), P.overControl(undefined), P.overControl({}), P.overControl({ closest: 3 })], [false, false, false, false, false]);
        expect('control: a role that is not one of the two is not a control', P.overControl(make('div', { role: 'dialog' }, body)), false);
    }

    // ---- the pointer lock's cursor: the middle of the picture, moved by the mouse, held to the picture
    expect('the lock starts in the middle of the picture', P.lockStart(1440, 810), { x: 720, y: 405 });
    const W = 1440;
    const H = 810;
    const at = P.lockStart(W, H);
    expect('a motion moves the cursor by its distance (fractions kept)', P.moveLocked(at, 10.5, -3.25, W, H), { x: 730.5, y: 401.75 });
    expect('no motion, no move', P.moveLocked(at, 0, 0, W, H), at);
    expect('pushed against the left edge: x = 0', P.moveLocked({ x: 5, y: 100 }, -80, 0, W, H), { x: 0, y: 100 });
    expect('pushed against the top edge: y = 0', P.moveLocked({ x: 100, y: 5 }, 0, -80, W, H), { x: 100, y: 0 });
    const right = P.moveLocked({ x: 1430, y: 100 }, 80, 0, W, H);
    const bottom = P.moveLocked({ x: 100, y: 800 }, 0, 80, W, H);
    expect('pushed against the right edge: the last pixel (the game reads x = 1439)', [Math.trunc(right.x), right.y], [1439, 100]);
    expect('pushed against the bottom edge: the last pixel (the game reads y = 809)', [bottom.x, Math.trunc(bottom.y)], [100, 809]);
    const corner = P.moveLocked({ x: 1430, y: 800 }, 999, 999, W, H);
    expect('pushed into a corner: its pixel', [Math.trunc(corner.x), Math.trunc(corner.y)], [1439, 809]);
    expect('the corner stays the corner however far the mouse goes on', P.moveLocked(corner, 1e9, 1e9, W, H), corner);
    expect('and comes back at once the other way (no dead zone beyond the edge)', P.moveLocked(corner, -1, -1, W, H), { x: corner.x - 1, y: corner.y - 1 });
    expect('a motion that is not a number does not move the cursor', P.moveLocked(at, NaN, Infinity, W, H), at);
    expect('undefined does not either', P.moveLocked(at, undefined, undefined, W, H), at);
    {
        let p = P.lockStart(W, H);
        for (let i = 0; i < 1000; i++) p = P.moveLocked(p, 0.1, -0.05, W, H);               // a slow mouse: steps of less than a pixel add up
        expect('1000 steps of 0.1 and -0.05 are 100 and -50: the slow mouse is not lost', [Math.round(p.x * 1e6) / 1e6, Math.round(p.y * 1e6) / 1e6], [820, 355]);
        const back = P.moveLocked(p, -100, 50, W, H);
        expect('and the way back is the middle again', [Math.round(back.x * 1e6) / 1e6, Math.round(back.y * 1e6) / 1e6], [720, 405]);
    }
    {
        // every position that the cursor can have is a pixel of the picture whatever the motions are; sizes that are not whole count by their whole part
        let bad = 0;
        let sample = '';
        let seed = 42;
        const rnd = () => { seed = (seed * 1103515245 + 12345) & 0x7fffffff; return seed / 0x7fffffff; };
        for (const [w, h] of [[960, 540], [1440, 810], [1280.1875, 720.1875], [1, 1], [320, 180], [2560, 1440]]) {
            let p = P.lockStart(w, h);
            for (let i = 0; i < 4000; i++) {
                p = P.moveLocked(p, (rnd() - 0.5) * (i % 50 === 0 ? 4000 : 60), (rnd() - 0.5) * (i % 70 === 0 ? 4000 : 60), w, h);
                const px = Math.trunc(p.x);
                const py = Math.trunc(p.y);
                if (!(px >= 0 && px <= Math.floor(w) - 1 && py >= 0 && py <= Math.floor(h) - 1)) { bad++; if (!sample) sample = JSON.stringify([w, h, p]); }
            }
        }
        expect('4000 random motions in six sizes: the cursor is always on a pixel of the picture (' + sample + ')', bad, 0);
    }

    // ---- the setting & Ctrl+Alt release
    expect('lockSetting: nothing remembered is on', P.lockSetting(null), true);
    expect('lockSetting: "off" is off', P.lockSetting('off'), false);
    for (const v of ['on', '', '0', 'false', 'OFF', 'Off', ' off', 'off ', 'no', undefined, 'junk']) expect('lockSetting: ' + JSON.stringify(v) + ' is on (only "off" turns the lock off)', P.lockSetting(v), true);
    expect('releasesMouseLock: Ctrl then Alt', P.releasesMouseLock({ key: 'Alt', ctrlKey: true, altKey: true, shiftKey: false, metaKey: false }), true);
    expect('releasesMouseLock: Alt then Ctrl', P.releasesMouseLock({ key: 'Control', ctrlKey: true, altKey: true, shiftKey: false, metaKey: false }), true);
    expect('releasesMouseLock: AltGraph with Ctrl', P.releasesMouseLock({ key: 'AltGraph', ctrlKey: true, altKey: true, shiftKey: false, metaKey: false }), true);
    expect('releasesMouseLock: single modifier or extra modifiers or letter keys do not release', [
        P.releasesMouseLock({ key: 'Control', ctrlKey: true, altKey: false }),
        P.releasesMouseLock({ key: 'Alt', ctrlKey: false, altKey: true }),
        P.releasesMouseLock({ key: 'Alt', ctrlKey: true, altKey: true, shiftKey: true }),
        P.releasesMouseLock({ key: 'Alt', ctrlKey: true, altKey: true, metaKey: true }),
        P.releasesMouseLock({ key: 'n', ctrlKey: true, altKey: true }),
        P.releasesMouseLock(null),
    ], [false, false, false, false, false, false]);

    // the block of the control, with a page of fakes: what the settings menu's row reads (`antsLock.get`) and writes (`antsLock.set`), and what the browser keeps
    function runLock(stored, canHaveLock) {
        const block = between(text, 'ANTS_LOCK_BEGIN', 'ANTS_LOCK_END', shellPath);
        const storage = makeStorage(stored);
        const win = { localStorage: storage };
        const doc = { querySelectorAll(selectorText) { throw new Error('the page asked for ' + selectorText); } };      // (the control has no element of the page any more)
        const canvas = canHaveLock === false ? {} : { requestPointerLock() {} };
        const released = [];
        const result = new Function('window', 'document', 'canvas', 'ANTS_PAGE', 'releaseLock', block + '\nreturn { get on() { return ANTS_POINTER_LOCK; }, key: ANTS_LOCK_KEY, lock: antsLock };')(win, doc, canvas, P, () => { released.push(1); });
        return { result, storage, released, lock: result.lock };
    }
    {
        const r = runLock({});
        expect('control: the key', r.result.key, 'ants.pointerlock');
        expect('control: nothing remembered: Locked, and nothing was written by loading', [r.result.on, r.lock.get(), JSON.stringify(r.storage.writes)], [true, true, '[]']);
        r.lock.set(false);
        expect('control: Free chosen: off, remembered, the pointer let go of', [r.result.on, r.lock.get(), JSON.stringify(r.storage.writes), r.released.length], [false, false, JSON.stringify([['ants.pointerlock', 'off']]), 1]);
        const again = runLock(r.storage.data);
        expect('control: the next visit comes back Free', [again.result.on, again.lock.get()], [false, false]);
        again.lock.set(true);
        expect('control: Locked chosen again: on, remembered as "on", nothing let go of', [again.result.on, again.lock.get(), JSON.stringify(again.storage.writes), again.released.length], [true, true, JSON.stringify([['ants.pointerlock', 'on']]), 0]);
        expect('control: a browser with a pointer lock offers the row', r.lock.available(), true);
    }
    {
        const r = runLock({ 'ants.pointerlock': 'junk' });
        expect('control: a remembered value that is no choice is Locked', [r.result.on, r.lock.get()], [true, true]);
    }
    {
        const r = runLock(THROWS);                                                           // a private window: the storage refuses everything
        expect('control: a browser that refuses its storage still starts Locked', [r.result.on, r.lock.get()], [true, true]);
        r.lock.set(false);
        expect('control: ... and the choice still switches (nothing is remembered)', [r.result.on, r.lock.get()], [false, false]);
    }
    {
        const r = runLock({}, false);
        expect('control: a browser without a pointer lock does not offer the row', r.lock.available(), false);
    }

    // ---- Firefox (Gecko) pointer lock regression: Event::GetClientCoords() overrides MouseEvent/WheelEvent
    // .clientX/.clientY with the frozen pointer-lock anchor even on synthetic events while locked.
    {
        const vpPath = viewportPath || require('path').join(require('path').dirname(shellPath), 'player_viewport.js');
        const vpSource = fs.existsSync(vpPath) ? fs.readFileSync(vpPath, 'utf8') : '';
        if (vpSource) {
            const makeTarget = (name) => {
                const cap = {}, bub = {};
                const add = (type, fn, opts) => {
                    const useCap = typeof opts === 'boolean' ? opts : !!(opts && opts.capture);
                    const map = useCap ? cap : bub;
                    (map[type] = map[type] || []).push(fn);
                };
                return { name, cap, bub, addEventListener: add, removeEventListener() {}, style: {}, classList: { toggle() {}, add() {}, remove() {}, contains() { return false; } }, setAttribute() {}, getAttribute() { return null; } };
            };
            const win = makeTarget('window');
            const doc = makeTarget('document');
            const stage = makeTarget('stage');
            const box = makeTarget('box');
            const canvas = makeTarget('canvas');
            const docEl = makeTarget('html');
            const body = makeTarget('body');

            const canvasRect = { left: 100, top: 50, width: 960, height: 540 };
            canvas.getBoundingClientRect = () => canvasRect;
            box.getBoundingClientRect = () => canvasRect;
            stage.clientWidth = 1280; stage.clientHeight = 720;
            stage.contains = (el) => el === stage || el === box || el === canvas;
            box.contains = (el) => el === box || el === canvas;

            let lockRequests = 0;
            let frozenX = 200, frozenY = 150;
            canvas.requestPointerLock = () => { lockRequests++; };

            doc.pointerLockElement = null;
            doc.exitPointerLock = () => { doc.pointerLockElement = null; };
            doc.body = body;
            doc.documentElement = docEl;
            doc.getElementById = (id) => ({ 'game-stage': stage, 'game-container': box, canvas }[id] || null);
            doc.querySelector = () => null;
            doc.querySelectorAll = () => [];

            const dispatchChain = (path, ev) => {
                ev.target = path[path.length - 1];
                let stopped = false, immediate = false;
                ev.stopPropagation = () => { stopped = true; };
                ev.stopImmediatePropagation = () => { stopped = true; immediate = true; };
                ev.preventDefault = () => { ev.defaultPrevented = true; };
                for (let i = 0; i < path.length; i++) {
                    if (stopped) break;
                    const node = path[i];
                    ev.currentTarget = node;
                    immediate = false;
                    for (const fn of (node.cap[ev.type] || [])) {
                        fn(ev);
                        if (immediate) break;
                    }
                }
                for (let i = path.length - 1; i >= 0; i--) {
                    if (stopped) break;
                    const node = path[i];
                    if (i < path.length - 1 && !ev.bubbles) break;
                    ev.currentTarget = node;
                    immediate = false;
                    for (const fn of (node.bub[ev.type] || [])) {
                        fn(ev);
                        if (immediate) break;
                    }
                }
            };

            canvas.dispatchEvent = (ev) => { dispatchChain([win, doc, stage, box, canvas], ev); return true; };

            // Faithful Gecko MouseEvent & WheelEvent: prototype getters return frozen anchor whenever pointerLockElement is set!
            function GeckoMouseEvent(type, init) {
                init = init || {};
                this.type = type;
                this.bubbles = !!init.bubbles;
                this.cancelable = !!init.cancelable;
                this.isTrusted = !!init.isTrusted;
                this.button = init.button || 0;
                this.buttons = init.buttons || 0;
                this.detail = init.detail || 0;
                this.movementX = init.movementX || 0;
                this.movementY = init.movementY || 0;
                this.ctrlKey = !!init.ctrlKey;
                this.shiftKey = !!init.shiftKey;
                this.altKey = !!init.altKey;
                this.metaKey = !!init.metaKey;
                this._clientX = typeof init.clientX === 'number' ? init.clientX : 0;
                this._clientY = typeof init.clientY === 'number' ? init.clientY : 0;
            }
            Object.defineProperty(GeckoMouseEvent.prototype, 'clientX', {
                get() { return doc.pointerLockElement ? frozenX : this._clientX; },
                enumerable: true, configurable: true,
            });
            Object.defineProperty(GeckoMouseEvent.prototype, 'clientY', {
                get() { return doc.pointerLockElement ? frozenY : this._clientY; },
                enumerable: true, configurable: true,
            });
            function GeckoWheelEvent(type, init) {
                GeckoMouseEvent.call(this, type, init);
                this.deltaX = (init && init.deltaX) || 0;
                this.deltaY = (init && init.deltaY) || 0;
                this.deltaZ = (init && init.deltaZ) || 0;
                this.deltaMode = (init && init.deltaMode) || 0;
            }
            GeckoWheelEvent.prototype = Object.create(GeckoMouseEvent.prototype);
            GeckoWheelEvent.prototype.constructor = GeckoWheelEvent;

            win.document = doc;
            win.localStorage = makeStorage({});
            win.getComputedStyle = () => ({ paddingLeft: '0', paddingRight: '0', paddingTop: '0', paddingBottom: '0' });
            win.devicePixelRatio = 1;
            win.dispatchEvent = () => true;
            win.MouseEvent = GeckoMouseEvent;
            win.WheelEvent = GeckoWheelEvent;
            win.Event = function (t) { this.type = t; };
            win.screen = { width: 1280, height: 720 };

            const fakeModule = { _ants_match_running: () => 1, _ants_probe: () => -1 };
            new Function(
                'window', 'document', 'navigator', 'screen', 'canvas', 'isReadyToPlay',
                'ANTS_PAGE', 'ANTS_ASPECT', 'ANTS_ASPECT_SOURCE', 'ANTS_ARGS', 'ANTS_REPLAY_MODE',
                'Module', 'MouseEvent', 'WheelEvent', 'Event',
                'setInterval', 'setTimeout', 'clearTimeout', 'clearInterval',
                vpSource
            )(
                win, doc, { userAgent: 'Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:136.0) Gecko/20100101 Firefox/136.0' },
                win.screen, canvas, true, P, '16:9', 'default', [], false,
                fakeModule, GeckoMouseEvent, GeckoWheelEvent, win.Event,
                () => 0, () => 0, () => {}, () => {}
            );

            // Simulate Emscripten SDL2 listeners registered AFTER player_viewport.js loads
            const sdlLog = [];
            let sdlSawPointerLock = 0;
            let menuKeepPointerFreeSawLock = 0;
            canvas.addEventListener('mousemove', (e) => sdlLog.push(['move', e.clientX, e.clientY, e.buttons]), false);
            canvas.addEventListener('mousedown', (e) => sdlLog.push(['down', e.clientX, e.clientY, e.button]), false);
            doc.addEventListener('mouseup', (e) => sdlLog.push(['up', e.clientX, e.clientY, e.button]), false);
            canvas.addEventListener('wheel', (e) => sdlLog.push(['wheel', e.clientX, e.clientY, e.deltaY]), false);
            doc.addEventListener('pointerlockchange', () => { sdlSawPointerLock++; }, false);
            win.addEventListener('pointerlockchange', () => { menuKeepPointerFreeSawLock++; }, true);

            // 1. User clicks canvas in a match at (200, 150) -> requests pointer lock
            dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousedown', { bubbles: true, isTrusted: true, button: 0, buttons: 1, clientX: 200, clientY: 150 }));
            expect('firefox lock: clicking canvas in a match requests pointer lock', lockRequests, 1);

            // 2. Firefox activates pointer lock at (200, 150) and dispatches pointerlockchange
            doc.pointerLockElement = canvas;
            frozenX = 200; frozenY = 150;
            dispatchChain([win, doc], { type: 'pointerlockchange', bubbles: false });
            expect('firefox lock: Emscripten never sees pointerlockchange, game_menu peer window-capture still fires', [sdlSawPointerLock, menuKeepPointerFreeSawLock], [0, 1]);
            // Also verify direct document-only dispatch (when non-bubbling document event bypasses window)
            dispatchChain([doc], { type: 'pointerlockchange', bubbles: false });
            expect('firefox lock: direct document pointerlockchange is still blocked from Emscripten', sdlSawPointerLock, 0);

            // 3. Mouse moves (+80, +45) while Firefox freezes MouseEvent.prototype.clientX/clientY to (200, 150)
            sdlLog.length = 0;
            dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousemove', { bubbles: true, isTrusted: true, clientX: 200, clientY: 150, movementX: 80, movementY: 45, buttons: 0 }));
            expect('firefox lock: synthetic mousemove delivers moved clientX/clientY instead of frozen lock anchor', sdlLog[sdlLog.length - 1], ['move', 280, 195, 0]);

            // 4. Mouse moves (-30, +20) -> cursor tracks smoothly to (250, 215)
            dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousemove', { bubbles: true, isTrusted: true, clientX: 200, clientY: 150, movementX: -30, movementY: 20, buttons: 1 }));
            expect('firefox lock: second mousemove tracks cumulative delta cleanly', sdlLog[sdlLog.length - 1], ['move', 250, 215, 1]);

            // 5. Click (mousedown + mouseup) & wheel while locked deliver moved coordinates, not frozen (200, 150)
            sdlLog.length = 0;
            dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousedown', { bubbles: true, cancelable: true, isTrusted: true, button: 0, buttons: 1, clientX: 200, clientY: 150 }));
            dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mouseup', { bubbles: true, cancelable: true, isTrusted: true, button: 0, buttons: 0, clientX: 200, clientY: 150 }));
            dispatchChain([win, doc, stage, box, canvas], new GeckoWheelEvent('wheel', { bubbles: true, cancelable: true, isTrusted: true, clientX: 200, clientY: 150, deltaY: -120 }));
            expect('firefox lock: mousedown, mouseup, and wheel deliver locked cursor coords instead of frozen anchor', sdlLog, [['down', 250, 215, 0], ['up', 250, 215, 0], ['wheel', 250, 215, -120]]);

            // 6. Countdown click-to-capture regression (#161): clicking the canvas during the pre-match countdown
            //    immediately captures pointer lock; clicking #countdown-fs enters fullscreen (both unlocked and locked);
            //    Ctrl+Alt releases lock and overlay modals still block capture.
            {
                let countdownLeft = 25;
                let fsRequests = 0;
                let unlockRequests = 0;
                let modalOpen = false;
                const countdownBtn = makeTarget('button');
                countdownBtn.id = 'countdown-fs';
                countdownBtn.hidden = false;
                countdownBtn.getBoundingClientRect = () => ({ left: 480, top: 380, right: 620, bottom: 420, width: 140, height: 40 });
                stage.requestFullscreen = () => { fsRequests++; return { catch() {} }; };
                doc.fullscreenEnabled = true;
                doc.fullscreenElement = null;
                doc.exitPointerLock = () => { unlockRequests++; doc.pointerLockElement = null; dispatchChain([win, doc], { type: 'pointerlockchange', bubbles: false }); };
                doc.getElementById = (id) => ({
                    'game-stage': stage, 'game-container': box, canvas,
                    'countdown-fs': countdownBtn,
                    'game-menu': modalOpen ? { hidden: false } : null,
                }[id] || null);
                fakeModule._ants_probe = (what) => (what === 60 ? countdownLeft : -1);

                // Release previous lock cleanly first
                doc.exitPointerLock();
                const beforeClick = lockRequests;
                const beforeFs = fsRequests;

                // Clicking #countdown-fs (DOM sibling above canvas, not canvas) does NOT trigger canvas mousedown lock
                dispatchChain([win, doc, stage, countdownBtn], new GeckoMouseEvent('mousedown', { bubbles: true, isTrusted: true, button: 0, buttons: 1, clientX: 520, clientY: 395 }));
                expect('countdown #161: mousedown on DOM #countdown-fs does not trigger canvas pointer lock', lockRequests, beforeClick);

                // Clicking the canvas during countdown IMMEDIATELY requests pointer lock
                dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousedown', { bubbles: true, isTrusted: true, button: 0, buttons: 1, clientX: 300, clientY: 220 }));
                expect('countdown #161: clicking canvas during countdown immediately requests pointer lock', lockRequests, beforeClick + 1);

                // Activate lock during countdown and verify mouse movement forwards for edge scrolling
                doc.pointerLockElement = canvas;
                dispatchChain([win, doc], { type: 'pointerlockchange', bubbles: false });
                sdlLog.length = 0;
                // Move locked cursor from (300, 220) by (+220, +175) -> (520, 395), directly over #countdown-fs
                dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousemove', { bubbles: true, isTrusted: true, clientX: 300, clientY: 220, movementX: 220, movementY: 175, buttons: 0 }));
                expect('countdown #161: locked mousemove during countdown tracks cursor cleanly', sdlLog[sdlLog.length - 1], ['move', 520, 395, 0]);

                // Clicking while locked over visible #countdown-fs invokes enterFullscreen() instead of swallowing it
                sdlLog.length = 0;
                dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousedown', { bubbles: true, cancelable: true, isTrusted: true, button: 0, buttons: 1, clientX: 300, clientY: 220 }));
                expect('countdown #161: clicking over #countdown-fs while locked enters fullscreen and stops canvas dispatch', [fsRequests, sdlLog.length], [beforeFs + 1, 0]);

                // Ctrl+Alt releases pointer lock cleanly during countdown
                const beforeUnlock = unlockRequests;
                dispatchChain([win], { type: 'keydown', key: 'Alt', ctrlKey: true, altKey: true, shiftKey: false, metaKey: false });
                expect('countdown #161: Ctrl+Alt releases pointer lock during countdown', [unlockRequests, doc.pointerLockElement], [beforeUnlock + 1, null]);

                // Overlay modal open (#game-menu) prevents pointer lock during countdown
                modalOpen = true;
                const beforeModalClick = lockRequests;
                dispatchChain([win, doc, stage, box, canvas], new GeckoMouseEvent('mousedown', { bubbles: true, isTrusted: true, button: 0, buttons: 1, clientX: 260, clientY: 200 }));
                expect('countdown #161: overlay modal still blocks pointer lock during countdown', lockRequests, beforeModalClick);
            }
        }
    }
} catch (e) {
    console.log('FAIL ' + e.message);
    failed++;
}

if (failed === 0) console.log('web edge: ' + checks + ' checks, 0 failures');
process.exit(failed === 0 ? 0 : 1);
