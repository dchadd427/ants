/* ==========================================================================
   Ants & Uncles — Web Player Viewport, DPR/Resolution Scaling, Fullscreen,
   Pointer Lock, Edge Scroll, Touch & Mobile Chat Keyboard
   Public script (export/allowlist.txt). Loaded right after player_boot.js.
   ========================================================================== */

var stageElement = document.getElementById('game-stage');
var boxElement = document.getElementById('game-container');
var viewportElement = document.querySelector('main.player-viewport');
var pageBoxKey = '';
var pageDispatching = false;
var pageFullscreen = false;
var cachedCanvasRect = null;

function refreshCanvasRect() {
    if (!canvas) { cachedCanvasRect = null; return null; }
    var r = canvas.getBoundingClientRect();
    if (r && r.width > 0 && r.height > 0) cachedCanvasRect = r;
    return cachedCanvasRect || r;
}

function getCanvasRect() {
    if (canvas && typeof canvas.getBoundingClientRect === 'function') {
        var live = canvas.getBoundingClientRect();
        if (live && live.width > 0 && live.height > 0) {
            cachedCanvasRect = live;
            return live;
        }
    }
    if (!cachedCanvasRect || !(cachedCanvasRect.width > 0 && cachedCanvasRect.height > 0)) {
        return refreshCanvasRect();
    }
    return cachedCanvasRect;
}

function isRealFullscreen() {
    return !!(document.fullscreenElement || document.webkitFullscreenElement || document.mozFullScreenElement);
}

function isStageFullscreen() {
    var el = document.fullscreenElement || document.webkitFullscreenElement || document.mozFullScreenElement;
    return el === stageElement;
}

function isFullscreen() {
    return isRealFullscreen() || pageFullscreen;
}

function isOverlayModalOpen() {
    if (document.getElementById('game-menu')) return true;
    var lm = document.getElementById('leave-modal');
    if (lm && !lm.hidden) return true;
    var ns = document.getElementById('name-step');
    if (ns && !ns.hidden) return true;
    var rm = document.getElementById('rm');
    if (rm && !rm.hidden) return true;
    return false;
}

function isInCountdown() {
    try {
        return isReadyToPlay && typeof Module !== 'undefined' && Module && typeof Module._ants_probe === 'function' && Module._ants_probe(60) >= 0;
    } catch (e) {
        return false;
    }
}

// Render scale, DPR, and aspect-matched Web Render Resolution ("auto" by default, or height tier "720p".."2160p")
var ANTS_WEB_RES_KEY = 'ants.web_res.v1';
var ANTS_WEB_RES_DEFAULT = (typeof AntsShapes !== 'undefined' && AntsShapes.DEFAULT_WEB_RESOLUTION) ? AntsShapes.DEFAULT_WEB_RESOLUTION : 'auto';
var webRenderScale = 1.0;
var webMaxPixels = 0;         // 0 = uncapped native physical pixels
var webMaxDpr = 2.0;
var webRenderScaleSet = false;
var lastAppliedW = 0;
var lastAppliedH = 0;
var lastAppliedResW = -1;
var lastAppliedResH = -1;
var lastTargetBacking = { w: 0, h: 0, capped: false };
var lastAutoBacking = { w: 0, h: 0, capped: false };
var webResWatchers = [];

function parseWebResolution(raw) {
    if (typeof raw !== 'string') return '';
    var s = raw.trim().toLowerCase().replace(',', 'x');
    if (!s) return '';
    var valid = (s === 'auto' || s === 'native' || s === '4k' ||
        s === '720p' || s === '900p' || s === '1080p' || s === '1440p' || s === '2160p');
    if (!valid) {
        var m = /^(\d{3,5})\s*[x\u00d7]\s*(\d{3,5})$/.exec(s);
        if (!m) return '';
        var w = parseInt(m[1], 10), h = parseInt(m[2], 10);
        if (w < 640 || h < 480 || w > 100000 || h > 100000) return '';
        if (typeof AntsShapes === 'undefined' || typeof AntsShapes.normalizeWebResolution !== 'function') {
            return w + 'x' + h;
        }
    }
    if (typeof AntsShapes !== 'undefined' && typeof AntsShapes.normalizeWebResolution === 'function') {
        return AntsShapes.normalizeWebResolution(s);
    }
    return s === 'native' ? 'auto' : (s === '4k' ? '2160p' : s);
}

function normalizeWebResolution(raw) {
    if (typeof AntsShapes !== 'undefined' && typeof AntsShapes.normalizeWebResolution === 'function') {
        return AntsShapes.normalizeWebResolution(raw);
    }
    return parseWebResolution(raw) || ANTS_WEB_RES_DEFAULT;
}

function notifyWebResWatchers() {
    webResWatchers.slice().forEach(function (fn) { try { fn(); } catch (e) {} });
}

var webResolution = (function () {
    var fromIni = typeof antsReadIniSetting === 'function' ? parseWebResolution(antsReadIniSetting('web_resolution')) : '';
    if (fromIni) {
        try { window.localStorage.setItem(ANTS_WEB_RES_KEY, fromIni); } catch (e) {}
        return fromIni;
    }
    var stored = '';
    try { stored = window.localStorage.getItem(ANTS_WEB_RES_KEY) || ''; } catch (e) {}
    return normalizeWebResolution(stored);
})();

window.antsGetWebResolution = function () {
    return webResolution;
};

window.antsOnWebResolution = function (fn) {
    if (typeof fn !== 'function') return function () {};
    webResWatchers.push(fn);
    return function () { var at = webResWatchers.indexOf(fn); if (at !== -1) webResWatchers.splice(at, 1); };
};

window.antsGetWebResolutionState = function () {
    var autoW = lastAutoBacking.w, autoH = lastAutoBacking.h, autoCapped = !!lastAutoBacking.capped;
    if (!(autoW > 0 && autoH > 0) && stageElement && typeof AntsShapes !== 'undefined' && typeof AntsShapes.webResolutionAutoSize === 'function') {
        var style = window.getComputedStyle(stageElement);
        var availW = stageElement.clientWidth - (parseFloat(style.paddingLeft) || 0) - (parseFloat(style.paddingRight) || 0);
        var availH = stageElement.clientHeight - (parseFloat(style.paddingTop) || 0) - (parseFloat(style.paddingBottom) || 0);
        if (availW > 0 && availH > 0) {
            var dpr = window.devicePixelRatio || 1;
            var fit = ANTS_PAGE.fitBox(availW, availH, dpr, ANTS_ASPECT);
            var est = AntsShapes.webResolutionAutoSize(fit.cssW, fit.cssH, dpr, ANTS_ASPECT, webRenderScale, webMaxPixels, webMaxDpr);
            autoW = est.w; autoH = est.h; autoCapped = !!est.capped;
        }
    }
    return {
        value: webResolution,
        aspect: ANTS_ASPECT,
        w: lastTargetBacking.w,
        h: lastTargetBacking.h,
        autoW: autoW,
        autoH: autoH,
        autoCapped: autoCapped,
        maxPixels: webMaxPixels,
        maxDpr: webMaxDpr,
        scaleSet: webRenderScaleSet
    };
};

window.antsDescribeWebResolution = function (val) {
    var id = normalizeWebResolution(val !== undefined ? val : webResolution);
    if (typeof AntsShapes === 'undefined') return id;
    if (id === 'auto') {
        var st = window.antsGetWebResolutionState();
        return AntsShapes.webResolutionAutoLabel(window, ANTS_ASPECT, (st.autoW > 0 && st.autoH > 0) ? { w: st.autoW, h: st.autoH } : null);
    }
    return AntsShapes.webResolutionLabel(id, ANTS_ASPECT) || id;
};

window.antsPickWebResolution = function (id, persist) {
    var next = normalizeWebResolution(id);
    webResolution = next;
    if (persist !== false) {
        try { window.localStorage.setItem(ANTS_WEB_RES_KEY, next); } catch (e) {}
        if (typeof antsWriteIniSetting === 'function') antsWriteIniSetting('web_resolution', next);
    }
    layoutBox(true);
    notifyWebResWatchers();
};

window.antsSetRenderScale = function (scale, maxPixels, maxDpr) {
    var n = Number(scale);
    if (!isFinite(n)) n = 1.0;
    n = Math.max(0.5, Math.min(1.0, n));
    var mp = webMaxPixels;
    if (arguments.length >= 2 && maxPixels !== undefined && maxPixels !== null) {
        var parsedMp = Number(maxPixels);
        if (isFinite(parsedMp)) {
            mp = parsedMp <= 0 ? 0 : Math.max(640 * 360, Math.min(7680 * 4320, Math.round(parsedMp)));
        }
    }
    var md = webMaxDpr;
    if (arguments.length >= 3 && maxDpr !== undefined && maxDpr !== null) {
        var parsedDpr = Number(maxDpr);
        if (isFinite(parsedDpr) && parsedDpr > 0) md = Math.max(1.0, Math.min(3.0, parsedDpr));
    }
    var wasSet = webRenderScaleSet;
    webRenderScaleSet = true;
    if (Math.abs(n - webRenderScale) < 1e-4 && mp === webMaxPixels && Math.abs(md - webMaxDpr) < 1e-4) {
        if (!wasSet) notifyWebResWatchers();
        return;
    }
    webRenderScale = n;
    webMaxPixels = mp;
    webMaxDpr = md;
    layoutBox(true);
    notifyWebResWatchers();
};

// True 1:1 native canvas backing: always round(box_css * DPR) so the browser never bilinear-upscales
// or downscales the WebGL2 canvas. Quality tier and Render Resolution control only the internal 3D scene_fbo_.
function computeTargetBackingSize(fitCssW, fitCssH, dpr) {
    var realDpr = (dpr > 0 && isFinite(dpr)) ? dpr : 1;
    return { w: Math.max(1, Math.round(fitCssW * realDpr)), h: Math.max(1, Math.round(fitCssH * realDpr)), capped: false };
}

function computeWeb3DRenderResolutionTarget() {
    if (webResolution !== 'auto' && typeof AntsShapes !== 'undefined' && typeof AntsShapes.webResolutionSize === 'function') {
        var fixed = AntsShapes.webResolutionSize(webResolution, ANTS_ASPECT);
        if (fixed && fixed.w > 0 && fixed.h > 0) return { w: fixed.w, h: fixed.h };
    }
    return { w: 0, h: 0 };
}

function layoutBox(force) {
    if (!stageElement || !boxElement) return;
    var style = window.getComputedStyle(stageElement);
    var availW = stageElement.clientWidth - (parseFloat(style.paddingLeft) || 0) - (parseFloat(style.paddingRight) || 0);
    var availH = stageElement.clientHeight - (parseFloat(style.paddingTop) || 0) - (parseFloat(style.paddingBottom) || 0);
    if (!(availW > 0 && availH > 0)) return;
    var dpr = window.devicePixelRatio || 1;
    // Keep the viewer's Picture preference intact while the controls are tucked away.
    var fit = document.body.classList.contains('replay-clear')
        ? { cssW: availW, cssH: availH, bw: Math.round(availW * dpr), bh: Math.round(availH * dpr) }
        : ANTS_PAGE.fitBox(availW, availH, dpr, ANTS_ASPECT);
    var autoTarget = (typeof AntsShapes !== 'undefined' && typeof AntsShapes.webResolutionAutoSize === 'function')
        ? AntsShapes.webResolutionAutoSize(fit.cssW, fit.cssH, dpr, ANTS_ASPECT, webRenderScale, webMaxPixels, webMaxDpr)
        : { w: fit.bw, h: fit.bh, capped: false };
    var prevAutoW = lastAutoBacking.w, prevAutoH = lastAutoBacking.h, prevAutoCapped = lastAutoBacking.capped;
    lastAutoBacking = autoTarget;
    var target = computeTargetBackingSize(fit.cssW, fit.cssH, dpr);
    lastTargetBacking = target;
    var renderRes = computeWeb3DRenderResolutionTarget();
    var key = fit.bw + 'x' + fit.bh + '@' + dpr + ':' + target.w + 'x' + target.h + ':' + webResolution + ':' + renderRes.w + 'x' + renderRes.h;
    var cssW = fit.cssW + 'px';
    var cssH = fit.cssH + 'px';
    if (boxElement.style.width !== cssW) boxElement.style.width = cssW;
    if (boxElement.style.height !== cssH) boxElement.style.height = cssH;
    var told = false;
    if (force || key !== pageBoxKey) {
        pageBoxKey = key;
        pageDispatching = true;
        try { window.dispatchEvent(new Event('resize')); } finally { pageDispatching = false; }
        told = true;
    }
    if (typeof canvas !== 'undefined' && canvas) {
        var scaledW = target.w, scaledH = target.h;
        if (isReadyToPlay && typeof Module !== 'undefined' && Module && typeof Module._ants_apply_canvas_size === 'function') {
            if (force || scaledW !== lastAppliedW || scaledH !== lastAppliedH || canvas.width !== scaledW || canvas.height !== scaledH) {
                lastAppliedW = scaledW;
                lastAppliedH = scaledH;
                Module._ants_apply_canvas_size(scaledW, scaledH);
            }
            if (typeof Module._ants_set_web_render_resolution === 'function') {
                if (force || renderRes.w !== lastAppliedResW || renderRes.h !== lastAppliedResH) {
                    lastAppliedResW = renderRes.w;
                    lastAppliedResH = renderRes.h;
                    Module._ants_set_web_render_resolution(renderRes.w, renderRes.h);
                }
            }
            if (canvas.style) {
                if (canvas.style.width) canvas.style.width = '';
                if (canvas.style.height) canvas.style.height = '';
            }
        } else {
            if (canvas.width !== scaledW) canvas.width = scaledW;
            if (canvas.height !== scaledH) canvas.height = scaledH;
        }
    }
    snapBox();
    refreshCanvasRect();
    if (told) keepLockedCursor();
    if (prevAutoW !== autoTarget.w || prevAutoH !== autoTarget.h || prevAutoCapped !== autoTarget.capped) {
        notifyWebResWatchers();
    }
}

function snapBox() {
    if (!boxElement) return;
    boxElement.style.left = '0px';
    boxElement.style.top = '0px';
    var r = boxElement.getBoundingClientRect();
    var dx = ANTS_PAGE.snapOffset(r.left, r.width);
    var dy = ANTS_PAGE.snapOffset(r.top, r.height);
    if (dx) boxElement.style.left = dx + 'px';
    if (dy) boxElement.style.top = dy + 'px';
}

var snapPending = false;
window.addEventListener('scroll', function () {
    if (snapPending) return;
    snapPending = true;
    window.requestAnimationFrame(function () { snapPending = false; snapBox(); refreshCanvasRect(); });
}, { passive: true });

var antsTouchKeys = null;
var antsTouchTools = null;
function relayout(force) {
    if (typeof antsTouchTools !== 'undefined' && antsTouchTools) antsTouchTools.refresh(true);
    if (window.antsReplayPlaceBar) window.antsReplayPlaceBar();
    if (antsTouchKeys) antsTouchKeys.refresh(true);
    var strip = document.getElementById('rematch');
    if (strip && document.body && document.body.classList) {
        document.body.classList.toggle('strip-shown', !strip.hidden && !ANTS_REPLAY_MODE);
    }
    layoutBox(force);
}
window.antsRelayout = relayout;

var relayoutRaf = 0;
var relayoutForce = false;
function scheduleRelayout(force) {
    if (force) relayoutForce = true;
    if (relayoutRaf) return;
    var raf = window.requestAnimationFrame;
    if (typeof raf === 'function') {
        relayoutRaf = raf(function () {
            var f = relayoutForce;
            relayoutRaf = 0;
            relayoutForce = false;
            relayout(f);
        });
    } else {
        var fNow = relayoutForce;
        relayoutForce = false;
        relayout(fNow);
    }
}

window.addEventListener('resize', function () { if (!pageDispatching) scheduleRelayout(true); });
if (window.ResizeObserver) {
    var observer = new ResizeObserver(function () { scheduleRelayout(false); });
    if (viewportElement) observer.observe(viewportElement);
    if (stageElement) observer.observe(stageElement);
    var headerEl = document.querySelector('header');
    if (headerEl) observer.observe(headerEl);
    var rematchEl = document.getElementById('rematch');
    if (rematchEl) observer.observe(rematchEl);
    var rbarEl = document.getElementById('rbar');
    if (rbarEl) observer.observe(rbarEl);
}

var lastWatchedDpr = window.devicePixelRatio || 1;
(function watchDeviceRatio() {
    if (!window.matchMedia) return;
    var query = window.matchMedia('(resolution: ' + (window.devicePixelRatio || 1) + 'dppx)');
    var again = function () {
        var now = window.devicePixelRatio || 1;
        if (now !== lastWatchedDpr) { lastWatchedDpr = now; relayout(true); }
        watchDeviceRatio();
    };
    if (query.addEventListener) query.addEventListener('change', again, { once: true });
    else if (query.addListener) query.addListener(again);
})();

(function pollDeviceRatio() {
    setInterval(function () {
        var now = window.devicePixelRatio || 1;
        if (now !== lastWatchedDpr) { lastWatchedDpr = now; relayout(true); }
    }, 500);
})();

relayout(true);
document.addEventListener('visibilitychange', function () {
    if (document.hidden) { marginLast = null; handLeaveToGame(); }
    else relayout(true);
});
document.addEventListener('DOMContentLoaded', function () { relayout(true); });
window.addEventListener('load', function () { relayout(true); });

// Fullscreen: native Fullscreen API on #game-stage; iOS-only pseudo-fullscreen fallback
function updateFullscreenButton() {
    var btn = document.getElementById('fullscreen-btn');
    if (btn) {
        var on = isFullscreen();
        btn.classList.toggle('active', on);
        btn.setAttribute('aria-pressed', on ? 'true' : 'false');
        btn.title = on ? 'Exit Fullscreen' : 'Enter Fullscreen';
    }
    if (typeof window !== 'undefined' && typeof window.antsSyncMobileChatUi === 'function') {
        window.antsSyncMobileChatUi();
    }
}

function setPageFullscreen(on) {
    if (on && isRealFullscreen()) return;
    pageFullscreen = !!on;
    if (stageElement) stageElement.classList.toggle('pseudo-fullscreen', pageFullscreen);
    if (document.body) document.body.classList.toggle('pseudo-fullscreen', pageFullscreen);
    updateFullscreenButton();
    if (!pageFullscreen) {
        window.scrollTo(0, 0);
        fullscreenEnded();
    }
    relayout(true);
    setTimeout(function () { relayout(true); }, 150);
}

function canUseNativeFullscreen() {
    var enabled = document.fullscreenEnabled !== undefined ? document.fullscreenEnabled : (document.webkitFullscreenEnabled !== undefined ? document.webkitFullscreenEnabled : document.mozFullScreenEnabled);
    if (enabled === false) return false;
    return !!(stageElement && (stageElement.requestFullscreen || stageElement.webkitRequestFullscreen || stageElement.mozRequestFullScreen));
}

var isSafariBrowser = (function () {
    try {
        var ua = (typeof navigator !== 'undefined' && navigator.userAgent) ? navigator.userAgent : '';
        return /safari/i.test(ua) && !/chrome|crios|chromium|android|edg|fxios|firefox/i.test(ua);
    } catch (e) {
        return false;
    }
})();

function enterFullscreen() {
    if (!stageElement) return;
    var request = stageElement.requestFullscreen || stageElement.webkitRequestFullscreen || stageElement.mozRequestFullScreen;
    if (!canUseNativeFullscreen() || !request) {
        setPageFullscreen(true);
        return;
    }
    var result;
    try {
        result = request.call(stageElement);
    } catch (e) {
        if (document.fullscreenEnabled === false) setPageFullscreen(true);
        else releaseLock();
        return;
    }
    if (result && result.catch) {
        result.catch(function () {
            releaseLock();
            if (document.fullscreenEnabled === false && !isRealFullscreen()) setPageFullscreen(true);
        });
    }
    if (screen.orientation && screen.orientation.lock) {
        screen.orientation.lock('landscape').catch(function () {});
    }
    // Safari/WebKit breaks pointer lock if requested simultaneously with requestFullscreen (WebKit bug #272136);
    // fullscreenchange (or the next canvas click) acquires pointer lock cleanly after fullscreen settles.
    if (!isSafariBrowser) requestLock(null);
}

function leaveFullscreen() {
    if (pageFullscreen) { setPageFullscreen(false); return; }
    if (document.exitFullscreen) document.exitFullscreen().catch(function () {});
    else if (document.webkitExitFullscreen) document.webkitExitFullscreen();
    else if (document.mozCancelFullScreen) document.mozCancelFullScreen();
}

(function () {
    var fsBtn = document.getElementById('fullscreen-btn');
    if (fsBtn) fsBtn.addEventListener('click', function () { if (isFullscreen()) leaveFullscreen(); else enterFullscreen(); });
    var pseudoExit = document.getElementById('pseudo-exit');
    if (pseudoExit) pseudoExit.addEventListener('click', leaveFullscreen);
})();

// Escape exits iOS/pseudo-fullscreen when no overlay modal is consuming it
window.addEventListener('keydown', function (e) {
    if (e.key !== 'Escape' || !pageFullscreen || isOverlayModalOpen()) return;
    e.preventDefault();
    e.stopImmediatePropagation();
    leaveFullscreen();
}, true);

// Pointer in fullscreen bars, windowed edge margin, and pointer lock
var edgeForwarded = false;
var edgeLast = { x: 0, y: 0 };
var lastCanvasPixel = null;
var handingOver = false;
var lockCursor = null;
var lockStartAt = null;
var lockHeldOnce = false;
var lockRefused = false;
var quietAfterRelease = null;
var focusPrimed = false;
var lockedButtonsMask = 0;
var lockAcquiredAt = 0;
var lockLastMoveAt = 0;
var lockCalmCount = 0;
var lockLastDropAt = 0;
var lockLastDropDx = 0;
var lockLastDropDy = 0;

function buttonBit(button) {
    return button === 0 ? 1 : (button === 1 ? 4 : (button === 2 ? 2 : (button === 3 ? 8 : (button === 4 ? 16 : 0))));
}

function eventNowMs(e) {
    if (e && typeof e.timeStamp === 'number' && isFinite(e.timeStamp) && e.timeStamp > 0) return e.timeStamp;
    if (typeof performance !== 'undefined' && performance && typeof performance.now === 'function') return performance.now();
    return Date.now();
}

function safeLeavePixel(preferred) {
    if (preferred && isFinite(preferred.x) && isFinite(preferred.y)) return preferred;
    if (lockCursor && isFinite(lockCursor.x) && isFinite(lockCursor.y)) return { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) };
    if (lastCanvasPixel && isFinite(lastCanvasPixel.x) && isFinite(lastCanvasPixel.y)) return lastCanvasPixel;
    var rect = getCanvasRect();
    if (rect && rect.width > 0 && rect.height > 0) return { x: Math.floor(rect.width / 2), y: Math.floor(rect.height / 2) };
    return edgeLast;
}

function releaseHeldLockedButtons(preferredPixel) {
    if (!lockedButtonsMask || !isReadyToPlay || !canvas) { lockedButtonsMask = 0; return; }
    var mask = lockedButtonsMask;
    lockedButtonsMask = 0;
    var rect = getCanvasRect();
    if (!rect) return;
    var at = ANTS_PAGE.clientFor(rect.left, rect.top, safeLeavePixel(preferredPixel));
    var btns = [0, 2, 1, 3, 4];
    handingOver = true;
    try {
        for (var i = 0; i < btns.length; i++) {
            var b = btns[i], bit = buttonBit(b);
            if (!(mask & bit)) continue;
            mask &= ~bit;
            var evInit = { bubbles: true, cancelable: false, view: window, detail: 0, clientX: at.clientX, clientY: at.clientY, button: b, buttons: mask };
            var pev = makeMousePointerEvent('pointerup', evInit, at.clientX, at.clientY);
            if (pev) canvas.dispatchEvent(pev);
            canvas.dispatchEvent(pinClientCoords(new MouseEvent('mouseup', evInit), at.clientX, at.clientY));
        }
    } finally {
        handingOver = false;
    }
}

function readMovementDelta(ev) {
    if (!ev) return { dx: 0, dy: 0 };
    var dx = typeof ev.movementX === 'number' ? ev.movementX : (typeof ev.mozMovementX === 'number' ? ev.mozMovementX : (typeof ev.webkitMovementX === 'number' ? ev.webkitMovementX : 0));
    var dy = typeof ev.movementY === 'number' ? ev.movementY : (typeof ev.mozMovementY === 'number' ? ev.mozMovementY : (typeof ev.webkitMovementY === 'number' ? ev.webkitMovementY : 0));
    return { dx: isFinite(dx) ? dx : 0, dy: isFinite(dy) ? dy : 0 };
}

function coalescedLockedSamples(e, outerDx, outerDy) {
    if (!e || typeof e.getCoalescedEvents !== 'function') return null;
    var list = null;
    try { list = e.getCoalescedEvents(); } catch (err) { return null; }
    if (!list || !list.length) return null;
    var samples = [];
    var hasNonZero = false;
    var sumX = 0, sumY = 0;
    for (var i = 0; i < list.length; i++) {
        var sub = list[i];
        var d = readMovementDelta(sub);
        if (d.dx !== 0 || d.dy !== 0) hasNonZero = true;
        sumX += d.dx;
        sumY += d.dy;
        samples.push({ ev: sub, dx: d.dx, dy: d.dy });
    }
    if (!hasNonZero && (outerDx !== 0 || outerDy !== 0)) return null;
    var tol = Math.max(4, samples.length * 2);
    if (Math.abs(sumX - outerDx) > tol || Math.abs(sumY - outerDy) > tol) return null;
    return samples;
}

function isLockedMoveSpike(e, dx, dy, rect, now, sampleCount) {
    var adx = Math.abs(dx), ady = Math.abs(dy), mag = Math.max(adx, ady);
    if (!(mag > 0)) return false;
    var w = rect && rect.width > 0 ? rect.width : 960;
    var h = rect && rect.height > 0 ? rect.height : 540;
    if (adx > Math.max(w * 1.15, 1800) || ady > Math.max(h * 1.15, 1200)) return true;
    var cx = e && typeof e.clientX === 'number' && isFinite(e.clientX) ? e.clientX : NaN;
    var cy = e && typeof e.clientY === 'number' && isFinite(e.clientY) ? e.clientY : NaN;
    var warpToOrigin = isFinite(cx) && isFinite(cy) && Math.abs(dx + cx) <= 2 && Math.abs(dy + cy) <= 2;
    var sinceLock = lockAcquiredAt > 0 ? (now - lockAcquiredAt) : 1000;
    var settleLimit = Math.min(Math.max(Math.min(w, h) * 0.45, 280), 420);
    if (sinceLock >= 0 && sinceLock < 350 && (mag > settleLimit || (warpToOrigin && mag >= 64))) return true;
    if (warpToOrigin && mag >= 120 && Math.abs(cx) >= 16 && Math.abs(cy) >= 16) return true;
    var spikeLimit = Math.min(Math.max(Math.min(w, h) * 0.45, 320), 420);
    var sinceDrop = lockLastDropAt > 0 ? (now - lockLastDropAt) : 1000;
    var pairedOpposite = sinceDrop >= 0 && sinceDrop <= 80 &&
        ((dx * lockLastDropDx < 0 && adx >= 200) || (dy * lockLastDropDy < 0 && ady >= 200));
    if (pairedOpposite) return true;
    if ((sampleCount || 0) >= 2 && mag >= spikeLimit) return true;
    var sameDirContinue = sinceDrop >= 0 && sinceDrop <= 80 &&
        ((dx * lockLastDropDx > 0 && adx >= 160) || (dy * lockLastDropDy > 0 && ady >= 160));
    var dt = lockLastMoveAt > 0 ? (now - lockLastMoveAt) : 1000;
    var isCalmOutlier = dt >= 0 && dt < 100 && lockCalmCount >= 3 && mag >= spikeLimit;
    var isIdleWakeSpike = dt >= 100 && mag >= spikeLimit;
    if ((isCalmOutlier || isIdleWakeSpike) && !sameDirContinue) return true;
    return false;
}

function isLocked() {
    return (document.pointerLockElement || document.webkitPointerLockElement || document.mozPointerLockElement) === canvas;
}

// Firefox (Gecko Event::GetClientCoords) overrides MouseEvent/WheelEvent/PointerEvent .clientX/.clientY
// with the frozen pointer-lock anchor even on synthetic events while document.pointerLockElement is active.
// Shadowing clientX/clientY with own data properties preserves the synthetic locked cursor coordinates.
function pinClientCoords(ev, clientX, clientY) {
    if (!ev) return ev;
    if (isLocked() || ev.clientX !== clientX || ev.clientY !== clientY) {
        try {
            Object.defineProperty(ev, 'clientX', { value: clientX, enumerable: true, configurable: true });
            Object.defineProperty(ev, 'clientY', { value: clientY, enumerable: true, configurable: true });
        } catch (err) {}
    }
    return ev;
}

function makeMousePointerEvent(type, init, clientX, clientY) {
    var PEv = (typeof window !== 'undefined' && window && typeof window.PointerEvent === 'function') ? window.PointerEvent : (typeof PointerEvent === 'function' ? PointerEvent : null);
    if (!PEv) return null;
    var mx = typeof init.movementX === 'number' ? init.movementX : 0, my = typeof init.movementY === 'number' ? init.movementY : 0;
    var ev = new PEv(type, {
        bubbles: !!init.bubbles, cancelable: !!init.cancelable, view: window, detail: init.detail || 0,
        clientX: clientX, clientY: clientY, movementX: mx, movementY: my,
        button: typeof init.button === 'number' ? init.button : -1, buttons: init.buttons || 0,
        pointerId: 1, pointerType: 'mouse', isPrimary: true,
        ctrlKey: !!init.ctrlKey, shiftKey: !!init.shiftKey, altKey: !!init.altKey, metaKey: !!init.metaKey
    });
    pinClientCoords(ev, clientX, clientY);
    if (ev.movementX !== mx || ev.movementY !== my) {
        try {
            Object.defineProperty(ev, 'movementX', { value: mx, enumerable: true, configurable: true });
            Object.defineProperty(ev, 'movementY', { value: my, enumerable: true, configurable: true });
        } catch (err) {}
    }
    return ev;
}

function handToGame(type, pixel, buttons, moveDx, moveDy) {
    if (!isReadyToPlay || !canvas) return;
    var rect = getCanvasRect();
    if (!rect) return;
    var at = ANTS_PAGE.clientFor(rect.left, rect.top, pixel);
    var send = function (kind, dx, dy) {
        var isMove = kind === 'mousemove';
        var ptrKind = isMove ? 'pointermove' : (kind === 'mouseleave' ? 'pointerleave' : '');
        var pev = ptrKind ? makeMousePointerEvent(ptrKind, { bubbles: isMove, cancelable: false, movementX: dx || 0, movementY: dy || 0, button: -1, buttons: buttons || 0 }, at.clientX, at.clientY) : null;
        if (pev) canvas.dispatchEvent(pev);
        canvas.dispatchEvent(pinClientCoords(
            new MouseEvent(kind, { bubbles: isMove, cancelable: false, view: window, clientX: at.clientX, clientY: at.clientY, buttons: buttons || 0 }),
            at.clientX, at.clientY
        ));
    };
    handingOver = true;
    try {
        if (type === 'mousemove' && !focusPrimed) { focusPrimed = true; send('mouseleave', 0, 0); }
        send(type, moveDx, moveDy);
    } finally {
        handingOver = false;
    }
}

function handLeaveToGame(preferredPixel) {
    edgeForwarded = false;
    handToGame('mouseleave', safeLeavePixel(preferredPixel), 0);
}

window.addEventListener('pointermove', function (e) {
    if (handingOver || e.pointerType === 'touch' || isLocked() || !isFullscreen()) return;
    if (isOverlayModalOpen()) { if (edgeForwarded) handLeaveToGame(); return; }
    if (typeof window !== 'undefined' && window && typeof window.antsReplayEdgeGuarded === 'function' && window.antsReplayEdgeGuarded()) { if (edgeForwarded) handLeaveToGame(); return; }
    if (!stageElement.contains(e.target) || boxElement.contains(e.target)) return;
    if (ANTS_PAGE.overTouchKeys(e.target) || ANTS_PAGE.overControl(e.target)) {
        if (edgeForwarded) handLeaveToGame();
        return;
    }
    if (quietAfterRelease) {
        if (quietAfterRelease.x === undefined) { quietAfterRelease = { x: e.clientX, y: e.clientY }; return; }
        if (Math.abs(e.clientX - quietAfterRelease.x) < 1 && Math.abs(e.clientY - quietAfterRelease.y) < 1) return;
        quietAfterRelease = null;
    }
    var rect = getCanvasRect();
    if (!rect) return;
    edgeLast = ANTS_PAGE.edgePixel(rect.left, rect.top, rect.width, rect.height, e.clientX, e.clientY);
    handToGame('mousemove', edgeLast, e.buttons);
    edgeForwarded = true;
}, true);

if (canvas) {
    canvas.addEventListener('pointermove', function (e) {
        if (!e.isTrusted || e.pointerType === 'touch') return;
        edgeForwarded = false;
        if (!isLocked()) {
            var r = getCanvasRect();
            if (r) lastCanvasPixel = ANTS_PAGE.edgePixel(r.left, r.top, r.width, r.height, e.clientX, e.clientY);
        }
    }, true);
    canvas.addEventListener('mousemove', function (e) {
        if (!e.isTrusted) return;
        edgeForwarded = false;
        if (!isLocked()) {
            var r = getCanvasRect();
            if (r) lastCanvasPixel = ANTS_PAGE.edgePixel(r.left, r.top, r.width, r.height, e.clientX, e.clientY);
        }
    }, true);
}

function suppressFullscreenCanvasPointerLeave(e) {
    if (handingOver || e.pointerType === 'touch' || e.target !== canvas || !isFullscreen()) return;
    if (isLocked() || (e.relatedTarget && stageElement.contains(e.relatedTarget))) {
        e.stopPropagation();
        if (!isLocked()) edgeForwarded = true;
    }
}

window.addEventListener('mouseleave', function (e) {
    if (handingOver || e.target !== canvas || !isFullscreen()) return;
    if (isLocked() || (e.relatedTarget && stageElement.contains(e.relatedTarget))) {
        e.stopPropagation();
        if (!isLocked()) edgeForwarded = true;
    }
}, true);
window.addEventListener('pointerleave', suppressFullscreenCanvasPointerLeave, true);

if (stageElement) {
    stageElement.addEventListener('mouseleave', function () {
        if (isFullscreen() && edgeForwarded && !isLocked()) handLeaveToGame();
    });
    stageElement.addEventListener('pointerleave', function (e) {
        if (e && e.pointerType === 'touch') return;
        if (isFullscreen() && edgeForwarded && !isLocked()) handLeaveToGame();
    });
    stageElement.addEventListener('wheel', function (e) {
        var menu = document.getElementById('game-menu'), panel = menu && menu.querySelector('.gm-panel');
        var leaveModal = document.getElementById('leave-modal');
        if (leaveModal && !leaveModal.hidden && leaveModal.contains(e.target)) return;
        if (isFullscreen() && !boxElement.contains(e.target) && !(panel && panel.contains(e.target) && !e.ctrlKey)) e.preventDefault();
    }, { passive: false });
    stageElement.addEventListener('contextmenu', function (e) { if (isFullscreen()) e.preventDefault(); });
}

function fullscreenEnded() {
    if (pageFullscreen) {
        pageFullscreen = false;
        if (stageElement) stageElement.classList.remove('pseudo-fullscreen');
        if (document.body) document.body.classList.remove('pseudo-fullscreen');
    }
    releaseLock();
    lockKeys(false);
    quietAfterRelease = null;
    updateFullscreenButton();
    if (edgeForwarded) handLeaveToGame();
}

// Windowed edge-scroll margin
var ANTS_EDGE_MARGIN = 96;
var marginLast = null;

function primeFocusOverTheGame(e) {
    if (focusPrimed || !isReadyToPlay || !canvas) return;
    focusPrimed = true;
    handingOver = true;
    try {
        var pev = makeMousePointerEvent('pointerleave', { bubbles: false, cancelable: false, button: -1, buttons: 0 }, e.clientX, e.clientY);
        if (pev) canvas.dispatchEvent(pev);
        canvas.dispatchEvent(new MouseEvent('mouseleave', { bubbles: false, cancelable: false, view: window, clientX: e.clientX, clientY: e.clientY }));
    } finally {
        handingOver = false;
    }
}

function windowedPointer(x, y, target, buttons) {
    if (isOverlayModalOpen()) {
        if (edgeForwarded) handLeaveToGame();
        return;
    }
    if (typeof window !== 'undefined' && window && typeof window.antsReplayEdgeGuarded === 'function' && window.antsReplayEdgeGuarded()) {
        if (edgeForwarded) handLeaveToGame();
        return;
    }
    var rect = getCanvasRect();
    if (!rect) return;
    var pixel = ANTS_PAGE.overControl(target) ? null : ANTS_PAGE.marginPixel(rect.left, rect.top, rect.width, rect.height, x, y, ANTS_EDGE_MARGIN);
    if (pixel && isReadyToPlay) {
        edgeLast = pixel;
        handToGame('mousemove', pixel, buttons);
        edgeForwarded = true;
    } else if (edgeForwarded) {
        handLeaveToGame();
    }
}

window.addEventListener('pointermove', function (e) {
    if (handingOver || e.pointerType === 'touch' || isLocked() || isFullscreen()) return;
    if (isOverlayModalOpen()) { if (edgeForwarded) handLeaveToGame(); return; }
    marginLast = { x: e.clientX, y: e.clientY, buttons: e.buttons };
    if (e.target === canvas) { primeFocusOverTheGame(e); return; }
    windowedPointer(e.clientX, e.clientY, e.target, e.buttons);
}, true);

window.addEventListener('mouseleave', function (e) {
    if (handingOver || e.target !== canvas || !e.relatedTarget || isLocked() || isFullscreen()) return;
    var rect = getCanvasRect();
    if (rect && !ANTS_PAGE.overControl(e.relatedTarget) && ANTS_PAGE.marginPixel(rect.left, rect.top, rect.width, rect.height, e.clientX, e.clientY, ANTS_EDGE_MARGIN)) {
        e.stopPropagation();
        edgeForwarded = true;
    }
}, true);

function suppressMarginCanvasPointerLeave(e) {
    if (handingOver || e.pointerType === 'touch' || e.target !== canvas || !e.relatedTarget || isLocked() || isFullscreen()) return;
    var rect = getCanvasRect();
    if (rect && !ANTS_PAGE.overControl(e.relatedTarget) && ANTS_PAGE.marginPixel(rect.left, rect.top, rect.width, rect.height, e.clientX, e.clientY, ANTS_EDGE_MARGIN)) {
        e.stopPropagation();
        edgeForwarded = true;
    }
}
window.addEventListener('pointerleave', suppressMarginCanvasPointerLeave, true);

document.documentElement.addEventListener('mouseleave', function () {
    marginLast = null;
    if (!isFullscreen() && edgeForwarded) handLeaveToGame();
});
document.documentElement.addEventListener('pointerleave', function (e) {
    if (e && e.pointerType === 'touch') return;
    marginLast = null;
    if (!isFullscreen() && edgeForwarded) handLeaveToGame();
});
window.addEventListener('blur', function () {
    marginLast = null;
    releaseHeldLockedButtons(null);
    handLeaveToGame(null);
});
document.addEventListener('visibilitychange', function () {
    if (!document.hidden) return;
    marginLast = null;
    if (isLocked()) releaseLock();
    releaseHeldLockedButtons(null);
    handLeaveToGame(null);
});

function windowedAgain() {
    refreshCanvasRect();
    if (isFullscreen() || isLocked() || !edgeForwarded || !marginLast) return;
    windowedPointer(marginLast.x, marginLast.y, document.elementFromPoint(marginLast.x, marginLast.y), marginLast.buttons);
}
window.addEventListener('scroll', windowedAgain, { passive: true });
window.addEventListener('resize', windowedAgain);

// Pointer Lock & Keyboard Lock
// ANTS_LOCK_BEGIN
var ANTS_LOCK_KEY = 'ants.pointerlock';
var ANTS_POINTER_LOCK = true;
var antsLock = {
    available: function () { return !!(canvas && (canvas.requestPointerLock || canvas.webkitRequestPointerLock || canvas.mozRequestPointerLock)); },
    get: function () { return ANTS_POINTER_LOCK; },
    set: function (on) {
        ANTS_POINTER_LOCK = !!on;
        try { window.localStorage.setItem(ANTS_LOCK_KEY, ANTS_POINTER_LOCK ? 'on' : 'off'); } catch (e) {}
        if (!ANTS_POINTER_LOCK && typeof releaseLock === 'function') releaseLock();
    }
};
(function () {
    var stored = null;
    try { stored = window.localStorage.getItem(ANTS_LOCK_KEY); } catch (e) {}
    ANTS_POINTER_LOCK = ANTS_PAGE.lockSetting(stored);
})();
// ANTS_LOCK_END

var lastTouchAt = 0;
function noteTouchInput() { lastTouchAt = Date.now(); window.antsFinger = true; if (isLocked()) releaseLock(); }
function touchBlocksLock() {
    if (window.antsFinger || (lastTouchAt && Date.now() - lastTouchAt < 1000)) return true;
    return !!(window.matchMedia && window.matchMedia('(hover: none) and (pointer: coarse)').matches);
}
window.addEventListener('touchstart', function () { noteTouchInput(); }, { capture: true, passive: true });
window.addEventListener('pointerdown', function (e) {
    if (e && e.pointerType === 'touch') noteTouchInput();
    else if (e && e.pointerType === 'mouse' && (!lastTouchAt || Date.now() - lastTouchAt > 800)) window.antsFinger = false;
}, { capture: true, passive: true });

function requestLock(startAt) {
    var request = canvas && (canvas.requestPointerLock || canvas.webkitRequestPointerLock || canvas.mozRequestPointerLock);
    if (!ANTS_POINTER_LOCK || !request || pageFullscreen || isLocked() || window.antsFinger || isOverlayModalOpen()) return false;
    if (touchBlocksLock()) return false;
    if (typeof window !== 'undefined' && window && typeof window.antsReplayCameraLocked === 'function' && window.antsReplayCameraLocked()) return false;
    lockStartAt = startAt || null;
    try {
        var result = request.call(canvas);
        if (result && result.catch) result.catch(function () { lockRefused = true; lockStartAt = null; });
    } catch (e) {
        lockRefused = true; lockStartAt = null;
        return false;
    }
    return true;
}

function releaseLock() {
    lockStartAt = null;
    if (!isLocked()) return;
    var exit = document.exitPointerLock || document.webkitExitPointerLock || document.mozExitPointerLock;
    try { if (exit) exit.call(document); } catch (e) {}
}

function lockKeys(on) {
    var keyboard = navigator.keyboard;
    if (!keyboard || !keyboard.lock) return;
    try {
        if (on) keyboard.lock(['Escape']).catch(function () {});
        else keyboard.unlock();
    } catch (e) {}
}

function lockedCursorAt() {
    if (!isLocked() || !lockCursor) return null;
    var r = getCanvasRect();
    if (!r) return null;
    return { x: r.left + lockCursor.x, y: r.top + lockCursor.y, edge: lockCursor.x < 1 || lockCursor.y < 1 || lockCursor.x >= r.width - 1 || lockCursor.y >= r.height - 1 };
}

var barLock = window.AntsReplay ? window.AntsReplay.barPointer({
    doc: document, win: window, stage: stageElement, canvas: canvas,
    PointerEvent: window.PointerEvent, MouseEvent: window.MouseEvent,
    replayMode: function () { return ANTS_REPLAY_MODE; },
    handing: function () { return handingOver; },
    leave: function () { handLeaveToGame(null); },
    cursorAt: lockedCursorAt
}) : { mode: function () { return false; }, under: function () { return null; }, move: function () { return false; }, reset: function () {}, hideMark: function () {} };

function startLockedCursor(now) {
    var rect = getCanvasRect();
    if (!rect) return;
    if (!(lockAcquiredAt > 0)) lockAcquiredAt = (typeof now === 'number' && isFinite(now) && now > 0) ? now : eventNowMs(null);
    lockCursor = ANTS_PAGE.moveLocked(lockStartAt || ANTS_PAGE.lockStart(rect.width, rect.height), 0, 0, rect.width, rect.height);
    lockStartAt = null;
    edgeForwarded = false;
    lastCanvasPixel = { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) };
    handToGame('mousemove', lastCanvasPixel, 0);
}

var lockSize = null;
function keepLockedCursor() {
    if (!lockCursor || !isLocked()) { lockSize = null; return; }
    var rect = getCanvasRect();
    if (!rect) return;
    if (lockSize && lockSize.w > 0 && lockSize.h > 0 && (lockSize.w !== rect.width || lockSize.h !== rect.height)) {
        lockCursor = ANTS_PAGE.moveLocked({ x: lockCursor.x * rect.width / lockSize.w, y: lockCursor.y * rect.height / lockSize.h }, 0, 0, rect.width, rect.height);
    }
    lockSize = { w: rect.width, h: rect.height };
    lastCanvasPixel = { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) };
    if (!barLock.mode()) handToGame('mousemove', { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) }, 0);
}

// Listen on BOTH window and document in capture phase:
// - On window capture: stopPropagation() (not stopImmediatePropagation()) so peer window-capture listeners
//   (such as game_menu.js keepPointerFree and test spies) still fire while blocking downward propagation.
// - On document capture: stopImmediatePropagation() so in browsers where non-bubbling document events
//   bypass window capture (e.g. Firefox / Safari), Emscripten/SDL2's later document listener never sees
//   pointer lock and stays in absolute clientX/clientY mode driven by lockCursor.
var sawLockedPointerMove = false, sawLockedPointerDownButton = -1, sawLockedPointerUpButton = -1;
var swallowLockedCountdownMouseDown = false, barOwnsLockedPress = false;

function resetLockedPointerState() {
    sawLockedPointerMove = false; sawLockedPointerDownButton = -1; sawLockedPointerUpButton = -1;
    swallowLockedCountdownMouseDown = false; barOwnsLockedPress = false;
    lockLastMoveAt = 0; lockCalmCount = 0;
    lockLastDropAt = 0; lockLastDropDx = 0; lockLastDropDy = 0;
}

var lastLockChangeEvent = null;
function onPointerLockChange(e) {
    if (e.currentTarget === document && e.stopImmediatePropagation) e.stopImmediatePropagation();
    e.stopPropagation();
    if (e === lastLockChangeEvent) return;
    lastLockChangeEvent = e;
    resetLockedPointerState();
    if (window.antsReplayPlaceBar) window.antsReplayPlaceBar();
    if (isLocked()) {
        if (isOverlayModalOpen() || touchBlocksLock()) { releaseLock(); return; }
        lockHeldOnce = true;
        lockRefused = false;
        quietAfterRelease = null;
        lockAcquiredAt = eventNowMs(e);
        if (!lockCursor) startLockedCursor();
        keepLockedCursor();
    } else {
        var releaseAt = lockCursor ? { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) } : null;
        if (lockCursor) quietAfterRelease = {};
        lockAcquiredAt = 0;
        lockCursor = null; lockSize = null; barLock.reset();
        releaseHeldLockedButtons(releaseAt);
        handLeaveToGame(releaseAt);
    }
}

var lastLockErrorEvent = null;
function onPointerLockError(e) {
    if (e.currentTarget === document && e.stopImmediatePropagation) e.stopImmediatePropagation();
    e.stopPropagation();
    if (e === lastLockErrorEvent) return;
    lastLockErrorEvent = e;
    lockRefused = true;
    lockStartAt = null;
}

['pointerlockchange', 'webkitpointerlockchange', 'mozpointerlockchange'].forEach(function (name) {
    window.addEventListener(name, onPointerLockChange, true);
    document.addEventListener(name, onPointerLockChange, true);
});

['pointerlockerror', 'webkitpointerlockerror', 'mozpointerlockerror'].forEach(function (name) {
    window.addEventListener(name, onPointerLockError, true);
    document.addEventListener(name, onPointerLockError, true);
});

function lockedEventCoords() {
    var rect = getCanvasRect();
    if (!rect) return null;
    if (!lockCursor) startLockedCursor();
    if (!lockCursor) return null;
    return ANTS_PAGE.clientFor(rect.left, rect.top, { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) });
}

function stopLockedEvent(e) {
    if (e.currentTarget === document && e.stopImmediatePropagation) e.stopImmediatePropagation();
    e.stopPropagation();
}

function isLockedCursorOverReplayBar() {
    if (!ANTS_REPLAY_MODE) return false;
    if (barLock.mode()) return true;
    var at = typeof barLock.under === 'function' ? lockedCursorAt() : null;
    return !!(at && !at.edge && barLock.under(at.x, at.y));
}

function forwardLockedMouseEvent(e) {
    var isPtr = e.type === 'pointerdown' || e.type === 'pointerup';
    if ((isPtr && e.pointerType === 'touch') || handingOver || !e.isTrusted || !isLocked() || !isReadyToPlay || !canvas) return;
    if (e.type === 'pointerdown') {
        if (ANTS_REPLAY_MODE && isLockedCursorOverReplayBar()) { barOwnsLockedPress = true; stopLockedEvent(e); return; }
        barOwnsLockedPress = false;
    } else if (e.type === 'pointerup') {
        if (ANTS_REPLAY_MODE && barOwnsLockedPress) { barOwnsLockedPress = false; stopLockedEvent(e); return; }
    } else if (ANTS_REPLAY_MODE && (e.defaultPrevented || (e.type !== 'mouseup' && barLock.mode()))) {
        return;
    }
    if (e.type === 'mousedown' && swallowLockedCountdownMouseDown) {
        swallowLockedCountdownMouseDown = false; stopLockedEvent(e); e.preventDefault(); return;
    }
    var at = lockedEventCoords();
    if (!at) return;
    if ((e.type === 'pointerdown' || e.type === 'mousedown') && e.button === 0 && isInCountdown() && !isFullscreen()) {
        var cbtn = document.getElementById('countdown-fs');
        if (cbtn && !cbtn.hidden && typeof cbtn.getBoundingClientRect === 'function') {
            var cr = cbtn.getBoundingClientRect();
            if (cr && cr.width > 0 && cr.height > 0 && at.clientX >= cr.left && at.clientX <= cr.right && at.clientY >= cr.top && at.clientY <= cr.bottom) {
                if (e.type === 'pointerdown') swallowLockedCountdownMouseDown = true;
                stopLockedEvent(e); e.preventDefault(); enterFullscreen(); return;
            }
        }
    }
    stopLockedEvent(e);
    if ((e.type === 'mousedown' || e.type === 'auxclick') && (e.button === 1 || e.button === 3 || e.button === 4)) e.preventDefault();
    if (e.type === 'mousedown' && sawLockedPointerDownButton === e.button) { sawLockedPointerDownButton = -1; return; }
    if (e.type === 'mouseup' && sawLockedPointerUpButton === e.button) { sawLockedPointerUpButton = -1; return; }
    if (e.type === 'pointerdown') sawLockedPointerDownButton = e.button;
    else if (e.type === 'pointerup') sawLockedPointerUpButton = e.button;
    var isDown = e.type === 'pointerdown' || e.type === 'mousedown', isUp = e.type === 'pointerup' || e.type === 'mouseup';
    var ptrType = isDown ? 'pointerdown' : (isUp ? 'pointerup' : ''), mouseType = isDown ? 'mousedown' : (isUp ? 'mouseup' : e.type);
    var btnBit = buttonBit(e.button);
    if (isDown) lockedButtonsMask |= btnBit;
    else if (isUp) lockedButtonsMask &= ~btnBit;
    var releaseMask = isUp ? btnBit : 0;
    var btns = (e.buttons || 0) & ~releaseMask;
    var evInit = {
        bubbles: true, cancelable: e.cancelable, view: window, detail: e.detail || 0,
        clientX: at.clientX, clientY: at.clientY, button: e.button, buttons: btns,
        ctrlKey: e.ctrlKey, shiftKey: e.shiftKey, altKey: e.altKey, metaKey: e.metaKey
    };
    handingOver = true;
    try {
        var pev = ptrType ? makeMousePointerEvent(ptrType, evInit, at.clientX, at.clientY) : null;
        if (pev) canvas.dispatchEvent(pev);
        canvas.dispatchEvent(pinClientCoords(new MouseEvent(mouseType, evInit), at.clientX, at.clientY));
    } finally {
        handingOver = false;
    }
}

function forwardLockedWheelEvent(e) {
    if (handingOver || !e.isTrusted || !isLocked() || !isReadyToPlay || !canvas) return;
    if (ANTS_REPLAY_MODE && barLock.mode()) return;
    var at = lockedEventCoords();
    if (!at) return;
    e.preventDefault();
    e.stopPropagation();
    handingOver = true;
    try {
        if (typeof WheelEvent === 'function') {
            canvas.dispatchEvent(pinClientCoords(new WheelEvent('wheel', {
                bubbles: true, cancelable: true, view: window, clientX: at.clientX, clientY: at.clientY,
                deltaX: e.deltaX, deltaY: e.deltaY, deltaZ: e.deltaZ, deltaMode: e.deltaMode,
                ctrlKey: e.ctrlKey, shiftKey: e.shiftKey, altKey: e.altKey, metaKey: e.metaKey
            }), at.clientX, at.clientY));
        }
    } finally {
        handingOver = false;
    }
}

function moveLockedCursorFromEvent(e, rect) {
    var now = eventNowMs(e);
    if (!lockCursor) startLockedCursor(now);
    var outer = readMovementDelta(e);
    var samples = coalescedLockedSamples(e, outer.dx, outer.dy);
    var dx = 0, dy = 0, accepted = 0, dropped = 0, dropDx = 0, dropDy = 0;
    if (samples) {
        for (var i = 0; i < samples.length; i++) {
            var s = samples[i];
            var subNow = (s.ev && typeof s.ev.timeStamp === 'number' && isFinite(s.ev.timeStamp) && s.ev.timeStamp > 0) ? s.ev.timeStamp : now;
            if (isLockedMoveSpike(s.ev, s.dx, s.dy, rect, subNow, samples.length)) {
                dropped++;
                dropDx = s.dx;
                dropDy = s.dy;
                continue;
            }
            dx += s.dx;
            dy += s.dy;
            accepted++;
        }
    } else if (isLockedMoveSpike(e, outer.dx, outer.dy, rect, now, 1)) {
        dropped = 1;
        dropDx = outer.dx;
        dropDy = outer.dy;
    } else {
        dx = outer.dx;
        dy = outer.dy;
        accepted = 1;
    }
    if (accepted === 0 || (dropped > 0 && dx === 0 && dy === 0)) {
        if (dropped > 0) {
            lockLastDropAt = now;
            lockLastDropDx = dropDx;
            lockLastDropDy = dropDy;
        }
        return;
    }
    var mag = Math.max(Math.abs(dx), Math.abs(dy));
    if (mag > 0) {
        var dt = lockLastMoveAt > 0 ? (now - lockLastMoveAt) : 1000;
        if (mag <= 80) lockCalmCount = (dt >= 0 && dt <= 50) ? Math.min(lockCalmCount + 1, 10) : 1;
        else lockCalmCount = 0;
        lockLastMoveAt = now;
        if (dropped === 0) {
            lockLastDropAt = 0;
            lockLastDropDx = 0;
            lockLastDropDy = 0;
        } else {
            lockLastDropAt = now;
            lockLastDropDx = dropDx;
            lockLastDropDy = dropDy;
        }
    }
    lockCursor = ANTS_PAGE.moveLocked(lockCursor, dx, dy, rect.width, rect.height);
    lastCanvasPixel = { x: Math.trunc(lockCursor.x), y: Math.trunc(lockCursor.y) };
    if (ANTS_REPLAY_MODE && window.antsReplayZone) window.antsReplayZone(rect.left + lockCursor.x, rect.top + lockCursor.y, e.buttons);
    if (ANTS_REPLAY_MODE && barLock.move(e.buttons)) return;
    handToGame('mousemove', lastCanvasPixel, e.buttons, dx, dy);
}

function onLockedPointerMove(e) {
    if (handingOver || !e.isTrusted || e.pointerType === 'touch') return;
    var rect = getCanvasRect();
    if (!rect) return;
    if (!isLocked()) { if (lockStartAt) lockStartAt = { x: e.clientX - rect.left, y: e.clientY - rect.top }; return; }
    sawLockedPointerMove = true;
    stopLockedEvent(e);
    moveLockedCursorFromEvent(e, rect);
}

function onLockedMouseMove(e) {
    if (handingOver || !e.isTrusted) return;
    var rect = getCanvasRect();
    if (!rect) return;
    if (!isLocked()) { if (lockStartAt) lockStartAt = { x: e.clientX - rect.left, y: e.clientY - rect.top }; return; }
    stopLockedEvent(e);
    if (sawLockedPointerMove) return;
    moveLockedCursorFromEvent(e, rect);
}

function stopLockedPointerFocusEvent(e) {
    if (handingOver || !e.isTrusted || e.pointerType === 'touch' || !isLocked()) return;
    stopLockedEvent(e);
}

window.addEventListener('pointermove', onLockedPointerMove, true);
document.addEventListener('pointermove', onLockedPointerMove, true);
window.addEventListener('mousemove', onLockedMouseMove, true);
document.addEventListener('mousemove', onLockedMouseMove, true);

['pointerdown', 'pointerup', 'mousedown', 'mouseup', 'auxclick'].forEach(function (name) {
    window.addEventListener(name, forwardLockedMouseEvent, true);
    document.addEventListener(name, forwardLockedMouseEvent, true);
});
['pointerleave', 'pointercancel', 'pointerenter', 'mouseleave', 'mouseenter'].forEach(function (name) {
    window.addEventListener(name, stopLockedPointerFocusEvent, true);
    document.addEventListener(name, stopLockedPointerFocusEvent, true);
});
window.addEventListener('wheel', forwardLockedWheelEvent, { capture: true, passive: false });

function canRetakeCanvasLock() {
    if (!(lockHeldOnce && !lockRefused)) return false;
    var request = canvas && (canvas.requestPointerLock || canvas.webkitRequestPointerLock || canvas.mozRequestPointerLock);
    if (!ANTS_POINTER_LOCK || !request || pageFullscreen || isLocked() || window.antsFinger || isOverlayModalOpen()) return false;
    if (typeof window !== 'undefined' && window && typeof window.antsReplayCameraLocked === 'function' && window.antsReplayCameraLocked()) return false;
    var inMatch = false;
    try {
        inMatch = isReadyToPlay && typeof Module !== 'undefined' && !!Module._ants_match_running && Module._ants_match_running() === 1;
    } catch (err) {}
    return (isStageFullscreen() || inMatch || ANTS_REPLAY_MODE) && !!getCanvasRect();
}

if (canvas) {
    canvas.addEventListener('pointerdown', function (e) {
        if (!e.isTrusted || handingOver || isLocked() || e.pointerType === 'touch' || e.button !== 0 || antsGameTouches() !== 0 || isOverlayModalOpen()) return;
        if (canRetakeCanvasLock()) e.stopPropagation();
    }, true);
    canvas.addEventListener('mousedown', function (e) {
        if (!e.isTrusted || handingOver || isLocked() || e.button !== 0 || antsGameTouches() !== 0 || isOverlayModalOpen() || touchBlocksLock()) return;
        var inMatch = false;
        try {
            inMatch = isReadyToPlay && typeof Module !== 'undefined' && !!Module._ants_match_running && Module._ants_match_running() === 1;
        } catch (err) {}
        if (!isStageFullscreen() && !inMatch && !ANTS_REPLAY_MODE) return;
        var rect = getCanvasRect();
        if (!rect) return;
        var retake = lockHeldOnce && !lockRefused;
        if (requestLock({ x: e.clientX - rect.left, y: e.clientY - rect.top }) && retake) e.stopPropagation();
    }, true);
}

window.addEventListener('keydown', function (e) {
    if (!isLocked() || !ANTS_PAGE.releasesMouseLock(e)) return;
    e.preventDefault(); e.stopPropagation(); releaseLock();
}, true);

['fullscreenchange', 'webkitfullscreenchange', 'mozfullscreenchange'].forEach(function (name) {
    document.addEventListener(name, function () {
        if (!isStageFullscreen()) {
            fullscreenEnded();
            relayout(true);
            setTimeout(function () { relayout(true); }, 150);
            return;
        }
        if (pageFullscreen) {
            pageFullscreen = false;
            if (stageElement) stageElement.classList.remove('pseudo-fullscreen');
            if (document.body) document.body.classList.remove('pseudo-fullscreen');
        }
        updateFullscreenButton();
        relayout(true);
        setTimeout(function () { relayout(true); }, 150);
        setTimeout(function () { relayout(false); }, 600);
        if (!ANTS_POINTER_LOCK) return;
        lockKeys(true);
        requestLock(null);
    });
});

// ANTS_SELECTOR_BEGIN
function antsLeaveMatch() {
    try {
        if (isReadyToPlay && typeof Module !== 'undefined' && Module._ants_leave_match) Module._ants_leave_match();
    } catch (e) {}
}

function antsSyncAspect() {
    try {
        if (isReadyToPlay && typeof Module !== 'undefined' && Module._ants_set_aspect) return Module._ants_set_aspect(ANTS_PAGE.shapeNumber(ANTS_ASPECT));
    } catch (e) {}
    return -1;
}

function antsAspectOption() {
    for (var i = 0; i < ANTS_ARGS.length; i++) {
        if (ANTS_ARGS[i] === '--name' || ANTS_ARGS[i] === '--name-pass') { i++; continue; }
        if (ANTS_ARGS[i] === '--aspect') return i;
    }
    return -1;
}

function antsAddress(shape, own) {
    try {
        var url = new URL(window.location.href);
        if (shape) {
            url.searchParams.set('aspect', shape);
            url.search = url.search.replace('aspect=' + encodeURIComponent(shape), 'aspect=' + shape);
        } else {
            url.searchParams.delete('aspect');
        }
        window.history.replaceState(window.history.state, '', url.pathname + url.search + url.hash);
        ANTS_ADDRESS_OWN = own ? shape : '';
    } catch (e) {}
}

function antsSetAspect(value, pin) {
    var shape = ANTS_PAGE.parseAspect(value);
    if (!shape) return;
    if (shape !== ANTS_ASPECT) {
        ANTS_ASPECT = shape;
        var at = antsAspectOption();
        if (at !== -1) ANTS_ARGS[at + 1] = shape;
        antsShowShape(stageElement, shape);
        antsSyncAspect();
        relayout(true);
    }
    antsShowPickers();
    if (pin !== false) antsAddress(shape, true);
}

function antsAutomatic() { return AntsShapes.automatic(window); }
var antsPickers = [];
var antsShapeWatchers = [];
function antsOnShape(fn) {
    antsShapeWatchers.push(fn);
    return function () { var at = antsShapeWatchers.indexOf(fn); if (at !== -1) antsShapeWatchers.splice(at, 1); };
}
function antsShowPickers() {
    antsPickers.forEach(function (picker) { picker.set(ANTS_ASPECT, ANTS_ASPECT_SOURCE === 'default'); });
    antsShapeWatchers.slice().forEach(function (fn) { try { fn(); } catch (e) {} });
}

function antsPickShape(value) {
    var way = AntsShapes.wayOf(window), stored = null;
    try { stored = window.localStorage.getItem(ANTS_ASPECT_KEY); } catch (e) {}
    if (value === AntsShapes.AUTO) {
        var left = AntsShapes.withPick(stored, way, null);
        try { if (left) window.localStorage.setItem(ANTS_ASPECT_KEY, left); else window.localStorage.removeItem(ANTS_ASPECT_KEY); } catch (e) {}
        if (typeof antsWriteIniAspect === 'function') antsWriteIniAspect('auto');
        ANTS_ASPECT_SOURCE = 'default';
        antsAddress(null, false);
        antsSetAspect(AntsShapes.automatic(window), false);
        return;
    }
    if (!ANTS_PAGE.parseAspect(value)) return;
    try { window.localStorage.setItem(ANTS_ASPECT_KEY, AntsShapes.withPick(stored, way, value)); } catch (e) {}
    if (typeof antsWriteIniAspect === 'function') antsWriteIniAspect(value);
    ANTS_ASPECT_SOURCE = 'remembered';
    antsSetAspect(value);
}

function antsAutoSettle() {
    if (ANTS_ASPECT_SOURCE === 'address') return;
    var held = null;
    try { held = AntsShapes.pickFor(window.localStorage.getItem(ANTS_ASPECT_KEY), AntsShapes.wayOf(window)); } catch (e) {}
    var next = held || AntsShapes.automatic(window);
    ANTS_ASPECT_SOURCE = held ? 'remembered' : 'default';
    if (ANTS_ADDRESS_OWN && ANTS_ADDRESS_OWN !== next) antsAddress(null, false);
    antsSetAspect(next, false);
}
if (typeof AntsShapes !== 'undefined') AntsShapes.watch(window, antsAutoSettle);

(function () {
    var line = '';
    try { if (typeof AntsShapes !== 'undefined') line = AntsShapes.fillsLine(window.screen.width, window.screen.height); } catch (e) {}
    if (line) {
        document.querySelectorAll('.fit-note').forEach(function (note) { note.textContent = line; note.hidden = false; });
    }
    [['pic-pick', 'picpop-h', 'pic-note', 'pic-select', 'The shape of the picture']].forEach(function (c) {
        var host = document.getElementById(c[0]);
        if (host && typeof AntsShapePicker !== 'undefined' && typeof AntsShapes !== 'undefined') {
            antsPickers.push(AntsShapePicker.create(AntsShapes, {
                doc: document, host: host, id: c[3], labelledBy: c[1], describedBy: c[2], title: c[4],
                automatic: antsAutomatic, auto: ANTS_ASPECT_SOURCE === 'default', value: ANTS_ASPECT, onPick: antsPickShape
            }));
        }
    });
})();
// ANTS_SELECTOR_END

// Uncapped native display refresh for 3D mode (frame limiter retained on window for test compatibility)
(function () {
    if (!window.requestAnimationFrame || !window.cancelAnimationFrame) return;
    window.antsFrameLimiter = ANTS_PAGE.makeFrameLimiter(1000 / 60);
})();

if (canvas) {
    canvas.addEventListener('mousedown', function (e) { if (e.button === 1 || e.button === 3 || e.button === 4) e.preventDefault(); }, { passive: false });
    canvas.addEventListener('auxclick', function (e) { if (e.button === 1 || e.button === 3 || e.button === 4) e.preventDefault(); }, { passive: false });
    canvas.addEventListener('wheel', function (e) { e.preventDefault(); }, { passive: false });
}

window.addEventListener('keydown', function (e) {
    if (!isReadyToPlay || isOverlayModalOpen()) return;
    if (ANTS_PAGE.cancelsBrowserKey(e)) e.preventDefault();
}, false);

// ANTS_TOUCH_BEGIN
var antsGameTouches = function () { return 0; };
(function () {
    if (!boxElement || !canvas) return;
    var live = {}, count = 0;
    function inside(target) { return !!target && (target === boxElement || (typeof boxElement.contains === 'function' && boxElement.contains(target))); }
    function eachTouch(e, fn) { var list = e && e.changedTouches; for (var i = 0; list && i < list.length; ++i) fn(list[i]); }
    function nothingLeft(e) { if (e && e.touches && e.touches.length === 0) { live = {}; count = 0; } }
    function tellGame() { try { if (typeof Module !== 'undefined' && Module._ants_touch_cancel) Module._ants_touch_cancel(); } catch (err) {} }
    function othersOnTheBox(e) {
        var all = e && e.touches;
        var fresh = e && e.changedTouches;
        var n = 0;
        for (var i = 0; all && i < all.length; ++i) {
            var isNew = false;
            for (var j = 0; fresh && j < fresh.length; ++j) if (fresh[j].identifier === all[i].identifier) isNew = true;
            if (!isNew && inside(all[i].target)) ++n;
        }
        return n;
    }
    // SDL3's Emscripten backend listens on pointerdown (which Chrome fires before touchstart).
    // Reset stale lost-finger state in pointerdown capture BEFORE SDL3 registers finger 1,
    // rather than cancelling inside touchstart after SDL3 already tracked the new finger.
    boxElement.addEventListener('pointerdown', function (e) {
        if (e && e.pointerType === 'touch' && count === 0) { live = {}; tellGame(); }
    }, { capture: true, passive: true });
    boxElement.addEventListener('touchstart', function (e) {
        if (othersOnTheBox(e) === 0) {
            live = {}; count = 0;
            if (typeof window.PointerEvent !== 'function') tellGame();
        }
        eachTouch(e, function (t) { if (inside(t.target) && !live[t.identifier]) { live[t.identifier] = true; ++count; } });
    }, { capture: true, passive: true });
    window.addEventListener('touchend', function (e) {
        eachTouch(e, function (t) { if (live[t.identifier]) { delete live[t.identifier]; --count; } });
        nothingLeft(e);
    }, { capture: true, passive: true });
    window.addEventListener('touchcancel', function (e) {
        var held = false;
        eachTouch(e, function (t) { if (live[t.identifier]) { held = true; delete live[t.identifier]; --count; } });
        nothingLeft(e);
        if (held) tellGame();
    }, { capture: true, passive: true });
    antsGameTouches = function () { return count; };
    boxElement.addEventListener('contextmenu', function (e) { e.preventDefault(); });

    var lastScale = 1;
    ['gesturestart', 'gesturechange', 'gestureend'].forEach(function (name) {
        document.addEventListener(name, function (e) { if (count > 0 || inside(e.target)) e.preventDefault(); }, { passive: false });
    });
    canvas.addEventListener('gesturestart', function (e) { e.preventDefault(); lastScale = e.scale || 1; }, { passive: false });
    canvas.addEventListener('gesturechange', function (e) {
        e.preventDefault();
        var scale = e.scale || 1;
        var notches = Math.log(scale / lastScale) / Math.log(1.25);
        lastScale = scale;
        if (count > 0) return;
        if (notches && typeof WheelEvent === 'function') {
            canvas.dispatchEvent(new WheelEvent('wheel', { deltaY: -notches * 100, deltaMode: 0, ctrlKey: true, clientX: e.clientX, clientY: e.clientY, bubbles: true, cancelable: true }));
        }
    }, { passive: false });
    canvas.addEventListener('gestureend', function (e) { e.preventDefault(); }, { passive: false });
})();
// ANTS_TOUCH_END

// ANTS_CHAT_BEGIN
(function () {
    var input = document.getElementById('chat-keys');
    if (!input || !canvas || !boxElement) return;
    var MAX = 100, TAP_MS = 400, TAP_SLOP = 10, POLL_MS = 400, NONE = -2, CHAT = -1;
    var start = null, poll = null, composing = false, sending = false, touchInBox = false, openedByTouchAt = 0;
    function ask(what) { try { return Module._ants_chat_probe ? Module._ants_chat_probe(what) : -1; } catch (err) { return -1; } }
    function tell(what, value) { try { return Module._ants_chat_do ? Module._ants_chat_do(what, value || 0) : -1; } catch (err) { return -1; } }
    function takesText() { return isReadyToPlay && ask(0) === 1; }
    function canOpenChat() {
        if (!isReadyToPlay) return false;
        var can = ask(6);
        return can >= 0 ? can === 1 : ask(0) === 1;
    }
    function virtualPadActive() {
        return typeof window !== 'undefined' && !!(window.antsVirtualPad && typeof window.antsVirtualPad.get === 'function' && window.antsVirtualPad.get());
    }
    function setPadChatOpen(on) {
        if (typeof window !== 'undefined' && window.antsVirtualPad && typeof window.antsVirtualPad.setChatOpen === 'function') {
            window.antsVirtualPad.setChatOpen(on);
        } else {
            var vp = document.getElementById('virtual-pad');
            if (vp && typeof vp.setAttribute === 'function') vp.setAttribute('data-chat', on ? 'on' : 'off');
        }
    }
    function syncUi() {
        if (typeof window !== 'undefined' && typeof window.antsSyncMobileChatUi === 'function') {
            window.antsSyncMobileChatUi();
        }
    }
    function printable(text) { return String(text).replace(/[^\x20-\x7e]/g, '').slice(0, MAX); }
    function gameLine() {
        var n = ask(5), text = '';
        for (var i = 0; i < n; ++i) text += String.fromCharCode(ask(100 + i));
        return text;
    }
    function mirror(text) { tell(0); for (var i = 0; i < text.length; ++i) tell(1, text.charCodeAt(i)); }
    function boxOf() { return { x: ask(1), y: ask(2), w: ask(3), h: ask(4) }; }
    function probeGame(what) { try { return Module._ants_probe ? Module._ants_probe(what) : -1; } catch (err) { return -1; } }
    function boxAt(clientX, clientY) {
        var rect = canvas.getBoundingClientRect();
        var logicalW = probeGame(40), logicalH = probeGame(41);
        if (!(rect && rect.width > 0 && rect.height > 0 && logicalW > 0 && logicalH > 0)) return NONE;
        var x = (clientX - rect.left) * logicalW / rect.width, y = (clientY - rect.top) * logicalH / rect.height;
        var box = boxOf();
        if (box.w > 0 && box.h > 0 && x >= box.x && x < box.x + box.w && y >= box.y && y < box.y + box.h) return CHAT;
        return NONE;
    }
    function place() {
        var rect = canvas.getBoundingClientRect(), outer = boxElement.getBoundingClientRect();
        var logicalW = probeGame(40), logicalH = probeGame(41);
        if (!(rect && rect.width > 0 && logicalW > 0 && logicalH > 0)) return;
        var fx = rect.width / logicalW, fy = rect.height / logicalH, box = boxOf();
        input.style.left = (rect.left - outer.left + box.x * fx) + 'px';
        input.style.top = (rect.top - outer.top + box.y * fy) + 'px';
        input.style.width = (box.w * fx) + 'px';
        input.style.height = (box.h * fy) + 'px';
    }
    function isOpen() { return document.activeElement === input; }
    function open() {
        input.enterKeyHint = 'send';
        input.value = gameLine();
        place();
        setPadChatOpen(true);
        try { input.focus({ preventScroll: true }); } catch (err) { input.focus(); }
        if (poll === null) poll = setInterval(watch, POLL_MS);
        syncUi();
    }
    function openMobileChat() {
        if (!canOpenChat()) return false;
        if (!takesText() && tell(4) !== 1 && !takesText()) return false;
        open();
        return true;
    }
    function close() {
        if (poll !== null) { clearInterval(poll); poll = null; }
        if (isOpen()) input.blur();
        else afterBlur();
    }
    function afterBlur() {
        if (poll !== null) { clearInterval(poll); poll = null; }
        openedByTouchAt = 0;
        input.value = '';
        if (!sending && !touchInBox && isReadyToPlay && ask(0) === 1) tell(5);
        setPadChatOpen(false);
        if (typeof focusGame === 'function') focusGame();
        syncUi();
    }
    function watch() {
        if (!isOpen()) { afterBlur(); return; }
        if (!takesText()) { close(); return; }
        var line = gameLine();
        if (line !== input.value && !composing) input.value = line;
    }
    function send() {
        sending = true;
        mirror(printable(input.value));
        tell(3);
        input.value = '';
        close();
        sending = false;
    }
    if (typeof window !== 'undefined') window.antsOpenMobileChat = openMobileChat;
    var topChatBtn = document.getElementById('btnMobileChat');
    if (topChatBtn && typeof topChatBtn.addEventListener === 'function') {
        topChatBtn.addEventListener('click', function () { openMobileChat(); });
    }
    input.addEventListener('input', function (e) {
        if (e && e.inputType === 'insertLineBreak') return;
        var text = printable(input.value);
        if (text !== input.value && !(e && e.isComposing) && !composing) input.value = text;
        mirror(text);
    });
    input.addEventListener('beforeinput', function (e) {
        if (e.inputType === 'insertLineBreak' || e.inputType === 'insertParagraph') { e.preventDefault(); send(); }
    });
    input.addEventListener('compositionstart', function () { composing = true; });
    input.addEventListener('compositionend', function () {
        composing = false;
        var text = printable(input.value);
        if (text !== input.value) input.value = text;
        mirror(text);
    });
    ['keydown', 'keypress', 'keyup'].forEach(function (name) {
        input.addEventListener(name, function (e) {
            e.stopPropagation();
            if (name !== 'keydown') return;
            if (e.key === 'Enter') { e.preventDefault(); send(); }
            else if (e.key === 'Escape') { e.preventDefault(); close(); }
        });
    });
    input.addEventListener('blur', afterBlur);
    canvas.addEventListener('touchstart', function (e) {
        var list = e.touches || [], t = e.changedTouches && e.changedTouches[0];
        touchInBox = !!(t && boxAt(t.clientX, t.clientY) !== NONE);
        if (isOpen() && t && !touchInBox) close();
        start = list.length === 1 && t ? { id: t.identifier, x: t.clientX, y: t.clientY, time: e.timeStamp } : null;
    }, { passive: true });
    function swallowGhostMouse(e) {
        if (!isOpen() || !openedByTouchAt) return;
        if (Date.now() - openedByTouchAt > 600) { openedByTouchAt = 0; return; }
        if (e && e.target === canvas) {
            if (typeof e.preventDefault === 'function') e.preventDefault();
            if (typeof e.stopPropagation === 'function') e.stopPropagation();
            if (typeof e.stopImmediatePropagation === 'function') e.stopImmediatePropagation();
        }
    }
    ['mousedown', 'mouseup', 'click'].forEach(function (name) {
        if (typeof document.addEventListener === 'function') document.addEventListener(name, swallowGhostMouse, true);
        canvas.addEventListener(name, swallowGhostMouse, true);
    });
    canvas.addEventListener('touchend', function (e) {
        var t = e.changedTouches && e.changedTouches[0], tap = start;
        start = null;
        touchInBox = false;
        if (!tap || !t || t.identifier !== tap.id || (e.touches && e.touches.length > 0)) return;
        if (e.timeStamp - tap.time > TAP_MS || Math.abs(t.clientX - tap.x) > TAP_SLOP || Math.abs(t.clientY - tap.y) > TAP_SLOP) return;
        if (!virtualPadActive() && (takesText() || canOpenChat()) && boxAt(tap.x, tap.y) !== NONE) {
            if (!takesText() && tell(4) !== 1 && !takesText()) return;
            openedByTouchAt = Date.now();
            open();
        }
    }, { passive: true });
    canvas.addEventListener('touchcancel', function () { start = null; touchInBox = false; }, { passive: true });
})();
// ANTS_CHAT_END

// Mobile 1-tap Chat button visibility + C++ touch/virtual-gamepad HUD sync (Issue #775)
var antsSyncMobileChatUi = (function () {
    var topChatBtn = document.getElementById('btnMobileChat');
    var lastTouchUi = null, lastPadOn = null;
    function isTouchDevice() {
        return !!window.antsFinger || !!(window.matchMedia && window.matchMedia('(pointer: coarse)').matches);
    }
    function canOpenMobileChat() {
        if (ANTS_REPLAY_MODE || !isReadyToPlay || isOverlayModalOpen()) return false;
        try {
            if (typeof Module !== 'undefined' && typeof Module._ants_chat_probe === 'function') {
                return Module._ants_chat_probe(6) === 1;
            }
        } catch (err) {}
        return false;
    }
    function sync() {
        var touchOn = isTouchDevice();
        var padOn = !!(window.antsVirtualPad && typeof window.antsVirtualPad.get === 'function' && window.antsVirtualPad.get());
        if (isReadyToPlay && (touchOn !== lastTouchUi || padOn !== lastPadOn)) {
            try {
                if (typeof Module !== 'undefined' && typeof Module._ants_set_touch_ui === 'function') {
                    Module._ants_set_touch_ui(touchOn ? 1 : 0, padOn ? 1 : 0);
                    lastTouchUi = touchOn;
                    lastPadOn = padOn;
                }
            } catch (err) {}
        }
        var chatEligible = canOpenMobileChat();
        var fs = isFullscreen();
        if (topChatBtn) {
            topChatBtn.hidden = !((touchOn || padOn) && chatEligible);
        }
        if (window.antsVirtualPad && typeof window.antsVirtualPad.setChatVisible === 'function') {
            window.antsVirtualPad.setChatVisible(padOn && fs && chatEligible);
        }
        if (typeof antsTouchTools !== 'undefined' && antsTouchTools && typeof antsTouchTools.refresh === 'function') {
            antsTouchTools.refresh(true);
        }
    }
    if (typeof window !== 'undefined') {
        window.antsSyncMobileChatUi = sync;
        ['fullscreenchange', 'webkitfullscreenchange', 'mozfullscreenchange', 'resize', 'orientationchange'].forEach(function (ev) {
            window.addEventListener(ev, sync);
        });
        document.addEventListener('fullscreenchange', sync);
        document.addEventListener('webkitfullscreenchange', sync);
        setInterval(sync, 250);
    }
    return sync;
})();

// Countdown Fullscreen, HUD Fullscreen, and Touch Hotkey Rail
if (window.AntsCountdown) {
    window.AntsCountdown.forPage({
        doc: document, stage: stageElement, canvas: canvas,
        ask: function (what) { try { return Module._ants_probe ? Module._ants_probe(what) : -1; } catch (err) { return -1; } },
        ready: function () { return isReadyToPlay; }, isFullscreen: isFullscreen, enter: enterFullscreen
    });
}

if (window.AntsHudFullscreen) {
    window.AntsHudFullscreen.forPage({
        stage: stageElement,
        rect: function () { return getCanvasRect() || canvas.getBoundingClientRect(); },
        ask: function (what) { try { return Module._ants_probe ? Module._ants_probe(what) : -1; } catch (err) { return -1; } },
        ready: function () { return isReadyToPlay; }, isFullscreen: isFullscreen, enter: enterFullscreen, leave: leaveFullscreen,
        tell: function (on) { try { if (Module._ants_set_page_fullscreen) Module._ants_set_page_fullscreen(on ? 1 : 0); } catch (err) {} }
    });
}

if (window.AntsTouchKeys && !ANTS_REPLAY_MODE) {
    antsTouchKeys = window.AntsTouchKeys.forPage({
        doc: document, win: window, stage: stageElement, canvas: canvas,
        touch: function () { return !!window.antsFinger || !!(window.matchMedia && window.matchMedia('(pointer: coarse)').matches); },
        ready: function () { return isReadyToPlay; }, watching: function () { return ANTS_REPLAY_MODE; },
        running: function () { try { return !!Module._ants_match_running && Module._ants_match_running() === 1; } catch (err) { return false; } },
        ask: function (what) { try { return Module._ants_probe ? Module._ants_probe(what) : -1; } catch (err) { return -1; } },
        menu: function (what) { try { return Module._ants_menu_get ? Module._ants_menu_get(what) : -1; } catch (err) { return -1; } },
        isFullscreen: isFullscreen, relayout: function () { relayout(false); }, store: function () { return window.localStorage; }
    });
}

// Side-docked Touch Tools rail (Box Select + Paint) placed outside the canvas so the game fits cleanly between controls
if (!ANTS_REPLAY_MODE && stageElement && canvas && typeof document.createElement === 'function') {
    antsTouchTools = (function () {
        var LOCK_MS = 400, rail = document.createElement('div'), btns = {};
        var state = { tool: 0, locked: false, canPaint: false, left: false, hosted: false, mode: '' };
        rail.id = 'touch-tools'; rail.className = 'tk tk-tools tk-gone';
        rail.setAttribute('role', 'group'); rail.setAttribute('aria-label', 'Touch tools');
        rail.hidden = true; rail.style.display = 'none';
        function probe() { try { return Module._ants_touch_tool_probe ? Module._ants_touch_tool_probe() : -1; } catch (e) { return -1; } }
        function setTool(t, locked) { try { return Module._ants_touch_tool_set ? Module._ants_touch_tool_set(t, locked ? 1 : 0) : -1; } catch (e) { return -1; } }
        function mkBtn(id, toolNum, line1, line2, label) {
            var b = document.createElement('button'), timer = 0, lockFired = false;
            b.type = 'button'; b.className = 'btn tk-btn tt-btn tt-' + id;
            b.setAttribute('data-tool', id); b.setAttribute('aria-label', label);
            b.setAttribute('aria-pressed', 'false'); b.setAttribute('data-state', 'off');
            b.innerHTML = '<span class="tt-lbl">' + line1 + (line2 ? ' <br>' + line2 : '') + '</span><span class="tt-tag" aria-hidden="true"></span>';
            function clr() { if (timer) { clearTimeout(timer); timer = 0; } }
            b.addEventListener('pointerdown', function () {
                lockFired = false; clr();
                if (b.getAttribute('aria-disabled') === 'true') return;
                timer = setTimeout(function () { timer = 0; lockFired = true; applyMask(setTool(toolNum, true)); }, LOCK_MS);
            });
            ['pointerup', 'pointercancel', 'pointerleave'].forEach(function (n) { b.addEventListener(n, clr); });
            b.addEventListener('click', function () {
                try { b.blur(); } catch (e) {}
                if (lockFired) { lockFired = false; return; }
                if (b.getAttribute('aria-disabled') === 'true') return;
                applyMask(setTool(state.tool === toolNum ? 0 : toolNum, false));
            });
            btns[id] = { el: b, tag: b.querySelector ? b.querySelector('.tt-tag') : null, num: toolNum, clr: clr };
            return b;
        }
        rail.appendChild(mkBtn('paint', 2, 'Paint', '', 'Paint special'));
        rail.appendChild(mkBtn('box', 1, 'Box', 'Select', 'Box select'));
        btns.paint.el.hidden = true;
        ['mousedown', 'mouseup', 'mousemove', 'mouseover', 'mouseout', 'dblclick'].forEach(function (n) { rail.addEventListener(n, function (e) { e.stopPropagation(); }); });
        rail.addEventListener('contextmenu', function (e) { e.preventDefault(); });
        stageElement.appendChild(rail);
        function applyMask(mask) {
            if (typeof mask !== 'number' || mask < 0) return;
            state.tool = mask & 3; state.locked = !!(mask & 4); state.canPaint = !!(mask & 8); state.left = !!(mask & 16);
            syncButtons(false);
        }
        function syncButtons(disabled) {
            btns.paint.el.hidden = !state.canPaint;
            ['box', 'paint'].forEach(function (k) {
                var item = btns[k], on = !disabled && state.tool === item.num, st = on ? (state.locked ? 'locked' : 'once') : 'off';
                item.el.setAttribute('aria-pressed', on ? 'true' : 'false'); item.el.setAttribute('data-state', st);
                item.el.setAttribute('aria-disabled', disabled ? 'true' : 'false'); item.el.classList.toggle('tk-dim', disabled);
                if (item.tag) item.tag.textContent = st === 'locked' ? 'LOCK' : st === 'once' ? 'ONCE' : '';
            });
        }
        function refresh(quiet) {
            var isTouch = !!window.antsFinger || !!(window.matchMedia && window.matchMedia('(pointer: coarse)').matches);
            var padOn = !!(window.antsVirtualPad && window.antsVirtualPad.get()), keysOn = !antsTouchKeys || antsTouchKeys.get(), running = false;
            try { running = isReadyToPlay && !!Module._ants_match_running && Module._ants_match_running() === 1; } catch (e) {}
            var hasExport = typeof Module !== 'undefined' && typeof Module._ants_touch_tool_probe === 'function';
            var room = isTouch && keysOn && !padOn && running && hasExport && (!antsTouchKeys || antsTouchKeys.room());
            var mask = room ? probe() : -1;
            var countdown = room && mask < 0 && (function () { try { return Module._ants_probe && Module._ants_probe(60) >= 0; } catch (e) { return false; } })();
            var chatOpen = !!(document.activeElement && document.activeElement.id === 'chat-keys');
            var visible = room && mask >= 0 && !document.getElementById('game-menu') && !chatOpen;
            if (mask >= 0) { state.tool = mask & 3; state.locked = !!(mask & 4); state.canPaint = !!(mask & 8); state.left = !!(mask & 16); }
            else { state.tool = 0; state.locked = false; state.canPaint = false; }
            state.hosted = !!(room && (visible || countdown || chatOpen));
            rail.hidden = !room; rail.style.display = room ? '' : 'none';
            rail.classList.toggle('tk-gone', !(visible || countdown)); rail.classList.toggle('tk-disabled', countdown);
            if (visible || countdown) syncButtons(countdown);
            var up = room && window.innerHeight > window.innerWidth, side = room && !up, full = room && isFullscreen();
            stageElement.classList.toggle('tt-on', room); stageElement.classList.toggle('tt-side', side);
            stageElement.classList.toggle('tt-up', up); stageElement.classList.toggle('tt-full', full);
            stageElement.classList.toggle('tt-left', side && state.left);
            var rowH = up ? (rail.offsetHeight || 52) : 0;
            if (room) { stageElement.style.setProperty('--tt-rail', '72px'); stageElement.style.setProperty('--tt-row', rowH + 'px'); }
            var nextMode = room ? (up ? 'up' : 'side') + (full ? 'f' : 'p') + (side && state.left ? 'l' : 'r') + ':' + rowH : '';
            var changed = nextMode !== state.mode; state.mode = nextMode;
            if (changed && !quiet) relayout(false);
            return visible;
        }
        function clearTimers() { btns.box.clr(); btns.paint.clr(); }
        window.addEventListener('blur', clearTimers);
        document.addEventListener('visibilitychange', function () { if (document.hidden) clearTimers(); });
        window.addEventListener('touchend', function () { if (state.hosted) setTimeout(function () { refresh(false); }, 60); }, { capture: true, passive: true });
        window.addEventListener('touchcancel', function () { clearTimers(); if (state.hosted) setTimeout(function () { refresh(false); }, 60); }, { capture: true, passive: true });
        setInterval(function () { refresh(false); }, 250);
        return { rail: rail, refresh: refresh, hosted: function () { return state.hosted; } };
    })();
    window.antsTouchToolsHosted = function () { return !!(antsTouchTools && antsTouchTools.hosted()); };
}
