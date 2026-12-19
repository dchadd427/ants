// The map maker's elevation, ramps and moving platforms (docs/MAP_MAKER_ELEVATION.md): the arithmetic behind the Elevation panel, with no page in it. The heights of a map are a layer of their
// own, kept beside the map and never inside it: this script never reads or writes the bytes of a .LVL file, so a classic 1998 map stays byte for byte what it was. What leaves the editor is a small
// JSON "sidecar" (the heights, the slate ramp cells and the moving platforms) that goes next to the .LVL. Heights are in millitiles, as the game's grid keeps them (1000 = one tile of height), and the
// walking rule is the game's: a step between two neighbouring cells of 220 or more is a sheer cliff that ants cannot walk (include/ants_sim/movement_tables.hpp, kCliffStepBlockDeltaMillitiles).
// What is here: the height tiers, the cliff edges, the Click-to-Connect ramp, the A-to-B moving platform (its checks and its clock), one history for every elevation edit (undo and redo), the sidecar
// (export and import) and a controller that turns the three tools' clicks into changes, so that the page's part (mapmaker_elevation_ui.js) is only a picture and a few buttons.
// A plain ES5 script that a page and node can load.
(function (root, factory) {
    'use strict';
    if (typeof module === 'object' && module.exports) module.exports = factory();
    else root.MapElevation = factory();
})(this, function () {
    'use strict';

    var CLIFF_STEP = 220;                 // a step of this many millitiles or more between neighbours cannot be walked
    var MAX_HEIGHT = 2000;                // the highest height the sidecar takes
    var MAX_PLATFORMS = 16;
    var MAX_HISTORY = 200;
    var FORMAT = 'ants-elevation', VERSION = 1;
    var TIERS = [
        { id: 'floor', name: 'Canyon Floor', height: 0, color: '#2e5f8f' },
        { id: 'valley', name: 'Valley', height: 120, color: '#3f9160' },
        { id: 'low', name: 'Low Hill', height: 240, color: '#b2c24a' },
        { id: 'plateau', name: 'Plateau', height: 480, color: '#dd9a38' },
        { id: 'cliff', name: 'Sheer Cliff', height: 720, color: '#c24a3a' }
    ];
    // The deck presets (the side along the way it travels x the side across it): 2 x 2, 3 x 2 (the Grand Canyon's), 4 x 3 and 5 x 3 cells. A length has one depth.
    var DECKS = [{ id: '2x2', name: '2 x 2', length: 2, depth: 2 }, { id: '3x2', name: '3 x 2', length: 3, depth: 2 }, { id: '4x3', name: '4 x 3', length: 4, depth: 3 }, { id: '5x3', name: '5 x 3', length: 5, depth: 3 }];
    var DECK_LENGTHS = DECKS.map(function (d) { return d.length; });
    function depthOf(length) { for (var i = 0; i < DECKS.length; i++) if (DECKS[i].length === length) return DECKS[i].depth; return 0; }
    var DWELL = { min: 0, max: 20000, def: 1600 }, TRAVEL = { min: 400, max: 30000, def: 2240 };      // milliseconds (the Grand Canyon decks: 80 and 112 ticks of 20 ms)
    var FOODS = [{ id: 'lunchbox50', name: 'Lunchbox (50)', points: 50 }, { id: 'lunchbox100', name: 'Lunchbox (100)', points: 100 }];

    function toInt(v, lo, hi, def) { v = Math.round(+v); return isNaN(v) ? def : Math.max(lo, Math.min(hi, v)); }
    function isInt(v) { return typeof v === 'number' && isFinite(v) && Math.floor(v) === v; }
    function clone(o) { return JSON.parse(JSON.stringify(o)); }

    // ---- the model: the heights, the slate cells and the platforms of one map ----

    function createModel(rows, columns) {
        return { rows: rows, columns: columns, heights: new Int16Array(rows * columns), slate: new Uint8Array(rows * columns), platforms: [] };
    }
    function index(model, row, column) { return row * model.columns + column; }
    function inside(model, row, column) { return isInt(row) && isInt(column) && row >= 0 && column >= 0 && row < model.rows && column < model.columns; }
    function heightAt(model, row, column) { return inside(model, row, column) ? model.heights[index(model, row, column)] : 0; }
    function isFlat(model) {
        var i;
        for (i = 0; i < model.heights.length; i++) if (model.heights[i] !== 0) return false;
        for (i = 0; i < model.slate.length; i++) if (model.slate[i]) return false;
        return model.platforms.length === 0;
    }

    // The colour of a height: a tier's own colour, and a blend between two tiers for a height on a ramp
    function hex(c) { return [parseInt(c.slice(1, 3), 16), parseInt(c.slice(3, 5), 16), parseInt(c.slice(5, 7), 16)]; }
    function heightColor(h) {
        var i, k, a, b, t, ca, cb, out = [];
        if (h <= TIERS[0].height) return TIERS[0].color;
        for (i = 1; i < TIERS.length; i++) {
            if (h <= TIERS[i].height) {
                a = TIERS[i - 1]; b = TIERS[i]; t = (h - a.height) / (b.height - a.height); ca = hex(a.color); cb = hex(b.color);
                for (k = 0; k < 3; k++) out.push(Math.round(ca[k] + (cb[k] - ca[k]) * t));
                return 'rgb(' + out.join(',') + ')';
            }
        }
        return TIERS[TIERS.length - 1].color;
    }
    function tierOf(h) { for (var i = 0; i < TIERS.length; i++) if (TIERS[i].height === h) return TIERS[i]; return null; }

    // ---- the brush ----

    // The cells (as {row, column}) of a square brush of `size` cells (1 to 9) round a cell, inside the map
    function brushCells(model, row, column, size) {
        var n = toInt(size, 1, 9, 1), lo = Math.floor((n - 1) / 2), hi = n - 1 - lo, out = [], r, c;
        for (r = row - lo; r <= row + hi; r++) for (c = column - lo; c <= column + hi; c++) if (inside(model, r, c)) out.push({ row: r, column: c });
        return out;
    }
    // The cells of the straight line between two cells, both ends included (the line a person would draw with a ruler)
    function lineCells(a, b) {
        var out = [], dr = b.row - a.row, dc = b.column - a.column, n = Math.max(Math.abs(dr), Math.abs(dc)), i;
        if (n === 0) return [{ row: a.row, column: a.column }];
        for (i = 0; i <= n; i++) out.push({ row: a.row + Math.round(dr * i / n), column: a.column + Math.round(dc * i / n) });
        return out;
    }

    // ---- changes and the history ----
    // A change is {label, h: [[index, old, new]], s: [[index, old, new]], p: null | {before: [platforms], after: [platforms]}}: the cells that changed with their old and new values, never a
    // copy of the map. Undo applies it backwards and redo forwards.

    function emptyChange(label) { return { label: label, h: [], s: [], p: null }; }
    function isEmptyChange(c) { return !c.h.length && !c.s.length && !c.p; }
    function applyChange(model, change, forward) {
        var i, e, v = forward ? 2 : 1;
        for (i = 0; i < change.h.length; i++) { e = change.h[i]; model.heights[e[0]] = e[v]; }
        for (i = 0; i < change.s.length; i++) { e = change.s[i]; model.slate[e[0]] = e[v]; }
        if (change.p) model.platforms = clone(forward ? change.p.after : change.p.before);
    }
    // Put cells' heights (and optionally their slate flag) into a change, remembering what was there; a cell that does not change is left out.
    // A change under construction keeps `seen` (index -> position) so that one cell touched twice in a stroke keeps its first old value.
    function setHeight(model, change, idx, value) {
        var old = model.heights[idx], seen = change._h || (change._h = {}), at = seen[idx];
        if (at === undefined) { if (old === value) return; seen[idx] = change.h.length; change.h.push([idx, old, value]); }
        else change.h[at][2] = value;
        model.heights[idx] = value;
    }
    function setSlate(model, change, idx, value) {
        var old = model.slate[idx], seen = change._s || (change._s = {}), at = seen[idx];
        if (at === undefined) { if (old === value) return; seen[idx] = change.s.length; change.s.push([idx, old, value]); }
        else change.s[at][2] = value;
        model.slate[idx] = value;
    }
    function seal(change) {                                              // drop the cells that ended where they began, and the bookkeeping
        change.h = change.h.filter(function (e) { return e[1] !== e[2]; });
        change.s = change.s.filter(function (e) { return e[1] !== e[2]; });
        delete change._h; delete change._s;
        return change;
    }

    function createHistory(model) {
        var done = [], undone = [];
        return {
            // the change is already applied to the model (the tools apply as they go); keep it as one step
            commit: function (change) {
                seal(change);
                if (isEmptyChange(change)) return false;
                done.push(change); undone.length = 0;
                if (done.length > MAX_HISTORY) done.shift();
                return true;
            },
            undo: function () { var c = done.pop(); if (!c) return null; applyChange(model, c, false); undone.push(c); return c; },
            redo: function () { var c = undone.pop(); if (!c) return null; applyChange(model, c, true); done.push(c); return c; },
            canUndo: function () { return done.length > 0; },
            canRedo: function () { return undone.length > 0; },
            labels: function () { return { undo: done.length ? done[done.length - 1].label : '', redo: undone.length ? undone[undone.length - 1].label : '' }; },
            clear: function () { done.length = 0; undone.length = 0; }
        };
    }

    // ---- the height tier brush ----

    // Paint the cells with a height (into `change`); returns the number of cells that changed
    function paintHeight(model, change, cells, height) {
        var h = toInt(height, 0, MAX_HEIGHT, 0), before = change.h.length, i;
        for (i = 0; i < cells.length; i++) if (inside(model, cells[i].row, cells[i].column)) setHeight(model, change, index(model, cells[i].row, cells[i].column), h);
        return change.h.length - before;
    }

    // ---- the cliff edges ----

    // Every edge between two neighbouring cells whose heights differ by `step` or more: {row, column, side: 'E' | 'S', delta}, the edge being the east or south side of the cell. `box` limits
    // the search to a rectangle {r0, r1, c0, c1} (the part of the map that can be seen).
    function cliffEdges(model, step, box) {
        var limit = step === undefined ? CLIFF_STEP : step, out = [], r0 = 0, r1 = model.rows - 1, c0 = 0, c1 = model.columns - 1, r, c, h, d;
        if (box) { r0 = Math.max(0, box.r0); r1 = Math.min(r1, box.r1); c0 = Math.max(0, box.c0); c1 = Math.min(c1, box.c1); }
        for (r = r0; r <= r1; r++) for (c = c0; c <= c1; c++) {
            h = model.heights[r * model.columns + c];
            if (c + 1 < model.columns) { d = Math.abs(h - model.heights[r * model.columns + c + 1]); if (d >= limit) out.push({ row: r, column: c, side: 'E', delta: d }); }
            if (r + 1 < model.rows) { d = Math.abs(h - model.heights[(r + 1) * model.columns + c]); if (d >= limit) out.push({ row: r, column: c, side: 'S', delta: d }); }
        }
        return out;
    }

    // ---- the Click-to-Connect ramp ----

    // Plan a ramp from cell `a` to cell `b` (nothing is changed): the cells on the line between them (and the cells beside it for a brush of 3 or 5) with the heights that go smoothly from the height of a to
    // the height of b. Returns {ok, cells: [{row, column, height}], steps, maxStep, error, need}: `maxStep` is the biggest step between two cells in a row of the line, and the plan is not ok when
    // it is a sheer cliff (the ramp is too short: `need` is the number of cells it needs). The two ends keep their own heights.
    function planRamp(model, a, b, opts) {
        var o = opts || {}, width = toInt(o.width, 1, 5, 1), line, n, ha, hb, i, k, cells = [], seen = {}, rowish, half, maxStep = 0, h, prev, dr, dc, idx, r, c, d;
        if (!a || !b || !inside(model, a.row, a.column) || !inside(model, b.row, b.column)) return { ok: false, cells: [], steps: 0, maxStep: 0, error: 'Click two cells on the map.' };
        if (width % 2 === 0) width -= 1;
        line = lineCells(a, b); n = line.length; ha = heightAt(model, a.row, a.column); hb = heightAt(model, b.row, b.column);
        dr = b.row - a.row; dc = b.column - a.column; rowish = Math.abs(dc) >= Math.abs(dr); half = (width - 1) / 2;
        for (i = 0; i < n; i++) {
            h = n === 1 ? ha : Math.round(ha + (hb - ha) * i / (n - 1));
            if (i > 0) { d = Math.abs(h - prev); if (d > maxStep) maxStep = d; }
            prev = h;
            for (k = -half; k <= half; k++) {
                r = line[i].row + (rowish ? k : 0); c = line[i].column + (rowish ? 0 : k);
                if (!inside(model, r, c)) continue;
                idx = index(model, r, c);
                if (seen[idx] !== undefined) continue;
                seen[idx] = cells.length; cells.push({ row: r, column: c, height: h });
            }
        }
        var res = { ok: maxStep < CLIFF_STEP, cells: cells, steps: n - 1, maxStep: maxStep, error: '', need: 0 };
        if (!res.ok) {
            res.need = Math.floor(Math.abs(hb - ha) / (CLIFF_STEP - 1)) + 2;
            res.error = 'Too steep to walk: ' + (n - 1) + ' step' + (n === 2 ? '' : 's') + ' for ' + Math.abs(hb - ha) + ' of height. Click an end that is at least ' + res.need + ' cells away.';
        }
        return res;
    }
    // Apply a planned ramp into `change` (heights, and the slate flag on every cell of it when asked); returns the number of cells that changed
    function applyRamp(model, change, plan, slate) {
        var before = change.h.length + change.s.length, i, idx;
        for (i = 0; i < plan.cells.length; i++) {
            idx = index(model, plan.cells[i].row, plan.cells[i].column);
            setHeight(model, change, idx, plan.cells[i].height);
            if (slate) setSlate(model, change, idx, 1);
        }
        return change.h.length + change.s.length - before;
    }

    // ---- the A-to-B moving platform ----
    // A platform is {id, a: {row, column}, b: {row, column}, length: 2 | 3 | 4 | 5, depth: 2 | 2 | 3 | 3 (one per length), dwellMs, travelMs, food: null | 'lunchbox50' | 'lunchbox100'}. The cells a and b are the top left cell of the deck at
    // each dock; the deck goes in a straight line, across the rows (a.column === b.column: it travels up and down) or along them (a.row === b.row), as the Grand Canyon decks do. The deck is
    // `length` cells long on the way it goes and `depth` cells across it.

    function vertical(p) { return p.a.column === p.b.column && p.a.row !== p.b.row; }
    function deckSize(p) { return vertical(p) ? { rows: p.length, columns: p.depth } : { rows: p.depth, columns: p.length }; }      // the deck's cells high and wide
    function deckRect(p, at) { var s = deckSize(p); return { r0: at.row, r1: at.row + s.rows - 1, c0: at.column, c1: at.column + s.columns - 1 }; }
    function rectsMeet(x, y) { return x.r0 <= y.r1 && y.r0 <= x.r1 && x.c0 <= y.c1 && y.c0 <= x.c1; }
    // The cells that the deck sweeps from dock to dock (the box that holds both ends)
    function pathRect(p) { var x = deckRect(p, p.a), y = deckRect(p, p.b); return { r0: Math.min(x.r0, y.r0), r1: Math.max(x.r1, y.r1), c0: Math.min(x.c0, y.c0), c1: Math.max(x.c1, y.c1) }; }
    function rectHeight(model, rect) {           // the height of a dock: the lowest and the highest cell under the deck
        var lo = Infinity, hi = -Infinity, r, c, h;
        for (r = rect.r0; r <= rect.r1; r++) for (c = rect.c0; c <= rect.c1; c++) { h = model.heights[r * model.columns + c]; if (h < lo) lo = h; if (h > hi) hi = h; }
        return { lo: lo, hi: hi };
    }

    // The words that say what is wrong with a platform, or '' when it is fine. `others` are the platforms already on the map (not counting the one with `p.id` when it is being changed).
    function checkPlatform(model, p, others) {
        var i, x, y, ra, rb, ha, hb, o;
        if (!p || !p.a || !p.b || !inside(model, p.a.row, p.a.column) || !inside(model, p.b.row, p.b.column)) return 'Both docks must be on the map.';
        if (DECK_LENGTHS.indexOf(p.length) < 0 || p.depth !== depthOf(p.length)) return 'A deck is 2 x 2, 3 x 2, 4 x 3 or 5 x 3 cells.';
        if (p.a.row !== p.b.row && p.a.column !== p.b.column) return 'The two docks must be in a straight line: the same row or the same column.';
        if (p.a.row === p.b.row && p.a.column === p.b.column) return 'The two docks are the same cell. Click a dock on the other side of the gap.';
        if (!isInt(p.dwellMs) || p.dwellMs < DWELL.min || p.dwellMs > DWELL.max) return 'The pause at a dock must be between ' + DWELL.min + ' and ' + DWELL.max + ' ms.';
        if (!isInt(p.travelMs) || p.travelMs < TRAVEL.min || p.travelMs > TRAVEL.max) return 'The trip must take between ' + TRAVEL.min + ' and ' + TRAVEL.max + ' ms.';
        if (p.food !== null && p.food !== undefined && !FOODS.some(function (f) { return f.id === p.food; })) return 'That food is not one a deck can carry.';
        x = deckRect(p, p.a); y = deckRect(p, p.b);
        if (x.r0 < 0 || y.r0 < 0 || x.c0 < 0 || y.c0 < 0 || x.r1 >= model.rows || y.r1 >= model.rows || x.c1 >= model.columns || y.c1 >= model.columns) return 'The deck does not fit on the map at that dock.';
        if (rectsMeet(x, y)) return 'The docks are too close: the deck at one dock overlaps the deck at the other. Leave a gap to cross.';
        ra = rectHeight(model, x); rb = rectHeight(model, y);
        if (ra.hi - ra.lo >= CLIFF_STEP || rb.hi - rb.lo >= CLIFF_STEP) return 'The ground under a dock is not level enough for a deck.';
        ha = ra.hi; hb = rb.hi;
        if (Math.abs(ha - hb) >= CLIFF_STEP) return 'The two docks are at very different heights (' + ha + ' and ' + hb + '). Put them at about the same height.';
        for (i = 0; i < (others || []).length; i++) {
            o = others[i];
            if (o.id !== p.id && rectsMeet(pathRect(p), pathRect(o))) return 'This platform’s path crosses the path of another platform.';
        }
        return '';
    }

    function nextId(model) {
        var n = 1, used = {}, i;
        for (i = 0; i < model.platforms.length; i++) used[model.platforms[i].id] = true;
        while (used['p' + n]) n++;
        return 'p' + n;
    }
    function makePlatform(model, a, b, o) {
        var s = o || {};
        return { id: s.id || nextId(model), a: { row: a.row, column: a.column }, b: { row: b.row, column: b.column }, length: s.length === undefined ? 3 : s.length, depth: depthOf(s.length === undefined ? 3 : s.length) || 2,
                 dwellMs: s.dwellMs === undefined ? DWELL.def : s.dwellMs, travelMs: s.travelMs === undefined ? TRAVEL.def : s.travelMs, food: s.food || null };
    }
    // Where the deck is at a time: {row, column} of its top left cell (fractional while it travels) and whether it stands at a dock. It waits dwellMs at A, goes to B in travelMs, waits at B and returns.
    function platformAt(p, ms) {
        var leg = p.dwellMs + p.travelMs, cycle = 2 * leg, t = ((ms % cycle) + cycle) % cycle, back = t >= leg, k, f, from = back ? p.b : p.a, to = back ? p.a : p.b;
        k = back ? t - leg : t;
        f = k < p.dwellMs ? 0 : (k - p.dwellMs) / p.travelMs;
        return { row: from.row + (to.row - from.row) * f, column: from.column + (to.column - from.column) * f, docked: k < p.dwellMs, toward: back ? 'A' : 'B' };
    }
    function platformIndex(model, id) { for (var i = 0; i < model.platforms.length; i++) if (model.platforms[i].id === id) return i; return -1; }
    // The platform whose deck stands on a cell at one of its two docks (for choosing it to edit or delete), or null
    function platformAtCell(model, row, column) {
        var i, p, pt = { r0: row, r1: row, c0: column, c1: column };
        for (i = model.platforms.length - 1; i >= 0; i--) {
            p = model.platforms[i];
            if (rectsMeet(deckRect(p, p.a), pt) || rectsMeet(deckRect(p, p.b), pt)) return p;
        }
        return null;
    }
    // Platform edits, each into `change`; they return '' or the sentence that says why not
    function addPlatform(model, change, p) {
        var error = model.platforms.length >= MAX_PLATFORMS ? 'A map can have at most ' + MAX_PLATFORMS + ' moving platforms.' : checkPlatform(model, p, model.platforms);
        if (error) return error;
        if (!change.p) change.p = { before: clone(model.platforms), after: null };
        model.platforms.push(clone(p)); change.p.after = clone(model.platforms);
        return '';
    }
    function updatePlatform(model, change, id, fields) {
        var i = platformIndex(model, id), next, error, key;
        if (i < 0) return 'That platform is not on the map.';
        next = clone(model.platforms[i]);
        for (key in fields) if (Object.prototype.hasOwnProperty.call(fields, key) && key !== 'id') next[key] = fields[key];
        if (fields.length !== undefined && fields.depth === undefined) next.depth = depthOf(fields.length) || next.depth;      // a new deck size brings its own depth
        error = checkPlatform(model, next, model.platforms);
        if (error) return error;
        if (!change.p) change.p = { before: clone(model.platforms), after: null };
        model.platforms[i] = next; change.p.after = clone(model.platforms);
        return '';
    }
    function removePlatform(model, change, id) {
        var i = platformIndex(model, id);
        if (i < 0) return 'That platform is not on the map.';
        if (!change.p) change.p = { before: clone(model.platforms), after: null };
        model.platforms.splice(i, 1); change.p.after = clone(model.platforms);
        return '';
    }

    // ---- the sidecar (JSON) ----
    // {format, version, rows, columns, heights: [[row, column, length, height], ...] (runs along a row, only cells that are not at 0), slate: [[row, column, length], ...], platforms: [...]}.
    // It names the size of the map so that it is never put on a map of another size. It is plain data: no paths and no names of the person's machine.

    function exportSidecar(model) {
        var heights = [], slate = [], r, c, h, start, run;
        for (r = 0; r < model.rows; r++) {
            for (c = 0; c < model.columns; c++) {
                h = model.heights[r * model.columns + c];
                if (h === 0) continue;
                start = c; run = 1;
                while (c + 1 < model.columns && model.heights[r * model.columns + c + 1] === h) { c++; run++; }
                heights.push([r, start, run, h]);
            }
            for (c = 0; c < model.columns; c++) {
                if (!model.slate[r * model.columns + c]) continue;
                start = c; run = 1;
                while (c + 1 < model.columns && model.slate[r * model.columns + c + 1]) { c++; run++; }
                slate.push([r, start, run]);
            }
        }
        return { format: FORMAT, version: VERSION, rows: model.rows, columns: model.columns, heights: heights, slate: slate, platforms: clone(model.platforms) };
    }
    function stringify(model) { return JSON.stringify(exportSidecar(model), null, 1).replace(/\r\n/g, '\n') + '\n'; }

    // Read a sidecar (text or an object) for a map of `rows` x `columns`. Returns {ok, model, error}; a sidecar that is wrong in any part is refused whole, so a half-read file never reaches the map.
    function importSidecar(source, rows, columns) {
        var doc = source, model, i, j, e, r, c, n, h;
        if (typeof source === 'string') { try { doc = JSON.parse(source); } catch (x) { return { ok: false, error: 'This file is not JSON.' }; } }
        function fail(t) { return { ok: false, error: t }; }
        if (!doc || typeof doc !== 'object' || doc.format !== FORMAT) return fail('This is not an Ants elevation file.');
        if (doc.version !== VERSION) return fail('This elevation file is version ' + doc.version + '; this map maker reads version ' + VERSION + '.');
        if (doc.rows !== rows || doc.columns !== columns) return fail('This elevation file is for a map of ' + doc.rows + ' x ' + doc.columns + ' cells, and this map is ' + rows + ' x ' + columns + '.');
        if (!Array.isArray(doc.heights) || !Array.isArray(doc.slate) || !Array.isArray(doc.platforms)) return fail('The elevation file is missing a part.');
        model = createModel(rows, columns);
        for (i = 0; i < doc.heights.length; i++) {
            e = doc.heights[i];
            if (!Array.isArray(e) || e.length !== 4 || !e.every(isInt)) return fail('A height run is not four whole numbers.');
            r = e[0]; c = e[1]; n = e[2]; h = e[3];
            if (n < 1 || c + n > columns || r < 0 || r >= rows || c < 0) return fail('A height run is outside the map.');
            if (h < 0 || h > MAX_HEIGHT) return fail('A height must be between 0 and ' + MAX_HEIGHT + '.');
            for (j = 0; j < n; j++) model.heights[r * columns + c + j] = h;
        }
        for (i = 0; i < doc.slate.length; i++) {
            e = doc.slate[i];
            if (!Array.isArray(e) || e.length !== 3 || !e.every(isInt)) return fail('A slate run is not three whole numbers.');
            r = e[0]; c = e[1]; n = e[2];
            if (n < 1 || c + n > columns || r < 0 || r >= rows || c < 0) return fail('A slate run is outside the map.');
            for (j = 0; j < n; j++) model.slate[r * columns + c + j] = 1;
        }
        if (doc.platforms.length > MAX_PLATFORMS) return fail('Too many platforms.');
        for (i = 0; i < doc.platforms.length; i++) {
            e = doc.platforms[i];
            if (!e || typeof e !== 'object' || typeof e.id !== 'string' || !/^[A-Za-z0-9_-]{1,24}$/.test(e.id)) return fail('A platform has no good id.');
            if (platformIndex(model, e.id) >= 0) return fail('Two platforms have the id ' + e.id + '.');
            e = { id: e.id, a: e.a && { row: e.a.row, column: e.a.column }, b: e.b && { row: e.b.row, column: e.b.column }, length: e.length, depth: e.depth, dwellMs: e.dwellMs, travelMs: e.travelMs, food: e.food === undefined ? null : e.food };
            j = checkPlatform(model, e, model.platforms);
            if (j) return fail('Platform ' + e.id + ': ' + j);
            model.platforms.push(e);
        }
        return { ok: true, model: model, error: '' };
    }

    // Bring a sidecar into the model as ONE undoable step (what is there is replaced); returns {ok, error, changed}. A refused sidecar changes nothing.
    function importInto(model, history, source) {
        var got = importSidecar(source, model.rows, model.columns), change, i;
        if (!got.ok) return { ok: false, error: got.error, changed: false };
        change = emptyChange('Import elevation');
        for (i = 0; i < model.heights.length; i++) if (model.heights[i] !== got.model.heights[i]) change.h.push([i, model.heights[i], got.model.heights[i]]);
        for (i = 0; i < model.slate.length; i++) if (model.slate[i] !== got.model.slate[i]) change.s.push([i, model.slate[i], got.model.slate[i]]);
        if (JSON.stringify(model.platforms) !== JSON.stringify(got.model.platforms)) change.p = { before: clone(model.platforms), after: clone(got.model.platforms) };
        applyChange(model, change, true);
        return { ok: true, error: '', changed: history.commit(change) };
    }

    // ---- the controller: the three tools' clicks ----
    // tool: 'height' | 'ramp' | 'platform'. Every input returns {changed, message}; `preview()` says what the picture should show on top of the map.

    function createController(model, history) {
        var st = {
            tool: 'height', tier: 120, brush: 1, rampWidth: 1, rampSlate: false,
            deck: { length: 3, dwellMs: DWELL.def, travelMs: TRAVEL.def, food: null },
            rampStart: null, dockA: null, hover: null, selected: null, stroke: null
        };
        function said(changed, message) { return { changed: changed, message: message || '' }; }
        function reset() { st.rampStart = null; st.dockA = null; st.stroke = null; }

        function candidate(b) {
            var p = makePlatform(model, st.dockA, b, { id: '_new', length: st.deck.length, dwellMs: st.deck.dwellMs, travelMs: st.deck.travelMs, food: st.deck.food });
            return { platform: p, error: checkPlatform(model, p, model.platforms) };
        }
        function strokeAt(cell) {
            var cells = brushCells(model, cell.row, cell.column, st.brush), line;
            if (st.stroke.last) { line = lineCells(st.stroke.last, cell); cells = []; line.forEach(function (l) { cells = cells.concat(brushCells(model, l.row, l.column, st.brush)); }); }
            st.stroke.last = cell;
            paintHeight(model, st.stroke.change, cells, st.tier);
        }

        var api = {
            settings: st, model: model, history: history,
            setTool: function (t) { if (t !== 'height' && t !== 'ramp' && t !== 'platform') return; reset(); st.tool = t; },
            setTier: function (h) { st.tier = toInt(h, 0, MAX_HEIGHT, 0); },
            setDeck: function (id) { for (var i = 0; i < DECKS.length; i++) if (DECKS[i].id === id) st.deck.length = DECKS[i].length; },
            setBrush: function (n) { st.brush = toInt(n, 1, 9, 1); },
            cancel: function () {                                                  // Escape: let go of a half-made ramp or platform or an unfinished stroke (the stroke's cells stay, as a finished step)
                if (st.stroke) api.up();
                st.rampStart = null; st.dockA = null;
            },
            down: function (row, column) {
                if (!inside(model, row, column)) return said(false);
                var cell = { row: row, column: column }, hit, plan, change, c, candidatePlan;
                st.hover = cell;
                if (st.tool === 'height') {
                    st.stroke = { change: emptyChange('Paint height ' + st.tier), last: null };
                    strokeAt(cell);
                    return said(true);
                }
                if (st.tool === 'ramp') {
                    if (!st.rampStart) { st.rampStart = cell; return said(false, 'Start set at height ' + heightAt(model, row, column) + '. Now click the end of the ramp.'); }
                    plan = planRamp(model, st.rampStart, cell, { width: st.rampWidth });
                    if (!plan.ok) return said(false, plan.error);
                    change = emptyChange('Ramp');
                    applyRamp(model, change, plan, st.rampSlate);
                    st.rampStart = null;
                    return history.commit(change) ? said(true, 'Ramp made: ' + plan.steps + ' steps.') : said(false, 'The two ends are already joined that way.');
                }
                // platform
                if (!st.dockA) {
                    hit = platformAtCell(model, row, column);
                    if (hit) { st.selected = hit.id; return said(false, 'Platform ' + hit.id + ' selected. Change it below, or delete it.'); }
                    st.dockA = cell; st.selected = null;
                    return said(false, 'Dock A set. Now click Dock B across the gap.');
                }
                c = candidate(cell);
                if (c.error) return said(false, c.error);
                change = emptyChange('Add moving platform');
                candidatePlan = makePlatform(model, st.dockA, cell, { length: st.deck.length, dwellMs: st.deck.dwellMs, travelMs: st.deck.travelMs, food: st.deck.food });
                c.error = addPlatform(model, change, candidatePlan);
                if (c.error) return said(false, c.error);
                st.dockA = null; st.selected = candidatePlan.id;
                history.commit(change);
                return said(true, 'Platform ' + candidatePlan.id + ' placed.');
            },
            move: function (row, column) {
                st.hover = inside(model, row, column) ? { row: row, column: column } : null;
                if (st.stroke && st.hover) { strokeAt(st.hover); return said(true); }
                return said(false);
            },
            up: function () {
                var s = st.stroke;
                st.stroke = null;
                if (s) history.commit(s.change);
                return said(!!s);
            },
            // change the selected platform's deck, pauses or food
            updateSelected: function (fields) {
                var change = emptyChange('Edit moving platform'), error;
                if (!st.selected) return said(false, 'Click a platform’s dock to choose it first.');
                error = updatePlatform(model, change, st.selected, fields);
                if (error) return said(false, error);
                history.commit(change);
                return said(true);
            },
            deleteSelected: function () {
                var change = emptyChange('Delete moving platform'), error;
                if (!st.selected) return said(false, 'Click a platform’s dock to choose it first.');
                error = removePlatform(model, change, st.selected);
                if (error) return said(false, error);
                st.selected = null;
                history.commit(change);
                return said(true, 'Platform deleted.');
            },
            selectedPlatform: function () { var i = st.selected ? platformIndex(model, st.selected) : -1; return i < 0 ? null : model.platforms[i]; },
            // What to draw over the map: {kind: 'height' | 'ramp' | 'platform' | null, cells, valid, message, platform}
            preview: function () {
                var h = st.hover, plan, c;
                if (!h) return { kind: null, cells: [], valid: true, message: '' };
                if (st.tool === 'height') return { kind: 'height', cells: brushCells(model, h.row, h.column, st.brush).map(function (x) { return { row: x.row, column: x.column, height: st.tier }; }), valid: true, message: '' };
                if (st.tool === 'ramp') {
                    if (!st.rampStart) return { kind: 'ramp', cells: [], valid: true, message: 'Click the start of the ramp.' };
                    plan = planRamp(model, st.rampStart, h, { width: st.rampWidth });
                    return { kind: 'ramp', cells: plan.cells, valid: plan.ok, message: plan.ok ? plan.steps + ' steps, ' + plan.maxStep + ' per step at the most' : plan.error };
                }
                if (!st.dockA) return { kind: 'platform', cells: [], valid: true, message: 'Click Dock A, or a platform’s dock to edit it.' };
                c = candidate(h);
                return { kind: 'platform', cells: [], valid: !c.error, message: c.error, platform: c.platform };
            }
        };
        return api;
    }

    return {
        CLIFF_STEP: CLIFF_STEP, MAX_HEIGHT: MAX_HEIGHT, MAX_PLATFORMS: MAX_PLATFORMS, FORMAT: FORMAT, VERSION: VERSION, TIERS: TIERS, FOODS: FOODS, DWELL: DWELL, TRAVEL: TRAVEL, DECKS: DECKS, DECK_LENGTHS: DECK_LENGTHS, depthOf: depthOf,
        createModel: createModel, index: index, inside: inside, heightAt: heightAt, isFlat: isFlat, heightColor: heightColor, tierOf: tierOf,
        brushCells: brushCells, lineCells: lineCells,
        emptyChange: emptyChange, applyChange: applyChange, createHistory: createHistory, paintHeight: paintHeight,
        cliffEdges: cliffEdges, planRamp: planRamp, applyRamp: applyRamp,
        makePlatform: makePlatform, checkPlatform: checkPlatform, platformAt: platformAt, platformAtCell: platformAtCell, deckRect: deckRect, pathRect: pathRect, deckSize: deckSize,
        addPlatform: addPlatform, updatePlatform: updatePlatform, removePlatform: removePlatform,
        exportSidecar: exportSidecar, stringify: stringify, importSidecar: importSidecar, importInto: importInto,
        createController: createController
    };
});
