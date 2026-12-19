// The Elevation panel of the map maker (docs/MAP_MAKER_ELEVATION.md): the picture and the buttons over mapmaker_elevation.js, which holds all the arithmetic. It adds an "Elevation" button to the
// Tools panel; while it is on, the map's canvas takes the clicks of the three tools (Height, Ramp, Platform) and a second canvas over the map shows the heights, the sheer-cliff edges, the live
// preview and the moving platforms. A press with Shift, the middle or the right button still goes to the map (to pan), and the wheel and the zoom buttons work as always. Nothing here reads
// or writes the bytes of a .LVL: the heights live in a sidecar file (Save / Open).
// A plain ES5 script.
(function (root, factory) {
    'use strict';
    if (typeof module === 'object' && module.exports) module.exports = factory(require('./mapmaker_elevation.js'));
    else root.MapElevationUI = factory(root.MapElevation);
})(this, function (E) {
    'use strict';

    function create(env) {
        var doc = env.doc, win = env.win, canvas = env.canvas, mapEl = env.map, host = env.host, panelHost = env.panelHost;
        var model = null, history = null, ctl = null, file = null, name = 'map';
        var on = false, showHeights = true, showCliffs = true, frame = 0, lastSig = '', over, ctx, ui = {}, note = '';

        function el(tag, cls, text) { var n = doc.createElement(tag); if (cls) n.className = cls; if (text !== undefined) n.textContent = text; return n; }
        function button(text, cls, fn) { var b = el('button', cls, text); b.type = 'button'; b.addEventListener('click', fn); return b; }
        function press(group, value, attr) {            // mark one button of a group as the chosen one
            Array.prototype.forEach.call(group.children, function (b) { b.setAttribute('aria-pressed', b.getAttribute(attr || 'data-v') === String(value) ? 'true' : 'false'); });
        }

        // ---- the panel ----
        var box = el('div', 'elevbox'), toggle = button('Elevation', 'tool elevtoggle', function () { setOn(!on); });
        toggle.setAttribute('aria-pressed', 'false'); toggle.title = 'Cliffs, ramps, canyons and moving platforms (kept in a sidecar file beside the map)';
        var panel = el('div', 'elevpanel'); panel.hidden = true;
        box.appendChild(toggle); box.appendChild(panel);

        var modes = el('div', 'elevmodes'), tools = [['height', 'Height'], ['ramp', 'Ramp'], ['platform', 'Platform']];
        tools.forEach(function (t) { var b = button(t[1], 'eb', function () { pick(t[0]); }); b.setAttribute('data-v', t[0]); modes.appendChild(b); });
        panel.appendChild(modes);

        var pHeight = el('div', 'elevsec'), tiers = el('div', 'elevtiers');
        E.TIERS.forEach(function (t) {
            var b = button('', 'elevtier', function () { if (ctl) ctl.setTier(t.height); press(tiers, t.height); redraw(); });
            b.setAttribute('data-v', t.height); b.title = t.name + ' (' + t.height + ')';
            var chip = el('i'); chip.style.background = t.color; b.appendChild(chip); b.appendChild(el('span', '', t.name)); b.appendChild(el('small', '', String(t.height)));
            tiers.appendChild(b);
        });
        pHeight.appendChild(tiers);
        var brush = doc.createElement('input'); brush.type = 'range'; brush.min = 1; brush.max = 9; brush.value = 1;
        brush.addEventListener('input', function () { if (ctl) ctl.setBrush(+brush.value); ui.brushv.textContent = brush.value; });
        ui.brushv = el('span', 'elevv', '1');
        var brushRow = el('label', 'elevrow'); brushRow.appendChild(el('span', '', 'Brush')); brushRow.appendChild(brush); brushRow.appendChild(ui.brushv);
        pHeight.appendChild(brushRow);
        panel.appendChild(pHeight);

        var pRamp = el('div', 'elevsec'), widths = el('div', 'elevseg');
        [1, 3, 5].forEach(function (w) { var b = button(w + ' wide', 'eb', function () { if (ctl) ctl.settings.rampWidth = w; press(widths, w); redraw(); }); b.setAttribute('data-v', w); widths.appendChild(b); });
        var rw = el('div', 'elevrow'); rw.appendChild(el('span', '', 'Width')); rw.appendChild(widths); pRamp.appendChild(rw);
        var slate = doc.createElement('input'); slate.type = 'checkbox';
        slate.addEventListener('change', function () { if (ctl) ctl.settings.rampSlate = slate.checked; });
        var sl = el('label', 'elevrow'); sl.appendChild(slate); sl.appendChild(el('span', '', 'Paint slate ramp surface')); pRamp.appendChild(sl);
        pRamp.appendChild(el('p', 'elevhelp', 'Click the start tile, then the end tile. The ground between them climbs in walkable steps.'));
        panel.appendChild(pRamp);

        var pPlat = el('div', 'elevsec'), decks = el('div', 'elevseg');
        E.DECKS.forEach(function (d) { var b = button(d.name, 'eb', function () { setDeckSize(d); }); b.setAttribute('data-v', d.id); decks.appendChild(b); });
        var dr = el('div', 'elevrow'); dr.appendChild(el('span', '', 'Deck')); dr.appendChild(decks); pPlat.appendChild(dr);
        function num(label, min, max, step, key) {
            var i = doc.createElement('input'); i.type = 'number'; i.min = min; i.max = max; i.step = step;
            i.addEventListener('change', function () { var o = {}; o[key] = Math.round(+i.value); setDeckField(o); });
            var r = el('label', 'elevrow'); r.appendChild(el('span', '', label)); r.appendChild(i); r.appendChild(el('small', '', 'ms')); pPlat.appendChild(r);
            return i;
        }
        ui.dwell = num('Pause at dock', E.DWELL.min, E.DWELL.max, 100, 'dwellMs');
        ui.travel = num('Travel time', E.TRAVEL.min, E.TRAVEL.max, 100, 'travelMs');
        var food = doc.createElement('select'), none = el('option', '', 'No food on top'); none.value = ''; food.appendChild(none);
        E.FOODS.forEach(function (f) { var o = el('option', '', f.name); o.value = f.id; food.appendChild(o); });
        food.addEventListener('change', function () { setDeckField({ food: food.value || null }); });
        var fr = el('label', 'elevrow'); fr.appendChild(el('span', '', 'Food')); fr.appendChild(food); pPlat.appendChild(fr);
        ui.del = button('Delete platform', 'eb elevdel', function () { if (!ctl) return; say(ctl.deleteSelected()); });
        pPlat.appendChild(ui.del);
        pPlat.appendChild(el('p', 'elevhelp', 'Click Dock A, then Dock B across the gap. Click a dock of an existing platform to change or delete it.'));
        panel.appendChild(pPlat);

        var views = el('div', 'elevviews');
        var hv = doc.createElement('input'); hv.type = 'checkbox'; hv.checked = true; hv.addEventListener('change', function () { showHeights = hv.checked; redraw(); });
        var cv = doc.createElement('input'); cv.type = 'checkbox'; cv.checked = true; cv.addEventListener('change', function () { showCliffs = cv.checked; redraw(); });
        var l1 = el('label', 'elevrow'); l1.appendChild(hv); l1.appendChild(el('span', '', 'Height colors')); views.appendChild(l1);
        var l2 = el('label', 'elevrow'); l2.appendChild(cv); l2.appendChild(el('span', '', 'Sheer-cliff lines')); views.appendChild(l2);
        panel.appendChild(views);

        var acts = el('div', 'elevacts');
        ui.undo = button('Undo', 'eb', function () { step(history && history.undo()); });
        ui.redo = button('Redo', 'eb', function () { step(history && history.redo()); });
        acts.appendChild(ui.undo); acts.appendChild(ui.redo);
        acts.appendChild(button('Save elevation', 'eb', exportFile));
        var fin = doc.createElement('input'); fin.type = 'file'; fin.accept = '.json,application/json'; fin.hidden = true;
        fin.addEventListener('change', function () { var f = fin.files && fin.files[0]; fin.value = ''; if (f) readFile(f); });
        acts.appendChild(button('Open elevation', 'eb', function () { fin.click(); })); acts.appendChild(fin);
        panel.appendChild(acts);
        ui.msg = el('p', 'elevmsg'); ui.msg.setAttribute('role', 'status'); panel.appendChild(ui.msg);

        var overlay = el('canvas', 'elevover'); overlay.setAttribute('aria-hidden', 'true'); overlay.hidden = true;
        (panelHost || host).appendChild(box);
        if (host && host !== panelHost) host.appendChild(overlay);
        over = overlay; ctx = over.getContext ? over.getContext('2d') : null;

        // ---- state ----
        function ready() { return !!ctl && !!file && model.rows === file.rows && model.columns === file.columns; }
        function setMap(f, n) {
            file = f; name = n || 'map';
            model = E.createModel(f.rows, f.columns); history = E.createHistory(model); ctl = E.createController(model, history);
            ctl.setTool('height'); ctl.setTier(120); ctl.setBrush(+brush.value); ctl.settings.rampSlate = slate.checked; ctl.settings.rampWidth = 1;
            syncControls(); redraw();
        }
        function ensure() { var f = env.file ? env.file() : null; if (f && (!model || model.rows !== f.rows || model.columns !== f.columns)) setMap(f, env.name ? env.name() : name); else if (f) file = f; return ready(); }
        function pick(t) { if (!ensure()) return; ctl.setTool(t); syncControls(); redraw(); }
        function setDeckSize(d) { if (!ensure()) return; ctl.setDeck(d.id); if (ctl.selectedPlatform()) say(ctl.updateSelected({ length: d.length })); syncControls(); redraw(); }
        function setDeckField(o) {
            if (!ensure()) return;
            Object.keys(o).forEach(function (k) { ctl.settings.deck[k] = o[k]; });
            if (ctl.selectedPlatform()) say(ctl.updateSelected(o));
            syncControls(); redraw();
        }
        function say(r) { if (r && r.message !== undefined) note = r.message; if (r && r.changed) { notify(); } syncControls(); redraw(); }
        function step(c) { note = c ? 'Undid/redid: ' + c.label : ''; if (c) notify(); syncControls(); redraw(); }
        function notify() { if (env.onChange) env.onChange(); }
        function syncControls() {
            if (!ready()) return;
            var t = ctl.settings, sel = ctl.selectedPlatform(), d = sel || { length: t.deck.length, dwellMs: t.deck.dwellMs, travelMs: t.deck.travelMs, food: t.deck.food };
            press(modes, t.tool); press(tiers, t.tier); press(widths, t.rampWidth); press(decks, E.DECKS.filter(function (x) { return x.length === d.length; }).map(function (x) { return x.id; })[0]);
            pHeight.hidden = t.tool !== 'height'; pRamp.hidden = t.tool !== 'ramp'; pPlat.hidden = t.tool !== 'platform';
            if (doc.activeElement !== ui.dwell) ui.dwell.value = d.dwellMs;
            if (doc.activeElement !== ui.travel) ui.travel.value = d.travelMs;
            food.value = d.food || '';
            ui.del.disabled = !sel;
            ui.undo.disabled = !history.canUndo(); ui.redo.disabled = !history.canRedo();
            ui.undo.title = history.labels().undo ? 'Undo: ' + history.labels().undo : ''; ui.redo.title = history.labels().redo ? 'Redo: ' + history.labels().redo : '';
            var pv = ctl.preview();
            ui.msg.textContent = note || pv.message || '';
            ui.msg.className = 'elevmsg' + (pv.valid === false ? ' bad' : '');
        }
        function setOn(v) {
            on = !!v; if (on && !ensure()) { on = false; return; }
            toggle.setAttribute('aria-pressed', on ? 'true' : 'false'); panel.hidden = !on; over.hidden = !on;
            if (on) { if (canvas && canvas.cancelStroke) canvas.cancelStroke(); syncControls(); loop(); } else { if (ctl) ctl.cancel(); if (win.cancelAnimationFrame && frame) win.cancelAnimationFrame(frame); frame = 0; }
            if (canvas && canvas.refresh) canvas.refresh();
        }

        // ---- files ----
        function exportFile() {
            if (!ensure()) return;
            var text = E.stringify(model), blob, url, a;
            if (!win.Blob || !win.URL || !win.URL.createObjectURL) { note = 'This browser cannot save a file here.'; syncControls(); return; }
            blob = new win.Blob([text], { type: 'application/json' }); url = win.URL.createObjectURL(blob);
            a = doc.createElement('a'); a.href = url; a.download = String(name).replace(/\.lvl$/i, '').replace(/[^A-Za-z0-9._ -]+/g, '_') + '.elevation.json';
            doc.body.appendChild(a); a.click(); doc.body.removeChild(a);
            win.setTimeout(function () { win.URL.revokeObjectURL(url); }, 4000);
            note = 'Saved next to the map. The .LVL file itself is not changed.'; syncControls();
        }
        function readFile(f) {
            if (!ensure()) return;
            var r = new win.FileReader();
            r.onload = function () { var res = E.importInto(model, history, String(r.result)); note = res.ok ? (res.changed ? 'Elevation opened. Undo puts back what was there.' : 'That elevation is already on the map.') : res.error; if (res.changed) notify(); syncControls(); redraw(); };
            r.onerror = function () { note = 'That file could not be read.'; syncControls(); };
            r.readAsText(f);
        }

        // ---- pointer ----
        function cellOf(e) {
            var st = canvas.state(), box = mapEl.getBoundingClientRect(), x = e.clientX - box.left, y = e.clientY - box.top, v = st.view;
            var column = Math.floor((x - st.width / 2) / v.scale + v.cx), row = Math.floor((y - st.height / 2) / v.scale + v.cy);
            return { row: row, column: column };
        }
        function mine(e) { return on && ready() && (e.button === undefined || e.button === 0) && !e.shiftKey && (e.pointerType !== 'mouse' || e.buttons !== 4); }
        function take(e) { e.preventDefault(); e.stopPropagation(); if (e.stopImmediatePropagation) e.stopImmediatePropagation(); }
        function after(r) { if (r.message) note = r.message; else if (r.changed) note = ''; if (r.changed) notify(); syncControls(); redraw(); }
        mapEl.addEventListener('pointerdown', function (e) { if (!mine(e)) return; take(e); if (mapEl.setPointerCapture && e.pointerId !== undefined) { try { mapEl.setPointerCapture(e.pointerId); } catch (x) { /* a synthetic pointer */ } } var c = cellOf(e); note = ''; after(ctl.down(c.row, c.column)); }, true);
        mapEl.addEventListener('pointermove', function (e) { if (!on || !ready()) return; var c = cellOf(e); if (ctl.settings.stroke) take(e); after(ctl.move(c.row, c.column)); }, true);
        mapEl.addEventListener('pointerup', function (e) { if (!on || !ready() || !ctl.settings.stroke) return; take(e); after(ctl.up()); }, true);
        mapEl.addEventListener('pointercancel', function () { if (on && ready()) after(ctl.up()); }, true);
        mapEl.addEventListener('pointerleave', function () { if (on && ready()) { ctl.settings.hover = null; redraw(); } }, true);
        doc.addEventListener('keydown', function (e) {
            if (!on || !ready()) return;
            var tag = e.target && e.target.tagName, typing = tag === 'INPUT' || tag === 'SELECT' || tag === 'TEXTAREA';
            if ((e.ctrlKey || e.metaKey) && !typing && (e.key === 'z' || e.key === 'Z' || e.key === 'y' || e.key === 'Y')) { take(e); step(e.key.toLowerCase() === 'y' || e.shiftKey ? history.redo() : history.undo()); }
            else if (e.key === 'Escape' && !typing) { ctl.cancel(); note = ''; syncControls(); redraw(); }
            else if (!typing && !e.ctrlKey && !e.metaKey && !e.altKey && e.key >= '1' && e.key <= '5') { take(e); ctl.setTool('height'); ctl.setTier(E.TIERS[+e.key - 1].height); syncControls(); redraw(); }
        }, true);

        // ---- the picture ----
        function redraw() { lastSig = ''; }
        function loop() {
            frame = win.requestAnimationFrame ? win.requestAnimationFrame(function () { frame = 0; if (!on) return; try { paint(); } finally { loop(); } }) : 0;
        }
        function paint() {
            if (!ctx || !ready()) return;
            var st = canvas.state(), v = st.view, w = st.width, h = st.height, s = v.scale, now = win.performance ? win.performance.now() : 0;
            var animated = model.platforms.length > 0 || ctl.settings.dockA, sig = [v.cx, v.cy, s, w, h, ctl.settings.hover && ctl.settings.hover.row, ctl.settings.hover && ctl.settings.hover.column, history.labels().undo, history.labels().redo, ctl.settings.rampStart ? 1 : 0].join(',');
            if (!animated && sig === lastSig && !dirtyModel()) return;
            lastSig = sig; modelSig = modelKey();
            if (over.width !== w || over.height !== h) { over.width = w; over.height = h; }
            ctx.clearRect(0, 0, w, h);
            function X(c) { return (c - v.cx) * s + w / 2; }
            function Y(r) { return (r - v.cy) * s + h / 2; }
            var r0 = Math.max(0, Math.floor(v.cy - h / 2 / s)), r1 = Math.min(model.rows - 1, Math.ceil(v.cy + h / 2 / s)), c0 = Math.max(0, Math.floor(v.cx - w / 2 / s)), c1 = Math.min(model.columns - 1, Math.ceil(v.cx + w / 2 / s)), r, c, hh, i, e;
            if (showHeights) {
                ctx.globalAlpha = 0.4;
                for (r = r0; r <= r1; r++) for (c = c0; c <= c1; c++) { hh = model.heights[r * model.columns + c]; ctx.fillStyle = E.heightColor(hh); ctx.fillRect(X(c), Y(r), s, s); }
                ctx.globalAlpha = 1;
            }
            ctx.fillStyle = 'rgba(58,70,84,0.7)';
            for (r = r0; r <= r1; r++) for (c = c0; c <= c1; c++) if (model.slate[r * model.columns + c]) { ctx.fillRect(X(c) + s * 0.15, Y(r) + s * 0.15, s * 0.7, s * 0.7); }
            if (showCliffs) {
                var edges = E.cliffEdges(model, E.CLIFF_STEP, { r0: r0, r1: r1, c0: c0, c1: c1 });
                ctx.lineWidth = Math.max(2, s * 0.14); ctx.strokeStyle = '#ff3b30'; ctx.lineCap = 'round'; ctx.beginPath();
                for (i = 0; i < edges.length; i++) {
                    e = edges[i];
                    if (e.side === 'E') { ctx.moveTo(X(e.column + 1), Y(e.row)); ctx.lineTo(X(e.column + 1), Y(e.row + 1)); } else { ctx.moveTo(X(e.column), Y(e.row + 1)); ctx.lineTo(X(e.column + 1), Y(e.row + 1)); }
                }
                ctx.stroke();
            }
            drawPlatforms(X, Y, s, now);
            drawPreview(X, Y, s, now);
        }
        var modelSig = '';
        function modelKey() { return history.labels().undo + '|' + history.labels().redo + '|' + model.platforms.length; }
        function dirtyModel() { return modelKey() !== modelSig; }
        function rect(X, Y, s, rc) { return [X(rc.c0), Y(rc.r0), (rc.c1 - rc.c0 + 1) * s, (rc.r1 - rc.r0 + 1) * s]; }
        function dotted(X, Y, s, p, color) {
            var a = E.deckRect(p, p.a), b = E.deckRect(p, p.b), ax = X((a.c0 + a.c1 + 1) / 2), ay = Y((a.r0 + a.r1 + 1) / 2), bx = X((b.c0 + b.c1 + 1) / 2), by = Y((b.r0 + b.r1 + 1) / 2);
            ctx.save(); ctx.setLineDash([2, 7]); ctx.lineWidth = 3; ctx.lineCap = 'round'; ctx.strokeStyle = color; ctx.beginPath(); ctx.moveTo(ax, ay); ctx.lineTo(bx, by); ctx.stroke(); ctx.restore();
            ctx.save(); ctx.setLineDash([5, 4]); ctx.lineWidth = 2; ctx.strokeStyle = color; ctx.strokeRect.apply(ctx, rect(X, Y, s, a)); ctx.strokeRect.apply(ctx, rect(X, Y, s, b)); ctx.restore();
            ctx.fillStyle = color; ctx.font = 'bold ' + Math.max(10, Math.round(s * 0.6)) + 'px sans-serif'; ctx.textBaseline = 'middle'; ctx.textAlign = 'center';
            ctx.fillText('A', ax, ay); ctx.fillText('B', bx, by);
        }
        function deck(X, Y, s, p, now, color, alpha) {
            var at = E.platformAt(p, now), rc = E.deckRect(p, { row: at.row, column: at.column });
            ctx.globalAlpha = alpha; ctx.fillStyle = color; ctx.fillRect.apply(ctx, rect(X, Y, s, rc)); ctx.globalAlpha = 1;
            ctx.lineWidth = 2; ctx.strokeStyle = '#1b1b1b'; ctx.strokeRect.apply(ctx, rect(X, Y, s, rc));
            if (p.food) { ctx.fillStyle = '#f2c230'; ctx.beginPath(); ctx.arc(X(at.column + (rc.c1 - rc.c0 + 1) / 2), Y(at.row + (rc.r1 - rc.r0 + 1) / 2), Math.max(3, s * 0.3), 0, Math.PI * 2); ctx.fill(); }
        }
        function drawPlatforms(X, Y, s, now) {
            var i, p, sel = ctl.settings.selected;
            for (i = 0; i < model.platforms.length; i++) {
                p = model.platforms[i];
                dotted(X, Y, s, p, p.id === sel ? '#f2c230' : '#ffffff');
                deck(X, Y, s, p, now, p.id === sel ? '#f2c230' : '#d9b36c', 0.85);
            }
        }
        function drawPreview(X, Y, s, now) {
            var pv = ctl.preview(), i, c, p;
            if (pv.kind === 'height' || pv.kind === 'ramp') {
                for (i = 0; i < pv.cells.length; i++) {
                    c = pv.cells[i];
                    ctx.globalAlpha = 0.6; ctx.fillStyle = pv.valid ? E.heightColor(c.height) : '#ff3b30'; ctx.fillRect(X(c.column), Y(c.row), s, s); ctx.globalAlpha = 1;
                    ctx.strokeStyle = pv.valid ? '#ffffff' : '#ff3b30'; ctx.lineWidth = 1; ctx.strokeRect(X(c.column) + 0.5, Y(c.row) + 0.5, s - 1, s - 1);
                }
                c = ctl.settings.rampStart;
                if (c) { ctx.lineWidth = 3; ctx.strokeStyle = '#f2c230'; ctx.strokeRect(X(c.column), Y(c.row), s, s); }
            } else if (pv.kind === 'platform' && ctl.settings.dockA) {
                p = pv.platform;
                if (p) { dotted(X, Y, s, p, pv.valid ? '#7dff9a' : '#ff3b30'); deck(X, Y, s, p, now, pv.valid ? '#7dff9a' : '#ff3b30', 0.55); }
            }
            if (ui.msg) { var t = note || pv.message || ''; if (ui.msg.textContent !== t) { ui.msg.textContent = t; ui.msg.className = 'elevmsg' + (pv.valid === false ? ' bad' : ''); } }
        }

        return { setMap: setMap, setOn: setOn, isOn: function () { return on; }, controller: function () { return ctl; }, model: function () { return model; }, paint: paint };
    }

    return { create: create };
});
