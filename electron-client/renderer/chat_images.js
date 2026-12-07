(function (root, factory) {
  'use strict';
  const api = factory(root);
  if (typeof module === 'object' && module.exports) {
    module.exports = api;
  } else {
    root.AntsChatImages = api;
  }
})(typeof self !== 'undefined' ? self : globalThis, function (root) {
  'use strict';

  const MAX_UPLOAD_BYTES = 4 * 1024 * 1024;
  const SHRINK_THRESHOLD_BYTES = 2 * 1024 * 1024;
  const PNG_KEEP_MAX_BYTES = 8 * 1024 * 1024;
  const SHRINK_MAX_SIDE = 2048;
  const MAX_DIM_FULL = 8192;
  const MAX_DIM_THUMB = 400;
  const HEX_32_RE = /^[0-9a-f]{32}$/;
  const EXT_RE = /^(?:jpg|png|gif)$/;
  const MIME_OK_RE = /^image\/(?:png|jpeg|webp|gif)$/i;
  const ACCEPT_ATTR = 'image/png,image/jpeg,image/webp,image/gif';
  const ANIMATE_STORAGE_KEY = 'ants.chat.animate';

  const UPLOAD_ERROR_TEXT = Object.freeze({
    big: 'That image is too big. Maximum size is 4 MB.',
    type: 'Images must be PNG, JPEG, WebP, or GIF. Nothing was sent.',
    not: 'Images must be PNG, JPEG, WebP, or GIF. Nothing was sent.',
    pixels: 'That image has too many pixels (max 24 megapixels).',
    bad: 'That file could not be read as an image. Nothing was sent.',
    frames: 'That animated GIF is too long (max 100 frames and 15 seconds).',
    rate: 'You are uploading images too fast. Wait a moment and try again.',
    busy: 'The image converter is busy right now. Try again in a moment.',
    off: 'Chat images are currently turned off on this server.',
    full: 'The server has no room for more chat images right now.',
    down: 'Images are unavailable right now. Text messages still work.',
    images: 'You cannot post images in chat right now.',
    login: 'Sign in with Discord to post images.',
    origin: 'Upload was blocked by origin policy. Reload and try again.',
    length: 'Could not read image size. Please try attaching it again.',
    body: 'Upload did not finish in time. Please try again.',
    wrong: 'Upload failed. Please try again.',
  });

  const STATUS_ERROR_MAP = Object.freeze({
    400: 'body',
    401: 'login',
    403: 'images',
    411: 'length',
    413: 'big',
    415: 'type',
    422: 'bad',
    429: 'rate',
    503: 'down',
  });

  function isPositiveIntMax(v, max) {
    return typeof v === 'number' && Number.isInteger(v) && v >= 1 && v <= max;
  }

  function validateChatImageMeta(raw) {
    if (!raw || typeof raw !== 'object') return null;
    const n = typeof raw.n === 'string' ? raw.n : '';
    const x = typeof raw.x === 'string' ? raw.x : '';
    if (!HEX_32_RE.test(n) || !EXT_RE.test(x)) return null;
    if (!isPositiveIntMax(raw.w, MAX_DIM_FULL) || !isPositiveIntMax(raw.h, MAX_DIM_FULL)) return null;
    if (!isPositiveIntMax(raw.tw, MAX_DIM_THUMB) || !isPositiveIntMax(raw.th, MAX_DIM_THUMB)) return null;
    return Object.freeze({
      n,
      x,
      w: raw.w,
      h: raw.h,
      tw: raw.tw,
      th: raw.th,
      a: raw.a === 1,
    });
  }

  function normalizeSafeHttpOrigin(rawOrigin) {
    if (typeof rawOrigin !== 'string') return '';
    const trimmed = rawOrigin.trim();
    if (!trimmed) return '';
    if (trimmed.includes('\\') || /[\x00-\x1f\x7f]/.test(trimmed)) return '';
    let parsed;
    try {
      parsed = new URL(trimmed);
    } catch (_err) {
      return '';
    }
    if (parsed.protocol !== 'http:' && parsed.protocol !== 'https:') return '';
    if (parsed.username || parsed.password) return '';
    return parsed.origin;
  }

  function buildChatImageUrls(rawImg, baseOrigin) {
    const meta = validateChatImageMeta(rawImg);
    if (!meta) return null;
    let origin = '';
    if (baseOrigin !== undefined && baseOrigin !== null && String(baseOrigin).trim() !== '') {
      origin = normalizeSafeHttpOrigin(String(baseOrigin));
      if (!origin) return null;
    }
    const thumbPath = `/hub/img/${meta.n}.t.jpg`;
    const fullPath = `/hub/img/${meta.n}.${meta.x}`;
    return Object.freeze({
      meta,
      thumbPath,
      fullPath,
      thumbUrl: `${origin}${thumbPath}`,
      fullUrl: `${origin}${fullPath}`,
    });
  }

  function hasValidImageMagicBytes(rawBytes) {
    if (!rawBytes) return false;
    let bytes = null;
    if (rawBytes instanceof Uint8Array) bytes = rawBytes;
    else if (rawBytes instanceof ArrayBuffer) bytes = new Uint8Array(rawBytes);
    else if (ArrayBuffer.isView(rawBytes)) bytes = new Uint8Array(rawBytes.buffer, rawBytes.byteOffset, rawBytes.byteLength);
    if (!bytes || bytes.byteLength < 12 || bytes.byteLength > MAX_UPLOAD_BYTES) return false;
    // PNG
    if (
      bytes[0] === 0x89 && bytes[1] === 0x50 && bytes[2] === 0x4e && bytes[3] === 0x47 &&
      bytes[4] === 0x0d && bytes[5] === 0x0a && bytes[6] === 0x1a && bytes[7] === 0x0a
    ) {
      return true;
    }
    // JPEG
    if (bytes[0] === 0xff && bytes[1] === 0xd8 && bytes[2] === 0xff) {
      return true;
    }
    // GIF87a / GIF89a
    if (
      bytes[0] === 0x47 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x38 &&
      (bytes[4] === 0x37 || bytes[4] === 0x39) && bytes[5] === 0x61
    ) {
      return true;
    }
    // RIFF....WEBP
    if (
      bytes[0] === 0x52 && bytes[1] === 0x49 && bytes[2] === 0x46 && bytes[3] === 0x46 &&
      bytes[8] === 0x57 && bytes[9] === 0x45 && bytes[10] === 0x42 && bytes[11] === 0x50
    ) {
      return true;
    }
    return false;
  }

  function describeUploadError(status, code) {
    const key = typeof code === 'string' ? code.trim().toLowerCase() : '';
    if (key && Object.prototype.hasOwnProperty.call(UPLOAD_ERROR_TEXT, key)) {
      return UPLOAD_ERROR_TEXT[key];
    }
    const mapped = STATUS_ERROR_MAP[Number(status)] || 'wrong';
    return UPLOAD_ERROR_TEXT[mapped] || UPLOAD_ERROR_TEXT.wrong;
  }

  function describeImgPermissionRefusal(imgState) {
    const s = typeof imgState === 'string' ? imgState.trim().toLowerCase() : '';
    if (s === 'off') {
      return 'Image posting is turned off for your account. Ask a moderator if you think this is a mistake.';
    }
    if (s === 'role') {
      return 'Your Discord role does not allow posting images in global chat.';
    }
    if (s === 'wait') {
      return 'Could not check your Discord image role just now. Try again in a moment.';
    }
    return 'Chat images are not available right now.';
  }

  function isModOrAdminRole(role) {
    const r = String(role || '').toLowerCase();
    return r === 'mod' || r === 'moderator' || r === 'admin' || r === 'owner';
  }

  function describeDeletePrivilege(line, selfInfo) {
    if (!line || typeof line !== 'object' || !selfInfo || typeof selfInfo !== 'object') return '';
    if (!selfInfo.authenticated) return '';
    if (!Number.isInteger(line.id) || line.id <= 0) return '';
    if (!validateChatImageMeta(line.img)) return '';
    if (isModOrAdminRole(selfInfo.role)) return 'staff';
    if (typeof line.k === 'string' && line.k && typeof selfInfo.k === 'string' && selfInfo.k === line.k) {
      return 'author';
    }
    return '';
  }

  function formatByteSize(bytes) {
    const n = typeof bytes === 'number' && Number.isFinite(bytes) && bytes > 0 ? bytes : 0;
    if (n >= 1024 * 1024) {
      return `${(Math.round((n / (1024 * 1024)) * 10) / 10).toFixed(1)} MB`;
    }
    return `${Math.max(1, Math.round(n / 1024))} KB`;
  }

  function readAnimatePref(storage) {
    const st = storage || (typeof root.localStorage !== 'undefined' ? root.localStorage : null);
    if (!st) return true;
    try {
      return st.getItem(ANIMATE_STORAGE_KEY) !== '0';
    } catch (_err) {
      return true;
    }
  }

  function writeAnimatePref(enabled, storage) {
    const st = storage || (typeof root.localStorage !== 'undefined' ? root.localStorage : null);
    if (!st) return;
    try {
      st.setItem(ANIMATE_STORAGE_KEY, enabled ? '1' : '0');
    } catch (_err) {}
  }

  function isStandalonePwa() {
    try {
      if (root.navigator && root.navigator.standalone === true) return true;
      if (typeof root.matchMedia === 'function') {
        if (
          root.matchMedia('(display-mode: standalone)').matches ||
          root.matchMedia('(display-mode: fullscreen)').matches ||
          root.matchMedia('(display-mode: minimal-ui)').matches
        ) {
          return true;
        }
      }
    } catch (_err) {}
    return false;
  }

  function createEl(tag, className, text) {
    const node = document.createElement(tag);
    if (className) node.className = className;
    if (text !== undefined && text !== null) node.textContent = String(text);
    return node;
  }

  function clearNode(node) {
    while (node && node.firstChild) node.removeChild(node.firstChild);
  }

  function firstImageFile(fileList) {
    if (!fileList) return null;
    for (let i = 0; i < fileList.length; i++) {
      const f = fileList[i];
      if (f && typeof f === 'object' && typeof f.size === 'number') {
        if (!f.type || /^image\//i.test(f.type)) return f;
      }
    }
    return fileList.length > 0 ? fileList[0] : null;
  }

  function shrinkStillImage(file) {
    return new Promise((resolve) => {
      if (!file || /^image\/gif$/i.test(String(file.type || ''))) {
        resolve({ blob: file, shrunk: false });
        return;
      }
      if (file.size <= SHRINK_THRESHOLD_BYTES) {
        resolve({ blob: file, shrunk: false });
        return;
      }
      if (typeof root.Image !== 'function' || typeof document === 'undefined' || !root.URL || !root.URL.createObjectURL) {
        resolve({ blob: file, shrunk: false });
        return;
      }
      let tempUrl = '';
      try {
        tempUrl = root.URL.createObjectURL(file);
      } catch (_err) {
        resolve({ blob: file, shrunk: false });
        return;
      }
      const img = new root.Image();
      const cleanup = () => {
        if (tempUrl) {
          try { root.URL.revokeObjectURL(tempUrl); } catch (_err) {}
          tempUrl = '';
        }
      };
      img.onload = () => {
        try {
          const natW = img.naturalWidth || img.width || 0;
          const natH = img.naturalHeight || img.height || 0;
          if (!natW || !natH) {
            cleanup();
            resolve({ blob: file, shrunk: false });
            return;
          }
          const scale = Math.min(1, SHRINK_MAX_SIDE / Math.max(natW, natH));
          const targetW = Math.max(1, Math.round(natW * scale));
          const targetH = Math.max(1, Math.round(natH * scale));
          const canvas = document.createElement('canvas');
          canvas.width = targetW;
          canvas.height = targetH;
          const g = canvas.getContext('2d');
          if (!g) {
            cleanup();
            resolve({ blob: file, shrunk: false });
            return;
          }
          g.drawImage(img, 0, 0, targetW, targetH);
          const keepPng = /^image\/png$/i.test(String(file.type || '')) && file.size <= PNG_KEEP_MAX_BYTES;
          const outMime = keepPng ? 'image/png' : 'image/jpeg';
          const finalize = (nextBlob) => {
            cleanup();
            if (nextBlob && nextBlob.size > 0 && nextBlob.size < file.size) {
              resolve({ blob: nextBlob, shrunk: true });
            } else {
              resolve({ blob: file, shrunk: false });
            }
          };
          canvas.toBlob(
            (b) => {
              if (keepPng && (!b || b.size > MAX_UPLOAD_BYTES)) {
                canvas.toBlob((jpgBlob) => finalize(jpgBlob), 'image/jpeg', 0.85);
              } else {
                finalize(b);
              }
            },
            outMime,
            keepPng ? undefined : 0.85
          );
        } catch (_err) {
          cleanup();
          resolve({ blob: file, shrunk: false });
        }
      };
      img.onerror = () => {
        cleanup();
        resolve({ blob: file, shrunk: false });
      };
      img.src = tempUrl;
    });
  }

  function createChatImagesController(ctx) {
    let animateEnabled = readAnimatePref();
    let prefersReducedMotion = false;
    let motionMql = null;
    try {
      if (typeof root.matchMedia === 'function') {
        motionMql = root.matchMedia('(prefers-reduced-motion: reduce)');
        prefersReducedMotion = Boolean(motionMql && motionMql.matches);
      }
    } catch (_err) {}

    // Tracked animated GIF <img> nodes and IntersectionObserver state
    const animatedThumbs = new Set();
    const intersectingThumbs = new WeakSet();
    let gifObserver = null;

    // Pending composer image state
    let fileInputEl = null;
    let pending = null; // { blob, fileName, isGif, previewUrl, uploadedId, uploading, waitingEcho, progress, errorText, abortCtrl }
    let refusalNoteText = '';
    let refusalTimer = null;
    let stageSeq = 0;
    let echoTimeoutTimer = null;
    let dragDepth = 0;
    let savedPlainSendLabel = '';
    let savedPlainPlaceholder = '';

    // Active Lightbox modal state
    let lightbox = null; // { backdrop, lineId, returnFocusEl, deleteConfirmEl, statusEl, deleting, cleanup }

    function getSelf() {
      return (ctx && typeof ctx.getSelfInfo === 'function' ? ctx.getSelfInfo() : null) || {
        name: 'Player',
        role: 'none',
        k: '',
        img: '',
        authenticated: false,
      };
    }

    function getBaseOrigin() {
      return ctx && typeof ctx.getBaseOrigin === 'function' ? ctx.getBaseOrigin() : '';
    }

    function getPlatform() {
      return ctx && typeof ctx.getPlatform === 'function' ? ctx.getPlatform() : null;
    }

    function isGlobalTabActive() {
      return !ctx || typeof ctx.getActiveChatTab !== 'function' || ctx.getActiveChatTab() === 'global';
    }

    function shouldPlayGifs() {
      return Boolean(animateEnabled && !prefersReducedMotion && (!document || !document.hidden));
    }

    function syncSingleAnimatedThumb(imgEl) {
      if (!imgEl || !imgEl.dataset) return;
      const play = shouldPlayGifs() && intersectingThumbs.has(imgEl);
      const targetSrc = play ? imgEl.dataset.animSrc : imgEl.dataset.thumbSrc;
      if (targetSrc && imgEl.getAttribute('src') !== targetSrc) {
        imgEl.setAttribute('src', targetSrc);
      }
      if (imgEl.parentNode && imgEl.parentNode.classList) {
        imgEl.parentNode.classList.toggle('is-animating', play);
      }
    }

    function syncAllAnimatedThumbs() {
      for (const imgEl of Array.from(animatedThumbs)) {
        if (!document.contains(imgEl)) {
          animatedThumbs.delete(imgEl);
          if (gifObserver) {
            try { gifObserver.unobserve(imgEl); } catch (_err) {}
          }
          continue;
        }
        syncSingleAnimatedThumb(imgEl);
      }
    }

    function ensureGifObserver() {
      if (gifObserver || typeof root.IntersectionObserver !== 'function') return gifObserver;
      const feed = ctx && typeof ctx.getFeedEl === 'function' ? ctx.getFeedEl() : null;
      gifObserver = new root.IntersectionObserver(
        (entries) => {
          for (const entry of entries) {
            const target = entry.target;
            if (entry.isIntersecting) intersectingThumbs.add(target);
            else intersectingThumbs.delete(target);
            syncSingleAnimatedThumb(target);
          }
        },
        { root: feed || null, threshold: 0.05 }
      );
      return gifObserver;
    }

    function syncGifToggleButton() {
      const btn = ctx && typeof ctx.getGifToggleBtnEl === 'function' ? ctx.getGifToggleBtnEl() : null;
      if (!btn) return;
      const on = Boolean(animateEnabled);
      btn.textContent = on ? 'GIFs: ON' : 'GIFs: OFF';
      btn.classList.toggle('is-muted', !on);
      btn.setAttribute('aria-pressed', on ? 'true' : 'false');
      btn.title = on
        ? 'Animated GIFs play in chat (click to pause)'
        : 'Animated GIFs paused in chat (click to enable)';
    }

    function toggleGifPlayback() {
      animateEnabled = !animateEnabled;
      writeAnimatePref(animateEnabled);
      syncGifToggleButton();
      syncAllAnimatedThumbs();
      if (ctx && typeof ctx.showToast === 'function') {
        ctx.showToast(animateEnabled ? 'Animated chat GIFs enabled.' : 'Animated chat GIFs paused.');
      }
    }

    // ==================== COMPOSER PREVIEW & UPLOAD ====================
    function restoreComposerLabels() {
      const sendBtn = ctx && typeof ctx.getSendBtnEl === 'function' ? ctx.getSendBtnEl() : null;
      const input = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
      if (sendBtn && savedPlainSendLabel) {
        sendBtn.textContent = savedPlainSendLabel;
        savedPlainSendLabel = '';
      }
      if (input && savedPlainPlaceholder) {
        input.placeholder = savedPlainPlaceholder;
        savedPlainPlaceholder = '';
      }
    }

    function clearPending(keepRefusal) {
      stageSeq++;
      if (echoTimeoutTimer) {
        clearTimeout(echoTimeoutTimer);
        echoTimeoutTimer = null;
      }
      if (pending) {
        if (pending.abortCtrl) {
          try { pending.abortCtrl.abort(); } catch (_err) {}
        }
        if (pending.previewUrl && root.URL && typeof root.URL.revokeObjectURL === 'function') {
          try { root.URL.revokeObjectURL(pending.previewUrl); } catch (_err) {}
        }
        pending = null;
      }
      if (!keepRefusal) {
        refusalNoteText = '';
        if (refusalTimer) {
          clearTimeout(refusalTimer);
          refusalTimer = null;
        }
      }
      restoreComposerLabels();
      renderPreviewHost();
    }

    function showRefusalNote(message) {
      clearPending(true);
      refusalNoteText = String(message || 'Unable to attach image.');
      if (refusalTimer) clearTimeout(refusalTimer);
      refusalTimer = setTimeout(() => {
        refusalTimer = null;
        refusalNoteText = '';
        renderPreviewHost();
      }, 7500);
      renderPreviewHost();
    }

    function renderPreviewHost() {
      const host = ctx && typeof ctx.getPreviewHostEl === 'function' ? ctx.getPreviewHostEl() : null;
      if (!host) return;
      clearNode(host);

      const globalVisible = isGlobalTabActive();
      if (!globalVisible || (!pending && !refusalNoteText)) {
        host.classList.add('hidden');
        return;
      }

      host.classList.remove('hidden');

      if (!pending && refusalNoteText) {
        const card = createEl('div', 'chat-img-preview-card is-error');
        card.setAttribute('role', 'status');
        const body = createEl('div', 'chat-img-preview-body');
        body.appendChild(createEl('div', 'chat-img-preview-title', 'Image not attached'));
        body.appendChild(createEl('div', 'chat-img-preview-note', refusalNoteText));
        card.appendChild(body);
        const closeBtn = createEl('button', 'chat-img-preview-remove', '\u00d7');
        closeBtn.type = 'button';
        closeBtn.title = 'Dismiss';
        closeBtn.setAttribute('aria-label', 'Dismiss image notice');
        closeBtn.addEventListener('click', () => clearPending(false));
        card.appendChild(closeBtn);
        host.appendChild(card);
        return;
      }

      const sendBtn = ctx && typeof ctx.getSendBtnEl === 'function' ? ctx.getSendBtnEl() : null;
      const input = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
      if (sendBtn) {
        if (!savedPlainSendLabel) savedPlainSendLabel = sendBtn.textContent || 'Send';
        sendBtn.textContent = pending.uploading || pending.waitingEcho ? 'Sending...' : 'Send Image';
      }
      if (input) {
        if (!savedPlainPlaceholder) savedPlainPlaceholder = input.placeholder || '';
        input.placeholder = 'Add an optional caption...';
      }

      const cardCls = pending.errorText
        ? 'chat-img-preview-card is-error'
        : pending.uploading || pending.waitingEcho
        ? 'chat-img-preview-card is-uploading'
        : 'chat-img-preview-card';
      const card = createEl('div', cardCls);
      card.setAttribute('role', 'group');
      card.setAttribute('aria-label', 'Image ready to send');

      if (pending.previewUrl) {
        const thumb = createEl('img', 'chat-img-preview-thumb');
        thumb.setAttribute('src', pending.previewUrl);
        thumb.setAttribute('alt', '');
        card.appendChild(thumb);
      }

      const body = createEl('div', 'chat-img-preview-body');
      const headRow = createEl('div', 'chat-img-preview-head');
      headRow.appendChild(createEl('span', 'chat-img-preview-title', pending.fileName || 'Pasted image'));
      if (pending.blob && typeof pending.blob.size === 'number') {
        headRow.appendChild(createEl('span', 'chat-img-preview-size', formatByteSize(pending.blob.size)));
      }
      body.appendChild(headRow);

      if (pending.errorText) {
        body.appendChild(createEl('div', 'chat-img-preview-error', pending.errorText));
      } else {
        const noteText = pending.isGif
          ? 'Animated GIF stays animated (max 400 px, 100 frames, 15s).'
          : 'EXIF stripped on upload (location and camera details removed).';
        body.appendChild(createEl('div', 'chat-img-preview-note', noteText));
      }

      if (pending.uploading || pending.waitingEcho) {
        const pct = Math.max(5, Math.min(100, pending.progress || 0));
        const bar = createEl('div', 'chat-img-progress');
        bar.setAttribute('role', 'progressbar');
        bar.setAttribute('aria-valuemin', '0');
        bar.setAttribute('aria-valuemax', '100');
        bar.setAttribute('aria-valuenow', String(pct));
        const fill = createEl('div', 'chat-img-progress-fill');
        fill.style.width = `${pct}%`;
        bar.appendChild(fill);
        body.appendChild(bar);
      }
      card.appendChild(body);

      const removeBtn = createEl('button', 'chat-img-preview-remove', '\u00d7');
      removeBtn.type = 'button';
      removeBtn.title = 'Remove image';
      removeBtn.setAttribute('aria-label', 'Remove attached image');
      removeBtn.addEventListener('click', () => {
        clearPending(false);
        if (input && typeof input.focus === 'function') input.focus();
      });
      card.appendChild(removeBtn);
      host.appendChild(card);
    }

    async function stageFile(file) {
      if (!file) return;
      const self = getSelf();
      if (!self.authenticated) {
        showRefusalNote(UPLOAD_ERROR_TEXT.login);
        return;
      }
      if (self.img !== 'on') {
        showRefusalNote(describeImgPermissionRefusal(self.img));
        return;
      }
      if (pending && (pending.uploading || pending.waitingEcho)) return;
      if (file.type && !MIME_OK_RE.test(String(file.type))) {
        showRefusalNote(UPLOAD_ERROR_TEXT.type);
        return;
      }

      clearPending(false);
      const mySeq = ++stageSeq;
      const isGif = /^image\/gif$/i.test(String(file.type || '')) || /\.gif$/i.test(String(file.name || ''));
      const shrunkRes = await shrinkStillImage(file);
      if (mySeq !== stageSeq) return;
      const finalBlob = shrunkRes && shrunkRes.blob ? shrunkRes.blob : file;

      if (finalBlob.size > MAX_UPLOAD_BYTES) {
        showRefusalNote(UPLOAD_ERROR_TEXT.big);
        return;
      }
      if (finalBlob.size < 12) {
        showRefusalNote(UPLOAD_ERROR_TEXT.type);
        return;
      }
      try {
        const headBuf = await finalBlob.slice(0, 16).arrayBuffer();
        if (mySeq !== stageSeq) return;
        const headBytes = new Uint8Array(headBuf);
        if (!hasValidImageMagicBytes(headBytes)) {
          showRefusalNote(UPLOAD_ERROR_TEXT.type);
          return;
        }
      } catch (_err) {}

      let previewUrl = '';
      if (root.URL && typeof root.URL.createObjectURL === 'function') {
        try {
          previewUrl = root.URL.createObjectURL(finalBlob);
        } catch (_err) {}
      }

      pending = {
        blob: finalBlob,
        fileName: (file.name && String(file.name).trim()) || 'Pasted image',
        isGif,
        previewUrl,
        uploadedId: '',
        uploading: false,
        waitingEcho: false,
        progress: 0,
        errorText: '',
        abortCtrl: null,
      };
      renderPreviewHost();
      const input = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
      if (input && typeof input.focus === 'function') input.focus();
    }

    function openFileChooser() {
      const self = getSelf();
      if (!self.authenticated || self.img !== 'on') {
        showRefusalNote(self.authenticated ? describeImgPermissionRefusal(self.img) : UPLOAD_ERROR_TEXT.login);
        return;
      }
      if (!fileInputEl) {
        fileInputEl = createEl('input');
        fileInputEl.type = 'file';
        fileInputEl.setAttribute('accept', ACCEPT_ATTR);
        fileInputEl.hidden = true;
        fileInputEl.setAttribute('aria-hidden', 'true');
        fileInputEl.setAttribute('tabindex', '-1');
        fileInputEl.addEventListener('change', () => {
          const picked = fileInputEl && fileInputEl.files ? fileInputEl.files[0] : null;
          if (picked) stageFile(picked);
          if (fileInputEl) fileInputEl.value = '';
        });
        const form = ctx && typeof ctx.getComposerFormEl === 'function' ? ctx.getComposerFormEl() : null;
        if (form) form.appendChild(fileInputEl);
        else if (document.body) document.body.appendChild(fileInputEl);
      }
      fileInputEl.click();
    }

    async function submitPendingImage(rawCaption) {
      if (!pending) return false;
      if (pending.uploading || pending.waitingEcho) return true;
      const caption = typeof rawCaption === 'string' ? rawCaption.trim() : '';
      if (caption.startsWith('/') && !caption.startsWith('//')) {
        pending.errorText = 'Cannot run a slash command with an attached image. Use // for a literal slash or remove the image.';
        renderPreviewHost();
        return true;
      }
      const self = getSelf();
      if (!self.authenticated || self.img !== 'on') {
        pending.errorText = self.authenticated ? describeImgPermissionRefusal(self.img) : UPLOAD_ERROR_TEXT.login;
        renderPreviewHost();
        return true;
      }

      const mySeq = stageSeq;
      pending.errorText = '';

      if (!pending.uploadedId) {
        const plat = getPlatform();
        if (!plat || typeof plat.uploadChatImage !== 'function') {
          pending.errorText = UPLOAD_ERROR_TEXT.off;
          renderPreviewHost();
          return true;
        }
        pending.uploading = true;
        pending.progress = 8;
        pending.abortCtrl = typeof AbortController === 'function' ? new AbortController() : null;
        renderPreviewHost();

        const res = await plat.uploadChatImage(
          pending.blob,
          (pct) => {
            if (mySeq !== stageSeq || !pending) return;
            pending.progress = pct;
            renderPreviewHost();
          },
          pending.abortCtrl ? pending.abortCtrl.signal : undefined
        );
        if (mySeq !== stageSeq || !pending) return true;
        pending.uploading = false;
        pending.abortCtrl = null;

        if (!res || !res.ok || !res.data || typeof res.data.id !== 'string' || !HEX_32_RE.test(res.data.id)) {
          if (res && res.aborted) return true;
          pending.errorText = describeUploadError(res && res.status, res && res.error);
          pending.progress = 0;
          renderPreviewHost();
          return true;
        }
        pending.uploadedId = res.data.id;
      }

      pending.waitingEcho = true;
      pending.submittedCaption = caption;
      pending.progress = 100;
      renderPreviewHost();

      const sent = ctx && typeof ctx.sendWsFrame === 'function'
        ? ctx.sendWsFrame({ t: 'say', text: caption, img: pending.uploadedId })
        : false;
      if (!sent) {
        pending.waitingEcho = false;
        pending.errorText = 'Global chat is offline. Reconnect and press Send Image again.';
        renderPreviewHost();
        return true;
      }

      const input = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
      if (input) input.value = '';

      if (echoTimeoutTimer) clearTimeout(echoTimeoutTimer);
      echoTimeoutTimer = setTimeout(() => {
        echoTimeoutTimer = null;
        if (pending && pending.waitingEcho) {
          pending.waitingEcho = false;
          if (input && !input.value && pending.submittedCaption) {
            input.value = pending.submittedCaption;
          }
          pending.errorText = 'No confirmation from chat server. Press Send Image to retry.';
          renderPreviewHost();
        }
      }, 10000);
      return true;
    }

    function onLineReceived(line) {
      if (pending && pending.waitingEcho && line && line.img && line.img.n === pending.uploadedId) {
        clearPending(false);
      }
    }

    function onWsError(code) {
      if (pending && pending.waitingEcho) {
        if (echoTimeoutTimer) {
          clearTimeout(echoTimeoutTimer);
          echoTimeoutTimer = null;
        }
        pending.waitingEcho = false;
        const input = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
        if (input && !input.value && pending.submittedCaption) {
          input.value = pending.submittedCaption;
        }
        if (code === 'imgid') {
          pending.uploadedId = '';
          pending.errorText = 'Upload expired or already used. Press Send Image to upload again.';
        } else if (code === 'img') {
          pending.errorText = UPLOAD_ERROR_TEXT.images;
        } else if (code === 'rate' || code === 'quota') {
          pending.errorText = UPLOAD_ERROR_TEXT.rate;
        } else {
          pending.errorText = UPLOAD_ERROR_TEXT.wrong;
        }
        renderPreviewHost();
      }
      if (lightbox && lightbox.deleting) {
        lightbox.deleting = false;
        if (lightbox.statusEl) {
          lightbox.statusEl.textContent = code === 'rate' ? 'Too fast — wait a moment.' : 'Could not delete that image.';
          lightbox.statusEl.classList.add('is-error');
        }
      }
    }

    // ==================== LIGHTBOX MODAL ====================
    function closeLightbox() {
      if (!lightbox) return;
      const lb = lightbox;
      lightbox = null;
      if (typeof lb.cleanup === 'function') lb.cleanup();
      if (lb.backdrop && lb.backdrop.parentNode) lb.backdrop.parentNode.removeChild(lb.backdrop);
      if (lb.returnFocusEl && typeof lb.returnFocusEl.focus === 'function' && document.contains(lb.returnFocusEl)) {
        try { lb.returnFocusEl.focus(); } catch (_err) {}
      }
    }

    function openLightbox(line, urls, triggerEl, startInDeleteConfirm) {
      closeLightbox();
      const validUrls = urls || buildChatImageUrls(line && line.img, getBaseOrigin());
      if (!validUrls) return;
      const meta = validUrls.meta;
      const self = getSelf();
      const delMode = describeDeletePrivilege(line, self);
      const plat = getPlatform();
      const standalone = isStandalonePwa();

      const backdrop = createEl('div', 'chat-img-lightbox-backdrop');
      backdrop.setAttribute('role', 'dialog');
      backdrop.setAttribute('aria-modal', 'true');
      backdrop.setAttribute('aria-label', line && line.text ? line.text : `Image from ${line && line.author ? line.author : 'Player'}`);

      const modal = createEl('div', 'chat-img-lightbox-modal');

      const head = createEl('div', 'chat-img-lightbox-head');
      const headMeta = createEl('div', 'chat-img-lightbox-meta');
      headMeta.appendChild(createEl('span', 'chat-img-lightbox-author', (line && line.author) || 'Player'));
      if (line && line.ts) {
        headMeta.appendChild(createEl('span', 'chat-img-lightbox-time', line.ts));
      }
      headMeta.appendChild(
        createEl('span', 'chat-img-lightbox-dims', `${meta.w} \u00d7 ${meta.h} \u00b7 ${meta.x.toUpperCase()}${meta.a ? ' (GIF)' : ''}`)
      );
      head.appendChild(headMeta);

      const closeBtn = createEl('button', 'chat-img-lightbox-close', '\u00d7');
      closeBtn.type = 'button';
      closeBtn.title = 'Close (Esc)';
      closeBtn.setAttribute('aria-label', 'Close image viewer');
      closeBtn.addEventListener('click', closeLightbox);
      head.appendChild(closeBtn);
      modal.appendChild(head);

      const stage = createEl('div', 'chat-img-lightbox-stage');
      const fullImg = createEl('img', 'chat-img-lightbox-img');
      const showStillOnly = meta.a && (!animateEnabled || prefersReducedMotion);
      fullImg.setAttribute('src', showStillOnly ? validUrls.thumbUrl : validUrls.fullUrl);
      fullImg.setAttribute('alt', (line && line.text) || `Image from ${(line && line.author) || 'Player'}`);
      fullImg.addEventListener('error', () => {
        clearNode(stage);
        stage.appendChild(createEl('div', 'chat-img-broken is-large', 'Image is no longer available.'));
      });
      stage.appendChild(fullImg);
      modal.appendChild(stage);

      if (line && line.text) {
        modal.appendChild(createEl('div', 'chat-img-lightbox-caption', line.text));
      }

      const statusEl = createEl('div', 'chat-img-lightbox-status hidden');
      statusEl.setAttribute('role', 'status');
      modal.appendChild(statusEl);

      const copyFallbackWrap = createEl('div', 'chat-img-copy-fallback hidden');
      const copyFallbackInput = createEl('input', 'chat-img-copy-input');
      copyFallbackInput.type = 'text';
      copyFallbackInput.readOnly = true;
      copyFallbackInput.value = validUrls.fullUrl;
      copyFallbackInput.setAttribute('aria-label', 'Image link');
      copyFallbackWrap.appendChild(copyFallbackInput);
      modal.appendChild(copyFallbackWrap);

      const deleteConfirmEl = createEl('div', 'chat-img-delete-confirm hidden');
      deleteConfirmEl.appendChild(
        createEl(
          'span',
          'chat-img-delete-msg',
          delMode === 'staff'
            ? 'Delete this message and its image from the server? This cannot be undone.'
            : 'Delete your image from the server? This cannot be undone.'
        )
      );
      const confirmBtns = createEl('div', 'chat-img-delete-btns');
      const cancelDelBtn = createEl('button', 'btn-sm btn-ghost', 'Cancel');
      cancelDelBtn.type = 'button';
      cancelDelBtn.addEventListener('click', () => {
        deleteConfirmEl.classList.add('hidden');
      });
      const confirmDelBtn = createEl('button', 'btn-sm chat-img-btn-danger-solid', 'Delete Image');
      confirmDelBtn.type = 'button';
      confirmDelBtn.addEventListener('click', () => {
        if (!lightbox || lightbox.deleting) return;
        lightbox.deleting = true;
        statusEl.textContent = 'Deleting image...';
        statusEl.classList.remove('hidden', 'is-error');
        const frame = delMode === 'staff'
          ? { t: 'say', text: `/del ${line.id}` }
          : { t: 'delimg', id: line.id };
        const ok = ctx && typeof ctx.sendWsFrame === 'function' ? ctx.sendWsFrame(frame) : false;
        if (!ok) {
          lightbox.deleting = false;
          statusEl.textContent = 'Global chat is offline.';
          statusEl.classList.add('is-error');
        }
      });
      confirmBtns.appendChild(cancelDelBtn);
      confirmBtns.appendChild(confirmDelBtn);
      deleteConfirmEl.appendChild(confirmBtns);
      modal.appendChild(deleteConfirmEl);

      const foot = createEl('div', 'chat-img-lightbox-foot');
      const leftActs = createEl('div', 'chat-img-lightbox-acts');

      if (!standalone) {
        const openLink = createEl('a', 'btn-sm btn-ghost chat-img-link-btn', 'Open');
        openLink.setAttribute('href', validUrls.fullUrl);
        openLink.setAttribute('target', '_blank');
        openLink.setAttribute('rel', 'noopener noreferrer');
        leftActs.appendChild(openLink);
      }

      if (plat && typeof plat.saveChatImage === 'function') {
        const saveBtn = createEl('button', 'btn-sm btn-ghost', 'Save');
        saveBtn.type = 'button';
        saveBtn.addEventListener('click', async () => {
          statusEl.textContent = 'Saving...';
          statusEl.classList.remove('hidden', 'is-error');
          const res = await plat.saveChatImage(validUrls.fullPath, `ants-${meta.n.slice(0, 10)}.${meta.x}`);
          if (res && res.ok && res.saved) {
            statusEl.textContent = 'Image saved.';
          } else if (res && res.canceled) {
            statusEl.classList.add('hidden');
          } else {
            statusEl.textContent = (res && res.error) || 'Could not save image.';
            statusEl.classList.add('is-error');
          }
        });
        leftActs.appendChild(saveBtn);
      }

      const copyBtn = createEl('button', 'btn-sm btn-ghost', 'Copy Link');
      copyBtn.type = 'button';
      copyBtn.addEventListener('click', async () => {
        try {
          if (root.navigator && root.navigator.clipboard && typeof root.navigator.clipboard.writeText === 'function') {
            await root.navigator.clipboard.writeText(validUrls.fullUrl);
            statusEl.textContent = 'Link copied.';
            statusEl.classList.remove('hidden', 'is-error');
            return;
          }
        } catch (_err) {}
        copyFallbackWrap.classList.remove('hidden');
        copyFallbackInput.focus();
        copyFallbackInput.select();
      });
      leftActs.appendChild(copyBtn);
      foot.appendChild(leftActs);

      const rightActs = createEl('div', 'chat-img-lightbox-acts');
      if (delMode) {
        const delTriggerBtn = createEl(
          'button',
          'btn-sm btn-danger-ghost',
          delMode === 'staff' ? 'Delete Image' : 'Delete My Image'
        );
        delTriggerBtn.type = 'button';
        delTriggerBtn.addEventListener('click', () => {
          deleteConfirmEl.classList.remove('hidden');
          confirmDelBtn.focus();
        });
        rightActs.appendChild(delTriggerBtn);
      }
      foot.appendChild(rightActs);
      modal.appendChild(foot);
      backdrop.appendChild(modal);

      const onKeyDown = (ev) => {
        if (ev.key === 'Escape') {
          ev.preventDefault();
          ev.stopPropagation();
          closeLightbox();
          return;
        }
        if (ev.key === 'Tab') {
          const focusables = Array.from(
            modal.querySelectorAll('a[href], button:not([disabled]), input:not([disabled])')
          ).filter((el) => !el.closest('.hidden'));
          if (!focusables.length) return;
          const first = focusables[0];
          const last = focusables[focusables.length - 1];
          if (ev.shiftKey && document.activeElement === first) {
            ev.preventDefault();
            last.focus();
          } else if (!ev.shiftKey && document.activeElement === last) {
            ev.preventDefault();
            first.focus();
          }
        }
      };

      backdrop.addEventListener('click', (ev) => {
        if (ev.target === backdrop) closeLightbox();
      });
      document.addEventListener('keydown', onKeyDown, true);
      document.body.appendChild(backdrop);

      lightbox = {
        backdrop,
        lineId: line && Number.isInteger(line.id) ? line.id : 0,
        returnFocusEl: triggerEl || null,
        deleteConfirmEl,
        statusEl,
        deleting: false,
        cleanup: () => document.removeEventListener('keydown', onKeyDown, true),
      };

      if (startInDeleteConfirm && delMode) {
        deleteConfirmEl.classList.remove('hidden');
        confirmDelBtn.focus();
      } else {
        closeBtn.focus();
      }
    }

    function onLineDeleted(lineId) {
      if (lightbox && lightbox.lineId === lineId) {
        closeLightbox();
        if (ctx && typeof ctx.showToast === 'function') {
          ctx.showToast('Image deleted.');
        }
      }
    }

    // ==================== INLINE THUMBNAIL RENDERER ====================
    function renderMessageImage(line) {
      if (!line || !line.img) return null;
      const urls = buildChatImageUrls(line.img, getBaseOrigin());
      if (!urls) return null;
      const meta = urls.meta;

      const wrap = createEl('div', 'chat-img-wrap');
      const btn = createEl('button', 'chat-img-thumb-btn');
      btn.type = 'button';
      btn.style.aspectRatio = `${meta.tw} / ${meta.th}`;
      btn.title = `View full image (${meta.w} \u00d7 ${meta.h})`;
      btn.setAttribute(
        'aria-label',
        line.text ? `Open image: ${line.text}` : `Open image from ${line.author || 'Player'}`
      );

      const imgEl = createEl('img', 'chat-img-thumb');
      imgEl.setAttribute('src', urls.thumbUrl);
      imgEl.setAttribute('alt', line.text ? line.text : `Image from ${line.author || 'Player'}`);
      imgEl.setAttribute('loading', 'lazy');
      imgEl.setAttribute('decoding', 'async');
      imgEl.setAttribute('width', String(meta.tw));
      imgEl.setAttribute('height', String(meta.th));
      imgEl.addEventListener('error', () => {
        animatedThumbs.delete(imgEl);
        if (gifObserver) {
          try { gifObserver.unobserve(imgEl); } catch (_err) {}
        }
        clearNode(btn);
        btn.appendChild(createEl('span', 'chat-img-broken', 'Image unavailable'));
      });
      btn.appendChild(imgEl);

      if (meta.a) {
        if (animatedThumbs.size > 64) {
          for (const oldImg of Array.from(animatedThumbs)) {
            if (!document.contains(oldImg)) {
              animatedThumbs.delete(oldImg);
              if (gifObserver) {
                try { gifObserver.unobserve(oldImg); } catch (_err) {}
              }
            }
          }
        }
        imgEl.dataset.thumbSrc = urls.thumbUrl;
        imgEl.dataset.animSrc = urls.fullUrl;
        btn.appendChild(createEl('span', 'chat-img-gif-badge', 'GIF'));
        animatedThumbs.add(imgEl);
        const obs = ensureGifObserver();
        if (obs) obs.observe(imgEl);
      }

      btn.addEventListener('click', (ev) => {
        ev.stopPropagation();
        openLightbox(line, urls, btn, false);
      });

      wrap.appendChild(btn);
      return wrap;
    }

    function requestDeleteImage(line, triggerEl) {
      if (!line || !line.img) return;
      const urls = buildChatImageUrls(line.img, getBaseOrigin());
      if (!urls) return;
      openLightbox(line, urls, triggerEl, true);
    }

    function getImageDeleteMode(line) {
      return describeDeletePrivilege(line, getSelf());
    }

    // ==================== EVENT WIRING & SYNC ====================
    function syncControls() {
      const self = getSelf();
      const canPost = Boolean(self.authenticated && self.img === 'on' && isGlobalTabActive());
      const attachBtn = ctx && typeof ctx.getAttachBtnEl === 'function' ? ctx.getAttachBtnEl() : null;
      if (attachBtn) {
        attachBtn.classList.toggle('hidden', !canPost);
        attachBtn.disabled = !canPost;
      }
      if (!self.authenticated || (self.img && self.img !== 'on')) {
        if (pending && !pending.uploading && !pending.waitingEcho) {
          clearPending(false);
        }
      }
      syncGifToggleButton();
      renderPreviewHost();
    }

    function wireDomEvents() {
      const attachBtn = ctx && typeof ctx.getAttachBtnEl === 'function' ? ctx.getAttachBtnEl() : null;
      if (attachBtn) {
        attachBtn.addEventListener('click', () => openFileChooser());
      }

      const gifBtn = ctx && typeof ctx.getGifToggleBtnEl === 'function' ? ctx.getGifToggleBtnEl() : null;
      if (gifBtn) {
        gifBtn.addEventListener('click', () => toggleGifPlayback());
      }

      const inputEl = ctx && typeof ctx.getComposerInputEl === 'function' ? ctx.getComposerInputEl() : null;
      const dockEl = ctx && typeof ctx.getChatDockEl === 'function' ? ctx.getChatDockEl() : null;
      const dropOverlay = ctx && typeof ctx.getDropOverlayEl === 'function' ? ctx.getDropOverlayEl() : null;

      const onPaste = (ev) => {
        if (!isGlobalTabActive() || !ev || !ev.clipboardData) return;
        let file = null;
        if (ev.clipboardData.items && ev.clipboardData.items.length) {
          for (let i = 0; i < ev.clipboardData.items.length; i++) {
            const item = ev.clipboardData.items[i];
            if (item && item.kind === 'file' && /^image\//i.test(item.type || '')) {
              file = item.getAsFile();
              break;
            }
          }
        }
        if (!file && ev.clipboardData.files && ev.clipboardData.files.length) {
          file = firstImageFile(ev.clipboardData.files);
        }
        if (!file) return;
        ev.preventDefault();
        stageFile(file);
      };

      if (inputEl) inputEl.addEventListener('paste', onPaste);

      const hasFilesTransfer = (ev) => {
        const dt = ev && ev.dataTransfer;
        if (!dt) return false;
        if (dt.types && typeof dt.types.includes === 'function') return dt.types.includes('Files');
        if (dt.types && dt.types.length) {
          for (let i = 0; i < dt.types.length; i++) {
            if (dt.types[i] === 'Files') return true;
          }
        }
        return false;
      };

      if (dockEl) {
        dockEl.addEventListener('dragenter', (ev) => {
          if (!isGlobalTabActive() || !hasFilesTransfer(ev)) return;
          ev.preventDefault();
          dragDepth++;
          if (dropOverlay) dropOverlay.classList.remove('hidden');
        });
        dockEl.addEventListener('dragover', (ev) => {
          if (!isGlobalTabActive() || !hasFilesTransfer(ev)) return;
          ev.preventDefault();
          if (ev.dataTransfer) ev.dataTransfer.dropEffect = 'copy';
          if (dropOverlay) dropOverlay.classList.remove('hidden');
        });
        dockEl.addEventListener('dragleave', () => {
          if (dragDepth > 0) dragDepth--;
          if (dragDepth === 0 && dropOverlay) dropOverlay.classList.add('hidden');
        });
        dockEl.addEventListener('drop', (ev) => {
          dragDepth = 0;
          if (dropOverlay) dropOverlay.classList.add('hidden');
          if (!isGlobalTabActive() || !ev || !ev.dataTransfer || !ev.dataTransfer.files || !ev.dataTransfer.files.length) {
            return;
          }
          ev.preventDefault();
          const file = firstImageFile(ev.dataTransfer.files);
          if (file) stageFile(file);
        });
      }

      if (typeof document !== 'undefined') {
        document.addEventListener('visibilitychange', () => syncAllAnimatedThumbs());
      }
      if (motionMql && typeof motionMql.addEventListener === 'function') {
        motionMql.addEventListener('change', (ev) => {
          prefersReducedMotion = Boolean(ev && ev.matches);
          syncAllAnimatedThumbs();
        });
      }
      if (typeof root.addEventListener === 'function') {
        root.addEventListener('beforeunload', () => clearPending(false));
      }

      syncControls();
    }

    function destroy() {
      clearPending(false);
      closeLightbox();
      if (gifObserver) {
        try { gifObserver.disconnect(); } catch (_err) {}
        gifObserver = null;
      }
      animatedThumbs.clear();
    }

    return {
      wireDomEvents,
      syncControls,
      renderMessageImage,
      requestDeleteImage,
      getImageDeleteMode,
      openLightbox,
      closeLightbox,
      onLineDeleted,
      onLineReceived,
      onWsError,
      stageFile,
      clearPending,
      hasPendingImage: () => Boolean(pending),
      submitPendingImage,
      toggleGifPlayback,
      isGifPlaybackEnabled: () => Boolean(animateEnabled),
      destroy,
    };
  }

  return {
    MAX_UPLOAD_BYTES,
    SHRINK_THRESHOLD_BYTES,
    SHRINK_MAX_SIDE,
    ANIMATE_STORAGE_KEY,
    UPLOAD_ERROR_TEXT,
    validateChatImageMeta,
    normalizeSafeHttpOrigin,
    buildChatImageUrls,
    hasValidImageMagicBytes,
    describeUploadError,
    describeImgPermissionRefusal,
    describeDeletePrivilege,
    formatByteSize,
    readAnimatePref,
    writeAnimatePref,
    createChatImagesController,
  };
});
